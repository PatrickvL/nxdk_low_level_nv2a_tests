#include "test_pfifo_cache1_status_flags.h"

#include "pfifo_test_common.h"
#include "test_log.h"

namespace {

constexpr uint32_t kStatusFlags =
    kCache1StatusHighMarkFull | NV_PFIFO_CACHE1_STATUS_LOW_MARK_EMPTY;
//! Every distance PUT can be ahead of GET (PUT/GET are 8-bit entry indices).
constexpr uint32_t kNumDistances = 256;
constexpr uint32_t kMaxLoggedMismatches = 8;

struct Sample {
  uint32_t put;
  uint32_t status;
};

uint32_t ExpectedFlags(uint32_t entries) {
  if (entries == 0) {
    return NV_PFIFO_CACHE1_STATUS_LOW_MARK_EMPTY;
  }
  return entries == 128 ? kCache1StatusHighMarkFull : 0;
}

}  // namespace

bool TestPfifoCache1StatusFlags::Test() {
  if (!PreparePfifoIdle()) {
    TEST_FAIL("PFIFO did not drain before the test.");
    return false;
  }

  const uint32_t caches = VIDEOREG(NV_PFIFO_CACHES);
  const uint32_t push0 = VIDEOREG(NV_PFIFO_CACHE1_PUSH0);
  const uint32_t dma_push = VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH);
  const uint32_t pull0 = VIDEOREG(NV_PFIFO_CACHE1_PULL0);
  VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_ALL_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_PULL0) =
      pull0 & ~NV_PFIFO_CACHE1_PULL0_ACCESS_ENABLE;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) =
      dma_push & ~NV_PFIFO_CACHE1_DMA_PUSH_ACCESS_ENABLE;
  VIDEOREG(NV_PFIFO_CACHE1_PUSH0) =
      push0 & ~NV_PFIFO_CACHE1_PUSH0_ACCESS_ENABLE;

  const uint32_t put = VIDEOREG(NV_PFIFO_CACHE1_PUT);
  const uint32_t get = VIDEOREG(NV_PFIFO_CACHE1_GET);
  const bool started_empty = put == get;
  static Sample samples[kNumDistances];
  if (started_empty) {
    for (uint32_t i = 0; i < kNumDistances; ++i) {
      VIDEOREG(NV_PFIFO_CACHE1_PUT) =
          (get + i * 4) & NV_PFIFO_CACHE1_PUT_ADDRESS;
      samples[i].put = VIDEOREG(NV_PFIFO_CACHE1_PUT);
      samples[i].status = VIDEOREG(NV_PFIFO_CACHE1_STATUS);
    }
    // PUT must be back at GET before the puller can see the fake entries.
    VIDEOREG(NV_PFIFO_CACHE1_PUT) = put;
  }
  const uint32_t restored_status = VIDEOREG(NV_PFIFO_CACHE1_STATUS);
  VIDEOREG(NV_PFIFO_CACHE1_PUSH0) = push0;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = dma_push;
  VIDEOREG(NV_PFIFO_CACHE1_PULL0) = pull0;
  VIDEOREG(NV_PFIFO_CACHES) = caches;

  if (!started_empty) {
    TEST_FAIL("CACHE1 was not empty before the test (PUT %08X, GET %08X).", put,
              get);
    return false;
  }

  bool pass = true;
  uint32_t mismatches = 0;
  for (uint32_t i = 0; i < kNumDistances; ++i) {
    const Sample& sample = samples[i];
    const uint32_t entries = Cache1Entries(sample.put, get);
    const uint32_t flags = sample.status & kStatusFlags;
    if (entries == i && flags == ExpectedFlags(i)) {
      continue;
    }
    pass = false;
    if (++mismatches <= kMaxLoggedMismatches) {
      TEST_FAIL_EX(
          TestFields("entries", i, "get", Hex32(get), "put", Hex32(sample.put),
                     "entries_from_put", entries, "cache1_status",
                     Hex32(sample.status)),
          "%u entries: PUT %08X, CACHE1_STATUS %08X, expected flags %08X.", i,
          sample.put, sample.status, ExpectedFlags(i));
    }
  }
  if (pass) {
    TEST_PASS_EX(
        TestFields("get", Hex32(get), "status_0", Hex32(samples[0].status),
                   "status_127", Hex32(samples[127].status), "status_128",
                   Hex32(samples[128].status), "status_129",
                   Hex32(samples[129].status)),
        "All %u PUT distances read back; CACHE1_STATUS is empty only at 0 "
        "entries and full only at 128.",
        kNumDistances);
  } else {
    TEST_FAIL("%u of %u PUT distances mismatched.", mismatches, kNumDistances);
  }

  if (!(restored_status & NV_PFIFO_CACHE1_STATUS_LOW_MARK_EMPTY) ||
      !WaitForPfifoDrained(1000)) {
    TEST_FAIL("CACHE1 not empty after restoring PUT (STATUS %08X).",
              restored_status);
    pass = false;
  }
  return pass;
}
