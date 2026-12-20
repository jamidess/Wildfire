// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Minimal type-compatible facade around the actual production bind method.
// No GL implementation lives here: a GPU test may forward each exact call to
// real GL through Sink while a CPU test inspects the same recorded calls.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

using F32=float;

template<class T> class LLPointer
{
    T* mPointer=nullptr;
public:
    LLPointer()=default;
    LLPointer(T* value):mPointer(value) {}
    LLPointer& operator=(T* value) {mPointer=value;return *this;}
    T* get() const {return mPointer;}
    T* operator->() const {return mPointer;}
    operator T*() const {return mPointer;}
    bool notNull() const {return mPointer!=nullptr;}
};

class LLViewerTexture
{
public:
    std::uint32_t name=0;
    int discard=0;
    explicit LLViewerTexture(std::uint32_t textureName=0,int discardLevel=0):name(textureName),discard(discardLevel) {}
    int getDiscardLevel() const {return discard;}
};
class LLViewerFetchedTexture:public LLViewerTexture
{
public:
    using LLViewerTexture::LLViewerTexture;
    inline static LLPointer<LLViewerFetchedTexture> sWhiteImagep;
    inline static LLPointer<LLViewerFetchedTexture> sFlatNormalImagep;
};

class LLGLTFMaterial
{
public:
    enum AlphaMode {ALPHA_MODE_OPAQUE=0,ALPHA_MODE_BLEND,ALPHA_MODE_MASK};
    enum TextureInfo {GLTF_TEXTURE_INFO_BASE_COLOR=0,GLTF_TEXTURE_INFO_NORMAL,
        GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS,GLTF_TEXTURE_INFO_OCCLUSION=GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS,
        GLTF_TEXTURE_INFO_EMISSIVE,GLTF_TEXTURE_INFO_COUNT};
    struct TextureTransform {
        using Pack=F32[8];
        std::array<F32,8> packed{{1,1,0,0,0,0,0,0}};
        void getPacked(Pack& output) const {std::copy(packed.begin(),packed.end(),output);}
    };
    struct Color3 {F32 mV[3]={0,0,0};};
    std::array<TextureTransform,GLTF_TEXTURE_INFO_COUNT> mTextureTransform;
    Color3 mEmissiveColor;
    F32 mMetallicFactor=1.f,mRoughnessFactor=1.f,mAlphaCutoff=.5f;
    AlphaMode mAlphaMode=ALPHA_MODE_OPAQUE;
};

class LLFetchedGLTFMaterial:public LLGLTFMaterial
{
public:
    LLPointer<LLViewerFetchedTexture> mBaseColorTexture,mNormalTexture,mMetallicRoughnessTexture,mEmissiveTexture;
    void bind(LLViewerTexture* media_tex=nullptr);
};

struct LLShaderMgr
{
    enum {MINIMUM_ALPHA=0,DIFFUSE_MAP,TEXTURE_BASE_COLOR_TRANSFORM,BUMP_MAP,SPECULAR_MAP,EMISSIVE_MAP,
        ROUGHNESS_FACTOR,METALLIC_FACTOR,EMISSIVE_COLOR,TEXTURE_NORMAL_TRANSFORM,
        TEXTURE_METALLIC_ROUGHNESS_TRANSFORM,TEXTURE_EMISSIVE_TRANSFORM,BIND_UNIFORM_COUNT};
};
struct LLPipeline
{
    inline static bool sShadowRender=false,sImpostorRender=false;
};

