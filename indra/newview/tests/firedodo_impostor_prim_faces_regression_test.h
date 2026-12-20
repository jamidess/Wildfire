// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace prim_faces_test
{
namespace faces=face_textures_test;
namespace mask=mask_attachment_test;
namespace base=impostor_test;
namespace post=impostor_post_test;
namespace common=orientation_test;
namespace material=material_replay;
namespace raster=raster_replay;
namespace vertex=vertex_replay;
namespace shared=indexed_sampler_test;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
using mask::require;
using Writer=impostor_vertex_witness_detail::Writer;
inline std::string name(bool masked){return std::string(masked?"mask":"simple")+"-prim-two-face-textures-mode1";}
inline json::object census(const ImpostorGenerationCensus& value)
{
    return {{"complete",value.complete},{"silhouette",value.silhouette},{"opaqueBodyDraws",value.opaqueBodyDraws},
        {"rigidEyeDraws",value.rigidEyeDraws},{"transparentBodyDraws",value.transparentBodyDraws},
        {"postDeferredEyeDraws",value.postDeferredEyeDraws},{"postDeferredRepeatEyeDraws",value.postDeferredRepeatEyeDraws},
        {"unsupportedDraws",value.unsupportedDraws},{"transparentDraws",value.transparentDraws},{"attachmentDraws",value.attachmentDraws},
        {"simpleAttachmentDraws",value.simpleAttachmentDraws},{"alphaMaskAttachmentDraws",value.alphaMaskAttachmentDraws},
        {"simpleAttachmentMeshRoots",value.simpleAttachmentMeshRoots},{"simpleAttachmentMeshDraws",value.simpleAttachmentMeshDraws},
        {"simpleAttachmentMeshVertices",value.simpleAttachmentMeshVertices},{"simpleAttachmentMeshIndices",value.simpleAttachmentMeshIndices}};
}
inline bool meshCensus(const ImpostorGenerationSource& value,bool meshRoot)
{
    return value.valid()&&value.census.simpleAttachmentDraws==2&&value.simpleAttachment.draws().size()==2&&
        value.simpleAttachment.textures().size()==2&&value.census.simpleAttachmentMeshRoots==(meshRoot?1u:0u)&&
        value.census.simpleAttachmentMeshDraws==(meshRoot?2u:0u)&&value.census.simpleAttachmentMeshVertices==(meshRoot?12u:0u)&&
        value.census.simpleAttachmentMeshIndices==(meshRoot?48u:0u)&&value.simpleAttachmentMeshDrawMask==(meshRoot?3u:0u);
}
// Padding-free little-endian serialization of the actual immutable attachment
// renderer inputs. Mesh admission/census is deliberately outside this payload.
inline std::vector<std::uint8_t> attachmentPayload(const ImpostorGenerationSource& packet)
{
    const auto& geometry=packet.simpleAttachment;const auto& view=packet.simpleAttachmentView;
    require(packet.valid()&&geometry.draws().size()==2&&view.matrices.size()==2&&packet.simpleAttachmentStates.size()==2,
        "only a complete two-physical-draw source can produce the prim renderer-input witness");
    Writer out;out.word(0x50465049u);out.word(1);
    impostor_vertex_witness_detail::identity(out,geometry.identity());
    out.word(view.width);out.word(view.height);out.floats(view.clear);
    out.word(geometry.draws().size());out.word(geometry.vertices().size());out.word(geometry.indices().size());
    for(const auto& value:geometry.vertices()) {
        out.floats(value.position);out.floats(value.normal);out.floats(value.uv);
        for(auto lane:value.color)out.word(lane,1);out.floats(value.weights);
    }
    for(auto value:geometry.indices())out.word(value);
    for(unsigned at=0;at<geometry.draws().size();++at) {
        const auto& draw=geometry.draws()[at];const auto& pose=view.matrices[at];
        out.word(draw.resource,8);out.word(draw.revision,8);
        for(auto value:{draw.firstVertex,draw.vertexCount,draw.firstIndex,draw.indexCount,draw.textureIndex})out.word(value);
        out.word(draw.skinned);out.floats(draw.model);out.floats(draw.textureMatrix);out.scalar(draw.alphaCutoff);
        out.floats(pose.modelViewProjection);out.floats(pose.modelView);out.floats(pose.normalTransform);
        require(pose.skin.joints.empty(),"prim source has no hidden skin palette");out.word(pose.skin.joints.size());
        impostor_vertex_witness_detail::state(out,packet.simpleAttachmentStates[at]);
    }
    return out.bytes;
}
inline std::array<std::vector<std::uint8_t>,2> avatarPayload(const ImpostorGenerationSource& packet)
{
    // Comparison encoding only: reconstruct the authored projection words and
    // retain the same synthetic {1,1} observations as common::sourceInputs.
    // These bytes are not actual linked-GL observations or live provenance;
    // independent stock-GL source/consumer images carry the numerical evidence.
    std::vector<std::array<float,16>> projections;
    for(const auto& pose:packet.view.matrices) {
        std::array<float,16> raw{};
        for(unsigned row=0;row<4;++row)for(unsigned lane=0;lane<4;++lane)
            raw[lane*4+row]=row==2?pose.sourceProjectionGLZ[lane]:pose.modelViewProjection[row*4+lane];
        projections.push_back(raw);
    }
    std::array<std::vector<std::uint8_t>,2> result;std::string diagnostic;
    require(encodeImpostorVertexWitness(packet,projections,result[0],&diagnostic,4),"complete actual deferred-avatar vertex witness");
    const std::vector<ImpostorMaterialRasterObservation> observations(packet.avatar.draws().size(),ImpostorMaterialRasterObservation{1,1});
    require(encodeImpostorMaterialWitness(packet,result[0],observations,result[1],&diagnostic),"complete actual deferred-avatar material witness");
    return result;
}
inline bool censusOnlyDelta(const ImpostorGenerationSource& prim,const ImpostorGenerationSource& reference)
{
    if(!meshCensus(prim,false)||!meshCensus(reference,true)||attachmentPayload(prim)!=attachmentPayload(reference)||
        avatarPayload(prim)!=avatarPayload(reference)||prim.simpleAttachmentAlphaMaskDrawMask!=reference.simpleAttachmentAlphaMaskDrawMask||
        !sameImpostorIdentity(prim.identity,reference.identity)||prim.hasAvatarPost!=reference.hasAvatarPost||prim.hasAvatarPost)return false;
    auto normalized=prim.census;normalized.simpleAttachmentMeshRoots=1;normalized.simpleAttachmentMeshDraws=2;
    normalized.simpleAttachmentMeshVertices=12;normalized.simpleAttachmentMeshIndices=48;
    if(census(normalized)!=census(reference.census)||prim.simpleAttachment.textures().size()!=reference.simpleAttachment.textures().size())return false;
    for(unsigned at=0;at<prim.simpleAttachment.textures().size();++at)
        if(!shared::textureEqual(prim.simpleAttachment.textures()[at],reference.simpleAttachment.textures()[at]))return false;
    const auto& a=prim.depthCamera;const auto& b=reference.depthCamera;
    return a.enabled==b.enabled&&a.frame==b.frame&&a.extent.width==b.extent.width&&a.extent.height==b.extent.height&&
        a.projection==b.projection&&a.view==b.view&&a.coordinateOrigin==b.coordinateOrigin&&a.anchor==b.anchor;
}
inline json::object packetReport(raster::Files& files,const ImpostorGenerationSource& packet,bool meshRoot,bool masked)
{
    require(meshCensus(packet,meshRoot),"observed packet keeps exact primitive or mesh reference census");
    json::array indices,materials;
    for(const auto& draw:packet.simpleAttachment.draws())indices.push_back(draw.textureIndex);
    for(unsigned at=0;at<packet.simpleAttachment.textures().size();++at)
        materials.push_back(shared::snapshot(files,"owned-texture"+std::to_string(at),packet.simpleAttachment.textures()[at]));
    const auto payload=attachmentPayload(packet);
    return {{"schema","firedodo-impostor-prim-faces-source-packet-v1"},{"meshRoot",meshRoot},
        {"collectorFlags",json::object{{"approvedRootCookies",json::array{faces::rootCookie,0}},
            {"approvedMeshRoots",json::array{meshRoot,false}},{"approvedAlphaMaskRoots",json::array{masked,false}},{"attachmentDraws",1}}},
        {"census",census(packet.census)},{"simpleMeshDrawMask",packet.simpleAttachmentMeshDrawMask},
        {"alphaMaskDrawMask",packet.simpleAttachmentAlphaMaskDrawMask},{"physicalDraws",packet.simpleAttachment.draws().size()},
        {"textureIndices",indices},{"sourceInputs",common::sourceInputs(files,packet)},
        {"attachmentPayload",common::raw(files,"attachment-payload.bin",payload.data(),payload.size())},{"materials",materials},
        {"sourceRasterMode",static_cast<unsigned>(selectImpostorAvatarSourceRaster(packet.avatar,packet.view).mode)},
        {"width",packet.view.width},{"height",packet.view.height},{"depthCameraEnabled",packet.depthCamera.enabled}};
}
inline void cpu()
{
    unsigned checks=0;
    for(bool masked:{false,true}) {
        auto caller=faces::authored(masked,1);const auto prim=faces::collect(caller,false),reference=faces::collect(caller);caller={};
        require(meshCensus(prim,false),"actual collector owns two primitive draws without mesh census");++checks;
        require(meshCensus(reference,true),"default collector retains original strict mesh counters");++checks;
        require(attachmentPayload(prim)==attachmentPayload(reference),"prim metadata does not change any native attachment renderer input byte");++checks;
        require(avatarPayload(prim)==avatarPayload(reference)&&censusOnlyDelta(prim,reference),"actual primitive capture differs only in mesh census and mask");++checks;
        for(unsigned at=0;at<2;++at) {
            require(shared::textureEqual(prim.simpleAttachment.textures()[at],reference.simpleAttachment.textures()[at]),
                "source caller destruction cannot change either exact owned diffuse material");++checks;
        }
        auto wrong=prim;wrong.simpleAttachmentMeshDrawMask=1;
        require(!censusOnlyDelta(wrong,reference),"a hidden mesh classification cannot claim the primitive source contract");++checks;
    }
    std::cout<<"PASS prim per-face CPU "<<checks<<" checks cases=2 devices=0 GLContexts=0\n";
}
inline void gpu(const std::filesystem::path& output)
{
    raster::Files files(output);files.complete=true;
    auto artifacts=shared::sourceClosure(files,"indra/newview/tests/firedodo_native_impostor_prim_faces_test.cpp","scripts/test_native_impostor_prim_faces.ps1");
    raster::Files stockFiles(output/"stock-source-closure");stockFiles.complete=true;auto stockArtifacts=faces::sourceClosure(stockFiles);
    for(auto& item:stockArtifacts){auto& value=item.value().as_object();const auto path=value.at("path").as_string();
        value["path"]="stock-source-closure/"+std::string(path.data(),path.size());}
    vertex::GLContext context;vertex::GLReplay identity;
    vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(helpers::observeGL,nullptr);
    glEnable(GL_DEBUG_OUTPUT);glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    base::Oracle stock;mask::StockPrograms programs(stock);post::PostOracle forward;material::GLMaterial observer(stock);
    raster::NativeRaster native(identity.luid);helpers::retainedDebug=native.info;
    material::status(native.info->SetMessageCountLimit(100000),"retain all unfiltered primitive-face GPU diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=native.info.Get();
    mesh_spatial_test::diagnosticDevice=native.device.Get();mesh_spatial_test::diagnosticQueue=native.queue.Get();
    json::array cases;unsigned failures=0;
    for(bool masked:{false,true}) {
        raster::Files current(output/name(masked));current.complete=true;
        const auto selected=faces::authored(masked,1);const auto reference=faces::collect(selected);
        raster::Files referenceFiles(current.directory/"packet-mesh-reference");referenceFiles.complete=true;
        const auto referenceRecord=packetReport(referenceFiles,reference,true,masked);const auto referenceText=json::serialize(referenceRecord);
        referenceFiles.write("report.json",referenceText.data(),referenceText.size());
        bool sourceObserved=false,sourceMaterialsObserved=false,retiredObserved=false;json::array retiredMaterials;
        const auto measuredSource=[&](const ImpostorGenerationSource& packet){
            require(!sourceObserved&&censusOnlyDelta(packet,reference),"actual cache-submitted packet has only the declared primitive mesh-census delta");
            raster::Files sourceFiles(current.directory/"packet-source");sourceFiles.complete=true;
            const auto record=packetReport(sourceFiles,packet,false,masked);const auto text=json::serialize(record);
            sourceFiles.write("report.json",text.data(),text.size());sourceObserved=true;};
        auto measured=faces::run(current,stock,programs,forward,observer,native,masked,1,{},
            [&](bool,unsigned,const char* stage,const std::array<SkyTextureSnapshot,2>& images){
                for(unsigned at=0;at<2;++at)require(shared::textureEqual(images[at],reference.simpleAttachment.textures()[at]),
                    "actual source and retired native cache retain every original material byte and sampler field");
                if(std::strcmp(stage,"source")==0){require(!sourceMaterialsObserved,"source material ownership observed once");sourceMaterialsObserved=true;}
                else {require(std::strcmp(stage,"retired")==0&&!retiredObserved,"actual retired material ownership observed once");retiredObserved=true;
                    for(unsigned at=0;at<2;++at)retiredMaterials.push_back(shared::snapshot(current,"retired-material"+std::to_string(at),images[at]));}
            },nullptr,false,measuredSource);
        require(sourceObserved&&sourceMaterialsObserved&&retiredObserved,"actual cache source and retired material proof are complete");
        measured["sourcePacket"]=material::proof("packet-source/report.json",vertex::read(current.directory/"packet-source/report.json",2u*1024u*1024u));
        measured["meshReferencePacket"]=material::proof("packet-mesh-reference/report.json",vertex::read(referenceFiles.directory/"report.json",2u*1024u*1024u));
        measured["censusOnlyDelta"]=true;measured["retiredMaterials"]=retiredMaterials;
        const auto text=json::serialize(measured);current.write("report.json",text.data(),text.size());
        failures+=measured.at("technicalStatus").as_string()!="pass";
        cases.push_back(json::object{{"name",name(masked)},{"report",material::proof(name(masked)+"/report.json",vertex::read(current.directory/"report.json",2u*1024u*1024u))}});
        std::cout<<"MEASURE prim per-face "<<name(masked)<<" "<<measured.at("technicalStatus").as_string()<<'\n';
    }
    const auto messages=helpers::debugMessages();json::array errors;
    for(unsigned at=0;at<64;++at){const auto error=glGetError();if(error==GL_NO_ERROR)break;errors.push_back(error);if(at==63)helpers::glRetentionFailure=true;}
    const bool passed=!failures&&messages.empty()&&!helpers::glCorrectnessIssues&&!helpers::glRetentionFailure&&errors.empty();
    const json::object report{{"schema","firedodo-impostor-prim-faces-gpu-v1"},{"technicalStatus",passed?"pass":"fail"},
        {"caseCount",2},{"cases",cases},{"numericalFailures",failures},{"sourceArtifacts",artifacts},{"stockSourceArtifacts",stockArtifacts},
        {"indexedBatchSupport",false},{"physicalDrawTextureLimit",1},{"rootTextureCount",2},{"sourceParityAccepted",false},
        {"liveCapture",false},{"fullSceneParityStatus","not-measured"},{"productionIntegration",true},{"productionAdmissionGateExercised",false},
        {"sourceRasterModes",json::array{1}},{"sourceMode3Measured",false},{"GLImageImports",0},{"renderedImageInputs",0},
        {"allOriginalPixelsCompared",true},{"originalTolerancesRetained",true},{"croppedPixels",0},{"excludedPixels",0},
        {"samePhysicalAdapterByLuid",true},{"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},
        {"GLRenderer",identity.renderer},{"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",helpers::glMessages()},{"GLGetErrors",errors},
        {"GLCorrectnessIssues",helpers::glCorrectnessIssues},{"GLDriverPerformanceObservations",helpers::glDriverPerformance},
        {"GLNotifications",helpers::glOtherNotifications},{"GLRetentionFailure",helpers::glRetentionFailure},
        {"GLClassification","error/undefined/high/other-nonnotification-warning fail; low-or-medium performance observations retained"}};
    const auto text=json::serialize(report);files.write("report.json",text.data(),text.size());helpers::retainedDebug.Reset();
    require(passed,"both primitive per-face sources and consumers retain all original full-pixel bounds and controls");
    std::cout<<"PASS prim per-face GPU cases=2 actualCacheGenerations=2 consumerPairs=4 physicalControls=8 GLImageImports=0\n";
}
}
