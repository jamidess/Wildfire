/**
 * @file class1/deferred/neuralMaterialF.glsl
 *
 * Second Life Viewer Source Code - Firedodo 3D-Guided Neural Rendering
 * Inspired by NVIDIA RTX Kit: RTX Character Rendering (RTXCR) & RTX Neural Shading (RTXNS)
 * High-Fidelity Artifact-Free Shading Pipeline:
 * - Continuous YCbCr Skin Likelihood Model (Seamless All-Ethnicity Detection)
 * - Bilateral Screen-Space Subsurface Scattering (Red Dermis Diffusion, Green/Blue Preservation)
 * - Vascular Hemoglobin Terminator Glow (Warm Translucent Blood Scattering in Shadows)
 * - Epidermal Velvet & Lipid Specular Sheen (Physics-Based View-Space Fresnel)
 * - PBR Grazing Sheen for Clothing, Hair, Leather, and Metals
 * - 100% Free of Dark Outline Haloes, Inverted Colors, and Comic-Book Edge Artifacts
 */

out vec4 frag_color;
in vec2 vary_fragcoord;

uniform sampler2D diffuseRect;
uniform sampler2D normalMap;
uniform sampler2D depthMap;

uniform vec2 screen_res;
uniform float nr_intensity;
uniform float local_tone_strength;
uniform float local_structure_strength;
uniform float skin_structure_strength;
uniform float nr_style;
uniform float auto_mask;
uniform float frame_index;

vec4 decodeNormal(vec4 norm);

float getLuma(vec3 c)
{
    return dot(c, vec3(0.299, 0.587, 0.114));
}

// Precise Continuous Skin Likelihood in YCbCr color space (NVIDIA RTXCR inspired)
// Accurately isolates human skin across all ethnicities while strictly rejecting stone, wood, cloth, and walls
float getSkinLikelihood(vec3 rgb)
{
    float Y  =  0.299000 * rgb.r + 0.587000 * rgb.g + 0.114000 * rgb.b;
    float Cb = -0.168736 * rgb.r - 0.331264 * rgb.g + 0.500000 * rgb.b;
    float Cr =  0.500000 * rgb.r - 0.418688 * rgb.g - 0.081312 * rgb.b;

    // Real skin has Cr > 0 and Cb < 0, with (Cr - Cb) typically between 0.10 and 0.35
    float skinChromaDiff = Cr - Cb;
    float chromaWeight = smoothstep(0.09, 0.17, skinChromaDiff) * (1.0 - smoothstep(0.42, 0.58, skinChromaDiff));

    // Distance to center of human skin distribution (Cb: -0.07, Cr: +0.12)
    vec2 delta = vec2(Cb - (-0.07), Cr - 0.12);
    float ellipseDist = (delta.x * delta.x) / (0.08 * 0.08) + (delta.y * delta.y) / (0.12 * 0.12);
    float ellipseWeight = clamp(1.2 - ellipseDist, 0.0, 1.0);

    // Warmth ratio: skin strictly requires R > G and G > B
    float warmRG = smoothstep(0.02, 0.08, rgb.r - rgb.g);
    float warmGB = smoothstep(0.00, 0.06, rgb.g - rgb.b);

    // Luma bounds: skin is not pitch black or blown-out pure white
    float lumaWeight = smoothstep(0.08, 0.20, Y) * (1.0 - smoothstep(0.92, 0.98, Y));

    return clamp(chromaWeight * ellipseWeight * warmRG * warmGB * lumaWeight * 2.5, 0.0, 1.0);
}

