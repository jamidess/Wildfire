// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Private original-color diagnostic only. Lazily compiled, never presented.
// Viewer uses compact planes; the rejected large payload remains test-only.
#include "firedodo_native_water.h"
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <cstring>
#include <string>
namespace firedodo_native {
enum class WaterOriginalWaveUvStage { None,RetainedNegative,CompiledNegative,FloatModel,
    SnapIdentityRetainedNegative,SnapIdentityModel,
    DeltaRetainedNegative,DeltaCompiledNegative,DeltaModel,
    RefractionBaselineNegative,RefractionDeltaNegative,RefractionBaseline,RefractionDelta };
inline bool waterOriginalWaveRefractionStage(WaterOriginalWaveUvStage s){
    return s==WaterOriginalWaveUvStage::RefractionBaselineNegative || s==WaterOriginalWaveUvStage::RefractionDeltaNegative ||
        s==WaterOriginalWaveUvStage::RefractionBaseline || s==WaterOriginalWaveUvStage::RefractionDelta;
}
inline bool validWaterOriginalWaveUvStage(WaterOriginalWaveUvStage s){
    return s==WaterOriginalWaveUvStage::None || s==WaterOriginalWaveUvStage::RetainedNegative ||
        s==WaterOriginalWaveUvStage::CompiledNegative || s==WaterOriginalWaveUvStage::FloatModel ||
        s==WaterOriginalWaveUvStage::SnapIdentityRetainedNegative || s==WaterOriginalWaveUvStage::SnapIdentityModel ||
        s==WaterOriginalWaveUvStage::DeltaRetainedNegative || s==WaterOriginalWaveUvStage::DeltaCompiledNegative ||
        s==WaterOriginalWaveUvStage::DeltaModel || waterOriginalWaveRefractionStage(s);
}
inline bool waterOriginalWaveUvSource(const char* actual,std::string& geometry,std::string& pixel,bool delta=false){
    geometry.clear();pixel.clear();if(!actual)return false;const std::string source=actual;
    const char* markers[]={"cbuffer WaterConstants:register(b0)","cbuffer WaterLightingConstants:register(b1)",
        "struct VSOut {","VSOut vs(","PSOut ps(VSOut input"};
    std::array<std::size_t,5> at{};
    for(unsigned k=0;k<at.size();++k){at[k]=source.find(markers[k]);
        if(at[k]==std::string::npos || source.find(markers[k],at[k]+1)!=std::string::npos)return false;}
    for(unsigned k=1;k<at.size();++k)if(at[k]<=at[k-1])return false;
    const auto structure=source.substr(at[2],at[3]-at[2]);
    // Only original term-mode VSOut is eligible. Conditional observer fields
    // remain undefined under the EXACT original WATER_TERMS macro selection.
#if defined(FIREDODO_WATER_FRAGMENT_UV_COMPACT_TEST) || !defined(FIREDODO_WATER_FRAGMENT_UV_COLOR_TEST)
    std::string flat=R"HLSL(
struct WaveFlat {float4 position:SV_Position;float3 normal:NORMAL;float2 bigWave:TEXCOORD0;
float4 littleWave:TEXCOORD1;float3 viewPosition:TEXCOORD2;float3 worldView:TEXCOORD3;
float3 tangent:TEXCOORD4;float3 reference:TEXCOORD5;float3 varyingLight:TEXCOORD6;
noperspective float4 numerator:TEXCOORD8;noperspective float3 tailQuotient:TEXCOORD9;
nointerpolation uint eligible:TEXCOORD10;};
VSOut originalWaveInput(WaveFlat p){VSOut o;o.position=p.position;o.normal=p.normal;
o.bigWave=p.bigWave;o.littleWave=p.littleWave;o.viewPosition=p.viewPosition;o.worldView=p.worldView;
o.tangent=p.tangent;o.reference=p.reference;o.varyingLight=p.varyingLight;return o;}
bool waveInside(float4 p){return all(isfinite(p)) && p.w>0 && all(abs(p.xy)<p.w) && p.z>0 && p.z<p.w;}
float2 waveWindow(float4 clip){precise float2 scale=sceneExtent*.5;
precise float2 ndc=clip.xy/clip.w;precise float2 product=ndc*scale;precise float2 window=product+scale;
precise float2 snapped=round(window*256)/256;return snapped;}
float2 nativeWaveWindow(float4 clip){precise float2 scale=sceneExtent*.5;
precise float2 ndc=float2(clip.x,-clip.y)/clip.w;precise float2 product=ndc*scale;
precise float2 window=product+scale;precise float2 snapped=round(window*256)/256;
return float2(snapped.x,sceneExtent.y-snapped.y);}
[maxvertexcount(3)] void waveGeometry(triangle VSOut i[3],inout TriangleStream<WaveFlat> stream){
uint eligible=waveInside(i[0].position) && waveInside(i[1].position) && waveInside(i[2].position);
float2 x0=waveWindow(i[0].position),x1=waveWindow(i[1].position),x2=waveWindow(i[2].position);
float2 e0=x0-x2,e1=x1-x2;float area=e0.x*e1.y-e0.y*e1.x;
eligible=eligible && isfinite(area) && abs(area)>1e-10;
#if WATER_FRAGMENT_WAVE_SNAP_IDENTITY
// Exact model identity, not a fitted error/area/UV threshold. If both models
// use the same snapped triangle, leave the original hardware varyings alone.
float2 native0=nativeWaveWindow(i[0].position),native1=nativeWaveWindow(i[1].position),native2=nativeWaveWindow(i[2].position);
eligible=eligible && (any(x0!=native0) || any(x1!=native1) || any(x2!=native2));
#endif
#if WATER_FRAGMENT_WAVE_INACTIVE
eligible=0;
#endif
for(uint k=0;k<3;++k){WaveFlat o;o.position=i[k].position;o.normal=i[k].normal;
o.bigWave=i[k].bigWave;o.littleWave=i[k].littleWave;o.viewPosition=i[k].viewPosition;o.worldView=i[k].worldView;
o.tangent=i[k].tangent;o.reference=i[k].reference;o.varyingLight=i[k].varyingLight;
o.numerator=0;o.tailQuotient=0;o.eligible=eligible;
if(eligible){float2 query=nativeWaveWindow(i[k].position)-x2;
float l0=(query.x*e1.y-query.y*e1.x)/area;float l1=(e0.x*query.y-e0.y*query.x)/area;
float l2=1-l0-l1;float q0=l0/i[0].position.w,q1=l1/i[1].position.w,q2=l2/i[2].position.w;
o.numerator=q0*float4(i[0].bigWave,i[0].littleWave.xy)+q1*float4(i[1].bigWave,i[1].littleWave.xy)+q2*float4(i[2].bigWave,i[2].littleWave.xy);
o.tailQuotient=float3(q0*i[0].littleWave.zw+q1*i[1].littleWave.zw+q2*i[2].littleWave.zw,q0+q1+q2);}
stream.Append(o);}stream.RestartStrip();}
void correctedWave(WaveFlat p,inout VSOut o){
if(!p.eligible || !isfinite(p.tailQuotient.z) || p.tailQuotient.z<=0)return;
float4 head=p.numerator/p.tailQuotient.z;float2 tail=p.tailQuotient.xy/p.tailQuotient.z;
if(!all(isfinite(head)) || !all(isfinite(tail)))return;
o.bigWave=head.xy;o.littleWave=float4(head.zw,tail);}
)HLSL";
#else
    std::string flat=R"HLSL(
struct WaveFlat {float4 position:SV_Position;float3 normal:NORMAL;float2 bigWave:TEXCOORD0;
float4 littleWave:TEXCOORD1;float3 viewPosition:TEXCOORD2;float3 worldView:TEXCOORD3;
float3 tangent:TEXCOORD4;float3 reference:TEXCOORD5;float3 varyingLight:TEXCOORD6;
nointerpolation float4 c0:TEXCOORD8;nointerpolation float4 c1:TEXCOORD9;nointerpolation float4 c2:TEXCOORD10;
nointerpolation float4 a0:TEXCOORD11;nointerpolation float4 a1:TEXCOORD12;nointerpolation float4 a2:TEXCOORD13;
nointerpolation float2 b0:TEXCOORD14;nointerpolation float2 b1:TEXCOORD15;nointerpolation float2 b2:TEXCOORD16;
nointerpolation uint eligible:TEXCOORD17;};
VSOut originalWaveInput(WaveFlat p){VSOut o;o.position=p.position;o.normal=p.normal;
o.bigWave=p.bigWave;o.littleWave=p.littleWave;o.viewPosition=p.viewPosition;o.worldView=p.worldView;
o.tangent=p.tangent;o.reference=p.reference;o.varyingLight=p.varyingLight;return o;}
bool waveInside(float4 p){return all(isfinite(p)) && p.w>0 && all(abs(p.xy)<p.w) && p.z>0 && p.z<p.w;}
[maxvertexcount(3)] void waveGeometry(triangle VSOut i[3],inout TriangleStream<WaveFlat> stream){
uint eligible=waveInside(i[0].position) && waveInside(i[1].position) && waveInside(i[2].position);
#if WATER_FRAGMENT_WAVE_INACTIVE
eligible=0;
#endif
for(uint k=0;k<3;++k){WaveFlat o;o.position=i[k].position;o.normal=i[k].normal;
o.bigWave=i[k].bigWave;o.littleWave=i[k].littleWave;o.viewPosition=i[k].viewPosition;o.worldView=i[k].worldView;
o.tangent=i[k].tangent;o.reference=i[k].reference;o.varyingLight=i[k].varyingLight;
o.c0=i[0].position;o.c1=i[1].position;o.c2=i[2].position;
o.a0=float4(i[0].bigWave,i[0].littleWave.xy);o.a1=float4(i[1].bigWave,i[1].littleWave.xy);o.a2=float4(i[2].bigWave,i[2].littleWave.xy);
o.b0=i[0].littleWave.zw;o.b1=i[1].littleWave.zw;o.b2=i[2].littleWave.zw;
o.eligible=eligible;stream.Append(o);}stream.RestartStrip();}
float2 waveWindow(float4 clip){precise float2 scale=sceneExtent*.5;
precise float2 ndc=clip.xy/clip.w;precise float2 product=ndc*scale;precise float2 window=product+scale;
precise float2 snapped=round(window*256)/256;return snapped;}
void correctedWave(WaveFlat p,inout VSOut o){
if(!p.eligible)return;
float2 x0=waveWindow(p.c0),x1=waveWindow(p.c1),x2=waveWindow(p.c2);
float2 query=float2(p.position.x,sceneExtent.y-p.position.y)-x2;
float2 e0=x0-x2,e1=x1-x2;float area=e0.x*e1.y-e0.y*e1.x;
if(!isfinite(area) || abs(area)<=1e-10)return;
float l0=(query.x*e1.y-query.y*e1.x)/area;float l1=(e0.x*query.y-e0.y*query.x)/area;
float l2=1-l0-l1;float q0=l0/p.c0.w,q1=l1/p.c1.w,q2=l2/p.c2.w;float sum=q0+q1+q2;
if(!isfinite(sum) || sum<=0)return;
float4 head=(q0*p.a0+q1*p.a1+q2*p.a2)/sum;float2 tail=(q0*p.b0+q1*p.b1+q2*p.b2)/sum;
if(!all(isfinite(head)) || !all(isfinite(tail)))return;
o.bigWave=head.xy;o.littleWave=float4(head.zw,tail);
}
)HLSL";
#endif
    if(delta){
        // Algebraic GL-model minus native-model displacement. Keep hardware
        // varyings as the base; never reconstruct their large absolute value.
        // Anchored UV differences avoid cancellation when UV origins are large.
        const auto replace=[&](const char* from,const char* to){const auto p=flat.find(from);
            if(p==std::string::npos || flat.find(from,p+1)!=std::string::npos)return false;
            flat.replace(p,std::strlen(from),to);return true;};
        if(!replace("noperspective float3 tailQuotient:TEXCOORD9;",
            "noperspective float4 tailQuotient:TEXCOORD9;\nnointerpolation float4 anchorHead:TEXCOORD11;nointerpolation float2 anchorTail:TEXCOORD12;") ||
           !replace("o.numerator=0;o.tailQuotient=0;o.eligible=eligible;",
            "o.numerator=0;o.tailQuotient=0;o.eligible=eligible;\no.anchorHead=float4(i[2].bigWave,i[2].littleWave.xy);o.anchorTail=i[2].littleWave.zw;") ||
           !replace(R"HLSL(if(eligible){float2 query=nativeWaveWindow(i[k].position)-x2;
float l0=(query.x*e1.y-query.y*e1.x)/area;float l1=(e0.x*query.y-e0.y*query.x)/area;
float l2=1-l0-l1;float q0=l0/i[0].position.w,q1=l1/i[1].position.w,q2=l2/i[2].position.w;
o.numerator=q0*float4(i[0].bigWave,i[0].littleWave.xy)+q1*float4(i[1].bigWave,i[1].littleWave.xy)+q2*float4(i[2].bigWave,i[2].littleWave.xy);
o.tailQuotient=float3(q0*i[0].littleWave.zw+q1*i[1].littleWave.zw+q2*i[2].littleWave.zw,q0+q1+q2);})HLSL",
R"HLSL(if(eligible){float2 origin=k==0?x0:k==1?x1:x2;
float2 shift=nativeWaveWindow(i[k].position)-origin;
float dl0=(shift.x*e1.y-shift.y*e1.x)/area;
float dl1=(e0.x*shift.y-e0.y*shift.x)/area;float dl2=-dl0-dl1;
float q0=dl0/i[0].position.w,q1=dl1/i[1].position.w,q2=dl2/i[2].position.w;
float dq=q0+q1+q2;
o.numerator=q0*(float4(i[0].bigWave,i[0].littleWave.xy)-o.anchorHead)+
    q1*(float4(i[1].bigWave,i[1].littleWave.xy)-o.anchorHead);
float2 tail=q0*(i[0].littleWave.zw-o.anchorTail)+q1*(i[1].littleWave.zw-o.anchorTail);
o.tailQuotient=float4(tail,dq,1/i[k].position.w+dq);})HLSL") ||
           !replace(R"HLSL(if(!p.eligible || !isfinite(p.tailQuotient.z) || p.tailQuotient.z<=0)return;
float4 head=p.numerator/p.tailQuotient.z;float2 tail=p.tailQuotient.xy/p.tailQuotient.z;
if(!all(isfinite(head)) || !all(isfinite(tail)))return;
o.bigWave=head.xy;o.littleWave=float4(head.zw,tail);)HLSL",
R"HLSL(if(!p.eligible || !isfinite(p.tailQuotient.w) || p.tailQuotient.w<=0)return;
float4 nativeHead=float4(o.bigWave,o.littleWave.xy)-p.anchorHead;
float4 head=(p.numerator-nativeHead*p.tailQuotient.z)/p.tailQuotient.w;
float2 tail=(p.tailQuotient.xy-(o.littleWave.zw-p.anchorTail)*p.tailQuotient.z)/p.tailQuotient.w;
if(!all(isfinite(head)) || !all(isfinite(tail)))return;
o.bigWave+=head.xy;o.littleWave+=float4(head.zw,tail);)HLSL"))return false;
    }
    geometry=source.substr(at[0],at[1]-at[0])+structure+flat;
    pixel=source;pixel.replace(at[4],std::strlen("PSOut ps(VSOut input"),"PSOut originalWavePs(VSOut input");
    pixel.insert(at[3],flat);
    pixel+=R"HLSL(
