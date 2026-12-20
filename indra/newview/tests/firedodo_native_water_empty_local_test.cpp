// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Explicitly owned default-only probe volume: no local texels, no fake cube.
// Reuse immutable native scene/haze fixtures and their scalar GLSL oracles.
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <vector>
#include <functional>
#include <map>
#include "../firedodo_native_water_renderer.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_alpha_blend_scene.h"
#include "../firedodo_native_glow_scene.h"
#include "../firedodo_native_bloom_scene.h"
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_native_resolved_scene_queue.h"
#include "../firedodo_native_water_scene_inputs.h"
#include "../firedodo_native_water_exclusion.h"
#include "../firedodo_native_water_exclusion_scene.h"
#include "../firedodo_native_water_haze_scene.h"
#include "../firedodo_native_water_scene_recorder.h"
// No main macro spans a nested immutable fixture: each existing fixture keeps
// its own unused main in its private namespace.
namespace frozen_haze {
#include "firedodo_native_water_haze_test.cpp"
}
namespace old=frozen_haze::old;
namespace base=frozen_haze::base;
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
using V4=std::array<float,4>;
constexpr unsigned side=base::side;
static void require(bool value,const char* label) { frozen_haze::require(value,label); }
using frozen_haze::parameters;
using frozen_haze::hazeRenderer;
using frozen_haze::nativeWater;
using frozen_haze::checkHaze;

namespace empty_capture {
struct State {
    GLint base=0,last=4,minFilter=GL_LINEAR_MIPMAP_LINEAR,magFilter=GL_LINEAR;
    GLint wrapS=GL_CLAMP_TO_EDGE,wrapT=GL_CLAMP_TO_EDGE,wrapR=GL_CLAMP_TO_EDGE;
    GLint resolution=16,arrayCubes=2,format=GL_RGBA16F,compressed=0;
    int calls=0,failCall=-1,badLevel=-1,badField=0;
    unsigned error=0,reads=0,packWrites=0,packQueries=0,binds=0;
    void call() { if(++calls==failCall) error=GL_INVALID_OPERATION; }
};
static State* current=nullptr;
static GLenum error() { const GLenum result=current->error; current->error=0; return result; }
static void integer(GLenum,GLint* result) { ++current->packQueries; *result=0; }
static void pack(GLenum,GLint) { ++current->packWrites; }
static void parameter(GLuint,GLenum name,GLint* result) {
    current->call();
    switch(name) {
    case GL_TEXTURE_BASE_LEVEL: *result=current->base; break;
    case GL_TEXTURE_MAX_LEVEL: *result=current->last; break;
    case GL_TEXTURE_MIN_FILTER: *result=current->minFilter; break;
    case GL_TEXTURE_MAG_FILTER: *result=current->magFilter; break;
    case GL_TEXTURE_WRAP_S: *result=current->wrapS; break;
    case GL_TEXTURE_WRAP_T: *result=current->wrapT; break;
    case GL_TEXTURE_WRAP_R: *result=current->wrapR; break;
    default: std::abort();
    }
}
static void level(GLuint,GLint mip,GLenum name,GLint* result) {
    current->call();
    const GLint size=(std::max)(1,current->resolution>>(mip-current->base));
    switch(name) {
    case GL_TEXTURE_WIDTH: case GL_TEXTURE_HEIGHT: *result=size; break;
    case GL_TEXTURE_DEPTH: *result=current->arrayCubes*6; break;
    case GL_TEXTURE_INTERNAL_FORMAT: *result=current->format; break;
    case GL_TEXTURE_COMPRESSED: *result=current->compressed; break;
    default: std::abort();
    }
    if(mip==current->badLevel&&static_cast<int>(name)==current->badField) --*result;
}
static void read(GLuint,GLint,GLint,GLint,GLint,GLsizei,GLsizei,GLsizei,
    GLenum,GLenum,GLsizei,void*) { ++current->reads; }
static void bind(GLenum,GLuint) { ++current->binds; }
struct Api {
    decltype(&parameter) glGetTextureParameteriv=&parameter;
    decltype(&level) glGetTextureLevelParameteriv=&level;
    decltype(&read) glGetTextureSubImage=&read;
    decltype(&bind) glBindBuffer=&bind;
};
}
#define glGetError empty_capture::error
#define glGetIntegerv empty_capture::integer
#define glPixelStorei empty_capture::pack
#include "../firedodo_gl_water_probe_capture.h"
#undef glPixelStorei
#undef glGetIntegerv
#undef glGetError

