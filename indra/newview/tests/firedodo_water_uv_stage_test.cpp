// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Runtime-extent companion must match the independent literal-size UV model.
// Synthetic inputMode0 fixtures only; actual live optics require a fresh capture.
#define NOMINMAX
#include <utility>
#include "../firedodo_native_water_renderer.h"
#include "../firedodo_water_uv_owner_probe.h"
#include "../firedodo_water_uv_optics_probe.h"
#define FIREDODO_WATER_UV_SHADER_FIXTURE_ONLY
#include "firedodo_water_uv_shader_test.cpp"
#undef FIREDODO_WATER_UV_SHADER_FIXTURE_ONLY

int main() {
    {
        WaterUvOpticsSample original,candidate;
        original.waves[4][3]=5; original.sampling[4][2]=1;
        original.refraction[3][3]=1; candidate=original;
        candidate.waves[2][0]=.5f; candidate.waves[3][0]=.25f; candidate.waves[4][0]=-.5f;
        candidate.refraction[1]={.25f,.125f,.125f,.25f}; candidate.refraction[3][3]=2;
        WaterUvOpticsTrace trace;
        require(makeWaterUvOpticsTrace(original,candidate,32,16,true,trace) && trace.complete &&
            trace.referenceExact && trace.waterZExact && trace.refractionDelta.guardMismatch &&
            std::abs(trace.weightedNormalDelta[0]-.15)<1e-14 &&
            trace.warpTexelDelta==std::array<double,2>{8,2} &&
            trace.finalTexelDelta==std::array<double,2>{4,4},"paired wave/refraction algebra uses literal samples and extents");
        const auto reject=[&](const WaterUvOpticsSample& bad,bool controls=true,unsigned w=32) {
            trace.complete=true;
            require(!makeWaterUvOpticsTrace(original,bad,w,16,controls,trace) && !trace.complete &&
                trace.weightedNormalDelta==std::array<double,3>{},"failed optics gate clears publication");
        };
        reject(candidate,false); reject(candidate,true,0); reject(candidate,true,4097);
        auto bad=candidate; bad.sampling[4][2]=0; reject(bad);
        bad=candidate; bad.refraction[3][3]=0; reject(bad);
        bad=candidate; bad.waves[2][0]=std::numeric_limits<float>::quiet_NaN(); reject(bad);
        bad=candidate; bad.refraction[2][0]=2; reject(bad);
        WaterRefractionPacket controlled=original.refraction;
        require(waterUvGuardInputsExact(original.refraction,controlled,-1,false),"inactive guard packet retains all inputs");
        controlled[3][3]=2;
        require(waterUvGuardInputsExact(original.refraction,controlled,1,true),"literal-only active guard marker");
        controlled[2][3]=1;
        require(!waterUvGuardInputsExact(original.refraction,controlled,1,true),"literal must not replace exported actual warped Z");
        controlled=original.refraction; controlled[0][0]=.1f;
        require(!waterUvGuardInputsExact(original.refraction,controlled,-1,false),"pre-guard UV mutation rejected");
        require(!waterUvGuardInputsExact(original.refraction,original.refraction,
            std::numeric_limits<float>::quiet_NaN(),false),"nonfinite literal rejected even inactive");
        std::cout<<"[PASS] UV optics trace: same-pixel literal weighted normals, texel deltas and categorical guard; retirement/main-control/finite/marker/depth/extent rejection clears publication"<<std::endl;
    }
    {
        std::vector<WaterDraw> draws(2); draws[0].indexCount=3; draws[1].firstIndex=3; draws[1].indexCount=3;
        std::vector<NativeWaterVertexOutput> vertices(6);
        for(auto& vertex:vertices) vertex.clip={0,0,.5f,1};
        vertices[3].clip[0]=2;
        const std::vector<float> original={0,0,0,0,.1f,.2f,1,1,.3f,.4f,2,2};
        auto candidate=original; WaterUvOwnerTrace result;
        const auto check=[&](const std::vector<float>& values,bool retired=true) {
            result.complete=true;
            const bool ok=makeWaterUvOwnerTrace(original,values,draws,vertices,3,1,retired,result);
            require(ok==result.complete,"UV owner failure clears publication"); return ok;
        };
        require(check(candidate) && result.exact && result.covered==2 && result.clippedPixels==1 &&
            result.originalSOFallback==std::vector<unsigned char>({0,0,1}),"full owner and independent SO fallback mask");
        candidate[4]=9; require(check(candidate) && result.exact,"UV channels may change without changing primitive owners");
        candidate[6]=2; candidate[7]=2;
        require(check(candidate) && !result.exact && result.changedPixels==1,"valid wrong owner is measured, never exact");
        candidate=original; candidate[6]=1.5f; require(!check(candidate),"fractional ID rejected");
        candidate=original; candidate[7]=2; require(!check(candidate),"owner outside declared draw rejected");
        candidate=original; candidate[2]=1; require(!check(candidate),"clear and draw contradiction rejected");
        candidate=original; candidate[0]=std::numeric_limits<float>::quiet_NaN(); require(!check(candidate),"nonfinite full packet rejected");
        require(!check(original,false),"unretired owner cannot publish");
        candidate=original; candidate.pop_back(); require(!check(candidate),"incomplete whole owner image rejected");
        vertices[3].clip[0]=std::numeric_limits<float>::infinity(); require(!check(original),"nonfinite original SO not a fallback proof");
        std::cout<<"[PASS] UV whole-owner controls: UV-only edits, exact IDs, valid wrong-owner negative, draw/range/finite/size/retirement admission and original SO fallback classification"<<std::endl;
    }
    Com<ID3D12Debug> debug; const bool enabled=SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));
    if(enabled) debug->EnableDebugLayer();
    Com<ID3D12Device> device; Com<ID3D12CommandQueue> queue; Com<ID3D12InfoQueue> info;
    require(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"runtime UV device");
    D3D12_COMMAND_QUEUE_DESC desc={}; desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"runtime UV queue");
    device.As(&info); UvPipelines independent(device.Get());
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic;
    WaterGraphicsPipeline pipeline;
    std::string diagnostics;
    require(pipeline.createUvStages(device.Get())==E_UNEXPECTED,"non-interpolation UV creation rejected");
    require(SUCCEEDED(pipeline.create(device.Get(),config,&diagnostics,
        true,false,false,false,false,false,false,false,false,false,false,true,false,false,false,true)),
        "actual interpolation pipeline");
    require(SUCCEEDED(pipeline.createUvStages(device.Get(),&diagnostics)),"private runtime UV stages");
    auto* root=pipeline.uvStageRoot();
    require(root && SUCCEEDED(pipeline.createUvStages(device.Get())) && root==pipeline.uvStageRoot(),
        "runtime UV cache retains root");
    require(!pipeline.uvStagePipeline(WaterUvStage::None) &&
        !pipeline.uvStagePipeline(static_cast<WaterUvStage>(99)) &&
        !validWaterUvStage(static_cast<WaterUvStage>(99)),"invalid UV stage rejected");
    require(!validWaterUvObservation(static_cast<WaterUvObservation>(99)) &&
        !pipeline.uvStagePipeline(WaterUvStage::Correction,static_cast<WaterUvObservation>(99)) &&
        FAILED(pipeline.createUvStages(device.Get(),nullptr,static_cast<WaterUvObservation>(99))),
        "invalid UV observation cannot return cached pipeline");
    for(unsigned observation=1;observation<4;++observation) {
        if(FAILED(pipeline.createUvStages(device.Get(),&diagnostics,static_cast<WaterUvObservation>(observation)))) {
            std::cerr<<diagnostics<<std::endl; require(false,"private optics observer compile");
        }
        require(root==pipeline.uvStageRoot(),"private optics observers reuse same root ABI");
    }
    const float extent[]={float(width),float(height)},degenerate[]={0,0};
    const float wrongExtent[]={float(width),float(height+7)};
    for(unsigned scenario=0;scenario<2;++scenario) for(unsigned permutation=0;permutation<2;++permutation) {
        UvFixture fixture(permutation,scenario);
        const auto baseline=render(device.Get(),queue.Get(),independent,fixture,0,false,&fixture.constants);
        const auto expected=render(device.Get(),queue.Get(),independent,fixture,2,false,&fixture.constants);
        const auto draw=[&](WaterUvStage stage,const float* dimensions) {
            return render(device.Get(),queue.Get(),independent,fixture,0,false,&fixture.constants,
                pipeline.uvStagePipeline(stage),root,dimensions);
        };
        const auto pass=draw(WaterUvStage::PassThrough,extent);
        const auto candidate=draw(WaterUvStage::Correction,extent);
        const auto fallback=draw(WaterUvStage::Correction,degenerate);
        const auto negative=draw(WaterUvStage::Correction,wrongExtent);
        require(exactImage(baseline,pass),"runtime inactive all nine original planes bit-exact");
        require(exactImage(candidate,expected),"runtime UV companion all nine independent-model planes bit-exact");
        require(exactImage(baseline,fallback),"degenerate viewport full fallback original all nine planes bit-exact");
        require(!exactImage(candidate,negative),"runtime extent is bound and non-vacuous");
        require(exactPlane(baseline[8],negative[8]),"wrong-extent negative control cannot move depth");
        require(exactImage(candidate,draw(WaterUvStage::Correction,extent)) &&
            exactImage(baseline,draw(WaterUvStage::PassThrough,extent)),"retired runtime repeat/restore exact");
        for(unsigned observation=1;observation<4;++observation) for(unsigned mode=0;mode<2;++mode) {
            const auto stage=mode?WaterUvStage::Correction:WaterUvStage::PassThrough;
            const auto& expectedMain=mode?candidate:baseline;
            const auto observed=render(device.Get(),queue.Get(),independent,fixture,0,false,&fixture.constants,
                pipeline.uvStagePipeline(stage,static_cast<WaterUvObservation>(observation)),root,extent);
            for(unsigned plane: {0u,1u,2u,8u})
                require(exactPlane(expectedMain[plane],observed[plane]),"six private optics observations retain entire synthetic main MRTs and D32");
            if(observation==1) require(exactPlane(observed[3],expectedMain[3]),
                "wave observer exposes actual same corrected/original first four UVs");
        }
        std::cout<<"WaterUvRuntime scenario="<<scenario<<" permutation="<<permutation
            <<" originalInactiveExact=1 independentAllNineExact=1 degenerateFallbackExact=1 wrongExtentRejected=1"
            <<" repeatRestoreExact=1 sixOpticsObserversMainExact=1 actualVSRetained=1 wrappedPSNotOriginalBytecode=1 liveOpticsMeasured=0"<<std::endl;
    }
    // Compile/create mixed precision used by live capture, without claiming
    // live rendering evidence from this PSO-only format check.
    TerrainPipelineConfig fp16;
    fp16.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
    WaterGraphicsPipeline mixed;
    require(SUCCEEDED(mixed.create(device.Get(),fp16,&diagnostics,
        true,false,false,false,false,false,false,false,false,false,false,true,false,false,false,true)) &&
        SUCCEEDED(mixed.createUvStages(device.Get(),&diagnostics)),"live-format UV PSO creation");
    unsigned errors=0;
    if(info) for(UINT64 i=0;i<info->GetNumStoredMessagesAllowedByRetrievalFilter();++i) {
        SIZE_T size=0; info->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(info->GetMessage(i,message,&size)),"runtime UV debug retrieval");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) {
            ++errors; std::cerr<<message->pDescription<<std::endl;
        }
    }
    std::cout<<"WaterUvRuntimeDebug enabled="<<enabled<<" errors="<<errors<<std::endl;
    require(!errors,"no UV runtime validation errors");
    std::cout<<"[PASS] Runtime private UV companion retains synthetic original control and independent nine-plane correction; live optics and production NOT certified"<<std::endl;
}
