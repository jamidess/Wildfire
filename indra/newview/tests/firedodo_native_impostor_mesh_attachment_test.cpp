// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Genuine indexed, noncoplanar SIMPLE mesh roots through the source collector,
// native cache and planar/depth consumers. Viewer mesh assets and classification
// remain a separate manual gate. GL images are independent observations only.
#pragma push_macro("main")
#undef main
#define main meshAttachmentUnusedSimpleMain
#include "firedodo_native_impostor_simple_attachment_test.cpp"
#undef main
#pragma pop_macro("main")

namespace impostor_mesh_attachment_test
{
namespace source=impostor_simple_attachment_test;
namespace two=impostor_two_attachment_test;
namespace base=impostor_test;
using Image=base::Image;
using Pixel=base::Pixel;
using Matrix=source::Matrix;
using Pass=ImpostorGenerationCapturePass;
constexpr unsigned side=base::side;
constexpr Id frame=801,backend=1703,mainFrame=901;
constexpr std::uintptr_t avatarCookie=38901;
static unsigned cpuChecks=0,sourcePairs=0,planarPairs=0,depthPairs=0,heldSources=0,soleConsumers=0;
static unsigned omittedPixels=0,indexPixels=0,posePixels=0,normalPixels=0,cullPixels=0,uvPixels=0,tintPixels=0;
static unsigned meshPixels=0,meshPlanarDepthPixels=0;
static unsigned metadataPairs=0,metadataPixels=0,metadataGradientPixels=0,rotatedPairs=0,metadataOffDepthPixels=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }

