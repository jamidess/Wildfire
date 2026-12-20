// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_avatar.h"
#include "firedodo_native_alpha_blend.h"
#include "firedodo_native_pbr_lighting.h"
#include "firedodo_native_impostor_modern_source.h"
#include "firedodo_native_alpha_probe.h"
#include "firedodo_native_directional_shadow.h"
#include "firedodo_native_impostor_contact.h"
#include "firedodo_native_impostor_depth.h"
#include "firedodo_impostor_indexed_attachment.h"
#include "firedodo_native_impostor_mesh_source.h"
#include "firedodo_native_impostor_material_source.h"
#include <limits>
#include <memory>
#include <tuple>

namespace firedodo_native
{
// An atlas belongs to one avatar, one resource lineage and one native backend
// epoch. Content generation is independent of the later main-view frame that
// samples it. No OpenGL framebuffer/texture handle is a field of this contract.
struct ImpostorIdentity
{
    Id avatar=0,resource=0,generation=0,backend=0;
    bool valid() const {
        const auto validId=[](Id value) { return value && value!=(std::numeric_limits<Id>::max)(); };
        return validId(avatar) && validId(resource) && validId(generation) && validId(backend);
    }
};
inline bool sameImpostorIdentity(const ImpostorIdentity& a,const ImpostorIdentity& b)
{
    return a.avatar==b.avatar && a.resource==b.resource && a.generation==b.generation && a.backend==b.backend;
}

// CPU-only publication gate for one cache lineage. Rejected/stale identities
// cannot replace its last admitted generation. This is a bounded foundation;
// the viewer's multi-avatar cache and update scheduling are not integrated.
class ImpostorGenerationSequence
{
    ImpostorIdentity mLast;
public:
    bool accepts(const ImpostorIdentity& next) const {
        return next.valid() && (!mLast.valid() ||
            (next.avatar==mLast.avatar && next.resource==mLast.resource && next.backend==mLast.backend &&
             next.generation>mLast.generation));
    }
    bool accept(const ImpostorIdentity& next) {
        if(!accepts(next)) return false;
        mLast=next; return true;
    }
    const ImpostorIdentity& last() const { return mLast; }
};

struct DirectionalShadowParameters;
template<unsigned MapCount,class ParameterPacket> class SharedShadowMapRenderer;
using DirectionalShadowRenderer=SharedShadowMapRenderer<4,DirectionalShadowParameters>;

// Source shadow maps are recreated from an immutable owned caster bank on the
// atlas command list. No external renderer or producer completion is admitted.
inline bool sameImpostorDirectionalShadowIdentity(const GrassIdentity& a,const GrassIdentity& b)
{
    return a.frame==b.frame && a.epoch==b.epoch && a.resource==b.resource && a.revision==b.revision;
}
inline bool impostorDirectionalShadowMapBytes(const DirectionalShadowSnapshot& bank,std::uint64_t& bytes)
{
    bytes=0;
    if(!bank.ready() || !bank.parameters().valid()) return false;
    for(const auto extent:bank.parameters().cascadeExtent) {
        if(extent.width>2048 || extent.height>2048) return false;
        bytes+=std::uint64_t((std::max)(extent.width,1u))*(std::max)(extent.height,1u)*sizeof(float);
    }
    return bytes<=64ull*1024*1024;
}
// Logical deep CPU caster payload, independent of the map resources and native
// uploads. The sealed lease admission bounds this payload before allocating its
// one immutable copy. Container capacity and driver memory are outside it.
inline bool impostorDirectionalShadowSourceBytes(const DirectionalShadowSnapshot& bank,std::uint64_t& bytes)
{
    bytes=0;
    if(!bank.ready() || !bank.parameters().valid()) return false;
    std::uint64_t total=0;
    const auto add=[&](std::uint64_t count,std::uint64_t stride=1) {
        const auto limit=(std::numeric_limits<std::uint64_t>::max)();
        if(stride && count>limit/stride) return false;
        const auto added=count*stride;
        if(added>limit-total) return false;
        total+=added; return true;
    };
    if(!add(sizeof(bank)) || !add(bank.vertices().size(),sizeof(GrassVertex)) ||
       !add(bank.indices().size(),sizeof(std::uint32_t)) ||
       !add(bank.draws().size(),sizeof(DirectionalShadowCasterDraw)) ||
       !add(bank.textures().size(),sizeof(DirectionalShadowMaskImage))) return false;
    for(const auto& draw:bank.draws())
        if(!add(draw.matrices.skin.joints.size(),sizeof(std::array<float,12>))) return false;
    for(const auto& texture:bank.textures()) {
        if(!add(texture.mips.size(),sizeof(SkyTextureMip))) return false;
        for(const auto& mip:texture.mips) if(!add(mip.bytes.size())) return false;
    }
    bytes=total; return true;
}

// A const shared_ptr supplied by a caller may still have a mutable alias. This
// lease instead constructs an actually const private state from one deep copy;
// no API accepts an external state or exposes a mutable snapshot. Observer,
// collector and atlas can retain the same sealed bank without copying it again.
class ImpostorDirectionalShadowBankLease
{
    struct State {
        const DirectionalShadowSnapshot snapshot;
        const std::uint64_t logicalBytes;
        State(const DirectionalShadowSnapshot& source,std::uint64_t bytes):
            snapshot(source),logicalBytes(bytes) {}
    };
    std::shared_ptr<const State> m;
public:
    static constexpr std::uint64_t maxSourceBytes=192ull*1024*1024;
    ImpostorDirectionalShadowBankLease()=default;
    static bool freeze(const DirectionalShadowSnapshot& source,ImpostorDirectionalShadowBankLease& output,
        std::uint64_t byteCap=maxSourceBytes) noexcept
    {
        // Keep the old output alive while reading source: callers may freeze
        // the snapshot currently owned by that same output lease.
        const auto fail=[&]() { output={}; return false; };
        std::uint64_t bytes=0,mapBytes=0;
        if(!byteCap || byteCap>maxSourceBytes || !impostorDirectionalShadowSourceBytes(source,bytes) ||
           !bytes || bytes>byteCap || !impostorDirectionalShadowMapBytes(source,mapBytes)) return fail();
        try {
            auto state=std::make_shared<const State>(source,bytes);
            std::uint64_t ownedBytes=0,ownedMapBytes=0;
            if(!impostorDirectionalShadowSourceBytes(state->snapshot,ownedBytes) || ownedBytes!=bytes ||
               !impostorDirectionalShadowMapBytes(state->snapshot,ownedMapBytes) || ownedMapBytes!=mapBytes)
                return fail();
            output.m=std::move(state); return true;
        }
        catch(...) { return fail(); }
    }
    bool valid() const { return bool(m); }
    bool empty() const { return !m; }
    const DirectionalShadowSnapshot* snapshot() const { return m?&m->snapshot:nullptr; }
    std::shared_ptr<const DirectionalShadowSnapshot> sharedSnapshot() const {
        return m?std::shared_ptr<const DirectionalShadowSnapshot>(m,&m->snapshot):
            std::shared_ptr<const DirectionalShadowSnapshot>{};
    }
    std::uint64_t logicalBytes() const { return m?m->logicalBytes:0; }
};

inline bool validImpostorDirectionalShadowInputs(Id frame,bool permutation,
    const std::shared_ptr<const DirectionalShadowSnapshot>& bank,
    const DirectionalShadowParameters& receiver,const std::array<float,2>& screen,
    const std::shared_ptr<const DirectionalShadowRenderer>& external={},
    const ImpostorDirectionalShadowBankLease& lease={})
{
    if(external || (!lease.empty() && (!lease.valid() || lease.snapshot()!=bank.get()))) return false;
    if(!permutation) return !bank && lease.empty();
    std::uint64_t bytes=0;
    if(!bank || !impostorDirectionalShadowMapBytes(*bank,bytes) || bank->identity().frame!=frame ||
       !receiver.valid() || !sameImpostorDirectionalShadowIdentity(bank->identity(),receiver.identity)) return false;
    for(unsigned map=0;map<4;++map) {
        const auto expected=bank->parameters().cascadeExtent[map],actual=receiver.cascadeExtent[map];
        if(expected.width!=actual.width || expected.height!=actual.height) return false;
    }
    for(float value:screen)
        if(!std::isfinite(value) || value<1 || value>16384 || value!=std::floor(value)) return false;
    return true;
}

// One actual postdeferred avatar-alpha invocation. During ordinary impostor
// generation this is renderRigid under the linked alpha program, including its
// observed scalar-zero eye stream and retained raw45 palette. The next physical
// invocation is captured separately; an outer alpha-depth flag is not a mask.
struct ImpostorAvatarAlphaPass
{
    AlphaBlendSnapshot avatar;
    GrassFrameView view;
    TerrainLightingParameters lighting;
    bool hasAtmosphere=false,hasPbr=false,hasSpatialProbes=false;
    AlphaBlendAtmosphereParameters atmosphere;
    TerrainPbrLightingSnapshot pbr;
    AlphaProbeSnapshot spatial;
    ImpostorModernSourceNativeInputs nativeInputs;
    bool directionalShadowPermutation=false;
    // Retained only for rejecting the old unsafe external dependency contract.
    std::shared_ptr<const DirectionalShadowRenderer> shadows;
    // Raw input remains supported through a defensive freeze at admission.
    std::shared_ptr<const DirectionalShadowSnapshot> shadowCasters;
    ImpostorDirectionalShadowBankLease shadowBankLease;
    DirectionalShadowParameters shadowParameters;
    // Actual linked screen_res can differ from this source atlas's extent.
    std::array<float,2> shadowScreenResolution{};
    ImpostorContactShadowParameters contact;
    static constexpr std::size_t maxDraws=64;
    bool valid(Id frame,Id epoch,Extent extent) const {
        const auto* nativeMetadata=nativeInputs.empty()?nullptr:&nativeInputs.metadata();
        if(!avatar.ready() || avatar.states().size()>maxDraws ||
           avatar.identity().frame!=frame || avatar.identity().epoch!=epoch ||
           !view.valid(avatar.states().size()) || view.width!=extent.width || view.height!=extent.height ||
           view.width>512 || view.height>512 || !lighting.valid() || lighting.preExposure!=1.f ||
           (lighting.classicMode==0.f && (!hasPbr || !pbr.hasEnvironment())) ||
           (hasAtmosphere && !atmosphere.valid()) || (hasPbr && !pbr.validFor(frame,nativeMetadata)) ||
           (!nativeInputs.empty() && (lighting.classicMode!=0.f || !hasPbr || hasSpatialProbes ||
               !nativeInputs.validFor(frame,pbr))) ||
           (hasSpatialProbes && (lighting.classicMode!=0.f || !hasPbr || !pbr.probesEnabled ||
               !spatial.validFor(frame) || spatial.environmentTransform()!=pbr.environmentTransform)) ||
           !contact.valid(extent) || (contact.enabled && (!directionalShadowPermutation || !shadowParameters.enabled)) ||
           !validImpostorDirectionalShadowInputs(frame,directionalShadowPermutation,shadowCasters,
               shadowParameters,shadowScreenResolution,shadows,shadowBankLease)) return false;
        const auto& geometry=avatar.geometry();
        for(std::size_t at=0;at<avatar.states().size();++at) {
            const auto& state=avatar.states()[at]; const auto& draw=geometry.draws()[at];
            if(!state.valid() || !state.avatarSkin.enabled || state.fullbright || state.particle ||
               state.useLitParticles || draw.skinned || !view.matrices[at].skin.joints.empty()) return false;
            AvatarDrawMatrices pose; pose.body=true; pose.palette=state.avatarSkin.palette;
            pose.modelViewProjection=view.matrices[at].modelViewProjection;
            for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex) {
                const auto& input=geometry.vertices()[vertex]; AvatarVertex value;
                value.position=input.position; value.normal=input.normal; value.uv=input.uv; value.weight=input.weights[0];
                if(!validAvatarTransformedVertex(value,pose)) return false;
                for(unsigned row=0;row<2;++row) {
                    const auto off=row*4; const auto& uv=draw.textureMatrix;
                    if(!std::isfinite(uv[off]*input.uv[0]+uv[off+1]*input.uv[1]+uv[off+3])) return false;
                }
            }
        }
        return true;
    }
};

