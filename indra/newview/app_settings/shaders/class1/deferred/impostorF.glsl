/**
 * @file impostorF.glsl
 *
 * $LicenseInfo:firstyear=2011&license=viewerlgpl$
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

out vec4 frag_data[4];

uniform float minimum_alpha;


uniform sampler2D diffuseMap;
uniform sampler2D normalMap;
uniform sampler2D specularMap;
#if defined(FIREDODO_IMPOSTOR_PBR)
uniform sampler2D emissiveMap;
// A complete four-plane atlas opts in per draw. GL uniform default zero keeps
// old three-plane atlases on the established legacy consumer contract.
uniform float impostor_pbr_materials;
#endif

in vec2 vary_texcoord0;

vec3 linear_to_srgb(vec3 c);

vec4 encodeNormal(vec3 n, float env, float gbuffer_flag);

void main()
{
    vec4 col = texture(diffuseMap, vary_texcoord0.xy);

    if (col.a < minimum_alpha)
    {
        discard;
    }

    vec4 norm = texture(normalMap,   vary_texcoord0.xy);
    vec4 spec = texture(specularMap, vary_texcoord0.xy);

    frag_data[0] = vec4(col.rgb, 0.0);
    frag_data[1] = spec;
    frag_data[2] = vec4(norm.xyz, GBUFFER_FLAG_HAS_ATMOS);
#if defined(FIREDODO_IMPOSTOR_PBR)
    // Material tags are discrete, including where a filtered normal footprint
    // spans legacy and PBR faces. Match the established mirrored addressing.
    ivec2 size = textureSize(normalMap, 0);
    vec2 mirrored_uv = 1.0 - abs(mod(vary_texcoord0.xy, 2.0) - 1.0);
    ivec2 material_point = clamp(ivec2(floor(mirrored_uv * vec2(size))), ivec2(0), size - 1);
    float material_flag = texelFetch(normalMap, material_point, 0).w;
    bool pbr_material = impostor_pbr_materials > 0.5 && abs(material_flag - GBUFFER_FLAG_HAS_PBR) < 0.1;
    if (pbr_material)
    {
        frag_data[2].w = material_flag;
    }
#endif

#if defined(HAS_EMISSIVE)
    frag_data[3] = vec4(0);
#if defined(FIREDODO_IMPOSTOR_PBR)
    if (pbr_material)
    {
        frag_data[3] = texture(emissiveMap, vary_texcoord0.xy);
    }
#endif
#endif
}
