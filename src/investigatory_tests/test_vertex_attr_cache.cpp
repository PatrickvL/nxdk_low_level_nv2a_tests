#include "test_vertex_attr_cache.h"

#include <pbkit/pbkit.h>
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "nv2astate.h"
#include "pushbuffer.h"
#include "shaders/vertex_shader_program.h"
#include "test_log.h"
#include "test_util.h"

using PBKitPlusPlus::NV2AState;
using PBKitPlusPlus::Pushbuffer;
using PBKitPlusPlus::VertexShaderProgram;

namespace {

// clang-format off
const uint32_t kPointVsh[] = {
#include "vertex_attr_cache_point.vshinc"
};
const uint32_t kWordVsh[] = {
#include "vertex_attr_cache_word.vshinc"
};
// clang-format on

//! The vertex buffer: 1 MiB, aligned to 1 MiB, so that address bits 5 to 19
//! can all be varied inside it.
constexpr uint32_t kBufferSize = 1 << 20;
constexpr uint32_t kBufferAlignment = 1 << 20;

//! The cache model of issue 27.
constexpr uint32_t kLineSize = 32;
constexpr uint32_t kWays = 4;
constexpr uint32_t kSetMask = 31;

constexpr uint32_t kPointStride = 16;
constexpr uint32_t kWordStride = 4;
constexpr uint32_t kVertexAttributeCount = 16;
constexpr uint32_t kRuns = 2;

constexpr uint32_t kCellSize = 8;
constexpr uint32_t kCellsPerRow = kFramebufferWidth / kCellSize;
constexpr uint32_t kCells = kCellsPerRow * (kFramebufferHeight / kCellSize);
//! A point centre a quarter pixel off the cell centre covers one whole pixel
//! whether pixel centres are at integer or half-integer coordinates.
constexpr float kCellCentre = kCellSize / 2 + 0.25f;
constexpr uint32_t kBackground = 0xFF000000;

constexpr float kOffscreen = -64.0f;
constexpr float kOld = 0.25f;
constexpr float kNew = 0.75f;
//! Word layout: a negative value places the point off screen.
constexpr float kLoaded = -1.0f;
constexpr uint32_t kOldLevel = 0x40;
constexpr uint32_t kNewLevel = 0xBF;
constexpr uint32_t kLevelTolerance = 2;

constexpr uint32_t kConstCell = 96;

constexpr uint32_t kMaxReportedFailures = 16;
//! The transformed vertex size test draws up to 4 + this many distinct
//! vertices between the load and the probe.
constexpr uint32_t kTransformedMaxExtra = 60;

//! The conflicting lines issue 27 lists for address 0.
constexpr uint32_t kIssueConflicts[] = {0x7E0,  0xBC0,  0xFA0,  0x1380,
                                        0x1760, 0x1B40, 0x1F20, 0x2300};

enum class Layout { kPoint, kWord };
enum class Outcome : uint8_t { kHit, kMiss, kEmpty, kOther };

//! Expected outcome of a trial.
enum class Expect : uint8_t { kHit, kMiss, kNone };

struct Trial {
  //! Indices drawn after the break.
  std::vector<uint32_t> loads;
  //! Index drawn after the rewrite.
  uint32_t probe;
  //! Control: emit a break right before the probe.
  bool break_before_probe;
  //! Byte offsets [window_begin, window_end) rewritten to the new value.
  uint32_t window_begin;
  uint32_t window_end;
};

struct Result {
  Outcome outcome;
  //! A pixel from the cell (0x00RRGGBB), 0 if the cell is empty.
  uint32_t pixel;
};

using Results = std::vector<Result>;

std::unique_ptr<NV2AState> g_state;
std::shared_ptr<VertexShaderProgram> g_point_shader;
std::shared_ptr<VertexShaderProgram> g_word_shader;
uint8_t* g_buffer;
uint32_t g_phys;

uint32_t Stride(Layout layout) {
  return layout == Layout::kPoint ? kPointStride : kWordStride;
}

//! Set index model: (addr[9:5] + addr[14:10] + addr[19:15]) mod 32.
uint32_t SetOfPhys(uint32_t phys) {
  return ((phys >> 5) + (phys >> 10) + (phys >> 15)) & kSetMask;
}

//! The XOR alternative, used only to pick candidates that tell them apart.
uint32_t XorSetOfPhys(uint32_t phys) {
  return ((phys >> 5) ^ (phys >> 10) ^ (phys >> 15)) & kSetMask;
}

uint32_t SetOf(uint32_t offset) { return SetOfPhys(g_phys + offset); }

//! Line `line` (a buffer offset) as an index of `layout`, `word` words in.
uint32_t IndexOf(Layout layout, uint32_t line, uint32_t word = 0) {
  return (line + word * kWordStride) / Stride(layout);
}

//! The first `count` lines after `line` (wrapping within the buffer) in the
//! same set, skipping `exclude`.
std::vector<uint32_t> SameSetLines(uint32_t line, size_t count,
                                   uint32_t exclude = ~0u) {
  std::vector<uint32_t> out;
  const uint32_t set = SetOf(line);
  for (uint32_t step = kLineSize; step < kBufferSize && out.size() < count;
       step += kLineSize) {
    const uint32_t candidate = (line + step) % kBufferSize;
    if (candidate != exclude && SetOf(candidate) == set) {
      out.push_back(candidate);
    }
  }
  return out;
}

void SetupRenderState(NV2AState& state) {
  state.SetSurfaceFormat(NV2AState::SCF_A8R8G8B8, NV2AState::SZF_Z16,
                         state.GetFramebufferWidth(),
                         state.GetFramebufferHeight());

  const uint32_t pitch = state.GetFramebufferWidth() * 4;
  Pushbuffer::Begin();
  Pushbuffer::Push(NV097_SET_SURFACE_PITCH,
                   SET_MASK(NV097_SET_SURFACE_PITCH_COLOR, pitch) |
                       SET_MASK(NV097_SET_SURFACE_PITCH_ZETA, pitch));
  Pushbuffer::Push(NV097_SET_SURFACE_CLIP_HORIZONTAL,
                   state.GetFramebufferWidth() << 16);
  Pushbuffer::Push(NV097_SET_SURFACE_CLIP_VERTICAL, state.GetFramebufferHeight()
                                                        << 16);
  Pushbuffer::Push(NV097_SET_LIGHTING_ENABLE, false);
  Pushbuffer::Push(NV097_SET_SPECULAR_ENABLE, false);
  Pushbuffer::Push(NV097_SET_SHADE_MODEL, NV097_SET_SHADE_MODEL_FLAT);
  Pushbuffer::Push(NV097_SET_FOG_ENABLE, false);
  Pushbuffer::Push(NV097_SET_CULL_FACE_ENABLE, false);
  Pushbuffer::Push(NV097_SET_COLOR_MASK,
                   NV097_SET_COLOR_MASK_BLUE_WRITE_ENABLE |
                       NV097_SET_COLOR_MASK_GREEN_WRITE_ENABLE |
                       NV097_SET_COLOR_MASK_RED_WRITE_ENABLE |
                       NV097_SET_COLOR_MASK_ALPHA_WRITE_ENABLE);
  Pushbuffer::Push(NV097_SET_DEPTH_TEST_ENABLE, false);
  Pushbuffer::Push(NV097_SET_STENCIL_TEST_ENABLE, false);
  Pushbuffer::Push(NV097_SET_POINT_PARAMS_ENABLE, false);
  Pushbuffer::Push(NV097_SET_POINT_SMOOTH_ENABLE, false);
  Pushbuffer::End();
  state.SetPointSize(1.0f);

  NV2AState::SetWindowClipExclusive(false);
  NV2AState::SetWindowClip(state.GetFramebufferWidth(),
                           state.GetFramebufferHeight());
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

  state.SetXDKDefaultViewportAndFixedFunctionMatrices();
  state.SetDepthBufferFloatMode(false);
}

bool Init() {
  if (g_state) {
    return g_buffer != nullptr;
  }

  g_state = std::make_unique<NV2AState>(kFramebufferWidth, kFramebufferHeight,
                                        64, 64, 1);
  SetupRenderState(*g_state);
  g_point_shader =
      std::make_shared<VertexShaderProgram>(kPointVsh, sizeof(kPointVsh));
  g_word_shader =
      std::make_shared<VertexShaderProgram>(kWordVsh, sizeof(kWordVsh));

  g_buffer = static_cast<uint8_t*>(
      MmAllocateContiguousMemoryEx(kBufferSize, 0, MAXRAM, kBufferAlignment,
                                   PAGE_WRITECOMBINE | PAGE_READWRITE));
  if (g_buffer) {
    g_phys = static_cast<uint32_t>(MmGetPhysicalAddress(g_buffer));
  }
  NV2AState::PBKitBusyWait();
  return g_buffer != nullptr;
}

//! Logs where the buffer is; fails the test if it could not be allocated.
bool InitAndLogBuffer() {
  if (!Init()) {
    TEST_FAIL("Could not allocate the %u byte vertex buffer.", kBufferSize);
    return false;
  }
  const auto virt = reinterpret_cast<uint32_t>(g_buffer);
  TEST_INFO_EX(
      TestFields("virtual", Hex32(virt), "physical", Hex32(g_phys), "vram_addr",
                 Hex32(VRAM_ADDR(g_buffer)), "aligned_1mib",
                 (g_phys & (kBufferAlignment - 1)) == 0, "set_of_offset_0",
                 SetOfPhys(g_phys)),
      "Vertex buffer at 0x%08X, physical 0x%08X", virt, g_phys);
  return true;
}

void FlushWriteCombine() { __asm__ __volatile__("sfence" ::: "memory"); }

float* WordAt(uint32_t offset) {
  return reinterpret_cast<float*>(g_buffer + offset);
}

void SetPointVertex(uint32_t index, float x, float y, float value) {
  float* v = WordAt(index * kPointStride);
  v[0] = x;
  v[1] = y;
  v[2] = value;
  v[3] = 1.0f;
}

//! Fills the whole buffer with off screen vertices.
void FillBuffer(Layout layout) {
  if (layout == Layout::kPoint) {
    for (uint32_t i = 0; i < kBufferSize / kPointStride; ++i) {
      SetPointVertex(i, kOffscreen, kOffscreen, kOld);
    }
  } else {
    for (uint32_t offset = 0; offset < kBufferSize; offset += kWordStride) {
      *WordAt(offset) = kLoaded;
    }
  }
  FlushWriteCombine();
}

float CellLeft(uint32_t cell) {
  return static_cast<float>((cell % kCellsPerRow) * kCellSize);
}

float CellTop(uint32_t cell) {
  return static_cast<float>((cell / kCellsPerRow) * kCellSize);
}

//! Writes the trial's window: the old value everywhere. Point layout: only
//! the probe vertex is placed in the cell. Word layout: loaded words hold
//! kLoaded so that loading them draws nothing.
void PrepareWindow(Layout layout, const Trial& trial, uint32_t cell) {
  const uint32_t stride = Stride(layout);
  for (uint32_t offset = trial.window_begin; offset < trial.window_end;
       offset += stride) {
    const uint32_t index = offset / stride;
    if (layout == Layout::kPoint) {
      if (index == trial.probe) {
        SetPointVertex(index, CellLeft(cell) + kCellCentre,
                       CellTop(cell) + kCellCentre, kOld);
      } else {
        SetPointVertex(index, kOffscreen, kOffscreen, kOld);
      }
    } else {
      const bool loaded = std::find(trial.loads.begin(), trial.loads.end(),
                                    index) != trial.loads.end();
      *WordAt(offset) = loaded ? kLoaded : kOld;
    }
  }
  FlushWriteCombine();
}

//! Writes the new value over the window, keeping point positions.
void RewriteWindow(Layout layout, const Trial& trial) {
  const uint32_t stride = Stride(layout);
  for (uint32_t offset = trial.window_begin; offset < trial.window_end;
       offset += stride) {
    if (layout == Layout::kPoint) {
      WordAt(offset)[2] = kNew;
    } else {
      *WordAt(offset) = kNew;
    }
  }
  FlushWriteCombine();
}

void RestoreWindow(Layout layout, const Trial& trial) {
  const uint32_t stride = Stride(layout);
  for (uint32_t offset = trial.window_begin; offset < trial.window_end;
       offset += stride) {
    if (layout == Layout::kPoint) {
      SetPointVertex(offset / stride, kOffscreen, kOffscreen, kOld);
    } else {
      *WordAt(offset) = kLoaded;
    }
  }
  FlushWriteCombine();
}

void LoadConstant(uint32_t index, float x, float y, float z, float w) {
  const float values[4] = {x, y, z, w};
  Pushbuffer::Push(NV097_SET_TRANSFORM_CONSTANT_LOAD, index);
  Pushbuffer::PushN(NV097_SET_TRANSFORM_CONSTANT, 4,
                    reinterpret_cast<const DWORD*>(values));
}

//! Pushes the array state (only v0 enabled) and, for the word layout, the
//! constants that place the trial's cell. Must be inside Begin / End.
void PushArrayState(Layout layout, uint32_t cell) {
  const uint32_t disabled = SET_MASK(NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE,
                                     NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F);
  for (uint32_t i = 0; i < kVertexAttributeCount; ++i) {
    Pushbuffer::Push(NV097_SET_VERTEX_DATA_ARRAY_FORMAT + i * 4, disabled);
  }
  const uint32_t size = layout == Layout::kPoint ? 4 : 1;
  Pushbuffer::Push(
      NV097_SET_VERTEX_DATA_ARRAY_FORMAT,
      disabled | SET_MASK(NV097_SET_VERTEX_DATA_ARRAY_FORMAT_SIZE, size) |
          SET_MASK(NV097_SET_VERTEX_DATA_ARRAY_FORMAT_STRIDE, Stride(layout)));
  Pushbuffer::Push(NV097_SET_VERTEX_DATA_ARRAY_OFFSET, VRAM_ADDR(g_buffer));

  if (layout == Layout::kWord) {
    LoadConstant(kConstCell, CellLeft(cell) + kCellCentre - kOffscreen,
                 CellTop(cell) + kCellCentre - kOffscreen, 0.0f, 0.0f);
    LoadConstant(kConstCell + 1, kOffscreen, kOffscreen, 0.5f, 1.0f);
    LoadConstant(kConstCell + 2, 0.0f, 0.0f, 0.0f, 0.0f);
  }
}

//! Pushes one point list of `indices`. Must be inside Begin / End.
void PushPoints(const std::vector<uint32_t>& indices) {
  if (indices.empty()) {
    return;
  }
  Pushbuffer::Push(NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_POINTS);
  for (uint32_t index : indices) {
    Pushbuffer::Push(NV097_ARRAY_ELEMENT32, index);
  }
  Pushbuffer::Push(NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_END);
}

bool NearLevel(uint32_t pixel, uint32_t level) {
  for (uint32_t shift = 0; shift < 24; shift += 8) {
    const uint32_t c = (pixel >> shift) & 0xFF;
    if (c + kLevelTolerance < level || c > level + kLevelTolerance) {
      return false;
    }
  }
  return true;
}

//! Classifies every pixel of the cell: all drawn pixels old is a hit, all new
//! a miss.
Result ReadCell(uint32_t cell) {
  const auto* fb = reinterpret_cast<const uint8_t*>(pb_back_buffer());
  const uint32_t pitch = pb_back_buffer_pitch();
  const auto left = static_cast<uint32_t>(CellLeft(cell));
  const auto top = static_cast<uint32_t>(CellTop(cell));
  uint32_t old_count = 0;
  uint32_t new_count = 0;
  uint32_t other_count = 0;
  uint32_t sample = 0;
  for (uint32_t y = top; y < top + kCellSize; ++y) {
    const auto* row = reinterpret_cast<const uint32_t*>(fb + y * pitch);
    for (uint32_t x = left; x < left + kCellSize; ++x) {
      const uint32_t pixel = row[x] & 0x00FFFFFF;
      if (!pixel) {
        continue;
      }
      if (NearLevel(pixel, kOldLevel)) {
        ++old_count;
      } else if (NearLevel(pixel, kNewLevel)) {
        ++new_count;
      } else {
        ++other_count;
      }
      if (!sample || other_count == 1) {
        sample = pixel;
      }
    }
  }
  if (other_count || (old_count && new_count)) {
    return {Outcome::kOther, sample};
  }
  if (old_count) {
    return {Outcome::kHit, sample};
  }
  if (new_count) {
    return {Outcome::kMiss, sample};
  }
  return {Outcome::kEmpty, 0};
}

Result RunTrial(Layout layout, const Trial& trial, uint32_t cell) {
  PrepareWindow(layout, trial, cell);

  Pushbuffer::Begin();
  PushArrayState(layout, cell);
  Pushbuffer::Push(NV097_BREAK_VERTEX_BUFFER_CACHE, 0);
  PushPoints(trial.loads);
  Pushbuffer::End();
  NV2AState::PBKitBusyWait();

  RewriteWindow(layout, trial);

  Pushbuffer::Begin();
  if (trial.break_before_probe) {
    Pushbuffer::Push(NV097_BREAK_VERTEX_BUFFER_CACHE, 0);
  }
  PushPoints({trial.probe});
  Pushbuffer::End();
  NV2AState::PBKitBusyWait();

  const Result result = ReadCell(cell);
  RestoreWindow(layout, trial);
  return result;
}

//! Runs `trials` kRuns times, each run in fresh cells.
std::vector<Results> RunTrials(Layout layout,
                               const std::vector<Trial>& trials) {
  auto& state = *g_state;
  state.SetVertexShaderProgram(layout == Layout::kPoint ? g_point_shader
                                                        : g_word_shader);
  FillBuffer(layout);

  std::vector<Results> runs(kRuns, Results(trials.size()));
  for (auto& results : runs) {
    for (size_t i = 0; i < trials.size(); ++i) {
      const auto cell = static_cast<uint32_t>(i % kCells);
      if (!cell) {
        state.PrepareDraw(kBackground);
      }
      results[i] = RunTrial(layout, trials[i], cell);
    }
  }
  state.SetVertexShaderProgram(nullptr);
  return runs;
}

const char* OutcomeName(Outcome outcome) {
  switch (outcome) {
    case Outcome::kHit:
      return "hit";
    case Outcome::kMiss:
      return "miss";
    case Outcome::kEmpty:
      return "empty";
    default:
      return "other";
  }
}

char OutcomeChar(Outcome outcome) {
  switch (outcome) {
    case Outcome::kHit:
      return 'H';
    case Outcome::kMiss:
      return 'm';
    case Outcome::kEmpty:
      return '.';
    default:
      return '?';
  }
}

const char* ExpectName(Expect expect) {
  switch (expect) {
    case Expect::kHit:
      return "hit";
    case Expect::kMiss:
      return "miss";
    default:
      return "-";
  }
}

//! Adds the outcome and pixel of one run to a trial's log fields.
void AddRunFields(LogFields& fields, size_t run, const Result& result) {
  char key[16];
  snprintf(key, sizeof(key), "run%u", static_cast<unsigned>(run));
  fields.Add(key, OutcomeName(result.outcome));
  snprintf(key, sizeof(key), "pixel%u", static_cast<unsigned>(run));
  fields.Add(key, Hex32(result.pixel));
}

bool Matches(Expect expect, Outcome outcome) {
  return (expect == Expect::kHit && outcome == Outcome::kHit) ||
         (expect == Expect::kMiss && outcome == Outcome::kMiss);
}

//! A trial's description: a label and fields for its log event.
using Describe = std::function<LogFields(size_t, std::string&)>;

//! Logs each trial and returns true if every trial matched its expectation in
//! every run. With `log_all` false, only failures are logged (at most
//! kMaxReportedFailures). Expect::kNone trials are measurements: they are
//! logged as INFO and fail only on an outcome that is neither hit nor miss. A
//! difference between the runs fails asserted trials.
bool Report(const std::vector<Expect>& expected,
            const std::vector<Results>& runs, const Describe& describe,
            bool log_all) {
  uint32_t failures = 0;
  uint32_t differences = 0;
  for (size_t i = 0; i < expected.size(); ++i) {
    bool ok = true;
    bool differ = false;
    for (const auto& results : runs) {
      const Outcome outcome = results[i].outcome;
      if (expected[i] == Expect::kNone) {
        ok &= outcome == Outcome::kHit || outcome == Outcome::kMiss;
      } else {
        ok &= Matches(expected[i], outcome);
      }
      differ |= outcome != runs[0][i].outcome;
    }
    differences += differ;
    if (!ok) {
      ++failures;
    }
    if (!log_all && ok && !differ) {
      continue;
    }
    if (!log_all && failures > kMaxReportedFailures) {
      continue;
    }

    std::string label;
    LogFields fields = describe(i, label);
    fields.Add("expected", ExpectName(expected[i]));
    for (size_t run = 0; run < runs.size(); ++run) {
      AddRunFields(fields, run, runs[run][i]);
    }
    fields.Add("runs_differ", differ);

    const char* first = OutcomeName(runs[0][i].outcome);
    const char* second = OutcomeName(runs[kRuns - 1][i].outcome);
    if (!ok || (differ && expected[i] != Expect::kNone)) {
      TEST_FAIL_EX(fields, "%s: %s / %s, expected %s", label.c_str(), first,
                   second, ExpectName(expected[i]));
    } else if (expected[i] == Expect::kNone) {
      TEST_INFO_EX(fields, "%s: %s / %s%s", label.c_str(), first, second,
                   differ ? " (runs differ)" : "");
    } else {
      TEST_PASS_EX(fields, "%s: %s", label.c_str(), first);
    }
  }

  const bool asserted =
      std::any_of(expected.begin(), expected.end(),
                  [](Expect e) { return e != Expect::kNone; });
  const auto fields =
      TestFields("trials", static_cast<uint32_t>(expected.size()), "runs",
                 kRuns, "failures", failures, "differences", differences);
  // A difference between runs fails a test with asserted trials, but is not a
  // failed trial of its own.
  const bool failed = failures || (asserted && differences);
  if (failed) {
    TEST_FAIL_EX(fields, "%u of %u trials failed, %u differ between runs",
                 failures, static_cast<uint32_t>(expected.size()), differences);
  } else {
    TEST_PASS_EX(fields, "%u trials, %u differ between runs",
                 static_cast<uint32_t>(expected.size()), differences);
  }
  return !failed;
}

//! A point layout trial: load `lines` (through index 2k), probe `target`
//! through index 2k + 1.
Trial PointTrial(uint32_t target, const std::vector<uint32_t>& lines,
                 bool break_before_probe = false) {
  Trial trial{{},
              IndexOf(Layout::kPoint, target) + 1,
              break_before_probe,
              target,
              target + kLineSize};
  for (uint32_t line : lines) {
    trial.loads.push_back(IndexOf(Layout::kPoint, line));
  }
  return trial;
}

LogFields LineFields(const char* key, uint32_t line) {
  LogFields fields;
  fields.Add(key, Hex32(g_phys + line));
  std::string set_key = std::string(key) + "_set";
  fields.Add(set_key.c_str(), SetOf(line));
  return fields;
}

//! Simple deterministic generator, so that both runs and every console use
//! the same addresses.
uint32_t NextRandom(uint32_t& state) {
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return state;
}

uint32_t RandomLine(uint32_t& state) {
  return NextRandom(state) % (kBufferSize / kLineSize) * kLineSize;
}

}  // namespace

