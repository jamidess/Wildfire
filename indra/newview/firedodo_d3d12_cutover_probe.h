// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bounded source and scheduler for a native cutover local reflection probe.
#pragma once

#include <d3dcompiler.h>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

#include "firedodo_native_reflection_probe_producer.h"
#include "firedodo_native_scene_cpu_probe_internal.h"

namespace firedodo_native
{
struct CutoverProbeVertex
{
    float position[3]{};
    float normal[3]{0.f, 0.f, 1.f};
    float uv[2]{};
    std::uint8_t color[4]{255, 255, 255, 255};
};
static_assert(sizeof(CutoverProbeVertex) == 36 && offsetof(CutoverProbeVertex, color) == 32);

struct CutoverProbeDraw
{
    static constexpr std::uint32_t noTexture = (std::numeric_limits<std::uint32_t>::max)();
    std::uint32_t firstIndex = 0, indexCount = 0;
    std::int32_t baseVertex = 0;
    std::uint32_t textureIndex = noTexture;
    std::uint64_t textureKey = 0;
    std::array<float, 4> baseColor{1.f, 1.f, 1.f, 1.f};
    std::array<float, 4> emissiveAndFullbright{0.f, 0.f, 0.f, 0.f}; // rgb = linear emissive, w > 0.5 = fullbright
};

struct CutoverProbeLight
{
    std::array<float, 4> posAndRadius{0.f, 0.f, 0.f, 0.f};         // xyz = world position, w = radius
    std::array<float, 4> colorLinearAndFalloff{0.f, 0.f, 0.f, 0.f}; // rgb = linear color, w = falloff
    std::array<float, 4> spotDirAndCosCutoff{0.f, 0.f, -1.f, -2.f}; // xyz = unit spot dir, w = cos(cutoff) or <= -1 for omni
};

struct CutoverProbeTexture
{
    // The caller resolves the key to a resident SRV on the same direct queue.
    // Later world uploads must finish in PIXEL_SHADER_RESOURCE as usual.
    Microsoft::WRL::ComPtr<ID3D12Resource> resource;
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
};

struct CutoverProbeScene
{
    static constexpr std::size_t maxVertices = 131072;
    static constexpr std::size_t maxIndices = 393216;
    static constexpr std::size_t maxDraws = 384;
    static constexpr std::size_t maxTextures = maxDraws;
    static constexpr std::size_t maxLights = 32;

