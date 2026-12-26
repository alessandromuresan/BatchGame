#pragma once
// A vector with a fixed capacity, stored inline: no heap, so nothing fragments and the memory a
// structure needs is known when it is compiled. The interface is the part of std::vector the
// game uses. Growing past the capacity is a bug (BG_ASSERT): check full() first wherever the
// amount depends on the player, a file or the network.
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <new>
#include <utility>

#include "bg/error.hpp"

namespace bg {

template <class T, size_t Capacity>
class FixedVector {
    static_assert(Capacity > 0 && Capacity <= UINT32_MAX);

public:
    using value_type = T;
    using iterator = T*;
    using const_iterator = const T*;

    FixedVector() {} // not "= default": value-initialization would zero the whole storage
    FixedVector(std::initializer_list<T> items) { append(items.begin(), items.end()); }
    FixedVector(const FixedVector& o) { append(o.begin(), o.end()); }
    /// The source keeps its (moved-from) elements until it is cleared or destroyed.
    FixedVector(FixedVector&& o) noexcept { appendMoved(o); }
    ~FixedVector() { clear(); }

    FixedVector& operator=(const FixedVector& o) {
        if (this != &o) {
            clear();
            append(o.begin(), o.end());
        }
        return *this;
    }
    FixedVector& operator=(FixedVector&& o) noexcept {
        if (this != &o) {
            clear();
            appendMoved(o);
        }
        return *this;
    }

    static constexpr size_t capacity() { return Capacity; }
    size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }
    bool full() const { return size_ == Capacity; }

    T* data() { return std::launder(reinterpret_cast<T*>(storage_)); }
    const T* data() const { return std::launder(reinterpret_cast<const T*>(storage_)); }
    iterator begin() { return data(); }
    iterator end() { return data() + size_; }
    const_iterator begin() const { return data(); }
    const_iterator end() const { return data() + size_; }

    T& operator[](size_t i) {
        checkIndex(i);
        return data()[i];
    }
    const T& operator[](size_t i) const {
        checkIndex(i);
        return data()[i];
    }
    T& front() { return (*this)[0]; }
    const T& front() const { return (*this)[0]; }
    T& back() { return (*this)[size_t{size_} - 1]; }
    const T& back() const { return (*this)[size_t{size_} - 1]; }

    void push_back(const T& item) { emplace_back(item); }
    void push_back(T&& item) { emplace_back(std::move(item)); }
    template <class... Args>
    T& emplace_back(Args&&... args) {
        BG_ASSERT(size_ < Capacity, "FixedVector is full");
        T* item = ::new (static_cast<void*>(storage_ + size_ * sizeof(T))) T(std::forward<Args>(args)...);
        size_++;
        return *item;
    }
    void pop_back() {
        BG_ASSERT(size_ > 0, "FixedVector is empty");
        size_--;
        std::destroy_at(data() + size_);
    }

    /// Removes [first, last), keeping the order of the rest. Returns what follows them.
    iterator erase(const_iterator first, const_iterator last) {
        const iterator to = begin() + (first - begin());
        if (first == last) return to;
        iterator out = to;
        for (iterator from = begin() + (last - begin()); from != end(); ++from, ++out) *out = std::move(*from);
        while (end() != out) pop_back();
        return to;
    }
    iterator erase(const_iterator at) { return erase(at, at + 1); }

    void clear() {
        std::destroy(begin(), end());
        size_ = 0;
    }
    /// New elements are value-initialized.
    void resize(size_t count) {
        BG_ASSERT(count <= Capacity, "FixedVector resized past its capacity");
        while (size_ > count) pop_back();
        while (size_ < count) emplace_back();
    }
    void assign(size_t count, const T& value) {
        const T copy = value; // it may be one of our own elements
        clear();
        for (size_t i = 0; i < count; i++) push_back(copy);
    }

    friend bool operator==(const FixedVector& a, const FixedVector& b) {
        if (a.size_ != b.size_) return false;
        for (size_t i = 0; i < a.size_; i++)
            if (!(a.data()[i] == b.data()[i])) return false;
        return true;
    }

private:
    void append(const T* first, const T* last) {
        for (; first != last; ++first) push_back(*first);
    }
    void appendMoved(FixedVector& o) {
        for (T& item : o) emplace_back(std::move(item));
    }
    void checkIndex([[maybe_unused]] size_t i) const {
#if !defined(NDEBUG)
        BG_ASSERT(i < size_, "FixedVector index out of range");
#endif
    }

    alignas(T) std::byte storage_[Capacity * sizeof(T)];
    uint32_t size_ = 0;
};

} // namespace bg
