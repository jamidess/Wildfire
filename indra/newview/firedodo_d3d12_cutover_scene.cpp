// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_cutover_scene.cpp
 * @brief Native D3D12 Cutover 3D Scene, Terrain, Water, Avatar, and PBR/Legacy Pass Recorder
 */

#include "llviewerprecompiledheaders.h"

#include <algorithm>
#include <bit>
#include "llviewermedia.h"
#include "firedodo_native_media_paint.h"
#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_animated_avatar_proxy_manager.h"
#include "firedodo_d3d12_hybrid_impostor_policy_internal.h"
#include "firedodo_world_light_input.h"
#include "firedodo_world_draw_input_probe.h"
#include "firedodo_world_group_pass_probe.h"
#include "firedodo_world_hidden_highlight_probe.h"
#include "firedodo_rigged_alpha_highlight_proof.h"
#include "firedodo_world_beacon_face_probe.h"
#include "firedodo_failed_gltf_groups_probe.h"
#include "firedodo_avatar_rez_threshold_probe.h"
#include "firedodo_final_world_groups.h"
#include "firedodo_step2a_raw_admission_profile.h"
#include "firedodo_step2b_visibility.h"
#include "firedodo_d3d12_bc5_trials.h"
#include "firedodo_d3d12_texture_flow.h"
#include "firedodo_d3d12_texture_trace.h"
#include "llgl.h"
#include "llglheaders.h"
#include "llstartup.h"
#include "llagentcamera.h"
#include "lldrawpool.h"
#include "firedodo_native_copy_texture_cache.h"
#include "llcubemap.h"
#include "llsky.h"
#include "llvosky.h"
#include "llviewershadermgr.h"
#include "llviewercontrol.h"
#include "llviewerwindow.h"
#include "llwindow.h"
#include "llviewerstats.h"
#include "pipeline.h"
#include "llselectmgr.h"
#include "indra_constants.h"
#include "llmaniptranslate.h"
#include "llmaniprotate.h"
#include "llmanipscale.h"
#include "lltoolcomp.h"
#include "lltoolmgr.h"
#include "llvovolume.h"
#include "llvolume.h"
#include "llvolumemgr.h"
#include "firedodo_d3d12_gpu_scene_internal.h"
#include "lltextureentry.h"
#include "llmaterial.h"
#include "llviewertexture.h"
#include "llimage.h"
#include "llimagegl.h"
#include "llagent.h"
#include "llviewercamera.h"
#include "llvoavatarself.h"
#include "llcontrolavatar.h"
#include "llagentwearables.h"
#include "llwearabledata.h"
#include "llviewerregion.h"
#include "llvocache.h"
#include "llsurface.h"
#include "llviewerobjectlist.h"
#include "firedodo_manual_probe_index.h"
#include "llenvironment.h"
#include "firedodo_display_environment_profile.h"
#include "firedodo_eep_sky_textures.h"
#include "firedodo_world_eep_lighting.h"
#include "llsettingssky.h"
#include "llsettingswater.h"
#include "llworld.h"
#include "lldrawable.h"
#include "llface.h"
#include "llreflectionmap.h"
#include "llskinningutil.h"
#include "llviewerjointmesh.h"
#include "llpolymesh.h"
#include "llviewertexlayer.h"
#include "llfetchedgltfmaterial.h"
#include "llgltfmateriallist.h"
#include "llviewertexturelist.h"
#include "llviewertextureanim.h"
#include "llvlcomposition.h"
#include "llappviewer.h"
#include "llfloatertools.h"
#include "lldrawpoolalpha.h"
#include "llviewermediafocus.h"
#include "llcriticaldamp.h"
#include "firedodo_native_display_policy.h"
#include "firedodo_native_exposure_capture.h"
#include <cstdint>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <mutex>
#include <optional>
#include <new>
#include <sstream>
#include <type_traits>
#include <tuple>
#include <type_traits>
#include <unordered_set>
#include <utility>

#include "firedodo_d3d12_cutover_probe_scene.h"
#include "firedodo_dxr_arena_lifetime_probe.h"
#include "firedodo_rigged_impostor_probe.h"
#include "firedodo_attachment_owner_probe.h"
#include "firedodo_d3d12_step2a_cache_internal.h"
#include "firedodo_d3d12_static_vbo_eviction_internal.h"
#include "firedodo_rigged_bind_diagnostics.h"
#include "firedodo_d3d12_avatar_impostor_policy_internal.h"
#include "firedodo_d3d12_avatar_generated_lod_internal.h"
#include "firedodo_d3d12_avatar_outfit_hold_policy_internal.h"
#include "firedodo_d3d12_avatar_body_diag_internal.h"
#include "firedodo_network_arrival_policy_internal.h"
#include "llavatarnamecache.h" // Round 39: names in [D3D12AvatarBody]
#include "firedodo_d3d12_rigged_async_pack_internal.h"
#include "firedodo_d3d12_scene_material_and_trace_internal.h"
#include "firedodo_d3d12_scene_rigged_helpers_internal.h"
#include "firedodo_d3d12_scene_drawinfo_cache_internal.h"
#include "firedodo_d3d12_scene_impostor_tracker_internal.h"
#include "firedodo_d3d12_scene_eep_and_sky_internal.h"
#include "firedodo_d3d12_scene_pass_common_internal.h"
#include "firedodo_d3d12_scene_terrain_internal.h"
#include "firedodo_d3d12_scene_water_and_lights_internal.h"
#include "firedodo_d3d12_scene_local_probes_internal.h"
#include "firedodo_d3d12_scene_texture_resolver_internal.h"
#include "firedodo_d3d12_scene_crowd_prepass_internal.h"
#include "firedodo_d3d12_scene_gbuffer_recorder_internal.h"
using namespace firedodo_d3d12_scene;

namespace firedodo_dxr_arena_lifetime
{
thread_local Observer* sArenaLifetimeObserver = nullptr;

Observer* exchangeObserverForTest(Observer* observer) noexcept
{
    auto* previous = sArenaLifetimeObserver;
    sArenaLifetimeObserver = observer;
    return previous;
}
} // namespace firedodo_dxr_arena_lifetime

namespace firedodo_rigged_impostor
{
static thread_local Observer* sObserver = nullptr;

Observer* exchangeObserverForTest(Observer* observer) noexcept
{
    return std::exchange(sObserver, observer);
}
} // namespace firedodo_rigged_impostor

namespace firedodo_rigged_bind_diagnostics
{
static thread_local Observer* sObserver = nullptr;

Observer* exchangeObserverForTest(Observer* observer) noexcept
{
    return std::exchange(sObserver, observer);
}
} // namespace firedodo_rigged_bind_diagnostics

namespace firedodo_attachment_owner
{
static thread_local FaceBindingProbe* sFaceBindingProbe = nullptr;

FaceBindingProbe* exchangeFaceBindingProbeForTest(FaceBindingProbe* probe) noexcept
{
    return std::exchange(sFaceBindingProbe, probe);
}
} // namespace firedodo_attachment_owner

// Round 37: the classic body of shown avatars and late linkset children
// (firedodo_d3d12_avatar_body_diag_internal.h). Main thread.
namespace firedodo_d3d12_avatar_body_diag
{
    namespace
    {
        // findOrphans refreshes since the last [D3D12OutfitHold] line, and those that changed a part.
        std::atomic<U32> sOrphanBodyRefreshes{0u};
        std::atomic<U32> sOrphanBodyRefreshChanges{0u};

        struct BodyAppearanceAccessor : public LLAvatarAppearance
        {
            static const avatar_joint_list_t& meshLod(const LLAvatarAppearance& app) noexcept
            {
                return app.*(&BodyAppearanceAccessor::mMeshLOD);
            }
        };

        struct BodyJointAccessor : public LLAvatarJoint
        {
            bool visibleFlag() const noexcept { return mVisible; }
        };

        // The joint per mesh id, as updateMeshVisibility maps them.
        std::uint32_t bodyPartOfMeshId(std::size_t meshId) noexcept
        {
            using namespace LLAvatarAppearanceDefines;
            switch (meshId)
            {
            case MESH_ID_HAIR:
                return kBodyHair;
            case MESH_ID_HEAD:
            case MESH_ID_EYELASH:
                return kBodyHead;
            case MESH_ID_UPPER_BODY:
                return kBodyUpper;
            case MESH_ID_LOWER_BODY:
                return kBodyLower;
            case MESH_ID_EYEBALL_LEFT:
            case MESH_ID_EYEBALL_RIGHT:
                return kBodyEyes;
            case MESH_ID_SKIRT:
                return kBodySkirt;
            default:
                return 0u;
            }
        }

        // The classic part a bakes-on-mesh face hides; the arm, leg and aux bakes hide none.
        std::uint32_t bodyPartOfBakedId(const LLUUID& id) noexcept
        {
            if (id == IMG_USE_BAKED_HEAD) return kBodyHead;
            if (id == IMG_USE_BAKED_UPPER) return kBodyUpper;
            if (id == IMG_USE_BAKED_LOWER) return kBodyLower;
            if (id == IMG_USE_BAKED_EYES) return kBodyEyes;
            if (id == IMG_USE_BAKED_HAIR) return kBodyHair;
            if (id == IMG_USE_BAKED_SKIRT) return kBodySkirt;
            return 0u;
        }

        // Parts hidden by the faces of one object (updateMeshVisibility reads the same ids).
        std::uint32_t bakedFaceParts(const LLViewerObject& object)
        {
            std::uint32_t parts = 0u;
            for (U8 te = 0; te < object.getNumTEs(); ++te)
            {
                const LLTextureEntry* entry = object.getTE(te);
                if (!entry) continue;
                parts |= bodyPartOfBakedId(entry->getID());
                if (const LLGLTFMaterial* material = entry->getGLTFRenderMaterial())
                {
                    parts |= bodyPartOfBakedId(material->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR]);
                }
            }
            return parts;
        }
    } // namespace

    bool hasBakedTextureFace(const LLViewerObject& object)
    {
        using LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary;
        for (U8 te = 0; te < object.getNumTEs(); ++te)
        {
            const LLTextureEntry* entry = object.getTE(te);
            if (!entry) continue;
            if (LLAvatarAppearanceDictionary::isBakedImageId(entry->getID())) return true;
            const LLGLTFMaterial* material = entry->getGLTFRenderMaterial();
            if (material &&
                LLAvatarAppearanceDictionary::isBakedImageId(
                    material->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR]))
            {
                return true;
            }
        }
        return false;
    }

    std::uint32_t visibleBodyParts(const LLVOAvatar& avatar)
    {
        std::uint32_t parts = 0u;
        const auto& meshLod = BodyAppearanceAccessor::meshLod(avatar);
        for (std::size_t i = 0u; i < meshLod.size(); ++i)
        {
            const LLAvatarJoint* joint = meshLod[i];
            if (joint && static_cast<const BodyJointAccessor*>(joint)->visibleFlag())
            {
                parts |= bodyPartOfMeshId(i);
            }
        }
        return parts;
    }

    void refreshBodyAfterOrphanAdoption(LLVOAvatar& avatar)
    {
        const std::uint32_t before = visibleBodyParts(avatar);
        avatar.updateMeshVisibility();
        sOrphanBodyRefreshes.fetch_add(1u, std::memory_order_relaxed);
        if (visibleBodyParts(avatar) != before)
        {
            sOrphanBodyRefreshChanges.fetch_add(1u, std::memory_order_relaxed);
        }
    }

    namespace
    {
        // Round 38: KillObject messages that killed another avatar's world attachment since the
        // last [D3D12OutfitHold] line, and per avatar its kills with the last killed object and
        // inventory item ids. Main thread.
        std::atomic<U32> sAttachmentKillsWindow{0u};
        struct AttachmentKillRecord
        {
            U32 kills = 0u;
            double lastSec = 0.0;
            std::array<LLUUID, 16> ids{};
            U32 next = 0u;
        };
        std::unordered_map<LLUUID, AttachmentKillRecord> sAttachmentKills;

        // The avatar at the end of the object's parent chain. getAvatar would give an animesh
        // attachment's control avatar instead of its wearer.
        LLVOAvatar* wearerOf(const LLViewerObject& object)
        {
            auto* parent = static_cast<LLViewerObject*>(object.getParent());
            while (parent && !parent->asAvatar())
            {
                parent = static_cast<LLViewerObject*>(parent->getParent());
            }
            return parent ? parent->asAvatar() : nullptr;
        }
    } // namespace

    void noteKillObject(LLViewerObject& object)
    {
        if (!object.isAttachment()) return;
        // Only attachment roots, whose parent is the wearer: a KillObject for a detached linkset
        // also lists every child prim, and those would push the root's ids out of the record.
        auto* parent = static_cast<LLViewerObject*>(object.getParent());
        const LLVOAvatar* avatar = parent ? parent->asAvatar() : nullptr;
        if (!avatar || avatar->isSelf()) return;
        sAttachmentKillsWindow.fetch_add(1u, std::memory_order_relaxed);
        if (sAttachmentKills.size() >= 2048u && sAttachmentKills.find(avatar->getID()) == sAttachmentKills.end())
        {
            sAttachmentKills.clear();
        }
        AttachmentKillRecord& rec = sAttachmentKills[avatar->getID()];
        ++rec.kills;
        rec.lastSec = LLFrameTimer::getElapsedSeconds();
        rec.ids[rec.next++ % rec.ids.size()] = object.getID();
        if (object.getAttachmentItemID().notNull())
        {
            rec.ids[rec.next++ % rec.ids.size()] = object.getAttachmentItemID();
        }
    }

    namespace
    {
        // Round 39: per avatar, the world attachments attachObject attached and the avatar's ages at
        // the first and the last (noteAttachmentArrived). Main thread.
        struct AttachmentArrivalRecord
        {
            U32 arrived = 0u;
            float firstAgeSec = -1.f;
            float lastAgeSec = -1.f;
        };
        std::unordered_map<LLUUID, AttachmentArrivalRecord> sAttachmentArrivals;
    } // namespace

    void noteAttachmentArrived(const LLUUID& avatarId, float avatarAgeSec)
    {
        if (sAttachmentArrivals.size() >= 2048u && sAttachmentArrivals.find(avatarId) == sAttachmentArrivals.end())
        {
            sAttachmentArrivals.clear();
        }
        AttachmentArrivalRecord& rec = sAttachmentArrivals[avatarId];
        if (rec.arrived > 0u && avatarAgeSec + 1.f < rec.lastAgeSec)
        {
            rec = AttachmentArrivalRecord{}; // the avatar was made again
        }
        ++rec.arrived;
        if (rec.firstAgeSec < 0.f) rec.firstAgeSec = avatarAgeSec;
        rec.lastAgeSec = avatarAgeSec;
    }

    namespace
    {
        // A shown avatar's body (outfit hold, main thread): joints, worn bakes-on-mesh faces, world
        // attachments with rigged meshes, and the alpha channel of the visible head/upper/lower bakes.
        BodySample sampleBody(LLVOAvatar& avatar, bool announcedMissing)
        {
            BodySample b;
            b.visible = visibleBodyParts(avatar);
            b.announcedMissing = announcedMissing;
            for (const auto& [pointId, point] : avatar.mAttachmentPoints)
            {
                if (!point || point->getIsHUDAttachment()) continue;
                for (const auto& root : point->mAttachedObjects)
                {
                    if (root.isNull() || root->isDead()) continue;
                    ++b.roots;
                    bool rigged = root->isRiggedMesh();
                    b.bakesOnMesh |= bakedFaceParts(*root);
                    for (const auto& child : root->getChildren())
                    {
                        if (child.isNull() || child->isDead()) continue;
                        rigged = rigged || child->isRiggedMesh();
                        b.bakesOnMesh |= bakedFaceParts(*child);
                    }
                    b.riggedRoots += rigged ? 1u : 0u;
                }
            }
            using namespace LLAvatarAppearanceDefines;
            const std::pair<std::uint32_t, ETextureIndex> bakes[] = {
                {kBodyHead, TEX_HEAD_BAKED}, {kBodyUpper, TEX_UPPER_BAKED}, {kBodyLower, TEX_LOWER_BAKED}};
            for (const auto& [part, te] : bakes)
            {
                if (!(b.visible & part) || static_cast<S32>(te) >= avatar.getNumTEs()) continue;
                const LLViewerTexture* tex = avatar.getTEImage(static_cast<U8>(te));
                // 0 components: not decoded yet, unknown.
                if (tex && tex->getComponents() > 0 && tex->getComponents() < 4) b.opaqueBake |= part;
            }
            return b;
        }

        // Components of a bake (0 when absent or not decoded) and its full width, for the log line.
        std::pair<S32, S32> bakeShape(const LLVOAvatar& avatar, LLAvatarAppearanceDefines::ETextureIndex te)
        {
            if (static_cast<S32>(te) >= avatar.getNumTEs()) return {0, 0};
            const LLViewerTexture* tex = avatar.getTEImage(static_cast<U8>(te));
            return tex ? std::pair<S32, S32>{tex->getComponents(), tex->getFullWidth()} : std::pair<S32, S32>{0, 0};
        }

        // Round 38: the avatar's attachment kills (noteKillObject) and seconds since the last one
        // (-1 = none).
        std::pair<U32, double> attachmentKillsOf(const LLUUID& avatarId, double nowSec)
        {
            const auto it = sAttachmentKills.find(avatarId);
            return it != sAttachmentKills.end() ? std::pair<U32, double>{it->second.kills, nowSec - it->second.lastSec}
                                                : std::pair<U32, double>{0u, -1.0};
        }

        // Round 39: the avatar's attachment arrivals (noteAttachmentArrived); none = 0 and -1 ages.
        AttachmentArrivalRecord attachmentArrivalsOf(const LLUUID& avatarId)
        {
            const auto it = sAttachmentArrivals.find(avatarId);
            return it != sAttachmentArrivals.end() ? it->second : AttachmentArrivalRecord{};
        }

        // Round 39: the avatar's names for the local log, at the end of [D3D12AvatarBody] and
        // [D3D12AvatarLoose]: user = the "First Last" of its name values, display = its display
        // name when the name cache has it. Double quotes become single ones.
        std::string avatarNamesField(const LLVOAvatar& avatar)
        {
            std::string user = avatar.getFullname();
            LLAvatarName name;
            std::string display = LLAvatarNameCache::get(avatar.getID(), &name) ? name.getDisplayName() : std::string();
            std::replace(user.begin(), user.end(), '"', '\'');
            std::replace(display.begin(), display.end(), '"', '\'');
            return " user=\"" + user + "\" display=\"" + display + "\"";
        }

        // Round 39: the avatar's non-rigged world attachments drawn away from their joint. The drawn
        // position is the root drawable's world transform (what the D3D12 harvest draws); where the
        // joint puts it is LLXformMatrix::update on the joint's current transform.
        struct LooseAttachmentReport
        {
            U32 checked = 0u;
            U32 loose = 0u;
            F32 maxOffsetM = 0.f;
            LLUUID worstId;
            std::string worstPoint;
        };

        LooseAttachmentReport findLooseAttachments(const LLVOAvatar& avatar)
        {
            LooseAttachmentReport r;
            if (!avatar.isVisible()) return r;
            for (const auto& [pointId, point] : avatar.mAttachmentPoints)
            {
                if (!point || point->getIsHUDAttachment()) continue;
                for (const auto& root : point->mAttachedObjects)
                {
                    if (root.isNull() || root->isDead() || root->mDrawable.isNull() || root->isRiggedMesh()) continue;
                    if (!shouldCheckLooseAttachment(
                            true,
                            false,
                            root->mDrawable->isState(LLDrawable::RIGGED | LLDrawable::RIGGED_CHILD) != 0,
                            root->isAnimatedObject()))
                    {
                        continue;
                    }
                    const LLXformMatrix& xf = root->mDrawable->mXform;
                    const LLXform* parent = xf.getParent();
                    if (!parent) continue;
                    LLVector3 expected = xf.getPosition();
                    if (parent->getScaleChildOffset())
                    {
                        expected.scaleVec(parent->getScale());
                    }
                    expected = expected * parent->getWorldRotation() + parent->getWorldPosition();
                    const F32 offset = dist_vec(xf.getWorldPosition(), expected);
                    ++r.checked;
                    if (!attachmentLoose(offset)) continue;
                    ++r.loose;
                    if (offset > r.maxOffsetM)
                    {
                        r.maxOffsetM = offset;
                        r.worstId = root->getID();
                        r.worstPoint = point->getName();
                    }
                }
            }
            return r;
        }

        // Round 38: the announced world attachments that are not at their point (the rule of
        // missingAnnouncedWorldAttachment, avatar_harvest.cpp) by MissingAttachment, and the first
        // four as id@point:why. An id is an object or an inventory item id: findObject resolves the
        // first, the avatar's points and pending list the second, and one scan of the object list
        // what is left. Only for a [D3D12AvatarBody] line (at most kMaxBodyLinesPerWindow per window).
        struct MissingAttachmentReport
        {
            std::array<U32, kMissingAttachmentCount> byKind{};
            U32 missing = 0u;
            std::string items;
        };

        MissingAttachmentReport reportMissingAttachments(LLVOAvatar& avatar)
        {
            MissingAttachmentReport report;
            std::vector<std::pair<LLUUID, S32>> missing;
            const auto matches = [](const LLViewerObject& object, const LLUUID& id) {
                return object.getID() == id || object.getAttachmentItemID() == id;
            };
            for (const auto& [id, pointId] : avatar.mSimAttachments)
            {
                if (id.isNull()) continue;
                const auto point = avatar.mAttachmentPoints.find(pointId);
                if (point == avatar.mAttachmentPoints.end() || !point->second || point->second->getIsHUDAttachment())
                    continue;
                const auto& roots = point->second->mAttachedObjects;
                if (std::any_of(roots.begin(), roots.end(), [&](const auto& root) {
                        return root.notNull() && !root->isDead() && matches(*root, id);
                    })) continue;
                missing.emplace_back(id, pointId);
            }
            if (missing.empty()) return report;
            std::vector<LLViewerObject*> objects(missing.size(), nullptr);
            bool unresolved = false;
            for (std::size_t i = 0u; i < missing.size(); ++i)
            {
                const LLUUID& id = missing[i].first;
                LLViewerObject* object = gObjectList.findObject(id);
                for (auto pointIt = avatar.mAttachmentPoints.begin(); !object && pointIt != avatar.mAttachmentPoints.end(); ++pointIt)
                {
                    if (!pointIt->second) continue;
                    for (const auto& root : pointIt->second->mAttachedObjects)
                    {
                        if (root.notNull() && matches(*root, id))
                        {
                            object = root.get();
                            break;
                        }
                    }
                }
                for (const auto& pending : avatar.mPendingAttachment)
                {
                    if (object) break;
                    if (pending.notNull() && matches(*pending, id)) object = pending.get();
                }
                objects[i] = object;
                unresolved = unresolved || !object;
            }
            if (unresolved)
            {
                const S32 count = gObjectList.getNumObjects();
                for (S32 k = 0; k < count; ++k)
                {
                    LLViewerObject* object = gObjectList.getObject(k);
                    if (!object || object->getAttachmentItemID().isNull()) continue;
                    for (std::size_t i = 0u; i < missing.size(); ++i)
                    {
                        if (!objects[i] && object->getAttachmentItemID() == missing[i].first) objects[i] = object;
                    }
                }
            }
            const auto killIt = sAttachmentKills.find(avatar.getID());
            for (std::size_t i = 0u; i < missing.size(); ++i)
            {
                const LLUUID& id = missing[i].first;
                LLViewerObject* object = objects[i];
                MissingAttachmentFacts facts;
                facts.known = object != nullptr;
                if (object)
                {
                    facts.dead = object->isDead();
                    facts.orphaned = object->isOrphaned();
                    facts.pending = std::any_of(avatar.mPendingAttachment.begin(), avatar.mPendingAttachment.end(),
                        [object](const auto& pending) { return pending.get() == object; });
                    const LLVOAvatar* wearer = wearerOf(*object);
                    facts.attachedHere = wearer == &avatar;
                    facts.attachedElsewhere = wearer && wearer != &avatar;
                }
                facts.killed = killIt != sAttachmentKills.end() &&
                    std::find(killIt->second.ids.begin(), killIt->second.ids.end(), id) != killIt->second.ids.end();
                const MissingAttachment kind = classifyMissingAttachment(facts);
                ++report.byKind[static_cast<std::size_t>(kind)];
                ++report.missing;
                if (report.missing <= 4u)
                {
                    if (!report.items.empty()) report.items.push_back(',');
                    report.items.append(id.asString()).append("@").append(std::to_string(missing[i].second))
                        .append(":").append(missingAttachmentName(kind));
                }
            }
            return report;
        }
    } // namespace
} // namespace firedodo_d3d12_avatar_body_diag

namespace firedodo_d3d12_cutover
{
    bool bindlessSceneTrialEnabled() noexcept;
    bool recordedAvatarLoadingMarker(U32 packetIndex) noexcept;
}

namespace firedodo_d3d12_scene
{
    bool hasVisibleAvatarLoadingSurface(const LLVOAvatar& avatar);
    bool hasCompleteMainAvatarSample(U32 owner, U32 frame) noexcept;
    firedodo_d3d12_avatar_outfit_hold::OutfitData worldOutfitData(LLVOAvatar& avatar); // avatar_harvest.cpp

    namespace
    {
        // Round 28b: generated-LOD outfit hold (firedodo_d3d12_avatar_outfit_hold_policy_internal.h).
        // An arriving avatar stays hidden until its outfit has loaded, at most 30 s. Per decision
        // index, outfitHeld says whether the avatar (and its attached animesh) is hidden this frame.
        struct OutfitHoldWindow
        {
            U32 startFrame = 0u;
            U32 heldFramesSum = 0u;
            U32 heldMax = 0u;
            std::array<U32, 4> releases{}; // by firedodo_d3d12_avatar_outfit_hold::Release
            double heldSecSum = 0.0;
            double heldSecMax = 0.0;
            // Held avatar frames, and timeout releases, by HeldReason.
            std::array<U32, firedodo_d3d12_avatar_outfit_hold::kHeldReasonCount> heldByReason{};
            std::array<U32, firedodo_d3d12_avatar_outfit_hold::kHeldReasonCount> timeoutByReason{};
            // Releases, by Release, of avatars held for a missing attachment list after their
            // appearance message had arrived. Complete or Settled ones got attachments later, so a
            // known appearance does not prove that an empty list is final.
            std::array<U32, 4> noListAfterAppearance{};
            // Round 37: body samples of shown avatars by BodyState, and [D3D12AvatarBody] lines.
            std::array<U32, firedodo_d3d12_avatar_body_diag::kBodyStateCount> bodyByState{};
            U32 bodyLines = 0u;
            // Round 38: the missing announced attachments of those lines, by MissingAttachment.
            std::array<U32, firedodo_d3d12_avatar_body_diag::kMissingAttachmentCount> missingByKind{};
            // Round 39: body samples with a loose attachment, and [D3D12AvatarLoose] lines.
            U32 looseSamples = 0u;
            U32 looseLines = 0u;
        };

        struct OutfitHoldEntry
        {
            firedodo_d3d12_avatar_outfit_hold::HoldState state;
            bool noListAfterAppearance = false; // telemetry, see OutfitHoldWindow
            // Round 37: how the hold ended, and the last body sample ([D3D12AvatarBody]).
            firedodo_d3d12_avatar_outfit_hold::Release releaseKind = firedodo_d3d12_avatar_outfit_hold::Release::None;
            firedodo_d3d12_avatar_outfit_hold::HeldReason releaseReason =
                firedodo_d3d12_avatar_outfit_hold::HeldReason::Cloud;
            double releaseSec = 0.0;
            double heldSec = 0.0;
            U32 bodySig = ~0u; // never sampled
            firedodo_d3d12_avatar_body_diag::BodyState bodyState = firedodo_d3d12_avatar_body_diag::BodyState::Fine;
            double bodySinceSec = 0.0;
            double bodyLogSec = -1.0e9;
            bool bodyLoggedBad = false;
            double looseLogSec = -1.0e9; // Round 39: the last [D3D12AvatarLoose] line
            U32 looseSamplesInRow = 0u;  // Round 39: samples in a row with a loose attachment
        };

        thread_local std::unordered_map<LLUUID, OutfitHoldEntry> sOutfitHolds;
        thread_local OutfitHoldWindow sOutfitHoldWindow;

        // Round 37: shown avatars get a body sample every kBodySampleFrames main-view frames,
        // staggered by local id. Lines: at most kMaxBodyLinesPerWindow per [D3D12OutfitHold] window,
        // one per avatar per kBodyLineGapSec, and a lasting bad state again after kBodyRepeatSec.
        constexpr U32 kBodySampleFrames = 60u;
        constexpr U32 kMaxBodyLinesPerWindow = 6u;
        constexpr double kBodyLineGapSec = 10.0;
        constexpr double kBodyRepeatSec = 120.0;
        // Round 39: [D3D12AvatarLoose] at most kMaxLooseLinesPerWindow per window and one per avatar
        // per kLooseLineGapSec.
        constexpr U32 kMaxLooseLinesPerWindow = 8u;
        constexpr double kLooseLineGapSec = 10.0;

        const char* outfitDataName(firedodo_d3d12_avatar_outfit_hold::OutfitData data) noexcept
        {
            using firedodo_d3d12_avatar_outfit_hold::OutfitData;
            switch (data)
            {
            case OutfitData::Announced:
                return "announced";
            case OutfitData::Unbound:
                return "unbound";
            case OutfitData::NoList:
                return "no-list";
            case OutfitData::PendingMeshes:
                return "pending-meshes";
            case OutfitData::Complete:
                break;
            }
            return "complete";
        }

        const char* releaseName(firedodo_d3d12_avatar_outfit_hold::Release release) noexcept
        {
            using firedodo_d3d12_avatar_outfit_hold::Release;
            switch (release)
            {
            case Release::Complete:
                return "complete";
            case Release::Settled:
                return "settled";
            case Release::Timeout:
                return "timeout";
            case Release::None:
                break;
            }
            return "none";
        }

        const char* heldReasonName(firedodo_d3d12_avatar_outfit_hold::HeldReason reason) noexcept
        {
            constexpr const char* kNames[firedodo_d3d12_avatar_outfit_hold::kHeldReasonCount] = {
                "cloud", "no-record", "incomplete-mesh", "levels", "announced", "unbound", "no-list",
                "pending-meshes", "offscreen", "no-sample", "settling"};
            const auto index = static_cast<std::size_t>(reason);
            return index < firedodo_d3d12_avatar_outfit_hold::kHeldReasonCount ? kNames[index] : "?";
        }

        // Round 39: the loose non-rigged attachments of a shown avatar at its body sample. A
        // [D3D12AvatarLoose] line at most kMaxLooseLinesPerWindow per window and one per avatar per
        // kLooseLineGapSec; samplesInRow = this avatar's body samples in a row with a loose one.
        void sampleLooseAttachments(OutfitHoldEntry& entry, const FrameAvatarDecisionEntry& d, U32 frame, double nowSec)
        {
            namespace body = firedodo_d3d12_avatar_body_diag;
            LLVOAvatar& avatar = *d.avatarp;
            const body::LooseAttachmentReport loose = body::findLooseAttachments(avatar);
            entry.looseSamplesInRow = loose.loose > 0u ? entry.looseSamplesInRow + 1u : 0u;
            if (loose.loose == 0u) return;
            auto& w = sOutfitHoldWindow;
            ++w.looseSamples;
            if (w.looseLines >= kMaxLooseLinesPerWindow || nowSec - entry.looseLogSec < kLooseLineGapSec) return;
            ++w.looseLines;
            entry.looseLogSec = nowSec;
            LL_INFOS("Firedodo") << "[D3D12AvatarLoose] frame=" << frame << " id=" << avatar.getID()
                << " sec=" << nowSec << " loose=" << loose.loose << " checked=" << loose.checked
                << " maxOffM=" << loose.maxOffsetM << " worst=" << loose.worstId << "@" << loose.worstPoint
                << " samplesInRow=" << entry.looseSamplesInRow << " distM=" << d.distMeters
                << " visible=" << (avatar.isVisible() ? 1 : 0) << " impostor=" << (avatar.isImpostor() ? 1 : 0)
                << " updatePeriod=" << avatar.getUpdatePeriod()
                << " fullyLoaded=" << (avatar.isFullyLoaded() ? 1 : 0)
                << " ageSec=" << avatar.debugGetExistenceTimeElapsedF32()
                << body::avatarNamesField(avatar) << LL_ENDL;
        }

        // Round 37: one body sample of a shown avatar. A [D3D12AvatarBody] line when its state
        // changes (a change back to fine only after a bad state was logged) and again while a bad
        // state lasts, within the limits above. was/wasSec: the state before a change and its time;
        // stateSec: the time in the current state on a repeated line.
        void sampleShownBody(OutfitHoldEntry& entry, const FrameAvatarDecisionEntry& d, U32 frame, double nowSec)
        {
            namespace body = firedodo_d3d12_avatar_body_diag;
            using firedodo_d3d12_avatar_outfit_hold::OutfitData;
            LLVOAvatar& avatar = *d.avatarp;
            const OutfitData data = worldOutfitData(avatar);
            body::BodySample b = body::sampleBody(avatar, data == OutfitData::Announced);
            body::BodyState bodyState = body::classifyBody(b);
            // Round 45: self-heal StaleHide (worn BOM face present while its classic body part is
            // still marked visible) immediately so classic Linden skin never pokes through a mesh body.
            // Check (b.visible & b.bakesOnMesh) directly so an avatar with an unrelated missing
            // attachment (AnnouncedMissing) still hides its classic body underneath worn BOM meshes.
            if ((b.visible & b.bakesOnMesh) != 0u &&
                avatar.getOverallAppearance() == LLVOAvatar::AOA_NORMAL)
            {
                avatar.updateMeshVisibility();
                b = body::sampleBody(avatar, data == OutfitData::Announced);
                bodyState = body::classifyBody(b);
            }
            auto& w = sOutfitHoldWindow;
            ++w.bodyByState[static_cast<std::size_t>(bodyState)];
            const U32 sig = static_cast<U32>(bodyState) | (b.visible << 4u) | (b.bakesOnMesh << 10u) | (b.opaqueBake << 16u);
            const bool changed = sig != entry.bodySig;
            const bool firstSample = entry.bodySig == ~0u;
            const body::BodyState previous = entry.bodyState;
            const double previousSec = firstSample ? 0.0 : nowSec - entry.bodySinceSec;
            if (changed)
            {
                entry.bodySig = sig;
                entry.bodyState = bodyState;
                entry.bodySinceSec = nowSec;
            }
            sampleLooseAttachments(entry, d, frame, nowSec); // Round 39
            const bool wanted = changed
                ? (bodyState != body::BodyState::Fine || entry.bodyLoggedBad)
                : (body::bodyStateRepeats(bodyState) && nowSec - entry.bodyLogSec >= kBodyRepeatSec);
            if (!wanted || w.bodyLines >= kMaxBodyLinesPerWindow || nowSec - entry.bodyLogSec < kBodyLineGapSec)
            {
                return;
            }
            ++w.bodyLines;
            entry.bodyLogSec = nowSec;
            entry.bodyLoggedBad = bodyState != body::BodyState::Fine;
            using namespace LLAvatarAppearanceDefines;
            const auto head = body::bakeShape(avatar, TEX_HEAD_BAKED);
            const auto upper = body::bakeShape(avatar, TEX_UPPER_BAKED);
            const auto lower = body::bakeShape(avatar, TEX_LOWER_BAKED);
            // Round 38: why announced attachments are missing, and the avatar's attachment kills.
            const body::MissingAttachmentReport missing =
                b.announcedMissing ? body::reportMissingAttachments(avatar) : body::MissingAttachmentReport{};
            for (std::size_t k = 0u; k < missing.byKind.size(); ++k) w.missingByKind[k] += missing.byKind[k];
            const auto kills = body::attachmentKillsOf(avatar.getID(), nowSec);
            const auto arrivals = body::attachmentArrivalsOf(avatar.getID()); // Round 39
            std::ostringstream missingWhy;
            for (std::size_t k = 0u; k < missing.byKind.size(); ++k) missingWhy << (k ? "/" : "") << missing.byKind[k];
            LL_INFOS("Firedodo") << "[D3D12AvatarBody] frame=" << frame << " id=" << avatar.getID()
                << " state=" << body::bodyStateName(bodyState)
                << " was=" << (changed && !firstSample ? body::bodyStateName(previous) : "-")
                << " wasSec=" << (changed ? previousSec : 0.0)
                << " stateSec=" << (changed ? 0.0 : nowSec - entry.bodySinceSec)
                << " distM=" << d.distMeters << " shownSec=" << nowSec - entry.releaseSec
                << " release=" << releaseName(entry.releaseKind) << " heldSec=" << entry.heldSec
                << " releaseReason=" << heldReasonName(entry.releaseReason)
                << std::hex << " visible=0x" << b.visible << " bakesOnMesh=0x" << b.bakesOnMesh
                << " opaqueBake=0x" << b.opaqueBake << std::dec
                << " roots=" << b.roots << " riggedRoots=" << b.riggedRoots
                << " simAttachments=" << avatar.mSimAttachments.size() << " outfit=" << outfitDataName(data)
                << " pendingMeshes=" << (avatar.hasPendingAttachedMeshes() ? 1 : 0)
                << " bakes=" << head.first << "x" << head.second << "/" << upper.first << "x" << upper.second << "/"
                << lower.first << "x" << lower.second
                // Round 38: by MissingAttachment (not-sent/killed/orphan/pending/dead/other-point/
                // other-avatar/unattached), the first four, and KillObject kills of its attachments.
                << " missing=" << missing.missing << " missingWhy=" << missingWhy.str()
                << " missingItems=" << (missing.items.empty() ? std::string("-") : missing.items)
                << " attKills=" << kills.first << " lastAttKillSec=" << kills.second
                // Round 39: seconds since start, the avatar's age, its attachment arrivals with the
                // ages at the first and the last, then its names (local log only).
                << " sec=" << nowSec << " ageSec=" << avatar.debugGetExistenceTimeElapsedF32()
                << " attArrived=" << arrivals.arrived << " attFirstAgeSec=" << arrivals.firstAgeSec
                << " attLastAgeSec=" << arrivals.lastAgeSec
                << body::avatarNamesField(avatar) << LL_ENDL;
        }

        bool isOutfitHoldCandidate(const FrameAvatarDecisionEntry& d)
        {
            return d.avLocalId && d.avatarp && !d.isSelf && !d.isInvisible && !d.isJellyDoll &&
                !d.avatarp->isDead() && !d.avatarp->isControlAvatar() &&
                d.overallAppearance == LLVOAvatar::AOA_NORMAL;
        }

        // Updates the holds on main-view frames and fills outfitHeld for every frame (mirrors, cube
        // snapshots and shadows of the same scene use the last main-view decision). Returns
        // whether any avatar is held.
        bool updateOutfitHolds(U32 frame, bool mainView, std::vector<U8>& outfitHeld)
        {
            namespace hold = firedodo_d3d12_avatar_outfit_hold;
            outfitHeld.assign(sRoFrameAvatarDecisions.size(), 0u);
            if (!firedodo_d3d12_avatar_generated_lod::activeThisFrame())
            {
                sOutfitHolds.clear();
                sOutfitHoldWindow = OutfitHoldWindow{};
                return false;
            }
            const double nowSec = LLFrameTimer::getElapsedSeconds();
            bool anyHeld = false;
            U32 heldCount = 0u;
            for (U32 i = 1u; i < outfitHeld.size(); ++i)
            {
                const auto& d = sRoFrameAvatarDecisions[i];
                if (!isOutfitHoldCandidate(d)) continue;
                const LLUUID& id = d.avatarp->getID();
                if (!mainView)
                {
                    const auto it = sOutfitHolds.find(id);
                    outfitHeld[i] = it != sOutfitHolds.end() && hold::isHidden(it->second.state) ? 1u : 0u;
                    anyHeld = anyHeld || outfitHeld[i];
                    continue;
                }
                auto& entry = sOutfitHolds[id];
                auto& state = entry.state;
                if (!state.seen || hold::hasLeft(state, nowSec, frame))
                {
                    const auto kept = std::move(state);
                    entry = OutfitHoldEntry{}; // Round 37: a new arrival starts a new record
                    entry.state = kept;
                }
                // Released avatars skip the outfit checks; they only refresh their last-seen time.
                const bool checkOutfit = !state.released || hold::hasLeft(state, nowSec, frame);
                const bool inView = !d.culledOffFrustum && !d.isCloudUnready;
                hold::HeldReason reason = hold::HeldReason::Cloud;
                bool dataComplete = false;
                bool completeSample = false;
                bool proxyCompleteOffscreen = false;
                if (checkOutfit && !d.isCloudUnready)
                {
                    // R146: A ready, emitting Animated Proxy bypasses stale 2D-baker
                    // lastObservedIncompleteMesh and sHeldAvatarMeshes (which skips proxies),
                    // preventing 30-67 s outfit-loading blackouts on visible club proxies.
                    const auto* pEntry = (d.useAnimatedProxy && d.hasReadyAnimatedProxy && d.avLocalId != 0u)
                        ? firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance()
                              .lookupOrCreateEntryMainThread(d.avLocalId, 0u, false)
                        : nullptr;
                    const bool proxyReadyEmitting =
                        pEntry != nullptr &&
                        pEntry->readyProxy != nullptr &&
                        pEntry->readyProxy->materialCount > 0u &&
                        d.emitted3DDrawCount > 0u;
                    const bool proxyAllowsRelease =
                        proxyReadyEmitting &&
                        (!pEntry->builtWithIncompleteVbos || pEntry->incompleteRebuildRetries >= 2u);
                    const auto* rec = sCrowdImpostorTracker.findPtr(d.uuidLo, d.uuidHi);
                    if (proxyAllowsRelease)
                    {
                        const auto data = worldOutfitData(*d.avatarp);
                        dataComplete = data == hold::OutfitData::Complete;
                        completeSample = inView;
                        reason = hold::heldReason(data, inView, completeSample);
                        if (data == hold::OutfitData::NoList && d.avatarp->mLastUpdateReceivedCOFVersion != -1)
                        {
                            entry.noListAfterAppearance = true;
                        }
                    }
                    else if ((proxyReadyEmitting &&
                              pEntry->lastCapturedAttachmentFaceCount > 0u &&
                              pEntry->incompleteRebuildRetries >= 1u) ||
                             (!inView &&
                              pEntry != nullptr &&
                              pEntry->readyProxy != nullptr &&
                              pEntry->readyProxy->materialCount > 0u &&
                              !pEntry->builtWithIncompleteVbos))
                    {
                        // R147: Speed up club arrival: release clothed emitting proxies after 1 post-load
                        // retry (needIncompleteUpgrade still refines in-place if any cold VBO later builds),
                        // and allow already-complete offscreen proxies to finish their hold so turning the
                        // camera reveals them on Frame 0 instead of timing out 45 s later in Offscreen.
                        const auto data = worldOutfitData(*d.avatarp);
                        dataComplete = data == hold::OutfitData::Complete;
                        proxyCompleteOffscreen = !inView && !pEntry->builtWithIncompleteVbos && dataComplete;
                        const bool effView = inView || proxyCompleteOffscreen;
                        completeSample = effView;
                        reason = hold::heldReason(data, effView, completeSample);
                        if (data == hold::OutfitData::NoList && d.avatarp->mLastUpdateReceivedCOFVersion != -1)
                        {
                            entry.noListAfterAppearance = true;
                        }
                    }
                    else if (!rec)
                    {
                        reason = hold::HeldReason::NoRecord;
                    }
                    else if (rec->lastObservedIncompleteMesh)
                    {
                        reason = hold::HeldReason::IncompleteMesh;
                    }
                    else if (firedodo_d3d12_avatar_generated_lod::isAwaitingGeneratedLevels(d.avLocalId, frame))
                    {
                        reason = hold::HeldReason::Levels;
                    }
                    else
                    {
                        const auto data = worldOutfitData(*d.avatarp);
                        dataComplete = data == hold::OutfitData::Complete;
                        completeSample = inView && hasCompleteMainAvatarSample(d.avLocalId, frame);
                        reason = hold::heldReason(data, inView, completeSample);
                        // The COF version stays VERSION_UNKNOWN (-1) until an appearance message
                        // has been processed; that message carries the attachment list.
                        if (data == hold::OutfitData::NoList && d.avatarp->mLastUpdateReceivedCOFVersion != -1)
                        {
                            entry.noListAfterAppearance = true;
                        }
                    }
                }
                // Round 37: the timeout clock waits while the avatar is a cloud.
                auto release =
                    hold::updateHold(state, nowSec, frame, dataComplete, inView, completeSample, d.isCloudUnready);
                if (release == hold::Release::None && proxyCompleteOffscreen && !state.released)
                {
                    state.released = true;
                    release = hold::Release::Complete;
                }
                if (release != hold::Release::None)
                {
                    auto& win = sOutfitHoldWindow;
                    const double heldSec = nowSec - state.firstSeenSec;
                    entry.releaseKind = release;
                    entry.releaseReason = reason;
                    entry.releaseSec = nowSec;
                    entry.heldSec = heldSec;
                    ++win.releases[static_cast<std::size_t>(release)];
                    win.heldSecSum += heldSec;
                    win.heldSecMax = std::max(win.heldSecMax, heldSec);
                    if (release == hold::Release::Timeout) ++win.timeoutByReason[static_cast<std::size_t>(reason)];
                    if (entry.noListAfterAppearance) ++win.noListAfterAppearance[static_cast<std::size_t>(release)];
                }
                if (hold::isHidden(state))
                {
                    outfitHeld[i] = 1u;
                    anyHeld = true;
                    ++heldCount;
                    ++sOutfitHoldWindow.heldByReason[static_cast<std::size_t>(reason)];
                }
                else if (state.released && release == hold::Release::None && inView && !d.isCloudUnready &&
                         (frame + d.avLocalId) % kBodySampleFrames == 0u)
                {
                    sampleShownBody(entry, d, frame, nowSec);
                }
            }
            if (!mainView) return anyHeld;
            auto& w = sOutfitHoldWindow;
            if (w.startFrame == 0u) w.startFrame = frame;
            w.heldFramesSum += heldCount;
            w.heldMax = std::max(w.heldMax, heldCount);
            if (frame - w.startFrame >= 300u)
            {
                const U32 released = w.releases[1] + w.releases[2] + w.releases[3];
                const double frames = static_cast<double>(frame - w.startFrame);
                // By HeldReason: cloud/noRecord/incompleteMesh/levels/announced/unbound/noList/
                // pendingMeshes/offscreen/noSample/settling.
                const auto joined = [](const auto& values, double scale) {
                    std::ostringstream os;
                    for (std::size_t r = 0u; r < values.size(); ++r)
                    {
                        os << (r ? "/" : "") << static_cast<double>(values[r]) * scale;
                    }
                    return os.str();
                };
                LL_INFOS("Firedodo") << "[D3D12OutfitHold] frame=" << frame << " frames=" << (frame - w.startFrame)
                    << " heldAvg=" << static_cast<double>(w.heldFramesSum) / frames
                    << " heldMax=" << w.heldMax << " heldNow=" << heldCount
                    << " releasedComplete=" << w.releases[1] << " releasedSettled=" << w.releases[2]
                    << " releasedTimeout=" << w.releases[3]
                    << " heldSecAvg=" << (released ? w.heldSecSum / released : 0.0)
                    << " heldSecMax=" << w.heldSecMax << " tracked=" << sOutfitHolds.size()
                    << " heldAvgByReason=" << joined(w.heldByReason, 1.0 / frames)
                    << " timeoutByReason=" << joined(w.timeoutByReason, 1.0)
                    << " noListAfterAppearance=" << w.noListAfterAppearance[1] << "/" << w.noListAfterAppearance[2]
                    << "/" << w.noListAfterAppearance[3]
                    // Round 37: body samples of shown avatars by state (fine/body-under-mesh/
                    // opaque-under-mesh/stale-hide/announced-missing), their lines, and findOrphans
                    // hide-flag refreshes (and those that changed a classic part).
                    << " bodyByState=" << joined(w.bodyByState, 1.0) << " bodyLines=" << w.bodyLines
                    << " orphanBodyRefreshes="
                    << firedodo_d3d12_avatar_body_diag::sOrphanBodyRefreshes.exchange(0u, std::memory_order_relaxed)
                    << " orphanBodyChanges="
                    << firedodo_d3d12_avatar_body_diag::sOrphanBodyRefreshChanges.exchange(0u, std::memory_order_relaxed)
                    // Round 38: the missing announced attachments of the body lines by why
                    // (not-sent/killed/orphan/pending/dead/other-point/other-avatar/unattached), and
                    // KillObject kills of other avatars' attachments.
                    << " missingWhy=" << joined(w.missingByKind, 1.0)
                    << " attachmentKills="
                    << firedodo_d3d12_avatar_body_diag::sAttachmentKillsWindow.exchange(0u, std::memory_order_relaxed)
                    // Round 39: body samples with a loose non-rigged attachment, and their lines.
                    << " looseSamples=" << w.looseSamples << " looseLines=" << w.looseLines
                    << LL_ENDL;
                std::erase_if(sOutfitHolds, [&](const auto& kv) { return hold::hasLeft(kv.second.state, nowSec, frame); });
                w = OutfitHoldWindow{};
                w.startFrame = frame;
            }
            return anyHeld;
        }

        // Hides every draw of a held avatar, its attached animesh included, in the main view,
        // mirrors and alpha (hideInMainCameraView) and in shadows (no-shadow flag).
        void hideOutfitHeldDraws(std::vector<D3D12NativeMeshDrawItem>& draws, const std::vector<U8>& outfitHeld)
        {
            const auto ownerOf = [&](U32 index) -> U32 {
                if (index == 0u || index >= sRoFrameAvatarDecisions.size()) return 0u;
                const auto* avatar = sRoFrameAvatarDecisions[index].avatarp;
                if (avatar && avatar->isControlAvatar())
                    return sRoFrameAttachmentOwners.findByAvatar(
                        static_cast<const LLControlAvatar*>(avatar)->getAttachedAvatar());
                return index;
            };
            for (auto& draw : draws)
            {
                if ((!draw.isDynamicShadowCaster && !draw.riggedAvatarId) || draw.isHudAttachment || !draw.indexCount)
                    continue;
                U32 index = draw.riggedAvatarId ? sRoFrameAttachmentOwners.findByAvatarLocalId(draw.riggedAvatarId) : 0u;
                if (!index && draw.drawId) index = sRoFrameAttachmentOwners.findByObjLocalId(draw.drawId);
                const U32 owner = ownerOf(index);
                if (owner && owner < outfitHeld.size() && outfitHeld[owner])
                {
                    draw.hideInMainCameraView = true;
                    draw.materialFlags |= kSceneRiggedNoShadowFlag;
                }
            }
        }

        struct AvatarLoadingHold
        {
            LLUUID id;
            U64 region = 0u;
            U32 lastFrame = 0u;
            U32 readySince = 0u;

            bool keepShowing(U32 frame, bool completeMesh) noexcept
            {
                if (!completeMesh) readySince = 0u;
                else if (readySince == 0u || frame - lastFrame > 1u) readySince = frame;
                lastFrame = frame;
                // A cold overflow seat and its rig work can last just one frame.
                // Let a materialized 3D outfit settle before replacing a visible marker.
                constexpr U32 kStableMeshFrames = 12u;
                return readySince == 0u || frame - readySince + 1u < kStableMeshFrames;
            }
        };

        struct AvatarRepresentationSample
        {
            LLUUID id;
            U64 region = 0;
            U32 local = 0, rank = 0;
            F32 cameraMeters = 0.f, agentMeters = -1.f;
            U32 atlasSlot = kFiredodoAvatarImpostorMaxSlots, atlasEpoch = 0;
            U32 loadingMarker = UINT32_MAX;
            U8 meshBuffers = 0;
            bool fullyLoaded = false; // Round 28c: LLVOAvatar::isFullyLoaded() at capture
            const char* reason = nullptr;
        };

        struct AvatarRepresentationFrame
        {
            U32 viewerFrame = 0;
            std::vector<AvatarRepresentationSample> avatars;
            struct Standby
            {
                U32 row;
                FiredodoAvatarImpostorBillboardItem marker;
            };
            std::vector<Standby> standby;
        };

        // The metadata travels with the same queue slot as the mesh and billboard
        // vectors. Synchronous rendering consumes the main thread's capture directly.
        thread_local AvatarRepresentationFrame sPreparedAvatarRepresentations;
        std::array<AvatarRepresentationFrame, 2> sPacketAvatarRepresentations;
        thread_local U32 sAvatarReasonFrame = 0;
        thread_local std::vector<const char*> sAvatarReasons;

        // Round 40: bounded one-shot InterestList recovery when multiple avatars remain stuck
        // with not-sent announced attachments (and zero KillObject kills) after region arrival.
        void evaluateInterestListRecovery(double nowSec)
        {
            if (gHeadlessClient || LLStartUp::getStartupState() < STATE_STARTED) return;
            static double sLastEvalSec = -1.0;
            if (sLastEvalSec >= 0.0 && (nowSec - sLastEvalSec) < 2.0) return;
            sLastEvalSec = nowSec;

            LLViewerRegion* regionp = gAgent.getRegion();
            const U64 regionHandle = regionp ? regionp->getHandle() : 0ull;
            const bool teleportActive = (gAgent.getTeleportState() != LLAgent::TELEPORT_NONE);
            const bool regionReady = regionp && regionp->isAlive() &&
                regionp->capabilitiesReceived() && !regionp->getCapability("InterestList").empty();

            static firedodo_network_arrival::InterestListAvatarQuotaTracker sAvatarQuota;
            sAvatarQuota.resetForRegion(regionHandle);

            U32 stuckAvatars = 0u;
            U32 totalMissingNotSent = 0u;
            U32 nakedZeroRootAvatars = 0u;
            U32 unriggedMissingAvatars = 0u;
            U32 eligibleNewNakedAvatars = 0u;
            std::array<std::uint64_t, 64u> eligibleKeys{};
            std::size_t eligibleKeyCount = 0u;
            if (regionReady && !teleportActive)
            {
                namespace body = firedodo_d3d12_avatar_body_diag;
                using firedodo_d3d12_avatar_outfit_hold::OutfitData;
                for (std::size_t i = 1u; i < sRoFrameAvatarDecisions.size(); ++i)
                {
                    const auto& d = sRoFrameAvatarDecisions[i];
                    if (!d.avatarp || d.isSelf || d.avatarp->isDead() || d.avatarp->isControlAvatar()) continue;
                    LLVOAvatar& av = *d.avatarp;
                    const F32 ageSec = av.debugGetExistenceTimeElapsedF32();
                    if (ageSec < firedodo_network_arrival::kInterestListMinAvatarAgeSec)
                    {
                        continue;
                    }
                    if (av.mSimAttachments.empty() || worldOutfitData(av) != OutfitData::Announced) continue;
                    if (body::attachmentKillsOf(av.getID(), nowSec).first != 0u) continue;
                    const auto report = body::reportMissingAttachments(av);
                    const U32 notSent =
                        report.byKind[static_cast<std::size_t>(body::MissingAttachment::NotSent)];
                    if (notSent >= firedodo_network_arrival::kInterestListMinMissingNotSentPerAvatar)
                    {
                        ++stuckAvatars;
                        totalMissingNotSent += notSent;
                    }
                    const U32 simCount = static_cast<U32>(av.mSimAttachments.size());
                    // Round 43/44: detect completely naked avatars (roots==0) and avatars with 0
                    // rigged mesh roots missing >=50% (>=3) of their server-announced attachments
                    // for >=25 s (catches late club teleports that received a few non-rigged roots
                    // but zero rigged 3D body parts).
                    if (ageSec >= firedodo_network_arrival::kInterestListMinNakedAvatarAgeSec &&
                        simCount >= firedodo_network_arrival::kInterestListMinNakedSimAttachments &&
                        notSent >= firedodo_network_arrival::kInterestListMinNakedSimAttachments &&
                        (notSent * 2u >= simCount))
                    {
                        const bool allNotSent = (notSent >= simCount);
                        const auto bodySample = body::sampleBody(av, true);
                        const bool isZeroRoot = allNotSent && body::sampleBody(av, true).roots == 0u;
                        if (isZeroRoot)
                        {
                            ++nakedZeroRootAvatars;
                        }
                        if (bodySample.riggedRoots == 0u)
                        {
                            ++unriggedMissingAvatars;
                            std::uint64_t lo = 0u;
                            std::uint64_t hi = 0u;
                            std::memcpy(&lo, av.getID().mData, sizeof(lo));
                            std::memcpy(&hi, av.getID().mData + sizeof(lo), sizeof(hi));
                            std::uint64_t avKey = lo ^ (hi * 0x9E3779B97F4A7C15ull);
                            if (avKey == 0u) avKey = 1u;
                            if (sAvatarQuota.isAvatarEligible(avKey))
                            {
                                ++eligibleNewNakedAvatars;
                                if (eligibleKeyCount < eligibleKeys.size())
                                {
                                    eligibleKeys[eligibleKeyCount++] = avKey;
                                }
                            }
                            else if (isZeroRoot && !d.culledOffFrustum && d.distMeters <= 12.0f && ageSec >= 60.0f)
                            {
                                // Paket C: If a completely zero-root avatar spent its initial arrival quota
                                // while far away/off-frustum during the club storm and is still naked once
                                // zoomed within 12 m in view, allow bounded close-range recovery attempts
                                // while the camera actually points at them (gated by 75s cooldown + cap 24).
                                std::uint64_t nearKey = avKey ^ 0x4E4541525F524543ull;
                                if (nearKey == 0u) nearKey = 2u;
                                if (sAvatarQuota.isAvatarEligible(nearKey))
                                {
                                    ++eligibleNewNakedAvatars;
                                    if (eligibleKeyCount < eligibleKeys.size())
                                    {
                                        eligibleKeys[eligibleKeyCount++] = nearKey;
                                    }
                                }
                            }
                        }
                    }
                }
            }

            static firedodo_network_arrival::InterestListRecoveryController sRecovery;
            const firedodo_network_arrival::InterestListRecoveryObservation obs{
                regionHandle, nowSec, teleportActive, regionReady, stuckAvatars, totalMissingNotSent,
                nakedZeroRootAvatars, true, eligibleNewNakedAvatars};
            const auto action = sRecovery.evaluate(obs, firedodo_network_arrival::autoResetInterestListEnabled());
            if (action == firedodo_network_arrival::InterestListRecoveryAction::ResetInterestList && regionp)
            {
                sAvatarQuota.recordResetForAvatars(eligibleKeys.data(), eligibleKeyCount);
                regionp->resetInterestList();
                LL_INFOS("Firedodo") << "[FiredodoInterestListRecovery] action=reset regionHandle=" << regionHandle
                    << " attempt=" << sRecovery.resetsSentForRegion()
                    << "/" << firedodo_network_arrival::kInterestListHardSafetyCapPerRegion
                    << " elapsedSec=" << sRecovery.elapsedSinceArrivalSec(nowSec)
                    << " stuckAvatars=" << stuckAvatars
                    << " nakedAvatars=" << unriggedMissingAvatars
                    << " zeroRoot=" << nakedZeroRootAvatars
                    << " eligibleNew=" << eligibleNewNakedAvatars
                    << " totalMissingNotSent=" << totalMissingNotSent << LL_ENDL;
            }
            else if (action == firedodo_network_arrival::InterestListRecoveryAction::LogFollowup)
            {
                LL_INFOS("Firedodo") << "[FiredodoInterestListRecovery] action=followup regionHandle=" << regionHandle
                    << " attempt=" << sRecovery.resetsSentForRegion()
                    << "/" << firedodo_network_arrival::kInterestListHardSafetyCapPerRegion
                    << " elapsedSec=" << sRecovery.elapsedSinceArrivalSec(nowSec)
                    << " stuckBefore=" << sRecovery.stuckAtReset()
                    << " stuckNow=" << stuckAvatars
                    << " nakedBefore=" << sRecovery.nakedAtReset()
                    << " nakedNow=" << unriggedMissingAvatars
                    << " eligibleNew=" << eligibleNewNakedAvatars
                    << " missingBefore=" << sRecovery.missingAtReset()
                    << " missingNow=" << totalMissingNotSent << LL_ENDL;
            }
        }

        U32 captureAvatarRepresentations(U32 frame, bool mainView,
                                          std::vector<D3D12NativeMeshDrawItem>& draws,
                                          std::vector<FiredodoAvatarImpostorBillboardItem>& billboards)
        {
            auto& out = sPreparedAvatarRepresentations;
            out.viewerFrame = mainView ? frame : 0u;
            out.avatars.clear();
            out.standby.clear();
            static thread_local std::vector<U8> outfitHeld;
            if (updateOutfitHolds(frame, mainView, outfitHeld)) hideOutfitHeldDraws(draws, outfitHeld);
            if (!mainView) return 0u;
            evaluateInterestListRecovery(LLFrameTimer::getElapsedSeconds());
            static thread_local std::unordered_map<U32, AvatarLoadingHold> holds;
            if (sRoFrameAvatarDecisions.size() <= 1u)
            {
                holds.clear();
                return 0u;
            }
            const auto outfitBillboardCount = billboards.size();

            static thread_local std::vector<U8> meshBuffers;
            static thread_local std::vector<U32> avatarOwners;
            static thread_local std::vector<U8> deferMeshBehindMarker;
            meshBuffers.assign(sRoFrameAvatarDecisions.size(), 0u);
            avatarOwners.resize(sRoFrameAvatarDecisions.size());
            deferMeshBehindMarker.assign(sRoFrameAvatarDecisions.size(), 0u);
            for (U32 i = 0u; i < avatarOwners.size(); ++i)
            {
                const auto* avatar = sRoFrameAvatarDecisions[i].avatarp;
                avatarOwners[i] = avatar && avatar->isControlAvatar()
                    ? sRoFrameAttachmentOwners.findByAvatar(static_cast<const LLControlAvatar*>(avatar)->getAttachedAvatar())
                    : i;
            }
            const auto mainDrawOwner = [&](const D3D12NativeMeshDrawItem& draw) -> U32 {
                if ((!draw.isDynamicShadowCaster && !draw.riggedAvatarId) || draw.hideInMainCameraView ||
                    draw.isHudAttachment || !draw.indexCount) return 0u;
                U32 owner = draw.riggedAvatarId ? sRoFrameAttachmentOwners.findByAvatarLocalId(draw.riggedAvatarId) : 0u;
                if (!owner && draw.drawId) owner = sRoFrameAttachmentOwners.findByObjLocalId(draw.drawId);
                return owner < avatarOwners.size() ? avatarOwners[owner] : 0u;
            };
            for (const auto& draw : draws)
            {
                const auto owner = mainDrawOwner(draw);
                if (owner && owner < meshBuffers.size())
                    meshBuffers[owner] |= (draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) ? 4u : draw.useStaticArena ? 2u : 1u;
            }
            std::array<U32, kFiredodoAvatarImpostorMaxSlots> packetEpochs{};
            for (const auto& bb : billboards)
                if (bb.atlasSlot < packetEpochs.size()) packetEpochs[bb.atlasSlot] = bb.bakeEpoch;
            bool deferredAnyDraw = false;
            const bool emitLoadingCrystals =
                firedodo_d3d12_hybrid_impostor::shouldEmitAvatarLoadingCrystal(
                    !gHeadlessClient,
                    firedodo_d3d12_hybrid_impostor::interactiveLoadingCrystalsEnabled());
            const bool loadingHoldEnabled = emitLoadingCrystals &&
                firedodoIsNativeD3D12ZeroGlModeActive() && bindlessSceneTrialEnabled() &&
                sFas17SceneTelemetry.limitNonImpostorsActive.load(std::memory_order_relaxed) != 0u;
            for (U32 i = 1u; i < meshBuffers.size(); ++i)
            {
                const auto& d = sRoFrameAvatarDecisions[i];
                if (!d.avLocalId || !d.avatarp || d.isSelf || d.isInvisible || d.culledOffFrustum ||
                    d.avatarp->isDead() || d.avatarp->isControlAvatar()) continue;
                auto& row = out.avatars.emplace_back();
                row.id = d.avatarp->getID();
                if (const auto* region = d.avatarp->getRegion()) row.region = region->getHandle();
                row.local = d.avLocalId;
                row.rank = d.crowdRank;
                row.cameraMeters = d.distMeters;
                row.agentMeters = d.hasSelfAnchor ? std::sqrt(d.selfDistSq) : -1.f;
                row.meshBuffers = meshBuffers[i];
                row.fullyLoaded = d.avatarp->isFullyLoaded();
                if (d.impostorAtlasEpoch && d.impostorAtlasSlot < packetEpochs.size() &&
                    packetEpochs[d.impostorAtlasSlot] == d.impostorAtlasEpoch)
                {
                    row.atlasSlot = d.impostorAtlasSlot;
                    row.atlasEpoch = d.impostorAtlasEpoch;
                }
                row.reason = sAvatarReasonFrame == frame && i < sAvatarReasons.size() ? sAvatarReasons[i] : nullptr;
                if (!row.reason && d.isJellyDoll) row.reason = "complexity";
                if (!row.reason && d.isCloudUnready) row.reason = "appearance-loading";
                if (outfitHeld[i])
                {
                    // Round 28b: hidden until its outfit has loaded; no loading marker.
                    if (!d.isCloudUnready) row.reason = "outfit-loading";
                    continue;
                }
                if (!d.isJellyDoll && !d.isCloudUnready &&
                    d.overallAppearance == LLVOAvatar::AOA_NORMAL && gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_AVATAR))
                {
                    const auto* rec = sCrowdImpostorTracker.findPtr(d.uuidLo, d.uuidHi);
                    if (!emitLoadingCrystals)
                    {
                        if (rec && rec->wasImpostorMode && !row.atlasEpoch && !row.meshBuffers)
                        {
                            firedodo_d3d12_hybrid_impostor::sHybridTelemetry.loadingCrystalsSuppressed.fetch_add(
                                1u, std::memory_order_relaxed);
                            if (!row.reason)
                            {
                                row.reason = d.inUploadCapBackoff ? "upload-backoff" :
                                    rec->rejectedIncompleteMesh ? "attachments-loading" :
                                    rec->rejectedIncompleteTextures ? "textures-loading" : "first-impostor-pending";
                            }
                        }
                        continue;
                    }
                    auto hold = holds.find(row.local);
                    if (hold != holds.end() && (hold->second.id != row.id || hold->second.region != row.region ||
                        frame - hold->second.lastFrame > 1u || d.selfProximityFloorExempt || row.atlasEpoch ||
                        !loadingHoldEnabled))
                    {
                        holds.erase(hold);
                        hold = holds.end();
                    }
                    if (!rec || (!rec->wasImpostorMode && hold == holds.end())) continue;
                    const auto* camera = LLViewerCamera::getInstance();
                    const LLVector3 center(d.renderCenterWorld.data());
                    const F32 markerFrustumRadius = std::clamp(std::max(d.halfWidth, d.halfHeight), 0.75f, 2.5f);
                    if (!camera || !camera->sphereInFrustum(center, markerFrustumRadius) || !hasVisibleAvatarLoadingSurface(*d.avatarp))
                        continue;
                    FiredodoAvatarImpostorBillboardItem marker{};
                    // Procedural card. Epoch zero never owns or samples an atlas tile.
                    marker.atlasSlot = d.avLocalId;
                    marker.bakeEpoch = 0u;
                    marker.flags = 1u << 3u;
                    marker.halfWidth = 0.26f;
                    marker.halfHeight = 0.42f;
                    std::copy(d.renderCenterWorld.begin(), d.renderCenterWorld.end(), marker.centerWorld);
                    std::copy(d.prevCenterWorld.begin(), d.prevCenterWorld.end(), marker.prevCenterWorld);
                    if (hold != holds.end() &&
                        !hold->second.keepShowing(frame, row.meshBuffers && hasCompleteMainAvatarSample(row.local, frame)))
                    {
                        holds.erase(hold);
                        hold = holds.end();
                    }
                    if (row.atlasEpoch || (row.meshBuffers && hold == holds.end()))
                    {
                        out.standby.push_back({static_cast<U32>(out.avatars.size() - 1u), marker});
                    }
                    else
                    {
                        if (!d.selfProximityFloorExempt && loadingHoldEnabled && hold == holds.end())
                            holds.try_emplace(row.local, AvatarLoadingHold{row.id, row.region, frame});
                        if (row.meshBuffers)
                        {
                            row.meshBuffers = 0u;
                            deferMeshBehindMarker[i] = 1u;
                            deferredAnyDraw = true;
                            row.reason = "waiting-for-stable-3d";
                        }
                        row.loadingMarker = static_cast<U32>(billboards.size());
                        billboards.push_back(marker);
                        if (!row.reason) row.reason = d.inUploadCapBackoff ? "upload-backoff" :
                            rec->rejectedIncompleteMesh ? "attachments-loading" :
                            rec->rejectedIncompleteTextures ? "textures-loading" : "first-impostor-pending";
                    }
                }
            }
            if (deferredAnyDraw)
            {
                for (auto& draw : draws)
                {
                    if (deferMeshBehindMarker[mainDrawOwner(draw)]) draw.hideInMainCameraView = true;
                }
            }
            std::erase_if(holds, [frame](const auto& item) { return item.second.lastFrame != frame; });
            return static_cast<U32>(billboards.size() - outfitBillboardCount);
        }

        // Round 28c: avatars in view that draw nothing (representation "none"). In the Round 28b club
        // test a few loaded avatars stayed invisible for 25-69 s without a logged reason: only
        // transitions are logged, and entering the view as "none" after a cull is not one. A spell
        // is one avatar drawing nothing on consecutive submitted frames. [D3D12AvatarInvisible]
        // every kInvisibleWindowFrames submitted frames: rows in view and rows drawing nothing
        // (averages per frame), those rows by reason, and ended and open spells by length.
        // Serialized by the recorder's renderFrameMutex, like logSubmittedAvatarRepresentations.
        constexpr U32 kInvisibleWindowFrames = 600u;
        constexpr double kLongInvisibleSec = 10.0;

        struct InvisibleSpell
        {
            U32 lastFrame = 0u;
            double startSec = 0.0;
            const char* reason = nullptr; // the latest
            bool loaded = false;          // fully loaded on any frame of the spell
        };

        struct InvisibleSpellRecord
        {
            double sec = 0.0;
            const char* reason = nullptr;
            const char* end = nullptr; // the representation that ended it, or "left-view"
            bool loaded = false;
            LLUUID id;
        };

        struct InvisibleWindow
        {
            U32 frames = 0u;
            U64 rows = 0u;
            U64 noneRows = 0u;
            U64 noneLoadedRows = 0u;
            std::vector<std::pair<const char*, U64>> noneByReason;
            U32 spellsEnded = 0u;
            U32 spellsOver10s = 0u;
            U32 loadedSpellsOver10s = 0u;
            InvisibleSpellRecord longest;
        };

        std::unordered_map<LLUUID, InvisibleSpell> sInvisibleSpells;
        InvisibleWindow sInvisibleWindow;

        void endInvisibleSpell(const LLUUID& id, const InvisibleSpell& spell, const char* end, double nowSec)
        {
            auto& w = sInvisibleWindow;
            const double sec = std::max(0.0, nowSec - spell.startSec);
            ++w.spellsEnded;
            if (sec > kLongInvisibleSec)
            {
                ++w.spellsOver10s;
                if (spell.loaded) ++w.loadedSpellsOver10s;
            }
            if (sec > w.longest.sec) w.longest = InvisibleSpellRecord{sec, spell.reason, end, spell.loaded, id};
        }

        void noteInvisibleRow(const AvatarRepresentationSample& row, U8 representation, const char* endName,
                              const char* reason, U32 frame, double nowSec)
        {
            auto& w = sInvisibleWindow;
            ++w.rows;
            const auto it = sInvisibleSpells.find(row.id);
            if (representation != 0u)
            {
                if (it != sInvisibleSpells.end())
                {
                    endInvisibleSpell(row.id, it->second, endName, nowSec);
                    sInvisibleSpells.erase(it);
                }
                return;
            }
            ++w.noneRows;
            if (row.fullyLoaded) ++w.noneLoadedRows;
            const auto byReason = std::find_if(w.noneByReason.begin(), w.noneByReason.end(),
                [reason](const auto& entry) { return std::strcmp(entry.first, reason) == 0; });
            if (byReason != w.noneByReason.end()) ++byReason->second;
            else w.noneByReason.emplace_back(reason, 1u);
            auto& spell = it != sInvisibleSpells.end() ? it->second : sInvisibleSpells[row.id];
            if (spell.lastFrame == 0u) spell.startSec = nowSec;
            spell.lastFrame = frame;
            spell.reason = reason;
            spell.loaded = spell.loaded || row.fullyLoaded;
        }

        void finishInvisibleFrame(U32 frame, double nowSec)
        {
            for (auto it = sInvisibleSpells.begin(); it != sInvisibleSpells.end();)
            {
                if (it->second.lastFrame != frame)
                {
                    endInvisibleSpell(it->first, it->second, "left-view", nowSec);
                    it = sInvisibleSpells.erase(it);
                }
                else
                {
                    ++it;
                }
            }
            auto& w = sInvisibleWindow;
            if (++w.frames < kInvisibleWindowFrames) return;
            U32 openOver10s = 0u;
            U32 openLoadedOver10s = 0u;
            InvisibleSpellRecord open;
            for (const auto& [id, spell] : sInvisibleSpells)
            {
                const double sec = std::max(0.0, nowSec - spell.startSec);
                if (sec > kLongInvisibleSec)
                {
                    ++openOver10s;
                    if (spell.loaded) ++openLoadedOver10s;
                }
                if (sec > open.sec) open = InvisibleSpellRecord{sec, spell.reason, "open", spell.loaded, id};
            }
            const double frames = static_cast<double>(w.frames);
            std::ostringstream byReason;
            for (std::size_t r = 0u; r < w.noneByReason.size(); ++r)
            {
                byReason << (r ? "," : "") << w.noneByReason[r].first << ":"
                         << static_cast<double>(w.noneByReason[r].second) / frames;
            }
            const auto reasonOf = [](const InvisibleSpellRecord& s) { return s.reason ? s.reason : "-"; };
            LL_INFOS("Firedodo") << "[D3D12AvatarInvisible] frame=" << frame << " frames=" << w.frames
                << " inViewAvg=" << static_cast<double>(w.rows) / frames
                << " noneAvg=" << static_cast<double>(w.noneRows) / frames
                << " noneLoadedAvg=" << static_cast<double>(w.noneLoadedRows) / frames
                << " noneByReason=" << (w.noneByReason.empty() ? std::string("-") : byReason.str())
                << " spellsEnded=" << w.spellsEnded << " over10s=" << w.spellsOver10s
                << " loadedOver10s=" << w.loadedSpellsOver10s
                << " longestSec=" << w.longest.sec << " longestReason=" << reasonOf(w.longest)
                << " longestEnd=" << (w.longest.end ? w.longest.end : "-")
                << " longestLoaded=" << (w.longest.loaded ? 1 : 0) << " longestUuid=" << w.longest.id
                << " open=" << sInvisibleSpells.size() << " openOver10s=" << openOver10s
                << " openLoadedOver10s=" << openLoadedOver10s << " openLongestSec=" << open.sec
                << " openLongestReason=" << reasonOf(open) << " openLongestLoaded=" << (open.loaded ? 1 : 0)
                << " openLongestUuid=" << open.id << LL_ENDL;
            w = InvisibleWindow{};
        }
    }

    void noteAvatarRepresentationReason(U32 decisionIndex, U32 frame, const char* reason)
    {
        if (sAvatarReasonFrame != frame || sAvatarReasons.size() != sRoFrameAvatarDecisions.size())
        {
            sAvatarReasonFrame = frame;
            sAvatarReasons.assign(sRoFrameAvatarDecisions.size(), nullptr);
        }
        if (decisionIndex < sAvatarReasons.size()) sAvatarReasons[decisionIndex] = reason;
    }

    void sealAvatarRepresentationFrame(U32 slot)
    {
        std::swap(sPacketAvatarRepresentations[slot], sPreparedAvatarRepresentations);
        sPreparedAvatarRepresentations.viewerFrame = 0u;
    }

    // Resource availability can change between harvest and recording. Keep
    // standby metadata in the same queue slot and draw only when *both* real
    // representations failed the recorder's resource/physical epoch checks.
    void selectLateAvatarLoadingMarkers(U32 frame, S32 packetSlot, U8 readyBuffers, const U32* billboardEpochs,
                                        U32 packetCount, std::vector<FiredodoAvatarImpostorBillboardItem>& selected)
    {
        selected.clear();
        auto& capture = packetSlot < 0 ? sPreparedAvatarRepresentations : sPacketAvatarRepresentations[packetSlot];
        if (!frame || capture.viewerFrame != frame) return;
        for (const auto& standby : capture.standby)
        {
            auto& row = capture.avatars[standby.row];
            row.loadingMarker = UINT32_MAX;
            if ((row.meshBuffers & readyBuffers) || (row.atlasEpoch && billboardEpochs[row.atlasSlot] == row.atlasEpoch)) continue;
            row.loadingMarker = packetCount + static_cast<U32>(selected.size());
            selected.push_back(standby.marker);
        }
    }

    void logSubmittedAvatarRepresentations(U32 frame, U64 serial, S32 packetSlot, U8 readyBuffers, const U32* billboardEpochs)
    {
        const auto& capture = packetSlot < 0 ? sPreparedAvatarRepresentations : sPacketAvatarRepresentations[packetSlot];
        if (!frame || capture.viewerFrame != frame) return;
        struct Previous
        {
            U64 region;
            U32 local, frame;
            U8 representation;
        };
        // Serialized by the recorder's renderFrameMutex, including synchronous presents.
        static std::unordered_map<LLUUID, Previous> previous;
        static constexpr const char* names[] = {"none", "3d", "impostor", "mixed", "loading"};
        const double nowSec = LLFrameTimer::getElapsedSeconds();
        for (const auto& row : capture.avatars)
        {
            const bool mesh = (row.meshBuffers & readyBuffers) != 0u;
            const bool billboard = row.atlasEpoch && billboardEpochs && billboardEpochs[row.atlasSlot] == row.atlasEpoch;
            const bool loading = row.loadingMarker != UINT32_MAX && billboardEpochs &&
                firedodo_d3d12_cutover::recordedAvatarLoadingMarker(row.loadingMarker);
            const U8 representation = loading ? 4u : static_cast<U8>((mesh ? 1u : 0u) | (billboard ? 2u : 0u));
            const Previous next{row.region, row.local, frame, representation};
            auto [it, first] = previous.try_emplace(row.id, next);
            const auto& old = it->second;
            const bool entering = first || old.region != row.region || old.local != row.local;
            const char* reason = row.reason;
            if (!billboard && row.atlasEpoch) reason = "atlas-unavailable";
            else if (!mesh && row.meshBuffers) reason = "mesh-buffer-unavailable";
            if (!reason) reason = billboard ? "impostor-policy" : mesh ? "3d-ready" : "no-main-draw";
            noteInvisibleRow(row, representation, names[representation], reason, frame, nowSec);
            if ((entering && (loading || !representation)) || (!entering && old.representation != representation))
            {
                LL_INFOS("Firedodo") << "[D3D12AvatarRepresentation] frame=" << frame << " region=" << row.region
                    << " local=" << row.local << " from=" << (entering ? "unseen" : names[old.representation]) << " to=" << names[representation]
                    << " reason=" << reason << " cameraM=" << row.cameraMeters << " agentM=" << row.agentMeters
                    << " rank=" << row.rank << " uuid=" << row.id << " serial=" << serial << LL_ENDL;
            }
            it->second = next;
        }
        std::erase_if(previous, [frame](const auto& entry) { return entry.second.frame != frame; });
        finishInvisibleFrame(frame, nowSec);
    }

    thread_local std::vector<firedodo_d3d12_cutover::FiredodoGpuRegionWaterEntry> sFrameRegionWaterEntries;
    thread_local float sFrameHomeWaterZ = 20.0f;
    thread_local bool sFrameCameraInsideWaterExclusion = false;
    thread_local std::vector<std::size_t> sPlanarMirrorCandidateIndices;
    thread_local std::vector<FrameTrackedVelocityDraw> sFrameTrackedVelocityDraws;
    thread_local std::vector<const F32*> sStaticRegionRenderMatPtrs;
    thread_local std::unordered_set<const F32*> sFrameMovingMatPtrs;
    thread_local U32 sLastWinningMirrorLocalId = 0u;
    thread_local U32 sFrameVisibleAlphaMaskMarkedCount = 0u;
    thread_local U32 sFrameNeighborAlphaBoostedCount = 0u;
    thread_local U32 sFrameClassicLindenTreesCount = 0u;
    thread_local U32 sFrameGpuTexMatrixDrawsCount = 0u;
    thread_local U32 sFrameParticleDynDrawsCount = 0u;
    thread_local U64 sFrameParticleDynBytesCount = 0u;
    thread_local U32 sFramePreWaterAlphaCount = 0u;
    thread_local U32 sFramePostWaterAlphaCount = 0u;
    thread_local U32 sFramePreWaterBodyDepthCount = 0u;
    thread_local U32 sFrameStraddlingWaterAlphaCount = 0u;
    thread_local U32 sFrameWaterRegionDiscontinuitiesCount = 0u;
    FiredodoRetainedSceneDiagCounters sRetainedSceneDiag;
    std::unordered_map<std::uint64_t, Step2bFastReplayCacheEntry> sStep2bFastReplayCache;
    std::atomic<std::uint64_t> sStaticWorldVolumeOctreeEpoch{1u};
    std::atomic<std::uint64_t> sStaticWorldRetainedInvalidationsTotal{0u};
    std::atomic<std::uint32_t> sP23Step2bRiggedFastReplayHitsLastFrame{0u};
    thread_local FiredodoFinalWorldGroupsRoute sFinalWorldGroupsRoute;
    thread_local bool sFinalWorldGroupsRouteComplete = false;
    thread_local const LLSpatialGroup* sFinalWorldGroupWitness = nullptr;
    thread_local FiredodoLocalProbeSeedProof* sLocalProbeSeedProof = nullptr;
    thread_local FiredodoAvatarRezThresholdProbe* sAvatarRezThresholdProbe = nullptr;
    thread_local FiredodoFailedGltfGroupsProbe* sFailedGltfGroupsProbe = nullptr;
    thread_local FiredodoStep2bVisibilityProbe* sStep2bVisibilityProbe = nullptr;
    thread_local FiredodoWorldDrawInputProof* sWorldDrawInputProof = nullptr;
    thread_local FiredodoWorldGroupPassProbe* sWorldGroupPassProbe = nullptr;
    thread_local FiredodoWorldHiddenHighlightProof* sWorldHiddenHighlightProof = nullptr;
    thread_local FiredodoRiggedAlphaHighlightProof* sRiggedAlphaHighlightProof = nullptr;
    thread_local FiredodoWorldBeaconFaceProbe* sWorldBeaconFaceProbe = nullptr;
    thread_local U32 sActive3DCrowdCountThisFrame = 0u;
    thread_local FiredodoFlatStampMap<const LLVOAvatar*, U32, 1024u> sAvatarLastLiveRiggedFrame;
    std::atomic<std::uint64_t> sP23ThrottledPaletteUpdatesSkippedTotal{0u};
    std::mutex sRetainedSpatialGroupMutex;
    std::unordered_map<const LLSpatialGroup*, RetainedSpatialGroupCacheEntry> sRetainedSpatialGroupCache;
    std::unordered_map<std::uint64_t, std::vector<const LLSpatialGroup*>> sVboSerialToRetainedSgs;
    std::unordered_set<const LLSpatialGroup*> sInvalidatedSpatialGroupsSinceLastFrame;
    std::vector<std::uint64_t> sPendingRetiredStaticSliceKeys;
    std::vector<PendingInvalidatedVboSerial> sPendingInvalidatedVboSerials;
    // Paket F: Guaranteed by C++ reverse-order TU destruction to run BEFORE
    // sInvalidatedSpatialGroupsSinceLastFrame / sRetainedSpatialGroupCache / sRetainedSpatialGroupMutex
    // are torn down during process exit, preventing late ~LLSpatialGroup() shutdown crashes.
    std::atomic<bool> sRetainedSpatialGroupGlobalsDestroyed{false};
    struct RetainedSpatialGroupGlobalsLifetimeGuard
    {
        ~RetainedSpatialGroupGlobalsLifetimeGuard() noexcept
        {
            sRetainedSpatialGroupGlobalsDestroyed.store(true, std::memory_order_release);
        }
    };
    RetainedSpatialGroupGlobalsLifetimeGuard sRetainedSpatialGroupGlobalsLifetimeGuard{};
} // namespace firedodo_d3d12_scene

namespace
{
    using firedodo_d3d12_scene::sFrameRegionWaterEntries;
    using firedodo_d3d12_scene::sFrameHomeWaterZ;
    using firedodo_d3d12_scene::sFrameCameraInsideWaterExclusion;
    using firedodo_d3d12_scene::sPlanarMirrorCandidateIndices;
    using firedodo_d3d12_scene::sFrameTrackedVelocityDraws;
    using firedodo_d3d12_scene::sStaticRegionRenderMatPtrs;
    using firedodo_d3d12_scene::sFrameMovingMatPtrs;
    using firedodo_d3d12_scene::sLastWinningMirrorLocalId;
    using firedodo_d3d12_scene::sFrameVisibleAlphaMaskMarkedCount;
    using firedodo_d3d12_scene::sFrameNeighborAlphaBoostedCount;
    using firedodo_d3d12_scene::sFrameClassicLindenTreesCount;
    using firedodo_d3d12_scene::sFrameGpuTexMatrixDrawsCount;
    using firedodo_d3d12_scene::sFrameParticleDynDrawsCount;
    using firedodo_d3d12_scene::sFrameParticleDynBytesCount;
    using firedodo_d3d12_scene::sFramePreWaterAlphaCount;
    using firedodo_d3d12_scene::sFramePostWaterAlphaCount;
    using firedodo_d3d12_scene::sFramePreWaterBodyDepthCount;
    using firedodo_d3d12_scene::sFrameStraddlingWaterAlphaCount;
    using firedodo_d3d12_scene::sFrameWaterRegionDiscontinuitiesCount;
    using firedodo_d3d12_scene::sRetainedSceneDiag;
    using firedodo_d3d12_scene::sStep2bFastReplayCache;
    using firedodo_d3d12_scene::sStaticWorldVolumeOctreeEpoch;
    using firedodo_d3d12_scene::sStaticWorldRetainedInvalidationsTotal;
    using firedodo_d3d12_scene::sP23Step2bRiggedFastReplayHitsLastFrame;
    using firedodo_d3d12_scene::sLocalProbeSeedProof;
    using firedodo_d3d12_scene::sAvatarRezThresholdProbe;
    using firedodo_d3d12_scene::sFailedGltfGroupsProbe;
    using firedodo_d3d12_scene::sStep2bVisibilityProbe;
    using firedodo_d3d12_scene::sWorldDrawInputProof;
    using firedodo_d3d12_scene::sWorldGroupPassProbe;
    using firedodo_d3d12_scene::sWorldHiddenHighlightProof;
    using firedodo_d3d12_scene::sRiggedAlphaHighlightProof;
    using firedodo_d3d12_scene::sWorldBeaconFaceProbe;
    using firedodo_d3d12_scene::sFinalWorldGroupsRoute;
    using firedodo_d3d12_scene::sFinalWorldGroupsRouteComplete;
    using firedodo_d3d12_scene::sFinalWorldGroupWitness;
    using firedodo_d3d12_scene::sActive3DCrowdCountThisFrame;
    using firedodo_d3d12_scene::sAvatarLastLiveRiggedFrame;
    using firedodo_d3d12_scene::sP23ThrottledPaletteUpdatesSkippedTotal;
    using firedodo_d3d12_scene::sRetainedSpatialGroupMutex;
    using firedodo_d3d12_scene::sRetainedSpatialGroupCache;
    using firedodo_d3d12_scene::sVboSerialToRetainedSgs;
    using firedodo_d3d12_scene::sInvalidatedSpatialGroupsSinceLastFrame;
    using firedodo_d3d12_scene::sPendingRetiredStaticSliceKeys;
    using firedodo_d3d12_scene::sPendingInvalidatedVboSerials;
    using firedodo_d3d12_scene::RetainedSpatialGroupDrawEntry;
    using firedodo_d3d12_scene::RetainedSpatialGroupDrawableStamp;
    using firedodo_d3d12_scene::RetainedSpatialGroupTemplateDraw;
    using firedodo_d3d12_scene::RetainedInvisibleVbMark;
    using firedodo_d3d12_scene::RetainedSpatialGroupUniqueTexRef;
    using firedodo_d3d12_scene::RetainedSpatialGroupCacheEntry;
    using firedodo_d3d12_scene::PendingInvalidatedVboSerial;
    using firedodo_d3d12_scene::FiredodoRetainedSpatialSceneDiagWire;
    using firedodo_d3d12_scene::Step2bFastReplayCacheEntry;
    using firedodo_d3d12_scene::CachedStep2bFoliageEntry;

    // File-scope thread_local scratch/state (strictly outside worker-pool lambdas: workerThreadBlockScopeTlsAccessCount == 0).
    static thread_local std::vector<firedodo_d3d12_cutover::D3D12NativeSceneVertex> sParticleStreamVertsScratch;
    static thread_local std::vector<U32> sParticleStreamIndicesScratch;





    static std::atomic<bool> sVboInvalidationHookRegistered{false};

    void onVboSerialInvalidatedHook(std::uint64_t vboSerial, std::uint32_t newEpochOrZero) noexcept
    {
        if (vboSerial == 0u)
        {
            return;
        }
        std::lock_guard<std::mutex> lock(sRetainedSpatialGroupMutex);
        try
        {
            sPendingInvalidatedVboSerials.push_back(PendingInvalidatedVboSerial{vboSerial, newEpochOrZero});
        }
        catch (...)
        {
        }
    }
}

namespace
{
struct ActiveMirrorProbeSphere
{
    float cx = 0.0f;
    float cy = 0.0f;
    float cz = 0.0f;
    float rad = 0.0f;
};
std::mutex sMirrorProbeSpheresMutex;
std::vector<ActiveMirrorProbeSphere> sActiveMirrorProbeSpheres;
std::atomic<std::uint64_t> sMirrorProbeSpatialEpoch{1u};

struct FramePlanarMirrorPortalState
{
    bool valid = false;
    bool hasMirrorViewProj = false;
    float ndcRect[4] = {-1.0f, 1.0f, -1.0f, 1.0f}; // minX, maxX, minY, maxY
    float planeWorld[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float mirrorViewProj[16] = {};
};
FramePlanarMirrorPortalState sFramePlanarMirrorPortal{};

bool doesSpatialGroupBoundsOverlapActiveMirrorSpheres(LLSpatialGroup* mutGroup) noexcept
{
    if (!mutGroup) return true;
    const LLVector4a* objGb = mutGroup->getObjectBounds();
    const LLVector4a* gb = objGb ? objGb : mutGroup->getBounds();
    if (!gb) return true;
    const F32* c = gb[0].getF32ptr();
    const F32* e = gb[1].getF32ptr();
    if (!std::isfinite(c[0]) || !std::isfinite(c[1]) || !std::isfinite(c[2]) ||
        !std::isfinite(e[0]) || !std::isfinite(e[1]) || !std::isfinite(e[2]))
    {
        gb = mutGroup->getBounds();
        c = gb ? gb[0].getF32ptr() : nullptr;
        e = gb ? gb[1].getF32ptr() : nullptr;
    }
    if (!c || !e ||
        !std::isfinite(c[0]) || !std::isfinite(c[1]) || !std::isfinite(c[2]) ||
        !std::isfinite(e[0]) || !std::isfinite(e[1]) || !std::isfinite(e[2]))
    {
        return true;
    }
    std::lock_guard<std::mutex> mLock(sMirrorProbeSpheresMutex);
    if (sActiveMirrorProbeSpheres.empty())
    {
        return true;
    }
    const float ex = std::fabs(e[0]);
    const float ey = std::fabs(e[1]);
    const float ez = std::fabs(e[2]);
    for (const auto& sp : sActiveMirrorProbeSpheres)
    {
        const float dx = std::max(0.0f, std::fabs(sp.cx - c[0]) - ex);
        const float dy = std::max(0.0f, std::fabs(sp.cy - c[1]) - ey);
        const float dz = std::max(0.0f, std::fabs(sp.cz - c[2]) - ez);
        if ((dx * dx + dy * dy + dz * dz) <= (sp.rad * sp.rad))
        {
            return true;
        }
    }
    return false;
}
} // namespace

namespace firedodo_d3d12_scene
{
void firedodoResetFramePlanarMirrorPortal() noexcept
{
    sFramePlanarMirrorPortal.valid = false;
    sFramePlanarMirrorPortal.hasMirrorViewProj = false;
    sFramePlanarMirrorPortal.ndcRect[0] = -1.0f;
    sFramePlanarMirrorPortal.ndcRect[1] = 1.0f;
    sFramePlanarMirrorPortal.ndcRect[2] = -1.0f;
    sFramePlanarMirrorPortal.ndcRect[3] = 1.0f;
    sFramePlanarMirrorPortal.planeWorld[0] = 0.0f;
    sFramePlanarMirrorPortal.planeWorld[1] = 0.0f;
    sFramePlanarMirrorPortal.planeWorld[2] = 0.0f;
    sFramePlanarMirrorPortal.planeWorld[3] = 0.0f;
}

bool firedodoGetFramePlanarMirrorPortalNdc(float outRect[4]) noexcept
{
    if (!sFramePlanarMirrorPortal.valid)
    {
        return false;
    }
    if (outRect)
    {
        outRect[0] = sFramePlanarMirrorPortal.ndcRect[0];
        outRect[1] = sFramePlanarMirrorPortal.ndcRect[1];
        outRect[2] = sFramePlanarMirrorPortal.ndcRect[2];
        outRect[3] = sFramePlanarMirrorPortal.ndcRect[3];
    }
    return true;
}

bool firedodoGetFramePlanarMirrorPlaneWorld(float outPlane[4]) noexcept
{
    if (!sFramePlanarMirrorPortal.valid)
    {
        return false;
    }
    if (outPlane)
    {
        outPlane[0] = sFramePlanarMirrorPortal.planeWorld[0];
        outPlane[1] = sFramePlanarMirrorPortal.planeWorld[1];
        outPlane[2] = sFramePlanarMirrorPortal.planeWorld[2];
        outPlane[3] = sFramePlanarMirrorPortal.planeWorld[3];
    }
    return true;
}

bool firedodoTestSphereInFramePlanarMirrorPortal(const float posCamRel[3], float radius) noexcept
{
    if (!sFramePlanarMirrorPortal.valid || !sFramePlanarMirrorPortal.hasMirrorViewProj || !posCamRel)
    {
        return true;
    }
    const float* m = sFramePlanarMirrorPortal.mirrorViewProj;
    const float wRowSq = m[12] * m[12] + m[13] * m[13] + m[14] * m[14];
    if (!(wRowSq > 0.25f && wRowSq < 4.0f))
    {
        return true;
    }
    const float r = std::max(0.5f, radius + 0.75f);
    const float px = posCamRel[0];
    const float py = posCamRel[1];
    const float pz = posCamRel[2];
    const float cw = m[12] * px + m[13] * py + m[14] * pz + m[15];
    const float wNorm = std::sqrt(wRowSq);
    if (cw + r * wNorm < 0.0f) return false;
    const float cx = m[0] * px + m[1] * py + m[2] * pz + m[3];
    const float minX = sFramePlanarMirrorPortal.ndcRect[0];
    const float maxX = sFramePlanarMirrorPortal.ndcRect[1];
    const float lx = m[0] - minX * m[12], ly = m[1] - minX * m[13], lz = m[2] - minX * m[14];
    if ((cx - minX * cw) + r * std::sqrt(lx * lx + ly * ly + lz * lz) < 0.0f) return false;
    const float rx = maxX * m[12] - m[0], ry = maxX * m[13] - m[1], rz = maxX * m[14] - m[2];
    if ((maxX * cw - cx) + r * std::sqrt(rx * rx + ry * ry + rz * rz) < 0.0f) return false;
    const float cy = m[4] * px + m[5] * py + m[6] * pz + m[7];
    const float minY = sFramePlanarMirrorPortal.ndcRect[2];
    const float maxY = sFramePlanarMirrorPortal.ndcRect[3];
    const float bx = m[4] - minY * m[12], by = m[5] - minY * m[13], bz = m[6] - minY * m[14];
    if ((cy - minY * cw) + r * std::sqrt(bx * bx + by * by + bz * bz) < 0.0f) return false;
    const float tx = maxY * m[12] - m[4], ty = maxY * m[13] - m[5], tz = maxY * m[14] - m[6];
    if ((maxY * cw - cy) + r * std::sqrt(tx * tx + ty * ty + tz * tz) < 0.0f) return false;
    return true;
}
} // namespace firedodo_d3d12_scene

void firedodoInvalidateRetainedSpatialGroup(const LLSpatialGroup* group) noexcept
{
    if (!group || firedodo_d3d12_scene::sRetainedSpatialGroupGlobalsDestroyed.load(std::memory_order_acquire))
    {
        return;
    }
    bool isStaticWorldVolumeGroup = false;
    LLSpatialGroup* mutGroup = const_cast<LLSpatialGroup*>(group);
    if (group->hasState(LLSpatialGroup::DEAD))
    {
        // Round 11: DEAD zombie groups may outlive their deleted region/partition; never touch it here.
        if (mutGroup->getOctreeNode() != nullptr)
        {
            firedodo_step2a_cache::noteVolumeOctreeMutation();
            firedodo_step2a_cache::noteBridgePartitionMutation();
            sStaticWorldVolumeOctreeEpoch.fetch_add(1u, std::memory_order_release);
            if (doesSpatialGroupBoundsOverlapActiveMirrorSpheres(mutGroup))
            {
                sMirrorProbeSpatialEpoch.fetch_add(1u, std::memory_order_release);
            }
            isStaticWorldVolumeGroup = true;
        }
    }
    else
    {
        const LLSpatialPartition* part = mutGroup->getSpatialPartition();
        if (!part)
        {
            firedodo_step2a_cache::noteVolumeOctreeMutation();
            firedodo_step2a_cache::noteBridgePartitionMutation();
            sStaticWorldVolumeOctreeEpoch.fetch_add(1u, std::memory_order_release);
            sMirrorProbeSpatialEpoch.fetch_add(1u, std::memory_order_release);
            isStaticWorldVolumeGroup = true;
        }
        else if (part->mPartitionType == LLViewerRegion::PARTITION_BRIDGE)
        {
            firedodo_step2a_cache::noteBridgePartitionMutation();
        }
        else if (LLSpatialBridge* asBr = const_cast<LLSpatialPartition*>(part)->asBridge();
                 asBr != nullptr || part->mPartitionType == LLViewerRegion::PARTITION_VOLUME)
        {
            const bool isAttachmentBridge =
                asBr != nullptr && !asBr->isDead() && asBr->mDrawable != nullptr && !asBr->mDrawable->isDead() &&
                asBr->mDrawable->getVObj() != nullptr && asBr->mDrawable->getVObj()->isAttachment();
            if (asBr != nullptr)
            {
                (void)isAttachmentBridge;
                firedodo_step2a_cache::noteBridgePartitionMutation();
            }
            else if (part->mPartitionType == LLViewerRegion::PARTITION_VOLUME)
            {
                bool hasStaticVolumeElement = true;
                if (mutGroup->getOctreeNode() != nullptr)
                {
                    const U32 elemCount = mutGroup->getElementCount();
                    if (elemCount == 0u)
                    {
                        hasStaticVolumeElement = false;
                    }
                    else if (elemCount <= 64u)
                    {
                        hasStaticVolumeElement = false;
                        for (LLSpatialGroup::element_iter it = mutGroup->getDataBegin(), itEnd = mutGroup->getDataEnd();
                             it != itEnd; ++it)
                        {
                            LLDrawable* d = (*it && (*it)->hasDrawable())
                                ? static_cast<LLDrawable*>((*it)->getDrawable())
                                : nullptr;
                            if (!d || d->isDead() || d->isActive() || d->isSpatialBridge() ||
                                d->isState(LLDrawable::ANIMATED_CHILD | LLDrawable::FORCE_INVISIBLE))
                            {
                                continue;
                            }
                            const LLViewerObject* vo = d->getVObj();
                            if (vo && !vo->isDead() && !vo->isAttachment() && vo->getPCode() == LL_PCODE_VOLUME)
                            {
                                const LLVOVolume* vv = static_cast<const LLVOVolume*>(vo);
                                if (vv->mTextureAnimp != nullptr)
                                {
                                    continue;
                                }
                                hasStaticVolumeElement = true;
                                break;
                            }
                        }
                    }
                }
                if (hasStaticVolumeElement)
                {
                    firedodo_step2a_cache::noteVolumeOctreeMutation();
                    sStaticWorldVolumeOctreeEpoch.fetch_add(1u, std::memory_order_release);
                    // Round 9/11: Pure LOD rebuilds while walking call LLVOVolume::genBBoxes() ->
                    // movePartition() -> updateInGroup(), which sets OBJECT_DIRTY alongside GEOM_DIRTY /
                    // MESH_DIRTY without structural add/remove (NEW_DRAWINFO). Only bump
                    // sMirrorProbeSpatialEpoch on structural mutations overlapping an active mirror sphere.
                    const bool isPureLodGeometryRebuild =
                        mutGroup->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY) &&
                        !mutGroup->hasState(LLSpatialGroup::NEW_DRAWINFO);
                    const bool touchesActiveMirrorProbe =
                        !isPureLodGeometryRebuild &&
                        mutGroup->hasState(LLSpatialGroup::OBJECT_DIRTY) &&
                        doesSpatialGroupBoundsOverlapActiveMirrorSpheres(mutGroup);
                    if (touchesActiveMirrorProbe)
                    {
                        sMirrorProbeSpatialEpoch.fetch_add(1u, std::memory_order_release);
                    }
                    isStaticWorldVolumeGroup = true;
                }
            }
        }
    }
    std::lock_guard<std::mutex> lock(sRetainedSpatialGroupMutex);
    try
    {
        sInvalidatedSpatialGroupsSinceLastFrame.insert(group);
    }
    catch (...)
    {
    }
    if (sRetainedSpatialGroupCache.erase(group) > 0u)
    {
        if (!isStaticWorldVolumeGroup && group->hasState(LLSpatialGroup::DEAD))
        {
            // Post-destruction zombie still present in retained cache: conservatively bump epochs.
            firedodo_step2a_cache::noteVolumeOctreeMutation();
            firedodo_step2a_cache::noteBridgePartitionMutation();
            sStaticWorldVolumeOctreeEpoch.fetch_add(1u, std::memory_order_release);
            sMirrorProbeSpatialEpoch.fetch_add(1u, std::memory_order_release);
            isStaticWorldVolumeGroup = true;
        }
        sRetainedSceneDiag.retainedInvalidationsTotal.fetch_add(1u, std::memory_order_relaxed);
        if (isStaticWorldVolumeGroup)
        {
            sStaticWorldRetainedInvalidationsTotal.fetch_add(1u, std::memory_order_relaxed);
        }
        sRetainedSceneDiag.retainedGroupCacheEntries.store(
            static_cast<std::uint32_t>(sRetainedSpatialGroupCache.size()),
            std::memory_order_relaxed);
    }
}

namespace
{
using FiredodoColdVboLiveSliceCheckFn = bool (*)(
    const LLVertexBuffer* vb,
    uint64_t vboSerial,
    uint32_t vboEpoch,
    uint64_t frameIndex,
    uint64_t minColdFrames) noexcept;

static thread_local FiredodoColdVboLiveSliceCheckFn sColdVboLiveSliceCheckFn = nullptr;
} // anon
namespace firedodo_d3d12_scene
{
    thread_local FiredodoColdVboHasHiddenVertsFn sColdVboHasHiddenVertsFn = nullptr;
} // namespace firedodo_d3d12_scene
namespace
{
    using firedodo_d3d12_scene::FiredodoColdVboHasHiddenVertsFn;
    using firedodo_d3d12_scene::sColdVboHasHiddenVertsFn;

void firedodoCanonicalRebuildSpatialGroupForColdVbo(
    LLSpatialGroup* group,
    const LLVertexBuffer* triggerVb) noexcept
{
    if (!group || group->isDead() || !group->getOctreeNode())
    {
        return;
    }
    firedodoInvalidateRetainedSpatialGroup(group);
    for (LLSpatialGroup::element_iter it = group->getDataBegin(); it != group->getDataEnd(); ++it)
    {
        LLDrawable* drawablep = (*it && (*it)->hasDrawable())
            ? static_cast<LLDrawable*>((*it)->getDrawable())
            : nullptr;
        if (drawablep && !drawablep->isDead())
        {
            if (LLViewerObject* vobj = drawablep->getVObj(); vobj && !vobj->isDead())
            {
                const std::uint64_t objKey64 = makeRegionScopedObjKey64(
                    vobj->getRegion(),
                    static_cast<U32>(vobj->getLocalID()));
                if (objKey64 != 0u)
                {
                    firedodo_d3d12_gpu_scene::unownPersistentVolumeLod(objKey64);
                    firedodo_d3d12_gpu_scene::markPersistentVolumeLodDirty(objKey64);
                }
            }
            drawablep->setState(LLDrawable::REBUILD_ALL);
            gPipeline.markRebuild(drawablep, LLDrawable::REBUILD_ALL);
        }
    }
    group->setState(LLSpatialGroup::GEOM_DIRTY);
    // Round 9.1: Queue the spatial group itself onto mGroupQ1 so rebuildGeom() runs on the
    // next frame even when LLVOVolume::updateGeometry() sees mVolumeChanged == false. Without
    // gPipeline.markRebuild(group), cold-evicted distant groups stayed permanently invisible
    // until an external edit forced mVolumeChanged = true -> dirtySpatialGroup().
    gPipeline.markRebuild(group);
    if (triggerVb)
    {
        firedodoPinVboPreventColdCpuEvictionWithReason(triggerVb, LLVertexBuffer::COLD_PIN_MISS_REBUILD);
    }
}

bool firedodoColdVboCanEvictCallback(
    const LLVertexBuffer* vb,
    uint64_t vboSerial,
    uint32_t vboEpoch,
    uint64_t frameIndex,
    uint64_t minColdFrames) noexcept
{
    if (!vb || vboSerial == 0u || !firedodo_static_vbo_eviction::isColdCpuVboEvictionEnabled())
    {
        return false;
    }
    firedodo_static_vbo_eviction::TrackedStaticVboRecord rec{};
    if (!firedodo_static_vbo_eviction::globalCoordinator().queryTrackedVbo(vb, rec) ||
        !rec.ownerGroup ||
        !rec.fullCoverage ||
        rec.vboSerial != vboSerial ||
        rec.vboEpoch != vboEpoch)
    {
        return false;
    }
    LLSpatialGroup* sg = rec.ownerGroup;
    if (sg->isDead() || !sg->getOctreeNode())
    {
        firedodo_static_vbo_eviction::globalCoordinator().unregisterSpatialGroup(sg);
        return false;
    }
    if (sg->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY | LLSpatialGroup::NEW_DRAWINFO))
    {
        return false;
    }
    LLSpatialPartition* part = sg->getSpatialPartition();
    if (!part || part->mPartitionType != LLViewerRegion::PARTITION_VOLUME || part->asBridge() != nullptr)
    {
        firedodoPinVboPreventColdCpuEvictionWithReason(vb, LLVertexBuffer::COLD_PIN_BRIDGE);
        return false;
    }
    for (LLSpatialGroup::element_iter it = sg->getDataBegin(); it != sg->getDataEnd(); ++it)
    {
        if (!(*it) || !(*it)->hasDrawable())
        {
            continue;
        }
        LLDrawable* d = static_cast<LLDrawable*>((*it)->getDrawable());
        if (!d || d->isDead() || d->isActive() || d->isSpatialBridge() ||
            d->isState(LLDrawable::ANIMATED_CHILD | LLDrawable::RIGGED | LLDrawable::REBUILD_ALL))
        {
            const uint32_t reason = (d && d->isSpatialBridge())
                ? LLVertexBuffer::COLD_PIN_BRIDGE
                : ((d && d->isState(LLDrawable::RIGGED))
                       ? LLVertexBuffer::COLD_PIN_RIGGED
                       : LLVertexBuffer::COLD_PIN_DYNAMIC);
            firedodoPinVboPreventColdCpuEvictionWithReason(vb, reason);
            return false;
        }
        LLViewerObject* vobj = d->getVObj();
        if (!vobj || vobj->isDead() || vobj->isAttachment() || vobj->isHUDAttachment() ||
            vobj->isSelected() || vobj->getPCode() != LL_PCODE_VOLUME ||
            vobj->mReflectionProbe.notNull() || vobj->isReflectionProbe())
        {
            if (vobj && vobj->isSelected())
            {
                firedodoPinVboPreventColdCpuEvictionWithReason(vb, LLVertexBuffer::COLD_PIN_SELECTED);
            }
            return false;
        }
        if (LLVOVolume* vov = d->getVOVolume())
        {
            if (vov->isRiggedMesh() || vov->isAnimatedObject())
            {
                firedodoPinVboPreventColdCpuEvictionWithReason(vb, LLVertexBuffer::COLD_PIN_RIGGED);
                return false;
            }
            if (vov->mTextureAnimp != nullptr)
            {
                firedodoPinVboPreventColdCpuEvictionWithReason(vb, LLVertexBuffer::COLD_PIN_TEXMAT);
                return false;
            }
        }
    }
    const FiredodoColdVboLiveSliceCheckFn liveFn = sColdVboLiveSliceCheckFn;
    return liveFn != nullptr && liveFn(vb, vboSerial, vboEpoch, frameIndex, minColdFrames);
}
} // namespace

firedodo_attachment_owner::Owners firedodo_attachment_owner::queryLastFrameForTest(
    std::uint32_t objectLocalId, const LLUUID& objectId,
    const LLDrawable* drawable, const LLVertexBuffer* vertexBuffer) noexcept
{
    const auto ownerId = [](std::uint16_t index) noexcept -> U32 {
        return index < sRoFrameAvatarDecisions.size() ? sRoFrameAvatarDecisions[index].avLocalId : 0u;
    };
    const auto& table = sRoFrameAttachmentOwners;
    return {
        ownerId(table.findByObjLocalId(objectLocalId)),
        ownerId(table.findUuid(objectId)),
        ownerId(drawable ? table.findPtr(table.matPtrSlots, &drawable->getRenderMatrix()) : 0u),
        ownerId(table.findPtr(table.vboPtrSlots, vertexBuffer))};
}

extern "C" __declspec(dllexport) void __cdecl firedodoQueryRetainedSpatialSceneDiag(
    void* outBuf,
    std::uint32_t bufBytes) noexcept
{
    if (!outBuf || bufBytes < sizeof(std::uint32_t))
    {
        return;
    }
    FiredodoRetainedSpatialSceneDiagWire wire{};
    wire.structBytes = static_cast<std::uint32_t>(sizeof(wire));
    wire.retainedGroupCacheEntries = sRetainedSceneDiag.retainedGroupCacheEntries.load(std::memory_order_relaxed);
    wire.retainedGroupHitsLastFrame = sRetainedSceneDiag.retainedGroupHitsLastFrame.load(std::memory_order_relaxed);
    wire.retainedDrawsEmittedLastFrame = sRetainedSceneDiag.retainedDrawsEmittedLastFrame.load(std::memory_order_relaxed);
    wire.retainedStampedDrawablesLastFrame = sRetainedSceneDiag.retainedStampedDrawablesLastFrame.load(std::memory_order_relaxed);
    wire.retainedInvalidationsTotal = sRetainedSceneDiag.retainedInvalidationsTotal.load(std::memory_order_relaxed);
    wire.step2bCandidatesCount = sRetainedSceneDiag.step2bCandidatesCount.load(std::memory_order_relaxed);
    wire.step2bCachedMetaHitsLastFrame = sRetainedSceneDiag.step2bCachedMetaHitsLastFrame.load(std::memory_order_relaxed);
    wire.step2bFastReplayHitsLastFrame = sRetainedSceneDiag.step2bFastReplayHitsLastFrame.load(std::memory_order_relaxed);
    wire.staticArenaSpanReusesTotal = sRetainedSceneDiag.staticArenaSpanReusesTotal.load(std::memory_order_relaxed);
    wire.riggedWeightedPoseHitsLastFrame = sRetainedSceneDiag.riggedWeightedPoseHitsLastFrame.load(std::memory_order_relaxed);
    const std::size_t copyBytes = std::min<std::size_t>(bufBytes, sizeof(wire));
    std::memcpy(outBuf, &wire, copyBytes);
}

void firedodoQueryP23CoreDiag(
    std::uint32_t& outRiggedHigh,
    std::uint32_t& outIndirectHigh,
    std::uint32_t& outHeapsHigh,
    std::uint32_t& outWorldSlabsHigh,
    std::uint32_t& outWorldTexGetDesc,
    std::uint32_t& outWorldTexBc5Bitset,
    std::uint32_t& outTexMatSkipped,
    std::uint32_t& outTexMatApplied,
    std::uint32_t& outParallelOpaqueSorts,
    std::uint32_t& outParallelCsmLists) noexcept;

void firedodoQueryP23PipelineSortCounters(
    std::uint32_t& outCleanRebuildMeshCalls,
    std::uint32_t& outStationaryUpdateLodCalls,
    std::uint32_t& outLodChangeUpdateLodCalls) noexcept;

namespace
{

    struct FiredodoP23CrowdRecordSortDiagWire
    {
        std::uint32_t structBytes = sizeof(FiredodoP23CrowdRecordSortDiagWire);
        std::uint64_t throttledPaletteUpdatesSkippedTotal = 0u;
        std::uint32_t step2bRiggedFastReplayHitsLastFrame = 0u;
        std::uint32_t riggedAndSkinnedHighResidencyCount = 0u;
        std::uint32_t indirectAndPacketHighResidencyCount = 0u;
        std::uint32_t shaderVisibleHeapsHighResidencyCount = 0u;
        std::uint32_t worldTexSlabsPinnedHighCount = 0xFFFFFFFFu;
        std::uint32_t worldTexGetDescCallsLastFrame = 0xFFFFFFFFu;
        std::uint32_t worldTexBc5BitsetActive = 0u;
        std::uint32_t texMatScanSkippedLastFrame = 0u;
        std::uint32_t texMatDrawsAppliedLastFrame = 0u;
        std::uint32_t parallelOpaqueChunkSortsLastFrame = 0u;
        std::uint32_t parallelCsmWorkerListsLastBake = 0u;
        std::uint32_t cleanStateSortRebuildMeshCallsLastFrame = 0xFFFFFFFFu;
        std::uint32_t stationaryNonAvatarUpdateLodCallsLastFrame = 0xFFFFFFFFu;
        std::uint32_t lodChangeUpdateLodCallsLastFrame = 0u;
    };
    static_assert(sizeof(FiredodoP23CrowdRecordSortDiagWire) == 72u);
}

extern "C" __declspec(dllexport) void __cdecl firedodoQueryP23CrowdRecordSortDiag(
    void* outBuf,
    std::uint32_t bufBytes) noexcept
{
    if (!outBuf || bufBytes < sizeof(std::uint32_t))
    {
        return;
    }
    FiredodoP23CrowdRecordSortDiagWire wire{};
    wire.structBytes = static_cast<std::uint32_t>(sizeof(wire));
    wire.throttledPaletteUpdatesSkippedTotal =
        sP23ThrottledPaletteUpdatesSkippedTotal.load(std::memory_order_relaxed);
    wire.step2bRiggedFastReplayHitsLastFrame =
        sP23Step2bRiggedFastReplayHitsLastFrame.load(std::memory_order_relaxed);
    firedodoQueryP23CoreDiag(
        wire.riggedAndSkinnedHighResidencyCount,
        wire.indirectAndPacketHighResidencyCount,
        wire.shaderVisibleHeapsHighResidencyCount,
        wire.worldTexSlabsPinnedHighCount,
        wire.worldTexGetDescCallsLastFrame,
        wire.worldTexBc5BitsetActive,
        wire.texMatScanSkippedLastFrame,
        wire.texMatDrawsAppliedLastFrame,
        wire.parallelOpaqueChunkSortsLastFrame,
        wire.parallelCsmWorkerListsLastBake);
    firedodoQueryP23PipelineSortCounters(
        wire.cleanStateSortRebuildMeshCallsLastFrame,
        wire.stationaryNonAvatarUpdateLodCallsLastFrame,
        wire.lodChangeUpdateLodCallsLastFrame);
    const std::size_t copyBytes = std::min<std::size_t>(bufBytes, sizeof(wire));
    std::memcpy(outBuf, &wire, copyBytes);
}

namespace firedodo_d3d12_scene
{
    void firedodoSceneQueueRetiredStaticSliceKey(U64 retiredSliceKey) noexcept
    {
        if (retiredSliceKey != 0u)
        {
            std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
            try
            {
                sPendingRetiredStaticSliceKeys.push_back(retiredSliceKey);
            }
            catch (...)
            {
            }
        }
    }
}

bool firedodoRecordNativeD3D12GBufferPass(U32 width, U32 height,
                                        const FiredodoCameraLateralProjection* camera_projection) noexcept;

bool firedodoRecordNativeD3D12GBufferPass(U32 width, U32 height) noexcept
{
    return firedodoRecordNativeD3D12GBufferPass(width, height, nullptr);
}

bool firedodoRecordNativeD3D12GBufferPass(U32 width, U32 height,
                                        const FiredodoCameraLateralProjection* camera_projection) noexcept
{
    return firedodoRecordNativeD3D12GBufferPass(width, height, camera_projection, nullptr);
}

namespace
{

} // anon
namespace firedodo_d3d12_scene
{
    const FiredodoFinalWorldGroups* currentFinalWorldGroups(
        U32 viewerFrame, const FiredodoCameraLateralProjection* cameraProjection,
        const FiredodoFinalWorldGroups* groups) noexcept
    {
        // Projection revision and group publication have distinct lifetimes.
        return groups && !groups->snapshot && groups->viewerFrame == viewerFrame &&
            (!cameraProjection || cameraProjection->mainWorld) && firedodoCanUseFinalWorldGroups()
            ? groups : nullptr;
    }
} // namespace firedodo_d3d12_scene
namespace
{
    using firedodo_d3d12_scene::currentFinalWorldGroups;

    LLFace* findFailedFetchedGltfFaceInDrawable(
        LLDrawable* drawable, const LLVertexBuffer* buffer, U32 start)
    {
        if (!drawable || drawable->isDead()) return nullptr;
        const S32 faceCount = drawable->getNumFaces();
        for (S32 i = 0; i < faceCount; ++i)
        {
            LLFace* face = drawable->getFace(i);
            if (face && face->getVertexBuffer() == buffer &&
                start >= face->getGeomStart() &&
                start < face->getGeomStart() + std::max<U32>(1u, face->getGeomCount()))
            {
                return face;
            }
        }
        return nullptr;
    }

    LLFace* findFailedFetchedGltfFaceInGroups(
        std::span<LLSpatialGroup* const> groups, const LLVertexBuffer* buffer, U32 start)
    {
        for (LLSpatialGroup* group : groups)
        {
            if (!group || group->isDead()) continue;
            for (auto entry = group->getDataBegin(), end = group->getDataEnd(); entry != end; ++entry)
            {
                auto* drawable = static_cast<LLDrawable*>((*entry)->getDrawable());
                if (LLFace* face = findFailedFetchedGltfFaceInDrawable(drawable, buffer, start))
                {
                    return face;
                }
            }
        }
        return nullptr;
    }

} // anon
namespace firedodo_d3d12_scene
{
    LLFace* recoverFailedFetchedGltfFace(
        const FiredodoFinalWorldGroups* groups, const LLVertexBuffer* buffer, U32 start,
        FiredodoFailedGltfGroupsProbe::Sample* sample)
    {
        // Per-frame direct-mapped memo (including negative hits) eliminates repeated O(VisibleGroups x Faces)
        // full-world scans when failed GLTF materials sit on rigged/world drawables in crowded scenes.
        struct FailedGltfFaceMemoSlot
        {
            U32 frame = 0xFFFFFFFFu;
            const FiredodoFinalWorldGroups* groups = nullptr;
            const LLVertexBuffer* buffer = nullptr;
            U32 start = 0u;
            LLFace* matched = nullptr;
        };
        static thread_local std::array<FailedGltfFaceMemoSlot, 512u> sFaceMemo{};
        const U32 curFrame = static_cast<U32>(LLFrameTimer::getFrameCount());
        const std::size_t memoIdx = static_cast<std::size_t>(
            ((reinterpret_cast<std::uintptr_t>(buffer) >> 4u) ^ (static_cast<std::uintptr_t>(start) * 2654435761u)) & 511u);
        if (sample == nullptr)
        {
            const FailedGltfFaceMemoSlot& slot = sFaceMemo[memoIdx];
            if (slot.frame == curFrame &&
                slot.groups == groups &&
                slot.buffer == buffer &&
                slot.start == start)
            {
                return slot.matched;
            }
        }
        LLFace* matched = nullptr;
        if (groups)
        {
            if (sample) ++sample->explicitReads;
            matched = findFailedFetchedGltfFaceInGroups(groups->visible, buffer, start);
        }
        else
        {
            if (sample) ++sample->legacyReads;
            LLCullResult::sg_iterator visibleBegin{}, visibleEnd{}, drawableBegin{}, drawableEnd{};
            if (firedodoGetPipelineVisibleGroups(visibleBegin, visibleEnd, drawableBegin, drawableEnd) &&
                visibleBegin != visibleEnd)
            {
                matched = findFailedFetchedGltfFaceInGroups({visibleBegin, visibleEnd}, buffer, start);
            }
        }
        if (matched)
        {
            if (sample) ++sample->groupMatches;
        }
        else
        {
            const S32 objectCount = gObjectList.getNumObjects();
            if (objectCount <= 4096)
            {
                if (sample) ++sample->objectListScans;
                for (S32 i = 0; i < objectCount && !matched; ++i)
                {
                    LLViewerObject* object = gObjectList.getObject(i);
                    if (object && !object->isDead())
                    {
                        matched = findFailedFetchedGltfFaceInDrawable(object->mDrawable.get(), buffer, start);
                    }
                }
                if (sample && matched) ++sample->objectListMatches;
            }
        }
        if (sample == nullptr)
        {
            sFaceMemo[memoIdx] = FailedGltfFaceMemoSlot{curFrame, groups, buffer, start, matched};
        }
        if (sample && matched)
        {
            const LLViewerObject* object = matched->getViewerObject();
            sample->matchedObjectLocalId = object ? object->getLocalID() : 0u;
            sample->matchedFaceIndex = matched->getTEOffset();
        }
        return matched;
    }
} // namespace firedodo_d3d12_scene
namespace
{
    using firedodo_d3d12_scene::recoverFailedFetchedGltfFace;
}

FiredodoFailedGltfGroupsProbe* firedodoExchangeFailedGltfGroupsProbeForTest(
    FiredodoFailedGltfGroupsProbe* probe) noexcept
{
    return std::exchange(sFailedGltfGroupsProbe, probe);
}

FiredodoStep2bVisibilityProbe* firedodoExchangeStep2bVisibilityProbeForTest(
    FiredodoStep2bVisibilityProbe* probe) noexcept
{
    return std::exchange(sStep2bVisibilityProbe, probe);
}

bool firedodoGetFinalWorldGroupsRoute(U32 viewerFrame, FiredodoFinalWorldGroupsRoute& route) noexcept
{
    if (!sFinalWorldGroupsRouteComplete || sFinalWorldGroupsRoute.viewerFrame != viewerFrame)
    {
        return false;
    }
    route = sFinalWorldGroupsRoute;
    return true;
}

const LLSpatialGroup* firedodoExchangeFinalWorldGroupWitnessForTest(const LLSpatialGroup* group) noexcept
{
    return std::exchange(sFinalWorldGroupWitness, group);
}

FiredodoLocalProbeSeedProof* firedodoExchangeLocalProbeSeedProofForTest(FiredodoLocalProbeSeedProof* proof) noexcept
{
    return std::exchange(sLocalProbeSeedProof, proof);
}

FiredodoWorldDrawInputProof* firedodoExchangeWorldDrawInputProofForTest(
    FiredodoWorldDrawInputProof* proof) noexcept
{
    return std::exchange(sWorldDrawInputProof, proof);
}

FiredodoWorldGroupPassProbe* firedodoSetWorldGroupPassProbe(FiredodoWorldGroupPassProbe* probe) noexcept
{
    return std::exchange(sWorldGroupPassProbe, probe);
}


FiredodoWorldHiddenHighlightProof* firedodoExchangeWorldHiddenHighlightProofForTest(
    FiredodoWorldHiddenHighlightProof* proof) noexcept
{
    return std::exchange(sWorldHiddenHighlightProof, proof);
}

FiredodoRiggedAlphaHighlightProof* firedodoExchangeRiggedAlphaHighlightProofForTest(
    FiredodoRiggedAlphaHighlightProof* proof) noexcept
{
    return std::exchange(sRiggedAlphaHighlightProof, proof);
}

FiredodoWorldBeaconFaceProbe* firedodoExchangeWorldBeaconFaceProbeForTest(
    FiredodoWorldBeaconFaceProbe* probe) noexcept
{
    return std::exchange(sWorldBeaconFaceProbe, probe);
}

FiredodoAvatarRezThresholdProbe* firedodoExchangeAvatarRezThresholdProbeForTest(
    FiredodoAvatarRezThresholdProbe* probe) noexcept
{
    return std::exchange(sAvatarRezThresholdProbe, probe);
}

bool firedodoRecordNativeD3D12GBufferPass(U32 width, U32 height,
                                        const FiredodoCameraLateralProjection* camera_projection,
                                        const FiredodoFinalWorldGroups* final_world_groups) noexcept
{
    return firedodoRecordNativeD3D12GBufferPass(width, height, camera_projection, final_world_groups, nullptr);
}

bool firedodoRecordNativeD3D12GBufferPass(U32 width, U32 height,
                                        const FiredodoCameraLateralProjection* camera_projection,
                                        const FiredodoFinalWorldGroups* final_world_groups,
                                        const FiredodoWorldLightInput* light_input) noexcept
{
    return firedodoRecordNativeD3D12GBufferPass(width, height, camera_projection, final_world_groups,
                                               light_input, nullptr);
}

static thread_local double sPendingGeomPreHarvestMs = 0.0;
struct PendingStateSortPhaseStats
{
    bool valid = false;
    double tot = 0.0;
    double drwG = 0.0;
    double brg = 0.0;
    double visG = 0.0;
    double visD = 0.0;
    double pQ = 0.0;
    double pDG = 0.0;
    double pPrio = 0.0;
    double pMap = 0.0;
    double pMsh = 0.0;
};
static thread_local PendingStateSortPhaseStats sPendingStateSortPhases{};

void firedodoNoteRenderGeomPreHarvestMs(double ms) noexcept
{
    sPendingGeomPreHarvestMs = (std::isfinite(ms) && ms > 0.0) ? ms : 0.0;
}

bool firedodoShouldSamplePeriodicPerfPhases() noexcept
{
    return (((nativeCutoverState().directPresentFrameSerial + 1u) % 300u) == 0u);
}

void firedodoNoteStateSortPhaseStats(
    double tot,
    double drwG,
    double brg,
    double visG,
    double visD,
    double pQ,
    double pDG,
    double pPrio,
    double pMap,
    double pMsh) noexcept
{
    sPendingStateSortPhases = {true, tot, drwG, brg, visG, visD, pQ, pDG, pPrio, pMap, pMsh};
}

namespace firedodo_d3d12_scene
{
    S32 renderShadowDetailSceneSetting() noexcept
    {
        static LLCachedControl<S32> sRenderShadowDetailScene(gSavedSettings, "RenderShadowDetail", 2);
        return sRenderShadowDetailScene();
    }

    SceneGBufferTlsState& sceneGBufferTlsState() noexcept
    {
        static thread_local SceneGBufferTlsState sTlsState;
        return sTlsState;
    }

    ClubClock::time_point SceneGBufferRecorder::step2bOctClockNow() noexcept
    {
        return ClubClock::now();
    }

    void SceneGBufferRecorder::sanitizeAndPadSceneDrawCullBounds(D3D12NativeMeshDrawItem& d, bool isFoliageCard) noexcept
    {
        if (!d.hasLocalCenter)
        {
            return;
        }
        const bool finiteBounds =
            std::isfinite(d.localCenter[0]) && std::isfinite(d.localCenter[1]) && std::isfinite(d.localCenter[2]) &&
            std::isfinite(d.worldHalfExtents[0]) && std::isfinite(d.worldHalfExtents[1]) && std::isfinite(d.worldHalfExtents[2]) &&
            d.worldHalfExtents[0] >= 0.0f && d.worldHalfExtents[1] >= 0.0f && d.worldHalfExtents[2] >= 0.0f;
        const bool isRigged =
            (d.materialFlags & (128u | kFiredodoGpuSkinnedArenaFlag)) != 0u ||
            d.riggedAvatarId != 0u;
        const float maxHalfExt = std::max({d.worldHalfExtents[0], d.worldHalfExtents[1], d.worldHalfExtents[2]});
        if (!finiteBounds || (isRigged && maxHalfExt <= 0.0f))
        {
            d.hasLocalCenter = false;
            return;
        }
        if (!d.isTerrain && !d.isWater && !isRigged && (d.materialFlags & 32u) == 0u)
        {
            const bool isLegacyZPulledMaskOrFoliage =
                (d.pipelineKind == 1u) ||
                (d.pipelineKind != 2u && d.texCoordScaleBias[2] > 0.0f) ||
                (isFoliageCard && d.pipelineKind != 2u);
            if (isLegacyZPulledMaskOrFoliage)
            {
                d.worldHalfExtents[0] += 0.10f;
                d.worldHalfExtents[1] += 0.10f;
                d.worldHalfExtents[2] += 0.10f;
            }
        }
    }

    void SceneGBufferRecorder::pushMergedDraw(
        const D3D12NativeMeshDrawItem& srcDraw,
        std::uint64_t velocityKey,
        bool isFoliageCard,
        bool alreadySanitized)
    {
        D3D12NativeMeshDrawItem d = srcDraw;
        if (!alreadySanitized)
        {
            sanitizeAndPadSceneDrawCullBounds(d, isFoliageCard);
        }
        if (d.pipelineKind == 2u && !d.isWater && !d.isWaterExclusion && !d.isHudAttachment)
        {
            const bool isRiggedWorldSpaceBounds =
                (d.materialFlags & (128u | kFiredodoGpuSkinnedArenaFlag)) != 0u ||
                d.riggedAvatarId != 0u;
            float wcx = camOriginArr[0] + d.worldMatrixCamRel[3];
            float wcy = camOriginArr[1] + d.worldMatrixCamRel[7];
            float wcz = camOriginArr[2] + d.worldMatrixCamRel[11];
            if (d.hasLocalCenter)
            {
                if (isRiggedWorldSpaceBounds)
                {
                    wcx = d.localCenter[0];
                    wcy = d.localCenter[1];
                    wcz = d.localCenter[2];
                }
                else
                {
                    wcx = d.worldMatrixCamRel[0] * d.localCenter[0] +
                          d.worldMatrixCamRel[1] * d.localCenter[1] +
                          d.worldMatrixCamRel[2] * d.localCenter[2] +
                          d.worldMatrixCamRel[3] + camOriginArr[0];
                    wcy = d.worldMatrixCamRel[4] * d.localCenter[0] +
                          d.worldMatrixCamRel[5] * d.localCenter[1] +
                          d.worldMatrixCamRel[6] * d.localCenter[2] +
                          d.worldMatrixCamRel[7] + camOriginArr[1];
                    wcz = d.worldMatrixCamRel[8] * d.localCenter[0] +
                          d.worldMatrixCamRel[9] * d.localCenter[1] +
                          d.worldMatrixCamRel[10] * d.localCenter[2] +
                          d.worldMatrixCamRel[11] + camOriginArr[2];
                }
            }
            if (!std::isfinite(wcx)) wcx = camOriginArr[0];
            if (!std::isfinite(wcy)) wcy = camOriginArr[1];
            if (!std::isfinite(wcz)) wcz = camOriginArr[2];
            const float hz = std::isfinite(d.worldHalfExtents[2]) ? std::max(0.0f, d.worldHalfExtents[2]) : 0.05f;
            if (!d.hasWorldZBounds || !std::isfinite(d.worldMinZ) || !std::isfinite(d.worldMaxZ) || d.worldMinZ > d.worldMaxZ)
            {
                d.worldMinZ = wcz - hz;
                d.worldMaxZ = wcz + hz;
                d.hasWorldZBounds = true;
            }
            const std::span<const FiredodoGpuRegionWaterEntry> waterEntriesSpan(
                sFrameRegionWaterEntries.data(),
                sFrameRegionWaterEntries.size());
            const float localWaterZ = firedodoResolveAgentRegionWaterHeight(
                waterEntriesSpan,
                wcx,
                wcy,
                sFrameHomeWaterZ);
            const bool camUnderwater = !sFrameCameraInsideWaterExclusion && (camOriginArr[2] < cameraWaterHeight);
            const bool hasBelowWaterPart = (d.worldMinZ <= localWaterZ + 0.05f);
            const bool hasAboveWaterPart = (d.worldMaxZ >= localWaterZ - 0.05f);
            std::uint8_t waterMask = 0u;
            if (!camUnderwater)
            {
                if (hasBelowWaterPart) waterMask |= kFiredodoAlphaWaterPassPreWater;
                if (hasAboveWaterPart) waterMask |= kFiredodoAlphaWaterPassPostWater;
            }
            else
            {
                if (hasAboveWaterPart) waterMask |= kFiredodoAlphaWaterPassPreWater;
                if (hasBelowWaterPart) waterMask |= kFiredodoAlphaWaterPassPostWater;
            }
            if (waterMask == 0u)
            {
                waterMask = kFiredodoAlphaWaterPassPostWater;
            }
            d.alphaWaterPassMask = waterMask;
            // Synthetic red visibility overlays must not occlude the water or scene depth.
            d.allowPreWaterBodyDepthWrite = !d.isParticle &&
                (d.materialFlags & (kMatFlagParticleDraw | 0x00200000u |
                                    kMatFlagDebugAlphaRed | kMatFlagWorldHighlight)) == 0u &&
                d.blendMode == kFiredodoBlendAlphaInvSrcAlpha;
            if (!sBakeRedirect.active || !sBakeRedirect.suppressMainScene)
            {
                if (std::fabs(localWaterZ - sFrameHomeWaterZ) > 0.02f)
                {
                    ++sFrameWaterRegionDiscontinuitiesCount;
                }
                if ((waterMask & kFiredodoAlphaWaterPassPreWater) != 0u)
                {
                    ++sFramePreWaterAlphaCount;
                    if (d.allowPreWaterBodyDepthWrite)
                    {
                        ++sFramePreWaterBodyDepthCount;
                    }
                }
                if ((waterMask & kFiredodoAlphaWaterPassPostWater) != 0u)
                {
                    ++sFramePostWaterAlphaCount;
                }
                if (waterMask == kFiredodoAlphaWaterPassBoth)
                {
                    ++sFrameStraddlingWaterAlphaCount;
                }
            }
        }
        if (sBakeRedirect.active)
        {
            D3D12NativeMeshDrawItem bd = d;
            bd.ditherCoverage255 = 255u;
            bd.invertBayerDither = 0u;
            bd.pbrRoleUvIndex = 0u;
            if ((bd.materialFlags & kMatFlagImpostorSolidJellyDoll) == 0u &&
                (bd.textureSlot == 2u || (bd.textureSlot == 0u && (bd.pipelineKind == 1u || bd.pipelineKind == 2u))))
            {
                sBakeRedirect.hasUnreadyTextures = true;
            }
            if (sBakeRedirect.hasDynOverride)
            {
                bd.baseVertex = sBakeRedirect.overrideBaseVert;
                bd.firstIndex = sBakeRedirect.overrideFirstIdx;
                bd.useStaticArena = false;
                sBakeRedirect.hasDynOverride = false;
            }
            impostorBakeDraws.push_back(bd);
            if (d.hasLocalCenter)
            {
                const bool isRiggedWorldSpaceBounds =
                    (d.materialFlags & (128u | kFiredodoGpuSkinnedArenaFlag)) != 0u ||
                    d.riggedAvatarId != 0u;
                float wcx = d.localCenter[0];
                float wcy = d.localCenter[1];
                float wcz = d.localCenter[2];
                if (!isRiggedWorldSpaceBounds)
                {
                    wcx = d.worldMatrixCamRel[0] * d.localCenter[0] +
                          d.worldMatrixCamRel[1] * d.localCenter[1] +
                          d.worldMatrixCamRel[2] * d.localCenter[2] +
                          d.worldMatrixCamRel[3] + camOriginArr[0];
                    wcy = d.worldMatrixCamRel[4] * d.localCenter[0] +
                          d.worldMatrixCamRel[5] * d.localCenter[1] +
                          d.worldMatrixCamRel[6] * d.localCenter[2] +
                          d.worldMatrixCamRel[7] + camOriginArr[1];
                    wcz = d.worldMatrixCamRel[8] * d.localCenter[0] +
                          d.worldMatrixCamRel[9] * d.localCenter[1] +
                          d.worldMatrixCamRel[10] * d.localCenter[2] +
                          d.worldMatrixCamRel[11] + camOriginArr[2];
                }
                const float rdx = wcx - sBakeRedirect.refCenterW[0];
                const float rdy = wcy - sBakeRedirect.refCenterW[1];
                const float rdz = wcz - sBakeRedirect.refCenterW[2];
                if (std::isfinite(wcx) && std::isfinite(wcy) && std::isfinite(wcz) &&
                    (rdx * rdx + rdy * rdy + rdz * rdz) <= (5.0f * 5.0f))
                {
                    const float hx = std::clamp(d.worldHalfExtents[0], 0.05f, 3.5f);
                    const float hy = std::clamp(d.worldHalfExtents[1], 0.05f, 3.5f);
                    const float hz = std::clamp(d.worldHalfExtents[2], 0.05f, 4.5f);
                    sBakeRedirect.minW[0] = std::min(sBakeRedirect.minW[0], wcx - hx);
                    sBakeRedirect.minW[1] = std::min(sBakeRedirect.minW[1], wcy - hy);
                    sBakeRedirect.minW[2] = std::min(sBakeRedirect.minW[2], wcz - hz);
                    sBakeRedirect.maxW[0] = std::max(sBakeRedirect.maxW[0], wcx + hx);
                    sBakeRedirect.maxW[1] = std::max(sBakeRedirect.maxW[1], wcy + hy);
                    sBakeRedirect.maxW[2] = std::max(sBakeRedirect.maxW[2], wcz + hz);
                    const float drawRadXY = std::hypot(rdx, rdy) + std::max(hx, hy);
                    if (std::isfinite(drawRadXY))
                    {
                        sBakeRedirect.maxRadialXY = std::max(sBakeRedirect.maxRadialXY, drawRadXY);
                    }
                    sBakeRedirect.anyBounds = true;
                }
            }
            if (sBakeRedirect.suppressMainScene)
            {
                return;
            }
        }
        std::uint16_t ownerDecIdx = activeHarvestAvatarDecIdx;
        if (ownerDecIdx == 0u && d.riggedAvatarId != 0u)
        {
            ownerDecIdx = sRoFrameAttachmentOwners.findByAvatarLocalId(d.riggedAvatarId);
        }
        if (ownerDecIdx == 0u && d.drawId != 0u)
        {
            ownerDecIdx = sRoFrameAttachmentOwners.findByObjLocalId(d.drawId);
        }
        if (ownerDecIdx > 0u && ownerDecIdx < sRoFrameAvatarDecisions.size())
        {
            FrameAvatarDecisionEntry& dec = sRoFrameAvatarDecisions[ownerDecIdx];
            ++dec.emitted3DDrawCount;
        }
        if (ownerDecIdx > 0u ||
            activeHarvestDynamicShadowCaster ||
            (((d.materialFlags & kPbrAuthoredTextureAnimation) != 0u) &&
             !d.isTerrain && !d.isWater && !d.isHudAttachment))
        {
            d.isDynamicShadowCaster = true;
        }
        if (activeHarvestHideInMainCameraView)
        {
            d.hideInMainCameraView = true;
        }
        d.ditherCoverage255 = 255u;
        d.invertBayerDither = 0u;
        const std::size_t pushedIdx = mergedDraws.size();
        if (d.hasTexMatrix2x3)
        {
            ++sFrameGpuTexMatrixDrawsCount;
        }
        if (planarMirrorActive &&
            !d.isTerrain && !d.isWater && !d.isWaterExclusion && !d.isHudAttachment &&
            !d.hideInMainCameraView &&
            d.pipelineKind <= 2u && (d.materialFlags & 128u) == 0u &&
            (d.materialParams[0] <= 0.42f || d.materialParams[1] >= 0.30f || (d.materialFlags & (2u | 8u | 4096u)) != 0u))
        {
            sPlanarMirrorCandidateIndices.push_back(pushedIdx);
        }
        if (velocityKey != 0u)
        {
            sFrameTrackedVelocityDraws.push_back(FrameTrackedVelocityDraw{pushedIdx, velocityKey});
        }
        {
            firedodo_d3d12_gpu_scene::FiredodoCpuDrawPersistentMeta pMeta{};
            const bool isGpuSkinnedDraw = (d.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
            const bool isStaticPersistableDraw =
                persistentGpuSceneWant &&
                d.useStaticArena &&
                !d.isTerrain &&
                !d.isWater &&
                !d.isParticle &&
                !d.isHudAttachment &&
                !d.hideInMainCameraView &&
                !d.isDynamicShadowCaster &&
                (ownerDecIdx == 0u) &&
                (d.materialFlags & (128u | kFiredodoGpuSkinnedArenaFlag)) == 0u;
            pMeta.isStaticPersistable = isStaticPersistableDraw;
            pMeta.volumeObjKey64 = sPendingVolObjKey64;
            if (isGpuSkinnedDraw)
            {
                // GPU-skinned vertices are already in exact region/world coordinates.
                pMeta.worldTranslation[0] = 0.0f;
                pMeta.worldTranslation[1] = 0.0f;
                pMeta.worldTranslation[2] = 0.0f;
                pMeta.hasExactWorldTranslation = true;
            }
            else if (sPendingExactWorldTransValid)
            {
                pMeta.worldTranslation[0] = sPendingExactWorldTrans[0];
                pMeta.worldTranslation[1] = sPendingExactWorldTrans[1];
                pMeta.worldTranslation[2] = sPendingExactWorldTrans[2];
                pMeta.hasExactWorldTranslation = true;
            }
            else
            {
                pMeta.worldTranslation[0] = d.worldMatrixCamRel[3] + camOriginArr[0];
                pMeta.worldTranslation[1] = d.worldMatrixCamRel[7] + camOriginArr[1];
                pMeta.worldTranslation[2] = d.worldMatrixCamRel[11] + camOriginArr[2];
                pMeta.hasExactWorldTranslation = false;
            }
            if (isStaticPersistableDraw)
            {
                if (sPendingMultiLodSliceKey != 0u)
                {
                    auto itLod = sSliceKeyToMultiLodMap.find(sPendingMultiLodSliceKey);
                    if (itLod != sSliceKeyToMultiLodMap.end() &&
                        itLod->second.arenaGen == sStaticArenaGeneration &&
                        itLod->second.baseSliceBaseVertex == d.baseVertex &&
                        itLod->second.baseSliceFirstIndex == d.firstIndex &&
                        itLod->second.baseSliceIndexCount == d.indexCount)
                    {
                        pMeta.lodEntry = itLod->second.lodEntry;
                    }
                }
                const std::uint64_t words[6] = {
                    static_cast<std::uint64_t>(d.drawId),
                    (static_cast<std::uint64_t>(d.firstIndex) << 32u) | static_cast<std::uint64_t>(static_cast<std::uint32_t>(d.baseVertex)),
                    d.dxrSliceSourceVbo,
                    d.staticWorldTransformHash,
                    sPendingMultiLodSliceKey,
                    (static_cast<std::uint64_t>(d.pipelineKind) << 32u) | static_cast<std::uint64_t>(d.alphaGroupOrder != 0u ? 1u : 0u)};
                std::uint64_t baseKey = firedodo_d3d12_gpu_scene::hashWordsFnv1a64(words, sizeof(words), 0x9E3779B97F4A7C15ull);
                const std::uint32_t occ = sFramePersistentKeyOccMap[baseKey]++;
                if (occ > 0u)
                {
                    baseKey ^= static_cast<std::uint64_t>(occ) * 0xBF58476D1CE4E5B9ull + 0x9E3779B97F4A7C15ull;
                }
                pMeta.persistentKey64 = (baseKey != 0u) ? baseKey : 1ull;
            }
            stagedPersistentMeta.push_back(pMeta);
        }
        sPendingExactWorldTransValid = false;
        sPendingMultiLodSliceKey = 0u;
        sPendingVolObjKey64 = 0u;
        mergedDraws.push_back(d);
        mergedDrawVelocityKeys.push_back(velocityKey);
    }

    void SceneGBufferRecorder::unionRiggedEnvelopePoint(
        float px, float py, float pz,
        float refCx, float refCy, float refCz,
        float maxDistSq,
        float padXY, float padZ,
        float& minWx, float& minWy, float& minWz,
        float& maxWx, float& maxWy, float& maxWz) noexcept
    {
        if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz))
        {
            return;
        }
        const float dx = px - refCx;
        const float dy = py - refCy;
        const float dz = pz - refCz;
        const float dSq = dx * dx + dy * dy + dz * dz;
        if (std::isfinite(dSq) && dSq <= maxDistSq)
        {
            minWx = std::min(minWx, px - padXY);
            minWy = std::min(minWy, py - padXY);
            minWz = std::min(minWz, pz - padZ);
            maxWx = std::max(maxWx, px + padXY);
            maxWy = std::max(maxWy, py + padXY);
            maxWz = std::max(maxWz, pz + padZ);
        }
    }

    bool SceneGBufferRecorder::finalizeConservativeRiggedAabb(
        float minWx, float minWy, float minWz,
        float maxWx, float maxWy, float maxWz,
        std::array<float, 3>& outCenter,
        std::array<float, 3>& outHalfExtents) noexcept
    {
        if (!(minWx <= maxWx && minWy <= maxWy && minWz <= maxWz) ||
            !std::isfinite(minWx) || !std::isfinite(minWy) || !std::isfinite(minWz) ||
            !std::isfinite(maxWx) || !std::isfinite(maxWy) || !std::isfinite(maxWz))
        {
            return false;
        }
        float hx = 0.5f * (maxWx - minWx);
        float hy = 0.5f * (maxWy - minWy);
        float hz = 0.5f * (maxWz - minWz);
        const float maxExtent = std::max({hx, hy, hz});
        if (!std::isfinite(maxExtent) || maxExtent <= 0.0f)
        {
            return false;
        }
        const float animMargin = std::max(0.35f, 0.15f * maxExtent);
        hx += animMargin;
        hy += animMargin;
        hz += animMargin;
        const float cx = 0.5f * (minWx + maxWx);
        const float cy = 0.5f * (minWy + maxWy);
        const float cz = 0.5f * (minWz + maxWz);
        if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(cz) ||
            !std::isfinite(hx) || !std::isfinite(hy) || !std::isfinite(hz) ||
            std::max({hx, hy, hz}) <= 0.0f)
        {
            return false;
        }
        outCenter = {cx, cy, cz};
        outHalfExtents = {hx, hy, hz};
        return true;
    }

    U64 SceneGBufferRecorder::computeRiggedSliceVecBytes(const D3D12CachedRiggedSlice& r) noexcept
    {
        return static_cast<U64>(r.bindVerts.capacity()) * sizeof(GpuRiggedBindVertex64) +
               static_cast<U64>(r.jointBindBoxes.capacity()) * sizeof(D3D12RiggedJointBindAabb) +
               static_cast<U64>(r.subBatches.capacity()) * sizeof(D3D12RiggedSubBatch) +
               static_cast<U64>(r.skinnedVerts.capacity()) * sizeof(D3D12NativeSceneVertex) +
               static_cast<U64>(r.unpackedWeights.capacity()) * sizeof(D3D12PreunpackedRiggedWeight) +
               static_cast<U64>(r.localIndices.capacity()) * sizeof(U32);
    }

    void SceneGBufferRecorder::syncRiggedSliceHeapBytes(D3D12CachedRiggedSlice& r) noexcept
    {
        const U64 newStagingBytes =
            static_cast<U64>(r.bindVerts.capacity()) * sizeof(GpuRiggedBindVertex64) +
            static_cast<U64>(r.skinnedVerts.capacity()) * sizeof(D3D12NativeSceneVertex) +
            static_cast<U64>(r.unpackedWeights.capacity()) * sizeof(D3D12PreunpackedRiggedWeight) +
            static_cast<U64>(r.localIndices.capacity()) * sizeof(U32);
        const U64 newBytes =
            newStagingBytes +
            static_cast<U64>(r.jointBindBoxes.capacity()) * sizeof(D3D12RiggedJointBindAabb) +
            static_cast<U64>(r.subBatches.capacity()) * sizeof(D3D12RiggedSubBatch);
        if (newBytes >= r.accountedHeapBytes)
        {
            sLiveRiggedSliceHeapBytes += (newBytes - r.accountedHeapBytes);
        }
        else
        {
            const U64 diff = r.accountedHeapBytes - newBytes;
            sLiveRiggedSliceHeapBytes = (sLiveRiggedSliceHeapBytes >= diff) ? (sLiveRiggedSliceHeapBytes - diff) : 0u;
        }
        r.accountedHeapBytes = newBytes;
        if (newStagingBytes >= r.accountedStagingHeapBytes)
        {
            sLiveRiggedCpuStagingBytes += (newStagingBytes - r.accountedStagingHeapBytes);
        }
        else
        {
            const U64 diff = r.accountedStagingHeapBytes - newStagingBytes;
            sLiveRiggedCpuStagingBytes = (sLiveRiggedCpuStagingBytes >= diff) ? (sLiveRiggedCpuStagingBytes - diff) : 0u;
        }
        r.accountedStagingHeapBytes = newStagingBytes;
    }

    void SceneGBufferRecorder::queryVboSerialAndEpochCached(const LLVertexBuffer* vb, uint64_t& outSerial, uint32_t& outEpoch) noexcept
    {
        if (!vb)
        {
            outSerial = 0u;
            outEpoch = 0u;
            return;
        }
        if (const auto* cached = frameVboStamps.findPtr(vb))
        {
            outSerial = cached->serial;
            outEpoch = cached->epoch;
            return;
        }
        firedodoQueryVertexBufferSerialAndEpoch(vb, outSerial, outEpoch);
        frameVboStamps.set(vb, FrameVboStampPair{outSerial, outEpoch});
    }

    void SceneGBufferRecorder::markObjKey64Rendered(std::uint64_t key64)
    {
        if (key64 != 0u)
        {
            renderedObjKeys64.insert(key64);
        }
    }

    bool SceneGBufferRecorder::isObjKey64Rendered(std::uint64_t key64)
    {
        return key64 != 0u && renderedObjKeys64.contains(key64);
    }

    std::uint64_t SceneGBufferRecorder::hashExactVbRange(const LLVertexBuffer* vb, U32 vStart, U32 vEnd) noexcept
    {
        std::uint64_t h = 14695981039346656037ULL;
        h = (h ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(vb))) * 1099511628211ULL;
        h = (h ^ ((static_cast<std::uint64_t>(vStart) << 32u) | static_cast<std::uint64_t>(vEnd))) * 1099511628211ULL;
        return h;
    }

    RenderedPbrWorldBox SceneGBufferRecorder::computeWorldBoxFromLocalExtents(
        const std::array<float, 3>& lMin,
        const std::array<float, 3>& lMax,
        const F32* mm)
    {
        if (!mm)
        {
            return RenderedPbrWorldBox{lMin, lMax};
        }
        RenderedPbrWorldBox out{};
        out.minW = {mm[12], mm[13], mm[14]};
        out.maxW = {mm[12], mm[13], mm[14]};
        for (int axis = 0; axis < 3; ++axis)
        {
            for (int col = 0; col < 3; ++col)
            {
                const float a = mm[col * 4 + axis] * lMin[col];
                const float b = mm[col * 4 + axis] * lMax[col];
                out.minW[axis] += std::min(a, b);
                out.maxW[axis] += std::max(a, b);
            }
        }
        return out;
    }

    std::uint64_t SceneGBufferRecorder::computeDrawCallKey(
        const LLVertexBuffer* vb,
        U32 vStart,
        U32 vEnd,
        U32 iOffset,
        U32 iCount,
        bool isRigged,
        const void* avatarPtr,
        const void* modelMatPtr)
    {
        std::uint64_t h = 14695981039346656037ULL;
        const std::uint64_t ptrVal = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(vb));
        h = (h ^ ptrVal) * 1099511628211ULL;
        h = (h ^ static_cast<std::uint64_t>(vStart)) * 1099511628211ULL;
        h = (h ^ static_cast<std::uint64_t>(vEnd)) * 1099511628211ULL;
        h = (h ^ static_cast<std::uint64_t>(iOffset)) * 1099511628211ULL;
        h = (h ^ static_cast<std::uint64_t>(iCount)) * 1099511628211ULL;
        h = (h ^ static_cast<std::uint64_t>(isRigged ? 1u : 0u)) * 1099511628211ULL;
        h = (h ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(avatarPtr))) * 1099511628211ULL;
        h = (h ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(modelMatPtr))) * 1099511628211ULL;
        return h;
    }

    void SceneGBufferRecorder::markVbRangeRendered(const LLVertexBuffer* vb, U32 vStart, U32 vEnd, std::uint64_t sliceKey)
    {
        if (!vb) return;
        const U32 effectiveEnd = (vEnd >= vStart) ? vEnd : vStart;
        renderedExactVbRanges.insert(hashExactVbRange(vb, vStart, effectiveEnd));
        const S32* coverHeadPtr = renderedVbCoverHeads.findPtr(vb);
        const S32 prevCoverHead = coverHeadPtr ? *coverHeadPtr : -1;
        S32 nextCoverHead = prevCoverHead;
        firedodo_step2a_cache::insertCoalescedVbCoverRange(nextCoverHead, renderedVbCoverNodes, vStart, effectiveEnd);
        if (nextCoverHead != prevCoverHead)
        {
            renderedVbCoverHeads.set(vb, nextCoverHead);
        }
        if (sliceKey != 0u)
        {
            const S32 newIdx = static_cast<S32>(renderedVbIntervalNodes.size());
            const S32 prevHead = renderedVbIntervalHeads.exchangeOrInsert(vb, newIdx, -1);
            renderedVbIntervalNodes.push_back(RenderedVbIntervalNode{vStart, effectiveEnd, sliceKey, prevHead});
        }
    }

    bool SceneGBufferRecorder::isVbRangeRendered(const LLVertexBuffer* vb, U32 vStart, U32 vEnd)
    {
        if (!vb) return false;
        const U32 effectiveEnd = (vEnd >= vStart) ? vEnd : vStart;
        if (renderedExactVbRanges.contains(hashExactVbRange(vb, vStart, effectiveEnd)))
        {
            return true;
        }
        const S32* headPtr = renderedVbCoverHeads.findPtr(vb);
        if (!headPtr) return false;
        return firedodo_step2a_cache::isVbRangeCoveredByCoalescedNodes(*headPtr, renderedVbCoverNodes, vStart, effectiveEnd);
    }

    bool SceneGBufferRecorder::doesVbRangeOverlapHidden(const LLVertexBuffer* vb, U32 vStart, U32 vEnd)
    {
        if (!vb) return false;
        const S32* headPtr = hiddenVbIntervalHeads.findPtr(vb);
        for (S32 idx = headPtr ? *headPtr : -1; idx >= 0; idx = hiddenVbIntervalNodes[static_cast<std::size_t>(idx)].nextIdx)
        {
            const auto& iv = hiddenVbIntervalNodes[static_cast<std::size_t>(idx)];
            if (vStart <= iv.vEnd && vEnd >= iv.vStart)
            {
                return true;
            }
        }
        return false;
    }

    std::uint64_t SceneGBufferRecorder::findExactRenderedVbSliceKey(const LLVertexBuffer* vb, U32 vStart, U32 vEnd)
    {
        if (!vb) return 0u;
        const S32* headPtr = renderedVbIntervalHeads.findPtr(vb);
        for (S32 idx = headPtr ? *headPtr : -1; idx >= 0; idx = renderedVbIntervalNodes[static_cast<std::size_t>(idx)].nextIdx)
        {
            const auto& iv = renderedVbIntervalNodes[static_cast<std::size_t>(idx)];
            if (iv.vStart == vStart && iv.vEnd == vEnd && iv.sliceKey != 0u)
            {
                return iv.sliceKey;
            }
        }
        return 0u;
    }

    std::uint64_t SceneGBufferRecorder::computeStaticVboSliceKey(
        const LLVertexBuffer* vb,
        uint64_t vboSerial,
        uint32_t vboEpoch,
        U32 vStart,
        U32 vCount,
        U32 iOffset,
        U32 iCount,
        U32 mapTexListCount,
        std::uint64_t uvXformHash,
        U32 materialVariantSalt)
    {
        std::uint64_t sliceCacheKey = 14695981039346656037ULL;
        const std::uint64_t vbIdentity = (vboSerial != 0u)
            ? vboSerial
            : static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(vb));
        sliceCacheKey = (sliceCacheKey ^ vbIdentity) * 1099511628211ULL;
        sliceCacheKey = (sliceCacheKey ^ static_cast<std::uint64_t>(vboEpoch)) * 1099511628211ULL;
        sliceCacheKey = (sliceCacheKey ^ static_cast<std::uint64_t>(vStart)) * 1099511628211ULL;
        sliceCacheKey = (sliceCacheKey ^ static_cast<std::uint64_t>(vCount)) * 1099511628211ULL;
        sliceCacheKey = (sliceCacheKey ^ static_cast<std::uint64_t>(iOffset)) * 1099511628211ULL;
        sliceCacheKey = (sliceCacheKey ^ static_cast<std::uint64_t>(iCount)) * 1099511628211ULL;
        sliceCacheKey = (sliceCacheKey ^ static_cast<std::uint64_t>(mapTexListCount)) * 1099511628211ULL;
        if (uvXformHash != 0u)
        {
            sliceCacheKey = (sliceCacheKey ^ uvXformHash) * 1099511628211ULL;
        }
        if (materialVariantSalt != 0u)
        {
            sliceCacheKey = (sliceCacheKey ^ static_cast<std::uint64_t>(materialVariantSalt)) * 1099511628211ULL;
        }
        return sliceCacheKey;
    }

    bool SceneGBufferRecorder::isSelfDrawInfoHiddenInMouselook(const LLDrawInfo* info, U32 callerObjLocalId) noexcept
    {
        if (sBakeRedirect.active) return false;
        if (hideSelfAvatarInMainView) return true;
        if (!selfInMouselookMainView) return false;
        if (callerObjLocalId != 0u && sSelfHiddenMouselookObjIds.contains(callerObjLocalId)) return true;
        if (info && info->mFiredodoOwnerID.notNull())
        {
            if (LLViewerObject* ownerObj = gObjectList.findObject(info->mFiredodoOwnerID))
            {
                const U32 lid = static_cast<U32>(ownerObj->getLocalID());
                if (lid != 0u && sSelfHiddenMouselookObjIds.contains(lid)) return true;
                if (LLDrawable* od = ownerObj->mDrawable.get(); od != nullptr && !od->isDead())
                {
                    if (sSelfHiddenMouselookDrawables.contains(reinterpret_cast<std::uintptr_t>(od))) return true;
                    if (LLSpatialBridge* ob = od->getSpatialBridge();
                        ob != nullptr &&
                        (ob->mDrawableType == 0 ||
                         sSelfHiddenMouselookDrawables.contains(reinterpret_cast<std::uintptr_t>(ob))))
                    {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    void SceneGBufferRecorder::tryPushPickableObjectRecord(const LLViewerObject* vobj) noexcept
    {
        if (!rebuildPickablesThisFrame ||
            !vobj || vobj->isDead() || vobj->isHUDAttachment() ||
            recorded.size() >= kMaxPickableRecordsPerFrame ||
            sRecordedPickableObjs.contains(vobj))
        {
            return;
        }
        LLVector3 centerAgent = vobj->getPositionAgent();
        std::array<float, 3> halfExt{0.5f, 0.5f, 0.5f};
        bool hasTightExtents = false;
        if (vobj->mDrawable.notNull() && !vobj->mDrawable->isDead())
        {
            const LLVector4a* ext = vobj->mDrawable->getSpatialExtents();
            if (ext)
            {
                const F32* eMin = ext[0].getF32ptr();
                const F32* eMax = ext[1].getF32ptr();
                if (eMin && eMax &&
                    std::isfinite(eMin[0]) && std::isfinite(eMin[1]) && std::isfinite(eMin[2]) &&
                    std::isfinite(eMax[0]) && std::isfinite(eMax[1]) && std::isfinite(eMax[2]) &&
                    (eMax[0] >= eMin[0] && eMax[1] >= eMin[1] && eMax[2] >= eMin[2]) &&
                    (eMax[0] > eMin[0] || eMax[1] > eMin[1] || eMax[2] > eMin[2]))
                {
                    centerAgent.setVec(
                        0.5f * (eMin[0] + eMax[0]),
                        0.5f * (eMin[1] + eMax[1]),
                        0.5f * (eMin[2] + eMax[2]));
                    halfExt = {
                        std::max(0.05f, 0.5f * (eMax[0] - eMin[0])),
                        std::max(0.05f, 0.5f * (eMax[1] - eMin[1])),
                        std::max(0.05f, 0.5f * (eMax[2] - eMin[2]))};
                    hasTightExtents = true;
                }
            }
        }
        if (!hasTightExtents)
        {
            const LLVector3 s = vobj->getScale();
            halfExt = {
                std::max(0.05f, 0.5f * std::fabs(s.mV[0])),
                std::max(0.05f, 0.5f * std::fabs(s.mV[1])),
                std::max(0.05f, 0.5f * std::fabs(s.mV[2]))};
        }
        const LLVector3 dp = centerAgent - orig;
        if (dp.magVecSquared() > pickMaxDistSq)
        {
            return;
        }
        sRecordedPickableObjs.insert(vobj);
        const float halfDiag = std::sqrt(
            halfExt[0] * halfExt[0] +
            halfExt[1] * halfExt[1] +
            halfExt[2] * halfExt[2]);
        LLViewerRegion* objReg = vobj->getRegion();
        D3D12PickableObjectRecord rec{};
        rec.drawId = static_cast<U32>(vobj->getLocalID());
        rec.centerCamRel = {dp.mV[0], dp.mV[1], dp.mV[2]};
        rec.radius = std::max(0.25f, std::isfinite(halfDiag) ? halfDiag : 0.5f);
        rec.objectUuid = vobj->getID();
        rec.regionKey = reinterpret_cast<std::uintptr_t>(objReg);
        rec.regionHandle = objReg ? objReg->getHandle() : 0u;
        rec.halfExtents = halfExt;
        rec.canSelect =
            vobj->mbCanSelect &&
            (vobj->getClickAction() != CLICK_ACTION_IGNORE) &&
            (objReg == agentRegionNow);
        rec.isAvatar = (vobj->isAvatar() != false);
        rec.isReflectionProbe = (vobj->mReflectionProbe.notNull() || vobj->isReflectionProbe());
        recorded.push_back(rec);
    }

    ClubClock::time_point SceneGBufferRecorder::clubNow()
    {
        // The slow-frame report needs the phase boundaries on the frame that stalled.
        // Per-avatar instrumentation remains sampled separately.
        return ClubClock::now();
    }

    ClubClock::time_point SceneGBufferRecorder::step2aInputsNow()
    {
        return profileStep2aInputs ? ClubClock::now() : ClubClock::time_point{};
    }

    ClubClock::time_point SceneGBufferRecorder::subPhaseNow()
    {
        return profileStep2aSubPhases ? ClubClock::now() : ClubClock::time_point{};
    }

    bool SceneGBufferRecorder::isBakeVbRangeEmitted(const LLVertexBuffer* vbPtr, U32 vStart, U32 vEnd) noexcept
    {
        if (!vbPtr) return false;
        for (const BakeVbRange& br : sBakeEmittedVbRanges)
        {
            if (br.vb == vbPtr && br.vStart <= vStart && br.vEnd >= vEnd)
            {
                return true;
            }
        }
        return false;
    }

    void SceneGBufferRecorder::noteBakeVbRangeEmitted(const LLVertexBuffer* vbPtr, U32 vStart, U32 vEnd)
    {
        if (!vbPtr || isBakeVbRangeEmitted(vbPtr, vStart, vEnd)) return;
        sBakeEmittedVbRanges.push_back(BakeVbRange{vbPtr, vStart, vEnd});
    }

    void SceneGBufferRecorder::resolveAvatarPelvisAndRootWorld(
        LLVOAvatar* av,
        std::array<float, 3>& outPelvisWorld,
        bool& outHasPelvis,
        std::array<float, 3>& outRootWorld,
        bool& outHasRoot) noexcept
    {
        outHasPelvis = false;
        outHasRoot = false;
        if (!av || av->isDead())
        {
            return;
        }
        if (av->mRoot)
        {
            const LLMatrix4& rm = av->mRoot->getWorldMatrix();
            const float px = rm.mMatrix[3][0];
            const float py = rm.mMatrix[3][1];
            const float pz = rm.mMatrix[3][2];
            if (std::isfinite(px) && std::isfinite(py) && std::isfinite(pz) &&
                (std::fabs(px) + std::fabs(py) + std::fabs(pz)) > 1e-4f)
            {
                outPelvisWorld = {px, py, pz};
                outHasPelvis = true;
            }
        }
        LLVector3 avPos = av->getRenderPosition();
        if (!std::isfinite(avPos.mV[0]) || !std::isfinite(avPos.mV[1]) || !std::isfinite(avPos.mV[2]))
        {
            avPos = av->getPositionAgent();
        }
        if (std::isfinite(avPos.mV[0]) && std::isfinite(avPos.mV[1]) && std::isfinite(avPos.mV[2]))
        {
            outRootWorld = {avPos.mV[0], avPos.mV[1], avPos.mV[2]};
            outHasRoot = true;
        }
    }

    void SceneGBufferRecorder::noteRiggedSliceVboSerial(std::uint64_t vboSer, std::uint64_t sliceKey) noexcept
    {
        if (vboSer == 0u || sliceKey == 0u)
        {
            return;
        }
        auto& keys = sVboSerialToRiggedSliceKeys[vboSer];
        if (std::find(keys.begin(), keys.end(), sliceKey) == keys.end())
        {
            keys.push_back(sliceKey);
        }
    }

    void SceneGBufferRecorder::noteRiggedSliceOwner(U32 ownerAvLocalId, std::uint64_t sliceKey, D3D12CachedRiggedSlice& slice) noexcept
    {
        const U32 trackedOwnerKey = (ownerAvLocalId != 0u)
            ? ownerAvLocalId
            : (slice.isSelfOwner ? 0xFFFFFFFFu : 0u);
        if (trackedOwnerKey == 0u || sliceKey == 0u)
        {
            return;
        }
        const U32 prevOwnerId = slice.ownerAvatarLocalId;
        if (ownerAvLocalId != 0u)
        {
            slice.ownerAvatarLocalId = ownerAvLocalId;
        }
        if (!slice.registeredOwnerTracked || (ownerAvLocalId != 0u && prevOwnerId != ownerAvLocalId))
        {
            slice.registeredOwnerTracked = true;
            auto& ownerKeys = sRiggedOwnerSliceKeys[trackedOwnerKey];
            if (std::find(ownerKeys.begin(), ownerKeys.end(), sliceKey) == ownerKeys.end())
            {
                ownerKeys.push_back(sliceKey);
            }
        }
    }

    bool SceneGBufferRecorder::record() noexcept
    {
        const double geomPreHarvestMs = std::exchange(sPendingGeomPreHarvestMs, 0.0);
        groupPassProbe = sWorldGroupPassProbe;
        groupPassSample = groupPassProbe ? &groupPassProbe->sample : nullptr;
        if (groupPassSample) *groupPassSample = {};
        static const bool kInit_profileFinalWorldGroups = [] {
            const char* value = std::getenv("FIREDODO_D3D12_PROFILE_FINAL_WORLD_GROUPS");
            return value && std::strcmp(value, "1") == 0;
        }();
        profileFinalWorldGroups = kInit_profileFinalWorldGroups;
        if (profileFinalWorldGroups)
        {
            sFinalWorldGroupsRouteComplete = false;
        }

        if (!FiredodoRenderBridge::getInstance().isD3D12SwapChainActive())
        {
            if (LLApp::isQuitting() || LLApp::isExiting())
            {
                firedodo_rigged_async_pack::shutdownGlobalRiggedAsyncPacker();
                firedodo_d3d12_avatar_generated_lod::shutdownGeneratedLods();
            }
            return false;
        }
        tSceneStart = std::chrono::steady_clock::now();
        harvestedTextureKeys.clear();
        firedodoRegisterNativeD3D12UiRenderHooks(
            &firedodoIsNativeD3D12FullCutoverActive,
            &firedodoRecordNativeD3D12UiBatch);
        FiredodoD3D12ShaderCompiler::instance().warmUpShaderLibraryOnce();

        cam = LLViewerCamera::getInstance();
        orig = cam ? cam->getOrigin() : LLVector3(128.0f, 128.0f, 25.0f);
        fwd = cam ? cam->getAtAxis() : LLVector3(0.0f, 1.0f, 0.0f);
        up = cam ? cam->getUpAxis() : LLVector3(0.0f, 0.0f, 1.0f);
        right = cam ? (-cam->getLeftAxis()) : LLVector3(1.0f, 0.0f, 0.0f);
        fovY = cam ? cam->getView() : 1.04719755f;
        aspect = cam ? cam->getAspect() : (static_cast<float>(std::max<U32>(1u, width)) / static_cast<float>(std::max<U32>(1u, height)));
        zNear = std::max(0.05f, cam ? cam->getNear() : 0.1f);
        zFar = std::max({
            zNear + 1.0f,
            cam ? cam->getFar() : 256.0f,
            gAgentCamera.mDrawDistance,
            LLPipeline::RenderFarClip});

        camOriginArr = {orig.mV[0], orig.mV[1], orig.mV[2]};
        camFwdArr = {fwd.mV[0], fwd.mV[1], fwd.mV[2]};
        camUpArr = {up.mV[0], up.mV[1], up.mV[2]};
        frameNum = static_cast<U32>(LLFrameTimer::getFrameCount());
        if (groupPassSample) groupPassSample->viewerFrame = frameNum;
        step2bVisibilityProbe = sStep2bVisibilityProbe;
        step2bVisibilitySample = step2bVisibilityProbe ? &step2bVisibilityProbe->sample : nullptr;
        if (step2bVisibilitySample)
        {
            *step2bVisibilitySample = {};
            step2bVisibilitySample->viewerFrame = frameNum;
        }
        failedGltfGroupsProbe = sFailedGltfGroupsProbe;
        if (failedGltfGroupsProbe)
        {
            failedGltfGroupsProbe->sample = {};
            failedGltfGroupsProbe->sample.viewerFrame = frameNum;
        }
        riggedImpostorProbe = firedodo_rigged_impostor::sObserver;
        riggedBindProbe = firedodo_rigged_bind_diagnostics::sObserver;
        const auto& memStatsNow = nativeCutoverState().lastMemoryStats;
        const U64 dxgiBudgetBytesNow = memStatsNow.dxgiLocalBudgetBytes;
        const U64 dxgiUsageBytesNow = memStatsNow.dxgiLocalUsageBytes;
        const U64 dxgiHeadroomBytesNow = (dxgiBudgetBytesNow > dxgiUsageBytesNow)
            ? (dxgiBudgetBytesNow - dxgiUsageBytesNow) : 0u;
        const bool worldTexPressureNow =
            nativeCutoverState().worldTexResidencyPressure.load(std::memory_order_relaxed);
        U64 defaultBindRetentionBytes =
            (dxgiBudgetBytesNow > 0u && dxgiBudgetBytesNow < 10ull * 1024ull * 1024ull * 1024ull)
                ? (192ull * 1024ull * 1024ull)
                : kImpostorBindRetentionBytes;
        if (worldTexPressureNow ||
            (dxgiBudgetBytesNow > 0u && dxgiHeadroomBytesNow < (960ull * 1024ull * 1024ull)))
        {
            defaultBindRetentionBytes = std::min<U64>(defaultBindRetentionBytes, 64ull * 1024ull * 1024ull);
        }
        else if (dxgiBudgetBytesNow > 0u && dxgiHeadroomBytesNow < (1792ull * 1024ull * 1024ull))
        {
            defaultBindRetentionBytes = std::min<U64>(defaultBindRetentionBytes, 192ull * 1024ull * 1024ull);
        }
        bindRetentionBytes = riggedBindProbe && riggedBindProbe->retentionBytes > 0u
            ? riggedBindProbe->retentionBytes : defaultBindRetentionBytes;
        static const bool clubProfilingRequested = [] {
            const char* value = std::getenv("FIREDODO_D3D12_PROFILE_CLUB");
            return value && std::strcmp(value, "1") == 0;
        }();
        static const bool step2aInputsProfilingRequested = [] {
            const char* value = std::getenv("FIREDODO_D3D12_PROFILE_STEP2A_INPUTS");
            return value && std::strcmp(value, "1") == 0;
        }();
        profileWorldCamera = !gSnapshot && !gCubeSnapshot &&
            LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD;
        profileClubScene = clubProfilingRequested && profileWorldCamera;
        useOwnerFaceBindingStamp = LLDrawable::ownerFaceBindingStampEnabled() &&
            profileWorldCamera && gPipeline.mRT == &gPipeline.mMainRT &&
            !LLPipeline::sShadowRender && !LLPipeline::sReflectionRender &&
            !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender &&
            !gPipeline.mHeroProbeManager.isRenderingPlanarMirror() &&
            firedodoIsNativeD3D12ZeroGlModeActive();
        auto* const requestedFaceBindingProbe = firedodo_attachment_owner::sFaceBindingProbe;
        ownerFaceBindingProbe =
            profileWorldCamera && requestedFaceBindingProbe && requestedFaceBindingProbe->viewerFrame == 0u
                ? requestedFaceBindingProbe : nullptr;
        if (ownerFaceBindingProbe)
        {
            ownerFaceBindingProbe->viewerFrame = frameNum;
            ownerFaceBindingProbe->useStamp = useOwnerFaceBindingStamp;
        }
        profileStep2aInputs = step2aInputsProfilingRequested && profileWorldCamera;
        static const bool step2aProbesProfilingRequested = [] {
            const char* value = std::getenv("FIREDODO_D3D12_PROFILE_STEP2A_PROBES");
            return value && std::strcmp(value, "1") == 0;
        }();
        static const bool step2aAvatarsProfilingRequested = [] {
            const char* value = std::getenv("FIREDODO_D3D12_PROFILE_STEP2A_AVATARS");
            return value && std::strcmp(value, "1") == 0;
        }();
        const bool profileOrdinaryStep2a = (step2aProbesProfilingRequested || step2aAvatarsProfilingRequested) &&
            profileWorldCamera && gPipeline.mRT == &gPipeline.mMainRT &&
            !LLPipeline::sShadowRender && !LLPipeline::sReflectionRender && !LLPipeline::sRenderingHUDs &&
            !LLPipeline::sImpostorRender && !gPipeline.mHeroProbeManager.isRenderingPlanarMirror() &&
            firedodoIsNativeD3D12ZeroGlModeActive();
        const bool profileStep2aProbes = step2aProbesProfilingRequested && profileOrdinaryStep2a;
        profileStep2aAvatars = step2aAvatarsProfilingRequested && profileOrdinaryStep2a;
        periodicSampleFrame =
            (((nativeCutoverState().directPresentFrameSerial + 1u) % 300u) == 0u);
        sample2bAvClock = profileClubScene || periodicSampleFrame;
        static const bool step2aSubPhasesRequested = [] {
            const char* subVal = std::getenv("FIREDODO_D3D12_PROFILE_STEP2A_SUBPHASES");
            const char* s2aVal = std::getenv("FIREDODO_D3D12_PROFILE_STEP2A");
            return (subVal && std::strcmp(subVal, "1") == 0) ||
                   (s2aVal && std::strcmp(s2aVal, "1") == 0);
        }();
        profileStep2aSubPhases = (step2aSubPhasesRequested || profileClubScene || profileStep2aInputs || sPrevStep2aWasSlow) && profileWorldCamera;
        tSubAfterProbes = {}; tSubAfterWaterGlow = {}; tSubBeforeRoster = {}; tSubBeforeOwner = {}; tSubAfterOwner = {};
        tSubRetValStart = {}; tSubRetValEnd = {}; tSubRetEmitStart = {}; tSubRetEmitEnd = {}; tSubStaticScanStart = {}; tSubStaticScanEnd = {};
        frameMirrorCacheHits = 0u;
        frameMirrorCacheMisses = 0u;
        frameWorldMutSkipped = 0u;
        frameRetainedGoalKept = 0u;
        frameRetainedTexMatRefreshes = 0u;
        frameRetainedFastEpochHits = 0u;
        tOwnerHierarchy = {}; tOwnerObjectList = {}; tOwnerBridge = {}; tOwnerEnd = {};
        clubAttachmentOwners = {};
        clubOwnerFaceValidation = {};
        clubOwnerFaceValidation.useStamp = useOwnerFaceBindingStamp;
        pbrSkyLighting = {};
        completedEep = eep_lighting && profileWorldCamera && gPipeline.mRT == &gPipeline.mMainRT &&
            !LLPipeline::sImpostorRender && !LLPipeline::CameraOffset &&
            !gPipeline.mHeroProbeManager.isRenderingPlanarMirror() && firedodoIsNativeD3D12ZeroGlModeActive()
            ? eep_lighting : nullptr;
        static const bool profileWorldEepLighting = [] {
            const char* value = std::getenv("FIREDODO_D3D12_PROBE_WORLD_EEP_LIGHTING");
            return value && std::strcmp(value, "1") == 0;
        }();
        std::optional<WorldEepLightingProof> eepProof;
        if (profileWorldEepLighting && profileWorldCamera && !LLPipeline::CameraOffset &&
            firedodo_display_environment::current && gPipeline.mRT == &gPipeline.mMainRT)
        {
            eepProof.emplace();
        }
        eepRouteProof = sWorldDrawInputProof;
        skyTextureProof = firedodoSceneGetWorldEepSkyTextureProof();
        if (skyTextureProof)
        {
            const bool forceLegacy = skyTextureProof->forceLegacy;
            *skyTextureProof = {};
            skyTextureProof->forceLegacy = forceLegacy;
            skyTextureProof->viewerFrame = frameNum;
            skyTextureProof->inputRevision = completedEep ? completedEep->revision : 0u;
        }
        typedEepRevision = 0;
        auto* const eepLightingReadProof = firedodoSceneGetWorldEepLightingReadProof();
        pbrSkyLightingReady = snapshotNativePbrSkyLighting(pbrSkyLighting, completedEep,
            eepProof ? &*eepProof : nullptr, eepRouteProof ? &typedEepRevision : nullptr, eepLightingReadProof);
        if (!pbrSkyLightingReady) pbrSkyLighting.classicMode = -1.f;
        displayAndExposurePolicy = {};
        displayAndExposurePolicyReady = snapshotNativeDisplayAndExposurePolicy(displayAndExposurePolicy);
        if (!displayAndExposurePolicyReady)
        {
            static LLCachedControl<bool> fallbackSnapNoPostCtrl(gSavedSettings, "RenderSnapshotNoPost", false);
            static LLCachedControl<U32> fallbackFsaaCtrl(gSavedSettings, "RenderFSAAType", 0u);
            displayAndExposurePolicy.noPost =
                gSnapshotNoPost || (gSnapshot && static_cast<bool>(fallbackSnapNoPostCtrl));
            const U32 fbFsaa = static_cast<U32>(fallbackFsaaCtrl);
            displayAndExposurePolicy.fsaaMode = (fbFsaa == 1u || fbFsaa == 2u) ? fbFsaa : 0u;
            displayAndExposurePolicy.dofFovRadians = std::isfinite(fovY) ? std::clamp(fovY, 0.05f, 3.05f) : 1.04719755f;
        }

        showDebugAlpha = LLDrawPoolAlpha::sShowDebugAlpha && !gCubeSnapshot;
        frameGtaoEnabled =
            !displayAndExposurePolicy.noPost &&
            !gCubeSnapshot &&
            LLPipeline::RenderDeferredSSAO &&
            LLPipeline::RenderUseGTAO;
        frameSsaoFactor = std::isfinite(LLPipeline::RenderSSAOFactor)
            ? std::clamp(LLPipeline::RenderSSAOFactor, 0.01f, 100.0f)
            : 1.0f;
        const float rawSsaoEffectX = LLPipeline::RenderSSAOEffect.mV[0];
        // Paket 3: Stock SL RenderSSAOEffect.x (default 0.80) is the occluded brightness floor
        // (1.0 = no darkening, 0.80 = keep 80% ambient / max 20% darkening). Convert to darkening
        // strength (1 - floor) for firedodoSampleScreenGtao's lerp(1.0, rawGtao, effect).
        const float ssaoKeepFloor = std::isfinite(rawSsaoEffectX)
            ? std::clamp(rawSsaoEffectX, 0.0f, 1.0f)
            : 0.8f;
        frameSsaoEffect = std::clamp(1.0f - ssaoKeepFloor, 0.0f, 1.0f);
        const float configuredGtaoRadius = LLPipeline::RenderGTAORadius;
        frameGtaoRadiusMeters = std::isfinite(configuredGtaoRadius)
            ? std::clamp(configuredGtaoRadius, 0.25f, 3.5f)
            : 0.85f;
        const float rawSsaoMaxScale = static_cast<float>(LLPipeline::RenderSSAOMaxScale);
        frameSsaoMaxScale = std::isfinite(rawSsaoMaxScale)
            ? std::clamp(rawSsaoMaxScale, 1.0f, 4096.0f)
            : 64.0f;

        sFrameEmittedRiggedSlices.clear();

        static LLCachedControl<bool> traceSelectedPbrFace(gSavedSettings, "FiredodoD3D12TraceSelectedPbrFace", false);
        static std::chrono::steady_clock::time_point nextPbrTrace;
        const bool samplePbrFace = traceSelectedPbrFace && !gSnapshot && tSceneStart >= nextPbrTrace;
        if (samplePbrFace) nextPbrTrace = tSceneStart + std::chrono::milliseconds(1337);
        const LLFace* const selectedPbrTraceCandidate = samplePbrFace ? getSelectedWorldTraceFace() : nullptr;
        const LLTextureEntry* const selectedPbrTraceEntry = selectedPbrTraceCandidate
            ? selectedPbrTraceCandidate->getTextureEntry() : nullptr;
        tracedPbrFace = selectedPbrTraceEntry && selectedPbrTraceEntry->getGLTFRenderMaterial()
            ? selectedPbrTraceCandidate : nullptr;
        pbrTrace.reset();
        tracedPbrDrawIndex.reset();
        tracedBatchCount = 0u;
        if (tracedPbrFace)
        {
            pbrTrace.emplace();
            const LLViewerObject* object = tracedPbrFace->getViewerObject();
            *pbrTrace << std::setprecision(9) << " localId=" << object->getLocalID()
                      << " te=" << tracedPbrFace->getTEOffset() << " elapsed="
                      << static_cast<F64>(LLFrameTimer::getElapsedSeconds())
                      << " textureAnim=" << tracedPbrFace->isState(LLFace::TEXTURE_ANIM)
                      << " virtualSize=" << tracedPbrFace->getVirtualSize() << " faceMatrix=";
            appendPbrTraceMatrix(*pbrTrace, tracedPbrFace->mTextureMatrix);
            if (const auto* volume = fastAsVolume(object); volume && volume->mTextureAnimp)
            {
                *pbrTrace << " animMode=" << static_cast<U32>(volume->mTexAnimMode)
                          << " animFace=" << static_cast<S32>(volume->mTextureAnimp->mFace)
                          << " animRate=" << volume->mTextureAnimp->mRate;
            }
            const auto* entry = tracedPbrFace->getTextureEntry();
            const auto* material = entry->getGLTFRenderMaterial();
            appendPbrTraceMaterial(*pbrTrace, *material);
            if (const auto* fetchedMaterial = dynamic_cast<const LLFetchedGLTFMaterial*>(material))
            {
                const auto* authored = entry->getGLTFMaterial();
                const auto* materialOverride = entry->getGLTFMaterialOverride();
                *pbrTrace << " overridePresent=" << (materialOverride != nullptr)
                          << " separateRenderMaterial=" << (material != authored);
                const auto traceRole = [&](const char* roleName, U32 role, const LLViewerFetchedTexture* texture)
                {
                    *pbrTrace << ' ' << roleName << "Identity=[fetched=" << (texture != nullptr);
                    if (texture)
                    {
                        const LLUUID& id = texture->getID();
                        *pbrTrace << ",authoredMatch=" << (authored && authored->mTextureId[role] == id)
                                  << ",effectiveMatch=" << (material->mTextureId[role] == id)
                                  << ",overrideMatch=" << (materialOverride && materialOverride->mTextureId[role] == id);
                    }
                    *pbrTrace << ']';
                };
                traceRole("base", LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR, fetchedMaterial->mBaseColorTexture.get());
                traceRole("normal", LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL, fetchedMaterial->mNormalTexture.get());
                traceRole("orm", LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS, fetchedMaterial->mMetallicRoughnessTexture.get());
                traceRole("emissive", LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE, fetchedMaterial->mEmissiveTexture.get());
                auto* base = fetchedMaterial->mBaseColorTexture.get();
                const bool baseRegistered = base && tracedPbrFace->getTexture(LLRender::BASECOLOR_MAP) == base;
                *pbrTrace << " pixelArea=" << tracedPbrFace->getPixelArea() << " baseRegistered=" << baseRegistered;
                if (base)
                {
                    LL_INFOS("Firedodo") << "D3D12PbrFetchTrace frame=" << frameNum
                        << " localId=" << object->getLocalID() << " te=" << tracedPbrFace->getTEOffset()
                        << " role=base" << LL_ENDL;
                    base->dump();
                }
            }
        }

        reverseMainDepth = nativeMainReverseZTrialEnabled();
        viewMat = {}; projMat = {}; viewProjMat = {}; invViewProjMat = {};
        jitterPx = {0.0f, 0.0f};
        // Match Firestorm's active camera orientation and perspective projection exactly (zero unrequested jitter)
        if (cam)
        {
            viewMat = {
                 right.mV[0],  right.mV[1],  right.mV[2], 0.0f,
                 up.mV[0],     up.mV[1],     up.mV[2],    0.0f,
                -fwd.mV[0],   -fwd.mV[1],   -fwd.mV[2],   0.0f,
                 0.0f,         0.0f,         0.0f,        1.0f};

            const float yScale = 1.0f / std::tan(std::max(0.05f, std::min(3.05f, fovY)) * 0.5f);
            const float xScale = yScale / std::max(0.05f, aspect);
            const float zRangeScale = reverseMainDepth ? zNear / (zFar - zNear) : zFar / (zNear - zFar);
            const float zRangeOffset = (zNear * zFar) / (reverseMainDepth ? zFar - zNear : zNear - zFar);

            const bool mainWorldProjection = camera_projection && camera_projection->mainWorld;
            bool profileSnapshotProjection = false;
            bool forceLegacySnapshotProjection = false;
            if (camera_projection && !mainWorldProjection)
            {
                static const bool profile = [] {
                    const char* value = std::getenv("FIREDODO_D3D12_PROFILE_SNAPSHOT_PROJECTION");
                    return value && value[0] == '1' && value[1] == '\0';
                }();
                static const bool forceLegacy = [] {
                    const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_SNAPSHOT_PROJECTION");
                    return value && value[0] == '1' && value[1] == '\0';
                }();
                profileSnapshotProjection = profile;
                forceLegacySnapshotProjection = profile && forceLegacy;
            }
            bool profileMainWorldProjection = false;
            bool forceLegacyMainWorldProjection = false;
            const bool staleMainWorldProjection = mainWorldProjection &&
                (camera_projection->publishRevision == 0 ||
                 camera_projection->publishRevision != get_current_projection_revision());
            if (mainWorldProjection)
            {
                static const bool profile = [] {
                    const char* value = std::getenv("FIREDODO_D3D12_PROFILE_MAIN_WORLD_PROJECTION");
                    return value && std::strcmp(value, "1") == 0;
                }();
                static const bool forceLegacy = [] {
                    const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_MAIN_WORLD_PROJECTION");
                    return value && std::strcmp(value, "1") == 0;
                }();
                profileMainWorldProjection = profile;
                forceLegacyMainWorldProjection = profile && forceLegacy;
            }
            const auto* prepared = forceLegacySnapshotProjection || forceLegacyMainWorldProjection ||
                staleMainWorldProjection ? nullptr : camera_projection;
            const float projectionX = prepared ? prepared->xScale : gGLProjection[0];
            const float projectionY = prepared ? prepared->yScale : gGLProjection[5];
            const float offsetX = prepared ? prepared->xOffset : gGLProjection[8];
            const float offsetY = prepared ? prepared->yOffset : gGLProjection[9];
            const float perspectiveW = prepared ? prepared->perspectiveW : gGLProjection[11];
            const bool perspective = std::abs(perspectiveW + 1.0f) < 0.05f &&
                std::abs(projectionX) > 1e-4f && std::abs(projectionY) > 1e-4f;
            if (perspective)
            {
                projMat = {
                    projectionX, 0.0f,        offsetX,      0.0f,
                    0.0f,        projectionY, offsetY,      0.0f,
                    0.0f,        0.0f,        zRangeScale,  zRangeOffset,
                    0.0f,        0.0f,       -1.0f,         0.0f};
            }
            else
            {
                const float zoom = std::max(1.0f, cam->getZoomFactor());
                float shearX = 0.0f;
                float shearY = 0.0f;
                if (zoom > 1.0f)
                {
                    const int tiles = std::max(1, static_cast<int>(std::ceil(zoom)));
                    const int sub = std::max(0, static_cast<int>(cam->getZoomSubRegion()));
                    const int posY = sub / tiles;
                    const int posX = sub - posY * tiles;
                    const float offset = zoom - 1.0f;
                    shearX = -(offset - static_cast<float>(posX) * 2.0f);
                    shearY = -(offset - static_cast<float>(posY) * 2.0f);
                }
                projMat = {
                    xScale * zoom, 0.0f,          shearX,      0.0f,
                    0.0f,          yScale * zoom, shearY,      0.0f,
                    0.0f,          0.0f,          zRangeScale, zRangeOffset,
                    0.0f,          0.0f,         -1.0f,        0.0f};
            }
            if (profileSnapshotProjection)
            {
                std::array<U32, 16> projectionBits{};
                static_assert(sizeof(projectionBits) == sizeof(projMat));
                std::memcpy(projectionBits.data(), projMat.data(), sizeof(projMat));
                std::ostringstream encodedProjection;
                encodedProjection << projectionBits.front();
                for (std::size_t i = 1; i < projectionBits.size(); ++i)
                {
                    encodedProjection << ',' << projectionBits[i];
                }
                LL_INFOS("Firedodo") << "D3D12SnapshotProjection v=2 frame=" << frameNum
                    << " route=" << (perspective ? (prepared ? "owned" : "legacy") : "fallback")
                    << " zoom=" << camera_projection->zoomFactor
                    << " subregion=" << camera_projection->zoomSubregion
                    << " lateral=" << projMat[0] << ',' << projMat[5] << ',' << projMat[2] << ',' << projMat[6]
                    << " bits=" << encodedProjection.str()
                    << LL_ENDL;
            }
            if (profileMainWorldProjection)
            {
                const auto bits = [](F32 value) { return std::bit_cast<U32>(value); };
                LL_INFOS("Firedodo") << "D3D12MainWorldProjection v=1 frame=" << frameNum
                    << " route=" << (perspective ? (prepared ? "owned" : "legacy") : "fallback")
                    << " reason=" << (staleMainWorldProjection ? "stale" :
                                      forceLegacyMainWorldProjection ? "forced" : "current")
                    << " authored=" << bits(camera_projection->xScale) << ',' << bits(camera_projection->yScale)
                    << ',' << bits(camera_projection->xOffset) << ',' << bits(camera_projection->yOffset)
                    << ',' << bits(camera_projection->perspectiveW)
                    << " selected=" << bits(projectionX) << ',' << bits(projectionY)
                    << ',' << bits(offsetX) << ',' << bits(offsetY) << ',' << bits(perspectiveW)
                    << LL_ENDL;
            }
            jitterPx = {0.0f, 0.0f};
            viewProjMat = multiplyMatrix4x4RowMajor(projMat, viewMat);
            (void)invertMatrix4x4RowMajor(viewProjMat, invViewProjMat);
        }
        else
        {
            buildD3D12CameraViewProjection(
                camFwdArr,
                camUpArr,
                fovY,
                aspect,
                zNear,
                zFar,
                reverseMainDepth,
                std::max<U32>(1u, width),
                std::max<U32>(1u, height),
                frameNum,
                viewMat,
                projMat,
                viewProjMat,
                invViewProjMat,
                jitterPx);
        }

        const float fovZoomFactor = std::clamp(
            std::isfinite(projMat[5]) ? (std::fabs(projMat[5]) / 1.7320508f) : 1.0f,
            1.0f,
            8.0f);
        bool isAltOrbitInspect = false;
        cameraInspectFocusWorld = {
            camOriginArr[0] + camFwdArr[0] * 8.0f,
            camOriginArr[1] + camFwdArr[1] * 8.0f,
            camOriginArr[2] + camFwdArr[2] * 8.0f};
        if (LLWorld::instanceExists() && gAgent.getRegion() != nullptr && isAgentAvatarValid())
        {
            const LLVector3 agentPos = gAgent.getPositionAgent();
            if (agentPos.isFinite())
            {
                const float orbitDist = (orig - agentPos).magVec();
                if (std::isfinite(orbitDist) && orbitDist > 6.0f)
                {
                    isAltOrbitInspect = true;
                }
            }
            const LLVector3d focusGlobal = gAgentCamera.getFocusGlobal();
            const LLVector3 focusAgent = gAgent.getPosAgentFromGlobal(focusGlobal);
            if (focusAgent.isFinite())
            {
                cameraInspectFocusWorld = {focusAgent.mV[0], focusAgent.mV[1], focusAgent.mV[2]};
            }
        }
        const bool isZoomOrOrbitInspect = (fovZoomFactor > 1.15f) || isAltOrbitInspect;
        const float effectiveInspectFovRad = std::isfinite(fovY) ? std::clamp(fovY, 0.05f, 3.05f) : 1.04719755f;
        firedodoSetD3D12CameraZoomInspectState(
            isZoomOrOrbitInspect,
            cameraInspectFocusWorld.data(),
            effectiveInspectFovRad);
        camZoomFactor = std::max(fovZoomFactor, isAltOrbitInspect ? 2.0f : 1.0f);
        camZoomFactorSq = camZoomFactor * camZoomFactor;

        sPlanarMirrorCandidateIndices.clear();
        sFrameTrackedVelocityDraws.clear();
        sStaticRegionRenderMatPtrs.clear();
        sFrameMovingMatPtrs.clear();
        sFrameVisibleAlphaMaskMarkedCount = 0u;
        sFrameNeighborAlphaBoostedCount = 0u;
        sFrameClassicLindenTreesCount = 0u;
        sFrameGpuTexMatrixDrawsCount = 0u;
        sFrameParticleDynDrawsCount = 0u;
        sFrameParticleDynBytesCount = 0u;
        sFramePreWaterAlphaCount = 0u;
        sFramePostWaterAlphaCount = 0u;
        sFramePreWaterBodyDepthCount = 0u;
        sFrameStraddlingWaterAlphaCount = 0u;
        sFrameWaterRegionDiscontinuitiesCount = 0u;

        // Helper to resolve or stage resident world textures from NativeCopyTextureCache / LLViewerTexture / LLImageRaw / NativeD3D12UiEngine on the main thread
        constexpr U32 kMaxTextureUploadsPerFrame = 64u;
        constexpr U32 kMaxTexturePollsPerFrame = 4096u;
        static const bool kInit_profileStep2a = [] {
            const auto* value = std::getenv("FIREDODO_D3D12_PROFILE_STEP2A");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        profileStep2a = kInit_profileStep2a;
        static const bool profileRawAdmission = [] {
            const auto* value = std::getenv("FIREDODO_D3D12_PROFILE_STEP2A_RAW_ADMISSION");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        std::optional<firedodo_step2a_raw::Work> rawAdmissionWork;
        if (profileStep2a && profileRawAdmission)
        {
            rawAdmissionWork.emplace();
            firedodo_step2a_raw::pending.state = nullptr;
        }
        step2aResolutionProfile = {};
        activeStep2aProfile = nullptr;
        frameStep2aRetainedCaptures = 0u;
        frameRiggedUploadNew = 0u;
        frameRiggedUploadGeom = 0u;
        frameRiggedUploadBake = 0u;
        frameDeferredBakeSlices = 0u;
        frameRiggedUploadAsync = 0u;
        frameAvatarWakesDeferred = 0u;
        frameOwnerHierarchyMode = 0u;

        SceneWorldTexResolverInit texResolverInit{};
        texResolverInit.camOriginArr = camOriginArr;
        texResolverInit.camZoomFactor = camZoomFactor;
        texResolverInit.viewportHeight = height;
        texResolverInit.projMat5 = projMat[5];
        texResolverInit.frameNum = frameNum;
        texResolverInit.isZoomOrOrbitInspect = isZoomOrOrbitInspect;
        texResolverInit.maxTextureUploadsPerFrame = kMaxTextureUploadsPerFrame;
        texResolverInit.maxTexturePollsPerFrame = kMaxTexturePollsPerFrame;
        texResolverInit.harvestedTextureKeys = &harvestedTextureKeys;
        texResolverInit.frameVisibleAlphaMaskMarkedCount = &sFrameVisibleAlphaMaskMarkedCount;
        texResolverInit.frameNeighborAlphaBoostedCount = &sFrameNeighborAlphaBoostedCount;
        texResolverInit.activeStep2aProfilePtr = &activeStep2aProfile;
        texResolverInit.rawAdmissionWork = rawAdmissionWork ? &*rawAdmissionWork : nullptr;
        SceneWorldTexResolver texResolver(texResolverInit);
        texResolverPtr = &texResolver;

        curSceneElapsedSec = texResolver.curSceneElapsedSec;
        inInitialWarmupWindow = texResolver.inInitialWarmupWindow;
        isCameraMovingForBudget = texResolver.isCameraMovingForBudget;
        sceneBc5Trial = texResolver.sceneBc5Trial;
        traceWorldTextureDemand = texResolver.traceWorldTextureDemand;
        selectedWorldMedia = texResolver.selectedWorldMedia;

        selectionFaceOverlay = {};
        const auto highlightChannel = LLPipeline::sRenderHighlightTextureChannel;
        if (!gSnapshot && LLSelectMgr::getInstance()->getTEMode())
        {
            selectionFaceOverlay.highlightChannel = static_cast<S32>(highlightChannel);
            selectionFaceOverlay.enabled = gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_SELECTED) &&
                (highlightChannel == LLRender::DIFFUSE_MAP || highlightChannel == LLRender::BASECOLOR_MAP ||
                 highlightChannel == LLRender::METALLIC_ROUGHNESS_MAP || highlightChannel == LLRender::GLTF_NORMAL_MAP ||
                 highlightChannel == LLRender::EMISSIVE_MAP || highlightChannel == LLRender::NUM_TEXTURE_CHANNELS);
            if (selectionFaceOverlay.enabled && !LLSelectMgr::getInstance()->getSelection()->isEmpty())
            {
                // Resolve this editor asset before world textures consume the frame's poll and upload budget.
                if (auto* selectorImage = LLViewerTextureManager::getFetchedTexture(IMG_FACE_SELECT,
                        FTT_DEFAULT, true, LLGLTexture::BOOST_HIGH))
                {
                    // Keep using native world uploads. BOOST_UI would route the raw image away from them.
                    if (selectorImage->getID() != IMG_DEFAULT && selectorImage->getBoostLevel() < LLGLTexture::BOOST_HIGH)
                    {
                        selectorImage->setBoostLevel(LLGLTexture::BOOST_HIGH);
                    }
                    const U64 key = worldTextureKeyForTex(selectorImage);
                    const U32 slot = resolveWorldTextureSrvSlot(selectorImage, 0u, false, 128u);
                    if (harvestedTextureKeys.matchesWorldSlotKey(slot, key))
                    {
                        selectionFaceOverlay.textureSlot = slot;
                        selectionFaceOverlay.textureKey = key;
                    }
                }
            }
        }

        constexpr U32 kMaxRiggedVertsPerFrame = 589824u;
        constexpr U32 kMaxTotalCpuRiggedVertsPerFrame = kMaxEmergencyCpuSkinnedVertsPerFrame;
        totalRiggedVertsSkinned = 0u;
        sPerAvatarCpuRiggedVerts.resetFrame();

        // Each GBuffer harvest packs fresh dynamic buffers, including snapshots that share a viewer frame.
        dynamicSceneSerial = ++nextDynamicSceneSerial;
        pbrRoleUvTrial = pbrRoleUvTrialEnabled();
        mergedVerts.clear();
        mergedIndices.clear();
        mergedDraws.clear();
        mergedDrawVelocityKeys.clear();
        mergedPbrRoleUvPairs.clear();

        persistentGpuSceneWant = []() noexcept -> bool {
            if (const char* envVal = std::getenv("FIREDODO_D3D12_PERSISTENT_GPU_SCENE"))
            {
                if (std::strcmp(envVal, "0") == 0 || std::strcmp(envVal, "off") == 0 || std::strcmp(envVal, "false") == 0)
                {
                    return false;
                }
                if (std::strcmp(envVal, "1") == 0 || std::strcmp(envVal, "on") == 0 || std::strcmp(envVal, "true") == 0)
                {
                    return true;
                }
            }
            return gSavedSettings.controlExists("RenderD3D12PersistentGpuScene")
                ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12PersistentGpuScene"))
                : true;
        }();
        firedodo_d3d12_gpu_scene::setPersistentGpuSceneEnabledMainThread(persistentGpuSceneWant);
        float effectiveLodFactor = LLVOVolume::sLODFactor;
        if (LLVOVolume::sDistanceFactor > 0.01f)
        {
            effectiveLodFactor /= LLVOVolume::sDistanceFactor;
        }
        static LLCachedControl<bool> sIgnoreFovZoomForLods(gSavedSettings, "IgnoreFOVZoomForLODs", false);
        if (!sIgnoreFovZoomForLods && LLViewerCamera::getInstance())
        {
            const F32 curFov = LLViewerCamera::getInstance()->getDefaultFOV();
            if (curFov > 0.05f)
            {
                effectiveLodFactor *= (DEFAULT_FIELD_OF_VIEW / curFov);
            }
        }
        firedodo_d3d12_gpu_scene::mainThreadStagedVolumeLodFactor() = std::max(0.1f, effectiveLodFactor);
        stagedPersistentMeta.clear();
        stagedPersistentMeta.reserve(4096u);

        sFramePersistentKeyOccMap.clear();
        sFrameRefreshedDirtyVolKeys.clear();
        sFrameIncompleteMultiLodVols.clear();
        if (!persistentGpuSceneWant)
        {
            sCachedLodSpanMap.clear();
            sCachedVolFaceMultiLodMap.clear();
            sSliceKeyToMultiLodMap.clear();
            firedodo_d3d12_gpu_scene::clearPersistentVolumeLodRegistry();
        }
        sPendingExactWorldTrans = {0.0f, 0.0f, 0.0f};
        sPendingExactWorldTransValid = false;
        sPendingMultiLodSliceKey = 0u;
        sPendingVolObjKey64 = 0u;
        impostorBakeVerts.clear();
        impostorBakeIndices.clear();
        impostorBakeDraws.clear();
        impostorBakeJobs.clear();
        impostorBillboards.clear();
        proxyMaterialDraws.clear();
        proxyMaterialDrawsAnyTexMatrix = false;
        if (impostorBakeVerts.capacity() > 131072u)
        {
            std::vector<D3D12NativeSceneVertex>().swap(impostorBakeVerts);
        }
        if (impostorBakeIndices.capacity() > 524288u)
        {
            std::vector<U32>().swap(impostorBakeIndices);
        }
        impostorBillboards.reserve(128u);
        sBakeEmittedVbRanges.clear();
        sBakeRedirect = {};
        activeHarvestAvatarDecIdx = 0u;
        activeHarvestDynamicShadowCaster = false;
        if (mergedVerts.capacity() > 1048576u)
        {
            std::vector<D3D12NativeSceneVertex>().swap(mergedVerts);
        }
        if (mergedIndices.capacity() > 4194304u)
        {
            std::vector<U32>().swap(mergedIndices);
        }
        mergedVerts.reserve(262144u);
        mergedIndices.reserve(786432u);
        mergedDraws.reserve(4096u);
        mergedDrawVelocityKeys.reserve(4096u);
        cameraWaterHeight = 20.0f;


        pbrOpaqueModelOrigin = pbrOpaqueModelOriginEnabled();
        if (!sVboInvalidationHookRegistered.exchange(true, std::memory_order_acq_rel))
        {
            firedodoRegisterVboSerialInvalidatedHook(&onVboSerialInvalidatedHook);
        }
        frameStep2bRiggedFastReplayHits = 0u;
        frameStep2bRiggedFastReplayMisses = 0u;
        if (sLastMultiLodArenaGen != sStaticArenaGeneration)
        {
            clearMultiLodCachesAndRegistry();
        }
        sColdVboLiveSliceCheckFn = +[](
            const LLVertexBuffer* vb,
            uint64_t vboSerial,
            uint32_t vboEpoch,
            uint64_t evictFrameIndex,
            uint64_t minColdFrames) noexcept -> bool {
            if (!vb || vboSerial == 0u || vb->getNumVerts() == 0u)
            {
                return false;
            }
            auto& tls = firedodo_d3d12_scene::sceneGBufferTlsState();
            const U64 curGen = tls.sStaticArenaGeneration;
            U32 uploadedVerts = 0u;
            U32 uploadedIndices = 0u;
            {
                auto& st = nativeCutoverState();
                std::lock_guard<std::mutex> stLock(st.mutex);
                if (st.staticArenaGeneration != curGen ||
                    st.staticArenaUploadedGen != curGen ||
                    !st.directPresentStaticVertexDefault ||
                    !st.directPresentStaticIndexDefault ||
                    !st.staticArenaDeltaVertices.empty() ||
                    !st.staticArenaDeltaIndices.empty())
                {
                    return false;
                }
                uploadedVerts = st.staticArenaGpuUploadedVerts;
                uploadedIndices = st.staticArenaGpuUploadedIndices;
            }
            const auto itKeys = tls.sVboSerialToSliceKeys.find(vboSerial);
            if (itKeys == tls.sVboSerialToSliceKeys.end() || itKeys->second.empty())
            {
                return false;
            }
            try
            {
                std::vector<firedodo_static_vbo_eviction::VertexRange> ranges;
                ranges.reserve(itKeys->second.size());
                bool allInCurrentArena = true;
                bool allReleasedLocal = true;
                for (std::uint64_t sKey : itKeys->second)
                {
                    const auto itSl = tls.staticVboSliceCache.find(sKey);
                    if (itSl == tls.staticVboSliceCache.end())
                    {
                        continue;
                    }
                    const StaticVboSlice& sl = itSl->second;
                    if (sl.vboSerial != vboSerial || sl.vboEpoch != vboEpoch)
                    {
                        continue;
                    }
                    if (sl.arenaGeneration != curGen ||
                        sl.arenaBaseVert < 0 ||
                        static_cast<U64>(sl.arenaBaseVert) + static_cast<U64>(sl.vCount) > static_cast<U64>(uploadedVerts) ||
                        static_cast<U64>(sl.arenaFirstIdx) + static_cast<U64>(sl.emittedIndexCount) > static_cast<U64>(uploadedIndices))
                    {
                        allInCurrentArena = false;
                        break;
                    }
                    if (!sl.localVerts.empty() || !sl.localIndices.empty())
                    {
                        allReleasedLocal = false;
                        break;
                    }
                    if (evictFrameIndex < static_cast<uint64_t>(sl.lastMutatedFrame) + minColdFrames ||
                        evictFrameIndex < static_cast<uint64_t>(sl.lastUvChangeFrame) + minColdFrames)
                    {
                        return false;
                    }
                    ranges.push_back(firedodo_static_vbo_eviction::VertexRange{sl.vStart, sl.vEnd});
                }
                if (!allInCurrentArena || !allReleasedLocal || ranges.empty())
                {
                    return false;
                }
                const bool hasHiddenVerts =
                    (sColdVboHasHiddenVertsFn != nullptr && sColdVboHasHiddenVertsFn(vb));
                if (hasHiddenVerts)
                {
                    firedodoPinVboPreventColdCpuEvictionWithReason(
                        vb, LLVertexBuffer::COLD_PIN_HIDDEN_VERTS);
                }
                const U32 coveredVerts = firedodo_static_vbo_eviction::computeUniqueCoveredVerts(
                    ranges.data(), ranges.size(), vb->getNumVerts());
                firedodo_static_vbo_eviction::VboEvictionCandidateInfo cand{};
                cand.hasValidVbo = true;
                cand.alreadyColdEvicted = vb->isColdCpuEvicted();
                cand.pinnedReasonMask = vb->getColdEvictPinReasonMask();
                cand.vboNumVerts = vb->getNumVerts();
                cand.vboNumIndices = vb->getNumIndices();
                cand.hasHiddenVerts = hasHiddenVerts;
                cand.isVolumePartition = true;
                cand.hasOwningSpatialGroup = true;
                cand.allSlicesInCurrentArenaGen = allInCurrentArena;
                cand.allSlicesReleasedLocalVerts = allReleasedLocal;
                cand.coveredResidentVerts = coveredVerts;
                cand.residentSinceFrame = vb->getLastArenaResidentFrame();
                cand.currentFrame = evictFrameIndex;
                cand.minColdFrames = minColdFrames;
                return firedodo_static_vbo_eviction::evaluateVboEvictionEligibility(
                           cand, firedodo_static_vbo_eviction::isColdCpuVboEvictionEnabled()) ==
                       firedodo_static_vbo_eviction::EvictionRejectReason::Eligible;
            }
            catch (...)
            {
                return false;
            }
        };
        static const bool sColdEvictHooksInstalled = []() noexcept {
            firedodo_static_vbo_eviction::globalCoordinator().setCallbacks(
                &firedodoCanonicalRebuildSpatialGroupForColdVbo,
                &firedodoPinVboPreventColdCpuEvictionWithReason);
            firedodoRegisterColdCpuVboEvictionHooks(
                &firedodoColdVboCanEvictCallback,
                +[](const LLVertexBuffer* vb, bool isColdEvicted) noexcept {
                    if (isColdEvicted)
                    {
                        firedodo_static_vbo_eviction::globalCoordinator().noteVboColdEvicted(vb);
                    }
                    else
                    {
                        firedodo_static_vbo_eviction::globalCoordinator().noteVboRebuiltOrUnEvicted(vb);
                    }
                },
                &firedodoUnregisterColdVboDestroyed,
                &firedodo_static_vbo_eviction::noteColdZeroFillRehydration);
            return true;
        }();
        (void)sColdEvictHooksInstalled;
        staticArenaDrawsEmittedThisFrame = 0u;
        riggedArenaDrawsEmittedThisFrame = 0u;
        sFrameGpuSkinVertsDispatched = 0u;
        sFrameGpuSkinPoseCacheHits = 0u;
        sFrameRiggedWeightedPoseHits = 0u;
        sFrameSelfRiggedSlicesDispatched = 0u;
        sFrameSelfRiggedPoseHits = 0u;
        sFrameSelfRiggedVertsDispatched = 0u;
        sFrameSelfRiggedFirstPoseHash = 0u;
        sFrameRiggedBindUploadVerts = 0u;
        sFrameRiggedBindUploadBytes = 0u;
        sFrameBakeRiggedBindUploadVerts = 0u;
        sFrameBakeRiggedBindUploadBytes = 0u;
        sFrameBakeBurstAvatarId = 0u;
        sFrameAdmittedUploadAvatarIds.clear();
        sFrameGltfMatHashMemo.clear();
        if ((profileClubScene || riggedBindProbe) && !sRiggedBindMissHistory)
        {
            sRiggedBindMissHistory = std::make_unique<RiggedBindMissHistory>();
        }
        bindMissHistory = (profileClubScene || riggedBindProbe) ? sRiggedBindMissHistory.get() : nullptr;
        bakeBindMisses = {};
        bakeBindPressure = {};
        sStaticArenaDeltaVerts.clear();
        sStaticArenaDeltaIndices.clear();
        sStaticArenaCopyVertSpans.clear();
        sStaticArenaCopyIdxSpans.clear();
        sRiggedBindArenaDeltaVerts.clear();
        sRiggedBindArenaDeltaIndices.clear();
        sRiggedBindCopyVertSpans.clear();
        sRiggedBindCopyIdxSpans.clear();
        sFrameGpuSkinJobs.clear();
        sCurrBonePaletteFloat4.clear();
        sPrevBonePaletteFloat4.clear();
        sFrameHasAnyValidPrevBonePalette = false;
        sFrameAvatarSkinPaletteCache.resetFrame();
        sFrameGpuSkinJobs.reserve(256u);
        sCurrBonePaletteFloat4.reserve(8192u);
        sPrevBonePaletteFloat4.reserve(8192u);
        maintainArenasAndResetOnRegionChange();

        scenePassBridgeCtx.rec = this;
        scenePassBridgeCtx.allocArenaFn = [this](const D3D12NativeSceneVertex* v, U32 wv, const U32* ix, U32 wi, S32& bv, U32& fi) -> bool { return allocStaticArenaRawSpan(v, wv, ix, wi, bv, fi); };
        scenePassBridgeCtx.retireArenaFn = [this](S32 bv, U32 vc, U32 fi, U32 ic, U32 rf) { retireStaticArenaRawSpan(bv, vc, fi, ic, rf); };
        scenePassBridgeCtx.enableResolveStep2b = false;
        scenePassCallbacks = {};
        scenePassCallbacks.ctx = &scenePassBridgeCtx;
        scenePassCallbacks.allocStaticArenaRawSpan = [](void* ctx, const D3D12NativeSceneVertex* srcVerts, U32 wantVerts, const U32* srcIndices, U32 wantIndices, S32& outBaseVert, U32& outFirstIdx) -> bool {
            return static_cast<ScenePassBridgeCtx*>(ctx)->allocArenaFn(srcVerts, wantVerts, srcIndices, wantIndices, outBaseVert, outFirstIdx);
        };
        scenePassCallbacks.retireStaticArenaRawSpan = [](void* ctx, S32 baseVert, U32 vertCount, U32 firstIdx, U32 idxCount, U32 retiredAtFrame) noexcept {
            static_cast<ScenePassBridgeCtx*>(ctx)->retireArenaFn(baseVert, vertCount, firstIdx, idxCount, retiredAtFrame);
        };
        scenePassCallbacks.cachedWorldTextureSlotMatchesKey = [](void* ctx, U32 slot, U64 expectedKey, bool isNormalRole) noexcept -> bool {
            return static_cast<ScenePassBridgeCtx*>(ctx)->rec->cachedWorldTextureSlotMatchesKey(slot, expectedKey, isNormalRole);
        };
        scenePassCallbacks.resolveWorldTextureSrvSlot = [](void* ctx, LLViewerTexture* tex, U32 fallbackSlot, bool isPriorityAvatarTex, U32 qualityGoalDim, bool isGltfNormal, bool requiresAlphaChannel) -> U32 {
            return static_cast<ScenePassBridgeCtx*>(ctx)->rec->resolveWorldTextureSrvSlot(tex, fallbackSlot, isPriorityAvatarTex, qualityGoalDim, isGltfNormal, requiresAlphaChannel);
        };
        scenePassCallbacks.pushMergedDraw = [](void* ctx, const D3D12NativeMeshDrawItem& srcDraw, std::uint64_t velocityKey, bool isFoliageCard, bool alreadySanitized) {
            static_cast<ScenePassBridgeCtx*>(ctx)->rec->pushMergedDraw(srcDraw, velocityKey, isFoliageCard, alreadySanitized);
        };
        scenePassCallbacks.resolveStep2bCachedObj = [](void* ctx, CachedStep2bCandidate& ce) noexcept -> LLViewerObject* {
            auto* bctx = static_cast<ScenePassBridgeCtx*>(ctx);
            return bctx->enableResolveStep2b ? bctx->rec->resolveStep2bCachedObj(ce) : nullptr;
        };

        SceneTerrainPassOutput terrainOut{};
        firedodoSceneHarvestTerrainAndWaterSpans(
            SceneTerrainPassInput{
                camOriginArr,
                zFar,
                frameNum,
                sStaticArenaGeneration,
                identityCamRelMatrix,
                scenePassCallbacks,
                mergedVerts,
                mergedIndices,
                staticArenaDrawsEmittedThisFrame,
                cameraWaterHeight,
                sActiveRegionWaterSpans,
                sFrameTerrainRegions,
                sFrameRegionWaterEntries,
                sFrameHomeWaterZ,
                sFrameCameraInsideWaterExclusion,
                sStaticRegionRenderMatPtrs,
            },
            terrainOut);
        region = terrainOut.region;
        waterHeight = terrainOut.waterHeight;
        staticVertsEmitted = terrainOut.staticVertsEmitted;
        staticIndicesEmitted = terrainOut.staticIndicesEmitted;

        staticDrawsEmitted = mergedDraws.size();

        // Deferred lock-free dynamic packing queue & per-avatar rigged submesh ordering (#116 Section 1C & #118 Section 1.2)
        plannedDynVerts = mergedVerts.size();
        plannedDynIndices = mergedIndices.size();
        sPendingDynPackJobs.clear();
        sUncachedDynStagingVerts.clear();
        sUncachedDynStagingIndices.clear();
        sRetainedDynPackVertVecs.clear();
        sRetainedDynPackIdxVecs.clear();
        if (sPendingDynPackJobs.capacity() < 512u) sPendingDynPackJobs.reserve(512u);




        sAvatarRiggedSubmeshCounter.clear();


        frameVboStamps.clear();

        // Track which region-scoped 64-bit object keys, LLDrawables, and LLVertexBuffer ranges have already been emitted in O(1)
        // using zero-allocation flat open-addressed stamp tables (clear() is 1 CPU instruction, 0 malloc/free)
        renderedObjKeys64.clear();
        renderedDrawables.clear();
        sStep2aDirtyVisibleVolumes.clear();

        renderedDrawKeys.clear();
        renderedExactVbRanges.clear();
        renderedVbIntervalHeads.clear();
        renderedVbIntervalNodes.clear();
        renderedVbIntervalNodes.reserve(8192u);
        renderedVbCoverHeads.clear();
        renderedVbCoverNodes.clear();
        renderedVbCoverNodes.reserve(4096u);
        hiddenVbIntervalHeads.clear();
        sColdVboHasHiddenVertsFn = +[](const LLVertexBuffer* vb) noexcept -> bool {
        return vb != nullptr && firedodo_d3d12_scene::sceneGBufferTlsState().hiddenVbIntervalHeads.findPtr(vb) != nullptr;
        };
        hiddenVbIntervalNodes.clear();
        hiddenVbIntervalNodes.reserve(1024u);

        // 2A. Harvest directly from Firestorm's frustum-culled Render Maps & Alpha Groups (updated by cull/stateSort/prerender)
        waterDrawsEmitted = 0u;

        // An arena generation describes the buffers, not the lifetime of each allocation.
        // A slice can be retired/reused without changing the arena generation. Cached
        // draw offsets must still belong to the live slice before any fast replay.


        // Allocation pressure can reclaim idle bind ranges regardless of bake age.
        // Honors FIREDODO_D3D12_ASYNC_RIGGED_PACK=0|1 and FIREDODO_D3D12_FORCE_ASYNC_RIGGED_PACK=1
        // (explicit GPU gate test override under gHeadlessClient while keeping headless default sync=0).
        pruneStaticAndRiggedSliceCaches();

        pbrEmissiveRgbTrial = pbrEmissiveRgbTrialEnabled();
        pbrAuthoredMaskTrial = pbrAuthoredMaskTrialEnabled();

        glowVbIntervalHeads.clear();
        glowVbIntervalNodes.clear();
        glowVbIntervalNodes.reserve(512u);

        activeHarvestPassType = 0u;
        activeHarvestIsParticle = false;
        activeHarvestParticleGroupId = 0u;
        activeHarvestParticleSpatialGroupKey = 0u;
        activeHarvestDebugInvisibleRed = false;
        lastAppendedStaticSliceKey = 0u;

        const bool allowMainMouselookSelfCull =
            !LLPipeline::sReflectionRender &&
            !gPipeline.mHeroProbeManager.isMirrorPass();
        hideSelfAvatarInMainView =
            allowMainMouselookSelfCull && !gAgent.needsRenderAvatar();
        hideSelfHeadInMainView =
            allowMainMouselookSelfCull && !gAgent.needsRenderHead();
        selfInMouselookMainView =
            allowMainMouselookSelfCull && gAgentCamera.cameraMouselook();
        retainMouselookHiddenSelfDraws = false;
        activeHarvestHideInMainCameraView = false;
        sSelfHiddenMouselookObjIds.clear();
        sSelfHiddenMouselookDrawables.clear();
        if (selfInMouselookMainView && !hideSelfAvatarInMainView && isAgentAvatarValid() && !gAgentAvatarp->isDead())
        {
            static thread_local std::vector<LLViewerObject*> sMouselookHideStack;
            for (const auto& attPair : gAgentAvatarp->mAttachmentPoints)
            {
                const LLViewerJointAttachment* attPt = attPair.second;
                if (!attPt || attPt->getIsHUDAttachment() || attPt->mAttachedObjects.empty()) continue;
                if (attPt->getVisibleInFirstPerson()) continue;
                for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
                {
                    if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                    sMouselookHideStack.clear();
                    sMouselookHideStack.push_back(attRoot.get());
                    while (!sMouselookHideStack.empty())
                    {
                        LLViewerObject* curObj = sMouselookHideStack.back();
                        sMouselookHideStack.pop_back();
                        if (!curObj || curObj->isDead() || curObj->isHUDAttachment()) continue;
                        const U32 lid = static_cast<U32>(curObj->getLocalID());
                        if (lid != 0u)
                        {
                            sSelfHiddenMouselookObjIds.insert(lid);
                        }
                        if (LLDrawable* cd = curObj->mDrawable.get(); cd != nullptr && !cd->isDead())
                        {
                            sSelfHiddenMouselookDrawables.insert(reinterpret_cast<std::uintptr_t>(cd));
                            if (LLSpatialBridge* br = cd->getSpatialBridge(); br != nullptr && !br->isDead())
                            {
                                sSelfHiddenMouselookDrawables.insert(reinterpret_cast<std::uintptr_t>(br));
                            }
                        }
                        for (const LLPointer<LLViewerObject>& childObj : curObj->getChildren())
                        {
                            if (childObj.notNull() && !childObj->isDead() && !childObj->isHUDAttachment())
                            {
                                sMouselookHideStack.push_back(childObj.get());
                            }
                        }
                    }
                }
            }
        }



        tStep2aStart = std::chrono::steady_clock::now();
        drawsBeforeStep2A = mergedDraws.size();

        step2aProbeSample = {};
        probeProfile = profileStep2aProbes ? &step2aProbeSample : nullptr;

        sLocalProbes.clear();
        sMatchedPlanarMirrors.clear();
        sCoplanarMirrorAnchors.clear();
        planarMirrorActive = false;
        firedodoResetFramePlanarMirrorPortal();
        planarMirrorPlaneWorld = {0.0f, 0.0f, 1.0f, 0.0f};
        planarMirrorViewProj = viewProjMat;
        float planarMirrorIntensity = 1.0f;
        planarMirrorOriginWorld = {};
        planarMirrorRadius = 0.0f;
        {
            static LLCachedControl<bool> sRenderReflectionObject(gSavedSettings, "RenderReflectionProbeShowTransparent", false);
            static LLCachedControl<bool> sRenderMirrors(gSavedSettings, "RenderMirrors", false);
            static LLCachedControl<bool> sRenderPlanarMirrors(gSavedSettings, "RenderPlanarMirrors", true);
            static LLCachedControl<F32> sRenderHeroProbeDistance(gSavedSettings, "RenderHeroProbeDistance", 16.0f);
            static const bool forceLegacyManualProbeDiscovery = [] {
                const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_MANUAL_PROBE_DISCOVERY");
                return value && value[0] == '1' && value[1] == '\0';
            }();
            const bool useManualProbeIndex = firedodoIsNativeD3D12ZeroGlModeActive() && !forceLegacyManualProbeDiscovery;
            const bool hideProbeGeometry = !(LLDrawPoolAlpha::sShowDebugAlpha && sRenderReflectionObject);
            const S32 numObjsForProbes = gObjectList.getNumObjects();
            const auto discoveryStart = probeProfile ? ClubClock::now() : ClubClock::time_point{};
            if (probeProfile) probeProfile->manualObjectCount = static_cast<U32>(numObjsForProbes);
            const U32 curProbeDeadCount = static_cast<U32>(gObjectList.mNumDeadObjects);
            const U64 probeFrameU64 = static_cast<U64>(LLFrameTimer::getFrameCount());
            static thread_local FiredodoFlatStampSet<U32, 2048u> sSeenManualProbeLocalIds;
            static thread_local S32 sManualProbeRollCursor = 0;
            sSeenManualProbeLocalIds.clear();
            auto appendManualProbeIfEligible = [&](LLViewerObject* obj) {
                if (obj && !obj->isDead() && (obj->mReflectionProbe.notNull() || obj->isReflectionProbe()))
                {
                    const U32 lid = static_cast<U32>(obj->getLocalID());
                    if (lid != 0u && sSeenManualProbeLocalIds.contains(lid))
                    {
                        return;
                    }
                    if (lid != 0u)
                    {
                        sSeenManualProbeLocalIds.insert(lid);
                    }
                    LLVOVolume* vovol = fastAsVolume(obj);
                    CachedManualProbeEntry entry{};
                    entry.objectId = obj->getID();
                    entry.localId = lid;
                    entry.isBox = vovol && vovol->getReflectionProbeIsBox();
                    entry.isMirror = vovol && vovol->getReflectionProbeIsMirror();
                    entry.ambiance = vovol ? vovol->getReflectionProbeAmbiance() : 0.0f;
                    sCachedManualProbeObjects.push_back(std::move(entry));
                }
            };
            auto visitManualProbeWindow = [&](S32 first, S32 last) {
                if (useManualProbeIndex)
                {
                    if (probeProfile) ++probeProfile->manualRegistryWindows;
                    const auto& slots = firedodo_manual_probe::currentSlots();
                    const auto end = slots.lower_bound(last);
                    for (auto probe = slots.lower_bound(first); probe != end; ++probe)
                    {
                        if (probeProfile) ++probeProfile->manualRegistryVisits;
                        appendManualProbeIfEligible(probe->second);
                    }
                    return;
                }
                if (probeProfile) probeProfile->manualIndexVisits += static_cast<U32>(last - first);
                for (S32 pi = first; pi < last; ++pi)
                {
                    appendManualProbeIfEligible(gObjectList.getObject(pi));
                }
            };
            if (numObjsForProbes <= 4096)
            {
                if (probeProfile) ++probeProfile->manualSmallFull;
                sCachedManualProbeObjects.clear();
                visitManualProbeWindow(0, numObjsForProbes);
                sLastManualProbeScanFrame = probeFrameU64;
                sLastManualProbeObjCount = numObjsForProbes;
                sLastManualProbeDeadCount = curProbeDeadCount;
                sManualProbeRollCursor = 0;
            }
            else
            {
                const bool fullRescanProbes =
                    sLastManualProbeScanFrame == 0u ||
                    (probeFrameU64 - sLastManualProbeScanFrame) >= 60u;
                if (fullRescanProbes)
                {
                    if (probeProfile) ++probeProfile->manualLargeFull;
                    sCachedManualProbeObjects.clear();
                    visitManualProbeWindow(0, numObjsForProbes);
                    sLastManualProbeScanFrame = probeFrameU64;
                    sLastManualProbeObjCount = numObjsForProbes;
                    sLastManualProbeDeadCount = curProbeDeadCount;
                    sManualProbeRollCursor = 0;
                }
                else
                {
                    if (probeProfile) ++probeProfile->manualRolling;
                    static thread_local std::vector<CachedManualProbeEntry> sPrevManualProbes;
                    sPrevManualProbes.swap(sCachedManualProbeObjects);
                    sCachedManualProbeObjects.clear();
                    for (const CachedManualProbeEntry& prev : sPrevManualProbes)
                    {
                        if (prev.objectId.notNull())
                        {
                            if (probeProfile) ++probeProfile->manualUuidLookups;
                            appendManualProbeIfEligible(gObjectList.findObject(prev.objectId));
                        }
                    }
                    if (sLastManualProbeObjCount > 0 && numObjsForProbes > sLastManualProbeObjCount)
                    {
                        visitManualProbeWindow(sLastManualProbeObjCount, numObjsForProbes);
                    }
                    if (sManualProbeRollCursor < 0 || sManualProbeRollCursor >= numObjsForProbes)
                    {
                        sManualProbeRollCursor = 0;
                    }
                    const S32 rollEnd = std::min<S32>(numObjsForProbes, sManualProbeRollCursor + 4096);
                    visitManualProbeWindow(sManualProbeRollCursor, rollEnd);
                    sManualProbeRollCursor = (rollEnd >= numObjsForProbes) ? 0 : rollEnd;
                    sLastManualProbeObjCount = numObjsForProbes;
                    sLastManualProbeDeadCount = curProbeDeadCount;
                }
            }
            if (probeProfile)
            {
                probeProfile->manualAccepted = static_cast<U32>(sCachedManualProbeObjects.size());
                probeProfile->manualDiscoveryMs =
                    std::chrono::duration<double, std::milli>(ClubClock::now() - discoveryStart).count();
            }
            float bestMirrorScore = 1e30f;
            U32 winningMirrorLocalId = 0u;
            constexpr float maxCompatiblePlaneDistance = 0.38f;
            static thread_local std::vector<ActiveMirrorProbeSphere> sFrameMirrorProbeSpheres;
            sFrameMirrorProbeSpheres.clear();
            auto findMinSmoothMirrorSurfaceDistNearPlane = [&](
                U32 probeLocalId,
                const LLVector3& planeCenter,
                const LLVector3& planeNorm,
                const LLQuaternion& boxRot,
                const std::array<float, 3>& boxScales,
                int normAxIdx) noexcept -> float {
                const auto spatialStart = probeProfile ? ClubClock::now() : ClubClock::time_point{};
                if (probeProfile) ++probeProfile->helperPlaneQueries;
                const int latA = (normAxIdx == 0) ? 1 : 0;
                const int latB = (normAxIdx == 2) ? 1 : 2;
                const float halfLatA = 0.5f * boxScales[latA] + 0.65f;
                const float halfLatB = 0.5f * boxScales[latB] + 0.65f;
                const float maxSearchRad = std::sqrt(halfLatA * halfLatA + halfLatB * halfLatB + 0.45f * 0.45f) + 0.5f;
                sFrameMirrorProbeSpheres.push_back(ActiveMirrorProbeSphere{
                    planeCenter.mV[0], planeCenter.mV[1], planeCenter.mV[2], maxSearchRad + 1.0f});
                LLViewerRegion* curReg = gAgent.getRegion();
                const std::uint64_t curRegHandle = curReg ? curReg->getHandle() : 0u;
                const std::uint64_t liveMirrorSpatialEpoch =
                    sMirrorProbeSpatialEpoch.load(std::memory_order_acquire);
                // Round 11: While walking past static mirror glass (isCameraMovingForBudget),
                // latch mirror-cache epoch/small-world counts for 45 frames so background LOD /
                // object churn does not wipe all 15-18 mirror plane entries every 1-2 frames.
                static thread_local std::uint64_t sLatchedMirrorRegHandle = 0u;
                static thread_local U32 sLatchedMirrorEpochFrame = 0u;
                static thread_local std::uint64_t sLatchedMirrorEpoch = 0u;
                static thread_local S32 sLatchedMirrorObjCount = 0;
                static thread_local U32 sLatchedMirrorDeadCount = 0u;
                if (!isCameraMovingForBudget ||
                    sLatchedMirrorEpochFrame == 0u ||
                    sLatchedMirrorRegHandle != curRegHandle ||
                    frameNum < sLatchedMirrorEpochFrame ||
                    (frameNum - sLatchedMirrorEpochFrame) >= 45u)
                {
                    sLatchedMirrorRegHandle = curRegHandle;
                    sLatchedMirrorEpochFrame = frameNum;
                    sLatchedMirrorEpoch = liveMirrorSpatialEpoch;
                    sLatchedMirrorObjCount = numObjsForProbes;
                    sLatchedMirrorDeadCount = curProbeDeadCount;
                }
                const std::uint64_t curMirrorSpatialEpoch = sLatchedMirrorEpoch;
                const S32 cacheNumObjsForProbes = sLatchedMirrorObjCount;
                const U32 cacheDeadCountForProbes = sLatchedMirrorDeadCount;
                const float boxRotArr[4] = {boxRot.mQ[0], boxRot.mQ[1], boxRot.mQ[2], boxRot.mQ[3]};
                const auto cacheKey = firedodo_step2a_cache::makeMirrorPlaneCacheKey(
                    curRegHandle,
                    probeLocalId,
                    planeCenter.mV,
                    planeNorm.mV,
                    boxRotArr,
                    boxScales.data(),
                    normAxIdx);
                float cachedDist = 1e30f;
                if (firedodo_step2a_cache::threadMirrorProbeCache().lookup(
                        cacheKey,
                        curMirrorSpatialEpoch,
                        frameNum,
                        cacheNumObjsForProbes,
                        cacheDeadCountForProbes,
                        cachedDist))
                {
                    ++frameMirrorCacheHits;
                    if (probeProfile)
                    {
                        probeProfile->helperSpatialMs +=
                            std::chrono::duration<double, std::milli>(ClubClock::now() - spatialStart).count();
                        if (cachedDist <= maxCompatiblePlaneDistance) ++probeProfile->helperSpatialMatches;
                    }
                    return cachedDist;
                }
                ++frameMirrorCacheMisses;
                const LLMatrix3 rotM = boxRot.getMatrix3();
                LLVector3 axisA(rotM.mMatrix[latA][0], rotM.mMatrix[latA][1], rotM.mMatrix[latA][2]);
                LLVector3 axisB(rotM.mMatrix[latB][0], rotM.mMatrix[latB][1], rotM.mMatrix[latB][2]);
                axisA.normalize();
                axisB.normalize();
                const float maxSearchRadSq = maxSearchRad * maxSearchRad;
                float minMatchedDist = 1e30f;

                auto considerVolumeSurface = [&](LLViewerObject* candObj) noexcept {
                    if (!candObj || candObj->isDead() || candObj->isAttachment() || candObj->getPCode() != LL_PCODE_VOLUME)
                    {
                        return;
                    }
                    const bool isProbeObj = (candObj->mReflectionProbe.notNull() || candObj->isReflectionProbe());
                    const bool singlePrimMirror = isProbeObj && isSinglePrimAuthoredMirrorSurface(candObj);
                    if (isProbeObj && !singlePrimMirror)
                    {
                        return;
                    }
                    LLDrawable* cd = candObj->mDrawable.get();
                    if (!cd || cd->isDead() || cd->isState(LLDrawable::FORCE_INVISIBLE))
                    {
                        return;
                    }
                    const LLVOVolume* cvov = fastAsVolume(candObj);
                    if (!cvov) return;
                    // Geometry bounds rejection BEFORE per-TE material inspection / dynamic_cast.
                    LLVector3 cPos = cd->getNumFaces() > 0 ? candObj->getRenderPosition() : candObj->getPositionAgent();
                    std::array<float, 3> cHalf{0.5f, 0.5f, 0.5f};
                    bool gotExt = false;
                    if (const LLVector4a* ext = cd->getSpatialExtents())
                    {
                        const F32* eMin = ext[0].getF32ptr();
                        const F32* eMax = ext[1].getF32ptr();
                        if (eMin && eMax &&
                            std::isfinite(eMin[0]) && std::isfinite(eMin[1]) && std::isfinite(eMin[2]) &&
                            std::isfinite(eMax[0]) && std::isfinite(eMax[1]) && std::isfinite(eMax[2]) &&
                            eMax[0] >= eMin[0] && eMax[1] >= eMin[1] && eMax[2] >= eMin[2] &&
                            (eMax[0] > eMin[0] || eMax[1] > eMin[1] || eMax[2] > eMin[2]))
                        {
                            cPos.setVec(0.5f * (eMin[0] + eMax[0]), 0.5f * (eMin[1] + eMax[1]), 0.5f * (eMin[2] + eMax[2]));
                            cHalf = {
                                0.5f * (eMax[0] - eMin[0]),
                                0.5f * (eMax[1] - eMin[1]),
                                0.5f * (eMax[2] - eMin[2])};
                            gotExt = true;
                        }
                    }
                    if (!gotExt)
                    {
                        const LLVector3 cScale = candObj->getScale();
                        const LLMatrix3 cRot = candObj->getRenderRotation().getMatrix3();
                        const float shx = 0.5f * std::fabs(cScale.mV[0]);
                        const float shy = 0.5f * std::fabs(cScale.mV[1]);
                        const float shz = 0.5f * std::fabs(cScale.mV[2]);
                        cHalf = {
                            std::fabs(cRot.mMatrix[0][0]) * shx + std::fabs(cRot.mMatrix[1][0]) * shy + std::fabs(cRot.mMatrix[2][0]) * shz,
                            std::fabs(cRot.mMatrix[0][1]) * shx + std::fabs(cRot.mMatrix[1][1]) * shy + std::fabs(cRot.mMatrix[2][1]) * shz,
                            std::fabs(cRot.mMatrix[0][2]) * shx + std::fabs(cRot.mMatrix[1][2]) * shy + std::fabs(cRot.mMatrix[2][2]) * shz};
                    }
                    const LLVector3 rel = cPos - planeCenter;
                    const float signedCenterDelta = rel * planeNorm;
                    const float cProjNorm =
                        std::fabs(planeNorm.mV[0]) * cHalf[0] +
                        std::fabs(planeNorm.mV[1]) * cHalf[1] +
                        std::fabs(planeNorm.mV[2]) * cHalf[2];
                    // For thin sheets (cProjNorm <= 0.25m), measure AABB interval distance; for thick room/wall meshes
                    // (cProjNorm > 0.25m), measure distance from the candidate plane to the camera-facing +planeNorm front face!
                    const float surfPlaneDist = (cProjNorm <= 0.25f)
                        ? std::max(0.0f, std::fabs(signedCenterDelta) - cProjNorm)
                        : std::fabs(signedCenterDelta + cProjNorm);
                    if (surfPlaneDist > 0.38f || surfPlaneDist >= minMatchedDist)
                    {
                        return;
                    }
                    const float projA =
                        std::fabs(axisA.mV[0]) * cHalf[0] +
                        std::fabs(axisA.mV[1]) * cHalf[1] +
                        std::fabs(axisA.mV[2]) * cHalf[2];
                    const float projB =
                        std::fabs(axisB.mV[0]) * cHalf[0] +
                        std::fabs(axisB.mV[1]) * cHalf[1] +
                        std::fabs(axisB.mV[2]) * cHalf[2];
                    if (std::fabs(rel * axisA) > (halfLatA + projA) ||
                        std::fabs(rel * axisB) > (halfLatB + projB))
                    {
                        return;
                    }
                    if (!singlePrimMirror)
                    {
                        bool anySmoothReflectiveTe = false;
                        const U8 nTe = cvov->getNumTEs();
                        for (U8 ti = 0u; ti < nTe; ++ti)
                        {
                            const LLTextureEntry* te = cvov->getTE(ti);
                            if (!te) continue;
                            const LLGLTFMaterial* rawGm = te->getGLTFRenderMaterial()
                                ? te->getGLTFRenderMaterial()
                                : te->getGLTFMaterial();
                            const LLGLTFMaterial* gm = sanitizeLiveGltfMat(rawGm);
                            if (gm)
                            {
                                const bool isVisibleSmoothFace =
                                    gm->mBaseColor.mV[3] >= 0.02f ||
                                    gm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_OPAQUE;
                                if (!isVisibleSmoothFace) continue;
                                const float maxGmRgb = std::max({gm->mBaseColor.mV[0], gm->mBaseColor.mV[1], gm->mBaseColor.mV[2]});
                                // Do not let clear dielectric PBR glass panes (windows/picture frames) or
                                // colored opaque dielectrics hijack mirror probe plane snapping.
                                if (gm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND &&
                                    gm->mMetallicFactor < 0.50f && maxGmRgb > 0.22f)
                                {
                                    continue;
                                }
                                if (gm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_OPAQUE &&
                                    gm->mMetallicFactor < 0.50f && maxGmRgb > 0.16f)
                                {
                                    continue;
                                }
                                // Fast-path before dynamic_cast<const LLFetchedGLTFMaterial*>:
                                if ((gm->mRoughnessFactor <= 0.25f && (gm->mMetallicFactor >= 0.50f || maxGmRgb <= 0.16f)) ||
                                    (gm->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS].notNull() &&
                                     (gm->mMetallicFactor >= 0.50f || maxGmRgb <= 0.22f)))
                                {
                                    anySmoothReflectiveTe = true;
                                    break;
                                }
                                const auto* fgm = dynamic_cast<const LLFetchedGLTFMaterial*>(gm);
                                const bool isFetchingUnloaded = (fgm != nullptr && fgm->isFetching() && !fgm->isLoaded());
                                const bool hasFetchedOrmTex = (fgm != nullptr && fgm->mMetallicRoughnessTexture.notNull());
                                if ((hasFetchedOrmTex && (gm->mMetallicFactor >= 0.50f || maxGmRgb <= 0.22f)) ||
                                    (!isFetchingUnloaded && gm->mMetallicFactor >= 0.50f && gm->mRoughnessFactor <= 0.35f))
                                {
                                    anySmoothReflectiveTe = true;
                                    break;
                                }
                            }
                            else if (te->getColor().mV[3] >= 0.02f)
                            {
                                if (te->getShiny() >= 1u)
                                {
                                    anySmoothReflectiveTe = true;
                                    break;
                                }
                                if (const LLMaterial* legMat = te->getMaterialParams().get())
                                {
                                    if (legMat->getEnvironmentIntensity() >= 16u ||
                                        legMat->getSpecularLightColor().mV[3] >= 32u)
                                    {
                                        anySmoothReflectiveTe = true;
                                        break;
                                    }
                                }
                            }
                        }
                        if (!anySmoothReflectiveTe) return;
                    }
                    minMatchedDist = surfPlaneDist;
                };

                if (curReg)
                {
                    if (LLSpatialPartition* vPart = curReg->getSpatialPartition(LLViewerRegion::PARTITION_VOLUME);
                        vPart && vPart->mOctree)
                    {
                        if (LLSpatialGroup* rootSg = static_cast<LLSpatialGroup*>(vPart->mOctree->getListener(0));
                            rootSg && !rootSg->isDead())
                        {
                            if (probeProfile) ++probeProfile->helperSpatialRoots;
                            static thread_local std::vector<LLSpatialGroup*> sMirrorSurfStack;
                            sMirrorSurfStack.clear();
                            sMirrorSurfStack.push_back(rootSg);
                            while (!sMirrorSurfStack.empty() && minMatchedDist > 1e-4f)
                            {
                                LLSpatialGroup* sg = sMirrorSurfStack.back();
                                sMirrorSurfStack.pop_back();
                                if (probeProfile) ++probeProfile->helperSpatialGroups;
                                if (!sg || sg->isDead()) continue;
                                if (const LLVector4a* sgExt = sg->getExtents())
                                {
                                    const F32* bMin = sgExt[0].getF32ptr();
                                    const F32* bMax = sgExt[1].getF32ptr();
                                    if (bMin && bMax &&
                                        std::isfinite(bMin[0]) && std::isfinite(bMin[1]) && std::isfinite(bMin[2]) &&
                                        std::isfinite(bMax[0]) && std::isfinite(bMax[1]) && std::isfinite(bMax[2]) &&
                                        bMin[0] <= bMax[0] && bMin[1] <= bMax[1] && bMin[2] <= bMax[2])
                                    {
                                        const float cx = std::clamp(planeCenter.mV[0], bMin[0], bMax[0]);
                                        const float cy = std::clamp(planeCenter.mV[1], bMin[1], bMax[1]);
                                        const float cz = std::clamp(planeCenter.mV[2], bMin[2], bMax[2]);
                                        const float dx = planeCenter.mV[0] - cx;
                                        const float dy = planeCenter.mV[1] - cy;
                                        const float dz = planeCenter.mV[2] - cz;
                                        if ((dx * dx + dy * dy + dz * dz) > maxSearchRadSq)
                                        {
                                            continue;
                                        }
                                    }
                                }
                                for (auto eIt = sg->getDataBegin(), eEnd = sg->getDataEnd(); eIt != eEnd; ++eIt)
                                {
                                    const LLViewerOctreeEntry* oe = eIt->get();
                                    LLDrawable* d = oe ? static_cast<LLDrawable*>(oe->getDrawable()) : nullptr;
                                    if (probeProfile) ++probeProfile->helperSpatialEntries;
                                    if (!d || d->isDead()) continue;
                                    if (probeProfile) ++probeProfile->helperSpatialObjects;
                                    considerVolumeSurface(d->getVObj());
                                    if (d->isSpatialBridge())
                                    {
                                        LLSpatialBridge* sb = static_cast<LLSpatialBridge*>(d);
                                        if (sb->mOctree)
                                        {
                                            if (LLSpatialGroup* brRoot = static_cast<LLSpatialGroup*>(sb->mOctree->getListener(0)))
                                            {
                                                sMirrorSurfStack.push_back(brRoot);
                                            }
                                        }
                                    }
                                }
                                if (const auto* octNode = sg->getOctreeNode())
                                {
                                    const U32 childCnt = octNode->getChildCount();
                                    for (U32 ci = 0u; ci < childCnt; ++ci)
                                    {
                                        if (const auto* childOct = octNode->getChild(ci))
                                        {
                                            if (LLSpatialGroup* childSg = static_cast<LLSpatialGroup*>(childOct->getListener(0)))
                                            {
                                                sMirrorSurfStack.push_back(childSg);
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                if (probeProfile)
                {
                    probeProfile->helperSpatialMs +=
                        std::chrono::duration<double, std::milli>(ClubClock::now() - spatialStart).count();
                    if (minMatchedDist <= maxCompatiblePlaneDistance) ++probeProfile->helperSpatialMatches;
                }
                if (numObjsForProbes <= 4096 && minMatchedDist > maxCompatiblePlaneDistance)
                {
                    const Step2aCpuScope linearSearch(probeProfile ? &probeProfile->helperLinearMs : nullptr);
                    const float spatialDist = minMatchedDist;
                    S32 oi = 0;
                    for (; oi < numObjsForProbes && minMatchedDist > 1e-4f; ++oi)
                    {
                        considerVolumeSurface(gObjectList.getObject(oi));
                    }
                    if (probeProfile)
                    {
                        ++probeProfile->helperLinearQueries;
                        probeProfile->helperLinearObjects += static_cast<U32>(oi);
                        if (minMatchedDist < spatialDist) ++probeProfile->helperLinearImprovements;
                    }
                }
                firedodo_step2a_cache::threadMirrorProbeCache().store(
                    cacheKey,
                    curMirrorSpatialEpoch,
                    frameNum,
                    cacheNumObjsForProbes,
                    cacheDeadCountForProbes,
                    minMatchedDist);
                return minMatchedDist;
            };
            for (const auto& probeEntry : sCachedManualProbeObjects)
            {
                LLViewerObject* obj = probeEntry.objectId.notNull() ? gObjectList.findObject(probeEntry.objectId) : nullptr;
                if (!obj || obj->isDead() || (!obj->mReflectionProbe.notNull() && !obj->isReflectionProbe()))
                {
                    continue;
                }
                const LLVOVolume* liveProbeVov = fastAsVolume(obj);
                const bool liveIsBox = liveProbeVov ? liveProbeVov->getReflectionProbeIsBox() : probeEntry.isBox;
                const bool liveIsMirror = liveProbeVov ? liveProbeVov->getReflectionProbeIsMirror() : probeEntry.isMirror;
                const float liveAmbiance = liveProbeVov ? liveProbeVov->getReflectionProbeAmbiance() : probeEntry.ambiance;
                const U32 probeLocalId = static_cast<U32>(obj->getLocalID());
                if (hideProbeGeometry && !isSinglePrimAuthoredMirrorSurface(obj))
                {
                    const std::uint64_t probeObjKey64 = makeRegionScopedObjKey64(obj->getRegion(), probeLocalId);
                    markObjKey64Rendered(probeObjKey64);
                    lastObjectSliceKeys.erase(probeObjKey64);
                    invalidateDrawableStampForObjKey64(probeObjKey64);
                    if (obj->mDrawable.notNull() && !obj->mDrawable->isDead())
                    {
                        LLDrawable* d = obj->mDrawable.get();
                        const S32 nf = d->getNumFaces();
                        for (S32 fi = 0; fi < nf; ++fi)
                        {
                            LLFace* f = d->getFace(fi);
                            if (f && f->getVertexBuffer() && f->getGeomCount() > 0)
                            {
                                const U32 fStart = f->getGeomStart();
                                const U32 fEnd = fStart + f->getGeomCount() - 1u;
                                markVbRangeRendered(f->getVertexBuffer(), fStart, fEnd, 0u);
                                markVbRangeHidden(f->getVertexBuffer(), fStart, fEnd);
                            }
                        }
                    }
                }
                const bool hasLiveDrawable = obj->mDrawable.notNull() && !obj->mDrawable->isDead();
                const LLVector3 pPos = hasLiveDrawable
                    ? obj->getRenderPosition()
                    : obj->getPositionAgent();
                const LLVector3 pScale = obj->getScale();
                if (!pPos.isFinite() || !pScale.isFinite())
                {
                    continue;
                }
                // Use obj->getRenderRotation() (llviewerobject.cpp:4855-4858) rather than mDrawable->getWorldRotation(),
                // because static linkset child drawables store local rotation on mDrawable->mXform while getRenderRotation()
                // returns getRotationEdit() = localRot * parent->getRotation()!
                const LLQuaternion probeEffQuat = resolveEffectiveProbeRotation(
                    obj,
                    hasLiveDrawable ? obj->getRenderRotation() : obj->getRotationEdit());
                bool candIsThinMirror = false;
                std::array<float, 3> candMirrorNormal{0.0f, 0.0f, 1.0f};
                std::array<float, 3> candMirrorOrigin{0.0f, 0.0f, 0.0f};
                if (liveIsMirror && liveIsBox && sRenderMirrors && sRenderPlanarMirrors)
                {
                    const LLQuaternion mirrorQuat = probeEffQuat;
                    const float s0 = std::max(0.02f, pScale.mV[0]);
                    const float s1 = std::max(0.02f, pScale.mV[1]);
                    const float s2 = std::max(0.02f, pScale.mV[2]);
                    const float minAxisScale = std::min({s0, s1, s2});

                    const std::array<LLVector3, 3> localAxes = {
                        LLVector3(1.0f, 0.0f, 0.0f),
                        LLVector3(0.0f, 1.0f, 0.0f),
                        LLVector3(0.0f, 0.0f, 1.0f)};
                    const std::array<float, 3> axisScales = {s0, s1, s2};

                    // Camera-frustum gate (RC-5): reject planar IsMirror probes whose world OBB lies strictly outside any
                    // of the camera frustum clip planes so off-frustum adjacent-room mirror boxes cannot hijack the pass.
                    const LLVector3 obbH0 = ((0.5f * s0) * localAxes[0]) * mirrorQuat;
                    const LLVector3 obbH1 = ((0.5f * s1) * localAxes[1]) * mirrorQuat;
                    const LLVector3 obbH2 = ((0.5f * s2) * localAxes[2]) * mirrorQuat;
                    const float pcx = pPos.mV[0] - camOriginArr[0];
                    const float pcy = pPos.mV[1] - camOriginArr[1];
                    const float pcz = pPos.mV[2] - camOriginArr[2];
                    bool allBehind = true;
                    bool allLeft = true;
                    bool allRight = true;
                    bool allBottom = true;
                    bool allTop = true;
                    for (int mask = 0; mask < 8; ++mask)
                    {
                        const float sgn0 = (mask & 1) ? 1.0f : -1.0f;
                        const float sgn1 = (mask & 2) ? 1.0f : -1.0f;
                        const float sgn2 = (mask & 4) ? 1.0f : -1.0f;
                        const float vx = pcx + sgn0 * obbH0.mV[0] + sgn1 * obbH1.mV[0] + sgn2 * obbH2.mV[0];
                        const float vy = pcy + sgn0 * obbH0.mV[1] + sgn1 * obbH1.mV[1] + sgn2 * obbH2.mV[1];
                        const float vz = pcz + sgn0 * obbH0.mV[2] + sgn1 * obbH1.mV[2] + sgn2 * obbH2.mV[2];
                        const float clipX = viewProjMat[0] * vx + viewProjMat[1] * vy + viewProjMat[2] * vz + viewProjMat[3];
                        const float clipY = viewProjMat[4] * vx + viewProjMat[5] * vy + viewProjMat[6] * vz + viewProjMat[7];
                        const float clipW = viewProjMat[12] * vx + viewProjMat[13] * vy + viewProjMat[14] * vz + viewProjMat[15];
                        if (clipW > 0.0f) allBehind = false;
                        if (clipX >= -clipW) allLeft = false;
                        if (clipX <= clipW) allRight = false;
                        if (clipY >= -clipW) allBottom = false;
                        if (clipY <= clipW) allTop = false;
                    }
                    const bool probeBoxInCameraFrustum = !(allBehind || allLeft || allRight || allBottom || allTop);

                    LLVector3 toCamVec(-pcx, -pcy, -pcz);
                    const float toCamLen = toCamVec.normalize();
                    // Second Life (llheroprobemanager.cpp:159-168, 250) always uses local +Z for Box IsMirror probes;
                    // only fall back to local X/Y when the box is paper-thin (<= 0.25m, s2 >= 1.0m) AND local +Z is nearly
                    // perpendicular to the camera ray (unpitched default cube thinned along X or Y).
                    int mirrorAxisIdx = 2;
                    LLVector3 faceNormal = localAxes[2] * mirrorQuat;
                    float nLen = faceNormal.normalize();
                    if (minAxisScale <= 0.25f &&
                        s2 >= 1.0f &&
                        (!std::isfinite(nLen) || nLen <= 1e-4f || (toCamLen > 1e-4f && std::fabs(faceNormal * toCamVec) < 0.20f)))
                    {
                        float bestCamAlign = -1.0f;
                        for (int axIdx = 0; axIdx < 2; ++axIdx)
                        {
                            if (axisScales[axIdx] > minAxisScale * 1.15f)
                            {
                                continue;
                            }
                            LLVector3 worldAx = localAxes[axIdx] * mirrorQuat;
                            const float axLen = worldAx.normalize();
                            if (!std::isfinite(axLen) || axLen <= 1e-4f)
                            {
                                continue;
                            }
                            const float camAlign = (toCamLen > 1e-4f)
                                ? std::fabs(worldAx * toCamVec)
                                : 0.0f;
                            if (camAlign > bestCamAlign)
                            {
                                bestCamAlign = camAlign;
                                mirrorAxisIdx = axIdx;
                                faceNormal = worldAx;
                                nLen = axLen;
                            }
                        }
                    }
                    const float boxExtentAxis = axisScales[mirrorAxisIdx];
                    const float mirrorRadius = std::max(0.25f, pScale.magVec() * 0.5f);
                    const float heroProbeDist = std::max(0.0f, static_cast<float>(sRenderHeroProbeDistance));
                    const float maxMirrorDist = (heroProbeDist > 0.0f)
                        ? (heroProbeDist + std::clamp(heroProbeDist * 0.5f, 0.0f, 8.0f) + mirrorRadius)
                        : 0.0f;
                    const float pcxPre = pPos.mV[0] - camOriginArr[0];
                    const float pcyPre = pPos.mV[1] - camOriginArr[1];
                    const float pczPre = pPos.mV[2] - camOriginArr[2];
                    const float pDistSqPre = pcxPre * pcxPre + pcyPre * pcyPre + pczPre * pczPre;
                    const float preMirrorMaxDist = maxMirrorDist + 0.5f * boxExtentAxis;
                    const bool probeWithinPreMirrorDist =
                        (maxMirrorDist > 0.0f) &&
                        std::isfinite(pDistSqPre) &&
                        (pDistSqPre <= preMirrorMaxDist * preMirrorMaxDist);
                    bool matchedPlanarCandidate = false;
                    if (probeBoxInCameraFrustum && probeWithinPreMirrorDist && std::isfinite(nLen) && nLen > 1e-4f)
                    {
                        float nx = faceNormal.mV[0];
                        float ny = faceNormal.mV[1];
                        float nz = faceNormal.mV[2];
                        auto evalCamPlaneDist = [&](const LLVector3& planePt) noexcept -> float {
                            return -(nx * (planePt.mV[0] - camOriginArr[0]) +
                                     ny * (planePt.mV[1] - camOriginArr[1]) +
                                     nz * (planePt.mV[2] - camOriginArr[2]));
                        };
                        if (boxExtentAxis < 1.2f && evalCamPlaneDist(pPos) < 0.0f)
                        {
                            faceNormal = -faceNormal;
                            nx = -nx;
                            ny = -ny;
                            nz = -nz;
                        }
                        else if (evalCamPlaneDist(pPos) < -0.05f &&
                                 evalCamPlaneDist(pPos + (0.5f * boxExtentAxis) * faceNormal) <= 0.03f &&
                                 evalCamPlaneDist(pPos - (0.5f * boxExtentAxis) * faceNormal) <= 0.03f)
                        {
                            faceNormal = -faceNormal;
                            nx = -nx;
                            ny = -ny;
                            nz = -nz;
                        }

                        // 3-Plane Smooth/Mirror Surface Snap (RC-1):
                        // Evaluate (0) pPos [Stock SL 8741b19c Box Center], (1) frontPos [flush-behind-wall], and
                        // (2) backWallPos [room-enclosing] against live smooth/mirror surfaces along faceNormal!
                        const std::array<LLVector3, 3> candPlanes = {
                            pPos,
                            pPos + (0.5f * boxExtentAxis) * faceNormal,
                            pPos - (0.5f * boxExtentAxis) * faceNormal};
                        const std::array<float, 3> candCamDist = {
                            evalCamPlaneDist(candPlanes[0]),
                            evalCamPlaneDist(candPlanes[1]),
                            evalCamPlaneDist(candPlanes[2])};
                        LLVector3 mirrorPos = (boxExtentAxis >= 0.5f) ? candPlanes[0] : candPlanes[1];
                        float camPlaneDist = (boxExtentAxis >= 0.5f) ? candCamDist[0] : candCamDist[1];
                        if (isSinglePrimAuthoredMirrorSurface(obj))
                        {
                            if (probeProfile) ++probeProfile->singlePrimBypasses;
                            if (candCamDist[1] > 0.03f)
                            {
                                mirrorPos = candPlanes[1];
                                camPlaneDist = candCamDist[1];
                            }
                            else if (candCamDist[0] > 0.03f)
                            {
                                mirrorPos = candPlanes[0];
                                camPlaneDist = candCamDist[0];
                            }
                            else if (candCamDist[2] > 0.03f)
                            {
                                mirrorPos = candPlanes[2];
                                camPlaneDist = candCamDist[2];
                            }
                        }
                        else
                        {
                            const std::array<float, 3> tieBias = (boxExtentAxis >= 0.5f)
                                ? std::array<float, 3>{0.0f, 0.04f, 0.05f}
                                : std::array<float, 3>{0.04f, 0.0f, 0.06f};
                            const std::array<int, 3> cpiOrder = (boxExtentAxis >= 0.5f)
                                ? std::array<int, 3>{0, 1, 2}
                                : std::array<int, 3>{1, 0, 2};
                            int bestPlaneIdx = -1;
                            float bestSurfMetric = 1e30f;
                            for (int oi = 0; oi < 3; ++oi)
                            {
                                const int cpi = cpiOrder[oi];
                                // Round 11: Planes are ordered by ascending tieBias; since surfDist >= 0,
                                // once bestSurfMetric <= tieBias[cpi], no remaining candidate can win.
                                if (bestPlaneIdx >= 0 && bestSurfMetric <= tieBias[cpi])
                                {
                                    break;
                                }
                                if (candCamDist[cpi] <= 0.03f)
                                {
                                    continue;
                                }
                                const float surfDist = findMinSmoothMirrorSurfaceDistNearPlane(
                                    probeLocalId, candPlanes[cpi], faceNormal, mirrorQuat, axisScales, mirrorAxisIdx);
                                if (surfDist <= maxCompatiblePlaneDistance)
                                {
                                    if (probeProfile) ++probeProfile->helperMatchedPlanes;
                                    const float metric = surfDist + tieBias[cpi];
                                    if (metric < bestSurfMetric)
                                    {
                                        bestSurfMetric = metric;
                                        bestPlaneIdx = cpi;
                                    }
                                }
                            }
                            if (bestPlaneIdx >= 0)
                            {
                                mirrorPos = candPlanes[bestPlaneIdx];
                                camPlaneDist = candCamDist[bestPlaneIdx];
                            }
                            else if (boxExtentAxis >= 0.5f)
                            {
                                if (candCamDist[0] > 0.05f)
                                {
                                    mirrorPos = candPlanes[0];
                                    camPlaneDist = candCamDist[0];
                                }
                                else if (candCamDist[2] > 0.03f)
                                {
                                    mirrorPos = candPlanes[2];
                                    camPlaneDist = candCamDist[2];
                                }
                                else
                                {
                                    mirrorPos = candPlanes[1];
                                    camPlaneDist = candCamDist[1];
                                }
                            }
                            else
                            {
                                if (candCamDist[1] > 0.03f)
                                {
                                    mirrorPos = candPlanes[1];
                                    camPlaneDist = candCamDist[1];
                                }
                                else if (candCamDist[0] > 0.03f)
                                {
                                    mirrorPos = candPlanes[0];
                                    camPlaneDist = candCamDist[0];
                                }
                                else
                                {
                                    mirrorPos = candPlanes[2];
                                    camPlaneDist = candCamDist[2];
                                }
                            }
                        }
                        const float mcx = mirrorPos.mV[0] - camOriginArr[0];
                        const float mcy = mirrorPos.mV[1] - camOriginArr[1];
                        const float mcz = mirrorPos.mV[2] - camOriginArr[2];
                        const float mDistSq = mcx * mcx + mcy * mcy + mcz * mcz;
                        if (maxMirrorDist > 0.0f &&
                            std::isfinite(mDistSq) &&
                            mDistSq > 1e-4f &&
                            mDistSq <= maxMirrorDist * maxMirrorDist &&
                            camPlaneDist > 0.02f)
                        {
                            const float invMDist = 1.0f / std::sqrt(mDistSq);
                            // viewMat row 2 stores -camFwd (view space looks down -Z); negate to project onto +camFwd.
                            const float fwdDot = -(mcx * viewMat[8] + mcy * viewMat[9] + mcz * viewMat[10]) * invMDist;
                            const float absNormalToCam = std::fabs((nx * mcx + ny * mcy + nz * mcz) * invMDist);
                            bool mirrorInViewFrustum =
                                (fwdDot > 0.05f) &&
                                (camPlaneDist <= 0.25f || absNormalToCam >= 0.05f);
                            if (mirrorInViewFrustum)
                            {
                                const float wRowSq =
                                    viewProjMat[12] * viewProjMat[12] +
                                    viewProjMat[13] * viewProjMat[13] +
                                    viewProjMat[14] * viewProjMat[14];
                                if (wRowSq > 0.25f && wRowSq < 4.0f)
                                {
                                    const float mFrRad = mirrorRadius + 1.5f;
                                    const float clipW = viewProjMat[12] * mcx + viewProjMat[13] * mcy + viewProjMat[14] * mcz + viewProjMat[15];
                                    const float padW = (std::fabs(viewProjMat[12]) + std::fabs(viewProjMat[13]) + std::fabs(viewProjMat[14])) * mFrRad;
                                    if (clipW + padW < 0.0f)
                                    {
                                        mirrorInViewFrustum = false;
                                    }
                                    else
                                    {
                                        const float clipX = viewProjMat[0] * mcx + viewProjMat[1] * mcy + viewProjMat[2] * mcz + viewProjMat[3];
                                        const float padLeft =
                                            (std::fabs(viewProjMat[12] + viewProjMat[0]) +
                                             std::fabs(viewProjMat[13] + viewProjMat[1]) +
                                             std::fabs(viewProjMat[14] + viewProjMat[2])) * mFrRad;
                                        const float padRight =
                                            (std::fabs(viewProjMat[12] - viewProjMat[0]) +
                                             std::fabs(viewProjMat[13] - viewProjMat[1]) +
                                             std::fabs(viewProjMat[14] - viewProjMat[2])) * mFrRad;
                                        const float clipY = viewProjMat[4] * mcx + viewProjMat[5] * mcy + viewProjMat[6] * mcz + viewProjMat[7];
                                        const float padBottom =
                                            (std::fabs(viewProjMat[12] + viewProjMat[4]) +
                                             std::fabs(viewProjMat[13] + viewProjMat[5]) +
                                             std::fabs(viewProjMat[14] + viewProjMat[6])) * mFrRad;
                                        const float padTop =
                                            (std::fabs(viewProjMat[12] - viewProjMat[4]) +
                                             std::fabs(viewProjMat[13] - viewProjMat[5]) +
                                             std::fabs(viewProjMat[14] - viewProjMat[6])) * mFrRad;
                                        if ((clipW + clipX) + padLeft < 0.0f ||
                                            (clipW - clipX) + padRight < 0.0f ||
                                            (clipW + clipY) + padBottom < 0.0f ||
                                            (clipW - clipY) + padTop < 0.0f)
                                        {
                                            mirrorInViewFrustum = false;
                                        }
                                    }
                                }
                            }
                            if (mirrorInViewFrustum)
                            {
                                matchedPlanarCandidate = true;
                                const float mirrorArea = std::clamp(std::max({s0 * s1, s0 * s2, s1 * s2}), 0.25f, 50.0f);
                                const float fwdSq = fwdDot * fwdDot;
                                const float fwdFactor = fwdSq * fwdSq;
                                float score = mDistSq / (mirrorArea * fwdFactor);
                                if (sLastWinningMirrorLocalId != 0u && probeLocalId == sLastWinningMirrorLocalId)
                                {
                                    score *= 0.65f;
                                }
                                const float dWorld = -(nx * mirrorPos.mV[0] + ny * mirrorPos.mV[1] + nz * mirrorPos.mV[2]);
                                const float mInt = (std::isfinite(liveAmbiance) && liveAmbiance > 0.01f)
                                    ? std::clamp(liveAmbiance, 0.25f, 2.0f)
                                    : 1.0f;
                                const std::array<float, 16> reflCamRel = {
                                    1.0f - 2.0f * nx * nx, -2.0f * nx * ny,       -2.0f * nx * nz,       -2.0f * camPlaneDist * nx,
                                    -2.0f * ny * nx,       1.0f - 2.0f * ny * ny, -2.0f * ny * nz,       -2.0f * camPlaneDist * ny,
                                    -2.0f * nz * nx,       -2.0f * nz * ny,       1.0f - 2.0f * nz * nz, -2.0f * camPlaneDist * nz,
                                    0.0f,                  0.0f,                  0.0f,                  1.0f};
                                const LLMatrix3 candRotM = mirrorQuat.getMatrix3();
                                const int candLatA = (mirrorAxisIdx == 0) ? 1 : 0;
                                const int candLatB = (mirrorAxisIdx == 2) ? 1 : 2;
                                LLVector3 candAxA(candRotM.mMatrix[candLatA][0], candRotM.mMatrix[candLatA][1], candRotM.mMatrix[candLatA][2]);
                                LLVector3 candAxB(candRotM.mMatrix[candLatB][0], candRotM.mMatrix[candLatB][1], candRotM.mMatrix[candLatB][2]);
                                candAxA.normalize();
                                candAxB.normalize();
                                PlanarMirrorCandAnchor candAnchor{};
                                candAnchor.nx = nx;
                                candAnchor.ny = ny;
                                candAnchor.nz = nz;
                                candAnchor.dWorld = dWorld;
                                candAnchor.origin = {mirrorPos.mV[0], mirrorPos.mV[1], mirrorPos.mV[2]};
                                candAnchor.axisA = {candAxA.mV[0], candAxA.mV[1], candAxA.mV[2]};
                                candAnchor.axisB = {candAxB.mV[0], candAxB.mV[1], candAxB.mV[2]};
                                candAnchor.halfLatA = 0.5f * axisScales[candLatA];
                                candAnchor.halfLatB = 0.5f * axisScales[candLatB];
                                candAnchor.radius = mirrorRadius;
                                candAnchor.intensity = mInt;
                                candAnchor.score = score;
                                candAnchor.viewProj = multiplyMatrix4x4RowMajor(viewProjMat, reflCamRel);
                                sMatchedPlanarMirrors.push_back(candAnchor);
                                candMirrorNormal = {nx, ny, nz};
                                candMirrorOrigin = candAnchor.origin;
                                if (score < bestMirrorScore)
                                {
                                    bestMirrorScore = score;
                                    winningMirrorLocalId = probeLocalId;
                                    planarMirrorActive = true;
                                    planarMirrorPlaneWorld = {nx, ny, nz, dWorld};
                                    planarMirrorOriginWorld = candAnchor.origin;
                                    planarMirrorRadius = mirrorRadius;
                                    planarMirrorIntensity = mInt;
                                    planarMirrorViewProj = candAnchor.viewProj;
                                }
                            }
                        }
                    }
                    if (matchedPlanarCandidate && boxExtentAxis < 1.0f)
                    {
                        candIsThinMirror = true;
                    }
                }
                // R78 (A5): Exclude mirror probes from sLocalProbes when Mirrors are disabled or when the
                // probe is a Box planar mirror (matching SL behavior so mirror boxes don't steal 1 of 4
                // local cubemap slots or tint rooms). Retain Sphere IsMirror cubemap fallback only when
                // RenderMirrors is enabled.
                if (liveIsMirror && (!sRenderMirrors || liveIsBox))
                {
                    continue;
                }
                const float cx = pPos.mV[0] - camOriginArr[0];
                const float cy = pPos.mV[1] - camOriginArr[1];
                const float cz = pPos.mV[2] - camOriginArr[2];
                const bool isBox = liveIsBox;
                const float lhx = std::max(0.25f, pScale.mV[0] * 0.5f);
                const float lhy = std::max(0.25f, pScale.mV[1] * 0.5f);
                const float lhz = std::max(0.25f, pScale.mV[2] * 0.5f);
                // R79 (A6): Preserve true local half-extents and exact inverse rotation quaternion
                // for oriented box probes instead of inflating them into an oversized world AABB.
                std::array<float, 4> probeInvQuat{0.0f, 0.0f, 0.0f, 1.0f};
                if (isBox)
                {
                    const float qx = probeEffQuat.mQ[VX];
                    const float qy = probeEffQuat.mQ[VY];
                    const float qz = probeEffQuat.mQ[VZ];
                    const float qw = probeEffQuat.mQ[VW];
                    const float qLenSq = qx * qx + qy * qy + qz * qz + qw * qw;
                    if (std::isfinite(qLenSq) && qLenSq > 1e-8f)
                    {
                        const float invLen = 1.0f / std::sqrt(qLenSq);
                        probeInvQuat = {-qx * invLen, -qy * invLen, -qz * invLen, qw * invLen};
                    }
                }
                const float probeHx = lhx;
                const float probeHy = lhy;
                const float probeHz = lhz;
                const float radius = isBox
                    ? std::sqrt(probeHx * probeHx + probeHy * probeHy + probeHz * probeHz)
                    : std::max({probeHx, probeHy, probeHz});
                const float centerDistSq = cx * cx + cy * cy + cz * cz;
                const float maxAllowedDist = 128.0f + radius;
                if (centerDistSq <= maxAllowedDist * maxAllowedDist)
                {
                    const float centerDist = std::sqrt(centerDistSq);
                    const float ambiance = liveAmbiance;
                    const float encodedAmb = isBox ? (ambiance + 100.0f) : ambiance;
                    bool camContained = false;
                    if (isBox)
                    {
                        // Rotate camera-relative offset (-cx, -cy, -cz) into probe-local space using probeInvQuat.
                        const float tx = 2.0f * (probeInvQuat[1] * cz - probeInvQuat[2] * cy);
                        const float ty = 2.0f * (probeInvQuat[2] * cx - probeInvQuat[0] * cz);
                        const float tz = 2.0f * (probeInvQuat[0] * cy - probeInvQuat[1] * cx);
                        const float lcx = cx + probeInvQuat[3] * tx + (probeInvQuat[1] * tz - probeInvQuat[2] * ty);
                        const float lcy = cy + probeInvQuat[3] * ty + (probeInvQuat[2] * tx - probeInvQuat[0] * tz);
                        const float lcz = cz + probeInvQuat[3] * tz + (probeInvQuat[0] * ty - probeInvQuat[1] * tx);
                        camContained = (std::fabs(lcx) <= probeHx && std::fabs(lcy) <= probeHy && std::fabs(lcz) <= probeHz);
                    }
                    else
                    {
                        camContained = (centerDist <= radius);
                    }
                    const float surfDist = camContained
                        ? (-10000.0f + radius * 0.25f + centerDist * 0.05f)
                        : std::max(0.0f, centerDist - radius);
                    constexpr std::uint64_t kAutoProbeBit = std::uint64_t{1} << 63;
                    const std::uint64_t pKey = obj->isAttachment()
                        ? 0u
                        : (obj->getID().getDigest64() & ~kAutoProbeBit);
                    const float pNear = liveProbeVov
                        ? std::max(0.1f, liveProbeVov->getReflectionProbeNearClip())
                        : 0.1f;
                    const float pFar = std::clamp(2.0f * radius, 64.0f, 256.0f);
                    sLocalProbes.push_back(LocalProbeCandidate{
                        surfDist,
                        centerDist,
                        probeLocalId,
                        {cx, cy, cz, radius},
                        {probeHx, probeHy, probeHz, encodedAmb},
                        pKey,
                        {pPos.mV[0], pPos.mV[1], pPos.mV[2]},
                        pNear,
                        pFar,
                        std::isfinite(ambiance) ? std::clamp(ambiance, 0.0f, 4.0f) : 0.0f,
                        candIsThinMirror,
                        false,
                        candMirrorNormal,
                        candMirrorOrigin,
                        probeInvQuat});
                }
            }
            if (!sFrameMirrorProbeSpheres.empty())
            {
                std::lock_guard<std::mutex> mLock(sMirrorProbeSpheresMutex);
                sActiveMirrorProbeSpheres = sFrameMirrorProbeSpheres;
            }
            sLastWinningMirrorLocalId = planarMirrorActive ? winningMirrorLocalId : 0u;
            if (planarMirrorActive)
            {
                const float bestNx = planarMirrorPlaneWorld[0];
                const float bestNy = planarMirrorPlaneWorld[1];
                const float bestNz = planarMirrorPlaneWorld[2];
                const float bestD = planarMirrorPlaneWorld[3];
                for (const PlanarMirrorCandAnchor& cand : sMatchedPlanarMirrors)
                {
                    const float nDot = bestNx * cand.nx + bestNy * cand.ny + bestNz * cand.nz;
                    const float coplanarDist = std::fabs(
                        bestNx * cand.origin[0] + bestNy * cand.origin[1] + bestNz * cand.origin[2] + bestD);
                    if (nDot >= 0.99f && coplanarDist <= 0.30f)
                    {
                        sCoplanarMirrorAnchors.push_back(cand);
                    }
                }
                // Round 9: Project coplanar mirror anchor OBBs to screen NDC so Step-2b clips
                // behind-camera reflection harvesting to the mirror portal rather than full 100% FOV.
                float portalMinX = 1.0f;
                float portalMaxX = -1.0f;
                float portalMinY = 1.0f;
                float portalMaxY = -1.0f;
                bool portalAnyCornerStraddledNear = false;
                bool portalAnyProjected = false;
                float minAnchorDistSq = 1e30f;
                constexpr float kPortalNearW = 0.05f;
                constexpr int kBoxEdges[12][2] = {
                    {0, 1}, {2, 3}, {4, 5}, {6, 7},
                    {0, 2}, {1, 3}, {4, 6}, {5, 7},
                    {0, 4}, {1, 5}, {2, 6}, {3, 7}};
                bool portalCameraInsideBox = false;
                for (const PlanarMirrorCandAnchor& anc : sCoplanarMirrorAnchors)
                {
                    const float acx = anc.origin[0] - camOriginArr[0];
                    const float acy = anc.origin[1] - camOriginArr[1];
                    const float acz = anc.origin[2] - camOriginArr[2];
                    minAnchorDistSq = std::min(minAnchorDistSq, acx * acx + acy * acy + acz * acz);
                    const float latA = anc.halfLatA + 0.75f;
                    const float latB = anc.halfLatB + 0.75f;
                    const float normPad = 0.45f;
                    const float camLocalA = -(acx * anc.axisA[0] + acy * anc.axisA[1] + acz * anc.axisA[2]);
                    const float camLocalB = -(acx * anc.axisB[0] + acy * anc.axisB[1] + acz * anc.axisB[2]);
                    const float camLocalN = -(acx * anc.nx + acy * anc.ny + acz * anc.nz);
                    if (std::fabs(camLocalA) <= latA && std::fabs(camLocalB) <= latB && std::fabs(camLocalN) <= normPad)
                    {
                        portalCameraInsideBox = true;
                        portalAnyCornerStraddledNear = true;
                    }
                    float cX[8]{}, cY[8]{}, cW[8]{};
                    bool cOk[8]{};
                    for (int ci = 0; ci < 8; ++ci)
                    {
                        const float fa = ((ci & 4) ? 1.0f : -1.0f) * latA;
                        const float fb = ((ci & 2) ? 1.0f : -1.0f) * latB;
                        const float fn = ((ci & 1) ? 1.0f : -1.0f) * normPad;
                        const float px = acx + anc.axisA[0] * fa + anc.axisB[0] * fb + anc.nx * fn;
                        const float py = acy + anc.axisA[1] * fa + anc.axisB[1] * fb + anc.ny * fn;
                        const float pz = acz + anc.axisA[2] * fa + anc.axisB[2] * fb + anc.nz * fn;
                        cX[ci] = viewProjMat[0] * px + viewProjMat[1] * py + viewProjMat[2] * pz + viewProjMat[3];
                        cY[ci] = viewProjMat[4] * px + viewProjMat[5] * py + viewProjMat[6] * pz + viewProjMat[7];
                        cW[ci] = viewProjMat[12] * px + viewProjMat[13] * py + viewProjMat[14] * pz + viewProjMat[15];
                        cOk[ci] = std::isfinite(cX[ci]) && std::isfinite(cY[ci]) && std::isfinite(cW[ci]);
                        if (cOk[ci] && cW[ci] > kPortalNearW)
                        {
                            const float invW = 1.0f / cW[ci];
                            portalMinX = std::min(portalMinX, cX[ci] * invW);
                            portalMaxX = std::max(portalMaxX, cX[ci] * invW);
                            portalMinY = std::min(portalMinY, cY[ci] * invW);
                            portalMaxY = std::max(portalMaxY, cY[ci] * invW);
                            portalAnyProjected = true;
                        }
                        else
                        {
                            portalAnyCornerStraddledNear = true;
                        }
                    }
                    for (int ei = 0; ei < 12; ++ei)
                    {
                        const int a = kBoxEdges[ei][0];
                        const int b = kBoxEdges[ei][1];
                        if (!cOk[a] || !cOk[b]) continue;
                        const bool aFront = (cW[a] > kPortalNearW);
                        const bool bFront = (cW[b] > kPortalNearW);
                        if (aFront != bFront)
                        {
                            const float denom = cW[b] - cW[a];
                            if (std::fabs(denom) > 1e-6f)
                            {
                                const float t = (kPortalNearW - cW[a]) / denom;
                                const float ix = (cX[a] + t * (cX[b] - cX[a])) / kPortalNearW;
                                const float iy = (cY[a] + t * (cY[b] - cY[a])) / kPortalNearW;
                                if (std::isfinite(ix) && std::isfinite(iy))
                                {
                                    portalMinX = std::min(portalMinX, ix);
                                    portalMaxX = std::max(portalMaxX, ix);
                                    portalMinY = std::min(portalMinY, iy);
                                    portalMaxY = std::max(portalMaxY, iy);
                                    portalAnyProjected = true;
                                }
                            }
                        }
                    }
                }
                if (portalCameraInsideBox || !portalAnyProjected)
                {
                    portalMinX = -1.0f;
                    portalMaxX = 1.0f;
                    portalMinY = -1.0f;
                    portalMaxY = 1.0f;
                }
                else
                {
                    portalMinX = std::clamp(portalMinX - 0.08f, -1.0f, 1.0f);
                    portalMaxX = std::clamp(portalMaxX + 0.08f, -1.0f, 1.0f);
                    portalMinY = std::clamp(portalMinY - 0.08f, -1.0f, 1.0f);
                    portalMaxY = std::clamp(portalMaxY + 0.08f, -1.0f, 1.0f);
                }
                const float portalW = std::max(0.0f, portalMaxX - portalMinX);
                const float portalH = std::max(0.0f, portalMaxY - portalMinY);
                if (!gSnapshot && !gCubeSnapshot &&
                    !portalAnyCornerStraddledNear &&
                    minAnchorDistSq > 36.0f &&
                    (portalW <= 0.0f || portalH <= 0.0f ||
                     (portalW * portalH < 0.0025f && std::min(portalW, portalH) < 0.03f)))
                {
                    planarMirrorActive = false;
                    sLastWinningMirrorLocalId = 0u;
                    sCoplanarMirrorAnchors.clear();
                    firedodoResetFramePlanarMirrorPortal();
                }
                else
                {
                    sFramePlanarMirrorPortal.valid = true;
                    sFramePlanarMirrorPortal.hasMirrorViewProj = true;
                    sFramePlanarMirrorPortal.ndcRect[0] = portalMinX;
                    sFramePlanarMirrorPortal.ndcRect[1] = portalMaxX;
                    sFramePlanarMirrorPortal.ndcRect[2] = portalMinY;
                    sFramePlanarMirrorPortal.ndcRect[3] = portalMaxY;
                    sFramePlanarMirrorPortal.planeWorld[0] = bestNx;
                    sFramePlanarMirrorPortal.planeWorld[1] = bestNy;
                    sFramePlanarMirrorPortal.planeWorld[2] = bestNz;
                    sFramePlanarMirrorPortal.planeWorld[3] = bestD;
                    std::memcpy(sFramePlanarMirrorPortal.mirrorViewProj, planarMirrorViewProj.data(), sizeof(sFramePlanarMirrorPortal.mirrorViewProj));
                }
                // Keep ALL IsMirror probes in sLocalProbes as a MultiProbe cubemap safety net, demoting coplanar thin
                // mirror boxes behind room/non-coplanar probes instead of erasing them.
                if (planarMirrorActive)
                for (LocalProbeCandidate& lp : sLocalProbes)
                {
                    if (!lp.isThinMirrorCandidate)
                    {
                        continue;
                    }
                    const float nDot =
                        bestNx * lp.mirrorNormal[0] +
                        bestNy * lp.mirrorNormal[1] +
                        bestNz * lp.mirrorNormal[2];
                    const float coplanarDist = std::fabs(
                        bestNx * lp.mirrorOrigin[0] +
                        bestNy * lp.mirrorOrigin[1] +
                        bestNz * lp.mirrorOrigin[2] +
                        bestD);
                    if (nDot >= 0.99f && coplanarDist <= 0.30f)
                    {
                        lp.isCoplanarThinMirror = true;
                    }
                }
            }
            std::sort(
                sLocalProbes.begin(),
                sLocalProbes.end(),
                [](const LocalProbeCandidate& a, const LocalProbeCandidate& b) {
                    if (a.isCoplanarThinMirror != b.isCoplanarThinMirror)
                    {
                        return !a.isCoplanarThinMirror;
                    }
                    if (std::fabs(a.sortDist - b.sortDist) > 1e-3f)
                    {
                        return a.sortDist < b.sortDist;
                    }
                    if (std::fabs(a.centerDist - b.centerDist) > 1e-3f)
                    {
                        return a.centerDist < b.centerDist;
                    }
                    return a.localId < b.localId;
                });
        }
        const bool selfShadowOrMirrorNeedsMouselookDraws =
            planarMirrorActive ||
            (gSavedSettings.controlExists("RenderShadowDetail") &&
             gSavedSettings.getS32("RenderShadowDetail") > 0);
        retainMouselookHiddenSelfDraws =
            selfInMouselookMainView &&
            selfShadowOrMirrorNeedsMouselookDraws &&
            gAgent.getShowAvatar() &&
            gAgent.isOutfitChosen();
        runStep2aStaticAndRiggedMaps();
        const double texWallBeforeAvatarLoop = texResolver.frameTexResolveWallMs;
        runAvatarMeshAndCrowdLoop();
        const double avatarLoopTexWallMs = texResolver.frameTexResolveWallMs - texWallBeforeAvatarLoop;
        runStep2bVolumes();
        runMirrorsAndOutlines();
        // Round 29: the live world matrices of the unrigged attachments step 2a held at the pose of
        // their avatar's last skin refresh (holdUnriggedAttachmentPoses) go back before anything
        // outside the record reads them.
        restoreUnriggedAttachmentPoses();
        auto& st = nativeCutoverState();
        std::unique_lock<std::mutex> stPublishLock(st.mutex);
        auto& plannedMultiProbes = localProbesOut.plannedMultiProbes;
        // Wave B (Etapp 3) + Fas 19 zero-copy publication under st.mutex:
        const U32 activeWaterRegionCount = static_cast<U32>(sFrameRegionWaterEntries.size());
        if (waterSkyLightsOut.punctualLights) st.punctualLights.swap(*waterSkyLightsOut.punctualLights);
        st.punctualLightSlotChangedMask = waterSkyLightsOut.punctualLightSlotChangedMask;
        st.projectorShadowCount = frameProjShadowCount;
        st.projectorShadowViewProj = frameProjShadowVp;
        st.projectorShadowSphereCamRel = frameProjShadowSphere;
        st.terrainRegions.swap(sFrameTerrainRegions);
        st.regionWaterEntries.swap(sFrameRegionWaterEntries);
        std::swap(st.waterExclusionVertices, sWaterExclusionVerts);
        std::swap(st.waterExclusionIndices, sWaterExclusionIndices);
        std::swap(st.waterExclusionDraws, sWaterExclusionDraws);
        st.cameraInsideWaterExclusion = cameraInsideWaterExclusion;

        sFas19Telemetry.preWaterAlphaDrawsLastFrame.store(sFramePreWaterAlphaCount, std::memory_order_relaxed);
        sFas19Telemetry.postWaterAlphaDrawsLastFrame.store(sFramePostWaterAlphaCount, std::memory_order_relaxed);
        sFas19Telemetry.preWaterBodyDepthDrawsLastFrame.store(sFramePreWaterBodyDepthCount, std::memory_order_relaxed);
        sFas19Telemetry.straddlingWaterAlphaDrawsLastFrame.store(sFrameStraddlingWaterAlphaCount, std::memory_order_relaxed);
        sFas19Telemetry.activeWaterRegionsLastFrame.store(activeWaterRegionCount, std::memory_order_relaxed);
        sFas19Telemetry.waterRegionDiscontinuitiesResolvedLastFrame.store(sFrameWaterRegionDiscontinuitiesCount, std::memory_order_relaxed);
        sFas19Telemetry.visibleAlphaMaskTexturesMarkedLastFrame.store(sFrameVisibleAlphaMaskMarkedCount, std::memory_order_relaxed);
        sFas19Telemetry.neighborAlphaBoostedTexturesLastFrame.store(sFrameNeighborAlphaBoostedCount, std::memory_order_relaxed);
        sFas19Telemetry.classicLindenTreesHarvestedLastFrame.store(sFrameClassicLindenTreesCount, std::memory_order_relaxed);
        sFas19Telemetry.gpuTexMatrixDrawsLastFrame.store(sFrameGpuTexMatrixDrawsCount, std::memory_order_relaxed);
        sFas19Telemetry.gpuTexMatrixDynamicVbBytesLastFrame.store(0u, std::memory_order_relaxed);
        sFas19Telemetry.particleDynamicStreamDrawsLastFrame.store(sFrameParticleDynDrawsCount, std::memory_order_relaxed);
        sFas19Telemetry.particleDynamicStreamBytesLastFrame.store(sFrameParticleDynBytesCount, std::memory_order_relaxed);
        st.bloomEnabled = displayAndExposurePolicy.bloomEnabled;
        st.bloomIntensity = displayAndExposurePolicy.bloomIntensity;
        st.bloomThreshold = displayAndExposurePolicy.bloomThreshold;
        st.bloomKnee = displayAndExposurePolicy.bloomKnee;
        st.bloomIterations = displayAndExposurePolicy.bloomIterations;
        // Wave C (Etapp 4 + Etapp 5) publication under st.mutex:
        st.debugAlphaActive = showDebugAlpha;
        st.gtaoEnabled = frameGtaoEnabled;
        st.ssaoFactor = frameSsaoFactor;
        st.ssaoEffect = frameSsaoEffect;
        st.gtaoRadiusMeters = frameGtaoRadiusMeters;
        st.ssaoMaxScale = frameSsaoMaxScale;
        st.dofEnabled = displayAndExposurePolicy.dofEnabled;
        st.dofFocusDistance = displayAndExposurePolicy.dofFocusDistance;
        st.dofFNumber = displayAndExposurePolicy.dofFNumber;
        st.dofFocalLengthMm = displayAndExposurePolicy.dofFocalLengthMm;
        st.dofMaxCoCPixels = displayAndExposurePolicy.dofMaxCoCPixels;
        st.dofFovRadians = displayAndExposurePolicy.dofFovRadians;
        st.noPost = displayAndExposurePolicy.noPost;
        st.fsaaMode = displayAndExposurePolicy.fsaaMode;
        st.cloudNoiseTexSlot = waterSkyLightsOut.cloudNoiseSlot;
        st.sunTexSlot = waterSkyLightsOut.sunTexSlot;
        st.moonTexSlot = waterSkyLightsOut.moonTexSlot;
        st.cloudScrollXY = frameCloudScrollXY;
        st.cloudScaleCoverageDensity = waterSkyLightsOut.cloudScaleCovDensVar;
        st.cloudColorRGB = waterSkyLightsOut.linearCloudColorRGB;
        st.moonDirection = waterSkyLightsOut.moonDirection;
        st.moonPhaseAndBrightness = waterSkyLightsOut.moonPhaseAndBrightness;
        st.starBrightnessAndTime = frameStarBrightnessAndTime;
        st.sunBillboardUpAndScale = waterSkyLightsOut.sunBillboardUpAndScale;
        st.moonBillboardUpAndScale = waterSkyLightsOut.moonBillboardUpAndScale;
        st.planarMirrorActive = planarMirrorActive;
        st.planarMirrorPlaneWorld = planarMirrorPlaneWorld;
        st.planarMirrorViewProj = planarMirrorViewProj;
        st.planarMirrorIntensity = planarMirrorIntensity;
        if (st.multiProbeRequests.size() != kFiredodoMaxActiveMultiProbes)
        {
            st.multiProbeRequests.resize(kFiredodoMaxActiveMultiProbes);
        }
        for (U32 si = 0u; si < kFiredodoMaxActiveMultiProbes; ++si)
        {
            auto& dstReq = st.multiProbeRequests[si];
            const auto& srcSlot = plannedMultiProbes[si];
            if (!srcSlot.valid || srcSlot.probeKey == 0u)
            {
                dstReq = FiredodoMultiProbeCaptureRequest{};
                continue;
            }
            if (dstReq.probeKey != srcSlot.probeKey)
            {
                dstReq.scene.reset();
            }
            dstReq.probeKey = srcSlot.probeKey;
            dstReq.originWorld = srcSlot.originWorld;
            dstReq.radius = srcSlot.radius;
            dstReq.ambiance = srcSlot.ambiance;
            if (srcSlot.capturedScene)
            {
                dstReq.scene = std::move(plannedMultiProbes[si].capturedScene);
            }
        }
        const bool staticArenaGenReset = (st.staticArenaGeneration != sStaticArenaGeneration);
        if (staticArenaGenReset)
        {
            st.staticArenaDeltaVertices.clear();
            st.staticArenaDeltaIndices.clear();
            st.staticArenaGeneration = sStaticArenaGeneration;
            if (!firedodoIsRenderThreadEnabled())
            {
                st.staticArenaUploadedGen = 0u;
                st.staticArenaGpuUploadedVerts = 0u;
                st.staticArenaGpuUploadedIndices = 0u;
            }
        }
        const std::size_t staticCopyBaseVertOff = st.staticArenaDeltaVertices.size();
        const std::size_t staticCopyBaseIdxOff = st.staticArenaDeltaIndices.size();
        if (!sStaticArenaCopyVertSpans.empty() || !sStaticArenaCopyIdxSpans.empty() || staticArenaGenReset)
        {
            firedodoPublishDirectNativeStaticArenaCopySpans(
                sStaticArenaGeneration,
                staticArenaGenReset,
                staticCopyBaseVertOff,
                sStaticArenaCopyVertSpans.data(),
                sStaticArenaCopyVertSpans.size(),
                staticCopyBaseIdxOff,
                sStaticArenaCopyIdxSpans.data(),
                sStaticArenaCopyIdxSpans.size());
        }
        if (!sStaticArenaDeltaVerts.empty())
        {
            if (st.staticArenaDeltaVertices.empty())
            {
                std::swap(st.staticArenaDeltaVertices, sStaticArenaDeltaVerts);
            }
            else
            {
                st.staticArenaDeltaVertices.insert(
                    st.staticArenaDeltaVertices.end(),
                    sStaticArenaDeltaVerts.begin(),
                    sStaticArenaDeltaVerts.end());
            }
        }
        if (!sStaticArenaDeltaIndices.empty())
        {
            if (st.staticArenaDeltaIndices.empty())
            {
                std::swap(st.staticArenaDeltaIndices, sStaticArenaDeltaIndices);
            }
            else
            {
                st.staticArenaDeltaIndices.insert(
                    st.staticArenaDeltaIndices.end(),
                    sStaticArenaDeltaIndices.begin(),
                    sStaticArenaDeltaIndices.end());
            }
        }
        st.staticArenaTotalVerts = sStaticArenaTotalVerts;
        st.staticArenaTotalIndices = sStaticArenaTotalIndices;
        // Retain up to ~18 MB vertices + ~8 MB indices across frames so club burst uploads do not
        // free/realloc/zero-fault staging vectors every frame (2-4.6 ms allocMs spikes).
        if (sStaticArenaDeltaVerts.capacity() > 524288u)
        {
            std::vector<D3D12NativeSceneVertex>().swap(sStaticArenaDeltaVerts);
        }
        if (sStaticArenaDeltaIndices.capacity() > 4194304u)
        {
            std::vector<U32>().swap(sStaticArenaDeltaIndices);
        }
        const auto tScenePublishNow = std::chrono::steady_clock::now();
        const auto safeSubMs = [](ClubClock::time_point a, ClubClock::time_point b) noexcept -> double {
            if (a == ClubClock::time_point{} || b == ClubClock::time_point{} || b < a) return 0.0;
            return std::chrono::duration<double, std::milli>(b - a).count();
        };
        st.lastFramePerfStats.cpuSceneHarvestMs =
            std::chrono::duration<double, std::milli>(tScenePublishNow - tSceneStart).count();
        st.lastFramePerfStats.cpuGeomPreHarvestMs = geomPreHarvestMs;
        st.lastFramePerfStats.cpuHarvestPre2aMs =
            std::chrono::duration<double, std::milli>(tStep2aStart - tSceneStart).count();
        st.lastFramePerfStats.cpuHarvestPost2cMs =
            std::chrono::duration<double, std::milli>(tScenePublishNow - tStep2cEnd).count();
        st.lastFramePerfStats.cpuStep2aMs =
            std::chrono::duration<double, std::milli>(tStep2aEnd - tStep2aStart).count();
        sPrevStep2aWasSlow = (st.lastFramePerfStats.cpuStep2aMs >= 8.0);
        st.lastFramePerfStats.cpuStep2aCandidateCollectionMs =
            std::chrono::duration<double, std::milli>(tStep2aCandidates - tStep2aStart).count();
        st.lastFramePerfStats.cpuStep2aSortMs =
            std::chrono::duration<double, std::milli>(tStep2aSorted - tStep2aCandidates).count();
        st.lastFramePerfStats.cpuStep2aDrawResolutionMs =
            std::chrono::duration<double, std::milli>(tStep2aResolved - tStep2aSorted).count();
        st.lastFramePerfStats.cpuStep2aPickAndRetainedMs =
            std::chrono::duration<double, std::milli>(tStep2aEnd - tStep2aResolved).count();
        st.lastFramePerfStats.step2aResolutionProfile = step2aResolutionProfile;
        if (rawAdmissionWork && step2aResolutionProfile.rawAdmissionAttempts)
        {
            firedodo_step2a_raw::pending = {&st, st.directPresentFrameSerial + 1u, frameNum,
                step2aResolutionProfile.rawAdmissionAttempts, step2aResolutionProfile.rawInputBytesOffered,
                *rawAdmissionWork};
        }
        st.lastFramePerfStats.cpuStep2bMs =
            std::chrono::duration<double, std::milli>(tStep2bEnd - tStep2aEnd).count();
        st.lastFramePerfStats.cpuStep2bAvatarMs =
            std::chrono::duration<double, std::milli>(tStep2bAvatarEnd - tStep2aEnd).count();
        st.lastFramePerfStats.cpuStep2bAvRiggedMapMs = safeSubMs(tStep2aEnd, tRiggedMapEnd);
        st.lastFramePerfStats.cpuStep2bAvCrowdMs = safeSubMs(tCrowdLoop, tCrowdLoopEnd);
        st.lastFramePerfStats.cpuStep2bAvArenaMs = safeSubMs(tCrowdLoopEnd, tStep2bAvatarEnd);
        {
            auto& s0 = firedodo_d3d12_crowd_step0::pendingStep0HarvestSample();
            s0.rigMapMs = st.lastFramePerfStats.cpuStep2bAvRiggedMapMs;
            s0.arenaMs = st.lastFramePerfStats.cpuStep2bAvArenaMs;
            s0.avatarImpostorDraws = static_cast<U32>(impostorBillboards.size());
            for (const auto& d : mergedDraws)
            {
                const bool isAv = ((d.materialFlags & (kFiredodoGpuSkinnedArenaFlag | 128u)) != 0u);
                const bool isAlp = (d.pipelineKind == 2u);
                if (isAv)
                {
                    if (isAlp) ++s0.avatarAlphaDraws;
                    else ++s0.avatarOpaqueDraws;
                }
                else
                {
                    if (isAlp) ++s0.worldAlphaDraws;
                    else ++s0.worldOpaqueDraws;
                }
            }
            firedodo_d3d12_crowd_step0::step0CrowdTelemetry().recordHarvest(s0);
        }
        st.lastFramePerfStats.cpuStep2bOctreeMs =
            std::chrono::duration<double, std::milli>(tStep2bEnd - tStep2bAvatarEnd).count();
        st.lastFramePerfStats.cpuStep2bOctCandMs = safeSubMs(tStep2bAvatarEnd, t2bOctCandEnd);
        st.lastFramePerfStats.cpuStep2bOctParMs = safeSubMs(t2bOctCandEnd, t2bOctParEnd);
        st.lastFramePerfStats.cpuStep2bOctCommitMs = safeSubMs(
            t2bOctParEnd == ClubClock::time_point{} ? t2bOctCandEnd : t2bOctParEnd, t2bOctCommitEnd);
        st.lastFramePerfStats.cpuStep2bOctCaptureMs = safeSubMs(t2bOctCommitEnd, tStep2bEnd);
        st.lastFramePerfStats.step2bOctBatchHit = usedRetainedStep2bOctBatch ? 1u : 0u;
        st.lastFramePerfStats.step2bOctMissReasonMask = usedRetainedStep2bOctBatch ? 0u : frameStep2bOctMissMask;
        st.lastFramePerfStats.step2bOctCaptureSkipped =
            (allowRetainedStep2bOctBatch && !usedRetainedStep2bOctBatch && !canCaptureRetainedStep2bOctBatch) ? 1u : 0u;
        st.lastFramePerfStats.step2bOctSortedCount = static_cast<U32>(sortedObjects.size());
        st.lastFramePerfStats.step2aRetainedCaptures = frameStep2aRetainedCaptures;
        st.lastFramePerfStats.riggedUploadNewCount = frameRiggedUploadNew;
        st.lastFramePerfStats.riggedUploadGeomCount = frameRiggedUploadGeom;
        st.lastFramePerfStats.riggedUploadBakeCount = frameRiggedUploadBake;
        st.lastFramePerfStats.riggedUploadAsyncCount = frameRiggedUploadAsync;
        st.lastFramePerfStats.avatarWakesDeferred = frameAvatarWakesDeferred;
        st.lastFramePerfStats.ownerHierarchyMode = frameOwnerHierarchyMode;
        const PendingStateSortPhaseStats ssPh = std::exchange(sPendingStateSortPhases, PendingStateSortPhaseStats{});
        st.lastFramePerfStats.cpuStateSortTotalMs = ssPh.valid ? ssPh.tot : 0.0;
        st.lastFramePerfStats.cpuStateSortDrawableGroupsMs = ssPh.valid ? ssPh.drwG : 0.0;
        st.lastFramePerfStats.cpuStateSortBridgesMs = ssPh.valid ? ssPh.brg : 0.0;
        st.lastFramePerfStats.cpuStateSortVisibleGroupsMs = ssPh.valid ? ssPh.visG : 0.0;
        st.lastFramePerfStats.cpuStateSortVisibleDrawablesMs = ssPh.valid ? ssPh.visD : 0.0;
        st.lastFramePerfStats.cpuStateSortPostQMs = ssPh.valid ? ssPh.pQ : 0.0;
        st.lastFramePerfStats.cpuStateSortPostDrawableGeomMs = ssPh.valid ? ssPh.pDG : 0.0;
        st.lastFramePerfStats.cpuStateSortPostPriorityMs = ssPh.valid ? ssPh.pPrio : 0.0;
        st.lastFramePerfStats.cpuStateSortPostMapMs = ssPh.valid ? ssPh.pMap : 0.0;
        st.lastFramePerfStats.cpuStateSortPostMeshMs = ssPh.valid ? ssPh.pMsh : 0.0;
        st.lastFramePerfStats.cpuStep2cMs =
            std::chrono::duration<double, std::milli>(tStep2cEnd - tStep2bEnd).count();
        if (!gHeadlessClient && st.lastFramePerfStats.cpuSceneHarvestMs > 25.0)
        {
            static thread_local U32 sLastSlowHarvestLogFrame = 0u;
            if (frameNum < sLastSlowHarvestLogFrame || (frameNum - sLastSlowHarvestLogFrame) >= 30u)
            {
                sLastSlowHarvestLogFrame = frameNum;
                LL_WARNS("Firedodo")
                    << "[D3D12SceneHarvestSlow] frame=" << frameNum
                    << " totMs=" << st.lastFramePerfStats.cpuSceneHarvestMs
                    << " pre=" << st.lastFramePerfStats.cpuHarvestPre2aMs
                    << " 2a=" << st.lastFramePerfStats.cpuStep2aMs
                    << "(cand=" << st.lastFramePerfStats.cpuStep2aCandidateCollectionMs
                    << ",res=" << st.lastFramePerfStats.cpuStep2aDrawResolutionMs
                    << ",seq=" << (step2aResolutionProfile.enabled ? step2aResolutionProfile.sequentialDrawMs : -1.0)
                    << ",seqN=" << step2aResolutionProfile.sequentialDraws
                    << ",slcBld=" << (step2aResolutionProfile.enabled ? step2aResolutionProfile.staticSliceBuildMs : -1.0)
                    << ",texRes=" << (step2aResolutionProfile.enabled ? step2aResolutionProfile.textureResolveMs : -1.0)
                    << ",wJoin=" << step2aResolutionProfile.workerJoinMs
                    << ",resOutsideParallel=" << std::max(0.0, st.lastFramePerfStats.cpuStep2aDrawResolutionMs -
                                                         step2aResolutionProfile.workerJoinMs)
                    << ",pickRet=" << st.lastFramePerfStats.cpuStep2aPickAndRetainedMs << ")"
                    << " 2bAv=" << st.lastFramePerfStats.cpuStep2bAvatarMs
                    << "(map=" << st.lastFramePerfStats.cpuStep2bAvRiggedMapMs
                    << ",prep=" << safeSubMs(tRiggedMapEnd, tCrowdLoop)
                    << ",crw=" << st.lastFramePerfStats.cpuStep2bAvCrowdMs
                    << ",arn=" << st.lastFramePerfStats.cpuStep2bAvArenaMs
                    << ",loopTexWall=" << avatarLoopTexWallMs << ")"
                    << " 2bOct=" << st.lastFramePerfStats.cpuStep2bOctreeMs
                    << "(cand=" << st.lastFramePerfStats.cpuStep2bOctCandMs
                    << ",com=" << st.lastFramePerfStats.cpuStep2bOctCommitMs
                    << ",par=" << st.lastFramePerfStats.cpuStep2bOctParMs
                    << ",sortN=" << st.lastFramePerfStats.step2bOctSortedCount << ")"
                    << " 2c=" << st.lastFramePerfStats.cpuStep2cMs
                    << " post=" << st.lastFramePerfStats.cpuHarvestPost2cMs
                    << " draws=" << mergedDraws.size()
                    << " tex(warmup=" << inInitialWarmupWindow
                    << ",moving=" << texResolver.isCameraMovingForBudget
                    << ",polls=" << texResolver.texturePollsThisFrame
                    << ",uploads=" << texResolver.newTextureUploadsThisFrame
                    << ",warmRequests=" << texResolver.warmBcnRequestsThisFrame
                    << ",wallMs=" << texResolver.frameTexResolveWallMs << ")"
                    << " frameRigUp(new=" << frameRiggedUploadNew << ",async=" << frameRiggedUploadAsync
                    << ",KB=" << (sFrameRiggedBindUploadBytes / 1024u) << ")"
                    << LL_ENDL;
            }
        }
        st.lastFramePerfStats.gpuSkinVertsDispatched = sFrameGpuSkinVertsDispatched;
        st.lastFramePerfStats.gpuSkinPoseCacheHits = sFrameGpuSkinPoseCacheHits;
        sRetainedSceneDiag.riggedWeightedPoseHitsLastFrame.store(sFrameRiggedWeightedPoseHits, std::memory_order_relaxed);
        if (rebuildPickablesThisFrame)
        {
            std::swap(st.pickableObjects, recorded);
            sLastPickCamOrigin = camOriginArr;
            sLastPickCamFwd = camFwdArr;
            sLastPickFrame = frameNum;
            sLastPickRegionHandle = curPickRegionHandle;
            sLastPickVolEpoch = curPickVolEpoch;
            sLastPickZoomSq = camZoomFactorSq;
        }
        else if (std::isfinite(pickCamMoveSq) && pickCamMoveSq > 1.0e-8f)
        {
            for (D3D12PickableObjectRecord& pRec : st.pickableObjects)
            {
                pRec.centerCamRel[0] -= pickCamDx;
                pRec.centerCamRel[1] -= pickCamDy;
                pRec.centerCamRel[2] -= pickCamDz;
            }
            sLastPickCamOrigin = camOriginArr;
        }
        std::swap(st.sceneVertices, mergedVerts);
        std::swap(st.sceneIndices, mergedIndices);
        st.sceneTextureKeyPacket = harvestedTextureKeys;
        std::swap(st.sceneDraws, mergedDraws);
        if (traceGrassThisFrame && grassAtlasKey != 0u)
        {
            const auto slotIt = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(grassAtlasKey));
            const U32 wi = slotIt != st.directPresentWorldTexKeyToSlotIdx.end() &&
                slotIt->second < kDirectNativeWorldTexSlotCount &&
                st.directPresentWorldTexKey[slotIt->second] == grassAtlasKey
                ? slotIt->second : kDirectNativeWorldTexSlotCount;
            U32 maskedDraws = 0u;
            if (wi < kDirectNativeWorldTexSlotCount)
            {
                const U32 slot = firedodoWorldTexPoolIdxToSrvSlot(wi);
                maskedDraws = static_cast<U32>(std::count_if(st.sceneDraws.begin(), st.sceneDraws.end(), [&](const auto& draw) {
                    return draw.textureSlot == slot && draw.pipelineKind == 1u && draw.indexCount >= 3u;
                }));
            }
            LL_INFOS("Firedodo") << "D3D12GrassAtlasTrace frame=" << frameNum
                << " hasSlot=" << (wi < kDirectNativeWorldTexSlotCount)
                << " submittedExtent=" << (wi < kDirectNativeWorldTexSlotCount ? st.directPresentWorldTexSubmittedExtent[wi] : 0u)
                << " maskedDrawsUsingAtlas=" << maskedDraws << LL_ENDL;
        }
        std::swap(st.scenePbrRoleUvPairs, mergedPbrRoleUvPairs);
        std::swap(st.impostorBakeVertices, impostorBakeVerts);
        std::swap(st.impostorBakeIndices, impostorBakeIndices);
        std::swap(st.impostorBakeDraws, impostorBakeDraws);
        std::swap(st.impostorBakeJobs, impostorBakeJobs);
        std::swap(st.impostorBillboards, impostorBillboards);
        std::swap(st.proxyMaterialDraws, proxyMaterialDraws);
        st.proxyMaterialDrawsAnyTexMatrix = proxyMaterialDrawsAnyTexMatrix;
        const bool isMainWorldPass =
            profileWorldCamera && gPipeline.mRT == &gPipeline.mMainRT &&
            !LLPipeline::sShadowRender && !LLPipeline::sReflectionRender && !LLPipeline::sImpostorRender &&
            !LLPipeline::sRenderingHUDs && !gPipeline.mHeroProbeManager.isRenderingPlanarMirror();
        const U32 loadingMarkers = captureAvatarRepresentations(frameNum, isMainWorldPass,
            st.sceneDraws, st.impostorBillboards);
        const U64 publishedGbufferPasses = ++st.gbufferPassesRecorded;
        const U64 publishedFrameSerial = st.directPresentFrameSerial;
        const std::size_t publishedImpBbCount = st.impostorBillboards.size();
        const std::size_t publishedImpBakeJobs = st.impostorBakeJobs.size();
        const D3D12FramePerfStats publishedPerfStats = st.lastFramePerfStats;
        const auto publishedPbrSkyLighting = st.pbrSkyLighting;
        stPublishLock.unlock();
        // R152: Lightweight self-avatar animation freeze watchdog. Silent during normal animation;
        // logs once per 300 frames (and on recovery) if self is paused, has 0 active motions, or
        // hits 100% GPU skin pose cache for >=60 consecutive main-view frames outside teleport.
        if (!gHeadlessClient && isMainWorldPass &&
            gAgent.getTeleportState() == LLAgent::TELEPORT_NONE &&
            isAgentAvatarValid() && gAgentAvatarp->isBuilt())
        {
            const U32 selfTotalRigged = sFrameSelfRiggedSlicesDispatched + sFrameSelfRiggedPoseHits;
            if (selfTotalRigged > 0u && sFrameSelfRiggedSlicesDispatched == 0u)
            {
                ++sSelfAnimZeroSkinStreak;
            }
            else if (sFrameSelfRiggedSlicesDispatched > 0u)
            {
                sSelfAnimZeroSkinStreak = 0u;
            }
            const bool selfPaused = gAgentAvatarp->areAnimationsPaused();
            const std::size_t selfActiveMotions = gAgentAvatarp->getMotionController().getActiveMotions().size();
            const bool selfStaticFreeze = (sSelfAnimZeroSkinStreak >= 60u);
            const bool anomalyNow = selfPaused || (selfActiveMotions == 0u) || selfStaticFreeze;
            if (anomalyNow)
            {
                const bool shouldLog = !sSelfAnimAnomalyActive ||
                    (frameNum >= sSelfAnimLastDiagFrame && (frameNum - sSelfAnimLastDiagFrame) >= 300u);
                if (shouldLog)
                {
                    const char* reason = selfPaused
                        ? "paused"
                        : ((selfActiveMotions == 0u) ? "no-motions" : "static-pose");
                    U32 selfCadence = 1u;
                    const std::uint16_t selfDecIdx = sRoFrameAttachmentOwners.findByAvatar(gAgentAvatarp.get());
                    if (selfDecIdx > 0u && selfDecIdx < sRoFrameAvatarDecisions.size())
                    {
                        selfCadence = sRoFrameAvatarDecisions[selfDecIdx].skinCadence;
                    }
                    S32 selectedCount = 0;
                    S32 selectType = -1;
                    if (auto* selMgr = LLSelectMgr::getInstance())
                    {
                        if (auto sel = selMgr->getSelection())
                        {
                            selectedCount = sel->getObjectCount();
                            selectType = static_cast<S32>(sel->getSelectType());
                        }
                    }
                    struct SelfAnimPauseRefProbe : public LLCharacter
                    {
                        static S32 readRefCount(const LLCharacter* ch) noexcept
                        {
                            if (!ch) return 0;
                            const auto& req = ch->*(&SelfAnimPauseRefProbe::mPauseRequest);
                            return req.notNull() ? req->getNumRefs() : 0;
                        }
                    };
                    LL_WARNS("Firedodo")
                        << "[D3D12SelfAnimDiag] frame=" << frameNum
                        << " reason=" << reason
                        << " streak=" << sSelfAnimZeroSkinStreak
                        << " paused=" << (selfPaused ? 1 : 0)
                        << " pauseRefs=" << SelfAnimPauseRefProbe::readRefCount(gAgentAvatarp.get())
                        << " pixelArea=" << gAgentAvatarp->getPixelArea()
                        << " activeMotions=" << selfActiveMotions
                        << " signaledAnims=" << gAgentAvatarp->mSignaledAnimations.size()
                        << " updatePeriod=" << gAgentAvatarp->getUpdatePeriod()
                        << " visible=" << (gAgentAvatarp->isVisible() ? 1 : 0)
                        << " selected=" << selectedCount
                        << " selectType=" << selectType
                        << " selfSkin=" << sFrameSelfRiggedSlicesDispatched
                        << " selfPoseHits=" << sFrameSelfRiggedPoseHits
                        << " selfVerts=" << sFrameSelfRiggedVertsDispatched
                        << " selfCadence=" << selfCadence
                        << " selfPoseHash=" << sFrameSelfRiggedFirstPoseHash
                        << LL_ENDL;
                    sSelfAnimLastDiagFrame = frameNum;
                }
                sSelfAnimAnomalyActive = true;
            }
            else if (sSelfAnimAnomalyActive)
            {
                LL_INFOS("Firedodo")
                    << "[D3D12SelfAnimDiag] frame=" << frameNum
                    << " reason=recovered"
                    << " activeMotions=" << selfActiveMotions
                    << " pixelArea=" << gAgentAvatarp->getPixelArea()
                    << " selfSkin=" << sFrameSelfRiggedSlicesDispatched
                    << " selfPoseHits=" << sFrameSelfRiggedPoseHits
                    << " selfVerts=" << sFrameSelfRiggedVertsDispatched
                    << LL_ENDL;
                sSelfAnimAnomalyActive = false;
                sSelfAnimLastDiagFrame = frameNum;
            }
        }
        else if (isMainWorldPass)
        {
            sSelfAnimZeroSkinStreak = 0u;
        }
        if (periodicSampleFrame && !gHeadlessClient && sRoFrameAvatarDecisions.size() > 8u)
        {
            const auto clubDurationMs = [](ClubClock::duration d) noexcept -> double {
                return std::chrono::duration<double, std::milli>(d).count();
            };
            LL_INFOS("Firedodo")
                << "[D3D12ClubBreakdown] frame=" << (publishedFrameSerial + 1u)
                << " avDec=" << (sRoFrameAvatarDecisions.size() - 1u)
                << " live3D=" << curLive3DAvatarCount
                << " impBB=" << (publishedImpBbCount - loadingMarkers)
                << " loading=" << loadingMarkers
                << " gpuBB=" << sFas17SceneTelemetry.activeNormalImpostorsCount.load(std::memory_order_relaxed)
                << " jellyBB=" << sFas17SceneTelemetry.activeJellyDollImpostorsCount.load(std::memory_order_relaxed)
                << " bakes=" << publishedImpBakeJobs
                << " replayHits=" << frameStep2bRiggedFastReplayHits
                << " replayMiss=" << frameStep2bRiggedFastReplayMisses
                << " rigSlices=" << sRiggedSliceCache.size()
                << " crwMs=" << publishedPerfStats.cpuStep2bAvCrowdMs
                << " prewarmMs=" << clubDurationMs(clubAvatarLoop.prewarmTime)
                << " bodyMs=" << clubDurationMs(clubAvatarLoop.bodyTime)
                << " attMs=" << clubDurationMs(clubAvatarLoop.attachmentTime)
                << " bakeMs=" << clubDurationMs(clubAvatarLoop.bakeTime)
                << " mapMs=" << publishedPerfStats.cpuStep2bAvRiggedMapMs
                << " candMs=" << publishedPerfStats.cpuStep2aCandidateCollectionMs
                << " pickRetMs=" << publishedPerfStats.cpuStep2aPickAndRetainedMs
                // Round 30: the parts of attMs (ClubAvatarLoopProfile). attWalkMs is the attachment
                // walk and the per-prim checks outside the face harvest; attOtherMs is the face harvest
                // outside the fast replays and the batches (texture entries, synthetic drawinfos,
                // replay records). attRigPackMs is part of attRigBatchMs; attTexMs overlaps the rest.
                << " attHarvMs=" << clubAvatarLoop.attHarvestMs
                << " attWalkMs=" << (clubDurationMs(clubAvatarLoop.attachmentTime) - clubAvatarLoop.attHarvestMs)
                << " attRigReplayMs=" << clubAvatarLoop.attRigReplayMs
                << " attStaticReplayMs=" << clubAvatarLoop.attStaticReplayMs
                << " attRigBatchMs=" << clubAvatarLoop.attRigBatchMs
                << " attRigPackMs=" << clubAvatarLoop.attRigPackMs
                << " attStaticBatchMs=" << clubAvatarLoop.attStaticBatchMs
                << " attOtherMs=" << (clubAvatarLoop.attHarvestMs - clubAvatarLoop.attRigReplayMs -
                                      clubAvatarLoop.attStaticReplayMs - clubAvatarLoop.attRigBatchMs -
                                      clubAvatarLoop.attStaticBatchMs)
                << " attTexMs=" << clubAvatarLoop.attTexMs
                << " attPrims=" << clubAvatarLoop.attPrims
                << " attRigFaces=" << clubAvatarLoop.attRigFaces
                << " attStaticFaces=" << clubAvatarLoop.attStaticFaces
                << " attRigPacks=" << clubAvatarLoop.attRigPacks
                // Round 32: parts of attRigReplayMs and the replayed prims and faces.
                << " attRigValidateMs=" << clubAvatarLoop.attRigValidateMs
                << " attRigEmitMs=" << clubAvatarLoop.attRigEmitMs
                << " attRigTexMs=" << clubAvatarLoop.attRigTexCheckMs
                << " attRigBndMs=" << clubAvatarLoop.attRigBoundsMs
                << " attRigGenLodMs=" << clubAvatarLoop.attRigGenLodMs
                << " attRigStampMs=" << clubAvatarLoop.attRigStampMs
                << " attRigPalMs=" << clubAvatarLoop.attRigPalMs
                << " proxyMs=" << clubAvatarLoop.proxyMs
                << " proxyCapMs=" << clubAvatarLoop.proxyCapMs
                << " proxyMatMs=" << clubAvatarLoop.proxyMatMs
                << " attRigReplayPrims=" << clubAvatarLoop.attRigReplayPrims
                << " attRigReplayHitPrims=" << clubAvatarLoop.attRigReplayHitPrims
                << " attRigEmitFaces=" << clubAvatarLoop.attRigEmitFaces
                // Round 33: parts of bodyMs, the body draws and the hashed parts and vertices.
                << " bodyTexMs=" << clubAvatarLoop.bodyTexMs
                << " bodyMorphHashMs=" << clubAvatarLoop.bodyMorphHashMs
                << " bodySliceMs=" << clubAvatarLoop.bodySliceMs
                << " bodySkinMs=" << clubAvatarLoop.bodySkinMs
                << " bodyEmitMs=" << clubAvatarLoop.bodyEmitMs
                << " bodyDraws=" << clubAvatarLoop.bodyDraws
                << " bodyParts=" << clubAvatarLoop.bodyParts
                << " bodyHashVerts=" << clubAvatarLoop.bodyHashVerts
                << " bodyHashReuses=" << clubAvatarLoop.bodyHashReuses
                << LL_ENDL;
        }
        if (drawInputProof && drawInputProof == eepRouteProof && pbrSkyLightingReady)
        {
            drawInputProof->eepLightingHarvest = publishedGbufferPasses;
            drawInputProof->typedEepLightingRevision = typedEepRevision;
        }
        if ((eepProof || eepLightingReadProof) && pbrSkyLightingReady)
        {
            const auto& v = publishedPbrSkyLighting;
            const auto words = worldEepLightingWords<27>(v.lightDirection, v.sunlight, v.ambient, v.lightNorm, v.blueDensity,
                v.preExposure, v.classicMode, v.skyAmbientScale, v.skySunlightScale, v.cloudShadow, v.hazeDensity,
                v.densityMultiplier, v.maxY, v.ssaoIrradianceScale, v.ssaoIrradianceMax,
                v.ssaoEffectValue, v.ssaoEffectSaturation);
            if (eepLightingReadProof)
            {
                eepLightingReadProof->harvest = publishedGbufferPasses;
                eepLightingReadProof->published = words;
                eepLightingReadProof->ready = true;
            }
            if (eepProof)
            {
                LL_INFOS("Firedodo") << "D3D12WorldEepLighting v=2 viewerFrame=" << frameNum
                    << " gbuffer=" << publishedGbufferPasses << " revision=" << eepProof->revision
                    << " offered=" << eepProof->offered << " supplied=" << static_cast<U32>(eepProof->supplied)
                    << " typed=" << static_cast<U32>(eepProof->typed)
                    << " legacyReady=" << static_cast<U32>(eepProof->legacyReady)
                    << " input=" << worldEepLightingBits(eepProof->beforePolicy)
                    << " published=" << worldEepLightingBits(words) << LL_ENDL;
            }
        }
        if (profileClubScene)
        {
            // Batch samples to avoid flushing the log during each measured frame.
            struct ClubSceneSample
            {
                U32 viewerFrame;
                std::size_t avatarDecisions;
                U32 normalImpostors;
                double step2aMs, ownerHierarchyMs, ownerObjectListMs, ownerBridgeMs, drawResolutionMs;
                double step2bAvMs, riggedMapMs, crowdLoopMs, arenaMaintenanceMs;
                ClubAvatarLoopProfile avatarLoop;
                ClubAttachmentOwnerProfile attachmentOwners;
                ClubOwnerFaceValidationProfile ownerFaceValidation;
                RiggedBindMissTotals bindMisses;
                RiggedBindPressureTotals bindPressure;
                std::size_t bakeJobs;
                U64 retainedBindBytesAtSweep;
                U32 retainedBindSlicesAtSweep;
                U64 latestRiggedArenaGpuCapBytes;
            };
            static thread_local std::array<ClubSceneSample, 16> samples{};
            static thread_local std::size_t sampleCount = 0;
            const auto ms = [](ClubClock::duration duration) {
                return std::chrono::duration<double, std::milli>(duration).count();
            };
            samples[sampleCount++] = {frameNum, sRoFrameAvatarDecisions.size() - 1u, frameNormalImpostors,
                publishedPerfStats.cpuStep2aMs, ms(tOwnerObjectList - tOwnerHierarchy),
                ms(tOwnerBridge - tOwnerObjectList), ms(tOwnerEnd - tOwnerBridge),
                publishedPerfStats.cpuStep2aDrawResolutionMs, publishedPerfStats.cpuStep2bAvatarMs,
                ms(tRiggedMapEnd - tStep2aEnd), ms(tCrowdLoopEnd - tCrowdLoop), ms(tStep2bAvatarEnd - tCrowdLoopEnd),
                clubAvatarLoop, clubAttachmentOwners, clubOwnerFaceValidation, bakeBindMisses, bakeBindPressure,
                publishedImpBakeJobs, sRetainedImpostorBindBytesAtSweep,
                sRetainedImpostorBindSlicesAtSweep,
                sFas19Telemetry.riggedArenaGpuCapBytesLastFrame.load(std::memory_order_relaxed)};
            if (sampleCount == samples.size())
            {
                std::ostringstream rows;
                rows.imbue(std::locale::classic());
                rows << std::fixed << std::setprecision(3);
                std::ostringstream avatarRows;
                avatarRows.imbue(std::locale::classic());
                avatarRows << std::fixed << std::setprecision(3);
                std::ostringstream bindRows;
                bindRows.imbue(std::locale::classic());
                std::ostringstream ownerRows;
                ownerRows.imbue(std::locale::classic());
                std::ostringstream ownerFaceRows;
                ownerFaceRows.imbue(std::locale::classic());
                std::ostringstream bindMissRows;
                bindMissRows.imbue(std::locale::classic());
                std::ostringstream pressureRows;
                pressureRows.imbue(std::locale::classic());
                // Round 31: the Round 30 parts of attachmentMs for every profiled frame, so runs without
                // [D3D12ClubBreakdown] (the fixtures make no direct presents) can split the attachment time.
                std::ostringstream attachmentPartRows;
                attachmentPartRows.imbue(std::locale::classic());
                attachmentPartRows << std::fixed << std::setprecision(3);
                // Round 33: the same for the parts of bodyMs.
                std::ostringstream bodyPartRows;
                bodyPartRows.imbue(std::locale::classic());
                bodyPartRows << std::fixed << std::setprecision(3);
                for (const auto& sample : samples)
                {
                    rows << ' ' << sample.viewerFrame << ',' << sample.avatarDecisions << ',' << sample.normalImpostors
                         << ',' << sample.step2aMs << ',' << sample.ownerHierarchyMs << ',' << sample.ownerObjectListMs
                         << ',' << sample.ownerBridgeMs << ',' << sample.drawResolutionMs << ',' << sample.step2bAvMs
                         << ',' << sample.riggedMapMs << ',' << sample.crowdLoopMs << ',' << sample.arenaMaintenanceMs;
                    const auto& avatarLoop = sample.avatarLoop;
                    avatarRows << ' ' << sample.viewerFrame << ',' << sample.avatarDecisions << ',' << sample.normalImpostors
                               << ',' << sample.crowdLoopMs << ',' << ms(avatarLoop.bodyTime) << ',' << ms(avatarLoop.attachmentTime)
                               << ',' << ms(avatarLoop.bakeTime) << ',' << avatarLoop.bodyDraws << ',' << avatarLoop.attachmentRoots
                               << ',' << avatarLoop.bakeAvatars << ',' << sample.bakeJobs;
                    bindRows << ' ' << sample.viewerFrame << ',' << avatarLoop.bakeBindUploadBytes
                             << ',' << sample.retainedBindBytesAtSweep << ',' << sample.retainedBindSlicesAtSweep
                             << ',' << sample.latestRiggedArenaGpuCapBytes;
                    const auto& owners = sample.attachmentOwners;
                    ownerRows << ' ' << sample.viewerFrame << ',' << owners.rootsRebuilt << ',' << owners.rootsReused
                              << ',' << owners.hierarchyObjectsRebuilt << ',' << owners.hierarchyObjectsReused;
                    const auto& faceValidation = sample.ownerFaceValidation;
                    ownerFaceRows << ' ' << sample.viewerFrame << ',' << faceValidation.useStamp << ',' << faceValidation.reusedTable
                                  << ',' << faceValidation.checkedFaces << ',' << faceValidation.skippedFaces
                                  << ',' << faceValidation.stampMisses << ',' << faceValidation.faceMismatches
                                  << ',' << faceValidation.stampFallbacks;
                    bindMissRows << ' ' << sample.viewerFrame;
                    for (const auto& miss : sample.bindMisses)
                    {
                        bindMissRows << ',' << miss.slices << ',' << miss.bytes;
                    }
                    pressureRows << ' ' << sample.viewerFrame;
                    for (const auto& pressure : sample.bindPressure)
                    {
                        pressureRows << ',' << pressure.slices << ',' << pressure.bytes;
                    }
                    attachmentPartRows << ' ' << sample.viewerFrame << ',' << ms(avatarLoop.attachmentTime)
                                       << ',' << avatarLoop.attHarvestMs << ',' << avatarLoop.attRigReplayMs
                                       << ',' << avatarLoop.attStaticReplayMs << ',' << avatarLoop.attRigBatchMs
                                       << ',' << avatarLoop.attRigPackMs << ',' << avatarLoop.attStaticBatchMs
                                       << ',' << avatarLoop.attTexMs << ',' << avatarLoop.attPrims
                                       << ',' << avatarLoop.attRigFaces << ',' << avatarLoop.attStaticFaces
                                       << ',' << avatarLoop.attRigPacks << ',' << avatarLoop.attRigValidateMs
                                       << ',' << avatarLoop.attRigEmitMs << ',' << avatarLoop.attRigReplayPrims
                                       << ',' << avatarLoop.attRigReplayHitPrims << ',' << avatarLoop.attRigEmitFaces;
                    bodyPartRows << ' ' << sample.viewerFrame << ',' << ms(avatarLoop.bodyTime)
                                 << ',' << avatarLoop.bodyTexMs << ',' << avatarLoop.bodyMorphHashMs
                                 << ',' << avatarLoop.bodySliceMs << ',' << avatarLoop.bodySkinMs
                                 << ',' << avatarLoop.bodyEmitMs << ',' << avatarLoop.bodyDraws
                                 << ',' << avatarLoop.bodyParts << ',' << avatarLoop.bodyHashVerts
                                 << ',' << avatarLoop.bodyHashReuses;
                }
                LL_INFOS("Firedodo") << "D3D12ClubScene v=1 fields=viewerFrame,avatarDecisions,normalImpostors,"
                    "step2aMs,ownerHierarchyMs,ownerObjectListMs,ownerBridgeMs,drawResolutionMs,step2bAvMs,"
                    "riggedMapMs,crowdLoopMs,arenaMaintenanceMs rows=" << rows.str() << LL_ENDL;
                LL_INFOS("Firedodo") << "D3D12ClubAvatarLoop v=1 fields=viewerFrame,avatarDecisions,normalImpostors,"
                    "crowdLoopMs,bodyMs,attachmentMs,bakeMs,bodyDraws,attachmentRoots,bakeAvatars,bakeJobs rows="
                    << avatarRows.str() << LL_ENDL;
                LL_INFOS("Firedodo") << "D3D12ClubImpostorBind v=1 fields=viewerFrame,bakeBindUploadBytes,"
                    "retainedBindBytesAtSweep,retainedBindSlicesAtSweep,latestRiggedArenaGpuCapBytes rows="
                    << bindRows.str() << LL_ENDL;
                LL_INFOS("Firedodo") << "D3D12ClubAttachmentOwners v=1 fields=viewerFrame,rootsRebuilt,rootsReused,"
                    << "hierarchyObjectsRebuilt,hierarchyObjectsReused rows=" << ownerRows.str() << LL_ENDL;
                LL_INFOS("Firedodo") << "D3D12ClubOwnerFaceValidation v=1 fields=viewerFrame,useStamp,reusedTable,"
                    << "checkedFaces,skippedFaces,stampMisses,faceMismatches,stampFallbacks rows=" << ownerFaceRows.str() << LL_ENDL;
                LL_INFOS("Firedodo") << "D3D12ClubRiggedBindMiss v=1 fields=viewerFrame,firstObservedSlices,firstObservedBytes,"
                    "textureWaitingSlices,textureWaitingBytes,expiredSlices,expiredBytes,geometryChangedSlices,geometryChangedBytes,"
                    "pressureSlices,pressureBytes,arenaResetSlices,arenaResetBytes,otherSlices,otherBytes rows="
                    << bindMissRows.str() << LL_ENDL;
                LL_INFOS("Firedodo") << "D3D12ClubRiggedBindPressure v=1 fields=viewerFrame,retentionBytesSlices,retentionBytesBytes,"
                    "retentionSlicesSlices,retentionSlicesBytes,bindVertexArenaSlices,bindVertexArenaBytes,"
                    "bindIndexArenaSlices,bindIndexArenaBytes,skinnedOutputArenaSlices,skinnedOutputArenaBytes rows="
                    << pressureRows.str() << LL_ENDL;
                LL_INFOS("Firedodo") << "D3D12ClubAttachmentParts v=2 fields=viewerFrame,attachmentMs,attHarvestMs,"
                    "attRigReplayMs,attStaticReplayMs,attRigBatchMs,attRigPackMs,attStaticBatchMs,attTexMs,attPrims,"
                    "attRigFaces,attStaticFaces,attRigPacks,attRigValidateMs,attRigEmitMs,attRigReplayPrims,"
                    "attRigReplayHitPrims,attRigEmitFaces rows=" << attachmentPartRows.str() << LL_ENDL;
                LL_INFOS("Firedodo") << "D3D12ClubBodyParts v=1 fields=viewerFrame,bodyMs,bodyTexMs,bodyMorphHashMs,"
                    "bodySliceMs,bodySkinMs,bodyEmitMs,bodyDraws,bodyParts,bodyHashVerts,bodyHashReuses rows="
                    << bodyPartRows.str() << LL_ENDL;
                sampleCount = 0;
            }
        }
        if (avatarProfile)
        {
            static thread_local std::array<Step2aAvatarSample, 16> samples{};
            static thread_local std::size_t sampleCount = 0;
            avatarProfile->viewerFrame = frameNum;
            avatarProfile->candidateCollectionMs = st.lastFramePerfStats.cpuStep2aCandidateCollectionMs;
            samples[sampleCount++] = *avatarProfile;
            if (sampleCount == samples.size())
            {
                const auto ms = [](ClubClock::duration elapsed) {
                    return std::chrono::duration<double, std::milli>(elapsed).count();
                };
                std::ostringstream rows;
                rows.imbue(std::locale::classic());
                rows << std::fixed << std::setprecision(6);
                for (const auto& sample : samples)
                {
                    rows << ' ' << sample.viewerFrame << ',' << sample.candidateCollectionMs
                         << ',' << ms(sample.avatarDecisionTime) << ',' << ms(sample.rosterTime) << ',' << ms(sample.rankTime)
                         << ',' << ms(sample.budgetTime) << ',' << ms(sample.policyTime) << ',' << ms(sample.schedulingTime)
                         << ',' << ms(sample.wakeTime) << ',' << ms(sample.replayResetTime) << ',' << ms(sample.rosterRezTime)
                         << ',' << ms(sample.riggedEstimateTime) << ',' << ms(sample.appearanceRefreshTime) << ',' << ms(sample.policyRezTime)
                         << ',' << ms(sample.bakeProjectionTime) << ',' << ms(sample.textureReadyTime) << ',' << sample.characterVisits
                         << ',' << sample.avatarDecisions << ',' << sample.rankedAvatars << ',' << sample.rosterRezQueries
                         << ',' << sample.budgetRankVisits << ',' << sample.riggedEstimates << ',' << sample.riggedEstimateObjects
                         << ',' << sample.riggedEstimateFaces << ',' << sample.policyAvatars << ',' << sample.appearanceRefreshes
                         << ',' << sample.appearanceReuses << ',' << sample.jellyAppearances << ',' << sample.appearanceObjects
                         << ',' << sample.appearanceFaces << ',' << sample.policyRezQueries << ',' << sample.bakeProjections
                         << ',' << sample.bakePriorityChecks << ',' << sample.textureReadyScans << ',' << sample.textureReadyObjects
                         << ',' << sample.textureReadyTEs << ',' << sample.near3DSelections << ',' << sample.suppressions
                         << ',' << sample.bakesScheduled << ',' << sample.avatarWakes << ',' << sample.urgentWakes
                         << ',' << sample.completeImpostorBillboards;
                }
                LL_INFOS("Firedodo") << "D3D12Step2aAvatars v=1 fields=viewerFrame,candidateCollectionMs,avatarDecisionMs,rosterMs,rankMs,budgetMs,"
                    "policyMs,schedulingMs,wakeMs,replayResetMs,rosterRezMs,riggedEstimateMs,"
                    "appearanceRefreshMs,policyRezMs,bakeProjectionMs,textureReadyMs,characterVisits,avatarDecisions,"
                    "rankedAvatars,rosterRezQueries,budgetRankVisits,riggedEstimates,riggedEstimateObjects,riggedEstimateFaces,"
                    "policyAvatars,appearanceRefreshes,appearanceReuses,jellyAppearances,appearanceObjects,appearanceFaces,"
                    "policyRezQueries,bakeProjections,bakePriorityChecks,textureReadyScans,textureReadyObjects,textureReadyTEs,"
                    "near3DSelections,suppressions,bakesScheduled,avatarWakes,urgentWakes,completeImpostorBillboards rows=" << rows.str() << LL_ENDL;
                sampleCount = 0;
            }
        }

        if (probeProfile)
        {
            static thread_local std::array<Step2aProbeSample, 16> samples{};
            static thread_local std::size_t sampleCount = 0;
            step2aProbeSample.viewerFrame = frameNum;
            step2aProbeSample.candidateCollectionMs = st.lastFramePerfStats.cpuStep2aCandidateCollectionMs;
            step2aProbeSample.mirrorActive = planarMirrorActive ? 1u : 0u;
            step2aProbeSample.winnerLocalId = sLastWinningMirrorLocalId;
            samples[sampleCount++] = step2aProbeSample;
            if (sampleCount == samples.size())
            {
                std::ostringstream rows;
                rows.imbue(std::locale::classic());
                rows << std::fixed << std::setprecision(6);
                for (const auto& sample : samples)
                {
                    rows << ' ' << sample.viewerFrame << ',' << sample.candidateCollectionMs
                         << ',' << sample.manualDiscoveryMs << ',' << sample.helperSpatialMs << ',' << sample.helperLinearMs
                         << ',' << sample.manualObjectCount << ',' << sample.manualSmallFull << ',' << sample.manualLargeFull
                         << ',' << sample.manualRolling << ',' << sample.manualIndexVisits << ',' << sample.manualUuidLookups
                         << ',' << sample.manualAccepted << ',' << sample.singlePrimBypasses << ',' << sample.helperPlaneQueries
                         << ',' << sample.helperSpatialRoots << ',' << sample.helperSpatialGroups
                         << ',' << sample.helperSpatialEntries << ',' << sample.helperSpatialObjects
                         << ',' << sample.helperLinearQueries << ',' << sample.helperLinearObjects
                         << ',' << sample.helperSpatialMatches << ',' << sample.helperLinearImprovements
                         << ',' << sample.helperMatchedPlanes << ',' << sample.mirrorActive << ',' << sample.winnerLocalId
                         << ',' << sample.manualRegistryWindows << ',' << sample.manualRegistryVisits;
                }
                LL_INFOS("Firedodo") << "D3D12Step2aProbes v=2 fields=viewerFrame,candidateCollectionMs,manualDiscoveryMs,helperSpatialMs,helperLinearMs,"
                    "manualObjectCount,manualSmallFull,manualLargeFull,manualRolling,manualIndexVisits,manualUuidLookups,"
                    "manualAccepted,singlePrimBypasses,helperPlaneQueries,helperSpatialRoots,helperSpatialGroups,"
                    "helperSpatialEntries,helperSpatialObjects,helperLinearQueries,helperLinearObjects,helperSpatialMatches,"
                    "helperLinearImprovements,helperMatchedPlanes,mirrorActive,winnerLocalId,manualRegistryWindows,manualRegistryVisits rows="
                    << rows.str() << LL_ENDL;
                sampleCount = 0;
            }
        }

        if (profileStep2aInputs)
        {
            struct Step2aInputSample
            {
                U32 viewerFrame;
                double legacyMapScanMs;
                double retainedGroupValidationMs;
                double retainedGroupEmitMs;
                std::size_t legacyMapEntries;
                std::size_t legacyMapRetainedEntries;
                U32 retainedGroupHits;
                U32 retainedDrawsEmitted;
            };
            static thread_local std::array<Step2aInputSample, 16> samples{};
            static thread_local std::size_t sampleCount = 0;
            const auto ms = [](ClubClock::duration duration) {
                return std::chrono::duration<double, std::milli>(duration).count();
            };
            samples[sampleCount++] = {
                frameNum,
                ms(tRetainedEmit - tLegacyMapScan),
                validateRetainedGroups ? ms(tLegacyMapScan - tRetainedValidation) : 0.0,
                emitRetainedGroups ? ms(tRetainedEmitEnd - tRetainedEmit) : 0.0,
                legacyMapEntries, legacyMapRetainedEntries,
                frameRetainedGroupHits, frameRetainedDrawsEmitted,
            };
            if (sampleCount == samples.size())
            {
                std::ostringstream rows;
                rows.imbue(std::locale::classic());
                rows << std::fixed << std::setprecision(6);
                for (const auto& sample : samples)
                {
                    rows << ' ' << sample.viewerFrame << ',' << sample.legacyMapScanMs
                         << ',' << sample.retainedGroupValidationMs << ',' << sample.retainedGroupEmitMs
                         << ',' << sample.legacyMapEntries << ',' << sample.legacyMapRetainedEntries
                         << ',' << sample.retainedGroupHits << ',' << sample.retainedDrawsEmitted;
                }
                LL_INFOS("Firedodo") << "D3D12Step2aInputs v=1 fields=viewerFrame,legacyMapScanMs,"
                    "retainedGroupValidationMs,retainedGroupEmitMs,legacyMapEntries,legacyMapRetainedEntries,"
                    "retainedGroupHits,retainedDrawsEmitted rows=" << rows.str() << LL_ENDL;
                sampleCount = 0;
            }

            // Read counters again to include any render-map access in later recorder stages.
            if (profileWorldOpaqueInput && readWorldOpaqueInputRoute())
            {
                struct WorldOpaqueInputSample
                {
                    U32 viewerFrame;
                    LLCullResult::WorldOpaqueInputRoute route;
                    std::size_t entries;
                    U64 orderedDigest;
                };
                static thread_local std::array<WorldOpaqueInputSample, 16> opaqueSamples{};
                static thread_local std::size_t opaqueSampleCount = 0;
                opaqueSamples[opaqueSampleCount++] = {frameNum, opaqueRoute, worldOpaqueInputEntries, worldOpaqueInputDigest};
                if (opaqueSampleCount == opaqueSamples.size())
                {
                    std::ostringstream rows;
                    rows.imbue(std::locale::classic());
                    for (const auto& sample : opaqueSamples)
                    {
                        rows << ' ' << sample.viewerFrame << ',' << sample.route.nativeWrites << ','
                             << sample.route.legacyWrites << ',' << sample.route.nativeReads << ','
                             << sample.route.legacyBegins << ',' << sample.route.legacyEnds << ','
                             << sample.entries << ',' << sample.orderedDigest;
                    }
                    LL_INFOS("Firedodo") << "D3D12WorldOpaqueInput v=1 fields=viewerFrame,nativeWrites,legacyWrites,"
                        "nativeReads,legacyBegins,legacyEnds,entries,orderedDigest rows=" << rows.str() << LL_ENDL;
                    opaqueSampleCount = 0;
                }
            }
        }
        if (profileStep2aSubPhases)
        {
            const auto subMs = [](ClubClock::time_point a, ClubClock::time_point b) noexcept -> double {
                if (a == ClubClock::time_point{} || b == ClubClock::time_point{} || b < a) return 0.0;
                return std::chrono::duration<double, std::milli>(b - a).count();
            };
            firedodo_step2a_cache::Step2aSubPhaseSample subSample{};
            subSample.viewerFrame = frameNum;
            subSample.step2aCandidateMs = st.lastFramePerfStats.cpuStep2aCandidateCollectionMs;
            subSample.probeMirrorMs = subMs(tStep2aStart, tSubAfterProbes);
            subSample.waterGlowMs = subMs(tSubAfterProbes, tSubAfterWaterGlow);
            subSample.avatarRosterMs = subMs(tSubBeforeRoster, tSubBeforeOwner);
            subSample.ownerHierarchyMs = subMs(tSubBeforeOwner, tSubAfterOwner);
            subSample.retainedValidateEmitMs =
                subMs(tSubRetValStart, tSubRetValEnd) + subMs(tSubRetEmitStart, tSubRetEmitEnd);
            subSample.staticPassScanMs =
                subMs(tSubStaticScanStart, tSubStaticScanEnd) + subMs(tSubRetEmitEnd, tStep2aCandidates);
            subSample.mirrorCacheHits = frameMirrorCacheHits;
            subSample.mirrorCacheMisses = frameMirrorCacheMisses;
            subSample.worldMutSkipped = frameWorldMutSkipped;
            subSample.retainedGoalKept = frameRetainedGoalKept;
            subSample.retainedTexMatRefreshes = frameRetainedTexMatRefreshes;
            subSample.retainedFastEpochHits = frameRetainedFastEpochHits;
            std::string subLine;
            if (firedodo_step2a_cache::threadStep2aSubPhaseLogger().pushAndFormatIfFull(subSample, subLine))
            {
                LL_INFOS("Firedodo") << subLine << LL_ENDL;
            }
        }
        for (U32 ti = 0u; ti < fas20LegacyAlphaFaceCount && fas20LegacyAlphaTraceLines < 256u; ++ti)
        {
            const auto& trace = fas20LegacyAlphaFaces[ti];
            U32 slot = 0u;
            const auto slotIt = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(trace.textureKey));
            if (slotIt != st.directPresentWorldTexKeyToSlotIdx.end() && slotIt->second < kDirectNativeWorldTexSlotCount &&
                st.directPresentWorldTexKey[slotIt->second] == trace.textureKey)
            {
                slot = firedodoWorldTexPoolIdxToSrvSlot(slotIt->second);
            }
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slot);
            const bool hasSlot = wi < kDirectNativeWorldTexSlotCount;
            U32 textureSceneDrawCount = 0u;
            const D3D12NativeMeshDrawItem* sampleDraw = nullptr;
            if (hasSlot)
            {
                for (const auto& draw : st.sceneDraws)
                {
                    if (draw.textureSlot == slot && (draw.materialFlags & 32u) == 0u)
                    {
                        ++textureSceneDrawCount;
                        if (!sampleDraw) sampleDraw = &draw;
                    }
                }
            }
            LL_INFOS("Firedodo") << "D3D12Fas20LegacyAlphaTrace frame=" << frameNum
                << " object=" << trace.objectId << " localId=" << trace.localId << " face=" << trace.face
                << " te=" << trace.te << " texture=" << trace.textureId << " materialAlphaMode=" << trace.materialAlphaMode
                << " materialNull=" << (trace.materialAlphaMode < 0) << " materialEmpty=" << trace.materialEmpty
                << " pool=" << trace.poolType << " infoPass=" << trace.infoPass
                << " vertices=" << trace.vertices << " indices=" << trace.indices << " primaryFormat=" << trace.primaryFormat
                << " hasVbo=" << trace.hasVbo << " vboCold=" << trace.vboCold << " vboSerial=" << trace.vboSerial
                << " vboEpoch=" << trace.vboEpoch << " geomDirty=" << trace.groupGeomDirty << " meshDirty=" << trace.groupMeshDirty
                << " currentDrawInfo=" << trace.currentDrawInfo << " cpuKeyEmitted=" << trace.cpuKeyEmitted
                << " rangeMarked=" << trace.rangeMarked << " slot=" << slot
                << " format=" << (hasSlot ? st.directPresentWorldTexFormat[wi] : 0u)
                << " sourceExtent=" << (hasSlot ? st.directPresentWorldTexSrcExtent[wi] : 0u)
                << " residentWidth=" << (hasSlot ? st.directPresentWorldTexWidth[wi] : 0u)
                << " residentHeight=" << (hasSlot ? st.directPresentWorldTexHeight[wi] : 0u)
                << " fullyTransparent=" << (hasSlot ? st.directPresentWorldTexIsFullyTransparentAtomic[wi].load(std::memory_order_acquire) : 0u)
                << " masked=" << (hasSlot ? st.directPresentWorldTexHasAlphaAtomic[wi].load(std::memory_order_acquire) : 0u)
                << " faceMinZ=" << trace.faceMinZ << " faceMaxZ=" << trace.faceMaxZ << " regionWaterZ=" << trace.regionWaterZ
                << " textureSceneDrawCount=" << textureSceneDrawCount
                << " sampleTextureDrawHasZBounds=" << (sampleDraw && sampleDraw->hasWorldZBounds)
                << " sampleTextureDrawMinZ=" << (sampleDraw ? sampleDraw->worldMinZ : 0.0f)
                << " sampleTextureDrawMaxZ=" << (sampleDraw ? sampleDraw->worldMaxZ : 0.0f)
                << " sampleTextureDrawWaterMask=" << (sampleDraw ? static_cast<U32>(sampleDraw->alphaWaterPassMask) : 0u)
                << " cpuEvidenceOnly=1 gpuVisibilityUnverified=1" << LL_ENDL;
            ++fas20LegacyAlphaTraceLines;
        }
        if (samplePbrFace)
        {
            if (pbrTrace)
            {
                if (tracedPbrDrawIndex && *tracedPbrDrawIndex < st.sceneDraws.size())
                {
                    const auto& draw = st.sceneDraws[*tracedPbrDrawIndex];
                    *pbrTrace << " resourceSnapshotDraw=" << *tracedPbrDrawIndex
                              << " roleUvIndex=" << draw.pbrRoleUvIndex << " resourceSnapshot=";
                    for (U32 slot : {draw.textureSlot, draw.normalTextureSlot, draw.ormTextureSlot, draw.emissiveTextureSlot})
                    {
                        *pbrTrace << '[' << slot;
                        const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slot);
                        if (wi < kDirectNativeWorldTexSlotCount &&
                            st.sceneTextureKeyPacket.matchesWorldSlotKey(slot, st.directPresentWorldTexKey[wi]))
                        {
                            const U32 submittedExtent = st.directPresentWorldTexSubmittedExtent[wi];
                            *pbrTrace << ":uploaded=" << (submittedExtent != 0u)
                                      << ":srv=" << st.directPresentWorldTexResourceInSrvState[wi]
                                      << ":sourceExtent=" << st.directPresentWorldTexSrcExtent[wi]
                                      << ":submittedExtent=" << submittedExtent;
                            if (auto* resource = st.directPresentWorldTexD3D12[wi])
                            {
                                const auto desc = resource->GetDesc();
                                *pbrTrace << ':' << desc.Width << 'x' << desc.Height
                                          << ":format=" << static_cast<U32>(desc.Format) << ":mips=" << desc.MipLevels;
                            }
                        }
                        *pbrTrace << ']';
                    }
                }
                LL_INFOS("Firedodo") << "D3D12PbrFaceTrace frame=" << frameNum << " packet=" << st.gbufferPassesRecorded
                    << pbrTrace->str() << " matchedBatches=" << tracedBatchCount
                    << " renderMapDraws=" << renderMapDrawsEmitted << " rawFallbackEnabled=" << needFallbackGeometryHarvest
                    << " drawFields=index,kind,flags,staticArena,baseSlot,normalSlot,ormSlot,emissiveSlot" << LL_ENDL;
            }
            else
            {
                LL_INFOS("Firedodo") << "D3D12PbrFaceTrace frame=" << frameNum << " waitingForSinglePbrFace=1" << LL_ENDL;
            }
        }
        if (observeFinalWorldGroups)
        {
            sFinalWorldGroupsRouteComplete = true;
        }
        if (snapshotGroupRoute)
        {
            snapshotGroupRoute->recorded = true;
        }
        return true;
    }
} // namespace firedodo_d3d12_scene

bool firedodoRecordNativeD3D12GBufferPass(U32 width, U32 height,
                                        const FiredodoCameraLateralProjection* camera_projection,
                                        const FiredodoFinalWorldGroups* final_world_groups,
                                        const FiredodoWorldLightInput* light_input,
                                        const FiredodoWorldEepLighting* eep_lighting) noexcept
{
    firedodo_d3d12_scene::SceneGBufferRecorder rec(
        width, height, camera_projection, final_world_groups, light_input, eep_lighting);
    return rec.record();
}


std::uint64_t firedodoQueryDirectNativeStaticArenaRecycleEpoch() noexcept
{
    return sRetainedSceneDiag.staticArenaSpanReusesTotal.load(std::memory_order_acquire) + 1u;
}



