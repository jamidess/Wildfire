// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Original texture sampler helpers; no earlier recenter candidate is executed.
#define FIREDODO_NORMAL_REPLAY_HELPERS_ONLY
#include "firedodo_water_recenter20679_samples_gpu_test.cpp"
int main(int argc,char** argv){
    try{
        require(argc==3,"Usage: water-quotient20679-samples-gpu.exe normal-depth.wnrp quotient-raster.log");
        std::ifstream packet(argv[1],std::ios::binary);WaterNormalReplay replay;
        require(readWaterNormalReplay(packet,replay) && replay.frame==20679 && replay.x==2178 && replay.y==131 &&
            replay.width==3841 && replay.height==1978 && replay.primitive==23114 && replay.draw==8 && replay.localPrimitive==74 &&
            replay.texture.revision==9865571360290721318ULL,"original quotient normal packet identity");
        std::ifstream file(argv[2]);require(file.good(),"independent quotient raster log");
        file.seekg(0,std::ios::end);const auto logBytes=file.tellg();require(logBytes>0 && logBytes<=1048576,"bounded quotient log size");file.seekg(0);
        std::vector<WaterExplicitInputs> points(14),gradients(14);std::array<std::array<std::array<bool,3>,8>,2> seen{};
        for(unsigned a=0;a<2;++a){require(makeWaterExplicitInputs(replay.waves[a],replay.sampling[a],points[a]),"original quotient UV anchors");
            for(unsigned w=0;w<3;++w)gradients[a][w]=replay.sampling[a][w];}
        std::string line;unsigned records=0,identities=0,completed=0;
        while(std::getline(file,line)){
            require(line.size()<4096 && records<=48,"bounded quotient rows");
            if(line.rfind("Quotient20679Input ",0)==0){const auto r=fields(line);
                require(r.at("frame")=="20679" && r.at("pixel")=="2178,131" && r.at("extent")=="3841,1978" &&
                    r.at("primitive")=="23114" && r.at("draw")=="8" && r.at("local")=="74" && r.at("fragmentPaths")=="2" &&
                    r.at("originalVertexOrder")=="1" && r.at("clipsUnchanged")=="1" && r.at("productionAccepted")=="0","quotient identity and diagnostic gates");++identities;}
            if(line.rfind("PASS quotientOriginalAnchorWaves=",0)==0){const auto r=fields(line);
                require(r.at("quotientOriginalAnchorWaves")=="6" && r.at("emittedClips")=="48" && r.at("coveredQuadPixels")=="64" &&
                    r.at("gradientWaves")=="48" && r.at("originalRestoreExact")=="1" && r.at("debugLayerErrors")=="0" &&
                    r.at("textureNotReplayed")=="1" && r.at("productionAccepted")=="0" && r.at("parityCertified")=="0","completed quotient raster gates");++completed;}
            if(line.rfind("Quotient20679Wave ",0)!=0)continue;
            const auto r=fields(line);const float path=values<1>(r.at("path"))[0],combination=values<1>(r.at("combination"))[0],wave=values<1>(r.at("wave"))[0];
            require(path>=0 && path<2 && path==std::floor(path) && combination>=0 && combination<4 && combination==std::floor(combination) &&
                wave>=0 && wave<3 && wave==std::floor(wave) && (r.at("api")=="GL" || r.at("api")=="D3D12"),"bounded quotient coordinates");
            const unsigned a=unsigned(r.at("api")=="D3D12"),id=2*unsigned(combination)+a,w=unsigned(wave),p=unsigned(path);
            require(!seen[p][id][w] && r.at("literalSourcePath")==r.at("path") && r.at("fineQuadExact")=="1" && r.at("coarseQuadExact")=="1" &&
                r.at("defaultFineExact")=="1" && r.at("originalShaderUnobserved")=="1" && r.at("productionAccepted")=="0","unique admitted quotient wave");
            const auto uv=values<2>(r.at("UV"));const auto d=values<4>(r.at("default"));
            require(values<4>(r.at("fine"))==d && values<4>(r.at("originalDefault"))==replay.sampling[a][w],"independent quotient original gradient anchor");
            if(p){points[2+id][w]={uv[0],uv[1],0,1};gradients[2+id][w]=d;}
            else require(uv[0]==points[a][w][0] && uv[1]==points[a][w][1] && d==gradients[a][w],"unchanged quotient baseline UV/gradient");
            seen[p][id][w]=true;++records;
        }
        require(records==48 && identities==1 && completed==1,"complete independent 48-wave quotient raster log");
        for(unsigned a=0;a<2;++a){points[10+a]=points[a];gradients[10+a]=gradients[2+(a?3:0)];points[12+a]=points[a];gradients[12+a]=gradients[a];}
        std::cout<<std::setprecision(17)<<"Quotient20679Samples frame=20679 pixel=2178,131 revision="<<replay.texture.revision
            <<" sets=14 independentRasterInputs=48 originalSixMips=1\n";
        const auto gl=runGL(replay.texture,points,&gradients);const auto native=runNative<OriginalNormalGradientProbe>(replay.texture,points,&gradients);
        unsigned exactPairs=0;
        for(unsigned id=0;id<points.size();++id){require(exact(gl[id],native[id]),"exact shared quotient input API normal samples");exactPairs+=3;
            for(unsigned w=0;w<3;++w){std::cout<<"Quotient20679Sample set="<<id<<" wave="<<w<<" UV="<<points[id][w][0]<<','<<points[id][w][1]
                <<" gradient="<<gradients[id][w][0]<<','<<gradients[id][w][1]<<','<<gradients[id][w][2]<<','<<gradients[id][w][3]
                <<" GL="<<gl[id][w][0]<<','<<gl[id][w][1]<<','<<gl[id][w][2]<<" native="<<native[id][w][0]<<','<<native[id][w][1]<<','<<native[id][w][2]<<" APIExact=1\n";}
            std::cout<<"Quotient20679Match set="<<id<<" originalGLComponents="<<matched(gl[id],replay.waves[0])
                <<" originalNativeComponents="<<matched(gl[id],replay.waves[1])<<" of=9 originalRGBAUnobserved=1\n";}
        require(matched(gl[0],replay.waves[0])==9 && matched(native[1],replay.waves[1])==9 &&
            exact(gl[0],gl[12]) && exact(native[1],native[13]),"both quotient original implicit anchors and restores");
        std::cout<<"PASS quotientSamplePairs="<<exactPairs<<" originalImplicitComponentsMatched=18 originalRestoreExact=1 uploadMipBytesExactBothAPIs=1"
            <<" fullWaterRGBReplayed=0 originalObserverNotCertified=1 productionAccepted=0 parityCertified=0\n";return 0;
    }catch(const std::exception& error){std::cerr<<"FAIL: quotient input exception: "<<error.what()<<std::endl;return 1;}
}
