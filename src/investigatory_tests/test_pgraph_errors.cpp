#include "test_pgraph_errors.h"

#include <pbkit/pbkit.h>
#include <windows.h>

#include <iterator>
#include <memory>

#include "investigatory_tests/pgraph_error_common.h"
#include "nv2astate.h"
#include "pushbuffer.h"
#include "shaders/passthrough_vertex_shader.h"
#include "test_log.h"
#include "test_util.h"

using namespace PBKitPlusPlus;

namespace {

constexpr uint32_t kPgraphTexPalette0 = 0x00401A34;
//! Fields of SET_TEXTURE_PALETTE that NV_PGRAPH_TEXPALETTE0 keeps: offset
//! (31:6), length (3:2) and context DMA (0).
constexpr uint32_t kPaletteKeptBits = 0xFFFFFFCD;
//! A RAM offset for the palette cases; nothing reads from it.
constexpr uint32_t kPaletteBase = 0x00200000;

constexpr uint32_t kNsourceLimitColor = 0x00000010;
constexpr uint32_t kNsourceLimitZeta = 0x00000020;

constexpr uint32_t kSurfaceFormatSwizzledA8R8G8B8Z24S8 = 0x06060228;
constexpr uint32_t kLinearPitch = kFramebufferWidth * 4;

//! SET_TEXTURE_FORMAT word: context DMA A, border from colour, 2D, one level,
//! 16x16, with the colour format in bits 15:8.
constexpr uint32_t TextureFormat(uint32_t color_format) {
  return 0x04410029 | (color_format << 8);
}
constexpr uint32_t kTexFormatLinearA8R8G8B8 = 0x12;
constexpr uint32_t kTexFormatSwizzledA8R8G8B8 = 0x06;
constexpr uint32_t kTexFormatDxt1 = 0x0C;

constexpr uint32_t kWhite = 0x00FFFFFF;

NV2AState* g_state;
std::shared_ptr<PassthroughVertexShader> g_passthrough;

//! A render state for the draw cases: an A8R8G8B8/Z24S8 640x480 target, the
//! passthrough vertex shader and the vertex diffuse as the final colour.
NV2AState& DrawState() {
  if (!g_state) {
    g_state = new NV2AState(kFramebufferWidth, kFramebufferHeight, 64, 64, 1);
    g_passthrough = std::make_shared<PassthroughVertexShader>();
  }
  auto& state = *g_state;
  state.SetSurfaceFormat(NV2AState::SCF_A8R8G8B8, NV2AState::SZF_Z24S8,
                         kFramebufferWidth, kFramebufferHeight);
  Pushbuffer::Begin();
  Pushbuffer::Push(NV097_SET_SURFACE_PITCH,
                   SET_MASK(NV097_SET_SURFACE_PITCH_COLOR, kLinearPitch) |
                       SET_MASK(NV097_SET_SURFACE_PITCH_ZETA, kLinearPitch));
  Pushbuffer::Push(NV097_SET_SURFACE_CLIP_HORIZONTAL, kFramebufferWidth << 16);
  Pushbuffer::Push(NV097_SET_SURFACE_CLIP_VERTICAL, kFramebufferHeight << 16);
  Pushbuffer::Push(NV097_SET_LIGHTING_ENABLE, false);
  Pushbuffer::Push(NV097_SET_CULL_FACE_ENABLE, false);
  Pushbuffer::Push(NV097_SET_COLOR_MASK,
                   NV097_SET_COLOR_MASK_BLUE_WRITE_ENABLE |
                       NV097_SET_COLOR_MASK_GREEN_WRITE_ENABLE |
                       NV097_SET_COLOR_MASK_RED_WRITE_ENABLE |
                       NV097_SET_COLOR_MASK_ALPHA_WRITE_ENABLE);
  Pushbuffer::Push(NV097_SET_DEPTH_TEST_ENABLE, false);
  Pushbuffer::Push(NV097_SET_DEPTH_MASK, true);
  Pushbuffer::Push(NV097_SET_STENCIL_TEST_ENABLE, false);
  Pushbuffer::Push(NV097_SET_STENCIL_MASK, 0xFF);
  Pushbuffer::End();
  NV2AState::SetWindowClipExclusive(false);
  NV2AState::SetWindowClip(kFramebufferWidth, kFramebufferHeight);
  state.SetBlend(false);
  state.DisableTextureStages();
  state.SetupTextureStages();
  state.ClearInputColorCombiners();
  state.ClearInputAlphaCombiners();
  state.ClearOutputColorCombiners();
  state.ClearOutputAlphaCombiners();
  state.SetCombinerControl(1);
  state.SetFinalCombiner0Just(NV2AState::SRC_DIFFUSE);
  state.SetFinalCombiner1Just(NV2AState::SRC_ZERO, true, true);
  state.SetVertexShaderProgram(g_passthrough);
  return state;
}

//! The back buffer pixel at (x, y), once PGRAPH is idle.
uint32_t ReadPixel(uint32_t x, uint32_t y) {
  NV2AState::PBKitBusyWait();
  const auto* fb = reinterpret_cast<const uint8_t*>(pb_back_buffer());
  return reinterpret_cast<const uint32_t*>(fb + y * pb_back_buffer_pitch())[x] &
         0x00FFFFFF;
}

//! Puts pbkit's own surface setup back after a case changed it.
void RestorePbkitTarget() {
  if (g_state) {
    g_state->SetVertexShaderProgram(nullptr);
  }
  pb_target_back_buffer();
  PBKitPlusPlus::Pushbuffer::Flush();
}

}  // namespace