    std::uint64_t probeKey = 0;
    float radius = 0.f;
    std::array<float, 3> origin{};
    float nearClip = .1f, farClip = 64.f;
    std::array<float, 3> sunDirection{0.f, 0.f, 1.f};
    std::array<float, 3> sunColor{};
    std::array<float, 3> ambient{};
    std::array<float, 3> skyColor{};
    // Optional real sky-dome parameters for specular reflection probes (blue sky + sun glow + clouds).
    std::array<float, 4> skyZenithAndOvercast{0.f, 0.f, 0.f, 0.f};
    std::array<float, 4> skyHorizonAndSunUp{0.f, 0.f, 0.f, 0.f};
    std::array<float, 4> skyCloudColorAndCov{1.f, 1.f, 1.f, 0.f};
    std::array<float, 4> skyOvercastDaylightAndValid{0.f, 0.f, 0.f, 0.f};
    std::vector<CutoverProbeVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<CutoverProbeDraw> draws;
    std::vector<CutoverProbeTexture> textures;
    std::vector<CutoverProbeLight> lights;
};

namespace cutover_probe_detail
{
template<class T> using Com = Microsoft::WRL::ComPtr<T>;
using CpuPhase = firedodo_d3d12_cutover::NativeSceneCpuPhase;
using CpuScope = firedodo_d3d12_cutover::NativeSceneCpuPhaseScope;
using firedodo_d3d12_cutover::activeNativeSceneCpuProbeForTest;
using Vec3 = std::array<float, 3>;

struct FaceAxes
{
    Vec3 right, up, forward;
};

inline FaceAxes faceAxes(std::uint32_t face)
{
    const auto rotation = reflectionProbeFilterFaceRotation(face);
    // The filter maps top-left image rows from (x, y, -1), with y down.
    return {{rotation[0], rotation[4], rotation[8]},
            {-rotation[1], -rotation[5], -rotation[9]},
            {-rotation[2], -rotation[6], -rotation[10]}};
}

inline float dot(const Vec3& a, const Vec3& b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

template<class Range>
bool finite(const Range& values)
{
    for (const float value : values)
        if (!std::isfinite(value)) return false;
    return true;
}

inline ReflectionProbeFaceObservation observeFace(
    Id frame, ReflectionProbeSourcePhase phase, std::uint32_t face,
    const ReflectionProbeUpdateConfig& config, const Vec3& origin, float nearClip, float farClip)
{
    const auto axes = faceAxes(face);
    const auto& [r, u, f] = axes;
    ReflectionProbeFaceObservation observation;
    observation.frame = frame;
    observation.camera = face + 1u;
    observation.phase = phase;
    observation.face = face;
    observation.extent = config.sourceExtent();
    observation.origin = origin;
    observation.nearClip = nearClip;
    observation.farClip = farClip;
    observation.profile = reflectionProbeSourceProfile(config, phase);
    observation.view = {r[0], u[0], -f[0], 0.f,
                        r[1], u[1], -f[1], 0.f,
                        r[2], u[2], -f[2], 0.f,
                        -dot(origin, r), -dot(origin, u), dot(origin, f), 1.f};
    const float range = farClip - nearClip;
    observation.projection = {1.f, 0.f, 0.f, 0.f,
                              0.f, 1.f, 0.f, 0.f,
                              0.f, 0.f, -(farClip + nearClip) / range, -1.f,
                              0.f, 0.f, -2.f * farClip * nearClip / range, 0.f};
    return observation;
}

inline bool validScene(const CutoverProbeScene& scene)
{
    if (!scene.probeKey || !std::isfinite(scene.radius) || scene.radius <= 0.f ||
        !std::isfinite(scene.nearClip) || !std::isfinite(scene.farClip) ||
        scene.nearClip <= 0.f || scene.farClip <= scene.nearClip || !finite(scene.origin) ||
        !finite(scene.sunDirection) || !finite(scene.sunColor) || !finite(scene.ambient) || !finite(scene.skyColor) ||
        scene.vertices.size() < 3 || scene.vertices.size() > CutoverProbeScene::maxVertices ||
        scene.indices.size() < 3 || scene.indices.size() > CutoverProbeScene::maxIndices ||
        scene.draws.empty() || scene.draws.size() > CutoverProbeScene::maxDraws ||
        scene.textures.size() > CutoverProbeScene::maxTextures ||
        scene.lights.size() > CutoverProbeScene::maxLights)
        return false;

    for (const auto& light : scene.lights)
        if (!finite(light.posAndRadius) || !finite(light.colorLinearAndFalloff) || !finite(light.spotDirAndCosCutoff))
            return false;

    for (const auto& vertex : scene.vertices)
        if (!finite(vertex.position) || !finite(vertex.normal) || !finite(vertex.uv)) return false;

    std::size_t usedIndices = 0;
    for (const auto& draw : scene.draws)
    {
        if (draw.indexCount < 3u || draw.indexCount % 3u != 0u ||
            !finite(draw.baseColor) || !finite(draw.emissiveAndFullbright) ||
            draw.firstIndex >= scene.indices.size() || draw.indexCount > scene.indices.size() - draw.firstIndex ||
            (draw.textureIndex != CutoverProbeDraw::noTexture && draw.textureIndex >= scene.textures.size()))
            return false;

        usedIndices += draw.indexCount;
        if (usedIndices > CutoverProbeScene::maxIndices) return false;
        const auto end = draw.firstIndex + draw.indexCount;
        for (auto index = draw.firstIndex; index < end; ++index)
        {
            const auto vertex = static_cast<std::int64_t>(scene.indices[index]) + draw.baseVertex;
            if (vertex < 0 || static_cast<std::uint64_t>(vertex) >= scene.vertices.size()) return false;
        }
    }
    return true;
}

struct SourceConstants
{
    std::array<float, 4> right, up, forward, origin, depth;
    std::array<float, 4> sunDirection, sunColor, ambient, skyColor, factor;
    std::array<float, 4> emissiveAndFullbright;
    std::uint32_t textured = 0, sky = 0, lightCount = 0, pad0 = 0;
};
static_assert(sizeof(SourceConstants) == 48 * sizeof(std::uint32_t));

struct ProbeLightsCb
{
    CutoverProbeLight lights[CutoverProbeScene::maxLights]{};
    std::array<float, 4> skyZenithAndOvercast{0.f, 0.f, 0.f, 0.f};
    std::array<float, 4> skyHorizonAndSunUp{0.f, 0.f, 0.f, 0.f};
    std::array<float, 4> skyCloudColorAndCov{1.f, 1.f, 1.f, 0.f};
    std::array<float, 4> skyOvercastDaylightAndValid{0.f, 0.f, 0.f, 0.f};
    std::array<float, 4> pad[12]{};
};
static_assert(sizeof(ProbeLightsCb) == 1792u && (sizeof(ProbeLightsCb) % 256u) == 0u);

inline constexpr char sourceShader[] = R"(
cbuffer Source : register(b0)
{
    float4 right, up, forward, origin, depth;
    float4 sunDirection, sunColor, ambient, skyColor, factor;
    float4 emissiveAndFullbright;
    uint textured, sky, lightCount, pad0;
};
struct ProbeLight
{
    float4 posAndRadius;
    float4 colorLinearAndFalloff;
    float4 spotDirAndCosCutoff;
};
cbuffer ProbeLights : register(b1)
{
    ProbeLight gProbeLights[32];
    float4 gSkyZenithAndOvercast;
    float4 gSkyHorizonAndSunUp;
    float4 gSkyCloudColorAndCov;
    float4 gSkyOvercastDaylightAndValid;
};
Texture2D<float4> baseTexture : register(t0);
SamplerState surfaceSampler : register(s0);
struct Input { float3 position : POSITION; float3 normal : NORMAL; float2 uv : TEXCOORD0; float4 color : COLOR0; };
struct Varying { float4 position : SV_Position; float3 normal : NORMAL; float2 uv : TEXCOORD0; float4 color : COLOR0; float3 worldPos : TEXCOORD1; };
Varying vs(Input input, uint vertex : SV_VertexID)
{
    Varying result;
    if (sky != 0)
    {
        float2 corner = float2((vertex << 1) & 2, vertex & 2);
        float2 ndc = corner * float2(2, -2) + float2(-1, 1);
        result.position = float4(ndc, 1, 1);
        result.worldPos = forward.xyz + ndc.x * right.xyz + ndc.y * up.xyz;
    }
    else
    {
        float3 relative = input.position - origin.xyz;
        float z = dot(relative, forward.xyz);
        result.position = float4(dot(relative, right.xyz), dot(relative, up.xyz), depth.x * z + depth.y, z);
        result.worldPos = input.position;
    }
    result.normal = input.normal;
    result.uv = input.uv;
    result.color = input.color;
    return result;
}
float probeHash21(float2 p)
{
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}
float probeNoise2D(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = probeHash21(i);
    float b = probeHash21(i + float2(1.0, 0.0));
    float c = probeHash21(i + float2(0.0, 1.0));
    float d = probeHash21(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}
float probeFbm3(float2 p)
{
    float v = 0.0;
    float a = 0.55;
    [unroll]
    for (int k = 0; k < 3; ++k)
    {
        v += a * probeNoise2D(p);
        p = p * 2.07 + float2(13.1, 7.7);
        a *= 0.48;
    }
    return v;
}
float3 probeEvalRealSky(float3 dir)
{
    float3 d = dir * rsqrt(max(dot(dir, dir), 1e-8));
    float upH = saturate(d.z);
    float3 zen = max(gSkyZenithAndOvercast.rgb, 0.0);
    float3 hor = max(gSkyHorizonAndSunUp.rgb, 0.0);
    float grad = pow(upH, 0.52);
    float3 col = lerp(hor, zen, grad);
    if (d.z < 0.0)
    {
        float downT = saturate(-d.z * 2.5);
        col = lerp(hor * 0.72, hor * 0.28 + zen * 0.08, downT);
    }
    float3 sDir = sunDirection.xyz * rsqrt(max(dot(sunDirection.xyz, sunDirection.xyz), 1e-8));
    float sunDot = saturate(dot(d, sDir));
    if (gSkyHorizonAndSunUp.w > 0.5 && d.z > -0.08)
    {
        float glow = pow(sunDot, 24.0) * 0.35 + pow(sunDot, 220.0) * 1.45;
        col += max(sunColor.rgb, 0.0) * glow * smoothstep(-0.08, 0.06, d.z);
    }
    float cov = saturate(gSkyCloudColorAndCov.w);
    if (cov > 0.02 && d.z > 0.01)
    {
        float2 domeUv = (d.xy / (d.z + 0.22)) * 0.95;
        float n = probeFbm3(domeUv);
        float thresh = lerp(0.84, 0.22, cov);
        float cMask = smoothstep(thresh, min(thresh + 0.28, 0.99), n) * smoothstep(0.01, 0.16, d.z);
        float3 cRgb = max(gSkyCloudColorAndCov.rgb, 0.0);
        col = lerp(col, cRgb, saturate(cMask * 0.92));
    }
    float closed = saturate(gSkyZenithAndOvercast.w);
    if (closed > 0.001)
    {
        float3 deck = max(gSkyOvercastDaylightAndValid.rgb, 0.0) * (0.68 + 0.32 * upH);
        col = lerp(col, deck, closed);
    }
    return clamp(col, 0.0, 16.0);
}
float3 probeSrgbToLinear(float3 c)
{
    float3 s = saturate(c);
    return lerp(pow(max((s + 0.055) / 1.055, 0.0), 2.4), s / 12.92, step(s, 0.04045));
}
float4 ps(Varying input) : SV_Target0
{
    if (sky != 0)
    {
        if (gSkyOvercastDaylightAndValid.w > 0.5)
        {
            return float4(probeEvalRealSky(input.worldPos), 1);
        }
        return float4(max(skyColor.rgb, 0), 1);
    }
    float3 baseLin = textured != 0 ? probeSrgbToLinear(baseTexture.Sample(surfaceSampler, input.uv).rgb) : float3(1, 1, 1);
    float3 alb = max(baseLin * input.color.rgb * factor.rgb, 0);
    float3 n = input.normal * rsqrt(max(dot(input.normal, input.normal), 1e-8));
    float3 light = ambient.rgb + sunColor.rgb * saturate(dot(n, sunDirection.xyz));
    uint nLights = min(lightCount, 32u);
    [loop]
    for (uint li = 0u; li < nLights; ++li)
    {
        float4 pr = gProbeLights[li].posAndRadius;
        float rad = pr.w;
        if (rad <= 1e-4) continue;
        float3 toL = pr.xyz - input.worldPos;
        float dSq = dot(toL, toL);
        float rSq = rad * rad;
        if (dSq >= rSq) continue;
        float invD = rsqrt(max(dSq, 1e-6));
        float dist = dSq * invD;
        float dNorm = saturate(dist / max(rad, 1e-4));
        float d2 = dNorm * dNorm;
        float edgeW = saturate(1.0 - d2 * d2);
        float4 cf = gProbeLights[li].colorLinearAndFalloff;
        float fallEff = clamp(cf.w, 0.0, 4.0);
        float baseA = 1.0 - saturate((dNorm + fallEff) / (1.0 + fallEff));
        float atten = (baseA * baseA) * (edgeW * edgeW) * 2.0;
        float3 L_p = toL * invD;
        float4 sd = gProbeLights[li].spotDirAndCosCutoff;
        if (sd.w > -0.99)
        {
            float cosT = dot(-L_p, normalize(sd.xyz));
            if (cosT <= sd.w) continue;
            float softSpan = max(0.025, (1.0 - sd.w) * 0.28);
            atten *= smoothstep(sd.w, min(1.0, sd.w + softSpan), cosT);
        }
        float rawNl = dot(n, L_p);
        float nl = max(saturate(rawNl), 0.14 * saturate(rawNl * 0.5 + 0.5));
        light += max(cf.rgb, 0.0) * (atten * nl);
    }
    float3 lit = (emissiveAndFullbright.w > 0.5) ? alb : (alb * light);
    lit += max(emissiveAndFullbright.rgb, 0.0);
    return float4(clamp(lit, 0.0, 32.0), 1.0);
}
)";

struct Pipeline
{
    Com<ID3D12RootSignature> root;
    Com<ID3D12PipelineState> state;

    HRESULT create(ID3D12Device* device)
    {
        const auto* probe = activeNativeSceneCpuProbeForTest();
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1u, 0u, 0u, 0u};
        D3D12_ROOT_PARAMETER params[3]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[0].Constants.Num32BitValues = sizeof(SourceConstants) / sizeof(std::uint32_t);
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1].DescriptorTable = {1u, &range};
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[2].Descriptor.ShaderRegister = 1u;
        params[2].Descriptor.RegisterSpace = 0u;
        params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        sampler.MaxAnisotropy = 1u;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        const D3D12_ROOT_SIGNATURE_DESC signature{3u, params, 1u, &sampler,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        Com<ID3DBlob> serialized;
        CpuScope rootCpu(probe, CpuPhase::ProbeSourceRootSignature);
        HRESULT hr = D3D12SerializeRootSignature(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &serialized, nullptr);
        if (FAILED(hr)) return hr;
        hr = device->CreateRootSignature(0, serialized->GetBufferPointer(), serialized->GetBufferSize(), IID_PPV_ARGS(&root));
        if (FAILED(hr)) return hr;
        rootCpu.finish();

        Com<ID3DBlob> vertex, pixel;
        constexpr UINT compileFlags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
        CpuScope compileCpu(probe, CpuPhase::ProbeSourceShaderCompile);
        hr = D3DCompile(sourceShader, sizeof(sourceShader) - 1u, "cutover-probe-source", nullptr, nullptr,
                        "vs", "vs_5_0", compileFlags, 0, &vertex, nullptr);
        if (FAILED(hr)) return hr;
        hr = D3DCompile(sourceShader, sizeof(sourceShader) - 1u, "cutover-probe-source", nullptr, nullptr,
                        "ps", "ps_5_0", compileFlags, 0, &pixel, nullptr);
        if (FAILED(hr)) return hr;
        compileCpu.finish();

        const D3D12_INPUT_ELEMENT_DESC elements[]{
            {"POSITION", 0u, DXGI_FORMAT_R32G32B32_FLOAT, 0u, 0u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
            {"NORMAL", 0u, DXGI_FORMAT_R32G32B32_FLOAT, 0u, 12u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
            {"TEXCOORD", 0u, DXGI_FORMAT_R32G32_FLOAT, 0u, 24u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
            {"COLOR", 0u, DXGI_FORMAT_R8G8B8A8_UNORM, 0u, 32u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        };
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = root.Get();
        desc.VS = {vertex->GetBufferPointer(), vertex->GetBufferSize()};
        desc.PS = {pixel->GetBufferPointer(), pixel->GetBufferSize()};
        desc.InputLayout = {elements, static_cast<UINT>(std::size(elements))};
        desc.SampleMask = UINT_MAX;
        desc.BlendState.RenderTarget[0] = {FALSE, FALSE, D3D12_BLEND_ONE, D3D12_BLEND_ZERO, D3D12_BLEND_OP_ADD,
            D3D12_BLEND_ONE, D3D12_BLEND_ZERO, D3D12_BLEND_OP_ADD, D3D12_LOGIC_OP_NOOP, D3D12_COLOR_WRITE_ENABLE_ALL};
        desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        desc.RasterizerState.DepthClipEnable = TRUE;
        desc.DepthStencilState.DepthEnable = TRUE;
        desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        desc.DepthStencilState.FrontFace = {D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP,
            D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS};
        desc.DepthStencilState.BackFace = desc.DepthStencilState.FrontFace;
        desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.NumRenderTargets = 1u;
        desc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        desc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        desc.SampleDesc.Count = 1u;
        CpuScope pipelineCpu(probe, CpuPhase::ProbeSourcePipeline);
        return device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&state));
    }
};

inline HRESULT upload(ID3D12Device* device, const void* input, UINT bytes, Com<ID3D12Resource>& resource)
{
    const auto* probe = activeNativeSceneCpuProbeForTest();
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = bytes;
    desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1u;
    desc.SampleDesc.Count = 1u;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    CpuScope allocateCpu(probe, CpuPhase::ProbeSourceBufferAllocate);
    HRESULT hr = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&resource));
    allocateCpu.finish();
    if (FAILED(hr)) return hr;
    CpuScope uploadCpu(probe, CpuPhase::ProbeSourceBufferUpload);
    void* mapped = nullptr;
    const D3D12_RANGE noRead{0u, 0u};
    hr = resource->Map(0u, &noRead, &mapped);
    if (FAILED(hr)) return hr;
    std::memcpy(mapped, input, bytes);
    const D3D12_RANGE written{0u, bytes};
    resource->Unmap(0u, &written);
    return S_OK;
}

class SourceDraw final : public ReflectionProbeNativeSourceDraw
{
    std::shared_ptr<const Pipeline> mPipeline;
    Com<ID3D12Resource> mVertices, mIndices, mDepth, mLightsCb;
    Com<ID3D12DescriptorHeap> mViews, mDepthView;
    std::vector<CutoverProbeTexture> mTextures;
    std::vector<CutoverProbeDraw> mDraws;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};
    D3D12_INDEX_BUFFER_VIEW mIndexView{};
    UINT mDescriptorStride = 0, mSize = 0;
    std::uint32_t mLightCount = 0;
    SourceConstants mConstants{};

