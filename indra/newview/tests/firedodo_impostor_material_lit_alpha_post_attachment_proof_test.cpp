// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define FIREDODO_IMPOSTOR_ALPHA_POST_PROOF_COMPANION
#include "firedodo_impostor_material_alpha_post_attachment_proof_test.cpp"
namespace {
void litAlphaFixture(Fixture& f,unsigned mask,bool rigged) {
    alphaFixture(f);auto& legacy=f.objects[0];auto& lte=legacy.materials[0];auto& li=f.infos[0];auto& lf=legacy.mDrawable->faces[0];
    lte.parameters.pointer=&f.material;lte.material.value=901;lte.fullbright=(mask&4u)!=0;f.material.alpha=LLMaterial::DIFFUSE_ALPHA_MODE_BLEND;
    f.material.normalID.value=mask&8u?501:0;f.material.specularID.value=mask&4u?502:0;f.material.empty=false;
    li.mMaterial.pointer=&f.material;li.mMaterialID=f.material.hash;li.mDiffuseAlphaMode=f.material.alpha;li.mShaderMask=U8(mask+(rigged?16u:0u));
    li.mFullbright=lte.fullbright;li.mNormalMap.pointer=mask&8u?&f.images[1]:nullptr;li.mSpecularMap.pointer=mask&4u?&f.images[2]:nullptr;
    legacy.normalImage=&f.images[1];legacy.specularImage=&f.images[2];legacy.makeMesh(rigged);
    lf.rigged=rigged;lf.mAvatar=rigged?&f.avatar:nullptr;lf.mSkinInfo.pointer=rigged?&legacy.skin:nullptr;
    li.mAvatar.pointer=rigged?&f.avatar:nullptr;li.mSkinInfo.pointer=rigged?&legacy.skin:nullptr;
    auto& pbr=f.objects[1];auto& pte=pbr.materials[0];auto& pi=f.infos[1];auto& pf=pbr.mDrawable->faces[0];
    pte.resolved=&f.pbr;pte.fullbright=false;f.pbr.mAlphaMode=LLGLTFMaterial::ALPHA_MODE_BLEND;
    f.pbr.mBaseColorTexture.pointer=&f.images[0];f.pbr.mNormalTexture.pointer=&f.images[1];f.pbr.mMetallicRoughnessTexture.pointer=&f.images[2];f.pbr.mEmissiveTexture.pointer=&f.images[3];
    pi.mGLTFMaterial.pointer=&f.pbr;pi.mMaterialID=f.pbr.hash;pi.mTexture.pointer=nullptr;pi.mFullbright=false;pbr.makeMesh(!rigged);
    pf.rigged=!rigged;pf.mAvatar=!rigged?&f.avatar:nullptr;pf.mSkinInfo.pointer=!rigged?&pbr.skin:nullptr;
    pi.mAvatar.pointer=!rigged?&f.avatar:nullptr;pi.mSkinInfo.pointer=!rigged?&pbr.skin:nullptr;
    for(auto& map:f.cull.maps)map.clear();f.cull.alphaGroups.clear();f.cull.riggedAlphaGroups.clear();
    for(unsigned at=0;at<3;++at) {const bool skin=f.infos[at].mAvatar.get()!=nullptr;const U32 pass=skin?LLRenderPass::PASS_ALPHA_RIGGED:LLRenderPass::PASS_ALPHA;
        f.groups[at].mDrawMap.clear();f.groups[at].mDrawMap[pass].push_back({&f.infos[at]});f.cull.maps[pass].push_back(&f.infos[at]);
        (skin?f.cull.riggedAlphaGroups:f.cull.alphaGroups).push_back(&f.groups[at]);}
}
void litAlphaProof() {
    for(unsigned mask:{1u,5u,9u,13u})for(bool rigged:{false,true}) {Fixture f;litAlphaFixture(f,mask,rigged);Proof proof;const char* reason=nullptr;
        check(f.build(proof,&reason) && proof.owner(f.avatar) && !reason,"all eight actual LLMaterial BLEND shaders coexist with PBR BLEND and ordinary alpha");
        const auto* legacy=proof.find(&f.infos[0]);const auto* pbr=proof.find(&f.infos[1]);
        check(legacy && legacy->legacy && legacy->alphaBlend && legacy->legacyPass==mask+(rigged?16u:0u) && !legacy->alphaFullbright &&
            pbr && pbr->pbr && pbr->alphaBlend,"material blend ownership is distinct from ordinary fullbright shader selection");
        check(proof.hasAlphaFamily() && proof.hasLitAlphaFamily() && !proof.hasLegacyFamily() && !proof.hasPbrFamily(false) && !proof.hasFullbrightFamily(),"alpha permissions do not request unrelated deferred/post phases");
    }
    for(unsigned mutation=0;mutation<12;++mutation) {Fixture f;litAlphaFixture(f,13,false);Proof proof;
        switch(mutation){case 0:f.infos[0].mShaderMask=9;break;case 1:f.infos[0].mNormalMap.pointer=nullptr;break;
            case 2:f.infos[0].mMaterialID.value++;break;case 3:f.material.empty=true;break;case 4:f.infos[1].mGLTFMaterial.pointer=nullptr;break;
            case 5:f.pbr.mAlphaMode=LLGLTFMaterial::ALPHA_MODE_MASK;break;case 6:f.infos[0].mHasGlow=true;break;
            case 7:f.buffers[1].emissiveStream=true;break;case 8:f.infos[0].mTextureList.push_back({&f.images[0]});f.infos[0].mTextureList.push_back({&f.images[1]});break;
            case 9:f.objects[0].materials[0].color.mV[3]=0;break;case 10:f.infos[0].mShaderMask=29;break;case 11:f.cull.maps[LLRenderPass::PASS_ALPHA].push_back(&f.infos[0]);break;}
        const auto message=std::string("wrong material permutation/roles/hash/physical ownership or unsupported writes must reject: mutation=")+std::to_string(mutation);
        check(!f.build(proof),message.c_str());
    }
    for(unsigned mutation=0;mutation<8;++mutation) {Fixture f;litAlphaFixture(f,13,true);Proof proof;check(f.build(proof),"mutable lit material proof starts complete");
        switch(mutation){case 0:++f.material.hash.value;break;case 1:++f.pbr.hash.value;break;case 2:f.infos[0].mShaderMask=17;break;
            case 3:f.infos[1].mHasGlow=true;break;case 4:++f.infos[0].mBlendFuncDst;break;case 5:++f.images[2].id.value;break;
            case 6:f.cull.alphaGroups.pop_back();break;case 7:f.infos[0].mFullbright=!f.infos[0].mFullbright;break;}
        check(!proof.owner(f.avatar),"material, texture, blend, ordered group and fullbright source facts stay immutable until publication");
    }
    Fixture coverage;litAlphaFixture(coverage,13,false);coverage.material.alpha=LLMaterial::DIFFUSE_ALPHA_MODE_NONE;coverage.infos[0].mDiffuseAlphaMode=coverage.material.alpha;
    Proof forced;check(coverage.build(forced),"actual PASS_ALPHA/BLEND shader remains valid when TE coverage forces an authored opaque legacy material into transparency");
}
void pbrCoarsePoolProof() {
    // Match production's distinction between an earlier LLFace classification
    // and the current physical pass selected from the resolved PBR material.
    for(U32 coarse:{U32(0),U32(LLDrawPool::POOL_SIMPLE),U32(LLDrawPool::POOL_GLTF_PBR)})for(bool legacyRigged:{false,true}) {
        Fixture f;litAlphaFixture(f,13,legacyRigged);
        auto& face=f.objects[1].mDrawable->faces[0];face.pool=coarse;
        FiredodoImpostorMaterialAttachmentSet observed;const char* reason=nullptr;
        check(firedodoImpostorMaterialAttachmentsPolicy(f.avatar,observed,&reason) && !reason,
            "resolved PBR BLEND preflight is independent of stale zero/SIMPLE/GLTF coarse face pools");
        Proof proof;
        check(proof.build(f.avatar,observed,f.cull,&reason) && !reason && proof.owner(f.avatar),
            "stale coarse pool still requires the complete current PBR alpha physical source proof");
        const auto* physical=proof.find(&f.infos[1]);
        check(physical && physical->pbr && physical->alphaBlend && physical->rigged==!legacyRigged &&
            physical->pass==U32(legacyRigged?LLRenderPass::PASS_ALPHA:LLRenderPass::PASS_ALPHA_RIGGED),
            "static and rigged PBR BLEND ownership comes from the exact actual alpha pass");
        f.pbr.mAlphaMode=LLGLTFMaterial::ALPHA_MODE_OPAQUE;
        check(!proof.owner(f.avatar),"resolved alpha-mode drift invalidates a frozen source despite unchanged coarse pool");
        for(unsigned mutation=0;mutation<4;++mutation) {
            Fixture invalid;litAlphaFixture(invalid,13,legacyRigged);
            invalid.objects[1].mDrawable->faces[0].pool=coarse;
            auto& groups=legacyRigged?invalid.cull.alphaGroups:invalid.cull.riggedAlphaGroups;
            const auto removeGroup=[&]() {groups.erase(std::remove(groups.begin(),groups.end(),&invalid.groups[1]),groups.end());};
            if(mutation==0) {
                // Even a self-consistent opaque draw-map/group arrangement
                // cannot replace the BLEND material's required physical pass.
                const U32 alpha=legacyRigged?LLRenderPass::PASS_ALPHA:LLRenderPass::PASS_ALPHA_RIGGED;
                const U32 opaque=legacyRigged?LLRenderPass::PASS_GLTF_PBR:LLRenderPass::PASS_GLTF_PBR_RIGGED;
                auto& draws=invalid.cull.maps[alpha];draws.erase(std::remove(draws.begin(),draws.end(),&invalid.infos[1]),draws.end());
                invalid.cull.maps[opaque].push_back(&invalid.infos[1]);
                invalid.groups[1].mDrawMap.clear();invalid.groups[1].mDrawMap[opaque].push_back({&invalid.infos[1]});
                removeGroup();
            } else if(mutation==1) removeGroup();
            else if(mutation==2) {
                for(auto& group:groups)if(group==&invalid.groups[1])group=&invalid.groups[0];
            } else invalid.pbr.mAlphaMode=LLGLTFMaterial::ALPHA_MODE_MASK;
            Proof rejected;
            check(!invalid.build(rejected),
                "stale pool never permits wrong physical pass, missing/wrong alpha group or mismatched resolved alpha mode");
        }
    }
}
}
int main(){try{alphaProof();litAlphaProof();pbrCoarsePoolProof();std::cout<<"PASS lit alpha post attachment proof "<<checks<<" checks\n";return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL lit alpha post attachment proof: "<<error.what()<<'\n';return 1;}}
