#include "test_pgraph_class_mmio_probe.h"

#include "pfifo_tests/pfifo_test_common.h"
#include "pushbuffer.h"
#include "test_log.h"

namespace {

constexpr uint32_t kSweepStart = 0x410000;
constexpr uint32_t kSweepEnd = 0x600000;
constexpr uint32_t kBlockSize = 0x2000;
constexpr uint32_t kBlocks = (kSweepEnd - kSweepStart) / kBlockSize;
//! NV097_SET_COLOR_CLEAR_VALUE, whose value PGRAPH keeps in a readable
//! register.
constexpr uint32_t kProbeOffset = NV097_SET_COLOR_CLEAR_VALUE;
constexpr uint32_t kPgraphColorClearValue = 0x40186C;
constexpr uint32_t kPgraphStatus = 0x400700;
constexpr uint32_t kSubchShift = 13;
constexpr uint32_t kPushAccess = 0x00000001;
constexpr uint32_t kMaxLoggedBlocks = 32;
constexpr DWORD kIdleTimeoutMs = 100;

bool WaitForPgraphIdle() {
  const DWORD start = GetTickCount();
  while (GetTickCount() - start < kIdleTimeoutMs) {
    if (!VIDEOREG(kPgraphStatus)) {
      return true;
    }
  }
  return !VIDEOREG(kPgraphStatus);
}

//! Sets the clear colour through the pushbuffer and checks that it arrives.
bool CheckPfifoHealthy(uint32_t clear_value) {
  using PBKitPlusPlus::Pushbuffer;
  Pushbuffer::Begin();
  Pushbuffer::Push(NV097_SET_COLOR_CLEAR_VALUE, clear_value);
  Pushbuffer::Push(NV097_WAIT_FOR_IDLE, 0);
  Pushbuffer::End();
  if (!WaitForPfifoDrained(1000) ||
      VIDEOREG(kPgraphColorClearValue) != clear_value) {
    TEST_FAIL("PFIFO did not run a pushbuffer batch after the sweep.");
    return false;
  }
  TEST_PASS("PFIFO runs pushbuffer batches after the sweep.");
  return true;
}

//! Masks the PFIFO and PGRAPH interrupts so pbkit's handler cannot clear them
//! before the sweep reads them.
struct IntrMasked {
  uint32_t pfifo_en, pgraph_en, pfifo_before, pgraph_before;

  void Save() {
    pfifo_en = VIDEOREG(NV_PFIFO_INTR_EN_0);
    pgraph_en = VIDEOREG(NV_PGRAPH_INTR_EN);
    pfifo_before = VIDEOREG(NV_PFIFO_INTR_0);
    pgraph_before = VIDEOREG(NV_PGRAPH_INTR);
    VIDEOREG(NV_PFIFO_INTR_EN_0) = NV_PFIFO_INTR_EN_0_ALL_DISABLE;
    VIDEOREG(NV_PGRAPH_INTR_EN) = NV_PGRAPH_INTR_EN_ALL_DISABLE;
  }

  //! Clears the interrupts raised since Save() and restores both masks.
  void Restore() const {
    if (const uint32_t fresh = VIDEOREG(NV_PGRAPH_INTR) & ~pgraph_before) {
      VIDEOREG(NV_PGRAPH_INTR) = fresh;
    }
    if (const uint32_t fresh = VIDEOREG(NV_PFIFO_INTR_0) & ~pfifo_before) {
      VIDEOREG(NV_PFIFO_INTR_0) = fresh;
    }
    VIDEOREG(NV_PGRAPH_INTR_EN) = pgraph_en;
    VIDEOREG(NV_PFIFO_INTR_EN_0) = pfifo_en;
  }
};

//! Switches pbkit's channel between DMA and PIO mode with its pusher stopped.
struct ChannelMode {
  uint32_t caches, mode, push0, push1, dma_push, chid;

  void Save() {
    caches = VIDEOREG(NV_PFIFO_CACHES);
    mode = VIDEOREG(NV_PFIFO_MODE);
    push0 = VIDEOREG(NV_PFIFO_CACHE1_PUSH0);
    push1 = VIDEOREG(NV_PFIFO_CACHE1_PUSH1);
    dma_push = VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH);
    chid = push1 & NV_PFIFO_CACHE1_PUSH1_CHID;
  }