    D3D12_GPU_DESCRIPTOR_HANDLE view(UINT slot) const
    {
        auto result = mViews->GetGPUDescriptorHandleForHeapStart();
        result.ptr += static_cast<UINT64>(slot) * mDescriptorStride;
        return result;
    }

    static bool sameD3D12Device(ID3D12Device* a, ID3D12Device* b)
    {
        if (!a || !b) return false;
        if (a == b) return true;
        Com<IUnknown> unkA, unkB;
        if (SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&unkA))) &&
            SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&unkB))) &&
            unkA.Get() == unkB.Get())
        {
            return true;
        }
        if (FAILED(a->GetDeviceRemovedReason()) || FAILED(b->GetDeviceRemovedReason()))
        {
            return false;
        }
        const LUID luidA = a->GetAdapterLuid();
        const LUID luidB = b->GetAdapterLuid();
        return (luidA.LowPart == luidB.LowPart) && (luidA.HighPart == luidB.HighPart);
    }

    static bool validTexture(ID3D12Device* device, const CutoverProbeTexture& texture)
    {
        if (!texture.resource || texture.srv.ViewDimension != D3D12_SRV_DIMENSION_TEXTURE2D)
            return false;
        Com<ID3D12Device> owner;
        if (FAILED(texture.resource->GetDevice(IID_PPV_ARGS(&owner))) || !sameD3D12Device(owner.Get(), device))
            return false;
        const auto desc = texture.resource->GetDesc();
        const auto& mip = texture.srv.Texture2D;
        return desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.DepthOrArraySize == 1u &&
            desc.SampleDesc.Count == 1u && (desc.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) == 0 &&
            texture.srv.Format == desc.Format && mip.PlaneSlice == 0u && mip.MostDetailedMip < desc.MipLevels &&
            mip.MipLevels != 0u && mip.MipLevels <= static_cast<UINT>(desc.MipLevels) - mip.MostDetailedMip;
    }

