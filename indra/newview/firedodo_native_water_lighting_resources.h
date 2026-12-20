// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water.h"
#include "firedodo_native_water_lighting.h"
#include "firedodo_native_water_source_camera.h"

#include <d3d12.h>
#include <wrl/client.h>

#include <array>
#include <cstring>

namespace firedodo_native
{
// b1 upload packet for direct light plus the later directional-shadow gate.
// Extending this CBV does not consume additional root-signature DWORDs.
struct alignas(256) WaterLightingGpuConstants
{
    std::array<float,4> lightDirection{}; // xyz eye-space direction, w pre-exposure
    std::array<float,4> sunlight{};       // rgb direct color, w classic-mode flag
    std::array<float,4> ambient{};        // retained for the later probe gate
    std::array<float,4> lightNorm{};      // xyz clamped norm, w sunlight scale
    std::array<float,4> blueDensity{};    // rgb density, w cloud shadow
    std::array<float,4> atmosphere{};     // haze, density multiplier, maxY, roughness
    std::array<float,4> specular{};       // rgb live water light color, w ambient scale
    std::array<float,4> environment0{};   // row-major view-to-environment rotation
    std::array<float,4> environment1{};
    std::array<float,4> environment2{};
    std::array<float,16> shadowMatrix0{};
    std::array<float,16> shadowMatrix1{};
    std::array<float,16> shadowMatrix2{};
    std::array<float,16> shadowMatrix3{};
    std::array<float,4> shadowClip{};
    std::array<float,4> shadowSun{};       // xyz direction, w sun-up flag
    std::array<float,4> shadowMoon{};
    std::array<float,4> shadowControls0{}; // xy resolution, z bias, w offset
    std::array<float,4> shadowControls1{}; // x penumbra, y contact, z replace, w present
    std::array<float,16> shadowProjection{};
    std::array<float,16> shadowInverseProjection{};
    std::array<float,4> opticsEye{}; // xyz world-space eye, w production-optics gate
    std::array<float,4> opticsControls{}; // shoreline, lighting, water-probe gate, shader probe level
    std::array<float,4> productionAtmosphere{}; // x distance multiplier, y original CPU class2 cube
    std::array<float,4> waterLightDirection{}; // xyz world-space production lightDir
    std::array<float,4> shadowMapControls{}; // x native map policy, y native directional maps enabled
    std::array<float,4> underwaterPlane{};
    std::array<float,4> underwaterFogColor{};
    std::array<float,4> underwaterFogControls{}; // x underside, y density, z KS
    std::array<float,4> padding{};
};
static_assert(sizeof(WaterLightingGpuConstants)==768,
    "water lighting/shadow CBV must occupy three aligned D3D12 constant-buffer blocks");
static_assert(offsetof(WaterLightingGpuConstants,opticsEye)==624 &&
    offsetof(WaterLightingGpuConstants,opticsControls)==640,
    "production optics must match the b1 shader packet without shifting shadow constants");
static_assert(offsetof(WaterLightingGpuConstants,productionAtmosphere)==656 &&
    offsetof(WaterLightingGpuConstants,waterLightDirection)==672,
    "production water atmosphere must match the b1 shader packet");
static_assert(offsetof(WaterLightingGpuConstants,shadowMapControls)==688,
    "native shadow controls must use the existing water b1 padding");
static_assert(offsetof(WaterLightingGpuConstants,underwaterPlane)==704 &&
    offsetof(WaterLightingGpuConstants,underwaterFogColor)==720 &&
    offsetof(WaterLightingGpuConstants,underwaterFogControls)==736,
    "underwater uniforms must use the remaining water b1 padding");
class WaterLightingConstantBuffer
{
    Microsoft::WRL::ComPtr<ID3D12Resource> mBuffer;
    bool mHasLighting=false,mHasShadow=false;
public:
    bool ready() const { return mBuffer!=nullptr; }
    bool hasLighting() const { return mHasLighting; }
    bool hasShadow() const { return mHasShadow; }
    D3D12_GPU_VIRTUAL_ADDRESS address() const
    {
        return mBuffer?mBuffer->GetGPUVirtualAddress():0;
    }
    HRESULT create(ID3D12Device* device,const WaterSnapshot& source,
        const WaterLightingSnapshot* lighting,const WaterShadowSnapshot* shadow=nullptr,
        bool nativeShadows=false,bool nativeShadowsEnabled=true,
        const WaterSourceCamera* sourceCamera=nullptr,bool sourceSpatial=false)
    {
        if(mBuffer) return E_UNEXPECTED;
        if(sourceCamera && (!sourceCamera->matches(source.identity().frame,source.identity().revision) ||
            shadow || nativeShadows || source.parameters().underwater ||
            !source.parameters().productionOptics || !source.parameters().productionLighting ||
            !source.parameters().productionProbeSelection || (sourceSpatial?
                (source.parameters().productionProbeLevel<1 || source.parameters().productionProbeLevel>3):
                source.parameters().productionProbeLevel!=0)))return E_INVALIDARG;
        if(sourceSpatial && !sourceCamera)return E_INVALIDARG;
        if(!device || !source.ready() || (lighting &&
           (!lighting->ready() || lighting->frame()!=source.identity().frame ||
            lighting->revision()!=source.identity().revision)) || (shadow &&
           (!shadow->ready() || shadow->frame()!=source.identity().frame ||
            shadow->revision()!=source.identity().revision)) ||
           (nativeShadows && (!shadow || shadow->hasDepth())) ||
           (!nativeShadows && shadow && !shadow->hasDepth()) ||
           (source.parameters().productionLighting &&
            (!lighting || !lighting->hasProductionAtmosphere()))) return E_INVALIDARG;
        WaterLightingGpuConstants values;
        values.lightDirection={{0.f,0.f,1.f,1.f}};
        values.lightNorm={{0.f,1.f,0.f,1.f}};
        for(unsigned index=0;index<3;++index) values.opticsEye[index]=source.parameters().eye[index];
        values.opticsEye[3]=source.parameters().productionOptics?1.f:0.f;
        values.opticsControls[0]=source.parameters().shorelineFade?1.f:0.f;
        values.opticsControls[1]=source.parameters().productionLighting?1.f:0.f;
        values.opticsControls[2]=source.parameters().productionProbeSelection?1.f:0.f;
        values.opticsControls[3]=static_cast<float>(source.parameters().productionProbeLevel);
        if(source.parameters().underwater && source.parameters().productionOptics) {
            const auto& fog=source.parameters().underwaterFog;
            values.underwaterPlane=fog.waterPlane; values.underwaterFogColor=fog.fogColor;
            values.underwaterFogControls={{1.f,fog.density,fog.ks,0.f}};
        }
        for(unsigned index=0;index<3;++index)
            values.waterLightDirection[index]=source.parameters().lightDirection[index];
        if(lighting)
        {
            values.productionAtmosphere[1]=lighting->policy().class2CpuSky?1.f:0.f;
            const auto& input=lighting->lighting();
            if(lighting->hasProductionAtmosphere())
                values.productionAtmosphere[0]=lighting->productionAtmosphere().distanceMultiplier;
            for(unsigned index=0;index<3;++index)
            {
                values.lightDirection[index]=input.lightDirection[index];
                values.sunlight[index]=input.sunlight[index];
                values.ambient[index]=input.ambient[index];
                values.lightNorm[index]=input.lightNorm[index];
                values.blueDensity[index]=input.blueDensity[index];
                values.specular[index]=source.parameters().specular[index];
            }
            values.lightDirection[3]=input.preExposure;
            values.sunlight[3]=input.classicMode;
            values.lightNorm[3]=input.skySunlightScale;
            values.blueDensity[3]=input.cloudShadow;
            values.atmosphere={{input.hazeDensity,input.densityMultiplier,input.maxY,
                source.parameters().blurMultiplier}};
            values.specular[3]=input.skyAmbientScale;
            const auto& environment=lighting->environmentTransform();
            for(unsigned component=0;component<3;++component)
            {
                values.environment0[component]=environment[component];
                values.environment1[component]=environment[3+component];
                values.environment2[component]=environment[6+component];
            }
            values.environment0[3]=lighting->policy().maxProbeLod;
            // The default/global radiance probe remains available even when
            // sky ambiance is zero; radiance scale in Firestorm is one.
            values.environment1[3]=lighting->policy().radianceAvailable?1.f:0.f;
        }
        if(shadow)
        {
            values.shadowMatrix0=shadow->matrices()[0];
            values.shadowMatrix1=shadow->matrices()[1];
            values.shadowMatrix2=shadow->matrices()[2];
            values.shadowMatrix3=shadow->matrices()[3];
            values.shadowClip=shadow->clip();
            for(unsigned index=0;index<3;++index)
            {
                values.shadowSun[index]=shadow->sunDirection()[index];
                values.shadowMoon[index]=shadow->moonDirection()[index];
            }
            values.shadowSun[3]=shadow->sunUp()?1.f:0.f;
            values.shadowControls0={{shadow->resolution()[0],shadow->resolution()[1],
                shadow->bias(),shadow->offset()}};
            values.shadowControls1={{shadow->penumbra(),shadow->contactShadows()?1.f:0.f,
                shadow->replaceShadows()?1.f:0.f,1.f}};
            values.shadowProjection=shadow->projection();
            values.shadowInverseProjection=shadow->inverseProjection();
            values.shadowMapControls[0]=nativeShadows?1.f:0.f;
            values.shadowMapControls[1]=nativeShadows && nativeShadowsEnabled?1.f:0.f;
        }
        if(sourceCamera) {
            values.shadowProjection=sourceCamera->projection;
            values.shadowInverseProjection=sourceCamera->inverseProjection;
        }
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=sizeof(values); desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        Microsoft::WRL::ComPtr<ID3D12Resource> buffer;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&buffer));
        if(FAILED(hr)) return hr;
        void* mapped=nullptr; const D3D12_RANGE noRead={0,0};
        hr=buffer->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(mapped,&values,sizeof(values));
        const D3D12_RANGE written={0,sizeof(values)}; buffer->Unmap(0,&written);
        mBuffer=std::move(buffer); mHasLighting=lighting!=nullptr;
        mHasShadow=shadow!=nullptr; return S_OK;
    }
};
}
