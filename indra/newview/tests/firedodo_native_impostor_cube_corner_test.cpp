// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Closed hard-normal attachment, not disconnected constant-normal cards.
// Independent stock GL source/direct geometry and an explicit depth-feature
// oracle isolate interior face discontinuities before any shader is changed.
#pragma push_macro("main")
#undef main
#define main cubeCornerUnusedSourceMain
#include "firedodo_native_impostor_simple_attachment_test.cpp"
#undef main
#pragma pop_macro("main")


#include "../firedodo_native_ambient_occlusion.h"
#include <iomanip>
#include <map>
#include <set>

namespace impostor_cube_corner_test {
namespace source=impostor_simple_attachment_test;
namespace base=impostor_test;
namespace spatial=impostor_spatial_source_test;
namespace gl=base::gl;
using Matrix=std::array<float,16>;
using Pixel=base::Pixel;
using Vec=std::array<double,3>;
constexpr unsigned sourceSide=base::side;
constexpr Id mainFrame=901;
constexpr auto readState=opaque_geometry_detail::shaderRead;
static unsigned cpuChecks=0,sourcePairs=0,mainPairs=0,creasePixels=0;
static unsigned normalFailures=0,pointOracleFailures=0,directNormalFailures=0;
static unsigned rawFalseBand=0,filteredFalseBand=0,normalOnlyContactPixels=0,constantDepthContactPixels=0;
static unsigned physicalHardRawBand=0,physicalHardFilteredBand=0;
static unsigned coveredNormalMixes=0,pointIdenticalDepthPixels=0,contactActivePixels=0;
static unsigned aoCases=0,aoOffPixels=0,aoEligibilityPixels=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
static Matrix model() {
    // R_y(-20deg)*R_x(35deg), uniform scale .8. Both top and front
    // are visible, sloped in eye space and lit by the authored sun.
    constexpr double x=.6108652381980153,y=-.3490658503988659,s=.8;
    const double cx=std::cos(x),sx=std::sin(x),cy=std::cos(y),sy=std::sin(y);
    return {{float(s*cy),float(s*sy*sx),float(s*sy*cx),0,
        0,float(s*cx),float(-s*sx),-.2f,
        float(-s*sy),float(s*cy*sx),float(s*cy*cx),-1.05f,0,0,0,1}};
}
static Vec normal(unsigned face,bool constant=false) {
    const auto m=model(); Vec local{}; local[constant?2:face/2]=constant?1.0:(face%2?-1.0:1.0);
    Vec result{}; for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) result[r]+=double(m[r*4+c])*local[c]/.8;
    const double length=std::sqrt(result[0]*result[0]+result[1]*result[1]+result[2]*result[2]);
    for(double& value:result) value/=length; return result;
}
static std::array<float,2> encode(const Vec& n) {
    const double divisor=std::sqrt(8*n[2]+8); return {{float(n[0]/divisor+.5),float(n[1]/divisor+.5)}};
}
static Vec lightDirection() {
    Vec result{{-.15,.35,.925}}; const double length=std::sqrt(result[0]*result[0]+result[1]*result[1]+result[2]*result[2]);
    for(double& value:result) value/=length; return result;
}
static std::vector<source::Face> cube(bool constant=false,const Matrix& projection=source::projection()) {
    const auto effective=model(); const auto image=frozen_pbr::texture(79501,{{.41f,.58f,.73f,1}});
    const std::array<std::array<float,3>,6> axis{{{{1,0,0}},{{-1,0,0}},{{0,1,0}},{{0,-1,0}},{{0,0,1}},{{0,0,-1}}}};
    const std::array<std::array<float,3>,6> u{{{{0,0,-1}},{{0,0,1}},{{1,0,0}},{{1,0,0}},{{1,0,0}},{{-1,0,0}}}};
    const std::array<std::array<float,3>,6> v{{{{0,1,0}},{{0,1,0}},{{0,0,-1}},{{0,0,1}},{{0,1,0}},{{0,1,0}}}};
    std::vector<source::Face> result;
    for(unsigned face=0;face<6;++face) {
        source::Face draw; draw.resource=79511+face; draw.image=image; draw.textureMatrix=source::identity();
        draw.pose.modelView=effective; draw.pose.modelViewProjection=source::multiply(projection,effective);
        draw.pose.normalTransform={}; for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) draw.pose.normalTransform[r*4+c]=effective[r*4+c]/.64f;
        for(unsigned at=0;at<4;++at) {
            const float x=at%2?.5f:-.5f,y=at/2?.5f:-.5f;
            for(unsigned lane=0;lane<3;++lane) draw.vertices[at].position[lane]=axis[face][lane]*.5f+u[face][lane]*x+v[face][lane]*y;
            draw.vertices[at].normal=constant?std::array<float,3>{{0,0,1}}:axis[face];
            draw.vertices[at].color={{255,255,255,0}}; draw.vertices[at].uv={{at%2?1.f:0.f,at/2?1.f:0.f}};
        }
        result.push_back(std::move(draw));
    }
    return result;
}
struct Hit { bool valid=false; unsigned face=0; double distance=0; };
static Hit hit(double ndcX,double ndcY,const Matrix& projection) {
    const auto m=model(); const Vec ray{{(ndcX+projection[2])/projection[0],(ndcY+projection[6])/projection[5],-1}};
    Vec origin{},direction{};
    // Independently invert this authored rigid+uniform-scale model in double.
    for(unsigned r=0;r<3;++r) for(unsigned k=0;k<3;++k) {
        origin[r]-=double(m[k*4+r])*m[k*4+3]/.64;
        direction[r]+=double(m[k*4+r])*ray[k]/.64;
    }
    double nearT=0,farT=1e30; unsigned nearFace=0;
    for(unsigned axis=0;axis<3;++axis) {
        if(std::abs(direction[axis])<1e-12) { if(std::abs(origin[axis])>.5) return {}; continue; }
        double a=(-.5-origin[axis])/direction[axis],b=(.5-origin[axis])/direction[axis];
        unsigned face=axis*2+1;
        if(a>b) { std::swap(a,b); face=axis*2; }
        if(a>nearT) { nearT=a; nearFace=face; } farT=(std::min)(farT,b);
        if(nearT>farT) return {};
    }
    return {nearT>0&&farT>=nearT,nearFace,nearT};
}
static float windowDepth(const Matrix& projection,double distance) {
    return float((-double(projection[10])*distance+projection[11])/distance);
}
static void cpu() {
    const auto faces=cube(); std::map<std::pair<unsigned,unsigned>,unsigned> edges;
    const auto corner=[](const std::array<float,3>& p) { return (p[0]>0?1u:0u)|(p[1]>0?2u:0u)|(p[2]>0?4u:0u); };
    for(const auto& face:faces) {
        check(face.indices==std::array<std::uint32_t,6>{{0,1,2,2,1,3}},"closed cube uses outward canonical two-triangle face winding");
        for(const auto& edge:std::array<std::array<unsigned,2>,4>{{{{0,1}},{{1,3}},{{3,2}},{{2,0}}}}) {
            auto a=corner(face.vertices[edge[0]].position),b=corner(face.vertices[edge[1]].position); if(a>b) std::swap(a,b); ++edges[{a,b}];
        }
    }
    check(faces.size()*4==24&&faces.size()*6==36&&edges.size()==12&&
        std::all_of(edges.begin(),edges.end(),[](const auto& edge){return edge.second==2;}),"24 authored vertices/36 indices form six hard-normal faces of a genuinely closed cube");
    auto fixture=source::Case{}; fixture.faces=faces; const auto packet=source::generation(fixture);
    check(packet.valid()&&packet.census.simpleAttachmentDraws==6&&packet.simpleAttachment.textures().size()==1,
        "six source faces share one authored image and complete native attachment census");
    const auto front=normal(4),top=normal(2),sun=lightDirection();
    double frontLight=0,topLight=0,normalDot=0;
    for(unsigned lane=0;lane<3;++lane) { frontLight+=front[lane]*sun[lane]; topLight+=top[lane]*sun[lane]; normalDot+=front[lane]*top[lane]; }
    check(front[2]>0&&top[2]>0&&frontLight>.02&&topLight>.02&&std::abs(normalDot)<1e-6,
        "visible orthogonal front/top eye normals are both genuinely sun-facing rather than an intended concave shadow");
    unsigned sourceHits=0,frontHits=0,topHits=0;
    for(unsigned y=0;y<sourceSide;++y) for(unsigned x=0;x<sourceSide;++x) {
        const auto result=hit((x+.5)*2/sourceSide-1,1-(y+.5)*2/sourceSide,source::projection());
        if(result.valid) { ++sourceHits; frontHits+=result.face==4; topHits+=result.face==2; check(windowDepth(source::projection(),result.distance)>0&&windowDepth(source::projection(),result.distance)<1,
            "analytic source cube intersections remain strictly inside actual near/far clip range"); }
    }
    check(sourceHits&&frontHits&&topHits,"independent analytic source rays genuinely cover both adjacent hard cube faces");
    std::uint64_t atlasByteCount=42;
    check(impostorCacheAtlasBytes({512,512},atlasByteCount)&&atlasByteCount==512ull*512*20,"canonical atlas accounting remains 20 bytes/pixel");
    check(impostorCacheAtlasBytes({512,512},atlasByteCount,true)&&atlasByteCount==512ull*512*36,"optional RGBA32F raster metadata reserves 36 bytes/pixel inside original budget");
    check(!impostorCacheAtlasBytes({513,512},atlasByteCount,true)&&atlasByteCount==0,"optional metadata keeps original 512-side admission and failure byte clearing");
    GrassDraw triangle; triangle.indexCount=6; std::uint32_t triangleBase=99;
    check(impostorGeometryMetadataTriangleBase(triangle,triangleBase)&&triangleBase==1,"first source primitive owns exact positive triangle IDs");
    triangle.firstIndex=6;
    check(impostorGeometryMetadataTriangleBase(triangle,triangleBase)&&triangleBase==3,"second source draw cannot alias first draw triangle IDs");
    triangle.firstIndex=1;
    check(!impostorGeometryMetadataTriangleBase(triangle,triangleBase)&&triangleBase==0,"misaligned first index cannot fabricate a source triangle identity");
    triangle.firstIndex=3*impostorGeometryMetadataMaxTriangle;
    check(!impostorGeometryMetadataTriangleBase(triangle,triangleBase)&&triangleBase==0,"source triangle identity exceeding exact float integer range rejects before GPU");
    std::cout<<"[PASS] Cube corner CPU="<<cpuChecks<<" sourceHits="<<sourceHits<<" front="<<frontHits<<" top="<<topHits<<" GPU=0 GLContexts=0"<<std::endl;
}
struct MainImage {
    Extent size;
    std::array<std::vector<Pixel>,4> planes;
    std::vector<float> depth;
    explicit MainImage(Extent dimensions):size(dimensions),depth(std::size_t(dimensions.width)*dimensions.height) { for(auto& plane:planes) plane.resize(depth.size()); }
};
struct MainTargets {
    base::Oracle& stock; Extent size; GLuint fbo=0,depth=0; std::array<GLuint,4> colors{};
    MainTargets(base::Oracle& owner,Extent dimensions):stock(owner),size(dimensions) {
        stock.api.glGenFramebuffers(1,&fbo); stock.api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glGenTextures(4,colors.data());
        for(unsigned plane=0;plane<4;++plane) {
            glBindTexture(GL_TEXTURE_2D,colors[plane]); glTexImage2D(GL_TEXTURE_2D,0,plane==0||plane==3?GL_RGBA16F:(plane==1?GL_RGBA8:GL_RGBA16),
                size.width,size.height,0,GL_RGBA,GL_FLOAT,nullptr); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            stock.api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0+plane,GL_TEXTURE_2D,colors[plane],0);
        }
        glGenTextures(1,&depth); glBindTexture(GL_TEXTURE_2D,depth); glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT32F,size.width,size.height,0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        stock.api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,depth,0);
        require(stock.api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"independent dynamic main HDR/spec/normal16+D32 target");
    }
    void bind() {
        stock.api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); stock.api.glBindVertexArray(stock.vao); glViewport(0,0,size.width,size.height);
        const GLenum buffers[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2,GL_COLOR_ATTACHMENT3}; gl::entry<PFNGLDRAWBUFFERSPROC>("glDrawBuffers")(4,buffers);
        const auto masks=gl::entry<PFNGLCOLORMASKIPROC>("glColorMaski"); for(unsigned plane=0;plane<4;++plane) masks(plane,GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE);
        glClearColor(0,0,0,0); glClearDepth(1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    }
    MainImage read() const {
        MainImage result(size); const auto count=result.depth.size();
        for(unsigned plane=0;plane<4;++plane) {
            std::vector<Pixel> bottom(count); glReadBuffer(GL_COLOR_ATTACHMENT0+plane); glReadPixels(0,0,size.width,size.height,GL_RGBA,GL_FLOAT,bottom.data());
            for(unsigned y=0;y<size.height;++y) for(unsigned x=0;x<size.width;++x) result.planes[plane][y*size.width+x]=bottom[(size.height-1-y)*size.width+x];
        }
        std::vector<float> bottom(count); glReadPixels(0,0,size.width,size.height,GL_DEPTH_COMPONENT,GL_FLOAT,bottom.data());
        for(unsigned y=0;y<size.height;++y) for(unsigned x=0;x<size.width;++x) result.depth[y*size.width+x]=bottom[(size.height-1-y)*size.width+x];
        require(glGetError()==GL_NO_ERROR&&gl::errors==0,"independent dynamic GL geometry readback is diagnostic-only and error-free"); return result;
    }
    ~MainTargets() { stock.api.glDeleteFramebuffers(1,&fbo); glDeleteTextures(4,colors.data()); glDeleteTextures(1,&depth); }
};

