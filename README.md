# L1 Order Book & Matching Engine

A deterministic, header-only C++20 price-time priority limit order book and matching engine built around strict integer arithmetic, zero-allocation callback event emission, and verified structural invariants.

## Implemented Features (Phases 0–3)

- **Strongly Typed Domain Primitives (`include/core/types.hpp`)**
  - Fixed-point integer `Price` (`int64_t` ticks) and `Qty` (`uint64_t` lots) — zero floating-point operations across matching and book state.
  - Distinct `StrongId` wrappers (`OrderId`, `SeqNum`, `InstrumentId`, `ClientId`) preventing accidental cross-ID substitution.
  - Compile-time checks verifying trivial copyability and standard layout.
- **Cache-Friendly Commands & Events (`include/core/events.hpp`)**
  - `OrderCommand` variant: `NewOrderCommand`, `CancelOrderCommand`, `ModifyOrderCommand`.
  - `EngineEvent` variant: `OrderAcceptedEvent`, `OrderExecutedEvent`, `OrderCancelledEvent`, `OrderModifiedEvent`, `OrderRejectedEvent`.
  - All command and event structs are `trivially_copyable`, standard-layout, and bounded to `<= 64` bytes (one cache line).
- **Two-Sided Reference Order Book (`include/orderbook/`)**
  - `BidSide` (`std::greater<Price>`) and `AskSide` (`std::less<Price>`) with $O(1)$ best-price access, FIFO `PriceLevel` queues (`std::list<Order>`), and $O(1)$ average `OrderId` lookup (`std::unordered_map`).
  - Built-in invariant checks (`OrderBook::check_invariants()`) verifying positive resting quantities, per-level aggregate quantity consistency, index integrity, and absence of locked/crossed books ($\text{BestBid} < \text{BestAsk}$).
- **Deterministic Price-Time Matching Engine (`include/matching/matching_engine.hpp`)**
  - Strict FIFO matching at each price level with execution always priced at the resting **maker**'s limit price.
  - Supports **Limit** (`GTC` resting remainder, `IOC` cancelling unfilled remainder), **Market** (multi-level sweep cancelling unfilled remainder with `CancelReason::IOCRemainder`), **Cancel**, and **Modify/Replace** (in-place quantity reduction preserves time priority; price change or quantity increase cancels and re-enters at tail / crosses opposing liquidity).
  - Strictly monotonic `SeqNum` assignment and zero-allocation event callback (`process_command(cmd, on_event)`), plus a convenience `std::vector<EngineEvent>` overload.

## Repository Structure

```text
.
├── .github/workflows/ci.yml        # GitHub Actions CI (Debug ASan+UBSan & Release)
├── CMakeLists.txt                  # C++20 CMake build & sanitizer configuration
├── docs/
│   ├── architecture.md             # System specification, semantics, and invariants
│   └── implementation_plan.md      # 9-phase roadmap and verification gates
├── include/
│   ├── core/
│   │   ├── events.hpp              # Command and event variants
│   │   └── types.hpp               # StrongId, Price, Qty, and enums
│   ├── matching/
│   │   └── matching_engine.hpp     # Deterministic price-time matching state machine
│   └── orderbook/
│       ├── book_side.hpp           # BidSide / AskSide price-level maps & ID index
│       ├── order.hpp               # Resting order representation
│       ├── order_book.hpp          # Two-sided book & cross-book invariant checker
│       └── price_level.hpp         # FIFO price-level queue
└── tests/
    ├── CMakeLists.txt              # GoogleTest v1.14.0 FetchContent target
    └── unit/
        ├── test_types.cpp          # Core type & event layout tests
        ├── test_order_book.cpp     # Book operations, invariants, & randomized stress
        └── test_matching_engine.cpp# Matching rules, modify priority, & replay tests
```

## Quick Start

### Prerequisites

