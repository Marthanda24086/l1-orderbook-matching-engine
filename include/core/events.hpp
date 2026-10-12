#pragma once

#include "core/types.hpp"
#include <variant>

namespace lme::core {

// ============================================================================
// Input Commands to Matching Engine
// ============================================================================

struct NewOrderCommand {
    OrderId order_id{0};
    ClientId client_id{0};
    InstrumentId instrument_id{0};
    Side side{Side::Buy};
    OrderType order_type{OrderType::Limit};
    Price price{Price::zero()};
    Qty qty{Qty::zero()};
    TimeInForce time_in_force{TimeInForce::GTC};
    TimestampNs timestamp_ns{0};

    constexpr auto operator<=>(const NewOrderCommand&) const noexcept = default;
};

struct CancelOrderCommand {
    OrderId order_id{0};
    ClientId client_id{0};
    InstrumentId instrument_id{0};
    TimestampNs timestamp_ns{0};

    constexpr auto operator<=>(const CancelOrderCommand&) const noexcept = default;
};

struct ModifyOrderCommand {
    OrderId order_id{0};
    ClientId client_id{0};
    InstrumentId instrument_id{0};
    Price new_price{Price::zero()};
    Qty new_qty{Qty::zero()};
    TimestampNs timestamp_ns{0};

    constexpr auto operator<=>(const ModifyOrderCommand&) const noexcept = default;
};

using OrderCommand = std::variant<NewOrderCommand, CancelOrderCommand, ModifyOrderCommand>;

// ============================================================================
// Output Events Emitted by Matching Engine
// ============================================================================

enum class EventType : uint8_t {
    OrderAccepted = 1,
    OrderExecuted = 2,
    OrderCancelled = 3,
    OrderModified = 4,
    OrderRejected = 5
};

[[nodiscard]] constexpr std::string_view to_string(EventType type) noexcept {
    switch (type) {
        case EventType::OrderAccepted:  return "ORDER_ACCEPTED";
        case EventType::OrderExecuted:  return "ORDER_EXECUTED";
        case EventType::OrderCancelled: return "ORDER_CANCELLED";
        case EventType::OrderModified:  return "ORDER_MODIFIED";
        case EventType::OrderRejected:  return "ORDER_REJECTED";
    }
    return "UNKNOWN";
}

inline std::ostream& operator<<(std::ostream& os, EventType type) {
    return os << to_string(type);
}

struct OrderAcceptedEvent {
    SeqNum seq_num{0};
    TimestampNs timestamp_ns{0};
    OrderId order_id{0};
    Price price{Price::zero()};
    Qty qty{Qty::zero()};
    ClientId client_id{0};
    InstrumentId instrument_id{0};
    Side side{Side::Buy};
    OrderType order_type{OrderType::Limit};

    constexpr auto operator<=>(const OrderAcceptedEvent&) const noexcept = default;
};

struct OrderExecutedEvent {
    SeqNum seq_num{0};
    TimestampNs timestamp_ns{0};
    OrderId taker_order_id{0};
    OrderId maker_order_id{0};
    Price exec_price{Price::zero()};
    Qty exec_qty{Qty::zero()};
    Qty maker_remaining_qty{Qty::zero()};
    InstrumentId instrument_id{0};
    Side taker_side{Side::Buy};

    constexpr auto operator<=>(const OrderExecutedEvent&) const noexcept = default;
};

struct OrderCancelledEvent {
    SeqNum seq_num{0};
    TimestampNs timestamp_ns{0};
    OrderId order_id{0};
    InstrumentId instrument_id{0};
    Qty cancelled_qty{Qty::zero()};
    CancelReason reason{CancelReason::UserRequested};

    constexpr auto operator<=>(const OrderCancelledEvent&) const noexcept = default;
};

struct OrderModifiedEvent {
    SeqNum seq_num{0};
    TimestampNs timestamp_ns{0};
    OrderId order_id{0};
    InstrumentId instrument_id{0};
    Price new_price{Price::zero()};
    Qty new_qty{Qty::zero()};
    bool priority_preserved{false};

    constexpr auto operator<=>(const OrderModifiedEvent&) const noexcept = default;
};

struct OrderRejectedEvent {
    SeqNum seq_num{0};
    TimestampNs timestamp_ns{0};
    OrderId order_id{0};
    ClientId client_id{0};
    InstrumentId instrument_id{0};
    RejectReason reason{RejectReason::None};

    constexpr auto operator<=>(const OrderRejectedEvent&) const noexcept = default;
};

using EngineEvent = std::variant<
    OrderAcceptedEvent,
    OrderExecutedEvent,
    OrderCancelledEvent,
    OrderModifiedEvent,
    OrderRejectedEvent
>;

// Strict compile-time checks for cache-friendliness & zero-copy transfer
static_assert(std::is_trivially_copyable_v<NewOrderCommand>, "NewOrderCommand must be trivially copyable");
static_assert(std::is_trivially_copyable_v<CancelOrderCommand>, "CancelOrderCommand must be trivially copyable");
static_assert(std::is_trivially_copyable_v<ModifyOrderCommand>, "ModifyOrderCommand must be trivially copyable");

static_assert(std::is_trivially_copyable_v<OrderAcceptedEvent>, "OrderAcceptedEvent must be trivially copyable");
static_assert(std::is_trivially_copyable_v<OrderExecutedEvent>, "OrderExecutedEvent must be trivially copyable");
static_assert(std::is_trivially_copyable_v<OrderCancelledEvent>, "OrderCancelledEvent must be trivially copyable");
static_assert(std::is_trivially_copyable_v<OrderModifiedEvent>, "OrderModifiedEvent must be trivially copyable");
static_assert(std::is_trivially_copyable_v<OrderRejectedEvent>, "OrderRejectedEvent must be trivially copyable");

static_assert(std::is_standard_layout_v<OrderAcceptedEvent>, "OrderAcceptedEvent must have standard layout");
static_assert(std::is_standard_layout_v<OrderExecutedEvent>, "OrderExecutedEvent must have standard layout");
static_assert(std::is_standard_layout_v<OrderCancelledEvent>, "OrderCancelledEvent must have standard layout");
static_assert(std::is_standard_layout_v<OrderModifiedEvent>, "OrderModifiedEvent must have standard layout");
static_assert(std::is_standard_layout_v<OrderRejectedEvent>, "OrderRejectedEvent must have standard layout");

} // namespace lme::core
