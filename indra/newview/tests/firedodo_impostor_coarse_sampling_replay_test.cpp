// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Separate fixed-input coarse-derivative/query crossfeed. Production unchanged.
#define FIREDODO_IMPOSTOR_SAMPLING_REPLAY_NO_MAIN 1
#include "firedodo_impostor_sampling_replay_test.cpp"
#undef FIREDODO_IMPOSTOR_SAMPLING_REPLAY_NO_MAIN

namespace coarse_sampling_replay
{
namespace sampling=sampling_replay;
namespace material=material_replay;
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace json=boost::json;
using namespace firedodo_native;
static unsigned checks=0;
static void demand(bool value,const std::string& text) { vertex::require(value,text); }
static void check(bool value,const char* text) { ++checks; demand(value,text); }
struct Observed { std::array<float,2> uv{},query{}; std::array<float,4> coarse{},rgba{}; float fineLambda=0,owner=0,covered=0; };
struct Row { sampling::Sample sample; std::string dxOrigin,dyOrigin; };
static std::vector<Row> rows(const std::array<Observed,2>& source,unsigned lastMip)
{
    demand(lastMip<=13,"bounded accessible original mip images");
    for(const auto& item:source) {
        for(auto value:item.uv) demand(std::isfinite(value),"finite original observed UV");
        for(auto value:item.query) demand(std::isfinite(value),"finite original hardware query");
        for(auto value:item.coarse) demand(std::isfinite(value),"finite original observed coarse derivative");
        demand(std::isfinite(item.fineLambda),"finite original fine-derivative estimate"); }
    const std::array<const char*,2> names{{"gl","native"}};
    std::vector<std::pair<std::string,float>> levels;
    for(unsigned mip=0;mip<=lastMip;++mip) levels.emplace_back("integer-"+std::to_string(mip),float(mip));
    for(unsigned api=0;api<2;++api) for(unsigned query=0;query<2;++query) levels.emplace_back(std::string(names[api])+(query==0?"-query-first":"-query-second"),source[api].query[query]);
    for(unsigned api=0;api<2;++api) levels.emplace_back(std::string(names[api])+"-fine-estimated-lambda",source[api].fineLambda);
    std::vector<Row> result;
    for(unsigned uv=0;uv<2;++uv) {
        for(const auto& level:levels) { Row row; row.sample.uvOrigin=names[uv]; row.sample.lodOrigin=level.first;
            row.sample.input[0]=source[uv].uv[0]; row.sample.input[1]=source[uv].uv[1]; row.sample.input[6]=level.second; result.push_back(std::move(row)); }
        for(unsigned dx=0;dx<2;++dx) for(unsigned dy=0;dy<2;++dy) { Row row; row.sample.uvOrigin=names[uv]; row.dxOrigin=names[dx]; row.dyOrigin=names[dy]; row.sample.gradientOrigin="explicit-coarse";
            row.sample.input[0]=source[uv].uv[0]; row.sample.input[1]=source[uv].uv[1]; row.sample.input[2]=source[dx].coarse[0]; row.sample.input[3]=source[dx].coarse[1];
            row.sample.input[4]=source[dy].coarse[2]; row.sample.input[5]=source[dy].coarse[3]; row.sample.input[7]=1; result.push_back(std::move(row)); }
    }
    demand(!result.empty()&&result.size()<=512,"bounded deterministic crossfeed rows, no deduplication"); return result;
}
static json::object distance(const std::array<float,4>& sample,const std::array<float,4>& reference)
{
    json::array sampleRGB,referenceRGB,deltaRGB,absRGB,different; float maximum=0;
    for(unsigned lane=0;lane<3;++lane) { demand(std::isfinite(sample[lane])&&std::isfinite(reference[lane]),"finite RGB-only diagnostic comparison"); const auto delta=sample[lane]-reference[lane],error=std::abs(delta);
        demand(std::isfinite(delta),"RGB-only difference remains finite"); sampleRGB.push_back(sample[lane]); referenceRGB.push_back(reference[lane]); deltaRGB.push_back(delta); absRGB.push_back(error); different.push_back(vertex::bits(sample[lane])!=vertex::bits(reference[lane])); maximum=std::max(maximum,error); }
    return {{"sampleRGB",std::move(sampleRGB)},{"referenceRGB",std::move(referenceRGB)},{"deltaRGB",std::move(deltaRGB)},{"absRGB",std::move(absRGB)},
        {"maxAbs",maximum},{"bitDifferentChannels",std::move(different)},{"originalRGBBound",.0041f},{"atOrAboveOriginalRGBBound",maximum>=.0041f},{"alphaCompared",false},{"observationOnly",true}};
}
struct Inputs { json::object report,uv; std::vector<std::uint8_t> reportBytes,uvBytes; std::filesystem::path uvPath; json::array artifacts; std::array<Observed,2> observed{}; unsigned x=0,y=0,draw=0; };
static std::vector<std::uint8_t> artifact(const std::filesystem::path& reportPath,const json::object& declared,std::size_t maximum)
{
    const auto relative=std::filesystem::u8path(std::string(declared.at("path").as_string())); demand(!relative.has_parent_path()&&relative.has_filename(),"implicit artifact stays in original report directory");
    const auto bytes=vertex::read(reportPath.parent_path()/relative,maximum); sampling::bound(declared,bytes); return bytes;
}
static Inputs inputs(const std::filesystem::path& path,const std::vector<std::uint8_t>& vertexBytes,const std::vector<std::uint8_t>& materialBytes,const ImpostorVertexWitness& witness)
{
    Inputs out; out.reportBytes=vertex::read(path,8u*1024u*1024u); out.report=json::parse(std::string(out.reportBytes.begin(),out.reportBytes.end())).as_object();
    demand(out.report.at("schema")=="firedodo-impostor-implicit-lod-replay-v1"&&out.report.at("technicalStatus")=="complete"&&out.report.at("diagnosticOnly").as_bool()&&!out.report.at("parityAccepted").as_bool(),"completed strictly diagnostic implicit report required");
    sampling::bound(out.report.at("inputVertex").as_object(),vertexBytes); sampling::bound(out.report.at("inputMaterial").as_object(),materialBytes);
    const auto& identity=out.report.at("identity").as_object(); const auto& snapshot=out.report.at("snapshotIdentity").as_object();
    demand(raster::integer(identity.at("avatar"))==witness.identity.avatar&&raster::integer(identity.at("resource"))==witness.identity.resource&&raster::integer(identity.at("generation"))==witness.identity.generation&&raster::integer(identity.at("backend"))==witness.identity.backend,
        "implicit report exact original avatar/resource/generation/backend");
    demand(raster::integer(out.report.at("sourceFrame"))==witness.snapshotIdentity.frame&&raster::integer(snapshot.at("frame"))==witness.snapshotIdentity.frame&&raster::integer(snapshot.at("epoch"))==witness.snapshotIdentity.epoch&&
        raster::integer(snapshot.at("resource"))==witness.snapshotIdentity.resource&&raster::integer(snapshot.at("revision"))==witness.snapshotIdentity.revision,"implicit report exact full source snapshot identity");
    demand(raster::integer(out.report.at("width"))==512&&raster::integer(out.report.at("height"))==512&&witness.extent.width==512&&witness.extent.height==512,"all original source pixels retain512-square extent");
    const auto& known=out.report.at("knownPixel").as_object(); out.x=static_cast<unsigned>(raster::integer(known.at("x"),511)); out.y=static_cast<unsigned>(raster::integer(known.at("y"),511)); demand(known.at("rows")=="top-first","original probe top-first convention");
    const std::array<const char*,2> names{{"gl","native"}};
    for(const auto* group:{"images","baselines"}) for(unsigned api=0;api<2;++api) {
        const auto& image=out.report.at(group).as_object().at(names[api]).as_object(); const auto& planes=image.at("planes").as_array(); const bool observer=std::string(group)=="images";
        demand(raster::integer(image.at("width"))==512&&raster::integer(image.at("height"))==512&&image.at("rows")=="top-first"&&planes.size()==(observer?5u:4u),"full original implicit and canonical baseline plane sets");
        for(unsigned plane=0;plane<planes.size();++plane) { auto proof=planes[plane].as_object(); const bool depth=plane+1==planes.size(); const auto components=depth?1u:4u;
            const auto bytes=artifact(path,proof,4u*512u*512u*sizeof(float)); demand(bytes.size()==std::size_t(512)*512*components*sizeof(float),"all original raw float pixels bound");
            for(std::size_t word=0;word<bytes.size()/sizeof(float);++word) { float value=0; std::memcpy(&value,bytes.data()+word*sizeof(float),sizeof(float)); demand(std::isfinite(value)&&(!depth||(value>=0&&value<=1)),"all original raw float observations finite, actualdepth normalized"); }
            if(observer&&!depth) {
                std::array<float,4> value{}; const auto offset=(std::size_t(out.y)*512+out.x)*sizeof(value); std::memcpy(value.data(),bytes.data()+offset,sizeof(value));
                const auto expected=raster::words<4>(known.at(names[api]).as_object().at("bits").as_array()[plane]); demand(std::memcmp(value.data(),expected.data(),sizeof(value))==0,"coarse/query CPU constants bind exact raw original observer probe words");
                auto& target=out.observed[api]; if(plane==0) target.rgba=value; else if(plane==1) { target.uv={{value[0],value[1]}}; target.query={{value[2],value[3]}}; }
                else if(plane==2) target.coarse=value; else { target.owner=value[0]; target.covered=value[1]; target.fineLambda=value[3]; }
            }
            const auto name=std::filesystem::u8path(std::string(proof.at("path").as_string())); proof["path"]=(path.parent_path()/name).u8string(); proof["group"]=group; proof["origin"]=names[api]; proof["planeIndex"]=plane; out.artifacts.push_back(std::move(proof));
        }
    }
    const auto& originalShaders=out.report.at("shaderArtifacts").as_object();
    for(const auto* required:{"canonical-avatar.hlsl","production-source-gs.hlsl","implicit-lod-ps.hlsl","implicit-lod-fs.glsl"}) demand(originalShaders.contains(required),"all four original observer shader names bound");
    for(const auto& shader:originalShaders) { auto proof=shader.value().as_object(); demand(std::string(proof.at("path").as_string())==std::string(shader.key()),"original shader artifact name binds its declared key"); (void)artifact(path,proof,1024u*1024u);
        const auto name=std::filesystem::u8path(std::string(proof.at("path").as_string())); proof["path"]=(path.parent_path()/name).u8string(); proof["group"]="shaderArtifacts"; proof["origin"]=std::string(shader.key()); proof["planeIndex"]=nullptr; out.artifacts.push_back(std::move(proof)); }
    demand(out.report.at("shaderArtifacts").as_object().size()==4&&out.artifacts.size()==22,"all18rawplanes and4shader artifacts retained");
    const auto& uvProof=out.report.at("inputUVReport").as_object(); out.uvPath=std::filesystem::u8path(std::string(uvProof.at("path").as_string())); demand(out.uvPath.is_absolute(),"original probe UV report absolute provenance");
    out.uvBytes=vertex::read(out.uvPath,8u*1024u*1024u); sampling::bound(uvProof,out.uvBytes); out.uv=json::parse(std::string(out.uvBytes.begin(),out.uvBytes.end())).as_object();
    demand(out.uv.at("schema")=="firedodo-impostor-uv-replay-v1"&&out.uv.at("technicalStatus")=="complete","original implicit probe UV metadata report complete");
    sampling::bound(out.uv.at("inputVertex").as_object(),vertexBytes); sampling::bound(out.uv.at("inputMaterial").as_object(),materialBytes);
    const auto& uvKnown=out.uv.at("knownPixel").as_object(); demand(raster::integer(uvKnown.at("x"))==out.x&&raster::integer(uvKnown.at("y"))==out.y&&uvKnown.at("rows")=="top-first","implicit and original UV probe coordinates agree");
    const auto owner=out.observed[0].owner; demand(owner>=1&&owner<=float(witness.draws.size())&&owner==std::floor(owner)&&out.observed[0].covered==1&&out.observed[1].covered==1&&out.observed[1].owner==owner,"both original implicit observations share the same covered draw owner");
    out.draw=unsigned(owner)-1; return out;
}
static void cpu()
{
    std::array<Observed,2> observed{}; observed[0].uv={{.1f,.2f}}; observed[1].uv={{.11f,.21f}};
    observed[0].query={{3.9f,3.91f}}; observed[1].query={{3.8f,3.81f}}; observed[0].fineLambda=4; observed[1].fineLambda=4.1f;
    observed[0].coarse={{.01f,.02f,.03f,.04f}}; observed[1].coarse={{.015f,.025f,.035f,.045f}};
    const auto table=rows(observed,5); check(table.size()==32,"six integer levels plus six observed LODs and four independent coarse crosses per UV");
    check(table[0].sample.uvOrigin=="gl"&&table[16].sample.uvOrigin=="native","deterministic GL then native UV row groups");
    check(table[6].sample.lodOrigin=="gl-query-first"&&table[7].sample.lodOrigin=="gl-query-second"&&table[8].sample.lodOrigin=="native-query-first"&&table[9].sample.lodOrigin=="native-query-second","queryFirst and querySecond preserved as API observations without semantic normalization");
    check(table[10].sample.lodOrigin=="gl-fine-estimated-lambda"&&table[11].sample.lodOrigin=="native-fine-estimated-lambda","fine estimate controls retain separate origins");
    check(table[12].dxOrigin=="gl"&&table[12].dyOrigin=="gl"&&table[13].dxOrigin=="gl"&&table[13].dyOrigin=="native"&&table[14].dxOrigin=="native"&&table[14].dyOrigin=="gl"&&table[15].dyOrigin=="native","independent derivative crossing order is fixed");
    check(table[13].sample.input[2]==observed[0].coarse[0]&&table[13].sample.input[4]==observed[1].coarse[2],"mixed coarse cross changes Y source independently of X source");
    for(const auto& row:table) { const auto& input=row.sample.input; check(input[7]==(row.dxOrigin.empty()?0.f:1.f),"exact float method encoded for both existing GPU samplers");
        check(std::all_of(input.begin()+8,input.end(),[](float value){return vertex::bits(value)==0;}),"unused tail retains exact positive zero");
        if(row.dxOrigin.empty()) check(std::all_of(input.begin()+2,input.begin()+6,[](float value){return vertex::bits(value)==0;}),"explicit-level gradients remain exact positive zero");
        else check(vertex::bits(input[6])==0,"explicit-gradient LOD unused word remains exact positive zero"); }
    auto negative=observed; negative[0].query[1]=-3.f; check(rows(negative,0)[2].sample.input[6]==-3.f,"raw unclamped query preserved before original sampler applies its own clamps");
    const std::array<float,4> a{{.1f,.2f,.3f,1}},b{{.1f,.2f,.3f,0}}; check(!distance(a,b).at("atOrAboveOriginalRGBBound").as_bool()&&distance(a,b).at("maxAbs").as_double()==0,"alpha1 versus canonical alpha0 never creates a false RGB residual");
    auto changed=b; changed[0]=.0041f; const std::array<float,4> zero{}; check(distance(changed,zero).at("atOrAboveOriginalRGBBound").as_bool(),"original >= RGB bound retained without relaxation");
    changed=zero; changed[2]=vertex::scalar(1); check(distance(changed,zero).at("bitDifferentChannels").as_array()[2].as_bool(),"subnormal one-bit RGB difference remains visible");
    bool rejected=false; try { (void)rows(observed,14); } catch(const std::exception&) { rejected=true; } check(rejected,"unsupported mip count fails before GPU allocation");
    auto invalid=observed; invalid[1].coarse[2]=std::numeric_limits<float>::quiet_NaN(); rejected=false; try { (void)rows(invalid,5); } catch(const std::exception&) { rejected=true; } check(rejected,"nonfinite coarse derivative rejected before GPU allocation");
    std::cout<<"PASS: coarse sampling CPU="<<checks<<" devices=0 GLContexts=0\n";
}
}