public:
    HRESULT create(ID3D12Device* device, std::shared_ptr<const Pipeline> pipeline,
                   const CutoverProbeScene& scene, UINT size)
    {
        const auto* probe = activeNativeSceneCpuProbeForTest();
        CpuScope resourcesCpu(probe, CpuPhase::ProbeSourceResources);
        mPipeline = std::move(pipeline);
        mSize = size;
        mDraws = scene.draws;
        mTextures = scene.textures;
        for (const auto& texture : mTextures)
            if (!validTexture(device, texture)) return E_INVALIDARG;

        const auto vertexBytes = static_cast<UINT>(scene.vertices.size() * sizeof(CutoverProbeVertex));
        const auto indexBytes = static_cast<UINT>(scene.indices.size() * sizeof(std::uint32_t));
        HRESULT hr = upload(device, scene.vertices.data(), vertexBytes, mVertices);
        if (FAILED(hr)) return hr;
        hr = upload(device, scene.indices.data(), indexBytes, mIndices);
        if (FAILED(hr)) return hr;
        ProbeLightsCb lightsCbData{};
        mLightCount = static_cast<std::uint32_t>((std::min)(scene.lights.size(), CutoverProbeScene::maxLights));
        for (std::uint32_t li = 0u; li < mLightCount; ++li)
        {
            lightsCbData.lights[li] = scene.lights[li];
        }
        lightsCbData.skyZenithAndOvercast = scene.skyZenithAndOvercast;
        lightsCbData.skyHorizonAndSunUp = scene.skyHorizonAndSunUp;
        lightsCbData.skyCloudColorAndCov = scene.skyCloudColorAndCov;
        lightsCbData.skyOvercastDaylightAndValid = scene.skyOvercastDaylightAndValid;
        hr = upload(device, &lightsCbData, static_cast<UINT>(sizeof(ProbeLightsCb)), mLightsCb);
        if (FAILED(hr)) return hr;
        mVertexView = {mVertices->GetGPUVirtualAddress(), vertexBytes, sizeof(CutoverProbeVertex)};
        mIndexView = {mIndices->GetGPUVirtualAddress(), indexBytes, DXGI_FORMAT_R32_UINT};

        CpuScope descriptorsCpu(probe, CpuPhase::ProbeSourceDescriptors);
        D3D12_DESCRIPTOR_HEAP_DESC views{};
        views.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        views.NumDescriptors = static_cast<UINT>(mTextures.size()) + 1u;
        views.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr = device->CreateDescriptorHeap(&views, IID_PPV_ARGS(&mViews));
        if (FAILED(hr)) return hr;
        mDescriptorStride = device->GetDescriptorHandleIncrementSize(views.Type);
        auto cpu = mViews->GetCPUDescriptorHandleForHeapStart();
        D3D12_SHADER_RESOURCE_VIEW_DESC nullView{};
        nullView.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        nullView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        nullView.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        nullView.Texture2D.MipLevels = 1u;
        device->CreateShaderResourceView(nullptr, &nullView, cpu);
        for (const auto& texture : mTextures)
        {
            cpu.ptr += mDescriptorStride;
            device->CreateShaderResourceView(texture.resource.Get(), &texture.srv, cpu);
        }

        D3D12_DESCRIPTOR_HEAP_DESC dsv{};
        dsv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dsv.NumDescriptors = 1u;
        hr = device->CreateDescriptorHeap(&dsv, IID_PPV_ARGS(&mDepthView));
        if (FAILED(hr)) return hr;
        descriptorsCpu.finish();
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC depth{};
        depth.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        depth.Width = depth.Height = mSize;
        depth.DepthOrArraySize = depth.MipLevels = 1u;
        depth.Format = DXGI_FORMAT_D32_FLOAT;
        depth.SampleDesc.Count = 1u;
        depth.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL | D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
        D3D12_CLEAR_VALUE clear{};
        clear.Format = depth.Format;
        clear.DepthStencil.Depth = 1.f;
        CpuScope depthCpu(probe, CpuPhase::ProbeSourceDepthAllocate);
        hr = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &depth,
            D3D12_RESOURCE_STATE_DEPTH_WRITE, &clear, IID_PPV_ARGS(&mDepth));
        depthCpu.finish();
        if (FAILED(hr)) return hr;
        device->CreateDepthStencilView(mDepth.Get(), nullptr, mDepthView->GetCPUDescriptorHandleForHeapStart());

        const auto asConstant = [](const Vec3& value) { return std::array<float, 4>{value[0], value[1], value[2], 0.f}; };
        mConstants.origin = asConstant(scene.origin);
        mConstants.sunDirection = asConstant(scene.sunDirection);
        mConstants.sunColor = asConstant(scene.sunColor);
        mConstants.ambient = asConstant(scene.ambient);
        mConstants.skyColor = asConstant(scene.skyColor);
        return S_OK;
    }

    HRESULT record(ID3D12GraphicsCommandList* list, ID3D12Resource* target,
                   D3D12_CPU_DESCRIPTOR_HANDLE rtv, const ReflectionProbeFaceObservation& observation,
                   const ReflectionProbeGpuSourceInputs&) override
    {
        if (!list || !target || !rtv.ptr || observation.face >= 6u ||
            observation.extent.width != mSize || observation.extent.height != mSize)
            return E_INVALIDARG;

        auto constants = mConstants;
        const auto axes = faceAxes(observation.face);
        constants.right = {axes.right[0], axes.right[1], axes.right[2], 0.f};
        constants.up = {axes.up[0], axes.up[1], axes.up[2], 0.f};
        constants.forward = {axes.forward[0], axes.forward[1], axes.forward[2], 0.f};
        const float depthScale = observation.farClip / (observation.farClip - observation.nearClip);
        constants.depth = {depthScale, -depthScale * observation.nearClip, 0.f, 0.f};

        const auto dsv = mDepthView->GetCPUDescriptorHandleForHeapStart();
        list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.f, 0u, 0u, nullptr);
        list->OMSetRenderTargets(1u, &rtv, FALSE, &dsv);
        const D3D12_VIEWPORT viewport{0.f, 0.f, static_cast<float>(mSize), static_cast<float>(mSize), 0.f, 1.f};
        const D3D12_RECT scissor{0, 0, static_cast<LONG>(mSize), static_cast<LONG>(mSize)};
        list->RSSetViewports(1u, &viewport);
        list->RSSetScissorRects(1u, &scissor);
        list->SetGraphicsRootSignature(mPipeline->root.Get());
        list->SetPipelineState(mPipeline->state.Get());
        ID3D12DescriptorHeap* heaps[]{mViews.Get()};
        list->SetDescriptorHeaps(1u, heaps);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->IASetVertexBuffers(0u, 1u, &mVertexView);
        list->IASetIndexBuffer(&mIndexView);

        constants.sky = 1u;
        constants.lightCount = mLightCount;
        constants.emissiveAndFullbright = {0.f, 0.f, 0.f, 0.f};
        list->SetGraphicsRootConstantBufferView(2u, mLightsCb->GetGPUVirtualAddress());
        list->SetGraphicsRoot32BitConstants(0u, sizeof(SourceConstants) / sizeof(std::uint32_t), &constants, 0u);
        list->SetGraphicsRootDescriptorTable(1u, view(0u));
        list->DrawInstanced(3u, 1u, 0u, 0u);

        constants.sky = 0u;
        for (const auto& draw : mDraws)
        {
            constants.factor = draw.baseColor;
            constants.emissiveAndFullbright = draw.emissiveAndFullbright;
            constants.textured = draw.textureIndex != CutoverProbeDraw::noTexture;
            list->SetGraphicsRoot32BitConstants(0u, sizeof(SourceConstants) / sizeof(std::uint32_t), &constants, 0u);
            list->SetGraphicsRootDescriptorTable(1u, view(constants.textured ? draw.textureIndex + 1u : 0u));
            list->DrawIndexedInstanced(draw.indexCount, 1u, draw.firstIndex, draw.baseVertex, 0u);
        }
        return S_OK;
    }
};
}

