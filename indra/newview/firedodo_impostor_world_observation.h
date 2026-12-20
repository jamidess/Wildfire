// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_regression.h"
#include "firedodo_native_regression_compare.h"
#include <cstring>

namespace firedodo_native
{
enum class ImpostorWorldObservationParity { Unavailable, Pass, Fail };

// Reporting only. A legacy export match never substitutes for an unavailable
// actual shader reference, and a failed report write cannot announce PASS.
inline ImpostorWorldObservationParity impostorWorldObservationParity(
    bool measured,const NativeRegressionSourceComparison& comparison) noexcept
{
    if(!measured || !comparison.valid) return ImpostorWorldObservationParity::Unavailable;
    return comparison.passed?ImpostorWorldObservationParity::Pass:ImpostorWorldObservationParity::Fail;
}
inline const char* impostorWorldObservationParityName(ImpostorWorldObservationParity parity) noexcept
{
    return parity==ImpostorWorldObservationParity::Pass?"pass":
        parity==ImpostorWorldObservationParity::Fail?"fail":"not-measured";
}
inline std::string impostorWorldObservationNotice(bool reportSaved,
    ImpostorWorldObservationParity shader,ImpostorWorldObservationParity legacy)
{
    if(!reportSaved) return "Firedodo other-avatar source UNAVAILABLE: report write failed.";
    std::string message="Firedodo other-avatar source ";
    message+=shader==ImpostorWorldObservationParity::Pass?"PASS":
        shader==ImpostorWorldObservationParity::Fail?"FAIL":"UNAVAILABLE";
    message+=" (actual GL shader depth). Legacy depth export diagnostic: ";
    message+=legacy==ImpostorWorldObservationParity::Pass?"matches":
        legacy==ImpostorWorldObservationParity::Fail?"differs":"not measured";
    return message+=". Full-scene parity not measured.";
}

// Diagnostic binding for already admitted, plain diffuse static mesh roots on a
// natural world impostor. The caller's existing attachment policy establishes
// material/static eligibility; this integer census cannot infer it from pixels.
// This key supplies no image, render input, final-scene or exclusion proof.
struct ImpostorWorldObservationKey
{
    NativeRegressionIdentity identity;
    std::uint64_t sourceFrame=0;
    std::uintptr_t avatarCookie=0;
    NativeRegressionMetadata metadata;
    std::uint32_t width=0,height=0;
    bool preserveDepth=false;
    // Independent explicit OTHER profile. Legacy mesh keys keep both neutral;
    // a raster/census observation never supplies viewer admission permission.
    bool explicitOtherPerFacePrimDepth=false;
    bool explicitOtherPerFacePrimMaskDepth=false;
    bool explicitOtherPerFacePrimPlanar=false;
    bool explicitOtherPerFacePrimMaskPlanar=false;
    std::uint32_t sourceRasterMode=0;
    // A separate admission profile keeps old depth keys from migrating into
    // planar acceptance merely by clearing preserveDepth.
    bool planarWorldMask=false;
    bool mixedWorldAttachments=false;
    std::array<bool,2> mixedRootAlphaMask{};
    // Explicit source admission, never reconstructed from output coverage or
    // a nonzero cutoff. Zero fields preserve the original opaque v1 contract.
    bool attachmentAlphaMask=false;
    std::uint32_t alphaMaskAttachmentDrawMask=0;
    std::size_t alphaMaskAttachmentDraws=0;
    std::array<float,8> alphaMaskAttachmentCutoffs{};
    // Additive physical-one indexed profile. Native texture runs never stand
    // in for physical collector callbacks or attachment exclusion witnesses.
    bool indexedAttachment=false;
    // Clearing preserveDepth alone never migrates an indexed depth key. This
    // independent profile admits planar SIMPLE as well as ordinary MASK.
    bool planarWorldIndexed=false;
    std::size_t nativeAttachmentRuns=0;
    std::uint32_t nativeAlphaMaskRunMask=0;
    std::array<float,8> nativeAlphaMaskRunCutoffs{};

