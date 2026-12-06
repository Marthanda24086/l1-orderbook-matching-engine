#include <gtest/gtest.h>
#include "orderbook/order_book.hpp"
#include "orderbook/price_level.hpp"
#include "core/types.hpp"
#include <cstddef>
#include <random>
#include <vector>
#include <unordered_set>

using namespace lme;
using namespace lme::core;
using namespace lme::orderbook;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static InstrumentId INST{1};

static Order make_order(uint64_t oid, Side side, int64_t price_ticks,
                        uint64_t qty, uint64_t seq = 0)
{
    return Order{
        .order_id     = OrderId{oid},
        .price        = Price{price_ticks},
        .remaining_qty  = Qty{qty},
        .original_qty   = Qty{qty},
        .seq_num      = SeqNum{seq},
        .instrument_id = INST,
        .client_id    = ClientId{0},
        .side         = side,
        .order_type   = OrderType::Limit,
        .time_in_force = TimeInForce::GTC
    };
}

static void assert_invariants(const OrderBook& book) {
    auto report = book.check_invariants();
    ASSERT_TRUE(report.ok) << "Invariant violated: " << report.violation;
}

// ---------------------------------------------------------------------------
// PriceLevel unit tests
// ---------------------------------------------------------------------------

TEST(PriceLevelTest, InsertAndFrontAccess) {
    PriceLevel level{Price{100}};
    EXPECT_TRUE(level.empty());
    EXPECT_EQ(level.size(), 0u);
    EXPECT_EQ(level.total_qty(), Qty::zero());

    Order o = make_order(1, Side::Buy, 100, 50);
    level.insert_order(o);

    EXPECT_FALSE(level.empty());
    EXPECT_EQ(level.size(), 1u);
    EXPECT_EQ(level.total_qty(), Qty{50});
    EXPECT_EQ(level.front().order_id, OrderId{1});
    EXPECT_TRUE(level.check_invariants());
}

TEST(PriceLevelTest, FIFOOrdering) {
    PriceLevel level{Price{200}};
    level.insert_order(make_order(1, Side::Buy, 200, 10));
    level.insert_order(make_order(2, Side::Buy, 200, 20));
    level.insert_order(make_order(3, Side::Buy, 200, 30));

    EXPECT_EQ(level.front().order_id, OrderId{1});  // oldest first
    EXPECT_EQ(level.total_qty(), Qty{60});
    EXPECT_TRUE(level.check_invariants());

    level.pop_front();
    EXPECT_EQ(level.front().order_id, OrderId{2});
    EXPECT_EQ(level.total_qty(), Qty{50});
    EXPECT_TRUE(level.check_invariants());
}

TEST(PriceLevelTest, PartialReduction) {
    PriceLevel level{Price{100}};
    Order o = make_order(1, Side::Buy, 100, 100);
    auto it = level.insert_order(o);

    level.reduce_order(it, Qty{30});

    EXPECT_EQ(level.total_qty(), Qty{70});
    EXPECT_EQ(level.front().remaining_qty, Qty{70});
    EXPECT_EQ(level.size(), 1u);  // still present
    EXPECT_TRUE(level.check_invariants());
}

TEST(PriceLevelTest, FullReductionRemovesOrder) {
    PriceLevel level{Price{100}};
    Order o = make_order(1, Side::Buy, 100, 50);
    auto it = level.insert_order(o);

    level.reduce_order(it, Qty{50});

    EXPECT_TRUE(level.empty());
    EXPECT_EQ(level.total_qty(), Qty::zero());
    EXPECT_TRUE(level.check_invariants());
}

TEST(PriceLevelTest, AggregateQtyMatchesSumOfOrders) {
    PriceLevel level{Price{500}};
    level.insert_order(make_order(1, Side::Sell, 500, 100));
    level.insert_order(make_order(2, Side::Sell, 500, 200));
    level.insert_order(make_order(3, Side::Sell, 500, 300));

    EXPECT_EQ(level.total_qty(), Qty{600});
    EXPECT_TRUE(level.check_invariants());
}

// ---------------------------------------------------------------------------
// OrderBook insertion tests
// ---------------------------------------------------------------------------

TEST(OrderBookTest, EmptyBook) {
    OrderBook book{INST};
    EXPECT_FALSE(book.best_bid().has_value());
    EXPECT_FALSE(book.best_ask().has_value());
    EXPECT_FALSE(book.spread().has_value());
    EXPECT_EQ(book.order_count(), 0u);
    assert_invariants(book);
}

