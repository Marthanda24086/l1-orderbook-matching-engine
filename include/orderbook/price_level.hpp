#pragma once

#include "orderbook/order.hpp"
#include "core/types.hpp"
#include <list>
#include <stdexcept>

namespace lme::orderbook {

// ============================================================================
// PriceLevel - all resting orders at one price on one side
// ============================================================================
// Invariants maintained by this class:
//  I1. total_qty == sum of remaining_qty of every order in the queue.
//  I2. Every order in the queue satisfies order.is_valid() (qty > 0).
//  I3. Order of the queue is insertion order (time priority).
// ============================================================================

class PriceLevel {
public:
    using Queue     = std::list<Order>;
    using Iterator  = Queue::iterator;
    using ConstIterator = Queue::const_iterator;

    explicit PriceLevel(core::Price price) noexcept : price_(price) {}

    // Non-copyable, movable
    PriceLevel(const PriceLevel&) = delete;
    PriceLevel& operator=(const PriceLevel&) = delete;
    PriceLevel(PriceLevel&&) noexcept = default;
    PriceLevel& operator=(PriceLevel&&) noexcept = default;

    // -----------------------------------------------------------------------
    // Mutating operations
    // -----------------------------------------------------------------------

    // Insert an order at the tail of this level's FIFO queue.
    // Returns an iterator to the newly inserted element.
    Iterator insert_order(Order order) {
        assert(order.price == price_ && "Order price must match price level");
        assert(order.is_valid() && "Inserted order must have positive qty");
        total_qty_ += order.remaining_qty;
        orders_.push_back(std::move(order));
        return std::prev(orders_.end());
    }

    // Reduce or remove a specific order (identified by its list iterator).
    // Reduction of quantity: retains priority (iterator remains valid).
    // Removal: iterator is invalidated; call with reduce_qty == remaining_qty.
    // Returns the qty actually reduced (== min(reduce_qty, order.remaining_qty)).
    core::Qty reduce_order(Iterator it, core::Qty reduce_qty) {
        assert(reduce_qty > core::Qty::zero() && "reduce_qty must be positive");
        assert(it != orders_.end() && "Iterator must be valid");
        assert(reduce_qty <= it->remaining_qty && "Cannot reduce by more than remaining");

        it->remaining_qty -= reduce_qty;
        total_qty_ -= reduce_qty;

        if (it->remaining_qty == core::Qty::zero()) {
            orders_.erase(it);
        }
        return reduce_qty;
    }

    // Fully remove the order at the front of the queue (oldest = best priority).
    // Caller must ensure the level is non-empty.
    void pop_front() {
        assert(!orders_.empty() && "Cannot pop from empty price level");
        total_qty_ -= orders_.front().remaining_qty;
        orders_.pop_front();
    }

    // -----------------------------------------------------------------------
    // Query operations
    // -----------------------------------------------------------------------

    [[nodiscard]] core::Price      price()     const noexcept { return price_; }
    [[nodiscard]] core::Qty        total_qty() const noexcept { return total_qty_; }
    [[nodiscard]] bool             empty()     const noexcept { return orders_.empty(); }
    [[nodiscard]] std::size_t      size()      const noexcept { return orders_.size(); }

    [[nodiscard]] Order&       front()       { return orders_.front(); }
    [[nodiscard]] const Order& front() const { return orders_.front(); }

    [[nodiscard]] Iterator      begin()  noexcept { return orders_.begin(); }
    [[nodiscard]] Iterator      end()    noexcept { return orders_.end(); }
    [[nodiscard]] ConstIterator begin()  const noexcept { return orders_.begin(); }
    [[nodiscard]] ConstIterator end()    const noexcept { return orders_.end(); }
    [[nodiscard]] ConstIterator cbegin() const noexcept { return orders_.cbegin(); }
    [[nodiscard]] ConstIterator cend()   const noexcept { return orders_.cend(); }

    // -----------------------------------------------------------------------
    // Invariant check (used in testing and debug mode)
    // -----------------------------------------------------------------------

    [[nodiscard]] bool check_invariants() const noexcept {
        core::Qty computed_qty = core::Qty::zero();
        for (const auto& order : orders_) {
            if (!order.is_valid())       return false;
            if (order.price != price_)   return false;
            computed_qty += order.remaining_qty;
        }
        return computed_qty == total_qty_;
    }

private:
    core::Price price_;
    core::Qty   total_qty_{core::Qty::zero()};
    Queue       orders_;
};

} // namespace lme::orderbook
