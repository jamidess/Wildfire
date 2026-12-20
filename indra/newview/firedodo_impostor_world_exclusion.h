// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_impostor_world_observation.h"

namespace firedodo_native
{
enum class ImpostorWorldExclusionResult { Pending, Pass, Fail, Unavailable };
enum class ImpostorWorldExclusionCollector { Body, Alpha, Simple, AlphaMask };
enum class ImpostorWorldExclusionRoute { Rigid, Body, Alpha };
enum class ImpostorWorldExclusionFamily { Rigid, Body, Cloth, Alpha };

inline const char* impostorWorldExclusionResultName(ImpostorWorldExclusionResult value) noexcept
{
    switch(value) {
    case ImpostorWorldExclusionResult::Pending:return "pending";
    case ImpostorWorldExclusionResult::Pass:return "pass";
    case ImpostorWorldExclusionResult::Fail:return "fail";
    case ImpostorWorldExclusionResult::Unavailable:return "unavailable";
    }
    return "unavailable";
}

// Diagnostic evidence for one naturally classified other-avatar impostor with
// one supported root (v1/v2), two homogeneous mask mesh roots (v3), or the
// separately keyed explicit OTHER one-SIMPLE-prim (actual mode1 or mode3) and
// one-MASK-prim (actual mode1 or mode3) depth profiles, or the independent
// SIMPLE actualmode1 or actualmode3 planar profiles, or independent MASK mode1 or mode3 planar. Source camera metadata does not select
// the consumer mode; the explicit key does. It
// owns no renderer state and cannot authorize a draw, source admission, target
// exclusion, image mask, tolerance, or final-image parity acceptance.
struct ImpostorWorldExclusionSnapshot
{
    ImpostorWorldObservationKey source;
    std::uint64_t mainFrame=0;
    std::array<std::uintptr_t,2> rootCookies{},bridgeCookies{};
    std::array<std::uint64_t,3> collectorBegins{},collectorEnds{},collectorCompletions{};
    std::array<bool,3> collectorOpen{};
    std::array<std::uint64_t,3> targetRouteVisits{};
    std::array<std::uint64_t,4> targetAvatarCandidates{},foreignAvatarCandidates{};
    std::array<std::uint64_t,2> rootCullVisits{};
    std::uint64_t foreignRouteVisits=0,foreignAttachmentCullVisits=0;
    std::uint64_t targetSimpleCandidates=0,foreignSimpleCandidates=0;
    std::uint64_t maskCollectorBegins=0,maskCollectorEnds=0,maskCollectorCompletions=0;
    std::uint64_t targetMaskCandidates=0,foreignMaskCandidates=0;
    bool maskCollectorOpen=false;
    std::size_t targetBillboards=0,targetDepthBillboards=0;
    unsigned targetRouteMask=0,rootCullMask=0;
    bool armAttempted=false,armed=false,mainSealed=false,finalObserved=false;
    bool sourceRetired=false,consumerRetired=false,mainAttachmentsUnchanged=false;
    bool finalComplete=false,finalRetired=false,finalAttachmentsUnchanged=false,hybrid=false;
    bool fullSceneParityAccepted=false;
    ImpostorWorldExclusionResult result=ImpostorWorldExclusionResult::Pending;
    std::array<char,128> diagnostic{};
};

// The separately typed SIMPLE depth mode3 profile may bind two per-face
// prim roots; every root retains independent positive cull evidence.
class ImpostorWorldExclusionLedger
{
public:
    const ImpostorWorldExclusionSnapshot& snapshot() const noexcept { return m; }

    bool arm(const ImpostorWorldObservationKey& source,std::uint64_t mainFrame,
        const std::array<std::uintptr_t,2>& roots,
        const std::array<std::uintptr_t,2>& bridges) noexcept
    {
        if(m.armAttempted) return fail("world-exclusion-duplicate-arm");
        m.armAttempted=true; m.source=source; m.mainFrame=mainFrame;
        m.rootCookies=roots; m.bridgeCookies=bridges;
        if(!source.valid() || !validFrame(mainFrame) || mainFrame<=source.sourceFrame)
            return unavailable("world-exclusion-invalid-source-or-main-frame");
        for(std::size_t at=0;at<roots.size();++at) {
            if(at<source.metadata.rootCount) {
                if(!validCookie(roots[at]) || !validCookie(bridges[at]))
                    return unavailable("world-exclusion-missing-root-or-bridge-lifetime");
                for(std::size_t prior=0;prior<at;++prior)
                    if(roots[prior]==roots[at] || bridges[prior]==bridges[at])
                        return unavailable("world-exclusion-duplicate-root-or-bridge-lifetime");
            }
            else if(roots[at] || bridges[at])
                return unavailable("world-exclusion-unowned-trailing-root-or-bridge");
        }
        m.armed=true;
        return true;
    }

