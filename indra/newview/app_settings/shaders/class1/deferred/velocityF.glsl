/**
 * @file class1/deferred/velocityF.glsl
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2026, Linden Research, Inc. / Firestorm / Firedodo
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 * $/LicenseInfo$
 */

// <FS:Firedodo> 3D-Guided Neural Rendering & DLSS Motion Vector Generation

out vec2 frag_data;

uniform sampler2D depthMap;
uniform mat4 clip_to_prev_clip;
uniform mat4 sky_clip_to_prev_clip;
uniform vec2 current_jitter;
uniform vec2 prev_jitter;

in vec2 vary_fragcoord;

void main()
{
    vec2 tc = vary_fragcoord;
    float depth = texture(depthMap, tc).r;

    // Jitter uniforms are actual image offsets in UV. VP already contains
    // projection jitter: reconstruct from the raw raster coordinate first.
    vec2 unjittered_tc = tc - current_jitter;

    // Convert from [0, 1] screen space to [-1, 1] NDC clip space
    vec4 clip_pos = vec4(tc * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);

    // Transform current clip-space position directly into previous frame's clip space
    // Background is camera-centred: rotation matters, translation does not.
    // Depth now comes from deferredScreen, the shared attachment's owner.
    vec4 prev_clip = depth >= 1.0 ? sky_clip_to_prev_clip * clip_pos
                                : clip_to_prev_clip * clip_pos;

    // A direction behind the previous camera cannot be reprojected safely.
    if (prev_clip.w <= 1e-6 || any(isnan(prev_clip)) || any(isinf(prev_clip)))
    {
        frag_data = vec2(0.0);
        return;
    }

    // Perspective divide
    vec3 prev_ndc = prev_clip.xyz / prev_clip.w;

    // Convert back to [0, 1] screen UV space
    vec2 prev_tc = prev_ndc.xy * 0.5 + 0.5;

    // Remove previous jitter
    vec2 unjittered_prev_tc = prev_tc - prev_jitter;

    // Producer contract: current-minus-previous UV. The direct NGX boundary
    // converts sign and units with negative input-width/input-height scales.
    vec2 velocity = unjittered_tc - unjittered_prev_tc;

    frag_data = velocity;
}
