/**
 * @file class3/deferred/softenLightF.glsl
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

/*[EXTRA_CODE_HERE]*/

#define FLT_MAX 3.402823466e+38

out vec4 frag_color;

const float M_PI = 3.14159265;

#if defined(HAS_SUN_SHADOW) || defined(HAS_SSAO)
uniform sampler2D lightMap;
#endif

uniform sampler2D     lightFunc;

uniform float blur_size;
uniform float blur_fidelity;

#if defined(HAS_SSAO)
uniform float ssao_irradiance_scale;
uniform float ssao_irradiance_max;
#endif

// Inputs
uniform vec4 clipPlane;
uniform mat3 env_mat;
uniform mat3  ssao_effect_mat;
uniform vec3 sun_dir;
uniform vec3 moon_dir;
uniform int  sun_up_factor;
uniform int classic_mode;

in vec2 vary_fragcoord;

uniform mat4 inv_proj;
uniform vec2 screen_res;

// <FS:Firedodo> Volumetric Light Shafts ("God Rays")
uniform mat4 projection_matrix;
uniform int volumetric_rays;
uniform float volumetric_density;
// </FS:Firedodo>

// <FS:Firedodo> Screen-Space Global Illumination (SSGI)
uniform sampler2D sceneMap;
uniform int use_ssgi;
uniform float ssgi_intensity;
uniform float ssgi_radius;
// </FS:Firedodo>

// <FS:Firedodo> Subsurface Scattering (SSS)
uniform int use_sss;
uniform float sss_skin_intensity;
uniform float sss_foliage_intensity;
// </FS:Firedodo>

// <FS:Firedodo> Next-Gen Lighting & Shading
uniform float ssgi_emissive_bounce;
uniform int use_specular_occlusion;
uniform mat4 inv_modelview;
uniform float time;
uniform int use_water_caustics;
uniform float water_caustics_intensity;
uniform int use_cloud_shadows;
uniform float cloud_shadow_strength;
uniform float cloud_scale;
uniform vec2 cloud_scroll;
uniform vec3 cloud_density;
// </FS:Firedodo>

vec4 getNorm(vec2 pos_screen);
vec4 getPositionWithDepth(vec2 pos_screen, float depth);

void calcAtmosphericVarsLinear(vec3 inPositionEye, vec3 norm, vec3 light_dir, out vec3 sunlit, out vec3 amblit, out vec3 atten, out vec3 additive);
vec3  atmosFragLightingLinear(vec3 l, vec3 additive, vec3 atten);
vec3  scaleSoftClipFragLinear(vec3 l);

// reflection probe interface
void sampleReflectionProbes(inout vec3 ambenv, inout vec3 glossenv,
    vec2 tc, vec3 pos, vec3 norm, float glossiness, bool transparent, vec3 amblit_linear);
void sampleReflectionProbesLegacy(inout vec3 ambenv, inout vec3 glossenv, inout vec3 legacyenv,
        vec2 tc, vec3 pos, vec3 norm, float glossiness, float envIntensity, bool transparent, vec3 amblit_linear);
void applyGlossEnv(inout vec3 color, vec3 glossenv, vec4 spec, vec3 pos, vec3 norm);
void applyLegacyEnv(inout vec3 color, vec3 legacyenv, vec4 spec, vec3 pos, vec3 norm, float envIntensity);
float getDepth(vec2 pos_screen);

vec3 linear_to_srgb(vec3 c);
vec3 srgb_to_linear(vec3 c);

uniform vec4 waterPlane;
uniform int camera_underwater;

uniform int cube_snapshot;

uniform float sky_hdr_scale;

void calcHalfVectors(vec3 lv, vec3 n, vec3 v, out vec3 h, out vec3 l, out float nh, out float nl, out float nv, out float vh, out float lightDist);
void calcDiffuseSpecular(vec3 baseColor, float metallic, inout vec3 diffuseColor, inout vec3 specularColor);

vec3 pbrBaseLight(vec3 diffuseColor,
                  vec3 specularColor,
                  float metallic,
                  vec3 pos,
                  vec3 norm,
                  float perceptualRoughness,
                  vec3 light_dir,
                  vec3 sunlit,
                  float scol,
                  vec3 radiance,
                  vec3 irradiance,
                  vec3 colorEmissive,
                  float ao,
                  vec3 additive,
                  vec3 atten);

GBufferInfo getGBuffer(vec2 screenpos);
vec3 clampHDRRange(vec3 color);

void adjustIrradiance(inout vec3 irradiance, float ambocc)
{
    // use sky settings ambient or irradiance map sample, whichever is brighter
    //irradiance = max(amblit_linear, irradiance);

#if defined(HAS_SSAO)
    irradiance = mix(ssao_effect_mat * min(irradiance.rgb*ssao_irradiance_scale, vec3(ssao_irradiance_max)), irradiance.rgb, ambocc);
#endif
}

