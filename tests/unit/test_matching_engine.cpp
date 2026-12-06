#include <gtest/gtest.h>
#include "matching/matching_engine.hpp"
#include <cstddef>
#include <random>
#include <vector>

using namespace lme::core;
using namespace lme::matching;

static InstrumentId INST{1};

static NewOrderCommand make_limit(uint64_t oid, Side side, int64_t price_ticks, uint64_t qty, ClientId client = ClientId{1}) {
    return NewOrderCommand{
        .order_id = OrderId{oid},
        .client_id = client,
        .instrument_id = INST,
        .side = side,
        .order_type = OrderType::Limit,
        .price = Price{price_ticks},
        .qty = Qty{qty},
        .time_in_force = TimeInForce::GTC,
        .timestamp_ns = 1000
    };
}

static NewOrderCommand make_market(uint64_t oid, Side side, uint64_t qty, ClientId client = ClientId{1}) {
    return NewOrderCommand{
        .order_id = OrderId{oid},
        .client_id = client,
        .instrument_id = INST,
        .side = side,
        .order_type = OrderType::Market,
        .price = Price::zero(),
        .qty = Qty{qty},
        .time_in_force = TimeInForce::IOC,
        .timestamp_ns = 1000
    };
}

static CancelOrderCommand make_cancel(uint64_t oid) {
    return CancelOrderCommand{
        .order_id = OrderId{oid},
        .client_id = ClientId{1},
        .instrument_id = INST,
        .timestamp_ns = 2000
    };
}

static ModifyOrderCommand make_modify(uint64_t oid, int64_t new_price_ticks, uint64_t new_qty) {
    return ModifyOrderCommand{
        .order_id = OrderId{oid},
        .client_id = ClientId{1},
        .instrument_id = INST,
        .new_price = Price{new_price_ticks},
        .new_qty = Qty{new_qty},
        .timestamp_ns = 3000
    };
}

TEST(MatchingEngineTest, NonCrossingLimitOrdersRestOnBook) {
    MatchingEngine engine{INST};

    auto events1 = engine.process_command(make_limit(1, Side::Buy, 100, 50));
    ASSERT_EQ(events1.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<OrderAcceptedEvent>(events1[0]));
    const auto& acc1 = std::get<OrderAcceptedEvent>(events1[0]);
    EXPECT_EQ(acc1.order_id, OrderId{1});
    EXPECT_EQ(acc1.qty, Qty{50});
    EXPECT_EQ(acc1.price, Price{100});

    auto events2 = engine.process_command(make_limit(2, Side::Sell, 105, 30));
    ASSERT_EQ(events2.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<OrderAcceptedEvent>(events2[0]));

    EXPECT_EQ(*engine.book().best_bid(), Price{100});
    EXPECT_EQ(*engine.book().best_ask(), Price{105});
    EXPECT_EQ(*engine.book().spread(), Price{5});
    EXPECT_TRUE(engine.book().check_invariants().ok);
}

