#include "test_pfifo_pusher_errors.h"

#include "pfifo_test_common.h"
#include "pushbuffer.h"
#include "test_log.h"

namespace {

// Registers envytools lists for the NV10+ DMA pusher that pbkit does not name.
constexpr uint32_t kRegDmaDcount = 0x000032A0;
constexpr uint32_t kRegDmaGetJmpShadow = 0x000032A4;
constexpr uint32_t kRegDmaRsvdShadow = 0x000032A8;
constexpr uint32_t kRegDmaDataShadow = 0x000032AC;

constexpr uint32_t kIntrDmaPusher = NV_PFIFO_INTR_0_DMA_PUSHER_PENDING;

constexpr uint32_t kErrorInvalidCmd = 4;
constexpr uint32_t kErrorMemFault = 6;

constexpr uint32_t kCmdReturn = 0x00020000;

constexpr DWORD kRunTimeoutMs = 200;
//! How long DMA_GET is watched after an error to see whether it still moves.
constexpr DWORD kHaltWatchMs = 5;

constexpr uint32_t kLimitBatchWords = 32;
//! Index (from the batch start) of the word the limits are placed around.
constexpr uint32_t kLimitWord = 16;

constexpr uint32_t IncrementingHeader(uint32_t method, uint32_t count) {
  return (count << 18) | (SUBCH_3D << 13) | method;
}

constexpr uint32_t Jump(uint32_t offset) { return offset | 1; }
constexpr uint32_t OldJump(uint32_t offset) { return 0x20000000 | offset; }
constexpr uint32_t Call(uint32_t offset) { return offset | 2; }

struct PusherRun {
  uint32_t base;  //!< Batch start offset.
  uint32_t put;
  bool raised;   //!< DMA_PUSHER became pending.
  bool drained;  //!< DMA_GET reached DMA_PUT without an error.
  bool moved_after_error;
  PfifoState s;
  uint32_t subroutine;
  uint32_t dcount;
  uint32_t jmp_shadow;
  uint32_t rsvd_shadow;
  uint32_t data_shadow;
  uint32_t intr0;
  bool recovered;
};

uint32_t ErrorCode(const PusherRun& r) { return r.s.dma_state >> 29; }

//! GET relative to the batch start, in words.
uint32_t GetWord(const PusherRun& r) { return (r.s.dma_get - r.base) / 4; }

void Snapshot(PusherRun* r) {
  r->s = ReadPfifoState();
  r->subroutine = VIDEOREG(NV_PFIFO_CACHE1_DMA_SUBROUTINE);
  r->dcount = VIDEOREG(kRegDmaDcount);
  r->jmp_shadow = VIDEOREG(kRegDmaGetJmpShadow);
  r->rsvd_shadow = VIDEOREG(kRegDmaRsvdShadow);
  r->data_shadow = VIDEOREG(kRegDmaDataShadow);
  r->intr0 = VIDEOREG(NV_PFIFO_INTR_0);
}

//! Points the pusher at DMA object instance `inst` (the pbkit init sequence).
void SetPusherDmaInstance(uint32_t inst) {
  VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_ALL_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = NV_PFIFO_CACHE1_DMA_PUSH_ACCESS_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_INSTANCE) = inst;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_CTL) = NV_PFIFO_CACHE1_DMA_CTL_ALL_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = NV_PFIFO_CACHE1_DMA_PUSH_ACCESS_ENABLE;
  VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_REASSIGN_ENABLED;
}

