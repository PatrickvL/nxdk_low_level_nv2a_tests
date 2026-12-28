#ifndef XBOX
#error Must be built with nxdk
#endif

#include <iterator>

#include "investigatory_tests/test_pmc_reset.h"
#include "test_runner.h"
#include "test_suite.h"

static const char* kDefaultLogPath =
    R"(e:\devkit\nxdk_low_level_nv2a_tests\pmc_reset_log.json)";

//! The PGRAPH reset runs last: its restore is the less certain one.
static constexpr TestCase kTests[] = {
    TestCase::From<TestPmcPfifoReset>(),
    TestCase::From<TestPmcPgraphReset>(),
};

int main() {
  TestRunner runner("NV2A PMC Reset", kDefaultLogPath, kTests,
                    std::size(kTests), nullptr);
  return runner.Run();
}