TEST(MatchingEngineTest, PriceTimeFIFOExecutionAtSamePrice) {
    MatchingEngine engine{INST};

    // Insert two resting sells at price 100
    engine.process_command(make_limit(1, Side::Sell, 100, 20)); // First in queue
    engine.process_command(make_limit(2, Side::Sell, 100, 30)); // Second in queue

    // Aggressive buy taker for 35 units at 100
    auto events = engine.process_command(make_limit(3, Side::Buy, 100, 35));

    // Should fill order 1 completely (20), then order 2 partially (15)
    ASSERT_EQ(events.size(), 2u);

    ASSERT_TRUE(std::holds_alternative<OrderExecutedEvent>(events[0]));
    const auto& fill1 = std::get<OrderExecutedEvent>(events[0]);
    EXPECT_EQ(fill1.taker_order_id, OrderId{3});
    EXPECT_EQ(fill1.maker_order_id, OrderId{1});
    EXPECT_EQ(fill1.exec_qty, Qty{20});
    EXPECT_EQ(fill1.maker_remaining_qty, Qty{0});
    EXPECT_EQ(fill1.exec_price, Price{100});

    ASSERT_TRUE(std::holds_alternative<OrderExecutedEvent>(events[1]));
    const auto& fill2 = std::get<OrderExecutedEvent>(events[1]);
    EXPECT_EQ(fill2.taker_order_id, OrderId{3});
    EXPECT_EQ(fill2.maker_order_id, OrderId{2});
    EXPECT_EQ(fill2.exec_qty, Qty{15});
    EXPECT_EQ(fill2.maker_remaining_qty, Qty{15});
    EXPECT_EQ(fill2.exec_price, Price{100});

    // Maker order 2 remains with 15 units
    EXPECT_EQ(engine.book().order_count(), 1u);
    EXPECT_EQ(engine.book().depth_at(Side::Sell, Price{100}), Qty{15});
    EXPECT_TRUE(engine.book().check_invariants().ok);
}

TEST(MatchingEngineTest, MakerPriceDeterminesExecutionPrice) {
    MatchingEngine engine{INST};

    // Resting sell at 100
    engine.process_command(make_limit(1, Side::Sell, 100, 50));

    // Aggressive buy willing to pay up to 105
    auto events = engine.process_command(make_limit(2, Side::Buy, 105, 50));

    ASSERT_EQ(events.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<OrderExecutedEvent>(events[0]));
    const auto& fill = std::get<OrderExecutedEvent>(events[0]);

    // Trade price must be maker's resting price (100), NOT taker's 105!
    EXPECT_EQ(fill.exec_price, Price{100});
    EXPECT_EQ(fill.exec_qty, Qty{50});
    EXPECT_EQ(fill.maker_order_id, OrderId{1});
    EXPECT_EQ(fill.taker_order_id, OrderId{2});
    EXPECT_EQ(fill.taker_side, Side::Buy);

    EXPECT_EQ(engine.book().order_count(), 0u);
    EXPECT_TRUE(engine.book().check_invariants().ok);
}

TEST(MatchingEngineTest, MultiLevelSweepAndRemainderResting) {
    MatchingEngine engine{INST};

    // Populate multiple ask levels
    engine.process_command(make_limit(1, Side::Sell, 101, 10));
    engine.process_command(make_limit(2, Side::Sell, 102, 20));
    engine.process_command(make_limit(3, Side::Sell, 103, 30));

    // Large aggressive buy limit at 105 for 80 units
    // Should consume: 10 @ 101, 20 @ 102, 30 @ 103 = 60 units. Remaining 20 rests at 105!
    auto events = engine.process_command(make_limit(4, Side::Buy, 105, 80));

    ASSERT_EQ(events.size(), 4u); // 3 fills + 1 order accepted for remainder

    EXPECT_EQ(std::get<OrderExecutedEvent>(events[0]).exec_price, Price{101});
    EXPECT_EQ(std::get<OrderExecutedEvent>(events[0]).exec_qty, Qty{10});

    EXPECT_EQ(std::get<OrderExecutedEvent>(events[1]).exec_price, Price{102});
    EXPECT_EQ(std::get<OrderExecutedEvent>(events[1]).exec_qty, Qty{20});

    EXPECT_EQ(std::get<OrderExecutedEvent>(events[2]).exec_price, Price{103});
    EXPECT_EQ(std::get<OrderExecutedEvent>(events[2]).exec_qty, Qty{30});

    ASSERT_TRUE(std::holds_alternative<OrderAcceptedEvent>(events[3]));
    const auto& acc = std::get<OrderAcceptedEvent>(events[3]);
    EXPECT_EQ(acc.order_id, OrderId{4});
    EXPECT_EQ(acc.qty, Qty{20});
    EXPECT_EQ(acc.price, Price{105});

    // Book now has 20 buy units resting at 105 and empty ask side
    EXPECT_EQ(*engine.book().best_bid(), Price{105});
    EXPECT_FALSE(engine.book().best_ask().has_value());
    EXPECT_TRUE(engine.book().check_invariants().ok);
}

