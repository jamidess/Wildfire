// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_d3d12_debug_text_samples.h"
#include "firedodo_d3d12_debug_text_upload.h"
#include "firedodo_native_cloud_readback.h"
#include <d3dcompiler.h>

namespace firedodo_d3d12_debug_text
{
    struct AtlasSamplePipeline
    {
        Microsoft::WRL::ComPtr<ID3D12RootSignature> root;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> state;

        HRESULT ensure(ID3D12Device* device)
        {
            if (state) return S_OK;
            if (!device) return E_INVALIDARG;

            static constexpr char shader[] = R"(
Texture2D atlas : register(t0);
SamplerState atlasSampler : register(s0);
cbuffer AtlasUv : register(b0) { float2 uv; };
float4 vs(uint id : SV_VertexID) : SV_Position
{
    float2 corner = float2((id << 1) & 2, id & 2);
    return float4(corner * float2(2, -2) + float2(-1, 1), 0, 1);
}
float4 ps() : SV_Target { return atlas.SampleLevel(atlasSampler, uv, 0); }
)";
            Microsoft::WRL::ComPtr<ID3DBlob> vs, ps, signature;
            HRESULT hr = D3DCompile(shader, sizeof(shader) - 1u, "debug-text-atlas", nullptr, nullptr,
                "vs", "vs_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0u, &vs, nullptr);
            if (FAILED(hr)) return hr;
            hr = D3DCompile(shader, sizeof(shader) - 1u, "debug-text-atlas", nullptr, nullptr,
                "ps", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0u, &ps, nullptr);
            if (FAILED(hr)) return hr;

            D3D12_DESCRIPTOR_RANGE range = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1u, 0u, 0u, 0u};
            D3D12_ROOT_PARAMETER parameters[2]{};
            parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            parameters[0].DescriptorTable = {1u, &range};
            parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
            parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            parameters[1].Constants = {0u, 0u, 2u};
            parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_STATIC_SAMPLER_DESC sampler{};
            sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
            sampler.AddressU = sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            sampler.MaxAnisotropy = 1u;
            sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
            sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
            const D3D12_ROOT_SIGNATURE_DESC rootDesc = {2u, parameters, 1u, &sampler,
                D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
            hr = D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signature, nullptr);
            if (FAILED(hr)) return hr;

