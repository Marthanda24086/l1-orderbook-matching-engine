#pragma once

#include "orderbook/book_side.hpp"
#include "orderbook/order.hpp"
#include "core/types.hpp"
#include "core/events.hpp"
#include <optional>
#include <string>
#include <cassert>

namespace lme::orderbook {

// ============================================================================
// OrderBook - two-sided limit order book for a single instrument
// ============================================================================
// Responsibilities:
//  - Maintaining the Bid side and Ask side independently.
//  - Providing a clean API for the matching engine to call.
//  - Enforcing that no operation produces a crossed book.
//
// The matching engine (Phase 3) drives matching logic; the order book only
// manages storage, lookups, and structural invariants.
// ============================================================================

class OrderBook {
public:
    explicit OrderBook(core::InstrumentId instrument_id) noexcept
        : instrument_id_(instrument_id) {}

    // Non-copyable — each book is an independent mutable resource.
    OrderBook(const OrderBook&) = delete;
    OrderBook& operator=(const OrderBook&) = delete;
    OrderBook(OrderBook&&) noexcept = default;
    OrderBook& operator=(OrderBook&&) noexcept = default;

    // -----------------------------------------------------------------------
    // Insertion
    // -----------------------------------------------------------------------

    // Add a resting order to the correct side.
    // Pre: no active order with the same order_id is resting on this book.
    // Pre: order.side must be Buy or Sell.
    void add_order(Order order) {
        assert(order.instrument_id == instrument_id_ && "InstrumentId mismatch");
        assert(order.is_valid() && "Order must have positive qty");
        assert(!has_order(order.order_id) && "Duplicate order_id in OrderBook");
        if (order.side == core::Side::Buy) {
            bids_.insert_order(std::move(order));
        } else {
            asks_.insert_order(std::move(order));
        }
    }

    // -----------------------------------------------------------------------
    // Cancellation
    // -----------------------------------------------------------------------

    // Cancel a resting order by ID.  Searches both sides.
    // Returns: { side, cancelled_qty } on success, nullopt if not found.
    struct CancelResult {
        core::Side side;
        core::Qty  cancelled_qty;
    };
    [[nodiscard]] std::optional<CancelResult> cancel_order(core::OrderId order_id) {
        if (auto qty = bids_.cancel_order(order_id)) {
            return CancelResult{core::Side::Buy, *qty};
        }
        if (auto qty = asks_.cancel_order(order_id)) {
            return CancelResult{core::Side::Sell, *qty};
        }
        return std::nullopt;
    }

    // -----------------------------------------------------------------------
    // Priority-preserving quantity reduction
    // -----------------------------------------------------------------------

    // Reduce the quantity of a resting order without changing its time priority.
    // new_qty must be strictly less than the current remaining quantity and > 0.
    // Returns the new remaining qty on success, nullopt if not found.
    [[nodiscard]] std::optional<core::Qty> reduce_order_qty(
        core::OrderId order_id, core::Qty new_qty)
    {
        if (auto result = bids_.reduce_order_qty(order_id, new_qty)) return result;
        if (auto result = asks_.reduce_order_qty(order_id, new_qty)) return result;
        return std::nullopt;
    }

    // -----------------------------------------------------------------------
    // Queries
    // -----------------------------------------------------------------------

    [[nodiscard]] core::InstrumentId instrument_id() const noexcept {
        return instrument_id_;
    }

    [[nodiscard]] std::optional<core::Price> best_bid() const noexcept {
        return bids_.best_price();
    }

    [[nodiscard]] std::optional<core::Price> best_ask() const noexcept {
        return asks_.best_price();
    }

    // Returns nullopt if either side is empty (no spread computable).
    [[nodiscard]] std::optional<core::Price> spread() const noexcept {
        auto bid = bids_.best_price();
        auto ask = asks_.best_price();
        if (!bid || !ask) return std::nullopt;
        return *ask - *bid;
    }

    [[nodiscard]] bool has_order(core::OrderId id) const noexcept {
        return bids_.has_order(id) || asks_.has_order(id);
    }

    [[nodiscard]] const Order* find_order(core::OrderId id) const noexcept {
        if (const Order* o = bids_.find_order(id)) return o;
        return asks_.find_order(id);
    }

    // Best bid level (const ptr, nullptr if empty).
    [[nodiscard]] const PriceLevel* best_bid_level() const noexcept {
        return bids_.best_level();
    }

    // Best ask level (const ptr, nullptr if empty).
    [[nodiscard]] const PriceLevel* best_ask_level() const noexcept {
        return asks_.best_level();
    }

    // Total resting orders across both sides.
    [[nodiscard]] std::size_t order_count() const noexcept {
        return bids_.order_count() + asks_.order_count();
    }

    // Depth at a specific price level on either side.
    [[nodiscard]] std::optional<core::Qty> depth_at(core::Side side, core::Price price) const noexcept {
        if (side == core::Side::Buy) {
            const auto& levels = bids_.levels();
            auto it = levels.find(price);
            if (it == levels.end()) return std::nullopt;
            return it->second.total_qty();
        } else {
            const auto& levels = asks_.levels();
            auto it = levels.find(price);
            if (it == levels.end()) return std::nullopt;
            return it->second.total_qty();
        }
    }

    // -----------------------------------------------------------------------
    // Direct access for the matching engine
    // -----------------------------------------------------------------------

    [[nodiscard]] BidSide&       bids()       noexcept { return bids_; }
    [[nodiscard]] const BidSide& bids() const noexcept { return bids_; }
    [[nodiscard]] AskSide&       asks()       noexcept { return asks_; }
    [[nodiscard]] const AskSide& asks() const noexcept { return asks_; }

    // -----------------------------------------------------------------------
    // Invariant verification (used in debug builds and tests)
    // -----------------------------------------------------------------------

    struct InvariantReport {
        bool   ok{true};
        std::string violation;
    };

    [[nodiscard]] InvariantReport check_invariants() const {
        // Both sides pass their own structural checks.
        if (auto msg = bids_.check_invariants(); !msg.empty()) {
            return {false, "Bid side: " + msg};
        }
        if (auto msg = asks_.check_invariants(); !msg.empty()) {
            return {false, "Ask side: " + msg};
        }

        // I: After any completed matching operation the book must not be crossed.
        // (best_bid < best_ask at all times; equality is also illegal.)
        auto bid = bids_.best_price();
        auto ask = asks_.best_price();
        if (bid && ask && *bid >= *ask) {
            return {false,
                    "Book is crossed or locked: best_bid=" +
                    std::to_string(bid->ticks()) +
                    " best_ask=" + std::to_string(ask->ticks())};
        }

        return {true, {}};
    }

private:
    core::InstrumentId instrument_id_;
    BidSide            bids_;
    AskSide            asks_;
};

} // namespace lme::orderbook
