// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "firedodo_gltf_material_bind_fixture.h"
#include <iostream>
#include <limits>
#include <string>

namespace
{
using namespace firedodo_gltf_bind_test;
unsigned checks=0;
void check(bool value,const char* message)
{
    ++checks;if(!value) throw std::runtime_error(message);
}
bool bits(const F32* a,const F32* b,std::size_t count)
{
    return std::memcmp(a,b,count*sizeof(F32))==0;
}
struct Trace final:Sink
{
    std::vector<Call> calls;
    void apply(const Call& call) override {calls.push_back(call);}
};
struct Fixture
{
    LLViewerFetchedTexture base{101},normal{102},orm{103},emissive{104},white{901},flat{902};
    LLViewerTexture media{201};
    LLFetchedGLTFMaterial material;
    LLGLSLShader shader;
    Trace trace;
    Fixture()
    {
        LLViewerFetchedTexture::sWhiteImagep=&white;LLViewerFetchedTexture::sFlatNormalImagep=&flat;
        LLGLSLShader::sCurBoundShaderPtr=&shader;shader.sink=&trace;
        material.mBaseColorTexture=&base;material.mNormalTexture=&normal;
        material.mMetallicRoughnessTexture=&orm;material.mEmissiveTexture=&emissive;
        material.mRoughnessFactor=.31f;material.mMetallicFactor=.73f;material.mAlphaCutoff=.42f;
        material.mEmissiveColor={{.19f,.37f,2.1f}};
        for(std::size_t role=0;role<material.mTextureTransform.size();++role) {
            const F32 n=static_cast<F32>(role);
            material.mTextureTransform[role].packed={{1+n*.1f,-1-n*.2f,.13f+n*.17f,0.f,
                -.23f+n*.19f,.29f+n*.11f,-0.f,0.f}};
        }
    }
    ~Fixture()
    {
        LLGLSLShader::sCurBoundShaderPtr=nullptr;LLViewerFetchedTexture::sWhiteImagep=nullptr;
        LLViewerFetchedTexture::sFlatNormalImagep=nullptr;LLPipeline::sShadowRender=LLPipeline::sImpostorRender=false;
    }
    void scope(bool shadow,bool impostor)
    {
        LLPipeline::sShadowRender=shadow;LLPipeline::sImpostorRender=impostor;
        LLGLSLShader::sCurBoundShaderPtr=&shader;
    }
    void clearCalls() {shader.clearCalls();trace.calls.clear();}
};

void poison(LLGLSLShader& shader,LLViewerTexture* texture,std::uint32_t seed)
{
    for(std::size_t slot=0;slot<shader.state.values.size();++slot) {
        shader.state.textures[slot]=texture;shader.state.widths[slot]=8;
        for(std::size_t lane=0;lane<8;++lane) {
            // Includes distinct quiet NaNs: untouched shadow-only state must
            // preserve bits, not merely compare approximately equal floats.
            const std::uint32_t word=0x7fc00000u+seed+static_cast<std::uint32_t>(slot*8+lane);
            std::memcpy(&shader.state.values[slot][lane],&word,sizeof(word));
        }
    }
}
bool sameEffective(const State& a,const State& b)
{
    for(int uniform=0;uniform<LLShaderMgr::BIND_UNIFORM_COUNT;++uniform) {
        const auto slot=static_cast<std::size_t>(uniform);
        if(textureRole(uniform)>=0) {
            if(a.textures[slot]!=b.textures[slot]) return false;
        } else if(a.widths[slot]!=b.widths[slot] || a.widths[slot]<0 || a.widths[slot]>8 ||
            !bits(a.values[slot].data(),b.values[slot].data(),static_cast<std::size_t>(a.widths[slot]))) return false;
    }
    return true;
}
void verifyForwarding(const Fixture& data)
{
    check(data.trace.calls.size()==data.shader.calls.size(),"external sink sees every actual production call once");
    for(std::size_t at=0;at<data.shader.calls.size();++at) {
        check(sameCall(data.trace.calls[at],data.shader.calls[at]),"sink forwards exact texture identity and packed uniform bits");
        check(uniformName(data.shader.calls[at].uniform)!=nullptr,"every actual binder slot names its real GL uniform");
    }
}
void verifyFull(const Fixture& data,LLViewerTexture* media=nullptr)
{
    const auto& state=data.shader.state;const auto& material=data.material;
    check(data.shader.calls.size()==12,"full material writes the complete current twelve-call binding contract");
    std::array<unsigned,LLShaderMgr::BIND_UNIFORM_COUNT> seen{};
    for(const auto& call:data.shader.calls) ++seen[static_cast<std::size_t>(call.uniform)];
    for(const auto count:seen) check(count==1,"every full-material role/factor/transform is replaced exactly once");
    const F32 expectedCutoff=material.mAlphaMode==LLGLTFMaterial::ALPHA_MODE_MASK?material.mAlphaCutoff:-1.f;
    check(bits(state.values[LLShaderMgr::MINIMUM_ALPHA].data(),&expectedCutoff,1),"MASK owns cutoff; OPAQUE and BLEND explicitly reset it to minus one");
    check(state.textures[LLShaderMgr::DIFFUSE_MAP]==(media?media:material.mBaseColorTexture.notNull()?
        material.mBaseColorTexture.get():LLViewerFetchedTexture::sWhiteImagep.get()),"actual base role uses media, fetched image or white fallback");
    check(state.textures[LLShaderMgr::BUMP_MAP]==(material.mNormalTexture.notNull()&&material.mNormalTexture->getDiscardLevel()<=4?
        material.mNormalTexture.get():LLViewerFetchedTexture::sFlatNormalImagep.get()),"normal fallback follows actual discard threshold exactly");
    check(state.textures[LLShaderMgr::SPECULAR_MAP]==(material.mMetallicRoughnessTexture.notNull()?
        material.mMetallicRoughnessTexture.get():LLViewerFetchedTexture::sWhiteImagep.get()),"actual ORM role retains its white fallback");
    check(state.textures[LLShaderMgr::EMISSIVE_MAP]==(media?media:material.mEmissiveTexture.notNull()?
        material.mEmissiveTexture.get():LLViewerFetchedTexture::sWhiteImagep.get()),"media overrides emissive independently of authored image");
    check(bits(state.values[LLShaderMgr::ROUGHNESS_FACTOR].data(),&material.mRoughnessFactor,1)&&
        bits(state.values[LLShaderMgr::METALLIC_FACTOR].data(),&material.mMetallicFactor,1)&&
        bits(state.values[LLShaderMgr::EMISSIVE_COLOR].data(),material.mEmissiveColor.mV,3),
        "all actual material factors overwrite poisoned previous uniforms bit exactly");
    const std::array<int,4> transforms{{LLShaderMgr::TEXTURE_BASE_COLOR_TRANSFORM,LLShaderMgr::TEXTURE_NORMAL_TRANSFORM,
        LLShaderMgr::TEXTURE_METALLIC_ROUGHNESS_TRANSFORM,LLShaderMgr::TEXTURE_EMISSIVE_TRANSFORM}};
    for(std::size_t role=0;role<transforms.size();++role)
        check(state.widths[static_cast<std::size_t>(transforms[role])]==8&&
            bits(state.values[static_cast<std::size_t>(transforms[role])].data(),material.mTextureTransform[role].packed.data(),8),
            "all four complete packed KHR transforms preserve signed scale, rotation, offset and signed zero");
    verifyForwarding(data);
}

void completeScopes()
{
    for(const auto mode:{LLGLTFMaterial::ALPHA_MODE_OPAQUE,LLGLTFMaterial::ALPHA_MODE_MASK,LLGLTFMaterial::ALPHA_MODE_BLEND})
        for(unsigned scope=0;scope<3;++scope) {
            Fixture data;data.material.mAlphaMode=mode;poison(data.shader,&data.media,31);
            data.scope(scope==1,scope!=0);data.material.bind();verifyFull(data);
        }
}
void maskToOpaqueHistories()
{
    Fixture data;LLGLSLShader main,impostor;
    LLFetchedGLTFMaterial previous=data.material;previous.mAlphaMode=LLGLTFMaterial::ALPHA_MODE_MASK;
    previous.mAlphaCutoff=.91f;previous.mRoughnessFactor=.97f;previous.mMetallicFactor=.02f;
    previous.mNormalTexture=&data.white;previous.mMetallicRoughnessTexture=&data.flat;
    previous.mEmissiveTexture=&data.normal;previous.mEmissiveColor={{8,1,.4f}};
    for(auto& transform:previous.mTextureTransform) transform.packed={{-2,3,.8f,0,.4f,-.6f,0,0}};
    poison(main,&data.white,11);poison(impostor,&data.flat,211);
    LLGLSLShader::sCurBoundShaderPtr=&main;LLPipeline::sShadowRender=false;LLPipeline::sImpostorRender=false;
    previous.bind(&data.media);main.clearCalls();data.material.bind();
    LLGLSLShader::sCurBoundShaderPtr=&impostor;LLPipeline::sShadowRender=true;LLPipeline::sImpostorRender=true;
    previous.bind();impostor.clearCalls();data.material.bind();
    check(sameEffective(main.state,impostor.state),"main and impostor produce identical effective state after different poisoned MASK histories");
    check(main.calls.size()==impostor.calls.size(),"impostor issues the same full-material call count as main rendering");
    for(std::size_t at=0;at<main.calls.size();++at)
        check(sameCall(main.calls[at],impostor.calls[at]),"impostor full binding uses exactly the same calls and values as main");
    check(impostor.state.values[LLShaderMgr::MINIMUM_ALPHA][0]==-1.f,
        "previous MASK cutoff cannot silently clip later opaque impostor geometry");
    check(impostor.state.textures[LLShaderMgr::BUMP_MAP]==&data.normal&&
        impostor.state.textures[LLShaderMgr::SPECULAR_MAP]==&data.orm&&
        impostor.state.textures[LLShaderMgr::EMISSIVE_MAP]==&data.emissive,
        "impostor material roles cannot inherit previous normal, ORM or emissive images");
}
void shadowOnlyHistory()
{
    for(const auto mode:{LLGLTFMaterial::ALPHA_MODE_OPAQUE,LLGLTFMaterial::ALPHA_MODE_MASK,LLGLTFMaterial::ALPHA_MODE_BLEND})
        for(bool media:{false,true}) for(bool absent:{false,true}) {
            Fixture data;data.material.mAlphaMode=mode;data.scope(true,false);
            poison(data.shader,&data.media,71);const auto before=data.shader.state;auto expected=before;
            if(absent) {
                data.material.mBaseColorTexture=nullptr;data.material.mNormalTexture=nullptr;
                data.material.mMetallicRoughnessTexture=nullptr;data.material.mEmissiveTexture=nullptr;
            }
            data.material.bind(media?&data.media:nullptr);
            const bool mask=mode==LLGLTFMaterial::ALPHA_MODE_MASK;
            check(data.shader.calls.size()==(mask?3u:2u),"real shadow-only pass retains its original restricted call count");
            std::size_t at=0;
            if(mask) {
                check(data.shader.calls[at].kind==CallKind::Uniform1f&&data.shader.calls[at].uniform==LLShaderMgr::MINIMUM_ALPHA&&
                    bits(data.shader.calls[at].values.data(),&data.material.mAlphaCutoff,1),"shadow MASK preserves the real alpha cutoff update");
                expected.values[LLShaderMgr::MINIMUM_ALPHA][0]=data.material.mAlphaCutoff;
                expected.widths[LLShaderMgr::MINIMUM_ALPHA]=1;++at;
            }
            auto* expectedBase=media?&data.media:absent?static_cast<LLViewerTexture*>(&data.white):&data.base;
            check(data.shader.calls[at].kind==CallKind::BindTexture&&data.shader.calls[at].uniform==LLShaderMgr::DIFFUSE_MAP&&
                data.shader.calls[at].texture==expectedBase,"shadow-only retains actual base/media/white binding");
            expected.textures[LLShaderMgr::DIFFUSE_MAP]=expectedBase;++at;
            check(data.shader.calls[at].kind==CallKind::Uniform4fv&&data.shader.calls[at].uniform==LLShaderMgr::TEXTURE_BASE_COLOR_TRANSFORM&&
                data.shader.calls[at].count==2,"shadow-only retains exactly the base texture transform");
            expected.values[LLShaderMgr::TEXTURE_BASE_COLOR_TRANSFORM]=data.material.mTextureTransform[0].packed;
            expected.widths[LLShaderMgr::TEXTURE_BASE_COLOR_TRANSFORM]=8;
            check(sameState(expected,data.shader.state),"all other shadow-only material slots retain bit-exact poisoned history including NaN payloads");
            verifyForwarding(data);
        }
}
void fallbacksAndMedia()
{
    for(unsigned missing=0;missing<16;++missing) for(const int discard:{-1,0,4,5}) for(bool media:{false,true})
        for(bool impostor:{false,true}) {
            Fixture data;data.scope(impostor,impostor);data.normal.discard=discard;
            if(missing&1u)data.material.mBaseColorTexture=nullptr;
            if(missing&2u)data.material.mNormalTexture=nullptr;
            if(missing&4u)data.material.mMetallicRoughnessTexture=nullptr;
            if(missing&8u)data.material.mEmissiveTexture=nullptr;
            poison(data.shader,&data.media,17);data.material.bind(media?&data.media:nullptr);verifyFull(data,media?&data.media:nullptr);
        }
}
}

int main()
{
    try {
        completeScopes();maskToOpaqueHistories();shadowOnlyHistory();fallbacksAndMedia();
        std::cout<<"PASS "<<checks<<" actual GLTF material bind checks\n";return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAIL "<<error.what()<<" after "<<checks<<" checks\n";return 1;
    }
}
