#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_CACHE1_STATUS_FLAGS_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_CACHE1_STATUS_FLAGS_H

//! Probes when NV_PFIFO_CACHE1_STATUS reports CACHE1 empty and full.
//!
//! With PFIFO idle, cache reassignment (NV_PFIFO_CACHES) disabled and the
//! pusher (CACHE1_PUSH0, CACHE1_DMA_PUSH) and puller (CACHE1_PULL0) stopped,
//! CACHE1_PUT is written to every distance 0-255 entries ahead of CACHE1_GET
//! and CACHE1_STATUS is read back. PUT is restored to its original value
//! before anything is re-enabled, so the puller never sees the fake entries.
//!
//! Measured on hardware: PUT and GET are 8-bit entry indices (bits 9:2) over a
//! 128-entry CACHE1, so the extra bit distinguishes a full CACHE1 from an
//! empty one. CACHE1_STATUS reads 0x10 (empty) only when PUT == GET and 0x100
//! (full) only when PUT is exactly 128 entries ahead (PUT == GET ^ 0x200).
//! Every other distance reads 0. The DMA pusher never
//! fills CACHE1 that far (see TestPfifoCache1Depth), so the full flag is only
//! reachable by writing PUT.
//!
//! Validates that:
//! 1. CACHE1_PUT reads back every entry index in bits 9:2.
//! 2. CACHE1_STATUS bit 4 (empty) is set only at 0 entries.
//! 3. CACHE1_STATUS bit 8 (full) is set only at exactly 128 entries; every
//!    other distance reports neither flag.
//! 4. Restoring PUT leaves CACHE1 empty and PFIFO idle.
struct TestPfifoCache1StatusFlags {
  static constexpr const char* Name() { return "PFIFO CACHE1 Status Flags"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_CACHE1_STATUS_FLAGS_H
