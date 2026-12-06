#pragma once

#include <cstddef>
#include <list>
#include <unordered_map>
#include <utility>

namespace nd_prover::port::detail {

template <class Key, class Value, class Hash>
class LruCache {
public:
    LruCache() = default;
    LruCache(const LruCache&) = delete;
    LruCache& operator=(const LruCache&) = delete;

    // A miss may evict a previously returned value.
    template <class Compute>
    const Value& get(Key key, Compute compute) {
        if (const auto found = index_.find(key); found != index_.end()) {
            entries_.splice(entries_.begin(), entries_, found->second);
            return found->second->second;
        }
        entries_.emplace_front(key, compute());
        try {
            index_.emplace(key, entries_.begin());
        } catch (...) {
            entries_.pop_front();
            throw;
        }
        if (entries_.size() > capacity) {
            index_.erase(entries_.back().first);
            entries_.pop_back();
        }
        return entries_.front().second;
    }

private:
    static constexpr std::size_t capacity = 4096;
    using Entries = std::list<std::pair<Key, Value>>;
    Entries entries_;
    std::unordered_map<Key, typename Entries::iterator, Hash> index_;
};

} // namespace nd_prover::port::detail
