// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reuse the unchanged stock reflectionProbeF observer and frozen terminal
// oracle from the opaque suite. Every source rendered by this executable is
// an actual TerrainSnapshot/TerrainRenderer generation, never a mesh fixture.
#pragma push_macro("main")
#undef main
#define main terrainSpatialUnusedOpaqueMain
#include "firedodo_native_pbr_mesh_spatial_probe_test.cpp"
#undef main
#pragma pop_macro("main")

namespace terrain_spatial_test {
namespace common=mesh_spatial_test;
namespace frozen=firedodo_native_test;
using Scene=common::Scene;
using Data=common::Data;
using Pixel=common::Pixel;
using Image=common::Image;
using Stock=common::DeferredStock;
constexpr unsigned side=::extent;
static unsigned cpuChecks=0,terrainGenerations=0,materialPixels=0,rawMaterialPixels=0,unormConversionChecks=0;
static std::vector<std::pair<UINT64,UINT64>> terrainProducerSamplers;
static void cpuCheck(bool value,const char* label) { ++cpuChecks; require(value,label); }
static TerrainDrawMatrices matrices() {
    auto result=frozen::terrainPoolMatrices(); result.modelView[11]=-1.7f; return result;
}
static void cpu() {
    pbr_spatial_test::cpu();
    for(bool paint:{false,true}) {
        const auto fixture=frozen::pbrTerrainFixture(0,paint);
        const auto source=fixture.capture(801);
        cpuCheck(source.ready()&&source.hasPbrMaterials()&&source.requiresEmissive()&&source.draws().size()==1,
            "actual terrain packet owns four material slots, PBR pipeline and emissive attachment");
        const auto weights=frozen::pbrOracleWeights(fixture,{{.0625f,-.0625f,.4f}});
        float sum=0; for(float value:weights) { sum+=value; cpuCheck(value>0,"height/paint fixture exercises every terrain material slot"); }
        cpuCheck(std::fabs(sum-1)<.000001f,"independent terrain height/paint weights sum to one");
        const auto oracle=frozen::pbrTerrainOracle(fixture,{{.0625f,-.0625f,.4f}},matrices());
        cpuCheck(!oracle.discarded&&oracle.planes[2][3]==.67f,"frozen terrain shader oracle selects true PBR material flag");
    }
    auto pbr=frozen::pbrTerrainFixture(0,true).capture(801);
    auto legacy=frozen::terrainPoolFixture(false,.6f,1,.25f,false,801);
    cpuCheck(legacy.appendMaterialPools(pbr)==TerrainCheck::Ready&&legacy.materialBatchCount()==2&&legacy.hasPbrMaterials(),
        "actual mixed legacy/PBR terrain aggregate retains both independent material modes");
    pbr.clear();
    cpuCheck(legacy.ready()&&legacy.draws().size()==2&&legacy.materialAt(0).mode==TerrainMode::LegacyTextures&&
        legacy.materialAt(1).mode==TerrainMode::PbrMaterials,"mixed terrain owns both caller packets after source destruction");
    const std::string terrain=pbrTerrainShader(),lighting=terrainLightingDiagnosticShader();
    const D3D_SHADER_MACRO definitions[]={{"FIREDODO_PBR_TERRAIN_EMISSIVE","1"},{nullptr,nullptr}};
    for(unsigned stage=0;stage<2;++stage) for(unsigned entry=0;entry<2;++entry) {
        Com<ID3DBlob> code,diagnostic; const auto& source=stage==0?terrain:lighting;
        const char* target=stage==0?(entry==0?"vs_5_1":"ps_5_1"):(entry==0?"vs_5_0":"ps_5_0");
        const auto hr=D3DCompile(source.data(),source.size(),"terrain-spatial-cpu-source",stage==0?definitions:nullptr,nullptr,
            entry==0?"vs":"ps",target,D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&diagnostic);
        if(FAILED(hr)&&diagnostic) std::cerr<<static_cast<const char*>(diagnostic->GetBufferPointer());
        cpuCheck(SUCCEEDED(hr)&&code&&code->GetBufferSize()>0,"complete actual terrain producer and spatial deferred lighting VS/PS compile before GPU creation");
    }
    TerrainLightingDiagnosticFrame fresh;
    cpuCheck(!fresh.valid()&&!fresh.spatialProbesEnabled()&&fresh.spatialProbeInfluenceCount()==0,
        "unrecorded terrain consumer publishes no successful probe admission");
    std::cout<<"[PASS] Terrain spatial CPU checks="<<cpuChecks<<" plus unchanged composite27; real four-slot height/paint packets, mixed modes and complete actual shader compilation"<<std::endl;
}
static Scene produceOwned(ID3D12Device* device,ID3D12CommandQueue* queue,TerrainSnapshot source) {
    Scene result; result.pbr=frozen::pbrLightingFixture(801);
    TerrainOutputSnapshot output;
    {
        TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=true;
        TerrainRenderer producer; std::string diagnostic; const auto begin=common::info->GetNumStoredMessages();
        const auto created=producer.create(device,queue,config,source,&diagnostic);
        if(FAILED(created)) std::cerr<<"Actual terrain producer "<<diagnostic<<std::endl;
        require(SUCCEEDED(created),"actual TerrainRenderer creates legacy/PBR material pool pipelines");
        TerrainFrameView view; view.width=view.height=side; view.matrices.assign(source.draws().size(),matrices());
        const auto clearBegin=common::info->GetNumStoredMessages();
        require(SUCCEEDED(producer.record(source,view)),"actual terrain four-slot geometry draws into typed owned material/D32 planes");
        common::producerClears.emplace_back(clearBegin,common::info->GetNumStoredMessages());
        terrainProducerSamplers.emplace_back(begin,common::info->GetNumStoredMessages());
        require(SUCCEEDED(producer.snapshot(output)),"actual terrain output keeps all four material targets and native depth");
        common::samplers.emplace_back(begin,common::info->GetNumStoredMessages());
        source.clear();
        require(SUCCEEDED(producer.submit())&&SUCCEEDED(producer.wait(30000)),"actual terrain upload/source owns material pools through producer fence");
    }
    Frame frame; frame.number=801; frame.reset=Reset::FirstFrame;
    TerrainSceneFrameOwner owner; TerrainSceneInput input;
    require(owner.adopt(std::move(output),frame,{side,side},input,Terrain),"actual terrain-only coverage adopts retired producer attachments after renderer destruction");
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"terrain native deferred ownership list");
    const auto begin=common::info->GetNumStoredMessages();
    require(SUCCEEDED(result.native.record(device,commands.list(),input)),"actual owned terrain deferred generation copies every typed attachment");
    common::samplers.emplace_back(begin,common::info->GetNumStoredMessages());
    constexpr auto readState=static_cast<D3D12_RESOURCE_STATES>(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    std::array<CloudReadback,4> reads; CloudReadback depth;
    for(unsigned role=0;role<4;++role) {
        auto* resource=result.native.resource(role==3?4:role);
        frozen::meshBarrier(commands.list(),resource,readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(reads[role].create(device,resource,side,side))&&SUCCEEDED(reads[role].record(commands.list(),resource)),"actual terrain deferred typed material readback");
        frozen::meshBarrier(commands.list(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,readState);
    }
    frozen::meshBarrier(commands.list(),result.native.depth(),readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(depth.create(device,result.native.depth(),side,side))&&SUCCEEDED(depth.record(commands.list(),result.native.depth())),"actual terrain D32 readback");
    frozen::meshBarrier(commands.list(),result.native.depth(),D3D12_RESOURCE_STATE_COPY_SOURCE,readState);
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"terrain native material copies retire before original scene owner destruction");
    owner=TerrainSceneFrameOwner{};
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const auto at=y*side+x;
        for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads[role].copyRgbaPixel(x,y,result.planes[role][at])),"observed actual terrain material fields feed frozen lighting and unchanged stock GL");
        require(SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[at])),"observed actual terrain source depth feeds stock eye reconstruction");
    }
    require(result.native.coverage()==Terrain&&result.native.emissive(),"spatial terrain source preserves original terrain-only coverage and emissive ABI");
    ++terrainGenerations; return result;
}
static std::array<Image,4> diagnosticMaterial(ID3D12Device*,ID3D12CommandQueue*,
    const frozen::PbrTerrainFixture&,CloudTargetLayout);
