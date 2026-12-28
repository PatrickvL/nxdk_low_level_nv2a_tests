#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_TRAPPED_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_TRAPPED_H

//! When NV_PGRAPH_TRAPPED_ADDR and NV_PGRAPH_TRAPPED_DATA_LOW change.
//!
//! Emusyne hardware research (raddad772) read TRAPPED_ADDR 0x110
//! (WAIT_FOR_IDLE) and TRAPPED_DATA_LOW 0 on a development kit after pbkit had
//! handled its software-method interrupt (NO_OPERATION, 0x100, with non-zero
//! data). So the registers may follow every method PGRAPH takes, not only one
//! that raises an interrupt.
//!
//! Each case submits its methods with the PGRAPH and PFIFO interrupts masked
//! (pgraph_error_common.h), waits for an interrupt or for idle, and logs both
//! registers (and TRAPPED_DATA_HIGH) with what each candidate predicts:
//! "every method" predicts the last method of the batch (method in bits 12:2,
//! subchannel 18:16, channel 24:20) and its data; "trapped only" predicts the
//! values read before the batch. Every batch starts after a WAIT_FOR_IDLE
//! (PreparePfifoIdle), and the "before" values are read after it, so under
//! "every method" they read 0x110 and 0, as on the console. Each case is
//! announced in the log first.

//! Methods that raise no error.
//!
//! Cases: SET_COLOR_CLEAR_VALUE alone; SET_ZSTENCIL_CLEAR_VALUE then
//! SET_COLOR_CLEAR_VALUE in one batch; NO_OPERATION with data 0. Not asserted
//! until measured on hardware.
//!
//! Validates that:
//! 1. No case raises an interrupt, and PFIFO and PGRAPH go idle after each.
struct TestPgraphTrappedAfterMethods {
  static constexpr const char* Name() {
    return "PGRAPH Trapped Registers After Methods";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! A trapped method, then methods that raise no error.
//!
//! Steps, each its own batch:
//! 1. SET_TEXTURE_PALETTE with the reserved bits 5:4 set, which raises
//!    DATA_ERROR at 0x1B20 on hardware (pgraph_errors_test).
//! 2. SET_COLOR_CLEAR_VALUE: does the trapped method stay, through the
//!    WAIT_FOR_IDLE before the batch and the method itself?
//! 3. NO_OPERATION with data 0x5A5A, pbkit's software method. pbkit's handler
//!    reads the method (0x100) and the data from TRAPPED_ADDR and
//!    TRAPPED_DATA_LOW, so both are known. Which interrupt and NSOURCE it
//!    raises is logged.
//! 4. SET_COLOR_CLEAR_VALUE again, as step 2.
//!
//! Validates that:
//! 1. Step 1 raises DATA_ERROR at 0x1B20 with the palette word as data.
//! 2. Step 3 raises NOTIFY or ERROR, trapped at 0x100 with data 0x5A5A.
//! 3. Steps 2 and 4 raise no interrupt, and every step drains.
struct TestPgraphTrappedAfterError {
  static constexpr const char* Name() {
    return "PGRAPH Trapped Registers After An Error";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_TRAPPED_H
