// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Opt-in native impostor depth is a new feature. The independent GL oracle
// below extends the stock terminal explicitly; the unchanged stock planar
// terminal remains a decisive negative, not an alleged depth-aware baseline.
#include "../firedodo_native_impostor_cache_policy.h"
#pragma push_macro("main")
#undef main
#define main impostorDepthUnusedFoundationMain
#include "firedodo_native_impostor_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_opaque_geometry_frame.h"

namespace impostor_depth_test {
namespace base=impostor_test;
namespace body=avatar_test;
namespace accepted=legacy_ssr_test;
namespace gl=spatial_alpha_test::gl_oracle;
using Image=base::Image;
using Pixel=base::Pixel;
using Matrix=std::array<float,16>;
constexpr unsigned side=base::side;
constexpr Id mainFrame=901;
static unsigned cpuChecks=0,images=0,depthPixels=0,normalPixels=0,planarPixels=0;
static unsigned flippedDepthPixels=0,wrongConventionPixels=0,texelCentrePixels=0;
static unsigned maskPixels=0,intersectionPixels=0,admissionChecks=0,heldPairs=0;
static Matrix identity() { return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}}; }
static Matrix projection(float farDistance=4.f) {
    constexpr float nearDistance=.25f;
    return {{1,0,0,0,0,1,0,0,0,0,-farDistance/(farDistance-nearDistance),
        -farDistance*nearDistance/(farDistance-nearDistance),0,0,-1,0}};
}
static ImpostorDepthCamera camera(Id frame=801) {
    ImpostorDepthCamera result; result.enabled=true; result.frame=frame; result.extent={side,side};
    result.projection=projection(); result.view=identity(); result.coordinateOrigin={{1048576.25,2097152.5,64}};
    return result;
}
static Matrix multiplyIndependent(const Matrix& a,const Matrix& b) {
    Matrix result{}; for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c)
        for(unsigned k=0;k<4;++k) result[r*4+c]+=a[r*4+k]*b[k*4+c];
    return result;
}
static std::array<double,4> transform(const Matrix& a,const std::array<double,4>& p) {
    std::array<double,4> result{}; for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) result[r]+=double(a[r*4+c])*p[c]; return result;
}
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
static void cpu() {
    const auto source=camera(); auto main=camera(mainFrame); const auto uv=identity(); ImpostorDepthReprojection result;
    check(source.valid()&&main.validFor(mainFrame,{side,side}),"explicit source/main perspective camera packets require no GPU or GL context");
    check(buildImpostorDepthReprojection(source,main,main.projection,uv,result)&&
        impostorDepthMatrixMatches(result.sourceEyeToMainEye,identity()),"same-origin equal-view reconstruction is an exact relative camera identity");
    main.view={{.96f,0,.28f,0,0,1,0,0,-.28f,0,.96f,0,0,0,0,1}};
    main.projection[0]=.875f; main.projection[5]=.9375f; main.projection[2]=.125f; main.projection[6]=-.0625f;
    const auto observed=multiplyIndependent(main.projection,main.view);
    check(buildImpostorDepthReprojection(source,main,observed,uv,result),"same-origin rotated view and changed asymmetric frustum admit actual ray reprojection");
    for(const auto& point:std::array<std::array<double,4>,3>{{{{.1,.2,-.5,1}},{{-.4,-.3,-1,1}},{{.2,-.2,-2,1}}}}) {
        const auto sourceClip=transform(source.projection,point); auto native=transform(result.inverseSourceProjection,sourceClip);
        for(unsigned lane=0;lane<3;++lane) native[lane]/=native[3]; native[3]=1;
        native=transform(result.sourceEyeToMainClip,native); const auto direct=transform(observed,point);
        bool matches=true; for(unsigned lane=0;lane<4;++lane) matches&=std::fabs(native[lane]-direct[lane])<.000002;
        check(matches,"explicit independently transformed world points preserve source unprojection and main clip coordinates");
    }
    const auto saved=result;
    for(unsigned mode=0;mode<10;++mode) {
        auto badSource=source,badMain=main; auto badMvp=observed,badUv=uv;
        switch(mode) {
        case 0: badSource.enabled=false; break;
        case 1: badMain.enabled=false; break;
        case 2: badSource.frame=mainFrame+1; break;
        case 3: badMain.coordinateOrigin[0]+=.25; break;
        case 4: badMain.anchor[1]=1; break;
        case 5: badMain.view[3]=.01f; badMvp=multiplyIndependent(badMain.projection,badMain.view); break;
        case 6: badMvp[2]+=.1f; break;
        case 7: badUv[3]=.01f; break;
        case 8: badSource.projection=identity(); break;
        default: badMain.view[0]=1.1f; badMvp=multiplyIndependent(badMain.projection,badMain.view); break;
        }
        result=saved; std::string diagnostic;
        check(!buildImpostorDepthReprojection(badSource,badMain,badMvp,badUv,result,&diagnostic)&&!diagnostic.empty()&&
            result.inverseSourceProjection==saved.inverseSourceProjection&&result.sourceEyeToMainClip==saved.sourceEyeToMainClip,
            "missing/future/moved/nonrigid/orthographic/camera-unlinked/UV metadata rejects atomically before resource creation");
    }
    std::uint64_t atlasBytes=0;
    check(impostorCacheAtlasBytes({side,side},atlasBytes)&&atlasBytes==std::uint64_t(side)*side*20,"retaining existing native D24 adds no atlas texture or resident byte allocation");
    std::cout<<"[PASS] Native impostor depth CPU="<<cpuChecks<<" devices=0 GLContexts=0 changedOriginParallaxClaim=0"<<std::endl;
}
static body::Fixture rectangle(float l,float r,float b,float t,float distance,const Pixel& color,const Matrix& p=projection()) {
    auto result=base::flatBody(); result.state.minimumAlpha=0; result.state.cullEnabled=false;
    result.pose.modelViewProjection=p; result.image=frozen_pbr::texture(188100,{color});
    const std::array<std::array<float,2>,4> corners{{{{l,b}},{{r,b}},{{l,t}},{{r,t}}}};
    for(unsigned at=0;at<4;++at) {
        result.vertices[at].position={{(corners[at][0]+p[2])*distance/p[0],(corners[at][1]+p[6])*distance/p[5],-distance}};
        result.vertices[at].normal={{.28f,.36f,.88994384f}};
    }
    return result;
}
static std::vector<body::Fixture> fixtures() {
    return {rectangle(-.75f,.625f,-.75f,.625f,1,{{.19f,.43f,.71f,1}}),
        rectangle(-.25f,.375f,.25f,.875f,.5f,{{.83f,.27f,.11f,1}})};
}
static ImpostorGenerationSource source(const std::vector<body::Fixture>& draws,Id generation=1) {
    auto result=base::source(draws,generation); result.depthCamera=camera(); return result;
}
static TerrainPipelineConfig config() { TerrainPipelineConfig result; result.layout=CloudTargetLayout::ViewerHDR; result.emissive=true; return result; }
struct Produced { NativeImpostorAtlasImage image; Image pixels; };
static Produced produce(ID3D12Device* device,ID3D12CommandQueue* queue,ImpostorGenerationSource input) {
    NativeImpostorAtlas owner; std::string diagnostic; const auto begin=accepted::info->GetNumStoredMessages();
    const auto hr=owner.create(device,queue,input,&diagnostic); if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
    require(SUCCEEDED(hr),"native depth source owns complete authored source camera, actual body geometry and material snapshots");
    base::samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages()); const auto clear=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(owner.record()),"native source generation records original D24 and final read-only coverage mask");
    base::clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());
    const auto state=owner.depthOutputState(); require(state==(input.depthCamera.enabled?D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_COPY_SOURCE),"depth publication preserves baseline COPY_SOURCE and opt-in shader-read state exactly");
    std::array<CloudReadback,3> read; for(unsigned plane=0;plane<3;++plane) {
        auto* resource=owner.output(plane); base::transition(owner.readbackCommands(),resource,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(read[plane].create(device,resource,side,side))&&SUCCEEDED(read[plane].record(owner.readbackCommands(),resource)),"native source material observers never upload GL images");
        base::transition(owner.readbackCommands(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    if(state!=D3D12_RESOURCE_STATE_COPY_SOURCE) base::transition(owner.readbackCommands(),owner.depthOutput(),state,D3D12_RESOURCE_STATE_COPY_SOURCE);
    base::Depth24Readback depth; depth.record(device,owner.readbackCommands(),owner.depthOutput());
    if(state!=D3D12_RESOURCE_STATE_COPY_SOURCE) base::transition(owner.readbackCommands(),owner.depthOutput(),D3D12_RESOURCE_STATE_COPY_SOURCE,state);
    auto* const authoredDepth=owner.depthOutput();
    const auto metadata=input.depthCamera; input={}; require(SUCCEEDED(owner.submit())&&SUCCEEDED(owner.wait(30000)),"source metadata and caller draw objects expire before native D24 lease publishes");
    Produced result; result.image=owner.image(); require(result.image.valid(),"retired native source lease is valid");
    require(metadata.enabled?(result.image.depth()==authoredDepth&&result.image.depthCamera().projection==metadata.projection):!result.image.depth(),"enabled lease reuses exact native D24 allocation and owns its source camera without a copied depth texture");
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) for(unsigned plane=0;plane<3;++plane)
        require(SUCCEEDED(read[plane].copyRgbaPixel(x,y,result.pixels.planes[plane][y*side+x])),"retired source plane observation");
    result.pixels.depth=depth.read(); return result;
}
static ImpostorBillboardDraw draw(const NativeImpostorAtlasImage& image,const ImpostorDepthCamera& main) {
    auto result=base::billboard(image); result.depthCamera=main; result.modelViewProjection=multiplyIndependent(main.projection,main.view); result.state.cullEnabled=false;
    for(auto& vertex:result.vertices) vertex.position={{(vertex.uv[0]*2-1)*.75f,(vertex.uv[1]*2-1)*.75f,-.75f}};
    return result;
}
struct NativeOutput { Image pixels; TerrainOutputSnapshot snapshot; };
template<class Owner> static Image readOutput(ID3D12Device* device,Owner& owner,std::array<CloudReadback,4>& colors,CloudReadback& depth) {
    for(unsigned plane=0;plane<4;++plane) require(SUCCEEDED(colors[plane].create(device,owner.output(plane),side,side))&&SUCCEEDED(colors[plane].record(owner.readbackCommands(),owner.output(plane))),"actual native main terminal MRT observer");
    require(SUCCEEDED(depth.create(device,owner.depthOutput(),side,side))&&SUCCEEDED(depth.record(owner.readbackCommands(),owner.depthOutput())),"actual native main D32 observer");
    return {};
}
static Image readRetired(const std::array<CloudReadback,4>& colors,const CloudReadback& depth) {
    Image result; for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const auto at=y*side+x; for(unsigned plane=0;plane<4;++plane) require(SUCCEEDED(colors[plane].copyRgbaPixel(x,y,result.planes[plane][at])),"retired actual material image");
        require(SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[at])),"retired actual main D32 depth image");
    } return result;
}
static NativeOutput consume(ID3D12Device* device,ID3D12CommandQueue* queue,ImpostorBillboardFrame input,bool held=false) {
    NativeImpostorBillboardFrame owner; std::string diagnostic; const auto before=accepted::info->GetNumStoredMessages();
    const auto hr=owner.create(device,queue,config(),input,&diagnostic); if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
    require(SUCCEEDED(hr),"real native opt-in depth consumer owns independently generated native source lease"); base::samplerSpans.emplace_back(before,accepted::info->GetNumStoredMessages());
    const auto clear=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(owner.record()),"actual native depth ray warp records six source-frustum corners and per-fragment D24 reconstruction"); base::clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());
    NativeOutput result; require(SUCCEEDED(owner.snapshot(result.snapshot)),"native depth terminal retains ordinary scene snapshot adoption boundary");
    std::array<CloudReadback,4> colors; CloudReadback depth; (void)readOutput(device,owner,colors,depth);
    Microsoft::WRL::ComPtr<ID3D12Fence> gate; if(held) require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1)),"authoritative native consumer queue fence holds sole source lease");
    input={}; require(SUCCEEDED(owner.submit()),"caller camera/vertices/source leases may expire before actual native consumer submission retires");
    if(held) { require(owner.ready()==E_PENDING,"new native depth texture and camera are retained across real pending consumer ticket"); require(SUCCEEDED(gate->Signal(1)),"release held depth consumer"); ++heldPairs; }
    require(SUCCEEDED(owner.wait(30000)),"actual native depth consumer retires"); result.pixels=readRetired(colors,depth); return result;
}

