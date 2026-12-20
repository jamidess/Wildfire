// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_indexed_attachment_stream.h"
#include "../firedodo_impostor_simple_attachment_main.h"
#include <array>
#include <iostream>
#include <set>
#include <stdexcept>

namespace
{
using namespace firedodo_native;
unsigned checks = 0;
void     check(bool value, const char* reason)
{
    ++checks;
    if (!value)
        throw std::runtime_error(reason);
}
struct Fixture
{
    std::vector<std::uint8_t> positions = std::vector<std::uint8_t>(22 * 16, 0xa5), normals = std::vector<std::uint8_t>(22 * 16, 0x5a),
                              uvs = std::vector<std::uint8_t>(22 * 8), colors = std::vector<std::uint8_t>(22 * 4);
    std::vector<std::uint16_t>                 indices = std::vector<std::uint16_t>(20, 0xffff);
    std::vector<ImpostorIndexedAttachmentFace> faces{ { 7, 3, 5, 3, 0 }, { 10, 4, 8, 6, 1 }, { 14, 3, 14, 3, 0 } };
    Fixture()
    {
        for (unsigned vertex = 0; vertex < 22; ++vertex)
        {
            const std::array<float, 3>        p{ { static_cast<float>(vertex) * .1f, static_cast<float>(vertex) * -.07f, -1.f } };
            const std::array<float, 3>        n{ { 0, 0, 1 } };
            const auto                        coordinate = static_cast<float>(vertex);
            const std::array<float, 2>        uv{ { .137f + coordinate, .173f - coordinate } };
            const std::array<std::uint8_t, 4> tint{ { 17, 83, 191, 0 } };
            std::memcpy(positions.data() + vertex * 16, p.data(), sizeof(p));
            std::memcpy(normals.data() + vertex * 16, n.data(), sizeof(n));
            std::memcpy(uvs.data() + vertex * 8, uv.data(), sizeof(uv));
            std::memcpy(colors.data() + vertex * 4, tint.data(), sizeof(tint));
        }
        const std::array<std::uint32_t, 11> selectors{ { 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0x3f800000 } };
        for (unsigned at = 0; at < selectors.size(); ++at)
            std::memcpy(positions.data() + (7 + at) * 16 + 12, &selectors[at], 4);
        const std::array<std::uint16_t, 12> local{ { 0, 1, 2, 3, 4, 5, 5, 4, 6, 7, 8, 9 } };
        for (unsigned at = 0; at < local.size(); ++at)
            indices[5 + at] = static_cast<std::uint16_t>(7 + local[at]);
    }
    ImpostorIndexedAttachmentStreamInput input() const
    {
        ImpostorIndexedAttachmentStreamInput result;
        result.positions  = { positions.data(), positions.size(), 16 };
        result.normals    = { normals.data(), normals.size(), 16 };
        result.uvs        = { uvs.data(), uvs.size(), 8 };
        result.colors     = { colors.data(), colors.size(), 4 };
        result.indices    = reinterpret_cast<const std::uint8_t*>(indices.data());
        result.indexBytes = indices.size() * sizeof(std::uint16_t);
        result.first      = 7;
        result.last       = 17;
        result.offset     = 5;
        result.count      = 12;
        result.faces      = faces.data();
        result.faceCount  = faces.size();
        return result;
    }
};
ImpostorIndexedAttachmentBatch batch(const ImpostorIndexedAttachmentStream& stream)
{
    std::array<SkyTextureSnapshot, 2> images;
    for (unsigned slot = 0; slot < 2; ++slot)
    {
        auto& image    = images[slot];
        image.resource = 901 + slot;
        image.revision = 1;
        image.role     = SkyTextureRole::Environment;
        image.format   = SkyTextureFormat::LinearRGBA32F;
        image.filter   = SkyTextureFilter::Point;
        image.lastMip  = 0;
        const std::array<float, 4> rgba{ { .2f + static_cast<float>(slot) * .1f, .4f, .6f, 1 } };
        SkyTextureMip              mip;
        mip.width = mip.height = 1;
        mip.bytes.resize(sizeof(rgba));
        std::memcpy(mip.bytes.data(), rgba.data(), sizeof(rgba));
        image.mips.push_back(std::move(mip));
    }
    ImpostorIndexedAttachmentBatchInput input;
    input.resource    = 801;
    input.revision    = 1;
    input.vertices    = stream.vertices.data();
    input.vertexCount = stream.vertices.size();
    input.indices     = stream.indices.data();
    input.indexCount  = stream.indices.size();
    input.selectors   = stream.selectors.data();
    input.faces       = stream.faces.data();
    input.faceCount   = stream.faces.size();
    input.palette     = { { &images[0], &images[1] } };
    GrassDrawMatrices pose;
    pose.modelViewProjection = pose.modelView = { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } };
    pose.normalTransform                      = { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 } };
    AvatarDrawState state;
    state.scope        = AvatarDrawScope::ImpostorGeneration;
    state.minimumAlpha = 0;
    ImpostorIndexedAttachmentBatch result;
    check(result.capture(input, pose, state) && result.valid(),
          "actual original transaction admits the full selected range with unused padding");
    return result;
}
void streamTests()
{
    Fixture                         selected;
    ImpostorIndexedAttachmentStream actual;
    check(captureImpostorIndexedAttachmentStream(selected.input(), actual), "bounded SoA streams admit nonzero physical VBO/index offsets");
    check(actual.vertices.size() == 11 && actual.selectors.size() == 11 &&
              actual.indices == std::vector<std::uint32_t>({ 0, 1, 2, 3, 4, 5, 5, 4, 6, 7, 8, 9 }),
          "selected padding and exact A/B/B/A index order survive without compaction");
    check(actual.selectors == std::vector<std::uint32_t>({ 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0x3f800000 }),
          "position.w is copied as integer bits, including unreferenced float-one bit pattern");
    for (unsigned at = 0; at < actual.vertices.size(); ++at)
    {
        const auto  source = 7 + at;
        const auto& vertex = actual.vertices[at];
        check(std::memcmp(vertex.position.data(), selected.positions.data() + source * 16, 12) == 0 &&
                  std::memcmp(vertex.normal.data(), selected.normals.data() + source * 16, 12) == 0 &&
                  std::memcmp(vertex.uv.data(), selected.uvs.data() + source * 8, 8) == 0 &&
                  std::memcmp(vertex.color.data(), selected.colors.data() + source * 4, 4) == 0 && vertex.weights == std::array<float, 4>{},
              "every original selected position, normal, UV and tint remains bitwise unchanged; static weights canonical zero");
    }
    check(actual.faces.size() == 3 && actual.faces[0].firstVertex == 0 && actual.faces[0].firstIndex == 0 &&
              actual.faces[1].firstVertex == 3 && actual.faces[1].firstIndex == 3 && actual.faces[1].indexCount == 6 &&
              actual.faces[2].firstVertex == 7 && actual.faces[2].firstIndex == 9,
          "absolute root face spans rebase once while their original triangle intervals remain contiguous");
    const auto retired = batch(actual);
    check(impostorIndexedAttachmentStreamMatchesTopology(actual, retired) && impostorIndexedAttachmentStreamMatchesSource(actual, retired),
          "current full source stream exactly matches immutable original topology and every vertex field");
    auto moved = actual;
    moved.vertices[0].position[0] += 2;
    check(impostorIndexedAttachmentStreamMatchesTopology(moved, retired),
          "main topology check deliberately ignores camera/local geometry observations");
    for (unsigned field = 0; field < 5; ++field)
    {
        auto changed = actual;
        if (field == 0)
            changed.vertices[0].position[0] += 1;
        if (field == 1)
            changed.vertices[0].normal[1] += .1f;
        if (field == 2)
            changed.vertices[0].uv[0] += .2f;
        if (field == 3)
            changed.vertices[0].color[1] ^= 1;
        if (field == 4)
            changed.vertices[0].weights[0] = .25f;
        check(impostorIndexedAttachmentStreamMatchesTopology(changed, retired) &&
                  !impostorIndexedAttachmentStreamMatchesSource(changed, retired),
              "source equality binds every original vertex field while main topology remains separately scoped");
    }
    for (unsigned field = 0; field < 4; ++field)
    {
        auto changed = actual;
        if (field == 0)
            std::swap(changed.indices[0], changed.indices[1]);
        if (field == 1)
            changed.selectors.back() ^= 1;
        if (field == 2)
            changed.faces[1].textureSlot = 0;
        if (field == 3)
            changed.vertices.pop_back();
        check(!impostorIndexedAttachmentStreamMatchesTopology(changed, retired),
              "current winding/selector/face/selected-span substitution cannot reuse a source lease");
    }
    for (unsigned field = 0; field < 13; ++field)
    {
        Fixture broken;
        auto    input = broken.input();
        if (field == 0)
            input.positions.bytes = 17 * 16;
        if (field == 1)
            input.normals.stride = 8;
        if (field == 2)
            input.colors.data = nullptr;
        if (field == 3)
            input.indexBytes = (input.offset + input.count - 1) * 2;
        if (field == 4)
            broken.faces[1].firstIndex++;
        if (field == 5)
            broken.faces[1].vertexCount = 3;
        if (field == 6)
        {
            const std::uint32_t wrong = 0;
            std::memcpy(broken.positions.data() + 10 * 16 + 12, &wrong, 4);
        }
        if (field == 7)
            broken.indices[5] = 6;
        if (field == 8)
            input.count = 15;
        if (field == 9)
        {
            for (auto& face : broken.faces)
                face.textureSlot = 0;
            const std::uint32_t slot = 0;
            for (unsigned at = 7; at < 17; ++at)
                std::memcpy(broken.positions.data() + at * 16 + 12, &slot, 4);
        }
        if (field == 10)
            input.faceCount = 9;
        if (field == 11)
            input.first = input.last + 1;
        if (field == 12)
            input.count = 11;
        auto observed = actual;
        check(!captureImpostorIndexedAttachmentStream(input, observed) && observed.vertices.empty() && observed.indices.empty() &&
                  observed.selectors.empty() && observed.faces.empty(),
              "malformed or foreign source streams reject atomically without a partial tape");
    }
}
void materialIds()
{
    std::set<Id> values;
    for (Id physical = 1; physical < 5; ++physical)
        for (unsigned slot = 0; slot < 2; ++slot)
        {
            Id value = 0;
            check(impostorIndexedAttachmentMaterialId(physical, slot, value) && value >= (Id(1) << 63) &&
                      value != (std::numeric_limits<Id>::max)() && values.insert(value).second && value != physical,
                  "indexed material IDs are source-local, distinct per slot/event and disjoint from all legacy physical IDs");
        }
    Id value = 17;
    check(!impostorIndexedAttachmentMaterialId(0, 0, value) && value == 0, "zero physical material identity rejects");
    check(!impostorIndexedAttachmentMaterialId(impostorIndexedAttachmentPhysicalLimit, 0, value) && value == 0,
          "physical counter cannot cross reserved namespace");
    check(!impostorIndexedAttachmentMaterialId(1, 2, value) && value == 0, "third palette slot remains unsupported");
    check(!impostorIndexedAttachmentMaterialId(impostorIndexedAttachmentPhysicalLimit - 1, 1, value) && value == 0,
          "invalid UINT64_MAX native identity is never emitted");
}
void mainRouting()
{
    using Capture = ImpostorSimpleAttachmentMainCapture;
    using Route   = ImpostorSimpleAttachmentMainRoute;
    for (bool masked : { false, true }) for (bool depth : { false, true })
    {
        ImpostorSimpleAttachmentMainTicket ticket;
        ticket.mainFrame            = 901;
        ticket.sourceFrame          = 801;
        ticket.identity             = { 71, 72, 1, 73 };
        ticket.avatarCookie         = 91;
        ticket.attachmentCookies[0] = 771;
        ticket.rootFaces[0] = ticket.expectedFaces = 3;
        ticket.alphaMask                           = masked;
        ticket.indexedAttachment                   = true;
        ticket.nativeAttachmentRuns                = 3;
        ticket.preserveDepth                       = depth;
        ImpostorSimpleAttachmentMainRange owned;
        owned.drawCookie           = 101;
        owned.bufferCookie         = 201;
        owned.attachmentCookie     = 771;
        owned.first                = 7;
        owned.last                 = 17;
        owned.offset               = 5;
        owned.count                = 12;
        owned.faces                = 3;
        auto unrelated             = owned;
        unrelated.drawCookie       = 301;
        unrelated.bufferCookie     = 401;
        unrelated.attachmentCookie = 0;
        unrelated.faces            = 0;
        Capture capture;
        check(ticket.valid() && capture.arm(ticket, &owned, 1), "indexed source native3 arms exactly one complete physical main range");
        check(capture.observe(ticket, unrelated, true) == Route::Capture && capture.observe(ticket, owned, true) == Route::Exclude &&
                  capture.finish(ticket),
              "ordinary GL execution preserves unrelated capture and excludes the whole original indexed parent once");
        const auto stats = capture.stats();
        check(validImpostorSimpleAttachmentMainCompletion(ticket, stats) && stats.expected == 1 && stats.excluded == 1 &&
                  stats.excludedRootDraws[0] == 1 && stats.excludedFaces == 3 && stats.unrelated == 1 && stats.examined == 2,
              "main completion counts physical1/faces3 independently from native3");
        auto forged     = stats;
        forged.expected = forged.excluded = forged.excludedRootDraws[0] = 3;
        forged.examined                                                 = 4;
        check(!validImpostorSimpleAttachmentMainCompletion(ticket, forged), "three native runs cannot forge three physical omissions");
        Capture repeated;
        check(repeated.arm(ticket, &owned, 1) && repeated.observe(ticket, owned) == Route::Exclude &&
                  repeated.observe(ticket, owned) == Route::Reject && !repeated.finish(ticket),
              "repeating the original indexed physical draw fails closed");
        std::array<ImpostorSimpleAttachmentMainRange, 3> runs{ { owned, owned, owned } };
        for (unsigned at = 0; at < 3; ++at)
        {
            runs[at].drawCookie += at;
            runs[at].offset += at * 3;
            runs[at].count = 3;
            runs[at].faces = 1;
        }
        Capture invented;
        check(!invented.arm(ticket, runs.data(), runs.size()),
              "fabricated per-run physical observations cannot replace one original indexed range");
        Capture omitted;
        check(omitted.arm(ticket, &owned, 1) && omitted.observe(ticket, unrelated) == Route::Capture && !omitted.finish(ticket),
              "missing the original physical indexed draw cannot publish main completion");
        auto changed                 = ticket;
        changed.nativeAttachmentRuns = 2;
        Capture mismatch;
        check(changed.valid() && mismatch.arm(ticket, &owned, 1) && mismatch.observe(changed, owned) == Route::Reject,
              "changing native-run metadata cannot spend the same physical source ticket");
        changed=ticket; changed.preserveDepth=!depth;
        Capture modeMismatch;
        check(changed.valid() && modeMismatch.arm(ticket,&owned,1) && modeMismatch.observe(changed,owned)==Route::Reject,
              "planar and depth consumers cannot spend each other's indexed source ticket");
    }
}
} // namespace
int main()
{
    try
    {
        streamTests();
        materialIds();
        mainRouting();
        std::cout << "PASS: indexed attachment stream checks=" << checks << " devices=0 GLContexts=0\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
