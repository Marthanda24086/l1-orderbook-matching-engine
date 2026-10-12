#pragma once

#include "orderbook/order_book.hpp"
#include "core/types.hpp"
#include "core/events.hpp"
#include <vector>
#include <algorithm>
#include <cassert>

namespace lme::matching {

// ============================================================================
// MatchingEngine - Deterministic Price-Time Priority Matching Engine
// ============================================================================
// Responsibilities:
//  - Validation of incoming order commands.
//  - Deterministic event sequencing (SeqNum increments for every output event).
//  - Price-time priority matching execution against resting book liquidity.
//  - Maker vs. Taker fill attribution (trade price is always resting maker price).
//  - Market order execution and IOC remainder cancellation.
//  - Priority-preserving quantity reduction vs. cancel-and-replace modification.
//  - Invariant preservation: book is never left crossed or locked.
// ============================================================================

class MatchingEngine {
public:
    explicit MatchingEngine(core::InstrumentId instrument_id)
        : instrument_id_(instrument_id),
          book_(instrument_id) {}

    // Non-copyable, movable
    MatchingEngine(const MatchingEngine&) = delete;
    MatchingEngine& operator=(const MatchingEngine&) = delete;
    MatchingEngine(MatchingEngine&&) noexcept = default;
    MatchingEngine& operator=(MatchingEngine&&) noexcept = default;

    // -----------------------------------------------------------------------
    // Core Command Processing with Zero-Allocation Event Sink
    // -----------------------------------------------------------------------
    // EventHandler must be a callable accepting `const core::EngineEvent&`.
    template <typename EventHandler>
    void process_command(const core::OrderCommand& cmd, EventHandler&& on_event) {
        std::visit([this, &on_event](const auto& concrete_cmd) {
            using T = std::decay_t<decltype(concrete_cmd)>;
            if constexpr (std::is_same_v<T, core::NewOrderCommand>) {
                handle_new_order(concrete_cmd, on_event);
            } else if constexpr (std::is_same_v<T, core::CancelOrderCommand>) {
                handle_cancel_order(concrete_cmd, on_event);
            } else if constexpr (std::is_same_v<T, core::ModifyOrderCommand>) {
                handle_modify_order(concrete_cmd, on_event);
            }
        }, cmd);

        // Verification of invariant in debug mode: book must never be crossed
        assert(book_.check_invariants().ok && "MatchingEngine invariant violated");
    }

    // Convenience method returning vector of emitted events
    std::vector<core::EngineEvent> process_command(const core::OrderCommand& cmd) {
        std::vector<core::EngineEvent> events;
        process_command(cmd, [&events](const core::EngineEvent& evt) {
            events.push_back(evt);
        });
        return events;
    }

    // -----------------------------------------------------------------------
    // Queries
    // -----------------------------------------------------------------------
    [[nodiscard]] core::InstrumentId instrument_id() const noexcept {
        return instrument_id_;
    }

    [[nodiscard]] const orderbook::OrderBook& book() const noexcept {
        return book_;
    }

    [[nodiscard]] orderbook::OrderBook& book() noexcept {
        return book_;
    }

    [[nodiscard]] core::SeqNum current_seq_num() const noexcept {
        return seq_num_;
    }

private:
    [[nodiscard]] core::SeqNum next_seq() noexcept {
        core::SeqNum s = seq_num_;
        seq_num_ = core::SeqNum{seq_num_.get() + 1};
        return s;
    }

    // -----------------------------------------------------------------------
    // Command Handlers
    // -----------------------------------------------------------------------

