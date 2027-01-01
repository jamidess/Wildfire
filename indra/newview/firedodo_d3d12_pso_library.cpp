// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pso_library.cpp
 * @brief Native D3D12 Driver PSO Library, Disk Shader Cache, Compiler Bridge, and Atomic Win32 Extended-Path I/O (M2a)
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "lldir.h"
#include "llerror.h"
#define XXH_INLINE_ALL
#include "xxhash/xxhash.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <semaphore>
#include <string>
#include <thread>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace firedodo_d3d12_cutover
{
    std::wstring firedodoUtf8ToWidePath(const std::string& utf8)
    {
        if (utf8.empty())
        {
            return {};
        }
        const int wideLen = ::MultiByteToWideChar(
            CP_UTF8, 0u, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        if (wideLen <= 0)
        {
            return {};
        }
        std::wstring wide(static_cast<std::size_t>(wideLen), L'\0');
        if (::MultiByteToWideChar(
                CP_UTF8, 0u, utf8.data(), static_cast<int>(utf8.size()), wide.data(), wideLen) <= 0)
        {
            return {};
        }
        return wide;
    }

    std::wstring firedodoToExtendedWin32PathW(const std::wstring& rawPath)
    {
        if (rawPath.empty())
        {
            return {};
        }
        auto isAsciiLetter = [](wchar_t ch) noexcept -> bool {
            return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z');
        };
        auto getCurrentDirectoryDynamicW = []() -> std::wstring {
            const DWORD needed = ::GetCurrentDirectoryW(0u, nullptr);
            if (needed == 0u)
            {
                return {};
            }
            std::wstring dir(static_cast<std::size_t>(needed), L'\0');
            const DWORD copied = ::GetCurrentDirectoryW(needed, dir.data());
            if (copied == 0u)
            {
                return {};
            }
            dir.resize(static_cast<std::size_t>(copied));
            return dir;
        };

        std::wstring work = rawPath;
        for (wchar_t& ch : work)
        {
            if (ch == L'/')
            {
                ch = L'\\';
            }
        }
        if (work.rfind(L"\\\\.\\", 0u) == 0u)
        {
            return work;
        }

        const bool hasExtPrefix =
            (work.rfind(L"\\\\?\\", 0u) == 0u);
        const bool isUnc = !hasExtPrefix && (work.rfind(L"\\\\", 0u) == 0u);
        const bool isDriveAbs = !hasExtPrefix && work.size() >= 2u &&
            isAsciiLetter(work[0]) && work[1] == L':' &&
            (work.size() == 2u || work[2] == L'\\');

        if (!hasExtPrefix && !isUnc && !isDriveAbs)
        {
            if (work[0] == L'\\')
            {
                std::wstring cwd = getCurrentDirectoryDynamicW();
                if (cwd.size() >= 2u && isAsciiLetter(cwd[0]) && cwd[1] == L':')
                {
                    work = cwd.substr(0u, 2u) + work;
                }
                else if (cwd.rfind(L"\\\\", 0u) == 0u)
                {
                    const std::size_t s1 = cwd.find(L'\\', 2u);
                    const std::size_t s2 = (s1 != std::wstring::npos) ? cwd.find(L'\\', s1 + 1u) : std::wstring::npos;
                    const std::wstring shareRoot = (s2 != std::wstring::npos) ? cwd.substr(0u, s2) : cwd;
                    work = shareRoot + work;
                }
            }
            else if (work.size() >= 2u && isAsciiLetter(work[0]) && work[1] == L':')
            {
                const wchar_t driveArg[3] = {work[0], L':', L'\0'};
                const DWORD needed = ::GetFullPathNameW(driveArg, 0u, nullptr, nullptr);
                std::wstring driveCwd;
                if (needed > 0u)
                {
                    driveCwd.resize(static_cast<std::size_t>(needed), L'\0');
                    const DWORD got = ::GetFullPathNameW(driveArg, needed, driveCwd.data(), nullptr);
                    driveCwd.resize(static_cast<std::size_t>(got));
                }
                if (driveCwd.empty())
                {
                    driveCwd = std::wstring(driveArg) + L"\\";
                }
                if (driveCwd.back() != L'\\')
                {
                    driveCwd.push_back(L'\\');
                }
                work = driveCwd + work.substr(2u);
            }
            else
            {
                std::wstring cwd = getCurrentDirectoryDynamicW();
                if (!cwd.empty() && cwd.back() != L'\\')
                {
                    cwd.push_back(L'\\');
                }
                work = cwd + work;
            }
            for (wchar_t& ch : work)
            {
                if (ch == L'/')
                {
                    ch = L'\\';
                }
            }
        }

        std::wstring prefix;
        std::wstring body;
        bool isDrivePrefix = false;
        auto startsWithUncExt = [](const std::wstring& s) noexcept -> bool {
            if (s.size() < 8u) return false;
            return s[0] == L'\\' && s[1] == L'\\' && s[2] == L'?' && s[3] == L'\\' &&
                   (s[4] == L'U' || s[4] == L'u') &&
                   (s[5] == L'N' || s[5] == L'n') &&
                   (s[6] == L'C' || s[6] == L'c') &&
                   s[7] == L'\\';
        };
        auto extractUncParts = [](const std::wstring& tail, std::wstring& outServer, std::wstring& outShare, std::wstring& outRest) -> bool {
            std::size_t pos = 0u;
            while (pos < tail.size() && tail[pos] == L'\\') ++pos;
            const std::size_t sep1 = tail.find(L'\\', pos);
            if (sep1 == std::wstring::npos || sep1 == pos) return false;
            outServer = tail.substr(pos, sep1 - pos);
            std::size_t pos2 = sep1 + 1u;
            while (pos2 < tail.size() && tail[pos2] == L'\\') ++pos2;
            const std::size_t sep2 = tail.find(L'\\', pos2);
            if (sep2 == pos2 || pos2 >= tail.size()) return false;
            if (sep2 == std::wstring::npos)
            {
                outShare = tail.substr(pos2);
                outRest.clear();
            }
            else
            {
                outShare = tail.substr(pos2, sep2 - pos2);
                outRest = tail.substr(sep2 + 1u);
            }
            return !outServer.empty() && !outShare.empty();
        };

        if (startsWithUncExt(work))
        {
            std::wstring server, share;
            if (!extractUncParts(work.substr(8u), server, share, body))
            {
                return work;
            }
            prefix = L"\\\\?\\UNC\\" + server + L"\\" + share + L"\\";
        }
        else if (work.rfind(L"\\\\?\\", 0u) == 0u)
        {
            if (work.size() >= 6u && isAsciiLetter(work[4]) && work[5] == L':')
            {
                prefix = L"\\\\?\\" + work.substr(4u, 2u) + L"\\";
                body = (work.size() > 6u) ? work.substr(6u) : std::wstring{};
                isDrivePrefix = true;
            }
            else
            {
                return work;
            }
        }
        else if (work.rfind(L"\\\\", 0u) == 0u)
        {
            std::wstring server, share;
            if (!extractUncParts(work.substr(2u), server, share, body))
            {
                return work;
            }
            prefix = L"\\\\?\\UNC\\" + server + L"\\" + share + L"\\";
        }
        else if (work.size() >= 2u && isAsciiLetter(work[0]) && work[1] == L':')
        {
            prefix = L"\\\\?\\" + work.substr(0u, 2u) + L"\\";
            body = (work.size() > 2u) ? work.substr(2u) : std::wstring{};
            isDrivePrefix = true;
        }
        else
        {
            return work;
        }

        std::vector<std::wstring> segs;
        std::size_t i = 0u;
        while (i < body.size())
        {
            while (i < body.size() && body[i] == L'\\') ++i;
            if (i >= body.size()) break;
            const std::size_t j = body.find(L'\\', i);
            const std::wstring seg = (j == std::wstring::npos)
                ? body.substr(i)
                : body.substr(i, j - i);
            if (seg == L"..")
            {
                if (!segs.empty())
                {
                    segs.pop_back();
                }
            }
            else if (!seg.empty() && seg != L".")
            {
                segs.push_back(seg);
            }
            if (j == std::wstring::npos) break;
            i = j + 1u;
        }

        std::wstring result = prefix;
        for (std::size_t si = 0u; si < segs.size(); ++si)
        {
            if (si > 0u)
            {
                result.push_back(L'\\');
            }
            result += segs[si];
        }
        if (segs.empty() && !isDrivePrefix && result.size() > 1u && result.back() == L'\\')
        {
            result.pop_back();
        }
        return result;
    }

    bool firedodoEnsureDirectoryTreeW(const std::wstring& dirW)
    {
        const std::wstring ext = firedodoToExtendedWin32PathW(dirW);
        if (ext.empty())
        {
            return false;
        }
        std::size_t rootEnd = 0u;
        if (ext.rfind(L"\\\\?\\UNC\\", 0u) == 0u)
        {
            const std::size_t s1 = ext.find(L'\\', 8u);
            const std::size_t s2 = (s1 != std::wstring::npos) ? ext.find(L'\\', s1 + 1u) : std::wstring::npos;
            rootEnd = (s2 != std::wstring::npos) ? (s2 + 1u) : ext.size();
        }
        else if (ext.size() >= 7u && ext.rfind(L"\\\\?\\", 0u) == 0u && ext[5] == L':' && ext[6] == L'\\')
        {
            rootEnd = 7u;
        }

        auto ensureOneDir = [](const std::wstring& p) -> bool {
            if (::CreateDirectoryW(p.c_str(), nullptr))
            {
                return true;
            }
            const DWORD err = ::GetLastError();
            if (err != ERROR_ALREADY_EXISTS)
            {
                return false;
            }
            const DWORD attrs = ::GetFileAttributesW(p.c_str());
            return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0u;
        };

        if (ext.size() <= rootEnd)
        {
            const DWORD attrs = ::GetFileAttributesW(ext.c_str());
            return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0u;
        }

        std::size_t pos = rootEnd;
        while (pos < ext.size())
        {
            const std::size_t slash = ext.find(L'\\', pos);
            if (slash == std::wstring::npos)
            {
                break;
            }
            if (slash > rootEnd)
            {
                if (!ensureOneDir(ext.substr(0u, slash)))
                {
                    return false;
                }
            }
            pos = slash + 1u;
        }
        return ensureOneDir(ext);
    }

    bool firedodoEnsureParentDirectoryTreeW(const std::wstring& filePathW)
    {
        const std::wstring ext = firedodoToExtendedWin32PathW(filePathW);
        if (ext.empty())
        {
            return false;
        }
        const std::size_t slash = ext.find_last_of(L'\\');
        if (slash == std::wstring::npos || slash < 6u)
        {
            return false;
        }
        if (slash <= 6u && ext.size() >= 7u && ext.rfind(L"\\\\?\\", 0u) == 0u && ext[5] == L':')
        {
            return firedodoEnsureDirectoryTreeW(ext.substr(0u, 7u));
        }
        return firedodoEnsureDirectoryTreeW(ext.substr(0u, slash));
    }

    bool firedodoDeleteFileExtendedW(const std::wstring& pathW) noexcept
    {
        try
        {
            const std::wstring ext = firedodoToExtendedWin32PathW(pathW);
            if (ext.empty())
            {
                return false;
            }
            if (::DeleteFileW(ext.c_str()))
            {
                return true;
            }
            if (::GetLastError() == ERROR_ACCESS_DENIED)
            {
                ::SetFileAttributesW(ext.c_str(), FILE_ATTRIBUTE_NORMAL);
                return ::DeleteFileW(ext.c_str()) != FALSE;
            }
            return false;
        }
        catch (...)
        {
            return false;
        }
    }

    bool firedodoAtomicWriteBytesExtendedW(
        const std::wstring& finalPathW,
        const void* hdrData,
        std::size_t hdrBytes,
        const void* bodyData,
        std::size_t bodyBytes,
        std::atomic<U64>& tmpSeq) noexcept
    {
        try
        {
            const std::wstring extFinal = firedodoToExtendedWin32PathW(finalPathW);
            if (extFinal.empty())
            {
                return false;
            }
            const U64 seq = tmpSeq.fetch_add(1u, std::memory_order_relaxed) + 1u;
            wchar_t suffix[64] = {};
            std::swprintf(
                suffix, 64, L".tmp.%lu.%llu",
                static_cast<unsigned long>(::GetCurrentThreadId()),
                static_cast<unsigned long long>(seq));
            const std::wstring tmpPath = extFinal + suffix;

            // Fast path: parent shard directory already exists on >99.9% of writes; avoid walking
            // every ancestor with CreateDirectoryW/GetFileAttributesW unless creation hits PATH_NOT_FOUND.
            HANDLE hFile = ::CreateFileW(
                tmpPath.c_str(),
                GENERIC_WRITE,
                0u,
                nullptr,
                CREATE_ALWAYS,
                FILE_ATTRIBUTE_NORMAL,
                nullptr);
            if (hFile == INVALID_HANDLE_VALUE && ::GetLastError() == ERROR_PATH_NOT_FOUND)
            {
                if (!firedodoEnsureParentDirectoryTreeW(extFinal))
                {
                    return false;
                }
                hFile = ::CreateFileW(
                    tmpPath.c_str(),
                    GENERIC_WRITE,
                    0u,
                    nullptr,
                    CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL,
                    nullptr);
            }
            if (hFile == INVALID_HANDLE_VALUE)
            {
                return false;
            }

            auto writeAll = [&](const void* data, std::size_t totalBytes) noexcept -> bool {
                if (!data || totalBytes == 0u)
                {
                    return true;
                }
                const auto* ptr = static_cast<const std::uint8_t*>(data);
                std::size_t remaining = totalBytes;
                while (remaining > 0u)
                {
                    const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(remaining, 0x04000000u));
                    DWORD written = 0u;
                    if (!::WriteFile(hFile, ptr, chunk, &written, nullptr) || written != chunk)
                    {
                        return false;
                    }
                    ptr += chunk;
                    remaining -= chunk;
                }
                return true;
            };

            const bool writeOk = writeAll(hdrData, hdrBytes) && writeAll(bodyData, bodyBytes);
            ::CloseHandle(hFile);
            if (!writeOk)
            {
                (void)firedodoDeleteFileExtendedW(tmpPath);
                return false;
            }

            if (!::MoveFileExW(tmpPath.c_str(), extFinal.c_str(), MOVEFILE_REPLACE_EXISTING))
            {
                if (::GetLastError() == ERROR_ACCESS_DENIED)
                {
                    ::SetFileAttributesW(extFinal.c_str(), FILE_ATTRIBUTE_NORMAL);
                    if (::MoveFileExW(tmpPath.c_str(), extFinal.c_str(), MOVEFILE_REPLACE_EXISTING))
                    {
                        return true;
                    }
                }
                (void)firedodoDeleteFileExtendedW(tmpPath);
                return false;
            }
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    FiredodoD3D12DiskPsoCache& FiredodoD3D12DiskPsoCache::instance() noexcept
    {
        static FiredodoD3D12DiskPsoCache sCache;
        return sCache;
    }

    bool FiredodoD3D12DiskPsoCache::saveToFile(const std::string& filePath) const
    {
        if (filePath.empty())
        {
            return false;
        }
        try
        {
            const std::wstring pathW = firedodoUtf8ToWidePath(filePath);
            if (pathW.empty())
            {
                return false;
            }
            // Cleared first: what is stored while the file is being written belongs to the next time.
            const auto setDirty = [this](bool dirty) {
                std::lock_guard<std::mutex> lock(mMutex);
                mDirty = dirty;
            };
            setDirty(false);
            bool written = false;
            try
            {
                const std::vector<std::uint8_t> data = serializeToBytes();
                static std::atomic<U64> sPsoSaveTmpSeq{0u};
                written = firedodoAtomicWriteBytesExtendedW(
                    pathW, data.data(), data.size(), nullptr, 0u, sPsoSaveTmpSeq);
            }
            catch (...)
            {
            }
            if (!written) setDirty(true);
            return written;
        }
        catch (...)
        {
            return false;
        }
    }

    bool FiredodoD3D12DiskPsoCache::loadFromFile(const std::string& filePath)
    {
        if (filePath.empty())
        {
            return false;
        }
        try
        {
            const std::wstring pathW = firedodoUtf8ToWidePath(filePath);
            const std::wstring extW = firedodoToExtendedWin32PathW(pathW);
            if (extW.empty())
            {
                return false;
            }

            HANDLE hFile = ::CreateFileW(
                extW.c_str(),
                GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_DELETE,
                nullptr,
                OPEN_EXISTING,
                FILE_FLAG_SEQUENTIAL_SCAN,
                nullptr);
            if (hFile == INVALID_HANDLE_VALUE)
            {
                return false;
            }

            auto rejectCorrupt = [&]() noexcept -> bool {
                (void)firedodoDeleteFileExtendedW(extW);
                LL_WARNS("Firedodo")
                    << "[D3D12PsoDiskCache] stage=corruptRejected path="
                    << filePath << LL_ENDL;
                return false;
            };

            LARGE_INTEGER fileSizeLi{};
            if (!::GetFileSizeEx(hFile, &fileSizeLi) ||
                fileSizeLi.QuadPart < 24LL ||
                fileSizeLi.QuadPart > static_cast<LONGLONG>(kMaxFileBytes))
            {
                ::CloseHandle(hFile);
                return rejectCorrupt();
            }

            const std::size_t totalBytes = static_cast<std::size_t>(fileSizeLi.QuadPart);
            std::vector<std::uint8_t> data(totalBytes);
            std::size_t offset = 0u;
            bool readOk = true;
            while (offset < totalBytes)
            {
                const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(totalBytes - offset, 0x04000000u));
                DWORD bytesRead = 0u;
                if (!::ReadFile(hFile, data.data() + offset, chunk, &bytesRead, nullptr) || bytesRead != chunk)
                {
                    readOk = false;
                    break;
                }
                offset += bytesRead;
            }
            ::CloseHandle(hFile);

            if (!readOk || !deserializeFromBytes(data.data(), data.size()))
            {
                return rejectCorrupt();
            }
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    FiredodoD3D12ShaderCompiler& FiredodoD3D12ShaderCompiler::instance() noexcept
    {
        static FiredodoD3D12ShaderCompiler sCompiler;
        return sCompiler;
    }

    static const CLSID kClsidDxcLibrary = {
        0x6245d6af, 0x66e0, 0x48fd, {0x80, 0xb4, 0x4d, 0x27, 0x17, 0x96, 0x74, 0x8c}};
    static const CLSID kClsidDxcCompiler = {
        0x73e22d93, 0xe6ce, 0x47f3, {0xb5, 0xbf, 0xf0, 0x66, 0x4f, 0x39, 0xc1, 0xb0}};
    static const IID kIidDxcLibrary = {
        0xe5204dc7, 0xd18c, 0x4c3c, {0xbd, 0xfb, 0x85, 0x16, 0x73, 0x98, 0x0f, 0xe7}};
    static const IID kIidDxcCompiler = {
        0x8c210bf3, 0x011f, 0x4422, {0x8d, 0x70, 0x6f, 0x9a, 0xcb, 0x8d, 0xb6, 0x17}};

    struct IDxcBlobMinimal : public IUnknown
    {
        virtual LPVOID STDMETHODCALLTYPE GetBufferPointer(void) = 0;
        virtual SIZE_T STDMETHODCALLTYPE GetBufferSize(void) = 0;
    };

    struct IDxcBlobEncodingMinimal : public IDxcBlobMinimal
    {
        virtual HRESULT STDMETHODCALLTYPE GetEncoding(BOOL* pKnown, UINT32* pCodePage) = 0;
    };

    struct IDxcLibraryMinimal : public IUnknown
    {
        virtual HRESULT STDMETHODCALLTYPE SetMalloc(IMalloc* pMalloc) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateBlobFromBlob(
            IDxcBlobMinimal* pBlob, UINT32 offset, UINT32 length, IDxcBlobMinimal** ppResult) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateBlobFromFile(
            LPCWSTR pFileName, UINT32* pCodePage, IDxcBlobEncodingMinimal** pBlobEncoding) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateBlobWithEncodingFromPinned(
            LPCVOID pText, UINT32 size, UINT32 codePage, IDxcBlobEncodingMinimal** pBlobEncoding) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateBlobWithEncodingOnHeapCopy(
            LPCVOID pText, UINT32 size, UINT32 codePage, IDxcBlobEncodingMinimal** pBlobEncoding) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateBlobWithEncodingOnMalloc(
            LPCVOID pText, IMalloc* pIMalloc, UINT32 size, UINT32 codePage, IDxcBlobEncodingMinimal** pBlobEncoding) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateIncludeHandler(IUnknown** ppResult) = 0;
        virtual HRESULT STDMETHODCALLTYPE CreateStreamFromBlobReadOnly(
            IDxcBlobMinimal* pBlob, IStream** ppStream) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetBlobAsUtf8(
            IDxcBlobMinimal* pBlob, IDxcBlobEncodingMinimal** pBlobEncoding) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetBlobAsUtf16(
            IDxcBlobMinimal* pBlob, IDxcBlobEncodingMinimal** pBlobEncoding) = 0;
    };

    struct IDxcOperationResultMinimal : public IUnknown
    {
        virtual HRESULT STDMETHODCALLTYPE GetStatus(HRESULT* pStatus) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetResult(IDxcBlobMinimal** ppResult) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetErrorBuffer(IDxcBlobEncodingMinimal** ppErrors) = 0;
    };

    struct DxcDefineMinimal
    {
        LPCWSTR Name;
        LPCWSTR Value;
    };

    struct IDxcCompilerMinimal : public IUnknown
    {
        virtual HRESULT STDMETHODCALLTYPE Compile(
            IDxcBlobMinimal* pSource,
            LPCWSTR pSourceName,
            LPCWSTR pEntryPoint,
            LPCWSTR pTargetProfile,
            LPCWSTR* pArguments,
            UINT32 argCount,
            const DxcDefineMinimal* pDefines,
            UINT32 defineCount,
            IUnknown* pIncludeHandler,
            IDxcOperationResultMinimal** ppResult) = 0;
    };

    static std::wstring asciiToWide(const std::string& s)
    {
        std::wstring out;
        out.reserve(s.size());
        for (unsigned char c : s)
        {
            out.push_back(static_cast<wchar_t>(c));
        }
        return out;
    }

    static std::string mapSm66ProfileToSm50Fallback(const std::string& profile)
    {
        if (profile.rfind("vs_6", 0) == 0) return "vs_5_0";
        if (profile.rfind("ps_6", 0) == 0) return "ps_5_0";
        if (profile.rfind("cs_6", 0) == 0) return "cs_5_0";
        return profile;
    }

    FiredodoD3D12ShaderCompiler::FiredodoD3D12ShaderCompiler()
    {
        mDxcModule = LoadLibraryW(L"dxcompiler.dll");
        if (mDxcModule)
        {
            mPfnDxcCreateInstance = reinterpret_cast<PFN_DxcCreateInstance>(
                GetProcAddress(mDxcModule, "DxcCreateInstance"));
        }
        mD3DCompilerModule = LoadLibraryW(L"d3dcompiler_47.dll");
        if (mD3DCompilerModule)
        {
            mPfnD3DCompile = reinterpret_cast<PFN_D3DCompile>(
                GetProcAddress(mD3DCompilerModule, "D3DCompile"));
        }
    }

    bool FiredodoD3D12ShaderCompiler::compileWithDxc(
        const std::string& relativeShaderPath,
        const std::string& entryPoint,
        const std::string& targetProfile,
        const std::string& hlslSource,
        U64 permutationFlags,
        std::vector<std::uint8_t>& outBytecode)
    {
        if (!mPfnDxcCreateInstance || hlslSource.empty() || entryPoint.empty() || targetProfile.empty())
        {
            return false;
        }

        IDxcLibraryMinimal* dxcLib = nullptr;
        if (FAILED(mPfnDxcCreateInstance(kClsidDxcLibrary, kIidDxcLibrary, reinterpret_cast<void**>(&dxcLib))) || !dxcLib)
        {
            return false;
        }

        IDxcCompilerMinimal* dxcCompiler = nullptr;
        if (FAILED(mPfnDxcCreateInstance(kClsidDxcCompiler, kIidDxcCompiler, reinterpret_cast<void**>(&dxcCompiler))) || !dxcCompiler)
        {
            dxcLib->Release();
            return false;
        }

        IDxcBlobEncodingMinimal* srcBlob = nullptr;
        const HRESULT blobHr = dxcLib->CreateBlobWithEncodingFromPinned(
            hlslSource.data(),
            static_cast<UINT32>(hlslSource.size()),
            65001u, // CP_UTF8
            &srcBlob);
        if (FAILED(blobHr) || !srcBlob)
        {
            dxcCompiler->Release();
            dxcLib->Release();
            return false;
        }

        std::vector<DxcDefineMinimal> defines;
        if ((permutationFlags & 1ull) != 0ull) defines.push_back({L"USE_ALPHA_CLIP", L"1"});
        if ((permutationFlags & 2ull) != 0ull) defines.push_back({L"USE_LEGACY_BLINN_PHONG", L"1"});
        if ((permutationFlags & 4ull) != 0ull) defines.push_back({L"BLOOM_DOWNSAMPLE", L"1"});
        if ((permutationFlags & 8ull) != 0ull) defines.push_back({L"AVATAR_HAIR_ANISO", L"1"});
        if ((permutationFlags & 16ull) != 0ull) defines.push_back({L"AVATAR_EYELASH_MASK", L"1"});

        const std::wstring wSourceName = asciiToWide(relativeShaderPath);
        const std::wstring wEntry = asciiToWide(entryPoint);
        const std::wstring wProfile = asciiToWide(targetProfile);
        LPCWSTR args[] = {L"-O3", L"-HV", L"2021"};

        IDxcOperationResultMinimal* opResult = nullptr;
        const HRESULT compHr = dxcCompiler->Compile(
            srcBlob,
            wSourceName.c_str(),
            wEntry.c_str(),
            wProfile.c_str(),
            args,
            3u,
            defines.empty() ? nullptr : defines.data(),
            static_cast<UINT32>(defines.size()),
            nullptr,
            &opResult);

        bool ok = false;
        if (SUCCEEDED(compHr) && opResult)
        {
            HRESULT statusHr = E_FAIL;
            if (SUCCEEDED(opResult->GetStatus(&statusHr)) && SUCCEEDED(statusHr))
            {
                IDxcBlobMinimal* codeBlob = nullptr;
                if (SUCCEEDED(opResult->GetResult(&codeBlob)) && codeBlob)
                {
                    const auto* ptr = static_cast<const std::uint8_t*>(codeBlob->GetBufferPointer());
                    const std::size_t sz = static_cast<std::size_t>(codeBlob->GetBufferSize());
                    if (ptr && sz > 0u)
                    {
                        outBytecode.assign(ptr, ptr + sz);
                        ok = true;
                    }
                    codeBlob->Release();
                }
            }
        }

        if (opResult) opResult->Release();
        srcBlob->Release();
        dxcCompiler->Release();
        dxcLib->Release();
        return ok;
    }

    bool FiredodoD3D12ShaderCompiler::compileOrGetCached(
        const std::string& relativeShaderPath,
        const std::string& entryPoint,
        const std::string& targetProfileSm50,
        const std::string& hlslSource,
        U64 permutationFlags,
        std::vector<std::uint8_t>& outBytecode)
    {
        if (hlslSource.empty() || entryPoint.empty() || targetProfileSm50.empty())
        {
            return false;
        }

        const U64 cacheKey = FiredodoD3D12DiskPsoCache::computeShaderKey(
            relativeShaderPath,
            entryPoint,
            targetProfileSm50,
            permutationFlags,
            hlslSource);

        if (FiredodoD3D12DiskPsoCache::instance().lookup(cacheKey, outBytecode))
        {
            return true;
        }
        if (auto* collector = FiredodoPipelineCollector::active())
        {
            if (collector->takeShader(cacheKey, [=]() {
                    std::vector<std::uint8_t> unused;
                    (void)FiredodoD3D12ShaderCompiler::instance().compileOrGetCached(
                        relativeShaderPath, entryPoint, targetProfileSm50, hlslSource, permutationFlags, unused);
                }, outBytecode))
            {
                return true;
            }
        }

        const bool wantsSm6 =
            targetProfileSm50.find("_6_") != std::string::npos;
        if (wantsSm6 && mPfnDxcCreateInstance)
        {
            if (compileWithDxc(
                    relativeShaderPath,
                    entryPoint,
                    targetProfileSm50,
                    hlslSource,
                    permutationFlags,
                    outBytecode))
            {
                FiredodoD3D12DiskPsoCache::instance().store(
                    cacheKey, outBytecode.data(), outBytecode.size());
                ++mCompiledCount;
                return true;
            }
        }

        if (!mPfnD3DCompile)
        {
            return false;
        }

        const std::string d3dCompileProfile = mapSm66ProfileToSm50Fallback(targetProfileSm50);

        std::vector<D3D_SHADER_MACRO> macros;
        if ((permutationFlags & 1ull) != 0ull)
        {
            macros.push_back({"USE_ALPHA_CLIP", "1"});
        }
        if ((permutationFlags & 2ull) != 0ull)
        {
            macros.push_back({"USE_LEGACY_BLINN_PHONG", "1"});
        }
        if ((permutationFlags & 4ull) != 0ull)
        {
            macros.push_back({"BLOOM_DOWNSAMPLE", "1"});
        }
        if ((permutationFlags & 8ull) != 0ull)
        {
            macros.push_back({"AVATAR_HAIR_ANISO", "1"});
        }
        if ((permutationFlags & 16ull) != 0ull)
        {
            macros.push_back({"AVATAR_EYELASH_MASK", "1"});
        }
        macros.push_back({nullptr, nullptr});

        ID3DBlob* codeBlob = nullptr;
        ID3DBlob* errBlob = nullptr;
        const UINT compileFlags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
        const HRESULT hr = mPfnD3DCompile(
            hlslSource.data(),
            hlslSource.size(),
            relativeShaderPath.c_str(),
            macros.data(),
            nullptr,
            entryPoint.c_str(),
            d3dCompileProfile.c_str(),
            compileFlags,
            0u,
            &codeBlob,
            &errBlob);

        if (errBlob)
        {
#ifdef LL_WARNS
            if (FAILED(hr) && errBlob->GetBufferPointer() && errBlob->GetBufferSize() > 0u)
            {
                const std::string errMsg(
                    static_cast<const char*>(errBlob->GetBufferPointer()),
                    errBlob->GetBufferSize());
                LL_WARNS("Firedodo") << "D3DCompile failed for " << relativeShaderPath
                                     << " (" << entryPoint << " " << d3dCompileProfile << "): "
                                     << errMsg << LL_ENDL;
            }
#endif
            errBlob->Release();
            errBlob = nullptr;
        }

        if (FAILED(hr) || !codeBlob || codeBlob->GetBufferSize() == 0u)
        {
            if (codeBlob) codeBlob->Release();
            return false;
        }

        const auto* bytes = static_cast<const std::uint8_t*>(codeBlob->GetBufferPointer());
        const std::size_t len = codeBlob->GetBufferSize();
        outBytecode.assign(bytes, bytes + len);
        FiredodoD3D12DiskPsoCache::instance().store(cacheKey, bytes, len);
        codeBlob->Release();
        ++mCompiledCount;
        return true;
    }

    std::string resolveDiskPsoCacheFilePath() noexcept
    {
        try
        {
            const char* envPath = std::getenv("FIREDODO_D3D12_PSO_CACHE_PATH");
            if (envPath && envPath[0] != '\0')
            {
                return std::string(envPath);
            }
#ifdef LL_INFOS
            if (gDirUtilp)
            {
                const std::string userCacheDir = gDirUtilp->getExpandedFilename(LL_PATH_CACHE, "");
                if (!userCacheDir.empty())
                {
                    return gDirUtilp->getExpandedFilename(LL_PATH_CACHE, "d3d12_shader_pso_cache.bin");
                }
            }
#endif
            return std::string("d3d12_shader_pso_cache.bin");
        }
        catch (...)
        {
            return {};
        }
    }

    std::string ensureDiskPsoCacheLoadedOnce() noexcept
    {
        try
        {
            const std::string cacheFilePath = resolveDiskPsoCacheFilePath();
            if (cacheFilePath.empty())
            {
                return {};
            }
            static std::mutex sCacheLoadMutex;
            static std::string sLoadedCachePath;
            std::lock_guard<std::mutex> lock(sCacheLoadMutex);
            if (sLoadedCachePath != cacheFilePath)
            {
                sLoadedCachePath = cacheFilePath;
                (void)FiredodoD3D12DiskPsoCache::instance().loadFromFile(cacheFilePath);
            }
            return cacheFilePath;
        }
        catch (...)
        {
            return {};
        }
    }

    struct FiredodoDriverPsoLibHeader
    {
        static constexpr U64 kMagic = 0x31424C5044323144ull; // "D12DPLB1"
        static constexpr U32 kVersion = 3u; // v3: other names for the pipelines (v2: stable driverVersion + PCI IDs, replaces volatile per-reboot LUID)

        U64 magic = kMagic;
        U32 version = kVersion;
        U32 headerBytes = sizeof(FiredodoDriverPsoLibHeader);
        U32 driverVersionHigh = 0u;
        U32 driverVersionLow = 0u;
        U32 deviceId = 0u;
        U32 vendorId = 0u;
        U64 shaderCacheFingerprint = 0u;
        U64 payloadBytes = 0u;
    };
    static_assert(std::is_trivially_copyable_v<FiredodoDriverPsoLibHeader>,
                  "FiredodoDriverPsoLibHeader must be trivially copyable");
    static_assert(sizeof(FiredodoDriverPsoLibHeader) == 48u,
                  "FiredodoDriverPsoLibHeader must be 48 bytes");

    class FiredodoD3D12DriverPsoLibrary
    {
    public:
        static constexpr U64 kManifestMagic = 0x4D4E504C32314446ull; // "FD12LPMN"
        static constexpr std::size_t kMaxLibraryFileBytes = 256u * 1024u * 1024u;

        static FiredodoD3D12DriverPsoLibrary& instance() noexcept
        {
            static FiredodoD3D12DriverPsoLibrary* sInst = new FiredodoD3D12DriverPsoLibrary();
            return *sInst;
        }

        static bool isDisabledByEnv() noexcept
        {
            const char* envVal = std::getenv("FIREDODO_D3D12_DRIVER_PSO_LIB");
            return envVal &&
                (std::strcmp(envVal, "0") == 0 ||
                 std::strcmp(envVal, "off") == 0 ||
                 std::strcmp(envVal, "OFF") == 0 ||
                 std::strcmp(envVal, "false") == 0 ||
                 std::strcmp(envVal, "FALSE") == 0);
        }

        static std::string resolveFilePath() noexcept
        {
            try
            {
                const char* envPath = std::getenv("FIREDODO_D3D12_PSO_CACHE_PATH");
                if (envPath && envPath[0] != '\0')
                {
                    return std::string(envPath) + ".driver_lib.bin";
                }
#ifdef LL_INFOS
                if (gDirUtilp)
                {
                    const std::string userCacheDir = gDirUtilp->getExpandedFilename(LL_PATH_CACHE, "");
                    if (!userCacheDir.empty())
                    {
                        return gDirUtilp->getExpandedFilename(LL_PATH_CACHE, "d3d12_driver_pso_library.bin");
                    }
                }
#endif
                return std::filesystem::absolute(
                    std::filesystem::path("d3d12_driver_pso_library.bin")).string();
            }
            catch (...)
            {
                return {};
            }
        }

        static U64 computeShaderCacheFingerprint(bool dxcAvailable) noexcept
        {
            U64 h = 0xCBF29CE484222325ull;
            auto mix64 = [&h](U64 v) noexcept {
                h ^= v + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u);
            };
            mix64(FiredodoD3D12DiskPsoCache::kCacheMagic);
            mix64(FiredodoD3D12DiskPsoCache::kCacheVersion);
            mix64(dxcAvailable ? 1ull : 0ull);
            mix64(static_cast<U64>(sizeof(D3D12_GRAPHICS_PIPELINE_STATE_DESC)));
            mix64(static_cast<U64>(sizeof(D3D12_COMPUTE_PIPELINE_STATE_DESC)));
#ifdef FIREDODO_VIEWER_HEADER_ABI_ID
            mix64(static_cast<U64>(FIREDODO_VIEWER_HEADER_ABI_ID));
#endif
            return (h == 0u) ? 1ull : h;
        }

        static bool validateHeader(
            const FiredodoDriverPsoLibHeader& hdr,
            U32 driverVerHigh,
            U32 driverVerLow,
            U32 deviceId,
            U32 vendorId,
            U64 fingerprint,
            std::size_t fileBytes,
            const char*& outReason) noexcept
        {
            if (hdr.magic != FiredodoDriverPsoLibHeader::kMagic)
            {
                outReason = "bad_magic";
                return false;
            }
            if (hdr.version != FiredodoDriverPsoLibHeader::kVersion)
            {
                outReason = "bad_version";
                return false;
            }
            if (hdr.headerBytes != sizeof(FiredodoDriverPsoLibHeader))
            {
                outReason = "bad_header_bytes";
                return false;
            }
            if (hdr.driverVersionHigh != driverVerHigh || hdr.driverVersionLow != driverVerLow)
            {
                outReason = "driver_version_mismatch";
                return false;
            }
            if (hdr.vendorId != vendorId || hdr.deviceId != deviceId)
            {
                outReason = "adapter_pci_mismatch";
                return false;
            }
            if (hdr.shaderCacheFingerprint != fingerprint)
            {
                outReason = "shader_fingerprint_mismatch";
                return false;
            }
            if (hdr.payloadBytes > kMaxLibraryFileBytes ||
                fileBytes < sizeof(FiredodoDriverPsoLibHeader) ||
                hdr.payloadBytes > (fileBytes - sizeof(FiredodoDriverPsoLibHeader)))
            {
                outReason = "truncated_or_oversized_payload";
                return false;
            }
            outReason = "ok";
            return true;
        }

        static U64 hashShaderBytecode(U64 h, const D3D12_SHADER_BYTECODE& bc) noexcept
        {
            auto mix64 = [&h](U64 v) noexcept {
                h ^= v + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u);
            };
            mix64(static_cast<U64>(bc.BytecodeLength));
            if (bc.pShaderBytecode && bc.BytecodeLength > 0u)
            {
                h = XXH3_64bits_withSeed(bc.pShaderBytecode, bc.BytecodeLength, h); // 18 MB each time all pipelines are asked for
            }
            return h;
        }

        static U64 hashRawPodBytes(U64 h, const void* ptr, std::size_t len) noexcept
        {
            const auto* bytes = static_cast<const std::uint8_t*>(ptr);
            for (std::size_t i = 0u; i < len; ++i)
            {
                h ^= static_cast<U64>(bytes[i]);
                h *= 0x100000001B3ull;
            }
            return h;
        }

        static U64 hashGraphicsDesc(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc) noexcept
        {
            U64 h = 0xCBF29CE484222325ull;
            h = hashShaderBytecode(h, desc.VS);
            h = hashShaderBytecode(h, desc.PS);
            h = hashShaderBytecode(h, desc.DS);
            h = hashShaderBytecode(h, desc.HS);
            h = hashShaderBytecode(h, desc.GS);
            h = hashRawPodBytes(h, &desc.BlendState, sizeof(desc.BlendState));
            h = hashRawPodBytes(h, &desc.SampleMask, sizeof(desc.SampleMask));
            h = hashRawPodBytes(h, &desc.RasterizerState, sizeof(desc.RasterizerState));
            h = hashRawPodBytes(h, &desc.DepthStencilState, sizeof(desc.DepthStencilState));
            h = hashRawPodBytes(h, &desc.InputLayout.NumElements, sizeof(desc.InputLayout.NumElements));
            if (desc.InputLayout.pInputElementDescs && desc.InputLayout.NumElements > 0u)
            {
                for (UINT i = 0u; i < desc.InputLayout.NumElements; ++i)
                {
                    const auto& elem = desc.InputLayout.pInputElementDescs[i];
                    if (elem.SemanticName)
                    {
                        h = hashRawPodBytes(h, elem.SemanticName, std::strlen(elem.SemanticName) + 1u);
                    }
                    h = hashRawPodBytes(h, &elem.SemanticIndex, sizeof(elem.SemanticIndex));
                    h = hashRawPodBytes(h, &elem.Format, sizeof(elem.Format));
                    h = hashRawPodBytes(h, &elem.InputSlot, sizeof(elem.InputSlot));
                    h = hashRawPodBytes(h, &elem.AlignedByteOffset, sizeof(elem.AlignedByteOffset));
                    h = hashRawPodBytes(h, &elem.InputSlotClass, sizeof(elem.InputSlotClass));
                    h = hashRawPodBytes(h, &elem.InstanceDataStepRate, sizeof(elem.InstanceDataStepRate));
                }
            }
            h = hashRawPodBytes(h, &desc.IBStripCutValue, sizeof(desc.IBStripCutValue));
            h = hashRawPodBytes(h, &desc.PrimitiveTopologyType, sizeof(desc.PrimitiveTopologyType));
            h = hashRawPodBytes(h, &desc.NumRenderTargets, sizeof(desc.NumRenderTargets));
            h = hashRawPodBytes(h, desc.RTVFormats, sizeof(desc.RTVFormats));
            h = hashRawPodBytes(h, &desc.DSVFormat, sizeof(desc.DSVFormat));
            h = hashRawPodBytes(h, &desc.SampleDesc, sizeof(desc.SampleDesc));
            h = hashRawPodBytes(h, &desc.NodeMask, sizeof(desc.NodeMask));
            h = hashRawPodBytes(h, &desc.Flags, sizeof(desc.Flags));
            return (h == 0u) ? 1ull : h;
        }

        static U64 hashComputeDesc(const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc) noexcept
        {
            U64 h = 0xCBF29CE484222325ull;
            h = hashShaderBytecode(h, desc.CS);
            h = hashRawPodBytes(h, &desc.NodeMask, sizeof(desc.NodeMask));
            h = hashRawPodBytes(h, &desc.Flags, sizeof(desc.Flags));
            return (h == 0u) ? 1ull : h;
        }

        static std::wstring makeQualifiedName(const wchar_t* baseName, U64 descHash)
        {
            const wchar_t* safeBase = (baseName && baseName[0] != L'\0') ? baseName : L"pso";
            wchar_t suffix[24] = {};
            std::swprintf(suffix, 24, L"_%016llx", static_cast<unsigned long long>(descHash));
            std::wstring out(safeBase);
            out += suffix;
            return out;
        }

        // What the library calls it, together with the root signature it was made for.
        static U64 keyOf(const wchar_t* name, U64 descHash, const ID3D12RootSignature* rootSignature) noexcept
        {
            U64 h = descHash;
            for (const wchar_t* c = name; c && *c; ++c)
            {
                h = hashRawPodBytes(h, c, sizeof(*c));
            }
            return hashRawPodBytes(h, &rootSignature, sizeof(rootSignature));
        }
        static U64 keyOf(const wchar_t* name, const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc) noexcept
        {
            return keyOf(name, hashGraphicsDesc(desc), desc.pRootSignature);
        }
        static U64 keyOf(const wchar_t* name, const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc) noexcept
        {
            return keyOf(name, hashComputeDesc(desc), desc.pRootSignature);
        }

        HRESULT loadOrCreateGraphicsPso(
            ID3D12Device* dev,
            const wchar_t* name,
            const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc,
            ID3D12PipelineState** outPso) noexcept
        {
            if (!dev || !outPso) return E_INVALIDARG;
            *outPso = nullptr;
            auto createTimed = [&]() noexcept -> HRESULT {
                const auto t0 = std::chrono::steady_clock::now();
                const HRESULT hr = dev->CreateGraphicsPipelineState(
                    &desc, __uuidof(ID3D12PipelineState), reinterpret_cast<void**>(outPso));
                const U64 elapsedUs = static_cast<U64>(
                    std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now() - t0).count());
                recordCompileTimingUs(elapsedUs, SUCCEEDED(hr) && *outPso != nullptr);
                return hr;
            };
            if (isDisabledByEnv())
            {
                return createTimed();
            }

            std::wstring qualifiedName;
            try
            {
                qualifiedName = makeQualifiedName(name, hashGraphicsDesc(desc));
            }
            catch (...)
            {
                return createTimed();
            }

            {
                std::lock_guard<std::mutex> lock(mMutex);
                ensureInitializedForDeviceLocked(dev);
                if (mLibrary && (!mDebugLayerActive || mKnownNames.find(qualifiedName) != mKnownNames.end()))
                {
                    const HRESULT loadHr = mLibrary->LoadGraphicsPipeline(
                        qualifiedName.c_str(),
                        &desc,
                        __uuidof(ID3D12PipelineState),
                        reinterpret_cast<void**>(outPso));
                    if (SUCCEEDED(loadHr) && *outPso)
                    {
                        mHits.fetch_add(1u, std::memory_order_relaxed);
                        return S_OK;
                    }
                    mKnownNames.erase(qualifiedName);
                    *outPso = nullptr;
                }
            }

            const HRESULT createHr = createTimed();
            if (FAILED(createHr) || !*outPso)
            {
                return FAILED(createHr) ? createHr : E_FAIL;
            }

            storeCreatedPipeline(dev, qualifiedName, *outPso);
            return S_OK;
        }

        HRESULT loadOrCreateComputePso(
            ID3D12Device* dev,
            const wchar_t* name,
            const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc,
            ID3D12PipelineState** outPso) noexcept
        {
            if (!dev || !outPso) return E_INVALIDARG;
            *outPso = nullptr;
            auto createTimed = [&]() noexcept -> HRESULT {
                const auto t0 = std::chrono::steady_clock::now();
                const HRESULT hr = dev->CreateComputePipelineState(
                    &desc, __uuidof(ID3D12PipelineState), reinterpret_cast<void**>(outPso));
                const U64 elapsedUs = static_cast<U64>(
                    std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now() - t0).count());
                recordCompileTimingUs(elapsedUs, SUCCEEDED(hr) && *outPso != nullptr);
                return hr;
            };
            if (isDisabledByEnv())
            {
                return createTimed();
            }

            std::wstring qualifiedName;
            try
            {
                qualifiedName = makeQualifiedName(name, hashComputeDesc(desc));
            }
            catch (...)
            {
                return createTimed();
            }

            {
                std::lock_guard<std::mutex> lock(mMutex);
                ensureInitializedForDeviceLocked(dev);
                if (mLibrary && (!mDebugLayerActive || mKnownNames.find(qualifiedName) != mKnownNames.end()))
                {
                    const HRESULT loadHr = mLibrary->LoadComputePipeline(
                        qualifiedName.c_str(),
                        &desc,
                        __uuidof(ID3D12PipelineState),
                        reinterpret_cast<void**>(outPso));
                    if (SUCCEEDED(loadHr) && *outPso)
                    {
                        mHits.fetch_add(1u, std::memory_order_relaxed);
                        return S_OK;
                    }
                    mKnownNames.erase(qualifiedName);
                    *outPso = nullptr;
                }
            }

            const HRESULT createHr = createTimed();
            if (FAILED(createHr) || !*outPso)
            {
                return FAILED(createHr) ? createHr : E_FAIL;
            }

            storeCreatedPipeline(dev, qualifiedName, *outPso);
            return S_OK;
        }

        FiredodoDriverPsoTelemetrySnapshot snapshotTelemetry() const noexcept
        {
            FiredodoDriverPsoTelemetrySnapshot out{};
            out.cacheHits = mHits.load(std::memory_order_relaxed);
            out.compilesTotal = mCompilesTotal.load(std::memory_order_relaxed);
            out.compileFailed = mCompileFailed.load(std::memory_order_relaxed);
            out.compileTotalUs = mCompileTotalUs.load(std::memory_order_relaxed);
            out.compileMaxUs = mCompileMaxUs.load(std::memory_order_relaxed);
            out.parallelBatches = mParallelBatches.load(std::memory_order_relaxed);
            out.parallelJobs = mParallelJobs.load(std::memory_order_relaxed);
            out.parallelWallUs = mParallelWallUs.load(std::memory_order_relaxed);
            out.parallelMaxWorkers = mParallelMaxWorkers.load(std::memory_order_relaxed);
            return out;
        }

        void recordParallelBatchStats(
            std::size_t jobCount,
            std::size_t workerCount,
            U64 wallUs) noexcept
        {
            mParallelBatches.fetch_add(1u, std::memory_order_relaxed);
            mParallelJobs.fetch_add(static_cast<U64>(jobCount), std::memory_order_relaxed);
            mParallelWallUs.fetch_add(wallUs, std::memory_order_relaxed);
            const U32 w32 = static_cast<U32>(workerCount);
            U32 prevW = mParallelMaxWorkers.load(std::memory_order_relaxed);
            while (w32 > prevW &&
                   !mParallelMaxWorkers.compare_exchange_weak(
                       prevW, w32, std::memory_order_relaxed, std::memory_order_relaxed))
            {
            }
        }

        bool isDirty() const noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            return mDirty;
        }

        bool saveIfDirty() noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            return saveLocked();
        }

        void shutdown() noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            (void)saveLocked();
            releaseLibraryLocked();
            mDevice = nullptr;
            mInitAttemptedForDevice = false;
            mFilePath.clear();
        }

    private:
        FiredodoD3D12DriverPsoLibrary() = default;

        static void queryAdapterInfo(
            ID3D12Device* dev,
            U32& outDriverVerHigh,
            U32& outDriverVerLow,
            U32& outVendorId,
            U32& outDeviceId) noexcept
        {
            outDriverVerHigh = 0u;
            outDriverVerLow = 0u;
            outVendorId = 0u;
            outDeviceId = 0u;
            if (!dev) return;
            const LUID luid = dev->GetAdapterLuid();
            Microsoft::WRL::ComPtr<IDXGIFactory4> dxgiFactory;
            if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&dxgiFactory))) && dxgiFactory)
            {
                Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter1;
                if (SUCCEEDED(dxgiFactory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter1))) && adapter1)
                {
                    DXGI_ADAPTER_DESC1 desc1{};
                    if (SUCCEEDED(adapter1->GetDesc1(&desc1)))
                    {
                        outVendorId = static_cast<U32>(desc1.VendorId);
                        outDeviceId = static_cast<U32>(desc1.DeviceId);
                        // Mix SubSysId and Revision into driverVersionHigh fallback if UMD query fails.
                        LARGE_INTEGER umdVer{};
                        if (SUCCEEDED(adapter1->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umdVer)) && umdVer.QuadPart != 0)
                        {
                            outDriverVerHigh = static_cast<U32>(umdVer.HighPart);
                            outDriverVerLow = static_cast<U32>(umdVer.LowPart);
                        }
                        else
                        {
                            outDriverVerHigh = static_cast<U32>(desc1.SubSysId);
                            outDriverVerLow = static_cast<U32>(desc1.Revision);
                        }
                    }
                }
            }
        }

        void releaseLibraryLocked() noexcept
        {
            if (mLibrary)
            {
                mLibrary->Release();
                mLibrary = nullptr;
            }
            mBackingBlob.clear();
            mBackingBlob.shrink_to_fit();
            mKnownNames.clear();
            mDirty = false;
            mStoredSinceLastSave = 0u;
            mDebugLayerActive = false;
        }

        bool parseTrailingManifestLocked(const std::uint8_t* ptr, std::size_t bytes) noexcept
        {
            try
            {
                if (!ptr || bytes < sizeof(U64) + sizeof(U32))
                {
                    return false;
                }
                U64 magic = 0u;
                std::memcpy(&magic, ptr, sizeof(magic));
                if (magic != kManifestMagic)
                {
                    return false;
                }
                U32 count = 0u;
                std::memcpy(&count, ptr + sizeof(magic), sizeof(count));
                if (count > 65536u)
                {
                    return false;
                }
                std::size_t off = sizeof(magic) + sizeof(count);
                std::unordered_set<std::wstring> parsed;
                parsed.reserve(count);
                for (U32 i = 0u; i < count; ++i)
                {
                    if (off + sizeof(U32) > bytes)
                    {
                        return false;
                    }
                    U32 charCount = 0u;
                    std::memcpy(&charCount, ptr + off, sizeof(charCount));
                    off += sizeof(charCount);
                    if (charCount == 0u || charCount > 1024u)
                    {
                        return false;
                    }
                    const std::size_t byteLen = static_cast<std::size_t>(charCount) * sizeof(U16);
                    if (off + byteLen > bytes)
                    {
                        return false;
                    }
                    std::wstring name(charCount, L'\0');
                    for (U32 ci = 0u; ci < charCount; ++ci)
                    {
                        U16 ch = 0u;
                        std::memcpy(&ch, ptr + off + static_cast<std::size_t>(ci) * sizeof(U16), sizeof(U16));
                        name[ci] = static_cast<wchar_t>(ch);
                    }
                    off += byteLen;
                    parsed.insert(std::move(name));
                }
                if (off != bytes)
                {
                    return false;
                }
                mKnownNames = std::move(parsed);
                return true;
            }
            catch (...)
            {
                return false;
            }
        }

        void ensureInitializedForDeviceLocked(ID3D12Device* dev) noexcept
        {
            if (!dev) return;
            if (mDevice == dev && mInitAttemptedForDevice)
            {
                return;
            }
            if (mDevice != dev)
            {
                (void)saveLocked();
                releaseLibraryLocked();
                mDevice = dev;
                mInitAttemptedForDevice = false;
            }
            mInitAttemptedForDevice = true;

            Microsoft::WRL::ComPtr<ID3D12Device1> device1;
            if (FAILED(dev->QueryInterface(IID_PPV_ARGS(&device1))) || !device1)
            {
                LL_INFOS("Firedodo") << "[D3D12DriverPsoLib] stage=unavailable reason=no_ID3D12Device1" << LL_ENDL;
                return;
            }

            {
                Microsoft::WRL::ComPtr<ID3D12InfoQueue> infoQueue;
                if (SUCCEEDED(dev->QueryInterface(IID_PPV_ARGS(&infoQueue))) && infoQueue)
                {
                    mDebugLayerActive = true;
                }
            }

            queryAdapterInfo(dev, mDriverVersionHigh, mDriverVersionLow, mVendorId, mDeviceId);
            mShaderCacheFingerprint = computeShaderCacheFingerprint(
                FiredodoD3D12ShaderCompiler::instance().isDxcAvailable());
            mFilePath = resolveFilePath();

            auto createEmptyLibrary = [&](const char* reason) noexcept {
                releaseLibraryLocked();
                {
                    Microsoft::WRL::ComPtr<ID3D12InfoQueue> infoQueue;
                    if (SUCCEEDED(dev->QueryInterface(IID_PPV_ARGS(&infoQueue))) && infoQueue)
                    {
                        mDebugLayerActive = true;
                    }
                }
                ID3D12PipelineLibrary1* emptyLib = nullptr;
                const HRESULT emptyHr = device1->CreatePipelineLibrary(nullptr, 0u, IID_PPV_ARGS(&emptyLib));
                if (SUCCEEDED(emptyHr) && emptyLib)
                {
                    mLibrary = emptyLib;
                    LL_INFOS("Firedodo") << "[D3D12DriverPsoLib] stage=recreateEmpty reason=" << reason
                                         << " debugLayer=" << (mDebugLayerActive ? 1 : 0)
                                         << " path=" << (mFilePath.empty() ? "<none>" : mFilePath) << LL_ENDL;
                }
                else
                {
                    LL_INFOS("Firedodo") << "[D3D12DriverPsoLib] stage=emptyCreateFailed reason=" << reason
                                         << " hr=0x" << std::hex << emptyHr << std::dec << LL_ENDL;
                }
            };

            if (mFilePath.empty())
            {
                createEmptyLibrary("empty_path");
                return;
            }

            try
            {
                const std::wstring pathW = firedodoUtf8ToWidePath(mFilePath);
                const std::wstring extW = firedodoToExtendedWin32PathW(pathW);
                if (extW.empty())
                {
                    createEmptyLibrary("bad_path");
                    return;
                }
                HANDLE hFile = ::CreateFileW(
                    extW.c_str(),
                    GENERIC_READ,
                    FILE_SHARE_READ | FILE_SHARE_DELETE,
                    nullptr,
                    OPEN_EXISTING,
                    FILE_FLAG_SEQUENTIAL_SCAN,
                    nullptr);
                if (hFile == INVALID_HANDLE_VALUE)
                {
                    createEmptyLibrary("no_existing_file");
                    return;
                }

                LARGE_INTEGER fileSizeLi{};
                if (!::GetFileSizeEx(hFile, &fileSizeLi) ||
                    fileSizeLi.QuadPart < static_cast<LONGLONG>(sizeof(FiredodoDriverPsoLibHeader)) ||
                    fileSizeLi.QuadPart > static_cast<LONGLONG>(kMaxLibraryFileBytes))
                {
                    ::CloseHandle(hFile);
                    (void)firedodoDeleteFileExtendedW(extW);
                    createEmptyLibrary("bad_file_size");
                    return;
                }

                const std::size_t totalBytes = static_cast<std::size_t>(fileSizeLi.QuadPart);
                std::vector<std::uint8_t> data(totalBytes);
                std::size_t offset = 0u;
                bool readOk = true;
                while (offset < totalBytes)
                {
                    const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(totalBytes - offset, 0x04000000u));
                    DWORD bytesRead = 0u;
                    if (!::ReadFile(hFile, data.data() + offset, chunk, &bytesRead, nullptr) || bytesRead != chunk)
                    {
                        readOk = false;
                        break;
                    }
                    offset += bytesRead;
                }
                ::CloseHandle(hFile);

                if (!readOk || data.size() < sizeof(FiredodoDriverPsoLibHeader))
                {
                    (void)firedodoDeleteFileExtendedW(extW);
                    createEmptyLibrary("read_failed");
                    return;
                }

                FiredodoDriverPsoLibHeader hdr{};
                std::memcpy(&hdr, data.data(), sizeof(hdr));
                const char* mismatchReason = "unknown";
                if (!validateHeader(
                        hdr,
                        mDriverVersionHigh,
                        mDriverVersionLow,
                        mDeviceId,
                        mVendorId,
                        mShaderCacheFingerprint,
                        data.size(),
                        mismatchReason))
                {
                    (void)firedodoDeleteFileExtendedW(extW);
                    createEmptyLibrary(mismatchReason);
                    return;
                }

                if (hdr.payloadBytes == 0u)
                {
                    createEmptyLibrary("empty_payload");
                    return;
                }

                const std::size_t manifestOffset =
                    sizeof(FiredodoDriverPsoLibHeader) + static_cast<std::size_t>(hdr.payloadBytes);
                const std::size_t trailingBytes = data.size() - manifestOffset;
                const bool hasValidManifest = (trailingBytes > 0u) &&
                    parseTrailingManifestLocked(data.data() + manifestOffset, trailingBytes);
                if (mDebugLayerActive && !hasValidManifest)
                {
                    createEmptyLibrary("missing_manifest_under_debug_layer");
                    return;
                }

                mBackingBlob = std::move(data);
                ID3D12PipelineLibrary1* loadedLib = nullptr;
                const HRESULT libHr = device1->CreatePipelineLibrary(
                    mBackingBlob.data() + sizeof(FiredodoDriverPsoLibHeader),
                    static_cast<SIZE_T>(hdr.payloadBytes),
                    IID_PPV_ARGS(&loadedLib));
                if (FAILED(libHr) || !loadedLib)
                {
                    const char* reason = "create_library_failed";
                    if (libHr == D3D12_ERROR_DRIVER_VERSION_MISMATCH)
                    {
                        reason = "driver_version_mismatch";
                    }
                    else if (libHr == D3D12_ERROR_ADAPTER_NOT_FOUND)
                    {
                        reason = "adapter_not_found";
                    }
                    else if (libHr == E_INVALIDARG)
                    {
                        reason = "invalid_library_blob";
                    }
                    LL_INFOS("Firedodo") << "[D3D12DriverPsoLib] stage=loadRejected hr=0x"
                                         << std::hex << libHr << std::dec
                                         << " reason=" << reason << LL_ENDL;
                    (void)firedodoDeleteFileExtendedW(extW);
                    createEmptyLibrary(reason);
                    return;
                }

                mLibrary = loadedLib;
                LL_INFOS("Firedodo") << "[D3D12DriverPsoLib] stage=loaded payloadBytes=" << hdr.payloadBytes
                                     << " knownNames=" << mKnownNames.size()
                                     << " debugLayer=" << (mDebugLayerActive ? 1 : 0)
                                     << " path=" << mFilePath << LL_ENDL;
            }
            catch (...)
            {
                createEmptyLibrary("exception");
            }
        }

        void storeCreatedPipeline(
            ID3D12Device* dev,
            const std::wstring& qualifiedName,
            ID3D12PipelineState* pso) noexcept
        {
            if (!dev || !pso) return;
            std::lock_guard<std::mutex> lock(mMutex);
            if (mDevice != dev || !mLibrary)
            {
                return;
            }
            if (mKnownNames.find(qualifiedName) != mKnownNames.end())
            {
                return;
            }
            const HRESULT storeHr = mLibrary->StorePipeline(qualifiedName.c_str(), pso);
            if (SUCCEEDED(storeHr))
            {
                try
                {
                    mKnownNames.insert(qualifiedName);
                }
                catch (...)
                {
                }
                mDirty = true;
                ++mStoredSinceLastSave;
                mMisses.fetch_add(1u, std::memory_order_relaxed);
                return;
            }
            bool isDup = (storeHr == E_INVALIDARG || storeHr == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS));
