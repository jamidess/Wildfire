// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Included after the existing main exclusion GPU fixture. Two independently
// authored root surfaces are collected through the accepted empty-post source
// path. This is an isolated native/GL comparison, not viewer-adapter evidence.
namespace impostor_two_attachment_main_test
{
namespace common=impostor_simple_attachment_main_gpu_test;
namespace two=impostor_two_attachment_test;
namespace source=impostor_simple_attachment_test;
namespace base=impostor_test;
namespace portable=impostor_simple_attachment_main_test;
using Image=base::Image;
using Pixel=base::Pixel;
using Face=source::Face;
constexpr unsigned side=base::side;
static unsigned sourcePairs=0,materialPairs=0,finalPixels=0,held=0,unchangedGlPixels=0;
static unsigned excluded=0,excludedRoots=0,unrelated=0,missingWorldHdrPixels=0;
static std::array<unsigned,2> duplicateHdrPixels{},duplicateDepthPixels{};

static portable::Ticket ticket(const NativeImpostorAtlasImage& image)
{
    portable::Ticket result; result.mainFrame=common::mainFrame; result.sourceFrame=image.sourceFrame();
    result.identity=image.identity(); result.avatarCookie=two::avatarCookie;
    result.attachmentCookies=two::rootCookies; result.rootFaces={{1,1}}; result.expectedFaces=2;
    require(result.valid()&&result.rootCount()==2,"retired source ticket binds both exact borrowed roots and individual one-face censuses");
    return result;
}

static void run(base::Oracle& oracle,source::SimpleOracle& simple,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto authored=two::authored(); ImpostorGenerationSource packet;
    require(two::collect(authored,two::rootCookies,packet)&&packet.census.simpleAttachmentDraws==2&&!packet.hasAvatarPost,
        "two-root self main regression consumes actual collector output with both source post passes explicitly empty");
    base::GlTargets atlas(oracle,true); const auto glAtlas=two::stockGenerate(oracle,simple,atlas,authored);
    const auto produced=source::spatial::produce(device,queue,packet);
    base::compareAtlas(produced.pixels,glAtlas,"two-root main exclusion independent source material/D24"); ++sourcePairs;
    require(produced.image.geometry()!=nullptr,"depth-enabled two-root source retains its native attachment provenance plane");
    source::SourceGeometry geometry(oracle,atlas,authored);
    base::compareAtlas(atlas.read(),glAtlas,"independent two-root GL geometry provenance leaves source material/D24 unchanged");
    source::DepthOracle depthOracle(oracle,geometry.texture);
    auto draw=base::billboard(produced.image); draw.depthCamera=source::camera(common::mainFrame); draw.state.cullEnabled=false;
    draw.modelViewProjection=source::multiply(draw.depthCamera.projection,draw.depthCamera.view);

    const auto selected=ticket(produced.image); std::array<portable::Range,2> ranges{{portable::range(),portable::range(1)}};
    for(unsigned root=0;root<2;++root) ranges[root].attachmentCookie=two::rootCookies[root];
    const auto worldRange=portable::unrelated(); portable::Capture policy;
    require(policy.arm(selected,ranges.data(),ranges.size()),"two exact root intervals arm the existing main exclusion policy together");
    const auto world=common::worldFace();
    std::array<Face,2> moved{{common::movedAttachment(authored.faces[0]),authored.faces[1]}};
    moved[1].pose.modelView[3]=-.6f; moved[1].pose.modelView[7]=-.15f; moved[1].pose.modelView[11]=-.85f;
    moved[1].pose.modelViewProjection=source::multiply(source::projection(),moved[1].pose.modelView);

    base::GlTargets reference(oracle,false),physicalGl(oracle,false);
    reference.bind(); simple.draw(world); const auto worldRoute=policy.observe(selected,worldRange,true);
    require(worldRoute==portable::Route::Capture,"unrelated actual ordinary GL draw remains captured beside both owned roots"); ++unrelated;
    depthOracle.draw(draw,atlas,packet.depthCamera); const auto expected=reference.read();
    // Both actual GL root draws execute. Their changed poses deliberately live
    // in a separate observation surface, leaving the intended independent
    // cached-source/world reference untouched by the duplicate controls.
    physicalGl.bind(); std::array<portable::Route,2> routes{};
    for(unsigned root:{1u,0u}) {
        simple.draw(moved[root]); routes[root]=policy.observe(selected,ranges[root],true);
        require(routes[root]==portable::Route::Exclude,"each actually executed root GL draw is excluded once from native ordinary capture");
    }
    const auto physicalBefore=physicalGl.read();
    require(policy.finish(selected)&&validImpostorSimpleAttachmentMainCompletion(selected,policy.stats())&&
        policy.stats().complete&&policy.stats().expectedRoots==2&&policy.stats().excludedRoots==2&&
        policy.stats().excluded==2&&policy.stats().unrelated==1&&policy.stats().excludedFaces==2&&
        policy.stats().excludedRootFaces==std::array<std::size_t,2>{{1,1}}&&
        policy.stats().excludedRootDraws==std::array<std::size_t,2>{{1,1}}&&
        !policy.stats().missing&&!policy.stats().unsupported,
        "two-root closure proves every approved root and face while preserving the unrelated main draw");
    excluded+=static_cast<unsigned>(policy.stats().excluded); excludedRoots+=static_cast<unsigned>(policy.stats().excludedRoots);
    std::vector<Face> captured; if(worldRoute==portable::Route::Capture) captured.push_back(world);
    for(unsigned root=0;root<2;++root) if(routes[root]==portable::Route::Capture) captured.push_back(moved[root]);
    require(captured.size()==1,"neither retained root can leak into ordinary native main geometry");

    auto cached=common::billboard(device,queue,base::frame({draw})); auto ordinary=common::ordinary(device,queue,captured);
    auto duplicateA=common::ordinary(device,queue,{world,moved[0]}); auto duplicateB=common::ordinary(device,queue,{world,moved[1]});
    source::failureTrace={}; source::compare(common::materialWinner(ordinary.pixels,cached.pixels),expected,
        "two-root routed ordinary/world and depth impostor match every independent GL material/depth component"); ++materialPairs;
    auto light=common::accepted::lighting(true); light.preExposure=1;
    firedodo_native_test::LegacyLightingFixture controls; controls.shadow=.7f; controls.ao=.8f; controls.radiance={{.8f,.6f,.4f}};
    CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"two-root final layers use one real common lighting/composition command list");
    auto cacheLayer=common::layer(device,commands.list(),std::move(cached),light,controls);
    auto worldLayer=common::layer(device,commands.list(),std::move(ordinary),light,controls);
    std::array<std::unique_ptr<common::Layer>,2> duplicateLayers;
    duplicateLayers[0]=common::layer(device,commands.list(),std::move(duplicateA),light,controls);
    duplicateLayers[1]=common::layer(device,commands.list(),std::move(duplicateB),light,controls);
    auto correct=common::compose(device,commands.list(),worldLayer.get(),*cacheLayer);
    std::array<std::unique_ptr<common::Composition>,2> duplicated;
    for(unsigned root=0;root<2;++root) duplicated[root]=common::compose(device,commands.list(),duplicateLayers[root].get(),*cacheLayer);
    auto omittedWorld=common::compose(device,commands.list(),nullptr,*cacheLayer);
    two::QueueGate gate(device,queue);
    require(SUCCEEDED(commands.submit())&&commands.ready()==E_PENDING,"two-root final HDR/D32 composition remains held on its actual consumer fence");
    captured.clear(); packet={}; authored.faces.clear(); authored.body.clear(); draw={};
    gate.release(); require(SUCCEEDED(commands.wait(30000)),"actual retained two-root final layers retire after authoring and caller packets expire"); ++held;

