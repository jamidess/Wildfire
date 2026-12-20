// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_cloud_replay_shader.h"
#include "../firedodo_native_sky_haze.h"
#include "../firedodo_native_sky_constants.h"
#include "../firedodo_native_sky_upload.h"
#include "../firedodo_native_sky_haze_pipeline.h"
#include "../firedodo_native_sky_haze_buffer.h"
#include "../firedodo_native_sky_haze_renderer.h"
#include "../firedodo_native_sky_haze_frame.h"
#include "../firedodo_native_cloud_snapshot.h"
#include "../firedodo_native_cloud_scene.h"
#include "../firedodo_native_cloud_readback.h"

namespace firedodo_native_test
{
template<class T> using HazeCom=Microsoft::WRL::ComPtr<T>;

inline std::vector<float> skyHazeD3DImage(ID3D12Device* device,ID3D12CommandQueue* queue,
    const SkyReplay& replay,unsigned width,unsigned height)
{
    require(device && queue && width && height && width<=4096 && height<=4096,
        "haze D3D fixture arguments");
    require(replay.sample.parameters.pass==SkyDomePass::Haze && replay.sample.effectiveUniforms &&
        replay.sample.textures[1] && replay.sample.textures[2],"haze D3D captured inputs");
    const auto& rainbow=*replay.sample.textures[1]; const auto& halo=*replay.sample.textures[2];
    require(rainbow.role==SkyTextureRole::Rainbow && halo.role==SkyTextureRole::Halo,
        "haze D3D texture roles");
    SkyTextureUpload uploads[2];
    require(SUCCEEDED(uploads[0].create(device,rainbow)) && SUCCEEDED(uploads[1].create(device,halo)),
        "haze D3D texture owners");
    D3D12_STATIC_SAMPLER_DESC samplers[2]={};
    for(unsigned n=0;n<2;++n) {
        const auto& source=uploads[n].sampler; auto& target=samplers[n];
        target.Filter=source.Filter; target.AddressU=source.AddressU; target.AddressV=source.AddressV;
        target.AddressW=source.AddressW; target.MaxAnisotropy=1; target.ComparisonFunc=source.ComparisonFunc;
        target.MinLOD=source.MinLOD; target.MaxLOD=source.MaxLOD; target.ShaderRegister=n;
    }
    SkyHazePipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic;
    config.colorOnly=true; config.depth=false; config.blend=false;
    SkyHazeGraphicsPipeline pipeline; std::string diagnostics;
    const auto pipelineResult=pipeline.create(device,config,samplers,&diagnostics);
    if(FAILED(pipelineResult)) std::cerr<<diagnostics<<std::endl;
    require(SUCCEEDED(pipelineResult),"production haze D3D pipeline");

    D3D12_DESCRIPTOR_HEAP_DESC shd={}; shd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; shd.NumDescriptors=2;
    shd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE; HazeCom<ID3D12DescriptorHeap> srvHeap;
    require(SUCCEEDED(device->CreateDescriptorHeap(&shd,IID_PPV_ARGS(&srvHeap))),"haze D3D SRV heap");
    auto cpu=srvHeap->GetCPUDescriptorHandleForHeapStart(); const auto increment=device->GetDescriptorHandleIncrementSize(shd.Type);
    for(unsigned n=0;n<2;++n) { device->CreateShaderResourceView(uploads[n].texture.Get(),&uploads[n].srv,cpu); cpu.ptr+=increment; }

    const auto matrix=cloudReplayMatrix(replay);
    std::array<float,16> transform={};
    for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) transform[r*4+c]=matrix[c*4+r];
    D3D12_HEAP_PROPERTIES uploadHeap={}; uploadHeap.Type=D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC bd={}; bd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width=512;
    bd.Height=bd.DepthOrArraySize=bd.MipLevels=1; bd.SampleDesc.Count=1; bd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_RANGE empty={0,0};
    SkyHazeParameterBuffer parameters; require(SUCCEEDED(parameters.create(device)) &&
        SUCCEEDED(parameters.update(*replay.sample.effectiveUniforms)),"production haze D3D parameter owner");
    HazeCom<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))) &&
        SUCCEEDED(parameters.reserve(fence.Get(),1)),"haze D3D parameter retirement reservation");

    const unsigned rowOffset=height&1u;
    D3D12_HEAP_PROPERTIES defaultHeap={}; defaultHeap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC td={}; td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; td.Width=width; td.Height=height+rowOffset;
    td.DepthOrArraySize=td.MipLevels=1; td.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; td.SampleDesc.Count=1;
    td.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET; D3D12_CLEAR_VALUE clearValue={td.Format,{0,0,0,0}};
    HazeCom<ID3D12Resource> target; require(SUCCEEDED(device->CreateCommittedResource(&defaultHeap,D3D12_HEAP_FLAG_NONE,&td,
        D3D12_RESOURCE_STATE_RENDER_TARGET,&clearValue,IID_PPV_ARGS(&target))),"haze D3D target");
    D3D12_DESCRIPTOR_HEAP_DESC rhd={}; rhd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; rhd.NumDescriptors=1;
    HazeCom<ID3D12DescriptorHeap> rtv; require(SUCCEEDED(device->CreateDescriptorHeap(&rhd,IID_PPV_ARGS(&rtv))),"haze D3D RTV");
    const auto rtvHandle=rtv->GetCPUDescriptorHandleForHeapStart(); device->CreateRenderTargetView(target.Get(),nullptr,rtvHandle);
    Readback read; read.create(device,target.Get());
    HazeCom<ID3D12CommandAllocator> allocator; HazeCom<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),pipeline.pipeline(),IID_PPV_ARGS(&list))),
        "haze D3D commands");
    require(uploads[0].record(list.Get()) && uploads[1].record(list.Get()),"haze D3D texture recording");
    const float clear[4]={}; list->ClearRenderTargetView(rtvHandle,clear,0,nullptr); list->OMSetRenderTargets(1,&rtvHandle,FALSE,nullptr);
    list->SetGraphicsRootSignature(pipeline.root()); ID3D12DescriptorHeap* heaps[]={srvHeap.Get()}; list->SetDescriptorHeaps(1,heaps);
    list->SetGraphicsRootDescriptorTable(SkyHazeGraphicsPipeline::textureRoot,srvHeap->GetGPUDescriptorHandleForHeapStart());
    list->SetGraphicsRoot32BitConstants(SkyHazeGraphicsPipeline::transformRoot,16,transform.data(),0);
    list->SetGraphicsRootConstantBufferView(SkyHazeGraphicsPipeline::parameterRoot,parameters.address());
    D3D12_VIEWPORT vp={0,static_cast<float>(rowOffset),static_cast<float>(width),static_cast<float>(height),0,1};
    D3D12_RECT scissor={0,static_cast<LONG>(rowOffset),static_cast<LONG>(width),static_cast<LONG>(height+rowOffset)};
    list->RSSetViewports(1,&vp); list->RSSetScissorRects(1,&scissor); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    std::vector<HazeCom<ID3D12Resource>> geometry;
    const auto makeUpload=[&](const void* data,UINT bytes) {
        D3D12_RESOURCE_DESC d=bd; d.Width=bytes; HazeCom<ID3D12Resource> result;
        require(SUCCEEDED(device->CreateCommittedResource(&uploadHeap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,IID_PPV_ARGS(&result))),"haze D3D geometry allocation");
        void* p=nullptr; require(SUCCEEDED(result->Map(0,&empty,&p)),"haze D3D geometry map");
        std::memcpy(p,data,bytes); result->Unmap(0,nullptr); geometry.push_back(result); return result;
    };
    for(const auto& segment:replay.dome) {
        const UINT vbBytes=static_cast<UINT>(segment.vertices.size()*sizeof(SkyVertex));
        const UINT ibBytes=static_cast<UINT>(segment.indices.size()*sizeof(std::uint32_t));
        auto vb=makeUpload(segment.vertices.data(),vbBytes),ib=makeUpload(segment.indices.data(),ibBytes);
        D3D12_VERTEX_BUFFER_VIEW vbv={vb->GetGPUVirtualAddress(),vbBytes,sizeof(SkyVertex)};
        D3D12_INDEX_BUFFER_VIEW ibv={ib->GetGPUVirtualAddress(),ibBytes,DXGI_FORMAT_R32_UINT};
        list->IASetVertexBuffers(0,1,&vbv); list->IASetIndexBuffer(&ibv);
        list->DrawIndexedInstanced(static_cast<UINT>(segment.indices.size()),1,0,0,0);
    }
    transition(list.Get(),target.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    read.copy(list.Get(),target.Get()); require(SUCCEEDED(list->Close()),"haze D3D command close");
    HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"haze D3D event");
    ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
    require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event)) &&
        WaitForSingleObject(event,30000)==WAIT_OBJECT_0,"haze D3D retirement"); CloseHandle(event);
    std::vector<float> result(std::size_t(width)*height*4);
    for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
        const auto pixel=read.pixel<std::array<float,4>>(x,y+rowOffset);
        std::memcpy(result.data()+(std::size_t(y)*width+x)*4,pixel.data(),16);
    }
    return result;
}