bool TestPgraphTexturePaletteAlignment::Test() {
  struct Case {
    const char* label;
    uint32_t data;
  };
  static constexpr Case kCases[] = {
      {"1024-aligned, 256 entries", kPaletteBase},
      {"64-aligned, 256 entries", kPaletteBase + 0x40},
      {"128-aligned, 256 entries", kPaletteBase + 0x80},
      {"256-aligned, 256 entries", kPaletteBase + 0x100},
      {"64-aligned, 32 entries", kPaletteBase + 0x40 + (3 << 2)},
      {"64-aligned, bits 5:4 set", kPaletteBase + 0x40 + 0x30},
  };

  for (const auto& c : kCases) {
    TEST_INFO("%s: starting.", c.label);
    PgraphRun r;
    const uint32_t data = c.data | 1;  // context DMA A
    RunPgraphBatch(
        [data] {
          Pushbuffer::Begin();
          Pushbuffer::Push(NV097_SET_TEXTURE_PALETTE, data);
          Pushbuffer::End();
        },
        &r);
    const uint32_t readback = VIDEOREG(kPgraphTexPalette0);
    LogPgraphRun(c.label, r);
    TEST_INFO_EX(TestFields("case", c.label, "data", Hex32(data), "texpalette0",
                            Hex32(readback), "taken_predicts",
                            Hex32(data & kPaletteKeptBits)),
                 "%s: wrote %08X; error predicts a trap at 1B20, taken "
                 "predicts TEXPALETTE0 %08X; measured error %d, TEXPALETTE0 "
                 "%08X.",
                 c.label, data, data & kPaletteKeptBits, r.raised, readback);
    if (!CheckPgraphRecovered(c.label, r)) {
      return false;
    }
  }
  Pushbuffer::Begin();
  Pushbuffer::Push(NV097_SET_TEXTURE_PALETTE, 0);
  Pushbuffer::End();
  return true;
}

