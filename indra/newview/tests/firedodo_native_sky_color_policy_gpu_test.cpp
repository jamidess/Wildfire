// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Focused native sky color policy proof. The GL reference links unchanged
// srgbF and source-extracted softenLight sky/final-scale statements. It is a
// branch proof, not a claim to compile the entire deferred lighting shader.
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include "../firedodo_gl_glow_capture.h"
#include "../firedodo_gl_glow_depth_bias.h"
#include "../firedodo_native_legacy_alpha_scene.h"
#include "../firedodo_native_alpha_blend_scene.h"
#include "../firedodo_native_ordered_alpha_scene.h"
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_bloom_scene.h"
#include "../firedodo_native_exposure_scene.h"
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_native_glow_scene.h"
#include "../firedodo_native_resolved_scene_queue.h"
#include "../firedodo_native_deferred_sky_policy.h"
#include "../firedodo_gl_deferred_sky_policy_capture.h"

// All dependencies are global first. Frozen harness entry points remain in a
// private namespace and are not run. No existing fixture is edited.
namespace exposure_control {
#include "firedodo_native_exposure_gpu_test.cpp"
}
namespace base=exposure_control;
namespace display=exposure_control::display;
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
using V4=std::array<float,4>;
constexpr unsigned side=16;
using Pixels=std::array<V4,side*side>;
static void require(bool value,const char* label) { base::require(value,label); }
static std::string stockFile(const char* relative) {
    std::ifstream input(std::string("indra/newview/app_settings/shaders/")+relative);
    require(input.good(),"read unchanged sky branch source");
    std::string text{std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
    text.erase(std::remove(text.begin(),text.end(),'\r'),text.end()); return text;
}
static std::string extract(const std::string& source,const std::string& first,const std::string& after) {
    const auto start=source.find(first); require(start!=std::string::npos,"source-extracted stock sky branch start");
    const auto end=source.find(after,start); require(end!=std::string::npos&&end>start,"source-extracted stock sky branch end");
    return source.substr(start,end-start);
}
struct SkyQueryApi {
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(&::glGetError) glGetError=&::glGetError;
    PFNGLGETPROGRAMIVPROC glGetProgramiv;
    PFNGLGETUNIFORMINDICESPROC glGetUniformIndices=base::display_control::entry<PFNGLGETUNIFORMINDICESPROC>("glGetUniformIndices");
    PFNGLGETACTIVEUNIFORMSIVPROC glGetActiveUniformsiv=base::display_control::entry<PFNGLGETACTIVEUNIFORMSIVPROC>("glGetActiveUniformsiv");
    PFNGLGETUNIFORMLOCATIONPROC glGetUniformLocation;
    PFNGLGETUNIFORMFVPROC glGetUniformfv;
    PFNGLGETUNIFORMIVPROC glGetUniformiv;
    explicit SkyQueryApi(base::display_control::Api& api):glGetProgramiv(api.glGetProgramiv),
        glGetUniformLocation(api.glGetUniformLocation),glGetUniformfv(api.glGetUniformfv),glGetUniformiv(api.glGetUniformiv) {}
};
static std::array<GLint,8> skyQueryState() {
    std::array<GLint,8> state{};
    glGetIntegerv(GL_CURRENT_PROGRAM,&state[0]); glGetIntegerv(GL_ACTIVE_TEXTURE,&state[1]);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&state[2]); glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&state[3]);
    glGetIntegerv(GL_VIEWPORT,&state[4]); return state;
}
struct StockSky {
    base::display_control::Api& api; display::StockDisplay& display;
    GLuint program=0;
    StockSky(base::display_control::Api& a,display::StockDisplay& d):api(a),display(d) {
        const auto source=stockFile("class3/deferred/softenLightF.glsl");
        const auto decode=extract(source,"        color = srgb_to_linear(color);","    }\n    else");
        const auto classic=extract(source,"    float final_scale = 1;","    // <FS:Firedodo> Volumetric");
        const auto output=extract(source,"    frag_color.rgb = clampHDRRange(color.rgb * final_scale);","    frag_color.a");
        const auto clamp=extract(stockFile("class1/deferred/deferredUtil.glsl"),"vec3 clampHDRRange(vec3 color)","float calcLegacyDistanceAttenuation");
        require(decode.find("color *= sky_hdr_scale;")!=std::string::npos,"actual stock sky HDR multiplication is present");
        const std::string fragment="#version 420 core\nin vec2 vary_fragcoord;out vec4 frag_color;"
            "uniform sampler2D diffuseRect;uniform float sky_hdr_scale;uniform int classic_mode;"
            "vec3 srgb_to_linear(vec3 c);"+clamp+
            "void main(){vec3 color=texture(diffuseRect,vary_fragcoord).rgb;"+decode+classic+output+"frag_color.a=0;}";
        // Source-extracted statements are linked with the unchanged stock
        // srgb_to_linear implementation. Optional shafts/caustics are excluded.
        program=api.glCreateProgram();
        api.attach(program,GL_VERTEX_SHADER,"class1/deferred/postDeferredNoTCV.glsl","");
        api.attach(program,GL_FRAGMENT_SHADER,"class1/environment/srgbF.glsl","");
        const GLuint shader=api.glCreateShader(GL_FRAGMENT_SHADER); const char* text=fragment.c_str();
        api.glShaderSource(shader,1,&text,nullptr); api.glCompileShader(shader); GLint status=0;
        api.glGetShaderiv(shader,GL_COMPILE_STATUS,&status);
        if(!status) { char log[8192]={}; api.glGetShaderInfoLog(shader,sizeof(log),nullptr,log); std::cerr<<log; }
        require(status!=0,"compile source-extracted actual soften sky branch");
        api.glAttachShader(program,shader); api.glDeleteShader(shader); display.link(program,"linked stock srgbF + actual sky scale branch");
    }
    Pixels draw(const Pixels& raw,float scale,int classic) {
        display.upload(raw); display.position(program); display.bindTarget(display.tone16);
        api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,display.source);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        api.glUniform1i(api.glGetUniformLocation(program,"diffuseRect"),0);
        api.glUniform1f(api.glGetUniformLocation(program,"sky_hdr_scale"),scale);
        api.glUniform1i(api.glGetUniformLocation(program,"classic_mode"),classic);
        glDisable(GL_BLEND); glDrawArrays(GL_TRIANGLES,0,3); Pixels bottom{},result{};
        const auto before=skyQueryState(); SkyQueryApi query(api); DeferredSkyColorPolicy captured; std::string diagnostic;
        require(captureDeferredSkyColorPolicy(query,program,9701,{side,side},captured,diagnostic)&&
            captured.frameId==9701&&captured.extent.width==side&&captured.extent.height==side&&
            captured.skyHdrScale==scale&&captured.classicMode==classic&&skyQueryState()==before,
            "actual linked scalar metadata/capture reads exact sky policy without changing GL state");
        glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,bottom.data());
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) result[y*side+x]=bottom[(side-1-y)*side+x];
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        require(glGetError()==GL_NO_ERROR&&base::display_control::debugErrors==0,"stock sky branch draw/readback clean"); return result;
    }
    ~StockSky() { api.glUseProgram(0); api.glDeleteProgram(program); }
};
struct SkyTape {
    std::array<Pixels,5> images{}; Pixels raw{};
    SkyTape() {
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
            const unsigned p=y*side+x;
            const float level=(x+y)%4==0?.03125f:(y<8?.25f:1.5f);
            images[0][p]={{level,level*.5f,level*.25f,0}};
            images[1][p]={{.125f,.0625f,.03125f,x<5?.25f:0}};
            if(x>=5) images[1][p]={{0,0,0,0}};
            images[2][p]={{.03125f,.015625f,.0078125f,y<4?.125f:0}};
            if(y>=4) images[2][p]={{0,0,0,0}};
            images[3][p]={{.015625f,.0078125f,.00390625f,0}};
            images[4][p]={{.5f,.25f,.125f,(x+y)%3==0?.5f:.25f}};
            // Each lane is R, R/2, R/4 throughout the tape. Red intermediate
            // mantissas fit half storage; division by powers of two preserves
            // that property in green/blue. Binary operands alone would not
            // prove this: mixed larger blue moon/star values can round halfway
            // between two half values after the final cloud-over operation.
            for(unsigned c=0;c<3;++c) {
                float value=images[0][p][c];
                const auto exact=[&]() { const auto stored=base::halfStore({value,value});
                    require(stored.low==value&&stored.high==value,"known raw sky intermediate is exactly representable in R16F"); };
                exact(); value=value*(1-images[1][p][3])+images[1][p][c]; exact();
                value=value*(1-images[2][p][3])+images[2][p][c]; exact();
                value+=images[3][p][c]; exact();
                value=value*(1-images[4][p][3])+images[4][p][c]*images[4][p][3]; exact();
                raw[p][c]=value;
            }
            raw[p][3]=1;
        }
    }
};
struct SkySources {
    std::array<CloudOutputSnapshot,5> snapshots;
    void create(ID3D12Device* device,ID3D12GraphicsCommandList* list,const SkyTape& tape) {
        for(unsigned layer=0;layer<5;++layer) {
            std::array<base::display_control::Target,4> targets; std::array<ID3D12Resource*,4> pointers{};
            for(unsigned plane=0;plane<4;++plane) {
                targets[plane].create(device);
                { base::Scope scope(base::oldClearRanges);
                    targets[plane].clear(list,{{0,0,0,0}},false);
                    if(plane==3) for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
                        const D3D12_RECT rect={LONG(x),LONG(y),LONG(x+1),LONG(y+1)};
                        list->ClearRenderTargetView(targets[plane].rtv->GetCPUDescriptorHandleForHeapStart(),tape.images[layer][y*side+x].data(),1,&rect);
                    }
                }
                targets[plane].forReadback(list); pointers[plane]=targets[plane].color.Get();
            }
            require(SUCCEEDED(snapshots[layer].create(device,pointers.data(),4))&&
                SUCCEEDED(snapshots[layer].record(list,pointers.data(),4)),"deep native sky outputs for all five typed layers");
            // The snapshot copy is queued but sources must survive until its
            // fence. Keep originals explicitly until preparation retires.
            for(unsigned plane=0;plane<4;++plane) retained.push_back(std::move(targets[plane]));
        }
    }
    std::vector<base::display_control::Target> retained;
    SpecialSceneInput input(Frame frame) const {
        SpecialSceneInput result(frame,{side,side});
        for(unsigned n=0;n<5;++n) require(result.add(static_cast<SpecialSourceKind>(n),snapshots[n],frame.number,{side,side}),"five ordered native sky kinds");
        return result;
    }
};
struct Geometry {
    TerrainSceneFrameOwner owner; TerrainDeferredSceneFrame deferred; TerrainLightingDiagnosticFrame lighting;
    TerrainLitSceneInput input; LitSceneLayerSet layers; Pixels original{}; std::array<float,side*side> depths{};
    void create(ID3D12Device* device,ID3D12CommandQueue* queue,Frame frame,int classic=0) {
        std::array<GrassVertex,4> vertices{};
        const std::array<std::array<float,3>,4> positions{{{{-.75f,-.5f,.5f}},{{-.75f,.5f,.5f}},{{.25f,-.5f,.5f}},{{.25f,.5f,.5f}}}};
        for(unsigned n=0;n<4;++n) { vertices[n].position=positions[n]; vertices[n].normal={{0,0,1}}; vertices[n].uv={{0,0}}; vertices[n].color={{255,255,255,255}}; }
        std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
        auto image=base::display_control::texture(9705,{{.75f,.375f,.1875f,1}});
        GrassDrawSource source; source.resource=9706; source.revision=1; source.vertices=vertices.data(); source.vertexCount=vertices.size();
        source.indices=indices.data(); source.indexCount=indices.size(); source.texture=&image;
        GrassSnapshot packet; require(packet.capture({frame.number,1,9707,1},&source,1)==GrassCheck::Ready,"actual sparse opaque native geometry");
        GrassFrameView view; view.width=view.height=side; view.matrices.push_back(base::display_control::matrices());
        TerrainPipelineConfig config; GrassRenderer producer; std::string diagnostic;
        { base::Scope scope(base::oldSamplerRanges); require(SUCCEEDED(producer.create(device,queue,config,packet,&diagnostic,TexturedMeshMode::OpaqueSimple)),"actual native opaque producer creation"); }
        { base::Scope scope(base::oldClearRanges); require(SUCCEEDED(producer.record(packet,view)),"actual native opaque producer raster"); }
        TerrainOutputSnapshot output; require(SUCCEEDED(producer.snapshot(output))&&SUCCEEDED(producer.submit())&&SUCCEEDED(producer.wait(30000)),"retire actual native geometry");
        TerrainSceneInput deferredInput; require(owner.adopt(std::move(output),frame,{side,side},deferredInput,Opaque),"own native opaque generation");
        CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native geometry lighting list");
        TerrainLightingParameters parameters; parameters.classicMode=classic>0?1.f:0.f;
        { base::Scope scope(base::oldSamplerRanges); base::Scope clearScope(base::oldClearRanges); require(SUCCEEDED(deferred.record(device,commands.list(),deferredInput))&&
            SUCCEEDED(lighting.record(device,commands.list(),deferred,parameters,&diagnostic)),"actual native opaque deferred lighting including its own classic scale"); }
        require(input.bind(lighting,deferred)&&layers.add(input),"typed native opaque geometry layer");
        CloudReadback rgb,z; require(SUCCEEDED(rgb.create(device,lighting.color(),side,side))&&SUCCEEDED(rgb.record(commands.list(),lighting.color())),"baseline native lit geometry HDR");
        base::copyReadable(device,commands.list(),deferred.depth(),z);
        require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"native geometry lighting and preservation baseline fence");
        unsigned covered=0; for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
            require(SUCCEEDED(rgb.copyRgbaPixel(x,y,original[y*side+x]))&&SUCCEEDED(z.copyR32fPixel(x,y,depths[y*side+x])),"decode native geometry baseline");
            covered+=depths[y*side+x]<1;
        }
        require(covered==64,"sparse actual opaque quad has meaningful geometry and exposed sky pixels");
    }
    void createGlow(ID3D12Device* device,Frame frame,GlowSceneRecorder& glow) {
        std::array<GrassVertex,4> vertices{};
        const std::array<std::array<float,3>,4> positions{{{{-.75f,-.5f,.5f}},{{-.75f,.5f,.5f}},{{.25f,-.5f,.5f}},{{.25f,.5f,.5f}}}};
        for(unsigned n=0;n<4;++n) { vertices[n].position=positions[n]; vertices[n].normal={{0,0,1}}; vertices[n].color={{255,255,255,32}}; }
        const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
        auto image=base::display_control::texture(9715,{{1,1,1,1}});
        GlowDrawSource source; source.geometry.resource=9716; source.geometry.revision=1;
        source.geometry.vertices=vertices.data(); source.geometry.vertexCount=vertices.size();
        source.geometry.indices=indices.data(); source.geometry.indexCount=indices.size(); source.geometry.texture=&image;
        source.state.colorWriteMask=8; source.state.raster.depthWrite=false; source.state.raster.cullMode=AlphaBlendCullMode::None;
        GlowSnapshot snapshot; require(snapshot.capture({frame.number,1,9717,1},&source,1)==GrassCheck::Ready,"actual opaque TYPE_EMISSIVE source for exposure-driven Bloom");
        GrassFrameView view; view.width=view.height=side; view.matrices.push_back(base::display_control::matrices());
        { base::Scope scope(base::oldSamplerRanges); require(SUCCEEDED(glow.create(device,snapshot,view)),"actual RGB-preserving glow recorder"); }
    }
};
static base::Interval skyBound(float raw,const DeferredSkyColorPolicy& policy) {
    const double c=raw,decoded=c<=.04045?c/12.92:std::pow((c+.055)/1.055,2.4);
    const double value=std::min(11.2,decoded*policy.skyHdrScale*(policy.classicMode>0?1.1:1.));
    const double error=24*std::numeric_limits<float>::epsilon()*std::abs(value);
    return base::halfStore({value-error,value+error});
}
static void rawPreserved(const SkyTape& tape,const std::array<CloudReadback,5>& reads) {
    for(unsigned layer=0;layer<5;++layer) for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        V4 value{}; require(SUCCEEDED(reads[layer].copyRgbaPixel(x,y,value))&&value==tape.images[layer][y*side+x],"raw native sky HDR input preserved bit-exactly");
    }
}
struct RunResult { Pixels hdr{},presentation{}; double exposure=1; std::vector<V4> bloom; };
static RunResult nativeRun(ID3D12Device* device,ID3D12CommandQueue* queue,const SkyTape& tape,
    DeferredSkyColorPolicy policy,bool enabledBloom,bool decode=true,bool supplyPolicy=true) {
    Frame frame; frame.number=policy.frameId; frame.reset=Reset::FirstFrame; frame.preExposure=1;
    Geometry geometry; geometry.create(device,queue,frame,policy.classicMode);
    GlowSceneRecorder glow; geometry.createGlow(device,frame,glow);
    CloudCommandContext prepare; require(SUCCEEDED(prepare.create(device,queue))&&SUCCEEDED(prepare.begin()),"native sky preparation");
    SkySources sources; sources.create(device,prepare.list(),tape); std::array<CloudReadback,5> originalReads;
    for(unsigned n=0;n<5;++n) require(SUCCEEDED(originalReads[n].create(device,sources.snapshots[n].resource(3),side,side))&&
        SUCCEEDED(originalReads[n].record(prepare.list(),sources.snapshots[n].resource(3))),"raw sky observer before typed scene");
    require(SUCCEEDED(prepare.submit())&&SUCCEEDED(prepare.wait(30000)),"retire native sky producers"); sources.retained.clear();
    auto special=sources.input(frame);
    ExposureLayerSource layer{geometry.input.normal(),geometry.input.depth()}; ExposureParameters ep; ep.coefficient=.5f; ep.exposureMin=.5f; ep.exposureMax=3;
    auto exposure=std::make_shared<ExposureSceneRecorder>(); require(SUCCEEDED(exposure->create(device,frame.number,{side,side},ep,&layer,1)),"native exposure records after sky decode and geometry composition");
    SdrToneMapConfig tone; tone.transfer=SdrTransfer::AcesHillSrgb; tone.tonemapMix=.7f;
    BloomParameters bp; bp.enabled=enabledBloom; bp.noise=false; bp.width=0; bp.iterations=1; bp.resolutionPow=4;
    BloomSceneRecorder bloom; { base::Scope scope(base::oldSamplerRanges);
        require(SUCCEEDED(bloom.create(device,frame.number,{side,side},bp,tone,nullptr,nullptr,exposure)),"Bloom owns same corrected native exposure"); }
    Submission timeline; CopySceneResolver resolver; ResolvedSceneQueue resolved;
    { base::Scope scope(base::oldSamplerRanges); require(SUCCEEDED(timeline.create(device,queue))&&
        SUCCEEDED(resolved.create(device,timeline,resolver,{{side,side},{side,side}},1)),"actual typed native sky whole-scene queue"); }
    ResolvedSceneSubmission ticket;
    if(supplyPolicy) {
        const std::array<DeferredSkyColorPolicy,6> bad{{
            {0,{side,side},policy.skyHdrScale,policy.classicMode},
            {frame.number+1,{side,side},policy.skyHdrScale,policy.classicMode},
            {frame.number,{side+1,side},policy.skyHdrScale,policy.classicMode},
            {frame.number,{side,side},std::numeric_limits<float>::quiet_NaN(),policy.classicMode},
            {frame.number,{side,side},-1,policy.classicMode},
            {frame.number,{side,side},16.25f,policy.classicMode}}};
        for(const auto& invalid:bad) require(resolved.begin(special,geometry.layers,ticket,decode,nullptr,nullptr,nullptr,nullptr,&bloom,
            &glow,nullptr,nullptr,&invalid)==E_INVALIDARG&&!ticket.owner&&!ticket.reservation&&!bloom.recorded()&&!exposure->recorded()&&!glow.recorded()&&!resolved.poisoned(),
            "invalid/stale sky policy rejected before commands and first reservation");
        require(resolved.begin(special,geometry.layers,ticket,false,nullptr,nullptr,nullptr,nullptr,&bloom,&glow,nullptr,nullptr,&policy)==E_INVALIDARG&&
            !ticket.owner&&!ticket.reservation&&!bloom.recorded(),"non-HDRI policy cannot be applied to no-decode HDRI route");
    }
    { base::Scope scope(base::oldSamplerRanges); base::Scope clearScope(base::oldClearRanges);
        require(SUCCEEDED(resolved.begin(special,geometry.layers,ticket,decode,nullptr,nullptr,nullptr,nullptr,&bloom,
            &glow,nullptr,nullptr,supplyPolicy?&policy:nullptr)),"actual sky combine -> decode/scale -> geometry/glow -> exposure/Bloom -> resolve"); }
    require(ticket.reservation==1&&exposure->recorded()&&bloom.recorded(),"invalid sky policy controls leave valid retry at reservation1");
    ResolvedSceneRecording recording; require(SUCCEEDED(resolved.recording(ticket,recording)),"borrow actual typed native sky output");
    CloudReadback hdr,z; base::transition(recording.commands,recording.sceneColor,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(hdr.create(device,recording.sceneColor,side,side))&&SUCCEEDED(hdr.record(recording.commands,recording.sceneColor)),"native pre-resolve corrected HDR observer");
    base::transition(recording.commands,recording.sceneColor,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    base::transition(recording.commands,recording.depth,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(z.create(device,recording.depth,side,side))&&SUCCEEDED(z.record(recording.commands,recording.depth)),"native whole D32 preservation observer");
    base::transition(recording.commands,recording.depth,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    base::ScalarReadback exposureRead; exposureRead.record(device,recording.commands,exposure->exposure(),0);
    // Actual alpha-only glow preserves checked geometry RGB while making the
    // exposure-dependent tone input observable in enabled native Bloom.
    CloudReadback bloomRead; if(enabledBloom) {
        base::transition(recording.commands,bloom.finalBloom(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(bloomRead.create(device,bloom.finalBloom(),512,side))&&SUCCEEDED(bloomRead.record(recording.commands,bloom.finalBloom())),"native corrected sky Bloom output");
        base::transition(recording.commands,bloom.finalBloom(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    SdrPresentConsumer consumer; { base::Scope scope(base::oldSamplerRanges);
        require(SUCCEEDED(consumer.create(device,{side,side},tone)),"native corrected sky display consumer"); }
    require(SUCCEEDED(consumer.record(recording.finalColor,nullptr,bloom.finalBloom(),exposure.get(),frame.number)),"same corrected sky exposure SRV feeds final native SDR");
    ResolvedSceneConsumer lease; require(SUCCEEDED(resolved.submitForConsumers(ticket,lease))&&
        SUCCEEDED(resolved.appendConsumer(lease,consumer.commands())),"same native source and display consumer lease");
    CloudCommandContext terminal; CloudReadback sdr; require(SUCCEEDED(terminal.create(device,queue))&&SUCCEEDED(terminal.begin())&&
        SUCCEEDED(sdr.create(device,consumer.target(),side,side))&&SUCCEEDED(sdr.record(terminal.list(),consumer.target())),"native corrected sky final SDR readback");
    require(SUCCEEDED(terminal.list()->Close())&&SUCCEEDED(resolved.appendConsumer(lease,terminal.list()))&&
        SUCCEEDED(resolved.finishConsumers(lease))&&SUCCEEDED(resolved.wait(ticket,30000)),"retire native corrected sky and all observers");
    RunResult result; result.exposure=exposureRead.copy()[0];
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const unsigned p=y*side+x; float depth=0;
        require(SUCCEEDED(hdr.copyRgbaPixel(x,y,result.hdr[p]))&&SUCCEEDED(sdr.copyRgbaPixel(x,y,result.presentation[p]))&&SUCCEEDED(z.copyR32fPixel(x,y,depth)),"decode actual policy checkpoint/display");
        require(depth==geometry.depths[p],"sky decode/HDR scale leaves actual scene D32 unchanged");
        if(depth<1) for(unsigned c=0;c<3;++c) require(result.hdr[p][c]==geometry.original[p][c],"sky policy never rescales already-lit geometry");
        else for(unsigned c=0;c<3;++c) {
            if(decode) base::inside(result.hdr[p][c],skyBound(tape.raw[p][c],supplyPolicy?policy:DeferredSkyColorPolicy{frame.number,{side,side},1,0}),"composed native sky within stock branch half-store precision");
            else {
                if(result.hdr[p][c]!=tape.raw[p][c]) std::cerr<<"Raw no-decode mismatch x="<<x<<" y="<<y<<" channel="<<c
                    <<" actual="<<result.hdr[p][c]<<" expected="<<tape.raw[p][c]<<std::endl;
                require(result.hdr[p][c]==tape.raw[p][c],"HDRI/no-decode path preserves raw linear composed sky");
            }
        }
    }
    rawPreserved(tape,originalReads);
    if(enabledBloom) { result.bloom.resize(512*side); for(unsigned y=0;y<side;++y) for(unsigned x=0;x<512;++x)
        require(SUCCEEDED(bloomRead.copyRgbaPixel(x,y,result.bloom[y*512+x])),"decode corrected sky Bloom"); }
    require(SUCCEEDED(resolved.release(ticket))&&resolved.inFlight()==0&&!resolved.poisoned(),"fenced corrected sky scene recycle");
    return result;
}
static void cases(StockSky& sky,display::StockDisplay& display,base::StockExposure& stockExposure,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const SkyTape tape; unsigned unityWrong=0,displayWrong=0,earlyExposureWrong=0,bloomWrong=0,ceiling=0;
    const std::array<DeferredSkyColorPolicy,6> policies{{
        {9701,{side,side},2,0},{9701,{side,side},.5f,0},{9701,{side,side},3,1},
        {9701,{side,side},1,2},{9701,{side,side},0,0},{9701,{side,side},16,1}}};
    for(unsigned kind=0;kind<policies.size()+2;++kind) {
        const bool hdrI=kind==policies.size(),legacyNull=kind==policies.size()+1;
        const auto policy=kind<policies.size()?policies[kind]:DeferredSkyColorPolicy{9701,{side,side},1,0};
        const auto branch=sky.draw(tape.raw,policy.skyHdrScale,policy.classicMode);
        const auto unity=sky.draw(tape.raw,1,0);
        const auto actual=nativeRun(device,queue,tape,policy,kind==0,!hdrI,!hdrI&&!legacyNull);
        base::Scene expected; expected.color=actual.hdr; expected.layers.clear(); expected.flags={};
        // Exact non-HDRI geometry locations from the actual raster fixture.
        // Its color was independently checked against the preserved lit source.
        for(unsigned y=4;y<12;++y) for(unsigned x=2;x<10;++x) expected.flags[y*side+x]=.34f;
        for(unsigned p=0;p<side*side;++p) for(unsigned c=0;c<3;++c) {
            const unsigned x=p%side,y=p/side; const bool geometry=x>=2&&x<10&&y>=4&&y<12;
            if(!geometry&&!hdrI) {
                const auto bound=skyBound(tape.raw[p][c],policy);
                base::inside(branch[p][c],bound,"actual linked stock srgb sky branch within independent double oracle");
                unityWrong+=std::abs(actual.hdr[p][c]-unity[p][c])>bound.high-bound.low;
                const double color=tape.raw[p][c]; const double decoded=color<=.04045?color/12.92:std::pow((color+.055)/1.055,2.4);
                ceiling+=decoded*policy.skyHdrScale*(policy.classicMode>0?1.1:1)>11.2;
            }
        }
        ExposureParameters ep; ep.coefficient=.5f; ep.exposureMin=.5f; ep.exposureMax=3;
        const auto stock=stockExposure.draw(expected,ep); const base::ScalarOracle oracle(expected,ep);
        base::inside(actual.exposure,oracle.exposure,"exposure measures corrected complete native sky+geometry HDR");
        base::inside(stock.exposure,oracle.exposure,"actual unchanged stock no-history exposure for checked corrected scene");
        auto old=expected; for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x)
            if(!(x>=2&&x<10&&y>=4&&y<12)) old.color[y*side+x]=unity[y*side+x];
        const base::ScalarOracle early(old,ep); earlyExposureWrong+=actual.exposure<early.exposure.low||actual.exposure>early.exposure.high;
        const GLuint original=display.exposureImage; display.exposureImage=stockExposure.exposureImage;
        SdrToneMapConfig tone; tone.transfer=SdrTransfer::AcesHillSrgb; tone.tonemapMix=.7f;
        const auto expectedDisplay=display.draw(expected.color,tone,display::GlRoute::Active);
        if(kind!=0) display::compare(actual.presentation,expectedDisplay,"same corrected sky exposure feeds native and actual stock GL SDR");
        else for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) for(unsigned c=0;c<4;++c) {
            const double fx=(x+.5)*512/side-.5; const unsigned left=static_cast<unsigned>(std::floor(fx));
            const double frac=fx-left;
            const double glow=c==3?0:actual.bloom[y*512+left][c]*(1-frac)+actual.bloom[y*512+left+1][c]*frac;
            const int predicted=c==3?255:static_cast<int>(std::nearbyint(display::clamp(expectedDisplay.values[y*side+x][c]+glow)*255));
            const int value=static_cast<int>(std::nearbyint(actual.presentation[y*side+x][c]*255));
            require(std::abs(predicted-value)<=1,"same corrected sky exposure feeds final SDR before owned Bloom addition");
        }
        display.exposureImage=original;
        const auto fixedDisplay=display.draw(expected.color,tone,display::GlRoute::Active);
        for(unsigned p=0;p<side*side;++p) for(unsigned c=0;c<3;++c) displayWrong+=
            std::abs(actual.presentation[p][c]-fixedDisplay.values[p][c])>2.f/255.f;
        if(kind==0) {
            display.exposureImage=stockExposure.exposureImage;
            const auto stockBloom=display.bloom(expected.color,tone,display::GlRoute::Active); display.exposureImage=original;
            const auto fixedBloom=display.bloom(expected.color,tone,display::GlRoute::Active);
            require(stockBloom.size()==actual.bloom.size(),"same corrected sky/exposure Bloom extent"); unsigned energy=0;
            for(unsigned p=0;p<stockBloom.size();++p) for(unsigned c=0;c<3;++c) {
                const int nativeCode=static_cast<int>(std::nearbyint(actual.bloom[p][c]*255));
                const double codeBound=std::ceil(std::pow(5.1*.325,2)+5.1*.325+1);
                require(std::isfinite(actual.bloom[p][c])&&std::abs(nativeCode-int(stockBloom[p][c]))<=codeBound,
                    "corrected sky exposure drives actual stock/native Bloom RGB within UNORM per-store gain bound");
                energy+=nativeCode>0;
                bloomWrong+=std::abs(int(stockBloom[p][c])-int(fixedBloom[p][c]))>codeBound;
            }
            require(energy>0,"actual opaque glow makes exposure-fed Bloom check nonvacuous");
        }
        std::cout<<"[PASS] Sky kind="<<kind<<" scale="<<policy.skyHdrScale<<" classic="<<policy.classicMode
            <<" nativeExposure="<<actual.exposure<<" GLExposure="<<stock.exposure<<" full5layer/rawHDR/geometry/depth/SDR"<<std::endl;
    }
    require(unityWrong&&displayWrong&&earlyExposureWrong&&bloomWrong&&ceiling,
        "missing sky HDR scale/fixed exposure/early pre-scale exposure/Bloom/ceiling controls are nonvacuous");
    std::cout<<"[PASS] Sky negatives: unity HDR channels="<<unityWrong<<", fixed1 display channels="<<displayWrong
        <<", exposure-before-corrected-sky cases="<<earlyExposureWrong<<", fixed1 Bloom channels="<<bloomWrong
        <<", uncapped sky channels="<<ceiling<<std::endl;
}
static void cacheCase(ID3D12Device* device,ID3D12CommandQueue* queue) {
    Frame frame; frame.number=9721; frame.reset=Reset::FirstFrame;
    Geometry geometry; geometry.create(device,queue,frame,1); SkyTape tape;
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"sky cache ownership command list");
    SkySources sources; sources.create(device,commands.list(),tape); auto special=sources.input(frame);
    CloudSceneRing ring; CopySceneResolver resolver;
    { base::Scope scope(base::oldSamplerRanges); require(SUCCEEDED(ring.create(device,{{side,side},{side,side}},1,9722,reinterpret_cast<Id>(commands.fence()))),"sky cache actual scene ring"); }
    DeferredSkyColorPolicy policy{frame.number,{side,side},2,1}; const auto original=policy;
    Ticket ticket;
    { base::Scope scope(base::oldSamplerRanges); base::Scope clearScope(base::oldClearRanges);
        require(SUCCEEDED(ring.recordResolved(0,commands.list(),special,geometry.layers,resolver,1,ticket,true,&policy)),"first scale creates immutable native sky preprocessor"); }
    auto changed=policy; changed.skyHdrScale=.5f;
    require(ring.preflightSkyColorPolicy(frame,true,&changed)==E_INVALIDARG&&
        ring.preflightSkyColorPolicy(frame,true,&original)==S_OK&&
        ring.preflightSkyColorPolicy(frame,true,nullptr)==E_INVALIDARG,
        "changed/null-unity scale rejects before commands while exact cached scale valid retry remains admitted");
    // Caller metadata is no longer borrowed; a later change cannot alter the
    // already recorded frame's copied scale or its in-flight preprocessing.
    policy.skyHdrScale=0; policy.classicMode=0; policy.frameId=0;
    CloudReadback rgb; require(SUCCEEDED(rgb.create(device,ring.finalColor(ticket),side,side))&&
        SUCCEEDED(rgb.record(commands.list(),ring.finalColor(ticket))),"read copied native sky policy generation");
    require(SUCCEEDED(ring.seal(ticket,commands.recordingValue()))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"retire copied sky policy and preserved producer resources");
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        V4 value{}; const unsigned p=y*side+x; require(SUCCEEDED(rgb.copyRgbaPixel(x,y,value)),"decode copied sky policy");
        for(unsigned c=0;c<3;++c) if(geometry.depths[p]<1) require(value[c]==geometry.original[p][c],"cached sky policy leaves geometry unchanged");
        else base::inside(value[c],skyBound(tape.raw[p][c],original),"caller mutation cannot change recorded owned sky scale");
    }
    require(SUCCEEDED(ring.retire(reinterpret_cast<Id>(commands.fence()),commands.submitted())),"retire immutable sky cache owner through actual fence");
    std::cout<<"[PASS] Cached sky scale admission/retry and copied metadata survive caller mutation through actual consumer fence"<<std::endl;
}
int main() {
    base::display_control::Context context; base::display_control::Api api;
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"sky policy debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"sky policy DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n) {
        DXGI_ADAPTER_DESC1 desc={}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"sky policy adapter metadata");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break;
        } adapter.Reset();
    }
    require(device!=nullptr,"actual hardware native sky policy"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages))&&SUCCEEDED(messages->SetMessageCountLimit(32768)),"retain bounded sky policy diagnostics"); base::messages=messages.Get();
    D3D12_COMMAND_QUEUE_DESC desc={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"native sky policy direct queue");
    { display::StockDisplay display(api); StockSky sky(api,display); base::StockExposure exposure(api,display);
        cases(sky,display,exposure,device.Get(),queue.Get()); cacheCase(device.Get(),queue.Get()); }
    base::debugCheck();
    std::cout<<"[PASS] Native non-HDRI composed-sky policy: actual srgbF + source-extracted soften branch; no whole-soften or temporal-history claim"<<std::endl;
    return 0;
}
