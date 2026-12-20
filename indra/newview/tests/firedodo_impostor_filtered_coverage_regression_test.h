// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace filtered_coverage_test
{
namespace original=filtered_sampling_test;
namespace faces=face_textures_test;
namespace shared=indexed_sampler_test;
namespace mask=mask_attachment_test;
namespace raster=raster_replay;
namespace vertex=vertex_replay;
namespace material=material_replay;
namespace common=orientation_test;
namespace base=impostor_test;
namespace post=impostor_post_test;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
using mask::require;
using original::storage;
using original::byteCount;
inline constexpr auto& profiles=original::profiles;
constexpr std::array<unsigned,4> selectedProfiles{{1,2,3,5}};
constexpr unsigned pixels=base::side*base::side;
using Plane=std::array<base::Pixel,pixels>;
template<class T> bool exact(const T& a,const T& b){return std::memcmp(&a,&b,sizeof(T))==0;}
inline bool selected(unsigned profile)
{return std::find(selectedProfiles.begin(),selectedProfiles.end(),profile)!=selectedProfiles.end();}
inline SkyTextureSnapshot authoredImage(unsigned profile,unsigned slot)
{
    require(selected(profile)&&slot<2,"only the four additive MASK coverage cases have v2 materials");
    auto result=original::authoredImage(profile,slot);
    if(profile==3) {
        if(slot==0) {
            const auto donor=original::authoredImage(profile,1);
            for(std::size_t at=12;at<result.mips[0].bytes.size();at+=16)
                std::copy_n(donor.mips[0].bytes.begin()+at,4,result.mips[0].bytes.begin()+at);
        }
    } else {
        auto& mip=result.mips[2];
        for(unsigned y=0;y<mip.height;++y)for(unsigned x=0;x<mip.width;++x) {
            const unsigned value=((x/2+y/2+2+1)%2)?232u:24u;
            if(result.format==SkyTextureFormat::SRGBA8)mip.bytes[(y*mip.width+x)*4+3]=static_cast<std::uint8_t>(value);
            else {const float alpha=value/256.f;std::memcpy(mip.bytes.data()+(y*mip.width+x)*16+12,&alpha,4);}
        }
    }
    result.revision=skyTextureContentRevision(result);return result;
}
inline mask::Case authored(unsigned profile)
{
    auto result=original::authored(true,profile);
    for(unsigned slot=0;slot<2;++slot)result.draws[slot].mesh.image=authoredImage(profile,slot);
    return result;
}
inline std::string name(unsigned profile)
{return std::string("mask-")+profiles[profile]+"-coverage-v2-mode1";}
inline bool sameState(const AvatarDrawState& a,const AvatarDrawState& b)
{return sameAvatarDrawState(a,b)&&exact(a.minimumAlpha,b.minimumAlpha)&&exact(a.blendConstant,b.blendConstant);}
inline bool samePose(const AvatarDrawMatrices& a,const AvatarDrawMatrices& b)
{
    return exact(a.modelViewProjection,b.modelViewProjection)&&exact(a.sourceProjectionGLZ,b.sourceProjectionGLZ)&&
        a.hasSourceProjectionGLZ==b.hasSourceProjectionGLZ&&a.sourceRasterSubpixelBits==b.sourceRasterSubpixelBits&&
        exact(a.normalTransform,b.normalTransform)&&exact(a.textureMatrix,b.textureMatrix)&&a.body==b.body&&a.cloth==b.cloth&&
        exact(a.palette,b.palette)&&exact(a.wind,b.wind)&&exact(a.sine,b.sine)&&exact(a.gravity,b.gravity);
}
inline bool admissible(const mask::Case& candidate,unsigned profile)
{
    if(!selected(profile))return false;
    const auto expected=authored(profile);
    if(candidate.family!=expected.family||candidate.mode!=expected.mode||candidate.withPost!=expected.withPost||
        candidate.draws.size()!=2||candidate.avatar.size()!=expected.avatar.size())return false;
    for(unsigned slot=0;slot<2;++slot) {
        const auto& a=candidate.draws[slot];const auto& b=expected.draws[slot];
        if(a.masked!=b.masked||!exact(a.cutoff,b.cutoff)||a.mesh.cookie!=b.mesh.cookie||a.mesh.resource!=b.mesh.resource||
            !exact(a.mesh.vertices,b.mesh.vertices)||!exact(a.mesh.indices,b.mesh.indices)||!exact(a.mesh.animation,b.mesh.animation)||
            !sameState(a.mesh.state,b.mesh.state)||!exact(a.mesh.pose.modelViewProjection,b.mesh.pose.modelViewProjection)||
            !exact(a.mesh.pose.modelView,b.mesh.pose.modelView)||!exact(a.mesh.pose.normalTransform,b.mesh.pose.normalTransform)||
            a.mesh.pose.skin.joints!=b.mesh.pose.skin.joints||!shared::textureEqual(a.mesh.image,b.mesh.image))return false;
    }
    for(unsigned at=0;at<candidate.avatar.size();++at) {
        const auto& a=candidate.avatar[at];const auto& b=expected.avatar[at];
        if(!exact(a.vertices,b.vertices)||!exact(a.indices,b.indices)||!shared::textureEqual(a.image,b.image)||
            !samePose(a.pose,b.pose)||!sameState(a.state,b.state)||a.clothDefine!=b.clothDefine)return false;
    }
    return true;
}
inline json::object mutation(unsigned profile)
{
    unsigned changedBytes=0,changedAlpha=0;
    for(unsigned slot=0;slot<2;++slot) {
        const auto before=original::authoredImage(profile,slot),after=authoredImage(profile,slot);
        const unsigned stride=before.format==SkyTextureFormat::LinearRGBA32F?16u:4u,alphaBytes=stride==16?4u:1u;
        for(unsigned level=0;level<before.mips.size();++level) {
            const bool permitted=profile==3?(slot==0&&level==0):level==2;
            const auto& a=before.mips[level].bytes;const auto& b=after.mips[level].bytes;
            require(a.size()==b.size(),"v2 never changes mip extents or storage");
            for(std::size_t at=0;at<a.size();++at)if(a[at]!=b[at]) {
                require(permitted&&at%stride>=stride-alphaBytes,"v2 changes only the predeclared alpha lanes");++changedBytes;
            }
            for(std::size_t at=stride-alphaBytes;at<a.size();at+=stride)
                changedAlpha+=std::memcmp(a.data()+at,b.data()+at,alphaBytes)!=0;
        }
    }
    require(changedAlpha==(profile==3?256u:16u),"exact predeclared number of alpha scalars changes");
    return {{"operation",profile==3?"copy-slot1-base-alpha":"shared-last-mip-two-texel-block-checker"},
        {"physicalSlots",profile==3?json::array{0}:json::array{0,1}},{"mipLevels",profile==3?json::array{0}:json::array{2}},
        {"changedAlphaScalars",changedAlpha},{"changedBytes",changedBytes},{"RGBChangedBytes",0},{"otherMipChangedBytes",0},
        {"sourceGeometryChanged",false},{"samplerChanged",false},{"oldHigh",232},{"oldLow",24},{"floatDenominator",256},
        {"formula",profile==3?"slot0.mip0.a := original(slot1.mip0.a)":"(x/2+y/2+2+1)%2 ? 232 : 24"},
        {"originalFactory","filtered_sampling_test::authored(true,profile)"},{"originalCaseIdentity",original::name(true,profile)}};
}
// The no-clip palette controls use the same actual collector lifecycle as the
// primary source, while allowing its legitimate identical-texture deduplication.
// The original two-distinct-texture fixture collector remains unchanged.
inline ImpostorGenerationSource collectNoClip(const mask::Case& selected)
{
    require(selected.draws.size()==2&&selected.draws[0].mesh.cookie==faces::rootCookie&&
        selected.draws[1].mesh.cookie==faces::rootCookie&&selected.draws[0].masked&&selected.draws[1].masked&&
        selected.draws[0].cutoff==0&&selected.draws[1].cutoff==0&&selected.draws[0].mesh.state.minimumAlpha==0&&
        selected.draws[1].mesh.state.minimumAlpha==0,"derived no-clip source keeps one root, two MASK physical draws and zero cutoffs");
    ImpostorGenerationCaptureFlags flags;
    flags.approvedSimpleAttachmentCookies[0]=faces::rootCookie;
    flags.approvedSimpleAttachmentMeshRoots[0]=true;
    flags.approvedSimpleAttachmentAlphaMaskRoots[0]=true;
    flags.attachmentDraws=1;
    ImpostorGenerationCapture collector;
    const ImpostorIdentity identity{2701,2702,1,faces::backend};
    const ImpostorCacheStamp stamp{1,1,1};const auto camera=faces::source::camera(801);
    require(collector.arm(801,faces::backend)&&collector.begin(identity,faces::avatarCookie,stamp,
        {base::side,base::side},flags,&camera),"actual no-clip source collector admits the unchanged homogeneous root");
    ImpostorGenerationCensus census;census.complete=true;Id serial=0;
    require(collector.beginPass(ImpostorGenerationCapturePass::DeferredAlphaMask),"original MASK source family begins");
    for(const auto& draw:selected.draws) {
        const auto physical=draw.source();
        require(collector.simpleAttachmentDraw(faces::avatarCookie,++serial,faces::rootCookie,physical,draw.mesh.pose,draw.mesh.state),
            "actual collector owns each original no-clip MASK physical stream");
        ++census.simpleAttachmentDraws;++census.alphaMaskAttachmentDraws;++census.simpleAttachmentMeshDraws;
        census.simpleAttachmentMeshVertices+=draw.mesh.vertices.size();census.simpleAttachmentMeshIndices+=draw.mesh.indices.size();
    }
    census.simpleAttachmentMeshRoots=1;
    require(collector.endPass(2),"physical draw census remains two despite material deduplication");
    for(const auto pass:{ImpostorGenerationCapturePass::DeferredRigid,ImpostorGenerationCapturePass::DeferredBody}) {
        require(collector.beginPass(pass),"original rigid/body source boundaries remain complete");std::size_t count=0;
        for(const auto& draw:selected.avatar)if(draw.pose.body==(pass==ImpostorGenerationCapturePass::DeferredBody)) {
            const auto physical=draw.draw(908301+serial);
            require(collector.deferredDraw(faces::avatarCookie,++serial,physical,draw.pose),"actual collector owns unchanged avatar source");
            ++count;census.opaqueBodyDraws+=draw.pose.body;census.rigidEyeDraws+=!draw.pose.body;
        }
        require(collector.endPass(count),"exact original rigid/body census");
    }
    require(collector.beginPass(ImpostorGenerationCapturePass::DeferredNoop)&&collector.endPass(0),"original noop source boundary");
    for(const auto pass:{ImpostorGenerationCapturePass::Post0,ImpostorGenerationCapturePass::Post1})
        require(collector.beginPass(pass,nullptr,true)&&collector.endPass(0),"both original post source boundaries remain empty");
    require(collector.finish(identity,faces::avatarCookie,census),"actual no-clip collector finishes the complete source atomically");
    ImpostorGenerationSource packet;
    require(collector.take(packet)&&packet.valid(),"complete no-clip source retains original lifetime and owned materials");
    const bool repeated=shared::textureEqual(selected.draws[0].mesh.image,selected.draws[1].mesh.image);
    require(packet.census.simpleAttachmentMeshRoots==1&&packet.census.simpleAttachmentMeshDraws==2&&
        packet.census.simpleAttachmentMeshVertices==12&&packet.census.simpleAttachmentMeshIndices==48&&
        packet.simpleAttachmentMeshDrawMask==3&&packet.simpleAttachmentAlphaMaskDrawMask==3&&
        packet.simpleAttachment.textures().size()==(repeated?1u:2u)&&packet.simpleAttachment.draws().size()==2&&
        packet.simpleAttachment.draws()[0].textureIndex==0&&packet.simpleAttachment.draws()[1].textureIndex==(repeated?0u:1u)&&
        packet.simpleAttachmentStates.size()==2&&packet.simpleAttachmentStates[0].minimumAlpha==0&&
        packet.simpleAttachmentStates[1].minimumAlpha==0&&
        static_cast<unsigned>(selectImpostorAvatarSourceRaster(packet.avatar,packet.view).mode)==selected.mode,
        "actual no-clip source texture census permits only exact deduplication without changing physical MASK ownership");
    for(unsigned at=0;at<2;++at)require(shared::textureEqual(
        packet.simpleAttachment.textures()[packet.simpleAttachment.draws()[at].textureIndex],selected.draws[at].mesh.image),
        "actual no-clip physical texture indexes select exact owned source material bytes");
    return packet;
}
inline void cpu()
{
    unsigned checks=0;
    for(unsigned profile:selectedProfiles) {
        const auto baseline=original::authored(true,profile);const auto variant=authored(profile);
        require(admissible(variant,profile),"exact declared alpha-only v2 source is admissible");++checks;
        const auto delta=mutation(profile);
        require(raster::integer(delta.at("RGBChangedBytes"))==0&&raster::integer(delta.at("changedAlphaScalars"))>0,
            "entire original/new byte comparison proves a nonempty alpha-only delta");++checks;
        for(unsigned mode=0;mode<24;++mode) {
            auto wrong=variant;
            switch(mode) {
            case 0:wrong.draws[0].mesh.image.mips[0].bytes[0]^=1;break;
            case 1:wrong.draws[0].mesh.vertices[0].position[0]+=.01f;break;
            case 2:wrong.draws[0].mesh.vertices[0].uv[0]+=.01f;break;
            case 3:wrong.draws[0].mesh.indices[0]=5;break;
            case 4:wrong.draws[0].mesh.pose.modelViewProjection[0]+=.01f;break;
            case 5:wrong.draws[0].mesh.image.filter=SkyTextureFilter::Point;break;
            case 6:wrong.draws[0].mesh.image.u=SkyTextureWrap::Clamp;break;
            case 7:++wrong.draws[0].mesh.image.revision;break;
            case 8:wrong.draws[0].mesh.image.mips[1].bytes[12]^=1;break;
            case 9:++wrong.draws[0].mesh.image.resource;break;
            case 10:wrong.draws[0].mesh.image.format=SkyTextureFormat::LinearRGBA8;break;
            case 11:wrong.draws[0].cutoff=0;break;
            case 12:wrong.draws[0].mesh.state.minimumAlpha=0;break;
            case 13:wrong.draws[0].mesh.vertices[0].normal[0]+=.01f;break;
            case 14:wrong.draws[0].mesh.pose.skin.joints.push_back({});break;
            case 15:wrong.avatar[0].vertices[0].position[0]+=.01f;break;
            case 16:wrong.avatar[0].image.mips[0].bytes[0]^=1;break;
            case 17:wrong.avatar[0].pose.modelViewProjection[0]+=.01f;break;
            case 18:wrong.avatar[0].state.minimumAlpha=.3f;break;
            case 19:wrong.draws[0].mesh.state.colorWriteMasks[0]=0;break;
            case 20:wrong.draws[0].masked=false;break;
            case 21:wrong.mode=3;break;
            case 22:wrong.withPost=true;break;
            default:wrong.draws[0].mesh.image.mips[2].bytes.back()^=1;break;
            }
            require(!admissible(wrong,profile),"unauthorized geometry material state mip and alpha edits refuse");++checks;
        }
        const auto packet=faces::collect(variant);
        for(unsigned slot=0;slot<2;++slot) {
            const auto& owned=packet.simpleAttachment.textures()[packet.simpleAttachment.draws()[slot].textureIndex];
            require(shared::textureEqual(owned,authoredImage(profile,slot)),"actual collector owns the exact new alpha lanes and all unchanged material bytes");++checks;
            require(shared::textureEqual(baseline.draws[slot].mesh.image,original::authoredImage(profile,slot)),"original authored material factory remains unchanged");++checks;
        }
        auto repeated=variant;repeated.draws[1].mesh.image=repeated.draws[0].mesh.image;
        for(auto& draw:repeated.draws){draw.cutoff=0;draw.mesh.state.minimumAlpha=0;}
        const auto repeatedPacket=collectNoClip(repeated);repeated={};
        require(repeatedPacket.simpleAttachment.textures().size()==1&&repeatedPacket.simpleAttachment.draws()[0].textureIndex==0&&
            repeatedPacket.simpleAttachment.draws()[1].textureIndex==0&&repeatedPacket.simpleAttachmentAlphaMaskDrawMask==3&&
            repeatedPacket.simpleAttachmentStates[0].minimumAlpha==0&&repeatedPacket.simpleAttachmentStates[1].minimumAlpha==0&&
            shared::textureEqual(repeatedPacket.simpleAttachment.textures()[0],authoredImage(profile,0)),
            "repeated no-clip material deduplicates once while both MASK physical owners retain exact deep-owned bytes");++checks;
    }
    require(!admissible(authored(1),0)&&!admissible(authored(1),4),"the two already-covered MASK profiles are outside this additive stage");++checks;
    std::cout<<"PASS filtered MASK coverage v2 CPU "<<checks<<" checks cases=4 devices=0 GLContexts=0\n";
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
    return {{"schema","firedodo-impostor-filtered-coverage-capture-v2"},{"profile",profiles[profile]},
        {"masked",masked},{"rasterMode",1},{"baseLevel",2},{"maxLevel",2+*authoredImage(profile,0).lastMip},
        {"textures",textures},{"GLImageImports",0}};
}
template<class T> T load(const std::filesystem::path& path)
{
    const auto data=vertex::read(path,sizeof(T));require(data.size()==sizeof(T),"complete uncropped raw coverage plane");
    T result;std::memcpy(&result,data.data(),sizeof(result));return result;
}
inline json::object holeCensus(const Plane& masked,const std::array<float,pixels>& maskedDepth,
    const Plane& noClip,const std::array<float,pixels>& noClipDepth)
{
    std::array<json::array,2> uncut,retained,rejected;
    constexpr float bound=2.f/16777215.f;
    for(unsigned at=0;at<pixels;++at) {
        const auto& a=masked[at];const auto& b=noClip[at];
        for(const auto* value:{&a,&b}) {
            for(float lane:*value)require(std::isfinite(lane),"finite complete physical geometry witness");
            require((*value)[3]==0||(*value)[3]==1,"actual physical owner validity is exact");
            if((*value)[3]==0)require(*value==base::Pixel{},"non-owner geometry remains canonical zero");
            else require((*value)[2]>=1&&(*value)[2]<=16&&std::floor((*value)[2])==(*value)[2],"actual owner is one original physical triangle");
        }
        require(std::isfinite(maskedDepth[at])&&std::isfinite(noClipDepth[at])&&maskedDepth[at]>=0&&maskedDepth[at]<=1&&
            noClipDepth[at]>=0&&noClipDepth[at]<=1,"all actual source depth samples are retained");
        const float delta=maskedDepth[at]-noClipDepth[at];
        require(a[3]!=1||b[3]==1,"a masked owner cannot appear outside the actual no-clip geometry");
        if(b[3]!=1){require(std::abs(delta)<=bound,"outside no-clip geometry the original scene depth is unchanged");continue;}
        const bool same=a[3]==1&&a[2]==b[2];
        require(same?std::abs(delta)<=bound:delta>bound,"retained primitives keep depth; an alpha-rejected primitive exposes strictly farther depth");
        const auto slot=static_cast<unsigned>(b[2]-1)/8;uncut[slot].push_back(at);
        if(a[3]==1&&a[2]==b[2]&&std::abs(delta)<=bound)retained[slot].push_back(at);
        if((a[3]!=1||a[2]!=b[2])&&delta>bound)rejected[slot].push_back(at);
    }
    bool pass=true;json::array draws;
    for(unsigned slot=0;slot<2;++slot) {
        pass&=!uncut[slot].empty()&&!retained[slot].empty()&&!rejected[slot].empty();
        draws.push_back(json::object{{"physicalDraw",slot},{"noClipOwnerPixels",uncut[slot]},
            {"retainedOwnerPixels",retained[slot]},{"rejectedOwnerPixels",rejected[slot]}});
    }
    return {{"status",pass?"pass":"insufficient-actual-owner-or-hole-coverage"},{"perPhysicalDraw",draws},
        {"allSourcePixelsExamined",pixels},{"depthBound",bound},{"rejectionDepthOperator",">"},{"unclippedGeometryIsNativeInput",false}};
}
inline json::object originalInputs(raster::Files& files,unsigned profile)
{
    const auto source=original::authored(true,profile);const auto packet=faces::collect(source);
    json::array materials;
    for(unsigned slot=0;slot<2;++slot)materials.push_back(shared::snapshot(files,"slot"+std::to_string(slot)+"-original",source.draws[slot].mesh.image));
    return {{"schema","firedodo-impostor-filtered-coverage-original-inputs-v1"},{"caseName",original::name(true,profile)},
        {"family","MASK"},{"profile",profiles[profile]},{"rasterMode",1},{"attachmentInputs",faces::attachmentInputs(files,source,true)},
        {"materials",materials},{"sourceInputs",common::sourceInputs(files,packet)}};
}
inline json::object noClipWitness(raster::Files& files,const std::filesystem::path& maskedDirectory,const char* name,
    const mask::Case& originalCase,base::Oracle& stock,mask::StockPrograms& programs,post::PostOracle& forward,material::GLMaterial& observer)
{
    const bool indexed=std::strcmp(name,"baseline")!=0;
    auto noClip=originalCase;
    if(std::strcmp(name,"textureSwap")==0)std::swap(noClip.draws[0].mesh.image,noClip.draws[1].mesh.image);
    else if(std::strcmp(name,"repeatTexture0")==0)noClip.draws[1].mesh.image=noClip.draws[0].mesh.image;
    else require(std::strcmp(name,"baseline")==0,"only baseline and the original two palette controls have no-clip witnesses");
    for(auto& draw:noClip.draws){require(draw.masked,"no-clip witness keeps the original MASK shader family");draw.cutoff=0;draw.mesh.state.minimumAlpha=0;}
    const auto packet=collectNoClip(noClip);json::array cutoffs;
    for(const auto& state:packet.simpleAttachmentStates)cutoffs.push_back(state.minimumAlpha);
    require(packet.simpleAttachmentAlphaMaskDrawMask==3,"cutoff zero remains a pair of actual MASK source draws");
    json::array samplerDraws;
    programs.samplerObjectObserver=[&](const mask::StockPrograms::SamplerObjectObservation& value){samplerDraws.push_back(original::samplerObservation(value));};
    base::GlTargets target(stock,true);
    const auto image=mask::reference(observer,target,mask::render(stock,programs,forward,target,noClip,indexed));
    programs.samplerObjectObserver={};
    mask::MaskGeometryOracle geometry(programs,target,noClip.draws);
    const std::string stem=indexed?std::string("control-")+name:"gl";
    const auto maskedOwners=load<Plane>(maskedDirectory/(stem+"-geometry.f32"));
    const auto maskedDepth=load<std::array<float,pixels>>(maskedDirectory/(indexed?stem+"-depth.f32":"gl-nonindexed-depth.f32"));
    require(image.depth.size()==pixels,"no-clip depth is a whole original source plane");
    std::array<float,pixels> noClipDepth{};std::copy(image.depth.begin(),image.depth.end(),noClipDepth.begin());
    const auto savedGL=material::save(files,"gl",image);
    const auto savedGeometry=common::raw(files,"geometry.f32",geometry.owners.data(),sizeof(geometry.owners));
    const auto census=holeCensus(maskedOwners,maskedDepth,geometry.owners,noClipDepth);
    require(samplerDraws.size()==2,"both actual no-clip MASK sampler submissions are observed");
    json::array sourceTextures,sourceDrawTextureIndices;
    for(unsigned at=0;at<packet.simpleAttachment.textures().size();++at)
        sourceTextures.push_back(shared::snapshot(files,"owned-texture"+std::to_string(at),packet.simpleAttachment.textures()[at]));
    for(const auto& draw:packet.simpleAttachment.draws())sourceDrawTextureIndices.push_back(draw.textureIndex);
    return {{"schema","firedodo-impostor-filtered-coverage-no-clip-v2"},{"name",name},{"indexed",indexed},
        {"attachmentInputs",faces::attachmentInputs(files,noClip,true)},{"sourceInputs",common::sourceInputs(files,packet)},
        {"sourceAlphaMaskDrawMask",packet.simpleAttachmentAlphaMaskDrawMask},{"sourceCutoffs",cutoffs},
        {"sourceTextureCount",packet.simpleAttachment.textures().size()},{"sourceDrawTextureIndices",sourceDrawTextureIndices},{"sourceTextures",sourceTextures},
        {"GL",savedGL},{"GLGeometry",savedGeometry},
        {"sourceSamplerDraws",samplerDraws},{"holeCensus",census},{"nativeGenerationExecuted",false}};
}
inline void gpu(const std::filesystem::path& output)
{
    raster::Files files(output);files.complete=true;
    auto artifacts=shared::sourceClosure(files,"indra/newview/tests/firedodo_native_impostor_filtered_coverage_test.cpp",
        "scripts/test_native_impostor_filtered_coverage.ps1");
    raster::Files stockFiles(output/"stock-source-closure");stockFiles.complete=true;
    auto stockArtifacts=faces::sourceClosure(stockFiles);
    for(auto& entry:stockArtifacts){auto& declaration=entry.value().as_object();const auto& path=declaration.at("path").as_string();
        declaration["path"]="stock-source-closure/"+std::string(path.data(),path.size());}
    vertex::GLContext context;vertex::GLReplay identity;
    vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(helpers::observeGL,nullptr);
    glEnable(GL_DEBUG_OUTPUT);glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    base::Oracle stock;mask::StockPrograms programs(stock);programs.separateSamplerObjects=true;programs.extendedAttachmentSampling=true;
    post::PostOracle forward;material::GLMaterial observer(stock);raster::NativeRaster native(identity.luid);helpers::retainedDebug=native.info;
    material::status(native.info->SetMessageCountLimit(100000),"retain every unfiltered coverage diagnostic");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=native.info.Get();
    mesh_spatial_test::diagnosticDevice=native.device.Get();mesh_spatial_test::diagnosticQueue=native.queue.Get();
    json::array cases;unsigned numericalFailures=0,coverageFailures=0;
    for(unsigned profile:selectedProfiles) {
        raster::Files current(output/name(profile));current.complete=true;
        const auto selectedCase=authored(profile);require(admissible(selectedCase,profile),"only exact predeclared v2 inputs reach any rendering API");
        raster::Files oldFiles(current.directory/"original-inputs");oldFiles.complete=true;
        const auto oldRecord=originalInputs(oldFiles,profile);const auto oldText=json::serialize(oldRecord);oldFiles.write("report.json",oldText.data(),oldText.size());
        json::object captured;json::array samplerDraws;
        programs.samplerObjectObserver=[&](const mask::StockPrograms::SamplerObjectObservation& value){samplerDraws.push_back(original::samplerObservation(value));};
        auto measured=faces::run(current,stock,programs,forward,observer,native,true,1,
            [&](bool masked,unsigned,std::array<SkyTextureSnapshot,2>& images){captured=capture(current,programs,masked,profile,images);return true;},
            [&](bool,unsigned,const char* stage,const std::array<SkyTextureSnapshot,2>& images){
                for(unsigned slot=0;slot<2;++slot){require(shared::textureEqual(images[slot],authoredImage(profile,slot)),"actual source and retired snapshots own the exact v2 alpha changes");
                    captured.at("textures").as_array()[slot].as_object()[stage]=shared::snapshot(current,"slot"+std::to_string(slot)+"-"+stage,images[slot]);}},&selectedCase);
        programs.samplerObjectObserver={};require(samplerDraws.size()==10,"all ten original and physical-control GL material submissions are retained");
        const auto captureText=json::serialize(captured);current.write("capture.json",captureText.data(),captureText.size());
        measured["authoredFixtureVersion"]=2;measured["originalCaseIdentity"]=original::name(true,profile);measured["samplingProfile"]=profiles[profile];
        measured["sourceSamplerDraws"]=samplerDraws;
        measured["originalInputs"]=material::proof("original-inputs/report.json",vertex::read(oldFiles.directory/"report.json",2u*1024u*1024u));
        measured["alphaMutation"]=mutation(profile);
        measured["samplingWitness"]=material::proof("capture.json",vertex::read(current.directory/"capture.json",2u*1024u*1024u));
        json::array witnesses;bool coveragePass=true;
        for(const char* label:{"baseline","textureSwap","repeatTexture0"}) {
            const auto directory=std::string("no-clip-")+label;raster::Files witnessFiles(current.directory/directory);witnessFiles.complete=true;
            const auto record=noClipWitness(witnessFiles,current.directory,label,selectedCase,stock,programs,forward,observer);
            coveragePass&=record.at("holeCensus").as_object().at("status").as_string()=="pass";
            const auto text=json::serialize(record);witnessFiles.write("report.json",text.data(),text.size());
            witnesses.push_back(json::object{{"name",label},{"report",material::proof(directory+"/report.json",vertex::read(witnessFiles.directory/"report.json",2u*1024u*1024u))}});
        }
        measured["noClipWitnesses"]=witnesses;coverageFailures+=!coveragePass;
        base::GlTargets baselineTarget(stock,true);
        const auto baseline=mask::reference(observer,baselineTarget,mask::render(stock,programs,forward,baselineTarget,selectedCase,false));
        json::array samplingControls;
        const auto samplingControl=[&](const char* label,mask::Case wrong,bool positive=true){
            base::GlTargets target(stock,true);const auto value=mask::reference(observer,target,mask::render(stock,programs,forward,target,wrong,false));
            const auto difference=mask::different(baseline,value);
            samplingControls.push_back(json::object{{"name",label},{"GL",material::save(current,std::string("sampling-control-")+label,value)},{"differencePixels",difference}});
            require(positive?difference>0:difference==0,"unchanged sampling significance and physical mip rebase invariance controls");};
        auto wrong=selectedCase;for(auto& draw:wrong.draws){draw.mesh.image.filter=SkyTextureFilter::Point;draw.mesh.image.revision=skyTextureContentRevision(draw.mesh.image);}
        samplingControl("wrong-filter",wrong);
        programs.extendedAttachmentBaseOverride=0;samplingControl("wrong-base",selectedCase,profile==3);programs.extendedAttachmentBaseOverride=-1;
        programs.extendedAttachmentMaxOverride=2;samplingControl("wrong-max-mip",selectedCase);programs.extendedAttachmentMaxOverride=-1;
        if(profile==3){programs.forceNearestMagnification=true;samplingControl("wrong-mag-only",selectedCase);programs.forceNearestMagnification=false;}
        if(profile==5){wrong=selectedCase;for(auto& draw:wrong.draws){draw.mesh.image.format=SkyTextureFormat::LinearRGBA8;draw.mesh.image.revision=skyTextureContentRevision(draw.mesh.image);}
            samplingControl("wrong-srgb-decode",wrong);}
        measured["samplingControls"]=samplingControls;
        const auto text=json::serialize(measured);current.write("report.json",text.data(),text.size());
        numericalFailures+=measured.at("technicalStatus").as_string()!="pass";
        cases.push_back(json::object{{"name",name(profile)},{"report",material::proof(name(profile)+"/report.json",vertex::read(current.directory/"report.json",2u*1024u*1024u))}});
        std::cout<<"MEASURE filtered MASK coverage v2 "<<name(profile)<<" numerical="<<measured.at("technicalStatus").as_string()<<" coverage="<<(coveragePass?"pass":"fail")<<'\n';
    }
    const auto messages=helpers::debugMessages();json::array errors;
    for(unsigned at=0;at<64;++at){const auto error=glGetError();if(error==GL_NO_ERROR)break;errors.push_back(error);if(at==63)helpers::glRetentionFailure=true;}
    const bool passed=!numericalFailures&&!coverageFailures&&messages.empty()&&!helpers::glCorrectnessIssues&&!helpers::glRetentionFailure&&errors.empty();
    json::array profileNames;for(unsigned profile:selectedProfiles)profileNames.push_back(profiles[profile]);
    const json::object report{{"schema","firedodo-impostor-filtered-coverage-gpu-v2"},{"technicalStatus",passed?"pass":"fail"},
        {"authoredFixtureVersion",2},{"originalFixtureRetained",true},{"priorInputOutputsRewritten",false},{"caseCount",4},{"cases",cases},
        {"numericalFailures",numericalFailures},{"coverageFailures",coverageFailures},{"sourceArtifacts",artifacts},{"stockSourceArtifacts",stockArtifacts},
        {"profiles",profileNames},{"rasterModes",json::array{1}},{"sourceMode3Measured",false},{"indexedBatchCoverageMeasured",false},
        {"productionAdmissionGateExercised",false},{"liveViewerParityMeasured",false},{"fullSceneParityStatus","not-measured"},
        {"GLImageImports",0},{"renderedImageInputs",0},{"allOriginalPixelsCompared",true},{"originalTolerancesRetained",true},
        {"croppedPixels",0},{"excludedPixels",0},{"samePhysicalAdapterByLuid",true},{"adapterLuidLow",identity.luid.LowPart},
        {"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},{"unfilteredD3D12Messages",messages},
        {"unfilteredGLMessages",helpers::glMessages()},{"GLGetErrors",errors},{"GLCorrectnessIssues",helpers::glCorrectnessIssues},
        {"GLDriverPerformanceObservations",helpers::glDriverPerformance},{"GLNotifications",helpers::glOtherNotifications},{"GLRetentionFailure",helpers::glRetentionFailure},
        {"GLClassification","error/undefined/high/other-nonnotification-warning fail; low-or-medium performance observations retained"}};
    const auto text=json::serialize(report);files.write("report.json",text.data(),text.size());helpers::retainedDebug.Reset();
    require(passed,"four additive MASK coverage cases retain all original bounds and actual physical owners/holes");
    std::cout<<"PASS filtered MASK coverage v2 GPU cases=4 actualCacheGenerations=4 consumerPairs=8 noClipWitnesses=12 allPixelsPerWitness=256 GLImageImports=0\n";
}
}
