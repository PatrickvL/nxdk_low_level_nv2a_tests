#include "test_pfifo_kick_latency.h"

#include <algorithm>

#include "pfifo_test_common.h"
#include "pushbuffer.h"
#include "test_log.h"

namespace {

constexpr uint32_t kRepeats = 16;
constexpr uint32_t kBatchSizes[] = {1, 16, 256};
//! About 1.4 s at 733 MHz.
constexpr uint64_t kTimeoutTicks = 1000000000ull;

struct Sample {
  uint32_t first_get;
  uint32_t fetched;
  uint32_t empty;
};

//! Kicks one batch and spins on the registers without logging. Returns false
//! on timeout.
bool MeasureOnce(uint32_t batch_words, Sample* out) {
  uint32_t* p = pb_begin();
  const uint32_t start_get = PushbufferOffset(p);
  *p++ = NonIncrementingHeader(NV097_NO_OPERATION, batch_words);
  for (uint32_t i = 0; i < batch_words; ++i) {
    *p++ = 0;
  }
  const uint32_t end_put = PushbufferOffset(p);

  const uint64_t t0 = ReadTsc();
  pb_end(p);
  uint64_t now = t0;
  bool moved = false;
  bool fetched = false;
  while (now - t0 < kTimeoutTicks) {
    const uint32_t get = VIDEOREG(NV_PFIFO_CACHE1_DMA_GET);
    now = ReadTsc();
    if (!moved && get != start_get) {
      moved = true;
      out->first_get = static_cast<uint32_t>(now - t0);
    }
    if (!fetched && get == end_put) {
      fetched = true;
      out->fetched = static_cast<uint32_t>(now - t0);
    }
    if (fetched && (VIDEOREG(NV_PFIFO_CACHE1_STATUS) &
                    NV_PFIFO_CACHE1_STATUS_LOW_MARK_EMPTY)) {
      out->empty = static_cast<uint32_t>(ReadTsc() - t0);
      return true;
    }
  }
  return false;
}

struct Stats {
  uint32_t min;
  uint32_t median;
  uint32_t max;
};

Stats Summarize(uint32_t* values, uint32_t count) {
  std::sort(values, values + count);
  return {values[0], values[count / 2], values[count - 1]};
}

}  // namespace

bool TestPfifoKickLatency::Test() {
  bool pass = true;
  for (uint32_t batch_words : kBatchSizes) {
    if (!PreparePfifoIdle()) {
      TEST_FAIL("PFIFO did not drain before batch size %u.", batch_words);
      return false;
    }

    Sample samples[kRepeats] = {};
    uint32_t completed = 0;
    for (; completed < kRepeats; ++completed) {
      if (!MeasureOnce(batch_words, &samples[completed]) ||
          !WaitForPfifoDrained(1000)) {
        break;
      }
    }

    if (completed < kRepeats) {
      TEST_FAIL("Batch of %u words not consumed (repeat %u).", batch_words,
                completed);
      pass = false;
      continue;
    }

    uint32_t first_get[kRepeats];
    uint32_t fetched[kRepeats];
    uint32_t empty[kRepeats];
    for (uint32_t i = 0; i < kRepeats; ++i) {
      first_get[i] = samples[i].first_get;
      fetched[i] = samples[i].fetched;
      empty[i] = samples[i].empty;
    }
    const Stats g = Summarize(first_get, kRepeats);
    const Stats f = Summarize(fetched, kRepeats);
    const Stats e = Summarize(empty, kRepeats);
    TEST_PASS_EX(
        TestFields("batch_words", batch_words, "repeats", kRepeats,
                   "first_get_min", g.min, "first_get_median", g.median,
                   "first_get_max", g.max, "fetched_min", f.min,
                   "fetched_median", f.median, "fetched_max", f.max,
                   "empty_min", e.min, "empty_median", e.median, "empty_max",
                   e.max),
        "%u words: TSC ticks to first DMA_GET move %u, all fetched %u, "
        "CACHE1 empty %u (medians)",
        batch_words, g.median, f.median, e.median);
  }
  PBKitPlusPlus::Pushbuffer::Flush();
  return pass;
}
