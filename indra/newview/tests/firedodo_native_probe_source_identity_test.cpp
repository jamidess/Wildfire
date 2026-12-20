// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_probe_source_identity.h"

#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>
#include <type_traits>

namespace
{
using namespace firedodo_native;
unsigned checks=0;

void need(bool condition,const char* message)
{
    if(!condition) throw std::runtime_error(message);
    ++checks;
}

ProbeSourceProperties properties()
{
    ProbeSourceProperties result;
    result.origin={{12.f,-3.f,64.f}};
    result.radius=8.f; result.nearClip=.1f; result.ambiance=.35f;
    result.scale={{1.f,2.f,3.f}};
    result.worldTransform={{1,0,0,0,0,1,0,0,0,0,1,0,12,-3,64,1}};
    result.objectId[0]=17; result.objectId[15]=91;
    result.spatialGroup=701; result.priority=2;
    result.manual=true; result.box=true; result.drawable=true;
    return result;
}

void sourceLifetimes()
{
    static_assert(!std::is_copy_constructible<ProbeSourceIdentityState>::value,
        "copying a manager map must not duplicate its source serial");
    static_assert(!std::is_copy_assignable<ProbeSourceIdentityState>::value,
        "assignment must not transplant a source serial");
    ProbeSourceIdentityState first,second;
    need(first.sourceSerial()!=0 && second.sourceSerial()>first.sourceSerial(),
        "new maps receive distinct monotonic process source serials");

    alignas(ProbeSourceIdentityState) unsigned char storage[sizeof(ProbeSourceIdentityState)];
    auto* current=new(storage) ProbeSourceIdentityState;
    const void* address=current;
    current->assignSlot(9);
    const auto retired=current->observe(71,properties());
    need(retired.valid(),"original map at reused address has a complete identity");
    current->~ProbeSourceIdentityState();
    current=new(storage) ProbeSourceIdentityState;
    need(static_cast<const void*>(current)==address && current->sourceSerial()>retired.sourceSerial,
        "placement-new map recreation at the same address never reuses its source serial");
    current->assignSlot(9);
    const auto replacement=current->observe(71,properties());
    need(replacement.valid() && replacement!=retired && replacement.cubeIndex==retired.cubeIndex &&
        replacement.slotRevision>retired.slotRevision && replacement.propertyRevision>retired.propertyRevision,
        "same address epoch properties and cube cannot impersonate the destroyed source");
    current->~ProbeSourceIdentityState();
}

void propertyRevisions()
{
    constexpr Id epoch=71;
    const auto original=properties();
    ProbeSourceIdentityState state; state.assignSlot(9);
    const auto initial=state.observe(epoch,original);
    need(original.valid() && initial.valid() && state.observe(epoch,original)==initial,
        "identical effective source properties preserve every identity component");

    const auto changed=[&](const ProbeSourceProperties& edited)
    {
        const auto before=state.observe(epoch,original);
        const auto after=state.observe(epoch,edited);
        need(edited.valid() && after.valid() && after.sourceSerial==before.sourceSerial &&
            after.slotRevision==before.slotRevision && after.cubeIndex==before.cubeIndex &&
            after.managerEpoch==before.managerEpoch && after.propertyRevision>before.propertyRevision &&
            state.observe(epoch,edited)==after,
            "each effective property edit advances only the property witness and then remains stable");
    };
    for(std::size_t lane=0;lane<original.origin.size();++lane)
    {
        auto edited=original; edited.origin[lane]+=.25f; changed(edited);
        edited=original; edited.scale[lane]+=.5f; changed(edited);
    }
    for(std::size_t lane=0;lane<original.worldTransform.size();++lane)
    {
        auto edited=original; edited.worldTransform[lane]+=.125f; changed(edited);
    }
    for(std::size_t lane=0;lane<original.objectId.size();++lane)
    {
        auto edited=original; ++edited.objectId[lane]; changed(edited);
    }
    for(unsigned field=0;field<10;++field)
    {
        auto edited=original;
        switch(field)
        {
        case 0: edited.radius+=1.f; break;
        case 1: edited.nearClip+=.1f; break;
        case 2: edited.ambiance+=.1f; break;
        case 3: ++edited.spatialGroup; break;
        case 4: ++edited.priority; break;
        case 5: edited.manual=!edited.manual; break;
        case 6: edited.box=!edited.box; break;
        case 7: edited.drawable=!edited.drawable; break;
        case 8: edited.dynamic=!edited.dynamic; break;
        case 9: edited.objectId={}; edited.spatialGroup=0; break;
        }
        changed(edited);
    }

    for(unsigned field=0;field<10;++field)
    {
        const auto before=state.observe(epoch,original);
        auto invalid=original;
        const float infinity=std::numeric_limits<float>::infinity();
        const float nan=std::numeric_limits<float>::quiet_NaN();
        switch(field)
        {
        case 0: invalid.radius=0; break;
        case 1: invalid.radius=-1; break;
        case 2: invalid.radius=infinity; break;
        case 3: invalid.nearClip=0; break;
        case 4: invalid.nearClip=nan; break;
        case 5: invalid.ambiance=infinity; break;
        case 6: invalid.origin[1]=nan; break;
        case 7: invalid.scale[2]=infinity; break;
        case 8: invalid.worldTransform[15]=nan; break;
        case 9: invalid.objectDead=true; break;
        }
        need(!invalid.valid() && !state.observe(epoch,invalid).valid(),
            "dead or nonfinite source properties revoke the current observation");
        const auto restored=state.observe(epoch,original);
        need(restored.valid() && restored.sourceSerial==before.sourceSerial &&
            restored.slotRevision==before.slotRevision && restored.propertyRevision>before.propertyRevision,
            "recovery from an invalid source gets a fresh property witness");
    }

    const auto beforeEpoch=state.observe(epoch,original);
    const auto afterEpoch=state.observe(epoch+1,original);
    need(afterEpoch.valid() && afterEpoch!=beforeEpoch && afterEpoch.managerEpoch==epoch+1 &&
        afterEpoch.sourceSerial==beforeEpoch.sourceSerial &&
        afterEpoch.propertyRevision==beforeEpoch.propertyRevision &&
        afterEpoch.slotRevision==beforeEpoch.slotRevision,
        "manager reset changes the epoch without inventing a property or slot reassignment");
    need(!state.observe(0,original).valid() && !state.observe(invalidCompletion,original).valid(),
        "zero and sentinel manager epochs cannot authorize a source");
}

void slotAssignments()
{
    ProbeSourceIdentityState state;
    const auto source=properties();
    need(!state.observe(71,source).valid(),"an observed map without a slot remains unassigned");
    state.assignSlot(9); auto before=state.observe(71,source);
    need(before.valid(),"an explicit cube assignment establishes the slot witness");
    state.assignSlot(9); auto after=state.observe(71,source);
    need(after.valid() && after.slotRevision>before.slotRevision &&
        after.propertyRevision==before.propertyRevision && after.sourceSerial==before.sourceSerial,
        "assigning the same cube explicitly still revokes the prior assignment");
    before=after; state.releaseSlot(); after=state.observe(71,source);
    need(!after.valid() && after.cubeIndex==-1 && after.slotRevision>before.slotRevision &&
        after.sourceSerial==before.sourceSerial,
        "release removes the cube and advances its assignment revision immediately");
    before=after; state.releaseSlot(); after=state.observe(71,source);
    need(!after.valid() && after.slotRevision>before.slotRevision,
        "repeated explicit release cannot resurrect an earlier slot witness");
    before=after; state.assignSlot(9); after=state.observe(71,source);
    need(after.valid() && after.slotRevision>before.slotRevision,
        "release and reacquire of the same cube always produces a fresh identity");
    before=after; state.assignSlot(3); after=state.observe(71,source);
    need(after.valid() && after.cubeIndex==3 && after.slotRevision>before.slotRevision &&
        after.propertyRevision==before.propertyRevision,
        "moving a map to another cube changes only its assignment witness");
    for(std::int32_t cube:{-2,-1,258,300})
    {
        before=after; state.assignSlot(cube); after=state.observe(71,source);
        need(!after.valid() && after.cubeIndex==-1 && after.slotRevision>before.slotRevision,
            "out-of-range assignments revoke instead of preserving the previous cube");
    }
    for(std::int32_t cube:{0,257})
    {
        state.assignSlot(cube); after=state.observe(71,source);
        need(after.valid() && after.cubeIndex==cube,"both supported cube identity endpoints are valid");
    }
    for(unsigned field=0;field<4;++field) for(Id invalid:{Id(0),invalidCompletion})
    {
        auto identity=after;
        switch(field)
        {
        case 0: identity.managerEpoch=invalid; break;
        case 1: identity.sourceSerial=invalid; break;
        case 2: identity.propertyRevision=invalid; break;
        case 3: identity.slotRevision=invalid; break;
        }
        need(!identity.valid(),"each identity witness excludes zero and the completion sentinel");
    }
}

WaterProbeInfluence influence(std::int32_t cube,std::int32_t priority)
{
    WaterProbeInfluence result;
    result.sphere={{float(cube),2,-3,4}};
    result.parameters={{.5f,2,.75f,-7}};
    result.index={{cube,-1,0,priority}};
    for(std::size_t lane=0;lane<result.box.size();++lane)
        result.box[lane]=static_cast<float>(lane)+float(cube)+.25f;
    return result;
}

struct Fixture
{
    std::vector<WaterProbeInfluence> influences{influence(0,0),influence(9,-2),influence(3,1)};
    std::array<std::int32_t,256> buckets{};
    ProbeSourceSelectionObservation selection;

