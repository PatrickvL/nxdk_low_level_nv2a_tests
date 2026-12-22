#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_PGRAPH_ERROR_COMMON_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_PGRAPH_ERROR_COMMON_H

#include <cstdint>

//! NV_PGRAPH_INTR_EN bit 20 (ERROR), which pbkit does not name.
static constexpr uint32_t kPgraphIntrEnError = 0x00100000;
//! NV_PGRAPH_SURFACE: the flip counters WRITE_3D (22:20), READ_3D (26:24) and
//! MODULO_3D (30:28).
static constexpr uint32_t kPgraphSurface = 0x00400710;
//! NV_PGRAPH_DEBUG_7; bit 11 makes a draw that writes neither colour nor
//! zeta raise an error (nxdk_pgraph_tests clears it around such draws).
static constexpr uint32_t kPgraphDebug7 = 0x00400880;
static constexpr uint32_t kDebug7SurfaceWriteCheck = 0x00000800;

struct PgraphError {
  uint32_t nsource;
  uint32_t trapped_addr;
  uint32_t trapped_data;
};

//! What PGRAPH did with a batch, recorded by RunPgraphBatch(). `intr` to
//! `trapped_data` describe the first error, and are stale if none was raised.
struct PgraphRun {
  bool started;  //!< PFIFO idled and the batch was submitted.
  bool raised;   //!< NV_PGRAPH_INTR ERROR became pending.
  bool idle;     //!< PFIFO drained and PGRAPH went idle without an error.
  uint32_t intr;
  uint32_t nsource;
  uint32_t trapped_addr;  //!< NV_PGRAPH_TRAPPED_ADDR (method in bits 12:0).
  uint32_t trapped_data;
  uint32_t error_count;   //!< Errors raised until the batch drained.
  PgraphError errors[4];  //!< The first errors, in order.
  bool recovered;  //!< PFIFO and PGRAPH went idle once errors were cleared.
};

//! The trapped method of a run.
static inline uint32_t TrappedMethod(const PgraphRun& r) {
  return r.trapped_addr & 0x1FFC;
}

//! Masks the PGRAPH error interrupt (so pbkit does not halt on it), runs
//! `push()`, which submits methods through PBKitPlusPlus::Pushbuffer, and
//! waits until PGRAPH raised an error or went idle. The error is recorded and
//! cleared, and PGRAPH's FIFO access is enabled again. A rejected method can
//! make later ones fail too, so this repeats until the whole batch drained;
//! only then is the interrupt unmasked. No logging happens inside.
//!
//! Returns `r->recovered`. If it is false the interrupt may still be masked
//! and the pushbuffer stuck: the test must return without pushing anything.
//! `r->started` is unset if PFIFO did not idle first.
bool RunPgraphBatch(void (*push)(const void* ctx), const void* ctx,
                    PgraphRun* r);

template <typename Push>
bool RunPgraphBatch(const Push& push, PgraphRun* r) {
  return RunPgraphBatch([](const void* c) { (*static_cast<const Push*>(c))(); },
                        &push, r);
}

//! Logs a run with `label` as one event, plus one for each further recorded
//! error.
void LogPgraphRun(const char* label, const PgraphRun& r);

//! Fails if PFIFO did not idle before the batch, or PFIFO and PGRAPH did not
//! go idle after it.
bool CheckPgraphRecovered(const char* label, const PgraphRun& r);

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_INVESTIGATORY_TESTS_PGRAPH_ERROR_COMMON_H
