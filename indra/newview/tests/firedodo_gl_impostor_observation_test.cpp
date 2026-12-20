// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_gl_impostor_observation.h"

#include <algorithm>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace gl_impostor_observation_test
{
using namespace firedodo_native;
static unsigned checks=0;
static void require(bool value,const char* reason) { ++checks; if(!value) throw std::runtime_error(reason); }

struct Mock
{
    struct Texture {
        std::uint32_t name=0;
        int width=3,height=2,layers=1,format=0x8058,compressed=0;
        std::array<int,4> bits{{8,8,8,8}},types{{0x8c17,0x8c17,0x8c17,0x8c17}};
        int depthBits=24,depthType=0x8c17;
        std::vector<float> values;
    };
    const Extent extent{3,2};
    const std::array<std::uint32_t,3> colors{{101,102,103}};
    std::array<Texture,4> textures;
    const std::array<int,8> originalPack{{8,17,2,3,23,4,1,1}};
    std::array<int,8> pack=originalPack;
    int pbo=37;
    // These unrelated bindings have no mutating entry point in the observer.
    const unsigned framebuffer=41,activeTexture=7,boundTexture=43;
    unsigned levelQueries=0,packQueries=0,mutations=0,reads=0;
    unsigned failLevel=0,failPack=0,failMutation=0,failRead=0;
    std::uint32_t error=0;
    std::vector<std::uint32_t> readNames;

    std::function<void(std::uint32_t,int,std::uint32_t,int*)> glGetTextureLevelParameteriv;
    std::function<void(std::uint32_t,int,std::uint32_t,std::uint32_t,int,void*)> glGetTextureImage;
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(std::uint32_t,std::uint32_t)> glBindBuffer;
    std::function<void(std::uint32_t,int)> glPixelStorei;
    std::function<std::uint32_t()> glGetError;

    Mock() {
        for(std::size_t plane=0;plane<textures.size();++plane) {
            auto& texture=textures[plane]; texture.name=static_cast<std::uint32_t>(101+plane);
            if(plane==2) { texture.format=0x805b; texture.bits={{16,16,16,16}}; }
            if(plane==3) texture.format=0x81a6;
            texture.values.resize(plane==3?6:24);
            for(std::size_t at=0;at<texture.values.size();++at)
                texture.values[at]=static_cast<float>((plane+1)*100+at+1)/1000.f;
        }
        glGetError=[this]() { const auto result=error; error=0; return result; };
        glGetTextureLevelParameteriv=[this](std::uint32_t texture,int level,std::uint32_t name,int* output) {
            ++levelQueries; require(level==0&&output,"DSA queries select original level0 and caller scratch");
            auto* selected=find(texture); require(selected!=nullptr,"DSA metadata queries actual supplied source names");
            switch(name) {
            case 0x1000: *output=selected->width; break;
            case 0x1001: *output=selected->height; break;
            case 0x8071: *output=selected->layers; break;
            case 0x1003: *output=selected->format; break;
            case 0x86a1: *output=selected->compressed; break;
            case 0x884a: *output=selected->depthBits; break;
            case 0x8c16: *output=selected->depthType; break;
            default:
                if(name>=0x805c && name<=0x805f) *output=selected->bits[name-0x805c];
                else if(name>=0x8c10 && name<=0x8c13) *output=selected->types[name-0x8c10];
                else throw std::runtime_error("unexpected level-query enum");
            }
            if(failLevel==levelQueries) setError();
        };
        glGetIntegerv=[this](std::uint32_t name,int* output) {
            ++packQueries; require(output!=nullptr,"pack query owns its output scratch");
            if(name==0x88ed) *output=pbo;
            else {
                const auto at=packIndex(name); require(at<pack.size(),"only documented pack-state queries are used");
                *output=pack[at];
            }
            if(failPack==packQueries) setError();
        };
        glBindBuffer=[this](std::uint32_t target,std::uint32_t name) {
            require(target==0x88eb,"observer changes only the pixel-pack buffer binding");
            ++mutations; pbo=static_cast<int>(name); if(failMutation==mutations) setError();
        };
        glPixelStorei=[this](std::uint32_t name,int value) {
            const auto at=packIndex(name); require(at<pack.size(),"observer changes only the complete pack-state set");
            ++mutations; pack[at]=value; if(failMutation==mutations) setError();
        };
        glGetTextureImage=[this](std::uint32_t texture,int level,std::uint32_t format,std::uint32_t type,int bytes,void* destination) {
            ++reads; readNames.push_back(texture);
            const auto* selected=find(texture); require(selected&&level==0&&destination,"DSA image read uses supplied level0 source names");
            require(type==0x1406 && format==(texture==104?0x1902u:0x1908u),"original UNORM colors/D24 expand independently to float observations");
            require(bytes==static_cast<int>(selected->values.size()*sizeof(float)),"bounded read buffer is exactly one canonical plane");
            require(pbo==0&&pack==std::array<int,8>{{1,0,0,0,0,0,0,0}},
                "all eight hostile pack fields and the live PBO are normalized before every DSA read");
            std::copy(selected->values.begin(),selected->values.end(),static_cast<float*>(destination));
            if(failRead==reads) setError();
        };
    }
    Mock(const Mock&)=delete;
    Mock& operator=(const Mock&)=delete;
    Texture* find(std::uint32_t name) {
        const auto found=std::find_if(textures.begin(),textures.end(),[&](const Texture& value){return value.name==name;});
        return found==textures.end()?nullptr:&*found;
    }
    static std::size_t packIndex(std::uint32_t name) {
        const auto& names=impostor_observation_detail::packNames;
        return static_cast<std::size_t>(std::find(names.begin(),names.end(),name)-names.begin());
    }
    void setError() { if(!error) error=0x0502; }
    void restored() const {
        require(pbo==37&&pack==originalPack,"success and every mutated failure restore all original pack fields and PBO");
        require(framebuffer==41&&activeTexture==7&&boundTexture==43,"DSA observation leaves framebuffer, active unit and texture bindings untouched");
        require(error==0,"reported setup/read/restore failures consume their GL errors");
    }
};

static ImpostorObservationPixels sentinel() {
    ImpostorObservationPixels output; output.extent={1,1}; output.depth={.5f};
    for(auto& plane:output.colors) plane={.1f,.2f,.3f,1.f}; return output;
}
static void empty(const ImpostorObservationPixels& output) {
    require(!output.extent.width&&!output.extent.height&&output.depth.empty(),"failure publishes no stale extent/depth");
    for(const auto& plane:output.colors) require(plane.empty(),"failure publishes none of the partial observed color planes");
}
static void rejected(Mock& api,const char* expected,bool mutated=false) {
    auto output=sentinel(); std::string diagnostic="stale";
    require(!captureImpostorObservation(api,api.colors,104,api.extent,output,diagnostic),"injected GL/storage failure refuses observation");
    require(diagnostic.find(expected)!=std::string::npos,"failure reports its exact observation stage"); empty(output);
    if(mutated) { require(api.mutations==18,"mutated failure restores the entire pack state, not only fields reached before failure"); api.restored(); }
    else require(api.mutations==0&&api.reads==0,"identity/layout/query refusal precedes any pack mutation or pixel reads");
}

static void positive() {
    Mock api; auto output=sentinel(); std::string diagnostic="stale";
    require(captureImpostorObservation(api,api.colors,104,api.extent,output,diagnostic)&&diagnostic.empty()&&output.valid(),
        "complete direct-state observer accepts exact three canonical GL colors and original D24");
    require(output.extent.width==3&&output.extent.height==2&&api.reads==4&&api.mutations==18&&api.packQueries==9,
        "one bounded observation reads four planes and one complete saved pack/PBO set");
    for(std::size_t plane=0;plane<output.colors.size();++plane)
        require(output.colors[plane]==api.textures[plane].values,"asymmetric original row/channel values stay bottom-row-first without swizzle or flip");
    require(output.depth==api.textures[3].values&&api.readNames==std::vector<std::uint32_t>({101,102,103,104}),
        "D24 and each distinct actual source image remain independent diagnostic planes");
    api.restored();
    Mock unsized; unsized.textures[0].format=unsized.textures[1].format=0x1908;
    require(captureImpostorObservation(unsized,unsized.colors,104,unsized.extent,output,diagnostic),
        "legacy unsized GL_RGBA is accepted only through exact eight-bit unsigned-normalized storage proof");
    unsized.restored();
}
static void failures() {
    for(unsigned at=1;at<=46;++at) { Mock api; api.failLevel=at; rejected(api,"query"); }
    for(unsigned at=1;at<=9;++at) { Mock api; api.failPack=at; rejected(api,"pack-query"); }
    for(unsigned at=1;at<=9;++at) { Mock api; api.failMutation=at; rejected(api,"pack-setup",true); require(!api.reads,"failed pack setup performs no image reads"); }
    for(unsigned at=1;at<=4;++at) { Mock api; api.failRead=at; rejected(api,"texture-read",true); require(api.reads==at,"each color and depth read failure stops subsequent image reads"); }
    for(unsigned at=10;at<=18;++at) { Mock api; api.failMutation=at; rejected(api,"pack-restore",true); require(api.reads==4,"restore failure still refuses otherwise complete observations"); }
    for(unsigned missing=0;missing<6;++missing) {
        Mock api;
        switch(missing) {
        case 0: api.glGetTextureImage={}; break;
        case 1: api.glGetTextureLevelParameteriv={}; break;
        case 2: api.glGetIntegerv={}; break;
        case 3: api.glBindBuffer={}; break;
        case 4: api.glPixelStorei={}; break;
        default: api.glGetError={}; break;
        }
        rejected(api,"missing-gl-entry-point");
    }
    { Mock api; api.error=0x0500; rejected(api,"preexisting-gl-error"); require(!api.error&&!api.levelQueries,"prior GL errors refuse before observing or mutating source state"); }
    for(unsigned plane=0;plane<4;++plane) {
        Mock api; api.textures[plane].values[0]=std::numeric_limits<float>::quiet_NaN(); rejected(api,"invalid-pixels",true);
    }
}
static void admission() {
    for(unsigned first=0;first<4;++first) for(unsigned second=first+1;second<4;++second) {
        Mock api; auto names=api.colors; std::uint32_t depth=104;
        if(second==3) depth=names[first]; else names[second]=names[first];
        auto output=sentinel(); std::string diagnostic;
        require(!captureImpostorObservation(api,names,depth,api.extent,output,diagnostic)&&diagnostic.find("aliased-source-name")!=std::string::npos,
            "every color/color and color/depth name alias rejects before queries");
        empty(output); require(!api.levelQueries&&!api.mutations,"aliased names cannot access actual source contents");
    }
    for(unsigned field=0;field<4;++field) {
        Mock api; auto names=api.colors; std::uint32_t depth=104;
        if(field==3) depth=0; else names[field]=0;
        auto output=sentinel(); std::string diagnostic;
        require(!captureImpostorObservation(api,names,depth,api.extent,output,diagnostic)&&!api.levelQueries&&!api.mutations,
            "all four missing source names reject atomically before access"); empty(output);
    }
    for(const auto extent:std::array<Extent,4>{{{0,2},{3,0},{513,2},{3,513}}}) {
        Mock api; auto output=sentinel(); std::string diagnostic;
        require(!captureImpostorObservation(api,api.colors,104,extent,output,diagnostic)&&!api.levelQueries&&!api.mutations,
            "zero and over-limit dimensions refuse before GL access"); empty(output);
    }
    for(unsigned mode=0;mode<14;++mode) {
        Mock api;
        switch(mode) {
        case 0: ++api.textures[0].width; break;
        case 1: ++api.textures[1].height; break;
        case 2: api.textures[2].layers=2; break;
        case 3: api.textures[3].compressed=1; break;
        case 4: api.textures[0].format=0x8c43; break; // sRGB is not the original canonical UNORM image.
        case 5: api.textures[1].bits[3]=0; break;
        case 6: api.textures[2].format=0x881a; break; // RGBA16F cannot substitute for the stock RGBA16 normal plane.
        case 7: api.textures[2].bits[1]=8; break;
        case 8: api.textures[0].types[0]=0x1406; break;
        case 9: api.textures[1].types[3]=0x8f9c; break;
        case 10: api.textures[3].format=0x88f0; break; // D24S8 is native storage, not this actual GL source.
        case 11: api.textures[3].depthBits=32; break;
        case 12: api.textures[3].depthType=0x1406; break;
        default: api.textures[0].format=0x1908; api.textures[0].bits[0]=16; break;
        }
        rejected(api,"observation-");
    }
}
}

int main()
{
    try {
        namespace test=gl_impostor_observation_test;
        test::positive(); test::failures(); test::admission();
        std::cout<<"[PASS] GL impostor observation CPU checks="<<test::checks
            <<" readFailurePositions=4 packFields=8 PBO=restored DSAOnly=1 GPUContext=0 rendererInputs=0"<<std::endl;
        return 0;
    } catch(const std::exception& error) { std::cerr<<"[FAIL] "<<error.what()<<std::endl; return 1; }
}
