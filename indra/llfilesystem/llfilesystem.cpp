/**
 * @file filesystem.h
 * @brief Simulate local file system operations.
 * @Note The initial implementation does actually use standard C++
 *       file operations but eventually, there will be another
 *       layer that caches and manages file meta data too.
 *
 * $LicenseInfo:firstyear=2002&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "linden_common.h"

#include "lldir.h"
#include "llfilesystem.h"
#include "llfasttimer.h"
#include "lldiskcache.h"

#include "boost/filesystem.hpp"
#include <algorithm>

#if LL_WINDOWS
#include "llwin32headers.h"
#include <winioctl.h>
#else
#include <unistd.h>
#endif

constexpr S32 LLFileSystem::READ        = 0x00000001;
constexpr S32 LLFileSystem::WRITE       = 0x00000002;
constexpr S32 LLFileSystem::READ_WRITE  = 0x00000003;  // LLFileSystem::READ & LLFileSystem::WRITE
constexpr S32 LLFileSystem::APPEND      = 0x00000006;  // 0x00000004 & LLFileSystem::WRITE

static LLTrace::BlockTimerStatHandle FTM_VFILE_WAIT("VFile Wait");

namespace
{
#if LL_WINDOWS
    bool queryFileInfoWin32(const std::wstring& wpath, WIN32_FILE_ATTRIBUTE_DATA& outData) noexcept
    {
        return ::GetFileAttributesExW(wpath.c_str(), GetFileExInfoStandard, &outData) != 0 &&
               (outData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0u;
    }

    S64 getAllocatedDiskBytesWin32(const std::wstring& wpath, S64* outLogicalBytes = nullptr) noexcept
    {
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (!queryFileInfoWin32(wpath, info))
        {
            if (outLogicalBytes) *outLogicalBytes = -1;
            return 0;
        }
        const S64 logical =
            (static_cast<S64>(info.nFileSizeHigh) << 32) | static_cast<S64>(info.nFileSizeLow);
        if (outLogicalBytes) *outLogicalBytes = logical;
        if ((info.dwFileAttributes & FILE_ATTRIBUTE_SPARSE_FILE) != 0u)
        {
            DWORD hi = 0u;
            const DWORD lo = ::GetCompressedFileSizeW(wpath.c_str(), &hi);
            if (lo != INVALID_FILE_SIZE || ::GetLastError() == NO_ERROR)
            {
                return (static_cast<S64>(hi) << 32) | static_cast<S64>(lo);
            }
        }
        return logical;
    }

    bool writeAllHandleWin32(HANDLE h, const U8* data, S32 bytes) noexcept
    {
        S32 writtenTotal = 0;
        while (writtenTotal < bytes)
        {
            const DWORD chunk = static_cast<DWORD>(bytes - writtenTotal);
            DWORD wrote = 0u;
            if (::WriteFile(h, data + writtenTotal, chunk, &wrote, nullptr) == 0 || wrote == 0u)
            {
                return false;
            }
            writtenTotal += static_cast<S32>(wrote);
        }
        return true;
    }
#endif

    void notifyDiskCacheBytesDelta(S64 delta) noexcept
    {
        if (delta != 0 && LLDiskCache::instanceExists())
        {
            LLDiskCache::getInstance()->noteBytesDelta(delta);
        }
    }
}

LLFileSystem::LLFileSystem(const LLUUID& file_id, const LLAssetType::EType file_type, S32 mode)
{
    mFileType = file_type;
    mFileID = file_id;
    mPosition = 0;
    mBytesRead = 0;
    mMode = mode;

    // This block of code was originally called in the read() method but after comments here:
    // https://bitbucket.org/lindenlab/viewer/commits/e28c1b46e9944f0215a13cab8ee7dded88d7fc90#comment-10537114
    // we decided to follow Henri's suggestion and move the code to update the last access time here.
    if (mode == LLFileSystem::READ)
    {
        const std::string filename = LLDiskCache::metaDataToFilepath(mFileID, mFileType);
        updateFileAccessTime(filename);
    }
}

// static
bool LLFileSystem::getExists(const LLUUID& file_id, const LLAssetType::EType file_type)
{
    LL_PROFILE_ZONE_SCOPED;
    const std::string filename = LLDiskCache::metaDataToFilepath(file_id, file_type);

#if LL_WINDOWS
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!queryFileInfoWin32(ll_convert<std::wstring>(filename), info))
    {
        return false;
    }
    return info.nFileSizeHigh > 0u || info.nFileSizeLow > 0u;
#else
    boost::system::error_code ec;
    if (boost::filesystem::exists(filename, ec) && boost::filesystem::is_regular_file(filename, ec))
    {
        return boost::filesystem::file_size(filename, ec) > 0;
    }
    return false;
#endif
}

// static
bool LLFileSystem::removeFile(const LLUUID& file_id, const LLAssetType::EType file_type, int suppress_error /*= 0*/)
{
    LL_PROFILE_ZONE_COLOR(tracy::Color::Gold); // <FS:Beq> measure cache performance
    const std::string filename = LLDiskCache::metaDataToFilepath(file_id, file_type);

#if LL_WINDOWS
    const S64 oldDiskBytes = getAllocatedDiskBytesWin32(ll_convert<std::wstring>(filename));
#else
    boost::system::error_code ec;
    const S64 oldDiskBytes =
        (boost::filesystem::exists(filename, ec) && boost::filesystem::is_regular_file(filename, ec))
            ? static_cast<S64>(boost::filesystem::file_size(filename, ec))
            : 0;
#endif

    if (LLFile::remove(filename.c_str(), suppress_error) == 0 && oldDiskBytes > 0)
    {
        notifyDiskCacheBytesDelta(-oldDiskBytes);
    }

    return true;
}