    template <typename EventHandler>
    void handle_new_order(const core::NewOrderCommand& cmd, EventHandler&& on_event) {
        // Validation: Instrument matching
        if (cmd.instrument_id != instrument_id_) {
            on_event(core::OrderRejectedEvent{
                .seq_num = next_seq(),
                .timestamp_ns = cmd.timestamp_ns,
                .order_id = cmd.order_id,
                .client_id = cmd.client_id,
                .instrument_id = cmd.instrument_id,
                .reason = core::RejectReason::InstrumentNotFound
            });
            return;
        }

        // Validation: Quantity > 0
        if (cmd.qty == core::Qty::zero()) {
            on_event(core::OrderRejectedEvent{
                .seq_num = next_seq(),
                .timestamp_ns = cmd.timestamp_ns,
                .order_id = cmd.order_id,
                .client_id = cmd.client_id,
                .instrument_id = cmd.instrument_id,
                .reason = core::RejectReason::InvalidQty
            });
            return;
        }

        // Validation: Limit price > 0
        if (cmd.order_type == core::OrderType::Limit && cmd.price <= core::Price::zero()) {
            on_event(core::OrderRejectedEvent{
                .seq_num = next_seq(),
                .timestamp_ns = cmd.timestamp_ns,
                .order_id = cmd.order_id,
                .client_id = cmd.client_id,
                .instrument_id = cmd.instrument_id,
                .reason = core::RejectReason::InvalidPrice
            });
            return;
        }

        // Validation: Duplicate Order ID
        if (book_.has_order(cmd.order_id)) {
            on_event(core::OrderRejectedEvent{
                .seq_num = next_seq(),
                .timestamp_ns = cmd.timestamp_ns,
                .order_id = cmd.order_id,
                .client_id = cmd.client_id,
                .instrument_id = cmd.instrument_id,
                .reason = core::RejectReason::DuplicateOrderId
            });
            return;
        }

        // Matching & Execution phase
        core::Qty remaining_qty = cmd.qty;
        match_order(cmd, remaining_qty, on_event);

        // Remainder handling
        if (remaining_qty > core::Qty::zero()) {
            if (cmd.order_type == core::OrderType::Limit && cmd.time_in_force != core::TimeInForce::IOC) {
                // Resting limit order on book
                book_.add_order(orderbook::Order{
                    .order_id = cmd.order_id,
                    .price = cmd.price,
                    .remaining_qty = remaining_qty,
                    .original_qty = cmd.qty,
                    .seq_num = next_seq(),
                    .instrument_id = cmd.instrument_id,
                    .client_id = cmd.client_id,
                    .side = cmd.side,
                    .order_type = cmd.order_type,
                    .time_in_force = cmd.time_in_force
                });

                on_event(core::OrderAcceptedEvent{
                    .seq_num = next_seq(),
                    .timestamp_ns = cmd.timestamp_ns,
                    .order_id = cmd.order_id,
                    .price = cmd.price,
                    .qty = remaining_qty,
                    .client_id = cmd.client_id,
                    .instrument_id = cmd.instrument_id,
                    .side = cmd.side,
                    .order_type = cmd.order_type
                });
            } else {
                // Market order or IOC order remainder is immediately cancelled
                on_event(core::OrderCancelledEvent{
                    .seq_num = next_seq(),
                    .timestamp_ns = cmd.timestamp_ns,
                    .order_id = cmd.order_id,
                    .instrument_id = cmd.instrument_id,
                    .cancelled_qty = remaining_qty,
                    .reason = core::CancelReason::IOCRemainder
                });
            }
        }
    }

    template <typename EventHandler>
    void handle_cancel_order(const core::CancelOrderCommand& cmd, EventHandler&& on_event) {
        if (cmd.instrument_id != instrument_id_) {
            on_event(core::OrderRejectedEvent{
                .seq_num = next_seq(),
                .timestamp_ns = cmd.timestamp_ns,
                .order_id = cmd.order_id,
                .client_id = cmd.client_id,
                .instrument_id = cmd.instrument_id,
                .reason = core::RejectReason::InstrumentNotFound
            });
            return;
        }

        auto result = book_.cancel_order(cmd.order_id);
        if (!result.has_value()) {
            on_event(core::OrderRejectedEvent{
                .seq_num = next_seq(),
                .timestamp_ns = cmd.timestamp_ns,
                .order_id = cmd.order_id,
                .client_id = cmd.client_id,
                .instrument_id = cmd.instrument_id,
                .reason = core::RejectReason::OrderNotFound
            });
            return;
        }

        on_event(core::OrderCancelledEvent{
            .seq_num = next_seq(),
            .timestamp_ns = cmd.timestamp_ns,
            .order_id = cmd.order_id,
            .instrument_id = cmd.instrument_id,
            .cancelled_qty = result->cancelled_qty,
            .reason = core::CancelReason::UserRequested
        });
    }

