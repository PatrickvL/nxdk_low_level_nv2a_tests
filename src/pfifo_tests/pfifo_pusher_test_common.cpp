#include "pfifo_pusher_test_common.h"

#include "pushbuffer.h"
#include "test_log.h"

namespace {

// Registers envytools lists for the NV10+ DMA pusher that pbkit does not name.
constexpr uint32_t kRegDmaDcount = 0x000032A0;
constexpr uint32_t kRegDmaGetJmpShadow = 0x000032A4;
constexpr uint32_t kRegDmaRsvdShadow = 0x000032A8;
constexpr uint32_t kRegDmaDataShadow = 0x000032AC;

constexpr uint32_t kIntrDmaPusher = NV_PFIFO_INTR_0_DMA_PUSHER_PENDING;

constexpr DWORD kRunTimeoutMs = 200;
//! How long DMA_GET is watched after an error to see whether it still moves.
constexpr DWORD kHaltWatchMs = 5;
//! How long recovery waits for the pusher to stop fetching after DMA_PUSH is
//! disabled.
constexpr DWORD kPusherStopTimeoutMs = 10;

//! Waits until DMA_PUSH reports the pusher idle. Returns false on timeout.
bool WaitForPusherStopped() {
  const DWORD start = GetTickCount();
  while (VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) &
         NV_PFIFO_CACHE1_DMA_PUSH_STATE_BUSY) {
    if (GetTickCount() - start >= kPusherStopTimeoutMs) {
      return false;
    }
  }
  return true;
}

void Snapshot(PusherRun* r) {
  r->s = ReadPfifoState();
  r->subroutine = VIDEOREG(NV_PFIFO_CACHE1_DMA_SUBROUTINE);
  r->dcount = VIDEOREG(kRegDmaDcount);
  r->jmp_shadow = VIDEOREG(kRegDmaGetJmpShadow);
  r->rsvd_shadow = VIDEOREG(kRegDmaRsvdShadow);
  r->data_shadow = VIDEOREG(kRegDmaDataShadow);
  r->intr0 = VIDEOREG(NV_PFIFO_INTR_0);
}

}  // namespace

uint32_t* BeginPusherBatch(PusherRun* r, uint32_t* intr_en) {
  if (!PreparePfifoIdle()) {
    return nullptr;
  }
  *intr_en = VIDEOREG(NV_PFIFO_INTR_EN_0);
  VIDEOREG(NV_PFIFO_INTR_EN_0) = *intr_en & ~kIntrDmaPusher;

  uint32_t* p = pb_begin();
  r->base = PushbufferOffset(p);
  return p;
}

void WaitForPusherBatch(PusherRun* r) {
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
  // clearing DMA_STATE cannot make it fault on that command again. A fetch
  // still in flight (a timed-out batch) could move GET after it is reset, so
  // the pusher must report idle first.
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = NV_PFIFO_CACHE1_DMA_PUSH_ACCESS_DISABLE;
  r->busy_at_recovery = !WaitForPusherStopped();
  VIDEOREG(NV_PFIFO_CACHE1_DMA_GET) = VIDEOREG(NV_PFIFO_CACHE1_DMA_PUT);
  VIDEOREG(NV_PFIFO_CACHE1_DMA_SUBROUTINE) = 0;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_STATE) =
      NV_PFIFO_CACHE1_DMA_STATE_METHOD_COUNT_0;
  VIDEOREG(NV_PFIFO_INTR_0) = kIntrDmaPusher;
  VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) = NV_PFIFO_CACHE1_DMA_PUSH_ACCESS_ENABLE;
}

bool EndPusherBatch(PusherRun* r, uint32_t intr_en) {
  VIDEOREG(NV_PFIFO_INTR_EN_0) = intr_en;
  r->recovered = WaitForPfifoDrained(1000);
  PBKitPlusPlus::Pushbuffer::Flush();
  return r->recovered;
}

void LogPusherRun(const char* label, const PusherRun& r) {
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
          Hex32(r.intr0), "cache1_status", Hex32(r.s.cache1_status),
          "busy_at_recovery", static_cast<uint32_t>(r.busy_at_recovery)),
      "%s: raised %d, error %u, DMA_GET word %d, DMA_STATE %08X, "
      "SUBROUTINE %08X, RSVD_SHADOW %08X",
      label, r.raised, ErrorCode(r), GetWord(r), r.s.dma_state, r.subroutine,
      r.rsvd_shadow);
}

bool CheckRecovered(const char* label, const PusherRun& r) {
  if (!r.started) {
    TEST_FAIL("%s: PFIFO did not idle before the batch; nothing was kicked.",
              label);
    return false;
  }
  if (r.busy_at_recovery) {
    TEST_INFO(
        "%s: the pusher was still busy %u ms after DMA_PUSH was "
        "disabled; GET was reset anyway.",
        label, static_cast<uint32_t>(kPusherStopTimeoutMs));
  }
  if (!r.recovered) {
    TEST_FAIL("%s: PFIFO did not drain after clearing the error.", label);
  }
  return r.recovered;
}