namespace firedodo_gltf_bind_test
{
enum class CallKind {BindTexture,Uniform1f,Uniform3fv,Uniform4fv};
struct Call
{
    CallKind kind=CallKind::Uniform1f;
    int uniform=0,count=0;
    std::array<F32,8> values{};
    LLViewerTexture* texture=nullptr;
};
struct Sink
{
    virtual ~Sink()=default;
    virtual void apply(const Call& call)=0;
};
inline const char* uniformName(int uniform)
{
    switch(uniform) {
    case LLShaderMgr::MINIMUM_ALPHA:return "minimum_alpha";
    case LLShaderMgr::DIFFUSE_MAP:return "diffuseMap";
    case LLShaderMgr::TEXTURE_BASE_COLOR_TRANSFORM:return "texture_base_color_transform";
    case LLShaderMgr::BUMP_MAP:return "bumpMap";
    case LLShaderMgr::SPECULAR_MAP:return "specularMap";
    case LLShaderMgr::EMISSIVE_MAP:return "emissiveMap";
    case LLShaderMgr::ROUGHNESS_FACTOR:return "roughnessFactor";
    case LLShaderMgr::METALLIC_FACTOR:return "metallicFactor";
    case LLShaderMgr::EMISSIVE_COLOR:return "emissiveColor";
    case LLShaderMgr::TEXTURE_NORMAL_TRANSFORM:return "texture_normal_transform";
    case LLShaderMgr::TEXTURE_METALLIC_ROUGHNESS_TRANSFORM:return "texture_metallic_roughness_transform";
    case LLShaderMgr::TEXTURE_EMISSIVE_TRANSFORM:return "texture_emissive_transform";
    default:return nullptr;
    }
}
inline int textureRole(int uniform)
{
    switch(uniform) {
    case LLShaderMgr::DIFFUSE_MAP:return 0;
    case LLShaderMgr::BUMP_MAP:return 1;
    case LLShaderMgr::SPECULAR_MAP:return 2;
    case LLShaderMgr::EMISSIVE_MAP:return 3;
    default:return -1;
    }
}
struct State
{
    std::array<LLViewerTexture*,LLShaderMgr::BIND_UNIFORM_COUNT> textures{};
    std::array<std::array<F32,8>,LLShaderMgr::BIND_UNIFORM_COUNT> values{};
    std::array<int,LLShaderMgr::BIND_UNIFORM_COUNT> widths{};
};
inline bool sameState(const State& a,const State& b)
{
    if(a.textures!=b.textures || a.widths!=b.widths) return false;
    for(std::size_t at=0;at<a.values.size();++at)
        if(std::memcmp(a.values[at].data(),b.values[at].data(),sizeof(a.values[at]))!=0) return false;
    return true;
}
inline bool sameCall(const Call& a,const Call& b)
{
    return a.kind==b.kind && a.uniform==b.uniform && a.count==b.count && a.texture==b.texture &&
        std::memcmp(a.values.data(),b.values.data(),sizeof(a.values))==0;
}
}

class LLGLSLShader
{
    void record(const firedodo_gltf_bind_test::Call& call)
    {
        using namespace firedodo_gltf_bind_test;
        if(call.uniform<0 || call.uniform>=LLShaderMgr::BIND_UNIFORM_COUNT)
            throw std::runtime_error("bind facade uniform outside actual body contract");
        const auto slot=static_cast<std::size_t>(call.uniform);
        if(call.kind==CallKind::BindTexture) state.textures[slot]=call.texture;
        else {
            const int width=call.kind==CallKind::Uniform1f?1:call.count*(call.kind==CallKind::Uniform3fv?3:4);
            if(width<0 || width>static_cast<int>(call.values.size())) throw std::runtime_error("bind facade uniform width");
            std::copy_n(call.values.begin(),static_cast<std::size_t>(width),state.values[slot].begin());
            state.widths[slot]=width;
        }
        calls.push_back(call);
        if(sink) sink->apply(call);
    }
public:
    inline static LLGLSLShader* sCurBoundShaderPtr=nullptr;
    firedodo_gltf_bind_test::Sink* sink=nullptr;
    firedodo_gltf_bind_test::State state;
    std::vector<firedodo_gltf_bind_test::Call> calls;
    void bindTexture(int uniform,LLViewerTexture* texture)
    {
        firedodo_gltf_bind_test::Call call;call.kind=firedodo_gltf_bind_test::CallKind::BindTexture;
        call.uniform=uniform;call.texture=texture;record(call);
    }
    void uniform1f(int uniform,F32 value)
    {
        firedodo_gltf_bind_test::Call call;call.kind=firedodo_gltf_bind_test::CallKind::Uniform1f;
        call.uniform=uniform;call.count=1;call.values[0]=value;record(call);
    }
    void uniform3fv(int uniform,int count,const F32* values)
    {
        if(count!=1 || !values) throw std::runtime_error("actual bind uniform3fv facade contract");
        firedodo_gltf_bind_test::Call call;call.kind=firedodo_gltf_bind_test::CallKind::Uniform3fv;
        call.uniform=uniform;call.count=count;std::copy_n(values,3,call.values.begin());record(call);
    }
    void uniform4fv(int uniform,int count,const F32* values)
    {
        if(count!=2 || !values) throw std::runtime_error("actual bind uniform4fv facade contract");
        firedodo_gltf_bind_test::Call call;call.kind=firedodo_gltf_bind_test::CallKind::Uniform4fv;
        call.uniform=uniform;call.count=count;std::copy_n(values,8,call.values.begin());record(call);
    }
    void clearCalls() {calls.clear();}
};

#include "../firedodo_gltf_material_bind.h"
