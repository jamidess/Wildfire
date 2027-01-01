// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_shaders.cpp
 * @brief Embedded HLSL shader sources for Firedodo Native D3D12 Cutover
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#define XXH_INLINE_ALL
#include "xxhash/xxhash.h"

namespace
{
    static const CLSID kLocalClsidDxcLibrary = {
        0x6245d6af, 0x66e0, 0x48fd, {0x80, 0xb4, 0x4d, 0x27, 0x17, 0x96, 0x74, 0x8c}};
    static const CLSID kLocalClsidDxcCompiler = {
        0x73e22d93, 0xe6ce, 0x47f3, {0xb5, 0xbf, 0xf0, 0x66, 0x4f, 0x39, 0xc1, 0xb0}};
    static const CLSID kLocalClsidDxcValidator = {
        0x8ca3e215, 0xf728, 0x4cf3, {0x8c, 0xdd, 0x88, 0xaf, 0x91, 0x75, 0x87, 0xa1}};
    static const IID kLocalIidDxcLibrary = {
        0xe5204dc7, 0xd18c, 0x4c3c, {0xbd, 0xfb, 0x85, 0x16, 0x73, 0x98, 0x0f, 0xe7}};
    static const IID kLocalIidDxcCompiler = {
        0x8c210bf3, 0x011f, 0x4422, {0x8d, 0x70, 0x6f, 0x9a, 0xcb, 0x8d, 0xb6, 0x17}};
    static const IID kLocalIidDxcValidator = {
        0xa6e82bd2, 0x1fd7, 0x4826, {0x98, 0x11, 0x28, 0x57, 0xe7, 0x97, 0xf4, 0x9a}};

    struct IDxcBlobLocal : public IUnknown
    {
        virtual LPVOID STDMETHODCALLTYPE GetBufferPointer(void) = 0;
        virtual SIZE_T STDMETHODCALLTYPE GetBufferSize(void) = 0;
    };

    struct IDxcBlobEncodingLocal : public IDxcBlobLocal
    {
        virtual HRESULT STDMETHODCALLTYPE GetEncoding(BOOL* pKnown, UINT32* pCodePage) = 0;
    };

    struct IDxcOperationResultLocal : public IUnknown
    {
        virtual HRESULT STDMETHODCALLTYPE GetStatus(HRESULT* pStatus) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetResult(IDxcBlobLocal** ppResult) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetErrorBuffer(IDxcBlobEncodingLocal** ppErrors) = 0;
    };

    struct DxcDefineLocal
    {
        LPCWSTR Name;
        LPCWSTR Value;
    };

    struct IDxcLibraryLocal : public IUnknown
    {
        virtual HRESULT STDMETHODCALLTYPE SetMalloc(IMalloc* pMalloc) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateBlobFromBlob(
            IDxcBlobLocal* pBlob, UINT32 offset, UINT32 length, IDxcBlobLocal** ppResult) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateBlobFromFile(
            LPCWSTR pFileName, UINT32* pCodePage, IDxcBlobEncodingLocal** pBlobEncoding) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateBlobWithEncodingFromPinned(
            LPCVOID pText, UINT32 size, UINT32 codePage, IDxcBlobEncodingLocal** pBlobEncoding) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateBlobWithEncodingOnHeapCopy(
            LPCVOID pText, UINT32 size, UINT32 codePage, IDxcBlobEncodingLocal** pBlobEncoding) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateBlobWithEncodingOnMalloc(
            LPCVOID pText, IMalloc* pIMalloc, UINT32 size, UINT32 codePage, IDxcBlobEncodingLocal** pBlobEncoding) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateIncludeHandler(IUnknown** ppResult) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateStreamFromBlobReadOnly(
            IDxcBlobLocal* pBlob, IStream** ppStream) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetBlobAsUtf8(
            IDxcBlobLocal* pBlob, IDxcBlobEncodingLocal** pBlobEncoding) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetBlobAsUtf16(
            IDxcBlobLocal* pBlob, IDxcBlobEncodingLocal** pBlobEncoding) = 0;
    };

    struct IDxcCompilerLocal : public IUnknown
    {
        virtual HRESULT STDMETHODCALLTYPE Compile(
            IDxcBlobLocal* pSource,
            LPCWSTR pSourceName,
            LPCWSTR pEntryPoint,
            LPCWSTR pTargetProfile,
            LPCWSTR* pArguments,
            UINT32 argCount,
            const DxcDefineLocal* pDefines,
            UINT32 defineCount,
            IUnknown* pIncludeHandler,
            IDxcOperationResultLocal** ppResult) = 0;
    };

    struct IDxcValidatorLocal : public IUnknown
    {
        virtual HRESULT STDMETHODCALLTYPE Validate(
            IDxcBlobLocal* pShader,
            UINT32 flags,
            IDxcOperationResultLocal** ppResult) = 0;
    };

    static std::wstring utf8AsciiToWideLocal(const std::string& s)
    {
        std::wstring out;
        out.reserve(s.size());
        for (unsigned char c : s)
        {
            out.push_back(static_cast<wchar_t>(c));
        }
        return out;
    }