- **C++20 compiler** (GCC or Clang; verified with GCC 15.2.0 on Linux / WSL2)
- **CMake 3.24+** (verified with CMake 4.2.3)
- **Ninja** or **Make**
- Internet access on first configure if GoogleTest v1.14.0 needs to be fetched via `FetchContent`

### Build & Run Tests

```bash
# Debug build with AddressSanitizer + UndefinedBehaviorSanitizer
cmake -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DENABLE_ASAN=ON -DENABLE_UBSAN=ON
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure

# Release build (-O3 -DNDEBUG)
cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release
ctest --test-dir build-release --output-on-failure
```

### CMake Options

| Option | Default | Description |
| :--- | :---: | :--- |
| `WARNINGS_AS_ERRORS` | `ON` | Treat compiler warnings (`-Wall -Wextra -Wpedantic -Wconversion -Wshadow ...`) as errors |
| `ENABLE_ASAN` | `OFF` | Enable AddressSanitizer (`-fsanitize=address`) |
| `ENABLE_UBSAN` | `OFF` | Enable UndefinedBehaviorSanitizer (`-fsanitize=undefined`) |
| `ENABLE_TSAN` | `OFF` | Enable ThreadSanitizer (`-fsanitize=thread`) |
| `BUILD_TESTS` | `ON` | Build the GoogleTest unit test suite |
| `BUILD_BENCHMARKS` | `OFF` | Reserved for planned Phase 6 benchmark targets |

## Usage Example

Link against the header-only `lme_core` target in CMake (or include `include/` directly):

```cpp
#include "matching/matching_engine.hpp"
#include <iostream>
#include <variant>

int main() {
    using namespace lme::core;

    constexpr InstrumentId kInst{1};
    lme::matching::MatchingEngine engine{kInst};

    // Resting sell: 100 @ 50 lots
    engine.process_command(NewOrderCommand{
        .order_id = OrderId{1},
        .client_id = ClientId{10},
        .instrument_id = kInst,
        .side = Side::Sell,
        .order_type = OrderType::Limit,
        .price = Price{100},
        .qty = Qty{50},
        .time_in_force = TimeInForce::GTC,
        .timestamp_ns = 1'000,
    });

    // Crossing buy: 105 @ 30 lots -> executes at maker price 100
    engine.process_command(NewOrderCommand{
        .order_id = OrderId{2},
        .client_id = ClientId{20},
        .instrument_id = kInst,
        .side = Side::Buy,
        .order_type = OrderType::Limit,
        .price = Price{105},
        .qty = Qty{30},
        .time_in_force = TimeInForce::GTC,
        .timestamp_ns = 2'000,
    }, [](const EngineEvent& event) {
        if (const auto* exec = std::get_if<OrderExecutedEvent>(&event)) {
            std::cout << "Fill: qty=" << exec->exec_qty
                      << " price=" << exec->exec_price
                      << " maker_rem=" << exec->maker_remaining_qty << '\n';
        }
    });
}
```

## Documentation & Roadmap

See [`docs/architecture.md`](docs/architecture.md) for matching semantics, storage trade-offs, and formal invariants, and [`docs/implementation_plan.md`](docs/implementation_plan.md) for the full phased plan:

| Phase | Milestone | Status |
| :---: | :--- | :--- |
| 0 | Architecture & Toolchain Specification | Complete |
| 1 | CMake Build System & Core Domain Types | Complete |
| 2 | Reference Order Book & Invariant Verification | Complete |
| 3 | Deterministic Price-Time Matching Engine | Complete |
| 4 | Deterministic Replay & Synthetic Workload Generator | Planned |
| 5 | Binary Market Data Protocol (Encoder/Decoder) | Planned |
| 6 | Baseline Throughput & Latency Benchmarks | Planned |
| 7 | Performance Profiling & Pooled/Intrusive Optimization | Planned |
| 8 | Pre-Trade Risk Layer | Planned |
| 9 | SPSC Lock-Free Concurrency Pipeline | Planned |