  //! Puts the channel in PIO mode and returns whether MODE and CACHE1_PUSH1
  //! read back as written.
  bool EnterPio(uint32_t* mode_read, uint32_t* push1_read) const {
    VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_ALL_DISABLE;
    VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = 0;
    VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = 0;
    VIDEOREG(NV_PFIFO_MODE) = mode & ~(1u << chid);
    VIDEOREG(NV_PFIFO_CACHE1_PUSH1) = chid;
    VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = kPushAccess;
    VIDEOREG(NV_PFIFO_CACHES) = caches;
    *mode_read = VIDEOREG(NV_PFIFO_MODE);
    *push1_read = VIDEOREG(NV_PFIFO_CACHE1_PUSH1);
    return !(*mode_read & (1u << chid)) && *push1_read == chid;
  }

  void Restore() const {
    VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_ALL_DISABLE;
    VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = 0;
    VIDEOREG(NV_PFIFO_MODE) = mode;
    VIDEOREG(NV_PFIFO_CACHE1_PUSH1) = push1;
    VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = dma_push;
    VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = push0;
    VIDEOREG(NV_PFIFO_CACHES) = caches;
  }
};

struct Hit {
  uint32_t address, value, clear, pgraph_intr, pfifo_intr, pgraph_status;
};

//! Writes `value` to `address`, waits for PGRAPH to go idle and returns what
//! changed. `*clear` is the clear value before the write and is updated.
//! Interrupts the write raised are cleared so the next write is seen.
bool ProbeWrite(uint32_t address, uint32_t value, uint32_t pgraph_fifo,
                uint32_t* clear, Hit* h) {
  const uint32_t pgraph_intr_before = VIDEOREG(NV_PGRAPH_INTR);
  const uint32_t pfifo_intr_before = VIDEOREG(NV_PFIFO_INTR_0);
  VIDEOREG(address) = value;
  WaitForPgraphIdle();
  *h = Hit{address,
           value,
           VIDEOREG(kPgraphColorClearValue),
           VIDEOREG(NV_PGRAPH_INTR),
           VIDEOREG(NV_PFIFO_INTR_0),
           VIDEOREG(kPgraphStatus)};
  const bool hit = h->clear != *clear || h->pgraph_intr != pgraph_intr_before ||
                   h->pfifo_intr != pfifo_intr_before || h->pgraph_status;
  *clear = h->clear;
  if (const uint32_t fresh = h->pgraph_intr & ~pgraph_intr_before) {
    VIDEOREG(NV_PGRAPH_INTR) = fresh;
  }
  if (const uint32_t fresh = h->pfifo_intr & ~pfifo_intr_before) {
    VIDEOREG(NV_PFIFO_INTR_0) = fresh;
  }
  if (VIDEOREG(NV_PGRAPH_FIFO) != pgraph_fifo) {
    VIDEOREG(NV_PGRAPH_FIFO) = pgraph_fifo;
  }
  return hit;
}

void LogHit(const char* what, const Hit& h) {
  TEST_INFO_EX(
      TestFields("what", what, "address", Hex32(h.address), "value",
                 Hex32(h.value), "colorclearvalue", Hex32(h.clear),
                 "method_ran", h.clear == h.value, "pgraph_intr",
                 Hex32(h.pgraph_intr), "pfifo_intr", Hex32(h.pfifo_intr),
                 "pgraph_status", Hex32(h.pgraph_status)),
      "%s %08X <- %08X: COLORCLEARVALUE %08X%s, PGRAPH_INTR %08X, "
      "PFIFO_INTR %08X, PGRAPH_STATUS %08X",
      what, h.address, h.value, h.clear,
      h.clear == h.value ? " (method ran)" : "", h.pgraph_intr, h.pfifo_intr,
      h.pgraph_status);
}

//! Runs the positive control: SET_COLOR_CLEAR_VALUE to the channel's 3D
//! subchannel in the USER area, through ProbeWrite. Returns whether it was
//! detected and ran the method.
bool RunControl(const char* what, uint32_t chid, uint32_t value,
                uint32_t pgraph_fifo, uint32_t* clear) {
  const uint32_t address = NV_USER + (chid << 16) + (SUBCH_3D << kSubchShift) +
                           NV097_SET_COLOR_CLEAR_VALUE;
  Hit h;
  const bool hit = ProbeWrite(address, value, pgraph_fifo, clear, &h);
  LogHit(what, h);
  if (!hit || h.clear != value) {
    TEST_FAIL_EX(TestFields("what", what, "detected", hit, "colorclearvalue",
                            Hex32(h.clear), "value", Hex32(value)),
                 "%s was not detected as a hit that ran the method.", what);
    return false;
  }
  return true;
}

