// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "firedodo_impostor_attachment_viewer_fake.h"
#include "../firedodo_impostor_simple_attachment_viewer_policy.h"

namespace {
unsigned checks=0;
void check(bool condition,const char* message) {
    ++checks;
    if(!condition) throw std::runtime_error(message);
}
struct Fixture {
    LLVOAvatar avatar,other;
    std::array<LLVOVolume,3> objects;
    std::array<LLViewerJointAttachment,3> points;
    Fixture() {
        for(std::size_t at=0;at<objects.size();++at) {
            objects[at].id.value=30-static_cast<unsigned>(at)*10;
            objects[at].avatar=&avatar;
            points[at].mAttachedObjects.push_back({&objects[at]});
        }
    }
    void attach(std::size_t count) {
        avatar.mAttachmentPoints.clear();
        for(std::size_t at=0;at<count;++at) avatar.mAttachmentPoints.emplace(static_cast<int>(at),&points[at]);
    }
};
bool cleared(const FiredodoImpostorSimpleAttachmentRoots& roots) {
    return roots.count==0 && roots.roots==std::array<LLViewerObject*,2>{} &&
        roots.ids==std::array<LLUUID,2>{} && roots.faces==std::array<std::size_t,2>{} &&
        roots.mesh==std::array<FiredodoImpostorSimpleAttachmentMeshStamp,2>{} && roots.meshCount()==0 &&
        roots.alphaMask==std::array<bool,2>{} && roots.faceTextures==std::array<std::array<LLUUID,8>,2>{};
}
void scopedPerFacePrims() {
    for(bool masked:{false,true}) {
        Fixture data; data.attach(1); data.avatar.self=true;
        auto& object=data.objects[0];
        for(unsigned at=0;at<object.materials.size();++at) {
            object.materials[at].image.value=200+at;
            if(masked) {object.mDrawable->faces[at].pool=LLDrawPool::POOL_ALPHA;object.mDrawable->faces[at].maskable=true;}
        }
        FiredodoImpostorSimpleAttachmentRoots roots;const char* diagnostic=nullptr;LLViewerObject* single=nullptr;
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic)&&cleared(roots),
            "default SELF prim admission still rejects different authored face images");
        check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,true)&&!diagnostic&&
            roots.count==1&&roots.meshCount()==0&&roots.hasPerFacePrimTextures()&&roots.alphaMask[0]==masked&&
            roots.faceTextures[0][0].value==200&&roots.faceTextures[0][5].value==205&&roots.faceTextures[0][6].isNull(),
            "explicit SELF permission retains every per-face prim image and a neutral mesh stamp in either ordinary family");
        check(firedodoImpostorSimpleAttachmentPolicy(data.avatar,single,&diagnostic,true)&&single==&object,
            "singular explicit SELF policy receives the same appended permission without altering its root count limit");
        const auto frozen=roots;
        ++object.materials[5].image.value;
        check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,true)&&
            !sameFiredodoImpostorSimpleAttachmentRoots(roots,frozen),
            "a non-first prim TE image edit invalidates the exact previous source stamp");
        object.materials[5].image.value=205;
        data.avatar.self=false;data.avatar.naturalImpostor=true;
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,true)&&cleared(roots)&&
            !firedodoImpostorSimpleAttachmentPolicy(data.avatar,single,&diagnostic,true)&&!single,
            "the new capability never admits an OTHER or naturally classified avatar");
        data.avatar.self=true;
        for(unsigned field=0;field<15;++field) {
            Fixture invalid;invalid.attach(1);invalid.avatar.self=true;auto& root=invalid.objects[0];
            for(unsigned at=0;at<root.materials.size();++at) {
                root.materials[at].image.value=300+at;
                if(masked) {root.mDrawable->faces[at].pool=LLDrawPool::POOL_ALPHA;root.mDrawable->faces[at].maskable=true;}
            }
            auto& face=root.materials[5];
            switch(field) {
            case 0:face.color.mV[3]=.5f;break;case 1:face.fullbright=true;break;case 2:face.glow=.1f;break;
            case 3:face.bump=true;break;case 4:face.shiny=true;break;case 5:face.material.value=5;break;
            case 6:face.parameters.present=true;break;case 7:face.gltf=true;break;case 8:face.overrideGltf=true;break;
            case 9:face.renderGltf=true;break;case 10:root.flexible=true;break;case 11:root.rigged=true;break;
            case 12:root.children.push_back(&invalid.objects[1]);break;case 13:root.hud=true;break;
            default:root.mDrawable->faces[5].pool=LLDrawPool::POOL_FULLBRIGHT;break;
            }
            roots=frozen;
            check(!firedodoImpostorSimpleAttachmentsPolicy(invalid.avatar,roots,&diagnostic,false,false,true)&&cleared(roots)&&diagnostic,
                "explicit per-face prim permission never bypasses material, static root, HUD or homogeneous family exclusions");
        }
        auto same=frozen;same.faceTextures[0].fill(LLUUID{81});
        check(!same.hasPerFacePrimTextures(),"a shared-texture prim does not require the new capability");
        same=frozen;same.mesh[0].asset.value=51;
        check(!same.hasPerFacePrimTextures(),"existing distinct-face mesh support is not relabelled as the new prim capability");
    }
}
void scopedOtherPerFacePrims() {
    for(unsigned faces:{2u,6u,8u}) {
        Fixture data;data.attach(1);data.avatar.naturalImpostor=true;auto& object=data.objects[0];
        object.materials.resize(faces);object.mDrawable->faces.resize(faces);
        for(unsigned at=0;at<faces;++at)object.materials[at].image.value=400+at;
        FiredodoImpostorSimpleAttachmentRoots roots;LLViewerObject* single=nullptr;const char* diagnostic=nullptr;
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic)&&cleared(roots),
            "default natural OTHER still rejects independently textured primitive faces");
        check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,false,true)&&
            roots.count==1&&roots.meshCount()==0&&roots.hasPerFacePrimTextures()&&!roots.alphaMask[0]&&
            roots.faces[0]==faces&&roots.faceTextures[0][faces-1].value==400+faces-1,
            "explicit natural OTHER owns one SIMPLE primitive with all bounded TE images and zero mesh census");
        check(firedodoImpostorSimpleAttachmentPolicy(data.avatar,single,&diagnostic,false,true)&&single==&object,
            "singular policy forwards only the explicit OTHER permission");
        const auto frozen=roots;object.materials[faces-1].image.value=999;
        check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,false,true)&&
            !sameFiredodoImpostorSimpleAttachmentRoots(roots,frozen),"last TE material mutation revokes exact OTHER source ownership");
        object.materials[faces-1].image.value=400+faces-1;
        data.avatar.self=true;
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,false,true)&&cleared(roots),
            "OTHER permission never authorizes SELF");
        data.avatar.self=false;data.avatar.naturalImpostor=false;
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,false,true)&&cleared(roots),
            "explicit OTHER permission never forces natural impostor classification");
        data.avatar.naturalImpostor=true;
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,true,true)&&cleared(roots),
            "simultaneous SELF and OTHER per-face permissions are ambiguous and refuse");
    }
    for(unsigned mutation=0;mutation<18;++mutation) {
        Fixture data;data.attach(1);data.avatar.naturalImpostor=true;auto& object=data.objects[0];
        for(unsigned at=0;at<object.materials.size();++at)object.materials[at].image.value=500+at;
        auto& material=object.materials.back();
        switch(mutation) {
        case 0:material.color.mV[3]=.5f;break;case 1:material.fullbright=true;break;case 2:material.glow=.1f;break;
        case 3:material.bump=true;break;case 4:material.shiny=true;break;case 5:material.material.value=5;break;
        case 6:material.parameters.present=true;break;case 7:material.gltf=true;break;case 8:material.overrideGltf=true;break;
        case 9:material.renderGltf=true;break;case 10:object.flexible=true;break;case 11:object.rigged=true;break;
        case 12:object.children.push_back(&data.objects[1]);break;case 13:object.hud=true;break;
        case 14:object.mDrawable->faces.back().pool=LLDrawPool::POOL_FULLBRIGHT;break;
        case 15:for(auto& face:object.mDrawable->faces){face.pool=LLDrawPool::POOL_ALPHA;face.maskable=true;}break;
        case 16:data.attach(2);break;default:object.materials.back().image={};break;
        }
        FiredodoImpostorSimpleAttachmentRoots roots;const char* diagnostic=nullptr;
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,false,true)&&cleared(roots)&&diagnostic,
            "new OTHER scope preserves static material SIMPLE single-root and complete-TE exclusions");
    }
}
void twoOtherSimplePerFacePrims() {
    for(unsigned firstFaces:{2u,6u,8u})for(unsigned secondFaces:{2u,6u,8u}) {
        Fixture data;data.attach(2);data.avatar.naturalImpostor=true;
        for(unsigned at=0;at<2;++at){auto& object=data.objects[at];const auto faces=at?secondFaces:firstFaces;
            object.materials.resize(faces);object.mDrawable->faces.resize(faces);
            for(unsigned face=0;face<faces;++face)object.materials[face].image.value=600+100*at+face;}
        FiredodoImpostorSimpleAttachmentRoots roots;LLViewerObject* single=nullptr;
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots)&&cleared(roots),"unclaimed two independently textured prim roots remain unsupported");
        check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,nullptr,false,false,false,true)&&
            roots.count==2&&roots.meshCount()==0&&!roots.hasFamily(true)&&roots.faces[0]==secondFaces&&roots.faces[1]==firstFaces&&
            roots.roots[0]==&data.objects[1]&&roots.faceTextures[0][secondFaces-1].value==700+secondFaces-1,
            "explicit SIMPLE aggregate freezes both complete prim roots in canonical identity order");
        check(!firedodoImpostorSimpleAttachmentPolicy(data.avatar,single,nullptr,false,true)&&!single,"direct singular policy still refuses a partial root from two attachments");
        const auto frozen=roots;data.avatar.mAttachmentPoints={{0,&data.points[1]},{1,&data.points[0]}};
        check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,nullptr,false,false,false,true)&&sameFiredodoImpostorSimpleAttachmentRoots(roots,frozen),
            "canonical per-root texture ownership is independent of attachment traversal");
        ++data.objects[1].materials.back().image.value;
        check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,nullptr,false,false,false,true)&&!sameFiredodoImpostorSimpleAttachmentRoots(roots,frozen),
            "second canonical root non-first texture changes invalidate the complete frozen set");
    }
    for(unsigned mutation=0;mutation<12;++mutation){Fixture data;data.attach(2);data.avatar.naturalImpostor=true;
        for(unsigned root=0;root<2;++root)for(unsigned face=0;face<6;++face)data.objects[root].materials[face].image.value=800+100*root+face;
        auto& second=data.objects[1];
        switch(mutation){case 0:data.attach(3);break;case 1:second.id=data.objects[0].id;break;case 2:second.makeMesh(222);break;
        case 3:second.flexible=true;break;case 4:second.hud=true;break;case 5:second.materials[5].fullbright=true;break;
        case 6:for(auto& face:second.mDrawable->faces){face.pool=LLDrawPool::POOL_ALPHA;face.maskable=true;}break;
        case 7:for(auto& material:second.materials)material.image.value=42;break;case 8:second.materials[5].image={};break;
        case 9:data.avatar.self=true;break;case 10:data.avatar.naturalImpostor=false;break;default:second.children.push_back(&data.objects[2]);break;}
        FiredodoImpostorSimpleAttachmentRoots roots;
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,nullptr,false,false,false,true)&&cleared(roots),
            "two-root SIMPLE permission retains exact count identity static material family and natural OTHER exclusions");}
}
void scopedOtherMaskPerFacePrims() {
    for(unsigned faces:{2u,6u,8u}) {
        Fixture data;data.attach(1);data.avatar.naturalImpostor=true;auto& object=data.objects[0];
        object.materials.resize(faces);object.mDrawable->faces.resize(faces);
        for(unsigned at=0;at<faces;++at)object.materials[at].image.value=400+at;
        for(auto& face:object.mDrawable->faces){face.pool=LLDrawPool::POOL_ALPHA;face.maskable=true;}
        FiredodoImpostorSimpleAttachmentRoots roots;LLViewerObject* single=nullptr;const char* diagnostic=nullptr;
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic)&&cleared(roots),
            "default natural OTHER MASK still rejects independently textured primitive faces");
        check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,false,false,true)&&
            roots.count==1&&roots.meshCount()==0&&roots.hasPerFacePrimTextures()&&roots.alphaMask[0]&&
            roots.faces[0]==faces&&roots.faceTextures[0][faces-1].value==400+faces-1,
            "explicit natural OTHER MASK owns one MASK primitive with all bounded TE images and zero mesh census");
        check(firedodoImpostorSimpleAttachmentPolicy(data.avatar,single,&diagnostic,false,false,true)&&single==&object,
            "singular policy forwards only the explicit OTHER MASK permission");
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,false,true)&&cleared(roots),
            "accepted OTHER SIMPLE permission does not authorize the new MASK family");
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,false,true,true)&&cleared(roots),
            "simultaneous OTHER SIMPLE and MASK permissions cannot migrate one family into another");
        check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,false,false,true),
            "fresh independent OTHER MASK capability restores the complete source stamp");
        const auto frozen=roots;object.materials[faces-1].image.value=999;
        check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,false,false,true)&&
            !sameFiredodoImpostorSimpleAttachmentRoots(roots,frozen),"last TE material mutation revokes exact OTHER MASK source ownership");
        object.materials[faces-1].image.value=400+faces-1;
        data.avatar.self=true;
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,false,false,true)&&cleared(roots),
            "OTHER MASK permission never authorizes SELF");
        data.avatar.self=false;data.avatar.naturalImpostor=false;
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,false,false,true)&&cleared(roots),
            "explicit OTHER MASK permission never forces natural impostor classification");
        data.avatar.naturalImpostor=true;
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,true,false,true)&&cleared(roots),
            "simultaneous SELF and OTHER MASK per-face permissions are ambiguous and refuse");
    }
    for(unsigned mutation=0;mutation<18;++mutation) {
        Fixture data;data.attach(1);data.avatar.naturalImpostor=true;auto& object=data.objects[0];
        for(unsigned at=0;at<object.materials.size();++at)object.materials[at].image.value=500+at;
        for(auto& face:object.mDrawable->faces){face.pool=LLDrawPool::POOL_ALPHA;face.maskable=true;}
        auto& material=object.materials.back();
        switch(mutation) {
        case 0:material.color.mV[3]=.5f;break;case 1:material.fullbright=true;break;case 2:material.glow=.1f;break;
        case 3:material.bump=true;break;case 4:material.shiny=true;break;case 5:material.material.value=5;break;
        case 6:material.parameters.present=true;break;case 7:material.gltf=true;break;case 8:material.overrideGltf=true;break;
        case 9:material.renderGltf=true;break;case 10:object.flexible=true;break;case 11:object.rigged=true;break;
        case 12:object.children.push_back(&data.objects[1]);break;case 13:object.hud=true;break;
        case 14:object.mDrawable->faces.back().pool=LLDrawPool::POOL_FULLBRIGHT;break;
        case 15:for(auto& face:object.mDrawable->faces){face.pool=LLDrawPool::POOL_SIMPLE;face.maskable=false;}break;
        case 16:data.attach(2);break;default:object.materials.back().image={};break;
        }
        FiredodoImpostorSimpleAttachmentRoots roots;const char* diagnostic=nullptr;
        check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic,false,false,false,false,true)&&cleared(roots)&&diagnostic,
            "new OTHER MASK scope preserves static material MASK single-root and complete-TE exclusions");
    }
}
void cpu() {
    for(F32 cutoff:{0.f,-0.f,.5f,1.f,std::nextafter(.5f,0.f),std::nextafter(.5f,1.f)})
        check(firedodoImpostorAlphaMaskCutoffMatches(cutoff,cutoff),
            "the real cutoff guard accepts each exact finite endpoint or interior binary32 observation");
    check(!firedodoImpostorAlphaMaskCutoffMatches(.5f,std::nextafter(.5f,1.f))&&
        !firedodoImpostorAlphaMaskCutoffMatches(-0.f,0.f),
        "cutoff evidence never accepts one-ULP substitution or silently changes signed-zero bits");
    for(F32 cutoff:{-.001f,1.001f,std::numeric_limits<F32>::quiet_NaN(),std::numeric_limits<F32>::infinity()})
        check(!firedodoImpostorAlphaMaskCutoffMatches(cutoff,cutoff)&&
            !firedodoImpostorAlphaMaskCutoffMatches(cutoff,.5f)&&!firedodoImpostorAlphaMaskCutoffMatches(.5f,cutoff),
            "nonfinite or out-of-range draw or linked cutoff refuses without clamping or fallback");
    Fixture data; FiredodoImpostorSimpleAttachmentRoots roots; const char* diagnostic="stale";
    LLViewerObject* single=&data.objects[0];
    check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic)&&cleared(roots)&&!diagnostic,
        "zero roots are a complete empty source set");
    check(firedodoImpostorSimpleAttachmentPolicy(data.avatar,single,&diagnostic)&&!single&&!diagnostic,
        "singular zero-attachment admission remains unchanged");
    data.attach(1);
    check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots)&&roots.count==1&&
        roots.roots[0]==&data.objects[0]&&roots.ids[0]==data.objects[0].id&&roots.faces[0]==6&&
        roots.roots[1]==nullptr&&roots.ids[1].isNull()&&roots.faces[1]==0&&roots.meshCount()==0&&
        roots.mesh==std::array<FiredodoImpostorSimpleAttachmentMeshStamp,2>{},
        "one-root stamp preserves exact lifetime UUID and face count with a zero unused slot");
    check(firedodoImpostorSimpleAttachmentPolicy(data.avatar,single)&&single==&data.objects[0],
        "old singular caller retains one-root admission");
    data.attach(2); data.objects[1].materials[0].image.value=99;
    for(auto& face:data.objects[1].materials) face.image.value=99;
    check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots)&&roots.count==2&&
        roots.roots[0]==&data.objects[1]&&roots.roots[1]==&data.objects[0]&&roots.faces[0]==6&&roots.faces[1]==6&&
        roots.faceTextures[0][5].value==99&&roots.faceTextures[1][5].value==81&&
        roots.faceTextures[0][6].isNull()&&roots.faceTextures[1][7].isNull(),
        "two natural roots have canonical UUID order and independent authored images");
    const auto frozen=roots;
    data.avatar.mAttachmentPoints={{0,&data.points[1]},{10,&data.points[0]},{20,nullptr}};
    check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots)&&sameFiredodoImpostorSimpleAttachmentRoots(roots,frozen),
        "traversal and attachment-point order do not invent a new root set");
    check(!firedodoImpostorSimpleAttachmentPolicy(data.avatar,single,&diagnostic)&&!single&&
        std::string(diagnostic)=="impostor-attachment-requires-one-root",
        "legacy singular callers still refuse two roots");
    data.avatar.self=true;
    check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic)&&!diagnostic&&
        sameFiredodoImpostorSimpleAttachmentRoots(roots,frozen),
        "self two-root admission preserves the same canonical lifetimes UUIDs and twelve-face source stamp");
    check(!firedodoImpostorSimpleAttachmentPolicy(data.avatar,single,&diagnostic)&&!single&&diagnostic,
        "explicit plural self support does not broaden the legacy singular policy");
    data.attach(1);
    check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots)&&roots.count==1&&
        firedodoImpostorSimpleAttachmentPolicy(data.avatar,single),"one self root retains both existing source and main admission");
    data.avatar.self=false; data.attach(3);
    roots=frozen;
    check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic)&&cleared(roots)&&
        std::string(diagnostic)=="impostor-attachment-requires-at-most-two-roots",
        "a third root invalidates the whole set rather than truncating source geometry");
    data.avatar.self=true;
    check(!firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,&diagnostic)&&cleared(roots)&&diagnostic,
        "explicit-self admission retains the same two-root limit and never truncates a third root");
    data.avatar.self=false;
    for(unsigned kind=0;kind<2;++kind) for(unsigned which=0;which<2;++which) for(unsigned field=0;field<26;++field) {
        Fixture invalid; invalid.attach(2); auto& object=invalid.objects[which];
        if(kind) object.makeMesh();
        switch(field) {
        case 0: object.dead=true; break;
        case 1: object.id={}; break;
        case 2: object.attachment=false; break;
        case 3: object.avatar=&invalid.other; break;
        case 4: object.hud=true; break;
        case 5: object.pcode=3; break;
        case 6: if(kind) object.loadedVolume.loaded=false; else object.mesh=true; break;
        case 7: object.rigged=true; break;
        case 8: object.flexible=true; break;
        case 9: object.mesh=false; object.sculpted=true; break;
        case 10: object.mGLTFAsset=true; break;
        case 11: object.animated=true; break;
        case 12: object.children.push_back(&invalid.objects[2]); break;
        case 13: object.mDrawable=false; break;
        case 14: object.materials.clear(); break;
        case 15: object.materials.resize(9); break;
        case 16: object.missingTE=true; break;
        case 17: object.materials[0].image={}; break;
        case 18: object.materials[5].image={}; break;
        case 19: object.materials[5].color.mV[3]=.5f; break;
        case 20: object.materials[5].fullbright=true; break;
        case 21: object.materials[5].glow=.5f; break;
        case 22: object.materials[5].bump=true; break;
        case 23: object.materials[5].shiny=true; break;
        case 24: object.materials[5].material.value=1; break;
        default: object.materials[5].parameters.present=true; break;
        }
        roots=frozen; diagnostic=nullptr;
        check(!firedodoImpostorSimpleAttachmentsPolicy(invalid.avatar,roots,&diagnostic)&&cleared(roots)&&diagnostic,
            "either root's unsupported kind material opacity identity or face layout rejects the complete source before ownership");
    }
    for(unsigned kind=0;kind<2;++kind) for(unsigned which=0;which<2;++which) for(unsigned role=0;role<3;++role) {
        Fixture invalid; invalid.attach(2);
        if(kind) invalid.objects[which].makeMesh();
        auto& face=invalid.objects[which].materials[5];
        if(role==0) face.gltf=true; else if(role==1) face.overrideGltf=true; else face.renderGltf=true;
        check(!firedodoImpostorSimpleAttachmentsPolicy(invalid.avatar,roots,&diagnostic)&&cleared(roots)&&diagnostic,
            "PBR material pointers on either prim or mesh never enter the SIMPLE source set");
    }
    for(unsigned duplicate=0;duplicate<3;++duplicate) {
        Fixture invalid; invalid.attach(2);
        if(duplicate==0) invalid.points[1].mAttachedObjects[0].object=&invalid.objects[0];
        else if(duplicate==1) invalid.objects[1].id=invalid.objects[0].id;
        else invalid.points[1].mAttachedObjects[0].object=nullptr;
        check(!firedodoImpostorSimpleAttachmentsPolicy(invalid.avatar,roots,&diagnostic)&&cleared(roots)&&diagnostic,
            "duplicate lifetime duplicate UUID and missing roots cannot certify a partial source");
    }
    for(unsigned field=0;field<7;++field) {
        auto changed=frozen;
        if(field==0) changed.count=1;
        else if(field==1) changed.roots[0]=&data.objects[2];
        else if(field==2) changed.ids[0].value=123;
        else if(field==3) ++changed.faces[0];
        else if(field==4) std::swap(changed.roots[0],changed.roots[1]);
        else if(field==5) changed.count=3;
        else { changed.roots[1]=nullptr; changed.ids[1]={}; changed.faces[1]=0; }
        check(!sameFiredodoImpostorSimpleAttachmentRoots(frozen,changed),
            "root count lifetime UUID faces canonical association or missing second root revokes an immutable set stamp");
    }
    Fixture changed; changed.attach(2);
    check(firedodoImpostorSimpleAttachmentsPolicy(changed.avatar,roots),"repeat lookup has valid current root observations");
    const auto prior=roots;
    changed.objects[0].materials.resize(5);
    changed.objects[0].mDrawable->faces.resize(5);
    check(firedodoImpostorSimpleAttachmentsPolicy(changed.avatar,roots)&&!sameFiredodoImpostorSimpleAttachmentRoots(prior,roots),
        "a still-supported face-count change is visible to the owner stamp and cannot reuse the old source");

    for(unsigned self=0;self<2;++self) {
        Fixture meshes; meshes.attach(2); meshes.avatar.self=self!=0;
        meshes.objects[0].makeMesh(401); meshes.objects[1].makeMesh(402);
        check(meshes.objects[0].isSculpted()&&meshes.objects[1].isSculpted(),
            "the CPU observations preserve stock mesh-implies-sculpt semantics");
        check(firedodoImpostorSimpleAttachmentsPolicy(meshes.avatar,roots,&diagnostic)&&!diagnostic&&
            roots.meshCount()==2&&roots.roots[0]==&meshes.objects[1]&&roots.roots[1]==&meshes.objects[0]&&
            roots.mesh[0].asset==meshes.objects[1].authored.asset&&roots.mesh[1].asset==meshes.objects[0].authored.asset&&
            roots.mesh[0].volume==&meshes.objects[1].loadedVolume&&roots.mesh[1].volume==&meshes.objects[0].loadedVolume,
            "both self and natural-other own two loaded known-unskinned meshes in canonical root order");
    }
    Fixture mixed; mixed.attach(2); mixed.objects[0].makeMesh(501);
    check(firedodoImpostorSimpleAttachmentsPolicy(mixed.avatar,roots)&&roots.meshCount()==1&&
        roots.mesh[0]==FiredodoImpostorSimpleAttachmentMeshStamp{}&&
        roots.mesh[1].asset==mixed.objects[0].authored.asset&&roots.mesh[1].sculptType==LL_SCULPT_TYPE_MESH&&
        roots.mesh[1].requestedLOD==3&&roots.mesh[1].actualDetail==4.f&&
        roots.mesh[1].volume==&mixed.objects[0].loadedVolume,
        "mixed prim-mesh canonical sorting moves every asset LOD and borrowed-volume field with its owner");
    const auto mixedFrozen=roots;
    mixed.avatar.mAttachmentPoints={{0,&mixed.points[1]},{1,&mixed.points[0]}};
    check(firedodoImpostorSimpleAttachmentsPolicy(mixed.avatar,roots)&&
        sameFiredodoImpostorSimpleAttachmentRoots(mixedFrozen,roots),
        "mixed root stamps remain stable across attachment traversal permutations");
    mixed.attach(1);
    check(firedodoImpostorSimpleAttachmentPolicy(mixed.avatar,single)&&single==&mixed.objects[0],
        "legacy singular callers admit the same certified mesh while retaining the one-root limit");

    for(unsigned which=0;which<2;++which) for(unsigned field=0;field<19;++field) {
        Fixture invalid; invalid.attach(2); auto& object=invalid.objects[which]; object.makeMesh();
        switch(field) {
        case 0: object.skinPresent=true; break;
        case 1: object.skinUnavailable=false; break;
        case 2: object.authoredAvailable=false; break;
        case 3: object.authored.asset={}; break;
        case 4: object.authored.type=1; break;
        case 5: object.volume=nullptr; break;
        case 6: object.loadedVolume.loaded=false; break;
        case 7: object.loadedVolume.params.asset.value=302; break;
        case 8: object.loadedVolume.params.type=1; break;
        case 9: object.loadedVolume.params.type=static_cast<U8>(LL_SCULPT_TYPE_MESH|0x80); break;
        case 10: object.requestedLOD=-1; break;
        case 11: object.requestedLOD=4; break;
        case 12: object.loadedVolume.detail=0.f; break;
        case 13: object.loadedVolume.detail=-1.f; break;
        case 14: object.loadedVolume.detail=std::numeric_limits<F32>::quiet_NaN(); break;
        case 15: object.loadedVolume.detail=std::numeric_limits<F32>::infinity(); break;
        case 16: object.loadedVolume.faces=0; break;
        case 17: object.loadedVolume.faces=9; break;
        default: object.loadedVolume.faces=5; break;
        }
        roots=mixedFrozen; diagnostic=nullptr;
        check(!firedodoImpostorSimpleAttachmentsPolicy(invalid.avatar,roots,&diagnostic)&&cleared(roots)&&diagnostic,
            "unknown skin unloaded placeholder mismatched authored mesh LOD and actual face data fail the entire set atomically");
        FiredodoImpostorSimpleAttachmentMeshStamp stamp=mixedFrozen.mesh[1];
        check(!firedodoImpostorSimpleAttachmentMeshPolicy(object,stamp,&diagnostic)&&
            stamp==FiredodoImpostorSimpleAttachmentMeshStamp{}&&diagnostic,
            "mesh observer never leaves a previous asset stamp behind after partial validation failure");
    }
    Fixture castOwner; castOwner.attach(1); LLViewerObject wrongClass;
    wrongClass.avatar=&castOwner.avatar; wrongClass.mesh=true; wrongClass.authoredAvailable=true;
    wrongClass.volume=&castOwner.objects[0].loadedVolume;
    castOwner.points[0].mAttachedObjects[0].object=&wrongClass;
    check(!firedodoImpostorSimpleAttachmentsPolicy(castOwner.avatar,roots,&diagnostic)&&cleared(roots)&&
        std::string(diagnostic)=="impostor-attachment-mesh-volume-kind",
        "a forged volume PCode mesh observation cannot bypass the checked LLVOVolume class");

    for(S32 lod=0;lod<4;++lod) {
        Fixture allowed; allowed.attach(1); auto& object=allowed.objects[0]; object.makeMesh();
        object.requestedLOD=lod; object.loadedVolume.detail=1.f;
        object.authored.type=static_cast<U8>(LL_SCULPT_TYPE_MESH|0x80);
        object.loadedVolume.params.type=object.authored.type;
        check(firedodoImpostorSimpleAttachmentsPolicy(allowed.avatar,roots)&&roots.meshCount()==1&&
            roots.mesh[0].requestedLOD==lod&&roots.mesh[0].actualDetail==1.f&&
            roots.mesh[0].sculptType==object.authored.type,
            "all stock requested LODs retain the actual available detail and full authored sculpt flags independently");
    }
    for(unsigned faceCount:std::array<unsigned,2>{{1,8}}) {
        Fixture allowed; allowed.attach(1); auto& object=allowed.objects[0]; object.makeMesh();
        object.materials.resize(faceCount); object.loadedVolume.faces=static_cast<S32>(faceCount);
        object.mDrawable->faces.resize(faceCount);
        check(firedodoImpostorSimpleAttachmentsPolicy(allowed.avatar,roots)&&roots.faces[0]==faceCount&&roots.meshCount()==1,
            "loaded mesh face bounds one and eight are admitted only with exact material-face agreement");
    }
    for(unsigned field=0;field<6;++field) {
        Fixture mutation; mutation.attach(2); auto& object=mutation.objects[0]; object.makeMesh();
        check(firedodoImpostorSimpleAttachmentsPolicy(mutation.avatar,roots),"initial mesh owner stamp is valid");
        const auto before=roots;
        LLVolume replacement=object.loadedVolume;
        switch(field) {
        case 0: object.mesh=false; object.authoredAvailable=false; break;
        case 1: ++object.authored.asset.value; ++object.loadedVolume.params.asset.value; break;
        case 2: object.authored.type=static_cast<U8>(object.authored.type|0x80);
            object.loadedVolume.params.type=object.authored.type; break;
        case 3: object.requestedLOD=2; break;
        case 4: object.loadedVolume.detail=2.5f; break;
        default: object.volume=&replacement; break;
        }
        check(firedodoImpostorSimpleAttachmentsPolicy(mutation.avatar,roots)&&
            !sameFiredodoImpostorSimpleAttachmentRoots(before,roots),
            "supported kind asset sculpt flags requested LOD actual detail or volume lifetime changes revoke the previous source stamp");
    }
    for(unsigned field=0;field<5;++field) {
        auto mutation=mixedFrozen;
        switch(field) {
        case 0: ++mutation.mesh[1].asset.value; break;
        case 1: ++mutation.mesh[1].sculptType; break;
        case 2: --mutation.mesh[1].requestedLOD; break;
        case 3: mutation.mesh[1].actualDetail=2.5f; break;
        default: mutation.mesh[1].volume=nullptr; break;
        }
        check(!sameFiredodoImpostorSimpleAttachmentRoots(mixedFrozen,mutation),
            "full root equality includes each frozen mesh provenance field rather than only UUID and face count");
    }
    Fixture prim; prim.attach(1); prim.objects[0].requestedLOD=-1;
    prim.objects[0].skinPresent=true; prim.objects[0].loadedVolume.detail=std::numeric_limits<F32>::quiet_NaN();
    check(firedodoImpostorSimpleAttachmentsPolicy(prim.avatar,roots)&&roots.meshCount()==0&&
        roots.mesh[0]==FiredodoImpostorSimpleAttachmentMeshStamp{},
        "ordinary prim admission keeps a neutral mesh stamp and does not acquire mesh loading or LOD requirements");
    FiredodoImpostorSimpleAttachmentMeshStamp output=mixedFrozen.mesh[1];
    check(firedodoImpostorSimpleAttachmentMeshPolicy(prim.objects[0],output,&diagnostic)&&
        output==FiredodoImpostorSimpleAttachmentMeshStamp{}&&!diagnostic,
        "a prim observation actively clears a previous mesh stamp");
    mixed.objects[0].materials[0].fullbright=true; output=mixedFrozen.mesh[1];
    check(!firedodoImpostorSimpleAttachmentRootPolicy(mixed.avatar,&mixed.objects[0],&diagnostic,&output)&&
        output==FiredodoImpostorSimpleAttachmentMeshStamp{}&&diagnostic,
        "material refusal after a valid mesh observation cannot publish a partially certified root stamp");
    for(unsigned count=1;count<=2;++count) for(unsigned mesh=0;mesh<2;++mesh) {
        Fixture masks; masks.attach(count);
        for(unsigned at=0;at<count;++at) {
            if(mesh) masks.objects[at].makeMesh(701+at);
            for(auto& face:masks.objects[at].mDrawable->faces) { face.pool=LLDrawPool::POOL_ALPHA; face.maskable=true; }
        }
        check(firedodoImpostorSimpleAttachmentsPolicy(masks.avatar,roots,&diagnostic)&&!diagnostic&&roots.count==count&&
            roots.alphaMask[0]&&(count==1?!roots.alphaMask[1]:roots.alphaMask[1])&&roots.meshCount()==(mesh?count:0),
            "one or two static prim or mesh roots freeze ordinary diffuse mask family with unchanged strict ownership");
        const auto before=roots;
        masks.avatar.mAttachmentPoints.clear();
        for(unsigned at=0;at<count;++at) masks.avatar.mAttachmentPoints.emplace(10-static_cast<int>(at),&masks.points[at]);
        check(firedodoImpostorSimpleAttachmentsPolicy(masks.avatar,roots)&&sameFiredodoImpostorSimpleAttachmentRoots(before,roots),
            "mask family follows canonical roots across traversal order changes");
        auto forged=roots; forged.alphaMask[0]=false;
        check(!sameFiredodoImpostorSimpleAttachmentRoots(roots,forged),
            "changing a frozen mask root to SIMPLE revokes source reuse even with identical object UUID and mesh metadata");
        for(unsigned at=0;at<count;++at) for(auto& face:masks.objects[at].mDrawable->faces) face.pool=LLDrawPool::POOL_SIMPLE;
        check(firedodoImpostorSimpleAttachmentsPolicy(masks.avatar,roots)&&!roots.alphaMask[0]&&
            !sameFiredodoImpostorSimpleAttachmentRoots(before,roots),
            "a supported family change is visible in the immutable root set stamp");
    }
    for(unsigned variant=0;variant<8;++variant) {
        Fixture masks; masks.attach(2);
        for(auto& object:masks.objects) for(auto& face:object.mDrawable->faces) { face.pool=LLDrawPool::POOL_ALPHA; face.maskable=true; }
        if(variant==0) masks.objects[0].mDrawable->faces[3].pool=LLDrawPool::POOL_SIMPLE;
        else if(variant==1) for(auto& face:masks.objects[0].mDrawable->faces) face.pool=LLDrawPool::POOL_SIMPLE;
        else if(variant==2) masks.objects[1].mDrawable->faces[2].maskable=false;
        else if(variant==3) masks.objects[1].mDrawable->faces[4].pool=LLDrawPool::POOL_FULLBRIGHT;
        else if(variant==4) masks.objects[0].mDrawable->missingFace=1;
        else if(variant==5) masks.objects[0].mDrawable->faces.resize(5);
        else if(variant==6) masks.objects[1].materials[0].parameters.present=true;
        else masks.objects[1].mDrawable->faces[1].pool=LLDrawPool::POOL_ALPHA_MASK;
        roots=frozen;
        check(!firedodoImpostorSimpleAttachmentsPolicy(masks.avatar,roots,&diagnostic)&&cleared(roots)&&diagnostic,
            "mixed face or root families, foreign pools, absent drawable faces and LLMaterial dependencies reject the entire mask set");
    }
    for(unsigned maskedRoot=0;maskedRoot<2;++maskedRoot) {
        Fixture mixedFamilies; mixedFamilies.attach(2); mixedFamilies.avatar.naturalImpostor=true;
        for(unsigned root=0;root<2;++root) mixedFamilies.objects[root].makeMesh(801+root);
        for(auto& face:mixedFamilies.objects[maskedRoot].mDrawable->faces) { face.pool=LLDrawPool::POOL_ALPHA; face.maskable=true; }
        check(!firedodoImpostorSimpleAttachmentsPolicy(mixedFamilies.avatar,roots,&diagnostic)&&cleared(roots),
            "mixed SIMPLE and mask roots remain rejected by every default homogeneous policy call");
        check(firedodoImpostorSimpleAttachmentsPolicy(mixedFamilies.avatar,roots,&diagnostic,true)&&!diagnostic&&
            roots.count==2&&roots.meshCount()==2&&roots.mixedFamilies()&&roots.hasFamily(false)&&roots.hasFamily(true)&&
            roots.alphaMask[0]==(maskedRoot==1)&&roots.alphaMask[1]==(maskedRoot==0),
            "explicit natural OTHER-only mixed opt-in preserves each canonical root family in either UUID orientation");
        const auto mixedSource=roots;
        mixedFamilies.avatar.mAttachmentPoints={{0,&mixedFamilies.points[1]},{1,&mixedFamilies.points[0]}};
        check(firedodoImpostorSimpleAttachmentsPolicy(mixedFamilies.avatar,roots,nullptr,true)&&
            sameFiredodoImpostorSimpleAttachmentRoots(mixedSource,roots),
            "mixed root identity and family remain frozen when attachment traversal order changes");
        mixedFamilies.avatar.self=true;
        check(!firedodoImpostorSimpleAttachmentsPolicy(mixedFamilies.avatar,roots,&diagnostic,true)&&cleared(roots),
            "the OTHER opt-in never admits mixed attachments on the self avatar");
        check(!firedodoImpostorSimpleAttachmentsPolicy(mixedFamilies.avatar,roots,&diagnostic)&&cleared(roots),
            "self mixed attachments remain rejected through every default homogeneous policy call");
        check(firedodoImpostorSimpleAttachmentsPolicy(mixedFamilies.avatar,roots,&diagnostic,false,true)&&
            sameFiredodoImpostorSimpleAttachmentRoots(mixedSource,roots),
            "distinct explicit SELF opt-in preserves the same two mesh roots without natural-other classification");
        check(!firedodoImpostorSimpleAttachmentsPolicy(mixedFamilies.avatar,roots,&diagnostic,true,true)&&cleared(roots),
            "combining both explicit mixed roles cannot authorize ambiguous self or other ownership");
        mixedFamilies.avatar.self=false; mixedFamilies.avatar.naturalImpostor=false;
        check(!firedodoImpostorSimpleAttachmentsPolicy(mixedFamilies.avatar,roots,&diagnostic,false,true)&&cleared(roots),
            "explicit SELF opt-in never admits another avatar, regardless of its current classification");
        check(!firedodoImpostorSimpleAttachmentsPolicy(mixedFamilies.avatar,roots,&diagnostic,true)&&cleared(roots),
            "the mixed policy cannot force an ordinary other avatar into natural impostor classification");
        mixedFamilies.avatar.naturalImpostor=true;
        mixedFamilies.objects[0].mesh=false;
        check(!firedodoImpostorSimpleAttachmentsPolicy(mixedFamilies.avatar,roots,&diagnostic,true)&&cleared(roots),
            "mixed opt-in remains restricted to two mesh roots rather than prim-mesh or two-prim sets");
    }
    Fixture refused; refused.attach(1); refused.objects[0].materials[0].fullbright=true;
    bool maskOutput=true;
    check(!firedodoImpostorSimpleAttachmentRootPolicy(refused.avatar,&refused.objects[0],&diagnostic,nullptr,&maskOutput)&&!maskOutput,
        "failed root admission clears a stale mask-family output without publishing partial observations");
    for(bool masked:{false,true}) {
        Fixture textured; textured.attach(2);
        for(unsigned root=0;root<2;++root) {
            textured.objects[root].makeMesh(901+root);
            for(unsigned face=0;face<6;++face) {
                textured.objects[root].materials[face].image.value=100+10*root+face;
                if(masked) {
                    textured.objects[root].mDrawable->faces[face].pool=LLDrawPool::POOL_ALPHA;
                    textured.objects[root].mDrawable->faces[face].maskable=true;
                }
            }
        }
        check(firedodoImpostorSimpleAttachmentsPolicy(textured.avatar,roots)&&roots.count==2&&roots.meshCount()==2&&
            roots.faceTextures[0][0].value==110&&roots.faceTextures[0][5].value==115&&
            roots.faceTextures[1][0].value==100&&roots.faceTextures[1][5].value==105&&
            roots.faceTextures[0][6].isNull()&&roots.faceTextures[1][7].isNull(),
            "mesh admission freezes every distinct authored face image in canonical root order with neutral unused slots");
        const auto source=roots;
        textured.avatar.mAttachmentPoints={{0,&textured.points[1]},{1,&textured.points[0]}};
        check(firedodoImpostorSimpleAttachmentsPolicy(textured.avatar,roots)&&
            sameFiredodoImpostorSimpleAttachmentRoots(source,roots),
            "attachment traversal never reorders per-face UUID ownership within a canonical root");
        textured.objects[0].materials[5].image.value=999;
        check(firedodoImpostorSimpleAttachmentsPolicy(textured.avatar,roots)&&
            !sameFiredodoImpostorSimpleAttachmentRoots(source,roots),
            "editing a non-first mesh face image revokes a frozen source even when lifetimes geometry and family stay identical");
        auto forged=source; std::swap(forged.faceTextures[0],forged.faceTextures[1]);
        check(!sameFiredodoImpostorSimpleAttachmentRoots(source,forged),
            "face images cannot be reassociated with another root while retaining its source identity");
        forged=source; std::swap(forged.faceTextures[1][0],forged.faceTextures[1][5]);
        check(!sameFiredodoImpostorSimpleAttachmentRoots(source,forged),
            "face image order is the exact TE order rather than an unordered image census");
        forged=source; forged.faceTextures[1][7].value=999;
        check(!sameFiredodoImpostorSimpleAttachmentRoots(source,forged),
            "unused texture slots remain part of the exact immutable stamp");
        textured.objects[0].mesh=false; textured.objects[0].sculpted=false;
        check(!firedodoImpostorSimpleAttachmentsPolicy(textured.avatar,roots,&diagnostic)&&cleared(roots),
            "distinct per-face images on a prim retain the existing rejection in both ordinary families");
    }
    std::array<LLUUID,8> textures; for(auto& id:textures) id.value=999;
    check(!firedodoImpostorSimpleAttachmentRootPolicy(refused.avatar,&refused.objects[0],&diagnostic,
        nullptr,nullptr,&textures)&&textures==std::array<LLUUID,8>{},
        "a late material rejection clears stale per-face texture output rather than publishing a partial face stamp");
    scopedPerFacePrims();
    scopedOtherPerFacePrims();
    scopedOtherMaskPerFacePrims();
    twoOtherSimplePerFacePrims();
}
}
int main() {
    try { cpu(); std::cout<<"PASS impostor simple attachment viewer policy CPU "<<checks<<" checks\n"; return 0; }
    catch(const std::exception& error) { std::cerr<<"FAIL "<<error.what()<<" after "<<checks<<" checks\n"; return 1; }
}