TEST(MatchingEngineTest, MarketOrderCancelsUnfilledRemainder) {
    MatchingEngine engine{INST};

    // Single resting ask: 15 units at 100
    engine.process_command(make_limit(1, Side::Sell, 100, 15));

    // Market buy order for 50 units
    auto events = engine.process_command(make_market(2, Side::Buy, 50));

    // 1 fill (15 @ 100) + 1 cancellation for remainder (35)
    ASSERT_EQ(events.size(), 2u);

    ASSERT_TRUE(std::holds_alternative<OrderExecutedEvent>(events[0]));
    EXPECT_EQ(std::get<OrderExecutedEvent>(events[0]).exec_qty, Qty{15});

    ASSERT_TRUE(std::holds_alternative<OrderCancelledEvent>(events[1]));
    const auto& cancel = std::get<OrderCancelledEvent>(events[1]);
    EXPECT_EQ(cancel.order_id, OrderId{2});
    EXPECT_EQ(cancel.cancelled_qty, Qty{35});
    EXPECT_EQ(cancel.reason, CancelReason::IOCRemainder);

    // Book is completely empty
    EXPECT_EQ(engine.book().order_count(), 0u);
    EXPECT_TRUE(engine.book().check_invariants().ok);
}

TEST(MatchingEngineTest, MarketOrderOnEmptyBookCancelsImmediately) {
    MatchingEngine engine{INST};

    auto events = engine.process_command(make_market(1, Side::Buy, 100));
    ASSERT_EQ(events.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<OrderCancelledEvent>(events[0]));
    EXPECT_EQ(std::get<OrderCancelledEvent>(events[0]).cancelled_qty, Qty{100});
    EXPECT_EQ(std::get<OrderCancelledEvent>(events[0]).reason, CancelReason::IOCRemainder);
}

TEST(MatchingEngineTest, OrderCancellationAndRejection) {
    MatchingEngine engine{INST};

    engine.process_command(make_limit(1, Side::Buy, 100, 50));

    // Successful cancellation
    auto events1 = engine.process_command(make_cancel(1));
    ASSERT_EQ(events1.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<OrderCancelledEvent>(events1[0]));
    EXPECT_EQ(std::get<OrderCancelledEvent>(events1[0]).cancelled_qty, Qty{50});
    EXPECT_EQ(std::get<OrderCancelledEvent>(events1[0]).reason, CancelReason::UserRequested);

    // Second cancellation rejected (order not found)
    auto events2 = engine.process_command(make_cancel(1));
    ASSERT_EQ(events2.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<OrderRejectedEvent>(events2[0]));
    EXPECT_EQ(std::get<OrderRejectedEvent>(events2[0]).reason, RejectReason::OrderNotFound);
}

TEST(MatchingEngineTest, ModifyQuantityReductionPreservesPriority) {
    MatchingEngine engine{INST};

    // Insert order 1 (100 @ 50) and order 2 (100 @ 30)
    engine.process_command(make_limit(1, Side::Buy, 100, 50));
    engine.process_command(make_limit(2, Side::Buy, 100, 30));

    // Reduce order 1 qty from 50 to 20 -> Priority preserved!
    auto mod_events = engine.process_command(make_modify(1, 100, 20));
    ASSERT_EQ(mod_events.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<OrderModifiedEvent>(mod_events[0]));
    const auto& mod = std::get<OrderModifiedEvent>(mod_events[0]);
    EXPECT_TRUE(mod.priority_preserved);
    EXPECT_EQ(mod.new_qty, Qty{20});

    // Cross with sell order for 25 units: order 1 should still be at front of queue!
    auto match_events = engine.process_command(make_limit(3, Side::Sell, 100, 25));
    ASSERT_EQ(match_events.size(), 2u);

    // First fill must be order 1 (for 20 units)
    EXPECT_EQ(std::get<OrderExecutedEvent>(match_events[0]).maker_order_id, OrderId{1});
    EXPECT_EQ(std::get<OrderExecutedEvent>(match_events[0]).exec_qty, Qty{20});

    // Second fill must be order 2 (for remaining 5 units)
    EXPECT_EQ(std::get<OrderExecutedEvent>(match_events[1]).maker_order_id, OrderId{2});
    EXPECT_EQ(std::get<OrderExecutedEvent>(match_events[1]).exec_qty, Qty{5});
    EXPECT_TRUE(engine.book().check_invariants().ok);
}