// <FS:Firedodo> Volumetric Light Shafts ("God Rays" / Volumetric Atmospheric Scattering)
vec3 calcVolumetricLightShafts(vec2 tc, vec4 pos, float depth, vec3 light_dir, vec3 sunlit_color)
{
    if (volumetric_rays == 0 || volumetric_density <= 0.001)
    {
        return vec3(0.0);
    }

    // Skip if camera is above water but target surface is deep underwater (caustics handle underwater surfaces)
    if (camera_underwater == 0 && (dot(pos.xyz, waterPlane.xyz) + waterPlane.w < -0.05))
    {
        return vec3(0.0);
    }

    // Light source must be in front of camera plane (light_dir.z < 0 in eye space)
    if (light_dir.z >= -0.02)
    {
        return vec3(0.0);
    }

    // Project light direction to screen coordinates
    vec4 sun_clip = projection_matrix * vec4(light_dir * 1000.0, 1.0);
    if (sun_clip.w <= 0.0)
    {
        return vec3(0.0);
    }

    vec2 sun_screen = (sun_clip.xy / sun_clip.w) * 0.5 + 0.5;

    // Fade out as sun approaches camera edge / behind camera
    float sun_facing = clamp(-light_dir.z / 0.18, 0.0, 1.0);

    // Fade out if sun is too far off-screen
    vec2 clamped_sun = clamp(sun_screen, vec2(-0.35), vec2(1.35));
    float offscreen_dist = length(sun_screen - clamped_sun);
    float offscreen_fade = clamp(1.0 - offscreen_dist * 2.8, 0.0, 1.0);
    float total_visibility = sun_facing * offscreen_fade;

    if (total_visibility <= 0.001)
    {
        return vec3(0.0);
    }

    // Mie forward scattering phase function
    vec3 view_dir = normalize(pos.xyz);
    float cos_theta = dot(-view_dir, light_dir);
    const float g = 0.68;
    const float g2 = 0.4624;
    float denom = 1.0 + g2 - 2.0 * g * max(cos_theta, 0.0);
    float mie_phase = (1.0 - g2) / (4.0 * M_PI * pow(denom, 1.5));
    mie_phase *= (4.0 * M_PI * pow(1.0 - g, 3.0) / (1.0 - g2)) * 1.35;

    // Radial raymarching from current pixel towards projected sun position
    vec2 to_sun = sun_screen - tc;
    float dist_to_sun = length(to_sun);
    if (dist_to_sun < 0.0001)
    {
        return vec3(0.0);
    }

    // Deterministic 4x4 Bayer pattern for crawl-free, temporally stable light shafts
    ivec2 pixel_coord = ivec2(tc * screen_res);
    int bayer_val = ((pixel_coord.x & 3) ^ ((pixel_coord.y & 3) * 2));
    float noise = float(bayer_val) * (1.0 / 8.0);

    float accum = 0.0;
    float illumination_decay = 1.0;
    const float decay = 0.935;
    const float step_weight = 0.0625; // 1.0 / 16.0

    const int NUM_STEPS = 16;
    for (int i = 0; i < NUM_STEPS; ++i)
    {
        float t = (float(i) + noise) * (1.0 / float(NUM_STEPS));
        vec2 sample_uv = tc + to_sun * t;

        float sample_occ = 0.0;
        if (sample_uv.x >= 0.0 && sample_uv.x <= 1.0 && sample_uv.y >= 0.0 && sample_uv.y <= 1.0)
        {
            float s_depth = getDepth(sample_uv);
            if (s_depth >= 0.9999)
            {
                sample_occ = 1.0;
            }
            else if (camera_underwater != 0)
            {
                // Underwater: unoccluded if depth is at or above water surface
                vec3 s_pos = getPositionWithDepth(sample_uv, s_depth).xyz;
                float s_water = dot(s_pos, waterPlane.xyz) + waterPlane.w;
                sample_occ = (s_water >= -0.15) ? 1.0 : 0.0;
            }
        }
        else
        {
            // Off-screen sky
            sample_occ = offscreen_fade;
        }

        // Solar aureole (circumsolar brightness falloff)
        float s_dist = length(sample_uv - sun_screen);
        float aureole = 1.0 / (1.0 + s_dist * 9.0);

        accum += sample_occ * aureole * illumination_decay * step_weight;
        illumination_decay *= decay;
    }

    // Depth-based distance attenuation: objects right in front of camera receive less fog
    float depth_scale = clamp(-pos.z / 8.0, 0.2, 1.0);
    if (depth >= 0.9999)
    {
        depth_scale = 1.0;
    }

    vec3 beam_color = sunlit_color;
    if (camera_underwater != 0)
    {
        // Underwater spectral absorption: red light is rapidly absorbed, transmitting vibrant teal/cyan shafts
        beam_color = sunlit_color * vec3(0.20, 0.75, 1.05) * 1.35;
        depth_scale *= exp(-clamp(-pos.z / 25.0, 0.0, 2.0));
    }

    // Soft saturation curve to prevent blowout
    accum = (1.0 - exp(-accum * 2.5));

    float intensity = accum * mie_phase * total_visibility * depth_scale * volumetric_density * 0.45;
    return beam_color * intensity;
}
// </FS:Firedodo>