    Fixture()
    {
        influences[1].index[1]=7; influences[1].index[2]=3;
        influences[1].neighbors={2,1,2};
        influences[2].index[1]=63;
        for(std::size_t index=0;index<buckets.size();++index)
            buckets[index]=static_cast<std::int32_t>(index%4);
        selection.frame=701; selection.revision=3; selection.managerEpoch=71;
        selection.view={{1,0,0,0,0,1,0,0,0,0,1,0,-12,3,-64,1}};
        for(std::int32_t cube:{0,9,3})
        {
            ProbeSourceIdentityState state; state.assignSlot(cube);
            selection.rows.push_back(state.observe(selection.managerEpoch,properties()));
        }
        selection.source.identity=selection.rows[1];
        selection.source.frame=selection.frame;
        selection.source.phase=ReflectionProbeSourcePhase::Direct;
        selection.source.resolution=128; selection.source.sourceExtent={512,512};
        selection.source.origin={{12,-3,64}}; selection.source.nearClip=.1f;
        selection.source.resetFade=.75f; selection.source.baseAmbiance=.35f;
        repack(selection);
        need(selection.valid(),"fixture joins actual source context to unique ordered UBO rows");
    }

    void repack(ProbeSourceSelectionObservation& target) const
    {
        need(target.volume.capture(target.frame,target.revision,8801,258,influences,buckets)==
            WaterProbeVolumeCheck::Ready,"fixture retains valid exact typed UBO metadata");
    }
};

void contexts()
{
    const Fixture fixture;
    const auto source=fixture.selection.source;
    need(source.valid() && source==source,"complete local context is a stable value witness");
    auto defaultSource=source; defaultSource.identity=fixture.selection.rows[0];
    need(!defaultSource.valid(),"cube zero cannot masquerade as a local source");
    defaultSource.defaultEnvironment=true;
    need(defaultSource.valid(),"cube zero requires the explicit default environment domain");
    for(auto phase:{ReflectionProbeSourcePhase::Direct,ReflectionProbeSourcePhase::Bounce})
        for(unsigned resolution:{64u,128u,256u,512u}) for(unsigned face=0;face<6;++face)
        {
            auto context=source; context.phase=phase; context.resolution=resolution; context.face=face;
            context.sourceExtent={resolution*4,resolution*4}; context.resetFade=face%2 ? 1.f : 0.f;
            need(context.valid(),"both phases all cube faces supported resolutions and fade endpoints are valid");
        }
    for(unsigned field=0;field<21;++field)
    {
        auto invalid=source;
        const float infinity=std::numeric_limits<float>::infinity();
        const float nan=std::numeric_limits<float>::quiet_NaN();
        switch(field)
        {
        case 0: invalid.identity.sourceSerial=0; break;
        case 1: invalid.frame=0; break;
        case 2: invalid.frame=invalidCompletion; break;
        case 3: invalid.phase=static_cast<ReflectionProbeSourcePhase>(99); break;
        case 4: invalid.face=6; break;
        case 5: invalid.resolution=0; break;
        case 6: invalid.resolution=32; break;
        case 7: invalid.resolution=63; break;
        case 8: invalid.resolution=65; break;
        case 9: invalid.resolution=1024; break;
        case 10: invalid.sourceExtent.width=0; break;
        case 11: invalid.sourceExtent.height=16385; break;
        case 12: invalid.nearClip=0; break;
        case 13: invalid.nearClip=infinity; break;
        case 14: invalid.resetFade=-.1f; break;
        case 15: invalid.resetFade=1.1f; break;
        case 16: invalid.resetFade=nan; break;
        case 17: invalid.baseAmbiance=nan; break;
        case 18: invalid.origin[2]=infinity; break;
        case 19: invalid.identity.cubeIndex=0; break;
        case 20: invalid.defaultEnvironment=true; break;
        }
        need(!invalid.valid(),"incomplete nonfinite out-of-range or wrong-domain source contexts reject");
    }
}

void selectionOwnership()
{
    Fixture fixture;
    const auto retained=fixture.selection;
    need(retained.matches(fixture.selection) && fixture.selection.matches(retained),
        "identical copied selection observations match symmetrically");
    for(std::size_t row=0;row<fixture.influences.size();++row)
    {
        const auto& actual=retained.volume.influences()[row];
        const auto& expected=fixture.influences[row];
        need(retained.rows[row].cubeIndex==expected.index[0] && actual.box==expected.box &&
            actual.sphere==expected.sphere && actual.parameters==expected.parameters &&
            actual.index==expected.index && actual.neighbors==expected.neighbors,
            "row-to-cube association preserves exact UBO order boxes spheres parameters and signed priority");
    }
    need(retained.rows[1].cubeIndex==9 && retained.rows[2].cubeIndex==3 &&
        retained.volume.influences()[1].index==std::array<std::int32_t,4>({9,7,3,-2}) &&
        retained.volume.influences()[1].neighbors==std::vector<std::int32_t>({2,1,2}) &&
        retained.volume.influences()[2].index[1]==63 && retained.volume.influences()[2].neighbors.empty() &&
        retained.volume.buckets()==fixture.buckets,
        "sparse cubes remain unsorted and neighbor row order duplicates empty blocks and buckets survive exactly");
    const auto hash=retained.volume.contentHash();
    fixture.influences.clear(); fixture.buckets.fill(0);
    fixture.selection.volume.clear(); fixture.selection.rows.clear(); fixture.selection.source={};
    need(retained.valid() && retained.volume.contentHash()==hash && retained.rows.size()==3 &&
        retained.volume.influences()[1].neighbors==std::vector<std::int32_t>({2,1,2}),
        "selection owns all metadata and identities after its producer storage is cleared");

    auto absent=retained;
    ProbeSourceIdentityState updating; updating.assignSlot(42);
    absent.source.identity=updating.observe(absent.managerEpoch,properties());
    need(absent.valid() && !absent.matches(retained),
        "an actual updating source can be absent from the selected bank without inventing a UBO row");
}

void selectionRejectionAndMatching()
{
    Fixture fixture;
    const auto baseline=fixture.selection;
    for(unsigned field=0;field<20;++field)
    {
        auto invalid=baseline;
        switch(field)
        {
        case 0: invalid.frame=0; break;
        case 1: invalid.revision=0; break;
        case 2: invalid.revision=invalidCompletion; break;
        case 3: invalid.managerEpoch=0; break;
        case 4: ++invalid.source.frame; break;
        case 5: ++invalid.source.identity.managerEpoch; break;
        case 6: invalid.volume.clear(); break;
        case 7: invalid.rows.clear(); break;
        case 8: invalid.rows.pop_back(); break;
        case 9: invalid.rows.push_back(invalid.rows.back()); break;
        case 10: invalid.rows[1].cubeIndex=8; break;
        case 11: ++invalid.rows[2].managerEpoch; break;
        case 12: invalid.rows[2].propertyRevision=0; break;
        case 13: invalid.rows[2].sourceSerial=invalid.rows[1].sourceSerial; break;
        case 14: invalid.view[7]=std::numeric_limits<float>::quiet_NaN(); break;
        case 15: invalid.source.nearClip=0; break;
        case 16: ++invalid.source.identity.propertyRevision; break;
        case 17: ++invalid.source.identity.slotRevision; break;
        case 18: ++invalid.source.identity.sourceSerial; break;
        case 19: invalid.source.identity.cubeIndex=42; break;
        }
        need(!invalid.valid() && !baseline.matches(invalid) && !invalid.matches(baseline),
            "invalid observation identity epoch context row association or camera data rejects symmetrically");
    }
    for(unsigned field=0;field<2;++field)
    {
        auto invalid=baseline;
        const Id frame=baseline.frame+(field==0 ? 1 : 0);
        const Id revision=baseline.revision+(field==1 ? 1 : 0);
        need(invalid.volume.capture(frame,revision,8801,258,fixture.influences,fixture.buckets)==
            WaterProbeVolumeCheck::Ready && !invalid.valid(),
            "volume frame and revision must exactly match their enclosing selection observation");
    }
    {
        auto duplicate=baseline; auto data=fixture.influences;
        duplicate.rows[2].cubeIndex=9; data[2].index[0]=9;
        need(duplicate.volume.capture(duplicate.frame,duplicate.revision,8801,258,data,fixture.buckets)==
            WaterProbeVolumeCheck::Ready && !duplicate.valid(),
            "two valid row identities cannot claim the same manager cube assignment");
        auto reordered=baseline;
        std::swap(reordered.rows[0],reordered.rows[1]); std::swap(data[0],data[1]);
        data[2].index[0]=3;
        need(reordered.volume.capture(reordered.frame,reordered.revision,8801,258,data,fixture.buckets)==
            WaterProbeVolumeCheck::Ready && !reordered.valid(),
            "a locally consistent permutation still requires the actual default row first");
    }

    for(unsigned field=0;field<20;++field)
    {
        auto changed=baseline;
        auto data=fixture.influences; auto buckets=fixture.buckets;
        switch(field)
        {
        case 0: changed.source.face=1; break;
        case 1: changed.source.phase=ReflectionProbeSourcePhase::Bounce; break;
        case 2: changed.source.resetFade=.5f; break;
        case 3: changed.source.nearClip=.2f; break;
        case 4: changed.source.baseAmbiance=.5f; break;
        case 5: changed.source.origin[0]+=.5f; break;
        case 6: changed.source.sourceExtent.width=256; break;
        case 7: changed.source.resolution=64; break;
        case 8: changed.view[12]+=.25f; break;
        case 9: ++changed.rows[2].propertyRevision; break;
        case 10: ++changed.rows[2].slotRevision; break;
        case 11: data[1].box[12]+=.25f; break;
        case 12: data[2].sphere[0]+=.25f; break;
        case 13: data[1].parameters[2]+=.25f; break;
        case 14: data[1].index[3]=2; break;
        case 15: data[1].index[1]=8; break;
        case 16: data[1].neighbors={1,2,2}; break;
        case 17: buckets[73]=2; break;
        case 18: std::swap(changed.rows[1],changed.rows[2]); std::swap(data[1],data[2]); break;
        case 19:
        {
            ProbeSourceIdentityState replacement; replacement.assignSlot(3);
            changed.rows[2]=replacement.observe(changed.managerEpoch,properties());
            break;
        }
        }
        need(changed.volume.capture(changed.frame,changed.revision,8801,258,data,buckets)==
            WaterProbeVolumeCheck::Ready && changed.valid() &&
            !changed.matches(baseline) && !baseline.matches(changed),
            "every changed source camera identity or exact selection payload refuses an old selection join");
    }
    for(unsigned field=0;field<3;++field)
    {
        auto changed=baseline;
        if(field==0) { ++changed.frame; changed.source.frame=changed.frame; }
        else if(field==1) ++changed.revision;
        else
        {
            ++changed.managerEpoch; changed.source.identity.managerEpoch=changed.managerEpoch;
            for(auto& row:changed.rows) row.managerEpoch=changed.managerEpoch;
        }
        fixture.repack(changed);
        need(changed.valid() && !changed.matches(baseline),
            "internally coherent new frame selection revision or manager epoch cannot match an earlier witness");
    }
}

void revokedSelection()
{
    Fixture fixture;
    ProbeSourceIdentityState state; state.assignSlot(9);
    const auto original=properties();
    fixture.selection.rows[1]=state.observe(fixture.selection.managerEpoch,original);
    fixture.selection.source.identity=fixture.selection.rows[1];
    const auto captured=fixture.selection;
    need(captured.valid(),"captured selection observes a currently assigned source");
    state.releaseSlot();
    auto current=captured;
    current.rows[1]=state.observe(current.managerEpoch,original);
    current.source.identity=current.rows[1];
    need(!current.valid() && !captured.matches(current) && captured.valid(),
        "revoked live assignment cannot reauthorize immutable metadata retained by an earlier capture");
    state.assignSlot(9);
    current.rows[1]=state.observe(current.managerEpoch,original);
    current.source.identity=current.rows[1];
    need(current.valid() && !captured.matches(current) && current.rows[1].cubeIndex==captured.rows[1].cubeIndex,
        "same-slot reassignment rejects the old capture even when its row and cube are unchanged");
    const auto reassigned=current;
    auto edited=original; edited.dynamic=true;
    current.rows[1]=state.observe(current.managerEpoch,edited);
    current.source.identity=current.rows[1];
    need(current.valid() && !reassigned.matches(current) && !captured.matches(current),
        "an effective source policy edit revokes both prior source selection joins");
}
}

int main()
{
    try
    {
        sourceLifetimes(); propertyRevisions(); slotAssignments(); contexts();
        selectionOwnership(); selectionRejectionAndMatching(); revokedSelection();
        std::cout<<"[PASS] Portable probe source identity/selection checks="<<checks
            <<" devices=0 GLContexts=0\n";
        return 0;
    }
    catch(const std::exception& error)
    {
        std::cerr<<"[FAIL] "<<error.what()<<'\n';
        return 1;
    }
}
