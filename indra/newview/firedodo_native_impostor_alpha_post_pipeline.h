// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_impostor_material_source.h"
#include "firedodo_native_fullbright_scene.h"
#include "firedodo_native_impostor_geometry_metadata.h"

namespace firedodo_native
{
inline const std::string& nativeImpostorAlphaPostShader()
{
    static const std::string shader=[] {
        std::string canonical=nativeFullbrightShader();
        const std::string field="uint4 textureSwizzle;";
        canonical.replace(canonical.find(field),field.size(),field+" float4 waterPlane; float4 alphaSettings;");
        return std::string("#define ps firedodoCanonicalFullbrightPS\n#define vs firedodoCanonicalFullbrightVS\n")+canonical+R"(
#undef ps
#undef vs
struct AlphaPostVOut { float4 position:SV_Position;float2 uv:TEXCOORD0;float4 color:COLOR0;float3 eye:TEXCOORD1; };
AlphaPostVOut vs(VIn input) {
    VOut canonical=firedodoCanonicalFullbrightVS(input);AlphaPostVOut output;
    output.position=canonical.position;output.uv=canonical.uv;output.color=canonical.color;
    float4 position=float4(input.position,1);
    if(drawData.x>.5) position=mul(objectSkin(input.weights),position);
    output.eye=mul(modelView,position).xyz;return output;
}
struct ImpostorAlphaPostOutput { float4 color:SV_Target0;float4 geometry:SV_Target4; };
ImpostorAlphaPostOutput ps(AlphaPostVOut input,uint primitive:SV_PrimitiveID) {
    // Original raster derivatives must precede either family's discard.
    float2 gradient=float2(ddx_fine(input.position.z),ddy_fine(input.position.z));
    ImpostorAlphaPostOutput output;
    VOut canonical;canonical.position=input.position;canonical.uv=input.uv;canonical.color=input.color;
    if(alphaSettings.x>.5) output.color=firedodoCanonicalFullbrightPS(canonical);
    else {
        // Exact class2 alphaF FOR_IMPOSTOR path: raw tinted sRGB, final-alpha
        // discard, water clipping and the independent classic 1.1 scale.
        float side=dot(input.eye,waterPlane.xyz)+waterPlane.w;
        clip(alphaSettings.y>0?side:-side);
        float4 tap=diffuseMap.Sample(diffuseSampler,input.uv);
        tap=float4(swizzleValue(tap,textureSwizzle.x),swizzleValue(tap,textureSwizzle.y),
            swizzleValue(tap,textureSwizzle.z),swizzleValue(tap,textureSwizzle.w));
        float alpha=tap.a*input.color.a;clip(alpha-drawData.z);
        output.color=max(float4(tap.rgb*input.color.rgb*(alphaSettings.z>.5?1.1:1),alpha),0);
    }
    uint first=(uint)drawData.w,triangleId=first+primitive;
    bool valid=all(isfinite(gradient))&&isfinite(input.position.z)&&input.position.z>=0&&input.position.z<=1&&first>=1&&triangleId>=first&&triangleId<=16777216;
    output.geometry=valid?float4(gradient,(float)triangleId,1):float4(0,0,0,0);return output;
}
)";
    }();
    return shader;
}

// Source-only ordinary FOR_IMPOSTOR/fullbright alpha owner. Main-scene alpha
// lighting and target contracts stay unchanged. Actual per-draw RGBA blending
// rounds directly into source RGBA8 and shares the common source D24/metadata.
class ImpostorMaterialAlphaPipeline
{
    template<class T>using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12DescriptorHeap> mSrv,mSampler;
    Com<ID3D12Resource> mVertices,mIndices,mConstants,mSkin;
    Com<ID3DBlob> mPixel;
    std::vector<Com<ID3D12PipelineState>> mPipelines;
    std::vector<SkyTextureUpload> mTextures;
    std::vector<FullbrightDraw> mDraws;
    std::vector<UINT64> mSkinOffsets;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};D3D12_INDEX_BUFFER_VIEW mIndexView{};
    UINT mSrvStride=0,mSamplerStride=0;bool mUploaded=false,mCreated=false;
    static constexpr unsigned constantWords=56,constantStride=256;
    static HRESULT upload(ID3D12Device* device,const void* data,std::size_t bytes,Com<ID3D12Resource>& output) {
        if(!device || !data || !bytes)return E_INVALIDARG;
        D3D12_HEAP_PROPERTIES heap={};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc={};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=bytes;
        desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output));if(FAILED(hr))return hr;
        void* mapped=nullptr;const D3D12_RANGE empty={0,0};hr=output->Map(0,&empty,&mapped);if(FAILED(hr))return hr;
        std::memcpy(mapped,data,bytes);output->Unmap(0,nullptr);return S_OK;
    }