    common::Scene glScene; glScene.planes=expected.planes; glScene.depth=expected.depth; glScene.pbr=common::pbr(controls);
    const auto historyStart=base::accepted::info->GetNumStoredMessages();
    const auto history=common::accepted::history(device,queue,.345f,false,1,900);
    base::samplerSpans.emplace_back(historyStart,base::accepted::info->GetNumStoredMessages());
    base::clearSpans.emplace_back(historyStart,base::accepted::info->GetNumStoredMessages());
    auto parameters=common::accepted::parameters(glScene.pbr); parameters.frame=common::mainFrame;
    parameters.poisson=oracle.poisson; oracle.spatial=nullptr;
    const auto glLighting=oracle.terminal(glScene,light,history,parameters,controls);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const auto at=y*side+x; Pixel actual{},missing{}; float actualDepth=0,missingDepth=0;
        require(SUCCEEDED(correct->color.copyRgbaPixel(x,y,actual))&&SUCCEEDED(correct->depth.copyR32fPixel(x,y,actualDepth))&&
            SUCCEEDED(omittedWorld->color.copyRgbaPixel(x,y,missing))&&SUCCEEDED(omittedWorld->depth.copyR32fPixel(x,y,missingDepth)),
            "retired correct and omitted-world two-root final pixels are independently observable");
        require(std::isfinite(actualDepth)&&std::fabs(actualDepth-expected.depth[at])<.00002f,
            "two-root exclusion preserves original independent GL main D32 bound");
        bool missingHdr=false;
        for(unsigned channel=0;channel<3;++channel) {
            const float wanted=expected.depth[at]<1?glLighting.terminal.pixels[at][channel]:common::sky[channel];
            const float bound=.002f+.001f*std::fabs(wanted);
            if(!std::isfinite(actual[channel])||std::fabs(actual[channel]-wanted)>=bound)
                std::cerr<<"two-root exclusion HDR pixel="<<at<<" channel="<<channel<<" native="<<actual[channel]<<" GL="<<wanted<<" bound="<<bound<<std::endl;
            require(std::isfinite(actual[channel])&&std::fabs(actual[channel]-wanted)<bound,
                "two-root final native composition matches independent GL lighting at original HDR bound");
            missingHdr|=std::fabs(actual[channel]-missing[channel])>=bound;
        }
        require(actual[3]==1&&missing[3]==1,"correct and omitted-world final scene alpha remains opaque");
        missingWorldHdrPixels+=missingHdr;
        for(unsigned root=0;root<2;++root) {
            Pixel wrong{}; float wrongDepth=0;
            require(SUCCEEDED(duplicated[root]->color.copyRgbaPixel(x,y,wrong))&&
                SUCCEEDED(duplicated[root]->depth.copyR32fPixel(x,y,wrongDepth)),"each root duplicate has its own actual final HDR/D32 observation");
            bool hdr=false;
            for(unsigned channel=0;channel<3;++channel) {
                const float wanted=expected.depth[at]<1?glLighting.terminal.pixels[at][channel]:common::sky[channel];
                hdr|=std::fabs(actual[channel]-wrong[channel])>=.002f+.001f*std::fabs(wanted);
            }
            require(wrong[3]==1,"each duplicate control retains original opaque final scene alpha");
            duplicateHdrPixels[root]+=hdr; duplicateDepthPixels[root]+=std::fabs(actualDepth-wrongDepth)>=.00002f;
        }
        ++finalPixels;
    }
    require(duplicateHdrPixels[0]&&duplicateHdrPixels[1]&&duplicateDepthPixels[0]&&duplicateDepthPixels[1]&&missingWorldHdrPixels,
        "duplicating either root independently changes final HDR and D32, while omitting unrelated world geometry changes final HDR");
    physicalGl.bind(false); const auto physicalAfter=physicalGl.read(); atlas.bind(false); const auto atlasAfter=atlas.read();
    require(physicalBefore.planes==physicalAfter.planes&&physicalBefore.depth==physicalAfter.depth&&
        glAtlas.planes==atlasAfter.planes&&glAtlas.depth==atlasAfter.depth,
        "two-root native exclusion leaves both actually executed GL root draws and independent source atlas pixels untouched");
    unchangedGlPixels+=2*side*side;
    std::cout<<"[PASS] TWO_SIMPLE_ROOTS_MAIN sourcePairs="<<sourcePairs<<" materialPairs="<<materialPairs<<" finalHDRPixels="<<finalPixels
        <<" excludedDraws="<<excluded<<" excludedRoots="<<excludedRoots<<" excludedFaces=2 unrelated="<<unrelated
        <<" duplicateHDR="<<duplicateHdrPixels[0]<<","<<duplicateHdrPixels[1]<<" duplicateD32="<<duplicateDepthPixels[0]<<","<<duplicateDepthPixels[1]
        <<" missingWorldHDR="<<missingWorldHdrPixels<<" unchangedGL="<<unchangedGlPixels<<" held="<<held
        <<" sourceCollector=1 emptyPosts=1 preserveDepth=1 viewerMainAdapterClaim=0 sixFaceCubeRasterClaim=0"
        <<" originalMaterialBounds=.0041/.00006 originalD24Steps=2 originalD32Bound=.00002 originalHDRBound=.002+.001abs GLAtlasUploadsToNative=0 imageFiltering=0\n";
}
}
