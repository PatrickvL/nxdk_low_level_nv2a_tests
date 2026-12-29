#include "test_pgraph_state_errors.h"

#include <pbkit/pbkit.h>
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <iterator>

#include "investigatory_tests/pgraph_error_common.h"
#include "nv2astate.h"
#include "pushbuffer.h"
#include "test_log.h"
#include "test_util.h"

using namespace PBKitPlusPlus;

namespace {

//! NV_PGRAPH_ANTIALIASING, PGRAPH's copy of SET_SMOOTHING_CONTROL (xemu's
//! nv2a_regs.h names it).
constexpr uint32_t kPgraphAntialiasing = 0x00401800;
constexpr uint32_t kSetSmoothingControl = 0x00001D7C;
//! What pb_init writes to SET_SMOOTHING_CONTROL (multisampling on, all 16
//! sample mask bits set).
constexpr uint32_t kPbInitSmoothing = 0xFFFF0001;
//! The bits envytools' hwtest keeps for SET_SMOOTHING_CONTROL on NV20.
constexpr uint32_t kSmoothingMask = 0xFFFF0111;
constexpr uint32_t kNsourceStateInvalid = 0x00000800;
constexpr uint32_t kClearValue = 0x9ABCDEF7;

//! SET_SURFACE_FORMAT: linear, one sample, Z16 for the 16-bit colour formats
//! and Z24S8 otherwise, as the probe set them.
constexpr uint32_t SurfaceFormat(uint32_t color_format) {
  return (color_format <= 3 ? 0x110 : 0x120) | color_format;
}

uint32_t ReadPixel32(uint32_t x, uint32_t y) {
  NV2AState::PBKitBusyWait();
  const auto* fb = reinterpret_cast<const uint8_t*>(pb_back_buffer());
  return *reinterpret_cast<const volatile uint32_t*>(
      fb + y * pb_back_buffer_pitch() + x * 4);
}

uint32_t ReadPixel16(uint32_t x, uint32_t y) {
  NV2AState::PBKitBusyWait();
  const auto* fb = reinterpret_cast<const uint8_t*>(pb_back_buffer());
  return *reinterpret_cast<const volatile uint16_t*>(
      fb + y * pb_back_buffer_pitch() + x * 2);
}

//! A white triangle over (16..48, 16..48) in immediate mode.
void DrawImmediateTriangle(NV2AState& state) {
  state.Begin(NV2AState::PRIMITIVE_TRIANGLES);
  state.SetDiffuse(0xFFFFFFFF);
  state.SetVertex(16.0f, 16.0f, 0.0f, 1.0f);
  state.SetVertex(48.0f, 16.0f, 0.0f, 1.0f);
  state.SetVertex(16.0f, 48.0f, 0.0f, 1.0f);
  state.End();
}

//! Fails and parks the CPU if a batch did not drain.
void StopIfStuck(const char* label, const PgraphRun& r) {
  if (r.recovered) {
    return;
  }
  CheckPgraphRecovered(label, r);
  TEST_INFO(
      "Stopping: no further case runs and the results screen is not drawn.");
  ParkWithStalledGpu();
}

void RestoreDrawState() {
  PgraphErrorDrawState().PrepareDraw(0xFF000000);
  RestorePbkitTarget();
}

}  // namespace

//! Writes SET_SMOOTHING_CONTROL with the error interrupt masked; logs the
//! error and the register read back after the write.
PgraphRun WriteSmoothingControl(const char* label, uint32_t value,
                                uint32_t* readback) {
  PgraphRun r;
  RunPgraphBatch(
      [value] {
        Pushbuffer::Begin();
        Pushbuffer::Push(kSetSmoothingControl, value);
        Pushbuffer::End();
      },
      &r);
  LogPgraphRun(label, r);
  StopIfStuck(label, r);
  *readback = VIDEOREG(kPgraphAntialiasing);
  TEST_INFO_EX(TestFields("case", label, "written", Hex32(value), "readback",
                          Hex32(*readback)),
               "%s: wrote %08X, register reads %08X.", label, value, *readback);
  return r;
}

