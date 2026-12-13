#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_PFIFO_TEST_COMMON_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_PFIFO_TEST_COMMON_H

#include <pbkit/pbkit.h>
#include <windows.h>

#include <cstdint>

//! NV_PFIFO_CACHE1_STATUS bit 8 (HIGH_MARK, envytools: CACHE1 full).
static constexpr uint32_t kCache1StatusHighMarkFull = 0x00000100;

//! Pushbuffer header for a non-incrementing method on the 3D subchannel.
static constexpr uint32_t NonIncrementingHeader(uint32_t method,
                                                uint32_t count) {
  return 0x40000000 | (count << 18) | (SUBCH_3D << 13) | method;
}

//! A snapshot of the CACHE1 pusher/puller registers.
struct PfifoState {
  uint32_t dma_put;
  uint32_t dma_get;
  uint32_t dma_state;
  uint32_t dma_push;
  uint32_t cache1_put;
  uint32_t cache1_get;
  uint32_t cache1_status;
  uint32_t pull0;
};

PfifoState ReadPfifoState();

//! Entries queued in CACHE1, from its PUT and GET pointers. Both are 8-bit
//! entry indices in bits 9:2 (NV_PFIFO_CACHE1_PUT_ADDRESS), so the count is
//! their difference modulo 256.
static inline uint32_t Cache1Entries(uint32_t put, uint32_t get) {
  return (((put & NV_PFIFO_CACHE1_PUT_ADDRESS) -
           (get & NV_PFIFO_CACHE1_GET_ADDRESS)) >>
          2) &
         0xFF;
}

//! Physical offset of a pushbuffer pointer, as DMA_PUT and DMA_GET hold it.
static inline uint32_t PushbufferOffset(const uint32_t* p) {
  return reinterpret_cast<uint32_t>(p) & 0x03FFFFFF;
}

//! Waits until the pusher has fetched everything (DMA_GET == DMA_PUT) and is
//! idle, and CACHE1 is empty. Returns false after timeout_ms.
bool WaitForPfifoDrained(DWORD timeout_ms);

//! Submits WAIT_FOR_IDLE, waits for PFIFO to drain and resets the pushbuffer
//! to its head (Pushbuffer::Flush) so a large raw batch fits. Returns false on
//! timeout.
bool PreparePfifoIdle();

static inline uint64_t ReadTsc() {
  uint32_t lo, hi;
  __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
  return (static_cast<uint64_t>(hi) << 32) | lo;
}

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_PFIFO_TEST_COMMON_H
