// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gbuffer_reference.h"
#include "firedodo_preflight_fixture.h"
#include <cstdlib>
#include <iostream>
#include <vector>

static void require(bool condition, const char* message)
{
    if (!condition) { std::cerr << message << '\n'; std::exit(1); }
}

int main()
{
    using namespace firedodo_gbuffer;
    require(packMaterialFlags(0, false) == 0, "opaque non-fullbright material flags");
    require(packMaterialFlags(1, false) == 1, "alpha mode must retain its low bits");
    require(packMaterialFlags(0, true) == 128, "fullbright must use the high material flag bit");
    require(packMaterialFlags(1, true) == 129, "fullbright and alpha mode must coexist");
    require(packMaterialFlags(0xff, false) == 3, "alpha mode must remain inside its two-bit field");
    require(quantizeMaterialGlow(0.25f) == 8, "quarter glow quantization");
    require(packMaterialFlags(2, true, 8) == 162, "alpha mode, glow and fullbright must coexist");
    require(legacyShinyResponse(0) == 0.f && legacyShinyResponse(1) == 0.25f &&
            legacyShinyResponse(2) == 0.5f && legacyShinyResponse(3) == 0.75f,
            "legacy shininess must use Firestorm's four discrete responses");
    require(packCoverageAndBump(128, 1) == 32769u,
            "alpha cutoff and legacy bump code must share one exact root constant");
    require(legacyBumpMaterialAlpha(0) == 1.f / 32.f && legacyBumpMaterialAlpha(1) == 2.f / 32.f &&
            legacyBumpMaterialAlpha(31) == 1.f,
            "material alpha must preserve clear zero while encoding every legacy bump code");
    require(legacyBumpPolarity(1) == 1.f && legacyBumpPolarity(2) == -1.f &&
            legacyBumpPolarity(0) == 0.f && legacyBumpPolarity(31) == 0.f,
            "brightness and darkness bump modes must use opposite height polarity");
    const unsigned char hybridAlbedo[] = { 128, 64, 32, 255 };
    const unsigned char hybridNormal[] = { 128, 128, 255, 255 };
    const unsigned char shadedMaterial[] = { 0, 0, packMaterialFlags(2, false), 255 };
    const unsigned char fullbrightMaterial[] = { 0, 0, packMaterialFlags(2, true), 255 };
    const unsigned char glowMaterial[] = { 0, 0, packMaterialFlags(2, false, materialGlowMax), 255 };
    const auto shadedHybrid = resolveHybrid(hybridAlbedo, hybridNormal, shadedMaterial, 0.f, 0.f, 0.5f, 0.5f, 0.5f);
    const auto fullbrightHybrid = resolveHybrid(hybridAlbedo, hybridNormal, fullbrightMaterial, 0.f, 0.f, 0.5f, 0.5f, 0.5f);
    const auto glowHybrid = resolveHybrid(hybridAlbedo, hybridNormal, glowMaterial, 0.f, 0.f, 0.5f, 0.5f, 0.5f);
    require(fullbrightHybrid[0] == 128 && fullbrightHybrid[1] == 64 && fullbrightHybrid[2] == 32 && fullbrightHybrid[3] == 255,
            "fullbright hybrid must bypass diffuse lighting");
    require(shadedHybrid[0] < fullbrightHybrid[0] && shadedHybrid[3] == 255,
            "non-fullbright hybrid must retain diffuse lighting");
    require(glowHybrid[0] > shadedHybrid[0] && glowHybrid[1] > shadedHybrid[1] && glowHybrid[3] == 255,
            "legacy glow must add sampled albedo energy to the hybrid resolve");
    unsigned char clearAlbedo[] = { 128, 64, 32, 0 };
    require(resolveHybrid(clearAlbedo, hybridNormal, fullbrightMaterial, 0.f, 0.f, 1.f, 1.f, 1.f)[3] == 0,
            "clear hybrid coverage must remain transparent");
    unsigned char blendedAlbedo[] = { 64, 32, 16, 64 };
    const auto blendedHybrid = resolveHybrid(blendedAlbedo, hybridNormal, fullbrightMaterial,
                                              0.f, 0.f, 0.5f, 0.5f, 0.5f);
    require(blendedHybrid[0] == 255 && blendedHybrid[1] == 128 && blendedHybrid[2] == 64 && blendedHybrid[3] == 64,
            "alpha-blend hybrid pixels must be unpremultiplied while preserving coverage");
    Reference forward = {}, reverse = {};
    auto layer = [](Reference& r, float z, int group) {
        triangle(r, {8, 8, z}, {56, 8, z}, {32, 56, z}, group);
    };
    layer(forward, 0.7f, 0); layer(forward, 0.2f, 1);
    layer(reverse, 0.2f, 1); layer(reverse, 0.7f, 0);
    const int center = 24 * size + 32;
    require(forward[center].group == 1 && reverse[center].group == 1, "near material must win regardless of draw order");
    require(forward[center].overlap && forward[center].interior && !forward[center].ambiguous, "overlap must be testable");
    require(std::abs(forward[center].depth - 0.2f) < 0.00001f, "nearest depth");
    require(forward[0].group == -1, "background must remain empty");
    layer(forward, 0.2f, 2);
    require(forward[center].ambiguous, "coincident materials must be excluded");
    layer(forward, 0.1f, 3);
    require(forward[center].group == 3 && !forward[center].ambiguous, "a nearer surface resolves an occluded depth tie");
    Reference nearTie = {}, separated = {};
    layer(nearTie, 0.2f, 0); layer(nearTie, 0.2f + depthTolerance * 0.8f, 1);
    require(nearTie[center].ambiguous, "owners within GPU depth tolerance must be excluded");
    layer(separated, 0.2f, 0); layer(separated, 0.2f + depthTolerance * 1.2f, 1);
    require(separated[center].group == 0 && !separated[center].ambiguous, "separated depth owners must remain testable");
    Reference sloped = {};
    triangle(sloped, {8,8,0.2f}, {56,8,0.68f}, {32,56,0.44f}, 0);
    require(std::abs(sloped[center].depth - 0.445f) < 0.00001f, "depth must interpolate at pixel centers");
    Reference winding = {};
    triangle(winding, {32,56,0.2f}, {56,8,0.2f}, {8,8,0.2f}, 1);
    require(winding[center].group == 1, "both windings accepted with culling disabled");
    const unsigned char maskPixels[] = { 255, 255, 255, 0, 255, 255, 255, 255 };
    AlphaMask mask = {};
    mask.rgba = maskPixels; mask.width = 2; mask.height = 1; mask.cutoff = 0.5f;
    Reference maskedOut = {}, maskedIn = {};
    triangleMasked(maskedOut, {8,8,0.2f}, {56,8,0.2f}, {32,56,0.2f}, 4,
                   {0.25f,0.5f}, {0.25f,0.5f}, {0.25f,0.5f}, mask);
    triangleMasked(maskedIn, {8,8,0.2f}, {56,8,0.2f}, {32,56,0.2f}, 4,
                   {0.75f,0.5f}, {0.75f,0.5f}, {0.75f,0.5f}, mask);
    require(maskedOut[center].group == -1, "alpha mask must discard below cutoff");
    require(maskedIn[center].group == 4, "alpha mask must retain above cutoff");
    mask.tintAlpha = 0.4f;
    require(!alphaMaskCovered(mask, {0.75f,0.5f}), "texture-entry alpha must participate in mask coverage");
    mask.tintAlpha = 1.f;
    mask.offsetU = 0.5f;
    require(alphaMaskCovered(mask, {0.25f,0.5f}), "alpha mask UV transform must affect coverage");
    struct Vertex { float position[3]; };
    std::vector<Vertex> box;
    for (int x : {-1,1}) for (int y : {-1,1}) for (int z : {-1,1})
        box.push_back({{static_cast<float>(x),static_cast<float>(y),static_cast<float>(z)}});
    const Matrix m = projection(box);
    float nearest = 1.f, farthest = 0.f;
    for (const auto& v : box)
    {
        const Point p = project(v.position, m);
        require(p.x >= 7.9f && p.x <= 56.1f && p.y >= 7.9f && p.y <= 56.1f, "common projection bounds");
        nearest = std::min(nearest, p.z); farthest = std::max(farthest, p.z);
    }
    require(std::abs(nearest-0.1f)<0.00001f && std::abs(farthest-0.9f)<0.00001f, "nonconstant D3D depth range");
    const auto raw = firedodo_preflight_test::cubes(false);
    const auto common = firedodo_preflight_test::cubes(true);
    const auto rawReference = firedodo_preflight_test::reference(raw, projection(raw));
    const auto commonReference = firedodo_preflight_test::reference(common, projection(common));
    size_t rawPixels = 0, commonPixels[2] = {};
    for (const auto& sample : rawReference) if (sample.group >= 0) ++rawPixels;
    for (const auto& sample : commonReference) if (sample.group >= 0) ++commonPixels[sample.group];
    require(rawPixels == 0, "negative control: mixed raw VBO bases must reproduce empty preflight");
    require(commonPixels[0] > 100 && commonPixels[1] > 100,
            "common-space preflight must restore both neighboring cubes");
    const auto materialProjection = projection(common.begin(), common.begin() + 36);
    const auto materialPrevious = staticPreviousProjection(materialProjection);
    for (size_t i = 0; i < 36; ++i)
    {
        const auto& v = common[i];
        const auto p = project(v.position, materialProjection);
        float previous[3] = {};
        for (int column = 0; column < 3; ++column)
        {
            previous[column] = materialPrevious[column * 4 + 3];
            for (int axis = 0; axis < 3; ++axis)
                previous[column] += v.position[axis] * materialPrevious[column * 4 + axis];
        }
        require(std::abs((previous[0] / previous[2] + 1.f) * 32.f - p.x) < 0.0001f &&
                std::abs((1.f - previous[1] / previous[2]) * 32.f - p.y) < 0.0001f,
                "each fitted material tile must have zero static motion");
    }
    const float agentPosition[] = {129,127,4097};
    const float origin[] = {128,128,4096};
    const float identity[] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    float rebased[3] = {};
    preflightPosition(agentPosition, identity, origin, rebased);
    require(rebased[0] == 1.f && rebased[1] == -1.f && rebased[2] == 1.f,
            "null GL model matrix must use identity, not a second object transform");
    std::cout << "Mixed-space preflight: raw=" << rawPixels << ", common="
              << commonPixels[0] << "/" << commonPixels[1] << " pixels\n";
    std::cout << "G-buffer reference tests passed\n";
}
