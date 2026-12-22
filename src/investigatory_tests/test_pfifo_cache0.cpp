#include "test_pfifo_cache0.h"

#include <initializer_list>
#include <iterator>

#include "pfifo_tests/pfifo_test_common.h"
#include "pushbuffer.h"
#include "test_log.h"

namespace {

// CACHE0 registers (envytools rnndb/fifo/nv4_pfifo.xml, PFIFO at 0x2000).
constexpr uint32_t kCache0Push0 = 0x3000;
constexpr uint32_t kCache0Push1 = 0x3004;
constexpr uint32_t kCache0Put = 0x3010;
constexpr uint32_t kCache0Status = 0x3014;
constexpr uint32_t kCache0Pull0 = 0x3050;
constexpr uint32_t kCache0Pull1 = 0x3054;
constexpr uint32_t kCache0Hash = 0x3058;
constexpr uint32_t kCache0Get = 0x3070;
constexpr uint32_t kCache0Engine = 0x3080;
constexpr uint32_t kCache0Addr = 0x3100;
constexpr uint32_t kCache0Data = 0x3104;
constexpr uint32_t kCache1Engine = 0x3280;
//! NV_PFIFO_RAMRO: BASE in bits 8:1, in units of 512 bytes (envytools
//! rnndb/fifo/nv4_pfifo.xml).
constexpr uint32_t kPfifoRamro = 0x2218;
constexpr uint32_t kPramin = 0x700000;
constexpr uint32_t kPgraphColorClearValue = 0x40186C;
constexpr uint32_t kPullAccess = 0x00000001;
constexpr uint32_t kPushAccess = 0x00000001;
constexpr uint32_t kSubchShift = 13;
//! CACHE1 entries at which its STATUS reads full (TestPfifoCache1StatusFlags).
constexpr uint32_t kCache1Depth = 128;
constexpr DWORD kPullTimeoutMs = 50;
//! Polls of both GET registers after PGRAPH access is enabled again.
constexpr uint32_t kPriorityPolls = 4096;

// Hardware values (abaire, two runs on an Xbox at c008c1f).
constexpr uint32_t kCache0StatusEmpty = 0x00000010;
constexpr uint32_t kCache0StatusFull = 0x00000100;
constexpr uint32_t kCache1StatusOneEntry = 0x00000000;

struct Reg {
  uint32_t offset;
  const char* name;
  //! Hardware read back after writing all ones and all zeros.
  uint32_t ones, zeros;
};

constexpr Reg kCache0Regs[] = {
    {kCache0Push0, "PUSH0", 0x00000001, 0},
    {kCache0Push1, "PUSH1", 0x0000001F, 0},
    {kCache0Put, "PUT", 0x00000004, 0},
    {kCache0Status, "STATUS", kCache0StatusEmpty, kCache0StatusEmpty},
    {kCache0Pull0, "PULL0", 0x00000001, 0},
    {kCache0Pull1, "PULL1", 0x00000003, 0},
    {kCache0Hash, "HASH", 0x0001FFFF, 0},
    {kCache0Get, "GET", 0x00000004, 0},
    {kCache0Engine, "ENGINE", 0x33333333, 0},
    {kCache0Addr, "ADDR", 0x0000FFFC, 0},
    {kCache0Data, "DATA", 0xFFFFFFFF, 0},
};

//! Logs a failure if `actual` differs from the hardware value `expected`.
//! Returns whether they match.
bool Check(const char* what, uint32_t actual, uint32_t expected) {
  if (actual == expected) {
    return true;
  }
  TEST_FAIL_EX(TestFields("check", what, "actual", Hex32(actual), "expected",
                          Hex32(expected)),
               "%s: %08X, hardware %08X", what, actual, expected);
  return false;
}

//! The CACHE0 registers a test changes, restored in reverse order of risk:
//! the puller and pusher last.
struct Cache0Saved {
  uint32_t values[std::size(kCache0Regs)];

  void Save() {
    for (uint32_t i = 0; i < std::size(kCache0Regs); ++i) {
      values[i] = VIDEOREG(kCache0Regs[i].offset);
    }
  }

  void Restore() const {
    VIDEOREG(kCache0Pull0) = Get(kCache0Pull0) & ~kPullAccess;
    for (uint32_t i = 0; i < std::size(kCache0Regs); ++i) {
      const uint32_t off = kCache0Regs[i].offset;
      if (off != kCache0Status && off != kCache0Pull0 && off != kCache0Push0) {
        VIDEOREG(off) = values[i];
      }
    }
    VIDEOREG(kCache0Push0) = Get(kCache0Push0);
    VIDEOREG(kCache0Pull0) = Get(kCache0Pull0);
  }

  uint32_t Get(uint32_t offset) const {
    for (uint32_t i = 0; i < std::size(kCache0Regs); ++i) {
      if (kCache0Regs[i].offset == offset) {
        return values[i];
      }
    }
    return 0;
  }
};

//! The CACHE1 / PFIFO control registers a test changes.
struct PfifoSaved {
  uint32_t caches, mode, push0, push1, dma_push, pull0;

  void Save() {
    caches = VIDEOREG(NV_PFIFO_CACHES);
    mode = VIDEOREG(NV_PFIFO_MODE);
    push0 = VIDEOREG(NV_PFIFO_CACHE1_PUSH0);
    push1 = VIDEOREG(NV_PFIFO_CACHE1_PUSH1);
    dma_push = VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH);
    pull0 = VIDEOREG(NV_PFIFO_CACHE1_PULL0);
  }

