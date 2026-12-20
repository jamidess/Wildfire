// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Separate UV/derivative observer. Production shaders and renderer unchanged.
#define FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN 1
#include "firedodo_impostor_material_replay_test.cpp"
#undef FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN

namespace uv_replay
{
namespace material=material_replay;
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
using Image=material::Image;
static unsigned checks=0;
static void demand(bool value,const std::string& text) { vertex::require(value,text); }
static void status(HRESULT value,const char* text) { vertex::hr(value,text); }
static void check(bool value,const char* text) { ++checks; demand(value,text); }
static const char* diagnosticPS=R"(
cbuffer UVConstants:register(b0) {
    float4 drawData:packoffset(c9); uint4 textureSwizzle:packoffset(c13);
    float4 diagnostic:packoffset(c59);
};
Texture2D<float4> diffuseMap:register(t0); SamplerState diffuseSampler:register(s0);
struct VOut { float4 position:SV_Position; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
struct POut { float4 uvDdx:SV_Target0; float4 ddyLod:SV_Target1; float4 ownerAlpha:SV_Target2; };
float component(float4 value,uint lane) { if(lane==4)return 0; if(lane==5)return 1; return value[lane]; }
POut ps(VOut input) {
    float2 dx=ddx_fine(input.uv),dy=ddy_fine(input.uv);
    float2 tx=dx*diagnostic.yz,ty=dy*diagnostic.yz;
    float rho2=max(dot(tx,tx),dot(ty,ty));
    float lambda=.5*log2(max(rho2,1.1754943508222875e-38));
    float lod=clamp(lambda,0,diagnostic.w);
    float alpha=component(diffuseMap.Sample(diffuseSampler,input.uv),textureSwizzle.w);
    clip(alpha-drawData.z);
    POut output; output.uvDdx=float4(input.uv,dx); output.ddyLod=float4(dy,lambda,lod);
    output.ownerAlpha=float4(diagnostic.x,alpha,1,input.normal.z); return output;
}
)";
static const char* diagnosticFS=R"(
uniform sampler2D diffuseMap; uniform float minimum_alpha; uniform vec4 diagnostic;
in vec2 vary_texcoord0; in vec3 vary_normal;
layout(location=0) out vec4 uvDdx; layout(location=1) out vec4 ddyLod; layout(location=2) out vec4 ownerAlpha;
void main() {
    // Observe GL's derivative first, then express Y in the saved top-row convention.
    // Sampling still uses the original UV and the implicit hardware derivatives.
    vec2 dx=dFdxFine(vary_texcoord0),dy=-dFdyFine(vary_texcoord0);
    vec2 tx=dx*diagnostic.yz,ty=dy*diagnostic.yz;
    float rho2=max(dot(tx,tx),dot(ty,ty));
    float lambda=.5*log2(max(rho2,1.1754943508222875e-38));
    float lod=clamp(lambda,0,diagnostic.w);
    float alpha=texture(diffuseMap,vary_texcoord0).a; if(alpha<minimum_alpha)discard;
    uvDdx=vec4(vary_texcoord0,dx); ddyLod=vec4(dy,lambda,lod);
    ownerAlpha=vec4(diagnostic.x,alpha,1,vary_normal.z);
}
)";
static std::string geometry(bool snap)
{
    auto source=nativeImpostorAvatarRasterGeometryShader(); if(snap) return source;
    const std::string call="output.position=firedodoImpostorRasterPosition(output.position,packedViewport);";
    const auto at=source.find(call); demand(at!=std::string::npos&&source.find(call,at+call.size())==std::string::npos,"diagnostic no-snap variant changes one copied GS call only");
    source.replace(at,call.size(),"// Diagnostic only: original native XY retained; late depth conversion remains."); return source;
}
static std::vector<std::uint8_t> constants(const ImpostorVertexWitness& source,const ImpostorMaterialWitness& material)
{
    auto bytes=vertex::constants(source);
    for(std::size_t at=0;at<source.draws.size();++at) {
        const auto& image=material.textures[material.bindings[at].textureIndex]; const auto& mip=image.mips[0];
        const std::array<float,4> extra{{float(at+1),float(mip.width),float(mip.height),float(image.lastMip?*image.lastMip:image.mips.size()-1)}};
        static_assert((236+4)*sizeof(float)<=AvatarGraphicsPipeline::constantStride,"diagnostic tail stays in original unused CB allocation padding");
        std::memcpy(bytes.data()+at*AvatarGraphicsPipeline::constantStride+236*sizeof(float),extra.data(),sizeof(extra));
    }
    return bytes;
}
static Image runNative(raster::NativeRaster& native,const ImpostorVertexWitness& witness,const ImpostorMaterialWitness& material,
    const AvatarSnapshot& source,bool snap)
{
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic; config.emissive=false;
    AvatarGraphicsPipeline signature; status(signature.create(native.device.Get(),config,source,nullptr,DXGI_FORMAT_D24_UNORM_S8_UINT),"diagnostic reuses actual production source root signature");
    const auto vs=vertex::compile(nativeAvatarShader(),"vs","vs_5_0"),gs=vertex::compile(geometry(snap),"gs","gs_5_0"),ps=vertex::compile(diagnosticPS,"ps","ps_5_0");
    const D3D12_INPUT_ELEMENT_DESC input[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,offsetof(AvatarVertex,position),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,offsetof(AvatarVertex,normal),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,offsetof(AvatarVertex,uv),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"BLENDWEIGHT",0,DXGI_FORMAT_R32_FLOAT,0,offsetof(AvatarVertex,weight),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",1,DXGI_FORMAT_R32G32B32A32_FLOAT,0,offsetof(AvatarVertex,clothing),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
    std::vector<Microsoft::WRL::ComPtr<ID3D12PipelineState>> pipelines;
    for(const auto& original:source.states()) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state{}; state.pRootSignature=signature.root();
        state.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; state.GS={gs->GetBufferPointer(),gs->GetBufferSize()}; state.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        state.InputLayout={input,5}; state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
        state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; state.RasterizerState.DepthClipEnable=TRUE;
        state.RasterizerState.CullMode=!original.cullEnabled?D3D12_CULL_MODE_NONE:original.cullFace==GL_BACK?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
        state.RasterizerState.FrontCounterClockwise=original.frontFace==GL_CCW?TRUE:FALSE;
        state.NumRenderTargets=3; state.BlendState.IndependentBlendEnable=TRUE;
        for(unsigned plane=0;plane<3;++plane) { auto& blend=state.BlendState.RenderTarget[plane]; blend.BlendEnable=FALSE;
            blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE; blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
            blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD; blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL; state.RTVFormats[plane]=DXGI_FORMAT_R32G32B32A32_FLOAT; }
        state.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT; state.DepthStencilState.DepthEnable=original.depthTest;
        state.DepthStencilState.DepthWriteMask=original.depthTest&&original.depthWrite?D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
        state.DepthStencilState.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(original.depthFunction-GL_NEVER+1);
        Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline; status(native.device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline)),"separate diagnostic float MRT pipeline"); pipelines.push_back(std::move(pipeline));
    }
    AvatarResourceSet resources; status(resources.create(native.device.Get(),source),"original source geometry/material inputs");
    const auto data=constants(witness,material); auto cb=vertex::buffer(native.device.Get(),data.size(),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ); vertex::upload(cb.Get(),data.data(),data.size());
    const auto w=witness.extent.width,h=witness.extent.height; TerrainTargetSet targets; const std::array<float,4> clear{};
    status(targets.prepare(native.device.Get(),config,w,h,DXGI_FORMAT_D24_UNORM_S8_UINT,&clear),"independent all-float diagnostic targets and actual source D24");
    CloudCommandContext commands; status(commands.create(native.device.Get(),native.queue.Get()),"UV diagnostic command owner"); status(commands.begin(pipelines[0].Get()),"UV diagnostic begin"); auto* list=commands.list();
    status(targets.reserve(commands.fence(),commands.recordingValue()),"UV targets retain actual fence"); std::array<D3D12_CPU_DESCRIPTOR_HANDLE,3> rtvs{};
    for(unsigned plane=0;plane<3;++plane) { rtvs[plane]=targets.rtv(plane); list->ClearRenderTargetView(rtvs[plane],clear.data(),0,nullptr); }
    const auto dsv=targets.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr); list->OMSetRenderTargets(3,rtvs.data(),FALSE,&dsv);
    list->SetGraphicsRootSignature(signature.root()); demand(resources.recordUploads(list),"all original CPU indices, vertices and material mip uploads");
    ID3D12DescriptorHeap* heaps[]={resources.srvHeap(),resources.samplerHeap()}; list->SetDescriptorHeaps(2,heaps);
    const D3D12_VIEWPORT viewport{0,0,float(w),float(h),0,1}; const D3D12_RECT scissor{0,0,LONG(w),LONG(h)}; list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
    for(std::size_t at=0;at<source.draws().size();++at) { const auto& draw=source.draws()[at]; list->SetPipelineState(pipelines[at].Get());
        list->SetGraphicsRootConstantBufferView(AvatarGraphicsPipeline::constantRoot,cb->GetGPUVirtualAddress()+at*AvatarGraphicsPipeline::constantStride);
        list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::textureRoot,resources.srv(draw.textureIndex)); list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::samplerRoot,resources.sampler(draw.samplerIndex));
        list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0); }
    for(unsigned plane=0;plane<4;++plane) helpers::base::transition(list,targets.resource(plane),plane==3?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    helpers::Reads read; read.record(native.device.Get(),list,{{targets.resource(0),targets.resource(1),targets.resource(2)}},targets.depth(),w,h,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    const auto submitted=commands.submit(); if(FAILED(submitted)||FAILED(commands.wait(30000))) { std::cerr<<"FAIL: UV diagnostic native retirement uncertain; owners retained by process termination\n"<<std::flush; ExitProcess(2); }
    auto result=read.read(); material::finite(result); return result;
}

struct GLUV
{
    impostor_test::Oracle& stock; std::array<GLuint,3> programs{};
#define LOAD(type,name) type name=vertex::entry<type>(#name);
    LOAD(PFNGLFENCESYNCPROC,glFenceSync) LOAD(PFNGLCLIENTWAITSYNCPROC,glClientWaitSync) LOAD(PFNGLDELETESYNCPROC,glDeleteSync)
    LOAD(PFNGLDISABLEIPROC,glDisablei) LOAD(PFNGLCOLORMASKIPROC,glColorMaski)
    LOAD(PFNGLCLIPCONTROLPROC,glClipControl) LOAD(PFNGLDRAWBUFFERSPROC,glDrawBuffers)
#undef LOAD
    explicit GLUV(impostor_test::Oracle& owner):stock(owner)
    {
        for(unsigned kind=0;kind<3;++kind) {
            const bool body=kind!=0,cloth=kind==2; const auto current=stock.api.glCreateProgram(); programs[kind]=current;
            const std::string prefix="#version 450 core\n#define VERTEX_SHADER 1\n"+std::string(cloth?"#define AVATAR_CLOTH 1\n":"");
            if(body) stock.attach(current,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/avatar/avatarSkinV.glsl"));
            stock.attach(current,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile(body?"class1/deferred/avatarV.glsl":"class1/deferred/diffuseNoColorV.glsl"));
            stock.attach(current,GL_FRAGMENT_SHADER,std::string("#version 450 core\n#define FRAGMENT_SHADER 1\n")+diagnosticFS);
            stock.link(current,"unchanged stock GL vertex files with separate UV diagnostic fragment shader");
        }
    }
    ~GLUV() { stock.api.glUseProgram(0); for(auto current:programs) if(current) stock.api.glDeleteProgram(current); }
    Image run(const ImpostorVertexWitness& source,const ImpostorMaterialWitness& captured)
    {
        auto& api=stock.api; const unsigned w=source.extent.width,h=source.extent.height;
        GLuint framebuffer=0,depth=0; std::array<GLuint,3> colors{};
        api.glGenFramebuffers(1,&framebuffer); api.glBindFramebuffer(GL_FRAMEBUFFER,framebuffer); glGenTextures(3,colors.data());
        for(unsigned at=0;at<3;++at) { glBindTexture(GL_TEXTURE_2D,colors[at]); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,w,h,0,GL_RGBA,GL_FLOAT,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0+at,GL_TEXTURE_2D,colors[at],0); }
        glGenTextures(1,&depth); glBindTexture(GL_TEXTURE_2D,depth); glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH24_STENCIL8,w,h,0,GL_DEPTH_STENCIL,GL_UNSIGNED_INT_24_8,nullptr);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_TEXTURE_2D,depth,0);
        const GLenum outputs[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2}; glDrawBuffers(3,outputs);
        demand(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"complete UV3RGBA32F/D24 targets");
        glClipControl(GL_LOWER_LEFT,GL_NEGATIVE_ONE_TO_ONE); glDepthRange(0,1); glViewport(0,0,w,h);
        glDisable(GL_MULTISAMPLE); glDisable(GL_SCISSOR_TEST); glDisable(GL_RASTERIZER_DISCARD); glDisable(GL_POLYGON_OFFSET_FILL); glDisable(GL_COLOR_LOGIC_OP);
        for(unsigned plane=0;plane<4;++plane) { glColorMaski(plane,GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDisablei(GL_BLEND,plane); }
        glDisable(GL_DITHER); glDisable(GL_FRAMEBUFFER_SRGB); glDepthMask(GL_TRUE); glClearColor(0,0,0,0); glClearDepth(1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        std::vector<GLuint> textures(captured.textures.size()); glGenTextures(static_cast<GLsizei>(textures.size()),textures.data()); glPixelStorei(GL_UNPACK_ALIGNMENT,1);
        for(std::size_t at=0;at<textures.size();++at) { const auto& image=captured.textures[at]; glBindTexture(GL_TEXTURE_2D,textures[at]);
            const GLint format=image.format==SkyTextureFormat::SRGBA8?GL_SRGB8_ALPHA8:image.format==SkyTextureFormat::LinearRGBA32F?GL_RGBA32F:GL_RGBA8;
            for(std::size_t level=0;level<image.mips.size();++level) { const auto& mip=image.mips[level];
                glTexImage2D(GL_TEXTURE_2D,static_cast<GLint>(level),format,mip.width,mip.height,0,GL_RGBA,image.format==SkyTextureFormat::LinearRGBA32F?GL_FLOAT:GL_UNSIGNED_BYTE,mip.bytes.data()); }
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(image.mips.size()-1)); }
        std::array<GLuint,2> buffers{}; api.glGenBuffers(2,buffers.data()); api.glBindVertexArray(stock.vao);
        api.glBindBuffer(GL_ARRAY_BUFFER,buffers[0]); api.glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(source.vertices.size()*sizeof(AvatarVertex)),source.vertices.data(),GL_STATIC_DRAW);
        api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffers[1]); api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,static_cast<GLsizeiptr>(source.indices.size()*4),source.indices.data(),GL_STATIC_DRAW);
        for(std::size_t at=0;at<source.draws.size();++at) {
            const auto& draw=source.draws[at]; const auto& pose=source.matrices[at]; const auto& state=source.states[at];
            const auto kind=!draw.body?0u:!pose.cloth?1u:2u; const auto current=programs[kind]; stock.program=current; api.glUseProgram(current);
            const auto location=[&](const char* name) { return api.glGetUniformLocation(current,name); };
            stock.matrix(location(draw.body?"projection_matrix":"modelview_projection_matrix"),1,GL_FALSE,source.rawGLProjection[at].data());
            if(draw.body) { stock.vec4(location("matrixPalette[0]"),45,pose.palette[0].data());
                if(pose.cloth) { stock.vec4(location("gWindDir"),1,pose.wind.data()); stock.vec4(location("gSinWaveParams"),1,pose.sine.data()); stock.vec4(location("gGravity"),1,pose.gravity.data()); } }
            else { stock.matrix(location("texture_matrix0"),1,GL_TRUE,pose.textureMatrix.data()); std::array<float,9> normal{};
                for(unsigned row=0;row<3;++row) for(unsigned lane=0;lane<3;++lane) normal[row*3+lane]=pose.normalTransform[row*4+lane];
                api.glUniformMatrix3fv(location("normal_matrix"),1,GL_TRUE,normal.data()); }
            stock.f("minimum_alpha",state.minimumAlpha); api.glUniform1i(location("diffuseMap"),0); api.glActiveTexture(GL_TEXTURE0);
            const auto& binding=captured.bindings[at]; glBindTexture(GL_TEXTURE_2D,textures[binding.textureIndex]);
            const auto& sampler=captured.textures[captured.samplerTextureIndices[binding.samplerIndex]]; const auto& image=captured.textures[binding.textureIndex];
            const std::array<float,4> extra{{float(at+1),float(image.mips[0].width),float(image.mips[0].height),float(image.lastMip?*image.lastMip:image.mips.size()-1)}};
            stock.vec4(location("diagnostic"),1,extra.data());
            const auto wrap=[](SkyTextureWrap value) { return value==SkyTextureWrap::Repeat?GL_REPEAT:value==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE; };
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(sampler.u)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(sampler.v));
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,sampler.filter==SkyTextureFilter::Point?GL_NEAREST:sampler.filter==SkyTextureFilter::Linear?GL_LINEAR:sampler.filter==SkyTextureFilter::NearestMipLinear?GL_NEAREST_MIPMAP_LINEAR:GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,sampler.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR);
            const std::array<GLint,4> swizzle{{static_cast<GLint>(state.textureSwizzle[0]),static_cast<GLint>(state.textureSwizzle[1]),static_cast<GLint>(state.textureSwizzle[2]),static_cast<GLint>(state.textureSwizzle[3])}};
            glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,swizzle.data());
            const auto& observation=captured.observations[at]; if(observation.dither==2) glEnable(GL_DITHER); else glDisable(GL_DITHER);
            if(observation.framebufferSrgb==2) glEnable(GL_FRAMEBUFFER_SRGB); else glDisable(GL_FRAMEBUFFER_SRGB);
            if(state.depthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST); glDepthFunc(state.depthFunction); glDepthMask(state.depthWrite?GL_TRUE:GL_FALSE);
            if(state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE); glCullFace(state.cullFace); glFrontFace(state.frontFace);
            std::vector<GLuint> enabled; const auto field=[&](const char* name,unsigned count,std::size_t offset,bool required) {
                const auto value=stock.attribute(current,name); demand(value>=0||!required,std::string("stock diagnostic input: ")+name); if(value<0) return;
                stock.enable(value); stock.pointer(value,count,GL_FLOAT,GL_FALSE,sizeof(AvatarVertex),reinterpret_cast<const void*>(offset)); enabled.push_back(static_cast<GLuint>(value)); };
            field("position",3,offsetof(AvatarVertex,position),true); field("normal",3,offsetof(AvatarVertex,normal),true); field("texcoord0",2,offsetof(AvatarVertex,uv),true);
            field("weight",1,offsetof(AvatarVertex,weight),draw.body); field("clothing",4,offsetof(AvatarVertex,clothing),pose.cloth);
            glDrawElements(GL_TRIANGLES,static_cast<GLsizei>(draw.indexCount),GL_UNSIGNED_INT,reinterpret_cast<const void*>(std::size_t(draw.firstIndex)*4));
            for(auto value:enabled) stock.disable(value);
        }
        const auto fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0); demand(fence!=nullptr,"GL UV observer retirement fence");
        const auto retired=glClientWaitSync(fence,GL_SYNC_FLUSH_COMMANDS_BIT,30000000000ull);
        if(retired!=GL_ALREADY_SIGNALED&&retired!=GL_CONDITION_SATISFIED) { std::cerr<<"FAIL: GL UV retirement uncertain; owners retained by termination\n"<<std::flush; ExitProcess(2); }
        glDeleteSync(fence); Image result; result.width=w; result.height=h; result.depth.resize(std::size_t(w)*h); std::vector<float> bottom(std::size_t(w)*h*4); glPixelStorei(GL_PACK_ALIGNMENT,1);
        for(unsigned plane=0;plane<3;++plane) { result.colors[plane].resize(std::size_t(w)*h); glReadBuffer(GL_COLOR_ATTACHMENT0+plane); glReadPixels(0,0,w,h,GL_RGBA,GL_FLOAT,bottom.data());
            for(unsigned y=0;y<h;++y) std::memcpy(result.colors[plane].data()+std::size_t(y)*w,bottom.data()+std::size_t(h-1-y)*w*4,std::size_t(w)*4*sizeof(float)); }
        glReadPixels(0,0,w,h,GL_DEPTH_COMPONENT,GL_FLOAT,bottom.data()); for(unsigned y=0;y<h;++y) std::copy_n(bottom.data()+std::size_t(h-1-y)*w,w,result.depth.data()+std::size_t(y)*w);
        api.glBindVertexArray(stock.vao); api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0); api.glDeleteBuffers(2,buffers.data());
        glDeleteTextures(static_cast<GLsizei>(textures.size()),textures.data()); glDeleteTextures(3,colors.data()); glDeleteTextures(1,&depth);
        api.glBindFramebuffer(GL_FRAMEBUFFER,stock.fbo); api.glDeleteFramebuffers(1,&framebuffer); material::finite(result); return result;
    }
};

