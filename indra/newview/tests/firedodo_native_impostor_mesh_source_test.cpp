// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_native_impostor_mesh_recorder.h"
#pragma push_macro("main")
#undef main
#define main meshSourceUnusedOrdinaryMain
#include "firedodo_native_impostor_simple_attachment_main_test.cpp"
#undef main
#pragma pop_macro("main")
#include <filesystem>
#include <fstream>
#include <iomanip>

namespace impostor_mesh_source_test
{
namespace base=impostor_test;namespace old=impostor_simple_attachment_main_gpu_test;
namespace source=impostor_simple_attachment_test;namespace accepted=legacy_ssr_test;
namespace avatar=avatar_test;namespace gl=base::gl;
using Image=base::Image;using Pixel=base::Pixel;using Fixture=base::Fixture;using Face=source::Face;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned side=base::side;constexpr Id backend=1703;
static unsigned checks=0;
static void check(bool value,const char* label){++checks;require(value,label);}
struct Draw {Face face;bool skinned=false,masked=false;std::uint16_t node=0;Id serial=0;};
struct Authored {std::vector<Draw> mesh;std::vector<Fixture> system;};
static Authored authored(unsigned phase,bool system=false)
{
    Authored result;
    for(unsigned at=0;at<4;++at) {
        Draw draw;draw.node=static_cast<std::uint16_t>(at);draw.serial=at+1;draw.skinned=(at&1u)!=0;draw.masked=at>=2;
        auto& face=draw.face;face.resource=92100+at;face.pose.modelView=source::identity();
        face.pose.modelView[11]=at==0?-2.8f:(at==1?-2.2f:(at==2?-1.9f:-1.6f));
        face.pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
        face.pose.modelViewProjection=source::multiply(source::projection(),face.pose.modelView);
        face.state.scope=AvatarDrawScope::ImpostorGeneration;face.state.cullEnabled=false;face.state.minimumAlpha=draw.masked?.5f:0;
        const float left=at==0?-.95f:(at==1?-.6f:(at==2?-.2f:.15f));
        const float right=at==0?.95f:(at==1?.25f:(at==2?.7f:.9f));
        const std::array<std::array<float,2>,4> corners{{{{left,-.75f}},{{right,-.75f}},{{left,.75f}},{{right,.75f}}}};
        const float distance=-face.pose.modelView[11];
        for(unsigned vertex=0;vertex<4;++vertex) {
            face.vertices[vertex].position={{corners[vertex][0]*distance,corners[vertex][1]*distance,0}};
            face.vertices[vertex].normal={{.28f,.36f,.88994384f}};
            face.vertices[vertex].color={{255,255,255,static_cast<std::uint8_t>(draw.masked?255:127)}};
            face.vertices[vertex].uv={{vertex%2?1.f:0.f,vertex/2?1.f:0.f}};
            face.vertices[vertex].weights={{.25f,1.75f,0,0}};
        }
        if(draw.skinned) {
            face.pose.modelViewProjection=source::projection();
            face.pose.skin.joints={{{1,.04f,0,phase?.19f:.03f,0,1,0,.025f,0,0,1,0}},
                {{.95f,-.03f,0,phase?-.11f:.04f,.02f,1.05f,0,-.035f,0,0,1,phase?.08f:0.f}}};
        }
        face.textureMatrix=source::identity();face.textureMatrix[3]=phase?.2137f:.037f;face.textureMatrix[7]=phase?.1731f:.051f;
        const Pixel color=at==0?Pixel{{.13f,.31f,.73f,1}}:(at==1?Pixel{{.81f,.41f,.07f,1}}:(at==2?Pixel{{.11f,.71f,.29f,1}}:Pixel{{.71f,.09f,.51f,1}}));
        std::vector<Pixel> texels(16,color);if(draw.masked)for(unsigned texel=0;texel<16;++texel)texels[texel][3]=(texel+texel/4)%2?1.f:0.f;
        face.image=avatar::texture(92200+at,texels,4,4);face.image.u=face.image.v=SkyTextureWrap::Repeat;
        result.mesh.push_back(std::move(draw));
    }
    if(system) {
        auto body=source::rectangle(-.8f,-.35f,-.45f,.45f,1.5f,{{.61f,.23f,.13f,1}});
        auto eye=source::rectangle(-.73f,-.60f,.20f,.30f,1.4f,{{.9f,.9f,.9f,1}});
        eye.pose.body=false;eye.pose.cloth=false;eye.clothDefine=-1;
        result.system={eye,body};
        for(auto& input:result.system) {input.state.scope=AvatarDrawScope::ImpostorGeneration;impostor_raster_gpu_test::metadata(input.pose);}
    }
    return result;
}
static ImpostorGenerationSource packet(const Authored& input,Id generation=1)
{
    ImpostorGenerationSource result;result.variant=ImpostorSourceVariant::Mesh;result.identity={92001,92002,generation,backend};result.census.complete=true;
    auto& out=result.meshSource;out.view.width=out.view.height=side;out.depthCamera=source::camera(801);
    std::vector<GrassDrawSource> draws;
    for(std::size_t at=0;at<input.mesh.size();++at) {
        const auto& draw=input.mesh[at];auto source=draw.face.draw();source.skinned=draw.skinned;source.alphaCutoff=draw.face.state.minimumAlpha;
        draws.push_back(source);out.view.matrices.push_back(draw.face.pose);
        out.draws.push_back({draw.face.state,draw.masked?ImpostorMeshSourceFamily::Mask:ImpostorMeshSourceFamily::Simple,draw.node,draw.serial});
    }
    check(out.geometry.capture({801,1,92300,1},draws.data(),draws.size())==GrassCheck::Ready,"new profile owns original static/weighted mesh ranges and texture images");
    std::size_t nodes=0;for(const auto& draw:input.mesh)nodes=(std::max)(nodes,std::size_t(draw.node)+1);
    out.nodes.resize(nodes);for(std::size_t at=0;at<nodes;++at){out.nodes[at].resource=92400+at;out.nodes[at].revision=1;out.nodes[at].parent=at?static_cast<std::uint16_t>(at==3?1:0):ImpostorMeshSourceNode::noParent;}
    Id prior=0;for(const auto& draw:input.mesh) {
        if(draw.serial!=prior){++out.nodes[draw.node].physicalDraws;++out.census.physicalDraws;prior=draw.serial;}
        out.census.staticRuns+=!draw.skinned;out.census.riggedRuns+=draw.skinned;out.census.maskRuns+=draw.masked;
    }
    out.census.complete=true;out.census.rootCount=1;out.census.nodeCount=nodes;out.census.nativeRuns=input.mesh.size();
    if(!input.system.empty()) {
        std::vector<AvatarDrawSource> body;for(std::size_t at=0;at<input.system.size();++at) {
            body.push_back(input.system[at].draw(92500+at));out.avatarView.matrices.push_back(input.system[at].pose);
            result.census.opaqueBodyDraws+=input.system[at].pose.body;result.census.rigidEyeDraws+=!input.system[at].pose.body;
        }
        check(out.avatar.capture({801,1,92599,1},body.data(),body.size())==GrassCheck::Ready,"optional original system rigid/body source owns its existing ordered ranges");
        out.avatarView.width=out.avatarView.height=side;
    }
    return result;
}
static void cpu()
{
    for(unsigned phase=0;phase<2;++phase)for(bool system:{false,true}) {
        auto source=packet(authored(phase,system));check(source.valid()&&source.meshSource.census.riggedRuns==2&&
            source.meshSource.census.maskRuns==2&&source.meshSource.census.nodeCount==4&&source.meshSource.hasAvatar()==system,
            "mesh variant admits the complete linked static/rigged Simple/Mask union with optional systembody zero");
        for(unsigned mode=0;mode<13;++mode) {
            auto bad=source;
            switch(mode) {
            case 0:bad.variant=ImpostorSourceVariant::Legacy;break;
            case 1:bad.meshSource.census.complete=false;break;
            case 2:++bad.meshSource.census.physicalDraws;break;
            case 3:bad.meshSource.nodes[1].parent=1;break;
            case 4:bad.meshSource.nodes[1].resource=bad.meshSource.nodes[0].resource;break;
            case 5:bad.meshSource.draws[1].physicalSerial=3;break;
            case 6:bad.meshSource.draws[1].node=127;break;
            case 7:bad.meshSource.view.matrices[1].skin.joints.clear();break;
            case 8:bad.meshSource.draws[3].state.minimumAlpha=.4f;break;
            case 9:bad.meshSource.draws[0].state.depthWrite=false;break;
            case 10:bad.meshSource.depthCamera.enabled=false;break;
            case 11:bad.hasAvatarPost=true;break;
            default:bad.meshSource.view.matrices[1].skin.joints[0][0]=std::numeric_limits<float>::quiet_NaN();break;
            }
            check(!bad.valid()&&source.valid(),"incomplete or mixed-profile mesh source refuses the entire source transaction");
        }
        for(unsigned mode=0;mode<4;++mode) {
            auto bad=source;
            switch(mode) {
            case 0:bad.depthCamera.frame=801;break;
            case 1:bad.depthCamera.projection[0]=std::numeric_limits<float>::quiet_NaN();break;
            case 2:bad.depthCamera.coordinateOrigin[0]=std::numeric_limits<double>::quiet_NaN();break;
            default:bad.depthCamera.projection=source.meshSource.depthCamera.projection;break;
            }
            check(!bad.depthCamera.enabled&&!bad.valid()&&source.valid(),
                "disabled outer legacy camera cannot hide stale or nonfinite payload inside the complete mesh variant");
        }
        check(source.meshSource.rasterSelection().mode==ImpostorAvatarRasterMode::DepthOnlyMirrored&&source.meshSource.rasterSelection().viewport==0,
            "source profile consistently reports actual mode3 and zero packed viewport for every optionalbody state");
    }
    auto run=authored(0);run.mesh.insert(run.mesh.begin()+1,run.mesh[0]);run.mesh[1].face.resource=92901;run.mesh[1].face.image=frozen_pbr::texture(92902,{{.1f,.8f,.2f,1}});
    auto split=packet(run);check(split.valid()&&split.meshSource.census.physicalDraws==4&&split.meshSource.census.nativeRuns==5,
        "one physical indexed source event can own several consecutive native texture runs without inventing physical draws");
    split.meshSource.view.matrices[1].modelView[3]+=.1f;check(!split.valid(),"lowered indexed runs cannot change physical pose");
    std::cout<<"PASS native mesh source CPU "<<checks<<" checks devices=0 GLContexts=0"<<std::endl;
}
struct MeshOracle
{
    base::Oracle& stock;std::array<GLuint,4> programs{};
    PFNGLUNIFORMMATRIX3X4FVPROC palette=gl::entry<PFNGLUNIFORMMATRIX3X4FVPROC>("glUniformMatrix3x4fv");
    explicit MeshOracle(base::Oracle& owner):stock(owner) {
        for(unsigned kind=0;kind<4;++kind) {
            const bool weighted=(kind&1u)!=0,mask=kind>=2;const auto program=stock.api.glCreateProgram();programs[kind]=program;
            const auto prefix=stock.prefixSimple()+(weighted?"#define HAS_SKIN 1\n":"");
            stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/objects/nonindexedTextureV.glsl"));
            if(weighted)stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/avatar/objectSkinV.glsl"));
            stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/deferred/diffuseV.glsl"));
            for(const char* file:{"class1/deferred/deferredUtil.glsl","class1/deferred/globalF.glsl"})stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(file));
            stock.attach(program,GL_FRAGMENT_SHADER,prefix+alpha_ssr_test::sourceFile(mask?"class1/deferred/diffuseAlphaMaskF.glsl":"class1/deferred/diffuseF.glsl"));
            stock.outputLocation(program,0,"frag_data");stock.link(program,"unchanged stock static/weighted SIMPLE/MASK source program");
        }
    }
    void draw(const Draw& input) {
        const auto& face=input.face;const auto program=programs[(input.masked?2u:0u)+(input.skinned?1u:0u)];auto& api=stock.api;
        api.glUseProgram(program);stock.program=program;auto clip=face.pose.modelViewProjection;
        for(unsigned c=0;c<4;++c)clip[8+c]=2*face.pose.modelViewProjection[8+c]-face.pose.modelViewProjection[12+c];
        stock.matrix(api.glGetUniformLocation(program,input.skinned?"projection_matrix":"modelview_projection_matrix"),1,GL_TRUE,clip.data());
        stock.matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,face.pose.modelView.data());stock.matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,face.textureMatrix.data());
        std::array<float,9> normal{};for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)normal[r*3+c]=face.pose.normalTransform[r*4+c];
        api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());
        if(input.skinned) {
            std::vector<std::array<float,12>> rows;for(const auto& joint:face.pose.skin.joints)rows.push_back(skinJointFromOpenGL(joint));
            palette(api.glGetUniformLocation(program,"matrixPalette"),static_cast<GLsizei>(rows.size()),GL_FALSE,rows[0].data());
        }
        if(input.masked)stock.uniformFloat(api.glGetUniformLocation(program,"minimum_alpha"),face.state.minimumAlpha);
        GLuint texture=0;glGenTextures(1,&texture);api.glActiveTexture(GL_TEXTURE5);glBindTexture(GL_TEXTURE_2D,texture);const auto& mip=face.image.mips[0];
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,mip.bytes.data());
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);api.glUniform1i(api.glGetUniformLocation(program,"diffuseMap"),5);
        std::array<GrassVertex,6> vertices{};for(unsigned at=0;at<6;++at)vertices[at]=face.vertices[face.indices[at]];
        GLuint buffer=0;api.glGenBuffers(1,&buffer);api.glBindVertexArray(stock.vao);api.glBindBuffer(GL_ARRAY_BUFFER,buffer);api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled;const auto field=[&](const char* name,unsigned size,GLenum type,bool normalized,std::size_t offset) {
            const auto location=stock.attribute(program,name);if(location<0)return;stock.enable(location);stock.pointer(location,size,type,normalized?GL_TRUE:GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offset));enabled.push_back(location);
        };
        field("position",3,GL_FLOAT,false,offsetof(GrassVertex,position));field("normal",3,GL_FLOAT,false,offsetof(GrassVertex,normal));field("texcoord0",2,GL_FLOAT,false,offsetof(GrassVertex,uv));
        field("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(GrassVertex,color));field("weight4",4,GL_FLOAT,false,offsetof(GrassVertex,weights));
        glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glDepthMask(GL_TRUE);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);glDrawArrays(GL_TRIANGLES,0,6);
        for(auto location:enabled)stock.disable(location);api.glDeleteBuffers(1,&buffer);glDeleteTextures(1,&texture);
        check(glGetError()==GL_NO_ERROR&&gl::errors==0,"independent actual weighted stock source draw has no GL diagnostics");
    }
    Image generate(base::GlTargets& target,const Authored& input) {
        target.bind();for(const auto& mesh:input.mesh)draw(mesh);for(const auto& system:input.system)stock.draw(system);
        impostor_post_test::mask(stock);return target.read();
    }
    ~MeshOracle(){stock.api.glUseProgram(0);for(auto program:programs)stock.api.glDeleteProgram(program);}
};
struct Gate {Com<ID3D12Fence> fence;bool released=false;Gate(ID3D12Device* device,ID3D12CommandQueue* queue){check(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)))&&SUCCEEDED(queue->Wait(fence.Get(),1)),"test gate holds actual native producer queue");}void release(){check(!released&&SUCCEEDED(fence->Signal(1)),"explicit diagnostic fence release");released=true;}~Gate(){if(!released&&fence)(void)fence->Signal(1);}};
static void drain(ID3D12Device* device,ID3D12CommandQueue* queue){CloudCommandContext commands;check(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"explicit diagnostic drain retires authoritative native queue");}
struct Observation {Image image;std::array<Pixel,side*side> geometry{};};
static Observation observe(ID3D12Device* device,ID3D12CommandQueue* queue,const NativeImpostorAtlasImage& image)
{
    check(image.valid()&&image.depth()&&image.geometry(),"published mesh cache owns material D24 and geometric provenance");
    CloudCommandContext commands;check(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"independent original cache-resource readback list");
    std::array<CloudReadback,3> colors;CloudReadback geometry;base::Depth24Readback depth;
    for(unsigned plane=0;plane<3;++plane){auto* resource=image.color(plane);base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        check(SUCCEEDED(colors[plane].create(device,resource,side,side))&&SUCCEEDED(colors[plane].record(commands.list(),resource)),"original native mesh cache material readback");base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);}
    base::transition(commands.list(),image.depth(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);depth.record(device,commands.list(),image.depth());base::transition(commands.list(),image.depth(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    base::transition(commands.list(),image.geometry(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);check(SUCCEEDED(geometry.create(device,image.geometry(),side,side))&&SUCCEEDED(geometry.record(commands.list(),image.geometry())),"all original native triangle-provenance pixels readback");base::transition(commands.list(),image.geometry(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    check(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"cache observations retire after authoritative source publication");Observation out;out.image.depth=depth.read();
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){const auto at=y*side+x;for(unsigned plane=0;plane<3;++plane)check(SUCCEEDED(colors[plane].copyRgbaPixel(x,y,out.image.planes[plane][at])),"original cache pixel");check(SUCCEEDED(geometry.copyRgbaPixel(x,y,out.geometry[at])),"original provenance pixel");}return out;
}
static NativeImpostorAtlasImage produce(ID3D12Device* device,ID3D12CommandQueue* queue,NativeImpostorCache& cache,ImpostorGenerationSource source,const ImpostorCacheStamp& stamp)
{
    const auto identity=source.identity;Gate held(device,queue);const auto start=accepted::info->GetNumStoredMessages();
    const auto hr=cache.request(source,stamp);base::samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages());base::clearSpans.emplace_back(start,accepted::info->GetNumStoredMessages());
    check(hr==S_OK&&cache.pendingSource(identity,stamp),"complete mesh source enters the actual NativeImpostorCache producer");NativeImpostorAtlasImage image;
    check(cache.acquire(identity.avatar,identity.resource,stamp,image)==S_FALSE&&!image.valid(),"pending mesh source cannot publish an early image");source={};held.release();drain(device,queue);
    std::size_t published=0,discarded=0;check(cache.poll(&published,&discarded)==S_OK&&published==1&&!discarded&&cache.acquire(identity.avatar,identity.resource,stamp,image)==S_OK&&image.valid(),"source geometry and poses expire before the original mesh cache fence publishes");
    check(image.sourceRasterMode()==ImpostorAvatarRasterMode::DepthOnlyMirrored&&image.sourceRasterViewport()==0&&image.sourceYMirrored()&&image.sourceSamplingPolicy()==ImpostorSourceSamplingPolicy::CanonicalReference,
        "published mesh cache exposes consistent mode3/mirrored/canonical source metadata");return image;
}
struct Artifacts
{
    std::filesystem::path folder;unsigned sources=0,terminals=0,identityChanged=0,omittedChanged=0;std::array<unsigned,3> provenance{};
    explicit Artifacts(const std::filesystem::path& path):folder(path){check(!path.empty()&&!std::filesystem::exists(path)&&std::filesystem::create_directories(path),"GPU mesh source evidence directory is create-only");}
    void image(const std::string& name,const Image& value){std::ofstream file(folder/(name+".f32"),std::ios::binary);for(const auto& plane:value.planes)file.write(reinterpret_cast<const char*>(plane.data()),sizeof(plane));file.write(reinterpret_cast<const char*>(value.depth.data()),sizeof(value.depth));check(file.good(),"all original material and depth samples saved before comparison");}
    void pair(const std::string& name,const Image& actual,const Image& reference,bool sourcePair,bool compare=true){image(name+"-native",actual);image(name+"-reference",reference);if(compare){if(sourcePair){base::compareAtlas(actual,reference,name.c_str());++sources;}else{source::compare(actual,reference,name.c_str());++terminals;}}}
    void geometry(unsigned caseIndex,const std::array<Pixel,side*side>& pixels){std::ofstream file(folder/("case"+std::to_string(caseIndex)+"-geometry.f32"),std::ios::binary);file.write(reinterpret_cast<const char*>(pixels.data()),sizeof(pixels));check(file.good(),"all original source-provenance samples saved");for(const auto& pixel:pixels){for(float component:pixel)check(std::isfinite(component),"finite source provenance");check(pixel[3]==0||pixel[3]==1,"canonical source provenance validity");if(pixel[3]==1){check(pixel[2]>=1&&pixel[2]<=8&&std::floor(pixel[2])==pixel[2],"actual source triangle identity within original mesh range");++provenance[caseIndex];}}check(provenance[caseIndex]>0,"mesh geometry actually owns visible atlas fragments");}
    void report(const char* renderer){check(sources==3&&terminals==6&&identityChanged&&omittedChanged,"all mesh-source cache, terminal and controls completed");std::ofstream file(folder/"report.json");file<<"{\n\"schema\":\"firedodo-native-impostor-mesh-source-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,\"nativeCacheUsed\":true,\"GLRenderer\":"<<std::quoted(renderer)<<",\n\"width\":16,\"height\":16,\"sourcePairs\":3,\"terminalPairs\":6,\"sourceCases\":[\"mesh-only-pose0\",\"mesh-only-pose1\",\"mesh-system-rigid-body\"],\"sourceGeometryPixels\":["<<provenance[0]<<','<<provenance[1]<<','<<provenance[2]<<"],\n\"physicalDraws\":4,\"nativeRuns\":4,\"linkedNodes\":4,\"riggedRuns\":2,\"maskRuns\":2,\"sourceRasterMode\":3,\"sourceYMirrored\":true,\"sourceSamplingPolicy\":\"canonical-reference\",\"optionalSystemDrawCounts\":[0,0,2],\n\"identityPaletteChangedPixels\":"<<identityChanged<<",\"omittedChildChangedPixels\":"<<omittedChanged<<",\"stalePendingDiscarded\":1,\"producerFenceHeld\":true,\"consumerFenceHeld\":true,\"sourceAuthoringExpired\":true,\"allOriginalPixelsCompared\":true,\"boundsChanged\":false,\"GLAtlasUploadsToNative\":0,\"liveViewerExecuted\":false,\"liveAdmissionMeasured\":false,\"productionPerformanceMeasured\":false\n}\n";check(file.good(),"completed hardware report saved only after debug validation");}
};
static unsigned different(const Image& a,const Image& b){unsigned count=0;for(unsigned at=0;at<side*side;++at){bool changed=std::fabs(a.depth[at]-b.depth[at])>2.f/16777215.f;for(unsigned plane=0;plane<3;++plane)for(unsigned c=0;c<4;++c)changed|=std::fabs(a.planes[plane][at][c]-b.planes[plane][at][c])>=(plane==2?.00006f:.0041f);count+=changed;}return count;}
static NativeImpostorAtlasImage cached(ID3D12Device* device,ID3D12CommandQueue* queue,ImpostorGenerationSource source)
{NativeImpostorCache cache;const ImpostorCacheStamp stamp{1,1,1};check(cache.create(device,queue,backend)==S_OK&&cache.invalidate(92001,92002,stamp)==S_OK,"independent control native cache lineage");auto image=produce(device,queue,cache,std::move(source),stamp);check(cache.close()==S_OK,"retired cache owner can release its lease while independent consumers retain the image");return image;}
static void run(Artifacts& output,base::Oracle& oracle,MeshOracle& mesh,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    Image firstReference;Authored firstAuthored;std::array<Image,2> poseImages{};
    for(unsigned at=0;at<3;++at){auto input=authored(at==1?1u:0u,at==2);auto sourcePacket=packet(input);check(sourcePacket.valid(),"authored full mesh cache source is complete before any GPU allocation");
        base::GlTargets sourceAtlas(oracle,true);const auto reference=mesh.generate(sourceAtlas,input);const auto sourceCamera=sourcePacket.meshSource.depthCamera;
        if(!at){firstReference=reference;firstAuthored=input;}input={};auto image=cached(device,queue,std::move(sourcePacket));const auto observed=observe(device,queue,image);
        output.pair("case"+std::to_string(at)+"-source",observed.image,reference,true);output.geometry(at,observed.geometry);if(at<2)poseImages[at]=observed.image;
        auto planar=base::billboard(image);planar.state.cullEnabled=false;base::GlTargets target(oracle,false);target.bind();oracle.terminalDraw(planar,sourceAtlas);
        output.pair("case"+std::to_string(at)+"-planar",base::consume(device,queue,base::frame({planar}),true),target.read(),false);
        auto depth=planar;depth.depthCamera=source::camera(901);depth.modelViewProjection=source::multiply(depth.depthCamera.projection,depth.depthCamera.view);
        source::DepthOracle depthOracle(oracle,0);target.bind();depthOracle.draw(depth,sourceAtlas,sourceCamera);
        output.pair("case"+std::to_string(at)+"-depth",base::consume(device,queue,base::frame({depth}),true),target.read(),false);
    }
    check(different(poseImages[0],poseImages[1])>0,"actual cache source pixels respond to current palette and animated UV pose");
    auto identity=firstAuthored;for(auto& draw:identity.mesh)if(draw.skinned)for(auto& joint:draw.face.pose.skin.joints)joint={{1,0,0,0,0,1,0,0,0,0,1,0}};
    const auto identityImage=observe(device,queue,cached(device,queue,packet(identity))).image;output.identityChanged=different(identityImage,poseImages[0]);check(output.identityChanged>0,"actual identity-palette substitution changes real cache pixels");output.pair("control-identity-palette",identityImage,firstReference,true,false);
    auto omitted=firstAuthored;omitted.mesh.pop_back();const auto omittedImage=observe(device,queue,cached(device,queue,packet(omitted))).image;output.omittedChanged=different(omittedImage,poseImages[0]);check(output.omittedChanged>0,"omitting a linked skinned child changes actual published cache pixels");output.pair("control-omitted-child",omittedImage,firstReference,true,false);
    NativeImpostorCache cache;const ImpostorCacheStamp initial{1,1,1},changed{2,1,1};check(cache.create(device,queue,backend)==S_OK&&cache.invalidate(92001,92002,initial)==S_OK,"separate stale native source cache lineage");
    {Gate held(device,queue);const auto start=accepted::info->GetNumStoredMessages();check(cache.request(packet(firstAuthored),initial)==S_OK&&cache.invalidate(92001,92002,changed)==S_OK,"content change revokes exact pending original mesh source");base::samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages());base::clearSpans.emplace_back(start,accepted::info->GetNumStoredMessages());held.release();drain(device,queue);}
    std::size_t published=0,discarded=0;NativeImpostorAtlasImage invalid;check(cache.poll(&published,&discarded)==S_OK&&!published&&discarded==1&&cache.acquire(92001,92002,changed,invalid)==S_FALSE&&!invalid.valid()&&cache.close()==S_OK,"stale source fence retirement discards instead of publishing a partial or obsolete mesh atlas");
}
}
int main(int argc,char** argv)
{
    namespace test=impostor_mesh_source_test;test::cpu();if(argc==2&&!std::strcmp(argv[1],"--cpu-only"))return 0;require(argc==3&&!std::strcmp(argv[1],"--output"),"usage: --cpu-only | --output <new-directory>");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"hardware mesh source test requires D3D12 debug layer");debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory;Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;Microsoft::WRL::ComPtr<ID3D12Device> device;require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"mesh source hardware DXGI factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at){DXGI_ADAPTER_DESC1 description{};require(SUCCEEDED(adapter->GetDesc1(&description)),"mesh source hardware adapter description");if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))){std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl;break;}adapter.Reset();}
    require(device!=nullptr,"mesh source test refuses a software D3D12 adapter");Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"full bounded mesh source native diagnostic queue");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();D3D12_COMMAND_QUEUE_DESC description{};Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"actual direct mesh source cache queue");
    mesh_spatial_test::diagnosticDevice=device.Get();mesh_spatial_test::diagnosticQueue=queue.Get();spatial_alpha_test::gl_oracle::Context context;glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);impostor_test::Oracle oracle;test::MeshOracle mesh(oracle);
    const auto* renderer=reinterpret_cast<const char*>(glGetString(GL_RENDERER));require(renderer!=nullptr,"independent actual GL renderer");test::Artifacts artifacts(std::filesystem::absolute(std::filesystem::u8path(argv[2])));test::run(artifacts,oracle,mesh,device.Get(),queue.Get());impostor_test::validateDebug();artifacts.report(renderer);
    std::cout<<"PASS native mesh source GPU cacheCases=3 sourcePairs=3 terminalPairs=6 bodyZero=1 linkedSkinned=1 allPixels=1 boundsChanged=0 GLAtlasUploadsToNative=0"<<std::endl;return 0;
}
