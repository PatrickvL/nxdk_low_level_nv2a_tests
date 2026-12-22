#include "test_occlude_zstencil.h"

#include <pbkit/pbkit.h>
#include <windows.h>

#include <iterator>
#include <memory>

#include "nv2astate.h"
#include "pushbuffer.h"
#include "shaders/passthrough_vertex_shader.h"
#include "test_log.h"
#include "test_util.h"

using PBKitPlusPlus::NV2AState;
using PBKitPlusPlus::PassthroughVertexShader;
using PBKitPlusPlus::Pushbuffer;

namespace {

// 3D class method 0x1D84 (not in this nxdk's nv_regs.h).
constexpr uint32_t kSetOccludeZStencilEn = 0x00001D84;
constexpr uint32_t kOccludeZEn = 1 << 0;
constexpr uint32_t kOccludeStencilEn = 1 << 1;
// The value pb_init sends.
constexpr uint32_t kOccludePbkitDefault = kOccludeZEn | kOccludeStencilEn;

// PGRAPH register that xemu names NV_PGRAPH_ZCOMPRESSOCCLUDE.
constexpr uint32_t kPgraphZCompressOcclude = 0x00401A84;
// pbkit's NV_PGRAPH_UNKNOWN_400B80 (ROP settings incl. "always read Z").
constexpr uint32_t kPgraphRopSettings = 0x00400B80;

// PGRAPH RDI copies of the tile registers (pbkit, nouveau nv20_gr_tile).
constexpr uint32_t kRdiSelectTiles = 0x00EA0000;
constexpr uint32_t kRdiTileBase = 0x10;
constexpr uint32_t kRdiTileLimit = 0x30;
constexpr uint32_t kRdiTilePitch = 0x50;
constexpr uint32_t kRdiTileZcomp = 0x90;

// NV_PFB_TILE bit 0 enables the region (envytools). Bit 1 (envytools
// BANKOFF) is set by nouveau on compressed regions and by pbkit and XODK on
// every depth region.
constexpr uint32_t kTileEnable = 1 << 0;
constexpr uint32_t kTileDepth = 1 << 1;
// NV_PFB_ZCOMP: valid bit and Z24S8 format bit (envytools COMP_REGION,
// nouveau nv20_fb_tile_comp); the first tag is stored >> 2 as by pbkit.
constexpr uint32_t kZcompEnable = 0x80000000;
constexpr uint32_t kZcompZ24S8 = 0x04000000;
// The first compression tag given to the test's region: past the 19200 tags
// pbkit's own depth buffer (tile 1, from tag 0) uses, below the 76800 there
// are.
constexpr uint32_t kFirstTag = 0x8000;
constexpr int kTileWriteTries = 100;
constexpr int kFirstSpareTile = 3;
constexpr int kTileCount = 8;

// pbkit's DMA objects: channel A covers all of RAM, 10 is its zeta object.
constexpr uint32_t kDmaChannelA = 3;
constexpr uint32_t kDmaZetaChannel = 10;

// Legal tile pitches (pbkit's pb_TilePitches) that fit 640 pixels.
constexpr uint32_t kZ16Pitch = 0x600;
constexpr uint32_t kZ24S8Pitch = 0xA00;
constexpr uint32_t kDepthBytes = kZ24S8Pitch * kFramebufferHeight;
constexpr uint32_t kTileAlignment = 0x4000;
static_assert(kDepthBytes % kTileAlignment == 0, "tile size alignment");
static_assert(kZ16Pitch * kFramebufferHeight % kTileAlignment == 0,
              "tile size alignment");

// The CPU view of RAM that the memory controller detiles.
constexpr uint32_t kFramebufferWindow = 0xF0000000;
constexpr uint32_t kPhysicalMask = 0x03FFFFFF;

constexpr float kQuadLeft = 64.0f;
constexpr float kQuadTop = 64.0f;
constexpr float kQuadRight = 576.0f;
constexpr float kQuadBottom = 416.0f;
constexpr uint32_t kSampleX[] = {96, 224, 352, 480};
constexpr uint32_t kSampleY[] = {96, 192, 288, 384};
constexpr uint32_t kCentreX = 320;
constexpr uint32_t kCentreY = 240;

constexpr uint32_t kColorA = 0x0000FF00;  // green
constexpr uint32_t kColorB = 0x00FF00FF;  // magenta
constexpr uint32_t kClearColor = 0xFF000000;

constexpr uint32_t kRejectedQuads = 64;
constexpr int kTimingRepeats = 3;

struct DepthFormat {
  const char* name;
  NV2AState::SurfaceZetaFormat format;
  uint32_t pitch;
  uint32_t max_depth;
  uint32_t mid_depth;
  bool stencil;
};

constexpr DepthFormat kFormats[] = {
    {"Z16", NV2AState::SZF_Z16, kZ16Pitch, 0xFFFF, 0x8000, false},
    {"Z24S8", NV2AState::SZF_Z24S8, kZ24S8Pitch, 0xFFFFFF, 0x800000, true},
};

enum class TileMode { kNone, kTile, kTileZcomp };

struct TileModeInfo {
  TileMode mode;
  const char* name;
};

constexpr TileModeInfo kTileModes[] = {
    {TileMode::kNone, "no tile"},
    {TileMode::kTile, "tile"},
    {TileMode::kTileZcomp, "tile+zcomp"},
};

enum class StencilMode { kOff, kEqual0, kEqual1 };

//! Quad A is drawn at d with LEQUAL onto depth cleared to the maximum; quad B
//! at d + b_offset with depth_func. b_wins: what the depth (and stencil)
//! function selects.
struct Scenario {
  const char* name;
  uint32_t depth_func;
  int32_t b_offset;
  StencilMode stencil;
  bool b_wins;
};

constexpr Scenario kScenarios[] = {
    {"LEQUAL, B at d", NV097_SET_DEPTH_FUNC_V_LEQUAL, 0, StencilMode::kOff,
     true},
    {"LEQUAL, B 1 unit farther", NV097_SET_DEPTH_FUNC_V_LEQUAL, 1,
     StencilMode::kOff, false},
    {"LEQUAL, B 1 unit nearer", NV097_SET_DEPTH_FUNC_V_LEQUAL, -1,
     StencilMode::kOff, true},
    {"LESS, B at d", NV097_SET_DEPTH_FUNC_V_LESS, 0, StencilMode::kOff, false},
    {"LESS, B 1 unit nearer", NV097_SET_DEPTH_FUNC_V_LESS, -1,
     StencilMode::kOff, true},
    {"EQUAL, B at d", NV097_SET_DEPTH_FUNC_V_EQUAL, 0, StencilMode::kOff, true},
    {"GEQUAL, B at d", NV097_SET_DEPTH_FUNC_V_GEQUAL, 0, StencilMode::kOff,
     true},
    {"GREATER, B at d", NV097_SET_DEPTH_FUNC_V_GREATER, 0, StencilMode::kOff,
     false},
    {"GREATER, B 1 unit farther", NV097_SET_DEPTH_FUNC_V_GREATER, 1,
     StencilMode::kOff, true},
    {"stencil EQUAL 0 after A wrote 1, B 1 unit nearer",
     NV097_SET_DEPTH_FUNC_V_LEQUAL, -1, StencilMode::kEqual0, false},
    {"stencil EQUAL 1 after A wrote 1, B 1 unit nearer",
     NV097_SET_DEPTH_FUNC_V_LEQUAL, -1, StencilMode::kEqual1, true},
};

//! One tile region's PFB and PGRAPH registers.
struct TileRegs {
  uint32_t base, limit, pitch, zcomp;

