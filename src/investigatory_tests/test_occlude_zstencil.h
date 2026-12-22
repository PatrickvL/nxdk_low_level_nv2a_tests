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
//! read back. Only the baseline (no tile, method value 0) is asserted; every
//! other result is logged for hardware to answer.
//!
//! All PFB / PGRAPH tile registers, the zeta surface binding and the method
//! value are restored to pbkit's state afterwards.

//! Sends each method value 0-3 and reads PGRAPH 0x401A84 (named
//! NV_PGRAPH_ZCOMPRESSOCCLUDE by xemu) after each.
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
//! maximum, draws quad A (green) at depth d with LEQUAL and then quad B
//! (magenta) at d or d +/- 1 depth unit with another depth function. On Z24S8
//! two more cases let the stencil test decide (A writes stencil 1, B tests
//! EQUAL 0 or EQUAL 1).
//!
//! Validates: with no tile and the method at 0, every sample shows the colour
//! the depth (and stencil) function selects.
//!
//! Records (per case): samples showing A, B or neither, the centre pixel's
//! colour, depth and stencil as read through the 0xF0000000 framebuffer
//! window, and any PGRAPH interrupt.
struct TestOccludeZStencilPixels {
  static constexpr const char* Name() { return "OCCLUDE_ZSTENCIL_EN Pixels"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! For each depth format and tile setup, with the method at 0 and at 3: draws
//! one near full-screen quad, then times 64 far full-screen quads that the
//! depth test rejects (PTIMER, from submission to idle, the fastest of three).
//!
//! Records: the elapsed PTIMER ticks per case. Timings are a "does it cull"
//! signal only and are never asserted.
struct TestOccludeZStencilRejectTiming {
  static constexpr const char* Name() {
    return "OCCLUDE_ZSTENCIL_EN Reject Timing";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_TEST_OCCLUDE_ZSTENCIL_H
