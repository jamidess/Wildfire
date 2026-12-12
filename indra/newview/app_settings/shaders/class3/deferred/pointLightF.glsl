/**
 * @file class3\deferred\pointLightF.glsl
 *
 * $LicenseInfo:firstyear=2022&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2022, Linden Research, Inc.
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

/*[EXTRA_CODE_HERE]*/

out vec4 frag_color;

uniform sampler2D lightFunc;

uniform vec3 env_mat[3];
uniform float sun_wash;

// light params
uniform vec3 color;
uniform float falloff;
uniform float size;

in vec4 vary_fragcoord;
in vec3 trans_center;

uniform vec2 screen_res;

uniform mat4 inv_proj;
uniform vec4 viewport;
uniform int classic_mode;

// <FS:Firedodo> Ray-Traced Contact Shadows (SSCS) for Local Lights
uniform mat4 projection_matrix;
uniform int rtx_local_contact_shadows;

float getDepth(vec2 tc);
vec4 getPosition(vec2 pos_screen);

float sampleLocalContactShadow(vec3 pos, vec3 norm, vec3 light_dir, float light_dist)
{
    if (rtx_local_contact_shadows == 0) return 1.0;

    float NdotL = clamp(dot(norm, light_dir), 0.0, 1.0);
    if (NdotL <= 0.02) return 1.0;

    // Normal slope bias: prevent self-shadowing acne on grazing surfaces
    float normal_bias = max(0.02 * (1.0 - NdotL), 0.012);
    vec3 ray_origin = pos + norm * normal_bias + light_dir * 0.006;

    const int NUM_STEPS = 8;
    float max_trace = min(light_dist * 0.25, 0.15);
    const float min_trace = 0.006;
    if (max_trace <= min_trace) return 1.0;

    float contact_occ = 0.0;

    // Interleaved Gradient Noise (IGN) dither along ray steps to prevent banding
    float dither = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));

    for (int i = 0; i < NUM_STEPS; ++i)
    {
        float t = (float(i) + dither) / float(NUM_STEPS);
        float ray_dist = min_trace + pow(t, 1.3) * (max_trace - min_trace);
        vec3 ray_pos = ray_origin + light_dir * ray_dist;

        vec4 clip = projection_matrix * vec4(ray_pos, 1.0);
        if (clip.w <= 0.0001) break;

        vec2 uv = (clip.xy / clip.w) * 0.5 + 0.5;
        if (uv.x < 0.002 || uv.x > 0.998 || uv.y < 0.002 || uv.y > 0.998)
        {
            break;
        }

        float scene_depth = getDepth(uv);
        if (scene_depth >= 0.9999) continue;

        float denom = 2.0 * scene_depth - 1.0 + projection_matrix[2][2];
        if (abs(denom) < 0.00001) continue;
        float scene_z = -projection_matrix[3][2] / denom;

        float depth_diff = scene_z - ray_pos.z;
        float thickness = 0.012 + ray_dist * 0.06;

        if (depth_diff > 0.004 && depth_diff < thickness)
        {
            vec3 scene_pt = getPosition(uv).xyz;
            // Reject self-intersection: occluder must be strictly in front of tangent plane
            if (dot(scene_pt - pos, norm) > 0.018)
            {
                float depth_falloff = 1.0 - smoothstep(0.004, thickness, depth_diff);
                float dist_falloff = 1.0 - smoothstep(max_trace * 0.5, max_trace, ray_dist);
                vec2 border_dist = min(uv, 1.0 - uv);
                float edge_fade = smoothstep(0.0, 0.05, min(border_dist.x, border_dist.y));
                contact_occ = max(contact_occ, depth_falloff * dist_falloff * edge_fade);
                if (contact_occ >= 0.92) break;
            }
        }
    }
    return clamp(1.0 - contact_occ, 0.0, 1.0);
}
// </FS:Firedodo>

