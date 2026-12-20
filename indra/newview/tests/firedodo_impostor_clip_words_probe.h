// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>

// Diagnostic only. Original indexed streams feed unchanged VS source through
// TF/SO before rasterization. No observed word is an input to either renderer.
namespace impostor_clip_words_probe
{
namespace mask=mask_attachment_test; namespace vertex=vertex_replay;
namespace inputs=orientation_test; namespace json=boost::json;
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr std::size_t invocations=24,glStride=17,nativeStride=13;
using GLWords=std::array<std::array<std::uint32_t,glStride>,invocations>;
using NativeWords=std::array<std::array<std::uint32_t,nativeStride>,invocations>;
static GLWords gl(mask::StockPrograms& programs,const mask::Draw& draw,std::string& text)
{
    auto& stock=programs.stock; vertex::GLApi api;
    GLint oldProgram=0,oldVAO=0,oldArray=0,oldTF=0,oldTFBuffer=0;
    glGetIntegerv(GL_CURRENT_PROGRAM,&oldProgram); glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&oldVAO);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&oldArray); glGetIntegerv(GL_TRANSFORM_FEEDBACK_BINDING,&oldTF);
    glGetIntegerv(GL_TRANSFORM_FEEDBACK_BUFFER_BINDING,&oldTFBuffer);
    GLboolean active=GL_FALSE; glGetBooleanv(GL_TRANSFORM_FEEDBACK_ACTIVE,&active);
    mask::require(!active,"clip probe cannot interrupt active transform feedback");
    const bool discarded=glIsEnabled(GL_RASTERIZER_DISCARD)!=0;
    const auto bindTF=vertex::entry<PFNGLBINDTRANSFORMFEEDBACKPROC>("glBindTransformFeedback");
    const auto deleteTF=vertex::entry<PFNGLDELETETRANSFORMFEEDBACKSPROC>("glDeleteTransformFeedbacks");
    GLuint program=0,vao=0,tf=0,query=0; std::array<GLuint,3> buffers{};
    struct Cleanup { std::function<void()> action; ~Cleanup(){action();} } cleanup{[&]() {
        if(!discarded) glDisable(GL_RASTERIZER_DISCARD); api.glUseProgram(oldProgram);
        api.glBindVertexArray(oldVAO); api.glBindBuffer(GL_ARRAY_BUFFER,oldArray);
        bindTF(GL_TRANSFORM_FEEDBACK,oldTF); api.glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,oldTFBuffer);
        if(query)api.glDeleteQueries(1,&query); if(tf)deleteTF(1,&tf);
        api.glDeleteBuffers(3,buffers.data()); if(vao)api.glDeleteVertexArrays(1,&vao); if(program)api.glDeleteProgram(program);
    }};
    program=api.glCreateProgram(); const auto prefix=stock.prefixSimple();
    const auto indexed=prefix+alpha_ssr_test::sourceFile("class1/objects/indexedTextureV.glsl");
    const auto diffuse=prefix+alpha_ssr_test::sourceFile("class1/deferred/diffuseV.glsl"); text=indexed+"\n// separate original VS module\n"+diffuse;
    stock.attach(program,GL_VERTEX_SHADER,indexed); stock.attach(program,GL_VERTEX_SHADER,diffuse);
    const char* names[]={"gl_Position","vertex_color","vary_texcoord0","vary_normal","vary_position","vary_texture_index"};
    api.glTransformFeedbackVaryings(program,6,names,GL_INTERLEAVED_ATTRIBS); stock.link(program,"original indexed VS transform feedback without fragment stage");
    const std::array<GLenum,6> types{{GL_FLOAT_VEC4,GL_FLOAT_VEC4,GL_FLOAT_VEC2,GL_FLOAT_VEC3,GL_FLOAT_VEC3,GL_INT}};
    for(GLuint at=0;at<6;++at) { char name[128]{};GLsizei length=0,size=0;GLenum type=0;
        api.glGetTransformFeedbackVarying(program,at,sizeof(name),&length,&size,&type,name);
        mask::require(length>0&&std::string(name)==names[at]&&size==1&&type==types[at],"exact complete TF output signature"); }
    api.glUseProgram(program); auto clip=draw.mesh.pose.modelViewProjection;
    for(unsigned lane=0;lane<4;++lane)clip[8+lane]=2*clip[8+lane]-draw.mesh.pose.modelViewProjection[12+lane];
    api.glUniformMatrix4fv(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,clip.data());
    api.glUniformMatrix4fv(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,draw.mesh.pose.modelView.data());
    api.glUniformMatrix4fv(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,draw.mesh.animation.data());
    std::array<float,9> normal{};for(unsigned row=0;row<3;++row)for(unsigned lane=0;lane<3;++lane)normal[row*3+lane]=draw.mesh.pose.normalTransform[row*4+lane];
    api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());
    api.glGenVertexArrays(1,&vao);api.glBindVertexArray(vao);api.glGenBuffers(3,buffers.data());
    api.glBindBuffer(GL_ARRAY_BUFFER,buffers[0]);api.glBufferData(GL_ARRAY_BUFFER,sizeof(draw.mesh.vertices),draw.mesh.vertices.data(),GL_STATIC_DRAW);
    api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffers[1]);api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof(draw.mesh.indices),draw.mesh.indices.data(),GL_STATIC_DRAW);
    const auto field=[&](const char* name,GLint count,GLenum type,bool normalized,std::size_t offset) {
        const auto at=api.glGetAttribLocation(program,name);mask::require(at>=0,"original TF vertex attribute remains live");
        api.glEnableVertexAttribArray(at);api.glVertexAttribPointer(at,count,type,normalized?GL_TRUE:GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offset)); };
    field("position",3,GL_FLOAT,false,offsetof(GrassVertex,position));field("normal",3,GL_FLOAT,false,offsetof(GrassVertex,normal));
    field("texcoord0",2,GL_FLOAT,false,offsetof(GrassVertex,uv));field("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(GrassVertex,color));
    const auto selector=api.glGetAttribLocation(program,"texture_index");mask::require(selector>=0,"original indexed selector remains live");
    api.glDisableVertexAttribArray(selector);programs.integer(selector,0);
    vertex::entry<PFNGLGENTRANSFORMFEEDBACKSPROC>("glGenTransformFeedbacks")(1,&tf);bindTF(GL_TRANSFORM_FEEDBACK,tf);
    GLWords output{};for(auto& row:output)row.fill(0x7fc00000u);
    api.glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,buffers[2]);api.glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,sizeof(output),output.data(),GL_STREAM_READ);
    api.glBindBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER,0,buffers[2],0,sizeof(output));api.glGenQueries(1,&query);
    glEnable(GL_RASTERIZER_DISCARD);api.glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,query);api.glBeginTransformFeedback(GL_TRIANGLES);
    glDrawElements(GL_TRIANGLES,static_cast<GLsizei>(invocations),GL_UNSIGNED_INT,nullptr);api.glEndTransformFeedback();api.glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);
    GLuint triangles=0;api.glGetQueryObjectuiv(query,GL_QUERY_RESULT,&triangles);mask::require(triangles==invocations/3,"TF retains all indexed primitive vertices");
    api.glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER,0,sizeof(output),output.data());mask::require(glGetError()==GL_NO_ERROR,"TF has no GL errors");return output;
}
static NativeWords native(ID3D12Device* device,ID3D12CommandQueue* queue,const mask::Draw& draw,
    std::string& shader,Com<ID3DBlob>& vs,std::array<float,GrassGraphicsPipeline::constantWords>& constants)
{
    shader=legacyGrassShader(true);Com<ID3DBlob> error,serialized;
    const D3D_SHADER_MACRO defines[]={{"FIREDODO_MESH_SKINNING","1"},{nullptr,nullptr}};
    vertex::hr(D3DCompile(shader.data(),shader.size(),"native-textured-mesh",defines,nullptr,"vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vs,&error),"unchanged original native VS compile for SO");
    D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0}};
    D3D12_ROOT_PARAMETER roots[4]{};roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;roots[0].Constants={0,0,GrassGraphicsPipeline::constantWords};roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
    for(unsigned at=1;at<3;++at){roots[at].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;roots[at].DescriptorTable={1,&ranges[at-1]};roots[at].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;}
    roots[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;roots[3].Descriptor={1,0};roots[3].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
    const D3D12_ROOT_SIGNATURE_DESC description{4,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT|D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT};
    vertex::hr(D3D12SerializeRootSignature(&description,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error),"equivalent Grass root plus ALLOW_STREAM_OUTPUT");Com<ID3D12RootSignature> root;
    vertex::hr(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root)),"SO root owner");
    const D3D12_INPUT_ELEMENT_DESC layout[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(GrassVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
    const D3D12_SO_DECLARATION_ENTRY declarations[]={{0,"SV_Position",0,0,4,0},{0,"COLOR",0,0,4,0},{0,"TEXCOORD",0,0,2,0},{0,"NORMAL",0,0,3,0}};
    const UINT stride=nativeStride*4;D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};state.pRootSignature=root.Get();state.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
    state.InputLayout={layout,5};state.StreamOutput={declarations,4,&stride,1,D3D12_SO_NO_RASTERIZED_STREAM};state.SampleMask=UINT_MAX;state.SampleDesc.Count=1;state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;state.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;state.RasterizerState.DepthClipEnable=TRUE;
    for(auto& blend:state.BlendState.RenderTarget){blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.LogicOp=D3D12_LOGIC_OP_NOOP;blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;}
    state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;state.DepthStencilState.FrontFace={D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_COMPARISON_FUNC_ALWAYS};state.DepthStencilState.BackFace=state.DepthStencilState.FrontFace;
    Com<ID3D12PipelineState> pso;vertex::hr(device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pso)),"original VS stream output with no rasterized stream");
    const auto source=draw.source();GrassSnapshot snapshot;mask::require(snapshot.capture({901,1,88041,1},&source,1)==GrassCheck::Ready,"SO owns original mesh bytes");GrassResourceSet resources;
    vertex::hr(resources.create(device,snapshot),"original Grass resources and sampler ownership");
    std::copy(draw.mesh.pose.modelViewProjection.begin(),draw.mesh.pose.modelViewProjection.end(),constants.begin());std::copy(draw.mesh.pose.modelView.begin(),draw.mesh.pose.modelView.end(),constants.begin()+16);
    std::copy(draw.mesh.pose.normalTransform.begin(),draw.mesh.pose.normalTransform.end(),constants.begin()+32);std::copy_n(draw.mesh.animation.begin(),8,constants.begin()+44);constants[52]=draw.cutoff;
    const std::array<float,12> identity{{1,0,0,0,0,1,0,0,0,0,1,0}};auto skin=vertex::buffer(device,sizeof(identity),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);vertex::upload(skin.Get(),identity.data(),sizeof(identity));
    constexpr std::size_t bytes=sizeof(NativeWords),counter=(bytes+7u)&~std::size_t(7u),total=counter+8;std::array<std::uint8_t,total> initial{};
    for(std::size_t at=0;at<bytes;at+=4){const std::uint32_t sentinel=0x7fc00000u;std::memcpy(initial.data()+at,&sentinel,4);}
    auto upload=vertex::buffer(device,total,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);vertex::upload(upload.Get(),initial.data(),total);
    auto output=vertex::buffer(device,total,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COMMON),read=vertex::buffer(device,total,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
    CloudCommandContext commands;vertex::hr(commands.create(device,queue),"SO command lifetime");vertex::hr(commands.begin(pso.Get()),"SO begin");auto* list=commands.list();
    const auto transition=[&](D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after){D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={output.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};list->ResourceBarrier(1,&barrier);};
    transition(D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);list->CopyResource(output.Get(),upload.Get());
    transition(D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_STREAM_OUT);list->SetGraphicsRootSignature(root.Get());mask::require(resources.recordUploads(list),"original indexed SO input streams");
    ID3D12DescriptorHeap* heaps[]={resources.srvHeap(),resources.samplerHeap()};list->SetDescriptorHeaps(2,heaps);list->SetGraphicsRoot32BitConstants(0,GrassGraphicsPipeline::constantWords,constants.data(),0);
    list->SetGraphicsRootDescriptorTable(1,resources.srv(0));list->SetGraphicsRootDescriptorTable(2,resources.sampler(0));list->SetGraphicsRootShaderResourceView(3,skin->GetGPUVirtualAddress());
    const D3D12_STREAM_OUTPUT_BUFFER_VIEW so{output->GetGPUVirtualAddress(),bytes,output->GetGPUVirtualAddress()+counter};list->SOSetTargets(0,1,&so);
    const auto& gpu=resources.draws()[0];list->DrawIndexedInstanced(gpu.indexCount,1,gpu.firstIndex,0,0);list->SOSetTargets(0,0,nullptr);transition(D3D12_RESOURCE_STATE_STREAM_OUT,D3D12_RESOURCE_STATE_COPY_SOURCE);list->CopyResource(read.Get(),output.Get());
    if(FAILED(commands.submit())||FAILED(commands.wait(30000))){std::cerr<<"FAIL: diagnostic SO retirement uncertain\n"<<std::flush;ExitProcess(2);}
    void* mapped=nullptr;const D3D12_RANGE readable{0,total};vertex::hr(read->Map(0,&readable,&mapped),"SO readback");NativeWords result{};std::uint64_t filled=0;
    std::memcpy(result.data(),mapped,bytes);std::memcpy(&filled,static_cast<const std::uint8_t*>(mapped)+counter,8);const D3D12_RANGE empty{};read->Unmap(0,&empty);
    mask::require(filled==bytes,"SO retains all24 indexed vertex invocations exactly");return result;
}
static json::object observe(raster_replay::Files& files,mask::StockPrograms& programs,ID3D12Device* device,ID3D12CommandQueue* queue,const mask::Draw& draw)
{
    mask::require(draw.masked&&draw.mesh.indices.size()==invocations,"clip probe is bounded to the unchanged ordinary world MASK mesh");
    std::string glText,nativeText;Com<ID3DBlob> vs;std::array<float,GrassGraphicsPipeline::constantWords> constants{};
    const auto glWords=gl(programs,draw,glText);const auto nativeWords=native(device,queue,draw,nativeText,vs,constants);
    std::array<float,invocations> convertedZ{};std::array<std::size_t,4> mismatches{};json::array rows;
    for(std::size_t at=0;at<invocations;++at){json::array g,n;for(unsigned lane=0;lane<4;++lane){g.push_back(glWords[at][lane]);n.push_back(nativeWords[at][lane]);
        mask::require(std::isfinite(vertex::scalar(glWords[at][lane]))&&std::isfinite(vertex::scalar(nativeWords[at][lane])),"complete finite clip output");if(lane!=2)mismatches[lane]+=glWords[at][lane]!=nativeWords[at][lane];}
        convertedZ[at]=.5f*(vertex::scalar(glWords[at][2])+vertex::scalar(glWords[at][3]));const bool z=vertex::bits(convertedZ[at])==nativeWords[at][2];mismatches[2]+=!z;
        rows.push_back(json::object{{"indexInvocation",at},{"sourceVertex",draw.mesh.indices[at]},{"GLClipWords",g},{"nativeClipWords",n},{"convertedGLZWord",vertex::bits(convertedZ[at])},{"ZConvertedExact",z}});}
    auto glMatrix=draw.mesh.pose.modelViewProjection;for(unsigned lane=0;lane<4;++lane)glMatrix[8+lane]=2*glMatrix[8+lane]-draw.mesh.pose.modelViewProjection[12+lane];
    return {{"schema","firedodo-impostor-post-vs-clip-words-diagnostic-v1"},{"diagnosticOnly",true},{"parityAcceptanceChanged",false},{"rendererInputsFromObservation",0},{"indexInvocations",invocations},{"GLWordsPerInvocation",glStride},{"nativeWordsPerInvocation",nativeStride},
        {"GL",inputs::raw(files,"clip-words-gl.bin",glWords.data(),sizeof(glWords))},{"native",inputs::raw(files,"clip-words-native.bin",nativeWords.data(),sizeof(nativeWords))},
        {"GLFields","clip4,color4,uv2,normal3,eyePosition3,indexInt1"},{"nativeFields","clip4,color4,uv2,normal3"},{"XYWExact",!mismatches[0]&&!mismatches[1]&&!mismatches[3]},{"convertedZExact",!mismatches[2]},
        {"mismatchInvocationsByLane",json::array{mismatches[0],mismatches[1],mismatches[2],mismatches[3]}},{"invocations",rows},
        {"nativeConstants",inputs::raw(files,"clip-words-native-constants.f32",constants.data(),sizeof(constants))},{"GLMVP",inputs::raw(files,"clip-words-gl-mvp.f32",glMatrix.data(),sizeof(glMatrix))},
        {"inputVertices",inputs::raw(files,"clip-words-input-vertices.bin",draw.mesh.vertices.data(),sizeof(draw.mesh.vertices))},{"inputIndices",inputs::raw(files,"clip-words-input-indices.bin",draw.mesh.indices.data(),sizeof(draw.mesh.indices))},{"inputTextureMatrix",inputs::raw(files,"clip-words-input-texture-matrix.f32",draw.mesh.animation.data(),sizeof(draw.mesh.animation))},
        {"GLVertexModules",inputs::raw(files,"clip-words-original-gl-vs.txt",glText.data(),glText.size())},{"nativeVS",inputs::raw(files,"clip-words-original-native-vs.hlsl",nativeText.data(),nativeText.size())},
        {"nativeVSBytecode",inputs::raw(files,"clip-words-original-native-vs.dxbc",vs->GetBufferPointer(),vs->GetBufferSize())},{"nativeCompileFlags","D3DCOMPILE_ENABLE_STRICTNESS; FIREDODO_MESH_SKINNING=1; vs_5_0"},
        {"GLLinkScope","original indexedTextureV+diffuseV; TF retains every original varying; no fragment stage; linker optimization remains diagnostic"},{"nativeRootScope","production Grass layout plus ALLOW_STREAM_OUTPUT only; no GS or PS; no rasterized stream"}};
}
}
