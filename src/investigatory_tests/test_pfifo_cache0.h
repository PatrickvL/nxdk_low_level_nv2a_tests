#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_CACHE0_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_CACHE0_H

//! Investigates PFIFO CACHE0 (0x3000-0x3104), the 1-entry cache next to
//! CACHE1.
//!
//! envytools (docs/hw/fifo/nv1-pfifo.rst) describes CACHE0 as "available for
//! manually injecting PGRAPH commands as part of software method execution",
//! with the same register layout as CACHE1 (rnndb/fifo/nv4_pfifo.xml): PUSH0,
//! PUSH1, PUT, STATUS, PULL0, PULL1, HASH, GET, ENGINE and one ADDR / DATA
//! entry. pbkit and the Linux nvidia fbdev driver disable its pusher and
//! puller and use CACHE1 only. Nothing else documents it.
//!
//! The values these tests report are logged as INFO events. A test fails only
//! if PFIFO does not return to an idle, working state.

//! Reads every CACHE0 register with PFIFO idle, then writes all ones and all
//! zeros to each writable candidate (the puller stays stopped) and reads it
//! back before restoring it.
//!
//! Records (per register): the initial value and the read back of all ones and
//! all zeros. STATUS is also read with PUT one step ahead of GET.
struct TestPfifoCache0Registers {
  static constexpr const char* Name() { return "PFIFO CACHE0 Registers"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! Puts one NV097_SET_COLOR_CLEAR_VALUE on the 3D subchannel into CACHE0 by
//! hand (ADDR, DATA, PUT one step ahead of GET, the channel and engine copied
//! from CACHE1) with CACHE1 empty, and enables the CACHE0 puller.
//!
//! Records: whether GET reaches PUT, STATUS before and after, PULL0, HASH,
//! NV_PGRAPH_COLORCLEARVALUE and the PFIFO / PGRAPH interrupt status, i.e.
//! whether the entry reaches PGRAPH.
struct TestPfifoCache0Inject {
  static constexpr const char* Name() { return "PFIFO CACHE0 Inject"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! TestPfifoCache0Inject while CACHE1 holds an entry of its own: a
//! SET_COLOR_CLEAR_VALUE with a different value is pushed with the CACHE1
//! puller stopped. The CACHE0 entry is pulled, then the CACHE1 puller is
//! re-enabled.
//!
//! Records: NV_PGRAPH_COLORCLEARVALUE after the CACHE0 pull (CACHE1 still
//! pending) and after CACHE1 drains, i.e. whether the CACHE0 puller works
//! while CACHE1 has entries.
struct TestPfifoCache0InjectWithCache1Pending {
  static constexpr const char* Name() {
    return "PFIFO CACHE0 Inject With CACHE1 Pending";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! Switches pbkit's channel to PIO mode (NV_PFIFO_MODE and CACHE1_PUSH1),
//! writes one SET_COLOR_CLEAR_VALUE to the channel's 3D subchannel in the USER
//! area, and reads where it lands: CACHE0, CACHE1 or RAMRO. Any CACHE1 entry is
//! then pulled into PGRAPH, a CACHE0 or RAMRO entry is discarded, and DMA mode
//! is restored.
//!
//! Records: CACHE0 / CACHE1 PUT, GET and STATUS, RUNOUT status and PUT, and
//! the PFIFO interrupt status right after the write.
struct TestPfifoPioRouting {
  static constexpr const char* Name() { return "PFIFO PIO Routing"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_CACHE0_H
