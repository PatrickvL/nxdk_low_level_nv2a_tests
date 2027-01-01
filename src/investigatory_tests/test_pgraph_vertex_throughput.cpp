#include "test_pgraph_vertex_throughput.h"

#include <pbkit/pbkit.h>
#include <windows.h>

#include <iterator>
#include <memory>

#include "investigatory_tests/pgraph_error_common.h"
#include "nv2astate.h"
#include "pfifo_tests/pfifo_test_common.h"
#include "ptimer_tests/ptimer_test_common.h"
#include "pushbuffer.h"
#include "shaders/vertex_shader_program.h"
#include "test_log.h"

using namespace PBKitPlusPlus;

namespace {

// clang-format off
const uint32_t kMovOposVsh[] = {
#include "vertex_throughput_mov_opos.vshinc"
};
// clang-format on

constexpr uint32_t kVerticesPerDraw = 256;
//! Vertices in the array; DRAW_ARRAYS start indices wrap at this count.
constexpr uint32_t kArrayVertices = 65536;
constexpr uint32_t kStride = 3 * sizeof(float);
//! Multiples of 3 * 256, so lists end on whole triangles and every
//! DRAW_ARRAYS word draws 256 vertices. The largest takes 768 words.
constexpr uint32_t kVertexCounts[] = {3072, 12288, 49152, 98304, 196608};
constexpr uint32_t kCountsSize = std::size(kVertexCounts);
constexpr uint32_t kRepeats = 5;
constexpr DWORD kTimeoutMs = 200;
constexpr double kTscHz = 733333333.0;

struct Case {
  const char* label;
  bool program;
  uint32_t primitive;
};

constexpr Case kCases[] = {
    {"fixed function, triangle list", false, NV097_SET_BEGIN_END_OP_TRIANGLES},
    {"fixed function, triangle strip", false,
     NV097_SET_BEGIN_END_OP_TRIANGLE_STRIP},
    {"mov oPos program, triangle list", true, NV097_SET_BEGIN_END_OP_TRIANGLES},
    {"mov oPos program, triangle strip", true,
     NV097_SET_BEGIN_END_OP_TRIANGLE_STRIP},
};

struct Sample {
  uint64_t ptimer;
  uint64_t tsc;
};

double PtimerNs(uint64_t ticks) {
  const uint32_t numerator = VIDEOREG(NV_PTIMER_NUMERATOR);
  const uint32_t denominator = VIDEOREG(NV_PTIMER_DENOMINATOR);
  if (!denominator) {
    return 0.0;
  }
  return static_cast<double>(ticks >> 5) * numerator / denominator *
         kNanosecondsPerSecond / kNV2ACoreFrequency;
}

double TscNs(uint64_t ticks) {
  return static_cast<double>(ticks) * kNanosecondsPerSecond / kTscHz;
}

bool IsGpuIdle() {
  return VIDEOREG(NV_PFIFO_CACHE1_DMA_GET) ==
             VIDEOREG(NV_PFIFO_CACHE1_DMA_PUT) &&
         (VIDEOREG(NV_PFIFO_CACHE1_STATUS) &
          NV_PFIFO_CACHE1_STATUS_LOW_MARK_EMPTY) &&
         !(VIDEOREG(NV_PFIFO_CACHE1_DMA_PUSH) &
           NV_PFIFO_CACHE1_DMA_PUSH_STATE_BUSY) &&
         !VIDEOREG(NV_PGRAPH_STATUS);
}

bool WaitForGpuIdle() {
  const DWORD start = GetTickCount();
  while (!IsGpuIdle()) {
    if (GetTickCount() - start >= kTimeoutMs) {
      return false;
    }
  }
  return true;
}

void SetUpPositionArray(const float* vertices) {
  constexpr uint32_t kDisabled =
      SET_MASK(NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE,
               NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F);
  Pushbuffer::Begin();
  for (uint32_t i = 1; i < 16; ++i) {
    Pushbuffer::Push(NV097_SET_VERTEX_DATA_ARRAY_FORMAT + i * 4, kDisabled);
  }
  Pushbuffer::Push(
      NV097_SET_VERTEX_DATA_ARRAY_FORMAT,
      kDisabled | SET_MASK(NV097_SET_VERTEX_DATA_ARRAY_FORMAT_SIZE, 3) |
          SET_MASK(NV097_SET_VERTEX_DATA_ARRAY_FORMAT_STRIDE, kStride));
  Pushbuffer::Push(NV097_SET_VERTEX_DATA_ARRAY_OFFSET,
                   reinterpret_cast<uint32_t>(vertices) & 0x03FFFFFF);
  Pushbuffer::Push(NV097_BREAK_VERTEX_BUFFER_CACHE, 0);
  Pushbuffer::End();
}

//! Writes one batch of `vertices` to the idle pushbuffer, kicks it and waits
//! for PGRAPH to idle, without logging. Returns false on timeout.
bool MeasureOnce(uint32_t primitive, uint32_t vertices, Sample* out) {
  if (!PreparePfifoIdle() || !WaitForGpuIdle()) {
    return false;
  }
  const uint32_t draws = vertices / kVerticesPerDraw;
  uint32_t* p = pb_begin();
  *p++ = NonIncrementingHeader(NV097_SET_BEGIN_END, 1);
  *p++ = primitive;
  *p++ = NonIncrementingHeader(NV097_DRAW_ARRAYS, draws);
  for (uint32_t i = 0; i < draws; ++i) {
    *p++ = SET_MASK(NV097_DRAW_ARRAYS_COUNT, kVerticesPerDraw - 1) |
           SET_MASK(NV097_DRAW_ARRAYS_START_INDEX,
                    (i * kVerticesPerDraw) % kArrayVertices);
  }
  *p++ = NonIncrementingHeader(NV097_SET_BEGIN_END, 1);
  *p++ = NV097_SET_BEGIN_END_OP_END;

  const uint64_t ptimer0 = GetPTIMERTime();
  const uint64_t tsc0 = ReadTsc();
  pb_end(p);
  if (!WaitForGpuIdle()) {
    return false;
  }
  const uint64_t tsc1 = ReadTsc();
  const uint64_t ptimer1 = GetPTIMERTime();
  out->ptimer = ptimer1 - ptimer0;
  out->tsc = tsc1 - tsc0;
  return true;
}

struct Line {
  double slope;
  double intercept;
};

Line FitLine(const double* y) {
  double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
  for (uint32_t i = 0; i < kCountsSize; ++i) {
    const auto x = static_cast<double>(kVertexCounts[i]);
    sx += x;
    sy += y[i];
    sxx += x * x;
    sxy += x * y[i];
  }
  const double n = kCountsSize;
  const double slope = (n * sxy - sx * sy) / (n * sxx - sx * sx);
  return {slope, (sy - slope * sx) / n};
}

//! Measures one case and logs a line per vertex count and the fit. Returns
//! false if a batch timed out, after which nothing may be pushed.
bool RunCase(const Case& c, NV2AState& state,
             const std::shared_ptr<VertexShaderProgram>& program) {
  state.SetVertexShaderProgram(c.program ? program : nullptr);
  Sample warmup;
  if (!MeasureOnce(c.primitive, kVertexCounts[0], &warmup)) {
    TEST_FAIL("%s: warm-up batch did not finish.", c.label);
    return false;
  }

  double ptimer_ns[kCountsSize];
  double tsc_ns[kCountsSize];
  for (uint32_t i = 0; i < kCountsSize; ++i) {
    Sample best{~0ull, ~0ull};
    uint64_t worst_ptimer = 0;
    for (uint32_t r = 0; r < kRepeats; ++r) {
      Sample s;
      if (!MeasureOnce(c.primitive, kVertexCounts[i], &s)) {
        TEST_FAIL("%s: batch of %u vertices did not finish (repeat %u).",
                  c.label, kVertexCounts[i], r);
        return false;
      }
      best.ptimer = s.ptimer < best.ptimer ? s.ptimer : best.ptimer;
      best.tsc = s.tsc < best.tsc ? s.tsc : best.tsc;
      worst_ptimer = s.ptimer > worst_ptimer ? s.ptimer : worst_ptimer;
    }
    ptimer_ns[i] = PtimerNs(best.ptimer);
    tsc_ns[i] = TscNs(best.tsc);
    TEST_INFO_EX(
        TestFields("case", c.label, "vertices", kVertexCounts[i], "repeats",
                   kRepeats, "ptimer_ticks_min",
                   static_cast<uint32_t>(best.ptimer), "ptimer_ticks_max",
                   static_cast<uint32_t>(worst_ptimer), "ptimer_ns_min",
                   ptimer_ns[i], "tsc_ticks_min",
                   static_cast<uint32_t>(best.tsc), "tsc_ns_min", tsc_ns[i]),
        "%s: %u vertices in %.0f ns (PTIMER), %.0f ns (TSC), min of %u",
        c.label, kVertexCounts[i], ptimer_ns[i], tsc_ns[i], kRepeats);
  }

  const Line pt = FitLine(ptimer_ns);
  const Line ts = FitLine(tsc_ns);
  const double clocks = pt.slope * kNV2ACoreFrequency / kNanosecondsPerSecond;
  TEST_PASS_EX(
      TestFields("case", c.label, "ns_per_vertex", pt.slope, "intercept_ns",
                 pt.intercept, "nv2a_clocks_per_vertex", clocks,
                 "tsc_ns_per_vertex", ts.slope, "tsc_intercept_ns",
                 ts.intercept),
      "%s: %.3f ns per vertex (%.2f NV2A clocks), intercept %.0f ns; TSC "
      "%.3f ns per vertex",
      c.label, pt.slope, clocks, pt.intercept, ts.slope);
  return true;
}

}  // namespace