//! Kicks the `num_words` words `build(p, base)` writes, with the DMA_PUSHER
//! interrupt masked, and records the pusher state at the error (or once the
//! batch drained). `setup(base)` runs just before the kick and `teardown()`
//! after the error has been cleared. No logging happens inside.
template <typename Build, typename Setup, typename Teardown>
bool RunBatch(uint32_t num_words, Build build, Setup setup, Teardown teardown,
              PusherRun* r) {
  *r = PusherRun{};
  if (!PreparePfifoIdle()) {
    return false;
  }
  const uint32_t intr_en = VIDEOREG(NV_PFIFO_INTR_EN_0);
  VIDEOREG(NV_PFIFO_INTR_EN_0) = intr_en & ~kIntrDmaPusher;

  uint32_t* p = pb_begin();
  r->base = PushbufferOffset(p);
  build(p, r->base);
  r->put = r->base + num_words * 4;
  setup(r->base);
  pb_end(p + num_words);

  const DWORD start = GetTickCount();
  while (GetTickCount() - start < kRunTimeoutMs) {
    if (VIDEOREG(NV_PFIFO_INTR_0) & kIntrDmaPusher) {
      r->raised = true;
      break;
    }
    if (VIDEOREG(NV_PFIFO_CACHE1_DMA_GET) == r->put &&
        (VIDEOREG(NV_PFIFO_CACHE1_STATUS) &
         NV_PFIFO_CACHE1_STATUS_LOW_MARK_EMPTY)) {
      r->drained = true;
      break;
    }
  }
  Snapshot(r);

  if (r->raised) {
    const DWORD halt_start = GetTickCount();
    while (GetTickCount() - halt_start < kHaltWatchMs) {
    }
    r->moved_after_error = VIDEOREG(NV_PFIFO_CACHE1_DMA_GET) != r->s.dma_get;
  }

  // The pusher is stopped while GET moves off the faulting command, so
  // clearing DMA_STATE cannot make it fault on that command again.
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = NV_PFIFO_CACHE1_DMA_PUSH_ACCESS_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_GET) = VIDEOREG(NV_PFIFO_CACHE1_DMA_PUT);
  VIDEOREG(NV_PFIFO_CACHE1_DMA_SUBROUTINE) = 0;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_STATE) =
      NV_PFIFO_CACHE1_DMA_STATE_METHOD_COUNT_0;
  VIDEOREG(NV_PFIFO_INTR_0) = kIntrDmaPusher;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = NV_PFIFO_CACHE1_DMA_PUSH_ACCESS_ENABLE;
  teardown();
  VIDEOREG(NV_PFIFO_INTR_EN_0) = intr_en;

  r->recovered = WaitForPfifoDrained(1000);
  PBKitPlusPlus::Pushbuffer::Flush();
  return r->recovered;
}

template <typename Build>
bool RunBatch(uint32_t num_words, Build build, PusherRun* r) {
  return RunBatch(
      num_words, build, [](uint32_t) {}, [] {}, r);
}

void LogRun(const char* label, const PusherRun& r) {
  TEST_INFO_EX(
      TestFields(
          "case", label, "raised", static_cast<uint32_t>(r.raised), "drained",
          static_cast<uint32_t>(r.drained), "error_code", ErrorCode(r),
          "get_word", GetWord(r), "moved_after_error",
          static_cast<uint32_t>(r.moved_after_error), "base", Hex32(r.base),
          "dma_get", Hex32(r.s.dma_get), "dma_put", Hex32(r.s.dma_put),
          "dma_state", Hex32(r.s.dma_state), "dma_push", Hex32(r.s.dma_push),
          "subroutine", Hex32(r.subroutine), "dcount", Hex32(r.dcount),
          "get_jmp_shadow", Hex32(r.jmp_shadow), "rsvd_shadow",
          Hex32(r.rsvd_shadow), "data_shadow", Hex32(r.data_shadow), "intr0",
          Hex32(r.intr0), "cache1_status", Hex32(r.s.cache1_status)),
      "%s: raised %d, error %u, DMA_GET word %u, DMA_STATE %08X, "
      "SUBROUTINE %08X, RSVD_SHADOW %08X",
      label, r.raised, ErrorCode(r), GetWord(r), r.s.dma_state, r.subroutine,
      r.rsvd_shadow);
}

//! Checks a run that must stop on a pusher error with `expected_code`.
bool CheckError(const char* label, const PusherRun& r, uint32_t expected_code) {
  LogRun(label, r);
  bool pass = true;
  if (!r.raised) {
    TEST_FAIL("%s: no DMA_PUSHER interrupt (drained %d).", label, r.drained);
    return false;
  }
  if (ErrorCode(r) == expected_code) {
    TEST_PASS("%s: DMA_STATE error %u.", label, expected_code);
  } else {
    TEST_FAIL_EX(TestFields("expected", expected_code, "actual", ErrorCode(r)),
                 "%s: DMA_STATE error %u, expected %u.", label, ErrorCode(r),
                 expected_code);
    pass = false;
  }
  if (r.moved_after_error) {
    TEST_FAIL("%s: DMA_GET kept moving after the error.", label);
    pass = false;
  } else {
    TEST_PASS("%s: DMA_GET held at word %u.", label, GetWord(r));
  }
  return pass;
}

