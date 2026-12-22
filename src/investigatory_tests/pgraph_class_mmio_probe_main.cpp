#ifndef XBOX
#error Must be built with nxdk
#endif

#include <iterator>

#include "investigatory_tests/test_pgraph_class_mmio_probe.h"
#include "test_runner.h"
#include "test_suite.h"

static const char* kDefaultLogPath =
    R"(e:\devkit\nxdk_low_level_nv2a_tests\pgraph_class_mmio_probe_log.json)";

static constexpr TestCase kTests[] = {
    TestCase::From<TestPgraphClassMmioReadSweep>(),
    TestCase::From<TestPgraphClassMmioWriteSweep>(),
    TestCase::From<TestPgraphClassMmioWriteSweepPio>(),
};

int main() {
  TestRunner runner("NV2A PGRAPH class MMIO probe", kDefaultLogPath, kTests,
                    std::size(kTests), nullptr);
  return runner.Run();
}