    bool observeCollector(std::uint64_t frame,ImpostorWorldExclusionCollector domain,
        bool begin,bool successful=true) noexcept
    {
        if(!event(frame)) return false;
        if(domain==ImpostorWorldExclusionCollector::AlphaMask) {
            if(!m.source.attachmentAlphaMask && !m.source.mixedWorldAttachments) return fail("world-exclusion-mask-collector-outside-v2-family");
            if(begin) {
                if(m.maskCollectorOpen) return fail("world-exclusion-duplicate-mask-collector-begin");
                if(m.maskCollectorBegins) return fail("world-exclusion-mask-collector-phase-bound-exceeded");
                if(!successful) return unavailable("world-exclusion-unsuccessful-mask-collector-begin");
                if(!bump(m.maskCollectorBegins)) return false;
                m.maskCollectorOpen=true;
                return true;
            }
            if(!m.maskCollectorOpen) return fail("world-exclusion-mask-collector-end-without-begin");
            m.maskCollectorOpen=false;
            if(!bump(m.maskCollectorEnds)) return false;
            if(!successful) return unavailable("world-exclusion-incomplete-mask-collector");
            return bump(m.maskCollectorCompletions);
        }
        const auto at=static_cast<unsigned>(domain);
        if(at>=m.collectorOpen.size()) return fail("world-exclusion-unknown-collector");
        if(begin) {
            if(m.collectorOpen[at]) return fail("world-exclusion-duplicate-collector-begin");
            const std::uint64_t bound=domain==ImpostorWorldExclusionCollector::Alpha?2:1;
            if(m.collectorBegins[at]>=bound) return fail("world-exclusion-collector-phase-bound-exceeded");
            if(!successful) return unavailable("world-exclusion-unsuccessful-collector-begin");
            if(!bump(m.collectorBegins[at])) return false;
            m.collectorOpen[at]=true; m.phaseRoutes[at]=0;
            return true;
        }
        if(!m.collectorOpen[at]) return fail("world-exclusion-collector-end-without-begin");
        m.collectorOpen[at]=false;
        if(!bump(m.collectorEnds[at])) return false;
        if(!successful) return unavailable("world-exclusion-incomplete-collector");
        return bump(m.collectorCompletions[at]);
    }

    bool noteBodyRoute(std::uint64_t frame,std::uintptr_t avatarCookie,
        ImpostorWorldExclusionRoute route,bool naturalImpostor) noexcept
    {
        if(!event(frame)) return false;
        const auto at=static_cast<unsigned>(route);
        if(at>=m.targetRouteVisits.size()) return fail("world-exclusion-unknown-avatar-route");
        const unsigned domain=route==ImpostorWorldExclusionRoute::Alpha?1:0;
        if(!m.collectorOpen[domain]) return fail("world-exclusion-avatar-route-outside-collector");
        if(avatarCookie!=m.source.avatarCookie) return bump(m.foreignRouteVisits);
        if(!naturalImpostor) return fail("world-exclusion-target-not-naturally-suppressed");
        const unsigned bit=1u<<at;
        if(m.phaseRoutes[domain]&bit) return fail("world-exclusion-duplicate-target-route-in-phase");
        m.phaseRoutes[domain]|=bit; m.targetRouteMask|=bit;
        return bump(m.targetRouteVisits[at]);
    }

