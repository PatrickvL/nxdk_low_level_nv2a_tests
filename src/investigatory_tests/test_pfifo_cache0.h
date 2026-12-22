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
//! The register masks, the two injections and the PIO routing were stable on
//! hardware, and these tests check those values. The PIO cases with the CACHE0
//! pusher enabled and the CACHE0 / CACHE1 priority are not known yet: they are
//! logged as INFO events, and only fail if PFIFO does not return to an idle,
//! working state.
//!
//! Every test masks NV_PFIFO_INTR_EN_0 while it changes the caches, so pbkit's
//! interrupt handler cannot clear a CACHE_ERROR (or loop on RUNOUT) before the
//! test reads NV_PFIFO_INTR_0. New interrupts are cleared, after any RAMRO
//! entry has been discarded, before the mask is restored.

//! Reads every CACHE0 register with PFIFO idle, then writes all ones and all
//! zeros to each writable candidate (the puller stays stopped) and reads it
//! back before restoring it.
//!
//! Checks the read back of all ones and all zeros per register, and STATUS:
//! 0x00000100 (full) with PUT one step ahead of GET, 0x00000010 (empty) with
//! PUT = GET. The initial values are logged.
struct TestPfifoCache0Registers {
  static constexpr const char* Name() { return "PFIFO CACHE0 Registers"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! Puts one NV097_SET_COLOR_CLEAR_VALUE on the 3D subchannel into CACHE0 by
//! hand (ADDR, DATA, PUT one step ahead of GET, the channel and engine copied
//! from CACHE1) with CACHE1 empty, and enables the CACHE0 puller.
//!
//! Checks that STATUS goes from full to empty, GET reaches PUT, PULL0 reads 1,
//! the value reaches NV_PGRAPH_COLORCLEARVALUE and no PFIFO or PGRAPH
//! interrupt is raised. HASH is logged.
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
//! Checks that CACHE1 holds 1 entry, NV_PGRAPH_COLORCLEARVALUE holds the
//! CACHE0 value after the CACHE0 pull and the CACHE1 value once CACHE1 drains.
struct TestPfifoCache0InjectWithCache1Pending {
  static constexpr const char* Name() {
    return "PFIFO CACHE0 Inject With CACHE1 Pending";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! Queues one entry in each cache with both pullers stopped, each a
//! SET_COLOR_CLEAR_VALUE with its own value. NV_PGRAPH_FIFO access is
//! disabled, both pullers are enabled (CACHE0 first, then the other way
//! round), and PGRAPH access is enabled again.
//!
//! Records per order: GET of both caches while PGRAPH access is off, which
//! cache's GET moves first once it is on, and the final
//! NV_PGRAPH_COLORCLEARVALUE (the value pulled last). Logged only.
struct TestPfifoCache0Cache1Priority {
  static constexpr const char* Name() {
    return "PFIFO CACHE0 vs CACHE1 Priority";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! Switches pbkit's channel to PIO mode (NV_PFIFO_MODE and CACHE1_PUSH1),
//! writes one SET_COLOR_CLEAR_VALUE to the channel's 3D subchannel in the USER
//! area, and reads where it lands: CACHE0, CACHE1 or RAMRO. Any CACHE1 entry is
//! then pulled into PGRAPH, a CACHE0 or RAMRO entry is discarded, and DMA mode
//! is restored. The CACHE0 pusher stays off, as pbkit leaves it.
//!
//! Checks that the write lands in CACHE1 only (CACHE1 PUT + 4, STATUS 0, CACHE0
//! and RUNOUT PUT unchanged, no PFIFO interrupt) and reaches PGRAPH once
//! pulled.
struct TestPfifoPioRouting {
  static constexpr const char* Name() { return "PFIFO PIO Routing"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! TestPfifoPioRouting in cases that might use CACHE0 or RAMRO, with
//! NV_PFIFO_CACHES reassignment disabled:
//!   - CACHE0 pusher on (CACHE0_PUSH0 = 1, CACHE0_PUSH1 = the channel), with
//!     the CACHE1 pusher on and then off;
//!   - CACHE1 full (PUT 128 entries ahead of GET), CACHE0 pusher off and on;
//!   - a write to another channel, with the CACHE0 pusher off, on for pbkit's
//!     channel, and on for the other channel.
//!
//! Records per case: CACHE0 / CACHE1 / RUNOUT PUT before and after, STATUS,
//! PFIFO interrupts, the RAMRO entry if one was written, and whether a CACHE0
//! or CACHE1 entry reaches PGRAPH once pulled. Logged only.
struct TestPfifoPioRoutingCache0 {
  static constexpr const char* Name() { return "PFIFO PIO Routing CACHE0"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_CACHE0_H
