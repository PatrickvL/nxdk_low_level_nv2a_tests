#include "test_pfifo_cache1_depth.h"

#include "pfifo_test_common.h"
#include "pushbuffer.h"
#include "test_log.h"

namespace {

constexpr uint32_t kBatchWords = 1024;
//! Consecutive identical DMA_GET reads that count as a stalled pusher.
constexpr uint32_t kStableReads = 100000;
constexpr DWORD kStallTimeoutMs = 500;

}  // namespace

bool TestPfifoCache1Depth::Test() {
  if (!PreparePfifoIdle()) {
    TEST_FAIL("PFIFO did not drain before the test.");
    return false;
  }

  const uint32_t pull0 = VIDEOREG(NV_PFIFO_CACHE1_PULL0);
  VIDEOREG(NV_PFIFO_CACHE1_PULL0) =
      pull0 & ~NV_PFIFO_CACHE1_PULL0_ACCESS_ENABLE;

  uint32_t* p = pb_begin();
  const uint32_t start_get = PushbufferOffset(p);
  *p++ = NonIncrementingHeader(NV097_NO_OPERATION, kBatchWords);
  for (uint32_t i = 0; i < kBatchWords; ++i) {
    *p++ = 0;
  }
  const uint32_t end_put = PushbufferOffset(p);
  pb_end(p);

  // No logging until the puller is enabled again.
  uint32_t last_get = VIDEOREG(NV_PFIFO_CACHE1_DMA_GET);
  uint32_t stable = 0;
  bool stalled = false;
  const DWORD start = GetTickCount();
  while (GetTickCount() - start < kStallTimeoutMs) {
    const uint32_t get = VIDEOREG(NV_PFIFO_CACHE1_DMA_GET);
    if (get != last_get) {
      last_get = get;
      stable = 0;
      continue;
    }
    if (get == end_put) {
      break;
    }
    if (++stable >= kStableReads) {
      stalled = true;
      break;
    }
  }
  const PfifoState s = ReadPfifoState();

  VIDEOREG(NV_PFIFO_CACHE1_PULL0) = pull0;
  const bool drained = WaitForPfifoDrained(1000);
  const PfifoState after = ReadPfifoState();
  PBKitPlusPlus::Pushbuffer::Flush();

  const uint32_t words_fetched = (s.dma_get - start_get) / 4;
  const uint32_t entries = words_fetched ? words_fetched - 1 : 0;
  const uint32_t remaining_count = (s.dma_state >> 18) & 0x7FF;
  const LogFields fields = TestFields(
      "batch_words", kBatchWords, "start_get", Hex32(start_get), "end_put",
      Hex32(end_put), "dma_get", Hex32(s.dma_get), "dma_put", Hex32(s.dma_put),
      "entries_from_dma_get", entries, "cache1_put", Hex32(s.cache1_put),
      "cache1_get", Hex32(s.cache1_get), "cache1_status",
      Hex32(s.cache1_status), "dma_state", Hex32(s.dma_state),
      "dma_state_method_count", remaining_count, "dma_push", Hex32(s.dma_push),
      "pull0_stopped", Hex32(s.pull0));
  TEST_INFO_EX(fields,
               "Stalled state: DMA_GET %08X (start %08X, put %08X), %u "
               "entries, CACHE1 PUT %08X GET %08X STATUS %08X",
               s.dma_get, start_get, end_put, entries, s.cache1_put,
               s.cache1_get, s.cache1_status);

  bool pass = true;
  if (!stalled || s.dma_get == end_put) {
    TEST_FAIL(
        "Pusher did not stall with the puller stopped (DMA_GET %08X, "
        "DMA_PUT %08X).",
        s.dma_get, end_put);
    pass = false;
  } else {
    TEST_PASS("Pusher stalled after %u CACHE1 entries.", entries);
  }

  const bool full = (s.cache1_status & kCache1StatusHighMarkFull) != 0;
  const bool empty =
      (s.cache1_status & NV_PFIFO_CACHE1_STATUS_LOW_MARK_EMPTY) != 0;
  if (full && !empty) {
    TEST_PASS("CACHE1_STATUS %08X reports full while stalled.",
              s.cache1_status);
  } else {
    TEST_FAIL("CACHE1_STATUS %08X while stalled: full %d, empty %d.",
              s.cache1_status, full, empty);
    pass = false;
  }

  if (drained) {
    TEST_PASS("Batch drained after re-enabling the puller.");
  } else {
    TEST_FAIL_EX(TestFields("dma_get", Hex32(after.dma_get), "dma_put",
                            Hex32(after.dma_put), "cache1_status",
                            Hex32(after.cache1_status)),
                 "Batch did not drain after re-enabling the puller.");
    pass = false;
  }
  return pass;
}
