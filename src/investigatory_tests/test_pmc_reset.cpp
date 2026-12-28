#include "test_pmc_reset.h"

#include <pbkit/pbkit.h>
#include <windows.h>

#include <iterator>

#include "investigatory_tests/pgraph_error_common.h"
#include "pfifo_tests/pfifo_test_common.h"
#include "pushbuffer.h"
#include "test_log.h"
#include "test_util.h"

using namespace PBKitPlusPlus;

namespace {

constexpr uint32_t kPmcEnablePfifo = 0x00000100;
constexpr uint32_t kPgraphColorClearValue = 0x0040186C;
constexpr DWORD kIdleTimeoutMs = 1000;

struct Reg {
  const char* name;
  uint32_t addr;
  uint32_t after_reset;  //!< Measured on a development kit.
};

//! pb_init's PFIFO registers, in the order it sets them.
constexpr Reg kPfifoRegs[] = {
    {"RAMHT", NV_PFIFO_RAMHT, 0x00000100},
    {"RAMFC", NV_PFIFO_RAMFC, 0x008A0110},
    {"DELAY_0", NV_PFIFO_DELAY_0, 0},
    {"DMA_TIMESLICE", NV_PFIFO_DMA_TIMESLICE, 0x01000000},
    {"SIZE", NV_PFIFO_SIZE, 0},
    {"RUNOUT_PUT", NV_PFIFO_RUNOUT_PUT, 0},
    {"RUNOUT_GET", NV_PFIFO_RUNOUT_GET, 0},
    {"CACHE1_PUT", NV_PFIFO_CACHE1_PUT, 0},
    {"CACHE1_GET", NV_PFIFO_CACHE1_GET, 0},
    {"INTR_EN_0", NV_PFIFO_INTR_EN_0, 0},
    {"MODE", NV_PFIFO_MODE, 0},
    {"DMA", NV_PFIFO_DMA, 0},
    {"CACHE1_PUSH1", NV_PFIFO_CACHE1_PUSH1, 0},
    {"CACHE1_DMA_PUT", NV_PFIFO_CACHE1_DMA_PUT, 0},
    {"CACHE1_DMA_GET", NV_PFIFO_CACHE1_DMA_GET, 0},
    {"CACHE1_DMA_INSTANCE", NV_PFIFO_CACHE1_DMA_INSTANCE, 0},
    {"CACHE1_DMA_CTL", NV_PFIFO_CACHE1_DMA_CTL, 0x80000000},
    {"CACHE1_DMA_STATE", NV_PFIFO_CACHE1_DMA_STATE, 0},
    {"CACHE1_ENGINE", NV_PFIFO_CACHE1_ENGINE, 0},
    {"CACHE1_DMA_FETCH", NV_PFIFO_CACHE1_DMA_FETCH, 0x00006078},
    {"CACHE1_DMA_PUSH", NV_PFIFO_CACHE1_DMA_PUSH, 0x00000100},
    {"CACHE1_PULL0", NV_PFIFO_CACHE1_PULL0, 0},
    {"CACHE1_PUSH0", NV_PFIFO_CACHE1_PUSH0, 0},
    {"CACHES", NV_PFIFO_CACHES, 0},
};
constexpr uint32_t kPfifoRegCount = std::size(kPfifoRegs);

struct Range {
  uint32_t first;
  uint32_t end;
};
constexpr Range kPfifoScan[] = {{0x2000, 0x2800}, {0x3000, 0x3400}};
constexpr Range kPgraphScan = {0x400000, 0x402000};
constexpr uint32_t kPgraphScanWords = 0x2000 / 4;

//! The registers the FIFO hold changes, in the order they are released.
struct FifoHold {
  uint32_t pgraph_fifo;
  uint32_t pull0;
  uint32_t push0;
  uint32_t dma_push;
  uint32_t caches;
};

//! The interrupt enables saved while the test runs.
struct IntrMask {
  uint32_t pfifo;
  uint32_t pgraph;
};

IntrMask MaskInterrupts() {
  IntrMask m{VIDEOREG(NV_PFIFO_INTR_EN_0), VIDEOREG(NV_PGRAPH_INTR_EN)};
  VIDEOREG(NV_PFIFO_INTR_EN_0) = 0;
  VIDEOREG(NV_PGRAPH_INTR_EN) = 0;
  return m;
}

//! Clears pending PFIFO (RUNOUT included) and PGRAPH interrupts, logs them
//! and restores the enables.
void UnmaskInterrupts(const char* label, const IntrMask& m) {
  const uint32_t pfifo = VIDEOREG(NV_PFIFO_INTR_0);
  const uint32_t pgraph = VIDEOREG(NV_PGRAPH_INTR);
  VIDEOREG(NV_PFIFO_INTR_0) = pfifo;
  VIDEOREG(NV_PGRAPH_INTR) = pgraph;
  TEST_INFO_EX(TestFields("case", label, "pfifo_intr", Hex32(pfifo),
                          "pgraph_intr", Hex32(pgraph)),
               "%s: cleared PFIFO INTR %08X, PGRAPH INTR %08X.", label, pfifo,
               pgraph);
  VIDEOREG(NV_PGRAPH_INTR_EN) = m.pgraph;
  VIDEOREG(NV_PFIFO_INTR_EN_0) = m.pfifo;
}

bool WaitForPgraphIdle() {
  const DWORD start = GetTickCount();
  while (VIDEOREG(NV_PGRAPH_STATUS)) {
    if (GetTickCount() - start > kIdleTimeoutMs) {
      return false;
    }
  }
  return true;
}

FifoHold HoldFifo() {
  FifoHold h{VIDEOREG(NV_PGRAPH_FIFO), VIDEOREG(NV_PFIFO_CACHE1_PULL0),
             VIDEOREG(NV_PFIFO_CACHE1_PUSH0),
             VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH), VIDEOREG(NV_PFIFO_CACHES)};
  VIDEOREG(NV_PFIFO_CACHES) = 0;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = 0;
  VIDEOREG(NV_PFIFO_CACHE1_PULL0) = 0;
  VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = 0;
  VIDEOREG(NV_PGRAPH_FIFO) = 0;
  return h;
}

