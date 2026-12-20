// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_atlas.h"
#include "firedodo_native_cloud_commands.h"
#include "firedodo_native_terrain_targets.h"
#include "firedodo_native_terrain_snapshot.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace firedodo_native
{
struct ImpostorBillboardVertex
{
    std::array<float,3> position{};
    std::array<float,2> uv{};
};

struct ImpostorBillboardState
{
    bool depthTest=true,depthWrite=true,cullEnabled=true;
    std::uint32_t depthFunction=0x0203,cullFace=0x0405,frontFace=0x0901;
    std::array<std::uint8_t,4> colorWriteMasks{{15,15,15,15}};
    float minimumAlpha=.01f;
    bool valid() const
    {
        if(depthFunction<0x0200 || depthFunction>0x0207 ||
           (cullFace!=0x0404 && cullFace!=0x0405) ||
           (frontFace!=0x0900 && frontFace!=0x0901) ||
           !std::isfinite(minimumAlpha) || minimumAlpha<0 || minimumAlpha>1) return false;
        return std::all_of(colorWriteMasks.begin(),colorWriteMasks.end(),
            [](std::uint8_t value) { return value<=15; });
    }
};

struct ImpostorBillboardDraw
{
    // A copied lease owns native-generated planes. No GL texture name or pixel
    // input exists at this consumer boundary. Older captures are intentional.
    NativeImpostorAtlasImage image;
    ImpostorIdentity identity;
    std::array<ImpostorBillboardVertex,6> vertices{};
    // Owned row-major matrices; MVP has already converted GL clip depth to D3D.
    std::array<float,16> modelViewProjection{};
    std::array<float,16> textureMatrix{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    ImpostorBillboardState state;
    ImpostorDepthCamera depthCamera;
};

inline bool sameImpostorBillboardIdentity(const ImpostorIdentity& a,const ImpostorIdentity& b)
{
    return a.avatar==b.avatar && a.resource==b.resource &&
        a.generation==b.generation && a.backend==b.backend;
}

// Shared validation of an already owned draw. Diagnostic text is optional and
// cannot change any admission predicate or tolerance. The template also lets
// CPU fixtures exercise these exact checks with a non-GPU lease double.
template<class Draw>
inline bool validImpostorBillboardDraw(const Draw& packetDraw,Id targetFrameId,Id targetBackend,
    std::uint32_t targetWidth,std::uint32_t targetHeight,std::string* validationDiagnostic=nullptr)
{
    if(validationDiagnostic) validationDiagnostic->clear();
    const auto fail=[&](const char* reason) {
        if(validationDiagnostic) { try { *validationDiagnostic=reason; } catch(...) {} }
        return false;
    };
    const auto& key=packetDraw.identity;
    if(!key.valid()) return fail("impostor-main-invalid-draw-identity");
    if(key.backend!=targetBackend) return fail("impostor-main-draw-backend-mismatch");
    if(!packetDraw.image.valid()) return fail("impostor-main-invalid-native-lease");
    if(!sameImpostorBillboardIdentity(key,packetDraw.image.identity())) return fail("impostor-main-native-lease-identity-mismatch");
    if(!packetDraw.image.sourceFrame() || packetDraw.image.sourceFrame()>targetFrameId)
        return fail("impostor-main-native-source-frame-invalid");
    if(!packetDraw.state.valid()) return fail("impostor-main-invalid-billboard-state");
    const auto atlasExtent=packetDraw.image.extent();
    if(!atlasExtent.width || !atlasExtent.height || atlasExtent.width>512 || atlasExtent.height>512)
        return fail("impostor-main-native-atlas-extent-invalid");
    for(float value:packetDraw.modelViewProjection)
        if(!std::isfinite(value)) return fail("impostor-main-nonfinite-mvp");
    for(float value:packetDraw.textureMatrix)
        if(!std::isfinite(value)) return fail("impostor-main-nonfinite-texture-matrix");
    if(packetDraw.depthCamera.enabled) {
        if(!packetDraw.depthCamera.validFor(targetFrameId,{targetWidth,targetHeight}))
            return fail("impostor-main-depth-camera-invalid");
        if(!packetDraw.image.depth()) return fail("impostor-main-source-depth-missing");
        if(!packetDraw.image.depthCamera().enabled) return fail("impostor-main-source-depth-camera-disabled");
        if(!packetDraw.image.depthCamera().validFor(packetDraw.image.sourceFrame(),atlasExtent))
            return fail("impostor-main-source-depth-camera-invalid");
        if(!packetDraw.state.depthTest) return fail("impostor-main-depth-test-disabled");
        if(!packetDraw.state.depthWrite) return fail("impostor-main-depth-write-disabled");
        if(packetDraw.state.depthFunction!=0x0203) return fail("impostor-main-depth-function-not-lequal");
        ImpostorDepthReprojection depthProjection;
        std::string reprojectionDiagnostic;
        bool projectionValid=false;
        try {
            projectionValid=buildImpostorDepthReprojection(packetDraw.image.depthCamera(),packetDraw.depthCamera,
                packetDraw.modelViewProjection,packetDraw.textureMatrix,depthProjection,
                validationDiagnostic?&reprojectionDiagnostic:nullptr);
        } catch(...) {
            // Existing math uses fixed-size values only. An optional failure
            // string allocation must keep the original false result false.
        }
        if(!projectionValid) return fail(reprojectionDiagnostic.empty()?"impostor-main-depth-reprojection-invalid":reprojectionDiagnostic.c_str());
        constexpr std::array<std::array<float,2>,6> canonical{{{{0,0}},{{1,0}},{{1,1}},{{0,0}},{{1,1}},{{0,1}}}};
        for(unsigned vertex=0;vertex<6;++vertex)
            if(packetDraw.vertices[vertex].uv!=canonical[vertex]) return fail("impostor-main-depth-noncanonical-uv");
    }
    for(const auto& vertex:packetDraw.vertices)
    {
        for(float value:vertex.position) if(!std::isfinite(value)) return fail("impostor-main-nonfinite-position");
        for(float value:vertex.uv) if(!std::isfinite(value)) return fail("impostor-main-nonfinite-uv");
        const std::array<float,4> position{{vertex.position[0],vertex.position[1],vertex.position[2],1}};
        const std::array<float,4> uv{{vertex.uv[0],vertex.uv[1],0,1}};
        for(unsigned row=0;row<4;++row)
        {
            float clip=0,texcoord=0;
            for(unsigned lane=0;lane<4;++lane)
            {
                clip+=packetDraw.modelViewProjection[row*4+lane]*position[lane];
                texcoord+=packetDraw.textureMatrix[row*4+lane]*uv[lane];
            }
            if(!std::isfinite(clip)) return fail("impostor-main-nonfinite-transformed-position");
            if(!std::isfinite(texcoord)) return fail("impostor-main-nonfinite-transformed-uv");
        }
    }
    return true;
}

struct ImpostorBillboardFrame
{
    static constexpr std::size_t maxDraws=256,maxStates=64;
    Id frame=0,backend=0;
    std::uint32_t width=0,height=0;
    std::array<float,4> clear{};
    std::vector<ImpostorBillboardDraw> draws;
    bool valid(std::string* validationDiagnostic=nullptr) const
    {
        if(validationDiagnostic) validationDiagnostic->clear();
        const auto fail=[&](const char* reason) {
            if(validationDiagnostic) { try { *validationDiagnostic=reason; } catch(...) {} }
            return false;
        };
        if(!frame || !backend || !width || !height || width>4096 || height>4096 || draws.empty() || draws.size()>maxDraws)
            return fail("impostor-main-frame-context-or-draw-count-invalid");
        for(float value:clear) if(!std::isfinite(value)) return fail("impostor-main-nonfinite-clear");
        for(const auto& packetDraw:draws)
            if(!validImpostorBillboardDraw(packetDraw,frame,backend,width,height,validationDiagnostic)) return false;
        return true;
    }
};

// Exact LLVOAvatar::renderImpostor vertex order. Only `at` is normalized by the
// source. In particular, normalizing the two cross products changes its size.
inline bool captureImpostorBillboardVertices(const std::array<float,3>& center,
    const std::array<float,3>& cameraOrigin,const std::array<float,3>& cameraUp,
    const std::array<float,2>& halfDimensions,std::array<ImpostorBillboardVertex,6>& output)
{
    const auto finite=[](const auto& values) { return std::all_of(values.begin(),values.end(),
        [](float value) { return std::isfinite(value); }); };
    if(!finite(center) || !finite(cameraOrigin) || !finite(cameraUp) || !finite(halfDimensions) ||
       halfDimensions[0]<=0 || halfDimensions[1]<=0) return false;
    std::array<float,3> at{};
    float squared=0;
    for(unsigned lane=0;lane<3;++lane) { at[lane]=center[lane]-cameraOrigin[lane]; squared+=at[lane]*at[lane]; }
    if(!std::isfinite(squared) || squared<=0) return false;
    const float length=std::sqrt(squared);
    for(float& value:at) value/=length;
    const auto cross=[](const std::array<float,3>& a,const std::array<float,3>& b) {
        return std::array<float,3>{{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]}};
    };
    auto left=cross(cameraUp,at),up=cross(at,left);
    for(unsigned lane=0;lane<3;++lane) { left[lane]*=halfDimensions[0]; up[lane]*=halfDimensions[1]; }
    std::array<ImpostorBillboardVertex,6> candidate{};
    constexpr std::array<std::array<float,2>,6> uv{{{{0,0}},{{1,0}},{{1,1}},{{0,0}},{{1,1}},{{0,1}}}};
    for(unsigned vertex=0;vertex<6;++vertex)
    {
        candidate[vertex].uv=uv[vertex];
        for(unsigned lane=0;lane<3;++lane)
            candidate[vertex].position[lane]=center[lane]+(uv[vertex][0]==0?left[lane]:-left[lane])+
                (uv[vertex][1]==0?-up[lane]:up[lane]);
        if(!finite(candidate[vertex].position)) return false;
    }
    output=std::move(candidate); return true;
}

inline const char* nativeImpostorBillboardShader()
{
    // Linden Research deferred/impostorV/F transcription, LGPL 2.1. The native
    // atlas has D3D raster row order; source GL UVs refer to bottom-first rows.
    return R"(
cbuffer ImpostorConstants:register(b0) {
    row_major float4x4 modelViewProjection;
    row_major float4x4 textureMatrix;
    float4 drawData;
};
Texture2D<float4> diffuseMap:register(t0);
Texture2D<float4> specularMap:register(t1);
Texture2D<float4> normalMap:register(t2);
#ifdef FIREDODO_IMPOSTOR_PBR
Texture2D<float4> emissiveMap:register(t5);
#endif
SamplerState diffuseSampler:register(s0);
SamplerState dataSampler:register(s1);
struct VIn { float3 position:POSITION; float2 uv:TEXCOORD0; };
struct VOut { float4 position:SV_Position; float2 uv:TEXCOORD0; };
VOut vs(VIn input) {
    VOut output; output.position=mul(modelViewProjection,float4(input.position,1));
    output.uv=mul(textureMatrix,float4(input.uv,0,1)).xy;
    output.uv.y=1-output.uv.y;
    return output;
}
struct POut { float4 diffuse:SV_Target0; float4 specular:SV_Target1;
    float4 normal:SV_Target2;
#ifdef FIREDODO_IMPOSTOR_EMISSIVE
    float4 emissive:SV_Target3;
#endif
};
POut ps(VOut input) {
    POut output; float4 color=diffuseMap.Sample(diffuseSampler,input.uv);
    clip(color.a-drawData.x);
    output.diffuse=float4(color.rgb,0);
    output.specular=specularMap.Sample(dataSampler,input.uv);
    output.normal=float4(normalMap.Sample(dataSampler,input.uv).xyz,.34);
#ifdef FIREDODO_IMPOSTOR_PBR
    // The material tag is discrete; never interpolate it across PBR/legacy
    // boundaries. RGB/normal filtering keeps the established source policy.
    float materialFlag=normalMap.Sample(diffuseSampler,input.uv).w;
    bool pbr=drawData.w>.5 && abs(materialFlag-.67)<.1;
    if(pbr) output.normal.w=materialFlag;
#endif
#ifdef FIREDODO_IMPOSTOR_EMISSIVE
    output.emissive=0;
#ifdef FIREDODO_IMPOSTOR_PBR
    if(pbr) output.emissive=emissiveMap.Sample(dataSampler,input.uv);
#endif
#endif
    return output;
}
)";
}

