// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <cstdlib>
#include <iostream>
#include <vector>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include "../firedodo_native_directional_shadow_scene.h"
#include "../firedodo_native_directional_shadow_geometry.h"
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_native_terrain_lighting.h"
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_native_cloud_readback.h"
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
using V4=std::array<float,4>;
using M4=std::array<float,16>;
constexpr unsigned size=32;
constexpr auto shaderRead=static_cast<D3D12_RESOURCE_STATES>(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
static ID3D12InfoQueue* primaryMessages=nullptr;
static std::vector<std::pair<UINT64,UINT64>> legacyMessageRanges;
// Record exact diagnostic provenance for unchanged baseline producers. New shadow calls are never inside these ranges.
struct LegacyDiagnosticScope {
    Com<ID3D12InfoQueue> messages; UINT64 first=0;
    explicit LegacyDiagnosticScope(ID3D12Device* device) {
        if(device) device->QueryInterface(IID_PPV_ARGS(&messages));
        if(messages.Get()!=primaryMessages) messages.Reset(); if(messages) first=messages->GetNumStoredMessages();
    }
    ~LegacyDiagnosticScope() { if(messages) legacyMessageRanges.emplace_back(first,messages->GetNumStoredMessages()); }
};
static void require(bool value,const char* message) { if(!value) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); } }
static void close(float value,float expected,const char* message,float tolerance=.002f) {
    if(!std::isfinite(value)||std::abs(value-expected)>tolerance) { std::cerr<<message<<" actual="<<value<<" expected="<<expected<<std::endl; require(false,message); }
}
static M4 identity() { return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}}; }
static GrassDrawMatrices pose() {
    GrassDrawMatrices p; p.modelViewProjection=p.modelView=identity(); p.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}}; return p;
}
static SkyTextureSnapshot image(Id id,std::initializer_list<V4> pixels,unsigned width=1,unsigned height=1) {
    SkyTextureSnapshot t; t.resource=id; t.role=SkyTextureRole::Environment; t.format=SkyTextureFormat::LinearRGBA32F;
    t.filter=SkyTextureFilter::Point; t.u=t.v=SkyTextureWrap::Repeat;
    SkyTextureMip mip; mip.width=width; mip.height=height; mip.bytes.resize(pixels.size()*16);
    std::memcpy(mip.bytes.data(),pixels.begin(),mip.bytes.size()); t.mips.push_back(std::move(mip)); t.revision=skyTextureContentRevision(t); return t;
}
struct Caster {
    std::array<GrassVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    GrassDrawMatrices matrices=pose(); DirectionalShadowDrawState state;
    SkyTextureSnapshot texture=image(19010,{{.7f,.3f,.2f,.5f}});
    M4 animation=identity(); bool skinned=false;
    Caster(float left=-.5f,float right=.25f,float bottom=-.25f,float top=.75f,float depth=.25f) {
        const std::array<std::array<float,3>,4> positions{{{{left,bottom,depth}},{{left,top,depth}},{{right,bottom,depth}},{{right,top,depth}}}};
        for(unsigned i=0;i<4;++i) { vertices[i].position=positions[i]; vertices[i].normal={0,0,1}; vertices[i].uv={.1f,.1f}; vertices[i].color={255,255,255,128}; vertices[i].weights={.25f,1.75f,0,0}; }
        state.cullEnabled=false;
    }
    DirectionalShadowCasterSource source(Id id) const {
        DirectionalShadowCasterSource s; s.geometry.resource=id; s.geometry.revision=1; s.geometry.vertices=vertices.data(); s.geometry.vertexCount=vertices.size();
        s.geometry.indices=indices.data(); s.geometry.indexCount=indices.size(); s.geometry.skinned=skinned; s.geometry.textureMatrix=animation;
        s.geometry.texture=state.mask==DirectionalShadowMask::Opaque?nullptr:&texture; s.matrices=matrices; s.state=state; return s;
    }
};
using Casts=std::array<std::vector<Caster>,4>;
static DirectionalShadowParameters parameters() {
    DirectionalShadowParameters p; p.identity={801,1,19001,1}; p.inverseProjection=identity(); p.inverseProjection[10]=-2;
    p.clip={4,8,16,32};
    for(unsigned c=0;c<4;++c) { p.cascadeExtent[c]={size,size}; p.eyeToShadow[c]={{.5f,0,0,.5f,0,.5f,0,.5f,0,0,-.5f,0,0,0,0,1}}; }
    return p;
}
static DirectionalShadowSnapshot capture(const DirectionalShadowParameters& p,const Casts& casts) {
    std::array<std::vector<DirectionalShadowCasterSource>,4> draws;
    std::array<DirectionalShadowCascadeSource,4> sources;
    for(unsigned c=0;c<4;++c) { for(std::size_t i=0;i<casts[c].size();++i) draws[c].push_back(casts[c][i].source(19100+c*DirectionalShadowSnapshot::maxDraws+i)); sources[c]={true,draws[c].data(),draws[c].size()}; }
    DirectionalShadowSnapshot snapshot; GrassCaptureDiagnostic diagnostic;
    const auto result=snapshot.capture(p,sources,&diagnostic);
    if(result!=GrassCheck::Ready) std::cerr<<"capture="<<int(result)<<" "<<diagnostic.attribute<<std::endl;
    require(result==GrassCheck::Ready&&snapshot.ready(),"owned complete four-cascade shadow draw capture"); return snapshot;
}
static void cpuAdmission() {
    auto p=parameters(); Caster c; auto source=c.source(19100); std::array<DirectionalShadowCascadeSource,4> sources;
    for(auto& s:sources) s={true,&source,1}; DirectionalShadowSnapshot snapshot; GrassCaptureDiagnostic diagnostic;
    sources[3].complete=false;
    require(snapshot.capture(p,sources)==GrassCheck::Missing&&!snapshot.ready(),"missing cascade termination rejects partial capture atomically"); sources[3].complete=true;
    c.vertices[0].normal[0]=std::numeric_limits<float>::quiet_NaN(); c.vertices[0].uv[0]=std::numeric_limits<float>::quiet_NaN(); source=c.source(19100);
    require(snapshot.capture(p,sources)==GrassCheck::Ready&&snapshot.textures().empty(),"opaque stock shadow ignores inactive normal/UV and owns no fake image");
    source.state.mask=DirectionalShadowMask::LegacyMask; source.geometry.texture=&c.texture;
    require(snapshot.capture(p,sources,&diagnostic)==GrassCheck::InvalidData&&!snapshot.ready(),"active mask UV rejects nonfinite attribute atomically"); c.vertices[0].uv[0]=.1f;
    source=c.source(19100); source.state.mask=DirectionalShadowMask::LegacyMask;
    require(snapshot.capture(p,sources)==GrassCheck::Missing&&!snapshot.ready(),"masked stock shadow requires actual image"); source.geometry.texture=&c.texture;
    require(snapshot.capture(p,sources)==GrassCheck::Ready&&snapshot.textures().size()==1,"masked image dedup owns one exact image across all cascades");
    source.geometry.skinned=true;
    require(snapshot.capture(p,sources)==GrassCheck::InvalidData&&!snapshot.ready(),"missing rigged palette rejects before owning partial generation"); source.geometry.skinned=false;
    c.indices[5]=999;
    require(snapshot.capture(p,sources)==GrassCheck::InvalidData&&!snapshot.ready(),"invalid caster indices rejected"); c.indices[5]=1;
    p.inverseProjection.fill(0);
    require(snapshot.capture(p,sources)==GrassCheck::InvalidData&&!snapshot.ready(),"singular native receiver inverse projection rejected"); p=parameters(); p.eyeToShadow[2].fill(0);
    require(snapshot.capture(p,sources)==GrassCheck::InvalidData&&!snapshot.ready(),"singular cascade transform rejected"); p=parameters(); source.matrices.modelViewProjection.fill(0);
    require(snapshot.capture(p,sources)==GrassCheck::InvalidData&&!snapshot.ready(),"singular active light MVP rejected"); source=c.source(19100);
    p.enabled=false; p.clip={}; p.cascadeExtent={}; for(auto& s:sources) s={true,nullptr,0};
    require(snapshot.capture(p,sources)==GrassCheck::Ready&&snapshot.draws().empty()&&snapshot.parameters().cascadeExtent[0].width==1,"disabled complete empty capture owns neutral one-pixel cascades");
    p=parameters(); require(snapshot.capture(p,sources)==GrassCheck::Ready,"enabled complete empty cascades are valid lit background");
    std::cout<<"[PASS] Native shadow CPU capture: complete/empty/disabled cascades, inactive opaque attributes, no fake images, strict active UV/image/index/skin/invertible matrices, atomic failure and retry"<<std::endl;
}
static void cpuCapacity() {
    constexpr std::size_t formerLimit=8192; const auto maximum=DirectionalShadowSnapshot::maxDraws;
    require(maximum>=32768&&maximum%4==0,"native shadow draw capacity covers actual live four-cascade tape");
    Caster caster; auto seed=caster.source(19400); std::vector<DirectionalShadowCasterSource> draws(maximum,seed);
    for(std::size_t i=0;i<draws.size();++i) { draws[i].geometry.resource=19400+i; draws[i].matrices.modelViewProjection[3]=float(i)/float(maximum); }
    std::array<DirectionalShadowCascadeSource,4> sources{}; const auto perCascade=maximum/4;
    for(unsigned c=0;c<4;++c) sources[c]={true,draws.data()+c*perCascade,perCascade};
    DirectionalShadowSnapshot snapshot; GrassCaptureDiagnostic diagnostic;
    require(snapshot.capture(parameters(),sources,&diagnostic)==GrassCheck::Ready&&snapshot.draws().size()==maximum&&snapshot.textures().empty(),"exact maximum complete shadow draw tape admitted without artificial material images");
    for(unsigned c=0;c<4;++c) require(snapshot.cascades()[c].first==c*perCascade&&snapshot.cascades()[c].count==perCascade,"large capture retains exact four-cascade ranges");
    require(snapshot.vertices().size()==4&&snapshot.indices().size()==6&&snapshot.draws()[formerLimit].geometry.resource==19400+formerLimit&&snapshot.draws().back().geometry.resource==19400+maximum-1,"large capture shares exact geometry while keeping first draw after old 8192 boundary and final draw");
    caster.vertices[0].position={99,99,99}; draws.back().matrices.modelViewProjection[3]=99;
    close(snapshot.vertices().front().position[0],-.5f,"capacity capture owns caller geometry",0);
    close(snapshot.draws().back().matrices.modelViewProjection[3],float(maximum-1)/float(maximum),"capacity capture owns each draw matrix",0);
    sources[3].drawCount=perCascade+1;
    require(snapshot.capture(parameters(),sources,&diagnostic)==GrassCheck::Limit&&!snapshot.ready()&&snapshot.draws().empty(),"one-over maximum refuses complete capture atomically before out-of-range source access");
    require(std::strcmp(diagnostic.attribute,"shadow-draw-count-limit")==0&&diagnostic.sourceDraw==3*perCascade&&diagnostic.element==perCascade+1&&diagnostic.component==3&&diagnostic.value==float(maximum),"one-over shadow draw limit identifies exact cascade/resource/bound instead of generic failure");
    std::cout<<"[PASS] Shadow draw capacity exact="<<maximum<<" (old="<<formerLimit<<"), four owned cascade ranges and tail generation; one-over limit diagnostic="<<diagnostic.attribute<<" value="<<diagnostic.value<<std::endl;
}
static std::uint64_t constantGeometryHash(const DirectionalShadowGeometryView&) { return 1; }
static std::vector<GrassVertex> vertexCopy(const Caster& caster) { return {caster.vertices.begin(),caster.vertices.end()}; }
static std::vector<std::uint32_t> indexCopy(const Caster& caster) { return {caster.indices.begin(),caster.indices.end()}; }
static void cpuGeometryStore() {
    Caster caster; std::shared_ptr<const DirectionalShadowOwnedGeometry> retained;
    {
        DirectionalShadowGeometryStore store(constantGeometryHash);
        require(store.intern(vertexCopy(caster),indexCopy(caster),64,96,retained)==GrassCheck::Ready,"geometry store owns exact source before hash-collision controls");
        std::shared_ptr<const DirectionalShadowOwnedGeometry> duplicate;
        require(store.intern(vertexCopy(caster),indexCopy(caster),64,96,duplicate)==GrassCheck::Ready&&duplicate==retained&&store.vertexCount()==4&&store.indexCount()==6&&store.reuseCount()==1,
            "forced hash collision with byte-identical payload shares only unique storage");
        for(unsigned component=0;component<7;++component) {
            auto vertices=vertexCopy(caster); auto indices=indexCopy(caster);
            switch(component) {
            case 0: vertices[0].position[0]=std::nextafter(vertices[0].position[0],1.f); break;
            case 1: vertices[0].normal[1]=.125f; break;
            case 2: vertices[0].uv[0]=.2f; break;
            case 3: vertices[0].color[3]^=1; break;
            case 4: vertices[0].weights[0]=.375f; break;
            case 5: std::swap(indices[0],indices[1]); break;
            default: vertices[0].normal[0]=-0.f; break;
            }
            std::shared_ptr<const DirectionalShadowOwnedGeometry> changed;
            require(store.intern(std::move(vertices),std::move(indices),64,96,changed)==GrassCheck::Ready&&changed!=retained,
                "forced equal hash cannot alias changed position/normal/UV/color/weights/index/signed-zero bytes");
        }
        require(store.vertexCount()==32&&store.indexCount()==12&&store.reuseCount()==1&&store.indexReuseCount()==6,"collision bucket owns eight distinct vertex payloads and two ordered topology tapes");
        std::array<std::uint32_t,6> basedIndices{}; for(unsigned i=0;i<6;++i) basedIndices[i]=caster.indices[i]+13;
        const DirectionalShadowGeometryView local{caster.vertices.data(),4,caster.indices.data(),6,0};
        const DirectionalShadowGeometryView flattened{caster.vertices.data(),4,basedIndices.data(),6,13};
        require(directionalShadowGeometryEqual(local,flattened)&&directionalShadowGeometryHash(local)==directionalShadowGeometryHash(flattened),
            "flat snapshot firstVertex base is removed before exact local-index identity");
        const char* diagnostic=nullptr; auto invalid=indexCopy(caster); invalid[2]=4;
        require(store.intern(vertexCopy(caster),std::move(invalid),64,96,duplicate,&diagnostic)==GrassCheck::InvalidData&&!duplicate&&store.vertexCount()==32&&store.indexCount()==12,
            "invalid index fails atomically without cache/counter publication");
    }
    caster.vertices[0].position={99,99,99};
    require(retained&&retained->vertices.front().position[0]==-.5f&&retained->indices==std::vector<std::uint32_t>({0,2,1,2,3,1}),
        "shared immutable geometry survives store and caller destruction");
    Caster first;
    for(bool vertexLimit:{true,false}) {
        Caster second; second.vertices[0].position[0]=-.375f;
        if(!vertexLimit) std::swap(second.indices[0],second.indices[1]);
        DirectionalShadowGeometryStore exact(constantGeometryHash); std::shared_ptr<const DirectionalShadowOwnedGeometry> a,b;
        require(exact.intern(vertexCopy(first),indexCopy(first),8,12,a)==GrassCheck::Ready&&
            exact.intern(vertexCopy(second),indexCopy(second),8,12,b)==GrassCheck::Ready&&exact.vertexCount()==8&&exact.indexCount()==(vertexLimit?6u:12u),
            "exact unique vertex/index budget admits both distinct payloads");
        DirectionalShadowGeometryStore bounded(constantGeometryHash);
        const auto maxVertices=vertexLimit?7u:8u,maxIndices=vertexLimit?12u:11u; const char* diagnostic=nullptr;
        require(bounded.intern(vertexCopy(first),indexCopy(first),maxVertices,maxIndices,a)==GrassCheck::Ready,"bounded unique seed admitted");
        require(bounded.intern(vertexCopy(second),indexCopy(second),maxVertices,maxIndices,b,&diagnostic)==GrassCheck::Limit&&!b&&
            bounded.vertexCount()==4&&bounded.indexCount()==6&&std::strcmp(diagnostic,vertexLimit?"shadow-vertex-count-limit":"shadow-index-count-limit")==0,
            "one-over unique budget fails atomically with exact resource-specific diagnostic");
        require(bounded.intern(vertexCopy(first),indexCopy(first),maxVertices,maxIndices,b)==GrassCheck::Ready&&a==b&&bounded.vertexCount()==4&&bounded.indexCount()==6,
            "failed unique admission preserves same-object identical-payload retry at full budget");
    }
    std::cout<<"[PASS] Exact geometry store: forced hash collisions/all active byte classes/signed zero, local versus flat indices, bounded unique admission/retry and independent shared lifetime"<<std::endl;
}
static void cpuSharedDrawInputs() {
    Caster base; std::array<Caster,4> casters{{base,base,base,base}};
    std::array<DirectionalShadowCasterSource,4> draws;
    std::array<DirectionalShadowCascadeSource,4> cascades;
    for(unsigned c=0;c<4;++c) {
        auto& caster=casters[c]; caster.matrices.modelViewProjection[3]=float(c)*.125f;
        caster.animation[3]=float(c)*.25f; caster.state.minimumAlpha=.1f+float(c)*.1f;
        if(c) caster.state.mask=c==1?DirectionalShadowMask::LegacyMask:DirectionalShadowMask::PbrMask;
        if(c==3) { caster.skinned=true; caster.matrices.skin.joints={{{1,0,0,-.125f,0,1,0,0,0,0,1,0}},{{1,0,0,.375f,0,1,0,0,0,0,1,0}}}; }
        draws[c]=caster.source(20500+c); cascades[c]={true,&draws[c],1};
    }
    DirectionalShadowSnapshot snapshot;
    require(snapshot.capture(parameters(),cascades)==GrassCheck::Ready&&snapshot.vertices().size()==4&&snapshot.indices().size()==6&&snapshot.draws().size()==4,
        "four IDs/palettes/material states share identical geometry bytes without sharing draw inputs");
    for(unsigned c=0;c<4;++c) {
        const auto& draw=snapshot.draws()[c];
        require(draw.geometry.firstVertex==0&&draw.geometry.firstIndex==0&&draw.geometry.vertexCount==4&&draw.geometry.indexCount==6&&
            draw.geometry.resource==20500+c&&draw.matrices.modelViewProjection==casters[c].matrices.modelViewProjection&&
            draw.geometry.textureMatrix==casters[c].animation&&draw.matrices.skin.joints==casters[c].matrices.skin.joints&&
            draw.geometry.skinned==casters[c].skinned&&draw.state.mask==casters[c].state.mask&&draw.state.minimumAlpha==casters[c].state.minimumAlpha,
            "every reused range retains original MVP/UV matrix/palette/identity/skin/cutoff/state and cascade order");
    }
    casters[3].matrices.skin.joints[1][3]=99; casters[3].animation[3]=99;
    require(snapshot.draws()[3].matrices.skin.joints[1][3]==.375f&&snapshot.draws()[3].geometry.textureMatrix[3]==.75f,
        "shared geometry does not weaken independent palette and UV deep ownership");
    Caster changed=base; changed.vertices[0].position[0]=std::nextafter(changed.vertices[0].position[0],1.f);
    std::array<DirectionalShadowCasterSource,2> sameId{{base.source(20510),changed.source(20510)}};
    for(auto& cascade:cascades) cascade={true,sameId.data(),sameId.size()};
    require(snapshot.capture(parameters(),cascades)==GrassCheck::Ready&&snapshot.vertices().size()==8&&snapshot.indices().size()==6&&snapshot.indexReuses()==1&&
        snapshot.draws()[0].geometry.firstVertex!=snapshot.draws()[1].geometry.firstVertex,
        "same resource/revision with changed bytes owns distinct flat geometry instead of trusting identity");
    std::cout<<"[PASS] Four-cascade flat geometry sharing retains every draw input; differing IDs with exact bytes share, identical IDs with changed bytes stay distinct"<<std::endl;
}
static std::vector<std::uint32_t> repeatedQuadIndices(std::size_t count,const Caster& caster) {
    require(count%caster.indices.size()==0,"bounded repeated full quad tape");
    std::vector<std::uint32_t> indices(count);
    for(std::size_t at=0;at<count;++at) indices[at]=caster.indices[at%caster.indices.size()];
    return indices;
}
static DirectionalShadowSnapshot sharedLargeTape(const DirectionalShadowParameters& p,const Caster& bulk,const Caster& tail) {
    static_assert(DirectionalShadowSnapshot::maxIndices==12582912,"reused geometry must solve live limit without raising index cap");
    static_assert(DirectionalShadowSnapshot::maxVertices==4194304,"reused geometry keeps existing unique vertex budget");
    auto bulkIndices=repeatedQuadIndices(DirectionalShadowSnapshot::maxIndices/4,bulk);
    auto tailIndices=repeatedQuadIndices(6144,tail);
    std::array<std::vector<DirectionalShadowCasterSource>,4> draws;
    std::array<DirectionalShadowCascadeSource,4> sources;
    for(unsigned c=0;c<4;++c) {
        auto source=bulk.source(20600+c); source.geometry.indices=bulkIndices.data(); source.geometry.indexCount=bulkIndices.size(); draws[c].push_back(source);
        if(c==3) { source=tail.source(20610); source.geometry.indices=tailIndices.data(); source.geometry.indexCount=tailIndices.size(); draws[c].push_back(source); }
        sources[c]={true,draws[c].data(),draws[c].size()};
    }
    DirectionalShadowSnapshot snapshot; GrassCaptureDiagnostic diagnostic;
    require(snapshot.capture(p,sources,&diagnostic)==GrassCheck::Ready&&snapshot.draws().size()==5&&snapshot.vertices().size()==8&&
        snapshot.indices().size()==DirectionalShadowSnapshot::maxIndices/4,
        "live old-cap-plus6144 replay tape preserves every draw with its exact contained tail requiring zero extra physical index words");
    std::size_t replayed=0; for(const auto& draw:snapshot.draws()) replayed+=draw.geometry.indexCount;
    require(replayed==DirectionalShadowSnapshot::maxIndices+6144&&snapshot.cascades()[3].count==2,
        "all four actual draw ranges and last6144 indices retained beyond former replay cap");
    for(unsigned c=0;c<4;++c) require(snapshot.draws()[c].geometry.firstVertex==0&&snapshot.draws()[c].geometry.firstIndex==0,
        "large tape shares exact first geometry range across four cascades");
    const auto& last=snapshot.draws().back().geometry;
    for(unsigned i=0;i<4;++i) require(std::memcmp(&snapshot.vertices()[last.firstVertex+i],&tail.vertices[i],sizeof(GrassVertex))==0,"last visible caster exact owned vertex bytes");
    for(std::size_t at=0;at<last.indexCount;++at) require(snapshot.indices()[last.firstIndex+at]==tailIndices[at]&&last.firstVertex+snapshot.indices()[last.firstIndex+at]==last.firstVertex+tailIndices[at],"last visible caster exact local6144-index tape reconstructs original global fetch");
    return snapshot;
}
static void cpuUniqueIndexBudget() {
    Caster caster; auto indices=repeatedQuadIndices(DirectionalShadowSnapshot::maxIndices,caster); auto large=caster.source(20620);
    large.geometry.indices=indices.data(); large.geometry.indexCount=indices.size();
    std::array<DirectionalShadowCasterSource,2> draws{{large,caster.source(20621)}}; draws[1].geometry.indexCount=3;
    std::array<DirectionalShadowCascadeSource,4> sources; for(auto& source:sources) source={true,nullptr,0}; sources[0]={true,draws.data(),1};
    DirectionalShadowSnapshot snapshot; GrassCaptureDiagnostic diagnostic;
    require(snapshot.capture(parameters(),sources,&diagnostic)==GrassCheck::Ready&&snapshot.indices().size()==DirectionalShadowSnapshot::maxIndices,
        "exact unchanged unique index budget admitted");
    sources[0].drawCount=2;
    require(snapshot.capture(parameters(),sources,&diagnostic)==GrassCheck::Ready&&snapshot.indices().size()==DirectionalShadowSnapshot::maxIndices&&snapshot.draws().size()==2,
        "at the unchanged physical cap, an exact contained ordered triangle preserves both draws without allocating another tape");
    const std::array<std::uint32_t,3> absent{{3,2,0}};
    draws[1].geometry.indices=absent.data();
    require(snapshot.capture(parameters(),sources,&diagnostic)==GrassCheck::Limit&&!snapshot.ready()&&snapshot.indices().empty()&&
        std::strcmp(diagnostic.attribute,"shadow-index-count-limit")==0&&diagnostic.sourceDraw==1&&diagnostic.element==3,
        "one unique triangle beyond index cap fails atomically instead of silently dropping caster");
    sources[0].drawCount=1;
    require(snapshot.capture(parameters(),sources)==GrassCheck::Ready&&snapshot.indices().size()==DirectionalShadowSnapshot::maxIndices,
        "failed unique-index generation permits complete corrected same-object retry");
    snapshot.clear(); indices.clear(); indices.shrink_to_fit();
    Caster invisible(3,4,-.5f,.5f,.9f),visible(-.5f,.25f,-.25f,.75f,.125f);
    auto shared=sharedLargeTape(parameters(),invisible,visible);
    require(shared.draws().back().geometry.resource==20610,"large replay tape last caster identity preserved");
    std::cout<<"[PASS] Unique index budget exact/one-triangle-over/atomicretry and replayIndices="<<DirectionalShadowSnapshot::maxIndices+6144
        <<" uniqueIndices="<<shared.indices().size()<<" unchangedIndexLimit="<<DirectionalShadowSnapshot::maxIndices<<"; all final caster bytes retained"<<std::endl;
}
static void cpuCompactMasks() {
    SkyTextureSnapshot source; source.resource=19500; source.role=SkyTextureRole::Environment; source.format=SkyTextureFormat::SRGBA8;
    source.u=SkyTextureWrap::Mirror; source.v=SkyTextureWrap::Repeat; source.filter=SkyTextureFilter::Trilinear; source.lastMip=1;
    source.mips={{2,2,{9,33,77,11,15,39,83,22,21,45,89,33,27,51,95,44}},{1,1,{105,129,173,55}}}; source.revision=skyTextureContentRevision(source);
    DirectionalShadowMaskImage alpha; require(packDirectionalShadowMask(source,6406,alpha)==SkyTextureCheck::Ready&&alpha.validate()==SkyTextureCheck::Ready,"pack actual sRGB source alpha into compact mask");
    require(alpha.format==DirectionalShadowMaskFormat::R8&&alpha.bytes()==5&&alpha.mips[0].bytes==std::vector<std::uint8_t>({11,22,33,44})&&alpha.mips[1].bytes==std::vector<std::uint8_t>{55},"compact R8 alpha preserves exact selected byte at every mip and saves four times source bytes");
    require(alpha.u==source.u&&alpha.v==source.v&&alpha.filter==source.filter&&alpha.lastMip==source.lastMip,"compact mask retains actual wrap/filter/max-mip contract");
    DirectionalShadowMaskImage red,green,zero,one;
    require(packDirectionalShadowMask(source,6403,red)==SkyTextureCheck::Ready&&packDirectionalShadowMask(source,6404,green)==SkyTextureCheck::Ready&&red.format==DirectionalShadowMaskFormat::SRGBA8&&red.mips[0].bytes==std::vector<std::uint8_t>({9,9,9,255,15,15,15,255,21,21,21,255,27,27,27,255}),"selected sRGB RGB retains encoded bytes and exact hardware decode before filtering");
    require(red.revision!=green.revision&&red.revision!=alpha.revision,"one original texture used with different effective alpha selectors owns distinct revisions");
    require(packDirectionalShadowMask(source,0,zero)==SkyTextureCheck::Ready&&packDirectionalShadowMask(source,1,one)==SkyTextureCheck::Ready&&zero.mips[0].bytes==std::vector<std::uint8_t>(4,0)&&one.mips[0].bytes==std::vector<std::uint8_t>(4,255),"effective ZERO/ONE swizzle owns exact scalar masks");
    source.mips[0].bytes[3]=99; require(alpha.mips[0].bytes[0]==11,"packed material bytes remain owned after caller source mutation");
    auto floats=image(19501,{{.125f,.25f,.75f,-.3f},{.50000006f,2.1f,.999f,1.1f}},2,1); DirectionalShadowMaskImage exact;
    require(packDirectionalShadowMask(floats,6406,exact)==SkyTextureCheck::Ready&&exact.format==DirectionalShadowMaskFormat::R32Float&&exact.bytes()==8,"float mask preserves scalar precision with four times smaller storage");
    std::array<float,2> values{}; std::memcpy(values.data(),exact.mips[0].bytes.data(),8); require(values==std::array<float,2>{-.3f,1.1f},"selected floating alpha retains all finite bits, including values outside UNORM range");
    Caster c; auto caster=c.source(19502); caster.state.mask=DirectionalShadowMask::LegacyMask; caster.maskImage=&alpha;
    std::array<DirectionalShadowCascadeSource,4> cascades; for(auto& s:cascades) s={true,&caster,1}; DirectionalShadowSnapshot snapshot; GrassCaptureDiagnostic diagnostic;
    require(snapshot.capture(parameters(),cascades,&diagnostic)==GrassCheck::Ready&&snapshot.textureBytes()==5&&snapshot.textures().size()==1,"snapshot owns directly supplied compact mask without RGBA expansion or per-cascade duplication");
    caster.geometry.texture=&source; require(snapshot.capture(parameters(),cascades,&diagnostic)==GrassCheck::InvalidData&&std::strcmp(diagnostic.attribute,"shadow-mask-image-double-source")==0&&!snapshot.ready(),"full and compact double material source rejected atomically");
    caster.geometry.texture=nullptr; caster.maskImage=&red;
    require(snapshot.capture(parameters(),cascades,&diagnostic)==GrassCheck::InvalidData&&std::strcmp(diagnostic.attribute,"shadow-mask-image-selector")==0&&!snapshot.ready(),"packed effective channel must match captured alpha swizzle"); caster.state.textureSwizzle[3]=6403;
    require(snapshot.capture(parameters(),cascades)==GrassCheck::Ready,"packed selector corrected capture retries");
    std::array<DirectionalShadowCasterSource,3> selectors{{c.source(19503),c.source(19504),c.source(19505)}};
    for(unsigned i=0;i<3;++i) { selectors[i].state.mask=DirectionalShadowMask::LegacyMask; selectors[i].geometry.texture=&source; selectors[i].state.textureSwizzle[3]=6403+i; }
    for(auto& s:cascades) s={true,selectors.data(),selectors.size()};
    require(snapshot.capture(parameters(),cascades)==GrassCheck::Ready&&snapshot.textures().size()==3&&snapshot.draws()[0].geometry.textureIndex!=snapshot.draws()[1].geometry.textureIndex&&snapshot.draws()[1].geometry.textureIndex!=snapshot.draws()[2].geometry.textureIndex,
        "same raw image pointer used with multiple effective alpha selectors owns distinct bank entries in one generation");
    source.mips[0].bytes[0]=99; require(snapshot.textures()[0].mips[0].bytes[0]==9,"cross-selector owned bank survives caller original-image mutation");
    exact.mips[0].bytes.resize(4); require(exact.validate()==SkyTextureCheck::InvalidData,"truncated compact scalar bytes rejected");
    std::cout<<"[PASS] Compact shadow masks: exact R8/R32 scalar bytes and four times reduction, all mip/sampler metadata and source lifetime, exact sRGB hardware fallback, cross-selector identity, constants and strict exclusive-source/channel admission"<<std::endl;
}
static void cpuCompactCapacity() {
    static_assert(DirectionalShadowSnapshot::maxTextureBytes==512ull*1024*1024,"native shadow material byte guard remains bounded at 512MiB");
    constexpr unsigned images=513,width=512; SkyTextureSnapshot raw; raw.resource=19600; raw.role=SkyTextureRole::Environment;
    raw.format=SkyTextureFormat::LinearRGBA8; raw.filter=SkyTextureFilter::Point; raw.mips={{width,width,std::vector<std::uint8_t>(std::size_t(width)*width*4,113)}};
    raw.revision=skyTextureContentRevision(raw); DirectionalShadowMaskImage prototype;
    require(packDirectionalShadowMask(raw,6406,prototype)==SkyTextureCheck::Ready,"stress compact alpha source");
    const auto rawAggregate=std::uint64_t(images)*raw.mips[0].bytes.size(),compactAggregate=std::uint64_t(images)*prototype.bytes();
    require(rawAggregate>DirectionalShadowSnapshot::maxTextureBytes&&compactAggregate*4==rawAggregate,"stress source tape exceeds old RGBA byte guard while exact scalar tape fits");
    std::vector<DirectionalShadowMaskImage> masks(images,prototype); Caster c; std::vector<DirectionalShadowCasterSource> draws;
    draws.reserve(images);
    for(unsigned i=0;i<images;++i) { masks[i].resource=19600+i; auto draw=c.source(19700+i); draw.state.mask=DirectionalShadowMask::LegacyMask; draw.maskImage=&masks[i]; draws.push_back(draw); }
    std::array<DirectionalShadowCascadeSource,4> sources; for(auto& source:sources) source={true,draws.data(),draws.size()}; DirectionalShadowSnapshot snapshot;
    require(snapshot.capture(parameters(),sources)==GrassCheck::Ready&&snapshot.textures().size()==images&&snapshot.textureBytes()==compactAggregate&&snapshot.draws().size()==images*4,"513 unique compact material images above former RGBA aggregate guard admitted without raising byte bound");
    masks.clear(); masks.shrink_to_fit(); draws.clear(); raw={}; prototype={};
    require(snapshot.textures().back().mips[0].bytes.back()==113,"stress compact bank owns independent masks after complete producer destruction");
    std::cout<<"[PASS] Compact material capacity uniqueImages="<<images<<" rawAggregateBytes="<<rawAggregate<<" compactOwnedBytes="<<snapshot.textureBytes()<<" unchangedLimitBytes="<<DirectionalShadowSnapshot::maxTextureBytes<<"; no huge full-RGBA aggregate allocation or GPU stress required"<<std::endl;
}
static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER b={}; b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after}; list->ResourceBarrier(1,&b);
}
struct Result { std::array<std::vector<float>,4> maps; std::vector<float> visibility,depth,diffuse,normal,lit; };
// Filled by actual production GrassRenderer -> copied native G-buffer, never imported GL color/depth.
struct Receiver {
    GrassRenderer renderer; GrassSnapshot packet; GrassFrameView camera; TerrainSceneFrameOwner owner; TerrainSceneInput input;
    void create(ID3D12Device* device,ID3D12CommandQueue* queue,float depth,bool half=false,Id frameNumber=801) {
        LegacyDiagnosticScope legacy(device);
        Caster quad(-1,half?0.f:1.f,-1,1,depth); for(auto& v:quad.vertices) v.color={255,255,255,0};
        const auto tex=image(19300,{{.8f,.5f,.25f,1}}); auto source=quad.source(19301).geometry; source.texture=&tex;
        require(packet.capture({801,1,19302,1},&source,1)==GrassCheck::Ready,"owned native receiver geometry"); camera.width=camera.height=size; camera.matrices={pose()};
        TerrainPipelineConfig config; std::string diagnostics; const auto hr=renderer.create(device,queue,config,packet,&diagnostics,TexturedMeshMode::OpaqueSimple);
        if(FAILED(hr)) std::cerr<<diagnostics<<std::endl; require(SUCCEEDED(hr)&&SUCCEEDED(renderer.record(packet,camera)),"native receiver G-buffer render");
        TerrainOutputSnapshot output; require(SUCCEEDED(renderer.snapshot(output))&&SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"native receiver snapshot and producer fence");
        Frame frame; frame.number=frameNumber; frame.reset=Reset::FirstFrame; frame.preExposure=1;
        require(owner.adopt(std::move(output),frame,{size,size},input,Opaque),"receiver adopts native MRT/depth generation");
    }
};
static TerrainLightingParameters lightingParameters() { TerrainLightingParameters p; p.lightDirection={0,0,1}; p.lightNorm={0,1,0}; p.sunlight={1,.8f,.6f}; p.ambient={.08f,.12f,.16f}; p.densityMultiplier=0; p.preExposure=1; return p; }

