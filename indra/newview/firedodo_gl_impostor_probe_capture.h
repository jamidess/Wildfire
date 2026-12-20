// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>

namespace firedodo_native
{
struct ImpostorDefaultProbeBindingExpected
{
    std::uint32_t irradianceTexture=0,uniformBuffer=0;
    std::uint64_t uniformBufferBytes=0;
    std::array<float,9> environmentTransform{}; // Native row-major matrix.
    // parameters.w is source-eye center.z minus radius, a signed near bound.
    std::array<float,4> sphere{},parameters{};
    std::array<std::int32_t,4> index{};
    std::int32_t count=1;
    static constexpr std::uint64_t bufferBytes=49248;
    static constexpr std::ptrdiff_t sphereOffset=16448,parametersOffset=20544,indexOffset=24656,countOffset=49232;
    bool valid() const {
        if(!irradianceTexture || !uniformBuffer || uniformBufferBytes!=bufferBytes || count!=1 ||
           index[0]!=0 || index[3]!=0 || sphere[3]!=4096.f || parameters[0]<0.f || parameters[0]>64.f ||
           parameters[1]<0.f || parameters[1]>64.f || parameters[2]<=0.f || parameters[2]>1.f) return false;
        for(float value:environmentTransform) if(!std::isfinite(value)) return false;
        for(float value:sphere) if(!std::isfinite(value)) return false;
        for(float value:parameters) if(!std::isfinite(value)) return false;
        return true;
    }
};
struct ImpostorDefaultProbeBindingObservation : ImpostorDefaultProbeBindingExpected
{
    bool captured=false;
    void clear() { *this={}; }
    bool valid() const { return captured && ImpostorDefaultProbeBindingExpected::valid(); }
};

// Observe the actual linked modern source-eye dependency before importing any
// probe texture input. The caller separately proves the known avatar shader and
// its level-zero compile/runtime policy. This observer reads only four owned
// UBO metadata fields; no rendered scene, atlas or depth image is read.
template<class Api>
bool captureImpostorDefaultProbeBindings(Api& api,std::uint32_t program,
    const ImpostorDefaultProbeBindingExpected& expected,
    ImpostorDefaultProbeBindingObservation& output,std::string& diagnostic)
{
    output.clear(); diagnostic.clear();
    const auto fail=[&](const char* reason) { diagnostic=reason; return false; };
    if(!program || !expected.valid()) return fail("impostor-default-probe-invalid-expected-metadata");
    if(!api.glGetIntegerv || !api.glGetProgramiv || !api.glGetUniformIndices || !api.glGetActiveUniformsiv ||
       !api.glGetUniformLocation || !api.glGetUniformiv || !api.glGetUniformfv || !api.glGetUniformBlockIndex ||
       !api.glGetActiveUniformBlockiv || !api.glGetIntegeri_v || !api.glGetInteger64i_v ||
       !api.glGetNamedBufferParameteriv || !api.glGetNamedBufferSubData || !api.glActiveTexture || !api.glGetError)
        return fail("impostor-default-probe-missing-entry-point");
    try {
        if(api.glGetError()!=0) return fail("impostor-default-probe-upstream-error");
        int current=0,linked=0;
        api.glGetIntegerv(0x8b8d,&current); api.glGetProgramiv(program,0x8b82,&linked);
        if(api.glGetError()!=0 || static_cast<std::uint32_t>(current)!=program || linked!=1)
            return fail("impostor-default-probe-current-linked-program");
        constexpr std::uint32_t invalid=0xffffffffu;
        const auto block=api.glGetUniformBlockIndex(program,"ReflectionProbes");
        if(api.glGetError()!=0 || block==invalid) return fail("impostor-default-probe-missing-uniform-block");
        int blockBytes=0,binding=-1,bindingLimit=0;
        api.glGetActiveUniformBlockiv(program,block,0x8a40,&blockBytes);
        api.glGetActiveUniformBlockiv(program,block,0x8a3f,&binding);
        api.glGetIntegerv(0x8a2f,&bindingLimit);
        if(api.glGetError()!=0 || blockBytes!=static_cast<int>(expected.bufferBytes) ||
           binding<0 || bindingLimit<=0 || binding>=bindingLimit)
            return fail("impostor-default-probe-block-layout-or-binding");
        const char* names[]={"irradianceProbes","env_mat","refSphere[0]","refParams[0]","refIndex[0]","refmapCount"};
        std::array<std::uint32_t,6> indices{}; indices.fill(invalid);
        api.glGetUniformIndices(program,6,names,indices.data());
        if(api.glGetError()!=0) return fail("impostor-default-probe-uniform-index-query");
        for(unsigned at=0;at<5;++at) if(indices[at]==invalid)
            return fail("impostor-default-probe-missing-consumed-uniform");
        // Only refmapCount may be inactive at level zero. Its fixed ABI slot is
        // still read below, after proving the full block and three array slots.
        const int active=indices[5]==invalid?5:6;
        std::array<int,6> types{},sizes{},blocks{},offsets{},strides{};
        api.glGetActiveUniformsiv(program,active,indices.data(),0x8a37,types.data());
        api.glGetActiveUniformsiv(program,active,indices.data(),0x8a38,sizes.data());
        api.glGetActiveUniformsiv(program,active,indices.data(),0x8a3a,blocks.data());
        api.glGetActiveUniformsiv(program,active,indices.data(),0x8a3b,offsets.data());
        api.glGetActiveUniformsiv(program,active,indices.data(),0x8a3c,strides.data());
        if(api.glGetError()!=0) return fail("impostor-default-probe-uniform-layout-query");
        if(types[0]!=0x900c || types[1]!=0x8b5b || sizes[0]!=1 || sizes[1]!=1 || blocks[0]!=-1 || blocks[1]!=-1)
            return fail("impostor-default-probe-sampler-or-environment-type");
        constexpr std::array<int,3> requiredOffsets{{16448,20544,24656}};
        for(unsigned at=2;at<5;++at) {
            if(types[at]!=(at==4?0x8b55:0x8b52) || sizes[at]<1 || sizes[at]>256 ||
               blocks[at]!=static_cast<int>(block) || offsets[at]!=requiredOffsets[at-2] || strides[at]!=16)
                return fail("impostor-default-probe-consumed-array-layout");
        }
        if(active==6 && (types[5]!=0x1404 || sizes[5]!=1 || blocks[5]!=static_cast<int>(block) ||
           offsets[5]!=expected.countOffset || strides[5]!=0))
            return fail("impostor-default-probe-active-count-layout");
        int bound=0,bufferBytes=0;
        std::int64_t start=-1,size=-1;
        api.glGetIntegeri_v(0x8a28,static_cast<std::uint32_t>(binding),&bound);
        api.glGetInteger64i_v(0x8a29,static_cast<std::uint32_t>(binding),&start);
        api.glGetInteger64i_v(0x8a2a,static_cast<std::uint32_t>(binding),&size);
        api.glGetNamedBufferParameteriv(expected.uniformBuffer,0x8764,&bufferBytes);
        // glBindBufferBase reports indexed size zero on the observed driver.
        // Its effective range is the complete named buffer. An explicit range
        // must instead name the exact same full size; zero-sized Range is not
        // a valid GL binding. Both forms still require this exact object/ABI.
        if(api.glGetError()!=0 || static_cast<std::uint32_t>(bound)!=expected.uniformBuffer || start!=0 ||
           (size!=0 && size!=static_cast<std::int64_t>(expected.uniformBufferBytes)) || bufferBytes!=blockBytes)
            return fail("impostor-default-probe-buffer-or-full-range");
        const auto samplerLocation=api.glGetUniformLocation(program,"irradianceProbes");
        const auto environmentLocation=api.glGetUniformLocation(program,"env_mat");
        if(api.glGetError()!=0 || samplerLocation<0 || environmentLocation<0)
            return fail("impostor-default-probe-uniform-location");
        int unit=-1,units=0,prior=0;
        std::array<float,16> environmentGL{};
        api.glGetUniformiv(program,samplerLocation,&unit);
        api.glGetUniformfv(program,environmentLocation,environmentGL.data());
        api.glGetIntegerv(0x8b4d,&units); api.glGetIntegerv(0x84e0,&prior);
        if(api.glGetError()!=0 || unit<0 || units<=0 || units>4096 || unit>=units || prior<0x84c0 || prior>=0x84c0+units)
            return fail("impostor-default-probe-texture-unit-or-environment-query");
        ImpostorDefaultProbeBindingObservation candidate;
        for(unsigned row=0;row<3;++row) for(unsigned column=0;column<3;++column)
            candidate.environmentTransform[row*3+column]=environmentGL[column*3+row];
        if(candidate.environmentTransform!=expected.environmentTransform)
            return fail("impostor-default-probe-linked-environment-mismatch");
        struct Restore {
            Api& api; std::uint32_t unit; bool active=true;
            ~Restore() { if(active) { try { api.glActiveTexture(unit); } catch(...) {} } }
            bool restore() { if(active) { api.glActiveTexture(unit); active=false; } return api.glGetError()==0; }
        } restore{api,static_cast<std::uint32_t>(prior)};
        api.glActiveTexture(0x84c0+static_cast<std::uint32_t>(unit));
        int texture=0,sampler=0;
        api.glGetIntegerv(0x900a,&texture); api.glGetIntegerv(0x8919,&sampler);
        if(api.glGetError()!=0 || static_cast<std::uint32_t>(texture)!=expected.irradianceTexture || sampler!=0)
            return fail("impostor-default-probe-bound-irradiance-or-sampler");
        if(!restore.restore()) return fail("impostor-default-probe-active-unit-restore");
        // All reflected shapes, byte ranges and effective bindings are proved
        // before fixed-size payload reads. DSA does not disturb UBO bindings.
        api.glGetNamedBufferSubData(expected.uniformBuffer,expected.sphereOffset,sizeof(candidate.sphere),candidate.sphere.data());
        api.glGetNamedBufferSubData(expected.uniformBuffer,expected.parametersOffset,sizeof(candidate.parameters),candidate.parameters.data());
        api.glGetNamedBufferSubData(expected.uniformBuffer,expected.indexOffset,sizeof(candidate.index),candidate.index.data());
        api.glGetNamedBufferSubData(expected.uniformBuffer,expected.countOffset,sizeof(candidate.count),&candidate.count);
        if(api.glGetError()!=0) return fail("impostor-default-probe-buffer-metadata-query");
        if(candidate.sphere!=expected.sphere || candidate.parameters!=expected.parameters ||
           candidate.index!=expected.index || candidate.count!=expected.count)
            return fail("impostor-default-probe-manager-buffer-metadata-mismatch");
        candidate.irradianceTexture=static_cast<std::uint32_t>(texture);
        candidate.uniformBuffer=static_cast<std::uint32_t>(bound);
        candidate.uniformBufferBytes=static_cast<std::uint64_t>(bufferBytes);
        candidate.captured=true;
        if(!candidate.valid()) return fail("impostor-default-probe-invalid-observed-metadata");
        output=candidate; return true;
    }
    catch(...) { output.clear(); return fail("impostor-default-probe-observer-exception"); }
}
}
