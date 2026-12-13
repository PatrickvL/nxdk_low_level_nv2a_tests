#include "pfifo_test_common.h"

#include "pushbuffer.h"

PfifoState ReadPfifoState() {
  PfifoState s{};
  s.dma_put = VIDEOREG(NV_PFIFO_CACHE1_DMA_PUT);
  s.dma_get = VIDEOREG(NV_PFIFO_CACHE1_DMA_GET);
  s.dma_state = VIDEOREG(NV_PFIFO_CACHE1_DMA_STATE);
  s.dma_push = VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH);
  s.cache1_put = VIDEOREG(NV_PFIFO_CACHE1_PUT);
  s.cache1_get = VIDEOREG(NV_PFIFO_CACHE1_GET);
  s.cache1_status = VIDEOREG(NV_PFIFO_CACHE1_STATUS);
  s.pull0 = VIDEOREG(NV_PFIFO_CACHE1_PULL0);
  return s;
}

bool WaitForPfifoDrained(DWORD timeout_ms) {
  const DWORD start = GetTickCount();
  while (GetTickCount() - start < timeout_ms) {
    if (VIDEOREG(NV_PFIFO_CACHE1_DMA_GET) ==
            VIDEOREG(NV_PFIFO_CACHE1_DMA_PUT) &&
        (VIDEOREG(NV_PFIFO_CACHE1_STATUS) &
         NV_PFIFO_CACHE1_STATUS_LOW_MARK_EMPTY) &&
        !(VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) &
          NV_PFIFO_CACHE1_DMA_PUSH_STATE_BUSY)) {
      return true;
    }
  }
  return false;
}

bool PreparePfifoIdle() {
  using PBKitPlusPlus::Pushbuffer;
  Pushbuffer::Begin();
  Pushbuffer::Push(NV097_WAIT_FOR_IDLE, 0);
  Pushbuffer::End();
  if (!WaitForPfifoDrained(1000)) {
    return false;
  }
  Pushbuffer::Flush();
  return WaitForPfifoDrained(1000);
}
