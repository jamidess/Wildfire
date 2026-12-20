// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_texture.h"
#include <algorithm>
#include <array>
#include <unordered_map>
#include <utility>
#include <sstream>

namespace firedodo_native
{
// Caller resolves an actual sampler2D binding. Sampler objects are deliberately
// unsupported until their effective state can be represented without guessing.
// This is synchronous diagnostic readback, never a per-frame rendering path.
template<class Api>
SkyTextureCheck captureSkyTexture2D(Api& api, GLuint texture, GLuint sampler,
    bool hasAnisotropy, SkyTextureRole role, std::uint64_t identity,
    SkyTextureSnapshot& output, std::string* diagnostic=nullptr,
    std::array<GLint,4>* representedSwizzle=nullptr,
    std::uint64_t byteBudget=SkyTextureSnapshot::maxBytes)
{
    output = {};
    std::ostringstream details;
    details<<" texture="<<texture<<" sampler="<<sampler;
    auto finish=[&](SkyTextureCheck check,const char* reason) {
        if(diagnostic) *diagnostic=std::string("reason=")+reason+details.str();
        return check;
    };
    if (!texture) return finish(SkyTextureCheck::Missing,"missing-texture");
    if (!identity) return finish(SkyTextureCheck::InvalidIdentity,"invalid-identity");
    if (sampler) return finish(SkyTextureCheck::Unsupported,"sampler-object");
    if (!api.glGetTextureImage || !api.glGetTextureParameteriv ||
        !api.glGetTextureParameterfv || !api.glGetTextureLevelParameteriv || !api.glBindBuffer)
        return finish(SkyTextureCheck::Unsupported,"missing-entry-point");
    auto integer = [&](GLenum name) { GLint value=0; api.glGetTextureParameteriv(texture,name,&value); return value; };
    auto real = [&](GLenum name) { GLfloat value=0; api.glGetTextureParameterfv(texture,name,&value); return value; };
    const auto minFilter=integer(GL_TEXTURE_MIN_FILTER), magFilter=integer(GL_TEXTURE_MAG_FILTER);
    const auto wrapS=integer(GL_TEXTURE_WRAP_S), wrapT=integer(GL_TEXTURE_WRAP_T);
    const auto base=integer(GL_TEXTURE_BASE_LEVEL), last=integer(GL_TEXTURE_MAX_LEVEL);
    const bool point=minFilter==GL_NEAREST && magFilter==GL_NEAREST;
    const bool linear=minFilter==GL_LINEAR && magFilter==GL_LINEAR;
    const bool nearestMip=minFilter==0x2702 /* GL_NEAREST_MIPMAP_LINEAR */ && magFilter==GL_LINEAR;
    const bool mip=(minFilter==GL_LINEAR_MIPMAP_LINEAR && magFilter==GL_LINEAR) || nearestMip;
    const auto wrapOK=[](GLint v) { return v==GL_REPEAT || v==GL_CLAMP_TO_EDGE || v==GL_MIRRORED_REPEAT; };
    const auto compare=integer(GL_TEXTURE_COMPARE_MODE);
    const auto r=integer(GL_TEXTURE_SWIZZLE_R),g=integer(GL_TEXTURE_SWIZZLE_G);
    const auto b=integer(GL_TEXTURE_SWIZZLE_B),a=integer(GL_TEXTURE_SWIZZLE_A);
    const auto bias=real(GL_TEXTURE_LOD_BIAS),minLod=real(GL_TEXTURE_MIN_LOD),maxLod=real(GL_TEXTURE_MAX_LOD);
    const auto aniso=hasAnisotropy ? real(0x84FE /* MAX_ANISOTROPY_EXT */) : 1.f;
    const auto error=glGetError();
    details<<" minFilter="<<minFilter<<" magFilter="<<magFilter<<" wrap="<<wrapS<<','<<wrapT
        <<" base="<<base<<" last="<<last<<" compare="<<compare<<" swizzle="<<r<<','<<g<<','<<b<<','<<a
        <<" lod="<<bias<<','<<minLod<<','<<maxLod<<" anisotropy="<<aniso<<" glError="<<error;
    if(error!=GL_NO_ERROR) return finish(SkyTextureCheck::Unsupported,"state-query-error");
    if(!(point || linear || mip)) return finish(SkyTextureCheck::Unsupported,"filter");
    if(!wrapOK(wrapS) || !wrapOK(wrapT)) return finish(SkyTextureCheck::Unsupported,"wrap");
    if(base<0 || base>13 || last<base) return finish(SkyTextureCheck::Unsupported,"mip-range");
    if(compare!=GL_NONE) return finish(SkyTextureCheck::Unsupported,"comparison");
    const std::array<GLint,4> effectiveSwizzle{{r,g,b,a}};
    const bool defaultSwizzle=r==GL_RED && g==GL_GREEN && b==GL_BLUE && a==GL_ALPHA;
    const auto representable=[](GLint component) {
        return component==GL_RED || component==GL_GREEN || component==GL_BLUE
            || component==GL_ALPHA || component==GL_ZERO || component==GL_ONE;
    };
    if(!defaultSwizzle && (!representedSwizzle
        || !representable(r) || !representable(g) || !representable(b) || !representable(a)))
        return finish(SkyTextureCheck::Unsupported,"swizzle");
    if(bias!=0.f || !(minLod<=0.f) || !(maxLod>=13.f)) return finish(SkyTextureCheck::Unsupported,"lod");
    if(aniso!=1.f) return finish(SkyTextureCheck::Unsupported,"anisotropy");
    SkyTextureSnapshot result;
    result.resource=identity; result.revision=1; result.role=role;
    const auto nativeWrap=[](GLint v) {
        return v==GL_REPEAT?SkyTextureWrap::Repeat:
            v==GL_MIRRORED_REPEAT?SkyTextureWrap::Mirror:SkyTextureWrap::Clamp;
    };
    result.u=nativeWrap(wrapS); result.v=nativeWrap(wrapT);
    result.filter=point ? SkyTextureFilter::Point : nearestMip ? SkyTextureFilter::NearestMipLinear :
        mip ? SkyTextureFilter::Trilinear : SkyTextureFilter::Linear;
    struct Pack
    {
        Api& api; GLint buffer=0, values[8]={};
        const GLenum names[8]={GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,
            GL_PACK_SKIP_PIXELS,GL_PACK_SWAP_BYTES,GL_PACK_LSB_FIRST,GL_PACK_IMAGE_HEIGHT,GL_PACK_SKIP_IMAGES};
        Pack(Api& a):api(a) {
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&buffer);
            for (unsigned i=0;i<8;++i) { glGetIntegerv(names[i],&values[i]); glPixelStorei(names[i],i==0?1:0); }
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        }
        ~Pack() {
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,buffer);
            for(unsigned i=0;i<8;++i) glPixelStorei(names[i],values[i]);
        }
    } pack(api);
    std::uint64_t total=0;
    GLint firstFormat=0, expectedW=0, expectedH=0;
    for(GLint level=base; level<=last && level<base+14; ++level)
    {
        auto parameter=[&](GLenum name) { GLint v=0; api.glGetTextureLevelParameteriv(texture,level,name,&v); return v; };
        const auto w=parameter(GL_TEXTURE_WIDTH), h=parameter(GL_TEXTURE_HEIGHT);
        const auto format=parameter(GL_TEXTURE_INTERNAL_FORMAT), compressed=parameter(GL_TEXTURE_COMPRESSED);
        const auto levelError=glGetError();
        details<<" [level="<<level<<" width="<<w<<" height="<<h<<" format="<<format<<" compressed="<<compressed<<" glError="<<levelError<<']';
        if(levelError!=GL_NO_ERROR || w<=0 || h<=0) return finish(SkyTextureCheck::InvalidData,"level-query-or-extent");
        if(w>8192 || h>8192) return finish(SkyTextureCheck::Limit,"extent-limit");
        // A caller that explicitly owns the sampled swizzle may preserve R8/RG8
        // through GL's defined RGBA readback expansion. Generic sky capture
        // remains fail-closed because its packet has no swizzle field.
        const bool representedChannels=(format==GL_R8 || format==GL_RG8) && representedSwizzle;
        const bool unsizedRGB=format==GL_RGB, unsizedRGBA=format==GL_RGBA;
        if(unsizedRGB || unsizedRGBA)
        {
            // Legacy viewer images can retain an unsized internal format.
            // Check the storage selected by GL before representing it as RGBA8.
            const auto redBits=parameter(GL_TEXTURE_RED_SIZE), greenBits=parameter(GL_TEXTURE_GREEN_SIZE);
            const auto blueBits=parameter(GL_TEXTURE_BLUE_SIZE), alphaBits=parameter(GL_TEXTURE_ALPHA_SIZE);
            const auto storageError=glGetError();
            details<<" componentBits="<<redBits<<','<<greenBits<<','<<blueBits<<','<<alphaBits;
            if(storageError!=GL_NO_ERROR || redBits!=8 || greenBits!=8 || blueBits!=8 ||
               alphaBits!=(unsizedRGBA?8:0))
                return finish(SkyTextureCheck::Unsupported,"unsized-format-storage");
        }
        if(compressed || (!representedChannels && !unsizedRGB && !unsizedRGBA && format!=GL_RGB8 && format!=GL_RGBA8
            && format!=GL_SRGB8_ALPHA8 && format!=GL_RGB16F && format!=GL_RGBA16F && format!=GL_RGBA32F
            && format!=GL_RG16F && format!=GL_RG32F))
            return finish(SkyTextureCheck::Unsupported,"format");
        if(format==GL_SRGB8_ALPHA8)
        {
            // Fail closed if the optional decode-state query is unavailable;
            // SKIP_DECODE cannot be represented by an sRGB native SRV.
            const auto decode=integer(0x8A48 /* TEXTURE_SRGB_DECODE_EXT */);
            if(glGetError()!=GL_NO_ERROR || decode!=0x8A49 /* DECODE_EXT */)
                return finish(SkyTextureCheck::Unsupported,"srgb-decode");
        }
        if(level==base)
        {
            firstFormat=format;
            GLint naturalLast=0;
            for(GLint mipExtent=w>h?w:h; mipExtent>1; mipExtent/=2) ++naturalLast;
            result.lastMip=mip ? static_cast<std::uint32_t>(last-base<naturalLast ? last-base : naturalLast) : 0u;
        }
        else if(format!=firstFormat || w!=expectedW || h!=expectedH) return finish(SkyTextureCheck::InvalidData,"mip-chain");
        // RGB16F signed glow noise and RG floating BRDF textures use GL's
        // defined RGBA float expansion: missing channels=0, A=1, with no
        // color-space conversion. Budget the expanded four float lanes.
        const bool hdr=format==GL_RGB16F || format==GL_RGBA16F || format==GL_RGBA32F || format==GL_RG16F || format==GL_RG32F;
        result.format=hdr ? SkyTextureFormat::LinearRGBA32F : format==GL_SRGB8_ALPHA8 ? SkyTextureFormat::SRGBA8 : SkyTextureFormat::LinearRGBA8;
        const std::uint64_t bytes=std::uint64_t(w)*h*(hdr?16:4);
        if(bytes>SkyTextureSnapshot::maxBytes-total) return finish(SkyTextureCheck::Limit,"byte-limit");
        if(bytes>byteBudget-total) return finish(SkyTextureCheck::Limit,"aggregate-byte-limit");
        total+=bytes;
        SkyTextureMip pixels; pixels.width=w; pixels.height=h; pixels.bytes.resize(static_cast<std::size_t>(bytes));
        // RGB/RGB8 expand through GL's RGBA readback with alpha=1. RGB bytes
        // retain their linear encoding; no synthetic mip levels are created.
        api.glGetTextureImage(texture,level,GL_RGBA,hdr?GL_FLOAT:GL_UNSIGNED_BYTE,
            static_cast<GLsizei>(bytes),pixels.bytes.data());
        if(glGetError()!=GL_NO_ERROR) return finish(SkyTextureCheck::InvalidData,"readback-error");
        result.mips.push_back(std::move(pixels));
        if(!mip || (w==1 && h==1)) break;
        expectedW=w>1?w/2:1; expectedH=h>1?h/2:1;
    }
    result.revision=skyTextureContentRevision(result);
    const auto check=result.validate();
    if(check==SkyTextureCheck::Ready)
    {
        output=std::move(result);
        if(representedSwizzle) *representedSwizzle=effectiveSwizzle;
    }
    return finish(check,check==SkyTextureCheck::Ready ? "ready" : "content-validation");
}