// A procedural class2 provider is one immutable owned source generation, not
// permission to combine different sky uploads or linked lighting between the
// two physical eye passes. Historical None/class3 packets keep their existing
// comparison contract. Unused class2 samplers need not exist in linked GLSL;
// these comparisons establish ownership of the typed packet, not sampler use.
template<class First,class Second>
inline bool sameImpostorClass2PostInputs(const First& first,const Second& second)
{
    const bool firstClass2=first.hasPbr && first.pbr.class2CpuSky;
    const bool secondClass2=second.hasPbr && second.pbr.class2CpuSky;
    if(!firstClass2 && !secondClass2) return true;
    if(!firstClass2 || !secondClass2 || !first.pbr.hasClass2CpuSky() || !second.pbr.hasClass2CpuSky()) return false;
    const auto& a=first.pbr; const auto& b=second.pbr;
    const auto& ac=a.radiance; const auto& bc=b.radiance;
    const auto sameTexture=[](const SkyTextureSnapshot& x,const SkyTextureSnapshot& y) {
        return x.resource==y.resource && x.revision==y.revision &&
            skyTextureContentRevision(x)==skyTextureContentRevision(y);
    };
    if(a.frame!=b.frame || a.environmentTransform!=b.environmentTransform ||
       a.reflectionProbeAmbiance!=b.reflectionProbeAmbiance || a.specularOcclusion!=b.specularOcclusion ||
       ac.frame()!=bc.frame() || ac.resource()!=bc.resource() || ac.revision()!=bc.revision() ||
       ac.mips()[0].rgba!=bc.mips()[0].rgba || !sameTexture(a.brdf,b.brdf) || !sameTexture(a.legacyLightFunc,b.legacyLightFunc) ||
       first.hasAtmosphere!=second.hasAtmosphere) return false;
    const auto lighting=[](const auto& value) {
        const auto& l=value.lighting;
        return std::tie(l.lightDirection,l.sunlight,l.ambient,l.lightNorm,l.blueDensity,l.preExposure,l.classicMode,l.skyAmbientScale,
            l.skySunlightScale,l.cloudShadow,l.hazeDensity,l.densityMultiplier,l.maxY,l.ssaoIrradianceScale,l.ssaoIrradianceMax,
            l.ssaoEffectValue,l.ssaoEffectSaturation);
    };
    const auto atmosphere=[](const auto& value) {
        const auto& p=value.atmosphere;
        return std::tie(p.blueHorizon,p.hazeHorizon,p.distanceMultiplier,p.glow,p.sunMoonGlowFactor,
            p.skyHdrScale,p.waterFogColor,p.waterFogDensity,p.waterFogKS);
    };
    return lighting(first)==lighting(second) && (!first.hasAtmosphere || atmosphere(first)==atmosphere(second));
}