void ReleaseFifo(const FifoHold& h) {
  VIDEOREG(NV_PGRAPH_FIFO) = h.pgraph_fifo;
  VIDEOREG(NV_PFIFO_CACHE1_PULL0) = h.pull0;
  VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = h.push0;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = h.dma_push;
  VIDEOREG(NV_PFIFO_CACHES) = h.caches;
}

//! Idles PFIFO and PGRAPH before a reset. Fails the test if they don't.
bool PrepareIdle(const char* label) {
  if (!PreparePfifoIdle() || !WaitForPgraphIdle()) {
    TEST_FAIL("%s: PFIFO or PGRAPH did not idle; nothing was reset.", label);
    return false;
  }
  return true;
}

void ToggleEnableBit(uint32_t bit, uint32_t* while_off) {
  VIDEOREG(NV_PMC_ENABLE) = VIDEOREG(NV_PMC_ENABLE) & ~bit;
  *while_off = VIDEOREG(NV_PMC_ENABLE);
  VIDEOREG(NV_PMC_ENABLE) = VIDEOREG(NV_PMC_ENABLE) | bit;
}

void LogPmcEnable(const char* label, uint32_t before, uint32_t while_off) {
  const uint32_t after = VIDEOREG(NV_PMC_ENABLE);
  TEST_INFO_EX(TestFields("case", label, "before", Hex32(before), "while_off",
                          Hex32(while_off), "after", Hex32(after)),
               "%s: PMC_ENABLE %08X, while off %08X, after %08X.", label,
               before, while_off, after);
}