static json::object save(raster::Files& files,const std::string& stem,const Image& image)
{
    material::finite(image); json::array planes;
    const std::array<const char*,4> names{{"uv-ddx","ddy-lod","owner-alpha","depth"}};
    const std::array<const char*,4> channels{{"u,v,ddxFineU,ddxFineV","ddyFineTopU,ddyFineTopV,estimatedLambda,clampedEstimatedLOD","drawIndexPlusOne,sampledAlpha,covered,normalZ","actualD24Readback"}};
    for(unsigned at=0;at<4;++at) {
        const auto* first=at<3?reinterpret_cast<const std::uint8_t*>(image.colors[at].data()):reinterpret_cast<const std::uint8_t*>(image.depth.data());
        const auto size=image.depth.size()*sizeof(float)*(at<3?4:1); const std::vector<std::uint8_t> bytes(first,first+size);
        const auto name=stem+"-"+names[at]+".f32"; files.write(name,bytes.data(),bytes.size()); auto declared=material::proof(name,bytes);
        declared["components"]=at<3?4:1; declared["meaning"]=names[at]; declared["channels"]=channels[at]; planes.push_back(std::move(declared));
    }
    return {{"width",image.width},{"height",image.height},{"rows","top-first"},{"scalar","IEEE754-binary32-little-endian"},{"allPixelsSaved",true},
        {"colorStorage","three RGBA32F diagnostic MRTs"},{"depthStorage","actual D24 readback without requantization"},{"planes",std::move(planes)}};
}
static json::object compare(const Image& a,const Image& b)
{
    material::finite(a); material::finite(b); demand(a.width==b.width&&a.height==b.height,"all UV observer pixels retain original dimensions");
    std::array<std::uint64_t,12> different{}; std::array<double,12> maximum{};
    std::uint64_t coverage=0,owners=0,covered=0,depth=0; double depthMaximum=0;
    for(std::size_t at=0;at<a.depth.size();++at) {
        const bool ca=a.colors[2][at][2]!=0,cb=b.colors[2][at][2]!=0; coverage+=ca!=cb; covered+=ca||cb;
        owners+=vertex::bits(a.colors[2][at][0])!=vertex::bits(b.colors[2][at][0]);
        for(unsigned plane=0;plane<3;++plane) for(unsigned lane=0;lane<4;++lane) {
            const auto x=a.colors[plane][at][lane],y=b.colors[plane][at][lane]; const auto channel=plane*4+lane;
            different[channel]+=vertex::bits(x)!=vertex::bits(y); maximum[channel]=std::max(maximum[channel],double(std::abs(x-y)));
        }
        const auto error=std::abs(a.depth[at]-b.depth[at]); depth+=error>2.f/16777215.f; depthMaximum=std::max(depthMaximum,double(error));
    }
    json::array bits,errors; for(unsigned at=0;at<12;++at) { bits.push_back(different[at]); errors.push_back(maximum[at]); }
    return {{"pixels",a.depth.size()},{"allPixelsCompared",true},{"observationOnly",true},{"floatAcceptanceThreshold",nullptr},
        {"bitDifferentPixels",std::move(bits)},{"maxAbs",std::move(errors)},{"coverageFrom","owner-alpha.z!=0"},
        {"coverageMismatches",coverage},{"unionCoveredPixels",covered},{"drawOwnerMismatches",owners},
        {"depthMismatchPixels",depth},{"depthMaxSteps",depthMaximum*16777215.},{"depthBound",2.f/16777215.f},{"depthMismatchOperator",">"}};
}
static json::object pixel(const Image& image,unsigned x,unsigned y)
{
    material::finite(image); demand(x<image.width&&y<image.height,"requested original top-first pixel is in bounds"); const auto at=std::size_t(y)*image.width+x;
    json::array planes,bits;
    for(const auto& plane:image.colors) { json::array values,words; for(const auto value:plane[at]) { values.push_back(value); words.push_back(vertex::bits(value)); }
        planes.push_back(std::move(values)); bits.push_back(std::move(words)); }
    return {{"planes",std::move(planes)},{"bits",std::move(bits)},{"depth",image.depth[at]},{"depthBits",vertex::bits(image.depth[at])},
        {"covered",image.colors[2][at][2]!=0},{"drawIndexPlusOne",image.colors[2][at][0]}};
}
static unsigned coordinate(const wchar_t* text)
{
    demand(text&&*text,"nonempty unsigned pixel coordinate"); unsigned value=0;
    for(const wchar_t* at=text;*at;++at) { demand(*at>=L'0'&&*at<=L'9',"pixel coordinate accepts decimal digits only");
        value=value*10+unsigned(*at-L'0'); demand(value<512,"pixel coordinate stays in original512-square source"); }
    return value;
}
static void cpu()
{
    const auto source=material::fixture(); const auto original=vertex::constants(source.vertex),observed=constants(source.vertex,source.material);
    check(source.vertex.formatVersion==2&&source.vertex.nativeRasterPolicy==1,"UV observer requires owned source v2 raster policy");
    check(geometry(true)==nativeImpostorAvatarRasterGeometryShader(),"snap observer compiles exact separate production GS");
    const auto alternate=geometry(false); check(alternate!=geometry(true)&&alternate.find("output.position.z=z;")!=std::string::npos,"no-snap observer retains late original-GL-Z conversion");
    check(alternate.find("output.position=firedodoImpostorRasterPosition(output.position,packedViewport);")==std::string::npos,"no-snap observer omits only its copied XY call");
    check(original.size()==observed.size(),"observer uses same original CB allocation and stride");
    for(std::size_t at=0;at<source.vertex.draws.size();++at) {
        const auto offset=at*AvatarGraphicsPipeline::constantStride;
        check(std::memcmp(original.data()+offset,observed.data()+offset,236*sizeof(float))==0,"all production CB words0..235 remain unchanged");
        std::array<float,4> extra{}; std::memcpy(extra.data(),observed.data()+offset+236*sizeof(float),sizeof(extra));
        check(extra[0]==float(at+1)&&extra[1]==4&&extra[2]==4&&extra[3]==2,"diagnostic padding names original draw dimensions and complete mip bound");
    }
    check(coordinate(L"0")==0&&coordinate(L"511")==511,"known pixel coordinates retain exact original bounds");
    Image a; a.width=a.height=2; a.depth.resize(4,1); for(auto& plane:a.colors) plane.resize(4); auto b=a;
    b.colors[0][0][0]=vertex::scalar(1); b.colors[2][1]={{2,1,1,0}};
    const auto measured=compare(a,b); check(raster::integer(measured.at("bitDifferentPixels").as_array()[0])==1,"all-pixel metrics retain subnormal UV interventions without a tolerance");
    check(raster::integer(measured.at("coverageMismatches"))==1&&raster::integer(measured.at("drawOwnerMismatches"))==1,"owner and coverage interventions remain explicit");
    check(raster::integer(pixel(b,1,0).at("bits").as_array()[2].as_array()[0])==vertex::bits(2.f),"known-pixel words bind exact saved float planes");
    std::cout<<"PASS: UV observer CPU="<<checks<<" devices=0 GLContexts=0\n";
}
}

