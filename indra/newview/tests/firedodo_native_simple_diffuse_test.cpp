// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual non-shiny SIMPLE still consumes modern probe irradiance in soften.
// Compare linear HDR before presentation; preserve the earlier shiny suite.
#pragma push_macro("main")
#undef main
#define main simpleDiffuseUnusedShinyMain
#include "firedodo_native_simple_shiny_test.cpp"
#undef main
#pragma pop_macro("main")

namespace simple_diffuse_test {
namespace simple=simple_shiny_test; namespace spatial=legacy_spatial_test; namespace accepted=legacy_ssr_test;
namespace common=mesh_spatial_test; namespace frozen=firedodo_native_test; namespace gl=spatial_alpha_test::gl_oracle;
using Scene=common::Scene; using Pixel=common::Pixel; using Pixels=common::Image; using Fixture=simple::Fixture; using Data=pbr_spatial_test::Data;
constexpr unsigned side=::extent;
static unsigned cpuChecks=0,materialPairs=0,terminalPairs=0,oldKindContrasts=0,irradianceResponses=0,mixedZeroPixels=0,mixedShinyPixels=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
static Fixture neutral(bool weighted=false,bool mask=false) { Fixture result(mask?255u:0u,weighted,mask,weighted?1u:0u);
    for(auto& vertex:result.vertices) vertex.color={{255,255,255,static_cast<std::uint8_t>(mask?255:0)}};
    result.image=frozen_pbr::texture(99600,{{.65f,.65f,.65f,mask?1.f:0.f}}); return result;
}
static TerrainLightingParameters lighting(bool classic=false) { auto result=accepted::lighting(classic); result.sunlight={{0,0,0}}; result.ambient={{.75f,.2f,.04f}}; result.preExposure=1; return result; }
static frozen::LegacyLightingFixture controls() { frozen::LegacyLightingFixture result; result.irradiance={{.02f,.15f,.75f}}; result.radiance={{.8f,.6f,.4f}}; return result; }
static void cpu() {
    for(bool weighted:{false,true}) for(bool mask:{false,true}) { auto input=neutral(weighted,mask); auto source=input.capture(); input=Fixture{};
        check(source.ready()&&source.draws()[0].skinned==weighted&&source.vertices()[0].color[3]==(mask?255u:0u),"independent actual zero-shine/mask source identity and raw alpha/color survive caller destruction"); }
    TerrainLightingDiagnosticFrame fresh; check(!fresh.valid()&&!fresh.simpleLegacyDiffuseEnabled()&&!fresh.simpleLegacyShinyEnabled(),"new diffuse success telemetry does not exist on unrecorded owner");
    const auto shader=terrainLightingDiagnosticShader(); for(unsigned stage=0;stage<2;++stage) { Com<ID3DBlob> code,error; const auto hr=D3DCompile(shader.data(),shader.size(),"simple-diffuse-test",nullptr,nullptr,stage?"ps":"vs",stage?"ps_5_0":"vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&error);
        if(FAILED(hr)&&error) std::cerr<<static_cast<const char*>(error->GetBufferPointer()); check(SUCCEEDED(hr)&&code,"complete shared SIMPLE diffuse shader compiles both actual stages before GPU creation"); }
    std::cout<<"[PASS] SIMPLE diffuse CPU="<<cpuChecks<<std::endl;
}
struct Stock:simple::Stock {
    std::array<GLuint,2> maskPrograms{};
    Stock() { for(unsigned weighted=0;weighted<2;++weighted) { const auto current=api.glCreateProgram(); maskPrograms[weighted]=current; const auto prefix=prefixSimple()+(weighted?"#define HAS_SKIN 1\n":"");
        attach(current,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/objects/nonindexedTextureV.glsl"));
        if(weighted) attach(current,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/avatar/objectSkinV.glsl"));
        attach(current,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/deferred/diffuseV.glsl"));
        const auto fragment=prefix+"#define FRAGMENT_SHADER 1\n"; attach(current,GL_FRAGMENT_SHADER,fragment+alpha_ssr_test::sourceFile("class1/deferred/deferredUtil.glsl"));
        attach(current,GL_FRAGMENT_SHADER,fragment+alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl")); attach(current,GL_FRAGMENT_SHADER,fragment+alpha_ssr_test::sourceFile("class1/deferred/diffuseAlphaMaskF.glsl"));
        outputLocation(current,0,"frag_data"); link(current,"complete unchanged diffuseV/AlphaMaskF static and weighted source links without material substitution"); }
    }
    std::array<Pixels,4> material(const Fixture& input) { if(!input.masked) return geometry(input,true);
        const unsigned slot=input.rigged?1u:0u; const auto previous=geometryPrograms[slot]; geometryPrograms[slot]=maskPrograms[slot]; api.glUseProgram(maskPrograms[slot]);
        uniformFloat(api.glGetUniformLocation(maskPrograms[slot],"minimum_alpha"),.25f); const auto observed=geometry(input,false); geometryPrograms[slot]=previous; return observed;
    }
    ~Stock() { api.glUseProgram(0); for(auto current:maskPrograms) api.glDeleteProgram(current); }
};
static void material(Stock& stock,const Scene& scene,const Fixture& input) { const auto source=stock.material(input); unsigned covered=0;
    for(unsigned at=0;at<side*side;++at) { if(scene.depth[at]>=1) continue; ++covered; require(std::fabs(scene.depth[at]-.4f)<.00002f,"actual source SIMPLE producer retains original fixed-pose D32 bound");
        for(unsigned role=0;role<4;++role) for(unsigned c=0;c<4;++c) { const float bound=role<2?.0041f:(role==2?.00006f:.002f); require(std::fabs(scene.planes[role][at][c]-source[role][at][c])<bound,"actual zero-shine or masked native producer matches unchanged stock four-plane material at original bounds"); }
        require(scene.planes[1][at]==Pixel{}&&scene.planes[2][at][2]==0&&scene.planes[0][at][3]==0,"observed SIMPLE diffuse/spec0/env0 fields cannot be relabelled as shiny, PBR or emissive"); }
    require(covered>0,"zero-shine/mask source material oracle checks actual covered pixels"); ++materialPairs;
}
static HRESULT record(TerrainLightingDiagnosticFrame& output,ID3D12Device* device,ID3D12GraphicsCommandList* list,const Scene& scene,const TerrainLightingParameters& light,
    const TerrainPbrLightingSnapshot* pbr,const PbrProbeSnapshot* local=nullptr,const TerrainSunShadowSnapshot* shadow=nullptr,const TerrainAmbientOcclusionSnapshot* ao=nullptr,
    std::string* diagnostic=nullptr,bool diffuse=true,bool shiny=false,bool legacy=false) {
    return output.record(device,list,scene.native,light,diagnostic,shadow,ao,nullptr,nullptr,nullptr,pbr,legacy,nullptr,nullptr,nullptr,nullptr,nullptr,{},local,nullptr,shiny,diffuse);
}
static Pixels draw(ID3D12Device* device,ID3D12CommandQueue* queue,const Scene& scene,const TerrainLightingParameters& light,const frozen::LegacyLightingFixture& control,const PbrProbeSnapshot* supplied=nullptr) {
    auto pbr=scene.pbr; auto local=supplied?*supplied:PbrProbeSnapshot{}; TerrainSunShadowSnapshot shadow; shadow.extent={side,side}; shadow.texels.assign(side*side,control.shadow);
    TerrainAmbientOcclusionSnapshot ao; ao.extent={side,side}; ao.texels.assign(side*side,control.ao); CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"SIMPLE diffuse canonical owned late-light caller list");
    TerrainLightingDiagnosticFrame output; std::string diagnostic; const auto begin=accepted::info->GetNumStoredMessages(); const auto hr=record(output,device,commands.list(),scene,light,&pbr,supplied?&local:nullptr,&shadow,&ao,&diagnostic);
    accepted::samplers.emplace_back(begin,accepted::info->GetNumStoredMessages()); if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&output.valid()&&output.simpleLegacyDiffuseEnabled()&&!output.simpleLegacyShinyEnabled()&&output.coverage()==scene.native.coverage()&&output.spatialProbesEnabled()==(supplied!=nullptr),"explicit all-pixel SIMPLE legacy diffuse success telemetry retains exact source coverage and default/local policy");
    CloudReadback read; require(SUCCEEDED(read.create(device,output.color(),side,side))&&SUCCEEDED(read.record(commands.list(),output.color())),"actual linear HDR diffuse terminal observed before display tone/exposure composition");
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(commands.submit()),"second fence retains independently owned diffuse probe/LUT/shadow/AO data");
    pbr={}; local.clear(); shadow={}; ao={}; require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(commands.wait(30000)),"late diffuse consumer retires destroyed caller inputs while externally owned G-buffers remain retained"); return common::readImage(read);
}
static void compare(const Pixels& actual,const Stock::Result& source,const TerrainLightingParameters& light,const Scene& scene,const char* label) {
    unsigned covered=0; for(unsigned at=0;at<side*side;++at) { if(scene.depth[at]>=1) continue; ++covered;
        for(unsigned c=0;c<3;++c) { const float expected=source.terminal.pixels[at][c]*light.preExposure,bound=.002f+.001f*std::fabs(expected);
            if(!std::isfinite(actual[at][c])||std::fabs(actual[at][c]-expected)>=bound) std::cerr<<label<<" pixel="<<at<<" c="<<c<<" native="<<actual[at][c]<<" stock="<<expected<<" bound="<<bound<<std::endl;
            require(std::isfinite(actual[at][c])&&std::fabs(actual[at][c]-expected)<bound,"actual unchanged source-extracted soften diffuse terminal retains original .002+.001abs bound before tonemapping"); }
        require(actual[at][3]==1,"covered all-pixel SIMPLE diffuse layer keeps exact opaque composition alpha"); }
    require(covered>0,"diffuse terminal oracle checks genuinely covered native source pixels"); ++terminalPairs; std::cout<<"[PASS] SIMPLE diffuse "<<label<<" covered="<<covered<<std::endl;
}
static unsigned different(const Pixels& first,const Pixels& second) { unsigned changed=0; for(unsigned at=0;at<side*side;++at) for(unsigned c=0;c<3;++c) changed+=std::fabs(first[at][c]-second[at][c])>.002f+.001f*std::fabs(first[at][c]); return changed; }
static void defaults(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto control=controls(); const auto history=accepted::history(device,queue,.345f); stock.spatial=nullptr;
    for(bool mask:{false,true}) for(bool weighted:{false,true}) { const auto input=neutral(weighted,mask); auto scene=simple::produce(device,queue,input,accepted::probe(control,false)); material(stock,scene,input);
        for(bool classic:{false,true}) { const auto light=lighting(classic); auto p=accepted::parameters(scene.pbr); p.poisson=stock.poisson; const auto source=stock.terminal(scene,light,history,p,control); const auto actual=draw(device,queue,scene,light,control);
            compare(actual,source,light,scene,"neutral zero-spec/env primitive uses default irradiance in modern and atmosphere in classic");
            if(!classic) { const auto old=simple::draw(device,queue,scene,light,control,nullptr,nullptr,false); const auto count=different(actual,old); require(count>0,"new actual-GL diffuse terminal decisively differs from old warm kind0 before display tonemapping"); oldKindContrasts+=count; }
            auto altered=control; altered.irradiance={{.7f,.08f,.025f}}; scene.pbr=accepted::probe(altered,false); const auto changed=draw(device,queue,scene,light,altered); const auto changedSource=stock.terminal(scene,light,history,p,altered);
            compare(changed,changedSource,light,scene,"irradiance-only source change preserves original zero-spec diffuse terminal equations");
            if(!classic) { const auto count=different(actual,changed); require(count>0,"modern zero-spec SIMPLE responds to owned irradiance independent of shininess"); irradianceResponses+=count; }
            else require(actual==changed,"classic zero-spec SIMPLE remains independent of unused modern irradiance cube");
            auto unused=altered; unused.radiance={{30,20,10}}; unused.lutScale=.13f; scene.pbr=accepted::probe(unused,true);
            require(changed==draw(device,queue,scene,light,unused),"zero spec/env terminal ignores otherwise valid HDR radiance mips and legacy LUT changes exactly"); scene.pbr=accepted::probe(control,false);
        }
    }
}
static void locals(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Data data; data.volume.influences.resize(2); data.volume.influences[1].index[3]=1; data.volume.influences[1].sphere={{0,0,-1,4}};
    const auto packet=data.capture(); const auto control=controls(); const auto history=accepted::history(device,queue,.345f);
    for(bool mask:{false,true}) for(bool weighted:{false,true}) { const auto input=neutral(weighted,mask); const auto scene=simple::produce(device,queue,input,spatial::defaultProbe(data));
        for(bool classic:{false,true}) { const auto light=lighting(classic); auto p=accepted::parameters(scene.pbr); p.poisson=stock.poisson; stock.spatial=&data;
            const auto actual=draw(device,queue,scene,light,control,&packet); compare(actual,stock.terminal(scene,light,history,p,control),light,scene,"actual strong local irradiance reaches zero-spec ordinary/masked static/weighted SIMPLE");
            stock.spatial=nullptr; const auto baseline=draw(device,queue,scene,light,control); compare(baseline,stock.terminal(scene,light,history,p,control),light,scene,"enabled native level0 keeps default ambient cube while zero spec/env remain observed");
            if(!classic) { const auto count=different(actual,baseline); require(count>0,"modern local irradiance changes zero-spec primitive beyond native default cube at unchanged bound"); irradianceResponses+=count; }
            else require(actual==baseline,"classic zero-spec source selects atmosphere ambient independently of ordinary local probe selection");
        }
    }
    Data empty; empty.volume.influences.resize(1); const auto emptyPacket=empty.capture(); const auto scene=simple::produce(device,queue,neutral(),spatial::defaultProbe(empty)); const auto light=lighting(); auto p=accepted::parameters(scene.pbr); p.poisson=stock.poisson;
    stock.spatial=&empty; const auto actual=draw(device,queue,scene,light,control,&emptyPacket); compare(actual,stock.terminal(scene,light,history,p,control),light,scene,"explicit validated empty-local packet preserves enabled default irradiance");
    stock.spatial=nullptr; require(actual==draw(device,queue,scene,light,control),"empty-local and level0 default-only zero-spec irradiance output are exact");
}
static Scene produceBank(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Fixture> inputs,const TerrainPbrLightingSnapshot& pbr,std::uint32_t coverage=Opaque) {
    std::vector<GrassDrawSource> sources; for(std::size_t i=0;i<inputs.size();++i) sources.push_back(inputs[i].source(99710+i)); GrassSnapshot packet;
    require(packet.capture({801,1,99720,1},sources.data(),sources.size())==GrassCheck::Ready,"actual mixed zero/positive shine shares one owned SIMPLE producer bank"); auto camera=frozen::legacyView(inputs.size()); for(std::size_t i=0;i<inputs.size();++i) camera.matrices[i]=inputs[i].pose;
    GrassRenderer renderer; const auto begin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(renderer.create(device,queue,frozen::legacyConfig(CloudTargetLayout::ViewerHDR),packet,nullptr,TexturedMeshMode::OpaqueSimple)),"actual mixed SIMPLE geometry uses the unchanged native diffuse producer"); accepted::samplers.emplace_back(begin,accepted::info->GetNumStoredMessages());
    const auto clear=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(renderer.record(packet,camera)),"actual global mixed SIMPLE vertex/index and material offsets raster"); common::producerClears.emplace_back(clear,accepted::info->GetNumStoredMessages()); TerrainOutputSnapshot output; require(SUCCEEDED(renderer.snapshot(output)),"owned mixed SIMPLE typed material/depth copies");
    std::array<CloudReadback,4> reads; CloudReadback depth; for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads[role].create(device,renderer.output(role),side,side))&&SUCCEEDED(reads[role].record(renderer.readbackCommands(),renderer.output(role))),"mixed SIMPLE four-plane observations");
    require(SUCCEEDED(depth.create(device,renderer.depthOutput(),side,side))&&SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput()))&&SUCCEEDED(renderer.submit()),"mixed native producer source retirement starts"); packet.clear(); camera={}; inputs.clear(); sources.clear(); require(SUCCEEDED(renderer.wait(30000)),"mixed SIMPLE source geometry/material/skin arrays expire before producer retirement"); Scene result; result.simple=true; result.pbr=pbr;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads[role].copyRgbaPixel(x,y,result.planes[role][y*side+x])),"mixed raw source plane pixel"); require(SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[y*side+x])),"mixed raw source depth pixel"); }
    Frame frame; frame.number=801; frame.reset=Reset::FirstFrame; TerrainSceneFrameOwner owner; TerrainSceneInput adopted; require(owner.adopt(std::move(output),frame,{side,side},adopted,coverage),"actual producer preserves declared typed source coverage identity"); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(result.native.record(device,commands.list(),adopted))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"mixed zero+shiny typed source transfers independently of old producer/authoring owners"); return result;
}
static void mixed(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto control=controls(); const auto history=accepted::history(device,queue,.345f); Data data; data.volume.influences.resize(2); data.volume.influences[1].index[3]=1; data.volume.influences[1].sphere={{0,0,-1,4}}; const auto packet=data.capture();
    for(bool weighted:{false,true}) { auto zero=neutral(weighted),shiny=zero; for(auto& vertex:zero.vertices) vertex.position[0]=(vertex.position[0]-1)*.5f;
        for(auto& vertex:shiny.vertices) { vertex.position[0]=(vertex.position[0]+1)*.5f; vertex.color[3]=191; }
        const auto zeroSource=stock.geometry(zero,false),shinySource=stock.geometry(shiny,false); const auto scene=produceBank(device,queue,{zero,shiny},spatial::defaultProbe(data));
        for(unsigned at=0;at<side*side;++at) { const bool left=at%side<side/2; const auto& expected=left?zeroSource:shinySource;
            for(unsigned role=0;role<4;++role) for(unsigned c=0;c<4;++c) { const float bound=role<2?.0041f:(role==2?.00006f:.002f); require(std::fabs(scene.planes[role][at][c]-expected[role][at][c])<bound,"mixed actual GL diffuse producers retain both zero and positive-shine typed fields at original bounds"); }
            require(std::fabs(scene.depth[at]-.4f)<.00002f,"mixed zero+shiny SIMPLE source covers original D32 footprint"); if(left) { ++mixedZeroPixels; require(scene.planes[1][at]==Pixel{}&&scene.planes[2][at][2]==0,"mixed layer contains genuine spec/env zero region"); } else { ++mixedShinyPixels; require(scene.planes[1][at][3]>0&&scene.planes[2][at][2]>0,"mixed layer preserves positive source shininess region"); } }
        for(bool local:{false,true}) { stock.spatial=local?&data:nullptr; const auto light=lighting(); auto p=accepted::parameters(scene.pbr); p.poisson=stock.poisson;
            const auto actual=draw(device,queue,scene,light,control,local?&packet:nullptr); compare(actual,stock.terminal(scene,light,history,p,control),light,scene,"actual all-pixel legacy terminal handles zero+shiny in one SIMPLE bank with default/local irradiance");
            const auto old=simple::draw(device,queue,scene,light,control,local?&packet:nullptr); unsigned contrast=0; for(unsigned at=0;at<side*side;++at) if(at%side<side/2) for(unsigned c=0;c<3;++c) contrast+=std::fabs(actual[at][c]-old[at][c])>.002f+.001f*std::fabs(actual[at][c]);
            require(contrast>0,"old positive-shine-only predicate leaves a decisive warm zero region within the same mixed layer"); oldKindContrasts+=contrast; }
    }
    stock.spatial=nullptr; require(mixedZeroPixels&&mixedShinyPixels,"mixed source terminal gates checked both actual material species");
}
static void holesAndControls(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    auto control=controls(); const auto history=accepted::history(device,queue,.345f); stock.spatial=nullptr;
    for(bool weighted:{false,true}) { auto input=neutral(weighted,true); input.image=frozen_pbr::texture(99620,{{.65f,.65f,.65f,0},{.65f,.65f,.65f,.1f},{.65f,.65f,.65f,.9f},{.65f,.65f,.65f,1}},2,2);
        const auto scene=simple::produce(device,queue,input,accepted::probe(control,false)); material(stock,scene,input); const auto light=lighting(); auto p=accepted::parameters(scene.pbr); p.poisson=stock.poisson;
        const auto actual=draw(device,queue,scene,light,control); compare(actual,stock.terminal(scene,light,history,p,control),light,scene,"actual masked alpha holes preserve covered diffuse irradiance and unlit empty pixels"); unsigned holes=0;
        for(unsigned at=0;at<side*side;++at) if(scene.depth[at]>=1) { ++holes; require(actual[at]==Pixel{},"alpha-mask uncovered source cannot acquire invented ambient color or opaque composition alpha"); }
        require(holes==side*side/2,"actual alpha-mask producer has independently positive authored holes and covered zero-spec pixels");
    }
    auto tilted=neutral(true); for(auto& vertex:tilted.vertices) vertex.normal={{.3f,.4f,.8660254f}}; control.shadow=.37f; control.ao=.45f;
    const auto scene=simple::produce(device,queue,tilted,accepted::probe(control,false)); material(stock,scene,tilted);
    for(float exposure:{.125f,2.f}) { auto light=lighting(); light.sunlight={{.3f,.4f,.5f}}; light.preExposure=exposure; light.ssaoEffectSaturation=.4f; auto p=accepted::parameters(scene.pbr); p.poisson=stock.poisson;
        compare(draw(device,queue,scene,light,control),stock.terminal(scene,light,history,p,control),light,scene,"actual off-axis weighted normal, AO/shadow and independent preExposure retain source diffuse terminal"); }
}
static void admission(ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    const auto control=controls(); const auto light=lighting(); auto pbr=accepted::probe(control,false); auto scene=simple::produce(device,queue,neutral(),pbr); CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"diffuse strict canonical list"); TerrainLightingDiagnosticFrame output;
    const auto reject=[&](const TerrainPbrLightingSnapshot* probe,bool shiny=false,bool legacy=false,ID3D12Device* used=nullptr) { const auto before=accepted::info->GetNumStoredMessages(); std::string diagnostic;
        require(record(output,used?used:device,commands.list(),scene,light,probe,nullptr,nullptr,nullptr,&diagnostic,true,shiny,legacy)==E_INVALIDARG&&!output.valid()&&!output.color()&&!output.simpleLegacyDiffuseEnabled()&&!output.simpleLegacyShinyEnabled()&&accepted::info->GetNumStoredMessages()==before,
            "diffuse class3/frame/LUT/probe/mutual-policy/device guard refuses before allocation/commands and success telemetry"); };
    reject(nullptr); auto missing=pbr; missing.legacyLightFunc={}; reject(&missing); auto disabled=pbr; disabled.probesEnabled=false; reject(&disabled); auto stale=pbr; stale.frame=802; reject(&stale); reject(&pbr,true,false); reject(&pbr,false,true); reject(&pbr,false,false,foreign);
    D3D12_COMMAND_QUEUE_DESC description{}; Com<ID3D12CommandQueue> foreignQueue; CloudCommandContext other; require(SUCCEEDED(foreign->CreateCommandQueue(&description,IID_PPV_ARGS(&foreignQueue)))&&SUCCEEDED(other.create(foreign,foreignQueue.Get()))&&SUCCEEDED(other.begin()),"diffuse actual foreign caller list"); const auto before=accepted::info->GetNumStoredMessages();
    require(record(output,device,other.list(),scene,light,&pbr)==E_INVALIDARG&&!output.valid()&&!output.simpleLegacyDiffuseEnabled()&&accepted::info->GetNumStoredMessages()==before,"foreign list identity rejects independently of valid diffuse source data");
    const auto begin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(record(output,device,commands.list(),scene,light,&pbr))&&output.simpleLegacyDiffuseEnabled()&&!output.simpleLegacyShinyEnabled(),"same diffuse consumer accepts corrected frame/policy after all preallocation rejections"); accepted::samplers.emplace_back(begin,accepted::info->GetNumStoredMessages());
    CloudReadback read; require(SUCCEEDED(read.create(device,output.color(),side,side))&&SUCCEEDED(read.record(commands.list(),output.color()))&&SUCCEEDED(commands.submit()),"corrected diffuse consumer submits its owned cube/LUT constants"); pbr={}; scene.pbr={}; require(SUCCEEDED(commands.wait(30000)),"corrected diffuse owns expired CPU probe/material metadata while borrowed GPU input remains retained"); const auto pixels=common::readImage(read); for(const auto& pixel:pixels) for(float value:pixel) require(std::isfinite(value),"corrected diffuse generation retires finite linear HDR");
    require(record(output,device,commands.list(),scene,light,nullptr)==E_UNEXPECTED,"immutable successful diffuse generation refuses second record");
    // A valid typed source with an additional family bit independently proves
    // the coverage guard, with a valid LUT/frame and a fresh canonical list.
    const auto coverageProbe=accepted::probe(control,false); const auto disallowed=produceBank(device,queue,{neutral()},coverageProbe,Opaque|Terrain); CloudCommandContext policyCommands;
    require(SUCCEEDED(policyCommands.create(device,queue))&&SUCCEEDED(policyCommands.begin())&&disallowed.native.coverage()==(Opaque|Terrain),"valid independent combined-family typed metadata and canonical list for exact coverage policy");
    TerrainLightingDiagnosticFrame excluded; const auto untouched=accepted::info->GetNumStoredMessages(); require(record(excluded,device,policyCommands.list(),disallowed,light,&coverageProbe)==E_INVALIDARG&&!excluded.valid()&&!excluded.simpleLegacyDiffuseEnabled()&&accepted::info->GetNumStoredMessages()==untouched,
        "valid combined-family coverage refuses diffuse opt-in independently of LUT/frame/list and without success metadata");
    const Scene absent; TerrainLightingDiagnosticFrame missingSource; const auto missingBefore=accepted::info->GetNumStoredMessages();
    require(record(missingSource,device,policyCommands.list(),absent,light,&coverageProbe)==E_INVALIDARG&&!missingSource.valid()&&!missingSource.simpleLegacyDiffuseEnabled()&&accepted::info->GetNumStoredMessages()==missingBefore,
        "absent typed source refuses with an independently valid supplied probe rather than missing LUT/probe metadata");
}
}
int main(int argc,char** argv) {
    simple_diffuse_test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"SIMPLE diffuse suite accepts --cpu-only only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"SIMPLE diffuse actual debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"SIMPLE diffuse DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) { DXGI_ADAPTER_DESC1 description{};
        require(SUCCEEDED(adapter->GetDesc1(&description)),"SIMPLE diffuse hardware metadata"); if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset(); }
    require(device!=nullptr,"SIMPLE diffuse requires actual hardware"); Com<ID3D12InfoQueue> info; require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"bounded unfiltered SIMPLE diffuse diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get(); D3D12_COMMAND_QUEUE_DESC description{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"SIMPLE diffuse actual direct queue"); mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign; require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"SIMPLE diffuse independent foreign device");
    spatial_alpha_test::gl_oracle::Context context; simple_diffuse_test::Stock stock; simple_diffuse_test::defaults(stock,device.Get(),queue.Get()); simple_diffuse_test::locals(stock,device.Get(),queue.Get());
    simple_diffuse_test::mixed(stock,device.Get(),queue.Get()); simple_diffuse_test::holesAndControls(stock,device.Get(),queue.Get()); simple_diffuse_test::admission(device.Get(),foreign.Get(),queue.Get()); legacy_ssr_test::validateDebug();
    std::cout<<"[PASS] Native SIMPLE diffuse CPU="<<simple_diffuse_test::cpuChecks<<" materialPairs="<<simple_diffuse_test::materialPairs<<" actualSoftenPairs="<<simple_diffuse_test::terminalPairs<<" oldKind0Contrasts="<<simple_diffuse_test::oldKindContrasts
        <<" irradianceResponseChannels="<<simple_diffuse_test::irradianceResponses<<" mixedZeroPixels="<<simple_diffuse_test::mixedZeroPixels<<" mixedShinyPixels="<<simple_diffuse_test::mixedShinyPixels
        <<" originalTerminalBound=.002+.001abs sourceOracle=unchanged-legacy-soften-extraction displayTonemap=0 fullSoftenClaim=0 class2ProbeDisabledClaim=0"<<std::endl; return 0;
}
