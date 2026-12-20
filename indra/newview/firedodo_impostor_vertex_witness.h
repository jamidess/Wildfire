// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor.h"
#include "firedodo_native_impostor_raster.h"
#include <cstring>
#include <filesystem>
#include <limits>
#include <sstream>
#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace firedodo_native
{
// Diagnostic vertex-stage evidence only. This DTO cannot construct an atlas:
// it deliberately omits material pixels, attachment geometry and post lighting.
// Native matrices are row-major column-vector matrices. rawGLProjection holds
// the exact 16 glGetUniformfv words, in GL column-major order, without conversion:
// body draws use projection_matrix; rigid draws use modelview_projection_matrix.
struct ImpostorVertexWitness
{
    static constexpr std::uint32_t version=4;
    std::uint32_t formatVersion=version;
    // v1/v2/v3 semantics stay fixed. v3 adds 2: owned GL-Z late depth without XY snapping.
    // v4 adds 3: the same late depth with mirrored source Y and unchanged diagnostic coordinates.
    // 0: canonical VS + identity GS; 1: owned GL-Z row + source late-Z/snap GS.
    std::uint32_t nativeRasterPolicy=0,nativeRasterViewport=0;
    static constexpr std::size_t maxDraws=64,maxVertices=131072,maxIndices=393216;
    static constexpr std::size_t maxFileBytes=32u*1024*1024;
    ImpostorIdentity identity;
    GrassIdentity snapshotIdentity;
    Extent extent;
    ImpostorGenerationCensus census;
    std::vector<AvatarVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<AvatarDraw> draws;
    std::vector<AvatarDrawState> states;
    std::vector<AvatarDrawMatrices> matrices;
    std::vector<std::array<float,16>> rawGLProjection;
};

namespace impostor_vertex_witness_detail
{
inline constexpr std::uint32_t magic=0x57565449u; // bytes "ITVW"
inline constexpr std::size_t headerBytes=200,drawBytes=1284,vertexBytes=13*4,footerBytes=8;
inline constexpr std::size_t headerSize(std::uint32_t version) { return version==1?192:(version>=2 && version<=4)?200:0; }
inline constexpr std::size_t drawSize(std::uint32_t version) { return version==1?1260:(version>=2 && version<=4)?1284:0; }
inline constexpr const char* binaryName="source-vertex-inputs.bin";
inline constexpr const char* manifestName="source-vertex-inputs-manifest.json";
inline bool fail(std::string* diagnostic,const char* text)
{ if(diagnostic) *diagnostic=text; return false; }
inline bool sizeFor(std::size_t draws,std::size_t vertices,std::size_t indices,std::size_t& bytes,
    std::uint32_t version=ImpostorVertexWitness::version)
{
    bytes=0;
    if(!headerSize(version) || !draws || draws>ImpostorVertexWitness::maxDraws || !vertices || vertices>ImpostorVertexWitness::maxVertices ||
       !indices || indices>ImpostorVertexWitness::maxIndices) return false;
    const auto total=headerSize(version)+footerBytes+draws*drawSize(version)+vertices*vertexBytes+indices*4;
    if(total>ImpostorVertexWitness::maxFileBytes) return false;
    bytes=total; return true;
}
template<class Values> inline bool finite(const Values& values)
{ for(float value:values) if(!std::isfinite(value)) return false; return true; }
inline bool valid(const ImpostorVertexWitness& input,std::size_t& bytes,std::string* diagnostic)
{
    if(!sizeFor(input.draws.size(),input.vertices.size(),input.indices.size(),bytes,input.formatVersion))
        return fail(diagnostic,"vertex-witness-count-or-byte-limit");
    if(!input.identity.valid() || !input.snapshotIdentity.valid() || !input.extent.width || !input.extent.height ||
       input.extent.width>512 || input.extent.height>512 || !input.census.valid())
        return fail(diagnostic,"vertex-witness-identity-extent-or-census");
    if(input.states.size()!=input.draws.size() || input.matrices.size()!=input.draws.size() ||
       input.rawGLProjection.size()!=input.draws.size())
        return fail(diagnostic,"vertex-witness-per-draw-count");
    if(input.census.postDeferredEyeDraws>64 || input.census.postDeferredRepeatEyeDraws>64 ||
       input.census.simpleAttachmentDraws>ImpostorGenerationSource::maxSimpleAttachmentDraws)
        return fail(diagnostic,"vertex-witness-context-count");
    for(const auto& vertex:input.vertices) {
        auto normal=vertex.normal;
        if(!finite(vertex.position) || !finite(vertex.normal) || !finite(vertex.uv) || !finite(vertex.clothing) ||
           !std::isfinite(vertex.weight) || !normalizeAvatarVector(normal))
            return fail(diagnostic,"vertex-witness-nonfinite-or-invalid-vertex");
    }
    std::size_t nextVertex=0,nextIndex=0,body=0,rigid=0,transparent=0;
    bool bodySeen=false,transparentSeen=false;
    for(std::size_t at=0;at<input.draws.size();++at) {
        const auto& draw=input.draws[at]; const auto& state=input.states[at]; const auto& pose=input.matrices[at];
        if(!draw.resource || !draw.revision || !draw.vertexCount || !draw.indexCount || draw.indexCount%3 ||
           draw.firstVertex!=nextVertex || draw.firstIndex!=nextIndex ||
           draw.vertexCount>input.vertices.size()-nextVertex || draw.indexCount>input.indices.size()-nextIndex ||
           draw.textureIndex>=AvatarSnapshot::maxTextures || draw.samplerIndex>=AvatarSnapshot::maxSamplers)
            return fail(diagnostic,"vertex-witness-draw-range-or-identity");
        if(!state.valid() || !pose.valid() || !finite(input.rawGLProjection[at]) || draw.body!=pose.body ||
           (bodySeen && !draw.body) || (transparentSeen && draw.body && !state.transparentBody) ||
           (state.transparentBody && (!draw.body || state.scope!=AvatarDrawScope::ImpostorGeneration)))
            return fail(diagnostic,"vertex-witness-draw-state-pose-or-order");
        for(std::size_t index=draw.firstIndex;index<nextIndex+draw.indexCount;++index)
            if(input.indices[index]<draw.firstVertex || input.indices[index]>=nextVertex+draw.vertexCount)
                return fail(diagnostic,"vertex-witness-index-outside-original-draw");
        for(std::size_t vertex=draw.firstVertex;vertex<nextVertex+draw.vertexCount;++vertex)
            if(!validAvatarTransformedVertex(input.vertices[vertex],pose))
                return fail(diagnostic,"vertex-witness-undefined-transformed-vertex");
        bodySeen|=draw.body; transparentSeen|=state.transparentBody;
        body+=draw.body && !state.transparentBody; rigid+=!draw.body; transparent+=state.transparentBody;
        nextVertex+=draw.vertexCount; nextIndex+=draw.indexCount;
    }
    if(input.formatVersion==1) {
        if(input.nativeRasterPolicy || input.nativeRasterViewport)
            return fail(diagnostic,"vertex-witness-v1-has-no-native-raster-policy");
        for(const auto& pose:input.matrices) {
            if(pose.hasSourceProjectionGLZ || pose.sourceRasterSubpixelBits ||
               std::memcmp(pose.sourceProjectionGLZ.data(),std::array<float,4>{}.data(),16))
                return fail(diagnostic,"vertex-witness-v1-has-no-owned-source-row");
        }
    } else {
        for(std::size_t at=0;at<input.matrices.size();++at) {
            const auto& pose=input.matrices[at];
            if(pose.hasSourceProjectionGLZ) {
                for(unsigned lane=0;lane<4;++lane)
                    if(std::memcmp(&pose.sourceProjectionGLZ[lane],&input.rawGLProjection[at][lane*4+2],4))
                        return fail(diagnostic,"vertex-witness-owned-row-not-verbatim-raw-gl");
                // Precision other than eight bits is retained as evidence but
                // must disable the source raster correction, never inferred.
                for(unsigned lane=0;lane<4;++lane) {
                    const float native=.5f*(pose.sourceProjectionGLZ[lane]+pose.modelViewProjection[12+lane]);
                    if(!std::isfinite(native) || std::memcmp(&native,&pose.modelViewProjection[8+lane],4))
                        return fail(diagnostic,"vertex-witness-owned-row-forward-conversion");
                }
            } else if(pose.sourceRasterSubpixelBits ||
                      std::memcmp(pose.sourceProjectionGLZ.data(),std::array<float,4>{}.data(),16))
                return fail(diagnostic,"vertex-witness-absent-row-has-hidden-metadata");
        }
        // Historical v2 witnesses describe only the original guarded XY snap.
        // In particular saved v2 policy0 and v3 policy2 never acquire v4 mirrored semantics.
        const auto selection=input.formatVersion==4?selectImpostorAvatarSourceRaster(input.vertices,input.draws,input.states,input.matrices,
            input.indices,input.extent.width,input.extent.height):selectImpostorAvatarRaster(input.vertices,input.draws,input.states,input.matrices,
            input.indices,input.extent.width,input.extent.height);
        const auto viewport=input.formatVersion==2?static_cast<std::uint32_t>(impostorAvatarRasterViewport(
            input.vertices,input.draws,input.states,input.matrices,input.indices,input.extent.width,input.extent.height)):
            selection.viewport;
        const auto policy=input.formatVersion==2?(viewport?1u:0u):static_cast<std::uint32_t>(selection.mode);
        if(input.nativeRasterPolicy!=policy || input.nativeRasterViewport!=viewport)
            return fail(diagnostic,"vertex-witness-native-raster-policy-disagrees-with-owned-inputs");
    }
    if(nextVertex!=input.vertices.size() || nextIndex!=input.indices.size() || body!=input.census.opaqueBodyDraws ||
       rigid!=input.census.rigidEyeDraws || transparent!=input.census.transparentBodyDraws)
        return fail(diagnostic,"vertex-witness-unowned-range-or-census");
    return true;
}
inline std::uint64_t hash(const std::vector<std::uint8_t>& bytes,std::size_t count)
{
    std::uint64_t value=14695981039346656037ull;
    for(std::size_t at=0;at<count;++at) { value^=bytes[at]; value*=1099511628211ull; }
    return value;
}
struct Writer
{
    std::vector<std::uint8_t> bytes;
    void word(std::uint64_t value,unsigned width=4) {
        for(unsigned at=0;at<width;++at) bytes.push_back(static_cast<std::uint8_t>(value>>(at*8)));
    }
    void scalar(float value) { std::uint32_t bits=0; std::memcpy(&bits,&value,4); word(bits); }
    template<class Values> void floats(const Values& values) { for(float value:values) scalar(value); }
};
struct Reader
{
    const std::vector<std::uint8_t>& bytes;
    std::size_t at=0,end=0;
    bool good=true;
    std::uint64_t word(unsigned width=4) {
        if(!good || at>end || width>end-at) { good=false; return 0; }
        std::uint64_t result=0;
        for(unsigned lane=0;lane<width;++lane) result|=std::uint64_t(bytes[at++])<<(lane*8);
        return result;
    }
    std::uint32_t integer() { return static_cast<std::uint32_t>(word()); }
    bool boolean() { const auto value=integer(); if(value>1) good=false; return value==1; }
    float scalar() { const auto bits=integer(); float result=0; std::memcpy(&result,&bits,4); return result; }
    template<class Values> void floats(Values& values) { for(float& value:values) value=scalar(); }
};
inline void identity(Writer& out,const GrassIdentity& value)
{ for(Id word:{value.frame,value.epoch,value.resource,value.revision}) out.word(word,8); }
inline void state(Writer& out,const AvatarDrawState& value)
{
    for(unsigned word:{unsigned(value.depthTest),unsigned(value.depthWrite),unsigned(value.cullEnabled),
        unsigned(value.blendEnabled),unsigned(value.scope),unsigned(value.transparentBody)}) out.word(word);
    for(const auto& blend:value.blends) {
        out.word(blend.enabled);
        for(auto word:{blend.sourceRgb,blend.destinationRgb,blend.sourceAlpha,blend.destinationAlpha,
            blend.equationRgb,blend.equationAlpha}) out.word(word);
    }
    out.floats(value.blendConstant);
    for(auto word:{value.depthFunction,value.cullFace,value.frontFace}) out.word(word);
    for(auto word:value.colorWriteMasks) out.word(word);
    for(auto word:value.textureSwizzle) out.word(word);
    out.scalar(value.minimumAlpha);
}
inline void state(Reader& in,AvatarDrawState& value)
{
    value.depthTest=in.boolean(); value.depthWrite=in.boolean(); value.cullEnabled=in.boolean();
    value.blendEnabled=in.boolean(); const auto scope=in.integer();
    if(scope>unsigned(AvatarDrawScope::ImpostorGeneration)) in.good=false;
    value.scope=static_cast<AvatarDrawScope>(scope); value.transparentBody=in.boolean();
    for(auto& blend:value.blends) {
        blend.enabled=in.boolean(); blend.sourceRgb=in.integer(); blend.destinationRgb=in.integer();
        blend.sourceAlpha=in.integer(); blend.destinationAlpha=in.integer();
        blend.equationRgb=in.integer(); blend.equationAlpha=in.integer();
    }
    in.floats(value.blendConstant); value.depthFunction=in.integer(); value.cullFace=in.integer(); value.frontFace=in.integer();
    for(auto& mask:value.colorWriteMasks) {
        const auto word=in.integer(); if(word>15) in.good=false; mask=static_cast<std::uint8_t>(word);
    }
    for(auto& word:value.textureSwizzle) word=in.integer();
    value.minimumAlpha=in.scalar();
}
inline void pose(Writer& out,const AvatarDrawMatrices& value)
{
    out.floats(value.modelViewProjection); out.floats(value.normalTransform); out.floats(value.textureMatrix);
    out.word(value.body); out.word(value.cloth);
    for(const auto& row:value.palette) out.floats(row);
    out.floats(value.wind); out.floats(value.sine); out.floats(value.gravity);
}
inline void pose(Reader& in,AvatarDrawMatrices& value)
{
    in.floats(value.modelViewProjection); in.floats(value.normalTransform); in.floats(value.textureMatrix);
    value.body=in.boolean(); value.cloth=in.boolean();
    for(auto& row:value.palette) in.floats(row);
    in.floats(value.wind); in.floats(value.sine); in.floats(value.gravity);
}
inline std::array<std::size_t,9> censusCounts(const ImpostorGenerationCensus& value)
{
    return {{value.opaqueBodyDraws,value.rigidEyeDraws,value.transparentBodyDraws,value.postDeferredEyeDraws,
        value.postDeferredRepeatEyeDraws,value.unsupportedDraws,value.transparentDraws,value.attachmentDraws,
        value.simpleAttachmentDraws}};
}
}

inline bool encodeImpostorVertexWitness(const ImpostorVertexWitness& input,std::vector<std::uint8_t>& bytes,
    std::string* diagnostic=nullptr)
{
    static_assert(sizeof(float)==4 && std::numeric_limits<float>::is_iec559,"witness requires IEEE binary32");
    using namespace impostor_vertex_witness_detail;
    bytes.clear(); if(diagnostic) diagnostic->clear(); std::size_t expected=0;
    if(!valid(input,expected,diagnostic)) return false;
    try {
        Writer out; out.bytes.reserve(expected);
        out.word(magic); out.word(input.formatVersion); out.word(expected);
        for(Id word:{input.identity.avatar,input.identity.resource,input.identity.generation,input.identity.backend}) out.word(word,8);
        identity(out,input.snapshotIdentity); out.word(input.extent.width); out.word(input.extent.height);
        // Four mandatory zero flags: rendered images, material pixels, post
        // lighting and attachment geometry are not serialized by this schema.
        for(unsigned at=0;at<4;++at) out.word(0);
        out.word(input.census.complete); out.word(input.census.silhouette);
        for(auto count:censusCounts(input.census)) out.word(count,8);
        out.word(input.draws.size()); out.word(input.vertices.size()); out.word(input.indices.size());
        if(input.formatVersion>=2) { out.word(input.nativeRasterPolicy); out.word(input.nativeRasterViewport); }
        for(std::size_t at=0;at<input.draws.size();++at) {
            const auto& draw=input.draws[at]; out.word(draw.resource,8); out.word(draw.revision,8);
            for(auto word:{draw.firstVertex,draw.vertexCount,draw.firstIndex,draw.indexCount,draw.textureIndex,draw.samplerIndex}) out.word(word);
            out.word(draw.body); state(out,input.states[at]); pose(out,input.matrices[at]); out.floats(input.rawGLProjection[at]);
            if(input.formatVersion>=2) {
                out.floats(input.matrices[at].sourceProjectionGLZ); out.word(input.matrices[at].hasSourceProjectionGLZ);
                out.word(input.matrices[at].sourceRasterSubpixelBits);
            }
        }
        for(const auto& vertex:input.vertices) {
            out.floats(vertex.position); out.floats(vertex.normal); out.floats(vertex.uv); out.scalar(vertex.weight); out.floats(vertex.clothing);
        }
        for(auto index:input.indices) out.word(index);
        out.word(hash(out.bytes,out.bytes.size()),8);
        if(out.bytes.size()!=expected) return fail(diagnostic,"vertex-witness-internal-wire-size");
        bytes=std::move(out.bytes); return true;
    } catch(...) { return fail(diagnostic,"vertex-witness-encode-allocation"); }
}

inline bool encodeImpostorVertexWitness(const ImpostorGenerationSource& source,
    const std::vector<std::array<float,16>>& rawGLProjection,std::vector<std::uint8_t>& bytes,
    std::string* diagnostic=nullptr,std::uint32_t formatVersion=ImpostorVertexWitness::version)
{
    using namespace impostor_vertex_witness_detail;
    bytes.clear(); if(diagnostic) diagnostic->clear(); std::size_t size=0;
    // All count/size checks precede the diagnostic's first allocation or deep copy.
    if(!sizeFor(source.avatar.draws().size(),source.avatar.vertices().size(),source.avatar.indices().size(),size,formatVersion) ||
       rawGLProjection.size()!=source.avatar.draws().size()) return fail(diagnostic,"vertex-witness-source-count-limit");
    if(!source.valid()) return fail(diagnostic,"vertex-witness-invalid-generation-source");
    for(const auto& matrix:rawGLProjection) if(!finite(matrix)) return fail(diagnostic,"vertex-witness-nonfinite-raw-gl-projection");
    try {
        ImpostorVertexWitness input; input.formatVersion=formatVersion;
        input.identity=source.identity; input.snapshotIdentity=source.avatar.identity();
        input.extent={source.view.width,source.view.height}; input.census=source.census;
        input.vertices=source.avatar.vertices(); input.indices=source.avatar.indices(); input.draws=source.avatar.draws();
        input.states=source.avatar.states(); input.matrices=source.view.matrices; input.rawGLProjection=rawGLProjection;
        if(formatVersion>=3) {
            const auto selection=formatVersion==4?selectImpostorAvatarSourceRaster(source.avatar,source.view):
                selectImpostorAvatarRaster(source.avatar,source.view);
            input.nativeRasterViewport=selection.viewport;
            input.nativeRasterPolicy=static_cast<std::uint32_t>(selection.mode);
        } else if(formatVersion==2) {
            input.nativeRasterViewport=static_cast<std::uint32_t>(impostorAvatarRasterViewport(source.avatar,source.view));
            input.nativeRasterPolicy=input.nativeRasterViewport?1u:0u;
        }
        return encodeImpostorVertexWitness(input,bytes,diagnostic);
    } catch(...) { return fail(diagnostic,"vertex-witness-source-copy-allocation"); }
}

// Pure, explicitly invoked CPU decoding. Nothing in the renderer automatically
// reads a witness or accepts it as a source-generation/atlas input.
inline bool decodeImpostorVertexWitness(const std::vector<std::uint8_t>& bytes,ImpostorVertexWitness& output,
    std::string* diagnostic=nullptr)
{
    using namespace impostor_vertex_witness_detail;
    output={}; if(diagnostic) diagnostic->clear();
    if(bytes.size()<headerSize(1)+footerBytes || bytes.size()>ImpostorVertexWitness::maxFileBytes)
        return fail(diagnostic,"vertex-witness-file-size");
    Reader footer{bytes,bytes.size()-footerBytes,bytes.size()};
    if(footer.word(8)!=hash(bytes,bytes.size()-footerBytes)) return fail(diagnostic,"vertex-witness-checksum");
    Reader in{bytes,0,bytes.size()-footerBytes};
    const auto inputMagic=in.integer(),formatVersion=in.integer(),inputSize=in.integer();
    if(inputMagic!=magic || !headerSize(formatVersion) || inputSize!=bytes.size())
        return fail(diagnostic,"vertex-witness-magic-version-or-size");
    ImpostorVertexWitness input; input.formatVersion=formatVersion;
    input.identity.avatar=in.word(8); input.identity.resource=in.word(8); input.identity.generation=in.word(8); input.identity.backend=in.word(8);
    input.snapshotIdentity.frame=in.word(8); input.snapshotIdentity.epoch=in.word(8);
    input.snapshotIdentity.resource=in.word(8); input.snapshotIdentity.revision=in.word(8);
    input.extent.width=in.integer(); input.extent.height=in.integer();
    for(unsigned at=0;at<4;++at) if(in.integer()!=0) return fail(diagnostic,"vertex-witness-unsupported-scope");
    input.census.complete=in.boolean(); input.census.silhouette=in.boolean();
    const std::array<std::size_t*,9> counts{{&input.census.opaqueBodyDraws,&input.census.rigidEyeDraws,
        &input.census.transparentBodyDraws,&input.census.postDeferredEyeDraws,&input.census.postDeferredRepeatEyeDraws,
        &input.census.unsupportedDraws,&input.census.transparentDraws,&input.census.attachmentDraws,&input.census.simpleAttachmentDraws}};
    for(auto* count:counts) {
        const auto value=in.word(8);
        if(value>(std::numeric_limits<std::size_t>::max)()) return fail(diagnostic,"vertex-witness-context-integer-overflow");
        *count=static_cast<std::size_t>(value);
    }
    const auto drawCount=in.integer(),vertexCount=in.integer(),indexCount=in.integer(); std::size_t expected=0;
    if(formatVersion>=2) { input.nativeRasterPolicy=in.integer(); input.nativeRasterViewport=in.integer(); }
    if(!in.good || in.at!=headerSize(formatVersion) || !sizeFor(drawCount,vertexCount,indexCount,expected,formatVersion) || expected!=bytes.size())
        return fail(diagnostic,"vertex-witness-count-or-payload-size");
    try {
        input.draws.resize(drawCount); input.states.resize(drawCount); input.matrices.resize(drawCount);
        input.rawGLProjection.resize(drawCount); input.vertices.resize(vertexCount); input.indices.resize(indexCount);
        for(std::size_t at=0;at<drawCount;++at) {
            auto& draw=input.draws[at]; draw.resource=in.word(8); draw.revision=in.word(8);
            draw.firstVertex=in.integer(); draw.vertexCount=in.integer(); draw.firstIndex=in.integer(); draw.indexCount=in.integer();
            draw.textureIndex=in.integer(); draw.samplerIndex=in.integer(); draw.body=in.boolean();
            state(in,input.states[at]); pose(in,input.matrices[at]); in.floats(input.rawGLProjection[at]);
            if(formatVersion>=2) {
                in.floats(input.matrices[at].sourceProjectionGLZ); input.matrices[at].hasSourceProjectionGLZ=in.boolean();
                input.matrices[at].sourceRasterSubpixelBits=in.integer();
            }
        }
        for(auto& vertex:input.vertices) {
            in.floats(vertex.position); in.floats(vertex.normal); in.floats(vertex.uv); vertex.weight=in.scalar(); in.floats(vertex.clothing);
        }
        for(auto& index:input.indices) index=in.integer();
        if(!in.good || in.at!=in.end || !valid(input,expected,diagnostic)) {
            if(diagnostic && diagnostic->empty()) *diagnostic="vertex-witness-invalid-payload";
            return false;
        }
        output=std::move(input); return true;
    } catch(...) { return fail(diagnostic,"vertex-witness-decode-allocation"); }
}

inline bool writeImpostorVertexWitness(const std::filesystem::path& directory,const ImpostorGenerationSource& source,
    const std::vector<std::array<float,16>>& rawGLProjection,std::string* diagnostic=nullptr)
{
    using namespace impostor_vertex_witness_detail;
    if(diagnostic) diagnostic->clear();
    std::vector<std::uint8_t> bytes;
    if(!encodeImpostorVertexWitness(source,rawGLProjection,bytes,diagnostic)) return false;
#if defined(_WIN32)
    struct Files {
        std::array<HANDLE,2> handles{{INVALID_HANDLE_VALUE,INVALID_HANDLE_VALUE}};
        std::array<std::filesystem::path,2> paths;
        std::array<bool,2> created{};
        bool complete=false;
        ~Files() {
            for(auto file:handles) if(file!=INVALID_HANDLE_VALUE) CloseHandle(file);
            if(!complete) for(std::size_t at=0;at<paths.size();++at) if(created[at]) DeleteFileW(paths[at].c_str());
        }
    } files;
    try {
        std::error_code error;
        if(!std::filesystem::is_directory(directory,error) || error)
            return fail(diagnostic,"vertex-witness-directory-must-already-exist");
        files.paths={{directory/binaryName,directory/manifestName}};
        for(const auto& path:files.paths) {
            if(std::filesystem::exists(path,error) || error) return fail(diagnostic,"vertex-witness-output-already-exists-or-inaccessible");
        }
        for(std::size_t at=0;at<files.paths.size();++at) {
            files.handles[at]=CreateFileW(files.paths[at].c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(files.handles[at]==INVALID_HANDLE_VALUE) return fail(diagnostic,"vertex-witness-create-new-failed");
            files.created[at]=true;
        }
        const auto write=[](HANDLE file,const void* data,std::size_t size) {
            if(size>MAXDWORD) return false;
            DWORD written=0; return WriteFile(file,data,static_cast<DWORD>(size),&written,nullptr) && written==size;
        };
        if(!write(files.handles[0],bytes.data(),bytes.size())) return fail(diagnostic,"vertex-witness-binary-write-failed");
        const auto selection=selectImpostorAvatarSourceRaster(source.avatar,source.view);
        std::ostringstream manifest;
        manifest<<"{\n  \"schema\":\"firedodo-impostor-vertex-witness-v4\",\n  \"scope\":\"deferred-avatar-vertex-stage-only\",\n  \"formatVersion\":4,\n"
            <<"  \"binary\":\""<<binaryName<<"\",\n  \"bytes\":"<<bytes.size()<<",\n  \"sourceFrame\":"<<source.avatar.identity().frame
            <<",\n  \"avatar\":"<<source.identity.avatar<<",\n  \"resource\":"<<source.identity.resource<<",\n  \"generation\":"<<source.identity.generation
            <<",\n  \"backend\":"<<source.identity.backend<<",\n  \"width\":"<<source.view.width<<",\n  \"height\":"<<source.view.height
            <<",\n  \"draws\":"<<source.avatar.draws().size()<<",\n  \"vertices\":"<<source.avatar.vertices().size()
            <<",\n  \"indices\":"<<source.avatar.indices().size()<<",\n  \"simpleAttachmentDrawsContext\":"<<source.census.simpleAttachmentDraws
            <<",\n  \"scalar\":\"IEEE754-binary32\",\n  \"byteOrder\":\"little-endian\",\n"
            <<"  \"checksum\":\"FNV-1a-64-over-all-prior-bytes;uint64-little-endian-footer\",\n"
            <<"  \"nativeMatrixOrder\":\"row-major-column-vector\",\n  \"rawGLProjectionOrder\":\"glGetUniformfv-column-major-verbatim\",\n"
            <<"  \"rawGLProjectionMeaning\":\"body:projection_matrix;rigid:modelview_projection_matrix\",\n"
            <<"  \"vertexFloats\":\"position3-normal3-uv2-weight1-clothing4\",\n  \"indexOrder\":\"original-snapshot-global-uint32-index-order\",\n"
            <<"  \"renderedImageInputs\":0,\n  \"materialPixels\":0,\n  \"attachmentGeometry\":0,\n  \"postLighting\":0,\n  \"GLHandles\":0,\n"
            <<"  \"nativeRasterPolicy\":"<<static_cast<std::uint32_t>(selection.mode)
            <<",\n  \"nativeRasterViewport\":"<<selection.viewport
            <<",\n  \"nativeRasterMeaning\":\"0:canonical-native-vs-identity-gs;1:owned-original-gl-z-row-cb8..11-and-viewport-cb39-with-source-late-z-snap-gs;3:owned-original-gl-z-row-cb8..11-and-minus-two-cb39-with-source-late-z-mirrored-y-gs\",\n"
            <<"  \"finalD24OrAlphaReplay\":false\n}\n";
        const auto text=manifest.str();
        if(!write(files.handles[1],text.data(),text.size())) return fail(diagnostic,"vertex-witness-manifest-write-failed");
        files.complete=true; return true;
    } catch(...) { return fail(diagnostic,"vertex-witness-write-exception"); }
#else
    (void)directory;
    return fail(diagnostic,"vertex-witness-create-new-writer-requires-windows");
#endif
}
}
