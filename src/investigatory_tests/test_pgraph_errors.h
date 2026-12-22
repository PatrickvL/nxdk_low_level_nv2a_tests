#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_ERRORS_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_ERRORS_H

//! Methods and draws that may raise a PGRAPH error.
//!
//! These are measurements: each case runs with the PGRAPH error interrupt
//! masked (pgraph_error_common.h), records whether NV_PGRAPH_INTR raised
//! ERROR, with NSOURCE and the trapped method and data, clears it and logs
//! what each candidate behaviour predicts next to the measured values. The
//! results measured on an Xbox are asserted. Each case is announced in the log
//! first, so that a hang can be traced to it.
//!
//! The draw that writes nothing hangs PGRAPH, so it has its own suite
//! (test_pgraph_write_nothing.h); nothing here runs after it.

//! SET_TEXTURE_PALETTE with offsets aligned to 64 bytes only.
//!
//! The offset field is bits 31:6. XODK names palettes among the resources
//! that need a larger alignment. Each case sends the method for stage 0 and
//! reads NV_PGRAPH_TEXPALETTE0 back. Candidates: a DATA_ERROR at 0x1B20, or
//! the word taken as written (TEXPALETTE0 = data & 0xFFFFFFCD).
//!
//! Validates that:
//! 1. PFIFO drains after every case.
//! 2. Offsets aligned to 64, 128 or 256 bytes are taken as written, with no
//!    error.
//! 3. Setting the reserved bits 5:4 raises DATA_ERROR at 0x1B20, and
//!    TEXPALETTE0 keeps its previous value.
struct TestPgraphTexturePaletteAlignment {
  static constexpr const char* Name() {
    return "PGRAPH Texture Palette Alignment";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! SET_SURFACE_PITCH with a colour or zeta pitch that is not a multiple of 64,
//! on a linear and on a swizzled surface (where the pitch is unused).
//!
//! Candidates: a DATA_ERROR at 0x020C (or at SET_SURFACE_FORMAT for the
//! swizzled cases), or no error. No draw is issued, so a check made only at
//! draw time is not covered.
//!
//! Validates that:
//! 1. PFIFO drains after every case.
//! 2. Every pitch that is not a multiple of 64, colour or zeta, linear or
//!    swizzled, raises DATA_ERROR at 0x020C; the 64-aligned controls do not.
struct TestPgraphSurfacePitchAlignment {
  static constexpr const char* Name() {
    return "PGRAPH Surface Pitch Alignment";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! SET_TEXTURE_CONTROL1 with an image pitch that is not a multiple of 64,
//! after SET_TEXTURE_FORMAT selects a linear, a swizzled or a compressed
//! format. XODK says the pitch is rejected in all cases.
//!
//! Candidates: a DATA_ERROR at 0x1B10 for every format, only for the linear
//! format, or none. No draw is issued, so a check made only at draw time is
//! not covered.
//!
//! Validates that:
//! 1. PFIFO drains after every case.
//! 2. No case raises an error (contrary to XODK).
struct TestPgraphTextureControl1Pitch {
  static constexpr const char* Name() {
    return "PGRAPH Texture Control1 Pitch";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! DRAW_ARRAYS with a start index above 0xFFFF.
//!
//! xemu notes that a start above 0xFFFF raised an exception on an Xbox 1.0.
//! The vertex array holds a triangle at indices 0-2 (box A), 0xFFFD-0xFFFF
//! (box C) and 0x10000-0x10002 (box B), each in its own screen box, and the
//! box centres are read back. Candidates for start 0x10000: a DATA_ERROR at
//! 0x1810 (nothing drawn), the start taken whole (box B), or taken modulo
//! 0x10000 (box A). Start 0 and 0xFFFD are the controls.
//!
//! Validates that:
//! 1. PFIFO drains after every case.
//! 2. Start 0 draws only box A, and start 0xFFFD only box C, without an error.
//! 3. Start 0x10000 raises DATA_ERROR at 0x1810 with the DRAW_ARRAYS word as
//!    the trapped data, and draws nothing.
struct TestPgraphDrawArraysStartLimit {
  static constexpr const char* Name() {
    return "PGRAPH Draw Arrays Start Limit";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_ERRORS_H