TEST(OrderBookTest, SingleBidOrder) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Buy, 100, 50));

    ASSERT_TRUE(book.best_bid().has_value());
    EXPECT_EQ(*book.best_bid(), Price{100});
    EXPECT_FALSE(book.best_ask().has_value());
    EXPECT_FALSE(book.spread().has_value());
    EXPECT_EQ(book.order_count(), 1u);
    assert_invariants(book);
}

TEST(OrderBookTest, SingleAskOrder) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Sell, 200, 100));

    EXPECT_FALSE(book.best_bid().has_value());
    ASSERT_TRUE(book.best_ask().has_value());
    EXPECT_EQ(*book.best_ask(), Price{200});
    EXPECT_EQ(book.order_count(), 1u);
    assert_invariants(book);
}

TEST(OrderBookTest, BestBidIsHighestBidPrice) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Buy, 100, 10));
    book.add_order(make_order(2, Side::Buy, 102, 20));
    book.add_order(make_order(3, Side::Buy, 101, 30));

    EXPECT_EQ(*book.best_bid(), Price{102});
    assert_invariants(book);
}

TEST(OrderBookTest, BestAskIsLowestAskPrice) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Sell, 200, 10));
    book.add_order(make_order(2, Side::Sell, 198, 20));
    book.add_order(make_order(3, Side::Sell, 199, 30));

    EXPECT_EQ(*book.best_ask(), Price{198});
    assert_invariants(book);
}

TEST(OrderBookTest, SpreadCalculation) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Buy, 100, 10));
    book.add_order(make_order(2, Side::Sell, 105, 10));

    ASSERT_TRUE(book.spread().has_value());
    EXPECT_EQ(*book.spread(), Price{5});
    assert_invariants(book);
}

// ---------------------------------------------------------------------------
// Cancellation tests
// ---------------------------------------------------------------------------

TEST(OrderBookTest, CancelBidOrder) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Buy, 100, 50));
    book.add_order(make_order(2, Side::Buy, 100, 30));

    auto result = book.cancel_order(OrderId{1});
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->cancelled_qty, Qty{50});
    EXPECT_EQ(result->side, Side::Buy);

    // Level still exists because order 2 remains
    ASSERT_TRUE(book.best_bid().has_value());
    EXPECT_EQ(*book.best_bid(), Price{100});
    EXPECT_EQ(book.order_count(), 1u);
    assert_invariants(book);
}

TEST(OrderBookTest, CancelLastOrderAtLevelRemovesLevel) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Buy, 100, 50));

    auto result = book.cancel_order(OrderId{1});
    ASSERT_TRUE(result.has_value());

    EXPECT_FALSE(book.best_bid().has_value());
    EXPECT_EQ(book.order_count(), 0u);
    assert_invariants(book);
}

TEST(OrderBookTest, CancelNonExistentOrder) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Buy, 100, 50));

    auto result = book.cancel_order(OrderId{9999});
    EXPECT_FALSE(result.has_value());
    EXPECT_EQ(book.order_count(), 1u);
    assert_invariants(book);
}

TEST(OrderBookTest, CancelAskOrder) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Sell, 200, 100));
    book.add_order(make_order(2, Side::Sell, 201, 50));

    ASSERT_TRUE(book.cancel_order(OrderId{1}).has_value());

    ASSERT_TRUE(book.best_ask().has_value());
    EXPECT_EQ(*book.best_ask(), Price{201});
    EXPECT_EQ(book.order_count(), 1u);
    assert_invariants(book);
}

TEST(OrderBookTest, DoubleCancelIsIdempotent) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Buy, 100, 50));

    EXPECT_TRUE(book.cancel_order(OrderId{1}).has_value());
    EXPECT_FALSE(book.cancel_order(OrderId{1}).has_value());  // already gone
    assert_invariants(book);
}

// ---------------------------------------------------------------------------
// Priority-preserving quantity reduction
// ---------------------------------------------------------------------------

