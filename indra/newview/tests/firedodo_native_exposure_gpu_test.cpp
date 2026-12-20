// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Frozen-frame native exposure proof: prior glow is zero, exposure has no
// history. Stock luminanceF/exposureF are compiled unchanged; no GL framebuffer
// is used by a production native owner. Test-only GL inputs are known fixtures.
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include "../firedodo_gl_glow_capture.h"
#include "../firedodo_gl_glow_depth_bias.h"
#include "../firedodo_native_legacy_alpha_scene.h"
#include "../firedodo_native_alpha_blend_scene.h"
#include "../firedodo_native_ordered_alpha_scene.h"
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_bloom_scene.h"
#include "../firedodo_native_exposure_scene.h"

// Dependencies are global first; the frozen old harness is private and its
// original entry point is never executed. No old fixture is edited.
namespace display_control {
#include "firedodo_native_display_policy_gpu_test.cpp"
}
namespace display=display_control::display_policy_test;
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
using V4=std::array<float,4>;
constexpr unsigned side=16;
using Pixels=std::array<V4,side*side>;
static void require(bool value,const char* label) { display_control::require(value,label); }
static ID3D12InfoQueue* messages=nullptr;
static std::vector<std::pair<UINT64,UINT64>> oldClearRanges,oldSamplerRanges;
struct Scope {
    std::vector<std::pair<UINT64,UINT64>>& ranges; UINT64 begin;
    explicit Scope(std::vector<std::pair<UINT64,UINT64>>& target):ranges(target),begin(messages->GetNumStoredMessages()) {}
    ~Scope() { ranges.emplace_back(begin,messages->GetNumStoredMessages()); }
};
static constexpr D3D12_RESOURCE_STATES readable=static_cast<D3D12_RESOURCE_STATES>(
    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
    D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after,unsigned mip=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) {
    D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={resource,mip,before,after}; list->ResourceBarrier(1,&barrier);
}
struct ScalarReadback {
    Com<ID3D12Resource> staging; D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 size=0; unsigned width=0,height=0;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        unsigned mip,D3D12_RESOURCE_STATES before=readable) {
        const auto desc=resource->GetDesc(); require(desc.Format==DXGI_FORMAT_R16_FLOAT,"exposure/luminance is actual R16F");
        device->GetCopyableFootprints(&desc,mip,1,0,&footprint,nullptr,nullptr,&size);
        width=footprint.Footprint.Width; height=footprint.Footprint.Height;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC buffer={}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=size;
        buffer.Height=1; buffer.DepthOrArraySize=buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr,IID_PPV_ARGS(&staging))),"owned R16F mip readback staging");
        transition(list,resource,before,D3D12_RESOURCE_STATE_COPY_SOURCE,mip);
        D3D12_TEXTURE_COPY_LOCATION source={},target={}; source.pResource=resource; source.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        source.SubresourceIndex=mip; target.pResource=staging.Get(); target.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; target.PlacedFootprint=footprint;
        list->CopyTextureRegion(&target,0,0,0,&source,nullptr); transition(list,resource,D3D12_RESOURCE_STATE_COPY_SOURCE,before,mip);
    }
    std::vector<double> copy() const {
        void* map=nullptr; const D3D12_RANGE range={0,static_cast<SIZE_T>(size)};
        require(SUCCEEDED(staging->Map(0,&range,&map)),"retired exposure R16F map"); std::vector<double> result(width*height);
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
            std::uint16_t bits=0; std::memcpy(&bits,static_cast<const unsigned char*>(map)+footprint.Offset+y*footprint.Footprint.RowPitch+x*2,2);
            result[y*width+x]=readbackDecodeHalf(bits);
        }
        const D3D12_RANGE empty={0,0}; staging->Unmap(0,&empty); return result;
    }
};
struct Layer {
    Com<ID3D12Resource> normal,depth; Com<ID3D12DescriptorHeap> rtv,dsv;
    Pixels pixels{}; std::array<float,side*side> depths{};
    Layer() { for(auto& value:depths) value=1; }
    void patch(unsigned x0,unsigned y0,unsigned x1,unsigned y1,float flag,float z) {
        for(unsigned y=y0;y<y1;++y) for(unsigned x=x0;x<x1;++x) {
            pixels[y*side+x]={{.2f,.7f,0,flag}}; depths[y*side+x]=z;
        }
    }
    void create(ID3D12Device* device,ID3D12GraphicsCommandList* list,bool unorm) {
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width=desc.Height=side;
        desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Format=unorm?DXGI_FORMAT_R16G16B16A16_UNORM:DXGI_FORMAT_R32G32B32A32_FLOAT;
        desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET; D3D12_CLEAR_VALUE clear={}; clear.Format=desc.Format;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,
            IID_PPV_ARGS(&normal))),"native exposure layer normal allocation");
        desc.Format=DXGI_FORMAT_R32_TYPELESS; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        clear={}; clear.Format=DXGI_FORMAT_D32_FLOAT; clear.DepthStencil.Depth=1;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_DEPTH_WRITE,&clear,
            IID_PPV_ARGS(&depth))),"native exposure layer exact depth allocation");
        D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.NumDescriptors=1; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv))),"exposure layer RTV"); hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&dsv))),"exposure layer DSV");
        device->CreateRenderTargetView(normal.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
        D3D12_DEPTH_STENCIL_VIEW_DESC view={}; view.Format=DXGI_FORMAT_D32_FLOAT; view.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(depth.Get(),&view,dsv->GetCPUDescriptorHandleForHeapStart());
        { Scope scope(oldClearRanges);
            for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
                const D3D12_RECT rect={LONG(x),LONG(y),LONG(x+1),LONG(y+1)};
                list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),pixels[y*side+x].data(),1,&rect);
                list->ClearDepthStencilView(dsv->GetCPUDescriptorHandleForHeapStart(),D3D12_CLEAR_FLAG_DEPTH,depths[y*side+x],0,1,&rect);
            }
        }
        transition(list,normal.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,readable);
        transition(list,depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,readable);
    }
    ExposureLayerSource source() const { return {normal.Get(),depth.Get()}; }
};
struct Scene {
    Pixels color{}; std::array<float,side*side> flags{}; std::vector<Layer> layers;
    explicit Scene(unsigned kind=0) {
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
            const float level=y<5?.03125f:(y<10?.125f:.25f);
            color[y*side+x]={{level*(x<6?1.f:2.f),level*.75f,level*.5f,(x>10&&y>9)?.125f:0.f}};
        }
        layers.resize(6);
        layers[0].patch(0,4,16,16,.34f,.8f); // ordinary atmospheric legacy
        layers[1].patch(3,5,12,12,.67f,.4f); // PBR, nearer than legacy
        layers[2].patch(1,1,6,7,1,.2f);     // HDRI is exempt from scaling
        layers[3].patch(10,9,16,16,0,.4f);  // skip-atmos/fullbright is exempt
        layers[4].patch(12,10,15,14,.34f,.4f); // actual LEQUAL later tie wins
        layers[5].patch(0,0,16,16,1,.95f);  // late far layer only fills uncovered sky
        if(kind==1) {
            // Different bright lower strip makes the y-.1 crop observable.
            for(unsigned y=12;y<16;++y) for(unsigned x=0;x<side;++x) color[y*side+x]={{1.f,.5f,.125f,0}};
        }
        if(kind==2) for(auto& pixel:color) pixel={{.0625f,.0625f,.0625f,.125f}};
        if(kind==3) for(auto& pixel:color) pixel={{2.f,1.f,.5f,0}};
        std::array<float,side*side> selected{}; for(auto& z:selected) z=1;
        for(const auto& layer:layers) for(std::size_t i=0;i<flags.size();++i)
            if(layer.depths[i]<1&&layer.depths[i]<=selected[i]) { flags[i]=layer.pixels[i][3]; selected[i]=layer.depths[i]; }
        require(flags[11*side+13]==.34f&&flags[10*side+11]==0&&flags[6*side+4]==1&&flags[8*side+8]==.67f,
            "independent ordered native normal/depth near/far/tie/PBR/HDRI/skip flag oracle is discriminating");
    }
};
struct StockExposureResult { std::array<std::vector<double>,9> mips; double exposure=0; };
struct StockExposure {
    display_control::Api& api; display::StockDisplay& display;
    GLuint luminanceProgram=0,exposureProgram=0,luminanceImage=0,exposureImage=0,normalImage=0,blackGlow=0;
    PFNGLGENERATEMIPMAPPROC generate=display_control::entry<PFNGLGENERATEMIPMAPPROC>("glGenerateMipmap");
    StockExposure(display_control::Api& a,display::StockDisplay& d):api(a),display(d) {
        luminanceProgram=api.glCreateProgram(); exposureProgram=api.glCreateProgram();
        for(auto program:{luminanceProgram,exposureProgram}) api.attach(program,GL_VERTEX_SHADER,"class1/deferred/postDeferredNoTCV.glsl","");
        api.attach(luminanceProgram,GL_FRAGMENT_SHADER,"class1/deferred/luminanceF.glsl","");
        // USE_LAST_EXPOSURE is intentionally absent: exact first-preview noFade.
        api.attach(exposureProgram,GL_FRAGMENT_SHADER,"class1/deferred/exposureF.glsl","");
        display.link(luminanceProgram,"unchanged stock luminanceF"); display.link(exposureProgram,"unchanged stock exposureF without history");
        luminanceImage=display.image(GL_R16F,256,256); glBindTexture(GL_TEXTURE_2D,luminanceImage);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
        exposureImage=display.image(GL_R16F,1,1); normalImage=display.image(GL_RGBA32F,side,side);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        blackGlow=display.image(GL_RGBA16F,1,1); const float black[]={0,0,0,0};
        glTexSubImage2D(GL_TEXTURE_2D,0,0,0,1,1,GL_RGBA,GL_FLOAT,black);
    }
    StockExposureResult draw(const Scene& scene,const ExposureParameters& params) {
        display.upload(scene.color); api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,display.source);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        Pixels bottomNormals{};
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) bottomNormals[(side-1-y)*side+x]={{0,0,0,scene.flags[y*side+x]}};
        api.glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D,normalImage);
        glTexSubImage2D(GL_TEXTURE_2D,0,0,0,side,side,GL_RGBA,GL_FLOAT,bottomNormals.data());
        display.position(luminanceProgram); display.bindTarget(luminanceImage,256,256);
        api.glUniform1i(api.glGetUniformLocation(luminanceProgram,"diffuseRect"),0);
        api.glUniform1i(api.glGetUniformLocation(luminanceProgram,"emissiveRect"),1);
        api.glUniform1i(api.glGetUniformLocation(luminanceProgram,"normalMap"),2);
        api.glUniform1f(api.glGetUniformLocation(luminanceProgram,"diffuse_luminance_scale"),params.diffuseLuminanceScale);
        api.glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D,blackGlow);
        glDisable(GL_BLEND); glDrawArrays(GL_TRIANGLES,0,3);
        api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,luminanceImage); generate(GL_TEXTURE_2D);
        StockExposureResult result;
        for(unsigned level=0;level<9;++level) {
            const unsigned size=256u>>level; std::vector<float> values(size*size);
            glGetTexImage(GL_TEXTURE_2D,static_cast<GLint>(level),GL_RED,GL_FLOAT,values.data()); result.mips[level].resize(values.size());
            for(unsigned y=0;y<size;++y) for(unsigned x=0;x<size;++x) result.mips[level][y*size+x]=values[(size-1-y)*size+x];
        }
        display.position(exposureProgram); display.bindTarget(exposureImage,1,1);
        api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,luminanceImage);
        api.glUniform1i(api.glGetUniformLocation(exposureProgram,"emissiveRect"),0);
        const float settings[]={params.coefficient,params.exposureMin,params.exposureMax,.1f};
        api.glUniform4fv(api.glGetUniformLocation(exposureProgram,"dynamic_exposure_params"),1,settings);
        const GLint dt=api.glGetUniformLocation(exposureProgram,"dt"); if(dt>=0) api.glUniform1f(dt,1.f/60.f);
        glDrawArrays(GL_TRIANGLES,0,3); float value=0; glReadPixels(0,0,1,1,GL_RED,GL_FLOAT,&value); result.exposure=value;
        api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,display.source);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        require(glGetError()==GL_NO_ERROR&&display_control::debugErrors==0,"actual stock no-history exposure generation/readback GL clean");
        return result;
    }
    ~StockExposure() {
        api.glUseProgram(0); api.glDeleteProgram(luminanceProgram); api.glDeleteProgram(exposureProgram);
        const GLuint images[]={luminanceImage,exposureImage,normalImage,blackGlow}; glDeleteTextures(4,images);
    }
};
struct Interval { double low=0,high=0; };
static double halfStep(double v) {
    return v<=0?std::exp2(-24.):std::exp2(std::max(-24.,std::floor(std::log2(v))-10));
}
static Interval halfStore(Interval value) {
    value.low=std::max(0.,value.low); value.high=std::max(0.,value.high);
    return {std::floor(value.low/halfStep(value.low))*halfStep(value.low),
        std::ceil(value.high/halfStep(value.high))*halfStep(value.high)};
}
static double exposureEquation(double L,const ExposureParameters& params) {
    L=std::min(double(params.coefficient),std::max(0.,L))/params.coefficient; L*=L;
    return std::max(0.,params.exposureMax*(1-L)+params.exposureMin*L);
}
struct ScalarOracle {
    std::array<std::vector<Interval>,9> mips; Interval exposure;
    ScalarOracle(const Scene& scene,const ExposureParameters& params,bool flipY=false,bool omitNudge=false,bool scaleSky=false) {
        mips[0].resize(256*256);
        for(unsigned y=0;y<256;++y) for(unsigned x=0;x<256;++x) {
            const double u=(x+.5)/256,v=(y+.5)/256;
            const unsigned sourceX=static_cast<unsigned>(std::floor((.2+.6*u)*side));
            const double glV=flipY?v:1-v;
            const unsigned glY=static_cast<unsigned>(std::floor(((omitNudge?.2:.1)+.6*glV)*side));
            const unsigned sourceY=side-1-glY; const auto index=sourceY*side+sourceX;
            const auto& color=scene.color[index]; const double flag=scene.flags[index];
            const bool exempt=std::abs(flag)<.1||std::abs(flag-1)<.1;
            double lum=.2126*color[0]+.7152*color[1]+.0722*color[2];
            if(scaleSky||!exempt) lum*=params.diffuseLuminanceScale;
            const double error=8*std::numeric_limits<float>::epsilon()*std::abs(lum);
            mips[0][y*256+x]=halfStore({lum-error,lum+error});
        }
        for(unsigned level=1;level<9;++level) {
            const unsigned size=256u>>level,previous=size*2; mips[level].resize(size*size);
            for(unsigned y=0;y<size;++y) for(unsigned x=0;x<size;++x) {
                Interval value{};
                for(unsigned dy=0;dy<2;++dy) for(unsigned dx=0;dx<2;++dx) {
                    const auto sample=mips[level-1][(2*y+dy)*previous+2*x+dx]; value.low+=sample.low*.25; value.high+=sample.high*.25;
                }
                const double error=4*std::numeric_limits<float>::epsilon()*std::max(std::abs(value.low),std::abs(value.high));
                mips[level][y*size+x]=halfStore({value.low-error,value.high+error});
            }
        }
        const auto input=mips[8][0]; const double a=exposureEquation(input.low,params),b=exposureEquation(input.high,params);
        const double error=12*std::numeric_limits<float>::epsilon()*std::max(std::abs(a),std::abs(b));
        exposure=halfStore({std::min(a,b)-error,std::max(a,b)+error});
    }
};
static void inside(double value,Interval bound,const char* label) {
    if(!std::isfinite(value)||value<bound.low||value>bound.high)
        std::cerr<<label<<" actual="<<value<<" precision interval=["<<bound.low<<","<<bound.high<<"]"<<std::endl;
    require(std::isfinite(value)&&value>=bound.low&&value<=bound.high,label);
}

