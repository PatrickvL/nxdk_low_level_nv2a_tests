#ifndef XBOX
#error Must be built with nxdk
#endif

#include <iterator>

#include "pfifo_tests/test_pfifo_cache1_depth.h"
#include "pfifo_tests/test_pfifo_cache1_status_flags.h"
#include "test_runner.h"
#include "test_suite.h"

static const char* kDefaultLogPath =
    R"(e:\devkit\nxdk_low_level_nv2a_tests\pfifo_log.json)";

static constexpr TestCase kTests[] = {
    TestCase::From<TestPfifoCache1Depth>(),
    TestCase::From<TestPfifoCache1DepthStart08>(),
    TestCase::From<TestPfifoCache1DepthStart1C>(),
    TestCase::From<TestPfifoCache1DepthStart24>(),
    TestCase::From<TestPfifoCache1StatusFlags>(),
};

int main() {
  TestRunner runner("NV2A PFIFO", kDefaultLogPath, kTests, std::size(kTests),
                    nullptr);
  return runner.Run();
}