// Main-thread scheduler. Use the same direct queue for the world and the probe.
// Retire the scheduler with cancel() followed by tick() until safeToRelease().
class CutoverProbeRuntime
{
    cutover_probe_detail::Com<ID3D12Device> mDevice;
    std::shared_ptr<cutover_probe_detail::Pipeline> mPipeline;
    ReflectionProbeGpuProducer mProducer;
    std::shared_ptr<cutover_probe_detail::SourceDraw> mSource;
    cutover_probe_detail::Vec3 mOrigin{};
    float mNearClip = 0.f, mFarClip = 0.f;
    Id mLastFaceFrame = 0;

public:
    HRESULT create(ID3D12Device* device, ID3D12CommandQueue* queue,
                   ReflectionProbeUpdateIdentity identity, UINT resolution = 64u)
    {
        if (mDevice || !device || !queue) return E_INVALIDARG;
        ReflectionProbeUpdateConfig config;
        config.resolution = resolution;
        config.probeLevel = 1u;
        config.sourceDomain = ReflectionProbeSourceDomain::BoundedOpaqueGeometry;
        if (!config.valid()) return E_INVALIDARG;

        mDevice = device;
        mPipeline = std::make_shared<cutover_probe_detail::Pipeline>();
        const HRESULT hr = mPipeline->create(device);
        if (FAILED(hr)) return hr;

        // SourceDraw writes only the supplied RTV. Bound the upfront six-slice
        // allocation to the runtime's standard probe resolution.
        using Layout = ReflectionProbeGpuProducer::SourceTargetLayout;
        const auto* probe = firedodo_d3d12_cutover::activeNativeSceneCpuProbeForTest();
        const auto layout = resolution <= 128u && (!probe || !probe->bypassProbeSourceArray) ?
            Layout::Array : Layout::PerFace;
        const bool cacheRetiredCommands = resolution <= 128u && (!probe || !probe->bypassProbeCommandReuse);
        return mProducer.create(device, queue, identity, config, true, layout, cacheRetiredCommands);
    }

