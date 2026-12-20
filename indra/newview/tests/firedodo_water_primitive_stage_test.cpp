// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// No window/viewer/login. CPU admission negatives plus resource-bearing D3D12
// renderer integration; live captured scene/color admission remains separate.
#define NOMINMAX
#define FIREDODO_WATER_OUTPUT_SHAPE_TEST
#include <windows.h>
#include <d3d12sdklayers.h>
#include <iostream>
#include <cstdlib>
#include <limits>
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"d3dcompiler.lib")
static void require(bool ok,const char* message) {
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
#include "../firedodo_water_primitive_stage_probe.h"
#include "../firedodo_native_cloud_readback.h"
#include "firedodo_water_frame_stage_test.h"
#include "firedodo_water_baseline_test.h"
#include "firedodo_water_neighborhood_test.h"
#include "firedodo_native_water_pipeline_test.h"
#include "firedodo_water_uv_load_frame_test.h"
#include "firedodo_water_uv_depth_test.h"
#include "firedodo_water_uv_guard_frame_test.h"
#include "firedodo_water_uv_folded_frame_test.h"

static void runAdmission() {
    using namespace firedodo_native;
    WaterPrimitiveStageSample baseline;
    baseline.complete=true; baseline.depth=.4f; baseline.color={.1f,.2f,.3f,1};
    baseline.packet[0]={.1f,.2f,.3f,.4f}; baseline.packet[1]={.5f,.6f,3,2};
    baseline.packet[3]={0,0,1,1}; baseline.packet[4]={.2f,.3f,.2f,1};
    std::vector<WaterDraw> draws(2); draws[0].indexCount=6; draws[1].firstIndex=6; draws[1].indexCount=3;
    std::vector<NativeWaterVertexOutput> vertices(9); for(auto& v:vertices) v.clip={0,0,.5f,1};
    WaterFragmentOwnership expected{2,1,0,true};
    std::array<float,6> glUV={.1f,.2f,.3f,.4f,.5f,.6f}; const auto glColor=baseline.color;
    WaterPrimitiveStageTrace result;
    const auto check=[&](WaterPrimitiveStage stage,const WaterPrimitiveStageSample& sample,bool original=true,bool pass=true) {
        result.complete=true;
        const bool ok=makeWaterPrimitiveStageTrace(stage,baseline,sample,glColor,glUV,draws,vertices,expected,original,pass,result);
        require(ok==result.complete,"failed trace clears publication"); return ok;
    };
    require(check(WaterPrimitiveStage::PassThrough,baseline) && result.unchanged && !result.baselineSOClipped &&
        result.baselineUVError==0 && result.candidateRGBError==0,"exact original admission and two-draw owner");
    require(!check(WaterPrimitiveStage::None,baseline) && !check(static_cast<WaterPrimitiveStage>(99),baseline) &&
        !check(WaterPrimitiveStage::ViewportGate,baseline,false) && !check(WaterPrimitiveStage::ViewportGate,baseline,true,false),
        "private selectors and BOTH prior admission gates are mandatory");
    auto candidate=baseline; candidate.packet[0][0]+=.001f;
    require(!check(WaterPrimitiveStage::PassThrough,candidate) && check(WaterPrimitiveStage::ViewportGate,candidate) &&
        !result.unchanged && result.candidateUVError>0,"changed inside sample is measured, not declared improved");
    vertices[6].clip[0]=2;
    require(!check(WaterPrimitiveStage::ViewportGate,candidate) && check(WaterPrimitiveStage::ViewportGate,baseline) &&
        result.baselineSOClipped,"clipped conservative fallback must remain exactly unchanged");
    vertices[6].clip={0,0,.5f,1};
    candidate=baseline; candidate.depth+=.051f;
    require(!check(WaterPrimitiveStage::ViewportGate,candidate),"existing .05 depth gate is not widened");
    candidate.depth=.41f; require(check(WaterPrimitiveStage::ViewportGate,candidate),"inside depth delta below unchanged bound is reported");
    for(float depth:{-1.f,1.f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}) {
        candidate=baseline; candidate.depth=depth;
        require(!check(WaterPrimitiveStage::ViewportGate,candidate),"clear/invalid/nonfinite depth rejected");
    }
    for(unsigned row=0;row<5;++row) for(unsigned c=0;c<4;++c) {
        candidate=baseline; candidate.packet[row][c]=std::numeric_limits<float>::quiet_NaN();
        require(!check(WaterPrimitiveStage::ViewportGate,candidate),"all twenty packet components must be finite");
    }
    for(unsigned c=0;c<4;++c) {
        candidate=baseline; candidate.color[c]=std::numeric_limits<float>::infinity();
        require(!check(WaterPrimitiveStage::ViewportGate,candidate),"all RGBA components must be finite");
    }
    for(auto bad: {std::array<float,2>{2,2},std::array<float,2>{3,1},std::array<float,2>{3.5f,2},std::array<float,2>{0,0}}) {
        candidate=baseline; candidate.packet[1][2]=bad[0]; candidate.packet[1][3]=bad[1];
        require(!check(WaterPrimitiveStage::ViewportGate,candidate),"wrong primitive/draw, range, fraction and clear metadata rejected");
    }
    candidate=baseline; candidate.complete=false;
    require(!check(WaterPrimitiveStage::ViewportGate,candidate),"incomplete readback rejected");
    candidate=baseline; expected.localPrimitive=1;
    require(!check(WaterPrimitiveStage::ViewportGate,candidate),"local owner cannot disagree with original range"); expected.localPrimitive=0;
    vertices[6].clip[0]=std::numeric_limits<float>::infinity();
    require(!check(WaterPrimitiveStage::ViewportGate,candidate),"nonfinite original SO not classified as agreement");
    vertices.pop_back(); require(!check(WaterPrimitiveStage::ViewportGate,candidate),"truncated original SO rejected");
    std::cout<<"[PASS] Primitive trace admission negatives: prior gates, exact pass/fallback, ownership, .05 depth bound, finite packets and unpublished failures"<<std::endl;
}

static void runScalarPoints(ID3D12Device* device,ID3D12CommandQueue* queue) {
    using namespace firedodo_native;
    constexpr unsigned width=5,height=3;
    for(unsigned components:{1u,4u}) {
        std::vector<float> values(width*height*components);
        for(unsigned p=0;p<values.size();++p) values[p]=float(p+1)/32;
        WaterFloatTextureUpload texture; CloudCommandContext commands;
        auto changedValues=values;
        changedValues.back()=std::nextafter(changedValues.back(),std::numeric_limits<float>::infinity());
        WaterFloatTextureUpload changedTexture,wrongFormatTexture,wrongExtentTexture;
        require(SUCCEEDED(texture.create(device,width,height,values,components)) &&
            SUCCEEDED(changedTexture.create(device,width,height,changedValues,components)) &&
            SUCCEEDED(wrongFormatTexture.create(device,width,height,std::vector<float>(width*height*(components==1?4u:1u)),components==1?4u:1u)) &&
            SUCCEEDED(wrongExtentTexture.create(device,width+1,height,std::vector<float>((width+1)*height*components),components)) &&
            SUCCEEDED(commands.create(device,queue)),"non-square scalar/RGBA row-padding fixture");
        for(unsigned repeat=0;repeat<2;++repeat) {
            CloudReadback read; float scalar=9;
            std::array<CloudReadback,4> pairs;
            require(SUCCEEDED(read.create(device,texture.texture.Get(),width,height)) &&
                FAILED(read.copyR32fPixel(0,0,scalar)) && scalar==0,"unrecorded scalar point cannot publish stale output");
            bool exact=true;
            require(FAILED(read.comparePixelBits(read,true,exact)) && !exact,"unrecorded raw comparison clears publication");
            require(FAILED(read.comparePixelBitsOutsidePoint(read,true,0,0,exact)) && !exact,
                "unrecorded outside-point control cannot publish stale equality");
            require(SUCCEEDED(commands.begin()),"retired scalar-copy context starts");
            if(repeat==0) {
                require(texture.record(commands.list()),"known scalar ramp upload");
                D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Transition={texture.texture.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE};
                commands.list()->ResourceBarrier(1,&barrier);
                for(auto* upload: {&changedTexture,&wrongFormatTexture,&wrongExtentTexture}) {
                    require(upload->record(commands.list()),"raw byte negative fixture upload");
                    barrier.Transition.pResource=upload->texture.Get();
                    commands.list()->ResourceBarrier(1,&barrier);
                }
            }
            ID3D12Resource* sources[]={texture.texture.Get(),changedTexture.texture.Get(),
                wrongFormatTexture.texture.Get(),wrongExtentTexture.texture.Get()};
            for(unsigned p=0;p<4;++p)
                require(SUCCEEDED(pairs[p].create(device,sources[p],p==3?width+1:width,height)) &&
                    SUCCEEDED(pairs[p].record(commands.list(),sources[p])),"raw equality/one-bit/format/extent whole copies");
            require(SUCCEEDED(read.record(commands.list(),texture.texture.Get())) &&
                SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"whole scalar copy retires before point reads");
            require(SUCCEEDED(read.comparePixelBits(pairs[0],true,exact)) && exact &&
                SUCCEEDED(pairs[0].comparePixelBits(read,true,exact)) && exact,
                "every padded-row pixel byte matches independent readback in both directions");
            require(SUCCEEDED(read.comparePixelBits(pairs[1],true,exact)) && !exact,
                "one final-channel bit in final row cannot hide in padding or a hash");
            if(components==4) {
                std::vector<float> original,fresh;
                require(SUCCEEDED(read.copyRgba32f(original,true)) && SUCCEEDED(pairs[1].copyRgba32f(fresh,true)),
                    "retired padded-row GPU pair decoded for baseline localization");
                const std::vector<float> depth(width*height,.4f),before(width*height*4,0);
                WaterBaselineTrace trace;
                require(inspectWaterBaseline(original,fresh,depth,depth,before,original,width,height,true,trace) &&
                    !trace.exactRGBA && trace.exactDepth && trace.rgbaBitPixels==1 && trace.alphaOnlyPixels==1 &&
                    trace.rgbBitPixels==0 && trace.first.x==width-1 && trace.first.y==0 &&
                    trace.worstAlpha.originalBits[3]!=trace.worstAlpha.freshBits[3] && trace.coverageAdded==0 && trace.coverageLost==0,
                    "actual GPU final-alpha one-bit difference localizes at correct bottom-origin corner without admitting equality");
            }
            require(SUCCEEDED(read.comparePixelBitsOutsidePoint(pairs[1],true,width-1,0,exact)) && exact &&
                SUCCEEDED(read.comparePixelBitsOutsidePoint(pairs[1],true,width-2,0,exact)) && !exact &&
                SUCCEEDED(read.comparePixelBitsOutsidePoint(pairs[1],true,width-1,height-1,exact)) && !exact,
                "single-pixel exception excludes only exact bottom-origin pixel, not neighbor or wrong row");
            require(FAILED(read.comparePixelBitsOutsidePoint(pairs[1],false,width-1,0,exact)) && !exact &&
                FAILED(read.comparePixelBitsOutsidePoint(pairs[1],true,width,0,exact)) && !exact &&
                FAILED(read.comparePixelBitsOutsidePoint(pairs[2],true,width-1,0,exact)) && !exact &&
                FAILED(read.comparePixelBitsOutsidePoint(pairs[3],true,width-1,0,exact)) && !exact,
                "outside-point control rejects unretired/bounds/format/extent and clears result");
            require(FAILED(read.comparePixelBits(pairs[0],false,exact)) && !exact &&
                FAILED(read.comparePixelBits(pairs[2],true,exact)) && !exact &&
                FAILED(read.comparePixelBits(pairs[3],true,exact)) && !exact,
                "unretired/wrong-format/wrong-extent exact controls reject without stale equality");
            for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) for(bool bottom:{false,true}) {
                const unsigned row=bottom?height-1-y:y;
                const float expected=values[(row*width+x)*components];
                scalar=9; std::array<float,4> rgba{9,9,9,9};
                if(components==1) {
                    require(SUCCEEDED(read.copyR32fPixel(x,y,scalar,bottom)) && scalar==expected &&
                        FAILED(read.copyRgbaPixel(x,y,rgba,bottom)) && rgba==std::array<float,4>{},
                        "typed R32_FLOAT ramp point and both origins; RGBA contract stays strict");
                } else {
                    require(FAILED(read.copyR32fPixel(x,y,scalar,bottom)) && scalar==0 &&
                        SUCCEEDED(read.copyRgbaPixel(x,y,rgba,bottom)) && rgba[0]==expected,
                        "RGBA rejects scalar reader while retaining exact original RGBA export");
                }
            }
            require(FAILED(read.copyR32fPixel(width,0,scalar)) && scalar==0 &&
                FAILED(read.copyR32fPixel(0,height,scalar)) && scalar==0,"out-of-range scalar points clear publication");
        }
    }
    std::cout<<"[PASS] Typed scalar and raw exact readback: padded 5x3 ramp, both row origins, all pixel bytes, final-row/channel one-bit negative, wrong-format/extent/unrecorded/unretired/bounds rejection, unchanged RGBA contract and repeated retirement"<<std::endl;
}

