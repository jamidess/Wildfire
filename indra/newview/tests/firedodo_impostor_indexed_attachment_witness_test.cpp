// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_indexed_attachment_witness.h"
#include "../firedodo_impostor_generation_capture.h"
#include "../firedodo_native_impostor_atlas.h"
#include <array>
#include <chrono>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
// Reuse the authored CPU fixture without putting its generic names into
// global lookup during deferred native-header template instantiation.
namespace indexed_witness_fixture
{
#define main firedodo_indexed_attachment_contract_main
#include "firedodo_impostor_indexed_attachment_test.cpp"
#undef main
}

namespace indexed_witness_test
{
unsigned assertions = 0;
void require(bool condition, const char *message)
{
    ++assertions;
    if (!condition)
        throw std::runtime_error(message);
}
std::vector<std::uint8_t> read(const std::filesystem::path &path)
{
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}
void run()
{
    using namespace firedodo_native;
    require(NativeImpostorAtlasImage{}.indexedSourcePacket() == nullptr, "default image cannot expose a source packet");
    for (bool masked : {false, true})
    {
        auto source = indexed_witness_fixture::complete(masked);
        std::vector<std::uint8_t> bytes, repeated;
        std::string diagnostic;
        require(encodeImpostorIndexedAttachmentWitness(source, bytes, &diagnostic) && diagnostic.empty(),
                "actual full source encodes");
        require(encodeImpostorIndexedAttachmentWitness(source, repeated) && bytes == repeated,
                "same immutable packet has deterministic bytes");
        impostor_vertex_witness_detail::Reader header{bytes, 0, bytes.size(), true};
        require(header.integer() == 0x57424949u && header.integer() == 1 && header.word(8) == bytes.size(),
                "version size and magic explicit");
        require(header.word(8) == source.identity.avatar && header.word(8) == source.identity.resource &&
                    header.word(8) == source.identity.generation && header.word(8) == source.identity.backend,
                "actual source identity retained");
        require(header.word(8) == source.avatar.identity().frame && header.integer() == 16 && header.integer() == 16,
                "actual frame extent retained");
        require(header.word(8) == 1 && header.word(8) == (masked ? 1u : 0u) && header.word(8) == 1 &&
                    header.word(8) == 1 && header.word(8) == 12 && header.word(8) == 12,
                "physical census remains one independently from native three");
        require(header.integer() == 7 && header.integer() == (masked ? 7u : 0u),
                "native mesh and family masks retained");
        std::uint32_t signedZero = 0;
        std::memcpy(&signedZero, bytes.data() + 816, 4);
        require(signedZero == 0x80000000u, "original vertex UV negative zero survives canonical scalar encoding");
        std::uint64_t footer = 0;
        std::memcpy(&footer, bytes.data() + bytes.size() - 8, 8);
        require(footer == impostor_vertex_witness_detail::hash(bytes, bytes.size() - 8),
                "checksum binds every preceding byte");
        for (unsigned mutation = 0; mutation < 7; ++mutation)
        {
            auto invalid = source;
            if (mutation == 0)
                invalid.indexedAttachment = {};
            else if (mutation == 1)
                invalid.census.simpleAttachmentDraws = 3;
            else if (mutation == 2)
                invalid.simpleAttachmentMeshDrawMask = 1;
            else if (mutation == 3)
                invalid.simpleAttachmentView.matrices[1].modelView[1] = -0.f;
            else if (mutation == 4)
                invalid.simpleAttachmentStates[1].minimumAlpha =
                    std::nextafter(invalid.simpleAttachmentStates[1].minimumAlpha, 1.f);
            else if (mutation == 5)
                invalid.simpleAttachmentAlphaMaskDrawMask = masked ? 3 : 1;
            else
                invalid.identity = {};
            repeated.assign(4, 42);
            require(!encodeImpostorIndexedAttachmentWitness(invalid, repeated, &diagnostic) && repeated.empty() &&
                        !diagnostic.empty(),
                    "invalid or substituted source cannot emit a partial diagnostic prefix");
        }
        const auto suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                            (masked ? "-mask" : "-simple");
        const auto directory = std::filesystem::temp_directory_path() / ("firedodo-indexed-witness-" + suffix);
        struct Remove
        {
            std::filesystem::path path;
            ~Remove()
            {
                std::error_code error;
                std::filesystem::remove_all(path, error);
            }
        } cleanup{directory};
        require(std::filesystem::create_directory(directory), "fresh bounded temporary directory created");
        require(writeImpostorIndexedAttachmentWitness(directory, "source", source, &diagnostic) &&
                    writeImpostorIndexedAttachmentWitness(directory, "retired", source, &diagnostic),
                "both actual packet stages use create-new writer");
        const auto original = read(directory / "indexed-source-inputs.bin");
        require(original == bytes && read(directory / "indexed-retired-inputs.bin") == bytes,
                "writer preserves all source and retired bytes");
        require(!writeImpostorIndexedAttachmentWitness(directory, "source", source, &diagnostic) &&
                    read(directory / "indexed-source-inputs.bin") == original,
                "duplicate output cannot overwrite retained evidence");
        require(!writeImpostorIndexedAttachmentWitness(directory, "../escape", source, &diagnostic) &&
                    !writeImpostorIndexedAttachmentWitness(directory, nullptr, source, &diagnostic),
                "stage is a closed basename enum");
        require(!writeImpostorIndexedAttachmentWitness(directory / "missing", "source", source, &diagnostic),
                "writer does not create arbitrary directories");
        const auto manifest = read(directory / "indexed-source-inputs-manifest.json");
        const std::string text(manifest.begin(), manifest.end());
        require(text.find("\"nativeAttachmentRuns\":3") != std::string::npos &&
                    text.find("\"physicalAttachmentDraws\":1") != std::string::npos &&
                    text.find("\"liveProvenanceCryptographicallyWitnessed\":false") != std::string::npos,
                "manifest distinguishes counts and bounded diagnostic claim");
    }
}
} // namespace indexed_witness_test
int main()
{
    try
    {
        indexed_witness_test::run();
        std::cout << "PASS indexed attachment witness CPU " << indexed_witness_test::assertions << " checks\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << "FAIL " << error.what() << " after " << indexed_witness_test::assertions << " checks\n";
        return 1;
    }
}