struct Mesh
{
    std::array<GrassVertex,6> vertices{};
    // Shared vertices on a closed asymmetric octahedron: four near and four
    // far triangles. This cannot be represented as a relabeled screen quad.
    std::array<std::uint32_t,24> indices{{0,2,5, 0,5,4, 0,4,3, 0,3,2,
                                        1,5,2, 1,4,5, 1,3,4, 1,2,3}};
    SkyTextureSnapshot image;
    GrassDrawMatrices pose;
    Matrix animation=source::identity();
    AvatarDrawState state;
    std::uintptr_t cookie=38911;
    Id resource=38921;
    explicit Mesh(unsigned root=0,bool mirrored=false)
    {
        const std::array<std::array<float,3>,6> points{{{{-.08f,.07f,.43f}},{{.12f,-.09f,-.46f}},
            {{-.58f,-.04f,0}},{{.04f,.69f,.01f}},{{.51f,.02f,-.02f}},{{-.03f,-.61f,.015f}}}};
        for(unsigned at=0;at<vertices.size();++at) {
            auto& vertex=vertices[at]; vertex.position=points[at]; vertex.normal=points[at];
            require(normalizeAvatarVector(vertex.normal),"authored indexed mesh has nonzero smooth vertex normals");
            vertex.uv={{.17f+.19f*float(at%3),.13f+.31f*float(at/3)}};
            vertex.color={{static_cast<std::uint8_t>(121+at*13),static_cast<std::uint8_t>(211-at*11),
                static_cast<std::uint8_t>(83+at*17),static_cast<std::uint8_t>(root?63:191)}};
        }
        state.scope=AvatarDrawScope::ImpostorGeneration; state.minimumAlpha=0;
        state.cullEnabled=true; state.cullFace=GL_BACK; state.frontFace=GL_CCW;
        pose.modelView={{.64f,-.44f,0,-.42f,.48f,.88f,0,.04f,0,0,.75f,-1.25f,0,0,0,1}};
        pose.normalTransform={{1.f,-6.f/11.f,0,0,.75f,8.f/11.f,0,0,0,0,4.f/3.f,0}};
        if(root) {
            pose.modelView={{.56f,0,0,.64f,0,.62f,0,-.2f,0,0,.5f,-1.35f,0,0,0,1}};
            pose.normalTransform={{1.f/.56f,0,0,0,0,1.f/.62f,0,0,0,0,2,0}};
        }
        if(mirrored) {
            for(unsigned row=0;row<3;++row) { pose.modelView[row*4]=-pose.modelView[row*4]; pose.normalTransform[row*4]=-pose.normalTransform[row*4]; }
            state.frontFace=GL_CW;
        }
        pose.modelViewProjection=source::multiply(source::projection(),pose.modelView);
        animation={{.73f,.11f,0,.2137f,-.09f,.81f,0,.1731f,0,0,1,0,0,0,0,1}};
        image=frozen_pbr::texture(38931+root,root?std::initializer_list<Pixel>{{.13f,.71f,.23f,1},{.74f,.21f,.19f,1},{.28f,.35f,.81f,1},{.83f,.57f,.12f,1}}:
            std::initializer_list<Pixel>{{.69f,.14f,.28f,1},{.17f,.76f,.31f,1},{.22f,.38f,.83f,1},{.81f,.63f,.11f,1}},2,2);
        cookie+=root; resource+=root;
    }
    GrassDrawSource draw() const {
        GrassDrawSource result; result.resource=resource; result.revision=1;
        result.vertices=vertices.data(); result.vertexCount=vertices.size(); result.indices=indices.data(); result.indexCount=indices.size();
        result.texture=&image; result.textureMatrix=animation; result.alphaCutoff=0; return result;
    }
};
static std::vector<base::Fixture> body()
{
    auto result=source::Case(1).body;
    for(auto& draw:result) draw.state.scope=AvatarDrawScope::ImpostorGeneration;
    return result;
}
static ImpostorGenerationSource collect(const std::vector<Mesh>& meshes)
{
    require(meshes.size()<=2,"mesh regression uses original bounded two-root admission");
    ImpostorGenerationCaptureFlags flags;
    for(std::size_t at=0;at<meshes.size();++at) {
        flags.approvedSimpleAttachmentCookies[at]=meshes[at].cookie;
        flags.approvedSimpleAttachmentMeshRoots[at]=true;
    }
    flags.attachmentDraws=meshes.size(); ImpostorGenerationCapture collector;
    const ImpostorIdentity identity{1701,1702,1,backend}; const ImpostorCacheStamp stamp{1,1,1}; const auto camera=source::camera(frame);
    require(collector.arm(frame,backend)&&collector.begin(identity,avatarCookie,stamp,{side,side},flags,&camera),
        "actual source collector admits complete mesh-root metadata before owning geometry or materials");
    Id serial=0; ImpostorGenerationCensus census; census.complete=true;
    if(!meshes.empty()) {
        require(collector.beginPass(Pass::DeferredSimple),"indexed mesh roots execute in the one ordinary SIMPLE prefix");
        for(const auto& mesh:meshes) {
            const auto draw=mesh.draw();
            require(collector.simpleAttachmentDraw(avatarCookie,++serial,mesh.cookie,draw,mesh.pose,mesh.state),
                "collector owns original shared vertex/index topology and exact approved mesh root");
            ++census.simpleAttachmentDraws; ++census.simpleAttachmentMeshRoots; ++census.simpleAttachmentMeshDraws;
            census.simpleAttachmentMeshVertices+=mesh.vertices.size(); census.simpleAttachmentMeshIndices+=mesh.indices.size();
        }
        require(collector.endPass(meshes.size()),"all executed indexed mesh draws enter complete source census");
    }
    const auto avatar=body();
    for(const auto pass:{Pass::DeferredRigid,Pass::DeferredBody}) {
        require(collector.beginPass(pass),"ordinary complete avatar source follows indexed meshes"); std::size_t count=0;
        for(const auto& fixture:avatar) if(fixture.pose.body==(pass==Pass::DeferredBody)) {
            const auto draw=fixture.draw(38941+serial);
            require(collector.deferredDraw(avatarCookie,++serial,draw,fixture.pose),"unchanged body/rigid source input joins mesh prefix");
            ++count; census.opaqueBodyDraws+=fixture.pose.body; census.rigidEyeDraws+=!fixture.pose.body;
        }
        require(collector.endPass(count),"body/rigid source census remains complete");
    }
    require(collector.beginPass(Pass::DeferredNoop)&&collector.endPass(0),"explicit source no-op boundary is retained");
    for(const auto pass:{Pass::Post0,Pass::Post1})
        require(collector.beginPass(pass,nullptr,true)&&collector.endPass(0),"both accepted post phases are explicitly empty");
    require(collector.finish(identity,avatarCookie,census),"complete mesh/source identity and all physical boundaries finish atomically");
    ImpostorGenerationSource output;
    require(collector.take(output)&&output.valid()&&!output.hasAvatarPost&&
        output.census.simpleAttachmentMeshRoots==meshes.size()&&output.census.simpleAttachmentMeshDraws==meshes.size()&&
        output.census.simpleAttachmentMeshVertices==6*meshes.size()&&output.census.simpleAttachmentMeshIndices==24*meshes.size()&&
        output.simpleAttachmentMeshDrawMask==((1u<<meshes.size())-1),
        "collector derives exact mesh root/draw/vertex/index totals and physical draw mask from real owned topology");
    return output;
}
static void cpu()
{
    std::vector<Mesh> meshes{Mesh{},Mesh(1)}; auto packet=collect(meshes);
    check(packet.simpleAttachment.vertices().size()==12&&packet.simpleAttachment.indices().size()==48&&
        packet.simpleAttachment.draws().size()==2&&packet.simpleAttachment.textures().size()==2,
        "two genuine indexed octahedra retain shared topology and independent per-root texture assets");
    const auto prior=packet.simpleAttachment.indices()[0];
    const auto priorTexel=packet.simpleAttachment.textures()[0].mips[0].bytes[0];
    meshes[0].indices[0]=5; meshes[0].vertices[0].position[0]=99;
    meshes[0].image.mips[0].bytes[0]=0;
    check(packet.valid()&&packet.simpleAttachment.indices()[0]==prior&&packet.simpleAttachment.vertices()[0].position[0]!=99&&
        packet.simpleAttachment.textures()[0].mips[0].bytes[0]==priorTexel,
        "source collector owns mesh indices, vertices and materials beyond caller mutations");
    for(unsigned mode=0;mode<5;++mode) {
        auto wrong=packet;
        if(mode==0) ++wrong.census.simpleAttachmentMeshRoots;
        else if(mode==1) ++wrong.census.simpleAttachmentMeshDraws;
        else if(mode==2) ++wrong.census.simpleAttachmentMeshVertices;
        else if(mode==3) ++wrong.census.simpleAttachmentMeshIndices;
        else wrong.simpleAttachmentMeshDrawMask=1;
        check(!wrong.valid()&&packet.valid(),"forged mesh census/mask cannot relabel incomplete or different owned topology");
    }
    const auto single=collect({Mesh{}}); check(single.census.simpleAttachmentMeshRoots==1&&single.simpleAttachmentMeshDrawMask==1,
        "single indexed mesh retains the same strict complete source contract");
    std::cout<<"[PASS] SIMPLE_MESH_ATTACHMENT CPU="<<cpuChecks<<" devices=0 GLContexts=0 genuineIndexedTopology=1\n";
}