//! A pushbuffer batch after the reset: SET_COLOR_CLEAR_VALUE must reach
//! PGRAPH. Parks the CPU if it does not.
bool CheckPushbufferRuns(const char* label, uint32_t marker) {
  TEST_INFO("%s: pushbuffer check starting.", label);
  PgraphRun r;
  RunPgraphBatch(
      [marker] {
        Pushbuffer::Begin();
        Pushbuffer::Push(NV097_SET_COLOR_CLEAR_VALUE, marker);
        Pushbuffer::End();
      },
      &r);
  const uint32_t clear_value = VIDEOREG(kPgraphColorClearValue);
  LogPgraphRun(label, r);
  TEST_INFO_EX(TestFields("case", label, "marker", Hex32(marker),
                          "colorclearvalue", Hex32(clear_value)),
               "%s: wrote %08X, COLORCLEARVALUE reads %08X.", label, marker,
               clear_value);
  if (r.recovered && !r.raised && clear_value == marker) {
    return true;
  }
  TEST_FAIL(
      "%s: the pushbuffer does not run after the reset; parking (PGRAPH "
      "STATUS %08X, DMA_GET %08X, DMA_PUT %08X).",
      label, VIDEOREG(NV_PGRAPH_STATUS), VIDEOREG(NV_PFIFO_CACHE1_DMA_GET),
      VIDEOREG(NV_PFIFO_CACHE1_DMA_PUT));
  ParkWithStalledGpu();
}

uint32_t ScanPfifo(uint32_t* out) {
  uint32_t n = 0;
  for (const auto& range : kPfifoScan) {
    for (uint32_t a = range.first; a < range.end; a += 4) {
      out[n++] = VIDEOREG(a);
    }
  }
  return n;
}

bool IsListedPfifoReg(uint32_t addr) {
  for (const auto& reg : kPfifoRegs) {
    if (reg.addr == addr) {
      return true;
    }
  }
  return false;
}

//! The PGRAPH registers pbkit sets after its own PGRAPH reset, in its order:
//! pb_init (DEBUG_1, 7, 3, 4, 5, 0x400B80-88, 0x400098/9C,
//! CHANNEL_CTX_TABLE), pb_prepare_tiles (TILE/TLIMIT/TSIZE 0-7, ZCOMP 0-7,
//! ZCOMP_OFFSET, CFG0, CFG1, copied from PFB), pb_init again (CTX_SWITCH1-4,
//! CTX_CONTROL, FFINTFC_ST2) and pb_load_gr_ctx (CTX_USER,
//! CHANNEL_CTX_POINTER, then CTX_CONTROL again). Their values from before
//! the reset are written back: CTX_SWITCH1-4, CTX_USER, the pointer and
//! CTX_CONTROL hold what pbkit's context load and object binds left there,
//! not pb_init's first values. DEBUG_0 (pb_init writes NO_RESET, 0),
//! INTR and INTR_EN (cleared and restored separately) and the RDI copies of
//! the tile registers are not in the list.
constexpr uint32_t kPbkitPgraphRegs[] = {
    NV_PGRAPH_DEBUG_1,
    NV_PGRAPH_DEBUG_7,
    NV_PGRAPH_DEBUG_3,
    NV_PGRAPH_DEBUG_4,
    NV_PGRAPH_DEBUG_5,
    NV_PGRAPH_UNKNOWN_400B80,
    NV_PGRAPH_UNKNOWN_400B84,
    NV_PGRAPH_UNKNOWN_400B88,
    NV_PGRAPH_UNKNOWN_400098,
    NV_PGRAPH_UNKNOWN_40009C,
    NV_PGRAPH_CHANNEL_CTX_TABLE,
    NV_PGRAPH_TILE_XBOX + 0x00,
    NV_PGRAPH_TLIMIT_XBOX + 0x00,
    NV_PGRAPH_TSIZE_XBOX + 0x00,
    NV_PGRAPH_TILE_XBOX + 0x10,
    NV_PGRAPH_TLIMIT_XBOX + 0x10,
    NV_PGRAPH_TSIZE_XBOX + 0x10,
    NV_PGRAPH_TILE_XBOX + 0x20,
    NV_PGRAPH_TLIMIT_XBOX + 0x20,
    NV_PGRAPH_TSIZE_XBOX + 0x20,
    NV_PGRAPH_TILE_XBOX + 0x30,
    NV_PGRAPH_TLIMIT_XBOX + 0x30,
    NV_PGRAPH_TSIZE_XBOX + 0x30,
    NV_PGRAPH_TILE_XBOX + 0x40,
    NV_PGRAPH_TLIMIT_XBOX + 0x40,
    NV_PGRAPH_TSIZE_XBOX + 0x40,
    NV_PGRAPH_TILE_XBOX + 0x50,
    NV_PGRAPH_TLIMIT_XBOX + 0x50,
    NV_PGRAPH_TSIZE_XBOX + 0x50,
    NV_PGRAPH_TILE_XBOX + 0x60,
    NV_PGRAPH_TLIMIT_XBOX + 0x60,
    NV_PGRAPH_TSIZE_XBOX + 0x60,
    NV_PGRAPH_TILE_XBOX + 0x70,
    NV_PGRAPH_TLIMIT_XBOX + 0x70,
    NV_PGRAPH_TSIZE_XBOX + 0x70,
    NV_PGRAPH_ZCOMP_XBOX + 0x00,
    NV_PGRAPH_ZCOMP_XBOX + 0x04,
    NV_PGRAPH_ZCOMP_XBOX + 0x08,
    NV_PGRAPH_ZCOMP_XBOX + 0x0C,
    NV_PGRAPH_ZCOMP_XBOX + 0x10,
    NV_PGRAPH_ZCOMP_XBOX + 0x14,
    NV_PGRAPH_ZCOMP_XBOX + 0x18,
    NV_PGRAPH_ZCOMP_XBOX + 0x1C,
    NV_PGRAPH_ZCOMP_OFFSET_XBOX,
    NV_PGRAPH_CFG0_XBOX,
    NV_PGRAPH_CFG1_XBOX,
    NV_PGRAPH_CTX_SWITCH1,
    NV_PGRAPH_CTX_SWITCH2,
    NV_PGRAPH_CTX_SWITCH3,
    NV_PGRAPH_CTX_SWITCH4,
    NV_PGRAPH_CTX_CONTROL,
    NV_PGRAPH_FFINTFC_ST2,
    NV_PGRAPH_CTX_USER,
    NV_PGRAPH_CHANNEL_CTX_POINTER,
    NV_PGRAPH_CTX_CONTROL,
};