bool TestPgraphSmoothingControlAfterPbInit::Test() {
  bool ok = true;
  const uint32_t found = VIDEOREG(kPgraphAntialiasing);
  TEST_INFO_EX(TestFields("antialiasing", Hex32(found)),
               "NV_PGRAPH_ANTIALIASING after pb_init: %08X.", found);
  if (found != kPbInitSmoothing) {
    TEST_FAIL("Expected the value pb_init wrote, %08X; read %08X.",
              kPbInitSmoothing, found);
    ok = false;
  }

  auto& state = PgraphErrorDrawState();
  state.PrepareDraw(0xFF000000);
  PgraphRun r;
  RunPgraphBatch([&state] { DrawImmediateTriangle(state); }, &r);
  LogPgraphRun("draw after pb_init", r);
  StopIfStuck("draw after pb_init", r);
  ok &= CheckNoPgraphError("draw after pb_init", r);
  const uint32_t pixel = ReadBackPixel(24, 24);
  TEST_INFO_EX(TestFields("pixel", Hex32(pixel)),
               "Draw after pb_init: pixel %06X.", pixel);
  if (pixel != kWhite) {
    TEST_FAIL("The draw did not write its pixel (read %06X).", pixel);
    ok = false;
  }

  // Inside the mask: taken as written.
  static constexpr uint32_t kInMask = 0x55550101;
  uint32_t readback;
  r = WriteSmoothingControl("in mask", kInMask, &readback);
  ok &= CheckNoPgraphError("in mask", r);
  if (readback != kInMask) {
    TEST_FAIL("in mask: expected the register to read %08X; read %08X.",
              kInMask, readback);
    ok = false;
  }

  // Outside the mask: envytools expects DATA_ERROR on NV20; only logged.
  static constexpr uint32_t kOutsideMask[] = {0xFFFF0003, 0xFFFF1001};
  for (uint32_t value : kOutsideMask) {
    char label[48];
    snprintf(label, sizeof(label), "outside mask %08X (bits %08X)", value,
             value & ~kSmoothingMask);
    TEST_INFO("%s: starting.", label);
    WriteSmoothingControl(label, value, &readback);
  }

  r = WriteSmoothingControl("restore", kPbInitSmoothing, &readback);
  ok &= CheckNoPgraphError("restore", r);
  if (readback != kPbInitSmoothing) {
    TEST_FAIL("restore: expected %08X; read %08X.", kPbInitSmoothing, readback);
    ok = false;
  }
  RestoreDrawState();
  return ok;
}

