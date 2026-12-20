// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_fullbright_shiny.h"
#include "firedodo_native_alpha_scene_recording.h"
#include "firedodo_native_pbr_lighting.h"
#include "firedodo_native_probe_ordinary_receiver.h"
#include "firedodo_native_pbr_probe_resources.h"
#include "firedodo_native_legacy_probe_shader.h"
#include "firedodo_native_sky_upload.h"
#include "firedodo_native_reflection_probe_cube_input.h"
#include "firedodo_native_spatial_probe_resources.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <stdexcept>
#include <d3dcompiler.h>
#include <wrl/client.h>

namespace firedodo_native
{
// Native transcription of Linden Research fullbrightShinyV/F and the ordinary
// legacy reflection provider, LGPL 2.1. Gloss is exactly zero, tc is zero and
// transparent is false, so the source SSR utility has zero confidence and
// never samples history. No scene exposure, LUT, lighting, AO or fog is added.
inline const char* nativeFullbrightShinyShader()
{
    static const std::string source=std::string(R"(
cbuffer ShinyConstants:register(b0) {
    row_major float4x4 modelViewProjection; row_major float4x4 modelView;
    row_major float3x4 normalTransform;
    float4 textureRow0; float4 textureRow1;
    float4 environment0; float4 environment1; float4 environment2;
    float4 defaultProbe; float4 drawData; uint4 textureSwizzle;
};
Texture2D<float4> diffuseMap:register(t0); StructuredBuffer<float4> skinRows:register(t1);
TextureCube<float4> radianceMap:register(t2);
TextureCubeArray<float4> pbrProbeRadiance:register(t3);
TextureCubeArray<float4> alphaProbeIrradiance:register(t4);
ByteAddressBuffer alphaProbeVolume:register(t5);
SamplerState diffuseSampler:register(s0); SamplerState probeSampler:register(s1);
)")+nativeAlphaProbeFunctions()+nativePbrProbeFunctions()+nativeLegacySpatialProbeFunctions()+R"(
float3 srgbToLinear(float3 value) {
    return lerp(value/12.92,pow(max(0,(value+.055)/1.055),2.4),step(.04045,value));
}
float4x4 objectSkin(float4 packed) {
    float4 weights=frac(packed); weights/=dot(weights,float4(1,1,1,1));
    uint4 joints=(uint4)clamp(floor(packed),0,109);
    float4 row0=0,row1=0,row2=0;
    [unroll] for(uint lane=0;lane<4;++lane) {
        if(weights[lane]==0) continue;
        uint base=joints[lane]*3;
        row0+=skinRows[base]*weights[lane]; row1+=skinRows[base+1]*weights[lane];
        row2+=skinRows[base+2]*weights[lane];
    }
    return float4x4(row0,row1,row2,float4(0,0,0,1));
}
struct VIn { float3 position:POSITION; float3 normal:NORMAL; float2 uv:TEXCOORD0;
    float4 color:COLOR0; float4 weights:BLENDWEIGHT0; };
struct VOut { float4 position:SV_Position; float3 eye:TEXCOORD0; float3 normal:TEXCOORD1;
    float2 uv:TEXCOORD2; float4 color:COLOR0; };
VOut vs(VIn input) {
    VOut output; float4 p=float4(input.position,1);
    if(drawData.x>.5) {
        float4x4 skin=objectSkin(input.weights);
        float4 eye=mul(modelView,mul(skin,p));
        output.position=mul(modelViewProjection,eye); output.eye=eye.xyz;
        float4 endpoint=mul(modelView,mul(skin,float4(input.normal+input.position,1)));
        output.normal=normalize(endpoint.xyz-eye.xyz);
    } else {
        output.position=mul(modelViewProjection,p); output.eye=mul(modelView,p).xyz;
        output.normal=normalize(mul(normalTransform,float4(input.normal,0)));
    }
    float4 uv=float4(input.uv,0,1);
    output.uv=float2(dot(textureRow0,uv),dot(textureRow1,uv));
    output.color=input.color; return output;
}
float swizzleValue(float4 value,uint selector) {
    if(selector==4) return 0; if(selector==5) return 1; return value[selector];
}
float3 defaultProbeDirection(float3 eye,float3 direction) {
    float3 toCenter=defaultProbe.xyz-eye;
    float along=dot(toCenter,direction);
    float perpendicular=dot(toCenter,toCenter)-along*along;
    float distance=along+sqrt(max(0,defaultProbe.w*defaultProbe.w-perpendicular));
    float3 fromProbe=eye+direction*distance-defaultProbe.xyz;
    return float3(dot(environment0.xyz,fromProbe),dot(environment1.xyz,fromProbe),
        dot(environment2.xyz,fromProbe));
}
float4 ps(VOut input):SV_Target {
    float4 tap=diffuseMap.Sample(diffuseSampler,input.uv);
    float3 sampled=float3(swizzleValue(tap,textureSwizzle.x),swizzleValue(tap,textureSwizzle.y),
        swizzleValue(tap,textureSwizzle.z));
    float3 color=srgbToLinear(sampled*input.color.rgb);
    float env=input.color.a;
    // Source env==0 leaves its unused legacyenv uninitialized. This explicit
    // no-contribution native base is a defined extension, not a source oracle.
    if(env>0) {
        float3 n=normalize(input.normal),direction=normalize(reflect(input.eye,n));
        float3 legacyenv=0;
        if(drawData.y>.5) {
            float3 ignoredAmbient,ignoredGloss;
            nativeLegacySpatialProbes(input.eye,n,direction,float3(0,0,0),0,env,0,false,
                ignoredAmbient,ignoredGloss,legacyenv);
        } else {
            legacyenv=radianceMap.SampleLevel(probeSampler,defaultProbeDirection(input.eye,direction),0).rgb*
                environment1.w;
        }
        float fresnel=1+dot(normalize(input.eye),n);
        fresnel=min(fresnel*fresnel+env,1);
        color=lerp(color,legacyenv*(env*fresnel)*.5,env);
    }
    // Texture alpha is deliberately ignored; hardware write-mask/blend state
    // decides whether this source alpha one reaches the shared glow channel.
    return float4(max(color,0),1);
}
)";
    return source.c_str();
}

inline const char* nativeFullbrightShinyClass2Shader()
{
    static const std::string shader=[] {
        std::string source=nativeFullbrightShinyShader();
        const auto begin=source.find("        float3 legacyenv=0;");
        const auto terminal="        color=lerp(color,legacyenv*(env*fresnel)*.5,env);";
        const auto end=source.find(terminal,begin);
        if(begin==std::string::npos || end==std::string::npos)
            throw std::logic_error("fullbright-shiny-class2-provider");
        source.replace(begin,end+std::strlen(terminal)-begin,R"(        float3 sampleDirection=nativeClass2Direction(direction,environment0.xyz,environment1.xyz,environment2.xyz);
        float3 legacyenv=radianceMap.SampleLevel(probeSampler,sampleDirection,0).rgb;
        color=srgbToLinear(lerp(linearToSrgb(color),legacyenv*2,env));)");
        source.insert(source.find("float4x4 objectSkin("),std::string(class2CpuSkyShaderFunctions())+R"(
float3 linearToSrgb(float3 value) {
    return lerp(value*12.92,1.055*pow(max(0,value),1.0/2.4)-.055,step(.0031308,value));
}
)");
        return source;
    }();
    return shader.c_str();
}

// Records into the caller's RENDER_TARGET/DEPTH_WRITE targets with no private
// queue or submission. All material/probe/skin uploads and their staging remain
// owned until the caller retires its authoritative fence and destroys this owner.
class FullbrightShinySceneRecorder final:public AlphaSceneRecording
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12DescriptorHeap> mSrv,mSamplers,mRtv,mDsv;
    Com<ID3D12Resource> mVertices,mIndices,mConstants,mSkin,mColor,mDepth;
    Com<ID3D12GraphicsCommandList> mList;
    std::vector<SkyTextureUpload> mTextures;
    ReflectionProbeCubeInput mDefaultRadiance;
    ReflectionProbeGpuSourceInputs mNativeDefaults;
    std::unique_ptr<PbrProbeResources> mSpatialProbes;
    std::shared_ptr<const NativeSpatialProbeBinding> mNativeSpatialProbes;
    std::shared_ptr<NativeOrdinaryProbeResources> mOrdinaryProbes;
    Com<ID3D12GraphicsCommandList> mNativeSpatialList;
    std::vector<GrassDraw> mDraws;
    std::vector<UINT64> mSkinOffsets;
    std::vector<std::uint8_t> mRecordedDraws;
    struct Pipeline { FullbrightShinyDrawState state; Com<ID3D12PipelineState> value; };
    std::vector<Pipeline> mPipelines;
    std::vector<unsigned> mDrawPipelines;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};
    D3D12_INDEX_BUFFER_VIEW mIndexView{};
    GrassIdentity mIdentity;
    Extent mExtent;
    UINT mSrvStep=0,mSamplerStep=0;
    std::size_t mRigged=0,mReflection=0,mRiggedReflection=0;
    std::uint32_t mProbeLevel=0;
    std::size_t mProbeInfluences=0,mLocalRadianceCubes=0,mIrradianceCubes=0;
    bool mAttempted=false,mCreated=false,mRecorded=false,mPoisoned=false,mUploaded=false;
    static constexpr unsigned constantWords=76,constantStride=512;
    static_assert(FullbrightShinySnapshot::maxTextures<=D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE,
        "Fullbright shiny retains the existing bounded material sampler heap");
    static_assert(constantWords*sizeof(float)<=constantStride && constantStride%256==0,
        "Fullbright shiny constants retain aligned CBVs");
    static D3D12_BLEND blendFactor(std::uint32_t value,bool alpha) {
        switch(value) {
        case 0:return D3D12_BLEND_ZERO; case 1:return D3D12_BLEND_ONE;
        case 0x0300:return alpha?D3D12_BLEND_SRC_ALPHA:D3D12_BLEND_SRC_COLOR;
        case 0x0301:return alpha?D3D12_BLEND_INV_SRC_ALPHA:D3D12_BLEND_INV_SRC_COLOR;
        case 0x0302:return D3D12_BLEND_SRC_ALPHA; case 0x0303:return D3D12_BLEND_INV_SRC_ALPHA;
        case 0x0304:return D3D12_BLEND_DEST_ALPHA; case 0x0305:return D3D12_BLEND_INV_DEST_ALPHA;
        case 0x0306:return alpha?D3D12_BLEND_DEST_ALPHA:D3D12_BLEND_DEST_COLOR;
        case 0x0307:return alpha?D3D12_BLEND_INV_DEST_ALPHA:D3D12_BLEND_INV_DEST_COLOR;
        case 0x0308:return alpha?D3D12_BLEND_ONE:D3D12_BLEND_SRC_ALPHA_SAT;
        default:return D3D12_BLEND_ZERO;
        }
    }
    static D3D12_BLEND_OP blendEquation(std::uint32_t value) {
        switch(value) {
        case 0x8007:return D3D12_BLEND_OP_MIN; case 0x8008:return D3D12_BLEND_OP_MAX;
        case 0x800A:return D3D12_BLEND_OP_SUBTRACT; case 0x800B:return D3D12_BLEND_OP_REV_SUBTRACT;
        default:return D3D12_BLEND_OP_ADD;
        }
    }
    static bool samePipeline(const FullbrightShinyDrawState& a,const FullbrightShinyDrawState& b) {
        return a.depthTest==b.depthTest && a.depthWrite==b.depthWrite && a.depthFunction==b.depthFunction &&
            a.cullEnabled==b.cullEnabled && a.cullFace==b.cullFace && a.frontFace==b.frontFace &&
            a.blendEnabled==b.blendEnabled && a.blendSource==b.blendSource &&
            a.blendDestination==b.blendDestination && a.alphaBlendSource==b.alphaBlendSource &&
            a.alphaBlendDestination==b.alphaBlendDestination && a.blendEquationRgb==b.blendEquationRgb &&
            a.blendEquationAlpha==b.blendEquationAlpha && a.colorWriteMask==b.colorWriteMask;
    }
    bool sameDevice(ID3D12DeviceChild* child) const {
        Com<ID3D12Device> device; Com<IUnknown> identity;
        return child && SUCCEEDED(child->GetDevice(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device.As(&identity)) && identity.Get()==mDevice.Get();
    }
    bool inputAliases(ID3D12Resource* resource) const {
        if(!resource) return false;
        if(resource==mVertices.Get() || resource==mIndices.Get() || resource==mConstants.Get() ||
            resource==mSkin.Get() || resource==mDefaultRadiance.texture() || mNativeDefaults.aliases(resource)) return true;
        for(const auto& texture:mTextures)
            if(resource==texture.texture.Get() || resource==texture.staging.Get()) return true;
        if(mNativeSpatialProbes && mNativeSpatialProbes->aliases(resource))return true;
        if(mOrdinaryProbes && mOrdinaryProbes->aliases(resource))return true;
        return mSpatialProbes && (resource==mSpatialProbes->defaultRadiance() ||
            resource==mSpatialProbes->localRadiance() || resource==mSpatialProbes->irradiance() ||
            resource==mSpatialProbes->volume());
    }
    static HRESULT uploadBuffer(ID3D12Device* device,UINT64 bytes,const void* source,
        Com<ID3D12Resource>& result) {
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=bytes; desc.Height=1; desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&result)); if(FAILED(hr)) return hr;
        void* mapped=nullptr; const D3D12_RANGE empty={0,0};
        hr=result->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(mapped,source,static_cast<std::size_t>(bytes)); result->Unmap(0,nullptr); return S_OK;
    }
    static HRESULT shaderBytecode(bool class2,Com<ID3DBlob>& vertex,Com<ID3DBlob>& pixel,Com<ID3DBlob>& error) {
        constexpr UINT flags1=D3DCOMPILE_ENABLE_STRICTNESS,flags2=0;
        struct Cache {
            std::mutex mutex;
            std::string source;
            Com<ID3DBlob> vertex,pixel;
        };
        static Cache cache;
        const std::string source=class2?nativeFullbrightShinyClass2Shader():nativeFullbrightShinyShader();
        std::lock_guard<std::mutex> lock(cache.mutex);
        if(cache.vertex && cache.pixel && cache.source==source) {
            vertex=cache.vertex; pixel=cache.pixel; error.Reset(); return S_OK;
        }
        // Fixed exact source/stages/flags only. No GPU/device/PSO is cached;
        // both stages must succeed before either immutable blob is published.
        Com<ID3DBlob> compiledVertex,compiledPixel;
        HRESULT hr=D3DCompile(source.data(),source.size(),"native-fullbright-shiny",nullptr,nullptr,
            "vs","vs_5_0",flags1,flags2,&compiledVertex,&error); if(FAILED(hr)) return hr;
        error.Reset(); hr=D3DCompile(source.data(),source.size(),"native-fullbright-shiny",nullptr,nullptr,
            "ps","ps_5_0",flags1,flags2,&compiledPixel,&error); if(FAILED(hr)) return hr;
        cache.source=source; cache.vertex=compiledVertex; cache.pixel=compiledPixel;
        vertex=std::move(compiledVertex); pixel=std::move(compiledPixel); return S_OK;
    }