bool IsPbkitPgraphReg(uint32_t addr) {
  for (uint32_t reg : kPbkitPgraphRegs) {
    if (reg == addr) {
      return true;
    }
  }
  return false;
}

void ScanPgraph(uint32_t* out) {
  for (uint32_t a = kPgraphScan.first, i = 0; a < kPgraphScan.end;
       a += 4, ++i) {
    out[i] = a == NV_PGRAPH_RDI_DATA ? 0 : VIDEOREG(a);
  }
}

uint32_t g_scan_before[kPgraphScanWords];
uint32_t g_scan_after[kPgraphScanWords];

}  // namespace

bool TestPmcPfifoReset::Test() {
  static constexpr const char* kLabel = "PFIFO reset";
  TEST_INFO("%s: starting.", kLabel);
  if (!PrepareIdle(kLabel)) {
    return false;
  }

  uint32_t saved[kPfifoRegCount];
  uint32_t reset[kPfifoRegCount];
  const IntrMask mask = MaskInterrupts();
  const FifoHold hold = HoldFifo();
  ScanPfifo(g_scan_before);
  for (uint32_t i = 0; i < kPfifoRegCount; ++i) {
    saved[i] = VIDEOREG(kPfifoRegs[i].addr);
  }
  const uint32_t pmc_before = VIDEOREG(NV_PMC_ENABLE);
  uint32_t pmc_off;
  ToggleEnableBit(kPmcEnablePfifo, &pmc_off);
  for (uint32_t i = 0; i < kPfifoRegCount; ++i) {
    reset[i] = VIDEOREG(kPfifoRegs[i].addr);
  }
  const uint32_t scanned = ScanPfifo(g_scan_after);
  for (uint32_t i = 0; i < kPfifoRegCount; ++i) {
    VIDEOREG(kPfifoRegs[i].addr) = saved[i];
  }
  ReleaseFifo(hold);
  UnmaskInterrupts(kLabel, mask);

  LogPmcEnable(kLabel, pmc_before, pmc_off);
  bool ok = true;
  for (uint32_t i = 0; i < kPfifoRegCount; ++i) {
    const auto& reg = kPfifoRegs[i];
    TEST_INFO_EX(
        TestFields("register", reg.name, "addr", Hex32(reg.addr), "saved",
                   Hex32(saved[i]), "after_reset", Hex32(reset[i]), "expected",
                   Hex32(reg.after_reset)),
        "%s (%04X): %08X before, %08X after the reset (expected "
        "%08X).",
        reg.name, reg.addr, saved[i], reset[i], reg.after_reset);
    if (reset[i] != reg.after_reset) {
      TEST_FAIL("%s: expected %08X after the reset, read %08X.", reg.name,
                reg.after_reset, reset[i]);
      ok = false;
    }
  }
  uint32_t i = 0;
  for (const auto& range : kPfifoScan) {
    for (uint32_t a = range.first; a < range.end && i < scanned; a += 4, ++i) {
      if (g_scan_before[i] != g_scan_after[i] && !IsListedPfifoReg(a)) {
        TEST_INFO_EX(
            TestFields("addr", Hex32(a), "before", Hex32(g_scan_before[i]),
                       "after_reset", Hex32(g_scan_after[i])),
            "Not in pb_init's list, not written back: %04X %08X -> "
            "%08X.",
            a, g_scan_before[i], g_scan_after[i]);
      }
    }
  }

  ok &= CheckPushbufferRuns(kLabel, 0x5EF1F0A0);
  return ok;
}