    bool validOtherPerFacePrimDepth() const noexcept {
        if(!explicitOtherPerFacePrimDepth && !explicitOtherPerFacePrimMaskDepth && !explicitOtherPerFacePrimPlanar && !explicitOtherPerFacePrimMaskPlanar)
            return sourceRasterMode==0;
        if(static_cast<unsigned>(explicitOtherPerFacePrimDepth)+static_cast<unsigned>(explicitOtherPerFacePrimMaskDepth)+
           static_cast<unsigned>(explicitOtherPerFacePrimPlanar)+static_cast<unsigned>(explicitOtherPerFacePrimMaskPlanar)!=1u) return false;
        const auto& geometry=metadata.geometry;
        const bool twoSimpleDepth=explicitOtherPerFacePrimDepth && preserveDepth && sourceRasterMode==3 && metadata.rootCount==2;
        // Consumer intent is explicit. Source/lease camera metadata does not
        // select it; SIMPLE planar keeps actualmode1 Quad extents distinct from mode3.
        return (sourceRasterMode==1 || sourceRasterMode==3) &&
            (!explicitOtherPerFacePrimPlanar || sourceRasterMode!=1 || !(height&1u)) && preserveDepth!=(explicitOtherPerFacePrimPlanar || explicitOtherPerFacePrimMaskPlanar) && !planarWorldMask && !mixedWorldAttachments &&
            mixedRootAlphaMask==std::array<bool,2>{} && attachmentAlphaMask==(explicitOtherPerFacePrimMaskDepth || explicitOtherPerFacePrimMaskPlanar) &&
            !indexedAttachment && !planarWorldIndexed && (metadata.rootCount==1 || twoSimpleDepth) && metadata.meshRoots==0 &&
            metadata.rootFaces[0]>=2 && metadata.rootFaces[0]<=8 &&
            (twoSimpleDepth?(metadata.rootFaces[1]>=2 && metadata.rootFaces[1]<=8):metadata.rootFaces[1]==0) &&
            geometry.draws>=(twoSimpleDepth?4u:2u) && geometry.draws<=8u &&
            geometry.draws<=metadata.rootFaces[0]+(twoSimpleDepth?metadata.rootFaces[1]:0u) &&
            !geometry.meshDraws && !geometry.meshVertices && !geometry.meshIndices;
    }

    bool validIndexedAttachment() const noexcept {
        if(!indexedAttachment) {
            const std::array<float,8> zero{};
            return !planarWorldIndexed && !nativeAttachmentRuns && !nativeAlphaMaskRunMask &&
                std::memcmp(nativeAlphaMaskRunCutoffs.data(),zero.data(),sizeof(float)*zero.size())==0;
        }
        if(preserveDepth==planarWorldIndexed || planarWorldMask || mixedWorldAttachments ||
            mixedRootAlphaMask!=std::array<bool,2>{} || metadata.rootCount!=1 || metadata.meshRoots!=1 ||
            metadata.rootFaces[0]<2 || nativeAttachmentRuns>metadata.rootFaces[0] ||
            metadata.geometry.draws!=1 || metadata.geometry.meshDraws!=1 ||
            metadata.geometry.meshVertices!=metadata.geometry.vertices ||
            metadata.geometry.meshIndices!=metadata.geometry.indices ||
            nativeAttachmentRuns<2 || nativeAttachmentRuns>nativeAlphaMaskRunCutoffs.size() ||
            nativeAlphaMaskRunMask!=(attachmentAlphaMask?((1u<<static_cast<unsigned>(nativeAttachmentRuns))-1u):0u)) return false;
        for(std::size_t at=0;at<nativeAlphaMaskRunCutoffs.size();++at) {
            const auto value=nativeAlphaMaskRunCutoffs[at];
            if(!std::isfinite(value) || value<0.f || value>1.f) return false;
            if(attachmentAlphaMask && at<nativeAttachmentRuns) {
                if(std::memcmp(&value,&alphaMaskAttachmentCutoffs[0],sizeof(value))!=0) return false;
            }
            else if(value!=0.f || std::signbit(value)) return false;
        }
        return true;
    }

