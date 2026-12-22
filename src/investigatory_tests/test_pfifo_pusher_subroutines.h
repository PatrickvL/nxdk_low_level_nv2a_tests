#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PFIFO_PUSHER_SUBROUTINES_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PFIFO_PUSHER_SUBROUTINES_H

//! DMA pusher subroutine commands (RETURN and CALL) and DMA_SUBROUTINE.
//!
//! These are measurements: each RETURN or CALL batch is kicked like the error
//! tests in pfifo_tests/test_pfifo_pusher_errors.h (DMA_PUSHER interrupt
//! masked, the pusher registers recorded at the error or once the batch
//! drained, then the error cleared), and what the pusher does is recorded
//! without asserting an outcome.

//! A RETURN (0x00020000) with no subroutine active.
//!
//! This is a measurement: RETURN is reported to misbehave on NV2A hardware,
//! so the test records what the pusher does (interrupt, DMA_STATE error,
//! DMA_GET, DMA_SUBROUTINE) without asserting an outcome. envytools documents
//! error 3 (RET_SUBR_INACTIVE) here. Before the kick DMA_SUBROUTINE is set to
//! the offset of the word after the RETURN with the active bit clear, so a
//! RETURN that ignores the flag stays within the batch (DMA_GET then passes
//! word 3) instead of jumping to offset 0.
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

//! The writable bits of NV_PFIFO_CACHE1_DMA_SUBROUTINE's return offset.
//!
//! This is a measurement: XODK and pbkit define the return offset as
//! 0x0FFFFFFC, xemu's nv2a_regs.h as 0x1FFFFFFC. A CALL latches GET + 4, which
//! always lies in RAM, so it cannot show the difference. Instead, with the
//! pusher idle and disabled, every bit except the active bit, and then single
//! high bits, are written and read back before the register is restored. This
//! shows which bits the register holds, not which of them RETURN uses.
//!
//! On hardware neither definition matches: writing 0xFFFFFFFE reads back
//! 0xFFFFFFFC and each of bits 28-31 reads back as written, so bits 2-31 are
//! all held and bit 1 always reads 0.
//!
//! Validates that:
//! 1. The active bit (bit 0) is not set by these writes.
//! 2. PFIFO drains normally afterwards.
struct TestPfifoPusherSubroutineOffsetMask {
  static constexpr const char* Name() {
    return "PFIFO Pusher Subroutine Offset Mask";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PFIFO_PUSHER_SUBROUTINES_H