    static bool fileExistsWideLocal(const std::wstring& path) noexcept
    {
        const DWORD attr = GetFileAttributesW(path.c_str());
        return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0u);
    }

    static bool isSignedDxbcContainerLocal(const std::uint8_t* bytes, std::size_t size) noexcept
    {
        if (!bytes || size < 32u)
        {
            return false;
        }
        if (bytes[0] != 'D' || bytes[1] != 'X' || bytes[2] != 'B' || bytes[3] != 'C')
        {
            return false;
        }
        std::uint8_t orDigest = 0u;
        for (std::size_t i = 4u; i < 20u; ++i)
        {
            orDigest |= bytes[i];
        }
        return orDigest != 0u;
    }

    struct DxcRuntimeBridge
    {
        HMODULE dxilModule = nullptr;
        HMODULE dxcModule = nullptr;
        HMODULE d3dCompilerModule = nullptr;
        firedodo_d3d12_cutover::PFN_DxcCreateInstance pfnDxcCreate = nullptr;
        firedodo_d3d12_cutover::PFN_DxcCreateInstance pfnDxilCreate = nullptr;
        firedodo_d3d12_cutover::PFN_D3DCompile pfnD3DCompile = nullptr;

        DxcRuntimeBridge() noexcept
        {
            dxilModule = GetModuleHandleW(L"dxil.dll");
            dxcModule = GetModuleHandleW(L"dxcompiler.dll");

            auto tryLoadPairFromDir = [&](const std::wstring& dir) noexcept -> bool {
                if (dir.empty()) return false;
                std::wstring prefix = dir;
                if (prefix.back() != L'\\' && prefix.back() != L'/')
                {
                    prefix.push_back(L'\\');
                }
                const std::wstring dxilPath = prefix + L"dxil.dll";
                const std::wstring dxcPath = prefix + L"dxcompiler.dll";
                if (!fileExistsWideLocal(dxilPath) || !fileExistsWideLocal(dxcPath))
                {
                    return false;
                }
                if (!dxilModule)
                {
                    dxilModule = LoadLibraryW(dxilPath.c_str());
                }
                if (!dxcModule)
                {
                    dxcModule = LoadLibraryW(dxcPath.c_str());
                }
                return (dxilModule != nullptr) && (dxcModule != nullptr);
            };

            if (!dxilModule || !dxcModule)
            {
                wchar_t exeBuf[MAX_PATH * 2] = {};
                const DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf, static_cast<DWORD>( MAX_PATH * 2 - 1 ));
                if (exeLen > 0u)
                {
                    std::wstring exeDir(exeBuf, exeLen);
                    const std::size_t slashPos = exeDir.find_last_of(L"\\/");
                    if (slashPos != std::wstring::npos)
                    {
                        exeDir.resize(slashPos);
                        if (!tryLoadPairFromDir(exeDir))
                        {
                            (void)tryLoadPairFromDir(exeDir + L"\\llplugin");
                        }
                    }
                }
            }

            if (!dxilModule || !dxcModule)
            {
                wchar_t dxcEnvBuf[MAX_PATH * 2] = {};
                const DWORD dxcEnvLen = GetEnvironmentVariableW(
                    L"FIREDODO_DXC_DIR", dxcEnvBuf, static_cast<DWORD>(MAX_PATH * 2));
                if (dxcEnvLen > 0u && dxcEnvLen < static_cast<DWORD>(MAX_PATH * 2))
                {
                    (void)tryLoadPairFromDir(std::wstring(dxcEnvBuf, dxcEnvLen));
                }
            }

            if (!dxilModule || !dxcModule)
            {
                const std::wstring kitsRoot = L"C:\\Program Files (x86)\\Windows Kits\\10\\bin\\";
                WIN32_FIND_DATAW fd = {};
                HANDLE hFind = FindFirstFileW((kitsRoot + L"10.*").c_str(), &fd);
                if (hFind != INVALID_HANDLE_VALUE)
                {
                    std::vector<std::wstring> verDirs;
                    do
                    {
                        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u)
                        {
                            verDirs.emplace_back(fd.cFileName);
                        }
                    } while (FindNextFileW(hFind, &fd));
                    FindClose(hFind);
                    std::sort(verDirs.begin(), verDirs.end(), std::greater<std::wstring>());
                    for (const auto& v : verDirs)
                    {
                        if (tryLoadPairFromDir(kitsRoot + v + L"\\x64"))
                        {
                            break;
                        }
                    }
                }
            }

            if (!dxilModule)
            {
                dxilModule = LoadLibraryW(L"dxil.dll");
            }
            if (!dxcModule)
            {
                dxcModule = LoadLibraryW(L"dxcompiler.dll");
            }

            if (dxcModule)
            {
                pfnDxcCreate = reinterpret_cast<firedodo_d3d12_cutover::PFN_DxcCreateInstance>(
                    GetProcAddress(dxcModule, "DxcCreateInstance"));
            }
            if (dxilModule)
            {
                pfnDxilCreate = reinterpret_cast<firedodo_d3d12_cutover::PFN_DxcCreateInstance>(
                    GetProcAddress(dxilModule, "DxcCreateInstance"));
            }

            d3dCompilerModule = GetModuleHandleW(L"d3dcompiler_47.dll");
            if (!d3dCompilerModule)
            {
                d3dCompilerModule = LoadLibraryW(L"d3dcompiler_47.dll");
            }
            if (d3dCompilerModule)
            {
                pfnD3DCompile = reinterpret_cast<firedodo_d3d12_cutover::PFN_D3DCompile>(
                    GetProcAddress(d3dCompilerModule, "D3DCompile"));
            }
        }

        static const DxcRuntimeBridge& instance() noexcept
        {
            static const DxcRuntimeBridge* const sBridge = new DxcRuntimeBridge();
            return *sBridge;
        }

        bool isReady() const noexcept
        {
            return (pfnDxcCreate != nullptr) && (dxilModule != nullptr);
        }

        bool compileSignedDxilEx(
            const std::string& virtualName,
            const std::string& entryPoint,
            const std::string& targetProfile,
            const D3D_SHADER_MACRO* defines,
            const char* hlslSource,
            std::size_t hlslLength,
            std::vector<std::uint8_t>& outBytecode,
            std::string* outError) const
        {
            const bool isLibProfile =
                targetProfile.size() >= 4u &&
                (targetProfile[0] == 'l' || targetProfile[0] == 'L') &&
                (targetProfile[1] == 'i' || targetProfile[1] == 'I') &&
                (targetProfile[2] == 'b' || targetProfile[2] == 'B');
            if (!pfnDxcCreate || !hlslSource || hlslLength == 0u ||
                (!isLibProfile && entryPoint.empty()) || targetProfile.empty())
            {
                if (outError)
                {
                    *outError = !pfnDxcCreate
                        ? "DXC runtime (dxcompiler.dll / dxil.dll) is not available"
                        : "Invalid DXC shader compile arguments";
                }
                return false;
            }

            IDxcLibraryLocal* dxcLib = nullptr;
            if (FAILED(pfnDxcCreate(kLocalClsidDxcLibrary, kLocalIidDxcLibrary, reinterpret_cast<void**>(&dxcLib))) || !dxcLib)
            {
                if (outError) *outError = "Failed to create IDxcLibrary";
                return false;
            }

            IDxcCompilerLocal* dxcCompiler = nullptr;
            if (FAILED(pfnDxcCreate(kLocalClsidDxcCompiler, kLocalIidDxcCompiler, reinterpret_cast<void**>(&dxcCompiler))) || !dxcCompiler)
            {
                if (outError) *outError = "Failed to create IDxcCompiler";
                dxcLib->Release();
                return false;
            }

            IDxcBlobEncodingLocal* srcBlob = nullptr;
            if (FAILED(dxcLib->CreateBlobWithEncodingFromPinned(
                    hlslSource, static_cast<UINT32>(hlslLength), 65001u, &srcBlob)) || !srcBlob)
            {
                if (outError) *outError = "Failed to create DXC source blob";
                dxcCompiler->Release();
                dxcLib->Release();
                return false;
            }

            std::size_t defineCount = 0u;
            if (defines != nullptr)
            {
                while (defines[defineCount].Name != nullptr && defines[defineCount].Name[0] != '\0')
                {
                    ++defineCount;
                }
            }
            std::vector<std::wstring> wDefNames;
            std::vector<std::wstring> wDefVals;
            std::vector<DxcDefineLocal> dxcDefines;
            if (defineCount > 0u)
            {
                wDefNames.reserve(defineCount);
                wDefVals.reserve(defineCount);
                dxcDefines.reserve(defineCount);
                for (std::size_t i = 0u; i < defineCount; ++i)
                {
                    wDefNames.push_back(utf8AsciiToWideLocal(std::string(defines[i].Name)));
                    if (defines[i].Definition != nullptr)
                    {
                        wDefVals.push_back(utf8AsciiToWideLocal(std::string(defines[i].Definition)));
                    }
                    else
                    {
                        wDefVals.emplace_back();
                    }
                }
                for (std::size_t i = 0u; i < defineCount; ++i)
                {
                    DxcDefineLocal d = {};
                    d.Name = wDefNames[i].c_str();
                    d.Value = (defines[i].Definition != nullptr) ? wDefVals[i].c_str() : nullptr;
                    dxcDefines.push_back(d);
                }
            }

            auto extractOpErrors = [&](IDxcOperationResultLocal* op) {
                if (!outError || !op) return;
                IDxcBlobEncodingLocal* errBlob = nullptr;
                if (SUCCEEDED(op->GetErrorBuffer(&errBlob)) && errBlob)
                {
                    IDxcBlobEncodingLocal* utf8Err = nullptr;
                    if (SUCCEEDED(dxcLib->GetBlobAsUtf8(errBlob, &utf8Err)) && utf8Err)
                    {
                        const auto* p = static_cast<const char*>(utf8Err->GetBufferPointer());
                        std::size_t sz = static_cast<std::size_t>(utf8Err->GetBufferSize());
                        while (sz > 0u && p && p[sz - 1u] == '\0') --sz;
                        if (p && sz > 0u) outError->assign(p, sz);
                        utf8Err->Release();
                    }
                    else
                    {
                        const auto* p = static_cast<const char*>(errBlob->GetBufferPointer());
                        std::size_t sz = static_cast<std::size_t>(errBlob->GetBufferSize());
                        while (sz > 0u && p && p[sz - 1u] == '\0') --sz;
                        if (p && sz > 0u) outError->assign(p, sz);
                    }
                    errBlob->Release();
                }
            };

            const std::wstring wName = utf8AsciiToWideLocal(virtualName);
            const std::wstring wEntry = isLibProfile ? std::wstring() : utf8AsciiToWideLocal(entryPoint);
            const std::wstring wProfile = utf8AsciiToWideLocal(targetProfile);
            // Match D3DCompile's default column-major packing unless explicit row_major is present in HLSL,
            // and pin HLSL 2021 semantics (-HV 2021) for short-circuiting ternary/logical ops across DXC versions.
            LPCWSTR args[] = {L"-O3", L"-Zpc", L"-HV", L"2021"};

            IDxcOperationResultLocal* opResult = nullptr;
            const HRESULT compHr = dxcCompiler->Compile(
                srcBlob,
                wName.c_str(),
                wEntry.c_str(),
                wProfile.c_str(),
                args,
                4u,
                dxcDefines.empty() ? nullptr : dxcDefines.data(),
                static_cast<UINT32>(dxcDefines.size()),
                nullptr,
                &opResult);

            bool ok = false;
            if (SUCCEEDED(compHr) && opResult)
            {
                HRESULT statusHr = E_FAIL;
                if (SUCCEEDED(opResult->GetStatus(&statusHr)) && SUCCEEDED(statusHr))
                {
                    IDxcBlobLocal* codeBlob = nullptr;
                    if (SUCCEEDED(opResult->GetResult(&codeBlob)) && codeBlob)
                    {
                        const auto* rawPtr = static_cast<const std::uint8_t*>(codeBlob->GetBufferPointer());
                        const std::size_t rawSz = static_cast<std::size_t>(codeBlob->GetBufferSize());
                        if (isSignedDxbcContainerLocal(rawPtr, rawSz))
                        {
                            outBytecode.assign(rawPtr, rawPtr + rawSz);
                            ok = true;
                        }
                        else if (rawPtr && rawSz >= 32u && pfnDxilCreate)
                        {
                            IDxcValidatorLocal* validator = nullptr;
                            if (SUCCEEDED(pfnDxilCreate(
                                    kLocalClsidDxcValidator,
                                    kLocalIidDxcValidator,
                                    reinterpret_cast<void**>(&validator))) && validator)
                            {
                                IDxcBlobEncodingLocal* mutableCopy = nullptr;
                                if (SUCCEEDED(dxcLib->CreateBlobWithEncodingOnHeapCopy(
                                        rawPtr, static_cast<UINT32>(rawSz), 0u, &mutableCopy)) && mutableCopy)
                                {
                                    IDxcOperationResultLocal* valRes = nullptr;
                                    HRESULT valStatus = E_FAIL;
                                    if (SUCCEEDED(validator->Validate(mutableCopy, 1u /*InPlaceEdit*/, &valRes)) &&
                                        valRes && SUCCEEDED(valRes->GetStatus(&valStatus)) && SUCCEEDED(valStatus))
                                    {
                                        IDxcBlobLocal* signedBlob = nullptr;
                                        if (SUCCEEDED(valRes->GetResult(&signedBlob)) && signedBlob)
                                        {
                                            const auto* sPtr = static_cast<const std::uint8_t*>(signedBlob->GetBufferPointer());
                                            const std::size_t sSz = static_cast<std::size_t>(signedBlob->GetBufferSize());
                                            if (isSignedDxbcContainerLocal(sPtr, sSz))
                                            {
                                                outBytecode.assign(sPtr, sPtr + sSz);
                                                ok = true;
                                            }
                                            signedBlob->Release();
                                        }
                                        if (!ok)
                                        {
                                            const auto* mPtr = static_cast<const std::uint8_t*>(mutableCopy->GetBufferPointer());
                                            const std::size_t mSz = static_cast<std::size_t>(mutableCopy->GetBufferSize());
                                            if (isSignedDxbcContainerLocal(mPtr, mSz))
                                            {
                                                outBytecode.assign(mPtr, mPtr + mSz);
                                                ok = true;
                                            }
                                        }
                                    }
                                    else if (valRes)
                                    {
                                        extractOpErrors(valRes);
                                    }
                                    if (valRes) valRes->Release();
                                    mutableCopy->Release();
                                }
                                validator->Release();
                            }
                        }
                        if (!ok && outError && outError->empty())
                        {
                            *outError = "DXIL container failed retail signature validation";
                        }
                        codeBlob->Release();
                    }
                }
                else
                {
                    extractOpErrors(opResult);
                    if (outError && outError->empty())
                    {
                        *outError = "DXC compilation failed";
                    }
                }
            }
            else if (outError)
            {
                extractOpErrors(opResult);
                if (outError->empty())
                {
                    *outError = "IDxcCompiler::Compile call failed";
                }
            }

            if (opResult) opResult->Release();
            srcBlob->Release();
            dxcCompiler->Release();
            dxcLib->Release();
            return ok;
        }

        bool compileSignedDxil(
            const std::string& virtualName,
            const std::string& entryPoint,
            const std::string& targetProfile,
            const char* hlslSource,
            std::size_t hlslLength,
            std::vector<std::uint8_t>& outBytecode) const
        {
            return compileSignedDxilEx(
                virtualName,
                entryPoint,
                targetProfile,
                nullptr,
                hlslSource,
                hlslLength,
                outBytecode,
                nullptr);
        }
    };

    static const DxcRuntimeBridge& dxcRuntimeBridge() noexcept
    {
        return DxcRuntimeBridge::instance();
    }

    static std::string normalizeStagePrefixLocal(const char* targetStage)
    {
        if (!targetStage) return {};
        if ((targetStage[0] == 'v' || targetStage[0] == 'V') && (targetStage[1] == 's' || targetStage[1] == 'S'))
            return "vs";
        if ((targetStage[0] == 'p' || targetStage[0] == 'P') && (targetStage[1] == 's' || targetStage[1] == 'S'))
            return "ps";
        if ((targetStage[0] == 'c' || targetStage[0] == 'C') && (targetStage[1] == 's' || targetStage[1] == 'S'))
            return "cs";
        if ((targetStage[0] == 'g' || targetStage[0] == 'G') && (targetStage[1] == 's' || targetStage[1] == 'S'))
            return "gs";
        if ((targetStage[0] == 'l' || targetStage[0] == 'L') &&
            (targetStage[1] == 'i' || targetStage[1] == 'I') &&
            (targetStage[2] == 'b' || targetStage[2] == 'B'))
            return "lib";
        return {};
    }

    static std::uint64_t computeSignedDxilCacheKeyWithDefinesLocal(
        const std::string& virtualName,
        const std::string& entryPoint,
        const std::string& targetProfile,
        const D3D_SHADER_MACRO* defines,
        const char* domainTag,
        const char* hlslSource,
        std::size_t hlslLength) noexcept
    {
        std::uint64_t h = 0xCBF29CE484222325ull;
        auto mixBytes = [&h](const char* data, std::size_t len) noexcept {
            for (std::size_t i = 0u; i < len; ++i)
            {
                h ^= static_cast<std::uint64_t>(static_cast<unsigned char>(data[i]));
                h *= 0x100000001B3ull;
            }
            h ^= 0xFFull;
            h *= 0x100000001B3ull;
        };
        mixBytes(virtualName.data(), virtualName.size());
        mixBytes(entryPoint.data(), entryPoint.size());
        mixBytes(targetProfile.data(), targetProfile.size());
        if (domainTag && domainTag[0] != '\0')
        {
            mixBytes(domainTag, std::strlen(domainTag));
        }
        if (defines != nullptr)
        {
            for (const D3D_SHADER_MACRO* m = defines; m->Name != nullptr && m->Name[0] != '\0'; ++m)
            {
                mixBytes(m->Name, std::strlen(m->Name));
                const char* val = (m->Definition != nullptr) ? m->Definition : "1";
                mixBytes(val, std::strlen(val));
            }
        }
        h = XXH3_64bits_withSeed(hlslSource, hlslLength, h); // some are over 500 kB, and the thread that draws asks for them all
        return (h == 0u) ? 1u : h;
    }

    // What a compile was asked for, kept until a worker thread gets to it.
    struct ShaderAsk
    {
        ShaderAsk(
            const std::string& name, const char* hlsl, std::size_t hlslLength,
            const std::string& entryPoint, const char* targetProfile, const D3D_SHADER_MACRO* defines)
            : tag(name), source(hlsl, hlslLength), entry(entryPoint), profile(targetProfile)
        {
            for (const D3D_SHADER_MACRO* m = defines; m && m->Name && m->Name[0] != '\0'; ++m)
            {
                names.emplace_back(m->Name, m->Definition ? m->Definition : "1");
            }
        }
        std::vector<D3D_SHADER_MACRO> macros() const
        {
            std::vector<D3D_SHADER_MACRO> out;
            for (const auto& name : names) out.push_back({name.first.c_str(), name.second.c_str()});
            if (!out.empty()) out.push_back({nullptr, nullptr});
            return out;
        }

        std::string tag, source, entry, profile;
        std::vector<std::pair<std::string, std::string>> names;
    };

    static std::uint64_t computeSignedDxilCacheKeyLocal(
        const std::string& virtualName,
        const std::string& entryPoint,
        const std::string& targetProfile,
        const char* hlslSource,
        std::size_t hlslLength) noexcept
    {
        return computeSignedDxilCacheKeyWithDefinesLocal(
            virtualName, entryPoint, targetProfile, nullptr, "signed_v1", hlslSource, hlslLength);
    }
} // anonymous namespace

