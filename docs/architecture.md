# Architecture Specification: Low-Latency Matching Engine & Market Data Replay Laboratory

**Document Version:** 1.0.0  
**Target Environment:** Linux (x86_64), C++20, GCC 15+ / Clang 19+, CMake 3.28+  
**Design Status:** Approved for Implementation (Phase 0)

---

## 1. Executive Summary & Design Philosophy

The **Low-Latency Matching Engine and Market Data Replay Laboratory** is a deterministic, userspace electronic trading engine designed to demonstrate modern C++20 systems programming, mechanical sympathy, deterministic execution, and quantitative performance engineering.

### Core Principles
1. **Separation of Concerns:** Business logic (matching rules) is strictly decoupled from storage implementations, binary protocol codecs, market data generators, and benchmarking harnesses.
2. **Determinism as a First-Class Invariant:** Order execution, event sequence numbers, and book state transitions are purely functional transformations of incoming commands. Given an identical sequence of inputs, the engine produces byte-for-byte identical state and event streams regardless of thread scheduling, wall-clock jitter, or hardware platform.
3. **No Speculative Optimization:** Optimizations (such as custom memory pools, cache-line padding, intrusive structures, and branch hints) are introduced only after establishing a verified baseline, capturing profiling evidence (via `perf`, cache miss analysis, and instruction-level analysis), and measuring reproducible differential benchmarks.
4. **Zero Heap Allocation on Critical Path (Post-Warmup Target):** While the reference baseline may utilize standard containers (`std::map`, `std::list`, `std::unordered_map`), the architectural boundary is designed to allow drop-in transition to statically preallocated, pool-backed, cache-local structures without altering matching logic.
5. **No Floating-Point Operations:** Prices and quantities are represented strictly as integral ticks and atomic lots.

---

## 2. Market & Matching Semantics Specification

### 2.1 Types & Value Representation
* **Price:** Strongly-typed 64-bit signed integer (`Price` / `PriceTicks`). Represents price in discrete exchange tick intervals (e.g., tick size of 1 cent or 1/10th cent). Floating-point arithmetic is prohibited across all matching and ordering paths.
* **Quantity:** Strongly-typed 64-bit unsigned integer (`Qty` / `QuantityLots`). Represents the number of discrete shares or contracts.
* **OrderId:** Strongly-typed 64-bit unsigned integer (`OrderId`). Monotonically increasing or client-assigned unique 64-bit token. Duplicate active order IDs are rejected.
* **SequenceNumber:** Strongly-typed 64-bit unsigned integer (`SeqNum`). Strict monotonically increasing integer assigned to each output event emitted by the matching engine.
* **InstrumentId:** Strongly-typed 32-bit/64-bit identifier (`InstrumentId`). Book instances are isolated per instrument, preventing global shared state or singletons.
* **Side:** Strongly-typed `enum class Side : uint8_t { Buy = 1, Sell = 2 };`
* **OrderType:** Strongly-typed `enum class OrderType : uint8_t { Limit = 1, Market = 2 };`
* **TimeInForce:** Initially `GoodTilCancel` (GTC) for resting limit orders and `ImmediateOrCancel` (IOC) for market orders.

### 2.2 Matching Engine Commands & Semantics

The engine accepts discrete command envelopes:
1. **New Order (Limit):**
   * Validated for positive price and positive quantity.
   * Crosses against opposing resting orders in strict price-time priority.
   * If opposing book has eligible orders (Bid $\ge$ Ask), matches are generated at the **resting order's price (Maker price)**.
   * Unmatched remaining quantity is inserted onto the book at the specified price level as a resting order with a timestamp/sequence marker establishing its priority.
2. **New Order (Market):**
   * Validated for positive quantity.
   * Aggressively sweeps opposing resting orders across price levels in order of best price and FIFO time priority.
   * Execution price for each fill is the resting order's price.
   * **Unmatched Remainder Rule:** Any remaining quantity that cannot be immediately filled (e.g., opposing book is exhausted or empty) is **immediately cancelled**. Market orders never rest on the book.