static void validateDebug();
static void verifyPbrMaterial(const Scene& scene,const frozen::PbrTerrainFixture& fixture,
    const std::array<Image,4>* rawMaterial=nullptr) {
    unsigned verified=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const auto at=y*side+x;
        if(scene.depth[at]!=.4f) continue;
        const auto expected=frozen::pbrTerrainOracle(fixture,{{(x+.5f)*2/side-1,1-(y+.5f)*2/side,.4f}},matrices());
        require(!expected.discarded,"true terrain PBR geometry remains covered according to independent material oracle");
        for(unsigned role=0;role<4;++role) for(unsigned channel=0;channel<4;++channel) {
            const auto raw=expected.planes[role][channel];
            if(rawMaterial) {
                const float observed=(*rawMaterial)[role][at][channel];
                require(std::isfinite(observed)&&std::fabs(observed-raw)<.00003f,
                    "independent actual FloatDiagnostic terrain producer matches untouched original .00003 material oracle at every component");
                if(role<3) {
                    const float value=scene.planes[role][at][channel];
                    const float steps=role==2?65535.f:255.f;
                    const float integerCode=std::floor(value*steps+.5f);
                    require(std::isfinite(value)&&value>=0&&value<=1&&
                        std::fabs(value-integerCode/steps)<=std::numeric_limits<float>::epsilon(),
                        "actual typed terrain UNORM is a finite in-range normalized integer code");
                    const double conversionInput=(std::max)(0.0,(std::min)(1.0,static_cast<double>(observed)))*steps;
                    const double conversionError=std::fabs(static_cast<double>(integerCode)-conversionInput);
                    if(conversionError>D3D12_FLOAT32_TO_INTEGER_TOLERANCE_IN_ULP)
                        std::cerr<<"Terrain target conversion x="<<x<<" y="<<y<<" role="<<role<<" c="<<channel<<" raw="<<observed<<" integer="<<integerCode<<" integerError="<<conversionError<<std::endl;
                    require(conversionError<=D3D12_FLOAT32_TO_INTEGER_TOLERANCE_IN_ULP,
                        "actual terrain FLOAT-to-UNORM obeys the SDK .6 integer-ULP contract after independent raw scalar verification");
                    ++unormConversionChecks; continue;
                }
            }
            const float steps=role==2?65535.f:255.f;
            const float quantized=std::floor((std::max)(0.f,(std::min)(1.f,raw))*steps+.5f)/steps;
            const float reference=role==3?raw:quantized;
            const float bound=role==3?.0005f*(std::max)(1.f,std::fabs(reference)):.00003f;
            if(std::fabs(scene.planes[role][at][channel]-reference)>=bound)
                std::cerr<<"Terrain material x="<<x<<" y="<<y<<" role="<<role<<" c="<<channel<<" actual="<<scene.planes[role][at][channel]<<" expected="<<reference<<std::endl;
            require(std::isfinite(scene.planes[role][at][channel])&&std::fabs(scene.planes[role][at][channel]-reference)<bound,
                "actual terrain height/paint four-material blend matches untouched scalar terrain oracle after declared target quantization");
        }
        ++materialPixels; ++verified; if(rawMaterial) ++rawMaterialPixels;
    }
    require(verified>0,"actual terrain producer verifies meaningful PBR material coverage at independently expected D32 depth");
}
static Scene produce(ID3D12Device* device,ID3D12CommandQueue* queue,const frozen::PbrTerrainFixture& fixture,
    bool verifyRawConversion=false) {
    auto result=produceOwned(device,queue,fixture.capture(801));
    require(std::all_of(result.depth.begin(),result.depth.end(),[](float value){return value==.4f;}),
        "full-screen actual terrain fixture preserves independent exact .4 D32 coverage at every pixel");
    if(verifyRawConversion) {
        // The original raw oracle is verified independently before applying
        // the SDK integer conversion contract to this actual typed producer.
        // Triplanar mixtures can land inside the legal .6-ULP UNORM interval
        // while an ideal nearest-round-only expectation chooses another code.
        const auto raw=diagnosticMaterial(device,queue,fixture,CloudTargetLayout::FloatDiagnostic);
        verifyPbrMaterial(result,fixture,&raw);
    } else verifyPbrMaterial(result,fixture);
    return result;
}
static void parity(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    unsigned differences=0;
    for(bool paint:{false,true}) {
        const auto scene=produce(device,queue,frozen::pbrTerrainFixture(0,paint));
        for(bool classic:{false,true}) for(unsigned kind=0;kind<12;++kind) {
            Data data; data.volume=common::ordinary::scenario(kind); data.directional=kind==11;
            const auto packet=data.capture(); const auto lighting=common::parameters(classic);
            const auto reference=stock.draw(data,scene,lighting);
            const auto actual=common::draw(device,queue,scene,lighting,&packet);
            common::compare(actual,scene,lighting,reference,"actual terrain height/paint, classic/modern twelve original probe selector scenarios");
            if(kind==0) {
                const auto old=common::draw(device,queue,scene,lighting,nullptr);
                for(unsigned at=0;at<side*side;++at) for(unsigned c=0;c<3;++c)
                    differences+=std::fabs(actual[at][c]-old[at][c])>.005f;
            }
        }
    }
    require(differences>0,"actual spatial terrain local radiance/irradiance distinguish unchanged default-only bank");
    std::array<Stock::Result,3> mips;
    for(unsigned index=0;index<3;++index) {
        auto fixture=frozen::pbrTerrainFixture(0,true);
        for(unsigned slot=0;slot<4;++slot) {
            fixture.material.slots[slot].roughness=1;
            auto& texture=fixture.texture(static_cast<TerrainTextureRole>(static_cast<unsigned>(TerrainTextureRole::MetalRough0)+slot));
            texture.mips[0].bytes[1]=static_cast<std::uint8_t>(index==0?0:(index==1?128:255));
            texture.revision=terrainTextureContentRevision(texture);
        }
        const auto scene=produce(device,queue,fixture); Data data; data.directional=true;
        const auto packet=data.capture(); const auto lighting=common::parameters(); mips[index]=stock.draw(data,scene,lighting);
        require(scene.planes[1][8*side+8][1]==(index==0?0.f:(index==1?128/255.f:1.f)),"all four terrain ORM slots preserve raw roughness0/fractional/1 before probe LOD");
        common::compare(common::draw(device,queue,scene,lighting,&packet),scene,lighting,mips[index],"actual terrain blended raw roughness samples full radiance mip chain before BRDF floor");
    }
    unsigned changedMips=0;
    for(std::size_t i=0;i<mips[0].radiance.size();++i) changedMips+=std::fabs(mips[0].radiance[i]-mips[1].radiance[i])>.01f&&std::fabs(mips[1].radiance[i]-mips[2].radiance[i])>.01f;
    require(changedMips>0,"actual terrain fractional radiance interpolation differs from both endpoint mips");
    Data empty; empty.volume.influences.resize(1); const auto packet=empty.capture();
    const auto scene=produce(device,queue,frozen::pbrTerrainFixture(0,true));
    for(bool classic:{false,true}) {
        const auto lighting=common::parameters(classic); const auto reference=stock.draw(empty,scene,lighting);
        common::compare(common::draw(device,queue,scene,lighting,&packet),scene,lighting,reference,"actual terrain explicit empty local bank retains independently owned real default cube");
    }
    std::cout<<"[PASS] Actual PBR terrain stockGL/frozen scalar parity: four-slot height/paint, modern/classic, twelve selectors, raw roughness mip0/fractional/1 and explicit empty locals; discriminating components="<<differences<<std::endl;
}
static frozen::PbrTerrainFixture transformedFixture(bool triplanar) {
    auto fixture=frozen::pbrTerrainFixture(0,true);
    fixture.material.pbrDetailScale=.5f;
    for(unsigned slot=0;slot<4;++slot) {
        fixture.material.slots[slot].scale={{-.75f,1.25f}};
        fixture.material.slots[slot].offset={{.35f,-.25f}};
        fixture.material.slots[slot].rotation=.35f;
    }
    for(auto& vertex:fixture.vertices) vertex.tangent[3]=-1;
    for(auto& texture:fixture.textures) if(texture.role!=TerrainTextureRole::PaintMap) {
        const auto original=texture.mips[0].bytes; texture.mips[0].width=texture.mips[0].height=2; texture.mips[0].bytes.clear();
        for(unsigned texel=0;texel<4;++texel) {
            auto rgba=original; for(unsigned c=0;c<3;++c) rgba[c]=static_cast<std::uint8_t>(32+((rgba[c]+texel*41)%192));
            texture.mips[0].bytes.insert(texture.mips[0].bytes.end(),rgba.begin(),rgba.end());
        }
        texture.revision=terrainTextureContentRevision(texture);
    }
    if(triplanar) {
        fixture.material.pbrPlanarSampleCount=3; fixture.material.pbrTriplanarBlendFactor=2;
        for(auto& vertex:fixture.vertices) { vertex.normal=frozen::pbrNormalize({{.6f,.3f,.8f}}); vertex.tangent={{1,0,0,-1}}; }
    }
    return fixture;
}
static std::array<Image,4> diagnosticMaterial(ID3D12Device* device,ID3D12CommandQueue* queue,
    const frozen::PbrTerrainFixture& fixture,CloudTargetLayout layout) {
    auto source=fixture.capture(801); TerrainPipelineConfig config; config.layout=layout; config.emissive=true;
    TerrainRenderer producer; const auto begin=common::info->GetNumStoredMessages();
    require(SUCCEEDED(producer.create(device,queue,config,source)),"named material diagnostic actual terrain pipeline");
    TerrainFrameView view; view.width=view.height=side; view.matrices={matrices()};
    const auto clearBegin=common::info->GetNumStoredMessages();
    require(SUCCEEDED(producer.record(source,view)),"named material diagnostic exact same terrain source and transforms");
    common::producerClears.emplace_back(clearBegin,common::info->GetNumStoredMessages());
    common::samplers.emplace_back(begin,common::info->GetNumStoredMessages());
    terrainProducerSamplers.emplace_back(begin,common::info->GetNumStoredMessages());
    std::array<CloudReadback,4> reads; CloudReadback depth;
    for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads[role].create(device,producer.output(role),side,side))&&
        SUCCEEDED(reads[role].record(producer.readbackCommands(),producer.output(role))),"named material diagnostic raw or typed producer MRT readback");
    require(SUCCEEDED(depth.create(device,producer.depthOutput(),side,side))&&SUCCEEDED(depth.record(producer.readbackCommands(),producer.depthOutput())),"named material diagnostic actual D32 readback");
    source.clear(); require(SUCCEEDED(producer.submit())&&SUCCEEDED(producer.wait(30000)),"named material diagnostic producer retires before observed values");
    std::array<Image,4> result;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads[role].copyRgbaPixel(x,y,result[role][y*side+x])),"named material diagnostic observed raw or typed pixel");
        float z=0; require(SUCCEEDED(depth.copyR32fPixel(x,y,z))&&z==.4f,"named material diagnostic unchanged exact terrain source depth");
    }
    return result;
}
static void materialDiagnostic(ID3D12Device* device,ID3D12CommandQueue* queue) {
    std::cout.precision(10);
    for(bool triplanar:{false,true}) {
        const auto fixture=transformedFixture(triplanar);
        const auto typed=diagnosticMaterial(device,queue,fixture,CloudTargetLayout::ViewerHDR);
        const auto raw=diagnosticMaterial(device,queue,fixture,CloudTargetLayout::FloatDiagnostic);
        unsigned boundaryDifferences=0,rawFailures=0,printed=0; float maximumRawError=0;
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
            const auto at=y*side+x;
            const auto oracle=frozen::pbrTerrainOracle(fixture,{{(x+.5f)*2/side-1,1-(y+.5f)*2/side,.4f}},matrices());
            require(!oracle.discarded,"named material diagnostic source has independent full material coverage");
            for(unsigned role=0;role<4;++role) for(unsigned channel=0;channel<4;++channel) {
                const float expected=oracle.planes[role][channel],observed=raw[role][at][channel];
                require(std::isfinite(observed)&&std::isfinite(typed[role][at][channel]),"named material diagnostic observations finite");
                const float error=std::fabs(observed-expected); maximumRawError=(std::max)(maximumRawError,error);
                rawFailures+=error>=.00003f;
                if(role>=3) continue;
                const float steps=role==2?65535.f:255.f;
                const float clamped=(std::max)(0.f,(std::min)(1.f,expected));
                const float quantized=std::floor(clamped*steps+.5f)/steps;
                const bool differs=std::fabs(typed[role][at][channel]-quantized)>=.00003f;
                boundaryDifferences+=differs;
                if((x==11&&y==0)||(differs&&printed<24)) {
                    ++printed;
                    std::cout<<"MaterialDiagnostic triplanar="<<triplanar<<" x="<<x<<" y="<<y<<" role="<<role<<" c="<<channel
                        <<" frozenRaw="<<expected<<" nativeFloat="<<observed<<" rawError="<<error<<" nativeTyped="<<typed[role][at][channel]
                        <<" customNearest="<<quantized<<" frozenScaled="<<expected*steps<<" nativeScaled="<<observed*steps
                        <<" nearestHalfBoundaryDistance="<<std::fabs((expected*steps-std::floor(expected*steps))-.5f)<<std::endl;
                }
            }
        }
        std::cout<<"MaterialDiagnostic summary triplanar="<<triplanar<<" originalRawBound=.00003 rawFailures="<<rawFailures
            <<" maximumRawError="<<maximumRawError<<" typedVsCustomNearestDifferences="<<boundaryDifferences
            <<" productionShaderAndFrozenOracleUnchanged=1 spatialLightingExecuted=0"<<std::endl;
    }
    validateDebug();
}
static void preservation(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Data data; data.directional=true; data.volume.faceColor=true; data.volume.environment={{0,0,1,0,1,0,-1,0,0}}; const auto packet=data.capture();
    for(bool triplanar:{false,true}) {
        auto scene=produce(device,queue,transformedFixture(triplanar),true); scene.pbr.specularOcclusion=true;
        auto lighting=common::parameters(); auto reference=stock.draw(data,scene,lighting);
        const auto ordinary=common::draw(device,queue,scene,lighting,&packet);
        common::compare(ordinary,scene,lighting,reference,"actual terrain signed texture transforms and triplanar material precede unchanged spatial provider");
        lighting.ssaoIrradianceScale=.6f; lighting.ssaoIrradianceMax=.15f; lighting.ssaoEffectValue=.8f; lighting.ssaoEffectSaturation=.4f;
        reference=stock.draw(data,scene,lighting);
        const auto occluded=common::draw(device,queue,scene,lighting,&packet,true,false,.01f,.65f);
        common::compare(occluded,scene,lighting,reference,"terrain SSAO/desaturation/interior/specular occlusion and sun shadows preserve original terminal equations",.01f,.65f);
        require(ordinary!=occluded,"terrain shadow/SSAO controls distinguish the unoccluded native image");
    }
    const auto scene=produce(device,queue,frozen::pbrTerrainFixture(0,true)); const auto lighting=common::parameters();
    const auto defaultOnly=common::draw(device,queue,scene,lighting,nullptr),repeat=common::draw(device,queue,scene,lighting,nullptr);
    require(defaultOnly==repeat,"terrain null spatial/default-only provider replays bit-identically"); common::compareDefault(defaultOnly,scene,lighting,true);
    const auto disabled=common::draw(device,queue,scene,lighting,nullptr,false),disabledAgain=common::draw(device,queue,scene,lighting,nullptr,false);
    require(disabled==disabledAgain&&disabled!=defaultOnly,"terrain disabled-probes policy stays deterministic and distinct from original enabled default bank"); common::compareDefault(disabled,scene,lighting,false);
    auto fixture=frozen::pbrTerrainFixture(0,true); for(auto& vertex:fixture.vertices) vertex.position[0]*=.5f;
    auto aggregate=frozen::terrainPoolFixture(false,.6f,1,.25f,false,801); auto pbr=fixture.capture(801);
    require(aggregate.appendMaterialPools(pbr)==TerrainCheck::Ready,"actual legacy/PBR terrain material pools aggregate into one native draw generation"); pbr.clear();
    const auto mixed=produceOwned(device,queue,std::move(aggregate)); verifyPbrMaterial(mixed,fixture);
    const auto old=common::draw(device,queue,mixed,lighting,nullptr),spatial=common::draw(device,queue,mixed,lighting,&packet);
    const auto legacy=produceOwned(device,queue,frozen::terrainPoolFixture(false,.6f,1,.25f,false,801));
    const auto legacyOld=common::draw(device,queue,legacy,lighting,nullptr),legacySpatial=common::draw(device,queue,legacy,lighting,&packet);
    require(legacyOld==legacySpatial,"actual legacy terrain pixels preserve old default/environment descriptors with spatial bank active");
    unsigned legacyPixels=0,pbrPixels=0,pbrDifferences=0;
    for(unsigned at=0;at<side*side;++at) {
        if(mixed.depth[at]==.6f) {
            ++legacyPixels; require(std::fabs(mixed.planes[2][at][3]-.34f)<.00003f&&mixed.planes[3][at]==Pixel{{0,0,0,0}},"actual mixed legacy terrain keeps distinct non-PBR flag and zero emissive");
            require(old[at]==spatial[at]&&spatial[at]==legacyOld[at],"spatial provider never changes visible legacy terrain in actual mixed material target");
        } else {
            ++pbrPixels; require(mixed.depth[at]==.4f&&std::fabs(mixed.planes[2][at][3]-.67f)<.00003f,"actual mixed nearer PBR terrain retains true PBR flag/D32");
            for(unsigned c=0;c<3;++c) pbrDifferences+=std::fabs(old[at][c]-spatial[at][c])>.005f;
        }
    }
    require(legacyPixels>0&&pbrPixels>0&&pbrDifferences>0,"mixed terrain test exercises both real material branches and discriminating local PBR contributions");
    std::cout<<"[PASS] Terrain transforms/triplanar/shadows/SSAO/default/disabled preservation and actual mixed legacy/PBR pixels: legacy="<<legacyPixels<<" PBR="<<pbrPixels<<" changedPbrComponents="<<pbrDifferences<<std::endl;
}
static void admission(ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    const auto scene=produce(device,queue,frozen::pbrTerrainFixture(0,true)); const auto lighting=common::parameters(); Data data; const auto valid=data.capture();
    PbrProbeSnapshot stale; require(stale.capture(data.ambient(802),data.defaultRadiance(802),data.localRadiance(802),3)==PbrProbeCheck::Ready,"independently valid spatial packet belongs to different actual terrain frame");
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"actual terrain strict retry command list");
    TerrainLightingDiagnosticFrame retry; std::string diagnostic; const auto first=common::info->GetNumStoredMessages();
    const auto rejected=[&](const TerrainPbrLightingSnapshot* pbr,const PbrProbeSnapshot* spatial,bool legacy=false) {
        require(common::record(retry,device,commands.list(),scene,lighting,pbr,spatial,&diagnostic,legacy)==E_INVALIDARG&&
            !retry.valid()&&!retry.color()&&!retry.spatialProbesEnabled()&&retry.spatialProbeLevel()==0&&retry.spatialProbeInfluenceCount()==0&&
            retry.spatialIrradianceCubeCount()==0&&retry.spatialLocalRadianceCubeCount()==0&&common::info->GetNumStoredMessages()==first,
            "invalid terrain spatial frame/packet/policy rejects before allocation and publishes no successful admission");
    };
    rejected(&scene.pbr,&stale); require(diagnostic=="opaque-pbr-spatial-probe-packet-frame","actual terrain stale packet diagnostic");
    PbrProbeSnapshot missing; rejected(&scene.pbr,&missing);
    auto disabled=scene.pbr; disabled.probesEnabled=false; rejected(&disabled,&valid);
    require(diagnostic=="opaque-pbr-spatial-probe-policy","terrain spatial packet cannot enable disabled probe policy");
    rejected(nullptr,&valid); rejected(&scene.pbr,&valid,true);
    const auto begin=common::info->GetNumStoredMessages();
    require(SUCCEEDED(common::record(retry,device,commands.list(),scene,lighting,&scene.pbr,&valid,&diagnostic))&&retry.valid()&&retry.spatialProbesEnabled()&&retry.coverage()==Terrain,
        "same actual terrain consumer accepts corrected valid packet after failed preallocation admission");
    common::samplers.emplace_back(begin,common::info->GetNumStoredMessages());
    CloudReadback read; require(SUCCEEDED(read.create(device,retry.color(),side,side))&&SUCCEEDED(read.record(commands.list(),retry.color()))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"actual terrain corrected retry retires on owner queue"); (void)common::readImage(read);
    D3D12_COMMAND_QUEUE_DESC description{}; Com<ID3D12CommandQueue> otherQueue;
    require(SUCCEEDED(foreign->CreateCommandQueue(&description,IID_PPV_ARGS(&otherQueue))),"foreign terrain queue");
    CloudCommandContext other; require(SUCCEEDED(other.create(foreign,otherQueue.Get()))&&SUCCEEDED(other.begin()),"foreign terrain list");
    TerrainLightingDiagnosticFrame refused; const auto unchanged=common::info->GetNumStoredMessages();
    require(common::record(refused,device,other.list(),scene,lighting,&scene.pbr,&valid)==E_INVALIDARG&&!refused.valid()&&!refused.spatialProbesEnabled()&&common::info->GetNumStoredMessages()==unchanged,
        "terrain foreign-list/device refuses before allocation");
    require(common::record(refused,foreign,other.list(),scene,lighting,&scene.pbr,&valid)==E_INVALIDARG&&!refused.valid(),"foreign canonical device cannot consume actual terrain source attachments");
    std::cout<<"[PASS] Actual terrain strict stale/missing/disabled/legacy rejection, corrected retry, device/list/source ownership; all normal draw calls clear spatial/default/SSAO/shadow staging behind a separate GPU fence"<<std::endl;
}
static void validateDebug() {
    unsigned knownPoint=0,inheritedTerrainLinear=0,inheritedProducerClear=0,linearFirstId=0;
    for(UINT64 index=0;index<common::info->GetNumStoredMessages();++index) {
        SIZE_T size=0; require(SUCCEEDED(common::info->GetMessage(index,nullptr,&size)),"retained terrain spatial diagnostic size");
        std::vector<unsigned char> bytes(size); auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(common::info->GetMessage(index,message,&size)),"retained terrain spatial diagnostic text");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) {
            std::cerr<<"Terrain diagnostic index="<<index<<" ID="<<message->ID<<" "<<message->pDescription<<std::endl;
            require(false,"terrain spatial D3D12 error/corruption");
        }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING) continue;
        const auto contains=[index](const auto& intervals) {
            return std::any_of(intervals.begin(),intervals.end(),[index](const auto& range){return index>=range.first&&index<range.second;});
        };
        const bool sampler=contains(common::samplers),terrainProducer=contains(terrainProducerSamplers),clear=contains(common::producerClears);
        if(clear&&message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE&&
            std::strstr(message->pDescription,"The application did not pass any clear value to resource creation.")) ++inheritedProducerClear;
        else if(sampler&&std::strstr(message->pDescription,
            "ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++knownPoint;
        else if(terrainProducer&&std::strstr(message->pDescription,
            "ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT is not a comparison filter.")) {
            if(inheritedTerrainLinear==0) linearFirstId=static_cast<unsigned>(message->ID);
            require(linearFirstId==static_cast<unsigned>(message->ID),"exact inherited terrain LINEAR sampler warning keeps its observed diagnostic identity");
            ++inheritedTerrainLinear;
        } else {
            std::cerr<<"Terrain warning index="<<index<<" ID="<<message->ID<<" samplerScope="<<sampler<<" terrainProducerScope="<<terrainProducer<<" clearScope="<<clear<<" "<<message->pDescription<<std::endl;
            require(false,"new or unclassified terrain spatial D3D12 warning");
        }
    }
    require(common::info->GetNumMessagesDiscardedByMessageCountLimit()==0,"terrain spatial diagnostics never filtered or discarded");
    std::cout<<"[PASS] Terrain spatial full HDR images="<<common::images<<" defined stockGL/frozen scalar pairs="<<common::pairs
        <<" new warnings/errors/corruption/discarded=0; inherited scoped POINTsampler="<<knownPoint
        <<" terrainProducerLINEARsampler="<<inheritedTerrainLinear<<" observedLINEARmessageID="<<linearFirstId<<" inheritedProducerClear="<<inheritedProducerClear<<std::endl;
}
}
int main(int argc,char** argv) {
    terrain_spatial_test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    const bool materialDiagnostic=argc==2&&!std::strcmp(argv[1],"--material-diagnostic");
    require(argc==1||materialDiagnostic,"terrain spatial suite accepts --cpu-only or named --material-diagnostic");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"terrain spatial actual D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"terrain spatial factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc{}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"terrain spatial adapter metadata");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break; }
        adapter.Reset();
    }
    require(device!=nullptr,"terrain spatial hardware D3D12 required"); Com<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"terrain spatial bounded unfiltered diagnostic bank");
    mesh_spatial_test::info=info.Get(); D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"terrain spatial direct queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    if(materialDiagnostic) { terrain_spatial_test::materialDiagnostic(device.Get(),queue.Get()); return 0; }
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign;
    require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"terrain spatial actual foreign device");
    spatial_alpha_test::gl_oracle::Context context; terrain_spatial_test::Stock stock;
    terrain_spatial_test::parity(stock,device.Get(),queue.Get());
    terrain_spatial_test::preservation(stock,device.Get(),queue.Get());
    terrain_spatial_test::admission(device.Get(),foreign.Get(),queue.Get());
    terrain_spatial_test::validateDebug();
    std::cout<<"[PASS] Actual terrain spatial suite complete: generations="<<terrain_spatial_test::terrainGenerations<<" materialOraclePixels="<<terrain_spatial_test::materialPixels
        <<" independentRawOraclePixels="<<terrain_spatial_test::rawMaterialPixels<<" SDKunormConversionChecks="<<terrain_spatial_test::unormConversionChecks
        <<" HDRimages="<<mesh_spatial_test::images<<" stockGL/frozenScalarPairs="<<mesh_spatial_test::pairs<<" meshFixtureExecutions=0"<<std::endl;
    return 0;
}