  static TileRegs ReadPfb(int index) {
    const uint32_t tile = NV_PFB_TILE + index * 16;
    return {VIDEOREG(tile), VIDEOREG(tile + 4), VIDEOREG(tile + 8),
            VIDEOREG(NV_PFB_ZCOMP + index * 4)};
  }

  static TileRegs ReadPgraph(int index) {
    const uint32_t tile = NV_PGRAPH_TILE_XBOX + index * 16;
    return {VIDEOREG(tile), VIDEOREG(tile + 4), VIDEOREG(tile + 8),
            VIDEOREG(NV_PGRAPH_ZCOMP_XBOX + index * 4)};
  }
};

void WriteTileRdi(uint32_t offset, int index, uint32_t value) {
  VIDEOREG(NV_PGRAPH_RDI_INDEX) = kRdiSelectTiles | (offset + index * 4);
  VIDEOREG(NV_PGRAPH_RDI_DATA) = value;
}

//! Writes a tile region's PFB, PGRAPH and RDI copies with the DMA pusher held
//! (pbkit's pb_assign_tile order: limit and pitch before the base), repeating
//! until the PFB and PGRAPH copies agree. Returns false if they never do.
bool WriteTile(int index, const TileRegs& regs) {
  NV2AState::PBKitBusyWait();
  const uint32_t dma_push = pb_wait_until_tiles_not_busy();
  volatile uint32_t* pfb = &VIDEOREG(NV_PFB_TILE + index * 16);
  volatile uint32_t* pgraph = &VIDEOREG(NV_PGRAPH_TILE_XBOX + index * 16);
  volatile uint32_t& pfb_zcomp = VIDEOREG(NV_PFB_ZCOMP + index * 4);
  volatile uint32_t& pgraph_zcomp = VIDEOREG(NV_PGRAPH_ZCOMP_XBOX + index * 4);

  bool agreed = false;
  for (int attempt = 0; attempt < kTileWriteTries && !agreed; ++attempt) {
    pb_wait_until_gr_not_busy();
    pfb[1] = regs.limit;
    pfb[2] = regs.pitch;
    pgraph[1] = regs.limit;
    pgraph[2] = regs.pitch;
    pgraph[0] = regs.base;
    pfb[0] = regs.base;
    WriteTileRdi(kRdiTileLimit, index, regs.limit);
    WriteTileRdi(kRdiTilePitch, index, regs.pitch);
    WriteTileRdi(kRdiTileBase, index, regs.base);
    agreed =
        pfb[0] == pgraph[0] && pfb[2] == pgraph[2] &&
        (pfb[1] & ~(kTileAlignment - 1)) == (pgraph[1] & ~(kTileAlignment - 1));
  }
  bool zcomp_agreed = false;
  for (int attempt = 0; attempt < kTileWriteTries && !zcomp_agreed; ++attempt) {
    pb_wait_until_gr_not_busy();
    pfb_zcomp = regs.zcomp;
    pgraph_zcomp = regs.zcomp;
    WriteTileRdi(kRdiTileZcomp, index, regs.zcomp);
    zcomp_agreed = pfb_zcomp == pgraph_zcomp;
  }
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = dma_push;
  return agreed && zcomp_agreed;
}

//! The highest spare tile (3-7, pbkit uses 0-2) that is disabled in PFB and
//! PGRAPH, or -1.
int FindFreeTile() {
  for (int index = kTileCount - 1; index >= kFirstSpareTile; --index) {
    if (!(TileRegs::ReadPfb(index).base & kTileEnable) &&
        !(TileRegs::ReadPgraph(index).base & kTileEnable)) {
      return index;
    }
  }
  return -1;
}

uint64_t ReadPtimer() {
  uint32_t high;
  uint32_t low;
  do {
    high = VIDEOREG(NV_PTIMER_TIME_1);
    low = VIDEOREG(NV_PTIMER_TIME_0);
  } while (high != VIDEOREG(NV_PTIMER_TIME_1));
  return (static_cast<uint64_t>(high) << 32) | low;
}

void SetOcclude(uint32_t value) {
  Pushbuffer::Begin();
  Pushbuffer::Push(kSetOccludeZStencilEn, value);
  Pushbuffer::End();
}

//! Clears the PGRAPH interrupt bits that were not pending in `before` and
//! returns them.
uint32_t ClearNewPgraphIntr(uint32_t before) {
  const uint32_t fresh = VIDEOREG(NV_PGRAPH_INTR) & ~before;
  if (fresh) {
    VIDEOREG(NV_PGRAPH_INTR) = fresh;
  }
  return fresh;
}

NV2AState& State() {
  static std::unique_ptr<NV2AState> state;
  if (state) {
    return *state;
  }
  state = std::make_unique<NV2AState>(kFramebufferWidth, kFramebufferHeight, 16,
                                      16, 1);
  auto& s = *state;
  Pushbuffer::Begin();
  Pushbuffer::Push(NV097_SET_LIGHTING_ENABLE, false);
  Pushbuffer::Push(NV097_SET_SPECULAR_ENABLE, false);
  Pushbuffer::Push(NV097_SET_FRONT_POLYGON_MODE,
                   NV097_SET_FRONT_POLYGON_MODE_V_FILL);
  Pushbuffer::Push(NV097_SET_BACK_POLYGON_MODE,
                   NV097_SET_FRONT_POLYGON_MODE_V_FILL);
  Pushbuffer::Push(NV097_SET_SHADE_MODEL, NV097_SET_SHADE_MODEL_FLAT);
  Pushbuffer::Push(NV097_SET_FOG_ENABLE, false);
  Pushbuffer::Push(NV097_SET_CULL_FACE_ENABLE, false);
  Pushbuffer::Push(NV097_SET_COLOR_MASK,
                   NV097_SET_COLOR_MASK_BLUE_WRITE_ENABLE |
                       NV097_SET_COLOR_MASK_GREEN_WRITE_ENABLE |
                       NV097_SET_COLOR_MASK_RED_WRITE_ENABLE |
                       NV097_SET_COLOR_MASK_ALPHA_WRITE_ENABLE);
  Pushbuffer::Push(NV097_SET_NORMALIZATION_ENABLE, false);
  Pushbuffer::End();

  NV2AState::SetWindowClipExclusive(false);
  NV2AState::SetWindowClip(kFramebufferWidth, kFramebufferHeight);
  s.SetBlend(false);
  s.DisableTextureStages();
  s.SetupTextureStages();
  s.ClearInputColorCombiners();
  s.ClearInputAlphaCombiners();
  s.ClearOutputColorCombiners();
  s.ClearOutputAlphaCombiners();
  s.SetCombinerControl(1);
  s.SetFinalCombiner0Just(NV2AState::SRC_DIFFUSE);
  s.SetFinalCombiner1Just(NV2AState::SRC_ZERO, true, true);
  s.SetDepthBufferFloatMode(false);
  s.SetVertexShaderProgram(std::make_shared<PassthroughVertexShader>());
  return s;
}

//! The test's depth buffer in a spare tile region; restores the region, the
//! zeta binding and pbkit's depth / stencil state on destruction.
class ZcullTarget {
 public:
  ZcullTarget() : state_(State()) {
    tile_ = FindFreeTile();
    if (tile_ < 0) {
      return;
    }
    saved_pfb_ = TileRegs::ReadPfb(tile_);
    memory_ =
        MmAllocateContiguousMemoryEx(kDepthBytes, 0, 0x03FFB000, kTileAlignment,
                                     PAGE_READWRITE | PAGE_WRITECOMBINE);
    physical_ = reinterpret_cast<uint32_t>(memory_) & kPhysicalMask;
  }

