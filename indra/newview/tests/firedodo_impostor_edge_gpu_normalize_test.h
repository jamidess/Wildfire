// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Test-only source orientation experiment. Include after the material replay
// helpers. The caller supplies a separately encoded mirrored CPU fixture and
// its corresponding winding state; this file changes no production renderer.
// Both returned images are real GPU readbacks. No CPU image enters the GPU.
namespace impostor_edge_gpu_normalize
{
namespace material=material_replay;
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test;
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;

struct Result
{
    material::Image rawMirror,normalized;
};

inline const char* shader()
{
    return R"(
cbuffer NormalizeExtent:register(b0) { uint2 sourceExtent; };
Texture2D<float4> sourceDiffuse:register(t0);
Texture2D<float4> sourceSpecular:register(t1);
Texture2D<float4> sourceNormal:register(t2);
Texture2D<float> sourceDepth:register(t3);
float4 vs(uint vertex:SV_VertexID):SV_Position {
    float2 positions[3]={float2(-1,-1),float2(-1,3),float2(3,-1)};
    return float4(positions[vertex],.5,1);
}
struct POut {
    float4 diffuse:SV_Target0; float4 specular:SV_Target1;
    float4 normal:SV_Target2; float depth:SV_Depth;
};
POut ps(float4 position:SV_Position) {
    uint2 pixelCoordinate=(uint2)position.xy;
    int2 sourcePoint=int2(pixelCoordinate.x,sourceExtent.y-1u-pixelCoordinate.y);
    POut output;
    output.diffuse=sourceDiffuse.Load(int3(sourcePoint,0));
    output.specular=sourceSpecular.Load(int3(sourcePoint,0));
    output.normal=sourceNormal.Load(int3(sourcePoint,0));
    output.depth=sourceDepth.Load(int3(sourcePoint,0));
    return output;
}
)";
}

inline void formatSupport(ID3D12Device* device,DXGI_FORMAT format,D3D12_FORMAT_SUPPORT1 required,const char* text)
{
    D3D12_FEATURE_DATA_FORMAT_SUPPORT support={}; support.Format=format;
    material::status(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT,&support,sizeof(support)),text);
    material::demand((support.Support1&required)==required,text);
}

struct Pipeline
{
    Com<ID3D12RootSignature> root;
    Com<ID3D12PipelineState> pipeline;
    Com<ID3D12DescriptorHeap> sources;
    Pipeline(ID3D12Device* device,const TerrainPipelineConfig& config,const TerrainTargetSet& original)
    {
        // D24 resources are producer-owned R24G8 typeless textures, with a
        // D24 DSV and a distinct read-only R24_UNORM_X8 SRV. No alias UAV or
        // partial depth-stencil CopyTextureRegion is used for row reversal.
        const auto depth=original.depth()->GetDesc();
        material::demand(depth.Format==DXGI_FORMAT_R24G8_TYPELESS&&depth.SampleDesc.Count==1&&
            !(depth.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE),"owned typeless D24 permits an explicit source-only depth SRV");
        formatSupport(device,DXGI_FORMAT_R24G8_TYPELESS,D3D12_FORMAT_SUPPORT1_TEXTURE2D,
            "typeless D24 texture support for GPU normalization");
        formatSupport(device,DXGI_FORMAT_R24_UNORM_X8_TYPELESS,D3D12_FORMAT_SUPPORT1_SHADER_LOAD,
            "D24 source plane supports exact integer-addressed shader loads");
        formatSupport(device,DXGI_FORMAT_D24_UNORM_S8_UINT,D3D12_FORMAT_SUPPORT1_DEPTH_STENCIL,
            "normalization output supports actual D24 depth writes");
        for(unsigned plane=0;plane<3;++plane) formatSupport(device,config.format(plane),
            static_cast<D3D12_FORMAT_SUPPORT1>(D3D12_FORMAT_SUPPORT1_SHADER_LOAD|D3D12_FORMAT_SUPPORT1_RENDER_TARGET),
            "original UNORM/FP32 MRT format supports Load and matching render-target writes");
        D3D12_DESCRIPTOR_RANGE range={}; range.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        range.NumDescriptors=4; range.BaseShaderRegister=0; range.OffsetInDescriptorsFromTableStart=0;
        D3D12_ROOT_PARAMETER parameters[2]={};
        parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[0].DescriptorTable={1,&range}; parameters[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[1].Constants={0,0,2}; parameters[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        const D3D12_ROOT_SIGNATURE_DESC description={2,parameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        Com<ID3DBlob> serialized,error;
        material::status(D3D12SerializeRootSignature(&description,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error),
            "serialize private GPU row-normalization root signature");
        material::status(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root)),
            "create private GPU row-normalization root signature");
        const auto source=std::string(shader());
        const auto vs=vertex::compile(source,"vs","vs_5_0"),ps=vertex::compile(source,"ps","ps_5_0");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state={}; state.pRootSignature=root.Get();
        state.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; state.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
        state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; state.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        state.RasterizerState.DepthClipEnable=TRUE; state.BlendState.IndependentBlendEnable=TRUE;
        for(unsigned plane=0;plane<3;++plane) {
            auto& blend=state.BlendState.RenderTarget[plane]; blend.BlendEnable=FALSE;
            blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
            blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
            blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
            blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
            state.RTVFormats[plane]=config.format(plane);
        }
        state.DepthStencilState.DepthEnable=TRUE; state.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
        state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS; state.DepthStencilState.StencilEnable=FALSE;
        state.NumRenderTargets=3; state.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT;
        material::status(device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline)),
            "create no-blend three-MRT/D24-ALWAYS GPU normalization pipeline");
        D3D12_DESCRIPTOR_HEAP_DESC heap={}; heap.NumDescriptors=4; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        material::status(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&sources)),"own all four native source normalization SRVs");
        const auto stride=device->GetDescriptorHandleIncrementSize(heap.Type);
        auto handle=sources->GetCPUDescriptorHandleForHeapStart();
        for(unsigned plane=0;plane<4;++plane) {
            D3D12_SHADER_RESOURCE_VIEW_DESC view={};
            view.Format=plane==3?DXGI_FORMAT_R24_UNORM_X8_TYPELESS:config.format(plane);
            view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            view.Texture2D.MipLevels=1; view.Texture2D.PlaneSlice=0;
            device->CreateShaderResourceView(original.resource(plane),&view,handle); handle.ptr+=stride;
        }
    }
};