3. **Cancel Order:**
   * Validated against order ID lookup.
   * If the order is active and resting on the book, it is removed immediately from its price level and order index.
   * Generates an `OrderCancelled` event.
   * If order ID is not found or already filled/cancelled, generates an `OrderRejected` event with reason `OrderNotFound`.
4. **Modify / Replace Order:**
   * Allows changing price or quantity of an active resting order.
   * **Priority Preservation Rule:**
     * If the price remains unchanged and the new quantity is **strictly less than** the current remaining quantity, the quantity is reduced in-place, and the order **retains its original time priority**.
     * If the price is changed, OR if the quantity is **increased**, the operation forfeits time priority. It is processed as an atomic cancel-and-reinsert (placed at the tail of the corresponding price level queue).
   * If the modified price crosses the opposite side of the book, the order transitions to an aggressive order and executes against resting liquidity.

### 2.3 Maker vs. Taker Attribution & Execution Pricing
* **Taker:** The incoming active order that triggered the match.
* **Maker:** The passive resting order that was already resident on the book.
* **Execution Price:** Always determined by the **Maker's limit price**. The incoming taker takes liquidity at the price already committed to by the resting order.
* **Partial Execution:** If the taker quantity is less than the maker quantity, the maker order remains resting with its remaining quantity decremented; priority is preserved. If taker quantity exceeds maker quantity, the maker order is fully filled and dequeued, and the taker continues matching against subsequent resting orders.

---

## 3. Order Book Architecture & Data Structure Alternatives

The order book must support three core operations:
1. **Insert/Cross Order:** Fast lookup/traversal of best prices and insertion of resting orders.
2. **Cancel/Modify Order:** $O(1)$ or near $O(1)$ retrieval and removal of a resting order given its `OrderId`.
3. **Match Iteration:** Cache-efficient sequential iteration through orders at the best price level.

### 3.1 Data Structure Evaluation

| Architecture Design | Best Price Lookup | Order Insertion | Order Cancellation | Memory Locality / Cache Behavior | Allocation Overhead | Implementation Complexity | Workload Suitability |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **Option A: Reference Model**<br>`std::map<Price, std::list<Order>>` + `std::unordered_map<OrderId, ...>` | $O(1)$ (dereferencing `begin()` / `rbegin()`) | $O(\log L)$ (tree lookup) + node allocation | $O(1)$ average hash lookup + $O(1)$ `list::erase` | **Poor:** Node-based allocations (Red-Black tree nodes + doubly-linked list nodes) scatter memory across heap. High pointer chasing. | High: Dynamic heap allocation on every new order and price level creation. | Low: Clean, robust, well-defined standard library semantics. Ideal reference baseline. | Low-throughput or sparse prices; reference and correctness verification. |
| **Option B: Flat Dense Price Array with Intrusive Queues**<br>Preallocated price array / direct index + intrusive list | $O(1)$ direct array index via `price - min_price` or cached best bid/ask pointer | $O(1)$ direct index + $O(1)$ tail enqueue into intrusive node | $O(1)$ direct order table index + $O(1)$ intrusive unlinking | **Excellent:** Contiguous price level array; order objects stored in preallocated contiguous pool. High L1/L2 data cache hit rate. | Zero heap allocation during execution after startup warmup. | Medium-High: Requires managing price bounds, ring buffer or fixed tick offsets, and intrusive pointer safety. | High-frequency trading, dense price ranges (e.g., US equities, liquid index futures). |
| **Option C: Radix Tree / Flat B-Tree + Preallocated Memory Pool** | $O(1)$ cached top-of-book, $O(k)$ or $O(\log_B L)$ traversal | $O(k)$ / $O(\log_B L)$ branch traversal | $O(1)$ pool index lookup + unlinking | **Very Good:** Dense cache-line packing in B-tree nodes; pool-backed order objects avoid fragmentation. | Zero runtime allocation once pool is warm. | High: Complex balancing, node splitting, and custom memory management. | Extremely wide price ranges with sparse order distribution (e.g., crypto, illiquid options). |

