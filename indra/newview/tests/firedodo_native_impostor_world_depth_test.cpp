// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// One fresh ordinary world source becomes a depth-preserving target beside a
// prewarmed planar avatar. This is an isolated feature/ownership regression;
// it never overrides viewer classification or imports a rendered GL image.
#pragma push_macro("main")
#undef main
#define main worldDepthUnusedContactMain
#include "firedodo_native_impostor_depth_contact_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_impostor_cache.h"
#include "../firedodo_impostor_main_capture.h"
#include "../firedodo_impostor_world_warm_request.h"

namespace impostor_world_depth_test
{
namespace depth=impostor_depth_test;
namespace contact=impostor_depth_contact_test;
namespace base=impostor_test;
namespace accepted=legacy_ssr_test;
using Image=base::Image;
using Pixel=base::Pixel;
using Fixture=avatar_test::Fixture;
constexpr unsigned side=base::side;
constexpr Id backend=1703,discoverFrame=899,sourceFrame=900,mainFrame=901;
constexpr std::uintptr_t targetCookie=38601,warmCookie=38602;
constexpr Id targetAvatar=1801,targetResource=1802;
static unsigned cpuChecks=0,publishedSources=0,discardedSources=0,sourcePairs=0,mainPairs=0;
static unsigned planarPixels=0,omittedPixels=0,warmPixels=0,orientationPixels=0,preallocationControls=0;
static unsigned heldConsumers=0,contactPairs=0,rawContactPixels=0,filteredContactPixels=0;
static unsigned rawPlanarPixels=0,filteredPlanarPixels=0,rawHeadPixels=0,filteredHeadPixels=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }

static ImpostorGenerationSource source(const std::vector<Fixture>& authored,Id avatar,Id resource,Id generation,Id frame,bool preserveDepth)
{
    auto fixtures=authored; std::vector<AvatarDrawSource> draws;
    for(std::size_t at=0;at<fixtures.size();++at) {
        fixtures[at].state.scope=AvatarDrawScope::ImpostorGeneration;
        draws.push_back(fixtures[at].draw(38700+at));
    }
    ImpostorGenerationSource result; result.identity={avatar,resource,generation,backend};
    require(result.avatar.capture({frame,1,resource,1},draws.data(),draws.size())==GrassCheck::Ready,
        "world source owns original authored geometry at its actual source frame");
    result.view=avatar_test::view(fixtures); result.census.complete=true;
    for(const auto& fixture:fixtures) {
        result.census.opaqueBodyDraws+=fixture.pose.body&&!fixture.state.transparentBody;
        result.census.rigidEyeDraws+=!fixture.pose.body;
        result.census.transparentBodyDraws+=fixture.state.transparentBody;
    }
    if(preserveDepth) result.depthCamera=depth::camera(frame);
    require(result.valid(),"complete world source has no post eye draws or rendered-image input");
    return result;
}
static std::vector<Fixture> warmFixtures()
{
    auto body=depth::rectangle(-1.25f,1.25f,-1.25f,1.25f,1,{{.13f,.79f,.31f,1}});
    for(auto& vertex:body.vertices) vertex.normal={{0,0,1}};
    return {body};
}
static ImpostorBillboardDraw warmDraw(const NativeImpostorAtlasImage& image)
{
    auto result=base::billboard(image,.61f); result.state.cullEnabled=false;
    result.modelViewProjection[0]=.2f; result.modelViewProjection[3]=.75f;
    result.modelViewProjection[5]=.65f; result.modelViewProjection[7]=-.05f;
    return result;
}
static void cpu()
{
    const ImpostorIdentity pending{targetAvatar,targetResource,2,backend};
    ImpostorWorldWarmRequest refused;
    check(!refused.arm(discoverFrame,backend,targetCookie,100,pending,discoverFrame,true),
        "depth world requests refuse pending-source adoption instead of trusting an old source camera");
    ImpostorWorldWarmRequest request;
    check(request.arm(discoverFrame,backend,targetCookie,100,{},0,true)&&request.needsSource()&&request.claimSource(sourceFrame,101),
        "world depth explicitly claims one fresh source even without an adoptable old cache ticket");
    const ImpostorIdentity exact{targetAvatar,targetResource,3,backend};
    check(request.submitted(sourceFrame,targetCookie,exact,true)&&!request.claimSource(sourceFrame,102)&&
        request.poll(sourceFrame,backend,targetCookie,exact,false,102)==ImpostorWorldWarmPoll::Waiting,
        "one source claim waits for authoritative native retirement and never regenerates twice");
    check(request.poll(mainFrame,backend,targetCookie,exact,true,103)==ImpostorWorldWarmPoll::Ready&&
        request.depthRenderFrame(mainFrame,targetCookie,exact),"only exact ready source identity authorizes depth on one later main frame");
    auto foreign=exact; ++foreign.avatar;
    check(!request.depthRenderFrame(mainFrame,warmCookie,exact)&&!request.depthRenderFrame(mainFrame,targetCookie,foreign)&&
        !request.depthRenderFrame(mainFrame+1,targetCookie,exact),"other avatars, lifetimes and frames cannot borrow target depth admission");
    check(request.consumed()&&!request.depthRenderFrame(mainFrame,targetCookie,exact),"consumption clears one-frame world depth authority");
    const auto packet=source(contact::authored(),targetAvatar,targetResource,3,sourceFrame,true);
    check(packet.depthCamera.validFor(sourceFrame,{side,side})&&packet.avatar.identity().frame==sourceFrame,
        "fresh native source camera and body snapshot share exact frame and extent");
    std::cout<<"[PASS] Ordinary world depth CPU="<<cpuChecks<<" devices=0 GLContexts=0 viewerClassificationClaim=0\n";
}

