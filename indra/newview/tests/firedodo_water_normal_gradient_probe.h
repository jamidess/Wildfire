// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// TEST ONLY: literal captured gradients, not an original raster/implicit-LOD replay.
// Caller owns command submission and must retire its fence before copy/destruction.
class OriginalNormalGradientProbe {
    Com<ID3D12RootSignature> root;
    Com<ID3D12PipelineState> pipeline;
    Com<ID3D12Resource> target,readback;
    Com<ID3D12DescriptorHeap> rtv;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint={};
    UINT64 bytes=0;
    unsigned count=0;
public:
    HRESULT create(ID3D12Device* device) {
        if(!device || pipeline) return E_INVALIDARG;
        const char* shader=R"(
cbuffer Control:register(b0){float4 inputs[3];float4 gradients[3];}
Texture2D<float4> normalMap:register(t0); SamplerState normalSampler:register(s0);
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 p=float2((id<<1)&2,id&2);return float4(p*float2(2,-2)+float2(-1,1),0,1);}
float4 ps(float4 position:SV_Position):SV_Target {
    uint w=min((uint)position.x,2u);
    // Stored packet uses bottom-left dy. Convert its sign to native top-left.
    return float4(normalMap.SampleGrad(normalSampler,inputs[w].xy,gradients[w].xy,-gradients[w].zw).rgb*2-1,1);}
)";
        Com<ID3DBlob> vertex,pixel,serialized,error;
        HRESULT hr=D3DCompile(shader,std::strlen(shader),"original-normal-gradient-test",nullptr,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error); if(FAILED(hr)) return hr;
        hr=D3DCompile(shader,std::strlen(shader),"original-normal-gradient-test",nullptr,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error); if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0}};
        D3D12_ROOT_PARAMETER parameters[3]={};
        parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[0].Constants={0,0,24}; parameters[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        for(unsigned i=0;i<2;++i) {
            parameters[i+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            parameters[i+1].DescriptorTable={1,&ranges[i]}; parameters[i+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        D3D12_ROOT_SIGNATURE_DESC rd={3,parameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        hr=D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error); if(FAILED(hr)) return hr;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root)); if(FAILED(hr)) return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get();
        pd.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()}; pd.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        pd.SampleMask=UINT_MAX; pd.SampleDesc.Count=1; pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pd.RasterizerState.DepthClipEnable=TRUE; pd.NumRenderTargets=1; pd.RTVFormats[0]=DXGI_FORMAT_R32G32B32A32_FLOAT;
        pd.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        pd.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        hr=device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&pipeline)); if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=1;
        hr=device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv)); if(FAILED(hr)) return hr;
        D3D12_RESOURCE_DESC d={}; d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width=3; d.Height=17; d.DepthOrArraySize=d.MipLevels=1; d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; d.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_RENDER_TARGET,
            nullptr,IID_PPV_ARGS(&target)); if(FAILED(hr)) return hr;
        device->GetCopyableFootprints(&d,0,1,0,&footprint,nullptr,nullptr,&bytes);
        d={}; d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; d.Width=bytes;
        d.Height=d.DepthOrArraySize=d.MipLevels=1; d.SampleDesc.Count=1; d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        heap.Type=D3D12_HEAP_TYPE_READBACK;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr,IID_PPV_ARGS(&readback)); if(FAILED(hr)) return hr;
        device->CreateRenderTargetView(target.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart()); return S_OK;
    }
    bool record(ID3D12GraphicsCommandList* list,ID3D12DescriptorHeap* textures,ID3D12DescriptorHeap* samplers,
        const std::vector<WaterExplicitInputs>& points,const std::vector<WaterExplicitInputs>& gradients) {
        if(!list || !textures || !samplers || !pipeline || count || points.empty() || points.size()>17 ||
            gradients.size()!=points.size()) return false;
        for(unsigned point=0;point<points.size();++point) {
            if(!validWaterExplicitPacket(points[point])) return false;
            for(const auto& wave:gradients[point]) for(float v:wave) if(!std::isfinite(v)) return false;
        }
        list->SetPipelineState(pipeline.Get()); list->SetGraphicsRootSignature(root.Get());
        ID3D12DescriptorHeap* heaps[]={textures,samplers}; list->SetDescriptorHeaps(2,heaps);
        list->SetGraphicsRootDescriptorTable(1,textures->GetGPUDescriptorHandleForHeapStart());
        list->SetGraphicsRootDescriptorTable(2,samplers->GetGPUDescriptorHandleForHeapStart());
        const auto handle=rtv->GetCPUDescriptorHandleForHeapStart(); const float clear[4]={};
        list->ClearRenderTargetView(handle,clear,0,nullptr); list->OMSetRenderTargets(1,&handle,FALSE,nullptr);
        const D3D12_VIEWPORT viewport={0,0,3,17,0,1}; list->RSSetViewports(1,&viewport);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        for(unsigned point=0;point<points.size();++point) {
            const D3D12_RECT scissor={0,static_cast<LONG>(point),3,static_cast<LONG>(point+1)};
            list->RSSetScissorRects(1,&scissor); list->SetGraphicsRoot32BitConstants(0,12,points[point].data(),0);
            list->SetGraphicsRoot32BitConstants(0,12,gradients[point].data(),12); list->DrawInstanced(3,1,0,0);
        }
        D3D12_RESOURCE_BARRIER b={}; b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={target.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(1,&b); D3D12_TEXTURE_COPY_LOCATION from={},to={};
        from.pResource=target.Get(); from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.pResource=readback.Get(); to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; to.PlacedFootprint=footprint;
        list->CopyTextureRegion(&to,0,0,0,&from,nullptr); count=static_cast<unsigned>(points.size()); return true;
    }
    HRESULT copy(unsigned point,WaterExplicitSamples& result) const {
        result={}; if(point>=count) return E_INVALIDARG;
        void* mapped=nullptr; const D3D12_RANGE range={0,static_cast<SIZE_T>(bytes)};
        const auto hr=readback->Map(0,&range,&mapped); if(FAILED(hr)) return hr;
        WaterExplicitSamples candidate{};
        std::memcpy(candidate.data(),static_cast<const std::uint8_t*>(mapped)+footprint.Offset+
            std::size_t(point)*footprint.Footprint.RowPitch,sizeof(candidate));
        const D3D12_RANGE empty={0,0}; readback->Unmap(0,&empty);
        if(!validWaterExplicitPacket(candidate)) return E_FAIL; result=candidate; return S_OK;
    }
};
