#include "pgraph_error_common.h"

#include <pbkit/pbkit.h>
#include <windows.h>

#include "pfifo_tests/pfifo_test_common.h"
#include "pushbuffer.h"
#include "test_log.h"

namespace {

constexpr DWORD kRunTimeoutMs = 200;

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

  const DWORD start = GetTickCount();
  while (GetTickCount() - start < kRunTimeoutMs) {
    if (VIDEOREG(NV_PGRAPH_INTR) & NV_PGRAPH_INTR_ERROR_PENDING) {
      r->raised = true;
      break;
    }
    if (VIDEOREG(NV_PFIFO_CACHE1_DMA_GET) ==
            VIDEOREG(NV_PFIFO_CACHE1_DMA_PUT) &&
        (VIDEOREG(NV_PFIFO_CACHE1_STATUS) &
         NV_PFIFO_CACHE1_STATUS_LOW_MARK_EMPTY) &&
        !VIDEOREG(NV_PGRAPH_STATUS)) {
      r->idle = true;
      break;
    }
  }
  r->intr = VIDEOREG(NV_PGRAPH_INTR);
  r->nsource = VIDEOREG(NV_PGRAPH_NSOURCE);
  r->trapped_addr = VIDEOREG(NV_PGRAPH_TRAPPED_ADDR);
  r->trapped_data = VIDEOREG(NV_PGRAPH_TRAPPED_DATA_LOW);

  if (r->raised) {
    VIDEOREG(NV_PGRAPH_INTR) = NV_PGRAPH_INTR_ERROR_RESET;
  }
  VIDEOREG(NV_PGRAPH_FIFO) = NV_PGRAPH_FIFO_ACCESS_ENABLE;
  VIDEOREG(NV_PGRAPH_INTR_EN) = intr_en;

  r->recovered = WaitForPfifoDrained(1000);
  PBKitPlusPlus::Pushbuffer::Flush();
  return r->recovered;
}

void LogPgraphRun(const char* label, const PgraphRun& r) {
  TEST_INFO_EX(
      TestFields("case", label, "raised", static_cast<uint32_t>(r.raised),
                 "idle", static_cast<uint32_t>(r.idle), "intr", Hex32(r.intr),
                 "nsource", Hex32(r.nsource), "trapped_method",
                 Hex32(TrappedMethod(r)), "trapped_addr", Hex32(r.trapped_addr),
                 "trapped_data", Hex32(r.trapped_data)),
      "%s: error %d (NSOURCE %08X, method %04X, data %08X), idle %d", label,
      r.raised, r.raised ? r.nsource : 0, r.raised ? TrappedMethod(r) : 0,
      r.raised ? r.trapped_data : 0, r.idle);
}

bool CheckPgraphRecovered(const char* label, const PgraphRun& r) {
  if (!r.started) {
    TEST_FAIL("%s: PFIFO did not idle before the batch; nothing was sent.",
              label);
    return false;
  }
  if (!r.recovered) {
    TEST_FAIL("%s: PFIFO did not drain after the batch.", label);
  }
  return r.recovered;
}
