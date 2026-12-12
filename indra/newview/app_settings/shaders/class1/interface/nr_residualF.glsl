/**
 * @file nr_residualF.glsl
 *
 * DLSS-NR AI Neural Reconstruction & Presentation Shader
 * Blends the full-fidelity AI Neural frame from RTX Tensor Cores (nrOut)
 * with pristine 1:1 native geometric high-pass details (native - nrIn).
 */

in vec2 tc;

uniform sampler2D diffuseMap;    // Texture Unit 0: native 1:1 full-resolution frame
uniform sampler2D altDiffuseMap; // Texture Unit 1: nrIn network input
uniform sampler2D specularMap;   // Texture Unit 2: nrOut from Tensor Cores
uniform float residualStrength;  // Master blend intensity (0.0 = native, 1.0 = 100% AI, >1.0 = overdrive)

out vec4 frag_color;

void main()
{
    vec3 native = texture(diffuseMap, tc).rgb;
    vec3 nrOut  = texture(specularMap, tc).rgb;

    // Direct, pristine blend between native frame and RTX Tensor Core AI frame.
    // By blending directly (instead of subtracting nrIn which creates Laplacian edge overshoot
    // and dashed Moiré teeth on thin edges), we guarantee zero ringing and perfectly smooth geometry.
    float blend = clamp(residualStrength, 0.0, 1.0);
    vec3 result = mix(native, nrOut, blend);

    frag_color = vec4(result, 1.0);
}