// Independent diagnostic-only metadata producer. It rerasterizes the authored
// static SIMPLE geometry against the actual stock source D24 without modifying
// that source. Fine derivatives are GL window-depth derivatives; only Y changes
// sign for the canonical native (+Y down) metadata representation.
struct SourceGeometry {
    base::Oracle& stock; GLuint program=0,fbo=0,texture=0; std::array<Pixel,sourceSide*sourceSide> pixels{};
    SourceGeometry(base::Oracle& owner,const base::GlTargets& atlas,const std::vector<source::Face>& faces):stock(owner) {
        auto& api=stock.api; program=api.glCreateProgram();
        stock.attach(program,GL_VERTEX_SHADER,R"(#version 450 core
uniform mat4 modelview_projection_matrix;uniform mat3 normal_matrix;in vec3 position,normal;out vec3 shadingNormal;
void main(){gl_Position=modelview_projection_matrix*vec4(position,1);shadingNormal=normalize(normal_matrix*normal);}
)");
        stock.attach(program,GL_FRAGMENT_SHADER,R"(#version 450 core
uniform float triangleBase;uniform sampler2D ownerNormal;in vec3 shadingNormal;out vec4 metadata;
void main(){vec2 gradient=vec2(dFdxFine(gl_FragCoord.z),-dFdyFine(gl_FragCoord.z));ivec2 p=ivec2(floor(gl_FragCoord.xy));vec2 n=texelFetch(ownerNormal,p,0).xy;vec3 unitNormal=normalize(shadingNormal);
vec2 expectedNormal=unitNormal.xy/sqrt(8*unitNormal.z+8)+.5;
if(any(greaterThan(abs(n-expectedNormal),vec2(.00006))))discard;
metadata=vec4(gradient,triangleBase+float(gl_PrimitiveID),1);}
)");
        stock.outputLocation(program,0,"metadata"); stock.link(program,"independent GL raster-depth gradient and triangle ownership metadata");
        api.glGenFramebuffers(1,&fbo); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glGenTextures(1,&texture); glBindTexture(GL_TEXTURE_2D,texture);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,sourceSide,sourceSide,0,GL_RGBA,GL_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,atlas.depth,0); glDrawBuffer(GL_COLOR_ATTACHMENT0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"independent GL metadata target shares read-only actual stock D24");
        const Pixel zero{}; gl::entry<PFNGLCLEARBUFFERFVPROC>("glClearBufferfv")(GL_COLOR,0,zero.data());
        glViewport(0,0,sourceSide,sourceSide); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_EQUAL); glDepthMask(GL_FALSE); glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); api.glUseProgram(program); stock.program=program;
        api.glActiveTexture(GL_TEXTURE0); gl::entry<PFNGLBINDSAMPLERPROC>("glBindSampler")(0,0); glBindTexture(GL_TEXTURE_2D,atlas.colors[2]); api.glUniform1i(api.glGetUniformLocation(program,"ownerNormal"),0);
        std::uint32_t firstIndex=0;
        for(const auto& face:faces) {
            auto converted=face.pose.modelViewProjection; for(unsigned column=0;column<4;++column) converted[8+column]=2*converted[8+column]-converted[12+column];
            stock.matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,converted.data()); stock.f("triangleBase",float(firstIndex/3+1));
            std::array<float,9> normalMatrix{}; for(unsigned row=0;row<3;++row) for(unsigned column=0;column<3;++column)
                normalMatrix[row*3+column]=face.pose.normalTransform[row*4+column];
            api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normalMatrix.data());
            std::array<GrassVertex,6> vertices{}; for(unsigned at=0;at<6;++at) vertices[at]=face.vertices[face.indices[at]];
            GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(stock.vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer);
            api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices.data(),GL_STATIC_DRAW); const auto location=stock.attribute(program,"position");
            require(location>=0,"independent GL metadata position remains active"); stock.enable(location); stock.pointer(location,3,GL_FLOAT,GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offsetof(GrassVertex,position)));
            const auto normalLocation=stock.attribute(program,"normal"); require(normalLocation>=0,"independent GL metadata retains actual per-vertex shading-normal ownership guard");
            stock.enable(normalLocation); stock.pointer(normalLocation,3,GL_FLOAT,GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offsetof(GrassVertex,normal)));
            if(face.state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE); glCullFace(face.state.cullFace); glFrontFace(face.state.frontFace);
            glDrawArrays(GL_TRIANGLES,0,6); stock.disable(location); stock.disable(normalLocation); api.glDeleteBuffers(1,&buffer); firstIndex+=static_cast<std::uint32_t>(face.indices.size());
        }
        std::array<Pixel,sourceSide*sourceSide> bottom{}; glReadPixels(0,0,sourceSide,sourceSide,GL_RGBA,GL_FLOAT,bottom.data());
        for(unsigned y=0;y<sourceSide;++y) for(unsigned x=0;x<sourceSide;++x) pixels[y*sourceSide+x]=bottom[(sourceSide-1-y)*sourceSide+x];
        glDepthMask(GL_TRUE); require(glGetError()==GL_NO_ERROR&&gl::errors==0,"independent GL geometry metadata redraw is error-free");
    }
    ~SourceGeometry() { stock.api.glUseProgram(0); stock.api.glDeleteProgram(program); stock.api.glDeleteFramebuffers(1,&fbo); glDeleteTextures(1,&texture); }
};
static bool baselineDiagnostic=false;
static unsigned metadataPixels=0,metadataNormalDifference=0,metadataDepthDifference=0;
static std::array<Pixel,sourceSide*sourceSide> readNativeGeometry(ID3D12Device* device,ID3D12CommandQueue* queue,const NativeImpostorAtlasImage& image) {
    auto* resource=image.geometry(); require(resource&&resource!=image.depth()&&resource!=image.color(0)&&resource!=image.color(1)&&resource!=image.color(2)&&resource->GetDesc().Format==DXGI_FORMAT_R32G32B32A32_FLOAT&&resource->GetDesc().Width==sourceSide&&resource->GetDesc().Height==sourceSide,
        "enabled attachment-depth source lease owns optional same-extent RGBA32F raster provenance");
    CloudCommandContext commands; CloudReadback read; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native metadata diagnostic list");
    base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(read.create(device,resource,sourceSide,sourceSide))&&SUCCEEDED(read.record(commands.list(),resource)),"native metadata exact resource diagnostic read");
    base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"native metadata source fence ownership survives independent readback");
    std::array<Pixel,sourceSide*sourceSide> result{}; for(unsigned y=0;y<sourceSide;++y) for(unsigned x=0;x<sourceSide;++x)
        require(SUCCEEDED(read.copyRgbaPixel(x,y,result[y*sourceSide+x])),"retired native metadata pixel");
    return result;
}
// Same vertex/depth/material program for both policies. Only the normal
// provider switches, proving diagnostic point-normal controls have identical
// geometry and color; the stock global normal codec remains unchanged.
struct DepthOracle {
    base::Oracle& stock; GLuint program=0;
    explicit DepthOracle(base::Oracle& owner):stock(owner) {
        program=stock.api.glCreateProgram(); const auto prefix=stock.prefixSimple();
        stock.attach(program,GL_VERTEX_SHADER,prefix+R"(
uniform mat4 sourceProjection,sourceView,mainProjection,mainView;in vec2 texcoord0;out vec2 sourceUV;
void main(){sourceUV=texcoord0;vec4 p=inverse(sourceProjection)*vec4(texcoord0*2-1,.5,1);p/=p.w;
p=mainProjection*mainView*inverse(sourceView)*p;gl_Position=vec4(p.xy,0,p.w);}
)");
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl"));
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+R"(
uniform mat4 sourceProjection,sourceView,mainProjection,mainView;
uniform sampler2D diffuseMap,specularMap,normalMap,sourceDepth,sourceGeometry;uniform int pointNormal,geometryMode;
uniform float minimum_alpha,maskThreshold;in vec2 sourceUV;out vec4 frag_data[4];
vec4 decodeNormal(vec4);vec4 encodeNormal(vec3,float,float);
ivec2 sourcePoint(){ivec2 size=textureSize(sourceDepth,0);vec2 nativeUV=vec2(sourceUV.x,1-sourceUV.y);
ivec2 nativePoint=clamp(ivec2(floor(nativeUV*vec2(size))),ivec2(0),size-1);return ivec2(nativePoint.x,size.y-1-nativePoint.y);}
vec4 sourceNormal(){ivec2 size=textureSize(normalMap,0);ivec2 point=geometryMode!=0?sourcePoint():clamp(ivec2(floor(sourceUV*vec2(size))),ivec2(0),size-1);
vec4 selectedGeometry=geometryMode!=0?texelFetch(sourceGeometry,point,0):vec4(0);bool restrictTriangle=selectedGeometry.w==1&&selectedGeometry.z>0;
if(pointNormal!=0)return texelFetch(normalMap,point,0);
vec2 p=sourceUV*vec2(size)-.5;ivec2 corner=ivec2(floor(p));vec2 f=fract(p);vec4 sum=vec4(0);float total=0;bool complete=true;
for(int y=0;y<2;++y)for(int x=0;x<2;++x){ivec2 tap=clamp(corner+ivec2(x,y),ivec2(0),size-1);
float a=texelFetch(diffuseMap,tap,0).a,z=texelFetch(sourceDepth,tap,0).r;bool covered=a>=minimum_alpha&&!isnan(z)&&!isinf(z)&&z>=0&&z<maskThreshold;
if(restrictTriangle){vec4 geometry=texelFetch(sourceGeometry,tap,0);covered=covered&&geometry.w==1&&geometry.z==selectedGeometry.z;}
complete=complete&&covered;if(covered){float weight=(x!=0?f.x:1-f.x)*(y!=0?f.y:1-f.y);sum+=texelFetch(normalMap,tap,0)*weight;total+=weight;}}
if(complete)return texture(normalMap,sourceUV);return total>0?sum/total:texelFetch(normalMap,point,0);}
void main(){if(any(lessThan(sourceUV,vec2(0)))||any(greaterThan(sourceUV,vec2(1))))discard;
ivec2 selected=sourcePoint();vec4 color=geometryMode!=0?texelFetch(diffuseMap,selected,0):texture(diffuseMap,sourceUV);
if(color.a<minimum_alpha)discard;float d=geometryMode!=0?texelFetch(sourceDepth,selected,0).r:texture(sourceDepth,sourceUV).r;
if(isnan(d)||isinf(d)||d<0||d>=maskThreshold)discard;
if(geometryMode!=0){vec4 metadata=texelFetch(sourceGeometry,selected,0);if(metadata.w!=0){
if(any(isnan(metadata))||any(isinf(metadata))||metadata.w!=1||metadata.z<1||metadata.z>16777216||metadata.z!=floor(metadata.z))discard;
vec2 size=vec2(textureSize(sourceDepth,0));vec2 nativePixel=vec2(selected.x,int(size.y)-1-selected.y);
d+=dot(metadata.xy,vec2(sourceUV.x,1-sourceUV.y)*size-(nativePixel+.5));if(isnan(d)||isinf(d)||d<0||d>=1)discard;}}
vec4 eye=inverse(sourceProjection)*vec4(sourceUV*2-1,d,1);if(eye.w<=0)discard;eye/=eye.w;
vec4 p=mainProjection*mainView*inverse(sourceView)*eye;if(p.w<=0||p.z<0||p.z>p.w)discard;gl_FragDepth=p.z/p.w;
vec4 packedNormal=sourceNormal();vec3 n=normalize(mat3(mainView*inverse(sourceView))*decodeNormal(packedNormal).xyz);
frag_data[0]=vec4(color.rgb,0);frag_data[1]=texture(specularMap,sourceUV);frag_data[2]=encodeNormal(n,packedNormal.z,GBUFFER_FLAG_HAS_ATMOS);frag_data[3]=vec4(0);}
)");
        stock.outputLocation(program,0,"frag_data"); stock.link(program,"independent GL depth feature plus diagnostic-only point normal provider");
    }
    void draw(const ImpostorBillboardDraw& input,const base::GlTargets& atlas,const ImpostorDepthCamera& sourceCamera,bool point,const SourceGeometry* geometry=nullptr,bool corrected=true) {
        stock.program=program; auto& api=stock.api; api.glUseProgram(program);
        for(const auto& value:std::array<std::pair<const char*,const Matrix*>,4>{{{"sourceProjection",&sourceCamera.projection},{"sourceView",&sourceCamera.view},
            {"mainProjection",&input.depthCamera.projection},{"mainView",&input.depthCamera.view}}}) stock.matrix(api.glGetUniformLocation(program,value.first),1,GL_TRUE,value.second->data());
        stock.f("minimum_alpha",input.state.minimumAlpha); stock.f("maskThreshold",impostorMaskWindowZ); api.glUniform1i(api.glGetUniformLocation(program,"pointNormal"),point?1:0);
        api.glUniform1i(api.glGetUniformLocation(program,"geometryMode"),geometry&&corrected?1:0);
        api.glActiveTexture(GL_TEXTURE4); gl::entry<PFNGLBINDSAMPLERPROC>("glBindSampler")(4,0); glBindTexture(GL_TEXTURE_2D,geometry?geometry->texture:atlas.colors[2]); api.glUniform1i(api.glGetUniformLocation(program,"sourceGeometry"),4);
        for(unsigned plane=0;plane<4;++plane) {
            api.glActiveTexture(GL_TEXTURE0+plane); glBindTexture(GL_TEXTURE_2D,plane==3?atlas.depth:atlas.colors[plane]); const auto filter=plane==0||plane==3?GL_NEAREST:GL_LINEAR;
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_MIRRORED_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_MIRRORED_REPEAT);
            const char* names[]={"diffuseMap","specularMap","normalMap","sourceDepth"}; api.glUniform1i(api.glGetUniformLocation(program,names[plane]),static_cast<GLint>(plane));
        }
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(stock.vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer);
        api.glBufferData(GL_ARRAY_BUFFER,sizeof(input.vertices),input.vertices.data(),GL_STATIC_DRAW); const auto location=stock.attribute(program,"texcoord0");
        require(location>=0,"independent source-frustum ray varying is active"); stock.enable(location);
        stock.pointer(location,2,GL_FLOAT,GL_FALSE,sizeof(ImpostorBillboardVertex),reinterpret_cast<const void*>(offsetof(ImpostorBillboardVertex,uv)));
        glEnable(GL_DEPTH_TEST); glDepthMask(GL_TRUE); glDepthFunc(GL_LEQUAL); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glDrawArrays(GL_TRIANGLES,0,6);
        stock.disable(location); api.glDeleteBuffers(1,&buffer);
    }
    ~DepthOracle() { stock.api.glUseProgram(0); stock.api.glDeleteProgram(program); }
};
struct Native { TerrainOutputSnapshot snapshot; MainImage pixels; explicit Native(Extent size):pixels(size) {} };
template<class Owner> static void reads(ID3D12Device* device,Owner& owner,Extent size,std::array<CloudReadback,4>& colors,CloudReadback& depth) {
    for(unsigned plane=0;plane<4;++plane) require(SUCCEEDED(colors[plane].create(device,owner.output(plane),size.width,size.height))&&SUCCEEDED(colors[plane].record(owner.readbackCommands(),owner.output(plane))),"actual cube main MRT readback");
    require(SUCCEEDED(depth.create(device,owner.depthOutput(),size.width,size.height))&&SUCCEEDED(depth.record(owner.readbackCommands(),owner.depthOutput())),"actual cube main D32 readback");
}
static void retired(MainImage& image,const std::array<CloudReadback,4>& colors,const CloudReadback& depth) {
    for(unsigned y=0;y<image.size.height;++y) for(unsigned x=0;x<image.size.width;++x) { const auto at=y*image.size.width+x;
        for(unsigned plane=0;plane<4;++plane) require(SUCCEEDED(colors[plane].copyRgbaPixel(x,y,image.planes[plane][at])),"retired actual cube material");
        require(SUCCEEDED(depth.copyR32fPixel(x,y,image.depth[at])),"retired actual cube depth");
    }
}
static Native cached(ID3D12Device* device,ID3D12CommandQueue* queue,const NativeImpostorAtlasImage& image,Extent size) {
    auto draw=base::billboard(image); draw.state.cullEnabled=false; draw.depthCamera=source::camera(mainFrame); draw.depthCamera.extent=size;
    draw.modelViewProjection=draw.depthCamera.projection; auto input=base::frame({draw}); input.width=size.width; input.height=size.height;
    NativeImpostorBillboardFrame renderer; TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=true;
    const auto start=base::accepted::info->GetNumStoredMessages(); require(SUCCEEDED(renderer.create(device,queue,config,input)),"cube cache depth consumer owns actual same-origin camera and retired source lease");
    base::samplerSpans.emplace_back(start,base::accepted::info->GetNumStoredMessages()); const auto clear=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.record()),"cube cache depth consumer records magnified source rays"); base::clearSpans.emplace_back(clear,base::accepted::info->GetNumStoredMessages());
    Native result(size); require(SUCCEEDED(renderer.snapshot(result.snapshot)),"cached cube common scene snapshot"); std::array<CloudReadback,4> colors; CloudReadback depth;
    reads(device,renderer,size,colors,depth); input={}; require(SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"cached cube consumer retires"); retired(result.pixels,colors,depth); return result;
}
static Native direct(ID3D12Device* device,ID3D12CommandQueue* queue,const std::vector<source::Face>& faces,Extent size) {
    std::vector<GrassDrawSource> draws; GrassFrameView view; view.width=size.width; view.height=size.height;
    for(const auto& face:faces) { draws.push_back(face.draw()); view.matrices.push_back(face.pose); }
    GrassSnapshot geometry; require(geometry.capture({mainFrame,1,79531,1},draws.data(),draws.size())==GrassCheck::Ready,"independent true closed cube owns six actual hard-normal faces");
    GrassRenderer renderer; TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=true; const auto start=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.create(device,queue,config,geometry,nullptr,TexturedMeshMode::OpaqueSimple)),"independent actual true3D cube native producer"); base::samplerSpans.emplace_back(start,base::accepted::info->GetNumStoredMessages());
    const auto clear=base::accepted::info->GetNumStoredMessages(); require(SUCCEEDED(renderer.record(geometry,view)),"independent actual true3D cube rasterizes original geometry, not a rendered image"); base::clearSpans.emplace_back(clear,base::accepted::info->GetNumStoredMessages());
    Native result(size); require(SUCCEEDED(renderer.snapshot(result.snapshot)),"true3D cube common scene snapshot"); std::array<CloudReadback,4> colors; CloudReadback depth;
    reads(device,renderer,size,colors,depth); geometry.clear(); view={}; require(SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"true3D cube producer retires"); retired(result.pixels,colors,depth); return result;
}
static void compare(const MainImage& actual,const MainImage& expected,const char* label) {
    require(actual.depth.size()==expected.depth.size(),"cube main comparison dimensions");
    for(std::size_t at=0;at<actual.depth.size();++at) {
        for(unsigned plane=0;plane<4;++plane) for(unsigned channel=0;channel<4;++channel) {
            const float bound=plane==2?.00006f:(plane==3?.002f:.0041f);
            if(!std::isfinite(actual.planes[plane][at][channel])||std::fabs(actual.planes[plane][at][channel]-expected.planes[plane][at][channel])>=bound)
                std::cerr<<label<<" pixel="<<at<<" plane="<<plane<<" channel="<<channel<<" native="<<actual.planes[plane][at][channel]<<" GL="<<expected.planes[plane][at][channel]<<std::endl;
            require(std::isfinite(actual.planes[plane][at][channel])&&std::fabs(actual.planes[plane][at][channel]-expected.planes[plane][at][channel])<bound,"independent source/direct cube material and normals retain original format bounds");
        }
        require(std::isfinite(actual.depth[at])&&std::fabs(actual.depth[at]-expected.depth[at])<.00002f,"independent source/direct cube main D32 retains original bound");
    }
    ++mainPairs;
}
struct Bank { std::unique_ptr<TerrainDeferredSceneFrame> scene; std::unique_ptr<OpaqueGeometryFrame> merged; };
static Bank bank(ID3D12Device* device,ID3D12CommandQueue* queue,TerrainOutputSnapshot snapshot,Extent size) {
    TerrainSceneFrameOwner owner; TerrainSceneInput typed; Frame frame; frame.number=mainFrame; frame.reset=Reset::FirstFrame;
    require(owner.adopt(std::move(snapshot),frame,size,typed,Opaque|Alpha),"cube main geometry enters exact-frame opaque scene ownership");
    Bank result; result.scene=std::make_unique<TerrainDeferredSceneFrame>(); result.merged=std::make_unique<OpaqueGeometryFrame>(); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(result.scene->record(device,commands.list(),typed)),"cube deferred material/depth copy records");
    const TerrainDeferredSceneFrame* layers[]={result.scene.get()}; require(SUCCEEDED(result.merged->record(device,commands.list(),layers,1))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"cube actual nearest D32+normal bank retires before contact consumers"); return result;
}
static Matrix inverseNative() { Matrix inverse{},result{}; require(impostorDepthInverse(source::projection(),inverse),"cube native camera inverse exists");
    for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) result[r*4+c]=inverse[c*4+r]; return result; }
