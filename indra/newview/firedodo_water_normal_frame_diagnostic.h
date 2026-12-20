// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_water_renderer.h"
#include "firedodo_water_normal_frame_control.h"
#include "firedodo_water_refraction_observer_source.h"
#include "firedodo_water_refraction_stage_buffer.h"
#include "firedodo_water_observer_compile_control.h"

namespace firedodo_native {
// Private full-frame diagnostic only. Caller owns this object through retirement;
// no production PSO/root is replaced. Preparation precedes any command recording.
class WaterNormalFrameDiagnostic {
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> root;
    Com<ID3D12DescriptorHeap> heap;
    Com<ID3D12Resource> packetBuffer;
    WaterRefractionStageBuffer stageBuffer;
    std::vector<Com<ID3D12PipelineState>> pipelines;
    bool stageExportEnabled=false;
public:
    HRESULT record(WaterRenderer& renderer,const WaterSnapshot& source,const WaterFrameView& view,
        const WaterNormalFrame& packet,int samplingWave,bool fine,bool wrongW,bool active,bool wrongOwner,bool& retained,
        bool refraction=false,const WaterRefractionStageRequests* stageRequests=nullptr,
        WaterObserverCompileControl compileControl=WaterObserverCompileControl::Export,bool rowObserverControl=false) {
        retained=false;
        if(!renderer.m || renderer.m->poisoned || renderer.m->recorded || !renderer.m->termDiagnostics ||
            !renderer.m->productionOptics || source.parameters().blendFactor!=0 ||
            source.identity().frame!=renderer.m->identity.frame || !view.valid(source.draws().size()) ||
            source.identity().epoch!=renderer.m->identity.epoch || source.identity().resource!=renderer.m->identity.resource ||
            source.identity().revision!=renderer.m->identity.revision || source.draws().size()>32 ||
            std::uint64_t(view.width)*view.height>4194304 ||
            samplingWave<-1 || samplingWave>2 || (refraction && samplingWave>=0) ||
            (stageRequests && (!refraction || !waterRefractionStageRequestsValid(packet,*stageRequests))) ||
            !waterObserverCompileControlValid(compileControl) ||
            (rowObserverControl && (!stageRequests || !refraction || samplingWave!=-1 || !active || fine || wrongW || wrongOwner)) ||
            (compileControl!=WaterObserverCompileControl::Export &&
                (!stageRequests || !refraction || samplingWave!=-1 || (active && !rowObserverControl) || wrongOwner)) ||
            pipelines.size() || !renderer.m->targets.depth())return E_INVALIDARG;
        HRESULT ready=renderer.m->commands.ready(); if(FAILED(ready))return ready;
        if(!(packet.matches(source,view.width,view.height)))return E_UNEXPECTED;
        auto& s=*renderer.m;
        const auto& original=s.pipeline;
        Com<ID3D12RootSignatureDeserializer> deserializer;
        if(!(SUCCEEDED(D3D12CreateRootSignatureDeserializer(original.mSerializedRoot->GetBufferPointer(),
            original.mSerializedRoot->GetBufferSize(),IID_PPV_ARGS(&deserializer)))))return E_UNEXPECTED;
        auto desc=*deserializer->GetRootSignatureDesc();
        if(!(desc.NumParameters==4 && desc.pParameters[0].Constants.Num32BitValues==60 &&
            desc.pParameters[1].DescriptorTable.NumDescriptorRanges==1))return E_UNEXPECTED;
        std::array<D3D12_ROOT_PARAMETER,4> parameters;
        std::copy_n(desc.pParameters,4,parameters.begin());
        std::array<D3D12_DESCRIPTOR_RANGE,2> ranges{};
        auto& range=ranges[0];range=*parameters[1].DescriptorTable.pDescriptorRanges;
        if(!(range.BaseShaderRegister==0 && range.NumDescriptors==13 && range.OffsetInDescriptorsFromTableStart==0))return E_UNEXPECTED;
        range.NumDescriptors=stageRequests?15:14; parameters[1].DescriptorTable.pDescriptorRanges=ranges.data();
        if(stageRequests) {
            ranges[1]={D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,8,0,15};
            parameters[1].DescriptorTable.NumDescriptorRanges=2;
        }
        desc.pParameters=parameters.data(); Com<ID3DBlob> serialized,error;
        if(!(SUCCEEDED(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error)) &&
            SUCCEEDED(s.device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root)))))return E_UNEXPECTED;
        if(!(root.Get()!=original.root()))return E_UNEXPECTED;
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc={}; heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heapDesc.NumDescriptors=stageRequests?16:14; heapDesc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if(!(SUCCEEDED(s.device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&heap)))))return E_UNEXPECTED;
        const UINT step=s.device->GetDescriptorHandleIncrementSize(heapDesc.Type);
        auto handle=heap->GetCPUDescriptorHandleForHeapStart();
        // Shader-visible heaps are NOT legal CopyDescriptors source heaps.
        // Recreate exact views of the retained input resources, no reupload.
        auto& resources=s.resources;
        if(!(resources.mHasScene && resources.mHasProbe && resources.mHasLocalProbes &&
            resources.mHasProbeVolume && resources.mHasIrradiance && resources.mHasShadow))return E_UNEXPECTED;
        auto put=[&](ID3D12Resource* resource,const D3D12_SHADER_RESOURCE_VIEW_DESC& viewDesc) {
            s.device->CreateShaderResourceView(resource,&viewDesc,handle); handle.ptr+=step;
        };
        for(unsigned n=0;n<2;++n) {
            const auto& texture=resources.mTextures[std::min<std::size_t>(n,resources.mTextures.size()-1)];
            put(texture.texture.Get(),texture.srv);
        }
        for(const auto& texture:resources.mSceneTextures)put(texture.texture.Get(),texture.srv);
        put(resources.mProbe.texture(),resources.mProbe.srv);
        put(resources.mLocalProbes.texture(),resources.mLocalProbes.srv);
        put(resources.mProbeVolume.buffer(),resources.mProbeVolume.srv);
        put(resources.mIrradiance.texture(),resources.mIrradiance.srv);
        for(unsigned n=0;n<4;++n)put(resources.mShadows.texture(n),resources.mShadows.srv(n));
        D3D12_HEAP_PROPERTIES props={}; props.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC buffer={}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width=packet.pixels.size()*sizeof(WaterNormalFramePixel); buffer.Height=1; buffer.DepthOrArraySize=1;
        buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if(!(SUCCEEDED(s.device->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&buffer,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&packetBuffer)))))return E_UNEXPECTED;
        void* mapped=nullptr; D3D12_RANGE empty={0,0};
        if(!(SUCCEEDED(packetBuffer->Map(0,&empty,&mapped))))return E_UNEXPECTED;
        std::memcpy(mapped,packet.pixels.data(),static_cast<std::size_t>(buffer.Width)); packetBuffer->Unmap(0,nullptr);
        D3D12_SHADER_RESOURCE_VIEW_DESC srv={}; srv.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
        srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Buffer.NumElements=static_cast<UINT>(packet.pixels.size()); srv.Buffer.StructureByteStride=sizeof(WaterNormalFramePixel);
        s.device->CreateShaderResourceView(packetBuffer.Get(),&srv,handle);
        if(stageRequests) {
            ready=stageBuffer.create(s.device.Get(),packet,*stageRequests);if(FAILED(ready))return ready;
            handle.ptr+=step;auto outputHandle=handle;outputHandle.ptr+=step;
            ready=stageBuffer.descriptors(s.device.Get(),handle,outputHandle);if(FAILED(ready))return ready;
        }
        pipelines.resize(s.resources.draws().size());
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,UINT(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,UINT(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,UINT(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        for(unsigned d=0;d<pipelines.size();++d) {
            const auto& draw=s.resources.draws()[d]; std::string shader;
            if(samplingWave>=0) {
                if(!(waterQuadSampleExportSource(nativeWaterShader(),fine,wrongW,0,shader,unsigned(samplingWave))))return E_UNEXPECTED;
                const std::string marker="output.termHighlight=float4((primitive==0u)?1:0,1,1,1);";
                const auto at=shader.find(marker); if(!(at!=std::string::npos))return E_UNEXPECTED;
                shader.replace(at,marker.size(),"output.termHighlight=float4(primitive+"+std::to_string(draw.firstIndex/3+1)+
                    "u,"+std::to_string(d+1)+"u,1,1);");
            } else if(!(waterNormalFrameSource(nativeWaterShader(),view.width,view.height,draw.firstIndex/3,d,
                active,wrongOwner,shader)))return E_UNEXPECTED;
            if(refraction) {
                std::string detached;
                if(stageRequests) {
                    if(!waterBufferedRefractionObserverSource(shader.c_str(),view.width,view.height,draw.firstIndex/3,d,
                        static_cast<unsigned>(stageRequests->size()),detached))return E_UNEXPECTED;
                } else if(!waterDetachedRefractionObserverSource(shader.c_str(),detached))return E_UNEXPECTED;
                shader=std::move(detached);
            }
            if(!waterObserverCompileControlSource(shader,compileControl))return E_UNEXPECTED;
#ifdef FIREDODO_WATER_FRAME_TEST_SOURCE_TRANSFORM
            // Offline test-only seam; absent from the viewer compilation.
            if(!FIREDODO_WATER_FRAME_TEST_SOURCE_TRANSFORM(shader,refraction,stageRequests!=nullptr))return E_UNEXPECTED;
#endif
            const D3D_SHADER_MACRO macros[]={{"WATER_TERMS","1"},
                {samplingWave>=0?"WATER_NORMAL_LITERAL":"WATER_NORMAL_FRAME","1"},
                {refraction?"WATER_REFRACTION":nullptr,refraction?"1":nullptr},{nullptr,nullptr}};
            Com<ID3DBlob> pixel;
            const auto hr=D3DCompile(shader.data(),shader.size(),"native-water-private-frame",macros,nullptr,"ps","ps_5_0",
                D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
            if(FAILED(hr))return hr;
            auto state=original.mRasterState; state.pRootSignature=root.Get(); state.InputLayout={input,3};
            state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
            if(!(state.VS.pShaderBytecode==original.vertexBytecode().pShaderBytecode))return E_UNEXPECTED;
            if(!(SUCCEEDED(s.device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipelines[d])))))return E_UNEXPECTED;
        }
        const auto generation=s.targets.generations();
        auto* color=s.targets.resource(0); auto* originalRoot=original.root(); const auto vs=original.vertexBytecode();
        ready=renderer.record(source,view); if(FAILED(ready))return ready;
        auto* list=s.commands.list();
        if(stageRequests) {
            ready=stageBuffer.begin(list,s.commands.fence(),s.commands.recordingValue());
            if(FAILED(ready)) { s.poisoned=true;return ready; }
        }
        D3D12_CPU_DESCRIPTOR_HANDLE targets[8]={};
        for(unsigned p=0;p<9;++p) {
            auto* resource=p<3?s.targets.resource(p):p==3?s.targets.depth():s.terms.resource(p-4);
            WaterRenderer::transition(list,resource,D3D12_RESOURCE_STATE_COPY_SOURCE,p==3?
                D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET);
            if(p==3)continue;
            const unsigned target=p<3?p:p-1;
            targets[target]=p<3?s.targets.rtv(p):s.terms.rtv(p-1);
            const float zero[4]={}; list->ClearRenderTargetView(targets[target],p<3?view.clear.data():zero,0,nullptr);
        }
        const auto depth=s.targets.dsv(); list->ClearDepthStencilView(depth,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
        list->OMSetRenderTargets(8,targets,FALSE,&depth);
        list->SetGraphicsRootSignature(root.Get());
        ID3D12DescriptorHeap* heaps[]={heap.Get(),s.resources.samplerHeap()}; list->SetDescriptorHeaps(2,heaps);
        list->SetGraphicsRootDescriptorTable(1,heap->GetGPUDescriptorHandleForHeapStart());
        list->SetGraphicsRootDescriptorTable(2,s.resources.sampler());
        list->SetGraphicsRootConstantBufferView(3,s.resources.lightingAddress());
        const D3D12_VIEWPORT viewport={0,0,float(view.width),float(view.height),0,1};
        const D3D12_RECT scissor={0,0,LONG(view.width),LONG(view.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        for(unsigned d=0;d<pipelines.size();++d) {
            const auto& draw=s.resources.draws()[d];
            list->SetPipelineState(pipelines[d].Get());
            const auto constants=waterDrawConstants(view.matrices[d],source.parameters(),view.width,view.height,
                s.contactShadow?10.f:s.shadow?9.f:s.irradiance?8.f:s.probeParallax?7.f:s.probeVolume?6.f:
                s.localProbes?5.f:s.probe?4.f:s.lighting?3.f:s.optics?2.f:s.resources.hasScene()?1.f:0.f);
            list->SetGraphicsRoot32BitConstants(0,60,constants.data(),0);
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        for(unsigned p=0;p<9;++p)WaterRenderer::transition(list,p<3?s.targets.resource(p):p==3?s.targets.depth():s.terms.resource(p-4),
            p==3?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(stageRequests) {
            ready=stageBuffer.finish(list);if(FAILED(ready)) { s.poisoned=true;return ready; }
        }
        retained=originalRoot==s.pipeline.root() && vs.pShaderBytecode==s.pipeline.vertexBytecode().pShaderBytecode &&
            color==s.targets.resource(0) && generation==s.targets.generations();
        if(!retained) { s.poisoned=true;return E_UNEXPECTED; }
        // Supplemental ROW repeats are observations only, including full export.
        stageExportEnabled=stageRequests && compileControl==WaterObserverCompileControl::Export && !rowObserverControl;
        return S_OK;
    }
    HRESULT copyRefractionStages(WaterRefractionStageRecords& result) const {
        if(!stageExportEnabled) { result={};return E_INVALIDARG; }
        return stageBuffer.copy(result);
    }
};
} // namespace firedodo_native
