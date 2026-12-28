#include "test_pgraph_trapped.h"

#include <pbkit/pbkit.h>
#include <windows.h>

#include "investigatory_tests/pgraph_error_common.h"
#include "pushbuffer.h"
#include "test_log.h"
#include "test_util.h"

using namespace PBKitPlusPlus;

namespace {

constexpr uint32_t kPgraphIntrNotify = NV_PGRAPH_INTR_NOTIFY_PENDING;
constexpr uint32_t kNotifyOrError = kPgraphIntrNotify | kPgraphIntrEnError;
//! A software-method ID that pbkit does not use.
constexpr uint32_t kSoftwareMethodData = 0x5A5A;
//! SET_TEXTURE_PALETTE: RAM offset 0x200040, context DMA A, reserved bits 5:4
//! set (DATA_ERROR at 0x1B20 on hardware).
constexpr uint32_t kBadPaletteWord = 0x00200071;

struct Method {
  uint32_t method;
  uint32_t data;
};

struct Trapped {
  uint32_t addr;
  uint32_t data_low;
  uint32_t data_high;
};

Trapped ReadTrapped() {
  return {VIDEOREG(NV_PGRAPH_TRAPPED_ADDR),
          VIDEOREG(NV_PGRAPH_TRAPPED_DATA_LOW),
          VIDEOREG(NV_PGRAPH_TRAPPED_DATA_HIGH)};
}

//! TRAPPED_ADDR for `method` on pbkit's 3D subchannel and channel.
uint32_t TrappedAddrFor(uint32_t method) {
  const uint32_t channel = VIDEOREG(NV_PFIFO_CACHE1_PUSH1) & 0x1F;
  return method | (SUBCH_3D << 16) | (channel << 20);
}

struct Step {
  PgraphRun run;
  Trapped before;  //!< Read after the batch's leading WAIT_FOR_IDLE.
  Trapped after;
  uint32_t pfifo_intr;  //!< PFIFO interrupts cleared after the batch.
};

//! Runs `methods` as one batch with the PFIFO interrupts and the PGRAPH
//! interrupts in `intr_bits` masked, then clears any new PFIFO interrupt and
//! unmasks. Returns whether PFIFO and PGRAPH went idle.
bool RunStep(const Method* methods, uint32_t count, uint32_t intr_bits,
             Step* s) {
  const uint32_t pfifo_intr_en = VIDEOREG(NV_PFIFO_INTR_EN_0);
  VIDEOREG(NV_PFIFO_INTR_EN_0) = 0;
  Trapped* before = &s->before;
  RunPgraphBatch(
      [methods, count, before] {
        *before = ReadTrapped();
        Pushbuffer::Begin();
        for (uint32_t i = 0; i < count; ++i) {
          Pushbuffer::Push(methods[i].method, methods[i].data);
        }
        Pushbuffer::End();
      },
      &s->run, intr_bits);
  s->after = ReadTrapped();
  s->pfifo_intr = VIDEOREG(NV_PFIFO_INTR_0);
  VIDEOREG(NV_PFIFO_INTR_0) = s->pfifo_intr;
  VIDEOREG(NV_PFIFO_INTR_EN_0) = pfifo_intr_en;
  return s->run.recovered;
}

//! Logs a step with what "every method" and "trapped only" predict.
void LogStep(const char* label, const Method& last, const Step& s) {
  LogPgraphRun(label, s.run);
  const uint32_t every_addr = TrappedAddrFor(last.method);
  TEST_INFO_EX(
      TestFields("case", label, "before_addr", Hex32(s.before.addr),
                 "before_data_low", Hex32(s.before.data_low),
                 "before_data_high", Hex32(s.before.data_high), "after_addr",
                 Hex32(s.after.addr), "after_data_low", Hex32(s.after.data_low),
                 "after_data_high", Hex32(s.after.data_high),
                 "every_method_addr", Hex32(every_addr), "every_method_data",
                 Hex32(last.data), "pfifo_intr", Hex32(s.pfifo_intr)),
      "%s: before %08X/%08X; every method predicts %08X/%08X, trapped only "
      "predicts the values before; measured %08X/%08X (data high %08X).",
      label, s.before.addr, s.before.data_low, every_addr, last.data,
      s.after.addr, s.after.data_low, s.after.data_high);
}

bool CheckNoInterrupt(const char* label, const Step& s) {
  if (!CheckPgraphRecovered(label, s.run)) {
    return false;
  }
  return CheckNoPgraphError(label, s.run);
}

}  // namespace

