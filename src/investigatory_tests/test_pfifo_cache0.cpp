#include "test_pfifo_cache0.h"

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
constexpr uint32_t kPgraphColorClearValue = 0x40186C;
constexpr uint32_t kPfifoIntrCacheError = 0x00000001;
constexpr uint32_t kPfifoIntrRunout = 0x00000010;
constexpr uint32_t kPullAccess = 0x00000001;
constexpr uint32_t kPushAccess = 0x00000001;
constexpr uint32_t kSubchShift = 13;
constexpr DWORD kPullTimeoutMs = 50;

struct Reg {
  uint32_t offset;
  const char* name;
};

constexpr Reg kCache0Regs[] = {
    {kCache0Push0, "PUSH0"},   {kCache0Push1, "PUSH1"},
    {kCache0Put, "PUT"},       {kCache0Status, "STATUS"},
    {kCache0Pull0, "PULL0"},   {kCache0Pull1, "PULL1"},
    {kCache0Hash, "HASH"},     {kCache0Get, "GET"},
    {kCache0Engine, "ENGINE"}, {kCache0Addr, "ADDR"},
    {kCache0Data, "DATA"},
};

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

//! Clears the PFIFO interrupt bits in `bits` that are pending now but were
//! not pending in `before`, and returns the ones it cleared.
uint32_t ClearNewPfifoIntr(uint32_t before, uint32_t bits) {
  const uint32_t fresh = VIDEOREG(NV_PFIFO_INTR_0) & ~before & bits;
  if (fresh) {
    VIDEOREG(NV_PFIFO_INTR_0) = fresh;
  }
  return fresh;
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
  VIDEOREG(kCache0Pull0) = 0;
  VIDEOREG(kCache0Push1) = VIDEOREG(NV_PFIFO_CACHE1_PUSH1) & 0x1F;
  VIDEOREG(kCache0Pull1) = VIDEOREG(NV_PFIFO_CACHE1_PULL1);
  VIDEOREG(kCache0Hash) = VIDEOREG(NV_PFIFO_CACHE1_HASH);
  VIDEOREG(kCache0Engine) = VIDEOREG(kCache1Engine);
  VIDEOREG(kCache0Addr) =
      (SUBCH_3D << kSubchShift) | NV097_SET_COLOR_CLEAR_VALUE;
  VIDEOREG(kCache0Data) = value;
  const uint32_t get = VIDEOREG(kCache0Get);
  VIDEOREG(kCache0Put) = get + 4;
  r.put = VIDEOREG(kCache0Put);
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

}  // namespace

bool TestPfifoCache0Registers::Test() {
  if (!PreparePfifoIdle()) {
    TEST_FAIL("PFIFO did not drain before the test.");
    return false;
  }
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

  for (uint32_t i = 0; i < std::size(kCache0Regs); ++i) {
    TEST_INFO_EX(
        TestFields("register", kCache0Regs[i].name, "offset",
                   Hex32(kCache0Regs[i].offset), "initial",
                   Hex32(cache0.values[i]), "write_ones", Hex32(probes[i].ones),
                   "write_zeros", Hex32(probes[i].zeros)),
        "CACHE0 %-6s %08X: initial %08X, ones -> %08X, zeros -> %08X",
        kCache0Regs[i].name, kCache0Regs[i].offset, cache0.values[i],
        probes[i].ones, probes[i].zeros);
  }
  TEST_INFO_EX(TestFields("status_put_get_plus_4", Hex32(status_one_ahead),
                          "status_restored", Hex32(status_restored)),
               "CACHE0 STATUS with PUT = GET + 4: %08X; restored: %08X",
               status_one_ahead, status_restored);
  return CheckPfifoHealthy(0xFF000000);
}