  ~ZcullTarget() {
    if (!memory_) {
      return;
    }
    Pushbuffer::Begin();
    Pushbuffer::Push(NV097_SET_CONTEXT_DMA_ZETA, kDmaZetaChannel);
    Pushbuffer::Push(NV097_SET_SURFACE_ZETA_OFFSET, 0);
    Pushbuffer::Push(
        NV097_SET_SURFACE_PITCH,
        SET_MASK(NV097_SET_SURFACE_PITCH_COLOR, pb_back_buffer_pitch()) |
            SET_MASK(NV097_SET_SURFACE_PITCH_ZETA, pb_back_buffer_pitch()));
    Pushbuffer::Push(kSetOccludeZStencilEn, kOccludePbkitDefault);
    Pushbuffer::Push(NV097_SET_DEPTH_FUNC, NV097_SET_DEPTH_FUNC_V_LEQUAL);
    Pushbuffer::Push(NV097_SET_DEPTH_MASK, true);
    Pushbuffer::Push(NV097_SET_DEPTH_TEST_ENABLE, true);
    Pushbuffer::Push(NV097_SET_STENCIL_TEST_ENABLE, true);
    Pushbuffer::Push(NV097_SET_STENCIL_FUNC, NV097_SET_DEPTH_FUNC_V_ALWAYS);
    Pushbuffer::Push(NV097_SET_STENCIL_FUNC_REF, 0);
    Pushbuffer::Push(NV097_SET_STENCIL_FUNC_MASK, 0xFFFFFFFF);
    Pushbuffer::Push(NV097_SET_STENCIL_MASK, 0xFFFFFFFF);
    Pushbuffer::Push(NV097_SET_STENCIL_OP_FAIL, NV097_SET_STENCIL_OP_V_KEEP);
    Pushbuffer::Push(NV097_SET_STENCIL_OP_ZFAIL, NV097_SET_STENCIL_OP_V_KEEP);
    Pushbuffer::Push(NV097_SET_STENCIL_OP_ZPASS, NV097_SET_STENCIL_OP_V_KEEP);
    Pushbuffer::End();
    state_.SetSurfaceFormatImmediate(NV2AState::SCF_A8R8G8B8,
                                     NV2AState::SZF_Z24S8, kFramebufferWidth,
                                     kFramebufferHeight);
    NV2AState::PBKitBusyWait();
    if (!RestoreTile()) {
      TEST_ERROR("Tile %d did not take back its saved registers.", tile_);
    }
    MmFreeContiguousMemory(memory_);
  }

