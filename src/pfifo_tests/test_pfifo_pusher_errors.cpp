#include "test_pfifo_pusher_errors.h"

#include "pfifo_pusher_test_common.h"
#include "test_log.h"

namespace {

constexpr uint32_t kErrorInvalidCmd = 4;
constexpr uint32_t kErrorMemFault = 6;

constexpr uint32_t kLimitBatchWords = 32;
//! Index (from the batch start) of the word the limits are placed around.
constexpr uint32_t kLimitWord = 16;

//! Points the pusher at DMA object instance `inst` (the pbkit init sequence).
void SetPusherDmaInstance(uint32_t inst) {
  VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_ALL_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = NV_PFIFO_CACHE1_DMA_PUSH_ACCESS_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_INSTANCE) = inst;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_CTL) = NV_PFIFO_CACHE1_DMA_CTL_ALL_DISABLE;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = NV_PFIFO_CACHE1_DMA_PUSH_ACCESS_ENABLE;
  VIDEOREG(NV_PFIFO_CACHES) = NV_PFIFO_CACHES_REASSIGN_ENABLED;
}

//! Checks a run that must stop on a pusher error with `expected_code`.
bool CheckError(const char* label, const PusherRun& r, uint32_t expected_code) {
  LogPusherRun(label, r);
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
    TEST_PASS("%s: DMA_GET held at word %d.", label, GetWord(r));
  }
  return pass;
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
    const bool ok = RunPusherBatch(
        5,
        [&](uint32_t* p, uint32_t) {
          p[0] = IncrementingHeader(NV097_SET_COLOR_CLEAR_VALUE, 1);
          p[1] = 0x11223344;
          p[2] = w.word;
          p[3] = NonIncrementingHeader(NV097_NO_OPERATION, 1);
          p[4] = 0;
        },
        &r);
    if (!r.started) {
      return CheckRecovered(w.label, r);
    }
    pass &= CheckError(w.label, r, kErrorInvalidCmd);
    if (!ok) {
      return CheckRecovered(w.label, r) && false;
    }
  }
  return pass;
}

bool TestPfifoPusherDmaLimit::Test() {
  static struct s_CtxDma limit_dma;
  static bool created = false;
  if (!created) {
    pb_create_dma_ctx(0x7E570001, DMA_CLASS_2, 0, MAXRAM, &limit_dma);
    created = true;
  }

  // The fault GETs are those measured on hardware: the pusher stops 8 bytes
  // past the 8-byte unit that holds the limit, so up to two words beyond the
  // limit are processed.
  static constexpr struct {
    const char* label;
    int32_t delta;
    int32_t expected_get_word;
  } kLimits[] = {
      {"limit W - 1", -1, 18},
      {"limit W", 0, 20},
      {"limit W + 3", 3, 20},
  };

  bool pass = true;
  for (const auto& l : kLimits) {
    uint32_t original_inst = 0;
    uint32_t limit = 0;
    PusherRun r;
    const bool ok = RunPusherBatch(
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
    if (!r.started) {
      return CheckRecovered(l.label, r);
    }

    TEST_INFO_EX(TestFields("case", l.label, "limit", Hex32(limit),
                            "limit_word", kLimitWord, "get_word", GetWord(r),
                            "error_code", ErrorCode(r)),
                 "%s: limit %08X, fault %d at DMA_GET word %d (W = %u).",
                 l.label, limit, r.raised, GetWord(r), kLimitWord);

    pass &= CheckError(l.label, r, kErrorMemFault);
    if (r.raised) {
      if (GetInBatch(r) && GetWord(r) == l.expected_get_word) {
        TEST_PASS("%s: MEM_FAULT at DMA_GET word %d.", l.label, GetWord(r));
      } else {
        TEST_FAIL_EX(
            TestFields("expected", l.expected_get_word, "actual", GetWord(r)),
            "%s: MEM_FAULT at DMA_GET word %d, expected %d.", l.label,
            GetWord(r), l.expected_get_word);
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
    const bool ok = RunPusherBatch(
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
    if (!r.started) {
      return CheckRecovered(run.label, r);
    }
    LogPusherRun(run.label, r);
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
      TEST_FAIL("%s: raised %d, error %u, DMA_GET word %d.", run.label,
                r.raised, ErrorCode(r), GetWord(r));
      pass = false;
    }
    if (!ok) {
      return CheckRecovered(run.label, r) && false;
    }
  }
  return pass;
}
