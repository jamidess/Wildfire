// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU-only synthetic v2 input export. Included GL/D3D implementation is never
// called here; this executable constructs owned values and encodes two files.
#define wmain firedodoUnusedVertexReplayEntry
#include "firedodo_impostor_vertex_replay_test.cpp"
#undef wmain

namespace impostor_v2_fixture_export
{
using namespace vertex_replay;

static ImpostorVertexWitness make(bool unknownPrecision)
{
    auto source=fixture();
    source.formatVersion=2;
    const Id which=unknownPrecision?1u:0u;
    source.identity={950001,940001+which,930001+which,960001};
    source.snapshotIdentity={920001+which,970001,980001,990001};
    for(auto& state:source.states) state.scope=AvatarDrawScope::ImpostorGeneration;
    // The original CPU template deliberately lies on the near clip plane.
    // Move only authored Z into its existing extent's strict interior; leave
    // production guard bounds, topology, scalar weights, palettes, cloth and
    // UV values unchanged. This remains an explicit synthetic input template.
    for(auto& vertex:source.vertices) vertex.position[2]=-.5f;
    for(std::size_t at=0;at<source.matrices.size();++at) {
        auto& pose=source.matrices[at];
        for(unsigned lane=0;lane<4;++lane)
            pose.sourceProjectionGLZ[lane]=source.rawGLProjection[at][lane*4+2];
        pose.hasSourceProjectionGLZ=true;
        pose.sourceRasterSubpixelBits=unknownPrecision?7u:8u;
    }
    const auto packed=impostorAvatarRasterViewport(source.vertices,source.draws,source.states,source.matrices,
        source.indices,source.extent.width,source.extent.height);
    require(unknownPrecision?packed==0:packed>0,"synthetic v2 policy must exercise its declared precision branch");
    source.nativeRasterViewport=static_cast<std::uint32_t>(packed);
    source.nativeRasterPolicy=packed>0?1u:0u;
    std::string diagnostic;
    require(validInput(source,diagnostic),"synthetic v2 source validation: "+diagnostic);
    return source;
}

static std::vector<std::uint8_t> encode(const ImpostorVertexWitness& source)
{
    std::vector<std::uint8_t> bytes; std::string diagnostic;
    require(encodeImpostorVertexWitness(source,bytes,&diagnostic),"synthetic v2 encode: "+diagnostic);
    ImpostorVertexWitness decoded;
    require(decodeImpostorVertexWitness(bytes,decoded,&diagnostic)&&validInput(decoded,diagnostic),
        "synthetic v2 independent decode: "+diagnostic);
    require(decoded.formatVersion==2&&decoded.nativeRasterPolicy==source.nativeRasterPolicy&&
        decoded.nativeRasterViewport==source.nativeRasterViewport&&decoded.indices==source.indices&&
        sameImpostorIdentity(decoded.identity,source.identity)&&decoded.snapshotIdentity.frame==source.snapshotIdentity.frame,
        "synthetic v2 round trip preserves exact policy, identity and original index order");
    const auto upload=constants(decoded);
    require(upload.size()==decoded.draws.size()*AvatarGraphicsPipeline::constantStride,
        "synthetic v2 constants preserve aligned original upload byte count");
    for(std::size_t at=0;at<decoded.draws.size();++at) {
        std::array<float,AvatarGraphicsPipeline::constantWords> observed{};
        std::memcpy(observed.data(),upload.data()+at*AvatarGraphicsPipeline::constantStride,sizeof(observed));
        require(bits(observed[39])==bits(static_cast<float>(decoded.nativeRasterViewport)),
            "synthetic v2 constant CB39 agrees exactly with encoded raster policy");
        for(unsigned lane=0;lane<4;++lane) {
            const auto expected=decoded.nativeRasterPolicy?decoded.matrices[at].sourceProjectionGLZ[lane]:
                decoded.matrices[at].modelViewProjection[8+lane];
            require(bits(observed[8+lane])==bits(expected),"synthetic v2 constants choose owned original GL row or unchanged native fallback");
        }
    }
    return bytes;
}

static json::object entry(const char* filename,const ImpostorVertexWitness& source,const std::vector<std::uint8_t>& bytes)
{
    return {{"name",filename},{"bytes",bytes.size()},{"fnv1a64",hex(wire::hash(bytes,bytes.size()))},
        {"witnessFooterFNV1a64",hex(wire::hash(bytes,bytes.size()-wire::footerBytes))},
        {"kind","synthetic-cpu-fixture-not-live"},{"liveCapture",false},{"formatVersion",source.formatVersion},
        {"avatar",source.identity.avatar},{"resource",source.identity.resource},{"generation",source.identity.generation},
        {"backend",source.identity.backend},{"sourceFrame",source.snapshotIdentity.frame},
        {"width",source.extent.width},{"height",source.extent.height},{"draws",source.draws.size()},
        {"vertices",source.vertices.size()},{"indices",source.indices.size()},
        {"sourceRasterSubpixelBits",source.matrices[0].sourceRasterSubpixelBits},
        {"nativeRasterPolicy",source.nativeRasterPolicy},{"nativeRasterViewport",source.nativeRasterViewport}};
}

static int run(int argc,wchar_t** argv)
{
    require(argc==3&&std::wstring(argv[1])==L"--output",
        "usage: --output <new-directory>; CPU fixture export only");
    const auto directory=std::filesystem::absolute(argv[2]);
    const auto active=make(false),unknown=make(true);
    require(active.extent.width==unknown.extent.width&&active.extent.height==unknown.extent.height&&
        active.indices==unknown.indices&&active.vertices.size()==unknown.vertices.size()&&
        std::memcmp(active.vertices.data(),unknown.vertices.data(),active.vertices.size()*sizeof(AvatarVertex))==0,
        "two precision policies retain identical synthetic geometry, bounds and original index tape");
    const auto activeBytes=encode(active),unknownBytes=encode(unknown);
    json::object metadata{{"schema","firedodo-impostor-v2-fixture-export-v1"},{"technicalStatus","complete"},
        {"kind","synthetic-cpu-fixture-not-live"},{"diagnosticOnly",true},{"liveCapture",false},
        {"parityAccepted",false},{"sourceParityStatus","not-evaluated"},{"fullSceneParityStatus","not-measured"},
        {"GLCalls",0},{"D3DCalls",0},{"renderedImageInputs",0},{"GLImageImports",0},
        {"materialPixels",0},{"attachmentGeometry",0},{"postLighting",0},
        {"template","vertex_replay::fixture(); only authored clip-boundary Z moved from -1 to -.5"},
        {"purpose","smoke offline v2 source-raster policy and unknown-precision fallback; no live or image parity claim"},
        {"files",json::array{entry("active.bin",active,activeBytes),entry("unknown-precision.bin",unknown,unknownBytes)}}};
    const auto text=json::serialize(metadata);
    Artifacts files(directory);
    files.write(L"active.bin",activeBytes.data(),activeBytes.size());
    files.write(L"unknown-precision.bin",unknownBytes.data(),unknownBytes.size());
    files.write(L"fixture-not-live.json",text.data(),text.size());
    files.complete=true;
    std::cout<<"PASS: CPU-only synthetic v2 fixtures exported; no GL/D3D initialization; not live; directory="
        <<directory.u8string()<<std::endl;
    return 0;
}
}

int wmain(int argc,wchar_t** argv)
{
    try { return impostor_v2_fixture_export::run(argc,argv); }
    catch(const std::exception& error) { std::cerr<<"FAIL: CPU v2 fixture export: "<<error.what()<<std::endl; return 1; }
}
