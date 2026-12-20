// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// One real AvatarRenderer, changing raster mode, extent and original CPU inputs.
// GL reference pixels are observations only and never enter the native producer.
#define FIREDODO_IMPOSTOR_ORIENTATION_GPU_NO_MAIN 1
#include "firedodo_impostor_orientation_gpu_test.cpp"
#undef FIREDODO_IMPOSTOR_ORIENTATION_GPU_NO_MAIN
#include <functional>
#include <set>

namespace orientation_reuse_test
{
namespace common=orientation_test;
namespace material=material_replay;
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test;
namespace base=impostor_test;
namespace json=boost::json;
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
struct Plan { const char* name; unsigned width,height,mode,content,builds,targets; };
static constexpr std::array<Plan,16> plan{{
    {"mirror-start",256,256,3,0,1,1},{"snap-central",128,256,1,0,2,2},
    {"mirror-return",256,256,3,0,3,3},{"mirror-repeat",256,256,3,0,3,3},
    {"mirror-grow",256,512,3,0,4,4},{"mirror-texture",256,512,3,1,5,4},
    {"mirror-uv",256,512,3,2,6,4},{"mirror-alpha",256,512,3,3,7,4},
    {"mirror-geometry",256,512,3,4,8,4},{"mirror-shrink",128,256,3,4,9,5},
    {"baseline-unsafe",128,256,0,4,9,5},{"mirror-restore",128,256,3,4,9,5},
    {"snap-central",256,128,1,4,10,6},{"mirror-return",128,256,3,4,11,7},
    {"mirror-wide",256,128,3,4,12,8},{"mirror-final-repeat",256,128,3,4,12,8}
}};
struct Input {
    ImpostorGenerationSource source;
    ImpostorVertexWitness vertex;
    ImpostorMaterialWitness material;
    std::vector<std::uint8_t> vertexBytes,materialBytes;
};
static unsigned checks=0;
static void require(bool value,const std::string& text) { material::demand(value,text); }
static void check(bool value,const char* text) { ++checks; require(value,text); }
static Input input(unsigned index)
{
    require(index<plan.size(),"bounded original sequential frame plan"); const auto& frame=plan[index];
    auto body=base::flatBody(frame.content<4?.375f:.625f,false);
    body.state.scope=AvatarDrawScope::ImpostorGeneration; body.state.minimumAlpha=frame.content<3?0.f:.5f;
    body.state.cullEnabled=false; body.indices={{0,1,2,2,1,3}};
    const float top=frame.mode==1?.5f:1.f-1.f/static_cast<float>(frame.height);
    const std::array<std::array<float,2>,4> xy{{{{-.5f,-.5f}},{{.5f,-.5f}},{{-.5f,top}},{{.5f,top}}}};
    for(unsigned at=0;at<4;++at) {
        auto& v=body.vertices[at]; v.position={{xy[at][0],xy[at][1],0}}; v.normal={{0,0,1}};
        v.weight=0; v.clothing={{0,0,0,0}};
        v.uv={{.1731f+.6f*float(at%2),.2137f+.6f*float(at/2)}};
        if(frame.content>=2) { v.uv[0]+=.17f; v.uv[1]-=.13f; }
    }
    if(frame.content>=4) { body.vertices[1].position[0]-=.1875f; body.vertices[2].position[0]+=.125f; }
    helpers::metadata(body.pose); if(frame.mode==0) body.pose.sourceRasterSubpixelBits=0;
    SkyTextureSnapshot texture; texture.resource=66001; texture.revision=frame.content<1?1:frame.content<3?2:3;
    texture.format=SkyTextureFormat::LinearRGBA8; texture.filter=SkyTextureFilter::Point;
    texture.u=SkyTextureWrap::Mirror; texture.v=SkyTextureWrap::Repeat; texture.lastMip=0;
    SkyTextureMip mip; mip.width=mip.height=2;
    const std::array<std::uint8_t,16> original{{32,96,192,255,224,64,48,255,64,208,112,255,176,144,48,255}};
    const std::array<std::uint8_t,16> changed{{192,32,96,255,48,224,64,255,112,64,208,255,48,176,144,255}};
    const auto& pixels=frame.content?changed:original; mip.bytes.assign(pixels.begin(),pixels.end());
    if(frame.content>=3) { mip.bytes[3]=0; mip.bytes[15]=0; }
    texture.mips.push_back(std::move(mip)); body.image=std::move(texture);
    Input result; result.source=base::source({body},index+1,frame.width,frame.height);
    const auto draw=body.draw(); AvatarSnapshot owned;
    require(owned.capture({10700+index,1,99120,1},&draw,1)==GrassCheck::Ready,"each source owns original indexed geometry with fixed resource IDs and new source frame");
    result.source.avatar=std::move(owned);
    require(result.source.valid(),"complete one-body source census and exact native formats remain admitted");
    const auto selected=selectImpostorAvatarSourceRaster(result.source.avatar,result.source.view);
    require(static_cast<unsigned>(selected.mode)==frame.mode,"authored source independently selects planned current raster mode");
    std::array<float,16> rawProjection{}; const auto& pose=result.source.view.matrices[0];
    for(unsigned row=0;row<4;++row) for(unsigned lane=0;lane<4;++lane)
        rawProjection[lane*4+row]=row==2?pose.sourceProjectionGLZ[lane]:pose.modelViewProjection[row*4+lane];
    std::string diagnostic;
    require(encodeImpostorVertexWitness(result.source,{rawProjection},result.vertexBytes,&diagnostic,4),"explicit original v4 source input: "+diagnostic);
    require(decodeImpostorVertexWitness(result.vertexBytes,result.vertex,&diagnostic),"independent v4 input decode: "+diagnostic);
    require(encodeImpostorMaterialWitness(result.source,result.vertexBytes,{{1,1}},result.materialBytes,&diagnostic),"complete original RGBA8 materials: "+diagnostic);
    require(decodeImpostorMaterialWitness(result.materialBytes,result.vertexBytes,result.material,&diagnostic),"independent bound material decode: "+diagnostic);
    return result;
}
static json::array dimensions(AvatarRenderer& owner)
{
    json::array result;
    for(unsigned plane=0;plane<4;++plane) {
        auto* resource=plane<3?owner.output(plane):owner.depthOutput();
        if(!resource) { result.push_back(nullptr); continue; }
        const auto desc=resource->GetDesc(); result.push_back(json::object{{"width",desc.Width},{"height",desc.Height},
            {"format",static_cast<unsigned>(desc.Format)},{"resourceId",vertex::hex(reinterpret_cast<std::uintptr_t>(resource))}});
    }
    return result;
}
static json::object state(AvatarRenderer& owner)
{
    auto* fence=owner.completionFence(); return {{"resourceBuilds",owner.resourceBuilds()},{"targetGenerations",owner.targetGenerations()},
        {"recordingValue",owner.recordingValue()},{"completionValue",owner.completionValue()},
        {"completedValue",fence?fence->GetCompletedValue():0},{"orientationInputsHeld",owner.orientationInputsHeld()},
        {"mode",static_cast<unsigned>(owner.sourceRasterMode())},{"orientationNormalized",owner.orientationNormalized()},
        {"poisoned",owner.poisoned()},{"samplingPolicy",impostorSourceSamplingPolicyName(owner.samplingPolicy())},
        {"outputs",dimensions(owner)},{"depthFormat",static_cast<unsigned>(owner.depthFormat())}};
}
static void cpu()
{
    for(unsigned at=0;at<plan.size();++at) {
        const auto current=input(at); const auto& frame=plan[at];
        check(current.source.valid()&&current.vertex.formatVersion==4&&current.vertex.nativeRasterPolicy==frame.mode,"one complete source matches its planned versioned policy");
        check(current.source.avatar.draws().size()==1&&current.source.avatar.vertices().size()==4&&current.source.avatar.indices().size()==6,
            "all source frames retain real complete bounded indexed topology");
        check(current.vertex.snapshotIdentity.frame==10700+at&&current.vertex.identity.generation==at+1,"source frame and generation advance independently from fixed resource identity");
        check(current.material.textures.size()==1&&current.material.textures[0].resource==66001&&current.material.textures[0].format==SkyTextureFormat::LinearRGBA8,
            "actual baked texture remains RGBA8 and keeps its original resource ID through mutations");
        const auto expected=frame.mode==1?packImpostorAvatarRasterViewport(frame.width,frame.height):0u;
        check(current.vertex.nativeRasterViewport==expected,"only eligible central source requests positive packed viewport");
        if(at==3||at==15) {
            const auto previous=input(at-1);
            check(sameAvatarContent(previous.source.avatar,current.source.avatar),"repeat changes only source identity; all mutable content is identical");
        }
        if(at>=5&&at<=8) {
            const auto previous=input(at-1);
            check(!sameAvatarContent(previous.source.avatar,current.source.avatar),"texture UV alpha and geometry changes are actual owned content mutations");
        }
    }
    std::cout<<"PASS: orientation reuse CPU="<<checks<<" frames=16 devices=0 GLContexts=0\n";
}
struct RetirementGuard {
    AvatarRenderer& owner; impostor_two_attachment_test::QueueGate* gate=nullptr; bool active=false;
    ~RetirementGuard() {
        if(!active) return;
        if(gate&&!gate->released) { (void)gate->fence->Signal(1); gate->released=true; }
        if(FAILED(owner.wait(30000))) { std::cerr<<"FAIL: uncertain reuse producer retirement; retaining every owner by process termination\n"<<std::flush; ExitProcess(2); }
    }
};
static std::uint64_t differentPixels(const material::Image& a,const material::Image& b)
{
    material::finite(a); material::finite(b); require(a.width==b.width&&a.height==b.height,"temporal mutation compares same original extents");
    std::uint64_t changed=0;
    for(std::size_t at=0;at<a.depth.size();++at) {
        bool any=vertex::bits(a.depth[at])!=vertex::bits(b.depth[at]);
        for(unsigned plane=0;plane<3;++plane) for(unsigned lane=0;lane<4;++lane)
            any|=vertex::bits(a.colors[plane][at][lane])!=vertex::bits(b.colors[plane][at][lane]);
        changed+=any;
    }
    return changed;
}
struct Retained {
    std::array<Com<ID3D12Resource>,4> resources;
    material::Image before;
};
static json::object retained(raster::Files& files,raster::NativeRaster& native,const Retained& input)
{
    CloudCommandContext commands; material::status(commands.create(native.device.Get(),native.queue.Get()),"retained COM observation commands");
    material::status(commands.begin(),"retained allocation observation starts only after replacing generation retires");
    helpers::Reads reads; reads.record(native.device.Get(),commands.list(),{{input.resources[0].Get(),input.resources[1].Get(),input.resources[2].Get()}},
        input.resources[3].Get(),input.before.width,input.before.height,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    const auto submitted=commands.submit(); if(FAILED(submitted)||FAILED(commands.wait(30000))) ExitProcess(2);
    const auto after=reads.read(); const bool identical=helpers::identical(input.before,after);
    const json::object result{{"schema","firedodo-impostor-orientation-reuse-retained-v1"},{"capturedAtFrame",0},{"observedAfterFrame",4},
        {"immutableLeaseClaim",false},{"scope","retained COM allocation observation after resize; AvatarRenderer outputs remain borrowed"},
        {"beforeImage",material::save(files,"before",input.before)},{"afterImage",material::save(files,"after",after)},{"bitwiseIdentical",identical}};
    const auto text=json::serialize(result); files.write("report.json",text.data(),text.size()); files.complete=true;
    require(identical,"replaced source allocation remains bitwise stable while an explicit COM observation retains it"); return result;
}
static void gpu(const std::filesystem::path& output)
{
    raster::Files files(output); vertex::GLContext context; vertex::GLReplay identity;
    vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(helpers::observeGL,nullptr);
    glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    base::Oracle stock; material::GLMaterial oracle(stock); raster::NativeRaster native(identity.luid);
    helpers::retainedDebug=native.info; material::status(native.info->SetMessageCountLimit(100000),"retain every reuse diagnostic");
    std::vector<Input> inputs; for(unsigned at=0;at<plan.size();++at) inputs.push_back(input(at));
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=false; config.colorFormat=DXGI_FORMAT_R8G8B8A8_UNORM;
    AvatarRenderer owner; std::string diagnostic;
    material::status(owner.create(native.device.Get(),native.queue.Get(),config,inputs[0].source.avatar,&diagnostic,DXGI_FORMAT_D24_UNORM_S8_UINT),
        diagnostic.empty()?"one actual reusable native AvatarRenderer":diagnostic.c_str());
    const auto producer=vertex::hex(reinterpret_cast<std::uintptr_t>(&owner));
    const auto fenceId=vertex::hex(reinterpret_cast<std::uintptr_t>(owner.completionFence()));
    json::array frames; unsigned failures=0,glFailures=0; material::Image previousGL,previousNative; Retained old; json::object retainedProof;
    for(unsigned at=0;at<plan.size();++at) {
        const auto& desired=plan[at]; const auto& current=inputs[at];
        const std::string name=(at<10?"0":"")+std::to_string(at)+"-"+desired.name;
        raster::Files frameFiles(output/name); std::vector<float> glDepth;
        auto reference=oracle.run(current.vertex,current.material,false,&glDepth); reference.depth=std::move(glDepth);
        const auto before=state(owner);
        material::status(owner.record(current.source.avatar,current.source.view),"same actual owner accepts next source after authoritative prior retirement");
        require(owner.sourceRasterMode()==static_cast<ImpostorAvatarRasterMode>(desired.mode)&&owner.orientationNormalized()==(desired.mode==3),"actual reusable producer switches raster/output orientation with current source");
        require(owner.orientationInputsHeld()==(desired.mode==3),"only recorded mirrored source retains normalizer input descriptors");
        require(owner.resourceBuilds()==desired.builds&&owner.targetGenerations()==desired.targets,"actual resources rebuild only for original content and raw target extent changes");
        require(owner.recordingValue()==at+1&&owner.completionValue()==at,"one shared producer advances authoritative same-owner recording values");
        for(unsigned plane=0;plane<4;++plane) {
            auto* resource=plane<3?owner.output(plane):owner.depthOutput(); require(resource!=nullptr,"every current typed output is exposed after successful recording");
            const auto desc=resource->GetDesc(); require(desc.Width==desired.width&&desc.Height==desired.height,"all four current outputs belong to this exact new extent");
            if(!at) old.resources[plane]=resource;
        }
        const auto recorded=state(owner); helpers::Reads reads;
        reads.record(native.device.Get(),owner.readbackCommands(),{{owner.output(0),owner.output(1),owner.output(2)}},owner.depthOutput(),
            desired.width,desired.height,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        std::unique_ptr<impostor_two_attachment_test::QueueGate> gate;
        if(at==4||at==11) gate=std::make_unique<impostor_two_attachment_test::QueueGate>(native.device.Get(),native.queue.Get());
        RetirementGuard retirement{owner,gate.get(),false};
        const auto submitted=owner.submit(); if(FAILED(submitted)) ExitProcess(2); retirement.active=true;
        json::value pending=nullptr;
        if(gate) {
            const auto pendingBefore=state(owner); const auto ready=owner.ready();
            const auto rejected=owner.record(inputs[at+1].source.avatar,inputs[at+1].source.view); const auto pendingAfter=state(owner);
            const bool unchanged=json::serialize(pendingBefore)==json::serialize(pendingAfter);
            pending=json::object{{"retryFrame",at+1},{"readyHRESULT",static_cast<std::int64_t>(ready)},
                {"recordHRESULT",static_cast<std::int64_t>(rejected)},{"stateBefore",pendingBefore},{"stateAfter",pendingAfter},{"unchanged",unchanged}};
            require(ready==E_PENDING&&rejected==E_PENDING&&unchanged&&owner.orientationInputsHeld(),"held true GPU fence rejects source replacement without mutating any producer state");
            gate->release();
        }
        const auto retired=owner.wait(30000); if(FAILED(retired)) ExitProcess(2); retirement.active=false;
        const auto actual=reads.read(); material::finite(actual);
        require(!owner.orientationInputsHeld(),"retired normalization releases source inputs");
        require(!owner.poisoned()&&owner.completionFence()->GetCompletedValue()==at+1,
            "successful retirement preserves current normalized outputs and exact producer completion");
        const auto after=state(owner); auto measured=common::pair(frameFiles,reference,actual);
        measured["schema"]="firedodo-impostor-orientation-reuse-frame-v2"; measured["index"]=at; measured["name"]=desired.name;
        measured["GLNumericalStatus"]=measured.at("numericalStatus");
        glFailures+=measured.at("GLNumericalStatus").as_string()!="pass";
        measured["contract"]=desired.mode==0?"fresh-canonical-native-bitwise":"stock-gl-all-pixel-bounds";
        if(desired.mode==0) {
            // Unknown precision explicitly disables optional raster repair.
            // Its compatibility promise is the unmodified native baseline,
            // whose original GL edge-ownership difference stays observable.
            // This is a separate fresh producer, never another subject reuse.
            const auto baseline=common::avatar(native.device.Get(),native.queue.Get(),current.source.avatar,current.source.view);
            const bool identical=helpers::identical(actual,baseline);
            measured["freshBaselineImage"]=material::save(frameFiles,"fresh-baseline",baseline);
            measured["baselineComparison"]=material::compare(baseline,actual);
            measured["bitwiseBaselineIdentical"]=identical;
            measured["freshBaselineMode"]=0;
            measured["numericalStatus"]=identical?"pass":"fail";
        }
        measured["width"]=desired.width; measured["height"]=desired.height; measured["content"]=desired.content;
        measured["expectedMode"]=desired.mode; measured["mode"]=static_cast<unsigned>(owner.sourceRasterMode());
        measured["flag"]=selectImpostorAvatarSourceRaster(current.source.avatar,current.source.view).constantFlag();
        measured["sourceGeneration"]=at+1; measured["producerObjectId"]=producer; measured["producerFenceId"]=fenceId;
        measured["producerConfig"]="ViewerHDR-RGBA8-spec8-normal16-D24";
        measured["inputVertex"]=common::raw(frameFiles,"source-vertex-inputs.bin",current.vertexBytes.data(),current.vertexBytes.size());
        measured["inputMaterial"]=common::raw(frameFiles,"source-material-inputs.bin",current.materialBytes.data(),current.materialBytes.size());
        measured["before"]=before; measured["recorded"]=recorded; measured["after"]=after; measured["pending"]=std::move(pending);
        measured["retryAfterRetirement"]=at==5||at==12;
        json::value difference=nullptr;
        if((at>=5&&at<=8)||at==3||at==15) {
            const auto glChanges=differentPixels(previousGL,reference),nativeChanges=differentPixels(previousNative,actual);
            const bool repeat=at==3||at==15;
            require(repeat?(glChanges==0&&nativeChanges==0):(glChanges>0&&nativeChanges>0),"actual mutated content changes measured pixels and identity-only repeats stay bitwise equal");
            difference=json::object{{"GLChangedPixels",glChanges},{"nativeChangedPixels",nativeChanges},{"requirePositive",!repeat},
                {"requireBitwiseRepeat",repeat},{"bitwiseGL",glChanges==0},{"bitwiseNative",nativeChanges==0}};
        }
        measured["previousFrameDifference"]=std::move(difference); failures+=measured.at("numericalStatus").as_string()!="pass";
        const auto text=json::serialize(measured); frameFiles.write("report.json",text.data(),text.size()); frameFiles.complete=true;
        const auto bytes=vertex::read(output/name/"report.json",2u*1024u*1024u);
        frames.push_back(json::object{{"index",at},{"name",desired.name},{"report",material::proof(name+"/report.json",bytes)}});
        if(!at) old.before=actual;
        if(at==4) { raster::Files observedFiles(output/"retained"); (void)retained(observedFiles,native,old);
            const auto proofBytes=vertex::read(output/"retained/report.json",2u*1024u*1024u);
            retainedProof=material::proof("retained/report.json",proofBytes); }
        previousGL=std::move(reference); previousNative=actual;
        std::cout<<"MEASURE reuse "<<at<<" mode="<<desired.mode<<" extent="<<desired.width<<"x"<<desired.height<<" builds="<<owner.resourceBuilds()<<" targets="<<owner.targetGenerations()<<'\n';
    }
    const auto messages=helpers::debugMessages(); json::array errors;
    for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR) break; errors.push_back(error); if(at==63) helpers::glRetentionFailure=true; }
    json::object sourceArtifacts;
    std::set<std::filesystem::path> copied;
    std::function<void(const std::filesystem::path&)> retainSource;
    retainSource=[&](const std::filesystem::path& requested) {
        const auto path=std::filesystem::absolute(requested).lexically_normal(); if(!copied.insert(path).second) return;
        const auto relative=std::filesystem::relative(path,std::filesystem::current_path());
        require(!relative.empty()&&relative.native().find(L"..")!=0,"bounded repository-local source artifact");
        const auto bytes=vertex::read(path,4u*1024u*1024u);
        const auto name="source-"+std::to_string(copied.size())+"-"+path.filename().u8string();
        sourceArtifacts[relative.generic_u8string()]=common::raw(files,name,bytes.data(),bytes.size());
        // Hash the exact transitive quoted-local include closure as source
        // evidence. This is a content observation, never a bytecode claim.
        std::istringstream source(std::string(bytes.begin(),bytes.end())); std::string line;
        while(std::getline(source,line)) {
            const auto include=line.find("#include"); if(include==std::string::npos) continue;
            const auto first=line.find('"',include+8); if(first==std::string::npos) continue;
            const auto last=line.find('"',first+1); if(last==std::string::npos) continue;
            const auto local=path.parent_path()/std::filesystem::u8path(line.substr(first+1,last-first-1));
            if(std::filesystem::is_regular_file(local)) retainSource(local);
        }
    };
    for(const char* path:{"indra/newview/tests/firedodo_impostor_orientation_reuse_gpu_test.cpp",
        "indra/newview/tests/firedodo_impostor_orientation_gpu_test.cpp","indra/newview/tests/firedodo_impostor_edge_rule_probe.cpp",
        "indra/newview/tests/firedodo_impostor_depth_only_gpu_test.cpp","indra/newview/tests/firedodo_impostor_material_replay_test.cpp",
        "indra/newview/tests/firedodo_native_impostor_raster_gpu_test.cpp","indra/newview/tests/firedodo_native_avatar_test.cpp",
        "indra/newview/tests/firedodo_impostor_two_attachment_regression_test.h",
        "indra/newview/firedodo_native_avatar_renderer.h","indra/newview/firedodo_native_avatar_pipeline.h",
        "indra/newview/firedodo_native_avatar_resources.h","indra/newview/firedodo_native_avatar.h",
        "indra/newview/firedodo_native_impostor_raster.h","indra/newview/firedodo_native_impostor_orientation.h",
        "indra/newview/firedodo_native_impostor_sampling.h","indra/newview/firedodo_native_terrain_targets.h",
        "indra/newview/firedodo_native_cloud_commands.h","indra/newview/firedodo_impostor_vertex_witness.h",
        "indra/newview/firedodo_impostor_material_witness.h","indra/newview/firedodo_gl_shader_depth_readback.h",
        "indra/newview/app_settings/shaders/class1/avatar/avatarSkinV.glsl","indra/newview/app_settings/shaders/class1/deferred/avatarV.glsl",
        "indra/newview/app_settings/shaders/class1/deferred/diffuseNoColorV.glsl","indra/newview/app_settings/shaders/class1/deferred/globalF.glsl",
        "indra/newview/app_settings/shaders/class1/deferred/deferredUtil.glsl","indra/newview/app_settings/shaders/class1/deferred/avatarF.glsl",
        "indra/newview/app_settings/shaders/class1/deferred/diffuseAlphaMaskNoColorF.glsl"}) retainSource(path);
    const bool pass=!failures&&messages.empty()&&helpers::glCorrectnessIssues==0&&!helpers::glRetentionFailure&&errors.empty();
    const json::object report{{"schema","firedodo-impostor-orientation-reuse-gpu-v2"},{"technicalStatus",pass?"pass":"fail"},
        {"productionIntegration",true},{"liveCapture",false},{"sourceParityAccepted",false},{"fullSceneParityStatus","not-measured"},
        {"frameCount",frames.size()},{"producerCount",2},{"reusedSubjectProducerCount",1},{"additionalFreshBaselineProducers",1},
        {"pendingGateCount",2},{"numericalFailures",failures},{"GLNumericallyFailingFrames",glFailures},{"frames",std::move(frames)},
        {"retained",retainedProof},{"sourceArtifacts",std::move(sourceArtifacts)},{"originalTolerancesRetained",true},
        {"allOriginalPixelsCompared",true},{"croppedPixels",0},{"excludedPixels",0},{"GLImageImports",0},{"renderedImageInputs",0},
        {"cpuImageRestoration",false},{"samePhysicalAdapterByLuid",true},{"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},
        {"GLRenderer",identity.renderer},{"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",helpers::glMessages()},
        {"GLGetErrors",errors},{"GLCorrectnessIssues",helpers::glCorrectnessIssues},{"GLDriverPerformanceObservations",helpers::glDriverPerformance},
        {"GLNotifications",helpers::glOtherNotifications},{"GLRetentionFailure",helpers::glRetentionFailure},
        {"GLClassification","error/undefined/high/other-nonnotification-warning fail; low-or-medium performance observations retained"}};
    const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true; helpers::retainedDebug.Reset();
    require(pass,"every reused producer generation meets its explicit GL or exact canonical fallback contract with clean graphics diagnostics");
    std::cout<<"PASS: orientation reuse GPU frames=16 sameSubjectProducer=1 freshBaselineProducers=1 truePendingGates=2 preservedAllocations=1 GLNumericallyFailingFrames="<<glFailures<<'\n';
}
}
int wmain(int argc,wchar_t** argv)
{
    try {
        orientation_reuse_test::cpu(); if(argc==2&&std::wstring(argv[1])==L"--cpu-only") return 0;
        orientation_reuse_test::require(argc==3&&std::wstring(argv[1])==L"--output","usage: --cpu-only | --output <new-directory>");
        orientation_reuse_test::gpu(std::filesystem::absolute(argv[2])); return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAIL: "<<error.what()<<'\n';
        try { if(impostor_raster_gpu_test::retainedDebug) (void)impostor_raster_gpu_test::debugMessages(); } catch(...) {}
        impostor_raster_gpu_test::retainedDebug.Reset(); return 1;
    }
}
