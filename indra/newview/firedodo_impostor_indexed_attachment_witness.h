// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_impostor_vertex_witness.h"
#include <iomanip>

namespace firedodo_native
{
// Saved diagnostic ownership evidence. These bytes are never renderer inputs.
// Each stage serializes its actual source packet, not an observer-side copy.
namespace impostor_indexed_witness_detail
{
inline constexpr std::uint32_t magic = 0x57424949u, version = 1;
inline constexpr std::size_t maxBytes = 384u * 1024u * 1024u;
using Writer = impostor_vertex_witness_detail::Writer;
inline bool fail(std::string *diagnostic, const char *text)
{
    if (diagnostic)
        *diagnostic = text;
    return false;
}
inline void pose(Writer &out, const GrassDrawMatrices &value)
{
    out.floats(value.modelViewProjection);
    out.floats(value.modelView);
    out.floats(value.normalTransform);
}
inline void vertices(Writer &out, const std::vector<GrassVertex> &values)
{
    for (const auto &value : values)
    {
        out.floats(value.position);
        out.floats(value.normal);
        out.floats(value.uv);
        for (auto byte : value.color)
            out.word(byte, 1);
        out.floats(value.weights);
    }
}
inline void texture(Writer &out, const SkyTextureSnapshot &value)
{
    out.word(value.resource, 8);
    out.word(value.revision, 8);
    for (auto word :
         {unsigned(value.role), unsigned(value.format), unsigned(value.u), unsigned(value.v), unsigned(value.filter),
          unsigned(value.lastMip.has_value()), value.lastMip.value_or(0u), unsigned(value.mips.size())})
        out.word(word);
    for (const auto &mip : value.mips)
    {
        out.word(mip.width);
        out.word(mip.height);
        out.word(mip.bytes.size(), 8);
        out.bytes.insert(out.bytes.end(), mip.bytes.begin(), mip.bytes.end());
    }
}
inline void camera(Writer &out, const ImpostorDepthCamera &value)
{
    out.word(value.enabled);
    out.word(value.frame, 8);
    out.word(value.extent.width);
    out.word(value.extent.height);
    out.floats(value.projection);
    out.floats(value.view);
    for (double scalar : value.coordinateOrigin)
    {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &scalar, 8);
        out.word(bits, 8);
    }
    out.floats(value.anchor);
}
inline const char *stageName(const char *stage)
{
    return stage && (std::strcmp(stage, "source") == 0 || std::strcmp(stage, "retired") == 0) ? stage : nullptr;
}
inline std::string basename(const char *stage, const char *suffix)
{
    return std::string("indexed-") + stage + "-inputs" + suffix;
}
} // namespace impostor_indexed_witness_detail

