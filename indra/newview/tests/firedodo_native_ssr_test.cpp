// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Complete unchanged stock GLSL SSR/probe providers are the oracle. Existing
// actual mesh/terrain producers and frozen terminal lighting bounds are reused.
#pragma push_macro("main")
#undef main
#define main ssrUnusedTerrainMain
#include "firedodo_native_pbr_terrain_spatial_probe_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_ssr.h"
#include "../firedodo_native_ssr_shader.h"
#include "../firedodo_native_ssr_resources.h"

namespace ssr_test {
namespace common=mesh_spatial_test;
namespace terrain=terrain_spatial_test;
namespace frozen=firedodo_native_test;
namespace gl=spatial_alpha_test::gl_oracle;
using Scene=common::Scene; using Data=common::Data; using Pixel=common::Pixel; using Image=common::Image;
constexpr unsigned side=::extent;
static unsigned cpuChecks=0,kernelPairs=0,terminalPairs=0,historyGenerations=0,kernelHits=0,kernelMisses=0;
static void check(bool value,const char* message) { ++cpuChecks; require(value,message); }
static std::string historyShader() {
    return R"(
cbuffer Settings:register(b0){float4 historyConfig;};
float4 vs(uint id:SV_VertexID):SV_Position{float2 p=float2((id<<1)&2,id&2);return float4(p*2-1,0,1);}
struct Output{float4 color:SV_Target0;float depth:SV_Depth;};
Output ps(float4 p:SV_Position){Output o;float3 color=float3(.375,.625,.875);
if(historyConfig.z>.5)color=float3(.25+floor(p.x/4)*.25,.5+floor(p.y/4)*.125,.75+p.x*.0625);
o.color=float4(color*historyConfig.y,.375);o.depth=historyConfig.x+(historyConfig.w>.5?floor(p.x/4)*.015625:0);return o;}
)";
}
static std::string kernelShader() {
    return ssrShaderFunctions(2,3,0,2)+R"(
Texture2D<float4> oracleEye:register(t0);Texture2D<float4> oracleNormal:register(t1);
float4 vs(uint id:SV_VertexID):SV_Position{float2 p=float2((id<<1)&2,id&2);return float4(p*2-1,0,1);}
struct Output{float4 color:SV_Target0;float4 hits:SV_Target1;};
Output ps(float4 p:SV_Position){int2 pixel=int2(p.xy);float4 n=oracleNormal.Load(int3(pixel,0));
float2 tc=float2(p.x/ssrScreen.x,1-p.y/ssrScreen.y);Output o;
float hits=nativeTapScreenSpaceReflection(tc,oracleEye.Load(int3(pixel,0)).xyz,n.xyz,o.color,1-n.w);
o.hits=float4(hits,0,0,1);return o;}
Output sampleps(float4 p:SV_Position){float2 uv=oracleEye.Load(int3(int2(p.xy),0)).xy;Output o;
o.color=nativeSsrHitColor(uv);float depth;nativeSsrLinearDepth(uv,depth);o.hits=float4(depth,0,0,1);return o;}
)";
}
static void compile(const std::string& source,const char* label,Com<ID3DBlob>& vertex,Com<ID3DBlob>& pixel,const char* pixelEntry="ps") {
    for(unsigned stage=0;stage<2;++stage) {
        Com<ID3DBlob> diagnostic; auto& output=stage==0?vertex:pixel;
        const auto hr=D3DCompile(source.data(),source.size(),label,nullptr,nullptr,stage==0?"vs":pixelEntry,stage==0?"vs_5_0":"ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&output,&diagnostic);
        if(FAILED(hr)&&diagnostic) std::cerr<<static_cast<const char*>(diagnostic->GetBufferPointer());
        require(SUCCEEDED(hr)&&output&&output->GetBufferSize()>0,"complete native SSR/history shader compiles");
    }
}
static void cpu() {
    SsrParameters p; p.frame=801;p.extent={side,side};check(p.valid(),"default SSR settings own all128 finite source Poisson vectors and invertible matrices");
    for(unsigned kind=0;kind<16;++kind) {
        auto bad=p;
        if(kind==0)bad.frame=0;else if(kind==1)bad.extent={0,side};else if(kind==2)bad.iterationCount=0;
        else if(kind==3)bad.iterationCount=1025;else if(kind==4)bad.iterationCount=1.5f;else if(kind==5)bad.glossySampleCount=129;
        else if(kind==6)bad.glossySampleCount=0;else if(kind==7)bad.rayStep=-1;else if(kind==8)bad.distanceBias=-1;
        else if(kind==9)bad.adaptiveStepMultiplier=-1;else if(kind==10)bad.depthRejectBias=-1;
        else if(kind==11)bad.poisson[127][2]=std::numeric_limits<float>::quiet_NaN();
        else if(kind==12)bad.projection={};else if(kind==13)bad.inverseProjection={};else if(kind==14)bad.inverseModelViewDelta={};
        else bad.depthWrapV=static_cast<SsrTextureWrap>(99);
        check(!bad.valid(),"malformed or source-undefined native SSR controls/matrix/array domain reject");
    }
    for(float count:{1.f,4.f,128.f}){p.glossySampleCount=count;check(p.valid(),"source-defined glossy sample counts1/4/128 preserved");}
    for(unsigned control=0;control<3;++control){auto zero=p;if(control==0)zero.rayStep=0;else if(control==1)zero.distanceBias=0;else zero.adaptiveStepMultiplier=0;
        check(zero.valid(),"source-defined zero ray step/distance bias/adaptive multiplier remain valid bounded controls");}
    auto matchedLinear=p;matchedLinear.depthLinear=true;matchedLinear.colorLinear=true;
    matchedLinear.depthWrapU=matchedLinear.colorWrapU;matchedLinear.depthWrapV=matchedLinear.colorWrapV;
    check(matchedLinear.valid(),"matched linear color/depth sampler policy preserves real hardware interpolation precision");
    for(unsigned policy=0;policy<3;++policy){auto incompatible=matchedLinear;
        if(policy==0)incompatible.colorLinear=false;else if(policy==1)incompatible.depthWrapU=SsrTextureWrap::Repeat;else incompatible.depthWrapV=SsrTextureWrap::Repeat;
        check(!incompatible.valid(),"linear depth refuses incompatible color filter or U/V wrap instead of approximating source interpolation");}
    check(!SsrInput{}.validFor(801,{side,side}),"missing native scene history is never silently valid");
    Com<ID3DBlob> vertex,pixel;compile(kernelShader(),"native-SSR-observer",vertex,pixel);compile(historyShader(),"native-SSR-history-producer",vertex,pixel);
    check(vertex&&pixel,"actual complete SSR utility and native HDR/depth producer compile before GPU creation");
    std::cout<<"[PASS] SSR CPU checks="<<cpuChecks<<" source-defined parameter limits/matrices/Poisson and complete HLSL compilation"<<std::endl;
}
struct Pipeline {
    Com<ID3D12RootSignature> root;Com<ID3D12PipelineState> pso;
    void create(ID3D12Device* device,const std::string& source,const D3D12_ROOT_SIGNATURE_DESC& signature,
        const std::vector<DXGI_FORMAT>& formats,bool depth,const char* pixelEntry="ps") {
        Com<ID3DBlob> serialized,error,vertex,pixel;
        const auto hr=D3D12SerializeRootSignature(&signature,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)&&error)std::cerr<<static_cast<const char*>(error->GetBufferPointer());
        require(SUCCEEDED(hr)&&SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root))),"SSR test exact native root signature");
        compile(source,"native-SSR-test",vertex,pixel,pixelEntry);D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};
        state.pRootSignature=root.Get();state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        state.SampleMask=UINT_MAX;state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;state.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        state.RasterizerState.DepthClipEnable=TRUE;state.RasterizerState.FrontCounterClockwise=TRUE;
        for(auto& blend:state.BlendState.RenderTarget){blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
            blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;}
        state.DepthStencilState.DepthEnable=depth;state.DepthStencilState.DepthWriteMask=depth?D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
        state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        state.DepthStencilState.FrontFace={D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_COMPARISON_FUNC_ALWAYS};
        state.DepthStencilState.BackFace=state.DepthStencilState.FrontFace;state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.NumRenderTargets=static_cast<UINT>(formats.size());for(unsigned i=0;i<formats.size();++i)state.RTVFormats[i]=formats[i];
        state.DSVFormat=depth?DXGI_FORMAT_D32_FLOAT:DXGI_FORMAT_UNKNOWN;state.SampleDesc.Count=1;
        require(SUCCEEDED(device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pso))),"actual native SSR/history graphics pipeline");
    }
};
static void viewport(ID3D12GraphicsCommandList* list) {
    const D3D12_VIEWPORT view{0,0,float(side),float(side),0,1};const D3D12_RECT scissor{0,0,side,side};
    list->RSSetViewports(1,&view);list->RSSetScissorRects(1,&scissor);list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}
