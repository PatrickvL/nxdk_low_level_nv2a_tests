#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_KICK_LATENCY_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_KICK_LATENCY_H

//! Measures the delay between a DMA_PUT write (kick) and PFIFO consuming the
//! batch, in CPU TSC ticks (733 MHz on a retail console).
//!
//! For batch sizes of 1, 16 and 256 NV097_NO_OPERATION data words (one
//! non-incrementing header each), kRepeats batches are kicked on an idle
//! PFIFO. Each repeat records the TSC ticks from just before pb_end() (which
//! flushes the write-combine buffer and writes DMA_PUT) until DMA_GET first
//! moves, until DMA_GET reaches DMA_PUT, and until CACHE1 is empty again.
//!
//! This is a measurement: it passes when every batch is consumed before the
//! timeout. The min / median / max per batch size are recorded as fields.
//!
//! Validates that:
//! 1. Every kicked batch is fetched and pulled completely without further
//!    CPU action.
struct TestPfifoKickLatency {
  static constexpr const char* Name() { return "PFIFO Kick Latency"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_KICK_LATENCY_H
