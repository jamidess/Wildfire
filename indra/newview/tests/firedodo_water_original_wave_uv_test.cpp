// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define FIREDODO_WATER_FRAGMENT_UV_COLOR_TEST
#include <windows.h>
#include <d3d12sdklayers.h>
#include <cstdlib>
#include <iostream>
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"d3dcompiler.lib")
static void require(bool ok,const char* why){if(!ok){std::cerr<<"FAIL: "<<why<<std::endl;std::exit(1);}}
#ifdef FIREDODO_WATER_WAVE_REFRACTION_TEST
#include "firedodo_water_original_wave_refraction_policy_test.h"
#endif
#include "firedodo_native_water_pipeline_test.h"
#ifdef FIREDODO_WATER_WAVE_REFRACTION_STRESS_TEST
#include "firedodo_water_original_wave_refraction_signature_test.h"
#endif
#ifdef FIREDODO_WATER_WAVE_UV_LIVE_FRAME_TEST
#include "firedodo_water_original_wave_uv_frame_test.h"
#endif
int main(){
#ifdef FIREDODO_WATER_WAVE_REFRACTION_STRESS_TEST
    firedodo_native_test::runWaveRefractionSignatures();
#endif
#ifdef FIREDODO_WATER_WAVE_REFRACTION_TEST
    firedodo_native_test::runWaveRefractionAdmission();
#endif
#ifdef FIREDODO_WATER_WAVE_UV_LIVE_FRAME_TEST
    firedodo_native_test::runWaveUvFrameAdmission();
#endif
    using namespace firedodo_native;Microsoft::WRL::ComPtr<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"debug layer");debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"hardware device");
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;require(SUCCEEDED(device.As(&info)),"debug info queue");
    std::string geometry,pixel;unsigned rejected=0;
    require(!waterOriginalWaveUvSource(nullptr,geometry,pixel) && geometry.empty() && pixel.empty(),"null source");++rejected;
    const std::string original=nativeWaterShader();
#ifdef FIREDODO_WATER_WAVE_REFRACTION_TEST
    require(waterOriginalWaveRefractionSource(original.c_str(),geometry,pixel) &&
        pixel.find("if(originalWaveObservation!=0)")!=std::string::npos &&
        pixel.find("originalWavePs(original,p.eligible>>1)")!=std::string::npos &&
        pixel.find("(p.eligible&1)==0")!=std::string::npos &&
        geometry.find("eligible|(WATER_FRAGMENT_REFRACTION_EXPORT<<1)")!=std::string::npos &&
        geometry.find("TEXCOORD13")==std::string::npos && pixel.find("TEXCOORD13")==std::string::npos,
        "controlled original-body refraction source reuses eligibility without an extra varying");
    const char* normalMarker="output.normal=float4(n.xy/f+.5,0,.34);";
    std::string earlierGs,earlierPs;
    require(waterOriginalWaveRefractionSource(original.c_str(),earlierGs,earlierPs,false) && earlierGs==geometry,
        "normal-tail scheduling cannot change geometry source");
    const auto normalAt=earlierPs.find(normalMarker),bodyAt=earlierPs.find("PSOut originalWavePs(VSOut input");
    const auto finishAt=earlierPs.find("\n    return output; }\n",bodyAt);
    require(normalAt!=std::string::npos && finishAt>normalAt,"normal-tail original locations");
    auto expected=earlierPs;expected.erase(normalAt,std::strlen(normalMarker));
    expected.insert(expected.find("\n    return output; }\n",bodyAt),std::string("\n    ")+normalMarker);
    require(pixel==expected && pixel.find(normalMarker)>pixel.find("if(originalWaveObservation!=0)"),
        "normal-tail source is exactly one unchanged assignment moved after exports");
    unsigned refractionSourceNegatives=0;
    for(const char* marker:{"PSOut ps(VSOut input","output.termRefraction=refractionReference;",
        "output.termDirect=refractionWarp;","output.termReflection=refractionDepth;",
        "output.termDirectFactors=refractionFadeGuard;","output.termHighlight=refractionDispersion;"}){
        auto missing=original;const auto at=missing.find(marker);require(at!=std::string::npos,"refraction marker present");
        missing.erase(at,std::strlen(marker));require(!waterOriginalWaveRefractionSource(missing.c_str(),geometry,pixel) &&
            geometry.empty() && pixel.empty(),"refraction missing source marker fails closed");++refractionSourceNegatives;
    }
    for(bool duplicate:{false,true})for(bool normal:{false,true}){
        auto bad=original;const std::string marker=normal?normalMarker:"\n    return output; }\n";
        const auto at=normal?bad.find(marker):bad.rfind(marker);require(at!=std::string::npos,"normal-tail source marker");
        if(duplicate)bad+=marker;else bad.erase(at,marker.size());
        require(!waterOriginalWaveRefractionSource(bad.c_str(),geometry,pixel) && geometry.empty() && pixel.empty(),
            "missing/duplicate normal assignment or pixel return fails closed");++refractionSourceNegatives;
    }
    std::cout<<"[PASS] OriginalWaveRefractionSource rejected="<<refractionSourceNegatives<<" privateOnly=1 productionAccepted=0\n";
    std::cout<<"[PASS] OriginalWaveRefractionNormalTail assignmentMoves=1 equationUnchanged=1 geometrySourceExact=1 normalWrites=1 preciseAdded=0 productionAccepted=0\n";
