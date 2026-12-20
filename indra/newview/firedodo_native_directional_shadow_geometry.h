// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <unordered_map>

namespace firedodo_native
{
// Draw transforms, material state and palettes are deliberately outside this
// geometry key. Every draw keeps those inputs. Exact shader-input geometry and
// exact local index tapes have independent ownership keys; hashes are hints.
struct DirectionalShadowGeometryView
{
    const GrassVertex* vertices=nullptr;
    std::size_t vertexCount=0;
    const std::uint32_t* indices=nullptr;
    std::size_t indexCount=0;
    std::uint32_t indexBase=0; // permits comparing an externally based index tape
};

struct DirectionalShadowIndexTapeView
{
    const std::uint32_t* indices=nullptr;
    std::size_t indexCount=0;
    std::uint32_t indexBase=0;
};

inline std::uint64_t directionalShadowIndexTapeHash(const DirectionalShadowIndexTapeView& view)
{
    std::uint64_t hash=1469598103934665603ull;
    const auto bytes=[&](const void* data,std::size_t count) {
        const auto* value=static_cast<const unsigned char*>(data);
        for(std::size_t at=0;at<count;++at) { hash^=value[at]; hash*=1099511628211ull; }
    };
    bytes(&view.indexCount,sizeof(view.indexCount));
    for(std::size_t at=0;at<view.indexCount;++at) {
        const std::uint32_t local=view.indices[at]-view.indexBase; bytes(&local,sizeof(local));
    }
    return hash;
}

inline bool directionalShadowIndexTapeEqual(const DirectionalShadowIndexTapeView& a,
    const DirectionalShadowIndexTapeView& b)
{
    if(a.indexCount!=b.indexCount) return false;
    for(std::size_t at=0;at<a.indexCount;++at)
        if(a.indices[at]-a.indexBase!=b.indices[at]-b.indexBase) return false;
    return true;
}

// A span identifies raw local index words inside one previously owned tape.
// Offsets/counts are triangle-aligned; no index rebasing or corner permutation
// is part of this lookup. The caller resolves source IDs to current storage.
struct DirectionalShadowIndexSpan
{
    std::size_t tape=0,offset=0,count=0;
};

// Shared by live immutable owners and snapshot flat packing. Every stored
// triangle is indexed; long queries use four-triangle anchors. The least
// populated required anchor bounds candidate work, a prefix fingerprint rejects
// candidates in constant time, and exact raw words decide every reuse. Hashes
// are hints, including an injected collision hasher. No source pointers survive
// in this metadata, so flat vector growth cannot invalidate its lookup.
class DirectionalShadowIndexSpanMatcher
{
public:
    using Hasher=std::uint64_t(*)(const DirectionalShadowIndexTapeView&);
private:
    static constexpr std::uint32_t missing=UINT32_MAX;
    static constexpr std::uint64_t polynomial=0x9e3779b185ebca87ull;
    struct Tape { std::size_t source=0,count=0; std::vector<std::uint64_t> prefix; };
    struct Anchor { std::uint32_t head=missing,count=0; };
    struct Entry { std::uint32_t next=missing,tape=0,offset=0; };
    struct Index {
        std::unordered_map<std::uint64_t,Anchor> anchors;
        std::vector<Entry> entries;
    };
    Hasher mHash;
    std::vector<Tape> mTapes;
    Index mTriangles,mBlocks;
    static std::uint64_t power(std::size_t exponent) {
        std::uint64_t result=1,base=polynomial;
        while(exponent) { if(exponent&1) result*=base; base*=base; exponent>>=1; }
        return result;
    }
    static void prepare(Index& index,const std::vector<std::uint64_t>& hashes) {
        if(hashes.size()>std::size_t(missing)-index.entries.size())
            throw std::length_error("shadow-span-entry-limit");
        const auto required=index.entries.size()+hashes.size();
        if(required>index.entries.capacity()) {
            const auto growth=index.entries.capacity()>std::size_t(missing)/2?
                std::size_t(missing):index.entries.capacity()*2;
            index.entries.reserve((std::max)(required,growth));
        }
        for(auto hash:hashes) index.anchors.try_emplace(hash);
    }
    static void removeEmpty(Index& index,const std::vector<std::uint64_t>& hashes) noexcept {
        for(auto hash:hashes) {
            const auto at=index.anchors.find(hash);
            if(at!=index.anchors.end() && !at->second.count) index.anchors.erase(at);
        }
    }
    static void publish(Index& index,const std::vector<std::uint64_t>& hashes,
        std::uint32_t tape) noexcept {
        for(std::size_t at=0;at<hashes.size();++at) {
            auto& anchor=index.anchors.find(hashes[at])->second;
            index.entries.push_back({anchor.head,tape,static_cast<std::uint32_t>(at*3)});
            anchor.head=static_cast<std::uint32_t>(index.entries.size()-1); ++anchor.count;
        }
    }
public:
    explicit DirectionalShadowIndexSpanMatcher(Hasher hash=directionalShadowIndexTapeHash):
        mHash(hash?hash:directionalShadowIndexTapeHash) {}
    void add(const DirectionalShadowIndexTapeView& view,std::size_t source)
    {
        if(!view.indices || !view.indexCount || view.indexCount%3 || view.indexCount>missing ||
            mTapes.size()>=missing) throw std::invalid_argument("shadow-span-tape");
        Tape tape; tape.source=source; tape.count=view.indexCount;
        const auto triangles=view.indexCount/3;
        std::vector<std::uint64_t> triangleHashes,blockHashes;
        try {
            tape.prefix.resize(triangles+1);
            triangleHashes.reserve(triangles);
            blockHashes.reserve(triangles>=4?triangles-3:0);
            for(std::size_t at=0;at<triangles;++at) {
                const DirectionalShadowIndexTapeView triangle{view.indices+at*3,3,0};
                tape.prefix[at+1]=tape.prefix[at]*polynomial+directionalShadowIndexTapeHash(triangle);
                triangleHashes.push_back(mHash(triangle));
                if(at+4<=triangles) blockHashes.push_back(mHash({view.indices+at*3,12,0}));
            }
            if(mTapes.size()==mTapes.capacity())
                mTapes.reserve((std::max)(mTapes.size()+1,mTapes.capacity()*2));
            prepare(mTriangles,triangleHashes); prepare(mBlocks,blockHashes);
        }
        catch(...) {
            // Preparation may grow capacity or insert empty hash buckets, but
            // no occurrence, source tape or public ownership counter is live.
            removeEmpty(mTriangles,triangleHashes); removeEmpty(mBlocks,blockHashes); throw;
        }
        const auto ordinal=static_cast<std::uint32_t>(mTapes.size());
        mTapes.push_back(std::move(tape));
        // Trivial entries and all vector capacities/buckets are preallocated.
        publish(mTriangles,triangleHashes,ordinal); publish(mBlocks,blockHashes,ordinal);
    }
    template<class Resolver>
    bool find(const DirectionalShadowIndexTapeView& view,Resolver&& resolve,
        DirectionalShadowIndexSpan& result) const
    {
        if(!view.indices || !view.indexCount || view.indexCount%3 || view.indexCount>missing)
            return false;
        const bool blocks=view.indexCount>=12;
        const auto& index=blocks?mBlocks:mTriangles;
        const std::size_t width=blocks?12:3;
        const Anchor* selected=nullptr; std::size_t selectedOffset=0;
        for(std::size_t at=0;at+width<=view.indexCount;at+=3) {
            const auto hash=mHash({view.indices+at,width,0});
            const auto match=index.anchors.find(hash);
            // A contained tape must contain every aligned query anchor.
            if(match==index.anchors.end() || !match->second.count) return false;
            if(!selected || match->second.count<selected->count) {
                selected=&match->second; selectedOffset=at;
                if(selected->count==1) break;
            }
        }
        if(!selected) return false;
        std::uint64_t fingerprint=0;
        for(std::size_t at=0;at<view.indexCount;at+=3)
            fingerprint=fingerprint*polynomial+directionalShadowIndexTapeHash({view.indices+at,3,0});
        const auto factor=power(view.indexCount/3);
        for(auto entry=selected->head;entry!=missing;entry=index.entries[entry].next) {
            const auto& occurrence=index.entries[entry]; const auto& tape=mTapes[occurrence.tape];
            if(occurrence.offset<selectedOffset) continue;
            const auto offset=std::size_t(occurrence.offset)-selectedOffset;
            if(offset>tape.count || view.indexCount>tape.count-offset) continue;
            const auto first=offset/3,last=(offset+view.indexCount)/3;
            if(tape.prefix[last]-tape.prefix[first]*factor!=fingerprint) continue;
            const auto* stored=resolve(tape.source);
            if(stored && directionalShadowIndexTapeEqual({view.indices,view.indexCount,0},
                {stored+offset,view.indexCount,0})) {
                result={tape.source,offset,view.indexCount}; return true;
            }
        }
        return false;
    }
};

inline std::uint64_t directionalShadowGeometryHash(const DirectionalShadowGeometryView& view)
{
    std::uint64_t hash=1469598103934665603ull;
    const auto bytes=[&](const void* data,std::size_t count) {
        const auto* value=static_cast<const unsigned char*>(data);
        for(std::size_t at=0;at<count;++at) { hash^=value[at]; hash*=1099511628211ull; }
    };
    bytes(&view.vertexCount,sizeof(view.vertexCount)); bytes(&view.indexCount,sizeof(view.indexCount));
    for(std::size_t at=0;at<view.vertexCount;++at) {
        const auto& value=view.vertices[at];
        bytes(value.position.data(),sizeof(value.position)); bytes(value.normal.data(),sizeof(value.normal));
        bytes(value.uv.data(),sizeof(value.uv)); bytes(value.color.data(),sizeof(value.color));
        bytes(value.weights.data(),sizeof(value.weights));
    }
    for(std::size_t at=0;at<view.indexCount;++at) {
        const std::uint32_t local=view.indices[at]-view.indexBase; bytes(&local,sizeof(local));
    }
    return hash;
}

inline bool directionalShadowGeometryEqual(const DirectionalShadowGeometryView& a,
    const DirectionalShadowGeometryView& b)
{
    if(a.vertexCount!=b.vertexCount || a.indexCount!=b.indexCount) return false;
    for(std::size_t at=0;at<a.vertexCount;++at) {
        const auto& x=a.vertices[at]; const auto& y=b.vertices[at];
        if(std::memcmp(x.position.data(),y.position.data(),sizeof(x.position)) ||
           std::memcmp(x.normal.data(),y.normal.data(),sizeof(x.normal)) ||
           std::memcmp(x.uv.data(),y.uv.data(),sizeof(x.uv)) ||
           std::memcmp(x.color.data(),y.color.data(),sizeof(x.color)) ||
           std::memcmp(x.weights.data(),y.weights.data(),sizeof(x.weights))) return false;
    }
    return directionalShadowIndexTapeEqual({a.indices,a.indexCount,a.indexBase},
        {b.indices,b.indexCount,b.indexBase});
}

// Geometry owners can share an exact local tape even when their vertices differ.
// Expose only vector-like const access, and keep the allocation alive independently
// of its interning store and every source/captured draw.
class DirectionalShadowSharedIndexTape
{
    std::shared_ptr<const std::vector<std::uint32_t>> mOwned;
    std::size_t mFirst=0,mCount=0;
    const std::vector<std::uint32_t>& values() const {
        static const std::vector<std::uint32_t> empty;
        return mOwned?*mOwned:empty;
    }
public:
    using const_iterator=std::vector<std::uint32_t>::const_iterator;
    DirectionalShadowSharedIndexTape()=default;
    explicit DirectionalShadowSharedIndexTape(std::shared_ptr<const std::vector<std::uint32_t>> owned):
        mOwned(std::move(owned)),mCount(mOwned?mOwned->size():0) {}
    DirectionalShadowSharedIndexTape(std::shared_ptr<const std::vector<std::uint32_t>> owned,
        std::size_t first,std::size_t count):mOwned(std::move(owned)) {
        if(!mOwned || first>mOwned->size() || count>mOwned->size()-first) {
            mOwned.reset(); return;
        }
        mFirst=first; mCount=count;
    }
    std::size_t size() const { return mCount; }
    bool empty() const { return !mCount; }
    const std::uint32_t* data() const { return mFirst?values().data()+mFirst:values().data(); }
    const_iterator begin() const { return values().begin()+mFirst; }
    const_iterator end() const { return begin()+mCount; }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const { return end(); }
    const std::uint32_t& operator[](std::size_t index) const { return values()[mFirst+index]; }
    const std::uint32_t& at(std::size_t index) const {
        if(index>=mCount) throw std::out_of_range("shadow-index-span");
        return values().at(mFirst+index);
    }
    const std::uint32_t& front() const { return (*this)[0]; }
    const std::uint32_t& back() const { return (*this)[mCount-1]; }
    friend bool operator==(const DirectionalShadowSharedIndexTape& a,
        const DirectionalShadowSharedIndexTape& b) {
        return a.size()==b.size() && std::equal(a.begin(),a.end(),b.begin());
    }
    friend bool operator!=(const DirectionalShadowSharedIndexTape& a,
        const DirectionalShadowSharedIndexTape& b) { return !(a==b); }
    friend bool operator==(const DirectionalShadowSharedIndexTape& a,
        const std::vector<std::uint32_t>& b) {
        return a.size()==b.size() && std::equal(a.begin(),a.end(),b.begin());
    }
    friend bool operator==(const std::vector<std::uint32_t>& a,
        const DirectionalShadowSharedIndexTape& b) { return b==a; }
    friend bool operator!=(const DirectionalShadowSharedIndexTape& a,
        const std::vector<std::uint32_t>& b) { return !(a==b); }
    friend bool operator!=(const std::vector<std::uint32_t>& a,
        const DirectionalShadowSharedIndexTape& b) { return !(b==a); }
};

struct DirectionalShadowOwnedGeometry
{
    std::vector<GrassVertex> vertices;
    DirectionalShadowSharedIndexTape indices;
    DirectionalShadowGeometryView view() const {
        return {vertices.data(),vertices.size(),indices.data(),indices.size(),0};
    }
};

class DirectionalShadowGeometryStore
{
public:
    using Hasher=std::uint64_t(*)(const DirectionalShadowGeometryView&);
    using IndexHasher=std::uint64_t(*)(const DirectionalShadowIndexTapeView&);
private:
    Hasher mHash;
    IndexHasher mIndexHash;
    std::unordered_multimap<std::uint64_t,std::shared_ptr<const DirectionalShadowOwnedGeometry>> mOwned;
    std::unordered_multimap<std::uint64_t,std::shared_ptr<const std::vector<std::uint32_t>>> mIndexTapes;
    std::vector<std::shared_ptr<const std::vector<std::uint32_t>>> mIndexOwners;
    DirectionalShadowIndexSpanMatcher mSpanMatcher;
    std::size_t mVertices=0,mIndices=0,mReuses=0,mIndexReuses=0,mSpanReuses=0,mSpanSaved=0;
public:
    explicit DirectionalShadowGeometryStore(Hasher hash=directionalShadowGeometryHash,
        IndexHasher indexHash=directionalShadowIndexTapeHash):
        mHash(hash?hash:directionalShadowGeometryHash),
        mIndexHash(indexHash?indexHash:directionalShadowIndexTapeHash),mSpanMatcher(mIndexHash) {}
    std::size_t vertexCount() const { return mVertices; }
    std::size_t indexCount() const { return mIndices; }
    std::size_t reuseCount() const { return mReuses; }
    std::size_t indexReuseCount() const { return mIndexReuses; }
    std::size_t indexSpanReuseCount() const { return mSpanReuses; }
    std::size_t indexSpanSavedCount() const { return mSpanSaved; }
    GrassCheck intern(std::vector<GrassVertex>&& vertices,std::vector<std::uint32_t>&& indices,
        std::size_t vertexLimit,std::size_t indexLimit,
        std::shared_ptr<const DirectionalShadowOwnedGeometry>& output,const char** diagnostic=nullptr)
    {
        output.reset(); if(diagnostic) *diagnostic="none";
        if(vertices.empty() || indices.empty()) return GrassCheck::Missing;
        if(indices.size()%3) return GrassCheck::InvalidData;
        for(auto index:indices) if(index>=vertices.size()) return GrassCheck::InvalidData;
        try
        {
            const DirectionalShadowGeometryView view{vertices.data(),vertices.size(),indices.data(),indices.size(),0};
            const auto hash=mHash(view); const auto matches=mOwned.equal_range(hash);
            for(auto at=matches.first;at!=matches.second;++at) if(directionalShadowGeometryEqual(view,at->second->view())) {
                output=at->second; ++mReuses; return GrassCheck::Ready;
            }
            const DirectionalShadowIndexTapeView indexView{indices.data(),indices.size(),0};
            const auto indexHash=mIndexHash(indexView); const auto indexMatches=mIndexTapes.equal_range(indexHash);
            std::shared_ptr<const std::vector<std::uint32_t>> tape;
            for(auto at=indexMatches.first;at!=indexMatches.second;++at)
                if(directionalShadowIndexTapeEqual(indexView,{at->second->data(),at->second->size(),0})) {
                    tape=at->second; break;
                }
            DirectionalShadowIndexSpan span; bool reusedSpan=false;
            if(!tape && mSpanMatcher.find(indexView,[&](std::size_t source) {
                return mIndexOwners[source]->data();
            },span)) {
                tape=mIndexOwners[span.tape]; reusedSpan=true;
            }
            if(mVertices>vertexLimit || vertices.size()>vertexLimit-mVertices) {
                if(diagnostic) *diagnostic="shadow-vertex-count-limit"; return GrassCheck::Limit;
            }
            if(mIndices>indexLimit || (!tape && indices.size()>indexLimit-mIndices)) {
                if(diagnostic) *diagnostic="shadow-index-count-limit"; return GrassCheck::Limit;
            }
            const bool reusedTape=static_cast<bool>(tape);
            auto owned=std::make_shared<DirectionalShadowOwnedGeometry>();
            owned->vertices=std::move(vertices);
            if(!tape) tape=std::make_shared<const std::vector<std::uint32_t>>(std::move(indices));
            owned->indices=reusedSpan?DirectionalShadowSharedIndexTape(tape,span.offset,span.count):
                DirectionalShadowSharedIndexTape(tape);
            if(!reusedTape)
            {
                // A new immutable allocation and its lookup metadata publish
                // together. If preparation fails, erase both ownership entries.
                if(mIndexOwners.size()==mIndexOwners.capacity())
                    mIndexOwners.reserve((std::max)(mIndexOwners.size()+1,mIndexOwners.capacity()*2));
                const auto inserted=mIndexTapes.emplace(indexHash,tape);
                decltype(mOwned)::iterator geometry;
                try { geometry=mOwned.emplace(hash,owned); }
                catch(...) { mIndexTapes.erase(inserted); throw; }
                try { mSpanMatcher.add({tape->data(),tape->size(),0},mIndexOwners.size()); }
                catch(...) { mOwned.erase(geometry); mIndexTapes.erase(inserted); throw; }
                mIndexOwners.push_back(tape);
            }
            else mOwned.emplace(hash,owned);
            mVertices+=owned->vertices.size();
            if(reusedTape) ++mIndexReuses; else mIndices+=owned->indices.size();
            if(reusedSpan) { ++mSpanReuses; mSpanSaved+=owned->indices.size(); }
            output=std::move(owned); return GrassCheck::Ready;
        }
        catch(...) { return GrassCheck::Limit; }
    }
};
}