TEST(MatchingEngineTest, ModifyQuantityIncreaseLosesPriority) {
    MatchingEngine engine{INST};

    // Insert order 1 (100 @ 50) and order 2 (100 @ 30)
    engine.process_command(make_limit(1, Side::Buy, 100, 50));
    engine.process_command(make_limit(2, Side::Buy, 100, 30));

    // Increase order 1 qty from 50 to 60 -> Priority LOST! Moves to tail of price 100
    auto mod_events = engine.process_command(make_modify(1, 100, 60));
    ASSERT_EQ(mod_events.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<OrderModifiedEvent>(mod_events[0]));
    const auto& mod = std::get<OrderModifiedEvent>(mod_events[0]);
    EXPECT_FALSE(mod.priority_preserved);
    EXPECT_EQ(mod.new_qty, Qty{60});

    // Cross with sell order for 30 units: order 2 should now execute FIRST!
    auto match_events = engine.process_command(make_limit(3, Side::Sell, 100, 30));
    ASSERT_EQ(match_events.size(), 1u);

    // Fill must be order 2 because order 1 lost priority!
    EXPECT_EQ(std::get<OrderExecutedEvent>(match_events[0]).maker_order_id, OrderId{2});
    EXPECT_EQ(std::get<OrderExecutedEvent>(match_events[0]).exec_qty, Qty{30});
    EXPECT_TRUE(engine.book().check_invariants().ok);
}

TEST(MatchingEngineTest, ModifyPriceTriggersMatchingIfCrossed) {
    MatchingEngine engine{INST};

    // Resting sell at 105
    engine.process_command(make_limit(1, Side::Sell, 105, 50));

    // Resting buy at 100
    engine.process_command(make_limit(2, Side::Buy, 100, 30));

    // Modify buy price from 100 to 105 -> Crosses against sell!
    auto events = engine.process_command(make_modify(2, 105, 30));

    ASSERT_EQ(events.size(), 1u);
    ASSERT_TRUE(std::holds_alternative<OrderExecutedEvent>(events[0]));
    const auto& fill = std::get<OrderExecutedEvent>(events[0]);
    EXPECT_EQ(fill.exec_price, Price{105});
    EXPECT_EQ(fill.exec_qty, Qty{30});
    EXPECT_EQ(fill.maker_order_id, OrderId{1});
    EXPECT_EQ(fill.taker_order_id, OrderId{2});
    EXPECT_TRUE(engine.book().check_invariants().ok);
}

