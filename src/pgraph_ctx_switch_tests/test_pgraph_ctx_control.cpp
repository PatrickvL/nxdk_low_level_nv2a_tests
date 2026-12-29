#include "test_pgraph_ctx_control.h"

#include <pbkit/pbkit.h>
#include <windows.h>

#include "pfifo_tests/pfifo_test_common.h"
#include "pushbuffer.h"
#include "test_log.h"
#include "test_util.h"

using namespace PBKitPlusPlus;

namespace {

constexpr uint32_t kCtxControlAfterLoad = 0x10110000;
//! What pb_load_gr_ctx writes once a channel's context is loaded.
constexpr uint32_t kCtxControlPbkitLoaded =
    NV_PGRAPH_CTX_CONTROL_TIME_NOT_EXPIRED | NV_PGRAPH_CTX_CONTROL_CHID_VALID |
    NV_PGRAPH_CTX_CONTROL_DEVICE_ENABLED;
constexpr uint32_t kPgraphColorClearValue = 0x0040186C;
constexpr uint32_t kMarker = 0xC7C7C7C7;
constexpr DWORD kWaitMs = 200;
//! A scratch context image (as TestPgraphCtxVshConstants uses), its size, and
//! the values the word-0 test writes before each step: word 0 with only bit 0
//! (the 3D context bit) set, and CTX_USER with channels 5 and 6, which pbkit
//! does not use, so either can be told apart from pbkit's channel 0.
constexpr uint32_t kScratchCtxInst = 0x8000;
constexpr uint32_t kCtxDwordCount = 0xDFC;
constexpr uint32_t kWord0Marker = 0x00000001;
constexpr uint32_t kLoadCtxUser = 0x05000000;
constexpr uint32_t kSaveCtxUser = 0x06000000;

struct CtxRegs {
  uint32_t ctx_control;
  uint32_t ctx_user;
  uint32_t ctx_pointer;
  uint32_t ctx_table;
  uint32_t table_entry;  //!< The context table's entry for pbkit's channel.
  uint32_t ffintfc_st2;
  uint32_t ctx_switch1;
};

uint32_t PbkitChannel() { return VIDEOREG(NV_PFIFO_CACHE1_PUSH1) & 0x1F; }

CtxRegs ReadCtxRegs() {
  CtxRegs r{};
  r.ctx_control = VIDEOREG(NV_PGRAPH_CTX_CONTROL);
  r.ctx_user = VIDEOREG(NV_PGRAPH_CTX_USER);
  r.ctx_pointer = VIDEOREG(NV_PGRAPH_CHANNEL_CTX_POINTER);
  r.ctx_table = VIDEOREG(NV_PGRAPH_CHANNEL_CTX_TABLE);
  r.table_entry = VIDEOREG(
      NV_PRAMIN + ((r.ctx_table & NV_PGRAPH_CHANNEL_CTX_TABLE_INST) << 4) +
      PbkitChannel() * 4);
  r.ffintfc_st2 = VIDEOREG(NV_PGRAPH_FFINTFC_ST2);
  r.ctx_switch1 = VIDEOREG(NV_PGRAPH_CTX_SWITCH1);
  return r;
}

void LogCtxRegs(const char* label, const CtxRegs& r) {
  TEST_INFO_EX(
      TestFields("case", label, "ctx_control", Hex32(r.ctx_control), "ctx_user",
                 Hex32(r.ctx_user), "channel_ctx_pointer", Hex32(r.ctx_pointer),
                 "channel_ctx_table", Hex32(r.ctx_table), "table_entry",
                 Hex32(r.table_entry), "ffintfc_st2", Hex32(r.ffintfc_st2),
                 "ctx_switch1", Hex32(r.ctx_switch1)),
      "%s: CTX_CONTROL %08X, CTX_USER %08X, CHANNEL_CTX_POINTER %04X "
      "(table %04X entry %04X), FFINTFC_ST2 %08X, CTX_SWITCH1 %08X.",
      label, r.ctx_control, r.ctx_user, r.ctx_pointer, r.ctx_table,
      r.table_entry, r.ffintfc_st2, r.ctx_switch1);
}

bool WaitForIdle(DWORD timeout_ms) {
  const DWORD start = GetTickCount();
  do {
    if (VIDEOREG(NV_PFIFO_CACHE1_DMA_GET) ==
            VIDEOREG(NV_PFIFO_CACHE1_DMA_PUT) &&
        (VIDEOREG(NV_PFIFO_CACHE1_STATUS) &
         NV_PFIFO_CACHE1_STATUS_LOW_MARK_EMPTY) &&
        !VIDEOREG(NV_PGRAPH_STATUS)) {
      return true;
    }
  } while (GetTickCount() - start < timeout_ms);
  return false;
}

bool WaitForPgraphIdle(DWORD timeout_ms) {
  const DWORD start = GetTickCount();
  while (VIDEOREG(NV_PGRAPH_STATUS)) {
    if (GetTickCount() - start > timeout_ms) {
      return false;
    }
  }
  return true;
}

//! Waits until PGRAPH raises an interrupt or PFIFO and PGRAPH go idle.
void WaitForInterruptOrIdle(DWORD timeout_ms) {
  const DWORD start = GetTickCount();
  do {
    if (VIDEOREG(NV_PGRAPH_INTR) || WaitForIdle(0)) {
      return;
    }
  } while (GetTickCount() - start < timeout_ms);
}

}  // namespace

