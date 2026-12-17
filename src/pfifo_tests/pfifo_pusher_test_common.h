#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_PFIFO_PUSHER_TEST_COMMON_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_PFIFO_PUSHER_TEST_COMMON_H

#include "pfifo_test_common.h"

//! Pushbuffer header for an incrementing method on the 3D subchannel.
static constexpr uint32_t IncrementingHeader(uint32_t method, uint32_t count) {
  return (count << 18) | (SUBCH_3D << 13) | method;
}

static constexpr uint32_t Jump(uint32_t offset) { return offset | 1; }
static constexpr uint32_t OldJump(uint32_t offset) {
  return 0x20000000 | offset;
}
static constexpr uint32_t Call(uint32_t offset) { return offset | 2; }

//! The pusher state recorded by RunPusherBatch().
struct PusherRun {
  bool started;   //!< PFIFO idled and the batch was kicked.
  uint32_t base;  //!< Batch start offset.
  uint32_t put;
  bool raised;   //!< DMA_PUSHER became pending.
  bool drained;  //!< DMA_GET reached DMA_PUT without an error.
  bool moved_after_error;
  PfifoState s;
  uint32_t subroutine;
  uint32_t dcount;
  uint32_t jmp_shadow;
  uint32_t rsvd_shadow;
  uint32_t data_shadow;
  uint32_t intr0;
  bool busy_at_recovery;  //!< DMA_PUSH was still busy when GET was reset.
  bool recovered;
};

//! DMA_STATE bits 31:29, the pusher error code.
static inline uint32_t ErrorCode(const PusherRun& r) {
  return r.s.dma_state >> 29;
}

//! GET relative to the batch start, in words (negative if GET is before it).
static inline int32_t GetWord(const PusherRun& r) {
  return static_cast<int32_t>(r.s.dma_get - r.base) / 4;
}

//! Whether GET lies within the batch, from its first word to DMA_PUT.
static inline bool GetInBatch(const PusherRun& r) {
  return r.s.dma_get >= r.base && r.s.dma_get <= r.put;
}

//! Waits for PFIFO to idle, masks the DMA_PUSHER interrupt (saving
//! NV_PFIFO_INTR_EN_0 in `intr_en`) and returns the batch start, or nullptr
//! if PFIFO did not idle.
uint32_t* BeginPusherBatch(PusherRun* r, uint32_t* intr_en);

//! Waits until the batch raised DMA_PUSHER or drained, records the pusher
//! state and clears the error. No logging happens inside.
void WaitForPusherBatch(PusherRun* r);

//! Restores NV_PFIFO_INTR_EN_0 and checks that PFIFO drains.
bool EndPusherBatch(PusherRun* r, uint32_t intr_en);

//! Kicks the `num_words` words `build(p, base)` writes, with the DMA_PUSHER
//! interrupt masked, and records the pusher state at the error (or once the
//! batch drained). `setup(base)` runs just before the kick and `teardown()`
//! after the error has been cleared. Returns false, with `r->started` unset,
//! if PFIFO did not idle first. No logging happens inside.
template <typename Build, typename Setup, typename Teardown>
bool RunPusherBatch(uint32_t num_words, Build build, Setup setup,
                    Teardown teardown, PusherRun* r) {
  *r = PusherRun{};
  uint32_t intr_en = 0;
  uint32_t* p = BeginPusherBatch(r, &intr_en);
  if (!p) {
    return false;
  }
  r->started = true;
  build(p, r->base);
  r->put = r->base + num_words * 4;
  setup(r->base);
  pb_end(p + num_words);
  WaitForPusherBatch(r);
  teardown();
  return EndPusherBatch(r, intr_en);
}

template <typename Build>
bool RunPusherBatch(uint32_t num_words, Build build, PusherRun* r) {
  return RunPusherBatch(num_words, build, [](uint32_t) {}, [] {}, r);
}

//! Logs every recorded register of `r`.
void LogPusherRun(const char* label, const PusherRun& r);

//! Fails if PFIFO did not idle before the batch, or did not drain after the
//! error was cleared.
bool CheckRecovered(const char* label, const PusherRun& r);

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_PFIFO_PUSHER_TEST_COMMON_H
