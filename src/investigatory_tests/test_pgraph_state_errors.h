#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_STATE_ERRORS_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_STATE_ERRORS_H

//! More methods and draws that may raise a PGRAPH error, in the pattern of
//! test_pgraph_errors.h: each case runs with the PGRAPH error interrupt
//! masked (pgraph_error_common.h), is announced in the log first, and its
//! error (NSOURCE, trapped method and data) is logged. A case that does not
//! drain stops the suite (the CPU parks).
//!
//! The values asserted come from "Emusyne hardware research, raddad772", run
//! on a retail console (kernel 1.0.5838.1): sections px_r8_formats (clears),
//! px_r20 (window clipping) and px_c7 (combiner outputs). That probe counted
//! the errors and logged some of them; the NSOURCE bits and trapped methods
//! it did not log are what these tests measure.

//! SET_SMOOTHING_CONTROL (0x1D7C) and NV_PGRAPH_ANTIALIASING (0x401800), the
//! register behind it, after pb_init. Runs first.
//!
//! The power-on value cannot be observed: pb_init writes 0xFFFF0001
//! (NV20_TCL_PRIMITIVE_3D_MULTISAMPLE, multisampling on, sample mask 0xFFFF)
//! before any test runs. The test reads the value pb_init left, draws a
//! triangle with it, then writes the method with the error interrupt masked:
//! once with bits inside 0xFFFF0111 (the mask envytools' hwtest gives for
//! NV20), and twice with bits outside it (0xFFFF0003, 0xFFFF1001; envytools
//! expects DATA_ERROR), logging the error and the read-back. It ends by
//! writing 0xFFFF0001 back.
//!
//! Validates that:
//! 1. NV_PGRAPH_ANTIALIASING reads 0xFFFF0001, the value pb_init wrote.
//! 2. A draw with that value writes its pixel.
//! 3. 0x55550101 is taken without an error and read back as written.
//! 4. Writing 0xFFFF0001 back raises no error and reads back.
struct TestPgraphSmoothingControlAfterPbInit {
  static constexpr const char* Name() {
    return "PGRAPH Smoothing Control After pb_init";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! CLEAR_SURFACE of some colour channels only (flags 0x70, 0x10, 0x80) on the
//! 16-bit colour formats 1-3 (X1R5G5B5_Z1R5G5B5, X1R5G5B5_O1R5G5B5, R5G6B5)
//! and on A8R8G8B8 (format 8), with all channels (0xF0) as the control.
//!
//! Each format is first cleared to 0 (flags 0xF0); each case then clears a
//! row of 8 pixels to 0x9ABCDEF7 and reads one of them back.
//!
//! Validates that (px_r8_formats, retail console):
//! 1. On formats 1-3 the three partial clears raise an error and leave the
//!    pixel as it was (0000, 8000 on format 2, whose X bit is 1); 0xF0 writes
//!    5EF7 (format 1) or DEF7 (formats 2, 3) without an error.
//! 2. On format 8 every case clears its channels without an error (9ABCDEF7,
//!    00BCDEF7, 00BC0000, 9A000000).
struct TestPgraphPartialClear16Bit {
  static constexpr const char* Name() { return "PGRAPH Partial Clear 16-bit"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! SET_WINDOW_CLIP_HORIZONTAL / VERTICAL (rectangle 0) with the minimum above
//! the maximum, each alone and followed by a draw, with a normal and a
//! zero-size rectangle as controls.
//!
//! The probe drew under a reversed horizontal rectangle (XMIN 20, XMAX 10)
//! once for each clip type and counted 2 errors; it did not log where they
//! were trapped, and it did not try a reversed vertical rectangle.
//!
//! Validates that:
//! 1. The controls, followed by a draw, raise no error.
//! 2. A reversed horizontal rectangle followed by a draw raises an error.
struct TestPgraphWindowClipReversed {
  static constexpr const char* Name() { return "PGRAPH Window Clip Reversed"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! A general combiner stage whose colour part sends AB's blue to alpha while
//! its alpha part writes the same register (R0).
//!
//! On the retail console, stage 0 with the colour AB output (blue to alpha)
//! and the alpha AB output both to R0, drawn with DRAW_ARRAYS, raised
//! STATE_INVALID (NSOURCE 0x800) at DRAW_ARRAYS (0x1810) with the
//! DRAW_ARRAYS word as data, and drew nothing (px_c7); AB blue to alpha with
//! the alpha output discarded raised nothing. The other cases ask whether the
//! check also covers CD with CD, a later stage, and the other ways of
//! sending vertices: ARRAY_ELEMENT, INLINE_ARRAY and immediate SET_VERTEX4F.
//! The immediate case runs last: without masked interrupts, nxdk_pgraph_tests
//! pages with blue to alpha and an alpha write stopped the console at 0x1518
//! (SET_VERTEX4F).
//!
//! Validates that:
//! 1. AB blue to alpha with the alpha output discarded raises no error.
//! 2. Stage 0 AB blue to alpha with alpha AB to the same register, drawn with
//!    DRAW_ARRAYS, raises STATE_INVALID at 0x1810 with the DRAW_ARRAYS word
//!    and draws nothing.
//! 3. Every case drains once its errors are cleared.
struct TestPgraphBlueToAlphaConflict {
  static constexpr const char* Name() {
    return "PGRAPH Blue To Alpha Conflict";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_STATE_ERRORS_H
