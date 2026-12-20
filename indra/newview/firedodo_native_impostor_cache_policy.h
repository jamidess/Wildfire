// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor.h"
#include "firedodo_native_impostor_raster.h"
#include <cstddef>
#include <cstdint>
#include <limits>

namespace firedodo_native
{
inline bool validImpostorCacheId(Id value)
{
    return value && value!=(std::numeric_limits<Id>::max)();
}

// Registry-issued revisions of all inputs that can change an atlas. These are
// exact tokens, never hashes of a UUID, a pointer, a GL name or image pixels.
// The viewer registry retains the full UUID and incarnation behind avatar Id.
struct ImpostorCacheReuseStamp
{
    Id content=0,view=0,lighting=0;
    bool valid() const {
        return validImpostorCacheId(content) && validImpostorCacheId(view) && validImpostorCacheId(lighting);
    }
    friend bool operator==(const ImpostorCacheReuseStamp& a,const ImpostorCacheReuseStamp& b) {
        return a.content==b.content && a.view==b.view && a.lighting==b.lighting;
    }
    friend bool operator!=(const ImpostorCacheReuseStamp& a,const ImpostorCacheReuseStamp& b) { return !(a==b); }
};
using ImpostorCacheStamp=ImpostorCacheReuseStamp;

struct ImpostorCacheBudget
{
    std::size_t maxEntries=32,maxPending=4,maxLineages=256,maxPendingShadowProducers=1;
    // Logical canonical-plane, optional geometry and retained private orientation
    // plane bytes, plus source reservations.
    // They bound only this cache's references, not external copied leases,
    // GPU uploads/textures, allocator capacity, committed alignment or driver
    // memory. This is deliberately not an assertion of total VRAM use.
    std::uint64_t maxAtlasBytes=32ull*1024*1024;
    std::uint64_t maxPendingSourceBytes=64ull*1024*1024;
    std::uint64_t maxOwnedSourceBytes=256ull*1024*1024;
    // A source shadow bank is frozen once and shared by the two actual eye
    // passes. Reserve twice its logical payload for that lease plus the
    // renderer's independently copied draw/palette metadata. This separate
    // transient quota cannot consume or enlarge the ordinary avatar quota.
    std::uint64_t maxPendingShadowSourceBytes=384ull*1024*1024;
    // Logical packed completed-probe arrays retained by pending atlases. This
    // separate pressure credit does not describe total physical GPU memory.
    std::uint64_t maxPendingProbeBytes=128ull*1024*1024;
    bool valid() const {
        return maxEntries && maxEntries<=4096 && maxPending && maxPending<=maxEntries &&
            maxLineages>=maxEntries && maxLineages<=65536 &&
            maxAtlasBytes && maxPendingSourceBytes && maxOwnedSourceBytes>=maxPendingSourceBytes &&
            maxPendingShadowProducers && maxPendingShadowProducers<=maxPending && maxPendingShadowProducers<=1 &&
            maxPendingShadowSourceBytes && maxPendingShadowSourceBytes<=384ull*1024*1024 &&
            maxPendingProbeBytes && maxPendingProbeBytes<=128ull*1024*1024;
    }
};

// One avatar's backend lifetime. Resource incarnations and content generations
// advance independently; generation never resets when a resource is replaced.
// Eviction must retain this policy and all resource-owner tombstones.
class ImpostorCacheLineage
{
    Id mAvatar=0,mResource=0,mBackend=0,mGeneration=0,mDirtySerial=0;
    ImpostorCacheReuseStamp mDesired;
public:
    bool initialize(Id avatar,Id resource,Id backend,const ImpostorCacheReuseStamp& desired) {
        if(mAvatar || !validImpostorCacheId(avatar) || !validImpostorCacheId(resource) ||
           !validImpostorCacheId(backend) || !desired.valid()) return false;
        mAvatar=avatar; mResource=resource; mBackend=backend; mDirtySerial=1; mDesired=desired; return true;
    }
    bool canInvalidate(Id resource,const ImpostorCacheReuseStamp& desired) const {
        return mAvatar && validImpostorCacheId(resource) && resource>=mResource && desired.valid() &&
            mDirtySerial<(std::numeric_limits<Id>::max)()-1;
    }
    bool invalidate(Id resource,const ImpostorCacheReuseStamp& desired) {
        if(!canInvalidate(resource,desired)) return false;
        mResource=resource; mDesired=desired; ++mDirtySerial; return true;
    }
    bool accepts(const ImpostorIdentity& identity,const ImpostorCacheReuseStamp& desired) const {
        return identity.valid() && identity.avatar==mAvatar && identity.backend==mBackend &&
            identity.resource==mResource && identity.generation>mGeneration && desired==mDesired;
    }
    bool acceptSubmitted(const ImpostorIdentity& identity,const ImpostorCacheReuseStamp& desired) {
        if(!accepts(identity,desired)) return false;
        mGeneration=identity.generation; return true;
    }
    bool publishable(const ImpostorIdentity& identity,const ImpostorCacheReuseStamp& desired,Id serial) const {
        return identity.valid() && identity.avatar==mAvatar && identity.backend==mBackend &&
            identity.resource==mResource && identity.generation==mGeneration && desired==mDesired && serial==mDirtySerial;
    }
    Id avatar() const { return mAvatar; }
    Id resource() const { return mResource; }
    Id backend() const { return mBackend; }
    Id generation() const { return mGeneration; }
    Id dirtySerial() const { return mDirtySerial; }
    const ImpostorCacheReuseStamp& desired() const { return mDesired; }
};

namespace impostor_cache_detail
{
struct SourceByteCounter
{
    std::uint64_t value=0;
    bool add(std::uint64_t count,std::uint64_t stride=1) {
        const auto limit=(std::numeric_limits<std::uint64_t>::max)();
        if(stride && count>limit/stride) return false;
        const auto bytes=count*stride;
        if(bytes>limit-value) return false;
        value+=bytes; return true;
    }
    bool texture(const SkyTextureSnapshot& source) {
        if(!add(source.mips.size(),sizeof(SkyTextureMip))) return false;
        for(const auto& mip:source.mips) if(!add(mip.bytes.size())) return false;
        return true;
    }
    bool probe(const WaterProbeSnapshot& source) {
        if(!add(source.mips().size(),sizeof(WaterProbeMip))) return false;
        for(const auto& mip:source.mips()) if(!add(mip.rgba.size(),sizeof(float))) return false;
        return true;
    }
    bool shadow(const DirectionalShadowSnapshot& source) {
        if(!add(sizeof(source)) || !add(source.vertices().size(),sizeof(GrassVertex)) ||
           !add(source.indices().size(),sizeof(std::uint32_t)) ||
           !add(source.draws().size(),sizeof(DirectionalShadowCasterDraw)) ||
           !add(source.textures().size(),sizeof(DirectionalShadowMaskImage))) return false;
        for(const auto& draw:source.draws())
            if(!add(draw.matrices.skin.joints.size(),sizeof(std::array<float,12>))) return false;
        for(const auto& texture:source.textures()) {
            if(!add(texture.mips.size(),sizeof(SkyTextureMip))) return false;
            for(const auto& mip:texture.mips) if(!add(mip.bytes.size())) return false;
        }
        return true;
    }
    bool spatial(const AlphaProbeSnapshot& source) {
        if(!add(source.volume().influences().size(),sizeof(WaterProbeInfluence)) ||
           !add(source.irradiance().cubes().size(),sizeof(WaterProbeCubeElement))) return false;
        for(const auto& influence:source.volume().influences())
            if(!add(influence.neighbors.size(),sizeof(std::int32_t))) return false;
        for(const auto& cube:source.irradiance().cubes()) {
            if(!add(cube.mips.size(),sizeof(WaterProbeMip))) return false;
            for(const auto& mip:cube.mips) if(!add(mip.rgba.size(),sizeof(float))) return false;
        }
        return true;
    }
};
}

inline bool impostorCacheAtlasBytes(Extent extent,std::uint64_t& bytes,bool geometryMetadata=false,
    bool privateOrientation=false,bool pbrMaterial=false)
{
    bytes=0;
    if(!extent.width || !extent.height || extent.width>512 || extent.height>512) return false;
    // RGBA8 diffuse + RGBA8 specular + RGBA16 normal + D24S8 storage.
    // Optional source geometry: RGBA32F gradients/triangle ownership.
    // A mirrored producer keeps both its raw raster and normalized canonical
    // planes under the atlas lease, including after source-fence retirement.
    // PBR adds one owned RGBA16F emissive plane; metadata remains distinct.
    bytes=std::uint64_t(extent.width)*extent.height*((geometryMetadata?36:20)+(pbrMaterial?8:0))*(privateOrientation?2:1); return true;
}

// Source-aware admission uses the same complete source selector as the actual
// producers. Opaque missing/unsafe metadata preserves the original charge.
// An explicit mask requires admitted raster metadata and retains both raw and
// normalized target sets even when its avatar still uses viewport-snap mode1.
inline bool impostorCacheSourceAtlasBytes(const ImpostorGenerationSource& source,std::uint64_t& bytes)
{
    bytes=0;
    if(!source.valid()) return false;
    if(source.variant==ImpostorSourceVariant::Mesh || source.variant==ImpostorSourceVariant::Material)
        return impostorCacheAtlasBytes(source.sourceExtent(),bytes,true,true,source.preservesPbrMaterials());
    const auto selected=selectImpostorAvatarSourceRaster(source.avatar,source.view);
    if(source.simpleAttachmentAlphaMaskDrawMask && selected.mode==ImpostorAvatarRasterMode::Disabled) return false;
    return impostorCacheAtlasBytes({source.view.width,source.view.height},bytes,
        source.depthCamera.enabled && source.simpleAttachment.ready(),
        selected.mode==ImpostorAvatarRasterMode::DepthOnlyMirrored || source.simpleAttachmentAlphaMaskDrawMask!=0);
}

// Shared by the real cache admission/eviction paths and CPU boundary controls.
// Subtraction after the first guard avoids wrapping held plus requested charges.
inline bool fitsImpostorCacheBytes(std::uint64_t held,std::uint64_t requested,std::uint64_t limit)
{
    return held<=limit && requested<=limit-held;
}

// A conservative ordinary-avatar reservation: twice its logical deep payload
// covers the atlas's source plus the renderer's owned geometry/state copy.
// Source shadows have a separate bounded transient reservation below.
// Count unused optional fields too: create copies the entire source packet.
// Container spare capacity, temporary recording buffers and native uploads
// are outside this explicitly logical budget. Publication retains this charge
// while the cache retains the image; a copied consumer lease has its own owner.
inline bool impostorCacheSourceBytes(const ImpostorGenerationSource& source,std::uint64_t& bytes)
{
    bytes=0; impostor_cache_detail::SourceByteCounter count;
    std::uint64_t materialBytes=0;
    // Material owns its deferred banks and both fullbright/alpha post sweeps; that
    // count includes all per-sweep palettes, images and provenance tapes.
    if(!source.materialSource.dynamicBytes(materialBytes) || !count.add(materialBytes)) return false;
    const auto& mesh=source.meshSource;
    if(!count.add(mesh.geometry.vertices().size(),sizeof(GrassVertex)) ||
       !count.add(mesh.geometry.indices().size(),sizeof(std::uint32_t)) ||
       !count.add(mesh.geometry.draws().size(),sizeof(GrassDraw)) ||
       !count.add(mesh.geometry.textures().size(),sizeof(SkyTextureSnapshot)) ||
       !count.add(mesh.view.matrices.size(),sizeof(GrassDrawMatrices)) ||
       !count.add(mesh.draws.size(),sizeof(ImpostorMeshSourceDraw)) ||
       !count.add(mesh.nodes.size(),sizeof(ImpostorMeshSourceNode)) ||
       !count.add(mesh.physical.size(),sizeof(ImpostorMeshSourcePhysical)) ||
       !count.add(mesh.runSpans.size(),sizeof(ImpostorMeshSourceRunSpan)) ||
       !count.add(mesh.avatar.vertices().size(),sizeof(AvatarVertex)) ||
       !count.add(mesh.avatar.indices().size(),sizeof(std::uint32_t)) ||
       !count.add(mesh.avatar.draws().size(),sizeof(AvatarDraw)) ||
       !count.add(mesh.avatar.states().size(),sizeof(AvatarDrawState)) ||
       !count.add(mesh.avatar.textures().size(),sizeof(SkyTextureSnapshot)) ||
       !count.add(mesh.avatar.samplerTextureIndices().size(),sizeof(std::uint32_t)) ||
       !count.add(mesh.avatarView.matrices.size(),sizeof(AvatarDrawMatrices))) return false;
    for(const auto& texture:mesh.geometry.textures()) if(!count.texture(texture)) return false;
    for(const auto& texture:mesh.avatar.textures()) if(!count.texture(texture)) return false;
    for(const auto& pose:mesh.view.matrices)
        if(!count.add(pose.skin.joints.size(),sizeof(std::array<float,12>))) return false;
    const auto& avatar=source.avatar;
    if(!count.add(sizeof(source)) || !count.add(avatar.vertices().size(),sizeof(AvatarVertex)) ||
       !count.add(avatar.indices().size(),sizeof(std::uint32_t)) ||
       !count.add(avatar.draws().size(),sizeof(AvatarDraw)) ||
       !count.add(avatar.states().size(),sizeof(AvatarDrawState)) ||
       !count.add(avatar.samplerTextureIndices().size(),sizeof(std::uint32_t)) ||
       !count.add(avatar.textures().size(),sizeof(SkyTextureSnapshot)) ||
       !count.add(source.view.matrices.size(),sizeof(AvatarDrawMatrices))) return false;
    for(const auto& texture:avatar.textures()) if(!count.texture(texture)) return false;
    const auto& simple=source.simpleAttachment;
    if(!count.add(simple.vertices().size(),sizeof(GrassVertex)) ||
       !count.add(simple.indices().size(),sizeof(std::uint32_t)) ||
       !count.add(simple.draws().size(),sizeof(GrassDraw)) ||
       !count.add(simple.textures().size(),sizeof(SkyTextureSnapshot)) ||
       !count.add(source.simpleAttachmentStates.size(),sizeof(AvatarDrawState)) ||
       !count.add(source.simpleAttachmentView.matrices.size(),sizeof(GrassDrawMatrices))) return false;
    for(const auto& texture:simple.textures()) if(!count.texture(texture)) return false;
    for(const auto& pose:source.simpleAttachmentView.matrices)
        if(!count.add(pose.skin.joints.size(),sizeof(std::array<float,12>))) return false;
    std::uint64_t indexedBytes=0;
    if(!source.indexedAttachment.dynamicBytes(indexedBytes)||!count.add(indexedBytes)) return false;
    for(const auto& post:source.avatarPost) {
        const auto& geometry=post.avatar.geometry();
        if(!count.add(geometry.vertices().size(),sizeof(GrassVertex)) ||
           !count.add(geometry.indices().size(),sizeof(std::uint32_t)) ||
           !count.add(geometry.draws().size(),sizeof(GrassDraw)) ||
           !count.add(geometry.textures().size(),sizeof(SkyTextureSnapshot)) ||
           !count.add(post.avatar.states().size(),sizeof(AlphaBlendDrawState)) ||
           !count.add(post.view.matrices.size(),sizeof(GrassDrawMatrices))) return false;
        for(const auto& texture:geometry.textures()) if(!count.texture(texture)) return false;
        for(const auto& pose:post.view.matrices)
            if(!count.add(pose.skin.joints.size(),sizeof(std::array<float,12>))) return false;
        if(!count.add(post.nativeInputs.retainedCpuBytes()) ||
           !count.texture(post.pbr.brdf) || !count.texture(post.pbr.legacyLightFunc) ||
           !count.probe(post.pbr.radiance) || !count.probe(post.pbr.irradiance) || !count.spatial(post.spatial)) return false;
    }
    // Bank ownership is accounted separately; neither physical eye invocation
    // creates another bank. Keep malformed optional/mixed sources rejected.
    if(source.avatarPost[0].shadowCasters.get()!=source.avatarPost[1].shadowCasters.get() ||
       ((!source.hasAvatarPost) && (source.avatarPost[0].shadowCasters || source.avatarPost[1].shadowCasters))) return false;
    if(count.value>(std::numeric_limits<std::uint64_t>::max)()/2) return false;
    bytes=count.value*2; return true;
}

// The shared frozen bank remains a transient producer dependency until its
// authoritative atlas fence retires. Reserve 2B once: B for the immutable
// bank and a conservative B for copied renderer draw/palette metadata. GPU
// maps/uploads and allocator capacity are outside these logical CPU bounds.
inline bool impostorCacheShadowSourceBytes(const ImpostorGenerationSource& source,std::uint64_t& bytes)
{
    bytes=0;
    const auto& first=source.avatarPost[0]; const auto& second=source.avatarPost[1];
    if(first.shadowCasters.get()!=second.shadowCasters.get() ||
       first.shadowBankLease.empty()!=second.shadowBankLease.empty() ||
       (!source.hasAvatarPost && (first.shadowCasters || second.shadowCasters))) return false;
    for(const auto& post:source.avatarPost)
        if(!post.shadowBankLease.empty() && (!post.shadowBankLease.valid() ||
           post.shadowBankLease.snapshot()!=post.shadowCasters.get())) return false;
    if(!first.shadowCasters) return first.shadowBankLease.empty() && second.shadowBankLease.empty();
    std::uint64_t bankBytes=0;
    if(!impostorDirectionalShadowSourceBytes(*first.shadowCasters,bankBytes) ||
       bankBytes>192ull*1024*1024 || bankBytes>(std::numeric_limits<std::uint64_t>::max)()/2) return false;
    bytes=2*bankBytes; return true;
}
}
