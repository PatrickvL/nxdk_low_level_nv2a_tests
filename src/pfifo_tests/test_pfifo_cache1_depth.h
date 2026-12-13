#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_CACHE1_DEPTH_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_CACHE1_DEPTH_H

//! Measures how many method entries the DMA pusher queues in CACHE1 when the
//! puller is stopped.
//!
//! The puller is disabled (NV_PFIFO_CACHE1_PULL0 access bit cleared) and one
//! batch of kBatchWords NV097_NO_OPERATION data words behind a single
//! non-incrementing header is kicked. The registers are read once DMA_GET has
//! stopped moving, then the puller is re-enabled. This case starts the batch
//! at the (128-byte aligned) pushbuffer head; the TestPfifoCache1DepthStart*
//! cases first consume a short batch so that it starts at other offsets.
//!
//! Measured on hardware: the pusher moves pushbuffer words into CACHE1 in
//! 8-byte aligned pairs and never queues more than 127 of CACHE1's 128
//! entries. The header is not an entry, so a batch whose header is 8-byte
//! aligned (shares its pair with the first data word) stalls with 127 entries,
//! and one whose header is not stalls with 126. DMA_GET stops on an 8-byte
//! boundary, DMA_PUSH reads 0x00000001 (enabled, idle) and DMA_STATE keeps the
//! remaining method count. CACHE1_STATUS reads 0: CACHE1 is neither empty nor
//! full, as the full flag needs all 128 entries (see
//! TestPfifoCache1StatusFlags).
//!
//! Validates that:
//! 1. With the puller stopped the pusher stalls before reaching DMA_PUT, with
//!    127 (header 8-byte aligned) or 126 (header not 8-byte aligned) entries
//!    in CACHE1. The count agrees three ways: CACHE1_PUT - GET, the words
//!    DMA_GET advanced past the header, and kBatchWords minus the method count
//!    left in DMA_STATE.
//! 2. NV_PFIFO_CACHE1_STATUS reports neither empty (bit 4) nor full (bit 8)
//!    while stalled.
//! 3. Re-enabling the puller drains the batch completely (DMA_GET reaches
//!    DMA_PUT and CACHE1 becomes empty).
//!
//! Records (as fields): the raw CACHE1_PUT / CACHE1_GET / CACHE1_STATUS /
//! DMA_STATE / DMA_PUSH values.
struct TestPfifoCache1Depth {
  static constexpr const char* Name() { return "PFIFO CACHE1 Depth"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! TestPfifoCache1Depth with the batch starting 0x08 bytes past a 128-byte
//! boundary (a drained 2-word batch is submitted first). The header is 8-byte
//! but not 32-byte aligned; the pusher stalls with 127 entries, as for an
//! aligned start, so the stall point does not depend on 32-byte fetches.
//!
//! Validates the same behaviors as TestPfifoCache1Depth.
struct TestPfifoCache1DepthStart08 {
  static constexpr const char* Name() {
    return "PFIFO CACHE1 Depth (Start +0x08)";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! TestPfifoCache1Depth with the batch starting 0x1C bytes past a 128-byte
//! boundary (a drained 7-word batch is submitted first). The header is not
//! 8-byte aligned and is the last word of a 32-byte block; the pusher stalls
//! with 126 entries.
//!
//! Validates the same behaviors as TestPfifoCache1Depth.
struct TestPfifoCache1DepthStart1C {
  static constexpr const char* Name() {
    return "PFIFO CACHE1 Depth (Start +0x1C)";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! TestPfifoCache1Depth with the batch starting 0x24 bytes past a 128-byte
//! boundary (a drained 9-word batch is submitted first). The header is not
//! 8-byte aligned; the pusher stalls with 126 entries.
//!
//! Validates the same behaviors as TestPfifoCache1Depth.
struct TestPfifoCache1DepthStart24 {
  static constexpr const char* Name() {
    return "PFIFO CACHE1 Depth (Start +0x24)";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_CACHE1_DEPTH_H