bool TestPgraphSurfacePitchAlignment::Test() {
  struct Case {
    const char* label;
    bool swizzled;
    uint32_t color_pitch;
    uint32_t zeta_pitch;
  };
  static constexpr Case kCases[] = {
      {"linear, both 64-aligned", false, kLinearPitch, kLinearPitch},
      {"linear, colour 16-aligned", false, kLinearPitch + 0x10, kLinearPitch},
      {"linear, zeta 16-aligned", false, kLinearPitch, kLinearPitch + 0x10},
      {"linear, colour 4-aligned", false, kLinearPitch + 0x04, kLinearPitch},
      {"swizzled, both 64-aligned", true, kLinearPitch, kLinearPitch},
      {"swizzled, colour 16-aligned", true, kLinearPitch + 0x10, kLinearPitch},
  };

  for (const auto& c : kCases) {
    TEST_INFO("%s: starting.", c.label);
    PgraphRun r;
    const uint32_t pitch =
        SET_MASK(NV097_SET_SURFACE_PITCH_COLOR, c.color_pitch) |
        SET_MASK(NV097_SET_SURFACE_PITCH_ZETA, c.zeta_pitch);
    const bool swizzled = c.swizzled;
    RunPgraphBatch(
        [pitch, swizzled] {
          Pushbuffer::Begin();
          if (swizzled) {
            Pushbuffer::Push(NV097_SET_SURFACE_FORMAT,
                             kSurfaceFormatSwizzledA8R8G8B8Z24S8);
          }
          Pushbuffer::Push(NV097_SET_SURFACE_PITCH, pitch);
          Pushbuffer::End();
        },
        &r);
    LogPgraphRun(c.label, r);
    TEST_INFO_EX(TestFields("case", c.label, "pitch", Hex32(pitch), "swizzled",
                            static_cast<uint32_t>(c.swizzled)),
                 "%s: pitch word %08X; error predicts a trap at 020C, "
                 "accepted predicts none; measured error %d at %04X.",
                 c.label, pitch, r.raised, r.raised ? TrappedMethod(r) : 0);
    if (!CheckPgraphRecovered(c.label, r)) {
      return false;
    }
    RestorePbkitTarget();
  }
  return true;
}

bool TestPgraphTextureControl1Pitch::Test() {
  struct Case {
    const char* label;
    uint32_t format;
    uint32_t pitch;
  };
  static constexpr Case kCases[] = {
      {"linear, pitch 64", kTexFormatLinearA8R8G8B8, 0x40},
      {"linear, pitch 80", kTexFormatLinearA8R8G8B8, 0x50},
      {"swizzled, pitch 80", kTexFormatSwizzledA8R8G8B8, 0x50},
      {"DXT1, pitch 80", kTexFormatDxt1, 0x50},
  };

  for (const auto& c : kCases) {
    TEST_INFO("%s: starting.", c.label);
    PgraphRun r;
    const uint32_t format = TextureFormat(c.format);
    const uint32_t control1 = c.pitch << 16;
    RunPgraphBatch(
        [format, control1] {
          Pushbuffer::Begin();
          Pushbuffer::Push(NV097_SET_TEXTURE_FORMAT, format);
          Pushbuffer::Push(NV097_SET_TEXTURE_CONTROL1, control1);
          Pushbuffer::End();
        },
        &r);
    LogPgraphRun(c.label, r);
    TEST_INFO_EX(TestFields("case", c.label, "format", Hex32(format),
                            "control1", Hex32(control1)),
                 "%s: error predicts a trap at 1B10 (XODK: every format), "
                 "accepted predicts none; measured error %d at %04X.",
                 c.label, r.raised, r.raised ? TrappedMethod(r) : 0);
    if (!CheckPgraphRecovered(c.label, r)) {
      return false;
    }
  }
  Pushbuffer::Begin();
  Pushbuffer::Push(NV097_SET_TEXTURE_FORMAT,
                   TextureFormat(kTexFormatLinearA8R8G8B8));
  Pushbuffer::Push(NV097_SET_TEXTURE_CONTROL1, 0x40 << 16);
  Pushbuffer::End();
  return true;
}