template<class GL> inline std::vector<float> skyHazeGLImage(GL& gl,const SkyReplay& replay,unsigned width,unsigned height)
{
    require(width && height && replay.sample.parameters.pass==SkyDomePass::Haze && replay.sample.effectiveUniforms &&
        replay.sample.textures[1] && replay.sample.textures[2],"haze GL captured inputs");
    auto source=[](const char* path) { std::ifstream file(path); require(file.good(),"read production haze shader");
        return std::string(std::istreambuf_iterator<char>(file),{}); };
    auto vertex=source("indra/newview/app_settings/shaders/class1/deferred/skyV.glsl");
    const auto input=vertex.find("in vec3 position;"); require(input!=std::string::npos,"haze GLSL position anchor");
    vertex.replace(input,std::strlen("in vec3 position;"),"vec3 position;");
    const auto main=vertex.find("void main()"); require(main!=std::string::npos,"haze GLSL vertex entry");
    vertex.replace(main,std::strlen("void main()"),"void skyOriginalMain()");
    vertex+="\nvoid main(){ position=gl_Vertex.xyz; skyOriginalMain(); }\n";
    auto fragment=source("indra/newview/app_settings/shaders/class1/deferred/skyF.glsl");
    const auto program=gl.program("#define GBUFFER_FLAG_SKIP_ATMOS 0.0\n"+fragment,vertex);
    gl.glUseProgram(program);
    const auto& uniforms=*replay.sample.effectiveUniforms;
    for(unsigned n=0;n<uniforms.fields.size();++n) {
        const auto& def=skyUniformDefinitions[n]; const auto& value=uniforms.fields[n];
        const GLint location=gl.glGetUniformLocation(program,def.name); if(location<0) continue;
        require(value.status==SkyUniformStatus::Captured,"active GL haze uniform captured");
        if(def.type==SkyUniformType::Scalar) gl.glUniform1f(location,value.values[0]);
        else if(def.type==SkyUniformType::Vector3) gl.glUniform3fv(location,1,value.values.data());
        else if(def.type==SkyUniformType::Integer) gl.glUniform1i(location,static_cast<int>(value.values[0]));
        else require(false,"non-HDRI haze excludes matrix3");
    }
    const auto matrix=cloudReplayMatrix(replay);
    gl.glUniformMatrix4fv(gl.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_FALSE,matrix.data());
    gl.glUniform1i(gl.glGetUniformLocation(program,"rainbow_map"),0); gl.glUniform1i(gl.glGetUniformLocation(program,"halo_map"),1);
    GLuint textures[3]={},fbo=0; glGenTextures(3,textures);
    const SkyTextureSnapshot* inputs[]={&*replay.sample.textures[1],&*replay.sample.textures[2]};
    for(unsigned n=0;n<2;++n) {
        const auto& t=*inputs[n]; require(t.validate()==SkyTextureCheck::Ready,"haze GL texture valid");
        gl.glActiveTexture(GL_TEXTURE0+n); glBindTexture(GL_TEXTURE_2D,textures[n]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,t.u==SkyTextureWrap::Repeat?GL_REPEAT:GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,t.v==SkyTextureWrap::Repeat?GL_REPEAT:GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,t.filter==SkyTextureFilter::Trilinear?GL_LINEAR_MIPMAP_LINEAR:
            t.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,t.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(t.mips.size()-1));
        const GLint internal=t.format==SkyTextureFormat::LinearRGBA32F?GL_RGBA32F:
            t.format==SkyTextureFormat::SRGBA8?GL_SRGB8_ALPHA8:GL_RGBA8;
        const GLenum type=t.format==SkyTextureFormat::LinearRGBA32F?GL_FLOAT:GL_UNSIGNED_BYTE;
        for(unsigned m=0;m<t.mips.size();++m) { const auto& mip=t.mips[m];
            glTexImage2D(GL_TEXTURE_2D,m,internal,mip.width,mip.height,0,GL_RGBA,type,mip.bytes.data()); }
    }
    gl.glGenFramebuffers(1,&fbo); gl.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    glBindTexture(GL_TEXTURE_2D,textures[2]); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,width,height,0,GL_RGBA,GL_FLOAT,nullptr);
    gl.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,textures[2],0);
    const GLenum attachment=GL_COLOR_ATTACHMENT0; gl.glDrawBuffers(1,&attachment); glReadBuffer(attachment);
    require(gl.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"haze GL framebuffer");
    glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_SCISSOR_TEST); glDisable(GL_CULL_FACE);
    glDisable(GL_DITHER); glDisable(GL_FRAMEBUFFER_SRGB); glViewport(0,0,width,height); glClearColor(0,0,0,0); glClear(GL_COLOR_BUFFER_BIT);
    for(const auto& segment:replay.dome) { glBegin(GL_TRIANGLE_STRIP);
        for(auto index:segment.indices) glVertex3fv(segment.vertices[index].position); glEnd(); }
    std::vector<float> raw(std::size_t(width)*height*4),result(raw.size());
    glReadPixels(0,0,width,height,GL_RGBA,GL_FLOAT,raw.data());
    for(unsigned y=0;y<height;++y) std::memcpy(result.data()+std::size_t(y)*width*4,
        raw.data()+std::size_t(height-1-y)*width*4,std::size_t(width)*16);
    require(glGetError()==GL_NO_ERROR,"haze GL image errors");
    gl.glUseProgram(0); gl.glDeleteProgram(program); gl.glBindFramebuffer(GL_FRAMEBUFFER,0);
    gl.glDeleteFramebuffers(1,&fbo); glDeleteTextures(3,textures); gl.glActiveTexture(GL_TEXTURE0);
    return result;
}