    HRESULT begin(Id generation, const CutoverProbeScene& scene, const char** outFailReason = nullptr)
    {
        auto fail = [outFailReason](HRESULT hr, const char* reason) noexcept -> HRESULT {
            if (outFailReason) *outFailReason = reason;
            return hr;
        };
        if (!mProducer.created() || mProducer.poisoned()) return fail(E_UNEXPECTED, "not_created_or_poisoned");
        if (scene.probeKey != mProducer.policy().identity().defaultProbe) return fail(E_INVALIDARG, "probe_key_mismatch");
        if (!cutover_probe_detail::validScene(scene)) return fail(E_INVALIDARG, "invalid_scene");
        if (!idle()) return fail(E_PENDING, "not_idle");
        if (!mProducer.retired())
        {
            const HRESULT progress = mProducer.poll();
            if (FAILED(progress)) return fail(progress, "poll_failed");
            if (!mProducer.retired()) return fail(E_PENDING, "not_retired");
        }
        if (generation == 0 || generation == invalidCompletion || generation <= mProducer.policy().lastGeneration())
            return fail(E_INVALIDARG, "stale_generation");

        auto source = std::make_shared<cutover_probe_detail::SourceDraw>();
        const HRESULT prepared = source->create(mDevice.Get(), mPipeline, scene, mProducer.policy().config().sourceExtent().width);
        if (FAILED(prepared)) return fail(prepared, "source_create_failed");
        cutover_probe_detail::CpuScope beginCpu(cutover_probe_detail::activeNativeSceneCpuProbeForTest(),
                                               cutover_probe_detail::CpuPhase::ProbeGenerationBegin);
        const HRESULT started = mProducer.begin(generation);
        beginCpu.finish();
        if (FAILED(started)) return fail(started, "producer_begin_failed");
        mSource = std::move(source);
        mOrigin = scene.origin;
        mNearClip = scene.nearClip;
        mFarClip = scene.farClip;
        if (outFailReason) *outFailReason = nullptr;
        return S_OK;
    }