bool TestPgraphWriteNothingDraw::Test() {
  struct Case {
    const char* label;
    uint32_t color_mask;
    bool depth_test;
    bool depth_mask;
    bool stencil_test;
  };
  static constexpr uint32_t kAllChannels =
      NV097_SET_COLOR_MASK_BLUE_WRITE_ENABLE |
      NV097_SET_COLOR_MASK_GREEN_WRITE_ENABLE |
      NV097_SET_COLOR_MASK_RED_WRITE_ENABLE |
      NV097_SET_COLOR_MASK_ALPHA_WRITE_ENABLE;
  static constexpr Case kCases[] = {
      {"colour written (control)", kAllChannels, false, true, false},
      {"nothing written", 0, false, true, false},
      {"depth test on, depth writes off", 0, true, false, false},
      {"stencil test on, stencil writes off", 0, false, true, true},
  };

  const uint32_t saved_debug7 = VIDEOREG(kPgraphDebug7);
  bool ok = true;
  for (const auto& c : kCases) {
    TEST_INFO("%s: starting.", c.label);
    auto& state = DrawState();
    state.PrepareDraw(0xFF000000);
    VIDEOREG(kPgraphDebug7) = saved_debug7 | kDebug7SurfaceWriteCheck;
    PgraphRun r;
    RunPgraphBatch(
        [&state, &c] {
          Pushbuffer::Begin();
          Pushbuffer::Push(NV097_SET_COLOR_MASK, c.color_mask);
          Pushbuffer::Push(NV097_SET_DEPTH_TEST_ENABLE, c.depth_test);
          Pushbuffer::Push(NV097_SET_DEPTH_FUNC, 0x207);  // ALWAYS
          Pushbuffer::Push(NV097_SET_DEPTH_MASK, c.depth_mask);
          Pushbuffer::Push(NV097_SET_STENCIL_TEST_ENABLE, c.stencil_test);
          Pushbuffer::Push(NV097_SET_STENCIL_MASK, 0);
          Pushbuffer::End();
          state.Begin(NV2AState::PRIMITIVE_TRIANGLES);
          state.SetDiffuse(0xFFFFFFFF);
          state.SetVertex(16.0f, 16.0f, 0.0f, 1.0f);
          state.SetVertex(48.0f, 16.0f, 0.0f, 1.0f);
          state.SetVertex(16.0f, 48.0f, 0.0f, 1.0f);
          state.End();
        },
        &r);
    LogPgraphRun(c.label, r);
    if (!CheckPgraphRecovered(c.label, r)) {
      return false;
    }
    VIDEOREG(kPgraphDebug7) = saved_debug7;
    const uint32_t pixel = ReadPixel(24, 24);
    const bool limit_color = r.raised && (r.nsource & kNsourceLimitColor);
    const bool limit_zeta = r.raised && (r.nsource & kNsourceLimitZeta);
    TEST_INFO_EX(
        TestFields("case", c.label, "limit_color",
                   static_cast<uint32_t>(limit_color), "limit_zeta",
                   static_cast<uint32_t>(limit_zeta), "pixel", Hex32(pixel),
                   "debug7", Hex32(saved_debug7 | kDebug7SurfaceWriteCheck)),
        "%s: XODK predicts LIMIT_COLOR | LIMIT_ZETA, none predicts no error; "
        "measured error %d, LIMIT_COLOR %d, LIMIT_ZETA %d, trapped at %04X "
        "(BEGIN_END 17FC), pixel %06X.",
        c.label, r.raised, limit_color, limit_zeta,
        r.raised ? TrappedMethod(r) : 0, pixel);
    if (c.color_mask && pixel != kWhite) {
      TEST_FAIL("%s: the triangle was not drawn.", c.label);
      ok = false;
    }
  }
  DrawState();
  RestorePbkitTarget();
  return ok;
}

