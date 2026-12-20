// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma push_macro("main")
#undef main
#define main firedodoAlphaPostUnusedFullbrightMain
#include "firedodo_native_impostor_fullbright_post_source_test.cpp"
#undef main
#pragma pop_macro("main")

namespace impostor_alpha_post_source_test
{
using namespace firedodo_native;
namespace fb=impostor_fullbright_post_source_test;
namespace base=impostor_legacy_source_test;
static unsigned checks=0;
static void need(bool value,const char* label){++checks;if(!value){std::cerr<<"FAIL "<<label<<std::endl;std::exit(1);}}
static void addAlpha(ImpostorMaterialSourcePacket& result,unsigned count=4,bool cross=false,bool unique=false,bool skipScreenCopy=false)
{
    const auto original=base::vertices();std::array<FullbrightVertex,4> mesh{};
    for(std::size_t at=0;at<mesh.size();++at){mesh[at].position=original[at].position;mesh[at].uv=original[at].uv[0];mesh[at].weights=original[at].weights;mesh[at].color={{153,204,89,128}};}
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    for(unsigned sweep=0;sweep<2;++sweep){auto& post=result.alphaPost[sweep];post.witnessedPhases.fill(true);post.skipScreenCopy=skipScreenCopy;post.view.width=post.view.height=16;
        std::vector<unsigned> originals;for(unsigned at=0;at<count;++at)originals.push_back(at);if(cross)originals.insert(originals.begin(),originals.front());
        std::vector<SkyTextureSnapshot> images;for(std::size_t at=0;at<(unique?originals.size():1);++at)images.push_back(base::image(9501+sweep*100+at));
        std::vector<FullbrightDrawSource> sources;Id serial=0;
        for(std::size_t at=0;at<originals.size();++at){const auto originalIndex=originals[at];const bool rigged=originalIndex*2<count;FullbrightDrawSource draw;draw.resource=9701+at;draw.revision=1;
            draw.vertices=mesh.data();draw.vertexCount=mesh.size();draw.indices=indices.data();draw.indexCount=indices.size();draw.texture=&images[unique?at:0];
            draw.skinned=rigged;draw.state.alphaMask=true;draw.state.blendEnabled=true;draw.state.colorWriteMask=15;draw.state.minimumAlpha=.1f;draw.state.depthWrite=rigged || sweep==1 || skipScreenCopy;
            draw.textureMatrix[3]=.25f;draw.textureMatrix[7]=-.125f;sources.push_back(draw);post.view.matrices.push_back(base::pose(rigged));
            ImpostorAlphaPostParameters parameters;parameters.mode=(originalIndex&1u)?ImpostorAlphaPostMode::Fullbright:ImpostorAlphaPostMode::Ordinary;
            if(parameters.mode==ImpostorAlphaPostMode::Ordinary){parameters.classicMode=1;parameters.waterPlane={{0,0,1,3}};}
            const bool second=cross&&at==1;if(!second)++serial;
            const auto node=static_cast<std::uint16_t>(cross&&at==0?0:1);const auto first=second?13u:static_cast<std::uint32_t>(7+at*18);
            post.draws.push_back({node,serial,first,6,parameters});++result.census.alphaPhaseRuns[sweep][rigged?0:1];
            if(!second){const auto members=cross&&at==0?2u:1u;post.physical.push_back({serial,first,6*members,at,members,members});
                if(members==2){++result.nodes[0].physicalDraws;++result.nodes[1].physicalDraws;}else ++result.nodes[node].physicalDraws;}
        }
        need(post.snapshot.capture({801,1,9901+sweep,1},sources.data(),sources.size(),nullptr,FullbrightCaptureOrder::ImpostorAlphaRiggedThenStatic)==GrassCheck::Ready,"alpha snapshot owns actual rigged then static stream with raw byte tint/UV/image/palette");
        result.census.alphaPhysicalDraws[sweep]=post.physical.size();result.census.alphaNativeRuns[sweep]=post.draws.size();
        result.census.alphaCrossNodePhysicalDraws[sweep]=cross?1:0;result.census.alphaPhysicalNodeMemberships[sweep]=post.physical.size()+(cross?1:0);
    }
}
static ImpostorMaterialSourcePacket packet(unsigned count=4,bool cross=false,bool unique=false,bool skipScreenCopy=false)
{
    ImpostorMaterialSourcePacket result;result.depthCamera=base::camera();result.nodes={{1001,1,ImpostorMeshSourceNode::noParent,0},{1002,1,0,0}};
    result.census.complete=true;result.census.rootCount=1;result.census.nodeCount=2;addAlpha(result,count,cross,unique,skipScreenCopy);return result;
}
static std::uint64_t expectedBytes(const ImpostorMaterialSourcePacket& source)
{
    auto result=fb::expectedBytes(source);
    for(const auto& post:source.alphaPost){const auto& bank=post.snapshot;
        result+=bank.vertices().size()*sizeof(FullbrightVertex)+bank.indices().size()*sizeof(std::uint32_t)+bank.draws().size()*sizeof(FullbrightDraw)+bank.states().size()*sizeof(FullbrightDrawState);
        result+=bank.textures().size()*sizeof(SkyTextureSnapshot)+bank.samplerTextureIndices().size()*sizeof(std::uint32_t);
        for(const auto& image:bank.textures()){result+=image.mips.size()*sizeof(SkyTextureMip);for(const auto& mip:image.mips)result+=mip.bytes.size();}
        result+=post.view.matrices.size()*sizeof(GrassDrawMatrices);for(const auto& pose:post.view.matrices)result+=pose.skin.joints.size()*sizeof(std::array<float,12>);
        result+=post.draws.size()*sizeof(ImpostorMaterialAlphaDraw)+post.physical.size()*sizeof(ImpostorMaterialFullbrightPhysical);
    }return result;
}
static void sourceOrder()
{
    auto source=packet(2);const auto& bank=source.alphaPost[0].snapshot;std::vector<FullbrightDrawSource> draws;
    for(std::size_t at=0;at<bank.draws().size();++at){const auto& input=bank.draws()[at];FullbrightDrawSource draw;
        draw.resource=input.resource;draw.revision=input.revision;draw.vertices=bank.vertices().data()+input.firstVertex;draw.vertexCount=input.vertexCount;
        // Test sources each own four vertices, while snapshot indices are global.
        static const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};draw.indices=indices.data();draw.indexCount=6;
        draw.texture=&bank.textures()[input.textureIndex];draw.skinned=input.skinned;draw.state=bank.states()[at];draws.push_back(draw);
    }
    FullbrightSnapshot check;
    need(check.capture({801,1,9991,1},draws.data(),draws.size())==GrassCheck::InvalidData&&!check.ready(),"historical default snapshot still rejects rigged then static source order");
    need(check.capture({801,1,9991,1},draws.data(),draws.size(),nullptr,FullbrightCaptureOrder::ImpostorAlphaRiggedThenStatic)==GrassCheck::Ready&&check.captureOrder()==FullbrightCaptureOrder::ImpostorAlphaRiggedThenStatic,"explicit alpha order is recorded as a distinct raw-container contract");
    std::swap(draws[0],draws[1]);need(check.capture({801,1,9991,1},draws.data(),draws.size(),nullptr,FullbrightCaptureOrder::ImpostorAlphaRiggedThenStatic)==GrassCheck::InvalidData,"alpha order rejects static then rigged even though historical base order admits it");
    need(check.capture({801,1,9991,1},draws.data(),draws.size())==GrassCheck::Ready&&check.captureOrder()==FullbrightCaptureOrder::BaseStaticThenRigged,"historical default source API and its capture-order identity remain unchanged");
    std::swap(draws[0],draws[1]);for(unsigned mutation=0;mutation<3;++mutation){auto bad=draws;if(mutation==0)bad[0].state.alphaMask=false;else if(mutation==1)bad[0].state.blendEnabled=false;else bad[0].state.colorWriteMask=7;
        need(check.capture({801,1,9991,1},bad.data(),bad.size(),nullptr,FullbrightCaptureOrder::ImpostorAlphaRiggedThenStatic)==GrassCheck::InvalidData&&!check.ready(),"new source order requires observed alpha-mask, RGBA15 and blending at raw capture");}
    check.clear();need(check.captureOrder()==FullbrightCaptureOrder::BaseStaticThenRigged,"clear/failure restores historical neutral order");
}
static void run()
{
    const auto& shader=nativeImpostorAlphaPostShader();
    for(bool pixel:{false,true}){Microsoft::WRL::ComPtr<ID3DBlob> bytecode,error;const auto hr=D3DCompile(shader.data(),shader.size(),"impostor-alpha-post-source-cpu",nullptr,nullptr,pixel?"ps":"vs",pixel?"ps_5_1":"vs_5_1",D3DCOMPILE_ENABLE_STRICTNESS,0,&bytecode,&error);
        if(FAILED(hr)&&error)std::cerr.write(static_cast<const char*>(error->GetBufferPointer()),static_cast<std::streamsize>(error->GetBufferSize()));need(SUCCEEDED(hr)&&bytecode&&bytecode->GetBufferSize()>0,"actual RGBA8/D24 ordinary/fullbright source HLSL compiles without graphics devices");}
    sourceOrder();auto source=packet();need(source.valid()&&source.frame()==801&&source.hasAlphaPost(),"pure mixed-mode alpha source owns both real post traversals without deferred attachments");
    need(source.events.empty()&&source.physical.empty()&&source.census.nativeRuns==0&&source.census.staticRuns==0&&source.allRunCount()==8,"alpha tapes do not alter historical deferred census semantics");
    need(!source.alphaPost[0].snapshot.states()[2].depthWrite&&source.alphaPost[1].snapshot.states()[2].depthWrite,"first static color pass and repeated depth pass retain independent actual states");
    for(unsigned sweep=0;sweep<2;++sweep)for(std::size_t at=0;at<4;++at)need(source.alphaTriangleBase(sweep,at)==1+sweep*8+at*2,"alpha triangles own one globally unique ordered primitive range");
    std::uint64_t bytes=0;need(source.dynamicBytes(bytes)&&bytes==expectedBytes(source),"all alpha textures, mip bytes, samplers, per-run mode/water/classic state, 110-joint poses and tapes are charged");
    auto cross=packet(4,true);need(cross.valid()&&cross.census.alphaCrossNodePhysicalDraws[0]==1,"cross-node indexed alpha lowering preserves one physical invocation");
    auto swizzled=cross;for(auto& post:swizzled.alphaPost)const_cast<FullbrightDrawState&>(post.snapshot.states()[1]).textureSwizzle={{6405,6404,6403,1}};
    need(swizzled.valid(),"selected indexed images preserve their distinct swizzles inside one physical alpha invocation");
    auto skip=packet(4,false,false,true);need(skip.valid()&&skip.alphaPost[0].snapshot.states()[2].depthWrite,"actual skip-screen-copy policy permits a legitimate first-static depth write");
    auto mixed=base::packet({0,1,2,12,13,14});base::addMixedBanks(mixed);fb::addPost(mixed);addAlpha(mixed);
    need(mixed.valid()&&mixed.dynamicBytes(bytes)&&bytes==expectedBytes(mixed),"all deferred families, fullbright pools and sorted alpha own one shared bounded source transaction");
    const auto first=1+2*mixed.events.size();need(mixed.fullbrightTriangleBase(0,0)==first&&mixed.alphaTriangleBase(0,0)==first+8&&mixed.fullbrightTriangleBase(1,0)==first+16&&mixed.alphaTriangleBase(1,0)==first+24,"private triangle IDs follow exact FB0/Alpha0/FB1/Alpha1 order");
    need(packet(32).valid()&&!packet(33).valid(),"both alpha banks share the exact global64 draw cap");need(packet(16,false,true).valid()&&!packet(17,false,true).valid(),"both alpha banks share the exact global32 texture cap");
    auto overflow=packet(30);fb::addPost(overflow);need(!overflow.valid(),"fullbright and alpha cannot evade one global draw budget by using distinct post families");
    for(unsigned mutation=0;mutation<38;++mutation){auto bad=cross;auto& post=bad.alphaPost[0];auto& state=const_cast<FullbrightDrawState&>(post.snapshot.states()[0]);switch(mutation){
        case 0:bad.census.complete=false;break;case 1:post.witnessedPhases[0]=false;break;case 2:post.witnessedPhases[1]=false;break;
        case 3:bad.alphaPost[1]={};break;case 4:post.physical.clear();break;case 5:post.draws[0].node=2;break;
        case 6:post.draws[1].node=0;break;case 7:post.draws[1].physicalSerial=2;break;case 8:++post.draws[1].firstIndex;break;
        case 9:post.draws[0].indexCount=3;break;case 10:post.physical[0].drawCount=1;break;case 11:post.physical[0].nodeCount=1;break;
        case 12:post.physical[1].serial=1;break;case 13:post.physical[0].firstDraw=1;break;case 14:post.physical[0].firstIndex=(std::numeric_limits<std::uint32_t>::max)();break;
        case 15:++bad.nodes[0].physicalDraws;break;case 16:++bad.census.alphaNativeRuns[0];break;case 17:++bad.census.alphaPhysicalDraws[1];break;
        case 18:++bad.census.alphaPhaseRuns[0][0];break;case 19:bad.census.alphaCrossNodePhysicalDraws[0]=0;break;
        case 20:post.view.width=32;break;case 21:post.view.clear[0]=1;break;case 22:post.view.matrices[0].modelViewProjection[0]=2;break;
        case 23:post.view.matrices[0].skin.joints.resize(2);break;case 24:state.colorWriteMask=7;break;case 25:state.minimumAlpha=.004f;break;
        case 26:state.blendEnabled=false;break;case 27:state.blendDestination=1;break;case 28:state.depthFunction=0x0201;break;
        case 29:state.depthWrite=false;break;case 30:post.draws[0].parameters.mirrorFlag=1;break;case 31:post.draws[0].parameters.waterSign=0;break;
        case 32:post.draws[0].parameters.waterPlane[0]=std::numeric_limits<float>::quiet_NaN();break;
        case 33:post.draws[1].parameters.classicMode=0;break;case 34:post.skipScreenCopy=true;break;
        case 35:const_cast<FullbrightDrawState&>(post.snapshot.states()[3]).depthWrite=true;break;
        case 36:post.draws[2].parameters.waterPlane[0]=1;break;default:post.draws[2].parameters.classicMode=1;break;
    }need(!bad.valid(),"complete alpha state/order/mode/policy/physical provenance must agree; no subset or inferred pass is admitted");}
    auto wrongOrder=source;auto& firstPost=wrongOrder.alphaPost[0];const auto saved=firstPost.snapshot;
    // A base-order snapshot with identical one-static data cannot claim the
    // source-alpha profile merely because no mixed skin order is visible.
    auto one=packet(2);const auto& raw=one.alphaPost[0].snapshot;FullbrightDrawSource staticDraw;const auto& original=raw.draws()[1];const std::array<std::uint32_t,6> local{{0,2,1,2,3,1}};
    staticDraw.resource=1;staticDraw.revision=1;staticDraw.vertices=raw.vertices().data()+original.firstVertex;staticDraw.vertexCount=4;staticDraw.indices=local.data();staticDraw.indexCount=6;staticDraw.texture=&raw.textures()[0];staticDraw.state=raw.states()[1];
    FullbrightSnapshot historical;need(historical.capture({801,1,9992,1},&staticDraw,1)==GrassCheck::Ready&&historical.captureOrder()==FullbrightCaptureOrder::BaseStaticThenRigged,"one-static raw source still uses historical default order unless explicitly opted in");
    firstPost.snapshot=historical;need(!wrongOrder.valid(),"base-order raw snapshot cannot inherit source-alpha permission");firstPost.snapshot=saved;
    auto hidden=source;hidden.alphaPost[0].snapshot.clear();need(!hidden.valid()&&!hidden.neutral()&&hidden.dynamicBytes(bytes)&&bytes==expectedBytes(hidden),"invalid hidden post views/tapes remain nonneutral and fully charged");
    auto old=fb::packet();need(old.valid()&&!old.hasAlphaPost(),"old fullbright source requires no new alpha witnesses");
    ImpostorGenerationSource envelope;envelope.variant=ImpostorSourceVariant::Material;envelope.identity={901,902,1,903};envelope.census.complete=true;envelope.materialSource=source;
    need(envelope.valid()&&envelope.materialPlaneCount()==4,"ordinary/fullbright alpha remains inside complete owned Material envelope");
    envelope.hasAvatarPost=true;need(!envelope.valid(),"Material explicitly forbids nonempty legacy AvatarPost admission");envelope.hasAvatarPost=false;envelope.avatarPost[0].view.width=16;need(!envelope.valid(),"hidden AvatarPost view cannot bypass witnessed empty Material post slots");
    envelope.avatarPost={};envelope.variant=ImpostorSourceVariant::Legacy;need(!envelope.valid(),"Legacy receives no alpha-post Material permission");envelope.variant=ImpostorSourceVariant::Mesh;need(!envelope.valid(),"Mesh receives no alpha-post Material permission");
    ImpostorMaterialSourcePacket neutral;need(neutral.neutral()&&neutral.dynamicBytes(bytes)&&!bytes,"new post bank is neutral and dynamically free by default");neutral.alphaPost[0].skipScreenCopy=true;need(!neutral.neutral()&&!neutral.valid(),"hidden source policy cannot bypass nonneutral profile isolation");
    std::cout<<"PASS alpha post impostor source CPU "<<checks<<" checks devices=0 GLContexts=0"<<std::endl;
}
}
int main(){impostor_alpha_post_source_test::run();return 0;}