bool CheckRecovered(const char* label, const PusherRun& r) {
  if (!r.recovered) {
    TEST_FAIL("%s: PFIFO did not drain after clearing the error.", label);
  }
  return r.recovered;
}

}  // namespace

bool TestPfifoPusherReservedCommand::Test() {
  static constexpr struct {
    const char* label;
    uint32_t word;
  } kWords[] = {
      {"low bits 3 (0x00000003)", 0x00000003},
      {"header bit 16 (0x00010000)", 0x00010000},
      {"header bit 31 (0x80000000)", 0x80000000},
  };

  bool pass = true;
  for (const auto& w : kWords) {
    PusherRun r;
    const bool ok = RunBatch(
        5,
        [&](uint32_t* p, uint32_t) {
          p[0] = IncrementingHeader(NV097_SET_COLOR_CLEAR_VALUE, 1);
          p[1] = 0x11223344;
          p[2] = w.word;
          p[3] = NonIncrementingHeader(NV097_NO_OPERATION, 1);
          p[4] = 0;
        },
        &r);
    pass &= CheckError(w.label, r, kErrorInvalidCmd);
    if (!ok) {
      return CheckRecovered(w.label, r) && false;
    }
  }
  return pass;
}

bool TestPfifoPusherReturnWithoutCall::Test() {
  PusherRun r;
  const bool ok = RunBatch(
      5,
      [](uint32_t* p, uint32_t) {
        p[0] = NonIncrementingHeader(NV097_NO_OPERATION, 1);
        p[1] = 0;
        p[2] = kCmdReturn;
        p[3] = NonIncrementingHeader(NV097_NO_OPERATION, 1);
        p[4] = 0;
      },
      &r);
  // Recorded only: RETURN is reported to misbehave on NV2A hardware, so no
  // outcome is asserted.
  LogRun("RETURN without CALL", r);
  TEST_INFO_EX(
      TestFields("raised", static_cast<uint32_t>(r.raised), "drained",
                 static_cast<uint32_t>(r.drained), "error_code", ErrorCode(r),
                 "get_word", GetWord(r), "moved_after_error",
                 static_cast<uint32_t>(r.moved_after_error)),
      "RETURN without CALL: raised %d, drained %d, error %u, DMA_GET "
      "word %u (RETURN at word 2).",
      r.raised, r.drained, ErrorCode(r), GetWord(r));
  return CheckRecovered("RETURN without CALL", r) && ok;
}