// The unchanged stock SIMPLE texture program receives the original shared
// vertex array and real element buffer in one geometry-indexed GL draw/root.
// This does not claim coverage of the viewer texture-indexed shader variant.
struct IndexedOracle
{
    base::Oracle& stock; source::SimpleOracle simple;
    explicit IndexedOracle(base::Oracle& owner):stock(owner),simple(owner) {}
    void draw(const Mesh& mesh)
    {
        auto& api=stock.api; stock.program=simple.program; api.glUseProgram(simple.program);
        auto clip=mesh.pose.modelViewProjection;
        for(unsigned column=0;column<4;++column) clip[8+column]=2*clip[8+column]-mesh.pose.modelViewProjection[12+column];
        stock.matrix(api.glGetUniformLocation(simple.program,"modelview_projection_matrix"),1,GL_TRUE,clip.data());
        stock.matrix(api.glGetUniformLocation(simple.program,"modelview_matrix"),1,GL_TRUE,mesh.pose.modelView.data());
        stock.matrix(api.glGetUniformLocation(simple.program,"texture_matrix0"),1,GL_TRUE,mesh.animation.data());
        std::array<float,9> normal{}; for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) normal[r*3+c]=mesh.pose.normalTransform[r*4+c];
        api.glUniformMatrix3fv(api.glGetUniformLocation(simple.program,"normal_matrix"),1,GL_TRUE,normal.data());
        GLuint texture=0; glGenTextures(1,&texture); api.glActiveTexture(GL_TEXTURE0+5); glBindTexture(GL_TEXTURE_2D,texture);
        const auto& mip=mesh.image.mips[0]; glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,static_cast<GLsizei>(mip.width),
            static_cast<GLsizei>(mip.height),0,GL_RGBA,GL_FLOAT,mip.bytes.data());
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        const auto wrap=[](SkyTextureWrap value){return value==SkyTextureWrap::Repeat?GL_REPEAT:(value==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE);};
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(mesh.image.u)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(mesh.image.v));
        api.glUniform1i(api.glGetUniformLocation(simple.program,"diffuseMap"),5);
        std::array<GLuint,2> buffers{}; api.glGenBuffers(2,buffers.data()); api.glBindVertexArray(stock.vao);
        api.glBindBuffer(GL_ARRAY_BUFFER,buffers[0]); api.glBufferData(GL_ARRAY_BUFFER,sizeof(mesh.vertices),mesh.vertices.data(),GL_STATIC_DRAW);
        api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffers[1]); api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof(mesh.indices),mesh.indices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled; const auto field=[&](const char* name,unsigned size,GLenum type,bool normalized,std::size_t offset) {
            const auto location=stock.attribute(simple.program,name); require(location>=0,"unchanged indexed SIMPLE vertex field is active");
            stock.enable(location); stock.pointer(location,size,type,normalized?GL_TRUE:GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offset)); enabled.push_back(location);
        };
        field("position",3,GL_FLOAT,false,offsetof(GrassVertex,position)); field("normal",3,GL_FLOAT,false,offsetof(GrassVertex,normal));
        field("texcoord0",2,GL_FLOAT,false,offsetof(GrassVertex,uv)); field("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(GrassVertex,color));
        glEnable(GL_DEPTH_TEST); glDepthFunc(mesh.state.depthFunction); glDepthMask(mesh.state.depthWrite?GL_TRUE:GL_FALSE);
        if(mesh.state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
        glCullFace(mesh.state.cullFace); glFrontFace(mesh.state.frontFace); glDisable(GL_BLEND);
        glDrawElements(GL_TRIANGLES,static_cast<GLsizei>(mesh.indices.size()),GL_UNSIGNED_INT,nullptr);
        for(auto location:enabled) stock.disable(location); api.glDeleteBuffers(2,buffers.data()); glDeleteTextures(1,&texture);
        require(glGetError()==GL_NO_ERROR&&base::gl::errors==0,"independent actual indexed stock mesh draw has no GL diagnostics");
    }
};
static Image stockGenerate(base::Oracle& stock,IndexedOracle& indexed,base::GlTargets& target,const std::vector<Mesh>& meshes)
{
    target.bind(); for(const auto& mesh:meshes) indexed.draw(mesh);
    for(const auto& fixture:body()) stock.draw(fixture);
    impostor_post_test::mask(stock); return target.read();
}

