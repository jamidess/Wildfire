// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_outfit_requests.cpp
 * @brief Sees to it that avatars near the camera do not stay without their outfits in a full club.
 */

#include "llviewerprecompiledheaders.h"

#include "wildfire_outfit_requests.h"
#include "wildfire_outfit_request_policy.h"

#include "firedodo_d3d12_avatar_body_diag_internal.h"
#include "fsassetblacklist.h"
#include "llagent.h"
#include "llagentcamera.h"
#include "llappviewer.h"
#include "llstartup.h"
#include "llviewercamera.h"
#include "llviewercontrol.h"
#include "llviewerjointattachment.h"
#include "llviewerobjectlist.h"
#include "llviewerregion.h"
#include "llvoavatar.h"

#include <sstream>

namespace
{
    using wildfire_outfit_requests::Avatar;
    using wildfire_outfit_requests::Visit;

    constexpr double kLookSec = 1.0;

    // What an avatar lacked at the last look.
    struct Outfit
    {
        LLUUID id;
        std::uint64_t list = 0u;
        std::uint32_t announced = 0u;
        std::uint32_t missing = 0u;
        double sinceSec = 0.0;
    };

    struct Region
    {
        Visit visit;
        std::unordered_map<std::uint64_t, Outfit> outfits;
    };
    std::unordered_map<U64, Region> sRegions; // by handle

    // Whether the piece has come to us, or is gone because somebody took it away.
    bool isAccountedFor(const LLVOAvatar& avatar, const LLViewerJointAttachment& point, const LLUUID& id)
    {
        if (gObjectList.findObject(id)) return true;
        for (const auto& piece : point.mAttachedObjects)
        {
            if (piece.notNull() && piece->getAttachmentItemID() == id) return true;
        }
        return firedodo_d3d12_avatar_body_diag::wasAttachmentKilled(avatar, id) ||
            FSAssetBlacklist::instance().isBlacklisted(id, LLAssetType::AT_OBJECT);
    }

    Avatar lookAt(const LLVOAvatar& avatar, Region& region, double nowSec)
    {
        const LLViewerCamera& camera = *LLViewerCamera::getInstance();
        const LLVector3 from = avatar.getRenderPosition() - gAgentCamera.getCameraPositionAgent();
        const LLVector3& forward = camera.getAtAxis();

        Avatar seen;
        seen.key = avatar.getID().getDigest64();
        seen.meters = from.length();
        seen.inPicture = wildfire_outfit_requests::inPicture(from.mV[VX], from.mV[VY], from.mV[VZ],
            {forward.mV[VX], forward.mV[VY], forward.mV[VZ]}, camera.getView(), camera.getAspect());

        std::uint64_t list = 0u;
        if (avatar.getOverallAppearance() == LLVOAvatar::AOA_NORMAL) // nobody sees what the others wear
        {
            for (const auto& [id, pointId] : avatar.mSimAttachments)
            {
                const auto point = avatar.mAttachmentPoints.find(pointId);
                if (point == avatar.mAttachmentPoints.end() || !point->second || point->second->getIsHUDAttachment()) continue;
                ++seen.announced;
                list += id.getDigest64();
                if (!isAccountedFor(avatar, *point->second, id)) ++seen.missing;
            }
        }

        Outfit& outfit = region.outfits[seen.key];
        if (outfit.id.isNull() || outfit.list != list || seen.missing < outfit.missing) outfit.sinceSec = nowSec;
        outfit.id = avatar.getID();
        outfit.list = list;
        outfit.announced = seen.announced;
        outfit.missing = seen.missing;
        seen.waitedSec = nowSec - outfit.sinceSec;
        return seen;
    }

    void logRequest(const LLViewerRegion& region, const Region& state, const std::vector<Avatar>& avatars)
    {
        const auto& asked = state.visit.lastAsked();
        std::ostringstream who;
        for (std::size_t i = 0u; i < asked.size() && i < 8u; ++i)
        {
            const Outfit& outfit = state.outfits.at(asked[i].key);
            who << ' ' << outfit.id << " lacks " << asked[i].missing << " of " << outfit.announced << " at "
                << llformat("%.1f", asked[i].meters) << " m (place " << asked[i].place << ")";
        }
        LL_INFOS("Firedodo") << "[WildfireOutfits] request " << state.visit.requests() << " to \"" << region.getName()
            << "\": please go through the avatars again, for " << asked.size() << " near the camera; "
            << std::count_if(avatars.begin(), avatars.end(), [](const Avatar& a) { return a.missing > 0u; }) << " of "
            << avatars.size() << " lack something in all." << who.str() << LL_ENDL;
    }

    void logResult(const Region& state)
    {
        const auto& asked = state.visit.lastAsked();
        std::ostringstream who;
        double lastSec = 0.0;
        for (const auto& a : asked)
        {
            lastSec = std::max(lastSec, a.servedSec);
            if (a.servedSec >= 0.0) continue;
            const Outfit& outfit = state.outfits.at(a.key);
            who << ' ' << outfit.id;
            if (a.gone) who << " left";
            else who << " still lacks " << outfit.missing << " of " << outfit.announced;
        }
        LL_INFOS("Firedodo") << "[WildfireOutfits] request " << state.visit.requests() << ": " << state.visit.served()
            << " of " << asked.size() << " got their outfits, the last after " << llformat("%.0f", lastSec) << " s."
            << who.str() << LL_ENDL;
    }
}

void wildfire_outfit_requests::update()
{
    static LLCachedControl<bool> enabled(gSavedSettings, "WildfireAskForMissingOutfits", true);
    if (!enabled || gDisconnected || LLStartUp::getStartupState() < STATE_STARTED ||
        gAgent.getTeleportState() != LLAgent::TELEPORT_NONE || // the next simulator begins from the start by itself
        gAgent.getInterestListMode() != IL_MODE_DEFAULT)       // a request would end area search and 360 pictures
    {
        sRegions.clear();
        return;
    }
    static double sLookedSec = 0.0;
    const double nowSec = LLFrameTimer::getElapsedSeconds();
    if (nowSec - sLookedSec < kLookSec) return;
    sLookedSec = nowSec;

    std::unordered_map<LLViewerRegion*, std::vector<Avatar>> avatars;
    for (LLCharacter* character : LLCharacter::sInstances)
    {
        const auto* avatar = static_cast<const LLVOAvatar*>(character);
        if (avatar->isDead() || avatar->isSelf() || avatar->isControlAvatar() || avatar->isUIAvatar()) continue;
        LLViewerRegion* region = avatar->getRegion();
        if (!region || !region->isAlive() || !region->capabilitiesReceived() || !region->isCapabilityAvailable("InterestList")) continue;
        avatars[region].push_back(lookAt(*avatar, sRegions[region->getHandle()], nowSec));
    }
    // A region that is gone, or empty, begins from the start when it comes back.
    std::erase_if(sRegions, [&](const auto& known) {
        return std::none_of(avatars.begin(), avatars.end(), [&](const auto& here) { return here.first->getHandle() == known.first; });
    });
    for (auto& [region, list] : avatars)
    {
        Region& state = sRegions.at(region->getHandle());
        switch (state.visit.look(nowSec, list))
        {
        case Answer::AskNow:
            region->resetInterestList();
            logRequest(*region, state, list);
            break;
        case Answer::LastDone:
            logResult(state);
            break;
        case Answer::Nothing:
            break;
        }
    }
}
