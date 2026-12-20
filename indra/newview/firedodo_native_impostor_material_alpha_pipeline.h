// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_impostor_material_source.h"
#include "firedodo_native_impostor_material_alpha_shader.h"
#include "firedodo_native_legacy_alpha_resources.h"
#include "firedodo_native_pbr_alpha_resources.h"
#include "firedodo_native_impostor_geometry_metadata.h"
#include "firedodo_native_impostor_completed_receiver.h"
#include <type_traits>

namespace firedodo_native
{
inline TerrainPbrLightingSnapshot impostorMaterialAlphaLookup(const ImpostorMaterialAlphaLighting& input,Id frame)
{
    if(input.modern())return input.modernPbr;
    TerrainPbrLightingSnapshot result;result.frame=frame;result.brdf=input.brdf;result.legacyLightFunc=input.legacyLightFunc;
    result.environmentTransform=input.environmentTransform;result.probesEnabled=true;
    WaterProbeMip mip;mip.width=mip.height=64;mip.rgba.reserve(64u*64u*6u*4u);
    for(const auto& face:input.skyFaces)for(auto byte:face.mips[0].bytes)mip.rgba.push_back(float(byte)/255.f);
    result.radiance.capture(frame,input.skyFaces[0].revision,input.skyFaces[0].resource,1,{mip});
    result.irradiance=result.radiance;return result;
}
template<bool Pbr,class Draw>
std::array<float,Pbr?352:284> impostorMaterialAlphaConstants(const Draw& draw,const GrassDrawMatrices& matrices,
    const ImpostorMaterialAlphaLighting& input,const TerrainPbrLightingSnapshot& lookup,std::uint32_t triangle)
{
    std::array<float,Pbr?352:284> data{};const auto& lighting=input.lighting;
    const auto* atmosphere=&input.atmosphere;const auto* pbr=&lookup;const auto* lights=&draw.lights;
    if constexpr(Pbr) {
            std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),data.begin());
            std::copy(matrices.modelView.begin(),matrices.modelView.end(),data.begin()+16);
            std::copy(matrices.normalTransform.begin(),matrices.normalTransform.end(),data.begin()+32);
            std::copy(draw.textureMatrix.begin(),draw.textureMatrix.end(),data.begin()+44);
            for(unsigned role=0;role<4;++role)
                std::copy(draw.material.textureTransforms[role].begin(),draw.material.textureTransforms[role].end(),
                    data.begin()+60+role*8);
            data[92]=draw.material.metallicFactor; data[93]=draw.material.roughnessFactor;
            data[94]=draw.material.minimumAlpha; data[95]=draw.material.emissiveEnabled?1.f:0.f;
            std::copy(draw.material.emissiveColor.begin(),draw.material.emissiveColor.end(),data.begin()+96);
            data[99]=draw.material.normalScale;
            std::memcpy(data.data()+100,draw.samplerIndices.data(),sizeof(draw.samplerIndices));
            std::array<std::uint32_t,16> swizzle{};
            for(unsigned role=0;role<4;++role) for(unsigned channel=0;channel<4;++channel) {
                const auto selector=draw.material.textureSwizzles[role][channel];
                swizzle[role*4+channel]=selector==0?4:selector==1?5:selector-6403;
            }
            std::memcpy(data.data()+104,swizzle.data(),sizeof(swizzle));
            data[120]=draw.skinned?1.f:0.f; data[121]=lights?1.f:0.f;
            data[122]=atmosphere?1.f:0.f; data[123]=input.nativeInputs.completedSpatial()?2.f:pbr->probesEnabled?1.f:0.f;
            std::copy(draw.state.waterPlane.begin(),draw.state.waterPlane.end(),data.begin()+124);
            data[128]=draw.state.waterSign; data[129]=draw.material.alphaMask?1.f:0.f;
            std::copy(lighting.lightDirection.begin(),lighting.lightDirection.end(),data.begin()+132); data[135]=lighting.preExposure;
            std::copy(lighting.sunlight.begin(),lighting.sunlight.end(),data.begin()+136); data[139]=lighting.classicMode;
            std::copy(lighting.ambient.begin(),lighting.ambient.end(),data.begin()+140); data[143]=lighting.skyAmbientScale;
            std::copy(lighting.lightNorm.begin(),lighting.lightNorm.end(),data.begin()+144); data[147]=lighting.skySunlightScale;
            std::copy(lighting.blueDensity.begin(),lighting.blueDensity.end(),data.begin()+148); data[151]=lighting.cloudShadow;
            data[152]=lighting.hazeDensity; data[153]=lighting.densityMultiplier; data[154]=lighting.maxY;
            if(atmosphere) {
                data[155]=atmosphere->distanceMultiplier;
                std::copy(atmosphere->blueHorizon.begin(),atmosphere->blueHorizon.end(),data.begin()+156); data[159]=atmosphere->hazeHorizon;
                std::copy(atmosphere->glow.begin(),atmosphere->glow.end(),data.begin()+160); data[163]=atmosphere->sunMoonGlowFactor;
                std::copy(atmosphere->waterFogColor.begin(),atmosphere->waterFogColor.end(),data.begin()+164);
                data[168]=atmosphere->waterFogDensity; data[169]=atmosphere->waterFogKS; data[170]=atmosphere->skyHdrScale;
            }
            if(pbr) {
                for(unsigned row=0;row<3;++row)
                    std::copy(pbr->environmentTransform.begin()+row*3,pbr->environmentTransform.begin()+row*3+3,data.begin()+172+row*4);
                data[175]=pbr->maxProbeLod; data[179]=pbr->radianceScale; data[183]=pbr->irradianceScale;
                std::copy(pbr->defaultProbeCenterEye.begin(),pbr->defaultProbeCenterEye.end(),data.begin()+184); data[187]=pbr->defaultProbeRadius;
            }
            if(lights) {
                std::memcpy(data.data()+188,lights->position.data(),sizeof(lights->position));
                std::memcpy(data.data()+220,lights->direction.data(),sizeof(lights->direction));
                std::memcpy(data.data()+252,lights->attenuation.data(),sizeof(lights->attenuation));
                std::memcpy(data.data()+284,lights->diffuse.data(),sizeof(lights->diffuse));
                for(unsigned light=0;light<8;++light)
                    std::copy(lights->deferredAttenuation[light].begin(),lights->deferredAttenuation[light].end(),data.begin()+316+light*4);
            }
    } else {
            std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),data.begin());
            std::copy(matrices.modelView.begin(),matrices.modelView.end(),data.begin()+16);
            std::copy(matrices.normalTransform.begin(),matrices.normalTransform.end(),data.begin()+32);
            std::copy(draw.textureMatrix.begin(),draw.textureMatrix.end(),data.begin()+44);
            std::copy(draw.material.specularColor.begin(),draw.material.specularColor.end(),data.begin()+60);
            data[64]=draw.material.envIntensity; data[65]=draw.material.emissiveBrightness;
            data[66]=draw.skinned?1.f:0.f; data[67]=lights?1.f:0.f;
            data[68]=draw.material.hasNormalMap?1.f:0.f; data[69]=draw.material.hasSpecularMap?1.f:0.f;
            data[70]=atmosphere?1.f:0.f; data[71]=input.nativeInputs.completedSpatial()?2.f:pbr && pbr->probesEnabled?1.f:0.f;
            std::array<std::uint32_t,4> indices{{draw.samplerIndices[0],draw.samplerIndices[1],draw.samplerIndices[2],0}};
            std::memcpy(data.data()+72,indices.data(),sizeof(indices));
            std::array<std::uint32_t,12> swizzle{};
            for(unsigned role=0;role<3;++role) for(unsigned channel=0;channel<4;++channel) {
                const auto selector=draw.material.textureSwizzles[role][channel];
                swizzle[role*4+channel]=selector==0?4:selector==1?5:selector-6403;
            }
            std::memcpy(data.data()+76,swizzle.data(),sizeof(swizzle));
            std::copy(draw.state.waterPlane.begin(),draw.state.waterPlane.end(),data.begin()+88);
            data[92]=draw.state.waterSign; data[93]=pbr && pbr->hasLegacyLightFunc()?1.f:0.f;
            std::copy(lighting.lightDirection.begin(),lighting.lightDirection.end(),data.begin()+96); data[99]=lighting.preExposure;
            std::copy(lighting.sunlight.begin(),lighting.sunlight.end(),data.begin()+100); data[103]=lighting.classicMode;
            std::copy(lighting.ambient.begin(),lighting.ambient.end(),data.begin()+104); data[107]=lighting.skyAmbientScale;
            std::copy(lighting.lightNorm.begin(),lighting.lightNorm.end(),data.begin()+108); data[111]=lighting.skySunlightScale;
            std::copy(lighting.blueDensity.begin(),lighting.blueDensity.end(),data.begin()+112); data[115]=lighting.cloudShadow;
            data[116]=lighting.hazeDensity; data[117]=lighting.densityMultiplier; data[118]=lighting.maxY;
            if(atmosphere) {
                data[119]=atmosphere->distanceMultiplier;
                std::copy(atmosphere->blueHorizon.begin(),atmosphere->blueHorizon.end(),data.begin()+120); data[123]=atmosphere->hazeHorizon;
                std::copy(atmosphere->glow.begin(),atmosphere->glow.end(),data.begin()+124); data[127]=atmosphere->sunMoonGlowFactor;
                std::copy(atmosphere->waterFogColor.begin(),atmosphere->waterFogColor.end(),data.begin()+128);
                data[132]=atmosphere->waterFogDensity; data[133]=atmosphere->waterFogKS; data[134]=atmosphere->skyHdrScale;
            }
            if(pbr) {
                for(unsigned row=0;row<3;++row)
                    std::copy(pbr->environmentTransform.begin()+row*3,pbr->environmentTransform.begin()+row*3+3,data.begin()+136+row*4);
                data[139]=pbr->maxProbeLod; data[143]=pbr->radianceScale; data[147]=pbr->irradianceScale;
                std::copy(pbr->defaultProbeCenterEye.begin(),pbr->defaultProbeCenterEye.end(),data.begin()+148); data[151]=pbr->defaultProbeRadius;
            }
            if(lights) {
                std::memcpy(data.data()+152,lights->position.data(),sizeof(lights->position));
                std::memcpy(data.data()+184,lights->direction.data(),sizeof(lights->direction));
                std::memcpy(data.data()+216,lights->attenuation.data(),sizeof(lights->attenuation));
                std::memcpy(data.data()+248,lights->diffuse.data(),sizeof(lights->diffuse));
            }
    }
    // Source raster uses the original GL lower-left projection convention.
    for(unsigned lane=0;lane<4;++lane)data[4+lane]=-data[4+lane];
    constexpr unsigned metadata=Pbr?348:280;data[metadata]=float(triangle);data[metadata+1]=input.reflectionProbeAmbiance;
    return data;
}
template<bool Pbr>
class ImpostorMaterialLitAlphaPipeline
{
    template<class T>using Com=Microsoft::WRL::ComPtr<T>;
    using Resources=std::conditional_t<Pbr,PbrAlphaResourceSet,LegacyAlphaResourceSet>;
    using Draw=std::conditional_t<Pbr,PbrAlphaDraw,LegacyAlphaDraw>;
    Resources mResources;
    Com<ID3D12RootSignature> mRoot;Com<ID3D12Resource> mConstants,mSkin;Com<ID3DBlob> mPixel;
    std::vector<Com<ID3D12PipelineState>> mPipelines;std::vector<UINT64> mSkinOffsets;std::vector<Draw> mDraws;
    bool mCreated=false;
    bool mNativeDefaults=false,mCompletedSpatial=false;
    unsigned mDefaultProbeUploads=0;
    static constexpr unsigned constantStride=Pbr?1536:1280;
    static HRESULT upload(ID3D12Device* device,const void* data,std::size_t bytes,Com<ID3D12Resource>& output) {
        D3D12_HEAP_PROPERTIES heap={};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc={};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=bytes;desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        auto hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output));if(FAILED(hr))return hr;
        void* mapped=nullptr;const D3D12_RANGE empty={0,0};hr=output->Map(0,&empty,&mapped);if(FAILED(hr))return hr;
        std::memcpy(mapped,data,bytes);output->Unmap(0,nullptr);return S_OK;
    }