bool TestVertexAttrCacheControls::Test() {
  if (!InitAndLogBuffer()) {
    return false;
  }

  constexpr uint32_t kTargets[] = {0x0, 0x4000, 0x81020};
  std::vector<Trial> trials;
  std::vector<Expect> expected;
  for (uint32_t target : kTargets) {
    trials.push_back(PointTrial(target, {target}, true));
    expected.push_back(Expect::kMiss);
    trials.push_back(PointTrial(target, {target}));
    expected.push_back(Expect::kHit);
  }

  const auto runs = RunTrials(Layout::kPoint, trials);
  return Report(
      expected, runs,
      [&](size_t i, std::string& label) {
        const uint32_t target = trials[i].window_begin;
        char buf[64];
        snprintf(buf, sizeof(buf), "X=0x%05X %s", target,
                 trials[i].break_before_probe ? "break before probe"
                                              : "no other loads");
        label = buf;
        return LineFields("x", target);
      },
      true);
}

bool TestVertexAttrCacheLineSize::Test() {
  if (!InitAndLogBuffer()) {
    return false;
  }

  constexpr uint32_t kWindow = 0x1000;
  constexpr uint32_t kWindowSize = 256;
  constexpr uint32_t kWords = kWindowSize / kWordStride;
  // Loads cover the first two lines of the window; the cache works on whole
  // lines, so further loads would repeat these trials one line along.
  constexpr uint32_t kLoadWords = 2 * kLineSize / kWordStride;

  std::vector<Trial> trials;
  std::vector<Expect> expected;
  for (uint32_t a = 0; a < kLoadWords; ++a) {
    for (uint32_t b = 0; b < kWords; ++b) {
      if (a == b) {
        continue;
      }
      const uint32_t load = kWindow + a * kWordStride;
      const uint32_t probe = kWindow + b * kWordStride;
      trials.push_back({{load / kWordStride},
                        probe / kWordStride,
                        false,
                        kWindow,
                        kWindow + kWindowSize});
      const bool same_line =
          (g_phys + load) / kLineSize == (g_phys + probe) / kLineSize;
      expected.push_back(same_line ? Expect::kHit : Expect::kMiss);
    }
  }

  const auto runs = RunTrials(Layout::kWord, trials);

  // One row per load offset a: the outcome for each probe offset b.
  for (size_t run = 0; run < runs.size(); ++run) {
    size_t i = 0;
    for (uint32_t a = 0; a < kLoadWords; ++a) {
      std::string row;
      for (uint32_t b = 0; b < kWords; ++b) {
        row += a == b ? '-' : OutcomeChar(runs[run][i++].outcome);
      }
      TEST_INFO_EX(
          TestFields("run", static_cast<uint32_t>(run), "a", a * 4, "row", row),
          "run %u a=%3u: %s", static_cast<unsigned>(run), a * 4, row.c_str());
    }
  }

  return Report(
      expected, runs,
      [&](size_t i, std::string& label) {
        const uint32_t a = trials[i].loads[0] * kWordStride - kWindow;
        const uint32_t b = trials[i].probe * kWordStride - kWindow;
        char buf[48];
        snprintf(buf, sizeof(buf), "load +%u, probe +%u", a, b);
        label = buf;
        return TestFields("a", a, "b", b, "window_phys",
                          Hex32(g_phys + kWindow));
      },
      false);
}

