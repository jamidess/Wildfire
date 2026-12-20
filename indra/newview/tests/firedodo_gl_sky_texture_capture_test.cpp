// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

static void require(bool value,const char* message)
{
    if(!value) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}

// Keep the exact reported unsized internal format: a real driver is allowed
// to report GL_RGB/GL_RGBA even though its effective components are 8-bit.
struct TextureFixture
{
    GLint internalFormat=GL_RGB;
    GLint wrapS=GL_REPEAT,wrapT=GL_CLAMP_TO_EDGE;
    std::array<GLint,4> swizzle{{GL_RED,GL_GREEN,GL_BLUE,GL_ALPHA}};
    std::array<GLint,4> componentBits{{8,8,8,0}};
    std::vector<std::uint8_t> pixels{17,63,129,241,7,193};
    std::array<float,4> rgFloats{{.125f,.75f,.5f,.0625f}};
    std::array<float,8> rgbaFloats{{.125f,.75f,.5f,.25f,.0625f,.375f,.875f,1.f}};
    std::array<float,6> rgbFloats{{-.875f,.125f,.75f,.5f,-.0625f,-.375f}};
    bool mipmapped=false,liveBoundaryTexture=false;
    unsigned imageCalls=0;
    std::array<unsigned,6> imageCallsPerLevel{};
    GLint packBuffer=23;
    std::array<GLint,8> pack{{8,19,3,2,1,1,7,5}};
    static constexpr std::array<GLenum,8> packNames{{GL_PACK_ALIGNMENT,
        GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,GL_PACK_SKIP_PIXELS,
        GL_PACK_SWAP_BYTES,GL_PACK_LSB_FIRST,GL_PACK_IMAGE_HEIGHT,GL_PACK_SKIP_IMAGES}};
};
static TextureFixture* active=nullptr;

static GLenum mockGetError() { return GL_NO_ERROR; }
static void mockGetInteger(GLenum name,GLint* output)
{
    require(active!=nullptr,"active mock fixture");
    if(name==GL_PIXEL_PACK_BUFFER_BINDING) { *output=active->packBuffer; return; }
    for(std::size_t i=0;i<TextureFixture::packNames.size();++i)
        if(name==TextureFixture::packNames[i]) { *output=active->pack[i]; return; }
    require(false,"known pack-state query");
}
static void mockPixelStore(GLenum name,GLint value)
{
    for(std::size_t i=0;i<TextureFixture::packNames.size();++i)
        if(name==TextureFixture::packNames[i]) { active->pack[i]=value; return; }
    require(false,"known pack-state mutation");
}

// The helper's non-dependent GL entry points use the same controlled mock as
// its DSA Api. No driver context or viewer window is needed for this regression.
#define glGetError mockGetError
#define glGetIntegerv mockGetInteger
#define glPixelStorei mockPixelStore
#include "../firedodo_gl_sky_texture_capture.h"
#undef glGetError
#undef glGetIntegerv
#undef glPixelStorei