#ifdef D3D12_ERROR_ALREADY_EXISTS
            if (storeHr == D3D12_ERROR_ALREADY_EXISTS) isDup = true;
#endif
            if (isDup)
            {
                try
                {
                    mKnownNames.insert(qualifiedName);
                }
                catch (...)
                {
                }
            }
        }

        bool saveLocked() noexcept
        {
            if (!mLibrary || !mDirty || mFilePath.empty())
            {
                return false;
            }
            try
            {
                const SIZE_T libSize = mLibrary->GetSerializedSize();
                if (libSize == 0u || libSize > kMaxLibraryFileBytes)
                {
                    return false;
                }

                std::size_t manifestBytes = sizeof(U64) + sizeof(U32);
                std::vector<const std::wstring*> namesToWrite;
                namesToWrite.reserve(mKnownNames.size());
                for (const auto& nm : mKnownNames)
                {
                    if (!nm.empty() && nm.size() <= 1024u)
                    {
                        namesToWrite.push_back(&nm);
                        manifestBytes += sizeof(U32) + nm.size() * sizeof(U16);
                    }
                }

                std::vector<std::uint8_t> outBuf(
                    sizeof(FiredodoDriverPsoLibHeader) + static_cast<std::size_t>(libSize) + manifestBytes);
                const HRESULT serHr = mLibrary->Serialize(
                    outBuf.data() + sizeof(FiredodoDriverPsoLibHeader), libSize);
                if (FAILED(serHr))
                {
                    LL_INFOS("Firedodo") << "[D3D12DriverPsoLib] stage=serializeFailed hr=0x"
                                         << std::hex << serHr << std::dec << LL_ENDL;
                    return false;
                }

                FiredodoDriverPsoLibHeader hdr{};
                hdr.driverVersionHigh = mDriverVersionHigh;
                hdr.driverVersionLow = mDriverVersionLow;
                hdr.deviceId = mDeviceId;
                hdr.vendorId = mVendorId;
                hdr.shaderCacheFingerprint = mShaderCacheFingerprint;
                hdr.payloadBytes = static_cast<U64>(libSize);
                std::memcpy(outBuf.data(), &hdr, sizeof(hdr));

                std::size_t mOff = sizeof(FiredodoDriverPsoLibHeader) + static_cast<std::size_t>(libSize);
                const U64 manMagic = kManifestMagic;
                const U32 manCount = static_cast<U32>(namesToWrite.size());
                std::memcpy(outBuf.data() + mOff, &manMagic, sizeof(manMagic));
                mOff += sizeof(manMagic);
                std::memcpy(outBuf.data() + mOff, &manCount, sizeof(manCount));
                mOff += sizeof(manCount);
                for (const std::wstring* nm : namesToWrite)
                {
                    const U32 charCount = static_cast<U32>(nm->size());
                    std::memcpy(outBuf.data() + mOff, &charCount, sizeof(charCount));
                    mOff += sizeof(charCount);
                    for (wchar_t ch : *nm)
                    {
                        const U16 u16 = static_cast<U16>(ch);
                        std::memcpy(outBuf.data() + mOff, &u16, sizeof(u16));
                        mOff += sizeof(u16);
                    }
                }

                const std::wstring pathW = firedodoUtf8ToWidePath(mFilePath);
                if (pathW.empty())
                {
                    return false;
                }
                if (!firedodoAtomicWriteBytesExtendedW(
                        pathW, outBuf.data(), outBuf.size(), nullptr, 0u, mTmpSeq))
                {
                    return false;
                }
                mDirty = false;
                mStoredSinceLastSave = 0u;
                LL_INFOS("Firedodo") << "[D3D12DriverPsoLib] stage=saved payloadBytes=" << libSize
                                     << " knownNames=" << manCount
                                     << " hits=" << mHits.load(std::memory_order_relaxed)
                                     << " misses=" << mMisses.load(std::memory_order_relaxed)
                                     << " path=" << mFilePath << LL_ENDL;
                return true;
            }
            catch (...)
            {
                return false;
            }
        }

        void recordCompileTimingUs(U64 elapsedUs, bool succeeded) noexcept
        {
            mCompilesTotal.fetch_add(1u, std::memory_order_relaxed);
            if (!succeeded)
            {
                mCompileFailed.fetch_add(1u, std::memory_order_relaxed);
            }
            mCompileTotalUs.fetch_add(elapsedUs, std::memory_order_relaxed);
            U64 prevMax = mCompileMaxUs.load(std::memory_order_relaxed);
            while (elapsedUs > prevMax &&
                   !mCompileMaxUs.compare_exchange_weak(
                       prevMax, elapsedUs, std::memory_order_relaxed, std::memory_order_relaxed))
            {
            }
        }

        mutable std::mutex mMutex;
        ID3D12Device* mDevice = nullptr;
        std::vector<std::uint8_t> mBackingBlob;
        ID3D12PipelineLibrary1* mLibrary = nullptr;
        bool mInitAttemptedForDevice = false;
        bool mDebugLayerActive = false;
        bool mDirty = false;
        std::size_t mStoredSinceLastSave = 0u;
        std::string mFilePath;
        U32 mDriverVersionHigh = 0u;
        U32 mDriverVersionLow = 0u;
        U32 mVendorId = 0u;
        U32 mDeviceId = 0u;
        U64 mShaderCacheFingerprint = 0u;
        std::unordered_set<std::wstring> mKnownNames;
        std::atomic<U64> mHits{0u};
        std::atomic<U64> mMisses{0u};
        std::atomic<U64> mCompilesTotal{0u};
        std::atomic<U64> mCompileFailed{0u};
        std::atomic<U64> mCompileTotalUs{0u};
        std::atomic<U64> mCompileMaxUs{0u};
        std::atomic<U64> mParallelBatches{0u};
        std::atomic<U64> mParallelJobs{0u};
        std::atomic<U64> mParallelWallUs{0u};
        std::atomic<U32> mParallelMaxWorkers{0u};
        std::atomic<U64> mTmpSeq{0u};
    };

    static void saveDiskPsoCacheNow(
        const std::string& cacheFilePath,
        std::size_t entriesBefore) noexcept
    {
        if (!cacheFilePath.empty())
        {
            try
            {
                auto& cache = FiredodoD3D12DiskPsoCache::instance();
                if (cache.entryCount() > entriesBefore || cache.isDirty())
                {
                    (void)cache.saveToFile(cacheFilePath);
                }
            }
            catch (...)
            {
            }
        }
        (void)FiredodoD3D12DriverPsoLibrary::instance().saveIfDirty();
    }

    namespace
    {
        constexpr std::size_t kOnlyIfDirty = std::numeric_limits<std::size_t>::max();

        // Both files are written as a whole, 80 MB together, and every small group of pipelines asks for it when
        // it is made: 21 times in the first second of the world, on the thread that draws. In the viewer one
        // thread of its own does it, when nobody has asked for two seconds.
        class PipelineSaver
        {
        public:
            void ask() noexcept
            {
                std::lock_guard<std::mutex> lock(mMutex);
                mAsked = true;
                mQuiet = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                try
                {
                    if (!mThread.joinable()) mThread = std::thread([this]() noexcept { run(); });
                }
                catch (...)
                {
                    // finish() writes what is left.
                }
                mWake.notify_all();
            }

            void finish() noexcept
            {
                {
                    std::lock_guard<std::mutex> lock(mMutex);
                    mStop = true;
                    mWake.notify_all();
                }
                if (mThread.joinable()) mThread.join();
                const bool left = std::exchange(mAsked, false);
                mStop = false;
                if (left) saveDiskPsoCacheNow(ensureDiskPsoCacheLoadedOnce(), kOnlyIfDirty);
            }

        private:
            void run() noexcept
            {
                (void)::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                std::unique_lock<std::mutex> lock(mMutex);
                while (!mStop)
                {
                    if (!mAsked)
                    {
                        mWake.wait(lock);
                    }
                    else if (std::chrono::steady_clock::now() < mQuiet)
                    {
                        mWake.wait_until(lock, mQuiet);
                    }
                    else
                    {
                        mAsked = false;
                        lock.unlock();
                        saveDiskPsoCacheNow(ensureDiskPsoCacheLoadedOnce(), kOnlyIfDirty);
                        lock.lock();
                    }
                }
            }

            std::mutex mMutex;
            std::condition_variable mWake;
            std::thread mThread;
            std::chrono::steady_clock::time_point mQuiet;
            bool mAsked = false;
            bool mStop = false;
        };

        PipelineSaver& pipelineSaver() noexcept
        {
            static PipelineSaver* const sSaver = new PipelineSaver();
            return *sSaver;
        }
    } // namespace

    void saveDiskPsoCacheIfGrown(
        const std::string& cacheFilePath,
        std::size_t entriesBefore) noexcept
    {
        if (firedodoPipelinesBuiltBehindThePicture())
        {
            pipelineSaver().ask();
            return;
        }
        saveDiskPsoCacheNow(cacheFilePath, entriesBefore);
    }

    void firedodoShutdownDriverPsoLibrary() noexcept
    {
        FiredodoPipelineBuild::stopAll(); // the library keeps what they make
        pipelineSaver().finish();
        FiredodoD3D12DriverPsoLibrary::instance().shutdown();
    }

    FiredodoDriverPsoTelemetrySnapshot firedodoSnapshotDriverPsoTelemetry() noexcept
    {
        return FiredodoD3D12DriverPsoLibrary::instance().snapshotTelemetry();
    }

    bool firedodoParseParallelPsoEnvStr(const char* raw) noexcept
    {
        if (!raw || raw[0] == '\0')
        {
            return true;
        }
        const char c0 = raw[0];
        if (c0 == '0' || c0 == 'f' || c0 == 'F' || c0 == 'n' || c0 == 'N')
        {
            return false;
        }
        if ((c0 == 'o' || c0 == 'O') && (raw[1] == 'f' || raw[1] == 'F'))
        {
            return false;
        }
        return true;
    }

    bool firedodoParallelPsoCompileEnabled() noexcept
    {
        static const bool sEnabled = []() noexcept -> bool {
#if defined(_MSC_VER)
            char* raw = nullptr;
            std::size_t len = 0u;
            bool on = true;
            if (_dupenv_s(&raw, &len, "FIREDODO_D3D12_PARALLEL_PSO_COMPILE") == 0 && raw != nullptr)
            {
                on = firedodoParseParallelPsoEnvStr(raw);
                std::free(raw);
            }
            return on;
#else
            return firedodoParseParallelPsoEnvStr(std::getenv("FIREDODO_D3D12_PARALLEL_PSO_COMPILE"));
#endif
        }();
        return sEnabled;
    }

    std::size_t firedodoComputeParallelPsoWorkerCount(
        std::size_t jobCount,
        unsigned hardwareThreads,
        bool enabled) noexcept
    {
        if (!enabled || jobCount <= 1u)
        {
            return 1u;
        }
        const std::size_t hw = (hardwareThreads > 0u) ? static_cast<std::size_t>(hardwareThreads) : 4u;
        const std::size_t target = std::clamp<std::size_t>(hw / 2u, 2u, 8u);
        return std::min<std::size_t>(jobCount, target);
    }

    FiredodoParallelPsoBatch::FiredodoParallelPsoBatch(ID3D12Device* dev) noexcept
        : mDevice(dev)
    {
    }

    FiredodoParallelPsoBatch::~FiredodoParallelPsoBatch() noexcept
    {
        releaseJobRefs();
    }

    void FiredodoParallelPsoBatch::releaseJobRefs() noexcept
    {
        for (Job& j : mJobs)
        {
            if (j.createdPso)
            {
                j.createdPso->Release();
                j.createdPso = nullptr;
            }
            if (j.rootSigRef)
            {
                j.rootSigRef->Release();
                j.rootSigRef = nullptr;
            }
        }
        mJobs.clear();
    }

    std::size_t FiredodoParallelPsoBatch::size() const noexcept
    {
        return mJobs.size();
    }

    void FiredodoParallelPsoBatch::enqueueGraphics(
        const wchar_t* name,
        const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc,
        ID3D12PipelineState** outPso,
        bool* outOptionalFailFlag,
        bool csmDiagCritical) noexcept
    {
        if (!outPso)
        {
            return;
        }
        try
        {
            Job job{};
            job.isCompute = false;
            job.csmDiagCritical = csmDiagCritical;
            job.name = name ? std::wstring(name) : std::wstring();
            job.gDesc = desc;
            job.outPso = outPso;
            job.outOptionalFailFlag = outOptionalFailFlag;
            if (desc.pRootSignature)
            {
                desc.pRootSignature->AddRef();
                job.rootSigRef = desc.pRootSignature;
            }
            auto copyBytecode = [](const D3D12_SHADER_BYTECODE& bc, std::vector<std::uint8_t>& dst) {
                if (bc.pShaderBytecode && bc.BytecodeLength > 0u)
                {
                    const auto* p = static_cast<const std::uint8_t*>(bc.pShaderBytecode);
                    dst.assign(p, p + bc.BytecodeLength);
                }
            };
            copyBytecode(desc.VS, job.vsBytes);
            copyBytecode(desc.PS, job.psBytes);
            copyBytecode(desc.DS, job.dsBytes);
            copyBytecode(desc.HS, job.hsBytes);
            copyBytecode(desc.GS, job.gsBytes);
            if (desc.InputLayout.pInputElementDescs && desc.InputLayout.NumElements > 0u)
            {
                job.inputElements.assign(
                    desc.InputLayout.pInputElementDescs,
                    desc.InputLayout.pInputElementDescs + desc.InputLayout.NumElements);
                job.semanticNames.reserve(desc.InputLayout.NumElements);
                for (UINT i = 0u; i < desc.InputLayout.NumElements; ++i)
                {
                    const char* sem = desc.InputLayout.pInputElementDescs[i].SemanticName;
                    job.semanticNames.emplace_back(sem ? sem : "");
                }
            }
            mJobs.push_back(std::move(job));
        }
        catch (...)
        {
            // Fallback immediately on OOM so the caller never silently drops a PSO.
            if (mDevice && outPso)
            {
                const HRESULT hr = ::firedodoLoadOrCreateGraphicsPso(mDevice, name, desc, outPso);
                if (FAILED(hr) || !*outPso)
                {
                    if (outOptionalFailFlag) *outOptionalFailFlag = true;
                }
            }
        }
    }

    void FiredodoParallelPsoBatch::enqueueCompute(
        const wchar_t* name,
        const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc,
        ID3D12PipelineState** outPso,
        bool* outOptionalFailFlag) noexcept
    {
        if (!outPso)
        {
            return;
        }
        try
        {
            Job job{};
            job.isCompute = true;
            job.name = name ? std::wstring(name) : std::wstring();
            job.cDesc = desc;
            job.outPso = outPso;
            job.outOptionalFailFlag = outOptionalFailFlag;
            if (desc.pRootSignature)
            {
                desc.pRootSignature->AddRef();
                job.rootSigRef = desc.pRootSignature;
            }
            if (desc.CS.pShaderBytecode && desc.CS.BytecodeLength > 0u)
            {
                const auto* p = static_cast<const std::uint8_t*>(desc.CS.pShaderBytecode);
                job.csBytes.assign(p, p + desc.CS.BytecodeLength);
            }
            mJobs.push_back(std::move(job));
        }
        catch (...)
        {
            if (mDevice && outPso)
            {
                const HRESULT hr = ::firedodoLoadOrCreateComputePso(mDevice, name, desc, outPso);
                if (FAILED(hr) || !*outPso)
                {
                    if (outOptionalFailFlag) *outOptionalFailFlag = true;
                }
            }
        }
    }

    bool FiredodoParallelPsoBatch::executeAndJoin(bool* outCsmDiagFailed) noexcept
    {
        if (outCsmDiagFailed)
        {
            *outCsmDiagFailed = false;
        }
        if (mJobs.empty())
        {
            return true;
        }
        if (!mDevice)
        {
            releaseJobRefs();
            return false;
        }

        // Bind owned bytecode and input-element pointers now that mJobs will not reallocate.
        for (Job& j : mJobs)
        {
            if (j.isCompute)
            {
                j.cDesc.CS = {
                    j.csBytes.empty() ? nullptr : j.csBytes.data(),
                    j.csBytes.size()
                };
            }
            else
            {
                j.gDesc.VS = {j.vsBytes.empty() ? nullptr : j.vsBytes.data(), j.vsBytes.size()};
                j.gDesc.PS = {j.psBytes.empty() ? nullptr : j.psBytes.data(), j.psBytes.size()};
                j.gDesc.DS = {j.dsBytes.empty() ? nullptr : j.dsBytes.data(), j.dsBytes.size()};
                j.gDesc.HS = {j.hsBytes.empty() ? nullptr : j.hsBytes.data(), j.hsBytes.size()};
                j.gDesc.GS = {j.gsBytes.empty() ? nullptr : j.gsBytes.data(), j.gsBytes.size()};
                for (std::size_t i = 0u; i < j.inputElements.size(); ++i)
                {
                    j.inputElements[i].SemanticName = j.semanticNames[i].c_str();
                }
                j.gDesc.InputLayout.pInputElementDescs =
                    j.inputElements.empty() ? nullptr : j.inputElements.data();
                j.gDesc.InputLayout.NumElements = static_cast<UINT>(j.inputElements.size());
            }
        }

        const auto tBatch0 = std::chrono::steady_clock::now();
        const std::size_t jobCount = mJobs.size();
        // A collector sits on this thread and only writes down, so there is nothing to share out.
        const bool collecting = FiredodoPipelineCollector::active() != nullptr;
        const std::size_t workerCount = firedodoComputeParallelPsoWorkerCount(
            jobCount,
            std::thread::hardware_concurrency(),
            firedodoParallelPsoCompileEnabled() && !collecting);

        std::atomic<std::size_t> nextIdx{0u};
        auto runWorker = [&]() noexcept {
            for (;;)
            {
                const std::size_t idx = nextIdx.fetch_add(1u, std::memory_order_relaxed);
                if (idx >= jobCount)
                {
                    break;
                }
                Job& j = mJobs[idx];
                const wchar_t* nm = j.name.empty() ? nullptr : j.name.c_str();
                if (j.isCompute)
                {
                    j.hr = ::firedodoLoadOrCreateComputePso(mDevice, nm, j.cDesc, &j.createdPso);
                }
                else
                {
                    j.hr = ::firedodoLoadOrCreateGraphicsPso(mDevice, nm, j.gDesc, &j.createdPso);
                }
            }
        };

        if (workerCount > 1u)
        {
            std::vector<std::thread> workers;
            try
            {
                workers.reserve(workerCount - 1u);
                for (std::size_t wi = 1u; wi < workerCount; ++wi)
                {
                    workers.emplace_back(runWorker);
                }
            }
            catch (...)
            {
                // Run remaining work on calling thread if thread creation fails.
            }
            runWorker();
            for (std::thread& t : workers)
            {
                if (t.joinable())
                {
                    t.join();
                }
            }
        }
        else
        {
            runWorker();
        }

        const U64 wallUs = static_cast<U64>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - tBatch0).count());
        if (workerCount > 1u)
        {
            FiredodoD3D12DriverPsoLibrary::instance().recordParallelBatchStats(
                jobCount, workerCount, wallUs);
        }
        if (jobCount >= 4u && !collecting)
        {
            LL_INFOS("Firedodo") << "[D3D12ParallelPso] jobs=" << jobCount
                                 << " workers=" << workerCount
                                 << " wallMs=" << (static_cast<double>(wallUs) * 0.001)
                                 << LL_ENDL;
        }

        // Deterministic commit on the calling thread.
        bool allRequiredOk = true;
        for (Job& j : mJobs)
        {
            const bool ok = SUCCEEDED(j.hr) && j.createdPso != nullptr;
            if (ok && j.outPso)
            {
                if (*j.outPso)
                {
                    (*j.outPso)->Release();
                }
                *j.outPso = j.createdPso;
                j.createdPso = nullptr; // ownership transferred
            }
            else if (!ok && j.hr != E_PENDING) // written down: a later round has it
            {
                if (j.csmDiagCritical && outCsmDiagFailed)
                {
                    *outCsmDiagFailed = true;
                }
                if (j.outOptionalFailFlag)
                {
                    *j.outOptionalFailFlag = true;
                }
                else
                {
                    allRequiredOk = false;
                }
            }
        }

        releaseJobRefs();
        return allRequiredOk;
    }

    // ------------------------------------------------------------------------------------------------------
    // Building ahead and side by side
    // ------------------------------------------------------------------------------------------------------
    namespace
    {
        thread_local FiredodoPipelineCollector* tCollector = nullptr;
        // Not a shader container, so nothing can take it for a shader.
        constexpr std::uint8_t kStandIn[8] = {'W', 'F', 'L', 'A', 'T', 'E', 'R', 0u};

        std::atomic<bool> sBehindThePicture{false};
        std::atomic<bool> sRayTracingMade{false};

        // The figures start over when nothing is being built any more.
        struct Progress
        {
            std::mutex mutex;
            std::size_t done = 0u;
            std::size_t total = 0u;
            unsigned builds = 0u;

            void begin() noexcept
            {
                std::lock_guard<std::mutex> lock(mutex);
                ++builds;
            }
            void expect(std::size_t& mine, std::size_t pieces) noexcept
            {
                std::lock_guard<std::mutex> lock(mutex);
                total = total - mine + pieces;
                mine = pieces;
            }
            void oneMade() noexcept
            {
                std::lock_guard<std::mutex> lock(mutex);
                ++done;
            }
            void end() noexcept
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (--builds == 0u) done = total = 0u;
            }
        };
        Progress& progress() noexcept
        {
            static Progress* sProgress = new Progress();
            return *sProgress;
        }

        bool usesStandIn(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc) noexcept
        {
            for (const D3D12_SHADER_BYTECODE* code : {&desc.VS, &desc.PS, &desc.DS, &desc.HS, &desc.GS})
            {
                if (FiredodoPipelineCollector::isStandIn(code->pShaderBytecode, code->BytecodeLength)) return true;
            }
            return false;
        }

        bool usesStandIn(const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc) noexcept
        {
            return FiredodoPipelineCollector::isStandIn(desc.CS.pShaderBytecode, desc.CS.BytecodeLength);
        }

        // All builds together use half the threads of the processor: the rest have the window, the network and
        // the picture to look after. More than sixteen gained nothing (31 shaders: 57 seconds one at a time,
        // 7.8 with eight, 6.2 with sixteen, 5.5 with thirty-two), and each may take 170 MB of memory.
        std::size_t mostJobsAtOnce() noexcept
        {
            return std::clamp<std::size_t>(std::thread::hardware_concurrency() / 2u, 2u, 16u);
        }
        std::counting_semaphore<>& workplaces() noexcept
        {
            static std::counting_semaphore<>* const sPlaces =
                new std::counting_semaphore<>(static_cast<std::ptrdiff_t>(mostJobsAtOnce()));
            return *sPlaces;
        }

        struct AllBuilds
        {
            std::mutex mutex;
            std::vector<FiredodoPipelineBuild*> builds;
        };
        AllBuilds& allBuilds() noexcept
        {
            static AllBuilds* const sAll = new AllBuilds();
            return *sAll;
        }

        // A batch of one keeps everything the description points at alive until it is made.
        struct OnePipeline
        {
            explicit OnePipeline(ID3D12Device* dev) noexcept : batch(dev) {}
            void enqueue(const wchar_t* name, const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc) noexcept
            {
                batch.enqueueGraphics(name, desc, &pso);
            }
            void enqueue(const wchar_t* name, const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc) noexcept
            {
                batch.enqueueCompute(name, desc, &pso);
            }

            FiredodoParallelPsoBatch batch;
            ID3D12PipelineState* pso = nullptr;
        };
    } // namespace

    void FiredodoPipelineCollector::Made::clear() noexcept
    {
        std::lock_guard<std::mutex> lock(mutex);
        for (auto& entry : pipelines)
        {
            if (entry.second) entry.second->Release();
        }
        pipelines.clear();
        shaders.clear();
    }

    FiredodoPipelineCollector::OnThisThread::OnThisThread(FiredodoPipelineCollector* collector) noexcept
        : mBefore(tCollector)
    {
        tCollector = collector;
    }

    FiredodoPipelineCollector::OnThisThread::~OnThisThread() noexcept
    {
        tCollector = mBefore;
    }

    FiredodoPipelineCollector* FiredodoPipelineCollector::active() noexcept
    {
        return tCollector;
    }

    bool FiredodoPipelineCollector::isStandIn(const void* bytes, std::size_t size) noexcept
    {
        return bytes && size == sizeof(kStandIn) && std::memcmp(bytes, kStandIn, sizeof(kStandIn)) == 0;
    }

    bool FiredodoPipelineCollector::takeShader(
        U64 key,
        std::function<void()> build,
        std::vector<std::uint8_t>& outBytecode) noexcept
    {
        try
        {
            if (std::find(mMade.shaders.begin(), mMade.shaders.end(), key) != mMade.shaders.end())
            {
                return false;
            }
            if (std::find(mNewShaders.begin(), mNewShaders.end(), key) == mNewShaders.end())
            {
                mNewShaders.reserve(mNewShaders.size() + 1u);
                mJobs.push_back(std::move(build));
                mNewShaders.push_back(key);
            }
            outBytecode.assign(std::begin(kStandIn), std::end(kStandIn));
            mHeldBack = true;
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    bool FiredodoPipelineCollector::takeObject(
        U64 key,
        const std::function<std::function<ID3D12Pageable*()>()>& describe,
        ID3D12Pageable*& outFound) noexcept
    {
        outFound = nullptr;
        {
            std::lock_guard<std::mutex> lock(mMade.mutex);
            const auto it = mMade.pipelines.find(key);
            if (it != mMade.pipelines.end())
            {
                if (!it->second) return false;
                it->second->AddRef();
                outFound = it->second;
                return true;
            }
        }
        try
        {
            if (std::find(mNewPipelines.begin(), mNewPipelines.end(), key) == mNewPipelines.end())
            {
                mNewPipelines.reserve(mNewPipelines.size() + 1u);
                mJobs.push_back([made = &mMade, key, build = describe()]() {
                    ID3D12Pageable* object = build();
                    std::lock_guard<std::mutex> lock(made->mutex);
                    made->pipelines[key] = object;
                });
                mNewPipelines.push_back(key);
            }
        }
        catch (...)
        {
            return false;
        }
        mHeldBack = true;
        return true;
    }

    HRESULT FiredodoPipelineCollector::waitForShaders() noexcept
    {
        mHeldBack = true;
        ++mWaiting;
        return E_PENDING;
    }

    template <class Desc>
    bool FiredodoPipelineCollector::takePipeline(
        ID3D12Device* dev, const wchar_t* name, const Desc& desc, U64 key,
        ID3D12PipelineState** outPso, HRESULT& outHr) noexcept
    {
        if (!dev || !outPso) return false;
        ID3D12Pageable* found = nullptr;
        const bool taken = takeObject(key, [&]() -> std::function<ID3D12Pageable*()> {
            auto one = std::make_shared<OnePipeline>(dev);
            one->enqueue(name, desc);
            return [one]() -> ID3D12Pageable* {
                (void)one->batch.executeAndJoin();
                return std::exchange(one->pso, nullptr);
            };
        }, found);
        if (!taken) return false;
        *outPso = static_cast<ID3D12PipelineState*>(found);
        outHr = found ? S_OK : E_PENDING;
        return true;
    }

    bool FiredodoPipelineCollector::takeGraphics(
        ID3D12Device* dev, const wchar_t* name, const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc,
        ID3D12PipelineState** outPso, HRESULT& outHr) noexcept
    {
        if (usesStandIn(desc))
        {
            outHr = waitForShaders();
            return true;
        }
        return takePipeline(dev, name, desc, FiredodoD3D12DriverPsoLibrary::keyOf(name, desc), outPso, outHr);
    }

    bool FiredodoPipelineCollector::takeCompute(
        ID3D12Device* dev, const wchar_t* name, const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc,
        ID3D12PipelineState** outPso, HRESULT& outHr) noexcept
    {
        if (usesStandIn(desc))
        {
            outHr = waitForShaders();
            return true;
        }
        return takePipeline(dev, name, desc, FiredodoD3D12DriverPsoLibrary::keyOf(name, desc), outPso, outHr);
    }

    bool FiredodoPipelineCollector::takeStateObject(
        const std::vector<std::uint8_t>& library,
        std::function<ID3D12StateObject*()> build,
        ID3D12StateObject** outObject,
        HRESULT& outHr) noexcept
    {
        if (!outObject) return false;
        if (isStandIn(library.data(), library.size()))
        {
            outHr = waitForShaders();
            return true;
        }
        U64 key = 0xCBF29CE484222325ull;
        for (const std::uint8_t byte : library) key = (key ^ byte) * 0x100000001B3ull;
        ID3D12Pageable* found = nullptr;
        const bool taken = takeObject(
            key, [&]() -> std::function<ID3D12Pageable*()> { return std::move(build); }, found);
        if (!taken) return false;
        *outObject = static_cast<ID3D12StateObject*>(found);
        outHr = found ? S_OK : E_PENDING;
        return true;
    }

    std::vector<std::function<void()>> FiredodoPipelineCollector::takeJobs() noexcept
    {
        try
        {
            mMade.shaders.insert(mMade.shaders.end(), mNewShaders.begin(), mNewShaders.end());
        }
        catch (...)
        {
            return {};
        }
        mNewShaders.clear();
        mNewPipelines.clear();
        return std::move(mJobs);
    }

    FiredodoPipelineBuild::FiredodoPipelineBuild()
    {
        AllBuilds& all = allBuilds();
        std::lock_guard<std::mutex> lock(all.mutex);
        all.builds.push_back(this);
    }

    FiredodoPipelineBuild::~FiredodoPipelineBuild() noexcept
    {
        stop();
        AllBuilds& all = allBuilds();
        std::lock_guard<std::mutex> lock(all.mutex);
        all.builds.erase(std::remove(all.builds.begin(), all.builds.end(), this), all.builds.end());
    }

    void FiredodoPipelineBuild::stopAll() noexcept
    {
        AllBuilds& all = allBuilds();
        std::lock_guard<std::mutex> lock(all.mutex);
        for (FiredodoPipelineBuild* build : all.builds) build->stop();
    }

    bool FiredodoPipelineBuild::runOneJob() noexcept
    {
        const std::size_t index = mNext.fetch_add(1u, std::memory_order_acq_rel);
        if (index >= mJobs.size()) return false;
        if (!mStop.load(std::memory_order_acquire))
        {
            try
            {
                mJobs[index]();
            }
            catch (...)
            {
            }
        }
        mJobs[index] = nullptr; // it holds the whole source text
        progress().oneMade();
        mLeft.fetch_sub(1u, std::memory_order_acq_rel);
        return true;
    }

    void FiredodoPipelineBuild::runJobs(bool worker) noexcept
    {
        for (bool more = true; more;)
        {
            if (worker) workplaces().acquire();
            more = runOneJob();
            if (worker) workplaces().release();
        }
    }

    void FiredodoPipelineBuild::startJobs(
        std::vector<std::function<void()>>&& jobs, bool behindThePicture) noexcept
    {
        mJobs = std::move(jobs);
        mNext.store(0u, std::memory_order_release);
        mLeft.store(mJobs.size(), std::memory_order_release);
        const std::size_t threads = std::min(mJobs.size(), mostJobsAtOnce());
        try
        {
            mWorkers.reserve(threads);
            while (mWorkers.size() < threads)
            {
                mWorkers.emplace_back([this, behindThePicture]() noexcept {
                    if (behindThePicture)
                    {
                        (void)::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                    }
                    runJobs(true);
                });
            }
        }
        catch (...)
        {
            // Whoever waits for them lends a hand below, and with no worker at all that is this thread.
        }
        if (mWorkers.empty()) runJobs(false);
    }

    void FiredodoPipelineBuild::finishJobs() noexcept
    {
        runJobs(false);
        for (std::thread& worker : mWorkers)
        {
            if (worker.joinable()) worker.join();
        }
        mWorkers.clear();
        mDone += mJobs.size();
        mJobs.clear();
        saveDiskPsoCacheIfGrown(ensureDiskPsoCacheLoadedOnce(), kOnlyIfDirty);
    }

    bool FiredodoPipelineBuild::step(const std::function<bool()>& ask, bool mayWait, bool& outAnswer) noexcept
    {
        // Three rounds are enough: the shaders, the pipelines made of them, and the one that finds it all. A few
        // sets of pipelines are asked for one after the other, which takes two rounds more each.
        // A piece that never settles must not hold the picture up for ever.
        constexpr unsigned kMostRounds = 8u;
        outAnswer = false;
        for (;;)
        {
            if (!mJobs.empty())
            {
                if (!mayWait && mLeft.load(std::memory_order_acquire) > 0u) return false;
                finishJobs();
            }
            if (mStop.load(std::memory_order_acquire)) return false;

            FiredodoPipelineCollector collector(mMade);
            {
                const FiredodoPipelineCollector::OnThisThread on(mRounds < kMostRounds ? &collector : nullptr);
                outAnswer = ask();
            }
            std::vector<std::function<void()>> jobs = collector.takeJobs();
            if (!collector.heldBack() || jobs.empty())
            {
                if (mRounds > 0u)
                {
                    LL_INFOS("Firedodo") << "[D3D12PipelineBuild] pieces=" << mDone << " rounds=" << mRounds
                                         << " wallMs=" << std::chrono::duration<double, std::milli>(
                                                std::chrono::steady_clock::now() - mBegan).count()
                                         << " behindThePicture=" << (mayWait ? 0 : 1) << LL_ENDL;
                    forget();
                }
                return true;
            }
            if (mRounds++ == 0u)
            {
                mBegan = std::chrono::steady_clock::now();
                progress().begin();
            }
            progress().expect(mTotal, mDone + jobs.size() + collector.waiting());
            startJobs(std::move(jobs), !mayWait);
            if (!mayWait) return false;
        }
    }

    void FiredodoPipelineBuild::stop() noexcept
    {
        mStop.store(true, std::memory_order_release);
        if (!mJobs.empty()) finishJobs();
        if (mRounds > 0u) forget();
        mStop.store(false, std::memory_order_release);
    }

    void FiredodoPipelineBuild::forget() noexcept
    {
        progress().expect(mTotal, mDone);
        progress().end();
        mMade.clear();
        mRounds = 0u;
        mDone = 0u;
        mTotal = 0u;
    }

    bool firedodoPipelinesBuiltBehindThePicture() noexcept
    {
        return sBehindThePicture.load(std::memory_order_acquire) && firedodoParallelPsoCompileEnabled();
    }

    bool firedodoRayTracingAwaited() noexcept
    {
        return firedodoPipelinesBuiltBehindThePicture() && !sRayTracingMade.load(std::memory_order_acquire);
    }

    void firedodoSetRayTracingPipelinesMade(bool made) noexcept
    {
        sRayTracingMade.store(made, std::memory_order_release);
    }
} // namespace firedodo_d3d12_cutover

void firedodoBuildPipelinesBehindThePicture() noexcept
{
    firedodo_d3d12_cutover::sBehindThePicture.store(true, std::memory_order_release);
}

bool firedodoPipelineBuildProgress(std::size_t& outDone, std::size_t& outTotal) noexcept
{
    auto& all = firedodo_d3d12_cutover::progress();
    std::lock_guard<std::mutex> lock(all.mutex);
    outTotal = all.total;
    outDone = std::min(all.done, all.total);
    return all.builds > 0u;
}

HRESULT firedodoLoadOrCreateGraphicsPso(
    ID3D12Device* dev,
    const wchar_t* name,
    const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc,
    ID3D12PipelineState** outPso) noexcept
{
    if (auto* collector = firedodo_d3d12_cutover::FiredodoPipelineCollector::active())
    {
        HRESULT hr = E_FAIL;
        if (collector->takeGraphics(dev, name, desc, outPso, hr)) return hr;
    }
    return firedodo_d3d12_cutover::FiredodoD3D12DriverPsoLibrary::instance()
        .loadOrCreateGraphicsPso(dev, name, desc, outPso);
}

HRESULT firedodoLoadOrCreateComputePso(
    ID3D12Device* dev,
    const wchar_t* name,
    const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc,
    ID3D12PipelineState** outPso) noexcept
{
    if (auto* collector = firedodo_d3d12_cutover::FiredodoPipelineCollector::active())
    {
        HRESULT hr = E_FAIL;
        if (collector->takeCompute(dev, name, desc, outPso, hr)) return hr;
    }
    return firedodo_d3d12_cutover::FiredodoD3D12DriverPsoLibrary::instance()
        .loadOrCreateComputePso(dev, name, desc, outPso);
}
