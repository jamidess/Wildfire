// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Native pre-water checkpoint -> optics -> depth-aware composition, on one list.
// Point cases have a scalar GLSL refraction/fade/reconstruction oracle using
// checked native source pixels and independently constructed exclusion bytes.
// Unchanged direct/reflection terms are observed inputs, not an independent
// lighting oracle. Linear filtering is an imported-renderer parity control.
#define NOMINMAX
#include <windows.h>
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
#include "../firedodo_native_water_renderer.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_alpha_blend_scene.h"
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_native_resolved_scene_queue.h"
#include "../firedodo_native_water_scene_inputs.h"
#include "../firedodo_native_water_exclusion.h"
#include "../firedodo_native_water_exclusion_scene.h"
#include "../firedodo_native_water_scene_recorder.h"

// Reuse the coupled camera and independent GLSL optics oracle, not its main.
// Every dependency is included globally first so its namespace stays intact.
namespace reused_raster_fixture {
#include "firedodo_native_water_raster_coverage_test.cpp"
}
namespace base=reused_raster_fixture;
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
using V4=std::array<float,4>;
constexpr unsigned side=base::side;
static void require(bool ok,const char* label) { base::require(ok,label); }

struct BytesReadback {
    Com<ID3D12Resource> buffer;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes=0;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* source)
    {
        const auto desc=source->GetDesc();
        require(desc.Format==DXGI_FORMAT_R8_UNORM&&desc.Width==side&&desc.Height==side,"read native R8 mask format/extent");
        device->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC target{}; target.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        target.Width=bytes; target.Height=1; target.DepthOrArraySize=target.MipLevels=1;
        target.SampleDesc.Count=1; target.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&target,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&buffer))),"owned R8 readback staging");
        D3D12_TEXTURE_COPY_LOCATION src{},dst{}; src.pResource=source;
        src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; dst.pResource=buffer.Get();
        dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint=footprint;
        list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
    }
    std::vector<unsigned char> copy() const
    {
        void* mapped=nullptr; const D3D12_RANGE range{0,static_cast<SIZE_T>(bytes)};
        require(SUCCEEDED(buffer->Map(0,&range,&mapped)),"retired R8 readback map");
        std::vector<unsigned char> result(side*side);
        for(unsigned y=0;y<side;++y) std::memcpy(result.data()+y*side,
            static_cast<const unsigned char*>(mapped)+footprint.Offset+y*footprint.Footprint.RowPitch,side);
        const D3D12_RANGE empty{0,0}; buffer->Unmap(0,&empty); return result;
    }
};
struct SceneReadback {
    CloudReadback color,depth;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* c,ID3D12Resource* z,
        D3D12_RESOURCE_STATES cs=D3D12_RESOURCE_STATE_RENDER_TARGET,
        D3D12_RESOURCE_STATES zs=D3D12_RESOURCE_STATE_DEPTH_WRITE,bool restore=true)
    {
        if(cs!=D3D12_RESOURCE_STATE_COPY_SOURCE) base::transition(list,c,cs,D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(zs!=D3D12_RESOURCE_STATE_COPY_SOURCE) base::transition(list,z,zs,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(color.create(device,c,side,side))&&SUCCEEDED(color.record(list,c))&&
            SUCCEEDED(depth.create(device,z,side,side))&&SUCCEEDED(depth.record(list,z)),"copy whole native color/depth generation");
        if(restore) {
            if(cs!=D3D12_RESOURCE_STATE_COPY_SOURCE) base::transition(list,c,D3D12_RESOURCE_STATE_COPY_SOURCE,cs);
            if(zs!=D3D12_RESOURCE_STATE_COPY_SOURCE) base::transition(list,z,D3D12_RESOURCE_STATE_COPY_SOURCE,zs);
        }
    }
    base::Output copy() const
    {
        base::Output result;
        require(SUCCEEDED(color.copyRgba32f(result.color[0]))&&SUCCEEDED(depth.copyR32f(result.depth)),"decode retired native source pair"); return result;
    }
};
struct ExclusionQuad {
    unsigned left,top,right,bottom;
    float z,value;
    std::array<WaterExclusionVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    WaterExclusionDrawState state;
    ExclusionQuad(unsigned l,unsigned t,unsigned r,unsigned b,float depth,float mask):
        left(l),top(t),right(r),bottom(b),z(depth),value(mask)
    {
        const float x0=2.f*l/side-1,x1=2.f*r/side-1,y0=1-2.f*t/side,y1=1-2.f*b/side;
        vertices[0].position={{x0,y1,z}}; vertices[1].position={{x0,y0,z}};
        vertices[2].position={{x1,y1,z}}; vertices[3].position={{x1,y0,z}};
        state.value=value;
    }
    WaterExclusionDrawSource source(Id id) const
    {
        WaterExclusionDrawSource result; result.resource=id; result.revision=1;
        result.vertices=vertices.data(); result.vertexCount=vertices.size();
        result.indices=indices.data(); result.indexCount=indices.size(); result.state=state; return result;
    }
};
static std::vector<ExclusionQuad> exclusionTape()
{
    return {{2,2,14,14,.75f,1},{8,2,14,14,.5f,1},
        {6,3,11,7,.7f,0},{3,4,5,12,.25f,0},{5,8,7,12,.9f,0},
        {10,9,13,13,.5f,0},{0,0,2,2,.6f,0}};
}
struct ExclusionOracle { std::vector<unsigned char> mask; std::vector<float> depth; };
static ExclusionOracle exclusionOracle(const std::vector<ExclusionQuad>& tape)
{
    ExclusionOracle result; result.mask.assign(side*side,255); result.depth.assign(side*side,1);
    for(const auto& draw:tape) for(unsigned y=draw.top;y<draw.bottom;++y) for(unsigned x=draw.left;x<draw.right;++x) {
        const unsigned n=y*side+x;
        if(!draw.state.depthTest||draw.z<=result.depth[n]) {
            result.mask[n]=draw.value==1?255:0;
            if(draw.state.depthTest&&draw.state.depthWrite) result.depth[n]=draw.z;
        }
    }
    return result;
}
static std::unique_ptr<WaterExclusionRenderer> exclusionRenderer(ID3D12Device* device,bool empty=false)
{
    auto tape=exclusionTape(); std::vector<WaterExclusionDrawSource> sources;
    for(unsigned n=0;n<tape.size();++n) sources.push_back(tape[n].source(1900+n));
    WaterExclusionSnapshot snapshot;
    require(snapshot.capture({703,1,1910,1},{side,side},empty?nullptr:sources.data(),empty?0:sources.size())==GrassCheck::Ready,
        "deep own complete native water planes/invisible exclusion tape");
    auto result=std::make_unique<WaterExclusionRenderer>(); std::string diagnostic;
    const HRESULT hr=result->create(device,snapshot,&diagnostic);
    if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&result->ready()&&!result->recorded(),"create native R8/private-D32 exclusion raster");
    // The actual renderer cannot rely on any caller vertex/index/state/snapshot.
    for(auto& quad:tape) { for(auto& vertex:quad.vertices) vertex.position.fill(99); quad.indices.fill(99); quad.state.value=0; }
    snapshot={}; return result;
}
static void exclusionCases(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    for(bool empty:{false,true}) {
        auto renderer=exclusionRenderer(device,empty); CloudCommandContext commands;
        require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"exclusion same-list command context");
        require(SUCCEEDED(renderer->record(device,commands.list()))&&renderer->recorded(),"actual exclusion ordered raster without submission/wait");
        BytesReadback mask; CloudReadback z;
        base::transition(commands.list(),renderer->texture(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        mask.record(device,commands.list(),renderer->texture());
        base::transition(commands.list(),renderer->texture(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        require(SUCCEEDED(z.create(device,renderer->depthOutput(),side,side))&&SUCCEEDED(z.record(commands.list(),renderer->depthOutput())),"private exclusion depth readback");
        require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"retire exclusion producer and readback");
        const auto expected=exclusionOracle(empty?std::vector<ExclusionQuad>{}:exclusionTape()); std::vector<float> actualZ;
        require(mask.copy()==expected.mask&&SUCCEEDED(z.copyR32f(actualZ))&&actualZ==expected.depth,"all mask bytes/private depth equal independent near/far/equality tape oracle");
        if(!empty) {
            require(expected.mask[4*side+7]==0&&expected.mask[4*side+9]==255&&
                expected.mask[10*side+6]==255&&expected.mask[10*side+11]==0,"decisive near/far and exact LEQUAL tie controls");
        }
    }
    WaterExclusionSnapshot packet; auto quad=exclusionTape().front(); auto source=quad.source(1900);
    require(packet.capture({703,1,1910,1},{side,side},&source,1)==GrassCheck::Ready,"valid exclusion CPU admission");
    quad.indices[5]=4;
    require(packet.capture({703,1,1910,1},{side,side},&source,1)==GrassCheck::InvalidData&&!packet.ready()&&packet.draws().empty(),"out-of-bounds exclusion capture atomic-clear failure");
    quad.indices[5]=1; quad.vertices[2].position[0]=std::numeric_limits<float>::quiet_NaN();
    require(packet.capture({703,1,1910,1},{side,side},&source,1)==GrassCheck::InvalidData&&!packet.ready(),"nonfinite exclusion vertex rejects without stale generation");
    std::cout<<"[PASS] Native exclusion: clear-white/empty, actual private-depth water planes/invisible tape, near/far/ties, owned caller destruction and exact complete-image mask/depth oracle"<<std::endl;
}

static WaterShadowSnapshot parameterOnly(const WaterShadowSnapshot& source)
{
    std::array<Extent,4> extents{};
    for(unsigned n=0;n<4;++n) extents[n]={source.cascades()[n].width,source.cascades()[n].height};
    WaterShadowSnapshot result;
    require(result.captureParameters(source.frame(),source.revision(),extents,source.matrices(),source.clip(),
        source.sunDirection(),source.moonDirection(),source.resolution(),source.bias(),source.offset(),
        source.sunUp(),source.contactShadows(),source.replaceShadows(),source.penumbra(),source.projection(),
        source.inverseProjection())==WaterShadowCheck::Ready&&!result.hasDepth(),"parameter-only water camera without imported depth maps");
    return result;
}
static std::unique_ptr<DirectionalShadowRenderer> neutralShadows(ID3D12Device* device,ID3D12GraphicsCommandList* list)
{
    DirectionalShadowParameters parameters; parameters.identity={703,1,1950,1}; parameters.enabled=false;
    std::array<DirectionalShadowCascadeSource,4> cascades{}; for(auto& c:cascades) c.complete=true;
    DirectionalShadowSnapshot source;
    require(source.capture(parameters,cascades)==GrassCheck::Ready,"native neutral four-map ownership without imported masks");
    auto result=std::make_unique<DirectionalShadowRenderer>(); std::string diagnostic;
    require(SUCCEEDED(result->create(device,source,&diagnostic))&&SUCCEEDED(result->record(list)),"record actual native four-map neutral producer on caller list");
    return result;
}
static WaterSceneSampling sampling(bool linear=false)
{
    WaterSceneSampling result; result.captured=true;
    for(auto& sampler:result.samplers) sampler.filter=linear?WaterSceneFilter::Linear:WaterSceneFilter::Point;
    return result;
}
static std::unique_ptr<NativeWaterSceneRecorder> nativeWater(ID3D12Device* device,base::Fixture& f,
    const NativeWaterSceneInputs& inputs,const DirectionalShadowRenderer& shadows,
    std::shared_ptr<WaterExclusionRenderer> exclusion,bool terms)
{
    auto result=std::make_unique<NativeWaterSceneRecorder>(); std::string diagnostic;
    const auto shadow=parameterOnly(f.shadow); HRESULT hr;
    { base::BaselineScope scope(true);
      hr=result->create(device,f.config,f.source,f.view,inputs,&diagnostic,&f.lighting,&f.probe,
        &f.local,&f.volume,true,&f.irradiance,&shadow,false,&shadows,std::move(exclusion),terms); }
    if(FAILED(hr)) std::cerr<<"native water create="<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&result->ready()&&!result->recorded()&&result->sceneUploadCount()==0&&
        result->nativeDirectionalShadows()&&result->shadowDepthUploadCount()==0,"native water owns native scene/mask/four-map inputs with zero scene/depth uploads");
    return result;
}
static std::vector<V4> backgroundPixels()
{
    std::vector<V4> pixels(side*side);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x)
        pixels[y*side+x]={{.08f+.07f*x,.1f+.04f*y,.2f+.011f*(x+3*y),1}};
    // A signed float texture source with a genuinely HDR decoded red corner.
    pixels[(side-1)*side+side-1][0]=1.4f; return pixels;
}
static std::vector<V4> prePixels()
{
    std::vector<V4> pixels(side*side);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x)
        pixels[y*side+x]={{.9f,.2f,.08f,x>=2&&x<7&&y>=3&&y<13?.5f:0.f}};
    return pixels;
}
static float halfBound(float value)
{
    // Four endpoint half-ULPs cover the two independently stored producer/
    // composition endpoints; no image-wide percentage or arbitrary epsilon.
    if(value==0) return std::ldexp(1.f,-22);
    int exponent=0; std::frexp(std::abs(value),&exponent);
    return 4*std::ldexp(1.f,(std::max)(-24,exponent-11));
}
static void checkPre(const base::Output& actual)
{
    const auto bg=backgroundPixels(),pre=prePixels(); unsigned hdr=0,decisiveTwice=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const unsigned n=y*side+x,gl=(side-1-y)*side+x; V4 expected{};
        for(unsigned k=0;k<3;++k) expected[k]=base::linear(bg[gl][k]); expected[3]=0;
        const bool foreground=pre[gl][3]>.01f;
        if(foreground) {
            const auto once=base::blend(pre[gl],expected),twice=base::blend(pre[gl],once);
            for(unsigned k=0;k<3;++k) decisiveTwice+=std::abs(once[k]-twice[k])>halfBound(once[k]);
            expected=once;
        }
        for(unsigned k=0;k<4;++k) base::close(actual.color[0][n*4+k],expected[k],"actual native producer equals stock fullbright decode/blend once",halfBound(expected[k]));
        base::close(actual.depth[n],foreground?.5f:.97f,"actual source cutout card uses native D32 independently of water",2e-7f);
        hdr+=actual.color[0][n*4]>1;
    }
    require(hdr>0&&decisiveTwice>0,"actual native checkpoint is HDR/asymmetric and rejects duplicated pre-alpha blend");
}
static base::OpticalScene importedReference(const base::Output& source,const ExclusionOracle& mask,WaterSceneSampling state)
{
    base::OpticalScene result; result.rgba.resize(side*side*4); result.scene.depth.resize(side*side);
    std::vector<float> excluded(side*side);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const unsigned gl=y*side+x,native=(side-y-1)*side+x;
        for(unsigned k=0;k<4;++k) result.rgba[gl*4+k]=source.color[0][native*4+k];
        result.scene.depth[gl]=source.depth[native]; excluded[gl]=mask.mask[native]/255.f;
    }
    require(result.scene.packet.capture(703,1,side,side,result.rgba,result.scene.depth,std::move(excluded),state)==WaterSceneCheck::Ready,
        "test-only imported reference explicitly converts native top rows to original GL bottom rows");
    return result;
}
static void compareOptics(const base::Output& actual,const base::Output& diagnostic,const base::OpticalScene& scene,
    const ExclusionOracle& mask,float eye,bool shoreline)
{
    unsigned blocked=0,lit=0,wrongFlip=0,warped=0,guarded=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const unsigned n=y*side+x,at=n*4; const bool covered=x>=2&&x<14&&y>=2&&y<14;
        base::close(actual.depth[n],covered?.75f:1.f,"native checkpoint water geometry uses unchanged raster depth",covered?base::arithmeticBound(.75f,8):0);
        base::close(actual.color[0][at+3],covered?1.f:0.f,"native exclusion affects optics without inventing triangle coverage holes",0);
        if(!covered) continue;
        const float ndcX=2*(float(x)+.5f)/side-1,ndcY=1-2*(float(y)+.5f)/side;
        const unsigned sx=base::point(.5f+.5f*ndcX/.7f),sy=base::point(.5f+.5f*ndcY/.7f);
        auto pointScene=scene; pointScene.mask=mask.mask[(side-sy-1)*side+sx]/255.f;
        const auto expected=base::stockOptics(pointScene,x,y,eye,shoreline);
        blocked+=pointScene.mask==0; lit+=pointScene.mask==1;
        guarded+=expected.warpGuard; warped+=!expected.warpGuard;
        base::close(actual.terms[0][at+3],expected.refraction[3],"native exclusion + same camera reference reconstruction matches stock fade",base::arithmeticBound(expected.refraction[3],6));
        for(unsigned k=0;k<3;++k) {
            base::close(actual.terms[0][at+k],expected.refraction[k],"native top-left point refraction matches independently reconstructed stock GL optical sample",0);
            const float color=base::stockColor(expected,actual,at,k);
            base::close(actual.color[0][at+k],color,"native scene terminal RGB matches stock scalar mix",halfBound(color)+base::arithmeticBound(3.f,20));
            base::close(actual.color[0][at+k],diagnostic.color[0][at+k],"native source resources preserve original imported optical RGB",halfBound(color)+base::arithmeticBound(3.f,20));
            wrongFlip+=std::abs(expected.refraction[k]-scene.rgba[((side-sy-1)*side+sx)*4+k])>halfBound(expected.refraction[k]);
        }
    }
    require(blocked>0&&lit>0&&wrongFlip>0&&guarded>0&&warped>0,"native mask/orientation/depth reconstruction are discriminating full-image controls");
}
static void checkContinuation(const base::Output& final,const base::Output& before,const base::Output& water,bool clearGlow)
{
    unsigned accepted=0,blocked=0,postAccepted=0;
    for(unsigned n=0;n<side*side;++n) {
        V4 expected{}; for(unsigned k=0;k<4;++k) expected[k]=before.color[0][n*4+k]; float z=before.depth[n];
        if(water.color[0][n*4+3]>0&&water.depth[n]<=z) {
            for(unsigned k=0;k<4;++k) expected[k]=water.color[0][n*4+k]; if(clearGlow) expected[3]=0;
            z=water.depth[n]; ++accepted;
        } else if(water.color[0][n*4+3]>0) ++blocked;
        if(.85f<=z) { expected=base::blend({{.05f,.1f,.7f,.5f}},expected); ++postAccepted; }
        for(unsigned k=0;k<4;++k) base::close(final.color[0][n*4+k],expected[k],"same-list checkpoint -> water LEQUAL -> post alpha complete-image oracle",halfBound(expected[k]));
        base::close(final.depth[n],z,"same-list continuation preserves pre-alpha depth and writes water depth",2e-7f);
    }
    require(accepted>0&&blocked>0&&postAccepted>0,"water actual same-pixel occlusion and later alpha are nonvacuous");
}
static void continuationCases(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    struct Case { bool shoreline,clearGlow,linear; };
    const Case cases[]={{false,false,false},{false,true,false},{true,false,false},{true,true,false},{false,false,true}};
    for(const auto& test:cases) {
        const bool shoreline=test.shoreline,clearGlow=test.clearGlow;
        const float eye=97; base::Fixture f; base::configure(f,.75f,eye);
        f.source=base::shorelineSource(f.source,shoreline); f.config.layout=CloudTargetLayout::ViewerHDR;
        f.config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
        CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"single scene list begin");
        auto shadows=neutralShadows(device,commands.list());
        std::shared_ptr<WaterExclusionRenderer> exclusion=exclusionRenderer(device);
        const std::weak_ptr<WaterExclusionRenderer> exclusionLife=exclusion;
        NativeWaterSceneInputs inputs; require(SUCCEEDED(inputs.capture(device,703,1,{side,side},exclusion->texture(),sampling(test.linear))),"own native mask before recording exclusion");
        auto water=nativeWater(device,f,inputs,*shadows,exclusion,true); inputs={}; exclusion.reset();
        require(!exclusionLife.expired(),"water recorder owns exclusion producer/geometry through its consuming fence");
        base::Target target; target.create(device,{},1); target.clear(commands.list());
        base::Card background(2000,.97f,backgroundPixels(),true),before(2010,.5f,prePixels(),true),after(2020,.85f,{{{.05f,.1f,.7f,.5f}}},false);
        AlphaBlendSceneRecorder opaque,pre,post; base::createCard(device,background,opaque); base::createCard(device,before,pre); base::createCard(device,after,post);
        require(SUCCEEDED(opaque.record(commands.list(),target.color.Get(),target.depth.Get(),side,side))&&
            SUCCEEDED(pre.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"actual native asymmetric HDR opaque and depth-writing pre alpha record once");
        SceneReadback beforeRead,afterRead;
        beforeRead.record(device,commands.list(),target.color.Get(),target.depth.Get());
        { base::BaselineScope scope(false); require(SUCCEEDED(water->record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"native water samples same-list checkpoint without imported scene pixels or private submit/wait"); }
        require(water->recorded()&&pre.recorded()&&!exclusionLife.expired()&&exclusionLife.lock()->recorded(),"mask and prealpha each recorded once in native continuation");
        afterRead.record(device,commands.list(),target.color.Get(),target.depth.Get());
        SceneReadback waterRead;
        waterRead.record(device,commands.list(),water->outputColor(),water->outputDepth(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        std::array<CloudReadback,5> terms;
        for(unsigned n=0;n<5;++n) require(SUCCEEDED(terms[n].create(device,water->termOutput(n),side,side))&&
            SUCCEEDED(terms[n].record(commands.list(),water->termOutput(n))),"same-list production water terms readback");
        WaterSceneComposer composer; require(SUCCEEDED(composer.create(device))&&
            SUCCEEDED(composer.record(commands.list(),water->outputColor(),target.color.Get(),side,side,clearGlow,water->outputDepth(),target.depth.Get())),"actual native water output pair composed against source checkpoint D32");
        require(SUCCEEDED(post.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"actual post alpha consumes water-written shared depth");
        SceneReadback finalRead; finalRead.record(device,commands.list(),target.color.Get(),target.depth.Get());
        target={}; shadows.reset(); f={};
        require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"one submission retires opaque/prealpha/exclusion/water/composer/postalpha consumers after caller destruction");
        const auto beforePixels=beforeRead.copy(),sourceAfter=afterRead.copy(),final=finalRead.copy(); auto waterPixels=waterRead.copy();
        require(beforePixels.color[0]==sourceAfter.color[0]&&beforePixels.depth==sourceAfter.depth,"native water source RGB/depth remain bit-identical and source states restored"); checkPre(beforePixels);
        for(unsigned n=0;n<5;++n) require(SUCCEEDED(terms[n].copyRgba32f(waterPixels.terms[n])),"decode native water terms after terminal fence");
        checkContinuation(final,beforePixels,waterPixels,clearGlow);
        // The scalar GLSL oracle is evaluated using independently constructed
        // exclusion bytes, actual checked native producer pixels and camera.
        // The imported renderer is a control, never a production input.
        base::Fixture reference; base::configure(reference,.75f,eye); reference.source=base::shorelineSource(reference.source,shoreline);
        reference.config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
        const auto oracle=exclusionOracle(exclusionTape()); const auto scene=importedReference(beforePixels,oracle,sampling(test.linear));
        const auto imported=base::render(reference,scene.scene,device,queue,WaterColorOutput::RasterCoverage);
        if(!test.linear) compareOptics(waterPixels,imported,scene,oracle,eye,shoreline);
        else {
            require(waterPixels.depth==imported.depth,"linear native sampling never changes raster coverage/depth"); unsigned decisiveFlip=0;
            for(unsigned n=0;n<side*side;++n) for(unsigned k=0;k<4;++k) {
                const unsigned at=n*4+k;
                const float expected=imported.color[0][at];
                // Both source generations have exactly the checked half-float
                // values. Bound the two stored half endpoints and finite
                // float arithmetic; do not waive a changed sampled texel.
                base::close(waterPixels.color[0][at],expected,"native UV flip with captured linear scene/depth/mask samplers matches imported optics",
                    halfBound(expected)+base::arithmeticBound(3.f,20));
                if(k<3&&n/side>=2&&n/side<14&&n%side>=2&&n%side<14)
                    decisiveFlip+=std::abs(expected-imported.color[0][((side-1-n/side)*side+n%side)*4+k])>halfBound(expected);
            }
            require(decisiveFlip>0,"linear sampler orientation control has asymmetric optical output");
        }
        require(SUCCEEDED(composer.recycle()),"composer source generation released only after final fence");
        water.reset(); require(exclusionLife.expired(),"water retirement releases sole exclusion owner after GPU fence");
        std::cout<<"[PASS] Native scene continuation shoreline="<<shoreline<<" clearGlow="<<clearGlow<<" linear="<<test.linear
            <<": asymmetric HDR/D32 source, "<<(test.linear?"imported-renderer linear-filter parity control":"independent scalar GLSL point refraction/reconstruction oracle")
            <<", native mask, no duplicate prealpha, source restoration and same-list depth composition/postalpha"<<std::endl;
    }
}

static void inputAdmission(ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue)
{
    std::shared_ptr<WaterExclusionRenderer> exclusion=exclusionRenderer(device,true);
    base::Target native,other,shortTarget,alien;
    native.create(device); other.create(device); shortTarget.create(device,{},1,8); alien.create(foreign);
    NativeWaterSceneInputs packet;
    require(SUCCEEDED(packet.capture(device,703,1,{side,side},exclusion->texture(),sampling()))&&
        packet.ready()&&!packet.bound()&&packet.frame()==703&&packet.revision()==1&&
        packet.matchesDevice(device)&&!packet.matchesDevice(foreign),"native input capture owns exact frame/extent/device/mask generation");
    auto reject=[&](ID3D12Device* dev,ID3D12Resource* color,ID3D12Resource* depth) {
        require(packet.preflight(dev,color,depth)==E_INVALIDARG&&packet.bind(dev,color,depth)==E_INVALIDARG&&!packet.bound(),
            "invalid native source rejected before descriptor binding and ownership publication");
    };
    reject(device,nullptr,native.depth.Get()); reject(device,native.color.Get(),nullptr);
    reject(device,native.color.Get(),native.color.Get()); reject(device,exclusion->texture(),native.depth.Get());
    reject(device,native.color.Get(),exclusion->texture()); reject(device,shortTarget.color.Get(),native.depth.Get());
    reject(device,native.color.Get(),shortTarget.depth.Get()); reject(device,alien.color.Get(),native.depth.Get());
    reject(device,native.color.Get(),alien.depth.Get()); reject(foreign,native.color.Get(),native.depth.Get());
    require(SUCCEEDED(packet.bind(device,native.color.Get(),native.depth.Get()))&&packet.bound()&&
        packet.color()==native.color.Get()&&packet.depth()==native.depth.Get()&&
        packet.preflight(device,other.color.Get(),other.depth.Get())==E_INVALIDARG,
        "valid retry binds exact source generation and cannot silently replace it");
    require(packet.capture(device,0,1,{side,side},exclusion->texture(),sampling())==E_INVALIDARG&&!packet.ready()&&!packet.bound(),
        "late malformed recapture clears all previously owned inputs atomically");
    auto invalidSampling=sampling(); invalidSampling.samplers[1].filter=static_cast<WaterSceneFilter>(99);
    require(packet.capture(device,703,1,{side,side},exclusion->texture(),invalidSampling)==E_INVALIDARG&&!packet.ready(),"invalid native sampler rejects before resource allocation");
    require(packet.capture(device,703,1,{side,side},native.color.Get(),sampling())==E_INVALIDARG&&!packet.ready(),"native exclusion requires actual R8 render target");
    require(SUCCEEDED(packet.capture(device,703,1,{side,side},exclusion->texture(),sampling())),"valid capture retries after all negative controls");
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native resource admission command context");
    auto shadows=neutralShadows(device,commands.list()); base::Fixture f; base::configure(f,.75f);
    f.config.layout=CloudTargetLayout::ViewerHDR; f.config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
    auto water=nativeWater(device,f,packet,*shadows,nullptr,false);
    auto rejectRecord=[&](ID3D12Resource* color,ID3D12Resource* depth,unsigned size=side) {
        require(water->record(commands.list(),color,depth,size,size)==E_INVALIDARG&&water->ready()&&!water->recorded(),
            "native recorder wrong generation/alias/extent/device rejects before attempted flag and commands");
    };
    rejectRecord(nullptr,native.depth.Get()); rejectRecord(native.color.Get(),nullptr);
    rejectRecord(native.color.Get(),native.color.Get()); rejectRecord(water->outputColor(),native.depth.Get());
    rejectRecord(native.color.Get(),water->outputDepth()); rejectRecord(native.color.Get(),water->output(1));
    rejectRecord(shortTarget.color.Get(),native.depth.Get()); rejectRecord(native.color.Get(),shortTarget.depth.Get());
    rejectRecord(alien.color.Get(),native.depth.Get()); rejectRecord(native.color.Get(),alien.depth.Get());
    rejectRecord(native.color.Get(),native.depth.Get(),8);
    NativeWaterSceneInputs stale; require(SUCCEEDED(stale.capture(device,704,1,{side,side},exclusion->texture(),sampling())),"otherwise valid stale frame packet");
    NativeWaterSceneRecorder rejected; const auto shadow=parameterOnly(f.shadow);
    require(rejected.create(device,f.config,f.source,f.view,stale,nullptr,&f.lighting,&f.probe,&f.local,&f.volume,true,
        &f.irradiance,&shadow,false,shadows.get())==E_INVALIDARG&&!rejected.ready(),"native water factory rejects actual source/sampler frame mismatch");
    auto rejectCreate=[&](const TerrainPipelineConfig& config,const WaterFrameView& view,std::shared_ptr<WaterExclusionRenderer> producer=nullptr) {
        NativeWaterSceneRecorder bad;
        require(bad.create(device,config,f.source,view,packet,nullptr,&f.lighting,&f.probe,&f.local,&f.volume,true,
            &f.irradiance,&shadow,false,shadows.get(),std::move(producer))==E_INVALIDARG&&!bad.ready(),
            "native recorder rejects incompatible layout/format/coverage clear or reused owned producer before allocation");
    };
    auto badConfig=f.config; badConfig.layout=CloudTargetLayout::FloatDiagnostic; rejectCreate(badConfig,f.view);
    badConfig=f.config; badConfig.colorFormat=DXGI_FORMAT_R32G32B32A32_FLOAT; rejectCreate(badConfig,f.view);
    auto badView=f.view; badView.clear[3]=1; rejectCreate(f.config,badView);
    require(SUCCEEDED(exclusion->record(commands.list())),"record independently owned clear-white native mask");
    rejectCreate(f.config,f.view,exclusion);
    native.clear(commands.list());
    { base::BaselineScope scope(false); require(SUCCEEDED(water->record(commands.list(),native.color.Get(),native.depth.Get(),side,side)),"valid recorder retry after all resource admissions on original states"); }
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"retire valid admission retry");
    std::cout<<"[PASS] Native water input packet/recorder: frame/sampler/format/device/extent/alias admission, atomic recapture, exact bound generation and command-free failures followed by valid retry"<<std::endl;
}

struct WaterAdmissionProxy final : WaterSceneRecording {
    WaterSceneRecording& source; bool stale=false,wrongExtent=false,wrongDevice=false;
    explicit WaterAdmissionProxy(WaterSceneRecording& original):source(original) {}
    bool ready() const override { return source.ready(); }
    bool recorded() const override { return source.recorded(); }
    bool matchesDevice(ID3D12Device* d) const override { return !wrongDevice&&source.matchesDevice(d); }
    Id frame() const override { return source.frame()+(stale?1:0); }
    Extent extent() const override { return wrongExtent?Extent{8,8}:source.extent(); }
    HRESULT preflight(ID3D12Resource* c,ID3D12Resource* z) const override { return source.preflight(c,z); }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* c,ID3D12Resource* z,unsigned w,unsigned h) override
        { return source.record(list,c,z,w,h); }
    ID3D12Resource* outputColor() const override { return source.outputColor(); }
    ID3D12Resource* outputDepth() const override { return source.outputDepth(); }
};
static void queueCase(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    base::Card black(2100,.97f,{{{0,0,0,1}}},true),before(2110,.5f,prePixels(),true),after(2120,.85f,{{{.05f,.1f,.7f,.5f}}},false);
    auto draw=black.source().geometry; GrassSnapshot packet;
    require(packet.capture({703,1,2130,1},&draw,1)==GrassCheck::Ready,"queue owns actual native opaque source");
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR;
    GrassRenderer opaque; std::string diagnostic;
    { base::BaselineScope scope(true); require(SUCCEEDED(opaque.create(device,queue,config,packet,&diagnostic,TexturedMeshMode::OpaqueSimple)),"queue native opaque G-buffer create"); }
    { base::BaselineScope scope(false); require(SUCCEEDED(opaque.record(packet,black.view())),"actual queue opaque depth raster"); }
    TerrainOutputSnapshot output; require(SUCCEEDED(opaque.snapshot(output))&&SUCCEEDED(opaque.submit())&&SUCCEEDED(opaque.wait(30000)),"retire actual native opaque G-buffer");
    Frame frame; frame.number=703; frame.reset=Reset::FirstFrame; frame.preExposure=1;
    TerrainSceneFrameOwner owner; TerrainSceneInput geometryInput;
    require(owner.adopt(std::move(output),frame,{side,side},geometryInput,Opaque),"own opaque scene generation");
    CloudCommandContext preparation; require(SUCCEEDED(preparation.create(device,queue))&&SUCCEEDED(preparation.begin()),"native queue preparation list");
    TerrainDeferredSceneFrame deferred; TerrainLightingDiagnosticFrame lit;
    { base::BaselineScope samplerScope(true); base::BaselineScope clearScope(false);
      require(SUCCEEDED(deferred.record(device,preparation.list(),geometryInput))&&
        SUCCEEDED(lit.record(device,preparation.list(),deferred,TerrainLightingParameters{},&diagnostic)),"actual native geometry lighting"); }
    TerrainLitSceneInput litInput; LitSceneLayerSet geometry;
    require(litInput.bind(lit,deferred)&&geometry.add(litInput),"typed native geometry depth/color generation");
    std::array<base::Target,4> skyTargets; std::array<ID3D12Resource*,4> skyPlanes{};
    for(unsigned n=0;n<4;++n) { skyTargets[n].create(device); skyTargets[n].clear(preparation.list()); skyTargets[n].readState(preparation.list()); skyPlanes[n]=skyTargets[n].color.Get(); }
    CloudOutputSnapshot sky; require(SUCCEEDED(sky.create(device,skyPlanes.data(),4))&&SUCCEEDED(sky.record(preparation.list(),skyPlanes.data(),4)),"native sky snapshot source");
    SpecialSceneInput special(frame,{side,side}); require(special.add(SpecialSourceKind::SkyHaze,sky,703,{side,side}),"typed native sky");
    auto shadows=neutralShadows(device,preparation.list());
    require(SUCCEEDED(preparation.submit())&&SUCCEEDED(preparation.wait(30000)),"retire geometry/sky/map preparation");
    std::shared_ptr<WaterExclusionRenderer> exclusion=exclusionRenderer(device); const std::weak_ptr<WaterExclusionRenderer> life=exclusion;
    NativeWaterSceneInputs inputs; require(SUCCEEDED(inputs.capture(device,703,1,{side,side},exclusion->texture(),sampling())),"queue owns new native mask generation before checkpoint");
    base::Fixture f; base::configure(f,.75f,97); f.config.layout=CloudTargetLayout::ViewerHDR;
    f.config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
    auto water=nativeWater(device,f,inputs,*shadows,exclusion,false); inputs={}; exclusion.reset(); shadows.reset();
    AlphaBlendSceneRecorder pre,post; base::createCard(device,before,pre); base::createCard(device,after,post);
    Submission timeline; CopySceneResolver resolver; ResolvedSceneQueue resolved; const Config whole={{side,side},{side,side}};
    require(SUCCEEDED(timeline.create(device,queue))&&SUCCEEDED(resolved.create(device,timeline,resolver,whole,1)),"actual native continuation queue/ring");
    ResolvedSceneSubmission ticket; WaterAdmissionProxy proxy(*water);
    auto reject=[&](WaterSceneRecording* recorder,ID3D12Resource* oldColor=nullptr,ID3D12Resource* oldDepth=nullptr) {
        require(resolved.begin(special,geometry,ticket,false,oldColor,nullptr,&pre,&post,nullptr,nullptr,oldDepth,recorder)==E_INVALIDARG&&
            !ticket.owner&&!ticket.reservation&&!pre.recorded()&&!post.recorded()&&!water->recorded()&&
            !life.lock()->recorded()&&!resolved.poisoned()&&resolved.inFlight()==0,
            "new native water queue admission rejects before slot/reset/reservation/prealpha/mask mutation");
    };
    proxy.stale=true; reject(&proxy); proxy.stale=false;
    proxy.wrongExtent=true; reject(&proxy); proxy.wrongExtent=false;
    proxy.wrongDevice=true; reject(&proxy); proxy.wrongDevice=false;
    reject(water.get(),water->outputColor(),water->outputDepth());
    { base::BaselineScope scope(false); require(SUCCEEDED(resolved.begin(special,geometry,ticket,false,nullptr,nullptr,&pre,&post,nullptr,nullptr,nullptr,water.get())),
        "production queue records opaque -> pre alpha -> native checkpoint water/exclusion -> composer -> post alpha -> resolve"); }
    require(ticket.reservation==1&&ticket.coverage==(Sky|Opaque|Water|Alpha)&&pre.recorded()&&post.recorded()&&water->recorded()&&life.lock()->recorded(),
        "new queue continuation advances one reservation and records each pre-water/mask phase exactly once");
    ResolvedSceneRecording recording; require(SUCCEEDED(resolved.recording(ticket,recording))&&recording.valid(),"borrow final native scene recording");
    SceneReadback waterRead; waterRead.record(device,recording.commands,water->outputColor(),water->outputDepth(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    CloudReadback rgb,z;
    require(SUCCEEDED(rgb.create(device,recording.finalColor,side,side))&&SUCCEEDED(rgb.record(recording.commands,recording.finalColor)),"read native queue final RGB");
    base::transition(recording.commands,recording.depth,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(z.create(device,recording.depth,side,side))&&SUCCEEDED(z.record(recording.commands,recording.depth)),"read shared native queue D32");
    base::transition(recording.commands,recording.depth,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    // The continuation must remain alive through terminal consumer retirement.
    require(SUCCEEDED(resolved.submit(ticket))&&SUCCEEDED(resolved.wait(ticket,30000)),"retire actual native water queue and output consumers");
    base::Output final; require(SUCCEEDED(rgb.copyRgba32f(final.color[0]))&&SUCCEEDED(z.copyR32f(final.depth)),"decode native queue scene");
    base::Output expectedBefore; expectedBefore.color[0].resize(side*side*4); expectedBefore.depth.assign(side*side,.97f);
    const auto preColor=prePixels(); unsigned exactOnce=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const unsigned n=y*side+x,gl=(side-1-y)*side+x; V4 color{{0,0,0,1}};
        if(preColor[gl][3]>.01f) { color=base::blend(preColor[gl],color); expectedBefore.depth[n]=.5f; ++exactOnce; }
        for(unsigned k=0;k<4;++k) expectedBefore.color[0][n*4+k]=color[k];
    }
    require(exactOnce>0,"new queue prealpha is a nonvacuous half-opacity card");
    checkContinuation(final,expectedBefore,waterRead.copy(),false);
    require(SUCCEEDED(resolved.release(ticket))&&!resolved.poisoned()&&resolved.inFlight()==0,"fenced queue release of native checkpoint generation");
    water.reset(); require(life.expired(),"native continuation releases sole exclusion owner after terminal queue fence");
    std::cout<<"[PASS] Actual ResolvedSceneQueue native checkpoint: opaque/prealpha -> inline native exclusion/water -> depth composer -> postalpha -> resolve, complete-image once-only blend/depth oracle, pre-reset stale/extent/device/mixed-input failures and reservation1 valid retry"<<std::endl;
}

static void checkDebug(ID3D12InfoQueue* messages)
{
    unsigned clearWarnings=0,samplerWarnings=0;
    const auto inside=[](UINT64 n,const std::vector<std::pair<UINT64,UINT64>>& ranges) {
        for(const auto& range:ranges) if(n>=range.first&&n<range.second) return true; return false;
    };
    constexpr const char* pointWarning="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter. This is OK, as the ComparisonFunc will simply be ignored, but is was likely not the intent.";
    constexpr const char* linearWarning="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_LINEAR is not a comparison filter. This is OK, as the ComparisonFunc will simply be ignored, but is was likely not the intent.";
    for(UINT64 n=0;n<messages->GetNumStoredMessages();++n) {
        SIZE_T count=0; require(SUCCEEDED(messages->GetMessage(n,nullptr,&count)),"debug message size");
        std::vector<unsigned char> storage(count); auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(messages->GetMessage(n,message,&count)),"debug message read");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"native scene-input debug errors/corruption"); }
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING) {
            if(inside(n,base::baselineClear)&&(message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||
                message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++clearWarnings;
            else if(inside(n,base::baselineSampler)&&message->ID==static_cast<D3D12_MESSAGE_ID>(1361)&&
                (!std::strcmp(message->pDescription,pointWarning)||!std::strcmp(message->pDescription,linearWarning))) ++samplerWarnings;
            else { std::cerr<<"message="<<unsigned(message->ID)<<" "<<message->pDescription<<std::endl; require(false,"new/unclassified native water scene-input warning"); }
        }
    }
    require(messages->GetNumMessagesDiscardedByMessageCountLimit()==0,"no discarded native scene-input diagnostics");
    std::cout<<"[PASS] D3D12 scene-input debug: new/unclassified warnings=0 errors/corruption=0 discarded=0; bounded shared baseline clear="
        <<clearWarnings<<" sampler="<<samplerWarnings<<std::endl;
}
int main()
{
    SYSTEMTIME stamp{}; GetSystemTime(&stamp);
    std::printf("[RUN] Native water scene-input GPU start UTC %04u-%02u-%02u %02u:%02u:%02u.%03u\n",unsigned(stamp.wYear),unsigned(stamp.wMonth),unsigned(stamp.wDay),unsigned(stamp.wHour),unsigned(stamp.wMinute),unsigned(stamp.wSecond),unsigned(stamp.wMilliseconds));
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc{}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"adapter metadata");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"actual hardware adapter"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages)),"D3D12 info queue"); base::debugMessages=messages.Get();
    D3D12_COMMAND_QUEUE_DESC queueDesc{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue))),"native direct queue");
    exclusionCases(device.Get(),queue.Get()); continuationCases(device.Get(),queue.Get());
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign;
    require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&
        SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"actual distinct foreign WARP device");
    Com<IUnknown> localIdentity,foreignIdentity; require(SUCCEEDED(device.As(&localIdentity))&&SUCCEEDED(foreign.As(&foreignIdentity))&&
        localIdentity.Get()!=foreignIdentity.Get(),"canonical foreign device identity differs");
    inputAdmission(device.Get(),foreign.Get(),queue.Get()); queueCase(device.Get(),queue.Get()); checkDebug(messages.Get());
    GetSystemTime(&stamp);
    std::printf("[RUN] Native water scene-input GPU end UTC %04u-%02u-%02u %02u:%02u:%02u.%03u\n",unsigned(stamp.wYear),unsigned(stamp.wMonth),unsigned(stamp.wDay),unsigned(stamp.wHour),unsigned(stamp.wMinute),unsigned(stamp.wSecond),unsigned(stamp.wMilliseconds));
    return 0;
}
