// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_color_lut.cpp
 * @brief Clean-room Adobe .cube 3D LUT parser, folder scanner, and thread-safe snapshot bridge.
 */

#if !defined(FIREDODO_COLOR_LUT_STANDALONE)
#include "llviewerprecompiledheaders.h"
#endif

#include "firedodo_color_lut.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>

namespace firedodo_color_lut
{
    namespace
    {
        std::filesystem::path utf8ToFsPath(std::string_view utf8)
        {
            const std::u8string_view u8(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size());
            return std::filesystem::path(u8);
        }

        std::string fsPathToUtf8(const std::filesystem::path& p)
        {
            const std::u8string u8 = p.u8string();
            return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
        }

        bool hasCubeExtensionAscii(std::string_view s) noexcept
        {
            if (s.size() < 5u)
            {
                return false;
            }
            const std::string_view ext = s.substr(s.size() - 5u);
            return (ext[0] == '.') &&
                   (std::tolower(static_cast<unsigned char>(ext[1])) == 'c') &&
                   (std::tolower(static_cast<unsigned char>(ext[2])) == 'u') &&
                   (std::tolower(static_cast<unsigned char>(ext[3])) == 'b') &&
                   (std::tolower(static_cast<unsigned char>(ext[4])) == 'e');
        }

        std::string_view trimAscii(std::string_view sv) noexcept
        {
            std::size_t b = 0u;
            while (b < sv.size() && std::isspace(static_cast<unsigned char>(sv[b])))
            {
                ++b;
            }
            std::size_t e = sv.size();
            while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1u])))
            {
                --e;
            }
            return sv.substr(b, e - b);
        }

        bool parseThreeFloats(std::string_view line, float out[3]) noexcept
        {
            // Use local null-terminated stack buffer (lines are short ASCII triples) for reliable strtof parsing.
            char buf[192];
            if (line.empty() || line.size() >= sizeof(buf))
            {
                return false;
            }
            std::memcpy(buf, line.data(), line.size());
            buf[line.size()] = '\0';

            const char* p = buf;
            for (int i = 0; i < 3; ++i)
            {
                while (*p != '\0' && std::isspace(static_cast<unsigned char>(*p)))
                {
                    ++p;
                }
                if (*p == '\0')
                {
                    return false;
                }
                char* endPtr = nullptr;
                const float v = std::strtof(p, &endPtr);
                if (endPtr == p || !std::isfinite(v))
                {
                    return false;
                }
                out[i] = v;
                p = endPtr;
            }
            while (*p != '\0' && std::isspace(static_cast<unsigned char>(*p)))
            {
                ++p;
            }
            return *p == '\0';
        }

        bool parseUnsignedInt(std::string_view sv, std::uint32_t& outVal) noexcept
        {
            sv = trimAscii(sv);
            if (sv.empty())
            {
                return false;
            }
            std::uint32_t v = 0u;
            const auto res = std::from_chars(sv.data(), sv.data() + sv.size(), v);
            if (res.ec != std::errc{} || res.ptr != sv.data() + sv.size())
            {
                return false;
            }
            outVal = v;
            return true;
        }

        std::string toLowerAscii(std::string_view s)
        {
            std::string out(s);
            for (char& ch : out)
            {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            return out;
        }

        struct BridgeState
        {
            std::mutex mtx;
            ColorGradeSnapshot snapshot{};
            std::string cachedLutName;
            std::string cachedResolvedPath;
            std::uint64_t cachedFileSize = 0u;
            std::int64_t cachedMtimeTicks = 0;
            std::uint64_t nextRevision = 1u;
            std::uint32_t statCheckCounter = 0u;
            std::atomic<bool> forceReloadRequested{false};
        };

        BridgeState& bridgeState() noexcept
        {
            static BridgeState sState;
            return sState;
        }

        float clampFinite(float v, float lo, float hi, float fallback) noexcept
        {
            return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
        }
    } // namespace

    std::uint16_t floatToHalf(float value) noexcept
    {
        if (!std::isfinite(value))
        {
            return 0u;
        }
        // Clamp to finite binary16 range so LUT samples never generate Inf.
        if (value > 65504.0f) value = 65504.0f;
        if (value < -65504.0f) value = -65504.0f;

        std::uint32_t bits = 0u;
        std::memcpy(&bits, &value, sizeof(bits));
        const std::uint32_t sign = (bits >> 16u) & 0x8000u;
        const std::int32_t exp = static_cast<std::int32_t>((bits >> 23u) & 0xFFu) - 127 + 15;
        std::uint32_t mant = bits & 0x7FFFFFu;

        if (exp <= 0)
        {
            if (exp < -10)
            {
                return static_cast<std::uint16_t>(sign);
            }
            mant |= 0x800000u;
            const std::uint32_t shift = static_cast<std::uint32_t>(14 - exp);
            const std::uint32_t halfMant = mant >> shift;
            const std::uint32_t roundBit = (mant >> (shift - 1u)) & 1u;
            const std::uint32_t sticky = mant & ((1u << (shift - 1u)) - 1u);
            std::uint32_t rounded = halfMant;
            if (roundBit && (sticky != 0u || (halfMant & 1u) != 0u))
            {
                ++rounded;
            }
            return static_cast<std::uint16_t>(sign | rounded);
        }

        if (exp >= 31)
        {
            return static_cast<std::uint16_t>(sign | 0x7BFFu);
        }

        // Round-to-nearest-even in normalized range.
        const std::uint32_t roundBit = (mant >> 12u) & 1u;
        const std::uint32_t sticky = mant & 0xFFFu;
        std::uint32_t halfMant = mant >> 13u;
        std::uint32_t halfExp = static_cast<std::uint32_t>(exp);
        if (roundBit && (sticky != 0u || (halfMant & 1u) != 0u))
        {
            ++halfMant;
            if (halfMant == 0x400u)
            {
                halfMant = 0u;
                ++halfExp;
                if (halfExp >= 31u)
                {
                    return static_cast<std::uint16_t>(sign | 0x7BFFu);
                }
            }
        }
        return static_cast<std::uint16_t>(sign | (halfExp << 10u) | halfMant);
    }

    float halfToFloat(std::uint16_t h) noexcept
    {
        const std::uint32_t sign = (static_cast<std::uint32_t>(h) & 0x8000u) << 16u;
        const std::uint32_t exp = (h >> 10u) & 0x1Fu;
        const std::uint32_t mant = h & 0x3FFu;
        std::uint32_t bits = 0u;
        if (exp == 0u)
        {
            if (mant == 0u)
            {
                bits = sign;
            }
            else
            {
                float f = std::ldexp(static_cast<float>(mant), -24);
                return (sign != 0u) ? -f : f;
            }
        }
        else if (exp == 31u)
        {
            bits = sign | 0x7F800000u | (mant << 13u);
        }
        else
        {
            bits = sign | ((exp + 127u - 15u) << 23u) | (mant << 13u);
        }
        float out = 0.0f;
        std::memcpy(&out, &bits, sizeof(out));
        return out;
    }

    bool parseAdobeCubeText(
        std::string_view text,
        ParsedColorLut3D& outLut,
        std::string* outError)
    {
        outLut = {};
        // Strip UTF-8 BOM if present.
        if (text.size() >= 3u &&
            static_cast<unsigned char>(text[0]) == 0xEFu &&
            static_cast<unsigned char>(text[1]) == 0xBBu &&
            static_cast<unsigned char>(text[2]) == 0xBFu)
        {
            text.remove_prefix(3u);
        }

        std::uint32_t lutSize = 0u;
        std::array<float, 3> domainMin{0.0f, 0.0f, 0.0f};
        std::array<float, 3> domainMax{1.0f, 1.0f, 1.0f};
        std::string title;
        std::vector<std::uint16_t> packed;
        std::size_t expectedVoxels = 0u;
        std::size_t readVoxels = 0u;
        const std::uint16_t oneHalf = floatToHalf(1.0f);

        std::size_t pos = 0u;
        std::size_t lineNo = 0u;
        while (pos < text.size())
        {
            ++lineNo;
            const std::size_t nl = text.find('\n', pos);
            std::string_view rawLine = (nl == std::string_view::npos)
                ? text.substr(pos)
                : text.substr(pos, nl - pos);
            pos = (nl == std::string_view::npos) ? text.size() : (nl + 1u);

            // Strip comment from '#' onward.
            const std::size_t hashPos = rawLine.find('#');
            if (hashPos != std::string_view::npos)
            {
                rawLine = rawLine.substr(0u, hashPos);
            }
            const std::string_view line = trimAscii(rawLine);
            if (line.empty())
            {
                continue;
            }

            // Header keyword or RGB numeric data line?
            const unsigned char firstCh = static_cast<unsigned char>(line[0]);
            if (std::isalpha(firstCh))
            {
                if (readVoxels > 0u)
                {
                    if (outError) *outError = "Unexpected keyword after LUT data began";
                    return false;
                }
                std::size_t sp = 0u;
                while (sp < line.size() && !std::isspace(static_cast<unsigned char>(line[sp])))
                {
                    ++sp;
                }
                const std::string_view key = line.substr(0u, sp);
                const std::string_view rest = trimAscii(line.substr(sp));

                if (key == "TITLE")
                {
                    if (rest.size() >= 2u && rest.front() == '"' && rest.back() == '"')
                    {
                        title.assign(rest.substr(1u, rest.size() - 2u));
                    }
                    else
                    {
                        title.assign(rest);
                    }
                }
                else if (key == "LUT_3D_SIZE")
                {
                    std::uint32_t parsedSize = 0u;
                    if (!parseUnsignedInt(rest, parsedSize) ||
                        parsedSize < kMinLut3DSize ||
                        parsedSize > kMaxLut3DSize)
                    {
                        if (outError) *outError = "Invalid LUT_3D_SIZE (expected 2..65)";
                        return false;
                    }
                    if (lutSize != 0u)
                    {
                        if (outError) *outError = "Duplicate LUT_3D_SIZE header";
                        return false;
                    }
                    lutSize = parsedSize;
                    expectedVoxels =
                        static_cast<std::size_t>(lutSize) *
                        static_cast<std::size_t>(lutSize) *
                        static_cast<std::size_t>(lutSize);
                    packed.reserve(expectedVoxels * 4u);
                }
                else if (key == "LUT_1D_SIZE")
                {
                    if (outError) *outError = "1D .cube LUTs are not supported (expected LUT_3D_SIZE)";
                    return false;
                }
                else if (key == "DOMAIN_MIN")
                {
                    float vals[3] = {};
                    if (!parseThreeFloats(rest, vals))
                    {
                        if (outError) *outError = "Invalid DOMAIN_MIN triple";
                        return false;
                    }
                    domainMin = {vals[0], vals[1], vals[2]};
                }
                else if (key == "DOMAIN_MAX")
                {
                    float vals[3] = {};
                    if (!parseThreeFloats(rest, vals))
                    {
                        if (outError) *outError = "Invalid DOMAIN_MAX triple";
                        return false;
                    }
                    domainMax = {vals[0], vals[1], vals[2]};
                }
                else if (key == "LUT_3D_INPUT_RANGE")
                {
                    // Optional extended header emitted by some grading tools; ignore gracefully.
                    continue;
                }
                else
                {
                    if (outError) *outError = "Unknown .cube keyword: " + std::string(key);
                    return false;
                }
                continue;
            }

            if (lutSize == 0u)
            {
                if (outError) *outError = "LUT data encountered before LUT_3D_SIZE";
                return false;
            }
            if (readVoxels >= expectedVoxels)
            {
                if (outError) *outError = "Too many RGB entries in .cube LUT";
                return false;
            }

            float rgb[3] = {};
            if (!parseThreeFloats(line, rgb))
            {
                if (outError) *outError = "Malformed RGB triple at line " + std::to_string(lineNo);
                return false;
            }
            packed.push_back(floatToHalf(std::clamp(rgb[0], 0.0f, 65504.0f)));
            packed.push_back(floatToHalf(std::clamp(rgb[1], 0.0f, 65504.0f)));
            packed.push_back(floatToHalf(std::clamp(rgb[2], 0.0f, 65504.0f)));
            packed.push_back(oneHalf);
            ++readVoxels;
        }

        if (lutSize == 0u)
        {
            if (outError) *outError = "Missing LUT_3D_SIZE header";
            return false;
        }
        if (readVoxels != expectedVoxels)
        {
            if (outError)
            {
                *outError = "Incomplete .cube LUT (read " + std::to_string(readVoxels) +
                            " of " + std::to_string(expectedVoxels) + " entries)";
            }
            return false;
        }
        for (int c = 0; c < 3; ++c)
        {
            if (!(domainMax[c] > domainMin[c] + 1e-6f))
            {
                if (outError) *outError = "Invalid DOMAIN_MIN / DOMAIN_MAX bounds";
                return false;
            }
        }

        outLut.title = std::move(title);
        outLut.size = lutSize;
        outLut.domainMin = domainMin;
        outLut.domainMax = domainMax;
        outLut.rgba16f = std::move(packed);
        return outLut.valid();
    }

    bool parseAdobeCubeFile(
        const std::string& filePath,
        ParsedColorLut3D& outLut,
        std::string* outError)
    {
        outLut = {};
        if (filePath.empty())
        {
            if (outError) *outError = "Empty LUT path";
            return false;
        }
        std::error_code ec;
        const std::filesystem::path p = utf8ToFsPath(filePath);
        if (!std::filesystem::is_regular_file(p, ec) || ec)
        {
            if (outError) *outError = "LUT file does not exist";
            return false;
        }
        const std::uint64_t fsize = std::filesystem::file_size(p, ec);
        if (ec || fsize == 0u || fsize > kMaxCubeFileBytes)
        {
            if (outError) *outError = "LUT file size out of safe bounds";
            return false;
        }
        std::ifstream f(p, std::ios::binary);
        if (!f.is_open())
        {
            if (outError) *outError = "Failed to open LUT file";
            return false;
        }
        std::string contents(static_cast<std::size_t>(fsize), '\0');
        f.read(contents.data(), static_cast<std::streamsize>(fsize));
        if (!f)
        {
            if (outError) *outError = "Failed to read LUT file";
            return false;
        }
        if (!parseAdobeCubeText(contents, outLut, outError))
        {
            return false;
        }
        outLut.sourcePath = filePath;
        return true;
    }

    bool isSafeLutFileName(std::string_view name) noexcept
    {
        if (name.empty() || name.size() > 240u)
        {
            return false;
        }
        if (!hasCubeExtensionAscii(name))
        {
            return false;
        }
        if (name.find("..") != std::string_view::npos)
        {
            return false;
        }
        for (const unsigned char ch : name)
        {
            if (ch < 0x20u || ch == '/' || ch == '\\' || ch == ':' || ch == '*' ||
                ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|')
            {
                return false;
            }
        }
        return true;
    }

    std::string formatLutDisplayName(std::string_view filename, bool isUserLut)
    {
        std::string_view stem = filename;
        if (hasCubeExtensionAscii(stem))
        {
            stem.remove_suffix(5u);
        }
        std::string pretty;
        pretty.reserve(stem.size() + 16u);
        for (std::size_t i = 0u; i < stem.size(); ++i)
        {
            const char c = stem[i];
            if (c == '_' || c == '-')
            {
                if (!pretty.empty() && pretty.back() != ' ')
                {
                    pretty.push_back(' ');
                }
            }
            else
            {
                // Split CamelCase cleanly (e.g. "GoldenHour" -> "Golden Hour").
                if (i > 0u &&
                    std::isupper(static_cast<unsigned char>(c)) &&
                    std::islower(static_cast<unsigned char>(stem[i - 1u])) &&
                    !pretty.empty() && pretty.back() != ' ')
                {
                    pretty.push_back(' ');
                }
                pretty.push_back(c);
            }
        }
        if (pretty.empty())
        {
            pretty.assign(filename);
        }
        if (isUserLut)
        {
            pretty += " (Custom)";
        }
        return pretty;
    }

    std::vector<ColorLutEntry> discoverColorLuts(
        const std::string& appLutsDir,
        const std::string& userLutsDir)
    {
        // Map by lowercase filename so user LUTs override built-in LUTs cleanly without duplicates.
        std::map<std::string, ColorLutEntry> entriesByLower;

        auto scanDir = [&](const std::string& dirStr, bool isUser) {
            if (dirStr.empty())
            {
                return;
            }
            std::error_code ec;
            const std::filesystem::path dirPath = utf8ToFsPath(dirStr);
            if (!std::filesystem::is_directory(dirPath, ec) || ec)
            {
                return;
            }
            for (const auto& entry : std::filesystem::directory_iterator(dirPath, ec))
            {
                if (ec)
                {
                    break;
                }
                if (!entry.is_regular_file(ec) || ec)
                {
                    continue;
                }
                const std::string fname = fsPathToUtf8(entry.path().filename());
                if (!isSafeLutFileName(fname))
                {
                    continue;
                }
                ColorLutEntry item;
                item.id = fname;
                item.displayName = formatLutDisplayName(fname, isUser);
                item.fullPath = fsPathToUtf8(entry.path());
                item.isUserLut = isUser;
                entriesByLower[toLowerAscii(fname)] = std::move(item);
            }
        };

        scanDir(appLutsDir, false);
        scanDir(userLutsDir, true);

        std::vector<ColorLutEntry> out;
        out.reserve(entriesByLower.size());
        for (auto& kv : entriesByLower)
        {
            out.push_back(std::move(kv.second));
        }
        return out;
    }

    std::string resolveColorLutPath(
        std::string_view lutName,
        const std::string& appLutsDir,
        const std::string& userLutsDir)
    {
        lutName = trimAscii(lutName);
        if (lutName.empty())
        {
            return {};
        }

        std::error_code ec;
        if (isSafeLutFileName(lutName))
        {
            if (!userLutsDir.empty())
            {
                const std::filesystem::path p = utf8ToFsPath(userLutsDir) / utf8ToFsPath(lutName);
                if (std::filesystem::is_regular_file(p, ec) && !ec)
                {
                    return fsPathToUtf8(p);
                }
            }
            if (!appLutsDir.empty())
            {
                const std::filesystem::path p = utf8ToFsPath(appLutsDir) / utf8ToFsPath(lutName);
                if (std::filesystem::is_regular_file(p, ec) && !ec)
                {
                    return fsPathToUtf8(p);
                }
            }
            return {};
        }

        // Allow an explicit absolute .cube path (never relative traversal).
        if (hasCubeExtensionAscii(lutName) && lutName.find("..") == std::string_view::npos)
        {
            const std::filesystem::path p = utf8ToFsPath(lutName);
            if (p.is_absolute() && std::filesystem::is_regular_file(p, ec) && !ec)
            {
                return fsPathToUtf8(p);
            }
        }
        return {};
    }

    void updateAndPublishColorGradeSnapshot(
        std::string_view lutName,
        const std::string& appLutsDir,
        const std::string& userLutsDir,
        float lutStrength,
        float temperature,
        float tint,
        float contrast,
        float saturation,
        float vibrance,
        bool forceReload)
    {
        BridgeState& st = bridgeState();
        const std::string trimmedName(trimAscii(lutName));
        const bool forced = forceReload || st.forceReloadRequested.exchange(false, std::memory_order_acq_rel);

        bool needReload = false;
        std::string pathToLoad;
        std::uint64_t newFileSize = 0u;
        std::int64_t newMtimeTicks = 0;

        {
            std::lock_guard<std::mutex> lock(st.mtx);
            st.snapshot.temperature = clampFinite(temperature, -1.0f, 1.0f, 0.0f);
            st.snapshot.tint        = clampFinite(tint,        -1.0f, 1.0f, 0.0f);
            st.snapshot.contrast    = clampFinite(contrast,     0.5f, 1.5f, 1.0f);
            st.snapshot.saturation  = clampFinite(saturation,   0.0f, 2.0f, 1.0f);
            st.snapshot.vibrance    = clampFinite(vibrance,    -1.0f, 1.0f, 0.0f);
            st.snapshot.lutStrength = clampFinite(lutStrength,  0.0f, 1.0f, 0.0f);

            if (trimmedName.empty())
            {
                if (!st.cachedLutName.empty() || st.snapshot.lut != nullptr)
                {
                    st.cachedLutName.clear();
                    st.cachedResolvedPath.clear();
                    st.cachedFileSize = 0u;
                    st.cachedMtimeTicks = 0;
                    st.snapshot.lut.reset();
                    st.snapshot.lutRevision = st.nextRevision++;
                }
                return;
            }

            const bool nameChanged = (trimmedName != st.cachedLutName);
            const bool periodicStat = (++st.statCheckCounter >= 60u);
            if (periodicStat)
            {
                st.statCheckCounter = 0u;
            }

            if (nameChanged || forced || periodicStat)
            {
                pathToLoad = resolveColorLutPath(trimmedName, appLutsDir, userLutsDir);
                if (pathToLoad.empty())
                {
                    st.cachedLutName = trimmedName;
                    st.cachedResolvedPath.clear();
                    st.cachedFileSize = 0u;
                    st.cachedMtimeTicks = 0;
                    if (st.snapshot.lut != nullptr)
                    {
                        st.snapshot.lut.reset();
                        st.snapshot.lutRevision = st.nextRevision++;
                    }
                    return;
                }
                std::error_code ec;
                const std::filesystem::path p = utf8ToFsPath(pathToLoad);
                newFileSize = std::filesystem::file_size(p, ec);
                const auto mtime = std::filesystem::last_write_time(p, ec);
                newMtimeTicks = ec ? 0 : static_cast<std::int64_t>(mtime.time_since_epoch().count());

                if (nameChanged || forced ||
                    pathToLoad != st.cachedResolvedPath ||
                    newFileSize != st.cachedFileSize ||
                    newMtimeTicks != st.cachedMtimeTicks ||
                    st.snapshot.lut == nullptr)
                {
                    needReload = true;
                }
            }
        }

        if (!needReload)
        {
            return;
        }

        auto parsed = std::make_shared<ParsedColorLut3D>();
        std::string parseErr;
        const bool ok = parseAdobeCubeFile(pathToLoad, *parsed, &parseErr);

        std::lock_guard<std::mutex> lock(st.mtx);
        st.cachedLutName = trimmedName;
        st.cachedResolvedPath = pathToLoad;
        st.cachedFileSize = newFileSize;
        st.cachedMtimeTicks = newMtimeTicks;
        if (ok && parsed->valid())
        {
            st.snapshot.lut = std::move(parsed);
            st.snapshot.lutRevision = st.nextRevision++;
        }
        else if (st.snapshot.lut != nullptr)
        {
            st.snapshot.lut.reset();
            st.snapshot.lutRevision = st.nextRevision++;
        }
    }

    ColorGradeSnapshot consumeColorGradeSnapshot()
    {
        BridgeState& st = bridgeState();
        std::lock_guard<std::mutex> lock(st.mtx);
        return st.snapshot;
    }

    void invalidateCachedLutReload() noexcept
    {
        bridgeState().forceReloadRequested.store(true, std::memory_order_release);
    }

    void resetColorGradeSnapshotForTests()
    {
        BridgeState& st = bridgeState();
        std::lock_guard<std::mutex> lock(st.mtx);
        st.snapshot = {};
        st.cachedLutName.clear();
        st.cachedResolvedPath.clear();
        st.cachedFileSize = 0u;
        st.cachedMtimeTicks = 0;
        st.nextRevision = 1u;
        st.statCheckCounter = 0u;
        st.forceReloadRequested.store(false, std::memory_order_relaxed);
    }
} // namespace firedodo_color_lut