// <FS:Firedodo> Screen-Space Global Illumination (SSGI) - Indirect Diffuse Bounce Light
vec3 calcSSGI(vec2 tc, vec4 pos, vec3 norm, float depth)
{
    if (use_ssgi == 0 || ssgi_intensity <= 0.001)
    {
        return vec3(0.0);
    }

    // Don't compute SSGI for sky or distant geometry
    if (depth >= 0.9999 || -pos.z > 65.0)
    {
        return vec3(0.0);
    }

    // Smooth distance fade approaching 65m
    float distance_fade = clamp((65.0 - (-pos.z)) * 0.05, 0.0, 1.0);

    // Project world search radius to screen space
    float proj_scale = projection_matrix[1][1] * 0.5;
    float screen_radius = clamp((ssgi_radius * proj_scale) / (-pos.z), 0.008, 0.20);

    // Deterministic 4x4 Bayer pattern for artifact-free, flicker-free SSGI reconstruction
    ivec2 pixel_coord = ivec2(tc * screen_res);
    int bayer_val = ((pixel_coord.x & 3) ^ ((pixel_coord.y & 3) * 2));
    float bayer_noise = float(bayer_val) * (1.0 / 8.0);
    float angle_offset = bayer_noise * 3.14159265;

    vec3 accum_bounce = vec3(0.0);
    float accum_weight = 0.0;

    const int NUM_DIRS = 5;
    const int NUM_STEPS = 3;
    const float step_base = 1.0 / float(NUM_STEPS);

    for (int d = 0; d < NUM_DIRS; ++d)
    {
        float angle = angle_offset + float(d) * (6.2831853 / float(NUM_DIRS));
        vec2 dir = vec2(cos(angle), sin(angle));

        for (int s = 1; s <= NUM_STEPS; ++s)
        {
            float t = (float(s) - 0.5) * step_base;
            t = clamp(t, 0.05, 1.0);
            float r = pow(t, 1.35) * screen_radius;

            vec2 sample_uv = tc + dir * r;
            if (sample_uv.x < 0.001 || sample_uv.x > 0.999 || sample_uv.y < 0.001 || sample_uv.y > 0.999)
            {
                continue;
            }

            float s_depth = getDepth(sample_uv);
            if (s_depth >= 0.9999)
            {
                continue; // Skip open sky
            }

            vec3 sample_pos = getPositionWithDepth(sample_uv, s_depth).xyz;
            vec3 v_diff = sample_pos - pos.xyz;
            float dist = length(v_diff);

            // Minimum distance prevents localized close-up energy blowout
            if (dist < 0.15 || dist > ssgi_radius)
            {
                continue;
            }

            vec3 L = v_diff / dist;

            // Receiver cosine factor (Lambertian reception from hemisphere)
            float NdotL = dot(norm, L);
            if (NdotL <= 0.05)
            {
                continue; // Behind receiver tangent plane
            }

            // Emitter normal factor: light bounces from front-facing surfaces towards receiver
            vec3 s_norm = getNorm(sample_uv).xyz;
            float emit_factor = dot(s_norm, -L);
            if (emit_factor <= 0.05)
            {
                continue; // Emitter surface facing away
            }

            // Reject same-surface self-bounce (e.g. flat wall bouncing onto itself)
            float surface_alignment = dot(norm, s_norm);
            if (surface_alignment > 0.70 && abs(NdotL) < 0.35)
            {
                continue;
            }

            // Smooth physical distance falloff W(d) = (1 - (d/R)^2)^2 / (1 + 2.0*d^2)
            float d_norm = dist / ssgi_radius;
            float falloff = (1.0 - d_norm * d_norm);
            falloff = (falloff * falloff) / (1.0 + 2.0 * dist * dist);

            // Screen-space thickness / visibility test
            float delta_z = pos.z - sample_pos.z;
            float thickness_fade = clamp(1.0 - max(-delta_z - 0.5, 0.0) / 1.5, 0.0, 1.0);

            // Screen edge fade to avoid abrupt boundary transitions
            vec2 edge = clamp(min(sample_uv, 1.0 - sample_uv) * 10.0, 0.0, 1.0);
            float edge_fade = edge.x * edge.y;

            float sample_weight = NdotL * clamp(emit_factor, 0.0, 1.0) * falloff * thickness_fade * edge_fade;

            // Sample scene radiance from previous frame's lit scene
            vec3 rad = texture(sceneMap, sample_uv).rgb;

            // Reinhard luminance compression strictly bounds sampled radiance into [0, 1)
            // Eliminates temporal runaway / infinite feedback loop explosion!
            float lum = dot(rad, vec3(0.2126, 0.7152, 0.0722));
            vec3 compressed_rad = rad / (1.0 + 0.85 * lum);

            // <FS:Firedodo> Emissive Neon Glow Bounce: Allow vibrant emissive surfaces to radiate colored light
            float max_c = max(max(rad.r, rad.g), rad.b);
            float min_c = min(min(rad.r, rad.g), rad.b);
            float sat = (max_c > 0.001) ? (max_c - min_c) / max_c : 0.0;
            float emissive_factor = smoothstep(0.7, 2.2, lum) + smoothstep(0.35, 0.85, sat) * smoothstep(0.4, 1.4, lum);
            vec3 emissive_boost = rad * clamp(emissive_factor * ssgi_emissive_bounce * 0.75, 0.0, 2.0);

            accum_bounce += (compressed_rad + emissive_boost) * sample_weight;
            accum_weight += sample_weight;
        }
    }

    if (accum_weight <= 0.0001)
    {
        return vec3(0.0);
    }

    // Normalize incoming radiance and apply geometric coverage form factor
    float coverage = min(accum_weight * 1.5, 1.0);
    vec3 bounce_irradiance = (accum_bounce / accum_weight) * coverage;

    // Soft energy clamp prevents runaway while allowing rich, visible indirect bounce
    bounce_irradiance = clamp(bounce_irradiance, vec3(0.0), vec3(0.85 + 0.65 * clamp(ssgi_emissive_bounce, 0.0, 2.0)));

    return bounce_irradiance * (ssgi_intensity * 0.90) * distance_fade;
}
// </FS:Firedodo>