// This independently authored GL depth feature does not use the native CPU
// transform builder or any native readback. It reads the actual GL-generated
// D24 and inverts both original camera matrices inside the GLSL program.
struct DepthOracle {
    base::Oracle& stock; GLuint program=0;
    explicit DepthOracle(base::Oracle& owner):stock(owner) {
        program=stock.api.glCreateProgram(); const auto prefix=stock.prefixSimple();
        const std::string vertex=R"(
uniform mat4 sourceProjection,sourceView,mainProjection,mainView;
in vec3 position; in vec2 texcoord0; out vec2 sourceUV;
void main() {
    sourceUV=texcoord0;
    vec4 sourceEye=inverse(sourceProjection)*vec4(texcoord0*2-1,.5,1);
    sourceEye/=sourceEye.w;
    vec4 p=mainProjection*mainView*inverse(sourceView)*sourceEye;
    gl_Position=vec4(p.xy,0,p.w);
}
)";
        const std::string fragment=R"(
uniform mat4 sourceProjection,sourceView,mainProjection,mainView;
uniform sampler2D diffuseMap,specularMap,normalMap,sourceDepth;
uniform float minimum_alpha,maskThreshold; uniform int control;
in vec2 sourceUV; out vec4 frag_data[4];
vec4 decodeNormal(vec4 norm); vec4 encodeNormal(vec3 n,float env,float flag);
// New-feature normal policy, independently evaluated from GL's own source
// images. A cleared packed normal is not geometry. Full covered footprints
// retain their original hardware-linear sample; a cutout edge is normalized
// only over source alpha/D24-covered support. The geometric constant-normal
// cutout fixture separately proves why mixing cleared normals is incorrect.
vec4 coveredSourceNormal(vec2 uv)
{
    ivec2 size=textureSize(normalMap,0);
    vec2 coordinate=uv*vec2(size)-vec2(.5);
    ivec2 lower=ivec2(floor(coordinate)); vec2 fraction=fract(coordinate);
    vec4 sum=vec4(0); float total=0; bool complete=true;
    for(int y=0;y<2;++y) for(int x=0;x<2;++x)
    {
        // Source UV is in [0,1]; MIRROR's first border equals edge clamp.
        ivec2 tap=clamp(lower+ivec2(x,y),ivec2(0),size-1);
        float alpha=texelFetch(diffuseMap,tap,0).a;
        float depth=texelFetch(sourceDepth,tap,0).r;
        bool covered=alpha>=minimum_alpha && !isnan(depth) && !isinf(depth) && depth>=0 && depth<maskThreshold;
        complete=complete&&covered;
        if(covered)
        {
            float weight=(x==0?1-fraction.x:fraction.x)*(y==0?1-fraction.y:fraction.y);
            sum+=texelFetch(normalMap,tap,0)*weight; total+=weight;
        }
    }
    if(complete) return texture(normalMap,uv);
    if(total>0) return sum/total;
    return texelFetch(normalMap,clamp(ivec2(floor(uv*vec2(size))),ivec2(0),size-1),0);
}
void main() {
    vec4 color=texture(diffuseMap,sourceUV);
    if(control!=5 && color.a<minimum_alpha) discard;
    vec2 depthUV=control==1?vec2(sourceUV.x,1-sourceUV.y):sourceUV;
    float d=texture(sourceDepth,depthUV).r;
    if(d>=1 || d<0 || (control!=5 && d>=maskThreshold)) discard;
    vec2 positionUV=control==3?(floor(sourceUV*16)+.5)/16:sourceUV;
    vec4 sourceEye=inverse(sourceProjection)*vec4(positionUV*2-1,control==4?d*2-1:d,1);
    if(sourceEye.w<=0) discard;
    sourceEye/=sourceEye.w;
    vec4 mainClip=mainProjection*mainView*inverse(sourceView)*sourceEye;
    if(mainClip.w<=0 || mainClip.z<0 || mainClip.z>mainClip.w) discard;
    gl_FragDepth=mainClip.z/mainClip.w;
    vec4 materialNormal=coveredSourceNormal(sourceUV);
    vec3 n=decodeNormal(materialNormal).xyz;
    if(control!=2) n=normalize(mat3(mainView*inverse(sourceView))*n);
    frag_data[0]=vec4(color.rgb,0);
    frag_data[1]=texture(specularMap,sourceUV);
    frag_data[2]=encodeNormal(n,materialNormal.z,GBUFFER_FLAG_HAS_ATMOS);
    frag_data[3]=vec4(0);
}
)";
        stock.attach(program,GL_VERTEX_SHADER,prefix+vertex);
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl"));
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+fragment); stock.outputLocation(program,0,"frag_data");
        stock.link(program,"independent new depth-aware GL feature oracle links full stock normal codec and independently inverted camera matrices");
    }
    void render(const ImpostorBillboardDraw& input,const base::GlTargets& atlas,const ImpostorDepthCamera& sourceCamera,int control=0) {
        stock.program=program; auto& api=stock.api; api.glUseProgram(program);
        for(const auto& item:std::array<std::pair<const char*,const Matrix*>,4>{{{"sourceProjection",&sourceCamera.projection},{"sourceView",&sourceCamera.view},{"mainProjection",&input.depthCamera.projection},{"mainView",&input.depthCamera.view}}})
            stock.matrix(api.glGetUniformLocation(program,item.first),1,GL_TRUE,item.second->data());
        stock.f("minimum_alpha",input.state.minimumAlpha); stock.f("maskThreshold",impostorMaskWindowZ); api.glUniform1i(api.glGetUniformLocation(program,"control"),control);
        for(unsigned plane=0;plane<4;++plane) {
            api.glActiveTexture(GL_TEXTURE0+plane); glBindTexture(GL_TEXTURE_2D,plane==3?atlas.depth:atlas.colors[plane]);
            const auto filter=plane==0||plane==3?GL_NEAREST:GL_LINEAR; glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_MIRRORED_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_MIRRORED_REPEAT);
            const char* names[]={"diffuseMap","specularMap","normalMap","sourceDepth"}; api.glUniform1i(api.glGetUniformLocation(program,names[plane]),static_cast<GLint>(plane));
        }
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE); glDisable(GL_BLEND);
        if(input.state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
        glCullFace(input.state.cullFace); glFrontFace(input.state.frontFace);
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(stock.vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer);
        api.glBufferData(GL_ARRAY_BUFFER,sizeof(input.vertices),input.vertices.data(),GL_STATIC_DRAW);
        const auto location=stock.attribute(program,"texcoord0"); require(location>=0,"independent depth GL feature consumes exact six canonical source UV corners");
        stock.enable(location); stock.pointer(location,2,GL_FLOAT,GL_FALSE,sizeof(ImpostorBillboardVertex),reinterpret_cast<const void*>(offsetof(ImpostorBillboardVertex,uv)));
        glDrawArrays(GL_TRIANGLES,0,6); stock.disable(location); api.glDeleteBuffers(1,&buffer);
    }
    ~DepthOracle() { stock.api.glUseProgram(0); stock.api.glDeleteProgram(program); }
};
static unsigned depthDifferences(const Image& a,const Image& b) {
    unsigned count=0; for(unsigned at=0;at<side*side;++at) count+=std::fabs(a.depth[at]-b.depth[at])>=.00002f; return count;
}
static unsigned normalDifferences(const Image& a,const Image& b) {
    unsigned count=0; for(unsigned at=0;at<side*side;++at) if(a.depth[at]<1&&b.depth[at]<1)
        count+=std::fabs(a.planes[2][at][0]-b.planes[2][at][0])>=.00006f||std::fabs(a.planes[2][at][1]-b.planes[2][at][1])>=.00006f;
    return count;
}
static void compare(const Image& actual,const Image& expected,const char* label,bool emptyAllowed=false) {
    unsigned covered=0; for(unsigned at=0;at<side*side;++at) {
        covered+=expected.depth[at]<1;
        for(unsigned plane=0;plane<4;++plane) for(unsigned channel=0;channel<4;++channel) {
            const float bound=plane<2?.0041f:(plane==2?.00006f:.002f),error=std::fabs(actual.planes[plane][at][channel]-expected.planes[plane][at][channel]);
            if(!std::isfinite(actual.planes[plane][at][channel])||error>=bound) std::cerr<<label<<" pixel="<<at<<" plane="<<plane<<" channel="<<channel<<" native="<<actual.planes[plane][at][channel]<<" GL="<<expected.planes[plane][at][channel]<<" bound="<<bound<<std::endl;
            require(std::isfinite(actual.planes[plane][at][channel])&&error<bound,"new native depth feature preserves original impostor material/normal/emissive format bounds");
        }
        const float error=std::fabs(actual.depth[at]-expected.depth[at]); if(error>=.00002f) std::cerr<<label<<" depth pixel="<<at<<" native="<<actual.depth[at]<<" GL="<<expected.depth[at]<<std::endl;
        require(std::isfinite(actual.depth[at])&&error<.00002f,"independently generated native/GL D24 reprojects to actual main D32 at original terminal depth bound");
    }
    require(emptyAllowed||covered>0,"positive depth feature oracle rasterizes actual source-covered fragments"); ++images; depthPixels+=covered;
    std::cout<<"[PASS] Native impostor depth "<<label<<" covered="<<covered<<std::endl;
}
static NativeOutput direct(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<body::Fixture> draws,const ImpostorDepthCamera& main) {
    for(auto& fixture:draws) {
        fixture.pose.modelViewProjection=main.projection; fixture.state.scope=AvatarDrawScope::MainOpaque;
        for(unsigned row=0;row<3;++row) for(unsigned joint=0;joint<15;++joint)
            std::copy_n(main.view.begin()+row*4,4,fixture.pose.palette[row*15+joint].begin());
    }
    const auto packet=body::snapshot(draws); auto view=body::view(draws); AvatarRenderer owner;
    const auto before=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(owner.create(device,queue,config(),packet)),"independent true 3D native body geometry producer"); base::samplerSpans.emplace_back(before,accepted::info->GetNumStoredMessages());
    const auto clear=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(owner.record(packet,view)),"actual native 3D source head/torso or slab rasterizes without any impostor depth texture"); base::clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());
    NativeOutput result; require(SUCCEEDED(owner.snapshot(result.snapshot)),"true 3D native geometry owns ordinary same-frame snapshot"); std::array<CloudReadback,4> colors; CloudReadback depth; (void)readOutput(device,owner,colors,depth);
    require(SUCCEEDED(owner.submit())&&SUCCEEDED(owner.wait(30000)),"actual native 3D body producer retires"); result.pixels=readRetired(colors,depth); return result;
}
static std::unique_ptr<TerrainDeferredSceneFrame> adopt(ID3D12Device* device,ID3D12CommandQueue* queue,TerrainOutputSnapshot snapshot) {
    Frame frame; frame.number=mainFrame; frame.reset=Reset::FirstFrame; TerrainSceneFrameOwner owner; TerrainSceneInput input;
    require(owner.adopt(std::move(snapshot),frame,{side,side},input,Opaque),"same-frame native depth output enters ordinary scene adoption without GL fallback");
    auto result=std::make_unique<TerrainDeferredSceneFrame>(); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(result->record(device,commands.list(),input))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"actual independent native geometry layers own deferred depth and matching normal"); return result;
}
static Image merge(ID3D12Device* device,ID3D12CommandQueue* queue,const TerrainDeferredSceneFrame& cache,const TerrainDeferredSceneFrame& slab,bool reverse) {
    const TerrainDeferredSceneFrame* layers[]={reverse?&slab:&cache,reverse?&cache:&slab}; OpaqueGeometryFrame owner; CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(owner.record(device,commands.list(),layers,2)),"actual whole-opaque native bank merges depth-preserved impostor with independent intersecting 3D surface in either layer order");
    constexpr auto read=opaque_geometry_detail::shaderRead; CloudReadback depth,normal;
    for(auto* resource:{owner.depth(),owner.normal()}) base::transition(commands.list(),resource,read,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(depth.create(device,owner.depth(),side,side))&&SUCCEEDED(depth.record(commands.list(),owner.depth()))&&SUCCEEDED(normal.create(device,owner.normal(),side,side))&&SUCCEEDED(normal.record(commands.list(),owner.normal())),"merged nearest actual depth and matching eye normal are independently observed");
    for(auto* resource:{owner.depth(),owner.normal()}) base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,read);
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"native whole-opaque intersection consumer retires"); Image result;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto at=y*side+x; require(SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[at]))&&SUCCEEDED(normal.copyRgbaPixel(x,y,result.planes[2][at])),"merged native geometry pixels copied after fence retirement"); }
    return result;
}
static void cases(base::Oracle& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    DepthOracle oracle(stock); const auto authored=fixtures(); base::GlTargets cache(stock,true); const auto referenceSource=stock.generate(cache,authored);
    auto produced=produce(device,queue,source(authored)); base::compareAtlas(produced.pixels,referenceSource,"new depth source owns exact independent D24 and binary coverage");
    auto main=camera(mainFrame); auto input=draw(produced.image,main); base::GlTargets target(stock,false); target.bind(); oracle.render(input,cache,camera()); const auto expected=target.read();
    // Move the sole lease into the consumer; producer wrappers and caller
    // camera packets are already gone when the actual held fence is pending.
    auto depthFrame=base::frame({input}); input={}; produced.image={}; auto native=consume(device,queue,std::move(depthFrame),true);
    compare(native.pixels,expected,"perspective source head/torso per-fragment depth and sole lease lifetime");
    const auto real=direct(device,queue,authored,main); unsigned exact3D=0;
    for(unsigned at=0;at<side*side;++at) if(expected.depth[at]<1) { require(std::fabs(native.pixels.depth[at]-real.pixels.depth[at])<.00002f,"same-origin depth-preserved native cache matches independently rasterized true 3D head/torso D32"); ++exact3D; }
    require(exact3D>0,"true native 3D depth comparison is nonvacuous");
    auto another=produce(device,queue,source(authored,2)); input=draw(another.image,main);
    auto culled=input; culled.state.cullEnabled=true; culled.state.cullFace=GL_BACK; culled.state.frontFace=GL_CCW;
    target.bind(); oracle.render(culled,cache,camera()); const auto cullReference=target.read();
    require(cullReference.depth==expected.depth&&cullReference.planes==expected.planes,
        "independent GL enabled BACK/CCW culling keeps canonical source-frustum corners and complete material image unchanged");
    compare(consume(device,queue,base::frame({culled})).pixels,cullReference,"native depth positive uses actual enabled BACK/CCW cull state");
    auto planar=input; planar.depthCamera.enabled=false;
    target.bind(); stock.terminalDraw(planar,cache); const auto flat=target.read(); compare(consume(device,queue,base::frame({planar})).pixels,flat,"unchanged stock/native planar baseline still preserves original behavior");
    planarPixels+=depthDifferences(expected,flat); require(planarPixels>0,"unchanged flat billboard is a decisive wrong-depth negative for real head/torso cache");
    target.bind(); oracle.render(input,cache,camera(),1); flippedDepthPixels+=depthDifferences(expected,target.read());
    target.bind(); oracle.render(input,cache,camera(),4); wrongConventionPixels+=depthDifferences(expected,target.read());
    auto slabFixture=rectangle(-.625f,.5f,-.625f,.75f,.75f,{{.23f,.81f,.13f,1}}); slabFixture.vertices[0].normal={{0,0,1}}; for(auto& vertex:slabFixture.vertices) vertex.normal={{0,0,1}};
    auto slab=direct(device,queue,{slabFixture},main); auto cachedScene=adopt(device,queue,std::move(native.snapshot)); auto slabScene=adopt(device,queue,std::move(slab.snapshot));
    unsigned headWins=0,slabWins=0;
    for(bool reverse:{false,true}) {
        const auto merged=merge(device,queue,*cachedScene,*slabScene,reverse);
        for(unsigned at=0;at<side*side;++at) {
            const bool cacheNear=native.pixels.depth[at]<=slab.pixels.depth[at]; const auto& nearest=cacheNear?native.pixels:slab.pixels;
            require(std::fabs(merged.depth[at]-nearest.depth[at])<.00002f,"actual native 3D slab occludes torso while closer preserved head occludes slab independently of layer order");
            if(nearest.depth[at]<1) for(unsigned c=0;c<4;++c) require(std::fabs(merged.planes[2][at][c]-nearest.planes[2][at][c])<.00006f,"native opaque bank chooses matching normal from the actual winning depth owner");
            if(native.pixels.depth[at]<1&&slab.pixels.depth[at]<1) { headWins+=cacheNear; slabWins+=!cacheNear; ++intersectionPixels; }
        }
    }
    require(headWins>0&&slabWins>0,"intersection fixture independently exercises both depth owners rather than a trivially frontmost plane");
    main.view={{.96f,0,.28f,0,0,1,0,0,-.28f,0,.96f,0,0,0,0,1}}; main.projection[0]=.875f; main.projection[5]=.9375f; main.projection[2]=.125f; main.projection[6]=-.0625f;
    input=draw(another.image,main); target.bind(); oracle.render(input,cache,camera()); const auto rotated=target.read(); compare(consume(device,queue,base::frame({input})).pixels,rotated,"same-origin rotated view, asymmetric frustum, projective UV and rotated encoded normals");
    target.bind(); oracle.render(input,cache,camera(),2); normalPixels+=normalDifferences(rotated,target.read());
    target.bind(); oracle.render(input,cache,camera(),3); texelCentrePixels+=depthDifferences(rotated,target.read());
    for(bool farClip:{false,true}) {
        auto clipping=camera(mainFrame); clipping.projection=projection(farClip?.75f:4.f); if(!farClip) { clipping.projection[10]=-4.f/(4.f-.75f); clipping.projection[11]=-3.f/(4.f-.75f); }
        auto clipped=draw(another.image,clipping); target.bind(); oracle.render(clipped,cache,camera()); const auto reference=target.read();
        compare(consume(device,queue,base::frame({clipped})).pixels,reference,farClip?"actual main far clipping rejects source torso":"actual main near clipping rejects source head");
        require(depthDifferences(expected,reference)>0,"per-fragment main clip-range rejection is decisive beyond source coverage");
    }
    const auto nearClear=rectangle(-.625f,.625f,-.625f,.625f,.25f/(1-impostorMaskWindowZ),{{.9f,.6f,.3f,1}},{{1,0,0,0,0,1,0,0,0,0,-1,-.25f,0,0,-1,0}});
    auto thresholdSource=source({nearClear},3); thresholdSource.depthCamera.projection=nearClear.pose.modelViewProjection;
    base::GlTargets thresholdCache(stock,true); const auto thresholdExpected=stock.generate(thresholdCache,{nearClear}); const auto thresholdNative=produce(device,queue,thresholdSource);
    base::compareAtlas(thresholdNative.pixels,thresholdExpected,"actual source D24 GREATER mask threshold remains authoritative");
    auto infiniteMain=camera(mainFrame); infiniteMain.projection=nearClear.pose.modelViewProjection; auto thresholdDraw=draw(thresholdNative.image,infiniteMain);
    target.bind(); oracle.render(thresholdDraw,thresholdCache,thresholdSource.depthCamera); const auto threshold=target.read();
    compare(consume(device,queue,base::frame({thresholdDraw})).pixels,threshold,"masked near-clear source depth never creates phantom main geometry",true);
    target.bind(); oracle.render(thresholdDraw,thresholdCache,thresholdSource.depthCamera,5); const auto phantom=target.read();
    // A mask-threshold sample is only about 5e-6 in front of clear depth,
    // legitimately inside the original D32 comparison bound. Its phantom
    // material and atmosphere coverage are decisive at their original bounds.
    for(unsigned at=0;at<side*side;++at) maskPixels+=
        std::fabs(phantom.planes[0][at][0]-threshold.planes[0][at][0])>=.0041f||
        std::fabs(phantom.planes[2][at][3]-threshold.planes[2][at][3])>=.00006f;
    require(flippedDepthPixels>0&&wrongConventionPixels>0&&normalPixels>0&&texelCentrePixels>0&&maskPixels>0,"independent reversed-depth-Y, GL-vs-native-depth, unrotated normal, snapped reconstruction UV and ignored coverage controls are all decisive at original bounds");
}
static void admission(ID3D12Device* device,ID3D12CommandQueue* queue,ID3D12Device* foreign,ID3D12CommandQueue* foreignQueue) {
    auto generated=produce(device,queue,source(fixtures(),4)); auto main=camera(mainFrame); auto input=draw(generated.image,main); const auto good=base::frame({input});
    NativeImpostorBillboardFrame retry; const auto initial=accepted::info->GetNumStoredMessages();
    for(unsigned mode=0;mode<9;++mode) {
        auto bad=good;
        switch(mode) {
        case 0: ++bad.draws[0].depthCamera.frame; break;
        case 1: ++bad.draws[0].depthCamera.extent.width; break;
        case 2: bad.draws[0].depthCamera.coordinateOrigin[1]+=.5; break;
        case 3: bad.draws[0].depthCamera.anchor[0]=1; break;
        case 4: bad.draws[0].depthCamera.view[3]=.02f; bad.draws[0].modelViewProjection=multiplyIndependent(bad.draws[0].depthCamera.projection,bad.draws[0].depthCamera.view); break;
        case 5: bad.draws[0].modelViewProjection[0]*=1.1f; break;
        case 6: bad.draws[0].textureMatrix[7]=.2f; break;
        case 7: ++bad.draws[0].identity.generation; break;
        default: bad.draws[0].depthCamera.projection=identity(); bad.draws[0].modelViewProjection=identity(); break;
        }
        require(retry.create(device,queue,config(),bad)==E_INVALIDARG&&!retry.output(0)&&!retry.depthOutput()&&accepted::info->GetNumStoredMessages()==initial,"invalid depth metadata rejects before allocation/PSO/commands and leaves the same consumer retryable"); ++admissionChecks;
    }
    NativeImpostorBillboardFrame wrongDevice; require(wrongDevice.create(foreign,foreignQueue,config(),good)==E_INVALIDARG&&!wrongDevice.output(0),"foreign native device cannot consume retained native D24 camera lease"); ++admissionChecks;
    auto legacySource=source(fixtures(),5); legacySource.depthCamera.enabled=false; const auto legacy=produce(device,queue,legacySource); const auto absent=base::frame({draw(legacy.image,main)});
    require(retry.create(device,queue,config(),absent)==E_INVALIDARG&&!retry.output(0),"depth mode rejects a legacy color-only lease rather than inventing source depth or camera metadata"); ++admissionChecks;
    const auto begin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(retry.create(device,queue,config(),good)),"same consumer accepts corrected source and main camera after all preallocation rejections"); base::samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    const auto clear=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(retry.record())&&SUCCEEDED(retry.submit())&&SUCCEEDED(retry.wait(30000)),"corrected native depth consumer retires normally"); base::clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());
}
} // namespace impostor_depth_test

