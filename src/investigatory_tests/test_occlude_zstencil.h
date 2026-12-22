#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_TEST_OCCLUDE_ZSTENCIL_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_TEST_OCCLUDE_ZSTENCIL_H

//! Investigates NV097_SET_OCCLUDE_ZSTENCIL_EN (3D class method 0x1D84) and the
//! Z-cull it is believed to control.
//!
//! pbkit sends 3 during pb_init and names the bits "bit0:OcclusionCullEnable
//! bit1:StencilCullEnable" (nv_objects.h); the newer method lists call them
//! OCCLUDE_ZEN and OCCLUDE_STENCIL_EN. Z-cull is described as working only on
//! a depth buffer that lies in a PFB tile region (NV_PFB_TILE), optionally with
//! depth compression tags (NV_PFB_ZCOMP). pbkit also leaves
//! NV_PGRAPH_DEBUG_5 = ZCULL_SPARE2 and clears the "always read Z" ROP bits of
//! 0x400B80, which it describes as needed for culling.
//!
//! The question (abaire/nxdk_low_level_nv2a_tests#29) is whether the method
//! changes rendered output, and under which conditions, or is a performance
//! feature only. These tests render into a depth buffer of their own, in no
//! tile, in a tile, and in a tile with compression tags, and log what they
//! read back.
//!
//! On an Xbox the method changes speed but not output: every pixel case of the
//! first round matched the depth (and stencil) function with every method
//! value and tile setup, and 0x401A84 holds the value shifted left by one.
//! Those results are asserted; the cases added later are asserted only in the
//! no-tile, method 0 baseline until they have run on hardware. Timings are
//! logged, never asserted.
//!
//! All PFB / PGRAPH tile registers, the zeta surface binding and the method
//! value are restored to pbkit's state afterwards.

//! Sends each method value 0-3 and reads PGRAPH 0x401A84 (named
//! NV_PGRAPH_ZCOMPRESSOCCLUDE by xemu) after each.
//!
//! Validates: 0x401A84 reads the value shifted left by one (0, 2, 4, 6).
//!
//! Records: the register before the test, after each value, and any PGRAPH /
//! PFIFO interrupt raised by the method.
struct TestOccludeZStencilRegister {
  static constexpr const char* Name() { return "OCCLUDE_ZSTENCIL_EN Register"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! For each depth format (Z16, Z24S8), tile setup (none, tile, tile with
//! compression tags) and method value (0-3), clears the depth buffer to its
//! maximum, draws quad A (green) at depth d (the middle of the range) with
//! LEQUAL and then quad B (magenta) at d or d +/- 1 depth unit with another
//! depth function. On Z24S8 two more cases let the stencil test decide (A
//! writes stencil 1, B tests EQUAL 0 or EQUAL 1). Added in the second round:
//! A and B half the range apart (the depths of the timed reject case), and
//! intersecting quads, where A, or A and B, slope in depth across the screen
//! so that B wins right of the centre only.
//!
//! Validates: every sample shows the colour the depth (and stencil) function
//! selects, and the centre depth is the expected one (flat quads only). The
//! first-round cases are asserted for every method value and tile setup; the
//! second-round cases only with no tile and the method at 0.
//!
//! Records (per case): samples showing A, B or neither, the centre pixel's
//! colour, depth and stencil as read through the 0xF0000000 framebuffer
//! window, and any PGRAPH interrupt.
struct TestOccludeZStencilPixels {
  static constexpr const char* Name() { return "OCCLUDE_ZSTENCIL_EN Pixels"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! For each depth format, tile setup and method value (0-3), and for three of
//! the pixel cases: draws quad A full-screen, then times 64 full-screen B
//! quads that are rejected everywhere (PTIMER, from submission to idle, the
//! fastest of three). The cases: B half the range behind A (as in the first
//! round), B 1 unit behind A, and (Z24S8) B 1 unit in front of A but rejected
//! by the stencil test.
//!
//! Records: the elapsed PTIMER ticks per case, and the percentage of the
//! method 0 time. Timings are a "does it cull" signal only and are never
//! asserted.
struct TestOccludeZStencilRejectTiming {
  static constexpr const char* Name() {
    return "OCCLUDE_ZSTENCIL_EN Reject Timing";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_TEST_OCCLUDE_ZSTENCIL_H