// <FS:Firedodo> Subsurface Scattering (SSS) - Translucent Backscatter & Skin Softening
vec3 calcSubsurfaceScattering(vec3 diffuseColor, vec3 norm, vec3 v, vec3 light_dir, vec3 sunlit_linear, float scol, float metallic, float roughness)
{
    if (use_sss == 0 || (sss_skin_intensity <= 0.001 && sss_foliage_intensity <= 0.001))
    {
        return vec3(0.0);
    }

    // Metals do not have subsurface scattering
    float non_metal = clamp(1.0 - metallic * 4.0, 0.0, 1.0);
    if (non_metal <= 0.01)
    {
        return vec3(0.0);
    }

    float r = diffuseColor.r;
    float g = diffuseColor.g;
    float b = diffuseColor.b;

    // 1. Human Skin Classification:
    // Physical skin chromatic signature across all human ethnicities:
    // - Non-metal
    // - Skin roughness is moderate (0.25 to 0.70). High roughness (> 0.76) indicates stone, concrete, plaster, fabric.
    // - Skin has distinct red/hemoglobin saturation: (r - b) / max(r, 0.01) > 0.15
    // - Not pure white/gray (walls, paper, concrete)
    float max_c = max(r, max(g, b));
    float min_c = min(r, min(g, b));
    float saturation = (max_c - min_c) / max(max_c, 0.001);

    // Roughness gate: exclude very rough materials (concrete, stucco, drywall, asphalt)
    float roughness_factor = clamp((0.85 - roughness) / 0.20, 0.0, 1.0);

    // Chromaticity: R > G > B with natural saturation across diverse human skin tones
    float is_skin_r_gt_g = clamp((r - g - 0.015) / 0.03, 0.0, 1.0);
    float is_skin_g_gt_b = clamp((g - b - 0.010) / 0.02, 0.0, 1.0);
    float is_skin_sat    = clamp((saturation - 0.08) / 0.10, 0.0, 1.0);
    // Exclude blown out / bright neutral walls (r > 0.92 with low sat)
    float not_bright_wall = clamp((0.92 - max_c) / 0.10 + is_skin_sat, 0.0, 1.0);

    float skin_weight = is_skin_r_gt_g * is_skin_g_gt_b * is_skin_sat * not_bright_wall * roughness_factor * non_metal;

    // 2. Foliage Classification:
    // G is distinctly dominant over R and B (leaves, grass, plant petals)
    float is_foliage_g_gt_r = clamp((g - r * 1.10) / 0.05, 0.0, 1.0);
    float is_foliage_g_gt_b = clamp((g - b * 1.20) / 0.05, 0.0, 1.0);
    float foliage_weight = is_foliage_g_gt_r * is_foliage_g_gt_b * non_metal;

    // Foliage takes priority over skin if strong green is present
    skin_weight = clamp(skin_weight - foliage_weight * 2.0, 0.0, 1.0);

    if (skin_weight <= 0.01 && foliage_weight <= 0.01)
    {
        return vec3(0.0);
    }

    vec3 sss_result = vec3(0.0);
    float NdotL = dot(norm, light_dir);
    float NdotV = clamp(dot(norm, v), 0.0, 1.0);

    // -------------------------------------------------------------
    // SKIN SUBSURFACE SCATTERING:
    // -------------------------------------------------------------
    if (skin_weight > 0.01 && sss_skin_intensity > 0.001)
    {
        // Natural warm flesh tone tint (subtle, physical hemoglobin absorption)
        const vec3 skin_absorb_tint = vec3(1.0, 0.65, 0.45);

        // A. Dermal Shadow Terminator Softening:
        // Soft creamy feathering of the sharp shadow boundary across facial contours
        float wrap = 0.35;
        float wrapped_diff = max(0.0, (NdotL + wrap) / (1.0 + wrap));
        float direct_diff  = max(0.0, NdotL);
        float terminator_band = max(0.0, wrapped_diff - direct_diff);
        float shadow_support = mix(0.35, 1.0, scol);
        vec3 skin_terminator = terminator_band * skin_absorb_tint * diffuseColor * sunlit_linear * shadow_support * 0.75;

        // B. Translucent Backscattering (motljus genom öron, näsvingar, fingrar):
        // Grazing silhouette angles and thin cartilage profiles receive backscatter
        float rim = pow(1.0 - NdotV, 1.8);

        vec3 h_trans = normalize(light_dir + norm * 0.35);
        float trans_dot = clamp(dot(v, -h_trans), 0.0, 1.0);
        float backscatter = pow(trans_dot, 3.2) * rim * 0.75;
        float back_facing = clamp((0.30 - NdotL) / 0.60, 0.0, 1.0);
        vec3 skin_backscatter = backscatter * back_facing * skin_absorb_tint * diffuseColor * sunlit_linear * 0.55;

        sss_result += (skin_terminator + skin_backscatter) * (skin_weight * sss_skin_intensity);
    }

    // -------------------------------------------------------------
    // FOLIAGE SUBSURFACE SCATTERING:
    // -------------------------------------------------------------
    if (foliage_weight > 0.01 && sss_foliage_intensity > 0.001)
    {
        // Chlorophyll transmission spectrum
        const vec3 foliage_absorb_tint = vec3(0.45, 0.90, 0.25);

        // Forward scatter through thin leaf membranes
        vec3 h_leaf = normalize(light_dir + norm * 0.25);
        float f_trans_dot = clamp(dot(v, -h_leaf), 0.0, 1.0);
        float f_backscatter = pow(f_trans_dot, 3.5) * 0.85;
        float f_wrap = max(0.0, (-NdotL + 0.30) / 1.30);
        float f_back_facing = clamp((0.30 - NdotL) / 0.60, 0.0, 1.0);

        vec3 foliage_transmission = (f_backscatter + f_wrap * 0.5) * f_back_facing * foliage_absorb_tint * diffuseColor * sunlit_linear * 0.70;
        sss_result += foliage_transmission * (foliage_weight * sss_foliage_intensity);
    }

    return sss_result;
}
// </FS:Firedodo>

