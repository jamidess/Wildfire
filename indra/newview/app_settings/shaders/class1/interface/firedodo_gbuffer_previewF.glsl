// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * Visualizes Firedodo's shared D3D12 G-buffer attachments in the viewer UI.
 */

out vec4 frag_color;

uniform sampler2D diffuseMap;
uniform sampler2D materialMap;
uniform sampler2D privateDepthMap;
uniform sampler2D sceneDepthMap;
uniform int previewMode;
uniform vec2 privateUVScale;
uniform float screenCompositeOpacity;
uniform float screenDepthTolerance;

in vec2 vary_texcoord0;
in vec4 vertex_color;

void main()
{
    vec2 screenUV = vary_texcoord0.xy;
    vec2 privateUV = screenUV;
    // D3D12 and OpenGL screen X both increase from left to right. The
    // full-screen quad already reconciles their vertical texture origins.
    // Mirroring X here displaced a surface by twice its distance from the
    // screen centre and made it move in the opposite direction to the camera.
    vec4 value = texture(diffuseMap, privateUV);

    if (previewMode == 6 || previewMode == 7)
    {
        if (previewMode == 7)
        {
            // Replacement owns only Firestorm's legacy alpha draws. Material
            // flags are UNORM-packed in blue; retain mode 1 (BLEND) even when
            // accumulated coverage has reached one, and leave opaque/mask
            // pixels to the ordinary deferred renderer.
            vec4 materialValue = texture(materialMap, privateUV);
            float alphaMode = mod(floor(materialValue.b * 255.0 + 0.5), 4.0);
            if (alphaMode < 0.5 || alphaMode > 1.5)
            {
                discard;
            }
        }
        float privateDepth = texture(privateDepthMap, privateUV).r;
        if (value.a <= 0.0 || privateDepth >= 0.999999)
        {
            discard;
        }
        vec2 sceneUV = vec2(screenUV.x / privateUVScale.x,
                            1.0 - screenUV.y / privateUVScale.y);
        vec2 clampedSceneUV = clamp(sceneUV, vec2(0.0), vec2(1.0));
        float sceneDepth = texture(sceneDepthMap, clampedSceneUV).r;
        if (previewMode == 7)
        {
            // Scene depth must not be linearly filtered at opaque silhouettes:
            // mixing foreground depth with the 1.0 background clear value can
            // make a D3D alpha surface behind the silhouette pass this test.
            // Fetch the corresponding pixel, not a neighbourhood minimum that
            // expands foreground silhouettes and leaves a background-coloured rim.
            ivec2 sceneSize = textureSize(sceneDepthMap, 0);
            ivec2 sceneLimit = sceneSize - ivec2(1);
            ivec2 scenePixel = clamp(ivec2(clampedSceneUV * vec2(sceneSize)),
                                     ivec2(0), sceneLimit);
            sceneDepth = texelFetch(sceneDepthMap, scenePixel, 0).r;
        }
        if (privateDepth > sceneDepth + screenDepthTolerance)
        {
            discard;
        }
        value.a *= screenCompositeOpacity;
    }

    else if (previewMode == 3)
    {
        // Motion is stored as signed UV displacement. Neutral pixels are
        // grey; direction changes red/green and magnitude raises blue.
        vec2 direction = clamp(value.rg * 32.0, vec2(-1.0), vec2(1.0));
        float magnitude = clamp(length(value.rg) * 32.0, 0.0, 1.0);
        value = vec4(vec2(0.5) + direction * 0.5, 0.5 + magnitude * 0.5, 1.0);
    }
    else if (previewMode == 4)
    {
        // Reverse and expand the far-biased D3D depth range so geometry is
        // visible while the 1.0 clear value remains black.
        float visibleDepth = pow(clamp((1.0 - value.r) * 8.0, 0.0, 1.0), 0.5);
        value = vec4(visibleDepth, visibleDepth, visibleDepth, 1.0);
    }
    frag_color = vertex_color * value;
}