bool TestVertexAttrCacheAssociativity::Test() {
  if (!InitAndLogBuffer()) {
    return false;
  }

  constexpr uint32_t kTarget = 0;
  constexpr uint32_t kMaxOthers = 8;
  const auto conflicts = SameSetLines(kTarget, kMaxOthers);
  bool pass = conflicts.size() == kMaxOthers;

  if ((g_phys & 0x7FFF) == 0) {
    const bool same = std::equal(conflicts.begin(), conflicts.end(),
                                 std::begin(kIssueConflicts));
    if (same) {
      TEST_PASS("Conflicting lines match the issue's list for address 0");
    } else {
      TEST_FAIL("Conflicting lines differ from the issue's list");
      pass = false;
    }
  } else {
    TEST_INFO(
        "Buffer not aligned to 32 KiB: conflicting lines computed from "
        "the physical address");
  }

  std::vector<uint32_t> others;
  for (uint32_t line = kTarget + kLineSize; others.size() < kMaxOthers;
       line += kLineSize) {
    if (SetOf(line) != SetOf(kTarget)) {
      others.push_back(line);
    }
  }

  std::vector<Trial> trials;
  std::vector<Expect> expected;
  std::vector<bool> same_set;
  for (uint32_t n = 0; n <= kMaxOthers; ++n) {
    std::vector<uint32_t> lines = {kTarget};
    lines.insert(lines.end(), conflicts.begin(), conflicts.begin() + n);
    trials.push_back(PointTrial(kTarget, lines));
    expected.push_back(n < kWays ? Expect::kHit : Expect::kMiss);
    same_set.push_back(true);
  }
  for (uint32_t n = 1; n <= kMaxOthers; ++n) {
    std::vector<uint32_t> lines = {kTarget};
    lines.insert(lines.end(), others.begin(), others.begin() + n);
    trials.push_back(PointTrial(kTarget, lines));
    expected.push_back(Expect::kHit);
    same_set.push_back(false);
  }

  const auto runs = RunTrials(Layout::kPoint, trials);
  pass &= Report(
      expected, runs,
      [&](size_t i, std::string& label) {
        const size_t n = trials[i].loads.size() - 1;
        char buf[48];
        snprintf(buf, sizeof(buf), "N=%u lines of %s set",
                 static_cast<unsigned>(n), same_set[i] ? "X's" : "other");
        label = buf;
        LogFields fields = LineFields("x", kTarget);
        fields.Add("n", static_cast<uint32_t>(n));
        fields.Add("same_set", static_cast<bool>(same_set[i]));
        if (n) {
          const uint32_t last = trials[i].loads.back() * kPointStride;
          fields.Add("last_line", Hex32(g_phys + last));
        }
        return fields;
      },
      true);
  return pass;
}