bool TestPgraphVertexThroughput::Test() {
  auto* vertices = static_cast<float*>(
      MmAllocateContiguousMemoryEx(kArrayVertices * kStride, 0, MAXRAM, 0,
                                   PAGE_WRITECOMBINE | PAGE_READWRITE));
  if (!vertices) {
    TEST_FAIL("Could not allocate the vertex array.");
    return false;
  }
  for (uint32_t i = 0; i < kArrayVertices * 3; i += 3) {
    vertices[i] = 8.0f;
    vertices[i + 1] = 8.0f;
    vertices[i + 2] = 0.0f;
  }

  TEST_INFO_EX(
      TestFields("ptimer_numerator", VIDEOREG(NV_PTIMER_NUMERATOR),
                 "ptimer_denominator", VIDEOREG(NV_PTIMER_DENOMINATOR)),
      "PTIMER numerator %u, denominator %u.", VIDEOREG(NV_PTIMER_NUMERATOR),
      VIDEOREG(NV_PTIMER_DENOMINATOR));

  auto program =
      std::make_shared<VertexShaderProgram>(kMovOposVsh, sizeof(kMovOposVsh));
  auto& state = PgraphErrorDrawState();
  state.PrepareDraw(0xFF000000);
  SetUpPositionArray(vertices);

  for (const auto& c : kCases) {
    if (!RunCase(c, state, program)) {
      // The pushbuffer may be stuck; leave everything as it is.
      return false;
    }
  }

  RestorePbkitTarget();
  MmFreeContiguousMemory(vertices);
  return true;
}
