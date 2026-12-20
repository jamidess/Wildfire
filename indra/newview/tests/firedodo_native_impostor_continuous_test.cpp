// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_continuous_policy.h"
#pragma push_macro("main")
#undef main
#define main impostorContinuousUnusedCacheMain
#include "firedodo_native_impostor_cache_test.cpp"
#undef main
#pragma pop_macro("main")
#include <filesystem>
#include <fstream>
#include <sstream>

// Authored lifecycle integration, not a live viewer admission/performance test.
// The native cache gets owned geometry, poses and authored material bytes only.
// The unchanged stock GL shaders independently generate comparison images.
namespace impostor_continuous_test
{
namespace cache_test=impostor_cache_test;
namespace base=impostor_test;
using Image=base::Image;
using Fixture=base::Fixture;
using Policy=NativeImpostorContinuousPolicy;
static unsigned checks=0,submissions=0,published=0,discarded=0;
static void check(bool value,const char* label) { ++checks;require(value,label); }

struct Avatar
{
    ImpostorRegistryUuid uuid{};
    std::uintptr_t lifetime=0;
    ImpostorRegistryEntry entry;
    ImpostorCacheStamp stamp{1,1,1};
    std::vector<Fixture> fixtures;
    bool present=true,dirty=true;
};
static std::array<Avatar,3> avatars(NativeImpostorRegistry& registry)
{
    constexpr std::array<base::Pixel,3> colors{{{{.19f,.43f,.71f,1}},{{.83f,.27f,.11f,1}},{{.17f,.79f,.31f,1}}}};
    std::array<Avatar,3> result;
    for(std::size_t at=0;at<result.size();++at) {
        auto& avatar=result[at];avatar.uuid[0]=static_cast<std::uint8_t>(at+1);avatar.uuid[15]=71;
        avatar.lifetime=0x7100+at;avatar.entry=registry.observe(avatar.uuid,avatar.lifetime).current;
        avatar.fixtures={cache_test::material(colors[at])};
        const float offset=at==0?0.f:(at==1?.125f:-.125f);
        for(unsigned joint:{0u,1u})avatar.fixtures[0].pose.palette[joint][3]=offset;
        check(avatar.entry.valid(),"actual registry gives each authored UUID/lifetime its own native incarnation");
    }
    return result;
}
static std::array<ImpostorContinuousCandidate,3> candidates(const std::array<Avatar,3>& avatars)
{
    std::array<ImpostorContinuousCandidate,3> result;
    for(std::size_t at=0;at<result.size();++at) {
        result[at].uuid=avatars[at].uuid;result[at].lifetimeCookie=avatars[at].lifetime;
        result[at].visible=result[at].natural=result[at].supported=avatars[at].present;
        result[at].dirty=avatars[at].dirty;
    }
    return result;
}
static ImpostorGenerationSource source(const Avatar& avatar,Id frame,Id backend)
{
    auto fixtures=avatar.fixtures;
    std::vector<AvatarDrawSource> draws;
    for(std::size_t at=0;at<fixtures.size();++at) {
        fixtures[at].state.scope=AvatarDrawScope::ImpostorGeneration;
        draws.push_back(fixtures[at].draw(71000+avatar.entry.avatar+at));
    }
    ImpostorGenerationSource result;
    result.identity={avatar.entry.avatar,avatar.entry.resource,avatar.entry.generation,backend};
    check(result.avatar.capture({frame,backend,avatar.entry.resource,avatar.entry.generation},draws.data(),draws.size())==GrassCheck::Ready,
        "scheduled source keeps exact source frame and full independent registry identity");
    result.view=base::inherited::view(fixtures);result.census.complete=true;
    for(const auto& fixture:fixtures) {
        result.census.opaqueBodyDraws+=fixture.pose.body&&!fixture.state.transparentBody;
        result.census.transparentBodyDraws+=fixture.state.transparentBody;
        result.census.rigidEyeDraws+=!fixture.pose.body;
    }
    check(result.valid(),"continuous authored source is complete and contains no imported GL atlas");
    return result;
}
static ImpostorContinuousConfig policyConfig()
{
    ImpostorContinuousConfig result;result.maxTracked=8;result.maxSourcesPerFrame=2;
    result.maxPending=2;result.minFrameSpacing=2;result.failureCooldownFrames=4;
    // Synthetic frame IDs exercise ownership/fairness, not the production 10 Hz clock.
    result.minMillisecondsBetweenAttempts=0;return result;
}
static ImpostorCacheBudget cacheBudget()
{
    ImpostorCacheBudget result;result.maxEntries=4;result.maxPending=2;result.maxLineages=16;return result;
}
struct FrameEvent { Id frame=0,backend=0;bool enabled=false;std::size_t pending=0,selected=0,submitted=0; };
static std::vector<FrameEvent> events;
static std::size_t prepare(Policy& policy,const std::array<Avatar,3>& avatars,Id frame,Id backend,bool enabled,
    std::size_t pending,std::size_t expected)
{
    const auto batch=candidates(avatars);
    check(policy.prepareFrame(frame,backend,enabled,false,pending,batch.data(),batch.size()),"each authored scheduler frame is monotonic and valid");
    std::size_t selected=0;for(const auto& avatar:avatars)selected+=policy.selected(avatar.uuid,avatar.lifetime);
    check(selected==expected,"actual complete-batch fairness and pending bound select the expected number of sources");
    events.push_back({frame,backend,enabled,pending,selected,0});return selected;
}
static ImpostorGenerationSource submit(Policy& policy,NativeImpostorRegistry& registry,NativeImpostorCache& cache,
    Avatar& avatar,Id frame,Id backend)
{
    check(policy.selected(avatar.uuid,avatar.lifetime),"only the current stock-eligible selected incarnation can begin a source");
    const auto dirtied=registry.dirty(avatar.uuid,avatar.lifetime);check(dirtied.status==ImpostorRegistryStatus::Dirtied,"scheduled ordinary generation advances the actual registry");
    avatar.entry=dirtied.current;const auto token=policy.beginSource(registry,avatar.entry);
    check(token.valid()&&token.frame==frame&&token.backend==backend&&sameImpostorContinuousEntry(token.entry,avatar.entry),
        "synchronous source token binds current registry generation backend and source frame");
    auto input=source(avatar,frame,backend);ImpostorCacheRequestResult result;
    check(cache_test::request(cache,input,avatar.stamp,nullptr,&result)==S_OK&&result.disposition==ImpostorCacheRequestDisposition::Submitted,
        "selected source submits a real bounded native cache producer");
    Id observedFrame=0;
    check(cache.pendingSource(input.identity,avatar.stamp,&observedFrame)&&observedFrame==frame,
        "actual pending producer independently retains the complete scheduled source frame");
    check(policy.finish(token,ImpostorContinuousOutcome::Submitted)&&!policy.hasActiveSource()&&!policy.finish(token,ImpostorContinuousOutcome::Submitted),
        "one actual producer finishes the exact current synchronous claim once");
    avatar.dirty=false;++submissions;++events.back().submitted;return input;
}
static void complete(ID3D12Device* device,ID3D12CommandQueue* queue,NativeImpostorCache& cache,unsigned publish,unsigned discard=0)
{
    cache_test::complete(device,queue,cache,publish,discard);published+=publish;discarded+=discard;
}
static unsigned readyCount(NativeImpostorCache& cache,const std::array<Avatar,3>& avatars)
{
    unsigned count=0;
    for(const auto& avatar:avatars)if(avatar.present) {
        NativeImpostorAtlasImage image;
        const auto hr=cache.acquire(avatar.entry.avatar,avatar.entry.resource,avatar.stamp,image);
        if(hr==S_OK) { check(image.valid()&&sameImpostorIdentity(image.identity(),{avatar.entry.avatar,avatar.entry.resource,avatar.entry.generation,cache.backend()}),
            "READY lookup owns the exact current avatar resource generation and backend");++count; }
        else check(hr==S_FALSE&&!image.valid(),"an unavailable current incarnation is not inferred from resident resource counts");
    }
    return count;
}
static std::string quoted(const std::string& value)
{
    std::string result="\"";
    for(char c:value) { if(c=='\\'||c=='\"')result+='\\';result+=c; }
    return result+'\"';
}
struct Pair
{
    std::string label,native,reference;
    ImpostorIdentity identity;
    Id frame=0;unsigned draws=0;
};
struct Artifacts
{
    std::filesystem::path directory;
    std::vector<Pair> sourcePairs,terminalPairs;
    Pair swap;
    explicit Artifacts(const std::filesystem::path& path):directory(path) {
        check(!path.empty()&&!std::filesystem::exists(path)&&std::filesystem::create_directories(path),"raw GPU evidence directory is create-only");
    }
    void write(const std::string& name,const Image& image,bool terminal) {
        std::ofstream stream(directory/name,std::ios::binary|std::ios::out);check(stream.good(),"new raw image evidence opens");
        const unsigned planes=terminal?4u:3u;
        for(unsigned plane=0;plane<planes;++plane)stream.write(reinterpret_cast<const char*>(image.planes[plane].data()),sizeof(image.planes[plane]));
        if(terminal)stream.write(reinterpret_cast<const char*>(image.depth.data()),sizeof(image.depth));
        check(stream.good(),"every original native/reference pixel is saved without crops or exclusions");
    }
    void atlas(const std::string& label,const Image& native,const Image& reference,const NativeImpostorAtlasImage& image) {
        cache_test::compareColors(native,reference,label.c_str());
        const auto stem="source-"+std::to_string(sourcePairs.size());Pair pair{label,stem+"-native.f32",stem+"-reference.f32",image.identity(),image.sourceFrame(),1};
        write(pair.native,native,false);write(pair.reference,reference,false);sourcePairs.push_back(pair);
    }
    void terminal(const std::string& label,const Image& native,const Image& reference,Id frame,Id backend,unsigned draws) {
        base::compareTerminal(native,reference,label.c_str());
        const auto stem="terminal-"+std::to_string(terminalPairs.size());Pair pair{label,stem+"-native.f32",stem+"-reference.f32",{0,0,0,backend},frame,draws};
        write(pair.native,native,true);write(pair.reference,reference,true);terminalPairs.push_back(pair);
    }
    void report(unsigned swapPixels,const std::string& renderer) {
        check(sourcePairs.size()==8&&terminalPairs.size()==4&&events.size()==11&&submissions==10&&published==8&&discarded==2&&swapPixels>0,
            "complete actual multi-avatar lifecycle reaches every planned native source and consumer stage");
        std::ofstream out(directory/"report.json");check(out.good(),"completed report opens after all GPU assertions pass");
        out<<"{\n\"schema\":\"firedodo-native-impostor-continuous-regression-v1\",\n\"status\":\"pass\",\n"
            <<"\"hardwareGPUExecuted\":true,\"nativeSchedulerUsed\":true,\"nativeCacheUsed\":true,\"GLRenderer\":"<<quoted(renderer)<<",\n"
            <<"\"avatars\":3,\"nativeSubmissions\":"<<submissions<<",\"published\":"<<published<<",\"staleDiscarded\":"<<discarded<<",\n"
            <<"\"syntheticFrames\":true,\"wallClockRateMeasured\":false,\"minMillisecondsBetweenAttempts\":0,\n"
            <<"\"width\":"<<base::side<<",\"height\":"<<base::side<<",\"sourcePairs\":[";
        const auto pairs=[&](const std::vector<Pair>& values) {
            for(std::size_t at=0;at<values.size();++at) { const auto& pair=values[at];if(at)out<<',';
                out<<"{\"label\":"<<quoted(pair.label)<<",\"native\":"<<quoted(pair.native)<<",\"reference\":"<<quoted(pair.reference)
                    <<",\"avatar\":"<<pair.identity.avatar<<",\"resource\":"<<pair.identity.resource<<",\"generation\":"<<pair.identity.generation
                    <<",\"backend\":"<<pair.identity.backend<<",\"frame\":"<<pair.frame<<",\"draws\":"<<pair.draws<<'}'; }
        };
        pairs(sourcePairs);out<<"],\n\"terminalPairs\":[";pairs(terminalPairs);out<<"],\n\"frames\":[";
        for(std::size_t at=0;at<events.size();++at) { const auto& event=events[at];if(at)out<<',';
            out<<"{\"frame\":"<<event.frame<<",\"backend\":"<<event.backend<<",\"enabled\":"<<(event.enabled?"true":"false")
                <<",\"pendingBefore\":"<<event.pending<<",\"selected\":"<<event.selected<<",\"submitted\":"<<event.submitted<<'}'; }
        out<<"],\n\"crossAvatarSwap\":{\"native\":"<<quoted(swap.native)<<",\"reference\":"<<quoted(swap.reference)<<",\"changedPixels\":"<<swapPixels<<"},\n"
            <<"\"controls\":{\"staleGenerationRejected\":true,\"crossAvatarLeaseRejected\":true,\"departureRevoked\":true,"
            <<"\"newLifetimeUsesNewNativeIds\":true,\"disabledGenerationRejected\":true,\"oldBackendRequestRejected\":true,\"oldBackendConsumerRejected\":true,"
            <<"\"heldConsumerSurvivedCacheClose\":true,\"otherAvatarsReadyDuringDirtySource\":true,"
            <<"\"cleanCurrentPendingSkipsGeneration\":true,\"cleanCurrentPendingPublishes\":true},\n"
            <<"\"allOriginalPixelsCompared\":true,\"boundsChanged\":false,\"croppedPixels\":0,\"excludedPixels\":0,"
            <<"\"GLAtlasUploadsToNative\":0,\"liveViewerExecuted\":false,\"liveAdmissionMeasured\":false,\"fullSceneParityStatus\":\"not-measured\"\n}\n";
        check(out.good(),"actual completed lifecycle report is saved");
    }
};
static Image terminalReference(base::Oracle& oracle,const std::array<Avatar,3>& avatars,
    const std::vector<ImpostorBillboardDraw>& draws)
{
    std::array<std::unique_ptr<base::GlTargets>,3> sources;
    for(std::size_t at=0;at<sources.size();++at) { sources[at]=std::make_unique<base::GlTargets>(oracle,true);(void)oracle.generate(*sources[at],avatars[at].fixtures); }
    base::GlTargets output(oracle,false);output.bind();
    for(std::size_t at=0;at<draws.size();++at)oracle.terminalDraw(draws[at],*sources[at]);
    return output.read();
}
static std::vector<ImpostorBillboardDraw> combined(const std::array<NativeImpostorAtlasImage,3>& images)
{
    std::vector<ImpostorBillboardDraw> result;
    for(std::size_t at=0;at<images.size();++at) {
        auto draw=base::billboard(images[at],.2f+.2f*static_cast<float>(at));
        for(auto& vertex:draw.vertices) { vertex.position[0]=vertex.position[0]*.28f-.65f+.65f*static_cast<float>(at);vertex.position[1]*=.8f; }
        result.push_back(draw);
    }
    return result;
}
static ImpostorBillboardFrame mainFrame(const std::vector<ImpostorBillboardDraw>& draws,Id frame,Id backend)
{
    auto result=base::frame(draws);result.frame=frame;result.backend=backend;return result;
}
static void inspectAll(Artifacts& artifacts,base::Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* queue,
    NativeImpostorCache& cache,const std::array<Avatar,3>& avatars,std::array<NativeImpostorAtlasImage,3>& images,const char* label)
{
    check(readyCount(cache,avatars)==3,"all three current incarnations are independently acquirable");
    for(std::size_t at=0;at<avatars.size();++at) {
        const auto& avatar=avatars[at];images[at]=cache_test::acquire(cache,avatar.entry.avatar,avatar.entry.resource,avatar.stamp);
        artifacts.atlas(std::string(label)+"-"+std::to_string(at),cache_test::readImage(device,queue,images[at]),cache_test::reference(oracle,avatar.fixtures),images[at]);
    }
    check(images[0].color(0)!=images[1].color(0)&&images[0].color(0)!=images[2].color(0)&&images[1].color(0)!=images[2].color(0),
        "three current avatars own three physically distinct native atlas resources");
}
static void cpu()
{
    NativeImpostorRegistry registry;auto current=avatars(registry);Policy policy(policyConfig());
    check(policy.valid()&&cacheBudget().valid(),"continuous scheduler and real cache use independent finite budgets");
    prepare(policy,current,101,1703,true,0,2);
    std::size_t selected=0;
    for(auto& avatar:current)if(policy.selected(avatar.uuid,avatar.lifetime)) {
        avatar.entry=registry.dirty(avatar.uuid,avatar.lifetime).current;const auto token=policy.beginSource(registry,avatar.entry);
        const auto packet=source(avatar,101,1703);
        check(token.valid()&&packet.avatar.identity().frame==token.frame&&packet.identity.avatar==token.entry.avatar&&packet.identity.generation==token.entry.generation,
            "portable scheduler registry token and complete owned source agree before any device exists");
        check(policy.finish(token,ImpostorContinuousOutcome::Submitted),"CPU integration finishes an admitted source claim");++selected;
    }
    check(selected==2,"complete batch admits two distinct CPU sources rather than repeating one avatar");
    events.clear();std::cout<<"PASS continuous impostor integration CPU "<<checks<<" checks devices=0 GLContexts=0"<<std::endl;
}
static unsigned gpu(base::Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* producer,ID3D12CommandQueue* consumer,Artifacts& artifacts)
{
    NativeImpostorRegistry registry;auto current=avatars(registry);Policy policy(policyConfig());
    auto owner=std::make_unique<NativeImpostorCache>();check(owner->create(device,producer,1703,cacheBudget())==S_OK,"real multi-avatar cache binds one hardware queue and backend");
    auto& cache=*owner;prepare(policy,current,101,1703,true,0,2);
    {
        cache_test::QueueGate gate(device,producer);
        for(auto& avatar:current)if(policy.selected(avatar.uuid,avatar.lifetime))(void)submit(policy,registry,cache,avatar,101,1703);
        check(cache.stats().pendingProducers==2&&readyCount(cache,current)==0&&cache_test::timedPoll(cache)==E_PENDING,
            "two scheduled native sources remain unacquirable until real GPU producer retirement");
        prepare(policy,current,102,1703,true,cache.stats().pendingProducers,0);
        gate.release();complete(device,producer,cache,2);
    }
    prepare(policy,current,104,1703,true,cache.stats().pendingProducers,1);
    {
        cache_test::QueueGate gate(device,producer);ImpostorGenerationSource pending;
        for(auto& avatar:current)if(policy.selected(avatar.uuid,avatar.lifetime))pending=submit(policy,registry,cache,avatar,104,1703);
        auto& c=current[2];const auto generation=c.entry.generation;
        NativeImpostorAtlasImage absent;Id sourceFrame=0;
        const bool nativeMissing=cache.acquire(c.entry.avatar,c.entry.resource,c.stamp,absent)==S_FALSE;
        const bool exactPending=cache.pendingSource(pending.identity,c.stamp,&sourceFrame);
        check(nativeMissing&&!absent.valid()&&exactPending&&sourceFrame==104&&!c.dirty&&readyCount(cache,current)==2,
            "clean C has a missing READY image but one exact current producer; A and B remain READY");
        // Match the production catch-up observation: an exact current producer
        // is already the bounded work needed for a clean missing-native image.
        c.dirty=c.dirty||(nativeMissing&&!exactPending);
        prepare(policy,current,106,1703,true,cache.stats().pendingProducers,0);
        check(!c.dirty&&!policy.stats().spacingBlocked&&!policy.stats().pendingBlocked&&
            policy.stats().attempted==0&&!policy.beginSource(registry,c.entry).valid()&&
            registry.find(c.uuid,c.lifetime).generation==generation&&cache.stats().pendingProducers==1&&
            cache.pendingSource(pending.identity,c.stamp,&sourceFrame)&&sourceFrame==104&&cache_test::timedPoll(cache)==E_PENDING,
            "clean exact pending suppresses catch-up and tokens without consuming an available scheduler slot or invalidating publication");
        gate.release();complete(device,producer,cache,1);
        const auto publishedC=cache_test::acquire(cache,c.entry.avatar,c.entry.resource,c.stamp);
        check(sameImpostorIdentity(publishedC.identity(),pending.identity)&&publishedC.sourceFrame()==104&&
            registry.find(c.uuid,c.lifetime).generation==generation&&readyCount(cache,current)==3,
            "skipped clean catch-up leaves the original exact producer publishable after real GPU retirement");
    }
    std::array<NativeImpostorAtlasImage,3> images;
    inspectAll(artifacts,oracle,device,producer,cache,current,images,"initial");
    auto draws=combined(images);auto reference=terminalReference(oracle,current,draws);
    artifacts.terminal("three-current-avatars",base::consume(device,consumer,mainFrame(draws,106,1703)),reference,106,1703,3);
    for(std::size_t at=1;at<current.size();++at)
        check(impostor_blend_test::differences(cache_test::reference(oracle,current[0].fixtures),cache_test::reference(oracle,current[at].fixtures))>0,
            "distinct avatar material references are positive controls against cross-avatar source substitution");
    auto bad=mainFrame(draws,106,1703);bad.draws[0].image=images[1];NativeImpostorBillboardFrame refused;
    check(refused.create(device,consumer,base::terminalConfig(),bad)==E_INVALIDARG,"foreign avatar atlas cannot retain another draw identity");
    bad={};
    auto& a=current[0];const auto oldA=cache_test::reference(oracle,a.fixtures);
    a.dirty=true;++a.stamp.content;check(cache.invalidate(a.entry.avatar,a.entry.resource,a.stamp)==S_OK,"dirty source immediately revokes only its own native lookup");
    a.fixtures[0]=cache_test::material({{.79f,.19f,.59f,1}});
    for(unsigned joint:{0u,1u})a.fixtures[0].pose.palette[joint][3]=.125f;
    prepare(policy,current,108,1703,true,0,1);ImpostorGenerationSource obsolete;
    {
        cache_test::QueueGate gate(device,producer);obsolete=submit(policy,registry,cache,a,108,1703);
        check(readyCount(cache,current)==2&&cache_test::timedPoll(cache)==E_PENDING,"B and C remain READY while dirty A has an in-flight replacement");
        ++a.stamp.content;++a.stamp.view;check(registry.dirty(a.uuid,a.lifetime).status==ImpostorRegistryStatus::Dirtied&&
            cache.invalidate(a.entry.avatar,a.entry.resource,a.stamp)==S_OK,"another real dirty event invalidates A's pending older generation");
        a.entry=registry.find(a.uuid,a.lifetime);a.dirty=true;
        a.fixtures[0]=cache_test::material({{.61f,.23f,.83f,1}});
        for(unsigned joint:{0u,1u})a.fixtures[0].pose.palette[joint][3]=-.1875f;
        Id ignored=99;check(!cache.pendingSource(obsolete.identity,{2,1,1},&ignored)&&ignored==0,"obsolete pending source loses publication authority before its fence retires");
        gate.release();complete(device,producer,cache,0,1);
    }
    check(readyCount(cache,current)==2,"discarding stale A does not revoke unrelated B or C");
    prepare(policy,current,111,1703,true,0,1);(void)submit(policy,registry,cache,a,111,1703);complete(device,producer,cache,1);
    check(readyCount(cache,current)==3,"the latest selected replacement restores all three exact READY lookups");
    images[0]=cache_test::acquire(cache,a.entry.avatar,a.entry.resource,a.stamp);
    const auto newA=cache_test::reference(oracle,a.fixtures);
    check(impostor_blend_test::differences(oldA,newA)>0,"authored changed pose and material alter real source pixels");
    unsigned changedCoverage=0;for(unsigned pixel=0;pixel<base::side*base::side;++pixel)
        changedCoverage+=oldA.planes[0][pixel][3]!=newA.planes[0][pixel][3];
    check(changedCoverage>0,"dynamic pose changes source coverage independently from different material colors");
    artifacts.atlas("latest-A-after-stale-discard",cache_test::readImage(device,producer,images[0]),newA,images[0]);
    check(cache_test::request(cache,obsolete,a.stamp)==E_INVALIDARG,"stale accepted generation cannot replay after a newer A publishes");obsolete={};
    auto& b=current[1];const auto departed=b.entry;const auto oldLifetime=b.lifetime;
    check(registry.erase(b.uuid,b.lifetime).status==ImpostorRegistryStatus::Erased&&policy.forget(b.uuid,b.lifetime),"departure revokes actual registry and scheduling incarnation");
    b.present=false;++b.stamp.content;check(cache.invalidate(departed.avatar,departed.resource,b.stamp)==S_OK,"departed native image is ineligible immediately");
    NativeImpostorAtlasImage absent;check(cache.acquire(departed.avatar,departed.resource,{1,1,1},absent)==S_FALSE&&!absent.valid()&&readyCount(cache,current)==2,
        "departed residency is not mistaken for a READY current avatar");
    b.lifetime+=0x100;b.entry=registry.observe(b.uuid,b.lifetime).current;b.present=b.dirty=true;
    check(b.entry.valid()&&b.entry.avatar!=departed.avatar&&b.entry.resource!=departed.resource&&!registry.find(b.uuid,oldLifetime).valid(),
        "same UUID in a new lifetime receives fresh native IDs and cannot revive the old source");
    b.fixtures={cache_test::material({{.93f,.67f,.17f,1}})};prepare(policy,current,113,1703,true,0,1);
    check(!policy.selected(b.uuid,oldLifetime)&&!policy.beginSource(registry,departed).valid(),"old lifetime cannot claim the recreated avatar's selected slot");
    (void)submit(policy,registry,cache,b,113,1703);complete(device,producer,cache,1);
    images[1]=cache_test::acquire(cache,b.entry.avatar,b.entry.resource,b.stamp);
    artifacts.atlas("recreated-B",cache_test::readImage(device,producer,images[1]),cache_test::reference(oracle,b.fixtures),images[1]);
    check(readyCount(cache,current)==3,"recreated avatar and unrelated A/C converge to three exact READY lookups");
    draws=combined(images);reference=terminalReference(oracle,current,draws);
    artifacts.terminal("updated-and-recreated-avatars",base::consume(device,consumer,mainFrame(draws,114,1703)),reference,114,1703,3);
    auto swapped=draws;std::swap(swapped[0].image,swapped[1].image);std::swap(swapped[0].identity,swapped[1].identity);
    const auto wrong=base::consume(device,consumer,mainFrame(swapped,114,1703));unsigned swapPixels=0;
    for(unsigned at=0;at<base::side*base::side;++at) {
        bool different=false;for(unsigned plane=0;plane<4;++plane)for(unsigned lane=0;lane<4;++lane)
            different|=std::fabs(wrong.planes[plane][at][lane]-reference.planes[plane][at][lane])>=(plane<2?.0041f:(plane==2?.00006f:.002f));
        swapPixels+=different;
    }
    check(swapPixels>0,"swapping complete valid avatar leases changes the actual native terminal beyond the original bounds");
    artifacts.swap={"cross-avatar-swap","terminal-swap-native.f32","terminal-swap-reference.f32",{},114,3};
    artifacts.write(artifacts.swap.native,wrong,true);artifacts.write(artifacts.swap.reference,reference,true);
    base::GlTargets glA(oracle,true),glATerminal(oracle,false);(void)oracle.generate(glA,a.fixtures);
    glATerminal.bind();oracle.terminalDraw(base::billboard(images[0]),glA);const auto heldReference=glATerminal.read();
    auto held=std::make_unique<cache_test::HeldBillboard>(device,consumer,images[0]);
    auto oldBackendLease=images[1];images={};draws.clear();swapped.clear();
    a.dirty=true;++a.stamp.content;++a.stamp.lighting;check(cache.invalidate(a.entry.avatar,a.entry.resource,a.stamp)==S_OK,"next appearance/lighting change revokes current A before disable");
    a.fixtures[0]=cache_test::material({{.31f,.53f,.91f,1}});prepare(policy,current,116,1703,true,0,1);ImpostorGenerationSource oldBackendSource;
    {
        cache_test::QueueGate gate(device,producer);oldBackendSource=submit(policy,registry,cache,a,116,1703);
        prepare(policy,current,117,1703,false,cache.stats().pendingProducers,0);
        check(!policy.beginSource(registry,a.entry).valid()&&cache.close()==E_PENDING,"disable revokes source scheduling while closing cache retains pending native GPU ownership");
        check(cache.acquire(a.entry.avatar,a.entry.resource,a.stamp,absent)==E_UNEXPECTED&&!absent.valid(),"closed backend refuses every new acquisition");
        gate.release();complete(device,producer,cache,0,1);check(cache.close()==S_OK,"disabled producer retires and is discarded before cache destruction");
    }
    owner.reset();artifacts.terminal("sole-A-consumer-survives-disable-close",held->finish(),heldReference,901,1703,1);held.reset();
    owner=std::make_unique<NativeImpostorCache>();auto& renewed=*owner;
    check(renewed.create(device,producer,2703,cacheBudget())==S_OK,"re-enabled native cache owns a fresh backend epoch");
    const auto before=base::accepted::info->GetNumStoredMessages();
    check(cache_test::request(renewed,oldBackendSource,a.stamp)==E_INVALIDARG&&base::accepted::info->GetNumStoredMessages()==before,
        "old backend source rejects before allocating or recording new native work");oldBackendSource={};
    auto foreign=mainFrame({base::billboard(oldBackendLease)},120,2703);NativeImpostorBillboardFrame foreignConsumer;
    check(foreignConsumer.create(device,consumer,base::terminalConfig(),foreign)==E_INVALIDARG,"old backend atlas cannot enter the new backend's actual main consumer");oldBackendLease={};foreign={};
    for(auto& avatar:current)avatar.dirty=true;prepare(policy,current,120,2703,true,0,2);
    for(auto& avatar:current)if(policy.selected(avatar.uuid,avatar.lifetime))(void)submit(policy,registry,renewed,avatar,120,2703);
    complete(device,producer,renewed,2);prepare(policy,current,122,2703,true,0,1);
    for(auto& avatar:current)if(policy.selected(avatar.uuid,avatar.lifetime))(void)submit(policy,registry,renewed,avatar,122,2703);
    complete(device,producer,renewed,1);inspectAll(artifacts,oracle,device,producer,renewed,current,images,"renewed-backend");
    draws=combined(images);reference=terminalReference(oracle,current,draws);
    artifacts.terminal("three-avatars-after-backend-reenable",base::consume(device,consumer,mainFrame(draws,123,2703)),reference,123,2703,3);
    images={};draws.clear();check(renewed.close()==S_OK,"all re-enabled producers and consumers retire before final native cache close");
    policy.reset();check(policy.size()==0&&!policy.hasActiveSource()&&registry.reset().count==3,"scheduler and registry release all three current incarnations without rewinding issued identities");
    return swapPixels;
}
}