bool TestVertexAttrCacheSetIndex::Test() {
  if (!InitAndLogBuffer()) {
    return false;
  }

  struct Candidate {
    uint32_t x;
    uint32_t y;
    std::string kind;
  };
  std::vector<Candidate> candidates;
  constexpr uint32_t kFirstBit = 5;
  constexpr uint32_t kLastBit = 19;
  for (uint32_t bit = kFirstBit; bit <= kLastBit; ++bit) {
    candidates.push_back({0, 1u << bit, "bit " + std::to_string(bit)});
  }
  for (uint32_t p = kFirstBit; p <= kLastBit; ++p) {
    for (uint32_t q = p + 1; q <= kLastBit; ++q) {
      candidates.push_back(
          {0, (1u << p) | (1u << q),
           "bits " + std::to_string(p) + "+" + std::to_string(q)});
    }
  }

  // Random lines: same set by addition only, by XOR only, by both, and any.
  struct RandomKind {
    const char* name;
    uint32_t count;
    std::function<bool(uint32_t, uint32_t)> accept;
  };
  const RandomKind kinds[] = {
      {"random, add conflict only", 8,
       [](uint32_t x, uint32_t y) {
         return SetOfPhys(x) == SetOfPhys(y) &&
                XorSetOfPhys(x) != XorSetOfPhys(y);
       }},
      {"random, xor conflict only", 8,
       [](uint32_t x, uint32_t y) {
         return SetOfPhys(x) != SetOfPhys(y) &&
                XorSetOfPhys(x) == XorSetOfPhys(y);
       }},
      {"random, both conflict", 8,
       [](uint32_t x, uint32_t y) {
         return SetOfPhys(x) == SetOfPhys(y) &&
                XorSetOfPhys(x) == XorSetOfPhys(y);
       }},
      {"random", 16, [](uint32_t, uint32_t) { return true; }},
  };
  uint32_t rng = 0x27C0FFEE;
  for (const auto& kind : kinds) {
    for (uint32_t found = 0; found < kind.count;) {
      const uint32_t x = RandomLine(rng);
      for (uint32_t attempt = 0; attempt < 4096; ++attempt) {
        const uint32_t y = RandomLine(rng);
        if (y != x && kind.accept(g_phys + x, g_phys + y)) {
          candidates.push_back({x, y, kind.name});
          ++found;
          break;
        }
      }
    }
  }

  std::vector<Trial> trials;
  std::vector<Expect> expected;
  for (const auto& c : candidates) {
    std::vector<uint32_t> lines = {c.x};
    const auto conflicts = SameSetLines(c.x, kWays - 1, c.y);
    lines.insert(lines.end(), conflicts.begin(), conflicts.end());
    lines.push_back(c.y);
    trials.push_back(PointTrial(c.x, lines));
    expected.push_back(SetOf(c.y) == SetOf(c.x) ? Expect::kMiss : Expect::kHit);
  }

  const auto runs = RunTrials(Layout::kPoint, trials);
  return Report(
      expected, runs,
      [&](size_t i, std::string& label) {
        const auto& c = candidates[i];
        char buf[96];
        snprintf(buf, sizeof(buf), "%s: X=0x%05X Y=0x%05X", c.kind.c_str(), c.x,
                 c.y);
        label = buf;
        LogFields fields = LineFields("x", c.x);
        fields.Add("y", Hex32(g_phys + c.y));
        fields.Add("y_set", SetOf(c.y));
        fields.Add("kind", c.kind);
        return fields;
      },
      true);
}