// <FS:Firedodo> Underwater & Shoreline Optical Caustics (Voronoi Cellular Web Model)
// Replaces 1D trigonometric ridges ("worms") with true 2D Voronoi F2 - F1 cellular loops;
// Creates an interconnected honeycomb net of focused sunlight with dark centers and bright nodal vertices.
vec2 causticHash2(vec2 p)
{
    p = vec2(dot(p, vec2(127.1, 311.7)), dot(p, vec2(269.5, 183.3)));
    return fract(sin(p) * 43758.5453123);
}

float evalVoronoiCell(vec2 uv, float t)
{
    vec2 p = uv;
    vec2 ip = floor(p);
    vec2 fp = fract(p);

    float d1 = 8.0;
    float d2 = 8.0;

    for (int j = -1; j <= 1; ++j)
    {
        for (int i = -1; i <= 1; ++i)
        {
            vec2 g = vec2(float(i), float(j));
            vec2 h = causticHash2(ip + g);
            // Smooth harmonic orbital animation of wave nodes in place (no linear drift):
            vec2 pos = g + 0.5 + 0.32 * sin(t * 1.3 + h * 6.2831853);
            vec2 diff = pos - fp;
            float d = dot(diff, diff);

            if (d < d1)
            {
                d2 = d1;
                d1 = d;
            }
            else if (d < d2)
            {
                d2 = d;
            }
        }
    }

    // Distance to cell boundary (F2 - F1):
    // 0.0 at cell boundary (where adjacent wave crests converge into sharp ribbons)
    // High at cell center (interior water region)
    float boundary = sqrt(d2) - sqrt(d1);

    // Soft, natural ribbon falloff along cell walls (honeycomb network):
    float cusp = clamp(1.0 - boundary * 3.2, 0.0, 1.0);
    return pow(cusp, 2.5);
}

float evalCausticWave(vec2 p, float t)
{
    // Layer 1: Macro wave cells (~1.2m cell diameter on seabed)
    float c1 = evalVoronoiCell(p * 0.85, t * 0.9);

    // Layer 2: Fine ripple network (~0.5m cell diameter, slightly faster)
    float c2 = evalVoronoiCell(p * 1.8 + vec2(1.7, 3.1), t * 1.3);

    // Balanced cellular web: natural shimmering lines without harsh blowout
    return c1 * 0.60 + c2 * 0.22;
}

vec3 calcWaterCaustics(vec3 pos, vec3 norm, float depth, vec3 sun_color, vec3 albedo, float scol, vec3 eye_light_dir)
{
    if (use_water_caustics == 0 || water_caustics_intensity <= 0.001 || depth >= 0.9999)
    {
        return vec3(0.0);
    }

    // Signed distance to water plane (negative when underwater)
    float water_dist = dot(pos.xyz, waterPlane.xyz) + waterPlane.w;
    if (water_dist >= 0.02)
    {
        return vec3(0.0); // Above water surface
    }

    float water_depth = -water_dist;

    // Visibility gate when viewing from ABOVE water vs submerged UNDERWATER:
    // When camera is above water (camera_underwater == 0):
    // 1. Confine to shallow waters (swimming pools, shoreline, reefs up to 7m) with soft fade
    // 2. Maximum intensity is scaled to a natural 45% so it shimmers clearly without blowout
    float view_attenuation = 0.85;
    if (camera_underwater == 0)
    {
        if (water_depth > 7.0)
        {
            return vec3(0.0); // Shut off for deep abyssal seabed
        }
        view_attenuation = smoothstep(7.0, 0.20, water_depth) * 0.45;
    }

    // Transform eye-space pos, normal, and light direction to world coordinates
    vec3 world_pos = (inv_modelview * vec4(pos.xyz, 1.0)).xyz;
    vec3 world_norm = normalize((inv_modelview * vec4(norm.xyz, 0.0)).xyz);
    vec3 world_light = normalize((inv_modelview * vec4(eye_light_dir.xyz, 0.0)).xyz);

    // 1. Snell's Law Refraction at the water surface:
    // Incident sunlight enters water (n1 = 1.0, n2 = 1.333), bending towards downward vertical (0, 0, -1)
    // Water surface normal facing the atmosphere is (0, 0, 1)
    vec3 sun_ray = -world_light;
    vec3 refr_ray = refract(sun_ray, vec3(0.0, 0.0, 1.0), 1.0 / 1.333);
    if (length(refr_ray) < 0.1 || refr_ray.z >= -0.05)
    {
        refr_ray = vec3(0.0, 0.0, -1.0);
    }

    // Project along refracted sun vector to find the surface entry point:
    vec2 surface_uv = world_pos.xy - water_depth * (refr_ray.xy / max(0.18, -refr_ray.z));

    // 2. Lambertian diffuse reflectance: Ir = Rb * Ii * cos(theta)
    // Up-facing and sun-facing seabed surfaces catch the refracting rays:
    float NdotL = clamp(dot(world_norm, -refr_ray), 0.0, 1.0);
    float up_factor = clamp(world_norm.z, 0.0, 1.0);
    float cos_theta = mix(up_factor, NdotL, 0.65);
    if (cos_theta <= 0.01)
    {
        return vec3(0.0); // Facing away from refracted sun (shade/overhang)
    }

    // 3. Two-Way Beer-Lambert Spectral Extinction: Ir = I0 * exp(-2*k*d) * Rb
    // Red wavelengths are absorbed within meters, green moderately, blue penetrates deeply
    const vec3 k_extinction = vec3(0.28, 0.08, 0.035);
    vec3 beer_lambert = exp(-2.0 * k_extinction * water_depth);

    // Smooth shoreline boundary transition (no abrupt seam at water edge)
    float shoreline_fade = smoothstep(0.0, 0.08, water_depth);

    // 4. In-place undulating wave refractive sunbeams breaking up across bottom:
    float t = time;

    // Prismatic chromatic dispersion (refractive index varies with wavelength: n_red < n_green < n_blue)
    const float disp = 0.012;
    float r = evalCausticWave(surface_uv - vec2(disp, disp * 0.5), t);
    float g = evalCausticWave(surface_uv, t);
    float b = evalCausticWave(surface_uv + vec2(disp, disp * 0.5), t);
    vec3 caustic_dispersion = vec3(r, g, b);

    // 5. Diffuse seabed reflectance:
    // Modulate strictly with terrain/object surface albedo (sand, rock, vegetation, skin)
    // so caustics naturally illuminate the true bottom textures without milky wash
    float shadow_mod = clamp(scol * 1.25, 0.0, 1.0);
    vec3 caustic_light = sun_color * albedo * cos_theta * beer_lambert * shoreline_fade * shadow_mod * water_caustics_intensity * view_attenuation;

    return caustic_light * caustic_dispersion;
}