bool TestPmcPgraphReset::Test() {
  static constexpr const char* kLabel = "PGRAPH reset";
  TEST_INFO("%s: starting.", kLabel);
  if (!PrepareIdle(kLabel)) {
    return false;
  }

  const IntrMask mask = MaskInterrupts();
  const FifoHold hold = HoldFifo();
  ScanPgraph(g_scan_before);
  const uint32_t pmc_before = VIDEOREG(NV_PMC_ENABLE);
  uint32_t pmc_off;
  ToggleEnableBit(NV_PMC_ENABLE_PGRAPH_ENABLED, &pmc_off);
  ScanPgraph(g_scan_after);
  const uint32_t fifo_after = VIDEOREG(NV_PGRAPH_FIFO);

  for (uint32_t reg : kPbkitPgraphRegs) {
    VIDEOREG(reg) = g_scan_before[(reg - kPgraphScan.first) / 4];
  }
  uint32_t changed = 0;
  for (uint32_t i = 0; i < kPgraphScanWords; ++i) {
    changed += g_scan_before[i] != g_scan_after[i];
  }
  ReleaseFifo(hold);
  UnmaskInterrupts(kLabel, mask);

  LogPmcEnable(kLabel, pmc_before, pmc_off);
  TEST_INFO_EX(TestFields("changed", changed),
               "%s: %u registers changed (0x400000-0x401FFC).", kLabel,
               changed);
  for (uint32_t i = 0; i < kPgraphScanWords; ++i) {
    if (g_scan_before[i] == g_scan_after[i]) {
      continue;
    }
    const uint32_t a = kPgraphScan.first + i * 4;
    const uint32_t now = a == NV_PGRAPH_RDI_DATA ? 0 : VIDEOREG(a);
    const bool written_back = IsPbkitPgraphReg(a);
    TEST_INFO_EX(
        TestFields("addr", Hex32(a), "before", Hex32(g_scan_before[i]),
                   "after_reset", Hex32(g_scan_after[i]), "written_back",
                   static_cast<uint32_t>(written_back), "now", Hex32(now)),
        "%06X: %08X before, %08X after the reset%s, %08X now.", a,
        g_scan_before[i], g_scan_after[i], written_back ? ", written back" : "",
        now);
  }

  bool ok = true;
  if (fifo_after != NV_PGRAPH_FIFO_ACCESS_ENABLE) {
    TEST_FAIL("%s: expected FIFO 1 after the reset (held at 0), read %08X.",
              kLabel, fifo_after);
    ok = false;
  }
  RestorePbkitTarget();
  ok &= CheckPushbufferRuns(kLabel, 0x5EF1F0A1);
  return ok;
}
