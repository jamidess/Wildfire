// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_root_sig_helper_internal.h
 * @brief Paket E (ARCH C11): Root Signature 1.1 serialization helper with conservative
 *        GPU-Based-Validation-safe descriptor/data volatility flags and transparent 1.0 fallback.
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#include <d3d12.h>
#endif

namespace firedodo_d3d12_root_sig
{
    struct RootSigTelemetry
    {
        std::atomic<std::uint64_t> serializedV11Count{0u};
        std::atomic<std::uint64_t> serializedV10FallbackCount{0u};
        std::atomic<std::uint64_t> serializedFailureCount{0u};
    };

    inline RootSigTelemetry sRootSigTelemetry{};

    // Default ON unless FIREDODO_D3D12_ROOT_SIG_1_1=0.
    [[nodiscard]] inline bool isRootSig11EnvEnabled() noexcept
    {
        static std::atomic<int> sCached{-1};
        int v = sCached.load(std::memory_order_relaxed);
        if (v < 0)
        {
            v = 1;
#if defined(_WIN32)
            char buf[16] = {};
            const DWORD len = GetEnvironmentVariableA("FIREDODO_D3D12_ROOT_SIG_1_1", buf, static_cast<DWORD>(sizeof(buf)));
            if (len > 0u && buf[0] != '\0')
            {
                v = (buf[0] == '0' || buf[0] == 'f' || buf[0] == 'F' || buf[0] == 'n' || buf[0] == 'N') ? 0 : 1;
            }
#endif
            sCached.store(v, std::memory_order_relaxed);
        }
        return v != 0;
    }

#if defined(_WIN32)
    [[nodiscard]] inline D3D12_DESCRIPTOR_RANGE_FLAGS chooseRange11Flags(
        D3D12_DESCRIPTOR_RANGE_TYPE rangeType,
        UINT numDescriptors) noexcept
    {
        const bool unbounded = (numDescriptors == UINT_MAX);
        if (rangeType == D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER)
        {
            return unbounded
                ? D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE
                : D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
        }
        // Conservative, GBV-clean RS 1.1 flags:
        // - Unbounded bindless tables mark DESCRIPTORS_VOLATILE | DATA_VOLATILE so sparse/streaming slots stay valid.
        // - Bounded SRV/CBV/UAV tables keep descriptors static once set while allowing DATA_VOLATILE across barriers.
        return unbounded
            ? (D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE | D3D12_DESCRIPTOR_RANGE_FLAG_DATA_VOLATILE)
            : D3D12_DESCRIPTOR_RANGE_FLAG_DATA_VOLATILE;
    }

    [[nodiscard]] inline D3D12_ROOT_DESCRIPTOR_FLAGS chooseRootDescriptor11Flags(
        D3D12_ROOT_PARAMETER_TYPE paramType) noexcept
    {
        if (paramType == D3D12_ROOT_PARAMETER_TYPE_UAV)
        {
            return D3D12_ROOT_DESCRIPTOR_FLAG_DATA_VOLATILE;
        }
        // Root CBV / Root SRV buffers are not GPU-mutated while bound in a draw/dispatch,
        // allowing drivers to promote root descriptor loads into constant/scalar caches.
        return D3D12_ROOT_DESCRIPTOR_FLAG_DATA_STATIC_WHILE_SET_AT_EXECUTE;
    }

