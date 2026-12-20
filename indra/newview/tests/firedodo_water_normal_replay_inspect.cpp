// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_water_normal_replay_io.h"
#include <fstream>
#include <iostream>
#include <iomanip>
#include <stdexcept>

using namespace firedodo_native;
namespace {
void require(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }
bool bitsEqual(float a,float b) { return std::memcmp(&a,&b,sizeof(float))==0; }
std::vector<std::uint8_t> boundedBytes(const char* path) {
    std::ifstream input(path,std::ios::binary);
    require(bool(input),"Cannot open packet");
    std::vector<std::uint8_t> bytes;
    std::array<char,4096> chunk{};
    while(input) {
        input.read(chunk.data(),chunk.size()); const auto n=input.gcount();
        require(n>=0 && std::size_t(n)<=WaterNormalReplay::maxFileBytes-bytes.size(),"Oversized packet");
        bytes.insert(bytes.end(),chunk.begin(),chunk.begin()+n);
    }
    require(input.eof() && !input.bad(),"Packet read failure"); return bytes;
}
void checksum(std::vector<std::uint8_t>& bytes) {
    const auto hash=water_normal_replay_io::hash(bytes,bytes.size()-8);
    for(unsigned i=0;i<8;++i) bytes[bytes.size()-8+i]=std::uint8_t(hash>>(8*i));
}
void rejected(const std::vector<std::uint8_t>& bytes) {
    WaterNormalReplay output; output.frame=99;
    require(!decodeWaterNormalReplay(bytes,output) && output.frame==0 && output.texture.mips.empty() &&
        output.depth.empty(),"Invalid packet accepted or output not reset");
}
}
int main(int argc,char** argv) {
    try {
        require(argc==2,"Usage: water-normal-replay-inspect.exe normal-depth.wnrp");
        const auto bytes=boundedBytes(argv[1]); WaterNormalReplay replay;
        require(decodeWaterNormalReplay(bytes,replay),"Canonical decode/validation failed");
        std::ifstream stream(argv[1],std::ios::binary); WaterNormalReplay streamed;
        require(readWaterNormalReplay(stream,streamed),"Canonical stream reader failed");
        std::vector<std::uint8_t> encoded,streamEncoded;
        require(encodeWaterNormalReplay(replay,encoded) && encoded==bytes &&
            encodeWaterNormalReplay(streamed,streamEncoded) && streamEncoded==bytes,"Non-exact roundtrip");
        auto changed=bytes; changed[120]^=1; rejected(changed);
        changed=bytes; changed.pop_back(); rejected(changed);
        changed=bytes; changed.push_back(0); rejected(changed);
        changed=bytes; changed[4]=2; checksum(changed); rejected(changed);
        changed=bytes; changed[96]=0; changed[97]=0; changed[98]=0; changed[99]=0;
        checksum(changed); rejected(changed); // Zero first mip width with otherwise correct checksum.
        std::cout<<std::setprecision(17)<<"WNRP v1 canonicalDecode=1 streamDecode=1 exactRoundtrip=1"
            <<" rejectionControls=5 bytes="<<bytes.size()<<" frame="<<replay.frame
            <<" pixel="<<replay.x<<","<<replay.y<<" extent="<<replay.width<<","<<replay.height
            <<" primitive="<<replay.primitive<<" draw="<<replay.draw<<" local="<<replay.localPrimitive<<"\n";
        std::cout<<"texture resource="<<replay.texture.resource<<" contentRevision="<<replay.texture.revision
            <<" format="<<unsigned(replay.texture.format)<<" filter="<<unsigned(replay.texture.filter)
            <<" wrap="<<unsigned(replay.texture.u)<<","<<unsigned(replay.texture.v)
            <<" mips="<<replay.texture.mips.size()<<" last="<<replay.texture.lastMip.value_or(UINT32_MAX)<<"\n";
        for(std::size_t level=0;level<replay.texture.mips.size();++level) {
            const auto& mip=replay.texture.mips[level];
            std::cout<<"mip="<<level<<" extent="<<mip.width<<","<<mip.height<<" bytes="<<mip.bytes.size()<<"\n";
        }
        std::cout<<"depthROI="<<replay.depthX<<","<<replay.depthY<<","<<replay.depthWidth<<","<<replay.depthHeight
            <<" texels="<<replay.depth.size()<<" filter="<<unsigned(replay.depthSampler.filter)
            <<" wrap="<<unsigned(replay.depthSampler.u)<<","<<unsigned(replay.depthSampler.v)<<"\n";
        unsigned verifiedDepth=0;
        for(unsigned api=0;api<2;++api) {
            WaterDepthInputs inputs{};
            require(makeWaterDepthInputs(replay.refraction[api],replay.width,replay.height,replay.depthSampler,inputs),
                "Cannot derive captured point addresses");
            for(unsigned sample=0;sample<3;++sample) {
                const auto x=unsigned(inputs[sample][2]),y=unsigned(inputs[sample][3]);
                require(x>=replay.depthX && x-replay.depthX<replay.depthWidth &&
                    y>=replay.depthY && y-replay.depthY<replay.depthHeight,"Point address outside ROI");
                const float depth=replay.depth[std::size_t(y-replay.depthY)*replay.depthWidth+x-replay.depthX];
                // Only reference and post-fade warp have original observed depth fields.
                const bool comparable=sample!=1;
                const float observed=replay.refraction[api][2][sample==0?0:2];
                const bool exact=comparable && bitsEqual(depth,observed);
                require(!comparable || exact,"Original observed point depth differs from stored texel");
                if(comparable) ++verifiedDepth;
                std::cout<<"depth api="<<api<<" sample="<<sample<<" uv="<<inputs[sample][0]<<","<<inputs[sample][1]
                    <<" texel="<<x<<","<<y<<" value="<<depth<<" observedComparable="<<comparable
                    <<" observedBitExact="<<exact<<"\n";
            }
            std::cout<<"guard api="<<api<<" marker="<<replay.refraction[api][3][3]
                <<" warpedZ="<<replay.refraction[api][2][3]<<" waterZ="<<replay.refraction[api][3][0]<<"\n";
        }
        bool sharedExact=true;
        for(unsigned wave=0;wave<3;++wave) {
            const unsigned plane=3+wave/2,component=(wave%2)*2+1;
            bool exact=true;
            for(unsigned c=0;c<4;++c) exact=exact && bitsEqual(replay.atGL[0][wave][c],replay.atGL[1][wave][c]) &&
                bitsEqual(replay.atNative[0][wave][c],replay.atNative[1][wave][c]);
            sharedExact=sharedExact && exact;
            std::cout<<"normal wave="<<wave<<" GLRequestedLOD="<<replay.sampling[0][plane][component]
                <<" nativeRequestedLOD="<<replay.sampling[1][plane][component]<<" sharedUVLODStoredAPIExact="<<exact<<"\n";
        }
        std::cout<<"originalColors GL=";
        for(float v:replay.originalGLColor) std::cout<<v<<",";
        std::cout<<" native="; for(float v:replay.originalNativeColor) std::cout<<v<<",";
        std::cout<<"\nvalidatedOriginalDepthObservations="<<verifiedDepth<<" sharedNormalStoredAPIExact="<<sharedExact
            <<" originalRasterReplayed=0 gpuSamplingReplayed=0 parityCertified=0 diagnosticOnly=1\n";
        return 0;
    } catch(const std::exception& error) { std::cerr<<error.what()<<"\n"; return 1; }
}