bool TestVertexAttrCacheReplacement::Test() {
  if (!InitAndLogBuffer()) {
    return false;
  }

  constexpr uint32_t kTarget = 0x10000;
  constexpr uint32_t kProbeWord = 7;
  const auto e = SameSetLines(kTarget, kWays);
  const uint32_t lines[] = {kTarget, e[0], e[1], e[2], e[3]};
  static const char* const kNames[] = {"X", "E1", "E2", "E3", "E4"};

  auto word_trial = [](uint32_t probe_line,
                       const std::vector<uint32_t>& loads) {
    return Trial{loads, IndexOf(Layout::kWord, probe_line, kProbeWord), false,
                 probe_line, probe_line + kLineSize};
  };
  const std::vector<uint32_t> fill = {
      IndexOf(Layout::kWord, lines[0]), IndexOf(Layout::kWord, lines[1]),
      IndexOf(Layout::kWord, lines[2]), IndexOf(Layout::kWord, lines[3])};
  // The touch reads X through a word not loaded before.
  std::vector<uint32_t> touched = fill;
  touched.push_back(IndexOf(Layout::kWord, kTarget, 1));
  touched.push_back(IndexOf(Layout::kWord, lines[4]));
  std::vector<uint32_t> untouched = fill;
  untouched.push_back(IndexOf(Layout::kWord, lines[4]));

  std::vector<Trial> trials;
  std::vector<std::string> labels;
  // Reference: without the touch, every policy evicts X.
  trials.push_back(word_trial(kTarget, untouched));
  labels.emplace_back("no touch, probe X");
  for (uint32_t i = 0; i < kWays; ++i) {
    trials.push_back(word_trial(lines[i], touched));
    labels.push_back(std::string("touch X, probe ") + kNames[i]);
  }

  const auto runs = RunTrials(Layout::kWord, trials);
  // Hardware (abaire, two runs at 165ecba): X is evicted without the touch;
  // with it only E1 is.
  const std::vector<Expect> expected = {
      Expect::kMiss, Expect::kHit, Expect::kMiss, Expect::kHit, Expect::kHit};
  const bool pass = Report(
      expected, runs,
      [&](size_t i, std::string& label) {
        label = labels[i];
        LogFields fields = LineFields("probe_line", trials[i].window_begin);
        for (uint32_t k = 0; k < 5; ++k) {
          fields.Add(kNames[k], Hex32(g_phys + lines[k]));
        }
        return fields;
      },
      true);

  for (size_t run = 0; run < runs.size(); ++run) {
    std::string evicted;
    for (uint32_t i = 0; i < kWays; ++i) {
      if (runs[run][i + 1].outcome == Outcome::kMiss) {
        evicted += evicted.empty() ? "" : ",";
        evicted += kNames[i];
      }
    }
    const char* policy = evicted == "X"    ? "FIFO"
                         : evicted == "E1" ? "LRU"
                         : evicted == "E2" ? "tree pseudo-LRU"
                                           : "unexpected";
    TEST_INFO_EX(TestFields("run", static_cast<uint32_t>(run), "evicted",
                            evicted, "policy", policy),
                 "run %u: evicted {%s}: %s", static_cast<unsigned>(run),
                 evicted.c_str(), policy);
  }
  return pass;
}