// Native depth-enabled improvement, separate from the stock planar shader.
// Shared camera origin makes the source ray warp independent of source depth;
// translation/disocclusion is rejected by the CPU contract before allocation.
inline const char* nativeImpostorDepthBillboardShader()
{
    return R"(
cbuffer ImpostorConstants:register(b0) {
    row_major float4x4 modelViewProjection;
    row_major float4x4 textureMatrix;
    float4 drawData;
    row_major float4x4 inverseSourceProjection;
    row_major float4x4 sourceEyeToMainClip;
    row_major float4x4 sourceEyeToMainEye;
};
Texture2D<float4> diffuseMap:register(t0);
Texture2D<float4> specularMap:register(t1);
Texture2D<float4> normalMap:register(t2);
#ifdef FIREDODO_IMPOSTOR_PBR
Texture2D<float4> emissiveMap:register(t5);
#endif
Texture2D<float> sourceDepth:register(t3);
#ifdef FIREDODO_IMPOSTOR_GEOMETRY
Texture2D<float4> sourceGeometry:register(t4);
#endif
SamplerState diffuseSampler:register(s0);
SamplerState dataSampler:register(s1);
struct VIn { float2 uv:TEXCOORD0; };
struct VOut { float4 position:SV_Position; float2 uv:TEXCOORD0; };
VOut vs(VIn input) {
    VOut output;
    float4 eye=mul(inverseSourceProjection,float4(input.uv*2-1,.5,1)); eye/=eye.w;
    float4 mainClip=mul(sourceEyeToMainClip,eye);
    // Actual depth is produced by the fragment. A reference plane must not
    // near/far-clip visible geometry whose real depth is inside the main view.
    output.position=float4(mainClip.xy,mainClip.w*.5,mainClip.w);
    output.uv=input.uv; return output;
}
struct POut { float4 diffuse:SV_Target0; float4 specular:SV_Target1;
    float4 normal:SV_Target2;
#ifdef FIREDODO_IMPOSTOR_EMISSIVE
    float4 emissive:SV_Target3;
#endif
    float depth:SV_Depth;
};
POut ps(VOut input) {
    POut output;
    clip(input.uv); clip(1-input.uv);
    float2 nativeUv=float2(input.uv.x,1-input.uv.y);
    float4 color=diffuseMap.Sample(diffuseSampler,nativeUv);
    float depth=sourceDepth.SampleLevel(diffuseSampler,nativeUv,0);
    float4 geometry=0; bool geometric=false;
    uint width,height; normalMap.GetDimensions(width,height);
    int2 sourcePoint=clamp((int2)floor(nativeUv*float2(width,height)),int2(0,0),int2(width,height)-1);
#ifdef FIREDODO_IMPOSTOR_GEOMETRY
    if(drawData.z>.5) {
        // One explicit addressed texel owns coverage, D24 and provenance,
        // including exact point ties and the clamped source-frustum border.
        color=diffuseMap.Load(int3(sourcePoint,0));
        depth=sourceDepth.Load(int3(sourcePoint,0));
        geometry=sourceGeometry.Load(int3(sourcePoint,0));
        if(geometry.w!=0) {
            if(!all(isfinite(geometry)) || geometry.w!=1 || geometry.z<1 ||
               geometry.z>16777216 || geometry.z!=floor(geometry.z)) discard;
            geometric=true;
        }
    }
#endif
    clip(color.a-drawData.x);
    // Point depth and point diffuse select the identical addressed source
    // texel, while reconstruction retains this fragment's continuous ray UV.
    if(!isfinite(depth) || depth>=drawData.y) discard;
    if(geometric) {
        // Raster z/w is affine within the selected source triangle. The
        // stored derivatives use native pixels: +x right and +y down. Continue
        // that actual depth plane, never a plane inferred from shading normals.
        float2 offset=nativeUv*float2(width,height)-(float2(sourcePoint)+.5);
        depth+=dot(geometry.xy,offset);
        if(!isfinite(depth) || depth<0 || depth>=1) discard;
    }
    float4 eye=mul(inverseSourceProjection,float4(input.uv*2-1,depth,1));
    if(!all(isfinite(eye)) || eye.w<=1e-8) discard;
    eye/=eye.w;
    float4 mainClip=mul(sourceEyeToMainClip,eye);
    if(!all(isfinite(mainClip)) || mainClip.w<=1e-5 || mainClip.z<0 || mainClip.z>mainClip.w) discard;
    float4 packed=normalMap.Sample(dataSampler,nativeUv);
    // Encoded normals must not interpolate with the cleared atlas background.
    // Keep the original hardware-linear result in fully covered interiors. At a
    // cutout edge, renormalize its footprint over actual source coverage only.
    float2 samplePosition=nativeUv*float2(width,height)-.5;
    int2 first=(int2)floor(samplePosition);
    float2 fraction=frac(samplePosition);
    float4 coveredPacked=0; float coveredWeight=0; bool allCovered=true;
    [unroll] for(int y=0;y<2;++y) [unroll] for(int x=0;x<2;++x) {
        // UV is clipped to [0,1], so only -1 and extent can fall outside.
        // MIRROR maps these first border texels exactly like this clamp.
        int2 tap=clamp(first+int2(x,y),int2(0,0),int2(width,height)-1);
        float alpha=diffuseMap.Load(int3(tap,0)).a;
        float tapDepth=sourceDepth.Load(int3(tap,0));
        bool covered=alpha>=drawData.x && isfinite(tapDepth) && tapDepth>=0 && tapDepth<drawData.y;
#ifdef FIREDODO_IMPOSTOR_GEOMETRY
        if(geometric) {
            // Do not manufacture a normal between two different geometric
            // faces. Smooth interpolation inside this triangle is preserved;
            // source pixels without provenance keep the established path.
            float4 provenance=sourceGeometry.Load(int3(tap,0));
            covered=covered && all(isfinite(provenance)) && provenance.w==1 && provenance.z==geometry.z;
        }
#endif
        allCovered=allCovered && covered;
        if(covered) {
            float weight=(x?fraction.x:1-fraction.x)*(y?fraction.y:1-fraction.y);
            coveredPacked+=normalMap.Load(int3(tap,0))*weight;
            coveredWeight+=weight;
        }
    }
    if(!allCovered) {
        float4 fallback=normalMap.SampleLevel(diffuseSampler,nativeUv,0);
#ifdef FIREDODO_IMPOSTOR_GEOMETRY
        if(drawData.z>.5) fallback=normalMap.Load(int3(sourcePoint,0));
#endif
        packed=coveredWeight>0?coveredPacked/coveredWeight:fallback;
    }
    // A single-output fullbright source can own coverage/depth while leaving
    // the entire normal plane unwritten. All-zero packed data lies outside
    // the spherical encoding disk; preserve those zero channels like the
    // stock planar impostor fragment instead of inventing a back-pole normal.
    float2 mainEncoded=0;
    if(!all(packed==0)) {
        float2 encoded=packed.xy*4-2; float f=dot(encoded,encoded);
        float3 normal=float3(encoded*sqrt(max(1-f*.25,0)),1-f*.5);
        normal=mul((float3x3)sourceEyeToMainEye,normal);
        float squared=dot(normal,normal);
        if(!isfinite(squared) || squared<=1e-12) discard;
        normal*=rsqrt(squared);
        float denominator=sqrt(max(8*normal.z+8,0));
        // A rotated valid normal may hit the back pole exactly; choose a
        // defined equivalent encoding rather than dividing zero by zero.
        mainEncoded=denominator>1e-6?normal.xy/denominator+.5:float2(.5,1);
    }
    output.diffuse=float4(color.rgb,0);
    output.specular=specularMap.Sample(dataSampler,nativeUv);
    output.normal=float4(mainEncoded,packed.z,.34);
#ifdef FIREDODO_IMPOSTOR_PBR
    float materialFlag=normalMap.Load(int3(sourcePoint,0)).w;
    bool pbr=drawData.w>.5 && abs(materialFlag-.67)<.1;
    if(pbr) output.normal.w=materialFlag;
#endif
#ifdef FIREDODO_IMPOSTOR_EMISSIVE
    output.emissive=0;
#ifdef FIREDODO_IMPOSTOR_PBR
    if(pbr) output.emissive=emissiveMap.Sample(dataSampler,nativeUv);
#endif
#endif
    output.depth=mainClip.z/mainClip.w;
    return output;
}
)";
}