void calcHalfVectors(vec3 lv, vec3 n, vec3 v, out vec3 h, out vec3 l, out float nh, out float nl, out float nv, out float vh, out float lightDist);
float calcLegacyDistanceAttenuation(float distance, float falloff);
vec4 getNorm(vec2 screenpos);
vec4 getPosition(vec2 pos_screen);
vec2 getScreenXY(vec4 clip);
vec2 getScreenCoord(vec4 clip);
vec3 srgb_to_linear(vec3 c);

void pbrPunctual(vec3 diffuseColor, vec3 specularColor,
                    float perceptualRoughness,
                    float metallic,
                    vec3 n, // normal
                    vec3 v, // surface point to camera
                    vec3 l, // surface point to light
                    out float nl,
                    out vec3 diff,
                    out vec3 spec);

GBufferInfo getGBuffer(vec2 screenpos);

void main()
{
    vec3 final_color = vec3(0);
    vec2 tc          = getScreenCoord(vary_fragcoord);
    vec3 pos         = getPosition(tc).xyz;
    GBufferInfo gb = getGBuffer(tc);

    vec3 n = gb.normal;

    vec3 diffuse = gb.albedo.rgb;
    vec4 spec    = gb.specular;

    // Common half vectors calcs
    vec3  lv = trans_center.xyz-pos;
    vec3  h, l, v = -normalize(pos);
    float nh, nl, nv, vh, lightDist;
    calcHalfVectors(lv, n, v, h, l, nh, nl, nv, vh, lightDist);

    if (lightDist >= size)
    {
        discard;
    }
    float dist = lightDist / size;
    float dist_atten = calcLegacyDistanceAttenuation(dist, falloff);

    // <FS:Firedodo> Ray-Traced Contact Shadow for Point Light
    float contact_factor = sampleLocalContactShadow(pos, n, l, lightDist);
    dist_atten *= contact_factor;
    // </FS:Firedodo>

    if (GET_GBUFFER_FLAG(gb.gbufferFlag, GBUFFER_FLAG_HAS_PBR))
    {
        vec3 colorEmissive = gb.emissive.rgb;
        vec3 orm = spec.rgb;
        float perceptualRoughness = orm.g;
        float metallic = orm.b;
        vec3 f0 = vec3(0.04);
        vec3 baseColor = diffuse.rgb;

        vec3 diffuseColor = baseColor.rgb*(vec3(1.0)-f0);
        diffuseColor *= 1.0 - metallic;

        vec3 specularColor = mix(f0, baseColor.rgb, metallic);

        vec3 intensity = dist_atten * color * 3.25; // Legacy attenuation, magic number to balance with legacy materials

        float nl = 0;
        vec3 diffPunc = vec3(0);
        vec3 specPunc = vec3(0);

        pbrPunctual(diffuseColor, specularColor, perceptualRoughness, metallic, n.xyz, v, normalize(lv), nl, diffPunc, specPunc);

        final_color += intensity* clamp(nl * (diffPunc + specPunc), vec3(0), vec3(10));
    }
    else
    {
        if (nl < 0.0)
        {
            discard;
        }
        diffuse = srgb_to_linear(diffuse);
        spec.rgb = srgb_to_linear(spec.rgb);

        float lit = nl * dist_atten;

        final_color = color.rgb*lit*diffuse;

        if (spec.a > 0.0)
        {
            lit = min(nl*6.0, 1.0) * dist_atten;

            float sa = nh;
            float fres = pow(1 - vh, 5) * 0.4+0.5;
            float gtdenom = 2 * nh;
            float gt = max(0,(min(gtdenom * nv / vh, gtdenom * nl / vh)));

            if (nh > 0.0)
            {
                float scol = fres*texture(lightFunc, vec2(nh, spec.a)).r*gt/(nh*nl);
                final_color += lit*scol*color.rgb*spec.rgb;
            }
        }

        if (dot(final_color, final_color) <= 0.0)
        {
            discard;
        }
    }
    float final_scale = 1.0;
    if (classic_mode > 0)
        final_scale = 0.9;
    frag_color.rgb = max(final_color * final_scale, vec3(0));
    frag_color.a = 0.0;
}