  void Restore() const {
    VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_ALL_DISABLE;
    VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = 0;
    VIDEOREG(NV_PFIFO_MODE) = mode;
    VIDEOREG(NV_PFIFO_CACHE1_PUSH1) = push1;
    VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = dma_push;
    VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = push0;
    VIDEOREG(NV_PFIFO_CACHE1_PULL0) = pull0;
    VIDEOREG(NV_PFIFO_CACHES) = caches;
  }
};

//! Masks all PFIFO interrupts so pbkit's handler cannot act on them while a
//! test runs.
struct PfifoIntrMasked {
  uint32_t enable, pending_before;

  void Save() {
    enable = VIDEOREG(NV_PFIFO_INTR_EN_0);
    pending_before = VIDEOREG(NV_PFIFO_INTR_0);
    VIDEOREG(NV_PFIFO_INTR_EN_0) = NV_PFIFO_INTR_EN_0_ALL_DISABLE;
  }

  //! Clears the interrupts raised since Save() and restores the mask. Any
  //! RAMRO entry must be discarded first, or RUNOUT is raised again. Returns
  //! the cleared interrupts.
  uint32_t Restore() const {
    const uint32_t fresh = VIDEOREG(NV_PFIFO_INTR_0) & ~pending_before;
    if (fresh) {
      VIDEOREG(NV_PFIFO_INTR_0) = fresh;
    }
    VIDEOREG(NV_PFIFO_INTR_EN_0) = enable;
    return fresh;
  }
};

//! Waits until `reg` reads `value`. Returns false after kPullTimeoutMs.
bool WaitForReg(uint32_t reg, uint32_t value) {
  const DWORD start = GetTickCount();
  while (GetTickCount() - start < kPullTimeoutMs) {
    if (VIDEOREG(reg) == value) {
      return true;
    }
  }
  return VIDEOREG(reg) == value;
}

//! Sets the 3D clear colour through the pushbuffer and waits for it.
bool SetClearValue(uint32_t value) {
  using PBKitPlusPlus::Pushbuffer;
  Pushbuffer::Begin();
  Pushbuffer::Push(NV097_SET_COLOR_CLEAR_VALUE, value);
  Pushbuffer::Push(NV097_WAIT_FOR_IDLE, 0);
  Pushbuffer::End();
  return WaitForPfifoDrained(1000);
}

void LogCleared(uint32_t cleared) {
  if (cleared) {
    TEST_INFO_EX(TestFields("cleared_pfifo_intr", Hex32(cleared)),
                 "Cleared new PFIFO interrupts %08X.", cleared);
  }
}

//! Checks that PFIFO still runs a pushbuffer batch after a test.
bool CheckPfifoHealthy(uint32_t clear_value) {
  if (!SetClearValue(clear_value) ||
      VIDEOREG(kPgraphColorClearValue) != clear_value) {
    TEST_FAIL("PFIFO did not run a pushbuffer batch after the test.");
    return false;
  }
  TEST_PASS("PFIFO runs pushbuffer batches after the test.");
  return true;
}

//! Queues SET_COLOR_CLEAR_VALUE(`value`) in CACHE1 through the pushbuffer with
//! the CACHE1 puller stopped. Returns the CACHE1 entry count.
uint32_t QueueCache1Entry(const PfifoSaved& pfifo, uint32_t value,
                          bool* queued) {
  VIDEOREG(NV_PFIFO_CACHE1_PULL0) = pfifo.pull0 & ~kPullAccess;
  uint32_t* p = pb_begin();
  *p++ = (1 << 18) | (SUBCH_3D << kSubchShift) | NV097_SET_COLOR_CLEAR_VALUE;
  *p++ = value;
  const uint32_t end_put = PushbufferOffset(p);
  pb_end(p);
  *queued = WaitForReg(NV_PFIFO_CACHE1_DMA_GET, end_put);
  return Cache1Entries(VIDEOREG(NV_PFIFO_CACHE1_PUT),
                       VIDEOREG(NV_PFIFO_CACHE1_GET));
}

//! Copies the channel, PULL1, HASH and ENGINE of CACHE1 into CACHE0, so a
//! CACHE0 entry is pulled in the context of pbkit's channel. The CACHE0
//! puller is stopped.
void SetupCache0LikeCache1() {
  VIDEOREG(kCache0Pull0) = 0;
  VIDEOREG(kCache0Push1) =
      VIDEOREG(NV_PFIFO_CACHE1_PUSH1) & NV_PFIFO_CACHE1_PUSH1_CHID;
  VIDEOREG(kCache0Pull1) = VIDEOREG(NV_PFIFO_CACHE1_PULL1);
  VIDEOREG(kCache0Hash) = VIDEOREG(NV_PFIFO_CACHE1_HASH);
  VIDEOREG(kCache0Engine) = VIDEOREG(kCache1Engine);
}

//! Puts SET_COLOR_CLEAR_VALUE(`value`) on the 3D subchannel into CACHE0 by
//! hand, its puller stopped. Returns the new PUT.
uint32_t PutCache0Entry(uint32_t value) {
  SetupCache0LikeCache1();
  VIDEOREG(kCache0Addr) =
      (SUBCH_3D << kSubchShift) | NV097_SET_COLOR_CLEAR_VALUE;
  VIDEOREG(kCache0Data) = value;
  VIDEOREG(kCache0Put) = VIDEOREG(kCache0Get) + 4;
  return VIDEOREG(kCache0Put);
}