// static
bool LLFileSystem::renameFile(const LLUUID& old_file_id, const LLAssetType::EType old_file_type,
                              const LLUUID& new_file_id, const LLAssetType::EType new_file_type)
{
    LL_PROFILE_ZONE_COLOR(tracy::Color::Gold); // <FS:Beq> measure cache performance
    const std::string old_filename = LLDiskCache::metaDataToFilepath(old_file_id, old_file_type);
    const std::string new_filename = LLDiskCache::metaDataToFilepath(new_file_id, new_file_type);

    if (LLFile::rename(old_filename, new_filename) != 0)
    {
        // We would like to return false here indicating the operation
        // failed but the original code does not and doing so seems to
        // break a lot of things so we go with the flow...
        //return false;
        LL_WARNS() << "Failed to rename " << old_file_id << " to " << new_file_id << " reason: " << strerror(errno) << LL_ENDL;
    }

    return true;
}

// static
S32 LLFileSystem::getFileSize(const LLUUID& file_id, const LLAssetType::EType file_type)
{
    LL_PROFILE_ZONE_COLOR(tracy::Color::Gold); // <FS:Beq> measure cache performance
    const std::string filename = LLDiskCache::metaDataToFilepath(file_id, file_type);

#if LL_WINDOWS
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!queryFileInfoWin32(ll_convert<std::wstring>(filename), info))
    {
        return 0;
    }
    const U64 size64 = (static_cast<U64>(info.nFileSizeHigh) << 32) | static_cast<U64>(info.nFileSizeLow);
    return static_cast<S32>(std::min<U64>(size64, static_cast<U64>(INT_MAX)));
#else
    boost::system::error_code ec;
    if (boost::filesystem::exists(filename, ec) && boost::filesystem::is_regular_file(filename, ec))
    {
        return static_cast<S32>(boost::filesystem::file_size(filename, ec));
    }
    return 0;
#endif
}

bool LLFileSystem::read(U8* buffer, S32 bytes)
{
    LL_PROFILE_ZONE_COLOR(tracy::Color::Gold); // <FS:Beq> measure cache performance
    bool success = false;

    const std::string filename = LLDiskCache::metaDataToFilepath(mFileID, mFileType);

    LLFILE* file = LLFile::fopen(filename, "rb");
    if (file)
    {
        if (fseek(file, mPosition, SEEK_SET) == 0)
        {
            mBytesRead = static_cast<S32>(fread(buffer, 1, bytes, file));
            mPosition += mBytesRead;
            // It probably would be correct to check for mBytesRead == bytes,
            // but that will break avatar rezzing...
            if (mBytesRead)
            {
                success = true;
            }
        }
        fclose(file);
    }

    return success;
}