int main(int argc,char** argv) {
    using namespace impostor_depth_test;
    cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"native impostor depth accepts only --cpu-only");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"native impostor depth actual debug layer"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"native impostor depth DXGI factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"native impostor depth hardware description");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset();
    }
    require(device!=nullptr,"native impostor depth requires actual hardware"); Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"native impostor depth unfiltered bounded debug queue");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"native impostor depth actual direct queue"); mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    Microsoft::WRL::ComPtr<IDXGIAdapter> warp; Microsoft::WRL::ComPtr<ID3D12Device> foreign; Microsoft::WRL::ComPtr<ID3D12CommandQueue> foreignQueue;
    require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign)))&&SUCCEEDED(foreign->CreateCommandQueue(&description,IID_PPV_ARGS(&foreignQueue))),"actual foreign device for depth lease rejection");
    gl::Context context; base::Oracle stock; cases(stock,device.Get(),queue.Get()); admission(device.Get(),queue.Get(),foreign.Get(),foreignQueue.Get()); base::validateDebug();
    std::cout<<"[PASS] Native impostor DEPTH CPU="<<cpuChecks<<" images="<<images<<" covered="<<depthPixels<<" planar="<<planarPixels<<" flippedDepth="<<flippedDepthPixels
        <<" convention="<<wrongConventionPixels<<" normalRotation="<<normalPixels<<" continuousUV="<<texelCentrePixels<<" coverageMask="<<maskPixels<<" intersections="<<intersectionPixels
        <<" preallocation="<<admissionChecks<<" held="<<heldPairs<<" GLAtlasUploadsToNative=0 extraResidentDepthBytes=0 changedOriginParallaxClaim=0 stockPlanarDepthFeatureClaim=0"<<std::endl;
    return 0;
}
