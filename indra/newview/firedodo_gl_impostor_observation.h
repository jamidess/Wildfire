// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_observation.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <new>
#include <string>
#include <utility>

namespace firedodo_native
{
namespace impostor_observation_detail
{
// Numeric GL constants keep the observer usable with independent CPU mocks.
// No GL object is bound or attached while checking the actual source names.
inline constexpr std::array<std::uint32_t,8> packNames{{
    0x0d05, // GL_PACK_ALIGNMENT
    0x0d02, // GL_PACK_ROW_LENGTH
    0x0d03, // GL_PACK_SKIP_ROWS
    0x0d04, // GL_PACK_SKIP_PIXELS
    0x806c, // GL_PACK_IMAGE_HEIGHT
    0x806b, // GL_PACK_SKIP_IMAGES
    0x0d00, // GL_PACK_SWAP_BYTES
    0x0d01  // GL_PACK_LSB_FIRST
}};

template<class Api>
struct PackRestore
{
    Api& api;
    std::array<int,8> values{};
    int buffer=0;
    bool armed=false;

    void restore() noexcept
    {
        if(!armed) return;
        // Every saved pack field is restored even when a prior read failed.
        // A GL error is observed by the explicit successful-path check below.
        for(std::size_t at=0;at<packNames.size();++at)
            api.glPixelStorei(packNames[at],values[at]);
        api.glBindBuffer(0x88eb /* GL_PIXEL_PACK_BUFFER */,static_cast<std::uint32_t>(buffer));
        armed=false;
    }
    ~PackRestore() { restore(); }
};
}

// Read-only evidence from the explicit self source, after its final alpha
// mask. These independent GL observations are never a renderer input or part
// of ImpostorGenerationSource. DSA preserves FBO and texture bindings; output
// remains bottom-row-first, matching glGetTextureImage's original row order.
template<class Api>
bool captureImpostorObservation(Api& api,const std::array<std::uint32_t,3>& colors,
    std::uint32_t depth,Extent extent,ImpostorObservationPixels& output,std::string& diagnostic)
{
    output={}; diagnostic.clear();
    const auto reject=[&](const char* reason) { diagnostic=reason; return false; };
    if(!api.glGetTextureImage || !api.glGetTextureLevelParameteriv || !api.glGetIntegerv ||
       !api.glBindBuffer || !api.glPixelStorei || !api.glGetError)
        return reject("impostor-observation-missing-gl-entry-point");
    if(!extent.width || !extent.height || extent.width>512 || extent.height>512)
        return reject("impostor-observation-extent");
    const std::array<std::uint32_t,4> names{{colors[0],colors[1],colors[2],depth}};
    for(std::size_t at=0;at<names.size();++at) {
        if(!names[at]) return reject("impostor-observation-missing-source-name");
        for(std::size_t before=0;before<at;++before)
            if(names[before]==names[at]) return reject("impostor-observation-aliased-source-name");
    }
    if(api.glGetError()!=0) return reject("impostor-observation-preexisting-gl-error");

    try {
        const auto parameter=[&](std::uint32_t texture,std::uint32_t name) {
            int value=0; api.glGetTextureLevelParameteriv(texture,0,name,&value); return value;
        };
        constexpr std::array<std::uint32_t,4> componentBits{{0x805c,0x805d,0x805e,0x805f}};
        constexpr std::array<std::uint32_t,4> componentTypes{{0x8c10,0x8c11,0x8c12,0x8c13}};
        for(std::size_t at=0;at<names.size();++at) {
            const auto name=names[at];
            const auto width=parameter(name,0x1000 /* GL_TEXTURE_WIDTH */);
            const auto height=parameter(name,0x1001 /* GL_TEXTURE_HEIGHT */);
            const auto layers=parameter(name,0x8071 /* GL_TEXTURE_DEPTH */);
            const auto format=parameter(name,0x1003 /* GL_TEXTURE_INTERNAL_FORMAT */);
            const auto compressed=parameter(name,0x86a1 /* GL_TEXTURE_COMPRESSED */);
            if(api.glGetError()!=0) return reject("impostor-observation-source-level-query");
            if(width!=static_cast<int>(extent.width) || height!=static_cast<int>(extent.height) || layers!=1 || compressed)
                return reject("impostor-observation-source-layout");
            if(at==3) {
                // The viewer owns GL_DEPTH_COMPONENT24, independently of the
                // native atlas's typeless D24S8 allocation and SRV format.
                const auto bits=parameter(name,0x884a /* GL_TEXTURE_DEPTH_SIZE */);
                const auto type=parameter(name,0x8c16 /* GL_TEXTURE_DEPTH_TYPE */);
                if(api.glGetError()!=0) return reject("impostor-observation-depth-storage-query");
                if(format!=0x81a6 /* GL_DEPTH_COMPONENT24 */ || bits!=24 || type!=0x8c17 /* GL_UNSIGNED_NORMALIZED */)
                    return reject("impostor-observation-depth-storage");
            } else {
                const bool accepted=at==2?format==0x805b /* GL_RGBA16 */:
                    (format==0x1908 /* GL_RGBA */ || format==0x8058 /* GL_RGBA8 */);
                if(!accepted) return reject("impostor-observation-color-format");
                for(std::size_t channel=0;channel<componentBits.size();++channel) {
                    const auto bits=parameter(name,componentBits[channel]);
                    const auto type=parameter(name,componentTypes[channel]);
                    if(api.glGetError()!=0) return reject("impostor-observation-color-storage-query");
                    if(bits!=(at==2?16:8) || type!=0x8c17 /* GL_UNSIGNED_NORMALIZED */)
                        return reject("impostor-observation-color-storage");
                }
            }
        }

        ImpostorObservationPixels candidate; candidate.extent=extent;
        const auto pixels=std::size_t(extent.width)*extent.height;
        for(auto& plane:candidate.colors) plane.resize(pixels*4);
        candidate.depth.resize(pixels);

        impostor_observation_detail::PackRestore<Api> pack{api};
        api.glGetIntegerv(0x88ed /* GL_PIXEL_PACK_BUFFER_BINDING */,&pack.buffer);
        for(std::size_t at=0;at<pack.values.size();++at)
            api.glGetIntegerv(impostor_observation_detail::packNames[at],&pack.values[at]);
        if(api.glGetError()!=0) return reject("impostor-observation-pack-query");
        if(pack.buffer<0 || (pack.values[0]!=1 && pack.values[0]!=2 && pack.values[0]!=4 && pack.values[0]!=8))
            return reject("impostor-observation-pack-state");
        for(std::size_t at=1;at<pack.values.size();++at)
            if(pack.values[at]<0 || (at>=6 && pack.values[at]>1))
                return reject("impostor-observation-pack-state");

        pack.armed=true;
        api.glBindBuffer(0x88eb /* GL_PIXEL_PACK_BUFFER */,0);
        for(std::size_t at=0;at<pack.values.size();++at)
            api.glPixelStorei(impostor_observation_detail::packNames[at],at==0?1:0);
        if(api.glGetError()!=0) {
            pack.restore(); const auto restoreError=api.glGetError();
            return reject(restoreError?"impostor-observation-pack-restore":"impostor-observation-pack-setup");
        }

        bool read=false;
        for(std::size_t at=0;at<candidate.colors.size();++at) {
            auto& plane=candidate.colors[at];
            api.glGetTextureImage(names[at],0,0x1908 /* GL_RGBA */,0x1406 /* GL_FLOAT */,
                static_cast<int>(plane.size()*sizeof(float)),plane.data());
            if(api.glGetError()!=0) { read=true; break; }
        }
        if(!read) {
            api.glGetTextureImage(depth,0,0x1902 /* GL_DEPTH_COMPONENT */,0x1406 /* GL_FLOAT */,
                static_cast<int>(candidate.depth.size()*sizeof(float)),candidate.depth.data());
            read=api.glGetError()!=0;
        }
        pack.restore();
        if(api.glGetError()!=0) return reject("impostor-observation-pack-restore");
        if(read) return reject("impostor-observation-texture-read");
        if(!candidate.valid()) return reject("impostor-observation-invalid-pixels");
        output=std::move(candidate); return true;
    }
    catch(const std::bad_alloc&) { return reject("impostor-observation-allocation"); }
    catch(...) { return reject("impostor-observation-exception"); }
}
}
