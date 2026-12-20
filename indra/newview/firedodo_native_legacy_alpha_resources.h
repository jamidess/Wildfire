// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_legacy_alpha.h"
#include "firedodo_native_sky_upload.h"
#include "firedodo_native_water_probe_resources.h"
#include "firedodo_native_reflection_probe_cube_input.h"
#include "firedodo_native_directional_shadow_forward.h"
#include "firedodo_native_ssr_resources.h"
#include "firedodo_native_pbr_probe_resources.h"
#include "firedodo_native_probe_ordinary_receiver.h"

#include <climits>
#include <memory>

namespace firedodo_native
{
class LegacyAlphaResourceSet
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mVertices,mIndices;
    Com<ID3D12DescriptorHeap> mSrvHeap,mSamplerHeap;
    std::vector<SkyTextureUpload> mTextures;
    SkyTextureUpload mLightFunc;
    // The native alternative owns the same two ordinary forward bindings;
    // material/LUT/shadow/SSR resources and shader interpretation stay intact.
    ReflectionProbeCubeInput mRadiance,mIrradiance;
    std::shared_ptr<const SsrSceneHistory> mSsrHistory;
    std::unique_ptr<PbrProbeResources> mSpatialProbes;
    std::shared_ptr<NativeOrdinaryProbeResources> mOrdinaryProbes;
    std::uint32_t mSpatialProbeLevel=0;
    std::size_t mSpatialInfluences=0,mSpatialIrradianceCubes=0,mSpatialLocalRadianceCubes=0;
    std::array<Com<ID3D12Resource>,4> mShadowMaps;
    bool mHasLightFunc=false,mHasProbes=false,mHasIrradiance=false;
    std::vector<LegacyAlphaDraw> mDraws;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};
    D3D12_INDEX_BUFFER_VIEW mIndexView{};
    GrassIdentity mIdentity{};
    UINT mSrvStep=0;
    bool mUploaded=false;