// A caller must census all executed source draws, including rejected families.
// A nonempty supported subset is never sufficient to publish a whole avatar.
struct ImpostorGenerationCensus
{
    bool complete=false;
    // Muted, too-complex and RLV silhouettes overwrite atlas RGB in the
    // source's final mask pass. That override is outside this generation
    // prerequisite and must not publish a partially reproduced avatar.
    bool silhouette=false;
    std::size_t opaqueBodyDraws=0,rigidEyeDraws=0,transparentBodyDraws=0;
    std::size_t postDeferredEyeDraws=0,postDeferredRepeatEyeDraws=0;
    // Other transparent families, including attachment postdeferred alpha,
    // are outside both deferred avatarF and the separately owned eye passes.
    std::size_t unsupportedDraws=0,transparentDraws=0,attachmentDraws=0;
    // Explicitly approved static SIMPLE/MASK roots may own several source
    // draws. The older attachmentDraws counter still means unrepresented work.
    std::size_t simpleAttachmentDraws=0;
    // MASK is an explicit subset of that combined physical draw census.
    std::size_t alphaMaskAttachmentDraws=0;
    // Subsets of the owned SIMPLE source, never additional physical draws.
    // The collector derives these from frozen root admission and owned ranges.
    std::size_t simpleAttachmentMeshRoots=0,simpleAttachmentMeshDraws=0;
    std::size_t simpleAttachmentMeshVertices=0,simpleAttachmentMeshIndices=0;
    bool valid() const {
        return complete && !silhouette && opaqueBodyDraws && !unsupportedDraws && !transparentDraws && !attachmentDraws &&
            alphaMaskAttachmentDraws<=simpleAttachmentDraws;
    }
};