bool TestPgraphPartialClear16Bit::Test() {
  static constexpr uint32_t kFlags[] = {0xF0, 0x70, 0x10, 0x80};
  struct Format {
    uint32_t format;
    uint32_t expected[4];  //!< Retail console, per entry of kFlags.
  };
  static constexpr Format kFormats[] = {
      {1, {0x5EF7, 0x0000, 0x0000, 0x0000}},
      {2, {0xDEF7, 0x8000, 0x8000, 0x8000}},
      {3, {0xDEF7, 0x0000, 0x0000, 0x0000}},
      {8, {0x9ABCDEF7, 0x00BCDEF7, 0x00BC0000, 0x9A000000}},
  };

  bool ok = true;
  char label[64];
  for (const auto& f : kFormats) {
    const bool is_16bit = f.format <= 3;
    PgraphErrorDrawState().PrepareDraw(0xFF000000);
    snprintf(label, sizeof(label), "format %u, cleared to 0", f.format);
    TEST_INFO("%s: starting.", label);
    PgraphRun r;
    const uint32_t surface_format = SurfaceFormat(f.format);
    RunPgraphBatch(
        [surface_format] {
          Pushbuffer::Begin();
          Pushbuffer::Push(NV097_SET_SURFACE_FORMAT, surface_format);
          Pushbuffer::Push(NV097_SET_CLEAR_RECT_HORIZONTAL, 31 << 16);
          Pushbuffer::Push(NV097_SET_CLEAR_RECT_VERTICAL, 0);
          Pushbuffer::Push(NV097_SET_COLOR_CLEAR_VALUE, 0);
          Pushbuffer::Push(NV097_CLEAR_SURFACE, 0xF0);
          Pushbuffer::End();
        },
        &r);
    LogPgraphRun(label, r);
    StopIfStuck(label, r);
    ok &= CheckNoPgraphError(label, r);

    for (uint32_t i = 0; i < std::size(kFlags); ++i) {
      const uint32_t flags = kFlags[i];
      const uint32_t x0 = i * 8;
      snprintf(label, sizeof(label), "format %u, flags %02X", f.format, flags);
      TEST_INFO("%s: starting.", label);
      RunPgraphBatch(
          [x0, flags] {
            Pushbuffer::Begin();
            Pushbuffer::Push(NV097_SET_CLEAR_RECT_HORIZONTAL,
                             ((x0 + 7) << 16) | x0);
            Pushbuffer::Push(NV097_SET_CLEAR_RECT_VERTICAL, 0);
            Pushbuffer::Push(NV097_SET_COLOR_CLEAR_VALUE, kClearValue);
            Pushbuffer::Push(NV097_CLEAR_SURFACE, flags);
            Pushbuffer::End();
          },
          &r);
      LogPgraphRun(label, r);
      StopIfStuck(label, r);
      const uint32_t word =
          is_16bit ? ReadPixel16(x0 + 2, 0) : ReadPixel32(x0 + 2, 0);
      const bool refused = is_16bit && flags != 0xF0;
      TEST_INFO_EX(TestFields("case", label, "word", Hex32(word), "expected",
                              Hex32(f.expected[i])),
                   "%s: word %08X (retail console %08X, error %s).", label,
                   word, f.expected[i], refused ? "expected" : "not expected");
      if (refused && !r.raised) {
        TEST_FAIL("%s: expected an error; none raised.", label);
        ok = false;
      } else if (!refused) {
        ok &= CheckNoPgraphError(label, r);
      }
      if (word != f.expected[i]) {
        TEST_FAIL("%s: expected %08X, read %08X.", label, f.expected[i], word);
        ok = false;
      }
    }
  }
  RestoreDrawState();
  return ok;
}

bool TestPgraphWindowClipReversed::Test() {
  struct Case {
    const char* label;
    uint32_t horizontal;  //!< XMAX << 16 | XMIN
    uint32_t vertical;    //!< YMAX << 16 | YMIN
    bool draw;
    enum { kNoError, kError, kUnmeasured } expect;
  };
  static constexpr Case kCases[] = {
      {"x 10-20, y 20-30, draw (control)", 20 << 16 | 10, 30 << 16 | 20, true,
       Case::kNoError},
      {"x 10-10, y 20-20, draw (control)", 10 << 16 | 10, 20 << 16 | 20, true,
       Case::kNoError},
      {"x 20-10 reversed, no draw", 10 << 16 | 20, 30 << 16 | 20, false,
       Case::kUnmeasured},
      {"x 20-10 reversed, draw", 10 << 16 | 20, 30 << 16 | 20, true,
       Case::kError},
      {"y 30-20 reversed, no draw", 20 << 16 | 10, 20 << 16 | 30, false,
       Case::kUnmeasured},
      {"y 30-20 reversed, draw", 20 << 16 | 10, 20 << 16 | 30, true,
       Case::kUnmeasured},
  };

  bool ok = true;
  for (const auto& c : kCases) {
    TEST_INFO("%s: starting.", c.label);
    auto& state = PgraphErrorDrawState();
    state.PrepareDraw(0xFF000000);
    PgraphRun r;
    RunPgraphBatch(
        [&state, &c] {
          Pushbuffer::Begin();
          Pushbuffer::Push(NV097_SET_WINDOW_CLIP_HORIZONTAL, c.horizontal);
          Pushbuffer::Push(NV097_SET_WINDOW_CLIP_VERTICAL, c.vertical);
          Pushbuffer::End();
          if (c.draw) {
            DrawImmediateTriangle(state);
          }
        },
        &r);
    LogPgraphRun(c.label, r);
    StopIfStuck(c.label, r);
    const uint32_t pixel = ReadBackPixel(18, 24);
    TEST_INFO_EX(TestFields("case", c.label, "pixel_18_24", Hex32(pixel)),
                 "%s: pixel (18,24) %06X.", c.label, pixel);
    if (c.expect == Case::kNoError) {
      ok &= CheckNoPgraphError(c.label, r);
    } else if (c.expect == Case::kError && !r.raised) {
      TEST_FAIL("%s: expected an error; none raised.", c.label);
      ok = false;
    }
  }
  RestoreDrawState();
  return ok;
}

