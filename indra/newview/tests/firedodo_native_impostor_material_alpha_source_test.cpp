// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma push_macro("main")
#undef main
#define main firedodoMaterialAlphaUnusedMain
#include "firedodo_native_impostor_alpha_post_source_test.cpp"
#undef main
#pragma pop_macro("main")

namespace impostor_material_alpha_source_test
{
using namespace firedodo_native;
namespace old=impostor_alpha_post_source_test;
namespace base=impostor_legacy_source_test;
static unsigned checks=0;
static void need(bool value,const char* label){++checks;if(!value){std::cerr<<"FAIL "<<label<<std::endl;std::exit(1);}}
static ImpostorMaterialAlphaLighting lighting()
{
    ImpostorMaterialAlphaLighting value;value.enabled=true;value.lighting.classicMode=1;
    for(unsigned face=0;face<6;++face){auto& image=value.skyFaces[face];image=base::image(12001);image.revision=17;
        image.mips[0].width=image.mips[0].height=64;image.mips[0].bytes.assign(64u*64u*4u,std::uint8_t(24+face*20));
        image.filter=SkyTextureFilter::Linear;image.u=image.v=SkyTextureWrap::Clamp;image.format=SkyTextureFormat::LinearRGBA8;image.lastMip=0;}
    value.brdf=base::image(12002);value.legacyLightFunc=base::image(12003);
    auto& lookup=value.legacyLightFunc;lookup.format=SkyTextureFormat::LinearRGBA32F;lookup.filter=SkyTextureFilter::Point;lookup.u=lookup.v=SkyTextureWrap::Clamp;lookup.lastMip=0;
    const float scalar=.25f;lookup.mips[0].bytes.resize(lookup.mips[0].width*lookup.mips[0].height*16);
    for(std::size_t at=0;at<lookup.mips[0].bytes.size();at+=4)std::memcpy(lookup.mips[0].bytes.data()+at,&scalar,4);
    value.reflectionProbeAmbiance=.2f;return value;
}
static ImpostorMaterialSourcePacket packet(unsigned legacyModes=4,bool includePbr=true,bool includeOld=true)
{
    auto source=includeOld?old::packet(2):ImpostorMaterialSourcePacket{};
    if(!includeOld){source.depthCamera=base::camera();source.nodes={{1001,1,ImpostorMeshSourceNode::noParent,0},{1002,1,0,0}};
        source.census.complete=true;source.census.rootCount=1;source.census.nodeCount=2;}
    auto vertices=base::vertices();const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    auto image=base::image(12101);
    std::array<PbrMeshVertex,4> pbrVertices{};for(std::size_t at=0;at<4;++at){pbrVertices[at].position=vertices[at].position;
        pbrVertices[at].normal=vertices[at].normal;pbrVertices[at].tangent={{1,0,0,-1}};pbrVertices[at].weights=vertices[at].weights;pbrVertices[at].uv=vertices[at].uv[0];pbrVertices[at].color={{128,200,91,0}};}
    for(unsigned sweep=0;sweep<2;++sweep){auto& post=source.alphaPost[sweep];post.litInputs=lighting();post.witnessedPhases.fill(true);
        std::vector<LegacyAlphaDrawSource> legacy;std::vector<PbrAlphaDrawSource> pbr;
        post.legacyView.width=post.legacyView.height=16;if(includePbr)post.pbrView.width=post.pbrView.height=16;
        post.physical.clear();post.events.clear();source.census.alphaPhaseRuns[sweep]={};
        for(unsigned phase=0;phase<2;++phase){const bool rigged=phase==0;
            const auto add=[&](ImpostorMaterialAlphaBank bank,std::size_t draw){post.events.push_back({bank,draw});const Id serial=post.physical.size()+1;
                post.physical.push_back({serial,std::uint32_t(7+serial*9),6,post.events.size()-1,1,1});
                ++source.census.alphaPhaseRuns[sweep][phase];return serial;};
            if(includeOld){const auto serial=add(ImpostorMaterialAlphaBank::Simple,phase);auto& proof=post.draws[phase];proof.physicalSerial=serial;proof.firstIndex=post.physical.back().firstIndex;}
            for(unsigned mode=0;mode<legacyModes;++mode){const auto serial=add(ImpostorMaterialAlphaBank::Legacy,legacy.size());LegacyAlphaDrawSource draw;
                draw.resource=13001+legacy.size();draw.revision=1;draw.vertices=vertices.data();draw.vertexCount=4;draw.indices=indices.data();draw.indexCount=6;
                draw.skinned=rigged;draw.hasLights=true;draw.state.waterPlane={{0,0,1,3}};draw.state.depthWrite=rigged || sweep==1;
                draw.material.hasNormalMap=(mode&1u)!=0;draw.material.hasSpecularMap=(mode&2u)!=0;draw.material.specularColor={{.3f,.4f,.5f,.6f}};draw.material.envIntensity=.25f;
                draw.textures={{&image,&image,&image}};legacy.push_back(draw);post.legacyView.matrices.push_back(base::pose(rigged));
                post.legacyDraws.push_back({1,serial,post.physical.back().firstIndex,6});++source.nodes[1].physicalDraws;
            }
            if(includePbr){const auto serial=add(ImpostorMaterialAlphaBank::Pbr,pbr.size());PbrAlphaDrawSource draw;
                draw.resource=14001+pbr.size();draw.revision=1;draw.vertices=pbrVertices.data();draw.vertexCount=4;draw.indices=indices.data();draw.indexCount=6;
                draw.skinned=rigged;draw.hasLights=true;draw.state.waterPlane={{0,0,1,3}};draw.state.depthWrite=rigged || sweep==1;
                draw.material.emissiveEnabled=true;draw.material.emissiveColor={{.4f,.2f,.1f}};draw.material.metallicFactor=.4f;draw.material.roughnessFactor=.6f;
                draw.textures={{&image,&image,&image,&image}};pbr.push_back(draw);post.pbrView.matrices.push_back(base::pose(rigged));
                post.pbrDraws.push_back({1,serial,post.physical.back().firstIndex,6});++source.nodes[1].physicalDraws;
            }
        }
        need(post.legacy.capture({801,1,15001+sweep,1},legacy.data(),legacy.size())==GrassCheck::Ready,"all four forward legacy BLEND normal/spec modes own static and110joint geometry");
        if(includePbr)need(post.pbr.capture({801,1,16001+sweep,1},pbr.data(),pbr.size())==GrassCheck::Ready,"PBR BLEND owns four independent roles and zero vertex alpha without a mask cutoff");
        source.census.alphaPhysicalDraws[sweep]=post.physical.size();source.census.alphaNativeRuns[sweep]=post.runCount();source.census.alphaPhysicalNodeMemberships[sweep]=post.physical.size();
    }return source;
}
static std::uint64_t expectedBytes(const ImpostorMaterialSourcePacket& source)
{
    std::uint64_t bytes=old::expectedBytes(source);
    const auto image=[&](const SkyTextureSnapshot& texture){bytes+=texture.mips.size()*sizeof(SkyTextureMip);for(const auto& mip:texture.mips)bytes+=mip.bytes.size();};
    const auto bank=[&](const auto& value,const GrassFrameView& view,const auto& proofs,std::size_t vertexSize,std::size_t drawSize){
        bytes+=value.vertices().size()*vertexSize+value.indices().size()*sizeof(std::uint32_t)+value.draws().size()*drawSize;
        bytes+=value.textures().size()*sizeof(SkyTextureSnapshot)+value.samplerTextureIndices().size()*sizeof(std::uint32_t);
        for(const auto& texture:value.textures())image(texture);bytes+=view.matrices.size()*sizeof(GrassDrawMatrices);
        for(const auto& pose:view.matrices)bytes+=pose.skin.joints.size()*sizeof(std::array<float,12>);
        bytes+=proofs.size()*sizeof(ImpostorMaterialLitAlphaDraw);
    };
    for(const auto& post:source.alphaPost){bank(post.legacy,post.legacyView,post.legacyDraws,sizeof(LegacyMaterialVertex),sizeof(LegacyAlphaDraw));
        bank(post.pbr,post.pbrView,post.pbrDraws,sizeof(PbrMeshVertex),sizeof(PbrAlphaDraw));bytes+=post.events.size()*sizeof(ImpostorMaterialAlphaEvent);
        for(const auto& face:post.litInputs.skyFaces)image(face);image(post.litInputs.brdf);image(post.litInputs.legacyLightFunc);}
    return bytes;
}
static void run()
{
    auto source=packet();need(source.valid(),"all10 lit skin/modes interleave old ordinary/fullbright in each exact rigged/static source traversal");
    need(source.allRunCount()==24 && source.allPhysicalDraws()==24,"lit families share original global physical/native limits");
    auto pure=packet(4,true,false);need(pure.valid()&&pure.frame()==801&&pure.alphaPost[0].runCount()==10,"pure lit source does not require dummy old alpha geometry");
    for(float ambiance:{0.f,1.f,4.f,10.f}) {auto value=source;for(auto& post:value.alphaPost)post.litInputs.reflectionProbeAmbiance=ambiance;
        need(value.valid(),"complete mixed lit source admits stock unclamped class2 ambiance through10 in both physical sweeps");}
    for(float ambiance:{-.01f,10.01f,std::numeric_limits<float>::quiet_NaN()}) {auto value=source;value.alphaPost[0].litInputs.reflectionProbeAmbiance=ambiance;
        need(!value.valid(),"out-of-range or nonfinite class2 ambiance cannot publish a lit material source");}
    std::uint64_t bytes=0,oldBytes=0;need(source.dynamicBytes(bytes)&&old::packet(2).dynamicBytes(oldBytes)&&bytes>oldBytes+2*source.alphaPost[0].litInputs.textureBytes(),"CPU sky/LUT payloads plus typed geometry/poses/tapes are fully charged");
    need(bytes==expectedBytes(source),"all original face/LUT mip metadata and typed snapshot copies are charged exactly once");
    need(source.alphaPost[0].litInputs.textureCount()==3&&source.alphaPost[0].textureCount()==6,"one CPU cube plus two LUT owners count toward unchanged32 image cap");
    auto exactCap=source;impostor_fullbright_post_source_test::addPost(exactCap,10,false,true);
    need(exactCap.valid(),"both copied CPU cubes and four original LUT copies fit only within the existing exact32 owner cap");
    auto overCap=source;impostor_fullbright_post_source_test::addPost(overCap,11,false,true);
    need(!overCap.valid(),"lighting inputs cannot be hidden outside the existing32 texture cap");
    for(unsigned sweep=0;sweep<2;++sweep)for(std::size_t at=0;at<source.alphaPost[sweep].runCount();++at)
        need(source.alphaEventTriangleBase(sweep,at)==1+std::uint32_t(2*(at+sweep*source.alphaPost[sweep].runCount())),"every original triangle uses globally ordered mixed-family ownership");
    for(unsigned mutation=0;mutation<18;++mutation){auto bad=source;auto& post=bad.alphaPost[0];switch(mutation){
        case 0:post.litInputs.enabled=false;break;case 1:post.litInputs.skyFaces[0].resource++;break;case 2:post.litInputs.skyFaces[2].revision++;break;
        case 3:post.litInputs.skyFaces[3].format=SkyTextureFormat::SRGBA8;break;case 4:post.litInputs.skyFaces[1].mips.clear();break;
        case 5:post.litInputs.lighting.preExposure=2;break;case 6:post.litInputs.brdf={};break;case 7:post.litInputs.legacyLightFunc={};break;
        case 8:post.events.clear();break;case 9:std::swap(post.events.front(),post.events.back());break;case 10:post.events[1].draw=100;break;
        case 11:post.legacyDraws[0].physicalSerial++;break;case 12:post.pbrDraws[0].node=99;break;
        case 13:const_cast<PbrAlphaDraw&>(post.pbr.draws()[0]).material.alphaMask=true;break;
        case 14:const_cast<LegacyAlphaDraw&>(post.legacy.draws()[0]).state.colorWriteMask=7;break;
        case 15:const_cast<LegacyAlphaDraw&>(post.legacy.draws()[0]).hasLights=false;break;
        case 16:post.pbrView.matrices[0].skin.joints.resize(2);break;default:post.litInputs.reflectionProbeAmbiance=std::numeric_limits<float>::infinity();break;
    }need(!bad.valid(),"unwitnessed, reordered, cutout, foreign-owner or incomplete lit source fails closed");}
    for(bool pbr:{false,true}){const auto& shader=pbr?nativeImpostorPbrAlphaShader():nativeImpostorLegacyAlphaShader();
        need(shader.find("sourceMetadata.y*.25")!=std::string::npos&&shader.find("output.geometry=valid?")!=std::string::npos,"exact class2 ambient fallback and original triangle metadata are present");
        for(bool pixel:{false,true}){Microsoft::WRL::ComPtr<ID3DBlob> code,error;auto hr=D3DCompile(shader.data(),shader.size(),"impostor-material-alpha-source-cpu",nullptr,nullptr,pixel?"ps":"vs",pixel?"ps_5_1":"vs_5_1",D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&error);
            if(FAILED(hr)&&error)std::cerr.write(static_cast<const char*>(error->GetBufferPointer()),std::streamsize(error->GetBufferSize()));need(SUCCEEDED(hr)&&code,"actual Legacy/PBR source shaders compile without device or GL context");}}
    need(old::packet().valid(),"historical alpha profile needs no lit inputs or extra phase witnesses");
    auto hidden=old::packet();hidden.alphaPost[0].litInputs=lighting();need(!hidden.valid()&&hidden.dynamicBytes(bytes),"unused lighting payloads are rejected but still charged");
    std::cout<<"PASS material alpha impostor source CPU "<<checks<<" checks devices=0 GLContexts=0"<<std::endl;
}
}
int main(){impostor_material_alpha_source_test::run();return 0;}