bool TestPgraphCtxControlAfterLoad::Test() {
  if (!PreparePfifoIdle()) {
    TEST_FAIL("PFIFO did not idle.");
    return false;
  }
  const CtxRegs r = ReadCtxRegs();
  LogCtxRegs("after pbkit's load", r);
  const uint32_t word0 = VIDEOREG(NV_PRAMIN + (r.table_entry << 4));
  TEST_INFO_EX(TestFields("image_word0", Hex32(word0)),
               "pbkit's context image %04X: word 0 %08X.", r.table_entry,
               word0);

  bool ok = true;
  if (word0 != 0) {
    TEST_FAIL("Image word 0: expected 0, read %08X.", word0);
    ok = false;
  }
  if (r.ctx_control != kCtxControlAfterLoad) {
    TEST_FAIL("CTX_CONTROL: expected %08X, read %08X.", kCtxControlAfterLoad,
              r.ctx_control);
    ok = false;
  }
  const uint32_t user = PbkitChannel() << 24;
  if ((r.ctx_user & NV_PGRAPH_CTX_USER_CHID) != user) {
    TEST_FAIL("CTX_USER: expected channel bits %08X, read %08X.", user,
              r.ctx_user);
    ok = false;
  }
  const uint32_t pointer = r.ctx_pointer & NV_PGRAPH_CHANNEL_CTX_POINTER_INST;
  if (!pointer || pointer != r.table_entry) {
    TEST_FAIL(
        "CHANNEL_CTX_POINTER: expected the context table's entry %04X (not "
        "0), read %04X.",
        r.table_entry, pointer);
    ok = false;
  }
  return ok;
}

