#pragma once

#include <cstdint>
#include <compare>
#include <string_view>
#include <ostream>
#include <limits>
#include <type_traits>

namespace lme::core {

// Strong typing wrapper for integral identifiers
template <typename Tag, typename T>
struct StrongId {
    using ValueType = T;
    T value{0};

    constexpr StrongId() noexcept = default;
    constexpr explicit StrongId(T val) noexcept : value(val) {}

    [[nodiscard]] constexpr T get() const noexcept { return value; }
    [[nodiscard]] constexpr explicit operator T() const noexcept { return value; }

    constexpr auto operator<=>(const StrongId&) const noexcept = default;
    constexpr bool operator==(const StrongId&) const noexcept = default;

    friend std::ostream& operator<<(std::ostream& os, const StrongId& id) {
        return os << id.value;
    }
};

struct OrderIdTag {};
struct SeqNumTag {};
struct InstrumentIdTag {};
struct ClientIdTag {};

using OrderId = StrongId<OrderIdTag, uint64_t>;
using SeqNum = StrongId<SeqNumTag, uint64_t>;
using InstrumentId = StrongId<InstrumentIdTag, uint32_t>;
using ClientId = StrongId<ClientIdTag, uint32_t>;
using TimestampNs = uint64_t;

// Price represented as discrete ticks (signed 64-bit integer)
// Prevents any floating point inaccuracies.
class Price {
public:
    using Rep = int64_t;

    constexpr Price() noexcept : ticks_(0) {}
    constexpr explicit Price(Rep ticks) noexcept : ticks_(ticks) {}

    [[nodiscard]] constexpr Rep ticks() const noexcept { return ticks_; }
    [[nodiscard]] constexpr explicit operator Rep() const noexcept { return ticks_; }

    [[nodiscard]] static constexpr Price min() noexcept {
        return Price(std::numeric_limits<Rep>::min());
    }
    [[nodiscard]] static constexpr Price max() noexcept {
        return Price(std::numeric_limits<Rep>::max());
    }
    [[nodiscard]] static constexpr Price zero() noexcept {
        return Price(0);
    }

    constexpr auto operator<=>(const Price&) const noexcept = default;
    constexpr bool operator==(const Price&) const noexcept = default;

    constexpr Price operator+(Price other) const noexcept {
        return Price(ticks_ + other.ticks_);
    }
    constexpr Price operator-(Price other) const noexcept {
        return Price(ticks_ - other.ticks_);
    }
    constexpr Price& operator+=(Price other) noexcept {
        ticks_ += other.ticks_;
        return *this;
    }
    constexpr Price& operator-=(Price other) noexcept {
        ticks_ -= other.ticks_;
        return *this;
    }

    constexpr Price operator-() const noexcept {
        return Price(-ticks_);
    }

    friend std::ostream& operator<<(std::ostream& os, Price p) {
        return os << p.ticks();
    }

private:
    Rep ticks_{0};
};

// Quantity represented as discrete units/shares/contracts (unsigned 64-bit integer)
class Qty {
public:
    using Rep = uint64_t;

    constexpr Qty() noexcept : lots_(0) {}
    constexpr explicit Qty(Rep lots) noexcept : lots_(lots) {}

    [[nodiscard]] constexpr Rep lots() const noexcept { return lots_; }
    [[nodiscard]] constexpr explicit operator Rep() const noexcept { return lots_; }

    [[nodiscard]] static constexpr Qty zero() noexcept {
        return Qty(0);
    }
    [[nodiscard]] static constexpr Qty max() noexcept {
        return Qty(std::numeric_limits<Rep>::max());
    }

    constexpr auto operator<=>(const Qty&) const noexcept = default;
    constexpr bool operator==(const Qty&) const noexcept = default;

    constexpr Qty operator+(Qty other) const noexcept {
        return Qty(lots_ + other.lots_);
    }
    constexpr Qty operator-(Qty other) const noexcept {
        return Qty(lots_ - other.lots_);
    }
    constexpr Qty& operator+=(Qty other) noexcept {
        lots_ += other.lots_;
        return *this;
    }
    constexpr Qty& operator-=(Qty other) noexcept {
        lots_ -= other.lots_;
        return *this;
    }