int main(int argc,char** argv)
{
    using namespace impostor_continuous_test;
    cpu();if(argc==2&&!std::strcmp(argv[1],"--cpu-only"))return 0;
    require(argc==3&&!std::strcmp(argv[1],"--output"),"continuous GPU test requires --output <new-directory>");
    Artifacts artifacts(argv[2]);
    Com<ID3D12Debug> debug;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"continuous actual D3D12 debug layer");debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory;Com<IDXGIAdapter1> adapter;Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"continuous hardware DXGI factory");
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++index) {
        DXGI_ADAPTER_DESC1 description{};require(SUCCEEDED(adapter->GetDesc1(&description)),"continuous hardware adapter metadata");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl;break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"continuous lifecycle uses actual hardware native resources");Com<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"unfiltered bounded continuous native diagnostic queue");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{};Com<ID3D12CommandQueue> producer,consumer;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&producer)))&&SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&consumer))),
        "independent native producer and held consumer queues");
    mesh_spatial_test::diagnosticDevice=device.Get();mesh_spatial_test::diagnosticQueue=producer.Get();
    spatial_alpha_test::gl_oracle::Context context;base::Oracle oracle;
    const auto swapPixels=gpu(oracle,device.Get(),producer.Get(),consumer.Get(),artifacts);base::validateDebug();
    artifacts.report(swapPixels,reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
    std::cout<<"PASS continuous impostor GPU avatars=3 submissions="<<submissions<<" published="<<published<<" staleDiscarded="<<discarded
        <<" sourcePairs="<<artifacts.sourcePairs.size()<<" terminalPairs="<<artifacts.terminalPairs.size()
        <<" allPixels=1 boundsChanged=0 GLAtlasUploadsToNative=0 liveViewerExecuted=0"<<std::endl;
    return 0;
}
