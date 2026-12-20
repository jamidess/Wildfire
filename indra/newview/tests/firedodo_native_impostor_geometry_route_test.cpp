// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_geometry_route.h"
#pragma push_macro("main")
#undef main
#define main geometryRouteUnusedOrdinaryMain
#include "firedodo_native_impostor_simple_attachment_main_test.cpp"
#undef main
#pragma pop_macro("main")
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

// Authored mixed-route integration. Every native layer owns original geometry,
// material images and poses; stock GL pixels are comparison artifacts only.
namespace impostor_geometry_route_gpu
{
namespace base=impostor_test;
namespace old=impostor_simple_attachment_main_gpu_test;
namespace source=impostor_simple_attachment_test;
namespace avatar=avatar_test;
namespace accepted=legacy_ssr_test;
using Image=base::Image;
using Pixel=base::Pixel;
using Fixture=base::Fixture;
using Face=source::Face;
using Produced=old::Produced;
using Scope=ImpostorGeometryRouteScope;
using Candidate=ImpostorGeometryRouteCandidate;
using Policy=NativeImpostorGeometryRoute;
constexpr unsigned side=base::side;
constexpr Id backend=1703;
static unsigned checks=0;
static void check(bool value,const char* text) { ++checks;require(value,text); }
static ImpostorRegistryUuid uuid(unsigned value) { ImpostorRegistryUuid result{};result[0]=static_cast<std::uint8_t>(value);result[15]=91;return result; }
static Candidate candidate(unsigned value) { Candidate result;result.uuid=uuid(value);result.lifetimeCookie=0x9100+value;return result; }
static Scope scope(Id frame) { Scope result;result.frame=frame;result.backend=backend;result.ownerCookie=0x9111;return result; }
static std::vector<Fixture> body(bool right);
static AvatarSnapshot ordinaryPacket(std::vector<Fixture>& inputs,Id frame);
static void cpu()
{
    auto a=candidate(1),b=candidate(2),c=candidate(3),hidden=candidate(4);
    a.cacheReady=true;b.sourceSupported=false;hidden.muted=true;
    const std::array<Candidate,4> batch{{a,b,c,hidden}};Policy route;const auto current=scope(901);
    check(route.arm(current,true,false,batch.data(),batch.size())&&route.size()==2&&route.billboardSize()==1,
        "mixed authored observation keeps ready native image and selects only unsupported/cold ordinary geometry");
    check(route.billboard(current,a.uuid,a.lifetimeCookie)&&!route.selected(current,a.uuid,a.lifetimeCookie)&&
        route.selected(current,b.uuid,b.lifetimeCookie)&&route.selected(current,c.uuid,c.lifetimeCookie),
        "one avatar cannot own both cached billboard and geometry routes in the same scene frame");
    check(!route.selected(current,hidden.uuid,hidden.lifetimeCookie)&&!route.billboard(current,hidden.uuid,hidden.lifetimeCookie),
        "protected avatar classification is not converted to ordinary geometry");
    auto reflected=current;reflected.reflection=true;
    check(!route.selected(reflected,b.uuid,b.lifetimeCookie),"regular geometry routing cannot escape to reflection capture");
    auto expired=current;++expired.frame;
    check(!route.selected(expired,b.uuid,b.lifetimeCookie)&&!route.billboard(expired,a.uuid,a.lifetimeCookie),
        "cached hold and geometry promotion expire with exact source frame");
    route.reset();check(route.size()==0&&!route.selected(current,b.uuid,b.lifetimeCookie),"scope teardown revokes every borrowed viewer observation");
    for(Id frame:{901,902,903}) {
        auto inputs=body(false);if(frame!=903) {const auto extra=body(true);inputs.insert(inputs.end(),extra.begin(),extra.end());}
        const auto packet=ordinaryPacket(inputs,frame);const auto expected=frame==903?2u:4u;
        check(packet.draws().size()==expected&&!packet.draws().front().body&&packet.draws().back().body&&avatar::view(inputs).valid(expected),
            "actual ordinary source admission keeps every stage's rigid draws before body draws with matching poses");
    }
    std::cout<<"PASS mixed native geometry route CPU "<<checks<<" checks devices=0 GLContexts=0"<<std::endl;
}
struct Gate
{
    Microsoft::WRL::ComPtr<ID3D12Fence> fence;bool released=false;
    Gate(ID3D12Device* device,ID3D12CommandQueue* queue) {
        check(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)))&&SUCCEEDED(queue->Wait(fence.Get(),1)),
            "authored pending source is held on its actual native producer queue");
    }
    void release() { check(!released&&SUCCEEDED(fence->Signal(1)),"explicit test signal releases the pending producer");released=true; }
    ~Gate() { if(!released&&fence) (void)fence->Signal(1); }
};
static void drain(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    CloudCommandContext commands;check(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&
        SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"explicit test fence retires actual native producers");
}
static Fixture flat(const Pixel& color)
{
    auto result=base::flatBody(.45f);result.state.minimumAlpha=0;result.state.cullEnabled=false;
    result.image=frozen_pbr::texture(91001,{color});return result;
}
static ImpostorGenerationSource cacheSource(const Fixture& fixture,Id avatarId,Id resource)
{
    ImpostorGenerationSource result;result.identity={avatarId,resource,1,backend};
    auto input=fixture;input.state.scope=AvatarDrawScope::ImpostorGeneration;const auto draw=input.draw(resource+100);
    check(result.avatar.capture({801,backend,resource,1},&draw,1)==GrassCheck::Ready,"native cache source independently owns its authored body geometry");
    result.view=avatar::view({input});result.census.complete=true;result.census.opaqueBodyDraws=1;
    check(result.valid(),"authored complete cache source has no rendered GL image input");return result;
}
static void request(NativeImpostorCache& cache,const ImpostorGenerationSource& input,const ImpostorCacheStamp& stamp)
{
    const auto start=accepted::info->GetNumStoredMessages();const auto hr=cache.request(input,stamp);
    base::samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages());base::clearSpans.emplace_back(start,accepted::info->GetNumStoredMessages());
    check(hr==S_OK,"actual bounded native cache accepts original authored source");
}
static NativeImpostorAtlasImage acquire(NativeImpostorCache& cache,Id avatarId,Id resource,const ImpostorCacheStamp& stamp,bool ready)
{
    NativeImpostorAtlasImage result;const auto hr=cache.acquire(avatarId,resource,stamp,result);
    check(ready?(hr==S_OK&&result.valid()):(hr==S_FALSE&&!result.valid()),"route observation uses actual current cache acquisition rather than resident counts");return result;
}
static ImpostorBillboardDraw billboard(const NativeImpostorAtlasImage& image,bool right)
{
    auto result=base::billboard(image,right?.93f:.94f);result.state.cullEnabled=false;
    result.modelViewProjection[0]=right?.30f:.40f;result.modelViewProjection[3]=right?.60f:-.55f;
    result.modelViewProjection[5]=right?.60f:.70f;result.modelViewProjection[7]=right?-.05f:0.f;return result;
}
static std::vector<Fixture> body(bool right)
{
    auto result=source::rectangle(right?.30f:-.42f,right?.95f:.30f,-.75f,.75f,right?1.5f:2.5f,
        right?Pixel{{.17f,.79f,.31f,1}}:Pixel{{.83f,.27f,.11f,1}});
    result.state.scope=AvatarDrawScope::MainOpaque;
    auto eye=source::rectangle(right?.53f:-.20f,right?.66f:-.07f,.38f,.53f,right?1.45f:2.4f,{{.9f,.9f,.9f,1}});
    eye.pose.body=false;eye.pose.cloth=false;eye.clothDefine=-1;eye.state.scope=AvatarDrawScope::MainOpaque;
    return {result,eye};
}
static void rigidFirst(std::vector<Fixture>& inputs)
{
    // AvatarSnapshot preserves the existing renderer contract: all physical
    // rigid eye invocations precede every skinned body invocation, including
    // when several ordinary avatars share one native snapshot.
    std::stable_partition(inputs.begin(),inputs.end(),[](const Fixture& input){return !input.pose.body;});
}
static AvatarSnapshot ordinaryPacket(std::vector<Fixture>& inputs,Id frame)
{
    rigidFirst(inputs);std::vector<AvatarDrawSource> draws;
    for(std::size_t at=0;at<inputs.size();++at)draws.push_back(inputs[at].draw(91300+at));
    AvatarSnapshot packet;check(packet.capture({frame,backend,91399,1},draws.data(),draws.size())==GrassCheck::Ready,
        "ordinary geometry owns both body and rigid source ranges without changing their native admission");return packet;
}
static std::vector<Face> linked()
{
    Face root(0),child(0);root.resource=91201;child.resource=91202;
    root.pose.modelView=source::identity();root.pose.modelView[11]=-1.f;
    const auto parent=root.pose.modelView;auto local=source::identity();local[3]=.55f;local[7]=.25f;
    child.pose.modelView=source::multiply(parent,local);
    const std::array<std::array<float,2>,4> corners{{{{-.25f,.05f}},{{.10f,.05f}},{{-.25f,.45f}},{{.10f,.45f}}}};
    for(auto* face:{&root,&child}) {
        face->state.scope=AvatarDrawScope::MainOpaque;face->state.cullEnabled=false;
        face->pose.modelViewProjection=source::multiply(source::projection(),face->pose.modelView);
        face->pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
        for(unsigned at=0;at<4;++at) {face->vertices[at].position={{corners[at][0],corners[at][1],0}};face->vertices[at].color={{255,255,255,0}};}
    }
    root.image=frozen_pbr::texture(91211,{{.85f,.65f,.08f,1}});child.image=frozen_pbr::texture(91212,{{.75f,.08f,.65f,1}});
    check(child.pose.modelView==source::multiply(parent,local),"linked child's effective world pose comes from authored parent/local transform");
    return {root,child};
}
static Produced avatarGeometry(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Fixture> inputs,Id frame)
{
    auto packet=ordinaryPacket(inputs,frame);
    AvatarRenderer renderer;TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=true;
    const auto start=accepted::info->GetNumStoredMessages();check(SUCCEEDED(renderer.create(device,queue,config,packet))&&
        SUCCEEDED(renderer.record(packet,avatar::view(inputs))),"regular selected avatars run the actual native body/rigid producer");
    base::samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages());base::clearSpans.emplace_back(start,accepted::info->GetNumStoredMessages());
    Produced result;check(SUCCEEDED(renderer.snapshot(result.snapshot)),"regular avatars expose the ordinary typed native snapshot boundary");
    std::array<CloudReadback,4> colors;CloudReadback depth;old::observe(device,renderer,colors,depth);
    packet.clear();inputs.clear();check(SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"ordinary avatar native ownership survives expired source packets");
    result.pixels=old::read(colors,depth);return result;
}
static TerrainPbrLightingSnapshot probes(Id frame,const firedodo_native_test::LegacyLightingFixture& controls)
{
    auto result=firedodo_native_test::legacyLightingSnapshot(frame,controls);std::array<float,16> inverse{};
    check(impostorDepthInverse(source::projection(),inverse),"authored regular main camera has a valid inverse");
    for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)result.inverseProjection[r*4+c]=inverse[c*4+r];
    check(result.validFor(frame),"every mixed main layer retains exact frame probe inputs");return result;
}
static std::unique_ptr<old::Layer> layer(ID3D12Device* device,ID3D12GraphicsCommandList* list,Produced input,Id frame,
    const TerrainLightingParameters& light,const firedodo_native_test::LegacyLightingFixture& controls)
{
    auto result=std::make_unique<old::Layer>();result->pixels=input.pixels;result->probes=probes(frame,controls);
    Frame sourceFrame;sourceFrame.number=frame;sourceFrame.reset=Reset::FirstFrame;TerrainSceneInput typed;
    check(result->owner.adopt(std::move(input.snapshot),sourceFrame,{side,side},typed,Opaque|Alpha)&&
        SUCCEEDED(result->deferred.record(device,list,typed)),"all native routes share the existing deferred geometry layer boundary");
    TerrainSunShadowSnapshot shadow;shadow.extent={side,side};shadow.texels.assign(side*side,controls.shadow);
    TerrainAmbientOcclusionSnapshot ao;ao.extent={side,side};ao.texels.assign(side*side,controls.ao);
    std::string diagnostic;const auto before=accepted::info->GetNumStoredMessages();
    const auto hr=result->lighting.record(device,list,result->deferred,light,&diagnostic,&shadow,&ao,nullptr,nullptr,nullptr,&result->probes,true);
    base::samplerSpans.emplace_back(before,accepted::info->GetNumStoredMessages());if(FAILED(hr))std::cerr<<diagnostic<<std::endl;
    check(SUCCEEDED(hr)&&result->input.bind(result->lighting,result->deferred),"ready cache, regular avatar and linked geometry use the same existing native lighting");return result;
}
struct Composition
{
    Targets target;std::vector<std::unique_ptr<TerrainLitSceneComposer>> composers;CloudReadback color,depth;
};
static std::unique_ptr<Composition> compose(ID3D12Device* device,ID3D12GraphicsCommandList* list,const std::vector<const old::Layer*>& layers)
{
    auto result=std::make_unique<Composition>();const Config config{{side,side},{side,side}};
    check(!layers.empty()&&SUCCEEDED(result->target.create(device,config)),"actual shared scene owns native HDR16F and D32 destinations");
    for(std::size_t at=0;at<layers.size();++at) {
        auto composer=std::make_unique<TerrainLitSceneComposer>();const auto start=accepted::info->GetNumStoredMessages();
        check(SUCCEEDED(composer->create(device)),"mixed native route compositor pipeline");base::samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages());
        const auto clear=accepted::info->GetNumStoredMessages();check(SUCCEEDED(composer->record(list,layers[at]->input,result->target.color.Get(),
            result->target.depth.Get(),side,side,at?nullptr:old::sky.data())),"each actual native layer competes through shared scene D32");
        base::clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());result->composers.push_back(std::move(composer));
    }
    base::transition(list,result->target.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    base::transition(list,result->target.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    check(SUCCEEDED(result->color.create(device,result->target.color.Get(),side,side))&&SUCCEEDED(result->color.record(list,result->target.color.Get()))&&
        SUCCEEDED(result->depth.create(device,result->target.depth.Get(),side,side))&&SUCCEEDED(result->depth.record(list,result->target.depth.Get())),
        "final mixed scene HDR and depth are independently read after real GPU composition");return result;
}
struct FinalPixels { std::array<Pixel,side*side> color{};std::array<float,side*side> depth{}; };
static FinalPixels read(const Composition& owner)
{
    FinalPixels result;for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x) {
        const auto at=y*side+x;check(SUCCEEDED(owner.color.copyRgbaPixel(x,y,result.color[at]))&&
            SUCCEEDED(owner.depth.copyR32fPixel(x,y,result.depth[at])),"retired mixed native final color and D32 pixel");
    }return result;
}
static Image winner(const std::vector<Image>& layers)
{
    Image result;result.depth.fill(1);
    for(const auto& image:layers)for(unsigned at=0;at<side*side;++at)if(image.depth[at]<1&&image.depth[at]<=result.depth[at]) {
        result.depth[at]=image.depth[at];for(unsigned plane=0;plane<4;++plane)result.planes[plane][at]=image.planes[plane][at];
    }return result;
}
static unsigned changed(const FinalPixels& a,const FinalPixels& b)
{
    unsigned result=0;for(unsigned at=0;at<side*side;++at) {
        bool different=std::fabs(a.depth[at]-b.depth[at])>=.00002f;
        for(unsigned c=0;c<3;++c)different|=std::fabs(a.color[at][c]-b.color[at][c])>=.002f+.001f*std::fabs(b.color[at][c]);
        result+=different;
    }return result;
}
struct Artifacts
{
    std::filesystem::path directory;std::vector<std::string> materials,finals;unsigned duplicatePixels=0,omittedPixels=0;
    explicit Artifacts(const std::filesystem::path& path):directory(path) {check(!path.empty()&&!std::filesystem::exists(path)&&std::filesystem::create_directories(path),"mixed-route artifacts directory is create-only");}
    void bytes(const std::string& name,const void* data,std::size_t size) {
        std::ofstream file(directory/name,std::ios::binary);check(file.good(),"new mixed-route raw observation opens");file.write(static_cast<const char*>(data),static_cast<std::streamsize>(size));check(file.good(),"all original raw pixels are saved");
    }
    void material(const std::string& name,const Image& native,const Image& reference) {
        base::compareTerminal(native,reference,name.c_str());
        for(const auto& item:std::array<std::pair<const char*,const Image*>,2>{{{"native",&native},{"reference",&reference}}}) {
            std::ofstream file(directory/(name+"-"+item.first+".f32"),std::ios::binary);
            for(const auto& plane:item.second->planes)file.write(reinterpret_cast<const char*>(plane.data()),sizeof(plane));
            file.write(reinterpret_cast<const char*>(item.second->depth.data()),sizeof(item.second->depth));check(file.good(),"complete original four-plane/D32 material image is saved");
        }materials.push_back(name);
    }
    void final(const std::string& name,const FinalPixels& native,const FinalPixels& reference,bool compare=true) {
        if(compare) {
            check(changed(native,reference)==0,"actual combined native HDR/D32 preserves original full-pixel GL comparison bounds");
            for(const auto& pixel:native.color)check(pixel[3]==1,"shared main composition retains exact opaque coverage alpha");
        }
        for(const auto& item:std::array<std::pair<const char*,const FinalPixels*>,2>{{{"native",&native},{"reference",&reference}}}) {
            std::ofstream file(directory/(name+"-"+item.first+".f32"),std::ios::binary);
            file.write(reinterpret_cast<const char*>(item.second->color.data()),sizeof(item.second->color));
            file.write(reinterpret_cast<const char*>(item.second->depth.data()),sizeof(item.second->depth));check(file.good(),"complete final HDR/D32 image is saved");
        }if(compare)finals.push_back(name);
    }
    void report(const std::string& renderer) {
        check(materials.size()==12&&finals.size()==6&&duplicatePixels>0&&omittedPixels>0,"all mixed routes and physical omission/duplication controls completed");
        std::ofstream file(directory/"report.json");check(file.good(),"completed mixed-route report opens after debug validation");
        file<<"{\n\"schema\":\"firedodo-native-impostor-geometry-route-gpu-v1\",\"status\":\"pass\",\n"
            <<"\"hardwareGPUExecuted\":true,\"nativePolicyUsed\":true,\"nativeCacheUsed\":true,\"GLRenderer\":"<<std::quoted(renderer)<<",\n"
            <<"\"width\":"<<side<<",\"height\":"<<side<<",\"stages\":[\"cold\",\"pending\",\"ready\"],\n"
            <<"\"geometryAvatarCounts\":[2,2,1],\"billboardAvatarCounts\":[1,1,2],\"bodyRigidDrawCounts\":[4,4,2],\"linkedPieceDrawCounts\":[2,2,2],\n"
            <<"\"linkedRootSourceSupported\":false,\"authoredLinkedRootPieces\":2,\"linkedStructureAdmissionMeasured\":false,\n"
            <<"\"pendingProducerHeld\":true,\"pendingSourceStayedPublishable\":true,\"privacyClassificationPreserved\":true,\"ordinaryAndBillboardMutuallyExclusive\":true,\n"
            <<"\"materialPairCount\":12,\"finalPairCount\":6,\"duplicateBodyChangedPixels\":"<<duplicatePixels<<",\"omittedLinkedChildChangedPixels\":"<<omittedPixels<<",\n"
            <<"\"combinedMaterialResolver\":\"cpu-depth-resolve-of-native-layer-readbacks\",\n"
            <<"\"allOriginalPixelsCompared\":true,\"boundsChanged\":false,\"croppedPixels\":0,\"excludedPixels\":0,\"GLAtlasUploadsToNative\":0,\n"
            <<"\"liveViewerExecuted\":false,\"liveAdmissionMeasured\":false,\"productionPerformanceMeasured\":false,\"fullSceneParityStatus\":\"not-measured\"\n}\n";
        check(file.good(),"completed mixed-route manifest is saved");
    }
};
static void stage(unsigned index,Artifacts& output,base::Oracle& oracle,source::SimpleOracle& simple,
    ID3D12Device* device,ID3D12CommandQueue* queue,NativeImpostorCache& cache,const ImpostorCacheStamp& stamp,
    base::GlTargets& atlasA,base::GlTargets& atlasC)
{
    const std::array<const char*,3> names{{"cold","pending","ready"}};const std::string name=names[index];const Id frame=901+index;
    auto imageA=acquire(cache,4101,4102,stamp,true),imageC=acquire(cache,4301,4302,stamp,index==2);
    auto a=candidate(1),b=candidate(2),c=candidate(3),hidden=candidate(4);a.cacheReady=imageA.valid();b.sourceSupported=false;c.cacheReady=imageC.valid();hidden.muted=true;
    const std::array<Candidate,4> candidates{{a,b,c,hidden}};Policy route;const auto current=scope(frame);
    check(route.arm(current,true,false,candidates.data(),candidates.size())&&route.size()==(index==2?1u:2u)&&route.billboardSize()==(index==2?2u:1u),
        "real current cache state drives cold/pending geometry and retired ready billboard routing");
    check(!route.selected(current,hidden.uuid,hidden.lifetimeCookie)&&!route.billboard(current,hidden.uuid,hidden.lifetimeCookie),"privacy-protected avatar remains outside both ordinary and retained-image routes");
    std::vector<Fixture> bodies;std::vector<ImpostorBillboardDraw> cached;
    for(const auto& item:std::array<std::pair<Candidate,bool>,3>{{{a,false},{b,false},{c,true}}}) {
        const auto& observed=item.first;const bool right=item.second;
        const bool geometry=route.selected(current,observed.uuid,observed.lifetimeCookie),bill=route.billboard(current,observed.uuid,observed.lifetimeCookie);
        check(geometry!=bill,"every admitted avatar has exactly one actual native route");
        if(geometry) {const auto parts=body(right);bodies.insert(bodies.end(),parts.begin(),parts.end());}
        if(bill)cached.push_back(billboard(observed.uuid==a.uuid?imageA:imageC,right));
    }
    check(bodies.size()==(index==2?2u:4u)&&cached.size()==(index==2?2u:1u),"route-owned source packets contain no duplicated cache body or omitted ordinary avatar");
    rigidFirst(bodies);
    const auto attachments=linked();
    base::GlTargets glCached(oracle,false),glBodies(oracle,false),glLinked(oracle,false),glCombined(oracle,false);
    const auto drawCached=[&](){for(const auto& draw:cached)oracle.terminalDraw(draw,draw.identity.avatar==4101?atlasA:atlasC);};
    const auto drawBodies=[&](){for(const auto& input:bodies)static_cast<avatar::Stock&>(oracle).draw(input);};
    glCached.bind();drawCached();const auto expectedCached=glCached.read();
    glBodies.bind();drawBodies();const auto expectedBodies=glBodies.read();
    glLinked.bind();for(const auto& face:attachments)simple.draw(face);const auto expectedLinked=glLinked.read();
    glCombined.bind();drawCached();drawBodies();for(const auto& face:attachments)simple.draw(face);const auto expected=glCombined.read();
    auto input=base::frame(cached);input.frame=frame;
    auto cachedNative=old::billboard(device,queue,input),bodyNative=avatarGeometry(device,queue,bodies,frame),linkedNative=old::ordinary(device,queue,attachments);
    output.material(name+"-cached",cachedNative.pixels,expectedCached);output.material(name+"-body",bodyNative.pixels,expectedBodies);
    output.material(name+"-linked",linkedNative.pixels,expectedLinked);output.material(name+"-combined",winner({cachedNative.pixels,bodyNative.pixels,linkedNative.pixels}),expected);
    auto light=accepted::lighting(true);light.preExposure=1;
    firedodo_native_test::LegacyLightingFixture controls;controls.shadow=.7f;controls.ao=.8f;controls.radiance={{.8f,.6f,.4f}};
    CloudCommandContext commands;check(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"mixed native lighting and composition share one actual command owner");
    auto cachedLayer=layer(device,commands.list(),std::move(cachedNative),frame,light,controls);
    auto bodyLayer=layer(device,commands.list(),std::move(bodyNative),frame,light,controls);
    auto linkedLayer=layer(device,commands.list(),std::move(linkedNative),frame,light,controls);
    auto forward=compose(device,commands.list(),{cachedLayer.get(),bodyLayer.get(),linkedLayer.get()});
    auto reverse=compose(device,commands.list(),{linkedLayer.get(),bodyLayer.get(),cachedLayer.get()});
    std::unique_ptr<old::Layer> missingLayer,duplicateLayer;std::unique_ptr<Composition> missing,duplicate;
    if(index==2) {
        missingLayer=layer(device,commands.list(),old::ordinary(device,queue,{attachments[0]}),frame,light,controls);
        auto duplicated=bodies;const auto parts=body(true);duplicated.insert(duplicated.end(),parts.begin(),parts.end());
        duplicateLayer=layer(device,commands.list(),avatarGeometry(device,queue,duplicated,frame),frame,light,controls);
        missing=compose(device,commands.list(),{cachedLayer.get(),bodyLayer.get(),missingLayer.get()});
        duplicate=compose(device,commands.list(),{cachedLayer.get(),duplicateLayer.get(),linkedLayer.get()});
    }
    Gate held(device,queue);check(SUCCEEDED(commands.submit())&&commands.ready()==E_PENDING,"actual mixed final native targets remain owned while the consumer fence is held");
    input={};cached.clear();bodies.clear();imageA={};imageC={};route.reset();
    held.release();check(SUCCEEDED(commands.wait(30000)),"final mixed native frame retires after routing observations and caller leases expire");
    mesh_spatial_test::Scene glScene;glScene.planes=expected.planes;glScene.depth=expected.depth;glScene.pbr=probes(frame,controls);
    const auto historyStart=accepted::info->GetNumStoredMessages();const auto history=accepted::history(device,queue,.345f,false,1,frame-1);
    base::samplerSpans.emplace_back(historyStart,accepted::info->GetNumStoredMessages());base::clearSpans.emplace_back(historyStart,accepted::info->GetNumStoredMessages());
    auto parameters=accepted::parameters(glScene.pbr);parameters.frame=frame;parameters.poisson=oracle.poisson;oracle.spatial=nullptr;
    const auto glLighting=oracle.terminal(glScene,light,history,parameters,controls);FinalPixels expectedFinal;
    unsigned covered=0;for(unsigned at=0;at<side*side;++at) {
        expectedFinal.depth[at]=expected.depth[at];expectedFinal.color[at]=expected.depth[at]<1?glLighting.terminal.pixels[at]:old::sky;expectedFinal.color[at][3]=1;covered+=expected.depth[at]<1;
    }
    check(covered>0&&covered<side*side,"mixed independent reference covers real cached/avatar/attachment geometry and native sky");
    const auto actual=read(*forward);output.final(name+"-forward",actual,expectedFinal);output.final(name+"-reverse",read(*reverse),expectedFinal);
    if(index==2) {
        const auto missed=read(*missing),duplicated=read(*duplicate);output.omittedPixels=changed(missed,actual);output.duplicatePixels=changed(duplicated,actual);
        check(output.omittedPixels>0&&output.duplicatePixels>0,"omitting linked child or duplicating retained-avatar body changes actual shared native HDR/D32");
        output.final("control-omitted-linked",missed,expectedFinal,false);output.final("control-duplicated-body",duplicated,expectedFinal,false);
    }
    std::cout<<"[PASS] mixed geometry route "<<name<<" cached="<<(index==2?2:1)<<" regular="<<(index==2?1:2)<<" linkedPieces=2 covered="<<covered<<std::endl;
}
static void run(Artifacts& output,base::Oracle& oracle,source::SimpleOracle& simple,ID3D12Device* device,
    ID3D12CommandQueue* producer,ID3D12CommandQueue* consumer)
{
    const auto authoredA=flat({{.19f,.43f,.71f,1}}),authoredC=flat({{.17f,.79f,.31f,1}});
    base::GlTargets glA(oracle,true),glC(oracle,true);(void)oracle.generate(glA,{authoredA});(void)oracle.generate(glC,{authoredC});
    NativeImpostorCache cache;ImpostorCacheBudget budget;budget.maxEntries=4;budget.maxPending=2;budget.maxLineages=16;const ImpostorCacheStamp stamp{1,1,1};
    check(cache.create(device,producer,backend,budget)==S_OK&&cache.invalidate(4101,4102,stamp)==S_OK&&cache.invalidate(4301,4302,stamp)==S_OK,"real native cache owns two separate current avatar lineages");
    request(cache,cacheSource(authoredA,4101,4102),stamp);drain(device,producer);std::size_t published=0,discarded=0;
    check(cache.poll(&published,&discarded)==S_OK&&published==1&&discarded==0,"first exact native image publishes before mixed routing");
    stage(0,output,oracle,simple,device,consumer,cache,stamp,glA,glC);
    Gate pending(device,producer);const auto packet=cacheSource(authoredC,4301,4302);request(cache,packet,stamp);
    check(cache.pendingSource(packet.identity,stamp)&&cache.stats().pendingProducers==1,"second actual native producer is pending and retains its complete source stamp");
    stage(1,output,oracle,simple,device,consumer,cache,stamp,glA,glC);
    check(cache.pendingSource(packet.identity,stamp),"ordinary geometry route does not dirty or replace the exact pending native source");
    pending.release();drain(device,producer);published=discarded=0;
    check(cache.poll(&published,&discarded)==S_OK&&published==1&&discarded==0,"pending source retires and publishes with its original current stamp");
    stage(2,output,oracle,simple,device,consumer,cache,stamp,glA,glC);
    check(cache.close()==S_OK,"mixed native cache closes after every real consumer retires");
}
}
int main(int argc,char** argv)
{
    namespace test=impostor_geometry_route_gpu;test::cpu();if(argc==2&&!std::strcmp(argv[1],"--cpu-only"))return 0;
    require(argc==3&&!std::strcmp(argv[1],"--output"),"usage: --cpu-only | --output <new-directory>");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"mixed route requires actual D3D12 debug layer");debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory;Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"mixed route hardware DXGI factory");
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++index) {
        DXGI_ADAPTER_DESC1 description{};require(SUCCEEDED(adapter->GetDesc1(&description)),"mixed route adapter description");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))){std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl;break;}adapter.Reset();
    }
    require(device!=nullptr,"mixed route requires a hardware native device");Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"mixed route retains full bounded native diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{};Microsoft::WRL::ComPtr<ID3D12CommandQueue> producer,consumer;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&producer)))&&SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&consumer))),"separate actual cache producer and regular-scene consumer queues");
    mesh_spatial_test::diagnosticDevice=device.Get();mesh_spatial_test::diagnosticQueue=consumer.Get();
    spatial_alpha_test::gl_oracle::Context context;glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);impostor_test::Oracle oracle;test::source::SimpleOracle simple(oracle);
    const auto* renderer=reinterpret_cast<const char*>(glGetString(GL_RENDERER));require(renderer!=nullptr,"stock GL geometry/atlas oracle reports its renderer");
    test::Artifacts output(std::filesystem::absolute(std::filesystem::u8path(argv[2])));test::run(output,oracle,simple,device.Get(),producer.Get(),consumer.Get());
    impostor_test::validateDebug();output.report(renderer);
    std::cout<<"PASS mixed native geometry route GPU stages=3 materialPairs=12 finalPairs=6 allPixels=1 boundsChanged=0 GLAtlasUploadsToNative=0 liveViewerExecuted=0"<<std::endl;return 0;
}
