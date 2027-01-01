#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <type_traits>
#include <utility>
#include "zoib.h"

namespace zoib {
// Sorting, delta comparison and address lookup share the same identity.
inline int order(const zoib_address &a, const zoib_address &b) {
    if (int n = std::memcmp(&a.first, &b.first, sizeof a.first)) return n;
    if (a.cable != b.cable) return a.cable - b.cable;
    return a.cable ? std::memcmp(&a.second, &b.second, sizeof a.second) : 0;
}

// SDK snapshots consist of plain records. Keep allocation failure reportable
// through the C callbacks; no throwing allocation or implicit element copies.
struct release_storage {
    void operator()(void *p) const { std::free(p); }
};

template<class T>
using storage = std::unique_ptr<T[], release_storage>;

template<class T>
[[nodiscard]] storage<T> allocate(size_t n)
{
    static_assert(std::is_trivial_v<T> && alignof(T) <= alignof(std::max_align_t));
    return storage<T>(n > SIZE_MAX / sizeof(T) ? nullptr : (T *)std::malloc(n * sizeof(T)));
}

template<class T>
[[nodiscard]] storage<T> zeroed(size_t n)
{
    static_assert(std::is_trivial_v<T> && alignof(T) <= alignof(std::max_align_t));
    return storage<T>((T *)std::calloc(n, sizeof(T)));
}

template<class T, size_t limit = SIZE_MAX / sizeof(T)>
class records {
    static_assert(limit <= SIZE_MAX / sizeof(T));
    storage<T> data;
    size_t used = 0, capacity = 0;
public:
    records() = default;
    records(records &&other) noexcept : data(std::move(other.data)),
        used(std::exchange(other.used, 0)), capacity(std::exchange(other.capacity, 0)) {}
    records &operator=(records &&other) noexcept {
        data.swap(other.data);
        std::swap(used, other.used);
        std::swap(capacity, other.capacity);
        return *this;
    }
    std::span<const T> view() const { return {data.get(), used}; }

    zoib_result append(std::span<const T> batch) {
        if (batch.empty()) return ZOIB_OK;
        if (batch.size() > limit - used) return ZOIB_ENOMEM;
        const size_t total = used + batch.size();
        if (total > capacity) {
            size_t next = capacity <= limit / 2 ? capacity * 2 : limit;
            if (next < total) next = total;
            auto grown = allocate<T>(next);
            if (!grown) return ZOIB_ENOMEM;
            if (used) std::memcpy(grown.get(), data.get(), used * sizeof(T));
            data = std::move(grown);
            capacity = next;
        }
        std::memcpy(data.get() + used, batch.data(), batch.size_bytes());
        used = total;
        return ZOIB_OK;
    }
};
}