bool TestPgraphDrawArraysStartLimit::Test() {
  static constexpr uint32_t kVertices = 0x10003;
  static constexpr uint32_t kStride = 16;
  struct Box {
    uint32_t first;
    float left;
  };
  // A: indices 0-2, C: 0xFFFD-0xFFFF, B: 0x10000-0x10002.
  static constexpr Box kBoxes[] = {
      {0, 16.0f}, {0x10000, 80.0f}, {0xFFFD, 144.0f}};

  auto* vertices = static_cast<float*>(MmAllocateContiguousMemoryEx(
      kVertices * kStride, 0, MAXRAM, 0, PAGE_WRITECOMBINE | PAGE_READWRITE));
  if (!vertices) {
    TEST_FAIL("Could not allocate the vertex array.");
    return false;
  }
  memset(vertices, 0, kVertices * kStride);
  for (const auto& b : kBoxes) {
    const float corners[3][2] = {
        {b.left, 16.0f}, {b.left + 32.0f, 16.0f}, {b.left, 48.0f}};
    for (uint32_t i = 0; i < 3; ++i) {
      float* v = vertices + (b.first + i) * 4;
      v[0] = corners[i][0];
      v[1] = corners[i][1];
      v[2] = 0.0f;
      v[3] = 1.0f;
    }
  }
  const uint32_t array_offset =
      reinterpret_cast<uint32_t>(vertices) & 0x03FFFFFF;

  struct Case {
    const char* label;
    uint32_t start;
  };
  static constexpr Case kCases[] = {
      {"start 0 (control)", 0},
      {"start 0xFFFD (control)", 0xFFFD},
      {"start 0x10000", 0x10000},
  };

  bool ok = true;
  for (const auto& c : kCases) {
    TEST_INFO("%s: starting.", c.label);
    auto& state = DrawState();
    state.PrepareDraw(0xFF000000);
    PgraphRun r;
    const uint32_t start = c.start;
    RunPgraphBatch(
        [start, array_offset] {
          Pushbuffer::Begin();
          for (uint32_t i = 0; i < 16; ++i) {
            Pushbuffer::Push(NV097_SET_VERTEX_DATA_ARRAY_FORMAT + i * 4,
                             i == 0 ? (kStride << 8) | (4 << 4) | 2 : 2);
          }
          Pushbuffer::Push(NV097_SET_VERTEX_DATA_ARRAY_OFFSET, array_offset);
          Pushbuffer::Push(NV097_SET_VERTEX_DATA4UB + 3 * 4, 0xFFFFFFFF);
          Pushbuffer::Push(NV097_BREAK_VERTEX_BUFFER_CACHE, 0);
          Pushbuffer::Push(NV097_SET_BEGIN_END,
                           NV097_SET_BEGIN_END_OP_TRIANGLES);
          Pushbuffer::Push(NV097_DRAW_ARRAYS, (2u << 24) | start);
          Pushbuffer::Push(NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_END);
          Pushbuffer::End();
        },
        &r);
    LogPgraphRun(c.label, r);
    if (!CheckPgraphRecovered(c.label, r)) {
      return false;
    }
    uint32_t pixels[std::size(kBoxes)];
    for (uint32_t i = 0; i < std::size(kBoxes); ++i) {
      pixels[i] = ReadPixel(static_cast<uint32_t>(kBoxes[i].left) + 8, 24);
    }
    TEST_INFO_EX(TestFields("case", c.label, "start", Hex32(c.start), "box_a",
                            Hex32(pixels[0]), "box_b", Hex32(pixels[1]),
                            "box_c", Hex32(pixels[2])),
                 "%s: whole start predicts box %s, modulo 0x10000 predicts "
                 "box %s, error predicts a trap at 1810; measured error %d "
                 "at %04X, A %06X, B %06X, C %06X.",
                 c.label,
                 c.start == 0        ? "A"
                 : c.start == 0xFFFD ? "C"
                                     : "B",
                 c.start == 0xFFFD ? "C" : "A", r.raised,
                 r.raised ? TrappedMethod(r) : 0, pixels[0], pixels[1],
                 pixels[2]);
    if (c.start <= 0xFFFF &&
        (pixels[0] != (c.start == 0 ? kWhite : 0) || pixels[1] != 0 ||
         pixels[2] != (c.start == 0xFFFD ? kWhite : 0))) {
      TEST_FAIL("%s: expected only its own box to be drawn.", c.label);
      ok = false;
    }
  }
  RestorePbkitTarget();
  MmFreeContiguousMemory(vertices);
  return ok;
}