bool TestPgraphCtxImageWord0::Test() {
  if (!PreparePfifoIdle() || !WaitForIdle(1000)) {
    TEST_FAIL("PFIFO or PGRAPH did not idle; nothing was changed.");
    return false;
  }
  const uint32_t saved_fifo = VIDEOREG(NV_PGRAPH_FIFO);
  VIDEOREG(NV_PGRAPH_FIFO) = NV_PGRAPH_FIFO_ACCESS_DISABLE;
  const CtxRegs before = ReadCtxRegs();
  const uint32_t pbkit_inst = before.table_entry;
  const uint32_t pbkit_base = NV_PRAMIN + (pbkit_inst << 4);
  const uint32_t scratch_base = NV_PRAMIN + (kScratchCtxInst << 4);
  const uint32_t pbkit_word0 = VIDEOREG(pbkit_base);
  for (uint32_t i = 0; i < kCtxDwordCount; ++i) {
    VIDEOREG(scratch_base + i * 4) = VIDEOREG(pbkit_base + i * 4);
  }

  struct Step {
    const char* label;
    uint32_t trigger;
    uint32_t ctx_user;
    uint32_t word0_after;
    uint32_t ctx_user_after;
    uint32_t ctx_control_after;
    bool idle;
  };
  Step steps[] = {
      {"load", NV_PGRAPH_CHANNEL_CTX_STATUS_LOADED, kLoadCtxUser},
      {"save", NV_PGRAPH_CHANNEL_CTX_STATUS_UNLOADED, kSaveCtxUser},
  };
  for (auto& s : steps) {
    VIDEOREG(scratch_base) = kWord0Marker;
    VIDEOREG(NV_PGRAPH_CTX_USER) = s.ctx_user;
    VIDEOREG(NV_PGRAPH_CHANNEL_CTX_POINTER) = kScratchCtxInst;
    VIDEOREG(NV_PGRAPH_CHANNEL_CTX_STATUS) = s.trigger;
    s.idle = WaitForPgraphIdle(1000);
    s.word0_after = VIDEOREG(scratch_base);
    s.ctx_user_after = VIDEOREG(NV_PGRAPH_CTX_USER);
    s.ctx_control_after = VIDEOREG(NV_PGRAPH_CTX_CONTROL);
  }

  VIDEOREG(NV_PGRAPH_CHANNEL_CTX_POINTER) = before.ctx_pointer;
  VIDEOREG(NV_PGRAPH_CTX_USER) = before.ctx_user;
  VIDEOREG(NV_PGRAPH_CTX_CONTROL) = before.ctx_control;
  VIDEOREG(NV_PGRAPH_FIFO) = saved_fifo;

  TEST_INFO_EX(TestFields("pbkit_ctx_inst", Hex32(pbkit_inst), "pbkit_word0",
                          Hex32(pbkit_word0)),
               "pbkit's context %04X: image word 0 %08X.", pbkit_inst,
               pbkit_word0);
  bool ok = true;
  for (const auto& s : steps) {
    TEST_INFO_EX(
        TestFields("step", s.label, "word0_before", Hex32(kWord0Marker),
                   "ctx_user_before", Hex32(s.ctx_user), "word0_after",
                   Hex32(s.word0_after), "ctx_user_after",
                   Hex32(s.ctx_user_after), "ctx_control_after",
                   Hex32(s.ctx_control_after), "idle",
                   static_cast<uint32_t>(s.idle)),
        "%s: word 0 %08X and CTX_USER %08X before; word 0 %08X, CTX_USER "
        "%08X, CTX_CONTROL %08X after, idle %d.",
        s.label, kWord0Marker, s.ctx_user, s.word0_after, s.ctx_user_after,
        s.ctx_control_after, s.idle);
    if (!s.idle) {
      TEST_FAIL("%s: PGRAPH did not go idle.", s.label);
      ok = false;
    }
  }
  return ok;
}