    HRESULT tick(Id frame)
    {
        if (!mProducer.created()) return E_UNEXPECTED;
        const HRESULT progress = mProducer.poll();
        if (FAILED(progress)) return progress;

        const auto& policy = mProducer.policy();
        const auto stage = policy.stage();
        if (stage == ReflectionProbeUpdateStage::Idle)
        {
            if (mSource)
            {
                cutover_probe_detail::CpuScope releaseCpu(
                    cutover_probe_detail::activeNativeSceneCpuProbeForTest(),
                    cutover_probe_detail::CpuPhase::ProbePublishSourceDrawRelease);
                mSource.reset();
            }
            return S_FALSE;
        }
        if (!mSource || !mProducer.retired() || frame <= mLastFaceFrame) return E_PENDING;
        if (stage != ReflectionProbeUpdateStage::DirectFaces && stage != ReflectionProbeUpdateStage::BounceFaces)
            return E_PENDING;

        const auto phase = stage == ReflectionProbeUpdateStage::DirectFaces
            ? ReflectionProbeSourcePhase::Direct : ReflectionProbeSourcePhase::Bounce;
        mLastFaceFrame = frame;
        const auto observation = cutover_probe_detail::observeFace(
            frame, phase, policy.faceCount() % 6u, policy.config(), mOrigin, mNearClip, mFarClip);
        return mProducer.recordFace(observation, mSource);
    }

    bool idle() const { return mProducer.policy().stage() == ReflectionProbeUpdateStage::Idle; }
    bool poisoned() const { return mProducer.poisoned(); }
    Id lastGeneration() const { return mProducer.policy().lastGeneration(); }
    ReflectionProbeUpdateStage stage() const { return mProducer.policy().stage(); }
    ReflectionProbeNativeGeneration published() const { return mProducer.published(); }

    void cancel()
    {
        mProducer.cancel();
        mSource.reset();
    }

    bool safeToRelease() const
    {
        return (!mProducer.created() && !mProducer.poisoned()) || (idle() && mProducer.retired()) ||
            (mDevice && FAILED(mDevice->GetDeviceRemovedReason()));
    }
};
}