// Independent GL provenance for arbitrary indexed triangles. Unlike the old
// quad fixture this accepts interpolated per-vertex shading normals. Metadata
// is authored by original GL geometry at its actual GL D24 winners, never by a
// native normal/depth readback. Root alpha is intentionally constant so its
// canonical material signature can distinguish it from avatar geometry.
struct GeometryOracle
{
    base::Oracle& stock; GLuint texture=0,fbo=0,program=0; std::array<Pixel,side*side> owners{};
    GeometryOracle(base::Oracle& owner,const base::GlTargets& atlas,const std::vector<Mesh>& meshes):stock(owner)
    {
        auto& api=stock.api; auto prefix=stock.prefixSimple(); prefix.replace(0,prefix.find('\n'),"#version 450 core"); program=api.glCreateProgram();
        stock.attach(program,GL_VERTEX_SHADER,prefix+R"(
uniform mat4 sourceMVP;uniform mat3 sourceNormal;
in vec3 position,normal;out vec3 expectedNormal;
void main(){gl_Position=sourceMVP*vec4(position,1);expectedNormal=normalize(sourceNormal*normal);}
)");
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl"));
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+R"(
uniform sampler2D sourceNormalMap,sourceDiffuse;uniform float environment;uniform int triangleBase;
in vec3 expectedNormal;out vec4 frag_color;
vec4 encodeNormal(vec3 n,float env,float flag);
void main(){vec2 gradient=vec2(dFdxFine(gl_FragCoord.z),-dFdyFine(gl_FragCoord.z));ivec2 pixel=ivec2(gl_FragCoord.xy);
vec3 expected=encodeNormal(normalize(expectedNormal),environment,GBUFFER_FLAG_HAS_ATMOS).xyz;
if(any(greaterThan(abs(texelFetch(sourceNormalMap,pixel,0).xyz-expected),vec3(.00006)))||texelFetch(sourceDiffuse,pixel,0).a<.01)discard;
frag_color=vec4(gradient,float(triangleBase+gl_PrimitiveID),1);}
)");
        stock.outputLocation(program,0,"frag_color"); stock.link(program,"independent indexed mesh triangle/depth-gradient oracle");
        glGenTextures(1,&texture); api.glActiveTexture(GL_TEXTURE0+12); glBindTexture(GL_TEXTURE_2D,texture);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        api.glGenFramebuffers(1,&fbo); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,atlas.depth,0); glDrawBuffer(GL_COLOR_ATTACHMENT0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"mesh provenance shares only independent GL source D24");
        glViewport(0,0,side,side); glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        glClearColor(0,0,0,0); glClear(GL_COLOR_BUFFER_BIT); api.glUseProgram(program); stock.program=program;
        for(unsigned role=0;role<2;++role) {
            api.glActiveTexture(GL_TEXTURE0+10+role); glBindTexture(GL_TEXTURE_2D,atlas.colors[role?0:2]);
            api.glUniform1i(api.glGetUniformLocation(program,role?"sourceDiffuse":"sourceNormalMap"),10+role);
        }
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_EQUAL); glDepthMask(GL_FALSE); unsigned triangleBase=1;
        for(const auto& mesh:meshes) {
            for(const auto& vertex:mesh.vertices) require(vertex.color[3]==mesh.vertices[0].color[3],"mesh provenance has an exact constant root environment signature");
            auto clip=mesh.pose.modelViewProjection;
            for(unsigned c=0;c<4;++c) clip[8+c]=2*clip[8+c]-mesh.pose.modelViewProjection[12+c];
            stock.matrix(api.glGetUniformLocation(program,"sourceMVP"),1,GL_TRUE,clip.data()); std::array<float,9> normal{};
            for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) normal[r*3+c]=mesh.pose.normalTransform[r*4+c];
            api.glUniformMatrix3fv(api.glGetUniformLocation(program,"sourceNormal"),1,GL_TRUE,normal.data());
            stock.f("environment",mesh.vertices[0].color[3]/255.f); api.glUniform1i(api.glGetUniformLocation(program,"triangleBase"),static_cast<GLint>(triangleBase));
            std::array<GLuint,2> buffers{}; api.glGenBuffers(2,buffers.data()); api.glBindVertexArray(stock.vao);
            api.glBindBuffer(GL_ARRAY_BUFFER,buffers[0]); api.glBufferData(GL_ARRAY_BUFFER,sizeof(mesh.vertices),mesh.vertices.data(),GL_STATIC_DRAW);
            api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffers[1]); api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof(mesh.indices),mesh.indices.data(),GL_STATIC_DRAW);
            const auto position=stock.attribute(program,"position"),normalLocation=stock.attribute(program,"normal");
            require(position>=0&&normalLocation>=0,"mesh provenance consumes original indexed positions and smooth vertex normals");
            stock.enable(position); stock.pointer(position,3,GL_FLOAT,GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offsetof(GrassVertex,position)));
            stock.enable(normalLocation); stock.pointer(normalLocation,3,GL_FLOAT,GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offsetof(GrassVertex,normal)));
            if(mesh.state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
            glCullFace(mesh.state.cullFace); glFrontFace(mesh.state.frontFace);
            glDrawElements(GL_TRIANGLES,static_cast<GLsizei>(mesh.indices.size()),GL_UNSIGNED_INT,nullptr);
            stock.disable(position); stock.disable(normalLocation); api.glDeleteBuffers(2,buffers.data()); triangleBase+=static_cast<unsigned>(mesh.indices.size()/3);
        }
        std::array<float,side*side*4> bottom{}; glReadBuffer(GL_COLOR_ATTACHMENT0); glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,bottom.data());
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) for(unsigned c=0;c<4;++c) owners[y*side+x][c]=bottom[((side-1-y)*side+x)*4+c];
        glDepthMask(GL_TRUE); api.glUseProgram(0); api.glBindFramebuffer(GL_FRAMEBUFFER,atlas.fbo);
        require(glGetError()==GL_NO_ERROR&&base::gl::errors==0,"independent indexed geometry oracle has no GL diagnostics or native image inputs");
    }
    ~GeometryOracle() { stock.api.glBindFramebuffer(GL_FRAMEBUFFER,stock.fbo); stock.api.glDeleteFramebuffers(1,&fbo); glDeleteTextures(1,&texture); stock.api.glDeleteProgram(program); }
};