    bool noteNativeAvatarCandidate(std::uint64_t frame,std::uintptr_t avatarCookie,
        ImpostorWorldExclusionFamily family) noexcept
    {
        if(!event(frame)) return false;
        const auto at=static_cast<unsigned>(family);
        if(at>=m.targetAvatarCandidates.size()) return fail("world-exclusion-unknown-avatar-family");
        const unsigned domain=family==ImpostorWorldExclusionFamily::Alpha?1:0;
        if(!m.collectorOpen[domain]) return fail("world-exclusion-avatar-candidate-outside-collector");
        if(avatarCookie!=m.source.avatarCookie) return bump(m.foreignAvatarCandidates[at]);
        if(!bump(m.targetAvatarCandidates[at])) return false;
        return fail("world-exclusion-target-native-avatar-candidate");
    }

    bool noteAttachmentCull(std::uint64_t frame,std::uintptr_t avatarCookie,
        std::uintptr_t rootCookie,std::uintptr_t bridgeCookie,bool naturalSuppressed) noexcept
    {
        if(!event(frame)) return false;
        if(avatarCookie!=m.source.avatarCookie) return bump(m.foreignAttachmentCullVisits);
        std::size_t at=0;
        for(;at<m.source.metadata.rootCount;++at) if(rootCookie==m.rootCookies[at]) break;
        if(at==m.source.metadata.rootCount) return fail("world-exclusion-target-root-lifetime-mismatch");
        if(bridgeCookie!=m.bridgeCookies[at]) return fail("world-exclusion-target-bridge-lifetime-mismatch");
        if(!naturalSuppressed) return fail("world-exclusion-target-attachment-not-suppressed");
        // Existing stock hooks and repeated traversal may observe the same
        // suppressed bridge. Repeated exact ownership is not a geometry leak.
        if(m.rootCullVisits[at]>=64) return fail("world-exclusion-attachment-cull-bound-exceeded");
        m.rootCullMask|=1u<<static_cast<unsigned>(at);
        return bump(m.rootCullVisits[at]);
    }

    bool noteSimpleCandidate(std::uint64_t frame,bool targetOrOverlapping) noexcept
    {
        if(!event(frame)) return false;
        if(!m.collectorOpen[2]) return fail("world-exclusion-simple-candidate-outside-collector");
        if(!targetOrOverlapping) return bump(m.foreignSimpleCandidates);
        if(!bump(m.targetSimpleCandidates)) return false;
        return fail("world-exclusion-target-or-overlapping-simple-candidate");
    }

    bool noteMaskCandidate(std::uint64_t frame,bool targetOrOverlapping) noexcept
    {
        if(!event(frame)) return false;
        if((!m.source.attachmentAlphaMask && !m.source.mixedWorldAttachments) || !m.maskCollectorOpen)
            return fail("world-exclusion-mask-candidate-outside-collector");
        if(!targetOrOverlapping) return bump(m.foreignMaskCandidates);
        if(!bump(m.targetMaskCandidates)) return false;
        return fail("world-exclusion-target-or-overlapping-mask-candidate");
    }

    // The material consumer runs before Body/Alpha collection. Sealing this
    // witness does not stop later collection and is never sufficient for PASS.
    bool sealMain(std::uint64_t frame,const ImpostorWorldObservationKey& source,
        std::size_t billboards,std::size_t depthBillboards,bool sourceRetired,
        bool consumerRetired,bool attachmentsUnchanged) noexcept
    {
        if(!event(frame)) return false;
        if(m.mainSealed) return fail("world-exclusion-duplicate-main-seal");
        m.mainSealed=true;
        if(!sameImpostorWorldObservationKey(m.source,source))
            return fail("world-exclusion-main-source-key-mismatch");
        m.targetBillboards=billboards; m.targetDepthBillboards=depthBillboards;
        m.sourceRetired=sourceRetired; m.consumerRetired=consumerRetired;
        m.mainAttachmentsUnchanged=attachmentsUnchanged;
        if(billboards>1 || depthBillboards>1)
            return fail("world-exclusion-duplicate-target-billboard");
        if(!m.source.preserveDepth && depthBillboards)
            return fail("world-exclusion-planar-depth-billboard-observed");
        if(!billboards || (m.source.preserveDepth && !depthBillboards)) {
            if(!m.source.preserveDepth) return unavailable("world-exclusion-target-planar-billboard-unobserved");
            return unavailable("world-exclusion-target-depth-billboard-unobserved");
        }
        if(!sourceRetired || !consumerRetired)
            return unavailable("world-exclusion-main-resource-not-retired");
        if(!attachmentsUnchanged) return fail("world-exclusion-main-attachment-census-changed");
        return true;
    }

