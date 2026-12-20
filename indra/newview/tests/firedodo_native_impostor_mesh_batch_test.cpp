// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// An authored hardware proof for ONE physical indexed invocation spanning
// multiple owned nodes. Stock GL source images are references, never inputs.
#pragma push_macro("main")
#undef main
#define main meshBatchUnusedPreviousMain
#include "firedodo_native_impostor_mesh_source_test.cpp"
#undef main
#pragma pop_macro("main")

namespace impostor_mesh_batch_test
{
namespace prior=impostor_mesh_source_test;
namespace base=impostor_test;namespace source=impostor_simple_attachment_test;
namespace gl=base::gl;namespace accepted=legacy_ssr_test;
using namespace firedodo_native;
using Image=base::Image;using Pixel=base::Pixel;using Authored=prior::Authored;
constexpr unsigned side=base::side;static unsigned checks=0;
static void check(bool value,const char* label){++checks;require(value,label);}
static Authored authored(unsigned pose)
{
    const auto original=prior::authored(pose);Authored result;
    for(unsigned physical=0;physical<4;++physical) {
        auto prototype=original.mesh[physical];
        const auto a=prototype.face.image;auto b=a;b.resource+=1000;
        std::array<Pixel,16> pixels{};std::memcpy(pixels.data(),b.mips[0].bytes.data(),b.mips[0].bytes.size());
        for(unsigned texel=0;texel<16;++texel) {
            pixels[texel][0]=.81f-.02f*static_cast<float>(physical);
            pixels[texel][1]=.15f+.07f*static_cast<float>(physical);
            pixels[texel][2]=.08f+.03f*static_cast<float>(texel%4);
            if(prototype.masked)pixels[texel][3]=(texel+texel/4)%2?0.f:1.f;
        }
        std::memcpy(b.mips[0].bytes.data(),pixels.data(),b.mips[0].bytes.size());
        if(prototype.skinned) {
            const auto last=prototype.face.pose.skin.joints[1];
            prototype.face.pose.skin.joints.resize(110,{{1,0,0,0,0,1,0,0,0,0,1,0}});
            prototype.face.pose.skin.joints[109]=last;
            // A shader accidentally compiled with a two-joint bank must not
            // produce the same result by clamping 109 to an identical joint1.
            prototype.face.pose.skin.joints[1][3]+=.73f;
        }
        for(unsigned run=0;run<3;++run) {
            auto draw=prototype;draw.serial=physical+1;
            draw.node=static_cast<std::uint16_t>(run==1?(physical+1)%4:physical);
            draw.face.resource=193000+physical*3+run;draw.face.image=run==1?b:a;
            const float left=(physical%2? .04f:-.94f),bottom=(physical/2? .04f:-.94f);
            const float width=.88f,height=.87f;
            const float x0=left+(run==0?0.f:(run==1?.20f:.52f))*width;
            const float x1=left+(run==0?.43f:1.f)*width;
            const float distance=-draw.face.pose.modelView[11];
            for(unsigned at=0;at<4;++at) {
                auto& vertex=draw.face.vertices[at];
                vertex.position={{(at%2?x1:x0)*distance,(bottom+(at/2?height:0.f))*distance,0}};
                vertex.uv={{at%2?1.17f:.037f,at/2?1.21f:.051f}};
                vertex.weights={{.25f,109.75f,0,0}};
            }
            result.mesh.push_back(std::move(draw));
        }
    }
    return result;
}
static ImpostorGenerationSource batchPacket(const Authored& input)
{
    auto result=prior::packet(input);auto& out=result.meshSource;
    for(auto& node:out.nodes)node.physicalDraws=0;
    out.census.physicalDraws=out.census.crossNodePhysicalDraws=out.census.physicalNodeMemberships=0;
    for(std::size_t first=0;first<input.mesh.size();) {
        const auto serial=input.mesh[first].serial;std::size_t end=first;
        while(end<input.mesh.size()&&input.mesh[end].serial==serial)++end;
        ImpostorMeshSourcePhysical event;event.serial=serial;event.firstRun=first;event.runCount=end-first;
        event.firstIndex=static_cast<std::uint32_t>(17+(serial-1)*29);event.indexCount=static_cast<std::uint32_t>((end-first)*6);
        std::array<bool,ImpostorMeshSourcePacket::maxNodes> seen{};
        for(std::size_t at=first;at<end;++at) {
            out.runSpans.push_back({event.firstIndex+static_cast<std::uint32_t>((at-first)*6),6});
            const auto node=input.mesh[at].node;if(!seen[node]){seen[node]=true;++event.nodeCount;++out.nodes[node].physicalDraws;}
        }
        out.census.crossNodePhysicalDraws+=event.nodeCount>1;out.census.physicalNodeMemberships+=event.nodeCount;
        ++out.census.physicalDraws;out.physical.push_back(event);first=end;
    }
    return result;
}
static void cpu()
{
    prior::cpu();
    for(unsigned pose=0;pose<2;++pose) {
        const auto good=batchPacket(authored(pose));const auto& mesh=good.meshSource;
        check(good.valid()&&mesh.physical.size()==4&&mesh.runSpans.size()==12&&mesh.census.crossNodePhysicalDraws==4&&
            mesh.census.physicalNodeMemberships==8&&mesh.census.physicalDraws==4&&mesh.census.nativeRuns==12&&
            mesh.census.riggedRuns==6&&mesh.census.maskRuns==6&&!mesh.hasAvatar(),
            "complete original cross-node physical tape owns static/rigged SIMPLE/MASK with body zero");
        for(const auto& node:mesh.nodes)check(node.physicalDraws==2,"node census counts each unique physical membership once despite A/B/A repetition");
        for(unsigned mode=0;mode<32;++mode) {
            auto bad=good;auto& m=bad.meshSource;
            switch(mode) {
            case 0:m.physical.clear();break;
            case 1:m.runSpans.clear();break;
            case 2:m.physical.pop_back();break;
            case 3:m.runSpans.pop_back();break;
            case 4:++m.physical[0].firstRun;break;
            case 5:--m.physical[0].runCount;break;
            case 6:m.physical[0].runCount=0;break;
            case 7:m.physical[0].runCount=std::numeric_limits<std::size_t>::max();break;
            case 8:m.physical[0].nodeCount=0;break;
            case 9:m.physical[0].nodeCount=3;break;
            case 10:m.physical[0].nodeCount=129;break;
            case 11:++m.runSpans[0].firstIndex;break;
            case 12:--m.runSpans[1].firstIndex;break;
            case 13:std::swap(m.runSpans[1],m.runSpans[2]);break;
            case 14:m.runSpans[1].indexCount=0;break;
            case 15:m.runSpans[1].indexCount=5;break;
            case 16:m.runSpans[1].indexCount=9;break;
            case 17:m.physical[0].firstIndex=std::numeric_limits<std::uint32_t>::max()-1;break;
            case 18:m.physical[0].indexCount=17;break;
            case 19:m.physical[0].indexCount=0;break;
            case 20:m.physical[0].serial=0;break;
            case 21:m.physical[1].serial=1;break;
            case 22:m.draws[1].physicalSerial=2;break;
            case 23:++m.nodes[0].physicalDraws;break;
            case 24:++m.census.crossNodePhysicalDraws;break;
            case 25:++m.census.physicalNodeMemberships;break;
            case 26:m.draws[1].state.cullEnabled=!m.draws[1].state.cullEnabled;break;
            case 27:m.view.matrices[1].modelView[3]+=.1f;break;
            case 28:m.physical[1].firstRun=0;break;
            case 29:m.draws[1].node=127;break;
            case 30:m.draws[1].family=ImpostorMeshSourceFamily::Mask;break;
            default:m.physical.clear();m.runSpans.clear();m.census.crossNodePhysicalDraws=m.census.physicalNodeMemberships=0;break;
            }
            check(!bad.valid()&&good.valid(),"partial, reordered, overflowing, duplicate, census or mixed-state cross-node tape rejects atomically");
        }
        auto uv=authored(pose);uv.mesh[1].face.textureMatrix[3]+=.2f;
        check(!batchPacket(uv).valid(),"one physical batch cannot claim two animation matrices");
        auto skin=authored(pose);skin.mesh[4].face.pose.skin.joints[109][3]+=.1f;
        check(!batchPacket(skin).valid(),"one physical rigged batch cannot change its actual linked upper palette between nodes");
        auto legacy=prior::packet(prior::authored(pose));check(legacy.valid(),"old empty-tape one-node physical source remains admitted");
        legacy.meshSource.census.physicalNodeMemberships=1;check(!legacy.valid(),"extra census cannot partially activate the new provenance contract");
    }
    ImpostorMeshSourcePacket neutral;check(neutral.neutral(),"default source profile is neutral");neutral.physical.push_back({});check(!neutral.neutral(),"hidden physical tape defeats neutral legacy-profile permission");
    neutral={};neutral.runSpans.push_back({});check(!neutral.neutral(),"hidden original run span defeats neutral legacy-profile permission");
    std::cout<<"PASS native cross-node mesh batch CPU "<<checks<<" checks devices=0 GLContexts=0"<<std::endl;
}
struct BatchOracle
{
    base::Oracle& stock;std::array<GLuint,4> programs{},metadata{};
    PFNGLUNIFORMMATRIX3X4FVPROC palette=gl::entry<PFNGLUNIFORMMATRIX3X4FVPROC>("glUniformMatrix3x4fv");
    PFNGLVERTEXATTRIBIPOINTERPROC integerPointer=gl::entry<PFNGLVERTEXATTRIBIPOINTERPROC>("glVertexAttribIPointer");
    unsigned sourcePhysicalCalls=0;
    static std::string lookup(){return "uniform sampler2D tex0,tex1;flat in int vary_texture_index;\nvec4 diffuseLookup(vec2 uv){if(vary_texture_index==0)return texture(tex0,uv);if(vary_texture_index==1)return texture(tex1,uv);return vec4(1,0,1,1);}\n";}
    explicit BatchOracle(base::Oracle& owner):stock(owner) {
        for(unsigned kind=0;kind<4;++kind)for(unsigned geometry=0;geometry<2;++geometry) {
            const bool weighted=(kind&1u)!=0,mask=kind>=2;auto prefix=stock.prefixSimple()+(weighted?"#define HAS_SKIN 1\n":"");
            const std::string oldLimit="#define MAX_JOINTS_PER_MESH_OBJECT 2\n";
            const auto limitAt=prefix.find(oldLimit);
            check(limitAt!=std::string::npos,"inherited small test palette declaration is explicitly replaced");
            prefix.replace(limitAt,oldLimit.size(),"#define MAX_JOINTS_PER_MESH_OBJECT 110\n");
            if(geometry)prefix.replace(0,prefix.find('\n'),"#version 450 core");
            const auto program=stock.api.glCreateProgram();(geometry?metadata:programs)[kind]=program;
            stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/objects/indexedTextureV.glsl"));
            if(weighted)stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/avatar/objectSkinV.glsl"));
            stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/deferred/diffuseV.glsl"));
            if(!geometry) {
                for(const char* file:{"class1/deferred/deferredUtil.glsl","class1/deferred/globalF.glsl"})stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(file));
                stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+lookup()+alpha_ssr_test::sourceFile(mask?"class1/deferred/diffuseAlphaMaskIndexedF.glsl":"class1/deferred/diffuseIndexedF.glsl"));
                stock.outputLocation(program,0,"frag_data");
            } else {
                stock.attach(program,GL_FRAGMENT_SHADER,prefix+lookup()+R"(
uniform int masked,triangleBase;uniform float minimum_alpha;
in vec4 vertex_color;in vec2 vary_texcoord0;out vec4 frag_color;
void main(){vec4 c=diffuseLookup(vary_texcoord0)*vertex_color;
if(masked!=0&&c.a<minimum_alpha)discard;
frag_color=vec4(dFdxFine(gl_FragCoord.z),-dFdyFine(gl_FragCoord.z),float(triangleBase+gl_PrimitiveID),1);}
)");stock.outputLocation(program,0,"frag_color");
            }
            stock.link(program,geometry?"independent physical-batch original triangle provenance":"unchanged actual indexed static/rigged SIMPLE/MASK program");
            if(weighted) {
                const auto active=gl::entry<PFNGLGETACTIVEUNIFORMPROC>("glGetActiveUniform");
                GLint uniforms=0;stock.api.glGetProgramiv(program,GL_ACTIVE_UNIFORMS,&uniforms);
                bool found=false;
                for(GLint at=0;at<uniforms;++at) {
                    std::array<GLchar,256> name{};GLsizei length=0;GLint count=0;GLenum type=0;
                    active(program,static_cast<GLuint>(at),static_cast<GLsizei>(name.size()),&length,&count,&type,name.data());
                    if(std::strcmp(name.data(),"matrixPalette[0]")==0 || std::strcmp(name.data(),"matrixPalette")==0) {
                        check(count==110 && type==GL_FLOAT_MAT3x4,"actual linked source and metadata GL programs expose all110 skin joints");
                        found=true;
                    }
                }
                check(found && stock.api.glGetUniformLocation(program,"matrixPalette[109]")>=0 &&
                    stock.api.glGetUniformLocation(program,"matrixPalette[110]")<0,"actual linked upper joint is109, never clamped to a two-joint bank");
            }
        }
    }
    void physical(const Authored& input,std::size_t first,std::size_t end,bool geometry=false,unsigned triangleBase=1) {
        const auto& head=input.mesh[first];const auto& face=head.face;auto& api=stock.api;
        const auto program=(geometry?metadata:programs)[(head.masked?2u:0u)+(head.skinned?1u:0u)];stock.program=program;api.glUseProgram(program);
        auto clip=face.pose.modelViewProjection;for(unsigned at=0;at<4;++at)clip[8+at]=2*face.pose.modelViewProjection[8+at]-face.pose.modelViewProjection[12+at];
        stock.matrix(api.glGetUniformLocation(program,head.skinned?"projection_matrix":"modelview_projection_matrix"),1,GL_TRUE,clip.data());
        stock.matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,face.pose.modelView.data());stock.matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,face.textureMatrix.data());
        std::array<float,9> normal{};for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)normal[r*3+c]=face.pose.normalTransform[r*4+c];
        api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());
        if(head.skinned) {check(face.pose.skin.joints.size()==110 && face.pose.skin.joints[1]!=face.pose.skin.joints[109],"joint1 and used joint109 are deliberately distinct before the actual physical GL draw");
            std::vector<std::array<float,12>> rows;for(const auto& joint:face.pose.skin.joints)rows.push_back(skinJointFromOpenGL(joint));
            palette(api.glGetUniformLocation(program,"matrixPalette"),static_cast<GLsizei>(rows.size()),GL_FALSE,rows[0].data());}
        if(head.masked)stock.uniformFloat(api.glGetUniformLocation(program,"minimum_alpha"),face.state.minimumAlpha);
        if(geometry){api.glUniform1i(api.glGetUniformLocation(program,"masked"),head.masked?1:0);api.glUniform1i(api.glGetUniformLocation(program,"triangleBase"),static_cast<GLint>(triangleBase));}
        std::array<GLuint,2> textures{};glGenTextures(2,textures.data());
        for(unsigned slot=0;slot<2;++slot) {
            const auto& image=input.mesh[first+slot].face.image;const auto& mip=image.mips[0];const unsigned unit=slot?3:7;
            api.glActiveTexture(GL_TEXTURE0+unit);glBindTexture(GL_TEXTURE_2D,textures[slot]);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,mip.bytes.data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
            api.glUniform1i(api.glGetUniformLocation(program,slot?"tex1":"tex0"),static_cast<GLint>(unit));
        }
        const auto physicalFirst=static_cast<std::uint32_t>(17+(head.serial-1)*29);
        std::vector<GrassVertex> vertices;std::vector<std::uint32_t> selectors,indices(physicalFirst,0);
        for(std::size_t run=first;run<end;++run) {
            const auto& part=input.mesh[run];const auto offset=static_cast<std::uint32_t>(vertices.size());
            vertices.insert(vertices.end(),part.face.vertices.begin(),part.face.vertices.end());
            selectors.insert(selectors.end(),4,run==first+1?1u:0u);
            for(auto index:part.face.indices)indices.push_back(offset+index);
        }
        std::array<GLuint,3> buffers{};api.glGenBuffers(3,buffers.data());api.glBindVertexArray(stock.vao);api.glBindBuffer(GL_ARRAY_BUFFER,buffers[0]);api.glBufferData(GL_ARRAY_BUFFER,vertices.size()*sizeof(GrassVertex),vertices.data(),GL_STATIC_DRAW);
        api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffers[1]);api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,indices.size()*sizeof(std::uint32_t),indices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled;const auto field=[&](const char* name,unsigned size,GLenum type,bool normalized,std::size_t offset) {
            const auto at=stock.attribute(program,name);if(at<0)return;stock.enable(at);stock.pointer(at,size,type,normalized?GL_TRUE:GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offset));enabled.push_back(at);};
        field("position",3,GL_FLOAT,false,offsetof(GrassVertex,position));field("normal",3,GL_FLOAT,false,offsetof(GrassVertex,normal));field("texcoord0",2,GL_FLOAT,false,offsetof(GrassVertex,uv));
        field("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(GrassVertex,color));field("weight4",4,GL_FLOAT,false,offsetof(GrassVertex,weights));
        const auto selector=stock.attribute(program,"texture_index");check(selector>=0,"actual physical stock batch uses integer texture selection");api.glBindBuffer(GL_ARRAY_BUFFER,buffers[2]);api.glBufferData(GL_ARRAY_BUFFER,selectors.size()*sizeof(std::uint32_t),selectors.data(),GL_STATIC_DRAW);
        stock.enable(selector);integerPointer(selector,1,GL_UNSIGNED_INT,sizeof(std::uint32_t),nullptr);enabled.push_back(selector);
        glEnable(GL_DEPTH_TEST);glDepthFunc(geometry?GL_EQUAL:GL_LEQUAL);glDepthMask(geometry?GL_FALSE:GL_TRUE);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);
        glDrawElements(GL_TRIANGLES,static_cast<GLsizei>(indices.size()-physicalFirst),GL_UNSIGNED_INT,
            reinterpret_cast<const void*>(static_cast<std::uintptr_t>(physicalFirst)*sizeof(std::uint32_t)));if(!geometry)++sourcePhysicalCalls;
        for(auto at:enabled)stock.disable(at);api.glDeleteBuffers(3,buffers.data());glDeleteTextures(2,textures.data());glDepthMask(GL_TRUE);
        check(glGetError()==GL_NO_ERROR&&gl::errors==0,"one actual physical GL draw spans several owned node/texture ranges without importing an image");
    }
    void all(const Authored& input,bool geometry=false) {
        unsigned triangle=1;for(std::size_t first=0;first<input.mesh.size();) {std::size_t end=first;while(end<input.mesh.size()&&input.mesh[end].serial==input.mesh[first].serial)++end;
            physical(input,first,end,geometry,triangle);triangle+=static_cast<unsigned>((end-first)*2);first=end;}
    }
    Image generate(base::GlTargets& target,const Authored& input) {target.bind();all(input);impostor_post_test::mask(stock);return target.read();}
    std::array<Pixel,side*side> geometry(base::GlTargets& target,const Authored& input) {
        auto& api=stock.api;GLuint texture=0,fbo=0;glGenTextures(1,&texture);api.glActiveTexture(GL_TEXTURE0+14);glBindTexture(GL_TEXTURE_2D,texture);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,nullptr);api.glGenFramebuffers(1,&fbo);api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,target.depth,0);glDrawBuffer(GL_COLOR_ATTACHMENT0);
        check(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"independent GL provenance shares only its original stock D24");glViewport(0,0,side,side);glDisable(GL_SCISSOR_TEST);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glClearColor(0,0,0,0);glClear(GL_COLOR_BUFFER_BIT);all(input,true);
        std::array<Pixel,side*side> bottom{},result{};glReadBuffer(GL_COLOR_ATTACHMENT0);glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,bottom.data());
        for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x)result[y*side+x]=bottom[(side-1-y)*side+x];
        api.glBindFramebuffer(GL_FRAMEBUFFER,target.fbo);api.glDeleteFramebuffers(1,&fbo);glDeleteTextures(1,&texture);check(glGetError()==GL_NO_ERROR,"independent all-pixel physical triangle provenance readback");return result;
    }
    ~BatchOracle(){stock.api.glUseProgram(0);for(auto program:programs)stock.api.glDeleteProgram(program);for(auto program:metadata)stock.api.glDeleteProgram(program);}
};
struct Artifacts
{
    std::filesystem::path folder;unsigned sources=0,terminals=0,metadataPairs=0;std::array<unsigned,3> controls{};
    explicit Artifacts(const std::filesystem::path& path):folder(path){check(!path.empty()&&!std::filesystem::exists(path)&&std::filesystem::create_directories(path),"cross-node evidence directory is create-only");}
    void image(const std::string& name,const Image& value){std::ofstream file(folder/(name+".f32"),std::ios::binary);for(const auto& plane:value.planes)file.write(reinterpret_cast<const char*>(plane.data()),sizeof(plane));file.write(reinterpret_cast<const char*>(value.depth.data()),sizeof(value.depth));check(file.good(),"all original material/depth samples saved before comparison");}
    void pair(const std::string& name,const Image& actual,const Image& reference,bool sourcePair,bool compare=true){image(name+"-native",actual);image(name+"-reference",reference);if(compare){if(sourcePair){base::compareAtlas(actual,reference,name.c_str());++sources;}else{source::compare(actual,reference,name.c_str());++terminals;}}}
    void geometry(unsigned at,const std::array<Pixel,side*side>& native,const std::array<Pixel,side*side>& reference) {
        const std::string prefix="case"+std::to_string(at)+"-geometry";
        for(unsigned which=0;which<2;++which){const auto& values=which?reference:native;std::ofstream file(folder/(prefix+(which?"-reference.f32":"-native.f32")),std::ios::binary);file.write(reinterpret_cast<const char*>(values.data()),sizeof(values));check(file.good(),"all independent original geometry pixels saved");}
        unsigned covered=0;for(unsigned pixel=0;pixel<side*side;++pixel)for(unsigned lane=0;lane<4;++lane) {
            check(std::isfinite(native[pixel][lane])&&std::isfinite(reference[pixel][lane]),"finite original physical provenance");
            check(lane<2?std::fabs(native[pixel][lane]-reference[pixel][lane])<.00002f:native[pixel][lane]==reference[pixel][lane],"original physical triangle identity and gradients match independently drawn GL at every pixel");
            if(lane==3)covered+=native[pixel][lane]==1;
        }
        check(covered>0&&covered<side*side,"actual covered and uncovered cross-node source pixels");++metadataPairs;
    }
    void report(const char* renderer,unsigned physicalCalls){check(sources==2&&terminals==4&&metadataPairs==2&&physicalCalls==8&&controls[0]&&controls[1]&&controls[2],"all cross-node cache/terminal/provenance and negative controls completed");
        std::ofstream file(folder/"report.json");file<<"{\n\"schema\":\"firedodo-native-impostor-mesh-batch-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,\"nativeCacheUsed\":true,\"GLRenderer\":"<<std::quoted(renderer)<<",\n\"width\":16,\"height\":16,\"sourcePairs\":2,\"terminalPairs\":4,\"metadataPairs\":2,\"sourceCases\":[\"cross-node-pose0\",\"cross-node-pose1\"],\"sourcePhysicalGLCalls\":"<<physicalCalls<<",\"physicalDraws\":4,\"nativeRuns\":12,\"linkedNodes\":4,\"crossNodePhysicalDraws\":4,\"physicalNodeMemberships\":8,\"riggedRuns\":6,\"maskRuns\":6,\"jointBankSize\":110,\"upperJointIndex\":109,\"systemBodyDraws\":0,\n\"sourceRasterMode\":3,\"sourceYMirrored\":true,\"sourceSamplingPolicy\":\"canonical-reference\",\"identityPaletteChangedPixels\":"<<controls[0]<<",\"omittedNodePartChangedPixels\":"<<controls[1]<<",\"reorderedPartChangedPixels\":"<<controls[2]<<",\"stalePendingDiscarded\":1,\"producerFenceHeld\":true,\"consumerFenceHeld\":true,\"sourceAuthoringExpired\":true,\"allOriginalPixelsCompared\":true,\"boundsChanged\":false,\"GLAtlasUploadsToNative\":0,\"liveViewerExecuted\":false,\"liveAdmissionMeasured\":false,\"productionPerformanceMeasured\":false\n}\n";check(file.good(),"completed cross-node hardware report saved after debug validation");}
};
static void run(Artifacts& output,base::Oracle& oracle,BatchOracle& batch,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    Image firstReference,firstNative;Authored firstAuthored;
    for(unsigned at=0;at<2;++at) {
        auto input=authored(at);auto sourcePacket=batchPacket(input);check(sourcePacket.valid(),"whole physical cross-node source valid before native cache allocation");base::GlTargets sourceAtlas(oracle,true);
        const auto reference=batch.generate(sourceAtlas,input);const auto geometry=batch.geometry(sourceAtlas,input);const auto camera=sourcePacket.meshSource.depthCamera;
        if(!at){firstAuthored=input;firstReference=reference;}input={};auto image=prior::cached(device,queue,std::move(sourcePacket));const auto actual=prior::observe(device,queue,image);
        output.pair("case"+std::to_string(at)+"-source",actual.image,reference,true);output.geometry(at,actual.geometry,geometry);if(!at)firstNative=actual.image;else check(prior::different(firstNative,actual.image)>0,"both source pose/UV variants actually alter published native pixels");
        auto planar=base::billboard(image);planar.state.cullEnabled=false;base::GlTargets target(oracle,false);target.bind();oracle.terminalDraw(planar,sourceAtlas);
        output.pair("case"+std::to_string(at)+"-planar",base::consume(device,queue,base::frame({planar}),true),target.read(),false);
        auto depth=planar;depth.depthCamera=source::camera(901);depth.modelViewProjection=source::multiply(depth.depthCamera.projection,depth.depthCamera.view);source::DepthOracle depthOracle(oracle,0);target.bind();depthOracle.draw(depth,sourceAtlas,camera);
        output.pair("case"+std::to_string(at)+"-depth",base::consume(device,queue,base::frame({depth}),true),target.read(),false);
    }
    const std::array<const char*,3> names{{"identity-palette","omitted-node-part","reordered-part"}};
    for(unsigned control=0;control<3;++control) {
        auto altered=firstAuthored;if(!control){for(auto& draw:altered.mesh)if(draw.skinned)for(auto& joint:draw.face.pose.skin.joints)joint={{1,0,0,0,0,1,0,0,0,0,1,0}};}
        else if(control==1)altered.mesh.pop_back();else std::swap(altered.mesh[1],altered.mesh[2]);
        const auto value=prior::observe(device,queue,prior::cached(device,queue,batchPacket(altered))).image;output.controls[control]=prior::different(value,firstNative);check(output.controls[control]>0,"palette, omitted owned part and coplanar reordering each alter actual cache pixels");output.pair(std::string("control-")+names[control],value,firstReference,true,false);
    }
    NativeImpostorCache cache;const ImpostorCacheStamp initial{1,1,1},changed{2,1,1};check(cache.create(device,queue,prior::backend)==S_OK&&cache.invalidate(92001,92002,initial)==S_OK,"independent cross-node stale generation lineage");
    {prior::Gate held(device,queue);const auto start=accepted::info->GetNumStoredMessages();check(cache.request(batchPacket(firstAuthored),initial)==S_OK&&cache.invalidate(92001,92002,changed)==S_OK,"dirty change revokes whole held cross-node physical generation");base::samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages());base::clearSpans.emplace_back(start,accepted::info->GetNumStoredMessages());held.release();prior::drain(device,queue);}
    std::size_t published=0,discarded=0;NativeImpostorAtlasImage invalid;check(cache.poll(&published,&discarded)==S_OK&&!published&&discarded==1&&cache.acquire(92001,92002,changed,invalid)==S_FALSE&&!invalid.valid()&&cache.close()==S_OK,"stale physical batch retires without publishing incomplete or obsolete atlas");
}
}
int main(int argc,char** argv)
{
    namespace test=impostor_mesh_batch_test;test::cpu();if(argc==2&&!std::strcmp(argv[1],"--cpu-only"))return 0;require(argc==3&&!std::strcmp(argv[1],"--output"),"usage: --cpu-only | --output <new-directory>");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"cross-node hardware proof requires D3D12 debug layer");debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory;Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;Microsoft::WRL::ComPtr<ID3D12Device> device;require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"cross-node hardware DXGI factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at){DXGI_ADAPTER_DESC1 description{};require(SUCCEEDED(adapter->GetDesc1(&description)),"cross-node hardware adapter description");if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))){std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl;break;}adapter.Reset();}
    require(device!=nullptr,"cross-node proof refuses software D3D12 adapter");Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"full bounded cross-node native diagnostic queue");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();D3D12_COMMAND_QUEUE_DESC description{};Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"actual cross-node source/consumer direct queue");
    mesh_spatial_test::diagnosticDevice=device.Get();mesh_spatial_test::diagnosticQueue=queue.Get();spatial_alpha_test::gl_oracle::Context context;glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);impostor_test::Oracle oracle;test::BatchOracle batch(oracle);
    const auto* renderer=reinterpret_cast<const char*>(glGetString(GL_RENDERER));require(renderer!=nullptr,"independent actual stock GL renderer");test::Artifacts artifacts(std::filesystem::absolute(std::filesystem::u8path(argv[2])));test::run(artifacts,oracle,batch,device.Get(),queue.Get());impostor_test::validateDebug();artifacts.report(renderer,batch.sourcePhysicalCalls);
    std::cout<<"PASS native cross-node mesh source GPU cacheCases=2 sourcePairs=2 terminalPairs=4 metadataPairs=2 physicalGLCalls=8 nativeRunsPerCase=12 allPixels=1 boundsChanged=0 GLAtlasUploadsToNative=0"<<std::endl;return 0;
}
