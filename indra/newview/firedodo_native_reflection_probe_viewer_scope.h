// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable admission/lifetime rules for the live default-probe source owner.
// This metadata owns no GPU resource and cannot revoke an independently held
// completed native lease. Device/queue IDs must come from the actual backend;
// manager/backend epochs are monotonic witnesses supplied by their owners.
#pragma once
#include "firedodo_native_reflection_probe_update.h"

namespace firedodo_native
{
struct ReflectionProbeViewerScope
{
    Id backend=0,queue=0,provider=0;
    Id backendEpoch=0,managerEpoch=0,defaultProbe=0;
    ReflectionProbeUpdateConfig config;
    bool hdr=true;

    bool valid() const
    {
        const Id witnesses[]{backend,queue,provider,backendEpoch,managerEpoch,defaultProbe};
        for(Id value:witnesses) if(!value || value==invalidCompletion) return false;
        return config.valid();
    }
    bool matches(const ReflectionProbeViewerScope& current) const
    {
        return valid() && current.valid() && backend==current.backend && queue==current.queue &&
            provider==current.provider && backendEpoch==current.backendEpoch &&
            managerEpoch==current.managerEpoch && defaultProbe==current.defaultProbe &&
            config==current.config && hdr==current.hdr;
    }
};

// Admission for a NEW ordinary consumer. Source feedback may intentionally mix
// prior radiance and fresh irradiance; a published consumer instead requires
// one complete generation. Scope and producer identities are separate domains:
// in particular a raw viewer queue witness is not a COM IUnknown queue token.
// Actual consumers must also match their retained GPU cubes/device to these
// producer-minted artifacts and keep those leases through their own fence.
inline bool reflectionProbeViewerPublicationValid(const ReflectionProbeViewerScope& capturedScope,
    const ReflectionProbeViewerScope& currentScope,const ReflectionProbeUpdateIdentity& expectedProducerIdentity,
    const std::shared_ptr<const ReflectionProbePublishedGeneration>& publication)
{
    if(!capturedScope.matches(currentScope) || !expectedProducerIdentity.valid() || !publication ||
        !(publication->identity==expectedProducerIdentity) || !(publication->config==capturedScope.config) ||
        !publication->generation || publication->generation==invalidCompletion ||
        !publication->completedFence || publication->completedFence==invalidCompletion ||
        !publication->radiance.valid() || !publication->irradiance.valid()) return false;
    const auto& radiance=publication->radiance.info();
    const auto& irradiance=publication->irradiance.info();
    const auto& radianceOwner=publication->radiance.owner();
    const auto& irradianceOwner=publication->irradiance.owner();
    if(!(radiance.identity==expectedProducerIdentity) || !(irradiance.identity==expectedProducerIdentity) ||
        radiance.generation!=publication->generation || irradiance.generation!=publication->generation ||
        radiance.kind!=ReflectionProbeArtifactKind::Radiance || radiance.phase!=ReflectionProbeSourcePhase::Bounce ||
        irradiance.kind!=ReflectionProbeArtifactKind::Irradiance || irradiance.phase!=ReflectionProbeSourcePhase::Direct ||
        radiance.face || irradiance.face ||
        radiance.extent.width!=capturedScope.config.resolution ||
        radiance.extent.height!=capturedScope.config.resolution ||
        radiance.mipLevels!=capturedScope.config.radianceMipLevels() ||
        irradiance.extent.width!=16 || irradiance.extent.height!=16 || irradiance.mipLevels!=1 ||
        radiance.resource==irradiance.resource || radianceOwner.get()==irradianceOwner.get() ||
        (!radianceOwner.owner_before(irradianceOwner) && !irradianceOwner.owner_before(radianceOwner))) return false;
    return true;
}

// A failed constructor may have allocated CPU/COM objects without ever
// submitting a list. That owner is safe to release even though created() and
// retired() are both false. A poisoned submission never proves retirement.
// The retired argument must be the producer's authoritative fence result.
inline bool reflectionProbeViewerSafeToRelease(bool created,bool poisoned,Id submitted,bool retired)
{
    return retired || (!created && !poisoned && submitted==0);
}

// Busy work, a missing Direct0 face, or an unsettled fade cannot consume the
// request. Only an actual successful arm consumes it. Explicit cancellation is
// a separate caller action; elapsed time is intentionally not an input.
inline bool reflectionProbeViewerRequestPending(bool pending,bool requested,bool actuallyArmed)
{
    return (pending || requested) && !actuallyArmed;
}
}