public:
    FullbrightShinySceneRecorder()=default;
    FullbrightShinySceneRecorder(const FullbrightShinySceneRecorder&)=delete;
    FullbrightShinySceneRecorder& operator=(const FullbrightShinySceneRecorder&)=delete;
    bool ready() const override { return mCreated; }
    bool recorded() const override { return mRecorded; }
    bool matchesDevice(ID3D12Device* device) const override {
        Com<IUnknown> identity;
        return mCreated && device && SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) &&
            identity.Get()==mDevice.Get();
    }
    Id frame() const override { return mCreated?mIdentity.frame:0; }
    Extent extent() const override { return mCreated?mExtent:Extent{}; }
    std::size_t drawCount() const override { return mCreated?mDraws.size():0; }
    std::size_t fullbrightCount() const override { return drawCount(); }
    std::size_t riggedCount() const { return mCreated?mRigged:0; }
    std::size_t reflectionDrawCount() const { return mCreated?mReflection:0; }
    std::size_t riggedReflectionDrawCount() const { return mCreated?mRiggedReflection:0; }
    bool spatialProbesEnabled() const { return mCreated && (mSpatialProbes || mNativeSpatialProbes || mOrdinaryProbes); }
    bool nativeDefaultProbes() const { return mCreated && (mNativeSpatialProbes || mOrdinaryProbes || mDefaultRadiance.native()); }
    unsigned defaultProbeUploadCount() const { return mCreated && !mOrdinaryProbes && !mNativeSpatialProbes && !mDefaultRadiance.native()?1u:0u; }
    std::size_t spatialReflectionDrawCount() const { return spatialProbesEnabled()?mReflection:0; }
    std::size_t riggedSpatialReflectionDrawCount() const { return spatialProbesEnabled()?mRiggedReflection:0; }
    std::uint32_t spatialProbeLevel() const { return spatialProbesEnabled()?mProbeLevel:0; }
    std::size_t spatialProbeInfluenceCount() const { return spatialProbesEnabled()?mProbeInfluences:0; }
    std::size_t spatialLocalRadianceCubeCount() const { return spatialProbesEnabled()?mLocalRadianceCubes:0; }
    std::size_t spatialIrradianceCubeCount() const { return spatialProbesEnabled()?mIrradianceCubes:0; }
    ID3D12Resource* materialResourceAt(std::size_t index) const {
        return mCreated && index<mTextures.size()?mTextures[index].texture.Get():nullptr;
    }
    ID3D12Resource* defaultRadianceResource() const {
        return !mCreated?nullptr:(mOrdinaryProbes?mOrdinaryProbes->defaultRadiance():mNativeSpatialProbes?mNativeSpatialProbes->defaultRadiance():
            (mSpatialProbes?mSpatialProbes->defaultRadiance():mDefaultRadiance.texture()));
    }
    ID3D12Resource* localRadianceResource() const {
        return !spatialProbesEnabled()?nullptr:(mOrdinaryProbes?mOrdinaryProbes->localRadiance():mNativeSpatialProbes?mNativeSpatialProbes->localRadiance():mSpatialProbes->localRadiance());
    }
    ID3D12Resource* irradianceResource() const {
        return !spatialProbesEnabled()?nullptr:(mOrdinaryProbes?mOrdinaryProbes->irradiance():mNativeSpatialProbes?mNativeSpatialProbes->irradiance():mSpatialProbes->irradiance());
    }
    ID3D12Resource* probeVolumeResource() const {
        return !spatialProbesEnabled()?nullptr:(mOrdinaryProbes?mOrdinaryProbes->volume():mNativeSpatialProbes?mNativeSpatialProbes->volume():mSpatialProbes->volume());
    }
    HRESULT create(ID3D12Device* device,const FullbrightShinySnapshot& snapshot,
        const GrassFrameView& view,std::string* diagnostics=nullptr,
        const TerrainPbrLightingSnapshot* pbr=nullptr,const PbrProbeSnapshot* spatialProbes=nullptr,
        const ReflectionProbeGpuSourceInputs* nativeDefaults=nullptr,
        std::shared_ptr<const NativeSpatialProbeBinding> nativeSpatial={},
        ID3D12GraphicsCommandList* sourceList=nullptr,
        std::shared_ptr<NativeOrdinaryProbeResources> ordinaryProbes={})
    {
        if(diagnostics) diagnostics->clear();
        if(mAttempted) return E_UNEXPECTED;
        ReflectionProbeGpuSourceInputs nativeInputs;
        ReflectionProbeSourceInputs nativeMetadata;
        const ReflectionProbeSourceInputs* nativeMetadataPointer=nullptr;
        if(sourceList && !nativeSpatial)return E_INVALIDARG;
        if(ordinaryProbes)
        {
            if(nativeSpatial || sourceList || nativeDefaults || spatialProbes ||
                !nativeOrdinaryProbeLightingValid(ordinaryProbes,device,snapshot.identity().frame,pbr))return E_INVALIDARG;
            nativeInputs=ordinaryProbes->defaultInputs();
            nativeMetadata=nativeInputs.metadata();nativeMetadataPointer=&nativeMetadata;
        }
        else if(nativeSpatial)
        {
            if(!pbr || !pbr->probesEnabled || pbr->class2CpuSky || spatialProbes || nativeDefaults ||
                !nativeSpatial->sourceFeedback() ||
                !nativeSpatial->validFor(device,sourceList,snapshot.identity().frame))
            {
                if(diagnostics)*diagnostics="fullbright-shiny-native-spatial-source-scope";
                return E_INVALIDARG;
            }
            nativeInputs=nativeSpatial->defaultInputs();
            const auto& volume=nativeSpatial->snapshot();
            const auto& global=volume.volume().influences()[0];
            if(pbr->environmentTransform!=volume.environmentTransform() ||
                pbr->maxProbeLod!=nativeSpatial->maxProbeLod() || pbr->radianceScale!=global.parameters[1] ||
                pbr->irradianceScale!=global.parameters[0] || pbr->defaultProbeRadius!=global.sphere[3] ||
                !std::equal(pbr->defaultProbeCenterEye.begin(),pbr->defaultProbeCenterEye.end(),global.sphere.begin()))
            {
                if(diagnostics)*diagnostics="fullbright-shiny-native-spatial-source-metadata";
                return E_INVALIDARG;
            }
            nativeMetadata=nativeInputs.metadata();nativeMetadataPointer=&nativeMetadata;
        }
        else if(nativeDefaults) {
            nativeInputs=*nativeDefaults;
            if(!pbr || spatialProbes || !nativeInputs.matchesDevice(device) ||
                nativeInputs.radiance.info().kind!=ReflectionProbeArtifactKind::Radiance ||
                !nativeInputs.irradiance.valid() ||
                nativeInputs.radiance.info().generation!=nativeInputs.irradiance.info().generation) {
                if(diagnostics) *diagnostics="fullbright-shiny-native-default-probe-policy-device";
                return E_INVALIDARG;
            }
            nativeMetadata=nativeInputs.metadata();nativeMetadataPointer=&nativeMetadata;
        }
        if(!device || !snapshot.ready() || !view.valid(snapshot.states().size())) return E_INVALIDARG;
        if(!pbr || !pbr->validFor(snapshot.identity().frame,nativeMetadataPointer,
            sourceList && nativeSpatial) || !pbr->hasEnvironment()) {
            if(diagnostics) *diagnostics="fullbright-shiny-environment-policy";
            return E_INVALIDARG;
        }
        if(spatialProbes && (!pbr->probesEnabled || !spatialProbes->validFor(snapshot.identity().frame))) {
            if(diagnostics) *diagnostics="fullbright-shiny-spatial-probe-packet-frame";
            return E_INVALIDARG;
        }
        for(const auto& state:snapshot.states()) if(!state.valid()) return E_INVALIDARG;
        try {
            const auto& geometry=snapshot.geometry();
            std::vector<std::array<float,12>> joints{{{1,0,0,0,0,1,0,0,0,0,1,0}}};
            std::vector<UINT64> skinOffsets(snapshot.states().size(),0);
            std::vector<FullbrightShinyDrawState> pipelineStates;
            for(const auto& state:snapshot.states()) {
                if(std::any_of(pipelineStates.begin(),pipelineStates.end(),[&](const auto& prior) {
                    return samePipeline(state,prior);
                })) continue;
                if(pipelineStates.size()>=64) {
                    if(diagnostics) *diagnostics="fullbright-shiny-pipeline-state-limit";
                    return E_INVALIDARG;
                }
                pipelineStates.push_back(state);
            }
            std::size_t rigged=0,reflection=0,riggedReflection=0;
            for(std::size_t at=0;at<geometry.draws().size();++at) {
                const auto& draw=geometry.draws()[at]; const auto& palette=view.matrices[at].skin.joints;
                if(draw.skinned!=!palette.empty()) {
                    if(diagnostics) *diagnostics="fullbright-shiny-skin-palette-draw-mismatch";
                    return E_INVALIDARG;
                }
                bool shiny=false;
                for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex) {
                    const auto& value=geometry.vertices()[vertex];
                    if(draw.skinned && !validSkinWeights(value.weights,palette.size())) {
                        if(diagnostics) *diagnostics="fullbright-shiny-skin-weight-palette-reference";
                        return E_INVALIDARG;
                    }
                }
                for(std::size_t corner=draw.firstIndex;corner<draw.firstIndex+draw.indexCount;++corner)
                    shiny|=geometry.vertices()[geometry.indices()[corner]].color[3]!=0;
                if(shiny) { ++reflection; riggedReflection+=draw.skinned; }
                if(draw.skinned) {
                    skinOffsets[at]=joints.size()*sizeof(joints[0]);
                    joints.insert(joints.end(),palette.begin(),palette.end()); ++rigged;
                }
            }
            mAttempted=true;
            Com<ID3DBlob> vertex,pixel,error,serialized;
            const auto report=[&](HRESULT hr) {
                if(FAILED(hr) && diagnostics && error)
                    diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
                return hr;
            };
            HRESULT hr=shaderBytecode(pbr->class2CpuSky,vertex,pixel,error); if(FAILED(hr)) return report(hr);
            D3D12_DESCRIPTOR_RANGE ranges[3]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
                {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0},
                {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,4,2,0,0}};
            D3D12_ROOT_PARAMETER roots[5]={};
            roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
            roots[0].Descriptor={0,0}; roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
            roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            roots[1].DescriptorTable={1,&ranges[0]}; roots[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            roots[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            roots[2].DescriptorTable={1,&ranges[1]}; roots[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            roots[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
            roots[3].Descriptor={1,0}; roots[3].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
            roots[4].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            roots[4].DescriptorTable={1,&ranges[2]}; roots[4].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            D3D12_STATIC_SAMPLER_DESC sampler={}; sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER; sampler.MaxLOD=D3D12_FLOAT32_MAX;
            sampler.ShaderRegister=1; sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            D3D12_ROOT_SIGNATURE_DESC root={5,roots,1,&sampler,
                D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
            hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
            if(FAILED(hr)) return report(hr);
            hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
                IID_PPV_ARGS(&mRoot)); if(FAILED(hr)) return hr;
            const D3D12_INPUT_ELEMENT_DESC input[]={
                {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
                {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
                {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
                {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(GrassVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
                {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
            for(const auto& state:snapshot.states()) {
                unsigned at=0;
                for(;at<mPipelines.size();++at) if(samePipeline(state,mPipelines[at].state)) break;
                if(at==mPipelines.size()) {
                    if(mPipelines.size()>=64) return E_INVALIDARG;
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={}; desc.pRootSignature=mRoot.Get();
                    desc.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
                    desc.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
                    desc.InputLayout={input,5}; desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
                    desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                    desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; desc.RasterizerState.DepthClipEnable=TRUE;
                    desc.RasterizerState.CullMode=!state.cullEnabled?D3D12_CULL_MODE_NONE:
                        state.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
                    desc.RasterizerState.FrontCounterClockwise=state.frontFace==0x0901?TRUE:FALSE;
                    auto& blend=desc.BlendState.RenderTarget[0]; blend.BlendEnable=state.blendEnabled;
                    blend.SrcBlend=blendFactor(state.blendSource,false); blend.DestBlend=blendFactor(state.blendDestination,false);
                    blend.BlendOp=blendEquation(state.blendEquationRgb); blend.SrcBlendAlpha=blendFactor(state.alphaBlendSource,true);
                    blend.DestBlendAlpha=blendFactor(state.alphaBlendDestination,true); blend.BlendOpAlpha=blendEquation(state.blendEquationAlpha);
                    blend.RenderTargetWriteMask=state.colorWriteMask;
                    desc.DepthStencilState.DepthEnable=state.depthTest;
                    desc.DepthStencilState.DepthWriteMask=state.depthTest && state.depthWrite?D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
                    desc.DepthStencilState.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(state.depthFunction-0x0200+1);
                    desc.NumRenderTargets=1; desc.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT; desc.DSVFormat=DXGI_FORMAT_D32_FLOAT;
                    Pipeline pipeline; pipeline.state=state;
                    hr=device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pipeline.value)); if(FAILED(hr)) return hr;
                    mPipelines.push_back(std::move(pipeline));
                }
                mDrawPipelines.push_back(at);
            }
            const UINT64 vertexBytes=geometry.vertices().size()*sizeof(GrassVertex);
            const UINT64 indexBytes=geometry.indices().size()*sizeof(std::uint32_t);
            hr=uploadBuffer(device,vertexBytes,geometry.vertices().data(),mVertices); if(FAILED(hr)) return hr;
            hr=uploadBuffer(device,indexBytes,geometry.indices().data(),mIndices); if(FAILED(hr)) return hr;
            mVertexView={mVertices->GetGPUVirtualAddress(),static_cast<UINT>(vertexBytes),sizeof(GrassVertex)};
            mIndexView={mIndices->GetGPUVirtualAddress(),static_cast<UINT>(indexBytes),DXGI_FORMAT_R32_UINT};
            hr=uploadBuffer(device,joints.size()*sizeof(joints[0]),joints.data(),mSkin); if(FAILED(hr)) return hr;
            mTextures.resize(geometry.textures().size());
            for(std::size_t at=0;at<mTextures.size();++at) {
                hr=mTextures[at].create(device,geometry.textures()[at]); if(FAILED(hr)) return hr;
            }
            if(spatialProbes) {
                mSpatialProbes=std::make_unique<PbrProbeResources>();
                hr=mSpatialProbes->create(device,*spatialProbes); if(FAILED(hr)) return hr;
            } else if(!nativeSpatial && !ordinaryProbes) {
                hr=nativeDefaults?mDefaultRadiance.create(device,nativeInputs.radiance):
                    mDefaultRadiance.create(device,pbr->radiance); if(FAILED(hr)) return hr;
                if(nativeDefaults) mNativeDefaults=nativeInputs;
            }
            D3D12_DESCRIPTOR_HEAP_DESC heap={}; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            heap.NumDescriptors=static_cast<UINT>(mTextures.size())+4; heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mSrv)); if(FAILED(hr)) return hr;
            heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER; heap.NumDescriptors=static_cast<UINT>(mTextures.size());
            hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mSamplers)); if(FAILED(hr)) return hr;
            mSrvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            mSamplerStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
            auto srv=mSrv->GetCPUDescriptorHandleForHeapStart(); auto materialSampler=mSamplers->GetCPUDescriptorHandleForHeapStart();
            for(const auto& texture:mTextures) {
                device->CreateShaderResourceView(texture.texture.Get(),&texture.srv,srv);
                auto materialState=texture.sampler;
                if(D3D12_DECODE_FILTER_REDUCTION(materialState.Filter)!=D3D12_FILTER_REDUCTION_TYPE_COMPARISON)
                    materialState.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
                device->CreateSampler(&materialState,materialSampler); srv.ptr+=mSrvStep; materialSampler.ptr+=mSamplerStep;
            }
            device->CreateShaderResourceView(ordinaryProbes?ordinaryProbes->defaultRadiance():nativeSpatial?nativeSpatial->defaultRadiance():
                (mSpatialProbes?mSpatialProbes->defaultRadiance():mDefaultRadiance.texture()),
                ordinaryProbes?&ordinaryProbes->defaultRadianceSrv():nativeSpatial?&nativeSpatial->defaultRadianceSrv():
                (mSpatialProbes?&mSpatialProbes->defaultRadianceSrv():&mDefaultRadiance.srv),srv); srv.ptr+=mSrvStep;
            D3D12_SHADER_RESOURCE_VIEW_DESC emptyArray={}; emptyArray.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
            emptyArray.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            emptyArray.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
            emptyArray.TextureCubeArray.MipLevels=1; emptyArray.TextureCubeArray.NumCubes=1;
            device->CreateShaderResourceView(ordinaryProbes?ordinaryProbes->localRadiance():nativeSpatial?nativeSpatial->localRadiance():
                (mSpatialProbes?mSpatialProbes->localRadiance():nullptr),ordinaryProbes?&ordinaryProbes->localRadianceSrv():nativeSpatial?&nativeSpatial->localRadianceSrv():
                (mSpatialProbes?&mSpatialProbes->localRadianceSrv():&emptyArray),srv); srv.ptr+=mSrvStep;
            device->CreateShaderResourceView(ordinaryProbes?ordinaryProbes->irradiance():nativeSpatial?nativeSpatial->irradiance():
                (mSpatialProbes?mSpatialProbes->irradiance():nullptr),ordinaryProbes?&ordinaryProbes->irradianceSrv():nativeSpatial?&nativeSpatial->irradianceSrv():
                (mSpatialProbes?&mSpatialProbes->irradianceSrv():&emptyArray),srv); srv.ptr+=mSrvStep;
            D3D12_SHADER_RESOURCE_VIEW_DESC emptyVolume={}; emptyVolume.Format=DXGI_FORMAT_R32_TYPELESS;
            emptyVolume.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
            emptyVolume.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            emptyVolume.Buffer.NumElements=1; emptyVolume.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW;
            device->CreateShaderResourceView(ordinaryProbes?ordinaryProbes->volume():nativeSpatial?nativeSpatial->volume():(mSpatialProbes?mSpatialProbes->volume():nullptr),
                ordinaryProbes?&ordinaryProbes->volumeSrv():nativeSpatial?&nativeSpatial->volumeSrv():(mSpatialProbes?&mSpatialProbes->volumeSrv():&emptyVolume),srv);
            std::vector<std::uint8_t> constants(snapshot.states().size()*constantStride,0);
            for(std::size_t at=0;at<snapshot.states().size();++at) {
                const auto& matrices=view.matrices[at]; const auto& draw=geometry.draws()[at];
                const auto& state=snapshot.states()[at]; std::array<float,constantWords> data{};
                std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),data.begin());
                std::copy(matrices.modelView.begin(),matrices.modelView.end(),data.begin()+16);
                std::copy(matrices.normalTransform.begin(),matrices.normalTransform.end(),data.begin()+32);
                std::copy_n(draw.textureMatrix.begin(),8,data.begin()+44);
                const auto& environment=ordinaryProbes?ordinaryProbes->snapshot().environmentTransform():nativeSpatial?nativeSpatial->snapshot().environmentTransform():
                    (spatialProbes?spatialProbes->ambient().environmentTransform():pbr->environmentTransform);
                for(unsigned row=0;row<3;++row) std::copy_n(environment.begin()+row*3,3,data.begin()+52+row*4);
                data[59]=pbr->radianceScale; data[63]=pbr->irradianceScale;
                std::copy(pbr->defaultProbeCenterEye.begin(),pbr->defaultProbeCenterEye.end(),data.begin()+64);
                data[67]=pbr->defaultProbeRadius; data[68]=draw.skinned?1.f:0.f;
                data[69]=pbr->class2CpuSky?3.f:((spatialProbes || nativeSpatial || ordinaryProbes)?1.f:0.f);
                std::array<std::uint32_t,4> swizzle{};
                for(unsigned lane=0;lane<4;++lane) swizzle[lane]=state.textureSwizzle[lane]==0?4:
                    state.textureSwizzle[lane]==1?5:state.textureSwizzle[lane]-6403;
                std::memcpy(data.data()+72,swizzle.data(),sizeof(swizzle));
                std::memcpy(constants.data()+at*constantStride,data.data(),sizeof(data));
            }
            hr=uploadBuffer(device,constants.size(),constants.data(),mConstants); if(FAILED(hr)) return hr;
            heap={}; heap.NumDescriptors=1; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mRtv)); if(FAILED(hr)) return hr;
            heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mDsv)); if(FAILED(hr)) return hr;
            hr=device->QueryInterface(IID_PPV_ARGS(&mDevice)); if(FAILED(hr)) return hr;
            mDraws=geometry.draws(); mSkinOffsets=std::move(skinOffsets); mRecordedDraws.assign(mDraws.size(),0);
            mRigged=rigged; mReflection=reflection; mRiggedReflection=riggedReflection;
            mIdentity=snapshot.identity(); mExtent={view.width,view.height};
            mProbeLevel=ordinaryProbes?ordinaryProbes->snapshot().probeLevel():nativeSpatial?nativeSpatial->snapshot().probeLevel():(spatialProbes?spatialProbes->ambient().probeLevel():0);
            mProbeInfluences=ordinaryProbes?ordinaryProbes->snapshot().volume().influences().size():nativeSpatial?nativeSpatial->snapshot().volume().influences().size():
                (spatialProbes?spatialProbes->ambient().volume().influences().size():0);
            mLocalRadianceCubes=ordinaryProbes?ordinaryProbes->snapshot().cubeIndices().size()-1:nativeSpatial?nativeSpatial->snapshot().cubeIndices().size()-1:
                (spatialProbes?spatialProbes->localRadiance().cubes().size():0);
            mIrradianceCubes=ordinaryProbes?ordinaryProbes->snapshot().cubeIndices().size():nativeSpatial?(nativeSpatial->irradiance()?nativeSpatial->snapshot().cubeIndices().size():0):
                (spatialProbes?spatialProbes->ambient().irradiance().cubes().size():0);
            mOrdinaryProbes=std::move(ordinaryProbes);mNativeSpatialProbes=std::move(nativeSpatial);mNativeSpatialList=sourceList;
            mCreated=true; return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch(...) { return E_FAIL; }
    }
    // A mixed post-deferred sequence validates both families before either
    // records. This is the same target/input-graph check used by recordRange.
    HRESULT validateRecordTargets(ID3D12GraphicsCommandList* list,ID3D12Resource* color,
        ID3D12Resource* depth,std::uint32_t width,std::uint32_t height) const
    {
        if(!mCreated || mPoisoned) return E_UNEXPECTED;
        if(mOrdinaryProbes)
        {
            Com<ID3D12Device> device;
            if(!list || FAILED(list->GetDevice(IID_PPV_ARGS(&device))) ||
                !mOrdinaryProbes->validFor(device.Get(),mIdentity.frame))return E_INVALIDARG;
            const auto binding=mOrdinaryProbes->binding();
            if(binding && !binding->validFor(device.Get(),list,mIdentity.frame))return E_INVALIDARG;
        }
        if(mNativeSpatialProbes)
        {
            Com<ID3D12Device> device;
            if(!list || FAILED(list->GetDevice(IID_PPV_ARGS(&device))) ||
                !mNativeSpatialProbes->validFor(device.Get(),list,mIdentity.frame))return E_INVALIDARG;
        }
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !color || !depth || color==depth ||
            width!=mExtent.width || height!=mExtent.height || !sameDevice(list) || !sameDevice(color) ||
            !sameDevice(depth) || inputAliases(color) || inputAliases(depth)) return E_INVALIDARG;
        const auto sameExtent=[&](const D3D12_RESOURCE_DESC& desc) {
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.Width==width && desc.Height==height &&
                desc.DepthOrArraySize==1 && desc.MipLevels==1 && desc.SampleDesc.Count==1;
        };
        const auto colorDesc=color->GetDesc(),depthDesc=depth->GetDesc();
        if(!sameExtent(colorDesc) || !sameExtent(depthDesc) || colorDesc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
            (depthDesc.Format!=DXGI_FORMAT_D32_FLOAT && depthDesc.Format!=DXGI_FORMAT_R32_TYPELESS) ||
            !(colorDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
            !(depthDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) return E_INVALIDARG;
        if(mRecorded && (list!=mList.Get() || color!=mColor.Get() || depth!=mDepth.Get())) return E_INVALIDARG;
        return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height) override {
        if(!mCreated || mRecorded) return E_UNEXPECTED;
        return recordRange(list,color,depth,width,height,0,mDraws.size());
    }
    HRESULT recordRange(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height,std::size_t first,std::size_t count) override
    {
        if(!mCreated || mPoisoned) return E_UNEXPECTED;
        if(!count || first>mRecordedDraws.size() || count>mRecordedDraws.size()-first) return E_INVALIDARG;
        for(std::size_t at=first;at<first+count;++at) if(mRecordedDraws[at]) return E_UNEXPECTED;
        const HRESULT targetCheck=validateRecordTargets(list,color,depth,width,height);
        if(FAILED(targetCheck)) return targetCheck;
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart(),dsv=mDsv->GetCPUDescriptorHandleForHeapStart();
        if(!mRecorded) {
            Com<ID3D12Device> device;
            HRESULT hr=color->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
            device->CreateRenderTargetView(color,nullptr,rtv);
            D3D12_DEPTH_STENCIL_VIEW_DESC view={}; view.Format=DXGI_FORMAT_D32_FLOAT;
            view.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D; device->CreateDepthStencilView(depth,&view,dsv);
            mList=list; mColor=color; mDepth=depth;
        }
        if(mOrdinaryProbes && !mOrdinaryProbes->ensureRecorded(list))return E_INVALIDARG;
        mRecorded=true;
        if(!mUploaded) {
            for(const auto& texture:mTextures) if(!texture.record(list)) { mPoisoned=true; return E_UNEXPECTED; }
            if(!mOrdinaryProbes && !mNativeSpatialProbes && (mSpatialProbes?!mSpatialProbes->record(list):!mDefaultRadiance.record(list))) {
                mPoisoned=true; return E_UNEXPECTED;
            }
            mUploaded=true;
        }
        std::fill(mRecordedDraws.begin()+first,mRecordedDraws.begin()+first+count,std::uint8_t{1});
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(width),static_cast<LONG>(height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->OMSetRenderTargets(1,&rtv,FALSE,&dsv);
        list->IASetVertexBuffers(0,1,&mVertexView); list->IASetIndexBuffer(&mIndexView);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D12DescriptorHeap* heaps[]={mSrv.Get(),mSamplers.Get()}; list->SetDescriptorHeaps(2,heaps);
        list->SetGraphicsRootSignature(mRoot.Get());
        auto probes=mSrv->GetGPUDescriptorHandleForHeapStart(); probes.ptr+=mTextures.size()*mSrvStep;
        list->SetGraphicsRootDescriptorTable(4,probes);
        for(std::size_t at=first;at<first+count;++at) {
            const auto& draw=mDraws[at]; list->SetPipelineState(mPipelines[mDrawPipelines[at]].value.Get());
            list->SetGraphicsRootConstantBufferView(0,mConstants->GetGPUVirtualAddress()+at*constantStride);
            auto image=mSrv->GetGPUDescriptorHandleForHeapStart(); image.ptr+=UINT64(draw.textureIndex)*mSrvStep;
            auto sampler=mSamplers->GetGPUDescriptorHandleForHeapStart(); sampler.ptr+=UINT64(draw.textureIndex)*mSamplerStep;
            list->SetGraphicsRootDescriptorTable(1,image); list->SetGraphicsRootDescriptorTable(2,sampler);
            list->SetGraphicsRootShaderResourceView(3,mSkin->GetGPUVirtualAddress()+mSkinOffsets[at]);
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        return S_OK;
    }
};
}