inline bool validImpostorSimpleAttachmentState(const AvatarDrawState& state)
{
    if(!state.valid() || state.scope!=AvatarDrawScope::ImpostorGeneration ||
       !state.depthTest || !state.depthWrite || state.depthFunction!=0x0203 ||
       state.blendEnabled || state.transparentBody ||
       state.textureSwizzle!=std::array<std::uint32_t,4>{{6403,6404,6405,6406}}) return false;
    for(unsigned plane=0;plane<3;++plane) if(state.colorWriteMasks[plane]!=15) return false;
    return true;
}

// Physical SIMPLE draws precede physical MASK draws. Family membership is
// authored source metadata; neither cutoff nor sampled alpha classifies it.
inline bool validImpostorSimpleAttachmentAlphaMaskDrawMask(std::uint32_t mask,std::size_t drawCount)
{
    if(drawCount>8 || (mask&~((std::uint32_t(1)<<drawCount)-1))) return false;
    bool maskSeen=false;
    for(std::size_t at=0;at<drawCount;++at) {
        const bool alphaMask=(mask&(std::uint32_t(1)<<at))!=0;
        if(maskSeen && !alphaMask) return false;
        maskSeen|=alphaMask;
    }
    return true;
}

inline bool validImpostorSimpleAttachment(const GrassSnapshot& geometry,const GrassFrameView& view,
    const std::vector<AvatarDrawState>& states,Id frame,Id epoch,Extent extent,std::uint32_t alphaMaskDrawMask=0)
{
    constexpr std::size_t maxDraws=8,maxTextures=8;
    if(!validImpostorSimpleAttachmentAlphaMaskDrawMask(alphaMaskDrawMask,geometry.draws().size())) return false;
    if(!geometry.ready()) return geometry.draws().empty() && geometry.vertices().empty() &&
        geometry.indices().empty() && geometry.textures().empty() && states.empty() &&
        !view.width && !view.height && view.matrices.empty() &&
        std::all_of(view.clear.begin(),view.clear.end(),[](float value) { return value==0.f; });
    if(geometry.identity().frame!=frame || geometry.identity().epoch!=epoch ||
       geometry.draws().size()>maxDraws || geometry.textures().size()>maxTextures ||
       states.size()!=geometry.draws().size() || !view.valid(geometry.draws().size()) ||
       view.width!=extent.width || view.height!=extent.height || extent.width>512 || extent.height>512)
        return false;
    for(float value:view.clear) if(value!=0.f) return false;
    for(std::size_t at=0;at<geometry.draws().size();++at) {
        const auto& draw=geometry.draws()[at]; const auto& pose=view.matrices[at]; const auto& state=states[at];
        if(draw.skinned || !pose.skin.joints.empty() || !validImpostorSimpleAttachmentState(state)) return false;
        if((alphaMaskDrawMask&(std::uint32_t(1)<<at)) &&
           (!std::isfinite(draw.alphaCutoff) || draw.alphaCutoff<0.f || draw.alphaCutoff>1.f ||
            !std::isfinite(state.minimumAlpha) || state.minimumAlpha<0.f || state.minimumAlpha>1.f ||
            state.minimumAlpha!=draw.alphaCutoff)) return false;
        for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex) {
            const auto& input=geometry.vertices()[vertex]; std::array<float,3> normal{};
            for(unsigned row=0;row<3;++row) for(unsigned lane=0;lane<3;++lane)
                normal[row]+=pose.normalTransform[row*4+lane]*input.normal[lane];
            if(!normalizeAvatarVector(normal)) return false;
            for(unsigned row=0;row<4;++row) {
                float clip=pose.modelViewProjection[row*4+3];
                for(unsigned lane=0;lane<3;++lane) clip+=pose.modelViewProjection[row*4+lane]*input.position[lane];
                if(!std::isfinite(clip)) return false;
            }
            for(unsigned row=0;row<2;++row) {
                const auto off=row*4;
                if(!std::isfinite(draw.textureMatrix[off]*input.uv[0]+
                    draw.textureMatrix[off+1]*input.uv[1]+draw.textureMatrix[off+3])) return false;
            }
        }
    }
    return true;
}

