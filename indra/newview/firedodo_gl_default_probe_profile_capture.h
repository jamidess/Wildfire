// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstdint>
#include <string>

namespace firedodo_native
{
// These are witnesses of the program's compiled profile and the current
// default-source invocation, never substitutes taken from requested settings.
struct DefaultProbeCubeSnapshotScope
{
    bool defaultSourceCube=false;
    int shaderLevel=0;
    std::string refmapLevel;
    bool linkedDefinesObserved=false;
    bool ssrDefined=false,sunShadowDefined=false,spotShadowDefined=false;
    bool hasSunShadowDefined=false,hasShadowsFeature=false;
};

struct DefaultProbeCubeSnapshotObservation
{
    bool captured=false,uniformActive=false;
    int cubeSnapshot=-1;
};
struct LocalProbeCubeSnapshotScope
{
    DefaultProbeCubeSnapshotScope linked;
    bool actualLocalSourceCube=false;
};
struct SpatialDefaultProbeCubeSnapshotScope
{
    DefaultProbeCubeSnapshotScope linked;
    bool actualDefaultSourceCube=false;
};

// The class3 soften program only consumes cube_snapshot through compiled SSR
// and shadow helpers. With all those consumers absent the linker may remove
// the uniform. In that case the cube domain is witnessed by the actual source
// invocation; an active uniform must still independently report integer one.
// All API entry points below are read-only; no GL state is changed.
namespace probe_profile_detail
{
template<class Api>
bool captureLinkedProbeCubeSnapshot(Api& api,std::uint32_t program,
    const DefaultProbeCubeSnapshotScope& scope,DefaultProbeCubeSnapshotObservation& output,
    std::string& diagnostic,bool local)
{
    output={}; diagnostic.clear();
    const auto fail=[&](const char* reason) { diagnostic=reason; return false; };
    if(!program || !scope.defaultSourceCube || scope.shaderLevel<3 ||
       (local?(scope.refmapLevel!="1"&&scope.refmapLevel!="2"&&scope.refmapLevel!="3"):
           scope.refmapLevel!="0") || !scope.linkedDefinesObserved)
        return fail("default-probe-invalid-linked-source-scope");
    if(!api.glGetIntegerv || !api.glGetProgramiv || !api.glGetUniformIndices ||
       !api.glGetActiveUniformsiv || !api.glGetUniformLocation || !api.glGetUniformiv || !api.glGetError)
        return fail("default-probe-missing-profile-entry-point");
    try
    {
        // Reject an upstream error immediately, without draining the error
        // queue or accidentally accepting it as an optimized-out uniform.
        if(api.glGetError()!=0) return fail("default-probe-profile-upstream-error");
        int current=0,linked=0;
        api.glGetIntegerv(0x8b8d,&current); // GL_CURRENT_PROGRAM
        if(api.glGetError()!=0) return fail("default-probe-current-program-query-error");
        if(static_cast<std::uint32_t>(current)!=program)
            return fail("default-probe-current-program-mismatch");
        api.glGetProgramiv(program,0x8b82,&linked); // GL_LINK_STATUS
        if(api.glGetError()!=0) return fail("default-probe-link-query-error");
        if(linked!=1) return fail("default-probe-program-unlinked");

        const char* name="cube_snapshot";
        std::uint32_t index=0xffffffffu;
        api.glGetUniformIndices(program,1,&name,&index);
        if(api.glGetError()!=0) return fail("default-probe-cube-index-query-error");
        if(index==0xffffffffu) // GL_INVALID_INDEX: inactive, not a read value of zero
        {
            if(scope.ssrDefined || scope.sunShadowDefined || scope.spotShadowDefined ||
               scope.hasSunShadowDefined || scope.hasShadowsFeature)
                return fail("default-probe-cube-inactive-with-compiled-consumer");
            const int location=api.glGetUniformLocation(program,name);
            if(api.glGetError()!=0) return fail("default-probe-cube-location-query-error");
            if(location!=-1) return fail("default-probe-cube-inactive-location-mismatch");
            output={true,false,1};
            return true;
        }
        int type=0,count=0;
        api.glGetActiveUniformsiv(program,1,&index,0x8a37,&type); // GL_UNIFORM_TYPE
        if(api.glGetError()!=0) return fail("default-probe-cube-type-query-error");
        api.glGetActiveUniformsiv(program,1,&index,0x8a38,&count); // GL_UNIFORM_SIZE
        if(api.glGetError()!=0) return fail("default-probe-cube-count-query-error");
        if(type!=0x1404 || count!=1) // GL_INT, one scalar
            return fail("default-probe-cube-uniform-type-or-count");
        const int location=api.glGetUniformLocation(program,name);
        if(api.glGetError()!=0) return fail("default-probe-cube-location-query-error");
        if(location<0) return fail("default-probe-cube-active-location-missing");
        int value=-1;
        api.glGetUniformiv(program,location,&value);
        if(api.glGetError()!=0) return fail("default-probe-cube-value-query-error");
        if(value!=1) return fail("default-probe-cube-active-value-not-one");
        output={true,true,value};
        return true;
    }
    catch(...) { return fail("default-probe-profile-api-exception"); }
}
}
template<class Api>
bool captureDefaultProbeCubeSnapshot(Api& api,std::uint32_t program,
    const DefaultProbeCubeSnapshotScope& scope,DefaultProbeCubeSnapshotObservation& output,std::string& diagnostic)
{return probe_profile_detail::captureLinkedProbeCubeSnapshot(api,program,scope,output,diagnostic,false);}

template<class Api>
bool captureLocalProbeCubeSnapshot(Api& api,std::uint32_t program,
    const LocalProbeCubeSnapshotScope& scope,DefaultProbeCubeSnapshotObservation& output,std::string& diagnostic)
{
    auto linked=scope.linked;linked.defaultSourceCube=scope.actualLocalSourceCube;
    return probe_profile_detail::captureLinkedProbeCubeSnapshot(api,program,linked,output,diagnostic,true);
}
template<class Api>
bool captureSpatialDefaultProbeCubeSnapshot(Api& api,std::uint32_t program,
    const SpatialDefaultProbeCubeSnapshotScope& scope,DefaultProbeCubeSnapshotObservation& output,std::string& diagnostic)
{
    auto linked=scope.linked;linked.defaultSourceCube=scope.actualDefaultSourceCube;
    return probe_profile_detail::captureLinkedProbeCubeSnapshot(api,program,linked,output,diagnostic,true);
}
}
