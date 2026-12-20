// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_native_regression_artifacts.h"
#include <array>
#include <chrono>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace native_regression_artifacts_test
{
using namespace firedodo_native;
namespace detail = native_regression_artifacts_detail;
static unsigned checks = 0;
static void require(bool condition, const char* label)
{
    ++checks;
    if (!condition) throw std::runtime_error(label);
}
static std::uint32_t u32(const std::vector<std::uint8_t>& bytes, std::size_t at)
{
    std::uint32_t result = 0;
    for (unsigned part = 0; part != 4; ++part) result |= std::uint32_t(bytes.at(at + part)) << (8 * part);
    return result;
}
static void encoding()
{
    const std::array<float, 16> pixels{{1,0,0,1, 0,1,0,0, 0,0,1,-2, 1,1,1,2}};
    const auto original = pixels;
    std::vector<std::uint8_t> encoded{9,8,7};
    std::string diagnostic = "old diagnostic";
    require(encodeNativeRegressionBmp(2, 2, pixels.data(), pixels.size(), encoded, &diagnostic), "2x2 RGBA encodes");
    require(diagnostic.empty(), "successful encode clears diagnostic");
    require(pixels == original, "diagnostic conversion does not mutate caller pixels");
    require(encoded.size() == 70, "BMP includes 54-byte header and two padded rows");
    require(encoded[0] == 'B' && encoded[1] == 'M', "BMP signature");
    require(u32(encoded,2) == 70 && u32(encoded,6) == 0 && u32(encoded,10) == 54, "file size, reserved bytes and pixel offset exact");
    require(u32(encoded,14) == 40 && u32(encoded,18) == 2 && u32(encoded,22) == 0xfffffffeu, "DIB extent explicitly top-down");
    require(encoded[26] == 1 && encoded[27] == 0 && encoded[28] == 24 && encoded[29] == 0, "one plane and 24-bit BGR");
    require(u32(encoded,30) == 0 && u32(encoded,34) == 16, "uncompressed pixel length");
    for (std::size_t at = 38; at != 54; ++at) require(encoded[at] == 0, "unused DIB fields zero");
    const std::array<std::uint8_t, 16> expected{{0,0,255, 0,255,0, 0,0, 255,0,0, 255,255,255, 0,0}};
    for (std::size_t at = 0; at != expected.size(); ++at)
        require(encoded[54 + at] == expected[at], "top row precedes bottom, exact BGR and zero padding");

    const std::array<float, 4> clamped{{-.1f,.5f,1.2f,100.f}};
    require(encodeNativeRegressionBmp(1, 1, clamped.data(), clamped.size(), encoded), "finite HDR/out-of-range input stores SDR diagnostic");
    require(encoded.size() == 58 && encoded[54] == 255 && encoded[55] == 128 && encoded[56] == 0 && encoded[57] == 0,
        "clamp before nearest-byte rounding, no gamma mapping");
    const std::array<float, 4> quarter{{0.f,.25f,.75f,-100.f}};
    require(encodeNativeRegressionBmp(1, 1, quarter.data(), quarter.size(), encoded), "finite alpha is ignored");
    require(encoded[54] == 191 && encoded[55] == 64 && encoded[56] == 0, "quarter-channel rounding exact");
    auto alphaOnly = quarter; alphaOnly[3] = 100.f;
    std::vector<std::uint8_t> same;
    require(encodeNativeRegressionBmp(1, 1, alphaOnly.data(), alphaOnly.size(), same) && same == encoded, "alpha does not composite or alter RGB");

    std::array<float, 12> wide{{1,0,0,1, 0,1,0,1, 0,0,1,1}};
    require(encodeNativeRegressionBmp(3, 1, wide.data(), wide.size(), encoded), "odd width encodes");
    require(encoded.size() == 66 && u32(encoded,34) == 12 && encoded[63] == 0 && encoded[64] == 0 && encoded[65] == 0,
        "odd-width row padding is fully initialized");
    require(encodeNativeRegressionBmp(3, 1, wide.data(), wide.size(), same) && same == encoded, "encoding is byte deterministic");
}
static void rejection()
{
    const std::array<float, 4> pixel{{.1f,.2f,.3f,1.f}};
    const std::vector<std::uint8_t> sentinel{3,1,4,1,5};
    auto rejected = [&](std::uint32_t width, std::uint32_t height, const float* input, std::size_t count, const char* label)
    {
        auto bytes = sentinel; std::string diagnostic;
        require(!encodeNativeRegressionBmp(width, height, input, count, bytes, &diagnostic), label);
        require(bytes == sentinel && !diagnostic.empty(), "rejected encode preserves output and supplies reason");
    };
    rejected(0,1,pixel.data(),4,"zero width rejects");
    rejected(1,0,pixel.data(),4,"zero height rejects");
    rejected(0x80000000u,1,pixel.data(),4,"unsigned-only width cannot enter signed BMP extent");
    rejected(1,0x80000000u,pixel.data(),4,"unsigned-only height cannot enter signed BMP extent");
    rejected(0x7fffffffu,0x7fffffffu,pixel.data(),4,"oversized extent rejects before any input scan or allocation");
    rejected(89478467u,1,pixel.data(),4,"one row larger than encoded-byte cap rejects");
    rejected(1,67108864u,pixel.data(),4,"padded-height output larger than cap rejects");
    rejected(1,1,nullptr,4,"null input rejects");
    rejected(1,1,pixel.data(),3,"short RGBA count rejects");
    rejected(1,1,pixel.data(),5,"trailing RGBA count rejects without reading it");
    rejected(1,1,pixel.data(),(std::numeric_limits<std::size_t>::max)(),"huge count rejects before input scan");
    const std::array<float, 3> invalid{{(std::numeric_limits<float>::quiet_NaN)(),
        (std::numeric_limits<float>::infinity)(), -(std::numeric_limits<float>::infinity)()}};
    for (float value : invalid)
        for (std::size_t channel = 0; channel != 4; ++channel)
        {
            auto nonfinite = pixel; nonfinite[channel] = value;
            rejected(1,1,nonfinite.data(),4,"nonfinite RGBA channel rejects, including discarded alpha");
        }
    detail::BmpLayout admitted;
    std::string diagnostic;
    require(detail::layout(89478466u,1,admitted,&diagnostic) && admitted.fileBytes == nativeRegressionBmpMaxBytes - 2,
        "largest whole padded row under 256 MiB is admitted arithmetically without allocation");
    const auto retained = admitted;
    require(!detail::layout(89478467u,1,admitted,&diagnostic) && admitted.fileBytes == retained.fileBytes &&
        admitted.rowBytes == retained.rowBytes && admitted.rgbaFloatCount == retained.rgbaFloatCount,
        "overflow/budget layout failure is atomic");
}
struct TemporaryDirectory
{
    std::filesystem::path path;
    TemporaryDirectory()
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        for (unsigned attempt = 0; attempt != 32; ++attempt)
        {
            const auto candidate = std::filesystem::temp_directory_path() /
                ("firedodo-native-regression-artifacts-" + std::to_string(stamp) + "-" + std::to_string(attempt));
            if (std::filesystem::create_directory(candidate)) { path = candidate; return; }
        }
        throw std::runtime_error("unique temporary diagnostic directory unavailable");
    }
    ~TemporaryDirectory()
    {
        std::error_code ignored;
        std::filesystem::remove(path / "readback.bmp", ignored);
        std::filesystem::remove(path, ignored);
    }
};
static std::vector<std::uint8_t> read(const std::filesystem::path& path)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("written diagnostic cannot be reopened");
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
}
static void filesystem()
{
    TemporaryDirectory folder;
    const auto path = folder.path / "readback.bmp";
    const std::array<float, 4> pixel{{.5f,.25f,.75f,1.f}};
    std::vector<std::uint8_t> expected;
    std::string diagnostic;
    require(encodeNativeRegressionBmp(1,1,pixel.data(),pixel.size(),expected),"file fixture encodes");
    require(writeNativeRegressionBmp(path,1,1,pixel.data(),pixel.size(),&diagnostic),"controlled preexisting directory receives BMP");
    require(diagnostic.empty() && read(path) == expected,"filesystem wrapper writes exact encoded bytes");
    auto invalid = pixel; invalid[3] = (std::numeric_limits<float>::quiet_NaN)();
    require(!writeNativeRegressionBmp(path,1,1,invalid.data(),invalid.size(),&diagnostic) && !diagnostic.empty(),
        "invalid image rejects before opening an existing file");
    require(read(path) == expected,"invalid write preserves preexisting diagnostic");
    const std::array<float, 8> replacement{{1,0,0,1, 0,0,1,1}};
    require(encodeNativeRegressionBmp(1,2,replacement.data(),replacement.size(),expected),"replacement fixture encodes");
    require(writeNativeRegressionBmp(path,1,2,replacement.data(),replacement.size()) && read(path) == expected,
        "valid write replaces only the caller-selected artifact exactly");
    require(!writeNativeRegressionBmp({},1,1,pixel.data(),pixel.size(),&diagnostic) && !diagnostic.empty(),"empty path rejects");
    const auto missing = folder.path / "not-created" / "readback.bmp";
    require(!writeNativeRegressionBmp(missing,1,1,pixel.data(),pixel.size(),&diagnostic) && !diagnostic.empty(),"missing parent reports open failure");
    require(!std::filesystem::exists(missing.parent_path()),"writer does not create directories");
    require(!writeNativeRegressionBmp(folder.path,1,1,pixel.data(),pixel.size(),&diagnostic) && !diagnostic.empty(),"directory target reports open failure");
}
} // namespace native_regression_artifacts_test

int main()
{
    namespace test = native_regression_artifacts_test;
    try
    {
        test::encoding(); test::rejection(); test::filesystem();
        std::cout << "Native regression artifacts CPU PASS checks=" << test::checks
            << " topDownBgr24=1 maxEncodedBytes=" << firedodo_native::nativeRegressionBmpMaxBytes
            << " gpuWork=0 importedImages=0 referenceComparisons=0\n";
        return 0;
    }
    catch (const std::exception& failure)
    {
        std::cerr << "Native regression artifacts CPU FAIL checks=" << test::checks << ": " << failure.what() << '\n';
        return 1;
    }
}