struct MockApi
{
    static void integer(GLuint texture,GLenum name,GLint* output)
    {
        require(texture==41,"query captured texture");
        switch(name)
        {
        case GL_TEXTURE_MIN_FILTER: *output=active->mipmapped?GL_LINEAR_MIPMAP_LINEAR:GL_LINEAR; break;
        case GL_TEXTURE_MAG_FILTER: *output=GL_LINEAR; break;
        case GL_TEXTURE_WRAP_S: *output=active->wrapS; break;
        case GL_TEXTURE_WRAP_T: *output=active->wrapT; break;
        case GL_TEXTURE_BASE_LEVEL: *output=0; break;
        case GL_TEXTURE_MAX_LEVEL: *output=active->liveBoundaryTexture?5:active->mipmapped?1:0; break;
        case GL_TEXTURE_COMPARE_MODE: *output=GL_NONE; break;
        case GL_TEXTURE_SWIZZLE_R: *output=active->swizzle[0]; break;
        case GL_TEXTURE_SWIZZLE_G: *output=active->swizzle[1]; break;
        case GL_TEXTURE_SWIZZLE_B: *output=active->swizzle[2]; break;
        case GL_TEXTURE_SWIZZLE_A: *output=active->swizzle[3]; break;
        default: require(false,"known texture integer query");
        }
    }
    static void real(GLuint texture,GLenum name,GLfloat* output)
    {
        require(texture==41,"query captured float state");
        switch(name)
        {
        case GL_TEXTURE_LOD_BIAS: *output=0.f; break;
        case GL_TEXTURE_MIN_LOD: *output=-1000.f; break;
        case GL_TEXTURE_MAX_LOD: *output=1000.f; break;
        case 0x84FE: *output=1.f; break;
        default: require(false,"known texture float query");
        }
    }
    static void level(GLuint texture,GLint mip,GLenum name,GLint* output)
    {
        require(texture==41 && (mip==0 || (active->liveBoundaryTexture?mip>=1 && mip<=5:active->mipmapped && mip==1)),
            "query original resident mip");
        switch(name)
        {
        case GL_TEXTURE_WIDTH: *output=active->liveBoundaryTexture?1024>>mip:mip==0?2:1; break;
        case GL_TEXTURE_HEIGHT: *output=active->liveBoundaryTexture?1024>>mip:1; break;
        case GL_TEXTURE_INTERNAL_FORMAT: *output=active->internalFormat; break;
        case GL_TEXTURE_COMPRESSED: *output=0; break;
        case GL_TEXTURE_RED_SIZE: *output=active->componentBits[0]; break;
        case GL_TEXTURE_GREEN_SIZE: *output=active->componentBits[1]; break;
        case GL_TEXTURE_BLUE_SIZE: *output=active->componentBits[2]; break;
        case GL_TEXTURE_ALPHA_SIZE: *output=active->componentBits[3]; break;
        case GL_TEXTURE_RED_TYPE: case GL_TEXTURE_GREEN_TYPE:
        case GL_TEXTURE_BLUE_TYPE: case GL_TEXTURE_ALPHA_TYPE:
            *output=GL_UNSIGNED_NORMALIZED; break;
        default: require(false,"known texture level query");
        }
    }
    static void bind(GLenum target,GLuint name)
    {
        require(target==GL_PIXEL_PACK_BUFFER,"only pixel-pack buffer binding changes");
        active->packBuffer=static_cast<GLint>(name);
    }
    static void image(GLuint texture,GLint mip,GLenum format,GLenum type,
        GLsizei bytes,void* output)
    {
        require(texture==41 && (mip==0 || (active->liveBoundaryTexture?mip>=1 && mip<=5:active->mipmapped && mip==1)),
            "read original texture at selected mip");
        const bool rgFloat=active->internalFormat==GL_RG16F || active->internalFormat==GL_RG32F;
        const bool rgbFloat=active->internalFormat==GL_RGB16F;
        const bool floatFormat=rgFloat || rgbFloat || active->internalFormat==GL_RGBA32F;
        const unsigned pixelCount=active->liveBoundaryTexture?(1024u>>mip)*(1024u>>mip):mip==0?2u:1u;
        require(format==GL_RGBA && type==static_cast<GLenum>(floatFormat?GL_FLOAT:GL_UNSIGNED_BYTE) &&
            bytes==static_cast<GLsizei>(pixelCount*(floatFormat?16u:4u)),
            "capture requests the source precision with tightly packed RGBA expansion");
        require(active->packBuffer==0 && active->pack[0]==1,
            "readback must unbind PBO and use byte alignment");
        for(std::size_t i=1;i<active->pack.size();++i)
            require(active->pack[i]==0,"readback neutralizes row offsets and byte transforms");
        ++active->imageCalls;
        ++active->imageCallsPerLevel[static_cast<std::size_t>(mip)];
        if(rgFloat)
        {
            const std::array<float,8> expanded{{active->rgFloats[0],active->rgFloats[1],0.f,1.f,
                active->rgFloats[2],active->rgFloats[3],0.f,1.f}};
            auto* floats=static_cast<float*>(output);
            for(unsigned pixel=0;pixel<pixelCount;++pixel)
                std::memcpy(floats+pixel*4,expanded.data()+(pixel%2)*4,4*sizeof(float));
            return;
        }
        if(floatFormat)
        {
            auto* floats=static_cast<float*>(output);
            for(unsigned pixel=0;pixel<pixelCount;++pixel)
                if(rgbFloat) {
                    std::memcpy(floats+pixel*4,active->rgbFloats.data()+(pixel%2)*3,3*sizeof(float));
                    floats[pixel*4+3]=1;
                } else std::memcpy(floats+pixel*4,active->rgbaFloats.data()+(pixel%2)*4,4*sizeof(float));
            return;
        }
        auto* rgba=static_cast<std::uint8_t*>(output);
        if(active->internalFormat==GL_R8 || active->internalFormat==GL_RG8)
        {
            const unsigned channels=active->internalFormat==GL_RG8?2u:1u;
            require(active->pixels.size()==2*channels,"owned luminance/alpha source channels");
            for(unsigned pixel=0;pixel<pixelCount;++pixel)
            {
                rgba[4*pixel]=active->pixels[channels*(pixel%2)];
                rgba[4*pixel+1]=channels==2?active->pixels[channels*(pixel%2)+1]:0;
                rgba[4*pixel+2]=0; rgba[4*pixel+3]=255;
            }
        }
        else if(active->internalFormat==GL_RGB || active->internalFormat==GL_RGB8)
        {
            require(active->pixels.size()==6,"RGB source texels");
            for(unsigned pixel=0;pixel<pixelCount;++pixel)
            {
                std::memcpy(rgba+4*pixel,active->pixels.data()+3*(pixel%2),3);
                rgba[4*pixel+3]=255; // GL's defined missing-alpha expansion.
            }
        }
        else
        {
            require(active->internalFormat==GL_RGBA || active->internalFormat==GL_RGBA8,
                "unsupported source must never reach readback");
            require(active->pixels.size()==8,"RGBA source texels");
            for(unsigned pixel=0;pixel<pixelCount;++pixel)
                std::memcpy(rgba+pixel*4,active->pixels.data()+4*(pixel%2),4);
        }
    }
    decltype(&integer) glGetTextureParameteriv=&integer;
    decltype(&real) glGetTextureParameterfv=&real;
    decltype(&level) glGetTextureLevelParameteriv=&level;
    decltype(&bind) glBindBuffer=&bind;
    decltype(&image) glGetTextureImage=&image;
};

