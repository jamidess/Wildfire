// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_probe.h"
#include "firedodo_gl_capture_errors.h"

#include <sstream>
#include <string>
#include <limits>
#include <utility>

namespace firedodo_native
{
// Synchronous diagnostic readback of cube-array element zero only. It never
// changes texture bindings and restores all pixel-pack state.
template<class Api>
WaterProbeCheck captureWaterDefaultRadiance(Api& api,GLuint texture,
    std::uint32_t expectedResolution,std::uint32_t arrayCubes,Id frame,Id revision,
    WaterProbeSnapshot& output,std::string* diagnostic=nullptr,GLCaptureErrors* errors=nullptr)
{
    output.clear(); std::ostringstream details; WaterProbeCanonicalization canonicalization;
    details<<" texture="<<texture<<" resolution="<<expectedResolution<<" cubes="<<arrayCubes;
    const auto finish=[&](WaterProbeCheck check,const char* reason)
    {
        details<<" canonicalized="<<canonicalization.total()
            <<" nan="<<canonicalization.nanValues
            <<" infinite="<<canonicalization.infiniteValues
            <<" negative="<<canonicalization.negativeValues;
        if(diagnostic) *diagnostic=std::string("reason=")+reason+details.str(); return check;
    };
    if(!texture) return finish(WaterProbeCheck::Missing,"missing-texture");
    if(!frame || !revision) return finish(WaterProbeCheck::InvalidIdentity,"invalid-identity");
    if(!expectedResolution || expectedResolution>2048 || !arrayCubes || arrayCubes>258)
        return finish(WaterProbeCheck::InvalidData,"invalid-metadata");
    if(!api.glGetTextureSubImage || !api.glGetTextureParameteriv ||
       !api.glGetTextureLevelParameteriv || !api.glBindBuffer)
        return finish(WaterProbeCheck::Unsupported,"missing-entry-point");
    const auto boundary=[&](const char* operation) {
        if(!errors || errors->checkpoint("default-radiance",operation,[]{return glGetError();})) return true;
        details<<" firstError="<<errors->first()<<" firstStage="<<errors->stage()
            <<" firstOperation="<<errors->operation()<<" errorCount="<<errors->count();
        return false;
    };
    if(!boundary("entry-pending")) return finish(WaterProbeCheck::Unsupported,"upstream-gl-error");
    GLint base=0,last=0,minFilter=0,magFilter=0,wrapS=0,wrapT=0,wrapR=0;
    const auto samplerParameter=[&](GLenum name,const char* label,GLint& value) {
        api.glGetTextureParameteriv(texture,name,&value); return boundary(label);
    };
    if(!samplerParameter(GL_TEXTURE_BASE_LEVEL,"glGetTextureParameteriv/GL_TEXTURE_BASE_LEVEL",base) ||
       !samplerParameter(GL_TEXTURE_MAX_LEVEL,"glGetTextureParameteriv/GL_TEXTURE_MAX_LEVEL",last) ||
       !samplerParameter(GL_TEXTURE_MIN_FILTER,"glGetTextureParameteriv/GL_TEXTURE_MIN_FILTER",minFilter) ||
       !samplerParameter(GL_TEXTURE_MAG_FILTER,"glGetTextureParameteriv/GL_TEXTURE_MAG_FILTER",magFilter) ||
       !samplerParameter(GL_TEXTURE_WRAP_S,"glGetTextureParameteriv/GL_TEXTURE_WRAP_S",wrapS) ||
       !samplerParameter(GL_TEXTURE_WRAP_T,"glGetTextureParameteriv/GL_TEXTURE_WRAP_T",wrapT) ||
       !samplerParameter(GL_TEXTURE_WRAP_R,"glGetTextureParameteriv/GL_TEXTURE_WRAP_R",wrapR))
        return finish(WaterProbeCheck::Unsupported,"parameter-gl-error");
    const auto stateError=glGetError();
    details<<" base="<<base<<" last="<<last<<" filter="<<minFilter<<','<<magFilter
        <<" wrap="<<wrapS<<','<<wrapT<<','<<wrapR<<" stateError="<<stateError;
    if(stateError!=GL_NO_ERROR) return finish(WaterProbeCheck::Unsupported,"state-query");
    if(base<0 || base>13 || last<base || minFilter!=GL_LINEAR_MIPMAP_LINEAR ||
       magFilter!=GL_LINEAR || wrapS!=GL_CLAMP_TO_EDGE || wrapT!=GL_CLAMP_TO_EDGE ||
       wrapR!=GL_CLAMP_TO_EDGE) return finish(WaterProbeCheck::Unsupported,"sampler-state");
    struct Pack
    {
        Api& api; GLint buffer=0,values[8]={};
        const GLenum names[8]={GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,
            GL_PACK_SKIP_PIXELS,GL_PACK_SWAP_BYTES,GL_PACK_LSB_FIRST,
            GL_PACK_IMAGE_HEIGHT,GL_PACK_SKIP_IMAGES};
        explicit Pack(Api& value):api(value)
        {
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&buffer);
            for(unsigned index=0;index<8;++index)
            { glGetIntegerv(names[index],&values[index]); glPixelStorei(names[index],index?0:1); }
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        }
        ~Pack()
        {
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,buffer);
            for(unsigned index=0;index<8;++index) glPixelStorei(names[index],values[index]);
        }
    } pack(api);
    std::vector<WaterProbeMip> mips;
    std::uint32_t expected=expectedResolution;
    std::uint64_t total=0;
    for(GLint level=base;level<=last && level<base+14;++level)
    {
        const auto parameter=[&](GLenum name)
        { GLint value=0; api.glGetTextureLevelParameteriv(texture,level,name,&value); return value; };
        const GLint width=parameter(GL_TEXTURE_WIDTH),height=parameter(GL_TEXTURE_HEIGHT);
        const GLint depth=parameter(GL_TEXTURE_DEPTH),format=parameter(GL_TEXTURE_INTERNAL_FORMAT);
        const GLint compressed=parameter(GL_TEXTURE_COMPRESSED);
        const auto levelError=glGetError();
        details<<" [level="<<level<<" extent="<<width<<'x'<<height<<'x'<<depth
            <<" format="<<format<<" compressed="<<compressed<<" error="<<levelError<<']';
        if(levelError!=GL_NO_ERROR || width<=0 || height<=0 || depth<6 ||
           static_cast<std::uint32_t>(width)!=expected || width!=height)
            return finish(WaterProbeCheck::InvalidData,"level-layout");
        if(compressed || (format!=GL_R11F_G11F_B10F && format!=GL_RGB8 && format!=GL_RGBA8 &&
           format!=GL_RGBA16F && format!=GL_RGBA32F))
            return finish(WaterProbeCheck::Unsupported,"format");
        const std::uint64_t count=std::uint64_t(width)*height*6ull*4ull;
        if(count>WaterProbeSnapshot::maxValues-total ||
           count*sizeof(float)>static_cast<std::uint64_t>(std::numeric_limits<GLsizei>::max()))
            return finish(WaterProbeCheck::Limit,"byte-limit");
        total+=count; WaterProbeMip mip; mip.width=width; mip.height=height;
        mip.rgba.resize(static_cast<std::size_t>(count));
        api.glGetTextureSubImage(texture,level,0,0,0,width,height,6,GL_RGBA,GL_FLOAT,
            static_cast<GLsizei>(count*sizeof(float)),mip.rgba.data());
        if(glGetError()!=GL_NO_ERROR) return finish(WaterProbeCheck::InvalidData,"readback");
        for(std::size_t valueIndex=0;valueIndex<mip.rgba.size();++valueIndex)
        {
            const unsigned channel=static_cast<unsigned>(valueIndex&3u);
            float maximum=std::numeric_limits<float>::max();
            if(format==GL_R11F_G11F_B10F)
                maximum=channel==2 ? 64512.f : (channel==3 ? 1.f : 65024.f);
            else if(format==GL_RGB8 || format==GL_RGBA8)
                maximum=1.f;
            else if(format==GL_RGBA16F)
                maximum=65504.f;
            canonicalizeWaterProbeValue(mip.rgba[valueIndex],maximum,canonicalization);
        }
        mips.push_back(std::move(mip));
        if(width==1) break;
        expected=expected>1 ? expected/2 : 1;
    }
    WaterProbeSnapshot candidate;
    const auto check=candidate.capture(frame,revision,texture,arrayCubes,std::move(mips));
    if(check==WaterProbeCheck::Ready) output=std::move(candidate);
    return finish(check,check==WaterProbeCheck::Ready?"ready":"content-validation");
}