  [[nodiscard]] bool Ok() const { return memory_ != nullptr; }
  [[nodiscard]] int Tile() const { return tile_; }
  NV2AState& Host() { return state_; }

  //! Points the zeta surface at the test's buffer in `format` and puts the
  //! buffer in the tile region as `mode` says.
  bool Bind(const DepthFormat& format, TileMode mode) {
    format_ = &format;
    NV2AState::PBKitBusyWait();
    bool tiled = true;
    if (mode == TileMode::kNone) {
      tiled = RestoreTile();
    } else {
      const uint32_t bytes = format.pitch * kFramebufferHeight;
      TileRegs regs{physical_ | kTileEnable | kTileDepth, physical_ + bytes - 1,
                    format.pitch, 0};
      if (mode == TileMode::kTileZcomp) {
        regs.zcomp = kZcompEnable | (kFirstTag >> 2) |
                     (format.stencil ? kZcompZ24S8 : 0);
      }
      tiled = WriteTile(tile_, regs);
    }

    state_.SetSurfaceFormatImmediate(NV2AState::SCF_A8R8G8B8, format.format,
                                     kFramebufferWidth, kFramebufferHeight);
    Pushbuffer::Begin();
    Pushbuffer::Push(
        NV097_SET_SURFACE_PITCH,
        SET_MASK(NV097_SET_SURFACE_PITCH_COLOR, pb_back_buffer_pitch()) |
            SET_MASK(NV097_SET_SURFACE_PITCH_ZETA, format.pitch));
    Pushbuffer::Push(NV097_SET_CONTEXT_DMA_ZETA, kDmaChannelA);
    Pushbuffer::Push(NV097_SET_SURFACE_ZETA_OFFSET, physical_);
    Pushbuffer::End();
    NV2AState::PBKitBusyWait();
    return tiled;
  }

