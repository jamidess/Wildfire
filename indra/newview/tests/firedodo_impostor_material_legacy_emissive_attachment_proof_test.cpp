// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reuse the original CPU-only viewer scaffold; execute this stage's assertions.
#define main firedodoLegacyProofBaselineMain
#include "firedodo_impostor_material_legacy_attachment_proof_test.cpp"
#undef main

namespace {
void brighten(Fixture& data,bool shiny=false) {
    data.objects[0].materials[0].fullbright=true;
    data.objects[0].materials[0].shiny=shiny;
    data.infos[0].mShiny=shiny;
    data.material.environment=shiny?U8(0):U8(17);
    data.infos[0].mFullbright=true;
}
void emissiveAdmission() {
    for(unsigned pass=0;pass<24;++pass) {
        for(bool mixed:{false,true}) {
            Fixture data(pass,mixed);Proof proof;
            check(data.build(proof)&&proof.owner(data.avatar),"all24 real deferred slots admit pure and mixed attachment sources");
            const auto* draw=proof.find(&data.infos[0]);
            check(draw&&draw->legacyPass==pass&&!draw->legacyFullbright&&draw->alphaMask==(pass%3==1),
                "emissive is a separate physical slot and never becomes MASK or fullbright by inference");
        }
        Fixture data(pass);Proof proof;brighten(data);
        check(data.build(proof)==(pass%3!=1),"only actualdeferred OPAQUE/EMISSIVE can carry face-owned fullbright");
        if(pass%3!=1) {
            const auto* draw=proof.find(&data.infos[0]);
            check(draw&&draw->legacyFullbright&&proof.owner(data.avatar),"actualphysical fullbright equals every frozen TE owner");
        }
    }
    for(bool shiny:{false,true}) {
        Fixture data(20);Proof proof;brighten(data,shiny);
        check(data.build(proof)&&proof.owner(data.avatar),"both stock reflective fullbright routing predicates are certified");
    }
    for(U8 shiny:{U8(1),U8(2),U8(3)}) {
        Fixture data(20);Proof proof;brighten(data,true);
        data.objects[0].materials[0].shiny=shiny;data.infos[0].mShiny=shiny;
        check(data.build(proof)&&proof.find(&data.infos[0])->legacyShiny==shiny,
            "the real U8 shininess levels remain exact material owner state rather than a boolean");
        data.infos[0].mShiny=shiny==3?U8(1):U8(shiny+1);
        check(!proof.owner(data.avatar),"a different nonzero physical shininess level invalidates the frozen TE proof");
    }
}
void emissiveRefusals() {
    for(unsigned mutation=0;mutation<10;++mutation) {
        Fixture data(20);Proof proof;brighten(data);
        switch(mutation) {
        case 0:data.material.environment=0;break;
        case 1:data.infos[0].mFullbright=false;break;
        case 2:data.objects[0].materials[0].fullbright=false;break;
        case 3:data.objects[0].mDrawable->faces[0].pool=LLDrawPool::POOL_SIMPLE;break;
        case 4:data.objects[0].materials[0].glow=.1f;break;
        case 5:data.objects[0].materials[0].bump=true;break;
        case 6:data.infos[0].mHasGlow=true;break;
        case 7:data.infos[0].mBump=true;break;
        case 8:data.infos[0].mDiffuseAlphaMode=LLMaterial::DIFFUSE_ALPHA_MODE_NONE;break;
        case 9:data.cull.maps[LLRenderPass::PASS_FOREIGN].push_back(&data.infos[0]);break;
        }
        check(!data.build(proof),"unreflective/post/glow/BUMP, foreign physicals and TE/draw disagreements atomically fall back");
    }
    for(unsigned mutation=0;mutation<5;++mutation) {
        Fixture data(20);Proof proof;brighten(data);check(data.build(proof),"mutable fullbright fixture begins certified");
        switch(mutation) {
        case 0:data.infos[0].mFullbright=false;break;
        case 1:data.objects[0].materials[0].fullbright=false;break;
        case 2:data.material.environment++;break;
        case 3:data.objects[0].materials[0].shiny=true;break;
        case 4:data.material.alpha=LLMaterial::DIFFUSE_ALPHA_MODE_NONE;break;
        }
        check(!proof.owner(data.avatar),"TEbrightness/routing/permutation stay current until publication even with an unchanged mocked hash");
    }
    Fixture mixed(2);Proof proof;mixed.objects[2].materials[0].fullbright=true;
    check(!mixed.build(proof),"SIMPLE fullbright does not inherit the distinct LLMaterial permission");
    Fixture mask(1);brighten(mask);mask.objects[0].materials[0].shiny=true;
    check(!mask.build(proof),"reflectivity cannot move fullbright MASK out of the stock post family");
}
}
int main() {
    try {emissiveAdmission();emissiveRefusals();std::cout<<"PASS material legacy emissive attachment proof "<<checks<<" checks\n";return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL material legacy emissive attachment proof: "<<error.what()<<'\n';return 1;}
}