// One immutable main-view frame, one submission, with retained native atlas
// leases. The caller retains this owner and readback destinations until the
// actual consumer fence retires (or device teardown). No destructor wait and
// no reuse/cancellation of an uncertain submission is permitted.
class NativeImpostorBillboardFrame
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    struct Pipeline { ImpostorBillboardState state; bool depth=false; Com<ID3D12PipelineState> value; };
    struct State
    {
        Com<ID3D12Device> device;
        TerrainPipelineConfig config;
        ImpostorBillboardFrame frame;
        CloudCommandContext commands;
        TerrainTargetSet targets;
        Com<ID3D12RootSignature> root;
        Com<ID3D12DescriptorHeap> srvs;
        Com<ID3D12Resource> constants,vertices;
        std::vector<Pipeline> pipelines;
        std::vector<std::size_t> drawPipelines;
        D3D12_VERTEX_BUFFER_VIEW vertexView{};
        unsigned srvStride=0,textureCount=3,constantStride=256;
        bool poisoned=false,recorded=false,submitted=false,output=false;
    };
    std::unique_ptr<State> m;
    static bool samePipeline(const ImpostorBillboardState& a,const ImpostorBillboardState& b)
    {
        return a.depthTest==b.depthTest && a.depthWrite==b.depthWrite && a.depthFunction==b.depthFunction &&
            a.cullEnabled==b.cullEnabled && a.cullFace==b.cullFace && a.frontFace==b.frontFace &&
            a.colorWriteMasks==b.colorWriteMasks;
    }
    static unsigned sourcePlaneCount(const ImpostorBillboardDraw& draw)
    {
        return draw.image.materialPlaneCount()+(draw.depthCamera.enabled?(draw.image.geometry()?2u:1u):0u);
    }
    static ID3D12Resource* sourcePlane(const ImpostorBillboardDraw& draw,unsigned plane)
    {
        const auto materials=draw.image.materialPlaneCount();
        if(plane<materials) return draw.image.color(plane);
        if(plane==materials) return draw.depthCamera.enabled?draw.image.depth():nullptr;
        return draw.depthCamera.enabled?draw.image.geometry():nullptr;
    }
    static DXGI_FORMAT sourcePlaneFormat(const ImpostorBillboardDraw& draw,unsigned plane)
    {
        const auto materials=draw.image.materialPlaneCount();
        return plane<materials?draw.image.format(plane):plane==materials?DXGI_FORMAT_R24G8_TYPELESS:impostorGeometryMetadataFormat;
    }
    // Shader slots stay fixed for old draws even in a mixed frame: the sparse
    // optional emissive slot cannot change depth/geometry descriptor identity.
    static ID3D12Resource* sourceSrv(const ImpostorBillboardDraw& draw,unsigned slot)
    {
        if(slot==5) return draw.image.color(3);
        if(slot==4) return draw.depthCamera.enabled?draw.image.geometry():nullptr;
        if(slot==3) return draw.depthCamera.enabled?draw.image.depth():nullptr;
        return draw.image.color(slot);
    }
    static HRESULT upload(ID3D12Device* device,const void* data,std::size_t size,Com<ID3D12Resource>& output)
    {
        if(!data || !size) return E_INVALIDARG;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=size; desc.Height=1; desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output)); if(FAILED(hr)) return hr;
        void* mapped=nullptr; const D3D12_RANGE empty={0,0};
        hr=output->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(mapped,data,size); const D3D12_RANGE written={0,size}; output->Unmap(0,&written); return S_OK;
    }
    static HRESULT preflight(ID3D12Device* device,const ImpostorBillboardFrame& frame,std::string* diagnostic)
    {
        const auto reject=[&](const char* reason) { if(diagnostic) *diagnostic=reason; return E_INVALIDARG; };
        if(!device || !frame.valid()) return reject("invalid-impostor-billboard-frame-or-atlas-generation");
        std::array<const ImpostorBillboardDraw*,ImpostorBillboardFrame::maxStates> distinct{};
        std::size_t stateCount=0;
        for(std::size_t at=0;at<frame.draws.size();++at)
        {
            const auto& draw=frame.draws[at];
            if(!draw.image.matchesDevice(device)) return reject("impostor-atlas-device-mismatch");
            auto* fence=draw.image.completionFence(); const auto value=draw.image.completionValue();
            if(!fence || !value || value==UINT64_MAX) return reject("missing-impostor-atlas-retirement-ticket");
            const auto completed=fence->GetCompletedValue();
            if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
            if(completed<value) return reject("impostor-atlas-producer-not-retired");
            const auto extent=draw.image.extent();
            const auto materials=draw.image.materialPlaneCount();
            if((materials!=3 && materials!=4) || draw.image.preservesPbrMaterials()!=(materials==4))
                return reject("invalid-impostor-atlas-material-contract");
            for(unsigned plane=0;plane<sourcePlaneCount(draw);++plane)
            {
                auto* resource=sourcePlane(draw,plane);
                const auto format=sourcePlaneFormat(draw,plane);
                if(!resource) return reject("invalid-impostor-atlas-plane-format");
                Com<ID3D12Device> resourceDevice;
                const HRESULT deviceResult=resource->GetDevice(IID_PPV_ARGS(&resourceDevice));
                if(FAILED(deviceResult)) return deviceResult;
                if(resourceDevice.Get()!=device) return reject("impostor-atlas-plane-device-mismatch");
                const auto desc=resource->GetDesc();
                if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width!=extent.width ||
                   desc.Height!=extent.height || desc.DepthOrArraySize!=1 || desc.MipLevels!=1 ||
                   desc.SampleDesc.Count!=1 || desc.Format!=format ||
                   (plane==materials+1 && desc.SampleDesc.Quality!=0) ||
                   (desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)) return reject("invalid-impostor-atlas-plane-description");
                for(unsigned prior=0;prior<plane;++prior)
                    if(resource==sourcePlane(draw,prior)) return reject("aliased-impostor-atlas-planes");
                for(std::size_t previous=0;previous<at;++previous)
                {
                    const auto& other=frame.draws[previous];
                    if(sameImpostorBillboardIdentity(draw.identity,other.identity)) continue;
                    for(unsigned prior=0;prior<sourcePlaneCount(other);++prior)
                        if(resource==sourcePlane(other,prior)) return reject("aliased-distinct-impostor-generations");
                }
            }
            for(std::size_t previous=0;previous<at;++previous)
                if(frame.draws[previous].identity.avatar==draw.identity.avatar &&
                   !sameImpostorBillboardIdentity(frame.draws[previous].identity,draw.identity))
                    return reject("mixed-impostor-avatar-generations");
            if(std::none_of(distinct.begin(),distinct.begin()+stateCount,[&](const auto* other) {
                return other->depthCamera.enabled==draw.depthCamera.enabled && samePipeline(other->state,draw.state); }))
            {
                if(stateCount>=distinct.size()) return reject("impostor-billboard-state-limit");
                distinct[stateCount++]=&draw;
            }
        }
        return S_OK;
    }