struct History {
    std::shared_ptr<SsrSceneHistory> owner;Image color{};std::array<float,side*side> depth{};
};
static History history(ID3D12Device* device,ID3D12CommandQueue* queue,float depth=.7f,float exposure=2,bool gradient=false,Id frame=800,bool depthGradient=false) {
    History result;result.owner=std::make_shared<SsrSceneHistory>();auto source=std::make_unique<frozen_pbr::Target>();source->create(device);
    D3D12_ROOT_PARAMETER root{};root.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;root.Constants={0,0,4};root.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC signature{};signature.NumParameters=1;signature.pParameters=&root;
    Pipeline pipeline;pipeline.create(device,historyShader(),signature,{DXGI_FORMAT_R16G16B16A16_FLOAT},true);
    CloudCommandContext commands;require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native SSR history production/copy list");
    source->clear(commands.list(),{{0,0,0,0}},false);viewport(commands.list());auto rtv=source->rtv->GetCPUDescriptorHandleForHeapStart(),dsv=source->dsv->GetCPUDescriptorHandleForHeapStart();
    commands.list()->OMSetRenderTargets(1,&rtv,FALSE,&dsv);commands.list()->SetGraphicsRootSignature(pipeline.root.Get());commands.list()->SetPipelineState(pipeline.pso.Get());
    const std::array<float,4> settings{{depth,exposure,gradient?1.f:0.f,depthGradient?1.f:0.f}};commands.list()->SetGraphicsRoot32BitConstants(0,4,settings.data(),0);commands.list()->DrawInstanced(3,1,0,0);
    require(SUCCEEDED(result.owner->record(device,commands.list(),source->color.Get(),source->depth.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_DEPTH_WRITE,
        frame,{side,side},exposure)),"SSR history owns native HDR/depth copy from actual GPU producer");
    require(result.owner->valid()&&result.owner->frame()==frame&&result.owner->preExposure()==exposure&&result.owner->matchesDevice(device)&&
        result.owner->color()!=source->color.Get()&&result.owner->depth()!=source->depth.Get(),"SSR retained history has independent native resource identity");
    const auto readState=SsrSceneHistory::readState;CloudReadback colorRead,depthRead;
    frozen::meshBarrier(commands.list(),result.owner->color(),readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
    frozen::meshBarrier(commands.list(),result.owner->depth(),readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(colorRead.create(device,result.owner->color(),side,side))&&SUCCEEDED(colorRead.record(commands.list(),result.owner->color()))&&
        SUCCEEDED(depthRead.create(device,result.owner->depth(),side,side))&&SUCCEEDED(depthRead.record(commands.list(),result.owner->depth())),"same owned SSR history observed for unchanged stock GL");
    frozen::meshBarrier(commands.list(),result.owner->color(),D3D12_RESOURCE_STATE_COPY_SOURCE,readState);
    frozen::meshBarrier(commands.list(),result.owner->depth(),D3D12_RESOURCE_STATE_COPY_SOURCE,readState);
    Com<ID3D12Fence> gate;require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(commands.submit()),"first GPU fence holds history copy ownership");
    source.reset();require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(commands.wait(30000)),"history retains destroyed native producer resources until first fence retires");
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){const auto at=y*side+x;require(SUCCEEDED(colorRead.copyRgbaPixel(x,y,result.color[at]))&&
        SUCCEEDED(depthRead.copyR32fPixel(x,y,result.depth[at]))&&result.depth[at]==depth+(depthGradient?float(x/4)*.015625f:0),"retained SSR source color and exact native depth remain observable");}
    ++historyGenerations;return result;
}
static SsrParameters parameters(const Scene& scene) {
    SsrParameters p;p.frame=801;p.extent={side,side};p.inverseProjection=scene.pbr.inverseProjection;
    p.iterationCount=64;p.rayStep=.05f;p.distanceBias=.03f;p.glossySampleCount=1;p.adaptiveStepMultiplier=1.6f;
    return p;
}
struct Stock:common::DeferredStock {
    PFNGLUNIFORMMATRIX4FVPROC matrix=gl::entry<PFNGLUNIFORMMATRIX4FVPROC>("glUniformMatrix4fv");
    PFNGLUNIFORM2FVPROC vec2=gl::entry<PFNGLUNIFORM2FVPROC>("glUniform2fv");
    PFNGLGETUNIFORMFVPROC uniform=gl::entry<PFNGLGETUNIFORMFVPROC>("glGetUniformfv");
    std::array<std::array<float,3>,128> observedPoisson{};
    Stock() {
        api.glDeleteProgram(program);program=api.glCreateProgram();
        const std::string prefix="#version 420 core\n#define FRAGMENT_SHADER 1\n#define SSR 1\n#define REF_SAMPLE_COUNT 32\n#define REFMAP_LEVEL 3\n"
            "#define GBUFFER_FLAG_SKIP_ATMOS 0.0\n#define GBUFFER_FLAG_HAS_ATMOS 0.34\n#define GBUFFER_FLAG_HAS_PBR 0.67\n#define GBUFFER_FLAG_HAS_HDRI 1.0\n"
            "#define GET_GBUFFER_FLAG(data,flag) (abs(data-flag)<0.1)\n"
            "struct GBufferInfo{vec4 albedo;vec4 specular;vec3 normal;vec4 emissive;float gbufferFlag;float envIntensity;};\n";
        const auto attach=[&](GLenum type,const std::string& source) {
            const auto shader=api.glCreateShader(type);const char* text=source.c_str();api.glShaderSource(shader,1,&text,nullptr);api.glCompileShader(shader);
            GLint valid=0;api.glGetShaderiv(shader,GL_COMPILE_STATUS,&valid);if(!valid){char log[16384]={};api.glGetShaderInfoLog(shader,sizeof(log),nullptr,log);std::cerr<<log;}
            require(valid!=0,"compile complete unchanged stock SSR/deferred/probe source");api.glAttachShader(program,shader);api.glDeleteShader(shader);
        };
        attach(GL_VERTEX_SHADER,"#version 420 core\nvoid main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.-1.,0,1);}");
        for(const char* name:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsVarsF.glsl",
            "class1/windlight/atmosphericsHelpersF.glsl","class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl",
            "class1/windlight/atmosphericsF.glsl","class1/deferred/deferredUtil.glsl","class3/deferred/screenSpaceReflUtil.glsl","class3/deferred/reflectionProbeF.glsl"}) {
            std::ifstream file(std::string("indra/newview/app_settings/shaders/")+name);require(file.good(),"read unchanged stock SSR providers");
            attach(GL_FRAGMENT_SHADER,prefix+std::string((std::istreambuf_iterator<char>(file)),{}));
        }
        attach(GL_FRAGMENT_SHADER,prefix+R"(
uniform sampler2D oraclePosition,oracleNormal,oracleAmbient;uniform vec2 screen_res;
uniform int observerMode;uniform float roughnessOverride;
float tapScreenSpaceReflection(int,vec2,vec3,vec3,inout vec4,sampler2D,float);
float getLinearDepth(vec2);
void sampleReflectionProbes(inout vec3,inout vec3,vec2,vec3,vec3,float,bool,vec3);
uniform sampler2D sceneMap;
layout(location=0)out vec4 irradiance_color;layout(location=1)out vec4 radiance_color;
void main(){ivec2 p=ivec2(gl_FragCoord.xy);vec3 pos=texelFetch(oraclePosition,p,0).xyz;
vec4 n=texelFetch(oracleNormal,p,0);vec3 ambient=texelFetch(oracleAmbient,p,0).xyz;vec2 tc=(vec2(p)+.5)/screen_res;
if(observerMode==2){vec2 uv=pos.xy;vec2 d=min(uv,1-uv);float fade=clamp(min(d.x,d.y)*10,0,1);
irradiance_color=texture(sceneMap,uv)*fade;radiance_color=vec4(getLinearDepth(uv),0,0,1);}
else if(observerMode==1){vec4 ssr=vec4(0);float rough=roughnessOverride>=0?roughnessOverride:n.w;
float hits=tapScreenSpaceReflection(1,tc,pos,n.xyz,ssr,sceneMap,1-rough);irradiance_color=ssr;radiance_color=vec4(hits,0,0,1);}
else{vec3 irradiance=ambient,radiance=vec3(0);sampleReflectionProbes(irradiance,radiance,tc,pos,n.xyz,1-n.w,false,ambient);
irradiance_color=vec4(irradiance,1);radiance_color=vec4(radiance,1);}}
)");
        api.glLinkProgram(program);GLint linked=0;api.glGetProgramiv(program,GL_LINK_STATUS,&linked);
        if(!linked){char log[16384]={};api.glGetProgramInfoLog(program,sizeof(log),nullptr,log);std::cerr<<log;}
        require(linked!=0,"link unchanged stock SSR utility/deferred position/probe caller with private observer");
        const auto block=api.glGetUniformBlockIndex(program,"ReflectionProbes");require(block!=GL_INVALID_INDEX,"stock SSR PBR reflection block remains active");
        GLint size=0;api.glGetActiveUniformBlockiv(program,block,GL_UNIFORM_BLOCK_DATA_SIZE,&size);require(size==blockSize,"SSR program preserves queried original probe UBO layout");api.glUniformBlockBinding(program,block,0);
        for(unsigned i=0;i<128;++i){const auto name=std::string("POISSON3D_SAMPLES[")+std::to_string(i)+"]";const auto location=api.glGetUniformLocation(program,name.c_str());
            require(location>=0,"actual SSR retains complete source128 Poisson array");uniform(program,location,observedPoisson[i].data());}
    }
    Result draw(const Data& data,const Scene& scene,const TerrainLightingParameters& lighting,const History& historyInput,
        const SsrParameters& p,unsigned observerMode=0,float roughness=-1,bool disabled=false) {
        api.glUseProgram(program);api.glUniform1i(api.glGetUniformLocation(program,"observerMode"),static_cast<GLint>(observerMode));
        uniformFloat(api.glGetUniformLocation(program,"roughnessOverride"),roughness);api.glUniform1i(api.glGetUniformLocation(program,"cube_snapshot"),disabled?1:0);
        for(const auto& entry:std::array<std::pair<const char*,float>,6>{{{"iterationCount",p.iterationCount},{"rayStep",p.rayStep},{"distanceBias",p.distanceBias},
            {"depthRejectBias",p.depthRejectBias},{"glossySampleCount",p.glossySampleCount},{"adaptiveStepMultiplier",p.adaptiveStepMultiplier}}})uniformFloat(api.glGetUniformLocation(program,entry.first),entry.second);
        const std::array<float,2> resolution{{float(side),float(side)}};vec2(api.glGetUniformLocation(program,"screen_res"),1,resolution.data());
        matrix(api.glGetUniformLocation(program,"projection_matrix"),1,GL_FALSE,p.projection.data());
        matrix(api.glGetUniformLocation(program,"inv_modelview_delta"),1,GL_FALSE,p.inverseModelViewDelta.data());
        // Independently convert native direct-depth inverse back to stock GL
        // NDC input: D3D depth=.5*zGL+.5*w, without native conversion helpers.
        auto inverse=p.inverseProjection;for(unsigned c=0;c<4;++c){inverse[8+c]=p.inverseProjection[8+c]*.5f;inverse[12+c]=p.inverseProjection[8+c]*.5f+p.inverseProjection[12+c];}
        matrix(api.glGetUniformLocation(program,"inv_proj"),1,GL_FALSE,inverse.data());
        std::array<GLuint,2> textures{};glGenTextures(2,textures.data());std::vector<float> color(side*side*4),depth(side*side);
        for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){const auto from=y*side+x,to=(side-1-y)*side+x;
            for(unsigned c=0;c<4;++c)color[to*4+c]=historyInput.color[from][c]/(c<3?historyInput.owner->preExposure():1.f);depth[to]=historyInput.depth[from];}
        const auto wrap=[](SsrTextureWrap value){return value==SsrTextureWrap::Repeat?GL_REPEAT:(value==SsrTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE);};
        for(unsigned i=0;i<2;++i){api.glActiveTexture(GL_TEXTURE5+i);glBindTexture(GL_TEXTURE_2D,textures[i]);
            glTexImage2D(GL_TEXTURE_2D,0,i==0?GL_RGBA16F:GL_R32F,side,side,0,i==0?GL_RGBA:GL_RED,GL_FLOAT,i==0?color.data():depth.data());
            const bool linear=i==0?p.colorLinear:p.depthLinear;glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,linear?GL_LINEAR:GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,linear?GL_LINEAR:GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(i==0?p.colorWrapU:p.depthWrapU));glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(i==0?p.colorWrapV:p.depthWrapV));}
        api.glUniform1i(api.glGetUniformLocation(program,"sceneMap"),5);api.glUniform1i(api.glGetUniformLocation(program,"sceneDepth"),6);
        const auto result=common::DeferredStock::draw(data,scene,lighting);glDeleteTextures(2,textures.data());
        require(glGetError()==GL_NO_ERROR&&gl::errors==0,"actual unchanged stock SSR history/filter/uniform execution clean");return result;
    }
};
struct RawPlane {
    Com<ID3D12Resource> texture,upload;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,const Image& values) {
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=side;
        desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&texture))),"owned actual SSR observer float input texture");
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT rows=0;UINT64 rowBytes=0,total=0;
        device->GetCopyableFootprints(&desc,0,1,0,&footprint,&rows,&rowBytes,&total);
        D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=total;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;
        buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload))),"owned SSR observer staging");
        void* mapped=nullptr;const D3D12_RANGE empty{0,0};require(SUCCEEDED(upload->Map(0,&empty,&mapped)),"map actual SSR observer staging");
        for(unsigned y=0;y<side;++y)std::memcpy(static_cast<unsigned char*>(mapped)+footprint.Offset+y*footprint.Footprint.RowPitch,values.data()+y*side,side*sizeof(Pixel));upload->Unmap(0,nullptr);
        D3D12_TEXTURE_COPY_LOCATION destination{},source{};destination.pResource=texture.Get();destination.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        source.pResource=upload.Get();source.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;source.PlacedFootprint=footprint;list->CopyTextureRegion(&destination,0,0,0,&source,nullptr);
        frozen::meshBarrier(list,texture.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
};
struct Kernel { Image color{},hits{}; };
static Kernel kernel(ID3D12Device* device,ID3D12CommandQueue* queue,const Scene& scene,const SsrInput& input,float roughness=-1,bool samplerOnly=false) {
    CloudCommandContext commands;require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native raw SSR utility observer list");
    Image eyes{},normals{};for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){const auto at=y*side+x;
        const auto eye=scene.depth[at]<1?common::decodedEye(scene,x,y):common::Vec{{0,0,-1}},n=scene.depth[at]<1?common::decodedNormal(scene,at):common::Vec{{0,0,1}};
        eyes[at]={{eye[0],eye[1],eye[2],1}};normals[at]={{n[0],n[1],n[2],roughness>=0?roughness:scene.planes[1][at][1]}};}
    std::array<RawPlane,2> planes;planes[0].record(device,commands.list(),eyes);planes[1].record(device,commands.list(),normals);
    const auto constants=ssrShaderConstants(&input);Com<ID3D12Resource> cbv;D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=sizeof(constants);buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;
    buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&cbv))),"actual shared SSR constant packing owner");
    void* mapped=nullptr;const D3D12_RANGE empty{0,0};require(SUCCEEDED(cbv->Map(0,&empty,&mapped)),"map shared SSR constants");std::memcpy(mapped,constants.data(),sizeof(constants));cbv->Unmap(0,nullptr);
    Com<ID3D12DescriptorHeap> srv,rtv;D3D12_DESCRIPTOR_HEAP_DESC descriptor{};descriptor.NumDescriptors=4;descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;descriptor.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    require(SUCCEEDED(device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&srv))),"SSR observer exact four-resource SRV bank");
    const auto stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);auto handle=srv->GetCPUDescriptorHandleForHeapStart();
    for(unsigned i=0;i<4;++i){D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Texture2D.MipLevels=1;view.Format=i<2?DXGI_FORMAT_R32G32B32A32_FLOAT:(i==2?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R32_FLOAT);
        device->CreateShaderResourceView(i<2?planes[i].texture.Get():(i==2?input.history->color():input.history->depth()),&view,handle);handle.ptr+=stride;}
    descriptor={};descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;descriptor.NumDescriptors=2;require(SUCCEEDED(device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&rtv))),"raw SSR observer two float outputs");
    std::array<Com<ID3D12Resource>,2> targets;std::array<D3D12_CPU_DESCRIPTOR_HANDLE,2> handles;
    heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=side;
    desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    const auto rtvStride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);auto targetHandle=rtv->GetCPUDescriptorHandleForHeapStart();
    for(unsigned i=0;i<2;++i){require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&targets[i]))),"native SSR observer float output creation");
        handles[i]=targetHandle;device->CreateRenderTargetView(targets[i].Get(),nullptr,targetHandle);targetHandle.ptr+=rtvStride;}
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,4,0,0,0};D3D12_ROOT_PARAMETER roots[2]{};
    roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;roots[0].DescriptorTable={1,&range};roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;roots[1].Descriptor={2,0};roots[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    const auto address=[](SsrTextureWrap value){return value==SsrTextureWrap::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:(value==SsrTextureWrap::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:D3D12_TEXTURE_ADDRESS_MODE_CLAMP);};
    D3D12_STATIC_SAMPLER_DESC sampler{};sampler.Filter=D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;sampler.AddressU=address(input.parameters.colorWrapU);sampler.AddressV=address(input.parameters.colorWrapV);
    sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;sampler.MaxAnisotropy=1;sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC signature{};signature.NumParameters=2;signature.pParameters=roots;signature.NumStaticSamplers=1;signature.pStaticSamplers=&sampler;
    Pipeline pipeline;pipeline.create(device,kernelShader(),signature,{DXGI_FORMAT_R32G32B32A32_FLOAT,DXGI_FORMAT_R32G32B32A32_FLOAT},false,samplerOnly?"sampleps":"ps");
    commands.list()->SetGraphicsRootSignature(pipeline.root.Get());commands.list()->SetPipelineState(pipeline.pso.Get());ID3D12DescriptorHeap* heaps[]={srv.Get()};commands.list()->SetDescriptorHeaps(1,heaps);
    commands.list()->SetGraphicsRootDescriptorTable(0,srv->GetGPUDescriptorHandleForHeapStart());commands.list()->SetGraphicsRootConstantBufferView(1,cbv->GetGPUVirtualAddress());
    commands.list()->OMSetRenderTargets(2,handles.data(),FALSE,nullptr);viewport(commands.list());commands.list()->DrawInstanced(3,1,0,0);
    std::array<CloudReadback,2> reads;for(unsigned i=0;i<2;++i){frozen::meshBarrier(commands.list(),targets[i].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(reads[i].create(device,targets[i].Get(),side,side))&&SUCCEEDED(reads[i].record(commands.list(),targets[i].Get())),"raw SSR utility RGBA/hit count observed before BRDF");}
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"raw SSR utility owner/staging retires on actual queue");Kernel result;
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x)require(SUCCEEDED(reads[0].copyRgbaPixel(x,y,result.color[y*side+x]))&&
        SUCCEEDED(reads[1].copyRgbaPixel(x,y,result.hits[y*side+x])),"all raw SSR HDR/RGBA/hits observed");return result;
}
static Scene mesh(ID3D12Device* device,ID3D12CommandQueue* queue,bool masked=false,bool rigged=false,float roughness=.2f) {
    common::Material m(rigged,masked);for(auto& vertex:m.fixture.vertices){vertex.normal={{0,1,0}};vertex.color={{255,255,255,255}};}
    const std::array<Pixel,4> values{{{{.3f,.4f,.5f,1}},{{.5f,.5f,1,1}},{{1,roughness,.37f,1}},{{.02f,.03f,.04f,1}}}};
    for(unsigned role=0;role<4;++role){auto& texture=m.fixture.textures[role];texture.format=SkyTextureFormat::LinearRGBA32F;texture.mips={{1,1,std::vector<std::uint8_t>(16)}};
        std::memcpy(texture.mips[0].bytes.data(),values[role].data(),16);texture.revision=skyTextureContentRevision(texture);}
    m.fixture.material.roughnessFactor=1;m.fixture.material.minimumAlpha=masked?.5f:0;
    if(masked){auto& base=m.fixture.textures[0];base.mips[0].width=base.mips[0].height=2;base.mips[0].bytes.resize(64);
        for(unsigned i=0;i<4;++i){auto value=values[0];value[3]=(i%2)?1.f:0.f;std::memcpy(base.mips[0].bytes.data()+i*16,value.data(),16);}base.revision=skyTextureContentRevision(base);}
    return common::produce(device,queue,std::move(m));
}
static Scene terrainScene(ID3D12Device* device,ID3D12CommandQueue* queue) {
    auto fixture=frozen::pbrTerrainFixture(0,true);for(auto& vertex:fixture.vertices)vertex.normal={{0,1,0}};
    for(unsigned slot=0;slot<4;++slot){fixture.material.slots[slot].roughness=fixture.material.slots[slot].metallic=1;
        for(unsigned role=0;role<2;++role){auto& texture=fixture.texture(static_cast<TerrainTextureRole>(static_cast<unsigned>(role==0?TerrainTextureRole::Normal0:TerrainTextureRole::MetalRough0)+slot));
            const Pixel value=role==0?Pixel{{.5f,.5f,1,1}}:Pixel{{1,.2f,.37f,1}};texture.format=TerrainTextureFormat::LinearRGBA32F;
            texture.mips={{1,1,std::vector<std::uint8_t>(16)}};std::memcpy(texture.mips[0].bytes.data(),value.data(),16);texture.revision=terrainTextureContentRevision(texture);}}
    return terrain::produce(device,queue,fixture);
}
static HRESULT record(TerrainLightingDiagnosticFrame& output,ID3D12Device* device,ID3D12GraphicsCommandList* list,
    const Scene& scene,const TerrainLightingParameters& lighting,const TerrainPbrLightingSnapshot* pbr,const PbrProbeSnapshot* spatial,
    const SsrInput* ssr,std::string* diagnostic=nullptr,bool legacy=false,const TerrainSunShadowSnapshot* shadow=nullptr,const TerrainAmbientOcclusionSnapshot* ao=nullptr) {
    return output.record(device,list,scene.native,lighting,diagnostic,shadow,ao,nullptr,nullptr,nullptr,pbr,legacy,nullptr,nullptr,nullptr,nullptr,nullptr,{},spatial,ssr);
}
static Image draw(ID3D12Device* device,ID3D12CommandQueue* queue,const Scene& scene,const TerrainLightingParameters& lighting,
    SsrInput ssr,const PbrProbeSnapshot* spatial,bool enabled=true,float shadowValue=1,float aoValue=1) {
    CloudCommandContext commands;require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"actual PBR SSR consumer list");
    auto pbr=scene.pbr;auto local=spatial?*spatial:PbrProbeSnapshot{};TerrainSunShadowSnapshot shadow;shadow.extent={side,side};shadow.texels.assign(side*side,shadowValue);
    TerrainAmbientOcclusionSnapshot ao;ao.extent={side,side};ao.texels.assign(side*side,aoValue);TerrainLightingDiagnosticFrame output;std::string diagnostic;
    const auto begin=common::info->GetNumStoredMessages();const auto hr=record(output,device,commands.list(),scene,lighting,&pbr,spatial?&local:nullptr,enabled?&ssr:nullptr,&diagnostic,false,
        shadowValue<1?&shadow:nullptr,aoValue<1?&ao:nullptr);common::samplers.emplace_back(begin,common::info->GetNumStoredMessages());
    if(FAILED(hr))std::cerr<<"SSR actual consumer "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&output.valid()&&output.ssrEnabled()==enabled&&output.ssrHistoryFrame()==(enabled?ssr.history->frame():0),"actual opaque/masked/terrain SSR branch publishes successful owned history metadata");
    CloudReadback read;require(SUCCEEDED(read.create(device,output.color(),side,side))&&SUCCEEDED(read.record(commands.list(),output.color())),"actual PBR SSR HDR terminal output");
    Com<ID3D12Fence> gate;require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(commands.submit()),"second GPU fence holds actual SSR consumer ownership");
    ssr={};pbr={};local.clear();shadow.texels.clear();ao.texels.clear();
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(commands.wait(30000)),"native SSR constants/history and probe/occlusion staging outlive destroyed caller inputs through second fence");return common::readImage(read);
}
static void compareKernel(const Kernel& actual,const Stock::Result& stock,const char* label,bool sampler=false) {
    unsigned hits=0,misses=0;
    for(unsigned at=0;at<side*side;++at) {
        for(unsigned c=0;c<4;++c){const float expected=stock.irradiance[at*4+c],observed=actual.color[at][c];
            const float bound=.00003f*(std::max)(1.f,std::fabs(expected));
            if(!std::isfinite(observed)||std::fabs(observed-expected)>=bound)std::cerr<<"SSR utility "<<label<<" pixel="<<at<<" c="<<c<<" actual="<<observed<<" stock="<<expected<<std::endl;
            require(std::isfinite(observed)&&std::fabs(observed-expected)<bound,"native SSR utility/filter RGBA matches actual unchanged stock GL at .00003-relative provider bound");}
        const float expected=stock.radiance[at*4];
        if(!std::isfinite(actual.hits[at][0])||std::fabs(actual.hits[at][0]-expected)>=.00003f)
            std::cerr<<"SSR utility hit/depth "<<label<<" pixel="<<at<<" x="<<at%side<<" y="<<at/side
                <<" actual="<<actual.hits[at][0]<<" stock="<<expected<<" difference="<<actual.hits[at][0]-expected
                <<" samplerOnly="<<sampler<<std::endl;
        require(std::isfinite(actual.hits[at][0])&&std::fabs(actual.hits[at][0]-expected)<.00003f,"native SSR utility hit count or sampled linear depth matches actual unchanged stock GL");
        if(!sampler){hits+=actual.hits[at][0]>0;misses+=actual.hits[at][0]==0;}
    }
    kernelHits+=hits;kernelMisses+=misses;++kernelPairs;
    std::cout<<"[PASS] SSR utility "<<label<<" hitPixels="<<hits<<" missPixels="<<misses<<" samplerOnly="<<sampler<<std::endl;
}
static void utility(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto scene=mesh(device,queue,false,false,0);Data data;auto lighting=common::parameters();unsigned hitCases=0,missCases=0;
    for(unsigned kind=0;kind<20;++kind) {
        auto p=parameters(scene);p.poisson=stock.observedPoisson;float depth=.7f,roughness=0;bool gradient=false;
        const char* label="direct hit";
        if(kind==1){label="binary refinement small distance bias";depth=.6f;p.adaptiveStepMultiplier=1;p.distanceBias=.0001f;}
        else if(kind==2){label="initialized forward-depth miss";depth=0;}
        else if(kind==3){label="self-depth epsilon rejection";depth=.4f;}
        else if(kind==4){label="starting depth cutoff";p.depthRejectBias=2;}
        else if(kind==5){label="iteration exhaustion";p.iterationCount=1;}
        else if(kind==6){label="half ray step";p.rayStep=.025f;}
        else if(kind==7){label="double ray step";p.rayStep=.1f;}
        else if(kind==8){label="adaptive exponential multiplier";p.adaptiveStepMultiplier=1.2f;}
        else if(kind==9){label="gloss below .45";roughness=.551f;}
        else if(kind==10){label="gloss exactly .45";roughness=.55f;}
        else if(kind==11){label="gloss above .45";roughness=.549f;}
        else if(kind==12){label="four glossy samples with source IGN/Poisson";p.glossySampleCount=4;roughness=.2f;}
        else if(kind==13){label="128 glossy samples with source IGN/Poisson";p.glossySampleCount=128;roughness=.2f;}
        else if(kind==14){label="camera translation into history eye";p.inverseModelViewDelta[12]=.02f;p.inverseModelViewDelta[13]=-.01f;p.inverseModelViewDelta[14]=.03f;p.rayStep=.025f;}
        else if(kind==15){label="off-axis projection and retained camera rotation";p.projection[12]=.01f;p.projection[13]=-.02f;
            const float c=std::cos(.01f),s=std::sin(.01f);p.inverseModelViewDelta[0]=c;p.inverseModelViewDelta[2]=-s;p.inverseModelViewDelta[8]=s;p.inverseModelViewDelta[10]=c;p.rayStep=.025f;}
        else if(kind==16){label="bilinear HDR history and frame exposure normalization";gradient=true;roughness=.2f;p.glossySampleCount=4;}
        else if(kind==17){label="source-defined zero ray step";p.rayStep=0;}
        else if(kind==18){label="source-defined zero distance bias";p.distanceBias=0;}
        else if(kind==19){label="source-defined zero adaptive multiplier";p.adaptiveStepMultiplier=0;}
        auto source=history(device,queue,depth,2,gradient);SsrInput input;input.history=source.owner;input.parameters=p;
        const auto reference=stock.draw(data,scene,lighting,source,p,1,roughness);const auto actual=kernel(device,queue,scene,input,roughness);compareKernel(actual,reference,label);
        bool anyHit=false,anyMiss=false;for(const auto& count:actual.hits){anyHit|=count[0]>0;anyMiss|=count[0]==0;}hitCases+=anyHit;missCases+=anyMiss;
        if(kind==0||kind==1)require(anyHit,"direct and binary refinement fixtures produce actual observed SSR hits");
        if(kind==2||kind==3||kind==4||kind==5||kind==9||kind==10||kind>=17)require(!anyHit,"defined miss/reject/zero-gloss/zero-control fixtures produce no SSR hits");
    }
    require(hitCases>0&&missCases>0,"native SSR utility suite discriminates hit and miss behavior");
    auto p=parameters(scene);p.poisson=stock.observedPoisson;p.inverseModelViewDelta[12]=5;
    auto source=history(device,queue);SsrInput input;input.history=source.owner;input.parameters=p;
    const auto safe=kernel(device,queue,scene,input,0);for(unsigned at=0;at<side*side;++at)
        require(safe.color[at]==Pixel{{0,0,0,0}}&&safe.hits[at][0]==0,"native first-offscreen safe extension emits finite exact miss");
    std::cout<<"[PASS] Native-only first-offscreen safety: no stock parity claim for uninitialized delta source path"<<std::endl;
    auto farScene=mesh(device,queue);farScene.pbr.inverseProjection[14]=-300;
    p=parameters(farScene);p.poisson=stock.observedPoisson;input.parameters=p;
    const auto farReference=stock.draw(data,farScene,lighting,source,p,1,0);
    const auto farActual=kernel(device,queue,farScene,input,0);
    compareKernel(farActual,farReference,"256m distance fade");for(const auto& count:farActual.hits)require(count[0]==0,"far view positions fade before ray work");
}
static void samplers(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    auto scene=mesh(device,queue);scene.pbr.inverseProjection[0]=scene.pbr.inverseProjection[5]=8.f/15;
    scene.pbr.inverseProjection[12]=scene.pbr.inverseProjection[13]=.5f;
    // Provider-only UV grid includes exact0/1 and footprints crossing edges;
    // this does not claim a new mesh producer camera transformation.
    Data data;auto source=history(device,queue,.625f,2,true,800,true);const auto lighting=common::parameters();
    std::array<Kernel,6> samples;unsigned index=0;
    for(bool linear:{false,true})for(SsrTextureWrap wrap:{SsrTextureWrap::Repeat,SsrTextureWrap::Mirror,SsrTextureWrap::Clamp}) {
        auto p=parameters(scene);p.poisson=stock.observedPoisson;p.colorLinear=linear;p.depthLinear=linear;p.colorWrapU=p.colorWrapV=p.depthWrapU=p.depthWrapV=wrap;
        SsrInput input;input.history=source.owner;input.parameters=p;
        const auto reference=stock.draw(data,scene,lighting,source,p,2);samples[index]=kernel(device,queue,scene,input,-1,true);
        compareKernel(samples[index],reference,linear?"linear color/depth endpoint address policy":"point color/depth endpoint address policy",true);++index;
    }
    require(samples[0].hits!=samples[1].hits&&samples[0].hits!=samples[3].hits,"actual repeated endpoint depth and linear interpolation discriminate address/filter policies");
    require(samples[0].color!=samples[3].color,"actual HDR color history point and bilinear filters discriminate interior footprints");
}
static void terminal(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    unsigned changed=0;
    for(unsigned family=0;family<4;++family) {
        auto scene=family==3?terrainScene(device,queue):mesh(device,queue,family==1,family==2);
        scene.pbr.specularOcclusion=true;
        for(bool classic:{false,true})for(unsigned bank=0;bank<2;++bank) {
            Data data;data.directional=true;if(bank==1)data.volume.influences.resize(1);const auto spatial=data.capture();
            auto p=parameters(scene);p.poisson=stock.observedPoisson;
            if(family==2){p.projection[0]=1/1.1f;p.projection[5]=1/.95f;}
            auto source=history(device,queue,.7f,2,true);SsrInput input;input.parameters=p;input.history=source.owner;
            auto lighting=common::parameters(classic);const auto expected=stock.draw(data,scene,lighting,source,p);
            const auto actual=draw(device,queue,scene,lighting,input,&spatial);common::compare(actual,scene,lighting,expected,"actual PBR mesh/mask/weighted/terrain SSR uses unchanged stock caller and frozen terminal .0005 bound");++terminalPairs;
            if(family==0&&bank==0){const auto probes=common::draw(device,queue,scene,lighting,&spatial);for(unsigned at=0;at<side*side;++at)for(unsigned c=0;c<3;++c)changed+=std::fabs(actual[at][c]-probes[at][c])>.0005f;}
        }
    }
    require(changed>0,"actual PBR SSR contributes beyond unchanged spatial probe-only output");
    auto scene=mesh(device,queue);scene.pbr.specularOcclusion=true;Data data;data.directional=true;const auto spatial=data.capture();auto p=parameters(scene);p.poisson=stock.observedPoisson;
    auto source=history(device,queue,.7f,2,true);SsrInput input;input.parameters=p;input.history=source.owner;
    auto lighting=common::parameters();lighting.ssaoIrradianceScale=.6f;lighting.ssaoIrradianceMax=.15f;lighting.ssaoEffectValue=.8f;lighting.ssaoEffectSaturation=.4f;
    const auto expected=stock.draw(data,scene,lighting,source,p);common::compare(draw(device,queue,scene,lighting,input,&spatial,true,.01f,.65f),scene,lighting,expected,
        "SSR radiance precedes unchanged shadow/SSAO/desaturation/specular occlusion and BRDF",.01f,.65f);++terminalPairs;
    auto one=history(device,queue,.7f,1,true);SsrInput oneInput;oneInput.history=one.owner;oneInput.parameters=p;
    const auto oneImage=draw(device,queue,scene,lighting,oneInput,&spatial),twoImage=draw(device,queue,scene,lighting,input,&spatial);
    require(oneImage==twoImage,"native SSR history preExposure1 and2 normalize to bit-identical raw radiance before current terminal exposure");
    lighting.preExposure=.125f;const auto lowExpected=stock.draw(data,scene,lighting,source,p);
    common::compare(draw(device,queue,scene,lighting,input,&spatial),scene,lighting,lowExpected,"different current exposure preserves original terminal preExposure multiplication");++terminalPairs;
    const auto absent=ssr_test::draw(device,queue,scene,lighting,SsrInput{},&spatial,false),old=common::draw(device,queue,scene,lighting,&spatial);
    require(absent==old,"null/first/reset native SSR input is bit-identical to original spatial probe-only lighting");
    const auto cubeSnapshot=stock.draw(data,scene,lighting,source,p,0,-1,true);common::compare(absent,scene,lighting,cubeSnapshot,"stock cube_snapshot SSR suppression preserves existing probe output");++terminalPairs;
    auto defaultScene=mesh(device,queue);Data defaultData;defaultData.directional=true;defaultData.volume.influences.resize(1);
    const auto defaultPacket=defaultData.capture();defaultScene.pbr.radiance=defaultPacket.defaultRadiance();
    const auto& ambientBank=defaultPacket.ambient().irradiance();
    require(ambientBank.cubes().size()==1&&ambientBank.cubes()[0].cubeIndex==0&&
        defaultScene.pbr.irradiance.capture(801,1,ambientBank.resource(),ambientBank.arrayCubes(),ambientBank.cubes()[0].mips)==WaterProbeCheck::Ready,
        "default-only SSR gate owns the exact independently captured cube0 irradiance used by stock GL");
    defaultScene.pbr.environmentTransform=defaultData.volume.environment;defaultScene.pbr.maxProbeLod=defaultData.maxLod;
    defaultScene.pbr.radianceScale=defaultData.volume.influences[0].parameters[1];defaultScene.pbr.irradianceScale=defaultData.volume.influences[0].parameters[0];
    const auto& center=defaultData.volume.influences[0].sphere;defaultScene.pbr.defaultProbeCenterEye={{center[0],center[1],center[2]}};
    require(defaultScene.pbr.validFor(801),"actual default-only cube scales/LOD/environment remain valid for native source frame");
    auto defaultParameters=parameters(defaultScene);defaultParameters.poisson=stock.observedPoisson;
    SsrInput defaultInput;defaultInput.history=source.owner;defaultInput.parameters=defaultParameters;
    for(bool classic:{false,true}) {
        const auto defaultLighting=common::parameters(classic);
        const auto reference=stock.draw(defaultData,defaultScene,defaultLighting,source,defaultParameters);
        common::compare(ssr_test::draw(device,queue,defaultScene,defaultLighting,defaultInput,nullptr),defaultScene,defaultLighting,reference,
            "default-only level0 path mixes SSR with actual cube0/scales/LOD through unchanged stock caller and original frozen .0005 terminal bound");++terminalPairs;
    }
    auto legacy=terrain::produceOwned(device,queue,frozen::terrainPoolFixture(false,.6f,1,.25f,false,801));p=parameters(legacy);p.poisson=stock.observedPoisson;input.parameters=p;
    const auto legacyOld=common::draw(device,queue,legacy,lighting,&spatial),legacySsr=draw(device,queue,legacy,lighting,input,&spatial);
    require(legacyOld==legacySsr,"actual legacy terrain material flag remains bit-identical when independent SSR bank is supplied");
    // Last external history owner is destroyed before its queued consumer is
    // allowed through the second fence. No source owner remains in the caller.
    auto lifetime=history(device,queue);SsrInput last;last.history=lifetime.owner;last.parameters=parameters(scene);last.parameters.poisson=stock.observedPoisson;lifetime.owner.reset();
    (void)draw(device,queue,scene,lighting,std::move(last),&spatial);
    std::cout<<"[PASS] Actual opaque/mask/weighted/PBR terrain SSR terminal pairs="<<terminalPairs<<" changedPbrComponents="<<changed
        <<" legacy/null bit identity, cube suppression, source exposure normalization and two-fence destruction"<<std::endl;
}
static void admission(Stock& stock,ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    auto scene=mesh(device,queue);Data data;const auto spatial=data.capture();const auto lighting=common::parameters();auto source=history(device,queue);
    SsrInput good;good.history=source.owner;good.parameters=parameters(scene);good.parameters.poisson=stock.observedPoisson;
    CloudCommandContext commands;require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native SSR strict corrected-retry list");
    TerrainLightingDiagnosticFrame output;std::string diagnostic;const auto initial=common::info->GetNumStoredMessages();
    const auto reject=[&](const SsrInput& input,const TerrainPbrLightingSnapshot* pbr,bool legacy=false) {
        require(record(output,device,commands.list(),scene,lighting,pbr,&spatial,&input,&diagnostic,legacy)==E_INVALIDARG&&!output.valid()&&!output.color()&&!output.ssrEnabled()&&output.ssrHistoryFrame()==0&&
            common::info->GetNumStoredMessages()==initial,"invalid supplied SSR packet/policy rejects before allocation and publishes no successful telemetry");
    };
    for(unsigned kind=0;kind<7;++kind){auto bad=good;if(kind==0)bad.history.reset();else if(kind==1)bad.parameters.frame=802;
        else if(kind==2)bad.parameters.extent.width=side-1;else if(kind==3)bad.parameters.glossySampleCount=129;
        else if(kind==4)bad.parameters.inverseProjection[14]+=.01f;else if(kind==5)bad.history=std::make_shared<SsrSceneHistory>();else bad.parameters.projection={};reject(bad,&scene.pbr);}
    for(unsigned policy=0;policy<3;++policy){auto bad=good;bad.parameters.depthLinear=true;
        bad.parameters.depthWrapU=bad.parameters.colorWrapU;bad.parameters.depthWrapV=bad.parameters.colorWrapV;
        if(policy==0)bad.parameters.colorLinear=false;else if(policy==1)bad.parameters.depthWrapU=SsrTextureWrap::Repeat;else bad.parameters.depthWrapV=SsrTextureWrap::Repeat;
        reject(bad,&scene.pbr);}
    auto disabled=scene.pbr;disabled.probesEnabled=false;reject(good,&disabled);reject(good,nullptr);reject(good,&scene.pbr,true);
    auto sameFrame=history(device,queue,.7f,2,false,801);auto notOlder=good;notOlder.history=sameFrame.owner;
    // Its independent native producer legitimately emitted inherited warnings;
    // establish a new no-allocation boundary after that generation completes.
    const auto beforeSame=common::info->GetNumStoredMessages();require(record(output,device,commands.list(),scene,lighting,&scene.pbr,&spatial,&notOlder)==E_INVALIDARG&&!output.valid()&&
        common::info->GetNumStoredMessages()==beforeSame,"same-frame history is rejected instead of silently substituting current scene data");
    const auto begin=common::info->GetNumStoredMessages();require(SUCCEEDED(record(output,device,commands.list(),scene,lighting,&scene.pbr,&spatial,&good,&diagnostic))&&output.ssrEnabled(),"same native SSR consumer accepts corrected admitted history after preallocation failures");
    common::samplers.emplace_back(begin,common::info->GetNumStoredMessages());CloudReadback read;
    require(SUCCEEDED(read.create(device,output.color(),side,side))&&SUCCEEDED(read.record(commands.list(),output.color()))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"corrected native SSR output retires on actual owner queue");(void)common::readImage(read);
    D3D12_COMMAND_QUEUE_DESC desc{};Com<ID3D12CommandQueue> otherQueue;require(SUCCEEDED(foreign->CreateCommandQueue(&desc,IID_PPV_ARGS(&otherQueue))),"SSR foreign-device queue");
    CloudCommandContext other;require(SUCCEEDED(other.create(foreign,otherQueue.Get()))&&SUCCEEDED(other.begin()),"SSR foreign-device list");TerrainLightingDiagnosticFrame wrong;
    const auto before=common::info->GetNumStoredMessages();require(record(wrong,device,other.list(),scene,lighting,&scene.pbr,&spatial,&good)==E_INVALIDARG&&!wrong.valid()&&
        common::info->GetNumStoredMessages()==before,"SSR foreign-list ownership rejects before resource operations");
    require(record(wrong,foreign,other.list(),scene,lighting,&scene.pbr,&spatial,&good)==E_INVALIDARG&&!wrong.valid(),"SSR foreign canonical device cannot consume actual scene/history sources");
    auto target=std::make_unique<frozen_pbr::Target>();target->create(device);CloudCommandContext capture;
    require(SUCCEEDED(capture.create(device,queue))&&SUCCEEDED(capture.begin()),"SSR history source-admission list");SsrSceneHistory retry;
    for(unsigned kind=0;kind<5;++kind){auto* color=target->color.Get();auto* depth=target->depth.Get();auto sourceExtent=Extent{side,side};auto colorState=D3D12_RESOURCE_STATE_RENDER_TARGET;
        float exposure=1;if(kind==0)color=depth;else if(kind==1)sourceExtent.width=side-1;else if(kind==2)exposure=0;else if(kind==3)colorState=D3D12_RESOURCE_STATE_DEPTH_WRITE;else color=scene.native.resource(0);
        const auto prior=common::info->GetNumStoredMessages();require(retry.record(device,capture.list(),color,depth,colorState,D3D12_RESOURCE_STATE_DEPTH_WRITE,799,sourceExtent,exposure)==E_INVALIDARG&&!retry.valid()&&
            common::info->GetNumStoredMessages()==prior,"SSR history alias/shape/exposure/state/format source admission is atomic before allocation");}
    require(retry.record(device,other.list(),target->color.Get(),target->depth.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_DEPTH_WRITE,799,{side,side},1)==E_INVALIDARG&&!retry.valid(),"SSR history foreign list refuses before copies");
    require(retry.record(foreign,other.list(),target->color.Get(),target->depth.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_DEPTH_WRITE,799,{side,side},1)==E_INVALIDARG&&!retry.valid(),"SSR history foreign source device refuses before copies");
    target->clear(capture.list(),{{0,0,0,0}},false);require(SUCCEEDED(retry.record(device,capture.list(),target->color.Get(),target->depth.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_DEPTH_WRITE,799,{side,side},1))&&retry.valid(),"same history owner records corrected native source after failed admission");
    require(retry.record(device,capture.list(),target->color.Get(),target->depth.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_DEPTH_WRITE,799,{side,side},1)==E_UNEXPECTED,"immutable history refuses duplicate copy generation");
    require(SUCCEEDED(capture.submit())&&SUCCEEDED(capture.wait(30000)),"corrected history copy retires on actual owner list");
    std::cout<<"[PASS] Native SSR strict packet/history/frame/probe-policy/device/list/source/alias/format/state admission, corrected retry and immutable generations"<<std::endl;
}
}
int main(int argc,char** argv) {
    ssr_test::cpu();if(argc==2&&!std::strcmp(argv[1],"--cpu-only"))return 0;require(argc==1,"SSR suite accepts optional --cpu-only only");
    Com<ID3D12Debug> debug;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"native SSR actual debug layer");debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory;Com<IDXGIAdapter1> adapter;Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"native SSR DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i){DXGI_ADAPTER_DESC1 desc{};
        require(SUCCEEDED(adapter->GetDesc1(&desc)),"SSR actual adapter metadata");if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))){std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl;break;}adapter.Reset();}
    require(device!=nullptr,"native SSR hardware device required");Com<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"native SSR bounded unfiltered diagnostics");mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC desc{};Com<ID3D12CommandQueue> queue;require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"native SSR actual direct queue");
    mesh_spatial_test::diagnosticDevice=device.Get();mesh_spatial_test::diagnosticQueue=queue.Get();
    Com<IDXGIAdapter> warp;Com<ID3D12Device> foreign;require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"native SSR distinct foreign device");
    spatial_alpha_test::gl_oracle::Context context;ssr_test::Stock stock;
    const auto expectedPoisson=ssrDefaultPoisson();require(std::memcmp(expectedPoisson.data(),stock.observedPoisson.data(),sizeof(expectedPoisson))==0,"native default128 Poisson entries are byte-exact to actual linked unchanged GLSL uniform initialization");
    ssr_test::utility(stock,device.Get(),queue.Get());ssr_test::samplers(stock,device.Get(),queue.Get());ssr_test::terminal(stock,device.Get(),queue.Get());
    ssr_test::admission(stock,device.Get(),foreign.Get(),queue.Get());terrain_spatial_test::validateDebug();
    std::cout<<"[PASS] Native SSR suite: actualStockUtilityPairs="<<ssr_test::kernelPairs<<" unchangedFrozenTerminalPairs="<<ssr_test::terminalPairs
        <<" nativeHistoryGenerations="<<ssr_test::historyGenerations<<" hitPixels="<<ssr_test::kernelHits<<" missPixels="<<ssr_test::kernelMisses
        <<" GLsceneImageUploadsToNative=0 previousNativeFrameDomain=declared-owned-history ordinaryViewerTemporalParityClaim=0"<<std::endl;return 0;
}