    template <typename EventHandler>
    void handle_modify_order(const core::ModifyOrderCommand& cmd, EventHandler&& on_event) {
        if (cmd.instrument_id != instrument_id_) {
            on_event(core::OrderRejectedEvent{
                .seq_num = next_seq(),
                .timestamp_ns = cmd.timestamp_ns,
                .order_id = cmd.order_id,
                .client_id = cmd.client_id,
                .instrument_id = cmd.instrument_id,
                .reason = core::RejectReason::InstrumentNotFound
            });
            return;
        }

        const orderbook::Order* existing = book_.find_order(cmd.order_id);
        if (!existing) {
            on_event(core::OrderRejectedEvent{
                .seq_num = next_seq(),
                .timestamp_ns = cmd.timestamp_ns,
                .order_id = cmd.order_id,
                .client_id = cmd.client_id,
                .instrument_id = cmd.instrument_id,
                .reason = core::RejectReason::OrderNotFound
            });
            return;
        }

        if (cmd.new_qty == core::Qty::zero()) {
            on_event(core::OrderRejectedEvent{
                .seq_num = next_seq(),
                .timestamp_ns = cmd.timestamp_ns,
                .order_id = cmd.order_id,
                .client_id = cmd.client_id,
                .instrument_id = cmd.instrument_id,
                .reason = core::RejectReason::InvalidQty
            });
            return;
        }

        if (cmd.new_price <= core::Price::zero()) {
            on_event(core::OrderRejectedEvent{
                .seq_num = next_seq(),
                .timestamp_ns = cmd.timestamp_ns,
                .order_id = cmd.order_id,
                .client_id = cmd.client_id,
                .instrument_id = cmd.instrument_id,
                .reason = core::RejectReason::InvalidPrice
            });
            return;
        }

        // Priority Preservation Decision:
        // Same price AND quantity strictly reduced -> preserves queue priority!
        if (cmd.new_price == existing->price && cmd.new_qty < existing->remaining_qty) {
            [[maybe_unused]] auto reduced = book_.reduce_order_qty(cmd.order_id, cmd.new_qty);
            assert(reduced.has_value());

            on_event(core::OrderModifiedEvent{
                .seq_num = next_seq(),
                .timestamp_ns = cmd.timestamp_ns,
                .order_id = cmd.order_id,
                .instrument_id = cmd.instrument_id,
                .new_price = cmd.new_price,
                .new_qty = cmd.new_qty,
                .priority_preserved = true
            });
            return;
        }

        // Otherwise (price changed OR quantity increased):
        // Priority is lost -> Behaves as atomic cancel and reinsert!
        core::Side side = existing->side;
        core::ClientId client_id = existing->client_id;
        core::TimeInForce tif = existing->time_in_force;

        [[maybe_unused]] auto cancel_result = book_.cancel_order(cmd.order_id);
        assert(cancel_result.has_value());

        // Process as re-entered limit order with new parameters
        core::NewOrderCommand replacement{
            .order_id = cmd.order_id,
            .client_id = client_id,
            .instrument_id = cmd.instrument_id,
            .side = side,
            .order_type = core::OrderType::Limit,
            .price = cmd.new_price,
            .qty = cmd.new_qty,
            .time_in_force = tif,
            .timestamp_ns = cmd.timestamp_ns
        };

        core::Qty remaining_qty = cmd.new_qty;
        match_order(replacement, remaining_qty, on_event);

        if (remaining_qty > core::Qty::zero()) {
            book_.add_order(orderbook::Order{
                .order_id = cmd.order_id,
                .price = cmd.new_price,
                .remaining_qty = remaining_qty,
                .original_qty = cmd.new_qty,
                .seq_num = next_seq(),
                .instrument_id = cmd.instrument_id,
                .client_id = client_id,
                .side = side,
                .order_type = core::OrderType::Limit,
                .time_in_force = tif
            });

            on_event(core::OrderModifiedEvent{
                .seq_num = next_seq(),
                .timestamp_ns = cmd.timestamp_ns,
                .order_id = cmd.order_id,
                .instrument_id = cmd.instrument_id,
                .new_price = cmd.new_price,
                .new_qty = remaining_qty,
                .priority_preserved = false
            });
        }
    }

