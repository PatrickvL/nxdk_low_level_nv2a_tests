#include "test_pfifo_cache1_depth.h"

#include <cassert>

#include "pfifo_test_common.h"
#include "pushbuffer.h"
#include "test_log.h"

namespace {

constexpr uint32_t kBatchWords = 1024;
//! Consecutive identical DMA_GET reads, after DMA_GET first moves, that count
//! as a stalled pusher.
constexpr uint32_t kStableReads = 100000;
constexpr DWORD kStallTimeoutMs = 500;
//! The most entries the pusher queues in CACHE1.
constexpr uint32_t kMaxPushedEntries = 127;

//! The CACHE1 entries queued when the pusher stalls on a batch starting at
//! `start_get`. Words reach CACHE1 in 8-byte-aligned pairs, and a pair is only
//! taken if CACHE1 then holds at most kMaxPushedEntries entries. The header
//! is not an entry, so its pair adds one entry if it is 8-byte aligned and
//! none otherwise.
uint32_t ExpectedEntries(uint32_t start_get) {
  uint32_t entries = (start_get & 4) ? 0 : 1;
  while (entries + 2 <= kMaxPushedEntries) {
    entries += 2;
  }
  return entries;
}

//! Submits `words` words (one NOP header and its data) and waits for PFIFO to
//! consume them, offsetting the next pb_begin() by `words` * 4 bytes.
bool SubmitLeadIn(uint32_t words) {
  assert(words >= 2);
  uint32_t* p = pb_begin();
  *p++ = NonIncrementingHeader(NV097_NO_OPERATION, words - 1);
  for (uint32_t i = 1; i < words; ++i) {
    *p++ = 0;
  }
  pb_end(p);
  return WaitForPfifoDrained(1000);
}

bool RunDepthProbe(uint32_t lead_in_words) {
  if (!PreparePfifoIdle() || (lead_in_words && !SubmitLeadIn(lead_in_words))) {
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
    if (get == start_get) {
      continue;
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

  const uint32_t words_fetched = (s.dma_get - start_get) / 4;
  const uint32_t entries_from_dma_get = words_fetched ? words_fetched - 1 : 0;
  const uint32_t cache1_entries = Cache1Entries(s.cache1_put, s.cache1_get);
  const uint32_t expected_entries = ExpectedEntries(start_get);
  const uint32_t remaining_count = (s.dma_state >> 18) & 0x7FF;
  const LogFields fields = TestFields(
      "batch_words", kBatchWords, "expected_entries", expected_entries,
      "start_get", Hex32(start_get), "end_put", Hex32(end_put), "dma_get",
      Hex32(s.dma_get), "dma_put", Hex32(s.dma_put), "entries_from_dma_get",
      entries_from_dma_get, "cache1_entries", cache1_entries, "cache1_put",
      Hex32(s.cache1_put), "cache1_get", Hex32(s.cache1_get), "cache1_status",
      Hex32(s.cache1_status), "dma_state", Hex32(s.dma_state),
      "dma_state_method_count", remaining_count, "dma_push", Hex32(s.dma_push),
      "pull0_stopped", Hex32(s.pull0));
  TEST_INFO_EX(fields,
               "Stalled state: DMA_GET %08X (start %08X, put %08X), CACHE1 "
               "PUT %08X GET %08X (%u entries) STATUS %08X",
               s.dma_get, start_get, end_put, s.cache1_put, s.cache1_get,
               cache1_entries, s.cache1_status);

  bool pass = true;
  if (s.dma_get == start_get) {
    TEST_FAIL("Pusher never fetched from the batch (DMA_GET %08X).", s.dma_get);
    pass = false;
  } else if (!stalled || s.dma_get == end_put) {
    TEST_FAIL(
        "Pusher did not stall with the puller stopped (DMA_GET %08X, "
        "DMA_PUT %08X).",
        s.dma_get, end_put);
    pass = false;
  } else if (cache1_entries != expected_entries ||
             entries_from_dma_get != expected_entries ||
             remaining_count != kBatchWords - expected_entries) {
    TEST_FAIL(
        "Pusher stalled with %u CACHE1 entries (%u words past the header, "
        "%u methods remaining), expected %u.",
        cache1_entries, entries_from_dma_get, remaining_count,
        expected_entries);
    pass = false;
  } else {
    TEST_PASS("Pusher stalled after %u CACHE1 entries.", cache1_entries);
  }

  const uint32_t flags =
      s.cache1_status &
      (kCache1StatusHighMarkFull | NV_PFIFO_CACHE1_STATUS_LOW_MARK_EMPTY);
  if (flags) {
    TEST_FAIL(
        "CACHE1_STATUS %08X with %u entries, expected neither empty nor "
        "full.",
        s.cache1_status, cache1_entries);
    pass = false;
  } else {
    TEST_PASS("CACHE1_STATUS %08X: neither empty nor full with %u entries.",
              s.cache1_status, cache1_entries);
  }

  if (!drained) {
    // Pushbuffer::Flush() would wait forever on a stuck PFIFO.
    TEST_FAIL_EX(TestFields("dma_get", Hex32(after.dma_get), "dma_put",
                            Hex32(after.dma_put), "cache1_status",
                            Hex32(after.cache1_status)),
                 "Batch did not drain after re-enabling the puller.");
    return false;
  }
  TEST_PASS("Batch drained after re-enabling the puller.");
  PBKitPlusPlus::Pushbuffer::Flush();
  return pass;
}

}  // namespace

bool TestPfifoCache1Depth::Test() { return RunDepthProbe(0); }

bool TestPfifoCache1DepthStart08::Test() { return RunDepthProbe(2); }

bool TestPfifoCache1DepthStart1C::Test() { return RunDepthProbe(7); }

bool TestPfifoCache1DepthStart24::Test() { return RunDepthProbe(9); }