struct QueueGate {
    Microsoft::WRL::ComPtr<ID3D12Fence> fence; bool released=false;
    QueueGate(ID3D12Device* device,ID3D12CommandQueue* queue) {
        require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)))&&
            SUCCEEDED(queue->Wait(fence.Get(),1)),"test holds actual world-depth GPU queue before submission");
    }
    void release() { require(!released&&SUCCEEDED(fence->Signal(1)),"release exact world-depth test queue fence"); released=true; }
    ~QueueGate() { if(!released&&fence) (void)fence->Signal(1); }
};
static void drain(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(commands.submit())&&
        SUCCEEDED(commands.wait(30000)),"explicit diagnostic fence retires existing native source work without cache busy polling");
}
static void request(NativeImpostorCache& cache,const ImpostorGenerationSource& input,const ImpostorCacheStamp& stamp)
{
    const auto begin=accepted::info->GetNumStoredMessages(); std::string diagnostic;
    const auto hr=cache.request(input,stamp,nullptr,nullptr,&diagnostic);
    base::samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    base::clearSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
    require(hr==S_OK,"actual world cache owns one native source create/record/submit transaction");
}
static void retire(ID3D12Device* device,ID3D12CommandQueue* queue,NativeImpostorCache& cache,std::size_t published,std::size_t discarded=0)
{
    drain(device,queue); std::size_t actualPublished=0,actualDiscarded=0;
    require(cache.poll(&actualPublished,&actualDiscarded)==S_OK&&actualPublished==published&&actualDiscarded==discarded,
        "one authoritative retirement publishes/discards exactly the expected native sources");
    publishedSources+=static_cast<unsigned>(published); discardedSources+=static_cast<unsigned>(discarded);
}
static NativeImpostorAtlasImage acquire(NativeImpostorCache& cache,Id avatar,Id resource,const ImpostorCacheStamp& stamp)
{
    NativeImpostorAtlasImage image;
    require(cache.acquire(avatar,resource,stamp,image)==S_OK&&image.valid(),"exact world source acquires only after authoritative producer retirement");
    return image;
}
static Image observeSource(ID3D12Device* device,ID3D12CommandQueue* queue,const NativeImpostorAtlasImage& image)
{
    CloudCommandContext commands; std::array<CloudReadback,3> colors; base::Depth24Readback depthRead;
    require(image.valid()&&image.depth()&&SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),
        "new retired world source owns original native D24 and immutable source camera");
    for(unsigned plane=0;plane<3;++plane) {
        auto* texture=image.color(plane); base::transition(commands.list(),texture,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(colors[plane].create(device,texture,side,side))&&SUCCEEDED(colors[plane].record(commands.list(),texture)),
            "native world source material readback is an observation only");
        base::transition(commands.list(),texture,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    base::transition(commands.list(),image.depth(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    depthRead.record(device,commands.list(),image.depth());
    base::transition(commands.list(),image.depth(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"world source observation retires before original-format CPU maps");
    Image result; result.depth=depthRead.read();
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) for(unsigned plane=0;plane<3;++plane)
        require(SUCCEEDED(colors[plane].copyRgbaPixel(x,y,result.planes[plane][y*side+x])),"retired world source material pixel copy");
    return result;
}
static Image glMain(base::Oracle& stock,depth::DepthOracle& oracle,base::GlTargets& target,
    const base::GlTargets& warm,const base::GlTargets& fresh,const ImpostorBillboardDraw& warmInput,
    const ImpostorBillboardDraw& targetInput,bool planar=false,bool omit=false)
{
    target.bind(); stock.terminalDraw(warmInput,warm);
    if(!omit) {
        if(planar) { auto copy=targetInput; copy.depthCamera.enabled=false; stock.terminalDraw(copy,fresh); }
        else oracle.render(targetInput,fresh,depth::camera(sourceFrame));
    }
    return target.read();
}

static void run(base::Oracle& stock,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const ImpostorCacheStamp stamp{1,1,1}; const auto authored=contact::authored(),warmAuthored=warmFixtures();
    base::GlTargets glWarm(stock,true),glFresh(stock,true),target(stock,false);
    (void)stock.generate(glWarm,warmAuthored); const auto sourceExpected=stock.generate(glFresh,authored);
    auto cache=std::make_unique<NativeImpostorCache>(); ImpostorCacheBudget budget; budget.maxEntries=2; budget.maxPending=1;
    require(cache->create(device,queue,backend,budget)==S_OK,"world depth uses bounded native cache alongside a warm ordinary avatar");
    request(*cache,source(warmAuthored,1701,1702,1,discoverFrame,false),stamp); retire(device,queue,*cache,1);
    auto warmImage=acquire(*cache,1701,1702,stamp); auto warm=warmDraw(warmImage);
    request(*cache,source(authored,targetAvatar,targetResource,1,discoverFrame,true),stamp); retire(device,queue,*cache,1);
    auto oldImage=acquire(*cache,targetAvatar,targetResource,stamp);
    require(oldImage.depth()&&oldImage.identity().generation==1,"target already has a retired depth-capable image before its forced fresh request");

    auto stale=source(authored,targetAvatar,targetResource,2,discoverFrame,true); const auto staleIdentity=stale.identity;
    QueueGate staleGate(device,queue); request(*cache,stale,stamp); Id pendingFrame=0;
    require(cache->pendingSource(staleIdentity,stamp,&pendingFrame)&&pendingFrame==discoverFrame,
        "target additionally has a real old pending source that must not be adopted for depth");
    ImpostorWorldWarmRequest rejected;
    require(!rejected.arm(discoverFrame,backend,targetCookie,100,staleIdentity,discoverFrame,true),
        "depth admission refuses actual pending generation instead of borrowing its source metadata");
    ImpostorWorldWarmRequest coordinator;
    require(coordinator.arm(discoverFrame,backend,targetCookie,100,{},0,true)&&coordinator.needsSource(),
        "existing ready and pending images cannot skip the world-depth fresh-source claim");
    {
        ImpostorMainCapture discovery;
        require(discovery.arm(discoverFrame,backend,side,side),"actual main collector observes the complete discovery frame");
        auto serial=discovery.observe(); require(discovery.append(serial,warmCookie,warm.identity,warm),"warm ordinary planar avatar is owned during discovery");
        serial=discovery.observe(); require(discovery.deferSource(serial)&&!discovery.finish(2)&&discovery.stats().physical==2&&
            discovery.stats().owned==1&&discovery.stats().missing==1&&!discovery.stats().unsupported,
            "only intended depth target defers discovery even though an old retired target image exists");
    }
    require(cache->invalidate(targetAvatar,targetResource,stamp)==S_OK&&!cache->pendingSource(staleIdentity,stamp),
        "fresh depth preparation revokes stale pending source eligibility before collecting a new generation");
    staleGate.release(); retire(device,queue,*cache,0,1); stale={}; oldImage={};
    require(coordinator.claimSource(sourceFrame,101),"world depth coordinator authorizes one actual fresh source frame");
    auto fresh=source(authored,targetAvatar,targetResource,3,sourceFrame,true); const auto identity=fresh.identity;
    QueueGate producerGate(device,queue); request(*cache,fresh,stamp);
    require(coordinator.submitted(sourceFrame,targetCookie,identity,true)&&!coordinator.claimSource(sourceFrame,102),
        "fresh complete native depth source submits exactly once"); fresh={};
    NativeImpostorAtlasImage unavailable;
    require(cache->pendingSource(identity,stamp,&pendingFrame)&&pendingFrame==sourceFrame&&cache->poll()==E_PENDING&&
        cache->acquire(targetAvatar,targetResource,stamp,unavailable)==S_FALSE&&!unavailable.valid()&&
        coordinator.poll(sourceFrame,backend,targetCookie,identity,false,102)==ImpostorWorldWarmPoll::Waiting,
        "held actual fresh producer publishes neither depth lease nor main retry early");
    producerGate.release(); retire(device,queue,*cache,1);
    auto image=acquire(*cache,targetAvatar,targetResource,stamp);
    require(image.sourceFrame()==sourceFrame&&image.depthCamera().validFor(sourceFrame,{side,side})&&image.depth()&&
        coordinator.poll(mainFrame,backend,targetCookie,identity,true,103)==ImpostorWorldWarmPoll::Ready&&
        coordinator.depthRenderFrame(mainFrame,targetCookie,identity),"exact retired fresh source authorizes one later world depth target");
    base::compareAtlas(observeSource(device,queue,image),sourceExpected,"fresh world cache source compared to independently GL-generated original D24"); ++sourcePairs;
    auto mainCamera=depth::camera(mainFrame); auto depthDraw=depth::draw(image,mainCamera);
    require(!warm.depthCamera.enabled&&!coordinator.depthRenderFrame(mainFrame,warmCookie,warm.identity),
        "prewarmed other avatar keeps unchanged planar rendering beside exact depth target");
    ImpostorBillboardFrame input;
    {
        ImpostorMainCapture capture; require(capture.arm(mainFrame,backend,side,side),"one later full main capture owns both physical billboards");
        auto serial=capture.observe(); require(capture.append(serial,warmCookie,warm.identity,warm),"later main capture keeps warm planar source");
        serial=capture.observe(); require(capture.append(serial,targetCookie,identity,depthDraw)&&capture.finish(2)&&capture.stats().complete&&
            capture.stats().physical==2&&capture.stats().owned==2&&!capture.stats().missing&&!capture.stats().unsupported,
            "complete actual main census owns warm planar plus exact fresh depth target");
        require(capture.take(input)&&input.draws.size()==2&&
            !input.draws[0].depthCamera.enabled&&input.draws[1].depthCamera.enabled,"mixed main frame preserves exact per-avatar depth admission");
    }
    depth::DepthOracle oracle(stock); const auto expected=glMain(stock,oracle,target,glWarm,glFresh,warm,depthDraw);

    NativeImpostorBillboardFrame renderer; std::string diagnostic; auto messages=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.create(device,queue,depth::config(),input,&diagnostic)),"mixed world frame uses real native ordinary/depth billboard renderer");
    base::samplerSpans.emplace_back(messages,accepted::info->GetNumStoredMessages()); messages=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.record()),"actual mixed world main material/D32 producer records");
    base::clearSpans.emplace_back(messages,accepted::info->GetNumStoredMessages());
    TerrainOutputSnapshot snapshot; require(SUCCEEDED(renderer.snapshot(snapshot)),"mixed main output owns common scene adoption boundary");
    std::array<CloudReadback,4> colors; CloudReadback mainDepth; (void)depth::readOutput(device,renderer,colors,mainDepth);
    QueueGate consumerGate(device,queue); require(SUCCEEDED(renderer.submit())&&renderer.ready()==E_PENDING,"mixed final consumer remains genuinely in flight");
    input={}; image={}; warmImage={}; warm={}; depthDraw={};
    require(cache->close()==S_OK,"cache closes after transferring both old planar/new depth leases to held consumer"); cache.reset();
    require(renderer.ready()==E_PENDING,"cache destruction cannot retire or release held mixed world consumer leases");
    consumerGate.release(); require(SUCCEEDED(renderer.wait(30000)),"sole mixed world consumer retires its retained source dependencies"); ++heldConsumers;
    const auto actual=depth::readRetired(colors,mainDepth); depth::compare(actual,expected,"fresh world depth target beside warm planar avatar after cache close"); ++mainPairs;
    require(coordinator.consumed()&&!coordinator.depthRenderFrame(mainFrame,targetCookie,identity),"successful exact world retry is consumed once");

    // Independent source generations used only after the sole-lease case has
    // retired. No comparison baseline below uses a native source readback.
    auto controlSource=depth::produce(device,queue,source(authored,targetAvatar,targetResource,4,sourceFrame,true));
    auto warmControl=base::produce(device,queue,source(warmAuthored,1701,1702,2,discoverFrame,false));
    auto controlWarm=warmDraw(warmControl.image); auto controlDepth=depth::draw(controlSource.image,mainCamera);
    const auto planarExpected=glMain(stock,oracle,target,glWarm,glFresh,controlWarm,controlDepth,true);
    auto planarDraw=controlDepth; planarDraw.depthCamera.enabled=false;
    auto planar=depth::consume(device,queue,base::frame({controlWarm,planarDraw}));
    depth::compare(planar.pixels,planarExpected,"independent unchanged planar control alongside warm avatar"); ++mainPairs;
    planarPixels=depth::depthDifferences(expected,planar.pixels);
    const auto omittedExpected=glMain(stock,oracle,target,glWarm,glFresh,controlWarm,controlDepth,false,true);
    auto omitted=depth::consume(device,queue,base::frame({controlWarm}));
    depth::compare(omitted.pixels,omittedExpected,"omitted intended depth target leaves actual warm planar avatar"); ++mainPairs;
    omittedPixels=depth::depthDifferences(expected,omitted.pixels);
    for(unsigned at=0;at<side*side;++at) warmPixels+=std::fabs(expected.depth[at]-.61f)<.00002f;
    require(planarPixels&&omittedPixels&&warmPixels,"depth target, wrong planar depth, omitted target and preserved warm avatar are all nonvacuous");

    for(unsigned mode=0;mode<3;++mode) {
        auto wrong=controlDepth;
        if(mode==0) { wrong.depthCamera.view[3]=.01f; wrong.modelViewProjection=depth::multiplyIndependent(wrong.depthCamera.projection,wrong.depthCamera.view); }
        else if(mode==1) wrong.depthCamera.anchor[1]=.01f;
        else wrong.depthCamera.coordinateOrigin[0]+=.25;
        NativeImpostorBillboardFrame refused; const auto before=accepted::info->GetNumStoredMessages();
        require(!base::frame({controlWarm,wrong}).valid()&&refused.create(device,queue,depth::config(),base::frame({controlWarm,wrong}))==E_INVALIDARG&&
            !refused.readbackCommands()&&accepted::info->GetNumStoredMessages()==before,
            "translated camera, moved avatar anchor and changed coordinate origin reject before native main allocations or GPU diagnostics"); ++preallocationControls;
    }
    auto rotatedCamera=mainCamera; rotatedCamera.view={{.96f,0,.28f,0,0,1,0,0,-.28f,0,.96f,0,0,0,0,1}};
    auto rotated=depth::draw(controlSource.image,rotatedCamera);
    const auto rotatedExpected=glMain(stock,oracle,target,glWarm,glFresh,controlWarm,rotated);
    auto rotatedNative=depth::consume(device,queue,base::frame({controlWarm,rotated}));
    depth::compare(rotatedNative.pixels,rotatedExpected,"same-origin oriented world depth target retains independent feature oracle"); ++mainPairs;
    orientationPixels=depth::depthDifferences(expected,rotatedNative.pixels); require(orientationPixels>0,"same-origin orientation changes actual target reprojection");

    auto bank=contact::bank(device,queue,std::move(snapshot));
    auto true3D=authored; const float distance=(4.f*.25f/(4.f-.25f))/(4.f/(4.f-.25f)-.61f);
    auto warmPlane=depth::rectangle(.55f,.95f,-.7f,.6f,distance,{{.13f,.79f,.31f,1}});
    for(auto& vertex:warmPlane.vertices) vertex.normal={{0,0,1}};
    true3D.push_back(warmPlane); auto direct=depth::direct(device,queue,true3D,mainCamera);
    auto directBank=contact::bank(device,queue,std::move(direct.snapshot));
    for(unsigned at=0;at<side*side;++at) {
        require(std::fabs(bank.actualDepth[at]-directBank.actualDepth[at])<.00002f,"mixed world depth/planar bank matches independent true-3D depth before contact");
        for(unsigned channel=0;channel<4;++channel)
            require(std::fabs(bank.actualNormal[at][channel]-directBank.actualNormal[at][channel])<.00006f,
                "mixed whole-opaque bank preserves independent matching normals at unchanged format bound");
    }
    const auto contactActual=contact::run(device,queue,bank,mainCamera),contactDirect=contact::run(device,queue,directBank,mainCamera);
    contact::compare(contactActual,contactDirect,"mixed world fresh-depth plus warm-planar bank reproduces true-3D main contact and both red blur phases"); ++contactPairs;
    const auto off=contact::run(device,queue,bank,mainCamera,false);
    rawContactPixels=contact::differences(contactActual.raw,off.raw); filteredContactPixels=contact::differences(contactActual.filtered,off.filtered);
    auto planarBank=contact::bank(device,queue,std::move(planar.snapshot)); const auto planarContact=contact::run(device,queue,planarBank,mainCamera);
    rawPlanarPixels=contact::differences(contactActual.raw,planarContact.raw); filteredPlanarPixels=contact::differences(contactActual.filtered,planarContact.filtered);
    auto torsoOnly=std::vector<Fixture>{authored[0],warmPlane}; auto headRemoved=depth::direct(device,queue,torsoOnly,mainCamera);
    auto removedBank=contact::bank(device,queue,std::move(headRemoved.snapshot)); const auto removed=contact::run(device,queue,removedBank,mainCamera);
    rawHeadPixels=contact::differences(contactActual.raw,removed.raw); filteredHeadPixels=contact::differences(contactActual.filtered,removed.filtered);
    require(rawContactPixels&&filteredContactPixels&&rawPlanarPixels&&filteredPlanarPixels&&rawHeadPixels&&filteredHeadPixels,
        "contact-off, target-planar and removed-head controls independently change actual raw and filtered main visibility");
    contact::observeBank(device,queue,bank,true); contact::observeBank(device,queue,directBank,true);
    const auto held=contact::run(device,queue,bank,mainCamera,true,true);
    contact::compare(held,contactActual,"final world depth/contact generation retains geometry and map dependencies through held consumer fence"); ++contactPairs;
    std::cout<<"[PASS] WORLD_DEPTH publishedSources="<<publishedSources<<" staleDiscarded="<<discardedSources<<" sourcePairs="<<sourcePairs
        <<" mainPairs="<<mainPairs<<" physicalMainDraws=2 depthDraws=1 warmPlanarDraws=1 planarPixels="<<planarPixels<<" omittedTargetPixels="<<omittedPixels
        <<" warmPixels="<<warmPixels<<" orientationPixels="<<orientationPixels<<" preallocationControls="<<preallocationControls<<" heldCacheCloseConsumers="<<heldConsumers
        <<" contactPairs="<<contactPairs<<" rawContact="<<rawContactPixels<<" filteredContact="<<filteredContactPixels
        <<" rawPlanar="<<rawPlanarPixels<<" filteredPlanar="<<filteredPlanarPixels<<" rawHead="<<rawHeadPixels<<" filteredHead="<<filteredHeadPixels
        <<" MainCapture=1 freshSourceClaim=1 pendingAdoption=0 originalMaterialBounds=.0041/.00006 originalD24Steps=2 originalD32Bound=.00002 originalContactBound=.006"
        <<" GLAtlasUploadsToNative=0 viewerClassificationClaim=0 fullHDRCompositionClaim=0 imageFiltering=0\n";
}
}

int main(int argc,char** argv)
{
    namespace test=impostor_world_depth_test; test::cpu();
    if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"ordinary world depth regression accepts only --cpu-only");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"world depth actual debug layer"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"world depth hardware factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"world depth hardware adapter metadata");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"world depth test requires actual hardware"); Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"world depth retains all bounded debug messages");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"world depth actual source/main queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    spatial_alpha_test::gl_oracle::Context context; glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    impostor_test::Oracle stock; test::run(stock,device.Get(),queue.Get()); impostor_test::validateDebug();
    return 0;
}
