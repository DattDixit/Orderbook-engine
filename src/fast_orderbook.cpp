#include "orderbook/fast_orderbook.hpp"

#include <stdexcept>

namespace ob {

// ---- bitmap search -------------------------------------------------------------------------

std::uint32_t FastOrderBook::BookSide::highest() const {
    for (std::size_t w = nonempty.size(); w-- > 0;) {
        if (nonempty[w]) return static_cast<std::uint32_t>(w * 64 + 63 - static_cast<std::size_t>(std::countl_zero(nonempty[w])));
    }
    return kNil;
}

std::uint32_t FastOrderBook::BookSide::lowest() const {
    for (std::size_t w = 0; w < nonempty.size(); ++w) {
        if (nonempty[w]) return static_cast<std::uint32_t>(w * 64 + static_cast<std::size_t>(std::countr_zero(nonempty[w])));
    }
    return kNil;
}

std::uint32_t FastOrderBook::BookSide::next_below(std::uint32_t i) const {
    if (i == 0) return kNil;
    --i;
    std::size_t w = i >> 6;
    std::uint64_t bits = nonempty[w] & (~std::uint64_t{0} >> (63 - (i & 63)));  // bits <= i
    while (true) {
        if (bits) return static_cast<std::uint32_t>(w * 64 + 63 - static_cast<std::size_t>(std::countl_zero(bits)));
        if (w == 0) return kNil;
        bits = nonempty[--w];
    }
}

std::uint32_t FastOrderBook::BookSide::next_above(std::uint32_t i) const {
    ++i;
    std::size_t w = i >> 6;
    if (w >= nonempty.size()) return kNil;
    std::uint64_t bits = nonempty[w] & (~std::uint64_t{0} << (i & 63));  // bits >= i
    while (true) {
        if (bits) return static_cast<std::uint32_t>(w * 64 + static_cast<std::size_t>(std::countr_zero(bits)));
        if (++w == nonempty.size()) return kNil;
        bits = nonempty[w];
    }
}

// ---- construction --------------------------------------------------------------------------

FastOrderBook::FastOrderBook(Price min_price, Price max_price, std::uint32_t max_orders) : min_price_(min_price) {
    if (max_price < min_price || max_orders == 0 || max_orders >= kNil / 2)
        throw std::invalid_argument("FastOrderBook: bad price range or capacity");
    const auto range = static_cast<std::uint64_t>(max_price - min_price) + 1;
    if (range >= kNil) throw std::invalid_argument("FastOrderBook: price range too large");
    num_levels_ = static_cast<std::uint32_t>(range);

    for (BookSide* s : {&bids_, &asks_}) {
        s->levels.assign(num_levels_, LevelQueue{});
        s->nonempty.assign((num_levels_ + 63) / 64, 0);
    }

    pool_.resize(max_orders);
    for (std::uint32_t i = 0; i < max_orders; ++i) pool_[i].next = i + 1 < max_orders ? i + 1 : kNil;
    free_head_ = 0;

    std::size_t cap = 1;
    int bits = 0;
    while (cap < std::size_t{max_orders} * 2) {
        cap <<= 1;
        ++bits;
    }
    if (bits == 0) {  // keep the hash shift < 64
        cap = 2;
        bits = 1;
    }
    table_.assign(cap, Entry{0, kNil});
    mask_ = cap - 1;
    shift_ = 64 - bits;
}

// ---- id index (linear probing, backward-shift deletion) -----------------------------------

std::uint32_t FastOrderBook::find_slot(OrderId id) const {
    for (std::size_t i = hash(id);; i = (i + 1) & mask_) {
        const Entry& e = table_[i];
        if (e.slot == kNil) return kNil;
        if (e.id == id) return e.slot;
    }
}

void FastOrderBook::index_insert(OrderId id, std::uint32_t slot) {
    std::size_t i = hash(id);
    while (table_[i].slot != kNil) i = (i + 1) & mask_;
    table_[i] = Entry{id, slot};
}

void FastOrderBook::index_erase(OrderId id) {
    std::size_t i = hash(id);
    while (table_[i].id != id || table_[i].slot == kNil) i = (i + 1) & mask_;
    // Shift later entries of the probe run back so lookups never hit a premature hole.
    for (std::size_t j = (i + 1) & mask_;; j = (j + 1) & mask_) {
        if (table_[j].slot == kNil) break;
        const std::size_t home = hash(table_[j].id);
        // Move j into the hole at i unless its home lies cyclically in (i, j].
        const bool stays = i <= j ? (i < home && home <= j) : (i < home || home <= j);
        if (!stays) {
            table_[i] = table_[j];
            i = j;
        }
    }
    table_[i].slot = kNil;
}

// ---- queue maintenance ---------------------------------------------------------------------

void FastOrderBook::rest(OrderId id, Side side, std::uint32_t level, Qty qty) {
    const std::uint32_t slot = free_head_;
    free_head_ = pool_[slot].next;

    BookSide& book = side_of(side);
    LevelQueue& q = book.levels[level];
    pool_[slot] = Node{id, qty, q.tail, kNil, level, side};
    if (q.tail != kNil) {
        pool_[q.tail].next = slot;
    } else {
        q.head = slot;
        book.mark(level);
    }
    q.tail = slot;
    q.total += qty;
    index_insert(id, slot);
    ++live_;
}

void FastOrderBook::unlink(std::uint32_t slot) {
    Node& n = pool_[slot];
    BookSide& book = side_of(n.side);
    LevelQueue& q = book.levels[n.level];
    if (n.prev != kNil) pool_[n.prev].next = n.next; else q.head = n.next;
    if (n.next != kNil) pool_[n.next].prev = n.prev; else q.tail = n.prev;
    if (q.head == kNil) book.unmark(n.level);
    n.next = free_head_;
    free_head_ = slot;
    --live_;
}

std::uint64_t FastOrderBook::fillable(Side taker, std::uint32_t limit_level, bool market, Qty wanted) const {
    const Side maker_side = taker == Side::Buy ? Side::Sell : Side::Buy;
    const BookSide& book = side_of(maker_side);
    std::uint64_t total = 0;
    for (std::uint32_t lvl = best_level(maker_side); lvl != kNil && total < wanted;
         lvl = taker == Side::Buy ? book.next_above(lvl) : book.next_below(lvl)) {
        if (!market && (taker == Side::Buy ? lvl > limit_level : lvl < limit_level)) break;
        total += book.levels[lvl].total;
    }
    return total;
}

// ---- public operations ---------------------------------------------------------------------

bool FastOrderBook::cancel(OrderId id) {
    const std::uint32_t slot = find_slot(id);
    if (slot == kNil) return false;
    Node& n = pool_[slot];
    side_of(n.side).levels[n.level].total -= n.qty;
    index_erase(id);
    unlink(slot);
    return true;
}

Result FastOrderBook::modify(OrderId id, Price new_price, Qty new_qty) {
    const std::uint32_t slot = find_slot(id);
    if (slot == kNil) return {Status::Rejected, {}};
    if (new_qty == 0) {
        cancel(id);
        return {Status::Accepted, {}};
    }
    Node& n = pool_[slot];
    if (new_price == price_of(n.level) && new_qty <= n.qty) {
        side_of(n.side).levels[n.level].total -= n.qty - new_qty;  // keeps time priority
        n.qty = new_qty;
        return {Status::Accepted, {}};
    }
    // Out-of-range new price: rejected, and the order is left untouched.
    if (new_price < min_price_ || new_price >= min_price_ + static_cast<Price>(num_levels_))
        return {Status::Rejected, {}};
    const Side side = n.side;
    cancel(id);
    return add(id, side, new_price, new_qty, OrderType::GTC);
}

std::optional<Price> FastOrderBook::best_bid() const {
    const std::uint32_t l = bids_.highest();
    if (l == kNil) return std::nullopt;
    return price_of(l);
}

std::optional<Price> FastOrderBook::best_ask() const {
    const std::uint32_t l = asks_.lowest();
    if (l == kNil) return std::nullopt;
    return price_of(l);
}

Qty FastOrderBook::volume_at(Side side, Price price) const {
    if (price < min_price_ || price >= min_price_ + static_cast<Price>(num_levels_)) return 0;
    return static_cast<Qty>(side_of(side).levels[static_cast<std::size_t>(price - min_price_)].total);
}

std::vector<Level> FastOrderBook::depth(Side side, std::size_t n) const {
    std::vector<Level> out;
    const BookSide& book = side_of(side);
    for (std::uint32_t lvl = best_level(side); lvl != kNil && out.size() < n;
         lvl = side == Side::Buy ? book.next_below(lvl) : book.next_above(lvl)) {
        out.push_back(Level{price_of(lvl), static_cast<Qty>(book.levels[lvl].total)});
    }
    return out;
}

}  // namespace ob
