#ifndef NXDK_LOW_LEVEL_NV2A_TESTS_TEST_VERTEX_ATTR_CACHE_H
#define NXDK_LOW_LEVEL_NV2A_TESTS_TEST_VERTEX_ATTR_CACHE_H

//! Characterizes the vertex attribute cache: the data that indexed draws reuse
//! from earlier draws until NV097_BREAK_VERTEX_BUFFER_CACHE. Implements the
//! plan in https://github.com/abaire/nxdk_low_level_nv2a_tests/issues/27.
//!
//! Every test is a list of trials, each asking one question: after loading a
//! sequence of lines, is line X still cached? A trial sets the array state,
//! emits NV097_BREAK_VERTEX_BUFFER_CACHE, draws the load sequence as points,
//! waits for PGRAPH to go idle, rewrites X in memory, flushes the
//! write-combine buffers, draws one probe index from X and reads its
//! framebuffer cell back. The old value means the probe hit the cache, the new
//! value that X was fetched again; anything else is an error. Element methods
//! are pushed directly, so nothing emits a break of its own. Every trial list
//! runs twice; a difference between the runs means random replacement or a
//! race.
//!
//! The vertex buffer is 1 MiB of contiguous memory aligned to 1 MiB. The set
//! index model is the one in the issue, taken over the physical address:
//! (addr[9:5] + addr[14:10] + addr[19:15]) mod 32, 4 ways of 32 byte lines.
//!
//! Two layouts are used:
//! - Point: v0 = (x, y, value, 1) with a 16 byte stride, so each 32 byte line
//!   holds indices 2k and 2k + 1. Loads use 2k and sit off screen; the probe
//!   uses 2k + 1, the only vertex placed in the trial's cell.
//! - Word: v0 = one float with a 4 byte stride (8 indices per line). The point
//!   lands in the trial's cell (from constants) if the value is positive and
//!   off screen if it is negative. Loaded words hold a negative value, so a
//!   line can be loaded and later probed through indices never drawn before.

//! Controls: with a break right before the probe X must miss; with no other
//! loads after X it must hit. Point layout.
struct TestVertexAttrCacheControls {
  static constexpr const char* Name() { return "Vertex Attr Cache Controls"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! Experiment 1, line size. Word layout over a 256 byte window: load the word
//! at offset a, rewrite the window, probe the word at offset b, for every a in
//! the first 64 bytes and every other b in the window. Expected: a hit exactly
//! when both are in the same 32 byte line.
struct TestVertexAttrCacheLineSize {
  static constexpr const char* Name() { return "Vertex Attr Cache Line Size"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! Experiment 2, associativity. Load X, then N lines of X's set, N = 0 to 8.
//! Expected: a hit up to N = 3, a miss from N = 4. N lines of other sets must
//! always hit. Point layout.
struct TestVertexAttrCacheAssociativity {
  static constexpr const char* Name() {
    return "Vertex Attr Cache Associativity";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! Experiment 3, set index. Load X, three lines of X's set, then a candidate
//! line Y, and probe X: X is evicted exactly when the model puts Y in X's set.
//! Candidates: each address bit 5 to 19 alone, every pair of those bits, and
//! random lines, half of them chosen where addition and XOR of the address
//! fields disagree. Point layout.
struct TestVertexAttrCacheSetIndex {
  static constexpr const char* Name() { return "Vertex Attr Cache Set Index"; }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! Experiment 5, replacement policy (measured, not asserted). Load X, E1, E2,
//! E3 of one set, touch X, load E4, and probe one of X, E1, E2, E3 per trial.
//! X evicted: FIFO; E1: LRU; E2: tree pseudo-LRU; a difference between the
//! runs: random. Word layout, so the touch and the probe use indices of X that
//! were never drawn before.
struct TestVertexAttrCacheReplacement {
  static constexpr const char* Name() {
    return "Vertex Attr Cache Replacement Policy";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

//! Experiment 7, transformed vertex cache (measured, not asserted). Load X
//! through word w, evict its line with four lines of its set, rewrite X and
//! draw w again. The attribute cache must miss, so anything but the new value
//! comes from a cache of transformed vertices (the stale vertex was loaded off
//! screen, so it shows as an empty cell). The control probes another word of
//! X, which must read the new value. Word layout.
struct TestVertexAttrCacheTransformed {
  static constexpr const char* Name() {
    return "Vertex Attr Cache Transformed Vertices";
  }
  static constexpr const char* Source() { return __FILE__; }
  static bool Test();
};

#endif  // NXDK_LOW_LEVEL_NV2A_TESTS_TEST_VERTEX_ATTR_CACHE_H