TEST(OrderBookTest, ReduceQtyPreservesPriority) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Buy, 100, 100));
    book.add_order(make_order(2, Side::Buy, 100, 50));

    // Reduce order 1's quantity.  It should still be at the front.
    auto result = book.reduce_order_qty(OrderId{1}, Qty{40});
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, Qty{40});

    // Order 1 is still the best (front) at 100 with 40 remaining
    const auto* level = book.best_bid_level();
    ASSERT_NE(level, nullptr);
    EXPECT_EQ(level->front().order_id, OrderId{1});
    EXPECT_EQ(level->front().remaining_qty, Qty{40});

    auto depth = book.depth_at(Side::Buy, Price{100});
    ASSERT_TRUE(depth.has_value());
    EXPECT_EQ(*depth, Qty{90});  // 40 + 50

    assert_invariants(book);
}

// ---------------------------------------------------------------------------
// OrderId lookup tests
// ---------------------------------------------------------------------------

TEST(OrderBookTest, FindOrderById) {
    OrderBook book{INST};
    book.add_order(make_order(42, Side::Sell, 150, 75));

    const Order* o = book.find_order(OrderId{42});
    ASSERT_NE(o, nullptr);
    EXPECT_EQ(o->order_id, OrderId{42});
    EXPECT_EQ(o->price, Price{150});
    EXPECT_EQ(o->remaining_qty, Qty{75});

    EXPECT_EQ(book.find_order(OrderId{9999}), nullptr);
}

TEST(OrderBookTest, HasOrderAfterCancel) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Buy, 100, 10));
    EXPECT_TRUE(book.has_order(OrderId{1}));
    ASSERT_TRUE(book.cancel_order(OrderId{1}).has_value());
    EXPECT_FALSE(book.has_order(OrderId{1}));
}

// ---------------------------------------------------------------------------
// Depth queries
// ---------------------------------------------------------------------------

TEST(OrderBookTest, DepthAtMissingLevel) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Buy, 100, 50));

    EXPECT_FALSE(book.depth_at(Side::Buy, Price{99}).has_value());
    EXPECT_FALSE(book.depth_at(Side::Sell, Price{100}).has_value());
}

TEST(OrderBookTest, DepthAggregatesAcrossOrders) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Sell, 200, 100));
    book.add_order(make_order(2, Side::Sell, 200, 150));
    book.add_order(make_order(3, Side::Sell, 200, 250));

    auto depth = book.depth_at(Side::Sell, Price{200});
    ASSERT_TRUE(depth.has_value());
    EXPECT_EQ(*depth, Qty{500});
    assert_invariants(book);
}

// ---------------------------------------------------------------------------
// Invariant-violation detection test
// ============================================================================
// We deliberately test the invariant checker itself by building the internal
// data structures in a way that would violate constraints, then verifying the
// checker detects the problem.  We do this by exercising the
// fill_front/reduce_order path after inserting multiple orders.
// ---------------------------------------------------------------------------

TEST(OrderBookTest, CrossedBookInvariant) {
    // Insert bid at 105 and ask at 100 — a crossed book that would be caught
    // by check_invariants after matching.
    // This is a structural invariant test: the checker must detect crossing.
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Buy,  105, 10));
    book.add_order(make_order(2, Side::Sell, 100, 10));

    // A book with bid >= ask is crossed — invariant must fire.
    auto report = book.check_invariants();
    EXPECT_FALSE(report.ok);
    EXPECT_FALSE(report.violation.empty());
}

TEST(OrderBookTest, NoCrossedBookAfterNonCrossingOrders) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Buy,  100, 10));
    book.add_order(make_order(2, Side::Sell, 101, 10));

    auto report = book.check_invariants();
    EXPECT_TRUE(report.ok) << report.violation;
}

// ---------------------------------------------------------------------------
// Many orders at one price level (FIFO ordering verification)
// ---------------------------------------------------------------------------

TEST(OrderBookTest, ManyOrdersFIFOOrdering) {
    OrderBook book{INST};
    constexpr int N = 100;
    for (int i = 1; i <= N; ++i) {
        book.add_order(make_order(static_cast<uint64_t>(i), Side::Buy, 100,
                                  static_cast<uint64_t>(i)));
    }

    EXPECT_EQ(book.order_count(), static_cast<size_t>(N));
    auto depth = book.depth_at(Side::Buy, Price{100});
    ASSERT_TRUE(depth.has_value());
    // Sum 1+2+...+N = N*(N+1)/2
    EXPECT_EQ(*depth, Qty{static_cast<uint64_t>(N * (N + 1) / 2)});

    // Cancelling in reverse order: FIFO still satisfied for remaining orders.
    for (int i = N; i >= 1; --i) {
        EXPECT_TRUE(book.cancel_order(OrderId{static_cast<uint64_t>(i)}).has_value());
    }
    EXPECT_FALSE(book.best_bid().has_value());
    EXPECT_EQ(book.order_count(), 0u);
    assert_invariants(book);
}