static AmbientOcclusionParameters aoParameters(Extent size,bool enabled=true,bool linear=true) {
    AmbientOcclusionParameters result; result.frame=mainFrame; result.extent=size; result.enabled=enabled;
    result.useGtao=false; result.lightMapHdr=true; result.inverseProjection=inverseNative(); result.projectionScaleX=source::projection()[0];
    // Representative CLASSIC SSAO settings, not a claim to have observed live
    // uniforms. Scale the default 500/200-pixel settings to this 16px source.
    // Their ratio and main/source magnification remain fixed across cases.
    result.ssaoRadius=500.f*float(size.width)/2042.f; result.ssaoMaxRadius=200.f*float(size.width)/2042.f;
    result.ssaoFactor=.30f; result.ssaoFactorInverse=1.f/.30f; result.gtaoRadius=1.2f;
    result.depthWrapU=result.depthWrapV=SkyTextureWrap::Clamp; result.depthLinear=linear;
    for(unsigned phase=0;phase<2;++phase) { auto& blur=result.blur[phase]; blur.frame=mainFrame; blur.extent=size; blur.inverseProjection=result.inverseProjection;
        blur.delta={{phase?0.f:1.f,phase?1.f:0.f}}; blur.distFactor=.025f; blur.kernScale=.9375f;
        blur.kernel={{{{1,1,0}},{{.8f,.51f,1}},{{.4f,.17f,2}},{{.11f,.023f,3}}}};
        blur.depthWrapU=blur.depthWrapV=blur.lightWrapU=blur.lightWrapV=SkyTextureWrap::Clamp; blur.depthLinear=linear;
    }
    require(result.valid(),"representative classic SSAO plus independently owned two green blur phases is admitted"); return result;
}
static SkyTextureSnapshot aoNoise() {
    SkyTextureSnapshot result; result.resource=79601; result.revision=1; result.format=SkyTextureFormat::LinearRGBA32F;
    result.filter=SkyTextureFilter::Point; result.u=result.v=SkyTextureWrap::Repeat;
    result.mips={{128,128,std::vector<std::uint8_t>(128*128*16)}};
    for(unsigned y=0;y<128;++y) for(unsigned x=0;x<128;++x) {
        const std::array<float,4> value{{((x+y)&1)?-.6015625f:.6015625f,((x+2*y)&2)?-.798828125f:.798828125f,0,1}};
        std::memcpy(result.mips[0].bytes.data()+(y*128+x)*16,value.data(),16);
    }
    require(result.validate()==SkyTextureCheck::Ready,"cube actual native SSAO receives owned finite 128-square binary-exact noise"); return result;
}
struct Visibility { std::vector<float> raw,filtered; };
static Visibility nativeAO(ID3D12Device* device,ID3D12CommandQueue* queue,const Bank& input,Extent size,bool enabled=true,bool linear=true) {
    const auto parameters=aoParameters(size,enabled,linear); const auto noise=aoNoise(); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"cube actual AO consumer command list");
    AmbientOcclusionFrame owner; std::string diagnostic; const auto start=base::accepted::info->GetNumStoredMessages();
    const auto hr=owner.record(device,commands.list(),*input.merged,parameters,&noise,&diagnostic);
    if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&owner.validFor(mainFrame,size),"actual nearest native opaque bank records classic SSAO and both existing green blur phases");
    base::samplerSpans.emplace_back(start,base::accepted::info->GetNumStoredMessages());
    require(owner.raw()->GetDesc().Format==DXGI_FORMAT_R16_FLOAT&&owner.firstBlur()->GetDesc().Format==DXGI_FORMAT_R16_FLOAT&&owner.resource()->GetDesc().Format==DXGI_FORMAT_R32_FLOAT,
        "actual AO raw/horizontal/final storage formats remain unchanged");
    CloudReadback raw,final;
    for(auto* resource:{owner.raw(),owner.resource()}) base::transition(commands.list(),resource,readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(raw.create(device,owner.raw(),size.width,size.height))&&SUCCEEDED(raw.record(commands.list(),owner.raw()))&&
        SUCCEEDED(final.create(device,owner.resource(),size.width,size.height))&&SUCCEEDED(final.record(commands.list(),owner.resource())),"actual stored raw/filtered AO observers");
    for(auto* resource:{owner.raw(),owner.resource()}) base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,readState);
    Visibility result; std::vector<float> rgba;
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000))&&SUCCEEDED(raw.copyRgba32f(rgba))&&SUCCEEDED(final.copyR32f(result.filtered)),"actual raw/filtered AO bank retires before observations");
    result.raw.resize(result.filtered.size()); for(std::size_t at=0;at<result.raw.size();++at) result.raw[at]=rgba[at*4];
    if(!enabled) { for(unsigned at=0;at<result.raw.size();++at) {
        require(result.raw[at]==1&&result.filtered[at]==1,"AO disabled bypass leaves every source/main pixel exactly neutral"); ++aoOffPixels;
    } }
    ++aoCases; return result;
}
static Vec decode(const Pixel& packedNormal) {
    const double x=packedNormal[0]*4-2,y=packedNormal[1]*4-2,f=x*x+y*y,g=std::sqrt((std::max)(0.,1-f*.25));
    return {{x*g,y*g,1-f*.5}};
}
static unsigned sampleIndex(Extent size,int x,int y) {
    x=(std::max)(0,(std::min)(x,int(size.width)-1)); y=(std::max)(0,(std::min)(y,int(size.height)-1));
    return unsigned(int(size.height)-1-y)*size.width+unsigned(x);
}
static double sampledDepth(const MainImage& image,double u,double v,bool linear) {
    const auto size=image.size;
    if(!linear) return image.depth[sampleIndex(size,int(std::floor(u*size.width)),int(std::floor(v*size.height)))];
    const double x=u*size.width-.5,y=v*size.height-.5,fx=x-std::floor(x),fy=y-std::floor(y);
    const int ix=int(std::floor(x)),iy=int(std::floor(y));
    return (image.depth[sampleIndex(size,ix,iy)]*(1-fx)+image.depth[sampleIndex(size,ix+1,iy)]*fx)*(1-fy)+
        (image.depth[sampleIndex(size,ix,iy+1)]*(1-fx)+image.depth[sampleIndex(size,ix+1,iy+1)]*fx)*fy;
}
static Vec eyePosition(const MainImage& image,double u,double v,bool linear) {
    const auto inverse=inverseNative(); const std::array<double,4> p{{u*2-1,v*2-1,sampledDepth(image,u,v,linear),1}};
    std::array<double,4> result{}; for(unsigned c=0;c<4;++c) for(unsigned r=0;r<4;++r) result[c]+=p[r]*inverse[r*4+c];
    return {{result[0]/result[3],result[1]/result[3],result[2]/result[3]}};
}
struct Eligibility { unsigned positive=0,points=0; double maximumMargin=-1e30; };
static Eligibility ssaoEligibility(const MainImage& image,unsigned at,bool linear,const Vec* overrideNormal=nullptr,bool print=false) {
    const auto size=image.size; const auto params=aoParameters(size,true,linear);
    const double u=(at%size.width+.5)/size.width,v=1-(at/size.width+.5)/size.height;
    const auto P=eyePosition(image,u,v,linear),N=overrideNormal?*overrideNormal:decode(image.planes[2][at]); const auto noise=aoNoise();
    const unsigned nx=unsigned(at%size.width)%128,ny=unsigned(size.height-1-at/size.width)%128;
    std::array<float,4> reflection{}; std::memcpy(reflection.data(),noise.mips[0].bytes.data()+(ny*128+nx)*16,16);
    const std::array<std::array<double,2>,8> offsets{{{{-.015625,0}},{{.0625,0}},{{0,.140625}},{{0,-.25}},{{.7071*.390625,.7071*.390625}},
        {{-.7071*.5625,-.7071*.5625}},{{-.7071*.765625,.7071*.765625}},{{.7071,-.7071}}}};
    const double scale=(std::min)(params.ssaoRadius/-P[2],double(params.ssaoMaxRadius)); Eligibility result;
    for(unsigned sample=0;sample<offsets.size();++sample) {
        const double x=offsets[sample][0]/size.width,y=offsets[sample][1]/size.height,dot=x*reflection[0]+y*reflection[1];
        const double su=u+scale*(x-2*dot*reflection[0]),sv=v+scale*(y-2*dot*reflection[1]); const auto S=eyePosition(image,su,sv,linear);
        double elevation=0,length=0; for(unsigned lane=0;lane<3;++lane) { elevation+=(S[lane]-P[lane])*N[lane]; length+=N[lane]*N[lane]; }
        const double margin=elevation-.05*length; result.positive+=margin>0; result.points+=P[2]-S[2]>-1; result.maximumMargin=(std::max)(result.maximumMargin,margin);
        if(print) std::cerr<<"[TRACE] CLASSIC_SSAO idealLinear="<<linear<<" sample="<<sample<<" uv="<<su<<","<<sv
            <<" P="<<P[0]<<","<<P[1]<<","<<P[2]<<" S="<<S[0]<<","<<S[1]<<","<<S[2]<<" N="<<N[0]<<","<<N[1]<<","<<N[2]
            <<" dot(S-P,N)="<<elevation<<" gate=.05dot(N,N)="<<.05*length<<" margin="<<margin<<" eligible="<<(margin>0)<<std::endl;
    }
    return result;
}
static double aoObservationBound(double value) {
    // The EXISTING AO suite separates half RT storage from its fixed 512-float-
    // operation envelope. Use that same bound to label a decisive difference,
    // never the unrelated directional-shadow .006 bound.
    int exponent=0; std::frexp(std::abs(value),&exponent);
    const double halfUlp=std::abs(value)<std::ldexp(1.,-14)?std::ldexp(1.,-24):std::ldexp(1.,exponent-11);
    return halfUlp+512*double(std::numeric_limits<float>::epsilon())*(std::max)(1.,std::abs(value));
}
static bool decisivelyDarker(float actual,float reference) { return actual+aoObservationBound(actual)+aoObservationBound(reference)<reference; }
static bool ownsAnalyticFace(const base::Image& atlas,unsigned at,const Hit& sample) {
    if(!sample.valid||atlas.planes[0][at][3]<.01f) return false;
    const auto encoded=encode(normal(sample.face));
    return std::fabs(atlas.planes[2][at][0]-encoded[0])<.00006f&&std::fabs(atlas.planes[2][at][1]-encoded[1])<.00006f;
}
static void sourceOwnershipTrace(const base::Image& atlas,bool constant) {
    unsigned hits=0,depthOwned=0,normalOwned=0,printed=0,topFrontFootprints=0,ownedFootprints=0; double maximumDepth=0;
    for(unsigned y=0;y<sourceSide;++y) for(unsigned x=0;x<sourceSide;++x) {
        const unsigned at=y*sourceSide+x; const auto sample=hit((x+.5)*2/sourceSide-1,1-(y+.5)*2/sourceSide,source::projection()); if(!sample.valid) continue;
        ++hits; const double expected=windowDepth(source::projection(),sample.distance),difference=std::fabs(atlas.depth[at]-expected);
        maximumDepth=(std::max)(maximumDepth,difference); const bool depth=atlas.planes[0][at][3]>=.01f&&difference<=2.f/16777215.f; depthOwned+=depth;
        const auto expectedNormal=encode(normal(sample.face,constant)); const bool n=std::fabs(atlas.planes[2][at][0]-expectedNormal[0])<.00006f&&std::fabs(atlas.planes[2][at][1]-expectedNormal[1])<.00006f;
        normalOwned+=n;
        if(!depth&&printed++<8) std::cerr<<std::setprecision(12)<<"[TRACE] SOURCE_OWNER x="<<x<<" topY="<<y<<" analyticFace="<<sample.face<<" distance="<<sample.distance
            <<" analyticD24="<<expected<<" actualD24="<<atlas.depth[at]<<" delta="<<difference<<" alpha="<<atlas.planes[0][at][3]
            <<" normal="<<atlas.planes[2][at][0]<<","<<atlas.planes[2][at][1]<<" expectedNormal="<<expectedNormal[0]<<","<<expectedNormal[1]<<" normalOwned="<<n<<std::endl;
    }
    for(unsigned y=0;y+1<sourceSide;++y) for(unsigned x=0;x+1<sourceSide;++x) {
        bool eligible=true,owned=true,top=false,front=false;
        for(unsigned dy=0;dy<2;++dy) for(unsigned dx=0;dx<2;++dx) {
            const unsigned at=(y+dy)*sourceSide+x+dx; const auto sample=hit((x+dx+.5)*2/sourceSide-1,1-(y+dy+.5)*2/sourceSide,source::projection());
            const bool tf=sample.valid&&(sample.face==2||sample.face==4); eligible&=tf; top|=sample.valid&&sample.face==2; front|=sample.valid&&sample.face==4;
            owned&=ownsAnalyticFace(atlas,at,sample);
        }
        topFrontFootprints+=eligible&&top&&front; ownedFootprints+=eligible&&top&&front&&owned;
    }
    std::cout<<"[OBSERVE] SOURCE_OWNER analyticHits="<<hits<<" depthOwnedAtOriginal2D24Steps="<<depthOwned<<" hardNormalOwnedAtOriginalBound="<<normalOwned
        <<" idealUnsnappedVsActualRasterDepthDelta="<<maximumDepth<<" topFrontFootprints="<<topFrontFootprints<<" normalOwnedTopFrontFootprints="<<ownedFootprints<<std::endl;
}
static void trace(unsigned at,Extent size,const base::Image& atlas,const MainImage& cachedImage,const MainImage& directImage,
    const Visibility& cachedVisibility,const Visibility& directVisibility,const std::vector<float>& pointVisibility) {
    const unsigned x=at%size.width,y=at/size.width; const double u=(x+.5)/size.width,v=1-(y+.5)/size.height;
    std::cerr<<std::setprecision(10)<<"[TRACE] crease main="<<x<<","<<y<<" size="<<size.width<<"x"<<size.height<<" sourceUV="<<u<<","<<v
        <<" nativeD32="<<cachedImage.depth[at]<<" directD32="<<directImage.depth[at]<<" raw="<<cachedVisibility.raw[at]<<" directRaw="<<directVisibility.raw[at]
        <<" unusedPointAOReference="<<pointVisibility[at]<<" filtered="<<cachedVisibility.filtered[at]<<" directFiltered="<<directVisibility.filtered[at]<<std::endl;
    for(unsigned role=0;role<2;++role) { std::cerr<<"[TRACE] "<<(role?"direct":"cached")<<" mainNormal="; for(float value:(role?directImage:cachedImage).planes[2][at]) std::cerr<<value<<","; std::cerr<<std::endl; }
    const int firstX=static_cast<int>(std::floor(u*sourceSide-.5)),firstY=static_cast<int>(std::floor(v*sourceSide-.5));
    for(int dy=0;dy<2;++dy) for(int dx=0;dx<2;++dx) {
        const int tx=(std::max)(0,(std::min)(firstX+dx,int(sourceSide)-1)),ty=(std::max)(0,(std::min)(firstY+dy,int(sourceSide)-1));
        const auto sourceAt=unsigned(int(sourceSide)-1-ty)*sourceSide+unsigned(tx); const auto face=hit((tx+.5)*2/sourceSide-1,(ty+.5)*2/sourceSide-1,source::projection());
        std::cerr<<"[TRACE] sourceTapGL="<<tx<<","<<ty<<" analyticFace="<<(face.valid?int(face.face):-1)<<" alpha="<<atlas.planes[0][sourceAt][3]<<" D24="<<atlas.depth[sourceAt]<<" packedNormal=";
        for(float value:atlas.planes[2][sourceAt]) std::cerr<<value<<","; std::cerr<<std::endl;
    }
}
static void run(base::Oracle& oracle,source::SimpleOracle& simple,impostor_post_test::PostOracle& eyes,DepthOracle& feature,
    ID3D12Device* device,ID3D12CommandQueue* queue,bool constant,Extent size) {
    std::cout<<"[CASE] CUBE_CORNER constantNormals="<<constant<<" source="<<sourceSide<<"x"<<sourceSide<<" main="<<size.width<<"x"<<size.height<<std::endl;
    auto authored=source::Case{}; authored.faces=cube(constant); base::GlTargets sourceGL(oracle,true); ImpostorGenerationSource packet;
    const auto glAtlas=source::stockGenerate(oracle,simple,eyes,sourceGL,authored,&packet); const auto nativeAtlas=spatial::produce(device,queue,packet);
    base::compareAtlas(nativeAtlas.pixels,glAtlas,"closed cube independent stock SIMPLE/avatar source atlas"); ++sourcePairs;     // The ideal analytic plane is not a low-resolution GPU raster-depth oracle:
    // screen-coordinate vertex snapping changes sloped D24 by more than 2 steps.
    // Source ownership instead uses actual stock hard-face normal membership.
    // Constant-normal controls own an independently rendered hard-normal companion
    // with bit-identical actual depth, alpha, diffuse and specular.
    auto ownershipAtlas=glAtlas;
    if(constant) {
        auto hard=authored; hard.faces=cube(false); base::GlTargets hardGL(oracle,true);
        ownershipAtlas=source::stockGenerate(oracle,simple,eyes,hardGL,hard);
        require(ownershipAtlas.depth==glAtlas.depth&&ownershipAtlas.planes[0]==glAtlas.planes[0]&&ownershipAtlas.planes[1]==glAtlas.planes[1],
            "independent companion hard-face IDs change no actual raster D24/coverage/material in constant-normal control");
    }
    sourceOwnershipTrace(ownershipAtlas,false);
    SourceGeometry sourceGeometry(oracle,sourceGL,authored.faces);
    sourceGL.bind(false); const auto afterMetadata=sourceGL.read();
    require(afterMetadata.depth==glAtlas.depth&&afterMetadata.planes==glAtlas.planes,"independent GL metadata redraw leaves every original stock atlas material/depth bit unchanged");
    const auto nativeGeometry=readNativeGeometry(device,queue,nativeAtlas.image);
    double maximumGradientDifference=0; unsigned localMetadata=0;
    for(unsigned at=0;at<sourceSide*sourceSide;++at) {
        const auto& actual=nativeGeometry[at]; const auto& expected=sourceGeometry.pixels[at];
        for(float value:actual) require(std::isfinite(value),"native source metadata contains finite explicit raster derivatives/identity");
        require(actual[2]==expected[2]&&actual[3]==expected[3],"independent GL/native actual triangle ID and provenance-valid coverage match exactly");
        if(actual[3]==1) { ++localMetadata; for(unsigned lane=0;lane<2;++lane) maximumGradientDifference=(std::max)(maximumGradientDifference,double(std::fabs(actual[lane]-expected[lane]))); }
    }
    metadataPixels+=localMetadata; std::cout<<"[OBSERVE] SOURCE_GEOMETRY matchedExactTrianglePixels="<<localMetadata<<" maximumNativeVsGLGradientDelta="<<maximumGradientDifference<<" GLSourceMutation=0"<<std::endl;
    auto draw=base::billboard(nativeAtlas.image); draw.state.cullEnabled=false; draw.depthCamera=source::camera(mainFrame); draw.depthCamera.extent=size; draw.modelViewProjection=draw.depthCamera.projection;
    MainTargets cachedGL(oracle,size),pointGL(oracle,size),directGL(oracle,size);
    cachedGL.bind(); feature.draw(draw,sourceGL,packet.depthCamera,false,&sourceGeometry); const auto cachedReference=cachedGL.read();
    pointGL.bind(); feature.draw(draw,sourceGL,packet.depthCamera,true,&sourceGeometry); const auto pointReference=pointGL.read();
    require(cachedReference.depth==pointReference.depth&&cachedReference.planes[0]==pointReference.planes[0]&&cachedReference.planes[1]==pointReference.planes[1],
        "diagnostic point-normal provider changes no source coverage, depth, diffuse or specular input"); pointIdenticalDepthPixels+=static_cast<unsigned>(pointReference.depth.size());
    directGL.bind(); for(const auto& face:authored.faces) simple.draw(face); const auto directReference=directGL.read();
    auto nativeCached=cached(device,queue,nativeAtlas.image,size); auto nativeDirect=direct(device,queue,authored.faces,size);
    compare(nativeCached.pixels,cachedReference,"cached depth feature"); compare(nativeDirect.pixels,directReference,"independent direct cube");
    if(baselineDiagnostic) {
        MainTargets oldGL(oracle,size); oldGL.bind(); feature.draw(draw,sourceGL,packet.depthCamera,false,&sourceGeometry,false); const auto old=oldGL.read();
        unsigned changedNormal=0,changedDepth=0; for(unsigned at=0;at<old.depth.size();++at) {
            changedDepth+=std::fabs(old.depth[at]-cachedReference.depth[at])>=.00002f;
            changedNormal+=std::fabs(old.planes[2][at][0]-cachedReference.planes[2][at][0])>=.00006f||std::fabs(old.planes[2][at][1]-cachedReference.planes[2][at][1])>=.00006f;
        }
        metadataNormalDifference+=changedNormal; metadataDepthDifference+=changedDepth;
        std::cout<<"[OBSERVE] LEGACY_GL_DIAGNOSTIC changedNormalsAtOriginalBound="<<changedNormal<<" changedDepthAtOriginalBound="<<changedDepth<<" nativeLegacyRouteClaim=0"<<std::endl;
    }
    auto cachedBank=bank(device,queue,std::move(nativeCached.snapshot),size),directBank=bank(device,queue,std::move(nativeDirect.snapshot),size);
    const auto cachedOn=nativeAO(device,queue,cachedBank,size),directOn=nativeAO(device,queue,directBank,size),cachedOff=nativeAO(device,queue,cachedBank,size,false);
    // Point-normal GL feature is a NORMAL reference only. Its pixels are never
    // imported into native or fed to native AO. Counterfactual eligibility below
    // keeps actual native cached depth and substitutes only the analytic face N.
    const auto glPoint=cachedOn.raw;
    unsigned localCrease=0,localNormal=0,localPoint=0,localDirect=0,localBand=0,localFiltered=0,localNormalContact=0,localDepthContact=0;
    unsigned firstNormal=UINT_MAX,firstBand=UINT_MAX;
    for(unsigned y=0;y<size.height;++y) for(unsigned x=0;x<size.width;++x) {
        const auto at=y*size.width+x; const double u=(x+.5)/size.width,v=1-(y+.5)/size.height;
        const int pointX=(std::min)(int(sourceSide)-1,int(u*sourceSide)),pointY=(std::min)(int(sourceSide)-1,int(v*sourceSide));
        const auto pointFace=hit((pointX+.5)*2/sourceSide-1,(pointY+.5)*2/sourceSide-1,source::projection());
        const int firstX=int(std::floor(u*sourceSide-.5)),firstY=int(std::floor(v*sourceSide-.5)); bool fullCube=true,top=false,front=false;
        for(int dy=0;dy<2;++dy) for(int dx=0;dx<2;++dx) {
            const int tx=(std::max)(0,(std::min)(firstX+dx,int(sourceSide)-1)),ty=(std::max)(0,(std::min)(firstY+dy,int(sourceSide)-1));
            const auto sourceAt=unsigned(int(sourceSide)-1-ty)*sourceSide+unsigned(tx); const auto sample=hit((tx+.5)*2/sourceSide-1,(ty+.5)*2/sourceSide-1,source::projection());
            const bool belongs=ownsAnalyticFace(ownershipAtlas,sourceAt,sample);
            fullCube&=belongs&&(sample.face==2||sample.face==4); top|=belongs&&sample.face==2; front|=belongs&&sample.face==4;
        }
        if(!fullCube||!top||!front||!pointFace.valid||(pointFace.face!=2&&pointFace.face!=4)) continue;
        ++localCrease; ++coveredNormalMixes;
        require(std::isfinite(cachedOn.raw[at])&&std::isfinite(cachedOn.filtered[at])&&std::isfinite(directOn.raw[at])&&std::isfinite(directOn.filtered[at]),
            "actual classic SSAO/blur outputs are finite at independently selected fully covered cube crease pixels");
        const auto expected=encode(normal(pointFace.face,constant)); bool normalWrong=false,pointWrong=false;
        for(unsigned channel=0;channel<2;++channel) {
            normalWrong|=std::fabs(nativeCached.pixels.planes[2][at][channel]-expected[channel])>=.00006f;
            pointWrong|=std::fabs(pointReference.planes[2][at][channel]-expected[channel])>=.00006f;
        }
        localNormal+=normalWrong; localPoint+=pointWrong; if(normalWrong&&firstNormal==UINT_MAX) firstNormal=at;
        const auto mainHit=hit(u*2-1,v*2-1,source::projection());
        if(mainHit.valid) {
            const auto physical=encode(normal(mainHit.face,constant));
            for(unsigned channel=0;channel<2;++channel) localDirect+=std::fabs(nativeDirect.pixels.planes[2][at][channel]-physical[channel])>=.00006f;
        }
        const bool band=decisivelyDarker(cachedOn.raw[at],directOn.raw[at]); localBand+=band;
        localFiltered+=decisivelyDarker(cachedOn.filtered[at],directOn.filtered[at]); if(band&&firstBand==UINT_MAX) firstBand=at;
        const auto selectedNormal=normal(pointFace.face,constant);
        const auto observed=ssaoEligibility(nativeCached.pixels,at,true),point=ssaoEligibility(nativeCached.pixels,at,true,&selectedNormal),physical=ssaoEligibility(nativeDirect.pixels,at,true);
        localNormalContact+=observed.positive!=point.positive; localDepthContact+=point.positive!=physical.positive;
        aoEligibilityPixels+=observed.positive>0;
        contactActivePixels+=decisivelyDarker(cachedOn.raw[at],cachedOff.raw[at]);
    }
    std::cout<<"[OBSERVE] CUBE_CORNER constant="<<constant<<" main="<<size.width<<"x"<<size.height<<" fullyCoveredTopFrontCrease="<<localCrease
        <<" cachedNormalMismatch="<<localNormal<<" analyticPointMismatch="<<localPoint<<" analyticDirectMismatch="<<localDirect<<" rawAOFalseBand="<<localBand
        <<" filteredAOFalseBand="<<localFiltered<<" normalOnlySSAOEligibilityDelta="<<localNormalContact<<" pointDepthSSAOEligibilityDelta="<<localDepthContact<<std::endl;
    if(firstNormal!=UINT_MAX) trace(firstNormal,size,glAtlas,nativeCached.pixels,nativeDirect.pixels,cachedOn,directOn,glPoint);
    if(firstBand!=UINT_MAX) {
        if(firstBand!=firstNormal) trace(firstBand,size,glAtlas,nativeCached.pixels,nativeDirect.pixels,cachedOn,directOn,glPoint);
        std::cerr<<"[TRACE] cached actual native SSAO input eligibility (ideal double linear, no GL/native arithmetic-parity claim)"<<std::endl;
        ssaoEligibility(nativeCached.pixels,firstBand,true,nullptr,true);
        const auto px=firstBand%size.width,py=firstBand/size.width;
        const auto selected=hit((int((px+.5)*sourceSide/size.width)+.5)*2/sourceSide-1,(int((1-(py+.5)/size.height)*sourceSide)+.5)*2/sourceSide-1,source::projection());
        if(selected.valid) { const auto selectedNormal=normal(selected.face,constant); ssaoEligibility(nativeCached.pixels,firstBand,true,&selectedNormal,true); }
        std::cerr<<"[TRACE] direct3D actual native SSAO input eligibility"<<std::endl;
        ssaoEligibility(nativeDirect.pixels,firstBand,true,nullptr,true);
    }
    if(size.width>sourceSide) require(localCrease>0,"magnified closed cube has a genuinely covered interior top/front discontinuity; equal-size texel centres are the no-mixing control");
    creasePixels+=localCrease; normalFailures+=localNormal; pointOracleFailures+=localPoint; directNormalFailures+=localDirect;
    rawFalseBand+=localBand; filteredFalseBand+=localFiltered; normalOnlyContactPixels+=localNormalContact;
    if(constant) constantDepthContactPixels+=localDepthContact;
    else { physicalHardRawBand+=localBand; physicalHardFilteredBand+=localFiltered; }
}