public:
    HRESULT create(ID3D12Device* device,const ImpostorMaterialSourcePacket& source,unsigned sweep,std::string* diagnostic=nullptr) {
        if(diagnostic)diagnostic->clear();if(mCreated || mRoot)return E_UNEXPECTED;
        if(!device || sweep>=2 || !source.valid())return E_INVALIDARG;
        if(!source.alphaPost[sweep].snapshot.ready()){mCreated=true;return S_OK;}
        const auto& post=source.alphaPost[sweep];const auto& snapshot=post.snapshot;
        Com<ID3DBlob> vertex,pixel,errors,serialized;const auto& shader=nativeImpostorAlphaPostShader();
        const auto report=[&](HRESULT hr){if(FAILED(hr)&&diagnostic&&errors)diagnostic->assign(static_cast<const char*>(errors->GetBufferPointer()),errors->GetBufferSize());return hr;};
        HRESULT hr=D3DCompile(shader.data(),shader.size(),"native-impostor-alpha-post",nullptr,nullptr,"vs","vs_5_1",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&errors);if(FAILED(hr))return report(hr);
        errors.Reset();hr=D3DCompile(shader.data(),shader.size(),"native-impostor-alpha-post",nullptr,nullptr,"ps","ps_5_1",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&errors);if(FAILED(hr))return report(hr);
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0}};
        D3D12_ROOT_PARAMETER roots[4]={};roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;roots[0].Descriptor={0,0};roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        for(unsigned at=0;at<2;++at){roots[at+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;roots[at+1].DescriptorTable={1,&ranges[at]};roots[at+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;}
        roots[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;roots[3].Descriptor={1,0};roots[3].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        const D3D12_ROOT_SIGNATURE_DESC root={4,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&errors);if(FAILED(hr))return report(hr);
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));if(FAILED(hr))return hr;
        const D3D12_INPUT_ELEMENT_DESC elements[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(FullbrightVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(FullbrightVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(FullbrightVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(FullbrightVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=true;
        for(const auto& captured:snapshot.states()) {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={};desc.pRootSignature=mRoot.Get();desc.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};desc.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
            desc.InputLayout={elements,4};desc.SampleMask=UINT_MAX;desc.SampleDesc.Count=1;desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;desc.RasterizerState.DepthClipEnable=TRUE;
            desc.RasterizerState.CullMode=!captured.cullEnabled?D3D12_CULL_MODE_NONE:captured.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
            desc.RasterizerState.FrontCounterClockwise=captured.frontFace!=0x0901?TRUE:FALSE;
            desc.BlendState.IndependentBlendEnable=TRUE;desc.NumRenderTargets=5;
            for(unsigned plane=0;plane<5;++plane){auto& blend=desc.BlendState.RenderTarget[plane];blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.RenderTargetWriteMask=0;desc.RTVFormats[plane]=plane<4?config.format(plane):impostorGeometryMetadataFormat;}
            auto& color=desc.BlendState.RenderTarget[0];color.BlendEnable=captured.blendEnabled; color.SrcBlend=D3D12_BLEND_SRC_ALPHA;color.DestBlend=D3D12_BLEND_INV_SRC_ALPHA;
            color.SrcBlendAlpha=D3D12_BLEND_ZERO;color.DestBlendAlpha=D3D12_BLEND_INV_SRC_ALPHA;color.RenderTargetWriteMask=captured.colorWriteMask;
            desc.BlendState.RenderTarget[4].RenderTargetWriteMask=captured.depthWrite?D3D12_COLOR_WRITE_ENABLE_ALL:0;
            desc.DepthStencilState.DepthEnable=TRUE;desc.DepthStencilState.DepthWriteMask=captured.depthWrite?D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;desc.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;desc.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT;
            Com<ID3D12PipelineState> pipeline;hr=device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pipeline));if(FAILED(hr))return hr;mPipelines.push_back(std::move(pipeline));
        }
        hr=upload(device,snapshot.vertices().data(),snapshot.vertices().size()*sizeof(FullbrightVertex),mVertices);if(FAILED(hr))return hr;
        hr=upload(device,snapshot.indices().data(),snapshot.indices().size()*sizeof(std::uint32_t),mIndices);if(FAILED(hr))return hr;
        mVertexView={mVertices->GetGPUVirtualAddress(),static_cast<UINT>(snapshot.vertices().size()*sizeof(FullbrightVertex)),sizeof(FullbrightVertex)};
        mIndexView={mIndices->GetGPUVirtualAddress(),static_cast<UINT>(snapshot.indices().size()*sizeof(std::uint32_t)),DXGI_FORMAT_R32_UINT};
        std::vector<std::array<float,12>> joints{{{1,0,0,0,0,1,0,0,0,0,1,0}}};
        std::vector<std::uint8_t> constants(snapshot.draws().size()*constantStride,0);
        for(std::size_t at=0;at<snapshot.draws().size();++at) {
            const auto& draw=snapshot.draws()[at];const auto& pose=post.view.matrices[at];const auto& state=snapshot.states()[at];
            mSkinOffsets.push_back(draw.skinned?joints.size()*sizeof(joints[0]):0);if(draw.skinned)joints.insert(joints.end(),pose.skin.joints.begin(),pose.skin.joints.end());
            std::array<float,constantWords> data{};std::copy(pose.modelViewProjection.begin(),pose.modelViewProjection.end(),data.begin());for(unsigned lane=0;lane<4;++lane)data[4+lane]=-data[4+lane];
            std::copy(pose.modelView.begin(),pose.modelView.end(),data.begin()+16);std::copy_n(draw.textureMatrix.begin(),8,data.begin()+32);
            data[40]=draw.skinned?1.f:0.f;data[41]=state.alphaMask?1.f:0.f;data[42]=state.minimumAlpha;const auto base=source.alphaTriangleBase(sweep,at);if(!base)return E_INVALIDARG;data[43]=static_cast<float>(base);
            std::array<std::uint32_t,4> swizzle{};for(unsigned lane=0;lane<4;++lane){const auto value=state.textureSwizzle[lane];swizzle[lane]=value==0?4:value==1?5:value-6403;}
            std::memcpy(data.data()+44,swizzle.data(),sizeof(swizzle));
            const auto& parameters=post.draws[at].parameters;std::copy(parameters.waterPlane.begin(),parameters.waterPlane.end(),data.begin()+48);
            data[52]=parameters.mode==ImpostorAlphaPostMode::Fullbright?1.f:0.f;data[53]=parameters.waterSign;data[54]=parameters.classicMode>0?1.f:0.f;data[55]=parameters.mirrorFlag;
            std::memcpy(constants.data()+at*constantStride,data.data(),sizeof(data));
        }
        hr=upload(device,joints.data(),joints.size()*sizeof(joints[0]),mSkin);if(FAILED(hr))return hr;
        hr=upload(device,constants.data(),constants.size(),mConstants);if(FAILED(hr))return hr;
        mTextures.resize(snapshot.textures().size());for(std::size_t at=0;at<mTextures.size();++at){hr=mTextures[at].create(device,snapshot.textures()[at]);if(FAILED(hr))return hr;}
        D3D12_DESCRIPTOR_HEAP_DESC heap={};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;heap.NumDescriptors=static_cast<UINT>(mTextures.size());heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mSrv));if(FAILED(hr))return hr;
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;heap.NumDescriptors=static_cast<UINT>(snapshot.samplerTextureIndices().size());hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mSampler));if(FAILED(hr))return hr;
        mSrvStride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);mSamplerStride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        auto srv=mSrv->GetCPUDescriptorHandleForHeapStart();for(const auto& texture:mTextures){device->CreateShaderResourceView(texture.texture.Get(),&texture.srv,srv);srv.ptr+=mSrvStride;}
        auto sampler=mSampler->GetCPUDescriptorHandleForHeapStart();for(auto index:snapshot.samplerTextureIndices()){device->CreateSampler(&mTextures[index].sampler,sampler);sampler.ptr+=mSamplerStride;}
        mDraws=snapshot.draws();mPixel=std::move(pixel);mCreated=true;return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list) {
        return recordRange(list,0,mDraws.size());
    }
    HRESULT recordRange(ID3D12GraphicsCommandList* list,std::size_t first,std::size_t count) {
        if(!mCreated || !list)return E_UNEXPECTED;
        if(first>mDraws.size() || count>mDraws.size()-first)return E_INVALIDARG;if(!count)return S_OK;
        if(!mUploaded){for(const auto& image:mTextures)if(!image.record(list))return E_UNEXPECTED;mUploaded=true;}
        list->IASetVertexBuffers(0,1,&mVertexView);list->IASetIndexBuffer(&mIndexView);list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D12DescriptorHeap* heaps[]={mSrv.Get(),mSampler.Get()};list->SetDescriptorHeaps(2,heaps);list->SetGraphicsRootSignature(mRoot.Get());
        for(std::size_t at=first;at<first+count;++at){const auto& draw=mDraws[at];list->SetPipelineState(mPipelines[at].Get());list->SetGraphicsRootConstantBufferView(0,mConstants->GetGPUVirtualAddress()+at*constantStride);
            auto image=mSrv->GetGPUDescriptorHandleForHeapStart();image.ptr+=UINT64(draw.textureIndex)*mSrvStride;auto sampler=mSampler->GetGPUDescriptorHandleForHeapStart();sampler.ptr+=UINT64(draw.samplerIndex)*mSamplerStride;
            list->SetGraphicsRootDescriptorTable(1,image);list->SetGraphicsRootDescriptorTable(2,sampler);list->SetGraphicsRootShaderResourceView(3,mSkin->GetGPUVirtualAddress()+mSkinOffsets[at]);list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);}
        return S_OK;
    }
    void retireUploads(){for(auto& image:mTextures)image.staging.Reset();}
    ID3DBlob* pixelShaderBytecode() const{return mPixel.Get();}
};
}
