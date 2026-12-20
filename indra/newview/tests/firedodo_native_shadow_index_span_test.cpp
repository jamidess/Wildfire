// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Exact triangle-aligned contained index spans retain every raw word, ordered
// corner and logical draw. The original analytic raster oracle stays untouched.
#pragma push_macro("main")
#undef main
#define main spanUnusedTopologyMain
#include "firedodo_native_shadow_topology_test.cpp"
#undef main
#pragma pop_macro("main")

namespace span_test {
using namespace firedodo_native;
static unsigned cpuChecks=0,gpuImages=0;
static std::uint64_t collision(const DirectionalShadowIndexTapeView&) { return 17; }
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
static std::vector<std::uint32_t> parentTape() { return {0,2,1,2,3,1, 2,1,0,3,1,2, 1,0,2,1,2,3}; }
static std::vector<std::uint32_t> slice(const std::vector<std::uint32_t>& source,std::size_t first,std::size_t count) {
    require(first<=source.size()&&count<=source.size()-first,"bounded independent source span fixture"); return {source.begin()+first,source.begin()+first+count};
}
static std::vector<GrassVertex> vertices(float change=0,unsigned count=4) {
    Caster c; std::vector<GrassVertex> result(c.vertices.begin(),c.vertices.end()); result[0].position[0]+=change;
    while(result.size()<count) result.push_back(result[result.size()%4]); return result;
}
static void corners(const std::vector<GrassVertex>& original,const std::vector<std::uint32_t>& raw,const DirectionalShadowOwnedGeometry& owned) {
    require(owned.indices.size()==raw.size(),"all original ordered raw index words survive contained-span admission");
    for(std::size_t at=0;at<raw.size();++at) {
        require(owned.indices[at]==raw[at]&&owned.indices[at]<owned.vertices.size()&&raw[at]<original.size(),"span shares exact raw words with bounded local indices, without rebasing");
        require(std::memcmp(&original[raw[at]],&owned.vertices[owned.indices[at]],sizeof(GrassVertex))==0,"every ordered fetched shadow corner retains all 52 captured bytes");
    }
}
static void cpuMatcherAndViews() {
    static_assert(sizeof(GrassVertex)==52,"ordered-corner fixture has no hidden padding"); const auto original=parentTape();
    auto owner=std::make_shared<const std::vector<std::uint32_t>>(original); DirectionalShadowSharedIndexTape view(owner,6,6);
    check(view.size()==6&&view.data()==owner->data()+6&&view.begin()==owner->begin()+6&&view.end()==owner->begin()+12&&
        view.front()==original[6]&&view.back()==original[11]&&view.at(2)==original[8]&&view==slice(original,6,6),"shared tape vector-like access is the immutable true offset/count slice");
    owner.reset(); check(view==slice(original,6,6),"slice owns backing storage after original owner destruction");
    bool bounded=false; try { (void)view.at(6); } catch(const std::out_of_range&) { bounded=true; }
    check(bounded,"slice at() rejects its own count boundary even when backing owner has more words");
    DirectionalShadowIndexSpanMatcher matcher(collision); matcher.add({original.data(),original.size(),0},42);
    const auto resolver=[&](std::size_t source) { require(source==42,"matcher source identity resolves actual owned parent only"); return original.data(); };
    for(std::size_t first:{0u,6u,12u}) { const auto raw=slice(original,first,6); DirectionalShadowIndexSpan match;
        check(matcher.find({raw.data(),raw.size(),0},resolver,match)&&match.tape==42&&match.offset==first&&match.count==6,
            "prefix/interior/suffix matching uses exact triangle-aligned raw words and bounded owner offset"); }
    for(std::size_t first:{0u,6u}) { const auto raw=slice(original,first,12); DirectionalShadowIndexSpan match;
        check(matcher.find({raw.data(),raw.size(),0},resolver,match)&&match.tape==42&&match.offset==first&&match.count==12,
            "long-query four-triangle anchors preserve exact prefix/suffix spans under forced hash collisions"); }
    std::vector<std::vector<std::uint32_t>> negatives{slice(original,1,6),{2,3,1,0,2,1},{0,2,1,2,3,0},{1,0,2,1,2,3,3,0,2},{4,6,5,6,7,5}};
    for(const auto& raw:negatives) { DirectionalShadowIndexSpan match;
        check(!matcher.find({raw.data(),raw.size(),0},resolver,match),"unaligned/changed-order/same-anchor collision/partial-extension/based raw tape cannot alias a contained span"); }
    const auto corrected=slice(original,6,6); DirectionalShadowIndexSpan retry;
    check(matcher.find({corrected.data(),corrected.size(),0},resolver,retry)&&retry.offset==6,"failed exact-span comparisons leave subsequent corrected lookup valid");
}
static void cpuStore() {
    const auto raw=parentTape(); std::shared_ptr<const DirectionalShadowOwnedGeometry> parent,prefix,interior,suffix;
    std::array<std::vector<GrassVertex>,3> originals; std::array<std::vector<std::uint32_t>,3> tapes;
    {
        DirectionalShadowGeometryStore store(constantGeometryHash,collision); auto seed=vertices();
        check(store.intern(std::move(seed),std::vector<std::uint32_t>(raw),128,128,parent)==GrassCheck::Ready,"actual public geometry store owns parent raw index allocation");
        std::array<std::shared_ptr<const DirectionalShadowOwnedGeometry>*,3> outputs{{&prefix,&interior,&suffix}};
        for(unsigned i=0;i<3;++i) { originals[i]=vertices((i+1)*.03125f); originals[i][1].uv[0]+=.125f*i; originals[i][2].color[3]^=static_cast<std::uint8_t>(i+1);
            originals[i][3].weights[0]=.25f+.125f*i; tapes[i]=slice(raw,i*6,6);
            check(store.intern(std::vector<GrassVertex>(originals[i]),std::vector<std::uint32_t>(tapes[i]),128,128,*outputs[i])==GrassCheck::Ready&&
                (*outputs[i])->indices.data()==parent->indices.data()+i*6&&store.indexCount()==18&&store.indexReuseCount()==i+1&&
                store.indexSpanReuseCount()==i+1&&store.indexSpanSavedCount()==(i+1)*6,"independent vertex payload shares exact contained slice and charges zero new physical index words");
            corners(originals[i],tapes[i],**outputs[i]); }
        const std::array<std::vector<std::uint32_t>,5> absent{{slice(raw,1,6),{2,3,1,0,2,1},{0,2,1,2,3,0},{1,0,2,1,2,3,3,0,2},{4,6,5,6,7,5}}};
        std::size_t physical=18; for(unsigned i=0;i<absent.size();++i) {
            auto v=vertices(.25f+.03125f*i,i==4?8u:4u); const auto before=v; std::shared_ptr<const DirectionalShadowOwnedGeometry> changed;
            check(store.intern(std::move(v),std::vector<std::uint32_t>(absent[i]),128,128,changed)==GrassCheck::Ready&&
                store.indexCount()==(physical+=absent[i].size())&&store.indexSpanReuseCount()==3&&store.indexSpanSavedCount()==18,
                "raw changed/unaligned/partial/based tapes remain distinct under forced full and whole-index hash collisions"); corners(before,absent[i],*changed); }
        const auto count=store.indexCount(),reuses=store.indexReuseCount(),saved=store.indexSpanSavedCount(),vcount=store.vertexCount();
        auto invalid=vertices(); invalid.resize(3); std::shared_ptr<const DirectionalShadowOwnedGeometry> rejected;
        check(store.intern(std::move(invalid),slice(raw,0,6),128,128,rejected)==GrassCheck::InvalidData&&!rejected&&store.indexCount()==count&&
            store.vertexCount()==vcount&&store.indexReuseCount()==reuses&&store.indexSpanSavedCount()==saved,"cached exact span still validates current local vertex bound atomically");
    }
    check(parent&&prefix&&interior&&suffix&&prefix->indices.data()==parent->indices.data()&&interior->indices.data()==parent->indices.data()+6&&suffix->indices.data()==parent->indices.data()+12,
        "immutable slice allocation and per-draw vertices survive source buffers and interning store destruction");
    corners(originals[0],tapes[0],*prefix); corners(originals[1],tapes[1],*interior); corners(originals[2],tapes[2],*suffix);
    std::cout<<"[PASS] Index spans: actual immutable slices, aligned prefix/interior/suffix, independent corner bytes, forced collisions and raw-order/unaligned/partial/rebase negatives"<<std::endl;
}
static std::vector<std::uint32_t> repeatQuad(std::size_t count) {
    require(count%3==0,"actual budget source is a complete triangle tape"); Caster c; std::vector<std::uint32_t> result(count);
    for(std::size_t at=0;at<count;++at) result[at]=c.indices[at%6]; return result;
}
static void cpuActualBudget() {
    static_assert(DirectionalShadowSnapshot::maxIndices==12582912,"original physical index cap remains unchanged");
    static_assert(DirectionalShadowSnapshot::maxVertices==4194304,"original unique vertex cap remains unchanged");
    static_assert(DirectionalShadowSnapshot::maxDraws==32768,"original complete logical draw cap remains unchanged");
    constexpr std::size_t before=12543441,incoming=43008,cap=DirectionalShadowSnapshot::maxIndices;
    check(before+incoming>cap&&before+incoming-cap==3537,"fixture reproduces exact live owned/incoming/cap arithmetic without rounding or limit changes");
    const auto raw=repeatQuad(before); const auto tail=slice(raw,before-incoming,incoming); const auto original=vertices(.03125f);
    {
        DirectionalShadowGeometryStore store(constantGeometryHash,collision); std::shared_ptr<const DirectionalShadowOwnedGeometry> seed,last,fill,rejected;
        check(store.intern(vertices(),std::vector<std::uint32_t>(raw),DirectionalShadowSnapshot::maxVertices,cap,seed)==GrassCheck::Ready&&store.indexCount()==before,"actual public owner reaches exact live pre-failure physical index count");
        check(store.intern(std::vector<GrassVertex>(original),std::vector<std::uint32_t>(tail),DirectionalShadowSnapshot::maxVertices,cap,last)==GrassCheck::Ready&&
            store.indexCount()==before&&store.indexSpanReuseCount()==1&&store.indexSpanSavedCount()==incoming&&last->indices.size()==incoming,
            "live over-cap incoming draw admitted by complete raw span reuse, no triangle drops or extra physical allocation"); corners(original,tail,*last);
        std::vector<std::uint32_t> padding(cap-before); for(std::size_t at=0;at<padding.size();++at) padding[at]=std::array<std::uint32_t,3>{{3,0,2}}[at%3];
        check(store.intern(vertices(.0625f),std::move(padding),DirectionalShadowSnapshot::maxVertices,cap,fill)==GrassCheck::Ready&&store.indexCount()==cap,"genuinely new raw tape exactly fills unchanged physical cap after retained span admission");
        const auto vc=store.vertexCount(),reuse=store.indexReuseCount(),spans=store.indexSpanReuseCount(),saved=store.indexSpanSavedCount(); const char* diagnostic=nullptr;
        check(store.intern(vertices(.09375f),{3,2,0},DirectionalShadowSnapshot::maxVertices,cap,rejected,&diagnostic)==GrassCheck::Limit&&!rejected&&
            std::strcmp(diagnostic,"shadow-index-count-limit")==0&&store.indexCount()==cap&&store.vertexCount()==vc&&store.indexReuseCount()==reuse&&
            store.indexSpanReuseCount()==spans&&store.indexSpanSavedCount()==saved,"one truly absent triangle beyond cap refuses atomically with unchanged counters/output");
        check(store.intern(vertices(.125f),std::vector<std::uint32_t>(tail),DirectionalShadowSnapshot::maxVertices,cap,last)==GrassCheck::Ready&&store.indexCount()==cap&&
            store.indexReuseCount()==reuse+1,"corrected complete span retries at exact full physical budget");
    }
    Caster seed,last; last.vertices[0].position[0]+=.03125f; std::array<DirectionalShadowCasterSource,3> draws{{seed.source(25100),last.source(25101),seed.source(25102)}};
    draws[0].geometry.indices=raw.data(); draws[0].geometry.indexCount=raw.size(); draws[1].geometry.indices=tail.data(); draws[1].geometry.indexCount=tail.size();
    const std::array<std::uint32_t,3> absent{{3,2,0}}; draws[2].geometry.indices=absent.data(); draws[2].geometry.indexCount=3;
    std::array<DirectionalShadowCascadeSource,4> sources; for(auto& source:sources) source={true,nullptr,0}; sources[0]={true,draws.data(),2};
    DirectionalShadowSnapshot snapshot;
    check(snapshot.capture(parameters(),sources,nullptr,collision)==GrassCheck::Ready&&snapshot.draws().size()==2&&snapshot.indices().size()==before&&
        snapshot.indexSpanReuses()==1&&snapshot.indexSpanSavedIndices()==incoming&&snapshot.draws()[1].geometry.indexCount==incoming&&snapshot.draws()[1].geometry.firstVertex==4,
        "complete native snapshot retains exact live two logical draws, full incoming count and independent nonzero BaseVertex");
    const auto& g=snapshot.draws()[1].geometry; for(std::size_t at=0;at<incoming;++at) require(snapshot.indices()[g.firstIndex+at]==tail[at]&&
        std::memcmp(&snapshot.vertices()[g.firstVertex+tail[at]],&last.vertices[tail[at]],sizeof(GrassVertex))==0,"every live-size native ordered corner reconstructs original fetch byte-exactly");
    auto capRaw=repeatQuad(cap); draws[0].geometry.indices=capRaw.data(); draws[0].geometry.indexCount=capRaw.size(); sources[0].drawCount=3; GrassCaptureDiagnostic diagnostic;
    check(snapshot.capture(parameters(),sources,&diagnostic,collision)==GrassCheck::Limit&&!snapshot.ready()&&snapshot.indices().empty()&&snapshot.vertices().empty()&&
        std::strcmp(diagnostic.attribute,"shadow-index-count-limit")==0&&diagnostic.sourceDraw==2&&diagnostic.element==3,"actual full-cap snapshot failure clears the prior complete generation atomically");
    sources[0].drawCount=2; check(snapshot.capture(parameters(),sources,nullptr,collision)==GrassCheck::Ready&&snapshot.indices().size()==cap&&snapshot.draws().size()==2,
        "same snapshot corrected span retry retains full logical draw at the exact unchanged index cap");
    std::cout<<"[PASS] Exact live physical indices="<<before<<" incoming="<<incoming<<" unchanged cap="<<cap<<": all corners/draws retained, full-cap absent-triangle atomic guard and corrected retry"<<std::endl;
}
template<unsigned Count,class Parameters>
static SharedShadowCasterSnapshot<Count,Parameters> capture(const Parameters& p,const std::array<std::vector<Caster>,Count>& casts,bool contained) {
    const auto parent=parentTape(); std::array<Caster,Count> seeds; std::array<std::vector<DirectionalShadowCasterSource>,Count> draws;
    std::array<DirectionalShadowCascadeSource,Count> sources;
    for(unsigned map=0;map<Count;++map) {
        seeds[map]=Caster(3,4,-.5f,.5f,.95f);
        if(contained) { auto source=seeds[map].source(25200+map*32); source.geometry.indices=parent.data(); source.geometry.indexCount=parent.size(); draws[map].push_back(source); }
        for(unsigned at=0;at<casts[map].size();++at) draws[map].push_back(casts[map][at].source(25201+map*32+at));
        sources[map]={true,draws[map].data(),draws[map].size()};
    }
    SharedShadowCasterSnapshot<Count,Parameters> snapshot; GrassCaptureDiagnostic diagnostic;
    const auto result=snapshot.capture(p,sources,&diagnostic,collision); if(result!=GrassCheck::Ready) std::cerr<<"span capture="<<int(result)<<" "<<diagnostic.attribute<<std::endl;
    require(result==GrassCheck::Ready&&snapshot.draws().size()==Count*(contained?5u:4u)&&snapshot.indices().size()==18,
        "actual snapshot owns every complete logical draw and exactly one physical allocation for each raw parent word");
    if(contained) require(snapshot.indexSpanReuses()==3&&snapshot.indexSpanSavedIndices()==18&&snapshot.indexReuses()==Count*4&&snapshot.geometryReuses()==Count-1,
        "first prefix/interior/suffix aliases report three proper spans; subsequent cached exact tapes and full seed geometry share without new physical words");
    else require(snapshot.indexSpanReuses()==0&&snapshot.indexSpanSavedIndices()==0&&snapshot.indexReuses()==Count*4-3&&snapshot.geometryReuses()==0,
        "independent original source tapes keep three physical allocations and exact whole-tape sharing counters");
    for(unsigned map=0;map<Count;++map) for(unsigned at=0;at<draws[map].size();++at) {
        const auto& source=draws[map][at]; const auto& draw=snapshot.draws()[map*draws[map].size()+at]; const auto& g=draw.geometry;
        require(g.vertexCount==source.geometry.vertexCount&&g.indexCount==source.geometry.indexCount&&g.resource==source.geometry.resource&&
            draw.matrices.modelViewProjection==source.matrices.modelViewProjection&&draw.matrices.modelView==source.matrices.modelView&&
            draw.matrices.normalTransform==source.matrices.normalTransform&&draw.matrices.skin.joints==source.matrices.skin.joints&&g.textureMatrix==source.geometry.textureMatrix&&
            g.skinned==source.geometry.skinned&&g.revision==source.geometry.revision&&draw.state.mask==source.state.mask&&
            draw.state.minimumAlpha==source.state.minimumAlpha&&draw.state.baseColorTransform==source.state.baseColorTransform&&draw.state.cullEnabled==source.state.cullEnabled&&
            draw.state.cullFace==source.state.cullFace&&draw.state.frontFace==source.state.frontFace&&draw.state.depthTest==source.state.depthTest&&draw.state.depthWrite==source.state.depthWrite&&
            draw.state.depthClamp==source.state.depthClamp&&draw.state.depthFunction==source.state.depthFunction&&draw.state.textureSwizzle==source.state.textureSwizzle&&
            draw.state.polygonOffsetFill==source.state.polygonOffsetFill&&draw.state.polygonOffsetFactor==source.state.polygonOffsetFactor&&draw.state.polygonOffsetUnits==source.state.polygonOffsetUnits&&
            draw.state.polygonOffsetDepthUnit==source.state.polygonOffsetDepthUnit,
            "index span changes no logical draw, mask/cutoff/animation/skin matrix/culling/bias input");
        if(contained&&at) { const unsigned expected=(at-1)%3*6; require(g.firstIndex==expected&&g.firstVertex!=0&&g.indexCount==6,
                "contained visible caster uses exact raw prefix/interior/suffix firstIndex with its independent nonzero BaseVertex"); }
        for(std::size_t index=0;index<source.geometry.indexCount;++index) {
            const auto raw=source.geometry.indices[index]; require(snapshot.indices()[g.firstIndex+index]==raw&&raw<g.vertexCount&&
                std::memcmp(&snapshot.vertices()[g.firstVertex+raw],&source.geometry.vertices[raw],sizeof(GrassVertex))==0,
                "native firstIndex plus independent BaseVertex reconstructs every original ordered fetched corner byte-exactly"); }
    }
    return snapshot;
}
template<unsigned Count,class Parameters>
static std::array<std::vector<float>,Count> gpuCompare(ID3D12Device* device,ID3D12CommandQueue* queue,const Parameters& p,
    std::array<std::vector<Caster>,Count> casts) {
    std::array<std::vector<float>,Count> expected; for(unsigned map=0;map<Count;++map) expected[map]=expectedMap(casts[map],p.cascadeExtent[map]);
    std::array<SharedShadowMapRenderer<Count,Parameters>,2> renderers;
    for(unsigned variant=0;variant<2;++variant) { auto snapshot=capture<Count>(p,casts,variant!=0); std::string diagnostic;
        const auto result=renderers[variant].create(device,snapshot,&diagnostic); if(FAILED(result)) std::cerr<<"span renderer 0x"<<std::hex<<result<<std::dec<<" "<<diagnostic<<std::endl;
        require(SUCCEEDED(result)&&renderers[variant].drawCount()==Count*(variant?5u:4u),"one actual DrawIndexed generation retains every original source draw without run splitting"); snapshot.clear(); }
    casts={}; // Every source vertex/image/UV matrix/palette is gone before execution.
    CloudCommandContext render; require(SUCCEEDED(render.create(device,queue))&&SUCCEEDED(render.begin()),"span actual render owner direct list");
    std::array<std::array<Com<ID3D12Resource>,Count>,2> maps; std::vector<Com<IUnknown>> dependencies;
    for(unsigned variant=0;variant<2;++variant) { auto& renderer=renderers[variant];
        require(FAILED(renderer.record(nullptr))&&!renderer.recorded()&&SUCCEEDED(renderer.record(render.list()))&&FAILED(renderer.record(render.list())),
            "actual span renderer missing-list retry is valid and immutable bank refuses duplicate execution");
        for(unsigned map=0;map<Count;++map) maps[variant][map]=renderer.resource(map);
        auto retained=renderer.retainDependencies(); require(!retained.empty(),"actual renderer retains owned geometry/index/mask/skin/maps behind queue fence");
        dependencies.insert(dependencies.end(),retained.begin(),retained.end()); renderer={}; }
    require(SUCCEEDED(render.submit())&&SUCCEEDED(render.wait(30000)),"first owner fence completes native raster after every source and renderer is destroyed");
    CloudCommandContext copy; require(SUCCEEDED(copy.create(device,queue))&&SUCCEEDED(copy.begin()),"second actual map consumer direct list");
    std::array<std::array<CloudReadback,Count>,2> readbacks;
    for(unsigned variant=0;variant<2;++variant) for(unsigned map=0;map<Count;++map) {
        auto* resource=maps[variant][map].Get(); const auto dimensions=p.cascadeExtent[map]; transition(copy.list(),resource,shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(readbacks[variant][map].create(device,resource,dimensions.width,dimensions.height))&&
            SUCCEEDED(readbacks[variant][map].record(copy.list(),resource)),"second-fence native D32 copy retains original map format and extent"); }
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(copy.submit()),
        "second consumer fence is held while last public map owners disappear"); maps={}; require(!dependencies.empty(),"actual immutable dependencies alone retain expired renderer/map producers through pending second fence");
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(copy.wait(30000)),"second owning fence retires all actual native map consumers"); dependencies.clear();
    std::array<std::vector<float>,Count> result;
    for(unsigned variant=0;variant<2;++variant) for(unsigned map=0;map<Count;++map) { std::vector<float> actual;
        require(SUCCEEDED(readbacks[variant][map].copyR32f(actual))&&actual.size()==expected[map].size(),"original and contained span actual D32 readback sizes");
        for(std::size_t at=0;at<actual.size();++at) close(actual[at],expected[map][at],"unchanged frozen original analytic shadow raster oracle",.000003f);
        if(!variant) result[map]=std::move(actual); else require(actual==result[map],"original independent tapes and exact contained spans render bit-identical native shadow depth"); ++gpuImages; }
    return result;
}
static void gpuAllMaps(ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto parent=parentTape(); std::array<std::vector<Caster>,4> sun;
    for(unsigned map=0;map<4;++map) { sun[map]=topology_test::mixed(map); for(unsigned at=0;at<4;++at) {
            const auto raw=slice(parent,(at%3)*6,6); std::copy(raw.begin(),raw.end(),sun[map][at].indices.begin()); }
        // Preserve authored PBR texture transform coverage in addition to the
        // actual weighted palette, vertex-alpha cutoff and animated legacy mask.
        sun[map][2].state.baseColorTransform={1,1,0,0,.125f,.25f}; sun[map][2].animation[7]=.25f; }
    auto unanimated=sun[0]; unanimated[1].animation=identity(); require(expectedMap(sun[0],{size,size})!=expectedMap(unanimated,{size,size}),"original analytic UV-animation negative control changes visible shadow coverage");
    auto hidden=sun[0]; hidden[2].state.minimumAlpha=.9f; require(expectedMap(sun[0],{size,size})!=expectedMap(hidden,{size,size}),"original analytic mapped PBR cutoff/weighted skin negative control is nonempty and discriminating");
    const auto four=gpuCompare<4>(device,queue,parameters(),sun); require(four[0]!=four[3]&&four[0]!=four[2],"four original map transforms and authored cutoff retain visibly different native depth images");
    std::array<std::vector<Caster>,2> projectors; projectors[0]=sun[0]; projectors[1]=sun[3]; const auto two=gpuCompare<2>(device,queue,topology_test::projectorParameters(),std::move(projectors));
    require(two[0]==four[0]&&two[1]==four[3],"two selected projector maps preserve the identical original scene shadow depth as matching sun fixtures");
    std::cout<<"[PASS] Actual exact index spans "<<gpuImages<<" D32 images: independent/raw parent spans, all four sun/two projector maps, full ordered-corner/BaseVertex/state/animated mask/PBR/weighted ownership, bit-identical depth and unchanged .000003 oracle, two owning fences"<<std::endl;
}
}
int main(int argc,char** argv) {
    span_test::cpuMatcherAndViews(); span_test::cpuStore(); span_test::cpuActualBudget();
    if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"index span suite accepts --cpu-only only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"span actual D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"span DXGI factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
        DXGI_ADAPTER_DESC1 desc{}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"span hardware adapter metadata");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break; adapter.Reset(); }
    require(device!=nullptr,"span actual hardware required"); Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages))&&SUCCEEDED(messages->SetMessageCountLimit(100000)),"span unfiltered retained bounded diagnostic queue");
    D3D12_COMMAND_QUEUE_DESC descriptor{}; Com<ID3D12CommandQueue> queue; require(SUCCEEDED(device->CreateCommandQueue(&descriptor,IID_PPV_ARGS(&queue))),"span actual direct GPU queue");
    span_test::gpuAllMaps(device.Get(),queue.Get()); unsigned warnings=0;
    for(UINT64 at=0;at<messages->GetNumStoredMessages();++at) { SIZE_T bytes=0; require(SUCCEEDED(messages->GetMessage(at,nullptr,&bytes)),"span diagnostic size"); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data()); require(SUCCEEDED(messages->GetMessage(at,message,&bytes)),"span exact retained diagnostic text");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"span D3D12 error/corruption"); }
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING) { ++warnings; std::cerr<<"Span warning ID="<<message->ID<<": "<<message->pDescription<<std::endl; } }
    require(warnings==0&&messages->GetNumMessagesDiscardedByMessageCountLimit()==0,"span has zero new warnings, no filters/exclusions or discarded diagnostics");
    std::cout<<"[PASS] Native exact index span CPU="<<span_test::cpuChecks<<" GPUimages="<<span_test::gpuImages<<" all original caps/raster bounds unchanged, one draw per source, no rebase/partial extension/drop"<<std::endl; return 0;
}