struct InjectResult {
  uint32_t put, status_before, get, status, pull0, hash, clear, pgraph_intr,
      pfifo_intr;
  bool drained;
};

//! Puts SET_COLOR_CLEAR_VALUE(`value`) on the 3D subchannel into CACHE0 by
//! hand and enables its puller for kPullTimeoutMs. CACHE1's pusher and puller
//! must be stopped, and NV_PFIFO_CACHES reassignment disabled.
InjectResult InjectThroughCache0(uint32_t value) {
  InjectResult r{};
  r.put = PutCache0Entry(value);
  r.status_before = VIDEOREG(kCache0Status);

  VIDEOREG(kCache0Pull0) = kPullAccess;
  r.drained = WaitForReg(kCache0Get, r.put);
  r.get = VIDEOREG(kCache0Get);
  r.status = VIDEOREG(kCache0Status);
  r.pull0 = VIDEOREG(kCache0Pull0);
  r.hash = VIDEOREG(kCache0Hash);
  r.clear = VIDEOREG(kPgraphColorClearValue);
  r.pgraph_intr = VIDEOREG(NV_PGRAPH_INTR);
  r.pfifo_intr = VIDEOREG(NV_PFIFO_INTR_0);
  VIDEOREG(kCache0Pull0) = 0;
  // Discard an entry the puller did not take.
  VIDEOREG(kCache0Put) = VIDEOREG(kCache0Get);
  return r;
}

void LogInject(const InjectResult& r, uint32_t value) {
  TEST_INFO_EX(
      TestFields("value", Hex32(value), "put", Hex32(r.put), "status_before",
                 Hex32(r.status_before), "drained", r.drained, "get",
                 Hex32(r.get), "status", Hex32(r.status), "pull0",
                 Hex32(r.pull0), "hash", Hex32(r.hash), "colorclearvalue",
                 Hex32(r.clear), "pgraph_intr", Hex32(r.pgraph_intr),
                 "pfifo_intr", Hex32(r.pfifo_intr)),
      "CACHE0 PUT %08X (STATUS %08X) -> GET %08X STATUS %08X PULL0 %08X; "
      "COLORCLEARVALUE %08X (%s); PGRAPH_INTR %08X PFIFO_INTR %08X",
      r.put, r.status_before, r.get, r.status, r.pull0, r.clear,
      r.clear == value ? "delivered" : "not delivered", r.pgraph_intr,
      r.pfifo_intr);
}

//! Checks the hardware result of an injection: full to empty, delivered, no
//! interrupt.
bool CheckInject(const InjectResult& r, uint32_t value,
                 uint32_t pfifo_intr_before) {
  bool ok = true;
  ok &= Check("CACHE0 drained (GET reached PUT)", r.drained, 1);
  ok &= Check("CACHE0 GET after the pull", r.get, r.put);
  ok &= Check("CACHE0 STATUS before the pull", r.status_before,
              kCache0StatusFull);
  ok &= Check("CACHE0 STATUS after the pull", r.status, kCache0StatusEmpty);
  ok &= Check("CACHE0 PULL0 after the pull", r.pull0, kPullAccess);
  ok &= Check("COLORCLEARVALUE after the CACHE0 pull", r.clear, value);
  ok &= Check("PGRAPH_INTR after the CACHE0 pull", r.pgraph_intr, 0);
  ok &= Check("new PFIFO_INTR after the CACHE0 pull",
              r.pfifo_intr & ~pfifo_intr_before, 0);
  return ok;
}

}  // namespace

bool TestPfifoCache0Registers::Test() {
  if (!PreparePfifoIdle()) {
    TEST_FAIL("PFIFO did not drain before the test.");
    return false;
  }
  PfifoIntrMasked intr;
  intr.Save();
  PfifoSaved pfifo;
  pfifo.Save();
  Cache0Saved cache0;
  cache0.Save();
  VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_ALL_DISABLE;
  VIDEOREG(kCache0Pull0) = cache0.Get(kCache0Pull0) & ~kPullAccess;

  struct Probe {
    uint32_t ones, zeros;
  } probes[std::size(kCache0Regs)];
  uint32_t status_one_ahead = 0;
  for (uint32_t i = 0; i < std::size(kCache0Regs); ++i) {
    const uint32_t off = kCache0Regs[i].offset;
    // PULL0 is probed with an empty cache only, so the puller never sees a
    // fake entry.
    VIDEOREG(off) = 0xFFFFFFFF;
    probes[i].ones = VIDEOREG(off);
    VIDEOREG(off) = 0;
    probes[i].zeros = VIDEOREG(off);
    VIDEOREG(off) = cache0.values[i];
    if (off == kCache0Pull0) {
      VIDEOREG(off) = cache0.values[i] & ~kPullAccess;
    }
    if (off == kCache0Put) {
      VIDEOREG(off) = cache0.Get(kCache0Get) + 4;
      status_one_ahead = VIDEOREG(kCache0Status);
      VIDEOREG(off) = cache0.Get(kCache0Put);
    }
  }
  const uint32_t status_restored = VIDEOREG(kCache0Status);
  cache0.Restore();
  pfifo.Restore();
  LogCleared(intr.Restore());

  bool ok = true;
  for (uint32_t i = 0; i < std::size(kCache0Regs); ++i) {
    const Reg& reg = kCache0Regs[i];
    TEST_INFO_EX(
        TestFields("register", reg.name, "offset", Hex32(reg.offset), "initial",
                   Hex32(cache0.values[i]), "write_ones", Hex32(probes[i].ones),
                   "write_zeros", Hex32(probes[i].zeros)),
        "CACHE0 %-6s %08X: initial %08X, ones -> %08X, zeros -> %08X", reg.name,
        reg.offset, cache0.values[i], probes[i].ones, probes[i].zeros);
    if (probes[i].ones != reg.ones || probes[i].zeros != reg.zeros) {
      TEST_FAIL_EX(
          TestFields("register", reg.name, "write_ones", Hex32(probes[i].ones),
                     "expected_ones", Hex32(reg.ones), "write_zeros",
                     Hex32(probes[i].zeros), "expected_zeros",
                     Hex32(reg.zeros)),
          "CACHE0 %s: ones -> %08X, zeros -> %08X; hardware %08X, "
          "%08X",
          reg.name, probes[i].ones, probes[i].zeros, reg.ones, reg.zeros);
      ok = false;
    }
  }
  TEST_INFO_EX(TestFields("status_put_get_plus_4", Hex32(status_one_ahead),
                          "status_restored", Hex32(status_restored)),
               "CACHE0 STATUS with PUT = GET + 4: %08X; restored: %08X",
               status_one_ahead, status_restored);
  ok &= Check("CACHE0 STATUS with PUT = GET + 4", status_one_ahead,
              kCache0StatusFull);
  ok &= Check("CACHE0 STATUS with PUT = GET", status_restored,
              kCache0StatusEmpty);
  return CheckPfifoHealthy(0xFF000000) && ok;
}

