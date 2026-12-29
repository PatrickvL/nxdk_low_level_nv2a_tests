#ifndef XBOX
#error Must be built with nxdk
#endif

#include <iterator>

#include "pgraph_ctx_switch_tests/test_pgraph_ctx_control.h"
#include "pgraph_ctx_switch_tests/test_pgraph_ctx_vsh_constants.h"
#include "test_runner.h"
#include "test_suite.h"

static const char* kDefaultLogPath =
    R"(e:\devkit\nxdk_low_level_nv2a_tests\pgraph_ctx_switch_log.json)";

//! The context registers are read before any test changes the context; the
//! context switch interrupt runs last.
static constexpr TestCase kTests[] = {
    TestCase::From<TestPgraphCtxControlAfterLoad>(),
    TestCase::From<TestPgraphCtxVshConstants>(),
    TestCase::From<TestPgraphCtxImageWord0>(),
    TestCase::From<TestPgraphCtxSwitchInterrupt>(),
};

int main() {
  TestRunner runner("PGRAPH_CTX_SWITCH", kDefaultLogPath, kTests,
                    std::size(kTests));
  return runner.Run();
}