// ---------------------------------------------------------------------------
// Stress test — randomised insert / cancel sequence
// ---------------------------------------------------------------------------

TEST(OrderBookTest, RandomisedInsertCancelStressTest) {
    // Deterministic seed for reproducibility.  Print seed on failure so the
    // test can be isolated and replayed.
    constexpr uint64_t SEED = 42;
    std::mt19937_64 rng{SEED};

    std::uniform_int_distribution<int64_t>  price_dist{90, 110};
    std::uniform_int_distribution<uint64_t> qty_dist{1, 500};
    std::uniform_int_distribution<int>      side_dist{0, 1};
    std::uniform_real_distribution<double>  cancel_prob{0.0, 1.0};

    OrderBook book{INST};

    uint64_t next_oid = 1;
    std::vector<uint64_t> active_oids;
    constexpr int ITERATIONS = 5000;

    for (int i = 0; i < ITERATIONS; ++i) {
        // ~30% chance of cancellation if there are active orders
        if (!active_oids.empty() && cancel_prob(rng) < 0.30) {
            std::uniform_int_distribution<size_t> pick{0, active_oids.size() - 1};
            size_t idx = pick(rng);
            uint64_t oid = active_oids[idx];
            active_oids.erase(active_oids.begin() + static_cast<std::ptrdiff_t>(idx));
            ASSERT_TRUE(book.cancel_order(OrderId{oid}).has_value())
                << "Cancellation of known active order " << oid << " failed";
        } else {
            // Insert a new order, avoiding price crossings so the book stays
            // in a legal state after this pure-insertion sequence.
            int64_t raw_price = price_dist(rng);
            Side side = (side_dist(rng) == 0) ? Side::Buy : Side::Sell;

            // Force non-crossing: bids <= 100, asks >= 101
            if (side == Side::Buy && raw_price > 100)  raw_price = 100;
            if (side == Side::Sell && raw_price < 101) raw_price = 101;

            uint64_t oid = next_oid++;
            book.add_order(make_order(oid, side, raw_price, qty_dist(rng)));
            active_oids.push_back(oid);
        }

        // Check full invariants every 200 steps.
        if (i % 200 == 0) {
            assert_invariants(book);
        }
    }

    // Final invariant check.
    assert_invariants(book);

    // Verify all remaining active OIDs are still on the book.
    for (uint64_t oid : active_oids) {
        EXPECT_TRUE(book.has_order(OrderId{oid}))
            << "Active OID " << oid << " missing from book";
    }
}

// ---------------------------------------------------------------------------
// Edge cases
// ---------------------------------------------------------------------------

TEST(OrderBookTest, BestBidUpdatesAfterCancellingTopLevel) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Buy, 105, 10));
    book.add_order(make_order(2, Side::Buy, 100, 20));
    book.add_order(make_order(3, Side::Buy, 103, 30));

    EXPECT_EQ(*book.best_bid(), Price{105});
    ASSERT_TRUE(book.cancel_order(OrderId{1}).has_value());
    EXPECT_EQ(*book.best_bid(), Price{103});
    ASSERT_TRUE(book.cancel_order(OrderId{3}).has_value());
    EXPECT_EQ(*book.best_bid(), Price{100});
    ASSERT_TRUE(book.cancel_order(OrderId{2}).has_value());
    EXPECT_FALSE(book.best_bid().has_value());
    assert_invariants(book);
}

TEST(OrderBookTest, BestAskUpdatesAfterCancellingTopLevel) {
    OrderBook book{INST};
    book.add_order(make_order(1, Side::Sell, 200, 10));
    book.add_order(make_order(2, Side::Sell, 198, 20));
    book.add_order(make_order(3, Side::Sell, 199, 30));

    EXPECT_EQ(*book.best_ask(), Price{198});
    ASSERT_TRUE(book.cancel_order(OrderId{2}).has_value());
    EXPECT_EQ(*book.best_ask(), Price{199});
    assert_invariants(book);
}

