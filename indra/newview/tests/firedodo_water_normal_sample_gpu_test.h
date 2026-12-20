// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_output_shape_gpu_test.h"

namespace firedodo_native_test
{
// Test-only six-qualifier arithmetic policy; no viewer selector or production fix.
// Uses the actual water renderer/retained state. RGB differences are measured,
// not admitted; every restoration must match the immutable ORIGINAL in all nine
// planes. Mip-zero-only rendering is an independent nonvacuity control.
inline void runWaterNormalSamplePrecisionGpu(firedodo_native::WaterRenderer& renderer,
    const firedodo_native::WaterSnapshot& source,const firedodo_native::WaterFrameView& view,
    const std::vector<float>& mipZeroOnlyNormal,bool clipped,unsigned schlick)
{
    using namespace firedodo_native;
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(renderer.output(0)->GetDevice(IID_PPV_ARGS(&device))),"normal sample precision actual device");
    const std::array<const char*,5> names{{"original","noexports","bit4","zero","full"}};
    std::array<std::array<CloudReadback,9>,5> anchors;
    std::array<std::array<std::vector<float>,9>,5> values;
    std::array<std::array<CloudReadback,9>,5> preciseAnchors;
    std::array<std::array<std::vector<float>,9>,5> preciseValues;
    std::vector<float> originalColor,originalDepth;
    {
        WaterOutputShapeTestAccess invalid; bool unchanged=false;
        require(FAILED(invalid.install(renderer,0,unchanged,true,true)) &&
            WaterOutputShapeTestAccess::retired(renderer),"combined gradient/precision policies reject before state mutation");
    }
    for(unsigned mode=0;mode<5;++mode) for(unsigned pass=0;pass<4;++pass) {
        const bool candidate=pass==2,restore=pass==1 || pass==3;
        WaterOutputShapeTestAccess access; bool bytecodeExact=false,retained=false;
        if(candidate) require(SUCCEEDED(access.install(renderer,mode,bytecodeExact,false,true)) &&
            !bytecodeExact && access.retainedInterface(),"normal sample precision source oracle/strict policy/retained interface");
        require(SUCCEEDED(restore?renderer.recordOriginalReplay(source,view,retained):
            recordWaterOutputShapeMode(renderer,source,view,mode)) && (!restore || retained),
            "normal sample precision original/control/immediate retained-original record");
        if(candidate) require(!access.restore() && access.retainedInterface(),"normal sample precision recorded commands prohibit early restore");
        std::array<CloudReadback,9> copies;
        auto& reads=pass==0?anchors[mode]:copies;
        for(unsigned plane=0;plane<9;++plane) {
            auto* resource=plane<3?renderer.output(plane):plane<8?renderer.termOutput(plane-3):renderer.depthOutput();
            require(SUCCEEDED(reads[plane].create(device.Get(),resource,view.width,view.height)) &&
                SUCCEEDED(reads[plane].record(renderer.readbackCommands(),resource)),"normal sample precision all-nine copies before retirement");
        }
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)) &&
            WaterOutputShapeTestAccess::retired(renderer),"normal sample precision actual commands/readbacks retire");
        if(candidate) require(access.restore() && !access.restore(),"normal sample precision restores exact retained PSO object after retirement");
        unsigned exactPlanes=0;
        for(unsigned plane=0;plane<9;++plane) {
            CloudReadbackStats stats;
            require(SUCCEEDED(reads[plane].inspect(stats)) && stats.finite,"normal sample precision finite actual all-nine planes");
            if(pass==0) require(SUCCEEDED(plane==8?reads[plane].copyR32f(values[mode][plane],true):
                reads[plane].copyRgba32f(values[mode][plane],true)),"normal sample precision independent all-nine anchors");
            else {
                bool exact=false;
                require(SUCCEEDED((restore?anchors[0][plane]:anchors[mode][plane]).comparePixelBits(reads[plane],true,exact)),
                    "normal sample precision whole raw candidate/restore comparison");
                exactPlanes+=exact;
                if(restore) require(exact,"normal sample precision immediate ORIGINAL restores all nine planes, no RGB waiver");
            }
        }
        std::vector<float> color,depth;
        require(SUCCEEDED(reads[0].copyRgba32f(color,true)) && SUCCEEDED(reads[8].copyR32f(depth,true)),
            "normal sample precision whole RGBA/D32 decode");
        const std::vector<float> before(color.size(),0.f);
        if(mode==0 && pass==0) {
            originalColor=color; originalDepth=depth;
            require(values[0][2].size()==mipZeroOnlyNormal.size() && !waterFrameBitsEqual(values[0][2],mipZeroOnlyNormal),
                "multiple mips actually affect normal output versus same source limited to mip zero");
        }
        WaterBaselineTrace originalTrace,pairTrace;
        require(inspectWaterBaseline(originalColor,color,originalDepth,depth,before,originalColor,
            view.width,view.height,true,originalTrace) && originalTrace.exactDepth && originalTrace.alphaBitPixels==0 &&
            originalTrace.coverageAdded==0 && originalTrace.coverageLost==0,"normal sample precision original RGB measured without alpha/coverage/D32 changes");
        if(candidate) {
            bool rawColor=false,rawDepth=false;
            require(SUCCEEDED(anchors[mode][0].comparePixelBits(reads[0],true,rawColor)) &&
                SUCCEEDED(anchors[mode][8].comparePixelBits(reads[8],true,rawDepth)) &&
                inspectWaterBaseline(values[mode][0],color,values[mode][8],depth,before,originalColor,
                    view.width,view.height,true,pairTrace) && pairTrace.exactRGBA==rawColor &&
                pairTrace.exactDepth==rawDepth && rawDepth,"normal sample precision own raw/decoded pair agreement; NONEXACT RGB is evidence");
            if(mode==3) {
                std::vector<float> zero;
                require(SUCCEEDED(reads[4].copyRgba32f(zero,true)),"normal sample precision zero export decoded");
                for(float value:zero) require(waterBaselineFloatBits(value)==waterBaselineFloatBits(0.f),"normal sample precision bit2 remains positive zero");
            }
            if(mode==2) {
                bool exact=false;
                require(SUCCEEDED(anchors[mode][5].comparePixelBits(reads[5],true,exact)) && exact,"normal sample precision bit4 coordinates unchanged");
            }
        }
        if(candidate) {
            if(mode==3) {
                bool rawColor=false,rawDepth=false;
                WaterBaselineTrace exportTrace;
                require(SUCCEEDED(preciseAnchors[0][0].comparePixelBits(reads[0],true,rawColor)) &&
                    SUCCEEDED(preciseAnchors[0][8].comparePixelBits(reads[8],true,rawDepth)) &&
                    inspectWaterBaseline(preciseValues[0][0],color,preciseValues[0][8],depth,before,originalColor,
                        view.width,view.height,true,exportTrace) && exportTrace.exactRGBA==rawColor &&
                    exportTrace.exactDepth==rawDepth && rawDepth,"normal sample precision own computed/zero raw and decoded pair agree");
                std::cout<<"[INFO] Normal sample precision export pair clipped="<<clipped<<" schlick="<<schlick
                    <<" available=1 exactPairRGBA="<<rawColor<<" exactPairDepth="<<rawDepth
                    <<" rgbBitPixelsPair="<<exportTrace.rgbBitPixels<<" alphaBitPixels="<<exportTrace.alphaBitPixels
                    <<" depthBitPixels="<<exportTrace.depthBitPixels<<" originalNotRebased=1 productionAccepted=0"<<std::endl;
            }
            for(unsigned plane=0;plane<9;++plane)
                require(SUCCEEDED(plane==8?reads[plane].copyR32f(preciseValues[mode][plane],true):
                    reads[plane].copyRgba32f(preciseValues[mode][plane],true)),"normal sample precision separate qualified anchors decoded");
            preciseAnchors[mode]=std::move(reads);
        }
        if(pass==3) for(unsigned earlier=0;earlier<=mode;++earlier) for(unsigned plane=0;plane<9;++plane) {
            std::vector<float> preserved;
            require(SUCCEEDED(plane==8?preciseAnchors[earlier][plane].copyR32f(preserved,true):
                preciseAnchors[earlier][plane].copyRgba32f(preserved,true)) &&
                waterFrameBitsEqual(preserved,preciseValues[earlier][plane]),"normal sample precision own qualified anchors survive subsequent modes and restores");
        }
        if(pass==3) for(unsigned earlier=0;earlier<=mode;++earlier) for(unsigned plane=0;plane<9;++plane) {
            std::vector<float> fresh;
            require(SUCCEEDED(plane==8?anchors[earlier][plane].copyR32f(fresh,true):anchors[earlier][plane].copyRgba32f(fresh,true)) &&
                waterFrameBitsEqual(fresh,values[earlier][plane]),"normal sample precision owned anchors survive all later passes");
        }
        std::cout<<"[INFO] Normal sample precision GPU clipped="<<clipped<<" schlick="<<schlick<<" mode="<<names[mode]
            <<" pass="<<pass<<" candidate="<<candidate<<" restore="<<restore<<" exactPlanes="<<exactPlanes
            <<" rgbBitPixelsOriginal="<<originalTrace.rgbBitPixels<<" rgbBitPixelsPair="<<pairTrace.rgbBitPixels
            <<" mipNonvacuous=1 originalNotRebased=1 liveCauseProven=0 productionAccepted=0"<<std::endl;
    }
    runWaterNormalSamplePrecisionLiveGpu(renderer,source,view,anchors[0],anchors[4],clipped,schlick);
    std::cout<<"[PASS] Normal sample precision GPU: five source modes, seven-mip/level-zero negative control, actual retirement, all-nine ORIGINAL restores and independent qualified/unqualified anchors; RGB and computed/zero pair measured not admitted"<<std::endl;
}
}