bool TestPfifoCache0Inject::Test() {
  if (!PreparePfifoIdle()) {
    TEST_FAIL("PFIFO did not drain before the test.");
    return false;
  }
  PfifoIntrMasked intr;
  intr.Save();
  PfifoSaved pfifo;
  pfifo.Save();
  Cache0Saved cache0;
  cache0.Save();
  const uint32_t original = VIDEOREG(kPgraphColorClearValue);
  const uint32_t value = original ^ 0x5AA5C33C;

  VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_ALL_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_PULL0) = pfifo.pull0 & ~kPullAccess;
  VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = pfifo.push0 & ~kPushAccess;
  const InjectResult r = InjectThroughCache0(value);
  cache0.Restore();
  pfifo.Restore();
  LogCleared(intr.Restore());

  LogInject(r, value);
  const bool ok = CheckInject(r, value, intr.pending_before);
  return CheckPfifoHealthy(original) && ok;
}

bool TestPfifoCache0InjectWithCache1Pending::Test() {
  if (!PreparePfifoIdle()) {
    TEST_FAIL("PFIFO did not drain before the test.");
    return false;
  }
  const uint32_t original = VIDEOREG(kPgraphColorClearValue);
  const uint32_t cache1_value = original ^ 0x11111111;
  const uint32_t cache0_value = original ^ 0x22222222;
  PfifoIntrMasked intr;
  intr.Save();
  PfifoSaved pfifo;
  pfifo.Save();
  Cache0Saved cache0;
  cache0.Save();

  bool queued = false;
  const uint32_t cache1_entries =
      QueueCache1Entry(pfifo, cache1_value, &queued);

  VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_ALL_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = pfifo.push0 & ~kPushAccess;
  const InjectResult r = InjectThroughCache0(cache0_value);
  cache0.Restore();
  // Restoring re-enables the CACHE1 puller.
  pfifo.Restore();
  const bool drained = WaitForPfifoDrained(1000);
  const uint32_t clear_after_cache1 = VIDEOREG(kPgraphColorClearValue);
  LogCleared(intr.Restore());

  TEST_INFO_EX(TestFields("queued", queued, "cache1_entries", cache1_entries,
                          "cache1_value", Hex32(cache1_value)),
               "CACHE1 holds %u entries (pusher %s).", cache1_entries,
               queued ? "done" : "still busy");
  LogInject(r, cache0_value);
  TEST_INFO_EX(TestFields("drained", drained, "colorclearvalue",
                          Hex32(clear_after_cache1)),
               "After the CACHE1 puller ran: COLORCLEARVALUE %08X (%s).",
               clear_after_cache1,
               clear_after_cache1 == cache1_value   ? "CACHE1 value"
               : clear_after_cache1 == cache0_value ? "CACHE0 value"
                                                    : "neither");
  if (!drained) {
    TEST_FAIL("CACHE1 did not drain after its puller was re-enabled.");
    return false;
  }
  bool ok = Check("CACHE1 entries before the CACHE0 pull", cache1_entries, 1);
  ok &= Check("COLORCLEARVALUE after the CACHE0 pull", r.clear, cache0_value);
  ok &= Check("COLORCLEARVALUE after CACHE1 drained", clear_after_cache1,
              cache1_value);
  return CheckPfifoHealthy(original) && ok;
}

