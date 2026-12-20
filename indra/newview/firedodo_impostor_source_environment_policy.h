// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <cstdint>

namespace firedodo_native
{
// A stable frame-boundary signature, not the currently bound draw program.
// Source-camera transforms and transient texture units deliberately do not
// belong here. Each actual source invocation observes those separately.
struct ImpostorSourceEnvironmentPolicy
{
    bool modern=false,cpuSky=false,probesEnabled=false,reflectionsEnabled=false;
    bool sunShadow=false,contactShadows=false;
    std::int32_t probeLevel=0;
    std::array<std::uint32_t,6> programs{};
    // Actual base and rigged legacy material permutations consumed by source
    // alpha draws. Keep their lifetime independent of the six avatar/PBR IDs.
    std::array<std::uint32_t,32> legacyMaterialPrograms{};
    std::array<std::uint8_t,16> shaderCacheVersion{};
    // Exact completed default publication identity. Zero denotes the existing
    // CPU provider; camera transforms/scales remain per-invocation witnesses.
    std::array<std::uint64_t,9> nativeDefaultPublication{};
    // A completed spatial source bank is a separate provider mode. Its stable
    // registry revision excludes transient frame/source-camera observations.
    bool sceneProbes=false;
    std::uint64_t completedSceneProbeRevision=0;
    std::array<std::uint64_t,5> nativeSceneProbeScope{}; // manager/backend/device/queue/provider
    bool operator==(const ImpostorSourceEnvironmentPolicy& other) const {
        return modern==other.modern && cpuSky==other.cpuSky && probesEnabled==other.probesEnabled &&
            reflectionsEnabled==other.reflectionsEnabled && sunShadow==other.sunShadow &&
            contactShadows==other.contactShadows && probeLevel==other.probeLevel && programs==other.programs &&
            legacyMaterialPrograms==other.legacyMaterialPrograms &&
            shaderCacheVersion==other.shaderCacheVersion && nativeDefaultPublication==other.nativeDefaultPublication &&
            sceneProbes==other.sceneProbes && completedSceneProbeRevision==other.completedSceneProbeRevision &&
            nativeSceneProbeScope==other.nativeSceneProbeScope;
    }
    bool operator!=(const ImpostorSourceEnvironmentPolicy& other) const {return !(*this==other);}
};
struct ImpostorSourceEnvironmentLifetime
{
    ImpostorSourceEnvironmentPolicy policy;
    bool initialized=false;
    bool observe(const ImpostorSourceEnvironmentPolicy& current) {
        const bool changed=initialized && policy!=current;policy=current;initialized=true;return changed;
    }
    bool matches(const ImpostorSourceEnvironmentPolicy& current) const {return initialized && policy==current;}
};
}
