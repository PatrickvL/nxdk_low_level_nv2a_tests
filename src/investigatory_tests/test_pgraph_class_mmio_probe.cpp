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

struct Hit {
  uint32_t address, value, clear, pgraph_intr, pfifo_intr, pgraph_status;
};

//! Writes `0xC0000000 | block` to kProbeOffset of every block and logs the
//! blocks whose write changed the clear value or raised an interrupt.
bool RunWriteSweep(bool pio_mode) {
  if (!PreparePfifoIdle() || !WaitForPgraphIdle()) {
    TEST_FAIL("PFIFO or PGRAPH did not go idle before the sweep.");
    return false;
  }
  const uint32_t original = VIDEOREG(kPgraphColorClearValue);
  const uint32_t mode = VIDEOREG(NV_PFIFO_MODE);
  const uint32_t push1 = VIDEOREG(NV_PFIFO_CACHE1_PUSH1);
  const uint32_t chid = push1 & NV_PFIFO_CACHE1_PUSH1_CHID;
  const uint32_t pgraph_fifo = VIDEOREG(NV_PGRAPH_FIFO);
  if (pio_mode) {
    VIDEOREG(NV_PFIFO_MODE) = mode & ~(1u << chid);
    VIDEOREG(NV_PFIFO_CACHE1_PUSH1) = chid;
  }

  static Hit hits[kBlocks];
  uint32_t num_hits = 0;
  uint32_t clear = original;
  for (uint32_t block = 0; block < kBlocks; ++block) {
    const uint32_t address = kSweepStart + block * kBlockSize + kProbeOffset;
    const uint32_t value = 0xC0000000 | block;
    const uint32_t pgraph_intr_before = VIDEOREG(NV_PGRAPH_INTR);
    const uint32_t pfifo_intr_before = VIDEOREG(NV_PFIFO_INTR_0);
    VIDEOREG(address) = value;
    WaitForPgraphIdle();
    Hit h{address,
          value,
          VIDEOREG(kPgraphColorClearValue),
          VIDEOREG(NV_PGRAPH_INTR),
          VIDEOREG(NV_PFIFO_INTR_0),
          VIDEOREG(kPgraphStatus)};
    if (h.clear != clear || h.pgraph_intr != pgraph_intr_before ||
        h.pfifo_intr != pfifo_intr_before || h.pgraph_status) {
      hits[num_hits++] = h;
    }
    clear = h.clear;
    // Clear interrupts this write raised so the next one is seen.
    if (const uint32_t fresh = h.pgraph_intr & ~pgraph_intr_before) {
      VIDEOREG(NV_PGRAPH_INTR) = fresh;
    }
    if (const uint32_t fresh = h.pfifo_intr & ~pfifo_intr_before) {
      VIDEOREG(NV_PFIFO_INTR_0) = fresh;
    }
    if (VIDEOREG(NV_PGRAPH_FIFO) != pgraph_fifo) {
      VIDEOREG(NV_PGRAPH_FIFO) = pgraph_fifo;
    }
  }

  if (pio_mode) {
    VIDEOREG(NV_PFIFO_CACHE1_PUSH1) = push1;
    VIDEOREG(NV_PFIFO_MODE) = mode;
  }

  TEST_INFO_EX(TestFields("pio_mode", pio_mode, "blocks", kBlocks, "hits",
                          num_hits, "original_clear", Hex32(original)),
               "%u of %u blocks responded (%s mode).", num_hits, kBlocks,
               pio_mode ? "PIO" : "DMA");
  for (uint32_t i = 0; i < num_hits && i < kMaxLoggedBlocks; ++i) {
    const Hit& h = hits[i];
    TEST_INFO_EX(
        TestFields("address", Hex32(h.address), "value", Hex32(h.value),
                   "colorclearvalue", Hex32(h.clear), "pgraph_intr",
                   Hex32(h.pgraph_intr), "pfifo_intr", Hex32(h.pfifo_intr),
                   "pgraph_status", Hex32(h.pgraph_status)),
        "%08X <- %08X: COLORCLEARVALUE %08X%s, PGRAPH_INTR %08X, "
        "PFIFO_INTR %08X, PGRAPH_STATUS %08X",
        h.address, h.value, h.clear, h.clear == h.value ? " (method ran)" : "",
        h.pgraph_intr, h.pfifo_intr, h.pgraph_status);
  }
  return CheckPfifoHealthy(original);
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
  return CheckPfifoHealthy(VIDEOREG(kPgraphColorClearValue));
}

bool TestPgraphClassMmioWriteSweep::Test() { return RunWriteSweep(false); }

bool TestPgraphClassMmioWriteSweepPio::Test() { return RunWriteSweep(true); }
