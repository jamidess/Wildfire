// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_gl_sky_texture_capture.h"
#include <algorithm>

namespace firedodo_native
{
struct ImpostorIndexedTextureMip
{
    GLint level=0;
    std::uint32_t width=0,height=0;
    std::uint64_t bytes=0;
};
struct ImpostorIndexedTextureSampling
{
    GLint minFilter=0,magFilter=0,baseLevel=0,lastLevel=0;
    SkyTextureFormat format=SkyTextureFormat::LinearRGBA8;
    SkyTextureWrap u=SkyTextureWrap::Clamp,v=SkyTextureWrap::Clamp;
    SkyTextureFilter filter=SkyTextureFilter::Linear;
    std::array<GLint,4> swizzle{};
    std::uint32_t lastMip=0;
    std::uint64_t totalBytes=0;
    std::vector<ImpostorIndexedTextureMip> mips;
};
namespace impostor_indexed_sampler_detail
{
inline bool samplingInteger(GLenum name)
{
    return name==GL_TEXTURE_MIN_FILTER || name==GL_TEXTURE_MAG_FILTER || name==GL_TEXTURE_WRAP_S ||
        name==GL_TEXTURE_WRAP_T || name==GL_TEXTURE_COMPARE_MODE || name==0x8A48; // sRGB decode is sampling state.
}
template<class Api> struct IntegerQuery
{
    Api* api=nullptr; GLuint sampler=0;
    explicit operator bool() const { return api && api->glGetTextureParameteriv && (!sampler || api->glGetSamplerParameteriv); }
    void operator()(GLuint texture,GLenum name,GLint* output) const
    {
        if(sampler && samplingInteger(name)) api->glGetSamplerParameteriv(sampler,name,output);
        else api->glGetTextureParameteriv(texture,name,output);
    }
};
template<class Api> struct FloatQuery
{
    Api* api=nullptr; GLuint sampler=0;
    explicit operator bool() const { return api && (sampler?bool(api->glGetSamplerParameterfv):bool(api->glGetTextureParameterfv)); }
    void operator()(GLuint texture,GLenum name,GLfloat* output) const
    {
        if(sampler) api->glGetSamplerParameterfv(sampler,name,output);
        else api->glGetTextureParameterfv(texture,name,output);
    }
};
template<class Api> struct Adapter
{
    decltype(std::declval<Api&>().glGetTextureImage) glGetTextureImage;
    IntegerQuery<Api> glGetTextureParameteriv;
    FloatQuery<Api> glGetTextureParameterfv;
    decltype(std::declval<Api&>().glGetTextureLevelParameteriv) glGetTextureLevelParameteriv;
    decltype(std::declval<Api&>().glBindBuffer) glBindBuffer;
    explicit Adapter(Api& api,GLuint sampler):glGetTextureImage(api.glGetTextureImage),
        glGetTextureParameteriv{&api,sampler},glGetTextureParameterfv{&api,sampler},
        glGetTextureLevelParameteriv(api.glGetTextureLevelParameteriv),glBindBuffer(api.glBindBuffer) {}
};
inline bool matches(const ImpostorIndexedTextureSampling& observed,const SkyTextureSnapshot& source)
{
    if(source.format!=observed.format || source.u!=observed.u || source.v!=observed.v || source.filter!=observed.filter ||
       !source.lastMip || *source.lastMip!=observed.lastMip || source.mips.size()!=observed.mips.size()) return false;
    for(std::size_t at=0;at<observed.mips.size();++at) {
        const auto& actual=observed.mips[at]; const auto& frozen=source.mips[at];
        if(actual.width!=frozen.width || actual.height!=frozen.height || actual.bytes!=frozen.bytes.size()) return false;
    }
    return true;
}
}

// Metadata only: no images, objects, bindings, pack state, or active units are changed.
// The texture retains base/max, swizzle, storage and mip ownership. Only effective
// sampling parameters come from a nonzero sampler object.
template<class Api>
bool queryImpostorIndexedTextureSampling(Api& api,GLuint texture,GLuint sampler,bool hasAnisotropy,
    ImpostorIndexedTextureSampling& output,std::string* diagnostic=nullptr)
{
    output={};
    const auto finish=[&](bool accepted,const char* reason) {
        if(diagnostic) *diagnostic=std::string("reason=")+reason+" texture="+std::to_string(texture)+" sampler="+std::to_string(sampler);
        return accepted;
    };
    try {
        if(!texture) return finish(false,"indexed-missing-texture");
        if(!api.glGetTextureParameteriv || !api.glGetTextureLevelParameteriv || !api.glGetError ||
           (sampler?(!api.glGetSamplerParameteriv || !api.glGetSamplerParameterfv):!api.glGetTextureParameterfv))
            return finish(false,"indexed-sampling-entry-point");
        impostor_indexed_sampler_detail::IntegerQuery<Api> integer{&api,sampler};
        impostor_indexed_sampler_detail::FloatQuery<Api> real{&api,sampler};
        const auto get=[&](GLenum name) { GLint value=0; integer(texture,name,&value); return value; };
        const auto getReal=[&](GLenum name) { GLfloat value=0; real(texture,name,&value); return value; };
        ImpostorIndexedTextureSampling selected;
        selected.minFilter=get(GL_TEXTURE_MIN_FILTER); selected.magFilter=get(GL_TEXTURE_MAG_FILTER);
        const auto wrapS=get(GL_TEXTURE_WRAP_S),wrapT=get(GL_TEXTURE_WRAP_T);
        selected.baseLevel=get(GL_TEXTURE_BASE_LEVEL); selected.lastLevel=get(GL_TEXTURE_MAX_LEVEL);
        const auto compare=get(GL_TEXTURE_COMPARE_MODE);
        selected.swizzle={{get(GL_TEXTURE_SWIZZLE_R),get(GL_TEXTURE_SWIZZLE_G),get(GL_TEXTURE_SWIZZLE_B),get(GL_TEXTURE_SWIZZLE_A)}};
        const auto bias=getReal(GL_TEXTURE_LOD_BIAS),minLod=getReal(GL_TEXTURE_MIN_LOD),maxLod=getReal(GL_TEXTURE_MAX_LOD);
        const auto aniso=hasAnisotropy?getReal(0x84FE):1.f;
        if(api.glGetError()!=GL_NO_ERROR) return finish(false,"indexed-sampling-query-error");
        const bool point=selected.minFilter==GL_NEAREST && selected.magFilter==GL_NEAREST;
        const bool linear=selected.minFilter==GL_LINEAR && selected.magFilter==GL_LINEAR;
        const bool nearestMip=selected.minFilter==GL_NEAREST_MIPMAP_LINEAR && selected.magFilter==GL_LINEAR;
        const bool mip=(selected.minFilter==GL_LINEAR_MIPMAP_LINEAR && selected.magFilter==GL_LINEAR) || nearestMip;
        const auto wrapOK=[](GLint value) { return value==GL_REPEAT || value==GL_CLAMP_TO_EDGE || value==GL_MIRRORED_REPEAT; };
        if(!(point || linear || mip)) return finish(false,"indexed-sampling-filter");
        if(!wrapOK(wrapS) || !wrapOK(wrapT)) return finish(false,"indexed-sampling-wrap");
        if(selected.baseLevel<0 || selected.baseLevel>13 || selected.lastLevel<selected.baseLevel)
            return finish(false,"indexed-sampling-mip-range");
        if(compare!=GL_NONE) return finish(false,"indexed-sampling-comparison");
        if(selected.swizzle!=std::array<GLint,4>{{GL_RED,GL_GREEN,GL_BLUE,GL_ALPHA}})
            return finish(false,"indexed-sampling-swizzle");
        if(!std::isfinite(bias) || !std::isfinite(minLod) || !std::isfinite(maxLod) || bias!=0.f || minLod>0.f || maxLod<13.f)
            return finish(false,"indexed-sampling-lod");
        if(!std::isfinite(aniso) || aniso!=1.f) return finish(false,"indexed-sampling-anisotropy");
        const auto wrap=[](GLint value) { return value==GL_REPEAT?SkyTextureWrap::Repeat:
            value==GL_MIRRORED_REPEAT?SkyTextureWrap::Mirror:SkyTextureWrap::Clamp; };
        selected.u=wrap(wrapS); selected.v=wrap(wrapT);
        selected.filter=point?SkyTextureFilter::Point:nearestMip?SkyTextureFilter::NearestMipLinear:
            mip?SkyTextureFilter::Trilinear:SkyTextureFilter::Linear;
        GLint firstFormat=0,expectedW=0,expectedH=0;
        for(GLint level=selected.baseLevel;level<=selected.lastLevel && level<selected.baseLevel+14;++level) {
            const auto parameter=[&](GLenum name) { GLint value=0; api.glGetTextureLevelParameteriv(texture,level,name,&value); return value; };
            const auto width=parameter(GL_TEXTURE_WIDTH),height=parameter(GL_TEXTURE_HEIGHT);
            const auto format=parameter(GL_TEXTURE_INTERNAL_FORMAT),compressed=parameter(GL_TEXTURE_COMPRESSED);
            if(api.glGetError()!=GL_NO_ERROR || width<=0 || height<=0) return finish(false,"indexed-sampling-level-query");
            if(width>8192 || height>8192) return finish(false,"indexed-sampling-extent-limit");
            const bool unsizedRGB=format==GL_RGB,unsizedRGBA=format==GL_RGBA;
            if(unsizedRGB || unsizedRGBA) {
                const auto r=parameter(GL_TEXTURE_RED_SIZE),g=parameter(GL_TEXTURE_GREEN_SIZE);
                const auto b=parameter(GL_TEXTURE_BLUE_SIZE),a=parameter(GL_TEXTURE_ALPHA_SIZE);
                if(api.glGetError()!=GL_NO_ERROR || r!=8 || g!=8 || b!=8 || a!=(unsizedRGBA?8:0))
                    return finish(false,"indexed-sampling-unsized-format");
            }
            if(compressed || (!unsizedRGB && !unsizedRGBA && format!=GL_R8 && format!=GL_RG8 && format!=GL_RGB8 && format!=GL_RGBA8 &&
               format!=GL_SRGB8_ALPHA8 && format!=GL_RGB16F && format!=GL_RGBA16F && format!=GL_RGBA32F && format!=GL_RG16F && format!=GL_RG32F))
                return finish(false,"indexed-sampling-format");
            if(format==GL_SRGB8_ALPHA8) {
                const auto decode=get(0x8A48);
                if(api.glGetError()!=GL_NO_ERROR || decode!=0x8A49) return finish(false,"indexed-sampling-srgb-decode");
            }
            if(level==selected.baseLevel) {
                firstFormat=format;
                GLint naturalLast=0;
                for(GLint mipExtent=width>height?width:height;mipExtent>1;mipExtent/=2) ++naturalLast;
                selected.lastMip=mip?static_cast<std::uint32_t>((std::min)(selected.lastLevel-selected.baseLevel,naturalLast)):0u;
            } else if(format!=firstFormat || width!=expectedW || height!=expectedH)
                return finish(false,"indexed-sampling-mip-chain");
            const bool hdr=format==GL_RGB16F || format==GL_RGBA16F || format==GL_RGBA32F || format==GL_RG16F || format==GL_RG32F;
            selected.format=hdr?SkyTextureFormat::LinearRGBA32F:format==GL_SRGB8_ALPHA8?SkyTextureFormat::SRGBA8:SkyTextureFormat::LinearRGBA8;
            const auto bytes=std::uint64_t(width)*static_cast<unsigned>(height)*(hdr?16u:4u);
            if(bytes>SkyTextureSnapshot::maxBytes-selected.totalBytes) return finish(false,"indexed-sampling-byte-limit");
            selected.totalBytes+=bytes;
            selected.mips.push_back({level,static_cast<std::uint32_t>(width),static_cast<std::uint32_t>(height),bytes});
            if(!mip || (width==1 && height==1)) break;
            expectedW=width>1?width/2:1; expectedH=height>1?height/2:1;
        }
        if(selected.mips.empty() || selected.mips.size()!=std::size_t(selected.lastMip)+1)
            return finish(false,"indexed-sampling-incomplete-mips");
        output=std::move(selected);
        return finish(true,"indexed-sampling-ready");
    } catch(...) { output={}; return finish(false,"indexed-sampling-allocation"); }
}

template<class Api>
bool impostorIndexedTextureSamplingMatches(Api& api,GLuint texture,GLuint sampler,bool hasAnisotropy,
    const SkyTextureSnapshot& source,std::string* diagnostic=nullptr)
{
    ImpostorIndexedTextureSampling observed;
    if(!queryImpostorIndexedTextureSampling(api,texture,sampler,hasAnisotropy,observed,diagnostic)) return false;
    if(!impostor_indexed_sampler_detail::matches(observed,source)) {
        if(diagnostic) *diagnostic="reason=indexed-sampling-source-metadata-changed texture="+std::to_string(texture)+" sampler="+std::to_string(sampler);
        return false;
    }
    return true;
}

// Admitted indexed attachment path. Existing generic capture
// remains sampler-zero-only, including its unchanged zero-sampler behavior.
template<class Api>
SkyTextureCheck captureImpostorIndexedTexture2D(Api& api,GLuint texture,GLuint sampler,bool hasAnisotropy,
    SkyTextureRole role,std::uint64_t identity,SkyTextureSnapshot& output,std::string* diagnostic=nullptr,
    std::array<GLint,4>* representedSwizzle=nullptr,std::uint64_t byteBudget=SkyTextureSnapshot::maxBytes)
{
    if(!sampler) return captureSkyTexture2D(api,texture,sampler,hasAnisotropy,role,identity,output,diagnostic,representedSwizzle,byteBudget);
    output={};
    ImpostorIndexedTextureSampling sampling;
    if(!queryImpostorIndexedTextureSampling(api,texture,sampler,hasAnisotropy,sampling,diagnostic)) return SkyTextureCheck::Unsupported;
    if(!identity) {
        if(diagnostic) *diagnostic="reason=indexed-invalid-identity texture="+std::to_string(texture)+" sampler="+std::to_string(sampler);
        return SkyTextureCheck::InvalidIdentity;
    }
    if(sampling.totalBytes>byteBudget) {
        if(diagnostic) *diagnostic="reason=indexed-aggregate-byte-limit texture="+std::to_string(texture)+" sampler="+std::to_string(sampler);
        return SkyTextureCheck::Limit;
    }
    impostor_indexed_sampler_detail::Adapter<Api> adapter(api,sampler);
    std::string readerDiagnostic;
    std::array<GLint,4> swizzle{};
    auto result=captureSkyTexture2D(adapter,texture,0,hasAnisotropy,role,identity,output,&readerDiagnostic,&swizzle,byteBudget);
    const auto marker=readerDiagnostic.find(" sampler=0");
    if(marker!=std::string::npos) readerDiagnostic.replace(marker,10," sampler="+std::to_string(sampler));
    if(result==SkyTextureCheck::Ready && (!impostor_indexed_sampler_detail::matches(sampling,output) || swizzle!=sampling.swizzle)) {
        output={}; result=SkyTextureCheck::Unsupported;
        readerDiagnostic="reason=indexed-sampling-changed-during-capture texture="+std::to_string(texture)+" sampler="+std::to_string(sampler);
    }
    if(result==SkyTextureCheck::Ready && representedSwizzle) *representedSwizzle=swizzle;
    if(diagnostic) *diagnostic=std::move(readerDiagnostic);
    return result;
}

// Ordinary diffuse attachments share the same bounded material representation.
// Admission and physical face ownership belong to their separate caller proof;
// this entry never broadens the generic sky/body/legacy texture reader.
template<class Api>
SkyTextureCheck captureImpostorDiffuseAttachmentTexture2D(Api& api,GLuint texture,GLuint sampler,bool hasAnisotropy,
    SkyTextureRole role,std::uint64_t identity,SkyTextureSnapshot& output,std::string* diagnostic=nullptr,
    std::array<GLint,4>* representedSwizzle=nullptr,std::uint64_t byteBudget=SkyTextureSnapshot::maxBytes)
{
    return captureImpostorIndexedTexture2D(api,texture,sampler,hasAnisotropy,role,identity,output,
        diagnostic,representedSwizzle,byteBudget);
}
}
