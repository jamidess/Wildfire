// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Separate implicit-LOD/coarse-derivative observer. Production rendering unchanged.
#define FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN 1
#include "firedodo_impostor_material_replay_test.cpp"
#undef FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN

namespace implicit_lod_replay
{
namespace material=material_replay;
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
struct Image { unsigned width=0,height=0; std::array<std::vector<impostor_test::Pixel>,4> colors; std::vector<float> depth; };
static unsigned checks=0;
static void demand(bool value,const std::string& text) { vertex::require(value,text); }
static void status(HRESULT value,const char* text) { vertex::hr(value,text); }
static void check(bool value,const char* text) { ++checks; demand(value,text); }
static void finite(const Image& image)
{
    demand(image.width&&image.height&&image.width<=512&&image.height<=512,"bounded original implicit observer extent");
    const auto pixels=std::size_t(image.width)*image.height;
    for(const auto& plane:image.colors) { demand(plane.size()==pixels,"all original diagnostic pixels retained");
        for(const auto& pixel:plane) for(auto value:pixel) demand(std::isfinite(value),"every diagnostic float finite"); }
    demand(image.depth.size()==pixels,"all actual source depth pixels retained");
    for(auto value:image.depth) demand(std::isfinite(value)&&value>=0&&value<=1,"actual D24 finite range");
}
struct Reads {
    unsigned width=0,height=0; std::array<CloudReadback,4> colors; helpers::DepthRead depth;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,const std::array<ID3D12Resource*,4>& resources,ID3D12Resource* sourceDepth,unsigned w,unsigned h)
    {
        width=w; height=h;
        for(unsigned at=0;at<4;++at) { helpers::base::transition(list,resources[at],D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            status(colors[at].create(device,resources[at],w,h),"four-RT diagnostic color readback allocation"); status(colors[at].record(list,resources[at]),"four-RT diagnostic color readback copy"); }
        helpers::base::transition(list,sourceDepth,D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE); depth.record(device,list,sourceDepth,w,h);
    }
    Image read() const {
        Image out; out.width=width; out.height=height;
        for(unsigned at=0;at<4;++at) { std::vector<float> words; status(colors[at].copyRgba32f(words),"four-RT retired exact float readback");
            demand(words.size()==std::size_t(width)*height*4,"complete four-RT readback count"); out.colors[at].resize(std::size_t(width)*height); std::memcpy(out.colors[at].data(),words.data(),words.size()*sizeof(float)); }
        out.depth=depth.read(); finite(out); return out;
    }
};
static const char* implicitPS=R"(
cbuffer UVConstants:register(b0) {
    float4 drawData:packoffset(c9); uint4 textureSwizzle:packoffset(c13);
    float4 diagnostic:packoffset(c59);
};
Texture2D<float4> diffuseMap:register(t0); SamplerState diffuseSampler:register(s0);
struct VOut { float4 position:SV_Position; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
struct POut { float4 diffuse:SV_Target0; float4 uvQuery:SV_Target1; float4 coarse:SV_Target2; float4 ownerFine:SV_Target3; };
float component(float4 value,uint lane) { if(lane==4)return 0; if(lane==5)return 1; return value[lane]; }
POut ps(VOut input) {
    float2 dx=ddx_fine(input.uv),dy=ddy_fine(input.uv);
    float2 tx=dx*diagnostic.yz,ty=dy*diagnostic.yz;
    float rho2=max(dot(tx,tx),dot(ty,ty));
    float lambda=.5*log2(max(rho2,1.1754943508222875e-38));
    float4 tap=diffuseMap.Sample(diffuseSampler,input.uv);
    float2 queried=float2(diffuseMap.CalculateLevelOfDetail(diffuseSampler,input.uv),diffuseMap.CalculateLevelOfDetailUnclamped(diffuseSampler,input.uv));
    float4 coarse=float4(ddx_coarse(input.uv),ddy_coarse(input.uv));
    float4 color=float4(component(tap,textureSwizzle.x),component(tap,textureSwizzle.y),component(tap,textureSwizzle.z),component(tap,textureSwizzle.w));
    clip(color.a-drawData.z);
    POut output; output.diffuse=float4(color.rgb,0);
    output.uvQuery=float4(input.uv,queried); output.coarse=coarse;
    output.ownerFine=float4(diagnostic.x,1,input.normal.z,lambda); return output;
}
)";
static const char* implicitFS=R"(
uniform sampler2D diffuseMap; uniform float minimum_alpha; uniform vec4 diagnostic;
in vec2 vary_texcoord0; in vec3 vary_normal;
layout(location=0) out vec4 diffuse; layout(location=1) out vec4 uvQuery;
layout(location=2) out vec4 coarse; layout(location=3) out vec4 ownerFine;
void main() {
    // Observe GL's derivative first, then express Y in the saved top-row convention.
    // Sampling still uses the original UV and the implicit hardware derivatives.
    vec2 dx=dFdxFine(vary_texcoord0),dy=-dFdyFine(vary_texcoord0);
    vec2 tx=dx*diagnostic.yz,ty=dy*diagnostic.yz;
    float rho2=max(dot(tx,tx),dot(ty,ty));
    float lambda=.5*log2(max(rho2,1.1754943508222875e-38));
    vec4 color=texture(diffuseMap,vary_texcoord0);
    vec2 queried=textureQueryLod(diffuseMap,vary_texcoord0);
    vec4 rawCoarse=vec4(dFdxCoarse(vary_texcoord0),-dFdyCoarse(vary_texcoord0));
    if(color.a<minimum_alpha)discard;
    diffuse=vec4(color.rgb,0); uvQuery=vec4(vary_texcoord0,queried); coarse=rawCoarse;
    ownerFine=vec4(diagnostic.x,1,vary_normal.z,lambda);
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
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic; config.emissive=true;
    AvatarGraphicsPipeline signature; status(signature.create(native.device.Get(),config,source,nullptr,DXGI_FORMAT_D24_UNORM_S8_UINT),"diagnostic reuses actual production source root signature");
    const auto vs=vertex::compile(nativeAvatarShader(),"vs","vs_5_0"),gs=vertex::compile(geometry(snap),"gs","gs_5_0"),ps=vertex::compile(implicitPS,"ps","ps_5_0");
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
        state.NumRenderTargets=4; state.BlendState.IndependentBlendEnable=TRUE;
        for(unsigned plane=0;plane<4;++plane) { auto& blend=state.BlendState.RenderTarget[plane]; blend.BlendEnable=FALSE;
            blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE; blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
            blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD; blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL; state.RTVFormats[plane]=DXGI_FORMAT_R32G32B32A32_FLOAT; }
        const auto& indexed=original.blends[0]; auto& rgb=state.BlendState.RenderTarget[0]; rgb.BlendEnable=indexed.enabled;
        rgb.SrcBlend=AvatarGraphicsPipeline::blendFactor(indexed.sourceRgb,false); rgb.DestBlend=AvatarGraphicsPipeline::blendFactor(indexed.destinationRgb,false);
        rgb.SrcBlendAlpha=AvatarGraphicsPipeline::blendFactor(indexed.sourceAlpha,true); rgb.DestBlendAlpha=AvatarGraphicsPipeline::blendFactor(indexed.destinationAlpha,true);
        rgb.BlendOp=AvatarGraphicsPipeline::blendEquation(indexed.equationRgb); rgb.BlendOpAlpha=AvatarGraphicsPipeline::blendEquation(indexed.equationAlpha);
        if(rgb.BlendOp==D3D12_BLEND_OP_MIN||rgb.BlendOp==D3D12_BLEND_OP_MAX) rgb.SrcBlend=rgb.DestBlend=D3D12_BLEND_ONE;
        if(rgb.BlendOpAlpha==D3D12_BLEND_OP_MIN||rgb.BlendOpAlpha==D3D12_BLEND_OP_MAX) rgb.SrcBlendAlpha=rgb.DestBlendAlpha=D3D12_BLEND_ONE;
        rgb.RenderTargetWriteMask=original.colorWriteMasks[0];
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
    status(targets.reserve(commands.fence(),commands.recordingValue()),"UV targets retain actual fence"); std::array<D3D12_CPU_DESCRIPTOR_HANDLE,4> rtvs{};
    for(unsigned plane=0;plane<4;++plane) { rtvs[plane]=targets.rtv(plane); list->ClearRenderTargetView(rtvs[plane],clear.data(),0,nullptr); }
    const auto dsv=targets.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr); list->OMSetRenderTargets(4,rtvs.data(),FALSE,&dsv);
    list->SetGraphicsRootSignature(signature.root()); demand(resources.recordUploads(list),"all original CPU indices, vertices and material mip uploads");
    ID3D12DescriptorHeap* heaps[]={resources.srvHeap(),resources.samplerHeap()}; list->SetDescriptorHeaps(2,heaps);
    const D3D12_VIEWPORT viewport{0,0,float(w),float(h),0,1}; const D3D12_RECT scissor{0,0,LONG(w),LONG(h)}; list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
    for(std::size_t at=0;at<source.draws().size();++at) { const auto& draw=source.draws()[at]; list->SetPipelineState(pipelines[at].Get());
        const auto blend=avatarNativeBlendConstant(source.states()[at]); list->OMSetBlendFactor(blend.data());
        list->SetGraphicsRootConstantBufferView(AvatarGraphicsPipeline::constantRoot,cb->GetGPUVirtualAddress()+at*AvatarGraphicsPipeline::constantStride);
        list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::textureRoot,resources.srv(draw.textureIndex)); list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::samplerRoot,resources.sampler(draw.samplerIndex));
        list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0); }
    Reads read; read.record(native.device.Get(),list,{{targets.resource(0),targets.resource(1),targets.resource(2),targets.resource(3)}},targets.depth(),w,h);
    const auto submitted=commands.submit(); if(FAILED(submitted)||FAILED(commands.wait(30000))) { std::cerr<<"FAIL: UV diagnostic native retirement uncertain; owners retained by process termination\n"<<std::flush; ExitProcess(2); }
    auto result=read.read(); finite(result); return result;
}