inline bool encodeImpostorIndexedAttachmentWitness(const ImpostorGenerationSource &source,
                                                   std::vector<std::uint8_t> &output, std::string *diagnostic = nullptr,
                                                   const ImpostorRetiredSourceWitness *retired = nullptr)
{
    using namespace impostor_indexed_witness_detail;
    output.clear();
    if (diagnostic)
        diagnostic->clear();
    if ((!source.valid() && !(retired && retired->matches(source))) ||
        !source.indexedAttachment.enabled() || !source.indexedAttachment.valid() ||
        !source.indexedAttachment.matches(source.simpleAttachment, source.simpleAttachmentView,
                                          source.simpleAttachmentStates))
        return fail(diagnostic, "indexed-witness-requires-actual-valid-indexed-source");
    try
    {
        const auto &original = source.indexedAttachment;
        const auto &lowered = source.simpleAttachment;
        std::uint64_t ownership = 0, loweredImages = 0;
        for (const auto &image : lowered.textures())
            for (const auto &mip : image.mips)
                loweredImages += mip.bytes.size();
        const auto lowerBytes =
            lowered.vertices().size() * 52ull + lowered.indices().size() * 4ull + loweredImages + 64u * 1024u;
        if (!original.dynamicBytes(ownership) || ownership > maxBytes || lowerBytes > maxBytes - ownership)
            return fail(diagnostic, "indexed-witness-owned-byte-limit");
        Writer out;
        out.word(magic);
        out.word(version);
        out.word(0, 8);
        for (Id word :
             {source.identity.avatar, source.identity.resource, source.identity.generation, source.identity.backend})
            out.word(word, 8);
        out.word(source.avatar.identity().frame, 8);
        out.word(source.view.width);
        out.word(source.view.height);
        for (auto count : {source.census.simpleAttachmentDraws, source.census.alphaMaskAttachmentDraws,
                           source.census.simpleAttachmentMeshRoots, source.census.simpleAttachmentMeshDraws,
                           source.census.simpleAttachmentMeshVertices, source.census.simpleAttachmentMeshIndices})
            out.word(count, 8);
        out.word(source.simpleAttachmentMeshDrawMask);
        out.word(source.simpleAttachmentAlphaMaskDrawMask);
        const auto raster = selectImpostorAvatarSourceRaster(source.avatar, source.view);
        out.word(static_cast<std::uint32_t>(raster.mode));
        out.word(raster.viewport);
        camera(out, source.depthCamera);
        out.word(original.resource(), 8);
        out.word(original.revision(), 8);
        out.word(original.alphaMask());
        out.scalar(original.alphaCutoff());
        out.word(original.vertices().size());
        out.word(original.indices().size());
        out.word(original.faces().size());
        out.word(original.runs().size());
        pose(out, original.pose());
        impostor_vertex_witness_detail::state(out, original.state());
        out.floats(original.textureMatrix());
        vertices(out, original.vertices());
        for (auto index : original.indices())
            out.word(index);
        for (auto selector : original.selectors())
            out.word(selector);
        for (const auto &face : original.faces())
            for (auto word : {face.firstVertex, face.vertexCount, face.firstIndex, face.indexCount, face.textureSlot})
                out.word(word);
        for (const auto &run : original.runs())
            for (auto word : {run.firstIndex, run.indexCount, run.textureSlot})
                out.word(word);
        for (const auto &image : original.palette())
            texture(out, image);
        impostor_vertex_witness_detail::identity(out, lowered.identity());
        out.word(source.simpleAttachmentView.width);
        out.word(source.simpleAttachmentView.height);
        out.floats(source.simpleAttachmentView.clear);
        out.word(lowered.vertices().size());
        out.word(lowered.indices().size());
        out.word(lowered.draws().size());
        out.word(lowered.textures().size());
        vertices(out, lowered.vertices());
        for (auto index : lowered.indices())
            out.word(index);
        for (const auto &image : lowered.textures())
            texture(out, image);
        for (std::size_t at = 0; at < lowered.draws().size(); ++at)
        {
            const auto &draw = lowered.draws()[at];
            out.word(draw.resource, 8);
            out.word(draw.revision, 8);
            for (auto word : {draw.firstVertex, draw.vertexCount, draw.firstIndex, draw.indexCount, draw.textureIndex})
                out.word(word);
            out.floats(draw.model);
            out.floats(draw.textureMatrix);
            out.scalar(draw.alphaCutoff);
            out.word(draw.skinned);
            pose(out, source.simpleAttachmentView.matrices[at]);
            impostor_vertex_witness_detail::state(out, source.simpleAttachmentStates[at]);
        }
        if (out.bytes.size() > maxBytes - 8)
            return fail(diagnostic, "indexed-witness-wire-byte-limit");
        const auto total = out.bytes.size() + 8;
        for (unsigned lane = 0; lane < 8; ++lane)
            out.bytes[8 + lane] = static_cast<std::uint8_t>(total >> (lane * 8));
        out.word(impostor_vertex_witness_detail::hash(out.bytes, out.bytes.size()), 8);
        output = std::move(out.bytes);
        return true;
    }
    catch (...)
    {
        return fail(diagnostic, "indexed-witness-encode-allocation");
    }
}