namespace {

struct PriorityResult {
  bool cache0_first;
  uint32_t cache1_entries, c0_put, c1_put;
  //! GETs while PGRAPH access is off, after both pullers were enabled.
  uint32_t c0_get_blocked, c1_get_blocked;
  //! Poll index and TSC ticks after PGRAPH access was enabled at which each
  //! GET first reached its PUT, or kPriorityPolls if it never did in the loop.
  uint32_t c0_poll, c1_poll;
  uint64_t c0_ticks, c1_ticks;
  bool drained;
  uint32_t clear;
};

//! Queues one entry in each cache, blocks PGRAPH FIFO access, enables both
//! pullers in the given order and then PGRAPH access, and records which cache
//! is pulled first.
PriorityResult RunPriority(bool cache0_first, uint32_t cache0_value,
                           uint32_t cache1_value) {
  PriorityResult r{};
  r.cache0_first = cache0_first;
  PfifoSaved pfifo;
  pfifo.Save();
  Cache0Saved cache0;
  cache0.Save();
  const uint32_t pgraph_fifo = VIDEOREG(NV_PGRAPH_FIFO);

  bool queued = false;
  r.cache1_entries = QueueCache1Entry(pfifo, cache1_value, &queued);
  VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_ALL_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = pfifo.push0 & ~kPushAccess;
  r.c1_put = VIDEOREG(NV_PFIFO_CACHE1_PUT);
  r.c0_put = PutCache0Entry(cache0_value);

  VIDEOREG(NV_PGRAPH_FIFO) = NV_PGRAPH_FIFO_ACCESS_DISABLE;
  const uint32_t c1_pull0 = pfifo.pull0 | kPullAccess;
  if (cache0_first) {
    VIDEOREG(kCache0Pull0) = kPullAccess;
    VIDEOREG(NV_PFIFO_CACHE1_PULL0) = c1_pull0;
  } else {
    VIDEOREG(NV_PFIFO_CACHE1_PULL0) = c1_pull0;
    VIDEOREG(kCache0Pull0) = kPullAccess;
  }
  Sleep(1);
  r.c0_get_blocked = VIDEOREG(kCache0Get);
  r.c1_get_blocked = VIDEOREG(NV_PFIFO_CACHE1_GET);

  r.c0_poll = r.c1_poll = kPriorityPolls;
  const uint64_t start = ReadTsc();
  VIDEOREG(NV_PGRAPH_FIFO) = pgraph_fifo | NV_PGRAPH_FIFO_ACCESS_ENABLE;
  for (uint32_t i = 0; i < kPriorityPolls; ++i) {
    if (r.c0_poll == kPriorityPolls && VIDEOREG(kCache0Get) == r.c0_put) {
      r.c0_poll = i;
      r.c0_ticks = ReadTsc() - start;
    }
    if (r.c1_poll == kPriorityPolls &&
        VIDEOREG(NV_PFIFO_CACHE1_GET) == r.c1_put) {
      r.c1_poll = i;
      r.c1_ticks = ReadTsc() - start;
    }
    if (r.c0_poll != kPriorityPolls && r.c1_poll != kPriorityPolls) {
      break;
    }
  }
  r.drained = WaitForReg(kCache0Get, r.c0_put) &&
              WaitForReg(NV_PFIFO_CACHE1_GET, r.c1_put);
  r.clear = VIDEOREG(kPgraphColorClearValue);

  VIDEOREG(kCache0Pull0) = 0;
  VIDEOREG(NV_PFIFO_CACHE1_PULL0) = pfifo.pull0 & ~kPullAccess;
  VIDEOREG(kCache0Put) = VIDEOREG(kCache0Get);
  VIDEOREG(NV_PFIFO_CACHE1_PUT) = VIDEOREG(NV_PFIFO_CACHE1_GET);
  VIDEOREG(NV_PGRAPH_FIFO) = pgraph_fifo;
  cache0.Restore();
  pfifo.Restore();
  return r;
}

void LogPriority(const PriorityResult& r, uint32_t cache0_value,
                 uint32_t cache1_value) {
  const char* first = r.c0_poll < r.c1_poll   ? "CACHE0"
                      : r.c1_poll < r.c0_poll ? "CACHE1"
                                              : "same poll";
  const char* last = r.clear == cache0_value   ? "CACHE0"
                     : r.clear == cache1_value ? "CACHE1"
                                               : "neither";
  TEST_INFO_EX(
      TestFields(
          "enable_order", r.cache0_first ? "cache0_first" : "cache1_first",
          "cache1_entries", r.cache1_entries, "cache0_put", Hex32(r.c0_put),
          "cache1_put", Hex32(r.c1_put), "cache0_get_blocked",
          Hex32(r.c0_get_blocked), "cache1_get_blocked",
          Hex32(r.c1_get_blocked), "cache0_poll", r.c0_poll, "cache1_poll",
          r.c1_poll, "cache0_ticks", static_cast<uint32_t>(r.c0_ticks),
          "cache1_ticks", static_cast<uint32_t>(r.c1_ticks), "first", first,
          "drained", r.drained, "colorclearvalue", Hex32(r.clear),
          "pulled_last", last),
      "%s puller enabled first: with PGRAPH access off GET CACHE0 %08X "
      "(PUT %08X) CACHE1 %08X (PUT %08X); after: CACHE0 drained at poll %u "
      "(%u ticks), CACHE1 at poll %u (%u ticks) -> %s first; "
      "COLORCLEARVALUE %08X = %s value (pulled last)",
      r.cache0_first ? "CACHE0" : "CACHE1", r.c0_get_blocked, r.c0_put,
      r.c1_get_blocked, r.c1_put, r.c0_poll, static_cast<uint32_t>(r.c0_ticks),
      r.c1_poll, static_cast<uint32_t>(r.c1_ticks), first, r.clear, last);
}

}  // namespace

