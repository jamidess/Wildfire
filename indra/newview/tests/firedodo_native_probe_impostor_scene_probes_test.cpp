// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_NATIVE_ORDINARY_RECEIVERS_FIXTURE
#error The driver supplies the unchanged entrypoint-renamed ordinary receiver fixture.
#endif
#include FIREDODO_NATIVE_ORDINARY_RECEIVERS_FIXTURE
#include "firedodo_native_probe_impostor_scene_probes_fixture.h"

namespace impostor_scene_probes_test
{
static void cpu()
{
    const boot::Rows rows;const auto selected=selection(rows);
    need(camera().validFor(frameNumber,{side,side})&&camera().view!=identity()&&selected.view==transpose(camera().view),"source camera is genuinely rigid/nonidentity with explicit GL-column versus native-row convention");
    const auto raw=projectionGL();auto native=transpose(raw);for(unsigned c=0;c<4;++c)native[8+c]=.5f*(native[8+c]+native[12+c]);
    need(native==projection()&&pbr(selected).inverseProjection==terrainLightingInverseProjection(raw),"actual source GL projection is converted once to native depth and inverse-projection metadata");
    for(bool rigged:{false,true}){const auto value=pose(rigged);need(value.valid()&&value.skin.joints.size()==(rigged?110u:0u),"source static/raw110 poses retain the original executed camera and skin branch");
        need(value.modelViewProjection==(rigged?projection():impostorDepthMultiply(projection(),value.modelView)),"source static MVP and rigged projection are independently formed at the correct boundary");}
    const auto avatar=avatarPacket(0),material=materialPacket(0);
    need(avatar.avatar.ready()&&avatar.avatar.states()[0].scope==AvatarDrawScope::ImpostorGeneration&&avatar.hasAvatarPost,"authored source avatar owns a deferred body and both actual post invocations");
    for(unsigned sweep=0;sweep<2;++sweep){need(avatar.avatarPost[sweep].avatar.ready()&&avatar.avatarPost[sweep].avatar.states()[0].avatarSkin.enabled,"both source-eye packets preserve scalar-zero raw45 skin rather than generic object skin");
        need(material.materialSource.alphaPost[sweep].runCount()==4&&material.materialSource.census.alphaPhaseRuns[sweep]==std::array<std::size_t,2>{{2,2}},"each material sweep retains two rigged and two static physical runs");}
    need(!avatar.valid()&&!material.valid(),"native-only source profiles cannot become ready without genuine completed native probe capabilities");
    AvatarBody body;need(std::all_of(body.vertices.begin(),body.vertices.end(),[&](const auto& vertex){return validAvatarTransformedVertex(vertex,body.matrices);}),"all deferred source vertices have defined raw45 transformed positions and normals");
    ImpostorModernSourceNativeInputs empty;need(empty.empty()&&!empty.valid()&&!empty.completedSpatial()&&!empty.completedSelection(),"neutral source carrier contains no fabricated native mixed publication");
    std::uint64_t bytes=0;need(impostorCacheSourceBytes(avatar,bytes)&&bytes>0,"source payload budget includes owned original geometry, images and both physical palettes even before GPU admission");
    ImpostorCacheLineage lineage;const auto id=sourceIdentity(0,0);const ImpostorCacheReuseStamp stamp{1,2,3};
    need(lineage.initialize(id.avatar,id.resource,id.backend,stamp)&&lineage.accepts(id,stamp)&&lineage.acceptSubmitted(id,stamp),"actual cache lineage accepts one exact source generation and frozen content/view/lighting stamp");
    need(!lineage.accepts(id,stamp)&&lineage.publishable(id,stamp,lineage.dirtySerial()),"duplicate source generations cannot replace the pending immutable cache generation");
    auto next=id;++next.generation;auto changed=stamp;++changed.lighting;
    need(lineage.invalidate(id.resource,changed)&&!lineage.publishable(id,stamp,lineage.dirtySerial())&&lineage.accepts(next,changed),"a changed completed-probe lighting stamp revokes stale pending publication without changing content/view");
    for(unsigned field=0;field<4;++field){auto bad=camera();if(field==0)bad.view[0]=2;if(field==1)bad.projection=identity();if(field==2)bad.frame=0;if(field==3)bad.view[3]=std::numeric_limits<float>::quiet_NaN();need(!bad.valid(),"malformed/nonfinite/unscoped offscreen source cameras reject before native allocations");}
    ImpostorCacheBudget budget;need(budget.valid()&&budget.maxPendingProbeBytes==128ull*1024*1024,"completed source banks have a separate bounded transient probe reservation");budget.maxPendingProbeBytes=0;need(!budget.valid(),"zero probe reservation cannot disable completed source accounting");budget.maxPendingProbeBytes=128ull*1024*1024+1;need(!budget.valid(),"probe source reservations cannot silently exceed the native cache cap");
    std::cout<<"PASS completed SceneProbes impostor CPU="<<checks<<" GPUExecuted=0 GLContexts=0"<<std::endl;
}
struct Image
{
    unsigned planes=0;bool atlas=false;std::array<std::vector<std::uint8_t>,4> color;std::vector<std::uint8_t> depth;
    bool operator==(const Image& other)const{return planes==other.planes&&atlas==other.atlas&&color==other.color&&depth==other.depth;}
};
static std::array<float,4> components(const Image& image,std::size_t pixel)
{
    std::array<float,4> result{};
    if(image.atlas)for(unsigned c=0;c<4;++c)result[c]=image.color[0][pixel*4+c]/255.f;
    else for(unsigned c=0;c<4;++c){std::uint16_t value=0;std::memcpy(&value,image.color[0].data()+pixel*8+c*2,2);
        const unsigned exponent=(value>>10)&31u,mantissa=value&1023u;const float sign=(value&0x8000u)?-1.f:1.f;
        result[c]=sign*std::ldexp(exponent?1.f+float(mantissa)/1024.f:float(mantissa)/1024.f,exponent?int(exponent)-15:-14);}return result;
}
static unsigned changed(const Image& a,const Image& b,int region=-1,unsigned profile=0)
{
    need(a.planes==b.planes&&a.atlas==b.atlas,"same original native image formats compared without conversion");unsigned count=0;
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){if(region>=0){const float nx=(float(x)+.5f)*2/side-1;
            if(profile==0){if((region==0&&!(nx>-.75f&&nx<-.15f))||(region==1&&!(nx>.15f&&nx<.75f)))continue;}
            else{const float left=-.88f+.44f*region;if(!(nx>left+.04f&&nx<left+.32f))continue;}}
        const auto first=components(a,std::size_t(y)*side+x),second=components(b,std::size_t(y)*side+x);if(first[0]!=second[0]||first[1]!=second[1]||first[2]!=second[2])++count;}return count;
}
static void writeImage(const std::filesystem::path& output,unsigned profile,unsigned ordinal,const char* stage,const Image& image)
{
    const std::string name=(profile?"material":"avatar")+std::string("-case")+std::to_string(ordinal)+"-"+stage+".json";
    std::ofstream stream;stream.exceptions(std::ios::badbit|std::ios::failbit);stream.open(output/name,std::ios::binary);
    stream<<"{\"schema\":\"firedodo-impostor-native-planes-v1\",\"profile\":\""<<(profile?"material":"avatar")<<"\",\"case\":"<<ordinal<<",\"stage\":\""<<stage<<"\",\"width\":"<<side<<",\"height\":"<<side<<",\"pixelOrder\":\"row-major-yx\",\"planes\":[";
    for(unsigned plane=0;plane<image.planes;++plane){if(plane)stream<<',';const unsigned stride=plane==2||plane==3||(!image.atlas&&plane==0)?8u:4u;
        const char* format=plane==2?"DXGI_FORMAT_R16G16B16A16_UNORM":plane==3||(!image.atlas&&plane==0)?"DXGI_FORMAT_R16G16B16A16_FLOAT":"DXGI_FORMAT_R8G8B8A8_UNORM";
        need(image.color[plane].size()==std::size_t(side)*side*stride,"all original native material bytes are exported as bounded numeric channels");stream<<"{\"format\":\""<<format<<"\",\"pixels\":[";
        for(std::size_t at=0;at<std::size_t(side)*side;++at){if(at)stream<<',';stream<<'[';for(unsigned c=0;c<4;++c){if(c)stream<<',';std::uint16_t value=0;
                if(stride==8)std::memcpy(&value,image.color[plane].data()+at*8+c*2,2);else value=image.color[plane][at*4+c];stream<<value;}stream<<']';}stream<<"]}";}
    need(image.depth.size()==std::size_t(side)*side*4,"every original native depth pixel is exported");stream<<"],\"depth\":{\"format\":\""<<(image.atlas?"DXGI_FORMAT_D24_UNORM_S8_UINT":"DXGI_FORMAT_D32_FLOAT")<<"\",\"pixels\":[";
    for(std::size_t at=0;at<std::size_t(side)*side;++at){if(at)stream<<',';std::uint32_t value=0;std::memcpy(&value,image.depth.data()+at*4,4);if(image.atlas)value&=0xffffffu;stream<<value;}stream<<"]}}\n";stream.close();
}
static NativeImpostorAtlasImage produce(pf::GPU& gpu,ImpostorGenerationSource input,unsigned profile)
{
    NativeImpostorCache cache;const ImpostorCacheReuseStamp stamp{1,1,input.identity.generation};const auto id=input.identity;
    need(cache.create(gpu.device.Get(),gpu.queue.Get(),backendEpoch)==S_OK&&cache.invalidate(id.avatar,id.resource,stamp)==S_OK,"real native cache owns the source lineage before creating an atlas");
    pf::Gate held(gpu.device.Get(),gpu.queue.Get());std::string diagnostic;const auto hr=cache.request(input,stamp,nullptr,nullptr,&diagnostic);
    if(FAILED(hr))std::cerr<<"SceneProbes cache "<<diagnostic<<std::endl;NativeImpostorAtlasImage result;
    const bool pending=hr==S_OK&&cache.pendingSource(id,stamp)&&cache.acquire(id.avatar,id.resource,stamp,result)==S_FALSE&&!result.valid()&&cache.stats().pendingProbeBytes>0;input={};held.release();
    need(pending,"actual held producer fence prevents speculative cache publication while caller source inputs expire");
    CloudCommandContext drain;need(SUCCEEDED(drain.create(gpu.device.Get(),gpu.queue.Get()))&&SUCCEEDED(drain.begin())&&SUCCEEDED(drain.submit())&&SUCCEEDED(drain.wait(30000)),"actual native queue retires the complete source atlas transaction");
    std::size_t published=0,discarded=0;need(cache.poll(&published,&discarded)==S_OK&&published==1&&!discarded&&cache.acquire(id.avatar,id.resource,stamp,result)==S_OK&&result.valid(),"only authoritative source retirement publishes one complete native cached image");
    need(cache.stats().pendingProbeBytes==0,"authoritative atlas retirement releases the transient completed probe reservation");
    auto stale=stamp;++stale.lighting;NativeImpostorAtlasImage absent;need(cache.acquire(id.avatar,id.resource,stale,absent)==S_FALSE&&!absent.valid(),"a changed probe lighting stamp cannot reuse an atlas stamped for another completed bank");
    need(result.nativeDefaultProbePostPasses()==2&&(!profile||result.nativeDefaultProbeMaterialPipelineCount()==4),"both physical source traversals consumed the completed bank through their canonical receiver pipelines");
    const auto* retired=result.retiredSourcePacket();need(retired&&result.retiredSourceWitness().matches(*retired),"final native atlas retains its exact retired source provenance");
    for(unsigned sweep=0;sweep<2;++sweep)need((profile?retired->materialSource.alphaPost[sweep].litInputs.nativeInputs:retired->avatarPost[sweep].nativeInputs).empty(),"transient completed probe capabilities are released after authoritative atlas retirement");
    need(cache.close()==S_OK&&result.valid(),"copied immutable image lease survives destruction of its original cache");return result;
}
static Image observe(pf::GPU& gpu,const NativeImpostorAtlasImage& image)
{
    struct Work{CloudCommandContext commands;NativeImpostorAtlasImage lease;std::array<local::Read,4> colors;local::Read depth;};auto work=std::make_unique<Work>();work->lease=image;
    need(image.valid()&&SUCCEEDED(work->commands.create(gpu.device.Get(),gpu.queue.Get()))&&SUCCEEDED(work->commands.begin()),"retired atlas readback holds the complete native lease");
    for(unsigned plane=0;plane<image.materialPlaneCount();++plane)work->colors[plane].record(gpu.device.Get(),work->commands.list(),image.color(plane),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    work->depth.record(gpu.device.Get(),work->commands.list(),image.depth(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    const auto submitted=work->commands.submit();const auto retired=SUCCEEDED(submitted)?work->commands.wait(30000):submitted;if(FAILED(retired)&&work->commands.submitted())(void)work.release();need(SUCCEEDED(submitted)&&SUCCEEDED(retired),"all original atlas bytes are read only after the actual consumer fence");
    Image result;result.atlas=true;result.planes=image.materialPlaneCount();for(unsigned plane=0;plane<result.planes;++plane)result.color[plane]=work->colors[plane].read();result.depth=work->depth.read();return result;
}
static Image terminal(pf::GPU& gpu,const NativeImpostorAtlasImage& image,bool depth,bool held=false)
{
    struct Work{NativeImpostorBillboardFrame owner;std::array<local::Read,4> colors;local::Read depth;};auto work=std::make_unique<Work>();
    ImpostorBillboardDraw draw;draw.image=image;draw.identity=image.identity();draw.state.cullEnabled=false;
    constexpr std::array<std::array<float,2>,6> uv{{{{0,0}},{{1,0}},{{1,1}},{{0,0}},{{1,1}},{{0,1}}}};
    for(unsigned at=0;at<6;++at){draw.vertices[at].uv=uv[at];if(depth){const auto p=localPosition((uv[at][0]*2-1)*3,(uv[at][1]*2-1)*3);draw.vertices[at].position={{p[0],p[1],-3}};}
        else draw.vertices[at].position={{uv[at][0]*2-1,uv[at][1]*2-1,0}};}
    draw.modelViewProjection=identity();draw.modelViewProjection[10]=0;draw.modelViewProjection[11]=.61f;
    if(depth){draw.depthCamera=camera(frameNumber+1);draw.modelViewProjection=impostorDepthMultiply(projection(),sourceView());}
    ImpostorBillboardFrame frame;frame.frame=frameNumber+1;frame.backend=backendEpoch;frame.width=frame.height=side;frame.draws.push_back(draw);
    TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=true;config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;std::string diagnostic;
    auto hr=work->owner.create(gpu.device.Get(),gpu.queue.Get(),config,frame,&diagnostic);if(FAILED(hr))std::cerr<<"SceneProbes terminal "<<diagnostic<<std::endl;
    need(SUCCEEDED(hr)&&SUCCEEDED(work->owner.record()),"actual planar or depth main-view consumer draws the retained native atlas");
    for(unsigned plane=0;plane<4;++plane)work->colors[plane].record(gpu.device.Get(),work->owner.readbackCommands(),work->owner.output(plane),D3D12_RESOURCE_STATE_COPY_SOURCE);
    work->depth.record(gpu.device.Get(),work->owner.readbackCommands(),work->owner.depthOutput(),D3D12_RESOURCE_STATE_COPY_SOURCE);
    std::unique_ptr<pf::Gate> gate;if(held)gate=std::make_unique<pf::Gate>(gpu.device.Get(),gpu.queue.Get());frame={};draw={};const auto submitted=work->owner.submit();const bool wasHeld=!gate||(SUCCEEDED(submitted)&&work->owner.ready()==E_PENDING);
    if(gate){gate->release();gate.reset();}const auto retired=SUCCEEDED(submitted)?work->owner.wait(30000):submitted;if(FAILED(retired))(void)work.release();need(SUCCEEDED(submitted)&&SUCCEEDED(retired)&&wasHeld,"held terminal keeps its actual cache lease and native resources through authoritative retirement");
    Image result;result.planes=4;for(unsigned plane=0;plane<4;++plane)result.color[plane]=work->colors[plane].read();result.depth=work->depth.read();return result;
}
static unsigned rejections(pf::GPU& gpu,const boot::Rows& rows,const NativeProbeOrdinaryResolution& resolution,const ReflectionProbeNativeSourceBootstrap& neutral)
{
    unsigned controls=0;const auto id=sourceIdentity(0,0);const auto gl=projectionGL();ImpostorModernSourceNativeInputs carrier;
    need(makeImpostorCompletedProbeInputs(gpu.device.Get(),gpu.queue.Get(),resolution,id,sourceEpoch,carrier,&gl)&&carrier.sourceCameraMatches(camera()),"one sealed completed bank matches the actual offscreen source camera");
    for(unsigned field=0;field<13;++field)
    {
        auto bad=resolution;auto key=id;Id epoch=sourceEpoch;const Matrix* projectionPointer=&gl;auto alternate=gl;
        if(field==0)bad.elements[0].sourceBootstrap=neutral;if(field==1)bad.elements.pop_back();if(field==2)bad.selection.rows[1].propertyRevision++;
        if(field==3)bad.selection.rows[1].slotRevision++;if(field==4)bad.selection.managerEpoch++;if(field==5)bad.selection.frame++;
        if(field==6)key.avatar=0;if(field==7)epoch=0;if(field==8)projectionPointer=nullptr;
        if(field==9){alternate=identity();projectionPointer=&alternate;}
        if(field==10)bad.elements[1].publication.witness={};
        if(field==11){auto witness=std::make_shared<ReflectionProbePublishedGeneration>(*bad.elements[1].publication.witness);witness->completedFence=0;bad.elements[1].publication.witness=witness;}
        if(field==12){auto influences=bad.selection.spatial.volume().influences();influences[0].parameters[1]=.5f;WaterProbeVolumeSnapshot volume;
            need(volume.capture(frameNumber,bad.selection.revision,191099,258,influences,bad.selection.spatial.volume().buckets())==WaterProbeVolumeCheck::Ready,"feedback half-radiance metadata is independently representable");
            need(bad.selection.spatial.capture(frameNumber,bad.selection.revision,3,std::move(volume),bad.selection.spatial.environmentTransform())==SpatialProbeCheck::Ready,"source-feedback metadata remains a separate typed raw selector");}
        ImpostorModernSourceNativeInputs rejected;need(!makeImpostorCompletedProbeInputs(gpu.device.Get(),gpu.queue.Get(),bad,key,epoch,rejected,projectionPointer)&&rejected.empty(),"completed SceneProbes carrier rejects bootstrap, partial/stale/scope/projection and source-feedback inputs without GPU allocation");++controls;
    }
    for(unsigned profile=0;profile<2;++profile)
    {
        const auto original=packet(profile,0,&resolution,gpu.device.Get(),gpu.queue.Get());
        for(unsigned field=0;field<8;++field){auto bad=original;auto& first=profile?bad.materialSource.alphaPost[0].litInputs.nativeInputs:bad.avatarPost[0].nativeInputs;
            auto& second=profile?bad.materialSource.alphaPost[1].litInputs.nativeInputs:bad.avatarPost[1].nativeInputs;
            if(field==0)bad.identity.avatar++;if(field==1)bad.identity.generation++;if(field==2)second={};
            if(field==3){ImpostorModernSourceNativeInputs separatelySealed;need(makeImpostorCompletedProbeInputs(gpu.device.Get(),gpu.queue.Get(),resolution,bad.identity,sourceEpoch,separatelySealed,&gl),"separately sealed exact publications form a distinct valid source capability");second=separatelySealed;}
            if(field==4){if(profile)bad.materialSource.depthCamera.view=identity();else bad.depthCamera.view=identity();}
            if(field==5){if(profile)bad.materialSource.alphaPost[0].litInputs.modernPbr.inverseProjection=identity();else bad.avatarPost[0].pbr.inverseProjection=identity();}
            if(field==6){if(profile)bad.materialSource.alphaPost[0].litInputs.modernPbr.environmentTransform={{1,0,0,0,1,0,0,0,1}};else bad.avatarPost[0].pbr.environmentTransform={{1,0,0,0,1,0,0,0,1}};}
            if(field==7){if(profile)bad.materialSource.alphaPost[1].pbrView.matrices[0].skin.joints.resize(2);else bad.avatarPost[1].avatar={};}
            NativeImpostorAtlas rejected;need(!bad.valid()&&rejected.create(gpu.device.Get(),gpu.queue.Get(),bad)==E_INVALIDARG&&!rejected.image().valid(),"atlas rejects wrong lineage, mixed seal, missing traversal, main-camera substitution and incomplete source payload atomically");++controls;(void)first;}
        auto otherEpoch=sourceEpoch+1;need(!(profile?original.materialSource.alphaPost[0].litInputs.nativeInputs:original.avatarPost[0].nativeInputs).sourceScopeMatches(original.identity,otherEpoch),"collector source epoch is part of the sealed completed source capability");++controls;
    }
    auto mainCamera=camera();mainCamera.view=identity();need(!carrier.sourceCameraMatches(mainCamera)&&!carrier.sourceScopeMatches(sourceIdentity(0,1),sourceEpoch),"main camera or another atlas generation cannot borrow an offscreen source capability");++controls;
    {auto input=packet(0,0,&resolution,gpu.device.Get(),gpu.queue.Get());NativeImpostorCache bounded;ImpostorCacheBudget budget;budget.maxPendingProbeBytes=1;const ImpostorCacheReuseStamp stamp{1,1,1};
        need(bounded.create(gpu.device.Get(),gpu.queue.Get(),backendEpoch,budget)==S_OK&&bounded.request(input,stamp)==E_OUTOFMEMORY&&bounded.stats().pendingProducers==0&&bounded.stats().pendingProbeBytes==0&&bounded.close()==S_OK,
            "one-byte transient probe quota rejects a genuine mixed source before producer submission or reservation leakage");++controls;}
    (void)rows;return controls;
}
using CaseImages=std::array<Image,3>;
static CaseImages captureCase(pf::GPU& gpu,const std::filesystem::path& output,unsigned profile,unsigned ordinal,const NativeImpostorAtlasImage& image,bool held=false)
{
    CaseImages result{{observe(gpu,image),terminal(gpu,image,false,held),terminal(gpu,image,true,held)}};
    for(unsigned stage=0;stage<3;++stage)writeImage(output,profile,ordinal,stage==0?"atlas":stage==1?"planar":"depth",result[stage]);return result;
}
static void gpu(const std::filesystem::path& output)
{
    need(!std::filesystem::exists(output)&&std::filesystem::create_directories(output),"create-only completed native impostor evidence");pf::GPU gpu;boot::Rows rows;prior::Trace trace;
    auto registry=std::make_shared<NativeProbePublicationRegistry>();need(registry->reset(gpu.device.Get(),gpu.queue.Get(),900,901,1)==NativeProbeRegistryCheck::Ready,"impostor campaign begins with an actual empty native publication registry");
    boot::BootstrapOwner birth(new ReflectionProbeSourceBootstrapProducer);const auto neutral=boot::makeBootstrap(gpu,*birth,rows,true,registry.get());
    auto def=prior::makeDefault(gpu,rows,50,registry,trace);auto a=prior::makeLocal(gpu,rows,false,30,registry,trace),b=prior::makeLocal(gpu,rows,true,31,registry,trace);
    NativeLocalProbeSchedule schedule;need(schedule.retainDefault(rows.global)&&schedule.retain(rows.a)&&schedule.retain(rows.b),"actual default/local scheduler drives both genuine completed source generations");
    // A real authored sky/scene update makes the subsequent completed local
    // feedback survive the canonical R8 atlas, rather than only HDR precision.
    const auto defaultCycle=[&](unsigned generation){return prior::drive(*def,"default",generation,schedule,neutral,trace,[&](unsigned phase,unsigned face){return prior::capture(rows,def->producer().policy().identity(),generation,phase,face,0,generation==2);});};
    const auto localCycle=[&](bool other,unsigned generation){auto& owner=other?*b:*a;return prior::drive(owner,"local",generation,schedule,neutral,trace,[&](unsigned phase,unsigned face){return prior::localCapture(rows,other,generation,phase,face);});};
    std::array<ReflectionProbeNativeGeneration,3> first{{defaultCycle(1),localCycle(false,1),localCycle(true,1)}};
    for(unsigned index=0;index<3;++index)(void)prior::readSet(gpu,first[index].radiance,first[index].irradiance,output,index);
    auto firstResolution=resolve(gpu,rows,first);const auto controls=rejections(gpu,rows,firstResolution,neutral);
    std::array<std::array<CaseImages,7>,2> images;std::array<NativeImpostorAtlasImage,2> retained;
    for(unsigned profile=0;profile<2;++profile){retained[profile]=produce(gpu,packet(profile,0,&firstResolution,gpu.device.Get(),gpu.queue.Get()),profile);images[profile][0]=captureCase(gpu,output,profile,0,retained[profile]);}
    std::array<ReflectionProbeNativeGeneration,3> second{{defaultCycle(2),localCycle(false,2),localCycle(true,2)}};
    for(unsigned index=0;index<3;++index)(void)prior::readSet(gpu,second[index].radiance,second[index].irradiance,output,3+index);
    const auto run=[&](unsigned ordinal,const std::array<ReflectionProbeNativeGeneration,3>& publications,bool outside=false,bool clipped=false){const auto resolution=resolve(gpu,rows,publications,outside);
        for(unsigned profile=0;profile<2;++profile){const auto image=produce(gpu,packet(profile,ordinal,&resolution,gpu.device.Get(),gpu.queue.Get(),clipped),profile);images[profile][ordinal]=captureCase(gpu,output,profile,ordinal,image);}};
    run(1,second);run(2,{{first[0],second[1],second[2]}});run(3,{{second[0],first[1],first[2]}});run(4,second,true);run(6,second,false,true);
    firstResolution={};first={};second={};trace.defaults.clear();trace.locals.clear();def.reset();a.reset();b.reset();birth.reset();registry.reset();
    for(unsigned profile=0;profile<2;++profile){images[profile][5]=captureCase(gpu,output,profile,5,retained[profile],true);need(images[profile][0]==images[profile][5],"all original cached and terminal bits survive source producer, registry and cache destruction");
        for(unsigned stage=0;stage<3;++stage){for(unsigned region=0;region<(profile?4u:2u);++region)need(changed(images[profile][0][stage],images[profile][1][stage],static_cast<int>(region),profile)&&
                    changed(images[profile][1][stage],images[profile][2][stage],static_cast<int>(region),profile)&&changed(images[profile][1][stage],images[profile][3][stage],static_cast<int>(region),profile)&&
                    changed(images[profile][1][stage],images[profile][4][stage],static_cast<int>(region),profile),"every source material region and both main consumer paths visibly use default and finite local completed probes");
            need(changed(images[profile][1][stage],images[profile][6][stage]),"moving only the second actual physical traversal outside the source camera removes a visible native contribution");}
    }
    transport_entry_test::requireCleanDebugQueue(gpu);
    std::ofstream report(output/"report.json");report<<"{\"schema\":\"firedodo-native-probe-impostor-scene-probes-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,\"sourceImageSets\":6,\"profiles\":2,\"casesPerProfile\":7,\"stagesPerCase\":3,\"width\":32,\"height\":32,\"completedSourceCycles\":6,\"secondDefaultSceneEdited\":true,\"localIrradianceScale\":32,\"localFade\":0.125,\"defaultSourceDomain\":\"DefaultEnvironment\",\"localSourceDomain\":\"BoundedEnvironmentGeometry\",\"probeLevel\":3,\"nativeAnalyticSeedProducers\":0,\"GLProbeImageUploads\":0,\"CPUProbeImageBanks\":0,\"actualNativeCache\":true,\"actualPhysicalTraversals\":2,\"nonidentitySourceView\":true,\"nonidentityEnvironment\":true,\"sourceCapabilitiesReleasedAfterFence\":true,\"retainedOriginalBitsIdentical\":true,\"heldProducerFences\":12,\"heldConsumerFences\":4,\"negativeAdmissionControls\":"<<controls<<",\"strictDebugClean\":true,\"fullSceneComplete\":false,\"nativeReplayReady\":false,\"GLParityClaimed\":false}\n";report.close();need(bool(report),"impostor scene-probe receipt commits only after all native image and debug checks");
    std::cout<<"PASS completed SceneProbes impostor GPU="<<checks<<std::endl;
}
}
int main(int argc,char** argv)
{
    try{const bool cpuOnly=argc==2&&!std::strcmp(argv[1],"--cpu-only"),hardware=argc==3&&!std::strcmp(argv[1],"--output");
        ::require(cpuOnly||hardware,"usage: --cpu-only | --output <new-directory>");impostor_scene_probes_test::cpu();if(hardware)impostor_scene_probes_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));return 0;}
    catch(const std::exception& error){std::cerr<<"completed SceneProbes impostor: "<<error.what()<<std::endl;return 1;}
}
