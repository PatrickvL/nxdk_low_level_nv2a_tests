#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_VERTEX_THROUGHPUT_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_VERTEX_THROUGHPUT_H

//! Measures the time PGRAPH takes per vertex when the vertex stage dominates.
//!
//! Every triangle is degenerate: all vertices share one position, so setup
//! rejects it with zero area and no fragment is produced, while every vertex
//! is still fetched and transformed. Vertices come from a float3 position
//! array in contiguous memory, drawn with non-incrementing DRAW_ARRAYS words
//! of 256 vertices each. Consecutive words take distinct start indices (the
//! array holds 65536 vertices and is wrapped), so no vertex index repeats
//! within 256 words.
//!
//! Cases: fixed function and a one-instruction vertex program (mov oPos,
//! iPos), each as a triangle list (one triangle per 3 vertices) and as a
//! triangle strip (one triangle per vertex). If the per-vertex cost is the
//! same for both primitive types, triangle setup is not the bottleneck.
//!
//! For each case and each vertex count (3072 to 196608), the batch is written
//! to an idle pushbuffer; PTIMER and the TSC are read right before the kick
//! (pb_end()) and again once DMA_GET == DMA_PUT, CACHE1 is empty, the pusher
//! is idle and NV_PGRAPH_STATUS reads 0. The minimum of kRepeats runs is
//! taken, and a least-squares line over the counts gives the slope (ns per
//! vertex) and the intercept (kick latency, polling and per-batch cost).
//!
//! This is a measurement: it passes when every batch finishes before the
//! timeout. Hardware values have not been collected yet.
//!
//! Validates that:
//! 1. Every batch of degenerate triangles is consumed and PGRAPH goes idle
//!    without further CPU action.
struct TestPgraphVertexThroughput {
  static constexpr const char* Name() { return "PGRAPH Vertex Throughput"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_TEST_PGRAPH_VERTEX_THROUGHPUT_H
