#pragma once

#include "orderbook/price_level.hpp"
#include "orderbook/order.hpp"
#include "core/types.hpp"
#include <map>
#include <unordered_map>
#include <optional>
#include <functional>
#include <string>
#include <cassert>

namespace lme::orderbook {

// ============================================================================
// BookSide - one side (Bid or Ask) of the order book
// ============================================================================
// Bids: sorted descending by price (std::greater<Price>) so begin() == best bid.
// Asks: sorted ascending by price (std::less<Price>)   so begin() == best ask.
//
// std::map chosen for the reference implementation because:
//  - Provides O(log L) insertion/deletion of price levels where L = # levels.
//  - begin() gives O(1) best price access.
//  - iterator stability on insertion/erase of other levels.
//  - Well-understood, bug-free semantics for the correctness baseline.
//
// This will be compared against a flat/pooled alternative in Phase 7.
// ============================================================================

template <typename Compare>
class BookSide {
public:
    using LevelMap  = std::map<core::Price, PriceLevel, Compare>;
    using LevelIter = typename LevelMap::iterator;

    // Each entry in the order-ID index tells us which price level an order
    // lives at and gives an iterator into that level's queue.
    struct OrderLocation {
        LevelIter           level_it;
        PriceLevel::Iterator order_it;
    };

    using OrderIndex = std::unordered_map<core::OrderId, OrderLocation>;

    // -----------------------------------------------------------------------
    // Mutating operations
    // -----------------------------------------------------------------------

    // Insert a new order.  Idempotent on price level creation.
    // Pre: no active order with this order_id exists in this side's index.
    PriceLevel::Iterator insert_order(Order order) {
        assert(order.is_valid());
        assert(!has_order(order.order_id) && "Duplicate order_id in BookSide");
        core::Price price = order.price;
        auto [level_it, inserted] = levels_.emplace(
            std::piecewise_construct,
            std::forward_as_tuple(price),
            std::forward_as_tuple(price)
        );
        PriceLevel::Iterator order_it = level_it->second.insert_order(std::move(order));
        order_index_[order_it->order_id] = OrderLocation{level_it, order_it};
        return order_it;
    }

    // Cancel a resting order by ID.
    // Returns the remaining qty at cancellation, or nullopt if not found.
    std::optional<core::Qty> cancel_order(core::OrderId order_id) {
        auto idx_it = order_index_.find(order_id);
        if (idx_it == order_index_.end()) return std::nullopt;

        // Copy out iterators before erasing the index entry; erasing idx_it
        // would invalidate any references into idx_it->second.
        LevelIter           level_it  = idx_it->second.level_it;
        PriceLevel::Iterator order_it = idx_it->second.order_it;
        core::Qty remaining = order_it->remaining_qty;

        order_index_.erase(idx_it);   // erase first; iterators copied above
        level_it->second.reduce_order(order_it, remaining);

        if (level_it->second.empty()) {
            levels_.erase(level_it);
        }
        return remaining;
    }

    // Reduce an order's quantity in place (priority-preserving modification).
    // The new_qty must be < current remaining qty and > 0.
    // Returns the new remaining qty on success, nullopt if order not found.
    std::optional<core::Qty> reduce_order_qty(core::OrderId order_id, core::Qty new_qty) {
        auto idx_it = order_index_.find(order_id);
        if (idx_it == order_index_.end()) return std::nullopt;

        auto& [level_it, order_it] = idx_it->second;
        assert(new_qty < order_it->remaining_qty);
        assert(new_qty > core::Qty::zero());

        core::Qty delta = order_it->remaining_qty - new_qty;
        level_it->second.reduce_order(order_it, delta);
        // Note: reduce_order only erases if remaining becomes 0, which it
        // won't because new_qty > 0 is enforced above.
        return new_qty;
    }