struct NativeResult {
    std::array<std::vector<double>,9> mips; double exposure=0;
    Pixels presentation{},withoutExposure{}; std::vector<V4> bloom;
};
static void copyReadable(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* resource,CloudReadback& read) {
    transition(list,resource,readable,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(read.create(device,resource,side,side))&&SUCCEEDED(read.record(list,resource)),"immutable normal/depth complete readback");
    transition(list,resource,D3D12_RESOURCE_STATE_COPY_SOURCE,readable);
}
static NativeResult nativeCase(ID3D12Device* device,ID3D12CommandQueue* queue,Scene& scene,ExposureParameters params,
    bool bloomEnabled,bool unorm,bool destroyLayerCallers) {
    constexpr Id frame=8703;
    display_control::Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native exposure scene list");
    { Scope scope(oldClearRanges); target.clear(commands.list(),{{0,0,0,0}},true);
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
            const D3D12_RECT rect={LONG(x),LONG(y),LONG(x+1),LONG(y+1)};
            commands.list()->ClearRenderTargetView(target.rtv->GetCPUDescriptorHandleForHeapStart(),scene.color[y*side+x].data(),1,&rect);
        }
    }
    std::vector<ExposureLayerSource> layers; std::vector<CloudReadback> normalBefore(scene.layers.size()),depthBefore(scene.layers.size());
    for(std::size_t i=0;i<scene.layers.size();++i) {
        scene.layers[i].create(device,commands.list(),unorm); layers.push_back(scene.layers[i].source());
        copyReadable(device,commands.list(),layers.back().normal,normalBefore[i]);
        copyReadable(device,commands.list(),layers.back().depth,depthBefore[i]);
    }
    auto exposure=std::make_shared<ExposureSceneRecorder>(); std::string diagnostic;
    const HRESULT created=exposure->create(device,frame,{side,side},params,layers.data(),layers.size(),&diagnostic);
    if(FAILED(created)) std::cerr<<"Exposure create 0x"<<std::hex<<created<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(created)&&exposure->ready()&&!exposure->recorded()&&exposure->frame()==frame&&
        exposure->layerCount()==layers.size()&&exposure->matchesDevice(device),"owned native exposure normal/depth tape");
    require(exposure->preflight(target.color.Get(),target.depth.Get(),side+1,side)==E_INVALIDARG&&
        exposure->preflight(target.color.Get(),target.color.Get(),side,side)==E_INVALIDARG&&!exposure->recorded(),
        "exposure bad extent/source alias fails before commands with corrected retry");
    require(exposure->record(commands.list(),target.color.Get(),target.depth.Get(),side,side+1)==E_INVALIDARG&&!exposure->recorded(),
        "exposure invalid record extent leaves native generation available");
    BloomParameters bloomParams; bloomParams.enabled=bloomEnabled; bloomParams.noise=false;
    bloomParams.width=0; bloomParams.iterations=1; bloomParams.resolutionPow=4; bloomParams.strength=.325f;
    SdrToneMapConfig tone; tone.transfer=SdrTransfer::AcesHillSrgb; tone.manualExposure=1; tone.tonemapMix=.7f;
    auto bloom=std::make_unique<BloomSceneRecorder>();
    { Scope scope(oldSamplerRanges);
        require(SUCCEEDED(bloom->create(device,frame,{side,side},bloomParams,tone,nullptr,&diagnostic,exposure)),"Bloom retains exact same native exposure generation");
    }
    if(destroyLayerCallers) {
        for(auto& layer:scene.layers) { layer.normal.Reset(); layer.depth.Reset(); layer.rtv.Reset(); layer.dsv.Reset(); }
        layers.clear();
    }
    { Scope scope(oldClearRanges);
        require(SUCCEEDED(bloom->record(commands.list(),target.color.Get(),target.depth.Get(),side,side))&&bloom->recorded()&&exposure->recorded(),
            "actual native Bloom records exposure first, including disabled Bloom, on the same scene list");
    }
    require(exposure->record(commands.list(),target.color.Get(),target.depth.Get(),side,side)==E_INVALIDARG,
        "exposure generation cannot be recomputed after Bloom first-use");
    std::vector<CloudReadback> normalAfter(scene.layers.size()),depthAfter(scene.layers.size());
    if(!destroyLayerCallers) for(std::size_t i=0;i<scene.layers.size();++i) {
        copyReadable(device,commands.list(),scene.layers[i].normal.Get(),normalAfter[i]);
        copyReadable(device,commands.list(),scene.layers[i].depth.Get(),depthAfter[i]);
    }
    std::array<ScalarReadback,9> luminanceReads; ScalarReadback exposureRead;
    for(unsigned level=0;level<9;++level) luminanceReads[level].record(device,commands.list(),exposure->luminance(),level);
    exposureRead.record(device,commands.list(),exposure->exposure(),0);
    ID3D12Resource* bloomImage=bloom->finalBloom(); CloudReadback bloomRead;
    if(bloomEnabled) {
        require(bloomImage!=nullptr,"enabled Bloom owns a final image after native exposure");
        transition(commands.list(),bloomImage,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(bloomRead.create(device,bloomImage,512,side))&&SUCCEEDED(bloomRead.record(commands.list(),bloomImage)),"exposure-driven Bloom full image readback");
        transition(commands.list(),bloomImage,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    } else require(bloomImage==nullptr,"disabled Bloom still computes exposure but allocates no final glow");
    target.forReadback(commands.list()); CloudReadback sourceRead,sceneDepthRead;
    require(SUCCEEDED(sourceRead.create(device,target.color.Get(),side,side))&&SUCCEEDED(sourceRead.record(commands.list(),target.color.Get()))&&
        SUCCEEDED(sceneDepthRead.create(device,target.depth.Get(),side,side))&&SUCCEEDED(sceneDepthRead.record(commands.list(),target.depth.Get())),"exposure exact source/color depth readback");
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"native exposure and Bloom first producer fence");
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        V4 pixel{}; float depth=0;
        require(SUCCEEDED(sourceRead.copyRgbaPixel(x,y,pixel))&&SUCCEEDED(sceneDepthRead.copyR32fPixel(x,y,depth)),"decode original native scene");
        require(pixel==scene.color[y*side+x]&&depth==(x<side/2?.2f:1.f),"exposure/Bloom preserves every original HDR lane and actual D32 sample");
    }
    if(!destroyLayerCallers) for(std::size_t i=0;i<scene.layers.size();++i) {
        bool identical=false;
        require(SUCCEEDED(normalBefore[i].comparePixelBits(normalAfter[i],true,identical))&&identical&&
            SUCCEEDED(depthBefore[i].comparePixelBits(depthAfter[i],true,identical))&&identical,
            "exposure preserves exact original opaque normal and depth image bytes");
    }
    NativeResult result; for(unsigned level=0;level<9;++level) result.mips[level]=luminanceReads[level].copy();
    result.exposure=exposureRead.copy()[0];
    if(bloomEnabled) {
        result.bloom.resize(512*side);
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<512;++x)
            require(SUCCEEDED(bloomRead.copyRgbaPixel(x,y,result.bloom[y*512+x])),"decode exposure-driven native Bloom");
    }
    SdrPresentConsumer consumer,fixedOne;
    { Scope scope(oldSamplerRanges);
        require(SUCCEEDED(consumer.create(device,{side,side},tone))&&SUCCEEDED(fixedOne.create(device,{side,side},tone)),"native SDR exposure consumers");
    }
    require(consumer.record(target.color.Get(),nullptr,bloomImage,exposure.get(),frame+1)==E_INVALIDARG&&consumer.commands()==nullptr,
        "stale native exposure frame rejects before opening SDR commands with valid retry");
    require(consumer.record(target.color.Get(),nullptr,exposure->exposure(),exposure.get(),frame)==E_INVALIDARG&&consumer.commands()==nullptr,
        "exposure/Bloom descriptor alias rejects before SDR commands");
    require(SUCCEEDED(consumer.record(target.color.Get(),nullptr,bloomImage,exposure.get(),frame))&&
        SUCCEEDED(fixedOne.record(target.color.Get(),nullptr,bloomImage)),"native SDR samples the same owned exposure before tone; fixed-one negative control");
    // Disabled Bloom can be destroyed here. Its only exposure reference then
    // goes away; SDR's retained exposure resource alone survives its fence.
    if(!bloomEnabled) { bloom.reset(); exposure.reset(); }
    ID3D12CommandList* lists[]={consumer.commands(),fixedOne.commands()}; queue->ExecuteCommandLists(2,lists);
    CloudCommandContext terminal; CloudReadback outputRead,fixedRead;
    require(SUCCEEDED(terminal.create(device,queue))&&SUCCEEDED(terminal.begin())&&
        SUCCEEDED(outputRead.create(device,consumer.target(),side,side))&&SUCCEEDED(outputRead.record(terminal.list(),consumer.target()))&&
        SUCCEEDED(fixedRead.create(device,fixedOne.target(),side,side))&&SUCCEEDED(fixedRead.record(terminal.list(),fixedOne.target())),"native exposure final display readback");
    require(SUCCEEDED(terminal.submit())&&SUCCEEDED(terminal.wait(30000)),"final SDR exposure-resource consumer fence");
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        require(SUCCEEDED(outputRead.copyRgbaPixel(x,y,result.presentation[y*side+x]))&&
            SUCCEEDED(fixedRead.copyRgbaPixel(x,y,result.withoutExposure[y*side+x])),"decode exposure and former fixed-one complete SDR images");
    }
    if(!bloomEnabled) {
        CloudSdrReadbackStats stats;
        require(SUCCEEDED(CloudReadback::inspectSdrToneMap(sourceRead,outputRead,stats,tone,float(result.exposure)))&&stats.valid(),
            "independent CPU SDR inspection receives retired native exposure only for diagnostics, not production");
    }
    return result;
}
static void compareExposure(const NativeResult& actual,const StockExposureResult& stock,const ScalarOracle& oracle) {
    for(unsigned level=0;level<9;++level) {
        require(actual.mips[level].size()==stock.mips[level].size()&&actual.mips[level].size()==oracle.mips[level].size(),"same actual256²R16F nine-level mip extents");
        for(std::size_t i=0;i<actual.mips[level].size();++i) {
            inside(actual.mips[level][i],oracle.mips[level][i],"native luminance/mip sample within independent half-store envelope");
            inside(stock.mips[level][i],oracle.mips[level][i],"actual unchanged GL generated mip within independent half-store envelope");
            require(std::abs(actual.mips[level][i]-stock.mips[level][i])<=oracle.mips[level][i].high-oracle.mips[level][i].low,
                "actual GL/native per-mip difference bounded by propagated R16F stores, no arbitrary tolerance");
        }
    }
    inside(actual.exposure,oracle.exposure,"native noFade exposure within independent stock equation/half-store envelope");
    inside(stock.exposure,oracle.exposure,"unchanged GL no-history exposure within independent stock equation/half-store envelope");
}
static void caseRuns(display::StockDisplay& display,StockExposure& gl,ID3D12Device* device,ID3D12CommandQueue* queue) {
    unsigned fixedWrong=0,yWrong=0,cropWrong=0,flagsWrong=0;
    for(unsigned kind=0;kind<5;++kind) {
        Scene scene(std::min(kind,3u)); ExposureParameters params;
        params.coefficient=kind==3?.125f:.5f; params.exposureMin=kind==4?-.5f:.5f;
        params.exposureMax=kind==4?-1.f:3.f; params.diffuseLuminanceScale=kind==1?.125f:.5f;
        const auto stock=gl.draw(scene,params); const ScalarOracle oracle(scene,params);
        const auto actual=nativeCase(device,queue,scene,params,kind==0,kind%2==0,kind==2);
        compareExposure(actual,stock,oracle);
        const ScalarOracle inverted(scene,params,true),unshifted(scene,params,false,true),allScaled(scene,params,false,false,true);
        for(std::size_t i=0;i<stock.mips[0].size();++i) {
            yWrong+=stock.mips[0][i]<inverted.mips[0][i].low||stock.mips[0][i]>inverted.mips[0][i].high;
            cropWrong+=stock.mips[0][i]<unshifted.mips[0][i].low||stock.mips[0][i]>unshifted.mips[0][i].high;
            flagsWrong+=stock.mips[0][i]<allScaled.mips[0][i].low||stock.mips[0][i]>allScaled.mips[0][i].high;
        }
        const GLuint originalExposure=display.exposureImage; display.exposureImage=gl.exposureImage;
        SdrToneMapConfig tone; tone.transfer=SdrTransfer::AcesHillSrgb; tone.manualExposure=1; tone.tonemapMix=.7f;
        const auto expected=display.draw(scene.color,tone,display::GlRoute::Active);
        if(kind!=0) display::compare(actual.presentation,expected,"actual GL/native exposure-fed SDR main");
        else {
            const auto stockBloom=display.bloom(scene.color,tone,display::GlRoute::Active);
            require(actual.bloom.size()==stockBloom.size(),"native/GL same exposure Bloom extent");
            for(std::size_t i=0;i<actual.bloom.size();++i) for(unsigned c=0;c<4;++c) {
                const int actualCode=static_cast<int>(std::nearbyint(actual.bloom[i][c]*255));
                // Two RGBA8 blur stores can amplify a one-code extraction
                // difference by stock gain1.6575. Bound only these stores.
                const double codeBound=std::ceil(std::pow(5.1*.325,2)+5.1*.325+1);
                require(std::isfinite(actual.bloom[i][c])&&std::abs(actualCode-int(stockBloom[i][c]))<=codeBound,
                    "actual stock/no-history exposure feeds native Bloom within explicit UNORM per-store gain bound");
            }
            for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) for(unsigned c=0;c<4;++c) {
                // Sample actual owned native Bloom as a checked input here;
                // the separate comparison above proves its stock origin.
                const double fx=(x+.5)*512/side-.5; const unsigned left=static_cast<unsigned>(std::floor(fx));
                const double frac=fx-left;
                const double blur=c==3?0:actual.bloom[y*512+left][c]*(1-frac)+actual.bloom[y*512+left+1][c]*frac;
                const int predicted=c==3?255:static_cast<int>(std::nearbyint(display::clamp(expected.values[y*side+x][c]+blur)*255));
                const int value=static_cast<int>(std::nearbyint(actual.presentation[y*side+x][c]*255));
                require(std::abs(predicted-value)<=1,"actual same native exposure SRV drives SDR before transfer and Bloom adds after transfer");
            }
        }
        display.exposureImage=originalExposure;
        for(std::size_t i=0;i<actual.presentation.size();++i) for(unsigned c=0;c<3;++c)
            fixedWrong+=std::abs(actual.presentation[i][c]-actual.withoutExposure[i][c])>2.f/255.f;
        std::cout<<"[PASS] Frozen exposure kind="<<kind<<", GL="<<stock.exposure<<", native="<<actual.exposure
            <<", all87381 luminance/mip pixels, ordered native flags, HDR/D32 preservation, same exposure SDR/Bloom"<<std::endl;
    }
    require(fixedWrong&&yWrong&&cropWrong&&flagsWrong,"fixed-one exposure/Y inversion/missing crop nudge/sky scaling negatives are nonvacuous");
    std::cout<<"[PASS] Exposure negative controls: fixed1 SDR channels="<<fixedWrong<<", invertedY="<<yWrong
        <<", missingYcrop="<<cropWrong<<", scaledSky="<<flagsWrong<<std::endl;
}
static void admission(ID3D12Device* device,ID3D12CommandQueue* queue,ID3D12Device* foreign) {
    ExposureSceneRecorder retry; ExposureParameters params;
    require(retry.create(device,0,{side,side},params,nullptr,0)==E_INVALIDARG&&!retry.ready(),"zero-frame native exposure rejected atomically");
    for(float invalid:{0.f,-1.f,std::numeric_limits<float>::quiet_NaN()}) {
        params.coefficient=invalid;
        require(retry.create(device,8703,{side,side},params,nullptr,0)==E_INVALIDARG&&!retry.ready(),"invalid stock coefficient rejected before native allocation");
    }
    params={}; params.diffuseLuminanceScale=-.1f;
    require(retry.create(device,8703,{side,side},params,nullptr,0)==E_INVALIDARG&&!retry.ready(),"invalid diffuse luminance scale rejected atomically");
    params={}; params.exposureMax=std::numeric_limits<float>::infinity();
    require(retry.create(device,8703,{side,side},params,nullptr,0)==E_INVALIDARG&&!retry.ready(),"nonfinite exposure endpoint rejected atomically");
    params={}; ExposureLayerSource missing{};
    require(retry.create(device,8703,{side,side},params,&missing,1)==E_INVALIDARG&&!retry.ready()&&
        retry.create(device,8703,{side,side},params,nullptr,1)==E_INVALIDARG&&!retry.ready()&&
        retry.create(device,8703,{side,side},params,&missing,exposureMaxLayers+1)==E_INVALIDARG&&!retry.ready(),"missing layer and count limit native exposure controls");
    CloudCommandContext setup; require(SUCCEEDED(setup.create(device,queue))&&SUCCEEDED(setup.begin()),"exposure admission setup list");
    Layer layer; layer.patch(0,0,side,side,.34f,.5f); layer.create(device,setup.list(),true); auto src=layer.source();
    ExposureLayerSource alias{src.normal,src.normal};
    require(retry.create(device,8703,{side,side},params,&alias,1)==E_INVALIDARG&&!retry.ready(),"normal/depth alias rejected before exposure owner creation");
    auto wrong=src; wrong.normal=src.depth;
    require(retry.create(device,8703,{side,side},params,&wrong,1)==E_INVALIDARG&&!retry.ready(),"wrong native normal format rejected before owner creation");
    require(retry.create(device,8703,{side+1,side},params,&src,1)==E_INVALIDARG&&!retry.ready(),"native normal/depth layer extent mismatch rejected atomically");
    require(SUCCEEDED(retry.create(device,8703,{side,side},params,&src,1))&&retry.ready()&&!retry.recorded(),"corrected native exposure create after all invalid admissions");
    require(retry.create(device,8703,{side,side},params,&src,1)==E_UNEXPECTED,"successful exposure owner is immutable");
    require(SUCCEEDED(setup.submit())&&SUCCEEDED(setup.wait(30000)),"native admission layer initialization fence");
    display_control::Target target,alien; target.create(device); alien.create(foreign);
    require(retry.preflight(alien.color.Get(),target.depth.Get(),side,side)==E_INVALIDARG&&
        retry.preflight(target.color.Get(),alien.depth.Get(),side,side)==E_INVALIDARG&&!retry.recorded(),"foreign exposure sources fail before recording");
    require(retry.preflight(target.color.Get(),layer.depth.Get(),side,side)==E_INVALIDARG,"scene depth cannot alias immutable opaque depth layer");
    auto unrecorded=std::make_shared<ExposureSceneRecorder>();
    require(SUCCEEDED(unrecorded->create(device,8704,{side,side},params,nullptr,0)),"wrong-frame exposure owner control");
    BloomSceneRecorder bloom; BloomParameters bp; bp.noise=false;
    require(bloom.create(device,8703,{side,side},bp,{},nullptr,nullptr,unrecorded)==E_INVALIDARG&&!bloom.ready(),"Bloom rejects stale exposure generation before allocations");
    SdrPresentConsumer sdr;
    { Scope scope(oldSamplerRanges); require(SUCCEEDED(sdr.create(device,{side,side})) ,"unrecorded exposure SDR control"); }
    require(sdr.record(target.color.Get(),nullptr,nullptr,unrecorded.get(),8704)==E_INVALIDARG&&sdr.commands()==nullptr,
        "SDR unrecorded exposure rejected before command opening");
    require(!retry.matchesDevice(foreign)&&!retry.matchesDevice(nullptr)&&retry.matchesDevice(device),"exposure canonical device ownership");
    std::cout<<"[PASS] Native exposure strict frame/parameter/layer/count/format/extent/alias/device admissions, immutable owner and valid retry"<<std::endl;
}
static void debugCheck() {
    const auto insideRange=[](UINT64 index,const std::vector<std::pair<UINT64,UINT64>>& ranges) {
        for(const auto& range:ranges) if(index>=range.first&&index<range.second) return true; return false;
    };
    constexpr const char* point="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter. This is OK, as the ComparisonFunc will simply be ignored, but is was likely not the intent.";
    constexpr const char* linear="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_LINEAR is not a comparison filter. This is OK, as the ComparisonFunc will simply be ignored, but is was likely not the intent.";
    unsigned oldClear=0,oldSampler=0;
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) {
        SIZE_T size=0; require(SUCCEEDED(messages->GetMessage(i,nullptr,&size)),"exposure debug message size");
        std::vector<unsigned char> bytes(size); auto* value=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(messages->GetMessage(i,value,&size)),"exposure debug message read");
        if(value->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<value->pDescription<<std::endl; require(false,"exposure D3D12 errors/corruption"); }
        if(value->Severity==D3D12_MESSAGE_SEVERITY_WARNING) {
            if(insideRange(i,oldClearRanges)&&(value->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||
                value->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++oldClear;
            else if(insideRange(i,oldSamplerRanges)&&value->ID==static_cast<D3D12_MESSAGE_ID>(1361)&&
                (!std::strcmp(value->pDescription,point)||!std::strcmp(value->pDescription,linear))) ++oldSampler;
            else { std::cerr<<"ID="<<unsigned(value->ID)<<" "<<value->pDescription<<std::endl; require(false,"new/unclassified exposure warning"); }
        }
    }
    require(messages->GetNumMessagesDiscardedByMessageCountLimit()==0&&glGetError()==GL_NO_ERROR&&display_control::debugErrors==0,
        "exposure GL clean and every D3D12 diagnostic retained");
    std::cout<<"[PASS] Native exposure GL+D3D12 debug: new/unclassified warnings=0, errors/corruption=0, discarded=0; exact old clear="
        <<oldClear<<", old sampler="<<oldSampler<<std::endl;
}
int main() {
    SYSTEMTIME stamp={}; GetSystemTime(&stamp);
    std::printf("[RUN] Exposure GPU start UTC %04u-%02u-%02u %02u:%02u:%02u.%03u\n",unsigned(stamp.wYear),unsigned(stamp.wMonth),unsigned(stamp.wDay),unsigned(stamp.wHour),unsigned(stamp.wMinute),unsigned(stamp.wSecond),unsigned(stamp.wMilliseconds));
    display_control::Context context; display_control::Api api;
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"exposure hardware debug"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device,foreign;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"exposure DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 description={}; require(SUCCEEDED(adapter->GetDesc1(&description)),"exposure adapter description");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"actual native exposure hardware"); Com<ID3D12InfoQueue> queueMessages;
    require(SUCCEEDED(device.As(&queueMessages))&&SUCCEEDED(queueMessages->SetMessageCountLimit(32768)),"retain every bounded exposure fixture diagnostic"); messages=queueMessages.Get();
    D3D12_COMMAND_QUEUE_DESC desc={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"native exposure direct queue");
    Com<IDXGIAdapter> warp; require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&
        SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"actual foreign exposure device control");
    {
        display::StockDisplay stockDisplay(api); StockExposure stockExposure(api,stockDisplay);
        admission(device.Get(),queue.Get(),foreign.Get()); caseRuns(stockDisplay,stockExposure,device.Get(),queue.Get());
    }
    debugCheck(); GetSystemTime(&stamp);
    std::printf("[RUN] Exposure GPU end UTC %04u-%02u-%02u %02u:%02u:%02u.%03u\n",unsigned(stamp.wYear),unsigned(stamp.wMonth),unsigned(stamp.wDay),unsigned(stamp.wHour),unsigned(stamp.wMinute),unsigned(stamp.wSecond),unsigned(stamp.wMilliseconds));
    std::cout<<"[PASS] First frozen native exposure: unchanged stock luminanceF, nine R16F hardware GL mips, exposureF NoFade, previousGlow0; no temporal-history claim"<<std::endl;
    return 0;
}
