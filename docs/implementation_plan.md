# Implementation Plan: Low-Latency Matching Engine & Market Data Replay Laboratory

**Document Version:** 1.0.0  
**Status:** Approved for Phased Execution  

---

## Roadmap Overview

| Phase | Milestone | Primary Deliverable | Acceptance Criteria | Dependencies |
| :---: | :--- | :--- | :--- | :--- |
| **0** | **Architecture & Environment** | Architectural spec, implementation plan, toolchain validation | Documents reviewed, C++20 toolchain verified | None |
| **1** | **Foundation & Build System** | Modern CMake build system, core value types, CI/Sanitizer config | Builds cleanly with `-Wall -Wextra -Wpedantic`, unit test suite executes | Phase 0 |
| **2** | **Reference Order Book** | Baseline OrderBook (`std::map`, `std::list`, `std::unordered_map`), invariant checks | 100% invariant tests pass under sanitizers (ASan/UBSan) | Phase 1 |
| **3** | **Matching Engine Core** | Matching state machine, price-time priority, partial fills, cancel/modify | All matching edge-case tests pass, zero crossed books, zero leaks | Phase 2 |
| **4** | **Replay & Synthetic Generator** | Seeded deterministic event generator and replay engine | Identical event stream reproduces identical state across repeated runs | Phase 3 |
| **5** | **Binary Market Data Protocol** | Packed binary wire encoder/decoder with validation | Round-trip serialization matches; malformed/corrupted payloads safely rejected | Phase 3 |
| **6** | **Baseline Benchmarks** | Google Benchmark suite & latency histogram harness | Measured throughput and p50/p90/p99/p99.9 latency recorded for baseline | Phases 3, 4 |
| **7** | **Performance Optimization** | 3 justified experiments (e.g. pool allocation, intrusive list, flat price levels) | Direct comparative benchmark against baseline with perf/cache analysis | Phase 6 |
| **8** | **Pre-Trade Risk Layer** | Pre-trade risk filter (position limits, max size, price collars) | Risk rejection tests pass; incremental latency overhead measured | Phase 7 |
| **9** | **Advanced Extensions** | SPSC lock-free ring buffer / thread affinity pipeline | Concurrency safety verified with TSan; throughput gains documented | Phase 8 |

---

## Phase Details & Verification Gates

### PHASE 0: Architecture & Toolchain Inspection (Current)
* **Goal:** Inspect environment, document matching rules, design boundaries, storage alternatives, invariants, and implementation plan.
* **Deliverables:**
  * `docs/architecture.md`
  * `docs/implementation_plan.md`
* **Acceptance Criteria:**
  * Verified C++20 compiler (`g++ 15.2.0` on Linux/WSL2), `cmake 4.2.3`, `ninja 1.13.2`.
  * Complete specification of matching semantics, order types, modification priority rules, maker/taker attribution, and formal invariants.
  * Explicit criteria for transitioning between phases.
* **Gate to Proceed to Phase 1:** Review and confirmation of Phase 0 artifacts.

---

### PHASE 1: Foundation, Build System & Core Types
* **Goal:** Establish a robust C++20 CMake build setup with strict compiler flags, sanitizers (ASan/UBSan), core domain types, and GoogleTest infrastructure.
* **Deliverables:**
  * `CMakeLists.txt` (Root and subdirectories)
  * `include/core/types.hpp` (Strong types for `Price`, `Qty`, `OrderId`, `SeqNum`, `InstrumentId`, `Side`, `OrderType`)
  * `include/core/events.hpp` (Event definitions: `OrderAccepted`, `OrderExecuted`, `OrderCancelled`, etc.)
  * Initial unit test executable linking GoogleTest via `FetchContent` or local package.
* **Required Tests:**
  * Type arithmetic tests (overflow prevention, strong type safety, non-floating comparisons).
  * Build verification under both Debug (with ASan/UBSan) and Release (`-O3 -DNDEBUG`).
* **Acceptance Criteria:**
  * Clean build with `-Wall -Wextra -Wpedantic -Werror` (or strict warning flags).
  * 100% of initial unit tests pass.
* **Gate to Proceed to Phase 2:** Foundation compiles and tests pass without sanitizer diagnostics.

---

### PHASE 2: Reference Order Book
* **Goal:** Implement an unoptimized, rigorously verified reference OrderBook supporting price levels, order queues, $O(1)$ order lookup, cancel, and depth queries.
* **Deliverables:**
  * `include/orderbook/order_book.hpp` / `src/orderbook/order_book.cpp`
  * `include/orderbook/order_book_invariants.hpp` (Automated invariant checker)
* **Required Tests:**
  * Order insertion at various price levels.
  * Order cancellation and book depth updating.
  * Invariant verification tests:
    * Positive remaining quantity.
    * Singular queue membership.
    * Exact aggregate level volume agreement.
    * Order ID lookup consistency.
* **Acceptance Criteria:**
  * All unit tests pass under ASan and UBSan.
  * Invariant checker runs cleanly on randomized insertion/cancellation sequences.
* **Gate to Proceed to Phase 3:** Reference book invariants verified under stress sequences.

---

### PHASE 3: Matching Engine Core
* **Goal:** Implement the deterministic matching engine state machine executing limit orders, market orders, cancel-and-replace modifications, and partial fills.
* **Deliverables:**
  * `include/matching/matching_engine.hpp` / `src/matching/matching_engine.cpp`
  * Comprehensive deterministic event emitter.
