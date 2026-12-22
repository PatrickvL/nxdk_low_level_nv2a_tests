#include "test_pfifo_pusher_subroutines.h"

#include <iterator>

#include "pfifo_tests/pfifo_pusher_test_common.h"
#include "test_log.h"

namespace {

constexpr uint32_t kCmdReturn = 0x00020000;

}  // namespace

bool TestPfifoPusherReturnWithoutCall::Test() {
  // DMA_SUBROUTINE holds a return offset of word 3 with the active bit clear,
  // so a RETURN that ignores the flag lands on the NOP instead of offset 0.
  PusherRun r;
  const bool ok = RunPusherBatch(
      5,
      [](uint32_t* p, uint32_t) {
        p[0] = NonIncrementingHeader(NV097_NO_OPERATION, 1);
        p[1] = 0;
        p[2] = kCmdReturn;
        p[3] = NonIncrementingHeader(NV097_NO_OPERATION, 1);
        p[4] = 0;
      },
      [](uint32_t base) {
        VIDEOREG(NV_PFIFO_CACHE1_DMA_SUBROUTINE) = base + 3 * 4;
      },
      [] {}, &r);
  if (!r.started) {
    return CheckRecovered("RETURN without CALL", r);
  }
  // Recorded only: RETURN is reported to misbehave on NV2A hardware, so no
  // outcome is asserted.
  LogPusherRun("RETURN without CALL", r);
  TEST_INFO_EX(
      TestFields("raised", static_cast<uint32_t>(r.raised), "drained",
                 static_cast<uint32_t>(r.drained), "error_code", ErrorCode(r),
                 "get_word", GetWord(r), "moved_after_error",
                 static_cast<uint32_t>(r.moved_after_error),
                 "preset_return_word", 3u),
      "RETURN without CALL: raised %d, drained %d, error %u, DMA_GET "
      "word %d (RETURN at word 2, preset return offset at word 3).",
      r.raised, r.drained, ErrorCode(r), GetWord(r));
  return CheckRecovered("RETURN without CALL", r) && ok;
}

bool TestPfifoPusherCallWhileActive::Test() {
  // [0] JUMP over the subroutines; [1] sub1: OLD_JUMP back to [5];
  // [2] sub2: OLD_JUMP back to [6]; [4] CALL sub1; [5] CALL sub2 (the
  // subroutine flag still set); [6] NOP.
  PusherRun r;
  const bool ok = RunPusherBatch(
      8,
      [](uint32_t* p, uint32_t base) {
        p[0] = Jump(base + 4 * 4);
        p[1] = OldJump(base + 5 * 4);
        p[2] = OldJump(base + 6 * 4);
        p[3] = 0;
        p[4] = Call(base + 1 * 4);
        p[5] = Call(base + 2 * 4);
        p[6] = NonIncrementingHeader(NV097_NO_OPERATION, 1);
        p[7] = 0;
      },
      &r);
  if (!r.started) {
    return CheckRecovered("CALL while active", r);
  }
  LogPusherRun("CALL while active", r);
  TEST_INFO_EX(
      TestFields("raised", static_cast<uint32_t>(r.raised), "drained",
                 static_cast<uint32_t>(r.drained), "error_code", ErrorCode(r),
                 "get_word", GetWord(r), "subroutine", Hex32(r.subroutine),
                 "first_return", Hex32(r.base + 5 * 4), "second_return",
                 Hex32(r.base + 6 * 4)),
      "CALL while active: raised %d, drained %d, error %u, DMA_GET word %d, "
      "DMA_SUBROUTINE %08X (returns: first %08X, second %08X).",
      r.raised, r.drained, ErrorCode(r), GetWord(r), r.subroutine,
      r.base + 5 * 4, r.base + 6 * 4);
  return CheckRecovered("CALL while active", r) && ok;
}

bool TestPfifoPusherSubroutineOffsetMask::Test() {
  struct Candidate {
    uint32_t mask;
    const char* name;
    bool matches;
  };
  Candidate candidates[] = {
      {0x0FFFFFFC, "0x0FFFFFFC (XODK, pbkit)", true},
      {0x1FFFFFFC, "0x1FFFFFFC (xemu nv2a_regs.h)", true},
      {0xFFFFFFFC, "0xFFFFFFFC (hardware)", true},
      {0xFFFFFFFF, "unmasked", true},
  };
  // The first pattern sets every bit but the active bit, so its readback is
  // the mask of writable bits.
  static constexpr uint32_t kPatterns[] = {0xFFFFFFFE, 0x10000000, 0x20000000,
                                           0x40000000, 0x80000000, 0x0FFFFFFC};

  if (!PreparePfifoIdle()) {
    TEST_FAIL("PFIFO did not idle; nothing was written.");
    return false;
  }

  uint32_t readback[std::size(kPatterns)];
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = NV_PFIFO_CACHE1_DMA_PUSH_ACCESS_DISABLE;
  const uint32_t saved = VIDEOREG(NV_PFIFO_CACHE1_DMA_SUBROUTINE);
  for (uint32_t i = 0; i < std::size(kPatterns); ++i) {
    VIDEOREG(NV_PFIFO_CACHE1_DMA_SUBROUTINE) = kPatterns[i];
    readback[i] = VIDEOREG(NV_PFIFO_CACHE1_DMA_SUBROUTINE);
  }
  VIDEOREG(NV_PFIFO_CACHE1_DMA_SUBROUTINE) = saved;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = NV_PFIFO_CACHE1_DMA_PUSH_ACCESS_ENABLE;

  bool ok = true;
  for (uint32_t i = 0; i < std::size(kPatterns); ++i) {
    const uint32_t p = kPatterns[i];
    for (auto& candidate : candidates) {
      candidate.matches &= readback[i] == (p & candidate.mask);
    }
    TEST_INFO_EX(TestFields("written", Hex32(p), "read", Hex32(readback[i]),
                            "mask_0FFFFFFC_predicts", Hex32(p & 0x0FFFFFFC),
                            "mask_1FFFFFFC_predicts", Hex32(p & 0x1FFFFFFC)),
                 "DMA_SUBROUTINE: wrote %08X, read %08X.", p, readback[i]);
    if (readback[i] & 1) {
      TEST_FAIL("DMA_SUBROUTINE: writing %08X set the active bit (%08X).", p,
                readback[i]);
      ok = false;
    }
  }

  const char* match = "none";
  for (const auto& candidate : candidates) {
    if (candidate.matches) {
      match = candidate.name;
    }
  }
  TEST_INFO_EX(TestFields("writable_mask", Hex32(readback[0]), "match", match,
                          "restored", Hex32(saved)),
               "DMA_SUBROUTINE: writable bits (excluding bit 0) %08X, matching "
               "candidate: %s.",
               readback[0], match);

  if (!WaitForPfifoDrained(1000)) {
    TEST_FAIL("PFIFO did not drain after the register writes.");
    ok = false;
  }
  return ok;
}