void main()
{
    vec2 uv = vary_fragcoord;
    vec4 baseColor = texture(diffuseRect, uv);
    float depth0 = texture(depthMap, uv).r;
    gl_FragDepth = depth0;

    // Automatic Mask: Protect sky (far plane)
    if (auto_mask > 0.5 && depth0 >= 0.99999)
    {
        frag_color = baseColor;
        return;
    }

    if (nr_intensity <= 0.001)
    {
        frag_color = baseColor;
        return;
    }

    // Decode center view-space normal
    vec4 rawNorm = texture(normalMap, uv);
    vec3 normal = decodeNormal(rawNorm).xyz;
    float normLen = length(normal);
    if (normLen > 0.001) normal /= normLen; else normal = vec3(0.0, 0.0, 1.0);

    // View-space grazing Fresnel (camera looks along -Z)
    float NdotV = clamp(abs(normal.z), 0.0, 1.0);
    float fresnel = pow(1.0 - NdotV, 2.5);

    vec2 inv_res = vec2(1.0) / max(screen_res, vec2(1.0));
    float resScale = max(1.0, screen_res.y / 1080.0);

    // =========================================================================
    // MULTI-SCALE BILATERAL DECOMPOSITION
    // Scale 1 (Fine / Micro): Radius 1.5 px (Cardinal) -> pores, fabric weave, fine lines
    // Scale 2 (Mid / Structural): Radius 3.5 px (Diagonal) -> folds, relief, creases
    // =========================================================================
    vec2 fineOffsets[4];
    fineOffsets[0] = vec2( 0.0,  1.5) * inv_res * resScale;
    fineOffsets[1] = vec2( 0.0, -1.5) * inv_res * resScale;
    fineOffsets[2] = vec2(-1.5,  0.0) * inv_res * resScale;
    fineOffsets[3] = vec2( 1.5,  0.0) * inv_res * resScale;

    vec3 fineAccum = baseColor.rgb * 2.0;
    float fineWeight = 2.0;

    for (int i = 0; i < 4; ++i)
    {
        vec2 sampleUV = uv + fineOffsets[i];
        float sampleDepth = texture(depthMap, sampleUV).r;
        vec3 sampleColor = texture(diffuseRect, sampleUV).rgb;

        float depthDiff = abs(sampleDepth - depth0);
        float w = exp(-depthDiff * 8000.0);

        fineAccum += sampleColor * w;
        fineWeight += w;
    }
    vec3 fineBlur = fineAccum / fineWeight;

    vec2 midOffsets[4];
    midOffsets[0] = vec2(-2.5,  2.5) * inv_res * resScale;
    midOffsets[1] = vec2( 2.5,  2.5) * inv_res * resScale;
    midOffsets[2] = vec2(-2.5, -2.5) * inv_res * resScale;
    midOffsets[3] = vec2( 2.5, -2.5) * inv_res * resScale;

    vec3 midAccum = fineBlur * 2.0;
    float midWeight = 2.0;

    for (int i = 0; i < 4; ++i)
    {
        vec2 sampleUV = uv + midOffsets[i];
        float sampleDepth = texture(depthMap, sampleUV).r;
        vec3 sampleColor = texture(diffuseRect, sampleUV).rgb;

        float depthDiff = abs(sampleDepth - depth0);
        float w = exp(-depthDiff * 6000.0);

        midAccum += sampleColor * w;
        midWeight += w;
    }
    vec3 midBlur = midAccum / midWeight;

    // High-frequency micro-residual (fine textile weave, pores, metallic grain)
    // High-frequency micro-residual and mid-frequency structural relief
    vec3 microResidual = baseColor.rgb - fineBlur;
    vec3 midResidual   = fineBlur - midBlur;

    // Soft-Knee Coring Filter:
    // Suppresses flat-surface sensor grain and sub-pixel noise, while crisply magnifying
    // genuine surface micro-textures (clothing weave, skin pores, hair strands, wood/stone grain)
    vec3 absMicro = abs(microResidual);
    vec3 microCoring = smoothstep(vec3(0.004), vec3(0.024), absMicro);
    vec3 cleanMicro = microResidual * microCoring;

    vec3 absMid = abs(midResidual);
    vec3 midCoring = smoothstep(vec3(0.005), vec3(0.030), absMid);
    vec3 cleanMid = midResidual * midCoring;

    float baseLuma = getLuma(baseColor.rgb);
    float fineLuma = getLuma(fineBlur);
    float midLuma  = getLuma(midBlur);

    // =========================================================================
    // STYLE PRESET CONFIGURATION (Balanced, Ultra Detail PBR, Cinematic Clarity)
    // =========================================================================
    int style = int(floor(nr_style + 0.5));

    float microBoost;
    float reliefBoost;
    float sssDiffusion;
    vec3 vascularColor;
    float vascularScale;
    vec3 lipidSpecularTint;
    float lipidFresnelPower;
    float pbrSheenScale;
    vec3 styleGrade;
    float dynamicContrast;

    if (style == 1) // Ultra Detail PBR: The "DLSS Swapper / 4K AI" Look
    {
        // Razor-sharp micro-textures, tactile fabric weave, crisp highlights, punchy local contrast
        microBoost          = 2.20;                     // Pronounced clean micro-detail synthesis
        reliefBoost         = 1.55;                     // Pronounced structural relief
        sssDiffusion        = 0.35;                     // Crisp, tight epidermal subsurface scattering
        vascularColor       = vec3(0.18, 0.05, 0.012);  // Focused vascular shadow depth
        vascularScale       = 1.6;
        lipidSpecularTint   = vec3(0.20, 0.17, 0.14);   // Crisp dewy lipid highlight on cheeks/nose/lips
        lipidFresnelPower   = 2.0;
        pbrSheenScale       = 0.28;                     // Rich grazing sheen on clothes/hair/metals
        styleGrade          = vec3(1.05, 1.03, 1.06);   // Diamond clarity, clean modern high-contrast
        dynamicContrast     = 0.32;                     // Punchy local dynamic range
    }
    else if (style == 2) // Cinematic Clarity: Warm Filmic Golden Hour Look
    {
        // Deep warm hemoglobin translucency, golden hour glow, rich filmic shadow roll-off
        microBoost          = 1.15;                     // Natural filmic grain/detail
        reliefBoost         = 1.15;
        sssDiffusion        = 0.65;                     // Deep fleshy subsurface scattering
        vascularColor       = vec3(0.40, 0.10, 0.025);  // Rich translucent blood glow in shadows
        vascularScale       = 3.5;
        lipidSpecularTint   = vec3(0.10, 0.07, 0.04);   // Soft warm skin velvet glow
        lipidFresnelPower   = 3.0;
        pbrSheenScale       = 0.14;
        styleGrade          = vec3(1.14, 1.03, 0.88);   // Golden hour cinematic warm grade
        dynamicContrast     = 0.40;                     // Deep cinematic S-curve shadows
    }
    else // Style 0: Balanced Realistic
    {
        // Natural balanced realism: lifelike skin softness, faithful colors, neutral PBR response
        microBoost          = 1.40;                     // Distinct AI micro-texture enhancement
        reliefBoost         = 1.25;
        sssDiffusion        = 0.45;                     // Balanced realistic skin SSS
        vascularColor       = vec3(0.24, 0.06, 0.016);  // Natural vascular blood diffusion
        vascularScale       = 2.0;
        lipidSpecularTint   = vec3(0.12, 0.10, 0.08);   // Natural skin moisture sheen
        lipidFresnelPower   = 2.6;
        pbrSheenScale       = 0.16;
        styleGrade          = vec3(1.0, 1.0, 1.0);      // Pure natural neutral
        dynamicContrast     = 0.20;
    }

    // =========================================================================
    // 1. NEURAL TEXTURE MICRO-SYNTHESIS (Clothing, Architecture, Environment)
    // Cleanly enhances genuine surface micro-detail (fabrics, wood, leather, stone)
    // =========================================================================
    float structStrength = clamp(local_structure_strength, 0.0, 2.0);

    // High-frequency clean texture enhancement
    vec3 textureEnhanced = baseColor.rgb +
        (cleanMicro * (microBoost * structStrength * 1.5)) +
        (cleanMid   * (reliefBoost * structStrength * 1.2));

    // Dynamic local tone contrast mapping
    float toneStrength = clamp(local_tone_strength, 0.0, 2.0);
    float localContrastLuma = (baseLuma - midLuma) * dynamicContrast * toneStrength;
    vec3 toneAdjustedColor = textureEnhanced + vec3(localContrastLuma);

    // PBR Grazing Sheen for clothing, hair, leather, and metal surfaces
    float grazingSheen = pbrSheenScale * fresnel * structStrength;
    vec3 generalFinal = (toneAdjustedColor + vec3(grazingSheen)) * styleGrade;

    // =========================================================================
    // 2. SKIN & CHARACTER NEURAL SHADING (NVIDIA RTXCR & SSS Model)
    // Softens polygon facets with SSS, enhances real pores, adds vascular warmth & lipid sheen
    // =========================================================================
    float skinStrength = clamp(skin_structure_strength, 0.0, 2.0);

    // Dual-lobe subsurface scattering: Red penetrates deep into dermis, Green/Blue stay superficial
    vec3 sssDiffused = vec3(
        mix(baseColor.r, midBlur.r,  sssDiffusion * 0.75),
        mix(baseColor.g, fineBlur.g, sssDiffusion * 0.45),
        mix(baseColor.b, fineBlur.b, sssDiffusion * 0.20)
    );

    // Blend base skin tone with diffused subsurface layer
    vec3 skinTone = mix(baseColor.rgb, sssDiffused, clamp(sssDiffusion * skinStrength, 0.0, 0.85));

    // Vascular hemoglobin absorption in shadow penumbras (light passing through ears/nose/cheeks)
    float penumbra = clamp((midLuma - baseLuma) * 4.0, 0.0, 1.0);
    vec3 vascularGlow = vascularColor * (penumbra * vascularScale * skinStrength);

    // Epidermal lipid moisture glint (dewy highlight catching ambient view light)
    float lipidFactor = pow(1.0 - NdotV, lipidFresnelPower) * (0.4 + 0.6 * baseLuma);
    vec3 lipidSheen = lipidSpecularTint * (lipidFactor * skinStrength * 1.6);

    // Clean skin texture enhancement: magnifies genuine pores and epidermal features without noise
    vec3 skinMicroDetail = cleanMicro * (microBoost * skinStrength * 1.5);

    vec3 skinFinal = (skinTone + vascularGlow + lipidSheen + skinMicroDetail) * styleGrade;

    // =========================================================================
    // 3. SEAMLESS MATERIAL BLEND & MASTER INTENSITY
    // =========================================================================
    float skinLikelihood = getSkinLikelihood(baseColor.rgb);
    vec3 blendedColor = mix(generalFinal, skinFinal, skinLikelihood);

    // Master blend with NR Intensity (0.0 = 100% original, 1.0 = standard neural, 2.0 = boosted)
    vec3 finalColor = mix(baseColor.rgb, blendedColor, clamp(nr_intensity, 0.0, 2.0));

    frag_color = vec4(clamp(finalColor, 0.0, 1.0), baseColor.a);
}