// Deep-owned deferred body/rigid source generation and actual impostor pose.
// AvatarSnapshot owns selected indexed geometry and authored material images;
// AvatarFrameView owns all effective projection/raw45/cloth/texture matrices.
// Ordinary main-view matrices must not be substituted for this offscreen pose.
enum class ImpostorSourceVariant { Legacy,Mesh,Material };
struct ImpostorGenerationSource
{
    static constexpr std::size_t maxSimpleAttachmentDraws=8,maxSimpleAttachmentTextures=8;
    ImpostorIdentity identity;
    ImpostorSourceVariant variant=ImpostorSourceVariant::Legacy;
    ImpostorMeshSourcePacket meshSource;
    ImpostorMaterialSourcePacket materialSource;
    AvatarSnapshot avatar;
    AvatarFrameView view;
    // Owned source geometry/matrices, drawn before the avatar body into the
    // same canonical three material planes and the same D24 depth allocation.
    GrassSnapshot simpleAttachment;
    GrassFrameView simpleAttachmentView;
    std::vector<AvatarDrawState> simpleAttachmentStates;
    // Bit n identifies an owned mesh draw at physical SIMPLE snapshot index n.
    std::uint32_t simpleAttachmentMeshDrawMask=0;
    // Explicit MASK family is a suffix of the combined SIMPLE/MASK packet.
    // Zero retains the original OpaqueSimple contract, regardless of cutoff.
    std::uint32_t simpleAttachmentAlphaMaskDrawMask=0;
    // Neutral for all legacy one-physical-to-one-native sources. The explicit
    // indexed transaction owns one physical mesh draw and several native runs.
    ImpostorIndexedAttachmentBatch indexedAttachment;
    std::size_t simpleAttachmentNativeRunCount() const { return simpleAttachment.draws().size(); }
    std::size_t alphaMaskAttachmentNativeRunCount() const {
        std::size_t count=0;
        for(std::size_t at=0;at<simpleAttachment.draws().size()&&at<8;++at)
            count+=(simpleAttachmentAlphaMaskDrawMask&(1u<<static_cast<unsigned>(at)))!=0;
        return count;
    }
    ImpostorDepthCamera depthCamera;
    ImpostorGenerationCensus census;
    bool hasAvatarPost=false;
    std::array<ImpostorAvatarAlphaPass,2> avatarPost;
    unsigned materialPlaneCount() const { return variant==ImpostorSourceVariant::Material?4u:3u; }
    bool preservesPbrMaterials() const { return variant==ImpostorSourceVariant::Material; }
    Id sourceFrame() const { return variant==ImpostorSourceVariant::Material?materialSource.frame():variant==ImpostorSourceVariant::Mesh?meshSource.frame():avatar.identity().frame; }
    Id sourceEpoch() const {
        if(variant==ImpostorSourceVariant::Mesh)return meshSource.geometry.identity().epoch;
        if(variant!=ImpostorSourceVariant::Material)return avatar.identity().epoch;
        const auto& source=materialSource;
        return source.simple.geometry.ready()?source.simple.geometry.identity().epoch:
            source.legacy.ready()?source.legacy.identity().epoch:
            source.opaque.ready()?source.opaque.identity().epoch:
            source.mask.ready()?source.mask.identity().epoch:
            source.fullbrightPost[0].snapshot.ready()?source.fullbrightPost[0].snapshot.identity().epoch:
            source.alphaPost[0].epoch();
    }
    const ImpostorDepthCamera& sourceDepthCamera() const { return variant==ImpostorSourceVariant::Material?materialSource.depthCamera:variant==ImpostorSourceVariant::Mesh?meshSource.depthCamera:depthCamera; }
    bool sourceGeometryMetadata() const { return variant==ImpostorSourceVariant::Material || variant==ImpostorSourceVariant::Mesh || (depthCamera.enabled && simpleAttachment.ready()); }
    Extent sourceExtent() const { return variant==ImpostorSourceVariant::Material?materialSource.extent():variant==ImpostorSourceVariant::Mesh?meshSource.extent():Extent{view.width,view.height}; }
    const AvatarSnapshot& sourceAvatar() const { return variant==ImpostorSourceVariant::Material?materialSource.avatar:variant==ImpostorSourceVariant::Mesh?meshSource.avatar:avatar; }
    bool validCompletedProbeScopes() const {
        const ImpostorModernSourceNativeInputs* first=nullptr;
        const auto matches=[&](const ImpostorModernSourceNativeInputs& inputs) {
            if(inputs.empty())return true;
            if(first && !first->samePublication(inputs))return false;
            first=&inputs;
            return !inputs.completedSpatial() || (inputs.sourceScopeMatches(identity,sourceEpoch()) &&
                inputs.sourceCameraMatches(sourceDepthCamera()));
        };
        for(const auto& post:avatarPost)if(!matches(post.nativeInputs))return false;
        if(variant==ImpostorSourceVariant::Material)
            for(const auto& post:materialSource.alphaPost)if(!matches(post.litInputs.nativeInputs))return false;
        return true;
    }
    bool validIndependentEnvelope() const {
        if(!identity.valid() || hasAvatarPost || !census.complete || census.silhouette ||
           census.unsupportedDraws || census.transparentDraws || census.attachmentDraws ||
           census.simpleAttachmentDraws || census.alphaMaskAttachmentDraws || census.simpleAttachmentMeshRoots ||
           census.simpleAttachmentMeshDraws || census.simpleAttachmentMeshVertices || census.simpleAttachmentMeshIndices ||
           census.postDeferredEyeDraws || census.postDeferredRepeatEyeDraws || avatar.ready() || !avatar.draws().empty() ||
           !avatar.vertices().empty() || !avatar.indices().empty() || !avatar.textures().empty() ||
           !avatar.states().empty() || !avatar.samplerTextureIndices().empty() || view.width || view.height || !view.matrices.empty() ||
           simpleAttachment.ready() || !simpleAttachment.draws().empty() || !simpleAttachment.vertices().empty() ||
           !simpleAttachment.indices().empty() || !simpleAttachment.textures().empty() || !simpleAttachmentStates.empty() ||
           simpleAttachmentView.width || simpleAttachmentView.height || !simpleAttachmentView.matrices.empty() ||
           simpleAttachmentMeshDrawMask || simpleAttachmentAlphaMaskDrawMask || !indexedAttachment.neutral() ||
           depthCamera.enabled || depthCamera.frame || depthCamera.extent.width || depthCamera.extent.height) return false;
        for(float component:depthCamera.projection) if(component!=0.f) return false;
        for(float component:depthCamera.view) if(component!=0.f) return false;
        for(double component:depthCamera.coordinateOrigin) if(component!=0.0) return false;
        for(float component:depthCamera.anchor) if(component!=0.f) return false;
        for(float component:view.clear) if(component!=0.f) return false;
        for(float component:simpleAttachmentView.clear) if(component!=0.f) return false;
        // Corrected viewer source post phases are witnessed empty. Mesh source
        // does not inherit a legacy forward eye/light/material permission.
        for(const auto& post:avatarPost) if(post.avatar.ready() || post.view.width || post.view.height ||
            !post.view.matrices.empty() || post.shadows || post.shadowCasters || !post.shadowBankLease.empty() ||
            post.hasAtmosphere || post.hasPbr || post.hasSpatialProbes || !post.nativeInputs.empty() ||
            post.directionalShadowPermutation || post.contact.enabled)
            return false;
        return true;
    }
    bool validIndependentAvatarCensus(const AvatarSnapshot& bank) const {
        std::size_t body=0,rigid=0,transparent=0;
        for(std::size_t at=0;at<bank.draws().size();++at) {
            const auto& draw=bank.draws()[at];const auto& state=bank.states()[at];
            body+=draw.body&&!state.transparentBody;rigid+=!draw.body;transparent+=state.transparentBody;
        }
        return census.opaqueBodyDraws==body && census.rigidEyeDraws==rigid && census.transparentBodyDraws==transparent;
    }
    bool validMesh() const {
        return meshSource.valid() && materialSource.neutral() && validIndependentEnvelope() &&
            validIndependentAvatarCensus(meshSource.avatar);
    }
    bool validMaterial() const {
        return materialSource.valid() && meshSource.neutral() && validIndependentEnvelope() &&
            validIndependentAvatarCensus(materialSource.avatar) && validCompletedProbeScopes();
    }
    bool valid() const {
        if(variant==ImpostorSourceVariant::Mesh) return validMesh();
        if(variant==ImpostorSourceVariant::Material) return validMaterial();
        if(variant!=ImpostorSourceVariant::Legacy || !meshSource.neutral() || !materialSource.neutral()) return false;
        if(!identity.valid() || !census.valid() || !avatar.ready() || !validCompletedProbeScopes() ||
           !view.valid(avatar.draws().size()) || view.width>512 || view.height>512 ||
           !depthCamera.validFor(avatar.identity().frame,{view.width,view.height}) ||
           !validImpostorSimpleAttachment(simpleAttachment,simpleAttachmentView,simpleAttachmentStates,
               avatar.identity().frame,avatar.identity().epoch,{view.width,view.height},simpleAttachmentAlphaMaskDrawMask) ||
           (!indexedAttachment.enabled()&&simpleAttachment.draws().size()!=census.simpleAttachmentDraws)) return false;
        const auto simpleCount=simpleAttachment.draws().size();
        if(indexedAttachment.enabled()) {
            if(!indexedAttachment.matches(simpleAttachment,simpleAttachmentView,simpleAttachmentStates)||
               census.simpleAttachmentDraws!=1||census.simpleAttachmentMeshRoots!=1||census.simpleAttachmentMeshDraws!=1||
               census.alphaMaskAttachmentDraws!=(indexedAttachment.alphaMask()?1u:0u)||
               simpleAttachmentMeshDrawMask!=(1u<<static_cast<unsigned>(simpleCount))-1u||
               simpleAttachmentAlphaMaskDrawMask!=(indexedAttachment.alphaMask()?
                    (1u<<static_cast<unsigned>(simpleCount))-1u:0u)) return false;
        } else if(!indexedAttachment.neutral()) return false;
        const auto validMeshMask=(std::uint32_t(1)<<simpleCount)-1;
        if(simpleAttachmentMeshDrawMask&~validMeshMask) return false;
        std::size_t alphaMaskDraws=0;
        for(std::size_t at=0;at<simpleCount;++at)
            alphaMaskDraws+=(simpleAttachmentAlphaMaskDrawMask&(std::uint32_t(1)<<at))!=0;
        if(alphaMaskDraws!=(indexedAttachment.enabled()?(indexedAttachment.alphaMask()?simpleCount:0u):census.alphaMaskAttachmentDraws)) return false;
        std::size_t meshDraws=0,meshVertices=0,meshIndices=0;
        for(std::size_t at=0;at<simpleCount;++at) if(simpleAttachmentMeshDrawMask&(std::uint32_t(1)<<at)) {
            const auto& draw=simpleAttachment.draws()[at];
            ++meshDraws; meshVertices+=draw.vertexCount; meshIndices+=draw.indexCount;
        }
        if((indexedAttachment.enabled()?1u:meshDraws)!=census.simpleAttachmentMeshDraws || meshVertices!=census.simpleAttachmentMeshVertices ||
           meshIndices!=census.simpleAttachmentMeshIndices || census.simpleAttachmentMeshRoots>2 ||
           census.simpleAttachmentMeshRoots>meshDraws ||
           (meshDraws?!census.simpleAttachmentMeshRoots:census.simpleAttachmentMeshRoots!=0)) return false;
        if(depthCamera.enabled) for(const auto& pose:simpleAttachmentView.matrices)
            if(!impostorDepthMatrixMatches(pose.modelViewProjection,
                impostorDepthMultiply(depthCamera.projection,pose.modelView))) return false;
        for(float component:view.clear) if(component!=0.f) return false;
        for(const auto& post:avatarPost)
            if(post.shadows || (!hasAvatarPost && (!post.nativeInputs.empty() || post.directionalShadowPermutation || post.shadowCasters ||
               !post.shadowBankLease.empty() || post.contact.enabled || !post.contact.valid()))) return false;
        if(hasAvatarPost) {
            const auto& first=avatarPost[0]; const auto& second=avatarPost[1];
            if(first.lighting.classicMode!=second.lighting.classicMode ||
               !sameImpostorClass2PostInputs(first,second) || !first.nativeInputs.samePublication(second.nativeInputs) ||
               first.hasSpatialProbes!=second.hasSpatialProbes ||
               (first.hasSpatialProbes && (first.spatial.probeLevel()!=second.spatial.probeLevel() ||
                first.spatial.environmentTransform()!=second.spatial.environmentTransform())) ||
               first.contact.enabled!=second.contact.enabled ||
               first.directionalShadowPermutation!=second.directionalShadowPermutation ||
               first.shadowCasters.get()!=second.shadowCasters.get() ||
               first.shadowBankLease.snapshot()!=second.shadowBankLease.snapshot()) return false;
        }
        std::size_t body=0,rigid=0,transparent=0;
        bool transparentSeen=false;
        for(std::size_t at=0;at<avatar.draws().size();++at) {
            const auto& draw=avatar.draws()[at]; const auto& state=avatar.states()[at];
            const auto& pose=view.matrices[at];
            if(depthCamera.enabled && draw.body &&
               !impostorDepthMatrixMatches(pose.modelViewProjection,depthCamera.projection)) return false;
            if(draw.body!=pose.body || !state.valid() || !state.depthTest || !state.depthWrite ||
               state.depthFunction!=0x0203) return false;
            // Classify by the executed mesh branch, independently of its
            // effective blend enable. Deferred generation masks hair/lashes/
            // skirt with the sampled texture alpha and writes unlit MRT data
            // without blending: diffuse shader alpha is zero, not coverage.
            // Previously observed blended source states remain representable.
            if(draw.body && state.blendEnabled && !state.transparentBody) return false;
            if(state.transparentBody && (!draw.body ||
               state.scope!=AvatarDrawScope::ImpostorGeneration)) return false;
            // Forward rigid-eye alpha and attachment generation remain outside
            // the deferred body contract, even when their GL factors translate.
            if(!draw.body && (state.blendEnabled || state.transparentBody)) return false;
            if(transparentSeen && draw.body && !state.transparentBody) return false;
            transparentSeen|=state.transparentBody;
            // The original opaque foundation stays full-MRT. The explicitly
            // scoped generation path preserves each observed valid mask;
            // mask0 is still a real depth-writing physical draw.
            if(state.scope==AvatarDrawScope::MainOpaque)
                for(auto mask:state.colorWriteMasks) if(mask!=15) return false;
            for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex)
                if(!validAvatarTransformedVertex(avatar.vertices()[vertex],pose)) return false;
            body+=draw.body && !state.transparentBody; rigid+=!draw.body; transparent+=state.transparentBody;
        }
        if(body!=census.opaqueBodyDraws || rigid!=census.rigidEyeDraws ||
           transparent!=census.transparentBodyDraws) return false;
        if(!hasAvatarPost) return !census.postDeferredEyeDraws && !census.postDeferredRepeatEyeDraws;
        const auto frame=avatar.identity().frame,epoch=avatar.identity().epoch;
        return avatarPost[0].valid(frame,epoch,{view.width,view.height}) &&
            avatarPost[1].valid(frame,epoch,{view.width,view.height}) &&
            avatarPost[0].avatar.states().size()==census.postDeferredEyeDraws &&
            avatarPost[1].avatar.states().size()==census.postDeferredRepeatEyeDraws;
    }
};

class NativeImpostorAtlasImage;

// Diagnostic access to a source which was admitted before GPU recording and
// has now retired on its authoritative atlas fence. Transient lighting/shadow
// leases may already be released. This never grants new source admission or
// renderer permissions; only the exact retained packet can use this witness.
class ImpostorRetiredSourceWitness
{
    std::shared_ptr<const void> mOwner;
    const ImpostorGenerationSource* mSource=nullptr;
    ImpostorRetiredSourceWitness(std::shared_ptr<const void> owner,const ImpostorGenerationSource* source)
        :mOwner(std::move(owner)),mSource(source) {}
    friend class NativeImpostorAtlasImage;
public:
    ImpostorRetiredSourceWitness()=default;
    bool empty() const { return !mOwner && !mSource; }
    bool matches(const ImpostorGenerationSource& source) const { return mOwner && mSource==&source; }
};

// The final source mask uses a GL_GREATER fullscreen quad at NDC z=.99999.
// Keeping this constant distinct from the far clear depth prevents a depth<1
// shortcut from silently accepting pixels that the real mask does not cover.
inline constexpr float impostorMaskClipZ=.99999f;
inline constexpr float impostorMaskWindowZ=(impostorMaskClipZ+1.f)*.5f;
}
