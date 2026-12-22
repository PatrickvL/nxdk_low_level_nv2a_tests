#ifndef XBOX
#error Must be built with nxdk
#endif

#include <iterator>

#include "investigatory_tests/test_pfifo_pusher_subroutines.h"
#include "test_runner.h"
#include "test_suite.h"

static const char* kDefaultLogPath =
    R"(e:\devkit\nxdk_low_level_nv2a_tests\pfifo_pusher_subroutines_log.json)";

static constexpr TestCase kTests[] = {
    TestCase::From<TestPfifoPusherReturnWithoutCall>(),
    TestCase::From<TestPfifoPusherCallWhileActive>(),
    TestCase::From<TestPfifoPusherSubroutineOffsetMask>(),
};

int main() {
  TestRunner runner("NV2A PFIFO Pusher Subroutines", kDefaultLogPath, kTests,
                    std::size(kTests), nullptr);
  return runner.Run();
}
