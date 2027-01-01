// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_probe_fade_internal.h
 * @brief Goes softly from one picture of the reflection probe to the next.
 *
 * The probe that follows the camera takes a new picture of its surroundings when the camera has come to rest some
 * metres further on, and when the light outdoors has changed. Put in use at once, the new picture changes the light
 * of a whole room in a single frame. So for a short while the frames show a mix instead: each one starts from what
 * the frame before it showed and goes a part of the way to the new picture. That is why yet another picture on the
 * way does no harm. When the mix has arrived, the new picture itself is shown and nothing here runs.
 *
 * test_wildfire_probe_fade.py plays this class on a graphics card.
 */

#pragma once

#include <d3d12.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <utility>

namespace firedodo_d3d12_cutover
{
    inline const char* probeFadeHlsl() noexcept
    {
        return R"HLSL(
cbuffer ProbeFade : register(b0)
{
    uint uMip;
    uint uSize;
    float uShare;
};
Texture2DArray<float4> gShown : register(t0);
Texture2DArray<float4> gNext : register(t1);
RWTexture2DArray<float4> gMix : register(u0);

[numthreads(8, 8, 1)]
void CSProbeFadeMain(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= uSize))
    {
        return;
    }
    gMix[id] = lerp(gShown.Load(int4(id, uMip)), gNext.Load(int4(id, uMip)), uShare);
}
)HLSL";
    }

    class ProbeFade
    {
    public:
        static constexpr double kLastsSeconds = 1.0;
        static constexpr double kLongestStep = 0.1;  // also after a frame that took longer
        static constexpr std::uint32_t kFrames = 3u; // no more frames than this are under way at a time

        struct Cube
        {
            ID3D12Resource* resource = nullptr;
            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            std::uint64_t generation = 0u;
        };

        struct Picture
        {
            Cube radiance;
            Cube irradiance;
            std::array<float, 3> origin{};
            float radius = 0.0f;
            std::uint64_t key = 0u;
            std::uint64_t region = 0u;
            std::shared_ptr<const void> owner; // keeps the cubes alive
        };

        // createRoot(desc, root) and createProgram(root, hlsl, entry, program) tell whether they worked. Without the
        // program each new picture is shown at once.
        template <typename CreateRoot, typename CreateProgram>
        void prepare(CreateRoot&& createRoot, CreateProgram&& createProgram)
        {
            if (mProgram || mFailed) return;
            D3D12_DESCRIPTOR_RANGE ranges[2] = {};
            ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            ranges[0].NumDescriptors = 2u;
            ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            ranges[1].NumDescriptors = 1u;
            D3D12_ROOT_PARAMETER params[3] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[0].Constants.Num32BitValues = 3u;
            for (std::uint32_t i = 0u; i < 2u; ++i)
            {
                params[i + 1u].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[i + 1u].DescriptorTable.NumDescriptorRanges = 1u;
                params[i + 1u].DescriptorTable.pDescriptorRanges = &ranges[i];
            }
            D3D12_ROOT_SIGNATURE_DESC desc = {};
            desc.NumParameters = 3u;
            desc.pParameters = params;
            mFailed = !createRoot(desc, *mRoot.ReleaseAndGetAddressOf()) ||
                !createProgram(mRoot.Get(), probeFadeHlsl(), "CSProbeFadeMain", *mProgram.ReleaseAndGetAddressOf());
            if (mFailed) mProgram.Reset();
        }

        // The picture that this frame shows. The card is done with the last frame of the same slot. When a mix was
        // recorded, `heapReplaced` tells that the list now has the descriptor heap of this class.
        Picture show(ID3D12Device* device, ID3D12GraphicsCommandList* list, std::uint32_t frameSlot,
            const Picture& next, double now, bool& heapReplaced)
        {
            heapReplaced = false;
            const double step = std::clamp(now - mNow, 0.0, kLongestStep);
            mNow = now;
            auto& lease = mLeases[frameSlot % kFrames];
            lease = {};
            if (!same(next.radiance, mNext.radiance) || !same(next.irradiance, mNext.irradiance))
            {
                mLeft = belongTogether(mShown, next) ? kLastsSeconds : 0.0;
                mNext = next;
            }
            if (mLeft <= step || !mProgram || !list || !ensureTargets(device, next))
            {
                mLeft = 0.0;
                mShown = next;
                return mShown;
            }
            // The same distance in every frame, measured from where the last frame got to.
            const float share = static_cast<float>(step / mLeft);
            mLeft -= step;
            lease = {mShown.owner, next.owner};
            mShown = mix(device, list, next, share);
            heapReplaced = true;
            return mShown;
        }

        void release() noexcept { *this = ProbeFade(); }

    private:
        static constexpr UINT kMaxMips = 10u;
        static constexpr UINT kDescriptors = 4u + 2u * kMaxMips; // of one mix: two times two to read, then one per mip to write
        static constexpr D3D12_RESOURCE_STATES kReadable =
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

        static bool same(const Cube& a, const Cube& b) noexcept
        {
            return a.resource == b.resource && a.generation == b.generation;
        }

        static bool sameSize(const Cube& a, const Cube& b) noexcept
        {
            return a.resource && b.resource && a.srv.TextureCube.MipLevels == b.srv.TextureCube.MipLevels &&
                a.resource->GetDesc().Width == b.resource->GetDesc().Width;
        }

        // A mix of two places only makes sense where both can be seen. A probe that a creator has placed is looked up
        // in another way, so it goes softly only to a new picture of its own.
        static bool belongTogether(const Picture& a, const Picture& b) noexcept
        {
            if (a.region != b.region || !sameSize(a.radiance, b.radiance) || !sameSize(a.irradiance, b.irradiance))
                return false;
            const bool followTheCamera = ((a.key & b.key) >> 63u) != 0u;
            if (a.key != b.key && !followTheCamera) return false;
            float distanceSq = 0.0f;
            for (std::size_t i = 0u; i < 3u; ++i) distanceSq += (a.origin[i] - b.origin[i]) * (a.origin[i] - b.origin[i]);
            const float reach = std::min(a.radius, b.radius);
            return distanceSq < reach * reach;
        }

        bool isMix(const ID3D12Resource* resource) const noexcept
        {
            for (const auto& target : mTargets)
                if (resource == target.radiance.Get() || resource == target.irradiance.Get()) return true;
            return false;
        }

        bool ensureTargets(ID3D12Device* device, const Picture& next)
        {
            const UINT sizes[2] = {
                static_cast<UINT>(next.radiance.resource->GetDesc().Width),
                static_cast<UINT>(next.irradiance.resource->GetDesc().Width)};
            const UINT mips[2] = {next.radiance.srv.TextureCube.MipLevels, next.irradiance.srv.TextureCube.MipLevels};
            if (mHeap) return sizes[0] == mSizes[0] && sizes[1] == mSizes[1] && mips[0] == mMips[0] && mips[1] == mMips[1];
            if (!device || std::max(mips[0], mips[1]) > kMaxMips || std::min(mips[0], mips[1]) == 0u) return false;
            D3D12_HEAP_PROPERTIES memory = {};
            memory.Type = D3D12_HEAP_TYPE_DEFAULT;
            for (auto& target : mTargets)
            {
                for (std::uint32_t i = 0u; i < 2u; ++i)
                {
                    // Finer steps than the pictures have: a small part of the way must not get lost in rounding.
                    D3D12_RESOURCE_DESC desc = {};
                    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                    desc.Width = desc.Height = sizes[i];
                    desc.DepthOrArraySize = 6u;
                    desc.MipLevels = static_cast<UINT16>(mips[i]);
                    desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    desc.SampleDesc.Count = 1u;
                    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                    auto& cube = (i == 0u) ? target.radiance : target.irradiance;
                    if (FAILED(device->CreateCommittedResource(&memory, D3D12_HEAP_FLAG_NONE, &desc, kReadable, nullptr,
                            IID_PPV_ARGS(&cube))))
                    {
                        mFailed = true;
                        mProgram.Reset();
                        return false;
                    }
                    (void)cube->SetName(i == 0u ? L"Firedodo_ProbeFadeRadiance" : L"Firedodo_ProbeFadeIrradiance");
                }
            }
            D3D12_DESCRIPTOR_HEAP_DESC views = {};
            views.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            views.NumDescriptors = kFrames * kDescriptors;
            views.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            if (FAILED(device->CreateDescriptorHeap(&views, IID_PPV_ARGS(&mHeap))))
            {
                mFailed = true;
                mProgram.Reset();
                return false;
            }
            (void)mHeap->SetName(L"Firedodo_ProbeFadeViews");
            for (std::uint32_t i = 0u; i < 2u; ++i)
            {
                mSizes[i] = sizes[i];
                mMips[i] = mips[i];
            }
            return true;
        }

        Picture mix(ID3D12Device* device, ID3D12GraphicsCommandList* list, const Picture& next, float share)
        {
            mTarget = (mTarget + 1u) % kFrames;
            auto& target = mTargets[mTarget];
            const UINT stride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            const auto cpuAt = [&](UINT index) {
                auto handle = mHeap->GetCPUDescriptorHandleForHeapStart();
                handle.ptr += static_cast<SIZE_T>(mTarget * kDescriptors + index) * stride;
                return handle; };
            const auto gpuAt = [&](UINT index) {
                auto handle = mHeap->GetGPUDescriptorHandleForHeapStart();
                handle.ptr += static_cast<UINT64>(mTarget * kDescriptors + index) * stride;
                return handle; };

            std::array<D3D12_RESOURCE_BARRIER, 6> barriers{};
            UINT barrierCount = 0u;
            const auto change = [&](ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
                auto& barrier = barriers[barrierCount++];
                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after}; };

            const Cube* shown[2] = {&mShown.radiance, &mShown.irradiance};
            const Cube* goal[2] = {&next.radiance, &next.irradiance};
            ID3D12Resource* out[2] = {target.radiance.Get(), target.irradiance.Get()};
            for (std::uint32_t i = 0u; i < 2u; ++i)
            {
                const Cube* sources[2] = {shown[i], goal[i]};
                for (std::uint32_t k = 0u; k < 2u; ++k)
                {
                    D3D12_SHADER_RESOURCE_VIEW_DESC view = {};
                    view.Format = sources[k]->srv.Format;
                    view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                    view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    view.Texture2DArray.MipLevels = mMips[i];
                    view.Texture2DArray.ArraySize = 6u;
                    device->CreateShaderResourceView(sources[k]->resource, &view, cpuAt(i * 2u + k));
                    // The pictures of the probe rest in a state that only pixel shaders may read.
                    if (!isMix(sources[k]->resource))
                        change(sources[k]->resource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, kReadable);
                }
                for (UINT mip = 0u; mip < mMips[i]; ++mip)
                {
                    D3D12_UNORDERED_ACCESS_VIEW_DESC view = {};
                    view.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    view.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
                    view.Texture2DArray.MipSlice = mip;
                    view.Texture2DArray.ArraySize = 6u;
                    device->CreateUnorderedAccessView(out[i], nullptr, &view, cpuAt(4u + i * kMaxMips + mip));
                }
                change(out[i], kReadable, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            }
            list->ResourceBarrier(barrierCount, barriers.data());

            ID3D12DescriptorHeap* heaps[] = {mHeap.Get()};
            list->SetDescriptorHeaps(1u, heaps);
            list->SetComputeRootSignature(mRoot.Get());
            list->SetPipelineState(mProgram.Get());
            for (std::uint32_t i = 0u; i < 2u; ++i)
            {
                list->SetComputeRootDescriptorTable(1u, gpuAt(i * 2u));
                for (UINT mip = 0u; mip < mMips[i]; ++mip)
                {
                    const UINT size = std::max(1u, mSizes[i] >> mip);
                    list->SetComputeRoot32BitConstant(0u, mip, 0u);
                    list->SetComputeRoot32BitConstant(0u, size, 1u);
                    list->SetComputeRoot32BitConstants(0u, 1u, &share, 2u);
                    list->SetComputeRootDescriptorTable(2u, gpuAt(4u + i * kMaxMips + mip));
                    list->Dispatch((size + 7u) / 8u, (size + 7u) / 8u, 6u);
                }
            }
            for (UINT i = 0u; i < barrierCount; ++i)
                std::swap(barriers[i].Transition.StateBefore, barriers[i].Transition.StateAfter);
            list->ResourceBarrier(barrierCount, barriers.data());

            Picture result;
            for (std::uint32_t i = 0u; i < 2u; ++i)
            {
                Cube& cube = i == 0u ? result.radiance : result.irradiance;
                cube = *goal[i];
                cube.resource = out[i];
                cube.srv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            }
            for (std::size_t i = 0u; i < 3u; ++i)
                result.origin[i] = mShown.origin[i] + (next.origin[i] - mShown.origin[i]) * share;
            result.radius = mShown.radius + (next.radius - mShown.radius) * share;
            result.key = next.key;
            result.region = next.region;
            return result;
        }

        struct Target
        {
            Microsoft::WRL::ComPtr<ID3D12Resource> radiance;
            Microsoft::WRL::ComPtr<ID3D12Resource> irradiance;
        };

        Microsoft::WRL::ComPtr<ID3D12RootSignature> mRoot;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> mProgram;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> mHeap;
        std::array<Target, kFrames> mTargets;
        std::array<UINT, 2> mSizes{};
        std::array<UINT, 2> mMips{};
        std::uint32_t mTarget = 0u;
        bool mFailed = false;
        Picture mShown; // what the last frame showed
        Picture mNext;  // where it goes
        double mNow = 0.0;
        double mLeft = 0.0;
        std::array<std::array<std::shared_ptr<const void>, 2>, kFrames> mLeases;
    };

    inline ProbeFade& probeFade() noexcept
    {
        static ProbeFade fade;
        return fade;
    }
} // namespace firedodo_d3d12_cutover
