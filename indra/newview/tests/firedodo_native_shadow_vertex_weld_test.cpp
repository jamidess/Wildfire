// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// The unchanged directional fixture supplies the independent analytic stock
// caster oracle. It never consumes our remapped vertices or native depth maps.
#define main weldFrozenDirectionalMain
#include "firedodo_native_directional_shadow_test.cpp"
#undef main
#include "../firedodo_native_projector_shadow_scene.h"
#include "../firedodo_native_shadow_vertex_weld.h"

namespace weld_test {
static_assert(sizeof(GrassVertex)==52,"fixture compares every shader-input byte without struct padding");
static std::uint64_t collision(const GrassVertex&) { return 7; }
static std::uint64_t indexCollision(const DirectionalShadowIndexTapeView&) { return 11; }
static bool sameVertex(const GrassVertex& a,const GrassVertex& b) {
    return std::memcmp(&a,&b,sizeof(GrassVertex))==0;
}
static float floatBits(std::uint32_t bits) { float value=0; std::memcpy(&value,&bits,sizeof(value)); return value; }
static void bitChange(float& value) { std::uint32_t bits=0; std::memcpy(&bits,&value,sizeof(bits)); value=floatBits(bits^1u); }
static bool sameStats(const ShadowVertexWeldStats& a,const ShadowVertexWeldStats& b) {
    return a.sourceVertices==b.sourceVertices&&a.ownedVertices==b.ownedVertices&&a.mergedVertices==b.mergedVertices;
}
static void corners(const std::vector<GrassVertex>& before,const std::vector<std::uint32_t>& original,
    const std::vector<GrassVertex>& after,const std::vector<std::uint32_t>& remapped) {
    require(original.size()==remapped.size(),"all original ordered index words survive welding");
    for(std::size_t at=0;at<original.size();++at) {
        require(original[at]<before.size()&&remapped[at]<after.size(),"both original and remapped local lookups are bounded");
        require(sameVertex(before[original[at]],after[remapped[at]]),"every ordered fetched corner keeps all 52 position/normal/UV/color/skin bytes");
    }
}
static void cpuBytes() {
    Caster caster; const auto base=caster.vertices[0];
    std::vector<GrassVertex> original{base,base};
    for(unsigned field=0;field<5;++field) {
        auto v=base;
        switch(field) {
        case 0: bitChange(v.position[0]); break;
        case 1: bitChange(v.normal[0]); break;
        case 2: bitChange(v.uv[1]); break;
        case 3: v.color[3]^=1; break;
        default: bitChange(v.weights[1]); break;
        }
        original.push_back(v);
    }
    auto positive=base; positive.normal[1]=0.f; auto negative=positive; negative.normal[1]=-0.f;
    auto nan=base; nan.normal[2]=floatBits(0x7fc12345u); auto nanChanged=nan; nanChanged.normal[2]=floatBits(0x7fc12344u);
    original.push_back(positive); original.push_back(negative); original.push_back(nan);
    original.push_back(nan); original.push_back(nanChanged);
    std::vector<std::uint32_t> source;
    // Every input is fetched, deliberately out of source order and with newly
    // repeated indices inside triangles. Triangle deletion would break this tape.
    for(std::size_t at=original.size();at>0;--at) source.push_back(static_cast<std::uint32_t>(at-1));
    source.insert(source.end(),{0,1,0,9,10,9});
    auto vertices=original; auto indices=source; ShadowVertexWeldStats stats;
    require(weldShadowVertices(vertices,indices,&stats,collision)==GrassCheck::Ready,"forced hash collision weld admits byte-exact payloads");
    // base==positive, the first two base copies and the two identical NaNs
    // merge; all one-bit changes, signed zero and NaN payload changes stay apart.
    require(stats.sourceVertices==12&&stats.ownedVertices==9&&stats.mergedVertices==3&&vertices.size()==9,
        "forced equal hash does not merge any distinct field/signed-zero/NaN payload bytes");
    corners(original,source,vertices,indices);
    require(indices[12]==indices[13]&&indices[12]==indices[14]&&indices.size()==source.size(),
        "new repeated-index triangle is retained with unchanged ordered index count");
    const auto once=vertices; const auto first=indices;
    require(weldShadowVertices(vertices,indices,&stats,collision)==GrassCheck::Ready&&stats.mergedVertices==0&&
        indices==first&&vertices.size()==once.size(),"same-object second weld is idempotent");
    for(std::size_t at=0;at<vertices.size();++at) require(sameVertex(vertices[at],once[at]),"idempotence keeps every owned vertex byte");
    std::cout<<"[PASS] Byte identity: every ordered corner, position/normal/UV/color/weights one-bit controls, signed zero/NaN payloads, forced collisions, newly repeated triangles and idempotence"<<std::endl;
}
static void cpuUnreferencedAndAdmission() {
    Caster caster; auto original=vertexCopy(caster); original.push_back(original[0]); original.push_back(original[1]);
    original[1].uv[0]=.2f; // The unfetched seam is shader-distinct and must survive.
    const std::vector<std::uint32_t> source{5,0,4}; auto vertices=original; auto indices=source; ShadowVertexWeldStats stats;
    require(weldShadowVertices(vertices,indices,&stats)==GrassCheck::Ready&&vertices.size()==5&&indices==std::vector<std::uint32_t>({0,1,1}),
        "first-reference order precedes preserved original-order distinct unfetched payloads");
    corners(original,source,vertices,indices);
    require(sameVertex(vertices[2],original[1])&&sameVertex(vertices[3],original[2])&&sameVertex(vertices[4],original[3]),
        "unreferenced UV seam plus remaining original bytes are not silently dropped");
    const auto once=vertices; const auto tape=indices;
    require(weldShadowVertices(vertices,indices,&stats)==GrassCheck::Ready&&indices==tape&&vertices.size()==once.size()&&stats.mergedVertices==0,
        "unreferenced preservation also remains idempotent");
    for(unsigned failure=0;failure<3;++failure) {
        vertices=original; indices=source;
        if(failure==0) indices.back()=static_cast<std::uint32_t>(vertices.size());
        if(failure==1) indices.push_back(0);
        if(failure==2) indices.clear();
        const auto savedVertices=vertices; const auto savedIndices=indices;
        stats={91,92,93}; const auto savedStats=stats;
        const auto result=weldShadowVertices(vertices,indices,&stats,collision);
        require(result!=GrassCheck::Ready&&indices==savedIndices&&vertices.size()==savedVertices.size()&&sameStats(stats,savedStats),
            "invalid index/nontriangle/empty input refuses atomically without output or statistic publication");
        for(std::size_t at=0;at<vertices.size();++at) require(sameVertex(vertices[at],savedVertices[at]),"rejected weld does not change any source byte");
        indices=source;
        require(weldShadowVertices(vertices,indices,&stats,collision)==GrassCheck::Ready,"same-object corrected input retries after atomic refusal");
        corners(original,source,vertices,indices);
    }
    std::shared_ptr<const DirectionalShadowOwnedGeometry> retained;
    {
        DirectionalShadowGeometryStore store; vertices=original; indices=source;
        require(weldShadowVertices(vertices,indices,&stats)==GrassCheck::Ready&&
            store.intern(std::move(vertices),std::move(indices),64,96,retained)==GrassCheck::Ready,"welded source moves into unchanged public geometry store");
    }
    for(auto& v:original) v.position={99,99,99};
    require(retained&&retained->vertices.size()==5&&retained->indices==std::vector<std::uint32_t>({0,1,1})&&
        retained->vertices.front().position[0]==-.5f&&retained->vertices[2].uv[0]==.2f,
        "public owned lookup survives source and helper/store destruction with unreferenced bytes intact");
    std::cout<<"[PASS] Ownership/admission: unfetched distinct seams preserved, first-reference ordering, failed index/triangle/empty input is atomic, corrected retry and destroyed-producer lifetime"<<std::endl;
}
static GrassVertex distinctVertex(std::uint32_t ordinal,bool other=false) {
    GrassVertex v; v.position={floatBits(0x3f000000u+ordinal)*(other?-1.f:1.f),2,3};
    v.normal={0,0,1}; v.uv={.25f,.75f}; v.color={255,128,64,32}; v.weights={.25f,1.75f,0,0}; return v;
}
static std::vector<std::uint32_t> allIndices(std::size_t count) {
    std::vector<std::uint32_t> indices; indices.reserve(count+2);
    for(std::size_t at=0;at<count;++at) indices.push_back(static_cast<std::uint32_t>(at));
    while(indices.size()%3) indices.push_back(0); return indices;
}
static void cpuActualVertexBudget() {
    static_assert(DirectionalShadowSnapshot::maxVertices==4194304,"actual unique vertex cap is unchanged");
    static_assert(DirectionalShadowSnapshot::maxIndices==12582912,"actual physical index cap is unchanged");
    constexpr std::size_t remaining=4096,uniqueDraw=1334,rawDraw=5336;
    constexpr auto cap=DirectionalShadowSnapshot::maxVertices,seedCount=cap-remaining;
    DirectionalShadowGeometryStore store;
    std::vector<GrassVertex> seed; seed.reserve(seedCount);
    for(std::size_t at=0;at<seedCount;++at) seed.push_back(distinctVertex(static_cast<std::uint32_t>(at)));
    auto seedIndices=allIndices(seedCount); const auto seedIndexCount=seedIndices.size();
    std::shared_ptr<const DirectionalShadowOwnedGeometry> base,draw,tail; const char* diagnostic=nullptr;
    require(store.intern(std::move(seed),std::move(seedIndices),cap,DirectionalShadowSnapshot::maxIndices,base)==GrassCheck::Ready&&
        store.vertexCount()==seedCount,"old public store owns 4190208 genuinely distinct seed vertices with every seed fetched");
    std::vector<GrassVertex> raw; raw.reserve(rawDraw);
    for(std::size_t at=0;at<rawDraw;++at) raw.push_back(distinctVertex(static_cast<std::uint32_t>(at%uniqueDraw),true));
    const auto rawIndices=allIndices(rawDraw);
    const auto reuses=store.reuseCount(),indexReuses=store.indexReuseCount();
    require(store.intern(std::vector<GrassVertex>(raw),std::vector<std::uint32_t>(rawIndices),cap,DirectionalShadowSnapshot::maxIndices,draw,&diagnostic)==GrassCheck::Limit&&
        !draw&&std::strcmp(diagnostic,"shadow-vertex-count-limit")==0&&store.vertexCount()==seedCount&&store.indexCount()==seedIndexCount&&
        store.reuseCount()==reuses&&store.indexReuseCount()==indexReuses,"actual raw 5336 draw exceeds remaining 4096 vertices atomically under unchanged cap");
    auto compact=raw; auto remapped=rawIndices; ShadowVertexWeldStats stats;
    require(weldShadowVertices(compact,remapped,&stats)==GrassCheck::Ready&&stats.sourceVertices==rawDraw&&stats.ownedVertices==uniqueDraw&&
        stats.mergedVertices==4002,"synthetic rejected draw matching live incoming count byte-welds 5336 to 1334 referenced unique vertices");
    corners(raw,rawIndices,compact,remapped);
    require(store.intern(std::move(compact),std::move(remapped),cap,DirectionalShadowSnapshot::maxIndices,draw)==GrassCheck::Ready&&
        store.vertexCount()==seedCount+uniqueDraw&&draw->indices.size()==rawIndices.size(),"same unchanged store retries complete welded draw below remaining cap without dropped triangles");
    for(std::size_t at=0;at<rawIndices.size();++at) require(sameVertex(raw[rawIndices[at]],draw->vertices[draw->indices[at]]),"public owned stream reconstructs every original over-cap draw corner");
    std::vector<GrassVertex> fill; fill.reserve(remaining-uniqueDraw);
    for(std::size_t at=0;at<remaining-uniqueDraw;++at) fill.push_back(distinctVertex(static_cast<std::uint32_t>(uniqueDraw+at),true));
    auto fillIndices=allIndices(fill.size());
    require(store.intern(std::move(fill),std::move(fillIndices),cap,DirectionalShadowSnapshot::maxIndices,tail)==GrassCheck::Ready&&store.vertexCount()==cap,
        "actual owner reaches exact unchanged 4194304 unique vertex budget after complete welded admission");
    const auto exactIndices=store.indexCount(); const auto exactReuses=store.reuseCount(),exactIndexReuses=store.indexReuseCount();
    std::shared_ptr<const DirectionalShadowOwnedGeometry> over;
    require(store.intern(std::vector<GrassVertex>{distinctVertex(8192,true)},std::vector<std::uint32_t>{0,0,0},cap,DirectionalShadowSnapshot::maxIndices,over,&diagnostic)==GrassCheck::Limit&&
        !over&&std::strcmp(diagnostic,"shadow-vertex-count-limit")==0&&store.vertexCount()==cap&&store.indexCount()==exactIndices&&
        store.reuseCount()==exactReuses&&store.indexReuseCount()==exactIndexReuses,"one true distinct vertex over the real cap still rejects atomically");
    require(store.intern(std::vector<GrassVertex>(draw->vertices),std::vector<std::uint32_t>(draw->indices.begin(),draw->indices.end()),cap,
        DirectionalShadowSnapshot::maxIndices,over)==GrassCheck::Ready&&over==draw&&store.vertexCount()==cap,
        "existing exact owned replay remains admitted at full real cap after failure");
    std::cout<<"[PASS] Actual unchanged vertex limit="<<cap<<" with synthetic payload matching live incoming count: seed="<<seedCount<<", remaining="<<remaining
        <<", raw="<<rawDraw<<" atomic refusal, welded="<<uniqueDraw<<" complete retry, exact fill and one-over guard; full public corner lookup preserved"<<std::endl;
}

static ProjectorShadowParameters projectorParameters() {
    const auto sun=parameters(); ProjectorShadowParameters p; p.identity={801,1,24101,1}; p.extent={size,size}; p.enabled=true;
    p.activeSlots={{true,true}}; p.inverseProjection=sun.inverseProjection; p.clip=sun.clip;
    for(unsigned at=0;at<2;++at) { p.cascadeExtent[at]={size,size}; p.eyeToShadow[at]=sun.eyeToShadow[at]; }
    require(p.valid(),"actual two selected projector parameter packet"); return p;
}
static std::vector<Caster> mixed(unsigned map) {
    std::vector<Caster> casts;
    casts.emplace_back(-.875f,-.5f,-.75f,.5f,.6f);
    casts.emplace_back(-.375f,0.f,-.5f,.75f,.3f);
    casts.emplace_back(.125f,.5f,-.75f,.25f,.2f);
    casts.emplace_back(.625f,.875f,-.5f,.5f,.4f);
    for(unsigned at=0;at<casts.size();++at) {
        auto& c=casts[at]; for(auto& v:c.vertices) { v.uv={.125f+.125f*at,.125f}; v.color[3]=static_cast<std::uint8_t>(128+at*32); v.normal[0]=.125f*map; }
        // Frozen analytic oracle avoids pixel-center edge ties and remains
        // unchanged; its original top-left-rule scope is not broadened here.
        c.matrices.modelViewProjection[7]=float(map)*.0234375f;
    }
    auto& legacy=casts[1]; legacy.state.mask=DirectionalShadowMask::LegacyMask; legacy.state.minimumAlpha=.5f;
    legacy.texture=image(24200+map,{{1,1,1,.1f},{1,1,1,.9f}},2,1); legacy.animation[3]=.5f;
    auto& rigged=casts[2]; rigged.skinned=true; for(auto& v:rigged.vertices) v.weights={.75f,1.25f,0,0};
    rigged.matrices.skin.joints={{{1,0,0,-.0625f,0,1,0,0,0,0,1,0}},{{1,0,0,.1875f,0,1,0,.15625f,0,0,1,0}}};
    rigged.state.mask=DirectionalShadowMask::PbrMask; rigged.state.minimumAlpha=map==2?.6f:.25f;
    rigged.state.baseColorTransform={1,1,0,0,.125f,.25f}; rigged.animation[7]=.25f; rigged.texture=image(24220+map,{{1,1,1,.75f}});
    auto& offset=casts[3]; offset.state.polygonOffsetFill=true; offset.state.polygonOffsetFactor=.75f;
    offset.state.polygonOffsetUnits=8; offset.state.polygonOffsetDepthUnit=1.f/16777215.f; offset.state.cullEnabled=true;
    offset.vertices[1].position[2]+=.125f; offset.vertices[3].position[2]+=.125f;
    return casts;
}
template<unsigned Count,class Parameters>
static SharedShadowCasterSnapshot<Count,Parameters> own(const Parameters& p,const std::array<std::vector<Caster>,Count>& casts,unsigned variant) {
    std::array<std::vector<std::vector<GrassVertex>>,Count> vertices;
    std::array<std::vector<std::vector<std::uint32_t>>,Count> indices;
    std::array<std::vector<DirectionalShadowCasterSource>,Count> draws;
    std::array<DirectionalShadowCascadeSource,Count> sources;
    for(unsigned map=0;map<Count;++map) {
        vertices[map].resize(casts[map].size()); indices[map].resize(casts[map].size());
        for(std::size_t at=0;at<casts[map].size();++at) {
            auto source=casts[map][at].source(24300+map*32+at);
            auto& v=vertices[map][at]; auto& tape=indices[map][at];
            if(variant) {
                for(auto index:casts[map][at].indices) { tape.push_back(static_cast<std::uint32_t>(v.size())); v.push_back(casts[map][at].vertices[index]); }
                // Preserved zero-area source triangle, becoming repeated local
                // indices after welding. It has no extra analytic footprint.
                for(unsigned index:{0u,0u,1u}) { tape.push_back(static_cast<std::uint32_t>(v.size())); v.push_back(casts[map][at].vertices[index]); }
                const auto before=v; const auto original=tape;
                if(variant==2) {
                    ShadowVertexWeldStats stats;
                    require(weldShadowVertices(v,tape,&stats,collision)==GrassCheck::Ready&&stats.sourceVertices==9&&stats.ownedVertices==4&&stats.mergedVertices==5,
                        "actual GPU caster owns all duplicated corner bytes after forced-collision weld");
                    corners(before,original,v,tape);
                    require(tape[6]==tape[7]&&tape.size()==9,"GPU newly repeated-index triangle is retained");
                }
                source.geometry.vertices=v.data(); source.geometry.vertexCount=v.size(); source.geometry.indices=tape.data(); source.geometry.indexCount=tape.size();
            }
            draws[map].push_back(source);
        }
        sources[map]={true,draws[map].data(),draws[map].size()};
    }
    SharedShadowCasterSnapshot<Count,Parameters> snapshot; GrassCaptureDiagnostic diagnostic;
    const auto result=snapshot.capture(p,sources,&diagnostic,indexCollision);
    if(result!=GrassCheck::Ready) std::cerr<<"weld capture="<<int(result)<<" "<<diagnostic.attribute<<std::endl;
    require(result==GrassCheck::Ready&&snapshot.draws().size()==Count*4,"every original per-map draw is owned by unchanged public snapshot");
    for(unsigned map=0;map<Count;++map) for(unsigned at=0;at<4;++at) {
        const auto& draw=snapshot.draws()[map*4+at]; const auto& caster=casts[map][at];
        require(draw.matrices.modelViewProjection==caster.matrices.modelViewProjection&&draw.matrices.modelView==caster.matrices.modelView&&
            draw.matrices.skin.joints==caster.matrices.skin.joints&&draw.geometry.textureMatrix==caster.animation&&draw.state.mask==caster.state.mask&&
            draw.state.minimumAlpha==caster.state.minimumAlpha&&draw.state.baseColorTransform==caster.state.baseColorTransform,
            "original draw matrices/palette/material cutoff/animation remain unchanged across original/raw/welded variants");
    }
    return snapshot;
}
template<unsigned Count,class Parameters>
static std::array<std::vector<float>,Count> gpuCompare(ID3D12Device* device,ID3D12CommandQueue* queue,const Parameters& p,
    std::array<std::vector<Caster>,Count> casts) {
    std::array<std::vector<float>,Count> expected;
    for(unsigned map=0;map<Count;++map) expected[map]=expectedMap(casts[map],p.cascadeExtent[map]);
    std::array<SharedShadowMapRenderer<Count,Parameters>,3> renderers;
    for(unsigned variant=0;variant<3;++variant) {
        auto snapshot=own<Count>(p,casts,variant); std::string diagnostic;
        require(snapshot.vertices().size()==Count*4*(variant==1?9:4)&&snapshot.indices().size()==(variant?9:6),
            "actual original/raw/welded snapshot byte counts and exact retained index tape");
        const auto result=renderers[variant].create(device,snapshot,&diagnostic);
        if(FAILED(result)) std::cerr<<"weld renderer 0x"<<std::hex<<result<<std::dec<<" "<<diagnostic<<std::endl;
        require(SUCCEEDED(result)&&renderers[variant].drawCount()==Count*4,"actual renderer owns every original caster without draw changes");
        snapshot.clear();
    }
    casts={}; // Geometry, images, animation and palette producers are destroyed.
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"one owned direct command generation for all three banks");
    std::array<std::array<CloudReadback,Count>,3> readbacks;
    std::vector<Com<IUnknown>> dependencies;
    for(unsigned variant=0;variant<3;++variant) {
        auto& renderer=renderers[variant];
        require(FAILED(renderer.record(nullptr))&&!renderer.recorded()&&SUCCEEDED(renderer.record(commands.list())),"actual recording retries missing list then records exactly once");
        require(FAILED(renderer.record(commands.list())),"single-use original/raw/welded bank rejects second execution");
        for(unsigned map=0;map<Count;++map) {
            auto* resource=renderer.resource(map); const auto extent=p.cascadeExtent[map];
            transition(commands.list(),resource,shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
            require(SUCCEEDED(readbacks[variant][map].create(device,resource,extent.width,extent.height))&&
                SUCCEEDED(readbacks[variant][map].record(commands.list(),resource)),"actual D32 bank readback with original extents");
        }
        auto retained=renderer.retainDependencies();
        require(!retained.empty(),"actual renderer dependencies retain geometry/skin/masks until final queue fence");
        dependencies.insert(dependencies.end(),retained.begin(),retained.end()); renderer={};
    }
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"all producers/renderers destroyed before one final owning direct queue fence");
    std::array<std::vector<float>,Count> original;
    for(unsigned variant=0;variant<3;++variant) for(unsigned map=0;map<Count;++map) {
        std::vector<float> actual; require(SUCCEEDED(readbacks[variant][map].copyR32f(actual))&&actual.size()==expected[map].size(),"actual original/raw/welded D32 readback size");
        for(std::size_t pixel=0;pixel<actual.size();++pixel) close(actual[pixel],expected[map][pixel],"unchanged frozen analytic stock caster raster oracle",.000003f);
        if(!variant) original[map]=std::move(actual);
        else require(actual==original[map],"original, duplicated raw corner and byte-welded D32 images are bit-identical");
    }
    return original;
}
static void gpuAllMaps(ID3D12Device* device,ID3D12CommandQueue* queue) {
    std::array<std::vector<Caster>,4> sun;
    for(unsigned map=0;map<4;++map) sun[map]=mixed(map);
    // Independent analytic negative controls require visible animated-mask and
    // PBR vertex-alpha cutoffs, preventing vacuous identical empty images.
    auto unanimated=sun[0]; unanimated[1].animation=identity();
    require(expectedMap(sun[0],{size,size})!=expectedMap(unanimated,{size,size}),"original stock animated UV mask changes a visible depth footprint");
    auto hidden=sun[0]; hidden[2].state.minimumAlpha=.9f;
    require(expectedMap(sun[0],{size,size})!=expectedMap(hidden,{size,size}),"original stock PBR vertex alpha/weighted skin cutoff changes a visible footprint");
    const auto four=gpuCompare<4>(device,queue,parameters(),std::move(sun));
    require(four[0]!=four[3]&&four[0]!=four[2],"actual four-map transforms and PBR cutoff retain distinct nonempty map images");
    std::array<std::vector<Caster>,2> projectors; projectors[0]=mixed(0); projectors[1]=mixed(3);
    const auto two=gpuCompare<2>(device,queue,projectorParameters(),std::move(projectors));
    require(two[0]==four[0]&&two[1]==four[3],"actual selected projector bank preserves the same original scene depth as matching sun fixtures");
    std::cout<<"[PASS] Actual SharedShadowMapRenderer 18 D32 images: original/unwelded/welded all four sun and two projector maps, static opaque/animated legacy mask/PBR alpha cutoff+UV transform/weighted skin/cull+bias; bit-identical maps and unchanged .000003 analytic bound; destroyed producers/renderer until two owning fences"<<std::endl;
}
}
int main(int argc,char** argv) {
    using namespace weld_test;
    cpuBytes(); cpuUnreferencedAndAdmission(); cpuActualVertexBudget();
    if(argc==2&&std::strcmp(argv[1],"--cpu-only")==0) return 0;
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"weld D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"weld DXGI factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"weld hardware GPU"); Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"weld debug queue");
    D3D12_COMMAND_QUEUE_DESC descriptor={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&descriptor,IID_PPV_ARGS(&queue))),"weld direct queue");
    gpuAllMaps(device.Get(),queue.Get());
    unsigned warnings=0;
    for(UINT64 at=0;at<messages->GetNumStoredMessages();++at) {
        SIZE_T bytes=0; messages->GetMessage(at,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data()); require(SUCCEEDED(messages->GetMessage(at,message,&bytes)),"weld debug message read");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"weld error/corruption"); }
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING) { ++warnings; std::cerr<<"D3D12 warning ID="<<message->ID<<": "<<message->pDescription<<std::endl; }
    }
    require(warnings==0,"weld new/unclassified debug warnings");
    std::cout<<"[PASS] Weld direct hardware queue: no errors/corruption and warnings="<<warnings<<"; no filters, wider tolerances, oracle changes or message exclusions"<<std::endl;
    return 0;
}
