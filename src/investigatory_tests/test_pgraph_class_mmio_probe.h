#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PGRAPH_CLASS_MMIO_PROBE_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PGRAPH_CLASS_MMIO_PROBE_H

//! Looks for MMIO areas through which the host submits methods to PGRAPH
//! directly, without PFIFO.
//!
//! envytools (docs/hw/mmio.rst, docs/hw/graph/nv1/pgraph.rst) documents such
//! areas for NV1 only: one 0x10000-byte area per object class, at 0x400000 +
//! class * 0x10000, written directly by the host while the HOST bit of PGRAPH
//! ACCESS is set. Nothing public describes them for NV4 or later. On NV20 the
//! PGRAPH registers end at 0x402000 and the next known block is PCRTC at
//! 0x600000, so these tests sweep 0x410000-0x5FFFFF in 0x2000-byte steps, the
//! subchannel size of the USER area, which also covers 0x10000-byte areas.
//!
//! The write sweeps can run any method of any class at offset 0x1D90 of a
//! candidate area, so they may hang the console. Run this suite on hardware
//! only on purpose. The values found are logged as INFO events; a test fails
//! only if PFIFO and PGRAPH do not work afterwards.

//! Reads offsets 0x0000 and 0x1D90 of every 0x2000-byte block in the sweep
//! range and logs the blocks that do not read as the most common value.
struct TestPgraphClassMmioReadSweep {
  static constexpr const char* Name() { return "PGRAPH Class MMIO Read Sweep"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! Writes a block-specific value to offset 0x1D90 (the Kelvin
//! SET_COLOR_CLEAR_VALUE method) of every 0x2000-byte block in the sweep range,
//! with PFIFO and PGRAPH idle and the channel in DMA mode, and after each write
//! reads NV_PGRAPH_COLORCLEARVALUE and the PGRAPH and PFIFO interrupt status.
//!
//! Records: every block whose write changed the clear value or raised an
//! interrupt.
struct TestPgraphClassMmioWriteSweep {
  static constexpr const char* Name() {
    return "PGRAPH Class MMIO Write Sweep";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! TestPgraphClassMmioWriteSweep with pbkit's channel switched to PIO mode
//! (NV_PFIFO_MODE and CACHE1_PUSH1), in case the areas only respond then.
struct TestPgraphClassMmioWriteSweepPio {
  static constexpr const char* Name() {
    return "PGRAPH Class MMIO Write Sweep (PIO Mode)";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PGRAPH_CLASS_MMIO_PROBE_H