    inline HRESULT serializeRootSignature1_1OrFallback(
        ID3D12Device* dev,
        const D3D12_ROOT_SIGNATURE_DESC& desc10,
        ID3DBlob** outBlob,
        ID3DBlob** outErrBlob,
        bool* outUsedVersion11 = nullptr) noexcept
    {
        if (outUsedVersion11) *outUsedVersion11 = false;
        if (!outBlob) return E_INVALIDARG;
        *outBlob = nullptr;
        if (outErrBlob) *outErrBlob = nullptr;

        using PfnSerialize10 = HRESULT(WINAPI*)(
            const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob**, ID3DBlob**);
        using PfnSerializeVersioned = HRESULT(WINAPI*)(
            const D3D12_VERSIONED_ROOT_SIGNATURE_DESC*, ID3DBlob**, ID3DBlob**);

        static HMODULE sD3D12Mod = []() noexcept -> HMODULE {
            HMODULE m = GetModuleHandleW(L"d3d12.dll");
            if (!m) m = LoadLibraryW(L"d3d12.dll");
            return m;
        }();
        static PfnSerializeVersioned sPfnSerVer = sD3D12Mod
            ? reinterpret_cast<PfnSerializeVersioned>(GetProcAddress(sD3D12Mod, "D3D12SerializeVersionedRootSignature"))
            : nullptr;
        static PfnSerialize10 sPfnSer10 = sD3D12Mod
            ? reinterpret_cast<PfnSerialize10>(GetProcAddress(sD3D12Mod, "D3D12SerializeRootSignature"))
            : nullptr;

        bool allow11 = isRootSig11EnvEnabled() && (sPfnSerVer != nullptr);
        if (allow11 && dev != nullptr)
        {
            D3D12_FEATURE_DATA_ROOT_SIGNATURE feat{};
            feat.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_1;
            if (FAILED(dev->CheckFeatureSupport(D3D12_FEATURE_ROOT_SIGNATURE, &feat, sizeof(feat))) ||
                feat.HighestVersion < D3D_ROOT_SIGNATURE_VERSION_1_1)
            {
                allow11 = false;
            }
        }

        if (allow11)
        {
            try
            {
                std::vector<D3D12_ROOT_PARAMETER1> params1(desc10.NumParameters);
                std::vector<std::vector<D3D12_DESCRIPTOR_RANGE1>> tableRanges1;
                tableRanges1.reserve(desc10.NumParameters);

                for (UINT pi = 0u; pi < desc10.NumParameters; ++pi)
                {
                    const D3D12_ROOT_PARAMETER& p0 = desc10.pParameters[pi];
                    D3D12_ROOT_PARAMETER1& p1 = params1[pi];
                    p1.ParameterType = p0.ParameterType;
                    p1.ShaderVisibility = p0.ShaderVisibility;
                    if (p0.ParameterType == D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE)
                    {
                        std::vector<D3D12_DESCRIPTOR_RANGE1> ranges(p0.DescriptorTable.NumDescriptorRanges);
                        for (UINT ri = 0u; ri < p0.DescriptorTable.NumDescriptorRanges; ++ri)
                        {
                            const D3D12_DESCRIPTOR_RANGE& r0 = p0.DescriptorTable.pDescriptorRanges[ri];
                            D3D12_DESCRIPTOR_RANGE1& r1 = ranges[ri];
                            r1.RangeType = r0.RangeType;
                            r1.NumDescriptors = r0.NumDescriptors;
                            r1.BaseShaderRegister = r0.BaseShaderRegister;
                            r1.RegisterSpace = r0.RegisterSpace;
                            r1.Flags = chooseRange11Flags(r0.RangeType, r0.NumDescriptors);
                            r1.OffsetInDescriptorsFromTableStart = r0.OffsetInDescriptorsFromTableStart;
                        }
                        tableRanges1.push_back(std::move(ranges));
                        p1.DescriptorTable.NumDescriptorRanges = p0.DescriptorTable.NumDescriptorRanges;
                        p1.DescriptorTable.pDescriptorRanges = tableRanges1.back().empty()
                            ? nullptr
                            : tableRanges1.back().data();
                    }
                    else if (p0.ParameterType == D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS)
                    {
                        p1.Constants = p0.Constants;
                    }
                    else
                    {
                        p1.Descriptor.ShaderRegister = p0.Descriptor.ShaderRegister;
                        p1.Descriptor.RegisterSpace = p0.Descriptor.RegisterSpace;
                        p1.Descriptor.Flags = chooseRootDescriptor11Flags(p0.ParameterType);
                    }
                }

                D3D12_VERSIONED_ROOT_SIGNATURE_DESC vDesc{};
                vDesc.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
                vDesc.Desc_1_1.NumParameters = desc10.NumParameters;
                vDesc.Desc_1_1.pParameters = params1.empty() ? nullptr : params1.data();
                vDesc.Desc_1_1.NumStaticSamplers = desc10.NumStaticSamplers;
                vDesc.Desc_1_1.pStaticSamplers = desc10.pStaticSamplers;
                vDesc.Desc_1_1.Flags = desc10.Flags;

                ID3DBlob* err11 = nullptr;
                const HRESULT hr11 = sPfnSerVer(&vDesc, outBlob, &err11);
                if (SUCCEEDED(hr11) && *outBlob != nullptr)
                {
                    if (err11) err11->Release();
                    if (outUsedVersion11) *outUsedVersion11 = true;
                    sRootSigTelemetry.serializedV11Count.fetch_add(1u, std::memory_order_relaxed);
                    return hr11;
                }
                if (*outBlob) { (*outBlob)->Release(); *outBlob = nullptr; }
                if (err11) err11->Release();
            }
            catch (...)
            {
                if (*outBlob) { (*outBlob)->Release(); *outBlob = nullptr; }
            }
        }

        if (!sPfnSer10)
        {
            sRootSigTelemetry.serializedFailureCount.fetch_add(1u, std::memory_order_relaxed);
            return E_NOTIMPL;
        }
        const HRESULT hr10 = sPfnSer10(&desc10, D3D_ROOT_SIGNATURE_VERSION_1, outBlob, outErrBlob);
        if (SUCCEEDED(hr10) && *outBlob != nullptr)
        {
            sRootSigTelemetry.serializedV10FallbackCount.fetch_add(1u, std::memory_order_relaxed);
        }
        else
        {
            sRootSigTelemetry.serializedFailureCount.fetch_add(1u, std::memory_order_relaxed);
        }
        return hr10;
    }

