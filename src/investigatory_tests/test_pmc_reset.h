#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PMC_RESET_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PMC_RESET_H

//! What an engine's registers read after its NV_PMC_ENABLE bit is cleared and
//! set again.
//!
//! Both tests hold the FIFO first (PFIFO's caches, pusher and puller and
//! PGRAPH's FIFO access off, with PFIFO and PGRAPH idle), mask the PFIFO and
//! PGRAPH interrupts, toggle the engine's bit back to back, read the registers,
//! write pbkit's values back and unmask. A batch then sets
//! SET_COLOR_CLEAR_VALUE, and NV_PGRAPH_COLORCLEARVALUE must read the value,
//! to show that the pushbuffer runs again. If it does not, the test logs it
//! and parks the CPU (as pgraph_write_nothing_test does), so that nothing else
//! runs on a GPU in an unknown state.
//!
//! Emusyne hardware research (raddad772) toggled both bits on a development
//! kit (`pmc_clear`); the values asserted here come from that run.

//! PFIFO's PMC_ENABLE bit (bit 8) off, then on.
//!
//! Reads the 24 PFIFO registers pbkit sets up (pb_init) before and after, and
//! logs any other register in 0x2000-0x27FC and 0x3000-0x33FC that changed. The
//! 24 are written back in pb_init's order: the tables and timing, the mode,
//! the channel, then the access bits.
//!
//! Validates that:
//! 1. After the reset, RAMHT reads 0x100, RAMFC 0x008A0110, DMA_TIMESLICE
//!    0x01000000, CACHE1_DMA_CTL 0x80000000, CACHE1_DMA_FETCH 0x6078,
//!    CACHE1_DMA_PUSH 0x100, and the other 18 registers 0.
//! 2. With pbkit's values written back, a pushbuffer batch runs again.
struct TestPmcPfifoReset {
  static constexpr const char* Name() { return "PMC PFIFO Reset"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! PGRAPH's PMC_ENABLE bit (bit 12) off, then on, back to back, as pb_init
//! and Xbox Direct3D do.
//!
//! Reads every PGRAPH register from 0x400000 to 0x401FFC (except RDI_DATA,
//! whose reads advance RDI_INDEX) before and after, and logs each one that
//! changed. Only the registers pbkit sets after its own PGRAPH reset are
//! written back, in pbkit's order, with their values from before the reset
//! (kPbkitPgraphRegs in the .cpp names them and where each comes from). FIFO
//! access is released last, with the rest of the FIFO hold. Each changed
//! register is logged with whether it was written back and what it reads
//! afterwards. Runs last in the suite.
//!
//! Validates that:
//! 1. NV_PGRAPH_FIFO reads 1 after the reset, although it was 0 (held)
//!    before.
//! 2. With pbkit's registers written back, a pushbuffer batch runs again.
struct TestPmcPgraphReset {
  static constexpr const char* Name() { return "PMC PGRAPH Reset"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PMC_RESET_H