// This observation never supplies an oracle input: actual retired native
// RGBA32F pixels are compared directly with independently rasterized GL
// gradients/triangle IDs, then restored to their immutable published state.
static std::array<Pixel,side*side> readGeometry(ID3D12Device* device,ID3D12CommandQueue* queue,const NativeImpostorAtlasImage& image)
{
    auto* resource=image.geometry();
    require(resource&&resource!=image.depth()&&resource!=image.color(0)&&resource!=image.color(1)&&resource!=image.color(2)&&
        resource->GetDesc().Format==DXGI_FORMAT_R32G32B32A32_FLOAT&&resource->GetDesc().Width==side&&resource->GetDesc().Height==side,
        "retired mesh lease owns a distinct immutable same-extent RGBA32F geometry resource");
    CloudCommandContext commands; CloudReadback read;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"mesh metadata observation uses its own actual native command list");
    base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(read.create(device,resource,side,side))&&SUCCEEDED(read.record(commands.list(),resource)),
        "mesh native geometry is copied only to diagnostic readback");
    base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"mesh geometry observation retires before CPU comparison");
    std::array<Pixel,side*side> result{};
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x)
        require(SUCCEEDED(read.copyRgbaPixel(x,y,result[y*side+x])),"retired native mesh geometry pixel copy");
    return result;
}
static void compareGeometry(const std::array<Pixel,side*side>& actual,const GeometryOracle& reference,std::size_t rootCount)
{
    std::array<unsigned,2> roots{},gradients{};
    for(unsigned at=0;at<side*side;++at) {
        const auto& a=actual[at]; const auto& b=reference.owners[at];
        for(unsigned lane=0;lane<4;++lane) require(std::isfinite(a[lane])&&std::isfinite(b[lane]),
            "every native/GL mesh geometry component is finite, including unowned background");
        require((b[3]==0||b[3]==1)&&a[2]==b[2]&&a[3]==b[3],
            "all independent indexed GL/native source samples match exact triangle ID and provenance-valid coverage");
        if(!b[3]) {
            require(a==Pixel{}&&b==Pixel{},"background and winning avatar fragments retain exact zero geometry in every channel");
            continue;
        }
        require(b[2]>=1&&b[2]<=static_cast<float>(8*rootCount)&&b[2]==std::floor(b[2]),"observed indexed mesh triangle IDs use original eight-triangle root intervals");
        const auto root=static_cast<unsigned>(b[2]-1)/8; ++roots[root];
        for(unsigned lane=0;lane<2;++lane) {
            if(std::fabs(a[lane]-b[lane])>=.00002f)
                std::cerr<<"mesh geometry pixel="<<at<<" lane="<<lane<<" native="<<a[lane]<<" independentGL="<<b[lane]<<std::endl;
            require(std::fabs(a[lane]-b[lane])<.00002f,"native raster gradients match independent original indexed GL triangles at the existing depth bound");
        }
        gradients[root]+=std::fabs(b[0])>=.00002f||std::fabs(b[1])>=.00002f;
    }
    for(std::size_t root=0;root<rootCount;++root) {
        require(roots[root]&&gradients[root],"each indexed root has exact ID coverage and nonzero independently verified native raster gradients");
        metadataPixels+=roots[root]; metadataGradientPixels+=gradients[root];
    }
    ++metadataPairs;
}