TEST(MatchingEngineTest, ValidationRejections) {
    MatchingEngine engine{INST};

    // Invalid Qty (0)
    auto ev_zero_qty = engine.process_command(make_limit(1, Side::Buy, 100, 0));
    ASSERT_EQ(ev_zero_qty.size(), 1u);
    EXPECT_EQ(std::get<OrderRejectedEvent>(ev_zero_qty[0]).reason, RejectReason::InvalidQty);

    // Invalid Price (<= 0)
    auto ev_zero_price = engine.process_command(make_limit(2, Side::Buy, 0, 10));
    ASSERT_EQ(ev_zero_price.size(), 1u);
    EXPECT_EQ(std::get<OrderRejectedEvent>(ev_zero_price[0]).reason, RejectReason::InvalidPrice);

    // Duplicate Order ID
    engine.process_command(make_limit(3, Side::Buy, 100, 10));
    auto ev_dup = engine.process_command(make_limit(3, Side::Buy, 101, 20));
    ASSERT_EQ(ev_dup.size(), 1u);
    EXPECT_EQ(std::get<OrderRejectedEvent>(ev_dup[0]).reason, RejectReason::DuplicateOrderId);

    // Instrument Mismatch
    auto bad_inst_cmd = make_limit(4, Side::Buy, 100, 10);
    bad_inst_cmd.instrument_id = InstrumentId{999};
    auto ev_inst = engine.process_command(bad_inst_cmd);
    ASSERT_EQ(ev_inst.size(), 1u);
    EXPECT_EQ(std::get<OrderRejectedEvent>(ev_inst[0]).reason, RejectReason::InstrumentNotFound);
}

TEST(MatchingEngineTest, DeterministicStrictSequenceNumbering) {
    MatchingEngine engine{INST};

    std::vector<SeqNum> observed_seqs;
    auto handler = [&observed_seqs](const EngineEvent& evt) {
        std::visit([&observed_seqs](const auto& e) {
            observed_seqs.push_back(e.seq_num);
        }, evt);
    };

    engine.process_command(make_limit(1, Side::Sell, 100, 20), handler);
    engine.process_command(make_limit(2, Side::Sell, 100, 20), handler);
    engine.process_command(make_limit(3, Side::Buy, 100, 30), handler);
    engine.process_command(make_cancel(2), handler);

    ASSERT_GE(observed_seqs.size(), 4u);
    for (size_t i = 1; i < observed_seqs.size(); ++i) {
        EXPECT_GT(observed_seqs[i], observed_seqs[i - 1])
            << "Sequence numbers must strictly monotonically increase!";
    }
}

TEST(MatchingEngineTest, RandomizedDeterministicStressSimulation) {
    constexpr uint64_t SEED = 12345;
    std::mt19937_64 rng{SEED};

    std::uniform_int_distribution<int64_t> price_dist{95, 105};
    std::uniform_int_distribution<uint64_t> qty_dist{1, 50};
    std::uniform_int_distribution<int> side_dist{0, 1};
    std::uniform_int_distribution<int> cmd_type_dist{0, 9};

    MatchingEngine engine{INST};
    uint64_t next_oid = 1;
    std::vector<uint64_t> active_oids;

    constexpr int NUM_COMMANDS = 10000;
    for (int i = 0; i < NUM_COMMANDS; ++i) {
        int cmd_type = cmd_type_dist(rng);

        if (cmd_type < 6) {
            // New Limit Order (60%)
            Side side = (side_dist(rng) == 0) ? Side::Buy : Side::Sell;
            uint64_t oid = next_oid++;
            auto evts = engine.process_command(make_limit(oid, side, price_dist(rng), qty_dist(rng)));
            if (engine.book().has_order(OrderId{oid})) {
                active_oids.push_back(oid);
            }
        } else if (cmd_type < 8) {
            // New Market Order (20%)
            Side side = (side_dist(rng) == 0) ? Side::Buy : Side::Sell;
            uint64_t oid = next_oid++;
            engine.process_command(make_market(oid, side, qty_dist(rng)));
        } else if (cmd_type == 8 && !active_oids.empty()) {
            // Cancel Order (10%)
            std::uniform_int_distribution<size_t> pick{0, active_oids.size() - 1};
            size_t idx = pick(rng);
            uint64_t oid = active_oids[idx];
            active_oids.erase(active_oids.begin() + static_cast<std::ptrdiff_t>(idx));
            engine.process_command(make_cancel(oid));
        } else if (!active_oids.empty()) {
            // Modify Order (10%)
            std::uniform_int_distribution<size_t> pick{0, active_oids.size() - 1};
            size_t idx = pick(rng);
            uint64_t oid = active_oids[idx];
            engine.process_command(make_modify(oid, price_dist(rng), qty_dist(rng)));
        }

        // Verify book invariant holds continuously: never crossed, volumes match
        if (i % 500 == 0) {
            auto report = engine.book().check_invariants();
            ASSERT_TRUE(report.ok) << "Invariant failure during stress at step " << i << ": " << report.violation;
        }
    }

    auto final_report = engine.book().check_invariants();
    EXPECT_TRUE(final_report.ok) << "Final invariant failure: " << final_report.violation;
}