### 3.2 Architectural Decision: Two-Tier Storage Abstraction
To adhere strictly to the engineering rules (establish baseline before optimizing, measure rather than guess):
1. **Phase 2 Baseline:** Implement **Option A** (`std::map` + `std::list` + `std::unordered_map`) behind a clean, generic `OrderBook` storage interface. This establishes an incontrovertible correctness baseline and allows rapid invariant verification and fuzz testing.
2. **Phase 7 Optimization Candidate:** Implement **Option B** (Statically pooled order storage with intrusive doubly-linked lists and flat/cached price levels).
3. The matching engine interacts with the book through abstract storage concepts (or template policy), enabling head-to-head benchmarking of identical workloads on the same engine.

---

## 4. Book Invariants & Formal Assertions

The engine enforces the following invariants at the end of every state transition:

1. **Strict Positive Quantity:** Every resting order has remaining quantity $Q > 0$.
2. **Singular Membership:** Every resting order belongs to exactly one price level queue on either the Bid side or the Ask side.
3. **Index Consistency:** The order-ID lookup index contains an entry for every resting order, and points to the exact price level and position where the order is queued.
4. **Time Priority Order:** For any price level, if order $A$ was queued before order $B$, order $A$ must precede order $B$ in matching sequence.
5. **Aggregate Volume Agreement:** For every price level, the recorded aggregate volume equals the exact sum of remaining quantities of all resting orders at that level:
   $$\text{LevelVolume}(P) = \sum_{i \in \text{Orders}(P)} Q_i$$
6. **No Phantom Orders:** Orders marked as filled or cancelled cannot exist in either price levels or the order index.
7. **No Locked or Crossed Book:** At the conclusion of any matching transaction, $\text{BestBid} < \text{BestAsk}$. A state where $\text{BestBid} \ge \text{BestAsk}$ is illegal.
8. **Conservative Fill Accounting:** For every execution event emitted:
   $$\Delta \text{TakerQty} = \Delta \text{MakerQty} = \text{FillQty}$$
9. **Execution Price Invariant:** All trade prices must equal the resting order's price, never the taker's submitted limit price:
   $$\text{TradePrice} = \text{MakerPrice}$$
   For a buy market/limit order against resting asks, $\text{TradePrice} \le \text{TakerLimitPrice}$.

---

## 5. System Boundary & Component Decomposition

```
+----------------------------------------------------------------------------------+
|                                 APPLICATION LAYER                                |
|                                                                                  |
|   +--------------------------+                 +-----------------------------+   |
|   | Deterministic Workload   |                 | Binary Protocol Source      |   |
|   | Generator (PRNG / Scenarios)|              | (Raw Byte Stream Decoder)   |   |
|   +------------+-------------+                 +--------------+--------------+   |
+----------------|----------------------------------------------|------------------+
                 |                                              |
                 v                                              v
+----------------------------------------------------------------------------------+
|                            GATEWAY & PRE-TRADE RISK                              |
|                                                                                  |
|   +--------------------------------------------------------------------------+   |
|   | Pre-Trade Risk Checks (Notional, Max Qty, Price Collars, Instrument)     |   |
|   +------------------------------------+-------------------------------------+   |
+----------------------------------------|-----------------------------------------+
                                         | Normalized Command Envelopes
                                         v
+----------------------------------------------------------------------------------+
|                            MATCHING ENGINE CORE                                  |
|                                                                                  |
|   +--------------------------------------------------------------------------+   |
|   | Matching State Machine (Price-Time Priority, Fill Attribution, Sequencing)|  |
|   +------------------------------------+-------------------------------------+   |
|                                        | Read / Mutate
|                                        v
|   +--------------------------------------------------------------------------+   |
|   | Order Book Storage Engine                                                |   |
|   | [ Baseline: std::map + std::list | Optimized: Intrusive Pooled Book ]    |   |
|   +------------------------------------+-------------------------------------+   |
|                                        | Emits Events
|                                        v
|   +--------------------------------------------------------------------------+   |
|   | Event Dispatcher (Deterministic Sequence Allocation, Execution Reports)  |   |
|   +------------------------------------+-------------------------------------+   |
+----------------------------------------|-----------------------------------------+
                                         |
                                         v
+----------------------------------------------------------------------------------+
|                            OUTPUT CONSUMERS & BENCHMARKS                         |
|                                                                                  |
|   +---------------------------+  +----------------------+  +-----------------+   |
|   | Binary Protocol Encoder   |  | Invariant & Property |  | Latency & Perf  |   |
|   | (Serialized Wire Format)  |  | Verification Monitor |  | Benchmark Rig   |   |
|   +---------------------------+  +----------------------+  +-----------------+   |
+----------------------------------------------------------------------------------+
```