static unsigned smoothSameTrianglePixels=0,smoothInterpolatedPixels=0,tiltedShadingPixels=0;
static void runSmooth(base::Oracle& oracle,source::SimpleOracle& simple,impostor_post_test::PostOracle& eyes,DepthOracle& feature,
    ID3D12Device* device,ID3D12CommandQueue* queue) {
    const Extent dimensions{64,48}; auto authored=source::Case{}; authored.faces=cube(false);
    for(auto& face:authored.faces) for(auto& vertex:face.vertices) {
        Vec n{{.2+.25*vertex.position[0],.45+.2*vertex.position[1],.87+.1*vertex.position[2]}};
        const double length=std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
        for(unsigned lane=0;lane<3;++lane) vertex.normal[lane]=float(n[lane]/length);
    }
    base::GlTargets sourceGL(oracle,true); ImpostorGenerationSource packet;
    const auto glAtlas=source::stockGenerate(oracle,simple,eyes,sourceGL,authored,&packet); const auto nativeAtlas=spatial::produce(device,queue,packet);
    base::compareAtlas(nativeAtlas.pixels,glAtlas,"independent smoothly varying tilted shading-normal source"); ++sourcePairs;
    SourceGeometry geometry(oracle,sourceGL,authored.faces); sourceGL.bind(false); const auto unchanged=sourceGL.read();
    require(unchanged.depth==glAtlas.depth&&unchanged.planes==glAtlas.planes,"smooth metadata observation mutates no stock source pixels");
    const auto provenance=readNativeGeometry(device,queue,nativeAtlas.image);
    for(unsigned at=0;at<sourceSide*sourceSide;++at) require(provenance[at][2]==geometry.pixels[at][2]&&provenance[at][3]==geometry.pixels[at][3],
        "smooth shading normals do not redefine independent source triangle provenance");
    auto draw=base::billboard(nativeAtlas.image); draw.state.cullEnabled=false; draw.depthCamera=source::camera(mainFrame); draw.depthCamera.extent=dimensions; draw.modelViewProjection=draw.depthCamera.projection;
    MainTargets expectedGL(oracle,dimensions),pointGL(oracle,dimensions),oldGL(oracle,dimensions);
    expectedGL.bind(); feature.draw(draw,sourceGL,packet.depthCamera,false,&geometry); const auto expected=expectedGL.read();
    pointGL.bind(); feature.draw(draw,sourceGL,packet.depthCamera,true,&geometry); const auto point=pointGL.read();
    oldGL.bind(); feature.draw(draw,sourceGL,packet.depthCamera,false,&geometry,false); const auto old=oldGL.read();
    auto actual=cached(device,queue,nativeAtlas.image,dimensions); compare(actual.pixels,expected,"smooth own-triangle corrected feature independent GL reference");
    require(expected.depth==point.depth&&expected.planes[0]==point.planes[0]&&expected.planes[1]==point.planes[1],"point-normal smooth negative changes neither corrected depth nor selected material");
    unsigned same=0,interpolated=0,tilted=0;
    for(unsigned y=0;y<dimensions.height;++y) for(unsigned x=0;x<dimensions.width;++x) {
        const auto at=y*dimensions.width+x; const double nu=(x+.5)/dimensions.width,nv=(y+.5)/dimensions.height;
        const int px=int(std::floor(nu*sourceSide)),py=int(std::floor(nv*sourceSide)); const auto selected=unsigned(py)*sourceSide+unsigned(px);
        const float id=provenance[selected][2]; if(provenance[selected][3]!=1||id<1||id>12) continue;
        const int firstX=int(std::floor(nu*sourceSide-.5)),firstY=int(std::floor(nv*sourceSide-.5)); bool complete=true;
        for(int dy=0;dy<2;++dy) for(int dx=0;dx<2;++dx) {
            const int tx=(std::max)(0,(std::min)(firstX+dx,int(sourceSide)-1)),ty=(std::max)(0,(std::min)(firstY+dy,int(sourceSide)-1));
            const auto sourceAt=unsigned(ty)*sourceSide+unsigned(tx);
            complete&=provenance[sourceAt][3]==1&&provenance[sourceAt][2]==id&&nativeAtlas.pixels.planes[0][sourceAt][3]>=.01f;
        }
        if(!complete) continue; ++same;
        bool differentPoint=false,differentGeometric=false; const auto geometric=encode(normal((unsigned(id)-1)/2));
        for(unsigned lane=0;lane<2;++lane) {
            require(std::fabs(actual.pixels.planes[2][at][lane]-old.planes[2][at][lane])<.00006f,
                "fully covered same-triangle footprint retains original hardware-linear smooth normal filtering at original bound");
            differentPoint|=std::fabs(actual.pixels.planes[2][at][lane]-point.planes[2][at][lane])>=.00006f;
            differentGeometric|=std::fabs(actual.pixels.planes[2][at][lane]-geometric[lane])>=.00006f;
        }
        interpolated+=differentPoint; tilted+=differentGeometric;
    }
    require(same>0&&interpolated>0&&tilted>0,"nonvacuous same-triangle smooth interpolation and shading normal independent of geometric face normal");
    smoothSameTrianglePixels+=same; smoothInterpolatedPixels+=interpolated; tiltedShadingPixels+=tilted;
    std::cout<<"[PASS] SMOOTH_TRIANGLE sameTriangle="<<same<<" differsFromNearestNormal="<<interpolated<<" differsFromGeometricFaceNormal="<<tilted
        <<" normalBound=.00006 sourceGlMutation=0 true3DInterpolationIdentityClaim=0"<<std::endl;
}
}

