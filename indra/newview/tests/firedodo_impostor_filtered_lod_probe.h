// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace filtered_lod_probe
{
namespace matrix=filtered_sampling_test;
namespace shared=indexed_sampler_test;
namespace faces=face_textures_test;
namespace mask=mask_attachment_test;
namespace raster=raster_replay;
namespace vertex=vertex_replay;
namespace material=material_replay;
namespace base=impostor_test;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
using mask::require;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned side=16,pixels=side*side;
constexpr std::array<const char*,8> names{{"uv","fine","coarse","lod","implicit","fine-grad","coarse-grad","position"}};
using Plane=std::array<std::array<float,4>,pixels>;
struct Observation { std::array<Plane,8> planes{};std::array<float,pixels> depth{};json::array draws; };
inline std::vector<std::uint8_t> bytes(const std::string& value)
{ return {value.begin(),value.end()}; }
inline const char* glFragment()
{
    return R"GLSL(
uniform sampler2D diffuseMap;
uniform float probeTriangleBase;
in vec2 vary_texcoord0;
in vec3 vary_normal;
in vec4 vertex_color;
layout(location=0) out vec4 probeUV;
layout(location=1) out vec4 probeFine;
layout(location=2) out vec4 probeCoarse;
layout(location=3) out vec4 probeLOD;
layout(location=4) out vec4 probeImplicit;
layout(location=5) out vec4 probeFineGrad;
layout(location=6) out vec4 probeCoarseGrad;
layout(location=7) out vec4 probePosition;
void main() {
    vec2 q=vary_texcoord0;
    vec2 fx=dFdxFine(q),fy=dFdyFine(q),cx=dFdxCoarse(q),cy=dFdyCoarse(q);
    vec2 actualLOD=textureQueryLod(diffuseMap,q);
    vec4 implicitTap=texture(diffuseMap,q);
    vec4 fineTap=textureGrad(diffuseMap,q,fx,fy);
    vec4 coarseTap=textureGrad(diffuseMap,q,cx,cy);
    vec2 size=vec2(textureSize(diffuseMap,0));
    float rhoFine=max(length(fx*size),length(fy*size));
    float rhoCoarse=max(length(cx*size),length(cy*size));
    bool finiteAttributes=!any(isnan(vary_normal))&&!any(isinf(vary_normal))&&
        !any(isnan(vertex_color))&&!any(isinf(vertex_color));
    probeUV=vec4(q,probeTriangleBase+float(gl_PrimitiveID),finiteAttributes?1:0);
    // Stored rows and derivatives share the native top-first convention.
    // Actual GL Grad calls above retain their original lower-left Y sign.
    probeFine=vec4(fx,-fy);probeCoarse=vec4(cx,-cy);
    probeLOD=vec4(actualLOD,rhoFine,rhoCoarse);
    probeImplicit=implicitTap;probeFineGrad=fineTap;probeCoarseGrad=coarseTap;
    probePosition=vec4(gl_FragCoord.x,16-gl_FragCoord.y,gl_FragCoord.z,gl_FragCoord.w);
}
)GLSL";
}
inline const char* nativePixel()
{
    return R"HLSL(
struct ProbeOut {
    float4 uv:SV_Target0;float4 fine:SV_Target1;float4 coarse:SV_Target2;float4 lod:SV_Target3;
    float4 implicitTap:SV_Target4;float4 fineGrad:SV_Target5;float4 coarseGrad:SV_Target6;float4 position:SV_Target7;
};
ProbeOut probePS(VSOut input,uint primitive:SV_PrimitiveID) {
    float2 q=input.uv;
    float2 fx=ddx_fine(q),fy=ddy_fine(q),cx=ddx_coarse(q),cy=ddy_coarse(q);
    float clamped=diffuseMap.CalculateLevelOfDetail(diffuseSampler,q);
    float unclamped=diffuseMap.CalculateLevelOfDetailUnclamped(diffuseSampler,q);
    float4 implicitTap=diffuseMap.Sample(diffuseSampler,q);
    float4 fineTap=diffuseMap.SampleGrad(diffuseSampler,q,fx,fy);
    float4 coarseTap=diffuseMap.SampleGrad(diffuseSampler,q,cx,cy);
    uint width,height,levels;diffuseMap.GetDimensions(0,width,height,levels);
    float2 size=float2(width,height);
    ProbeOut output;
    output.uv=float4(q,alphaData.w+primitive,all(isfinite(input.normal))&&all(isfinite(input.color))?1:0);
    output.fine=float4(fx,fy);output.coarse=float4(cx,cy);
    output.lod=float4(clamped,unclamped,max(length(fx*size),length(fy*size)),max(length(cx*size),length(cy*size)));
    output.implicitTap=implicitTap;output.fineGrad=fineTap;output.coarseGrad=coarseTap;
    output.position=input.position;return output;
}
)HLSL";
}
inline void cpu()
{
    unsigned checks=0;
    auto selected=matrix::authored(false,3);
    require(selected.draws.size()==2&&selected.mode==1,"probe retains the two original opaque physical draws and source raster1");++checks;
    auto packet=faces::collect(selected);
    require(packet.simpleAttachment.draws().size()==2&&packet.simpleAttachment.vertices().size()==12&&
        packet.simpleAttachment.indices().size()==48,"actual source collector retains all original indexed mesh words");++checks;
    for(unsigned slot=0;slot<2;++slot) {
        require(!selected.draws[slot].masked&&selected.draws[slot].mesh.image.filter==SkyTextureFilter::NearestMipLinear&&
            selected.draws[slot].mesh.image.mips.size()==3,"LOD queries use only the defined mip-linear filter case");++checks;
        const auto frozen=matrix::authoredImage(3,slot);
        const auto& owned=packet.simpleAttachment.textures()[packet.simpleAttachment.draws()[slot].textureIndex];
        require(shared::textureEqual(frozen,owned),"probe source owns the unchanged original normalized texture and every mip");++checks;
        selected.draws[slot].mesh.image.mips[0].bytes[0]^=1;
        require(shared::textureEqual(frozen,owned),"probe source ownership survives caller material mutation");++checks;
    }
    std::cout<<"PASS filtered implicit LOD probe CPU "<<checks<<" checks devices=0 GLContexts=0\n";
}
inline json::object save(raster::Files& files,const std::string& stem,const Observation& value)
{
    json::array planes;
    for(unsigned at=0;at<names.size();++at)
        planes.push_back(json::object{{"name",names[at]},
            {"pixels",shared::common::raw(files,stem+"-"+names[at]+".f32",value.planes[at].data(),sizeof(value.planes[at]))}});
    return {{"planes",planes},{"depth",shared::common::raw(files,stem+"-depth.f32",value.depth.data(),sizeof(value.depth))},
        {"draws",value.draws}};
}
struct GLTargets
{
    base::Oracle& stock;GLuint fbo=0,depth=0;std::array<GLuint,8> colors{};
    explicit GLTargets(base::Oracle& value):stock(value)
    {
        auto& api=stock.api;api.glGenFramebuffers(1,&fbo);api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        glGenTextures(static_cast<GLsizei>(colors.size()),colors.data());
        std::array<GLenum,8> buffers{};
        for(unsigned at=0;at<colors.size();++at) {
            api.glActiveTexture(GL_TEXTURE0+15);glBindTexture(GL_TEXTURE_2D,colors[at]);
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0+at,GL_TEXTURE_2D,colors[at],0);
            buffers[at]=GL_COLOR_ATTACHMENT0+at;
        }
        glGenTextures(1,&depth);glBindTexture(GL_TEXTURE_2D,depth);
        glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH24_STENCIL8,side,side,0,GL_DEPTH_STENCIL,GL_UNSIGNED_INT_24_8,nullptr);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_TEXTURE_2D,depth,0);
        vertex::entry<PFNGLDRAWBUFFERSPROC>("glDrawBuffers")(8,buffers.data());
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"eight exact FP32 diagnostic MRTs and actual D24 are complete");
        glViewport(0,0,side,side);glDisable(GL_SCISSOR_TEST);glDisable(GL_BLEND);glDisable(GL_DITHER);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glDepthMask(GL_TRUE);glClearColor(0,0,0,0);glClearDepth(1);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT);
    }
    ~GLTargets(){stock.api.glBindFramebuffer(GL_FRAMEBUFFER,stock.fbo);stock.api.glDeleteFramebuffers(1,&fbo);glDeleteTextures(8,colors.data());glDeleteTextures(1,&depth);}
    Observation read()
    {
        Observation result;Plane bottom{};
        for(unsigned at=0;at<colors.size();++at) {
            glReadBuffer(GL_COLOR_ATTACHMENT0+at);glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,bottom.data());
            for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) result.planes[at][y*side+x]=bottom[(side-1-y)*side+x];
        }
        std::array<float,pixels> depthBottom{};glReadPixels(0,0,side,side,GL_DEPTH_COMPONENT,GL_FLOAT,depthBottom.data());
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) result.depth[y*side+x]=depthBottom[(side-1-y)*side+x];
        require(glGetError()==GL_NO_ERROR,"all eight actual GL diagnostic targets read without GL errors");return result;
    }
};
inline Observation glProbe(raster::Files& files,const mask::Case& selected,base::Oracle& stock,mask::StockPrograms& programs,
                            json::object& shaderArtifacts)
{
    auto prefix=stock.prefixSimple();prefix.replace(0,prefix.find('\n'),"#version 450 core");
    const auto first=prefix+alpha_ssr_test::sourceFile("class1/objects/nonindexedTextureV.glsl");
    const auto second=prefix+alpha_ssr_test::sourceFile("class1/deferred/diffuseV.glsl");
    const auto pixel=prefix+"#define FRAGMENT_SHADER 1\n"+glFragment();
    shaderArtifacts["GLVertexIndex"]=shared::common::raw(files,"probe-gl-index.vert",first.data(),first.size());
    shaderArtifacts["GLVertex"]=shared::common::raw(files,"probe-gl.vert",second.data(),second.size());
    shaderArtifacts["GLFragment"]=shared::common::raw(files,"probe-gl.frag",pixel.data(),pixel.size());
    auto& api=stock.api;const auto program=api.glCreateProgram();stock.attach(program,GL_VERTEX_SHADER,first);
    stock.attach(program,GL_VERTEX_SHADER,second);stock.attach(program,GL_FRAGMENT_SHADER,pixel);
    stock.link(program,"actual stock attachment vertex path with isolated full FP32 implicit LOD diagnostic outputs");
    api.glDeleteProgram(programs.programs[0]);programs.programs[0]=program;
    programs.separateSamplerObjects=true;programs.extendedAttachmentSampling=true;
    json::array draws;shared::Api samplerApi;
    programs.samplerObjectObserver=[&](const mask::StockPrograms::SamplerObjectObservation& value){
        auto record=matrix::samplerObservation(value);
        record["textureState"]=shared::textureState(samplerApi,value.texture);
        record["samplerState"]=shared::samplerState(samplerApi,value.sampler);
        draws.push_back(record);
    };
    GLTargets target(stock);
    for(unsigned slot=0;slot<selected.draws.size();++slot) {
        api.glUseProgram(program);stock.program=program;stock.f("probeTriangleBase",float(1+slot*8));
        programs.draw(selected.draws[slot],false);
    }
    auto result=target.read();result.draws=draws;programs.samplerObjectObserver={};
    require(draws.size()==2,"two actual linked GL draw/sampler observations retained");return result;
}
inline Com<ID3DBlob> compile(const std::string& source,const char* entry,const char* target)
{
    Com<ID3DBlob> result,error;
    const auto hr=D3DCompile(source.data(),source.size(),"filtered-lod-diagnostic",nullptr,nullptr,entry,target,
        D3DCOMPILE_ENABLE_STRICTNESS,0,&result,&error);
    if(FAILED(hr)) throw std::runtime_error(error?std::string(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()):"native diagnostic compilation failed");
    return result;
}
inline json::object nativeSampler(const D3D12_SAMPLER_DESC& value,const D3D12_SHADER_RESOURCE_VIEW_DESC& srv)
{
    return {{"filter",static_cast<unsigned>(value.Filter)},{"addressU",static_cast<unsigned>(value.AddressU)},
        {"addressV",static_cast<unsigned>(value.AddressV)},{"addressW",static_cast<unsigned>(value.AddressW)},
        {"mipLODBias",value.MipLODBias},{"minLOD",value.MinLOD},{"maxLOD",value.MaxLOD},
        {"maxAnisotropy",value.MaxAnisotropy},{"comparison",static_cast<unsigned>(value.ComparisonFunc)},
        {"borderColor",shared::array(value.BorderColor)},{"srvFormat",static_cast<unsigned>(srv.Format)},
        {"srvMostDetailedMip",srv.Texture2D.MostDetailedMip},{"srvMipLevels",srv.Texture2D.MipLevels}};
}
inline Observation nativeProbe(raster::Files& files,const mask::Case& selected,raster::NativeRaster& native,json::object& shaderArtifacts)
{
    const auto source=std::string("#define FIREDODO_OPAQUE_SIMPLE 1\n#define FIREDODO_MESH_SKINNING 1\n")+
        legacyGrassShader(false)+nativePixel();
    shaderArtifacts["nativeHLSL"]=shared::common::raw(files,"probe-native.hlsl",source.data(),source.size());
    auto vs=compile(source,"vs","vs_5_0"),ps=compile(source,"probePS","ps_5_0");
    const auto packet=faces::collect(selected);const auto& geometry=packet.simpleAttachment;
    ImpostorSimpleAttachmentPipeline owner;std::string diagnostic;
    material::status(owner.create(native.device.Get(),packet.simpleAttachmentStates,&diagnostic,true,false,0),
        diagnostic.empty()?"actual native simple source root signature":diagnostic.c_str());
    const auto vertexBytes=geometry.vertices().size()*sizeof(GrassVertex),indexBytes=geometry.indices().size()*sizeof(std::uint32_t);
    auto vertices=vertex::buffer(native.device.Get(),vertexBytes,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
    auto indices=vertex::buffer(native.device.Get(),indexBytes,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
    vertex::upload(vertices.Get(),geometry.vertices().data(),vertexBytes);vertex::upload(indices.Get(),geometry.indices().data(),indexBytes);
    auto dummy=vertex::buffer(native.device.Get(),64,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
    const std::array<float,16> zero{};vertex::upload(dummy.Get(),zero.data(),sizeof(zero));
    std::array<SkyTextureUpload,2> images;
    Com<ID3D12DescriptorHeap> srvs,samplers,rtvs,dsv;
    D3D12_DESCRIPTOR_HEAP_DESC heap{};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;heap.NumDescriptors=2;heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    material::status(native.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&srvs)),"native diagnostic SRV heap");
    heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;material::status(native.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&samplers)),"native diagnostic sampler heap");
    heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;heap.NumDescriptors=8;
    material::status(native.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&rtvs)),"eight native diagnostic RTVs");
    heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;heap.NumDescriptors=1;
    material::status(native.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&dsv)),"native diagnostic D24 DSV");
    const auto srvStep=native.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    const auto samplerStep=native.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
    const auto rtvStep=native.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    auto srv=srvs->GetCPUDescriptorHandleForHeapStart(),sampler=samplers->GetCPUDescriptorHandleForHeapStart();
    Observation result;
    for(unsigned slot=0;slot<2;++slot) {
        material::status(images[slot].create(native.device.Get(),selected.draws[slot].mesh.image),"actual native original full mip upload");
        auto desc=images[slot].sampler;desc.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
        native.device->CreateShaderResourceView(images[slot].texture.Get(),&images[slot].srv,srv);
        native.device->CreateSampler(&desc,sampler);
        auto record=nativeSampler(desc,images[slot].srv);record["physicalDraw"]=slot;record["primitiveBase"]=1+slot*8;
        result.draws.push_back(record);srv.ptr+=srvStep;sampler.ptr+=samplerStep;
    }
    const D3D12_INPUT_ELEMENT_DESC layout[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,offsetof(GrassVertex,position),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,offsetof(GrassVertex,normal),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,offsetof(GrassVertex,uv),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,offsetof(GrassVertex,color),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,offsetof(GrassVertex,weights),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};state.pRootSignature=owner.root();state.VS={vs->GetBufferPointer(),vs->GetBufferSize()};state.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
    state.InputLayout={layout,5};state.SampleMask=UINT_MAX;state.SampleDesc.Count=1;state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;state.RasterizerState.CullMode=D3D12_CULL_MODE_BACK;
    state.RasterizerState.FrontCounterClockwise=TRUE;state.RasterizerState.DepthClipEnable=TRUE;
    state.BlendState.IndependentBlendEnable=TRUE;state.NumRenderTargets=8;
    for(unsigned at=0;at<8;++at){state.RTVFormats[at]=DXGI_FORMAT_R32G32B32A32_FLOAT;state.BlendState.RenderTarget[at].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;}
    state.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT;state.DepthStencilState.DepthEnable=TRUE;
    state.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
    Com<ID3D12PipelineState> pipeline;material::status(native.device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline)),"eight FP32 exact source vertex diagnostic pipeline");
    D3D12_HEAP_PROPERTIES defaultHeap{};defaultHeap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC target{};target.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;target.Width=target.Height=side;
    target.DepthOrArraySize=target.MipLevels=1;target.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;target.SampleDesc.Count=1;target.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE clear{};clear.Format=target.Format;
    std::array<Com<ID3D12Resource>,8> colors,readbacks;std::array<D3D12_PLACED_SUBRESOURCE_FOOTPRINT,8> footprints{};
    std::array<UINT64,8> readbackBytes{};std::array<D3D12_CPU_DESCRIPTOR_HANDLE,8> colorHandles{};
    auto color=rtvs->GetCPUDescriptorHandleForHeapStart();
    for(unsigned at=0;at<8;++at) {
        material::status(native.device->CreateCommittedResource(&defaultHeap,D3D12_HEAP_FLAG_NONE,&target,D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&colors[at])),"native FP32 diagnostic target");
        colorHandles[at]=color;native.device->CreateRenderTargetView(colors[at].Get(),nullptr,color);color.ptr+=rtvStep;
        native.device->GetCopyableFootprints(&target,0,1,0,&footprints[at],nullptr,nullptr,&readbackBytes[at]);
        readbacks[at]=vertex::buffer(native.device.Get(),static_cast<std::size_t>(readbackBytes[at]),D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
    }
    auto depthDesc=target;depthDesc.Format=DXGI_FORMAT_R24G8_TYPELESS;depthDesc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_CLEAR_VALUE depthClear{};depthClear.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;depthClear.DepthStencil.Depth=1;
    Com<ID3D12Resource> depth;
    material::status(native.device->CreateCommittedResource(&defaultHeap,D3D12_HEAP_FLAG_NONE,&depthDesc,D3D12_RESOURCE_STATE_DEPTH_WRITE,&depthClear,IID_PPV_ARGS(&depth)),"actual native D24 diagnostic depth");
    D3D12_DEPTH_STENCIL_VIEW_DESC depthView{};depthView.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
    const auto depthHandle=dsv->GetCPUDescriptorHandleForHeapStart();native.device->CreateDepthStencilView(depth.Get(),&depthView,depthHandle);
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT depthFootprint{};UINT64 depthBytes=0;
    native.device->GetCopyableFootprints(&depthDesc,0,1,0,&depthFootprint,nullptr,nullptr,&depthBytes);
    auto depthRead=vertex::buffer(native.device.Get(),static_cast<std::size_t>(depthBytes),D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
    CloudCommandContext commands;material::status(commands.create(native.device.Get(),native.queue.Get()),"native LOD diagnostic command owner");
    material::status(commands.begin(pipeline.Get()),"native LOD diagnostic begin");auto* list=commands.list();
    for(unsigned at=0;at<8;++at)list->ClearRenderTargetView(colorHandles[at],clear.Color,0,nullptr);
    list->ClearDepthStencilView(depthHandle,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
    list->OMSetRenderTargets(8,colorHandles.data(),FALSE,&depthHandle);
    const D3D12_VIEWPORT viewport{0,0,float(side),float(side),0,1};const D3D12_RECT scissor{0,0,side,side};
    list->RSSetViewports(1,&viewport);list->RSSetScissorRects(1,&scissor);
    ID3D12DescriptorHeap* heaps[]={srvs.Get(),samplers.Get()};list->SetDescriptorHeaps(2,heaps);list->SetGraphicsRootSignature(owner.root());
    const D3D12_VERTEX_BUFFER_VIEW vertexView{vertices->GetGPUVirtualAddress(),static_cast<UINT>(vertexBytes),sizeof(GrassVertex)};
    const D3D12_INDEX_BUFFER_VIEW indexView{indices->GetGPUVirtualAddress(),static_cast<UINT>(indexBytes),DXGI_FORMAT_R32_UINT};
    list->IASetVertexBuffers(0,1,&vertexView);list->IASetIndexBuffer(&indexView);list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    for(const auto& image:images) require(image.record(list),"every original native image mip uploads before the diagnostic draw");
    for(unsigned slot=0;slot<geometry.draws().size();++slot) {
        const auto& draw=geometry.draws()[slot];const auto& pose=packet.simpleAttachmentView.matrices[slot];
        std::array<float,GrassGraphicsPipeline::constantWords> constants{};
        std::copy(pose.modelViewProjection.begin(),pose.modelViewProjection.end(),constants.begin());
        std::copy(pose.modelView.begin(),pose.modelView.end(),constants.begin()+16);
        std::copy(pose.normalTransform.begin(),pose.normalTransform.end(),constants.begin()+32);
        std::copy_n(draw.textureMatrix.begin(),4,constants.begin()+44);std::copy_n(draw.textureMatrix.begin()+4,4,constants.begin()+48);
        constants[55]=float(1+slot*8);
        list->SetGraphicsRoot32BitConstants(0,GrassGraphicsPipeline::constantWords,constants.data(),0);
        list->SetGraphicsRootShaderResourceView(3,dummy->GetGPUVirtualAddress());
        auto image=srvs->GetGPUDescriptorHandleForHeapStart();image.ptr+=draw.textureIndex*srvStep;
        auto samplerHandle=samplers->GetGPUDescriptorHandleForHeapStart();samplerHandle.ptr+=draw.textureIndex*samplerStep;
        list->SetGraphicsRootDescriptorTable(1,image);list->SetGraphicsRootDescriptorTable(2,samplerHandle);
        list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
    }
    for(unsigned at=0;at<8;++at) {
        raster::NativeRaster::transition(list,colors[at].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION sourceLocation{},destination{};sourceLocation.pResource=colors[at].Get();sourceLocation.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        destination.pResource=readbacks[at].Get();destination.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;destination.PlacedFootprint=footprints[at];
        list->CopyTextureRegion(&destination,0,0,0,&sourceLocation,nullptr);
    }
    raster::NativeRaster::transition(list,depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION sourceLocation{},destination{};sourceLocation.pResource=depth.Get();sourceLocation.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    destination.pResource=depthRead.Get();destination.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;destination.PlacedFootprint=depthFootprint;
    list->CopyTextureRegion(&destination,0,0,0,&sourceLocation,nullptr);
    if(FAILED(commands.submit())||FAILED(commands.wait(30000)))ExitProcess(2);
    const D3D12_RANGE empty{};
    for(unsigned at=0;at<8;++at) {
        void* mapped=nullptr;const D3D12_RANGE range{0,static_cast<SIZE_T>(readbackBytes[at])};
        material::status(readbacks[at]->Map(0,&range,&mapped),"map complete native FP32 LOD diagnostic target");
        for(unsigned y=0;y<side;++y)std::memcpy(result.planes[at].data()+y*side,static_cast<const std::uint8_t*>(mapped)+footprints[at].Offset+std::size_t(y)*footprints[at].Footprint.RowPitch,side*sizeof(std::array<float,4>));
        readbacks[at]->Unmap(0,&empty);
    }
    void* mapped=nullptr;const D3D12_RANGE range{0,static_cast<SIZE_T>(depthBytes)};
    material::status(depthRead->Map(0,&range,&mapped),"map actual native D24 diagnostic depth");
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){std::uint32_t word=0;
        std::memcpy(&word,static_cast<const std::uint8_t*>(mapped)+depthFootprint.Offset+std::size_t(y)*depthFootprint.Footprint.RowPitch+x*4,4);
        result.depth[y*side+x]=float(word&0xffffffu)/16777215.f;}
    depthRead->Unmap(0,&empty);return result;
}
inline std::vector<std::uint8_t> retain(raster::Files& files,const std::filesystem::path& source,const char* name,json::object& proofs,const char* field)
{
    const auto value=vertex::read(source,2u*1024u*1024u);files.write(name,value.data(),value.size());proofs[field]=material::proof(name,value);return value;
}
inline json::object consistency(const Observation& gl,const Observation& native,const std::vector<std::uint8_t>& referenceGL,
    const std::vector<std::uint8_t>& referenceNative,const std::vector<std::uint8_t>& referenceGeometry,
    const std::vector<std::uint8_t>& referenceGLDepth,const std::vector<std::uint8_t>& referenceNativeDepth)
{
    require(referenceGL.size()==sizeof(Plane)&&referenceNative.size()==sizeof(Plane)&&referenceGeometry.size()==sizeof(Plane)&&
        referenceGLDepth.size()==pixels*4&&referenceNativeDepth.size()==pixels*4,"complete original reference planes remain full16x16");
    Plane oldGL{},oldNative{},owners{};std::array<float,pixels> oldGLDepth{},oldNativeDepth{};
    std::memcpy(oldGL.data(),referenceGL.data(),referenceGL.size());std::memcpy(oldNative.data(),referenceNative.data(),referenceNative.size());
    std::memcpy(owners.data(),referenceGeometry.data(),referenceGeometry.size());std::memcpy(oldGLDepth.data(),referenceGLDepth.data(),referenceGLDepth.size());
    std::memcpy(oldNativeDepth.data(),referenceNativeDepth.data(),referenceNativeDepth.size());
    unsigned originalOwners=0,glMismatch=0,nativeMismatch=0,coverageMismatch=0,depthMismatch=0;float maxGL=0,maxNative=0;
    json::array witness;
    for(unsigned at=0;at<pixels;++at) {
        const auto& a=gl.planes[0][at];const auto& b=native.planes[0][at];
        if(a[3]!=b[3]||a[2]!=b[2])++coverageMismatch;
        for(unsigned channel=0;channel<8;++channel)for(unsigned lane=0;lane<4;++lane)
            require(std::isfinite(gl.planes[channel][at][lane])&&std::isfinite(native.planes[channel][at][lane]),"all raw diagnostic scalar lanes remain finite");
        if(owners[at][3]!=1)continue;
        ++originalOwners;bool wrongGL=false,wrongNative=false;
        if(a[3]!=1||b[3]!=1||a[2]!=owners[at][2]||b[2]!=owners[at][2])++coverageMismatch;
        for(unsigned lane=0;lane<3;++lane) {
            const auto quantize=[](float value){return std::round(std::clamp(value,0.f,1.f)*255.f)/255.f;};
            const auto glError=std::abs(quantize(gl.planes[4][at][lane])-oldGL[at][lane]);
            const auto nativeError=std::abs(quantize(native.planes[4][at][lane])-oldNative[at][lane]);
            maxGL=std::max(maxGL,glError);maxNative=std::max(maxNative,nativeError);
            wrongGL|=glError>=.0041f;wrongNative|=nativeError>=.0041f;
        }
        glMismatch+=wrongGL;nativeMismatch+=wrongNative;
        depthMismatch+=std::abs(gl.depth[at]-oldGLDepth[at])>2.f/16777215.f||
            std::abs(native.depth[at]-oldNativeDepth[at])>2.f/16777215.f;
        witness.push_back(at);
    }
    return {{"originalPhysicalWinnerPixels",originalOwners},{"causalWitnessPixels",witness},
        {"GLQuantizedDiffuseMismatchPixels",glMismatch},{"nativeQuantizedDiffuseMismatchPixels",nativeMismatch},
        {"GLQuantizedDiffuseMaxError",maxGL},{"nativeQuantizedDiffuseMaxError",maxNative},{"colorBound",.0041f},{"colorMismatchOperator",">="},
        {"coverageOwnerMismatchPixels",coverageMismatch},{"referenceDepthMismatchPixels",depthMismatch},
        {"depthBoundSteps",2},{"allDiagnosticPixelsSaved",pixels},{"causalSubsetIsSceneParityAcceptance",false}};
}
inline void gpu(const std::filesystem::path& output,const std::filesystem::path& reference)
{
    raster::Files files(output);files.complete=true;
    const auto artifacts=shared::sourceClosure(files,"indra/newview/tests/firedodo_native_impostor_filtered_lod_probe.cpp",
        "scripts/test_native_impostor_filtered_lod_probe.ps1");
    json::object prior;
    retain(files,reference/"report.json","reference-case-report.json",prior,"caseReport");
    const auto oldGL=retain(files,reference/"gl-nonindexed-diffuse.f32","reference-gl-diffuse.f32",prior,"GLDiffuse");
    const auto oldNative=retain(files,reference/"native-diffuse.f32","reference-native-diffuse.f32",prior,"nativeDiffuse");
    const auto oldGLDepth=retain(files,reference/"gl-nonindexed-depth.f32","reference-gl-depth.f32",prior,"GLDepth");
    const auto oldNativeDepth=retain(files,reference/"native-depth.f32","reference-native-depth.f32",prior,"nativeDepth");
    const auto oldGeometry=retain(files,reference/"gl-geometry.f32","reference-gl-geometry.f32",prior,"GLGeometry");
    retain(files,reference/"native-geometry.f32","reference-native-geometry.f32",prior,"nativeGeometry");
    prior["scope"]="full prior source files; only original physical winners establish causal sample agreement";
    const auto selected=matrix::authored(false,3);const auto inputs=faces::attachmentInputs(files,selected,true);
    json::array materials;for(unsigned slot=0;slot<2;++slot)materials.push_back(shared::snapshot(files,"slot"+std::to_string(slot)+"-material",selected.draws[slot].mesh.image));
    vertex::GLContext context;vertex::GLReplay identity;
    vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(helpers::observeGL,nullptr);glEnable(GL_DEBUG_OUTPUT);glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    base::Oracle stock;mask::StockPrograms programs(stock);raster::NativeRaster native(identity.luid);helpers::retainedDebug=native.info;
    material::status(native.info->SetMessageCountLimit(100000),"retain all native LOD diagnostic messages");
    json::object shaderArtifacts;
    const auto gl=glProbe(files,selected,stock,programs,shaderArtifacts),actual=nativeProbe(files,selected,native,shaderArtifacts);
    const auto glRecord=save(files,"gl",gl),nativeRecord=save(files,"native",actual);
    const auto measured=consistency(gl,actual,oldGL,oldNative,oldGeometry,oldGLDepth,oldNativeDepth);
    const auto messages=helpers::debugMessages();json::array errors;
    for(unsigned at=0;at<64;++at){const auto error=glGetError();if(error==GL_NO_ERROR)break;errors.push_back(error);if(at==63)helpers::glRetentionFailure=true;}
    const auto count=[&](const char* field){return raster::integer(measured.at(field));};
    const bool passed=count("originalPhysicalWinnerPixels")>0&&!count("GLQuantizedDiffuseMismatchPixels")&&!count("nativeQuantizedDiffuseMismatchPixels")&&
        !count("coverageOwnerMismatchPixels")&&!count("referenceDepthMismatchPixels")&&messages.empty()&&!helpers::glCorrectnessIssues&&!helpers::glRetentionFailure&&errors.empty();
    const json::object report{{"schema","firedodo-impostor-filtered-lod-probe-v1"},{"technicalStatus",passed?"pass":"fail"},
        {"width",side},{"height",side},{"channels",shared::array(names)},{"sourceArtifacts",artifacts},{"shaderArtifacts",shaderArtifacts},
        {"attachmentInputs",inputs},{"materials",materials},{"reference",prior},{"gl",glRecord},{"native",nativeRecord},{"consistency",measured},
        {"samePhysicalAdapterByLuid",true},{"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
        {"diagnosticOnly",true},{"attachmentsOnly",true},{"originalSceneAcceptanceGranted",false},{"allDiagnosticPixelsSaved",true},
        {"GLImageImports",0},{"renderedImageInputs",0},{"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",helpers::glMessages()},{"GLGetErrors",errors},
        {"GLCorrectnessIssues",helpers::glCorrectnessIssues},{"GLDriverPerformanceObservations",helpers::glDriverPerformance},
        {"GLNotifications",helpers::glOtherNotifications},{"GLRetentionFailure",helpers::glRetentionFailure},
        {"GLClassification","error/undefined/high/other-nonnotification-warning fail; low-or-medium performance observations retained"}};
    const auto text=json::serialize(report);files.write("report.json",text.data(),text.size());helpers::retainedDebug.Reset();
    require(passed,"LOD diagnostic retains the original physical winners and reproduces both original API samples before any causal inference");
    std::cout<<"PASS actual implicit LOD probe fullPixels=256 MRTsPerAPI=8 originalPhysicalWinners="<<count("originalPhysicalWinnerPixels")<<" GLImageImports=0\n";
}
}