bool TestPfifoCache0Cache1Priority::Test() {
  if (!PreparePfifoIdle()) {
    TEST_FAIL("PFIFO did not drain before the test.");
    return false;
  }
  const uint32_t original = VIDEOREG(kPgraphColorClearValue);
  const uint32_t cache0_value = original ^ 0x44444444;
  const uint32_t cache1_value = original ^ 0x55555555;
  bool drained = true;
  for (const bool cache0_first : {true, false}) {
    if (!PreparePfifoIdle()) {
      TEST_FAIL("PFIFO did not drain before a round.");
      return false;
    }
    PfifoIntrMasked intr;
    intr.Save();
    const PriorityResult r =
        RunPriority(cache0_first, cache0_value, cache1_value);
    LogCleared(intr.Restore());
    LogPriority(r, cache0_value, cache1_value);
    drained &= r.drained;
  }
  if (!drained) {
    TEST_FAIL("A cache did not drain once PGRAPH access was enabled again.");
  }
  return CheckPfifoHealthy(original) && drained;
}

bool TestPfifoPioRouting::Test() {
  if (!PreparePfifoIdle()) {
    TEST_FAIL("PFIFO did not drain before the test.");
    return false;
  }
  const uint32_t original = VIDEOREG(kPgraphColorClearValue);
  const uint32_t value = original ^ 0x33333333;
  PfifoIntrMasked intr;
  intr.Save();
  PfifoSaved pfifo;
  pfifo.Save();
  Cache0Saved cache0;
  cache0.Save();
  const uint32_t chid = pfifo.push1 & NV_PFIFO_CACHE1_PUSH1_CHID;
  const uint32_t runout_get = VIDEOREG(NV_PFIFO_RUNOUT_GET);

  // Channel to PIO mode, CACHE1 pusher on, its puller off.
  VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_ALL_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_PULL0) = pfifo.pull0 & ~kPullAccess;
  VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = 0;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = 0;
  VIDEOREG(NV_PFIFO_MODE) = pfifo.mode & ~(1u << chid);
  VIDEOREG(NV_PFIFO_CACHE1_PUSH1) = chid;
  VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = kPushAccess;
  VIDEOREG(NV_PFIFO_CACHES) = pfifo.caches;

  const uint32_t c0_put0 = VIDEOREG(kCache0Put);
  const uint32_t c1_put0 = VIDEOREG(NV_PFIFO_CACHE1_PUT);
  VIDEOREG(NV_USER + (chid << 16) + (SUBCH_3D << kSubchShift) +
           NV097_SET_COLOR_CLEAR_VALUE) = value;
  Sleep(1);
  const uint32_t c0_put = VIDEOREG(kCache0Put);
  const uint32_t c0_get = VIDEOREG(kCache0Get);
  const uint32_t c0_status = VIDEOREG(kCache0Status);
  const uint32_t c1_put = VIDEOREG(NV_PFIFO_CACHE1_PUT);
  const uint32_t c1_get = VIDEOREG(NV_PFIFO_CACHE1_GET);
  const uint32_t c1_status = VIDEOREG(NV_PFIFO_CACHE1_STATUS);
  const uint32_t runout_status = VIDEOREG(NV_PFIFO_RUNOUT_STATUS);
  const uint32_t runout_put = VIDEOREG(NV_PFIFO_RUNOUT_PUT);
  const uint32_t pfifo_intr = VIDEOREG(NV_PFIFO_INTR_0);

  // Pull a CACHE1 entry into PGRAPH; discard CACHE0 and RAMRO entries.
  VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_ALL_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = 0;
  VIDEOREG(NV_PFIFO_CACHE1_PULL0) = pfifo.pull0 | kPullAccess;
  const bool cache1_drained = WaitForReg(NV_PFIFO_CACHE1_GET, c1_put);
  const uint32_t clear = VIDEOREG(kPgraphColorClearValue);
  VIDEOREG(NV_PFIFO_CACHE1_PULL0) = pfifo.pull0 & ~kPullAccess;
  VIDEOREG(kCache0Put) = VIDEOREG(kCache0Get);
  VIDEOREG(NV_PFIFO_RUNOUT_GET) = VIDEOREG(NV_PFIFO_RUNOUT_PUT);
  cache0.Restore();
  pfifo.Restore();
  LogCleared(intr.Restore());

  const char* landed = c1_put != c1_put0          ? "CACHE1"
                       : c0_put != c0_put0        ? "CACHE0"
                       : runout_put != runout_get ? "RAMRO"
                                                  : "nowhere";
  TEST_INFO_EX(
      TestFields("chid", chid, "landed", landed, "cache0_put_before",
                 Hex32(c0_put0), "cache0_put", Hex32(c0_put), "cache0_get",
                 Hex32(c0_get), "cache0_status", Hex32(c0_status),
                 "cache1_put_before", Hex32(c1_put0), "cache1_put",
                 Hex32(c1_put), "cache1_get", Hex32(c1_get), "cache1_status",
                 Hex32(c1_status), "runout_status", Hex32(runout_status),
                 "runout_get", Hex32(runout_get), "runout_put",
                 Hex32(runout_put), "pfifo_intr", Hex32(pfifo_intr)),
      "PIO write landed in %s: CACHE0 PUT %08X->%08X STATUS %08X, CACHE1 PUT "
      "%08X->%08X STATUS %08X, RUNOUT PUT %08X (GET %08X) STATUS %08X, "
      "PFIFO_INTR %08X",
      landed, c0_put0, c0_put, c0_status, c1_put0, c1_put, c1_status,
      runout_put, runout_get, runout_status, pfifo_intr);
  TEST_INFO_EX(TestFields("cache1_drained", cache1_drained, "colorclearvalue",
                          Hex32(clear), "value", Hex32(value)),
               "After pulling CACHE1: COLORCLEARVALUE %08X (%s).", clear,
               clear == value ? "delivered" : "not delivered");

  bool ok = Check("CACHE1 PUT after the PIO write", c1_put,
                  (c1_put0 + 4) & NV_PFIFO_CACHE1_PUT_ADDRESS);
  ok &= Check("CACHE1 STATUS after the PIO write", c1_status,
              kCache1StatusOneEntry);
  ok &= Check("CACHE0 PUT after the PIO write", c0_put, c0_put0);
  ok &= Check("RUNOUT PUT after the PIO write", runout_put, runout_get);
  ok &= Check("RUNOUT STATUS after the PIO write", runout_status,
              NV_PFIFO_RUNOUT_STATUS_LOW_MARK_EMPTY);
  ok &= Check("new PFIFO_INTR after the PIO write",
              pfifo_intr & ~intr.pending_before, 0);
  ok &= Check("COLORCLEARVALUE after pulling CACHE1", clear, value);
  return CheckPfifoHealthy(original) && ok;
}