template<class Api>
WaterProbeArrayCheck captureWaterLocalRadiance(Api& api,GLuint texture,
    std::uint32_t expectedResolution,std::uint32_t arrayCubes,
    const std::vector<std::uint32_t>& cubeIndices,Id frame,Id revision,
    WaterProbeArraySnapshot& output,std::string* diagnostic=nullptr)
{
    output.clear(); std::ostringstream details; WaterProbeCanonicalization canonicalization;
    details<<" texture="<<texture<<" resolution="<<expectedResolution
        <<" arrayCubes="<<arrayCubes<<" requestedCubes="<<cubeIndices.size();
    const auto finish=[&](WaterProbeArrayCheck check,const char* reason)
    {
        details<<" canonicalized="<<canonicalization.total()
            <<" nan="<<canonicalization.nanValues
            <<" infinite="<<canonicalization.infiniteValues
            <<" negative="<<canonicalization.negativeValues;
        if(diagnostic) *diagnostic=std::string("reason=")+reason+details.str(); return check;
    };
    if(!texture) return finish(WaterProbeArrayCheck::Missing,"missing-texture");
    if(!frame || !revision) return finish(WaterProbeArrayCheck::InvalidIdentity,"invalid-identity");
    if(!expectedResolution || expectedResolution>2048 || !arrayCubes || arrayCubes>258)
        return finish(WaterProbeArrayCheck::InvalidData,"invalid-metadata");
    if(cubeIndices.size()>WaterProbeArraySnapshot::maxCubes)
        return finish(WaterProbeArrayCheck::Limit,"cube-limit");
    if(!api.glGetTextureParameteriv || !api.glGetTextureLevelParameteriv ||
       (!cubeIndices.empty() && (!api.glGetTextureSubImage || !api.glBindBuffer)))
        return finish(WaterProbeArrayCheck::Unsupported,"missing-entry-point");
    GLint base=0,last=0,minFilter=0,magFilter=0,wrapS=0,wrapT=0,wrapR=0;
    api.glGetTextureParameteriv(texture,GL_TEXTURE_BASE_LEVEL,&base);
    api.glGetTextureParameteriv(texture,GL_TEXTURE_MAX_LEVEL,&last);
    api.glGetTextureParameteriv(texture,GL_TEXTURE_MIN_FILTER,&minFilter);
    api.glGetTextureParameteriv(texture,GL_TEXTURE_MAG_FILTER,&magFilter);
    api.glGetTextureParameteriv(texture,GL_TEXTURE_WRAP_S,&wrapS);
    api.glGetTextureParameteriv(texture,GL_TEXTURE_WRAP_T,&wrapT);
    api.glGetTextureParameteriv(texture,GL_TEXTURE_WRAP_R,&wrapR);
    const auto stateError=glGetError();
    details<<" base="<<base<<" last="<<last<<" filter="<<minFilter<<','<<magFilter
        <<" wrap="<<wrapS<<','<<wrapT<<','<<wrapR<<" stateError="<<stateError;
    if(stateError!=GL_NO_ERROR) return finish(WaterProbeArrayCheck::Unsupported,"state-query");
    if(base<0 || base>13 || last<base || minFilter!=GL_LINEAR_MIPMAP_LINEAR ||
       magFilter!=GL_LINEAR || wrapS!=GL_CLAMP_TO_EDGE || wrapT!=GL_CLAMP_TO_EDGE ||
       wrapR!=GL_CLAMP_TO_EDGE)
        return finish(WaterProbeArrayCheck::Unsupported,"sampler-state");
    if(cubeIndices.empty())
    {
        // A default-only volume has no local texels to own. Still validate the
        // live source array, its full sampled mip chain and every GL query;
        // this path neither alters pack state nor performs a pixel readback.
        std::uint32_t expected=expectedResolution;
        for(GLint level=base;level<=last && level<base+14;++level)
        {
            const auto parameter=[&](GLenum name)
            { GLint value=0; api.glGetTextureLevelParameteriv(texture,level,name,&value); return value; };
            const GLint width=parameter(GL_TEXTURE_WIDTH),height=parameter(GL_TEXTURE_HEIGHT);
            const GLint depth=parameter(GL_TEXTURE_DEPTH),format=parameter(GL_TEXTURE_INTERNAL_FORMAT);
            const GLint compressed=parameter(GL_TEXTURE_COMPRESSED);
            const auto levelError=glGetError();
            details<<" [level="<<level<<" extent="<<width<<'x'<<height<<'x'<<depth
                <<" format="<<format<<" compressed="<<compressed<<" error="<<levelError<<']';
            if(levelError!=GL_NO_ERROR || width<=0 || height<=0 || depth<=0 || depth%6 ||
               static_cast<std::uint64_t>(depth)<std::uint64_t(arrayCubes)*6ull ||
               static_cast<std::uint32_t>(width)!=expected || width!=height)
                return finish(WaterProbeArrayCheck::InvalidData,"level-layout");
            if(compressed || (format!=GL_R11F_G11F_B10F && format!=GL_RGB8 &&
               format!=GL_RGBA8 && format!=GL_RGBA16F && format!=GL_RGBA32F))
                return finish(WaterProbeArrayCheck::Unsupported,"format");
            if(width==1) break;
            expected=expected>1?expected/2:1;
        }
        WaterProbeArraySnapshot candidate;
        const auto check=candidate.captureEmpty(frame,revision,texture,arrayCubes);
        if(check==WaterProbeArrayCheck::Ready) output=std::move(candidate);
        return finish(check,check==WaterProbeArrayCheck::Ready?"ready-empty":"content-validation");
    }
    struct Pack
    {
        Api& api; GLint buffer=0,values[8]={};
        const GLenum names[8]={GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,
            GL_PACK_SKIP_PIXELS,GL_PACK_SWAP_BYTES,GL_PACK_LSB_FIRST,
            GL_PACK_IMAGE_HEIGHT,GL_PACK_SKIP_IMAGES};
        explicit Pack(Api& value):api(value)
        {
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&buffer);
            for(unsigned index=0;index<8;++index)
            { glGetIntegerv(names[index],&values[index]); glPixelStorei(names[index],index?0:1); }
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        }
        ~Pack()
        {
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,buffer);
            for(unsigned index=0;index<8;++index) glPixelStorei(names[index],values[index]);
        }
    } pack(api);
    std::vector<WaterProbeCubeElement> cubes; cubes.reserve(cubeIndices.size());
    std::uint64_t total=0;
    for(std::uint32_t cubeIndex:cubeIndices)
    {
        if(!cubeIndex || cubeIndex>=arrayCubes)
            return finish(WaterProbeArrayCheck::InvalidData,"cube-index");
        WaterProbeCubeElement cube; cube.cubeIndex=cubeIndex;
        std::uint32_t expected=expectedResolution;
        for(GLint level=base;level<=last && level<base+14;++level)
        {
            const auto parameter=[&](GLenum name)
            { GLint value=0; api.glGetTextureLevelParameteriv(texture,level,name,&value); return value; };
            const GLint width=parameter(GL_TEXTURE_WIDTH),height=parameter(GL_TEXTURE_HEIGHT);
            const GLint depth=parameter(GL_TEXTURE_DEPTH),format=parameter(GL_TEXTURE_INTERNAL_FORMAT);
            const GLint compressed=parameter(GL_TEXTURE_COMPRESSED);
            const auto levelError=glGetError();
            if(cubeIndex==cubeIndices.front())
                details<<" [level="<<level<<" extent="<<width<<'x'<<height<<'x'<<depth
                    <<" format="<<format<<" compressed="<<compressed
                    <<" error="<<levelError<<']';
            if(levelError!=GL_NO_ERROR || width<=0 || height<=0 ||
               static_cast<std::uint64_t>(cubeIndex+1)*6ull>static_cast<std::uint64_t>(depth) ||
               static_cast<std::uint32_t>(width)!=expected || width!=height)
                return finish(WaterProbeArrayCheck::InvalidData,"level-layout");
            if(compressed || (format!=GL_R11F_G11F_B10F && format!=GL_RGB8 &&
               format!=GL_RGBA8 && format!=GL_RGBA16F && format!=GL_RGBA32F))
                return finish(WaterProbeArrayCheck::Unsupported,"format");
            const std::uint64_t count=std::uint64_t(width)*height*6ull*4ull;
            if(count>WaterProbeArraySnapshot::maxValues-total ||
               count*sizeof(float)>static_cast<std::uint64_t>(std::numeric_limits<GLsizei>::max()))
                return finish(WaterProbeArrayCheck::Limit,"byte-limit");
            total+=count; WaterProbeMip mip; mip.width=width; mip.height=height;
            mip.rgba.resize(static_cast<std::size_t>(count));
            api.glGetTextureSubImage(texture,level,0,0,static_cast<GLint>(cubeIndex*6),
                width,height,6,GL_RGBA,GL_FLOAT,static_cast<GLsizei>(count*sizeof(float)),
                mip.rgba.data());
            if(glGetError()!=GL_NO_ERROR)
                return finish(WaterProbeArrayCheck::InvalidData,"readback");
            for(std::size_t valueIndex=0;valueIndex<mip.rgba.size();++valueIndex)
            {
                const unsigned channel=static_cast<unsigned>(valueIndex&3u);
                float maximum=std::numeric_limits<float>::max();
                if(format==GL_R11F_G11F_B10F)
                    maximum=channel==2 ? 64512.f : (channel==3 ? 1.f : 65024.f);
                else if(format==GL_RGB8 || format==GL_RGBA8) maximum=1.f;
                else if(format==GL_RGBA16F) maximum=65504.f;
                canonicalizeWaterProbeValue(mip.rgba[valueIndex],maximum,canonicalization);
            }
            cube.mips.push_back(std::move(mip));
            if(width==1) break;
            expected=expected>1?expected/2:1;
        }
        cubes.push_back(std::move(cube));
    }
    WaterProbeArraySnapshot candidate;
    const auto check=candidate.capture(frame,revision,texture,arrayCubes,std::move(cubes));
    if(check==WaterProbeArrayCheck::Ready) output=std::move(candidate);
    return finish(check,check==WaterProbeArrayCheck::Ready?"ready":"content-validation");
}