TEST(MatchingEngineTest, LimitIOCPartialFillCancelsRemainder) {
    MatchingEngine engine{INST};

    engine.process_command(make_limit(1, Side::Sell, 100, 20));
    engine.process_command(make_limit(2, Side::Sell, 102, 25));

    NewOrderCommand ioc_buy{
        .order_id = OrderId{3},
        .client_id = ClientId{1},
        .instrument_id = INST,
        .side = Side::Buy,
        .order_type = OrderType::Limit,
        .price = Price{101},
        .qty = Qty{50},
        .time_in_force = TimeInForce::IOC,
        .timestamp_ns = 1500
    };

    auto events = engine.process_command(ioc_buy);
    ASSERT_EQ(events.size(), 2u);

    ASSERT_TRUE(std::holds_alternative<OrderExecutedEvent>(events[0]));
    const auto& fill = std::get<OrderExecutedEvent>(events[0]);
    EXPECT_EQ(fill.exec_price, Price{100});
    EXPECT_EQ(fill.exec_qty, Qty{20});
    EXPECT_EQ(fill.maker_order_id, OrderId{1});

    ASSERT_TRUE(std::holds_alternative<OrderCancelledEvent>(events[1]));
    const auto& cancel = std::get<OrderCancelledEvent>(events[1]);
    EXPECT_EQ(cancel.order_id, OrderId{3});
    EXPECT_EQ(cancel.cancelled_qty, Qty{30});
    EXPECT_EQ(cancel.reason, CancelReason::IOCRemainder);

    EXPECT_FALSE(engine.book().has_order(OrderId{3}));
    EXPECT_EQ(*engine.book().best_ask(), Price{102});
    EXPECT_TRUE(engine.book().check_invariants().ok);
}

TEST(MatchingEngineTest, SellSideMultiLevelSweepAndRemainderResting) {
    MatchingEngine engine{INST};

    engine.process_command(make_limit(1, Side::Buy, 103, 15));
    engine.process_command(make_limit(2, Side::Buy, 102, 25));
    engine.process_command(make_limit(3, Side::Buy, 101, 30));

    auto events = engine.process_command(make_limit(4, Side::Sell, 102, 60));
    ASSERT_EQ(events.size(), 3u);

    const auto& fill1 = std::get<OrderExecutedEvent>(events[0]);
    EXPECT_EQ(fill1.exec_price, Price{103});
    EXPECT_EQ(fill1.exec_qty, Qty{15});
    EXPECT_EQ(fill1.taker_side, Side::Sell);

    const auto& fill2 = std::get<OrderExecutedEvent>(events[1]);
    EXPECT_EQ(fill2.exec_price, Price{102});
    EXPECT_EQ(fill2.exec_qty, Qty{25});

    ASSERT_TRUE(std::holds_alternative<OrderAcceptedEvent>(events[2]));
    const auto& acc = std::get<OrderAcceptedEvent>(events[2]);
    EXPECT_EQ(acc.order_id, OrderId{4});
    EXPECT_EQ(acc.price, Price{102});
    EXPECT_EQ(acc.qty, Qty{20});

    EXPECT_EQ(*engine.book().best_bid(), Price{101});
    EXPECT_EQ(*engine.book().best_ask(), Price{102});
    EXPECT_TRUE(engine.book().check_invariants().ok);
}