namespace {

struct PioCase {
  const char* name;
  bool cache0_push;
  //! CACHE0_PUSH1 holds the other channel instead of pbkit's.
  bool cache0_other_chid;
  bool cache1_push;
  //! CACHE1 PUT is set kCache1Depth entries ahead of GET before the write.
  bool cache1_full;
  //! The write goes to the other channel's USER area.
  bool write_other_chid;
};

constexpr PioCase kPioCases[] = {
    {"CACHE0 pusher on, CACHE1 pusher on", true, false, true, false, false},
    {"CACHE0 pusher on, CACHE1 pusher off", true, false, false, false, false},
    {"CACHE1 full, CACHE0 pusher off", false, false, true, true, false},
    {"CACHE1 full, CACHE0 pusher on", true, false, true, true, false},
    {"other channel, CACHE0 pusher off", false, false, true, false, true},
    {"other channel, CACHE0 pusher on for pbkit's channel", true, false, true,
     false, true},
    {"other channel, CACHE0 pusher on for the other channel", true, true, true,
     false, true},
};

struct PioResult {
  uint32_t target_chid, c0_put0, c0_put, c0_status, c0_addr, c0_data, c1_put0,
      c1_put, c1_status0, c1_status, runout_put0, runout_put, runout_status,
      pfifo_intr, ramro, ramro_word0, ramro_word1, clear_before_pull, clear;
  const char* landed;
  bool pulled;
};

//! Runs one PIO case and puts PFIFO back to idle with both caches empty and
//! RAMRO discarded. The caller restores the saved registers.
PioResult RunPioCase(const PioCase& c, const PfifoSaved& pfifo,
                     uint32_t value) {
  PioResult r{};
  const uint32_t chid = pfifo.push1 & NV_PFIFO_CACHE1_PUSH1_CHID;
  const uint32_t other = chid ^ 1;
  r.target_chid = c.write_other_chid ? other : chid;

  // Both channels in PIO mode, all pushers and pullers off, no reassignment.
  VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_ALL_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_PULL0) = pfifo.pull0 & ~kPullAccess;
  VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = 0;
  VIDEOREG(kCache0Push0) = 0;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = 0;
  VIDEOREG(NV_PFIFO_MODE) = pfifo.mode & ~((1u << chid) | (1u << other));
  VIDEOREG(NV_PFIFO_CACHE1_PUSH1) = chid;
  SetupCache0LikeCache1();
  VIDEOREG(kCache0Push1) = c.cache0_other_chid ? other : chid;
  VIDEOREG(kCache0Put) = VIDEOREG(kCache0Get);
  const uint32_t c1_get = VIDEOREG(NV_PFIFO_CACHE1_GET);
  if (c.cache1_full) {
    VIDEOREG(NV_PFIFO_CACHE1_PUT) =
        (c1_get + kCache1Depth * 4) & NV_PFIFO_CACHE1_PUT_ADDRESS;
  }
  VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = c.cache1_push ? kPushAccess : 0;
  VIDEOREG(kCache0Push0) = c.cache0_push ? kPushAccess : 0;

  r.c0_put0 = VIDEOREG(kCache0Put);
  r.c1_put0 = VIDEOREG(NV_PFIFO_CACHE1_PUT);
  r.c1_status0 = VIDEOREG(NV_PFIFO_CACHE1_STATUS);
  r.runout_put0 = VIDEOREG(NV_PFIFO_RUNOUT_PUT);
  VIDEOREG(NV_USER + (r.target_chid << 16) + (SUBCH_3D << kSubchShift) +
           NV097_SET_COLOR_CLEAR_VALUE) = value;
  Sleep(1);
  r.c0_put = VIDEOREG(kCache0Put);
  r.c0_status = VIDEOREG(kCache0Status);
  r.c0_addr = VIDEOREG(kCache0Addr);
  r.c0_data = VIDEOREG(kCache0Data);
  r.c1_put = VIDEOREG(NV_PFIFO_CACHE1_PUT);
  r.c1_status = VIDEOREG(NV_PFIFO_CACHE1_STATUS);
  r.runout_put = VIDEOREG(NV_PFIFO_RUNOUT_PUT);
  r.runout_status = VIDEOREG(NV_PFIFO_RUNOUT_STATUS);
  r.pfifo_intr = VIDEOREG(NV_PFIFO_INTR_0);
  r.ramro = VIDEOREG(kPfifoRamro);
  if (r.runout_put != r.runout_put0) {
    const uint32_t entry = kPramin + ((r.ramro & 0x1FE) << 8) +
                           (r.runout_put0 & NV_PFIFO_RUNOUT_PUT_ADDRESS);
    r.ramro_word0 = VIDEOREG(entry);
    r.ramro_word1 = VIDEOREG(entry + 4);
  }
  VIDEOREG(kCache0Push0) = 0;
  VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = 0;

