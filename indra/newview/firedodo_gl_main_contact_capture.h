// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_directional_contact.h"
#include "firedodo_gl_ambient_occlusion_capture.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace firedodo_native
{
// Observe the main deferred sun draw after it has executed, before its shader
// and fullscreen state scopes end. This packet owns linked input metadata;
// neither rendered GL depth nor any other GL scene image is read or imported.
// expectedDepthTexture is the actual main deferred target's depth attachment,
// supplied by the caller at this same-frame main-view hook.
template<class Api>
bool captureMainContactShadowParameters(Api& api,std::uint32_t program,Id frame,
    Extent extent,std::uint32_t expectedDepthTexture,
    DirectionalContactShadowParameters& output,std::string& diagnostic,
    bool hasClipControl=false,bool hasAnisotropy=false)
{
    diagnostic.clear();
    const auto fail=[&](const std::string& reason) { diagnostic=reason; return false; };
    if(!expectedDepthTexture) return fail("main-contact-missing-main-depth-texture");
    using namespace ambient_occlusion_capture_detail;
    if(!boundary(api,program,frame,extent,diagnostic,hasClipControl)) return false;
    Uniform fields[]={{"rtx_contact_shadows",0x1404},{"projection_matrix",0x8b5c},
        {"inv_proj",0x8b5c},{"screen_res",0x8b50},{"depthMap",0x8b5e},
        {"cube_snapshot",0x1404}};
    if(!locations(api,program,fields,6,diagnostic)) return false;
    // All six active uniform shapes are proved before any fixed-size payload
    // read. The live linked selector, rather than a saved preference, is truth.
    int mode=-1,cube=-1;
    api.glGetUniformiv(program,fields[0].location,&mode);
    api.glGetUniformiv(program,fields[5].location,&cube);
    if(api.glGetError()!=0) return fail("main-contact-mode-query");
    if(mode!=0 && mode!=1)
        return fail("unsupported-main-contact-mode:rtx_contact_shadows="+std::to_string(mode));
    if(cube!=0) return fail("unsupported-main-contact-mode:cube_snapshot="+std::to_string(cube));
    DirectionalContactShadowParameters candidate;
    candidate.frame=frame; candidate.extent=extent; candidate.enabled=mode==1;
    std::array<float,16> glProjection{},glInverse{};
    if(!floats(api,program,fields[1],glProjection.data(),diagnostic) ||
       !floats(api,program,fields[2],glInverse.data(),diagnostic) ||
       !floats(api,program,fields[3],candidate.screenResolution.data(),diagnostic)) return false;
    for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column) {
        candidate.projection[row*4+column]=glProjection[column*4+row];
        candidate.inverseProjection[row*4+column]=glInverse[column*4+row];
    }
    // The depth filter can inherit Bilinear from an earlier GL postprocess.
    // Record its effective filter and wraps for the native sampler, including
    // the contact-off case; do not modify the viewer's ordinary GL state.
    AmbientOcclusionNoiseBinding depth;
    if(!sampler(api,program,fields[4],extent,false,&depth,diagnostic,
        hasAnisotropy,&candidate.depthWrapU,&candidate.depthWrapV,&candidate.depthLinear)) return false;
    if(api.glGetError()!=0) return fail("main-contact-depth-selector-restore");
    if(depth.texture!=expectedDepthTexture) return fail("main-contact-depth-texture-does-not-match-main-target");
    if(!candidate.validFor(frame,extent)) return fail("invalid-main-contact-linked-projection-or-metadata");
    output=candidate;
    return true;
}
}