int wmain(int argc,wchar_t** argv)
{
    namespace test=uv_replay; namespace json=boost::json;
    try {
        if(argc==2&&std::wstring(argv[1])==L"--cpu-only") { test::cpu(); return 0; }
        test::demand(argc==11&&std::wstring(argv[1])==L"--vertex"&&std::wstring(argv[3])==L"--material"&&std::wstring(argv[5])==L"--pixel-x"&&
            std::wstring(argv[7])==L"--pixel-y"&&std::wstring(argv[9])==L"--output","usage: --cpu-only | --vertex <bin> --material <bin> --pixel-x <0..511> --pixel-y <0..511> --output <newdir>");
        const auto x=test::coordinate(argv[6]),y=test::coordinate(argv[8]);
        const auto vertexPath=std::filesystem::absolute(argv[2]),materialPath=std::filesystem::absolute(argv[4]),output=std::filesystem::absolute(argv[10]);
        const auto vertexBytes=vertex_replay::read(vertexPath,firedodo_native::ImpostorVertexWitness::maxFileBytes);
        const auto materialBytes=vertex_replay::read(materialPath,static_cast<std::size_t>(firedodo_native::ImpostorMaterialWitness::maxFileBytes));
        firedodo_native::ImpostorVertexWitness witness; firedodo_native::ImpostorMaterialWitness captured; std::string diagnostic;
        test::demand(firedodo_native::decodeImpostorVertexWitness(vertexBytes,witness,&diagnostic)&&vertex_replay::validInput(witness,diagnostic),"UV original vertex witness: "+diagnostic);
        test::demand(witness.formatVersion==2&&witness.nativeRasterPolicy==1,"UV observation requires actual frozen owned source GS policy1");
        test::demand(firedodo_native::decodeImpostorMaterialWitness(materialBytes,vertexBytes,captured,&diagnostic),"UV bound original material witness: "+diagnostic);
        firedodo_native::AvatarSnapshot source; test::demand(firedodo_native::rehydrateImpostorMaterialAvatar(captured,witness,source,&diagnostic),"UV original geometry/material binding: "+diagnostic);
        test::demand(witness.extent.width==512&&witness.extent.height==512,"UV diagnostic preserves all original512-square source pixels");
        raster_replay::Files files(output); vertex_replay::GLContext context; vertex_replay::GLReplay identity;
        const auto callback=vertex_replay::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback"); callback(impostor_raster_gpu_test::observeGL,nullptr);
        glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        impostor_test::Oracle stock; test::GLUV gl(stock); raster_replay::NativeRaster native(identity.luid);
        test::status(native.info->SetMessageCountLimit(100000),"retain every native diagnostic message"); impostor_raster_gpu_test::retainedDebug=native.info;
        const auto glImage=gl.run(witness,captured),snap=test::runNative(native,witness,captured,source,true),noSnap=test::runNative(native,witness,captured,source,false);
        const auto messages=impostor_raster_gpu_test::debugMessages(); json::array glErrors;
        for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR) break; glErrors.push_back(error); if(at==63) impostor_raster_gpu_test::glRetentionFailure=true; }
        const bool technical=messages.empty()&&impostor_raster_gpu_test::glCorrectnessIssues==0&&!impostor_raster_gpu_test::glRetentionFailure&&glErrors.empty();
        json::object shaderArtifacts;
        const std::array<std::pair<const char*,std::string>,5> shaderSources{{
            {"canonical-avatar.hlsl",firedodo_native::nativeAvatarShader()},{"production-source-gs.hlsl",test::geometry(true)},
            {"diagnostic-no-snap-gs.hlsl",test::geometry(false)},{"diagnostic-uv-ps.hlsl",test::diagnosticPS},
            {"diagnostic-uv-fs.glsl",std::string("#version 450 core\n#define FRAGMENT_SHADER 1\n")+test::diagnosticFS}}};
        for(const auto& entry:shaderSources) { const std::vector<std::uint8_t> bytes(entry.second.begin(),entry.second.end()); files.write(entry.first,bytes.data(),bytes.size()); shaderArtifacts[entry.first]=material_replay::proof(entry.first,bytes); }
        json::object stockFiles;
        for(const auto* name:{"class1/avatar/avatarSkinV.glsl","class1/deferred/avatarV.glsl","class1/deferred/diffuseNoColorV.glsl"}) {
            const auto bytes=vertex_replay::read(std::filesystem::path("indra/newview/app_settings/shaders")/name,1024u*1024u); stockFiles[name]=material_replay::proof(name,bytes); }
        bool known=true; json::array observations; for(const auto& observation:captured.observations) { known&=observation.dither!=0&&observation.framebufferSrgb!=0;
            observations.push_back(json::object{{"dither",observation.dither},{"framebufferSrgb",observation.framebufferSrgb}}); }
        const auto snapComparison=test::compare(glImage,snap),noSnapComparison=test::compare(glImage,noSnap),nativeComparison=test::compare(snap,noSnap);
        json::object report{{"schema","firedodo-impostor-uv-replay-v1"},{"diagnosticOnly",true},{"parityAccepted",false},{"noProductionAcceptance",true},
            {"technicalStatus",technical?"complete":"failed"},{"fullSourceOriginalFailureRetained",true},{"fullSourceParityStatus","not-accepted-diagnostic-observer-only"},{"fullSceneParityStatus","not-measured"},
            {"identity",json::object{{"avatar",witness.identity.avatar},{"resource",witness.identity.resource},{"generation",witness.identity.generation},{"backend",witness.identity.backend}}},
            {"snapshotIdentity",json::object{{"frame",witness.snapshotIdentity.frame},{"epoch",witness.snapshotIdentity.epoch},{"resource",witness.snapshotIdentity.resource},{"revision",witness.snapshotIdentity.revision}}},
            {"sourceFrame",witness.snapshotIdentity.frame},{"width",512},{"height",512},{"draws",source.draws().size()},{"vertices",source.vertices().size()},{"indices",source.indices().size()},
            {"textureCount",captured.textures.size()},{"samplerCount",captured.samplerTextureIndices.size()},{"materialProvenance",material_replay::textureProofs(captured)},
            {"inputVertex",material_replay::proof(vertexPath,vertexBytes)},{"inputMaterial",material_replay::proof(materialPath,materialBytes)},
            {"shaderArtifacts",std::move(shaderArtifacts)},{"stockGLVertexFiles",std::move(stockFiles)},
            {"nativeCanonicalVSUnchanged",true},{"nativeSnapActualProductionGS",true},{"nativeNoSnapOnlyCopiedXYCallOmitted",true},{"nativeNoSnapLateGLZConversionRetained",true},
            {"separateDiagnosticFragmentShaders",true},{"productionRendererChanged",false},{"originalViewerCompilerContext",false},{"primitiveIdentityMeasured",false},
            {"compilerContext","D3DCompile strict vs_5_0/gs_5_0/ps_5_0; GL450 core unchanged vertex files; custom diagnostic fragment liveness can change stage compiler decisions"},
            {"samePhysicalAdapterByLuid",true},{"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
            {"GLImageImports",0},{"renderedImageInputs",0},{"savedTFAsRenderInput",false},{"nativeRasterPolicy",witness.nativeRasterPolicy},{"nativeRasterViewport",witness.nativeRasterViewport},
            {"derivativeOrientation","common top-first: HLSL ddx_fine/ddy_fine; GLSL dFdxFine/-dFdyFine in observation only; original texture sampling unchanged"},
            {"estimatedLODIsHardwareMipWeight",false},{"estimatedLODFormula","0.5*log2(max(max(dot(ddx*extent,ddx*extent),dot(ddy*extent,ddy*extent)),FLT_MIN)); clamp[0,lastMip]"},
            {"lodLimitations","isotropic fine-derivative footprint estimate only; not hardware implicit coarse/fine selection, mip weights, sampler precision, anisotropy or compiler context equivalence"},
            {"diagnosticBlendDisabled",true},{"diagnosticColorWriteMasksAll",true},{"ownerLimitation","geometric depth winner with original alpha discard; blended color compositing ownership is not measured"},
            {"observedDrawStates",std::move(observations)},{"observedGLDitherSrgbKnownForEveryDraw",known},{"stateDependentParityClaim",false},
            {"unknownObservationPolicy","offline disabled baseline; state-dependent claim skipped; diagnostic RGBA32F targets do not observe RGBA8 dither quantization"},
            {"comparisons",json::object{{"glVsNativeSnap",snapComparison},{"glVsNativeNoSnap",noSnapComparison},{"nativeSnapVsNoSnap",nativeComparison}}},
            {"knownPixel",json::object{{"x",x},{"y",y},{"rows","top-first"},{"gl",test::pixel(glImage,x,y)},{"nativeSnap",test::pixel(snap,x,y)},{"nativeNoSnap",test::pixel(noSnap,x,y)}}},
            {"images",json::object{{"gl",test::save(files,"gl",glImage)},{"nativeSnap",test::save(files,"native-snap",snap)},{"nativeNoSnap",test::save(files,"native-no-snap",noSnap)}}},
            {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",impostor_raster_gpu_test::glMessages()},{"GLGetErrors",glErrors},
            {"GLCorrectnessIssues",impostor_raster_gpu_test::glCorrectnessIssues},{"GLDriverPerformanceObservations",impostor_raster_gpu_test::glDriverPerformance},
            {"GLNotifications",impostor_raster_gpu_test::glOtherNotifications},{"GLRetentionFailure",impostor_raster_gpu_test::glRetentionFailure}};
        const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true;
        std::cout<<"MEASURE UV glVsNativeSnap="<<json::serialize(snapComparison)<<"\nMEASURE UV glVsNativeNoSnap="<<json::serialize(noSnapComparison)<<'\n';
        test::demand(technical,"zero unfiltered D3D warnings/errors and zero GL correctness diagnostics required; numerical UV/LOD differences are observations");
        std::cout<<"PASS: UV observer complete; no parity acceptance; report="<<output.u8string()<<"/report.json\n"; impostor_raster_gpu_test::retainedDebug.Reset(); return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n';
        try { if(impostor_raster_gpu_test::retainedDebug) (void)impostor_raster_gpu_test::debugMessages(); } catch(...) {}
        impostor_raster_gpu_test::retainedDebug.Reset(); return 1; }
}
