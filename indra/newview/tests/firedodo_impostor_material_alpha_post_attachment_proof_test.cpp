// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define main firedodoLegacyAlphaCompanionProofMain
#include "firedodo_impostor_material_legacy_attachment_proof_test.cpp"
#undef main
namespace {
void alphaFixture(Fixture& f) {
    for(auto& map:f.cull.maps)map.clear();
    for(unsigned at=0;at<3;++at) {
        auto& object=f.objects[at];auto& te=object.materials[0];auto& info=f.infos[at];auto& face=object.mDrawable->faces[0];
        te.parameters.pointer=nullptr;te.material={};te.resolved=nullptr;te.fullbright=at==0;te.color.mV[3]=.75f;
        face.pool=LLDrawPool::POOL_ALPHA;face.maskable=false;info.mMaterial.pointer=nullptr;info.mGLTFMaterial.pointer=nullptr;info.mMaterialID={};
        info.mNormalMap.pointer=info.mSpecularMap.pointer=nullptr;info.mTexture.pointer=&object.textures[0];info.mFullbright=te.fullbright;
        if(at==1){object.makeMesh(true);face.rigged=true;face.mAvatar=&f.avatar;face.mSkinInfo.pointer=&object.skin;info.mAvatar.pointer=&f.avatar;info.mSkinInfo.pointer=&object.skin;}
        const U32 pass=at==1?LLRenderPass::PASS_ALPHA_RIGGED:LLRenderPass::PASS_ALPHA;f.groups[at].mDrawMap.clear();
        f.groups[at].mDrawMap[pass].push_back({&info});f.cull.maps[pass].push_back(&info);
    }
    f.cull.riggedAlphaGroups={&f.groups[1]};f.cull.alphaGroups={&f.groups[2],&f.groups[0]};
}
void alphaProof() {
    Fixture f;alphaFixture(f);Proof proof;const char* reason=nullptr;
    check(f.build(proof,&reason)&&proof.owner(f.avatar),"mixed ordinary/fullbright/static/rigged alpha source has complete exact ownership");
    check(proof.hasAlphaFamily() && !proof.hasLitAlphaFamily() && !proof.hasFullbrightFamily() && !proof.hasLegacyFamily() && !proof.hasFamily(false),"sorted alpha permission never leaks into deferred/fullbright-post banks");
    check(proof.alphaOrder[0]==std::vector<LLDrawInfo*>{&f.infos[1]} && proof.alphaOrder[1]==std::vector<LLDrawInfo*>{&f.infos[2],&f.infos[0]},
        "actual group execution order is retained even when RenderMap insertion order differs");
    std::reverse(f.cull.alphaGroups.begin(),f.cull.alphaGroups.end());check(!proof.owner(f.avatar),"reordered live alpha groups invalidate a frozen source");
    check(f.build(proof)&&proof.alphaOrder[1][0]==&f.infos[0],"a fresh exact observation may adopt the new live order");
    for(unsigned mutation=0;mutation<12;++mutation) {
        Fixture data;alphaFixture(data);
        switch(mutation){case 0:data.cull.alphaGroups.push_back(&data.groups[0]);break;case 1:data.cull.riggedAlphaGroups.clear();break;
            case 2:data.cull.maps[LLRenderPass::PASS_ALPHA].push_back(&data.infos[0]);break;
            case 3:data.buffers[0].emissiveStream=true;break;case 4:data.infos[0].mHasGlow=true;break;
            case 5:data.objects[0].materials[0].glow=.1f;break;case 6:data.objects[0].materials[0].bump=true;break;
            case 7:data.objects[0].materials[0].shiny=1;break;case 8:data.infos[0].mMaterial.pointer=&data.material;break;
            case 9:data.objects[0].materials[0].parameters.pointer=&data.material;data.objects[0].materials[0].material.value=123;break;
            case 10:data.infos[1].mAvatar.pointer=nullptr;break;case 11:data.objects[0].materials[0].color.mV[3]=0;break;}
        Proof rejected;check(!data.build(rejected),"duplicate/missing/foreign/glow/material/rigging/coverage evidence refuses the whole alpha source");
    }
    for(unsigned mutation=0;mutation<6;++mutation) {
        Fixture data;alphaFixture(data);Proof current;check(data.build(current),"mutable alpha fixture starts certified");
        switch(mutation){case 0:data.infos[0].mFullbright=false;break;case 1:++data.infos[0].mBlendFuncSrc;break;
            case 2:++data.infos[0].mBlendFuncDst;break;case 3:data.cull.alphaGroups.pop_back();break;
            case 4:data.groups[0].mDrawMap[LLRenderPass::PASS_ALPHA].clear();break;case 5:data.buffers[1].emissiveStream=true;break;}
        check(!current.owner(data.avatar),"current family, blend, exact group tape and extra physical stream remain frozen until publication");
    }
}
}
#ifndef FIREDODO_IMPOSTOR_ALPHA_POST_PROOF_COMPANION
int main(){try{alphaProof();std::cout<<"PASS alpha post attachment proof "<<checks<<" checks\n";return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL alpha post attachment proof: "<<error.what()<<'\n';return 1;}}
#endif
