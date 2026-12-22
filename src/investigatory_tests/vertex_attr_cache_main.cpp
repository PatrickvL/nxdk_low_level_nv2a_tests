#ifndef XBOX
#error Must be built with nxdk
#endif

#include <iterator>

#include "investigatory_tests/test_vertex_attr_cache.h"
#include "test_runner.h"
#include "test_suite.h"

static const char* kDefaultLogPath =
    R"(e:\devkit\nxdk_low_level_nv2a_tests\vertex_attr_cache_log.json)";

static constexpr TestCase kTests[] = {
    TestCase::From<TestVertexAttrCacheControls>(),
    TestCase::From<TestVertexAttrCacheLineSize>(),
    TestCase::From<TestVertexAttrCacheAssociativity>(),
    TestCase::From<TestVertexAttrCacheSetIndex>(),
    TestCase::From<TestVertexAttrCacheReplacement>(),
    TestCase::From<TestVertexAttrCacheLruVsBitPlru>(),
    TestCase::From<TestVertexAttrCacheTransformed>(),
    TestCase::From<TestVertexAttrCacheTransformedSize>(),
    TestCase::From<TestVertexAttrCacheTransformedBreak>(),
};

int main() {
  TestRunner runner("NV2A Vertex Attribute Cache", kDefaultLogPath, kTests,
                    std::size(kTests));
  return runner.Run();
}
