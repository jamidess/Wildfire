// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_impostor_vertex_witness.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace firedodo_native
{
// Optional read-only GL observations. Unknown is retained, never guessed or
// promoted into a source-rendering admission condition.
struct ImpostorMaterialRasterObservation
{
    std::uint32_t dither=0,framebufferSrgb=0; // 0 unknown, 1 disabled, 2 enabled
    bool valid() const { return dither<=2 && framebufferSrgb<=2; }
};
struct ImpostorMaterialBinding
{
    std::uint32_t textureIndex=0,samplerIndex=0;
};
// Diagnostic material inputs, not rendered GL images or a runtime fallback.
// Geometry and shader state belong to the independently bound vertex witness.
struct ImpostorMaterialWitness
{
    static constexpr std::uint32_t version=1;
    static constexpr std::uint64_t maxFileBytes=512ull*1024*1024;
    ImpostorIdentity identity;
    GrassIdentity snapshotIdentity;
    Extent extent;
    std::uint64_t vertexWitnessBytes=0,vertexWitnessFNV64=0;
    std::vector<SkyTextureSnapshot> textures;
    std::vector<std::uint32_t> samplerTextureIndices;
    std::vector<ImpostorMaterialBinding> bindings;
    std::vector<ImpostorMaterialRasterObservation> observations;
};

namespace impostor_material_witness_detail
{
namespace vertex=impostor_vertex_witness_detail;
inline constexpr std::uint32_t magic=0x57544d49u; // "IMTW"
inline constexpr std::size_t headerBytes=128,footerBytes=8,bindingBytes=16,textureBytes=48,mipBytes=16;
inline constexpr const char* binaryName="source-material-inputs.bin";
inline constexpr const char* manifestName="source-material-inputs-manifest.json";
inline bool fail(std::string* diagnostic,const char* text)
{ if(diagnostic) *diagnostic=text; return false; }
inline bool sameIdentity(const GrassIdentity& a,const GrassIdentity& b)
{ return a.frame==b.frame && a.epoch==b.epoch && a.resource==b.resource && a.revision==b.revision; }
template<class T> inline bool sameWords(const T& a,const T& b)
{ return std::memcmp(a.data(),b.data(),sizeof(a))==0; }
inline bool add(std::uint64_t& size,std::uint64_t count)
{
    if(size>ImpostorMaterialWitness::maxFileBytes || count>ImpostorMaterialWitness::maxFileBytes-size) return false;
    size+=count; return true;
}
inline std::string hex(std::uint64_t value)
{ std::ostringstream text; text<<std::hex<<std::setfill('0')<<std::setw(16)<<value; return text.str(); }
inline bool samePose(const AvatarDrawMatrices& a,const AvatarDrawMatrices& b)
{
    return sameWords(a.modelViewProjection,b.modelViewProjection) && sameWords(a.normalTransform,b.normalTransform) &&
        sameWords(a.textureMatrix,b.textureMatrix) && a.body==b.body && a.cloth==b.cloth && sameWords(a.palette,b.palette) &&
        sameWords(a.wind,b.wind) && sameWords(a.sine,b.sine) && sameWords(a.gravity,b.gravity) &&
        sameWords(a.sourceProjectionGLZ,b.sourceProjectionGLZ) && a.hasSourceProjectionGLZ==b.hasSourceProjectionGLZ &&
        a.sourceRasterSubpixelBits==b.sourceRasterSubpixelBits;
}
inline bool sameDraw(const AvatarDraw& a,const AvatarDraw& b)
{
    return a.resource==b.resource && a.revision==b.revision && a.firstVertex==b.firstVertex && a.vertexCount==b.vertexCount &&
        a.firstIndex==b.firstIndex && a.indexCount==b.indexCount && a.textureIndex==b.textureIndex &&
        a.samplerIndex==b.samplerIndex && a.body==b.body;
}
inline bool sameState(const AvatarDrawState& a,const AvatarDrawState& b)
{
    return sameAvatarDrawState(a,b) && sameWords(a.blendConstant,b.blendConstant) &&
        std::memcmp(&a.minimumAlpha,&b.minimumAlpha,sizeof(float))==0;
}
inline bool sameVertex(const AvatarVertex& a,const AvatarVertex& b)
{
    return sameWords(a.position,b.position) && sameWords(a.normal,b.normal) && sameWords(a.uv,b.uv) &&
        sameWords(a.clothing,b.clothing) && std::memcmp(&a.weight,&b.weight,sizeof(float))==0;
}
inline bool matchesSource(const ImpostorGenerationSource& source,const ImpostorVertexWitness& witness)
{
    if(!sameImpostorIdentity(source.identity,witness.identity) || !sameIdentity(source.avatar.identity(),witness.snapshotIdentity) ||
       source.view.width!=witness.extent.width || source.view.height!=witness.extent.height ||
       source.avatar.draws().size()!=witness.draws.size() || source.avatar.vertices().size()!=witness.vertices.size() ||
       source.avatar.indices()!=witness.indices || source.view.matrices.size()!=witness.matrices.size() ||
       source.census.complete!=witness.census.complete || source.census.silhouette!=witness.census.silhouette ||
       vertex::censusCounts(source.census)!=vertex::censusCounts(witness.census)) return false;
    for(std::size_t at=0;at<witness.draws.size();++at)
        if(!sameDraw(source.avatar.draws()[at],witness.draws[at]) || !sameState(source.avatar.states()[at],witness.states[at]) ||
           !samePose(source.view.matrices[at],witness.matrices[at])) return false;
    for(std::size_t at=0;at<witness.vertices.size();++at)
        if(!sameVertex(source.avatar.vertices()[at],witness.vertices[at])) return false;
    return true;
}
struct View
{
    const ImpostorIdentity& identity;
    const GrassIdentity& snapshotIdentity;
    const Extent& extent;
    std::uint64_t vertexWitnessBytes,vertexWitnessFNV64;
    const std::vector<SkyTextureSnapshot>& textures;
    const std::vector<std::uint32_t>& samplers;
    const std::vector<ImpostorMaterialBinding>& bindings;
    const std::vector<ImpostorMaterialRasterObservation>& observations;
};
inline View view(const ImpostorMaterialWitness& input)
{ return {input.identity,input.snapshotIdentity,input.extent,input.vertexWitnessBytes,input.vertexWitnessFNV64,
    input.textures,input.samplerTextureIndices,input.bindings,input.observations}; }
inline bool valid(const View& input,const ImpostorVertexWitness& witness,std::size_t& size,std::string* diagnostic)
{
    size=0;
    if(!sameImpostorIdentity(input.identity,witness.identity) || !sameIdentity(input.snapshotIdentity,witness.snapshotIdentity) ||
       input.extent.width!=witness.extent.width || input.extent.height!=witness.extent.height ||
       input.bindings.empty() || input.bindings.size()>ImpostorVertexWitness::maxDraws || input.bindings.size()!=witness.draws.size() ||
       input.observations.size()!=input.bindings.size() || input.textures.empty() || input.textures.size()>AvatarSnapshot::maxTextures ||
       input.samplers.empty() || input.samplers.size()>AvatarSnapshot::maxSamplers ||
       input.textures.size()>input.bindings.size() || input.samplers.size()>input.bindings.size())
        return fail(diagnostic,"material-witness-identity-extent-or-counts");
    std::uint64_t total=headerBytes+footerBytes;
    if(!add(total,input.bindings.size()*bindingBytes) || !add(total,input.samplers.size()*4))
        return fail(diagnostic,"material-witness-byte-limit");
    for(const auto& texture:input.textures) {
        if(texture.validate()!=SkyTextureCheck::Ready || texture.role!=SkyTextureRole::Environment)
            return fail(diagnostic,"material-witness-invalid-avatar-texture");
        if(!add(total,textureBytes)) return fail(diagnostic,"material-witness-byte-limit");
        for(const auto& mip:texture.mips)
            if(!add(total,mipBytes) || !add(total,mip.bytes.size())) return fail(diagnostic,"material-witness-byte-limit");
    }
    for(auto image:input.samplers) if(image>=input.textures.size()) return fail(diagnostic,"material-witness-sampler-outside-textures");
    std::size_t seenTextures=0,seenSamplers=0;
    for(std::size_t at=0;at<input.bindings.size();++at) {
        const auto& binding=input.bindings[at]; const auto& draw=witness.draws[at];
        if(binding.textureIndex>=input.textures.size() || binding.samplerIndex>=input.samplers.size() ||
           binding.textureIndex!=draw.textureIndex || binding.samplerIndex!=draw.samplerIndex || !input.observations[at].valid())
            return fail(diagnostic,"material-witness-draw-binding-or-observation");
        const auto& texture=input.textures[binding.textureIndex];
        if(binding.textureIndex>seenTextures || binding.samplerIndex>seenSamplers)
            return fail(diagnostic,"material-witness-original-dedup-order");
        if(binding.textureIndex==seenTextures) {
            for(std::size_t prior=0;prior<seenTextures;++prior) if(sameAvatarTexture(texture,input.textures[prior]))
                return fail(diagnostic,"material-witness-duplicate-texture");
            ++seenTextures;
        }
        if(!sameAvatarSampler(texture,input.textures[input.samplers[binding.samplerIndex]]))
            return fail(diagnostic,"material-witness-sampler-interpretation");
        if(binding.samplerIndex==seenSamplers) {
            if(input.samplers[seenSamplers]!=binding.textureIndex) return fail(diagnostic,"material-witness-original-sampler-owner");
            for(std::size_t prior=0;prior<seenSamplers;++prior)
                if(sameAvatarSampler(texture,input.textures[input.samplers[prior]]))
                    return fail(diagnostic,"material-witness-duplicate-sampler");
            ++seenSamplers;
        }
    }
    if(seenTextures!=input.textures.size() || seenSamplers!=input.samplers.size())
        return fail(diagnostic,"material-witness-unreferenced-owned-range");
    size=static_cast<std::size_t>(total); return true;
}
inline bool boundVertex(const std::vector<std::uint8_t>& bytes,ImpostorVertexWitness& witness,std::string* diagnostic)
{
    if(bytes.size()<vertex::headerSize(1)+vertex::footerBytes || bytes.size()>ImpostorVertexWitness::maxFileBytes)
        return fail(diagnostic,"material-witness-bound-vertex-byte-limit");
    return decodeImpostorVertexWitness(bytes,witness,diagnostic);
}
inline bool bound(const View& input,const std::vector<std::uint8_t>& bytes)
{ return input.vertexWitnessBytes==bytes.size() && input.vertexWitnessFNV64==vertex::hash(bytes,bytes.size()); }
inline bool encode(const View& input,const std::vector<std::uint8_t>& vertexBytes,const ImpostorVertexWitness& witness,
    std::vector<std::uint8_t>& output,std::string* diagnostic)
{
    output.clear(); std::size_t expected=0;
    if(!bound(input,vertexBytes)) return fail(diagnostic,"material-witness-bound-vertex-bytes-or-hash");
    if(!valid(input,witness,expected,diagnostic)) return false;
    try {
        vertex::Writer out; out.bytes.reserve(expected);
        out.word(magic); out.word(ImpostorMaterialWitness::version); out.word(expected,8);
        for(Id value:{input.identity.avatar,input.identity.resource,input.identity.generation,input.identity.backend}) out.word(value,8);
        vertex::identity(out,input.snapshotIdentity); out.word(input.extent.width); out.word(input.extent.height);
        out.word(input.vertexWitnessBytes,8); out.word(input.vertexWitnessFNV64,8);
        out.word(input.textures.size()); out.word(input.samplers.size()); out.word(input.bindings.size());
        out.word(0); out.word(0); out.word(0); // rendered images, attachments, post lighting
        if(out.bytes.size()!=headerBytes) return fail(diagnostic,"material-witness-internal-header-size");
        for(std::size_t at=0;at<input.bindings.size();++at) {
            out.word(input.bindings[at].textureIndex); out.word(input.bindings[at].samplerIndex);
            out.word(input.observations[at].dither); out.word(input.observations[at].framebufferSrgb);
        }
        for(auto value:input.samplers) out.word(value);
        for(const auto& texture:input.textures) {
            out.word(texture.resource,8); out.word(texture.revision,8);
            for(auto value:{static_cast<std::uint32_t>(texture.role),static_cast<std::uint32_t>(texture.format),
                static_cast<std::uint32_t>(texture.u),static_cast<std::uint32_t>(texture.v),static_cast<std::uint32_t>(texture.filter),
                static_cast<std::uint32_t>(texture.lastMip.has_value()),texture.lastMip?*texture.lastMip:0u,
                static_cast<std::uint32_t>(texture.mips.size())}) out.word(value);
            for(const auto& mip:texture.mips) {
                out.word(mip.width); out.word(mip.height); out.word(mip.bytes.size(),8);
                out.bytes.insert(out.bytes.end(),mip.bytes.begin(),mip.bytes.end());
            }
        }
        out.word(vertex::hash(out.bytes,out.bytes.size()),8);
        if(out.bytes.size()!=expected) return fail(diagnostic,"material-witness-internal-payload-size");
        output=std::move(out.bytes); return true;
    } catch(...) { return fail(diagnostic,"material-witness-encode-allocation"); }
}
// Scan every size, enum, mip topology and float payload before allocating any
// material vectors/pixels. The raw file itself is already caller-owned.
inline bool scan(vertex::Reader& in,std::uint32_t textures,std::uint32_t samplers,std::uint32_t draws,std::string* diagnostic)
{
    if(!textures || textures>AvatarSnapshot::maxTextures || !samplers || samplers>AvatarSnapshot::maxSamplers ||
       !draws || draws>ImpostorVertexWitness::maxDraws || textures>draws || samplers>draws)
        return fail(diagnostic,"material-witness-count-limit");
    for(std::uint32_t at=0;at<draws;++at) {
        const auto image=in.integer(),sampler=in.integer(),dither=in.integer(),srgb=in.integer();
        if(!in.good || image>=textures || sampler>=samplers || dither>2 || srgb>2)
            return fail(diagnostic,"material-witness-draw-binding-or-observation");
    }
    for(std::uint32_t at=0;at<samplers;++at) if(in.integer()>=textures || !in.good)
        return fail(diagnostic,"material-witness-sampler-outside-textures");
    for(std::uint32_t at=0;at<textures;++at) {
        const auto resource=in.word(8),revision=in.word(8);
        const auto role=in.integer(),format=in.integer(),u=in.integer(),v=in.integer(),filter=in.integer();
        const auto hasLast=in.integer(),last=in.integer(),mips=in.integer();
        if(!in.good || !resource || !revision || role!=static_cast<unsigned>(SkyTextureRole::Environment) ||
           format>static_cast<unsigned>(SkyTextureFormat::LinearRGBA32F) || u>static_cast<unsigned>(SkyTextureWrap::Mirror) ||
           v>static_cast<unsigned>(SkyTextureWrap::Mirror) || filter>static_cast<unsigned>(SkyTextureFilter::NearestMipLinear) ||
           hasLast>1 || (!hasLast && last) || !mips || mips>14 || (hasLast && (last>=14 || mips!=last+1)))
            return fail(diagnostic,"material-witness-texture-enum-or-mip-count");
        std::uint32_t width=0,height=0,lastWidth=0,lastHeight=0; std::uint64_t textureSize=0;
        for(std::uint32_t level=0;level<mips;++level) {
            const auto w=in.integer(),h=in.integer(); const auto bytes=in.word(8);
            if(!in.good || !w || !h || w>8192 || h>8192 || (level && (w!=width || h!=height)) ||
               (level && lastWidth==1 && lastHeight==1)) return fail(diagnostic,"material-witness-mip-topology");
            const std::uint64_t expected=std::uint64_t(w)*h*(format==static_cast<unsigned>(SkyTextureFormat::LinearRGBA32F)?16u:4u);
            if(bytes!=expected || bytes>SkyTextureSnapshot::maxBytes-textureSize || in.at>in.end || bytes>in.end-in.at)
                return fail(diagnostic,"material-witness-mip-byte-limit-or-truncation");
            textureSize+=bytes;
            if(format==static_cast<unsigned>(SkyTextureFormat::LinearRGBA32F))
                for(std::size_t offset=0;offset<static_cast<std::size_t>(bytes);offset+=4) {
                    float value=0; std::memcpy(&value,in.bytes.data()+in.at+offset,4);
                    if(!std::isfinite(value)) return fail(diagnostic,"material-witness-nonfinite-float-pixel");
                }
            in.at+=static_cast<std::size_t>(bytes); lastWidth=w; lastHeight=h;
            width=w>1?w/2:1; height=h>1?h/2:1;
        }
        const bool usesMips=filter==static_cast<unsigned>(SkyTextureFilter::Trilinear) || filter==static_cast<unsigned>(SkyTextureFilter::NearestMipLinear);
        if(usesMips && !hasLast && (lastWidth!=1 || lastHeight!=1)) return fail(diagnostic,"material-witness-incomplete-mip-chain");
    }
    return in.good && in.at==in.end?true:fail(diagnostic,"material-witness-trailing-or-truncated-payload");
}
}

inline bool encodeImpostorMaterialWitness(const ImpostorMaterialWitness& input,const std::vector<std::uint8_t>& vertexBytes,
    std::vector<std::uint8_t>& output,std::string* diagnostic=nullptr)
{
    output.clear(); if(diagnostic) diagnostic->clear(); ImpostorVertexWitness witness;
    if(!impostor_material_witness_detail::boundVertex(vertexBytes,witness,diagnostic)) return false;
    return impostor_material_witness_detail::encode(impostor_material_witness_detail::view(input),vertexBytes,witness,output,diagnostic);
}
inline bool encodeImpostorMaterialWitness(const ImpostorGenerationSource& source,const std::vector<std::uint8_t>& vertexBytes,
    const std::vector<ImpostorMaterialRasterObservation>& observations,std::vector<std::uint8_t>& output,std::string* diagnostic=nullptr)
{
    using namespace impostor_material_witness_detail;
    output.clear(); if(diagnostic) diagnostic->clear();
    if(!source.valid() || source.avatar.draws().size()>ImpostorVertexWitness::maxDraws || observations.size()!=source.avatar.draws().size())
        return fail(diagnostic,"material-witness-invalid-generation-source-or-observations");
    ImpostorVertexWitness witness;
    if(!boundVertex(vertexBytes,witness,diagnostic)) return false;
    if(!matchesSource(source,witness)) return fail(diagnostic,"material-witness-vertex-does-not-match-source");
    try {
        std::vector<ImpostorMaterialBinding> bindings; bindings.reserve(source.avatar.draws().size());
        for(const auto& draw:source.avatar.draws()) bindings.push_back({draw.textureIndex,draw.samplerIndex});
        const Extent targetExtent{source.view.width,source.view.height};
        const View input{source.identity,source.avatar.identity(),targetExtent,vertexBytes.size(),vertex::hash(vertexBytes,vertexBytes.size()),
            source.avatar.textures(),source.avatar.samplerTextureIndices(),bindings,observations};
        return encode(input,vertexBytes,witness,output,diagnostic);
    } catch(...) { return fail(diagnostic,"material-witness-source-encode-allocation"); }
}
inline bool decodeImpostorMaterialWitness(const std::vector<std::uint8_t>& bytes,const std::vector<std::uint8_t>& vertexBytes,
    ImpostorMaterialWitness& output,std::string* diagnostic=nullptr)
{
    using namespace impostor_material_witness_detail;
    output={}; if(diagnostic) diagnostic->clear();
    if(bytes.size()<headerBytes+footerBytes || bytes.size()>ImpostorMaterialWitness::maxFileBytes ||
       vertexBytes.size()<vertex::headerSize(1)+vertex::footerBytes || vertexBytes.size()>ImpostorVertexWitness::maxFileBytes)
        return fail(diagnostic,"material-witness-file-or-bound-vertex-byte-limit");
    vertex::Reader footer{bytes,bytes.size()-footerBytes,bytes.size()};
    if(footer.word(8)!=vertex::hash(bytes,bytes.size()-footerBytes)) return fail(diagnostic,"material-witness-checksum");
    vertex::Reader in{bytes,0,bytes.size()-footerBytes};
    if(in.integer()!=magic || in.integer()!=ImpostorMaterialWitness::version || in.word(8)!=bytes.size())
        return fail(diagnostic,"material-witness-magic-version-or-size");
    ImpostorMaterialWitness input;
    input.identity.avatar=in.word(8); input.identity.resource=in.word(8); input.identity.generation=in.word(8); input.identity.backend=in.word(8);
    input.snapshotIdentity.frame=in.word(8); input.snapshotIdentity.epoch=in.word(8);
    input.snapshotIdentity.resource=in.word(8); input.snapshotIdentity.revision=in.word(8);
    input.extent.width=in.integer(); input.extent.height=in.integer();
    input.vertexWitnessBytes=in.word(8); input.vertexWitnessFNV64=in.word(8);
    const auto textures=in.integer(),samplers=in.integer(),draws=in.integer();
    if(in.integer()!=0 || in.integer()!=0 || in.integer()!=0 || !in.good || in.at!=headerBytes)
        return fail(diagnostic,"material-witness-unsupported-scope-or-header");
    if(input.vertexWitnessBytes!=vertexBytes.size() || input.vertexWitnessFNV64!=vertex::hash(vertexBytes,vertexBytes.size()))
        return fail(diagnostic,"material-witness-bound-vertex-bytes-or-hash");
    auto preflight=in;
    if(!scan(preflight,textures,samplers,draws,diagnostic)) return false;
    ImpostorVertexWitness witness;
    if(!boundVertex(vertexBytes,witness,diagnostic)) return false;
    if(!sameImpostorIdentity(input.identity,witness.identity) || !sameIdentity(input.snapshotIdentity,witness.snapshotIdentity) ||
       input.extent.width!=witness.extent.width || input.extent.height!=witness.extent.height || draws!=witness.draws.size())
        return fail(diagnostic,"material-witness-bound-vertex-identity-extent-or-draws");
    try {
        input.bindings.resize(draws); input.observations.resize(draws); input.samplerTextureIndices.resize(samplers); input.textures.resize(textures);
        for(std::size_t at=0;at<draws;++at) {
            input.bindings[at].textureIndex=in.integer(); input.bindings[at].samplerIndex=in.integer();
            input.observations[at].dither=in.integer(); input.observations[at].framebufferSrgb=in.integer();
        }
        for(auto& value:input.samplerTextureIndices) value=in.integer();
        for(auto& texture:input.textures) {
            texture.resource=in.word(8); texture.revision=in.word(8); texture.role=static_cast<SkyTextureRole>(in.integer());
            texture.format=static_cast<SkyTextureFormat>(in.integer()); texture.u=static_cast<SkyTextureWrap>(in.integer());
            texture.v=static_cast<SkyTextureWrap>(in.integer()); texture.filter=static_cast<SkyTextureFilter>(in.integer());
            const auto hasLast=in.integer(),last=in.integer(),mips=in.integer(); if(hasLast) texture.lastMip=last;
            texture.mips.resize(mips);
            for(auto& mip:texture.mips) {
                mip.width=in.integer(); mip.height=in.integer(); const auto count=static_cast<std::size_t>(in.word(8));
                mip.bytes.assign(bytes.begin()+static_cast<std::ptrdiff_t>(in.at),bytes.begin()+static_cast<std::ptrdiff_t>(in.at+count)); in.at+=count;
            }
        }
        std::size_t expected=0;
        if(!in.good || in.at!=in.end || !valid(view(input),witness,expected,diagnostic) || expected!=bytes.size())
            return fail(diagnostic,"material-witness-decoded-validation");
        output=std::move(input); return true;
    } catch(...) { return fail(diagnostic,"material-witness-decode-allocation"); }
}

inline bool rehydrateImpostorMaterialAvatar(const ImpostorMaterialWitness& material,const ImpostorVertexWitness& witness,
    AvatarSnapshot& output,std::string* diagnostic=nullptr)
{
    using namespace impostor_material_witness_detail;
    output.clear(); if(diagnostic) diagnostic->clear(); std::vector<std::uint8_t> vertexBytes;
    if(!encodeImpostorVertexWitness(witness,vertexBytes,diagnostic)) return false;
    std::size_t expected=0;
    if(!bound(view(material),vertexBytes) || !valid(view(material),witness,expected,diagnostic))
        return fail(diagnostic,"material-witness-rehydrate-binding-or-validation");
    try {
        std::vector<AvatarDrawSource> sources(witness.draws.size()); std::vector<std::uint32_t> local=witness.indices;
        for(std::size_t at=0;at<witness.draws.size();++at) {
            const auto& draw=witness.draws[at]; auto& source=sources[at];
            source.resource=draw.resource; source.revision=draw.revision;
            source.vertices=witness.vertices.data()+draw.firstVertex; source.vertexCount=draw.vertexCount;
            source.indices=local.data()+draw.firstIndex; source.indexCount=draw.indexCount;
            for(std::size_t index=draw.firstIndex;index<std::size_t(draw.firstIndex)+draw.indexCount;++index) local[index]-=draw.firstVertex;
            source.texture=&material.textures[material.bindings[at].textureIndex]; source.state=witness.states[at]; source.body=draw.body;
        }
        AvatarSnapshot candidate;
        if(candidate.capture(witness.snapshotIdentity,sources.data(),sources.size())!=GrassCheck::Ready ||
           !sameIdentity(candidate.identity(),witness.snapshotIdentity) || candidate.draws().size()!=witness.draws.size() ||
           candidate.indices()!=witness.indices || candidate.vertices().size()!=witness.vertices.size() ||
           candidate.textures().size()!=material.textures.size() || candidate.samplerTextureIndices()!=material.samplerTextureIndices)
            return fail(diagnostic,"material-witness-rehydration-changed-owned-layout");
        for(std::size_t at=0;at<witness.draws.size();++at)
            if(!sameDraw(candidate.draws()[at],witness.draws[at]) || !sameState(candidate.states()[at],witness.states[at]))
                return fail(diagnostic,"material-witness-rehydration-changed-draw-order");
        for(std::size_t at=0;at<witness.vertices.size();++at) if(!sameVertex(candidate.vertices()[at],witness.vertices[at]))
            return fail(diagnostic,"material-witness-rehydration-changed-vertex-bits");
        for(std::size_t at=0;at<material.textures.size();++at) if(!sameAvatarTexture(candidate.textures()[at],material.textures[at]))
            return fail(diagnostic,"material-witness-rehydration-changed-texture-order");
        output=std::move(candidate); return true;
    } catch(...) { return fail(diagnostic,"material-witness-rehydrate-allocation"); }
}

inline bool writeImpostorMaterialWitness(const std::filesystem::path& directory,const ImpostorGenerationSource& source,
    const std::vector<std::uint8_t>& vertexBytes,const std::vector<ImpostorMaterialRasterObservation>& observations,
    std::string* diagnostic=nullptr)
{
    using namespace impostor_material_witness_detail;
    if(diagnostic) diagnostic->clear(); std::vector<std::uint8_t> bytes;
    if(!encodeImpostorMaterialWitness(source,vertexBytes,observations,bytes,diagnostic)) return false;
#if defined(_WIN32)
    struct Files {
        std::array<HANDLE,2> handles{{INVALID_HANDLE_VALUE,INVALID_HANDLE_VALUE}};
        std::array<std::filesystem::path,2> paths; std::array<bool,2> created{}; bool complete=false;
        ~Files() { for(auto handle:handles) if(handle!=INVALID_HANDLE_VALUE) CloseHandle(handle);
            if(!complete) for(std::size_t at=0;at<paths.size();++at) if(created[at]) DeleteFileW(paths[at].c_str()); }
    } files;
    try {
        std::error_code error;
        if(!std::filesystem::is_directory(directory,error) || error) return fail(diagnostic,"material-witness-directory-must-already-exist");
        files.paths={{directory/binaryName,directory/manifestName}};
        for(const auto& path:files.paths) if(std::filesystem::exists(path,error) || error)
            return fail(diagnostic,"material-witness-output-already-exists-or-inaccessible");
        for(std::size_t at=0;at<files.paths.size();++at) {
            files.handles[at]=CreateFileW(files.paths[at].c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(files.handles[at]==INVALID_HANDLE_VALUE) return fail(diagnostic,"material-witness-create-new-failed");
            files.created[at]=true;
        }
        const auto write=[](HANDLE handle,const void* data,std::size_t size) {
            if(size>MAXDWORD) return false;
            DWORD written=0; return WriteFile(handle,data,static_cast<DWORD>(size),&written,nullptr)&&written==size&&FlushFileBuffers(handle);
        };
        if(!write(files.handles[0],bytes.data(),bytes.size())) return fail(diagnostic,"material-witness-binary-write-failed");
        std::ostringstream manifest;
        manifest<<"{\n  \"schema\":\"firedodo-impostor-material-witness-v1\",\n  \"scope\":\"deferred-avatar-material-inputs-only\",\n"
            <<"  \"binary\":\""<<binaryName<<"\",\n  \"bytes\":"<<bytes.size()
            <<",\n  \"binaryFNV1a64\":\""<<hex(vertex::hash(bytes,bytes.size()))<<"\",\n  \"footerFNV1a64\":\""
            <<hex(vertex::hash(bytes,bytes.size()-footerBytes))<<"\",\n  \"vertexWitnessBytes\":"<<vertexBytes.size()
            <<",\n  \"vertexWitnessFNV64\":\""<<hex(vertex::hash(vertexBytes,vertexBytes.size()))<<"\",\n"
            <<"  \"avatar\":"<<source.identity.avatar<<",\n  \"resource\":"<<source.identity.resource
            <<",\n  \"generation\":"<<source.identity.generation<<",\n  \"backend\":"<<source.identity.backend
            <<",\n  \"sourceFrame\":"<<source.avatar.identity().frame<<",\n  \"width\":"<<source.view.width<<",\n  \"height\":"<<source.view.height
            <<",\n  \"textures\":"<<source.avatar.textures().size()<<",\n  \"samplers\":"<<source.avatar.samplerTextureIndices().size()
            <<",\n  \"draws\":"<<source.avatar.draws().size()<<",\n  \"texturePixelBytes\":"<<source.avatar.textureBytes()
            <<",\n  \"checksum\":\"FNV-1a-64-over-all-prior-bytes;uint64-little-endian-footer\",\n"
            <<"  \"pixelRowOrder\":\"UV-v0-first;all-owned-mips-verbatim\",\n  \"observationStates\":\"0:unknown;1:disabled;2:enabled\",\n"
            <<"  \"diagnosticOnly\":true,\n  \"renderedImageInputs\":0,\n  \"GLImageImports\":0,\n  \"attachmentGeometry\":0,\n"
            <<"  \"postLighting\":0,\n  \"parityAccepted\":false\n}\n";
        const auto text=manifest.str();
        if(!write(files.handles[1],text.data(),text.size())) return fail(diagnostic,"material-witness-manifest-write-failed");
        files.complete=true; return true;
    } catch(...) { return fail(diagnostic,"material-witness-write-exception"); }
#else
    (void)directory; return fail(diagnostic,"material-witness-create-new-writer-requires-windows");
#endif
}
}