inline Result run(raster::NativeRaster& native,const ImpostorVertexWitness& witness,const AvatarSnapshot& source,bool floating=true)
{
    material::demand(witness.formatVersion==3&&witness.nativeRasterPolicy==2&&witness.nativeRasterViewport==0&&
        witness.census.simpleAttachmentDraws==0&&source.ready()&&source.draws().size()==witness.draws.size()&&
        source.vertices().size()==witness.vertices.size()&&source.indices()==witness.indices&&
        witness.extent.width>=1&&witness.extent.width<=512&&witness.extent.height>=1&&witness.extent.height<=512,
        "private diagnostic consumes complete mirrored body-only v3 depth source; no attachments or geometry MRT");
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=false;
    config.colorFormat=floating?DXGI_FORMAT_R32G32B32A32_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;
    AvatarGraphicsPipeline producer; std::string diagnostic;
    material::status(producer.create(native.device.Get(),config,source,&diagnostic,DXGI_FORMAT_D24_UNORM_S8_UINT,
        ImpostorSourceSamplingPolicy::CanonicalReference,0.f),diagnostic.empty()?"unchanged production material pipeline for separately mirrored fixture":diagnostic.c_str());
    material::demand(producer.sourceRasterGeometry(),"actual separately compiled production triangle GS retained");
    AvatarResourceSet resources;
    material::status(resources.create(native.device.Get(),source),"original owned CPU geometry and every original material mip");
    TerrainTargetSet original,normalized; const std::array<float,4> clear{};
    const auto width=witness.extent.width,height=witness.extent.height;
    material::status(original.prepare(native.device.Get(),config,width,height,DXGI_FORMAT_D24_UNORM_S8_UINT,&clear),
        "private mirrored source keeps actual original three-MRT/D24 formats");
    material::status(normalized.prepare(native.device.Get(),config,width,height,DXGI_FORMAT_D24_UNORM_S8_UINT,&clear),
        "private GPU-normalized destination has identical complete formats and extent");
    Pipeline normalizer(native.device.Get(),config,original);
    const auto bytes=vertex::constants(witness);
    auto constants=vertex::buffer(native.device.Get(),bytes.size(),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
    vertex::upload(constants.Get(),bytes.data(),bytes.size());
    CloudCommandContext commands;
    material::status(commands.create(native.device.Get(),native.queue.Get()),"own same-list source/normalizer submission and retirement fence");
    material::status(commands.begin(producer.pipeline(source.states()[0])),"begin original mirrored material draws");
    auto* list=commands.list();
    material::status(original.reserve(commands.fence(),commands.recordingValue()),"retain mirrored source until both GPU readbacks retire");
    material::status(normalized.reserve(commands.fence(),commands.recordingValue()),"retain normalized output until the same authoritative fence retires");
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE,3> rtvs{};
    for(unsigned plane=0;plane<3;++plane) {
        rtvs[plane]=original.rtv(plane); list->ClearRenderTargetView(rtvs[plane],clear.data(),0,nullptr);
    }
    auto dsv=original.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
    list->OMSetRenderTargets(3,rtvs.data(),FALSE,&dsv);
    list->SetGraphicsRootSignature(producer.root());
    material::demand(resources.recordUploads(list),"record immutable original source streams/textures without image imports");
    ID3D12DescriptorHeap* producerHeaps[]={resources.srvHeap(),resources.samplerHeap()}; list->SetDescriptorHeaps(2,producerHeaps);
    const D3D12_VIEWPORT viewport={0,0,float(width),float(height),0,1};
    const D3D12_RECT scissor={0,0,LONG(width),LONG(height)};
    list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
    for(std::size_t at=0;at<source.draws().size();++at) {
        const auto& draw=source.draws()[at]; const auto& state=source.states()[at];
        list->SetPipelineState(producer.pipeline(state)); const auto blend=avatarNativeBlendConstant(state);
        list->OMSetBlendFactor(blend.data());
        list->SetGraphicsRootConstantBufferView(AvatarGraphicsPipeline::constantRoot,
            constants->GetGPUVirtualAddress()+at*AvatarGraphicsPipeline::constantStride);
        list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::textureRoot,resources.srv(draw.textureIndex));
        list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::samplerRoot,resources.sampler(draw.samplerIndex));
        list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
    }
    for(unsigned plane=0;plane<4;++plane) helpers::base::transition(list,original.resource(plane),
        plane==3?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    helpers::Reads originalReads,normalizedReads;
    originalReads.record(native.device.Get(),list,{{original.resource(0),original.resource(1),original.resource(2)}},original.depth(),
        width,height,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    for(unsigned plane=0;plane<4;++plane) helpers::base::transition(list,original.resource(plane),
        D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    // Restore every destination sample with one-to-one integer loads. Its D24
    // write and UNORM round trips are measured by the caller, never assumed.
    for(unsigned plane=0;plane<3;++plane) {
        rtvs[plane]=normalized.rtv(plane); list->ClearRenderTargetView(rtvs[plane],clear.data(),0,nullptr);
    }
    dsv=normalized.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
    list->OMSetRenderTargets(3,rtvs.data(),FALSE,&dsv);
    list->SetGraphicsRootSignature(normalizer.root.Get()); list->SetPipelineState(normalizer.pipeline.Get());
    ID3D12DescriptorHeap* normalizeHeaps[]={normalizer.sources.Get()}; list->SetDescriptorHeaps(1,normalizeHeaps);
    list->SetGraphicsRootDescriptorTable(0,normalizer.sources->GetGPUDescriptorHandleForHeapStart());
    const std::array<std::uint32_t,2> sourceSize{{width,height}};
    list->SetGraphicsRoot32BitConstants(1,2,sourceSize.data(),0);
    list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); list->DrawInstanced(3,1,0,0);
    for(unsigned plane=0;plane<4;++plane) helpers::base::transition(list,normalized.resource(plane),
        plane==3?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    normalizedReads.record(native.device.Get(),list,{{normalized.resource(0),normalized.resource(1),normalized.resource(2)}},normalized.depth(),
        width,height,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    const auto submitted=commands.submit();
    if(FAILED(submitted)||FAILED(commands.wait(30000))) {
        std::cerr<<"FAIL: mirrored source/GPU normalization retirement uncertain; preserving every submitted owner\n"<<std::flush;
        ExitProcess(2);
    }
    Result result; result.rawMirror=originalReads.read(); result.normalized=normalizedReads.read();
    material::finite(result.rawMirror); material::finite(result.normalized); return result;
}
}