bool TestVertexAttrCacheLruVsBitPlru::Test() {
  if (!InitAndLogBuffer()) {
    return false;
  }

  constexpr uint32_t kTarget = 0x18000;
  constexpr uint32_t kProbeWord = 7;
  const auto e = SameSetLines(kTarget, kWays);
  const uint32_t lines[] = {kTarget, e[0], e[1], e[2], e[3]};
  static const char* const kNames[] = {"X", "E1", "E2", "E3", "E4"};

  // Load X, E1, E2, E3; touch E2, X, E1 through words not loaded before; load
  // E4.
  std::vector<uint32_t> loads;
  for (uint32_t i = 0; i < kWays; ++i) {
    loads.push_back(IndexOf(Layout::kWord, lines[i]));
  }
  for (uint32_t i : {2u, 0u, 1u}) {
    loads.push_back(IndexOf(Layout::kWord, lines[i], 1));
  }
  loads.push_back(IndexOf(Layout::kWord, lines[4]));

  std::vector<Trial> trials;
  for (uint32_t i = 0; i < kWays; ++i) {
    trials.push_back({loads, IndexOf(Layout::kWord, lines[i], kProbeWord),
                      false, lines[i], lines[i] + kLineSize});
  }

  const auto runs = RunTrials(Layout::kWord, trials);
  const std::vector<Expect> expected(trials.size(), Expect::kNone);
  const bool pass = Report(
      expected, runs,
      [&](size_t i, std::string& label) {
        label = std::string("touch E2, X, E1, probe ") + kNames[i];
        LogFields fields = LineFields("probe_line", trials[i].window_begin);
        for (uint32_t k = 0; k < 5; ++k) {
          fields.Add(kNames[k], Hex32(g_phys + lines[k]));
        }
        return fields;
      },
      true);

  for (size_t run = 0; run < runs.size(); ++run) {
    std::string evicted;
    for (uint32_t i = 0; i < kWays; ++i) {
      if (runs[run][i].outcome == Outcome::kMiss) {
        evicted += evicted.empty() ? "" : ",";
        evicted += kNames[i];
      }
    }
    // Tree pseudo-LRU also evicts E3 here, and FIFO X, but the Replacement
    // Policy test rules both out.
    const char* policy = evicted == "E3"  ? "LRU"
                         : evicted == "X" ? "bit-PLRU (lowest unset way)"
                                          : "unexpected";
    TEST_INFO_EX(TestFields("run", static_cast<uint32_t>(run), "evicted",
                            evicted, "policy", policy),
                 "run %u: evicted {%s}: %s", static_cast<unsigned>(run),
                 evicted.c_str(), policy);
  }
  return pass;
}