    // Drop-in WINAPI adapter matching PFN_D3D12SerializeRootSignature so existing callers
    // transparently upgrade to Root Signature 1.1 with automatic 1.0 fallback.
    inline HRESULT WINAPI serializeRootSignature1_1Adapter(
        const D3D12_ROOT_SIGNATURE_DESC* desc,
        D3D_ROOT_SIGNATURE_VERSION /*requestedVersion*/,
        ID3DBlob** outBlob,
        ID3DBlob** outErrBlob) noexcept
    {
        if (!desc) return E_INVALIDARG;
        return serializeRootSignature1_1OrFallback(nullptr, *desc, outBlob, outErrBlob, nullptr);
    }

    // R94 (ARCH C11): Device-checked Root Signature 1.1 helper with automatic 1.0 fallback
    // and PIX/DRED SetName attachment.
    inline bool createRootSignature1_1OrFallback(
        ID3D12Device* dev,
        const D3D12_ROOT_SIGNATURE_DESC& desc10,
        const wchar_t* debugName,
        ID3D12RootSignature*& outRootSig,
        bool* outUsedVersion11 = nullptr) noexcept
    {
        outRootSig = nullptr;
        if (!dev) return false;
        ID3DBlob* sigBlob = nullptr;
        ID3DBlob* errBlob = nullptr;
        const HRESULT hrSer = serializeRootSignature1_1OrFallback(
            dev, desc10, &sigBlob, &errBlob, outUsedVersion11);
        if (errBlob) errBlob->Release();
        if (FAILED(hrSer) || !sigBlob)
        {
            if (sigBlob) sigBlob->Release();
            return false;
        }
        const HRESULT hrRs = dev->CreateRootSignature(
            0u,
            sigBlob->GetBufferPointer(),
            sigBlob->GetBufferSize(),
            __uuidof(ID3D12RootSignature),
            reinterpret_cast<void**>(&outRootSig));
        sigBlob->Release();
        if (FAILED(hrRs) || !outRootSig)
        {
            outRootSig = nullptr;
            return false;
        }
        if (debugName && debugName[0] != L'\0')
        {
            (void)outRootSig->SetName(debugName);
        }
        return true;
    }
#endif // _WIN32
} // namespace firedodo_d3d12_root_sig