#ifndef FIREDODO_IMPOSTOR_COARSE_SAMPLING_REPLAY_NO_MAIN
int wmain(int argc,wchar_t** argv)
{
    namespace test=coarse_sampling_replay; namespace sampling=sampling_replay; namespace json=boost::json;
    try {
        if(argc==2&&std::wstring(argv[1])==L"--cpu-only") { test::cpu(); return 0; }
        test::demand(argc==9&&std::wstring(argv[1])==L"--vertex"&&std::wstring(argv[3])==L"--material"&&std::wstring(argv[5])==L"--implicit-report"&&std::wstring(argv[7])==L"--output",
            "usage: --cpu-only | --vertex <bin> --material <bin> --implicit-report <completed-report> --output <newdir>");
        const auto vertexPath=std::filesystem::absolute(argv[2]),materialPath=std::filesystem::absolute(argv[4]),implicitPath=std::filesystem::absolute(argv[6]),output=std::filesystem::absolute(argv[8]);
        const auto vertexBytes=vertex_replay::read(vertexPath,firedodo_native::ImpostorVertexWitness::maxFileBytes),materialBytes=vertex_replay::read(materialPath,static_cast<std::size_t>(firedodo_native::ImpostorMaterialWitness::maxFileBytes));
        firedodo_native::ImpostorVertexWitness witness; firedodo_native::ImpostorMaterialWitness captured; std::string diagnostic;
        test::demand(firedodo_native::decodeImpostorVertexWitness(vertexBytes,witness,&diagnostic)&&vertex_replay::validInput(witness,diagnostic),"owned original vertex witness: "+diagnostic);
        test::demand(witness.formatVersion==2&&witness.nativeRasterPolicy==1,"owned original vertex v2 source raster policy1 required");
        test::demand(firedodo_native::decodeImpostorMaterialWitness(materialBytes,vertexBytes,captured,&diagnostic),"bound original material witness: "+diagnostic);
        firedodo_native::AvatarSnapshot source; test::demand(firedodo_native::rehydrateImpostorMaterialAvatar(captured,witness,source,&diagnostic),"original texture/sampler rehydration: "+diagnostic);
        const auto input=test::inputs(implicitPath,vertexBytes,materialBytes,witness); const auto& binding=captured.bindings[input.draw]; const auto samplerTexture=captured.samplerTextureIndices[binding.samplerIndex];
        const auto lastMip=static_cast<unsigned>(std::min(captured.textures[binding.textureIndex].mips.size(),captured.textures[samplerTexture].mips.size())-1); const auto table=test::rows(input.observed,lastMip);
        std::vector<sampling::Sample> fixed; for(const auto& row:table) fixed.push_back(row.sample);
        raster_replay::Files files(output); vertex_replay::GLContext context; vertex_replay::GLReplay identity;
        const auto callback=vertex_replay::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback"); callback(impostor_raster_gpu_test::observeGL,nullptr); glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        impostor_test::Oracle stock; sampling::GLFixed gl(stock); raster_replay::NativeRaster native(identity.luid); sampling::status(native.info->SetMessageCountLimit(100000),"retain every native diagnostic message"); impostor_raster_gpu_test::retainedDebug=native.info;
        const auto glImage=gl.run(witness,captured,input.draw,fixed),nativeImage=sampling::runNative(native,source,input.draw,fixed);
        const bool echo=sampling::exactEcho(glImage,fixed)&&sampling::exactEcho(nativeImage,fixed); const auto messages=impostor_raster_gpu_test::debugMessages(); json::array glErrors;
        for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR) break; glErrors.push_back(error); if(at==63) impostor_raster_gpu_test::glRetentionFailure=true; }
        const bool technical=echo&&messages.empty()&&impostor_raster_gpu_test::glCorrectnessIssues==0&&!impostor_raster_gpu_test::glRetentionFailure&&glErrors.empty();
        std::vector<std::uint8_t> constants; for(const auto& row:table) { const auto* start=reinterpret_cast<const std::uint8_t*>(row.sample.input.data()); constants.insert(constants.end(),start,start+48); } files.write("inputs.f32",constants.data(),constants.size());
        json::array rows;
        for(std::size_t at=0;at<table.size();++at) { const auto& row=table[at]; const auto& a=glImage.colors[0][at]; const auto& b=nativeImage.colors[0][at]; bool different=false; float error=0;
            for(unsigned lane=0;lane<4;++lane) { different|=vertex_replay::bits(a[lane])!=vertex_replay::bits(b[lane]); error=std::max(error,std::abs(a[lane]-b[lane])); }
            rows.push_back(json::object{{"index",at},{"method",row.dxOrigin.empty()?"level":"grad"},{"uvOrigin",row.sample.uvOrigin},{"dxOrigin",row.dxOrigin.empty()?json::value(nullptr):json::value(row.dxOrigin)},
                {"dyOrigin",row.dyOrigin.empty()?json::value(nullptr):json::value(row.dyOrigin)},{"lodOrigin",row.sample.lodOrigin.empty()?json::value(nullptr):json::value(row.sample.lodOrigin)},
                {"inputValues",sampling::values(row.sample.input.data(),12)},{"inputBits",sampling::bits(row.sample.input.data(),12)},{"glValues",sampling::values(a.data(),4)},{"glBits",sampling::bits(a.data(),4)},{"nativeValues",sampling::values(b.data(),4)},{"nativeBits",sampling::bits(b.data(),4)},
                {"bitDifferent",different},{"maxAbs",error},{"rgbDistances",json::object{{"glToGLImplicit",test::distance(a,input.observed[0].rgba)},{"glToNativeImplicit",test::distance(a,input.observed[1].rgba)},
                    {"nativeToGLImplicit",test::distance(b,input.observed[0].rgba)},{"nativeToNativeImplicit",test::distance(b,input.observed[1].rgba)}}}}); }
        json::object shaders; const std::array<std::pair<const char*,std::string>,3> sources{{{"sampling.hlsl",sampling::samplingHLSL},{"sampling-vs.glsl",sampling::samplingVS},{"sampling-fs.glsl",sampling::samplingFS}}};
        for(const auto& item:sources) { const std::vector<std::uint8_t> bytes(item.second.begin(),item.second.end()); files.write(item.first,bytes.data(),bytes.size()); shaders[item.first]=material_replay::proof(item.first,bytes); }
        json::array swizzle; for(auto value:witness.states[input.draw].textureSwizzle) swizzle.push_back(value); json::object references;
        for(unsigned api=0;api<2;++api) references[api==0?"gl":"native"]=json::object{{"rgbaValues",sampling::values(input.observed[api].rgba.data(),4)},{"rgbaBits",sampling::bits(input.observed[api].rgba.data(),4)},{"alphaCompared",false}};
        const auto comparison=sampling::comparison(glImage,nativeImage);
        json::object report{{"schema","firedodo-impostor-coarse-sampling-replay-v1"},{"diagnosticOnly",true},{"parityAccepted",false},{"noProductionAcceptance",true},{"technicalStatus",technical?"complete":"failed"},
            {"identity",input.report.at("identity")},{"snapshotIdentity",input.report.at("snapshotIdentity")},{"sourceFrame",witness.snapshotIdentity.frame},{"width",512},{"height",512},{"sourceExtent",json::object{{"width",512},{"height",512}}},
            {"samplingTargetExtent",json::object{{"width",fixed.size()},{"height",1}}},{"sampleCount",fixed.size()},{"sourceDrawIndex",input.draw},{"textureIndex",binding.textureIndex},{"samplerIndex",binding.samplerIndex},{"samplerTextureIndex",samplerTexture},{"swizzle",std::move(swizzle)},{"lastAccessibleMip",lastMip},
            {"sourcePixel",json::object{{"x",input.x},{"y",input.y},{"rows","top-first"}}},{"materialProvenance",material_replay::textureProofs(captured)},{"inputVertex",material_replay::proof(vertexPath,vertexBytes)},{"inputMaterial",material_replay::proof(materialPath,materialBytes)},
            {"inputImplicitReport",material_replay::proof(implicitPath,input.reportBytes)},{"inputUVReport",material_replay::proof(input.uvPath,input.uvBytes)},{"implicitArtifactInputs",input.artifacts},{"implicitReferences",std::move(references)},
            {"inputConstants",material_replay::proof("inputs.f32",constants)},{"inputLayout","12 little-endian IEEE754 binary32 words: u,v,dxU,dxV,dyTopU,dyTopV,LOD,mode(0level1grad),0,0,0,0"},
            {"shaderArtifacts",std::move(shaders)},{"samples",std::move(rows)},{"comparison",comparison},{"outputs",json::object{{"gl",sampling::save(files,"gl",glImage)},{"native",sampling::save(files,"native",nativeImage)}}},
            {"gpuInputEchoExact",echo},{"allSamplesSaved",true},{"allSampleBitsRetained",true},{"sameCPUInputBitsBothAPIs",true},{"observedUVAsDiagnosticConstants",true},{"observedCoarseAsDiagnosticConstants",true},{"originalTextureMipBytes",true},{"implicitRGBUsedOnlyForComparison",true},
            {"GLSceneColorDepthInputs",0},{"productionRendererChanged",false},{"geometryInputs",0},{"interpolatedVaryingInputs",0},{"blending",false},{"alphaDiscard",false},{"dither",false},{"framebufferSrgb",false},{"alphaComparedToImplicit",false},
            {"originalViewerCompilerContext",false},{"samePhysicalAdapterByLuid",true},{"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
            {"primitiveIdentityMeasured",false},{"hardwareMipWeightMeasured",false},{"causalParityAccepted",false},{"estimatedLODIsHardwareMipWeight",false},{"sampleControlsProveImplicitSampling",false},{"queryPairSemanticsIdenticalByAssumption",false},
            {"fullSourceParityStatus","not-accepted-diagnostic-sampler-only"},{"fullSceneParityStatus","not-measured"},{"querySemantics",input.report.at("querySemantics")},
            {"derivativeOrientation","CPU dy is top-first; native SampleGrad uses dyTop, GL textureGrad uses -dyTop; sign reversal of an entire derivative vector preserves isotropic footprint"},
            {"limitations","raw fixed-input samples disable blending/discard while original implicit RT0 retains its blend and masks; RGB distances exclude alpha and are diagnostic observations, not proof of common primitive identity, original compiler equivalence, hardware mip weights or causal parity"},
            {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",impostor_raster_gpu_test::glMessages()},{"GLGetErrors",std::move(glErrors)},{"GLCorrectnessIssues",impostor_raster_gpu_test::glCorrectnessIssues},
            {"GLDriverPerformanceObservations",impostor_raster_gpu_test::glDriverPerformance},{"GLNotifications",impostor_raster_gpu_test::glOtherNotifications},{"GLRetentionFailure",impostor_raster_gpu_test::glRetentionFailure}};
        const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true;
        std::cout<<"MEASURE coarse crossfeed="<<json::serialize(comparison)<<'\n'; test::demand(technical,"exact constant echoes and zero API correctness issues required; numeric RGB residuals retained");
        std::cout<<"PASS: coarse sampler controls complete; report="<<output.u8string()<<"/report.json\n"; impostor_raster_gpu_test::retainedDebug.Reset(); return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n'; try { if(impostor_raster_gpu_test::retainedDebug) (void)impostor_raster_gpu_test::debugMessages(); } catch(...) {}
        impostor_raster_gpu_test::retainedDebug.Reset(); return 1; }
}
#endif // FIREDODO_IMPOSTOR_COARSE_SAMPLING_REPLAY_NO_MAIN
