// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_kept_surfaces_internal.h
 * @brief Memory that is kept for the surfaces of the world while dynamic resolution changes their size.
 *
 * Every surface that follows the size of the world has to be made again when that size changes. Nearly all of that
 * time goes to asking Windows for memory: about 55 ms for the 61 surfaces of a path traced picture, against 1 ms when
 * the memory is already there. So while dynamic resolution is on, each of these surfaces has a piece of memory of its
 * own, large enough for the largest size, and the next surface of another size is laid out in the same piece.
 * While it is off nothing here is used, and the surfaces are made exactly as before.
 *
 * The graphics card runs its work in order, so the old surface may still be in use by the picture before: the new one
 * is only touched by work that is handed in later. Each new surface first gets a barrier that says so, and is emptied,
 * because what the memory holds is no picture of that size. (A surface with memory of its own starts empty as well.)
 *
 * What the filters remember is resampled to the new size in the same go. A filter over several pictures has two
 * surfaces, one to read and one to fill, so the new one that will be read lies where the old one to be filled was.
 */
#pragma once

#include <d3d12.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace firedodo_d3d12_kept_surfaces
{
    // Every surface in kept memory holds its memory under this name, so the memory lives as long as anything lies in it,
    // whatever order things are let go in.
    inline constexpr GUID kKeptMemoryGuid = {
        0x6f1f2f0b, 0x8d0e, 0x4d5b, {0x9a, 0x41, 0x27, 0x5e, 0x10, 0xc4, 0x9b, 0x3d}};

    // The memory a surface lies in, or null when it has memory of its own. The surface keeps it alive.
    inline ID3D12Heap* keptMemoryOf(ID3D12Object* surface) noexcept
    {
        IUnknown* held = nullptr;
        UINT size = sizeof(held);
        if (!surface || FAILED(surface->GetPrivateData(kKeptMemoryGuid, &size, &held)) || !held) return nullptr;
        held->Release();
        return static_cast<ID3D12Heap*>(held);
    }

    // Only the memory can be given a priority or be moved by Windows, never a surface that lies in it.
    inline bool isKeptSurface(ID3D12Object* object) noexcept { return keptMemoryOf(object) != nullptr; }

    inline HRESULT createOwnMemorySurface(
        ID3D12Device* dev, const D3D12_HEAP_PROPERTIES* properties, D3D12_HEAP_FLAGS flags,
        const D3D12_RESOURCE_DESC* desc, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear,
        ID3D12Resource** out) noexcept
    {
        ID3D12Resource* made = nullptr;
        const HRESULT hr = dev->CreateCommittedResource(
            properties, flags, desc, state, clear, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&made));
        if (made) (void)made->SetName(L"Firedodo_WorldSurface"); // the caller has a better name
        *out = made;
        return hr;
    }

    // How the surface a filter filled last is resampled to the new size, so that the filter goes on as if nothing had
    // happened.
    enum class Carry : std::uint8_t
    {
        Smooth,  // light: blended from the four nearest points
        Guided,  // light with a depth surface beside it: only points of the same thing are blended
        Nearest, // depth
        Bits     // packed whole numbers
    };

    // What the resampling needs from the outside: a root signature with 8 constants (the new and the old size and how),
    // 2 readable surfaces and 1 to fill.
    struct Programs
    {
        ID3D12RootSignature* rootSignature = nullptr;
        ID3D12PipelineState* carry = nullptr;
        ID3D12PipelineState* carryBits = nullptr;
        bool ready() const noexcept { return rootSignature && carry && carryBits; }
    };

    class Store
    {
    public:
        // From now on surfaces get kept memory, large enough for a world of top size. Call it when nothing is in use.
        void begin(ID3D12Device* dev, ID3D12CommandQueue* queue, std::uint32_t topW, std::uint32_t topH) noexcept
        {
            if (mOn && mDevice == dev && mQueue == queue && mTopW == topW && mTopH == topH) return;
            end();
            if (!dev || !queue || topW == 0u || topH == 0u || !makeRecorder(dev)) return;
            mDevice = dev;
            mQueue = queue;
            mTopW = mNowW = topW;
            mTopH = mNowH = topH;
            mOn = true;
        }

        // Everything goes back to memory of its own. Call it when nothing is in use.
        void end() noexcept
        {
            waitForAll();
            for (auto& entry : mTouches) releaseTouch(entry);
            mTouches.clear();
            for (auto& job : mCarries)
            {
                job.from->Release();
                if (job.guide) job.guide->Release();
            }
            mCarries.clear();
            for (auto& piece : mPieces) releasePiece(piece);
            mPieces.clear();
            for (auto& old : mOld) old.object->Release();
            mOld.clear();
            releaseRecorder();
            mOn = false;
            mTogether = false;
            mDevice = nullptr;
            mQueue = mOtherQueue = nullptr;
            mTopW = mTopH = mNowW = mNowH = 0u;
        }

        bool on() const noexcept { return mOn; }
        bool on(ID3D12Device* dev) const noexcept { return mOn && (mDevice == dev || sameObject(mDevice, dev)); }
        bool together() const noexcept { return mTogether; }
        bool fits(std::uint32_t topW, std::uint32_t topH) const noexcept { return mOn && mTopW == topW && mTopH == topH; }
        void setSize(std::uint32_t w, std::uint32_t h) noexcept { mNowW = w; mNowH = h; }

        // The same meaning as ID3D12Device::CreateCommittedResource. The piece of memory belongs to owner: the pointer
        // that will hold the surface. twoPieces is for a surface that a filter remembers and that has no twin: the new
        // one then lies beside the old one instead of on top of it.
        HRESULT create(
            ID3D12Device* dev, const D3D12_HEAP_PROPERTIES* properties, D3D12_HEAP_FLAGS flags,
            const D3D12_RESOURCE_DESC* desc, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear,
            ID3D12Resource** out, const void* owner, bool twoPieces) noexcept
        {
            if (on(dev) && properties && desc && out && properties->Type == D3D12_HEAP_TYPE_DEFAULT &&
                flags == D3D12_HEAP_FLAG_NONE)
            {
                *out = makeInPiece(*desc, state, clear, owner, twoPieces);
                if (*out) return S_OK;
            }
            return createOwnMemorySurface(dev, properties, flags, desc, state, clear, out);
        }

        // Two surfaces of the same kind and size swap memory at a change. Only the first is remembered by a filter: the
        // new one then lies where the other one was, and the old one can still be read.
        bool trade(const void* remembered, const void* other) noexcept
        {
            Piece *a = pieceOf(remembered), *b = pieceOf(other);
            if (!mTogether || !a || !b || a->flags != b->flags || a->bytes != b->bytes || a->bytes == 0u) return false;
            std::swap(a->owner, b->owner);
            return true;
        }

        // All surfaces made between these two get their first barrier in one go, and what the filters remember is
        // carried over. finishTogether hands the work to the graphics card.
        void beginTogether() noexcept
        {
            mTogether = mOn;
            mLost = false;
        }

        // from: the old surface that was filled last, to: the new one the filter will read, state: what both rest in.
        // guide: the old depth surface that goes with from.
        void carry(ID3D12Resource* from, ID3D12Resource* to, D3D12_RESOURCE_STATES state, Carry how,
                   ID3D12Resource* guide = nullptr) noexcept
        {
            if (!mTogether || !from || !to) return;
            try
            {
                mCarries.push_back({from, to, guide, state, how});
                from->AddRef();
                if (guide) guide->AddRef();
                keepRoom();
            }
            catch (...) { mLost = true; }
        }

        // False: the new surfaces cannot be used.
        bool finishTogether(const Programs& programs) noexcept
        {
            if (!mTogether) return false;
            mTogether = false;
            return handIn(&programs);
        }
        // False: the filters have to start over at the latest change.
        bool carriedAll() const noexcept { return !mLost; }

        // A second queue that also works on these surfaces. What it is given from now on starts when the surfaces that have
        // been made are ready.
        void setOtherQueue(ID3D12CommandQueue* queue) noexcept { mOtherQueue = queue; }

        // Memory whose surface nobody holds any longer is given back. Cheap; call it now and then.
        void giveBackUnused() noexcept
        {
            if (!mOn || mTogether) return;
            retireOld();
            for (std::size_t i = 0u; i < mPieces.size();)
            {
                auto& piece = mPieces[i];
                if (piece.now)
                {
                    piece.now->AddRef();
                    if (piece.now->Release() == 1u) ++piece.alone;
                    else piece.alone = 0u;
                }
                if (piece.alone >= 3u && allDone())
                {
                    releasePiece(piece);
                    mPieces.erase(mPieces.begin() + static_cast<std::ptrdiff_t>(i));
                    continue;
                }
                ++i;
            }
        }

        std::uint64_t bytes() const noexcept
        {
            std::uint64_t sum = 0u;
            for (const auto& piece : mPieces) sum += piece.bytes * ((piece.heap[0] ? 1u : 0u) + (piece.heap[1] ? 1u : 0u));
            return sum;
        }
        std::size_t pieces() const noexcept { return mPieces.size(); }
        std::uint64_t memoryAsked() const noexcept { return mMemoryAsked; } // how many times Windows was asked for memory
        std::uint32_t latestTouched() const noexcept { return mLatestTouched; }
        std::uint32_t latestCarried() const noexcept { return mLatestCarried; }

    private:
        struct Piece
        {
            const void* owner = nullptr;
            std::array<ID3D12Heap*, 2> heap{};
            std::uint64_t bytes = 0u;
            D3D12_HEAP_FLAGS flags = D3D12_HEAP_FLAG_NONE;
            std::uint32_t which = 0u;
            std::uint32_t alone = 0u;
            ID3D12Resource* now = nullptr; // the latest surface in this memory
        };
        struct Touch
        {
            ID3D12Resource* before = nullptr; // the surface that had the memory, may be null
            ID3D12Resource* after = nullptr;
            ID3D12Heap* memory = nullptr;     // held by after
            D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
            D3D12_CLEAR_VALUE clear{};
            bool hasClear = false;
        };
        struct CarryJob
        {
            ID3D12Resource* from = nullptr;
            ID3D12Resource* to = nullptr;
            ID3D12Resource* guide = nullptr;
            D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
            Carry how = Carry::Smooth;
        };
        struct Old
        {
            IUnknown* object = nullptr;
            std::uint64_t fence = 0u;
        };

        static constexpr std::uint32_t kRounds = 4u;       // lists that can be on their way at a time
        static constexpr std::uint32_t kDescriptors = 256u; // for each of them

        // One and the same object can be known under several interfaces.
        static bool sameObject(IUnknown* a, IUnknown* b) noexcept
        {
            IUnknown *first = nullptr, *second = nullptr;
            const bool same = a && b && SUCCEEDED(a->QueryInterface(__uuidof(IUnknown), reinterpret_cast<void**>(&first))) &&
                SUCCEEDED(b->QueryInterface(__uuidof(IUnknown), reinterpret_cast<void**>(&second))) && first == second;
            if (first) first->Release();
            if (second) second->Release();
            return same;
        }

        Piece* pieceOf(const void* owner) noexcept
        {
            const auto found = std::find_if(mPieces.begin(), mPieces.end(), [&](const Piece& p) { return p.owner == owner; });
            return found == mPieces.end() ? nullptr : &*found;
        }

        static std::uint64_t up(std::uint64_t value, std::uint64_t to) noexcept { return (value + to - 1u) / to * to; }

        static D3D12_HEAP_FLAGS heapFlagsFor(const D3D12_RESOURCE_DESC& desc) noexcept
        {
            if (desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER) return D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
            return (desc.Flags & (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) != 0
                ? D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES
                : D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES;
        }

        // The same surface in a world of the largest size.
        D3D12_RESOURCE_DESC atTop(D3D12_RESOURCE_DESC desc) const noexcept
        {
            const double scaleW = static_cast<double>(mTopW) / std::max(1u, mNowW);
            const double scaleH = static_cast<double>(mTopH) / std::max(1u, mNowH);
            if (desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER)
            {
                if (scaleW * scaleH > 1.0) desc.Width = up(static_cast<std::uint64_t>(desc.Width * scaleW * scaleH) + 65536u, 65536u);
                return desc;
            }
            if (scaleW > 1.0) desc.Width = static_cast<std::uint64_t>(desc.Width * scaleW) + 8u;
            if (scaleH > 1.0) desc.Height = static_cast<std::uint32_t>(desc.Height * scaleH) + 8u;
            if (desc.MipLevels > 1u && (scaleW > 1.0 || scaleH > 1.0))
            {
                std::uint32_t most = 1u;
                for (std::uint64_t side = std::max<std::uint64_t>(desc.Width, desc.Height); side > 1u; side >>= 1u) ++most;
                desc.MipLevels = static_cast<std::uint16_t>(std::min<std::uint32_t>(desc.MipLevels + 1u, most));
            }
            return desc;
        }

        ID3D12Heap* makeHeap(std::uint64_t bytes, D3D12_HEAP_FLAGS flags) noexcept
        {
            D3D12_HEAP_DESC hd{};
            hd.SizeInBytes = bytes;
            hd.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
            hd.Properties.CreationNodeMask = 1u;
            hd.Properties.VisibleNodeMask = 1u;
            hd.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
            hd.Flags = flags;
            ID3D12Heap* heap = nullptr;
            if (FAILED(mDevice->CreateHeap(&hd, __uuidof(ID3D12Heap), reinterpret_cast<void**>(&heap))) || !heap) return nullptr;
            (void)heap->SetName(L"Firedodo_KeptWorldSurfaceHeap");
            ++mMemoryAsked;
            // These surfaces are drawn to in every picture, like the ones with memory of their own.
            ID3D12Device1* dev1 = nullptr;
            if (SUCCEEDED(mDevice->QueryInterface(__uuidof(ID3D12Device1), reinterpret_cast<void**>(&dev1))) && dev1)
            {
                const D3D12_RESIDENCY_PRIORITY priority = D3D12_RESIDENCY_PRIORITY_MAXIMUM;
                ID3D12Pageable* objects[1] = {heap};
                (void)dev1->SetResidencyPriority(1u, objects, &priority);
                dev1->Release();
            }
            return heap;
        }

        // Null: the surface has to get memory of its own.
        ID3D12Resource* makeInPiece(
            const D3D12_RESOURCE_DESC& desc, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear,
            const void* owner, bool twoPieces) noexcept
        {
            const D3D12_RESOURCE_ALLOCATION_INFO need = mDevice->GetResourceAllocationInfo(0u, 1u, &desc);
            if (need.SizeInBytes == 0u || need.SizeInBytes == UINT64_MAX ||
                need.Alignment > D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT) return nullptr;
            const D3D12_HEAP_FLAGS flags = heapFlagsFor(desc);
            try
            {
                if (!pieceOf(owner))
                {
                    mPieces.push_back({});
                    mPieces.back().owner = owner;
                }
                mTouches.reserve(mTouches.size() + 1u);
                keepRoom();
            }
            catch (...) { return nullptr; }
            Piece& piece = *pieceOf(owner);
            piece.alone = 0u;
            if (piece.flags != flags || piece.bytes < need.SizeInBytes)
            {
                // The first surface of this owner, or one that does not fit after all.
                for (auto& heap : piece.heap) drop(heap); // what still lies in it keeps it alive
                drop(piece.now);
                const D3D12_RESOURCE_DESC top = atTop(desc);
                const D3D12_RESOURCE_ALLOCATION_INFO most = mDevice->GetResourceAllocationInfo(0u, 1u, &top);
                piece.bytes = up(std::max(need.SizeInBytes, most.SizeInBytes == UINT64_MAX ? 0u : most.SizeInBytes), 65536u);
                piece.flags = flags;
                piece.which = 0u;
                // Both at once, so that no change of size has to ask for memory.
                for (std::uint32_t i = 0u; i < (twoPieces ? 2u : 1u); ++i) piece.heap[i] = makeHeap(piece.bytes, flags);
            }
            else if (twoPieces) piece.which ^= 1u;
            ID3D12Heap* const memory = piece.heap[piece.which];
            ID3D12Resource* made = nullptr;
            if (!memory || FAILED(mDevice->CreatePlacedResource(
                    memory, 0u, &desc, state, clear, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&made))) || !made)
            {
                piece.bytes = 0u; // starts over the next time
                return nullptr;
            }
            (void)made->SetName(L"Firedodo_KeptWorldSurface"); // the caller has a better name
            if (FAILED(made->SetPrivateDataInterface(kKeptMemoryGuid, memory)))
            {
                made->Release();
                return nullptr;
            }
            Touch touch{};
            // With two pieces the surface that had this memory was replaced one size ago.
            if (twoPieces) drop(piece.now);
            touch.before = piece.now; // the piece hands over its reference
            touch.after = made;
            touch.memory = memory;
            touch.state = state;
            if (clear)
            {
                touch.clear = *clear;
                touch.hasClear = true;
            }
            made->AddRef(); // for the piece
            made->AddRef(); // until its first barrier is on its way
            piece.now = made;
            mTouches.push_back(touch);
            if (mTogether || handIn(nullptr)) return made;
            made->Release();
            return nullptr;
        }

        // Everything that is on its way ends up among the old ones. With the room set aside, nothing can get lost there.
        void keepRoom() { mOld.reserve(mOld.size() + 2u * (mTouches.size() + mCarries.size() + 1u)); }

        void releaseTouch(Touch& touch) noexcept
        {
            if (touch.before) touch.before->Release();
            if (touch.after) touch.after->Release();
            touch = {};
        }
        void releasePiece(Piece& piece) noexcept
        {
            if (piece.now) piece.now->Release();
            for (auto* heap : piece.heap)
            {
                if (heap) heap->Release();
            }
            piece = {};
        }

        // --- the graphics card's part ---

        bool makeRecorder(ID3D12Device* dev) noexcept
        {
            for (auto& allocator : mAllocators)
            {
                if (FAILED(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator),
                        reinterpret_cast<void**>(&allocator))) || !allocator) return failRecorder();
            }
            if (FAILED(dev->CreateCommandList(0u, D3D12_COMMAND_LIST_TYPE_DIRECT, mAllocators[0], nullptr,
                    __uuidof(ID3D12GraphicsCommandList), reinterpret_cast<void**>(&mList))) || !mList) return failRecorder();
            (void)mList->SetName(L"Firedodo_KeptSurfacesList");
            (void)mList->Close();
            if (FAILED(dev->CreateFence(0u, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), reinterpret_cast<void**>(&mFence))) || !mFence) return failRecorder();
            (void)mFence->SetName(L"Firedodo_KeptSurfacesFence");
            const auto heap = [&](D3D12_DESCRIPTOR_HEAP_TYPE type, std::uint32_t count, D3D12_DESCRIPTOR_HEAP_FLAGS flags,
                                  const wchar_t* name, ID3D12DescriptorHeap*& made) {
                D3D12_DESCRIPTOR_HEAP_DESC hd{};
                hd.Type = type;
                hd.NumDescriptors = count;
                hd.Flags = flags;
                if (FAILED(dev->CreateDescriptorHeap(&hd, __uuidof(ID3D12DescriptorHeap), reinterpret_cast<void**>(&made))) || !made) return false;
                (void)made->SetName(name);
                return true;
            };
            if (!heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kRounds * kDescriptors, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, L"Firedodo_KeptSurfacesViews", mGpuViews) ||
                !heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1u, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, L"Firedodo_KeptSurfacesClearView", mCpuView) ||
                !heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1u, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, L"Firedodo_KeptSurfacesRtv", mRtv) ||
                !heap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1u, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, L"Firedodo_KeptSurfacesDsv", mDsv)) return failRecorder();
            mViewSize = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            mRoundFence.fill(0u);
            mFenceValue = 0u;
            mRound = 0u;
            return true;
        }
        bool failRecorder() noexcept
        {
            releaseRecorder();
            return false;
        }
        template <typename T> static void drop(T*& object) noexcept
        {
            if (object) object->Release();
            object = nullptr;
        }
        void releaseRecorder() noexcept
        {
            drop(mList);
            for (auto& allocator : mAllocators) drop(allocator);
            drop(mFence);
            drop(mGpuViews);
            drop(mCpuView);
            drop(mRtv);
            drop(mDsv);
        }

        bool allDone() const noexcept { return !mFence || mFence->GetCompletedValue() >= mFenceValue; }
        void waitFor(std::uint64_t value) noexcept
        {
            // A null event makes the call return when the fence gets there.
            if (mFence && mFence->GetCompletedValue() < value) (void)mFence->SetEventOnCompletion(value, nullptr);
        }
        void waitForAll() noexcept { waitFor(mFenceValue); }
        void retireOld() noexcept
        {
            const std::uint64_t done = mFence ? mFence->GetCompletedValue() : UINT64_MAX;
            for (std::size_t i = 0u; i < mOld.size();)
            {
                if (mOld[i].fence > done) { ++i; continue; }
                mOld[i].object->Release();
                mOld[i] = mOld.back();
                mOld.pop_back();
            }
        }

        static bool wholeNumbers(DXGI_FORMAT format) noexcept
        {
            switch (format)
            {
                case DXGI_FORMAT_R32_UINT:
                case DXGI_FORMAT_R16_UINT:
                case DXGI_FORMAT_R8_UINT:
                case DXGI_FORMAT_R32G32_UINT:
                case DXGI_FORMAT_R16G16_UINT:
                case DXGI_FORMAT_R8G8B8A8_UINT:
                case DXGI_FORMAT_R16G16B16A16_UINT:
                case DXGI_FORMAT_R32G32B32A32_UINT:
                    return true;
                default:
                    return false;
            }
        }

        void transition(ID3D12Resource* surface, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
        {
            if (from == to) return;
            D3D12_RESOURCE_BARRIER b{};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.pResource = surface;
            b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            b.Transition.StateBefore = from;
            b.Transition.StateAfter = to;
            mBarriers.push_back(b);
        }
        void flushBarriers() noexcept
        {
            if (!mBarriers.empty()) mList->ResourceBarrier(static_cast<UINT>(mBarriers.size()), mBarriers.data());
            mBarriers.clear();
        }

        D3D12_CPU_DESCRIPTOR_HANDLE cpuView(std::uint32_t index) const noexcept
        {
            D3D12_CPU_DESCRIPTOR_HANDLE h = mGpuViews->GetCPUDescriptorHandleForHeapStart();
            h.ptr += static_cast<SIZE_T>(mRound * kDescriptors + index) * mViewSize;
            return h;
        }
        D3D12_GPU_DESCRIPTOR_HANDLE gpuView(std::uint32_t index) const noexcept
        {
            D3D12_GPU_DESCRIPTOR_HANDLE h = mGpuViews->GetGPUDescriptorHandleForHeapStart();
            h.ptr += static_cast<UINT64>(mRound * kDescriptors + index) * mViewSize;
            return h;
        }

        // How a surface is emptied decides the state it has to be in.
        static D3D12_RESOURCE_STATES stateToEmpty(const D3D12_RESOURCE_DESC& desc) noexcept
        {
            if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D) return D3D12_RESOURCE_STATE_COMMON; // not at all
            if (desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL) return D3D12_RESOURCE_STATE_DEPTH_WRITE;
            if (desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) return D3D12_RESOURCE_STATE_RENDER_TARGET;
            if ((desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) && desc.MipLevels == 1u) return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            return D3D12_RESOURCE_STATE_COMMON;
        }

        // A surface that is about to be filled needs no emptying, unless the graphics card has to be told what it is.
        static bool needsEmptying(const D3D12_RESOURCE_DESC& desc, bool filled) noexcept
        {
            return stateToEmpty(desc) != D3D12_RESOURCE_STATE_COMMON &&
                (!filled || (desc.Flags & (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) != 0);
        }

        void empty(const Touch& touch, const D3D12_RESOURCE_DESC& desc, std::uint32_t& view) noexcept
        {
            constexpr float kNothing[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            if (desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)
            {
                D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
                dsv.Format = touch.hasClear ? touch.clear.Format : desc.Format == DXGI_FORMAT_R32_TYPELESS ? DXGI_FORMAT_D32_FLOAT : desc.Format;
                dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
                const auto handle = mDsv->GetCPUDescriptorHandleForHeapStart();
                mDevice->CreateDepthStencilView(touch.after, &dsv, handle);
                mList->ClearDepthStencilView(handle, D3D12_CLEAR_FLAG_DEPTH, touch.hasClear ? touch.clear.DepthStencil.Depth : 0.0f, 0u, 0u, nullptr);
            }
            else if (desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)
            {
                const auto handle = mRtv->GetCPUDescriptorHandleForHeapStart();
                mDevice->CreateRenderTargetView(touch.after, nullptr, handle);
                mList->ClearRenderTargetView(handle, touch.hasClear ? touch.clear.Color : kNothing, 0u, nullptr);
            }
            else if (stateToEmpty(desc) == D3D12_RESOURCE_STATE_UNORDERED_ACCESS && view < kDescriptors)
            {
                D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
                uav.Format = desc.Format;
                uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                const auto cpu = mCpuView->GetCPUDescriptorHandleForHeapStart();
                mDevice->CreateUnorderedAccessView(touch.after, nullptr, &uav, cpu);
                mDevice->CreateUnorderedAccessView(touch.after, nullptr, &uav, cpuView(view));
                constexpr UINT kZero[4] = {0u, 0u, 0u, 0u};
                if (wholeNumbers(desc.Format)) mList->ClearUnorderedAccessViewUint(gpuView(view), cpu, touch.after, kZero, 0u, nullptr);
                else mList->ClearUnorderedAccessViewFloat(gpuView(view), cpu, touch.after, kNothing, 0u, nullptr);
                ++view;
            }
        }

        // One group of new surfaces: they take over their memory, are emptied and end in the state they were made in.
        void takeOver(const std::vector<std::uint32_t>& which, bool carried, std::uint32_t& view)
        {
            const auto wanted = [&](std::uint32_t i) {
                const auto* after = mTouches[i].after;
                return needsEmptying(mTouches[i].after->GetDesc(), carried && std::any_of(
                    mCarries.begin(), mCarries.end(), [&](const CarryJob& job) { return job.to == after; }));
            };
            for (const std::uint32_t i : which)
            {
                D3D12_RESOURCE_BARRIER b{};
                b.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
                b.Aliasing.pResourceBefore = mTouches[i].before;
                b.Aliasing.pResourceAfter = mTouches[i].after;
                mBarriers.push_back(b);
            }
            flushBarriers();
            for (const std::uint32_t i : which)
            {
                if (wanted(i)) transition(mTouches[i].after, mTouches[i].state, stateToEmpty(mTouches[i].after->GetDesc()));
            }
            flushBarriers();
            for (const std::uint32_t i : which)
            {
                if (!wanted(i)) continue;
                const D3D12_RESOURCE_DESC desc = mTouches[i].after->GetDesc();
                empty(mTouches[i], desc, view);
                transition(mTouches[i].after, stateToEmpty(desc), mTouches[i].state);
            }
            flushBarriers();
        }

        void carryAll(const Programs& programs, std::uint32_t& view)
        {
            constexpr D3D12_RESOURCE_STATES kRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            for (const auto& job : mCarries)
            {
                if ((job.state & kRead) == 0) transition(job.from, job.state, kRead); // it is not used again
                transition(job.to, job.state, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            }
            flushBarriers();
            mList->SetComputeRootSignature(programs.rootSignature);
            for (const auto& job : mCarries)
            {
                const D3D12_RESOURCE_DESC from = job.from->GetDesc(), to = job.to->GetDesc();
                D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srv.Texture2D.MipLevels = 1u;
                srv.Format = from.Format;
                mDevice->CreateShaderResourceView(job.from, &srv, cpuView(view));
                srv.Format = job.guide ? job.guide->GetDesc().Format : DXGI_FORMAT_R32_FLOAT;
                mDevice->CreateShaderResourceView(job.guide, &srv, cpuView(view + 1u));
                D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
                uav.Format = to.Format;
                uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                mDevice->CreateUnorderedAccessView(job.to, nullptr, &uav, cpuView(view + 2u));
                const Carry how = job.how == Carry::Guided && !job.guide ? Carry::Smooth : job.how;
                const std::uint32_t sizes[8] = {
                    static_cast<std::uint32_t>(to.Width), to.Height, static_cast<std::uint32_t>(from.Width), from.Height,
                    static_cast<std::uint32_t>(how), 0u, 0u, 0u};
                mList->SetPipelineState(how == Carry::Bits ? programs.carryBits : programs.carry);
                mList->SetComputeRoot32BitConstants(0u, 8u, sizes, 0u);
                mList->SetComputeRootDescriptorTable(1u, gpuView(view));
                mList->Dispatch((static_cast<UINT>(to.Width) + 7u) / 8u, (to.Height + 7u) / 8u, 1u);
                view += 3u;
                ++mLatestCarried;
            }
            for (const auto& job : mCarries) transition(job.to, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, job.state);
            flushBarriers();
        }

        bool handIn(const Programs* programs) noexcept
        {
            mLatestTouched = static_cast<std::uint32_t>(mTouches.size());
            mLatestCarried = 0u;
            if (mTouches.empty() && mCarries.empty()) return true;
            bool ok = false;
            try
            {
                retireOld();
                mRound = (mRound + 1u) % kRounds;
                waitFor(mRoundFence[mRound]);
                if (SUCCEEDED(mAllocators[mRound]->Reset()) && SUCCEEDED(mList->Reset(mAllocators[mRound], nullptr)))
                {
                    ID3D12DescriptorHeap* heaps[1] = {mGpuViews};
                    mList->SetDescriptorHeaps(1u, heaps);
                    mBarriers.clear();
                    std::uint32_t view = 0u;
                    // A new surface in memory that is still to be read has to wait until that is done.
                    std::vector<const ID3D12Heap*> read;
                    for (const auto& job : mCarries)
                    {
                        read.push_back(keptMemoryOf(job.from));
                        read.push_back(keptMemoryOf(job.guide));
                    }
                    const auto stillRead = [&](const ID3D12Heap* memory) {
                        return memory && std::find(read.begin(), read.end(), memory) != read.end();
                    };
                    std::vector<std::uint32_t> first, afterwards;
                    for (std::uint32_t i = 0u; i < mTouches.size(); ++i) (stillRead(mTouches[i].memory) ? afterwards : first).push_back(i);
                    // It can only be filled before that, so one that has to wait cannot take anything over.
                    const bool carried = !mCarries.empty() && programs && programs->ready() &&
                        mTouches.size() + 3u * mCarries.size() <= kDescriptors &&
                        std::none_of(mCarries.begin(), mCarries.end(), [&](const CarryJob& job) { return stillRead(keptMemoryOf(job.to)); });
                    if (!mCarries.empty() && !carried) mLost = true;
                    takeOver(first, carried, view);
                    if (carried) carryAll(*programs, view);
                    takeOver(afterwards, carried, view);
                    if (SUCCEEDED(mList->Close()))
                    {
                        ID3D12CommandList* lists[1] = {mList};
                        mQueue->ExecuteCommandLists(1u, lists);
                        ok = SUCCEEDED(mQueue->Signal(mFence, mFenceValue + 1u));
                        ++mFenceValue;
                        if (mOtherQueue) ok = SUCCEEDED(mOtherQueue->Wait(mFence, mFenceValue)) && ok;
                        mRoundFence[mRound] = mFenceValue;
                    }
                }
            }
            catch (...) { ok = false; }
            if (!ok) mLost = true;
            for (const auto& touch : mTouches)
            {
                if (touch.before) mOld.push_back({touch.before, mFenceValue});
                mOld.push_back({touch.after, mFenceValue});
            }
            for (const auto& job : mCarries)
            {
                mOld.push_back({job.from, mFenceValue});
                if (job.guide) mOld.push_back({job.guide, mFenceValue});
            }
            mTouches.clear();
            mCarries.clear();
            return ok;
        }

        ID3D12Device* mDevice = nullptr;
        ID3D12CommandQueue *mQueue = nullptr, *mOtherQueue = nullptr;
        std::uint32_t mTopW = 0u, mTopH = 0u, mNowW = 0u, mNowH = 0u;
        bool mOn = false;
        bool mTogether = false;
        bool mLost = false;
        std::vector<Piece> mPieces;
        std::vector<Touch> mTouches;
        std::vector<CarryJob> mCarries;
        std::vector<Old> mOld;
        std::vector<D3D12_RESOURCE_BARRIER> mBarriers;
        std::array<ID3D12CommandAllocator*, kRounds> mAllocators{};
        std::array<std::uint64_t, kRounds> mRoundFence{};
        ID3D12GraphicsCommandList* mList = nullptr;
        ID3D12Fence* mFence = nullptr;
        ID3D12DescriptorHeap *mGpuViews = nullptr, *mCpuView = nullptr, *mRtv = nullptr, *mDsv = nullptr;
        std::uint32_t mViewSize = 0u, mRound = 0u, mLatestTouched = 0u, mLatestCarried = 0u;
        std::uint64_t mFenceValue = 0u, mMemoryAsked = 0u;
    };

    inline Store& store() noexcept
    {
        static Store sStore;
        return sStore;
    }

    // Used in place of ID3D12Device::CreateCommittedResource for everything that follows the size of the world. owner is
    // the pointer that will hold the surface for good, when that is not out itself.
    inline HRESULT createWorldSurface(
        ID3D12Device* dev, const D3D12_HEAP_PROPERTIES* properties, D3D12_HEAP_FLAGS flags,
        const D3D12_RESOURCE_DESC* desc, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear,
        ID3D12Resource** out, const void* owner = nullptr, bool twoPieces = false) noexcept
    {
        if (!store().on(dev)) return createOwnMemorySurface(dev, properties, flags, desc, state, clear, out);
        return store().create(dev, properties, flags, desc, state, clear, out, owner ? owner : out, twoPieces);
    }
}
