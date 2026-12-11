#ifndef XBOX
#error Must be built with nxdk
#endif

#include <iterator>

#include "pfifo_tests/test_pfifo_cache1_depth.h"
#include "pfifo_tests/test_pfifo_cache1_status_flags.h"
#include "pfifo_tests/test_pfifo_pusher_errors.h"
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
    TestCase::From<TestPfifoPusherReservedCommand>(),
    TestCase::From<TestPfifoPusherReturnWithoutCall>(),
    TestCase::From<TestPfifoPusherCallWhileActive>(),
    TestCase::From<TestPfifoPusherShadowRegisters>(),
    // Last: an emulator that does not let the guest clear a DMA fault keeps
    // PFIFO wedged afterwards.
    TestCase::From<TestPfifoPusherDmaLimit>(),
};

int main() {
  TestRunner runner("NV2A PFIFO", kDefaultLogPath, kTests, std::size(kTests),
                    nullptr);
  return runner.Run();
}
