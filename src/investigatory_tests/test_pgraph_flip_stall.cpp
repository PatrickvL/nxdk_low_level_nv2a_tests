#include "test_pgraph_flip_stall.h"

#include <pbkit/pbkit.h>
#include <windows.h>

#include "pfifo_tests/pfifo_test_common.h"
#include "pushbuffer.h"
#include "test_log.h"

using namespace PBKitPlusPlus;

namespace {

constexpr uint32_t kPgraphSurface = 0x00400710;
//! Also NV_PGRAPH_PARAMETER_B: SET_COLOR_CLEAR_VALUE writes this register.
constexpr uint32_t kPgraphColorClearValue = 0x0040186C;
constexpr uint32_t kModulo = 3;
constexpr DWORD kHoldWatchMs = 50;
constexpr DWORD kReleaseWaitMs = 10;
constexpr DWORD kIdleTimeoutMs = 1000;
constexpr uint32_t kNeverSeen = 0xFFFFFFFF;

//! NV_PGRAPH_SURFACE's flip counters as READ, WRITE, MODULO: hardware and xemu
//! place them at bits 26:24, 22:20 and 30:28, Xermu at 2:0, 6:4 and 10:8.
uint32_t XemuCounters(uint32_t s) {
  return ((s >> 24) & 7) << 8 | ((s >> 20) & 7) << 4 | ((s >> 28) & 7);
}
uint32_t LowCounters(uint32_t s) {
  return (s & 7) << 8 | ((s >> 4) & 7) << 4 | ((s >> 8) & 7);
}

//! CACHE1 can be empty while PGRAPH still holds a method, so an idle GPU needs
//! both PFIFO and PGRAPH to be done.
bool WaitForGpuIdle(DWORD timeout_ms) {
  const DWORD start = GetTickCount();
  if (!WaitForPfifoDrained(timeout_ms)) {
    return false;
  }
  while (VIDEOREG(NV_PGRAPH_STATUS) != NV_PGRAPH_STATUS_NOT_BUSY) {
    if (GetTickCount() - start >= timeout_ms) {
      return false;
    }
  }
  return true;
}

void TriggerReadIncrement() {
  VIDEOREG(NV_PGRAPH_INCREMENT) |= NV_PGRAPH_INCREMENT_READ_3D_TRIGGER;
}

void PushFlipCounters() {
  Pushbuffer::Push(NV097_SET_FLIP_READ, 0);
  Pushbuffer::Push(NV097_SET_FLIP_WRITE, 0);
  Pushbuffer::Push(NV097_SET_FLIP_MODULO, kModulo);
}

//! Checks, before any stall is sent, that both ways to release one work here:
//! the READ_3D trigger and a direct write change NV_PGRAPH_SURFACE.
bool CheckReleasePaths(uint32_t saved_surface) {
  Pushbuffer::Begin();
  PushFlipCounters();
  Pushbuffer::End();
  if (!WaitForGpuIdle(kIdleTimeoutMs)) {
    TEST_FAIL("The GPU did not idle after setting the flip counters.");
    return false;
  }

  uint32_t after_trigger[kModulo];
  const uint32_t initial = VIDEOREG(kPgraphSurface);
  for (auto& value : after_trigger) {
    TriggerReadIncrement();
    value = VIDEOREG(kPgraphSurface);
  }
  VIDEOREG(kPgraphSurface) = saved_surface;
  const uint32_t restored = VIDEOREG(kPgraphSurface);

  const bool trigger_works = after_trigger[0] != initial &&
                             after_trigger[1] != after_trigger[0] &&
                             after_trigger[2] == initial;
  const bool write_works = restored == saved_surface;
  TEST_INFO_EX(
      TestFields("pbkit_surface", Hex32(saved_surface), "surface_0_0_3",
                 Hex32(initial), "after_trigger_1", Hex32(after_trigger[0]),
                 "after_trigger_2", Hex32(after_trigger[1]), "after_trigger_3",
                 Hex32(after_trigger[2]), "after_write", Hex32(restored),
                 "trigger_works", trigger_works, "write_works", write_works),
      "Release check: SURFACE %08X with READ 0, WRITE 0, MODULO 3; %08X, "
      "%08X, %08X after READ triggers; wrote %08X, read %08X.",
      initial, after_trigger[0], after_trigger[1], after_trigger[2],
      saved_surface, restored);
  if (!trigger_works || !write_works) {
    TEST_FAIL("A stall may not be releasable; FLIP_STALL was not sent.");
    return false;
  }
  return true;
}

//! TestRunner's results screen waits for the GPU without a limit. Sleeping
//! instead leaves the log as the last activity, which run_on_xbox.py treats as
//! a hang.
[[noreturn]] void ParkWithStalledGpu() {
  while (true) {
    Sleep(1000);
  }
}

}  // namespace