static unsigned control(base::Oracle& stock,IndexedOracle& indexed,ID3D12Device* device,ID3D12CommandQueue* queue,
    const Image& expected,const std::vector<Mesh>& meshes,const char* label)
{
    base::GlTargets target(stock,true); const auto reference=stockGenerate(stock,indexed,target,meshes);
    const auto native=source::spatial::produce(device,queue,collect(meshes));
    base::compareAtlas(native.pixels,reference,label); ++sourcePairs;
    const auto changed=source::differences(expected,native.pixels); require(changed>0,label); return changed;
}
static void phase(base::Oracle& stock,IndexedOracle& indexed,ID3D12Device* device,ID3D12CommandQueue* queue,unsigned phase)
{
    std::cout<<"[CASE] SIMPLE_MESH_ATTACHMENT phase="<<phase<<" roots="<<(phase?2:1)<<" mirrored="<<(phase!=0)<<std::endl;
    std::vector<Mesh> meshes{Mesh(0,phase!=0)}; if(phase) meshes.emplace_back(1);
    auto packet=collect(meshes); base::GlTargets atlas(stock,true); const auto expected=stockGenerate(stock,indexed,atlas,meshes);
    auto cache=std::make_unique<NativeImpostorCache>(); ImpostorCacheBudget budget; budget.maxEntries=1; budget.maxPending=1;
    require(cache->create(device,queue,backend,budget)==S_OK,"indexed mesh source uses original bounded actual native cache");
    const ImpostorCacheStamp stamp{1,1,1}; const auto identity=packet.identity; const auto camera=packet.depthCamera;
    two::QueueGate gate(device,queue); const auto begin=base::accepted::info->GetNumStoredMessages(); const auto submitted=cache->request(packet,stamp);
    base::samplerSpans.emplace_back(begin,base::accepted::info->GetNumStoredMessages()); base::clearSpans.emplace_back(begin,base::accepted::info->GetNumStoredMessages());
    require(submitted==S_OK,"actual collector mesh source submits once to native cache"); packet={}; NativeImpostorAtlasImage image; Id pendingFrame=0;
    require(cache->pendingSource(identity,stamp,&pendingFrame)&&pendingFrame==frame&&cache->poll()==E_PENDING&&
        cache->acquire(identity.avatar,identity.resource,stamp,image)==S_FALSE&&!image.valid(),"pending indexed source cannot publish a speculative mesh atlas");
    gate.release(); two::drain(device,queue); std::size_t published=0,discarded=0;
    require(cache->poll(&published,&discarded)==S_OK&&published==1&&!discarded&&
        cache->acquire(identity.avatar,identity.resource,stamp,image)==S_OK&&image.valid()&&image.geometry()&&
        image.simpleAttachmentMeshRootCount()==meshes.size()&&image.simpleAttachmentMeshDrawCount()==meshes.size()&&
        image.simpleAttachmentMeshVertexCount()==6*meshes.size()&&image.simpleAttachmentMeshIndexCount()==24*meshes.size(),
        "retired cache retains exact mesh classification and real indexed topology totals"); ++heldSources;
    base::compareAtlas(two::readSource(device,queue,image),expected,"indexed stock mesh source and collector/native cache at original MRT/D24 bounds"); ++sourcePairs;
    GeometryOracle geometry(stock,atlas,meshes); base::compareAtlas(atlas.read(),expected,"indexed GL provenance preserves original canonical source material and D24");
    compareGeometry(readGeometry(device,queue,image),geometry,meshes.size());
    auto planar=base::billboard(image); planar.state.cullEnabled=false; base::GlTargets target(stock,false);
    target.bind(); stock.terminalDraw(planar,atlas); const auto planarExpected=target.read();
    source::compare(base::consume(device,queue,base::frame({planar})),planarExpected,"indexed mesh ordinary planar consumer retains all independent material components"); ++planarPairs;
    auto depth=planar; depth.depthCamera=source::camera(mainFrame); depth.modelViewProjection=source::multiply(depth.depthCamera.projection,depth.depthCamera.view);
    source::DepthOracle depthOracle(stock,geometry.texture); target.bind(); depthOracle.draw(depth,atlas,camera); const auto depthExpected=target.read();
    auto rotated=depth; rotated.depthCamera.view={{.98f,0,.19899748f,0,0,1,0,0,-.19899748f,0,.98f,0,0,0,0,1}};
    rotated.modelViewProjection=source::multiply(rotated.depthCamera.projection,rotated.depthCamera.view);
    target.bind(); depthOracle.draw(rotated,atlas,camera); const auto rotatedExpected=target.read();
    source::compare(base::consume(device,queue,base::frame({rotated})),rotatedExpected,
        "indexed mesh depth continuation consumes original gradients and triangle normal ownership away from source texel centres");
    ++depthPairs; ++rotatedPairs;
    source::DepthOracle metadataOff(stock); target.bind(); metadataOff.draw(rotated,atlas,camera); const auto off=target.read();
    unsigned changedDepth=0;
    for(unsigned at=0;at<side*side;++at) changedDepth+=std::fabs(off.depth[at]-rotatedExpected.depth[at])>=.00002f;
    require(changedDepth>0,"independent metadata-off control changes rotated main D32 at the original depth bound"); metadataOffDepthPixels+=changedDepth;
    auto input=base::frame({depth}); image={}; planar.image={}; depth.image={}; rotated.image={};
    require(cache->close()==S_OK,"indexed source cache closes after handing sole lease to consumer frame"); cache.reset();
    const auto actual=base::consume(device,queue,std::move(input),true);
    source::compare(actual,depthExpected,"indexed mesh source-ray depth consumer after cache/caller destruction"); ++depthPairs; ++soleConsumers;
    std::array<unsigned,2> rootCoverage{},rootDepth{};
    for(unsigned at=0;at<side*side;++at) if(geometry.owners[at][3]==1) {
        const auto root=static_cast<unsigned>(geometry.owners[at][2]-1)/8;
        require(root<meshes.size(),"independent indexed triangle owner belongs to an authored mesh root");
        ++rootCoverage[root]; rootDepth[root]+=std::fabs(actual.depth[at]-planarExpected.depth[at])>=.00002f;
    }
    for(unsigned root=0;root<meshes.size();++root) {
        require(rootCoverage[root]&&rootDepth[root],"each genuine mesh contributes independently identified source samples and nonplanar main depth");
        meshPixels+=rootCoverage[root]; meshPlanarDepthPixels+=rootDepth[root];
        auto wrong=meshes; wrong.erase(wrong.begin()+root);
        omittedPixels+=control(stock,indexed,device,queue,expected,wrong,"omitting a complete indexed root changes source materials or D24");
        wrong=meshes; for(auto& index:wrong[root].indices) if(index==0) index=1;
        indexPixels+=control(stock,indexed,device,queue,expected,wrong,"redirecting shared front-apex references changes actual indexed source geometry");
        wrong=meshes; wrong[root].pose.modelView[3]+=.43f;
        wrong[root].pose.modelViewProjection=source::multiply(source::projection(),wrong[root].pose.modelView);
        posePixels+=control(stock,indexed,device,queue,expected,wrong,"wrong effective mesh pose changes actual source geometry");
        wrong=meshes; wrong[root].pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
        normalPixels+=control(stock,indexed,device,queue,expected,wrong,"omitting captured nonuniform inverse-transpose changes smooth mesh normals");
        wrong=meshes; wrong[root].state.frontFace=wrong[root].state.frontFace==GL_CCW?GL_CW:GL_CCW;
        cullPixels+=control(stock,indexed,device,queue,expected,wrong,"wrong captured winding/culling exposes the other noncoplanar mesh surface");
    }
    auto wrong=meshes; wrong[0].animation[3]+=.5f;
    uvPixels+=control(stock,indexed,device,queue,expected,wrong,"wrong indexed mesh texture matrix changes sampled authored texels");
    wrong=meshes; for(auto& vertex:wrong[0].vertices) vertex.color={{255,255,255,0}};
    tintPixels+=control(stock,indexed,device,queue,expected,wrong,"omitted mesh vertex tint and specular alpha changes actual material planes");
}
}

