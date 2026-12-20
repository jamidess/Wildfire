// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Diagnostic outputs only: original VS modules, streams, sampler and matrices.
// Discard is disabled solely in these float-target taps. No image is an input
// to a native producer and no tap result participates in parity acceptance.
namespace impostor_mixed_main_alpha_tap
{
namespace base=impostor_test;namespace mask=mask_attachment_test;namespace source=impostor_simple_attachment_test;
namespace json=boost::json;namespace inputs=orientation_test;namespace vertex=vertex_replay;
using Pixels=std::array<base::Pixel,base::side*base::side>;
static Pixels gl(mask::StockPrograms& original,const mask::Draw& draw)
{
    auto& stock=original.stock;auto& api=stock.api;const auto saved=stock.program;
    const auto program=api.glCreateProgram();const auto prefix=stock.prefixSimple();
    stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/objects/indexedTextureV.glsl"));
    stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/deferred/diffuseV.glsl"));
    for(const char* file:{"class1/deferred/deferredUtil.glsl","class1/deferred/globalF.glsl"})
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(file));
    const std::string fragment=prefix+R"(
uniform sampler2D tex0;uniform float minimum_alpha;uniform int tapKeepOriginalVaryings;
flat in int vary_texture_index;in vec3 vary_normal,vary_position;in vec4 vertex_color;in vec2 vary_texcoord0;
out vec4 alphaTap;void mirrorClip(vec3 pos);
void main(){mirrorClip(vary_position);float sampled=texture(tex0,vary_texcoord0).a;
float product=sampled*vertex_color.a;alphaTap=vec4(sampled,vertex_color.a,product,product-minimum_alpha);
if(tapKeepOriginalVaryings!=0)alphaTap+=vec4(vary_normal+vary_position,float(vary_texture_index));}
)";
    stock.attach(program,GL_FRAGMENT_SHADER,fragment);stock.outputLocation(program,0,"alphaTap");stock.link(program,"diagnostic unchanged indexed VS alpha tap without discard");
    base::GlTargets target(stock,false,GL_RGBA32F);target.bind();glDrawBuffer(GL_COLOR_ATTACHMENT0);stock.program=program;api.glUseProgram(program);
    auto clip=draw.mesh.pose.modelViewProjection;for(unsigned lane=0;lane<4;++lane)clip[8+lane]=2*clip[8+lane]-draw.mesh.pose.modelViewProjection[12+lane];
    stock.matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,clip.data());
    stock.matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,draw.mesh.pose.modelView.data());
    stock.matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,draw.mesh.animation.data());std::array<float,9> normal{};
    for(unsigned row=0;row<3;++row)for(unsigned lane=0;lane<3;++lane)normal[row*3+lane]=draw.mesh.pose.normalTransform[row*4+lane];
    api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());stock.f("minimum_alpha",draw.cutoff);
    api.glUniform1i(api.glGetUniformLocation(program,"tapKeepOriginalVaryings"),0);const auto texture=original.image(draw.mesh.image,5);api.glUniform1i(api.glGetUniformLocation(program,"tex0"),5);
    std::array<GLuint,2> buffers{};api.glGenBuffers(2,buffers.data());api.glBindVertexArray(stock.vao);
    api.glBindBuffer(GL_ARRAY_BUFFER,buffers[0]);api.glBufferData(GL_ARRAY_BUFFER,sizeof(draw.mesh.vertices),draw.mesh.vertices.data(),GL_STATIC_DRAW);
    api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffers[1]);api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof(draw.mesh.indices),draw.mesh.indices.data(),GL_STATIC_DRAW);
    std::vector<GLuint> enabled;const auto field=[&](const char* name,unsigned count,GLenum type,bool normalized,std::size_t offset) {
        const auto at=stock.attribute(program,name);require(at>=0,"tap retains the original active vertex attributes");stock.enable(at);
        stock.pointer(at,count,type,normalized?GL_TRUE:GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offset));enabled.push_back(at);
    };
    field("position",3,GL_FLOAT,false,offsetof(GrassVertex,position));field("normal",3,GL_FLOAT,false,offsetof(GrassVertex,normal));
    field("texcoord0",2,GL_FLOAT,false,offsetof(GrassVertex,uv));field("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(GrassVertex,color));
    const auto selector=stock.attribute(program,"texture_index");require(selector>=0,"tap keeps original flat indexed selector");stock.disable(selector);original.integer(selector,0);
    glEnable(GL_DEPTH_TEST);glDepthFunc(draw.mesh.state.depthFunction);glDepthMask(GL_TRUE);glDisable(GL_BLEND);
    if(draw.mesh.state.cullEnabled)glEnable(GL_CULL_FACE);else glDisable(GL_CULL_FACE);glCullFace(draw.mesh.state.cullFace);glFrontFace(draw.mesh.state.frontFace);
    glDrawElements(GL_TRIANGLES,static_cast<GLsizei>(draw.mesh.indices.size()),GL_UNSIGNED_INT,nullptr);const auto result=target.read().planes[0];
    for(auto at:enabled)stock.disable(at);api.glDeleteBuffers(2,buffers.data());glDeleteTextures(1,&texture);api.glUseProgram(saved);stock.program=saved;api.glDeleteProgram(program);
    require(glGetError()==GL_NO_ERROR,"diagnostic float GL tap preserves complete original source ownership");return result;
}
static Pixels native(ID3D12Device* device,ID3D12CommandQueue* queue,const mask::Draw& draw)
{
    using Microsoft::WRL::ComPtr;TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=true;config.colorFormat=DXGI_FORMAT_R32G32B32A32_FLOAT;
    GrassGraphicsPipeline original;std::string diagnostic;require(SUCCEEDED(original.create(device,config,&diagnostic,TexturedMeshMode::AlphaMask)),"original native main root signature for tap");
    const std::string shader=std::string(legacyGrassShader(true))+R"(
float4 alphaTap(VSOut input):SV_Target0 {float sampled=diffuseMap.Sample(diffuseSampler,input.uv).a;
float product=sampled*input.color.a;float4 result=float4(sampled,input.color.a,product,product-alphaData.x);
if(alphaData.w!=0)result+=float4(input.normal,input.position.z);return result;}
)";
    const D3D_SHADER_MACRO defines[]={{"FIREDODO_MESH_SKINNING","1"},{nullptr,nullptr}};Com<ID3DBlob> vs,ps,error;
    const std::string vertexText=legacyGrassShader(true);
    for(unsigned stage=0;stage<2;++stage) {const auto& text=stage?shader:vertexText;require(SUCCEEDED(D3DCompile(text.data(),text.size(),"diagnostic-original-main-alpha-tap",defines,nullptr,
        stage?"alphaTap":"vs",stage?"ps_5_0":"vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,stage?ps.GetAddressOf():vs.GetAddressOf(),&error)),"tap compiles unchanged native vertex transforms and diagnostic-only float PS");
    }
    const D3D12_INPUT_ELEMENT_DESC layout[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(GrassVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};state.pRootSignature=original.root();state.VS={vs->GetBufferPointer(),vs->GetBufferSize()};state.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
    state.InputLayout={layout,5};state.SampleMask=UINT_MAX;state.SampleDesc.Count=1;state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;state.RasterizerState.CullMode=D3D12_CULL_MODE_BACK;state.RasterizerState.FrontCounterClockwise=TRUE;state.RasterizerState.DepthClipEnable=TRUE;
    state.NumRenderTargets=1;state.RTVFormats[0]=DXGI_FORMAT_R32G32B32A32_FLOAT;state.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    state.DSVFormat=DXGI_FORMAT_D32_FLOAT;state.DepthStencilState.DepthEnable=TRUE;state.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
    Com<ID3D12PipelineState> pso;require(SUCCEEDED(device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pso))),"diagnostic PSO retains original main cull/depth/vertex layout");
    const auto sourceDraw=draw.source();GrassSnapshot snapshot;require(snapshot.capture({901,1,88001,1},&sourceDraw,1)==GrassCheck::Ready,"tap owns original unchanged MASK mesh and texture");
    GrassResourceSet resources;require(SUCCEEDED(resources.create(device,snapshot)),"tap uses exact production upload and sampler owner");TerrainTargetSet targets;
    require(SUCCEEDED(targets.prepare(device,config,base::side,base::side)),"tap has independent float target and ordinary main D32");CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin(pso.Get()))&&SUCCEEDED(targets.reserve(commands.fence(),commands.recordingValue())),"tap bounded commands own targets until authoritative retirement");
    const auto clearBegin=base::accepted::info->GetNumStoredMessages();
    auto* list=commands.list();const auto rtv=targets.rtv(0),dsv=targets.dsv();const float clear[4]={};list->ClearRenderTargetView(rtv,clear,0,nullptr);list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
    list->OMSetRenderTargets(1,&rtv,FALSE,&dsv);list->SetGraphicsRootSignature(original.root());require(resources.recordUploads(list),"tap uploads all original bytes and binds original indexed streams");
    ID3D12DescriptorHeap* heaps[]={resources.srvHeap(),resources.samplerHeap()};list->SetDescriptorHeaps(2,heaps);
    D3D12_VIEWPORT viewport{0,0,float(base::side),float(base::side),0,1};D3D12_RECT scissor{0,0,base::side,base::side};list->RSSetViewports(1,&viewport);list->RSSetScissorRects(1,&scissor);
    std::array<float,GrassGraphicsPipeline::constantWords> constants{};std::copy(draw.mesh.pose.modelViewProjection.begin(),draw.mesh.pose.modelViewProjection.end(),constants.begin());
    std::copy(draw.mesh.pose.modelView.begin(),draw.mesh.pose.modelView.end(),constants.begin()+16);std::copy(draw.mesh.pose.normalTransform.begin(),draw.mesh.pose.normalTransform.end(),constants.begin()+32);
    std::copy_n(draw.mesh.animation.begin(),4,constants.begin()+44);std::copy_n(draw.mesh.animation.begin()+4,4,constants.begin()+48);constants[52]=draw.cutoff;
    const std::array<float,12> identity{{1,0,0,0,0,1,0,0,0,0,1,0}};auto skin=vertex::buffer(device,sizeof(identity),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);vertex::upload(skin.Get(),identity.data(),sizeof(identity));
    list->SetGraphicsRoot32BitConstants(0,GrassGraphicsPipeline::constantWords,constants.data(),0);list->SetGraphicsRootDescriptorTable(1,resources.srv(0));list->SetGraphicsRootDescriptorTable(2,resources.sampler(0));list->SetGraphicsRootShaderResourceView(3,skin->GetGPUVirtualAddress());
    const auto& gpu=resources.draws()[0];list->DrawIndexedInstanced(gpu.indexCount,1,gpu.firstIndex,0,0);base::transition(list,targets.resource(0),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    CloudReadback read;require(SUCCEEDED(read.create(device,targets.resource(0),base::side,base::side))&&SUCCEEDED(read.record(list,targets.resource(0)))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"diagnostic native float tap retires with no GL input");
    base::clearSpans.emplace_back(clearBegin,base::accepted::info->GetNumStoredMessages());
    Pixels result{};for(unsigned y=0;y<base::side;++y)for(unsigned x=0;x<base::side;++x)require(SUCCEEDED(read.copyRgbaPixel(x,y,result[y*base::side+x])),"all native float alpha tap pixels retained");return result;
}
static json::object observe(raster_replay::Files& files,mask::StockPrograms& programs,ID3D12Device* device,ID3D12CommandQueue* queue,const mask::Draw& draw)
{
    const auto glPixels=gl(programs,draw),nativePixels=native(device,queue,draw);json::array pixels;
    for(unsigned at:{160u,176u,194u}) {
        const auto array=[](const base::Pixel& p){return json::array{p[0],p[1],p[2],p[3]};};
        pixels.push_back(json::object{{"pixel",at},{"x",at%base::side},{"y",at/base::side},{"GL",array(glPixels[at])},{"native",array(nativePixels[at])}});
        std::cerr<<"MIXED_MAIN alphaTap pixel="<<at<<" GL="<<json::serialize(array(glPixels[at]))<<" native="<<json::serialize(array(nativePixels[at]))<<'\n';
    }
    return {{"schema","firedodo-impostor-main-alpha-tap-diagnostic-v1"},{"channels","sampledAlpha,interpolatedColorAlpha,product,product-cutoff"},
        {"GL",inputs::raw(files,"world-mask-alpha-tap-gl.f32",glPixels.data(),sizeof(glPixels))},
        {"native",inputs::raw(files,"world-mask-alpha-tap-native.f32",nativePixels.data(),sizeof(nativePixels))},
        {"pixels",pixels},{"cutoff",draw.cutoff},{"clipDisabledOnlyInTap",true},{"parityAcceptanceChanged",false},{"nativeImageInputs",0}};
}
}
