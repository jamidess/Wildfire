// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "firedodo_impostor_attachment_viewer_fake.h"
#include "../firedodo_impostor_simple_attachment_proof.h"

// These fixtures supply borrowed viewer observations to the production proof.
// They do not replace its range, ownership, material, or family decisions.
namespace {
using firedodo_impostor_viewer_detail::SimpleAttachmentProof;
using firedodo_impostor_viewer_detail::SimpleAttachmentSetProof;
unsigned checks=0;
void check(bool condition,const char* message) {
    ++checks;
    if(!condition) throw std::runtime_error(message);
}
struct RootFixture {
    LLVOVolume object;
    LLViewerJointAttachment point;
    LLVertexBuffer buffer;
    LLMatrix4 model;
    std::array<LLViewerTexture,8> textures;
    std::array<LLDrawInfo,8> infos;
    LLSpatialBridge bridge;
    LLSpatialPartition partition;
    LLSpatialGroup group;
    void configure(LLVOAvatar& avatar,unsigned id,unsigned faces,bool masked,bool distinct=true) {
        object.id.value=id; object.avatar=&avatar; object.makeMesh(1000+id);
        object.materials.resize(faces); object.loadedVolume.faces=static_cast<S32>(faces);
        object.mDrawable->faces.resize(faces);
        object.mDrawable->bridge=&bridge; object.mDrawable->group=&group;
        bridge.mDrawable=object.mDrawable.get(); partition.bridge=&bridge; group.partition=&partition;
        group.data.push_back({object.mDrawable.get()});
        const auto pass=masked?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE;
        for(unsigned at=0;at<faces;++at) {
            textures[at].id.value=distinct?2000+100*id+at:81;
            auto* texture=distinct?&textures[at]:&textures[0];
            object.materials[at].image=texture->id;
            auto& face=object.mDrawable->faces[at];
            face.owner=&object; face.buffer=&buffer; face.texture=texture;
            face.teOffset=static_cast<S32>(at); face.first=at*3; face.offset=static_cast<S32>(at*3);
            if(masked) { face.pool=LLDrawPool::POOL_ALPHA; face.maskable=true; }
            auto& info=infos[at]; info.mVertexBuffer={&buffer}; info.mTexture={texture};
            info.mTextureList.push_back({texture}); info.mModelMatrix=&model;
            info.mStart=at*3; info.mEnd=at*3+2; info.mOffset=at*3;
            info.mAlphaMaskCutoff=at?.75f:0.f;
            group.mDrawMap[pass].push_back({&info});
        }
        point.mAttachedObjects.push_back({&object});
    }
};
struct Fixture {
    LLVOAvatar avatar;
    std::array<RootFixture,2> roots;
    Fixture(unsigned count=1,unsigned firstFaces=2,unsigned secondFaces=2,bool masked=false,bool distinct=true) {
        for(unsigned at=0;at<count;++at) {
            roots[at].configure(avatar,30-at*10,at?secondFaces:firstFaces,masked,distinct);
            avatar.mAttachmentPoints.emplace(static_cast<int>(at),&roots[at].point);
        }
    }
};
struct IndexedFixture : Fixture {
    static constexpr U32 firstVertex=5,firstIndex=4;
    explicit IndexedFixture(bool masked=false):Fixture(1,3,2,masked) {
        avatar.self=true;
        auto& root=roots[0]; auto& info=root.infos[0]; auto& buffer=root.buffer;
        root.object.materials[2].image=root.object.materials[0].image;
        info.mTextureList.push_back({&root.textures[1]});
        info.mStart=firstVertex; info.mEnd=firstVertex+8; info.mOffset=firstIndex; info.mCount=9;
        info.mAlphaMaskCutoff=.5f;
        const auto pass=masked?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE;
        root.group.mDrawMap[pass].resize(1);
        buffer.vertexCount=firstVertex+9; buffer.indexCount=firstIndex+9;
        buffer.vertexOffset=32; buffer.selectorOffset=buffer.vertexOffset+12;
        buffer.vertexData.assign(buffer.vertexOffset+buffer.vertexCount*16,0);
        buffer.indexData.assign(buffer.indexCount*sizeof(U16),0);
        for(U32 at=0;at<3;++at) {
            auto& face=root.object.mDrawable->faces[at];
            face.first=firstVertex+3*at; face.offset=static_cast<S32>(firstIndex+3*at); face.selector=at==1?1u:0u;
            face.texture=&root.textures[face.selector];
            for(U32 corner=0;corner<3;++corner) {
                const auto vertex=face.first+corner;
                selector(vertex,face.selector); index(firstIndex+3*at+corner,static_cast<U16>(vertex));
            }
        }
    }
    void selector(U32 vertex,U32 value) {
        auto& buffer=roots[0].buffer;
        std::memcpy(buffer.vertexData.data()+buffer.vertexOffset+std::size_t(vertex)*16+12,&value,sizeof(value));
    }
    void index(U32 at,U16 value) {
        std::memcpy(roots[0].buffer.indexData.data()+std::size_t(at)*sizeof(U16),&value,sizeof(value));
    }
};
void indexedCpu() {
    for(bool masked:{false,true}) {
        IndexedFixture data(masked); SimpleAttachmentProof proof; SimpleAttachmentSetProof aggregate;
        check(!proof.build(data.avatar)&&!aggregate.build(data.avatar),
            "every default proof caller still refuses a real multi-texture physical batch");
        check(proof.build(data.avatar,true)&&proof.owner(data.avatar)&&proof.draws.size()==1&&proof.draws[0].indexed&&
            proof.draws[0].palette[0]==&data.roots[0].textures[0]&&proof.draws[0].palette[1]==&data.roots[0].textures[1]&&
            proof.draws[0].paletteIds[0]==data.roots[0].textures[0].id&&
            proof.draws[0].paletteIds[1]==data.roots[0].textures[1].id&&proof.draws[0].faces.size()==3&&
            proof.draws[0].faces[0].selector==0&&proof.draws[0].faces[1].selector==1&&proof.draws[0].faces[2].selector==0&&
            proof.indexedOwnership(proof.draws[0])&&proof.matches(proof.draws[0]),
            "explicit SELF proof freezes one actual A/B/A batch, two palette objects/UUIDs and every original face selector");
        check(aggregate.build(data.avatar,false,false,true)&&aggregate.owner(data.avatar)&&aggregate.draws.size()==1&&
            aggregate.matches(aggregate.draws[0])&&aggregate.familyDrawCount(masked)==1&&
            aggregate.rootForDraw(&data.roots[0].infos[0])==&data.roots[0].object,
            "explicit aggregate proof retains one physical draw and complete single-root ownership in either ordinary family");
        data.selector(IndexedFixture::firstVertex+4,0);
        check(!proof.indexedOwnership(proof.draws[0])&&!proof.matches(proof.draws[0])&&!aggregate.matches(aggregate.draws[0]),
            "mutating a non-first referenced corner selector revokes both frozen proofs immediately");
        data.selector(IndexedFixture::firstVertex+4,1);
        check(proof.matches(proof.draws[0]),"restoring exact integer selector bytes restores the complete synchronous proof");
        data.index(IndexedFixture::firstIndex+4,static_cast<U16>(IndexedFixture::firstVertex));
        check(!proof.matches(proof.draws[0]),"cross-face index substitution fails even when the element remains inside the same VBO draw range");
        data.index(IndexedFixture::firstIndex+4,static_cast<U16>(IndexedFixture::firstVertex+4));
        auto* texture=data.roots[0].infos[0].mTextureList[1].pointer;
        LLViewerTexture replacement=*texture;
        data.roots[0].infos[0].mTextureList[1]={&replacement};
        check(!proof.matches(proof.draws[0]),"a same-UUID replacement in a frozen palette slot cannot alias its actual borrowed sampled object");
        data.roots[0].infos[0].mTextureList[1]={texture};
        data.avatar.self=false;
        check(!proof.matches(proof.draws[0])&&!proof.owner(data.avatar)&&!aggregate.owner(data.avatar),
            "indexed permission never survives a role change to an ordinary other avatar");
        for(unsigned mutation=0;mutation<28;++mutation) {
            IndexedFixture changed(masked); auto& root=changed.roots[0]; auto& buffer=root.buffer;
            auto& info=root.infos[0]; auto& face=root.object.mDrawable->faces[1];
            switch(mutation) {
            case 0: changed.avatar.self=false; break;
            case 1: root.object.mesh=false; break;
            case 2: info.mTextureList.push_back({&root.textures[2]}); break;
            case 3: info.mTextureList[1]={nullptr}; break;
            case 4: info.mTextureList[1]={&root.textures[0]}; break;
            case 5: root.textures[1].id=root.textures[0].id; break;
            case 6: root.textures[1].id={}; break;
            case 7: face.selector=2; break;
            case 8: changed.selector(IndexedFixture::firstVertex+5,0); break;
            case 9: changed.selector(IndexedFixture::firstVertex+5,255); break;
            case 10: changed.index(IndexedFixture::firstIndex+3,static_cast<U16>(IndexedFixture::firstVertex)); break;
            case 11: face.indices=2; break;
            case 12: face.offset=static_cast<S32>(IndexedFixture::firstIndex+2); break;
            case 13: face.teOffset=0; break;
            case 14: buffer.mappedVertices=false; break;
            case 15: buffer.mappedElements=false; break;
            case 16: buffer.vertexData.pop_back(); break;
            case 17: buffer.indexData.pop_back(); break;
            case 18: buffer.selectorStream=false; break;
            case 19: buffer.vertexStream=false; break;
            case 20: ++buffer.selectorOffset; break;
            case 21: --buffer.vertexCount; break;
            case 22: --buffer.indexCount; break;
            case 23: root.object.materials[1].image=root.object.materials[0].image; break;
            case 24: root.group.mDrawMap[masked?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE].push_back({&root.infos[1]}); break;
            case 25:
                face.selector=0; face.texture=&root.textures[0]; root.object.materials[1].image=root.object.materials[0].image;
                for(U32 vertex=IndexedFixture::firstVertex+3;vertex<IndexedFixture::firstVertex+6;++vertex) changed.selector(vertex,0);
                break;
            case 26: root.object.mDrawable->faces[2].pool=LLDrawPool::POOL_FULLBRIGHT; break;
            default: root.object.rigged=true; break;
            }
            SimpleAttachmentProof refused; SimpleAttachmentSetProof refusedSet;
            check(!refused.build(changed.avatar,true)&&!refusedSet.build(changed.avatar,false,false,true),
                "indexed opt-in refuses role/kind/palette/slot/TE/range/stream/corner/family changes without falling back to legacy");
        }
        IndexedFixture twoRoots(masked);
        twoRoots.roots[1].configure(twoRoots.avatar,20,1,masked);
        twoRoots.avatar.mAttachmentPoints.emplace(1,&twoRoots.roots[1].point);
        check(!aggregate.build(twoRoots.avatar,false,false,true)&&!proof.buildRoot(twoRoots.avatar,&twoRoots.roots[0].object,true),
            "indexed opt-in never admits a second attached root even through direct root proof construction");
        Fixture legacy(1,2,2,masked); legacy.avatar.self=true;
        check(proof.build(legacy.avatar,true)&&aggregate.build(legacy.avatar,false,false,true)&&
            aggregate.draws.size()==2&&!aggregate.draws[0].indexed&&!aggregate.draws[1].indexed,
            "permission for an indexed source preserves the existing explicit SELF legacy multi-draw route");
        IndexedFixture reversed(masked); auto& root=reversed.roots[0]; auto& info=root.infos[0];
        std::swap(info.mTextureList[0],info.mTextureList[1]);
        for(auto& face:root.object.mDrawable->faces) {
            face.selector=1-face.selector;
            for(U32 vertex=face.first;vertex<face.first+face.vertices;++vertex) reversed.selector(vertex,face.selector);
        }
        std::swap(root.object.mDrawable->faces[0],root.object.mDrawable->faces[2]);
        check(proof.build(reversed.avatar,true)&&proof.draws[0].palette[0]==&root.textures[1]&&
            proof.draws[0].faces[0].selector==1&&proof.matches(proof.draws[0]),
            "palette slot order and TE/face enumeration may differ from first physical selector without changing A/B/A triangle order");
    }
}
void otherIndexedCpu() {
    for(bool masked:{false,true}) {
        IndexedFixture data(masked); data.avatar.self=false; data.avatar.naturalImpostor=true;
        SimpleAttachmentProof proof; SimpleAttachmentSetProof aggregate;
        check(!proof.build(data.avatar)&&!aggregate.build(data.avatar)&&
            !proof.build(data.avatar,true)&&!aggregate.build(data.avatar,false,false,true),
            "natural OTHER indexed geometry remains closed through every default and SELF-only proof caller");
        check(proof.build(data.avatar,false,true)&&proof.owner(data.avatar)&&proof.draws.size()==1&&
            proof.draws[0].indexed&&proof.indexedOwnership(proof.draws[0])&&proof.matches(proof.draws[0]),
            "separate OTHER opt-in admits one naturally classified mesh batch with both original selector slots");
        check(aggregate.build(data.avatar,false,false,false,true)&&aggregate.owner(data.avatar)&&
            aggregate.draws.size()==1&&aggregate.matches(aggregate.draws[0])&&
            aggregate.familyDrawCount(masked)==1&&aggregate.roots.count==1&&aggregate.roots.meshCount()==1,
            "OTHER aggregate proof preserves physical1 and complete root/family/face ownership in SIMPLE and MASK");
        data.avatar.naturalImpostor=false;
        check(!proof.owner(data.avatar)&&!proof.matches(proof.draws[0])&&
            !aggregate.owner(data.avatar)&&!aggregate.matches(aggregate.draws[0]),
            "losing natural impostor classification revokes each existing source/main ownership and physical draw proof");
        SimpleAttachmentProof unavailable; SimpleAttachmentSetProof unavailableSet;
        check(!unavailable.build(data.avatar,false,true)&&!unavailableSet.build(data.avatar,false,false,false,true),
            "explicit OTHER permission cannot force a real-geometry avatar into impostor classification");
        data.avatar.naturalImpostor=true;
        check(proof.owner(data.avatar)&&proof.matches(proof.draws[0])&&aggregate.owner(data.avatar),
            "restored classification can reuse only the otherwise unchanged synchronous physical proof");
        data.avatar.self=true;
        check(!proof.owner(data.avatar)&&!proof.matches(proof.draws[0])&&
            !aggregate.owner(data.avatar)&&!aggregate.matches(aggregate.draws[0])&&
            !unavailable.build(data.avatar,false,true)&&!unavailableSet.build(data.avatar,false,false,false,true),
            "OTHER authorization never admits SELF even if the natural-impostor bit remains set");
        data.avatar.self=false;
        data.selector(IndexedFixture::firstVertex+7,1);
        check(!proof.matches(proof.draws[0])&&!aggregate.matches(aggregate.draws[0]),
            "OTHER matches reobserves non-first referenced selector words rather than trusting admission-time metadata");
        data.selector(IndexedFixture::firstVertex+7,0);
        data.roots[0].object.materials[2].image.value=888;
        check(!proof.owner(data.avatar)&&!proof.matches(proof.draws[0])&&
            !aggregate.owner(data.avatar)&&!aggregate.matches(aggregate.draws[0]),
            "a non-first OTHER TE image edit invalidates root UUID ownership and exact face/palette correspondence");
        data.roots[0].object.materials[2].image=data.roots[0].textures[0].id;
        const auto pass=masked?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE;
        data.roots[0].group.mDrawMap[pass].push_back({&data.roots[0].infos[1]});
        check(!proof.owner(data.avatar)&&!proof.matches(proof.draws[0])&&
            !aggregate.owner(data.avatar)&&!aggregate.matches(aggregate.draws[0]),
            "a second current physical map entry cannot retain the OTHER one-batch source/main authorization");
        data.roots[0].group.mDrawMap[pass].pop_back();
        auto retagged=aggregate; retagged.indexedAllowed=true; retagged.otherIndexedAllowed=false;
        check(!retagged.owner(data.avatar)&&!retagged.matches(retagged.draws[0]),
            "an aggregate cannot relabel its frozen OTHER subproof as SELF authorization");
        retagged=aggregate; retagged.indexedAllowed=true;
        check(!retagged.owner(data.avatar)&&!retagged.matches(retagged.draws[0]),
            "ambiguous SELF and OTHER flags revoke an existing aggregate proof");
        for(bool self:{false,true}) {
            IndexedFixture ambiguous(masked); ambiguous.avatar.self=self; ambiguous.avatar.naturalImpostor=true;
            check(!unavailable.build(ambiguous.avatar,true,true)&&
                !unavailable.buildRoot(ambiguous.avatar,&ambiguous.roots[0].object,true,true)&&
                !unavailableSet.build(ambiguous.avatar,false,false,true,true),
                "both indexed role flags reject every direct, root and aggregate build instead of selecting a fallback role");
        }
        IndexedFixture twoRoots(masked); twoRoots.avatar.self=false; twoRoots.avatar.naturalImpostor=true;
        twoRoots.roots[1].configure(twoRoots.avatar,20,1,masked);
        twoRoots.avatar.mAttachmentPoints.emplace(1,&twoRoots.roots[1].point);
        check(!unavailable.buildRoot(twoRoots.avatar,&twoRoots.roots[0].object,false,true)&&
            !unavailableSet.build(twoRoots.avatar,false,false,false,true),
            "OTHER indexed authorization remains limited to one complete mesh root rather than a partial selected root");
        Fixture legacy(1,2,2,masked); legacy.avatar.naturalImpostor=true;
        check(unavailable.build(legacy.avatar,false,true)&&unavailableSet.build(legacy.avatar,false,false,false,true)&&
            unavailableSet.draws.size()==2&&!unavailableSet.draws[0].indexed&&!unavailableSet.draws[1].indexed,
            "the new optional flag leaves previously supported legacy physical draws and their default semantics intact");
        check(!unavailable.build(legacy.avatar,true,true)&&!unavailableSet.build(legacy.avatar,false,false,true,true),
            "ambiguous indexed role flags are rejected even when the current geometry would use the legacy branch");
    }
}
void scopedPerFacePrims() {
    for(bool masked:{false,true}) {
        Fixture data(1,2,2,masked);data.avatar.self=true;auto& root=data.roots[0];root.object.mesh=false;
        SimpleAttachmentProof proof;SimpleAttachmentSetProof aggregate;
        check(!proof.build(data.avatar)&&!aggregate.build(data.avatar),
            "default physical proofs still reject distinct per-face prim images even for SELF");
        check(proof.build(data.avatar,false,false,true)&&proof.owner(data.avatar)&&proof.draws.size()==2&&
            aggregate.build(data.avatar,false,false,false,false,true)&&aggregate.owner(data.avatar)&&
            aggregate.roots.meshCount()==0&&aggregate.roots.hasPerFacePrimTextures()&&aggregate.draws.size()==2,
            "scoped SELF physical proof admits both ordinary families through two complete non-indexed prim draws");
        for(const auto& draw:proof.draws)check(!draw.indexed&&proof.matches(draw)&&draw.faces.size()==1&&draw.faces[0].selector==0,
            "new prim allowance preserves exact physical face ownership and never invents a selector palette");
        root.object.materials[1].image.value=999;
        check(!proof.owner(data.avatar)&&!proof.matches(proof.draws[1])&&!aggregate.owner(data.avatar),
            "non-first prim TE mutation revokes both current root and physical image ownership");
        root.object.materials[1].image=root.textures[1].id;
        data.avatar.self=false;data.avatar.naturalImpostor=true;
        check(!proof.owner(data.avatar)&&!proof.matches(proof.draws[1])&&!aggregate.owner(data.avatar)&&
            !aggregate.matches(aggregate.draws[1]),"scoped prim permission cannot outlive the current SELF role");
        data.avatar.self=true;root.object.dead=true;
        check(!proof.owner(data.avatar)&&!aggregate.owner(data.avatar),"a dead prim never retains a scoped borrowed owner");
        root.object.dead=false;LLDrawable replacement;
        root.object.mDrawable.value=replacement;
        check(!proof.owner(data.avatar)&&!aggregate.owner(data.avatar),"replacing the borrowed drawable lifetime revokes the entire source proof");
        for(unsigned mutation=0;mutation<14;++mutation) {
            Fixture changed(1,2,2,masked);changed.avatar.self=true;auto& owned=changed.roots[0];owned.object.mesh=false;
            SimpleAttachmentProof current;
            check(current.build(changed.avatar,false,false,true),"scoped physical negative control begins from a complete prim proof");
            auto& face=owned.object.mDrawable->faces[1];auto& info=owned.infos[1];LLViewerTexture foreign=owned.textures[1];
            switch(mutation) {
            case 0:info.mTexture={&foreign};break;case 1:info.mTextureList.push_back({&owned.textures[0]});break;
            case 2:face.selector=1;break;case 3:face.teOffset=0;break;case 4:face.owner=nullptr;break;
            case 5:face.offset=2;break;case 6:face.indices=6;break;case 7:info.mMaterial.present=true;break;
            case 8:info.mGLTFMaterial.present=true;break;case 9:info.mFullbright=true;break;case 10:info.mHasGlow=true;break;
            case 11:info.mBump=true;break;case 12:info.mShiny=true;break;default:info.mCount=6;break;
            }
            check(!current.matches(current.draws[1]),"scoped prim permission preserves every texture, range, selector and material physical exclusion");
        }
        Fixture missing(1,2,2,masked);missing.avatar.self=true;missing.roots[0].object.mesh=false;
        const auto pass=masked?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE;
        missing.roots[0].group.mDrawMap[pass].pop_back();
        check(!proof.build(missing.avatar,false,false,true),"per-face prim source cannot omit a whole physical face");
        IndexedFixture indexed(masked);indexed.roots[0].object.mesh=false;
        check(!proof.build(indexed.avatar,true,false,true)&&
            !aggregate.build(indexed.avatar,false,false,true,false,true),
            "simultaneous explicit indexed permission never admits a merged indexed prim palette");
        Fixture other(1,2,2,masked);other.roots[0].object.mesh=false;other.avatar.naturalImpostor=true;
        check(!proof.build(other.avatar,false,false,true)&&!aggregate.build(other.avatar,false,false,false,false,true),
            "appended per-face prim permission remains SELF-only through direct and aggregate callers");
    }
}
void scopedOtherPerFacePrims() {
    for(unsigned faces:{2u,6u,8u}) {
        Fixture data(1,faces,2,false);data.avatar.naturalImpostor=true;auto& root=data.roots[0];root.object.mesh=false;
        SimpleAttachmentProof proof;SimpleAttachmentSetProof aggregate;
        check(!proof.build(data.avatar)&&!aggregate.build(data.avatar),"unscoped natural OTHER prim retains default per-face rejection");
        check(proof.build(data.avatar,false,false,false,true)&&proof.owner(data.avatar)&&proof.explicitOtherPerFacePrims&&
            aggregate.build(data.avatar,false,false,false,false,false,true)&&aggregate.owner(data.avatar)&&aggregate.explicitOtherPerFacePrims&&
            aggregate.roots.count==1&&aggregate.roots.meshCount()==0&&aggregate.draws.size()==faces,
            "fresh OTHER permission owns a single SIMPLE prim through complete ordinary physical draws");
        for(const auto& draw:aggregate.draws)check(!draw.indexed&&aggregate.matches(draw)&&draw.faces.size()==1&&
            draw.faces[0].textureId==draw.texture->getID()&&draw.faces[0].selector==0,
            "each actual OTHER physical face keeps its original TE image and nonindexed selector ownership");
        const auto at=faces-1;root.object.materials[at].image.value=999;
        check(!proof.owner(data.avatar)&&!proof.matches(proof.draws[at])&&!aggregate.owner(data.avatar),
            "non-first TE edits revoke direct aggregate and physical OTHER proof");
        root.object.materials[at].image=root.textures[at].id;
        auto altered=aggregate;altered.explicitOtherPerFacePrims=false;
        check(!altered.owner(data.avatar)&&!altered.matches(altered.draws[at]),"stored role permission cannot be erased to bypass fresh OTHER ownership");
        data.avatar.naturalImpostor=false;
        check(!proof.owner(data.avatar)&&!proof.matches(proof.draws[at])&&!aggregate.owner(data.avatar)&&!aggregate.matches(aggregate.draws[at]),
            "natural impostor classification remains necessary at every later ownership use");
        data.avatar.naturalImpostor=true;data.avatar.self=true;
        check(!proof.owner(data.avatar)&&!aggregate.owner(data.avatar),"OTHER physical source proof cannot migrate to SELF");
    }
    for(unsigned mutation=0;mutation<14;++mutation) {
        Fixture data(1,2,2,false);data.avatar.naturalImpostor=true;auto& root=data.roots[0];root.object.mesh=false;
        SimpleAttachmentProof proof;check(proof.build(data.avatar,false,false,false,true),"complete actual OTHER proof precedes each physical mutation");
        auto& face=root.object.mDrawable->faces[1];auto& info=root.infos[1];LLViewerTexture replacement=root.textures[1];
        switch(mutation) {
        case 0:info.mTexture={&replacement};break;case 1:info.mTextureList.push_back({&root.textures[0]});break;
        case 2:face.selector=1;break;case 3:face.teOffset=0;break;case 4:face.owner=nullptr;break;
        case 5:face.offset=2;break;case 6:face.indices=6;break;case 7:info.mMaterial.present=true;break;
        case 8:info.mGLTFMaterial.present=true;break;case 9:info.mFullbright=true;break;case 10:info.mHasGlow=true;break;
        case 11:info.mBump=true;break;case 12:info.mShiny=true;break;default:info.mCount=6;break;
        }
        check(!proof.matches(proof.draws[1]),"OTHER permission preserves borrowed texture range selector and material physical exclusions");
    }
    Fixture masked(1,2,2,true);masked.avatar.naturalImpostor=true;masked.roots[0].object.mesh=false;
    SimpleAttachmentProof proof;SimpleAttachmentSetProof aggregate;
    check(!proof.build(masked.avatar,false,false,false,true)&&!aggregate.build(masked.avatar,false,false,false,false,false,true),
        "new OTHER primitive role never widens to MASK");
    Fixture pair(2,2,2,false);pair.avatar.naturalImpostor=true;pair.roots[0].object.mesh=pair.roots[1].object.mesh=false;
    check(aggregate.build(pair.avatar,false,false,false,false,false,true)&&aggregate.owner(pair.avatar)&&aggregate.draws.size()==4&&
        aggregate.roots.count==2&&aggregate.roots.meshCount()==0,"OTHER aggregate now owns both complete SIMPLE primitive roots");
    check(!proof.buildRoot(pair.avatar,&pair.roots[0].object,false,false,false,true),
        "direct OTHER root construction cannot select one root out of two attachments");
    Fixture empty(0);empty.avatar.naturalImpostor=true;
    check(!proof.buildRoot(empty.avatar,nullptr,false,false,false,true),
        "direct OTHER root construction requires one real selected primitive root");
    Fixture added(1,2,2,false);added.avatar.naturalImpostor=true;added.roots[0].object.mesh=false;
    check(proof.build(added.avatar,false,false,false,true),"single-root OTHER proof precedes an attachment-set mutation");
    added.roots[1].configure(added.avatar,20,2,false);added.roots[1].object.mesh=false;
    added.avatar.mAttachmentPoints.emplace(1,&added.roots[1].point);
    check(!proof.ownerRoot(added.avatar)&&!proof.matches(proof.draws[0])&&!proof.group(&added.roots[0].group),
        "adding a second attachment revokes later direct root match and group uses");
    IndexedFixture indexed(false);indexed.avatar.self=false;indexed.avatar.naturalImpostor=true;indexed.roots[0].object.mesh=false;
    check(!proof.build(indexed.avatar,false,true,false,true)&&!aggregate.build(indexed.avatar,false,false,false,true,false,true),
        "even simultaneous indexed OTHER permission cannot admit a merged primitive palette");
}
void twoOtherSimplePerFaceProofs() {
    for(unsigned faces:{2u,4u}){Fixture data(2,faces,faces,false);data.avatar.naturalImpostor=true;
        data.roots[0].object.mesh=data.roots[1].object.mesh=false;SimpleAttachmentSetProof proof;
        check(proof.build(data.avatar,false,false,false,false,false,true)&&proof.owner(data.avatar)&&proof.draws.size()==2*faces,
            "complete OTHER aggregate certifies two independently owned SIMPLE prim roots within the eight-draw budget");
        for(unsigned physicalRoot=0;physicalRoot<2;++physicalRoot)for(unsigned face=0;face<faces;++face){const auto* draw=proof.find(&data.roots[physicalRoot].infos[face]);
            check(draw&&proof.matches(*draw)&&proof.rootForDraw(draw->info)==&data.roots[physicalRoot].object&&proof.group(&data.roots[physicalRoot].group),
                "each physical source draw remains bound to one exact canonical root face and spatial bridge");}
        for(auto& part:proof.proofs)check(part.otherPerFaceRootSet.count==2&&sameFiredodoImpostorSimpleAttachmentRoots(part.otherPerFaceRootSet,proof.roots),
            "both borrowed parts retain the same exact frozen aggregate set");
        auto missing=proof;missing.proofs[0].otherPerFaceRootSet={};
        check(!missing.owner(data.avatar)&&!missing.matches(missing.draws[0]),"erasing a part's aggregate context cannot downgrade it into singular authority");
        data.avatar.mAttachmentPoints.erase(1);
        check(!proof.owner(data.avatar)&&!proof.proofs[0].ownerRoot(data.avatar)&&!proof.matches(proof.draws[0]),
            "removing either root revokes every old source part and its physical ownership");}
    for(unsigned mutation=0;mutation<12;++mutation){Fixture data(2,2,2,false);data.avatar.naturalImpostor=true;
        data.roots[0].object.mesh=data.roots[1].object.mesh=false;SimpleAttachmentSetProof proof;
        check(proof.build(data.avatar,false,false,false,false,false,true),"valid two-root proof precedes each current root or draw mutation");
        auto& second=data.roots[1];auto replacement=second.infos[1];
        switch(mutation){case 0:++second.object.id.value;break;case 1:second.object.materials[1].image.value=999;break;
        case 2:second.bridge.mDrawable=data.roots[0].object.mDrawable.get();break;case 3:second.object.mDrawable->bridge=&data.roots[0].bridge;break;
        case 4:second.infos[1].mTexture={&data.roots[0].textures[1]};break;case 5:second.object.mDrawable->faces[1].teOffset=0;break;
        case 6:second.group.mDrawMap[LLRenderPass::PASS_SIMPLE].pop_back();break;case 7:data.avatar.naturalImpostor=false;break;
        case 8:data.avatar.self=true;break;case 9:second.object.mesh=true;break;
        case 10:second.group.mDrawMap[LLRenderPass::PASS_SIMPLE][1]={&replacement};break;
        default:second.group.mDrawMap[LLRenderPass::PASS_SIMPLE][1]={&second.infos[0]};break;}
        bool invalid=!proof.owner(data.avatar);for(const auto& draw:proof.draws)invalid|=!proof.matches(draw)||!proof.group(draw.info==&second.infos[0]||draw.info==&second.infos[1]?&second.group:&data.roots[0].group);
        check(invalid,"root identity TE bridge physical texture range pool and role mutations cannot retain a complete old source");}
    Fixture overflow(2,4,5,false);overflow.avatar.naturalImpostor=true;overflow.roots[0].object.mesh=overflow.roots[1].object.mesh=false;SimpleAttachmentSetProof refused;
    check(!refused.build(overflow.avatar,false,false,false,false,false,true),"two per-face prims never widen the existing eight physical draw bound");
    Fixture data(2,2,2,false);data.avatar.naturalImpostor=true;data.roots[0].object.mesh=data.roots[1].object.mesh=false;
    FiredodoImpostorSimpleAttachmentRoots roots;check(firedodoImpostorSimpleAttachmentsPolicy(data.avatar,roots,nullptr,false,false,false,true),"exact canonical root-set context is available only from complete policy");
    auto forged=roots;std::swap(forged.roots[0],forged.roots[1]);SimpleAttachmentProof direct;
    check(!direct.buildRoot(data.avatar,&data.roots[0].object,false,false,false,true,false,&forged),"forged aggregate root order cannot authorize a borrowed partial proof");
}
void scopedOtherMaskPerFacePrims() {
    for(unsigned faces:{2u,6u,8u}) {
        Fixture data(1,faces,2,true);data.avatar.naturalImpostor=true;auto& root=data.roots[0];root.object.mesh=false;
        SimpleAttachmentProof proof;SimpleAttachmentSetProof aggregate;
        check(!proof.build(data.avatar)&&!aggregate.build(data.avatar),"unscoped natural OTHER MASK prim retains default per-face rejection");
        check(proof.build(data.avatar,false,false,false,false,true)&&proof.owner(data.avatar)&&proof.explicitOtherMaskPerFacePrims&&
            aggregate.build(data.avatar,false,false,false,false,false,false,true)&&aggregate.owner(data.avatar)&&aggregate.explicitOtherMaskPerFacePrims&&
            aggregate.roots.count==1&&aggregate.roots.meshCount()==0&&aggregate.draws.size()==faces,
            "fresh OTHER MASK permission owns a single MASK prim through complete ordinary physical draws");
        for(const auto& draw:aggregate.draws)check(!draw.indexed&&aggregate.matches(draw)&&draw.faces.size()==1&&
            draw.faces[0].textureId==draw.texture->getID()&&draw.faces[0].selector==0,
            "each actual OTHER MASK physical face keeps its original TE image and nonindexed selector ownership");
        const auto at=faces-1;root.object.materials[at].image.value=999;
        check(!proof.owner(data.avatar)&&!proof.matches(proof.draws[at])&&!aggregate.owner(data.avatar),
            "non-first TE edits revoke direct aggregate and physical OTHER MASK proof");
        root.object.materials[at].image=root.textures[at].id;
        auto altered=aggregate;altered.explicitOtherMaskPerFacePrims=false;
        check(!altered.owner(data.avatar)&&!altered.matches(altered.draws[at]),"stored role permission cannot be erased to bypass fresh OTHER MASK ownership");
        data.avatar.naturalImpostor=false;
        check(!proof.owner(data.avatar)&&!proof.matches(proof.draws[at])&&!aggregate.owner(data.avatar)&&!aggregate.matches(aggregate.draws[at]),
            "natural impostor classification remains necessary at every later ownership use");
        data.avatar.naturalImpostor=true;data.avatar.self=true;
        check(!proof.owner(data.avatar)&&!aggregate.owner(data.avatar),"OTHER MASK physical source proof cannot migrate to SELF");
    }
    for(unsigned mutation=0;mutation<14;++mutation) {
        Fixture data(1,2,2,true);data.avatar.naturalImpostor=true;auto& root=data.roots[0];root.object.mesh=false;
        SimpleAttachmentProof proof;check(proof.build(data.avatar,false,false,false,false,true),"complete actual OTHER MASK proof precedes each physical mutation");
        auto& face=root.object.mDrawable->faces[1];auto& info=root.infos[1];LLViewerTexture replacement=root.textures[1];
        switch(mutation) {
        case 0:info.mTexture={&replacement};break;case 1:info.mTextureList.push_back({&root.textures[0]});break;
        case 2:face.selector=1;break;case 3:face.teOffset=0;break;case 4:face.owner=nullptr;break;
        case 5:face.offset=2;break;case 6:face.indices=6;break;case 7:info.mMaterial.present=true;break;
        case 8:info.mGLTFMaterial.present=true;break;case 9:info.mFullbright=true;break;case 10:info.mHasGlow=true;break;
        case 11:info.mBump=true;break;case 12:info.mShiny=true;break;default:info.mCount=6;break;
        }
        check(!proof.matches(proof.draws[1]),"OTHER MASK permission preserves borrowed texture range selector and material physical exclusions");
    }
    for(unsigned mutation=0;mutation<6;++mutation) {
        Fixture data(1,2,2,true);data.avatar.naturalImpostor=true;auto& root=data.roots[0];root.object.mesh=false;
        SimpleAttachmentProof proof;check(proof.build(data.avatar,false,false,false,false,true),"complete OTHER MASK physical proof precedes each cutoff mutation");
        switch(mutation){case 0:root.infos[1].mAlphaMaskCutoff=std::nextafter(.75f,0.f);break;
        case 1:root.infos[1].mAlphaMaskCutoff=std::numeric_limits<F32>::quiet_NaN();break;
        case 2:root.infos[1].mAlphaMaskCutoff=1.1f;break;case 3:root.infos[1].mAlphaMaskCutoff=-0.f;break;
        case 4:root.object.mDrawable->faces[1].maskable=false;break;default:root.object.mDrawable->faces[1].pool=LLDrawPool::POOL_SIMPLE;break;}
        check(!proof.matches(proof.draws[1]),"source-cutoff substitutions and family edits revoke the actual MASK physical draw");
    }
    Fixture masked(1,2,2,false);masked.avatar.naturalImpostor=true;masked.roots[0].object.mesh=false;
    SimpleAttachmentProof proof;SimpleAttachmentSetProof aggregate;
    check(!proof.build(masked.avatar,false,false,false,false,true)&&!aggregate.build(masked.avatar,false,false,false,false,false,false,true),
        "new OTHER MASK primitive role never widens to SIMPLE");
    Fixture pair(2,2,2,true);pair.avatar.naturalImpostor=true;pair.roots[0].object.mesh=pair.roots[1].object.mesh=false;
    check(!aggregate.build(pair.avatar,false,false,false,false,false,false,true),"new OTHER MASK permission rejects a second primitive root");
    check(!proof.buildRoot(pair.avatar,&pair.roots[0].object,false,false,false,false,true),
        "direct OTHER MASK root construction cannot select one root out of two attachments");
    Fixture empty(0);empty.avatar.naturalImpostor=true;
    check(!proof.buildRoot(empty.avatar,nullptr,false,false,false,false,true),
        "direct OTHER MASK root construction requires one real selected primitive root");
    Fixture added(1,2,2,true);added.avatar.naturalImpostor=true;added.roots[0].object.mesh=false;
    check(proof.build(added.avatar,false,false,false,false,true),"single-root OTHER MASK proof precedes an attachment-set mutation");
    added.roots[1].configure(added.avatar,20,2,true);added.roots[1].object.mesh=false;
    added.avatar.mAttachmentPoints.emplace(1,&added.roots[1].point);
    check(!proof.ownerRoot(added.avatar)&&!proof.matches(proof.draws[0])&&!proof.group(&added.roots[0].group),
        "adding a second attachment revokes later direct root match and group uses");
    IndexedFixture indexed(true);indexed.avatar.self=false;indexed.avatar.naturalImpostor=true;indexed.roots[0].object.mesh=false;
    check(!proof.build(indexed.avatar,false,true,false,false,true)&&!aggregate.build(indexed.avatar,false,false,false,true,false,false,true),
        "even simultaneous indexed OTHER MASK permission cannot admit a merged primitive palette");
}
void cpu() {
    for(bool masked:{false,true}) {
        Fixture fixture(1,2,2,masked); auto& root=fixture.roots[0]; SimpleAttachmentProof proof;
        check(proof.build(fixture.avatar)&&proof.owner(fixture.avatar)&&proof.draws.size()==2&&
            proof.alphaMask==masked&&proof.faceTextures[0]==root.textures[0].id&&
            proof.faceTextures[1]==root.textures[1].id&&proof.faceTextures[2].isNull(),
            "actual proof accepts distinct mesh face textures only through two independent physical draws");
        for(const auto& draw:proof.draws)
            check(proof.matches(draw)&&draw.faces.size()==1&&draw.faces[0].texture==draw.texture&&
                draw.faces[0].textureId==draw.texture->getID(),
                "each physical draw binds the owned face TE offset UUID and actual effective texture pointer");
        check(proof.group(&root.group)&&proof.find(&root.infos[1])&&
            proof.find(&root.infos[1])->minimumAlpha==(masked?.75f:0.f),
            "group ownership and independent cutoffs remain part of the real physical proof");
        root.object.materials[1].image.value=999;
        check(!proof.owner(fixture.avatar)&&!proof.matches(proof.draws[1]),
            "a non-first TE UUID edit revokes both source ownership and the matching physical draw");
        root.object.materials[1].image=root.textures[1].id;
        LLViewerTexture replacement=root.textures[1]; root.object.mDrawable->faces[1].texture=&replacement;
        check(proof.owner(fixture.avatar)&&!proof.matches(proof.draws[1]),
            "same-UUID replacement of a borrowed face texture cannot alias the captured effective object");
        root.object.mDrawable->faces[1].texture=&root.textures[1];
        check(proof.owner(fixture.avatar)&&proof.matches(proof.draws[1]),
            "restoring the exact live observations restores the original source proof");
        for(unsigned mutation=0;mutation<27;++mutation) {
            Fixture changed(1,2,2,masked); auto& owned=changed.roots[0]; SimpleAttachmentProof current;
            check(current.build(changed.avatar),"negative control begins from a valid complete production proof");
            auto& face=owned.object.mDrawable->faces[1]; auto& info=owned.infos[1];
            LLViewerTexture foreign=owned.textures[1]; LLVertexBuffer foreignBuffer;
            LLMatrix4 foreignModel;
            switch(mutation) {
            case 0: info.mTexture={&foreign}; break;
            case 1: info.mTextureList.push_back({&owned.textures[0]}); break;
            case 2: info.mTextureList[0]={&owned.textures[0]}; break;
            case 3: face.selector=1; break;
            case 4: face.teOffset=0; break;
            case 5: face.teOffset=-1; break;
            case 6: face.teOffset=2; break;
            case 7: face.texture=nullptr; break;
            case 8: owned.textures[1].id.value=999; break;
            case 9: owned.object.materials[1].image.value=999; break;
            case 10: face.owner=nullptr; break;
            case 11: face.buffer=&foreignBuffer; break;
            case 12: face.first=2; break;
            case 13: face.offset=2; break;
            case 14: face.indices=6; break;
            case 15: info.mModelMatrix=&foreignModel; break;
            case 16: info.mTextureMatrix=&foreignModel; break;
            case 17: info.mVertexBuffer={&foreignBuffer}; break;
            case 18: owned.buffer.indicesType=0; break;
            case 19: owned.buffer.indicesStride=4; break;
            case 20: info.mMaterial.present=true; break;
            case 21: info.mGLTFMaterial.present=true; break;
            case 22: info.mAvatar.present=true; break;
            case 23: info.mSkinInfo.present=true; break;
            case 24: info.mFullbright=true; break;
            case 25: face.pool=LLDrawPool::POOL_FULLBRIGHT; break;
            default: info.mCount=6; break;
            }
            check(!current.matches(current.draws[1]),
                "material pointer TE selector family geometry matrices and unsupported draw mutations revoke physical evidence");
        }
        for(unsigned mutation=0;mutation<20;++mutation) {
            Fixture changed(1,2,2,masked); auto& owned=changed.roots[0];
            auto& face=owned.object.mDrawable->faces[1]; auto& info=owned.infos[1];
            const auto pass=masked?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE;
            switch(mutation) {
            case 0: face.teOffset=0; break;
            case 1: face.teOffset=2; break;
            case 2: face.texture=&owned.textures[0]; break;
            case 3: owned.textures[1].id.value=999; break;
            case 4: info.mTexture={&owned.textures[0]}; break;
            case 5: info.mTextureList.push_back({&owned.textures[0]}); break;
            case 6: face.selector=1; break;
            case 7: owned.group.mDrawMap[pass].pop_back(); break;
            case 8: owned.group.mDrawMap[pass].push_back({&owned.infos[1]}); break;
            case 9: owned.infos[1]=owned.infos[0]; break;
            case 10: info.mOffset=2; break;
            case 11: info.mCount=6; break;
            case 12: face.indices=0; break;
            case 13: face.offset=-1; break;
            case 14: owned.group.partition=nullptr; break;
            case 15: owned.group.mBridgeList.push_back(&owned.bridge); break;
            case 16: owned.group.data.push_back({nullptr}); break;
            case 17: owned.group.mDrawMap[99].push_back({&owned.infos[1]}); break;
            case 18: owned.object.materials[1].image={}; break;
            default:
                // The stock multi-face draw still has a single effective texture.
                owned.infos[0].mEnd=5; owned.infos[0].mCount=6;
                owned.group.mDrawMap[pass].pop_back(); break;
            }
            SimpleAttachmentProof refused;
            check(!refused.build(changed.avatar),
                "actual build refuses duplicate or missing TE coverage, unsupported batching, foreign group members and invalid physical ownership");
        }
        Fixture reordered(1,2,2,masked);
        std::swap(reordered.roots[0].object.mDrawable->faces[0],reordered.roots[0].object.mDrawable->faces[1]);
        SimpleAttachmentProof faceOrder;
        check(faceOrder.build(reordered.avatar)&&faceOrder.matches(faceOrder.draws[0])&&faceOrder.matches(faceOrder.draws[1]),
            "actual TE offsets bind material ownership even when drawable face enumeration differs from TE order");
        Fixture shared(1,2,2,masked,false); auto& batch=shared.roots[0];
        const auto pass=masked?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE;
        batch.infos[0].mEnd=5; batch.infos[0].mCount=6; batch.group.mDrawMap[pass].pop_back();
        SimpleAttachmentProof sharedProof;
        check(sharedProof.build(shared.avatar)&&sharedProof.draws.size()==1&&sharedProof.draws[0].faces.size()==2&&
            sharedProof.matches(sharedProof.draws[0]),
            "existing single-texture physical batching retains complete nonoverlapping multi-face proof");
        batch.object.mesh=false;
        check(sharedProof.build(shared.avatar),"existing shared-texture prim source proof remains supported");
        Fixture emptyList(1,2,2,masked); for(auto& draw:emptyList.roots[0].infos) draw.mTextureList.clear();
        SimpleAttachmentProof unindexed;
        check(unindexed.build(emptyList.avatar),"a single effective texture does not require an indexed texture list");
        Fixture bounded(2,4,4,masked); SimpleAttachmentSetProof set;
        check(set.build(bounded.avatar)&&set.owner(bounded.avatar)&&set.draws.size()==8&&set.roots.count==2&&
            set.roots.roots[0]==&bounded.roots[1].object&&set.roots.faceTextures[0][3]==bounded.roots[1].textures[3].id,
            "two canonical mesh roots retain the existing eight-draw union bound with independent face images");
        for(unsigned rootIndex=0;rootIndex<2;++rootIndex) for(unsigned drawIndex=0;drawIndex<4;++drawIndex) {
            const auto* draw=set.find(&bounded.roots[rootIndex].infos[drawIndex]);
            check(draw&&set.matches(*draw)&&set.rootForDraw(draw->info)==&bounded.roots[rootIndex].object&&
                set.group(&bounded.roots[rootIndex].group),
                "aggregate lookup binds each actual physical draw to exactly one canonical root and its group");
        }
        bounded.roots[0].object.materials[3].image.value=999;
        check(!set.owner(bounded.avatar),"a second-root non-first face image edit invalidates the frozen aggregate source");
        Fixture overflow(2,4,5,masked); SimpleAttachmentSetProof refused;
        check(!refused.build(overflow.avatar),"distinct face images never widen the aggregate eight physical draw budget");
    }
    for(bool self:{false,true}) {
        Fixture mixed(2,2,2,false); mixed.avatar.self=self; mixed.avatar.naturalImpostor=!self;
        auto& masked=mixed.roots[1];
        for(auto& face:masked.object.mDrawable->faces) { face.pool=LLDrawPool::POOL_ALPHA; face.maskable=true; }
        auto& simpleDraws=masked.group.mDrawMap[LLRenderPass::PASS_SIMPLE];
        masked.group.mDrawMap[LLRenderPass::PASS_ALPHA_MASK]=std::move(simpleDraws);
        SimpleAttachmentSetProof proof;
        check(!proof.build(mixed.avatar),"distinct textures never silently opt into mixed root families");
        check(proof.build(mixed.avatar,!self,self)&&proof.owner(mixed.avatar)&&proof.roots.mixedFamilies()&&
            proof.familyDrawCount(false)==2&&proof.familyDrawCount(true)==2,
            "existing explicit mixed SELF or OTHER role preserves all independent per-face physical proofs");
        for(const auto& draw:proof.draws) check(proof.matches(draw),"every explicitly admitted mixed draw retains its exact family and texture ownership");
    }
    indexedCpu();
    otherIndexedCpu();
    scopedPerFacePrims();
    scopedOtherPerFacePrims();
    scopedOtherMaskPerFacePrims();
    twoOtherSimplePerFaceProofs();
}
}
int main() {
    try { cpu(); std::cout<<"PASS impostor simple attachment proof CPU "<<checks<<" checks\n"; return 0; }
    catch(const std::exception& error) { std::cerr<<"FAIL "<<error.what()<<" after "<<checks<<" checks\n"; return 1; }
}
