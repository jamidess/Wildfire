// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace firedodo_native
{
struct ImpostorSpatialProbeInfluenceBinding
{
    std::array<float,16> box{}; // Actual GLSL column-major source-eye matrix.
    std::array<float,4> sphere{},parameters{};
    std::array<std::int32_t,4> index{}; // Preserve unused z beside y=-1.
    std::vector<std::int32_t> neighbors;
};

// Stock preProbeSample has 32 slots, including its final default append.
// An accepted probe with a neighbor list terminates the outer loop. Before
// that point only accepted probes WITHOUT lists can have accumulated. Count
// every potentially accepted prefix and every neighbor, including repeats;
// this bound therefore holds for every position and bucket, without trimming.
inline bool impostorSpatialProbeDefinedSelector(
    const std::vector<ImpostorSpatialProbeInfluenceBinding>& influences)
{
    std::size_t prefix=0;
    for(std::size_t at=1;at<influences.size();++at) {
        const auto& influence=influences[at];
        if(influence.index[1]==-1) {
            if(++prefix>31) return false;
        } else if(prefix+1+influence.neighbors.size()>31) return false;
    }
    return true;
}

struct ImpostorSpatialProbeBindingExpected
{
    std::uint32_t irradianceTexture=0,uniformBuffer=0,arrayCubes=0,probeLevel=0;
    std::uint64_t uniformBufferBytes=0;
    std::array<float,9> environmentTransform{}; // Native row-major source rotation.
    std::vector<ImpostorSpatialProbeInfluenceBinding> influences;
    std::array<std::int32_t,256> buckets{};
    static constexpr std::uint64_t bufferBytes=49248;
    static constexpr std::ptrdiff_t boxOffset=0,sphereOffset=16448,parametersOffset=20544,
        indexOffset=24656,neighborOffset=28752,bucketOffset=45136,countOffset=49232;
    bool valid() const {
        if(!irradianceTexture || !uniformBuffer || uniformBufferBytes!=bufferBytes ||
           !arrayCubes || arrayCubes>258 || probeLevel<1 || probeLevel>3 ||
           influences.empty() || influences.size()>256 || !impostorSpatialProbeDefinedSelector(influences)) return false;
        for(float value:environmentTransform) if(!std::isfinite(value)) return false;
        if(influences[0].index[0]!=0 || influences[0].index[3]!=0 || influences[0].sphere[3]!=4096.f)
            return false;
        for(const auto& influence:influences) {
            for(float value:influence.sphere) if(!std::isfinite(value)) return false;
            for(float value:influence.parameters) if(!std::isfinite(value)) return false;
            if(influence.sphere[3]<=0.f || influence.parameters[0]<0.f || influence.parameters[0]>64.f ||
               influence.parameters[1]<0.f || influence.parameters[1]>64.f ||
               influence.parameters[2]<0.f || influence.parameters[2]>1.f ||
               influence.index[0]<0 || static_cast<std::uint32_t>(influence.index[0])>=arrayCubes ||
               influence.index[3]==std::numeric_limits<std::int32_t>::min()) return false;
            if(influence.index[3]<0)
                for(float value:influence.box) if(!std::isfinite(value)) return false;
            if(influence.index[1]==-1) {
                if(!influence.neighbors.empty()) return false;
            } else {
                if(influence.index[1]<0 || influence.index[2]<0 || influence.index[2]>64 ||
                   influence.neighbors.size()!=static_cast<std::size_t>(influence.index[2]) ||
                   std::uint64_t(influence.index[1])*4+influence.neighbors.size()>4096) return false;
                for(const auto neighbor:influence.neighbors)
                    if(neighbor<0 || static_cast<std::size_t>(neighbor)>=influences.size()) return false;
            }
        }
        for(const auto bucket:buckets) if(bucket<0 || bucket>256) return false;
        return true;
    }
};

struct ImpostorSpatialProbeBindingObservation : ImpostorSpatialProbeBindingExpected
{
    bool captured=false;
    void clear() { *this={}; }
    bool valid() const { return captured && ImpostorSpatialProbeBindingExpected::valid(); }
};

// Build expectations from the manager's CURRENT source-view metadata. The
// observer below separately proves those values are the actual linked binding.
template<class ProbeData>
bool makeImpostorSpatialProbeBindingExpected(const ProbeData& source,
    std::uint32_t texture,std::uint32_t buffer,std::uint32_t cubes,std::uint32_t level,
    std::array<float,9> environment,ImpostorSpatialProbeBindingExpected& output,std::string& diagnostic)
{
    output={}; diagnostic.clear();
    const auto fail=[&](const char* reason) { diagnostic=reason; return false; };
    if(sizeof(source)!=ImpostorSpatialProbeBindingExpected::bufferBytes ||
       source.refmapCount<1 || source.refmapCount>256)
        return fail("impostor-spatial-probe-manager-shape");
    try {
    ImpostorSpatialProbeBindingExpected candidate;
    candidate.irradianceTexture=texture; candidate.uniformBuffer=buffer;
    candidate.uniformBufferBytes=sizeof(source); candidate.arrayCubes=cubes;
    candidate.probeLevel=level; candidate.environmentTransform=environment;
    candidate.influences.resize(static_cast<std::size_t>(source.refmapCount));
    for(std::size_t at=0;at<candidate.influences.size();++at) {
        auto& influence=candidate.influences[at];
        std::memcpy(influence.sphere.data(),source.refSphere[at].mV,sizeof(influence.sphere));
        std::memcpy(influence.parameters.data(),source.refParams[at].mV,sizeof(influence.parameters));
        std::memcpy(influence.index.data(),source.refIndex[at],sizeof(influence.index));
        if(influence.index[3]<0)
            std::memcpy(influence.box.data(),source.refBox[at].mMatrix,sizeof(influence.box));
        if(influence.index[1]!=-1) {
            if(influence.index[1]<0 || influence.index[2]<0 || influence.index[2]>64 ||
               std::uint64_t(influence.index[1])*4+static_cast<std::uint32_t>(influence.index[2])>4096)
                return fail("impostor-spatial-probe-manager-neighbor-range");
            const auto first=static_cast<std::size_t>(influence.index[1])*4;
            influence.neighbors.assign(source.refNeighbor+first,source.refNeighbor+first+influence.index[2]);
        }
    }
    for(std::size_t at=0;at<candidate.buckets.size();++at) candidate.buckets[at]=source.refBucket[at][0];
    if(!candidate.valid()) return fail("impostor-spatial-probe-manager-metadata-or-selector-limit");
    output=std::move(candidate); return true;
    } catch(...) { output={}; return fail("impostor-spatial-probe-manager-exception"); }
}

// Caller admits the known source avatar program and its exact level1..3,
// REF_SAMPLE_COUNT=32 permutation. Only metadata and an actual irradiance
// binding are observed; no scene, avatar atlas or depth image is imported.
template<class Api>
bool captureImpostorSpatialProbeBindings(Api& api,std::uint32_t program,
    const ImpostorSpatialProbeBindingExpected& expected,
    ImpostorSpatialProbeBindingObservation& output,std::string& diagnostic)
{
    output.clear(); diagnostic.clear();
    const auto fail=[&](const char* reason) { diagnostic=reason; return false; };
    if(!program || !expected.valid()) return fail("impostor-spatial-probe-invalid-expected-metadata");
    if(!api.glGetIntegerv || !api.glGetProgramiv || !api.glGetUniformIndices || !api.glGetActiveUniformsiv ||
       !api.glGetUniformLocation || !api.glGetUniformiv || !api.glGetUniformfv || !api.glGetUniformBlockIndex ||
       !api.glGetActiveUniformBlockiv || !api.glGetIntegeri_v || !api.glGetInteger64i_v ||
       !api.glGetNamedBufferParameteriv || !api.glGetNamedBufferSubData || !api.glActiveTexture || !api.glGetError)
        return fail("impostor-spatial-probe-missing-entry-point");
    try {
        if(api.glGetError()!=0) return fail("impostor-spatial-probe-upstream-error");
        int current=0,linked=0;
        api.glGetIntegerv(0x8b8d,&current); api.glGetProgramiv(program,0x8b82,&linked);
        if(api.glGetError()!=0 || static_cast<std::uint32_t>(current)!=program || linked!=1)
            return fail("impostor-spatial-probe-current-linked-program");
        constexpr std::uint32_t invalid=0xffffffffu;
        const auto block=api.glGetUniformBlockIndex(program,"ReflectionProbes");
        if(api.glGetError()!=0 || block==invalid) return fail("impostor-spatial-probe-missing-uniform-block");
        int blockBytes=0,binding=-1,bindingLimit=0;
        api.glGetActiveUniformBlockiv(program,block,0x8a40,&blockBytes);
        api.glGetActiveUniformBlockiv(program,block,0x8a3f,&binding);
        api.glGetIntegerv(0x8a2f,&bindingLimit);
        if(api.glGetError()!=0 || blockBytes!=static_cast<int>(expected.bufferBytes) ||
           binding<0 || bindingLimit<=0 || binding>=bindingLimit)
            return fail("impostor-spatial-probe-block-layout-or-binding");
        const char* names[]={"irradianceProbes","env_mat","refBox[0]","refSphere[0]","refParams[0]",
            "refIndex[0]","refNeighbor[0]","refBucket[0]","refmapCount"};
        std::array<std::uint32_t,9> indices{}; indices.fill(invalid);
        api.glGetUniformIndices(program,9,names,indices.data());
        if(api.glGetError()!=0) return fail("impostor-spatial-probe-uniform-index-query");
        for(const auto index:indices) if(index==invalid) return fail("impostor-spatial-probe-missing-consumed-uniform");
        std::array<int,9> types{},sizes{},blocks{},offsets{},strides{},matrixStrides{},rowMajor{};
        api.glGetActiveUniformsiv(program,9,indices.data(),0x8a37,types.data());
        api.glGetActiveUniformsiv(program,9,indices.data(),0x8a38,sizes.data());
        api.glGetActiveUniformsiv(program,9,indices.data(),0x8a3a,blocks.data());
        api.glGetActiveUniformsiv(program,9,indices.data(),0x8a3b,offsets.data());
        api.glGetActiveUniformsiv(program,9,indices.data(),0x8a3c,strides.data());
        api.glGetActiveUniformsiv(program,9,indices.data(),0x8a3d,matrixStrides.data());
        api.glGetActiveUniformsiv(program,9,indices.data(),0x8a3e,rowMajor.data());
        if(api.glGetError()!=0) return fail("impostor-spatial-probe-uniform-layout-query");
        if(types[0]!=0x900c || types[1]!=0x8b5b || sizes[0]!=1 || sizes[1]!=1 || blocks[0]!=-1 || blocks[1]!=-1)
            return fail("impostor-spatial-probe-sampler-or-environment-type");
        constexpr std::array<int,7> requiredTypes{{0x8b5c,0x8b52,0x8b52,0x8b55,0x8b55,0x8b55,0x1404}};
        constexpr std::array<int,7> requiredSizes{{256,256,256,256,1024,256,1}};
        constexpr std::array<int,7> requiredOffsets{{0,16448,20544,24656,28752,45136,49232}};
        for(std::size_t at=2;at<9;++at) {
            if(types[at]!=requiredTypes[at-2] || sizes[at]!=requiredSizes[at-2] ||
               blocks[at]!=static_cast<int>(block) || offsets[at]!=requiredOffsets[at-2] ||
               strides[at]!=(at==2?64:at==8?0:16) || matrixStrides[at]!=(at==2?16:0) || rowMajor[at]!=0)
                return fail("impostor-spatial-probe-consumed-array-layout");
        }
        int bound=0,bufferBytes=0;
        std::int64_t start=-1,size=-1;
        api.glGetIntegeri_v(0x8a28,static_cast<std::uint32_t>(binding),&bound);
        api.glGetInteger64i_v(0x8a29,static_cast<std::uint32_t>(binding),&start);
        api.glGetInteger64i_v(0x8a2a,static_cast<std::uint32_t>(binding),&size);
        api.glGetNamedBufferParameteriv(expected.uniformBuffer,0x8764,&bufferBytes);
        if(api.glGetError()!=0 || static_cast<std::uint32_t>(bound)!=expected.uniformBuffer || start!=0 ||
           (size!=0 && size!=static_cast<std::int64_t>(expected.uniformBufferBytes)) || bufferBytes!=blockBytes)
            return fail("impostor-spatial-probe-buffer-or-full-range");
        const auto samplerLocation=api.glGetUniformLocation(program,"irradianceProbes");
        const auto environmentLocation=api.glGetUniformLocation(program,"env_mat");
        if(api.glGetError()!=0 || samplerLocation<0 || environmentLocation<0)
            return fail("impostor-spatial-probe-uniform-location");
        int unit=-1,units=0,prior=0;
        std::array<float,16> environmentGL{};
        api.glGetUniformiv(program,samplerLocation,&unit);
        api.glGetUniformfv(program,environmentLocation,environmentGL.data());
        api.glGetIntegerv(0x8b4d,&units); api.glGetIntegerv(0x84e0,&prior);
        if(api.glGetError()!=0 || unit<0 || units<=0 || units>4096 || unit>=units || prior<0x84c0 || prior>=0x84c0+units)
            return fail("impostor-spatial-probe-texture-unit-or-environment-query");
        ImpostorSpatialProbeBindingObservation candidate;
        for(unsigned row=0;row<3;++row) for(unsigned column=0;column<3;++column)
            candidate.environmentTransform[row*3+column]=environmentGL[column*3+row];
        if(candidate.environmentTransform!=expected.environmentTransform)
            return fail("impostor-spatial-probe-linked-environment-mismatch");
        struct Restore {
            Api& api; std::uint32_t unit; bool active=true;
            ~Restore() { if(active) { try { api.glActiveTexture(unit); } catch(...) {} } }
            bool restore() { if(active) { api.glActiveTexture(unit); active=false; } return api.glGetError()==0; }
        } restore{api,static_cast<std::uint32_t>(prior)};
        api.glActiveTexture(0x84c0+static_cast<std::uint32_t>(unit));
        int texture=0,sampler=0;
        api.glGetIntegerv(0x900a,&texture); api.glGetIntegerv(0x8919,&sampler);
        if(api.glGetError()!=0 || static_cast<std::uint32_t>(texture)!=expected.irradianceTexture || sampler!=0)
            return fail("impostor-spatial-probe-bound-irradiance-or-sampler");
        if(!restore.restore()) return fail("impostor-spatial-probe-active-unit-restore");
        std::int32_t count=0;
        api.glGetNamedBufferSubData(expected.uniformBuffer,expected.countOffset,sizeof(count),&count);
        if(api.glGetError()!=0 || count!=static_cast<std::int32_t>(expected.influences.size()))
            return fail("impostor-spatial-probe-bound-count-mismatch");
        candidate.influences.resize(expected.influences.size());
        for(std::size_t at=0;at<candidate.influences.size();++at) {
            auto& influence=candidate.influences[at]; const auto& wanted=expected.influences[at];
            const auto offset=static_cast<std::ptrdiff_t>(at)*16;
            api.glGetNamedBufferSubData(expected.uniformBuffer,expected.sphereOffset+offset,sizeof(influence.sphere),influence.sphere.data());
            api.glGetNamedBufferSubData(expected.uniformBuffer,expected.parametersOffset+offset,sizeof(influence.parameters),influence.parameters.data());
            api.glGetNamedBufferSubData(expected.uniformBuffer,expected.indexOffset+offset,sizeof(influence.index),influence.index.data());
            if(api.glGetError()!=0 || influence.sphere!=wanted.sphere || influence.parameters!=wanted.parameters || influence.index!=wanted.index)
                return fail("impostor-spatial-probe-bound-influence-mismatch");
            if(influence.index[3]<0) {
                api.glGetNamedBufferSubData(expected.uniformBuffer,expected.boxOffset+static_cast<std::ptrdiff_t>(at)*64,sizeof(influence.box),influence.box.data());
                if(api.glGetError()!=0 || influence.box!=wanted.box) return fail("impostor-spatial-probe-bound-box-mismatch");
            }
            if(influence.index[1]!=-1 && !wanted.neighbors.empty()) {
                influence.neighbors.resize(wanted.neighbors.size());
                api.glGetNamedBufferSubData(expected.uniformBuffer,expected.neighborOffset+static_cast<std::ptrdiff_t>(influence.index[1])*16,
                    static_cast<std::ptrdiff_t>(influence.neighbors.size()*sizeof(std::int32_t)),influence.neighbors.data());
                if(api.glGetError()!=0 || influence.neighbors!=wanted.neighbors) return fail("impostor-spatial-probe-bound-neighbors-mismatch");
            }
        }
        // One bounded metadata read avoids 256 individual driver round trips.
        // Only x is retained/compared; stale yzw never becomes a dependency.
        std::array<std::array<std::int32_t,4>,256> bucketLanes{};
        api.glGetNamedBufferSubData(expected.uniformBuffer,expected.bucketOffset,sizeof(bucketLanes),bucketLanes.data());
        for(std::size_t at=0;at<candidate.buckets.size();++at) candidate.buckets[at]=bucketLanes[at][0];
        if(api.glGetError()!=0 || candidate.buckets!=expected.buckets)
            return fail("impostor-spatial-probe-bound-buckets-mismatch");
        candidate.irradianceTexture=static_cast<std::uint32_t>(texture);
        candidate.uniformBuffer=static_cast<std::uint32_t>(bound);
        candidate.uniformBufferBytes=static_cast<std::uint64_t>(bufferBytes);
        candidate.arrayCubes=expected.arrayCubes; candidate.probeLevel=expected.probeLevel;
        candidate.captured=true;
        if(!candidate.valid()) return fail("impostor-spatial-probe-invalid-observed-metadata");
        output=std::move(candidate); return true;
    } catch(...) { output.clear(); return fail("impostor-spatial-probe-observer-exception"); }
}
}