inline bool writeImpostorIndexedAttachmentWitness(const std::filesystem::path &directory, const char *stage,
                                                  const ImpostorGenerationSource &source,
                                                  std::string *diagnostic = nullptr,
                                                  const ImpostorRetiredSourceWitness *retired = nullptr)
{
    using namespace impostor_indexed_witness_detail;
    if (diagnostic)
        diagnostic->clear();
    if (!stageName(stage))
        return fail(diagnostic, "indexed-witness-stage-must-be-source-or-retired");
    std::vector<std::uint8_t> bytes;
    if (!encodeImpostorIndexedAttachmentWitness(source, bytes, diagnostic, retired))
        return false;
#if defined(_WIN32)
    struct Files
    {
        std::array<HANDLE, 2> handles{{INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE}};
        std::array<std::filesystem::path, 2> paths;
        std::array<bool, 2> created{};
        bool complete = false;
        ~Files()
        {
            for (auto handle : handles)
                if (handle != INVALID_HANDLE_VALUE)
                    CloseHandle(handle);
            if (!complete)
                for (std::size_t at = 0; at < paths.size(); ++at)
                    if (created[at])
                        DeleteFileW(paths[at].c_str());
        }
    } files;
    try
    {
        std::error_code error;
        if (!std::filesystem::is_directory(directory, error) || error)
            return fail(diagnostic, "indexed-witness-existing-directory-required");
        const auto binaryName = basename(stage, ".bin"), manifestName = basename(stage, "-manifest.json");
        files.paths = {{directory / binaryName, directory / manifestName}};
        for (const auto &path : files.paths)
            if (std::filesystem::exists(path, error) || error)
                return fail(diagnostic, "indexed-witness-output-already-exists-or-inaccessible");
        for (std::size_t at = 0; at < files.paths.size(); ++at)
        {
            files.handles[at] = CreateFileW(files.paths[at].c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                            FILE_ATTRIBUTE_NORMAL, nullptr);
            if (files.handles[at] == INVALID_HANDLE_VALUE)
                return fail(diagnostic, "indexed-witness-create-new-failed");
            files.created[at] = true;
        }
        const auto write = [](HANDLE handle, const void *data, std::size_t size) {
            if (size > MAXDWORD)
                return false;
            DWORD written = 0;
            return WriteFile(handle, data, static_cast<DWORD>(size), &written, nullptr) && written == size;
        };
        if (!write(files.handles[0], bytes.data(), bytes.size()))
            return fail(diagnostic, "indexed-witness-binary-write-failed");
        const auto &original = source.indexedAttachment;
        std::ostringstream manifest;
        manifest
            << "{\n\"schema\":\"firedodo-impostor-indexed-attachment-witness-v1\",\n\"formatVersion\":1,\n\"stage\":\""
            << stage << "\",\n\"binary\":\"" << binaryName << "\",\n\"bytes\":" << bytes.size()
            << ",\n\"binaryFNV1a64\":\"" << std::hex << std::setw(16) << std::setfill('0')
            << impostor_vertex_witness_detail::hash(bytes, bytes.size()) << std::dec
            << "\",\n\"sourceFrame\":" << source.avatar.identity().frame << ",\n\"avatar\":" << source.identity.avatar
            << ",\n\"resource\":" << source.identity.resource << ",\n\"generation\":" << source.identity.generation
            << ",\n\"backend\":" << source.identity.backend << ",\n\"width\":" << source.view.width
            << ",\n\"height\":" << source.view.height
            << ",\n\"physicalAttachmentDraws\":" << source.census.simpleAttachmentDraws
            << ",\n\"nativeAttachmentRuns\":" << source.simpleAttachmentNativeRunCount()
            << ",\n\"originalVertices\":" << original.vertices().size()
            << ",\n\"originalIndices\":" << original.indices().size()
            << ",\n\"originalFaces\":" << original.faces().size()
            << ",\n\"loweredVertices\":" << source.simpleAttachment.vertices().size()
            << ",\n\"loweredIndices\":" << source.simpleAttachment.indices().size()
            << ",\n\"scalar\":\"IEEE754-binary32\",\n\"byteOrder\":\"little-endian\",\n\"checksum\":\"FNV-1a-64-over-"
               "all-prior-bytes;uint64-little-endian-footer\","
            << "\n\"scope\":\"actual-owned-indexed-original-and-lowered-packet-only\",\n\"renderedImageInputs\":0,"
               "\n\"liveProvenanceCryptographicallyWitnessed\":false\n}\n";
        const auto text = manifest.str();
        if (!write(files.handles[1], text.data(), text.size()))
            return fail(diagnostic, "indexed-witness-manifest-write-failed");
        files.complete = true;
        return true;
    }
    catch (...)
    {
        return fail(diagnostic, "indexed-witness-write-exception");
    }
#else
    (void)directory;
    return fail(diagnostic, "indexed-witness-create-new-requires-windows");
#endif
}
} // namespace firedodo_native
