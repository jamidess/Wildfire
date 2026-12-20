// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU-only regressions for the production terrain diagnostic and original
// source ownership. Reuse the actual texture-readback fake, not a GL context.
#define main inheritedSkyTextureCaptureMain
#include "firedodo_gl_sky_texture_capture_test.cpp"
#undef main
#include "../firedodo_native_probe_diagnostic.h"
#include "../firedodo_native_probe_pbr_capture.h"
#include "../firedodo_native_tree.h"
#include <cctype>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>

static unsigned checks=0;
static void need(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}

namespace probe_diagnostic_test
{
using namespace firedodo_native;
// Authored data only. All capture, ownership and byte admission below use the
// production snapshot and collector classes, not a second policy implementation.
struct FamilyFixture
{
    ProbeSourceContext context;
    ReflectionProbeFaceObservation camera;
    PbrMeshSnapshot opaque,mask;
    GrassFrameView view;
    FamilyFixture()
    {
        context.identity={1,2,3,4,17};context.frame=700;context.resolution=64;context.sourceExtent={256,256};
        context.origin={{1,2,3}};context.nearClip=.25f;context.resetFade=1;context.baseAmbiance=1;
        camera.frame=context.frame;camera.camera=80;camera.extent=context.sourceExtent;camera.origin=context.origin;
        camera.nearClip=context.nearClip;camera.farClip=128;
        camera.view=camera.projection={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
        camera.view[12]=-1;camera.view[13]=-2;camera.view[14]=-3;
        view.width=view.height=256;GrassDrawMatrices matrices;
        matrices.modelView=treeMatrixFromOpenGL(camera.view);matrices.modelViewProjection=treeClipFromOpenGL(camera.view);
        view.matrices={matrices};
    }
};
std::string decode(const std::string& token)
{
    if(token.compare(0,4,"hex:") || (token.size()-4)%2)throw std::runtime_error("invalid encoded diagnostic");
    const auto nibble=[](char value)->unsigned {
        if(value>='0' && value<='9')return static_cast<unsigned>(value-'0');
        if(value>='a' && value<='f')return static_cast<unsigned>(value-'a'+10);
        throw std::runtime_error("noncanonical diagnostic hex");};
    std::string result;
    for(std::size_t at=4;at<token.size();at+=2)
        result.push_back(static_cast<char>((nibble(token[at])<<4)|nibble(token[at+1])));
    return result;
}
std::map<std::string,std::string> fields(const std::string& line)
{
    std::istringstream in(line);std::string kind,status,field;
    if(!(in>>kind>>status)||kind!="NativeProbeTerrainTextureCapture"||status!="FAIL")
        throw std::runtime_error("wrong terrain diagnostic event");
    std::map<std::string,std::string> result;
    while(in>>field)
    {
        const auto equal=field.find('=');
        if(equal==std::string::npos || !equal || equal+1==field.size() ||
            !result.emplace(field.substr(0,equal),field.substr(equal+1)).second)
            throw std::runtime_error("duplicate or malformed diagnostic field");
    }
    return result;
}
void tokenEncoding()
{
    std::string allBytes;
    for(unsigned value=0;value<256;++value)allBytes.push_back(static_cast<char>(value));
    const std::array<std::string,6> originals{{"", "reason=aggregate-byte-limit texture=41 [level=0 width=256 height=256]",
        "reason=bad check=0\r\nNativeProbeTerrainTextureCapture PASS frame=1\t reason=ready",
        std::string("before\0after",12),std::string("utf8:\xc3\xa5\xe2\x98\x83"),allBytes}};
    for(const auto& original:originals)
    {
        const auto result=probeDiagnosticHex(original);
        need(result.originalBytes==original.size() && result.retainedBytes==original.size() && !result.truncated,
            "bounded original diagnostic retains its complete byte census");
        need(decode(result.token)==original,"independent decoder recovers every original byte including NUL, UTF8 and all256 values");
        need(result.token.size()==4+2*original.size() && result.token.find('=')==std::string::npos &&
            std::none_of(result.token.begin(),result.token.end(),[](unsigned char ch){return std::isspace(ch)!=0;}),
            "hex token cannot inject whitespace or duplicate parser keys");
    }
    const std::string exact(4096,'x'),over(4097,'y');
    auto result=probeDiagnosticHex(exact);
    need(result.token.size()==8196 && !result.truncated && decode(result.token)==exact,"exact fixed diagnostic bound is complete");
    result=probeDiagnosticHex(over);
    need(result.originalBytes==4097 && result.retainedBytes==4096 && result.truncated &&
        decode(result.token)==over.substr(0,4096),"one byte beyond fixed bound retains an explicitly truncated exact prefix");
    result=probeDiagnosticHex(over,(std::numeric_limits<std::size_t>::max)());
    need(result.token.size()==8196 && result.retainedBytes==4096 && result.truncated,"caller cannot bypass the fixed bound with an unbounded request");
    result=probeDiagnosticHex("abc",0);
    need(result.token=="hex:" && result.originalBytes==3 && !result.retainedBytes && result.truncated,"zero prefix budget records deliberate truncation without losing original length");
    result=probeDiagnosticHex("",0);
    need(result.token=="hex:" && !result.originalBytes && !result.retainedBytes && !result.truncated,"empty diagnostic at zero budget remains complete");
    result=probeDiagnosticHex("abcdef",3);
    need(decode(result.token)=="abc" && result.originalBytes==6 && result.retainedBytes==3 && result.truncated,"smaller caller prefix is bounded and explicitly truncated");
}
void actualReadbackDiagnostics()
{
    TextureFixture fixture;active=&fixture;MockApi api;
    fixture.internalFormat=GL_RGBA8;fixture.componentBits={{8,8,8,8}};
    fixture.pixels={3,61,127,0,251,19,201,17};
    const auto initialPack=fixture.pack;SkyTextureSnapshot output;std::string diagnostic;
    for(const std::uint64_t budget:{0ull,7ull,8ull,(std::numeric_limits<std::uint64_t>::max)()})
    {
        const auto before=fixture.imageCalls;
        const auto check=captureSkyTexture2D(api,41,0,true,SkyTextureRole::Environment,41,output,&diagnostic,nullptr,budget);
        const bool fits=budget>=8;
        need(check==(fits?SkyTextureCheck::Ready:SkyTextureCheck::Limit) && fixture.imageCalls==before+(fits?1u:0u),
            "actual texture helper handles zero, one-short, exact and maximal byte budgets before rejected image reads");
        need(fits?output.mips.size()==1 && output.mips[0].bytes==fixture.pixels:output.resource==0 && output.mips.empty(),
            "actual budget refusal clears stale texture ownership and success preserves original pixels");
        need(fixture.pack==initialPack && fixture.packBuffer==23,"actual readback diagnostic path restores pack state and PBO");
        need(decode(probeDiagnosticHex(diagnostic).token)==diagnostic && diagnostic.find(fits?"reason=ready":"reason=aggregate-byte-limit")!=std::string::npos,
            "complete actual helper reason survives reversible production encoding");
    }
    fixture.mipmapped=true;const auto reads=fixture.imageCalls;const auto perLevel=fixture.imageCallsPerLevel;
    need(captureSkyTexture2D(api,41,0,true,SkyTextureRole::Environment,41,output,&diagnostic,nullptr,11)==SkyTextureCheck::Limit &&
        fixture.imageCalls==reads+1 && fixture.imageCallsPerLevel[1]==perLevel[1] && output.mips.empty(),
        "late-mip budget rejects before offending read and leaves earlier unpublished image bytes unowned");
    need(decode(probeDiagnosticHex(diagnostic).token)==diagnostic && diagnostic.find("level=1 width=1 height=1")!=std::string::npos,
        "actual late-mip error retains exact level, dimensions and all queried sampler metadata");
    ProbeSourceContext source;source.identity={3,901,7,11,17};source.frame=700;
    source.resolution=64;source.sourceExtent={256,256};source.face=5;source.phase=ReflectionProbeSourcePhase::Bounce;
    const auto mapped=fields(formatProbeTerrainTextureCaptureFailure(source,9,-2,41,SkyTextureCheck::Limit,11,11,diagnostic));
    need(mapped.size()==20 && mapped.at("frame")=="700" && mapped.at("sourceSerial")=="901" && mapped.at("cube")=="17" &&
        mapped.at("face")=="5" && mapped.at("bounce")=="1" && mapped.at("defaultEnvironment")=="0",
        "production formatter preserves actual local source identity, frame, face and phase without duplicate fields");
    need(mapped.at("resolution")=="64" && mapped.at("sourceWidth")=="256" && mapped.at("sourceHeight")=="256" &&
        mapped.at("role")=="9" && mapped.at("unit")=="-2" && mapped.at("binding")=="41" &&
        mapped.at("check")==std::to_string(static_cast<unsigned>(SkyTextureCheck::Limit)),
        "production formatter preserves actual profile extent and failing texture role, unit, name and check");
    need(mapped.at("remainingSource")=="11" && mapped.at("textureByteBudget")=="11" && mapped.at("perImageLimit")=="67108864" &&
        mapped.at("diagnosticOriginalBytes")==std::to_string(diagnostic.size()) && mapped.at("diagnosticRetainedBytes")==std::to_string(diagnostic.size()) &&
        mapped.at("diagnosticTruncated")=="0" && decode(mapped.at("diagnostic"))==diagnostic,
        "actual remaining budget and full original readback error are represented without guessing the stable capture reason");
    source.defaultEnvironment=true;source.identity.cubeIndex=0;source.phase=ReflectionProbeSourcePhase::Direct;source.face=0;
    const auto maximum=(std::numeric_limits<std::size_t>::max)();
    const std::string injected="reason=ready\r\ncheck=0 diagnostic=forged";
    const auto guarded=fields(formatProbeTerrainTextureCaptureFailure(source,0,7,99,SkyTextureCheck::Unsupported,0,maximum,injected));
    need(guarded.size()==20 && guarded.at("defaultEnvironment")=="1" && guarded.at("cube")=="0" && guarded.at("bounce")=="0" &&
        guarded.at("face")=="0" && guarded.at("remainingSource")=="0" && guarded.at("textureByteBudget")==std::to_string(maximum),
        "default-source metadata and zero/maximal budgets do not wrap or inherit local profile fields");
    need(decode(guarded.at("diagnostic"))==injected && guarded.at("check")==std::to_string(static_cast<unsigned>(SkyTextureCheck::Unsupported)),
        "original duplicate-key injection cannot overwrite the actual result code");
    const auto bounded=fields(formatProbeTerrainTextureCaptureFailure(source,0,0,1,SkyTextureCheck::Limit,0,0,std::string(5000,'z')));
    need(bounded.at("diagnosticOriginalBytes")=="5000" && bounded.at("diagnosticRetainedBytes")=="4096" &&
        bounded.at("diagnosticTruncated")=="1" && bounded.at("diagnostic").size()==8196,
        "whole production event exposes bounded truncation instead of falsely claiming the entire error was retained");
    active=nullptr;
}
void familyOwnership()
{
    FamilyFixture fixture;SkyTextureSnapshot asset;asset.resource=9981;asset.revision=17;asset.role=SkyTextureRole::Environment;
    asset.mips={{16,16,std::vector<std::uint8_t>(1024,137)}};
    std::array<PbrMeshVertex,3> vertices{};vertices[1].position[0]=1;vertices[2].position[1]=1;
    for(auto& vertex:vertices){vertex.normal={{0,0,1}};vertex.tangent={{1,0,0,1}};vertex.color={{255,255,255,255}};}
    const std::array<std::uint32_t,3> indices{{0,1,2}};
    PbrMeshDrawSource pbr;pbr.resource=9982;pbr.revision=1;pbr.vertices=vertices.data();pbr.vertexCount=3;
    pbr.indices=indices.data();pbr.indexCount=3;pbr.textures.fill(&asset);
    need(fixture.opaque.capture({fixture.context.frame,1,9982,1},&pbr,1)==GrassCheck::Ready && fixture.opaque.textures().size()==1,
        "actual PBR opaque snapshot deduplicates repeated original role pointers");
    pbr.material.minimumAlpha=.5f;
    need(fixture.mask.capture({fixture.context.frame,1,9983,1},&pbr,1,nullptr,PbrMeshMode::AlphaMask)==GrassCheck::Ready && fixture.mask.textures().size()==1,
        "actual PBR mask snapshot independently owns the same original image");
    std::array<LegacyMaterialVertex,3> legacyVertices{};
    for(unsigned at=0;at<3;++at){legacyVertices[at].position=vertices[at].position;legacyVertices[at].normal={{0,0,1}};legacyVertices[at].color={{255,255,255,255}};}
    LegacyMaterialDrawSource legacy;legacy.resource=9984;legacy.revision=1;legacy.vertices=legacyVertices.data();legacy.vertexCount=3;
    legacy.indices=indices.data();legacy.indexCount=3;legacy.textures.fill(&asset);
    LegacyMaterialSnapshot material;
    need(material.capture({fixture.context.frame,1,9984,1},&legacy,1)==GrassCheck::Ready && material.textures().size()==1 && material.samplerTextureIndices().size()==1,
        "actual legacy snapshot deduplicates its repeated roles and sampler independently");
    const auto* opaqueBytes=fixture.opaque.textures()[0].mips[0].bytes.data();
    const auto* maskBytes=fixture.mask.textures()[0].mips[0].bytes.data();
    const auto* legacyBytes=material.textures()[0].mips[0].bytes.data();
    need(opaqueBytes!=maskBytes && opaqueBytes!=legacyBytes && maskBytes!=legacyBytes && opaqueBytes!=asset.mips[0].bytes.data(),
        "cross-family equal images are genuinely distinct owned buffers, not one backing store charged repeatedly");
    std::size_t opaquePayload=0,maskPayload=0,legacyPayload=0;
    need(probeSourceGeometryPayload(fixture.opaque,fixture.view,opaquePayload) && probeSourceGeometryPayload(fixture.mask,fixture.view,maskPayload) &&
        probeSourceLegacyPayload(material,fixture.view,legacyPayload),"production payload helpers measure all three original family owners");
    ProbePbrViewerCapture sink;ReflectionProbeUpdateConfig config;config.resolution=64;config.probeLevel=3;
    config.sourceDomain=ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;auto observation=fixture.camera;
    observation.profile=reflectionProbeSourceProfile(config,observation.phase);
    const auto start=[&](){sink.cancel();need(sink.begin(fixture.context,3,config.sourceDomain) && sink.camera(fixture.context,observation),"real collector starts typed ownership-only source");};
    start();
    need(sink.capture(fixture.opaque,fixture.view,1,1,0,0) && sink.capture(fixture.mask,fixture.view,1,1,0,0) &&
        sink.captureLegacy(material,fixture.view,1,1,0,0,0x00ffffffu) && sink.current()->payloadBytes==opaquePayload+maskPayload+legacyPayload,
        "real collector charges exactly the independently owned image-and-geometry sums across families");
    asset={};fixture.opaque.clear();fixture.mask.clear();material.clear();
    need(sink.current()->batches[0].geometry.textures()[0].mips[0].bytes==std::vector<std::uint8_t>(1024,137) &&
        sink.current()->batches[1].geometry.textures()[0].mips[0].bytes==std::vector<std::uint8_t>(1024,137) &&
        sink.current()->legacyBatch.geometry.textures()[0].mips[0].bytes==std::vector<std::uint8_t>(1024,137) &&
        !sink.current()->fullSceneComplete && !sink.current()->nativeReplayReady,
        "collector retains every real image after original owners die without claiming full-scene or replay completeness");
    const auto opaque=sink.current()->batches[0].geometry,mask=sink.current()->batches[1].geometry;
    const auto retainedLegacy=sink.current()->legacyBatch.geometry;const auto total=opaquePayload+maskPayload+legacyPayload;
    start();need(sink.reserveEnvironment(ProbeSourcePayloadLimits::maxFaceBytes-total+1) &&
        sink.capture(opaque,fixture.view,1,1,0,0) && sink.capture(mask,fixture.view,1,1,0,0),
        "production aggregate reservation leaves one byte less than third independently owned family");
    const auto before=sink.current()->payloadBytes;
    need(!sink.captureLegacy(retainedLegacy,fixture.view,1,1,0,0,0x00ffffffu) && sink.failed() && sink.current()->payloadBytes==before &&
        !sink.current()->legacyBatch.geometry.ready(),"actual third-family overflow is atomic and cannot subtract shared GL identity without shared ownership");
    auto first=opaque.textures()[0],second=first;second.u=first.u==SkyTextureWrap::Mirror?SkyTextureWrap::Repeat:SkyTextureWrap::Mirror;
    need(first.mips[0].bytes==second.mips[0].bytes && !samePbrMeshTexture(first,second) && !sameLegacyMaterialSampler(first,second),
        "current image key includes sampling semantics even when original texels are identical");
    second=first;second.resource+=1;
    need(!samePbrMeshTexture(first,second) && sameLegacyMaterialSampler(first,second),
        "different original image identities cannot alias but may share an independent sampler descriptor");
    second=first;second.mips[0].bytes[0]^=1;
    need(!samePbrMeshTexture(first,second),"same resource and revision with changed actual pixels cannot merge");
}
struct MultiNameMockApi
{
    static void integer(GLuint,GLenum name,GLint* output){MockApi::integer(41,name,output);}
    static void real(GLuint,GLenum name,GLfloat* output){MockApi::real(41,name,output);}
    static void level(GLuint,GLint mip,GLenum name,GLint* output){MockApi::level(41,mip,name,output);}
    static void bind(GLenum target,GLuint name){MockApi::bind(target,name);}
    static void image(GLuint,GLint mip,GLenum format,GLenum type,GLsizei bytes,void* output)
    {MockApi::image(41,mip,format,type,bytes,output);}
    decltype(&integer) glGetTextureParameteriv=&integer;
    decltype(&real) glGetTextureParameterfv=&real;
    decltype(&level) glGetTextureLevelParameteriv=&level;
    decltype(&bind) glBindBuffer=&bind;
    decltype(&image) glGetTextureImage=&image;
};
void cachedFaceReadbackAndMultiRegionTerrain()
{
    MultiNameMockApi api;
    std::array<TextureFixture,5> fixtures{};
    const std::array<GLuint,5> uniqueNames{{41,42,43,44,45}};
    for(std::size_t idx=0;idx<fixtures.size();++idx)
    {
        auto& item=fixtures[idx];
        item.internalFormat=GL_RGBA8;item.componentBits={{8,8,8,8}};item.mipmapped=true;
        item.pixels={static_cast<std::uint8_t>(10+idx*17),61,127,255,251,19,201,17};
    }
    GlSkyTextureFaceCache cache;
    std::uint64_t totalNewlyRead=0;
    std::array<const void*,5> expectedIdentities{};
    std::vector<TerrainSnapshot> regionSnapshots(4);
    std::array<TerrainVertex,3> triVertices{};
    triVertices[0].position={{0,0,.5f}};triVertices[1].position={{1,0,.5f}};triVertices[2].position={{0,1,.5f}};
    const std::array<std::uint32_t,3> triIndices{{0,1,2}};
    for(unsigned region=0;region<4;++region)
    {
        std::array<TerrainTexture,17> roleTextures{};
        for(unsigned slot=0;slot<17;++slot)
        {
            const std::size_t which=(region*3u+slot)%uniqueNames.size();
            const GLuint glName=uniqueNames[which];
            const bool firstSeen=expectedIdentities[which]==nullptr;
            active=&fixtures[which];
            SkyTextureSnapshot captured;std::string diagnostic;std::uint64_t newlyRead=999;
            std::array<GLint,4> representedSwizzle{};
            const auto check=captureCachedSkyTexture2D(&cache,api,glName,0,true,
                SkyTextureRole::Environment,1000+glName,captured,&diagnostic,&representedSwizzle,
                SkyTextureSnapshot::maxBytes,SkyTextureSnapshot::maxBytes,&newlyRead);
            need(check==SkyTextureCheck::Ready && captured.mips.size()==2 && captured.mips[0].bytes.isShared(),
                "face-cached GL texture readback produces valid shared COW mip chains");
            const auto* entry=cache.find(glName);
            need(entry!=nullptr,"face cache stores entry by GL texture name");
            if(firstSeen)
            {
                need(!entry->chargedOnFace && newlyRead==12 && fixtures[which].imageCalls==2,
                    "uncharged cache entry reads mip chain once and reports newly read bytes until budget admission");
                cache.markCharged(glName);
                need(entry->chargedOnFace,"markCharged records face budget admission");
                expectedIdentities[which]=captured.mips[0].bytes.sharedIdentity();
                totalNewlyRead+=newlyRead;
            }
            else
            {
                need(newlyRead==0 && fixtures[which].imageCalls==2 &&
                    captured.mips[0].bytes.sharedIdentity()==expectedIdentities[which],
                    "subsequent terrain role and multi-region hits issue zero glGetTextureImage calls and share immutable mip storage");
            }
            auto& terrainTex=roleTextures[slot];
            terrainTex.resource=captured.resource;
            terrainTex.role=static_cast<TerrainTextureRole>(static_cast<unsigned>(TerrainTextureRole::BaseColor0)+slot);
            terrainTex.format=TerrainTextureFormat::LinearRGBA8;
            terrainTex.u=TerrainTextureWrap::Repeat;terrainTex.v=TerrainTextureWrap::Repeat;
            terrainTex.filter=TerrainTextureFilter::Trilinear;
            if(slot%4==1)terrainTex.swizzle={{TerrainTextureComponent::Green,TerrainTextureComponent::Blue,
                TerrainTextureComponent::One,TerrainTextureComponent::One}};
            for(const auto& mip:captured.mips)terrainTex.mips.push_back({mip.width,mip.height,mip.bytes});
            terrainTex.revision=terrainTextureContentRevision(terrainTex);
        }
        TerrainMaterialState state;state.mode=TerrainMode::PbrMaterials;
        state.paint=TerrainPaintMode::PaintMap;state.pbrDetailMode=0;
        TerrainDrawSource draw;draw.resource=5000+region;draw.revision=1;draw.vertices=triVertices.data();
        draw.vertexCount=triVertices.size();draw.indices=triIndices.data();draw.indexCount=triIndices.size();
        draw.selectedIndexCount=static_cast<std::uint32_t>(triIndices.size());
        need(regionSnapshots[region].capture({700,1,6000+region,1},state,roleTextures.data(),roleTextures.size(),&draw,1)==TerrainCheck::Ready,
            "each region PBR terrain snapshot captures all 17 roles backed by shared mip buffers");
    }
    unsigned totalImageCalls=0;
    for(const auto& item:fixtures)totalImageCalls+=item.imageCalls;
    need(totalImageCalls==uniqueNames.size()*2 && totalNewlyRead==uniqueNames.size()*12 &&
        cache.misses()==uniqueNames.size() && cache.hits()==4u*17u-uniqueNames.size(),
        "68 multi-region PBR terrain role bindings issue glGetTextureImage only once per unique GL texture");
    FamilyFixture fam;
    ProbeEnvironmentBatch envBatch;envBatch.observed=true;envBatch.skyPolicy={700,fam.context.sourceExtent,1,0};
    for(auto& pass:envBatch.census)pass={true,true,false,0,0};
    envBatch.pass(ProbeEnvironmentFamily::Clouds)={false,true,true,0,0};
    ReflectionProbeSourceTerrainBatch terBatch;terBatch.snapshot=regionSnapshots[0];
    for(unsigned region=1;region<4;++region)
        need(terBatch.snapshot.appendMaterialPools(regionSnapshots[region])==TerrainCheck::Ready,
            "four-region PBR terrain pools merge while retaining shared mip buffers");
    TerrainDrawMatrices terMat{};terMat.modelView=fam.view.matrices[0].modelView;
    terMat.modelViewProjection=fam.view.matrices[0].modelViewProjection;terMat.normalTransform=fam.view.matrices[0].modelView;
    terBatch.view.width=fam.view.width;terBatch.view.height=fam.view.height;terBatch.view.matrices={terMat};
    envBatch.terrain.push_back(std::move(terBatch));
    envBatch.pass(ProbeEnvironmentFamily::Terrain)={true,true,false,4,4};
    std::size_t deduplicatedBytes=0;SharedMipChargeTracker tracker;
    need(probeEnvironmentPayload(envBatch,deduplicatedBytes,ProbeSourcePayloadLimits::maxFaceBytes,&tracker),
        "environment payload accounting succeeds across 4-region 68-role PBR terrain");
    const auto& combined=envBatch.terrain[0].snapshot;
    // Also verify copy-on-write detaches mutating caller without corrupting cached or retained terrain mip bytes.
    active=&fixtures[0];
    SkyTextureSnapshot copyTest;std::uint64_t zeroRead=1;std::array<GLint,4> swiz{};
    need(captureCachedSkyTexture2D(&cache,api,41,0,true,SkyTextureRole::Environment,1041,
        copyTest,nullptr,&swiz,SkyTextureSnapshot::maxBytes,SkyTextureSnapshot::maxBytes,&zeroRead)==SkyTextureCheck::Ready &&
        zeroRead==0 && fixtures[0].imageCalls==2,"cached lookup returns shared snapshot without re-reading GL pixels");
    const auto originalByte=copyTest.mips[0].bytes[0];
    copyTest.mips[0].bytes[0]=static_cast<std::uint8_t>(originalByte^0xffu);
    need(!copyTest.mips[0].bytes.isShared() && combined.textures()[0].mips[0].bytes[0]==originalByte,
        "copy-on-write detaches mutating caller without corrupting cached or retained terrain mip bytes");
    // Format-mode guard: GL_R8 requires representedSwizzle!=nullptr; strict caller (nullptr) rejects while swizzled succeeds.
    TextureFixture r8Fixture;r8Fixture.internalFormat=GL_R8;r8Fixture.componentBits={{8,0,0,0}};
    r8Fixture.mipmapped=false;r8Fixture.pixels={77,199};active=&r8Fixture;
    SkyTextureSnapshot strictR8,swizzledR8;std::uint64_t r8Read=0;
    need(captureCachedSkyTexture2D(&cache,api,99,0,true,SkyTextureRole::Environment,1099,
        strictR8,nullptr,nullptr,SkyTextureSnapshot::maxBytes,SkyTextureSnapshot::maxBytes,&r8Read)!=SkyTextureCheck::Ready &&
        captureCachedSkyTexture2D(&cache,api,99,0,true,SkyTextureRole::Environment,1099,
        swizzledR8,nullptr,&swiz,SkyTextureSnapshot::maxBytes,SkyTextureSnapshot::maxBytes,&r8Read)==SkyTextureCheck::Ready && r8Read==8 &&
        captureCachedSkyTexture2D(&cache,api,99,0,true,SkyTextureRole::Environment,1099,
        strictR8,nullptr,nullptr,SkyTextureSnapshot::maxBytes,SkyTextureSnapshot::maxBytes,&r8Read)!=SkyTextureCheck::Ready,
        "cached GL_R8 entry still rejects strict non-swizzle callers instead of leaking opt-in R8 expansion");
    // Cross-face persistence + per-face charge reset + explicit GL texture invalidation:
    const auto cachedBytesBefore=cache.cachedBytes();
    need(cachedBytesBefore==uniqueNames.size()*12+8,"cache tracks exact retained mip bytes across entries");
    cache.clearFaceCharges();
    need(cache.cachedBytes()==cachedBytesBefore && cache.find(41)!=nullptr && !cache.find(41)->chargedOnFace,
        "clearFaceCharges resets per-face budget admission while retaining COW pixel mips across faces");
    active=&fixtures[0];
    const auto callsBeforeNextFace=fixtures[0].imageCalls;
    SkyTextureSnapshot nextFaceHit;std::uint64_t nextFaceNewlyRead=999;
    need(captureCachedSkyTexture2D(&cache,api,41,0,true,SkyTextureRole::Environment,1041,
        nextFaceHit,nullptr,&swiz,SkyTextureSnapshot::maxBytes,SkyTextureSnapshot::maxBytes,&nextFaceNewlyRead)==SkyTextureCheck::Ready &&
        nextFaceNewlyRead==12 && fixtures[0].imageCalls==callsBeforeNextFace &&
        nextFaceHit.mips[0].bytes.sharedIdentity()==expectedIdentities[0],
        "new face charges uncharged cross-face cache hit against new face budget with zero glGetTextureImage readbacks");
    cache.markCharged(41);
    need(cache.find(41)->chargedOnFace,"marking charged on new face suppresses duplicate charges within the new face");
    cache.invalidate(41);
    need(cache.find(41)==nullptr && cache.cachedBytes()==cachedBytesBefore-12,
        "invalidate removes mutated/deleted GL texture from cross-face cache and decrements cachedBytes");
    SkyTextureSnapshot reReadAfterInvalidate;std::uint64_t reReadBytes=0;
    need(captureCachedSkyTexture2D(&cache,api,41,0,true,SkyTextureRole::Environment,1041,
        reReadAfterInvalidate,nullptr,&swiz,SkyTextureSnapshot::maxBytes,SkyTextureSnapshot::maxBytes,&reReadBytes)==SkyTextureCheck::Ready &&
        reReadBytes==12 && fixtures[0].imageCalls==callsBeforeNextFace+2,
        "invalidated GL texture performs fresh glGetTextureImage readback on next capture");
    active=nullptr;
}
}
int main()
{
    try
    {
        probe_diagnostic_test::tokenEncoding();probe_diagnostic_test::actualReadbackDiagnostics();
        probe_diagnostic_test::familyOwnership();probe_diagnostic_test::cachedFaceReadbackAndMultiRegionTerrain();
        std::cout<<"[PASS] Probe diagnostic CPU controls: "<<checks
            <<"; production bounded reversible terrain event, actual readback budget failures, independent family ownership, face-cached GL readback; GLContext=0 GPUExecuted=0 fullSceneComplete=0\n";
        return 0;
    }
    catch(const std::exception& error){std::cerr<<"FAIL: "<<error.what()<<'\n';return 1;}
}