bool TestVertexAttrCacheTransformed::Test() {
  if (!InitAndLogBuffer()) {
    return false;
  }

  constexpr uint32_t kTarget = 0x20000;
  const auto conflicts = SameSetLines(kTarget, kWays);
  std::vector<uint32_t> loads = {IndexOf(Layout::kWord, kTarget)};
  for (uint32_t line : conflicts) {
    loads.push_back(IndexOf(Layout::kWord, line));
  }

  const std::vector<Trial> trials = {
      {loads, IndexOf(Layout::kWord, kTarget, 0), false, kTarget,
       kTarget + kLineSize},
      {loads, IndexOf(Layout::kWord, kTarget, 1), false, kTarget,
       kTarget + kLineSize},
  };
  static const char* const kLabels[] = {
      "evicted X, probe the loaded word (empty = transformed vertex reused)",
      "evicted X, probe another word (control, expected miss)",
  };
  // Hardware (abaire, two runs at 165ecba): the loaded word gives an empty
  // cell, the control a miss.
  static constexpr Outcome kExpected[] = {Outcome::kEmpty, Outcome::kMiss};

  const auto runs = RunTrials(Layout::kWord, trials);
  bool pass = true;
  for (size_t i = 0; i < trials.size(); ++i) {
    LogFields fields = LineFields("x", kTarget);
    fields.Add("probe_word", trials[i].probe - IndexOf(Layout::kWord, kTarget));
    fields.Add("expected", OutcomeName(kExpected[i]));
    bool ok = true;
    for (size_t run = 0; run < runs.size(); ++run) {
      AddRunFields(fields, run, runs[run][i]);
      ok &= runs[run][i].outcome == kExpected[i];
    }
    if (ok) {
      TEST_PASS_EX(fields, "%s: %s", kLabels[i], OutcomeName(kExpected[i]));
    } else {
      TEST_FAIL_EX(fields, "%s: %s / %s, expected %s", kLabels[i],
                   OutcomeName(runs[0][i].outcome),
                   OutcomeName(runs[kRuns - 1][i].outcome),
                   OutcomeName(kExpected[i]));
    }
    pass &= ok;
  }
  return pass;
}

