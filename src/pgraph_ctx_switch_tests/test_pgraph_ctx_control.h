#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PGRAPH_CTX_CONTROL_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PGRAPH_CTX_CONTROL_H

//! PGRAPH's channel context registers once pbkit has loaded its context.
//!
//! pb_init leaves no channel loaded: it writes NV_PGRAPH_CTX_CONTROL
//! 0x10000100 (DEVICE_ENABLED, TIME_NOT_EXPIRED, CHID invalid). pbkit loads
//! its context (pb_load_gr_ctx) only from its interrupt handler, on a
//! CONTEXT_SWITCH interrupt: it sets CTX_USER to the channel,
//! CHANNEL_CTX_POINTER to the context's instance (the entry for the channel
//! in the table at CHANNEL_CTX_TABLE) and CTX_CONTROL to 0x10010100
//! (DEVICE_ENABLED, CHID_VALID, TIME_NOT_EXPIRED). Emusyne hardware research
//! (raddad772) read CHANNEL_CTX_POINTER 0x111D, CTX_USER 0 and CTX_CONTROL
//! 0x10110000 on a development kit, in a program using pbkit.
//!
//! Runs first in the suite, before any test changes the context.
//!
//! Validates that:
//! 1. CTX_CONTROL reads 0x10110000.
//! 2. CTX_USER holds pbkit's channel in bits 28:24 (channel 0 reads 0).
//! 3. CHANNEL_CTX_POINTER is not 0 and equals the channel's entry in the
//!    context table.
struct TestPgraphCtxControlAfterLoad {
  static constexpr const char* Name() {
    return "PGRAPH Context Control After pbkit's Load";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! A method while PGRAPH holds no valid channel.
//!
//! With PFIFO and PGRAPH idle and their interrupts masked, CTX_CONTROL is set
//! to DEVICE_ENABLED alone (CHID invalid), as pb_load_gr_ctx does before it
//! loads another channel's context. A SET_COLOR_CLEAR_VALUE batch follows.
//! The test waits for an interrupt or for idle and logs NV_PGRAPH_INTR,
//! NSOURCE, the trapped registers, the context registers, FFINTFC_ST2 and
//! NV_PGRAPH_COLORCLEARVALUE.
//!
//! No context is loaded or saved. The channel is made valid again as pbkit's
//! handler leaves it (CTX_USER as before, CTX_CONTROL 0x10010100,
//! FFINTFC_ST2's CHSWITCH and FIFOHOLD bits cleared), pending interrupts are
//! cleared and FIFO access is enabled. If PGRAPH then does not go idle with
//! the method taken, the test logs it and parks the CPU. Runs last in the
//! suite.
//!
//! Validates that:
//! 1. After the channel is made valid again, PFIFO and PGRAPH go idle and
//!    COLORCLEARVALUE holds the batch's value.
struct TestPgraphCtxSwitchInterrupt {
  static constexpr const char* Name() {
    return "PGRAPH Context Switch Interrupt";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PGRAPH_CTX_CONTROL_H
