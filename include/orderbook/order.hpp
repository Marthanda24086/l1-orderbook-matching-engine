#pragma once

#include "core/types.hpp"
#include <list>
#include <cassert>

namespace lme::orderbook {

// ============================================================================
// Order - represents one resting order on the book
// ============================================================================
// An Order object lives in a price-level FIFO queue (std::list<Order>).
// The order-ID index stores an iterator into that list, enabling O(1) removal.
// Fields are ordered by descending alignment to avoid padding.
// ============================================================================

struct Order {
    core::OrderId   order_id;
    core::Price     price;
    core::Qty       remaining_qty;
    core::Qty       original_qty;
    core::SeqNum    seq_num;         // time-priority key within price level
    core::InstrumentId instrument_id;
    core::ClientId  client_id;
    core::Side      side;
    core::OrderType order_type;
    core::TimeInForce time_in_force;

    // Invariant: a resting order must always have positive remaining quantity.
    [[nodiscard]] bool is_valid() const noexcept {
        return remaining_qty > core::Qty::zero();
    }
};

static_assert(std::is_default_constructible_v<Order>);

} // namespace lme::orderbook