    bool validAttachmentFamily() const noexcept {
        if(!validIndexedAttachment()) return false;
        if(metadata.geometry.draws>alphaMaskAttachmentCutoffs.size()) return false;
        if(mixedWorldAttachments) {
            const auto draws=metadata.geometry.draws;
            if(attachmentAlphaMask || planarWorldMask || metadata.rootCount!=2 || metadata.meshRoots!=2 ||
                mixedRootAlphaMask[0]==mixedRootAlphaMask[1] || draws<2 ||
                !alphaMaskAttachmentDraws || alphaMaskAttachmentDraws>=draws ||
                alphaMaskAttachmentDrawMask!=(((1u<<static_cast<unsigned>(draws))-1u)^(
                    (1u<<static_cast<unsigned>(draws-alphaMaskAttachmentDraws))-1u)) ||
                metadata.geometry.meshDraws!=draws || metadata.geometry.meshVertices!=metadata.geometry.vertices ||
                metadata.geometry.meshIndices!=metadata.geometry.indices) return false;
        }
        else if(mixedRootAlphaMask!=std::array<bool,2>{}) return false;
        else if(attachmentAlphaMask) {
            if(!metadata.geometry.draws || alphaMaskAttachmentDraws!=metadata.geometry.draws ||
                alphaMaskAttachmentDrawMask!=((1u<<static_cast<unsigned>(alphaMaskAttachmentDraws))-1u)) return false;
            // Two-root mask admission is the separately reported v3 profile.
            // Every owned draw/vertex/index belongs to its two mesh roots;
            // original one-root v2 context retains its existing validation.
            if((metadata.rootCount==2 || planarWorldMask) && (metadata.geometry.meshDraws!=metadata.geometry.draws ||
                metadata.geometry.meshVertices!=metadata.geometry.vertices ||
                metadata.geometry.meshIndices!=metadata.geometry.indices)) return false;
        }
        else if(alphaMaskAttachmentDrawMask || alphaMaskAttachmentDraws) return false;
        for(std::size_t at=0;at<alphaMaskAttachmentCutoffs.size();++at) {
            const auto value=alphaMaskAttachmentCutoffs[at];
            if(!std::isfinite(value) || value<0.f || value>1.f ||
                ((explicitOtherPerFacePrimMaskDepth || explicitOtherPerFacePrimMaskPlanar) && std::signbit(value)) ||
                ((mixedWorldAttachments ? !(alphaMaskAttachmentDrawMask&(1u<<static_cast<unsigned>(at))) :
                    (!attachmentAlphaMask || at>=alphaMaskAttachmentDraws)) && (value!=0.f || std::signbit(value)))) return false;
        }
        return true;
    }