S32 LLFileSystem::getLastBytesRead() const
{
    LL_PROFILE_ZONE_COLOR(tracy::Color::Gold); // <FS:Beq> measure cache performance
    return mBytesRead;
}

bool LLFileSystem::eof() const
{
    LL_PROFILE_ZONE_COLOR(tracy::Color::Gold); // <FS:Beq> measure cache performance
    return mPosition >= getSize();
}

bool LLFileSystem::write(const U8* buffer, S32 bytes)
{
    LL_PROFILE_ZONE_COLOR(tracy::Color::Gold); // <FS:Beq> measure cache performance
    const std::string filename = LLDiskCache::metaDataToFilepath(mFileID, mFileType);

    bool success = false;
    S64 bytesDelta = 0;

    if (mMode == APPEND)
    {
        LLFILE* ofs = LLFile::fopen(filename, "a+b");
        if (ofs)
        {
            const S32 bytes_written = static_cast<S32>(fwrite(buffer, 1, bytes, ofs));
            mPosition = ftell(ofs);
            fclose(ofs);
            success = (bytes_written == bytes);
            if (bytes_written > 0)
            {
                bytesDelta = bytes_written;
            }
        }
    }
    else if (mMode == READ_WRITE)
    {
        LLFILE* ofs = LLFile::fopen(filename, "r+b");
        if (ofs)
        {
            S64 oldEnd = 0;
            if (fseek(ofs, 0, SEEK_END) == 0)
            {
                oldEnd = std::max<S64>(0, ftell(ofs));
            }
            if (fseek(ofs, mPosition, SEEK_SET) == 0)
            {
                const S32 bytes_written = static_cast<S32>(fwrite(buffer, 1, bytes, ofs));
                mPosition = ftell(ofs);
                success = (bytes_written == bytes);
                if (bytes_written > 0)
                {
                    if (mPosition > oldEnd)
                    {
                        bytesDelta = mPosition - oldEnd;
                    }
                    else if (oldEnd > 65536 && bytes_written > 12)
                    {
                        // Filling an interior hole of a sparse mesh allocates new disk clusters;
                        // track conservatively so purge triggers on time without an extra syscall.
                        bytesDelta = bytes_written;
                    }
                }
            }
            fclose(ofs);
        }
        else
        {
            ofs = LLFile::fopen(filename, "wb");
            if (ofs)
            {
                const S32 bytes_written = static_cast<S32>(fwrite(buffer, 1, bytes, ofs));
                mPosition = ftell(ofs);
                fclose(ofs);
                success = (bytes_written == bytes);
                if (bytes_written > 0)
                {
                    bytesDelta = bytes_written;
                }
            }
        }
    }
    else
    {
#if LL_WINDOWS
        const S64 oldDiskBytes = getAllocatedDiskBytesWin32(ll_convert<std::wstring>(filename));
#else
        const S64 oldDiskBytes = getFileSize(mFileID, mFileType);
#endif
        LLFILE* ofs = LLFile::fopen(filename, "wb");
        if (ofs)
        {
            const S32 bytes_written = static_cast<S32>(fwrite(buffer, 1, bytes, ofs));
            mPosition = ftell(ofs);
            fclose(ofs);
            success = (bytes_written == bytes);
            bytesDelta = static_cast<S64>(bytes_written) - oldDiskBytes;
        }
    }

    notifyDiskCacheBytesDelta(bytesDelta);
    return success;
}