bool firedodoSupportsD3D12Sm66Bindless(ID3D12Device* dev) noexcept
{
    if (dev == nullptr)
    {
        return false;
    }
    char envBuf[32] = {};
    const DWORD envLen = GetEnvironmentVariableA("FIREDODO_D3D12_BINDLESS", envBuf, static_cast<DWORD>(sizeof(envBuf)));
    if (envLen > 0u && envLen < sizeof(envBuf))
    {
        if (std::strcmp(envBuf, "0") == 0)
        {
            return false;
        }
    }
    else if (const char* stdEnv = std::getenv("FIREDODO_D3D12_BINDLESS"))
    {
        if (std::strcmp(stdEnv, "0") == 0)
        {
            return false;
        }
    }

    const auto caps = firedodo_d3d12_caps::queryD3D12CapsForDevice(dev);
    if (!caps.valid ||
        caps.resourceBindingTier < static_cast<std::uint32_t>(D3D12_RESOURCE_BINDING_TIER_3) ||
        caps.highestShaderModel < 0x66u)
    {
        return false;
    }

    return DxcRuntimeBridge::instance().isReady();
}

bool firedodoCompileD3D12Sm66BindlessBytecode(
    ID3D12Device* dev,
    const char* cacheTag,
    const char* hlslSrc,
    std::size_t hlslLen,
    const char* entryPoint,
    const char* targetProfile,
    const D3D_SHADER_MACRO* defines,
    std::vector<std::uint8_t>& outBytecode,
    std::string* outError) noexcept
{
    try
    {
        outBytecode.clear();
        if (outError)
        {
            outError->clear();
        }
        if (!hlslSrc || !targetProfile)
        {
            if (outError) *outError = "Null HLSL source or targetProfile";
            return false;
        }
        if (hlslLen == 0u)
        {
            hlslLen = std::strlen(hlslSrc);
            if (hlslLen == 0u)
            {
                if (outError) *outError = "Empty HLSL source";
                return false;
            }
        }

        const std::string stage = normalizeStagePrefixLocal(targetProfile);
        if (stage.empty())
        {
            if (outError) *outError = "Unsupported SM 6.6 targetProfile stage";
            return false;
        }
        const std::string entryStr = (entryPoint != nullptr) ? std::string(entryPoint) : std::string();
        if (stage != "lib" && entryStr.empty())
        {
            if (outError) *outError = "Missing entryPoint for non-library SM 6.6 shader";
            return false;
        }

        if (dev != nullptr)
        {
            const auto caps = firedodo_d3d12_caps::queryD3D12CapsForDevice(dev);
            if (!caps.valid || caps.highestShaderModel < 0x66u)
            {
                if (outError) *outError = "D3D12 device does not support Shader Model 6.6";
                return false;
            }
        }

        const DxcRuntimeBridge& bridge = DxcRuntimeBridge::instance();
        if (!bridge.isReady())
        {
            if (outError) *outError = "DxcRuntimeBridge is not ready (missing dxcompiler.dll or dxil.dll)";
            return false;
        }

        const std::string vName = (cacheTag && cacheTag[0] != '\0')
            ? std::string(cacheTag)
            : std::string("firedodo_sm66_bindless.hlsl");
        const std::string dxilProfile = stage + "_6_6";
        const std::uint64_t cacheKey = computeSignedDxilCacheKeyWithDefinesLocal(
            vName, entryStr, dxilProfile, defines, "sm66_bindless", hlslSrc, hlslLen);

        std::vector<std::uint8_t> candidateDxil;
        if (firedodo_d3d12_cutover::FiredodoD3D12DiskPsoCache::instance().lookup(cacheKey, candidateDxil) &&
            isSignedDxbcContainerLocal(candidateDxil.data(), candidateDxil.size()))
        {
            outBytecode = std::move(candidateDxil);
            return true;
        }
        candidateDxil.clear();
        if (auto* collector = firedodo_d3d12_cutover::FiredodoPipelineCollector::active())
        {
            if (collector->takeShader(cacheKey, [dev, ask = ShaderAsk(
                    vName, hlslSrc, hlslLen, entryStr, targetProfile, defines)]() {
                    const std::vector<D3D_SHADER_MACRO> macros = ask.macros();
                    std::vector<std::uint8_t> unused;
                    (void)firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, ask.tag.c_str(), ask.source.data(), ask.source.size(), ask.entry.c_str(),
                        ask.profile.c_str(), macros.empty() ? nullptr : macros.data(), unused, nullptr);
                }, outBytecode))
            {
                return true;
            }
        }

        if (!bridge.compileSignedDxilEx(
                vName, entryStr, dxilProfile, defines, hlslSrc, hlslLen, candidateDxil, outError) ||
            !isSignedDxbcContainerLocal(candidateDxil.data(), candidateDxil.size()))
        {
            if (outError && outError->empty())
            {
                *outError = "SM 6.6 bindless DXC compilation failed";
            }
            return false;
        }

        firedodo_d3d12_cutover::FiredodoD3D12DiskPsoCache::instance().store(
            cacheKey, candidateDxil.data(), candidateDxil.size());
        outBytecode = std::move(candidateDxil);
        return true;
    }
    catch (...)
    {
        outBytecode.clear();
        if (outError)
        {
            *outError = "Unhandled exception in firedodoCompileD3D12Sm66BindlessBytecode";
        }
        return false;
    }
}

