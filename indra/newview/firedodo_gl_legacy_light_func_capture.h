// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_sky_texture.h"

namespace firedodo_native
{
// Stock lightFunc is R16F with MIN_NEAREST/MAG_LINEAR. Its specialized
// consumer owns that mixed sampler; RGBA32F preserves GL's expanded values.
inline bool captureLegacyLightFunc(GLuint texture,SkyTextureSnapshot& output)
{
    output={};
    if(!texture || !glGetTextureImage || !glGetTextureParameteriv ||
       !glGetTextureLevelParameteriv || !glGetTextureParameterfv || !glBindBuffer) return false;
    const auto integer=[&](GLenum name) { GLint value=0; glGetTextureParameteriv(texture,name,&value); return value; };
    const auto real=[&](GLenum name) { GLfloat value=0; glGetTextureParameterfv(texture,name,&value); return value; };
    const auto level=[&](GLenum name) { GLint value=0; glGetTextureLevelParameteriv(texture,0,name,&value); return value; };
    const GLint width=level(GL_TEXTURE_WIDTH),height=level(GL_TEXTURE_HEIGHT);
    const GLint format=level(GL_TEXTURE_INTERNAL_FORMAT);
    const bool supported=width>0 && height>0 && width<=1024 && height<=1024 &&
        (format==GL_R16F || format==GL_R32F) && !level(GL_TEXTURE_COMPRESSED) &&
        integer(GL_TEXTURE_MIN_FILTER)==GL_NEAREST && integer(GL_TEXTURE_MAG_FILTER)==GL_LINEAR &&
        integer(GL_TEXTURE_WRAP_S)==GL_CLAMP_TO_EDGE && integer(GL_TEXTURE_WRAP_T)==GL_CLAMP_TO_EDGE &&
        integer(GL_TEXTURE_BASE_LEVEL)==0 && integer(GL_TEXTURE_COMPARE_MODE)==GL_NONE &&
        integer(GL_TEXTURE_SWIZZLE_R)==GL_RED && integer(GL_TEXTURE_MAX_LEVEL)>=0 &&
        real(GL_TEXTURE_LOD_BIAS)==0.f && real(GL_TEXTURE_MIN_LOD)<=0.f &&
        real(GL_TEXTURE_MAX_LOD)>=0.f &&
        (!gGLManager.mHasAnisotropic || real(0x84FE /* MAX_ANISOTROPY_EXT */)==1.f);
    if(glGetError()!=GL_NO_ERROR || !supported) return false;
    SkyTextureSnapshot result; result.resource=texture; result.revision=1;
    result.role=SkyTextureRole::Environment; result.format=SkyTextureFormat::LinearRGBA32F;
    result.filter=SkyTextureFilter::Point; result.lastMip=0;
    SkyTextureMip mip; mip.width=width; mip.height=height;
    mip.bytes.resize(std::size_t(width)*height*16);
    struct PackState
    {
        GLint buffer=0,values[8]{};
        const GLenum names[8]={GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,
            GL_PACK_SKIP_PIXELS,GL_PACK_SWAP_BYTES,GL_PACK_LSB_FIRST,GL_PACK_IMAGE_HEIGHT,GL_PACK_SKIP_IMAGES};
        PackState() {
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&buffer);
            for(unsigned i=0;i<8;++i) { glGetIntegerv(names[i],&values[i]); glPixelStorei(names[i],i==0?1:0); }
            glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        }
        ~PackState() {
            glBindBuffer(GL_PIXEL_PACK_BUFFER,buffer);
            for(unsigned i=0;i<8;++i) glPixelStorei(names[i],values[i]);
        }
    } pack;
    glGetTextureImage(texture,0,GL_RGBA,GL_FLOAT,static_cast<GLsizei>(mip.bytes.size()),mip.bytes.data());
    if(glGetError()!=GL_NO_ERROR) return false;
    result.mips.push_back(std::move(mip));
    result.revision=skyTextureContentRevision(result);
    if(result.validate()!=SkyTextureCheck::Ready) return false;
    output=std::move(result); return true;
}
}
