#ifndef XBOX
#error Must be built with nxdk
#endif

#include <iterator>

#include "investigatory_tests/test_pgraph_errors.h"
#include "test_runner.h"
#include "test_suite.h"

static const char* kDefaultLogPath =
    R"(e:\devkit\nxdk_low_level_nv2a_tests\pgraph_errors_log.json)";

static constexpr TestCase kTests[] = {
    TestCase::From<TestPgraphTexturePaletteAlignment>(),
    TestCase::From<TestPgraphSurfacePitchAlignment>(),
    TestCase::From<TestPgraphTextureControl1Pitch>(),
    TestCase::From<TestPgraphWriteNothingDraw>(),
    TestCase::From<TestPgraphDrawArraysStartLimit>(),
};

int main() {
  TestRunner runner("NV2A PGRAPH Errors", kDefaultLogPath, kTests,
                    std::size(kTests), nullptr);
  return runner.Run();
}
