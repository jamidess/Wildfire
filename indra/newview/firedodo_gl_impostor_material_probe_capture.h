// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_gl_impostor_probe_capture.h"
#include "firedodo_gl_impostor_spatial_probe_capture.h"

namespace firedodo_native
{
// Actual source-eye metadata, not a main-view packet or permission to import
// image pixels. The caller separately proves the known material program and
// settled REFMAP_LEVEL=0, no SSR/shadow/contact/hero/planar permutations.
struct ImpostorMaterialDefaultProbeExpected
{
    ImpostorDefaultProbeBindingExpected probe;
    std::uint32_t radianceTexture=0,radianceResolution=0,radianceCubeCount=0;
    std::uint32_t irradianceResolution=16,irradianceCubeCount=0,lookupTexture=0;
    float maxProbeLod=0;
    bool pbr=false,rigged=false;
    std::array<float,16> projectionGL{},inverseProjectionGL{};
    bool fieldsValid() const
    {
        if(!radianceTexture || radianceTexture==probe.irradianceTexture || !lookupTexture ||
            lookupTexture==radianceTexture || lookupTexture==probe.irradianceTexture ||
            radianceResolution<64 || radianceResolution>512 || (radianceResolution&(radianceResolution-1)) ||
            irradianceResolution!=16 || !radianceCubeCount || radianceCubeCount>4096 ||
            !irradianceCubeCount || irradianceCubeCount>4096 || !std::isfinite(maxProbeLod) ||
            maxProbeLod!=std::floor(maxProbeLod) || maxProbeLod<0 ||
            maxProbeLod>std::log2(static_cast<float>(radianceResolution))) return false;
        for(float value:projectionGL)if(!std::isfinite(value))return false;
        for(float value:inverseProjectionGL)if(!std::isfinite(value))return false;
        for(const auto* matrix:{&projectionGL,&inverseProjectionGL})
        {
            double work[4][4]{};
            for(unsigned row=0;row<4;++row)for(unsigned column=0;column<4;++column)
                work[row][column]=(*matrix)[column*4+row];
            for(unsigned column=0;column<4;++column)
            {
                unsigned pivot=column;
                for(unsigned row=column+1;row<4;++row)
                    if(std::fabs(work[row][column])>std::fabs(work[pivot][column]))pivot=row;
                if(std::fabs(work[pivot][column])<=1e-15)return false;
                for(unsigned at=0;at<4;++at)std::swap(work[pivot][at],work[column][at]);
                const double divisor=work[column][column];
                for(unsigned at=column;at<4;++at)work[column][at]/=divisor;
                for(unsigned row=column+1;row<4;++row)
                {
                    const double factor=work[row][column];
                    for(unsigned at=column;at<4;++at)work[row][at]-=factor*work[column][at];
                }
            }
        }
        return true;
    }
    bool valid() const
    {return probe.valid() && probe.index==std::array<std::int32_t,4>{{0,-1,0,0}} && fieldsValid();}
};
struct ImpostorMaterialDefaultProbeObservation : ImpostorMaterialDefaultProbeExpected
{
    bool captured=false,hasProjection=false,hasInverseProjection=false,hasLegacyProjection=false;
    bool hasCubeSnapshot=false;
    void clear() { *this={}; }
    bool valid() const { return captured && ImpostorMaterialDefaultProbeExpected::valid(); }
};

// Separate level1..3 admission retains the executed influence rows. The old
// level-zero observer above keeps its one-default-only contract unchanged.
struct ImpostorMaterialSpatialProbeExpected
{
    ImpostorMaterialDefaultProbeExpected material;
    ImpostorSpatialProbeBindingExpected spatial;
    bool valid() const
    {
        if(!material.fieldsValid() || !spatial.valid() ||
            material.probe.irradianceTexture!=spatial.irradianceTexture ||
            material.probe.uniformBuffer!=spatial.uniformBuffer ||
            material.probe.uniformBufferBytes!=spatial.uniformBufferBytes ||
            material.probe.environmentTransform!=spatial.environmentTransform ||
            material.probe.count!=static_cast<std::int32_t>(spatial.influences.size()))return false;
        const auto& first=spatial.influences[0];
        return material.probe.sphere==first.sphere && material.probe.parameters==first.parameters &&
            material.probe.index==first.index;
    }
};
struct ImpostorMaterialSpatialProbeObservation : ImpostorMaterialSpatialProbeExpected
{
    bool captured=false,hasProjection=false,hasInverseProjection=false,hasLegacyProjection=false,hasCubeSnapshot=false;
    void clear(){*this={};}
    bool valid() const{return captured && ImpostorMaterialSpatialProbeExpected::valid();}
};

template<class Api>
bool captureImpostorMaterialProbeBindingFields(Api& api,std::uint32_t program,
    const ImpostorMaterialDefaultProbeExpected& expected,
    ImpostorMaterialDefaultProbeObservation& output,std::string& diagnostic,
    const ImpostorSpatialProbeBindingExpected* spatial=nullptr)
{
    output.clear();diagnostic.clear();
    const auto fail=[&](const char* reason){diagnostic=reason;return false;};
    if(!program || (spatial?!ImpostorMaterialSpatialProbeExpected{expected,*spatial}.valid():!expected.valid()))
        return fail("material-default-probe-invalid-expected");
    if(!api.glGetIntegerv || !api.glGetProgramiv || !api.glGetUniformIndices || !api.glGetActiveUniformsiv ||
        !api.glGetUniformLocation || !api.glGetUniformiv || !api.glGetUniformfv || !api.glGetUniformBlockIndex ||
        !api.glGetActiveUniformBlockiv || !api.glGetIntegeri_v || !api.glGetInteger64i_v ||
        !api.glGetNamedBufferParameteriv || !api.glGetNamedBufferSubData || !api.glActiveTexture ||
        !api.glGetTextureParameteriv || !api.glGetTextureParameterfv || !api.glGetTextureLevelParameteriv ||
        !api.glGetError)return fail("material-default-probe-missing-api");
    try
    {
        if(api.glGetError()!=0)return fail("material-default-probe-upstream-error");
        int current=0,linked=0;api.glGetIntegerv(0x8b8d,&current);api.glGetProgramiv(program,0x8b82,&linked);
        if(api.glGetError()!=0 || static_cast<std::uint32_t>(current)!=program || linked!=1)
            return fail("material-default-probe-current-linked-program");
        ImpostorMaterialDefaultProbeObservation candidate;
        static_cast<ImpostorMaterialDefaultProbeExpected&>(candidate)=expected;
        constexpr std::uint32_t invalid=0xffffffffu;
        // Both reflection metadata and scalar read destinations are reflected
        // before a value query. An inactive field must also have no location.
        const auto uniform=[&](const char* name,int type,bool required,int& location)->bool
        {
            std::uint32_t index=invalid;api.glGetUniformIndices(program,1,&name,&index);
            location=api.glGetUniformLocation(program,name);
            if(api.glGetError()!=0)return false;
            if(index==invalid)return !required && location<0;
            int actualType=0,size=0,block=0;
            api.glGetActiveUniformsiv(program,1,&index,0x8a37,&actualType);
            api.glGetActiveUniformsiv(program,1,&index,0x8a38,&size);
            api.glGetActiveUniformsiv(program,1,&index,0x8a3a,&block);
            return api.glGetError()==0 && location>=0 && actualType==type && size==1 && block==-1;
        };
        // Source rendering is not a cubemap snapshot, and material programs
        // do not inherit SIMPLE's FOR_IMPOSTOR suppression. Linked dependencies
        // must therefore be absent, not merely presumed disabled by a setting.
        for(const char* name:{"sceneMap","sceneDepth","depthMap","lightMap","shadowMap0","shadowMap1",
            "shadowMap2","shadowMap3","shadowMap4","shadowMap5","heroProbes","planarMirror"})
        {
            std::uint32_t index=invalid;api.glGetUniformIndices(program,1,&name,&index);
            const auto location=api.glGetUniformLocation(program,name);
            if(api.glGetError()!=0 || index!=invalid || location>=0)
                return fail("material-default-probe-unowned-linked-dependency");
        }
        for(const char* name:{"classic_mode","cube_snapshot","has_planar_mirror"})
        {
            int location=-1;
            if(!uniform(name,0x1404,std::string(name)=="classic_mode",location))
                return fail("material-default-probe-integer-profile-layout");
            if(location>=0)
            {
                int value=-1;api.glGetUniformiv(program,location,&value);
                if(api.glGetError()!=0 || value!=0)return fail("material-default-probe-integer-profile-value");
                if(std::string(name)=="cube_snapshot")candidate.hasCubeSnapshot=true;
            }
        }
        for(const char* name:{"mirror_flag","is_mirror"})
        {
            int location=-1;if(!uniform(name,0x1406,false,location))return fail("material-default-probe-mirror-layout");
            if(location>=0)
            {
                float value=1;api.glGetUniformfv(program,location,&value);
                if(api.glGetError()!=0 || value!=0)return fail("material-default-probe-mirror-value");
            }
        }
        int lodLocation=-1;
        if(!uniform("max_probe_lod",0x1406,true,lodLocation))return fail("material-default-probe-lod-layout");
        api.glGetUniformfv(program,lodLocation,&candidate.maxProbeLod);
        if(api.glGetError()!=0 || candidate.maxProbeLod!=expected.maxProbeLod)
            return fail("material-default-probe-lod-mismatch");
        const char* matrixNames[]={"projection_matrix","inv_proj","proj_mat"};
        for(unsigned at=0;at<3;++at)
        {
            int location=-1;
            if(!uniform(matrixNames[at],0x8b5c,at==0 && expected.rigged,location))
                return fail("material-default-probe-source-matrix-layout");
            if(location>=0)
            {
                std::array<float,16> value{};api.glGetUniformfv(program,location,value.data());
                if(api.glGetError()!=0 || value!=(at==1?expected.inverseProjectionGL:expected.projectionGL))
                    return fail("material-default-probe-source-matrix-mismatch");
                if(at==0)candidate.hasProjection=true;
                else if(at==1)candidate.hasInverseProjection=true;
                else candidate.hasLegacyProjection=true;
            }
        }
        int units=0,prior=0;api.glGetIntegerv(0x8b4d,&units);api.glGetIntegerv(0x84e0,&prior);
        if(api.glGetError()!=0 || units<=0 || units>4096 || prior<0x84c0 || prior>=0x84c0+units)
            return fail("material-default-probe-unit-range");
        struct Restore
        {
            Api& api;std::uint32_t prior;bool active=true;
            ~Restore(){if(active){try{api.glActiveTexture(prior);}catch(...){}}}
            bool restore(){if(active){api.glActiveTexture(prior);active=false;}return api.glGetError()==0;}
        } restore{api,static_cast<std::uint32_t>(prior)};
        const auto sampler=[&](const char* name,int type,std::uint32_t texture,int binding)->bool
        {
            int location=-1;if(!uniform(name,type,true,location))return false;
            int unit=-1;api.glGetUniformiv(program,location,&unit);
            if(api.glGetError()!=0 || unit<0 || unit>=units)return false;
            api.glActiveTexture(0x84c0+static_cast<std::uint32_t>(unit));
            int actual=0,samplerObject=-1;api.glGetIntegerv(static_cast<std::uint32_t>(binding),&actual);
            api.glGetIntegerv(0x8919,&samplerObject);
            return api.glGetError()==0 && static_cast<std::uint32_t>(actual)==texture && samplerObject==0;
        };
        if(!sampler("reflectionProbes",0x900c,expected.radianceTexture,0x900a) ||
            !sampler("irradianceProbes",0x900c,expected.probe.irradianceTexture,0x900a) ||
            !sampler(expected.pbr?"brdfLut":"lightFunc",0x8b5e,expected.lookupTexture,0x8069))
            return fail("material-default-probe-sampler-layout-or-binding");
        const auto cube=[&](std::uint32_t texture,std::uint32_t resolution,std::uint32_t count,unsigned last)->bool
        {
            int minFilter=0,magFilter=0,base=0,maximum=0,compare=0;
            api.glGetTextureParameteriv(texture,0x2801,&minFilter);api.glGetTextureParameteriv(texture,0x2800,&magFilter);
            api.glGetTextureParameteriv(texture,0x813c,&base);api.glGetTextureParameteriv(texture,0x813d,&maximum);
            api.glGetTextureParameteriv(texture,0x884c,&compare);
            if(api.glGetError()!=0 || minFilter!=(last?0x2703:0x2601) || magFilter!=0x2601 ||
                base!=0 || maximum<int(last) || compare!=0)return false;
            for(const std::uint32_t name:{0x2802u,0x2803u,0x8072u})
            {
                int wrap=0;api.glGetTextureParameteriv(texture,name,&wrap);
                if(api.glGetError()!=0 || wrap!=0x812f)return false;
            }
            float bias=1,minimum=1,maxLod=-1;
            api.glGetTextureParameterfv(texture,0x8501,&bias);api.glGetTextureParameterfv(texture,0x813a,&minimum);
            api.glGetTextureParameterfv(texture,0x813b,&maxLod);
            if(api.glGetError()!=0 || bias!=0 || !std::isfinite(minimum) || minimum>0 ||
                !std::isfinite(maxLod) || maxLod<float(last))return false;
            for(unsigned level=0;level<=last;++level)
            {
                int width=0,height=0,depth=0;api.glGetTextureLevelParameteriv(texture,int(level),0x1000,&width);
                api.glGetTextureLevelParameteriv(texture,int(level),0x1001,&height);
                api.glGetTextureLevelParameteriv(texture,int(level),0x8071,&depth);
                const auto size=static_cast<int>((std::max)(1u,resolution>>level));
                if(api.glGetError()!=0 || width!=size || height!=size || depth!=static_cast<int>(count*6))return false;
            }
            return true;
        };
        if(!cube(expected.radianceTexture,expected.radianceResolution,expected.radianceCubeCount,
            static_cast<unsigned>(expected.maxProbeLod)) ||
            !cube(expected.probe.irradianceTexture,expected.irradianceResolution,expected.irradianceCubeCount,0))
            return fail("material-default-probe-cube-shape-or-sampling");
        int width=0,height=0;api.glGetTextureLevelParameteriv(expected.lookupTexture,0,0x1000,&width);
        api.glGetTextureLevelParameteriv(expected.lookupTexture,0,0x1001,&height);
        if(api.glGetError()!=0 || width<=0 || height<=0 || width>1024 || height>1024)
            return fail("material-default-probe-original-lookup-shape");
        if(!restore.restore())return fail("material-default-probe-unit-restore");
        if(spatial)
        {
            ImpostorSpatialProbeBindingObservation observed;
            if(!captureImpostorSpatialProbeBindings(api,program,*spatial,observed,diagnostic))return false;
        }
        else
        {
            ImpostorDefaultProbeBindingObservation base;
            if(!captureImpostorDefaultProbeBindings(api,program,expected.probe,base,diagnostic))return false;
            candidate.probe=static_cast<const ImpostorDefaultProbeBindingExpected&>(base);
        }
        // Full block/type/range and default fields were proved by the common
        // observer before this additional fixed metadata read. No cube pixels.
        std::int32_t heroCount=-1;
        api.glGetNamedBufferSubData(expected.probe.uniformBuffer,49244,sizeof(heroCount),&heroCount);
        if(api.glGetError()!=0 || heroCount!=0)return fail("material-default-probe-hero-count");
        candidate.captured=true;
        if(!spatial && !candidate.valid())return fail("material-default-probe-observed-invalid");
        output=candidate;return true;
    }
    catch(...){output.clear();return fail("material-default-probe-observer-exception");}
}

template<class Api>
bool captureImpostorMaterialDefaultProbeBindings(Api& api,std::uint32_t program,
    const ImpostorMaterialDefaultProbeExpected& expected,
    ImpostorMaterialDefaultProbeObservation& output,std::string& diagnostic)
{return captureImpostorMaterialProbeBindingFields(api,program,expected,output,diagnostic);}

template<class Api>
bool captureImpostorMaterialSpatialProbeBindings(Api& api,std::uint32_t program,
    const ImpostorMaterialSpatialProbeExpected& expected,
    ImpostorMaterialSpatialProbeObservation& output,std::string& diagnostic)
{
    output.clear();
    if(!expected.valid()){diagnostic="material-spatial-probe-invalid-expected";return false;}
    ImpostorMaterialDefaultProbeObservation observed;
    if(!captureImpostorMaterialProbeBindingFields(api,program,expected.material,observed,diagnostic,&expected.spatial))return false;
    static_cast<ImpostorMaterialSpatialProbeExpected&>(output)=expected;
    output.captured=true;output.hasProjection=observed.hasProjection;
    output.hasInverseProjection=observed.hasInverseProjection;output.hasLegacyProjection=observed.hasLegacyProjection;
    output.hasCubeSnapshot=observed.hasCubeSnapshot;
    return output.valid();
}
}