    // -----------------------------------------------------------------------
    // Matching Logic: Price-Time Priority Execution Loop
    // -----------------------------------------------------------------------
    template <typename EventHandler>
    void match_order(const core::NewOrderCommand& cmd, core::Qty& remaining_qty, EventHandler&& on_event) {
        if (cmd.side == core::Side::Buy) {
            match_buy(cmd, remaining_qty, on_event);
        } else {
            match_sell(cmd, remaining_qty, on_event);
        }
    }

    template <typename EventHandler>
    void match_buy(const core::NewOrderCommand& cmd, core::Qty& remaining_qty, EventHandler&& on_event) {
        auto& asks = book_.asks();

        while (remaining_qty > core::Qty::zero() && !asks.empty()) {
            auto best_ask = asks.best_price();
            if (!best_ask) break;

            // Limit price boundary: Buyer cannot pay more than their limit price
            if (cmd.order_type == core::OrderType::Limit && *best_ask > cmd.price) {
                break; // No more matching liquidity
            }

            const orderbook::PriceLevel* level = asks.best_level();
            assert(level != nullptr && !level->empty());

            // Match against front resting order at best ask price
            const orderbook::Order& maker_order = level->front();
            core::OrderId maker_id = maker_order.order_id;
            core::Price exec_price = *best_ask;
            core::Qty fill_qty = std::min(remaining_qty, maker_order.remaining_qty);
            core::Qty maker_rem = maker_order.remaining_qty - fill_qty;

            // Apply fill to resting maker
            [[maybe_unused]] core::Qty filled = asks.fill_front(exec_price, fill_qty);
            assert(filled == fill_qty);
            remaining_qty -= fill_qty;

            on_event(core::OrderExecutedEvent{
                .seq_num = next_seq(),
                .timestamp_ns = cmd.timestamp_ns,
                .taker_order_id = cmd.order_id,
                .maker_order_id = maker_id,
                .exec_price = exec_price,
                .exec_qty = fill_qty,
                .maker_remaining_qty = maker_rem,
                .instrument_id = cmd.instrument_id,
                .taker_side = core::Side::Buy
            });
        }
    }

    template <typename EventHandler>
    void match_sell(const core::NewOrderCommand& cmd, core::Qty& remaining_qty, EventHandler&& on_event) {
        auto& bids = book_.bids();

        while (remaining_qty > core::Qty::zero() && !bids.empty()) {
            auto best_bid = bids.best_price();
            if (!best_bid) break;

            // Limit price boundary: Seller cannot accept less than their limit price
            if (cmd.order_type == core::OrderType::Limit && *best_bid < cmd.price) {
                break; // No more matching liquidity
            }

            const orderbook::PriceLevel* level = bids.best_level();
            assert(level != nullptr && !level->empty());

            // Match against front resting order at best bid price
            const orderbook::Order& maker_order = level->front();
            core::OrderId maker_id = maker_order.order_id;
            core::Price exec_price = *best_bid;
            core::Qty fill_qty = std::min(remaining_qty, maker_order.remaining_qty);
            core::Qty maker_rem = maker_order.remaining_qty - fill_qty;

            // Apply fill to resting maker
            [[maybe_unused]] core::Qty filled = bids.fill_front(exec_price, fill_qty);
            assert(filled == fill_qty);
            remaining_qty -= fill_qty;

            on_event(core::OrderExecutedEvent{
                .seq_num = next_seq(),
                .timestamp_ns = cmd.timestamp_ns,
                .taker_order_id = cmd.order_id,
                .maker_order_id = maker_id,
                .exec_price = exec_price,
                .exec_qty = fill_qty,
                .maker_remaining_qty = maker_rem,
                .instrument_id = cmd.instrument_id,
                .taker_side = core::Side::Sell
            });
        }
    }

    core::InstrumentId   instrument_id_;
    orderbook::OrderBook book_;
    core::SeqNum         seq_num_{1};
};

} // namespace lme::matching