    // Fill qty from the front of the best price level.
    // Returns the qty actually filled from this resting order.
    // If the resting order is fully consumed, removes it from the level/index.
    // Caller must ensure the level at 'price' exists and is non-empty.
    core::Qty fill_front(core::Price price, core::Qty fill_qty) {
        auto level_it = levels_.find(price);
        assert(level_it != levels_.end() && "fill_front: price level must exist");
        assert(!level_it->second.empty() && "fill_front: price level must be non-empty");

        Order& front_order = level_it->second.front();
        core::OrderId oid = front_order.order_id;
        core::Qty actual_fill = (fill_qty < front_order.remaining_qty)
                                ? fill_qty
                                : front_order.remaining_qty;

        if (actual_fill == front_order.remaining_qty) {
            // Full fill: erase from index, then pop from level
            order_index_.erase(oid);
            level_it->second.pop_front();
            if (level_it->second.empty()) {
                levels_.erase(level_it);
            }
        } else {
            // Partial fill: update qty in place, iterator remains valid
            level_it->second.reduce_order(level_it->second.begin(), actual_fill);
        }
        return actual_fill;
    }

    // -----------------------------------------------------------------------
    // Query operations
    // -----------------------------------------------------------------------

    [[nodiscard]] bool has_order(core::OrderId id) const noexcept {
        return order_index_.count(id) > 0;
    }

    // Returns a const pointer to the order, or nullptr if not found.
    [[nodiscard]] const Order* find_order(core::OrderId id) const noexcept {
        auto it = order_index_.find(id);
        if (it == order_index_.end()) return nullptr;
        return &*it->second.order_it;
    }

    [[nodiscard]] bool empty() const noexcept { return levels_.empty(); }
    [[nodiscard]] std::size_t level_count() const noexcept { return levels_.size(); }

    // Best price on this side (lowest ask or highest bid), or nullopt.
    [[nodiscard]] std::optional<core::Price> best_price() const noexcept {
        if (levels_.empty()) return std::nullopt;
        return levels_.begin()->second.price();
    }

    // Best price level (const), or nullptr.
    [[nodiscard]] const PriceLevel* best_level() const noexcept {
        if (levels_.empty()) return nullptr;
        return &levels_.begin()->second;
    }

    [[nodiscard]] const LevelMap& levels() const noexcept { return levels_; }

    [[nodiscard]] std::size_t order_count() const noexcept {
        return order_index_.size();
    }

    // -----------------------------------------------------------------------
    // Invariant check
    // -----------------------------------------------------------------------

    // Returns empty string on success, or a description of the first violation.
    [[nodiscard]] std::string check_invariants() const {
        // I1: Every price-level's internal invariants hold.
        for (const auto& [price, level] : levels_) {
            if (!level.check_invariants()) {
                return "PriceLevel invariant violated at price " +
                       std::to_string(price.ticks());
            }
            if (level.empty()) {
                return "Empty price level found (should have been pruned) at price " +
                       std::to_string(price.ticks());
            }
        }

        // I2: order_index_ and levels_ agree on order count.
        std::size_t level_order_count = 0;
        for (const auto& [price, level] : levels_) {
            level_order_count += level.size();
        }
        if (level_order_count != order_index_.size()) {
            return "Order count mismatch: levels have " +
                   std::to_string(level_order_count) + " but index has " +
                   std::to_string(order_index_.size());
        }

        // I3: Every entry in the index resolves to a valid order in the correct level.
        for (const auto& [oid, loc] : order_index_) {
            if (loc.level_it == levels_.end()) {
                return "Index entry has invalid level iterator";
            }
            if (loc.order_it->order_id != oid) {
                return "Index entry order_id mismatch";
            }
            if (loc.order_it->price != loc.level_it->first) {
                return "Index entry: order price does not match level price";
            }
        }

        return {};  // empty string == no violation
    }

private:
    LevelMap   levels_;
    OrderIndex order_index_;
};

// ============================================================================
// Concrete side types
// ============================================================================

// BidSide: highest price first (best bid = begin())
using BidSide = BookSide<std::greater<core::Price>>;

// AskSide: lowest price first (best ask = begin())
using AskSide = BookSide<std::less<core::Price>>;

} // namespace lme::orderbook
