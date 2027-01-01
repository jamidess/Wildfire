// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_skin_class_internal.h
 * @brief Tells an avatar's skin from its clothes by the texture a surface wears (pure rules).
 */

#pragma once

#include <cstdint>

namespace firedodo_d3d12_skin_class
{
// Light that scatters in skin, and the shine on top of it, must not appear on clothes. A rigged
// surface does not say what it is, but the viewer knows which texture it wears. The server bakes
// an avatar's skin, tattoos and painted clothes into one image per body region, and a mesh body
// shows those images (Bakes on Mesh). So a surface with a body bake is skin, and a surface with a
// creator's own texture is clothes, hair or jewellery. A PBR material has a texture of its own, so
// there the plain texture beneath it counts too: PBR skin on a mesh body is still skin.
//
// That holds only when the whole body is shown through bakes. A body with creator-made skins has no
// bakes at all, and a baked body under a head with a creator-made skin would get a seam at the
// neck. For those avatars every surface stays Guess: the shaders judge by colour, as they did
// before this rule existed.
enum class SkinClass : std::uint8_t
{
    Guess = 0u,   // not known: judge by colour
    Skin = 1u,    // a body bake: scatters light whatever its colour, and shines
    NotSkin = 2u, // a creator's texture, teeth, or the hair or skirt bake: does neither
    Eye = 3u,     // eyeball (BoM eyes bake, eye bones, or eye attach point): no skin effects, crisp cornea gloss
};

// One bit per LLAvatarAppearanceDefines::EBakedTextureIndex. llvoavatar.cpp checks the order.
inline constexpr std::uint32_t kHeadBake = 1u << 0u;
inline constexpr std::uint32_t kUpperBake = 1u << 1u;
inline constexpr std::uint32_t kLowerBake = 1u << 2u;
inline constexpr std::uint32_t kEyesBake = 1u << 3u;
inline constexpr std::uint32_t kLeftArmBake = 1u << 6u;
inline constexpr std::uint32_t kLeftLegBake = 1u << 7u;
inline constexpr std::uint32_t kAux1Bake = 1u << 8u;
inline constexpr std::uint32_t kAux2Bake = 1u << 9u;
inline constexpr std::uint32_t kAux3Bake = 1u << 10u;

inline constexpr std::uint32_t kBodyBakes = kHeadBake | kUpperBake | kLowerBake;
inline constexpr std::uint32_t kSkinBakes = kBodyBakes | kLeftArmBake | kLeftLegBake;
// A creator may put anything in an aux bake; eyes are handled explicitly as SkinClass::Eye.
inline constexpr std::uint32_t kUnsureBakes = kAux1Bake | kAux2Bake | kAux3Bake;

inline constexpr int kNoBake = -1;

// `wornBakes` has the bits of every bake that the avatar's attachments show.
constexpr bool isBodyBaked(std::uint32_t wornBakes) noexcept
{
    return (wornBakes & kBodyBakes) == kBodyBakes;
}

// What the texture alone says. `bakedIndex` is kNoBake for a creator's texture.
constexpr SkinClass classOfTexture(int bakedIndex) noexcept
{
    if (bakedIndex < 0 || bakedIndex > 31)
    {
        return SkinClass::NotSkin;
    }
    const std::uint32_t bit = 1u << static_cast<std::uint32_t>(bakedIndex);
    if ((bit & kSkinBakes) != 0u)
    {
        return SkinClass::Skin;
    }
    if ((bit & kEyesBake) != 0u)
    {
        return SkinClass::Eye;
    }
    return ((bit & kUnsureBakes) != 0u) ? SkinClass::Guess : SkinClass::NotSkin;
}

// What the shaders are told, once the wearer is known.
// Eyes and bone-identified non-skin organs (teeth) keep their identity even on non-BoM avatars.
constexpr SkinClass classOnAvatar(
    SkinClass ofTexture,
    bool bodyIsBaked,
    bool isKnownNonSkinOrgan = false) noexcept
{
    if (ofTexture == SkinClass::Eye)
    {
        return SkinClass::Eye;
    }
    if (isKnownNonSkinOrgan)
    {
        return SkinClass::NotSkin;
    }
    return bodyIsBaked ? ofTexture : SkinClass::Guess;
}

// The class travels to the shaders in metaPacked.x of the draw packet, in the low two of the five
// terrain-region bits. A rigged draw (or unrigged eye attachment) has no terrain region.
inline constexpr std::uint32_t kPacketShift = 3u;

constexpr std::uint32_t packetBits(SkinClass skinClass) noexcept
{
    return static_cast<std::uint32_t>(skinClass) << kPacketShift;
}

// Bit 5 of metaPacked.x (free on Eye draws, which never carry HairClass or FurShell):
// set when the avatar already wears a creator-made glossy transparent cornea overlay.
inline constexpr std::uint32_t kEyeHasCorneaBit = 1u << 5u;

constexpr std::uint32_t eyePacketBits(bool hasExternalCornea) noexcept
{
    return packetBits(SkinClass::Eye) | (hasExternalCornea ? kEyeHasCorneaBit : 0u);
}

// True when a translucent eye surface carries authored gloss/reflectivity (creator-made cornea layer)
// rather than a matte shadow overlay.
constexpr bool isEyeCorneaOverlayMaterial(
    bool isAlphaBlend,
    bool isPbr,
    bool isFullbright,
    float pbrRoughness,
    float pbrMetallic,
    float legacyGloss,
    float legacyEnvIntensity) noexcept
{
    if (!isAlphaBlend || isFullbright)
    {
        return false;
    }
    if (isPbr)
    {
        return (pbrMetallic < 0.25f) && (pbrRoughness <= 0.30f);
    }
    return (legacyGloss > 0.15f) || (legacyEnvIntensity > 0.05f);
}
}
