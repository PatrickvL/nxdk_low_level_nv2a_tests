#include "test_pgraph_write_nothing.h"

#include <pbkit/pbkit.h>
#include <windows.h>

#include "investigatory_tests/pgraph_error_common.h"
#include "nv2astate.h"
#include "pushbuffer.h"
#include "test_log.h"

using namespace PBKitPlusPlus;

namespace {

constexpr uint32_t kAllChannels = NV097_SET_COLOR_MASK_BLUE_WRITE_ENABLE |
                                  NV097_SET_COLOR_MASK_GREEN_WRITE_ENABLE |
                                  NV097_SET_COLOR_MASK_RED_WRITE_ENABLE |
                                  NV097_SET_COLOR_MASK_ALPHA_WRITE_ENABLE;

//! Where and with what hardware traps the "nothing written" error: the W of
//! the last SET_VERTEX4F, 1.0f.
constexpr uint32_t kLastVertexW = NV097_SET_VERTEX4F + 12;
constexpr uint32_t kOneFloat = 0x3F800000;

enum class Expect {
  kNoError,     //!< Measured on hardware.
  kLimitError,  //!< LIMIT_COLOR | LIMIT_ZETA, measured on hardware.
};

struct Case {
  const char* label;
  uint32_t color_mask;
  bool depth_test;
  bool depth_mask;
  bool stencil_test;
  Expect expect;
};

//! The control first and the known hang last; see the header.
//! INCLUDE_HARD_REBOOT_REQUIRED_TESTS adds the known hang.
constexpr Case kCases[] = {
    {"colour written (control)", kAllChannels, false, true, false,
     Expect::kNoError},
    {"depth test on, depth writes off", 0, true, false, false,
     Expect::kNoError},
    {"stencil test on, stencil writes off", 0, false, true, true,
     Expect::kNoError},
#ifdef INCLUDE_HARD_REBOOT_REQUIRED_TESTS
    {"nothing written", 0, false, true, false, Expect::kLimitError},
#endif
};

bool CheckExpected(const Case& c, const PgraphRun& r) {
  switch (c.expect) {
    case Expect::kNoError:
      return CheckNoPgraphError(c.label, r);
    case Expect::kLimitError:
      if (!CheckPgraphError(c.label, r, kNsourceLimitColor | kNsourceLimitZeta,
                            kLastVertexW)) {
        return false;
      }
      if (r.trapped_data != kOneFloat) {
        TEST_FAIL("%s: expected trapped data %08X, measured %08X.", c.label,
                  kOneFloat, r.trapped_data);
        return false;
      }
      return true;
  }
  return true;
}

//! Logs the hang, makes one recovery attempt and parks.
[[noreturn]] void StopAfterHang(const Case& c) {
  TEST_FAIL("%s: PFIFO and PGRAPH did not go idle after the batch.", c.label);
  TEST_INFO(
      "%s: recovery attempt: resetting PGRAPH's index, vertex and cache state "
      "through NV_PGRAPH_DEBUG_0. This may hang too.",
      c.label);
  const bool recovered = TryPgraphStateReset();
  TEST_INFO_EX(
      TestFields("case", c.label, "reset_recovered", recovered, "pgraph_status",
                 Hex32(VIDEOREG(NV_PGRAPH_STATUS)), "pgraph_intr",
                 Hex32(VIDEOREG(NV_PGRAPH_INTR)), "dma_get",
                 Hex32(VIDEOREG(NV_PFIFO_CACHE1_DMA_GET)), "dma_put",
                 Hex32(VIDEOREG(NV_PFIFO_CACHE1_DMA_PUT))),
      "%s: after the reset, idle %d, PGRAPH_STATUS %08X, INTR %08X, DMA_GET "
      "%08X, DMA_PUT %08X.",
      c.label, recovered, VIDEOREG(NV_PGRAPH_STATUS), VIDEOREG(NV_PGRAPH_INTR),
      VIDEOREG(NV_PFIFO_CACHE1_DMA_GET), VIDEOREG(NV_PFIFO_CACHE1_DMA_PUT));
  TEST_INFO(
      "Stopping: no further case runs and the results screen is not drawn.");
  ParkWithStalledGpu();
}

}  // namespace

bool TestPgraphWriteNothingDraw::Test() {
  const uint32_t saved_debug7 = VIDEOREG(kPgraphDebug7);
  bool ok = true;
  for (const auto& c : kCases) {
    TEST_INFO("%s: starting.", c.label);
    auto& state = PgraphErrorDrawState();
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
    if (!r.started) {
      return CheckPgraphRecovered(c.label, r);
    }
    const bool limit_color = r.raised && (r.nsource & kNsourceLimitColor);
    const bool limit_zeta = r.raised && (r.nsource & kNsourceLimitZeta);
    TEST_INFO_EX(
        TestFields("case", c.label, "limit_color",
                   static_cast<uint32_t>(limit_color), "limit_zeta",
                   static_cast<uint32_t>(limit_zeta), "saved_debug7",
                   Hex32(saved_debug7), "debug7",
                   Hex32(saved_debug7 | kDebug7SurfaceWriteCheck)),
        "%s: XODK predicts LIMIT_COLOR | LIMIT_ZETA, none predicts no error; "
        "measured error %d, LIMIT_COLOR %d, LIMIT_ZETA %d, trapped at %04X "
        "(BEGIN_END 17FC).",
        c.label, r.raised, limit_color, limit_zeta,
        r.raised ? TrappedMethod(r) : 0);
    ok &= CheckExpected(c, r);
    if (!r.recovered) {
      StopAfterHang(c);
    }
    VIDEOREG(kPgraphDebug7) = saved_debug7;
    const uint32_t pixel = ReadBackPixel(24, 24);
    TEST_INFO_EX(TestFields("case", c.label, "pixel", Hex32(pixel)),
                 "%s: pixel %06X.", c.label, pixel);
    if (c.color_mask && pixel != kWhite) {
      TEST_FAIL("%s: the triangle was not drawn.", c.label);
      ok = false;
    }
  }
  PgraphErrorDrawState();
  RestorePbkitTarget();
  return ok;
}
