// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Driver stages the exact production M4 binder as the generated .inc below.
// Only CPU metadata/fakes are compiled; no device or native lease is fabricated.
#include "../firedodo_native_index_range.h"
#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <vector>
namespace
{
using namespace firedodo_native;
using Id = std::uint64_t;
using Joint = std::array<float,12>;
enum class NativeCameraProfileKind
{ MainScene, ReflectionProbeDefaultFace, ShadowCascade, ProjectorShadow, ReflectionProbeLocalFace, ImpostorAtlas, PlanarHeroMirror, Other };
struct Water { bool enabled=false; float witness=0; };
struct Slot { Id assetId=0,contentRevision=0; std::array<float,4> uvRow0{{1,0,0,0}},uvRow1{{0,1,0,0}}; };
struct Material
{
    Id revision=1; unsigned slotCount=0; std::array<Slot,4> slots{};
    std::array<float,4> baseColorFactor{{1,1,1,1}};
    std::array<float,3> emissiveFactor{};
};
struct Draw
{
    Id drawId=0,vertexBufferId=0,vertexBufferRevision=1;
    std::uint32_t firstIndex=0,indexCount=0; Material material;
    std::vector<Joint> skinJoints;
};
struct NativeSceneProfilePacket
{
    NativeCameraProfileKind profileKind=NativeCameraProfileKind::MainScene;
    struct { std::vector<Draw> sceneDraws; } basePacket;
    Water waterOptics;
    Id directionalShadowAssetId=0,directionalShadowRevision=0,projectorShadowAssetId=0,projectorShadowRevision=0;
    Id defaultProbeAssetId=0,defaultProbeRevision=0,localProbeAssetId=0,localProbeRevision=0,impostorAtlasAssetId=0,impostorAtlasRevision=0;
    struct { bool enabled=false; Id mirrorTextureAssetId=0,mirrorTextureRevision=0; } planarMirror;
};
struct Buffer { Id bufferId=0,revision=0; std::vector<std::uint32_t> indices; };
struct Texture { Id resource=0,revision=0; };
struct Rig { Id targetDrawId=0,revision=0; std::vector<Joint> joints; };
struct Dynamic
{
    Id targetDrawId=0,revision=0; Water waterOptics;
    std::array<float,4> uvRow0{{1,0,0,0}},uvRow1{{0,1,0,0}},baseColorFactor{{1,1,1,1}};
    std::array<float,3> emissiveFactor{};
};
struct Publication { NativeCameraProfileKind kind; Id assetId=0,revision=0; };
struct Binder
{
    std::vector<Buffer> mWorldBuffers;
    std::vector<Texture> mWorldTextures;
    std::vector<Rig> mActiveRigging;
    std::vector<Dynamic> mActiveDynamicEnv;
    std::vector<Publication> mPublishedAuxRevisions;
#include "firedodo_native_scene_slices_binder.inc"
};
unsigned checks=0,failures=0;
struct Group { const char* name; unsigned checks; }; std::vector<Group> groups;
void check(bool value,const char* label)
{ ++checks; if (!value) { ++failures; std::cerr << "ASSERT:" << label << '\n'; } }
struct Section
{
    const char* name; unsigned before=checks;
    explicit Section(const char* value):name(value) {}
    ~Section() { groups.push_back({name,checks-before}); }
};
Draw draw(Id id,Id buffer,std::uint32_t first,std::uint32_t count)
{ Draw out; out.drawId=id; out.vertexBufferId=buffer; out.firstIndex=first; out.indexCount=count; return out; }
}
int main()
{
    {
        Section section("small-exhaustive-ranges");
        for (std::uint64_t available=0;available<9;++available)
            for (std::uint32_t first=0;first<11;++first)
                for (std::uint32_t count=0;count<11;++count)
                {
                    const bool reference=static_cast<std::uint64_t>(first)+static_cast<std::uint64_t>(count)<=available;
                    check(nativeDrawIndexRangeFits(first,count,available)==reference,"range-must-match-widened-reference");
                }
    }
    {
        Section section("u32-boundary-ranges");
        constexpr auto max32=(std::numeric_limits<std::uint32_t>::max)();
        const std::uint32_t starts[]={0,1,3,0x7fffffffu,max32-2,max32-1,max32};
        const std::uint32_t counts[]={0,1,3,6,max32-1,max32};
        const std::uint64_t totals[]={0,1,3,6,12,static_cast<std::uint64_t>(max32)-1,max32,
            static_cast<std::uint64_t>(max32)+1,static_cast<std::uint64_t>(max32)*2,(std::numeric_limits<std::uint64_t>::max)()};
        for (const auto available:totals) for (const auto first:starts) for (const auto count:counts)
        {
            const bool reference=static_cast<std::uint64_t>(first)+static_cast<std::uint64_t>(count)<=available;
            check(nativeDrawIndexRangeFits(first,count,available)==reference,"range-must-match-widened-reference");
        }
    }
    {
        Section section("shared-buffer-slices"); Binder b; b.mWorldBuffers.push_back({77,2,std::vector<std::uint32_t>(18)});
        NativeSceneProfilePacket p; p.basePacket.sceneDraws={draw(10,77,3,6),draw(11,77,12,3),draw(12,88,0,3)};
        b.bindLatestWorldStateToScenePacket(p); const auto& a=p.basePacket.sceneDraws[0]; const auto& c=p.basePacket.sceneDraws[1];
        check(a.vertexBufferRevision==2 && c.vertexBufferRevision==2,"buffer-revision-advances");
        check(a.firstIndex==3 && a.indexCount==6,"slice-must-survive");
        check(c.firstIndex==12 && c.indexCount==3,"slice-must-survive");
        check(nativeDrawIndexRangeFits(a.firstIndex,a.indexCount,18) && nativeDrawIndexRangeFits(c.firstIndex,c.indexCount,18),"slice-must-survive");
        check(p.basePacket.sceneDraws[2].vertexBufferRevision==1,"unrelated-buffer-stays");
        b.bindLatestWorldStateToScenePacket(p);
        check(a.firstIndex==3 && a.indexCount==6 && c.firstIndex==12 && c.indexCount==3,"slice-must-survive");
        b.mWorldBuffers[0].revision=3; b.mWorldBuffers[0].indices.resize(6); b.bindLatestWorldStateToScenePacket(p);
        check(a.vertexBufferRevision==3 && c.vertexBufferRevision==3,"shrinking-revision-advances");
        check(a.firstIndex==3 && a.indexCount==6 && c.firstIndex==12 && c.indexCount==3,"slice-must-survive");
        check(!nativeDrawIndexRangeFits(a.firstIndex,a.indexCount,6) && !nativeDrawIndexRangeFits(c.firstIndex,c.indexCount,6),"shrinking-buffer-requires-new-slice");
    }
    {
        Section section("draw-target-namespace"); Binder b; Joint joint{}; joint[0]=2;
        b.mActiveRigging.push_back({42,5,{joint}}); Dynamic dynamic; dynamic.targetDrawId=42; dynamic.revision=8;
        dynamic.uvRow0[2]=.25f; dynamic.baseColorFactor[0]=.25f; b.mActiveDynamicEnv.push_back(dynamic);
        NativeSceneProfilePacket p; p.basePacket.sceneDraws={draw(42,99,0,3),draw(7,42,3,3),draw(8,99,6,3)};
        const auto original=p; b.bindLatestWorldStateToScenePacket(p);
        check(p.basePacket.sceneDraws[0].skinJoints==std::vector<Joint>{joint},"target-draw-must-update");
        check(p.basePacket.sceneDraws[1].skinJoints.empty(),"buffer-id-is-not-draw-target");
        check(p.basePacket.sceneDraws[2].skinJoints.empty(),"buffer-id-is-not-draw-target");
        check(p.basePacket.sceneDraws[0].material.revision==8 && p.basePacket.sceneDraws[0].material.slots[0].uvRow0[2]==.25f,"target-material-must-update");
        check(p.basePacket.sceneDraws[1].material.revision==1 && p.basePacket.sceneDraws[1].material.slots[0].uvRow0[2]==0,"buffer-id-is-not-draw-target");
        check(p.basePacket.sceneDraws[2].material.revision==1,"buffer-id-is-not-draw-target");
        b.mActiveRigging[0].targetDrawId=99; b.mActiveDynamicEnv[0].targetDrawId=99; p=original; b.bindLatestWorldStateToScenePacket(p);
        check(p.basePacket.sceneDraws[0].skinJoints.empty() && p.basePacket.sceneDraws[2].skinJoints.empty(),"buffer-id-is-not-draw-target");
        check(p.basePacket.sceneDraws[0].material.revision==1 && p.basePacket.sceneDraws[2].material.revision==1,"buffer-id-is-not-draw-target");
    }
    {
        Section section("whole-buffer-compatibility"); Binder b; b.mWorldBuffers.push_back({77,2,std::vector<std::uint32_t>(6)});
        NativeSceneProfilePacket p; p.basePacket.sceneDraws={draw(1,77,0,6)}; b.bindLatestWorldStateToScenePacket(p); const auto& a=p.basePacket.sceneDraws[0];
        check(a.vertexBufferRevision==2 && a.firstIndex==0 && a.indexCount==6,"whole-buffer-update-compatible");
        check(nativeDrawIndexRangeFits(a.firstIndex,a.indexCount,6),"whole-buffer-range-fits");
        b.bindLatestWorldStateToScenePacket(p); check(a.firstIndex==0 && a.indexCount==6,"same-revision-range-stable");
        b.mWorldBuffers[0].revision=1; b.bindLatestWorldStateToScenePacket(p); check(a.vertexBufferRevision==2,"no-revision-downgrade");
    }
    {
        Section section("other-binder-contracts"); Binder b; Dynamic dynamic; dynamic.targetDrawId=999; dynamic.waterOptics={true,7}; b.mActiveDynamicEnv.push_back(dynamic);
        b.mWorldTextures.push_back({12,3}); b.mPublishedAuxRevisions={{NativeCameraProfileKind::ShadowCascade,88,9},
            {NativeCameraProfileKind::PlanarHeroMirror,99,8},{NativeCameraProfileKind::ProjectorShadow,77,6},{NativeCameraProfileKind::Other,12,4}};
        NativeSceneProfilePacket p; p.basePacket.sceneDraws={draw(1,77,0,6)}; auto& material=p.basePacket.sceneDraws[0].material;
        material.slotCount=1; material.slots[0].assetId=12; material.slots[0].contentRevision=1;
        p.planarMirror.enabled=true; p.projectorShadowAssetId=55; p.projectorShadowRevision=2; b.bindLatestWorldStateToScenePacket(p);
        check(material.slots[0].contentRevision==4,"texture-latest-contract-preserved");
        check(p.directionalShadowAssetId==88 && p.directionalShadowRevision==9 && p.planarMirror.mirrorTextureAssetId==99 && p.planarMirror.mirrorTextureRevision==8,"aux-publications-preserved");
        check(p.projectorShadowAssetId==55 && p.projectorShadowRevision==2,"unrelated-projector-preserved");
        check(p.waterOptics.enabled && p.waterOptics.witness==7,"main-water-stays-global");
        p.profileKind=NativeCameraProfileKind::ReflectionProbeDefaultFace; p.waterOptics={}; b.bindLatestWorldStateToScenePacket(p); check(p.waterOptics.enabled,"default-probe-water-stays-global");
        p.profileKind=NativeCameraProfileKind::Other; p.waterOptics={}; b.bindLatestWorldStateToScenePacket(p); check(!p.waterOptics.enabled,"other-profile-no-global-water");
    }
    std::cout << "{\"schema\":\"firedodo-scene-slices-cpu-v1\",\"checks\":" << checks << ",\"failures\":" << failures
        << ",\"device_calls\":0,\"completed_gpu_tokens_constructed\":0,\"groups\":[";
    for (std::size_t i=0;i<groups.size();++i) { if(i)std::cout << ','; std::cout << "{\"name\":\"" << groups[i].name << "\",\"checks\":" << groups[i].checks << '}'; }
    std::cout << "]}\n"; return failures?1:0;
}