  //! Clears colour, depth (to the format's maximum) and stencil (to 0).
  void Clear() { state_.Clear(kClearColor, format_->max_depth, 0); }

  void DrawQuad(float left, float top, float right, float bottom,
                uint32_t depth, float r, float g, float b) {
    const auto z = static_cast<float>(depth);
    state_.Begin(NV2AState::PRIMITIVE_QUADS);
    state_.SetDiffuse(r, g, b, 1.0f);
    state_.SetVertex(left, top, z, 1.0f);
    state_.SetVertex(right, top, z, 1.0f);
    state_.SetVertex(right, bottom, z, 1.0f);
    state_.SetVertex(left, bottom, z, 1.0f);
    state_.End();
  }

  //! The depth and stencil at (x, y), read through the framebuffer window.
  void ReadDepth(uint32_t x, uint32_t y, uint32_t* depth,
                 uint32_t* stencil) const {
    const uint32_t address =
        kFramebufferWindow | (physical_ + y * format_->pitch);
    if (format_->stencil) {
      const uint32_t value = reinterpret_cast<volatile uint32_t*>(address)[x];
      *depth = value >> 8;
      *stencil = value & 0xFF;
    } else {
      *depth = reinterpret_cast<volatile uint16_t*>(address)[x];
      *stencil = 0;
    }
  }