namespace {

//! The X line and the four lines of its set that evict it from the attribute
//! cache, as word layout indices, for the transformed vertex tests.
constexpr uint32_t kTransformedTarget = 0x30000;

std::vector<uint32_t> EvictingLoads(uint32_t target) {
  std::vector<uint32_t> loads = {IndexOf(Layout::kWord, target)};
  for (uint32_t line : SameSetLines(target, kWays)) {
    loads.push_back(IndexOf(Layout::kWord, line));
  }
  return loads;
}

//! Logs one measured trial of the transformed vertex tests: empty means the
//! stale transformed vertex was reused, miss that X was fetched again.
void LogTransformedTrial(const char* label, LogFields fields,
                         const std::vector<Results>& runs, size_t i) {
  bool differ = false;
  for (size_t run = 0; run < runs.size(); ++run) {
    AddRunFields(fields, run, runs[run][i]);
    differ |= runs[run][i].outcome != runs[0][i].outcome;
  }
  fields.Add("runs_differ", differ);
  TEST_INFO_EX(fields, "%s: %s / %s%s", label, OutcomeName(runs[0][i].outcome),
               OutcomeName(runs[kRuns - 1][i].outcome),
               differ ? " (runs differ)" : "");
}

//! True if every run of trial `i` gave an empty cell or a miss.
bool EmptyOrMiss(const std::vector<Results>& runs, size_t i) {
  for (const auto& results : runs) {
    if (results[i].outcome != Outcome::kEmpty &&
        results[i].outcome != Outcome::kMiss) {
      return false;
    }
  }
  return true;
}

}  // namespace

bool TestVertexAttrCacheTransformedSize::Test() {
  if (!InitAndLogBuffer()) {
    return false;
  }

  // Extra vertices: the other words of the four evicting lines (already in the
  // attribute cache, so X stays evicted), then words of lines of other sets.
  const std::vector<uint32_t> evicting = EvictingLoads(kTransformedTarget);
  std::vector<uint32_t> extra;
  for (size_t line = 1; line < evicting.size(); ++line) {
    for (uint32_t word = 1; word < kLineSize / kWordStride; ++word) {
      extra.push_back(evicting[line] + word);
    }
  }
  const uint32_t target_set = SetOf(kTransformedTarget);
  for (uint32_t line = kTransformedTarget + kLineSize;
       extra.size() < kTransformedMaxExtra; line += kLineSize) {
    if (SetOf(line) == target_set) {
      continue;
    }
    for (uint32_t word = 0;
         word < kLineSize / kWordStride && extra.size() < kTransformedMaxExtra;
         ++word) {
      extra.push_back(IndexOf(Layout::kWord, line, word));
    }
  }

  std::vector<Trial> trials;
  for (uint32_t k = 0; k <= kTransformedMaxExtra; ++k) {
    std::vector<uint32_t> loads = evicting;
    loads.insert(loads.end(), extra.begin(), extra.begin() + k);
    trials.push_back({loads, evicting[0], false, kTransformedTarget,
                      kTransformedTarget + kLineSize});
  }

  const auto runs = RunTrials(Layout::kWord, trials);
  bool pass = true;
  // The largest distance at which the stale vertex was still reused, and the
  // smallest at which X was fetched again, per run.
  for (size_t run = 0; run < runs.size(); ++run) {
    int last_empty = -1;
    int first_miss = -1;
    for (size_t i = 0; i < trials.size(); ++i) {
      const auto distance = static_cast<int>(trials[i].loads.size() - 1);
      if (runs[run][i].outcome == Outcome::kEmpty) {
        last_empty = distance;
      } else if (runs[run][i].outcome == Outcome::kMiss && first_miss < 0) {
        first_miss = distance;
      }
    }
    TEST_INFO_EX(
        TestFields("run", static_cast<uint32_t>(run), "last_reused_distance",
                   last_empty, "first_refetched_distance", first_miss),
        "run %u: stale vertex last reused with %d distinct vertices "
        "drawn in between, first fetched again with %d",
        static_cast<unsigned>(run), last_empty, first_miss);
  }
  for (size_t i = 0; i < trials.size(); ++i) {
    const auto distance = static_cast<uint32_t>(trials[i].loads.size() - 1);
    char label[64];
    snprintf(label, sizeof(label), "%u distinct vertices in between", distance);
    LogFields fields = LineFields("x", kTransformedTarget);
    fields.Add("distance", distance);
    LogTransformedTrial(label, std::move(fields), runs, i);
    pass &= EmptyOrMiss(runs, i);
  }
  if (!pass) {
    TEST_FAIL("A probe drew the old value or another colour");
  }
  return pass;
}

bool TestVertexAttrCacheTransformedBreak::Test() {
  if (!InitAndLogBuffer()) {
    return false;
  }

  const std::vector<uint32_t> loads = EvictingLoads(kTransformedTarget);
  const std::vector<Trial> trials = {
      {loads, loads[0], false, kTransformedTarget,
       kTransformedTarget + kLineSize},
      {loads, loads[0], true, kTransformedTarget,
       kTransformedTarget + kLineSize},
  };
  static const char* const kLabels[] = {
      "no break before the probe (reference, empty on hardware)",
      "BREAK_VERTEX_BUFFER_CACHE before the probe (miss = it clears the "
      "transformed vertices)",
  };

  const auto runs = RunTrials(Layout::kWord, trials);
  bool pass = true;
  for (size_t i = 0; i < trials.size(); ++i) {
    LogFields fields = LineFields("x", kTransformedTarget);
    fields.Add("break_before_probe", trials[i].break_before_probe);
    LogTransformedTrial(kLabels[i], std::move(fields), runs, i);
    pass &= EmptyOrMiss(runs, i);
  }
  if (!pass) {
    TEST_FAIL("A probe drew the old value or another colour");
  }
  return pass;
}
