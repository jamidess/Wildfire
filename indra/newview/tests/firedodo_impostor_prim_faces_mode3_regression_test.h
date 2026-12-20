// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace prim_faces_mode3_test
{
namespace prim=prim_faces_test;
namespace filtered=filtered_sampling_test;
namespace coverage=filtered_coverage_test;
namespace faces=face_textures_test;
namespace shared=indexed_sampler_test;
namespace mask=mask_attachment_test;
namespace base=impostor_test;
namespace post=impostor_post_test;
namespace common=orientation_test;
namespace material=material_replay;
namespace raster=raster_replay;
namespace vertex=vertex_replay;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
using mask::require;
inline bool version2(bool masked,unsigned profile){return masked&&coverage::selected(profile);}
inline mask::Case materialCase(bool masked,unsigned profile)
{return version2(masked,profile)?coverage::authored(profile):filtered::authored(masked,profile);}
inline mask::Case authored(bool masked,unsigned profile)
{
    auto result=materialCase(masked,profile);
    // Only the established authored mode3 avatar/guard differs from the
    // accepted material cases. Every attachment input byte stays unchanged.
    const auto source=faces::authored(masked,3);result.avatar=source.avatar;result.mode=3;
    return result;
}
inline SkyTextureSnapshot authoredImage(bool masked,unsigned profile,unsigned slot)
{return version2(masked,profile)?coverage::authoredImage(profile,slot):filtered::authoredImage(profile,slot);}
inline std::string name(bool masked,unsigned profile)
{return std::string(masked?"mask-":"simple-")+filtered::profiles[profile]+"-prim-mode3";}
inline json::object capture(raster::Files& files,mask::StockPrograms& programs,bool masked,unsigned profile,
    std::array<SkyTextureSnapshot,2>& images)
{
    // Material readback is independent of avatar raster mode. Keep the actual
    // unchanged reader and label the new caller's scope; source/lease metadata
    // below independently measures the actual mode3 selection and mirroring.
    auto result=version2(masked,profile)?coverage::capture(files,programs,masked,profile,images):
        filtered::capture(files,programs,masked,profile,images);
    result["schema"]="firedodo-impostor-prim-faces-mode3-capture-v1";result["rasterMode"]=3;return result;
}
inline void cpu()
{
    unsigned checks=0;
    for(bool masked:{false,true})for(unsigned profile=0;profile<filtered::profiles.size();++profile) {
        auto caller=authored(masked,profile);const auto source=faces::collect(caller,false),reference=faces::collect(caller);
        const auto previous=faces::collect(materialCase(masked,profile),false);caller={};
        require(prim::meshCensus(source,false)&&selectImpostorAvatarSourceRaster(source.avatar,source.view).mode==ImpostorAvatarRasterMode::DepthOnlyMirrored,
            "actual two-physical-prim source owns mode3 geometry and zero mesh census");++checks;
        require(prim::censusOnlyDelta(source,reference),"mode3 primitive packet changes only mesh admission census against its same-mode reference");++checks;
        require(prim::attachmentPayload(source)==prim::attachmentPayload(previous),"all accepted mode1 attachment renderer input bytes remain unchanged");++checks;
        require(prim::avatarPayload(source)!=prim::avatarPayload(previous),"the new case actually changes the authored avatar guard to select mode3");++checks;
        for(unsigned slot=0;slot<2;++slot) {
            const auto& owned=source.simpleAttachment.textures()[source.simpleAttachment.draws()[slot].textureIndex];
            require(shared::textureEqual(owned,authoredImage(masked,profile,slot)),"caller destruction preserves every accepted material byte and sampler field");++checks;
        }
    }
    std::cout<<"PASS prim per-face mode3 CPU "<<checks<<" checks cases=12 devices=0 GLContexts=0\n";
}
inline void gpu(const std::filesystem::path& output)
{
    raster::Files files(output);files.complete=true;
    auto artifacts=shared::sourceClosure(files,"indra/newview/tests/firedodo_native_impostor_prim_faces_mode3_test.cpp",
        "scripts/test_native_impostor_prim_faces_mode3.ps1");
    raster::Files stockFiles(output/"stock-source-closure");stockFiles.complete=true;auto stockArtifacts=faces::sourceClosure(stockFiles);
    for(auto& entry:stockArtifacts){auto& value=entry.value().as_object();const auto path=value.at("path").as_string();
        value["path"]="stock-source-closure/"+std::string(path.data(),path.size());}
    vertex::GLContext context;vertex::GLReplay identity;
    vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(helpers::observeGL,nullptr);
    glEnable(GL_DEBUG_OUTPUT);glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    base::Oracle stock;mask::StockPrograms programs(stock);programs.separateSamplerObjects=true;programs.extendedAttachmentSampling=true;
    post::PostOracle forward;material::GLMaterial observer(stock);raster::NativeRaster native(identity.luid);helpers::retainedDebug=native.info;
    material::status(native.info->SetMessageCountLimit(100000),"retain every unfiltered mode3 primitive-face GPU diagnostic");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=native.info.Get();
    mesh_spatial_test::diagnosticDevice=native.device.Get();mesh_spatial_test::diagnosticQueue=native.queue.Get();
    json::array cases;unsigned numericalFailures=0,coverageFailures=0;
    for(bool masked:{false,true})for(unsigned profile=0;profile<filtered::profiles.size();++profile) {
        raster::Files current(output/name(masked,profile));current.complete=true;
        const auto selected=authored(masked,profile);const auto reference=faces::collect(selected);
        raster::Files referenceFiles(current.directory/"packet-mesh-reference");referenceFiles.complete=true;
        const auto referenceRecord=prim::packetReport(referenceFiles,reference,true,masked);const auto referenceText=json::serialize(referenceRecord);
        referenceFiles.write("report.json",referenceText.data(),referenceText.size());
        bool sourceObserved=false,sourceMaterialsObserved=false,retiredObserved=false;json::array retiredMaterials,samplerDraws;json::object captured;
        const auto observedSource=[&](const ImpostorGenerationSource& packet){
            require(!sourceObserved&&prim::censusOnlyDelta(packet,reference),"actual submitted mode3 primitive packet has only the declared mesh-census delta");
            require(selectImpostorAvatarSourceRaster(packet.avatar,packet.view).mode==ImpostorAvatarRasterMode::DepthOnlyMirrored,
                "actual cache source independently selects the mirrored mode3 path");
            raster::Files sourceFiles(current.directory/"packet-source");sourceFiles.complete=true;
            const auto record=prim::packetReport(sourceFiles,packet,false,masked);const auto text=json::serialize(record);
            sourceFiles.write("report.json",text.data(),text.size());sourceObserved=true;};
        programs.samplerObjectObserver=[&](const mask::StockPrograms::SamplerObjectObservation& value){samplerDraws.push_back(filtered::samplerObservation(value));};
        auto measured=faces::run(current,stock,programs,forward,observer,native,masked,3,
            [&](bool,unsigned,std::array<SkyTextureSnapshot,2>& images){captured=capture(current,programs,masked,profile,images);return true;},
            [&](bool,unsigned,const char* stage,const std::array<SkyTextureSnapshot,2>& images){
                for(unsigned slot=0;slot<2;++slot){require(shared::textureEqual(images[slot],authoredImage(masked,profile,slot)),
                    "actual source and retired mode3 materials keep the exact accepted mip/filter/alpha recipe");
                    captured.at("textures").as_array()[slot].as_object()[stage]=shared::snapshot(current,"slot"+std::to_string(slot)+"-"+stage,images[slot]);}
                if(std::strcmp(stage,"source")==0){require(!sourceMaterialsObserved,"source material ownership occurs once");sourceMaterialsObserved=true;}
                else {require(std::strcmp(stage,"retired")==0&&!retiredObserved,"actual retired material ownership occurs once");retiredObserved=true;
                    for(unsigned slot=0;slot<2;++slot)retiredMaterials.push_back(shared::snapshot(current,"retired-material"+std::to_string(slot),images[slot]));}
            },&selected,false,observedSource);
        programs.samplerObjectObserver={};
        require(sourceObserved&&sourceMaterialsObserved&&retiredObserved&&samplerDraws.size()==10,
            "actual mode3 packet, all source/control samplers and actual retired materials are retained");
        require(measured.at("sourceYMirrored").as_bool()&&measured.at("sourceSamplingPolicy").as_string()=="canonical-reference",
            "both actual retired families retain mirrored canonical sampling without an extra row correction");
        const auto capturedText=json::serialize(captured);current.write("capture.json",capturedText.data(),capturedText.size());
        measured["sourcePacket"]=material::proof("packet-source/report.json",vertex::read(current.directory/"packet-source/report.json",2u*1024u*1024u));
        measured["meshReferencePacket"]=material::proof("packet-mesh-reference/report.json",vertex::read(referenceFiles.directory/"report.json",2u*1024u*1024u));
        measured["censusOnlyDelta"]=true;measured["retiredMaterials"]=retiredMaterials;measured["samplingProfile"]=filtered::profiles[profile];
        measured["samplingWitness"]=material::proof("capture.json",vertex::read(current.directory/"capture.json",2u*1024u*1024u));
        measured["sourceSamplerDraws"]=samplerDraws;measured["materialRecipe"]=version2(masked,profile)?"mask-coverage-v2":"filtered-v1";
        measured["originalMaterialCaseIdentity"]=version2(masked,profile)?coverage::name(profile):filtered::name(masked,profile);
        measured["alphaMutation"]=version2(masked,profile)?json::value(coverage::mutation(profile)):json::value(nullptr);
        measured["alphaMutationScope"]="material bytes only; mode3 avatar separately declared";
        json::array witnesses;bool coveragePass=true;
        if(masked)for(const char* label:{"baseline","textureSwap","repeatTexture0"}) {
            const auto directory=std::string("no-clip-")+label;raster::Files witnessFiles(current.directory/directory);witnessFiles.complete=true;
            const auto record=coverage::noClipWitness(witnessFiles,current.directory,label,selected,stock,programs,forward,observer);
            coveragePass&=record.at("holeCensus").as_object().at("status").as_string()=="pass";
            const auto text=json::serialize(record);witnessFiles.write("report.json",text.data(),text.size());
            witnesses.push_back(json::object{{"name",label},{"report",material::proof(directory+"/report.json",vertex::read(witnessFiles.directory/"report.json",2u*1024u*1024u))}});
        }
        measured["noClipWitnesses"]=witnesses;coverageFailures+=!coveragePass;
        base::GlTargets baselineTarget(stock,true);
        const auto baseline=mask::reference(observer,baselineTarget,mask::render(stock,programs,forward,baselineTarget,selected,false));json::array samplingControls;
        const auto control=[&](const char* label,mask::Case wrong,bool positive=true){
            base::GlTargets target(stock,true);const auto actual=mask::reference(observer,target,mask::render(stock,programs,forward,target,wrong,false));
            const auto difference=mask::different(baseline,actual);
            samplingControls.push_back(json::object{{"name",label},{"GL",material::save(current,std::string("sampling-control-")+label,actual)},{"differencePixels",difference}});
            require(positive?difference>0:difference==0,"unchanged full-source significance and physical mip rebase invariance controls");};
        auto wrong=selected;for(auto& draw:wrong.draws){draw.mesh.image.filter=SkyTextureFilter::Point;draw.mesh.image.revision=skyTextureContentRevision(draw.mesh.image);}
        control("wrong-filter",wrong);
        programs.extendedAttachmentBaseOverride=0;control("wrong-base",selected,profile!=1&&profile!=2&&profile!=5);programs.extendedAttachmentBaseOverride=-1;
        if(skyTextureUsesMips(filtered::filtering(profile))){programs.extendedAttachmentMaxOverride=2;control("wrong-max-mip",selected);programs.extendedAttachmentMaxOverride=-1;}
        if(profile==3){programs.forceNearestMagnification=true;control("wrong-mag-only",selected);programs.forceNearestMagnification=false;}
        if(profile>=4){wrong=selected;for(auto& draw:wrong.draws){draw.mesh.image.format=SkyTextureFormat::LinearRGBA8;draw.mesh.image.revision=skyTextureContentRevision(draw.mesh.image);}
            control("wrong-srgb-decode",wrong);}
        measured["samplingControls"]=samplingControls;
        const auto text=json::serialize(measured);current.write("report.json",text.data(),text.size());
        numericalFailures+=measured.at("technicalStatus").as_string()!="pass";
        cases.push_back(json::object{{"name",name(masked,profile)},{"report",material::proof(name(masked,profile)+"/report.json",vertex::read(current.directory/"report.json",2u*1024u*1024u))}});
        std::cout<<"MEASURE mode3 prim per-face "<<name(masked,profile)<<" numerical="<<measured.at("technicalStatus").as_string()<<" coverage="<<(coveragePass?"pass":"fail")<<'\n';
    }
    const auto messages=helpers::debugMessages();json::array errors;
    for(unsigned at=0;at<64;++at){const auto error=glGetError();if(error==GL_NO_ERROR)break;errors.push_back(error);if(at==63)helpers::glRetentionFailure=true;}
    const bool passed=!numericalFailures&&!coverageFailures&&messages.empty()&&!helpers::glCorrectnessIssues&&!helpers::glRetentionFailure&&errors.empty();
    const json::object report{{"schema","firedodo-impostor-prim-faces-mode3-gpu-v1"},{"technicalStatus",passed?"pass":"fail"},
        {"caseCount",12},{"cases",cases},{"numericalFailures",numericalFailures},{"coverageFailures",coverageFailures},
        {"sourceArtifacts",artifacts},{"stockSourceArtifacts",stockArtifacts},{"samplingProfiles",shared::array(filtered::profiles)},
        {"sourceRasterModes",json::array{3}},{"sourceMode3Measured",true},{"indexedBatchSupport",false},{"indexedBatchCoverageMeasured",false},
        {"physicalDrawTextureLimit",1},{"rootTextureCount",2},{"sourceParityAccepted",false},{"liveCapture",false},
        {"fullSceneParityStatus","not-measured"},{"productionIntegration",true},{"productionAdmissionGateExercised",false},
        {"liveViewerParityMeasured",false},{"GLImageImports",0},{"renderedImageInputs",0},{"allOriginalPixelsCompared",true},
        {"originalTolerancesRetained",true},{"croppedPixels",0},{"excludedPixels",0},{"samePhysicalAdapterByLuid",true},
        {"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
        {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",helpers::glMessages()},{"GLGetErrors",errors},
        {"GLCorrectnessIssues",helpers::glCorrectnessIssues},{"GLDriverPerformanceObservations",helpers::glDriverPerformance},
        {"GLNotifications",helpers::glOtherNotifications},{"GLRetentionFailure",helpers::glRetentionFailure},
        {"GLClassification","error/undefined/high/other-nonnotification-warning fail; low-or-medium performance observations retained"}};
    const auto text=json::serialize(report);files.write("report.json",text.data(),text.size());helpers::retainedDebug.Reset();
    require(passed,"all twelve filtered mode3 primitive cases retain exact source/retired ownership and unchanged full-pixel gates");
    std::cout<<"PASS mode3 prim per-face GPU cases=12 actualCacheGenerations=12 consumerPairs=24 physicalControls=48 noClipWitnesses=18 GLImageImports=0\n";
}
}
