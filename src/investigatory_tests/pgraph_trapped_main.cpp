#ifndef XBOX
#error Must be built with nxdk
#endif

#include <iterator>

#include "investigatory_tests/test_pgraph_trapped.h"
#include "test_runner.h"
#include "test_suite.h"

static const char* kDefaultLogPath =
    R"(e:\devkit\nxdk_low_level_nv2a_tests\pgraph_trapped_log.json)";

static constexpr TestCase kTests[] = {
    TestCase::From<TestPgraphTrappedAfterMethods>(),
    TestCase::From<TestPgraphTrappedAfterError>(),
};

int main() {
  TestRunner runner("NV2A PGRAPH Trapped Registers", kDefaultLogPath, kTests,
                    std::size(kTests), nullptr);
  return runner.Run();
}