 private:
  bool RestoreTile() const {
    // pbkit keeps the PGRAPH copies equal to PFB; the saved PFB values are
    // the ones written back.
    return WriteTile(tile_, saved_pfb_);
  }

  NV2AState& state_;
  int tile_ = -1;
  TileRegs saved_pfb_{};
  void* memory_ = nullptr;
  uint32_t physical_ = 0;
  const DepthFormat* format_ = &kFormats[0];
};

uint32_t ReadColor(uint32_t x, uint32_t y) {
  const auto* fb = reinterpret_cast<const uint8_t*>(pb_back_buffer());
  return reinterpret_cast<const uint32_t*>(fb + y * pb_back_buffer_pitch())[x] &
         0x00FFFFFF;
}

void SetDepthStencil(uint32_t depth_func, StencilMode stencil, bool first) {
  Pushbuffer::Begin();
  Pushbuffer::Push(NV097_SET_DEPTH_TEST_ENABLE, true);
  Pushbuffer::Push(NV097_SET_DEPTH_MASK, true);
  Pushbuffer::Push(NV097_SET_DEPTH_FUNC, depth_func);
  Pushbuffer::Push(NV097_SET_STENCIL_TEST_ENABLE, stencil != StencilMode::kOff);
  if (stencil != StencilMode::kOff) {
    const bool b_ref = stencil == StencilMode::kEqual1;
    Pushbuffer::Push(
        NV097_SET_STENCIL_FUNC,
        first ? NV097_SET_DEPTH_FUNC_V_ALWAYS : NV097_SET_DEPTH_FUNC_V_EQUAL);
    Pushbuffer::Push(NV097_SET_STENCIL_FUNC_REF, first || b_ref ? 1 : 0);
    Pushbuffer::Push(NV097_SET_STENCIL_FUNC_MASK, 0xFF);
    Pushbuffer::Push(NV097_SET_STENCIL_MASK, 0xFF);
    Pushbuffer::Push(NV097_SET_STENCIL_OP_FAIL, NV097_SET_STENCIL_OP_V_KEEP);
    Pushbuffer::Push(NV097_SET_STENCIL_OP_ZFAIL, NV097_SET_STENCIL_OP_V_KEEP);
    Pushbuffer::Push(
        NV097_SET_STENCIL_OP_ZPASS,
        first ? NV097_SET_STENCIL_OP_V_REPLACE : NV097_SET_STENCIL_OP_V_KEEP);
  }
  Pushbuffer::End();
}

struct PixelResult {
  uint32_t a_samples = 0;
  uint32_t b_samples = 0;
  uint32_t other_samples = 0;
  uint32_t centre_rgb = 0;
  uint32_t centre_depth = 0;
  uint32_t centre_stencil = 0;
  uint32_t pgraph_intr = 0;
};

PixelResult RunScenario(ZcullTarget& target, const DepthFormat& format,
                        uint32_t occlude, const Scenario& scenario) {
  NV2AState::PBKitFlushPushbufer();
  const uint32_t intr_before = VIDEOREG(NV_PGRAPH_INTR);

  SetOcclude(occlude);
  target.Clear();
  SetDepthStencil(NV097_SET_DEPTH_FUNC_V_LEQUAL, scenario.stencil, true);
  target.DrawQuad(kQuadLeft, kQuadTop, kQuadRight, kQuadBottom,
                  format.mid_depth, 0.0f, 1.0f, 0.0f);
  SetDepthStencil(scenario.depth_func, scenario.stencil, false);
  target.DrawQuad(kQuadLeft, kQuadTop, kQuadRight, kQuadBottom,
                  format.mid_depth + scenario.b_offset, 1.0f, 0.0f, 1.0f);
  NV2AState::PBKitBusyWait();

  PixelResult result;
  for (uint32_t y : kSampleY) {
    for (uint32_t x : kSampleX) {
      const uint32_t rgb = ReadColor(x, y);
      if (rgb == kColorA) {
        ++result.a_samples;
      } else if (rgb == kColorB) {
        ++result.b_samples;
      } else {
        ++result.other_samples;
      }
    }
  }
  result.centre_rgb = ReadColor(kCentreX, kCentreY);
  target.ReadDepth(kCentreX, kCentreY, &result.centre_depth,
                   &result.centre_stencil);
  result.pgraph_intr = ClearNewPgraphIntr(intr_before);
  return result;
}

}  // namespace

