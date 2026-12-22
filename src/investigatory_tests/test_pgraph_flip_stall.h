#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_FLIP_STALL_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_FLIP_STALL_H

//! When FLIP_STALL holds the 3D pipeline.
//!
//! This is a measurement. Each case sets the flip counters with SET_FLIP_READ
//! 0, SET_FLIP_WRITE 0 and SET_FLIP_MODULO 3, sends FLIP_INCREMENT_WRITE 0, 1
//! or 2 times, then FLIP_STALL and SET_COLOR_CLEAR_VALUE with a marker. The
//! stall held if NV_PGRAPH_COLORCLEARVALUE never showed the marker within 50
//! ms; whether CACHE1 still holds a method and NV_PGRAPH_STATUS are logged
//! next to it. The stall is then released with NV_PGRAPH_INCREMENT READ_3D
//! triggers, as pbkit does at vertical blank. The flip counters and the clear
//! color are restored at the end.
//!
//! Candidates: xemu holds while READ_3D == WRITE_3D (only the case with no
//! increment holds); a rule of "no free buffer" holds while
//! (WRITE_3D + 1) % MODULO == READ_3D (only the case with two increments
//! holds; XODK rule 17 tells of the GPU drawing into the buffer on screen).
//!
//! Measured on hardware: only the case with no increment holds, i.e. the stall
//! holds while READ_3D == WRITE_3D, and one READ_3D trigger releases it. PGRAPH
//! is busy meanwhile, but CACHE1 is empty: PGRAPH has already taken the marker
//! method, so CACHE1 does not show the stall. NV_PGRAPH_SURFACE holds READ_3D
//! at bits 26:24, WRITE_3D at 22:20 and MODULO_3D at 30:28.
//!
//! Validates that:
//! 1. READ_3D triggers step NV_PGRAPH_SURFACE through MODULO values, and a
//!    direct write to it sticks. Otherwise no FLIP_STALL is sent.
//! 2. The GPU idles and the marker arrives in every case once READ_3D moved.
struct TestPgraphFlipStall {
  static constexpr const char* Name() { return "PGRAPH Flip Stall"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_FLIP_STALL_H