bool LLFileSystem::writeWithZeroReserve(
    const U8* prefix, S32 prefix_bytes,
    const U8* data, S32 data_bytes,
    S32 total_bytes)
{
    LL_PROFILE_ZONE_COLOR(tracy::Color::Gold);
    if (prefix_bytes < 0 || data_bytes < 0 || total_bytes < 0)
    {
        return false;
    }
    if ((prefix_bytes > 0 && !prefix) || (data_bytes > 0 && !data))
    {
        return false;
    }

    const S64 writtenTarget = static_cast<S64>(prefix_bytes) + static_cast<S64>(data_bytes);
    const S64 effectiveTotal = std::max<S64>(static_cast<S64>(total_bytes), writtenTarget);
    if (effectiveTotal > static_cast<S64>(INT_MAX))
    {
        return false;
    }
    const S64 remaining = effectiveTotal - writtenTarget;
    const std::string filename = LLDiskCache::metaDataToFilepath(mFileID, mFileType);

#if LL_WINDOWS
    const std::wstring wpath = ll_convert<std::wstring>(filename);
    const S64 oldDiskBytes = getAllocatedDiskBytesWin32(wpath);

    HANDLE h = ::CreateFileW(
        wpath.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        return false;
    }

    // NTFS sparse compression unit is 64 KiB; only mark sparse when reserving past 64 KiB
    // so small files avoid unnecessary sparse attribute metadata lookups during cache purges.
    bool sparseEnabled = false;
    if (remaining > 0 && effectiveTotal > 65536)
    {
        DWORD bytesReturned = 0u;
        if (::DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0u, nullptr, 0u, &bytesReturned, nullptr) != 0)
        {
            sparseEnabled = true;
        }
    }

    bool ok = true;
    if (prefix_bytes > 0)
    {
        ok = writeAllHandleWin32(h, prefix, prefix_bytes);
    }
    if (ok && data_bytes > 0)
    {
        ok = writeAllHandleWin32(h, data, data_bytes);
    }
    if (ok && remaining > 0)
    {
        LARGE_INTEGER eofPos{};
        eofPos.QuadPart = effectiveTotal;
        ok = (::SetFilePointerEx(h, eofPos, nullptr, FILE_BEGIN) != 0) &&
             (::SetEndOfFile(h) != 0);
    }

    ::CloseHandle(h);
    if (!ok)
    {
        return false;
    }

    mPosition = static_cast<S32>(effectiveTotal);
    S64 newDiskBytes = effectiveTotal;
    if (sparseEnabled)
    {
        DWORD hi = 0u;
        const DWORD lo = ::GetCompressedFileSizeW(wpath.c_str(), &hi);
        if (lo != INVALID_FILE_SIZE || ::GetLastError() == NO_ERROR)
        {
            newDiskBytes = (static_cast<S64>(hi) << 32) | static_cast<S64>(lo);
        }
    }
    notifyDiskCacheBytesDelta(newDiskBytes - oldDiskBytes);
    return true;
#else
    const S64 oldDiskBytes = getFileSize(mFileID, mFileType);
    LLFILE* ofs = LLFile::fopen(filename, "wb");
    if (!ofs)
    {
        return false;
    }
    bool ok = true;
    if (prefix_bytes > 0)
    {
        ok = static_cast<S32>(fwrite(prefix, 1, prefix_bytes, ofs)) == prefix_bytes;
    }
    if (ok && data_bytes > 0)
    {
        ok = static_cast<S32>(fwrite(data, 1, data_bytes, ofs)) == data_bytes;
    }
    if (ok && remaining > 0)
    {
        ok = (fflush(ofs) == 0) && (ftruncate(fileno(ofs), static_cast<off_t>(effectiveTotal)) == 0);
    }
    fclose(ofs);
    if (!ok)
    {
        return false;
    }
    mPosition = static_cast<S32>(effectiveTotal);
    notifyDiskCacheBytesDelta(effectiveTotal - oldDiskBytes);
    return true;
#endif
}

bool LLFileSystem::seek(S32 offset, S32 origin)
{
    LL_PROFILE_ZONE_COLOR(tracy::Color::Gold); // <FS:Beq> measure cache performance
    if (-1 == origin)
    {
        origin = mPosition;
    }

    S32 new_pos = origin + offset;

    S32 size = getSize();

    if (new_pos > size)
    {
        LL_WARNS() << "Attempt to seek past end of file" << LL_ENDL;

        mPosition = size;
        return false;
    }
    else if (new_pos < 0)
    {
        LL_WARNS() << "Attempt to seek past beginning of file" << LL_ENDL;

        mPosition = 0;
        return false;
    }

    mPosition = new_pos;
    return true;
}