    bool valid() const noexcept {
        return (mixedWorldAttachments || (preserveDepth && !planarWorldMask) ||
            (!preserveDepth && planarWorldMask && attachmentAlphaMask) ||
            (!preserveDepth && indexedAttachment && planarWorldIndexed) ||
            (!preserveDepth && (explicitOtherPerFacePrimPlanar || explicitOtherPerFacePrimMaskPlanar))) &&
            identity.valid() && sourceFrame &&
            sourceFrame!=(std::numeric_limits<std::uint64_t>::max)() && avatarCookie &&
            avatarCookie!=(std::numeric_limits<std::uintptr_t>::max)() &&
            width && width<=512 && height && height<=512 &&
            (((explicitOtherPerFacePrimDepth || explicitOtherPerFacePrimMaskDepth || explicitOtherPerFacePrimPlanar || explicitOtherPerFacePrimMaskPlanar) && (metadata.rootCount==1 || (explicitOtherPerFacePrimDepth && preserveDepth && sourceRasterMode==3 && metadata.rootCount==2)) && metadata.meshRoots==0) ||
                (metadata.rootCount==1 && metadata.meshRoots==1) ||
                ((attachmentAlphaMask || mixedWorldAttachments) && metadata.rootCount==2 && metadata.meshRoots==2)) &&
            metadata.valid() && validOtherPerFacePrimDepth() && validAttachmentFamily();
    }
};

inline bool sameImpostorWorldObservationKey(const ImpostorWorldObservationKey& a,
    const ImpostorWorldObservationKey& b) noexcept
{
    return a.valid() && b.valid() && a.identity==b.identity && a.sourceFrame==b.sourceFrame &&
        a.avatarCookie==b.avatarCookie && a.metadata==b.metadata && a.width==b.width &&
        a.height==b.height && a.preserveDepth==b.preserveDepth && a.planarWorldMask==b.planarWorldMask &&
        a.explicitOtherPerFacePrimDepth==b.explicitOtherPerFacePrimDepth &&
        a.explicitOtherPerFacePrimMaskDepth==b.explicitOtherPerFacePrimMaskDepth &&
        a.explicitOtherPerFacePrimPlanar==b.explicitOtherPerFacePrimPlanar &&
        a.explicitOtherPerFacePrimMaskPlanar==b.explicitOtherPerFacePrimMaskPlanar && a.sourceRasterMode==b.sourceRasterMode &&
        a.mixedWorldAttachments==b.mixedWorldAttachments && a.mixedRootAlphaMask==b.mixedRootAlphaMask &&
        a.indexedAttachment==b.indexedAttachment && a.planarWorldIndexed==b.planarWorldIndexed &&
        a.nativeAttachmentRuns==b.nativeAttachmentRuns &&
        a.nativeAlphaMaskRunMask==b.nativeAlphaMaskRunMask &&
        std::memcmp(a.nativeAlphaMaskRunCutoffs.data(),b.nativeAlphaMaskRunCutoffs.data(),
            sizeof(float)*a.nativeAlphaMaskRunCutoffs.size())==0 &&
        a.attachmentAlphaMask==b.attachmentAlphaMask &&
        a.alphaMaskAttachmentDrawMask==b.alphaMaskAttachmentDrawMask &&
        a.alphaMaskAttachmentDraws==b.alphaMaskAttachmentDraws &&
        std::memcmp(a.alphaMaskAttachmentCutoffs.data(),b.alphaMaskAttachmentCutoffs.data(),
            sizeof(float)*a.alphaMaskAttachmentCutoffs.size())==0;
}

struct ImpostorWorldObservationMain
{
    ImpostorWorldObservationKey source;
    std::uint64_t readyFrame=0,mainFrame=0;
    std::size_t targetDraws=0;
    bool naturalImpostor=false,attachmentsUnchanged=false,sourceLeaseRetired=false,
        consumerRetired=false,depthCamera=false;
};

inline bool validImpostorWorldObservationMain(const ImpostorWorldObservationKey& expected,
    const ImpostorWorldObservationMain& main) noexcept
{
    return sameImpostorWorldObservationKey(expected,main.source) &&
        main.readyFrame>expected.sourceFrame &&
        main.readyFrame!=(std::numeric_limits<std::uint64_t>::max)() &&
        main.mainFrame==main.readyFrame && main.targetDraws==1 && main.naturalImpostor &&
        main.attachmentsUnchanged && main.sourceLeaseRetired && main.consumerRetired &&
        main.depthCamera==expected.preserveDepth;
}

// Both observations remain diagnostic outputs. Bind their complete extents
// before forwarding the unchanged all-pixel, original-bound comparison.
template<class Pixels>
NativeRegressionSourceComparison compareImpostorWorldObservationSource(
    const ImpostorWorldObservationKey& expected,const ImpostorWorldObservationMain& main,
    const Pixels& gl,const Pixels& native)
{
    if(!validImpostorWorldObservationMain(expected,main)) {
        NativeRegressionSourceComparison result;
        result.diagnostic="world-depth-source-observation-binding-invalid";
        return result;
    }
    if(gl.extent.width!=expected.width || gl.extent.height!=expected.height ||
       native.extent.width!=expected.width || native.extent.height!=expected.height) {
        NativeRegressionSourceComparison result;
        result.diagnostic="world-depth-source-observation-key-extent-mismatch";
        return result;
    }
    return compareNativeRegressionSource(gl,native);
}
}
