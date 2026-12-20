// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Source topology is shared independently of vertex payloads. The frozen
// directional fixture supplies the original analytic GL caster oracle; it
// never reads the snapshot, renderer buffers or a native expected image.
#pragma push_macro("main")
#undef main
#define main topologyReusedDirectionalMain
#include "firedodo_native_directional_shadow_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_projector_shadow_scene.h"

namespace topology_test {
using namespace firedodo_native;
static std::uint64_t collision(const DirectionalShadowIndexTapeView&) { return 1; }
static ProjectorShadowParameters projectorParameters() {
    const auto sun=parameters(); ProjectorShadowParameters p;
    p.identity={801,1,21901,1}; p.extent={size,size}; p.enabled=true;
    p.activeSlots={{true,true}}; p.inverseProjection=sun.inverseProjection; p.clip=sun.clip;
    for(unsigned at=0;at<2;++at) { p.cascadeExtent[at]={size,size}; p.eyeToShadow[at]=sun.eyeToShadow[at]; }
    require(p.valid(),"two actual projector map parameter packet"); return p;
}
static std::vector<std::uint32_t> tape(const Caster& c) { return {c.indices.begin(),c.indices.end()}; }
static std::vector<GrassVertex> verts(const Caster& c) { return {c.vertices.begin(),c.vertices.end()}; }
static void cpuStore() {
    Caster caster;
    std::array<std::uint32_t,6> based{};
    for(unsigned at=0;at<6;++at) based[at]=caster.indices[at]+19;
    const DirectionalShadowIndexTapeView local{caster.indices.data(),6,0},external{based.data(),6,19};
    require(directionalShadowIndexTapeEqual(local,external)&&directionalShadowIndexTapeHash(local)==directionalShadowIndexTapeHash(external),
        "independent topology hash/equality normalize an explicitly based external tape");
    std::shared_ptr<const DirectionalShadowOwnedGeometry> seed,changed,countChanged;
    {
        DirectionalShadowGeometryStore store(constantGeometryHash,collision);
        require(store.intern(verts(caster),tape(caster),64,18,seed)==GrassCheck::Ready,"collision seed admitted");
        auto v=verts(caster); v[0].position[0]=-.375f; v[1].uv[0]=.625f; v[2].color[3]=49; v[3].weights[0]=.625f;
        require(store.intern(std::move(v),tape(caster),64,18,changed)==GrassCheck::Ready&&changed!=seed&&
            changed->indices.data()==seed->indices.data()&&store.vertexCount()==8&&store.indexCount()==6&&store.indexReuseCount()==1,
            "different position/UV/color/weights owns distinct vertices while retaining the exact same index allocation");
        v=verts(caster); v.push_back(v.front());
        require(store.intern(std::move(v),tape(caster),64,18,countChanged)==GrassCheck::Ready&&countChanged!=seed&&
            countChanged->indices.data()==seed->indices.data()&&store.vertexCount()==13&&store.indexCount()==6&&store.indexReuseCount()==2,
            "valid identical local topology shares across differing vertex counts");
        std::shared_ptr<const DirectionalShadowOwnedGeometry> duplicate;
        require(store.intern(verts(caster),tape(caster),64,18,duplicate)==GrassCheck::Ready&&duplicate==seed&&store.reuseCount()==1&&store.indexReuseCount()==2,
            "full geometry reuse remains a separate counter and does not charge topology twice");
        v=verts(caster); v[0].normal[0]=-0.f;
        require(store.intern(std::move(v),tape(caster),64,18,duplicate)==GrassCheck::Ready&&duplicate!=seed&&
            duplicate->indices.data()==seed->indices.data()&&store.vertexCount()==17&&store.indexCount()==6&&store.indexReuseCount()==3,
            "signed zero preserves exact vertex identity while independent topology shares");
        auto order=tape(caster); std::rotate(order.begin(),order.begin()+3,order.end());
        require(store.intern(verts(caster),std::move(order),64,18,duplicate)==GrassCheck::Ready&&
            duplicate->indices.data()!=seed->indices.data()&&store.indexCount()==12&&store.indexReuseCount()==3,
            "forced topology hash collision never aliases changed triangle order");
        auto index=tape(caster); index[5]=0;
        require(store.intern(verts(caster),std::move(index),64,18,duplicate)==GrassCheck::Ready&&
            duplicate->indices.data()!=seed->indices.data()&&store.indexCount()==18,
            "forced topology hash collision never aliases one changed local index");
        const auto vertexCount=store.vertexCount(),indexCount=store.indexCount(),reuses=store.indexReuseCount();
        v=verts(caster); v.resize(3); const char* diagnostic=nullptr;
        require(store.intern(std::move(v),tape(caster),64,18,duplicate,&diagnostic)==GrassCheck::InvalidData&&!duplicate&&
            store.vertexCount()==vertexCount&&store.indexCount()==indexCount&&store.indexReuseCount()==reuses,
            "cached tape still checks the current vertex-count bound before publication");
        auto retry=verts(caster); retry[0].position[0]=-.25f;
        require(store.intern(std::move(retry),tape(caster),64,18,duplicate)==GrassCheck::Ready&&
            duplicate->indices.data()==seed->indices.data()&&store.indexCount()==18,
            "corrected distinct-vertex replay admitted at the exact full physical index budget");
    }
    caster.vertices[0].position[0]=99; caster.indices.fill(99);
    require(seed&&changed&&countChanged&&seed->indices==std::vector<std::uint32_t>({0,2,1,2,3,1})&&
        changed->indices.data()==seed->indices.data()&&countChanged->indices.data()==seed->indices.data()&&
        seed->vertices.front().position[0]==-.5f&&changed->vertices.front().position[0]==-.375f,
        "shared immutable local tape and independent vertices survive store and producer destruction");
    std::cout<<"[PASS] Topology store: forced full/index hash collisions, exact order/index, differing vertex counts and position/UV/color/weights, signed zero, separate counters, cached bounds and deep lifetime"<<std::endl;
}
static void cpuStoreBudget() {
    Caster c; DirectionalShadowGeometryStore store(constantGeometryHash,collision);
    std::shared_ptr<const DirectionalShadowOwnedGeometry> a,b; const char* diagnostic=nullptr;
    require(store.intern(verts(c),tape(c),16,9,a)==GrassCheck::Ready,"small physical index seed");
    auto v=verts(c); v[0].position[0]=-.375f;
    require(store.intern(std::move(v),tape(c),16,9,b)==GrassCheck::Ready&&store.indexCount()==6&&store.indexReuseCount()==1,"reused tape does not consume new physical budget");
    const std::vector<std::uint32_t> triangle{3,2,0};
    require(store.intern(verts(c),std::vector<std::uint32_t>(triangle),16,9,b)==GrassCheck::Ready&&store.indexCount()==9,"exact physical index budget includes new unique triangle");
    const auto vertices=store.vertexCount(),reuses=store.indexReuseCount();
    require(store.intern(verts(c),std::vector<std::uint32_t>({3,0,2}),16,9,b,&diagnostic)==GrassCheck::Limit&&!b&&
        std::strcmp(diagnostic,"shadow-index-count-limit")==0&&store.indexCount()==9&&store.vertexCount()==vertices&&store.indexReuseCount()==reuses,
        "one new triangle beyond budget refuses atomically");
    v=verts(c); v[0].position[0]=-.25f;
    require(store.intern(std::move(v),tape(c),16,9,b)==GrassCheck::Ready&&store.indexCount()==9&&store.indexReuseCount()==reuses+1,
        "new unique vertex payload retries with reused tape at exact physical budget");
    auto overVertex=verts(c); overVertex[0].position[0]=-.125f;
    require(store.intern(std::move(overVertex),tape(c),16,9,b,&diagnostic)==GrassCheck::Limit&&!b&&
        std::strcmp(diagnostic,"shadow-vertex-count-limit")==0&&store.indexCount()==9&&store.indexReuseCount()==reuses+1,
        "reused topology cannot bypass the unchanged unique vertex budget");
    std::cout<<"[PASS] Independent topology budget: exact physical limit, one new triangle over, atomic counters, reused-tape retry and unchanged vertex guard"<<std::endl;
}
template<unsigned Count,class Parameters>
static SharedShadowCasterSnapshot<Count,Parameters> own(const Parameters& p,const std::array<std::vector<Caster>,Count>& casts) {
    std::array<std::vector<DirectionalShadowCasterSource>,Count> draws;
    std::array<DirectionalShadowCascadeSource,Count> sources;
    for(unsigned map=0;map<Count;++map) {
        for(std::size_t at=0;at<casts[map].size();++at) draws[map].push_back(casts[map][at].source(22000+map*1024+at));
        sources[map]={true,draws[map].data(),draws[map].size()};
    }
    SharedShadowCasterSnapshot<Count,Parameters> snapshot; GrassCaptureDiagnostic diagnostic;
    const auto result=snapshot.capture(p,sources,&diagnostic,collision);
    if(result!=GrassCheck::Ready) std::cerr<<"topology capture="<<int(result)<<" "<<diagnostic.attribute<<std::endl;
    require(result==GrassCheck::Ready&&snapshot.ready(),"complete owned local topology snapshot"); return snapshot;
}
static void cpuSnapshots() {
    std::array<Caster,4> casters;
    std::array<DirectionalShadowCasterSource,4> draws;
    std::array<DirectionalShadowCascadeSource,4> sources;
    std::vector<GrassVertex> extra;
    for(unsigned map=0;map<4;++map) {
        auto& c=casters[map]; c.vertices[0].position[0]+=.03125f*map;
        c.vertices[1].normal[0]=map==3?-0.f:.125f*map; c.vertices[2].uv[0]+=.125f*map;
        c.vertices[3].color[3]=static_cast<std::uint8_t>(128+map); c.vertices[3].weights[0]+=.125f*map;
        c.matrices.modelViewProjection[3]=.0625f*map; c.animation[3]=.125f*map;
        if(map==1) { c.state.mask=DirectionalShadowMask::LegacyMask; c.state.minimumAlpha=.3f; }
        if(map==2) { c.state.mask=DirectionalShadowMask::PbrMask; c.state.minimumAlpha=.2f; std::rotate(c.indices.begin(),c.indices.begin()+3,c.indices.end()); }
        if(map==3) { c.skinned=true; c.matrices.skin.joints={{{1,0,0,-.125f,0,1,0,0,0,0,1,0}},{{1,0,0,.375f,0,1,0,0,0,0,1,0}}}; }
        draws[map]=c.source(22500+map); sources[map]={true,&draws[map],1};
    }
    extra=verts(casters[3]); extra.push_back(extra.front()); draws[3].geometry.vertices=extra.data(); draws[3].geometry.vertexCount=extra.size();
    DirectionalShadowSnapshot snapshot;
    require(snapshot.capture(parameters(),sources,nullptr,collision)==GrassCheck::Ready&&snapshot.vertices().size()==17&&snapshot.indices().size()==12&&
        snapshot.geometryReuses()==0&&snapshot.indexReuses()==2,"four independently owned vertex ranges use two exact topology tapes despite forced collisions");
    for(unsigned map=0;map<4;++map) {
        const auto& g=snapshot.draws()[map].geometry;
        require(g.firstVertex==map*4&&g.vertexCount==(map==3?5u:4u)&&g.firstIndex==(map==2?6u:0u)&&g.indexCount==6&&
            snapshot.draws()[map].matrices.modelViewProjection==casters[map].matrices.modelViewProjection&&g.textureMatrix==casters[map].animation&&
            snapshot.draws()[map].state.mask==casters[map].state.mask&&snapshot.cascades()[map].first==map&&snapshot.cascades()[map].count==1,
            "local firstIndex plus independent BaseVertex retains exact ordered draw/state/matrix and map ranges");
        for(unsigned at=0;at<6;++at) {
            const auto local=snapshot.indices()[g.firstIndex+at];
            require(local==casters[map].indices[at]&&local<g.vertexCount&&
                std::memcmp(&snapshot.vertices()[g.firstVertex+local],&draws[map].geometry.vertices[casters[map].indices[at]],sizeof(GrassVertex))==0,
                "local index plus firstVertex reconstructs every original global vertex fetch exactly");
        }
    }
    casters={}; draws={}; extra.clear(); extra.shrink_to_fit();
    require(snapshot.draws()[3].matrices.skin.joints[1][3]==.375f&&snapshot.draws()[3].geometry.textureMatrix[3]==.375f&&snapshot.textures().size()==1,
        "shared local topology retains independent owned mask/palette/animation after producers disappear");
    auto broken=snapshot; auto c=Caster(); auto invalid=c.source(22600); invalid.geometry.vertexCount=3;
    for(auto& source:sources) source={true,&invalid,1}; GrassCaptureDiagnostic diagnostic;
    require(broken.capture(parameters(),sources,&diagnostic,collision)==GrassCheck::InvalidData&&!broken.ready()&&broken.vertices().empty()&&broken.indices().empty()&&
        std::strcmp(diagnostic.attribute,"shadow-index")==0,"invalid current local vertex bound clears prior complete snapshot atomically");
    invalid.geometry.vertexCount=4;
    require(broken.capture(parameters(),sources,nullptr,collision)==GrassCheck::Ready&&broken.geometryReuses()==3&&broken.indexReuses()==0&&broken.indices().size()==6,
        "same-object corrected capture keeps complete geometry reuse distinct");
    std::array<std::vector<Caster>,2> projectors;
    projectors[0].push_back(Caster(-.5f,0,-.5f,.5f,.2f)); projectors[1].push_back(Caster(0,.5f,-.5f,.5f,.4f));
    const auto two=own<2>(projectorParameters(),projectors);
    require(two.vertices().size()==8&&two.indices().size()==6&&two.indexReuses()==1&&two.draws()[1].geometry.firstVertex==4&&two.draws()[1].geometry.firstIndex==0,
        "two selected projector maps use the same local topology with independent nonzero base vertex");
    std::cout<<"[PASS] Four sun/two projector snapshots: forced topology collisions, exact original global fetch reconstruction, local ranges, differing vertex counts, per-draw masks/palettes/UV, atomic failure/retry"<<std::endl;
}
static void cpuActualIndexLimit() {
    static_assert(DirectionalShadowSnapshot::maxIndices==12582912,"physical index limit remains unchanged");
    static_assert(DirectionalShadowSnapshot::maxVertices==4194304,"unique vertex limit remains unchanged");
    static_assert(DirectionalShadowSnapshot::maxDraws==32768,"complete draw limit remains unchanged");
    Caster a,b; b.vertices[0].position[0]=-.375f;
    auto indices=repeatedQuadIndices(DirectionalShadowSnapshot::maxIndices,a);
    std::array<DirectionalShadowCasterSource,3> draws{{a.source(22700),b.source(22701),a.source(22702)}};
    for(unsigned at=0;at<2;++at) { draws[at].geometry.indices=indices.data(); draws[at].geometry.indexCount=indices.size(); }
    draws[2].geometry.indexCount=3;
    const std::array<std::uint32_t,3> absent{{3,2,0}}; draws[2].geometry.indices=absent.data();
    std::array<DirectionalShadowCascadeSource,4> sources; for(auto& source:sources) source={true,nullptr,0}; sources[0]={true,draws.data(),2};
    DirectionalShadowSnapshot snapshot; GrassCaptureDiagnostic diagnostic;
    require(snapshot.capture(parameters(),sources,&diagnostic,collision)==GrassCheck::Ready&&snapshot.vertices().size()==8&&
        snapshot.indices().size()==DirectionalShadowSnapshot::maxIndices&&snapshot.indexReuses()==1&&snapshot.draws()[1].geometry.firstVertex==4,
        "actual exact physical index cap admits a second distinct-vertex draw with reused tape");
    sources[0].drawCount=3;
    require(snapshot.capture(parameters(),sources,&diagnostic,collision)==GrassCheck::Limit&&!snapshot.ready()&&snapshot.indices().empty()&&
        std::strcmp(diagnostic.attribute,"shadow-index-count-limit")==0&&diagnostic.sourceDraw==2&&diagnostic.element==3,
        "actual one new triangle beyond cap fails complete generation atomically");
    sources[0].drawCount=2;
    require(snapshot.capture(parameters(),sources,nullptr,collision)==GrassCheck::Ready&&snapshot.indexReuses()==1&&snapshot.indices().size()==DirectionalShadowSnapshot::maxIndices,
        "actual cap corrected same-object topology retry");
    std::cout<<"[PASS] Actual unchanged physical index limit="<<DirectionalShadowSnapshot::maxIndices<<" exact/reused distinct vertices, one unique triangle over and atomic corrected retry"<<std::endl;
}
template<unsigned Count,class Parameters>
static std::array<std::vector<float>,Count> gpuMaps(ID3D12Device* device,ID3D12CommandQueue* queue,
    SharedShadowCasterSnapshot<Count,Parameters> snapshot,std::array<std::vector<Caster>,Count> casts) {
    std::array<std::vector<float>,Count> expected;
    for(unsigned at=0;at<Count;++at) expected[at]=expectedMap(casts[at],snapshot.parameters().cascadeExtent[at]);
    SharedShadowMapRenderer<Count,Parameters> renderer; std::string diagnostic;
    const auto draws=snapshot.draws().size(); const auto hr=renderer.create(device,snapshot,&diagnostic);
    if(FAILED(hr)) std::cerr<<"topology renderer 0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&renderer.drawCount()==draws,"actual shared renderer owns every source draw");
    snapshot.clear(); casts={}; // No source geometry/image/palette remains alive during execution.
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"topology direct commands");
    require(FAILED(renderer.record(nullptr))&&!renderer.recorded()&&SUCCEEDED(renderer.record(commands.list())),"local topology recording valid retry");
    std::array<CloudReadback,Count> readbacks;
    for(unsigned at=0;at<Count;++at) {
        auto* map=renderer.resource(at); const auto extent=renderer.parameters().cascadeExtent[at];
        transition(commands.list(),map,shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(readbacks[at].create(device,map,extent.width,extent.height))&&SUCCEEDED(readbacks[at].record(commands.list(),map)),"actual owned shadow map copy");
    }
    auto dependencies=renderer.retainDependencies(); renderer={};
    require(!dependencies.empty()&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"all renderer owners destroyed with dependencies retained through direct queue fence");
    std::array<std::vector<float>,Count> result;
    for(unsigned at=0;at<Count;++at) {
        require(SUCCEEDED(readbacks[at].copyR32f(result[at]))&&result[at].size()==expected[at].size(),"actual map readback bounded extent");
        for(std::size_t pixel=0;pixel<expected[at].size();++pixel) {
            if(!std::isfinite(result[at][pixel])||std::abs(result[at][pixel]-expected[at][pixel])>.000003f)
                std::cerr<<"topology map="<<at<<" pixel="<<pixel<<" x="<<(pixel%size)<<" y="<<(pixel/size)
                    <<" actual="<<result[at][pixel]<<" expected="<<expected[at][pixel]<<std::endl;
            close(result[at][pixel],expected[at][pixel],"local topology/BaseVertex exact frozen stock caster raster oracle",.000003f);
        }
    }
    return result;
}
static std::vector<Caster> mixed(unsigned map) {
    std::vector<Caster> casts;
    casts.emplace_back(-.875f,-.5f,-.75f,.5f,.6f);
    casts.emplace_back(-.375f,0.f,-.5f,.75f,.3f);
    casts.emplace_back(.125f,.5f,-.75f,.25f,.2f);
    casts.emplace_back(.625f,.875f,-.5f,.5f,.4f);
    for(unsigned at=0;at<casts.size();++at) {
        auto& c=casts[at]; for(auto& v:c.vertices) { v.uv={.125f+.125f*at,.125f}; v.color[3]=static_cast<std::uint8_t>(128+at*32); v.normal[0]=.125f*map; }
        // Authored map shifts avoid pixel-center edge ties. The frozen scalar
        // oracle intentionally does not emulate the native top-left edge rule.
        c.matrices.modelViewProjection[7]=float(map)*.0234375f;
    }
    auto& legacy=casts[1]; legacy.state.mask=DirectionalShadowMask::LegacyMask; legacy.state.minimumAlpha=.5f;
    legacy.texture=image(22900+map,{{1,1,1,.1f},{1,1,1,.9f}},2,1); legacy.animation[3]=.5f;
    auto& rigged=casts[2]; rigged.skinned=true; for(auto& v:rigged.vertices) v.weights={.75f,1.25f,0,0};
    rigged.matrices.skin.joints={{{1,0,0,-.0625f,0,1,0,0,0,0,1,0}},{{1,0,0,.1875f,0,1,0,.15625f,0,0,1,0}}};
    rigged.state.mask=DirectionalShadowMask::PbrMask; rigged.state.minimumAlpha=map==2?.6f:.25f; rigged.texture=image(22920+map,{{1,1,1,.75f}});
    auto& offset=casts[3]; offset.state.polygonOffsetFill=true; offset.state.polygonOffsetFactor=.75f;
    offset.state.polygonOffsetUnits=8; offset.state.polygonOffsetDepthUnit=1.f/16777215.f; offset.state.cullEnabled=true;
    offset.vertices[1].position[2]+=.125f; offset.vertices[3].position[2]+=.125f;
    return casts;
}
static void gpuAllMaps(ID3D12Device* device,ID3D12CommandQueue* queue) {
    std::array<std::vector<Caster>,4> sun;
    for(unsigned at=0;at<4;++at) sun[at]=mixed(at);
    auto snapshot=own<4>(parameters(),sun);
    require(snapshot.indices().size()==6&&snapshot.vertices().size()==64&&snapshot.indexReuses()==15&&snapshot.geometryReuses()==0,
        "distinct static/animated mask/PBR/skin/bias vertices share one exact local tape across four maps");
    require(snapshot.draws()[1].geometry.firstVertex==4&&snapshot.draws()[2].geometry.firstVertex==8&&snapshot.draws().back().geometry.firstVertex==60,
        "actual static/masked/weighted skin draws use nonzero renderer BaseVertex");
    const auto result=gpuMaps<4>(device,queue,std::move(snapshot),std::move(sun));
    require(result[0]!=result[3],"owned map transforms retain separate footprints");
    std::array<std::vector<Caster>,2> projectors;
    projectors[0]=mixed(0); projectors[1]=mixed(3);
    auto projector=own<2>(projectorParameters(),projectors);
    require(projector.indices().size()==6&&projector.vertices().size()==32&&projector.indexReuses()==7,
        "both actual selected projector maps share local topology across independent vertex/UV/color/weights");
    const auto two=gpuMaps<2>(device,queue,std::move(projector),std::move(projectors));
    require(two[0]==result[0]&&two[1]==result[3],"two-map and four-map actual shared renderer preserve identical authored draw images");
    // Opposite order and winding are separate tapes. A cull/depth negative
    // control must visibly change the image, not merely a structural counter.
    std::array<std::vector<Caster>,4> ordered;
    for(unsigned at=0;at<4;++at) {
        Caster front(-.5f,.5f,-.5f,.5f,.25f),back=front; back.vertices[0].uv[0]=.25f;
        front.state.cullEnabled=true; back.state.cullEnabled=true;
        std::swap(back.indices[0],back.indices[1]); std::swap(back.indices[3],back.indices[4]);
        ordered[at]={front,back};
    }
    auto winding=own<4>(parameters(),ordered);
    require(winding.indices().size()==12,"opposite winding owns two exact ordered tapes");
    const auto both=gpuMaps<4>(device,queue,std::move(winding),ordered);
    for(auto& map:ordered) map.erase(map.begin());
    const auto culled=gpuMaps<4>(device,queue,own<4>(parameters(),ordered),ordered);
    require(both[0]!=culled[0],"changed ordered indices preserve actual culling difference");
    std::cout<<"[PASS] Actual SharedShadowMapRenderer four sun/two projector maps: nonzero BaseVertex, independent animated alpha/PBR cutoff/weighted skin/cull/slope+unit bias, destroyed producers/renderer, exact frozen analytic images and winding negative control"<<std::endl;
}
struct LargeTape {
    DirectionalShadowSnapshot snapshot;
    Casts oracle;
    std::size_t logical=0;
};
static LargeTape largeTape() {
    constexpr unsigned drawsPerMap=200;
    constexpr std::size_t indexWords=16386;
    Caster seed; auto indices=repeatedQuadIndices(indexWords,seed);
    Casts casts; std::array<std::vector<DirectionalShadowCasterSource>,4> draws;
    std::array<DirectionalShadowCascadeSource,4> sources;
    for(unsigned map=0;map<4;++map) {
        casts[map].reserve(drawsPerMap); draws[map].reserve(drawsPerMap);
        for(unsigned at=0;at<drawsPerMap;++at) {
            const auto ordinal=map*drawsPerMap+at;
            casts[map].emplace_back(3.f+float(ordinal)*.00390625f,4.f+float(ordinal)*.00390625f,-.5f,.5f,.9f);
        }
    }
    casts[3].back()=Caster(-.5f,.25f,-.25f,.75f,.125f);
    for(unsigned map=0;map<4;++map) {
        for(unsigned at=0;at<drawsPerMap;++at) {
            auto source=casts[map][at].source(23000+map*drawsPerMap+at); source.geometry.indices=indices.data(); source.geometry.indexCount=indices.size(); draws[map].push_back(source);
        }
        sources[map]={true,draws[map].data(),draws[map].size()};
    }
    LargeTape result; GrassCaptureDiagnostic diagnostic;
    require(result.snapshot.capture(parameters(),sources,&diagnostic,collision)==GrassCheck::Ready,"logical over-cap distinct-vertex caster tape admitted using bounded unique topology");
    result.logical=std::size_t(drawsPerMap)*4*indexWords;
    require(result.logical>DirectionalShadowSnapshot::maxIndices&&result.snapshot.indices().size()==indexWords&&
        result.snapshot.vertices().size()==drawsPerMap*4*4&&result.snapshot.draws().size()==drawsPerMap*4&&
        result.snapshot.geometryReuses()==0&&result.snapshot.indexReuses()==drawsPerMap*4-1,
        "800 unique vertex payloads preserve every logical index while only one small exact topology tape is charged");
    const auto& last=result.snapshot.draws().back().geometry;
    require(last.firstVertex==3196&&last.firstIndex==0&&last.indexCount==indexWords&&last.resource==23799,
        "last caster after former logical index cap retains correct local tape/nonzero base/resource");
    for(std::size_t at=0;at<indexWords;++at) require(result.snapshot.indices()[at]==indices[at],"large shared tape retains every ordered local index byte");
    result.oracle=std::move(casts); return result;
}
static void cpuLogicalCapacity() {
    const auto large=largeTape();
    require(large.snapshot.vertices()[large.snapshot.draws().back().geometry.firstVertex].position[0]==-.5f,
        "over-cap capture owns last visible caster after all source and index arrays disappear");
    std::cout<<"[PASS] Complete logicalIndices="<<large.logical<<" physicalUniqueIndices="<<large.snapshot.indices().size()
        <<" draws="<<large.snapshot.draws().size()<<" uniqueVertices="<<large.snapshot.vertices().size()<<" unchangedPhysicalIndexLimit="<<DirectionalShadowSnapshot::maxIndices<<"; no dropped or reordered triangles"<<std::endl;
}
static void gpuLogicalCapacity(ID3D12Device* device,ID3D12CommandQueue* queue) {
    auto large=largeTape(); const auto logical=large.logical;
    const auto result=gpuMaps<4>(device,queue,std::move(large.snapshot),std::move(large.oracle));
    for(unsigned map=0;map<3;++map) for(float value:result[map]) close(value,1,"over-cap off-clip maps stay clear",.000003f);
    close(result[3][8*size+12],.125f,"actual final visible caster beyond former logical index cap renders with nonzero base",.000003f);
    close(result[3][24*size+24],1,"actual final caster retains bounded asymmetric footprint",.000003f);
    std::cout<<"[PASS] Actual direct-queue over-cap logicalIndices="<<logical<<" with physicalUniqueIndices=16386: visible last caster changes fourth depth image against frozen analytic oracle after producer destruction"<<std::endl;
}
}
int main(int argc,char** argv) {
    using namespace topology_test;
    cpuStore(); cpuStoreBudget(); cpuSnapshots(); cpuActualIndexLimit(); cpuLogicalCapacity();
    if(argc==2&&std::strcmp(argv[1],"--cpu-only")==0) return 0;
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"topology D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"topology DXGI factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"topology hardware GPU"); Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"topology debug queue");
    D3D12_COMMAND_QUEUE_DESC descriptor={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&descriptor,IID_PPV_ARGS(&queue))),"topology direct queue");
    gpuAllMaps(device.Get(),queue.Get()); gpuLogicalCapacity(device.Get(),queue.Get());
    unsigned warnings=0;
    for(UINT64 at=0;at<messages->GetNumStoredMessages();++at) {
        SIZE_T bytes=0; messages->GetMessage(at,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data()); require(SUCCEEDED(messages->GetMessage(at,message,&bytes)),"topology debug read");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"topology error/corruption"); }
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING) { ++warnings; std::cerr<<"D3D12 warning ID="<<message->ID<<": "<<message->pDescription<<std::endl; }
    }
    require(warnings==0,"topology new/unclassified debug warnings");
    std::cout<<"[PASS] Topology direct hardware queue: no errors/corruption and new/unclassified warnings="<<warnings<<"; no message filters or diagnostic exclusions"<<std::endl;
    return 0;
}
