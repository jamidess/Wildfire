// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_vertex_witness.h"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace impostor_vertex_witness_test
{
using namespace firedodo_native;
namespace wire=impostor_vertex_witness_detail;
static unsigned checks=0;
static void require(bool condition,const char* label)
{ ++checks; if(!condition) throw std::runtime_error(label); }
static constexpr std::array<float,16> unit{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
static float scalar(std::uint32_t bits)
{ float value=0; std::memcpy(&value,&bits,4); return value; }
static std::uint32_t bits(float value)
{ std::uint32_t result=0; std::memcpy(&result,&value,4); return result; }
static ImpostorGenerationSource source()
{
    SkyTextureSnapshot texture; texture.resource=901; texture.revision=2;
    texture.mips.push_back({1,1,{80,120,160,255}});
    std::array<AvatarVertex,3> vertices{};
    vertices[0].position={{-.5f,scalar(0x80000000u),0}};
    vertices[1].position={{.5f,-.5f,0}}; vertices[2].position={{.25f,.75f,0}};
    for(unsigned at=0;at<vertices.size();++at) {
        vertices[at].normal={{.2f,.1f,1.f}}; vertices[at].uv={{float(at)*.25f,scalar(1)}};
        vertices[at].weight=1.5f; vertices[at].clothing={{.01f,.02f,.03f,.5f}};
    }
    const std::array<std::uint32_t,3> indices{{2,0,1}};
    std::array<AvatarDrawSource,3> draws{};
    std::array<AvatarDrawMatrices,3> poses{};
    for(unsigned at=0;at<draws.size();++at) {
        auto& draw=draws[at]; draw.resource=1001+at; draw.revision=3+at;
        draw.vertices=vertices.data(); draw.vertexCount=vertices.size(); draw.indices=indices.data(); draw.indexCount=indices.size();
        draw.texture=&texture; draw.body=at!=0;
        draw.state.scope=AvatarDrawScope::ImpostorGeneration; draw.state.minimumAlpha=.2f+float(at)*.1f;
        draw.state.cullEnabled=at!=1; draw.state.cullFace=at==2?0x0404u:0x0405u;
        draw.state.frontFace=at==2?0x0900u:0x0901u;
        draw.state.textureSwizzle={{6405,6404,6403,6406}};
        draw.state.colorWriteMasks={{15,7,15,0}};
        if(at==2) {
            draw.state.transparentBody=true; draw.state.blendEnabled=true;
            draw.state.blendConstant={{.125f,.25f,.5f,.75f}};
            auto& blend=draw.state.blends[0]; blend.enabled=true;
            blend.sourceRgb=0x8001; blend.destinationRgb=0x0303;
            blend.sourceAlpha=1; blend.destinationAlpha=0;
            blend.equationRgb=0x8006; blend.equationAlpha=0x800b;
        }
        auto& pose=poses[at]; pose.body=draw.body; pose.cloth=at==1;
        pose.modelViewProjection=unit; pose.modelViewProjection[1]=.125f;
        pose.modelViewProjection[7]=scalar(0x80000000u);
        pose.normalTransform={{1,.125f,0,0,0,1,.25f,0,0,0,1,0}};
        pose.textureMatrix=unit; pose.textureMatrix[3]=.0625f;
        for(unsigned joint=0;joint<15;++joint) {
            pose.palette[joint]={{1,.125f,0,float(joint)*.01f}};
            pose.palette[joint+15]={{0,1,.25f,float(joint)*-.02f}};
            pose.palette[joint+30]={{0,0,1,-1.f-float(joint)*.03f}};
        }
        pose.wind={{.125f,.25f,.5f,.0625f}}; pose.sine={{1,2,3,.125f}}; pose.gravity={{0,0,-.125f,0}};
    }
    ImpostorGenerationSource result; result.identity={201,202,203,204};
    require(result.avatar.capture({301,302,303,304},draws.data(),draws.size())==GrassCheck::Ready,
        "fixture owns independently indexed rigid, cloth-body and transparent-body sources");
    result.view.width=17; result.view.height=29; result.view.matrices.assign(poses.begin(),poses.end());
    result.census.complete=true; result.census.rigidEyeDraws=1; result.census.opaqueBodyDraws=1;
    result.census.transparentBodyDraws=1;
    require(result.valid(),"fixture has complete real deferred source state without requiring a GPU");
    return result;
}
static std::vector<std::array<float,16>> projections(const ImpostorGenerationSource& input)
{
    std::vector<std::array<float,16>> result(input.avatar.draws().size());
    for(std::size_t at=0;at<result.size();++at) {
        for(unsigned lane=0;lane<16;++lane) result[at][lane]=float(at*16+lane)*.0625f;
        result[at][7]=scalar(0x80000000u); result[at][15]=scalar(1);
    }
    return result;
}
static void word(std::vector<std::uint8_t>& bytes,std::size_t at,std::uint64_t value,unsigned width=4)
{
    require(at+width<=bytes.size(),"wire mutation is inside its owned fixture bytes");
    for(unsigned lane=0;lane<width;++lane) bytes[at+lane]=static_cast<std::uint8_t>(value>>(lane*8));
}
static void checksum(std::vector<std::uint8_t>& bytes)
{ word(bytes,bytes.size()-wire::footerBytes,wire::hash(bytes,bytes.size()-wire::footerBytes),8); }
static std::vector<std::uint8_t> read(const std::filesystem::path& path)
{
    std::ifstream file(path,std::ios::binary); require(file.good(),"writer output can be independently read");
    return {std::istreambuf_iterator<char>(file),{}};
}
struct Directory
{
    std::filesystem::path path;
    explicit Directory(const char* suffix)
    {
        path=std::filesystem::current_path()/"build-vc170-64"/("impostor-vertex-witness-test-"+
            std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64())+"-"+suffix);
        require(std::filesystem::create_directory(path),"file test owns one fresh workspace directory");
    }
    ~Directory()
    {
        // Delete only this fixture's two fixed names. No recursive deletion.
        DeleteFileW((path/wire::binaryName).c_str()); DeleteFileW((path/wire::manifestName).c_str());
        RemoveDirectoryW(path.c_str());
    }
};
static void cpu()
{
    const std::vector<std::uint8_t> checksumReference{'h','e','l','l','o'};
    require(wire::hash(checksumReference,checksumReference.size())==0xa430d84680aabd0bull,
        "wire checksum uses the independently known standard FNV-1a-64 seed and result");
    const auto input=source(); const auto raw=projections(input); std::string diagnostic;
    std::vector<std::uint8_t> original;
    require(encodeImpostorVertexWitness(input,raw,original,&diagnostic)&&diagnostic.empty(),
        "same immutable actual source encodes a bounded explicit vertex-only witness");
    std::size_t expectedSize=0;
    require(wire::sizeFor(3,9,9,expectedSize)&&original.size()==expectedSize&&original[0]=='I'&&original[1]=='T'&&
        original[2]=='V'&&original[3]=='W',"versioned explicit wire sizes and magic are independent of C++ struct padding");
    ImpostorVertexWitness decoded;
    require(decodeImpostorVertexWitness(original,decoded,&diagnostic)&&diagnostic.empty(),"pure CPU decoder accepts complete bounded vertex-only evidence");
    std::vector<std::uint8_t> encodedAgain;
    require(encodeImpostorVertexWitness(decoded,encodedAgain,&diagnostic)&&encodedAgain==original,
        "decode/re-encode preserves every serialized field and every binary32 bit exactly");
    require(sameImpostorIdentity(decoded.identity,input.identity)&&decoded.snapshotIdentity.frame==301&&
        decoded.snapshotIdentity.epoch==302&&decoded.snapshotIdentity.resource==303&&decoded.snapshotIdentity.revision==304&&
        decoded.extent.width==17&&decoded.extent.height==29,"source identity, snapshot lineage and asymmetric source extent survive");
    require(decoded.draws.size()==3&&!decoded.draws[0].body&&decoded.draws[1].body&&decoded.draws[2].body&&
        decoded.matrices[1].cloth&&!decoded.matrices[2].cloth&&decoded.states[2].transparentBody&&decoded.states[2].blends[0].enabled&&
        decoded.census.rigidEyeDraws==1&&decoded.census.opaqueBodyDraws==1&&decoded.census.transparentBodyDraws==1,
        "physical draw order/body/cloth/transparent markers, blend state and census remain owned separately");
    require(bits(decoded.vertices[0].position[1])==0x80000000u&&bits(decoded.vertices[0].uv[1])==1&&
        bits(decoded.matrices[1].modelViewProjection[7])==0x80000000u&&bits(decoded.rawGLProjection[2][7])==0x80000000u&&
        bits(decoded.rawGLProjection[2][15])==1,"negative zero and subnormal bits survive vertices and both matrix conventions");
    require(decoded.indices==input.avatar.indices()&&decoded.indices==std::vector<std::uint32_t>({2,0,1,5,3,4,8,6,7}),
        "original snapshot index tape, draw offsets and primitive order are never sorted, clamped or repaired");
    for(std::size_t at=0;at<raw.size();++at) for(unsigned lane=0;lane<16;++lane)
        require(bits(decoded.rawGLProjection[at][lane])==bits(raw[at][lane]),
            "raw linked GL matrix words preserve column order and are never derived from native projection");

    require(decoded.formatVersion==4 && !decoded.nativeRasterPolicy && !decoded.nativeRasterViewport &&
        !decoded.matrices[0].hasSourceProjectionGLZ,"v4 absent source metadata remains absent and cannot enable correction");
    auto raster=decoded; raster.formatVersion=2; raster.draws.resize(1); raster.states.resize(1); raster.matrices.resize(1);
    raster.rawGLProjection.resize(1); raster.vertices.resize(3); raster.indices={2,0,1};
    raster.census={}; raster.census.complete=true; raster.census.opaqueBodyDraws=1;
    raster.draws[0].body=true;
    raster.rawGLProjection[0]=unit; auto& rasterPose=raster.matrices[0];
    rasterPose.body=true; rasterPose.cloth=false;
    for(unsigned joint=0;joint<15;++joint) {
        rasterPose.palette[joint]={{1,0,0,0}}; rasterPose.palette[joint+15]={{0,1,0,0}};
        rasterPose.palette[joint+30]={{0,0,1,0}};
    }
    rasterPose.modelViewProjection=unit; rasterPose.modelViewProjection[10]=.5f; rasterPose.modelViewProjection[11]=.5f;
    rasterPose.sourceProjectionGLZ={{0,0,1,0}}; rasterPose.hasSourceProjectionGLZ=true; rasterPose.sourceRasterSubpixelBits=8;
    raster.nativeRasterViewport=static_cast<std::uint32_t>(packImpostorAvatarRasterViewport(raster.extent.width,raster.extent.height));
    raster.nativeRasterPolicy=1; std::vector<std::uint8_t> rasterBytes;
    require(encodeImpostorVertexWitness(raster,rasterBytes,&diagnostic),"v2 owns exact original Z row, precision and eligible source raster policy");
    ImpostorVertexWitness rasterDecoded;
    require(decodeImpostorVertexWitness(rasterBytes,rasterDecoded,&diagnostic)&&
        rasterDecoded.formatVersion==2&&rasterDecoded.nativeRasterPolicy==1&&
        rasterDecoded.nativeRasterViewport==raster.nativeRasterViewport&&rasterDecoded.matrices[0].hasSourceProjectionGLZ&&
        rasterDecoded.matrices[0].sourceRasterSubpixelBits==8&&
        encodeImpostorVertexWitness(rasterDecoded,encodedAgain,&diagnostic)&&encodedAgain==rasterBytes,
        "v2 row/flag/precision/policy round trip retains every original binary32 bit");
    auto unknownPrecision=raster; unknownPrecision.matrices[0].sourceRasterSubpixelBits=7;
    unknownPrecision.nativeRasterPolicy=unknownPrecision.nativeRasterViewport=0;
    std::vector<std::uint8_t> unknownPrecisionBytes;
    require(encodeImpostorVertexWitness(unknownPrecision,unknownPrecisionBytes,&diagnostic)&&
        decodeImpostorVertexWitness(unknownPrecisionBytes,rasterDecoded,&diagnostic)&&
        rasterDecoded.matrices[0].hasSourceProjectionGLZ&&rasterDecoded.matrices[0].sourceRasterSubpixelBits==7&&
        !rasterDecoded.nativeRasterPolicy,"unknown precision is retained without promoting or rejecting canonical source rendering");
    for(unsigned bad=0;bad<8;++bad) {
        auto changed=raster;
        if(bad==0) changed.nativeRasterPolicy=0;
        else if(bad==1) changed.nativeRasterViewport=0;
        else if(bad==2) changed.nativeRasterPolicy=2;
        else if(bad==3) changed.matrices[0].sourceProjectionGLZ[0]=.125f;
        else if(bad==4) changed.matrices[0].hasSourceProjectionGLZ=false;
        else if(bad==5) changed.matrices[0].sourceRasterSubpixelBits=7;
        else if(bad==6) changed.matrices[0].modelViewProjection[10]=.6f;
        else changed.vertices[0].position[0]=2.f;
        std::vector<std::uint8_t> rejected;
        require(!encodeImpostorVertexWitness(changed,rejected,&diagnostic)&&rejected.empty(),
            "v2 rejects flags/owned row/precision/clip guard contradictory to recorded actual policy");
    }
    for(unsigned bad=0;bad<6;++bad) {
        auto changed=rasterBytes;
        if(bad==0) word(changed,192,0);
        else if(bad==1) word(changed,196,0);
        else if(bad==2) word(changed,wire::headerBytes+1260+16,2);
        else if(bad==3) word(changed,wire::headerBytes+1260+20,7);
        else if(bad==4) word(changed,wire::headerBytes+1260,0x3e000000u);
        else word(changed,4,5);
        checksum(changed); ImpostorVertexWitness rejected;
        require(!decodeImpostorVertexWitness(changed,rejected,&diagnostic)&&rejected.vertices.empty(),
            "v2 hostile wire flags/row/precision/version fail closed after refreshed checksum");
    }
    auto depthOnly=raster; depthOnly.formatVersion=3;
    depthOnly.vertices[0].position[0]=2.f; // One original indexed vertex is XY clipped.
    depthOnly.nativeRasterPolicy=2; depthOnly.nativeRasterViewport=0;
    const auto depthSelection=selectImpostorAvatarRaster(depthOnly.vertices,depthOnly.draws,depthOnly.states,
        depthOnly.matrices,depthOnly.indices,depthOnly.extent.width,depthOnly.extent.height);
    require(depthSelection.mode==ImpostorAvatarRasterMode::DepthOnly && depthSelection.viewport==0 &&
        bits(depthSelection.constantFlag())==bits(-1.f) &&
        impostorAvatarRasterViewport(depthOnly.vertices,depthOnly.draws,depthOnly.states,depthOnly.matrices,
            depthOnly.indices,depthOnly.extent.width,depthOnly.extent.height)==0,
        "v3 selects typed depth-only for original XY clipping while the legacy XY predicate stays disabled");
    std::vector<std::uint8_t> depthBytes;
    ImpostorVertexWitness depthDecoded;
    require(encodeImpostorVertexWitness(depthOnly,depthBytes,&diagnostic) &&
        decodeImpostorVertexWitness(depthBytes,depthDecoded,&diagnostic) && depthDecoded.formatVersion==3 &&
        depthDecoded.nativeRasterPolicy==2 && depthDecoded.nativeRasterViewport==0 &&
        depthDecoded.indices==depthOnly.indices &&
        encodeImpostorVertexWitness(depthDecoded,encodedAgain,&diagnostic) && encodedAgain==depthBytes,
        "v3 depth-only round trip preserves original indexed geometry and owned source row bit for bit");
    auto mirrored=depthOnly; mirrored.formatVersion=4; mirrored.nativeRasterPolicy=3;
    const auto mirroredSelection=selectImpostorAvatarSourceRaster(mirrored.vertices,mirrored.draws,mirrored.states,
        mirrored.matrices,mirrored.indices,mirrored.extent.width,mirrored.extent.height);
    require(mirroredSelection.mode==ImpostorAvatarRasterMode::DepthOnlyMirrored && mirroredSelection.viewport==0 &&
        bits(mirroredSelection.constantFlag())==bits(-2.f) && depthSelection.mode==ImpostorAvatarRasterMode::DepthOnly,
        "v4 mirrored selection is explicit while legacy v3 helper stays depth-only");
    std::vector<std::uint8_t> mirroredBytes;
    require(encodeImpostorVertexWitness(mirrored,mirroredBytes,&diagnostic) &&
        decodeImpostorVertexWitness(mirroredBytes,depthDecoded,&diagnostic) && depthDecoded.formatVersion==4 &&
        depthDecoded.nativeRasterPolicy==3 && !depthDecoded.nativeRasterViewport &&
        encodeImpostorVertexWitness(depthDecoded,encodedAgain,&diagnostic) && encodedAgain==mirroredBytes &&
        depthDecoded.indices==depthOnly.indices && depthDecoded.vertices[0].position[0]==2.f,
        "v4 mirrored wire round trip retains original unclamped geometry and full indexed tape");
    for(unsigned bad=0;bad<7;++bad) {
        auto changed=mirrored;
        if(bad==0) changed.formatVersion=3;
        else if(bad==1) changed.nativeRasterPolicy=2;
        else if(bad==2) changed.nativeRasterViewport=raster.nativeRasterViewport;
        else if(bad==3) changed.matrices[0].sourceRasterSubpixelBits=7;
        else if(bad==4) changed.vertices[2].position[2]=-1.f;
        else if(bad==5) changed.indices[0]=3;
        else changed.draws[0].firstVertex=1;
        std::vector<std::uint8_t> rejected;
        require(!encodeImpostorVertexWitness(changed,rejected,&diagnostic) && rejected.empty(),
            "v4 refuses old-policy substitution, downgraded semantics and invalid complete source guards");
    }
    for(unsigned bad=0;bad<4;++bad) {
        auto changed=mirroredBytes;
        if(bad==0) word(changed,4,3);
        else if(bad==1) word(changed,192,2);
        else if(bad==2) word(changed,196,raster.nativeRasterViewport);
        else word(changed,wire::headerBytes+1280,7);
        checksum(changed); ImpostorVertexWitness rejected;
        require(!decodeImpostorVertexWitness(changed,rejected,&diagnostic) && rejected.vertices.empty(),
            "v4 hostile downgraded or contradictory wire fails closed without changing old v3 meaning");
    }
    auto snapV4=raster; snapV4.formatVersion=4;
    require(encodeImpostorVertexWitness(snapV4,encodedAgain,&diagnostic) &&
        decodeImpostorVertexWitness(encodedAgain,depthDecoded,&diagnostic) && depthDecoded.nativeRasterPolicy==1,
        "v4 inside-XY uses unchanged source snap policy and viewport");
    auto unknownV4=mirrored; unknownV4.matrices[0].sourceRasterSubpixelBits=7; unknownV4.nativeRasterPolicy=0;
    require(encodeImpostorVertexWitness(unknownV4,encodedAgain,&diagnostic) &&
        decodeImpostorVertexWitness(encodedAgain,depthDecoded,&diagnostic) && !depthDecoded.nativeRasterPolicy,
        "v4 unknown source precision keeps unchanged canonical fallback");
    auto oldClipped=depthOnly; oldClipped.formatVersion=2; oldClipped.nativeRasterPolicy=0;
    std::vector<std::uint8_t> oldClippedBytes;
    require(encodeImpostorVertexWitness(oldClipped,oldClippedBytes,&diagnostic) &&
        decodeImpostorVertexWitness(oldClippedBytes,depthDecoded,&diagnostic) && depthDecoded.formatVersion==2 &&
        depthDecoded.nativeRasterPolicy==0 && depthDecoded.vertices[0].position[0]==2.f,
        "old v2 clipped policy0 remains canonical and is never silently reinterpreted as v3 depth-only");
    auto snapV3=raster; snapV3.formatVersion=3;
    require(encodeImpostorVertexWitness(snapV3,encodedAgain,&diagnostic) &&
        decodeImpostorVertexWitness(encodedAgain,depthDecoded,&diagnostic) && depthDecoded.nativeRasterPolicy==1,
        "v3 inside-XY inputs still use exact original snap mode and packed viewport");
    auto unknownV3=depthOnly; unknownV3.matrices[0].sourceRasterSubpixelBits=7;
    unknownV3.nativeRasterPolicy=0;
    require(encodeImpostorVertexWitness(unknownV3,encodedAgain,&diagnostic) &&
        decodeImpostorVertexWitness(encodedAgain,depthDecoded,&diagnostic) && !depthDecoded.nativeRasterPolicy &&
        depthDecoded.matrices[0].sourceRasterSubpixelBits==7,
        "v3 unknown precision retains original evidence while selecting unchanged canonical fallback");
    for(unsigned bad=0;bad<10;++bad) {
        auto changed=depthOnly;
        if(bad==0) changed.nativeRasterPolicy=0;
        else if(bad==1) { changed.nativeRasterPolicy=1; changed.nativeRasterViewport=raster.nativeRasterViewport; }
        else if(bad==2) changed.nativeRasterViewport=raster.nativeRasterViewport;
        else if(bad==3) changed.formatVersion=2;
        else if(bad==4) changed.matrices[0].sourceRasterSubpixelBits=7;
        else if(bad==5) changed.vertices[2].position[2]=-1.f;
        else if(bad==6) changed.vertices[2].position[2]=1.f;
        else if(bad==7) {
            changed.matrices[0].modelViewProjection[15]=-1.f;
            changed.matrices[0].modelViewProjection[11]=-.5f;
            changed.rawGLProjection[0][15]=-1.f;
        } else if(bad==8) changed.indices[0]=3;
        else changed.draws[0].firstIndex=1;
        std::vector<std::uint8_t> rejected;
        require(!encodeImpostorVertexWitness(changed,rejected,&diagnostic) && rejected.empty(),
            "v3 refuses mode contradictions, downgraded semantics, unknown precision, unsafe later Z/W and foreign indices");
    }
    for(unsigned bad=0;bad<5;++bad) {
        auto changed=depthBytes;
        if(bad==0) word(changed,4,2);
        else if(bad==1) word(changed,192,0);
        else if(bad==2) word(changed,196,raster.nativeRasterViewport);
        else if(bad==3) word(changed,wire::headerBytes+1280,7);
        else { changed.pop_back(); }
        if(bad!=4) checksum(changed);
        ImpostorVertexWitness rejected;
        require(!decodeImpostorVertexWitness(changed,rejected,&diagnostic) && rejected.vertices.empty(),
            "v3 hostile downgraded/mismatched/truncated wire never acquires corrected-depth semantics");
    }
    std::vector<std::uint8_t> explicitV2;
    require(encodeImpostorVertexWitness(input,raw,explicitV2,&diagnostic,2) &&
        decodeImpostorVertexWitness(explicitV2,depthDecoded,&diagnostic) && depthDecoded.formatVersion==2 &&
        depthDecoded.indices==input.avatar.indices(),
        "explicit source encoder v2 choice retains historical fixture semantics alongside default v4");
    auto legacy=raster; legacy.formatVersion=1; legacy.nativeRasterPolicy=legacy.nativeRasterViewport=0;
    legacy.matrices[0].sourceProjectionGLZ={}; legacy.matrices[0].hasSourceProjectionGLZ=false;
    legacy.matrices[0].sourceRasterSubpixelBits=0; std::vector<std::uint8_t> legacyBytes;
    require(encodeImpostorVertexWitness(legacy,legacyBytes,&diagnostic)&&legacyBytes.size()==192+1260+3*52+3*4+8,
        "explicit v1 fixture retains original 192-byte header and 1260-byte draw wire layout");
    ImpostorVertexWitness legacyDecoded;
    require(decodeImpostorVertexWitness(legacyBytes,legacyDecoded,&diagnostic)&&legacyDecoded.formatVersion==1&&
        !legacyDecoded.matrices[0].hasSourceProjectionGLZ&&!legacyDecoded.nativeRasterPolicy&&
        encodeImpostorVertexWitness(legacyDecoded,encodedAgain,&diagnostic)&&encodedAgain==legacyBytes,
        "strict v1 decode/re-encode is byte exact and never promotes raw GL diagnostic rows to owned metadata");
    legacy.matrices[0].hasSourceProjectionGLZ=true;
    require(!encodeImpostorVertexWitness(legacy,encodedAgain,&diagnostic),"v1 cannot hide source-owned metadata absent from its schema");

    // Context is explicitly retained even though its geometry/lighting is absent.
    auto context=decoded; context.census.simpleAttachmentDraws=6;
    context.census.postDeferredEyeDraws=2; context.census.postDeferredRepeatEyeDraws=2;
    std::vector<std::uint8_t> contextBytes;
    require(encodeImpostorVertexWitness(context,contextBytes)&&decodeImpostorVertexWitness(contextBytes,context)&&
        context.census.simpleAttachmentDraws==6&&context.census.postDeferredEyeDraws==2,
        "decoder admits contextual attachment/post census without requiring omitted material/lighting packets");
    for(unsigned bad=0;bad<18;++bad) {
        auto changed=decoded;
        if(bad==0) changed.identity.avatar=0;
        else if(bad==1) changed.snapshotIdentity.frame=0;
        else if(bad==2) changed.extent.width=513;
        else if(bad==3) changed.rawGLProjection.pop_back();
        else if(bad==4) changed.states.pop_back();
        else if(bad==5) changed.matrices[1].body=false;
        else if(bad==6) changed.vertices[0].position[0]=std::numeric_limits<float>::quiet_NaN();
        else if(bad==7) changed.rawGLProjection[0][0]=std::numeric_limits<float>::infinity();
        else if(bad==8) changed.indices[3]=2;
        else if(bad==9) changed.draws[1].firstVertex=0;
        else if(bad==10) changed.draws[1].indexCount=4;
        else if(bad==11) changed.draws[0].vertexCount=UINT32_MAX;
        else if(bad==12) changed.states[1].colorWriteMasks[1]=16;
        else if(bad==13) changed.matrices[1].palette[16][2]=std::numeric_limits<float>::infinity();
        else if(bad==14) changed.census.opaqueBodyDraws=2;
        else if(bad==15) changed.census.simpleAttachmentDraws=9;
        else if(bad==16) changed.vertices[3].weight=14.5f;
        else changed.vertices[0].normal={};
        std::vector<std::uint8_t> refused{1,2,3};
        require(!encodeImpostorVertexWitness(changed,refused,&diagnostic)&&refused.empty()&&!diagnostic.empty(),
            "invalid vertex/state/range/raw-GL/census input fails atomically without fabricated evidence");
    }
    for(unsigned bad=0;bad<3;++bad) {
        auto changed=decoded;
        if(bad==0) changed.draws.resize(ImpostorVertexWitness::maxDraws+1);
        else if(bad==1) changed.vertices.resize(ImpostorVertexWitness::maxVertices+1);
        else changed.indices.resize(ImpostorVertexWitness::maxIndices+1);
        std::vector<std::uint8_t> refused{1};
        require(!encodeImpostorVertexWitness(changed,refused,&diagnostic)&&refused.empty(),
            "draw/vertex/index caps reject before writer allocation or payload traversal");
    }
    std::size_t largest=0;
    require(wire::sizeFor(64,131072,393216,largest)&&largest<=ImpostorVertexWitness::maxFileBytes&&
        !wire::sizeFor(SIZE_MAX,SIZE_MAX,SIZE_MAX,largest)&&largest==0,
        "all maxima remain below 32MiB and hostile count arithmetic cannot overflow");
    auto foreignRaw=raw; foreignRaw.pop_back(); std::vector<std::uint8_t> refused{1};
    require(!encodeImpostorVertexWitness(input,foreignRaw,refused,&diagnostic)&&refused.empty(),
        "actual-source encoder requires one exact independently captured raw GL matrix per deferred draw");
    require(input.valid()&&encodeImpostorVertexWitness(input,raw,encodedAgain)&&encodedAgain==original,
        "all successful and rejected encodes preserve the original source and matrix inputs exactly");

    for(unsigned bad=0;bad<13;++bad) {
        auto changed=original;
        if(bad==0) { changed.resize(wire::headerBytes-1); }
        else if(bad==1) { changed.pop_back(); }
        else if(bad==2) { changed.push_back(0); }
        else if(bad==3) { word(changed,4,5); checksum(changed); }
        else if(bad==4) { word(changed,0,0); checksum(changed); }
        else if(bad==5) { word(changed,84,1); checksum(changed); }
        else if(bad==6) { word(changed,180,65); checksum(changed); }
        else if(bad==7) { word(changed,184,131073); checksum(changed); }
        else if(bad==8) { word(changed,188,393217); checksum(changed); }
        else if(bad==9) { word(changed,wire::headerBytes+16,1); checksum(changed); }
        else if(bad==10) { word(changed,wire::headerBytes+40,2); checksum(changed); }
        else if(bad==11) { word(changed,wire::headerBytes+decoded.draws.size()*wire::drawBytes,0x7fc00000u); checksum(changed); }
        else changed[wire::headerBytes+8]^=1;
        auto output=decoded;
        require(!decodeImpostorVertexWitness(changed,output,&diagnostic)&&output.draws.empty()&&output.vertices.empty()&&
            !output.identity.valid()&&!diagnostic.empty(),"unknown/truncated/hostile/corrupted wire rejects and clears stale decoded evidence");
    }
    std::vector<std::uint8_t> oversized(ImpostorVertexWitness::maxFileBytes+1,0);
    require(!decodeImpostorVertexWitness(oversized,decoded,&diagnostic)&&decoded.vertices.empty(),
        "oversized file rejects before checksum traversal or decoded payload allocation");

    Directory directory("full");
    require(!writeImpostorVertexWitness(directory.path/"missing",input,raw,&diagnostic)&&
        !std::filesystem::exists(directory.path/"missing"),"writer requires preexisting directory and never invents an output location");
    require(writeImpostorVertexWitness(directory.path,input,raw,&diagnostic)&&diagnostic.empty()&&
        read(directory.path/wire::binaryName)==original,"CREATE_NEW writer publishes the exact validated immutable vertex bytes");
    const auto manifestBytes=read(directory.path/wire::manifestName); const std::string manifest(manifestBytes.begin(),manifestBytes.end());
    require(manifest.find("deferred-avatar-vertex-stage-only")!=std::string::npos&&
        manifest.find("firedodo-impostor-vertex-witness-v4")!=std::string::npos&&
        manifest.find("\"formatVersion\":4")!=std::string::npos&&
        manifest.find("glGetUniformfv-column-major-verbatim")!=std::string::npos&&
        manifest.find("body:projection_matrix;rigid:modelview_projection_matrix")!=std::string::npos&&
        manifest.find("\"renderedImageInputs\":0")!=std::string::npos&&manifest.find("\"materialPixels\":0")!=std::string::npos&&
        manifest.find("\"GLHandles\":0")!=std::string::npos&&manifest.find("\"finalD24OrAlphaReplay\":false")!=std::string::npos,
        "manifest declares exact conventions, omitted dependencies and zero rendered-image imports without claiming full raster replay");
    require(!writeImpostorVertexWitness(directory.path,input,raw,&diagnostic)&&
        read(directory.path/wire::binaryName)==original&&read(directory.path/wire::manifestName)==manifestBytes,
        "repeat write never truncates or replaces existing evidence");
    Directory collision("collision"); const std::vector<std::uint8_t> sentinel{19,37,73};
    { std::ofstream file(collision.path/wire::manifestName,std::ios::binary); file.write(reinterpret_cast<const char*>(sentinel.data()),3); }
    require(!writeImpostorVertexWitness(collision.path,input,raw,&diagnostic)&&
        read(collision.path/wire::manifestName)==sentinel&&!std::filesystem::exists(collision.path/wire::binaryName),
        "a manifest-only collision preserves its owner and leaves no partial new binary");
    std::cout<<"[PASS] Impostor vertex witness CPU checks="<<checks<<" devices=0 GLContexts=0 renderedImageInputs=0 "
        <<"schema=4 legacySchemas1and2and3=1 vertexStageOnly=1 bytes="<<original.size()<<"\n";
}
}
int main()
{
    try { impostor_vertex_witness_test::cpu(); return 0; }
    catch(const std::exception& error) { std::cerr<<"[FAIL] "<<error.what()<<'\n'; return 1; }
}
