#include "pgraph_error_common.h"

#include <pbkit/pbkit.h>
#include <windows.h>

#include <iterator>
#include <memory>

#include "nv2astate.h"
#include "pfifo_tests/pfifo_test_common.h"
#include "pushbuffer.h"
#include "shaders/passthrough_vertex_shader.h"
#include "test_log.h"
#include "test_util.h"

using namespace PBKitPlusPlus;

namespace {

constexpr DWORD kRunTimeoutMs = 200;
constexpr DWORD kDrainTimeoutMs = 1000;
//! Gives up on a batch that keeps raising errors.
constexpr uint32_t kMaxErrors = 256;
constexpr uint32_t kLinearPitch = kFramebufferWidth * 4;

NV2AState* g_state;
std::shared_ptr<PassthroughVertexShader> g_passthrough;

bool IsIdle() {
  return VIDEOREG(NV_PFIFO_CACHE1_DMA_GET) ==
             VIDEOREG(NV_PFIFO_CACHE1_DMA_PUT) &&
         (VIDEOREG(NV_PFIFO_CACHE1_STATUS) &
          NV_PFIFO_CACHE1_STATUS_LOW_MARK_EMPTY) &&
         !(VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) &
           NV_PFIFO_CACHE1_DMA_PUSH_STATE_BUSY) &&
         !VIDEOREG(NV_PGRAPH_STATUS);
}

//! The interrupts the current batch takes as errors.
uint32_t g_intr_bits = kPgraphIntrEnError;

bool IsErrorPending() { return (VIDEOREG(NV_PGRAPH_INTR) & g_intr_bits) != 0; }

enum class WaitResult { kError, kIdle, kTimeout };

//! Waits for an error or for idle. The error is checked again once idle, as
//! the last method may raise it after the first check.
WaitResult WaitForErrorOrIdle(DWORD timeout_ms) {
  const DWORD start = GetTickCount();
  do {
    if (IsErrorPending()) {
      return WaitResult::kError;
    }
    if (IsIdle()) {
      return IsErrorPending() ? WaitResult::kError : WaitResult::kIdle;
    }
  } while (GetTickCount() - start < timeout_ms);
  return WaitResult::kTimeout;
}

void ClearError() {
  VIDEOREG(NV_PGRAPH_INTR) = g_intr_bits;
  VIDEOREG(NV_PGRAPH_FIFO) = NV_PGRAPH_FIFO_ACCESS_ENABLE;
}

}  // namespace

bool RunPgraphBatch(void (*push)(const void* ctx), const void* ctx,
                    PgraphRun* r, uint32_t intr_bits) {
  *r = PgraphRun{};
  g_intr_bits = intr_bits;
  if (!PreparePfifoIdle()) {
    return false;
  }
  r->started = true;

  const uint32_t intr_en = VIDEOREG(NV_PGRAPH_INTR_EN);
  VIDEOREG(NV_PGRAPH_INTR_EN) = intr_en & ~intr_bits;

  push(ctx);

  WaitResult result = WaitForErrorOrIdle(kRunTimeoutMs);
  r->raised = result == WaitResult::kError;
  r->idle = result == WaitResult::kIdle;
  r->intr = VIDEOREG(NV_PGRAPH_INTR);
  r->nsource = VIDEOREG(NV_PGRAPH_NSOURCE);
  r->trapped_addr = VIDEOREG(NV_PGRAPH_TRAPPED_ADDR);
  r->trapped_data = VIDEOREG(NV_PGRAPH_TRAPPED_DATA_LOW);

  if (result == WaitResult::kTimeout) {
    VIDEOREG(NV_PGRAPH_FIFO) = NV_PGRAPH_FIFO_ACCESS_ENABLE;
    result = WaitForErrorOrIdle(kDrainTimeoutMs);
  }
  while (result == WaitResult::kError && r->error_count < kMaxErrors) {
    if (r->error_count < std::size(r->errors)) {
      auto& e = r->errors[r->error_count];
      e.nsource = VIDEOREG(NV_PGRAPH_NSOURCE);
      e.trapped_addr = VIDEOREG(NV_PGRAPH_TRAPPED_ADDR);
      e.trapped_data = VIDEOREG(NV_PGRAPH_TRAPPED_DATA_LOW);
    }
    ++r->error_count;
    ClearError();
    result = WaitForErrorOrIdle(kDrainTimeoutMs);
  }

  r->recovered = result == WaitResult::kIdle;
  if (r->recovered) {
    VIDEOREG(NV_PGRAPH_INTR_EN) = intr_en;
    PBKitPlusPlus::Pushbuffer::Flush();
  }
  return r->recovered;
}