public:
    NativeImpostorBillboardFrame()=default;
    NativeImpostorBillboardFrame(const NativeImpostorBillboardFrame&)=delete;
    NativeImpostorBillboardFrame& operator=(const NativeImpostorBillboardFrame&)=delete;
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,const TerrainPipelineConfig& config,
        const ImpostorBillboardFrame& frame,std::string* diagnostic=nullptr)
    {
        if(diagnostic) diagnostic->clear();
        if(m) return E_UNEXPECTED;
        if(!config.valid()) return E_INVALIDARG;
        if(!config.emissive && std::any_of(frame.draws.begin(),frame.draws.end(),[](const auto& draw) {
            return draw.image.preservesPbrMaterials(); })) return E_INVALIDARG;
        try
        {
            HRESULT hr=preflight(device,frame,diagnostic); if(FAILED(hr)) return hr;
            auto candidate=std::make_unique<State>(); candidate->device=device;
            candidate->config=config; candidate->frame=frame;
            hr=candidate->commands.create(device,queue); if(FAILED(hr)) return hr;
            const bool depthEnabled=std::any_of(frame.draws.begin(),frame.draws.end(),[](const auto& draw) { return draw.depthCamera.enabled; });
            const bool geometryEnabled=std::any_of(frame.draws.begin(),frame.draws.end(),[](const auto& draw) {
                return draw.depthCamera.enabled && draw.image.geometry(); });
            const bool planarEnabled=std::any_of(frame.draws.begin(),frame.draws.end(),[](const auto& draw) { return !draw.depthCamera.enabled; });
            const bool pbrEnabled=std::any_of(frame.draws.begin(),frame.draws.end(),[](const auto& draw) { return draw.image.preservesPbrMaterials(); });
            candidate->constantStride=depthEnabled?512:256; candidate->textureCount=pbrEnabled?6:(geometryEnabled?5:(depthEnabled?4:3));
            std::array<Com<ID3DBlob>,2> vertex,pixel; Com<ID3DBlob> error,serialized;
            const auto report=[&](HRESULT value) {
                if(FAILED(value) && diagnostic && error)
                    diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
                return value;
            };
            for(unsigned variant=0;variant<2;++variant) {
                if(variant?!depthEnabled:!planarEnabled) continue;
                std::string shader=config.emissive?"#define FIREDODO_IMPOSTOR_EMISSIVE 1\n":"";
                if(pbrEnabled) shader+="#define FIREDODO_IMPOSTOR_PBR 1\n";
                if(variant && geometryEnabled) shader+="#define FIREDODO_IMPOSTOR_GEOMETRY 1\n";
                shader+=variant?nativeImpostorDepthBillboardShader():nativeImpostorBillboardShader();
                error.Reset(); hr=D3DCompile(shader.data(),shader.size(),"native-impostor-billboard",nullptr,nullptr,
                    "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex[variant],&error); if(FAILED(hr)) return report(hr);
                error.Reset(); hr=D3DCompile(shader.data(),shader.size(),"native-impostor-billboard",nullptr,nullptr,
                    "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel[variant],&error); if(FAILED(hr)) return report(hr);
            }
            D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,candidate->textureCount,0,0,0};
            D3D12_ROOT_PARAMETER roots[2]={}; roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
            roots[0].Descriptor={0,0}; roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
            roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            roots[1].DescriptorTable={1,&range}; roots[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            D3D12_STATIC_SAMPLER_DESC samplers[2]={};
            for(unsigned at=0;at<2;++at)
            {
                samplers[at].Filter=at?D3D12_FILTER_MIN_MAG_MIP_LINEAR:D3D12_FILTER_MIN_MAG_MIP_POINT;
                samplers[at].AddressU=samplers[at].AddressV=samplers[at].AddressW=D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
                samplers[at].ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS; samplers[at].MaxLOD=D3D12_FLOAT32_MAX;
                samplers[at].ShaderRegister=at; samplers[at].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            }
            D3D12_ROOT_SIGNATURE_DESC root={2,roots,2,samplers,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
            error.Reset(); hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
            if(FAILED(hr)) return report(hr);
            hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
                IID_PPV_ARGS(&candidate->root)); if(FAILED(hr)) return hr;
            const D3D12_INPUT_ELEMENT_DESC input[]={
                {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(ImpostorBillboardVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
                {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(ImpostorBillboardVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
            std::vector<ImpostorBillboardVertex> vertices;
            std::vector<std::uint8_t> constants(frame.draws.size()*candidate->constantStride,0);
            for(std::size_t at=0;at<frame.draws.size();++at)
            {
                const auto& draw=frame.draws[at];
                auto existing=std::find_if(candidate->pipelines.begin(),candidate->pipelines.end(),
                    [&](const Pipeline& pipeline) { return pipeline.depth==draw.depthCamera.enabled && samePipeline(pipeline.state,draw.state); });
                std::size_t index=static_cast<std::size_t>(existing-candidate->pipelines.begin());
                if(existing==candidate->pipelines.end())
                {
                    const auto& state=draw.state;
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={}; desc.pRootSignature=candidate->root.Get();
                    const unsigned variant=draw.depthCamera.enabled?1:0;
                    desc.VS={vertex[variant]->GetBufferPointer(),vertex[variant]->GetBufferSize()};
                    desc.PS={pixel[variant]->GetBufferPointer(),pixel[variant]->GetBufferSize()};
                    desc.InputLayout={input+(variant?1:0),variant?1u:2u}; desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
                    desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                    desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; desc.RasterizerState.DepthClipEnable=TRUE;
                    desc.RasterizerState.CullMode=!state.cullEnabled?D3D12_CULL_MODE_NONE:
                        state.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
                    desc.RasterizerState.FrontCounterClockwise=state.frontFace==0x0901?TRUE:FALSE;
                    desc.BlendState.IndependentBlendEnable=TRUE;
                    for(unsigned plane=0;plane<config.targets();++plane)
                    {
                        auto& blend=desc.BlendState.RenderTarget[plane]; blend.BlendEnable=FALSE;
                        blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
                        blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
                        blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
                        blend.RenderTargetWriteMask=state.colorWriteMasks[plane]; desc.RTVFormats[plane]=config.format(plane);
                    }
                    desc.DepthStencilState.DepthEnable=state.depthTest;
                    desc.DepthStencilState.DepthWriteMask=state.depthTest && state.depthWrite?D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
                    desc.DepthStencilState.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(state.depthFunction-0x0200+1);
                    desc.NumRenderTargets=config.targets(); desc.DSVFormat=DXGI_FORMAT_D32_FLOAT;
                    Pipeline pipeline; pipeline.state=state; pipeline.depth=draw.depthCamera.enabled;
                    hr=device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pipeline.value)); if(FAILED(hr)) return hr;
                    candidate->pipelines.push_back(std::move(pipeline));
                }
                candidate->drawPipelines.push_back(index);
                vertices.insert(vertices.end(),draw.vertices.begin(),draw.vertices.end());
                std::array<float,84> data{};
                std::copy(draw.modelViewProjection.begin(),draw.modelViewProjection.end(),data.begin());
                std::copy(draw.textureMatrix.begin(),draw.textureMatrix.end(),data.begin()+16); data[32]=draw.state.minimumAlpha;
                data[35]=draw.image.preservesPbrMaterials()?1.f:0.f;
                if(draw.depthCamera.enabled) {
                    ImpostorDepthReprojection projection;
                    if(!buildImpostorDepthReprojection(draw.image.depthCamera(),draw.depthCamera,
                        draw.modelViewProjection,draw.textureMatrix,projection,diagnostic)) return E_INVALIDARG;
                    data[33]=impostorMaskWindowZ;
                    data[34]=draw.image.geometry()?1.f:0.f;
                    std::copy(projection.inverseSourceProjection.begin(),projection.inverseSourceProjection.end(),data.begin()+36);
                    std::copy(projection.sourceEyeToMainClip.begin(),projection.sourceEyeToMainClip.end(),data.begin()+52);
                    std::copy(projection.sourceEyeToMainEye.begin(),projection.sourceEyeToMainEye.end(),data.begin()+68);
                }
                std::memcpy(constants.data()+at*candidate->constantStride,data.data(),sizeof(float)*(draw.depthCamera.enabled?84:36));
            }
            hr=upload(device,constants.data(),constants.size(),candidate->constants); if(FAILED(hr)) return hr;
            hr=upload(device,vertices.data(),vertices.size()*sizeof(ImpostorBillboardVertex),candidate->vertices); if(FAILED(hr)) return hr;
            candidate->vertexView={candidate->vertices->GetGPUVirtualAddress(),
                static_cast<UINT>(vertices.size()*sizeof(ImpostorBillboardVertex)),sizeof(ImpostorBillboardVertex)};
            D3D12_DESCRIPTOR_HEAP_DESC descriptors={}; descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            descriptors.NumDescriptors=static_cast<UINT>(frame.draws.size()*candidate->textureCount); descriptors.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            hr=device->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(&candidate->srvs)); if(FAILED(hr)) return hr;
            candidate->srvStride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            auto handle=candidate->srvs->GetCPUDescriptorHandleForHeapStart();
            for(const auto& draw:frame.draws) for(unsigned plane=0;plane<candidate->textureCount;++plane)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC srv={};
                srv.Format=plane==5?DXGI_FORMAT_R16G16B16A16_FLOAT:plane==4?impostorGeometryMetadataFormat:plane==3?DXGI_FORMAT_R24_UNORM_X8_TYPELESS:draw.image.format(plane);
                srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srv.Texture2D.MipLevels=1;
                auto* source=sourceSrv(draw,plane);
                device->CreateShaderResourceView(source,&srv,handle);
                handle.ptr+=candidate->srvStride;
            }
            // Declare the exact clear already used by record(); retain every
            // unfiltered debug message instead of generating warning820 for
            // each otherwise valid planar/depth consumer color allocation.
            hr=candidate->targets.prepare(device,config,frame.width,frame.height,DXGI_FORMAT_D32_FLOAT,&frame.clear);
            if(FAILED(hr)) return hr;
            // All atlas/output alias admission precedes the first GPU command.
            for(const auto& draw:frame.draws) for(unsigned plane=0;plane<sourcePlaneCount(draw);++plane)
                for(unsigned target=0;target<candidate->targets.planes();++target)
                    if(sourcePlane(draw,plane)==candidate->targets.resource(target)) return E_INVALIDARG;
            m=std::move(candidate); return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch(...) { return E_FAIL; }
    }
    HRESULT record()
    {
        if(!m || m->poisoned || m->recorded || m->submitted || m->output) return E_UNEXPECTED;
        HRESULT hr=preflight(m->device.Get(),m->frame,nullptr); if(FAILED(hr)) return hr;
        hr=m->commands.begin(m->pipelines.front().value.Get()); if(FAILED(hr)) return hr;
        m->poisoned=true;
        hr=m->targets.reserve(m->commands.fence(),m->commands.recordingValue()); if(FAILED(hr)) return hr;
        auto* list=m->commands.list();
        D3D12_CPU_DESCRIPTOR_HANDLE rtvs[4]={};
        for(unsigned plane=0;plane<m->config.targets();++plane)
        {
            rtvs[plane]=m->targets.rtv(plane); list->ClearRenderTargetView(rtvs[plane],m->frame.clear.data(),0,nullptr);
        }
        const auto depth=m->targets.dsv(); list->ClearDepthStencilView(depth,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
        list->OMSetRenderTargets(m->config.targets(),rtvs,FALSE,&depth);
        const D3D12_VIEWPORT viewport={0,0,static_cast<float>(m->frame.width),static_cast<float>(m->frame.height),0,1};
        const D3D12_RECT scissor={0,0,static_cast<LONG>(m->frame.width),static_cast<LONG>(m->frame.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->SetGraphicsRootSignature(m->root.Get());
        ID3D12DescriptorHeap* heaps[]={m->srvs.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); list->IASetVertexBuffers(0,1,&m->vertexView);
        auto textures=m->srvs->GetGPUDescriptorHandleForHeapStart();
        for(std::size_t at=0;at<m->frame.draws.size();++at)
        {
            list->SetPipelineState(m->pipelines[m->drawPipelines[at]].value.Get());
            list->SetGraphicsRootConstantBufferView(0,m->constants->GetGPUVirtualAddress()+at*m->constantStride);
            list->SetGraphicsRootDescriptorTable(1,textures);
            list->DrawInstanced(6,1,static_cast<UINT>(at*6),0); textures.ptr+=m->textureCount*m->srvStride;
        }
        for(unsigned plane=0;plane<m->targets.planes();++plane)
        {
            D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition={m->targets.resource(plane),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                plane==m->config.targets()?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,
                D3D12_RESOURCE_STATE_COPY_SOURCE}; list->ResourceBarrier(1,&barrier);
        }
        m->poisoned=false; m->recorded=m->output=true; return S_OK;
    }
    ID3D12GraphicsCommandList* readbackCommands() const { return m && !m->poisoned && m->recorded?m->commands.list():nullptr; }
    ID3D12Resource* output(unsigned plane) const { return m && !m->poisoned && m->output && plane<m->config.targets()?m->targets.resource(plane):nullptr; }
    ID3D12Resource* depthOutput() const { return m && !m->poisoned && m->output?m->targets.depth():nullptr; }
    HRESULT snapshot(TerrainOutputSnapshot& output)
    {
        if(!m || m->poisoned || !m->recorded) return E_UNEXPECTED;
        std::array<ID3D12Resource*,5> planes{};
        for(unsigned at=0;at<m->targets.planes();++at) planes[at]=m->targets.resource(at);
        HRESULT hr=output.create(m->device.Get(),m->config,planes.data(),m->targets.planes());
        return SUCCEEDED(hr)?output.record(m->commands.list(),planes.data(),m->targets.planes()):hr;
    }
    HRESULT submit()
    {
        if(!m || m->poisoned || !m->recorded || m->submitted) return E_UNEXPECTED;
        m->recorded=false; m->submitted=true; const HRESULT hr=m->commands.submit();
        if(FAILED(hr)) { m->poisoned=true; m->output=false; } return hr;
    }
    HRESULT ready()
    {
        if(!m || m->poisoned || !m->submitted) return E_UNEXPECTED;
        const HRESULT hr=m->commands.ready();
        if(FAILED(hr) && m->commands.poisoned()) { m->poisoned=true; m->output=false; } return hr;
    }
    HRESULT wait(DWORD timeout=5000)
    {
        if(!m || m->poisoned || !m->submitted) return E_UNEXPECTED;
        const HRESULT hr=m->commands.wait(timeout);
        if(FAILED(hr) && m->commands.poisoned()) { m->poisoned=true; m->output=false; } return hr;
    }
    Id frame() const { return m?m->frame.frame:0; }
    Id backend() const { return m?m->frame.backend:0; }
    Extent extent() const { return m?Extent{m->frame.width,m->frame.height}:Extent{}; }
    std::size_t drawCount() const { return m?m->frame.draws.size():0; }
    bool poisoned() const { return m && (m->poisoned || m->commands.poisoned()); }
    ID3D12Fence* completionFence() const { return m?m->commands.fence():nullptr; }
    UINT64 completionValue() const { return m?m->commands.submitted():0; }
};
}