---

## 6. Binary Market Data Protocol Specification

The market data wire protocol uses a fixed-header, compact, binary representation. All multi-byte integer fields are encoded in **Network Byte Order (Big Endian)** or explicit little-endian with documented architecture parity.

### 6.1 Common Message Header (8 Bytes)
```
 0                   1                   2                   3
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|    Version    |  MessageType  |         MessageLength         |
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|                       SequenceNumber (Upper 32)               |
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|                       SequenceNumber (Lower 32)               |
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
```
* `Version` (`uint8_t`): Protocol version (e.g., `0x01`).
* `MessageType` (`uint8_t`): Identifies message payload type.
* `MessageLength` (`uint16_t`): Total frame size including header.
* `SequenceNumber` (`uint64_t`): Monotonic event sequence number.

### 6.2 Defined Message Types
* `0x01`: `OrderAccepted` (OrderId, InstrumentId, Side, Price, Qty, TimestampNs)
* `0x02`: `OrderExecuted` (TakerOrderId, MakerOrderId, InstrumentId, Price, MatchQty, MakerRemainingQty, TimestampNs)
* `0x03`: `OrderCancelled` (OrderId, InstrumentId, CancelledQty, ReasonCode, TimestampNs)
* `0x04`: `OrderModified` (OrderId, InstrumentId, NewPrice, NewQty, PriorityPreserved, TimestampNs)
* `0x05`: `OrderRejected` (OrderId, ReasonCode, TimestampNs)
* `0x10`: `BookTopUpdate` (InstrumentId, BestBidPrice, BestBidQty, BestAskPrice, BestAskQty, TimestampNs)

---

## 7. Performance Measurement & Latency Methodology

### 7.1 Throughput vs. Latency Separation
* **Throughput Measurement:** Batch evaluation measuring total processed operations per second (ops/sec). Run with Google Benchmark or dedicated batch harness across batches of $10^5$ to $10^7$ commands.
* **Latency Measurement:** High-resolution per-operation latency distribution.
  * Monotonic hardware counter (`__rdtsc` with CPU serialization via `lfence` or `std::chrono::steady_clock` where portable).
  * Measures the exact delta between `engine.process_command(cmd)` invocation and receipt of the terminal event.
  * Measurement reports: Min, p50 (median), Mean, p90, p95, p99, p99.9, and Max.

### 7.2 Benchmark Rigor & Experimental Controls
1. **Warm-up Phases:** Pre-warm instruction cache and memory pools by executing at least 100,000 synthetic operations prior to measurement recording.
2. **Timing Overhead Mitigation:** Latency harness benchmarks calibrate the timer overhead itself and report both raw and calibrated distributions.
3. **Environment Isolation:**
   * Record CPU model, governor (performance mode), cache sizes (L1i, L1d, L2, L3), and compiler optimization flags (`-O3 -march=native -DNDEBUG`).
   * When running benchmarks, pin process to an isolated physical core using `pthread_setaffinity_np` to eliminate thread migration and cache evictions.
4. **Reproducibility Guarantee:** All benchmark datasets are generated from deterministic PRNG seeds (e.g., seed `42`). Benchmarks can be replayed identically across runs.
