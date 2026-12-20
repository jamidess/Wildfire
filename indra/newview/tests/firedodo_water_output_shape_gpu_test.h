// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#ifndef FIREDODO_WATER_OUTPUT_SHAPE_TEST
#error Output-shape GPU access belongs only to the single-TU test executable
#endif
#include "firedodo_water_output_shape_control.h"
#include "firedodo_water_gradient_source_control.h"
#include "firedodo_water_precision_source_control.h"
#include "firedodo_water_color_shape_control.h"
#include "firedodo_water_refraction_base_source_control.h"
#include "firedodo_water_light_product_source_control.h"
#include <exception>

namespace firedodo_native
{
// Keep the original pipeline object privately owned while a compiled source-copy
// PSO occupies its slot. This scope must outlive command submission/retirement.
// The destructor puts back the exact original object, not a recompiled baseline.
class WaterOutputShapeTestAccess
{
    inline static WaterRenderer* sActiveRenderer=nullptr;
    WaterGraphicsPipeline* mSlot=nullptr;
    WaterRenderer* mRenderer=nullptr;
    WaterGraphicsPipeline mSaved;
    ID3D12RootSignature* mRoot=nullptr;
    ID3D12PipelineState* mOriginalPso=nullptr;
    const void* mOriginalPs=nullptr;
    const void* mVs=nullptr;
    std::size_t mVsSize=0;
public:
    static bool liveLightProductBytecode(WaterRenderer& renderer,WaterObserverIsolation mode) {
        if(!retired(renderer)) return false;
        const char* policy=nullptr; const char* mask="0";
        switch(mode) {
        case WaterObserverIsolation::PixelDirectProductComputed: policy="color-direct-product-grouped"; break;
        case WaterObserverIsolation::PixelDirectProductConstantZeroLinear0: policy="color-direct-product-grouped"; mask="6"; break;
        case WaterObserverIsolation::PixelReflectionProductComputed: policy="color-reflection-product-grouped"; break;
        case WaterObserverIsolation::PixelReflectionProductConstantZeroLinear0: policy="color-reflection-product-grouped"; mask="6"; break;
        case WaterObserverIsolation::PixelDirectContributionZero: policy="color-direct-contribution-zero"; break;
        case WaterObserverIsolation::PixelReflectionContributionZero: policy="color-reflection-contribution-zero"; break;
        default: return false;
        }
        std::string source;
        if(!waterOfflineLightProductSource(nativeWaterShader(),policy,source)) return false;
        const D3D_SHADER_MACRO macros[]={{"WATER_TERMS","1"},{"WATER_REFERENCE_STAGES","1"},
            {"WATER_WAVE_INTERPOLATION","1"},{"WATER_OBSERVER_EXPORT_MASK",mask},
            {"WATER_OBSERVER_WAVE1_COMPONENTS","0"},{nullptr,nullptr}};
        Microsoft::WRL::ComPtr<ID3DBlob> pixel,error;
        if(FAILED(D3DCompile(source.c_str(),source.size(),"native-water-export-group",macros,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error))) return false;
        const auto& candidate=renderer.m->observerIsolationPipelines[static_cast<unsigned>(mode)-1];
        const auto bytes=candidate.pixelBytecode();
        if(!candidate.mPipeline || candidate.mIsolation!=mode || bytes.BytecodeLength!=pixel->GetBufferSize() ||
            std::memcmp(bytes.pShaderBytecode,pixel->GetBufferPointer(),bytes.BytecodeLength)) return false;
        const auto& original=renderer.m->pipeline;
        const auto& observer=renderer.m->interpolationPipeline;
        const auto vs=candidate.vertexBytecode(),observerVs=observer.vertexBytecode();
        auto raster=candidate.mRasterState;
        raster.pRootSignature=original.mRasterState.pRootSignature;
        raster.VS=original.mRasterState.VS; raster.PS=original.mRasterState.PS;
        return candidate.root()==observer.root() && vs.pShaderBytecode==observerVs.pShaderBytecode &&
            vs.BytecodeLength==observerVs.BytecodeLength &&
            std::memcmp(&raster,&original.mRasterState,sizeof(raster))==0;
    }
    static bool liveFieldOrderBytecode(WaterRenderer& renderer,WaterObserverIsolation mode,bool normalGradients=false,
        bool normalSamplePrecision=false,bool shorelineMad=false) {
        if(unsigned(normalGradients)+unsigned(normalSamplePrecision)+unsigned(shorelineMad)>1 || !retired(renderer) ||
            !(shorelineMad?waterObserverShorelineMad(mode):normalSamplePrecision?waterObserverNormalSamplePrecision(mode):
                normalGradients?waterObserverNormalGradients(mode):waterObserverOutputFieldOrder(mode))) return false;
        auto& candidate=renderer.m->observerIsolationPipelines[static_cast<unsigned>(mode)-1];
        if(!candidate.mPipeline || candidate.mIsolation!=mode) return false;
        // Independent offline helper, not the new runtime source transformer.
        std::string source;
        if(shorelineMad) {
            if(!waterOfflineColorShape(nativeWaterShader(),"color-shoreline-mad",source)) return false;
        } else if(normalSamplePrecision) {
            if(!waterOfflineNormalSamplePrecision(nativeWaterShader(),source)) return false;
        } else if(normalGradients) {
            if(!waterOfflineNormalGradients(nativeWaterShader(),source)) return false;
        } else if(!waterOfflineOutputShape(nativeWaterShader(),"observer-field-order",source)) return false;
        const char* mask=(shorelineMad?mode==WaterObserverIsolation::PixelShorelineMadComputed:
            normalSamplePrecision?mode==WaterObserverIsolation::PixelNormalSamplePreciseComputed:
            normalGradients?mode==WaterObserverIsolation::PixelNormalGradientComputed:
            mode==WaterObserverIsolation::PixelOutputFieldOrderComputed)?"0":"6";
        const D3D_SHADER_MACRO macros[]={{"WATER_TERMS","1"},{"WATER_REFERENCE_STAGES","1"},
            {"WATER_WAVE_INTERPOLATION","1"},{"WATER_OBSERVER_EXPORT_MASK",mask},
            {"WATER_OBSERVER_WAVE1_COMPONENTS","0"},{nullptr,nullptr}};
        Microsoft::WRL::ComPtr<ID3DBlob> pixel,error;
        if(FAILED(D3DCompile(source.c_str(),source.size(),"native-water-export-group",macros,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error))) return false;
        const auto bytes=candidate.pixelBytecode();
        if(bytes.BytecodeLength!=pixel->GetBufferSize() ||
            std::memcmp(bytes.pShaderBytecode,pixel->GetBufferPointer(),bytes.BytecodeLength)) return false;
        const auto& observer=renderer.m->interpolationPipeline;
        const auto vs=candidate.vertexBytecode(),observerVs=observer.vertexBytecode();
        const auto& original=renderer.m->pipeline;
        auto raster=candidate.mRasterState;
        raster.pRootSignature=original.mRasterState.pRootSignature;
        raster.VS=original.mRasterState.VS; raster.PS=original.mRasterState.PS;
        return candidate.root()==observer.root() && vs.pShaderBytecode==observerVs.pShaderBytecode &&
            vs.BytecodeLength==observerVs.BytecodeLength &&
            std::memcmp(&raster,&original.mRasterState,sizeof(raster))==0;
    }
    static bool retired(WaterRenderer& renderer) {
        return renderer.m && !renderer.m->poisoned && !renderer.m->recorded &&
            SUCCEEDED(renderer.m->commands.ready());
    }
    WaterOutputShapeTestAccess()=default;
    WaterOutputShapeTestAccess(const WaterOutputShapeTestAccess&)=delete;
    WaterOutputShapeTestAccess& operator=(const WaterOutputShapeTestAccess&)=delete;
    ~WaterOutputShapeTestAccess() { if(mSlot && !restore()) std::terminate(); }
    static WaterGraphicsPipeline* slot(WaterRenderer& renderer,unsigned mode) {
        if(!renderer.m || renderer.m->poisoned || renderer.m->recorded || mode>4 ||
            FAILED(renderer.m->commands.ready())) return nullptr;
        if(mode==0) return &renderer.m->pipeline;
        if(mode==4) return &renderer.m->interpolationPipeline;
        const WaterObserverIsolation isolation=mode==1?WaterObserverIsolation::PixelNoExports:
            mode==2?WaterObserverIsolation::PixelLinear0:WaterObserverIsolation::PixelConstantZeroLinear0;
        return &renderer.m->observerIsolationPipelines[static_cast<unsigned>(isolation)-1];
    }
    HRESULT install(WaterRenderer& renderer,unsigned mode,bool& baselineBytecodeExact,bool normalGradients=false,
        bool normalSamplePrecision=false,const char* colorShape=nullptr) {
        baselineBytecodeExact=false;
        if(mSlot || sActiveRenderer) return E_UNEXPECTED;
        if((normalGradients && normalSamplePrecision) || (colorShape && (normalGradients || normalSamplePrecision)) ||
            (colorShape && std::strcmp(colorShape,"color-shoreline-mad")!=0 &&
                std::strcmp(colorShape,"color-shoreline-zero-weight")!=0 &&
                !waterOfflineRefractionBasePolicy(colorShape) && !waterOfflineLightProductPolicy(colorShape))) return E_INVALIDARG;
        auto* original=slot(renderer,mode);
        if(!original || !original->mPipeline || !original->mRoot || !original->mVertexBytecode ||
            !original->mPixelBytecode || original->mRasterState.NumRenderTargets!=8) return E_INVALIDARG;
        std::string source;
        if(colorShape) {
            if(!(waterOfflineLightProductPolicy(colorShape)?
                waterOfflineLightProductSource(nativeWaterShader(),colorShape,source):waterOfflineRefractionBasePolicy(colorShape)?
                waterOfflineRefractionBaseSource(nativeWaterShader(),colorShape,source):
                waterOfflineColorShape(nativeWaterShader(),colorShape,source))) return E_UNEXPECTED;
        } else if(normalSamplePrecision) {
            if(!waterOfflineNormalSamplePrecision(nativeWaterShader(),source)) return E_UNEXPECTED;
        } else if(normalGradients) {
            if(!waterOfflineNormalGradients(nativeWaterShader(),source)) return E_UNEXPECTED;
        } else if(!waterOfflineOutputShape(nativeWaterShader(),"observer-field-order",source)) return E_UNEXPECTED;
        // Independent source oracle: preserve the full original string apart
        // from the selected declaration order, six samples or six qualifiers.
        std::string expected=nativeWaterShader();
        const std::string marker="float4 termDirect:SV_Target4; float4 termReflection:SV_Target5;";
        const auto position=expected.find(marker);
        if(position==std::string::npos) return E_UNEXPECTED;
        if(colorShape && waterOfflineLightProductPolicy(colorShape)) {
            // Independent literal oracle; not the transformer's marker table.
            std::string expression,replacement;
            if(std::strcmp(colorShape,"color-direct-product-grouped")==0) {
                expression="punctual=productionWaterPunctual(productionWaterLinear(lightingSpecular.rgb),\n"
                    "                        lightingAtmosphere.w,directNormal,-viewVector,directLight)*\n"
                    "                        productionSunlit*productionAtten;";
                replacement="punctual=productionWaterPunctual(productionWaterLinear(lightingSpecular.rgb),\n"
                    "                        lightingAtmosphere.w,directNormal,-viewVector,directLight)*\n"
                    "                        (productionSunlit*productionAtten);";
            } else if(std::strcmp(colorShape,"color-reflection-product-grouped")==0) {
                expression="float3 reflectedLight=radiance*fresnel*probeScale*radianceFactor;";
                replacement="float3 reflectedLight=(radiance*probeScale)*(fresnel*radianceFactor);";
            } else if(std::strcmp(colorShape,"color-direct-contribution-zero")==0) {
                expression="output.diffuse.rgb+=punctual;";
                replacement="punctual=0; output.diffuse.rgb+=punctual;";
            } else {
                expression="float3 reflectedLight=radiance*fresnel*probeScale*radianceFactor;";
                replacement="float3 reflectedLight=float3(0,0,0);";
            }
            const auto at=expected.find(expression);
            if(at==std::string::npos || expected.find(expression,at+expression.size())!=std::string::npos)
                return E_UNEXPECTED;
            expected.replace(at,expression.size(),replacement);
        } else if(colorShape) {
            const bool base=waterOfflineRefractionBasePolicy(colorShape);
            const std::string expression=base?"output.diffuse=float4(refracted*(1-fresnel),1);":
                "output.diffuse.rgb=saturate(lerp(refracted,output.diffuse.rgb,min(1,fade*60)));";
            const std::string replacement=base?
                (std::strcmp(colorShape,"color-refraction-base-mad")==0?
                "output.diffuse=float4(mad(-refracted,fresnel,refracted),1);":
                std::strcmp(colorShape,"color-refraction-base-precise")==0?
                "precise float3 refractionBase=refracted*(1-fresnel); output.diffuse=float4(refractionBase,1);":
                "output.diffuse=float4(0,0,0,1);"):
                std::strcmp(colorShape,"color-shoreline-mad")==0?
                "output.diffuse.rgb=saturate(mad(output.diffuse.rgb-refracted,min(1,fade*60),refracted));":
                "output.diffuse.rgb=saturate(refracted);";
            const auto at=expected.find(expression);
            if(at==std::string::npos) return E_UNEXPECTED;
            expected.replace(at,expression.size(),replacement);
        } else if(normalSamplePrecision) {
            for(const auto* declaration:std::array<const char*,6>{{
                "float3 a0=normalMap0.Sample(normalSampler0,input.bigWave).xyz*2-1;",
                "float3 a1=normalMap0.Sample(normalSampler0,input.littleWave.xy).xyz*2-1;",
                "float3 a2=normalMap0.Sample(normalSampler0,input.littleWave.zw).xyz*2-1;",
                "float3 b0=normalMap1.Sample(normalSampler1,input.bigWave).xyz*2-1;",
                "float3 b1=normalMap1.Sample(normalSampler1,input.littleWave.xy).xyz*2-1;",
                "float3 b2=normalMap1.Sample(normalSampler1,input.littleWave.zw).xyz*2-1;"}}) {
                const auto at=expected.find(declaration);
                if(at==std::string::npos) return E_UNEXPECTED;
                expected.insert(at,"precise ");
            }
        } else if(normalGradients) {
            for(const auto& sample:std::array<std::pair<const char*,const char*>,6>{{
                {"normalMap0.Sample(normalSampler0,input.bigWave)","normalMap0.SampleGrad(normalSampler0,input.bigWave,ddx(input.bigWave),ddy(input.bigWave))"},
                {"normalMap0.Sample(normalSampler0,input.littleWave.xy)","normalMap0.SampleGrad(normalSampler0,input.littleWave.xy,ddx(input.littleWave.xy),ddy(input.littleWave.xy))"},
                {"normalMap0.Sample(normalSampler0,input.littleWave.zw)","normalMap0.SampleGrad(normalSampler0,input.littleWave.zw,ddx(input.littleWave.zw),ddy(input.littleWave.zw))"},
                {"normalMap1.Sample(normalSampler1,input.bigWave)","normalMap1.SampleGrad(normalSampler1,input.bigWave,ddx(input.bigWave),ddy(input.bigWave))"},
                {"normalMap1.Sample(normalSampler1,input.littleWave.xy)","normalMap1.SampleGrad(normalSampler1,input.littleWave.xy,ddx(input.littleWave.xy),ddy(input.littleWave.xy))"},
                {"normalMap1.Sample(normalSampler1,input.littleWave.zw)","normalMap1.SampleGrad(normalSampler1,input.littleWave.zw,ddx(input.littleWave.zw),ddy(input.littleWave.zw))"}
            }}) {
                const auto at=expected.find(sample.first);
                if(at==std::string::npos) return E_UNEXPECTED;
                expected.replace(at,std::strlen(sample.first),sample.second);
            }
        } else expected.replace(position,marker.size(),"float4 termReflection:SV_Target5; float4 termDirect:SV_Target4;");
        if(source!=expected) return E_UNEXPECTED;
        const char* mask=mode==2?"4":mode==3?"6":"0";
        const D3D_SHADER_MACRO terms[]={{"WATER_TERMS","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO full[]={{"WATER_TERMS","1"},{"WATER_REFERENCE_STAGES","1"},
            {"WATER_WAVE_INTERPOLATION","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO factor[]={{"WATER_TERMS","1"},{"WATER_REFERENCE_STAGES","1"},
            {"WATER_WAVE_INTERPOLATION","1"},{"WATER_OBSERVER_EXPORT_MASK",mask},
            {"WATER_OBSERVER_WAVE1_COMPONENTS","0"},{nullptr,nullptr}};
        const auto* macros=mode==0?terms:mode==4?full:factor;
        const char* name=mode==0 || mode==4?"native-water":"native-water-export-group";
        Microsoft::WRL::ComPtr<ID3DBlob> pixel,error,baseline;
        HRESULT hr=D3DCompile(nativeWaterShader(),std::strlen(nativeWaterShader()),name,macros,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&baseline,&error);
        if(FAILED(hr)) return hr;
        if(baseline->GetBufferSize()!=original->mPixelBytecode->GetBufferSize() ||
            std::memcmp(baseline->GetBufferPointer(),original->mPixelBytecode->GetBufferPointer(),baseline->GetBufferSize()))
            return E_UNEXPECTED; // Exact compile-policy identity to retained PS.
        error.Reset();
        hr=D3DCompile(source.c_str(),source.size(),name,macros,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        if(FAILED(hr)) return hr;
        baselineBytecodeExact=pixel->GetBufferSize()==baseline->GetBufferSize() &&
            std::memcmp(pixel->GetBufferPointer(),baseline->GetBufferPointer(),pixel->GetBufferSize())==0;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        auto state=original->mRasterState; // Copy the actual retained raster state.
        state.InputLayout={input,3}; state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline;
        hr=renderer.m->device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline));
        if(FAILED(hr)) return hr;
        WaterGraphicsPipeline candidate;
        candidate.mRoot=original->mRoot; candidate.mSerializedRoot=original->mSerializedRoot;
        candidate.mVertexBytecode=original->mVertexBytecode; candidate.mPixelBytecode=std::move(pixel);
        candidate.mPipeline=std::move(pipeline); candidate.mRasterState=state; candidate.mRasterState.InputLayout={};
        candidate.mInterpolation=original->mInterpolation; candidate.mIsolation=original->mIsolation;
        mRoot=original->root(); mOriginalPso=original->pipeline(); mOriginalPs=original->pixelBytecode().pShaderBytecode;
        mVs=original->vertexBytecode().pShaderBytecode; mVsSize=original->vertexBytecode().BytecodeLength;
        mSlot=original; mRenderer=&renderer; sActiveRenderer=&renderer;
        std::swap(*mSlot,candidate); std::swap(mSaved,candidate);
        return S_OK;
    }
    bool retainedInterface() const {
        return mSlot && mSlot->root()==mRoot && mSlot->pipeline()!=mOriginalPso &&
            mSlot->vertexBytecode().pShaderBytecode==mVs && mSlot->vertexBytecode().BytecodeLength==mVsSize;
    }
    bool restore() {
        if(!mSlot || !mRenderer || !mRenderer->m || mRenderer->m->recorded ||
            FAILED(mRenderer->m->commands.ready())) return false;
        auto* original=mSlot; std::swap(*original,mSaved); mSlot=nullptr; sActiveRenderer=nullptr;
        return original->root()==mRoot && original->pipeline()==mOriginalPso &&
            original->pixelBytecode().pShaderBytecode==mOriginalPs &&
            original->vertexBytecode().pShaderBytecode==mVs && original->vertexBytecode().BytecodeLength==mVsSize;
    }
};
}

namespace firedodo_native_test
{
inline HRESULT recordWaterOutputShapeMode(firedodo_native::WaterRenderer& renderer,
    const firedodo_native::WaterSnapshot& source,const firedodo_native::WaterFrameView& view,unsigned mode)
{
    using namespace firedodo_native;
    if(mode==0) return renderer.record(source,view);
    if(mode==4) return renderer.record(source,view,false,false,false,false,false,false,false,false,false,false,
        true,nullptr,nullptr,true);
    bool retained=false;
    const auto isolation=mode==1?WaterObserverIsolation::PixelNoExports:
        mode==2?WaterObserverIsolation::PixelLinear0:WaterObserverIsolation::PixelConstantZeroLinear0;
    const HRESULT hr=renderer.recordObserverIsolation(source,view,isolation,retained);
    return SUCCEEDED(hr) && !retained?E_UNEXPECTED:hr;
}
inline void runWaterOutputShapeGpu(firedodo_native::WaterRenderer& renderer,
    const firedodo_native::WaterSnapshot& source,const firedodo_native::WaterFrameView& view,
    std::array<firedodo_native::CloudReadback,9>& immutableOriginal,ID3D12CommandQueue* queue,bool clipped,unsigned schlick)
{
    using namespace firedodo_native;
    auto* outputResource=renderer.output(0); // Device from the actual retained output resource.
    Microsoft::WRL::ComPtr<ID3D12Device> nativeDevice;
    require(outputResource && SUCCEEDED(outputResource->GetDevice(IID_PPV_ARGS(&nativeDevice))),"output-shape retained device");
    const std::array<const char*,5> names{{"original","noexports","bit4","zero","full"}};
    std::array<std::array<CloudReadback,9>,5> anchors;
    std::array<std::vector<float>,5> anchorColor,anchorDepth;
    std::array<std::array<std::vector<float>,9>,5> anchorPlanes;
    std::vector<float> originalColor,originalDepth;
    require(SUCCEEDED(immutableOriginal[0].copyRgba32f(originalColor,true)) &&
        SUCCEEDED(immutableOriginal[8].copyR32f(originalDepth,true)),"immutable original color/depth remain separate anchors");
    WaterRenderer uncreated;
    for(unsigned invalidMode:{0u,1u,2u,3u,4u,5u,99u}) {
        WaterOutputShapeTestAccess invalid; bool stale=true;
        require(FAILED(invalid.install(uncreated,invalidMode,stale)) && !stale && !invalid.restore(),
            "uncreated output-shape renderer rejects without publishing equality");
    }
    for(unsigned invalidMode:{5u,99u}) {
        WaterOutputShapeTestAccess invalid; bool stale=true;
        require(FAILED(invalid.install(renderer,invalidMode,stale)) && !stale && !invalid.restore(),
            "invalid output-shape mode rejects without touching existing pipeline");
    }
    for(unsigned mode=0;mode<5;++mode) for(unsigned pass=0;pass<4;++pass) {
        // Baseline, original restore, candidate, immediate original restore.
        const bool restore=pass==1 || pass==3,candidate=pass==2;
        WaterOutputShapeTestAccess access;
        bool bytecodeExact=false,retained=false;
        if(candidate) {
            require(SUCCEEDED(access.install(renderer,mode,bytecodeExact)) && access.retainedInterface() &&
                bytecodeExact==(mode==2),"output-shape exact compile policy/retained VS root/new PSO");
            bool invalidEquality=true;
            require(FAILED(access.install(renderer,mode,invalidEquality)) && !invalidEquality,
                "output-shape duplicate install cannot overwrite retained baseline");
            WaterOutputShapeTestAccess overlapping; invalidEquality=true;
            require(FAILED(overlapping.install(renderer,mode,invalidEquality)) && !invalidEquality &&
                !overlapping.restore() && access.retainedInterface(),
                "separate access object cannot overlap even the bytecode-identical bit4 control");
        }
        require(SUCCEEDED(restore?renderer.recordOriginalReplay(source,view,retained):
            recordWaterOutputShapeMode(renderer,source,view,mode)) && (!restore || retained),
            "output-shape records original baseline/control/immediate restore");
        if(candidate) require(access.retainedInterface() && !access.restore() && access.retainedInterface(),
            "record preserves test PSO interface and prohibits early release/restore");
        WaterOutputShapeTestAccess blocked;
        bool staleEquality=true;
        require(FAILED(blocked.install(renderer,mode,staleEquality)) && !staleEquality && !blocked.restore(),
            "recorded commands reject intervention without stale equality");
        std::array<CloudReadback,9> copies;
        auto& reads=pass==0?anchors[mode]:copies;
        for(unsigned plane=0;plane<9;++plane) {
            auto* resource=plane<3?renderer.output(plane):plane<8?renderer.termOutput(plane-3):renderer.depthOutput();
            require(SUCCEEDED(reads[plane].create(nativeDevice.Get(),resource,view.width,view.height)) &&
                SUCCEEDED(reads[plane].record(renderer.readbackCommands(),resource)),"output-shape copies all nine planes");
        }
        // Stall only this private test queue on a separate test-owned fence.
        // Never signal the command context's completion fence externally.
        const bool pendingGuard=!clipped && schlick==0 && mode==0 && (pass==0 || pass==2);
        Microsoft::WRL::ComPtr<ID3D12Fence> gate;
        if(pendingGuard) require(queue && SUCCEEDED(nativeDevice->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate))) &&
            SUCCEEDED(queue->Wait(gate.Get(),1)),"private GPU gate holds actual submission pending");
        require(SUCCEEDED(renderer.submit()),"output-shape submits owned commands");
        if(pendingGuard) {
            WaterOutputShapeTestAccess pending; bool stale=true;
            require(FAILED(pending.install(renderer,mode,stale)) && !stale && !pending.restore(),
                "gated pending GPU rejects install without active scope or stale equality");
            if(candidate) require(!access.restore() && access.retainedInterface(),
                "gated pending GPU prohibits early PSO release after command submission");
            const bool bothRetired=WaterOutputShapeTestAccess::retired(renderer);
            stale=true;
            require(!bothRetired && FAILED(immutableOriginal[0].comparePixelBits(reads[0],bothRetired,stale)) && !stale,
                "gated unretired readback cannot publish zero-error agreement");
            require(SUCCEEDED(gate->Signal(1)),"release only test-owned gate, not completion fence");
        }
        require(SUCCEEDED(renderer.wait(30000)),"output-shape GPU and readbacks retire");
        const bool bothRetired=WaterOutputShapeTestAccess::retired(renderer);
        require(bothRetired,"actual command completion authorizes readback mapping");
        if(candidate) require(access.restore() && !access.restore(),"exact retained PSO/PS/VS/root restored after retirement");
        unsigned exactPlanes=0;
        for(unsigned plane=0;plane<9;++plane) {
            CloudReadbackStats stats; bool exact=false;
            require(SUCCEEDED(reads[plane].inspect(stats)) && stats.finite,"output-shape all nine retired planes finite");
            if(pass==0) require(SUCCEEDED(plane==8?reads[plane].copyR32f(anchorPlanes[mode][plane],true):
                reads[plane].copyRgba32f(anchorPlanes[mode][plane],true)),"retain independent all-nine-plane anchor values");
            if(candidate || restore) {
                auto& reference=restore?immutableOriginal[plane]:anchors[mode][plane];
                require(SUCCEEDED(reference.comparePixelBits(reads[plane],bothRetired,exact)),"whole raw output-shape bytes comparable");
                exactPlanes+=exact;
                // These fixtures are exact controls, NOT a live-scene admission.
                require(exact,"controlled output-shape candidate/restore exact every pixel byte of all nine planes");
            }
        }
        std::vector<float> color,depth;
        require(SUCCEEDED(reads[0].copyRgba32f(color,true)) && SUCCEEDED(reads[8].copyR32f(depth,true)),
            "output-shape full main/D32 decode");
        const std::vector<float> before(color.size(),0.f); WaterBaselineTrace originalTrace;
        require(inspectWaterBaseline(originalColor,color,originalDepth,depth,before,originalColor,
            view.width,view.height,bothRetired,originalTrace) && originalTrace.exactDepth &&
            originalTrace.alphaBitPixels==0 && originalTrace.coverageAdded==0 && originalTrace.coverageLost==0,
            "measure original RGB without waiving alpha/coverage/depth or rebasing admission");
        if(pass==0) { anchorColor[mode]=color; anchorDepth[mode]=depth; }
        if(candidate) {
            WaterBaselineTrace trace;
            require(inspectWaterBaseline(anchorColor[mode],color,anchorDepth[mode],depth,before,anchorColor[mode],
                view.width,view.height,bothRetired,trace) && trace.exactRGBA && trace.exactDepth,
                "output-shape decoded trace independently agrees with raw color/D32");
        }
        if(pass==3) for(unsigned earlier=0;earlier<=mode;++earlier) for(unsigned plane=0;plane<9;++plane) {
            std::vector<float> retainedValues;
            require(SUCCEEDED(plane==8?anchors[earlier][plane].copyR32f(retainedValues,true):
                anchors[earlier][plane].copyRgba32f(retainedValues,true)) &&
                waterFrameBitsEqual(retainedValues,anchorPlanes[earlier][plane]),
                "independent all-nine-plane output-shape anchors survive all later passes and restores");
        }
        std::cout<<"[INFO] Output shape GPU clipped="<<clipped<<" schlick="<<schlick<<" mode="<<names[mode]
            <<" pass="<<pass<<" candidate="<<candidate<<" restore="<<restore<<" exactPlanes="<<exactPlanes
            <<" baselineBytecodeExact="<<(candidate?int(bytecodeExact):-1)
            <<" rgbBitPixelsOriginal="<<originalTrace.rgbBitPixels<<" pendingGuardTested="<<pendingGuard
            <<" originalNotRebased=1 gpuSubmitted=1 liveCauseProven=0 productionAccepted=0"<<std::endl;
    }
    // Diagnostic exports must actually distinguish modes on covered pixels.
    std::vector<float> fullDirect,zeroDirect,fullLinear,bit4Linear;
    require(SUCCEEDED(anchors[4][4].copyRgba32f(fullDirect,true)) &&
        SUCCEEDED(anchors[3][4].copyRgba32f(zeroDirect,true)) &&
        SUCCEEDED(anchors[4][5].copyRgba32f(fullLinear,true)) &&
        SUCCEEDED(anchors[2][5].copyRgba32f(bit4Linear,true)),"output-shape diagnostic intervention independently decoded");
    std::size_t nonzero=0;
    for(std::size_t c=0;c<zeroDirect.size();++c) {
        require(waterBaselineFloatBits(zeroDirect[c])==waterBaselineFloatBits(0.f),"zero bit2 export is literal positive zero");
        nonzero+=fullDirect[c]!=0.f;
    }
    require(nonzero>0 && waterFrameBitsEqual(fullLinear,bit4Linear),"output-shape nonvacuous bit2 and exact bit4 oracle");
    std::cout<<"[PASS] Output shape GPU five modes: exact nine-plane candidate/baseline and immediate retained-original restoration, independent anchors, nonvacuous exports; controlled fixture only; live original/full admission unchanged"<<std::endl;
}
inline void runWaterOutputFieldOrderLiveGpu(firedodo_native::WaterRenderer& renderer,
    const firedodo_native::WaterSnapshot& source,const firedodo_native::WaterFrameView& view,
    std::array<firedodo_native::CloudReadback,9>& immutableOriginal,
    std::array<firedodo_native::CloudReadback,9>& immutableFull,bool clipped,unsigned schlick)
{
    using namespace firedodo_native;
    Microsoft::WRL::ComPtr<ID3D12Device> fieldDevice;
    require(SUCCEEDED(renderer.output(0)->GetDevice(IID_PPV_ARGS(&fieldDevice))),"live field-order retained device");
    std::array<CloudReadback,9> computedAnchor;
    std::array<std::vector<float>,9> computedValues;
    std::vector<float> originalColor,originalDepth;
    require(SUCCEEDED(immutableOriginal[0].copyRgba32f(originalColor,true)) &&
        SUCCEEDED(immutableOriginal[8].copyR32f(originalDepth,true)),"live field-order immutable original independent");
    const std::vector<float> productionBefore(originalColor.size(),0.f);
    for(unsigned pass=0;pass<4;++pass) {
        const bool restore=pass==1 || pass==3;
        const auto mode=pass==0?WaterObserverIsolation::PixelOutputFieldOrderComputed:
            WaterObserverIsolation::PixelOutputFieldOrderConstantZeroLinear0;
        bool retained=false;
        require(SUCCEEDED(restore?renderer.recordOriginalReplay(source,view,retained):
            renderer.recordObserverIsolation(source,view,mode,retained)) && retained,
            "live field-order normal API preserves interface and immediately restores original");
        std::array<CloudReadback,9> localReads;
        auto& reads=pass==0?computedAnchor:localReads;
        for(unsigned plane=0;plane<9;++plane) {
            auto* resource=plane<3?renderer.output(plane):plane<8?renderer.termOutput(plane-3):renderer.depthOutput();
            require(SUCCEEDED(reads[plane].create(fieldDevice.Get(),resource,view.width,view.height)) &&
                SUCCEEDED(reads[plane].record(renderer.readbackCommands(),resource)),"live field-order copies all nine planes");
        }
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"live field-order actual queue retirement");
        const bool retired=WaterOutputShapeTestAccess::retired(renderer);
        require(retired && (restore || WaterOutputShapeTestAccess::liveFieldOrderBytecode(renderer,mode)),
            "live field-order bytecode exactly matches frozen offline compile policy and retained raster/VS/root");
        std::vector<float> fieldColor,fieldDepth;
        require(SUCCEEDED(reads[0].copyRgba32f(fieldColor,retired)) && SUCCEEDED(reads[8].copyR32f(fieldDepth,retired)),
            "live field-order decoded readbacks require actual completion");
        WaterBaselineTrace originalTrace;
        require(inspectWaterBaseline(originalColor,fieldColor,originalDepth,fieldDepth,productionBefore,originalColor,
            view.width,view.height,retired,originalTrace) && originalTrace.exactRGBA && originalTrace.exactDepth,
            "live field-order controlled fixture whole RGBA/D32 equals immutable original, no region waiver");
        unsigned restorePlanes=0;
        for(unsigned plane=0;plane<9;++plane) {
            if(restore) {
                bool exact=false;
                require(SUCCEEDED(immutableOriginal[plane].comparePixelBits(reads[plane],retired,exact)) && exact,
                    "live field-order original immediate restore exact on all nine planes");
                ++restorePlanes;
            }
            if(pass==0) require(SUCCEEDED(plane==8?reads[plane].copyR32f(computedValues[plane],retired):
                reads[plane].copyRgba32f(computedValues[plane],retired)),"live field-order independent immutable anchor");
            std::vector<float> preserved;
            require(SUCCEEDED(plane==8?computedAnchor[plane].copyR32f(preserved,retired):
                computedAnchor[plane].copyRgba32f(preserved,retired)) && waterFrameBitsEqual(preserved,computedValues[plane]),
                "live field-order all nine anchor planes survive later export and restore");
        }
        bool exactPairColor=false,exactPairDepth=false;
        if(pass==2) {
            require(SUCCEEDED(computedAnchor[0].comparePixelBits(reads[0],retired,exactPairColor)) &&
                SUCCEEDED(computedAnchor[8].comparePixelBits(reads[8],retired,exactPairDepth)),"live field-order independent whole pair bytes");
            WaterBaselineTrace pairTrace;
            require(inspectWaterBaseline(computedValues[0],fieldColor,computedValues[8],fieldDepth,productionBefore,originalColor,
                view.width,view.height,retired,pairTrace) && pairTrace.exactRGBA==exactPairColor && pairTrace.exactDepth==exactPairDepth &&
                exactPairColor && exactPairDepth,"live field-order pair byte/decoded agreement; original/full never rebased");
            std::vector<float> zeroDirect,fullDirect;
            require(SUCCEEDED(reads[4].copyRgba32f(zeroDirect,retired)) &&
                SUCCEEDED(immutableFull[4].copyRgba32f(fullDirect,retired)),"live field-order zero semantics independently decoded");
            std::size_t fullNonzero=0;
            for(std::size_t c=0;c<zeroDirect.size();++c) {
                require(waterBaselineFloatBits(zeroDirect[c])==waterBaselineFloatBits(0.f),"live field-order bit2 literal positive zero");
                fullNonzero+=fullDirect[c]!=0.f;
            }
            bool bit4Exact=false;
            require(fullNonzero>0 && SUCCEEDED(immutableFull[5].comparePixelBits(reads[5],retired,bit4Exact)) && bit4Exact,
                "live field-order nonvacuous bit2 and exact retained bit4");
        }
        std::cout<<"[INFO] Live field-order GPU clipped="<<clipped<<" schlick="<<schlick<<" pass="<<pass
            <<" factor="<<(restore?-1:pass==0?32:33)<<" restore="<<restore<<" restorePlanes="<<restorePlanes
            <<" exactPairRGBA="<<exactPairColor<<" exactPairDepth="<<exactPairDepth
            <<" rgbBitPixelsOriginal="<<originalTrace.rgbBitPixels<<" originalNotRebased=1 productionAccepted=0"<<std::endl;
    }
    std::cout<<"[PASS] Live field-order pair via normal runtime API: independent immutable anchor, whole main/D32 comparison, nonvacuous zero/bit4, exact all-nine-plane immediate original restores; controlled fixture only"<<std::endl;
}
inline void runWaterNormalGradientLiveGpu(firedodo_native::WaterRenderer& renderer,
    const firedodo_native::WaterSnapshot& source,const firedodo_native::WaterFrameView& view,
    std::array<firedodo_native::CloudReadback,9>& immutableOriginal,
    std::array<firedodo_native::CloudReadback,9>& immutableFull,bool clipped,unsigned schlick)
{
    using namespace firedodo_native;
    Microsoft::WRL::ComPtr<ID3D12Device> fieldDevice;
    require(SUCCEEDED(renderer.output(0)->GetDevice(IID_PPV_ARGS(&fieldDevice))),"live normal-gradient retained device");
    std::array<CloudReadback,9> computedAnchor;
    std::array<std::vector<float>,9> computedValues;
    std::vector<float> originalColor,originalDepth;
    require(SUCCEEDED(immutableOriginal[0].copyRgba32f(originalColor,true)) &&
        SUCCEEDED(immutableOriginal[8].copyR32f(originalDepth,true)),"live normal-gradient immutable original independent");
    const std::vector<float> productionBefore(originalColor.size(),0.f);
    for(unsigned pass=0;pass<4;++pass) {
        const bool restore=pass==1 || pass==3;
        const auto mode=pass==0?WaterObserverIsolation::PixelNormalGradientComputed:
            WaterObserverIsolation::PixelNormalGradientConstantZeroLinear0;
        bool retained=false;
        require(SUCCEEDED(restore?renderer.recordOriginalReplay(source,view,retained):
            renderer.recordObserverIsolation(source,view,mode,retained)) && retained,
            "live normal-gradient normal API preserves interface and immediately restores original");
        std::array<CloudReadback,9> localReads;
        auto& reads=pass==0?computedAnchor:localReads;
        for(unsigned plane=0;plane<9;++plane) {
            auto* resource=plane<3?renderer.output(plane):plane<8?renderer.termOutput(plane-3):renderer.depthOutput();
            require(SUCCEEDED(reads[plane].create(fieldDevice.Get(),resource,view.width,view.height)) &&
                SUCCEEDED(reads[plane].record(renderer.readbackCommands(),resource)),"live normal-gradient copies all nine planes");
        }
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"live normal-gradient actual queue retirement");
        const bool retired=WaterOutputShapeTestAccess::retired(renderer);
        require(retired && (restore || WaterOutputShapeTestAccess::liveFieldOrderBytecode(renderer,mode,true)),
            "live normal-gradient bytecode exactly matches frozen offline compile policy and retained raster/VS/root");
        std::vector<float> fieldColor,fieldDepth;
        require(SUCCEEDED(reads[0].copyRgba32f(fieldColor,retired)) && SUCCEEDED(reads[8].copyR32f(fieldDepth,retired)),
            "live normal-gradient decoded readbacks require actual completion");
        WaterBaselineTrace originalTrace;
        require(inspectWaterBaseline(originalColor,fieldColor,originalDepth,fieldDepth,productionBefore,originalColor,
            view.width,view.height,retired,originalTrace) && originalTrace.exactRGBA && originalTrace.exactDepth,
            "live normal-gradient controlled fixture whole RGBA/D32 equals immutable original, no region waiver");
        unsigned restorePlanes=0;
        for(unsigned plane=0;plane<9;++plane) {
            if(restore) {
                bool exact=false;
                require(SUCCEEDED(immutableOriginal[plane].comparePixelBits(reads[plane],retired,exact)) && exact,
                    "live normal-gradient original immediate restore exact on all nine planes");
                ++restorePlanes;
            }
            if(pass==0) require(SUCCEEDED(plane==8?reads[plane].copyR32f(computedValues[plane],retired):
                reads[plane].copyRgba32f(computedValues[plane],retired)),"live normal-gradient independent immutable anchor");
            std::vector<float> preserved;
            require(SUCCEEDED(plane==8?computedAnchor[plane].copyR32f(preserved,retired):
                computedAnchor[plane].copyRgba32f(preserved,retired)) && waterFrameBitsEqual(preserved,computedValues[plane]),
                "live normal-gradient all nine anchor planes survive later export and restore");
        }
        bool exactPairColor=false,exactPairDepth=false;
        if(pass==2) {
            require(SUCCEEDED(computedAnchor[0].comparePixelBits(reads[0],retired,exactPairColor)) &&
                SUCCEEDED(computedAnchor[8].comparePixelBits(reads[8],retired,exactPairDepth)),"live normal-gradient independent whole pair bytes");
            WaterBaselineTrace pairTrace;
            require(inspectWaterBaseline(computedValues[0],fieldColor,computedValues[8],fieldDepth,productionBefore,originalColor,
                view.width,view.height,retired,pairTrace) && pairTrace.exactRGBA==exactPairColor && pairTrace.exactDepth==exactPairDepth &&
                exactPairColor && exactPairDepth,"live normal-gradient pair byte/decoded agreement; original/full never rebased");
            std::vector<float> zeroDirect,fullDirect;
            require(SUCCEEDED(reads[4].copyRgba32f(zeroDirect,retired)) &&
                SUCCEEDED(immutableFull[4].copyRgba32f(fullDirect,retired)),"live normal-gradient zero semantics independently decoded");
            std::size_t fullNonzero=0;
            for(std::size_t c=0;c<zeroDirect.size();++c) {
                require(waterBaselineFloatBits(zeroDirect[c])==waterBaselineFloatBits(0.f),"live normal-gradient bit2 literal positive zero");
                fullNonzero+=fullDirect[c]!=0.f;
            }
            bool bit4Exact=false;
            require(fullNonzero>0 && SUCCEEDED(immutableFull[5].comparePixelBits(reads[5],retired,bit4Exact)) && bit4Exact,
                "live normal-gradient nonvacuous bit2 and exact retained bit4");
        }
        std::cout<<"[INFO] Live normal-gradient GPU clipped="<<clipped<<" schlick="<<schlick<<" pass="<<pass
            <<" factor="<<(restore?-1:pass==0?34:35)<<" restore="<<restore<<" restorePlanes="<<restorePlanes
            <<" exactPairRGBA="<<exactPairColor<<" exactPairDepth="<<exactPairDepth
            <<" rgbBitPixelsOriginal="<<originalTrace.rgbBitPixels<<" originalNotRebased=1 productionAccepted=0"<<std::endl;
    }
    std::cout<<"[PASS] Live normal-gradient pair via normal runtime API: independent immutable anchor, whole main/D32 comparison, nonvacuous zero/bit4, exact all-nine-plane immediate original restores; controlled fixture only"<<std::endl;
}
inline void runWaterNormalSamplePrecisionLiveGpu(firedodo_native::WaterRenderer& renderer,
    const firedodo_native::WaterSnapshot& source,const firedodo_native::WaterFrameView& view,
    std::array<firedodo_native::CloudReadback,9>& immutableOriginal,
    std::array<firedodo_native::CloudReadback,9>& immutableFull,bool clipped,unsigned schlick)
{
    using namespace firedodo_native;
    Microsoft::WRL::ComPtr<ID3D12Device> fieldDevice;
    require(SUCCEEDED(renderer.output(0)->GetDevice(IID_PPV_ARGS(&fieldDevice))),"live normal-sample-precision retained device");
    std::array<CloudReadback,9> computedAnchor;
    std::array<std::vector<float>,9> computedValues;
    std::vector<float> originalColor,originalDepth;
    require(SUCCEEDED(immutableOriginal[0].copyRgba32f(originalColor,true)) &&
        SUCCEEDED(immutableOriginal[8].copyR32f(originalDepth,true)),"live normal-sample-precision immutable original independent");
    const std::vector<float> productionBefore(originalColor.size(),0.f);
    for(unsigned pass=0;pass<4;++pass) {
        const bool restore=pass==1 || pass==3;
        const auto mode=pass==0?WaterObserverIsolation::PixelNormalSamplePreciseComputed:
            WaterObserverIsolation::PixelNormalSamplePreciseConstantZeroLinear0;
        bool retained=false;
        require(SUCCEEDED(restore?renderer.recordOriginalReplay(source,view,retained):
            renderer.recordObserverIsolation(source,view,mode,retained)) && retained,
            "live normal-sample-precision normal API preserves interface and immediately restores original");
        std::array<CloudReadback,9> localReads;
        auto& reads=pass==0?computedAnchor:localReads;
        for(unsigned plane=0;plane<9;++plane) {
            auto* resource=plane<3?renderer.output(plane):plane<8?renderer.termOutput(plane-3):renderer.depthOutput();
            require(SUCCEEDED(reads[plane].create(fieldDevice.Get(),resource,view.width,view.height)) &&
                SUCCEEDED(reads[plane].record(renderer.readbackCommands(),resource)),"live normal-sample-precision copies all nine planes");
        }
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"live normal-sample-precision actual queue retirement");
        const bool retired=WaterOutputShapeTestAccess::retired(renderer);
        require(retired && (restore || WaterOutputShapeTestAccess::liveFieldOrderBytecode(renderer,mode,false,true)),
            "live normal-sample-precision bytecode exactly matches frozen offline compile policy and retained raster/VS/root");
        std::vector<float> fieldColor,fieldDepth;
        require(SUCCEEDED(reads[0].copyRgba32f(fieldColor,retired)) && SUCCEEDED(reads[8].copyR32f(fieldDepth,retired)),
            "live normal-sample-precision decoded readbacks require actual completion");
        WaterBaselineTrace originalTrace;
        require(inspectWaterBaseline(originalColor,fieldColor,originalDepth,fieldDepth,productionBefore,originalColor,
            view.width,view.height,retired,originalTrace) && originalTrace.alphaBitPixels==0 && originalTrace.exactDepth &&
            originalTrace.coverageAdded==0 && originalTrace.coverageLost==0,
            "live normal-sample-precision candidate RGB measured against immutable original; alpha/coverage/D32 exact");
        unsigned restorePlanes=0;
        for(unsigned plane=0;plane<9;++plane) {
            if(restore) {
                bool exact=false;
                require(SUCCEEDED(immutableOriginal[plane].comparePixelBits(reads[plane],retired,exact)) && exact,
                    "live normal-sample-precision original immediate restore exact on all nine planes");
                ++restorePlanes;
            }
            if(pass==0) require(SUCCEEDED(plane==8?reads[plane].copyR32f(computedValues[plane],retired):
                reads[plane].copyRgba32f(computedValues[plane],retired)),"live normal-sample-precision independent immutable anchor");
            std::vector<float> preserved;
            require(SUCCEEDED(plane==8?computedAnchor[plane].copyR32f(preserved,retired):
                computedAnchor[plane].copyRgba32f(preserved,retired)) && waterFrameBitsEqual(preserved,computedValues[plane]),
                "live normal-sample-precision all nine anchor planes survive later export and restore");
        }
        bool exactPairColor=false,exactPairDepth=false;
        if(pass==2) {
            require(SUCCEEDED(computedAnchor[0].comparePixelBits(reads[0],retired,exactPairColor)) &&
                SUCCEEDED(computedAnchor[8].comparePixelBits(reads[8],retired,exactPairDepth)),"live normal-sample-precision independent whole pair bytes");
            WaterBaselineTrace pairTrace;
            require(inspectWaterBaseline(computedValues[0],fieldColor,computedValues[8],fieldDepth,productionBefore,originalColor,
                view.width,view.height,retired,pairTrace) && pairTrace.exactRGBA==exactPairColor && pairTrace.exactDepth==exactPairDepth &&
                exactPairDepth,"live normal-sample-precision pair byte/decoded agreement; original/full never rebased");
            std::vector<float> zeroDirect,fullDirect;
            require(SUCCEEDED(reads[4].copyRgba32f(zeroDirect,retired)) &&
                SUCCEEDED(immutableFull[4].copyRgba32f(fullDirect,retired)),"live normal-sample-precision zero semantics independently decoded");
            std::size_t fullNonzero=0;
            for(std::size_t c=0;c<zeroDirect.size();++c) {
                require(waterBaselineFloatBits(zeroDirect[c])==waterBaselineFloatBits(0.f),"live normal-sample-precision bit2 literal positive zero");
                fullNonzero+=fullDirect[c]!=0.f;
            }
            bool bit4Exact=false;
            require(fullNonzero>0 && SUCCEEDED(immutableFull[5].comparePixelBits(reads[5],retired,bit4Exact)) && bit4Exact,
                "live normal-sample-precision nonvacuous bit2 and exact retained bit4");
        }
        std::cout<<"[INFO] Live normal-sample-precision GPU clipped="<<clipped<<" schlick="<<schlick<<" pass="<<pass
            <<" factor="<<(restore?-1:pass==0?36:37)<<" restore="<<restore<<" restorePlanes="<<restorePlanes
            <<" exactPairRGBA="<<exactPairColor<<" exactPairDepth="<<exactPairDepth
            <<" rgbBitPixelsOriginal="<<originalTrace.rgbBitPixels<<" originalNotRebased=1 productionAccepted=0"<<std::endl;
    }
    std::cout<<"[PASS] Live normal-sample-precision pair via normal runtime API: independent immutable anchor, whole main/D32 comparison, nonvacuous zero/bit4, exact all-nine-plane immediate original restores; controlled fixture only"<<std::endl;
}
}
