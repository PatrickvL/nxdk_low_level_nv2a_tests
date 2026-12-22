#include "test_pgraph_errors.h"

#include <pbkit/pbkit.h>
#include <windows.h>

#include <iterator>

#include "investigatory_tests/pgraph_error_common.h"
#include "nv2astate.h"
#include "pushbuffer.h"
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

}  // namespace

bool TestPgraphTexturePaletteAlignment::Test() {
  struct Case {
    const char* label;
    uint32_t data;
    bool error;  //!< Measured on hardware.
  };
  static constexpr Case kCases[] = {
      {"1024-aligned, 256 entries", kPaletteBase, false},
      {"64-aligned, 256 entries", kPaletteBase + 0x40, false},
      {"128-aligned, 256 entries", kPaletteBase + 0x80, false},
      {"256-aligned, 256 entries", kPaletteBase + 0x100, false},
      {"64-aligned, 32 entries", kPaletteBase + 0x40 + (3 << 2), false},
      {"64-aligned, bits 5:4 set", kPaletteBase + 0x40 + 0x30, true},
  };

  bool ok = true;
  // A rejected word leaves TEXPALETTE0 as the case before set it.
  uint32_t expected = 0;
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
    if (c.error) {
      ok &= CheckPgraphError(c.label, r, kNsourceDataError,
                             NV097_SET_TEXTURE_PALETTE);
    } else {
      ok &= CheckNoPgraphError(c.label, r);
      expected = data & kPaletteKeptBits;
    }
    if (readback != expected) {
      TEST_FAIL("%s: expected TEXPALETTE0 %08X, read %08X.", c.label, expected,
                readback);
      ok = false;
    }
  }
  Pushbuffer::Begin();
  Pushbuffer::Push(NV097_SET_TEXTURE_PALETTE, 0);
  Pushbuffer::End();
  return ok;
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

  bool ok = true;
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
    // Hardware rejects every pitch that is not a multiple of 64, swizzled or
    // not.
    if ((c.color_pitch | c.zeta_pitch) & 0x3F) {
      ok &= CheckPgraphError(c.label, r, kNsourceDataError,
                             NV097_SET_SURFACE_PITCH);
    } else {
      ok &= CheckNoPgraphError(c.label, r);
    }
    RestorePbkitTarget();
  }
  return ok;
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

  bool ok = true;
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
    // Hardware takes pitch 80 for every format, at least without a draw.
    ok &= CheckNoPgraphError(c.label, r);
  }
  Pushbuffer::Begin();
  Pushbuffer::Push(NV097_SET_TEXTURE_FORMAT,
                   TextureFormat(kTexFormatLinearA8R8G8B8));
  Pushbuffer::Push(NV097_SET_TEXTURE_CONTROL1, 0x40 << 16);
  Pushbuffer::End();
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
    auto& state = PgraphErrorDrawState();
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
      pixels[i] = ReadBackPixel(static_cast<uint32_t>(kBoxes[i].left) + 8, 24);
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
    // Hardware rejects start 0x10000 with a DATA_ERROR and draws nothing.
    if (c.start <= 0xFFFF) {
      ok &= CheckNoPgraphError(c.label, r);
    } else if (CheckPgraphError(c.label, r, kNsourceDataError,
                                NV097_DRAW_ARRAYS)) {
      const uint32_t word = (2u << 24) | c.start;
      if (r.trapped_data != word) {
        TEST_FAIL("%s: expected trapped data %08X, measured %08X.", c.label,
                  word, r.trapped_data);
        ok = false;
      }
    } else {
      ok = false;
    }
    if (pixels[0] != (c.start == 0 ? kWhite : 0) || pixels[1] != 0 ||
        pixels[2] != (c.start == 0xFFFD ? kWhite : 0)) {
      TEST_FAIL("%s: expected %s.", c.label,
                c.start <= 0xFFFF ? "only its own box to be drawn"
                                  : "no box to be drawn");
      ok = false;
    }
  }
  RestorePbkitTarget();
  MmFreeContiguousMemory(vertices);
  return ok;
}