bool TestPfifoCache0Inject::Test() {
  if (!PreparePfifoIdle()) {
    TEST_FAIL("PFIFO did not drain before the test.");
    return false;
  }
  PfifoSaved pfifo;
  pfifo.Save();
  Cache0Saved cache0;
  cache0.Save();
  const uint32_t original = VIDEOREG(kPgraphColorClearValue);
  const uint32_t value = original ^ 0x5AA5C33C;
  const uint32_t intr_before = VIDEOREG(NV_PFIFO_INTR_0);

  VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_ALL_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_PULL0) = pfifo.pull0 & ~kPullAccess;
  VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = pfifo.push0 & ~kPushAccess;
  const InjectResult r = InjectThroughCache0(value);
  cache0.Restore();
  pfifo.Restore();
  const uint32_t cleared =
      ClearNewPfifoIntr(intr_before, kPfifoIntrCacheError | kPfifoIntrRunout);

  LogInject(r, value);
  if (cleared) {
    TEST_INFO("Cleared new PFIFO interrupts %08X.", cleared);
  }
  return CheckPfifoHealthy(original);
}

bool TestPfifoCache0InjectWithCache1Pending::Test() {
  if (!PreparePfifoIdle()) {
    TEST_FAIL("PFIFO did not drain before the test.");
    return false;
  }
  const uint32_t original = VIDEOREG(kPgraphColorClearValue);
  const uint32_t cache1_value = original ^ 0x11111111;
  const uint32_t cache0_value = original ^ 0x22222222;
  const uint32_t intr_before = VIDEOREG(NV_PFIFO_INTR_0);
  PfifoSaved pfifo;
  pfifo.Save();
  Cache0Saved cache0;
  cache0.Save();

  // Queue the CACHE1 entry with its puller stopped.
  VIDEOREG(NV_PFIFO_CACHE1_PULL0) = pfifo.pull0 & ~kPullAccess;
  uint32_t* p = pb_begin();
  *p++ = (1 << 18) | (SUBCH_3D << kSubchShift) | NV097_SET_COLOR_CLEAR_VALUE;
  *p++ = cache1_value;
  const uint32_t end_put = PushbufferOffset(p);
  pb_end(p);
  const bool queued = WaitForReg(NV_PFIFO_CACHE1_DMA_GET, end_put);
  const uint32_t cache1_entries = Cache1Entries(VIDEOREG(NV_PFIFO_CACHE1_PUT),
                                                VIDEOREG(NV_PFIFO_CACHE1_GET));

  VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_ALL_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = pfifo.push0 & ~kPushAccess;
  const InjectResult r = InjectThroughCache0(cache0_value);
  cache0.Restore();
  // Restoring re-enables the CACHE1 puller.
  pfifo.Restore();
  const bool drained = WaitForPfifoDrained(1000);
  const uint32_t clear_after_cache1 = VIDEOREG(kPgraphColorClearValue);
  const uint32_t cleared =
      ClearNewPfifoIntr(intr_before, kPfifoIntrCacheError | kPfifoIntrRunout);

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
  if (cleared) {
    TEST_INFO("Cleared new PFIFO interrupts %08X.", cleared);
  }
  if (!drained) {
    TEST_FAIL("CACHE1 did not drain after its puller was re-enabled.");
    return false;
  }
  return CheckPfifoHealthy(original);
}

bool TestPfifoPioRouting::Test() {
  if (!PreparePfifoIdle()) {
    TEST_FAIL("PFIFO did not drain before the test.");
    return false;
  }
  const uint32_t original = VIDEOREG(kPgraphColorClearValue);
  const uint32_t value = original ^ 0x33333333;
  const uint32_t intr_before = VIDEOREG(NV_PFIFO_INTR_0);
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
  const uint32_t cleared =
      ClearNewPfifoIntr(intr_before, kPfifoIntrCacheError | kPfifoIntrRunout);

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
  if (cleared) {
    TEST_INFO("Cleared new PFIFO interrupts %08X.", cleared);
  }
  return CheckPfifoHealthy(original);
}