namespace empty_local_test {
static unsigned checks=0;
static void check(bool value,const char* label) { ++checks; require(value,label); }
static WaterProbeArraySnapshot empty(Id frame=703,Id revision=1,Id resource=706,std::uint32_t count=2) {
    WaterProbeArraySnapshot result;
    require(result.captureEmpty(frame,revision,resource,count)==WaterProbeArrayCheck::Ready,"explicit default-only local metadata"); return result;
}
static WaterProbeVolumeSnapshot volume(std::int32_t index=0,Id frame=703,Id revision=1) {
    WaterProbeInfluence influence;
    influence.sphere={{0,0,0,1000}}; influence.parameters={{1,1,1,-1000}};
    influence.index={{index,-1,0,0}};
    std::array<std::int32_t,WaterProbeVolumeSnapshot::bucketCount> buckets{}; buckets.fill(1);
    WaterProbeVolumeSnapshot result;
    require(result.capture(frame,revision,707,2,{influence},buckets)==WaterProbeVolumeCheck::Ready,"default-only volume source ownership"); return result;
}
static void cpu() {
    WaterProbeArraySnapshot packet;
    check(!packet.ready()&&!packet.emptyValidated()&&packet.valueCount()==0,"uninitialized empty remains missing");
    const auto valid=empty(); const auto hash=valid.contentHash();
    check(valid.ready()&&valid.emptyValidated()&&valid.frame()==703&&valid.revision()==1&&valid.resource()==706&&
        valid.arrayCubes()==2&&valid.cubes().empty()&&valid.valueCount()==0,"empty owns complete immutable source identity and zero texel bytes");
    packet=valid; packet.clear();
    check(!packet.ready()&&!packet.emptyValidated()&&packet.frame()==0&&packet.resource()==0&&packet.cubes().empty()&&
        valid.ready()&&valid.contentHash()==hash,"metadata copy remains owned after caller clears");
    for(unsigned field=0;field<3;++field) {
        packet=valid;
        const auto result=packet.captureEmpty(field==0?0:703,field==1?0:1,field==2?0:706,2);
        check(result==WaterProbeArrayCheck::InvalidIdentity&&!packet.ready()&&!packet.emptyValidated(),"zero identity rejects and clears prior valid empty generation");
    }
    for(std::uint32_t count:{0u,259u}) {
        packet=valid;
        check(packet.captureEmpty(703,1,706,count)==WaterProbeArrayCheck::InvalidData&&!packet.ready(),"invalid source array bounds cannot create typed empty packet");
    }
    for(std::uint32_t count:{1u,258u})
        check(packet.captureEmpty(703,1,706,count)==WaterProbeArrayCheck::Ready&&packet.arrayCubes()==count,"both supported source-array endpoints admit explicit empty");
    packet=valid;
    check(packet.capture(703,1,706,2,{})==WaterProbeArrayCheck::InvalidData&&!packet.ready()&&!packet.emptyValidated(),"ordinary empty capture still rejects accidental missing content");
    check(empty(704).contentHash()!=hash&&empty(703,2).contentHash()!=hash,"frame and revision are retained in empty content identity");
    const auto defaultVolume=volume();
    check(defaultVolume.ready()&&defaultVolume.influences().size()==1&&defaultVolume.influences()[0].index[0]==0&&
        defaultVolume.arrayCubes()==valid.arrayCubes(),"default-only volume and explicit empty bank share source-array bounds");
    check(volume(1).ready(),"positive cube source remains valid volume metadata requiring later texel ownership");
    empty_capture::Api api;
    std::string diagnostic;
    const auto capture=[&](empty_capture::State& state,WaterProbeArraySnapshot& out) {
        empty_capture::current=&state;
        return captureWaterLocalRadiance(api,706,16,2,{},703,1,out,&diagnostic);
    };
    empty_capture::State state;
    api.glGetTextureSubImage=nullptr; api.glBindBuffer=nullptr;
    check(capture(state,packet)==WaterProbeArrayCheck::Ready&&packet.emptyValidated()&&packet.valueCount()==0&&
        state.calls==32&&state.reads==0&&state.binds==0&&state.packWrites==0&&state.packQueries==0&&
        diagnostic.find("reason=ready-empty")!=std::string::npos,"query-only empty path validates sampler and full five-level source mip chain without readback/pack/bind dependencies");
    const int queryCount=state.calls;
    for(int failure=1;failure<=queryCount;++failure) {
        state={}; state.failCall=failure; packet=valid;
        const auto result=capture(state,packet);
        check(result!=WaterProbeArrayCheck::Ready&&!packet.ready()&&!packet.emptyValidated()&&state.reads==0&&
            state.packWrites==0&&state.binds==0,"each sampler/mip query GL failure atomically clears source generation without side effects");
        state={}; check(capture(state,packet)==WaterProbeArrayCheck::Ready&&packet.emptyValidated(),"query fault recovery captures a fresh empty generation");
    }
    for(int kind=0;kind<9;++kind) {
        state={};
        if(kind==0) state.base=-1;
        else if(kind==1) state.last=-1;
        else if(kind==2) state.minFilter=GL_NEAREST;
        else if(kind==3) state.magFilter=GL_NEAREST;
        else if(kind==4) state.wrapT=GL_REPEAT;
        else if(kind==5) state.compressed=1;
        else if(kind==6) state.format=GL_DEPTH_COMPONENT24;
        else if(kind==7) state.arrayCubes=1;
        else { state.badLevel=3; state.badField=GL_TEXTURE_WIDTH; }
        packet=valid;
        check(capture(state,packet)!=WaterProbeArrayCheck::Ready&&!packet.ready()&&state.reads==0&&state.packWrites==0,
            "malformed source sampler/compression/format/array-depth/later mip rejects despite zero requested local cubes");
    }
    state={}; empty_capture::current=&state; packet=valid;
    check(captureWaterLocalRadiance(api,0,16,2,{},703,1,packet)==WaterProbeArrayCheck::Missing&&!packet.ready()&&state.calls==0,"missing live GL texture cannot become valid empty");
    check(captureWaterLocalRadiance(api,706,16,2,{},0,1,packet)==WaterProbeArrayCheck::InvalidIdentity&&state.calls==0,"missing frame rejects before source queries");
    api.glGetTextureLevelParameteriv=nullptr;
    check(captureWaterLocalRadiance(api,706,16,2,{},703,1,packet)==WaterProbeArrayCheck::Unsupported&&!packet.ready(),"empty still requires source metadata entry points");
    api={}; state={}; empty_capture::current=&state;
    api.glGetTextureSubImage=nullptr;
    check(captureWaterLocalRadiance(api,706,16,2,{1},703,1,packet)==WaterProbeArrayCheck::Unsupported&&!packet.ready()&&state.calls==0,"nonempty local capture retains pixel-readback requirement");
    WaterProbeArrayTextureUpload upload;
    check(upload.create(nullptr,valid)==E_INVALIDARG&&!upload.ready()&&upload.texture()==nullptr,"null GPU device never admits valid-looking descriptor generation");
    std::cout<<"[PASS] Explicit empty local CPU ownership/source validation checks="<<checks<<"; zero GL texel reads, zero pack/bind changes; ordinary missing stays invalid"<<std::endl;
}
static void defaultOnly(base::Fixture& fixture,int classic,bool unusedLocal=false,bool production=true) {
    fixture.local=unusedLocal?fixture.local:empty(); fixture.volume=volume();
    WaterProbeCubeElement ambient; ambient.cubeIndex=0;
    ambient.mips.push_back(base::coverage_fixture::cubeMip(.05f,.05f,.05f));
    std::vector<WaterProbeCubeElement> ambientCubes{ambient};
    if(unusedLocal) { ambient.cubeIndex=1; ambient.mips[0]=base::coverage_fixture::cubeMip(4,7,9); ambientCubes.push_back(ambient); }
    require(fixture.irradiance.capture(703,1,708,2,std::move(ambientCubes))==WaterIrradianceCheck::Ready,"owned default irradiance plus optional unused control cube");
    require(fixture.probe.capture(703,1,705,2,{base::coverage_fixture::cubeMip(.1f,.2f,.3f)})==WaterProbeCheck::Ready,"same source-array default cube identity");
    auto lighting=fixture.lighting.lighting(); lighting.classicMode=static_cast<float>(classic);
    lighting.blueDensity={{.025f,.04f,.055f}}; lighting.hazeDensity=.01f; lighting.densityMultiplier=.02f; lighting.maxY=80;
    auto policy=fixture.lighting.policy(); policy.level=0; policy.autoAdjustLegacy=true;
    WaterAtmosphereParameters atmosphere; atmosphere.distanceMultiplier=.5f;
    require(fixture.lighting.capture(703,1,lighting,policy,nullptr,&atmosphere)==WaterLightingCheck::Ready,"level-zero default-only production modern/classic atmosphere");
    auto parameters=fixture.source.parameters(); parameters.productionLighting=production;
    parameters.lightDirection={{0,0,1}}; parameters.blurMultiplier=.42f;
    parameters.productionProbeSelection=production; parameters.productionProbeLevel=0;
    const auto& stored=fixture.source.draws()[0]; WaterDrawSource draw;
    draw.resource=stored.resource; draw.revision=stored.revision;
    draw.vertices=fixture.source.vertices().data(); draw.vertexCount=fixture.source.vertices().size();
    draw.indices=fixture.source.indices().data(); draw.indexCount=fixture.source.indices().size();
    WaterSnapshot result;
    require(result.capture(fixture.source.identity(),&draw,1,fixture.source.normalTextures().data(),fixture.source.normalTextures().size(),parameters)==WaterCheck::Ready,"owned production water permutation preserves frozen optics and geometry");
    fixture.source=std::move(result);
}
static void uploads(ID3D12Device* device,ID3D12CommandQueue* queue) {
    auto source=empty(); WaterProbeArrayTextureUpload uploader;
    require(uploader.create(device,WaterProbeArraySnapshot{})==E_INVALIDARG&&!uploader.ready()&&uploader.texture()==nullptr,"ordinary missing local GPU upload rejects before resource creation");
    require(SUCCEEDED(uploader.create(device,source))&&uploader.ready()&&uploader.emptyValidated()&&uploader.texture()==nullptr&&
        uploader.srv.Format==DXGI_FORMAT_R32G32B32A32_FLOAT&&uploader.srv.ViewDimension==D3D12_SRV_DIMENSION_TEXTURECUBEARRAY&&
        uploader.srv.TextureCubeArray.NumCubes==1&&uploader.srv.TextureCubeArray.MipLevels==1,"empty creates typed null cube-array view and no local texture allocation");
    require(uploader.create(device,source)==E_UNEXPECTED,"empty uploader is an immutable single generation");
    WaterProbeArrayTextureUpload moved(std::move(uploader));
    require(!uploader.ready()&&!uploader.emptyValidated()&&uploader.texture()==nullptr&&
        uploader.srv.Format==DXGI_FORMAT_UNKNOWN&&uploader.srv.ViewDimension==D3D12_SRV_DIMENSION_UNKNOWN&&
        uploader.srv.Shader4ComponentMapping==0&&
        moved.ready()&&moved.emptyValidated()&&moved.texture()==nullptr,"empty uploader move construction transfers the validated descriptor generation and clears the moved-from owner");
    uploader=std::move(moved);
    require(!moved.ready()&&!moved.emptyValidated()&&moved.texture()==nullptr&&
        moved.srv.Format==DXGI_FORMAT_UNKNOWN&&moved.srv.ViewDimension==D3D12_SRV_DIMENSION_UNKNOWN&&
        moved.srv.Shader4ComponentMapping==0&&
        uploader.ready()&&uploader.emptyValidated()&&uploader.texture()==nullptr,"empty uploader move assignment transfers single-use ownership without a duplicate ready generation");
    WaterProbeVolumeBuffer buffer;
    require(buffer.create(device,volume(1),source)==E_INVALIDARG&&!buffer.ready(),"missing positive radiance cube rejects default-only bank before buffer allocation");
    require(buffer.create(device,volume(0,704),source)==E_INVALIDARG&&!buffer.ready()&&
        buffer.create(device,volume(0,703,2),source)==E_INVALIDARG&&!buffer.ready(),"stale frame/revision default-only volume cannot consume valid empty local bank");
    require(SUCCEEDED(buffer.create(device,volume(),source))&&buffer.ready(),"default-only volume admits explicit metadata bank");
    void* mapped=nullptr; const D3D12_RANGE read{0,WaterProbeVolumeBuffer::byteSize};
    require(SUCCEEDED(buffer.buffer()->Map(0,&read,&mapped)),"read owned shader-readable default-only remap packet");
    std::array<std::int32_t,4> index{},counts{};
    std::memcpy(index.data(),static_cast<unsigned char*>(mapped)+WaterProbeVolumeBuffer::indexOffset,sizeof(index));
    std::memcpy(counts.data(),static_cast<unsigned char*>(mapped)+WaterProbeVolumeBuffer::countOffset,sizeof(counts));
    const D3D12_RANGE written{0,0}; buffer.buffer()->Unmap(0,&written);
    require(index[0]==-1&&counts[0]==1&&counts[1]==0&&counts[2]==0,"actual volume buffer remaps cube zero to independent default descriptor with zero local bank count");
    base::Fixture frozen;
    WaterProbeArrayTextureUpload nonempty;
    require(SUCCEEDED(nonempty.create(device,frozen.local))&&nonempty.ready()&&!nonempty.emptyValidated()&&nonempty.texture()!=nullptr,
        "ordinary nonempty cube upload still owns a real local texture");
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"local upload command list");
    D3D12_DESCRIPTOR_HEAP_DESC heap{}; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; heap.NumDescriptors=1;
    Com<ID3D12DescriptorHeap> descriptor;
    require(SUCCEEDED(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&descriptor))),"actual typed null SRV descriptor storage");
    device->CreateShaderResourceView(nullptr,&uploader.srv,descriptor->GetCPUDescriptorHandleForHeapStart());
    source.clear(); frozen={};
    require(!uploader.record(nullptr)&&uploader.record(commands.list())&&!uploader.record(commands.list())&&
        nonempty.record(commands.list()),"empty records once without copy resource while existing nonempty baseline copies normally after caller destruction");
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"retire both upload generations");
    uploader.retire(); nonempty.retire();
    require(uploader.ready()&&uploader.emptyValidated()&&uploader.texture()==nullptr,"retired empty descriptor retains its owned metadata and never manufactures radiance");
    std::cout<<"[PASS] Empty local GPU upload: typed NULL/no local texture, zero local count, default remap -1; missing-positive/stale failures and nonempty baseline retained"<<std::endl;
}
struct Result { base::Output before,hazed,checkpoint,water,final; };
static void admission(ID3D12Device* device,ID3D12CommandQueue* queue) {
    base::Fixture fixture; base::configure(fixture,.75f,13); defaultOnly(fixture,0);
    fixture.config.layout=CloudTargetLayout::ViewerHDR; fixture.config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"default-only admission native list");
    auto shadows=old::neutralShadows(device,commands.list());
    std::shared_ptr<WaterExclusionRenderer> mask=old::exclusionRenderer(device);
    NativeWaterSceneInputs inputs;
    require(SUCCEEDED(inputs.capture(device,703,1,{side,side},mask->texture(),old::sampling())),"default-only full recorder pending native inputs");
    const auto shadow=old::parameterOnly(fixture.shadow);
    NativeWaterSceneRecorder retry;
    for(unsigned kind=0;kind<7;++kind) {
        auto bad=fixture;
        if(kind==0) bad.local.clear();
        else if(kind==1) bad.local=empty(704);
        else if(kind==2) bad.local=empty(703,2);
        else if(kind==3) bad.volume=volume(1);
        else if(kind==4) bad.volume=volume(0,704);
        else if(kind==5) bad.irradiance.clear();
        else {
            WaterProbeCubeElement a,b; a.cubeIndex=0; b.cubeIndex=1;
            a.mips.push_back(base::coverage_fixture::cubeMip(.05f,.05f,.05f)); b.mips=a.mips;
            require(bad.irradiance.capture(703,1,708,2,{a,b})==WaterIrradianceCheck::Ready,"unreferenced positive irradiance source negative control");
        }
        require(retry.create(device,bad.config,bad.source,bad.view,inputs,nullptr,&bad.lighting,&bad.probe,
            &bad.local,&bad.volume,true,&bad.irradiance,&shadow,false,shadows.get(),mask,true)==E_INVALIDARG&&
            !retry.ready()&&!retry.recorded()&&!mask->recorded(),"full native production recorder rejects missing/stale/bank-mismatch/default-plus-missing-positive inputs atomically");
    }
    HRESULT hr;
    { base::BaselineScope scope(true);
      hr=retry.create(device,fixture.config,fixture.source,fixture.view,inputs,nullptr,&fixture.lighting,&fixture.probe,
        &fixture.local,&fixture.volume,true,&fixture.irradiance,&shadow,false,shadows.get(),mask,true); }
    require(SUCCEEDED(hr)&&retry.ready()&&!retry.recorded()&&!mask->recorded()&&retry.sceneUploadCount()==0&&
        retry.nativeDirectionalShadows()&&retry.shadowDepthUploadCount()==0,"corrected default-only full production recorder admits same owner after all invalid attempts");
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"retire native shadow preparation in admission fixture");
    std::cout<<"[PASS] Full native empty-local recorder admission: missing/stale/positive cube/default irradiance mismatch reject atomically; valid same-owner retry"<<std::endl;
}
static Result draw(ID3D12Device* device,ID3D12CommandQueue* queue,int classic,bool unusedLocal,bool hazeEnabled,bool production) {
    base::Fixture fixture; base::configure(fixture,.75f,13); defaultOnly(fixture,classic,unusedLocal,production);
    fixture.config.layout=CloudTargetLayout::ViewerHDR; fixture.config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"actual empty-local native scene list");
    auto shadows=old::neutralShadows(device,commands.list());
    std::shared_ptr<WaterExclusionRenderer> exclusion=old::exclusionRenderer(device);
    auto fog=parameters(); fog.enabled=hazeEnabled;
    auto haze=hazeRenderer(device,fog); const std::weak_ptr<WaterHazeRenderer> hazeLife=haze;
    const std::weak_ptr<WaterExclusionRenderer> maskLife=exclusion;
    NativeWaterSceneInputs inputs;
    require(SUCCEEDED(inputs.capture(device,703,1,{side,side},exclusion->texture(),old::sampling())),"native exclusion source with no imported scene images");
    auto water=nativeWater(device,fixture,inputs,*shadows,exclusion,haze,true);
    inputs={}; exclusion.reset(); haze.reset();
    base::Target target; target.create(device,{},1); target.clear(commands.list());
    base::Card background(20100,.97f,old::backgroundPixels(),true),pre(20110,.5f,old::prePixels(),true);
    AlphaBlendSceneRecorder opaque,before;
    base::createCard(device,background,opaque); base::createCard(device,pre,before);
    require(SUCCEEDED(opaque.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"actual native background producer");
    old::SceneReadback originalRead,hazeRead,checkpointRead,waterRead,finalRead;
    originalRead.record(device,commands.list(),target.color.Get(),target.depth.Get());
    { base::BaselineScope scope(false);
      require(SUCCEEDED(water->recordOpaqueHaze(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"same-list native opaque haze stage before alpha and optics"); }
    hazeRead.record(device,commands.list(),target.color.Get(),target.depth.Get());
    require(SUCCEEDED(before.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"same-list forward alpha pre-water source");
    checkpointRead.record(device,commands.list(),target.color.Get(),target.depth.Get());
    { base::BaselineScope scope(false);
      require(SUCCEEDED(water->record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"actual production water consumes explicit empty local bank and native color/depth/exclusion/four maps"); }
    require(water->recorded()&&water->sceneUploadCount()==0&&water->shadowDepthUploadCount()==0&&
        water->nativeDirectionalShadows()&&maskLife.lock()->recorded()&&hazeLife.lock()->recorded(),"native pipeline completes with zero imported scene/shadow depth and single producer records");
    waterRead.record(device,commands.list(),water->outputColor(),water->outputDepth(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    std::array<CloudReadback,5> terms;
    for(unsigned n=0;n<5;++n) require(SUCCEEDED(terms[n].create(device,water->termOutput(n),side,side))&&
        SUCCEEDED(terms[n].record(commands.list(),water->termOutput(n))),"actual native optics terms observer");
    WaterSceneComposer composer; require(SUCCEEDED(composer.create(device))&&
        SUCCEEDED(composer.record(commands.list(),water->outputColor(),target.color.Get(),side,side,false,water->outputDepth(),target.depth.Get())),"native depth-aware terminal water composition");
    finalRead.record(device,commands.list(),target.color.Get(),target.depth.Get());
    fixture={}; target={}; shadows.reset(); background.texture={}; pre.texture={};
    require(!maskLife.expired()&&!hazeLife.expired()&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"single native fence retains all default-only descriptors/geometry/producers after source destruction");
    Result result; result.before=originalRead.copy(); result.hazed=hazeRead.copy(); result.checkpoint=checkpointRead.copy();
    result.water=waterRead.copy(); result.final=finalRead.copy();
    for(unsigned n=0;n<5;++n) require(SUCCEEDED(terms[n].copyRgba32f(result.water.terms[n])),"decode fenced empty-local actual production terms");
    const auto mask=old::exclusionOracle(old::exclusionTape());
    const auto counts=checkHaze(fog,result.before,result.hazed,mask.mask);
    if(hazeEnabled) require(counts.changed>0&&counts.wrongD>0&&counts.wrongSrgb>0,"unchanged independent stock haze oracle discriminates fog exponent/color conversion");
    else require(result.before.color[0]==result.hazed.color[0]&&result.before.depth==result.hazed.depth,"disabled haze exact identity control");
    unsigned reflected=0,blocked=0,accepted=0;
    const auto scene=old::importedReference(result.checkpoint,mask,old::sampling());
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const unsigned n=y*side+x,at=n*4; const bool covered=x>=2&&x<14&&y>=2&&y<14;
        base::close(result.water.depth[n],covered?.75f:1.f,"default-only native water complete-image geometry depth",covered?base::arithmeticBound(.75f,8):0);
        base::close(result.water.color[0][at+3],covered?1.f:0.f,"default-only native water complete-image coverage",0);
        if(covered) {
            const float ndcX=2*(float(x)+.5f)/side-1,ndcY=1-2*(float(y)+.5f)/side;
            auto pointScene=scene;
            const unsigned sx=base::point(.5f+.5f*ndcX/.7f),sy=base::point(.5f+.5f*ndcY/.7f);
            pointScene.mask=mask.mask[(side-sy-1)*side+sx]/255.f;
            const auto expected=base::stockOptics(pointScene,x,y,13,false);
            for(unsigned c=0;c<3;++c) {
                base::close(result.water.terms[0][at+c],expected.refraction[c],"frozen stock scalar optics chooses same native source/refraction texel",0);
                // Frozen source Fresnel uses scale=0, offset=.4, three equal
                // wave factors; df2.x=3*.4^2, df2.y=.4. The independent
                // default cube is constant .1/.2/.3 and volume weight cancels.
                const float reflection=(.1f*static_cast<float>(c+1))*(3*.4f*.4f)*.4f;
                base::close(result.water.terms[2][at+c],reflection,"independent constant default-only stock radiance/Fresnel oracle",old::halfBound(reflection)+base::arithmeticBound(1.f,24));
                reflected+=result.water.terms[2][at+c]>.001f;
                const float color=base::stockColor(expected,result.water,at,c);
                base::close(result.water.color[0][at+c],color,"frozen terminal stock optical RGB mix with default-only bank",old::halfBound(color)+base::arithmeticBound(3.f,20));
            }
            base::close(result.water.terms[1][at+3],3*.4f*.4f,"independent stock constant Fresnel",base::arithmeticBound(1.f,24));
            base::close(result.water.terms[2][at+3],.4f,"independent stock constant radiance factor",base::arithmeticBound(1.f,24));
        }
        V4 expected{}; for(unsigned c=0;c<4;++c) expected[c]=result.checkpoint.color[0][at+c];
        float depth=result.checkpoint.depth[n];
        if(covered&&.75f<=depth) { for(unsigned c=0;c<4;++c) expected[c]=result.water.color[0][at+c]; depth=.75f; ++accepted; }
        else if(covered) ++blocked;
        for(unsigned c=0;c<4;++c) base::close(result.final.color[0][at+c],expected[c],"same-pixel final native water depth composition independent complete-image oracle",old::halfBound(expected[c]));
        base::close(result.final.depth[n],depth,"native water composition preserves pre-alpha depth and writes accepted water depth",base::arithmeticBound(1.f,8));
    }
    require(reflected>0&&accepted>0&&blocked>0,"default radiance/no-local source and depth occlusion are nonvacuous");
    require(SUCCEEDED(composer.recycle()),"default-only compositor resources retired after fence");
    water.reset(); require(maskLife.expired()&&hazeLife.expired(),"default-only native producer lifetimes end after retired consumer");
    return result;
}
static void gpu(ID3D12Device* device,ID3D12CommandQueue* queue) {
    uploads(device,queue); admission(device,queue); unsigned cases=0;
    for(bool production:{false,true}) for(int classic:{0,1}) for(bool haze:{false,true}) {
        const auto emptyResult=draw(device,queue,classic,false,haze,production);
        const auto nonemptyResult=draw(device,queue,classic,true,haze,production);
        require(emptyResult.water.color==nonemptyResult.water.color&&emptyResult.water.terms==nonemptyResult.water.terms&&
            emptyResult.water.depth==nonemptyResult.water.depth&&emptyResult.final.color==nonemptyResult.final.color&&
            emptyResult.final.depth==nonemptyResult.final.depth,"empty and real-unused local banks leave all water MRT/optical terms/composited native pixels bit-identical");
        ++cases;
        std::cout<<"[PASS] Native default-only complete-image case production="<<production<<" classic="<<classic<<" haze="<<haze
            <<": owned native scene/mask/four maps, frozen stock optics/default-radiance/haze oracles and unused-local exact identity"<<std::endl;
    }
    std::cout<<"[PASS] Default-only native water GPU complete-image paired cases="<<cases<<std::endl;
}
}
int main(int argc,char** argv) {
    empty_local_test::cpu();
    if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"only supported test option is --cpu-only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 debug layer required"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++index) {
        DXGI_ADAPTER_DESC1 desc{}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"actual hardware metadata");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"actual hardware adapter required"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages)),"owned D3D12 info queue"); base::debugMessages=messages.Get();
    D3D12_COMMAND_QUEUE_DESC queueDesc{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue))),"bounded actual native water queue");
    empty_local_test::gpu(device.Get(),queue.Get()); old::checkDebug(messages.Get()); return 0;
}