int main(int argc,char** argv) {
    namespace test=impostor_cube_corner_test; test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    test::baselineDiagnostic=argc==2&&!std::strcmp(argv[1],"--baseline"); require(argc==1||test::baselineDiagnostic,"cube corner suite accepts --cpu-only or --baseline"); Microsoft::WRL::ComPtr<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"cube corner actual debug layer"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"cube corner hardware factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) { DXGI_ADAPTER_DESC1 description{};
        require(SUCCEEDED(adapter->GetDesc1(&description)),"cube corner hardware adapter"); if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset(); }
    require(device!=nullptr,"cube corner suite requires actual hardware"); Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"cube corner complete bounded diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue; require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"cube corner actual source/main queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get(); spatial_alpha_test::gl_oracle::Context context; glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    impostor_test::Oracle oracle; test::source::SimpleOracle simple(oracle); impostor_post_test::PostOracle eyes; test::DepthOracle feature(oracle);
    for(bool constant:{false,true}) for(const auto dimensions:std::array<firedodo_native::Extent,2>{{{16,16},{64,48}}}) test::run(oracle,simple,eyes,feature,device.Get(),queue.Get(),constant,dimensions);
    test::runSmooth(oracle,simple,eyes,feature,device.Get(),queue.Get());
    impostor_test::validateDebug();
    std::cout<<"[OBSERVE] CUBE_CORNER TOTAL sourcePairs="<<test::sourcePairs<<" mainPairs="<<test::mainPairs<<" actualAOChains="<<test::aoCases<<" AOoffNeutralPixels="<<test::aoOffPixels<<" eligibleCreasePixels="<<test::aoEligibilityPixels
        <<" smoothSameTriangle="<<test::smoothSameTrianglePixels<<" smoothInterpolation="<<test::smoothInterpolatedPixels<<" tiltedShadingN="<<test::tiltedShadingPixels<<" metadataTrianglePixels="<<test::metadataPixels<<" oldGLNormalDifference="<<test::metadataNormalDifference<<" oldGLDepthDifference="<<test::metadataDepthDifference<<" crease="<<test::creasePixels<<" cachedNormalFailures="<<test::normalFailures<<" pointOracleFailures="<<test::pointOracleFailures
        <<" physicalHardRawBand="<<test::physicalHardRawBand<<" physicalHardFilteredBand="<<test::physicalHardFilteredBand<<" directAnalyticFailures="<<test::directNormalFailures<<" rawAOFalseBand="<<test::rawFalseBand<<" filteredAOFalseBand="<<test::filteredFalseBand
        <<" normalOnlySSAOEligibilityDelta="<<test::normalOnlyContactPixels<<" constantNormalPointDepthDelta="<<test::constantDepthContactPixels
        <<" contactActive="<<test::contactActivePixels<<" identicalDiagnosticDepth="<<test::pointIdenticalDepthPixels
        <<" originalNormalBound=.00006 originalD32Bound=.00002 originalAOHalfUlpPlus512FloatEnvelope=1 actualClassicSSAO=1 depthLinear=1 fullNewGLAOParityClaim=0 GLAtlasUploadsToNative=0 silhouetteIdentityClaim=0"<<std::endl;
    require(test::creasePixels>0&&test::pointOracleFailures==0&&test::directNormalFailures==0,"independent analytic point-face and direct3D normal references remain valid at original format bound");
        // The all-front-N material on six different faces is deliberately not a
    // physical convex-shading reference. Its total raw/filtered differences
    // remain reported above, with complete independent GL/native metadata and
    // GBuffer bounds still required. AO search taps may reach different source
    // silhouette footprints even when their receiver is an interior pixel.
    require(test::normalFailures==0&&test::physicalHardRawBand==0&&test::physicalHardFilteredBand==0,
        "physically hard-normal convex cube has no synthetic normal or darker raw/filtered SSAO crease at unchanged bounds");
    std::cout<<"[PASS] Native closed cube interior normal/SSAO regression"<<std::endl; return 0;
}