bool firedodoCompileD3D12Sm69BindlessBytecode(
    ID3D12Device* dev,
    const char* cacheTag,
    const char* hlslSrc,
    std::size_t hlslLen,
    const char* entryPoint,
    const char* targetProfile,
    const D3D_SHADER_MACRO* defines,
    std::vector<std::uint8_t>& outBytecode,
    std::string* outError) noexcept
{
    try
    {
        outBytecode.clear();
        if (outError)
        {
            outError->clear();
        }
        if (!hlslSrc || !targetProfile)
        {
            if (outError) *outError = "Null HLSL source or targetProfile";
            return false;
        }
        if (hlslLen == 0u)
        {
            hlslLen = std::strlen(hlslSrc);
            if (hlslLen == 0u)
            {
                if (outError) *outError = "Empty HLSL source";
                return false;
            }
        }

        const std::string stage = normalizeStagePrefixLocal(targetProfile);
        if (stage.empty())
        {
            if (outError) *outError = "Unsupported SM 6.9 targetProfile stage";
            return false;
        }
        const std::string entryStr = (entryPoint != nullptr) ? std::string(entryPoint) : std::string();
        if (stage != "lib" && entryStr.empty())
        {
            if (outError) *outError = "Missing entryPoint for non-library SM 6.9 shader";
            return false;
        }

        if (dev != nullptr)
        {
            const auto caps = firedodo_d3d12_caps::queryD3D12CapsForDevice(dev);
            if (!caps.valid || caps.highestShaderModel < 0x69u)
            {
                if (outError) *outError = "D3D12 device does not support Shader Model 6.9";
                return false;
            }
        }

        const DxcRuntimeBridge& bridge = DxcRuntimeBridge::instance();
        if (!bridge.isReady())
        {
            if (outError) *outError = "DxcRuntimeBridge is not ready (missing dxcompiler.dll or dxil.dll)";
            return false;
        }

        const std::string vName = (cacheTag && cacheTag[0] != '\0')
            ? std::string(cacheTag)
            : std::string("firedodo_sm69_bindless.hlsl");
        const std::string dxilProfile = stage + "_6_9";
        const std::uint64_t cacheKey = computeSignedDxilCacheKeyWithDefinesLocal(
            vName, entryStr, dxilProfile, defines, "sm69_bindless", hlslSrc, hlslLen);

        std::vector<std::uint8_t> candidateDxil;
        if (firedodo_d3d12_cutover::FiredodoD3D12DiskPsoCache::instance().lookup(cacheKey, candidateDxil) &&
            isSignedDxbcContainerLocal(candidateDxil.data(), candidateDxil.size()))
        {
            outBytecode = std::move(candidateDxil);
            return true;
        }
        candidateDxil.clear();
        if (auto* collector = firedodo_d3d12_cutover::FiredodoPipelineCollector::active())
        {
            if (collector->takeShader(cacheKey, [dev, ask = ShaderAsk(
                    vName, hlslSrc, hlslLen, entryStr, targetProfile, defines)]() {
                    const std::vector<D3D_SHADER_MACRO> macros = ask.macros();
                    std::vector<std::uint8_t> unused;
                    (void)firedodoCompileD3D12Sm69BindlessBytecode(
                        dev, ask.tag.c_str(), ask.source.data(), ask.source.size(), ask.entry.c_str(),
                        ask.profile.c_str(), macros.empty() ? nullptr : macros.data(), unused, nullptr);
                }, outBytecode))
            {
                return true;
            }
        }

        if (!bridge.compileSignedDxilEx(
                vName, entryStr, dxilProfile, defines, hlslSrc, hlslLen, candidateDxil, outError) ||
            !isSignedDxbcContainerLocal(candidateDxil.data(), candidateDxil.size()))
        {
            if (outError && outError->empty())
            {
                *outError = "SM 6.9 bindless DXC compilation failed";
            }
            return false;
        }

        firedodo_d3d12_cutover::FiredodoD3D12DiskPsoCache::instance().store(
            cacheKey, candidateDxil.data(), candidateDxil.size());
        outBytecode = std::move(candidateDxil);
        return true;
    }
    catch (...)
    {
        outBytecode.clear();
        if (outError)
        {
            *outError = "Unhandled exception in firedodoCompileD3D12Sm69BindlessBytecode";
        }
        return false;
    }
}

