// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual producer integration of the source-only raster orientation path.
// Saved GL pixels are independent observations; no rendered image is a native input.
#define FIREDODO_IMPOSTOR_EDGE_RULE_PROBE_NO_MAIN 1
#include "firedodo_impostor_edge_rule_probe.cpp"
#undef FIREDODO_IMPOSTOR_EDGE_RULE_PROBE_NO_MAIN

namespace orientation_test
{
namespace edge=edge_rule_probe;
namespace depth=depth_only_test;
namespace material=material_replay;
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test;
namespace base=impostor_test;
namespace mesh=impostor_mesh_attachment_test;
namespace post=impostor_post_test;
namespace json=boost::json;
using namespace firedodo_native;
static unsigned checks=0;
static void require(bool value,const std::string& text) { material::demand(value,text); }
static void check(bool value,const char* text) { ++checks; require(value,text); }
static json::object raw(raster::Files& files,const std::string& name,const void* data,std::size_t size)
{
    const auto* first=static_cast<const std::uint8_t*>(data);
    const std::vector<std::uint8_t> bytes(first,first+size); files.write(name,bytes.data(),bytes.size());
    return material::proof(name,bytes);
}
static void bindCurrent(material::Fixture& source)
{
    AvatarSnapshot snapshot; std::string diagnostic;
    require(rehydrateImpostorMaterialAvatar(source.material,source.vertex,snapshot,&diagnostic),"original complete CPU source: "+diagnostic);
    const auto selected=selectImpostorAvatarSourceRaster(snapshot,depth::view(source.vertex));
    require(selected.mode==ImpostorAvatarRasterMode::DepthOnlyMirrored&&selected.viewport==0&&selected.constantFlag()==-2.f,
        "bounded XY edge source selects new production mode3 only");
    source.vertex.formatVersion=4; source.vertex.nativeRasterPolicy=3; source.vertex.nativeRasterViewport=0;
    require(encodeImpostorVertexWitness(source.vertex,source.vertexBytes,&diagnostic),"explicit v4 mode3 source evidence: "+diagnostic);
    ImpostorVertexWitness decoded;
    require(decodeImpostorVertexWitness(source.vertexBytes,decoded,&diagnostic),"v4 source independent decode: "+diagnostic);
    source.vertex=std::move(decoded); source.material.vertexWitnessBytes=source.vertexBytes.size();
    source.material.vertexWitnessFNV64=vertex::wire::hash(source.vertexBytes,source.vertexBytes.size());
    require(encodeImpostorMaterialWitness(source.material,source.vertexBytes,source.materialBytes,&diagnostic),"v4 complete material binding: "+diagnostic);
    ImpostorMaterialWitness decodedMaterial;
    require(decodeImpostorMaterialWitness(source.materialBytes,source.vertexBytes,decodedMaterial,&diagnostic),"v4 bound materials decode: "+diagnostic);
    source.material=std::move(decodedMaterial);
}
static material::Fixture fixture(unsigned family,unsigned width,unsigned height,const depth::Placement& side,int delta)
{
    // The old diagnostic factories retain their explicit v3/mode2 semantics.
    // Only this newly encoded transaction requests the new producer policy.
    auto result=family?edge::dyadic(width,height,side,delta):edge::authored(width,height,side,delta);
    bindCurrent(result); return result;
}
static material::Image image(const base::Image& source)
{
    material::Image result; result.width=base::side; result.height=base::side;
    for(unsigned plane=0;plane<3;++plane) result.colors[plane].assign(source.planes[plane].begin(),source.planes[plane].end());
    result.depth.assign(source.depth.begin(),source.depth.end()); return result;
}
static void shaderDepth(material::GLMaterial& oracle,GLuint texture,material::Image& source)
{
    int width=0,height=0; std::vector<float> bottom;
    require(firedodo_alpha_capture::readShaderDepth(oracle.shaderDepthApi,width,height,texture,bottom)&&
        width==static_cast<int>(source.width)&&height==static_cast<int>(source.height)&&bottom.size()==source.depth.size(),
        "actual stock GL texelFetch D24 observation without normalized-float export fallback");
    for(unsigned y=0;y<source.height;++y)
        std::copy_n(bottom.data()+std::size_t(source.height-1-y)*source.width,source.width,source.depth.data()+std::size_t(y)*source.width);
}
static material::Image avatar(ID3D12Device* device,ID3D12CommandQueue* queue,const AvatarSnapshot& snapshot,const AvatarFrameView& view,
    DXGI_FORMAT format=DXGI_FORMAT_D24_UNORM_S8_UINT)
{
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=false;
    config.colorFormat=DXGI_FORMAT_R8G8B8A8_UNORM;
    AvatarRenderer owner; std::string diagnostic;
    material::status(owner.create(device,queue,config,snapshot,&diagnostic,format),diagnostic.empty()?"actual orientation AvatarRenderer creation":diagnostic.c_str());
    material::status(owner.record(snapshot,view),"actual orientation AvatarRenderer records original owned draw tape");
    const auto expected=format==DXGI_FORMAT_D24_UNORM_S8_UINT?selectImpostorAvatarSourceRaster(snapshot,view).mode:ImpostorAvatarRasterMode::Disabled;
    require(owner.sourceRasterMode()==expected,"actual renderer reports selected production mode, not a prepacked test pipeline");
    helpers::Reads reads; reads.record(device,owner.readbackCommands(),{{owner.output(0),owner.output(1),owner.output(2)}},owner.depthOutput(),
        view.width,view.height,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    helpers::retire(owner); auto result=reads.read(); material::finite(result); return result;
}
struct AtlasResult { material::Image pixels; NativeImpostorAtlasImage image; };
static AtlasResult atlas(ID3D12Device* device,ID3D12CommandQueue* queue,const ImpostorGenerationSource& source)
{
    NativeImpostorAtlas owner; std::string diagnostic;
    material::status(owner.create(device,queue,source,&diagnostic),diagnostic.empty()?"actual orientation native atlas creation":diagnostic.c_str());
    material::status(owner.record(),"actual atlas source, normalization, post lighting and final alpha mask record");
    require(owner.sourceRasterMode()==ImpostorAvatarRasterMode::DepthOnlyMirrored,
        "actual atlas retains new source orientation mode through post passes");
    helpers::Reads reads; reads.record(device,owner.readbackCommands(),{{owner.output(0),owner.output(1),owner.output(2)}},owner.depthOutput(),
        source.view.width,source.view.height,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,owner.depthOutputState());
    helpers::retire(owner); AtlasResult result{reads.read(),owner.image()};
    require(result.image.valid(),"completed normalized native atlas owns its immutable producer lease"); material::finite(result.pixels); return result;
}
static void cpu()
{
    for(unsigned family=0;family<2;++family)
        for(const auto size:std::array<std::array<unsigned,2>,2>{{{{256,256}},{{256,512}}}})
            for(const auto& side:edge::edges) for(const int delta:{-1,0,1}) {
                const auto current=fixture(family,size[0],size[1],side,delta); AvatarSnapshot snapshot; std::string diagnostic;
                check(rehydrateImpostorMaterialAvatar(current.material,current.vertex,snapshot,&diagnostic),"source owns complete original CPU inputs");
                auto view=depth::view(current.vertex);
                check(selectImpostorAvatarSourceRaster(snapshot,view).mode==ImpostorAvatarRasterMode::DepthOnlyMirrored,
                    "each exact/adjacent subpixel edge uses production source orientation");
                check(selectImpostorAvatarRaster(snapshot,view).mode==ImpostorAvatarRasterMode::DepthOnly,
                    "old selector and v3 diagnostic evidence retain old depth-only meaning");
                check(current.vertex.formatVersion==4&&current.vertex.nativeRasterPolicy==3,"new evidence carries explicit version4 policy3");
                for(auto& pose:view.matrices) pose.sourceRasterSubpixelBits=0;
                check(selectImpostorAvatarSourceRaster(snapshot,view).mode==ImpostorAvatarRasterMode::Disabled,"unknown raster precision is never promoted");
                view=depth::view(current.vertex); for(auto& pose:view.matrices) pose.hasSourceProjectionGLZ=false;
                check(selectImpostorAvatarSourceRaster(snapshot,view).mode==ImpostorAvatarRasterMode::Disabled,"missing original GL Z row is never promoted");
                std::array<float,AvatarGraphicsPipeline::constantWords> words{};
                const auto& pose=current.vertex.matrices[0];
                applyImpostorAvatarRasterConstants(pose,ImpostorAvatarRasterSelection{ImpostorAvatarRasterMode::DepthOnlyMirrored,0},words);
                check(words[39]==-2.f&&std::memcmp(words.data()+8,pose.sourceProjectionGLZ.data(),16)==0,
                    "new typed upload retains exact owned GL depth row and unique flag");
                applyImpostorAvatarRasterConstants(pose,-2.f,words);
                check(words[39]==0,"legacy float overload rejects new negative flag");
            }
    std::cout<<"PASS: production orientation CPU="<<checks<<" devices=0 GLContexts=0\n";
}
static json::object pair(raster::Files& files,const material::Image& reference,const material::Image& actual)
{
    require(edge::covered(reference)>0&&edge::covered(actual)>0,"both actual renderers produce positive non-vacuous coverage");
    const auto comparison=material::compare(reference,actual);
    return {{"comparison",comparison},{"numericalStatus",depth::passed(comparison)?"pass":"fail"},
        {"GLShader",material::save(files,"gl-shader",reference)},{"native",material::save(files,"native",actual)}};
}
static json::object edgeCase(raster::Files& files,material::GLMaterial& oracle,raster::NativeRaster& native,
    const material::Fixture& source,unsigned family,const depth::Placement& side,int delta)
{
    AvatarSnapshot snapshot; std::string diagnostic;
    require(rehydrateImpostorMaterialAvatar(source.material,source.vertex,snapshot,&diagnostic),"actual renderer original fixture: "+diagnostic);
    std::vector<float> observedDepth; auto reference=oracle.run(source.vertex,source.material,false,&observedDepth); reference.depth=std::move(observedDepth);
    const auto actual=avatar(native.device.Get(),native.queue.Get(),snapshot,depth::view(source.vertex)); auto measured=pair(files,reference,actual);
    measured["schema"]="firedodo-impostor-orientation-gpu-case-v1"; measured["kind"]="avatar-edge";
    measured["family"]=family?"dyadic":"authored"; measured["edge"]=side.name; measured["deltaSubpixels"]=delta;
    measured["width"]=source.vertex.extent.width; measured["height"]=source.vertex.extent.height;
    measured["marginPixels"]=.5+double(delta)/256.; measured["mode"]=3; measured["flag"]=-2; measured["diffuseFormat"]="RGBA8";
    measured["inputVertex"]=raw(files,"source-vertex-inputs.bin",source.vertexBytes.data(),source.vertexBytes.size());
    measured["inputMaterial"]=raw(files,"source-material-inputs.bin",source.materialBytes.data(),source.materialBytes.size());
    measured["productionAvatarRenderer"]=true; measured["cpuImageRestoration"]=false;
    measured["terminalMask"]=false; measured["postLighting"]=false; measured["attachmentGeometry"]=false;
    return measured;
}
static std::vector<base::Fixture> clippedBody(std::vector<base::Fixture> fixtures)
{
    const auto found=std::find_if(fixtures.begin(),fixtures.end(),[](const base::Fixture& input){return input.pose.body;});
    require(found!=fixtures.end(),"original body remains available to exercise bounded source clipping"); found->vertices[0].position[0]=2.f;
    for(auto& input:fixtures) { input.state.scope=AvatarDrawScope::ImpostorGeneration; helpers::metadata(input.pose); }
    return fixtures;
}
static void replaceBody(ImpostorGenerationSource& packet,const std::vector<base::Fixture>& fixtures)
{
    require(fixtures.size()==packet.avatar.draws().size(),"recapture preserves complete physical draw count");
    std::vector<AvatarDrawSource> draws; for(std::size_t at=0;at<fixtures.size();++at) draws.push_back(fixtures[at].draw(packet.avatar.draws()[at].resource));
    AvatarSnapshot owned; require(owned.capture(packet.avatar.identity(),draws.data(),draws.size())==GrassCheck::Ready,"recaptured body owns original complete indexed streams");
    packet.avatar=std::move(owned); packet.view=base::inherited::view(fixtures);
    require(packet.valid()&&selectImpostorAvatarSourceRaster(packet.avatar,packet.view).mode==ImpostorAvatarRasterMode::DepthOnlyMirrored,
        "complete original collector packet selects mode3 while preserving all non-avatar metadata");
}
static json::object sourceInputs(raster::Files& files,const ImpostorGenerationSource& source)
{
    std::vector<std::array<float,16>> projections;
    for(const auto& pose:source.view.matrices) {
        std::array<float,16> rawProjection{};
        for(unsigned row=0;row<4;++row) for(unsigned lane=0;lane<4;++lane)
            rawProjection[lane*4+row]=row==2?pose.sourceProjectionGLZ[lane]:pose.modelViewProjection[row*4+lane];
        projections.push_back(rawProjection);
    }
    std::vector<std::uint8_t> vertexBytes,materialBytes; std::string diagnostic;
    require(encodeImpostorVertexWitness(source,projections,vertexBytes,&diagnostic,4),"complete v4 deferred source input: "+diagnostic);
    const std::vector<ImpostorMaterialRasterObservation> observations(source.avatar.draws().size(),ImpostorMaterialRasterObservation{1,1});
    require(encodeImpostorMaterialWitness(source,vertexBytes,observations,materialBytes,&diagnostic),"complete original deferred materials: "+diagnostic);
    return {{"inputVertex",raw(files,"source-vertex-inputs.bin",vertexBytes.data(),vertexBytes.size())},
        {"inputMaterial",raw(files,"source-material-inputs.bin",materialBytes.data(),materialBytes.size())},
        {"scope","deferred-avatar-only; attachments and post data separately declared"},{"observationsAuthored",true}};
}
static json::object attachmentCase(raster::Files& files,base::Oracle& stock,mesh::IndexedOracle& indexed,material::GLMaterial& oracle,
    raster::NativeRaster& native,unsigned roots)
{
    std::vector<mesh::Mesh> meshes{mesh::Mesh(0,roots==2)}; if(roots==2) meshes.emplace_back(1);
    auto packet=mesh::collect(meshes); const auto fixtures=clippedBody(mesh::body()); replaceBody(packet,fixtures);
    base::GlTargets target(stock,true); target.bind(); for(const auto& input:meshes) indexed.draw(input);
    for(const auto& input:fixtures) stock.draw(input); post::mask(stock);
    auto reference=image(target.read()); shaderDepth(oracle,target.depth,reference);
    const auto actual=atlas(native.device.Get(),native.queue.Get(),packet); auto measured=pair(files,reference,actual.pixels);
    mesh::GeometryOracle geometry(stock,target,meshes); const auto observed=mesh::readGeometry(native.device.Get(),native.queue.Get(),actual.image);
    mesh::compareGeometry(observed,geometry,roots);
    measured["geometryGL"]=raw(files,"gl-geometry.f32",geometry.owners.data(),sizeof(geometry.owners));
    measured["geometryNative"]=raw(files,"native-geometry.f32",observed.data(),sizeof(observed));
    measured["schema"]="firedodo-impostor-orientation-gpu-case-v1"; measured["kind"]="attachment-atlas";
    measured["roots"]=roots; measured["mode"]=3; measured["flag"]=-2; measured["width"]=base::side; measured["height"]=base::side;
    measured["terminalMask"]=true; measured["postLighting"]=false; measured["attachmentGeometry"]=true;
    measured["geometryBound"]=.00002f; measured["geometryPixelCount"]=base::side*base::side;
    measured["sourceInputs"]=sourceInputs(files,packet);
    json::array inputs; for(unsigned at=0;at<roots;++at) {
        const auto& input=meshes[at]; const auto stem="attachment"+std::to_string(at);
        std::array<float,44> matrices{};
        std::copy(input.pose.modelViewProjection.begin(),input.pose.modelViewProjection.end(),matrices.begin());
        std::copy(input.pose.modelView.begin(),input.pose.modelView.end(),matrices.begin()+16);
        std::copy(input.pose.normalTransform.begin(),input.pose.normalTransform.end(),matrices.begin()+32);
        require(input.pose.skin.joints.empty(),"opaque unrigged attachment proof contains no hidden skin joints");
        inputs.push_back(json::object{{"vertices",raw(files,stem+"-vertices.bin",input.vertices.data(),sizeof(input.vertices))},
            {"indices",raw(files,stem+"-indices.bin",input.indices.data(),sizeof(input.indices))},
            {"pose",raw(files,stem+"-pose.bin",matrices.data(),sizeof(matrices))},{"poseLayout","MVP16-modelView16-normalTransform12-f32"},{"skinJoints",0}});
    }
    measured["attachmentInputs"]=std::move(inputs); return measured;
}
static json::object postCase(raster::Files& files,base::Oracle& stock,post::PostOracle& forward,material::GLMaterial& oracle,
    raster::NativeRaster& native,bool classic)
{
    const auto fixtures=clippedBody(post::body()); auto eyes=post::eyes(); base::GlTargets target(stock,true);
    const auto expected=post::sourceGenerate(stock,forward,target,fixtures,eyes,classic); auto reference=image(expected); shaderDepth(oracle,target.depth,reference);
    const auto packet=post::generation(fixtures,eyes,classic);
    require(packet.valid()&&selectImpostorAvatarSourceRaster(packet.avatar,packet.view).mode==ImpostorAvatarRasterMode::DepthOnlyMirrored,
        "two physical lighting invocations execute after production source normalization");
    const auto actual=atlas(native.device.Get(),native.queue.Get(),packet); auto measured=pair(files,reference,actual.pixels);
    const auto without=atlas(native.device.Get(),native.queue.Get(),base::source(fixtures));
    std::uint64_t changed=0; for(std::size_t at=0;at<actual.pixels.depth.size();++at) changed+=actual.pixels.colors[0][at]!=without.pixels.colors[0][at];
    require(changed>0,"real forward post-lighting changes final cache color beyond normalized deferred source");
    measured["deferredOnly"]=material::save(files,"native-deferred-only",without.pixels);
    measured["schema"]="firedodo-impostor-orientation-gpu-case-v1"; measured["kind"]="post-lighting-atlas";
    measured["classic"]=classic; measured["mode"]=3; measured["flag"]=-2; measured["width"]=base::side; measured["height"]=base::side;
    measured["terminalMask"]=true; measured["postLighting"]=true; measured["attachmentGeometry"]=false;
    measured["physicalPostInvocations"]=2; measured["positivePostChangedPixels"]=changed;
    measured["sourceInputs"]=sourceInputs(files,packet);
    json::array postInputs;
    for(unsigned invocation=0;invocation<2;++invocation) {
        const auto& pass=packet.avatarPost[invocation]; const auto stem="post"+std::to_string(invocation);
        const auto& geometry=pass.avatar.geometry();
        postInputs.push_back(json::object{{"vertices",raw(files,stem+"-vertices.bin",geometry.vertices().data(),geometry.vertices().size()*sizeof(GrassVertex))},
            {"indices",raw(files,stem+"-indices.bin",geometry.indices().data(),geometry.indices().size()*sizeof(std::uint32_t))},
            {"retainedPalette",raw(files,stem+"-palette.bin",pass.avatar.states()[0].avatarSkin.palette.data(),sizeof(pass.avatar.states()[0].avatarSkin.palette))},
            {"lighting",raw(files,stem+"-lighting.bin",&pass.lighting,sizeof(pass.lighting))},
            {"draws",pass.avatar.states().size()},{"scope","authored owned source; opaque ABI bytes are hashes only"}});
    }
    measured["postInputs"]=std::move(postInputs); return measured;
}
static json::object scopeCase(raster::Files& files,raster::NativeRaster& native)
{
    auto fixtures=helpers::authored(0,false); for(auto& input:fixtures) input.state.scope=AvatarDrawScope::MainOpaque;
    const auto main=helpers::authoredSnapshot(fixtures); auto view=base::inherited::view(fixtures); auto missing=view;
    for(auto& pose:missing.matrices) pose.hasSourceProjectionGLZ=false;
    const auto a=avatar(native.device.Get(),native.queue.Get(),main,view,DXGI_FORMAT_D32_FLOAT);
    const auto b=avatar(native.device.Get(),native.queue.Get(),main,missing,DXGI_FORMAT_D32_FLOAT);
    require(helpers::identical(a,b),"MAIN D32 canonical production output remains bitwise unchanged by source metadata");
    return {{"schema","firedodo-impostor-orientation-gpu-case-v1"},{"kind","main-d32-negative"},{"numericalStatus","pass"},
        {"mode",0},{"width",view.width},{"height",view.height},{"bitwiseIdentical",true},
        {"nativeMetadata",material::save(files,"main-with-metadata",a)},{"nativeNoMetadata",material::save(files,"main-no-metadata",b)}};
}
static void gpu(const std::filesystem::path& output)
{
    raster::Files files(output); vertex::GLContext context; vertex::GLReplay identity;
    vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(helpers::observeGL,nullptr);
    glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    base::Oracle stock; material::GLMaterial oracle(stock); mesh::IndexedOracle indexed(stock); post::PostOracle forward;
    raster::NativeRaster native(identity.luid); helpers::retainedDebug=native.info;
    material::status(native.info->SetMessageCountLimit(100000),"unfiltered orientation diagnostics retained");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=native.info.Get();
    mesh_spatial_test::diagnosticDevice=native.device.Get(); mesh_spatial_test::diagnosticQueue=native.queue.Get();
    json::array cases; unsigned failures=0;
    const auto retain=[&](const std::string& name,raster::Files& caseFiles,json::object report) {
        failures+=report.at("numericalStatus").as_string()!="pass";
        const auto text=json::serialize(report); caseFiles.write("report.json",text.data(),text.size()); caseFiles.complete=true;
        const auto bytes=vertex::read(output/std::filesystem::u8path(name)/"report.json",2u*1024u*1024u);
        cases.push_back(json::object{{"name",name},{"kind",report.at("kind")},{"report",material::proof(name+"/report.json",bytes)},
            {"numericalStatus",report.at("numericalStatus")}}); std::cout<<"MEASURE production orientation "<<name<<" "<<report.at("numericalStatus").as_string()<<'\n';
    };
    for(unsigned family=0;family<2;++family)
        for(const auto size:std::array<std::array<unsigned,2>,2>{{{{256,256}},{{256,512}}}})
            for(const auto& side:edge::edges) for(const int delta:{-1,0,1}) {
                const std::string name=std::string(family?"dyadic":"authored")+"-"+std::to_string(size[0])+"x"+std::to_string(size[1])+"-"+side.name+"-"+std::to_string(delta);
                raster::Files caseFiles(output/std::filesystem::u8path(name));
                retain(name,caseFiles,edgeCase(caseFiles,oracle,native,fixture(family,size[0],size[1],side,delta),family,side,delta));
            }
    for(unsigned roots=1;roots<=2;++roots) { const auto name="attachments-"+std::to_string(roots); raster::Files caseFiles(output/name);
        retain(name,caseFiles,attachmentCase(caseFiles,stock,indexed,oracle,native,roots)); }
    for(const bool classic:{false,true}) { const std::string name=classic?"post-classic":"post-modern"; raster::Files caseFiles(output/name);
        retain(name,caseFiles,postCase(caseFiles,stock,forward,oracle,native,classic)); }
    { const std::string name="main-d32-negative"; raster::Files caseFiles(output/name); retain(name,caseFiles,scopeCase(caseFiles,native)); }
    const auto messages=helpers::debugMessages(); json::array errors;
    for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR) break; errors.push_back(error); if(at==63) helpers::glRetentionFailure=true; }
    const bool pass=!failures&&messages.empty()&&helpers::glCorrectnessIssues==0&&!helpers::glRetentionFailure&&errors.empty();
    json::object sourceArtifacts;
    for(const char* path:{"indra/newview/tests/firedodo_impostor_orientation_gpu_test.cpp",
        "indra/newview/tests/firedodo_impostor_edge_rule_probe.cpp","indra/newview/tests/firedodo_impostor_depth_only_gpu_test.cpp",
        "indra/newview/tests/firedodo_impostor_edge_gpu_normalize_test.h",
        "indra/newview/tests/firedodo_native_impostor_mesh_attachment_test.cpp","indra/newview/tests/firedodo_native_impostor_post_test.cpp",
        "indra/newview/firedodo_native_impostor_raster.h","indra/newview/firedodo_native_impostor_orientation.h",
        "indra/newview/firedodo_native_impostor_geometry_metadata.h",
        "indra/newview/firedodo_native_avatar_renderer.h","indra/newview/firedodo_native_avatar_pipeline.h",
        "indra/newview/firedodo_native_impostor_attachment.h","indra/newview/firedodo_native_impostor_atlas.h",
        "indra/newview/firedodo_native_avatar.h","indra/newview/firedodo_native_alpha_blend.h",
        "indra/newview/firedodo_impostor_vertex_witness.h","indra/newview/firedodo_impostor_material_witness.h",
        "indra/newview/firedodo_gl_shader_depth_readback.h",
        "indra/newview/app_settings/shaders/class1/avatar/avatarSkinV.glsl",
        "indra/newview/app_settings/shaders/class1/deferred/avatarV.glsl",
        "indra/newview/app_settings/shaders/class1/deferred/diffuseNoColorV.glsl",
        "indra/newview/app_settings/shaders/class1/deferred/globalF.glsl",
        "indra/newview/app_settings/shaders/class1/deferred/deferredUtil.glsl",
        "indra/newview/app_settings/shaders/class1/deferred/avatarF.glsl",
        "indra/newview/app_settings/shaders/class1/deferred/diffuseAlphaMaskNoColorF.glsl"}) {
        const auto bytes=vertex::read(path,4u*1024u*1024u); const auto stored="source-"+std::filesystem::path(path).filename().u8string();
        sourceArtifacts[path]=raw(files,stored,bytes.data(),bytes.size());
    }
    const json::object report{{"schema","firedodo-impostor-orientation-gpu-v1"},{"technicalStatus",pass?"pass":"fail"},
        {"sourceParityAccepted",false},{"fullSceneParityStatus","not-measured"},{"productionIntegration",true},{"liveCapture",false},
        {"caseCount",cases.size()},{"edgeCases",48},{"attachmentCases",2},{"postCases",2},{"mainScopeCases",1},{"numericalFailures",failures},
        {"originalTolerancesRetained",true},{"allOriginalPixelsCompared",true},{"croppedPixels",0},{"excludedPixels",0},
        {"GLImageImports",0},{"renderedImageInputs",0},{"cpuImageRestoration",false},{"samePhysicalAdapterByLuid",true},
        {"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
        {"cases",std::move(cases)},{"sourceArtifacts",std::move(sourceArtifacts)},{"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",helpers::glMessages()},
        {"GLGetErrors",errors},{"GLCorrectnessIssues",helpers::glCorrectnessIssues},{"GLDriverPerformanceObservations",helpers::glDriverPerformance},
        {"GLNotifications",helpers::glOtherNotifications},{"GLRetentionFailure",helpers::glRetentionFailure},
        {"GLClassification","error/undefined/high/other-nonnotification-warning fail; low-or-medium performance observations retained"}};
    const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true; helpers::retainedDebug.Reset();
    require(pass,"actual production orientation integration requires every original bound and zero graphics correctness diagnostics");
    std::cout<<"PASS: production orientation GPU cases=53 edge=48 attachment=2 post=2 MAIN=1 allPixelFailures=0 GLImports=0\n";
}
}
#ifndef FIREDODO_IMPOSTOR_ORIENTATION_GPU_NO_MAIN
int wmain(int argc,wchar_t** argv)
{
    try {
        orientation_test::cpu(); if(argc==2&&std::wstring(argv[1])==L"--cpu-only") return 0;
        orientation_test::require(argc==3&&std::wstring(argv[1])==L"--output","usage: --cpu-only | --output <new-directory>");
        orientation_test::gpu(std::filesystem::absolute(argv[2])); return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAIL: "<<error.what()<<'\n';
        try { if(impostor_raster_gpu_test::retainedDebug) (void)impostor_raster_gpu_test::debugMessages(); } catch(...) {}
        impostor_raster_gpu_test::retainedDebug.Reset(); return 1;
    }
}
#endif // FIREDODO_IMPOSTOR_ORIENTATION_GPU_NO_MAIN
