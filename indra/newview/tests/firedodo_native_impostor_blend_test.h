// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Included by the isolated impostor executable after its independent GL atlas
// oracle is defined. No viewer launch or GL-rendered atlas upload is involved.
namespace impostor_blend_test
{
namespace base=impostor_test;
using Fixture=base::Fixture;
using Pixel=base::Pixel;
static unsigned pairs=0,orderingControls=0,disabledControls=0,factorControls=0,maskControls=0,roundingControls=0,cachedWControls=0;
static unsigned maskedHairPixels=0,maskedHairRejects=0,oldHairBlackPixels=0,oldHairNormalControls=0;

static Fixture translucent(const Pixel& color,const std::array<float,3>& normal,float depth=.4f)
{
    auto result=base::flatBody(depth);
    result.image=frozen_pbr::texture(1901,{color});
    for(auto& vertex:result.vertices) vertex.normal=normal;
    result.state.scope=AvatarDrawScope::ImpostorGeneration;
    result.state.transparentBody=true; result.state.blendEnabled=true;
    for(auto& blend:result.state.blends)
    {
        blend.enabled=true;
        blend.sourceRgb=blend.sourceAlpha=0x0302;
        blend.destinationRgb=blend.destinationAlpha=0x0303;
    }
    return result;
}
static Fixture opaque()
{
    auto result=base::flatBody(.8f);
    result.image=frozen_pbr::texture(1900,{{.29f,.41f,.53f,1}});
    for(auto& vertex:result.vertices) vertex.normal={{0,0,1}};
    return result;
}
static std::vector<Fixture> sequence()
{
    // Physical renderTransparent order is skirt, lashes, hair. Eyelashes are
    // classified by this branch, regardless of their joint transparency flag.
    return {opaque(),translucent({{.77f,.13f,.39f,1}},{{.7f,-.2f,.4f}}),
        translucent({{.19f,.83f,.27f,1}},{{-.6f,.4f,1}}),
        translucent({{.51f,.37f,.91f,1}},{{.25f,.75f,.55f}})};
}
static unsigned differences(const base::Image& first,const base::Image& second)
{
    unsigned changed=0;
    for(unsigned pixel=0;pixel<base::side*base::side;++pixel)
    {
        for(unsigned plane=0;plane<3;++plane) for(unsigned lane=0;lane<4;++lane)
            changed+=std::fabs(first.planes[plane][pixel][lane]-second.planes[plane][pixel][lane])>=(plane<2?.0041f:.00006f);
        changed+=std::fabs(first.depth[pixel]-second.depth[pixel])>2.f/16777215.f;
    }
    return changed;
}
static void cpu()
{
    const auto fixtures=sequence(); const auto good=base::source(fixtures);
    base::check(good.valid()&&good.census.opaqueBodyDraws==1&&good.census.transparentBodyDraws==3,
        "deferred skirt/lash/hair branch owns scalar45 inputs and exact executed translucent census");
    for(unsigned mode=0;mode<9;++mode)
    {
        auto invalid=fixtures[1];
        if(mode==0) invalid.state.scope=AvatarDrawScope::MainOpaque;
        else if(mode==1) invalid.state.blendEnabled=false;
        else if(mode==2) invalid.state.blends[1].sourceRgb=0xf00d;
        else if(mode==3) invalid.state.blends[2].equationAlpha=0xf00d;
        else if(mode==4) invalid.state.blendConstant[0]=std::numeric_limits<float>::quiet_NaN();
        else if(mode==5) invalid.state.blendConstant[1]=1.01f;
        else if(mode==6) invalid.state.colorWriteMasks[0]=16;
        else if(mode==7) {
            invalid.state.blendConstant={{.1f,.2f,.3f,.4f}};
            invalid.state.blends[0].sourceRgb=0x8001; invalid.state.blends[2].sourceRgb=0x8003;
        }
        else { invalid.state.blendEnabled=true; for(auto& blend:invalid.state.blends) blend.enabled=false; }
        AvatarSnapshot rejected; const auto draw=invalid.draw();
        base::check(!invalid.state.valid()&&rejected.capture({801,1,99120,1},&draw,1)==GrassCheck::InvalidData&&!rejected.ready(),
            "unsupported scope/aggregate/factor/equation/constant/mask refuses atomically before producer allocation");
        const auto corrected=fixtures[1].draw(); base::check(rejected.capture({801,1,99120,1},&corrected,1)==GrassCheck::Ready,
            "corrected translucent source snapshot retries after rejected indexed state");
    }
    for(unsigned mode=0;mode<4;++mode) {
        auto rejected=good;
        if(mode==0) ++rejected.census.transparentBodyDraws;
        else if(mode==1) ++rejected.census.transparentDraws;
        else if(mode==2) ++rejected.census.attachmentDraws;
        else rejected.census.complete=false;
        base::check(!rejected.valid()&&good.valid(),"deferred blend support cannot certify missing census, eye alpha, attachments or incomplete generation");
    }
    base::check(!base::source({fixtures[1]}).valid(),"a blended subset cannot certify the missing opaque avatar body");
    base::check(!base::source({fixtures[0],fixtures[1],fixtures[0]}).valid(),"opaque body after translucent source stage refuses reordered generation");
    auto mislabeled=fixtures[1]; mislabeled.state.transparentBody=false;
    base::check(!base::source({fixtures[0],mislabeled}).valid(),"active deferred body blending cannot be mislabeled as an opaque census draw");
    auto unblended=fixtures[1]; unblended.state.blendEnabled=false; for(auto& blend:unblended.state.blends) blend.enabled=false;
    const auto maskedSource=base::source({fixtures[0],unblended});
    base::check(unblended.state.valid()&&maskedSource.valid()&&maskedSource.census.opaqueBodyDraws==1&&
        maskedSource.census.transparentBodyDraws==1&&maskedSource.avatar.states()[1].transparentBody&&
        !maskedSource.avatar.states()[1].blendEnabled,
        "alpha-tested transparent mesh branch retains its census marker with effective MRT blending disabled");
    auto maskedMain=unblended; maskedMain.state.scope=AvatarDrawScope::MainOpaque;
    base::check(!maskedMain.state.valid(),"masked transparent-body admission is confined to explicit impostor generation");
    base::check(!base::source({unblended}).valid()&&!base::source({fixtures[0],unblended,fixtures[0]}).valid(),
        "masked transparent branch cannot certify missing opaque body or an opaque draw reordered after hair");
    auto invalidRigid=Fixture(false,false); invalidRigid.state=fixtures[1].state;
    const auto rigidDraw=invalidRigid.draw(); AvatarSnapshot rigidRejected;
    base::check(rigidRejected.capture({801,1,99120,1},&rigidDraw,1)==GrassCheck::InvalidData&&!rigidRejected.ready(),
        "rigid data cannot carry a transparent-body tag even through the shared snapshot producer contract");
    auto eye=Fixture(false,false); eye.state=fixtures[1].state; eye.state.transparentBody=false;
    base::check(!base::source({eye,fixtures[0]}).valid(),"blended rigid eyes remain outside deferred body generation prerequisite");
    auto constant=fixtures[1]; constant.state.blendConstant={{.23f,.23f,.23f,.23f}};
    constant.state.blends[0].sourceRgb=0x8001; constant.state.blends[2].sourceRgb=0x8003;
    base::check(constant.state.valid(),"equal RGBA blend constants admit a representable mixed color/alpha selector");
    std::cout<<"[PASS] Deferred avatar blend CPU devices=0 GLContexts=0 liveCaptureClaim=0 eyeAlphaClaim=0 attachmentClaim=0"<<std::endl;
}
static base::Image compare(base::Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* queue,
    const std::vector<Fixture>& fixtures,const char* label)
{
    const auto input=base::source(fixtures); require(input.valid(),"positive deferred blend fixture has complete supported scope and census");
    base::GlTargets sourceAtlas(oracle,true); const auto expected=oracle.generate(sourceAtlas,fixtures);
    base::compareAtlas(base::produce(device,queue,input).pixels,expected,label); ++pairs; return expected;
}
static void admission(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const auto input=base::source(sequence()); TerrainPipelineConfig atlas; atlas.layout=CloudTargetLayout::ViewerHDR;
    const auto create=[&](AvatarRenderer& owner,const TerrainPipelineConfig& config,const AvatarSnapshot& packet,DXGI_FORMAT depth) {
        const auto first=base::accepted::info->GetNumStoredMessages(); const auto hr=owner.create(device,queue,config,packet,nullptr,depth);
        base::samplerSpans.emplace_back(first,base::accepted::info->GetNumStoredMessages()); return hr;
    };
    const auto record=[&](AvatarRenderer& owner,const AvatarSnapshot& packet,const AvatarFrameView& view) {
        const auto first=base::accepted::info->GetNumStoredMessages(); const auto hr=owner.record(packet,view);
        base::clearSpans.emplace_back(first,base::accepted::info->GetNumStoredMessages()); return hr;
    };
    AvatarRenderer invalidDepth; const auto clean=base::accepted::info->GetNumStoredMessages();
    require(invalidDepth.create(device,queue,atlas,input.avatar)==E_INVALIDARG&&invalidDepth.resourceBuilds()==0&&
        base::accepted::info->GetNumStoredMessages()==clean,"impostor indexed state refuses a D32 producer before allocation or recording");
    auto unsupportedEmissive=atlas; unsupportedEmissive.emissive=true;
    require(invalidDepth.create(device,queue,unsupportedEmissive,input.avatar,nullptr,DXGI_FORMAT_D24_UNORM_S8_UINT)==E_INVALIDARG&&
        invalidDepth.resourceBuilds()==0&&invalidDepth.targetGenerations()==0&&!invalidDepth.readbackCommands()&&
        base::accepted::info->GetNumStoredMessages()==clean,
        "optional source RGB16F emissive implicit alpha1 rejects native RGBA16F alpha0 before GPU allocation or recording");
    require(SUCCEEDED(create(invalidDepth,atlas,input.avatar,DXGI_FORMAT_D24_UNORM_S8_UINT)),"same rejected D32 owner retries with canonical RGBA8/normal16/D24 atlas");
    auto malformed=input.view; malformed.matrices.pop_back(); const auto before=base::accepted::info->GetNumStoredMessages();
    require(invalidDepth.record(input.avatar,malformed)==E_INVALIDARG&&!invalidDepth.readbackCommands()&&invalidDepth.targetGenerations()==0&&
        invalidDepth.resourceBuilds()==1&&base::accepted::info->GetNumStoredMessages()==before,"failed blended record does not allocate targets or mutate owned producer generation");
    require(SUCCEEDED(record(invalidDepth,input.avatar,input.view))&&SUCCEEDED(invalidDepth.submit())&&SUCCEEDED(invalidDepth.wait(30000)),
        "corrected blended view retries and retires after failed record admission");
    AvatarRenderer invalidFormat; auto floating=atlas; floating.layout=CloudTargetLayout::FloatDiagnostic;
    const auto formatClean=base::accepted::info->GetNumStoredMessages();
    require(invalidFormat.create(device,queue,floating,input.avatar,nullptr,DXGI_FORMAT_D24_UNORM_S8_UINT)==E_INVALIDARG&&
        invalidFormat.resourceBuilds()==0&&base::accepted::info->GetNumStoredMessages()==formatClean,"floating-target D24 generation refuses deferred blend without per-draw source quantization");
    require(SUCCEEDED(create(invalidFormat,atlas,input.avatar,DXGI_FORMAT_D24_UNORM_S8_UINT))&&SUCCEEDED(record(invalidFormat,input.avatar,input.view))&&
        SUCCEEDED(invalidFormat.submit())&&SUCCEEDED(invalidFormat.wait(30000)),"corrected atlas formats retry after failed float generation admission");
    const auto main=base::inherited::snapshot({opaque()}); const auto mainView=base::inherited::view({opaque()}); AvatarRenderer mainOwner;
    require(SUCCEEDED(create(mainOwner,atlas,main,DXGI_FORMAT_D32_FLOAT)),"ordinary opaque D32 producer remains available");
    const auto mainClean=base::accepted::info->GetNumStoredMessages();
    require(mainOwner.record(input.avatar,input.view)==E_INVALIDARG&&mainOwner.resourceBuilds()==1&&mainOwner.targetGenerations()==0&&
        base::accepted::info->GetNumStoredMessages()==mainClean,"existing ordinary producer rejects explicit impostor packet before resource replacement");
    require(SUCCEEDED(record(mainOwner,main,mainView))&&SUCCEEDED(mainOwner.submit())&&SUCCEEDED(mainOwner.wait(30000)),
        "ordinary D32 source can still record after incompatible impostor source refusal");
}
static void maskedHair(base::Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    // Keep most of the hair outside the opaque head. The old source-alpha
    // factors previously went unnoticed when every transparent fixture drew
    // over an already colored opaque quad: avatarF writes diffuse alpha zero.
    auto head=opaque(); head.image=frozen_pbr::texture(1911,{{.68f,.39f,.24f,1}});
    for(auto& vertex:head.vertices) {
        vertex.position[0]*=.25f; vertex.position[1]=vertex.position[1]*.375f-.375f;
    }
    const Pixel brown{{.43f,.19f,.067f,1}}; const std::array<float,3> hairNormal{{.31f,.47f,.83f}};
    auto hair=translucent(brown,hairNormal);
    hair.state.blendEnabled=false; for(auto& blend:hair.state.blends) blend.enabled=false;
    hair.image=frozen_pbr::texture(1912,{{brown[0],brown[1],brown[2],0},
        {brown[0],brown[1],brown[2],.1f},{brown[0],brown[1],brown[2],.2f},
        {brown[0],brown[1],brown[2],.45f},{brown[0],brown[1],brown[2],1}},5,1);
    for(auto& vertex:hair.vertices) vertex.position[1]=vertex.position[1]*.5f+.5f;
    const std::vector<Fixture> fixtures{head,hair};
    const auto input=base::source(fixtures); require(input.valid(),"masked hair has exact opaque/transparent physical source census");
    require(hair.image.filter==SkyTextureFilter::Point&&hair.state.minimumAlpha==.2f,
        "authored hair point texels expose alpha cutoff equality without filtered alpha repair");
    base::GlTargets atlas(oracle,true); const auto expected=oracle.generate(atlas,fixtures);
    const auto native=base::produce(device,queue,input);
    base::compareAtlas(native.pixels,expected,"masked transparent hair outside opaque head preserves authored RGB and normal"); ++pairs;
    const float length=std::sqrt(hairNormal[0]*hairNormal[0]+hairNormal[1]*hairNormal[1]+hairNormal[2]*hairNormal[2]);
    const float divisor=std::sqrt(8.f*hairNormal[2]/length+8.f);
    const Pixel encoded{{hairNormal[0]/length/divisor+.5f,hairNormal[1]/length/divisor+.5f,0,.34f}};
    std::array<unsigned,5> texelPixels{};
    for(unsigned y=0;y<base::side/2;++y) for(unsigned x=0;x<base::side;++x) {
        const unsigned at=y*base::side+x,texel=((2*x+1)*5)/(2*base::side); ++texelPixels[texel];
        const bool covered=texel>=2;
        require(expected.planes[0][at][3]==(covered?1.f:0.f)&&native.pixels.planes[0][at][3]==(covered?1.f:0.f),
            "mask stamp uses actually written depth: alpha0/.1 discard and .2/.45/1 cover outside the head");
        require(std::fabs(expected.depth[at]-(covered?.4f:1.f))<=2.f/16777215.f,
            "discarded hair texels do not write D24, while cutoff equality retains hair source depth");
        if(covered) {
            ++maskedHairPixels;
            for(unsigned lane=0;lane<3;++lane) {
                const float color=std::round(brown[lane]*255.f)/255.f;
                require(std::fabs(expected.planes[0][at][lane]-color)<.0041f&&
                    std::fabs(native.pixels.planes[0][at][lane]-color)<.0041f,
                    "masked hair diffuse RGB remains authored nonwhite brown after zero-alpha shader output and final mask stamp");
            }
            for(unsigned lane=0;lane<4;++lane) {
                const float normal=std::round(encoded[lane]*65535.f)/65535.f;
                require(std::fabs(expected.planes[2][at][lane]-normal)<.00006f&&
                    std::fabs(native.pixels.planes[2][at][lane]-normal)<.00006f,
                    "masked hair retains the unblended encoded authored normal and atmosphere flag");
            }
        } else {
            ++maskedHairRejects;
            require(expected.planes[0][at]==Pixel{}&&expected.planes[2][at]==Pixel{}&&
                native.pixels.planes[0][at]==Pixel{}&&native.pixels.planes[2][at]==Pixel{},
                "discarded hair alpha texels leave every observed source material channel clear");
        }
    }
    require(maskedHairPixels>0&&maskedHairRejects>0&&
        std::all_of(texelPixels.begin(),texelPixels.end(),[](unsigned count){return count>0;}),
        "independent masked-hair raster observes every authored alpha texel including exact cutoff equality");
    const auto quad=base::billboard(native.image); base::GlTargets terminal(oracle,false);
    terminal.bind(); oracle.terminalDraw(quad,atlas); const auto terminalExpected=terminal.read();
    const auto terminalNative=base::consume(device,queue,base::frame({quad}));
    base::compareTerminal(terminalNative,terminalExpected,"masked hair native cache and stamped alpha survive actual billboard sampling");
    auto old=fixtures; old[1].state.blendEnabled=true;
    for(auto& blend:old[1].state.blends) {
        blend.enabled=true; blend.sourceRgb=blend.sourceAlpha=0x0302;
        blend.destinationRgb=blend.destinationAlpha=0x0303;
    }
    base::GlTargets oldAtlas(oracle,true); const auto oldExpected=oracle.generate(oldAtlas,old);
    const auto oldNative=base::produce(device,queue,base::source(old));
    base::compareAtlas(oldNative.pixels,oldExpected,"previously observed SRC_ALPHA hair factors remain represented as a negative control"); ++pairs;
    terminal.bind(); oracle.terminalDraw(base::billboard(oldNative.image),oldAtlas); const auto oldTerminal=terminal.read();
    base::compareTerminal(base::consume(device,queue,base::frame({base::billboard(oldNative.image)})),oldTerminal,
        "old source-alpha black hair is detected through final native cache billboard");
    for(unsigned y=0;y<base::side/2;++y) for(unsigned x=0;x<base::side;++x) {
        const unsigned at=y*base::side+x;
        require(oldExpected.depth[at]==expected.depth[at]&&oldExpected.planes[0][at][3]==expected.planes[0][at][3]&&
            oldTerminal.depth[at]==terminalExpected.depth[at],
            "incorrect hair blending changes material while retaining source depth, binary cache coverage and final billboard geometry");
        if(expected.planes[0][at][3]==1) {
            require(oldExpected.planes[0][at][0]==0&&oldExpected.planes[0][at][1]==0&&oldExpected.planes[0][at][2]==0&&
                oldTerminal.planes[0][at][0]==0&&oldTerminal.planes[0][at][1]==0&&oldTerminal.planes[0][at][2]==0&&
                terminalExpected.planes[0][at][0]>.4f&&terminalNative.planes[0][at][0]>.4f,
                "SRC_ALPHA on zero shader alpha demonstrably produces black hair despite valid depth and final coverage");
            ++oldHairBlackPixels;
            for(unsigned lane=0;lane<2;++lane)
                oldHairNormalControls+=std::fabs(oldExpected.planes[2][at][lane]-expected.planes[2][at][lane])>=.00006f;
        }
    }
    require(oldHairBlackPixels==maskedHairPixels&&oldHairNormalControls>0,
        "regression detects old black-hair RGB and corrupted normal without relaxing original material bounds");
}
static void gpu(base::Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    maskedHair(oracle,device,queue);
    auto fixtures=sequence(); const auto normal=compare(oracle,device,queue,fixtures,"opaque + skirt/lash/hair with real output-alpha MRT blending");
    base::GlTargets controls(oracle,true);
    auto reversed=fixtures; std::reverse(reversed.begin()+1,reversed.end()); const auto changedOrder=oracle.generate(controls,reversed);
    orderingControls+=differences(normal,changedOrder); compare(oracle,device,queue,reversed,"reversed supported translucent physical draw order");
    auto disabled=fixtures; for(std::size_t at=1;at<disabled.size();++at) { disabled[at].state.blendEnabled=false; for(auto& blend:disabled[at].state.blends) blend.enabled=false; }
    disabledControls+=differences(normal,oracle.generate(controls,disabled));
    auto factor=fixtures; for(std::size_t at=1;at<factor.size();++at) { factor[at].state.blends[2].sourceRgb=1; factor[at].state.blends[2].destinationRgb=0; }
    const auto changedFactor=compare(oracle,device,queue,factor,"normal MRT uses separate overwrite factors while diffuse retains destination"); factorControls+=differences(normal,changedFactor);
    for(std::uint32_t operation:{0x8006u,0x8007u,0x8008u,0x800Au,0x800Bu}) {
        auto operated=fixtures;
        for(std::size_t at=1;at<operated.size();++at) for(unsigned target=0;target<3;++target) {
            auto& blend=operated[at].state.blends[target]; blend.sourceRgb=blend.destinationRgb=1;
            blend.equationRgb=operation; blend.equationAlpha=operation;
        }
        compare(oracle,device,queue,operated,"independent MRT ADD/MIN/MAX/SUBTRACT/REVERSE_SUBTRACT equations");
    }
    for(bool alpha:{false,true}) {
        auto constant=fixtures;
        for(std::size_t at=1;at<constant.size();++at) {
            constant[at].state.blendConstant={{.17f+.03f*static_cast<float>(at),.43f,.79f,.31f+.05f*static_cast<float>(at)}};
            for(unsigned target=0;target<3;++target) {
                constant[at].state.blends[target].sourceRgb=alpha?0x8003:0x8001;
                constant[at].state.blends[target].destinationRgb=alpha?0x8004:0x8002;
            }
        }
        const auto mixed=compare(oracle,device,queue,constant,alpha?"dynamic unequal constant alpha must replicate A for every RGB blend":"dynamic per-channel constant color and inverse color retain exact GL values");
        factorControls+=differences(normal,mixed);
    }
    auto masks=fixtures; masks[1].state.colorWriteMasks={{5,0,3,0}}; masks[2].state.colorWriteMasks={{0,0,0,0}};
    masks[3].state.colorWriteMasks={{7,15,7,0}}; masks[1].state.blends[0].sourceRgb=1; masks[1].state.blends[0].destinationRgb=0;
    const auto masked=compare(oracle,device,queue,masks,"per-MRT channel masks and physical depth-only translucent draw before final mask stamp"); maskControls+=differences(normal,masked);
    auto additive=opaque(); additive.image=frozen_pbr::texture(1910,{{0,0,0,1}});
    std::vector<Fixture> rounded{additive}; auto step=translucent({{.0023f,.0061f,.0149f,1}},{{.1f,.3f,1}});
    step.state.blends[0].sourceRgb=step.state.blends[0].destinationRgb=1;
    step.state.blends[2].enabled=false;
    for(unsigned at=0;at<20;++at) rounded.push_back(step);
    const auto exact=compare(oracle,device,queue,rounded,"20 independently quantized RGBA8 blended source writes");
    base::GlTargets floatingControl(oracle,true,GL_RGBA32F); const auto delayed=oracle.generate(floatingControl,rounded);
    for(unsigned pixel=0;pixel<base::side*base::side;++pixel) for(unsigned lane=0;lane<3;++lane) {
        const float finalQuantization=std::round((std::max)(0.f,(std::min)(1.f,delayed.planes[0][pixel][lane]))*255.f)/255.f;
        roundingControls+=std::fabs(exact.planes[0][pixel][lane]-finalQuantization)>=.0041f;
    }
    require(orderingControls>0&&disabledControls>0&&factorControls>0&&maskControls>0&&roundingControls>0,
        "independent source controls detect wrong order, disabled blend, wrong factors/masks and delayed final-only quantization");
    auto weightedAlpha=fixtures;
    for(std::size_t at=1;at<weightedAlpha.size();++at) weightedAlpha[at].state.blends[2].destinationAlpha=0;
    base::GlTargets alphaAtlas(oracle,true); const auto alphaReference=oracle.generate(alphaAtlas,weightedAlpha);
    const auto nativeAlpha=base::produce(device,queue,base::source(weightedAlpha));
    base::compareAtlas(nativeAlpha.pixels,alphaReference,"actual normal MRT source alpha can differ from the atmosphere flag"); ++pairs;
    const auto quad=base::billboard(nativeAlpha.image); base::GlTargets terminal(oracle,false);
    terminal.bind(); oracle.terminalDraw(quad,alphaAtlas); const auto terminalReference=terminal.read();
    base::compareTerminal(base::consume(device,queue,base::frame({quad})),terminalReference,"native billboard stamps atmosphere flag over blended cached normal alpha");
    terminal.bind(); oracle.terminalDraw(quad,alphaAtlas,true); const auto copiedAlpha=terminal.read();
    for(unsigned pixel=0;pixel<base::side*base::side;++pixel) {
        cachedWControls+=std::fabs(alphaReference.planes[2][pixel][3]-.34f)>=.00006f&&
            std::fabs(terminalReference.planes[2][pixel][3]-copiedAlpha.planes[2][pixel][3])>=.00006f;
    }
    require(cachedWControls>0,"actual independently generated blended cache detects terminal incorrectly copying normal W");
    admission(device,queue);
    std::cout<<"[PASS] Native deferred avatar blended impostor prerequisite pairs="<<pairs<<" wrongOrder="<<orderingControls
        <<" disabledBlend="<<disabledControls<<" wrongFactors="<<factorControls<<" wrongMasks="<<maskControls<<" lateOnlyQuantization="<<roundingControls
        <<" wrongCachedNormalW="<<cachedWControls<<" maskedHair="<<maskedHairPixels<<" maskedHairDiscard="<<maskedHairRejects
        <<" oldHairBlack="<<oldHairBlackPixels<<" oldHairNormal="<<oldHairNormalControls
        <<" originalMaterialBounds=.0041/.00006 originalD24Steps=2 GLAtlasUploadsToNative=0 liveCollectorClaim=0 eyeAlphaClaim=0 attachmentClaim=0"<<std::endl;
}
}