// <FS:Firedodo> Dynamic Cloud Shadows on Terrain, Water & Objects
float cloudHash21(vec2 p)
{
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float cloudSmoothNoise2d(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);

    float a = cloudHash21(i + vec2(0.0, 0.0));
    float b = cloudHash21(i + vec2(1.0, 0.0));
    float c = cloudHash21(i + vec2(0.0, 1.0));
    float d = cloudHash21(i + vec2(1.0, 1.0));

    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float evalCloudFbm(vec2 uv)
{
    // 3-octave Fractional Brownian Motion for billowing cumulus shapes
    float f = 0.0;
    f += 0.5333 * cloudSmoothNoise2d(uv);
    uv = uv * 2.05 + vec2(1.7, 9.2);
    f += 0.2667 * cloudSmoothNoise2d(uv);
    uv = uv * 2.03 + vec2(8.3, 2.8);
    f += 0.1333 * cloudSmoothNoise2d(uv);
    uv = uv * 2.02 + vec2(3.1, 5.4);
    f += 0.0667 * cloudSmoothNoise2d(uv);
    return f;
}

float calcCloudShadow(vec3 world_pos, vec3 world_light)
{
    if (use_cloud_shadows == 0 || cloud_shadow_strength <= 0.001)
    {
        return 1.0;
    }

    // Nominal cloud layer altitude above terrain
    const float cloud_altitude = 280.0;

    // Project ray along sunlight direction upward to the cloud layer
    float denom = max(0.12, abs(world_light.z));
    float dist_to_clouds = max(0.0, cloud_altitude - world_pos.z);
    vec2 cloud_proj_offset = (world_light.xy / denom) * dist_to_clouds;

    // Calculate world-space cloud coordinates with wind drift
    float inv_scale = 0.0012 / max(0.15, cloud_scale);
    vec2 cloud_uv = (world_pos.xy + cloud_proj_offset) * inv_scale + cloud_scroll;

    // Evaluate procedural billowing cloud coverage
    float noise = evalCloudFbm(cloud_uv);

    // Density modulation matching EEP cloud coverage
    float coverage = clamp(cloud_shadow_strength * 0.85, 0.05, 0.90);
    float threshold = 0.72 - coverage * 0.45;

    // Soft penumbra boundary for realistic cumulus shadow edges
    float cloud_mask = smoothstep(threshold - 0.18, threshold + 0.18, noise);

    // Attenuation factor: drops direct sunlight under cloud cover (never pure pitch black)
    float max_darkness = clamp(cloud_shadow_strength * 0.75, 0.0, 0.80);
    return 1.0 - cloud_mask * max_darkness;
}
// </FS:Firedodo>

void main()
{
    vec2  tc           = vary_fragcoord.xy;
    float depth        = getDepth(tc.xy);
    vec4  pos          = getPositionWithDepth(tc, depth);

    GBufferInfo gb = getGBuffer(tc);

    vec3 colorEmissive = gb.emissive.rgb;
    float envIntensity = gb.envIntensity;
    vec3  light_dir   = (sun_up_factor == 1) ? sun_dir : moon_dir;

    vec4 baseColor     = gb.albedo;
    vec4 spec        = gb.specular; // NOTE: PBR linear Emissive

#if defined(HAS_SUN_SHADOW) || defined(HAS_SSAO)
    vec2 scol_ambocc = texture(lightMap, vary_fragcoord.xy).rg;
#endif

#if defined(HAS_SUN_SHADOW)
    float scol       = max(scol_ambocc.r, baseColor.a);
#else
    float scol = 1.0;
#endif
#if defined(HAS_SSAO)
    float ambocc     = scol_ambocc.g;
#else
    float ambocc = 1.0;
#endif

    // <FS:Firedodo> Dynamic Cloud Shadows on Ground, Water & Objects
    if (use_cloud_shadows != 0 && cloud_shadow_strength > 0.001 && depth < 0.9999)
    {
        vec3 world_pos = (inv_modelview * vec4(pos.xyz, 1.0)).xyz;
        vec3 world_light = normalize((inv_modelview * vec4(light_dir.xyz, 0.0)).xyz);
        float cloud_shadow_factor = calcCloudShadow(world_pos, world_light);
        scol *= cloud_shadow_factor;
    }
    // </FS:Firedodo>

    vec3  color = vec3(0);
    float bloom = 0.0;

    vec3 sunlit;
    vec3 amblit;
    vec3 additive;
    vec3 atten;

    calcAtmosphericVarsLinear(pos.xyz, gb.normal, light_dir, sunlit, amblit, additive, atten);

    if (classic_mode > 0)
        sunlit *= 1.35;

    vec3 sunlit_linear = sunlit;
    vec3 amblit_linear = amblit;

    // <FS:Firedodo> Physically-Based Beer-Lambert Water Depth Attenuation
    // Model: Ir = I0 * exp(-2*k*d) * Rb
    // When underwater, direct sunlight is attenuated by two-way water absorption
    float water_dist_eye = dot(pos.xyz, waterPlane.xyz) + waterPlane.w;
    if (water_dist_eye < 0.0)
    {
        float water_depth_val = -water_dist_eye;
        const vec3 k_extinction = vec3(0.28, 0.08, 0.035);
        vec3 beer_lambert = exp(-2.0 * k_extinction * water_depth_val);
        sunlit_linear *= beer_lambert;
    }
    // </FS:Firedodo>

    vec3  radiance  = vec3(0);

    // <FS:Firedodo> SSGI: Screen-Space Global Illumination
    vec3 ssgi_bounce = calcSSGI(tc, pos, gb.normal, depth);
    // </FS:Firedodo>

    if (GET_GBUFFER_FLAG(gb.gbufferFlag, GBUFFER_FLAG_HAS_PBR))
    {
        vec3 orm = spec.rgb;
        float perceptualRoughness = orm.g;
        float metallic = orm.b;
        float ao = orm.r;

        vec3  irradiance = amblit_linear;

        // PBR IBL
        float gloss      = 1.0 - perceptualRoughness;

        sampleReflectionProbes(irradiance, radiance, tc, pos.xyz, gb.normal, gloss, false, amblit_linear);

        adjustIrradiance(irradiance, ambocc);

        // <FS:Firedodo> Interior Skylight Leak Prevention for PBR
        // In enclosed interiors (deep shadow and strong occlusion), desaturate and scale down outdoor sky leakage
        if (scol < 0.05 && ambocc < 0.85)
        {
            float interior_weight = (1.0 - scol * 20.0) * (1.0 - ambocc);
            float lum = dot(irradiance, vec3(0.2126, 0.7152, 0.0722));
            vec3 neutral_ambient = vec3(lum * 0.75);
            irradiance = mix(irradiance, neutral_ambient, clamp(interior_weight * 0.70, 0.0, 0.80));
        }
        // </FS:Firedodo>

        irradiance += ssgi_bounce;

        // <FS:Firedodo> Physically-Based Specular Occlusion for PBR (Lagarde / Jimenez)
        if (use_specular_occlusion != 0)
        {
            float NdotV = clamp(abs(dot(gb.normal, -normalize(pos.xyz))), 0.001, 1.0);
            float safe_ao = clamp(min(ao, ambocc), 0.0, 1.0);
            float raw_so = clamp(pow(NdotV + safe_ao, 2.0) - 1.0 + safe_ao, 0.0, 1.0);
            // On smooth/glossy surfaces, ensure reflections are not abruptly killed by AO noise
            float spec_occ = mix(raw_so, 1.0, clamp((1.0 - perceptualRoughness) * 0.75, 0.0, 0.85));
            radiance *= spec_occ;
        }
        // </FS:Firedodo>

        vec3 diffuseColor;
        vec3 specularColor;
        calcDiffuseSpecular(baseColor.rgb, metallic, diffuseColor, specularColor);

        vec3 v = -normalize(pos.xyz);
        color = pbrBaseLight(diffuseColor, specularColor, metallic, v, gb.normal, perceptualRoughness, light_dir, sunlit_linear, scol, radiance, irradiance, colorEmissive, ao, additive, atten);

        // <FS:Firedodo> Subsurface Scattering (SSS) for PBR
        vec3 sss = calcSubsurfaceScattering(diffuseColor, gb.normal, v, light_dir, sunlit_linear, scol, metallic, perceptualRoughness);
        color.rgb += sss;
        // </FS:Firedodo>
    }
    else if (GET_GBUFFER_FLAG(gb.gbufferFlag, GBUFFER_FLAG_HAS_HDRI))
    {
        // actual HDRI sky, just copy color value
        color = colorEmissive.rgb;
    }
    else if (GET_GBUFFER_FLAG(gb.gbufferFlag, GBUFFER_FLAG_SKIP_ATMOS))
    {
        //should only be true of WL sky, port over base color value and scale for fake HDR
#if defined(HAS_EMISSIVE)
        color = colorEmissive.rgb;
#else
        color = baseColor.rgb;
#endif
        color = srgb_to_linear(color);
        color *= sky_hdr_scale;
    }
    else
    {
        // legacy shaders are still writng sRGB to gbuffer
        baseColor.rgb = srgb_to_linear(baseColor.rgb);

        spec.rgb = srgb_to_linear(spec.rgb);

        float da          = clamp(dot(gb.normal, light_dir.xyz), 0.0, 1.0);

        vec3 irradiance = amblit;
        vec3 glossenv = vec3(0);
        vec3 legacyenv = vec3(0);

        sampleReflectionProbesLegacy(irradiance, glossenv, legacyenv, tc, pos.xyz, gb.normal, spec.a, envIntensity, false, amblit_linear);

        adjustIrradiance(irradiance, ambocc);

        // <FS:Firedodo> Interior Skylight Leak Prevention for Legacy
        if (scol < 0.05 && ambocc < 0.85)
        {
            float interior_weight = (1.0 - scol * 20.0) * (1.0 - ambocc);
            float lum = dot(irradiance, vec3(0.2126, 0.7152, 0.0722));
            vec3 neutral_ambient = vec3(lum * 0.75);
            irradiance = mix(irradiance, neutral_ambient, clamp(interior_weight * 0.70, 0.0, 0.80));
        }
        // </FS:Firedodo>

        irradiance += ssgi_bounce;

        // <FS:Firedodo> Physically-Based Specular Occlusion for Legacy
        if (use_specular_occlusion != 0)
        {
            float NdotV = clamp(abs(dot(gb.normal, -normalize(pos.xyz))), 0.001, 1.0);
            float safe_ao = clamp(ambocc, 0.0, 1.0);
            float raw_so = clamp(pow(NdotV + safe_ao, 2.0) - 1.0 + safe_ao, 0.0, 1.0);
            float spec_occ = mix(raw_so, 1.0, 0.25);
            glossenv *= spec_occ;
            legacyenv *= spec_occ;
        }
        // </FS:Firedodo>

        // apply lambertian IBL only (see pbrIbl)
        color.rgb = irradiance;

        if (classic_mode > 0)
        {
            da = pow(da,1.2);
            vec3 sun_contrib = vec3(min(da, scol));

            color.rgb = srgb_to_linear(color.rgb * 0.9 + (linear_to_srgb(sun_contrib) * sunlit_linear * 0.7));
            sunlit_linear = srgb_to_linear(sunlit_linear);
        }
        else
        {
            vec3 sun_contrib = min(da, scol) * sunlit_linear;
            color.rgb += sun_contrib;
        }

        color.rgb *= baseColor.rgb;

        vec3 refnormpersp = reflect(pos.xyz, gb.normal);

        if (spec.a > 0.0)
        {
            vec3  lv = light_dir.xyz;
            vec3  h, l, v = -normalize(pos.xyz);
            float nh, nl, nv, vh, lightDist;
            vec3 n = gb.normal;
            calcHalfVectors(lv, n, v, h, l, nh, nl, nv, vh, lightDist);

            if (nl > 0.0 && nh > 0.0)
            {
                float lit = min(nl*6.0, 1.0);

                float sa = nh;
                float fres = pow(1 - vh, 5) * 0.4+0.5;
                float gtdenom = 2 * nh;
                float gt = max(0,(min(gtdenom * nv / vh, gtdenom * nl / vh)));

                scol *= fres*texture(lightFunc, vec2(nh, spec.a)).r*gt/(nh*nl);
                color.rgb += lit*scol*sunlit_linear.rgb*spec.rgb;
            }

            // add radiance map
            applyGlossEnv(color, glossenv, spec, pos.xyz, gb.normal);

        }

        color.rgb = mix(color.rgb, baseColor.rgb, baseColor.a);

        if (envIntensity > 0.0)
        {  // add environment map
            applyLegacyEnv(color, legacyenv, spec, pos.xyz, gb.normal, envIntensity);
        }

        // <FS:Firedodo> Subsurface Scattering (SSS) for Legacy
        vec3 v_leg = -normalize(pos.xyz);
        vec3 sss_leg = calcSubsurfaceScattering(baseColor.rgb, gb.normal, v_leg, light_dir, sunlit_linear, scol, 0.0, 0.5);
        color.rgb += sss_leg;
        // </FS:Firedodo>
   }

    //color.r = classic_mode > 0 ? 1.0 : 0.0;
    float final_scale = 1;
    if (classic_mode > 0)
        final_scale = 1.1;

    // <FS:Firedodo> Volumetric Light Shafts ("God Rays")
    vec3 volumetric_shafts = calcVolumetricLightShafts(tc, pos, depth, light_dir, sunlit_linear);
    color.rgb += volumetric_shafts;
    // </FS:Firedodo>

    // <FS:Firedodo> Underwater & Shoreline Water Caustics
    vec3 water_caustics = calcWaterCaustics(pos.xyz, gb.normal, depth, sunlit, gb.albedo.rgb, scol, light_dir);
    color.rgb += water_caustics;
    // </FS:Firedodo>

    frag_color.rgb = clampHDRRange(color.rgb * final_scale); //output linear since local lights will be added to this shader's results
    frag_color.a = 0.0;
}
