// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Original texture only, all preclip roots retained. Unit-W UV is deliberately
// ineligible because that geometry intervention changes perspective UV meaning.
#define FIREDODO_NORMAL_REPLAY_HELPERS_ONLY
#include "firedodo_water_recenter20679_samples_gpu_test.cpp"
static unsigned bounded(const std::string& text,unsigned bound){const float v=values<1>(text)[0];
    require(v>=0 && v<float(bound) && v==std::floor(v),"bounded preclip sample index");return unsigned(v);}
int main(int argc,char** argv){try{
    require(argc==3,"Usage: water-preclip20679-samples-gpu.exe normal-depth.wnrp retainedW-raster.log");
    std::ifstream packet(argv[1],std::ios::binary);WaterNormalReplay replay;
    require(readWaterNormalReplay(packet,replay) && replay.frame==20679 && replay.x==2178 && replay.y==131 && replay.width==3841 && replay.height==1978 &&
        replay.primitive==23114 && replay.draw==8 && replay.localPrimitive==74 && replay.texture.revision==9865571360290721318ULL,"original preclip normal packet identity");
    std::ifstream file(argv[2]);require(file.good(),"independent retained-W raster archive");file.seekg(0,std::ios::end);const auto bytes=file.tellg();
    require(bytes>0 && bytes<=1048576,"bounded complete preclip archive");file.seekg(0);
    using SeenQuad=std::array<std::array<std::array<std::array<bool,4>,6>,2>,4>;
    using SeenDerivative=std::array<std::array<std::array<std::array<bool,9>,6>,2>,4>;
    SeenQuad seenQ{};SeenDerivative seenG{};std::array<std::array<std::array<std::array<bool,9>,2>,2>,4> seenV{};
    std::array<std::array<bool,5>,4> seenS{};
    std::array<std::vector<WaterExplicitInputs>,4> points,gradients;
    for(unsigned comb=0;comb<4;++comb){points[comb].resize(14);gradients[comb].resize(14);
        for(unsigned a=0;a<2;++a){require(makeWaterExplicitInputs(replay.waves[a],replay.sampling[a],points[comb][a]),"original implicit UV anchor");
            for(unsigned w=0;w<3;++w)gradients[comb][a][w]=replay.sampling[a][w];points[comb][12+a]=points[comb][a];gradients[comb][12+a]=gradients[comb][a];}}
    unsigned identities=0,completed=0,quads=0,derivatives=0,vertexCount=0,summaries=0;std::string line;
    while(std::getline(file,line)){require(line.size()<4096 && line.find("FAIL:")==std::string::npos && line.find("truncated")==std::string::npos,"bounded successful source row");
        if(line.rfind("Preclip20679Input ",0)==0){const auto r=fields(line);
            for(const auto& gate:std::array<std::pair<const char*,const char*>,14>{{{"frame","20679"},{"pixel","2178,131"},{"extent","3841,1978"},{"primitive","23114"},
                {"draw","8"},{"local","74"},{"exactXY","1"},{"childRounding","nearestEven"},{"WPolicy","retainedW"},{"measuredVSProducts","1"},
                {"commonPassThroughVS","1"},{"allFanRoots","1"},{"perPixelFit","0"},{"productionAccepted","0"}}})require(r.at(gate.first)==gate.second,"retained-W source gates");++identities;continue;}
        if(line.rfind("PASS preclipDrawCases=",0)==0){const auto r=fields(line);
            for(const auto& gate:std::array<std::pair<const char*,const char*>,9>{{{"preclipDrawCases","48"},{"restoredBaselines","8"},{"originalAnchorWaves","6"},
                {"passThroughBaselineExact","1"},{"emittedVertexBitsExact","1"},{"debugLayerErrors","0"},{"textureNotReplayed","1"},{"productionAccepted","0"},{"parityCertified","0"}}})
                require(r.at(gate.first)==gate.second,"complete restored source gates");++completed;continue;}
        const bool quad=line.rfind("Preclip20679Quad ",0)==0,derivative=line.rfind("Preclip20679Derivative ",0)==0,
            vertex=line.rfind("Preclip20679Vertex ",0)==0,summary=line.rfind("Preclip20679Summary ",0)==0;
        if(!quad && !derivative && !vertex && !summary)continue;const auto r=fields(line);const unsigned comb=bounded(r.at("combination"),4);
        const float rf=values<1>(r.at("root"))[0];require(rf>=-1 && rf<5 && rf==std::floor(rf),"bounded preclip root");const unsigned root=unsigned(rf+1);
        if(summary){require(root>0 && !seenS[comb][root-1] && r.at("noRootSelected")=="1","unique retained root summary");seenS[comb][root-1]=true;++summaries;continue;}
        require(r.at("api")=="GL" || r.at("api")=="D3D12","observed preclip API");const unsigned a=unsigned(r.at("api")=="D3D12"),set=root?2+2*(root-1)+a:a;
        if(vertex){const unsigned v=bounded(r.at("vertex"),root?9:3);require(root<=1 && !seenV[comb][a][root][v] && r.at("emittedExact")=="1","unique source vertex");
            values<4>(r.at("clip"));values<4>(r.at("uv"));values<2>(r.at("tail"));values<4>(r.at("N0"));values<4>(r.at("N1"));values<3>(r.at("basis"));
            seenV[comb][a][root][v]=true;++vertexCount;continue;}
        if(quad){const unsigned corner=bounded(r.at("corner"),4);require(!seenQ[comb][a][root][corner] && r.at("covered")=="1" && r.at("perspectiveUVMeaningPreserved")=="1","unique semantic-preserving quad");
            const auto b=values<4>(r.at("rawBasis"));const auto u=values<6>(r.at("implicitUV"));values<6>(r.at("numerator"));require(b[3]==1 && values<1>(r.at("denominator"))[0]>0,"covered source plane");
            if(corner==2)for(unsigned w=0;w<3;++w){if(root)points[comb][set][w]={u[2*w],u[2*w+1],0,1};
                else require(u[2*w]==points[comb][a][w][0] && u[2*w+1]==points[comb][a][w][1],"unchanged source original selected UV");}
            seenQ[comb][a][root][corner]=true;++quads;
        }else{const unsigned selector=bounded(r.at("selector"),9);require(!seenG[comb][a][root][selector],"unique derivative selector");const auto g=values<4>(r.at("value"));
            if(selector<3){if(root){if(selector<2){for(unsigned w=0;w<2;++w){gradients[comb][set][w][2*selector]=g[2*w];gradients[comb][set][w][2*selector+1]=g[2*w+1];}}
                    else gradients[comb][set][2]=g;}
                else{if(selector<2){for(unsigned w=0;w<2;++w)require(g[2*w]==gradients[comb][a][w][2*selector] && g[2*w+1]==gradients[comb][a][w][2*selector+1],"unchanged original default derivative");}
                    else require(g==gradients[comb][a][2],"unchanged original tail default derivative");}}
            seenG[comb][a][root][selector]=true;++derivatives;
        }
    }require(identities==1 && completed==1 && quads==192 && derivatives==432 && vertexCount==96 && summaries==20,"complete source before sampling GPU allocation");
    std::cout<<std::setprecision(17)<<"Preclip20679Samples frame=20679 pixel=2178,131 revision="<<replay.texture.revision<<" combinations=4 setsPerCombination=14"
        <<" independentRasterQuads=192 derivativePackets=432 originalSixMips=1 allFanRoots=1 unitWRejected=1\n";
    unsigned pairs=0,candidateGLMatches=0,candidateNativeMatches=0;
    for(unsigned comb=0;comb<4;++comb){const auto gl=runGL(replay.texture,points[comb],&gradients[comb]);const auto native=runNative<OriginalNormalGradientProbe>(replay.texture,points[comb],&gradients[comb]);
        for(unsigned set=0;set<14;++set){require(exact(gl[set],native[set]),"shared retained-W explicit inputs sample original texture identically");pairs+=3;
            const unsigned mg=matched(gl[set],replay.waves[0]),mn=matched(native[set],replay.waves[1]);if(set>=2 && set<12){candidateGLMatches+=mg==9;candidateNativeMatches+=mn==9;}
            for(unsigned w=0;w<3;++w){std::cout<<"Preclip20679Sample combination="<<comb<<" set="<<set<<" wave="<<w<<" UV="<<points[comb][set][w][0]<<','<<points[comb][set][w][1]
                <<" gradient="<<gradients[comb][set][w][0]<<','<<gradients[comb][set][w][1]<<','<<gradients[comb][set][w][2]<<','<<gradients[comb][set][w][3]
                <<" GL="<<gl[set][w][0]<<','<<gl[set][w][1]<<','<<gl[set][w][2]<<" native="<<native[set][w][0]<<','<<native[set][w][1]<<','<<native[set][w][2]<<" APIExact=1\n";}
            std::cout<<"Preclip20679SampleMatch combination="<<comb<<" set="<<set<<" originalGLComponents="<<mg<<" originalNativeComponents="<<mn<<" of=9 noRootSelected=1\n";}
        require(matched(gl[0],replay.waves[0])==9 && matched(native[1],replay.waves[1])==9 && exact(gl[0],gl[12]) && exact(native[1],native[13]),"both original anchors and final restores");
    }
    std::cout<<"PASS preclipSamplePairs="<<pairs<<" originalAnchorComponents=72 originalRestoreExact=1 candidateSets=40 candidateAllGLComponents="<<candidateGLMatches
        <<" candidateAllNativeComponents="<<candidateNativeMatches<<" uploadMipBytesExactBothAPIs=1 fullWaterRGBReplayed=0 originalObserverNotCertified=1 productionAccepted=0 parityCertified=0\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: preclip sampler: "<<e.what()<<'\n';return 1;}}
