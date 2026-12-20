// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Authored clipping regressions for the production source-only late-Z branch.
// Every input is freshly encoded CPU data. No rendered image enters D3D12.
#define FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN 1
#include "firedodo_impostor_material_replay_test.cpp"
#undef FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN
#include <cfloat>

namespace depth_only_test
{
namespace material=material_replay;
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
static unsigned checks=0;
static void require(bool value,const std::string& text) { material::demand(value,text); }
static void check(bool value,const char* text) { ++checks; require(value,text); }
struct Placement { const char* name; int x,y; bool margin; };
static constexpr std::array<Placement,12> placements{{
    {"left",-1,0,false},{"right",1,0,false},{"bottom",0,-1,false},{"top",0,1,false},
    {"left-bottom",-1,-1,false},{"left-top",-1,1,false},{"right-bottom",1,-1,false},{"right-top",1,1,false},
    {"left-margin",-1,0,true},{"right-margin",1,0,true},{"bottom-margin",0,-1,true},{"top-margin",0,1,true}
}};
static ImpostorAvatarRasterSelection selection(const ImpostorVertexWitness& source)
{
    return selectImpostorAvatarRaster(source.vertices,source.draws,source.states,source.matrices,
        source.indices,source.extent.width,source.extent.height);
}
static void bind(material::Fixture& source,std::uint32_t version=3)
{
    require(version==2||version==3,"authored input explicitly declares old v2 baseline or new v3 selection");
    source.vertex.formatVersion=version;
    const auto selected=selection(source.vertex);
    source.vertex.nativeRasterViewport=selected.viewport;
    source.vertex.nativeRasterPolicy=version==2?(selected.viewport?1u:0u):static_cast<unsigned>(selected.mode);
    std::string diagnostic;
    require(encodeImpostorVertexWitness(source.vertex,source.vertexBytes,&diagnostic),"authored v3 encode: "+diagnostic);
    ImpostorVertexWitness decoded;
    require(decodeImpostorVertexWitness(source.vertexBytes,decoded,&diagnostic)&&vertex::validInput(decoded,diagnostic),
        "authored v3 independent decoder: "+diagnostic);
    source.vertex=std::move(decoded);
    source.material.vertexWitnessBytes=source.vertexBytes.size();
    source.material.vertexWitnessFNV64=vertex::wire::hash(source.vertexBytes,source.vertexBytes.size());
    source.material.extent=source.vertex.extent;
    require(encodeImpostorMaterialWitness(source.material,source.vertexBytes,source.materialBytes,&diagnostic),
        "fresh material binding to complete v3 vertex payload: "+diagnostic);
    ImpostorMaterialWitness decodedMaterial;
    require(decodeImpostorMaterialWitness(source.materialBytes,source.vertexBytes,decodedMaterial,&diagnostic),
        "fresh authored material decode: "+diagnostic);
    source.material=std::move(decodedMaterial);
}
static material::Fixture authored(unsigned width,unsigned height,const Placement& placement,bool halfPixelTie=false)
{
    auto source=material::fixture(width,height);
    // Fit every original draw to the same central clip rectangle using only
    // authored projection rows. Original vertices, order, indices, palettes,
    // cloth inputs, UVs, states, mip bytes and texture bindings survive.
    for(std::size_t at=0;at<source.vertex.draws.size();++at) {
        const auto& draw=source.vertex.draws[at]; auto& pose=source.vertex.matrices[at];
        std::array<float,2> low{{FLT_MAX,FLT_MAX}},high{{-FLT_MAX,-FLT_MAX}};
        for(std::size_t index=draw.firstVertex;index<std::size_t(draw.firstVertex)+draw.vertexCount;++index) {
            std::array<float,3> position{};
            require(validAvatarTransformedVertex(source.vertex.vertices[index],pose,&position),"authored transformed input remains defined");
            const std::array<float,4> p{{position[0],position[1],position[2],1}};
            float w=0; for(unsigned lane=0;lane<4;++lane) w+=pose.modelViewProjection[12+lane]*p[lane];
            require(w==1.f,"authored clipping factory retains positive affine W=1");
            for(unsigned axis=0;axis<2;++axis) {
                float value=0; for(unsigned lane=0;lane<4;++lane) value+=pose.modelViewProjection[axis*4+lane]*p[lane];
                low[axis]=std::min(low[axis],value); high[axis]=std::max(high[axis],value);
            }
        }
        for(unsigned axis=0;axis<2;++axis) {
            require(high[axis]>low[axis],"nondegenerate authored projection extent");
            const auto sign=axis?placement.y:placement.x;
            const float axisExtent=static_cast<float>(axis?height:width);
            // Primary cases remain within the full-pixel eligibility guard,
            // at .75 pixel from the edge. Exact .5-pixel raster fill-rule ties
            // are retained separately as complete old/new baseline controls.
            const float marginWords=halfPixelTie?1.f:1.5f;
            const float shift=sign*(placement.margin?(.35f-marginWords/axisExtent):.55f);
            const float scale=1.3f/(high[axis]-low[axis]);
            const float offset=shift-.65f-scale*low[axis];
            for(unsigned lane=0;lane<4;++lane)
                pose.modelViewProjection[axis*4+lane]=pose.modelViewProjection[axis*4+lane]*scale+pose.modelViewProjection[12+lane]*offset;
        }
        // Exercise interpolated D24 rather than only constant-Z triangles.
        // Keep exact owned GL words and derive native Z with the production
        // forward conversion, preserving the unchanged relative-Z guard.
        pose.sourceProjectionGLZ[0]+=.125f; pose.sourceProjectionGLZ[1]+=.0625f;
        for(unsigned lane=0;lane<4;++lane)
            pose.modelViewProjection[8+lane]=.5f*(pose.sourceProjectionGLZ[lane]+pose.modelViewProjection[12+lane]);
        for(unsigned row=0;row<4;++row) for(unsigned lane=0;lane<4;++lane)
            source.vertex.rawGLProjection[at][lane*4+row]=row==2?pose.sourceProjectionGLZ[lane]:pose.modelViewProjection[row*4+lane];
    }
    bind(source); return source;
}
static AvatarFrameView view(const ImpostorVertexWitness& source)
{
    AvatarFrameView result; result.width=source.extent.width; result.height=source.extent.height;
    result.matrices=source.matrices; return result;
}
static void cpu()
{
    for(const auto capturedSize:std::array<std::array<unsigned,2>,2>{{{{256,256}},{{256,512}}}}) {
        const auto original=material::fixture(capturedSize[0],capturedSize[1]);
        for(const auto& placement:placements) {
            const auto source=authored(capturedSize[0],capturedSize[1],placement); const auto selected=selection(source.vertex);
            check(selected.mode==ImpostorAvatarRasterMode::DepthOnly&&selected.viewport==0&&selected.constantFlag()==-1.f,
                "each clipped or .75-pixel-margin body/rigid source selects depth-only, never XY snapping");
            check(source.vertex.formatVersion==3&&source.vertex.nativeRasterPolicy==2&&source.vertex.nativeRasterViewport==0,
                "fresh v3 evidence identifies the typed late-Z-only branch");
            check(source.vertex.vertices.size()==original.vertex.vertices.size()&&source.vertex.indices==original.vertex.indices&&
                std::memcmp(source.vertex.vertices.data(),original.vertex.vertices.data(),source.vertex.vertices.size()*sizeof(AvatarVertex))==0,
                "every original authored vertex and index is retained in unchanged order");
            check(json::serialize(material::textureProofs(source.material))==json::serialize(material::textureProofs(original.material)),
                "all original material mips and bindings survive projection-only authorship");
            std::string diagnostic; AvatarSnapshot avatar;
            check(rehydrateImpostorMaterialAvatar(source.material,source.vertex,avatar,&diagnostic),"v3 body/rigid materials rehydrate without repair");
            const auto snapshotSelection=selectImpostorAvatarRaster(avatar,view(source.vertex));
            check(snapshotSelection.mode==selected.mode&&snapshotSelection.viewport==selected.viewport,
                "production snapshot selector agrees with the complete diagnostic input selector");
            const auto constants=vertex::constants(source.vertex);
            for(std::size_t at=0;at<source.vertex.draws.size();++at) {
                const auto& pose=source.vertex.matrices[at]; std::array<float,AvatarGraphicsPipeline::constantWords> words{};
                words.fill(42.f); const auto before=words; applyImpostorAvatarRasterConstants(pose,selected,words);
                check(words[39]==-1.f&&std::memcmp(words.data()+8,pose.sourceProjectionGLZ.data(),16)==0,
                    "typed depth-only CB restores only the exact owned GL-Z row and flag");
                for(unsigned row:{0u,1u,3u}) check(std::memcmp(words.data()+row*4,pose.modelViewProjection.data()+row*4,16)==0,
                    "typed depth-only constants retain native clip X/Y/W rows bit for bit");
                check(std::equal(words.begin()+16,words.begin()+39,before.begin()+16)&&std::equal(words.begin()+40,words.end(),before.begin()+40),
                    "typed depth-only constants retain every non-projection material/palette word");
                std::array<float,AvatarGraphicsPipeline::constantWords> uploaded{};
                std::memcpy(uploaded.data(),constants.data()+at*AvatarGraphicsPipeline::constantStride,sizeof(uploaded));
                check(uploaded[39]==-1.f&&std::memcmp(uploaded.data()+8,pose.sourceProjectionGLZ.data(),16)==0,
                    "actual shared production replay upload consumes v3 depth-only rather than baseline");
                words.fill(42.f); applyImpostorAvatarRasterConstants(pose,-1.f,words);
                check(words[39]==0&&std::memcmp(words.data(),pose.modelViewProjection.data(),64)==0,
                    "legacy float API continues to reject a negative flag");
            }
            auto changed=source.vertex; changed.matrices.back().sourceRasterSubpixelBits=0;
            check(selection(changed).mode==ImpostorAvatarRasterMode::Disabled,"unknown raster precision retains baseline");
            changed=source.vertex; changed.matrices.back().hasSourceProjectionGLZ=false;
            check(selection(changed).mode==ImpostorAvatarRasterMode::Disabled,"missing original GL row retains baseline");
            changed=source.vertex; changed.indices.back()=static_cast<std::uint32_t>(changed.vertices.size());
            check(selection(changed).mode==ImpostorAvatarRasterMode::Disabled,"late bad index cannot promote an earlier XY violation to depth-only");
            changed=source.vertex; changed.vertices.back().position[0]=std::numeric_limits<float>::quiet_NaN();
            check(selection(changed).mode==ImpostorAvatarRasterMode::Disabled,"late nonfinite vertex cannot promote an earlier XY violation to depth-only");
            changed=source.vertex; changed.states[0].scope=AvatarDrawScope::MainOpaque;
            check(selection(changed).mode==ImpostorAvatarRasterMode::Disabled,"mixed Main/source scope retains baseline");
            changed=source.vertex; for(auto& state:changed.states) { state.scope=AvatarDrawScope::MainOpaque; state.transparentBody=false; }
            check(selection(changed).mode==ImpostorAvatarRasterMode::Disabled,"Main geometry never selects a source-only adjustment");
            for(const float w:{0.f,-1.f}) {
                changed=source.vertex; auto& pose=changed.matrices.back(); pose.modelViewProjection[15]=w;
                for(unsigned lane=0;lane<4;++lane) pose.modelViewProjection[8+lane]=.5f*(pose.sourceProjectionGLZ[lane]+pose.modelViewProjection[12+lane]);
                check(selection(changed).mode==ImpostorAvatarRasterMode::Disabled,"nonpositive W retains baseline");
            }
            for(const float z:{0.f,1.f}) {
                changed=source.vertex; auto& pose=changed.matrices.back(); pose.sourceProjectionGLZ={{0,0,0,2*z-1}};
                for(unsigned lane=0;lane<4;++lane) pose.modelViewProjection[8+lane]=.5f*(pose.sourceProjectionGLZ[lane]+pose.modelViewProjection[12+lane]);
                check(selection(changed).mode==ImpostorAvatarRasterMode::Disabled,"unsafe relative near/far Z guard retains baseline");
            }
        }
        for(const auto& placement:std::array<Placement,2>{{{"bottom-half-pixel",0,-1,true},{"top-half-pixel",0,1,true}}}) {
            const auto current=authored(capturedSize[0],capturedSize[1],placement,true); auto baseline=current; bind(baseline,2);
            check(current.vertex.formatVersion==3&&current.vertex.nativeRasterPolicy==2&&current.vertex.nativeRasterViewport==0&&
                baseline.vertex.formatVersion==2&&baseline.vertex.nativeRasterPolicy==0&&baseline.vertex.nativeRasterViewport==0,
                "exact half-pixel controls bind both valid original v2 baseline and typed v3 late-Z policy");
            check(current.vertex.indices==baseline.vertex.indices&&current.vertex.vertices.size()==baseline.vertex.vertices.size()&&
                std::memcmp(current.vertex.vertices.data(),baseline.vertex.vertices.data(),current.vertex.vertices.size()*sizeof(AvatarVertex))==0&&
                current.vertex.rawGLProjection==baseline.vertex.rawGLProjection,
                "half-pixel baseline and current inputs retain every CPU vertex/index/raw GL projection word");
            const auto oldConstants=vertex::constants(baseline.vertex),newConstants=vertex::constants(current.vertex);
            for(std::size_t at=0;at<current.vertex.draws.size();++at) {
                float oldFlag=0,newFlag=0; std::memcpy(&oldFlag,oldConstants.data()+at*AvatarGraphicsPipeline::constantStride+39*4,4);
                std::memcpy(&newFlag,newConstants.data()+at*AvatarGraphicsPipeline::constantStride+39*4,4);
                check(oldFlag==0&&newFlag==-1.f,"half-pixel original baseline and current production uploads cannot silently share a policy");
            }
        }
    }
    std::cout<<"PASS: authored depth-only CPU="<<checks<<" devices=0 GLContexts=0\n";
}
static bool passed(const json::object& report)
{
    if(raster::integer(report.at("coverageMismatches"))||raster::integer(report.at("depthMismatchPixels"))) return false;
    for(const auto& value:report.at("colorMismatchPixels").as_array()) if(raster::integer(value)) return false;
    return true;
}
static json::object saveCase(raster::Files& files,material::GLMaterial& gl,raster::NativeRaster& native,const material::Fixture& source)
{
    std::string diagnostic; AvatarSnapshot avatar;
    require(rehydrateImpostorMaterialAvatar(source.material,source.vertex,avatar,&diagnostic),"complete authored production snapshot: "+diagnostic);
    const auto selected=selectImpostorAvatarRaster(avatar,view(source.vertex));
    require(selected.mode==ImpostorAvatarRasterMode::DepthOnly&&selected.viewport==0,"GPU source must select actual typed depth-only branch");
    files.write("source-vertex-inputs.bin",source.vertexBytes.data(),source.vertexBytes.size());
    files.write("source-material-inputs.bin",source.materialBytes.data(),source.materialBytes.size());
    json::array formats; bool numerical=true;
    for(const bool floating:{false,true}) {
        std::vector<float> actualDepth;
        const auto legacy=gl.run(source.vertex,source.material,floating,&actualDepth);
        const auto nativeImage=material::runNative(native,source.vertex,avatar,floating);
        auto shader=legacy; shader.depth=std::move(actualDepth);
        const auto comparison=material::compare(shader,nativeImage); numerical&=passed(comparison);
        const std::string stem=floating?"fp32":"rgba8";
        formats.push_back(json::object{{"format",floating?"RGBA32F":"RGBA8"},{"actualGLShaderComparison",comparison},
            {"legacyGLFloatComparison",material::compare(legacy,nativeImage)},
            {"GLShaderVersusLegacyExport",material::compare(shader,legacy)},
            {"images",json::object{{"GLShader",material::save(files,stem+"-gl-shader",shader)},
                {"GLLegacy",material::save(files,stem+"-gl-legacy",legacy)},{"native",material::save(files,stem+"-native",nativeImage)}}}});
    }
    const json::object report{{"schema","firedodo-impostor-depth-only-gpu-case-v1"},{"diagnosticOnly",true},{"liveCapture",false},
        {"fullSceneParityStatus","not-measured"},{"parityAccepted",false},{"numericalStatus",numerical?"pass":"fail"},
        {"width",source.vertex.extent.width},{"height",source.vertex.extent.height},{"nativeRasterPolicy",source.vertex.nativeRasterPolicy},
        {"nativeRasterViewport",source.vertex.nativeRasterViewport},{"productionSelectionMode",static_cast<unsigned>(selected.mode)},
        {"productionSelectionFlag",selected.constantFlag()},{"vertexFormatVersion",source.vertex.formatVersion},
        {"inputVertex",material::proof("source-vertex-inputs.bin",source.vertexBytes)},
        {"inputMaterial",material::proof("source-material-inputs.bin",source.materialBytes)},
        {"materialProvenance",material::textureProofs(source.material)},{"draws",source.vertex.draws.size()},
        {"vertices",source.vertex.vertices.size()},{"indices",source.vertex.indices.size()},
        {"GLDepthReference","actual-GL-texelFetch-D24-to-private-R32F"},{"allOriginalPixelsCompared",true},
        {"GLImageImports",0},{"renderedImageInputs",0},{"terminalAlphaMask",false},{"attachmentGeometry",false},{"postLighting",false},
        {"tolerancesChanged",false},{"primaryMarginPixels",.75},{"formats",std::move(formats)}};
    const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true;
    return report;
}
static json::object saveHalfPixelControl(raster::Files& files,material::GLMaterial& gl,raster::NativeRaster& native,
    const material::Fixture& current)
{
    auto baseline=current; bind(baseline,2); std::string diagnostic; AvatarSnapshot currentAvatar,baselineAvatar;
    require(rehydrateImpostorMaterialAvatar(current.material,current.vertex,currentAvatar,&diagnostic),"current half-pixel snapshot: "+diagnostic);
    require(rehydrateImpostorMaterialAvatar(baseline.material,baseline.vertex,baselineAvatar,&diagnostic),"old half-pixel snapshot: "+diagnostic);
    files.write("current-vertex-inputs.bin",current.vertexBytes.data(),current.vertexBytes.size());
    files.write("current-material-inputs.bin",current.materialBytes.data(),current.materialBytes.size());
    files.write("baseline-vertex-inputs.bin",baseline.vertexBytes.data(),baseline.vertexBytes.size());
    files.write("baseline-material-inputs.bin",baseline.materialBytes.data(),baseline.materialBytes.size());
    json::array formats; bool regression=true,sourceParity=true;
    for(const bool floating:{false,true}) {
        std::vector<float> actualDepth; const auto legacy=gl.run(current.vertex,current.material,floating,&actualDepth);
        auto shader=legacy; shader.depth=std::move(actualDepth);
        const auto oldImage=material::runNative(native,baseline.vertex,baselineAvatar,floating);
        const auto newImage=material::runNative(native,current.vertex,currentAvatar,floating);
        const auto oldComparison=material::compare(shader,oldImage),newComparison=material::compare(shader,newImage);
        sourceParity&=passed(newComparison);
        const auto delta=material::compare(oldImage,newImage); bool sameColors=true;
        for(const auto& different:delta.at("colorBitDifferentPixels").as_array()) sameColors&=raster::integer(different)==0;
        std::uint64_t introduced=0,worsened=0; double maximumIncrease=0;
        const float bound=2.f/16777215.f;
        for(std::size_t pixel=0;pixel<shader.depth.size();++pixel) {
            const float oldError=std::abs(shader.depth[pixel]-oldImage.depth[pixel]);
            const float newError=std::abs(shader.depth[pixel]-newImage.depth[pixel]);
            introduced+=newError>bound&&oldError<=bound;
            worsened+=newError>oldError&&newError-oldError>bound;
            maximumIncrease=std::max(maximumIncrease,double(newError)-double(oldError));
        }
        const bool originalTieRetained=raster::integer(oldComparison.at("coverageMismatches"))==166&&
            raster::integer(newComparison.at("coverageMismatches"))==166;
        const bool currentPass=originalTieRetained&&sameColors&&raster::integer(delta.at("coverageMismatches"))==0&&
            raster::integer(delta.at("depthMismatchPixels"))==0&&introduced==0&&worsened==0;
        regression&=currentPass; const std::string stem=floating?"fp32":"rgba8";
        formats.push_back(json::object{{"format",floating?"RGBA32F":"RGBA8"},{"regressionStatus",currentPass?"pass":"fail"},
            {"originalGLSourceParityStatus",passed(newComparison)?"pass":"fail"},
            {"baselineGLSourceParityStatus",passed(oldComparison)?"pass":"fail"},{"originalTieCoverageFailuresRetained",originalTieRetained},
            {"baselineActualGLShaderComparison",oldComparison},{"currentActualGLShaderComparison",newComparison},
            {"currentVersusBaseline",delta},{"allColorWordsBitIdentical",sameColors},
            {"newOriginalBoundDepthFailures",introduced},{"depthErrorIncreasesAboveOriginalBound",worsened},
            {"depthErrorIncreaseMaxSteps",maximumIncrease*16777215.},{"allOriginalPixelsCompared",true},
            {"images",json::object{{"GLShader",material::save(files,stem+"-gl-shader",shader)},
                {"GLLegacy",material::save(files,stem+"-gl-legacy",legacy)},
                {"baselineNative",material::save(files,stem+"-baseline",oldImage)},
                {"currentNative",material::save(files,stem+"-current",newImage)}}}});
    }
    const json::object report{{"schema","firedodo-impostor-half-pixel-baseline-control-v1"},{"diagnosticOnly",true},
        {"parityAccepted",false},{"originalGLSourceParityStatus",sourceParity?"pass":"fail"},{"fullSceneParityStatus","not-measured"},
        {"regressionStatus",regression?"pass":"fail"},{"width",current.vertex.extent.width},{"height",current.vertex.extent.height},
        {"marginPixels",.5},{"expectedRetainedCoverageFailures",166},{"baselineVertexFormatVersion",2},
        {"baselineNativeRasterPolicy",0},{"currentVertexFormatVersion",3},{"currentNativeRasterPolicy",2},
        {"baselineVertex",material::proof("baseline-vertex-inputs.bin",baseline.vertexBytes)},
        {"baselineMaterial",material::proof("baseline-material-inputs.bin",baseline.materialBytes)},
        {"currentVertex",material::proof("current-vertex-inputs.bin",current.vertexBytes)},
        {"currentMaterial",material::proof("current-material-inputs.bin",current.materialBytes)},
        {"tolerancesChanged",false},{"croppedPixels",0},{"excludedPixels",0},{"allOriginalPixelsCompared",true},
        {"GLImageImports",0},{"renderedImageInputs",0},{"formats",std::move(formats)}};
    const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true; return report;
}
static void gpu(const std::filesystem::path& output)
{
    raster::Files files(output); vertex::GLContext context; vertex::GLReplay identity;
    auto callback=vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback"); callback(helpers::observeGL,nullptr);
    glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    impostor_test::Oracle stock; material::GLMaterial gl(stock); raster::NativeRaster native(identity.luid);
    material::status(native.info->SetMessageCountLimit(100000),"retain every native debug message"); helpers::retainedDebug=native.info;
    json::array cases; bool numerical=true;
    for(const auto capturedSize:std::array<std::array<unsigned,2>,2>{{{{256,256}},{{256,512}}}}) for(const auto& placement:placements) {
        const std::string name=std::to_string(capturedSize[0])+"x"+std::to_string(capturedSize[1])+"-"+placement.name;
        const auto source=authored(capturedSize[0],capturedSize[1],placement); raster::Files caseFiles(output/std::filesystem::u8path(name));
        const auto report=saveCase(caseFiles,gl,native,source); numerical&=report.at("numericalStatus").as_string()=="pass";
        const auto bytes=vertex::read(output/std::filesystem::u8path(name)/"report.json",1024u*1024u);
        cases.push_back(json::object{{"name",name},{"clipPlane",placement.name},{"withinOnePixelMargin",placement.margin},
            {"report",material::proof(name+"/report.json",bytes)},{"numericalStatus",report.at("numericalStatus")}});
        std::cout<<"MEASURE depth-only "<<name<<" "<<report.at("numericalStatus").as_string()<<'\n';
    }
    json::array halfPixelControls; bool controls=true;
    for(const auto capturedSize:std::array<std::array<unsigned,2>,2>{{{{256,256}},{{256,512}}}})
        for(const auto& placement:std::array<Placement,2>{{{"bottom-half-pixel",0,-1,true},{"top-half-pixel",0,1,true}}}) {
            const std::string name=std::to_string(capturedSize[0])+"x"+std::to_string(capturedSize[1])+"-"+placement.name;
            const auto source=authored(capturedSize[0],capturedSize[1],placement,true); raster::Files caseFiles(output/std::filesystem::u8path(name));
            const auto report=saveHalfPixelControl(caseFiles,gl,native,source); controls&=report.at("regressionStatus").as_string()=="pass";
            const auto bytes=vertex::read(output/std::filesystem::u8path(name)/"report.json",1024u*1024u);
            halfPixelControls.push_back(json::object{{"name",name},{"report",material::proof(name+"/report.json",bytes)},
                {"regressionStatus",report.at("regressionStatus")},{"originalGLSourceParityStatus",report.at("originalGLSourceParityStatus")}});
            std::cout<<"MEASURE half-pixel baseline control "<<name<<" "<<report.at("regressionStatus").as_string()<<'\n';
        }
    const auto messages=helpers::debugMessages(); json::array errors;
    for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR) break; errors.push_back(error); if(at==63) helpers::glRetentionFailure=true; }
    const bool technical=messages.empty()&&helpers::glCorrectnessIssues==0&&!helpers::glRetentionFailure&&errors.empty();
    json::object shaderProofs;
    for(const auto* name:{"class1/avatar/avatarSkinV.glsl","class1/deferred/avatarV.glsl","class1/deferred/diffuseNoColorV.glsl",
        "class1/deferred/globalF.glsl","class1/deferred/deferredUtil.glsl","class1/deferred/avatarF.glsl","class1/deferred/diffuseAlphaMaskNoColorF.glsl"}) {
        const auto bytes=vertex::read(std::filesystem::path("indra/newview/app_settings/shaders")/name,1024u*1024u);
        const std::string stored="stock-"+std::filesystem::path(name).filename().u8string(); files.write(stored,bytes.data(),bytes.size());
        shaderProofs[name]=material::proof(stored,bytes);
    }
    json::object nativeProofs;
    for(const auto& item:std::array<std::pair<const char*,std::string>,2>{{{"canonical-avatar.hlsl",nativeAvatarShader()},
        {"production-source-gs.hlsl",nativeImpostorAvatarRasterGeometryShader()}}}) {
        const std::vector<std::uint8_t> bytes(item.second.begin(),item.second.end()); files.write(item.first,bytes.data(),bytes.size()); nativeProofs[item.first]=material::proof(item.first,bytes);
    }
    const auto helper=vertex::read("indra/newview/firedodo_gl_shader_depth_readback.h",1024u*1024u);
    files.write("firedodo_gl_shader_depth_readback.h",helper.data(),helper.size());
    const auto authoredSource=vertex::read("indra/newview/tests/firedodo_impostor_depth_only_gpu_test.cpp",1024u*1024u);
    files.write("authored-test.cpp",authoredSource.data(),authoredSource.size());
    const json::object report{{"schema","firedodo-impostor-depth-only-gpu-v1"},{"diagnosticOnly",true},{"parityAccepted",false},
        {"fullSceneParityStatus","not-measured"},{"technicalStatus",technical?"complete":"failed"},{"numericalStatus",numerical?"pass":"fail"},
        {"originalSourceTolerancesRetained",true},{"caseCount",cases.size()},{"cases",std::move(cases)},
        {"primaryMarginPixels",.75},{"halfPixelControlCount",halfPixelControls.size()},{"halfPixelControls",std::move(halfPixelControls)},
        {"halfPixelRegressionStatus",controls?"pass":"fail"},{"halfPixelGLSourceParityStatus",controls?"fail-retained":"unverified"},
        {"samePhysicalAdapterByLuid",true},{"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
        {"stockGLShaderFiles",std::move(shaderProofs)},{"nativeShaders",std::move(nativeProofs)},
        {"authoredTestSource",material::proof("authored-test.cpp",authoredSource)},
        {"GLShaderDepthHelper",material::proof("firedodo_gl_shader_depth_readback.h",helper)},
        {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",helpers::glMessages()},{"GLGetErrors",errors},
        {"GLCorrectnessIssues",helpers::glCorrectnessIssues},{"GLDriverPerformanceObservations",helpers::glDriverPerformance},
        {"GLNotifications",helpers::glOtherNotifications},{"GLRetentionFailure",helpers::glRetentionFailure}};
    const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true;
    helpers::retainedDebug.Reset();
    require(technical,"unfiltered D3D/GL correctness diagnostics fail the authored run; all original outputs retained");
    require(numerical,"authored actual-GL shader comparison exceeds unchanged original bounds; all original outputs retained");
    require(controls,"half-pixel control regressed from original baseline; every original pixel and failure retained");
    std::cout<<"PASS:24 strict authored clipping/.75-pixel-margin GPU cases +4 original half-pixel baseline controls; original bounds; no full-scene acceptance\n";
}
}

#ifndef FIREDODO_IMPOSTOR_DEPTH_ONLY_GPU_NO_MAIN
int wmain(int argc,wchar_t** argv)
{
    try {
        if(argc==2&&std::wstring(argv[1])==L"--cpu-only") { depth_only_test::cpu(); return 0; }
        depth_only_test::require(argc==3&&std::wstring(argv[1])==L"--output","usage: --cpu-only | --output <new-directory>");
        depth_only_test::cpu(); depth_only_test::gpu(std::filesystem::absolute(argv[2])); return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAIL: "<<error.what()<<'\n';
        try { if(impostor_raster_gpu_test::retainedDebug) (void)impostor_raster_gpu_test::debugMessages(); } catch(...) {}
        impostor_raster_gpu_test::retainedDebug.Reset(); return 1;
    }
}
#endif // FIREDODO_IMPOSTOR_DEPTH_ONLY_GPU_NO_MAIN
