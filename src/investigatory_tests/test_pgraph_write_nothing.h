#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_WRITE_NOTHING_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_WRITE_NOTHING_H

//! A draw that writes nothing, with NV_PGRAPH_DEBUG_7 bit 11 set.
//!
//! pbkit already sets that bit: pb_init() writes 0008CFFF to DEBUG_7, and the
//! hardware log shows that value before the test changes it. The error is
//! therefore not specific to this test; any pbkit program may raise it with
//! such a draw. Restoring the saved DEBUG_7 leaves the check on, so a recovery
//! attempt that needs it off must clear bit 11 explicitly.
//!
//! On an Xbox, colour mask 0 with depth and stencil tests off raises
//! LIMIT_COLOR | LIMIT_ZETA (NSOURCE 0x30), trapped at 0x1524 (the last
//! vertex's W) with data 0x3F800000, and PGRAPH then never goes idle, even
//! after the error is cleared. The console needs a power cycle. That case is
//! therefore only built with INCLUDE_HARD_REBOOT_REQUIRED_TESTS (a CMake
//! option, off by default); without it, this suite checks only the cases that
//! drain. The suite runs on its own, and stops at the first case that does
//! not drain:
//!
//! - Each case is announced in the log before it runs.
//! - The cases run in this order: the colour-writing control, depth test on
//!   with depth writes off, stencil test on with stencil writes off, and the
//!   known hang (colour mask 0, depth and stencil off) last, so one run
//!   answers as many open cases as possible.
//! - After the first case that does not drain, one labelled recovery attempt
//!   is made (TryPgraphStateReset(), announced first) and its result logged.
//!   The test then parks: no further case runs and TestRunner's results
//!   screen, which needs a working PGRAPH, is never drawn.
//!
//! The case that hangs is the last "starting" line in the log. If a case
//! before the last hangs, the cases after it need another run with that case
//! removed from kCases.
//!
//! Validates that:
//! 1. The control raises no error and draws its triangle.
//! 2. Depth test on with depth writes off, and stencil test on with stencil
//!    writes off, raise no error and PGRAPH goes idle, although nothing is
//!    written: an enabled depth or stencil test is enough to avoid the error.
//! 3. With INCLUDE_HARD_REBOOT_REQUIRED_TESTS, "nothing written" raises
//!    LIMIT_COLOR | LIMIT_ZETA at 0x1524 with data 0x3F800000.
//!
//! On hardware the recovery attempt does not bring PGRAPH back: one second
//! after it, PFIFO has finished (DMA_GET == DMA_PUT) and INTR is 0, but
//! PGRAPH_STATUS stays 1C004003. The log survives the power cycle.
struct TestPgraphWriteNothingDraw {
  static constexpr const char* Name() { return "PGRAPH Write Nothing Draw"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_WRITE_NOTHING_H