S32 LLFileSystem::tell() const
{
    LL_PROFILE_ZONE_COLOR(tracy::Color::Gold); // <FS:Beq> measure cache performance
    return mPosition;
}

S32 LLFileSystem::getSize() const
{
    LL_PROFILE_ZONE_COLOR(tracy::Color::Gold); // <FS:Beq> measure cache performance
    return LLFileSystem::getFileSize(mFileID, mFileType);
}

S32 LLFileSystem::getMaxSize() const
{
    LL_PROFILE_ZONE_COLOR(tracy::Color::Gold); // <FS:Beq> measure cache performance
    // offer up a huge size since we don't care what the max is
    return INT_MAX;
}

bool LLFileSystem::rename(const LLUUID& new_id, const LLAssetType::EType new_type)
{
    LL_PROFILE_ZONE_COLOR(tracy::Color::Gold); // <FS:Beq> measure cache performance
    LLFileSystem::renameFile(mFileID, mFileType, new_id, new_type);

    mFileID = new_id;
    mFileType = new_type;

    return true;
}

bool LLFileSystem::remove() const
{
    LL_PROFILE_ZONE_COLOR(tracy::Color::Gold); // <FS:Beq> measure cache performance
    LLFileSystem::removeFile(mFileID, mFileType);
    return true;
}

void LLFileSystem::updateFileAccessTime(const std::string& file_path)
{
#if LL_WINDOWS
    // Single GetFileAttributesExW metadata query avoids opening a handle on every mesh/asset
    // read when the file was already touched within the last hour.
    constexpr ULONGLONG kOneHour100ns = 3600ull * 10000000ull;
    const std::wstring wpath = ll_convert<std::wstring>(file_path);
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (::GetFileAttributesExW(wpath.c_str(), GetFileExInfoStandard, &info) == 0)
    {
        const DWORD err = ::GetLastError();
        if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND)
        {
            LL_WARNS() << "Failed to read last write time for cache file " << file_path << " (winerr " << err << ")" << LL_ENDL;
        }
        return;
    }
    if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u)
    {
        return;
    }

    FILETIME nowFt{};
    ::GetSystemTimeAsFileTime(&nowFt);
    const ULONGLONG now64 = (static_cast<ULONGLONG>(nowFt.dwHighDateTime) << 32) | nowFt.dwLowDateTime;
    const ULONGLONG last64 = (static_cast<ULONGLONG>(info.ftLastWriteTime.dwHighDateTime) << 32) | info.ftLastWriteTime.dwLowDateTime;
    if (now64 <= last64 || (now64 - last64) <= kOneHour100ns)
    {
        return;
    }

    HANDLE h = ::CreateFileW(
        wpath.c_str(),
        FILE_WRITE_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (h != INVALID_HANDLE_VALUE)
    {
        if (::SetFileTime(h, nullptr, nullptr, &nowFt) == 0)
        {
            LL_WARNS() << "Failed to update last write time for cache file " << file_path
                       << " (winerr " << ::GetLastError() << ")" << LL_ENDL;
        }
        ::CloseHandle(h);
    }
#else
    constexpr std::time_t time_threshold = 1 * 60 * 60;
    const std::time_t cur_time = std::time(nullptr);

    boost::system::error_code ec;
    if (!boost::filesystem::exists(file_path, ec) || ec.failed())
    {
        return;
    }
    const std::time_t last_write_time = boost::filesystem::last_write_time(file_path, ec);
    if (ec.failed())
    {
        LL_WARNS() << "Failed to read last write time for cache file " << file_path << ": " << ec.message() << LL_ENDL;
        return;
    }

    if ((cur_time - last_write_time) > time_threshold)
    {
        boost::filesystem::last_write_time(file_path, cur_time, ec);
        if (ec.failed())
        {
            LL_WARNS() << "Failed to update last write time for cache file " << file_path << ": " << ec.message() << LL_ENDL;
        }
    }
#endif
}