struct GLImplicit
{
    impostor_test::Oracle& stock; std::array<GLuint,3> programs{};
#define LOAD(type,name) type name=vertex::entry<type>(#name);
    LOAD(PFNGLFENCESYNCPROC,glFenceSync) LOAD(PFNGLCLIENTWAITSYNCPROC,glClientWaitSync) LOAD(PFNGLDELETESYNCPROC,glDeleteSync)
    LOAD(PFNGLDISABLEIPROC,glDisablei) LOAD(PFNGLENABLEIPROC,glEnablei) LOAD(PFNGLCOLORMASKIPROC,glColorMaski)
    LOAD(PFNGLBLENDFUNCSEPARATEIPROC,glBlendFuncSeparatei) LOAD(PFNGLBLENDEQUATIONSEPARATEIPROC,glBlendEquationSeparatei) LOAD(PFNGLBLENDCOLORPROC,glBlendColor)
    LOAD(PFNGLCLIPCONTROLPROC,glClipControl) LOAD(PFNGLDRAWBUFFERSPROC,glDrawBuffers)
#undef LOAD
    explicit GLImplicit(impostor_test::Oracle& owner):stock(owner)
    {
        for(unsigned kind=0;kind<3;++kind) {
            const bool body=kind!=0,cloth=kind==2; const auto current=stock.api.glCreateProgram(); programs[kind]=current;
            const std::string prefix="#version 450 core\n#define VERTEX_SHADER 1\n"+std::string(cloth?"#define AVATAR_CLOTH 1\n":"");
            if(body) stock.attach(current,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/avatar/avatarSkinV.glsl"));
            stock.attach(current,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile(body?"class1/deferred/avatarV.glsl":"class1/deferred/diffuseNoColorV.glsl"));
            stock.attach(current,GL_FRAGMENT_SHADER,std::string("#version 450 core\n#define FRAGMENT_SHADER 1\n")+implicitFS);
            stock.link(current,"unchanged stock GL vertex files with separate UV diagnostic fragment shader");
        }
    }
    ~GLImplicit() { stock.api.glUseProgram(0); for(auto current:programs) if(current) stock.api.glDeleteProgram(current); }
    Image run(const ImpostorVertexWitness& source,const ImpostorMaterialWitness& captured)
    {
        auto& api=stock.api; const unsigned w=source.extent.width,h=source.extent.height;
        GLuint framebuffer=0,depth=0; std::array<GLuint,4> colors{};
        api.glGenFramebuffers(1,&framebuffer); api.glBindFramebuffer(GL_FRAMEBUFFER,framebuffer); glGenTextures(4,colors.data());
        for(unsigned at=0;at<4;++at) { glBindTexture(GL_TEXTURE_2D,colors[at]); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,w,h,0,GL_RGBA,GL_FLOAT,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0+at,GL_TEXTURE_2D,colors[at],0); }
        glGenTextures(1,&depth); glBindTexture(GL_TEXTURE_2D,depth); glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH24_STENCIL8,w,h,0,GL_DEPTH_STENCIL,GL_UNSIGNED_INT_24_8,nullptr);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_TEXTURE_2D,depth,0);
        const GLenum outputs[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2,GL_COLOR_ATTACHMENT3}; glDrawBuffers(4,outputs);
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
            const auto& indexed=state.blends[0]; if(indexed.enabled) glEnablei(GL_BLEND,0); else glDisablei(GL_BLEND,0);
            glBlendFuncSeparatei(0,indexed.sourceRgb,indexed.destinationRgb,indexed.sourceAlpha,indexed.destinationAlpha);
            glBlendEquationSeparatei(0,indexed.equationRgb,indexed.equationAlpha); glBlendColor(state.blendConstant[0],state.blendConstant[1],state.blendConstant[2],state.blendConstant[3]);
            const auto mask=state.colorWriteMasks[0]; glColorMaski(0,(mask&1)!=0,(mask&2)!=0,(mask&4)!=0,(mask&8)!=0);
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
        for(unsigned plane=0;plane<4;++plane) { result.colors[plane].resize(std::size_t(w)*h); glReadBuffer(GL_COLOR_ATTACHMENT0+plane); glReadPixels(0,0,w,h,GL_RGBA,GL_FLOAT,bottom.data());
            for(unsigned y=0;y<h;++y) std::memcpy(result.colors[plane].data()+std::size_t(y)*w,bottom.data()+std::size_t(h-1-y)*w*4,std::size_t(w)*4*sizeof(float)); }
        glReadPixels(0,0,w,h,GL_DEPTH_COMPONENT,GL_FLOAT,bottom.data()); for(unsigned y=0;y<h;++y) std::copy_n(bottom.data()+std::size_t(h-1-y)*w,w,result.depth.data()+std::size_t(y)*w);
        api.glBindVertexArray(stock.vao); api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0); api.glDeleteBuffers(2,buffers.data());
        glDeleteTextures(static_cast<GLsizei>(textures.size()),textures.data()); glDeleteTextures(4,colors.data()); glDeleteTextures(1,&depth);
        api.glBindFramebuffer(GL_FRAMEBUFFER,stock.fbo); api.glDeleteFramebuffers(1,&framebuffer); finite(result); return result;
    }
};