// Independent stock scalar oracle is added below; production API intentionally only supplies GPU depth maps.
static V4 column(const M4& matrix,const V4& v) { V4 r{}; for(unsigned row=0;row<4;++row) for(unsigned col=0;col<4;++col) r[row]+=matrix[row*4+col]*v[col]; return r; }
static V4 row(const V4& v,const M4& matrix) { V4 r{}; for(unsigned col=0;col<4;++col) for(unsigned at=0;at<4;++at) r[col]+=v[at]*matrix[at*4+col]; return r; }
static float fract(float v) { return v-std::floor(v); }
static V4 clipPosition(const Caster& caster,const GrassVertex& vertex) {
    V4 pos{{vertex.position[0],vertex.position[1],vertex.position[2],1}};
    if(caster.skinned) {
        V4 skinned{{0,0,0,1}}; float total=0;
        for(float weight:vertex.weights) total+=fract(weight);
        for(float weight:vertex.weights) if(fract(weight)>0) {
            const auto& joint=caster.matrices.skin.joints[static_cast<std::size_t>(std::clamp(std::floor(weight),0.f,109.f))];
            for(unsigned axis=0;axis<3;++axis) for(unsigned c=0;c<4;++c) skinned[axis]+=joint[axis*4+c]*pos[c]*fract(weight)/total;
        }
        pos=column(caster.matrices.modelView,skinned);
    }
    return column(caster.matrices.modelViewProjection,pos);
}
static float casterAlpha(const Caster& caster) {
    if(caster.state.mask==DirectionalShadowMask::Opaque) return 1;
    V4 uv=column(caster.animation,{caster.vertices[0].uv[0],caster.vertices[0].uv[1],0,1});
    if(caster.state.mask==DirectionalShadowMask::PbrMask) {
        const auto& t=caster.state.baseColorTransform;
        const float x=uv[0]*t[0],y=(1-uv[1])*t[1]; uv[0]=std::cos(t[2])*x+std::sin(t[2])*y+t[4]; uv[1]=1-(-std::sin(t[2])*x+std::cos(t[2])*y+t[5]);
    }
    const auto& mip=caster.texture.mips[0]; const auto wrap=[](float value,SkyTextureWrap mode) { return mode==SkyTextureWrap::Repeat?fract(value):std::clamp(value,0.f,std::nextafter(1.f,0.f)); };
    const unsigned x=std::min(mip.width-1,static_cast<unsigned>(wrap(uv[0],caster.texture.u)*mip.width));
    const unsigned y=std::min(mip.height-1,static_cast<unsigned>(wrap(uv[1],caster.texture.v)*mip.height));
    V4 texel{};
    if(caster.texture.format==SkyTextureFormat::LinearRGBA32F) std::memcpy(texel.data(),mip.bytes.data()+(y*mip.width+x)*16,16);
    else for(unsigned c=0;c<4;++c) { texel[c]=mip.bytes[(y*mip.width+x)*4+c]/255.f; if(c<3&&caster.texture.format==SkyTextureFormat::SRGBA8) texel[c]=terrainSrgbToLinear(texel[c]); }
    const auto selector=caster.state.textureSwizzle[3]; const float alpha=selector==0?0:(selector==1?1:texel[selector-6403]);
    return alpha*(caster.state.mask==DirectionalShadowMask::PbrMask?caster.vertices[0].color[3]/255.f:1.f);
}
static std::vector<float> expectedMap(const std::vector<Caster>& casts,Extent extent) {
    std::vector<float> result(std::size_t(extent.width)*extent.height,1);
    for(const auto& caster:casts) {
        if(!caster.state.depthTest||!caster.state.depthWrite) continue; // GL bypassed depth testing also bypasses all depth writes.
        if(caster.state.mask!=DirectionalShadowMask::Opaque&&casterAlpha(caster)<caster.state.minimumAlpha) continue;
        std::array<V4,4> positions;
        for(unsigned v=0;v<4;++v) { positions[v]=clipPosition(caster,caster.vertices[v]); for(unsigned c=0;c<3;++c) positions[v][c]/=positions[v][3]; }
        for(unsigned triangle=0;triangle<2;++triangle) {
            const auto& a=positions[caster.indices[triangle*3]]; const auto& b=positions[caster.indices[triangle*3+1]]; const auto& c=positions[caster.indices[triangle*3+2]];
            const double determinant=double(b[0]-a[0])*(c[1]-a[1])-double(b[1]-a[1])*(c[0]-a[0]);
            const bool front=(determinant>0)==(caster.state.frontFace==0x901);
            if(caster.state.cullEnabled&&front==(caster.state.cullFace==0x404)) continue;
            for(unsigned y=0;y<extent.height;++y) for(unsigned x=0;x<extent.width;++x) {
                const double px=(x+.5)*2/extent.width-1,py=1-(y+.5)*2/extent.height;
                const double u=((px-a[0])*(c[1]-a[1])-(py-a[1])*(c[0]-a[0]))/determinant;
                const double v=((b[0]-a[0])*(py-a[1])-(b[1]-a[1])*(px-a[0]))/determinant;
                if(u<0||v<0||u+v>1) continue;
                float depth=static_cast<float>(a[2]+u*(b[2]-a[2])+v*(c[2]-a[2]));
                if(!caster.state.depthClamp&&(depth<0||depth>1)) continue; depth=std::clamp(depth,0.f,1.f);
                if(caster.state.polygonOffsetFill) {
                    const double dzdx=((b[2]-a[2])*(c[1]-a[1])-(c[2]-a[2])*(b[1]-a[1]))/determinant*2/extent.width;
                    const double dzdy=((b[0]-a[0])*(c[2]-a[2])-(c[0]-a[0])*(b[2]-a[2]))/determinant*2/extent.height;
                    depth=std::clamp(depth+caster.state.polygonOffsetFactor*static_cast<float>(std::max(std::abs(dzdx),std::abs(dzdy)))+caster.state.polygonOffsetUnits*caster.state.polygonOffsetDepthUnit,0.f,1.f);
                }
                auto& old=result[y*extent.width+x]; if((!caster.state.depthTest||depth<old)&&caster.state.depthWrite) old=depth;
            }
        }
    }
    return result;
}
// Hardware bilinear comparison is evaluated from independently rasterized expected depth, with native top-left rows.
static float compareSample(const std::vector<float>& map,Extent extent,float u,float v,float z) {
    z=std::clamp(z,0.f,1.f); // Actual GL fixed D24 depth comparison clamps reference before comparison.
    const float x=u*extent.width-.5f,y=v*extent.height-.5f; const int left=static_cast<int>(std::floor(x)),top=static_cast<int>(std::floor(y));
    const float fx=fract(x),fy=fract(y); float result=0;
    for(int dy=0;dy<2;++dy) for(int dx=0;dx<2;++dx) {
        const int sx=std::clamp(left+dx,0,int(extent.width)-1),sy=std::clamp(top+dy,0,int(extent.height)-1);
        const float test=z<=map[std::size_t(sy)*extent.width+sx]?1.f:0.f;
        result+=test*(dx?fx:1-fx)*(dy?fy:1-fy);
    }
    return result;
}
static float pcf(const DirectionalShadowParameters& p,unsigned c,const std::vector<float>& map,V4 position,unsigned x,unsigned y,float normalLight,float scale) {
    auto stc=column(p.eyeToShadow[c],position); for(unsigned i=0;i<3;++i) stc[i]/=stc[3]; stc[2]+=p.bias;
    const auto e=p.cascadeExtent[c];
    if(!p.replaceShadows) {
        stc[0]=std::floor(stc[0]*e.width+fract((1-(y+.5f)/size)*e.height))/e.width;
        float total=compareSample(map,e,stc[0],1-stc[1],stc[2])*4;
        const std::array<std::array<float,2>,4> taps{{{{1.5f,.5f}},{{.5f,-1.5f}},{{-1.5f,-.5f}},{{-.5f,1.5f}}}};
        for(const auto& t:taps) total+=compareSample(map,e,stc[0]+t[0]/e.width,1-stc[1]-t[1]/e.height,stc[2]); return std::clamp(total*.125f,0.f,1.f);
    }
    static constexpr std::array<std::array<float,2>,16> disk{{
        {{-.94201624f,-.39906216f}},{{.94558609f,-.76890725f}},{{-.094184101f,-.92938870f}},{{.34495938f,.29387760f}},
        {{-.91588581f,.45771432f}},{{-.81544232f,-.87912464f}},{{-.38277543f,.27676845f}},{{.97484398f,.75648379f}},
        {{.44323325f,-.97511554f}},{{.53742981f,-.47373420f}},{{-.26496911f,-.41893023f}},{{.79197514f,.19090188f}},
        {{-.24188840f,.99706507f}},{{-.81409955f,.91437590f}},{{.19984126f,.78641367f}},{{.14383161f,-.14100790f}}}};
    const float slope=std::sqrt(std::max(1-normalLight*normalLight,0.f))/std::max(normalLight,.001f);
    const float z=stc[2]-std::clamp(slope,0.f,2.5f)*(.75f/e.width);
    const float angle=fract(52.9829189f*fract((x+.5f)*.06711056f+(size-y-.5f)*.00583715f))*6.2831853f;
    const float factor=1.25f*std::clamp(p.penumbra,.2f,2.5f)*scale; float sum=0;
    for(const auto& d:disk) { const float dx=std::cos(angle)*d[0]-std::sin(angle)*d[1],dy=std::sin(angle)*d[0]+std::cos(angle)*d[1]; sum+=compareSample(map,e,stc[0]+dx*factor/e.width,1-stc[1]-dy*factor/e.height,z); }
    return sum/16;
}
static float visibilityOracle(const DirectionalShadowParameters& p,const std::array<std::vector<float>,4>& maps,unsigned x,unsigned y,float depth,const M4* overrideProjection=nullptr) {
    if(!p.enabled||depth>=1) return 1;
    auto eye=row({(x+.5f)*2/size-1,1-(y+.5f)*2/size,depth,1},overrideProjection?*overrideProjection:p.inverseProjection);
    for(unsigned i=0;i<3;++i) eye[i]/=eye[3]; eye[3]=1;
    const auto& direction=p.sunUp?p.sunDirection:p.moonDirection; const float length=std::sqrt(direction[0]*direction[0]+direction[1]*direction[1]+direction[2]*direction[2]);
    const float dp=std::clamp(direction[2]/length,0.f,1.f); const float originalZ=eye[2];
    for(unsigned i=0;i<3;++i) eye[i]+=direction[i]/length*(1-dp)*p.offset*2;
    if(eye[2]<=-p.clip[3]) return 1;
    float total=0,weight=0;
    for(unsigned c=0;c<4;++c) {
        if(c==0&&eye[2]<=-1.25f*p.clip[0]) continue;
        if(c==3&&eye[2]>=-.75f*p.clip[2]) continue;
        if(c>0&&c<3&&(eye[2]>=-.75f*p.clip[c-1]||eye[2]<=-1.25f*p.clip[c])) continue;
        float w=1;
        if(c<3) w-=std::max(-.75f*p.clip[c]-eye[2],0.f)/(.5f*p.clip[c]);
        if(c>0) w-=std::max(eye[2]+1.25f*p.clip[c-1],0.f)/(.5f*p.clip[c-1]);
        total+=pcf(p,c,maps[c],eye,x,y,dp,c==0?1:(c==1?.85f:(c==2?.65f:.45f)))*w; weight+=w;
        if(c==3) total+=std::max((originalZ+p.clip[2])/(p.clip[2]-p.clip[3])*2-1,0.f);
    }
    return std::clamp(total/weight,0.f,1.f);
}
static Result renderCaptured(ID3D12Device* device,ID3D12CommandQueue* queue,DirectionalShadowSnapshot snapshot,Casts casts,
    DirectionalShadowParameters p,float receiverDepth,bool half=false,const M4* projectionOverride=nullptr) {
    DirectionalShadowRenderer shadows; std::string diagnostics;
    const auto ownedDrawCount=snapshot.draws().size();
    auto hr=shadows.create(device,snapshot,&diagnostics);
    if(FAILED(hr)) std::cerr<<"renderer create 0x"<<std::hex<<hr<<std::dec<<" "<<diagnostics<<std::endl;
    require(SUCCEEDED(hr)&&shadows.ready()&&!shadows.recorded(),"native shadow renderer creates owned light-space geometry/resources");
    require(shadows.drawCount()==ownedDrawCount,"renderer retains every captured draw including complete tape tail");
    std::array<std::vector<float>,4> expected;
    for(unsigned c=0;c<4;++c) expected[c]=expectedMap(casts[c],shadows.parameters().cascadeExtent[c]);
    casts={}; snapshot.clear(); // Producer arrays/images/palettes are destroyed before upload/draw execution.
    Receiver receiver; receiver.create(device,queue,receiverDepth,half); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"directional consumer direct commands");
    CloudReadback originalDiffuseReadback,originalNormalReadback;
    require(SUCCEEDED(originalDiffuseReadback.create(device,receiver.input.diffuse(),size,size))&&SUCCEEDED(originalDiffuseReadback.record(commands.list(),receiver.input.diffuse()))&&
        SUCCEEDED(originalNormalReadback.create(device,receiver.input.normal(),size,size))&&SUCCEEDED(originalNormalReadback.record(commands.list(),receiver.input.normal())),"record original actual native MRT bytes before shadow passes");
    require(FAILED(shadows.record(nullptr))&&!shadows.recorded(),"missing shadow command list preserves valid retry");
    require(SUCCEEDED(shadows.record(commands.list()))&&shadows.recorded(),"production native cascade depth draws");
    require(FAILED(shadows.record(commands.list())),"single-use native shadow generation");
    TerrainDeferredSceneFrame deferred; DirectionalShadowVisibilityFrame visibility;
    require(SUCCEEDED(deferred.record(device,commands.list(),receiver.input)),"actual receiver deferred native MRT/depth copy");
    hr=visibility.record(device,commands.list(),shadows,deferred,projectionOverride,&diagnostics);
    if(FAILED(hr)) std::cerr<<"visibility 0x"<<std::hex<<hr<<std::dec<<" "<<diagnostics<<std::endl;
    require(SUCCEEDED(hr)&&visibility.validFor(801,{size,size})&&visibility.matchesDevice(device),"native depth-cascade receiving frame");
    TerrainLightingDiagnosticFrame lighting; const auto lp=lightingParameters();
    { LegacyDiagnosticScope legacy(device); hr=lighting.record(device,commands.list(),deferred,lp,&diagnostics,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,false,&visibility); }
    if(FAILED(hr)) std::cerr<<"lighting 0x"<<std::hex<<hr<<std::dec<<" "<<diagnostics<<std::endl;
    require(SUCCEEDED(hr),"actual production lighting consumes native GPU visibility descriptor");
    std::array<CloudReadback,4> mapReadbacks; CloudReadback visReadback,depthReadback,diffuseReadback,normalReadback,litReadback;
    for(unsigned c=0;c<4;++c) {
        auto* map=shadows.resource(c); const auto e=shadows.parameters().cascadeExtent[c];
        transition(commands.list(),map,shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(mapReadbacks[c].create(device,map,e.width,e.height))&&SUCCEEDED(mapReadbacks[c].record(commands.list(),map)),"owned generated native cascade depth readback");
    }
    transition(commands.list(),visibility.resource(),shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(visReadback.create(device,visibility.resource(),size,size))&&SUCCEEDED(visReadback.record(commands.list(),visibility.resource())),"owned native visibility readback");
    transition(commands.list(),deferred.depth(),shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(commands.list(),deferred.resource(0),shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(commands.list(),deferred.resource(2),shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(depthReadback.create(device,deferred.depth(),size,size))&&SUCCEEDED(depthReadback.record(commands.list(),deferred.depth()))&&
        SUCCEEDED(diffuseReadback.create(device,deferred.resource(0),size,size))&&SUCCEEDED(diffuseReadback.record(commands.list(),deferred.resource(0)))&&
        SUCCEEDED(normalReadback.create(device,deferred.resource(2),size,size))&&SUCCEEDED(normalReadback.record(commands.list(),deferred.resource(2)))&&
        SUCCEEDED(litReadback.create(device,lighting.color(),size,size))&&SUCCEEDED(litReadback.record(commands.list(),lighting.color())),"source native MRT/depth and lit HDR readbacks");
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"authoritative consumer fence before generation release");
    Result result; for(unsigned c=0;c<4;++c) { require(SUCCEEDED(mapReadbacks[c].copyR32f(result.maps[c])),"decode generated native shadow depth");
        require(result.maps[c].size()==expected[c].size(),"cascade independently bounded extent");
        for(std::size_t i=0;i<expected[c].size();++i) close(result.maps[c][i],expected[c][i],"actual production shadow raster vs independent geometry/skin/cutoff/cull/depth oracle",.000003f);
    }
    require(SUCCEEDED(visReadback.copyR32f(result.visibility))&&SUCCEEDED(depthReadback.copyR32f(result.depth))&&
        SUCCEEDED(diffuseReadback.copyRgba32f(result.diffuse))&&SUCCEEDED(normalReadback.copyRgba32f(result.normal))&&
        SUCCEEDED(litReadback.copyRgba32f(result.lit)),"decode native receiving and final lighting pixels");
    std::vector<float> originalDiffuse,originalNormal;
    require(SUCCEEDED(originalDiffuseReadback.copyRgba32f(originalDiffuse))&&SUCCEEDED(originalNormalReadback.copyRgba32f(originalNormal))&&originalDiffuse==result.diffuse&&originalNormal==result.normal,
        "shadow generation/receiving preserves original native diffuse and encoded normal bytes exactly");
    for(unsigned y=0;y<size;++y) for(unsigned x=0;x<size;++x) {
        const auto i=y*size+x; const bool covered=!half||x<size/2; const float z=covered?receiverDepth:1;
        close(result.depth[i],z,"native shadow passes preserve receiver D32 depth exactly",.0000001f);
        const float expectedVisibility=visibilityOracle(p,expected,x,y,z,projectionOverride);
        close(result.visibility[i],expectedVisibility,"native four-cascade visibility vs independent stock scalar PCF/eye/top-left oracle",.006f);
        V4 diffuse{},normal{}; std::copy_n(result.diffuse.data()+i*4,4,diffuse.data()); std::copy_n(result.normal.data()+i*4,4,normal.data());
        const auto wanted=shadeTerrainLightingDiagnostic(diffuse,normal,z,lp,expectedVisibility);
        for(unsigned c=0;c<4;++c) close(result.lit[i*4+c],wanted[c],"final native shadow-receiving HDR lighting scalar oracle",.006f);
    }
    return result;
}
static Result render(ID3D12Device* device,ID3D12CommandQueue* queue,Casts casts,DirectionalShadowParameters p=parameters(),float receiverDepth=.5f,bool half=false,const M4* projectionOverride=nullptr) {
    auto snapshot=capture(p,casts);
    return renderCaptured(device,queue,std::move(snapshot),std::move(casts),p,receiverDepth,half,projectionOverride);
}
static Casts oneCaster(Caster caster=Caster{}) { Casts result; for(auto& cascade:result) cascade.push_back(caster); return result; }
static void gpuCompactSampling(ID3D12Device* device,ID3D12CommandQueue* queue,SkyTextureSnapshot source,std::uint32_t selector,float lod) {
    DirectionalShadowMaskImage packed; require(packDirectionalShadowMask(source,selector,packed)==SkyTextureCheck::Ready,"GPU exact mask packing");
    SkyTextureUpload original; DirectionalShadowMaskUpload compact;
    require(SUCCEEDED(original.create(device,source))&&SUCCEEDED(compact.create(device,packed)),"original full and production compact texture uploads");
    require(original.sampler.Filter==compact.sampler.Filter&&original.sampler.AddressU==compact.sampler.AddressU&&original.sampler.AddressV==compact.sampler.AddressV&&original.sampler.MaxLOD==compact.sampler.MaxLOD,"compact upload exact effective sampler/max-mip parity");
    source={}; packed={}; // Both GPU upload owners retain caller bytes independently through the fence.
    static const char* shader=R"(
cbuffer C:register(b0) { float4 uvControl; float2 controls; };
Texture2D<float4> originalImage:register(t0); Texture2D<float> compactImage:register(t1); SamplerState capturedSampler:register(s0);
float4 vs(uint id:SV_VertexID):SV_Position { float2 uv=float2((id<<1)&2,id&2); return float4(uv*float2(2,-2)+float2(-1,1),0,1); }
float2 ps(float4 pos:SV_Position):SV_Target {
    float2 uv=pos.xy/32*uvControl.xy+uvControl.zw; uint selector=(uint)controls.y;
    float4 full=originalImage.SampleLevel(capturedSampler,uv,controls.x);
    float wanted=selector==0?0:selector==1?1:full[selector-6403];
    return float2(wanted,compactImage.SampleLevel(capturedSampler,uv,controls.x));
})";
    Com<ID3DBlob> vs,ps,error,serialized; require(SUCCEEDED(D3DCompile(shader,std::strlen(shader),"compact-mask-sampling",nullptr,nullptr,"vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vs,&error))&&
        SUCCEEDED(D3DCompile(shader,std::strlen(shader),"compact-mask-sampling",nullptr,nullptr,"ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&ps,&error)),"independent original/compact sampling probe shaders");
    D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0}};
    D3D12_ROOT_PARAMETER roots[3]={}; roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; roots[0].Constants={0,0,6}; roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    for(unsigned i=0;i<2;++i) { roots[i+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; roots[i+1].DescriptorTable={1,&ranges[i]}; roots[i+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL; }
    D3D12_ROOT_SIGNATURE_DESC desc={3,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
    require(SUCCEEDED(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error)),"sampling probe root signature serialization");
    Com<ID3D12RootSignature> root; require(SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root))),"sampling probe root signature");
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline={}; pipeline.pRootSignature=root.Get(); pipeline.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; pipeline.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
    pipeline.SampleMask=UINT_MAX; pipeline.SampleDesc.Count=1; pipeline.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pipeline.NumRenderTargets=1; pipeline.RTVFormats[0]=DXGI_FORMAT_R32G32_FLOAT; pipeline.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE; pipeline.RasterizerState.DepthClipEnable=TRUE;
    auto& blend=pipeline.BlendState.RenderTarget[0]; blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE; blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO; blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD; blend.LogicOp=D3D12_LOGIC_OP_NOOP; blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    Com<ID3D12PipelineState> state; require(SUCCEEDED(device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&state))),"sampling probe pipeline");
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT; D3D12_RESOURCE_DESC target={}; target.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    target.Width=target.Height=size; target.DepthOrArraySize=target.MipLevels=1; target.Format=DXGI_FORMAT_R32G32_FLOAT; target.SampleDesc.Count=1; target.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    Com<ID3D12Resource> color; require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&target,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&color))),"sampling probe lossless float pair target");
    D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=1; Com<ID3D12DescriptorHeap> rtv,srv,sampler;
    require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv))),"sampling probe RTV"); device->CreateRenderTargetView(color.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
    hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors=2; hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&srv))),"sampling probe source SRVs"); auto cpu=srv->GetCPUDescriptorHandleForHeapStart(); device->CreateShaderResourceView(original.texture.Get(),&original.srv,cpu);
    cpu.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); device->CreateShaderResourceView(compact.texture.Get(),&compact.srv,cpu);
    hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER; hd.NumDescriptors=1; require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&sampler))),"sampling probe actual sampler"); device->CreateSampler(&compact.sampler,sampler->GetCPUDescriptorHandleForHeapStart());
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&original.record(commands.list())&&compact.record(commands.list()),"sampling probe owned texture copies");
    const auto handle=rtv->GetCPUDescriptorHandleForHeapStart(); commands.list()->OMSetRenderTargets(1,&handle,FALSE,nullptr); D3D12_VIEWPORT vp={0,0,float(size),float(size),0,1}; D3D12_RECT scissor={0,0,size,size};
    commands.list()->RSSetViewports(1,&vp); commands.list()->RSSetScissorRects(1,&scissor); ID3D12DescriptorHeap* heaps[]={srv.Get(),sampler.Get()}; commands.list()->SetDescriptorHeaps(2,heaps);
    commands.list()->SetGraphicsRootSignature(root.Get()); commands.list()->SetPipelineState(state.Get()); const std::array<float,6> constants{{3.25f,2.25f,-.75f,-.25f,lod,float(selector)}};
    commands.list()->SetGraphicsRoot32BitConstants(0,6,constants.data(),0); commands.list()->SetGraphicsRootDescriptorTable(1,srv->GetGPUDescriptorHandleForHeapStart()); commands.list()->SetGraphicsRootDescriptorTable(2,sampler->GetGPUDescriptorHandleForHeapStart());
    commands.list()->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); commands.list()->DrawInstanced(3,1,0,0); transition(commands.list(),color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    CloudReadback readback; require(SUCCEEDED(readback.create(device,color.Get(),size,size))&&SUCCEEDED(readback.record(commands.list(),color.Get()))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"sampling original/compact authoritative consumer fence");
    std::vector<float> pixels; require(SUCCEEDED(readback.copyRgba32f(pixels)),"sampling original/compact float-pair readback");
    for(std::size_t i=0;i<pixels.size();i+=4) close(pixels[i],pixels[i+1],"compact sampled alpha preserves exact old native hardware SRV result including cutoff boundary precision",0);
}
static void gpuCompactParity(ID3D12Device* device,ID3D12CommandQueue* queue) {
    SkyTextureSnapshot source; source.resource=19510; source.role=SkyTextureRole::Environment; source.format=SkyTextureFormat::SRGBA8;
    source.u=SkyTextureWrap::Mirror; source.v=SkyTextureWrap::Repeat; source.filter=SkyTextureFilter::Trilinear; source.lastMip=1;
    source.mips={{2,2,{0,43,127,0,64,89,173,85,128,157,223,170,255,197,255,255}},{1,1,{93,147,211,113}}}; source.revision=skyTextureContentRevision(source);
    for(auto selector:{6403u,6404u,6405u,6406u,0u,1u}) gpuCompactSampling(device,queue,source,selector,.375f);
    source.filter=SkyTextureFilter::Linear; gpuCompactSampling(device,queue,source,6403,0);
    source.filter=SkyTextureFilter::Point; gpuCompactSampling(device,queue,source,6406,0);
    auto floats=image(19511,{{.1f,.3f,.7f,-.3f},{.5f,.7f,.9f,.50000006f},{.9f,1.1f,1.3f,1.1f},{1.3f,1.5f,1.7f,2.2f}},2,2); floats.u=SkyTextureWrap::Mirror; floats.v=SkyTextureWrap::Repeat; floats.filter=SkyTextureFilter::Linear;
    gpuCompactSampling(device,queue,floats,6406,0); gpuCompactSampling(device,queue,floats,6404,0);
    std::cout<<"[PASS] Compact mask actual GPU sampling equals original full SRV exactly: all effective channels/constants, sRGB hardware decode before bilinear/trilinear interpolation, point/linear/mips, mirrored/repeating UV, float alpha outside UNORM and caller destruction"<<std::endl;
}
static void gpuCapacity(ID3D12Device* device,ID3D12CommandQueue* queue) {
    constexpr unsigned totalDraws=9000,perCascade=totalDraws/4;
    Casts casts; for(auto& cascade:casts) cascade.assign(perCascade,Caster(-1,1,-1,1,.9f));
    casts[3].back()=Caster(-.5f,.25f,-.25f,.75f,.125f);
    auto p=parameters(); p.inverseProjection[10]=-40; for(auto& m:p.eyeToShadow) m[10]=-.025f;
    const auto output=render(device,queue,std::move(casts),p,.55f);
    for(unsigned c=0;c<3;++c) for(float depth:output.maps[c]) close(depth,.9f,"9000-draw tape retains independent first three cascades",.000003f);
    close(output.maps[3][8*size+12],.125f,"actual final caster after old8192 boundary updates fourth native depth map",.000003f);
    close(output.visibility[8*size+12],0,"actual final >8192 caster shadows fourth-cascade receiver interior");
    close(output.visibility[24*size+24],1,"9000-draw tail has bounded asymmetric receiving footprint");
    std::cout<<"[PASS] Actual hardware9000-draw tape (2250/cascade), all owned draw ranges retained, final >8192 caster changes native depth/visibility/HDR footprint after producer destruction"<<std::endl;
}
static void gpuSharedGeometry(ID3D12Device* device,ID3D12CommandQueue* queue) {
    Caster base(-.5f,.25f,-.25f,.75f,.25f); Casts casts;
    for(auto& cascade:casts) cascade.push_back(base);
    casts[0][0].matrices.modelViewProjection[3]=-.25f;
    auto& legacy=casts[1][0]; legacy.state.mask=DirectionalShadowMask::LegacyMask; legacy.state.minimumAlpha=.5f;
    legacy.texture=image(20700,{{1,1,1,.1f},{1,1,1,.9f}},2,1); legacy.animation[3]=.5f; legacy.matrices.modelViewProjection[3]=.25f;
    auto& pbr=casts[2][0]; pbr.state.mask=DirectionalShadowMask::PbrMask; pbr.state.minimumAlpha=.4f;
    pbr.texture=image(20701,{{1,1,1,.5f}}); pbr.matrices.modelViewProjection[7]=-.25f;
    auto& rigged=casts[3][0]; rigged.skinned=true; rigged.matrices.skin.joints={{{1,0,0,.125f,0,1,0,0,0,0,1,0}},{{1,0,0,.625f,0,1,0,0,0,0,1,0}}};
    auto p=parameters(); p.inverseProjection[10]=-40; for(auto& matrix:p.eyeToShadow) matrix[10]=-.025f;
    auto snapshot=capture(p,casts);
    require(snapshot.vertices().size()==4&&snapshot.indices().size()==6&&snapshot.draws().size()==4,
        "actual mixed static/rigged/masked cascade draws reuse one exact geometry range");
    const auto result=renderCaptured(device,queue,std::move(snapshot),std::move(casts),p,.55f);
    require(result.maps[0]!=result.maps[1]&&result.maps[1]!=result.maps[3],"shared bytes retain three distinct actual transformed caster footprints");
    for(float value:result.maps[2]) close(value,1,"PBR vertex-alpha cutoff remains independent of shared opaque/Legacy geometry",.000003f);
    for(float value:result.maps[1]) require(value==1||std::abs(value-.25f)<.000003f,"animated Legacy atlas survivor retains exact depth");
    const auto omitted=capture(p,Casts{});
    const auto unshadowed=renderCaptured(device,queue,omitted,Casts{},p,.55f);
    require(result.visibility!=unshadowed.visibility&&result.lit!=unshadowed.lit,
        "shared fourth-cascade palette produces real native receiver and HDR shadow contribution");
    Caster invisible(3,4,-.5f,.5f,.9f),tail(-.5f,.25f,-.25f,.75f,.125f);
    auto large=sharedLargeTape(p,invisible,tail); Casts scalarCasts;
    for(auto& cascade:scalarCasts) cascade.push_back(invisible); scalarCasts[3].push_back(tail);
    // Replaying identical fill triangles has the same coverage as one quad.
    // The independent scalar model therefore rasterizes each quad once; it
    // does not obtain the expected image from the newly shared flat tape.
    const auto output=renderCaptured(device,queue,std::move(large),std::move(scalarCasts),p,.55f);
    for(unsigned c=0;c<3;++c) for(float value:output.maps[c]) close(value,1,"large repeated off-clip tape leaves first three maps clear",.000003f);
    close(output.maps[3][8*size+12],.125f,"last6144-index caster after former aggregate cap is actually drawn",.000003f);
    close(output.visibility[8*size+12],0,"last formerly rejected caster darkens native fourth-cascade receiver");
    close(output.visibility[24*size+24],1,"last caster keeps its asymmetric bounded footprint");
    require(output.lit!=unshadowed.lit,"last formerly rejected caster changes actual HDR lighting after caller destruction");
    std::cout<<"[PASS] Shared native geometry: four distinct MVP/animated Legacy/PBR cutoff/rigged-palette draws match independent stock scalar maps and HDR; replay index tape oldCap+6144 retains visible final caster without raising unique limits"<<std::endl;
}
static void staticAndReceiving(ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto normal=render(device,queue,oneCaster());
    close(normal.visibility[8*size+12],0,"native light-space caster in front darkens receiver interior");
    close(normal.visibility[24*size+24],1,"native asymmetric upper-left footprint does not invert Y or over-shadow");
    Caster behind(-.5f,.25f,-.25f,.75f,.75f); const auto back=render(device,queue,oneCaster(behind));
    for(float v:back.visibility) close(v,1,"caster behind native receiver stays fully lit");
    const auto empty=render(device,queue,Casts{}); for(float v:empty.visibility) close(v,1,"zero native casters stay fully lit");
    auto disabled=parameters(); disabled.enabled=false; disabled.clip={}; disabled.cascadeExtent={}; disabled.inverseProjection={}; disabled.eyeToShadow={};
    const auto off=render(device,queue,Casts{},disabled); for(float v:off.visibility) close(v,1,"disabled shadows own clear neutral cascades and exact lit visibility");
    auto offaxis=parameters(); offaxis.inverseProjection={{1.3f,.2f,0,0,.25f,.9f,0,0,0,0,-2,0,.15f,-.1f,0,1}};
    render(device,queue,oneCaster(),offaxis,.5f,true);
    auto perLayer=offaxis.inverseProjection; perLayer[12]=-.35f; render(device,queue,oneCaster(),offaxis,.5f,false,&perLayer);
    Caster offCamera(1.25f,2.f,-.25f,.75f,.25f); offCamera.matrices.modelViewProjection[3]=-1.75f;
    const auto outside=render(device,queue,oneCaster(offCamera));
    require(outside.maps==normal.maps,"actual light-stage off-camera caster produces the same valid native shadow footprint");
    Caster scaled(-1,1,-1,1,.25f); scaled.matrices.modelViewProjection[0]=.375f; scaled.matrices.modelViewProjection[3]=-.125f;
    scaled.matrices.modelViewProjection[5]=.5f; scaled.matrices.modelViewProjection[7]=.25f;
    require(render(device,queue,oneCaster(scaled)).maps==normal.maps,"actual static light MVP includes object transform exactly once");
    std::cout<<"[PASS] Native shadow casting -> actual receiver -> visibility -> HDR: front/behind/empty, asymmetric native top-left maps, off-camera casters, actual static MVP, off-axis and per-layer projection, background and unchanged native depth"<<std::endl;
}
static void masksAndSkin(ID3D12Device* device,ID3D12CommandQueue* queue) {
    Caster legacy; legacy.state.mask=DirectionalShadowMask::LegacyMask; legacy.state.minimumAlpha=.5f;
    for(auto& v:legacy.vertices) v.color[3]=0;
    const auto raw=render(device,queue,oneCaster(legacy)); close(raw.maps[0][8*size+12],.25f,"stock Legacy equality raw texture alpha survives despite zero vertex alpha");
    legacy.state.minimumAlpha=std::nextafter(.5f,1.f);
    const auto cutoff=render(device,queue,oneCaster(legacy)); for(float d:cutoff.maps[0]) close(d,1,"raw Legacy alpha nextafter cutoff discards");
    Caster pbr; pbr.state.mask=DirectionalShadowMask::PbrMask; pbr.state.minimumAlpha=.5f;
    const auto pbrDiscard=render(device,queue,oneCaster(pbr)); for(float d:pbrDiscard.maps[0]) close(d,1,"PBR mask texture alpha times active vertex alpha discards");
    pbr.state.minimumAlpha=.5f*128.f/255; render(device,queue,oneCaster(pbr));
    pbr.state.minimumAlpha=std::nextafter(pbr.state.minimumAlpha,1.f); render(device,queue,oneCaster(pbr));
    legacy.state.minimumAlpha=.5f; legacy.texture=image(19010,{{.8f,.2f,.1f,.1f},{.1f,.8f,.3f,.9f}},2,1);
    render(device,queue,oneCaster(legacy)); legacy.animation[3]=.5f; render(device,queue,oneCaster(legacy));
    pbr.texture=legacy.texture; pbr.state.minimumAlpha=.4f; pbr.animation[3]=.5f;
    pbr.state.baseColorTransform={{-1,1,0,0,1,0,0,0}}; render(device,queue,oneCaster(pbr));
    pbr.state.textureSwizzle[3]=6403; render(device,queue,oneCaster(pbr));
    pbr.texture=image(19010,{{1,1,1,.2f},{1,1,1,.4f},{1,1,1,.6f},{1,1,1,.9f}},2,2);
    for(auto& v:pbr.vertices) v.uv={.15f,.3f}; pbr.state.textureSwizzle[3]=6406;
    pbr.state.baseColorTransform={{1,1,1.57079632679f,0,0,1,0,0}}; render(device,queue,oneCaster(pbr));
    legacy.animation[3]=1.f; legacy.texture.u=SkyTextureWrap::Repeat; const auto repeat=render(device,queue,oneCaster(legacy));
    legacy.texture.u=SkyTextureWrap::Clamp; const auto clamp=render(device,queue,oneCaster(legacy));
    require(repeat.maps!=clamp.maps,"actual mask sampler repeat versus clamp changes silhouette for animated UV outside atlas");
    pbr.texture=image(19010,{{1,1,1,1}}); pbr.texture.format=SkyTextureFormat::SRGBA8; pbr.texture.mips[0].bytes={128,255,255,255};
    pbr.texture.revision=skyTextureContentRevision(pbr.texture); pbr.state.textureSwizzle[3]=6403; pbr.state.minimumAlpha=.15f;
    render(device,queue,oneCaster(pbr)); pbr.state.minimumAlpha=.1f; render(device,queue,oneCaster(pbr));
    Caster skin(-.75f,0,-.25f,.75f,.25f); skin.skinned=true;
    skin.matrices.skin.joints={{{1,0,0,-.125f,0,1,0,0,0,0,1,0}},{{1,0,0,.375f,0,1,0,0,0,0,1,0}}};
    skin.matrices.modelView[3]=0; const auto rigged=render(device,queue,oneCaster(skin));
    const auto plain=render(device,queue,oneCaster()); require(rigged.maps==plain.maps,"normalized unequal two-joint weights match independent static footprint");
    auto groups=oneCaster(skin); Caster second=skin; second.state.mask=DirectionalShadowMask::LegacyMask; second.texture=image(19011,{{1,1,1,.9f}});
    for(auto& cascade:groups) cascade.push_back(second); render(device,queue,groups);
    std::cout<<"[PASS] Native stock Legacy/PBR shadow alpha distinctions/equality, animated SL UV then KHR negative scale, effective swizzle, static and unequal-weight rigged multi-image draws own independent matrices/palettes/images after producer destruction"<<std::endl;
}
static void cascadesAndRaster(ID3D12Device* device,ID3D12CommandQueue* queue) {
    Casts casts; for(unsigned c=0;c<4;++c) casts[c].push_back(Caster(-.875f+c*.375f,-.5f+c*.375f,-.75f,.75f,.1f));
    auto p=parameters(); p.inverseProjection[10]=-40; for(auto& m:p.eyeToShadow) m[10]=-.025f;
    for(float eyeDepth:{1.f,4.f,6.f,8.f,12.f,16.f,22.f,31.f,34.f}) render(device,queue,casts,p,eyeDepth/40);
    p.replaceShadows=true; p.penumbra=1.7f; render(device,queue,casts,p,.15f);
    p.sunDirection={1,0,0}; p.moonDirection={0,0,1}; p.offset=.1f; p.sunUp=true; const auto day=render(device,queue,casts,p,.15f);
    p.sunUp=false; const auto night=render(device,queue,casts,p,.15f); require(day.visibility!=night.visibility,"effective sun versus moon direction changes offset/slope receiving");
    Caster c; c.state.cullEnabled=true; c.state.cullFace=0x404; const auto culled=render(device,queue,oneCaster(c)); for(float d:culled.maps[0]) close(d,1,"actual front-face cull eliminates caster");
    c.state.cullEnabled=false; c.state.depthWrite=false; const auto readonly=render(device,queue,oneCaster(c)); for(float d:readonly.maps[0]) close(d,1,"read-only shadow draw cannot modify cascade depth");
    c.state.depthWrite=true; c.state.depthTest=false; render(device,queue,oneCaster(c)); c.state.depthTest=true;
    for(auto& v:c.vertices) v.position[2]=-.25f; c.state.depthClamp=false; render(device,queue,oneCaster(c));
    c.state.depthClamp=true; const auto clamped=render(device,queue,oneCaster(c)); close(clamped.maps[0][8*size+12],0,"captured GL depth clamp keeps near-plane caster and writes clamped native depth");
    c.state.depthClamp=false; for(auto& v:c.vertices) v.position[2]=.25f;
    c.state.depthWrite=true; c.state.polygonOffsetFill=true; c.state.polygonOffsetDepthUnit=0x1p-23f; c.state.polygonOffsetUnits=-32;
    render(device,queue,oneCaster(c)); c.state.polygonOffsetFactor=-1; for(auto& v:c.vertices) v.position[2]=v.position[0]<0?.2f:.7f; render(device,queue,oneCaster(c));
    auto clampReference=parameters();
    for(bool poisson:{false,true}) {
        clampReference.replaceShadows=poisson; clampReference.bias=2;
        const auto high=render(device,queue,oneCaster(),clampReference); close(high.visibility[24*size+24],1,"stock fixed D24 clamps comparison reference above one against clear one");
        clampReference.bias=-2; const auto low=render(device,queue,oneCaster(),clampReference); for(float v:low.visibility) close(v,1,"stock fixed D24 clamps comparison reference below zero");
    }
    std::cout<<"[PASS] Native four distinct cascade footprints, pure splits/overlaps/far fade, legacy and Poisson PCF, sun/moon offset, captured cull/depth-write and measured polygon units/slope"<<std::endl;
}
static void gpuAdmission(ID3D12Device* device,ID3D12CommandQueue* queue,IDXGIFactory6* factory) {
    auto packet=capture(parameters(),Casts{}); DirectionalShadowRenderer renderer;
    require(FAILED(renderer.create(nullptr,packet))&&!renderer.ready(),"missing native shadow device rejects before attempt");
    DirectionalShadowSnapshot missing; require(FAILED(renderer.create(device,missing))&&!renderer.ready(),"unready native caster packet rejects before attempt");
    require(SUCCEEDED(renderer.create(device,packet)),"renderer same-object corrected admission retry");
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native shadow admission commands");
    Com<IDXGIAdapter> warp; require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp))),"distinct WARP adapter for actual foreign canonical device");
    Com<ID3D12Device> otherDevice; require(SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&otherDevice))),"second canonical device for foreign negative controls");
    Com<IUnknown> nativeIdentity,foreignIdentity; require(SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&nativeIdentity)))&&SUCCEEDED(otherDevice.As(&foreignIdentity))&&nativeIdentity.Get()!=foreignIdentity.Get(),"foreign device control has genuinely distinct COM identity");
    D3D12_COMMAND_QUEUE_DESC qd={}; Com<ID3D12CommandQueue> otherQueue; require(SUCCEEDED(otherDevice->CreateCommandQueue(&qd,IID_PPV_ARGS(&otherQueue))),"foreign queue");
    CloudCommandContext foreign; require(SUCCEEDED(foreign.create(otherDevice.Get(),otherQueue.Get()))&&SUCCEEDED(foreign.begin()),"foreign direct list");
    require(FAILED(renderer.record(foreign.list()))&&!renderer.recorded(),"foreign shadow command list rejects before any upload/state transition");
    require(SUCCEEDED(renderer.record(commands.list())),"renderer same-object valid recording retry");
    Receiver receiver; receiver.create(device,queue,.5f); TerrainDeferredSceneFrame deferred;
    require(SUCCEEDED(deferred.record(device,commands.list(),receiver.input)),"admission actual receiver copied native MRTs");
    DirectionalShadowRenderer pending; require(SUCCEEDED(pending.create(device,packet)),"ready unrecorded depth generation");
    DirectionalShadowVisibilityFrame visibility;
    require(FAILED(visibility.record(device,commands.list(),pending,deferred))&&!visibility.resource(),"receiver refuses unrecorded native cascades before commands");
    require(FAILED(visibility.record(device,foreign.list(),renderer,deferred))&&!visibility.resource(),"receiver refuses foreign canonical list before commands");
    require(FAILED(visibility.record(otherDevice.Get(),commands.list(),renderer,deferred))&&!visibility.resource(),"receiver refuses foreign device generation");
    auto singular=M4{}; require(FAILED(visibility.record(device,commands.list(),renderer,deferred,&singular))&&!visibility.resource(),"receiver refuses singular per-layer projection before attempt");
    auto invalid=identity(); invalid[3]=std::numeric_limits<float>::quiet_NaN();
    require(FAILED(visibility.record(device,commands.list(),renderer,deferred,&invalid))&&!visibility.resource(),"receiver refuses nonfinite per-layer projection before attempt");
    auto p=parameters(); p.identity.frame=802; auto wrongPacket=capture(p,Casts{}); DirectionalShadowRenderer wrongFrame;
    require(SUCCEEDED(wrongFrame.create(device,wrongPacket))&&SUCCEEDED(wrongFrame.record(commands.list())),"wrong frame owns separate complete GPU depth generation");
    require(FAILED(visibility.record(device,commands.list(),wrongFrame,deferred))&&!visibility.resource(),"receiver refuses cross-frame maps without poisoning valid retry");
    require(SUCCEEDED(visibility.record(device,commands.list(),renderer,deferred))&&visibility.validFor(801,{size,size}),"receiver same-object corrected native generation retry");
    require(!visibility.validFor(802,{size,size})&&!visibility.validFor(801,{size-1,size})&&!visibility.matchesDevice(otherDevice.Get()),"visibility strict frame/extent/canonical device identity");
    Receiver receiver802; receiver802.create(device,queue,.5f,false,802); TerrainDeferredSceneFrame deferred802; DirectionalShadowVisibilityFrame visibility802;
    require(SUCCEEDED(deferred802.record(device,commands.list(),receiver802.input))&&SUCCEEDED(visibility802.record(device,commands.list(),wrongFrame,deferred802)),"separate valid foreign-frame native receiving resource");
    TerrainLightingDiagnosticFrame lighting; const auto lp=lightingParameters(); DirectionalShadowVisibilityFrame unready;
    const auto attempt=[&](ID3D12Device* d,ID3D12GraphicsCommandList* list,const DirectionalShadowVisibilityFrame* v,const TerrainSunShadowSnapshot* cpu=nullptr) {
        LegacyDiagnosticScope legacy(d);
        return lighting.record(d,list,deferred,lp,nullptr,cpu,nullptr,nullptr,nullptr,nullptr,nullptr,false,v);
    };
    require(FAILED(attempt(device,commands.list(),&unready))&&!lighting.color(),"lighting rejects unready native visibility");
    require(FAILED(attempt(device,commands.list(),&visibility802))&&!lighting.color(),"lighting rejects mismatched native visibility frame");
    require(FAILED(attempt(device,foreign.list(),&visibility))&&!lighting.color(),"lighting rejects foreign canonical list before resource allocation/commands");
    require(FAILED(attempt(otherDevice.Get(),commands.list(),&visibility))&&!lighting.color(),"lighting rejects foreign native visibility device");
    TerrainSunShadowSnapshot cpu; cpu.extent={size,size}; cpu.texels.assign(size*size,1);
    require(FAILED(attempt(device,commands.list(),&visibility,&cpu))&&!lighting.color(),"lighting rejects simultaneous CPU mask and native generated visibility");
    require(SUCCEEDED(attempt(device,commands.list(),&visibility))&&lighting.color(),"lighting same-object corrected native-only visibility retry");
    CloudReadback readback; require(SUCCEEDED(readback.create(device,lighting.color(),size,size))&&SUCCEEDED(readback.record(commands.list(),lighting.color()))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"admission valid retry completes native lighting consumer fence");
    V4 value{}; require(SUCCEEDED(readback.copyRgbaPixel(12,8,value))&&value[0]>0&&std::isfinite(value[0]),"admission corrected retry produces actual lit HDR pixels");
    std::cout<<"[PASS] Native shadow renderer/receiver/lighting strict ready/recorded/frame/extent/device/projection/CPU-mask exclusion preflight, foreign-list rejection, same-object valid retries and final consumer fence"<<std::endl;
}
int main(int argc,char** argv) {
    cpuAdmission(); cpuCapacity(); cpuCompactMasks(); cpuCompactCapacity(); cpuGeometryStore(); cpuSharedDrawInputs(); cpuUniqueIndexBudget(); if(argc==2&&std::strcmp(argv[1],"--capacity-only")==0) return 0;
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"native shadow DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc); if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break; adapter.Reset();
    }
    require(device!=nullptr,"native shadow hardware GPU"); Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"native shadow debug queue");
    primaryMessages=messages.Get();
    D3D12_COMMAND_QUEUE_DESC qd={}; Com<ID3D12CommandQueue> queue; require(SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue))),"native shadow direct queue");
    staticAndReceiving(device.Get(),queue.Get()); masksAndSkin(device.Get(),queue.Get()); cascadesAndRaster(device.Get(),queue.Get()); gpuAdmission(device.Get(),queue.Get(),factory.Get()); gpuCompactParity(device.Get(),queue.Get()); gpuCapacity(device.Get(),queue.Get()); gpuSharedGeometry(device.Get(),queue.Get());
    unsigned warnings=0,legacyClearWarnings=0,legacySamplerWarnings=0;
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) { SIZE_T bytes=0; messages->GetMessage(i,nullptr,&bytes); std::vector<unsigned char> storage(bytes); auto* m=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(messages->GetMessage(i,m,&bytes)),"shadow debug read"); if(m->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<m->pDescription<<std::endl; require(false,"native shadow debug error/corruption"); }
        if(m->Severity==D3D12_MESSAGE_SEVERITY_WARNING) {
            const bool baseline=std::any_of(legacyMessageRanges.begin(),legacyMessageRanges.end(),[i](const auto& range) { return i>=range.first&&i<range.second; });
            if(baseline&&std::strstr(m->pDescription,"did not pass any clear value to resource creation")) ++legacyClearWarnings;
            else if(baseline&&std::strstr(m->pDescription,"ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter")) ++legacySamplerWarnings;
            else { ++warnings; std::cerr<<"D3D12 unexpected warning ID="<<m->ID<<": "<<m->pDescription<<std::endl; }
        }
    }
    require(warnings==0,"native shadow debug warnings");
    std::cout<<"[PASS] Native directional shadow hardware D3D12 debug layer: new/unclassified warnings="<<warnings<<", no errors/corruption; unchanged baseline GrassRenderer/Lighting diagnostics: missing optimized-clear="<<legacyClearWarnings<<", ignored noncomparison sampler="<<legacySamplerWarnings<<std::endl;
    return 0;
}
