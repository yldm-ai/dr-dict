#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
namespace dr
{
// The most recent results in a circular queue of fixed length: a new entry takes the oldest slot.
// `max_bytes` (measured by `sizer`) bounds memory as well; the oldest entries go first, and a value
// larger than the whole budget is not kept. Reading does not reorder. Safe across threads.
//
// clear() starts a new generation. A caller reads generation() before it reads the data a value is
// computed from and passes it to put(), so a value computed while the data changed is dropped.
template <class V> class RecentCache
{
  public:
    using Sizer = size_t (*)(const V &);
    explicit RecentCache(size_t capacity, size_t max_bytes = std::numeric_limits<size_t>::max(),
                         Sizer sizer = nullptr)
        : slots_(capacity ? capacity : 1), max_bytes_(max_bytes), sizer_(sizer)
    {
    }
    RecentCache(const RecentCache &) = delete;
    RecentCache &operator=(const RecentCache &) = delete;

    std::optional<V> get(const std::string &key)
    {
        std::lock_guard lock(mutex_);
        auto it = index_.find(key);
        if (it == index_.end())
            return std::nullopt;
        return slots_[it->second].value;
    }
    uint64_t generation()
    {
        std::lock_guard lock(mutex_);
        return generation_;
    }
    void put(const std::string &key, V value, uint64_t generation)
    {
        const size_t bytes = sizer_ ? sizer_(value) : 0;
        std::lock_guard lock(mutex_);
        if (generation != generation_ || bytes > max_bytes_)
            return;
        size_t at;
        if (auto it = index_.find(key); it != index_.end())
        {
            // Computed twice at once: keep the newer value where the entry already is.
            at = it->second;
            bytes_ -= slots_[at].bytes;
        }
        else
        {
            at = next_;
            if (slots_[at].used)
                evict(at);
            slots_[at].key = key;
            slots_[at].used = true;
            index_.emplace(key, at);
            next_ = (next_ + 1) % slots_.size();
        }
        slots_[at].value = std::move(value);
        slots_[at].bytes = bytes;
        bytes_ += bytes;
        // Over the byte budget: drop the oldest entries, which start at the next slot to be reused.
        for (size_t i = next_, n = 0; bytes_ > max_bytes_ && n < slots_.size(); i = (i + 1) % slots_.size(), ++n)
            if (slots_[i].used && i != at)
                evict(i);
    }
    void clear()
    {
        std::lock_guard lock(mutex_);
        for (auto &slot : slots_)
            slot = Slot{};
        index_.clear();
        next_ = bytes_ = 0;
        ++generation_;
    }
    size_t size()
    {
        std::lock_guard lock(mutex_);
        return index_.size();
    }
    size_t bytes()
    {
        std::lock_guard lock(mutex_);
        return bytes_;
    }

  private:
    struct Slot
    {
        std::string key;
        V value{};
        size_t bytes = 0;
        bool used = false;
    };
    void evict(size_t at)
    {
        index_.erase(slots_[at].key);
        bytes_ -= slots_[at].bytes;
        slots_[at] = Slot{};
    }
    std::mutex mutex_;
    std::vector<Slot> slots_;
    std::unordered_map<std::string, size_t> index_;
    size_t next_ = 0, bytes_ = 0, max_bytes_;
    Sizer sizer_;
    uint64_t generation_ = 0;
};
} // namespace dr
