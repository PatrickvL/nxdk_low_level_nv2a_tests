#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_WRITE_NOTHING_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_WRITE_NOTHING_H

//! A draw that writes nothing, with NV_PGRAPH_DEBUG_7 bit 11 set.
//!
//! On an Xbox, colour mask 0 with depth and stencil tests off raises
//! LIMIT_COLOR | LIMIT_ZETA (NSOURCE 0x30), trapped at 0x1524 (the last
//! vertex's W) with data 0x3F800000, and PGRAPH then never goes idle, even
//! after the error is cleared. The console needs a power cycle. This suite
//! therefore runs on its own, and stops at the first case that does not
//! drain:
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
//! 2. "nothing written" raises LIMIT_COLOR | LIMIT_ZETA at 0x1524 with data
//!    0x3F800000.
//! The depth and stencil cases are logged only: they have no hardware result
//! yet.
struct TestPgraphWriteNothingDraw {
  static constexpr const char* Name() { return "PGRAPH Write Nothing Draw"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_WRITE_NOTHING_H
