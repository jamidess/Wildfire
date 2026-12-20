// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bounded, observational edge-rule/FP32 probe. No numerical failure is hidden,
// accepted, cropped or imported into the native renderer.
#define FIREDODO_IMPOSTOR_DEPTH_ONLY_GPU_NO_MAIN 1
#include "firedodo_impostor_depth_only_gpu_test.cpp"
#undef FIREDODO_IMPOSTOR_DEPTH_ONLY_GPU_NO_MAIN
#include "firedodo_impostor_edge_gpu_normalize_test.h"

namespace edge_rule_probe
{
namespace depth=depth_only_test;
namespace material=material_replay;
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
static unsigned cpuChecks=0;
static void require(bool value,const std::string& text) { material::demand(value,text); }
static void check(bool value,const char* text) { ++cpuChecks; require(value,text); }
static constexpr std::array<depth::Placement,4> edges{{
    {"left",-1,0,true},{"right",1,0,true},{"bottom",0,-1,true},{"top",0,1,true}
}};
static material::Fixture dyadic(unsigned width,unsigned height,const depth::Placement& edge,int deltaSubpixels)
{
    auto body=impostor_test::flatBody(.375f,false); body.state.scope=AvatarDrawScope::ImpostorGeneration;
    body.state.minimumAlpha=0; body.state.cullEnabled=false; body.pose.cloth=false;
    body.indices={{0,1,2,2,1,3}};
    body.image=frozen_pbr::texture(68001,{{.25f,.5f,.75f,1}});
    const float margin=.5f+float(deltaSubpixels)/256.f;
    float left=-.5f,right=.5f,bottom=-.5f,top=.5f;
    if(edge.x<0) left=-1.f+2.f*margin/float(width);
    if(edge.x>0) right=1.f-2.f*margin/float(width);
    if(edge.y<0) bottom=-1.f+2.f*margin/float(height);
    if(edge.y>0) top=1.f-2.f*margin/float(height);
    const std::array<std::array<float,2>,4> corners{{{{left,bottom}},{{right,bottom}},{{left,top}},{{right,top}}}};
    for(unsigned at=0;at<4;++at) {
        body.vertices[at].position={{corners[at][0],corners[at][1],0}};
        body.vertices[at].normal={{0,0,1}}; body.vertices[at].weight=0;
        body.vertices[at].clothing={{0,0,0,0}}; body.vertices[at].uv={{float(at%2),float(at/2)}};
    }
    helpers::metadata(body.pose);
    auto source=impostor_test::source({body},1,width,height); source.identity={68002,68003,1,68004};
    require(source.valid(),"dyadic one-body source is fully admitted with identity skinning and no cloth");
    std::vector<std::array<float,16>> projections;
    for(const auto& pose:source.view.matrices) {
        std::array<float,16> raw{};
        for(unsigned row=0;row<4;++row) for(unsigned lane=0;lane<4;++lane)
            raw[lane*4+row]=row==2?pose.sourceProjectionGLZ[lane]:pose.modelViewProjection[row*4+lane];
        projections.push_back(raw);
    }
    material::Fixture result; std::string diagnostic;
    require(encodeImpostorVertexWitness(source,projections,result.vertexBytes,&diagnostic),"dyadic complete source encode: "+diagnostic);
    require(decodeImpostorVertexWitness(result.vertexBytes,result.vertex,&diagnostic)&&vertex::validInput(result.vertex,diagnostic),
        "dyadic complete source decode: "+diagnostic);
    const std::vector<ImpostorMaterialRasterObservation> observations(1,ImpostorMaterialRasterObservation{1,1});
    require(encodeImpostorMaterialWitness(source,result.vertexBytes,observations,result.materialBytes,&diagnostic),
        "dyadic original material encode: "+diagnostic);
    require(decodeImpostorMaterialWitness(result.materialBytes,result.vertexBytes,result.material,&diagnostic),
        "dyadic original material decode: "+diagnostic);
    depth::bind(result); return result;
}
static material::Fixture authored(unsigned width,unsigned height,const depth::Placement& edge,int deltaSubpixels)
{
    auto source=depth::authored(width,height,edge,true);
    const unsigned axis=edge.x?0u:1u; const int sign=edge.x?edge.x:edge.y;
    const float axisExtent=float(axis?height:width);
    const float delta=-float(sign)*2.f*(float(deltaSubpixels)/256.f)/axisExtent;
    for(std::size_t at=0;at<source.vertex.matrices.size();++at) {
        auto& pose=source.vertex.matrices[at];
        for(unsigned lane=0;lane<4;++lane) {
            pose.modelViewProjection[axis*4+lane]+=delta*pose.modelViewProjection[12+lane];
            source.vertex.rawGLProjection[at][lane*4+axis]=pose.modelViewProjection[axis*4+lane];
        }
    }
    depth::bind(source); return source;
}
static json::object dyadicProof(const ImpostorVertexWitness& source)
{
    bool inputs=true,poses=true; const auto identity=std::array<float,4>{{1,0,0,0}};
    for(const auto& input:source.vertices) {
        inputs&=input.weight==0&&input.position[2]==0&&input.normal==std::array<float,3>{{0,0,1}};
        for(unsigned axis=0;axis<2;++axis) {
            const double units=double(input.position[axis])*131072.; inputs&=std::isfinite(units)&&units==std::floor(units);
        }
    }
    for(const auto& pose:source.matrices) {
        poses&=pose.body&&!pose.cloth&&pose.palette[0]==identity&&pose.palette[1]==identity&&
            pose.palette[15]==std::array<float,4>{{0,1,0,0}}&&pose.palette[16]==std::array<float,4>{{0,1,0,0}}&&
            pose.palette[30]==std::array<float,4>{{0,0,1,0}}&&pose.palette[31]==std::array<float,4>{{0,0,1,0}}&&
            pose.modelViewProjection==std::array<float,16>{{1,0,0,0,0,1,0,0,0,0,0,.375f,0,0,0,1}};
    }
    return {{"coordinateGridDenominator",131072},{"allXYExactlyRepresentable",inputs},{"identitySkinAndXYWProjection",poses},
        {"expectedClipX","original input position.x"},{"expectedClipY","original input position.y"},{"expectedClipW",1},
        {"expectedNativeClipZ",.375},{"expectedGLClipZ",-.25},{"shaderOutputsStillMeasured",true}};
}
static void cpu()
{
    const auto normalizationSource=std::string(impostor_edge_gpu_normalize::shader());
    const auto normalizationVertex=vertex::compile(normalizationSource,"vs","vs_5_0");
    const auto normalizationPixel=vertex::compile(normalizationSource,"ps","ps_5_0");
    check(normalizationVertex->GetBufferSize()>0&&normalizationPixel->GetBufferSize()>0,
        "the new GPU normalizer shaders compile before any graphics device is created");
    for(unsigned family=0;family<2;++family)
        for(const auto capturedSize:std::array<std::array<unsigned,2>,2>{{{{256,256}},{{256,512}}}})
            for(const auto& edge:edges) for(const int offset:{-1,0,1}) {
                const auto current=family?dyadic(capturedSize[0],capturedSize[1],edge,offset):authored(capturedSize[0],capturedSize[1],edge,offset);
                auto baseline=current; depth::bind(baseline,2);
                check(current.vertex.formatVersion==3&&current.vertex.nativeRasterPolicy==2&&current.vertex.nativeRasterViewport==0&&
                    baseline.vertex.formatVersion==2&&baseline.vertex.nativeRasterPolicy==0,"every bounded subpixel probe selects v3 mode2 versus original valid v2 baseline");
                check(current.vertex.indices==baseline.vertex.indices&&current.vertex.rawGLProjection==baseline.vertex.rawGLProjection,
                    "baseline and current retain all original indexed CPU geometry and exact raw GL projection words");
                if(family) {
                    const auto proof=dyadicProof(current.vertex);
                    check(proof.at("allXYExactlyRepresentable").as_bool()&&proof.at("identitySkinAndXYWProjection").as_bool(),
                        "dyadic control does not depend on inexact cloth, skin or XY projection arithmetic");
                    check(current.vertex.indices==std::vector<std::uint32_t>{0,1,2,2,1,3}&&!current.vertex.states[0].cullEnabled,
                        "dyadic authored CCW topology is explicit and culling is disabled to isolate raster fill rules");
                    for(std::size_t triangle=0;triangle<current.vertex.indices.size();triangle+=3) {
                        const auto& a=current.vertex.vertices[current.vertex.indices[triangle]].position;
                        const auto& b=current.vertex.vertices[current.vertex.indices[triangle+1]].position;
                        const auto& c=current.vertex.vertices[current.vertex.indices[triangle+2]].position;
                        const double cross=(double(b[0])-a[0])*(double(c[1])-a[1])-(double(b[1])-a[1])*(double(c[0])-a[0]);
                        check(cross>0,"each dyadic triangle has positive nonzero authored clip-XY area");
                    }
                }
            }
    std::cout<<"PASS: bounded edge-rule CPU="<<cpuChecks<<" devices=0 GLContexts=0 authoredCases=24 dyadicCases=24\n";
}
static json::object raw(raster::Files& files,const std::string& name,const std::vector<std::uint8_t>& bytes)
{ files.write(name,bytes.data(),bytes.size()); return material::proof(name,bytes); }
static std::uint64_t covered(const material::Image& image)
{
    material::finite(image); std::uint64_t result=0;
    for(const auto& pixel:image.colors[2]) result+=pixel[3]!=0; return result;
}
static json::object viewport(const ImpostorVertexWitness& source)
{
    std::array<GLint,4> observed{}; GLint precision=0,origin=0,depthMode=0; std::array<GLdouble,2> range{};
    glGetIntegerv(GL_VIEWPORT,observed.data()); glGetIntegerv(GL_SUBPIXEL_BITS,&precision);
    glGetIntegerv(GL_CLIP_ORIGIN,&origin); glGetIntegerv(GL_CLIP_DEPTH_MODE,&depthMode); glGetDoublev(GL_DEPTH_RANGE,range.data());
    require(glGetError()==GL_NO_ERROR,"observed GL viewport/subpixel/clip state without fallback");
    return {{"GLObserved",json::object{{"viewport",json::array{observed[0],observed[1],observed[2],observed[3]}},
        {"subpixelBits",precision},{"clipOrigin",origin},{"clipDepthMode",depthMode},{"depthRange",json::array{range[0],range[1]}}}},
        {"nativeRecorded",json::object{{"viewport",json::array{0,0,source.extent.width,source.extent.height}},
            {"depthRange",json::array{0,1}},{"origin","top-left"},{"provenance","unchanged material::runNative RSSetViewports source"}}}};
}
static json::object outputMetrics(const ImpostorVertexWitness& source,const vertex::Batch& gl,const vertex::Batch& native,bool isDyadic)
{
    require(vertex::validBatch(source,gl)&&vertex::validBatch(source,native),"every original TF/SO output retained once");
    json::array projected; std::uint64_t x=0,y=0,w=0,dyadicGL=0,dyadicNative=0;
    for(std::size_t at=0;at<gl.outputs.size();++at) {
        const auto& a=gl.outputs[at]; const auto& b=native.outputs[at];
        x+=vertex::bits(a.clip[0])!=vertex::bits(b.clip[0]); y+=vertex::bits(a.clip[1])!=vertex::bits(b.clip[1]);
        w+=vertex::bits(a.clip[3])!=vertex::bits(b.clip[3]);
        if(isDyadic) {
            dyadicGL+=vertex::bits(a.clip[0])!=vertex::bits(source.vertices[at].position[0])||
                vertex::bits(a.clip[1])!=vertex::bits(source.vertices[at].position[1])||a.clip[3]!=1;
            dyadicNative+=vertex::bits(b.clip[0])!=vertex::bits(source.vertices[at].position[0])||
                vertex::bits(b.clip[1])!=vertex::bits(source.vertices[at].position[1])||b.clip[3]!=1;
        }
        json::array glWords,nativeWords,glBottom,nativeTop,nativeBottom;
        for(unsigned lane=0;lane<4;++lane) { glWords.push_back(vertex::bits(a.clip[lane])); nativeWords.push_back(vertex::bits(b.clip[lane])); }
        for(unsigned axis=0;axis<2;++axis) {
            const double axisExtent=axis?source.extent.height:source.extent.width;
            const double pa=(double(a.clip[axis])/a.clip[3]*.5+.5)*axisExtent;
            const double pb=(double(b.clip[axis])/b.clip[3]*.5+.5)*axisExtent;
            glBottom.push_back(pa); nativeBottom.push_back(pb); nativeTop.push_back(axis?axisExtent-pb:pb);
        }
        projected.push_back(json::object{{"vertex",at},{"GLClipBits",std::move(glWords)},{"nativeClipBits",std::move(nativeWords)},
            {"GLBottomXY",std::move(glBottom)},{"nativeBottomXY",std::move(nativeBottom)},{"nativeTopXY",std::move(nativeTop)}});
    }
    return {{"completeVertexComparison",vertex::compare(source,gl,native)},{"rawClipXBitDifferentVertices",x},
        {"rawClipYBitDifferentVertices",y},{"rawClipWBitDifferentVertices",w},{"rawClipXYWBitIdentical",x==0&&y==0&&w==0},
        {"dyadicExpectedGLXYWFailures",isDyadic?json::value(dyadicGL):json::value(nullptr)},
        {"dyadicExpectedNativeXYWFailures",isDyadic?json::value(dyadicNative):json::value(nullptr)},
        {"allVertexViewportObservations",std::move(projected)},
        {"viewportArithmeticMeaning","double projection of original shader words; diagnostic, not a hardware raster or subpixel claim"},
        {"shaderContextScope","stock TF link and native point-GS SO are separate diagnostic contexts; raster uses unchanged stock full material program and production triangle GS"}};
}
static json::object mirrorControl(raster::Files& files,raster::NativeRaster& native,const material::Fixture& current,const material::Image& reference)
{
    auto mirror=current;
    for(std::size_t at=0;at<mirror.vertex.matrices.size();++at) {
        auto& pose=mirror.vertex.matrices[at]; for(unsigned lane=0;lane<4;++lane) {
            pose.modelViewProjection[4+lane]=-pose.modelViewProjection[4+lane];
            mirror.vertex.rawGLProjection[at][lane*4+1]=pose.modelViewProjection[4+lane];
        }
        auto& state=mirror.vertex.states[at]; if(state.cullEnabled) state.frontFace=state.frontFace==GL_CCW?GL_CW:GL_CCW;
    }
    depth::bind(mirror); AvatarSnapshot avatar; std::string diagnostic;
    require(rehydrateImpostorMaterialAvatar(mirror.material,mirror.vertex,avatar,&diagnostic),"test-only mirrored native source: "+diagnostic);
    const auto normalized=impostor_edge_gpu_normalize::run(native,mirror.vertex,avatar,true);
    require(covered(normalized.rawMirror)>0&&covered(normalized.normalized)>0,
        "mirrored and GPU-normalized source must each rasterize positive real coverage; clear targets cannot certify a control");
    return {{"diagnosticOnly",true},{"productionChange",false},{"pixelBias",0},{"cpuOrientationRestoration",false},{"gpuOrientationRestoration",true},
        {"rowPermutation","restored[y,x]=original[height-1-y,x] for every pixel and every plane"},
        {"bijective",true},{"croppedPixels",0},{"excludedPixels",0},{"parityAccepted",false},
        {"inputVertex",raw(files,"mirror-vertex-inputs.bin",mirror.vertexBytes)},
        {"inputMaterial",raw(files,"mirror-material-inputs.bin",mirror.materialBytes)},
        {"constants",raw(files,"mirror-constants.bin",vertex::constants(mirror.vertex))},
        {"nativeMirrored",material::save(files,"mirror-native",normalized.rawMirror)},
        {"nativeRowsRestored",material::save(files,"mirror-native-restored",normalized.normalized)},
        {"GLShaderVsRestoredMirror",material::compare(reference,normalized.normalized)}};
}
struct VertexObservation { std::vector<std::uint8_t> input; vertex::Batch gl,native; json::object metadata; };
static VertexObservation observeVertices(const material::Fixture& source,const LUID& luid)
{
    VertexObservation result; result.input=source.vertexBytes;
    { vertex::GLReplay oracle; result.gl=oracle.run(source.vertex); }
    // nativeRun enables the debug layer before creating its private device.
    // This complete prepass runs while no outer material D3D device exists.
    result.native=vertex::nativeRun(source.vertex,luid,result.metadata); return result;
}
static json::object runCase(raster::Files& files,material::GLMaterial& gl,raster::NativeRaster& native,
    const VertexObservation& outputs,
    const material::Fixture& current,const char* family,const depth::Placement& edge,int offset)
{
    auto baseline=current; depth::bind(baseline,2); AvatarSnapshot currentAvatar,baselineAvatar; std::string diagnostic;
    require(rehydrateImpostorMaterialAvatar(current.material,current.vertex,currentAvatar,&diagnostic),"current source: "+diagnostic);
    require(rehydrateImpostorMaterialAvatar(baseline.material,baseline.vertex,baselineAvatar,&diagnostic),"baseline source: "+diagnostic);
    require(outputs.input==current.vertexBytes,"pre-device TF/SO pass binds exactly the later material raster input bytes");
    const auto& glOutput=outputs.gl; const auto& nativeOutput=outputs.native;
    std::vector<float> actualDepth; const auto legacy=gl.run(current.vertex,current.material,true,&actualDepth);
    const auto observedViewport=viewport(current.vertex); auto shader=legacy; shader.depth=std::move(actualDepth);
    const auto oldImage=material::runNative(native,baseline.vertex,baselineAvatar,true);
    const auto newImage=material::runNative(native,current.vertex,currentAvatar,true);
    require(covered(shader)>0&&covered(legacy)>0&&covered(oldImage)>0&&covered(newImage)>0,
        "GL and both native variants must each rasterize positive real coverage; empty images cannot classify edge behavior");
    const bool isDyadic=std::string(family)=="dyadic"; const auto newComparison=material::compare(shader,newImage);
    json::object report{{"schema","firedodo-impostor-edge-rule-case-v1"},{"diagnosticOnly",true},{"sourceParityAccepted",false},
        {"fullSceneParityStatus","not-measured"},{"technicalStatus","complete"},{"family",family},{"edge",edge.name},
        {"deltaSubpixels",offset},{"subpixelsPerPixel",256},{"marginPixels",.5+double(offset)/256.},
        {"width",current.vertex.extent.width},{"height",current.vertex.extent.height},{"diffuseFormat","RGBA32F"},
        {"numericalStatus",depth::passed(newComparison)?"pass":"fail-retained"},{"originalTolerancesRetained",true},
        {"allOriginalPixelsCompared",true},{"croppedPixels",0},{"excludedPixels",0},{"GLImageImports",0},{"renderedImageInputs",0},
        {"inputCurrentVertex",raw(files,"current-vertex-inputs.bin",current.vertexBytes)},
        {"inputCurrentMaterial",raw(files,"current-material-inputs.bin",current.materialBytes)},
        {"inputBaselineVertex",raw(files,"baseline-vertex-inputs.bin",baseline.vertexBytes)},
        {"inputBaselineMaterial",raw(files,"baseline-material-inputs.bin",baseline.materialBytes)},
        {"currentConstants",raw(files,"current-constants.bin",vertex::constants(current.vertex))},
        {"baselineConstants",raw(files,"baseline-constants.bin",vertex::constants(baseline.vertex))},
        {"GLTF",raw(files,"gl-tf.f32",vertex::outputBytes(glOutput))},{"nativeSO",raw(files,"native-so.f32",vertex::outputBytes(nativeOutput))},
        {"vertexOutputStorage","packed9f little-endian originalvertex order: clip4,normal3,uv2; rawGLZ retained"},
        {"vertices",current.vertex.vertices.size()},{"draws",current.vertex.draws.size()},{"indices",current.vertex.indices.size()},
        {"currentVertexFormatVersion",3},{"currentNativeRasterPolicy",2},{"baselineVertexFormatVersion",2},{"baselineNativeRasterPolicy",0},
        {"viewport",observedViewport},{"vertexOutputs",outputMetrics(current.vertex,glOutput,nativeOutput,isDyadic)},
        {"nativeSOMetadata",outputs.metadata},{"dyadicProof",isDyadic?json::value(dyadicProof(current.vertex)):json::value(nullptr)},
        {"baselineActualGLShaderComparison",material::compare(shader,oldImage)},{"currentActualGLShaderComparison",newComparison},
        {"currentVersusBaseline",material::compare(oldImage,newImage)},{"GLShaderVersusLegacyExport",material::compare(shader,legacy)},
        {"images",json::object{{"GLShader",material::save(files,"gl-shader",shader)},{"GLLegacy",material::save(files,"gl-legacy",legacy)},
            {"baselineNative",material::save(files,"baseline-native",oldImage)},{"currentNative",material::save(files,"current-native",newImage)}}}};
    if(isDyadic&&offset==0) report["mirrorYControl"]=mirrorControl(files,native,current,shader);
    else report["mirrorYControl"]=nullptr;
    const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true; return report;
}
static void gpu(const std::filesystem::path& output)
{
    raster::Files files(output); vertex::GLContext context; vertex::GLReplay identity;
    auto callback=vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback"); callback(helpers::observeGL,nullptr);
    glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    // Finish and release every private SO device before constructing the
    // reusable material device; never enable a debug layer over a live device.
    std::vector<VertexObservation> vertexObservations; vertexObservations.reserve(48);
    for(unsigned family=0;family<2;++family)
        for(const auto capturedSize:std::array<std::array<unsigned,2>,2>{{{{256,256}},{{256,512}}}})
            for(const auto& edge:edges) for(const int offset:{-1,0,1}) {
                const auto source=family?dyadic(capturedSize[0],capturedSize[1],edge,offset):authored(capturedSize[0],capturedSize[1],edge,offset);
                vertexObservations.push_back(observeVertices(source,identity.luid));
            }
    impostor_test::Oracle stock; material::GLMaterial gl(stock); raster::NativeRaster native(identity.luid);
    material::status(native.info->SetMessageCountLimit(100000),"retain every native material diagnostic"); helpers::retainedDebug=native.info;
    json::array cases; std::uint64_t failedNumericalCases=0; std::size_t observation=0;
    for(unsigned family=0;family<2;++family)
        for(const auto capturedSize:std::array<std::array<unsigned,2>,2>{{{{256,256}},{{256,512}}}})
            for(const auto& edge:edges) for(const int offset:{-1,0,1}) {
                const char* kind=family?"dyadic":"authored"; const char* suffix=offset<0?"minus1":offset>0?"plus1":"zero";
                const std::string name=std::string(kind)+"-"+std::to_string(capturedSize[0])+"x"+std::to_string(capturedSize[1])+"-"+edge.name+"-offset"+suffix;
                const auto source=family?dyadic(capturedSize[0],capturedSize[1],edge,offset):authored(capturedSize[0],capturedSize[1],edge,offset);
                raster::Files caseFiles(output/std::filesystem::u8path(name));
                require(observation<vertexObservations.size(),"bounded complete pre-device vertex observations");
                const auto report=runCase(caseFiles,gl,native,vertexObservations[observation++],source,kind,edge,offset);
                failedNumericalCases+=report.at("numericalStatus").as_string()!="pass";
                const auto bytes=vertex::read(output/std::filesystem::u8path(name)/"report.json",2u*1024u*1024u);
                cases.push_back(json::object{{"name",name},{"family",kind},{"edge",edge.name},{"width",capturedSize[0]},{"height",capturedSize[1]},
                    {"deltaSubpixels",offset},{"report",material::proof(name+"/report.json",bytes)},{"numericalStatus",report.at("numericalStatus")}});
                std::cout<<"MEASURE edge-rule "<<name<<" "<<report.at("numericalStatus").as_string()<<'\n';
            }
    const auto messages=helpers::debugMessages(); json::array errors;
    for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR) break; errors.push_back(error); if(at==63) helpers::glRetentionFailure=true; }
    const bool technical=messages.empty()&&helpers::glCorrectnessIssues==0&&!helpers::glRetentionFailure&&errors.empty();
    json::object sourceFiles;
    for(const auto* name:{"class1/avatar/avatarSkinV.glsl","class1/deferred/avatarV.glsl","class1/deferred/diffuseNoColorV.glsl",
        "class1/deferred/globalF.glsl","class1/deferred/deferredUtil.glsl","class1/deferred/avatarF.glsl","class1/deferred/diffuseAlphaMaskNoColorF.glsl"}) {
        const auto bytes=vertex::read(std::filesystem::path("indra/newview/app_settings/shaders")/name,1024u*1024u);
        const std::string stored="stock-"+std::filesystem::path(name).filename().u8string(); sourceFiles[name]=raw(files,stored,bytes);
    }
    json::object nativeShaders;
    for(const auto& item:std::array<std::pair<const char*,std::string>,3>{{{"canonical-avatar.hlsl",nativeAvatarShader()},
        {"production-triangle-gs.hlsl",nativeImpostorAvatarRasterGeometryShader()},
        {"production-point-gs.hlsl",nativeImpostorAvatarRasterGeometryShader(true)}}}) {
        const std::vector<std::uint8_t> bytes(item.second.begin(),item.second.end()); nativeShaders[item.first]=raw(files,item.first,bytes);
    }
    const auto sourceBytes=vertex::read("indra/newview/tests/firedodo_impostor_edge_rule_probe.cpp",1024u*1024u);
    const auto factoryBytes=vertex::read("indra/newview/tests/firedodo_impostor_depth_only_gpu_test.cpp",1024u*1024u);
    const auto normalizeBytes=vertex::read("indra/newview/tests/firedodo_impostor_edge_gpu_normalize_test.h",1024u*1024u);
    const std::string normalizeShader=impostor_edge_gpu_normalize::shader();
    const std::vector<std::uint8_t> normalizeShaderBytes(normalizeShader.begin(),normalizeShader.end());
    const auto helperBytes=vertex::read("indra/newview/firedodo_gl_shader_depth_readback.h",1024u*1024u);
    const json::object report{{"schema","firedodo-impostor-edge-rule-probe-v1"},{"technicalStatus",technical?"complete":"failed"},
        {"diagnosticOnly",true},{"sourceParityAccepted",false},{"fullSceneParityStatus","not-measured"},
        {"observedNumericallyFailingCases",failedNumericalCases},{"caseCount",cases.size()},{"cases",std::move(cases)},
        {"families",json::array{"authored","dyadic"}},{"marginsPixels",json::array{.5-1./256.,.5,.5+1./256.}},
        {"originalTolerancesRetained",true},{"allOriginalPixelsCompared",true},{"croppedPixels",0},{"excludedPixels",0},
        {"GLImageImports",0},{"renderedImageInputs",0},{"samePhysicalAdapterByLuid",true},
        {"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
        {"stockGLShaderFiles",std::move(sourceFiles)},{"nativeShaders",std::move(nativeShaders)},
        {"probeSource",raw(files,"probe-source.cpp",sourceBytes)},{"authoredFactorySource",raw(files,"authored-factory.cpp",factoryBytes)},
        {"gpuNormalizerSource",raw(files,"gpu-normalizer-source.h",normalizeBytes)},
        {"gpuNormalizerShader",raw(files,"gpu-normalizer.hlsl",normalizeShaderBytes)},
        {"allSOPrecedesMaterialDeviceCreation",true},
        {"GLShaderDepthHelper",raw(files,"firedodo_gl_shader_depth_readback.h",helperBytes)},
        {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",helpers::glMessages()},{"GLGetErrors",errors},
        {"GLCorrectnessIssues",helpers::glCorrectnessIssues},{"GLDriverPerformanceObservations",helpers::glDriverPerformance},
        {"GLNotifications",helpers::glOtherNotifications},{"GLRetentionFailure",helpers::glRetentionFailure},
        {"exitPolicy","zero only for complete technical observation; numerical failures retained and never accepted"}};
    const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true; helpers::retainedDebug.Reset();
    require(technical,"edge-rule probe requires zero D3D warnings/errors and zero GL correctness issues");
    std::cout<<"COMPLETE:48 bounded edge-rule observations; numerical failures retained="<<failedNumericalCases<<"; source parity not accepted\n";
}
}
#ifndef FIREDODO_IMPOSTOR_EDGE_RULE_PROBE_NO_MAIN
int wmain(int argc,wchar_t** argv)
{
    try {
        if(argc==2&&std::wstring(argv[1])==L"--cpu-only") { edge_rule_probe::cpu(); return 0; }
        edge_rule_probe::require(argc==3&&std::wstring(argv[1])==L"--output","usage: --cpu-only | --output <new-directory>");
        edge_rule_probe::cpu(); edge_rule_probe::gpu(std::filesystem::absolute(argv[2])); return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAIL: "<<error.what()<<'\n';
        try { if(impostor_raster_gpu_test::retainedDebug) (void)impostor_raster_gpu_test::debugMessages(); } catch(...) {}
        impostor_raster_gpu_test::retainedDebug.Reset(); return 1;
    }
}
#endif // FIREDODO_IMPOSTOR_EDGE_RULE_PROBE_NO_MAIN
