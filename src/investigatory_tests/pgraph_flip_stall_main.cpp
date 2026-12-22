#ifndef XBOX
#error Must be built with nxdk
#endif

#include <iterator>

#include "investigatory_tests/test_pgraph_flip_stall.h"
#include "test_runner.h"
#include "test_suite.h"

static const char* kDefaultLogPath =
    R"(e:\devkit\nxdk_low_level_nv2a_tests\pgraph_flip_stall_log.json)";

static constexpr TestCase kTests[] = {
    TestCase::From<TestPgraphFlipStall>(),
};

int main() {
  TestRunner runner("NV2A PGRAPH Flip Stall", kDefaultLogPath, kTests,
                    std::size(kTests), nullptr);
  return runner.Run();
}
