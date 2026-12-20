// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor.h"
#include <array>
#include <cmath>
#include <cstring>
#include <cstdint>

namespace firedodo_native
{
enum class ImpostorSimpleAttachmentMainStatus { Inactive, Active, Rejected };
enum class ImpostorSimpleAttachmentMainRoute { Capture, Exclude, Reject };
enum class ImpostorSimpleAttachmentMainProgress { Rejected, Pending, Complete };

// Borrowed CPU observation cookies are scoped to one main render. They never
// become native resource IDs or authorize an atlas without its actual lease.
struct ImpostorSimpleAttachmentMainTicket
{
    Id mainFrame=0,sourceFrame=0;
    ImpostorIdentity identity;
    std::uintptr_t avatarCookie=0;
    std::array<std::uintptr_t,2> attachmentCookies{};
    std::array<std::size_t,2> rootFaces{};
    std::size_t expectedFaces=0;
    // The first viewer admission supports homogeneous diffuse source sets.
    // Bind the exact physical collector family through every exclusion event.
    bool alphaMask=false;
    // One physical indexed GL range may lower to several native source runs.
    // Exclusion always counts the original physical range, never those runs.
    bool indexedAttachment=false;
    std::size_t nativeAttachmentRuns=0;
    bool mixedFamilies=false;
    bool preserveDepth=false;
    std::array<bool,2> rootAlphaMask{};
    std::size_t sourceDraws=0;
    std::array<std::size_t,2> sourceRootDraws{};
    std::uint32_t sourceAlphaMaskDrawMask=0;
    std::array<float,8> sourceAlphaMaskCutoffs{};
    std::size_t rootCount() const { return attachmentCookies[0]?(attachmentCookies[1]?2u:1u):0u; }
    bool valid() const {
        const auto roots=rootCount();
        if(!mainFrame || mainFrame==invalidCompletion || !sourceFrame || sourceFrame>mainFrame ||
           !identity.valid() || !avatarCookie || !roots || !expectedFaces || expectedFaces>16 ||
           (attachmentCookies[1] && attachmentCookies[0]==attachmentCookies[1])) return false;
        std::size_t total=0;
        for(std::size_t root=0;root<attachmentCookies.size();++root) {
            if(root<roots) {
                if(!attachmentCookies[root] || !rootFaces[root] || rootFaces[root]>8) return false;
                total+=rootFaces[root];
            } else if(attachmentCookies[root] || rootFaces[root]) return false;
        }
        if(total!=expectedFaces) return false;
        if(indexedAttachment) {
            if(roots!=1 || rootFaces[0]<2 || mixedFamilies || nativeAttachmentRuns<2 || nativeAttachmentRuns>8) return false;
        } else if(nativeAttachmentRuns) return false;
        if(mixedFamilies) {
            if(alphaMask || roots!=2 || rootAlphaMask[0]==rootAlphaMask[1] || sourceDraws<2 || sourceDraws>8 ||
                !sourceRootDraws[0] || !sourceRootDraws[1] || sourceRootDraws[0]>rootFaces[0] ||
                sourceRootDraws[1]>rootFaces[1] || sourceRootDraws[0]+sourceRootDraws[1]!=sourceDraws) return false;
            const auto masks=sourceRootDraws[rootAlphaMask[0]?0:1];
            if(!masks || masks>=sourceDraws || sourceAlphaMaskDrawMask!=
                (((1u<<static_cast<unsigned>(sourceDraws))-1u)^((1u<<static_cast<unsigned>(sourceDraws-masks))-1u))) return false;
        }
        else if((preserveDepth && !indexedAttachment) || rootAlphaMask!=std::array<bool,2>{} || sourceDraws || sourceRootDraws!=std::array<std::size_t,2>{} ||
            sourceAlphaMaskDrawMask) return false;
        for(std::size_t at=0;at<sourceAlphaMaskCutoffs.size();++at) {
            const auto cutoff=sourceAlphaMaskCutoffs[at];
            if(!std::isfinite(cutoff) || cutoff<0.f || cutoff>1.f ||
                ((!mixedFamilies || !(sourceAlphaMaskDrawMask&(1u<<static_cast<unsigned>(at)))) &&
                    (cutoff!=0.f || std::signbit(cutoff)))) return false;
        }
        return true;
    }
};
inline bool sameImpostorSimpleAttachmentMainTicket(const ImpostorSimpleAttachmentMainTicket& a,
    const ImpostorSimpleAttachmentMainTicket& b)
{
    return a.valid() && b.valid() && a.mainFrame==b.mainFrame && a.sourceFrame==b.sourceFrame &&
        sameImpostorIdentity(a.identity,b.identity) && a.avatarCookie==b.avatarCookie &&
        a.attachmentCookies==b.attachmentCookies && a.rootFaces==b.rootFaces && a.expectedFaces==b.expectedFaces &&
        a.alphaMask==b.alphaMask && a.indexedAttachment==b.indexedAttachment && a.nativeAttachmentRuns==b.nativeAttachmentRuns &&
        a.mixedFamilies==b.mixedFamilies && a.preserveDepth==b.preserveDepth && a.rootAlphaMask==b.rootAlphaMask &&
        a.sourceDraws==b.sourceDraws && a.sourceRootDraws==b.sourceRootDraws &&
        a.sourceAlphaMaskDrawMask==b.sourceAlphaMaskDrawMask &&
        std::memcmp(a.sourceAlphaMaskCutoffs.data(),b.sourceAlphaMaskCutoffs.data(),sizeof(float)*a.sourceAlphaMaskCutoffs.size())==0;
}
struct ImpostorSimpleAttachmentMainRange
{
    std::uintptr_t drawCookie=0,bufferCookie=0,attachmentCookie=0;
    std::uint32_t first=0,last=0,offset=0,count=0;
    std::size_t faces=0;
    bool valid() const {
        return drawCookie && bufferCookie && first<=last && count && count%3==0 &&
            std::uint64_t(offset)+count<=(std::numeric_limits<std::uint32_t>::max)() && faces<=8 &&
            (faces?attachmentCookie!=0:attachmentCookie==0);
    }
};
inline bool sameImpostorSimpleAttachmentMainRange(const ImpostorSimpleAttachmentMainRange& a,
    const ImpostorSimpleAttachmentMainRange& b)
{
    return a.valid() && b.valid() && a.drawCookie==b.drawCookie && a.bufferCookie==b.bufferCookie &&
        a.attachmentCookie==b.attachmentCookie && a.first==b.first && a.last==b.last &&
        a.offset==b.offset && a.count==b.count && a.faces==b.faces;
}
struct ImpostorSimpleAttachmentMainStats
{
    std::size_t examined=0,excluded=0,unrelated=0,expected=0;
    std::size_t excludedFaces=0,expectedFaces=0,missing=0,unsupported=0;
    std::size_t expectedRoots=0,excludedRoots=0;
    std::array<std::size_t,2> expectedRootFaces{},excludedRootFaces{},excludedRootDraws{};
    std::array<std::size_t,2> familyBegins{},familyEnds{},familyCompletions{};
    std::array<bool,2> familyOpen{};
    std::array<std::size_t,2> familyExpectedDraws{},familyExcludedDraws{},familyExpectedFaces{},familyExcludedFaces{};
    bool complete=false;
};
inline bool validImpostorSimpleAttachmentMainCompletion(const ImpostorSimpleAttachmentMainTicket& ticket,
    const ImpostorSimpleAttachmentMainStats& stats)
{
    if(!ticket.valid() || !stats.complete || stats.expected<ticket.rootCount() || stats.expected>8 ||
       stats.expectedRoots!=ticket.rootCount() || stats.excludedRoots!=stats.expectedRoots ||
       stats.expectedRootFaces!=ticket.rootFaces) return false;
    if(ticket.indexedAttachment && (stats.expected!=1 || stats.excluded!=1 || stats.excludedRootDraws[0]!=1)) return false;
    if(ticket.mixedFamilies) {
        if(stats.expected!=ticket.sourceDraws || stats.excludedRootDraws!=ticket.sourceRootDraws ||
            stats.familyBegins!=std::array<std::size_t,2>{{1,1}} || stats.familyEnds!=stats.familyBegins ||
            stats.familyCompletions!=stats.familyBegins || stats.familyOpen!=std::array<bool,2>{}) return false;
        for(unsigned family=0;family<2;++family) {
            const auto root=ticket.rootAlphaMask[0]==bool(family)?0u:1u;
            if(stats.familyExpectedDraws[family]!=ticket.sourceRootDraws[root] ||
                stats.familyExcludedDraws[family]!=stats.familyExpectedDraws[family] ||
                stats.familyExpectedFaces[family]!=ticket.rootFaces[root] ||
                stats.familyExcludedFaces[family]!=stats.familyExpectedFaces[family]) return false;
        }
    }
    std::size_t rootDraws=0;
    for(std::size_t root=0;root<ticket.attachmentCookies.size();++root) {
        if(stats.excludedRootFaces[root]!=ticket.rootFaces[root] || stats.excludedRootDraws[root]>8 ||
           (root<ticket.rootCount()?!stats.excludedRootDraws[root]:stats.excludedRootDraws[root]!=0)) return false;
        rootDraws+=stats.excludedRootDraws[root];
    }
    return rootDraws==stats.excluded &&
        stats.excluded==stats.expected && !stats.missing && !stats.unsupported &&
        stats.expectedFaces==ticket.expectedFaces && stats.excludedFaces==stats.expectedFaces &&
        stats.unrelated<=(std::numeric_limits<std::size_t>::max)()-stats.excluded &&
        stats.examined==stats.excluded+stats.unrelated;
}

// Every observation follows an actual GL draw. Only exact, once-only owned
// intervals can be omitted from native capture; a shared/mutated range fails
// the whole diagnostic instead of removing somebody else's geometry.
class ImpostorSimpleAttachmentMainCapture
{
    ImpostorSimpleAttachmentMainTicket mTicket;
    std::array<ImpostorSimpleAttachmentMainRange,8> mRanges{};
    std::array<bool,8> mSeen{};
    ImpostorSimpleAttachmentMainStats mStats;
    bool mArmed=false,mFinished=false,mFailed=false;
    const char* mDiagnostic="";
    bool fail(const char* value) {
        mFailed=true; mStats.complete=false; ++mStats.unsupported; mDiagnostic=value; return false;
    }
    static std::size_t rootIndex(const ImpostorSimpleAttachmentMainTicket& ticket,std::uintptr_t cookie) {
        for(std::size_t root=0;root<ticket.rootCount();++root)
            if(cookie && ticket.attachmentCookies[root]==cookie) return root;
        return ticket.attachmentCookies.size();
    }
    static bool overlaps(const ImpostorSimpleAttachmentMainRange& a,const ImpostorSimpleAttachmentMainRange& b) {
        return a.bufferCookie==b.bufferCookie &&
            ((std::uint64_t(a.offset)<std::uint64_t(b.offset)+b.count &&
              std::uint64_t(b.offset)<std::uint64_t(a.offset)+a.count) ||
             (a.first<=b.last && b.first<=a.last));
    }
public:
    bool arm(const ImpostorSimpleAttachmentMainTicket& ticket,
        const ImpostorSimpleAttachmentMainRange* ranges,std::size_t count) {
        if(mArmed || mFinished || mFailed) return fail("simple-main-repeated-arm");
        if(!ticket.valid() || !ranges || !count || count>mRanges.size()) return fail("simple-main-invalid-arm");
        if(ticket.indexedAttachment && count!=1) return fail("indexed-main-requires-one-physical-range");
        std::array<std::size_t,2> rootFaces{},rootDraws{};
        for(std::size_t at=0;at<count;++at) {
            const auto root=rootIndex(ticket,ranges[at].attachmentCookie);
            if(!ranges[at].valid() || !ranges[at].faces || root==ticket.attachmentCookies.size() ||
               rootFaces[root]+ranges[at].faces>ticket.rootFaces[root])
                return fail("simple-main-invalid-owned-range");
            for(std::size_t prior=0;prior<at;++prior)
                if(ranges[at].drawCookie==ranges[prior].drawCookie || overlaps(ranges[at],ranges[prior]))
                    return fail("simple-main-owned-ranges-overlap");
            mRanges[at]=ranges[at]; rootFaces[root]+=ranges[at].faces; ++rootDraws[root];
        }
        for(std::size_t root=0;root<ticket.rootCount();++root)
            if(rootFaces[root]!=ticket.rootFaces[root] || !rootDraws[root]) return fail("simple-main-source-face-count-changed");
        if(ticket.mixedFamilies) {
            if(count!=ticket.sourceDraws || rootDraws!=ticket.sourceRootDraws) return fail("mixed-main-source-draw-count-changed");
            for(std::size_t root=0;root<ticket.rootCount();++root) {
                const auto family=ticket.rootAlphaMask[root]?1u:0u;
                mStats.familyExpectedDraws[family]+=rootDraws[root];
                mStats.familyExpectedFaces[family]+=rootFaces[root];
            }
        }
        mStats.expectedFaces=ticket.expectedFaces; mStats.expectedRoots=ticket.rootCount(); mStats.expectedRootFaces=rootFaces;
        mTicket=ticket; mStats.expected=count; mStats.missing=count; mArmed=true; return true;
    }
    bool matchesRanges(const ImpostorSimpleAttachmentMainTicket& ticket,
        const ImpostorSimpleAttachmentMainRange* ranges,std::size_t count) const {
        if(!mArmed || mFinished || mFailed || !ticket.mixedFamilies ||
            !sameImpostorSimpleAttachmentMainTicket(ticket,mTicket) || !ranges || count!=mStats.expected) return false;
        std::array<bool,8> matched{};
        for(std::size_t at=0;at<count;++at) {
            bool found=false;
            for(std::size_t expected=0;expected<count;++expected)
                if(!matched[expected] && sameImpostorSimpleAttachmentMainRange(ranges[at],mRanges[expected])) {
                    matched[expected]=true;found=true;break;
                }
            if(!found) return false;
        }
        return true;
    }
    bool beginFamily(const ImpostorSimpleAttachmentMainTicket& ticket,bool alphaMask) {
        const auto family=alphaMask?1u:0u;
        if(!mArmed || mFinished || mFailed || !ticket.mixedFamilies ||
            !sameImpostorSimpleAttachmentMainTicket(ticket,mTicket) ||
            mStats.familyOpen[0] || mStats.familyOpen[1] || mStats.familyBegins[family] ||
            (alphaMask ? mStats.familyCompletions[0]!=1 : mStats.familyCompletions[1]!=0))
            return fail("mixed-main-invalid-family-begin");
        ++mStats.familyBegins[family];mStats.familyOpen[family]=true;
        return true;
    }
    ImpostorSimpleAttachmentMainRoute observe(const ImpostorSimpleAttachmentMainTicket& ticket,
        const ImpostorSimpleAttachmentMainRange& range,bool glDrawExecuted=true) {
        ++mStats.examined;
        if(!mArmed || mFinished || mFailed || !sameImpostorSimpleAttachmentMainTicket(ticket,mTicket) ||
           !range.valid() || !glDrawExecuted) {
            fail("simple-main-invalid-physical-observation"); return ImpostorSimpleAttachmentMainRoute::Reject;
        }
        const unsigned family=mStats.familyOpen[1]?1u:0u;
        if(ticket.mixedFamilies && (mStats.familyOpen[0]==mStats.familyOpen[1])) {
            fail("mixed-main-observation-outside-family"); return ImpostorSimpleAttachmentMainRoute::Reject;
        }
        for(std::size_t at=0;at<mStats.expected;++at) {
            const auto& expected=mRanges[at];
            if(range.drawCookie==expected.drawCookie) {
                if(mSeen[at] || !sameImpostorSimpleAttachmentMainRange(range,expected)) {
                    fail("simple-main-owned-range-changed-or-repeated"); return ImpostorSimpleAttachmentMainRoute::Reject;
                }
                const auto root=rootIndex(mTicket,range.attachmentCookie);
                if(root==mTicket.attachmentCookies.size()) {
                    fail("simple-main-owned-root-changed"); return ImpostorSimpleAttachmentMainRoute::Reject;
                }
                if(ticket.mixedFamilies && mTicket.rootAlphaMask[root]!=bool(family)) {
                    fail("mixed-main-owned-range-in-wrong-family"); return ImpostorSimpleAttachmentMainRoute::Reject;
                }
                mSeen[at]=true; ++mStats.excluded; mStats.excludedFaces+=range.faces; --mStats.missing;
                if(!mStats.excludedRootDraws[root]) ++mStats.excludedRoots;
                ++mStats.excludedRootDraws[root]; mStats.excludedRootFaces[root]+=range.faces;
                if(ticket.mixedFamilies) {
                    ++mStats.familyExcludedDraws[family];mStats.familyExcludedFaces[family]+=range.faces;
                }
                return ImpostorSimpleAttachmentMainRoute::Exclude;
            }
            if(overlaps(range,expected)) {
                fail("simple-main-foreign-range-overlap"); return ImpostorSimpleAttachmentMainRoute::Reject;
            }
        }
        if(range.attachmentCookie) {
            fail("simple-main-unexpected-owned-root-range"); return ImpostorSimpleAttachmentMainRoute::Reject;
        }
        ++mStats.unrelated; return ImpostorSimpleAttachmentMainRoute::Capture;
    }
    bool finish(const ImpostorSimpleAttachmentMainTicket& ticket) {
        if(ticket.mixedFamilies || mTicket.mixedFamilies) return fail("mixed-main-explicit-family-closure-required");
        auto completed=mStats; completed.complete=true;
        if(!mArmed || mFinished || mFailed || !sameImpostorSimpleAttachmentMainTicket(ticket,mTicket) ||
           !validImpostorSimpleAttachmentMainCompletion(ticket,completed))
            return fail("simple-main-incomplete-census");
        mFinished=true; mStats.complete=true; return true;
    }
    ImpostorSimpleAttachmentMainProgress finishFamily(const ImpostorSimpleAttachmentMainTicket& ticket,bool alphaMask) {
        using Progress=ImpostorSimpleAttachmentMainProgress;
        const auto family=alphaMask?1u:0u;
        if(!mArmed || mFinished || mFailed || !ticket.mixedFamilies ||
            !sameImpostorSimpleAttachmentMainTicket(ticket,mTicket) || !mStats.familyOpen[family] ||
            mStats.familyBegins[family]!=1 || mStats.familyEnds[family] ||
            mStats.familyCompletions[family] ||
            mStats.familyExcludedDraws[family]!=mStats.familyExpectedDraws[family] ||
            mStats.familyExcludedFaces[family]!=mStats.familyExpectedFaces[family]) {
            fail("mixed-main-incomplete-family");return Progress::Rejected;
        }
        mStats.familyOpen[family]=false;++mStats.familyEnds[family];++mStats.familyCompletions[family];
        if(!alphaMask) return Progress::Pending;
        auto completed=mStats;completed.complete=true;
        if(!validImpostorSimpleAttachmentMainCompletion(ticket,completed)) {
            fail("mixed-main-incomplete-union");return Progress::Rejected;
        }
        mFinished=true;mStats.complete=true;return Progress::Complete;
    }
    const ImpostorSimpleAttachmentMainStats& stats() const { return mStats; }
    const char* diagnostic() const { return mDiagnostic; }
};
}
