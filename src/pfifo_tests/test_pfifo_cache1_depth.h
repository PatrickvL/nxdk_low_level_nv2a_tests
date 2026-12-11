#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_CACHE1_DEPTH_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_CACHE1_DEPTH_H

//! Measures how many method entries CACHE1 holds when the puller is stopped.
//!
//! The puller is disabled (NV_PFIFO_CACHE1_PULL0 = 0) and one batch of
//! kBatchWords NV097_NO_OPERATION data words behind a single non-incrementing
//! header is kicked. The pusher moves words into CACHE1 until it is full and
//! then stalls. The registers are read once DMA_GET has stopped moving, then
//! the puller is re-enabled.
//!
//! Validates that:
//! 1. With the puller stopped the pusher stalls before reaching DMA_PUT (CACHE1
//!    has a finite depth smaller than kBatchWords).
//! 2. NV_PFIFO_CACHE1_STATUS reports CACHE1 full (bit 8) and not empty (bit 4)
//!    while stalled.
//! 3. Re-enabling the puller drains the batch completely (DMA_GET reaches
//!    DMA_PUT and CACHE1 becomes empty).
//!
//! Records (as fields): the CACHE1 entry count derived from DMA_GET (words
//! fetched minus the header), the raw CACHE1_PUT / CACHE1_GET / DMA_STATE /
//! DMA_PUSH values and the remaining method count from DMA_STATE bits 28:18.
struct TestPfifoCache1Depth {
  static constexpr const char* Name() { return "PFIFO CACHE1 Depth"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_CACHE1_DEPTH_H