int main()
{
    using namespace firedodo_native;
    TextureFixture fixture; active=&fixture;
    const auto initialPack=fixture.pack;
    MockApi api;
    SkyTextureSnapshot snapshot;
    std::string diagnostic;
    const auto capture=[&]() {
        const auto result=captureSkyTexture2D(api,41,0,true,SkyTextureRole::Environment,
            73,snapshot,&diagnostic);
        require(fixture.pack==initialPack && fixture.packBuffer==23,
            "capture restores all poisoned pack state on success and rejection");
        return result;
    };

    const std::vector<std::uint8_t> expanded{17,63,129,255,241,7,193,255};
    require(capture()==SkyTextureCheck::Ready,"unsized RGB with actual 8-bit components is accepted");
    require(snapshot.format==SkyTextureFormat::LinearRGBA8 && snapshot.resource==73
        && snapshot.mips.size()==1 && snapshot.mips[0].width==2 && snapshot.mips[0].height==1
        && snapshot.mips[0].bytes==expanded,"RGB readback preserves RGB and supplies alpha one");
    require(snapshot.revision==skyTextureContentRevision(snapshot),"revision hashes owned expanded bytes");
    const auto originalRevision=snapshot.revision;
    fixture.internalFormat=GL_RGB8;
    require(capture()==SkyTextureCheck::Ready && snapshot.revision==originalRevision,
        "unsized RGB and equivalent RGB8 have identical native content revisions");
    fixture.pixels[0]=99;
    require(snapshot.mips[0].bytes==expanded && snapshot.revision==originalRevision,
        "capture owns texels after source mutation");
    fixture.internalFormat=GL_RGB;
    require(capture()==SkyTextureCheck::Ready && snapshot.revision!=originalRevision
        && snapshot.mips[0].bytes[0]==99,"changed RGB content updates owned revision");

    fixture.internalFormat=GL_RGBA;
    fixture.componentBits={{8,8,8,8}};
    fixture.pixels={3,61,127,0,251,19,201,17};
    require(capture()==SkyTextureCheck::Ready && snapshot.format==SkyTextureFormat::LinearRGBA8
        && snapshot.mips[0].bytes==fixture.pixels,"unsized RGBA preserves both RGB and nonopaque alpha");
    const auto rgbaRevision=snapshot.revision;
    fixture.internalFormat=GL_RGBA8;
    require(capture()==SkyTextureCheck::Ready && snapshot.revision==rgbaRevision,
        "unsized RGBA and equivalent RGBA8 have identical native content revisions");
    fixture.pixels.clear();
    require(snapshot.mips[0].bytes[3]==0 && snapshot.mips[0].bytes[7]==17,
        "RGBA capture owns alpha after source storage disappears");

    fixture.internalFormat=GL_RG16F;
    require(capture()==SkyTextureCheck::Ready && snapshot.format==SkyTextureFormat::LinearRGBA32F,
        "RG16F BRDF LUT retains floating point precision");
    std::array<float,8> lut{};
    std::memcpy(lut.data(),snapshot.mips[0].bytes.data(),sizeof(lut));
    require(lut==std::array<float,8>{{.125f,.75f,0.f,1.f,.5f,.0625f,0.f,1.f}},
        "RG floating LUT uses defined B zero and alpha one expansion without sRGB conversion");
    const auto lutRevision=snapshot.revision;
    fixture.internalFormat=GL_RG32F;
    require(capture()==SkyTextureCheck::Ready && snapshot.revision==lutRevision,
        "RG32F with the same values retains the exact owned LUT revision");
    fixture.rgFloats[0]=.25f;
    require(lut[0]==.125f && capture()==SkyTextureCheck::Ready && snapshot.revision!=lutRevision,
        "BRDF LUT bytes remain owned and source changes refresh the revision");
    const auto repeatLutRevision=snapshot.revision;
    fixture.wrapS=fixture.wrapT=GL_MIRRORED_REPEAT;
    require(capture()==SkyTextureCheck::Ready && snapshot.u==SkyTextureWrap::Mirror &&
        snapshot.v==SkyTextureWrap::Mirror && snapshot.revision!=repeatLutRevision,
        "live BRDF LUT mirrored-repeat state is owned and changes sampler revision");
    std::memcpy(lut.data(),snapshot.mips[0].bytes.data(),sizeof(lut));
    require(lut[0]==.25f && lut[1]==.75f && lut[2]==0.f && lut[3]==1.f,
        "accepting mirrored wrap preserves exact floating LUT values");
    const auto mirrorReads=fixture.imageCalls;
    fixture.wrapS=GL_CLAMP;
    require(capture()==SkyTextureCheck::Unsupported && snapshot.mips.empty() &&
        fixture.imageCalls==mirrorReads && diagnostic.find("reason=wrap")!=std::string::npos,
        "unsupported legacy border clamp still rejects before readback");
    fixture.wrapS=GL_REPEAT; fixture.wrapT=GL_CLAMP_TO_EDGE;

    fixture.internalFormat=GL_RGB16F;
    require(capture()==SkyTextureCheck::Ready && snapshot.format==SkyTextureFormat::LinearRGBA32F &&
        snapshot.mips[0].bytes.size()==32,"RGB16F signed glow noise captures sixteen-byte expanded float pixels");
    std::array<float,8> rgbNoise{}; std::memcpy(rgbNoise.data(),snapshot.mips[0].bytes.data(),sizeof(rgbNoise));
    require(rgbNoise==std::array<float,8>{{-.875f,.125f,.75f,1,.5f,-.0625f,-.375f,1}},
        "RGB16F signed values remain unchanged and missing alpha expands to one");
    const auto noiseReads=fixture.imageCalls;
    require(captureSkyTexture2D(api,41,0,true,SkyTextureRole::Environment,74,snapshot,&diagnostic,nullptr,31)==SkyTextureCheck::Limit &&
        snapshot.mips.empty() && fixture.imageCalls==noiseReads && diagnostic.find("reason=aggregate-byte-limit")!=std::string::npos &&
        fixture.pack==initialPack && fixture.packBuffer==23,
        "RGB16F expanded byte budget rejects before readback and restores poisoned pack state");
    require(captureSkyTexture2D(api,41,0,true,SkyTextureRole::Environment,74,snapshot,&diagnostic,nullptr,32)==SkyTextureCheck::Ready,
        "RGB16F exact expanded byte budget is accepted");
    const auto noiseBytes=snapshot.mips[0].bytes;
    fixture.rgbFloats[0]=.25f;
    require(snapshot.mips[0].bytes==noiseBytes && capture()==SkyTextureCheck::Ready &&
        snapshot.mips[0].bytes!=noiseBytes,"RGB16F noise capture owns values and content revision after caller mutation");

    fixture.internalFormat=GL_RG8; fixture.pixels={17,63,129,241};
    fixture.swizzle={{GL_RED,GL_RED,GL_RED,GL_GREEN}};
    std::array<GLint,4> representedSwizzle{};
    require(captureSkyTexture2D(api,41,0,true,SkyTextureRole::Environment,41,
        snapshot,&diagnostic,&representedSwizzle)==SkyTextureCheck::Ready &&
        representedSwizzle==fixture.swizzle && snapshot.format==SkyTextureFormat::LinearRGBA8 &&
        snapshot.mips[0].bytes==std::vector<std::uint8_t>({17,63,0,255,129,241,0,255}),
        "PBR luminance-alpha RG8 preserves raw R/G expansion and separately owned RRR/G swizzle");
    const auto luminanceAlphaPixels=snapshot.mips[0].bytes;
    fixture.pixels[0]=99;
    const auto swizzleReads=fixture.imageCalls;
    require(capture()==SkyTextureCheck::Unsupported && fixture.imageCalls==swizzleReads &&
        diagnostic.find("reason=swizzle")!=std::string::npos &&
        luminanceAlphaPixels[0]==17 && fixture.pack==initialPack && fixture.packBuffer==23,
        "generic capture still rejects unowned swizzle and restores poisoned pack/PBO state");
    fixture.internalFormat=GL_R8; fixture.pixels={7,193};
    fixture.swizzle={{GL_RED,GL_RED,GL_RED,GL_ONE}};
    require(captureSkyTexture2D(api,41,0,true,SkyTextureRole::Environment,41,
        snapshot,&diagnostic,&representedSwizzle)==SkyTextureCheck::Ready &&
        representedSwizzle==fixture.swizzle &&
        snapshot.mips[0].bytes==std::vector<std::uint8_t>({7,0,0,255,193,0,0,255}),
        "PBR luminance R8 preserves raw expansion with separately represented RRR/one swizzle");
    fixture.swizzle={{GL_RED,GL_GREEN,GL_BLUE,GL_ALPHA}};
    const auto successfulReads=fixture.imageCalls;
    fixture.internalFormat=GL_RG8;
    require(capture()==SkyTextureCheck::Unsupported && snapshot.mips.empty()
        && fixture.imageCalls==successfulReads && diagnostic.find("reason=format")!=std::string::npos,
        "unknown effective format is rejected before readback and clears stale output");
    fixture.internalFormat=GL_RGB;
    fixture.componentBits={{16,16,16,0}};
    require(capture()==SkyTextureCheck::Unsupported && fixture.imageCalls==successfulReads
        && snapshot.mips.empty(),"unsized RGB with 16-bit storage is rejected without quantization");
    fixture.internalFormat=GL_RGBA;
    fixture.componentBits={{16,16,16,16}};
    require(capture()==SkyTextureCheck::Unsupported && fixture.imageCalls==successfulReads,
        "unsized RGBA with 16-bit storage is rejected without quantization");
    std::cout<<"[PASS] GL texture capture: RGB8/RGBA8, opt-in PBR R8/RG8 swizzle, RG16F/RG32F BRDF LUT, signed RGB16F noise/alpha-one float expansion, mirrored-repeat sampler, owned pixels/alpha/revision, rejection and pack restoration"<<std::endl;

    fixture.componentBits={{8,8,8,8}};
    fixture.pixels={3,61,127,0,251,19,201,17};
    const auto budgetCapture=[&](std::uint64_t budget) {
        const auto result=captureSkyTexture2D(api,41,0,true,SkyTextureRole::Environment,
            73,snapshot,&diagnostic,nullptr,budget);
        require(fixture.pack==initialPack && fixture.packBuffer==23,
            "budget success and rejection restore all poisoned pack/PBO state");
        return result;
    };
    for(const GLint format:{GL_RGBA8,GL_RGBA32F,GL_RG32F,GL_RGB16F})
    {
        fixture.internalFormat=format; fixture.mipmapped=false;
        const std::uint64_t baseBytes=format==GL_RGBA8?8u:32u;
        const std::uint64_t lastBytes=baseBytes/2,chainBytes=baseBytes+lastBytes;
        auto reads=fixture.imageCalls;
        require(budgetCapture(baseBytes)==SkyTextureCheck::Ready &&
            fixture.imageCalls==reads+1 && snapshot.mips.size()==1 &&
            snapshot.mips[0].bytes.size()==baseBytes,
            "exact byte budget admits one RGBA8/RGBA32F/expanded RG32F mip");
        reads=fixture.imageCalls;
        for(const std::uint64_t budget:{std::uint64_t(0),baseBytes-1})
        {
            const auto result=budgetCapture(budget);
            if(result!=SkyTextureCheck::Limit || fixture.imageCalls!=reads ||
                snapshot.resource || !snapshot.mips.empty())
                std::cerr<<"budget failure format="<<format<<" budget="<<budget
                    <<" reads="<<fixture.imageCalls-reads<<" resource="<<snapshot.resource<<" "<<diagnostic<<std::endl;
            require(result==SkyTextureCheck::Limit &&
                fixture.imageCalls==reads && snapshot.resource==0 &&
                snapshot.mips.empty() && diagnostic.find("reason=aggregate-byte-limit")!=std::string::npos,
                "undersized budget rejects before mip readback and clears prior publication");
        }

        fixture.mipmapped=true;
        reads=fixture.imageCalls;
        require(budgetCapture(chainBytes)==SkyTextureCheck::Ready &&
            fixture.imageCalls==reads+2 && snapshot.mips.size()==2 &&
            snapshot.mips[0].bytes.size()==baseBytes && snapshot.mips[1].bytes.size()==lastBytes &&
            snapshot.validate()==SkyTextureCheck::Ready &&
            snapshot.revision==skyTextureContentRevision(snapshot),
            "exact chain byte budget admits both original mip levels and owned revision");
        const auto priorLevels=fixture.imageCallsPerLevel;
        reads=fixture.imageCalls;
        const auto lateResult=budgetCapture(chainBytes-1);
        if(lateResult!=SkyTextureCheck::Limit || fixture.imageCalls!=reads+1 ||
            snapshot.resource || !snapshot.mips.empty())
            std::cerr<<"late budget failure format="<<format<<" budget="<<chainBytes-1
                <<" reads="<<fixture.imageCalls-reads<<" resource="<<snapshot.resource<<" "<<diagnostic<<std::endl;
        require(lateResult==SkyTextureCheck::Limit &&
            fixture.imageCalls==reads+1 && fixture.imageCallsPerLevel[0]==priorLevels[0]+1 &&
            fixture.imageCallsPerLevel[1]==priorLevels[1] &&
            snapshot.resource==0 && snapshot.mips.empty() &&
            diagnostic.find("reason=aggregate-byte-limit")!=std::string::npos,
            "late mip budget refuses rejected level before readback while earlier fitting mip remains unpublished");
    }
    std::cout<<"[PASS] GL texture byte budgets: exact RGBA8/RGBA32F/expanded RG32F/RGB16F base and mip-chain boundaries; zero/small/late refusal before rejected readback; atomic output and pack/PBO restoration"<<std::endl;
    // Replay only the incoming image from frame29767. Simulate prior aggregate
    // ownership with arithmetic; allocate 5.59MiB, never the scene's 1GiB data.
    fixture=TextureFixture(); fixture.internalFormat=GL_RGB8;
    fixture.mipmapped=fixture.liveBoundaryTexture=true;
    constexpr std::uint64_t liveOwned=1069738644ull,oldCap=1024ull*1024*1024,newCap=2ull*1024*1024*1024;
    constexpr std::uint64_t liveTextureBytes=5591040ull;
    require(budgetCapture(oldCap-liveOwned)==SkyTextureCheck::Limit && fixture.imageCalls==0 &&
        snapshot.resource==0 && snapshot.mips.empty() && diagnostic.find("reason=aggregate-byte-limit")!=std::string::npos,
        "old remaining scene bytes reject the reported 1024 RGB8 base mip before any GL image read");
    require(budgetCapture(newCap-liveOwned)==SkyTextureCheck::Ready && fixture.imageCalls==6 &&
        snapshot.format==SkyTextureFormat::LinearRGBA8 && snapshot.lastMip==5u && snapshot.mips.size()==6,
        "new bounded scene remainder admits all six original RGB8 UNORM mips without precision or format change");
    std::uint64_t liveBytes=0;
    for(std::size_t level=0;level<snapshot.mips.size();++level)
    {
        const auto& mip=snapshot.mips[level]; liveBytes+=mip.bytes.size();
        const auto extent=1024u>>static_cast<unsigned>(level);
        require(mip.width==extent && mip.height==extent && mip.bytes.size()==std::uint64_t(extent)*extent*4 &&
            mip.bytes[0]==17 && mip.bytes[1]==63 && mip.bytes[2]==129 && mip.bytes[3]==255 &&
            mip.bytes[4]==241 && mip.bytes[5]==7 && mip.bytes[6]==193 && mip.bytes[7]==255,
            "reported RGB8 chain retains exact authored RGB and GL alpha-one expansion at each original level");
    }
    require(liveBytes==liveTextureBytes && snapshot.validate()==SkyTextureCheck::Ready &&
        snapshot.revision==skyTextureContentRevision(snapshot),"reported 5591040-byte chain independently matches owned validation/revision");
    auto reads=fixture.imageCalls;
    require(budgetCapture(liveTextureBytes)==SkyTextureCheck::Ready && fixture.imageCalls==reads+6,
        "reported incoming texture exact remaining-byte budget admits six mips");
    reads=fixture.imageCalls; const auto levelReads=fixture.imageCallsPerLevel;
    require(budgetCapture(liveTextureBytes-1)==SkyTextureCheck::Limit && fixture.imageCalls==reads+5 &&
        fixture.imageCallsPerLevel[5]==levelReads[5] && snapshot.resource==0 && snapshot.mips.empty(),
        "one byte short refuses last mip before its GL image read and atomically clears earlier unpublished mips");
    std::cout<<"[PASS] Logged legacy frame29767 memory gate: 1069738644 owned bytes, six RGB8 1024..32 mips/5591040 bytes, old-cap refusal before readback, bounded 2GiB remainder, exact/one-byte-short budgets and unchanged UNORM pixels"<<std::endl;
    return 0;
}