            AtlasSamplePipeline candidate;
            hr = device->CreateRootSignature(0u, signature->GetBufferPointer(), signature->GetBufferSize(),
                IID_PPV_ARGS(&candidate.root));
            if (FAILED(hr)) return hr;

            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
            desc.pRootSignature = candidate.root.Get();
            desc.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
            desc.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
            desc.SampleMask = UINT_MAX;
            desc.SampleDesc.Count = 1u;
            desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            desc.RasterizerState.DepthClipEnable = TRUE;
            auto& blend = desc.BlendState.RenderTarget[0];
            blend.SrcBlend = blend.SrcBlendAlpha = D3D12_BLEND_ONE;
            blend.DestBlend = blend.DestBlendAlpha = D3D12_BLEND_ZERO;
            blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            blend.LogicOp = D3D12_LOGIC_OP_NOOP;
            blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            desc.NumRenderTargets = 1u;
            desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
            hr = device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&candidate.state));
            if (FAILED(hr)) return hr;
            *this = std::move(candidate);
            return S_OK;
        }
    };

    struct AtlasSampleFrame
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> target;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> srvHeap, rtvHeap;
        firedodo_native::CloudReadback readback;
        AtlasSamplePlan plan;
        bool submitted = false;

        HRESULT record(ID3D12Device* device, ID3D12GraphicsCommandList* list,
                       const AtlasSamplePipeline& pipeline, const AtlasUploads& uploads,
                       const AtlasSamplePlan& sourcePlan)
        {
            if (target || !device || !list || !pipeline.root || !pipeline.state ||
                sourcePlan.count == 0u || sourcePlan.count > sourcePlan.samples.size() ||
                uploads.pageCount == 0u || uploads.pageCount > uploads.pages.size())
            {
                return E_INVALIDARG;
            }
            for (std::size_t index = 0u; index < sourcePlan.count; ++index)
            {
                const auto page = sourcePlan.samples[index].pageIndex;
                if (page >= uploads.pageCount || !uploads.pages[page].texture) return E_INVALIDARG;
            }

            AtlasSampleFrame candidate;
            const auto width = static_cast<UINT>(sourcePlan.count);
            D3D12_RESOURCE_DESC texture{};
            texture.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texture.Width = width;
            texture.Height = texture.DepthOrArraySize = texture.MipLevels = 1u;
            texture.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            texture.SampleDesc.Count = 1u;
            texture.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            HRESULT hr = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &texture,
                D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, IID_PPV_ARGS(&candidate.target));
            if (FAILED(hr)) return hr;
            hr = candidate.readback.create(device, candidate.target.Get(), width, 1u);
            if (FAILED(hr)) return hr;

            // The last draw in the list uses private heaps and leaves the world descriptors untouched.
            D3D12_DESCRIPTOR_HEAP_DESC descriptors{};
            descriptors.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            descriptors.NumDescriptors = static_cast<UINT>(uploads.pageCount);
            descriptors.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            hr = device->CreateDescriptorHeap(&descriptors, IID_PPV_ARGS(&candidate.srvHeap));
            if (FAILED(hr)) return hr;
            descriptors.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            descriptors.NumDescriptors = 1u;
            descriptors.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            hr = device->CreateDescriptorHeap(&descriptors, IID_PPV_ARGS(&candidate.rtvHeap));
            if (FAILED(hr)) return hr;

            const auto srvSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            auto cpuSrv = candidate.srvHeap->GetCPUDescriptorHandleForHeapStart();
            for (std::size_t page = 0u; page < uploads.pageCount; ++page)
            {
                const auto& upload = uploads.pages[page];
                if (!upload.texture) return E_INVALIDARG;
                device->CreateShaderResourceView(upload.texture.Get(), &upload.srv, cpuSrv);
                cpuSrv.ptr += srvSize;
            }
            const auto rtv = candidate.rtvHeap->GetCPUDescriptorHandleForHeapStart();
            device->CreateRenderTargetView(candidate.target.Get(), nullptr, rtv);
            candidate.plan = sourcePlan;
            *this = std::move(candidate);

            ID3D12DescriptorHeap* heaps[] = {srvHeap.Get()};
            list->SetDescriptorHeaps(1u, heaps);
            list->SetGraphicsRootSignature(pipeline.root.Get());
            list->SetPipelineState(pipeline.state.Get());
            list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            list->OMSetRenderTargets(1u, &rtv, FALSE, nullptr);
            const D3D12_VIEWPORT viewport = {0.f, 0.f, static_cast<float>(width), 1.f, 0.f, 1.f};
            list->RSSetViewports(1u, &viewport);
            const auto firstSrv = srvHeap->GetGPUDescriptorHandleForHeapStart();
            for (UINT index = 0u; index < width; ++index)
            {
                const auto& sample = plan.samples[index];
                const auto x = static_cast<LONG>(index);
                const D3D12_RECT scissor = {x, 0, x + 1, 1};
                const D3D12_GPU_DESCRIPTOR_HANDLE srv = {firstSrv.ptr + sample.pageIndex * srvSize};
                list->RSSetScissorRects(1u, &scissor);
                list->SetGraphicsRootDescriptorTable(0u, srv);
                list->SetGraphicsRoot32BitConstants(1u, 2u, sample.uv.data(), 0u);
                list->DrawInstanced(3u, 1u, 0u, 0u);
            }

            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition = {target.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE};
            list->ResourceBarrier(1u, &barrier);
            return readback.record(list, target.Get());
        }

        // The caller must first prove that the slot's submitted work has retired.
        HRESULT inspect(std::size_t& mismatches) const
        {
            mismatches = 0u;
            if (!submitted || plan.count == 0u) return E_UNEXPECTED;
            for (std::size_t index = 0u; index < plan.count; ++index)
            {
                std::array<float, 4> pixel{};
                const HRESULT hr = readback.copyRgbaPixel(static_cast<unsigned>(index), 0u, pixel);
                if (FAILED(hr)) return hr;
                for (std::size_t channel = 0u; channel < pixel.size(); ++channel)
                {
                    if (std::lround(pixel[channel] * 255.f) != plan.samples[index].rgba[channel])
                    {
                        ++mismatches;
                        break;
                    }
                }
            }
            return S_OK;
        }
    };
}