bool TestPgraphBlueToAlphaConflict::Test() {
  enum class Path { kDrawArrays, kArrayElement, kInlineArray, kImmediate };
  enum class Part { kNone, kAB, kCD };
  struct Case {
    const char* label;
    uint32_t stage;
    Part color;  //!< The colour output to R0, with its blue to alpha.
    Part alpha;  //!< The alpha output to R0.
    Path path;
    enum { kNoError, kStateInvalid, kUnmeasured } expect;
  };
  static constexpr Case kCases[] = {
      {"stage 0, colour AB, alpha discarded (control)", 0, Part::kAB,
       Part::kNone, Path::kDrawArrays, Case::kNoError},
      {"stage 0, colour CD, alpha AB", 0, Part::kCD, Part::kAB,
       Path::kDrawArrays, Case::kUnmeasured},
      {"stage 0, colour AB, alpha AB, DRAW_ARRAYS", 0, Part::kAB, Part::kAB,
       Path::kDrawArrays, Case::kStateInvalid},
      {"stage 0, colour CD, alpha CD, DRAW_ARRAYS", 0, Part::kCD, Part::kCD,
       Path::kDrawArrays, Case::kUnmeasured},
      {"stage 1, colour AB, alpha AB, DRAW_ARRAYS", 1, Part::kAB, Part::kAB,
       Path::kDrawArrays, Case::kUnmeasured},
      {"stage 0, colour AB, alpha AB, ARRAY_ELEMENT", 0, Part::kAB, Part::kAB,
       Path::kArrayElement, Case::kUnmeasured},
      {"stage 0, colour AB, alpha AB, INLINE_ARRAY", 0, Part::kAB, Part::kAB,
       Path::kInlineArray, Case::kUnmeasured},
      {"stage 0, colour AB, alpha AB, SET_VERTEX4F", 0, Part::kAB, Part::kAB,
       Path::kImmediate, Case::kUnmeasured},
  };
  static constexpr uint32_t kStride = 16;
  static constexpr float kCorners[3][4] = {{16.0f, 16.0f, 0.0f, 1.0f},
                                           {48.0f, 16.0f, 0.0f, 1.0f},
                                           {16.0f, 48.0f, 0.0f, 1.0f}};
  static constexpr uint32_t kDrawArraysWord = (2u << 24) | 0;

  auto* vertices = static_cast<float*>(MmAllocateContiguousMemoryEx(
      sizeof(kCorners), 0, MAXRAM, 0, PAGE_WRITECOMBINE | PAGE_READWRITE));
  if (!vertices) {
    TEST_FAIL("Could not allocate the vertex array.");
    return false;
  }
  memcpy(vertices, kCorners, sizeof(kCorners));
  const uint32_t array_offset =
      reinterpret_cast<uint32_t>(vertices) & 0x03FFFFFF;

  bool ok = true;
  for (const auto& c : kCases) {
    TEST_INFO("%s: starting.", c.label);
    auto& state = PgraphErrorDrawState();
    state.PrepareDraw(0xFF000000);
    const auto one = NV2AState::OneInput();
    const auto zero = NV2AState::ZeroInput();
    const auto diffuse = NV2AState::ColorInput(NV2AState::SRC_DIFFUSE);
    const auto diffuse_a = NV2AState::AlphaInput(NV2AState::SRC_DIFFUSE);
    const uint32_t s = c.stage;
    state.SetCombinerControl(static_cast<int>(s) + 1);
    if (c.color == Part::kAB) {
      state.SetInputColorCombiner(s, diffuse, one);
      state.SetOutputColorCombiner(
          s, NV2AState::DST_R0, NV2AState::DST_DISCARD, NV2AState::DST_DISCARD,
          false, false, NV2AState::SM_SUM, NV2AState::OP_IDENTITY, true, false);
    } else {
      state.SetInputColorCombiner(s, zero, zero, diffuse, one);
      state.SetOutputColorCombiner(
          s, NV2AState::DST_DISCARD, NV2AState::DST_R0, NV2AState::DST_DISCARD,
          false, false, NV2AState::SM_SUM, NV2AState::OP_IDENTITY, false, true);
    }
    if (c.alpha == Part::kAB) {
      state.SetInputAlphaCombiner(s, diffuse_a, one);
      state.SetOutputAlphaCombiner(s, NV2AState::DST_R0);
    } else if (c.alpha == Part::kCD) {
      state.SetInputAlphaCombiner(s, zero, zero, diffuse_a, one);
      state.SetOutputAlphaCombiner(s, NV2AState::DST_DISCARD,
                                   NV2AState::DST_R0);
    }
    state.SetFinalCombiner0Just(NV2AState::SRC_R0);

    PgraphRun r;
    const Path path = c.path;
    RunPgraphBatch(
        [&state, path, array_offset] {
          Pushbuffer::Begin();
          for (uint32_t i = 0; i < 16; ++i) {
            Pushbuffer::Push(NV097_SET_VERTEX_DATA_ARRAY_FORMAT + i * 4,
                             i == 0 ? (kStride << 8) | (4 << 4) | 2 : 2);
          }
          Pushbuffer::Push(NV097_SET_VERTEX_DATA_ARRAY_OFFSET, array_offset);
          Pushbuffer::Push(NV097_SET_VERTEX_DATA4UB + 3 * 4, 0xFFFFFFFF);
          Pushbuffer::Push(NV097_BREAK_VERTEX_BUFFER_CACHE, 0);
          Pushbuffer::End();
          if (path == Path::kImmediate) {
            DrawImmediateTriangle(state);
            return;
          }
          Pushbuffer::Begin();
          Pushbuffer::Push(NV097_SET_BEGIN_END,
                           NV097_SET_BEGIN_END_OP_TRIANGLES);
          switch (path) {
            case Path::kDrawArrays:
              Pushbuffer::Push(NV097_DRAW_ARRAYS, kDrawArraysWord);
              break;
            case Path::kArrayElement:
              Pushbuffer::Push(NV097_ARRAY_ELEMENT16, 1 << 16);
              Pushbuffer::Push(NV097_ARRAY_ELEMENT32, 2);
              break;
            default:
              for (const auto& v : kCorners) {
                for (float f : v) {
                  Pushbuffer::PushF(NV097_INLINE_ARRAY, f);
                }
              }
              break;
          }
          Pushbuffer::Push(NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_END);
          Pushbuffer::End();
        },
        &r);
    LogPgraphRun(c.label, r);
    StopIfStuck(c.label, r);
    const uint32_t pixel = ReadBackPixel(24, 24);
    TEST_INFO_EX(TestFields("case", c.label, "pixel", Hex32(pixel)),
                 "%s: pixel %06X.", c.label, pixel);
    if (c.expect == Case::kNoError) {
      ok &= CheckNoPgraphError(c.label, r);
    } else if (c.expect == Case::kStateInvalid) {
      if (!CheckPgraphError(c.label, r, kNsourceStateInvalid,
                            NV097_DRAW_ARRAYS)) {
        ok = false;
      } else if (r.trapped_data != kDrawArraysWord) {
        TEST_FAIL("%s: expected trapped data %08X, measured %08X.", c.label,
                  kDrawArraysWord, r.trapped_data);
        ok = false;
      }
      if (pixel != 0) {
        TEST_FAIL("%s: expected nothing drawn, read %06X.", c.label, pixel);
        ok = false;
      }
    }
  }
  MmFreeContiguousMemory(vertices);
  RestoreDrawState();
  return ok;
}