int main(int argc,char** argv)
{
    namespace test=impostor_mesh_attachment_test; test::cpu();
    if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"indexed mesh attachment test accepts only --cpu-only");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"mesh attachment real debug layer"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"mesh attachment hardware factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"mesh attachment hardware metadata");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"indexed mesh attachment regression requires hardware"); Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"mesh attachment retains all bounded diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"indexed mesh attachment actual source/main queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    spatial_alpha_test::gl_oracle::Context context; glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    impostor_test::Oracle stock; test::IndexedOracle indexed(stock);
    test::phase(stock,indexed,device.Get(),queue.Get(),0); test::phase(stock,indexed,device.Get(),queue.Get(),1);
    require(test::sourcePairs==21&&test::planarPairs==2&&test::depthPairs==4&&test::heldSources==2&&test::soleConsumers==2&&
        test::metadataPairs==2&&test::rotatedPairs==2,
        "both indexed root phases execute every exact source, planar, depth, ownership and decisive negative-control comparison");
    impostor_test::validateDebug();
    std::cout<<"[PASS] SIMPLE_MESH_ATTACHMENT sourcePairs="<<test::sourcePairs<<" planarPairs="<<test::planarPairs<<" depthPairs="<<test::depthPairs
        <<" heldSources="<<test::heldSources<<" soleConsumers="<<test::soleConsumers<<" meshPixels="<<test::meshPixels<<" meshPlanarDepthPixels="<<test::meshPlanarDepthPixels
        <<" metadataPairs="<<test::metadataPairs<<" metadataPixels="<<test::metadataPixels<<" metadataGradientPixels="<<test::metadataGradientPixels
        <<" rotatedPairs="<<test::rotatedPairs<<" metadataOffDepthPixels="<<test::metadataOffDepthPixels
        <<" omission="<<test::omittedPixels<<" wrongIndex="<<test::indexPixels<<" wrongPose="<<test::posePixels<<" wrongNormal="<<test::normalPixels
        <<" wrongCull="<<test::cullPixels<<" wrongUV="<<test::uvPixels<<" wrongTintAlpha="<<test::tintPixels
        <<" sharedVerticesPerRoot=6 trianglesPerRoot=8 phases=2 maxRoots=2 sourceCollector=1 emptyPosts=1 originalMaterialBounds=.0041/.00006 originalD24Steps=2 originalD32Bound=.00002"
        <<" GLAtlasUploadsToNative=0 textureIndexedViewerShaderClaim=0 mainExclusionClaim=0 viewerAssetClassificationClaim=0 fullHDRCompositionClaim=0 imageFiltering=0\n";
    return 0;
}
