#ifndef XBOX
#error Must be built with nxdk
#endif

#include <iterator>

#include "investigatory_tests/test_pfifo_cache0.h"
#include "test_runner.h"
#include "test_suite.h"

static const char* kDefaultLogPath =
    R"(e:\devkit\nxdk_low_level_nv2a_tests\pfifo_cache0_log.json)";

static constexpr TestCase kTests[] = {
    TestCase::From<TestPfifoCache0Registers>(),
    TestCase::From<TestPfifoCache0Inject>(),
    TestCase::From<TestPfifoCache0InjectWithCache1Pending>(),
    TestCase::From<TestPfifoCache0Cache1Priority>(),
    // Last: they switch the channel to PIO mode and back.
    TestCase::From<TestPfifoPioRouting>(),
    TestCase::From<TestPfifoPioRoutingCache0>(),
};

int main() {
  TestRunner runner("NV2A PFIFO CACHE0", kDefaultLogPath, kTests,
                    std::size(kTests), nullptr);
  return runner.Run();
}