void LogPgraphRun(const char* label, const PgraphRun& r) {
  TEST_INFO_EX(
      TestFields("case", label, "raised", static_cast<uint32_t>(r.raised),
                 "idle", static_cast<uint32_t>(r.idle), "intr", Hex32(r.intr),
                 "nsource", Hex32(r.nsource), "trapped_method",
                 Hex32(TrappedMethod(r)), "trapped_addr", Hex32(r.trapped_addr),
                 "trapped_data", Hex32(r.trapped_data), "error_count",
                 r.error_count, "recovered",
                 static_cast<uint32_t>(r.recovered)),
      "%s: error %d (NSOURCE %08X, method %04X, data %08X), idle %d, %u "
      "errors in total",
      label, r.raised, r.raised ? r.nsource : 0,
      r.raised ? TrappedMethod(r) : 0, r.raised ? r.trapped_data : 0, r.idle,
      r.error_count);
  for (uint32_t i = 1; i < r.error_count && i < std::size(r.errors); ++i) {
    const auto& e = r.errors[i];
    TEST_INFO_EX(
        TestFields("case", label, "error_index", i, "nsource", Hex32(e.nsource),
                   "trapped_method", Hex32(e.trapped_addr & 0x1FFC),
                   "trapped_addr", Hex32(e.trapped_addr), "trapped_data",
                   Hex32(e.trapped_data)),
        "%s: error %u: NSOURCE %08X, method %04X, data %08X", label, i + 1,
        e.nsource, e.trapped_addr & 0x1FFC, e.trapped_data);
  }
}

bool CheckPgraphRecovered(const char* label, const PgraphRun& r) {
  if (!r.started) {
    TEST_FAIL("%s: PFIFO did not idle before the batch; nothing was sent.",
              label);
    return false;
  }
  if (!r.recovered) {
    TEST_FAIL("%s: PFIFO and PGRAPH did not go idle after the batch.", label);
  }
  return r.recovered;
}

bool CheckPgraphError(const char* label, const PgraphRun& r, uint32_t nsource,
                      uint32_t method) {
  if (!r.raised) {
    TEST_FAIL("%s: expected NSOURCE %08X at %04X; measured no error.", label,
              nsource, method);
    return false;
  }
  if (r.nsource != nsource || TrappedMethod(r) != method) {
    TEST_FAIL(
        "%s: expected NSOURCE %08X at %04X; measured NSOURCE %08X at "
        "%04X.",
        label, nsource, method, r.nsource, TrappedMethod(r));
    return false;
  }
  return true;
}

bool CheckNoPgraphError(const char* label, const PgraphRun& r) {
  if (r.raised) {
    TEST_FAIL("%s: expected no error; measured NSOURCE %08X at %04X.", label,
              r.nsource, TrappedMethod(r));
    return false;
  }
  return true;
}

bool TryPgraphStateReset() {
  VIDEOREG(NV_PGRAPH_DEBUG_0) = NV_PGRAPH_DEBUG_0_IDX_STATE_RESET |
                                NV_PGRAPH_DEBUG_0_VTX_STATE_RESET |
                                NV_PGRAPH_DEBUG_0_CAS_STATE_RESET;
  (void)VIDEOREG(NV_PGRAPH_DEBUG_0);
  VIDEOREG(NV_PGRAPH_DEBUG_0) = NV_PGRAPH_DEBUG_0_NO_RESET;
  (void)VIDEOREG(NV_PGRAPH_DEBUG_0);
  ClearError();
  return WaitForErrorOrIdle(kDrainTimeoutMs) == WaitResult::kIdle;
}

void ParkWithStalledGpu() {
  while (true) {
    Sleep(1000);
  }
}

NV2AState& PgraphErrorDrawState() {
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

uint32_t ReadBackPixel(uint32_t x, uint32_t y) {
  NV2AState::PBKitBusyWait();
  const auto* fb = reinterpret_cast<const uint8_t*>(pb_back_buffer());
  return reinterpret_cast<const uint32_t*>(fb + y * pb_back_buffer_pitch())[x] &
         0x00FFFFFF;
}

void RestorePbkitTarget() {
  if (g_state) {
    g_state->SetVertexShaderProgram(nullptr);
  }
  pb_target_back_buffer();
  PBKitPlusPlus::Pushbuffer::Flush();
}