    bool finishFinal(std::uint64_t frame,const ImpostorWorldObservationKey& source,
        bool finalComplete,bool finalRetired,bool attachmentsUnchanged,bool hybrid=false) noexcept
    {
        if(!event(frame)) return false;
        m.finalObserved=true;
        m.finalComplete=finalComplete; m.finalRetired=finalRetired;
        m.finalAttachmentsUnchanged=attachmentsUnchanged; m.hybrid=hybrid;
        if(!sameImpostorWorldObservationKey(m.source,source))
            return fail("world-exclusion-final-source-key-mismatch");
        if(hybrid) return fail("world-exclusion-hybrid-final-not-admitted");
        if(!attachmentsUnchanged) return fail("world-exclusion-final-attachment-census-changed");
        if(!m.mainSealed) return unavailable("world-exclusion-main-consumer-unobserved");
        if(!finalComplete || !finalRetired) return unavailable("world-exclusion-final-not-complete-and-retired");
        for(std::size_t at=0;at<m.collectorOpen.size();++at) {
            if(m.collectorOpen[at]) return unavailable("world-exclusion-unclosed-collector");
            const auto phases=m.collectorCompletions[at];
            const bool bounded=at==1?(phases>=1 && phases<=2):phases==1;
            if(!bounded || m.collectorBegins[at]!=phases || m.collectorEnds[at]!=phases)
                return unavailable("world-exclusion-collector-proof-incomplete");
        }
        if((m.source.attachmentAlphaMask || m.source.mixedWorldAttachments) && (m.maskCollectorOpen || m.maskCollectorBegins!=1 ||
            m.maskCollectorEnds!=1 || m.maskCollectorCompletions!=1))
            return unavailable("world-exclusion-mask-collector-proof-incomplete");
        if(m.targetRouteMask!=7 || m.targetRouteVisits[0]!=1 || m.targetRouteVisits[1]!=1 ||
            m.targetRouteVisits[2]!=m.collectorCompletions[1])
            return unavailable("world-exclusion-natural-body-route-proof-incomplete");
        const unsigned roots=(1u<<static_cast<unsigned>(m.source.metadata.rootCount))-1u;
        if(m.rootCullMask!=roots) return unavailable("world-exclusion-natural-root-cull-unobserved");
        // Earlier missing proofs cannot be repaired into a late false PASS.
        if(m.result!=ImpostorWorldExclusionResult::Pending) return false;
        m.result=ImpostorWorldExclusionResult::Pass;
        return true;
    }

private:
    struct State : ImpostorWorldExclusionSnapshot { std::array<unsigned,3> phaseRoutes{}; } m;
    static bool validCookie(std::uintptr_t value) noexcept
    {
        return value && value!=(std::numeric_limits<std::uintptr_t>::max)();
    }
    static bool validFrame(std::uint64_t value) noexcept
    {
        return value && value!=(std::numeric_limits<std::uint64_t>::max)();
    }
    bool fail(const char* reason) noexcept
    {
        if(m.result!=ImpostorWorldExclusionResult::Fail) {
            if(!m.diagnostic[0]) copyNativeRegressionDiagnostic(m.diagnostic,reason);
            m.result=ImpostorWorldExclusionResult::Fail;
        }
        return false;
    }
    bool unavailable(const char* reason) noexcept
    {
        if(m.result==ImpostorWorldExclusionResult::Pending) {
            if(!m.diagnostic[0]) copyNativeRegressionDiagnostic(m.diagnostic,reason);
            m.result=ImpostorWorldExclusionResult::Unavailable;
        }
        return false;
    }
    bool bump(std::uint64_t& value) noexcept
    {
        if(value==(std::numeric_limits<std::uint64_t>::max)())
            return fail("world-exclusion-counter-overflow");
        ++value;
        return true;
    }
    bool event(std::uint64_t frame) noexcept
    {
        if(m.result==ImpostorWorldExclusionResult::Fail) return false;
        if(!m.armed) return unavailable("world-exclusion-event-without-valid-arm");
        if(m.finalObserved) return fail("world-exclusion-event-after-final");
        if(!validFrame(frame) || frame!=m.mainFrame) return fail("world-exclusion-event-frame-mismatch");
        return true;
    }
};
}
