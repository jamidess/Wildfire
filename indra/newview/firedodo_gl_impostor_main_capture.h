// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_billboard.h"
#include "firedodo_native_tree.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace firedodo_native
{
// Query the linked and bound stock deferred billboard V/F contract. The
// texture names are used ONLY to prove the three source bindings and their
// sampler metadata. No image/depth pixels or rendered GL cache planes enter
// the native draw. Uniform reflection precedes every bounded float read.
template<class Api>
bool captureImpostorMainDrawState(Api& api,std::uint32_t program,
    const std::array<std::uint32_t,3>& expectedTextures,std::uint32_t width,std::uint32_t height,
    ImpostorBillboardDraw& output,std::string& diagnostic,bool hasClipControl=false)
{
    diagnostic.clear();
    const auto fail=[&](const auto& reason) { try { diagnostic=reason; } catch(...) { diagnostic.clear(); } return false; };
    if(!program || !width || !height || width>4096 || height>4096 ||
       std::any_of(expectedTextures.begin(),expectedTextures.end(),[](std::uint32_t name) { return !name; }))
        return fail("invalid-impostor-main-program-textures-or-viewport");
    if(!api.glGetIntegerv || !api.glGetProgramiv || !api.glGetActiveUniform ||
       !api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetUniformiv ||
       !api.glGetDoublev || !api.glGetBooleanv || !api.glGetBooleani_v ||
       !api.glIsEnabled || !api.glIsEnabledi || !api.glActiveTexture ||
       !api.glGetTextureParameteriv || !api.glGetError) return fail("missing-impostor-main-state-entry-point");
    try {
        const auto integer=[&](std::uint32_t name) { int value=0; api.glGetIntegerv(name,&value); return value; };
        const int current=integer(0x8b8d);
        if(api.glGetError()!=0 || current<=0 || static_cast<std::uint32_t>(current)!=program)
            return fail("impostor-main-current-program");
        int linked=0,count=0,capacity=0;
        api.glGetProgramiv(program,0x8b82,&linked); api.glGetProgramiv(program,0x8b86,&count);
        api.glGetProgramiv(program,0x8b87,&capacity);
        if(api.glGetError()!=0 || !linked || count<6 || count>16384 || capacity<=0 || capacity>4096)
            return fail("invalid-impostor-main-linked-reflection");
        struct Uniform { const char* name; std::uint32_t type; bool found=false; };
        constexpr std::uint32_t matrix=0x8b5c,scalar=0x1406,sampler=0x8b5e;
        std::array<Uniform,6> fields{{{"modelview_projection_matrix",matrix,false},
            {"texture_matrix0",matrix,false},{"minimum_alpha",scalar,false},
            {"diffuseMap",sampler,false},{"specularMap",sampler,false},{"normalMap",sampler,false}}};
        std::vector<char> name(static_cast<std::size_t>(capacity),0);
        for(int at=0;at<count;++at) {
            int length=0,size=0; std::uint32_t type=0;
            api.glGetActiveUniform(program,static_cast<std::uint32_t>(at),capacity,&length,&size,&type,name.data());
            if(api.glGetError()!=0 || length<=0 || length>=capacity) return fail("impostor-main-active-uniform-query");
            const std::string observed(name.data(),static_cast<std::size_t>(length));
            for(auto& field:fields) {
                const auto n=std::strlen(field.name);
                if(observed.size()>n && observed.compare(0,n,field.name)==0 && observed[n]=='[')
                    return fail(std::string("impostor-main-indexed-uniform:")+field.name);
                if(observed==field.name) {
                    if(field.found || size!=1 || type!=field.type)
                        return fail(std::string("impostor-main-uniform-type-or-count:")+field.name);
                    field.found=true;
                }
            }
        }
        std::array<int,6> locations{};
        for(unsigned field=0;field<fields.size();++field) {
            if(!fields[field].found) return fail(std::string("missing-impostor-main-uniform:")+fields[field].name);
            locations[field]=api.glGetUniformLocation(program,fields[field].name);
            if(api.glGetError()!=0 || locations[field]<0)
                return fail(std::string("impostor-main-uniform-location:")+fields[field].name);
        }
        ImpostorBillboardState state;
        std::array<float,16> mvp{},uv{},cutoff{};
        api.glGetUniformfv(program,locations[0],mvp.data()); api.glGetUniformfv(program,locations[1],uv.data());
        api.glGetUniformfv(program,locations[2],cutoff.data());
        if(api.glGetError()!=0 || !std::all_of(mvp.begin(),mvp.end(),[](float v) { return std::isfinite(v); }) ||
           !std::all_of(uv.begin(),uv.end(),[](float v) { return std::isfinite(v); }) || !std::isfinite(cutoff[0]))
            return fail("nonfinite-or-failed-impostor-main-matrices");
        state.minimumAlpha=cutoff[0];
        state.depthTest=api.glIsEnabled(0x0b71)!=0; unsigned char depthWrite=0;
        api.glGetBooleanv(0x0b72,&depthWrite); state.depthWrite=depthWrite!=0;
        state.depthFunction=static_cast<std::uint32_t>(integer(0x0b74));
        state.cullEnabled=api.glIsEnabled(0x0b44)!=0;
        state.cullFace=static_cast<std::uint32_t>(integer(0x0b45));
        state.frontFace=static_cast<std::uint32_t>(integer(0x0b46));
        for(unsigned plane=0;plane<4;++plane) {
            if(api.glIsEnabledi(0x0be2,plane)) return fail("unsupported-impostor-main-mrt-blend");
            std::array<unsigned char,4> mask{}; api.glGetBooleani_v(0x0c23,plane,mask.data());
            state.colorWriteMasks[plane]=0;
            for(unsigned lane=0;lane<4;++lane) if(mask[lane]) state.colorWriteMasks[plane]|=static_cast<std::uint8_t>(1u<<lane);
        }
        double range[2]={}; api.glGetDoublev(0x0b70,range);
        if(range[0]!=0 || range[1]!=1 || (hasClipControl && (integer(0x935c)!=0x8ca1 || integer(0x935d)!=0x935e)))
            return fail("unsupported-impostor-main-depth-range-or-clip-control");
        if(api.glIsEnabled(0x0bf2) || api.glIsEnabled(0x0b90) || api.glIsEnabled(0x8037) ||
           api.glIsEnabled(0x864f) || api.glIsEnabled(0x8c89)) return fail("unsupported-impostor-main-raster-state");
        for(unsigned plane=0;plane<8;++plane) if(api.glIsEnabled(0x3000+plane))
            return fail("unsupported-impostor-main-user-clip-distance");
        int polygon[2]={}; api.glGetIntegerv(0x0b40,polygon); if(integer(0x9126)&1) polygon[1]=polygon[0];
        if(polygon[0]!=0x1b02 || polygon[1]!=0x1b02) return fail("unsupported-impostor-main-polygon-mode");
        std::array<int,4> viewport{}; api.glGetIntegerv(0x0ba2,viewport.data());
        if(viewport[0]!=0 || viewport[1]!=0 || viewport[2]!=static_cast<int>(width) || viewport[3]!=static_cast<int>(height))
            return fail("impostor-main-viewport-mismatch");
        if(api.glIsEnabledi(0x0c11,0)) {
            std::array<int,4> box{}; api.glGetIntegerv(0x0c10,box.data());
            if(box[2]<0 || box[3]<0 || box[0]>0 || box[1]>0 ||
               std::int64_t(box[0])+box[2]<viewport[2] || std::int64_t(box[1])+box[3]<viewport[3])
                return fail("unsupported-impostor-main-scissor");
        }
        if(api.glGetError()!=0 || !state.valid()) return fail("invalid-impostor-main-raster-query-or-state");
        constexpr std::uint32_t texture0=0x84c0;
        const int original=integer(0x84e0),maxUnits=integer(0x8b4d);
        if(api.glGetError()!=0 || original<static_cast<int>(texture0) || maxUnits<=0 ||
           static_cast<std::uint32_t>(original)-texture0>=static_cast<std::uint32_t>(maxUnits))
            return fail("impostor-main-original-texture-unit");
        struct Restore { Api& api; std::uint32_t original; bool done=false;
            ~Restore() { if(!done) api.glActiveTexture(original); }
            bool restore() { api.glActiveTexture(original); done=true; return api.glGetError()==0; }
        } restore{api,static_cast<std::uint32_t>(original)};
        std::array<int,3> units{};
        for(unsigned plane=0;plane<3;++plane) {
            api.glGetUniformiv(program,locations[3+plane],&units[plane]);
            if(api.glGetError()!=0 || units[plane]<0 || units[plane]>=maxUnits) return fail("impostor-main-sampler-unit");
            api.glActiveTexture(texture0+static_cast<std::uint32_t>(units[plane]));
            const int binding=integer(0x8069),selectedSampler=integer(0x8919);
            if(api.glGetError()!=0 || binding<=0 || static_cast<std::uint32_t>(binding)!=expectedTextures[plane] || selectedSampler!=0)
                return fail("impostor-main-source-binding-or-sampler-object");
            constexpr std::array<std::uint32_t,10> names{{0x2801,0x2800,0x2802,0x2803,0x8e42,0x8e43,0x8e44,0x8e45,0x813c,0x884c}};
            const std::array<int,10> expected{{plane==0?0x2600:0x2601,plane==0?0x2600:0x2601,
                0x8370,0x8370,0x1903,0x1904,0x1905,0x1906,0,0}};
            for(unsigned field=0;field<names.size();++field) {
                int value=0; api.glGetTextureParameteriv(expectedTextures[plane],names[field],&value);
                if(api.glGetError()!=0 || value!=expected[field]) return fail("unsupported-impostor-main-texture-sampler-metadata");
            }
        }
        if(!restore.restore()) return fail("impostor-main-active-texture-restore");
        output.state=state; output.modelViewProjection=treeClipFromOpenGL(mvp);
        output.textureMatrix=treeMatrixFromOpenGL(uv); return true;
    }
    catch(...) { return fail("impostor-main-state-observation-allocation"); }
}
}