    friend std::ostream& operator<<(std::ostream& os, Qty q) {
        return os << q.lots();
    }

private:
    Rep lots_{0};
};

// Side enum
enum class Side : uint8_t {
    Buy = 1,
    Sell = 2
};

[[nodiscard]] constexpr Side opposite_side(Side side) noexcept {
    return (side == Side::Buy) ? Side::Sell : Side::Buy;
}

[[nodiscard]] constexpr std::string_view to_string(Side side) noexcept {
    switch (side) {
        case Side::Buy:  return "BUY";
        case Side::Sell: return "SELL";
    }
    return "UNKNOWN";
}

inline std::ostream& operator<<(std::ostream& os, Side side) {
    return os << to_string(side);
}

// OrderType enum
enum class OrderType : uint8_t {
    Limit = 1,
    Market = 2
};

[[nodiscard]] constexpr std::string_view to_string(OrderType type) noexcept {
    switch (type) {
        case OrderType::Limit:  return "LIMIT";
        case OrderType::Market: return "MARKET";
    }
    return "UNKNOWN";
}

inline std::ostream& operator<<(std::ostream& os, OrderType type) {
    return os << to_string(type);
}

// TimeInForce enum
enum class TimeInForce : uint8_t {
    GTC = 1, // Good 'Til Cancel
    IOC = 2  // Immediate Or Cancel
};

[[nodiscard]] constexpr std::string_view to_string(TimeInForce tif) noexcept {
    switch (tif) {
        case TimeInForce::GTC: return "GTC";
        case TimeInForce::IOC: return "IOC";
    }
    return "UNKNOWN";
}

inline std::ostream& operator<<(std::ostream& os, TimeInForce tif) {
    return os << to_string(tif);
}

// Rejection reasons
enum class RejectReason : uint8_t {
    None = 0,
    InvalidPrice = 1,
    InvalidQty = 2,
    DuplicateOrderId = 3,
    OrderNotFound = 4,
    CrossedBook = 5,
    RiskLimitExceeded = 6,
    InstrumentNotFound = 7,
    MarketOrderNoLiquidity = 8,
    OrderAlreadyClosed = 9
};

[[nodiscard]] constexpr std::string_view to_string(RejectReason reason) noexcept {
    switch (reason) {
        case RejectReason::None:                   return "NONE";
        case RejectReason::InvalidPrice:           return "INVALID_PRICE";
        case RejectReason::InvalidQty:             return "INVALID_QTY";
        case RejectReason::DuplicateOrderId:       return "DUPLICATE_ORDER_ID";
        case RejectReason::OrderNotFound:          return "ORDER_NOT_FOUND";
        case RejectReason::CrossedBook:            return "CROSSED_BOOK";
        case RejectReason::RiskLimitExceeded:      return "RISK_LIMIT_EXCEEDED";
        case RejectReason::InstrumentNotFound:     return "INSTRUMENT_NOT_FOUND";
        case RejectReason::MarketOrderNoLiquidity: return "MARKET_ORDER_NO_LIQUIDITY";
        case RejectReason::OrderAlreadyClosed:     return "ORDER_ALREADY_CLOSED";
    }
    return "UNKNOWN";
}

inline std::ostream& operator<<(std::ostream& os, RejectReason reason) {
    return os << to_string(reason);
}

// Cancellation reasons
enum class CancelReason : uint8_t {
    UserRequested = 1,
    IOCRemainder = 2,
    RiskTriggered = 3
};

[[nodiscard]] constexpr std::string_view to_string(CancelReason reason) noexcept {
    switch (reason) {
        case CancelReason::UserRequested: return "USER_REQUESTED";
        case CancelReason::IOCRemainder:  return "IOC_REMAINDER";
        case CancelReason::RiskTriggered: return "RISK_TRIGGERED";
    }
    return "UNKNOWN";
}

inline std::ostream& operator<<(std::ostream& os, CancelReason reason) {
    return os << to_string(reason);
}

// Compile-time checks for standard layout & trivial copyability (essential for low latency)
static_assert(std::is_trivially_copyable_v<OrderId>, "OrderId must be trivially copyable");
static_assert(std::is_trivially_copyable_v<SeqNum>, "SeqNum must be trivially copyable");
static_assert(std::is_trivially_copyable_v<Price>, "Price must be trivially copyable");
static_assert(std::is_trivially_copyable_v<Qty>, "Qty must be trivially copyable");
static_assert(std::is_standard_layout_v<Price>, "Price must have standard layout");
static_assert(std::is_standard_layout_v<Qty>, "Qty must have standard layout");

} // namespace lme::core

// Hash specializations for use in hash maps
namespace std {
    template <>
    struct hash<lme::core::OrderId> {
        size_t operator()(lme::core::OrderId id) const noexcept {
            return std::hash<uint64_t>{}(id.get());
        }
    };

    template <>
    struct hash<lme::core::Price> {
        size_t operator()(lme::core::Price p) const noexcept {
            return std::hash<int64_t>{}(p.ticks());
        }
    };

    template <>
    struct hash<lme::core::InstrumentId> {
        size_t operator()(lme::core::InstrumentId id) const noexcept {
            return std::hash<uint32_t>{}(id.get());
        }
    };
}