bool TestOccludeZStencilRegister::Test() {
  NV2AState::PBKitBusyWait();
  TEST_INFO_EX(
      TestFields("zcompressocclude", Hex32(VIDEOREG(kPgraphZCompressOcclude)),
                 "debug_5", Hex32(VIDEOREG(NV_PGRAPH_DEBUG_5)), "rop_400b80",
                 Hex32(VIDEOREG(kPgraphRopSettings))),
      "Before: 0x401A84 %08X, DEBUG_5 %08X, 0x400B80 %08X",
      VIDEOREG(kPgraphZCompressOcclude), VIDEOREG(NV_PGRAPH_DEBUG_5),
      VIDEOREG(kPgraphRopSettings));
  for (int index = 0; index < kTileCount; ++index) {
    const TileRegs pfb = TileRegs::ReadPfb(index);
    const TileRegs pgraph = TileRegs::ReadPgraph(index);
    TEST_INFO_EX(
        TestFields("tile", index, "pfb_tile", Hex32(pfb.base), "pfb_tlimit",
                   Hex32(pfb.limit), "pfb_tsize", Hex32(pfb.pitch), "pfb_zcomp",
                   Hex32(pfb.zcomp), "pgraph_tile", Hex32(pgraph.base),
                   "pgraph_zcomp", Hex32(pgraph.zcomp)),
        "Tile %d: PFB %08X %08X %08X zcomp %08X, PGRAPH %08X zcomp %08X", index,
        pfb.base, pfb.limit, pfb.pitch, pfb.zcomp, pgraph.base, pgraph.zcomp);
  }

  for (uint32_t value = 0; value <= kOccludePbkitDefault; ++value) {
    const uint32_t intr_before = VIDEOREG(NV_PGRAPH_INTR);
    SetOcclude(value);
    NV2AState::PBKitBusyWait();
    const uint32_t reg = VIDEOREG(kPgraphZCompressOcclude);
    const uint32_t fresh = ClearNewPgraphIntr(intr_before);
    TEST_INFO_EX(TestFields("value", value, "zcompressocclude", Hex32(reg),
                            "pgraph_intr", Hex32(fresh)),
                 "OCCLUDE_ZSTENCIL_EN %u: 0x401A84 %08X, new PGRAPH_INTR %08X",
                 value, reg, fresh);
  }
  SetOcclude(kOccludePbkitDefault);
  NV2AState::PBKitBusyWait();
  return true;
}

bool TestOccludeZStencilPixels::Test() {
  ZcullTarget target;
  if (!target.Ok()) {
    TEST_FAIL("No free spare tile or depth buffer memory (tile %d).",
              target.Tile());
    return false;
  }
  TEST_INFO("Using tile %d", target.Tile());

  bool ok = true;
  for (const auto& format : kFormats) {
    for (const auto& tile : kTileModes) {
      if (!target.Bind(format, tile.mode)) {
        TEST_ERROR("%s %s: tile registers did not agree.", format.name,
                   tile.name);
      }
      for (uint32_t occlude = 0; occlude <= kOccludePbkitDefault; ++occlude) {
        uint32_t deviations = 0;
        for (const auto& scenario : kScenarios) {
          if (scenario.stencil != StencilMode::kOff && !format.stencil) {
            continue;
          }
          const PixelResult r = RunScenario(target, format, occlude, scenario);
          const uint32_t expected_depth =
              format.mid_depth + (scenario.b_wins ? scenario.b_offset : 0);
          const uint32_t samples = std::size(kSampleX) * std::size(kSampleY);
          const bool matches =
              (scenario.b_wins ? r.b_samples : r.a_samples) == samples;
          deviations += matches ? 0 : 1;
          const bool baseline = tile.mode == TileMode::kNone && occlude == 0;
          auto fields = TestFields(
              "format", format.name, "tile", tile.name, "occlude", occlude,
              "case", scenario.name, "expected", scenario.b_wins ? "B" : "A",
              "matches_depth_func", matches, "a_samples", r.a_samples,
              "b_samples", r.b_samples, "other_samples", r.other_samples,
              "centre_rgb", Hex32(r.centre_rgb), "centre_depth",
              Hex32(r.centre_depth), "expected_depth", Hex32(expected_depth),
              "centre_stencil", r.centre_stencil, "pgraph_intr",
              Hex32(r.pgraph_intr));
          if (baseline && !matches) {
            ok = false;
            TEST_FAIL_EX(std::move(fields),
                         "%s %s occlude %u, %s: expected %s on all %u "
                         "samples, got A %u B %u other %u",
                         format.name, tile.name, occlude, scenario.name,
                         scenario.b_wins ? "B" : "A", samples, r.a_samples,
                         r.b_samples, r.other_samples);
          } else if (baseline) {
            TEST_PASS_EX(std::move(fields), "%s %s occlude %u, %s: %s",
                         format.name, tile.name, occlude, scenario.name,
                         scenario.b_wins ? "B" : "A");
          } else {
            TEST_INFO_EX(std::move(fields),
                         "%s %s occlude %u, %s: A %u B %u other %u, centre "
                         "%06X depth %X%s",
                         format.name, tile.name, occlude, scenario.name,
                         r.a_samples, r.b_samples, r.other_samples,
                         r.centre_rgb, r.centre_depth,
                         matches ? "" : " (not what the depth func selects)");
          }
        }
        TEST_INFO_EX(TestFields("format", format.name, "tile", tile.name,
                                "occlude", occlude, "deviations", deviations),
                     "%s %s occlude %u: %u case(s) differ from the depth "
                     "function",
                     format.name, tile.name, occlude, deviations);
      }
    }
  }
  return ok;
}

