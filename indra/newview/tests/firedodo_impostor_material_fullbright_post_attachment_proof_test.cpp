// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reuse the independently exercised legacy viewer ownership fixture; the
// renamed entry point is not run by this executable.
#define main firedodoLegacyCompanionProofMain
#include "firedodo_impostor_material_legacy_attachment_proof_test.cpp"
#undef main

namespace {
void postFixture(Fixture& f,bool masked,bool rigged,bool material) {
    auto& object=f.objects[0];auto& te=object.materials[0];auto& info=f.infos[0];auto& face=object.mDrawable->faces[0];
    for(auto& map:f.cull.maps)map.clear();f.groups[0].mDrawMap.clear();
    const U32 pass=masked?(rigged?LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED:LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK):
        (rigged?LLRenderPass::PASS_FULLBRIGHT_RIGGED:LLRenderPass::PASS_FULLBRIGHT);
    te.fullbright=true;te.shiny=0;info.mFullbright=true;info.mShiny=0;
    if(material) {
        f.material.alpha=static_cast<U8>(masked?LLMaterial::DIFFUSE_ALPHA_MODE_MASK:LLMaterial::DIFFUSE_ALPHA_MODE_NONE);
        f.material.environment=0;info.mDiffuseAlphaMode=f.material.alpha;
    } else {
        te.parameters.pointer=nullptr;te.material={};info.mMaterial.pointer=nullptr;info.mMaterialID={};
        info.mNormalMap.pointer=info.mSpecularMap.pointer=nullptr;face.pool=masked?LLDrawPool::POOL_ALPHA:LLDrawPool::POOL_SIMPLE;
        face.maskable=masked;
    }
    f.groups[0].mDrawMap[pass].push_back({&info});f.cull.maps[pass].push_back(&info);
}
void fullbrightProof() {
    for(unsigned mask=0;mask<2;++mask)for(unsigned rigged=0;rigged<2;++rigged)for(unsigned legacy=0;legacy<2;++legacy) {
        Fixture f(rigged?12:0,false);postFixture(f,mask!=0,rigged!=0,legacy!=0);Proof proof;const char* reason=nullptr;
        check(f.build(proof,&reason),"ordinary and MASK post attachments own both static and rigged actual source routes");
        check(proof.hasFullbrightFamily() && !proof.hasLegacyFamily() && !proof.hasFamily(false) && !proof.hasFamily(true) &&
            proof.fullbrightDrawCount(mask!=0,rigged!=0)==1 && proof.owner(f.avatar),"post permissions never leak into deferred banks");
        check(proof.draws[0].fullbright && !proof.draws[0].legacy && proof.matches(proof.draws[0]),"physical post draw freezes complete face/material ownership");
        f.infos[0].mFullbright=false;check(!proof.owner(f.avatar),"fullbright draw-state mutation invalidates the frozen observation");
        f.infos[0].mFullbright=true;check(proof.owner(f.avatar),"identical source ownership can be recertified");
        f.infos[0].mShiny=1;check(!proof.owner(f.avatar),"shiny source route cannot masquerade as ordinary fullbright");
        f.infos[0].mShiny=0;
        if(legacy) {++f.material.hash.value;check(!proof.owner(f.avatar),"ignored legacy role material still retains exact immutable identity");}
    }
    for(unsigned mutation=0;mutation<5;++mutation) {
        Fixture f(0,false);postFixture(f,false,false,false);
        auto& te=f.objects[0].materials[0];
        switch(mutation){case 0:te.shiny=1;break;case 1:te.glow=.1f;break;case 2:te.bump=1;break;
            case 3:te.color.mV[3]=.5f;break;case 4:te.material.value=99;break;}
        Proof proof;check(!f.build(proof),"unsupported shiny/glow/bump/BLEND/unresolved material remains fail-closed");
    }
}
}
int main(){try{fullbrightProof();std::cout<<"PASS fullbright post attachment proof "<<checks<<" checks\n";return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL fullbright post attachment proof: "<<error.what()<<'\n';return 1;}}