template<class GL> inline void runCapturedSkyHazeImages(ID3D12Device* device,ID3D12CommandQueue* queue,GL& gl,const char* path)
{
    std::ifstream file(path); SkyReplay replay; require(file && readSkyReplay(file,replay),"haze image replay file");
    if(replay.sample.parameters.pass!=SkyDomePass::Haze) return;
    require(replay.sample.textures[1] && replay.sample.textures[2],"haze image replay textures");
    SkyHazeFrameSnapshot liveFrame;
    require(SUCCEEDED(makeSkyHazeFrame(replay.sample,replay.viewport,replay.dome,{},liveFrame)) &&
        liveFrame.frame==replay.sample.frame && liveFrame.geometryRevision==replay.sample.geometryRevision &&
        liveFrame.view.width==static_cast<unsigned>(replay.viewport[2]) &&
        liveFrame.view.height==static_cast<unsigned>(replay.viewport[3]) && !liveFrame.view.topPadding,
        "captured haze live handoff");
    const auto liveMatrix=cloudReplayMatrix(replay);
    for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
        require(liveFrame.view.transform[row*4+column]==liveMatrix[column*4+row],
            "captured haze live transform");
    auto wrongPass=replay.sample; wrongPass.parameters.pass=SkyDomePass::Hdri; liveFrame.frame=99;
    require(makeSkyHazeFrame(wrongPass,replay.viewport,replay.dome,{},liveFrame)==E_INVALIDARG &&
        liveFrame.frame==0,"haze live handoff rejects HDRI and clears stale output");
    constexpr float tolerance=3.f/255.f; unsigned cases=0;
    for(unsigned width:{256u,513u}) {
        const unsigned height=std::max(1u,static_cast<unsigned>(double(width)*replay.viewport[3]/replay.viewport[2]+.5));
        const auto expected=skyHazeGLImage(gl,replay,width,height);
        const auto actual=skyHazeD3DImage(device,queue,replay,width,height);
        float maximum=0; double sum=0; unsigned over=0,covered=0;
        for(std::size_t n=0;n<actual.size();++n) {
            require(std::isfinite(actual[n]) && std::isfinite(expected[n]),"captured haze raster finite");
            const float error=std::abs(actual[n]-expected[n]); maximum=std::max(maximum,error); sum+=error; over+=error>tolerance;
            if(n%4==3 && expected[n]>.5f) ++covered;
        }
        std::cout<<"Captured haze image "<<width<<'x'<<height<<" frame="<<replay.sample.frame
            <<" max="<<maximum<<" mean="<<sum/actual.size()<<" overTolerance="<<over<<" alphaPixels="<<covered<<std::endl;
        require(covered>width*height/100 && maximum<tolerance && sum/actual.size()<.0001,
            "captured haze image vs production GLSL");
        ++cases;
    }
    const unsigned width=256,height=std::max(1u,static_cast<unsigned>(double(width)*replay.viewport[3]/replay.viewport[2]+.5));
    const auto reference=skyHazeGLImage(gl,replay,width,height); auto changed=replay;
    changed.sample.projection[8]+=.2f;
    const auto wrong=skyHazeD3DImage(device,queue,changed,width,height);
    float maximum=0; unsigned differing=0;
    for(std::size_t n=0;n<wrong.size();++n) { const float error=std::abs(wrong[n]-reference[n]);
        maximum=std::max(maximum,error); differing+=error>tolerance; }
    require(maximum>.05f && differing>width*height/100,"captured haze matrix negative control");
    std::cout<<"[PASS] Captured haze images: "<<cases
        <<" production GLSL/D3D12 comparisons with actual dome, matrices, uniforms and rainbow/halo textures"<<std::endl;

    SkyHazePipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic;
    config.colorOnly=true; config.depth=false; config.blend=false;
    SkyHazeRenderer renderer; std::string diagnostics;
    require(renderer.create(nullptr,queue,config,*replay.sample.textures[1],*replay.sample.textures[2])==E_INVALIDARG,
        "haze renderer null device rejection");
    const auto created=renderer.create(device,queue,config,*replay.sample.textures[1],*replay.sample.textures[2],&diagnostics);
    if(FAILED(created)) std::cerr<<diagnostics<<std::endl;
    require(SUCCEEDED(created) && renderer.create(device,queue,config,*replay.sample.textures[1],
        *replay.sample.textures[2])==E_UNEXPECTED,"haze renderer one-time creation");
    unsigned generation=0;
    for(unsigned frame=0;frame<3;++frame) {
        auto current=replay; const unsigned w=frame==1?513u:256u;
        const unsigned h=std::max(1u,static_cast<unsigned>(double(w)*current.viewport[3]/current.viewport[2]+.5));
        if(frame==2) current.sample.projection[8]+=.03f;
        CloudFrameView view; view.width=w; view.height=h; view.topPadding=h&1u;
        const auto composed=cloudReplayMatrix(current);
        for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) view.transform[r*4+c]=composed[c*4+r];
        require(SUCCEEDED(renderer.record(view,*current.sample.textures[1],*current.sample.textures[2],
            current.dome,*current.sample.effectiveUniforms)) && renderer.output(0) && renderer.readbackCommands(),
            "persistent haze renderer recording");
        require(renderer.record(view,*current.sample.textures[1],*current.sample.textures[2],current.dome,
            *current.sample.effectiveUniforms)==E_UNEXPECTED,"haze renderer duplicate recording guard");
        Readback captured; captured.create(device,renderer.output(0)); captured.copy(renderer.readbackCommands(),renderer.output(0));
        require(SUCCEEDED(renderer.submit()) && renderer.ready()==E_PENDING && SUCCEEDED(renderer.wait(30000)),
            "persistent haze renderer retirement");
        const auto expected=skyHazeD3DImage(device,queue,current,w,h);
        void* mapped=nullptr; D3D12_RANGE readable={0,static_cast<SIZE_T>(captured.bytes)};
        require(SUCCEEDED(captured.buffer->Map(0,&readable,&mapped)),"persistent haze readback map");
        for(unsigned y=0;y<h;++y) for(unsigned x=0;x<w;++x) {
            const auto* pixel=reinterpret_cast<const float*>(static_cast<const unsigned char*>(mapped)+captured.footprint.Offset+
                std::size_t(y+view.topPadding)*captured.footprint.Footprint.RowPitch+x*16);
            const auto at=(std::size_t(y)*w+x)*4;
            for(unsigned c=0;c<4;++c) require(pixel[c]==expected[at+c],"persistent haze renderer exact image");
        }
        D3D12_RANGE noWrite={0,0}; captured.buffer->Unmap(0,&noWrite);
        require(renderer.textureUploads()==2 && renderer.geometryUploads()==1,
            "persistent haze renderer reuses texture and geometry uploads");
        if(frame==0) generation=renderer.targetGenerations();
        else if(frame==1) require(renderer.targetGenerations()==generation+1,"haze renderer resize target generation");
        else require(renderer.targetGenerations()==generation+2,"haze renderer restore target generation");
    }
    std::cout<<"[PASS] Persistent native haze renderer: three exact captured images, PSO/textures/geometry reuse, resize/restore and fence retirement"<<std::endl;

    // Exercise the production deferred permutation through the same owned
    // snapshot and Scene -> Resolve -> Compose consumer used by native clouds.
    // This is deliberately still offscreen: it proves target ABI, ownership,
    // ordering and exact HDR composition without presenting into the viewer.
    SkyHazePipelineConfig productionConfig;
    productionConfig.layout=CloudTargetLayout::ViewerHDR;
    productionConfig.emissive=true;
    productionConfig.blend=false;
    productionConfig.depth=true;
    productionConfig.writeDepth=false;
    SkyHazeRenderer productionRenderer;
    diagnostics.clear();
    const auto productionCreated=productionRenderer.create(device,queue,productionConfig,
        *replay.sample.textures[1],*replay.sample.textures[2],&diagnostics);
    if(FAILED(productionCreated)) std::cerr<<diagnostics<<std::endl;
    require(SUCCEEDED(productionCreated),"production deferred haze renderer creation");
    SkyHazeFrameSnapshot productionFrame;
    require(SUCCEEDED(makeSkyHazeFrame(replay.sample,replay.viewport,replay.dome,{},productionFrame)),
        "production deferred haze handoff");
    CloudFrameView productionView=productionFrame.view;
    productionView.width=256;
    productionView.height=std::max(1u,static_cast<unsigned>(double(productionView.width)*
        replay.viewport[3]/replay.viewport[2]+.5));
    productionView.topPadding=0;
    require(SUCCEEDED(productionRenderer.record(productionView,productionFrame.rainbow,productionFrame.halo,
        productionFrame.dome,productionFrame.uniforms)),"production deferred haze recording");
    ID3D12Resource* hazePlanes[4]={};
    for(unsigned n=0;n<4;++n) {
        hazePlanes[n]=productionRenderer.output(n);
        require(hazePlanes[n] && hazePlanes[n]->GetDesc().Format==productionConfig.format(n),
            "production deferred haze target ABI");
    }
    CloudOutputSnapshot hazeSnapshot;
    require(SUCCEEDED(hazeSnapshot.create(device,hazePlanes,4)) &&
        SUCCEEDED(hazeSnapshot.record(productionRenderer.readbackCommands(),hazePlanes,4)),
        "owned production haze MRT snapshot");
    require(SUCCEEDED(productionRenderer.submit()) && SUCCEEDED(productionRenderer.wait(30000)),
        "production haze snapshot retirement");

    CloudCommandContext sceneCommands;
    require(SUCCEEDED(sceneCommands.create(device,queue)) && SUCCEEDED(sceneCommands.begin()),
        "production haze scene command context");
    const Config sceneConfig{{productionView.width,productionView.height},
        {productionView.width,productionView.height}};
    CloudSceneFrame hazeScene;
    const Id hazeSceneFence=reinterpret_cast<Id>(sceneCommands.fence());
    require(SUCCEEDED(hazeScene.create(device,sceneConfig,reinterpret_cast<Id>(&hazeScene),
        hazeSceneFence)),"production haze native scene owner");
    const Frame hazeSceneFrame{productionFrame.frame,0,Reset::FirstFrame};
    require(SUCCEEDED(hazeScene.record(sceneCommands.list(),hazeSnapshot,hazeSceneFrame)),
        "production haze native Scene Resolve Compose recording");
    CloudReadback hazeEmissiveRead,hazeFinalRead;
    require(SUCCEEDED(hazeEmissiveRead.create(device,hazeSnapshot.resource(3),
            productionView.width,productionView.height)) &&
        SUCCEEDED(hazeEmissiveRead.record(sceneCommands.list(),hazeSnapshot.resource(3))) &&
        SUCCEEDED(hazeFinalRead.create(device,hazeScene.finalColor(),
            productionView.width,productionView.height)) &&
        SUCCEEDED(hazeFinalRead.record(sceneCommands.list(),hazeScene.finalColor())) &&
        SUCCEEDED(hazeScene.seal(sceneCommands.recordingValue())) &&
        SUCCEEDED(sceneCommands.submit()) && SUCCEEDED(sceneCommands.wait(30000)) &&
        SUCCEEDED(hazeScene.retire(hazeSceneFence,sceneCommands.submitted())),
        "production haze native scene submission and retirement");
    CloudReadbackStats hazeEmissiveStats,hazeFinalStats;
    require(SUCCEEDED(hazeEmissiveRead.inspect(hazeEmissiveStats)) &&
        SUCCEEDED(hazeFinalRead.inspect(hazeFinalStats)) && hazeEmissiveStats.valid() &&
        hazeFinalStats.valid() && hazeEmissiveStats.pixels==hazeFinalStats.pixels &&
        hazeEmissiveStats.hash==hazeFinalStats.hash &&
        hazeEmissiveStats.minimum==hazeFinalStats.minimum &&
        hazeEmissiveStats.maximum==hazeFinalStats.maximum,
        "production haze emissive plane exactly composes into native HDR scene");

    const CloudOutputSnapshot* hazeLayers[]={&hazeSnapshot,&hazeSnapshot};
    require(SUCCEEDED(sceneCommands.begin()),"begin layered native haze scene reuse");
    const Frame layeredFrame{productionFrame.frame+1,productionFrame.frame,Reset::None};
    require(SUCCEEDED(hazeScene.record(sceneCommands.list(),hazeLayers,2,layeredFrame)),
        "record two ordered native haze scene layers");
    CloudReadback layeredRead;
    require(SUCCEEDED(layeredRead.create(device,hazeScene.finalColor(),
            productionView.width,productionView.height)) &&
        SUCCEEDED(layeredRead.record(sceneCommands.list(),hazeScene.finalColor())) &&
        SUCCEEDED(hazeScene.seal(sceneCommands.recordingValue())) &&
        SUCCEEDED(sceneCommands.submit()) && SUCCEEDED(sceneCommands.wait(30000)) &&
        SUCCEEDED(hazeScene.retire(hazeSceneFence,sceneCommands.submitted())),
        "submit and retire two ordered native haze scene layers");
    CloudReadbackStats layeredStats;
    require(SUCCEEDED(layeredRead.inspect(layeredStats)) && layeredStats.valid() &&
        layeredStats.pixels==hazeEmissiveStats.pixels &&
        layeredStats.nonzeroPixels==hazeEmissiveStats.nonzeroPixels &&
        std::abs(layeredStats.minimum-hazeEmissiveStats.minimum*2.f)<.001f &&
        std::abs(layeredStats.maximum-hazeEmissiveStats.maximum*2.f)<.001f &&
        layeredStats.hash!=hazeEmissiveStats.hash,
        "ordered native scene layers accumulate exact HDR emissive energy");
    std::cout<<"[PASS] Native haze scene composition: four production MRTs, owned snapshot, exact HDR Scene/Resolve/Compose, ordered retirement and no presentation"<<std::endl;
}
}
