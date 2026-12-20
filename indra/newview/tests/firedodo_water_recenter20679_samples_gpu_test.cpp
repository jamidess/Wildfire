// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Samples only the original six mip levels. Candidate UV/gradients are fresh
// private raster observations from the separately executed integer-origin test.
#define FIREDODO_ORIGINAL_NORMAL_GRADIENT_TEST
#include "firedodo_water_normal_replay_gpu_test.cpp"
#include "firedodo_water_normal_gradient_probe.h"
#include <map>
#include <sstream>
static std::map<std::string,std::string> fields(const std::string& line) {
    std::istringstream stream(line); std::string token; std::map<std::string,std::string> result;
    while(stream>>token) {
        const auto at=token.find('='); if(at==std::string::npos)continue;
        require(result.emplace(token.substr(0,at),token.substr(at+1)).second,"unique candidate row fields");
    }
    return result;
}
template<unsigned N> static std::array<float,N> values(const std::string& text) {
    require(!text.empty() && text.back()!=',',"nonempty vector without trailing separator");
    std::array<float,N> result{}; std::istringstream stream(text); std::string component;
    for(auto& value:result) {
        require(bool(std::getline(stream,component,',')),"complete candidate vector");
        char* end=nullptr; value=std::strtof(component.c_str(),&end);
        require(end==component.c_str()+component.size() && end!=component.c_str() && std::isfinite(value),"finite exact candidate float input");
    }
    require(!std::getline(stream,component,','),"no excess candidate vector components"); return result;
}
static unsigned matched(const WaterExplicitSamples& samples,const WaterWavePacket& original) {
    unsigned count=0;
    for(unsigned wave=0;wave<3;++wave) for(unsigned c=0;c<3;++c)
        count+=std::memcmp(&samples[wave][c],&original[wave+2][c],sizeof(float))==0;
    return count;
}
#ifndef FIREDODO_NORMAL_REPLAY_HELPERS_ONLY
int main(int argc,char** argv) {
    try {
    require(argc==3,"Usage: water-recenter20679-samples-gpu.exe normal-depth.wnrp candidate-raster.log");
    std::ifstream packet(argv[1],std::ios::binary); WaterNormalReplay replay;
    require(readWaterNormalReplay(packet,replay) && replay.frame==20679 && replay.x==2178 && replay.y==131 &&
        replay.width==3841 && replay.height==1978 && replay.primitive==23114 && replay.draw==8 && replay.localPrimitive==74 &&
        replay.texture.revision==9865571360290721318ULL,"original captured normal packet identity");
    std::ifstream file(argv[2]); require(file.good(),"independent candidate raster log");
    file.seekg(0,std::ios::end); const auto logBytes=file.tellg();
    require(logBytes>0 && logBytes<=1048576,"bounded candidate log size"); file.seekg(0);
    std::vector<WaterExplicitInputs> points(14),gradients(14); std::array<std::array<bool,3>,8> seen{};
    for(unsigned a=0;a<2;++a) {
        require(makeWaterExplicitInputs(replay.waves[a],replay.sampling[a],points[a]),"original UV inputs");
        for(unsigned w=0;w<3;++w) gradients[a][w]=replay.sampling[a][w];
    }
    std::string line; unsigned records=0,completed=0,identities=0;
    while(std::getline(file,line)) {
        require(line.size()<4096 && records<=24,"bounded candidate log rows");
        if(line.rfind("Recenter20679Input ",0)==0) {
            const auto row=fields(line);
            require(row.at("frame")=="20679" && row.at("pixel")=="2178,131" && row.at("primitive")=="23114" && row.at("draw")=="8" && row.at("local")=="74" &&
                row.at("wholePrimitiveIntegerOrigin")=="1" && row.at("sourceSelectedPixelUsed")=="0" && row.at("CPUVertexTranslationLossless")=="1" &&
                row.at("productionAccepted")=="0","independent candidate identity and diagnostic gates"); ++identities;
        }
        if(line.rfind("PASS recenterOriginalAnchorWaves=",0)==0) {
            const auto row=fields(line);
            require(row.at("recenterOriginalAnchorWaves")=="6" && row.at("candidateQuadPixels")=="32" &&
                row.at("unchangedClipPackets")=="24" && row.at("originalRestoreExact")=="1" && row.at("debugLayerErrors")=="0" &&
                row.at("textureNotReplayed")=="1" && row.at("productionAccepted")=="0" && row.at("parityCertified")=="0","completed restored candidate raster gates"); ++completed;
        }
        if(line.rfind("Recenter20679Candidate ",0)!=0)continue;
        const auto row=fields(line); const auto combination=values<1>(row.at("combination"))[0],wave=values<1>(row.at("wave"))[0];
        require(combination>=0 && combination<4 && combination==std::floor(combination) && wave>=0 && wave<3 && wave==std::floor(wave) &&
            (row.at("api")=="GL" || row.at("api")=="D3D12"),"bounded candidate coordinates");
        const unsigned id=2*unsigned(combination)+unsigned(row.at("api")=="D3D12"),w=unsigned(wave),a=id%2;
        require(!seen[id][w] && row.at("covered")=="1" && row.at("originalShaderUnobserved")=="1" && row.at("productionAccepted")=="0","unique admitted candidate wave");
        const auto uv=values<2>(row.at("localUV")),origin=values<2>(row.at("origin"));
        const auto d=values<4>(row.at("default")),fine=values<4>(row.at("fine"));
        require(d==fine && values<4>(row.at("originalDefault"))==replay.sampling[a][w],"unaltered original gradient anchor in candidate log");
        require(origin[0]==std::floor(origin[0]) && origin[1]==std::floor(origin[1]),"whole-repeat-period UV origins");
        points[2+id][w]={uv[0],uv[1],0,1}; gradients[2+id][w]=d; seen[id][w]=true; ++records;
    }
    require(records==24 && completed==1 && identities==1,"complete independent 24-wave raster log");
    for(unsigned a=0;a<2;++a) {
        points[10+a]=points[a]; gradients[10+a]=gradients[2+(a?3:0)];
        points[12+a]=points[a]; gradients[12+a]=gradients[a];
    }
    std::cout<<std::setprecision(17)<<"Recenter20679Samples frame=20679 pixel=2178,131 revision="<<replay.texture.revision<<" sets=14"
        <<" independentRasterInputs=24 originalSixMips=1\n";
    const auto gl=runGL(replay.texture,points,&gradients);
    const auto native=runNative<OriginalNormalGradientProbe>(replay.texture,points,&gradients);
    unsigned exactPairs=0;
    for(unsigned id=0;id<points.size();++id) {
        require(exact(gl[id],native[id]),"same literal recenter inputs produce exact GL/D3D12 normal samples"); exactPairs+=3;
        for(unsigned w=0;w<3;++w) {
            std::cout<<"Recenter20679Sample set="<<id<<" wave="<<w<<" UV="<<points[id][w][0]<<','<<points[id][w][1]
                <<" gradient="<<gradients[id][w][0]<<','<<gradients[id][w][1]<<','<<gradients[id][w][2]<<','<<gradients[id][w][3]
                <<" GL="<<gl[id][w][0]<<','<<gl[id][w][1]<<','<<gl[id][w][2]
                <<" native="<<native[id][w][0]<<','<<native[id][w][1]<<','<<native[id][w][2]<<" APIExact=1\n";
        }
        std::cout<<"Recenter20679Match set="<<id<<" originalGLComponents="<<matched(gl[id],replay.waves[0])
            <<" originalNativeComponents="<<matched(gl[id],replay.waves[1])<<" of=9 originalRGBAUnobserved=1\n";
    }
    require(matched(gl[0],replay.waves[0])==9 && matched(native[1],replay.waves[1])==9 &&
        exact(gl[0],gl[12]) && exact(native[1],native[13]),"both original implicit anchors and final restore exact");
    std::cout<<"PASS recenterSamplePairs="<<exactPairs<<" originalImplicitComponentsMatched=18 originalRestoreExact=1"
        <<" uploadMipBytesExactBothAPIs=1 fullWaterRGBReplayed=0 originalObserverNotCertified=1 productionAccepted=0 parityCertified=0\n";
    return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAIL: candidate input exception: "<<error.what()<<std::endl; return 1;
    }
}
#endif