PSOut ps(WaveFlat p){VSOut original=originalWaveInput(p);
#if WATER_FRAGMENT_WAVE_ACTIVE
correctedWave(p,original);
#endif
return originalWavePs(original);}
)HLSL";
    return true;
}
// A separate observer experiment. ONE PS blob for export-off negatives and
// export-on observations, with unchanged root/VS/targets. It is not evidence
// about original lookup values unless BOTH nine-plane negatives are exact and
// BOTH exported replays keep diffuse/specular/normal/D32 bit-identical.
inline bool waterOriginalWaveRefractionSource(const char* actual,std::string& geometry,std::string& pixel,bool normalTail=true){
    std::string gs,ps;
    geometry.clear();pixel.clear();if(!waterOriginalWaveUvSource(actual,gs,ps,true))return false;
    const auto replace=[](std::string& s,const char* from,const char* to){const auto p=s.find(from);
        if(p==std::string::npos || s.find(from,p+1)!=std::string::npos)return false;
        s.replace(p,std::strlen(from),to);return true;};
    // Reuse the existing flat uint instead of extending the GS/PS signature.
    // Bit 0 remains ONLY correction eligibility; bit 1 enables observation.
    // Export must never turn an inactive/clipped/identity correction on.
    for(auto* s:{&gs,&ps})if(!replace(*s,"o.numerator=0;o.tailQuotient=0;o.eligible=eligible;",
        "o.numerator=0;o.tailQuotient=0;o.eligible=eligible|(WATER_FRAGMENT_REFRACTION_EXPORT<<1);") ||
        !replace(*s,"if(!p.eligible || !isfinite(p.tailQuotient.w)",
        "if((p.eligible&1)==0 || !isfinite(p.tailQuotient.w)"))return false;
    if(!replace(ps,"PSOut originalWavePs(VSOut input","PSOut originalWavePs(VSOut input,uint originalWaveObservation") ||
        !replace(ps,"return originalWavePs(original);","return originalWavePs(original,p.eligible>>1);") ||
        !replace(ps,R"HLSL(#ifdef WATER_REFRACTION
    output.termRefraction=refractionReference;
    output.termDirect=refractionWarp;
    output.termReflection=refractionDepth;
    output.termDirectFactors=refractionFadeGuard;
    output.termHighlight=refractionDispersion;
#endif)HLSL",R"HLSL(#ifdef WATER_REFRACTION
    if(originalWaveObservation!=0) {
    output.termRefraction=refractionReference;
    output.termDirect=refractionWarp;
    output.termReflection=refractionDepth;
    output.termDirectFactors=refractionFadeGuard;
    output.termHighlight=refractionDispersion;
    }
#endif)HLSL"))return false;
    if(normalTail){
        // Private source scheduling ONLY: keep the exact original normal
        // equation, but write it after observer exports. No precise qualifier,
        // new arithmetic, baseline copy or weakened image gate is permitted.
        const char* normal="output.normal=float4(n.xy/f+.5,0,.34);";
        const char* end="\n    return output; }\n";
        const auto at=ps.find(normal),body=ps.find("PSOut originalWavePs(VSOut input");
        if(at==std::string::npos || body==std::string::npos || at<body ||
            ps.find(normal,at+1)!=std::string::npos)return false;
        const auto finish=ps.find(end,body);
        if(finish==std::string::npos || finish<=at || ps.find(end,finish+1)!=std::string::npos)return false;
        ps.erase(at,std::strlen(normal));
        ps.insert(ps.find(end,body),"\n    output.normal=float4(n.xy/f+.5,0,.34);");
    }
    geometry=std::move(gs);pixel=std::move(ps);return true;
}
class WaterOriginalWaveUvStages {
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;Com<ID3DBlob> mVertex,mPixel;
    std::array<Com<ID3D12PipelineState>,8> mStages;
    std::array<Com<ID3D12PipelineState>,4> mRefraction;
    bool mSnapIdentityAvailable=false;
public:
    ID3D12PipelineState* pipeline(WaterOriginalWaveUvStage s)const{
        if(waterOriginalWaveRefractionStage(s))return mRefraction[unsigned(s)-unsigned(WaterOriginalWaveUvStage::RefractionBaselineNegative)].Get();
        if((s==WaterOriginalWaveUvStage::SnapIdentityRetainedNegative || s==WaterOriginalWaveUvStage::SnapIdentityModel ||
            s==WaterOriginalWaveUvStage::DeltaRetainedNegative || s==WaterOriginalWaveUvStage::DeltaCompiledNegative ||
            s==WaterOriginalWaveUvStage::DeltaModel) &&
            !mSnapIdentityAvailable)return nullptr;
        return s!=WaterOriginalWaveUvStage::None && validWaterOriginalWaveUvStage(s)?mStages[unsigned(s)-1].Get():nullptr;
    }
    bool identity(ID3D12RootSignature* root,ID3DBlob* vs,ID3DBlob* ps)const{
        if(!root || !vs || !ps || root!=mRoot.Get() || vs!=mVertex.Get() || ps!=mPixel.Get())return false;
        for(unsigned s=0;s<(mSnapIdentityAvailable?8u:5u);++s)if(!mStages[s])return false;
        return true;
    }
    HRESULT createRefraction(ID3D12Device* device,const D3D12_GRAPHICS_PIPELINE_STATE_DESC& original,
        const char* source,std::string* diagnostics=nullptr){
        if(diagnostics)diagnostics->clear();
        if(!device || !mSnapIdentityAvailable || !identity(original.pRootSignature,mVertex.Get(),mPixel.Get()) ||
            original.VS.pShaderBytecode!=mVertex->GetBufferPointer() || original.PS.pShaderBytecode!=mPixel->GetBufferPointer() ||
            original.NumRenderTargets!=8 || original.GS.BytecodeLength)return E_INVALIDARG;
        if(mRefraction[0])return S_OK;
        std::string gsSource,psSource;if(!waterOriginalWaveRefractionSource(source,gsSource,psSource))return E_INVALIDARG;
        std::string originalGs,unusedPixel;
        if(!waterOriginalWaveUvSource(source,originalGs,unusedPixel,true))return E_INVALIDARG;
        Com<ID3DBlob> pixel,error;
        const D3D_SHADER_MACRO psMacros[]={{"WATER_TERMS","1"},{"WATER_REFRACTION","1"},
            {"WATER_FRAGMENT_WAVE_ACTIVE","1"},{"WATER_FRAGMENT_REFRACTION_EXPORT","0"},{nullptr,nullptr}};
        HRESULT hr=D3DCompile(psSource.data(),psSource.size(),"private-wave-refraction-controlled",psMacros,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        const auto report=[&](HRESULT failed){if(diagnostics && error)diagnostics->assign(
            static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());return failed;};
        if(FAILED(hr))return report(hr);
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,UINT(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,UINT(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,UINT(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        std::array<Com<ID3D12PipelineState>,4> stages;
        for(unsigned s=0;s<4;++s){
            const D3D_SHADER_MACRO macros[]={{"WATER_TERMS","1"},{"WATER_FRAGMENT_WAVE_SNAP_IDENTITY","1"},
                {"WATER_FRAGMENT_WAVE_INACTIVE",s%2?"0":"1"},{"WATER_FRAGMENT_REFRACTION_EXPORT",s<2?"0":"1"},{nullptr,nullptr}};
            Com<ID3DBlob> gs;error.Reset();hr=D3DCompile(gsSource.data(),gsSource.size(),"private-wave-refraction-controlled",macros,
                nullptr,"waveGeometry","gs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&gs,&error);if(FAILED(hr))return report(hr);
            if(s<2){
                // The export-OFF observer must use EXACT original delta GS
                // instructions, not merely the same declared signature. A
                // nine-plane failure can then be attributed to the observer
                // PS experiment rather than changed geometry interpolation.
                Com<ID3DBlob> reference;error.Reset();hr=D3DCompile(originalGs.data(),originalGs.size(),
                    "private-wave-refraction-controlled",macros,nullptr,"waveGeometry","gs_5_0",
                    D3DCOMPILE_ENABLE_STRICTNESS,0,&reference,&error);if(FAILED(hr))return report(hr);
                if(gs->GetBufferSize()!=reference->GetBufferSize() || std::memcmp(gs->GetBufferPointer(),
                    reference->GetBufferPointer(),gs->GetBufferSize())!=0){
                    if(diagnostics)*diagnostics="Refraction export-off GS differs from the original delta GS";
                    return E_UNEXPECTED;
                }
            }
            auto state=original;state.InputLayout={layout,3};state.GS={gs->GetBufferPointer(),gs->GetBufferSize()};
            state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
            hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&stages[s]));if(FAILED(hr))return hr;
        }
        mRefraction=std::move(stages);return S_OK;
    }
    HRESULT create(ID3D12Device* device,ID3DBlob* vs,ID3DBlob* ps,
        const D3D12_GRAPHICS_PIPELINE_STATE_DESC& original,const char* source,std::string* diagnostics=nullptr){
        if(diagnostics)diagnostics->clear();
        if(!device || !vs || !ps || !original.pRootSignature || original.NumRenderTargets!=8 || original.GS.BytecodeLength ||
            original.VS.pShaderBytecode!=vs->GetBufferPointer() || original.VS.BytecodeLength!=vs->GetBufferSize() ||
            original.PS.pShaderBytecode!=ps->GetBufferPointer() || original.PS.BytecodeLength!=ps->GetBufferSize())return E_INVALIDARG;
        if(mRoot)return identity(original.pRootSignature,vs,ps)?S_OK:E_UNEXPECTED;
        std::string gsSource,psSource;if(!waterOriginalWaveUvSource(source,gsSource,psSource))return E_INVALIDARG;
        Com<ID3DBlob> gs,inactiveGs,identityGs,error;const D3D_SHADER_MACRO terms[]={{"WATER_TERMS","1"},{nullptr,nullptr}};
        HRESULT hr=D3DCompile(gsSource.data(),gsSource.size(),"test-only-original-wave-uv",terms,nullptr,"waveGeometry","gs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&gs,&error);
        const auto report=[&](HRESULT failed){if(diagnostics && error)diagnostics->assign(
            static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());return failed;};
        if(FAILED(hr))return report(hr);
        const D3D_SHADER_MACRO inactive[]={{"WATER_TERMS","1"},{"WATER_FRAGMENT_WAVE_INACTIVE","1"},{nullptr,nullptr}};
        error.Reset();hr=D3DCompile(gsSource.data(),gsSource.size(),"test-only-original-wave-uv",inactive,nullptr,"waveGeometry","gs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&inactiveGs,&error);if(FAILED(hr))return report(hr);
        const D3D_SHADER_MACRO identityGate[]={{"WATER_TERMS","1"},{"WATER_FRAGMENT_WAVE_SNAP_IDENTITY","1"},{nullptr,nullptr}};
        error.Reset();hr=D3DCompile(gsSource.data(),gsSource.size(),"private-original-wave-uv-snap-identity",identityGate,nullptr,"waveGeometry","gs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&identityGs,&error);if(FAILED(hr))return report(hr);
        // ONE PS blob for inactive and active correction. A source-disabled PS
        // is not a valid negative for optimizer/compiler collateral.
        Com<ID3DBlob> correctedPixel;
        const D3D_SHADER_MACRO active[]={{"WATER_TERMS","1"},{"WATER_FRAGMENT_WAVE_ACTIVE","1"},{nullptr,nullptr}};
        error.Reset();hr=D3DCompile(psSource.data(),psSource.size(),"test-only-original-wave-uv",active,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&correctedPixel,&error);if(FAILED(hr))return report(hr);
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,UINT(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,UINT(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,UINT(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        std::array<Com<ID3D12PipelineState>,8> stages;
        for(unsigned s=0;s<5;++s){auto state=original;state.InputLayout={layout,3};state.GS={gs->GetBufferPointer(),gs->GetBufferSize()};
            if(s>=3)state.GS={identityGs->GetBufferPointer(),identityGs->GetBufferSize()};
            if(s==1 || s==2 || s==4){state.PS={correctedPixel->GetBufferPointer(),correctedPixel->GetBufferSize()};
                if(s==1)state.GS={inactiveGs->GetBufferPointer(),inactiveGs->GetBufferSize()};}
            hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&stages[s]));if(FAILED(hr))return hr;
        }
        const bool compact=gsSource.find("#if WATER_FRAGMENT_WAVE_SNAP_IDENTITY")!=std::string::npos;
        if(compact){
            if(!waterOriginalWaveUvSource(source,gsSource,psSource,true))return E_INVALIDARG;
            Com<ID3DBlob> deltaGs,deltaInactiveGs,deltaPixel;
            error.Reset();hr=D3DCompile(gsSource.data(),gsSource.size(),"private-original-wave-uv-delta",identityGate,nullptr,
                "waveGeometry","gs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&deltaGs,&error);if(FAILED(hr))return report(hr);
            error.Reset();hr=D3DCompile(gsSource.data(),gsSource.size(),"private-original-wave-uv-delta",inactive,nullptr,
                "waveGeometry","gs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&deltaInactiveGs,&error);if(FAILED(hr))return report(hr);
            error.Reset();hr=D3DCompile(psSource.data(),psSource.size(),"private-original-wave-uv-delta",active,nullptr,
                "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&deltaPixel,&error);if(FAILED(hr))return report(hr);
            for(unsigned s=5;s<8;++s){auto state=original;state.InputLayout={layout,3};
                auto* geometryBytecode=s==6?deltaInactiveGs.Get():deltaGs.Get();
                state.GS={geometryBytecode->GetBufferPointer(),geometryBytecode->GetBufferSize()};
                if(s!=5)state.PS={deltaPixel->GetBufferPointer(),deltaPixel->GetBufferSize()};
                hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&stages[s]));if(FAILED(hr))return hr;
            }
        }
        mRoot=original.pRootSignature;mVertex=vs;mPixel=ps;mStages=std::move(stages);
        mSnapIdentityAvailable=compact;return S_OK;
    }
};
}
