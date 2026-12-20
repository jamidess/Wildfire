// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma push_macro("main")
#undef main
#define main firedodoFullbrightPostUnusedLegacyMain
#include "firedodo_native_impostor_legacy_source_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_impostor.h"

namespace impostor_fullbright_post_source_test
{
using namespace firedodo_native;
namespace base=impostor_legacy_source_test;
static unsigned checks=0;
static void need(bool value,const char* label){++checks;if(!value){std::cerr<<"FAIL "<<label<<std::endl;std::exit(1);}}
static void addPost(ImpostorMaterialSourcePacket& result,unsigned count=4,bool cross=false,bool unique=false)
{
    const auto original=base::vertices();std::array<FullbrightVertex,4> mesh{};
    for(std::size_t at=0;at<mesh.size();++at){mesh[at].position=original[at].position;mesh[at].uv=original[at].uv[0];mesh[at].weights=original[at].weights;mesh[at].color={{153,204,89,128}};}
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    for(unsigned sweep=0;sweep<2;++sweep){auto& post=result.fullbrightPost[sweep];post.witnessedPhases.fill(true);post.view.width=post.view.height=16;
        std::vector<unsigned> phases;for(unsigned at=0;at<count;++at)phases.push_back(at*4/count);if(cross)phases.insert(phases.begin(),phases.front());
        std::vector<SkyTextureSnapshot> images;for(std::size_t at=0;at<(unique?phases.size():1);++at)images.push_back(base::image(8501+sweep*100+at));
        std::vector<FullbrightDrawSource> sources;Id serial=0;
        for(std::size_t at=0;at<phases.size();++at){const auto phase=phases[at];FullbrightDrawSource draw;draw.resource=8701+at;draw.revision=1;
            draw.vertices=mesh.data();draw.vertexCount=mesh.size();draw.indices=indices.data();draw.indexCount=indices.size();draw.texture=&images[unique?at:0];
            draw.skinned=(phase&1)!=0;draw.state.alphaMask=phase>=2;draw.state.blendEnabled=!draw.state.alphaMask;draw.state.minimumAlpha=draw.state.alphaMask?.5f:0;
            draw.textureMatrix[3]=.25f;draw.textureMatrix[7]=-.125f;sources.push_back(draw);post.view.matrices.push_back(base::pose(draw.skinned));
            const bool second=cross&&at==1;if(!second)++serial;
            const auto node=static_cast<std::uint16_t>(cross&&at==0?0:1);const auto first=second?13u:static_cast<std::uint32_t>(7+at*18);
            post.draws.push_back({node,serial,first,6});++result.census.fullbrightPhaseRuns[sweep][phase];
            if(!second){const auto members=cross&&at==0?2u:1u;post.physical.push_back({serial,first,6*members,at,members,members});
                if(members==2){++result.nodes[0].physicalDraws;++result.nodes[1].physicalDraws;}else ++result.nodes[node].physicalDraws;}
        }
        need(post.snapshot.capture({801,1,8901+sweep,1},sources.data(),sources.size())==GrassCheck::Ready,"post snapshot deep owns raw UV, byte color, static/110-joint modes and images");
        result.census.fullbrightPhysicalDraws[sweep]=post.physical.size();result.census.fullbrightNativeRuns[sweep]=post.draws.size();
        result.census.fullbrightCrossNodePhysicalDraws[sweep]=cross?1:0;result.census.fullbrightPhysicalNodeMemberships[sweep]=post.physical.size()+(cross?1:0);
    }
}
static ImpostorMaterialSourcePacket packet(unsigned count=4,bool cross=false,bool unique=false)
{
    ImpostorMaterialSourcePacket result;result.depthCamera=base::camera();result.nodes={{1001,1,ImpostorMeshSourceNode::noParent,0},{1002,1,0,0}};
    result.census.complete=true;result.census.rootCount=1;result.census.nodeCount=2;addPost(result,count,cross,unique);return result;
}
static std::uint64_t expectedBytes(const ImpostorMaterialSourcePacket& source)
{
    auto result=base::expectedBytes(source);
    for(const auto& post:source.fullbrightPost){const auto& bank=post.snapshot;
        result+=bank.vertices().size()*sizeof(FullbrightVertex)+bank.indices().size()*sizeof(std::uint32_t)+bank.draws().size()*sizeof(FullbrightDraw)+bank.states().size()*sizeof(FullbrightDrawState);
        result+=bank.textures().size()*sizeof(SkyTextureSnapshot)+bank.samplerTextureIndices().size()*sizeof(std::uint32_t);
        for(const auto& image:bank.textures()){result+=image.mips.size()*sizeof(SkyTextureMip);for(const auto& mip:image.mips)result+=mip.bytes.size();}
        result+=post.view.matrices.size()*sizeof(GrassDrawMatrices);for(const auto& pose:post.view.matrices)result+=pose.skin.joints.size()*sizeof(std::array<float,12>);
        result+=post.draws.size()*sizeof(ImpostorMaterialFullbrightDraw)+post.physical.size()*sizeof(ImpostorMaterialFullbrightPhysical);
    }return result;
}
static void run()
{
    const auto& shader=nativeImpostorFullbrightPostShader();
    for(bool pixel:{false,true}){Microsoft::WRL::ComPtr<ID3DBlob> bytecode,error;
        const auto hr=D3DCompile(shader.data(),shader.size(),"impostor-fullbright-post-source-cpu",nullptr,nullptr,pixel?"ps":"vs",pixel?"ps_5_1":"vs_5_1",D3DCOMPILE_ENABLE_STRICTNESS,0,&bytecode,&error);
        if(FAILED(hr)&&error)std::cerr.write(static_cast<const char*>(error->GetBufferPointer()),static_cast<std::streamsize>(error->GetBufferSize()));
        need(SUCCEEDED(hr)&&bytecode&&bytecode->GetBufferSize()>0,"real source-only five-MRT canonical fullbright shader compiles with zero devices/GL contexts");}
    auto source=packet();need(source.valid()&&source.frame()==801&&source.hasFullbrightPost(),"pure fullbright Material owns both real post traversals without a deferred attachment bank");
    need(source.events.empty()&&source.physical.empty()&&source.census.nativeRuns==0&&source.census.staticRuns==0,"post tapes preserve historical deferred tape and census semantics");
    need(source.allRunCount()==8&&source.allPhysicalDraws()==8,"global budgets include both post sweeps");
    for(unsigned sweep=0;sweep<2;++sweep)for(std::size_t at=0;at<4;++at)need(source.fullbrightTriangleBase(sweep,at)==1+sweep*8+at*2,"every post triangle has a unique global primitive owner");
    need(!source.fullbrightTriangleBase(2,0)&&!source.fullbrightTriangleBase(0,4),"out of range post triangle queries fail closed");
    std::uint64_t bytes=0;need(source.dynamicBytes(bytes)&&bytes==expectedBytes(source),"every post image, mip, sampler, pose, joint, proof and physical span is charged exactly");
    auto cross=packet(4,true);need(cross.valid()&&cross.census.fullbrightCrossNodePhysicalDraws[0]==1,"indexed cross-node split shares exactly one physical call in each sweep");
    auto swizzled=cross;for(auto& post:swizzled.fullbrightPost)const_cast<FullbrightDrawState&>(post.snapshot.states()[1]).textureSwizzle={{6405,6404,6403,1}};
    need(swizzled.valid(),"selected indexed images may have distinct swizzles inside one physical invocation");
    need(!sameImpostorFullbrightState(swizzled.fullbrightPost[0].snapshot.states()[0],swizzled.fullbrightPost[0].snapshot.states()[1])&&
        sameImpostorFullbrightPhysicalState(swizzled.fullbrightPost[0].snapshot.states()[0],swizzled.fullbrightPost[0].snapshot.states()[1]),"exact observed state still distinguishes swizzle while physical equality omits only selected-image swizzle");
    const_cast<FullbrightDrawState&>(swizzled.fullbrightPost[0].snapshot.states()[1]).minimumAlpha=.25f;
    need(!swizzled.valid(),"different selected images never waive physical cutoff equality");
    auto mixed=base::packet({0,1,2,12,13,14});base::addMixedBanks(mixed);addPost(mixed);
    need(mixed.valid()&&mixed.fullbrightTriangleBase(0,0)==1+2*mixed.events.size(),"all deferred families and both fullbright traversals share common depth and triangle namespace");
    need(mixed.dynamicBytes(bytes)&&bytes==expectedBytes(mixed),"global mixed bank byte count includes fullbright post ownership");
    auto maximum=packet(32);need(maximum.valid()&&maximum.allRunCount()==64,"exact global 64-run/two-sweep boundary passes");
    auto tooMany=packet(33);need(!tooMany.valid(),"two individually bounded post banks cannot bypass global draw cap");
    auto textureMaximum=packet(16,false,true);need(textureMaximum.valid(),"exact32 image references across both sweeps pass");
    auto textureOverflow=packet(17,false,true);need(!textureOverflow.valid(),"two post snapshots cannot bypass global32 texture budget");
    for(unsigned mutation=0;mutation<33;++mutation){auto bad=cross;auto& post=bad.fullbrightPost[0];auto& state=const_cast<FullbrightDrawState&>(post.snapshot.states()[0]);switch(mutation){
        case 0:bad.census.complete=false;break;case 1:post.witnessedPhases[0]=false;break;case 2:post.witnessedPhases[3]=false;break;
        case 3:bad.fullbrightPost[1]={};break;case 4:post.physical.clear();break;case 5:post.draws[0].node=2;break;
        case 6:post.draws[1].node=0;break;case 7:post.draws[1].physicalSerial=2;break;case 8:++post.draws[1].firstIndex;break;
        case 9:post.draws[0].indexCount=3;break;case 10:post.physical[0].drawCount=1;break;case 11:post.physical[0].nodeCount=1;break;
        case 12:post.physical[1].serial=1;break;case 13:post.physical[0].firstDraw=1;break;case 14:post.physical[0].firstIndex=(std::numeric_limits<std::uint32_t>::max)();break;
        case 15:++bad.nodes[0].physicalDraws;break;case 16:++bad.census.fullbrightNativeRuns[0];break;case 17:++bad.census.fullbrightPhysicalDraws[1];break;
        case 18:++bad.census.fullbrightPhaseRuns[0][0];break;case 19:bad.census.fullbrightCrossNodePhysicalDraws[0]=0;break;
        case 20:post.view.width=32;break;case 21:post.view.clear[0]=1;break;case 22:post.view.matrices[0].modelViewProjection[0]=2;break;
        case 23:post.view.matrices[2].skin.joints.resize(2);break;case 24:state.colorWriteMask=0;break;case 25:state.colorWriteMask=15;break;
        case 26:state.blendEnabled=false;break;case 27:state.blendDestination=1;break;case 28:state.depthFunction=0x0201;break;
        case 29:state.depthTest=false;break;case 30:state.minimumAlpha=std::numeric_limits<float>::quiet_NaN();break;
        case 31:const_cast<FullbrightDrawState&>(post.snapshot.states()[1]).frontFace=0x0900;break;
        default:const_cast<FullbrightDraw&>(post.snapshot.draws()[1]).textureMatrix[3]=.75f;break;
    }need(!bad.valid(),"actual post state, phase witnesses, physical intervals, memberships and census must all agree");}
    auto noWrite=source;for(auto& post:noWrite.fullbrightPost)for(auto& state:const_cast<std::vector<FullbrightDrawState>&>(post.snapshot.states()))state.depthWrite=false;
    need(noWrite.valid(),"observed no-depth-write post draws remain representable and preserve prior metadata owner");
    auto hidden=source;hidden.fullbrightPost[0].snapshot.clear();need(!hidden.valid()&&!hidden.neutral(),"malformed nonneutral post payload receives no valid source permission");
    need(hidden.dynamicBytes(bytes)&&bytes==expectedBytes(hidden),"hidden invalid post views and tapes remain charged before admission");
    auto old=base::packet({0});need(old.valid()&&!old.hasFullbrightPost(),"historical deferred Material fixture remains valid without new phase witnesses");
    ImpostorGenerationSource envelope;envelope.variant=ImpostorSourceVariant::Material;envelope.identity={901,902,1,903};envelope.census.complete=true;envelope.materialSource=source;
    need(envelope.valid()&&envelope.materialPlaneCount()==4,"fullbright-only Material uses the existing owned four-plane generation envelope");
    envelope.variant=ImpostorSourceVariant::Legacy;need(!envelope.valid(),"historical Legacy envelope receives no nonneutral post permission");
    envelope.variant=ImpostorSourceVariant::Mesh;need(!envelope.valid(),"historical Mesh envelope receives no nonneutral post permission");
    ImpostorMaterialSourcePacket neutral;need(neutral.neutral()&&neutral.dynamicBytes(bytes)&&!bytes,"default post banks add no dynamic cache reservation");
    neutral.fullbrightPost[1].witnessedPhases[0]=true;need(!neutral.neutral()&&!neutral.valid(),"hidden inline post witness is nonneutral and cannot bypass profile isolation");
    std::cout<<"PASS fullbright post impostor source CPU "<<checks<<" checks devices=0 GLContexts=0"<<std::endl;
}
}
int main(){impostor_fullbright_post_source_test::run();return 0;}
