// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Diagnostic translation unit only. The original source geometry, matrices,
// texture bytes and cutoff are unchanged. A scoped shader-factory override
// bypasses cutout only to observe pre-cutoff GPU interpolants in a float MRT.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_native_impostor_geometry_metadata.h"
#include <stdexcept>

namespace firedodo_native
{
inline bool maskAttachmentEqualityExplicitColor=false;
inline bool maskAttachmentEqualityReciprocalColor=false;
inline bool maskAttachmentEqualityHardwareColor=false;
inline bool maskAttachmentEqualityPositionW=false;
inline std::string maskAttachmentEqualityBuildProbe(unsigned mode,bool positionW)
{
    std::string result=nativeImpostorGeometrySimpleShader();
    const auto replace=[&](const std::string& before,const std::string& after) {
        const auto at=result.find(before);
        if(at==std::string::npos || result.find(before,at+before.size())!=std::string::npos)
            throw std::runtime_error("diagnostic requires one unchanged shader expression");
        result.replace(at,before.size(),after);
    };
    replace("clip(color.a-alphaData.x);","/* diagnostic pre-cutoff observation: clip bypassed */");
    if(mode==1||mode==3) {
        replace("float4 color:COLOR0; };",
            "float4 color:COLOR0; noperspective float4 colorOverW:TEXCOORD7; noperspective float inverseW:TEXCOORD8; };");
        replace("output.color=input.color; return output; }",
            "precise float reciprocalClipW=1.0/output.position.w; output.colorOverW=input.color*reciprocalClipW; "
            "output.inverseW=reciprocalClipW; output.color=input.color; return output; }");
        replace("float4 color=diffuseMap.Sample(diffuseSampler,input.uv)*input.color;",mode==3?
            "precise float4 recoveredColor=input.colorOverW*input.position.w; "
            "float4 color=diffuseMap.Sample(diffuseSampler,input.uv)*recoveredColor;":
            "precise float4 recoveredColor=input.colorOverW/input.inverseW; "
            "float4 color=diffuseMap.Sample(diffuseSampler,input.uv)*recoveredColor;");
    } else if(mode==2) {
        replace("float4 color=diffuseMap.Sample(diffuseSampler,input.uv)*input.color;",
            "precise float reciprocal=rcp(input.position.w); precise float factor=reciprocal*input.position.w; "
            "precise float4 recoveredColor=input.color*factor; "
            "float4 color=diffuseMap.Sample(diffuseSampler,input.uv)*recoveredColor;");
    } else if(mode!=0) throw std::runtime_error("invalid diagnostic interpolation mode");
    const std::string effectiveAlpha=mode==3?"(input.colorOverW.a*input.position.w)":
        mode==1?"(input.colorOverW.a/input.inverseW)":
        mode==2?"(input.color.a*factor)":"input.color.a";
    const std::string factor=(mode==2||(positionW&&mode!=3))?
        "precise float reciprocal=rcp(input.position.w); precise float factor=reciprocal*input.position.w; ":"";
    replace("output.geometry=valid?float4(gradient,(float)triangleId,1):float4(0,0,0,0);",factor+
        (positionW&&mode==3?"output.geometry=float4(input.colorOverW.a,input.inverseW,input.position.w,"+effectiveAlpha+");":
            positionW?"output.geometry=float4(input.position.w,reciprocal,factor,"+effectiveAlpha+");":
            "output.geometry=float4(input.uv,diffuseMap.Sample(diffuseSampler,input.uv).a,"+effectiveAlpha+");"));
    return result;
}
inline const std::string& maskAttachmentEqualityProbeShader()
{
    // Optional evidence-only arithmetic experiments. No cutoff bias, alpha
    // clamp, original UV change or production shader substitution is involved.
    static const std::array<std::string,8> sources{{
        maskAttachmentEqualityBuildProbe(0,false),maskAttachmentEqualityBuildProbe(0,true),
        maskAttachmentEqualityBuildProbe(1,false),maskAttachmentEqualityBuildProbe(1,true),
        maskAttachmentEqualityBuildProbe(2,false),maskAttachmentEqualityBuildProbe(2,true),
        maskAttachmentEqualityBuildProbe(3,false),maskAttachmentEqualityBuildProbe(3,true)}};
    const unsigned mode=maskAttachmentEqualityHardwareColor?3u:
        maskAttachmentEqualityReciprocalColor?2u:maskAttachmentEqualityExplicitColor?1u:0u;
    return sources[2*mode+(maskAttachmentEqualityPositionW?1u:0u)];
}
}

