// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace filtered_sampling_test
{
namespace faces=face_textures_test;
namespace shared=indexed_sampler_test;
namespace mask=mask_attachment_test;
namespace json=boost::json;
using namespace firedodo_native;
using mask::require;
constexpr std::array<const char*,6> profiles{{"linear-min","trilinear-min","nearest-mip-linear-min",
    "nearest-mip-linear-mag","srgb-linear","srgb-trilinear"}};
inline SkyTextureFilter filtering(unsigned profile)
{
    return profile==1||profile==5?SkyTextureFilter::Trilinear:
        profile==2||profile==3?SkyTextureFilter::NearestMipLinear:SkyTextureFilter::Linear;
}
inline SkyTextureSnapshot authoredImage(unsigned profile,unsigned slot)
{
    require(profile<profiles.size()&&slot<2,"bounded predeclared sampling profile and physical texture");
    SkyTextureSnapshot image;
    image.resource=908121+slot; image.role=SkyTextureRole::Environment;
    image.format=profile>=4?SkyTextureFormat::SRGBA8:SkyTextureFormat::LinearRGBA32F;
    image.filter=filtering(profile); image.u=SkyTextureWrap::Repeat; image.v=SkyTextureWrap::Mirror;
    image.lastMip=skyTextureUsesMips(image.filter)?2u:0u;
    for(unsigned level=0;level<=*image.lastMip;++level) {
        SkyTextureMip mip; mip.width=mip.height=16u>>level;
        for(unsigned y=0;y<mip.height;++y) for(unsigned x=0;x<mip.width;++x) {
            const std::array<unsigned,4> value{{32+(3*x+5*y+11*level+7*slot)%128,
                32+(11*x+7*y+17*level+13*slot)%128,32+(7*x+13*y+19*level+23*slot)%128,
                ((x/4+y/4+level+slot)%2)?232u:24u}};
            if(image.format==SkyTextureFormat::SRGBA8) for(auto lane:value) mip.bytes.push_back(static_cast<std::uint8_t>(lane));
            else { const std::array<float,4> pixel{{value[0]/256.f,value[1]/256.f,value[2]/256.f,value[3]/256.f}};
                const auto* bytes=reinterpret_cast<const std::uint8_t*>(pixel.data()); mip.bytes.insert(mip.bytes.end(),bytes,bytes+sizeof(pixel)); }
        }
        image.mips.push_back(std::move(mip));
    }
    image.revision=skyTextureContentRevision(image);
    require(image.validate()==SkyTextureCheck::Ready,"literal normalized mip chain is ready before any GL observation");
    return image;
}
inline mask::Case authored(bool masked,unsigned profile)
{
    auto result=faces::authored(masked,1);
    for(unsigned slot=0;slot<2;++slot) {
        result.draws[slot].mesh.image=authoredImage(profile,slot);
        for(auto& v:result.draws[slot].mesh.vertices) {
            v.uv[0]=v.uv[0]*(profile==3?.19f:2.37f)+.071f;
            v.uv[1]=v.uv[1]*(profile==3?.19f:2.37f)+.053f;
        }
    }
    return result;
}
inline std::string name(bool masked,unsigned profile)
{ return std::string(masked?"mask-":"simple-")+profiles[profile]+"-mode1"; }
inline void cpu()
{
    unsigned checks=0;
    for(bool masked:{false,true}) for(unsigned profile=0;profile<profiles.size();++profile) {
        auto caller=authored(masked,profile); auto packet=faces::collect(caller);
        for(unsigned slot=0;slot<2;++slot) {
            const auto original=authoredImage(profile,slot);
            const auto& owned=packet.simpleAttachment.textures()[packet.simpleAttachment.draws()[slot].textureIndex];
            require(shared::textureEqual(original,owned),"actual collector deep-owns every declared mip/filter/format before caller destruction"); ++checks;
            caller.draws[slot].mesh.image.mips[0].bytes[0]^=1;
            require(shared::textureEqual(original,owned),"caller pixel mutation cannot alter actual native source ownership"); ++checks;
            auto wrong=original; wrong.filter=SkyTextureFilter::Point; wrong.revision=skyTextureContentRevision(wrong);
            require(wrong.revision!=original.revision,"effective filtering participates in content revision"); ++checks;
        }
        caller={}; require(packet.simpleAttachment.draws().size()==2,"actual source retains two physical draws after caller destruction"); ++checks;
    }
    std::cout<<"PASS filtered attachment sampling CPU "<<checks<<" checks cases=12 devices=0 GLContexts=0\n";
}
inline std::uint64_t byteCount(const SkyTextureSnapshot& value)
{ std::uint64_t result=0;for(const auto& mip:value.mips) result+=mip.bytes.size();return result; }
inline json::array storage(shared::raster::Files& files,shared::Api& api,GLuint texture,unsigned slot,
                            const SkyTextureSnapshot& image)
{
    const auto saved=shared::State::observe();
    api.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
    for(unsigned at=0;at<8;++at) glPixelStorei(shared::packNames[at],at==0?1:0);
    json::array levels;
    for(unsigned level=0;level<image.mips.size()+3;++level) {
        const auto side=64u>>level;
        std::vector<std::uint8_t> bytes(std::size_t(side)*side*(image.format==SkyTextureFormat::LinearRGBA32F?16u:4u));
        shared::Api::imageEntry(texture,static_cast<GLint>(level),GL_RGBA,
            image.format==SkyTextureFormat::LinearRGBA32F?GL_FLOAT:GL_UNSIGNED_BYTE,static_cast<GLsizei>(bytes.size()),bytes.data());
        levels.push_back(json::object{{"level",level},{"width",side},{"height",side},
            {"pixels",shared::common::raw(files,"slot"+std::to_string(slot)+"-storage"+std::to_string(level)+".bin",bytes.data(),bytes.size())}});
    }
    saved.restore();
    require(shared::State::observe()==saved&&glGetError()==GL_NO_ERROR,"full physical GL mip storage readback preserves all external state");
    return levels;
}
inline json::object capture(shared::raster::Files& files,mask::StockPrograms& programs,bool masked,unsigned profile,
                            std::array<SkyTextureSnapshot,2>& output)
{
    shared::Api api; shared::Objects objects;
    vertex_replay::entry<PFNGLGENSAMPLERSPROC>("glGenSamplers")(3,objects.samplers.data());
    api.glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
    for(unsigned at=0;at<8;++at) glPixelStorei(shared::unpackNames[at],at==0?1:0);
    const auto set=vertex_replay::entry<PFNGLSAMPLERPARAMETERIPROC>("glSamplerParameteri");
    for(unsigned slot=0;slot<3;++slot) {
        const auto image=authoredImage(profile,slot<2?slot:0);
        objects.textures[slot]=programs.image(image,shared::units[slot]);
        shared::samplerDefaults(objects.samplers[slot],image);
        set(objects.samplers[slot],GL_TEXTURE_MIN_FILTER,image.filter==SkyTextureFilter::Linear?GL_LINEAR:
            image.filter==SkyTextureFilter::NearestMipLinear?GL_NEAREST_MIPMAP_LINEAR:GL_LINEAR_MIPMAP_LINEAR);
        set(objects.samplers[slot],GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        if(image.format==SkyTextureFormat::SRGBA8) set(objects.samplers[slot],0x8A48,0x8A49);
        // Sampling state belongs to the separate sampler, base/max to storage.
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        shared::bindSampler()(shared::units[slot],objects.samplers[slot]);
    }
    api.glBindBuffer(GL_PIXEL_UNPACK_BUFFER,static_cast<GLuint>(objects.outer.unpackBuffer));
    for(unsigned at=0;at<8;++at) glPixelStorei(shared::unpackNames[at],objects.outer.unpack[at]);
    vertex_replay::entry<PFNGLGENBUFFERSPROC>("glGenBuffers")(1,&objects.pack);
    api.glBindBuffer(GL_PIXEL_PACK_BUFFER,objects.pack);
    vertex_replay::entry<PFNGLBUFFERDATAPROC>("glBufferData")(GL_PIXEL_PACK_BUFFER,4096,nullptr,GL_STATIC_DRAW);
    const std::array<GLint,8> hostile{{8,19,3,2,1,1,7,5}};
    for(unsigned at=0;at<8;++at) glPixelStorei(shared::packNames[at],hostile[at]);
    shared::activeTexture()(GL_TEXTURE0+shared::units[2]);
    require(glGetError()==GL_NO_ERROR,"valid hostile full-mip GL capture setup");
    json::array textures;
    for(unsigned slot=0;slot<2;++slot) {
        const auto original=authoredImage(profile,slot);const auto texture=objects.textures[slot],sampler=objects.samplers[slot];
        const auto before=shared::State::observe();
        ImpostorIndexedTextureSampling metadata; std::string diagnostic;
        require(queryImpostorIndexedTextureSampling(api,texture,sampler,true,metadata,&diagnostic),"actual effective full-mip metadata query succeeds");
        std::array<GLint,4> swizzle{}; shared::Api::imageReads=0;
        const auto result=captureImpostorDiffuseAttachmentTexture2D(api,texture,sampler,true,SkyTextureRole::Environment,
            original.resource,output[slot],&diagnostic,&swizzle,byteCount(original));
        const auto reads=shared::Api::imageReads;const auto after=shared::State::observe();
        require(result==SkyTextureCheck::Ready&&reads==original.mips.size()&&before==after&&
            shared::textureEqual(output[slot],original),"actual attachment reader owns every exact authored byte and effective sampler with state restored");
        SkyTextureSnapshot refused=output[slot];shared::Api::imageReads=0;
        const auto budgetBefore=shared::State::observe();
        const auto budgetResult=captureImpostorDiffuseAttachmentTexture2D(api,texture,sampler,true,SkyTextureRole::Environment,
            original.resource,refused,&diagnostic,nullptr,byteCount(original)-1);
        const auto budgetReads=shared::Api::imageReads;const auto budgetAfter=shared::State::observe();
        require(budgetResult==SkyTextureCheck::Limit&&!budgetReads&&refused.mips.empty()&&!refused.resource&&budgetBefore==budgetAfter,
            "whole chain budget failure precedes every image read and resets output");
        set(sampler,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        const auto mutated=impostorIndexedTextureSamplingMatches(api,texture,sampler,true,output[slot]);
        set(sampler,GL_TEXTURE_WRAP_S,GL_REPEAT);
        const auto restored=impostorIndexedTextureSamplingMatches(api,texture,sampler,true,output[slot]);
        require(!mutated&&restored&&shared::State::observe()==before,"same sampler name mutation invalidates semantics then restores without pixel readback");
        auto samplerState=shared::samplerState(api,sampler);
        if(original.format==SkyTextureFormat::SRGBA8) {GLint decode=0;api.glGetSamplerParameteriv(sampler,0x8A48,&decode);samplerState["sRGBDecode"]=decode;}
        const auto stem="slot"+std::to_string(slot);
        textures.push_back(json::object{{"slot",slot},{"unit",shared::units[slot]},
            {"textureObject",texture},{"samplerObject",sampler},{"textureState",shared::textureState(api,texture)},
            {"samplerState",samplerState},{"sampling",shared::sampling(metadata)},
            {"authored",shared::snapshot(files,stem+"-authored",original)},
            {"captured",shared::snapshot(files,stem+"-captured",output[slot])},
            {"storage",storage(files,api,texture,slot,original)},
            {"beforeState",before.report()},{"afterState",after.report()},{"result",static_cast<unsigned>(result)},{"pixelReads",reads},
            {"budgetResult",static_cast<unsigned>(budgetResult)},{"budgetPixelReads",budgetReads},{"budgetOutputEmpty",refused.mips.empty()&&!refused.resource},
            {"budgetBeforeState",budgetBefore.report()},{"budgetAfterState",budgetAfter.report()},
            {"sameNameMutationMatches",mutated},{"restoredMatches",restored}});
    }
    return {{"schema","firedodo-impostor-filtered-sampling-capture-v1"},{"profile",profiles[profile]},
        {"masked",masked},{"rasterMode",1},{"baseLevel",2},{"maxLevel",2+*authoredImage(profile,0).lastMip},
        {"textures",textures},{"GLImageImports",0}};
}
inline json::object samplerObservation(const mask::StockPrograms::SamplerObjectObservation& value)
{
    return {{"drawResource",value.drawResource},{"textureResource",value.textureResource},{"revision",value.revision},
        {"program",value.program},{"texture",value.texture},{"sampler",value.sampler},{"unit",value.unit},
        {"boundTexture",value.boundTexture},{"boundSampler",value.boundSampler},{"minFilter",value.minFilter},
        {"magFilter",value.magFilter},{"wrapU",value.wrapU},{"wrapV",value.wrapV},
        {"beforeSampler",value.beforeSampler},{"restoredSampler",value.restoredSampler},{"kind",value.kind}};
}
inline void gpu(const std::filesystem::path& output)
{
    namespace raster=raster_replay;namespace vertex=vertex_replay;namespace material=material_replay;
    namespace helpers=impostor_raster_gpu_test;namespace base=impostor_test;namespace post=impostor_post_test;
    raster::Files files(output);files.complete=true;
    auto artifacts=shared::sourceClosure(files,"indra/newview/tests/firedodo_native_impostor_filtered_sampling_test.cpp",
        "scripts/test_native_impostor_filtered_sampling.ps1");
    raster::Files stockFiles(output/"stock-source-closure");stockFiles.complete=true;
    auto stockArtifacts=faces::sourceClosure(stockFiles);
    for(auto& entry:stockArtifacts) {auto& declaration=entry.value().as_object();
        const auto& original=declaration.at("path").as_string();
        declaration["path"]="stock-source-closure/"+std::string(original.data(),original.size());}
    vertex::GLContext context;vertex::GLReplay identity;
    vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(helpers::observeGL,nullptr);
    glEnable(GL_DEBUG_OUTPUT);glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    base::Oracle stock;mask::StockPrograms programs(stock);
    programs.separateSamplerObjects=true;programs.extendedAttachmentSampling=true;
    post::PostOracle forward;material::GLMaterial observer(stock);raster::NativeRaster native(identity.luid);
    helpers::retainedDebug=native.info;
    material::status(native.info->SetMessageCountLimit(100000),"retain every unfiltered native diagnostic");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=native.info.Get();
    mesh_spatial_test::diagnosticDevice=native.device.Get();mesh_spatial_test::diagnosticQueue=native.queue.Get();
    json::array cases;unsigned failures=0;
    for(bool masked:{false,true}) for(unsigned profile=0;profile<profiles.size();++profile) {
        raster::Files current(output/name(masked,profile));current.complete=true;
        const auto selected=authored(masked,profile);json::object captured;json::array samplerDraws;
        programs.samplerObjectObserver=[&](const mask::StockPrograms::SamplerObjectObservation& value){samplerDraws.push_back(samplerObservation(value));};
        auto measured=faces::run(current,stock,programs,forward,observer,native,masked,1,
            [&](bool,unsigned,std::array<SkyTextureSnapshot,2>& images){captured=capture(current,programs,masked,profile,images);return true;},
            [&](bool,unsigned,const char* stage,const std::array<SkyTextureSnapshot,2>& images){
                for(unsigned slot=0;slot<2;++slot) {
                    require(shared::textureEqual(images[slot],authoredImage(profile,slot)),"actual source and retired immutable materials retain full captured bytes");
                    captured.at("textures").as_array()[slot].as_object()[stage]=shared::snapshot(current,"slot"+std::to_string(slot)+"-"+stage,images[slot]);
                }
            },&selected);
        require(samplerDraws.size()==10,"all original and existing physical control draws retain explicit observed samplers");
        programs.samplerObjectObserver={};
        const auto captureText=json::serialize(captured);current.write("capture.json",captureText.data(),captureText.size());
        measured["samplingProfile"]=profiles[profile];
        measured["samplingWitness"]=material::proof("capture.json",vertex::read(current.directory/"capture.json",2u*1024u*1024u));
        measured["sourceSamplerDraws"]=samplerDraws;
        // Retain independent actual stock-GL counterexamples, with all original
        // source pixels. These controls never become native rendering inputs.
        base::GlTargets baselineAtlas(stock,true);
        const auto baseline=mask::reference(observer,baselineAtlas,mask::render(stock,programs,forward,baselineAtlas,selected,false));
        json::array controls;
        const auto control=[&](const char* label,mask::Case wrong,bool expectsDifference=true){
            base::GlTargets target(stock,true);
            const auto actual=mask::reference(observer,target,mask::render(stock,programs,forward,target,wrong,false));
            const auto differences=mask::different(baseline,actual);
            controls.push_back(json::object{{"name",label},{"GL",material::save(current,std::string("sampling-control-")+label,actual)},
                {"differencePixels",differences}});
            require(expectsDifference?differences>0:differences==0,
                "sampling counterexample has its declared effect on the independent full source image");
        };
        auto wrong=selected;for(auto& draw:wrong.draws){draw.mesh.image.filter=SkyTextureFilter::Point;draw.mesh.image.revision=skyTextureContentRevision(draw.mesh.image);}
        control("wrong-filter",wrong);
        // For minified mip samplers, changing base16 to base64 adds two to
        // implicit lambda while subtracting two from the physical base. The
        // same original GL levels and fractions must therefore be selected.
        // Non-mip and magnified profiles still expose the sentinel base.
        programs.extendedAttachmentBaseOverride=0;
        control("wrong-base",selected,profile!=1&&profile!=2&&profile!=5);
        programs.extendedAttachmentBaseOverride=-1;
        if(skyTextureUsesMips(filtering(profile))) {programs.extendedAttachmentMaxOverride=2;
            control("wrong-max-mip",selected);programs.extendedAttachmentMaxOverride=-1;}
        if(profile==3) {programs.forceNearestMagnification=true;control("wrong-mag-only",selected);programs.forceNearestMagnification=false;}
        if(profile>=4) {wrong=selected;for(auto& draw:wrong.draws){draw.mesh.image.format=SkyTextureFormat::LinearRGBA8;draw.mesh.image.revision=skyTextureContentRevision(draw.mesh.image);}
            control("wrong-srgb-decode",wrong);}
        measured["samplingControls"]=controls;
        const auto text=json::serialize(measured);current.write("report.json",text.data(),text.size());
        failures+=measured.at("technicalStatus").as_string()!="pass";
        cases.push_back(json::object{{"name",name(masked,profile)},{"report",material::proof(name(masked,profile)+"/report.json",
            vertex::read(current.directory/"report.json",2u*1024u*1024u))}});
        std::cout<<"MEASURE filtered attachment sampling "<<name(masked,profile)<<" "<<measured.at("technicalStatus").as_string()<<'\n';
    }
    const auto messages=helpers::debugMessages();json::array errors;
    for(unsigned at=0;at<64;++at){const auto error=glGetError();if(error==GL_NO_ERROR)break;errors.push_back(error);if(at==63)helpers::glRetentionFailure=true;}
    const bool passed=!failures&&messages.empty()&&!helpers::glCorrectnessIssues&&!helpers::glRetentionFailure&&errors.empty();
    const json::object report{{"schema","firedodo-impostor-filtered-sampling-gpu-v1"},{"technicalStatus",passed?"pass":"fail"},
        {"caseCount",12},{"cases",cases},{"numericalFailures",failures},{"sourceArtifacts",artifacts},{"stockSourceArtifacts",stockArtifacts},
        {"samplingProfiles",shared::array(profiles)},{"rasterModes",json::array{1}},{"sourceMode3Measured",false},
        {"indexedBatchCoverageMeasured",false},{"productionAdmissionGateExercised",false},{"liveViewerParityMeasured",false},
        {"fullSceneParityStatus","not-measured"},{"GLImageImports",0},{"renderedImageInputs",0},{"allOriginalPixelsCompared",true},
        {"originalTolerancesRetained",true},{"croppedPixels",0},{"excludedPixels",0},{"samePhysicalAdapterByLuid",true},
        {"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
        {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",helpers::glMessages()},{"GLGetErrors",errors},
        {"GLCorrectnessIssues",helpers::glCorrectnessIssues},{"GLDriverPerformanceObservations",helpers::glDriverPerformance},
        {"GLNotifications",helpers::glOtherNotifications},{"GLRetentionFailure",helpers::glRetentionFailure},
        {"GLClassification","error/undefined/high/other-nonnotification-warning fail; low-or-medium performance observations retained"}};
    const auto text=json::serialize(report);files.write("report.json",text.data(),text.size());helpers::retainedDebug.Reset();
    require(passed,"twelve additive physical sampler/filter/mip/sRGB cases preserve every original source/geometry/consumer bound");
    std::cout<<"PASS filtered attachment sampling GPU cases=12 actualCacheGenerations=12 consumerPairs=24 GLImageImports=0\n";
}
}