int main() {
    using namespace firedodo_native;
    runAdmission();
    runWaterUvDepthAdmission();
    runWaterUvGuardFrameAdmission();
    runFrameStageAdmission();
    runWaterBaselineAdmission();
    runFrameStageLocalization();
    runUvFoldedFrameAdmission();
    runWaterNeighborhoodAdmission();
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;
    const bool debugEnabled=SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));
    if(debugEnabled) debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"hardware native device");
    D3D12_COMMAND_QUEUE_DESC desc={}; desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"private direct queue");
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> info; device.As(&info);
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic;
    WaterGraphicsPipeline plain,observer;
    require(SUCCEEDED(plain.create(device.Get(),config)) && FAILED(plain.createPrimitiveStages(device.Get())) &&
        SUCCEEDED(observer.create(device.Get(),config,nullptr,
            true,false,false,false,false,false,false,false,false,false,false,true,false,false,false,true)),
        "only isolated interpolation pipeline can create a companion");
    const auto vertex=observer.vertexBytecode(),pixel=observer.pixelBytecode();
    auto* root=observer.root(); auto* raster=observer.pipeline();
    require(FAILED(observer.createPrimitiveStages(nullptr)) && SUCCEEDED(observer.createPrimitiveStages(device.Get())) &&
        observer.root()==root && observer.pipeline()==raster && observer.vertexBytecode().pShaderBytecode==vertex.pShaderBytecode &&
        observer.vertexBytecode().BytecodeLength==vertex.BytecodeLength && observer.pixelBytecode().pShaderBytecode==pixel.pShaderBytecode &&
        observer.pixelBytecode().BytecodeLength==pixel.BytecodeLength,"original roots, PSO and VS/PS blobs are retained exactly");
    auto* companion=observer.primitiveStageRoot(); auto* gate=observer.primitiveStagePipeline(WaterPrimitiveStage::ViewportGate);
    require(companion!=root && gate && observer.primitiveStagePipeline(WaterPrimitiveStage::PassThrough) &&
        SUCCEEDED(observer.createPrimitiveStages(device.Get())) && observer.primitiveStageRoot()==companion &&
        observer.primitiveStagePipeline(WaterPrimitiveStage::ViewportGate)==gate,"private companions cached separately");
    runScalarPoints(device.Get(),queue.Get());
    runWaterUvLoadComputeGpu(device.Get(),queue.Get());
    firedodo_native_test::runWaterRenderer(device.Get(),queue.Get());
    unsigned errors=0;
    if(info) for(UINT64 i=0;i<info->GetNumStoredMessagesAllowedByRetrievalFilter();++i) {
        SIZE_T size=0; info->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(info->GetMessage(i,message,&size)),"read debug layer message");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) {
            ++errors; std::cerr<<message->pDescription<<std::endl;
        }
    }
    require(errors==0,"no D3D12 validation errors");
    std::cout<<"WaterPrimitiveStageDebug enabled="<<debugEnabled<<" errors="<<errors<<" liveSceneAdmission=0 productionAccepted=0"<<std::endl;
}