TEST(MatchingEngineTest, ModifyCrossingPartialFillRestsRemainder) {
    MatchingEngine engine{INST};

    engine.process_command(make_limit(1, Side::Sell, 105, 20));
    engine.process_command(make_limit(2, Side::Buy, 100, 50));

    auto events = engine.process_command(make_modify(2, 105, 50));
    ASSERT_EQ(events.size(), 2u);

    ASSERT_TRUE(std::holds_alternative<OrderExecutedEvent>(events[0]));
    const auto& fill = std::get<OrderExecutedEvent>(events[0]);
    EXPECT_EQ(fill.exec_price, Price{105});
    EXPECT_EQ(fill.exec_qty, Qty{20});
    EXPECT_EQ(fill.maker_order_id, OrderId{1});
    EXPECT_EQ(fill.taker_order_id, OrderId{2});

    ASSERT_TRUE(std::holds_alternative<OrderModifiedEvent>(events[1]));
    const auto& mod = std::get<OrderModifiedEvent>(events[1]);
    EXPECT_EQ(mod.order_id, OrderId{2});
    EXPECT_EQ(mod.new_price, Price{105});
    EXPECT_EQ(mod.new_qty, Qty{30});
    EXPECT_FALSE(mod.priority_preserved);

    EXPECT_EQ(*engine.book().best_bid(), Price{105});
    EXPECT_EQ(engine.book().depth_at(Side::Buy, Price{105}), Qty{30});
    EXPECT_FALSE(engine.book().best_ask().has_value());
    EXPECT_TRUE(engine.book().check_invariants().ok);
}

TEST(MatchingEngineTest, ReplayDeterminismAcrossIndependentEngines) {
    constexpr uint64_t SEED = 98765;
    std::mt19937_64 rng{SEED};
    std::uniform_int_distribution<int64_t> price_dist{96, 104};
    std::uniform_int_distribution<uint64_t> qty_dist{1, 40};
    std::uniform_int_distribution<int> side_dist{0, 1};
    std::uniform_int_distribution<int> op_dist{0, 9};

    std::vector<OrderCommand> commands;
    commands.reserve(1000);
    uint64_t next_oid = 1;
    for (int i = 0; i < 1000; ++i) {
        int op = op_dist(rng);
        if (op < 6) {
            Side s = (side_dist(rng) == 0) ? Side::Buy : Side::Sell;
            commands.emplace_back(make_limit(next_oid++, s, price_dist(rng), qty_dist(rng)));
        } else if (op < 8) {
            Side s = (side_dist(rng) == 0) ? Side::Buy : Side::Sell;
            commands.emplace_back(make_market(next_oid++, s, qty_dist(rng)));
        } else if (op == 8 && next_oid > 1) {
            std::uniform_int_distribution<uint64_t> oid_dist{1, next_oid - 1};
            commands.emplace_back(make_cancel(oid_dist(rng)));
        } else if (next_oid > 1) {
            std::uniform_int_distribution<uint64_t> oid_dist{1, next_oid - 1};
            commands.emplace_back(make_modify(oid_dist(rng), price_dist(rng), qty_dist(rng)));
        }
    }

    MatchingEngine engine_a{INST};
    MatchingEngine engine_b{INST};
    std::vector<EngineEvent> events_a;
    std::vector<EngineEvent> events_b;

    for (const auto& cmd : commands) {
        engine_a.process_command(cmd, [&events_a](const EngineEvent& e) { events_a.push_back(e); });
        engine_b.process_command(cmd, [&events_b](const EngineEvent& e) { events_b.push_back(e); });
    }

    EXPECT_EQ(events_a, events_b);
    EXPECT_EQ(engine_a.current_seq_num(), engine_b.current_seq_num());
    EXPECT_EQ(engine_a.book().best_bid(), engine_b.book().best_bid());
    EXPECT_EQ(engine_a.book().best_ask(), engine_b.book().best_ask());
    EXPECT_EQ(engine_a.book().order_count(), engine_b.book().order_count());
}
