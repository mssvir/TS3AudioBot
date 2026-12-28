// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Ports of Algorithm/LruCache.cs and Algorithm/TimedCache.cs.
// Licensed under the Open Software License v. 3.0.
#pragma once
#include <chrono>
#include <cstddef>
#include <functional>
#include <list>
#include <iterator>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>

namespace mssv {
// Externally serialized, as in the managed LRU. A removed entry is erased
// from both structures; this deliberately fixes the managed stale-list bug.
template<class Key, class Value, class Hash = std::hash<Key>>
class NativeLruCache {
    using List = std::list<std::pair<Key, Value>>;
    using Iterator = typename List::iterator;
    std::size_t capacity_;
    List entries_;
    std::unordered_map<Key, Iterator, Hash> index_;
public:
    explicit NativeLruCache(std::size_t capacity) : capacity_(capacity) {}
    NativeLruCache(const NativeLruCache&) = delete;
    NativeLruCache& operator=(const NativeLruCache&) = delete;
    [[nodiscard]] std::optional<Value> get(const Key& key) {
        auto it = index_.find(key);
        if (it == index_.end()) return {};
        entries_.splice(entries_.end(), entries_, it->second);
        return it->second->second;
    }
    void set(Key key, Value value) {
        if (capacity_ == 0) return;
        auto it = index_.find(key);
        if (it != index_.end()) {
            it->second->second = std::move(value);
            entries_.splice(entries_.end(), entries_, it->second);
            return;
        }
        entries_.emplace_back(std::move(key), std::move(value));
        auto inserted = std::prev(entries_.end());
        try {
            index_.emplace(inserted->first, inserted);
        } catch (...) {
            entries_.pop_back();
            throw;
        }
        if (index_.size() > capacity_) {
            index_.erase(entries_.front().first);
            entries_.pop_front();
        }
    }
    bool remove(const Key& key) {
        auto it = index_.find(key);
        if (it == index_.end()) return false;
        entries_.erase(it->second);
        index_.erase(it);
        return true;
    }
    void clear() { index_.clear(); entries_.clear(); }
    [[nodiscard]] std::size_t size() const noexcept { return index_.size(); }
};

// Monotonic time avoids wall-clock jumps for ephemeral data. A finite
// capacity is mandatory; new entries are rejected when all slots are live.
// Unlike legacy TimedCache, cleanup and lookup/set share one lock so a stale
// cleanup cannot erase a newly replaced value. Never use as authority for
// persistent credentials, which have a separate UTC expiry contract.
template<class Key, class Value, class Clock = std::chrono::steady_clock, class Hash = std::hash<Key>>
class NativeTimedCache {
    using Time = typename Clock::time_point;
    using Duration = typename Clock::duration;
    struct Entry { Value value; Time stamp; };
    std::mutex mutex_;
    std::unordered_map<Key, Entry, Hash> data_;
    const std::size_t capacity_;
    const Duration timeout_;
    [[nodiscard]] bool expired(Time stamp, Time now) const noexcept {
        return now >= stamp && now - stamp > timeout_;
    }
    void clean(Time now) {
        for (auto it = data_.begin(); it != data_.end(); )
            if (expired(it->second.stamp, now)) it = data_.erase(it);
            else ++it;
    }
public:
    explicit NativeTimedCache(std::size_t capacity, Duration timeout = std::chrono::seconds(3))
        : capacity_(capacity), timeout_(timeout) {}
    [[nodiscard]] std::optional<Value> get(const Key& key, Time now = Clock::now()) {
        std::lock_guard lock(mutex_);
        auto it = data_.find(key);
        if (it == data_.end() || expired(it->second.stamp, now)) {
            clean(now);
            return {};
        }
        return it->second.value;
    }
    [[nodiscard]] bool set(Key key, Value value, Time now = Clock::now()) {
        std::lock_guard lock(mutex_);
        if (timeout_ < Duration::zero() || capacity_ == 0) return false;
        auto it = data_.find(key);
        if (it != data_.end()) {
            it->second = Entry{std::move(value), now};
            return true;
        }
        if (data_.size() >= capacity_) clean(now);
        if (data_.size() >= capacity_) return false;
        data_.emplace(std::move(key), Entry{std::move(value), now});
        return true;
    }
    void clear() { std::lock_guard lock(mutex_); data_.clear(); }
};
} // namespace mssv
