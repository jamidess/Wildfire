// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_material_witness.h"
#define main firedodoUnusedVertexWitnessTestMain
#include "firedodo_impostor_vertex_witness_test.cpp"
#undef main
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace impostor_material_witness_test
{
using namespace firedodo_native;
namespace material=impostor_material_witness_detail;
namespace vertex=impostor_vertex_witness_detail;
namespace base=impostor_vertex_witness_test;
static unsigned checks=0;
static void require(bool okay,const char* text)
{ ++checks; if(!okay) throw std::runtime_error(text); }
static ImpostorGenerationSource source()
{
    auto result=base::source();
    std::array<SkyTextureSnapshot,3> images{};
    for(unsigned at=0;at<images.size();++at) { images[at].resource=700+at; images[at].revision=11+at; }
    images[0].filter=SkyTextureFilter::Point; images[0].mips.push_back({1,1,{0,99,200,255}});
    images[1].format=SkyTextureFormat::SRGBA8; images[1].u=SkyTextureWrap::Repeat;
    images[1].filter=SkyTextureFilter::Trilinear; images[1].lastMip=1;
    images[1].mips.push_back({2,2,{0,20,40,60,80,100,120,140,160,180,200,220,240,255,128,64}});
    images[1].mips.push_back({1,1,{77,88,99,111}});
    images[2].format=SkyTextureFormat::LinearRGBA32F; images[2].u=SkyTextureWrap::Mirror;
    images[2].v=SkyTextureWrap::Repeat; images[2].filter=SkyTextureFilter::NearestMipLinear; images[2].lastMip=0;
    SkyTextureMip floating; floating.width=floating.height=1; floating.bytes.resize(16);
    const std::array<float,4> values{{base::scalar(0x80000000u),.25f,1.5f,base::scalar(1)}};
    std::memcpy(floating.bytes.data(),values.data(),sizeof(values)); images[2].mips.push_back(std::move(floating));
    std::array<AvatarDrawSource,3> draws{}; std::vector<std::uint32_t> local=result.avatar.indices();
    for(std::size_t at=0;at<draws.size();++at) {
        const auto& original=result.avatar.draws()[at]; auto& draw=draws[at];
        draw.resource=original.resource; draw.revision=original.revision;
        draw.vertices=result.avatar.vertices().data()+original.firstVertex; draw.vertexCount=original.vertexCount;
        draw.indices=local.data()+original.firstIndex; draw.indexCount=original.indexCount;
        for(std::size_t index=original.firstIndex;index<std::size_t(original.firstIndex)+original.indexCount;++index)
            local[index]-=original.firstVertex;
        draw.texture=&images[at]; draw.body=original.body; draw.state=result.avatar.states()[at];
    }
    AvatarSnapshot owned;
    require(owned.capture(result.avatar.identity(),draws.data(),draws.size())==GrassCheck::Ready,
        "fixture captures three immutable formats, sampler interpretations and original physical draw order");
    result.avatar=std::move(owned);
    require(result.valid()&&result.avatar.textures().size()==3&&result.avatar.samplerTextureIndices().size()==3,
        "material fixture keeps complete rigid/body/transparent census and distinct owned material ranges");
    return result;
}
static void word(std::vector<std::uint8_t>& bytes,std::size_t at,std::uint64_t value,unsigned width=4)
{
    require(at<=bytes.size()&&width<=bytes.size()-at,"fixture wire mutation stays inside its own bytes");
    for(unsigned lane=0;lane<width;++lane) bytes[at+lane]=static_cast<std::uint8_t>(value>>(lane*8));
}
static void checksum(std::vector<std::uint8_t>& bytes)
{ word(bytes,bytes.size()-material::footerBytes,vertex::hash(bytes,bytes.size()-material::footerBytes),8); }
static std::vector<std::uint8_t> read(const std::filesystem::path& path)
{
    std::ifstream file(path,std::ios::binary); require(file.good(),"created material artifact can be read independently");
    return {std::istreambuf_iterator<char>(file),{}};
}
static std::vector<std::size_t> textureOffsets(const std::vector<std::uint8_t>& bytes,const ImpostorMaterialWitness& data)
{
    std::vector<std::size_t> offsets; std::size_t at=material::headerBytes+data.bindings.size()*material::bindingBytes+data.samplerTextureIndices.size()*4;
    for(const auto& texture:data.textures) {
        offsets.push_back(at); at+=material::textureBytes;
        for(const auto& mip:texture.mips) at+=material::mipBytes+mip.bytes.size();
    }
    require(at+material::footerBytes==bytes.size(),"independent texture record walk consumes exact file extent");
    return offsets;
}
static void cpu()
{
    require(material::headerBytes==128&&material::textureBytes==48&&material::bindingBytes==16,
        "material wire sizes are explicit scalar fields rather than native structure padding");
    const auto input=source(); const auto rawGL=base::projections(input); std::string diagnostic;
    std::vector<std::uint8_t> vertexBytes,bytes;
    require(encodeImpostorVertexWitness(input,rawGL,vertexBytes,&diagnostic),"fixture binds one complete independently encoded v2 vertex witness");
    const std::vector<ImpostorMaterialRasterObservation> observations{{0,0},{1,2},{2,1}};
    require(encodeImpostorMaterialWitness(input,vertexBytes,observations,bytes,&diagnostic)&&diagnostic.empty(),
        "unknown and explicit dither/sRGB observations serialize without becoming admission requirements");
    require(bytes[0]=='I'&&bytes[1]=='M'&&bytes[2]=='T'&&bytes[3]=='W',"independent material format has its own magic");
    ImpostorMaterialWitness decoded;
    require(decodeImpostorMaterialWitness(bytes,vertexBytes,decoded,&diagnostic)&&diagnostic.empty(),
        "complete immutable material witness decodes against the exact bound vertex binary");
    require(decoded.vertexWitnessBytes==vertexBytes.size()&&decoded.vertexWitnessFNV64==vertex::hash(vertexBytes,vertexBytes.size())&&
        sameImpostorIdentity(decoded.identity,input.identity)&&material::sameIdentity(decoded.snapshotIdentity,input.avatar.identity()),
        "material identity and vertex file length plus full-file FNV bind exact source lineage");
    require(decoded.bindings.size()==3&&decoded.samplerTextureIndices==input.avatar.samplerTextureIndices()&&decoded.observations[0].dither==0&&
        decoded.observations[1].framebufferSrgb==2&&decoded.observations[2].dither==2,
        "all physical draw bindings, sampler order and three-state observations survive");
    for(std::size_t at=0;at<decoded.textures.size();++at)
        require(sameAvatarTexture(decoded.textures[at],input.avatar.textures()[at]),
            "resource/revision/role/format/wrap/filter/lastMip and every original mip byte are preserved exactly");
    std::vector<std::uint8_t> repeated;
    require(encodeImpostorMaterialWitness(decoded,vertexBytes,repeated,&diagnostic)&&repeated==bytes,
        "decode/re-encode preserves every versioned material byte including finite floating-point bit patterns");
    ImpostorVertexWitness vertexInput;
    require(decodeImpostorVertexWitness(vertexBytes,vertexInput,&diagnostic),"rehydration uses the independently decoded bound geometry");
    AvatarSnapshot replay;
    require(rehydrateImpostorMaterialAvatar(decoded,vertexInput,replay,&diagnostic)&&replay.ready()&&
        replay.indices()==input.avatar.indices()&&replay.samplerTextureIndices()==input.avatar.samplerTextureIndices(),
        "rehydration restores original immutable geometry and exact material/sampler ownership without silent dedup remapping");
    for(std::size_t at=0;at<replay.draws().size();++at)
        require(material::sameDraw(replay.draws()[at],input.avatar.draws()[at])&&material::sameState(replay.states()[at],input.avatar.states()[at]),
            "rehydrated physical draw resources, states and binding indices remain identical");
    const auto offsets=textureOffsets(bytes,decoded);
    for(std::size_t end=0;end<bytes.size();++end) {
        std::vector<std::uint8_t> truncated(bytes.begin(),bytes.begin()+static_cast<std::ptrdiff_t>(end));
        ImpostorMaterialWitness partial=decoded;
        require(!decodeImpostorMaterialWitness(truncated,vertexBytes,partial,&diagnostic)&&partial.textures.empty()&&partial.bindings.empty(),
            "every incomplete file length refuses without publishing a partial material packet");
    }
    struct Mutation { std::size_t offset; std::uint64_t value; unsigned width; };
    const std::vector<Mutation> mutations{
        {0,0,4},{4,2,4},{8,ImpostorMaterialWitness::maxFileBytes+1,8},{16,999,8},{48,999,8},{80,511,4},
        {88,vertexBytes.size()+1,8},{96,0,8},{104,0,4},{104,AvatarSnapshot::maxTextures+1,4},
        {108,AvatarSnapshot::maxSamplers+1,4},{112,ImpostorVertexWitness::maxDraws+1,4},{116,1,4},{120,1,4},{124,1,4},
        {128,99,4},{132,99,4},{136,3,4},{140,3,4},
        {offsets[0],0,8},{offsets[0]+8,0,8},{offsets[0]+16,99,4},{offsets[0]+16,static_cast<unsigned>(SkyTextureRole::Moon),4},
        {offsets[0]+20,99,4},{offsets[0]+24,99,4},{offsets[0]+28,99,4},{offsets[0]+32,99,4},
        {offsets[0]+36,2,4},{offsets[0]+40,1,4},{offsets[0]+44,15,4},
        {offsets[0]+48,0,4},{offsets[0]+48,8193,4},{offsets[0]+56,UINT64_MAX,8},
        {offsets[1]+40,13,4},{offsets[1]+48+16+16,2,4},
        {offsets[2]+48+16,0x7f800000u,4}
    };
    for(const auto& mutation:mutations) {
        auto changed=bytes; word(changed,mutation.offset,mutation.value,mutation.width); checksum(changed);
        ImpostorMaterialWitness refused;
        require(!decodeImpostorMaterialWitness(changed,vertexBytes,refused,&diagnostic)&&refused.textures.empty(),
            "checksummed malformed identity/count/enum/mip/observation/float field refuses before any publication");
    }
    auto corrupt=bytes; corrupt.back()^=1;
    require(!decodeImpostorMaterialWitness(corrupt,vertexBytes,decoded,&diagnostic)&&decoded.textures.empty(),"untrusted footer corruption refuses");
    require(decodeImpostorMaterialWitness(bytes,vertexBytes,decoded,&diagnostic),"same output retries after failed decode");
    auto otherVertex=vertexInput; ++otherVertex.identity.generation; std::vector<std::uint8_t> otherBytes;
    require(encodeImpostorVertexWitness(otherVertex,otherBytes,&diagnostic)&&
        !decodeImpostorMaterialWitness(bytes,otherBytes,decoded,&diagnostic),"valid but different vertex generation cannot be paired with existing materials");
    require(decodeImpostorMaterialWitness(bytes,vertexBytes,decoded,&diagnostic),"original exact material and vertex pair remains readable");
    auto changedSource=input; ++changedSource.identity.generation;
    require(!encodeImpostorMaterialWitness(changedSource,vertexBytes,observations,repeated,&diagnostic)&&repeated.empty(),
        "source encoder refuses different source identity before creating material output");
    changedSource=input;
    const_cast<std::vector<AvatarVertex>&>(changedSource.avatar.vertices())[0].uv[0]=.9f;
    require(!encodeImpostorMaterialWitness(changedSource,vertexBytes,observations,repeated,&diagnostic),
        "source encoder refuses changed geometry/UV even when identity and counts match");
    for(unsigned wrong=0;wrong<8;++wrong) {
        auto changed=decoded;
        if(wrong==0) changed.bindings.pop_back();
        else if(wrong==1) changed.observations[0].dither=3;
        else if(wrong==2) changed.samplerTextureIndices[0]=1;
        else if(wrong==3) changed.textures[0].mips[0].bytes.pop_back();
        else if(wrong==4) changed.textures[1].lastMip.reset(); // Complete chain remains valid; make filter require a missing final level.
        else if(wrong==5) changed.textures[0].role=SkyTextureRole::Moon;
        else if(wrong==6) changed.textures.push_back(changed.textures[0]);
        else changed.samplerTextureIndices.push_back(0);
        if(wrong==4) changed.textures[1].mips.pop_back();
        require(!encodeImpostorMaterialWitness(changed,vertexBytes,repeated,&diagnostic)&&repeated.empty(),
            "in-memory malformed material DTO refuses rather than silently repairing mip, dedup, sampler or binding state");
        replay=input.avatar;
        require(!rehydrateImpostorMaterialAvatar(changed,vertexInput,replay,&diagnostic)&&!replay.ready(),
            "failed rehydration clears prior output and never fabricates a partially remapped avatar");
    }
    std::uint64_t boundary=ImpostorMaterialWitness::maxFileBytes-7;
    require(!material::add(boundary,8)&&boundary==ImpostorMaterialWitness::maxFileBytes-7,
        "total file limit includes metadata/footer and refuses overflow before vector allocation");
    auto legacy=vertexInput; legacy.formatVersion=1; legacy.nativeRasterPolicy=legacy.nativeRasterViewport=0;
    for(auto& pose:legacy.matrices) { pose.sourceProjectionGLZ={}; pose.hasSourceProjectionGLZ=false; pose.sourceRasterSubpixelBits=0; }
    std::vector<std::uint8_t> legacyBytes,legacyMaterial;
    require(encodeImpostorVertexWitness(legacy,legacyBytes,&diagnostic)&&
        encodeImpostorMaterialWitness(input,legacyBytes,observations,legacyMaterial,&diagnostic)&&
        decodeImpostorMaterialWitness(legacyMaterial,legacyBytes,decoded,&diagnostic),
        "separate material version1 binds either canonical vertex version1 or version2 without changing vertex schema");
#if defined(_WIN32)
    const auto directory=std::filesystem::current_path()/"build-vc170-64"/("material-witness-cpu-"+
        std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
    require(std::filesystem::create_directory(directory),"writer test owns one new workspace directory");
    struct Cleanup { std::filesystem::path path; ~Cleanup() {
        DeleteFileW((path/material::binaryName).c_str()); DeleteFileW((path/material::manifestName).c_str()); RemoveDirectoryW(path.c_str());
    } } cleanup{directory};
    require(writeImpostorMaterialWitness(directory,input,vertexBytes,observations,&diagnostic),
        "writer creates same-directory binary and manifest with explicit diagnostic-only scope");
    const auto disk=read(directory/material::binaryName),manifest=read(directory/material::manifestName);
    require(disk==bytes&&std::string(manifest.begin(),manifest.end()).find(material::hex(vertex::hash(bytes,bytes.size()-8)))!=std::string::npos,
        "manifest is bound to exact canonical binary footer and saved pixels remain identical");
    require(!writeImpostorMaterialWitness(directory,input,vertexBytes,observations,&diagnostic)&&
        read(directory/material::binaryName)==disk&&read(directory/material::manifestName)==manifest,
        "CREATE_NEW collision never overwrites or deletes existing owned artifacts");
#endif
    std::cout<<"[PASS] Impostor material witness CPU="<<checks<<"; GPU=0 GLcalls=0 material fallback=0"<<std::endl;
}
}
int main()
{
    try { impostor_material_witness_test::cpu(); return 0; }
    catch(const std::exception& error) { std::cerr<<"FAIL: material witness CPU: "<<error.what()<<std::endl; return 1; }
}
