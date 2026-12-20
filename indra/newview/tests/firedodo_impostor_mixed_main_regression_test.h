// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_impostor_mixed_main_alpha_tap.h"

// Additive two-pool main routing evidence. Source family4 and the original main
// regressions remain unchanged. GL planes are observations only.
namespace impostor_mixed_main_test
{
namespace common=impostor_simple_attachment_main_gpu_test;
namespace mask=mask_attachment_test;
namespace base=impostor_test;
namespace source=impostor_simple_attachment_test;
namespace material=material_replay;
namespace raster=raster_replay;
namespace inputs=orientation_test;
namespace json=boost::json;
using Image=base::Image;
using Draw=mask::Draw;
using Ticket=firedodo_native::ImpostorSimpleAttachmentMainTicket;
using Range=firedodo_native::ImpostorSimpleAttachmentMainRange;
using Capture=firedodo_native::ImpostorSimpleAttachmentMainCapture;
using Route=firedodo_native::ImpostorSimpleAttachmentMainRoute;
using Progress=firedodo_native::ImpostorSimpleAttachmentMainProgress;
constexpr unsigned side=base::side;

static json::object save(raster::Files& files,const std::string& stem,const Image& image)
{
    auto result=material::save(files,stem,inputs::image(image));
    result["emissive"]=inputs::raw(files,stem+"-emissive.f32",image.planes[3].data(),sizeof(image.planes[3]));
    return result;
}
static json::array drawInputs(raster::Files& files,const std::vector<Draw>& draws,const std::string& prefix="")
{
    json::array result;
    for(unsigned at=0;at<draws.size();++at) {
        const auto& draw=draws[at]; const auto stem=prefix+"attachment"+std::to_string(at); std::array<float,44> matrices{};
        std::copy(draw.mesh.pose.modelViewProjection.begin(),draw.mesh.pose.modelViewProjection.end(),matrices.begin());
        std::copy(draw.mesh.pose.modelView.begin(),draw.mesh.pose.modelView.end(),matrices.begin()+16);
        std::copy(draw.mesh.pose.normalTransform.begin(),draw.mesh.pose.normalTransform.end(),matrices.begin()+32);
        result.push_back(json::object{{"masked",draw.masked},{"cutoff",draw.cutoff},{"frontFace",draw.mesh.state.frontFace},
            {"vertices",inputs::raw(files,stem+"-vertices.bin",draw.mesh.vertices.data(),sizeof(draw.mesh.vertices))},
            {"indices",inputs::raw(files,stem+"-indices.bin",draw.mesh.indices.data(),sizeof(draw.mesh.indices))},
            {"matrices",inputs::raw(files,stem+"-matrices.f32",matrices.data(),sizeof(matrices))},
            {"uvMatrix",inputs::raw(files,stem+"-uv.f32",draw.mesh.animation.data(),sizeof(draw.mesh.animation))},
            {"texture",inputs::raw(files,stem+"-texture.f32",draw.mesh.image.mips[0].bytes.data(),draw.mesh.image.mips[0].bytes.size())},
            {"textureWidth",4},{"textureHeight",4},{"textureU","repeat"},{"textureV","mirror"},{"textureFilter","point"}});
    }
    return result;
}
static Draw positioned(Draw draw,float x,float y,float z)
{
    draw.mesh.pose.modelView[3]=x;draw.mesh.pose.modelView[7]=y;draw.mesh.pose.modelView[11]=z;
    draw.mesh.pose.modelViewProjection=source::multiply(source::projection(),draw.mesh.pose.modelView); return draw;
}
static common::Produced ordinary(ID3D12Device* device,ID3D12CommandQueue* queue,const std::vector<Draw>& draws,bool masked)
{
    require(!draws.empty(),"each actual ordinary pool retains its unrelated world draw");
    std::vector<GrassDrawSource> sources;GrassFrameView view;view.width=view.height=side;
    for(const auto& draw:draws) {require(draw.masked==masked,"pool producer consumes only its actual physical family");sources.push_back(draw.source());view.matrices.push_back(draw.mesh.pose);}
    GrassSnapshot owned;require(owned.capture({common::mainFrame,1,87901+(masked?1u:0u),1},sources.data(),sources.size())==GrassCheck::Ready,
        "only pool Capture decisions become owned native main geometry");
    GrassRenderer renderer;TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=true;
    const auto begin=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.create(device,queue,config,owned,nullptr,masked?TexturedMeshMode::AlphaMask:TexturedMeshMode::OpaqueSimple)),"actual native SIMPLE/MASK pool producer");
    base::samplerSpans.emplace_back(begin,base::accepted::info->GetNumStoredMessages());const auto clear=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.record(owned,view)),"pool records original effective geometry, cutoff, UV and matrices");
    base::clearSpans.emplace_back(clear,base::accepted::info->GetNumStoredMessages());common::Produced result;
    require(SUCCEEDED(renderer.snapshot(result.snapshot)),"native pool snapshot owns its real deferred outputs");
    std::array<CloudReadback,4> colors;CloudReadback depth;common::observe(device,renderer,colors,depth);
    sources.clear();owned.clear();view={};require(SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"native pool retires after borrowed streams expire");
    result.pixels=common::read(colors,depth);return result;
}
struct Composition { Targets target;std::array<TerrainLitSceneComposer,3> composers;CloudReadback color,depth; };
static std::unique_ptr<Composition> compose(ID3D12Device* device,ID3D12GraphicsCommandList* list,
    const std::array<const common::Layer*,3>& layers)
{
    auto result=std::make_unique<Composition>();const firedodo_native::Config config{{side,side},{side,side}};
    require(SUCCEEDED(result->target.create(device,config)),"actual mixed main HDR16F/D32 scene targets");
    bool first=true;
    for(unsigned at=0;at<layers.size();++at) if(layers[at]) {
        auto& composer=result->composers[at];const auto begin=base::accepted::info->GetNumStoredMessages();
        require(SUCCEEDED(composer.create(device)),"unchanged common scene compositor");base::samplerSpans.emplace_back(begin,base::accepted::info->GetNumStoredMessages());
        const auto clear=base::accepted::info->GetNumStoredMessages();
        require(SUCCEEDED(composer.record(list,layers[at]->input,result->target.color.Get(),result->target.depth.Get(),side,side,first?common::sky.data():nullptr)),
            "three native producer layers preserve actual main depth order");
        first=false;
        base::clearSpans.emplace_back(clear,base::accepted::info->GetNumStoredMessages());
    }
    base::transition(list,result->target.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    base::transition(list,result->target.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(result->color.create(device,result->target.color.Get(),side,side))&&SUCCEEDED(result->color.record(list,result->target.color.Get()))&&
        SUCCEEDED(result->depth.create(device,result->target.depth.Get(),side,side))&&SUCCEEDED(result->depth.record(list,result->target.depth.Get())),"all final HDR/D32 readbacks are independent observations");
    return result;
}
static Ticket ticket(const NativeImpostorAtlasImage& image,bool depth)
{
    Ticket result;result.mainFrame=common::mainFrame;result.sourceFrame=image.sourceFrame();result.identity=image.identity();
    result.avatarCookie=86301;result.attachmentCookies={{86101,86102}};result.rootFaces={{1,1}};result.expectedFaces=2;
    result.mixedFamilies=true;result.preserveDepth=depth;result.rootAlphaMask={{false,true}};
    result.sourceDraws=image.simpleAttachmentDrawCount();result.sourceRootDraws={{1,1}};
    result.sourceAlphaMaskDrawMask=image.alphaMaskAttachmentDrawMask();result.sourceAlphaMaskCutoffs=image.alphaMaskAttachmentCutoffs();
    require(result.valid()&&result.sourceDraws==2&&result.sourceAlphaMaskDrawMask==2&&result.sourceAlphaMaskCutoffs[1]==.5f,
        "main ticket binds actual retired source identity, exact two root families and immutable cutoff slots");return result;
}
static json::object statsRecord(const ImpostorSimpleAttachmentMainStats& s)
{
    const auto pair=[](const auto& values){return json::array{values[0],values[1]};};
    return {{"examined",s.examined},{"excluded",s.excluded},{"unrelated",s.unrelated},{"expected",s.expected},
        {"excludedFaces",s.excludedFaces},{"expectedFaces",s.expectedFaces},{"missing",s.missing},{"unsupported",s.unsupported},
        {"expectedRoots",s.expectedRoots},{"excludedRoots",s.excludedRoots},{"expectedRootFaces",pair(s.expectedRootFaces)},
        {"excludedRootFaces",pair(s.excludedRootFaces)},{"excludedRootDraws",pair(s.excludedRootDraws)},
        {"familyBegins",pair(s.familyBegins)},{"familyEnds",pair(s.familyEnds)},{"familyCompletions",pair(s.familyCompletions)},
        {"familyOpen",pair(s.familyOpen)},{"familyExpectedDraws",pair(s.familyExpectedDraws)},
        {"familyExcludedDraws",pair(s.familyExcludedDraws)},{"familyExpectedFaces",pair(s.familyExpectedFaces)},
        {"familyExcludedFaces",pair(s.familyExcludedFaces)},{"complete",s.complete}};
}
static json::object run(raster::Files& files,base::Oracle& oracle,mask::StockPrograms& programs,impostor_post_test::PostOracle& eyes,
    material::GLMaterial& observer,ID3D12Device* device,ID3D12CommandQueue* queue,bool depth)
{
    auto authored=mask::authored(4,1);auto packet=mask::collect(authored);
    const auto sourceInputs=inputs::sourceInputs(files,packet);const auto attachments=drawInputs(files,authored.draws);
    base::GlTargets atlas(oracle,true);const auto glAtlas=mask::render(oracle,programs,eyes,atlas,authored,true);
    const auto sourceGL=mask::reference(observer,atlas,glAtlas);const auto produced=source::spatial::produce(device,queue,packet);
    const auto sourceNative=inputs::image(produced.pixels);const auto sourceComparison=material::compare(sourceGL,sourceNative);
    require(depth_only_test::passed(sourceComparison),"unchanged family4 source matches independent stock shader at original source bounds");
    mask::MaskGeometryOracle geometry(programs,atlas,authored.draws);
    auto billboard=base::billboard(produced.image);billboard.state.cullEnabled=false;
    if(depth) {billboard.depthCamera=source::camera(common::mainFrame);billboard.modelViewProjection=source::multiply(billboard.depthCamera.projection,billboard.depthCamera.view);}
    const auto selected=ticket(produced.image,depth);
    std::array<Range,2> owned{{impostor_simple_attachment_main_test::range(),impostor_simple_attachment_main_test::range(1)}};
    for(unsigned root=0;root<2;++root) {owned[root].attachmentCookie=selected.attachmentCookies[root];owned[root].bufferCookie=87201+root;}
    std::array<Range,2> unrelated{{impostor_simple_attachment_main_test::unrelated(),impostor_simple_attachment_main_test::unrelated()}};
    for(unsigned family=0;family<2;++family) {unrelated[family].drawCookie=87301+family;unrelated[family].bufferCookie=87401+family;}
    std::vector<Draw> world{positioned(authored.draws[0],.8f,-.6f,-1.1f),positioned(authored.draws[1],-.8f,-.6f,-1.1f)};
    std::vector<Draw> moved{positioned(authored.draws[0],.48f,.12f,-.8f),positioned(authored.draws[1],-.48f,.12f,-.8f)};
    const auto worldInputs=drawInputs(files,{world[0],world[1]},"world-");const auto movedInputs=drawInputs(files,{moved[0],moved[1]},"moved-");
    Capture transaction;require(transaction.arm(selected,owned.data(),owned.size())&&transaction.matchesRanges(selected,owned.data(),owned.size()),
        "one exact main transaction freezes the full two-family owned range set");
    base::GlTargets physicalSimple(oracle,false),physicalMask(oracle,false),reference(oracle,false);
    std::array<Image,2> physicalBefore{};std::array<std::vector<Draw>,2> captured;
    json::array phaseStats;
    for(unsigned family=0;family<2;++family) {
        auto& physical=family?physicalMask:physicalSimple;physical.bind();
        require(transaction.beginFamily(selected,family!=0),"real SIMPLE then MASK pool opens its exact subset");
        programs.draw(world[family],true);
        require(transaction.observe(selected,unrelated[family],true)==Route::Capture,"unrelated draw from each actual pool remains captured");captured[family].push_back(world[family]);
        programs.draw(moved[family],true);
        require(transaction.observe(selected,owned[family],true)==Route::Exclude,"actual GL root draw executes before its native capture is excluded");
        const auto progress=transaction.finishFamily(selected,family!=0);
        require(progress==(family?Progress::Complete:Progress::Pending)&&transaction.stats().complete==(family!=0),
            "first pool cannot claim complete union; second closes both root subsets once");
        phaseStats.push_back(statsRecord(transaction.stats()));physicalBefore[family]=physical.read();
    }
    require(validImpostorSimpleAttachmentMainCompletion(selected,transaction.stats())&&captured[0].size()==1&&captured[1].size()==1,
        "full union excludes both roots exactly once and preserves both unrelated pool draws");
    reference.bind();programs.draw(world[0],true);programs.draw(world[1],true);
    if(depth) {source::DepthOracle depthOracle(oracle,geometry.texture);depthOracle.draw(billboard,atlas,packet.depthCamera);}
    else oracle.terminalDraw(billboard,atlas);
    const auto expected=reference.read();
    const auto alphaTap=impostor_mixed_main_alpha_tap::observe(files,programs,device,queue,world[1]);
    auto cached=common::billboard(device,queue,base::frame({billboard}));
    auto simple=ordinary(device,queue,captured[0],false);auto masked=ordinary(device,queue,captured[1],true);
    const auto combined=common::materialWinner(common::materialWinner(simple.pixels,masked.pixels),cached.pixels);
    const auto routedComparison=mask::terminalMetrics(expected,combined);
    const bool routedPass=routedComparison.at("status").as_string()=="pass";
    if(!routedPass) {
        std::cerr<<"MIXED_MAIN routed mode="<<(depth?"depth":"planar")<<" comparison="<<json::serialize(routedComparison)<<'\n';
        unsigned printed=0;
        for(unsigned at=0;at<side*side&&printed<48;++at) {
            for(unsigned plane=0;plane<4&&printed<48;++plane)for(unsigned lane=0;lane<4&&printed<48;++lane) {
                const float wanted=expected.planes[plane][at][lane],actual=combined.planes[plane][at][lane];
                const float bound=plane==2?.00006f:plane==3?.002f:.0041f;
                if(!std::isfinite(wanted)||!std::isfinite(actual)||std::abs(wanted-actual)>=bound) {
                    std::cerr<<"MIXED_MAIN routed pixel="<<at<<" xy="<<at%side<<','<<at/side<<" plane="<<plane<<" lane="<<lane
                        <<" GL="<<wanted<<" native="<<actual<<" bound="<<bound<<" depthGL="<<expected.depth[at]
                        <<" depthNative="<<combined.depth[at]<<" layerDepths="<<simple.pixels.depth[at]<<','<<masked.pixels.depth[at]<<','<<cached.pixels.depth[at]<<'\n';++printed;
                }
            }
            if(printed<48&&(!std::isfinite(expected.depth[at])||!std::isfinite(combined.depth[at])||std::abs(expected.depth[at]-combined.depth[at])>=.00002f)) {
                std::cerr<<"MIXED_MAIN routed pixel="<<at<<" xy="<<at%side<<','<<at/side<<" plane=D32 GL="<<expected.depth[at]
                    <<" native="<<combined.depth[at]<<" bound=.00002 layerDepths="<<simple.pixels.depth[at]<<','<<masked.pixels.depth[at]<<','<<cached.pixels.depth[at]<<'\n';++printed;
            }
        }
    }
    const auto layerImages=json::object{{"cached",save(files,"native-cached",cached.pixels)},
        {"simple",save(files,"native-simple",simple.pixels)},{"mask",save(files,"native-mask",masked.pixels)}};
    auto duplicateSimple=ordinary(device,queue,{world[0],moved[0]},false);auto duplicateMask=ordinary(device,queue,{world[1],moved[1]},true);
    const auto duplicateImages=json::array{save(files,"duplicate-simple-pool",duplicateSimple.pixels),save(files,"duplicate-mask-pool",duplicateMask.pixels)};
    auto light=common::accepted::lighting(true);light.preExposure=1;
    firedodo_native_test::LegacyLightingFixture controls;controls.shadow=.7f;controls.ao=.8f;controls.radiance={{.8f,.6f,.4f}};
    CloudCommandContext commands;require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"one real main lighting/composition list");
    auto cachedLayer=common::layer(device,commands.list(),std::move(cached),light,controls);
    auto simpleLayer=common::layer(device,commands.list(),std::move(simple),light,controls);
    auto maskLayer=common::layer(device,commands.list(),std::move(masked),light,controls);
    auto duplicateSimpleLayer=common::layer(device,commands.list(),std::move(duplicateSimple),light,controls);
    auto duplicateMaskLayer=common::layer(device,commands.list(),std::move(duplicateMask),light,controls);
    std::array<std::unique_ptr<Composition>,5> finals;
    finals[0]=compose(device,commands.list(),{{simpleLayer.get(),maskLayer.get(),cachedLayer.get()}});
    finals[1]=compose(device,commands.list(),{{duplicateSimpleLayer.get(),maskLayer.get(),cachedLayer.get()}});
    finals[2]=compose(device,commands.list(),{{simpleLayer.get(),duplicateMaskLayer.get(),cachedLayer.get()}});
    finals[3]=compose(device,commands.list(),{{nullptr,maskLayer.get(),cachedLayer.get()}});
    finals[4]=compose(device,commands.list(),{{simpleLayer.get(),nullptr,cachedLayer.get()}});
    impostor_two_attachment_test::QueueGate gate(device,queue);
    require(SUCCEEDED(commands.submit())&&commands.ready()==E_PENDING,"all actual final resources stay held at the authoritative composition fence");
    packet={};billboard={};captured={};authored.draws.clear();authored.avatar.clear();world.clear();moved.clear();
    gate.release();require(SUCCEEDED(commands.wait(30000)),"main resources retire after borrowed source packets expire");
    common::Scene glScene;glScene.planes=expected.planes;glScene.depth=expected.depth;glScene.pbr=common::pbr(controls);
    const auto historyStart=base::accepted::info->GetNumStoredMessages();const auto history=common::accepted::history(device,queue,.345f,false,1,900);
    base::samplerSpans.emplace_back(historyStart,base::accepted::info->GetNumStoredMessages());base::clearSpans.emplace_back(historyStart,base::accepted::info->GetNumStoredMessages());
    auto parameters=common::accepted::parameters(glScene.pbr);parameters.frame=common::mainFrame;parameters.poisson=oracle.poisson;oracle.spatial=nullptr;
    const auto glLighting=oracle.terminal(glScene,light,history,parameters,controls);std::array<Image,5> finalImages{};Image expectedFinal,lightingGL;
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x) {
        const auto at=y*side+x;expectedFinal.depth[at]=expected.depth[at];
        lightingGL.planes[0][at]=glLighting.terminal.pixels[at];lightingGL.depth[at]=expected.depth[at];
        expectedFinal.planes[0][at]=expected.depth[at]<1?glLighting.terminal.pixels[at]:common::sky;
        // The terminal shader is an intermediate HDR RGB observation. The
        // opaque scene composer owns final alpha=1, as in the original main
        // cases. Retain the unmodified terminal RGBA separately below.
        expectedFinal.planes[0][at][3]=1;
        for(unsigned which=0;which<finals.size();++which)
            require(SUCCEEDED(finals[which]->color.copyRgbaPixel(x,y,finalImages[which].planes[0][at]))&&SUCCEEDED(finals[which]->depth.copyR32fPixel(x,y,finalImages[which].depth[at])),"every final HDR/D32 pixel is saved including controls");
    }
    json::array controlsSaved;std::array<std::uint64_t,4> colorChanges{},depthChanges{};bool parity=true;
    for(unsigned at=0;at<side*side;++at) {
        parity&=std::isfinite(finalImages[0].depth[at])&&std::abs(finalImages[0].depth[at]-expectedFinal.depth[at])<.00002f;
        for(unsigned lane=0;lane<3;++lane)parity&=std::isfinite(finalImages[0].planes[0][at][lane])&&
            std::abs(finalImages[0].planes[0][at][lane]-expectedFinal.planes[0][at][lane])<.002f+.001f*std::abs(expectedFinal.planes[0][at][lane]);
        for(unsigned which=0;which<4;++which) {bool changed=false;
            for(unsigned lane=0;lane<3;++lane)changed|=std::abs(finalImages[0].planes[0][at][lane]-finalImages[which+1].planes[0][at][lane])>=.002f+.001f*std::abs(expectedFinal.planes[0][at][lane]);
            colorChanges[which]+=changed;depthChanges[which]+=std::abs(finalImages[0].depth[at]-finalImages[which+1].depth[at])>=.00002f;
        }
    }
    for(unsigned which=0;which<4;++which) controlsSaved.push_back(json::object{{"name",std::array<const char*,4>{{"duplicate-simple-root","duplicate-mask-root","omit-simple-unrelated","omit-mask-unrelated"}}[which]},
        {"image",save(files,"control"+std::to_string(which),finalImages[which+1])},{"HDRDifferencePixels",colorChanges[which]},{"D32DifferencePixels",depthChanges[which]}});
    physicalSimple.bind(false);const auto simpleAfter=physicalSimple.read();physicalMask.bind(false);const auto maskAfter=physicalMask.read();atlas.bind(false);const auto atlasAfter=atlas.read();
    const bool unchanged=physicalBefore[0].planes==simpleAfter.planes&&physicalBefore[0].depth==simpleAfter.depth&&
        physicalBefore[1].planes==maskAfter.planes&&physicalBefore[1].depth==maskAfter.depth&&glAtlas.planes==atlasAfter.planes&&glAtlas.depth==atlasAfter.depth;
    const bool decisive=std::all_of(colorChanges.begin(),colorChanges.end(),[](auto value){return value>0;})&&depthChanges[0]&&depthChanges[1];
    return {{"schema","firedodo-impostor-mixed-main-case-v1"},{"technicalStatus",routedPass&&parity&&decisive&&unchanged?"pass":"fail"},{"preserveDepth",depth},
        {"sourceFactory","opaque-under-mask-mode1"},{"sourceInputs",sourceInputs},{"attachmentInputs",attachments},{"worldInputs",worldInputs},{"movedInputs",movedInputs},
        {"sourceGL",material::save(files,"source-gl",sourceGL)},{"sourceNative",material::save(files,"source-native",sourceNative)},
        {"sourceComparison",sourceComparison},{"sourceMaskBits",selected.sourceAlphaMaskDrawMask},{"sourceCutoffs",json::array{0,.5,0,0,0,0,0,0}},
        {"alphaTapDiagnostic",alphaTap},
        {"phaseStats",phaseStats},{"completeStats",statsRecord(transaction.stats())},{"routedComparison",routedComparison},
        {"mainGL",save(files,"main-gl",expected)},{"routedNativeWinners",save(files,"native-routed-winners",combined)},
        {"nativeLayers",layerImages},{"duplicatePoolLayers",duplicateImages},{"GLPhysicalBefore",json::array{save(files,"physical-simple-before",physicalBefore[0]),save(files,"physical-mask-before",physicalBefore[1])}},
        {"GLPhysicalAfter",json::array{save(files,"physical-simple-after",simpleAfter),save(files,"physical-mask-after",maskAfter)}},
        {"GLAtlasBefore",material::save(files,"source-gl-before",inputs::image(glAtlas))},
        {"GLAtlasAfter",material::save(files,"source-gl-after",inputs::image(atlasAfter))},
        {"lightingGLTerminal",save(files,"lighting-gl-terminal",lightingGL)},{"finalGLIncludesOpaqueSceneComposition",true},
        {"finalGL",save(files,"final-gl",expectedFinal)},{"finalNative",save(files,"final-native",finalImages[0])},{"controls",controlsSaved},
        {"borrowedInputsExpiredBeforeFinalRetirement",true},{"actualGLPoolDraws",json::array{2,2}},{"GLImageInputs",0},{"allOriginalPixelsCompared",side*side},
        {"finalHDRBound",".002+.001abs"},{"finalD32Bound",.00002f},{"fullSceneParityStatus","not-measured"},{"viewerMainAdapterClaim",false}};
}
static bool suite(const std::filesystem::path& output,base::Oracle& oracle,impostor_post_test::PostOracle& eyes,
    ID3D12Device* device,ID3D12CommandQueue* queue)
{
    raster::Files files(output);files.complete=true;json::object artifacts;std::set<std::filesystem::path> copied;
    std::function<void(std::filesystem::path)> retain;
    retain=[&](std::filesystem::path path) {
        path=std::filesystem::absolute(path).lexically_normal();if(!copied.insert(path).second)return;
        const auto relative=std::filesystem::relative(path,std::filesystem::current_path());
        require(relative.native().find(L"..")!=0,"mixed main source closure stays repository local");
        const auto bytes=vertex_replay::read(path,4u*1024u*1024u);
        artifacts[relative.generic_u8string()]=inputs::raw(files,"source-"+std::to_string(copied.size())+"-"+path.filename().u8string(),bytes.data(),bytes.size());
        std::istringstream text(std::string(bytes.begin(),bytes.end()));std::string line;
        while(std::getline(text,line)) {
            const auto at=line.find("#include");if(at==std::string::npos)continue;
            const auto first=line.find('"',at+8);if(first==std::string::npos)continue;const auto last=line.find('"',first+1);if(last==std::string::npos)continue;
            const auto local=path.parent_path()/std::filesystem::u8path(line.substr(first+1,last-first-1));if(std::filesystem::is_regular_file(local))retain(local);
        }
    };
    retain("indra/newview/tests/firedodo_native_impostor_simple_attachment_main_test.cpp");
    retain("scripts/verify_native_impostor_mixed_main.py");
    json::array shaderArchive;std::vector<std::uint8_t> shaderBytes;
    std::vector<std::filesystem::path> shaderPaths;
    for(const auto& item:std::filesystem::recursive_directory_iterator("indra/newview/app_settings/shaders"))
        if(item.is_regular_file()&&item.path().extension()==L".glsl")shaderPaths.push_back(item.path());
    std::sort(shaderPaths.begin(),shaderPaths.end());
    for(const auto& path:shaderPaths) {
        const auto bytes=vertex_replay::read(path,1024u*1024u);const auto offset=shaderBytes.size();shaderBytes.insert(shaderBytes.end(),bytes.begin(),bytes.end());
        shaderArchive.push_back(json::object{{"path",std::filesystem::relative(path,std::filesystem::current_path()).generic_u8string()},
            {"offset",offset},{"bytes",bytes.size()},{"sha256",material::sha256(bytes)}});
    }
    const auto shaderProof=inputs::raw(files,"stock-shaders.bin",shaderBytes.data(),shaderBytes.size());
    mask::StockPrograms programs(oracle);material::GLMaterial observer(oracle);json::array cases;unsigned failures=0;
    for(bool depth:{false,true}) {
        const std::string name=depth?"mixed-depth":"mixed-planar";raster::Files caseFiles(output/name);caseFiles.complete=true;
        const auto report=run(caseFiles,oracle,programs,eyes,observer,device,queue,depth);
        failures+=report.at("technicalStatus").as_string()!="pass";const auto text=json::serialize(report);caseFiles.write("report.json",text.data(),text.size());
        cases.push_back(json::object{{"name",name},{"report",material::proof(name+"/report.json",vertex_replay::read(output/name/"report.json",2u*1024u*1024u))}});
        std::cout<<"MEASURE mixed main "<<name<<" "<<report.at("technicalStatus").as_string()<<'\n';
    }
    json::object report{{"schema","firedodo-impostor-mixed-main-gpu-v1"},{"technicalStatus",failures?"fail":"pass"},{"caseCount",2},
        {"cases",cases},{"sourceArtifacts",artifacts},{"shaderArchive",shaderArchive},{"shaderBytes",shaderProof},
        {"originalMainCasesRetained",2},{"originalMaskFixturesChanged",false},{"sourceFactoryReused","opaque-under-mask-mode1"},
        {"numericalFailures",failures},{"renderedImageInputs",0},{"GLImageImports",0},{"allOriginalPixelsCompared",true},
        {"croppedPixels",0},{"excludedPixels",0},{"originalTolerancesRetained",true},{"fullSceneParityStatus","not-measured"},{"viewerMainAdapterClaim",false}};
    const auto text=json::serialize(report);files.write("report.json",text.data(),text.size());
    return !failures;
}
}
