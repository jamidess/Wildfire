/**
 * @file class1/deferred/shadowUtil.glsl
 *
 * $LicenseInfo:firstyear=2007&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2007, Linden Research, Inc.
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
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

uniform sampler2D   normalMap;

#if defined(SUN_SHADOW)
uniform sampler2DShadow shadowMap0;
uniform sampler2DShadow shadowMap1;
uniform sampler2DShadow shadowMap2;
uniform sampler2DShadow shadowMap3;
#endif

#if defined(SPOT_SHADOW)
uniform sampler2DShadow shadowMap4;
uniform sampler2DShadow shadowMap5;
#endif

uniform vec3 sun_dir;
uniform vec3 moon_dir;
uniform vec2 shadow_res;
uniform vec2 proj_shadow_res;
uniform mat4 shadow_matrix[6];
uniform vec4 shadow_clip;
uniform float shadow_bias;
uniform float shadow_offset;
uniform float spot_shadow_bias;
uniform float spot_shadow_offset;
uniform mat4 inv_proj;
uniform vec2 screen_res;
uniform int sun_up_factor;
uniform int cube_snapshot;

// <FS:Firedodo> RTX Ray-Traced Contact Shadows (SSCS) & 16-Tap Poisson PCF
uniform mat4 projection_matrix;
uniform int rtx_contact_shadows;
uniform int rtx_replace_shadows;
uniform float rtx_shadow_penumbra;

float getDepth(vec2 pos_screen);
vec4 getPositionWithDepth(vec2 pos_screen, float depth);

const vec2 POISSON_16[16] = vec2[](
    vec2(-0.94201624, -0.39906216), vec2( 0.94558609, -0.76890725),
    vec2(-0.09418410, -0.92938870), vec2( 0.34495938,  0.29387760),
    vec2(-0.91588581,  0.45771432), vec2(-0.81544232, -0.87912464),
    vec2(-0.38277543,  0.27676845), vec2( 0.97484398,  0.75648379),
    vec2( 0.44323325, -0.97511554), vec2( 0.53742981, -0.47373420),
    vec2(-0.26496911, -0.41893023), vec2( 0.79197514,  0.19090188),
    vec2(-0.24188840,  0.99706507), vec2(-0.81409955,  0.91437590),
    vec2( 0.19984126,  0.78641367), vec2( 0.14383161, -0.14100790)
);

// <FS:Firedodo> RTX Ray-Traced Contact Shadows (Screen Space Ray Traced Shadows / SSCS)
float sampleRayTracedContactShadow(vec3 pos, vec3 norm, vec3 light_dir, vec2 pos_screen)
{
    float NdotL = clamp(dot(norm, light_dir), 0.0, 1.0);
    if (NdotL <= 0.02) return 1.0;

    // Normal slope bias: grazing angles need slightly larger offset to prevent self-shadowing acne
    float normal_bias = max(0.012 * (1.0 - NdotL), 0.006);
    vec3 ray_origin = pos + norm * normal_bias + light_dir * 0.006;

    const int NUM_STEPS = 12;
    const float MAX_CONTACT_DIST = 0.40; // Grounding range covers feet, furniture, avatar limbs, creases
    const float MIN_TRACE_DIST = 0.012;
    float contact_occ = 0.0;

    for (int i = 0; i < NUM_STEPS; ++i)
    {
        float t = (float(i) + 0.5) / float(NUM_STEPS);
        float ray_dist = MIN_TRACE_DIST + pow(t, 1.3) * (MAX_CONTACT_DIST - MIN_TRACE_DIST);

        vec3 ray_pos = ray_origin + light_dir * ray_dist;

        // Project ray position into screen-space UV
        vec4 clip = projection_matrix * vec4(ray_pos, 1.0);
        if (clip.w <= 0.0001) break;

        vec2 uv = (clip.xy / clip.w) * 0.5 + 0.5;

        // Viewport boundary check
        if (uv.x < 0.002 || uv.x > 0.998 || uv.y < 0.002 || uv.y > 0.998)
        {
            break;
        }

        // Sample scene depth from G-Buffer
        float scene_depth = getDepth(uv);
        if (scene_depth >= 0.9999) continue; // Clear sky / far clip

        float denom = 2.0 * scene_depth - 1.0 + projection_matrix[2][2];
        if (abs(denom) < 0.00001) continue;
        float scene_z = -projection_matrix[3][2] / denom;

        // Positive when ray is behind geometry
        float depth_diff = scene_z - ray_pos.z;
        float thickness = 0.025 + ray_dist * 0.1;

        if (depth_diff > 0.008 && depth_diff < thickness)
        {
            vec4 scene_geom = getPositionWithDepth(uv, scene_depth);

            // Critical Geometric Guard:
            // An occluder MUST lie in front of the receiver surface's tangent plane!
            if (dot(scene_geom.xyz - pos, norm) > 0.012)
            {
                float geom_dist = length(scene_geom.xyz - ray_pos.xyz);
                if (geom_dist < MAX_CONTACT_DIST)
                {
                    float depth_falloff = 1.0 - smoothstep(0.008, thickness, depth_diff);
                    float dist_falloff = 1.0 - smoothstep(MAX_CONTACT_DIST * 0.4, MAX_CONTACT_DIST, ray_dist);

                    vec2 border_dist = min(uv, 1.0 - uv);
                    float edge_fade = smoothstep(0.0, 0.05, min(border_dist.x, border_dist.y));

                    float occ = depth_falloff * dist_falloff * edge_fade;
                    contact_occ = max(contact_occ, occ);

                    if (contact_occ >= 0.95)
                    {
                        break;
                    }
                }
            }
        }
    }

    return clamp(1.0 - contact_occ, 0.0, 1.0);
}
// </FS:Firedodo>

float pcfShadow(sampler2DShadow shadowMap, vec3 norm, vec4 stc, float bias_mul, float filter_scale, vec2 pos_screen, vec3 light_dir)
{
#if defined(SUN_SHADOW)
    float offset = shadow_bias * bias_mul;
    stc.xyz /= stc.w;
    stc.z += offset;

    if (rtx_replace_shadows == 1)
    {
        // <FS:Firedodo> RTX Smooth 16-tap Poisson-disk PCF (deterministic rotation-free kernel)
        float n_dot_l = max(dot(norm, light_dir), 0.001);
        float slope = sqrt(max(1.0 - n_dot_l * n_dot_l, 0.0)) / n_dot_l;
        float base_inv_res = 1.0 / shadow_res.x;
        float slope_bias = clamp(slope, 0.0, 2.5) * (base_inv_res * 0.75);
        float z_biased = stc.z - slope_bias;

        float penumbra_scale = clamp(rtx_shadow_penumbra, 0.2, 2.5);
        vec2 inv_res = (1.25 * penumbra_scale * filter_scale) / shadow_res;

        // 16-tap Poisson-disk PCF with hardware bilinear depth comparison.
        // Deterministic rotation-free offsets eliminate shadow-texel boundary flipping
        // and cascade step rotation artifacts on animated avatars and moving cameras.
        float shadow = 0.0;
        for (int i = 0; i < 16; ++i)
        {
            vec2 disk_offset = POISSON_16[i] * inv_res;
            shadow += texture(shadowMap, vec3(stc.xy + disk_offset, z_biased));
        }

        return shadow * (1.0 / 16.0);
        // </FS:Firedodo>
    }
    else
    {
        // Legacy 5-tap PCF
        stc.x = floor(stc.x*shadow_res.x + fract(pos_screen.y*shadow_res.y))/shadow_res.x; // add some chaotic jitter to X sample pos according to Y to disguise the snapping going on here
        float cs = texture(shadowMap, stc.xyz);
        float shadow = cs * 4.0;
        shadow += texture(shadowMap, stc.xyz+vec3( 1.5/shadow_res.x,  0.5/shadow_res.y, 0.0));
        shadow += texture(shadowMap, stc.xyz+vec3( 0.5/shadow_res.x, -1.5/shadow_res.y, 0.0));
        shadow += texture(shadowMap, stc.xyz+vec3(-1.5/shadow_res.x, -0.5/shadow_res.y, 0.0));
        shadow += texture(shadowMap, stc.xyz+vec3(-0.5/shadow_res.x,  1.5/shadow_res.y, 0.0));
        return clamp(shadow * 0.125, 0.0, 1.0);
    }
#else
    return 1.0;
#endif
}

float pcfSpotShadow(sampler2DShadow shadowMap, vec4 stc, float bias_scale, vec2 pos_screen)
{
#if defined(SPOT_SHADOW)
    stc.xyz /= stc.w;
    stc.z += spot_shadow_bias * bias_scale;

    if (rtx_replace_shadows == 1)
    {
        // <FS:Firedodo> Smooth 16-tap Poisson-disk PCF for Spotlights (deterministic rotation-free kernel)
        float penumbra_scale = clamp(rtx_shadow_penumbra, 0.2, 2.0);
        vec2 inv_res = (1.25 * penumbra_scale) / proj_shadow_res;

        float shadow = 0.0;
        for (int i = 0; i < 16; ++i)
        {
            vec2 disk_offset = POISSON_16[i] * inv_res;
            shadow += texture(shadowMap, vec3(stc.xy + disk_offset, stc.z));
        }

        return shadow * (1.0 / 16.0);
        // </FS:Firedodo>
    }
    else
    {
        // Legacy 5-tap PCF
        stc.x = floor(proj_shadow_res.x * stc.x + fract(pos_screen.y*0.666666666)) / proj_shadow_res.x; // snap

        float cs = texture(shadowMap, stc.xyz);
        float shadow = cs;

        vec2 off = 1.0/proj_shadow_res;
        off.y *= 1.5;

        shadow += texture(shadowMap, stc.xyz+vec3(off.x*2.0, off.y, 0.0));
        shadow += texture(shadowMap, stc.xyz+vec3(off.x, -off.y, 0.0));
        shadow += texture(shadowMap, stc.xyz+vec3(-off.x, off.y, 0.0));
        shadow += texture(shadowMap, stc.xyz+vec3(-off.x*2.0, -off.y, 0.0));
        return shadow*0.2;
    }
#else
    return 1.0;
#endif
}

float sampleDirectionalShadow(vec3 pos, vec3 norm, vec2 pos_screen)
{
#if defined(SUN_SHADOW)
    if (cube_snapshot == 1)
    {
        return 1.0f;
    }

    float shadow = 0.0f;
    vec3 light_dir = normalize((sun_up_factor == 1) ? sun_dir : moon_dir);

    float dp_directional_light = max(0.0, dot(norm.xyz, light_dir));
          dp_directional_light = clamp(dp_directional_light, 0.0, 1.0);

    vec3 shadow_pos = pos.xyz;

    vec3 offset = light_dir.xyz * (1.0 - dp_directional_light);

    shadow_pos += offset * shadow_offset * 2.0;

    vec4 spos = vec4(shadow_pos.xyz, 1.0);

    if (spos.z > -shadow_clip.w)
    {
        vec4 lpos;
        vec4 near_split = shadow_clip*-0.75;
        vec4 far_split = shadow_clip*-1.25;
        vec4 transition_domain = near_split-far_split;
        float weight = 0.0;

        if (spos.z < near_split.z)
        {
            lpos = shadow_matrix[3]*spos;

            float w = 1.0;
            w -= max(spos.z-far_split.z, 0.0)/transition_domain.z;
            //w = clamp(w, 0.0, 1.0);
            float contrib = pcfShadow(shadowMap3, norm, lpos, 1.0, 0.45, pos_screen, light_dir)*w;
            //if (contrib > 0)
            {
                shadow += contrib;
                weight += w;
            }
            shadow += max((pos.z+shadow_clip.z)/(shadow_clip.z-shadow_clip.w)*2.0-1.0, 0.0);
        }

        if (spos.z < near_split.y && spos.z > far_split.z)
        {
            lpos = shadow_matrix[2]*spos;

            float w = 1.0;
            w -= max(spos.z-far_split.y, 0.0)/transition_domain.y;
            w -= max(near_split.z-spos.z, 0.0)/transition_domain.z;
            //w = clamp(w, 0.0, 1.0);
            float contrib = pcfShadow(shadowMap2, norm, lpos, 1.0, 0.65, pos_screen, light_dir)*w;
            //if (contrib > 0)
            {
                shadow += contrib;
                weight += w;
            }
        }

        if (spos.z < near_split.x && spos.z > far_split.y)
        {
            lpos = shadow_matrix[1]*spos;

            float w = 1.0;
            w -= max(spos.z-far_split.x, 0.0)/transition_domain.x;
            w -= max(near_split.y-spos.z, 0.0)/transition_domain.y;
            //w = clamp(w, 0.0, 1.0);
            float contrib = pcfShadow(shadowMap1, norm, lpos, 1.0, 0.85, pos_screen, light_dir)*w;
            //if (contrib > 0)
            {
                shadow += contrib;
                weight += w;
            }
        }

        if (spos.z > far_split.x)
        {
            lpos = shadow_matrix[0]*spos;

            float w = 1.0;
            w -= max(near_split.x-spos.z, 0.0)/transition_domain.x;
            //w = clamp(w, 0.0, 1.0);
            float contrib = pcfShadow(shadowMap0, norm, lpos, 1.0, 1.0, pos_screen, light_dir)*w;
            //if (contrib > 0)
            {
                shadow += contrib;
                weight += w;
            }
        }

        shadow /= weight;
    }
    else
    {
        return 1.0f; // lit beyond the far split...
    }
    //shadow = min(dp_directional_light,shadow);

    // <FS:Firedodo> Modulate directional shadow with RTX Ray-Traced Contact Shadows (SSCS)
    // Extended contact grounding with smooth distance fade up to 32m
    if (rtx_contact_shadows == 1 && shadow > 0.05 && -pos.z < 32.0 && dp_directional_light > 0.001)
    {
        float fade = clamp((32.0 - (-pos.z)) * 0.12, 0.0, 1.0);
        float contact = sampleRayTracedContactShadow(pos, norm, light_dir, pos_screen);
        shadow = min(shadow, mix(1.0, contact, fade));
    }
    // </FS:Firedodo>

    return shadow;
#else
    return 1.0;
#endif
}

float sampleSpotShadow(vec3 pos, vec3 norm, int index, vec2 pos_screen)
{
#if defined(SPOT_SHADOW)
    if (cube_snapshot == 1)
    {
        return 1.0f;
    }

    float shadow = 0.0f;
    pos += norm * spot_shadow_offset;

    vec4 spos = vec4(pos,1.0);
    if (spos.z > -shadow_clip.w)
    {
        vec4 lpos;

        vec4 near_split = shadow_clip*-0.75;
        vec4 far_split = shadow_clip*-1.25;
        vec4 transition_domain = near_split-far_split;
        float weight = 0.0;

        {
            float w = 1.0;
            w -= max(spos.z-far_split.z, 0.0)/transition_domain.z;

            if (index == 0)
            {
                lpos = shadow_matrix[4]*spos;
                shadow += pcfSpotShadow(shadowMap4, lpos, 0.8, spos.xy)*w;
            }
            else
            {
                lpos = shadow_matrix[5]*spos;
                shadow += pcfSpotShadow(shadowMap5, lpos, 0.8, spos.xy)*w;
            }
            weight += w;
            shadow += max((pos.z+shadow_clip.z)/(shadow_clip.z-shadow_clip.w)*2.0-1.0, 0.0);
        }

        shadow /= weight;
    }
    else
    {
        shadow = 1.0f;
    }
    return shadow;
#else
    return 1.0;
#endif
}

