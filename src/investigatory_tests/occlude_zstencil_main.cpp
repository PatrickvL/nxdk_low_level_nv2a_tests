#ifndef XBOX
#error Must be built with nxdk
#endif

#include <iterator>

#include "investigatory_tests/test_occlude_zstencil.h"
#include "test_runner.h"
#include "test_suite.h"

static const char* kDefaultLogPath =
    R"(e:\devkit\nxdk_low_level_nv2a_tests\occlude_zstencil_log.json)";

static constexpr TestCase kTests[] = {
    TestCase::From<TestOccludeZStencilRegister>(),
    TestCase::From<TestOccludeZStencilPixels>(),
    TestCase::From<TestOccludeZStencilRejectTiming>(),
};

int main() {
  TestRunner runner("NV2A OCCLUDE_ZSTENCIL_EN", kDefaultLogPath, kTests,
                    std::size(kTests), nullptr);
  return runner.Run();
}