#endif
    for(const char* marker:{"cbuffer WaterConstants:register(b0)","cbuffer WaterLightingConstants:register(b1)",
        "struct VSOut {","VSOut vs(","PSOut ps(VSOut input"}){
        auto missing=original;const auto at=missing.find(marker);require(at!=std::string::npos,"original unique marker");
        missing.erase(at,std::strlen(marker));require(!waterOriginalWaveUvSource(missing.c_str(),geometry,pixel) && geometry.empty() && pixel.empty(),"missing source marker");++rejected;
        require(!waterOriginalWaveUvSource((original+marker).c_str(),geometry,pixel) && geometry.empty() && pixel.empty(),"duplicate source marker");++rejected;
    }
    require(waterOriginalWaveUvSource(original.c_str(),geometry,pixel) && geometry.find("o.position=i[k].position;")!=std::string::npos &&
        geometry.find("sceneExtent*.5")!=std::string::npos && geometry.find("1170.5")==std::string::npos &&
        pixel.find("return originalWavePs(original);")!=std::string::npos,"dynamic extent, pass-through position and actual original color source");
#ifdef FIREDODO_WATER_FRAGMENT_UV_COMPACT_TEST
    require(waterOriginalWaveUvSource(original.c_str(),geometry,pixel,true) &&
        geometry.find("shift=nativeWaveWindow(i[k].position)-origin")!=std::string::npos &&
        pixel.find("o.bigWave+=head.xy")!=std::string::npos && pixel.find("o.littleWave+=float4(head.zw,tail)")!=std::string::npos &&
        pixel.find("o.bigWave=head.xy")==std::string::npos &&
        pixel.find("return originalWavePs(original);")!=std::string::npos,"anchored delta adds to hardware UV and retains actual color body");
#else
    require(!waterOriginalWaveUvSource(original.c_str(),geometry,pixel,true) && geometry.empty() && pixel.empty(),
        "large source cannot pretend to support compact anchored delta");
#endif
    TerrainPipelineConfig config;config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;WaterGraphicsPipeline pipeline;std::string errors;
    require(SUCCEEDED(pipeline.create(device.Get(),config,&errors,true)),"original terms PSO");
    const HRESULT hr=pipeline.createOriginalWaveUvStages(device.Get(),&errors);if(FAILED(hr))std::cerr<<errors;
    require(SUCCEEDED(hr) && pipeline.originalWaveUvIdentity(),"private original-color three-stage factory");
    WaterGraphicsPipeline ordinary,waves;
    require(SUCCEEDED(ordinary.create(device.Get(),config)) && FAILED(ordinary.createOriginalWaveUvStages(device.Get())) &&
        SUCCEEDED(waves.create(device.Get(),config,nullptr,true,true)) && FAILED(waves.createOriginalWaveUvStages(device.Get())),"ordinary and observer pipelines excluded");
    D3D12_COMMAND_QUEUE_DESC q{};Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue))),"queue");
    firedodo_native_test::runWaterRenderer(device.Get(),queue.Get());
    for(UINT64 n=0;n<info->GetNumStoredMessagesAllowedByRetrievalFilter();++n){SIZE_T size=0;info->GetMessage(n,nullptr,&size);
        std::vector<unsigned char> bytes(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(info->GetMessage(n,message,&size)),"debug message");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION){std::cerr<<message->pDescription<<std::endl;return 1;}}
    require(firedodo_native_test::waveUvColorCompleted==10,"all ten candidate admissions measured");
#ifdef FIREDODO_WATER_WAVE_UV_IDENTITY_TEST
#ifdef FIREDODO_WATER_WAVE_UV_DELTA_TEST
    std::cout<<"OriginalWaveUvModel model=compact-anchored-delta-v3 anchoredDeltaAdditive=1 originalHardwareUVPreservedWhenSnapIdentical=1 sameCandidatePS=1 testOnly=1 productionAccepted=0\n";
#else
    std::cout<<"OriginalWaveUvModel model=compact-snap-identity-v2 originalHardwareUVPreservedWhenSnapIdentical=1 sameCandidatePS=1 testOnly=1 productionAccepted=0\n";
#endif
#endif
#ifdef FIREDODO_WATER_WAVE_UV_LIVE_FRAME_TEST
    require(firedodo_native_test::waveUvLiveFrames==4,"four actual live-frame runner fixtures including clipped fallback");
#endif
#ifdef FIREDODO_WATER_FRAGMENT_UV_COMPACT_TEST
    require(firedodo_native_test::waveUvColorRejected==0,"compact original-color negative controls all admitted");
#else
    require(firedodo_native_test::waveUvColorRejected==10,"large per-fragment original-color candidate remains rejected");
#endif
    std::cout<<"[PASS] OriginalWaveUvColor sourceNegatives="<<rejected<<" GPUFixtures="<<firedodo_native_test::waveUvColorCompleted
        <<" rejectedColorBaselines="<<firedodo_native_test::waveUvColorRejected
        <<" debugLayerErrors=0 testOnly=1 viewerUnchanged=1 productionAccepted=0 parityCertified=0\n";
}
