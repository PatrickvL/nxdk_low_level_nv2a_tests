#ifndef XBOX
#error Must be built with nxdk
#endif

#include <iterator>

#include "investigatory_tests/test_pgraph_write_nothing.h"
#include "test_runner.h"
#include "test_suite.h"

static const char* kDefaultLogPath =
    R"(e:\devkit\nxdk_low_level_nv2a_tests\pgraph_write_nothing_log.json)";

// Only this test: it may hang PGRAPH, and parks the CPU when it does.
static constexpr TestCase kTests[] = {
    TestCase::From<TestPgraphWriteNothingDraw>(),
};

int main() {
  TestRunner runner("NV2A PGRAPH Write Nothing", kDefaultLogPath, kTests,
                    std::size(kTests), nullptr);
  return runner.Run();
}