template<class Api>
WaterIrradianceCheck captureWaterIrradiance(Api& api,GLuint texture,
    std::uint32_t expectedResolution,std::uint32_t arrayCubes,
    const std::vector<std::uint32_t>& cubeIndices,Id frame,Id revision,
    WaterIrradianceArraySnapshot& output,std::string* diagnostic=nullptr)
{
    output.clear(); std::ostringstream details; WaterProbeCanonicalization canonicalization;
    details<<" texture="<<texture<<" resolution="<<expectedResolution
        <<" arrayCubes="<<arrayCubes<<" requestedCubes="<<cubeIndices.size();
    const auto finish=[&](WaterIrradianceCheck check,const char* reason)
    {
        details<<" canonicalized="<<canonicalization.total()
            <<" nan="<<canonicalization.nanValues
            <<" infinite="<<canonicalization.infiniteValues
            <<" negative="<<canonicalization.negativeValues;
        if(diagnostic) *diagnostic=std::string("reason=")+reason+details.str(); return check;
    };
    if(!texture) return finish(WaterIrradianceCheck::Missing,"missing-texture");
    if(!frame || !revision) return finish(WaterIrradianceCheck::InvalidIdentity,"invalid-identity");
    if(!expectedResolution || expectedResolution>256 || !arrayCubes || arrayCubes>258 ||
       cubeIndices.empty()) return finish(WaterIrradianceCheck::InvalidData,"invalid-metadata");
    if(cubeIndices.size()>WaterIrradianceArraySnapshot::maxCubes)
        return finish(WaterIrradianceCheck::Limit,"cube-limit");
    if(!api.glGetTextureSubImage || !api.glGetTextureParameteriv ||
       !api.glGetTextureLevelParameteriv || !api.glBindBuffer)
        return finish(WaterIrradianceCheck::Unsupported,"missing-entry-point");
    GLint base=0,last=0,minFilter=0,magFilter=0,wrapS=0,wrapT=0,wrapR=0;
    api.glGetTextureParameteriv(texture,GL_TEXTURE_BASE_LEVEL,&base);
    api.glGetTextureParameteriv(texture,GL_TEXTURE_MAX_LEVEL,&last);
    api.glGetTextureParameteriv(texture,GL_TEXTURE_MIN_FILTER,&minFilter);
    api.glGetTextureParameteriv(texture,GL_TEXTURE_MAG_FILTER,&magFilter);
    api.glGetTextureParameteriv(texture,GL_TEXTURE_WRAP_S,&wrapS);
    api.glGetTextureParameteriv(texture,GL_TEXTURE_WRAP_T,&wrapT);
    api.glGetTextureParameteriv(texture,GL_TEXTURE_WRAP_R,&wrapR);
    const auto stateError=glGetError();
    details<<" base="<<base<<" last="<<last<<" filter="<<minFilter<<','<<magFilter
        <<" wrap="<<wrapS<<','<<wrapT<<','<<wrapR<<" stateError="<<stateError;
    if(stateError!=GL_NO_ERROR) return finish(WaterIrradianceCheck::Unsupported,"state-query");
    if(base<0 || base>13 || last<base ||
       (minFilter!=GL_LINEAR && minFilter!=GL_LINEAR_MIPMAP_LINEAR) ||
       magFilter!=GL_LINEAR || wrapS!=GL_CLAMP_TO_EDGE || wrapT!=GL_CLAMP_TO_EDGE ||
       wrapR!=GL_CLAMP_TO_EDGE)
        return finish(WaterIrradianceCheck::Unsupported,"sampler-state");
    const auto parameter=[&](GLenum name)
    { GLint value=0; api.glGetTextureLevelParameteriv(texture,base,name,&value); return value; };
    const GLint width=parameter(GL_TEXTURE_WIDTH),height=parameter(GL_TEXTURE_HEIGHT);
    const GLint depth=parameter(GL_TEXTURE_DEPTH),format=parameter(GL_TEXTURE_INTERNAL_FORMAT);
    const GLint compressed=parameter(GL_TEXTURE_COMPRESSED); const auto levelError=glGetError();
    details<<" [level="<<base<<" extent="<<width<<'x'<<height<<'x'<<depth
        <<" format="<<format<<" compressed="<<compressed<<" error="<<levelError<<']';
    if(levelError!=GL_NO_ERROR || width<=0 || width!=height ||
       static_cast<std::uint32_t>(width)!=expectedResolution)
        return finish(WaterIrradianceCheck::InvalidData,"level-layout");
    if(compressed || (format!=GL_R11F_G11F_B10F && format!=GL_RGB8 &&
       format!=GL_RGBA8 && format!=GL_RGBA16F && format!=GL_RGBA32F))
        return finish(WaterIrradianceCheck::Unsupported,"format");
    struct Pack
    {
        Api& api; GLint buffer=0,values[8]={};
        const GLenum names[8]={GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,
            GL_PACK_SKIP_PIXELS,GL_PACK_SWAP_BYTES,GL_PACK_LSB_FIRST,
            GL_PACK_IMAGE_HEIGHT,GL_PACK_SKIP_IMAGES};
        explicit Pack(Api& value):api(value)
        {
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&buffer);
            for(unsigned index=0;index<8;++index)
            { glGetIntegerv(names[index],&values[index]); glPixelStorei(names[index],index?0:1); }
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        }
        ~Pack()
        {
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,buffer);
            for(unsigned index=0;index<8;++index) glPixelStorei(names[index],values[index]);
        }
    } pack(api);
    std::array<bool,258> seen{}; std::vector<WaterProbeCubeElement> cubes;
    cubes.reserve(cubeIndices.size()); std::uint64_t total=0;
    for(std::uint32_t cubeIndex:cubeIndices)
    {
        if(cubeIndex>=arrayCubes || seen[cubeIndex] ||
           static_cast<std::uint64_t>(cubeIndex+1)*6ull>static_cast<std::uint64_t>(depth))
            return finish(WaterIrradianceCheck::InvalidData,"cube-index");
        seen[cubeIndex]=true;
        const std::uint64_t count=std::uint64_t(width)*height*6ull*4ull;
        if(count>WaterIrradianceArraySnapshot::maxValues-total ||
           count*sizeof(float)>static_cast<std::uint64_t>(std::numeric_limits<GLsizei>::max()))
            return finish(WaterIrradianceCheck::Limit,"byte-limit");
        total+=count; WaterProbeCubeElement cube; cube.cubeIndex=cubeIndex;
        WaterProbeMip mip; mip.width=width; mip.height=height;
        mip.rgba.resize(static_cast<std::size_t>(count));
        api.glGetTextureSubImage(texture,base,0,0,static_cast<GLint>(cubeIndex*6),
            width,height,6,GL_RGBA,GL_FLOAT,static_cast<GLsizei>(count*sizeof(float)),
            mip.rgba.data());
        if(glGetError()!=GL_NO_ERROR)
            return finish(WaterIrradianceCheck::InvalidData,"readback");
        for(std::size_t valueIndex=0;valueIndex<mip.rgba.size();++valueIndex)
        {
            const unsigned channel=static_cast<unsigned>(valueIndex&3u);
            float maximum=std::numeric_limits<float>::max();
            if(format==GL_R11F_G11F_B10F)
                maximum=channel==2 ? 64512.f : (channel==3 ? 1.f : 65024.f);
            else if(format==GL_RGB8 || format==GL_RGBA8) maximum=1.f;
            else if(format==GL_RGBA16F) maximum=65504.f;
            canonicalizeWaterProbeValue(mip.rgba[valueIndex],maximum,canonicalization);
        }
        cube.mips.push_back(std::move(mip)); cubes.push_back(std::move(cube));
    }
    WaterIrradianceArraySnapshot candidate;
    const auto check=candidate.capture(frame,revision,texture,arrayCubes,std::move(cubes));
    if(check==WaterIrradianceCheck::Ready) output=std::move(candidate);
    return finish(check,check==WaterIrradianceCheck::Ready?"ready":"content-validation");
}
}
