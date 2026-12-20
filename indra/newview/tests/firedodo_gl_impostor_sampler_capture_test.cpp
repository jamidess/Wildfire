// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <array>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace sampler_capture_test
{
unsigned checks=0;
void check(bool accepted,const char* message)
{
    ++checks;
    if(!accepted) throw std::runtime_error(message);
}
struct Mip { GLint width=0,height=0; std::vector<std::uint8_t> bytes; };
struct Fixture
{
    std::map<GLenum,GLint> texture,sampler;
    std::map<GLenum,GLfloat> textureReal,samplerReal;
    std::array<Mip,3> mips;
    GLint format=GL_RGBA8,compressed=0;
    GLint packBuffer=29;
    std::array<GLint,8> pack{{8,19,3,2,1,1,7,5}};
    inline static constexpr std::array<GLenum,8> packNames{{GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,
        GL_PACK_SKIP_PIXELS,GL_PACK_SWAP_BYTES,GL_PACK_LSB_FIRST,GL_PACK_IMAGE_HEIGHT,GL_PACK_SKIP_IMAGES}};
    GLenum error=GL_NO_ERROR,failedParameter=0;
    bool failLevel=false,failImage=false,changeSamplerOnImage=false;
    unsigned images=0,textureSamplingQueries=0,samplerQueries=0,packMutations=0;
    Fixture()
    {
        texture={{GL_TEXTURE_MIN_FILTER,GL_NEAREST_MIPMAP_NEAREST},{GL_TEXTURE_MAG_FILTER,GL_LINEAR},
            {GL_TEXTURE_WRAP_S,GL_CLAMP_TO_BORDER},{GL_TEXTURE_WRAP_T,GL_CLAMP_TO_BORDER},
            {GL_TEXTURE_BASE_LEVEL,0},{GL_TEXTURE_MAX_LEVEL,2},{GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE},
            {GL_TEXTURE_SWIZZLE_R,GL_RED},{GL_TEXTURE_SWIZZLE_G,GL_GREEN},{GL_TEXTURE_SWIZZLE_B,GL_BLUE},
            {GL_TEXTURE_SWIZZLE_A,GL_ALPHA},{0x8A48,0x8A4A}};
        sampler={{GL_TEXTURE_MIN_FILTER,GL_NEAREST},{GL_TEXTURE_MAG_FILTER,GL_NEAREST},
            {GL_TEXTURE_WRAP_S,GL_MIRRORED_REPEAT},{GL_TEXTURE_WRAP_T,GL_REPEAT},{GL_TEXTURE_COMPARE_MODE,GL_NONE},{0x8A48,0x8A49}};
        textureReal={{GL_TEXTURE_LOD_BIAS,2.f},{GL_TEXTURE_MIN_LOD,3.f},{GL_TEXTURE_MAX_LOD,4.f},{0x84FE,8.f}};
        samplerReal={{GL_TEXTURE_LOD_BIAS,0.f},{GL_TEXTURE_MIN_LOD,-1000.f},{GL_TEXTURE_MAX_LOD,1000.f},{0x84FE,1.f}};
        for(unsigned at=0;at<3;++at) {
            auto& mip=mips[at]; mip.width=static_cast<GLint>(4u>>at); mip.height=at?1:2;
            mip.bytes.resize(static_cast<std::size_t>(mip.width*mip.height)*4);
            for(std::size_t byte=0;byte<mip.bytes.size();++byte) mip.bytes[byte]=static_cast<std::uint8_t>((byte*17+at*43)%256);
        }
    }
};
Fixture* active=nullptr;
GLenum error()
{ const auto value=active->error; active->error=GL_NO_ERROR; return value; }
void integer(GLenum name,GLint* output)
{
    if(name==GL_PIXEL_PACK_BUFFER_BINDING) { *output=active->packBuffer; return; }
    for(std::size_t at=0;at<Fixture::packNames.size();++at) if(name==Fixture::packNames[at]) { *output=active->pack[at]; return; }
    throw std::runtime_error("unexpected nondependent pack query");
}
void pixelStore(GLenum name,GLint value)
{
    for(std::size_t at=0;at<Fixture::packNames.size();++at) if(name==Fixture::packNames[at]) {
        active->pack[at]=value; ++active->packMutations; return;
    }
    throw std::runtime_error("unexpected pack mutation");
}
}
// Only the old reader's nondependent GL pack/error calls are substituted.
// The new helper retains its actual Api.glGetError member and query routing.
#define glGetError sampler_capture_test::error
#define glGetIntegerv sampler_capture_test::integer
#define glPixelStorei sampler_capture_test::pixelStore
#include "../firedodo_gl_sky_texture_capture.h"
#undef glGetError
#undef glGetIntegerv
#undef glPixelStorei
#include "../firedodo_gl_impostor_sampler_capture.h"

