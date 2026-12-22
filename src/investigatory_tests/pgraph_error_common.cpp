#include "pgraph_error_common.h"

#include <pbkit/pbkit.h>
#include <windows.h>

#include <iterator>

#include "pfifo_tests/pfifo_test_common.h"
#include "pushbuffer.h"
#include "test_log.h"

namespace {

constexpr DWORD kRunTimeoutMs = 200;
constexpr DWORD kDrainTimeoutMs = 1000;
//! Gives up on a batch that keeps raising errors.
constexpr uint32_t kMaxErrors = 256;

bool IsIdle() {
  return VIDEOREG(NV_PFIFO_CACHE1_DMA_GET) ==
             VIDEOREG(NV_PFIFO_CACHE1_DMA_PUT) &&
         (VIDEOREG(NV_PFIFO_CACHE1_STATUS) &
          NV_PFIFO_CACHE1_STATUS_LOW_MARK_EMPTY) &&
         !(VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) &
           NV_PFIFO_CACHE1_DMA_PUSH_STATE_BUSY) &&
         !VIDEOREG(NV_PGRAPH_STATUS);
}

bool IsErrorPending() {
  return (VIDEOREG(NV_PGRAPH_INTR) & NV_PGRAPH_INTR_ERROR_PENDING) != 0;
}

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
  VIDEOREG(NV_PGRAPH_INTR) = NV_PGRAPH_INTR_ERROR_RESET;
  VIDEOREG(NV_PGRAPH_FIFO) = NV_PGRAPH_FIFO_ACCESS_ENABLE;
}

}  // namespace

bool RunPgraphBatch(void (*push)(const void* ctx), const void* ctx,
                    PgraphRun* r) {
  *r = PgraphRun{};
  if (!PreparePfifoIdle()) {
    return false;
  }
  r->started = true;

  const uint32_t intr_en = VIDEOREG(NV_PGRAPH_INTR_EN);
  VIDEOREG(NV_PGRAPH_INTR_EN) = intr_en & ~kPgraphIntrEnError;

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
