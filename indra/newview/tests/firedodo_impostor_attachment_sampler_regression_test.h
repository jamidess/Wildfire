// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace attachment_sampler_test
{
namespace original=face_textures_test;
namespace shared=indexed_sampler_test;
namespace json=boost::json;
using namespace firedodo_native;
using mask_attachment_test::require;
inline std::string caseName(bool masked,unsigned mode)
{
    return std::string(masked?"mask":"simple")+"-one-root-two-textures-mode"+std::to_string(mode);
}
inline std::array<SkyTextureSnapshot,2> authoredMaterials(bool masked,unsigned mode)
{
    const auto source=original::authored(masked,mode);
    return {{source.draws[0].mesh.image,source.draws[1].mesh.image}};
}
inline json::object materialStage(shared::raster::Files& files,const char* stage,
                                  const std::array<SkyTextureSnapshot,2>& materials)
{
    json::array slots;
    for(unsigned at=0;at<2;++at)
        slots.push_back(json::object{{"physicalDraw",at},{"material",shared::snapshot(files,
            std::string(stage)+"-draw"+std::to_string(at),materials[at])}});
    return {{"schema","firedodo-attachment-sampler-owned-material-v1"},{"stage",stage},
            {"physicalDrawCount",2},{"materialSnapshots",slots},{"fullRetiredGeometryWitness",false},
            {"GLImageImports",0}};
}
inline void cpu()
{
    unsigned checks=0;
    NativeImpostorAtlasImage empty;
    require(!empty.simpleAttachmentMaterial(0) &&
            !empty.simpleAttachmentMaterial((std::numeric_limits<std::size_t>::max)()),
        "empty or unretired material accessor never exposes source data");
    ++checks;
    for(bool masked:{false,true}) for(unsigned mode:{1u,3u}) {
        auto caller=original::authored(masked,mode);
        const auto first=caller.draws[0].mesh.image,second=caller.draws[1].mesh.image;
        auto packet=original::collect(caller);
        caller={};
        for(unsigned at=0;at<2;++at) {
            const auto& actual=packet.simpleAttachment.textures()[packet.simpleAttachment.draws()[at].textureIndex];
            require(shared::textureEqual(actual,at?second:first),
                "each separately textured physical draw deep-owns original metadata and complete pixels");
            ++checks;
            auto changed=actual;
            changed.u=SkyTextureWrap::Clamp;
            require(!shared::textureEqual(actual,changed),"ordinary material equality binds sampler semantics");
            ++checks;
            changed=actual;
            changed.mips[0].bytes[0]^=1;
            require(!shared::textureEqual(actual,changed),"ordinary source material equality binds every original pixel");
            ++checks;
        }
    }
    std::cout<<"PASS ordinary attachment sampler harness CPU "<<checks<<" checks devices=0 GLContexts=0\n";
}
inline void gpu(const std::filesystem::path& output)
{
    const auto captureRoot=output.parent_path()/(output.filename().u8string()+"-attachment-sampler");
    shared::raster::Files captures(captureRoot);
    captures.complete=true;
    const auto sources=shared::sourceClosure(captures,
        "indra/newview/tests/firedodo_native_impostor_attachment_sampler_test.cpp",
        "scripts/test_native_impostor_attachment_sampler.ps1");
    std::array<std::unique_ptr<shared::raster::Files>,4> caseFiles;
    std::array<std::array<SkyTextureSnapshot,2>,4> captured,sourceMaterials;
    std::array<json::array,4> samplerDraws;
    unsigned activeCase=0;
    json::array cases;
    original::gpu(output,[&](bool masked,unsigned mode,std::array<SkyTextureSnapshot,2>& materials) {
        const unsigned at=(masked?2u:0u)+(mode==3?1u:0u);
        activeCase=at;
        require(at==cases.size(),"capture companions retain exact original case ordering");
        const auto name=caseName(masked,mode);
        auto& files=caseFiles[at];
        files=std::make_unique<shared::raster::Files>(captureRoot/name);
        files->complete=true;
        const auto authored=authoredMaterials(masked,mode);
        auto record=shared::capture(*files,masked,mode,materials,&authored,true);
        record["schema"]="firedodo-attachment-sampler-capture-case-v1";
        record["readerEntry"]="captureImpostorDiffuseAttachmentTexture2D";
        captured[at]=materials;
        for(unsigned slot=0;slot<2;++slot)
            require(shared::textureEqual(materials[slot],authored[slot]),
                "new ordinary reader substitutes only bit-identical original authored materials");
        const auto text=json::serialize(record);
        files->write("capture.json",text.data(),text.size());
        cases.push_back(json::object{{"name",name},{"capture",shared::material::proof(name+"/capture.json",
            shared::vertex::read(captureRoot/name/"capture.json",2u*1024u*1024u))}});
        return true;
    },[&](bool masked,unsigned mode,const char* stage,const std::array<SkyTextureSnapshot,2>& materials) {
        const unsigned at=(masked?2u:0u)+(mode==3?1u:0u);
        require(at<cases.size() && caseFiles[at],"material observer belongs to its actual active source generation");
        const bool retired=std::strcmp(stage,"retired")==0;
        require(retired || std::strcmp(stage,"source")==0,"only actual source or retired material stages are serialized");
        for(unsigned slot=0;slot<2;++slot) {
            require(shared::textureEqual(materials[slot],captured[at][slot]),
                "actual collected and retired materials retain exact reader bytes and sampler metadata");
            if(retired) require(shared::textureEqual(materials[slot],sourceMaterials[at][slot]),
                "actual immutable retired material equals actual source after caller destruction");
        }
        if(!retired) sourceMaterials[at]=materials;
        const auto record=materialStage(*caseFiles[at],stage,materials);
        const auto text=json::serialize(record);
        const auto name=std::string(stage)+".json";
        caseFiles[at]->write(name,text.data(),text.size());
        const auto relative=caseName(masked,mode)+"/"+name;
        cases.at(at).as_object()[stage]=shared::material::proof(relative,
            shared::vertex::read(captureRoot/relative,2u*1024u*1024u));
    },true,[&](const mask_attachment_test::StockPrograms::SamplerObjectObservation& value) {
        samplerDraws[activeCase].push_back(json::object{{"drawResource",value.drawResource},
            {"textureResource",value.textureResource},{"revision",value.revision},{"program",value.program},
            {"texture",value.texture},{"sampler",value.sampler},{"unit",value.unit},
            {"boundTexture",value.boundTexture},{"boundSampler",value.boundSampler},
            {"minFilter",value.minFilter},{"magFilter",value.magFilter},{"wrapU",value.wrapU},{"wrapV",value.wrapV},
            {"beforeSampler",value.beforeSampler},{"restoredSampler",value.restoredSampler},{"kind",value.kind}});
    });
    for(unsigned at=0;at<4;++at) {
        require(samplerDraws[at].size()==10,"all two original, two selector and six control physical draws use explicit samplers");
        const json::object record{{"schema","firedodo-attachment-sampler-source-draws-v1"},{"physicalDraws",samplerDraws[at]}};
        const auto text=json::serialize(record);
        caseFiles[at]->write("source-draws.json",text.data(),text.size());
        const auto relative=caseName(at>=2,(at%2)?3u:1u)+"/source-draws.json";
        cases.at(at).as_object()["GLSamplerDraws"]=shared::material::proof(relative,
            shared::vertex::read(captureRoot/relative,2u*1024u*1024u));
    }
    const json::object report{{"schema","firedodo-attachment-sampler-capture-gpu-v1"},{"technicalStatus","pass"},
        {"caseCount",4},{"cases",cases},{"primaryReport",shared::material::proof("report.json",
            shared::vertex::read(output/"report.json",2u*1024u*1024u))},{"sourceArtifacts",sources},
        {"actualReaderMaterialInjection",true},{"actualSourceAndRetiredMaterialSnapshots",true},
        {"actualSourceGLSamplerObjectsObserved",true},
        {"originalImageCasesAndBoundsUnchanged",true},{"fullRetiredGeometryWitness",false},
        {"productionAdmissionGateExercised",false},{"liveViewerParityMeasured",false},
        {"fullSceneParityStatus","not-measured"},{"GLImageImports",0}};
    const auto text=json::serialize(report);
    captures.write("report.json",text.data(),text.size());
}
}
