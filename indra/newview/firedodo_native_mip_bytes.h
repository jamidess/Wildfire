// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace firedodo_native
{
// Value-owned by default so existing independent snapshot copies retain
// distinct pixel buffers unless explicitly promoted to immutable shared COW
// storage via share() by a face-scoped source texture cache.
class MipByteBuffer
{
public:
    using Storage=std::vector<std::uint8_t>;
    using value_type=std::uint8_t;
    using size_type=Storage::size_type;
    using difference_type=Storage::difference_type;
    using reference=std::uint8_t&;
    using const_reference=const std::uint8_t&;
    using pointer=std::uint8_t*;
    using const_pointer=const std::uint8_t*;
    using iterator=Storage::iterator;
    using const_iterator=Storage::const_iterator;

private:
    Storage mOwned;
    std::shared_ptr<const Storage> mShared;

    Storage& writable()
    {
        if(mShared)
        {
            mOwned=*mShared;
            mShared.reset();
        }
        return mOwned;
    }
    const Storage& readable() const noexcept
    {
        return mShared ? *mShared : mOwned;
    }

public:
    MipByteBuffer() noexcept=default;
    explicit MipByteBuffer(size_type count):mOwned(count) {}
    MipByteBuffer(size_type count,std::uint8_t value):mOwned(count,value) {}
    MipByteBuffer(std::initializer_list<std::uint8_t> init):mOwned(init) {}
    template<class InputIt,class=std::enable_if_t<!std::is_integral_v<InputIt>>>
    MipByteBuffer(InputIt first,InputIt last):mOwned(first,last) {}
    MipByteBuffer(const Storage& values):mOwned(values) {}
    MipByteBuffer(Storage&& values) noexcept:mOwned(std::move(values)) {}
    explicit MipByteBuffer(std::shared_ptr<const Storage> shared) noexcept
    {
        if(shared && !shared->empty()) mShared=std::move(shared);
    }

    MipByteBuffer(const MipByteBuffer&)=default;
    MipByteBuffer& operator=(const MipByteBuffer&)=default;
    MipByteBuffer(MipByteBuffer&&) noexcept=default;
    MipByteBuffer& operator=(MipByteBuffer&&) noexcept=default;

    MipByteBuffer& operator=(std::initializer_list<std::uint8_t> init)
    {
        mShared.reset();
        mOwned=init;
        return *this;
    }
    template<class Vec,class=std::enable_if_t<std::is_same_v<std::decay_t<Vec>,Storage>>>
    MipByteBuffer& operator=(Vec&& values)
    {
        mShared.reset();
        mOwned=std::forward<Vec>(values);
        return *this;
    }

    void share()
    {
        if(!mShared && !mOwned.empty())
        {
            mShared=std::make_shared<const Storage>(std::move(mOwned));
            mOwned=Storage{};
        }
    }
    bool isShared() const noexcept { return static_cast<bool>(mShared); }
    const void* sharedIdentity() const noexcept
    {
        return mShared ? static_cast<const void*>(mShared.get()) : nullptr;
    }
    const std::shared_ptr<const Storage>& sharedStorage() const noexcept { return mShared; }

    operator const Storage&() const noexcept { return readable(); }

    bool empty() const noexcept { return readable().empty(); }
    size_type size() const noexcept { return readable().size(); }
    size_type capacity() const noexcept { return readable().capacity(); }
    const std::uint8_t* data() const noexcept { return readable().data(); }
    std::uint8_t* data() { return writable().data(); }

    const std::uint8_t& operator[](size_type index) const noexcept { return readable()[index]; }
    std::uint8_t& operator[](size_type index) { return writable()[index]; }
    const std::uint8_t& front() const noexcept { return readable().front(); }
    std::uint8_t& front() { return writable().front(); }
    const std::uint8_t& back() const noexcept { return readable().back(); }
    std::uint8_t& back() { return writable().back(); }

    const_iterator begin() const noexcept { return readable().begin(); }
    const_iterator end() const noexcept { return readable().end(); }
    const_iterator cbegin() const noexcept { return readable().cbegin(); }
    const_iterator cend() const noexcept { return readable().cend(); }
    iterator begin() { return writable().begin(); }
    iterator end() { return writable().end(); }

    void clear() noexcept { mShared.reset(); mOwned.clear(); }
    void reserve(size_type cap) { writable().reserve(cap); }
    void resize(size_type count) { writable().resize(count); }
    void resize(size_type count,std::uint8_t value) { writable().resize(count,value); }
    void push_back(std::uint8_t value) { writable().push_back(value); }
    void pop_back() { writable().pop_back(); }

    void assign(size_type count,std::uint8_t value) { mShared.reset(); mOwned.assign(count,value); }
    void assign(std::initializer_list<std::uint8_t> init) { mShared.reset(); mOwned.assign(init); }
    template<class InputIt,class=std::enable_if_t<!std::is_integral_v<InputIt>>>
    void assign(InputIt first,InputIt last) { mShared.reset(); mOwned.assign(first,last); }

    template<class InputIt,class=std::enable_if_t<!std::is_integral_v<InputIt>>>
    iterator insert(const_iterator pos,InputIt first,InputIt last)
    {
        const auto offset=pos-cbegin();
        auto& dst=writable();
        return dst.insert(dst.begin()+offset,first,last);
    }

    void swap(MipByteBuffer& other) noexcept
    {
        mOwned.swap(other.mOwned);
        mShared.swap(other.mShared);
    }

    friend bool operator==(const MipByteBuffer& a,const MipByteBuffer& b) noexcept
    {
        if(a.mShared && a.mShared==b.mShared) return true;
        return a.readable()==b.readable();
    }
    friend bool operator!=(const MipByteBuffer& a,const MipByteBuffer& b) noexcept { return !(a==b); }
    friend bool operator==(const MipByteBuffer& a,const Storage& b) noexcept { return a.readable()==b; }
    friend bool operator==(const Storage& a,const MipByteBuffer& b) noexcept { return a==b.readable(); }
    friend bool operator!=(const MipByteBuffer& a,const Storage& b) noexcept { return !(a==b); }
    friend bool operator!=(const Storage& a,const MipByteBuffer& b) noexcept { return !(a==b); }
};

inline void swap(MipByteBuffer& a,MipByteBuffer& b) noexcept { a.swap(b); }

// Tracks immutable shared mip allocations within one face/packet payload check.
// Unshared value buffers (sharedIdentity()==nullptr) are always charged in full;
// shared immutable COW buffers are charged once per tracker scope.
struct SharedMipChargeTracker
{
    std::unordered_set<const void*> seen;
    std::unordered_map<const void*,std::size_t> sizes;

    void clear() noexcept
    {
        seen.clear();
        sizes.clear();
    }
    bool contains(const MipByteBuffer& bytes) const noexcept
    {
        const void* id=bytes.sharedIdentity();
        return id && seen.find(id)!=seen.end();
    }
    bool mark(const MipByteBuffer& bytes)
    {
        const void* id=bytes.sharedIdentity();
        if(!id) return false;
        if(!seen.insert(id).second) return false;
        sizes[id]=bytes.size();
        return true;
    }
    std::size_t erase(const MipByteBuffer& bytes) noexcept
    {
        const void* id=bytes.sharedIdentity();
        if(!id) return 0;
        const auto it=sizes.find(id);
        const std::size_t released=it!=sizes.end() ? it->second : 0;
        if(it!=sizes.end()) sizes.erase(it);
        seen.erase(id);
        return released;
    }
    std::size_t overlapBytes(const SharedMipChargeTracker& other) const noexcept
    {
        std::size_t total=0;
        for(const auto& item:sizes)
            if(other.seen.find(item.first)!=other.seen.end()) total+=item.second;
        return total;
    }
    void subtract(const SharedMipChargeTracker& other) noexcept
    {
        for(const void* id:other.seen)
        {
            seen.erase(id);
            sizes.erase(id);
        }
    }
    template<class AddFn>
    bool charge(const MipByteBuffer& bytes,AddFn&& add)
    {
        if(const void* id=bytes.sharedIdentity())
        {
            if(!seen.insert(id).second) return true;
            sizes[id]=bytes.size();
        }
        return add(bytes.size());
    }
};
}