* **Required Tests:**
  * Price-time FIFO execution ordering at identical price levels.
  * Maker/taker identification and execution price = maker price.
  * Market order immediate fill and sweep across multiple price levels.
  * Immediate cancellation of unfilled market order remainder (never resting).
  * Modify order priority preservation:
    * Quantity reduction preserves time priority.
    * Quantity increase loses priority and re-queues at tail.
    * Price change loses priority and moves to new price level.
  * Duplicate Order ID rejection.
  * Prevention of crossed or locked books.
* **Acceptance Criteria:**
  * 100% test pass rate across exhaustive unit and integration suites.
  * Zero memory leaks under Valgrind/ASan.
* **Gate to Proceed to Phase 4:** Matching engine satisfies all defined exchange semantics.

---

### PHASE 4: Deterministic Replay & Synthetic Workload Generator
* **Goal:** Create a reproducible synthetic market event generator and deterministic replay runner.
* **Deliverables:**
  * `include/replay/workload_generator.hpp` / `src/replay/workload_generator.cpp`
  * `include/replay/replay_engine.hpp` / `src/replay/replay_engine.cpp`
  * Preset market regimes: Balanced two-sided book, flash crash sweep, high cancel ratio (90%+ cancels).
* **Required Tests:**
  * Determinism test: Running generator with seed $S$ twice produces identical event sequences.
  * State identity test: Matching engine replaying stream $E$ twice reaches identical order book states.
* **Acceptance Criteria:**
  * Verifiable determinism across independent process invocations.
* **Gate to Proceed to Phase 5:** Workload generator creates valid reproducible streams without engine rejections.

---

### PHASE 5: Binary Market Data Protocol
* **Goal:** Implement a zero-copy, compact binary wire protocol encoder and decoder with endianness awareness and boundary validation.
* **Deliverables:**
  * `include/protocol/binary_protocol.hpp` / `src/protocol/binary_protocol.cpp`
  * Wire codec test suite.
* **Required Tests:**
  * Round-trip encoding/decoding of all message types.
  * Malformed payload handling: Truncated frames, invalid message lengths, unrecognized message types, payload value bounds.
* **Acceptance Criteria:**
  * Decoder rejects corrupt or truncated buffers with explicit error codes; zero crashes or out-of-bounds reads under ASan.
* **Gate to Proceed to Phase 6:** Wire protocol codec passes fuzz and malformed buffer tests.

---

### PHASE 6: Baseline Performance Benchmarks
* **Goal:** Build the benchmark suite and capture empirical baseline performance for throughput and latency.
* **Deliverables:**
  * `benchmarks/throughput_benchmarks.cpp` (Google Benchmark)
  * `benchmarks/latency_benchmarks.cpp` (TSC / Monotonic histogram harness)
  * `docs/benchmarks/baseline_report.md` (Raw numbers, CPU specs, flags, governor settings)
* **Measured Metrics:**
  * Non-crossing limit order insert throughput (ops/sec)
  * Crossing limit order matching throughput (ops/sec)
  * Order cancellation throughput (ops/sec)
  * End-to-end latency distribution: Min, p50, p90, p95, p99, p99.9, Max.
* **Acceptance Criteria:**
  * Benchmarks run with core pinning, recording complete hardware environment metadata.
  * Output captured and saved as raw benchmark artifacts.
* **Gate to Proceed to Phase 7:** Trustworthy, reproducible baseline established.

---

### PHASE 7: Performance Profiling & Optimization Experiments
* **Goal:** Profile measured bottlenecks and implement at least 3 justified optimization experiments.
* **Deliverables:**
  * Profiling analysis (e.g. `perf record`, cache misses, branch mispredictions).
  * **Experiment 1:** Preallocated order pool (eliminates dynamic heap allocation on order entry).
  * **Experiment 2:** Intrusive doubly-linked order lists (eliminates node indirection and extra pointers).
  * **Experiment 3:** Flat dense price levels or cached best bid/ask pointers (eliminates tree traversal overhead).
  * `docs/benchmarks/optimization_experiments.md` documenting hypothesis, baseline, change, delta, and verdict.
* **Acceptance Criteria:**
  * Each experiment measured under identical benchmark configurations.
  * Any optimization kept must preserve 100% of correctness tests and invariants.
* **Gate to Proceed to Phase 8:** Measurable performance improvements validated with statistical evidence.

---

### PHASE 8: Pre-Trade Risk Layer
* **Goal:** Implement an independent, low-overhead pre-trade risk filter.
* **Deliverables:**
  * `include/risk/risk_manager.hpp` / `src/risk/risk_manager.cpp`
  * Configurable risk limits: Max order qty, max order notional, price collar percentage, position limits.
* **Required Tests:**
  * Orders exceeding risk thresholds rejected immediately before entering matching engine.
  * Valid orders passed through transparently.
  * Comparative benchmark measuring latency overhead added by risk evaluation.
* **Acceptance Criteria:**
  * Clean isolation: Matching engine runs with or without risk layer with zero architectural coupling.
* **Gate to Proceed to Phase 9:** Risk layer verified and overhead measured.

---

### PHASE 9: Advanced Concurrency & Pipeline Extensions (Optional)
* **Goal:** Investigate concurrent producer/consumer event pipelines using single-producer single-consumer (SPSC) lock-free ring buffers.
* **Deliverables:**
  * `include/concurrency/spsc_ring_buffer.hpp`
  * Pipelined replay-to-engine test harness.
* **Acceptance Criteria:**
  * Zero data races verified under ThreadSanitizer (TSan).
  * Measured comparison against single-threaded userspace baseline.