//! Writes `0xC0000000 | block` to kProbeOffset of every block and logs the
//! blocks whose write changed the clear value or raised an interrupt.
bool RunWriteSweep(bool pio_mode) {
  if (!PreparePfifoIdle() || !WaitForPgraphIdle()) {
    TEST_FAIL("PFIFO or PGRAPH did not go idle before the sweep.");
    return false;
  }
  const uint32_t original = VIDEOREG(kPgraphColorClearValue);
  const uint32_t pgraph_fifo = VIDEOREG(NV_PGRAPH_FIFO);
  IntrMasked intr;
  intr.Save();
  ChannelMode channel;
  channel.Save();
  bool controls_ok = true;
  uint32_t clear = original;
  if (pio_mode) {
    uint32_t mode_read, push1_read;
    const bool switched = channel.EnterPio(&mode_read, &push1_read);
    TEST_INFO_EX(TestFields("chid", channel.chid, "mode", Hex32(mode_read),
                            "push1", Hex32(push1_read), "switched", switched),
                 "PIO mode: NV_PFIFO_MODE %08X, CACHE1_PUSH1 %08X (%s).",
                 mode_read, push1_read, switched ? "PIO" : "not switched");
    if (!switched) {
      TEST_FAIL("The channel did not switch to PIO mode.");
      controls_ok = false;
    }
    controls_ok &= RunControl("Control before the sweep", channel.chid,
                              original ^ 0x0F0F0F0F, pgraph_fifo, &clear);
  }

  static Hit hits[kBlocks];
  uint32_t num_hits = 0;
  for (uint32_t block = 0; block < kBlocks; ++block) {
    const uint32_t address = kSweepStart + block * kBlockSize + kProbeOffset;
    const uint32_t value = 0xC0000000 | block;
    TEST_INFO_EX(TestFields("address", Hex32(address), "value", Hex32(value)),
                 "Writing %08X <- %08X", address, value);
    if (ProbeWrite(address, value, pgraph_fifo, &clear, &hits[num_hits])) {
      ++num_hits;
    }
  }

  if (pio_mode) {
    controls_ok &= RunControl("Control after the sweep", channel.chid,
                              original ^ 0xF0F0F0F0, pgraph_fifo, &clear);
  }
  channel.Restore();
  intr.Restore();

  TEST_INFO_EX(TestFields("pio_mode", pio_mode, "blocks", kBlocks, "hits",
                          num_hits, "original_clear", Hex32(original)),
               "%u of %u blocks responded (%s mode).", num_hits, kBlocks,
               pio_mode ? "PIO" : "DMA");
  for (uint32_t i = 0; i < num_hits && i < kMaxLoggedBlocks; ++i) {
    LogHit("Hit", hits[i]);
  }
  return CheckPfifoHealthy(original) && controls_ok;
}

}  // namespace

bool TestPgraphClassMmioReadSweep::Test() {
  if (!PreparePfifoIdle()) {
    TEST_FAIL("PFIFO did not drain before the sweep.");
    return false;
  }
  static uint32_t reads[kBlocks][2];
  for (uint32_t block = 0; block < kBlocks; ++block) {
    const uint32_t base = kSweepStart + block * kBlockSize;
    reads[block][0] = VIDEOREG(base);
    reads[block][1] = VIDEOREG(base + kProbeOffset);
  }

  // The most common value (Boyer-Moore majority vote) is the "nothing here"
  // reading.
  uint32_t common = reads[0][0];
  int votes = 0;
  for (uint32_t block = 0; block < kBlocks; ++block) {
    for (uint32_t v : reads[block]) {
      if (!votes) {
        common = v;
      }
      votes += v == common ? 1 : -1;
    }
  }
  uint32_t odd = 0;
  for (uint32_t block = 0; block < kBlocks; ++block) {
    if (reads[block][0] == common && reads[block][1] == common) {
      continue;
    }
    if (++odd <= kMaxLoggedBlocks) {
      const uint32_t base = kSweepStart + block * kBlockSize;
      TEST_INFO_EX(
          TestFields("base", Hex32(base), "read_0000", Hex32(reads[block][0]),
                     "read_1d90", Hex32(reads[block][1])),
          "%08X: +0000 %08X, +1D90 %08X", base, reads[block][0],
          reads[block][1]);
    }
  }
  TEST_INFO_EX(TestFields("common", Hex32(common), "odd_blocks", odd),
               "%u of %u blocks read other than %08X.", odd, kBlocks, common);
  bool ok = true;
  if (odd) {
    TEST_FAIL_EX(TestFields("common", Hex32(common), "odd_blocks", odd),
                 "%u blocks read other than %08X; on hardware all read the "
                 "same value (00000010).",
                 odd, common);
    ok = false;
  }
  return CheckPfifoHealthy(VIDEOREG(kPgraphColorClearValue)) && ok;
}

bool TestPgraphClassMmioWriteSweep::Test() { return RunWriteSweep(false); }

bool TestPgraphClassMmioWriteSweepPio::Test() { return RunWriteSweep(true); }