namespace sampler_capture_test
{
using namespace firedodo_native;
struct Api
{
    static void textureInteger(GLuint image,GLenum name,GLint* output)
    {
        if(image!=41 || name==active->failedParameter || !active->texture.count(name)) {active->error=GL_INVALID_OPERATION; *output=0; return;}
        if(impostor_indexed_sampler_detail::samplingInteger(name)) ++active->textureSamplingQueries;
        *output=active->texture.at(name);
    }
    static void textureFloat(GLuint image,GLenum name,GLfloat* output)
    {
        if(image!=41 || name==active->failedParameter || !active->textureReal.count(name)) {active->error=GL_INVALID_OPERATION; *output=0; return;}
        ++active->textureSamplingQueries; *output=active->textureReal.at(name);
    }
    static void samplerInteger(GLuint sampler,GLenum name,GLint* output)
    {
        if(sampler!=71 || name==active->failedParameter || !active->sampler.count(name)) {active->error=GL_INVALID_OPERATION; *output=0; return;}
        ++active->samplerQueries; *output=active->sampler.at(name);
    }
    static void samplerFloat(GLuint sampler,GLenum name,GLfloat* output)
    {
        if(sampler!=71 || name==active->failedParameter || !active->samplerReal.count(name)) {active->error=GL_INVALID_OPERATION; *output=0; return;}
        ++active->samplerQueries; *output=active->samplerReal.at(name);
    }
    static void level(GLuint image,GLint mip,GLenum name,GLint* output)
    {
        if(image!=41 || mip<0 || mip>2 || active->failLevel) { active->error=GL_INVALID_OPERATION; *output=0; return; }
        const auto& selected=active->mips[static_cast<std::size_t>(mip)];
        if(name==GL_TEXTURE_WIDTH) *output=selected.width;
        else if(name==GL_TEXTURE_HEIGHT) *output=selected.height;
        else if(name==GL_TEXTURE_INTERNAL_FORMAT) *output=active->format;
        else if(name==GL_TEXTURE_COMPRESSED) *output=active->compressed;
        else if(name==GL_TEXTURE_RED_SIZE || name==GL_TEXTURE_GREEN_SIZE || name==GL_TEXTURE_BLUE_SIZE) *output=8;
        else if(name==GL_TEXTURE_ALPHA_SIZE) *output=active->format==GL_RGB?0:8;
        else throw std::runtime_error("unexpected image metadata query");
    }
    static void bind(GLenum target,GLuint buffer)
    {
        if(target!=GL_PIXEL_PACK_BUFFER) throw std::runtime_error("sampler capture changed non-pack binding");
        active->packBuffer=static_cast<GLint>(buffer); ++active->packMutations;
    }
    static void image(GLuint texture,GLint level,GLenum format,GLenum type,GLsizei size,void* output)
    {
        if(texture!=41 || level<0 || level>2 || format!=GL_RGBA || type!=GL_UNSIGNED_BYTE)
            throw std::runtime_error("unexpected pixel readback interpretation");
        const auto& bytes=active->mips[static_cast<std::size_t>(level)].bytes;
        if(static_cast<std::size_t>(size)!=bytes.size() || active->packBuffer || active->pack[0]!=1)
            throw std::runtime_error("wrong represented byte extent or pack state");
        for(std::size_t at=1;at<active->pack.size();++at) if(active->pack[at]) throw std::runtime_error("poisoned pack state reached image read");
        ++active->images;
        if(active->failImage) { active->error=GL_INVALID_OPERATION; return; }
        std::memcpy(output,bytes.data(),bytes.size());
        if(active->changeSamplerOnImage) active->sampler[GL_TEXTURE_WRAP_S]=GL_CLAMP_TO_EDGE;
    }
    decltype(&textureInteger) glGetTextureParameteriv=&textureInteger;
    decltype(&textureFloat) glGetTextureParameterfv=&textureFloat;
    decltype(&samplerInteger) glGetSamplerParameteriv=&samplerInteger;
    decltype(&samplerFloat) glGetSamplerParameterfv=&samplerFloat;
    decltype(&level) glGetTextureLevelParameteriv=&level;
    decltype(&image) glGetTextureImage=&image;
    decltype(&bind) glBindBuffer=&bind;
    decltype(&error) glGetError=&error;
};
void positive()
{
    Fixture data; active=&data; Api api; SkyTextureSnapshot snapshot; ImpostorIndexedTextureSampling sampling;
    std::string diagnostic; std::array<GLint,4> swizzle{};
    const auto pack=data.pack; const auto texture=data.texture; const auto sampler=data.sampler;
    check(queryImpostorIndexedTextureSampling(api,41,71,true,sampling,&diagnostic)&&sampling.totalBytes==32&&
        sampling.minFilter==GL_NEAREST&&sampling.baseLevel==0&&sampling.lastLevel==2&&sampling.lastMip==0&&
        sampling.mips.size()==1&&sampling.mips[0].level==0&&sampling.mips[0].width==4&&sampling.mips[0].height==2&&
        data.images==0&&data.packMutations==0&&data.textureSamplingQueries==0&&data.samplerQueries>0,
        "metadata preflight reads effective sampler but texture-owned mip range without images or GL mutations");
    check(captureImpostorIndexedTexture2D(api,41,71,true,SkyTextureRole::Environment,501,snapshot,&diagnostic,&swizzle,32)==SkyTextureCheck::Ready&&
        snapshot.resource==501&&snapshot.revision==skyTextureContentRevision(snapshot)&&snapshot.u==SkyTextureWrap::Mirror&&
        snapshot.v==SkyTextureWrap::Repeat&&snapshot.filter==SkyTextureFilter::Point&&snapshot.mips.size()==1&&
        snapshot.mips[0].bytes==data.mips[0].bytes&&swizzle==std::array<GLint,4>{{GL_RED,GL_GREEN,GL_BLUE,GL_ALPHA}}&&
        diagnostic.find("sampler=71")!=std::string::npos&&data.pack==pack&&data.packBuffer==29&&
        data.texture==texture&&data.sampler==sampler,
        "explicit nonzero sampler captures exact pixels and effective metadata while restoring pack and preserving every object");
    check(impostorIndexedTextureSamplingMatches(api,41,71,true,snapshot,&diagnostic),"same effective source interpretation matches immutable palette metadata");
    for(unsigned mutation=0;mutation<7;++mutation) {
        auto frozen=snapshot;
        switch(mutation) {
        case 0: frozen.format=SkyTextureFormat::SRGBA8; break;
        case 1: frozen.u=SkyTextureWrap::Clamp; break;
        case 2: frozen.v=SkyTextureWrap::Clamp; break;
        case 3: frozen.filter=SkyTextureFilter::Linear; break;
        case 4: frozen.lastMip=2; break;
        case 5: --frozen.mips[0].width; break;
        default: frozen.mips.push_back(frozen.mips[0]); break;
        }
        const auto reads=data.images;
        check(!impostorIndexedTextureSamplingMatches(api,41,71,true,frozen)&&data.images==reads,
            "immutable palette format, wrap, filter, mip range, extent and level count are all bound without pixel readback");
    }
    const auto oldRevision=snapshot.revision;
    data.sampler[GL_TEXTURE_WRAP_S]=GL_CLAMP_TO_EDGE;
    check(!impostorIndexedTextureSamplingMatches(api,41,71,true,snapshot,&diagnostic),"same sampler name with changed effective wrap cannot match source metadata");
    SkyTextureSnapshot changed;
    check(captureImpostorIndexedTexture2D(api,41,71,true,SkyTextureRole::Environment,501,changed)==SkyTextureCheck::Ready&&
        changed.revision!=oldRevision&&changed.mips[0].bytes==snapshot.mips[0].bytes,
        "same pixels and sampler object with changed interpretation produce a different content revision");
    data.sampler[GL_TEXTURE_WRAP_S]=GL_MIRRORED_REPEAT;
    data.mips[0].bytes[0]^=1;
    check(impostorIndexedTextureSamplingMatches(api,41,71,true,snapshot),"metadata match deliberately makes no image-content claim");
    check(captureImpostorIndexedTexture2D(api,41,71,true,SkyTextureRole::Environment,501,changed)==SkyTextureCheck::Ready&&
        changed.revision!=oldRevision&&changed.mips[0].bytes!=snapshot.mips[0].bytes,"fresh capture owns altered pixels and revision without mutating a prior packet");
    const auto reads=data.images;
    check(captureSkyTexture2D(api,41,71,true,SkyTextureRole::Environment,501,changed,&diagnostic)==SkyTextureCheck::Unsupported&&
        changed.mips.empty()&&data.images==reads&&diagnostic.find("reason=sampler-object")!=std::string::npos,
        "generic capture remains sampler-zero-only after explicit indexed support");
    for(const auto mode:std::array<std::array<GLint,2>,4>{{{{GL_NEAREST,GL_NEAREST}},{{GL_LINEAR,GL_LINEAR}},
        {{GL_LINEAR_MIPMAP_LINEAR,GL_LINEAR}},{{GL_NEAREST_MIPMAP_LINEAR,GL_LINEAR}}}}) {
        data.sampler[GL_TEXTURE_MIN_FILTER]=mode[0]; data.sampler[GL_TEXTURE_MAG_FILTER]=mode[1];
        check(queryImpostorIndexedTextureSampling(api,41,71,true,sampling)&&
            sampling.mips.size()==(mode[0]==GL_NEAREST||mode[0]==GL_LINEAR?1u:3u)&&
            sampling.totalBytes==(mode[0]==GL_NEAREST||mode[0]==GL_LINEAR?32u:44u),
            "all four established native filter modes determine exact sampled mip byte ownership");
        check(captureImpostorIndexedTexture2D(api,41,71,true,SkyTextureRole::Environment,501,changed,nullptr,nullptr,sampling.totalBytes)==SkyTextureCheck::Ready&&
            impostorIndexedTextureSamplingMatches(api,41,71,true,changed),"actual readback and immutable metadata agree for each representable filter mode");
    }
    data.texture[GL_TEXTURE_BASE_LEVEL]=1;
    check(queryImpostorIndexedTextureSampling(api,41,71,true,sampling)&&sampling.baseLevel==1&&sampling.lastMip==1&&
        sampling.totalBytes==12&&sampling.mips[0].level==1&&sampling.mips[0].width==2,
        "base/max remain texture-owned and sampled levels are rebased to native level zero");
    check(captureImpostorIndexedTexture2D(api,41,71,true,SkyTextureRole::Environment,501,changed)==SkyTextureCheck::Ready&&
        changed.mips.size()==2&&changed.mips[0].bytes==data.mips[1].bytes&&changed.lastMip==1u,
        "nonzero sampler does not override original base image or invent mip levels");
    data.texture[GL_TEXTURE_BASE_LEVEL]=0; data.format=GL_SRGB8_ALPHA8;
    check(captureImpostorIndexedTexture2D(api,41,71,true,SkyTextureRole::Environment,501,changed)==SkyTextureCheck::Ready&&
        changed.format==SkyTextureFormat::SRGBA8,"sampler DECODE overrides texture SKIP for actual sRGB storage");
    data.texture[0x8A48]=0x8A49; data.sampler[0x8A48]=0x8A4A;
    check(captureImpostorIndexedTexture2D(api,41,71,true,SkyTextureRole::Environment,501,changed)==SkyTextureCheck::Unsupported&&changed.mips.empty(),
        "sampler SKIP cannot hide behind texture DECODE state");
    data.format=GL_RGBA8;
    check(captureImpostorIndexedTexture2D(api,41,71,true,SkyTextureRole::Environment,501,changed)==SkyTextureCheck::Ready,
        "sRGB decode is irrelevant for linear storage");
    data.texture[GL_TEXTURE_MIN_FILTER]=GL_LINEAR; data.texture[GL_TEXTURE_MAG_FILTER]=GL_LINEAR;
    data.texture[GL_TEXTURE_WRAP_S]=GL_REPEAT; data.texture[GL_TEXTURE_WRAP_T]=GL_CLAMP_TO_EDGE; data.texture[GL_TEXTURE_COMPARE_MODE]=GL_NONE;
    data.textureReal=data.samplerReal;
    SkyTextureSnapshot zero,legacy;
    check(captureImpostorIndexedTexture2D(api,41,0,true,SkyTextureRole::Environment,601,zero)==SkyTextureCheck::Ready&&
        captureSkyTexture2D(api,41,0,true,SkyTextureRole::Environment,601,legacy)==SkyTextureCheck::Ready&&
        zero.revision==legacy.revision&&zero.mips[0].bytes==legacy.mips[0].bytes&&zero.u==legacy.u&&zero.v==legacy.v,
        "zero sampler delegates the original unchanged generic reader");
}
void rejected()
{
    for(unsigned mutation=0;mutation<26;++mutation) {
        Fixture data; active=&data; Api api; SkyTextureSnapshot output; output.resource=9;
        ImpostorIndexedTextureSampling sampling; sampling.totalBytes=99;
        switch(mutation) {
        case 0: data.sampler[GL_TEXTURE_MIN_FILTER]=GL_NEAREST_MIPMAP_NEAREST; break;
        case 1: data.sampler[GL_TEXTURE_MAG_FILTER]=GL_LINEAR; break;
        case 2: data.sampler[GL_TEXTURE_WRAP_S]=GL_CLAMP_TO_BORDER; break;
        case 3: data.sampler[GL_TEXTURE_WRAP_T]=GL_CLAMP; break;
        case 4: data.sampler[GL_TEXTURE_COMPARE_MODE]=GL_COMPARE_REF_TO_TEXTURE; break;
        case 5: data.samplerReal[GL_TEXTURE_LOD_BIAS]=.25f; break;
        case 6: data.samplerReal[GL_TEXTURE_MIN_LOD]=1.f; break;
        case 7: data.samplerReal[GL_TEXTURE_MAX_LOD]=12.f; break;
        case 8: data.samplerReal[0x84FE]=2.f; break;
        case 9: data.samplerReal[GL_TEXTURE_LOD_BIAS]=(std::numeric_limits<float>::quiet_NaN)(); break;
        case 10: data.samplerReal[GL_TEXTURE_MIN_LOD]=-(std::numeric_limits<float>::infinity)(); break;
        case 11: data.samplerReal[GL_TEXTURE_MAX_LOD]=(std::numeric_limits<float>::infinity)(); break;
        case 12: data.samplerReal[0x84FE]=(std::numeric_limits<float>::quiet_NaN)(); break;
        case 13: data.texture[GL_TEXTURE_BASE_LEVEL]=-1; break;
        case 14: data.texture[GL_TEXTURE_BASE_LEVEL]=14; break;
        case 15: data.texture[GL_TEXTURE_BASE_LEVEL]=1; data.texture[GL_TEXTURE_MAX_LEVEL]=0; break;
        case 16: data.texture[GL_TEXTURE_SWIZZLE_A]=GL_RED; break;
        case 17: data.compressed=1; break;
        case 18: data.format=GL_DEPTH_COMPONENT24; break;
        case 19: data.failedParameter=GL_TEXTURE_WRAP_S; break;
        case 20: data.failLevel=true; break;
        case 21: data.mips[0].width=8193; break;
        case 22: data.sampler[GL_TEXTURE_MIN_FILTER]=GL_LINEAR_MIPMAP_LINEAR; data.sampler[GL_TEXTURE_MAG_FILTER]=GL_LINEAR; data.mips[1].width=3; break;
        case 23: api.glGetSamplerParameteriv=nullptr; break;
        case 24: api.glGetSamplerParameterfv=nullptr; break;
        default: api.glGetTextureLevelParameteriv=nullptr; break;
        }
        const auto pack=data.pack;
        check(!queryImpostorIndexedTextureSampling(api,41,71,true,sampling)&&sampling.totalBytes==0&&sampling.mips.empty(),
            "unsupported effective or texture-owned metadata atomically clears preflight output");
        check(captureImpostorIndexedTexture2D(api,41,71,true,SkyTextureRole::Environment,501,output)==SkyTextureCheck::Unsupported&&
            !output.resource&&output.mips.empty()&&data.images==0&&data.packMutations==0&&data.pack==pack&&data.packBuffer==29,
            "unsupported sampler/state/query rejects before image readback without GL object or pack mutation");
    }
    Fixture data; active=&data; Api api; SkyTextureSnapshot output; std::string diagnostic;
    const auto pack=data.pack;
    for(std::uint64_t budget:{0ull,1ull,31ull}) {
        output.resource=9;
        check(captureImpostorIndexedTexture2D(api,41,71,true,SkyTextureRole::Environment,501,output,&diagnostic,nullptr,budget)==SkyTextureCheck::Limit&&
            !output.resource&&output.mips.empty()&&data.images==0&&data.packMutations==0,
            "whole-image preflight budget rejects before any image allocation or pack change");
    }
    check(captureImpostorIndexedTexture2D(api,41,72,true,SkyTextureRole::Environment,501,output)==SkyTextureCheck::Unsupported&&data.images==0,
        "stale or unowned sampler query errors cannot fall back to texture state");
    data.failImage=true;
    check(captureImpostorIndexedTexture2D(api,41,71,true,SkyTextureRole::Environment,501,output)==SkyTextureCheck::InvalidData&&
        output.mips.empty()&&data.pack==pack&&data.packBuffer==29,"image readback failure clears ownership and restores all poisoned pack state");
    data.failImage=false;
    check(captureImpostorIndexedTexture2D(api,41,71,true,SkyTextureRole::Environment,501,output)==SkyTextureCheck::Ready,
        "a corrected actual sampler capture retries without a stale rejection cache");
    data.sampler[GL_TEXTURE_MIN_FILTER]=GL_LINEAR; data.sampler[GL_TEXTURE_MAG_FILTER]=GL_LINEAR;
    check(!impostorIndexedTextureSamplingMatches(api,41,71,true,output),"same-name filter mutation invalidates the immutable source metadata match");
}
}
int main()
{
    try {
        sampler_capture_test::positive(); sampler_capture_test::rejected();
        std::cout<<"PASS: indexed sampler capture CPU="<<sampler_capture_test::checks<<" GLContexts=0 devices=0\n";
        return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n'; return 1; }
}
