#include <gtest/gtest.h>
#include "core/types.hpp"
#include "core/events.hpp"
#include <unordered_map>
#include <sstream>

using namespace lme::core;

TEST(PriceTest, DefaultAndExplicitConstruction) {
    constexpr Price p0;
    static_assert(p0.ticks() == 0);
    EXPECT_EQ(p0.ticks(), 0);

    constexpr Price p100{100};
    static_assert(p100.ticks() == 100);
    EXPECT_EQ(p100.ticks(), 100);

    constexpr Price p_neg{-50};
    EXPECT_EQ(p_neg.ticks(), -50);
}

TEST(PriceTest, Comparisons) {
    constexpr Price p1{100};
    constexpr Price p2{200};
    constexpr Price p3{100};

    EXPECT_LT(p1, p2);
    EXPECT_LE(p1, p2);
    EXPECT_LE(p1, p3);
    EXPECT_EQ(p1, p3);
    EXPECT_GT(p2, p1);
    EXPECT_GE(p2, p1);
    EXPECT_NE(p1, p2);
}

TEST(PriceTest, ArithmeticOperations) {
    Price p1{150};
    Price p2{50};

    EXPECT_EQ((p1 + p2).ticks(), 200);
    EXPECT_EQ((p1 - p2).ticks(), 100);
    EXPECT_EQ((-p1).ticks(), -150);

    p1 += Price{25};
    EXPECT_EQ(p1.ticks(), 175);

    p1 -= Price{75};
    EXPECT_EQ(p1.ticks(), 100);
}

TEST(PriceTest, StreamingOutputAndHash) {
    Price p{12345};
    std::ostringstream oss;
    oss << p;
    EXPECT_EQ(oss.str(), "12345");

    std::unordered_map<Price, int> price_map;
    price_map[Price{100}] = 1;
    price_map[Price{200}] = 2;
    EXPECT_EQ(price_map[Price{100}], 1);
    EXPECT_EQ(price_map[Price{200}], 2);
    EXPECT_EQ(price_map.size(), 2u);
}

TEST(QtyTest, BasicOperations) {
    constexpr Qty q0;
    EXPECT_EQ(q0.lots(), 0u);

    constexpr Qty q100{100};
    constexpr Qty q50{50};

    EXPECT_EQ((q100 + q50).lots(), 150u);
    EXPECT_EQ((q100 - q50).lots(), 50u);

    Qty q{10};
    q += Qty{5};
    EXPECT_EQ(q.lots(), 15u);
    q -= Qty{3};
    EXPECT_EQ(q.lots(), 12u);

    std::ostringstream oss;
    oss << q;
    EXPECT_EQ(oss.str(), "12");
}

TEST(StrongIdTest, TypeSafetyAndContainers) {
    OrderId o1{1001};
    OrderId o2{1002};
    OrderId o3{1001};

    EXPECT_EQ(o1, o3);
    EXPECT_NE(o1, o2);
    EXPECT_LT(o1, o2);

    std::unordered_map<OrderId, std::string> order_lookup;
    order_lookup[o1] = "order_1";
    order_lookup[o2] = "order_2";
    EXPECT_EQ(order_lookup[o1], "order_1");
    EXPECT_EQ(order_lookup[o2], "order_2");

    InstrumentId inst1{42};
    InstrumentId inst2{42};
    EXPECT_EQ(inst1, inst2);
}

TEST(EnumTest, SideOperations) {
    EXPECT_EQ(opposite_side(Side::Buy), Side::Sell);
    EXPECT_EQ(opposite_side(Side::Sell), Side::Buy);

    EXPECT_EQ(to_string(Side::Buy), "BUY");
    EXPECT_EQ(to_string(Side::Sell), "SELL");

    std::ostringstream oss;
    oss << Side::Buy << " " << Side::Sell;
    EXPECT_EQ(oss.str(), "BUY SELL");
}

TEST(EnumTest, StringConversions) {
    EXPECT_EQ(to_string(OrderType::Limit), "LIMIT");
    EXPECT_EQ(to_string(OrderType::Market), "MARKET");

    EXPECT_EQ(to_string(TimeInForce::GTC), "GTC");
    EXPECT_EQ(to_string(TimeInForce::IOC), "IOC");

    EXPECT_EQ(to_string(RejectReason::InvalidPrice), "INVALID_PRICE");
    EXPECT_EQ(to_string(RejectReason::DuplicateOrderId), "DUPLICATE_ORDER_ID");

    EXPECT_EQ(to_string(CancelReason::UserRequested), "USER_REQUESTED");
    EXPECT_EQ(to_string(CancelReason::IOCRemainder), "IOC_REMAINDER");
}

TEST(EventTest, MemoryPropertiesAndLayout) {
    // Verify memory characteristics required for high-throughput zero-copy processing
    static_assert(std::is_trivially_copyable_v<OrderAcceptedEvent>);
    static_assert(std::is_trivially_copyable_v<OrderExecutedEvent>);
    static_assert(std::is_trivially_copyable_v<OrderCancelledEvent>);
    static_assert(std::is_trivially_copyable_v<OrderModifiedEvent>);
    static_assert(std::is_trivially_copyable_v<OrderRejectedEvent>);

    // Ensure structures are compactly bounded (each event under 64 bytes = single cache line)
    EXPECT_LE(sizeof(OrderAcceptedEvent), 64u);
    EXPECT_LE(sizeof(OrderExecutedEvent), 64u);
    EXPECT_LE(sizeof(OrderCancelledEvent), 64u);
    EXPECT_LE(sizeof(OrderModifiedEvent), 64u);
    EXPECT_LE(sizeof(OrderRejectedEvent), 64u);
}

TEST(EventTest, VariantUsage) {
    OrderExecutedEvent exec{
        .seq_num = SeqNum{1},
        .timestamp_ns = 1000000,
        .taker_order_id = OrderId{101},
        .maker_order_id = OrderId{102},
        .exec_price = Price{5000},
        .exec_qty = Qty{10},
        .maker_remaining_qty = Qty{90},
        .instrument_id = InstrumentId{1},
        .taker_side = Side::Buy
    };

    EngineEvent event = exec;
    EXPECT_TRUE(std::holds_alternative<OrderExecutedEvent>(event));

    const auto& extracted = std::get<OrderExecutedEvent>(event);
    EXPECT_EQ(extracted.exec_price, Price{5000});
    EXPECT_EQ(extracted.exec_qty, Qty{10});
    EXPECT_EQ(extracted.taker_side, Side::Buy);
}
