#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_PUSHER_ERRORS_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_PUSHER_ERRORS_H

//! DMA pusher errors and shadow registers.
//!
//! The error tests mask the DMA_PUSHER bit of NV_PFIFO_INTR_EN_0 so pbkit's
//! interrupt handler (which clears DMA_STATE and skips a word) does not run,
//! kick a short batch that contains one faulty command, and read the pusher
//! registers once NV_PFIFO_INTR_0 reports DMA_PUSHER pending. Afterwards they
//! disable DMA_PUSH, set DMA_GET to DMA_PUT, clear DMA_SUBROUTINE and
//! DMA_STATE, acknowledge the interrupt and restore NV_PFIFO_INTR_EN_0.
//!
//! Every error test records DMA_GET (relative to the batch start), DMA_STATE,
//! DMA_PUSH, DMA_SUBROUTINE, DMA_DCOUNT, the three shadow registers
//! (GET_JMP_SHADOW, RSVD_SHADOW, DATA_SHADOW), NV_PFIFO_INTR_0 and whether
//! DMA_GET still moved some milliseconds after the error.
//!
//! Error codes are those of DMA_STATE bits 31:29 as envytools documents them:
//! 1 CALL_SUBR_ACTIVE, 3 RET_SUBR_INACTIVE, 4 INVALID_CMD, 6 MEM_FAULT. The
//! RETURN and CALL tests only record: RETURN is reported not to work on NV2A.

//! A reserved command word.
//!
//! Each of the words 0x00000003 (low bits 3), 0x00010000 (header bit 16) and
//! 0x80000000 (header bit 31) is kicked after one valid method.
//!
//! Validates that, for each word:
//! 1. The pusher raises the DMA_PUSHER interrupt before reaching DMA_PUT.
//! 2. DMA_STATE bits 31:29 hold 4 (INVALID_CMD).
//! 3. DMA_GET stays put while the error is pending.
struct TestPfifoPusherReservedCommand {
  static constexpr const char* Name() {
    return "PFIFO Pusher Reserved Command";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! A RETURN (0x00020000) with no subroutine active.
//!
//! This is a measurement: RETURN is reported to misbehave on NV2A hardware,
//! so the test records what the pusher does (interrupt, DMA_STATE error,
//! DMA_GET, DMA_SUBROUTINE) without asserting an outcome. envytools documents
//! error 3 (RET_SUBR_INACTIVE) here.
//!
//! Validates that:
//! 1. PFIFO drains normally after the recovery.
struct TestPfifoPusherReturnWithoutCall {
  static constexpr const char* Name() {
    return "PFIFO Pusher Return Without Call";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! A CALL while a subroutine is active, as titles use CALL.
//!
//! RETURN is reported not to work on NV2A: titles (e.g. Otogi) end a
//! subroutine with a JUMP back and CALL again with the subroutine flag still
//! set (see Cxbx-Reloaded e41cb2e69). The batch CALLs a subroutine that jumps
//! back, then CALLs a second one, which jumps back to a NOP.
//!
//! This is a measurement: it records whether the second CALL raises a pusher
//! error (envytools documents 1, CALL_SUBR_ACTIVE), the DMA_GET it stops at and
//! DMA_SUBROUTINE (the first or the second call's return offset).
//!
//! Validates that:
//! 1. PFIFO drains normally after the recovery.
struct TestPfifoPusherCallWhileActive {
  static constexpr const char* Name() {
    return "PFIFO Pusher Call While Active";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! The DMA limit check of the pusher's DMA object.
//!
//! A copy of the pushbuffer DMA object (base 0) is created with a limit near
//! the batch start and swapped into NV_PFIFO_CACHE1_DMA_INSTANCE (the pbkit
//! init sequence: caches and DMA_PUSH disabled, DMA_CTL cleared) for the run,
//! then the original instance is restored. The batch is one non-incrementing
//! NV097_NO_OPERATION method with kLimitBatchWords data words. For a word W in
//! the middle of the batch, the limit is set to W - 1, W and W + 3: only the
//! limit W tells "GET > limit" (W is fetched) from "GET >= limit" (fault at
//! W).
//!
//! This is partly a measurement: the DMA_GET at the fault is recorded for each
//! limit.
//!
//! Validates that:
//! 1. With limit W - 1 the pusher faults with DMA_STATE bits 31:29 = 6
//!    (MEM_FAULT) and does not process word W.
//! 2. With limit W + 3 word W is processed (the fault, if any, is later).
//! 3. PFIFO drains normally after the original DMA instance is restored.
struct TestPfifoPusherDmaLimit {
  static constexpr const char* Name() { return "PFIFO Pusher DMA Limit"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! The pusher's shadow registers after a normal batch.
//!
//! Two batches each carry a method with two parameters, a jump over one word
//! (new JUMP form, then the old 0x20000000 form) and a method with one
//! parameter. After each drains, DMA_GET_JMP_SHADOW, DMA_RSVD_SHADOW,
//! DMA_DATA_SHADOW and DMA_DCOUNT are recorded together with the batch
//! offsets of the jump word and its target.
//!
//! This is a measurement.
//!
//! Validates that:
//! 1. Both batches drain without a pusher error.
struct TestPfifoPusherShadowRegisters {
  static constexpr const char* Name() {
    return "PFIFO Pusher Shadow Registers";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_TEST_PFIFO_PUSHER_ERRORS_H
