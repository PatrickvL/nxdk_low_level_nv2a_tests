#ifndef XBOX
#error Must be built with nxdk
#endif

#include <iterator>

#include "investigatory_tests/test_pfifo_kick_latency.h"
#include "test_runner.h"
#include "test_suite.h"

static const char* kDefaultLogPath =
    R"(e:\devkit\nxdk_low_level_nv2a_tests\pfifo_kick_latency_log.json)";

static constexpr TestCase kTests[] = {
    TestCase::From<TestPfifoKickLatency>(),
};

int main() {
  TestRunner runner("NV2A PFIFO Kick Latency", kDefaultLogPath, kTests,
                    std::size(kTests), nullptr);
  return runner.Run();
}