// The real producer and resource/fence lifecycle still execute. Only this
// translation unit redirects its metadata shader factory to the probe above.
#define nativeImpostorGeometrySimpleShader maskAttachmentEqualityProbeShader
#define FIREDODO_MASK_ATTACHMENT_GPU_NO_MAIN 1
#include "firedodo_native_impostor_alpha_mask_attachment_test.cpp"
#undef FIREDODO_MASK_ATTACHMENT_GPU_NO_MAIN
#undef nativeImpostorGeometrySimpleShader

namespace mask_attachment_equality_probe
{
namespace test=mask_attachment_test;
namespace common=orientation_test;
namespace base=impostor_test;
namespace mesh=impostor_mesh_attachment_test;
namespace material=material_replay;
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;

static std::string glProbeFragment(bool positionW=false)
{
    auto fragment=alpha_ssr_test::sourceFile("class1/deferred/diffuseAlphaMaskF.glsl");
    const std::string three="out vec4 frag_data[3];",four="out vec4 frag_data[4];";
    const auto threeAt=fragment.find(three),fourAt=fragment.find(four);
    if(threeAt!=std::string::npos) {
        test::require(fourAt==std::string::npos&&fragment.find(three,threeAt+three.size())==std::string::npos,
            "diagnostic expands exactly one original three-plane fragment declaration");
        fragment.replace(threeAt,three.size(),four);
    } else test::require(fourAt!=std::string::npos&&fragment.find(four,fourAt+four.size())==std::string::npos,
        "diagnostic retains exactly one original four-plane fragment declaration");
    const std::string discard="discard;"; const auto discardAt=fragment.find(discard);
    test::require(discardAt!=std::string::npos&&fragment.find(discard,discardAt+discard.size())==std::string::npos,
        "diagnostic requires exactly one unchanged stock cutoff discard");
    fragment.replace(discardAt,discard.size(),"/* diagnostic pre-cutoff observation: discard bypassed */");
    const auto closing=fragment.rfind('}'); test::require(closing!=std::string::npos,"stock source fragment has its original entry closure");
    fragment.insert(closing,positionW?
        "    float probeReciprocal=1.0/gl_FragCoord.w; float probeFactor=probeReciprocal*gl_FragCoord.w;\n"
        "    frag_data[3]=vec4(gl_FragCoord.w,probeReciprocal,probeFactor,vertex_color.a);\n":
        "    frag_data[3]=vec4(vary_texcoord0,texture(diffuseMap,vary_texcoord0.xy).a,vertex_color.a);\n");
    return fragment;
}
static void installGLProbe(test::StockPrograms& programs,const std::string& fragment)
{
    auto& stock=programs.stock; auto& api=stock.api; const auto prefix=stock.prefixSimple();
    const auto program=api.glCreateProgram();
    stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/objects/nonindexedTextureV.glsl"));
    stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/deferred/diffuseV.glsl"));
    for(const char* file:{"class1/deferred/deferredUtil.glsl","class1/deferred/globalF.glsl"})
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(file));
    stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+fragment);
    stock.outputLocation(program,0,"frag_data"); stock.link(program,"diagnostic unchanged stock vertex/material arithmetic with pre-cutoff float observation");
    api.glDeleteProgram(programs.programs[1]); programs.programs[1]=program;
}
static json::object pixel(const base::Pixel& value)
{
    json::array components,bits;
    for(float lane:value) { std::uint32_t raw=0; std::memcpy(&raw,&lane,sizeof(raw)); components.push_back(lane); bits.push_back(raw); }
    const float product=value[2]*value[3]; std::uint32_t productBits=0; std::memcpy(&productBits,&product,sizeof(productBits));
    return {{"values",std::move(components)},{"bits",std::move(bits)},{"CPUFloatProduct",product},{"CPUFloatProductBits",productBits},
        {"CPUFloatProductBelowCutoff",product<.5f}};
}
static json::object rawPixel(const base::Pixel& value)
{
    json::array components,bits;
    for(float lane:value) { std::uint32_t raw=0; std::memcpy(&raw,&lane,sizeof(raw)); components.push_back(lane); bits.push_back(raw); }
    return {{"values",std::move(components)},{"bits",std::move(bits)}};
}
struct NativeObservation
{
    base::Image materials;
    std::array<base::Pixel,base::side*base::side> metadata{};
};
static NativeObservation nativeObservation(raster::NativeRaster& native,ImpostorGenerationSource original)
{
    NativeImpostorCache cache; ImpostorCacheBudget budget; budget.maxEntries=budget.maxPending=1;
    test::require(cache.create(native.device.Get(),native.queue.Get(),1703,budget)==S_OK,
        "diagnostic uses the actual bounded attachment cache producer");
    const auto identity=original.identity; const ImpostorCacheStamp stamp{1,1,1};
    if(FAILED(cache.request(original,stamp))) ExitProcess(2);
    // A submitted producer cannot unwind before its exact queue completion.
    // Source readback uses the attachment lease's PS_RESOURCE contract,
    // including explicit depth transitions, rather than the avatar-only helper.
    original={}; CloudCommandContext drain;
    if(FAILED(drain.create(native.device.Get(),native.queue.Get()))||FAILED(drain.begin())||
       FAILED(drain.submit())||FAILED(drain.wait(30000))) ExitProcess(2);
    std::size_t published=0,discarded=0; NativeImpostorAtlasImage image;
    test::require(cache.poll(&published,&discarded)==S_OK&&published==1&&!discarded&&
        cache.acquire(identity.avatar,identity.resource,stamp,image)==S_OK&&image.valid(),
        "diagnostic cache publishes only its completed attachment source generation");
    NativeObservation result;
    result.materials=impostor_two_attachment_test::readSource(native.device.Get(),native.queue.Get(),image);
    result.metadata=mesh::readGeometry(native.device.Get(),native.queue.Get(),image);
    test::require(cache.close()==S_OK,"diagnostic retires all source observations before closing the cache");
    return result;
}
static void gpu(const std::filesystem::path& output)
{
    raster::Files files(output); vertex::GLContext context; vertex::GLReplay adapter;
    vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(helpers::observeGL,nullptr);
    glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    base::Oracle stock; test::StockPrograms programs(stock); const auto fragment=glProbeFragment(); installGLProbe(programs,fragment);
    raster::NativeRaster native(adapter.luid); helpers::retainedDebug=native.info;
    material::status(native.info->SetMessageCountLimit(100000),"retain complete equality diagnostic D3D12 messages");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=native.info.Get();
    mesh_spatial_test::diagnosticDevice=native.device.Get(); mesh_spatial_test::diagnosticQueue=native.queue.Get();
    const auto selected=test::authored(3,1); auto original=test::collect(selected);
    const auto inputs=common::sourceInputs(files,original);
    // Keep original three source MRT formats and D24. Only the separate probe
    // attachment adds a full-precision fourth plane for the diagnostic values.
    base::GlTargets target(stock,true); glGenTextures(1,&target.colors[3]);
    glBindTexture(GL_TEXTURE_2D,target.colors[3]); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,base::side,base::side,0,GL_RGBA,GL_FLOAT,nullptr);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    stock.api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT3,GL_TEXTURE_2D,target.colors[3],0); target.count=4;
    test::require(stock.api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"diagnostic fourth float MRT retains original GL source D24");
    target.bind(); for(const auto& draw:selected.draws) programs.draw(draw,false);
    for(const auto& draw:selected.avatar) stock.draw(draw);
    const auto observedGL=target.read();
    const auto nativeResult=nativeObservation(native,std::move(original));
    const auto& observedNative=nativeResult.metadata;
    const auto glProof=common::raw(files,"gl-precutoff.f32",observedGL.planes[3].data(),sizeof(observedGL.planes[3]));
    const auto nativeProof=common::raw(files,"native-precutoff.f32",observedNative.data(),sizeof(observedNative));
    const auto nativeMaterials=material::save(files,"native-diagnostic-materials",common::image(nativeResult.materials));
    const auto& nativeShader=maskAttachmentEqualityProbeShader();
    const auto nativeShaderProof=common::raw(files,"native-diagnostic.hlsl",nativeShader.data(),nativeShader.size());
    const auto glShaderProof=common::raw(files,"gl-diagnostic.frag",fragment.data(),fragment.size());
    // A second full source pass changes only which four floating-point probe
    // lanes are observed. It does not replace any original inputs or cutoff.
    const auto positionFragment=glProbeFragment(true); installGLProbe(programs,positionFragment);
    target.bind(); for(const auto& draw:selected.draws) programs.draw(draw,false);
    for(const auto& draw:selected.avatar) stock.draw(draw);
    const auto positionGL=target.read();
    maskAttachmentEqualityPositionW=true;
    const auto positionNative=nativeObservation(native,test::collect(selected));
    const auto& positionShader=maskAttachmentEqualityProbeShader();
    const auto nativePositionShaderProof=common::raw(files,"native-position-w-diagnostic.hlsl",positionShader.data(),positionShader.size());
    const auto glPositionShaderProof=common::raw(files,"gl-position-w-diagnostic.frag",positionFragment.data(),positionFragment.size());
    maskAttachmentEqualityPositionW=false;
    const auto glPositionProof=common::raw(files,"gl-position-w.f32",positionGL.planes[3].data(),sizeof(positionGL.planes[3]));
    const auto nativePositionProof=common::raw(files,"native-position-w.f32",positionNative.metadata.data(),sizeof(positionNative.metadata));
    json::object artifacts;
    for(const char* path:{"indra/newview/tests/firedodo_impostor_mask_attachment_equality_probe.cpp",
        "indra/newview/tests/firedodo_native_impostor_alpha_mask_attachment_test.cpp",
        "indra/newview/tests/firedodo_impostor_mask_attachment_gl_test.h",
        "indra/newview/firedodo_native_grass_pipeline.h","indra/newview/firedodo_native_grass_resources.h",
        "indra/newview/firedodo_native_impostor_geometry_metadata.h","indra/newview/firedodo_native_impostor_attachment.h",
        "indra/newview/firedodo_native_impostor_atlas.h","indra/newview/firedodo_native_impostor_orientation.h",
        "indra/newview/app_settings/shaders/class1/deferred/diffuseV.glsl",
        "indra/newview/app_settings/shaders/class1/deferred/diffuseAlphaMaskF.glsl",
        "indra/newview/app_settings/shaders/class1/objects/nonindexedTextureV.glsl"}) {
        const auto bytes=vertex::read(path,4u*1024u*1024u);
        artifacts[path]=common::raw(files,"source-"+std::filesystem::path(path).filename().u8string(),bytes.data(),bytes.size());
    }
    constexpr unsigned selectedPixel=136;
    const auto messages=helpers::debugMessages(); json::array errors;
    for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR)break; errors.push_back(error); }
    const json::object report{{"schema","firedodo-impostor-mask-equality-probe-v1"},{"diagnosticOnly",true},
        {"sourceParityAccepted",false},{"fullSceneParityStatus","not-measured"},{"productionShaderChanged",false},
        {"clipBypassedOnlyInDiagnosticTranslationUnit",true},{"sourceInputs",inputs},{"sourceArtifacts",std::move(artifacts)},
        {"nativeColorInterpolation",maskAttachmentEqualityHardwareColor?"noperspective-color-over-w-times-sv-position-w":
            maskAttachmentEqualityReciprocalColor?"reciprocal-position-w-factor":
            maskAttachmentEqualityExplicitColor?"explicit-noperspective-color-over-w":"original-perspective-color"},
        {"originalGLColorInterpolation",true},{"epsilonOrCutoffClamp",false},
        {"width",base::side},{"height",base::side},{"rows","top-first"},{"components","uv.x, uv.y, sampledAlpha, interpolatedColorAlpha"},
        {"originalCutoff",.5f},{"pixel",selectedPixel},{"x",8},{"y",8},{"GL",pixel(observedGL.planes[3][selectedPixel])},
        {"native",pixel(observedNative[selectedPixel])},{"allGLPixels",glProof},{"allNativePixels",nativeProof},
        {"nativeDiagnosticMaterials",nativeMaterials},{"actualCacheGenerationCompleted",true},{"explicitDepthReadbackTransitions",true},
        {"nativeDiagnosticShader",nativeShaderProof},{"GLDiagnosticFragment",glShaderProof},
        {"positionWPass",json::object{{"GLComponents","gl_FragCoord.w, 1/gl_FragCoord.w, reciprocalProduct, originalColorAlpha"},
            {"nativeComponents",maskAttachmentEqualityHardwareColor?
                "colorOverW.a, inverseW, SV_Position.w, effectiveColorAlpha":
                "SV_Position.w, rcp(SV_Position.w), reciprocalProduct, effectiveColorAlpha"},
            {"GL",rawPixel(positionGL.planes[3][selectedPixel])},{"native",rawPixel(positionNative.metadata[selectedPixel])},
            {"allGLPixels",glPositionProof},{"allNativePixels",nativePositionProof},
            {"nativeDiagnosticShader",nativePositionShaderProof},{"GLDiagnosticFragment",glPositionShaderProof}}},
        {"samePhysicalAdapterByLuid",true},{"adapterLuidLow",adapter.luid.LowPart},{"adapterLuidHigh",adapter.luid.HighPart},
        {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",helpers::glMessages()},{"GLGetErrors",errors},
        {"GLCorrectnessIssues",helpers::glCorrectnessIssues},{"GLDriverPerformanceObservations",helpers::glDriverPerformance},
        {"GLRetentionFailure",helpers::glRetentionFailure}};
    const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true;
    helpers::retainedDebug.Reset();
    std::cout<<"MEASURE: diagnostic equality pixel136 GL="<<json::serialize(pixel(observedGL.planes[3][selectedPixel]))
        <<" native="<<json::serialize(pixel(observedNative[selectedPixel]))<<'\n';
    test::require(messages.empty()&&errors.empty()&&!helpers::glCorrectnessIssues&&!helpers::glRetentionFailure,
        "equality diagnostic retains zero graphics correctness issues");
}
}
int wmain(int argc,wchar_t** argv)
{
    try {
        mask_attachment_test::require((argc==3||argc==4)&&std::wstring(argv[1])==L"--output"&&
            (argc==3||std::wstring(argv[3])==L"--explicit-color"||std::wstring(argv[3])==L"--reciprocal-color"||
                std::wstring(argv[3])==L"--hardware-color"),
            "usage: --output <new-directory> [--explicit-color | --reciprocal-color | --hardware-color]");
        firedodo_native::maskAttachmentEqualityExplicitColor=argc==4&&std::wstring(argv[3])==L"--explicit-color";
        firedodo_native::maskAttachmentEqualityReciprocalColor=argc==4&&std::wstring(argv[3])==L"--reciprocal-color";
        firedodo_native::maskAttachmentEqualityHardwareColor=argc==4&&std::wstring(argv[3])==L"--hardware-color";
        mask_attachment_equality_probe::gpu(std::filesystem::absolute(argv[2])); return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAIL: "<<error.what()<<'\n';
        try { if(impostor_raster_gpu_test::retainedDebug)(void)impostor_raster_gpu_test::debugMessages(); } catch(...) {}
        impostor_raster_gpu_test::retainedDebug.Reset(); return 1;
    }
}