bool firedodoCompileD3D12HlslBytecode(
    ID3D12Device* device,
    const char* virtualName,
    const char* hlslSource,
    std::size_t hlslLength,
    const char* entryPoint,
    const char* targetStage,
    bool preferSm66Dxil,
    std::vector<std::uint8_t>& outBytecode) noexcept
{
    try
    {
        outBytecode.clear();
        if (!hlslSource || !targetStage)
        {
            return false;
        }
        if (hlslLength == 0u)
        {
            hlslLength = std::strlen(hlslSource);
            if (hlslLength == 0u)
            {
                return false;
            }
        }

        const std::string stage = normalizeStagePrefixLocal(targetStage);
        if (stage.empty())
        {
            return false;
        }
        if (stage != "lib" && (!entryPoint || entryPoint[0] == '\0'))
        {
            return false;
        }

        // Preload matched dxil.dll + dxcompiler.dll so DXC compiles and signs retail DXIL in a single pass.
        const DxcRuntimeBridge& bridge = dxcRuntimeBridge();

        const std::string vName = (virtualName && virtualName[0] != '\0')
            ? std::string(virtualName)
            : std::string("firedodo_d3d12_inline.hlsl");
        const std::string entryStr = (entryPoint != nullptr) ? std::string(entryPoint) : std::string();

        const auto takeForLater = [&](std::uint64_t key) {
            auto* collector = firedodo_d3d12_cutover::FiredodoPipelineCollector::active();
            return collector && collector->takeShader(key, [device, preferSm66Dxil, ask = ShaderAsk(
                vName, hlslSource, hlslLength, entryStr, targetStage, nullptr)]() {
                std::vector<std::uint8_t> unused;
                (void)firedodoCompileD3D12HlslBytecode(
                    device, ask.tag.c_str(), ask.source.data(), ask.source.size(), ask.entry.c_str(),
                    ask.profile.c_str(), preferSm66Dxil, unused);
            }, outBytecode);
        };

        if ((preferSm66Dxil || stage == "lib") && device != nullptr)
        {
            const auto caps = firedodo_d3d12_caps::queryD3D12CapsForDevice(device);
            const bool hasSm6 = caps.valid && caps.highestShaderModel >= 0x60u;

            if (hasSm6)
            {
                const unsigned minorVer = std::min<unsigned>(
                    static_cast<unsigned>(caps.highestShaderModel) & 0xFu, 6u);
                std::string dxilProfile = stage + "_6_0";
                dxilProfile.back() = static_cast<char>('0' + minorVer);

                const std::uint64_t signedDxilCacheKey = computeSignedDxilCacheKeyLocal(
                    vName, entryStr, dxilProfile, hlslSource, hlslLength);

                std::vector<std::uint8_t> candidateDxil;
                if (firedodo_d3d12_cutover::FiredodoD3D12DiskPsoCache::instance().lookup(
                        signedDxilCacheKey, candidateDxil) &&
                    isSignedDxbcContainerLocal(candidateDxil.data(), candidateDxil.size()))
                {
                    outBytecode = std::move(candidateDxil);
                    return true;
                }
                candidateDxil.clear();
                if (takeForLater(signedDxilCacheKey)) return true;

                if (bridge.compileSignedDxil(vName, entryStr, dxilProfile, hlslSource, hlslLength, candidateDxil) &&
                    isSignedDxbcContainerLocal(candidateDxil.data(), candidateDxil.size()))
                {
                    firedodo_d3d12_cutover::FiredodoD3D12DiskPsoCache::instance().store(
                        signedDxilCacheKey, candidateDxil.data(), candidateDxil.size());
                    outBytecode = std::move(candidateDxil);
                    return true;
                }
            }
        }

        if (stage == "lib")
        {
            return false;
        }

        // Seamless D3DCompile (<stage>_5_0, D3DCOMPILE_OPTIMIZATION_LEVEL3) fallback
        const std::string sourceStr(hlslSource, hlslLength);
        const std::string sm50Profile = stage + "_5_0";
        const std::uint64_t dxbcCacheKey =
            firedodo_d3d12_cutover::FiredodoD3D12DiskPsoCache::computeShaderKey(
                vName, entryStr, sm50Profile, 0ull, sourceStr);
        if (firedodo_d3d12_cutover::FiredodoD3D12DiskPsoCache::instance().lookup(dxbcCacheKey, outBytecode) &&
            !outBytecode.empty())
        {
            return true;
        }
        if (takeForLater(dxbcCacheKey)) return true;

        ID3DBlob* codeBlob = nullptr;
        ID3DBlob* errBlob = nullptr;
        HRESULT hr = E_FAIL;
        if (bridge.pfnD3DCompile)
        {
            hr = bridge.pfnD3DCompile(
                hlslSource,
                hlslLength,
                vName.c_str(),
                nullptr,
                nullptr,
                entryPoint,
                sm50Profile.c_str(),
                D3DCOMPILE_OPTIMIZATION_LEVEL3,
                0u,
                &codeBlob,
                &errBlob);
        }
        else
        {
            hr = D3DCompile(
                hlslSource,
                hlslLength,
                vName.c_str(),
                nullptr,
                nullptr,
                entryPoint,
                sm50Profile.c_str(),
                D3DCOMPILE_OPTIMIZATION_LEVEL3,
                0u,
                &codeBlob,
                &errBlob);
        }
        if (errBlob)
        {
            errBlob->Release();
        }
        if (FAILED(hr) || !codeBlob)
        {
            if (codeBlob) codeBlob->Release();
            return false;
        }

        const auto* ptr = static_cast<const std::uint8_t*>(codeBlob->GetBufferPointer());
        const std::size_t sz = static_cast<std::size_t>(codeBlob->GetBufferSize());
        bool ok = false;
        if (ptr && sz > 0u)
        {
            outBytecode.assign(ptr, ptr + sz);
            firedodo_d3d12_cutover::FiredodoD3D12DiskPsoCache::instance().store(
                dxbcCacheKey, outBytecode.data(), outBytecode.size());
            ok = true;
        }
        codeBlob->Release();
        return ok;
    }
    catch (...)
    {
        outBytecode.clear();
        return false;
    }
}