  r.landed = r.c1_put != r.c1_put0           ? "CACHE1"
             : r.c0_put != r.c0_put0         ? "CACHE0"
             : r.runout_put != r.runout_put0 ? "RAMRO"
                                             : "nowhere";
  // Pull a CACHE0 entry, or a CACHE1 entry behind no fake ones, into PGRAPH.
  r.clear_before_pull = VIDEOREG(kPgraphColorClearValue);
  r.clear = r.clear_before_pull;
  if (r.c0_put != r.c0_put0) {
    VIDEOREG(kCache0Pull0) = kPullAccess;
    r.pulled = WaitForReg(kCache0Get, r.c0_put);
    VIDEOREG(kCache0Pull0) = 0;
    r.clear = VIDEOREG(kPgraphColorClearValue);
  } else if (r.c1_put != r.c1_put0 && !c.cache1_full) {
    VIDEOREG(NV_PFIFO_CACHE1_PULL0) = pfifo.pull0 | kPullAccess;
    r.pulled = WaitForReg(NV_PFIFO_CACHE1_GET, r.c1_put);
    VIDEOREG(NV_PFIFO_CACHE1_PULL0) = pfifo.pull0 & ~kPullAccess;
    r.clear = VIDEOREG(kPgraphColorClearValue);
  }

  // Discard what is left.
  VIDEOREG(kCache0Put) = VIDEOREG(kCache0Get);
  VIDEOREG(NV_PFIFO_CACHE1_PUT) = VIDEOREG(NV_PFIFO_CACHE1_GET);
  VIDEOREG(NV_PFIFO_RUNOUT_GET) = VIDEOREG(NV_PFIFO_RUNOUT_PUT);
  return r;
}

void LogPioCase(const PioCase& c, const PioResult& r, uint32_t value) {
  TEST_INFO_EX(
      TestFields("case", c.name, "target_chid", r.target_chid, "landed",
                 r.landed, "cache0_put_before", Hex32(r.c0_put0), "cache0_put",
                 Hex32(r.c0_put), "cache0_status", Hex32(r.c0_status),
                 "cache0_addr", Hex32(r.c0_addr), "cache0_data",
                 Hex32(r.c0_data), "cache1_put_before", Hex32(r.c1_put0),
                 "cache1_put", Hex32(r.c1_put), "cache1_status_before",
                 Hex32(r.c1_status0), "cache1_status", Hex32(r.c1_status),
                 "runout_put_before", Hex32(r.runout_put0), "runout_put",
                 Hex32(r.runout_put), "runout_status", Hex32(r.runout_status),
                 "pfifo_intr", Hex32(r.pfifo_intr), "ramro", Hex32(r.ramro),
                 "ramro_word0", Hex32(r.ramro_word0), "ramro_word1",
                 Hex32(r.ramro_word1), "value", Hex32(value),
                 "colorclearvalue_before_pull", Hex32(r.clear_before_pull),
                 "pulled", r.pulled, "colorclearvalue", Hex32(r.clear)),
      "%s: write to channel %u landed in %s. CACHE0 PUT %08X->%08X STATUS "
      "%08X; CACHE1 PUT %08X->%08X STATUS %08X->%08X; RUNOUT PUT %08X->%08X "
      "STATUS %08X (entry %08X %08X); PFIFO_INTR %08X; COLORCLEARVALUE "
      "%08X before the pull, %08X after (%s)",
      c.name, r.target_chid, r.landed, r.c0_put0, r.c0_put, r.c0_status,
      r.c1_put0, r.c1_put, r.c1_status0, r.c1_status, r.runout_put0,
      r.runout_put, r.runout_status, r.ramro_word0, r.ramro_word1, r.pfifo_intr,
      r.clear_before_pull, r.clear,
      r.clear == value ? "delivered" : "not delivered");
}

}  // namespace

bool TestPfifoPioRoutingCache0::Test() {
  const uint32_t original = VIDEOREG(kPgraphColorClearValue);
  bool healthy = true;
  for (uint32_t i = 0; i < std::size(kPioCases); ++i) {
    if (!PreparePfifoIdle()) {
      TEST_FAIL("PFIFO did not drain before case %u.", i);
      return false;
    }
    const PioCase& c = kPioCases[i];
    const uint32_t value = original ^ (0x01010101 * (i + 1));
    PfifoIntrMasked intr;
    intr.Save();
    PfifoSaved pfifo;
    pfifo.Save();
    Cache0Saved cache0;
    cache0.Save();
    const PioResult r = RunPioCase(c, pfifo, value);
    cache0.Restore();
    pfifo.Restore();
    LogCleared(intr.Restore());
    LogPioCase(c, r, value);
    if (!WaitForPfifoDrained(1000)) {
      TEST_FAIL("PFIFO did not drain after case \"%s\".", c.name);
      healthy = false;
      break;
    }
  }
  return CheckPfifoHealthy(original) && healthy;
}