bool TestPgraphTrappedAfterMethods::Test() {
  struct Case {
    const char* label;
    Method methods[2];
    uint32_t count;
  };
  static constexpr Case kCases[] = {
      {"SET_COLOR_CLEAR_VALUE", {{NV097_SET_COLOR_CLEAR_VALUE, 0x11223344}}, 1},
      {"SET_ZSTENCIL_CLEAR_VALUE, SET_COLOR_CLEAR_VALUE",
       {{NV097_SET_ZSTENCIL_CLEAR_VALUE, 0xAABBCCDD},
        {NV097_SET_COLOR_CLEAR_VALUE, 0x55667788}},
       2},
      {"NO_OPERATION, data 0", {{NV097_NO_OPERATION, 0}}, 1},
  };

  for (const auto& c : kCases) {
    TEST_INFO("%s: starting.", c.label);
    Step s;
    RunStep(c.methods, c.count, kNotifyOrError, &s);
    LogStep(c.label, c.methods[c.count - 1], s);
    if (!CheckNoInterrupt(c.label, s)) {
      return false;
    }
  }
  return true;
}

bool TestPgraphTrappedAfterError::Test() {
  bool ok = true;

  TEST_INFO("palette reserved bits: starting.");
  Step s;
  const Method palette = {NV097_SET_TEXTURE_PALETTE, kBadPaletteWord};
  RunStep(&palette, 1, kPgraphIntrEnError, &s);
  LogStep("palette reserved bits", palette, s);
  if (!CheckPgraphRecovered("palette reserved bits", s.run)) {
    return false;
  }
  ok &= CheckPgraphError("palette reserved bits", s.run, kNsourceDataError,
                         NV097_SET_TEXTURE_PALETTE);
  if (s.run.raised && s.run.trapped_data != kBadPaletteWord) {
    TEST_FAIL("palette reserved bits: expected trapped data %08X, read %08X.",
              kBadPaletteWord, s.run.trapped_data);
    ok = false;
  }

  TEST_INFO("clear value after the error: starting.");
  const Method clear = {NV097_SET_COLOR_CLEAR_VALUE, 0x13579BDF};
  RunStep(&clear, 1, kNotifyOrError, &s);
  LogStep("clear value after the error", clear, s);
  if (!CheckNoInterrupt("clear value after the error", s)) {
    return false;
  }

  TEST_INFO("software method: starting.");
  const Method software = {NV097_NO_OPERATION, kSoftwareMethodData};
  RunStep(&software, 1, kNotifyOrError, &s);
  LogStep("software method", software, s);
  if (!CheckPgraphRecovered("software method", s.run)) {
    return false;
  }
  if (!s.run.raised) {
    TEST_FAIL("software method: expected NOTIFY or ERROR; none raised.");
    ok = false;
  } else if (TrappedMethod(s.run) != NV097_NO_OPERATION ||
             s.run.trapped_data != kSoftwareMethodData) {
    TEST_FAIL("software method: expected %04X/%08X, trapped %04X/%08X.",
              NV097_NO_OPERATION, kSoftwareMethodData, TrappedMethod(s.run),
              s.run.trapped_data);
    ok = false;
  }

  TEST_INFO("clear value after the software method: starting.");
  const Method clear2 = {NV097_SET_COLOR_CLEAR_VALUE, 0x2468ACE0};
  RunStep(&clear2, 1, kNotifyOrError, &s);
  LogStep("clear value after the software method", clear2, s);
  ok &= CheckNoInterrupt("clear value after the software method", s);

  Pushbuffer::Begin();
  Pushbuffer::Push(NV097_SET_TEXTURE_PALETTE, 0);
  Pushbuffer::End();
  return ok;
}