bool TestPgraphFlipStall::Test() {
  if (!PreparePfifoIdle()) {
    TEST_FAIL("PFIFO did not idle; nothing was sent.");
    return false;
  }
  // pbkit's vertical blank handler increments READ_3D once for each pending
  // flip; let those complete so that it leaves the counters alone.
  for (int i = 0; i < 4; ++i) {
    pb_wait_for_vbl();
  }
  const uint32_t saved_surface = VIDEOREG(kPgraphSurface);
  const uint32_t saved_clear_color = VIDEOREG(kPgraphColorClearValue);

  if (!CheckReleasePaths(saved_surface)) {
    return false;
  }

  bool ok = true;
  bool matches_xemu = true;
  bool matches_no_free_buffer = true;
  uint32_t held_mask = 0;
  for (uint32_t increments = 0; increments < kModulo; ++increments) {
    const uint32_t marker = 0x5A5A0000 | increments;
    Pushbuffer::Begin();
    PushFlipCounters();
    for (uint32_t i = 0; i < increments; ++i) {
      Pushbuffer::Push(NV097_FLIP_INCREMENT_WRITE, 0);
    }
    Pushbuffer::Push(NV097_FLIP_STALL, 0);
    Pushbuffer::Push(NV097_SET_COLOR_CLEAR_VALUE, marker);
    Pushbuffer::End();

    // The whole window is watched, so that a stall something else releases
    // (e.g. the vertical blank) is not mistaken for one that never held.
    uint32_t marker_seen_ms = kNeverSeen;
    const DWORD start = GetTickCount();
    DWORD elapsed = 0;
    do {
      elapsed = GetTickCount() - start;
      if (marker_seen_ms == kNeverSeen &&
          VIDEOREG(kPgraphColorClearValue) == marker) {
        marker_seen_ms = elapsed;
      }
    } while (elapsed < kHoldWatchMs);
    const uint32_t surface = VIDEOREG(kPgraphSurface);
    const uint32_t pgraph_status = VIDEOREG(NV_PGRAPH_STATUS);
    const bool cache1_held = !(VIDEOREG(NV_PFIFO_CACHE1_STATUS) &
                               NV_PFIFO_CACHE1_STATUS_LOW_MARK_EMPTY);
    const bool held = marker_seen_ms == kNeverSeen;

    uint32_t triggers = 0;
    bool idle = WaitForGpuIdle(kReleaseWaitMs);
    while (!idle && triggers < kModulo) {
      TriggerReadIncrement();
      ++triggers;
      idle = WaitForGpuIdle(kReleaseWaitMs);
    }
    bool restored_to_drain = false;
    if (!idle) {
      // pbkit's counters settle at WRITE == READ + 1, where neither candidate
      // holds.
      VIDEOREG(kPgraphSurface) = saved_surface;
      idle = WaitForGpuIdle(kIdleTimeoutMs);
      restored_to_drain = idle;
    }
    const uint32_t surface_after = VIDEOREG(kPgraphSurface);
    const bool marker_after = VIDEOREG(kPgraphColorClearValue) == marker;

    const bool xemu_holds = increments == 0;
    const bool no_free_buffer_holds = (increments + 1) % kModulo == 0;
    matches_xemu = matches_xemu && held == xemu_holds;
    matches_no_free_buffer =
        matches_no_free_buffer && held == no_free_buffer_holds;
    held_mask |= static_cast<uint32_t>(held) << increments;
    TEST_INFO_EX(
        TestFields("increments", increments, "held", held, "marker_seen_ms",
                   held ? -1 : static_cast<int>(marker_seen_ms), "cache1_held",
                   cache1_held, "pgraph_status", Hex32(pgraph_status),
                   "surface", Hex32(surface), "xemu_layout_rwm",
                   Hex32(XemuCounters(surface)), "low_layout_rwm",
                   Hex32(LowCounters(surface)), "read_triggers", triggers,
                   "restored_to_drain", restored_to_drain, "surface_after",
                   Hex32(surface_after), "marker_after_release", marker_after,
                   "xemu_predicts_hold", xemu_holds,
                   "no_free_buffer_predicts_hold", no_free_buffer_holds),
        "%u increment(s) (READ 0, WRITE %u, MODULO 3): held %d (read==write "
        "predicts %d, no-free-buffer %d); CACHE1 held %d, PGRAPH_STATUS %08X, "
        "SURFACE %08X, %u READ trigger(s), SURFACE after %08X.",
        increments, increments, held, xemu_holds, no_free_buffer_holds,
        cache1_held, pgraph_status, surface, triggers, surface_after);
    if (!idle) {
      TEST_FAIL("%u increment(s): the GPU did not idle after %u READ triggers.",
                increments, triggers);
      ParkWithStalledGpu();
    }
    if (!marker_after) {
      TEST_FAIL("%u increment(s): the marker never arrived.", increments);
      ok = false;
    }
  }

  const char* match = matches_xemu             ? "read==write"
                      : matches_no_free_buffer ? "no free buffer"
                                               : "neither candidate";
  TEST_INFO_EX(TestFields("held_mask", Hex32(held_mask), "match", match),
               "Cases that held (bit n: n increments): %u. Matches: %s.",
               held_mask, match);

  VIDEOREG(kPgraphSurface) = saved_surface;
  Pushbuffer::Begin();
  Pushbuffer::Push(NV097_SET_COLOR_CLEAR_VALUE, saved_clear_color);
  Pushbuffer::End();
  Pushbuffer::Flush();
  return ok;
}