bool TestPgraphCtxSwitchInterrupt::Test() {
  if (!PreparePfifoIdle() || !WaitForIdle(1000)) {
    TEST_FAIL("PFIFO or PGRAPH did not idle; nothing was sent.");
    return false;
  }
  const CtxRegs before = ReadCtxRegs();
  LogCtxRegs("before", before);

  TEST_INFO("channel invalid, SET_COLOR_CLEAR_VALUE: starting.");
  const uint32_t pfifo_intr_en = VIDEOREG(NV_PFIFO_INTR_EN_0);
  const uint32_t pgraph_intr_en = VIDEOREG(NV_PGRAPH_INTR_EN);
  VIDEOREG(NV_PFIFO_INTR_EN_0) = 0;
  VIDEOREG(NV_PGRAPH_INTR_EN) = 0;
  VIDEOREG(NV_PGRAPH_CTX_CONTROL) = NV_PGRAPH_CTX_CONTROL_DEVICE_ENABLED;
  const uint32_t ctx_control_written = VIDEOREG(NV_PGRAPH_CTX_CONTROL);

  Pushbuffer::Begin();
  Pushbuffer::Push(NV097_SET_COLOR_CLEAR_VALUE, kMarker);
  Pushbuffer::End();
  WaitForInterruptOrIdle(kWaitMs);

  const uint32_t intr = VIDEOREG(NV_PGRAPH_INTR);
  const uint32_t nsource = VIDEOREG(NV_PGRAPH_NSOURCE);
  const uint32_t trapped_addr = VIDEOREG(NV_PGRAPH_TRAPPED_ADDR);
  const uint32_t trapped_data = VIDEOREG(NV_PGRAPH_TRAPPED_DATA_LOW);
  const uint32_t status = VIDEOREG(NV_PGRAPH_STATUS);
  const uint32_t clear_value = VIDEOREG(kPgraphColorClearValue);
  const bool idle = WaitForIdle(0);
  const CtxRegs during = ReadCtxRegs();

  VIDEOREG(NV_PGRAPH_CTX_USER) = before.ctx_user;
  VIDEOREG(NV_PGRAPH_CTX_CONTROL) = kCtxControlPbkitLoaded;
  const uint32_t ctx_control_readback = VIDEOREG(NV_PGRAPH_CTX_CONTROL);
  VIDEOREG(NV_PGRAPH_FFINTFC_ST2) &= NV_PGRAPH_FFINTFC_ST2_CHSWITCH_CLEAR &
                                     NV_PGRAPH_FFINTFC_ST2_FIFOHOLD_CLEAR;
  VIDEOREG(NV_PGRAPH_INTR) = intr;
  VIDEOREG(NV_PGRAPH_FIFO) = NV_PGRAPH_FIFO_ACCESS_ENABLE;
  const bool recovered = WaitForIdle(1000);
  const uint32_t clear_value_after = VIDEOREG(kPgraphColorClearValue);
  const uint32_t intr_after = VIDEOREG(NV_PGRAPH_INTR);
  const uint32_t pfifo_intr = VIDEOREG(NV_PFIFO_INTR_0);
  VIDEOREG(NV_PGRAPH_INTR) = intr_after;
  VIDEOREG(NV_PFIFO_INTR_0) = pfifo_intr;
  VIDEOREG(NV_PGRAPH_INTR_EN) = pgraph_intr_en;
  VIDEOREG(NV_PFIFO_INTR_EN_0) = pfifo_intr_en;

  TEST_INFO_EX(
      TestFields("ctx_control_written", Hex32(ctx_control_written), "intr",
                 Hex32(intr), "nsource", Hex32(nsource), "trapped_addr",
                 Hex32(trapped_addr), "trapped_data", Hex32(trapped_data),
                 "status", Hex32(status), "idle", static_cast<uint32_t>(idle),
                 "colorclearvalue", Hex32(clear_value)),
      "channel invalid: CTX_CONTROL written %08X; INTR %08X, NSOURCE %08X, "
      "trapped %08X/%08X, STATUS %08X, idle %d, COLORCLEARVALUE %08X "
      "(batch value %08X).",
      ctx_control_written, intr, nsource, trapped_addr, trapped_data, status,
      idle, clear_value, kMarker);
  LogCtxRegs("channel invalid", during);
  const CtxRegs after = ReadCtxRegs();
  LogCtxRegs("channel valid again", after);
  TEST_INFO_EX(
      TestFields("recovered", static_cast<uint32_t>(recovered),
                 "ctx_control_readback", Hex32(ctx_control_readback),
                 "colorclearvalue", Hex32(clear_value_after), "intr_after",
                 Hex32(intr_after), "pfifo_intr", Hex32(pfifo_intr)),
      "channel valid again: CTX_CONTROL read %08X right after writing "
      "%08X; idle %d, COLORCLEARVALUE %08X, then cleared PGRAPH INTR %08X, "
      "PFIFO INTR %08X.",
      ctx_control_readback, kCtxControlPbkitLoaded, recovered,
      clear_value_after, intr_after, pfifo_intr);

  if (!recovered || clear_value_after != kMarker) {
    TEST_FAIL(
        "PGRAPH did not take the method after the channel was made valid; "
        "parking (STATUS %08X, DMA_GET %08X, DMA_PUT %08X).",
        VIDEOREG(NV_PGRAPH_STATUS), VIDEOREG(NV_PFIFO_CACHE1_DMA_GET),
        VIDEOREG(NV_PFIFO_CACHE1_DMA_PUT));
    while (true) {
      Sleep(1000);
    }
  }
  return true;
}