public:
    LegacyAlphaResourceSet()=default;
    LegacyAlphaResourceSet(const LegacyAlphaResourceSet&)=delete;
    LegacyAlphaResourceSet& operator=(const LegacyAlphaResourceSet&)=delete;
    LegacyAlphaResourceSet(LegacyAlphaResourceSet&&)=default;
    LegacyAlphaResourceSet& operator=(LegacyAlphaResourceSet&&)=default;
    bool ready() const { return mIdentity.valid() && mVertices && mIndices && mSrvHeap &&
        mSamplerHeap && !mTextures.empty() && !mDraws.empty(); }
    const std::vector<LegacyAlphaDraw>& draws() const { return mDraws; }
    ID3D12DescriptorHeap* srvHeap() const { return mSrvHeap.Get(); }
    ID3D12DescriptorHeap* samplerHeap() const { return mSamplerHeap.Get(); }
    D3D12_GPU_DESCRIPTOR_HANDLE srv(unsigned draw) const {
        auto handle=mSrvHeap->GetGPUDescriptorHandleForHeapStart();
        handle.ptr+=static_cast<UINT64>(draw)*6*mSrvStep; return handle;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE sampler() const { return mSamplerHeap->GetGPUDescriptorHandleForHeapStart(); }
    D3D12_GPU_DESCRIPTOR_HANDLE shadowSrv() const {
        auto handle=mSrvHeap->GetGPUDescriptorHandleForHeapStart();
        handle.ptr+=static_cast<UINT64>(mDraws.size())*6*mSrvStep; return handle;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE ssrSrv() const {
        auto handle=shadowSrv(); handle.ptr+=std::uint64_t(4)*mSrvStep; return handle;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE spatialSrv() const {
        auto handle=ssrSrv(); handle.ptr+=std::uint64_t(2)*mSrvStep; return handle;
    }
    bool hasSpatialProbes() const { return ready() && (mSpatialProbes || mOrdinaryProbes); }
    bool nativeDefaultProbes() const { return ready() && mRadiance.native() && mIrradiance.native(); }
    unsigned defaultProbeUploadCount() const {
        return unsigned(mHasProbes && !mRadiance.native())+unsigned(mHasIrradiance && !mIrradiance.native());
    }
    bool probeAliases(ID3D12Resource* resource) const {
        return mRadiance.aliases(resource) || mIrradiance.aliases(resource) ||
            (mOrdinaryProbes && mOrdinaryProbes->aliases(resource));
    }
    std::uint32_t spatialProbeLevel() const { return hasSpatialProbes()?mSpatialProbeLevel:0; }
    std::size_t spatialProbeInfluenceCount() const { return hasSpatialProbes()?mSpatialInfluences:0; }
    std::size_t spatialIrradianceCubeCount() const { return hasSpatialProbes()?mSpatialIrradianceCubes:0; }
    std::size_t spatialLocalRadianceCubeCount() const { return hasSpatialProbes()?mSpatialLocalRadianceCubes:0; }
    bool spatialAliases(ID3D12Resource* resource) const {
        return (mOrdinaryProbes && mOrdinaryProbes->aliases(resource)) || (resource && mSpatialProbes && (resource==mSpatialProbes->defaultRadiance() ||
            resource==mSpatialProbes->localRadiance() || resource==mSpatialProbes->irradiance() ||
            resource==mSpatialProbes->volume()));
    }
    bool ssrAliases(ID3D12Resource* resource) const {
        return resource && mSsrHistory &&
            (resource==mSsrHistory->color() || resource==mSsrHistory->depth());
    }
    Id ssrHistoryFrame() const { return ready() && mSsrHistory?mSsrHistory->frame():0; }
    bool shadowAliases(ID3D12Resource* resource) const {
        if(!resource) return false;
        for(const auto& map:mShadowMaps) if(map.Get()==resource) return true;
        return false;
    }
    bool stagingHeld() const { for(const auto& texture:mTextures) if(texture.staging) return true; return false; }
    HRESULT create(ID3D12Device* device,const LegacyAlphaSnapshot& source,
        const TerrainPbrLightingSnapshot* lighting=nullptr,
        const DirectionalShadowRenderer* directionalShadows=nullptr,const SsrInput* ssr=nullptr,
        const PbrProbeSnapshot* spatialProbes=nullptr,
        const ReflectionProbeGpuSourceInputs* nativeDefaults=nullptr,
        std::shared_ptr<NativeOrdinaryProbeResources> ordinaryProbes={})
    {
        static_assert(LegacyAlphaSnapshot::maxVertices<=UINT_MAX/sizeof(LegacyMaterialVertex),
            "Legacy material vertex buffer must fit D3D12's UINT view size");
        static_assert(LegacyAlphaSnapshot::maxIndices<=UINT_MAX/sizeof(std::uint32_t),
            "Legacy material index buffer must fit D3D12's UINT view size");
        ReflectionProbeGpuSourceInputs nativeInputs;
        ReflectionProbeSourceInputs nativeMetadata;
        const ReflectionProbeSourceInputs* nativeMetadataPointer=nullptr;
        if(ordinaryProbes && (nativeDefaults || spatialProbes ||
            !nativeOrdinaryProbeLightingValid(ordinaryProbes,device,source.identity().frame,lighting)))return E_INVALIDARG;
        if(ordinaryProbes) {
            if(ssr && (ordinaryProbes->aliases(ssr->history?ssr->history->color():nullptr) ||
                ordinaryProbes->aliases(ssr->history?ssr->history->depth():nullptr)))return E_INVALIDARG;
            if(directionalShadows)for(unsigned cascade=0;cascade<4;++cascade)
                if(ordinaryProbes->aliases(directionalShadows->resource(cascade)))return E_INVALIDARG;
        }
        if(nativeDefaults || ordinaryProbes) {
            nativeInputs=ordinaryProbes?ordinaryProbes->defaultInputs():*nativeDefaults;
            if(!lighting || spatialProbes || !nativeInputs.matchesDevice(device) ||
                nativeInputs.radiance.info().kind!=ReflectionProbeArtifactKind::Radiance ||
                !nativeInputs.irradiance.valid() ||
                nativeInputs.radiance.info().generation!=nativeInputs.irradiance.info().generation) return E_INVALIDARG;
            nativeMetadata=nativeInputs.metadata();nativeMetadataPointer=&nativeMetadata;
            if(ssr && (nativeInputs.aliases(ssr->history?ssr->history->color():nullptr) ||
                nativeInputs.aliases(ssr->history?ssr->history->depth():nullptr))) return E_INVALIDARG;
            if(directionalShadows) for(unsigned cascade=0;cascade<4;++cascade)
                if(nativeInputs.aliases(directionalShadows->resource(cascade))) return E_INVALIDARG;
        }
        if(!device || !source.ready() || (lighting && !lighting->validFor(source.identity().frame,nativeMetadataPointer)) ||
           !directionalShadowForwardInputsValid(device,source.identity().frame,directionalShadows)) return E_INVALIDARG;
        // This geometry bank validates the source/history extent. The scene
        // recorder additionally admits the actual raster view extent.
        if(ssr) {
            if(!lighting || !lighting->validFor(source.identity().frame,nativeMetadataPointer) || !lighting->probesEnabled ||
               !ssr->validFor(source.identity().frame,ssr->parameters.extent) ||
               ssr->parameters.inverseProjection!=lighting->inverseProjection ||
               !ssr->history->matchesDevice(device)) return E_INVALIDARG;
            for(const auto& draw:source.draws())
                if(draw.material.specularColor[3]>0 && !lighting->hasLegacyLightFunc()) return E_INVALIDARG;
        }
        if(spatialProbes) {
            if(!lighting || !lighting->validFor(source.identity().frame,nativeMetadataPointer) || !lighting->probesEnabled ||
               !spatialProbes->validFor(source.identity().frame)) return E_INVALIDARG;
            for(const auto& draw:source.draws())
                if(draw.material.specularColor[3]>0 && !lighting->hasLegacyLightFunc()) return E_INVALIDARG;
        }
        LegacyAlphaResourceSet candidate;candidate.mOrdinaryProbes=ordinaryProbes;
        candidate.mSsrHistory=ssr?ssr->history:std::shared_ptr<const SsrSceneHistory>{};
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        const auto makeBuffer=[&](UINT64 bytes,Com<ID3D12Resource>& output,const void* data) {
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width=bytes; desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
            desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output)); if(FAILED(hr)) return hr;
            void* mapped=nullptr; D3D12_RANGE empty={0,0};
            hr=output->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
            std::memcpy(mapped,data,static_cast<std::size_t>(bytes));
            const D3D12_RANGE written={0,static_cast<SIZE_T>(bytes)}; output->Unmap(0,&written); return S_OK;
        };
        const UINT64 vertexBytes=source.vertices().size()*sizeof(LegacyMaterialVertex);
        const UINT64 indexBytes=source.indices().size()*sizeof(std::uint32_t);
        HRESULT hr=makeBuffer(vertexBytes,candidate.mVertices,source.vertices().data()); if(FAILED(hr)) return hr;
        // D3D's first provoking vertex must be GL's last. Cyclic permutation
        // preserves the triangle's winding, depth and smooth interpolation.
        auto indices=source.indices();
        for(std::size_t i=0;i<indices.size();i+=3) { const auto a=indices[i];
            indices[i]=indices[i+2]; indices[i+2]=indices[i+1]; indices[i+1]=a; }
        hr=makeBuffer(indexBytes,candidate.mIndices,indices.data()); if(FAILED(hr)) return hr;
        candidate.mVertexView={candidate.mVertices->GetGPUVirtualAddress(),static_cast<UINT>(vertexBytes),sizeof(LegacyMaterialVertex)};
        candidate.mIndexView={candidate.mIndices->GetGPUVirtualAddress(),static_cast<UINT>(indexBytes),DXGI_FORMAT_R32_UINT};
        candidate.mTextures.resize(source.textures().size());
        for(std::size_t i=0;i<source.textures().size();++i)
        { hr=candidate.mTextures[i].create(device,source.textures()[i]); if(FAILED(hr)) return hr; }
        if(lighting && lighting->hasLegacyLightFunc()) {
            hr=candidate.mLightFunc.create(device,lighting->legacyLightFunc); if(FAILED(hr)) return hr;
            candidate.mHasLightFunc=true;
        }
        if(spatialProbes) {
            candidate.mSpatialProbes=std::make_unique<PbrProbeResources>();
            hr=candidate.mSpatialProbes->create(device,*spatialProbes); if(FAILED(hr)) return hr;
            candidate.mSpatialProbeLevel=spatialProbes->ambient().probeLevel();
            candidate.mSpatialInfluences=spatialProbes->ambient().volume().influences().size();
            candidate.mSpatialIrradianceCubes=spatialProbes->ambient().irradiance().cubes().size();
            candidate.mSpatialLocalRadianceCubes=spatialProbes->localRadiance().cubes().size();
        }
        if(ordinaryProbes) {
            candidate.mSpatialProbeLevel=ordinaryProbes->snapshot().probeLevel();
            candidate.mSpatialInfluences=ordinaryProbes->snapshot().volume().influences().size();
            candidate.mSpatialLocalRadianceCubes=ordinaryProbes->snapshot().cubeIndices().size()-1;
            candidate.mSpatialIrradianceCubes=ordinaryProbes->snapshot().cubeIndices().size();
        }
        if(!spatialProbes && lighting && lighting->hasEnvironment()) {
            hr=(nativeDefaults || ordinaryProbes)?candidate.mRadiance.create(device,nativeInputs.radiance):
                candidate.mRadiance.create(device,lighting->radiance); if(FAILED(hr)) return hr;
            if(lighting->probesEnabled) {
                hr=(nativeDefaults || ordinaryProbes)?candidate.mIrradiance.create(device,nativeInputs.irradiance):
                    candidate.mIrradiance.create(device,lighting->irradiance); if(FAILED(hr)) return hr;
                candidate.mHasIrradiance=true;
            }
            candidate.mHasProbes=true;
        }
        D3D12_DESCRIPTOR_HEAP_DESC descriptors={};
        descriptors.NumDescriptors=static_cast<UINT>(source.draws().size()*6+9);
        descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; descriptors.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(&candidate.mSrvHeap)); if(FAILED(hr)) return hr;
        descriptors.NumDescriptors=LegacyAlphaSnapshot::maxSamplers;
        descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
        hr=device->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(&candidate.mSamplerHeap)); if(FAILED(hr)) return hr;
        candidate.mSrvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        const UINT samplerStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        auto srv=candidate.mSrvHeap->GetCPUDescriptorHandleForHeapStart();
        for(const auto& draw:source.draws())
        {
            for(unsigned role=0;role<3;++role) {
                const auto& texture=candidate.mTextures[draw.textureIndices[role]];
                device->CreateShaderResourceView(texture.texture.Get(),&texture.srv,srv); srv.ptr+=candidate.mSrvStep;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC emptyCube={}; emptyCube.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
            emptyCube.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBE;
            emptyCube.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            emptyCube.TextureCube.MipLevels=1;
            device->CreateShaderResourceView(ordinaryProbes?ordinaryProbes->defaultRadiance():candidate.mSpatialProbes?candidate.mSpatialProbes->defaultRadiance():
                candidate.mHasProbes?candidate.mRadiance.texture():nullptr,
                ordinaryProbes?&ordinaryProbes->defaultRadianceSrv():candidate.mSpatialProbes?&candidate.mSpatialProbes->defaultRadianceSrv():
                candidate.mHasProbes?&candidate.mRadiance.srv:&emptyCube,srv); srv.ptr+=candidate.mSrvStep;
            device->CreateShaderResourceView(candidate.mHasIrradiance?candidate.mIrradiance.texture():nullptr,
                candidate.mHasIrradiance?&candidate.mIrradiance.srv:&emptyCube,srv); srv.ptr+=candidate.mSrvStep;
            D3D12_SHADER_RESOURCE_VIEW_DESC empty2D={}; empty2D.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
            empty2D.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
            empty2D.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            empty2D.Texture2D.MipLevels=1;
            device->CreateShaderResourceView(candidate.mHasLightFunc?candidate.mLightFunc.texture.Get():nullptr,
                candidate.mHasLightFunc?&candidate.mLightFunc.srv:&empty2D,srv); srv.ptr+=candidate.mSrvStep;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC shadowView={}; shadowView.Format=DXGI_FORMAT_R32_FLOAT;
        shadowView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        shadowView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        shadowView.Texture2D.MipLevels=1;
        for(unsigned cascade=0;cascade<4;++cascade)
        {
            candidate.mShadowMaps[cascade]=directionalShadows?directionalShadows->resource(cascade):nullptr;
            device->CreateShaderResourceView(candidate.mShadowMaps[cascade].Get(),&shadowView,srv);
            srv.ptr+=candidate.mSrvStep;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC ssrView={};
        ssrView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        ssrView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        ssrView.Texture2D.MipLevels=1; ssrView.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        device->CreateShaderResourceView(candidate.mSsrHistory?candidate.mSsrHistory->color():nullptr,&ssrView,srv);
        srv.ptr+=candidate.mSrvStep; ssrView.Format=DXGI_FORMAT_R32_FLOAT;
        device->CreateShaderResourceView(candidate.mSsrHistory?candidate.mSsrHistory->depth():nullptr,&ssrView,srv);
        srv.ptr+=candidate.mSrvStep;
        D3D12_SHADER_RESOURCE_VIEW_DESC emptyArray={}; emptyArray.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        emptyArray.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        emptyArray.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
        emptyArray.TextureCubeArray.MipLevels=1; emptyArray.TextureCubeArray.NumCubes=1;
        device->CreateShaderResourceView(ordinaryProbes?ordinaryProbes->localRadiance():candidate.mSpatialProbes?candidate.mSpatialProbes->localRadiance():nullptr,
            ordinaryProbes?&ordinaryProbes->localRadianceSrv():candidate.mSpatialProbes?&candidate.mSpatialProbes->localRadianceSrv():&emptyArray,srv);
        srv.ptr+=candidate.mSrvStep;
        device->CreateShaderResourceView(ordinaryProbes?ordinaryProbes->irradiance():candidate.mSpatialProbes?candidate.mSpatialProbes->irradiance():nullptr,
            ordinaryProbes?&ordinaryProbes->irradianceSrv():candidate.mSpatialProbes?&candidate.mSpatialProbes->irradianceSrv():&emptyArray,srv);
        srv.ptr+=candidate.mSrvStep;
        D3D12_SHADER_RESOURCE_VIEW_DESC emptyVolume={}; emptyVolume.Format=DXGI_FORMAT_R32_TYPELESS;
        emptyVolume.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        emptyVolume.ViewDimension=D3D12_SRV_DIMENSION_BUFFER; emptyVolume.Buffer.NumElements=1;
        emptyVolume.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW;
        device->CreateShaderResourceView(ordinaryProbes?ordinaryProbes->volume():candidate.mSpatialProbes?candidate.mSpatialProbes->volume():nullptr,
            ordinaryProbes?&ordinaryProbes->volumeSrv():candidate.mSpatialProbes?&candidate.mSpatialProbes->volumeSrv():&emptyVolume,srv);
        auto sampler=candidate.mSamplerHeap->GetCPUDescriptorHandleForHeapStart();
        // Fixed table is fully initialized. Descriptors represent independent
        // sampler states, rather than images, so >512 textures remain bounded.
        const auto& samplerTextures=source.samplerTextureIndices();
        for(unsigned i=0;i<LegacyAlphaSnapshot::maxSamplers;++i) {
            const auto& texture=candidate.mTextures[samplerTextures[i<samplerTextures.size()?i:0]];
            auto nativeSampler=texture.sampler;
            if(D3D12_DECODE_FILTER_REDUCTION(nativeSampler.Filter)!=D3D12_FILTER_REDUCTION_TYPE_COMPARISON)
                nativeSampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
            device->CreateSampler(&nativeSampler,sampler); sampler.ptr+=samplerStep; }
        candidate.mDraws=source.draws(); candidate.mIdentity=source.identity(); *this=std::move(candidate); return S_OK;
    }
    bool recordUploads(ID3D12GraphicsCommandList* list)
    {
        if(!ready() || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT) return false;
        if(mOrdinaryProbes && !mOrdinaryProbes->ensureRecorded(list))return false;
        if(!mUploaded) {
            for(const auto& texture:mTextures) if(!texture.record(list)) return false;
            if(mHasLightFunc && !mLightFunc.record(list)) return false;
            if(mSpatialProbes && !mSpatialProbes->record(list)) return false;
            if((mHasProbes && !mRadiance.record(list)) ||
               (mHasIrradiance && !mIrradiance.record(list))) return false;
            mUploaded=true;
        }
        list->IASetVertexBuffers(0,1,&mVertexView); list->IASetIndexBuffer(&mIndexView);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); return true;
    }
    void retireUploads() { if(mUploaded) for(auto& texture:mTextures) texture.staging.Reset(); }
};
}