bool TestPfifoPusherCallWhileActive::Test() {
  // [0] JUMP over the subroutines; [1] sub1: OLD_JUMP back to [5];
  // [2] sub2: OLD_JUMP back to [6]; [4] CALL sub1; [5] CALL sub2 (the
  // subroutine flag still set); [6] NOP.
  PusherRun r;
  const bool ok = RunBatch(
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
  LogRun("CALL while active", r);
  TEST_INFO_EX(
      TestFields("raised", static_cast<uint32_t>(r.raised), "drained",
                 static_cast<uint32_t>(r.drained), "error_code", ErrorCode(r),
                 "get_word", GetWord(r), "subroutine", Hex32(r.subroutine),
                 "first_return", Hex32(r.base + 5 * 4), "second_return",
                 Hex32(r.base + 6 * 4)),
      "CALL while active: raised %d, drained %d, error %u, DMA_GET word %u, "
      "DMA_SUBROUTINE %08X (returns: first %08X, second %08X).",
      r.raised, r.drained, ErrorCode(r), GetWord(r), r.subroutine,
      r.base + 5 * 4, r.base + 6 * 4);
  return CheckRecovered("CALL while active", r) && ok;
}

bool TestPfifoPusherDmaLimit::Test() {
  static struct s_CtxDma limit_dma;
  static bool created = false;
  if (!created) {
    pb_create_dma_ctx(0x7E570001, DMA_CLASS_2, 0, MAXRAM, &limit_dma);
    created = true;
  }

  static constexpr struct {
    const char* label;
    int32_t delta;
  } kLimits[] = {
      {"limit W - 1", -1},
      {"limit W", 0},
      {"limit W + 3", 3},
  };

  bool pass = true;
  for (const auto& l : kLimits) {
    uint32_t original_inst = 0;
    uint32_t limit = 0;
    PusherRun r;
    const bool ok = RunBatch(
        kLimitBatchWords + 1,
        [](uint32_t* p, uint32_t) {
          p[0] = NonIncrementingHeader(NV097_NO_OPERATION, kLimitBatchWords);
          for (uint32_t i = 1; i <= kLimitBatchWords; ++i) {
            p[i] = 0;
          }
        },
        [&](uint32_t base) {
          limit = base + kLimitWord * 4 + l.delta;
          VIDEOREG(NV_PRAMIN + (limit_dma.Inst << 4) + 0x04) = limit;
          original_inst = VIDEOREG(NV_PFIFO_CACHE1_DMA_INSTANCE);
          SetPusherDmaInstance(limit_dma.Inst);
        },
        [&] { SetPusherDmaInstance(original_inst); }, &r);

    LogRun(l.label, r);
    TEST_INFO_EX(TestFields("case", l.label, "limit", Hex32(limit),
                            "limit_word", kLimitWord, "get_word", GetWord(r),
                            "error_code", ErrorCode(r)),
                 "%s: limit %08X, fault %d at DMA_GET word %u (W = %u).",
                 l.label, limit, r.raised, GetWord(r), kLimitWord);

    if (l.delta < 0) {
      if (r.raised && ErrorCode(r) == kErrorMemFault &&
          GetWord(r) <= kLimitWord) {
        TEST_PASS("%s: MEM_FAULT before word W.", l.label);
      } else {
        TEST_FAIL("%s: raised %d, error %u, DMA_GET word %u.", l.label,
                  r.raised, ErrorCode(r), GetWord(r));
        pass = false;
      }
    } else if (l.delta == 3) {
      if (r.drained || GetWord(r) > kLimitWord) {
        TEST_PASS("%s: word W was processed.", l.label);
      } else {
        TEST_FAIL("%s: stopped at DMA_GET word %u.", l.label, GetWord(r));
        pass = false;
      }
    }
    if (!ok) {
      return CheckRecovered(l.label, r) && false;
    }
  }
  return pass;
}

bool TestPfifoPusherShadowRegisters::Test() {
  static constexpr struct {
    const char* label;
    bool old_jump;
  } kRuns[] = {
      {"JUMP", false},
      {"OLD_JUMP", true},
  };

  bool pass = true;
  for (const auto& run : kRuns) {
    PusherRun r;
    const bool ok = RunBatch(
        7,
        [&](uint32_t* p, uint32_t base) {
          p[0] = NonIncrementingHeader(NV097_SET_COLOR_CLEAR_VALUE, 2);
          p[1] = 0xA1A1A1A1;
          p[2] = 0xB2B2B2B2;
          p[3] = run.old_jump ? OldJump(base + 5 * 4) : Jump(base + 5 * 4);
          p[4] = 0xDEADBEEF;
          p[5] = IncrementingHeader(NV097_SET_COLOR_CLEAR_VALUE, 1);
          p[6] = 0xC3C3C3C3;
        },
        &r);
    LogRun(run.label, r);
    TEST_INFO_EX(
        TestFields("case", run.label, "jump_word_offset", Hex32(r.base + 3 * 4),
                   "jump_target", Hex32(r.base + 5 * 4), "get_jmp_shadow",
                   Hex32(r.jmp_shadow), "rsvd_shadow", Hex32(r.rsvd_shadow),
                   "data_shadow", Hex32(r.data_shadow), "dcount",
                   Hex32(r.dcount)),
        "%s: jump word at %08X; GET_JMP_SHADOW %08X, RSVD_SHADOW "
        "%08X, DATA_SHADOW %08X, DCOUNT %08X",
        run.label, r.base + 3 * 4, r.jmp_shadow, r.rsvd_shadow, r.data_shadow,
        r.dcount);
    if (r.drained && !r.raised) {
      TEST_PASS("%s: batch drained without a pusher error.", run.label);
    } else {
      TEST_FAIL("%s: raised %d, error %u, DMA_GET word %u.", run.label,
                r.raised, ErrorCode(r), GetWord(r));
      pass = false;
    }
    if (!ok) {
      return CheckRecovered(run.label, r) && false;
    }
  }
  return pass;
}