template<class Api>
SkyTextureCheck captureCachedSkyTexture2D(GlSkyTextureFaceCache* cache,Api& api,
    GLuint texture,GLuint sampler,bool hasAnisotropy,SkyTextureRole role,std::uint64_t identity,
    SkyTextureSnapshot& output,std::string* diagnostic=nullptr,
    std::array<GLint,4>* representedSwizzle=nullptr,
    std::uint64_t perOwnerByteBudget=SkyTextureSnapshot::maxBytes,
    std::uint64_t faceRemainingByteBudget=SkyTextureSnapshot::maxBytes,
    std::uint64_t* outNewlyReadBytes=nullptr)
{
    if(outNewlyReadBytes) *outNewlyReadBytes=0;
    if(!cache)
    {
        const auto check=captureSkyTexture2D(api,texture,sampler,hasAnisotropy,role,identity,
            output,diagnostic,representedSwizzle,(std::min)(perOwnerByteBudget,faceRemainingByteBudget));
        if(check==SkyTextureCheck::Ready && outNewlyReadBytes)
            *outNewlyReadBytes=skyTextureMipBytes(output);
        return check;
    }
    if(auto* entry=cache->find(texture))
    {
        if(texture && identity && !sampler && api.glGetTextureImage &&
            api.glGetTextureParameteriv && api.glGetTextureParameterfv &&
            api.glGetTextureLevelParameteriv && api.glBindBuffer)
        {
            auto integer=[&](GLenum name){ GLint v=0; api.glGetTextureParameteriv(texture,name,&v); return v; };
            auto real=[&](GLenum name){ GLfloat v=0; api.glGetTextureParameterfv(texture,name,&v); return v; };
            const auto minFilter=integer(GL_TEXTURE_MIN_FILTER),magFilter=integer(GL_TEXTURE_MAG_FILTER);
            const auto wrapS=integer(GL_TEXTURE_WRAP_S),wrapT=integer(GL_TEXTURE_WRAP_T);
            const auto base=integer(GL_TEXTURE_BASE_LEVEL),last=integer(GL_TEXTURE_MAX_LEVEL);
            const bool point=minFilter==GL_NEAREST && magFilter==GL_NEAREST;
            const bool linear=minFilter==GL_LINEAR && magFilter==GL_LINEAR;
            const bool nearestMip=minFilter==0x2702 && magFilter==GL_LINEAR;
            const bool mip=(minFilter==GL_LINEAR_MIPMAP_LINEAR && magFilter==GL_LINEAR) || nearestMip;
            const auto wrapOK=[](GLint v){ return v==GL_REPEAT || v==GL_CLAMP_TO_EDGE || v==GL_MIRRORED_REPEAT; };
            const auto compare=integer(GL_TEXTURE_COMPARE_MODE);
            const auto r=integer(GL_TEXTURE_SWIZZLE_R),g=integer(GL_TEXTURE_SWIZZLE_G);
            const auto b=integer(GL_TEXTURE_SWIZZLE_B),a=integer(GL_TEXTURE_SWIZZLE_A);
            const auto bias=real(GL_TEXTURE_LOD_BIAS),minLod=real(GL_TEXTURE_MIN_LOD),maxLod=real(GL_TEXTURE_MAX_LOD);
            const auto aniso=hasAnisotropy ? real(0x84FE) : 1.f;
            const bool defaultSwizzle=r==GL_RED && g==GL_GREEN && b==GL_BLUE && a==GL_ALPHA;
            const auto representable=[](GLint component){
                return component==GL_RED || component==GL_GREEN || component==GL_BLUE
                    || component==GL_ALPHA || component==GL_ZERO || component==GL_ONE;
            };
            if(glGetError()==GL_NO_ERROR && (point || linear || mip) && wrapOK(wrapS) && wrapOK(wrapT) &&
                base>=0 && base<=13 && last>=base && compare==GL_NONE &&
                (defaultSwizzle || (representedSwizzle && representable(r) && representable(g) && representable(b) && representable(a))) &&
                bias==0.f && minLod<=0.f && maxLod>=13.f && aniso==1.f)
            {
                auto levelParam=[&](GLenum name){ GLint v=0; api.glGetTextureLevelParameteriv(texture,base,name,&v); return v; };
                const auto w0=levelParam(GL_TEXTURE_WIDTH),h0=levelParam(GL_TEXTURE_HEIGHT);
                const auto fmt0=levelParam(GL_TEXTURE_INTERNAL_FORMAT),comp0=levelParam(GL_TEXTURE_COMPRESSED);
                GLint srgbDecode=0;
                if(fmt0==GL_SRGB8_ALPHA8) srgbDecode=integer(0x8A48);
                const bool representedChannels=(fmt0==GL_R8 || fmt0==GL_RG8) && representedSwizzle;
                const bool needsRepresentedSwizzle=(fmt0==GL_R8 || fmt0==GL_RG8);
                if(glGetError()==GL_NO_ERROR && !comp0 && (!needsRepresentedSwizzle || representedChannels) &&
                    base==entry->base && w0==entry->width0 && h0==entry->height0 &&
                    fmt0==entry->internalFormat0 && srgbDecode==entry->srgbDecode)
                {
                    GLint naturalLast=0;
                    for(GLint mipExtent=w0>h0?w0:h0; mipExtent>1; mipExtent/=2) ++naturalLast;
                    const std::size_t expectedLevels=mip ?
                        static_cast<std::size_t>((last-base<naturalLast ? last-base : naturalLast)+1) : 1u;
                    if(expectedLevels==entry->snapshot.mips.size())
                    {
                        if(entry->totalBytes>perOwnerByteBudget ||
                            (!entry->chargedOnFace && entry->totalBytes>faceRemainingByteBudget))
                        {
                            output={};
                            if(diagnostic)
                            {
                                std::ostringstream details;
                                details<<"reason=aggregate-byte-limit texture="<<texture<<" sampler="<<sampler;
                                *diagnostic=details.str();
                            }
                            return SkyTextureCheck::Limit;
                        }
                        if(entry->snapshot.resource==identity && entry->snapshot.role==role &&
                            entry->minFilter==minFilter && entry->magFilter==magFilter &&
                            entry->wrapS==wrapS && entry->wrapT==wrapT)
                        {
                            output=entry->snapshot;
                        }
                        else
                        {
                            output=entry->snapshot;
                            output.resource=identity;
                            output.role=role;
                            output.u=wrapS==GL_REPEAT?SkyTextureWrap::Repeat:
                                wrapS==GL_MIRRORED_REPEAT?SkyTextureWrap::Mirror:SkyTextureWrap::Clamp;
                            output.v=wrapT==GL_REPEAT?SkyTextureWrap::Repeat:
                                wrapT==GL_MIRRORED_REPEAT?SkyTextureWrap::Mirror:SkyTextureWrap::Clamp;
                            output.filter=point ? SkyTextureFilter::Point :
                                nearestMip ? SkyTextureFilter::NearestMipLinear :
                                mip ? SkyTextureFilter::Trilinear : SkyTextureFilter::Linear;
                            if(mip && last-base<naturalLast)
                                output.lastMip=static_cast<std::uint32_t>(last-base);
                            else if(!mip)
                                output.lastMip=0u;
                            else
                                output.lastMip=static_cast<std::uint32_t>(naturalLast);
                            output.revision=skyTextureContentRevision(output);
                        }
                        if(representedSwizzle) *representedSwizzle={{r,g,b,a}};
                        if(outNewlyReadBytes) *outNewlyReadBytes=entry->chargedOnFace ? 0u : entry->totalBytes;
                        if(diagnostic) *diagnostic="reason=ready texture="+std::to_string(texture)+" sampler=0";
                        cache->recordHit();
                        return SkyTextureCheck::Ready;
                    }
                }
            }
        }
    }
    const auto check=captureSkyTexture2D(api,texture,sampler,hasAnisotropy,role,identity,
        output,diagnostic,representedSwizzle,(std::min)(perOwnerByteBudget,faceRemainingByteBudget));
    if(check!=SkyTextureCheck::Ready) return check;
    shareSkyTextureMips(output);
    const std::uint64_t totalBytes=skyTextureMipBytes(output);
    if(outNewlyReadBytes) *outNewlyReadBytes=totalBytes;
    auto integer=[&](GLenum name){ GLint v=0; api.glGetTextureParameteriv(texture,name,&v); return v; };
    const auto base=integer(GL_TEXTURE_BASE_LEVEL);
    auto levelParam=[&](GLenum name){ GLint v=0; api.glGetTextureLevelParameteriv(texture,base,name,&v); return v; };
    const auto fmt0=levelParam(GL_TEXTURE_INTERNAL_FORMAT);
    GlSkyTextureFaceCache::Entry fresh;
    fresh.texture=texture;
    fresh.base=base;
    fresh.width0=levelParam(GL_TEXTURE_WIDTH);
    fresh.height0=levelParam(GL_TEXTURE_HEIGHT);
    fresh.internalFormat0=fmt0;
    fresh.srgbDecode=fmt0==GL_SRGB8_ALPHA8 ? integer(0x8A48) : 0;
    fresh.minFilter=integer(GL_TEXTURE_MIN_FILTER);
    fresh.magFilter=integer(GL_TEXTURE_MAG_FILTER);
    fresh.wrapS=integer(GL_TEXTURE_WRAP_S);
    fresh.wrapT=integer(GL_TEXTURE_WRAP_T);
    (void)glGetError();
    fresh.snapshot=output;
    fresh.totalBytes=totalBytes;
    fresh.chargedOnFace=false;
    cache->store(texture,std::move(fresh));
    cache->recordMiss();
    return SkyTextureCheck::Ready;
}
}