static json::object save(raster::Files& files,const std::string& stem,const Image& image)
{
    finite(image); json::array planes;
    const std::array<const char*,5> names{{"diffuse","uv-query","coarse","owner-fine","depth"}};
    const std::array<const char*,5> channels{{"canonical implicit RGB,alpha0; original RT0 blend and masks","u,v,queryFirst,querySecond",
        "ddxCoarseU,ddxCoarseV,ddyCoarseTopU,ddyCoarseTopV","drawIndexPlusOne,covered,normalZ,fineEstimatedLambda","actualD24Readback"}};
    for(unsigned at=0;at<5;++at) { const auto* first=at<4?reinterpret_cast<const std::uint8_t*>(image.colors[at].data()):reinterpret_cast<const std::uint8_t*>(image.depth.data());
        const auto count=image.depth.size()*sizeof(float)*(at<4?4:1); const std::vector<std::uint8_t> bytes(first,first+count); const auto name=stem+"-"+names[at]+".f32";
        files.write(name,bytes.data(),bytes.size()); auto proof=material::proof(name,bytes); proof["components"]=at<4?4:1; proof["meaning"]=names[at]; proof["channels"]=channels[at]; planes.push_back(std::move(proof)); }
    return {{"width",image.width},{"height",image.height},{"rows","top-first"},{"scalar","IEEE754-binary32-little-endian"},{"allPixelsSaved",true},
        {"colorStorage","four RGBA32F diagnostic MRTs"},{"depthStorage","actual D24 readback without requantization"},{"planes",std::move(planes)}};
}
static json::object compare(const Image& a,const Image& b)
{
    finite(a); finite(b); demand(a.width==b.width&&a.height==b.height,"all original implicit observer dimensions retained");
    std::array<std::uint64_t,16> different{}; std::array<double,16> maximum{}; std::uint64_t rgb=0,rgbBits=0,coverage=0,owners=0,depth=0; double depthMaximum=0,rgbMaximum=0;
    for(std::size_t at=0;at<a.depth.size();++at) { float rgbError=0; bool rgbDifferent=false;
        for(unsigned plane=0;plane<4;++plane) for(unsigned lane=0;lane<4;++lane) { const auto x=a.colors[plane][at][lane],y=b.colors[plane][at][lane]; const auto error=std::abs(x-y); const auto channel=plane*4+lane;
            different[channel]+=vertex::bits(x)!=vertex::bits(y); maximum[channel]=std::max(maximum[channel],double(error));
            if(plane==0&&lane<3) { rgbError=std::max(rgbError,error); rgbDifferent|=vertex::bits(x)!=vertex::bits(y); } }
        rgb+=rgbError>=.0041f; rgbBits+=rgbDifferent; rgbMaximum=std::max(rgbMaximum,double(rgbError)); coverage+=(a.colors[3][at][1]!=0)!=(b.colors[3][at][1]!=0);
        owners+=vertex::bits(a.colors[3][at][0])!=vertex::bits(b.colors[3][at][0]); const auto error=std::abs(a.depth[at]-b.depth[at]); depth+=error>2.f/16777215.f; depthMaximum=std::max(depthMaximum,double(error)); }
    json::array bitCounts,errors; for(unsigned at=0;at<16;++at) { bitCounts.push_back(different[at]); errors.push_back(maximum[at]); }
    return {{"pixels",a.depth.size()},{"allPixelsCompared",true},{"observationOnly",true},{"floatAcceptanceThreshold",nullptr},{"bitDifferentPixels",std::move(bitCounts)},{"maxAbs",std::move(errors)},
        {"rgbMismatchPixels",rgb},{"rgbBitDifferentPixels",rgbBits},{"rgbMaxAbs",rgbMaximum},{"rgbOriginalBound",.0041f},{"rgbMismatchOperator",">="},
        {"coverageMismatches",coverage},{"coverageFrom","owner-fine.y!=0"},{"drawOwnerMismatches",owners},{"depthMismatchPixels",depth},{"depthMaxSteps",depthMaximum*16777215.},{"depthBound",2.f/16777215.f},{"depthMismatchOperator",">"}};
}
static json::object baselineCompare(const material::Image& baseline,const Image& observed)
{
    material::finite(baseline); finite(observed); demand(baseline.width==observed.width&&baseline.height==observed.height,"fresh baseline and observer retain original extent");
    std::uint64_t mismatch=0,different=0,depth=0,coverage=0; double maximum=0,depthMaximum=0;
    for(std::size_t at=0;at<baseline.depth.size();++at) { float error=0; bool bits=false;
        for(unsigned lane=0;lane<3;++lane) { error=std::max(error,std::abs(baseline.colors[0][at][lane]-observed.colors[0][at][lane])); bits|=vertex::bits(baseline.colors[0][at][lane])!=vertex::bits(observed.colors[0][at][lane]); }
        mismatch+=error>=.0041f; different+=bits; maximum=std::max(maximum,double(error)); coverage+=(baseline.colors[2][at][3]!=0)!=(observed.colors[3][at][1]!=0);
        const auto delta=std::abs(baseline.depth[at]-observed.depth[at]); depth+=delta>2.f/16777215.f; depthMaximum=std::max(depthMaximum,double(delta)); }
    return {{"pixels",baseline.depth.size()},{"allPixelsCompared",true},{"observationOnly",true},{"rgbMismatchPixels",mismatch},{"rgbBitDifferentPixels",different},{"rgbMaxAbs",maximum},
        {"rgbOriginalBound",.0041f},{"rgbMismatchOperator",">="},{"coverageMismatches",coverage},{"coverageFrom","baseline normal.a!=0 versus observer owner-fine.y!=0"},
        {"depthMismatchPixels",depth},{"depthMaxSteps",depthMaximum*16777215.},{"depthBound",2.f/16777215.f},{"depthMismatchOperator",">"},{"compilerContextEquivalent",false}};
}
template<class T> static json::object pixel(const T& image,unsigned x,unsigned y)
{
    demand(x<image.width&&y<image.height,"original probe pixel in bounds"); const auto at=std::size_t(y)*image.width+x; json::array planes,words;
    for(const auto& plane:image.colors) { json::array values,bits; for(auto value:plane[at]) { values.push_back(value); bits.push_back(vertex::bits(value)); } planes.push_back(std::move(values)); words.push_back(std::move(bits)); }
    return {{"planes",std::move(planes)},{"bits",std::move(words)},{"depth",image.depth[at]},{"depthBits",vertex::bits(image.depth[at])}};
}
static json::array states(const ImpostorVertexWitness& witness)
{
    json::array out;
    for(std::size_t at=0;at<witness.states.size();++at) { const auto& state=witness.states[at]; const auto& blend=state.blends[0]; json::array constant,swizzle;
        for(auto value:state.blendConstant) constant.push_back(value); for(auto value:state.textureSwizzle) swizzle.push_back(value);
        out.push_back(json::object{{"drawIndex",at},{"depthTest",state.depthTest},{"depthWrite",state.depthWrite},{"depthFunction",state.depthFunction},{"rt0WriteMask",state.colorWriteMasks[0]},
            {"rt0Blend",json::object{{"enabled",blend.enabled},{"srcRGB",blend.sourceRgb},{"dstRGB",blend.destinationRgb},{"srcAlpha",blend.sourceAlpha},{"dstAlpha",blend.destinationAlpha},{"equationRGB",blend.equationRgb},{"equationAlpha",blend.equationAlpha}}},
            {"blendConstant",std::move(constant)},{"alphaCutoff",state.minimumAlpha},{"textureSwizzle",std::move(swizzle)}}); }
    return out;
}
static void cpu()
{
    const auto fixture=material::fixture(); const auto before=vertex::constants(fixture.vertex),after=constants(fixture.vertex,fixture.material);
    check(geometry(true)==nativeImpostorAvatarRasterGeometryShader(),"observer uses exact separately compiled original source GS");
    check(before.size()==after.size(),"diagnostic constants retain production allocation");
    for(std::size_t at=0;at<fixture.vertex.draws.size();++at) { const auto offset=at*AvatarGraphicsPipeline::constantStride;
        check(std::memcmp(before.data()+offset,after.data()+offset,236*sizeof(float))==0,"all original shader constant words unchanged before unused diagnostic padding"); }
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic; config.emissive=true;
    check(config.valid()&&config.targets()==4,"four float target configuration supported without renderer changes");
    for(unsigned at=0;at<4;++at) check(config.format(at)==DXGI_FORMAT_R32G32B32A32_FLOAT,"every observer target retains full float32");
    const auto exported=states(fixture.vertex); check(exported.size()==fixture.vertex.draws.size(),"every original draw state exported");
    check(raster::integer(exported[0].as_object().at("rt0WriteMask"))==fixture.vertex.states[0].colorWriteMasks[0],"RT0 mask exported from original state");
    Image a; a.width=a.height=2; a.depth.resize(4,1); for(auto& plane:a.colors) plane.resize(4); auto b=a; b.colors[1][0][2]=vertex::scalar(1);
    const auto tiny=compare(a,b); check(raster::integer(tiny.at("bitDifferentPixels").as_array()[6])==1&&raster::integer(tiny.at("rgbMismatchPixels"))==0,"query subnormal differences saved without invented acceptance bound");
    b.colors[0][0][0]=.0041f; b.colors[3][1]={{2,1,.1f,4}}; b.depth[2]=1-3.f/16777215.f; const auto changed=compare(a,b);
    check(raster::integer(changed.at("rgbMismatchPixels"))==1&&raster::integer(changed.at("depthMismatchPixels"))==1,"unchanged original >=RGB and >D24 comparison operators");
    check(raster::integer(changed.at("coverageMismatches"))==1&&raster::integer(changed.at("drawOwnerMismatches"))==1,"owner and coverage remain independent full-frame observations");
    material::Image baseline; baseline.width=baseline.height=2; baseline.depth=a.depth; for(auto& plane:baseline.colors) plane.resize(4);
    baseline.colors[2][0][3]=.34f; a.colors[3][0]={{1,1,0,0}}; const auto exact=baselineCompare(baseline,a);
    check(raster::integer(exact.at("coverageMismatches"))==0&&raster::integer(exact.at("rgbMismatchPixels"))==0,"fresh baseline coverage uses canonical normal alpha");
    a.colors[0][1][2]=.0041f; check(raster::integer(baselineCompare(baseline,a).at("rgbMismatchPixels"))==1,"same-API instrumentation drift retains original RGB threshold");
    check(raster::integer(pixel(b,0,0).at("bits").as_array()[1].as_array()[2])==1,"probe binds exact saved query float bits");
    std::cout<<"PASS: implicit LOD observer CPU="<<checks<<" devices=0 GLContexts=0\n";
}
}