public:
    HRESULT create(ID3D12Device* device,const ImpostorMaterialSourcePacket& source,unsigned sweep,std::string* diagnostic=nullptr,
        std::shared_ptr<NativeOrdinaryProbeResources> ordinaryProbes={}) {
        if(diagnostic)diagnostic->clear();if(mCreated || mRoot)return E_UNEXPECTED;
        if(!device || sweep>=2 || !source.valid())return E_INVALIDARG;
        const auto& post=source.alphaPost[sweep];
        const auto& snapshot=[&]() -> const auto& {if constexpr(Pbr)return post.pbr;else return post.legacy;}();
        const auto& view=Pbr?post.pbrView:post.legacyView;
        if(!snapshot.ready()){mCreated=true;return S_OK;}
        const bool modern=post.litInputs.modern();
        const bool spatial=post.litInputs.nativeInputs.completedSpatial();
        const auto* nativeDefaults=post.litInputs.nativeInputs.gpuInputs();
        if(modern && (!post.litInputs.validFor(snapshot.identity().frame) || !nativeDefaults ||
            !nativeDefaults->matchesDevice(device) || !nativeDefaults->matches(post.litInputs.nativeInputs.metadata()))) {
            if(diagnostic)*diagnostic="material-alpha-native-default-source-device-or-publication";
            return E_INVALIDARG;
        }
        if(spatial!=bool(ordinaryProbes) || (spatial && !impostorCompletedProbeResourcesMatch(
            post.litInputs.nativeInputs,ordinaryProbes,device,snapshot.identity().frame,&post.litInputs.modernPbr)))return E_INVALIDARG;
        const auto& shader=Pbr?nativeImpostorPbrAlphaShader(modern,spatial):nativeImpostorLegacyAlphaShader(modern,spatial);
        Com<ID3DBlob> vertex,pixel,error,serialized;
        const auto fail=[&](HRESULT hr){if(FAILED(hr)&&diagnostic&&error)diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());return hr;};
        auto hr=D3DCompile(shader.data(),shader.size(),"native-impostor-material-alpha",nullptr,nullptr,"vs","vs_5_1",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);if(FAILED(hr))return fail(hr);
        error.Reset();hr=D3DCompile(shader.data(),shader.size(),"native-impostor-material-alpha",nullptr,nullptr,"ps","ps_5_1",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);if(FAILED(hr))return fail(hr);
        D3D12_DESCRIPTOR_RANGE ranges[3]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,Pbr?7u:6u,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,512,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,3,Pbr?12u:13u,0,0}};
        D3D12_ROOT_PARAMETER roots[5]={};roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;roots[0].Descriptor={0,0};roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        for(unsigned at=0;at<2;++at){roots[at+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;roots[at+1].DescriptorTable={1,&ranges[at]};roots[at+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;}
        roots[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;roots[3].Descriptor={Pbr?7u:6u,0};roots[3].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        roots[4].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;roots[4].DescriptorTable={1,&ranges[2]};roots[4].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        const auto lookup=impostorMaterialAlphaLookup(post.litInputs,snapshot.identity().frame);
        D3D12_STATIC_SAMPLER_DESC samplers[2]={};
        samplers[0].Filter=D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;samplers[0].AddressU=samplers[0].AddressV=samplers[0].AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[0].ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;samplers[0].MaxLOD=0;samplers[0].ShaderRegister=512;samplers[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        if(modern) {
            samplers[0].Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            samplers[0].MaxLOD=D3D12_FLOAT32_MAX;samplers[0].ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
            samplers[0].MaxAnisotropy=1;
        }
        samplers[1]=samplers[0];samplers[1].ShaderRegister=513;
        if constexpr(Pbr){const auto& lut=post.litInputs.brdfInput();samplers[1].Filter=skyTextureNativeFilter(lut.filter);
            const auto wrap=[](SkyTextureWrap value){return value==SkyTextureWrap::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:value==SkyTextureWrap::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:D3D12_TEXTURE_ADDRESS_MODE_CLAMP;};
            samplers[1].AddressU=wrap(lut.u);samplers[1].AddressV=wrap(lut.v);samplers[1].MaxLOD=skyTextureNativeMaxLOD(lut.filter,lut.mips.size());
        } else {
            samplers[1].Filter=D3D12_FILTER_MIN_POINT_MAG_LINEAR_MIP_POINT;
            // GL MAX_LEVEL=0 restricts the resource, not min/mag selection.
            // D3D Functional Spec 7.18.11 selects min/mag after sampler LOD
            // clamping: MaxLOD=0 would incorrectly force MAG_LINEAR here.
            // The owned lookup resource/SRV still expose only mip zero.
            samplers[1].MaxLOD=D3D12_FLOAT32_MAX;
        }
        const D3D12_ROOT_SIGNATURE_DESC root={spatial?5u:4u,roots,2,samplers,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset();hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);if(FAILED(hr))return fail(hr);
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));if(FAILED(hr))return hr;
        const D3D12_INPUT_ELEMENT_DESC legacyElements[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,UINT(offsetof(LegacyMaterialVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,UINT(offsetof(LegacyMaterialVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,UINT(offsetof(LegacyMaterialVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,UINT(offsetof(LegacyMaterialVertex,uv)+8),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",2,DXGI_FORMAT_R32G32_FLOAT,0,UINT(offsetof(LegacyMaterialVertex,uv)+16),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,UINT(offsetof(LegacyMaterialVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TANGENT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,UINT(offsetof(LegacyMaterialVertex,tangent)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,UINT(offsetof(LegacyMaterialVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        const D3D12_INPUT_ELEMENT_DESC pbrElements[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,UINT(offsetof(PbrMeshVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,UINT(offsetof(PbrMeshVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,UINT(offsetof(PbrMeshVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,UINT(offsetof(PbrMeshVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TANGENT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,UINT(offsetof(PbrMeshVertex,tangent)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,UINT(offsetof(PbrMeshVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=true;
        for(const auto& draw:snapshot.draws()) {
            const auto& state=draw.state;D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={};desc.pRootSignature=mRoot.Get();
            desc.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};desc.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
            desc.InputLayout=Pbr?D3D12_INPUT_LAYOUT_DESC{pbrElements,6}:D3D12_INPUT_LAYOUT_DESC{legacyElements,8};
            desc.SampleMask=UINT_MAX;desc.SampleDesc.Count=1;desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;desc.RasterizerState.DepthClipEnable=TRUE;desc.RasterizerState.FrontCounterClockwise=FALSE;
            desc.RasterizerState.CullMode=state.cullMode==AlphaBlendCullMode::None?D3D12_CULL_MODE_NONE:state.cullMode==AlphaBlendCullMode::Back?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
            desc.BlendState.IndependentBlendEnable=TRUE;desc.NumRenderTargets=5;
            for(unsigned plane=0;plane<5;++plane){auto& blend=desc.BlendState.RenderTarget[plane];blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
                blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.RenderTargetWriteMask=0;desc.RTVFormats[plane]=plane<4?config.format(plane):impostorGeometryMetadataFormat;}
            auto& color=desc.BlendState.RenderTarget[0];color.BlendEnable=TRUE;color.SrcBlend=D3D12_BLEND_SRC_ALPHA;color.DestBlend=D3D12_BLEND_INV_SRC_ALPHA;
            color.SrcBlendAlpha=D3D12_BLEND_ZERO;color.DestBlendAlpha=D3D12_BLEND_INV_SRC_ALPHA;color.RenderTargetWriteMask=15;
            desc.BlendState.RenderTarget[4].RenderTargetWriteMask=state.depthWrite?15:0;
            desc.DepthStencilState.DepthEnable=TRUE;desc.DepthStencilState.DepthWriteMask=state.depthWrite?D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
            desc.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;desc.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT;
            Com<ID3D12PipelineState> pipeline;hr=device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pipeline));if(FAILED(hr))return hr;mPipelines.push_back(std::move(pipeline));
        }
        hr=mResources.create(device,snapshot,&lookup,nullptr,nullptr,nullptr,spatial?nullptr:nativeDefaults,ordinaryProbes);
        if(FAILED(hr))return hr;
        mNativeDefaults=mResources.nativeDefaultProbes();mDefaultProbeUploads=mResources.defaultProbeUploadCount();
        if(modern && (!mNativeDefaults || mDefaultProbeUploads))return E_INVALIDARG;
        std::vector<std::uint8_t> constants(snapshot.draws().size()*constantStride,0);
        std::vector<std::array<float,12>> joints{{{1,0,0,0,0,1,0,0,0,0,1,0}}};
        for(std::size_t at=0;at<snapshot.draws().size();++at) {
            std::uint32_t triangle=0;for(std::size_t event=0;event<post.runCount();++event){const auto e=post.event(event);
                if(e.bank==(Pbr?ImpostorMaterialAlphaBank::Pbr:ImpostorMaterialAlphaBank::Legacy) && e.draw==at){triangle=source.alphaEventTriangleBase(sweep,event);break;}}
            if(!triangle)return E_INVALIDARG;
            const auto data=impostorMaterialAlphaConstants<Pbr>(snapshot.draws()[at],view.matrices[at],post.litInputs,lookup,triangle);
            std::memcpy(constants.data()+at*constantStride,data.data(),sizeof(data));
            mSkinOffsets.push_back(view.matrices[at].skin.joints.empty()?0:joints.size()*sizeof(joints[0]));
            joints.insert(joints.end(),view.matrices[at].skin.joints.begin(),view.matrices[at].skin.joints.end());
        }
        hr=upload(device,constants.data(),constants.size(),mConstants);if(FAILED(hr))return hr;
        hr=upload(device,joints.data(),joints.size()*sizeof(joints[0]),mSkin);if(FAILED(hr))return hr;
        mDraws=snapshot.draws();mPixel=std::move(pixel);mCompletedSpatial=spatial;mCreated=true;return S_OK;
    }
    HRESULT recordDraw(ID3D12GraphicsCommandList* list,std::size_t at) {
        if(!mCreated || !list || at>=mDraws.size() || !mResources.recordUploads(list))return E_UNEXPECTED;
        ID3D12DescriptorHeap* heaps[]={mResources.srvHeap(),mResources.samplerHeap()};list->SetDescriptorHeaps(2,heaps);list->SetGraphicsRootSignature(mRoot.Get());
        list->SetPipelineState(mPipelines[at].Get());list->SetGraphicsRootConstantBufferView(0,mConstants->GetGPUVirtualAddress()+at*constantStride);
        list->SetGraphicsRootDescriptorTable(1,mResources.srv(UINT(at)));list->SetGraphicsRootDescriptorTable(2,mResources.sampler());
        list->SetGraphicsRootShaderResourceView(3,mSkin->GetGPUVirtualAddress()+mSkinOffsets[at]);
        if(mCompletedSpatial)list->SetGraphicsRootDescriptorTable(4,mResources.spatialSrv());
        const auto& draw=mDraws[at];
        list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);return S_OK;
    }
    void retireUploads(){mResources.retireUploads();}
    // Only the owning source recorder calls this after its authoritative fence.
    // Canonical pixels, PSOs, bytecode and value-only binding evidence remain.
    void retireNativeProbeInputs(){if(mNativeDefaults)mResources=Resources{};}
    bool nativeDefaultProbes() const{return mCreated && mNativeDefaults;}
    bool completedSpatialProbes() const{return mCreated && mCompletedSpatial;}
    unsigned defaultProbeUploadCount() const{return mDefaultProbeUploads;}
    ID3DBlob* pixelShaderBytecode() const{return mPixel.Get();}
};
}