bool TestOccludeZStencilRejectTiming::Test() {
  ZcullTarget target;
  if (!target.Ok()) {
    TEST_FAIL("No free spare tile or depth buffer memory (tile %d).",
              target.Tile());
    return false;
  }

  constexpr uint32_t kOccludeValues[] = {0, kOccludePbkitDefault};
  for (const auto& format : kFormats) {
    for (const auto& tile : kTileModes) {
      if (!target.Bind(format, tile.mode)) {
        TEST_ERROR("%s %s: tile registers did not agree.", format.name,
                   tile.name);
      }
      const uint32_t near_depth = format.max_depth / 4;
      const uint32_t far_depth = format.max_depth / 4 * 3;
      for (uint32_t occlude : kOccludeValues) {
        uint64_t fastest = ~0ull;
        uint32_t intr = 0;
        for (int repeat = 0; repeat < kTimingRepeats; ++repeat) {
          NV2AState::PBKitFlushPushbufer();
          const uint32_t intr_before = VIDEOREG(NV_PGRAPH_INTR);
          SetOcclude(occlude);
          target.Clear();
          SetDepthStencil(NV097_SET_DEPTH_FUNC_V_LEQUAL, StencilMode::kOff,
                          true);
          target.DrawQuad(0.0f, 0.0f, kFramebufferWidth, kFramebufferHeight,
                          near_depth, 0.0f, 1.0f, 0.0f);
          NV2AState::PBKitBusyWait();

          const uint64_t start = ReadPtimer();
          for (uint32_t quad = 0; quad < kRejectedQuads; ++quad) {
            target.DrawQuad(0.0f, 0.0f, kFramebufferWidth, kFramebufferHeight,
                            far_depth, 1.0f, 0.0f, 1.0f);
          }
          NV2AState::PBKitBusyWait();
          const uint64_t elapsed = ReadPtimer() - start;
          if (elapsed < fastest) {
            fastest = elapsed;
          }
          intr |= ClearNewPgraphIntr(intr_before);
        }
        const uint32_t centre = ReadColor(kCentreX, kCentreY);
        TEST_INFO_EX(
            TestFields("format", format.name, "tile", tile.name, "occlude",
                       occlude, "rejected_quads", kRejectedQuads,
                       "ptimer_ticks", static_cast<uint32_t>(fastest),
                       "centre_rgb", Hex32(centre), "pgraph_intr", Hex32(intr)),
            "%s %s occlude %u: %u rejected quads in %u PTIMER ticks "
            "(centre %06X)",
            format.name, tile.name, occlude, kRejectedQuads,
            static_cast<uint32_t>(fastest), centre);
      }
    }
  }
  return true;
}