int wmain(int argc,wchar_t** argv)
{
    namespace test=implicit_lod_replay; namespace json=boost::json;
    try {
        if(argc==2&&std::wstring(argv[1])==L"--cpu-only") { test::cpu(); return 0; }
        test::demand(argc==9&&std::wstring(argv[1])==L"--vertex"&&std::wstring(argv[3])==L"--material"&&std::wstring(argv[5])==L"--uv-report"&&std::wstring(argv[7])==L"--output",
            "usage: --cpu-only | --vertex <bin> --material <bin> --uv-report <completed-report> --output <newdir>");
        const auto vertexPath=std::filesystem::absolute(argv[2]),materialPath=std::filesystem::absolute(argv[4]),uvPath=std::filesystem::absolute(argv[6]),output=std::filesystem::absolute(argv[8]);
        const auto vertexBytes=vertex_replay::read(vertexPath,firedodo_native::ImpostorVertexWitness::maxFileBytes),materialBytes=vertex_replay::read(materialPath,static_cast<std::size_t>(firedodo_native::ImpostorMaterialWitness::maxFileBytes));
        const auto uvBytes=vertex_replay::read(uvPath,8u*1024u*1024u); const auto uv=json::parse(std::string(uvBytes.begin(),uvBytes.end())).as_object();
        test::demand(uv.at("schema")=="firedodo-impostor-uv-replay-v1"&&uv.at("technicalStatus")=="complete"&&uv.at("diagnosticOnly").as_bool()&&!uv.at("parityAccepted").as_bool(),"completed diagnostic UV probe provenance");
        for(const auto& item:{std::make_pair("inputVertex",&vertexBytes),std::make_pair("inputMaterial",&materialBytes)}) { const auto& proof=uv.at(item.first).as_object();
            raster_replay::boundBytes(proof,*item.second,64u*1024u*1024u); test::demand(std::string(proof.at("sha256").as_string())==material_replay::sha256(*item.second),"probe's exact original source SHA256"); }
        firedodo_native::ImpostorVertexWitness witness; firedodo_native::ImpostorMaterialWitness captured; std::string diagnostic;
        test::demand(firedodo_native::decodeImpostorVertexWitness(vertexBytes,witness,&diagnostic)&&vertex_replay::validInput(witness,diagnostic),"original vertex source: "+diagnostic);
        test::demand(witness.formatVersion==2&&witness.nativeRasterPolicy==1&&witness.extent.width==512&&witness.extent.height==512,"actual source v2 policy1 original512-square extent");
        test::demand(firedodo_native::decodeImpostorMaterialWitness(materialBytes,vertexBytes,captured,&diagnostic),"original bound material source: "+diagnostic);
        firedodo_native::AvatarSnapshot source; test::demand(firedodo_native::rehydrateImpostorMaterialAvatar(captured,witness,source,&diagnostic),"original source rehydration: "+diagnostic);
        const auto& id=uv.at("identity").as_object(); test::demand(raster_replay::integer(id.at("avatar"))==witness.identity.avatar&&raster_replay::integer(id.at("resource"))==witness.identity.resource&&
            raster_replay::integer(id.at("generation"))==witness.identity.generation&&raster_replay::integer(id.at("backend"))==witness.identity.backend&&raster_replay::integer(uv.at("sourceFrame"))==witness.snapshotIdentity.frame,"probe exact original identity/frame");
        const auto& known=uv.at("knownPixel").as_object(); test::demand(known.at("rows")=="top-first","probe coordinate convention");
        const auto x=static_cast<unsigned>(raster_replay::integer(known.at("x"),511)),y=static_cast<unsigned>(raster_replay::integer(known.at("y"),511));
        raster_replay::Files files(output); vertex_replay::GLContext context; vertex_replay::GLReplay identity;
        const auto callback=vertex_replay::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback"); callback(impostor_raster_gpu_test::observeGL,nullptr); glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        impostor_test::Oracle stock; material_replay::GLMaterial canonical(stock); test::GLImplicit gl(stock); raster_replay::NativeRaster native(identity.luid);
        test::status(native.info->SetMessageCountLimit(100000),"retain every native diagnostic message"); impostor_raster_gpu_test::retainedDebug=native.info;
        const auto glBaseline=canonical.run(witness,captured,true),nativeBaseline=material_replay::runNative(native,witness,source,true);
        const auto glImage=gl.run(witness,captured),nativeImage=test::runNative(native,witness,captured,source,true);
        const auto messages=impostor_raster_gpu_test::debugMessages(); json::array glErrors;
        for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR) break; glErrors.push_back(error); if(at==63) impostor_raster_gpu_test::glRetentionFailure=true; }
        const bool technical=messages.empty()&&impostor_raster_gpu_test::glCorrectnessIssues==0&&!impostor_raster_gpu_test::glRetentionFailure&&glErrors.empty();
        json::object shaders; const std::array<std::pair<const char*,std::string>,4> shaderSources{{{"canonical-avatar.hlsl",firedodo_native::nativeAvatarShader()},
            {"production-source-gs.hlsl",firedodo_native::nativeImpostorAvatarRasterGeometryShader()},{"implicit-lod-ps.hlsl",test::implicitPS},{"implicit-lod-fs.glsl",std::string("#version 450 core\n#define FRAGMENT_SHADER 1\n")+test::implicitFS}}};
        for(const auto& item:shaderSources) { const std::vector<std::uint8_t> bytes(item.second.begin(),item.second.end()); files.write(item.first,bytes.data(),bytes.size()); shaders[item.first]=material_replay::proof(item.first,bytes); }
        json::object stockFiles; for(const auto* name:{"class1/avatar/avatarSkinV.glsl","class1/deferred/avatarV.glsl","class1/deferred/diffuseNoColorV.glsl",
            "class1/deferred/globalF.glsl","class1/deferred/deferredUtil.glsl","class1/deferred/avatarF.glsl","class1/deferred/diffuseAlphaMaskNoColorF.glsl"}) {
            const auto bytes=vertex_replay::read(std::filesystem::path("indra/newview/app_settings/shaders")/name,1024u*1024u); stockFiles[name]=material_replay::proof(name,bytes); }
        const auto comparison=test::compare(glImage,nativeImage),glControl=test::baselineCompare(glBaseline,glImage),nativeControl=test::baselineCompare(nativeBaseline,nativeImage);
        bool knownState=true; json::array observations; for(const auto& item:captured.observations) { knownState&=item.dither!=0&&item.framebufferSrgb!=0; observations.push_back(json::object{{"dither",item.dither},{"framebufferSrgb",item.framebufferSrgb}}); }
        json::object report{{"schema","firedodo-impostor-implicit-lod-replay-v1"},{"diagnosticOnly",true},{"parityAccepted",false},{"noProductionAcceptance",true},{"technicalStatus",technical?"complete":"failed"},
            {"identity",uv.at("identity")},{"snapshotIdentity",json::object{{"frame",witness.snapshotIdentity.frame},{"epoch",witness.snapshotIdentity.epoch},{"resource",witness.snapshotIdentity.resource},{"revision",witness.snapshotIdentity.revision}}},
            {"sourceFrame",witness.snapshotIdentity.frame},{"width",512},{"height",512},{"draws",source.draws().size()},{"vertices",source.vertices().size()},{"indices",source.indices().size()},
            {"inputVertex",material_replay::proof(vertexPath,vertexBytes)},{"inputMaterial",material_replay::proof(materialPath,materialBytes)},{"inputUVReport",material_replay::proof(uvPath,uvBytes)},
            {"materialProvenance",material_replay::textureProofs(captured)},{"sourceDrawStates",test::states(witness)},{"observedDrawStates",std::move(observations)},{"observedGLDitherSrgbKnownForEveryDraw",knownState},
            {"shaderArtifacts",std::move(shaders)},{"stockGLShaderFiles",std::move(stockFiles)},{"nativeCanonicalVSUnchanged",true},{"nativeSnapActualProductionGS",true},{"nativeRasterPolicy",witness.nativeRasterPolicy},{"nativeRasterViewport",witness.nativeRasterViewport},
            {"comparison",comparison},{"baselineComparison",material_replay::compare(glBaseline,nativeBaseline)},{"sameAPIControls",json::object{{"glBaselineVsObserver",glControl},{"nativeBaselineVsObserver",nativeControl}}},
            {"knownPixel",json::object{{"x",x},{"y",y},{"rows","top-first"},{"gl",test::pixel(glImage,x,y)},{"native",test::pixel(nativeImage,x,y)},{"glBaseline",test::pixel(glBaseline,x,y)},{"nativeBaseline",test::pixel(nativeBaseline,x,y)}}},
            {"images",json::object{{"gl",test::save(files,"gl",glImage)},{"native",test::save(files,"native",nativeImage)}}},
            {"baselines",json::object{{"gl",material_replay::save(files,"gl-baseline",glBaseline)},{"native",material_replay::save(files,"native-baseline",nativeBaseline)}}},
            {"querySemantics",json::object{{"gl","first=textureQueryLod.x accessed mip level relative to base after clamps/filter; second=textureQueryLod.y lambda after bias before min/max LOD clamp"},
                {"native","first=CalculateLevelOfDetail clamped LOD; second=CalculateLevelOfDetailUnclamped without clamping"}}},
            {"fullSourceParityStatus","not-accepted-diagnostic-observer-only"},{"fullSceneParityStatus","not-measured"},{"separateDiagnosticFragmentShaders",true},{"productionRendererChanged",false},{"originalViewerCompilerContext",false},
            {"freshCanonicalBaselineBothAPIs",true},{"rt0OriginalBlendAndMasks",true},{"rt0CanonicalAlphaZero",true},{"diagnosticRT1To3BlendDisabled",true},{"diagnosticRT1To3WriteAll",true},{"normalVaryingKeptLive",true},
            {"originalTextureMipBytes",true},{"UVReportUsedOnlyForProbeMetadata",true},{"GLSceneColorDepthInputs",0},{"renderedImageInputs",0},{"estimatedLODIsHardwareMipWeight",false},{"queryPairSemanticsIdenticalByAssumption",false},
            {"samePhysicalAdapterByLuid",true},{"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
            {"derivativeOrientation","common top-first: native ddx/ddy; GL dFdx/-dFdy observation only; original implicit sampling unchanged"},
            {"primitiveIdentityMeasured",false},{"ownerLimitation","original alpha discard and geometric depth winner; diagnostic MRT ownership does not reconstruct blended contributors or prove common primitive identity"},
            {"limitations","instrumented fragment liveness and linking can change interpolation/compiler choices; compare fresh same-API canonical RGB before relating queries to prior residuals; query values are API observations, not independently measured mip blend weights"},
            {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",impostor_raster_gpu_test::glMessages()},{"GLGetErrors",glErrors},{"GLCorrectnessIssues",impostor_raster_gpu_test::glCorrectnessIssues},
            {"GLDriverPerformanceObservations",impostor_raster_gpu_test::glDriverPerformance},{"GLNotifications",impostor_raster_gpu_test::glOtherNotifications},{"GLRetentionFailure",impostor_raster_gpu_test::glRetentionFailure}};
        const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true;
        std::cout<<"MEASURE implicit="<<json::serialize(comparison)<<"\nMEASURE instrumentation GL="<<json::serialize(glControl)<<"\nMEASURE instrumentation native="<<json::serialize(nativeControl)<<'\n';
        test::demand(technical,"zero unfiltered D3D messages and GL correctness issues required; numerical diagnostic residuals retained");
        std::cout<<"PASS: implicit LOD observer complete; no parity acceptance; report="<<output.u8string()<<"/report.json\n"; impostor_raster_gpu_test::retainedDebug.Reset(); return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n'; try { if(impostor_raster_gpu_test::retainedDebug) (void)impostor_raster_gpu_test::debugMessages(); } catch(...) {}
        impostor_raster_gpu_test::retainedDebug.Reset(); return 1; }
}
