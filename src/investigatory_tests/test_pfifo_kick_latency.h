#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PFIFO_KICK_LATENCY_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PFIFO_KICK_LATENCY_H

//! Measures the delay between a DMA_PUT write (kick) and PFIFO consuming the
//! batch, in CPU TSC ticks (733 MHz on a retail console).
//!
//! For batch sizes of 1, 16 and 256 NV097_NO_OPERATION data words (one
//! non-incrementing header each), kRepeats batches are kicked on an idle
//! PFIFO. Each repeat records the TSC ticks from just before pb_end() (which
//! flushes the write-combine buffer and writes DMA_PUT) until DMA_GET first
//! moves and until DMA_GET reaches DMA_PUT (polling DMA_GET), then until
//! CACHE1 is empty (polling only CACHE1_STATUS). Each sample is taken after
//! the register read that observed the event, so the resolution is one MMIO
//! read, whose cost is measured first and recorded as mmio_read_ticks.
//!
//! This is a measurement: it passes when every batch is consumed before the
//! timeout. The min / median / max per batch size are recorded as fields.
//!
//! Validates that:
//! 1. Every kicked batch is fetched and pulled completely without further
//!    CPU action.
//!
//! Measured on hardware (TSC ticks, min / median / max of 16 repeats; the
//! interval includes pb_end()'s write-combine flush before the DMA_PUT write):
//! | words | first DMA_GET move | all fetched        | CACHE1 empty       |
//! |-------|--------------------|--------------------|--------------------|
//! | 1     | 2108 / 2124 / 2406 | 2108 / 2124 / 2406 | 2564 / 2581 / 3006 |
//! | 16    | 2112 / 2179 / 2195 | 2112 / 2179 / 2195 | 2580 / 2646 / 2657 |
//! | 256   | 2090 / 2157 / 2196 | 3003 / 3075 / 3496 | 3465 / 3533 / 3952 |
//! - One PFIFO register read takes about 396 ticks (~0.54 us), which bounds
//!   the resolution of every column.
//! - The first DMA_GET move is seen about 2100-2200 ticks (~3 us) after the
//!   kick regardless of batch size. For 1 and 16 words that first value is
//!   already DMA_PUT.
//! - 256 words are fetched within about 920 ticks (2-3 reads) of the first
//!   move, so the pusher fetches at least one word per ~3.6 ticks.
//! - CACHE1 reads empty on the first CACHE1_STATUS read after DMA_GET reaches
//!   DMA_PUT: the ~460 ticks between the columns is that read, so the puller
//!   finishes NOPs faster than one register read.
struct TestPfifoKickLatency {
  static constexpr const char* Name() { return "PFIFO Kick Latency"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PFIFO_KICK_LATENCY_H
