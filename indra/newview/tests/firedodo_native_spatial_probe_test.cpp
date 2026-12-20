// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_spatial_probe.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace
{
using namespace firedodo_native;
unsigned checks=0;
void need(bool condition,const char* message)
{
    if(!condition) throw std::runtime_error(message);
    ++checks;
}
WaterProbeInfluence sphere(std::int32_t cube,std::int32_t priority=0)
{
    WaterProbeInfluence result;
    result.sphere={{float(cube),2,-3,4}};
    result.parameters={{.5f,2,.75f,-7}};
    result.index={{cube,-1,0,priority}};
    return result;
}
struct Fixture
{
    std::vector<WaterProbeInfluence> influences{sphere(0),sphere(9,1),sphere(3),sphere(9,-2)};
    std::array<std::int32_t,256> buckets{};
    std::array<float,9> environment{{0,1,0,-1,0,0,0,0,1}};
    Fixture()
    {
        buckets.fill(1);
        for(std::size_t lane=0;lane<influences.back().box.size();++lane)
            influences.back().box[lane]=static_cast<float>(lane)+.25f;
    }
    WaterProbeVolumeSnapshot volume(Id frame=701,Id revision=3,std::uint32_t capacity=256) const
    {
        WaterProbeVolumeSnapshot result;
        need(result.capture(frame,revision,8801,capacity,influences,buckets)==WaterProbeVolumeCheck::Ready,
            "fixture owns valid independent volume metadata");
        return result;
    }
    SpatialProbeVolumeSnapshot capture() const
    {
        SpatialProbeVolumeSnapshot result;
        need(result.capture(701,3,2,volume(),environment)==SpatialProbeCheck::Ready,
            "fixture captures portable spatial selector without image data");
        return result;
    }
};
template<class T>
T load(const SpatialProbeVolumeSnapshot& source,std::size_t offset)
{
    need(offset<=source.volumeBytes().size() && sizeof(T)<=source.volumeBytes().size()-offset,
        "raw metadata inspection stays inside owned byte buffer");
    T result{}; std::memcpy(&result,source.volumeBytes().data()+offset,sizeof(result)); return result;
}
std::array<std::int32_t,4> identity(const SpatialProbeVolumeSnapshot& source,std::size_t row)
{
    return load<std::array<std::int32_t,4>>(source,SpatialProbeVolumeSnapshot::indexOffset+row*16);
}
void ownershipAndLayout()
{
    Fixture fixture; const auto sourceVolume=fixture.volume(); auto packet=fixture.capture();
    need(packet.ready() && packet.validFor(701) && !packet.validFor(702) &&
        packet.frame()==701 && packet.revision()==3 && packet.probeLevel()==2,
        "portable selector retains exact frame revision and active level");
    need(packet.volume().contentHash()==sourceVolume.contentHash() &&
        packet.environmentTransform()==fixture.environment &&
        packet.cubeIndices()==std::vector<std::uint32_t>({0,9,3}),
        "first occurrence order preserves sparse identities and repeated cube aliases");
    need(packet.volumeBytes().size()==46096 && SpatialProbeVolumeSnapshot::byteSize==46096,
        "raw selector retains existing shader ABI byte size");
    need(identity(packet,0)==std::array<std::int32_t,4>({0,-1,0,0}) &&
        identity(packet,1)==std::array<std::int32_t,4>({1,-1,0,1}) &&
        identity(packet,2)==std::array<std::int32_t,4>({2,-1,0,0}) &&
        identity(packet,3)==std::array<std::int32_t,4>({1,-1,0,-2}),
        "raw identities compact cubes once while preserving influence rows and signed priorities");
    for(std::size_t row=0;row<fixture.influences.size();++row)
    {
        need(load<std::array<float,16>>(packet,SpatialProbeVolumeSnapshot::boxOffset+row*64)==fixture.influences[row].box &&
            load<std::array<float,4>>(packet,SpatialProbeVolumeSnapshot::sphereOffset+row*16)==fixture.influences[row].sphere &&
            load<std::array<float,4>>(packet,SpatialProbeVolumeSnapshot::parameterOffset+row*16)==fixture.influences[row].parameters,
            "box columns spheres and scale parameters copy exactly into fixed ABI rows");
    }
    need(load<std::array<std::int32_t,256>>(packet,SpatialProbeVolumeSnapshot::bucketOffset)==fixture.buckets &&
        load<std::array<std::int32_t,4>>(packet,SpatialProbeVolumeSnapshot::countOffset)==
            std::array<std::int32_t,4>({4,2,3,0}),
        "raw buckets and counts retain source rows level and compact cube count");
    need(load<std::uint32_t>(packet,SpatialProbeVolumeSnapshot::boxOffset+4*64)==0 &&
        load<std::uint32_t>(packet,SpatialProbeVolumeSnapshot::neighborOffset)==0,
        "unused rows and neighbor bytes are initialized to zero");
    const auto originalBytes=packet.volumeBytes(); const auto originalHash=packet.volume().contentHash();
    const auto retained=packet; packet.clear(); fixture.influences.clear();
    need(!packet.ready() && !packet.validFor(701) && packet.frame()==0 && packet.revision()==0 &&
        packet.probeLevel()==0 && packet.cubeIndices().empty() && packet.volumeBytes().empty(),
        "clear removes every ready identity mapping and packed metadata");
    need(retained.ready() && retained.volumeBytes()==originalBytes && retained.volume().contentHash()==originalHash,
        "independent copied selector survives source and caller destruction");
}
void neighborsAndAliases()
{
    Fixture fixture;
    fixture.influences[1].index[1]=7; fixture.influences[1].index[2]=3;
    fixture.influences[1].neighbors={3,1,3};
    fixture.influences[2].index[1]=15; fixture.influences[2].index[2]=1;
    fixture.influences[2].neighbors={0};
    fixture.influences[3].index[1]=63; // Nonnegative empty block must keep its break semantics.
    const auto packet=fixture.capture();
    need(identity(packet,1)==std::array<std::int32_t,4>({1,0,3,1}) &&
        identity(packet,2)==std::array<std::int32_t,4>({2,1,1,0}) &&
        identity(packet,3)==std::array<std::int32_t,4>({1,0,0,-2}),
        "neighbor block addresses compact with four-entry alignment and preserve empty-block sentinel semantics");
    need(load<std::array<std::int32_t,8>>(packet,SpatialProbeVolumeSnapshot::neighborOffset)==
        std::array<std::int32_t,8>({3,1,3,0,0,0,0,0}),
        "neighbors retain influence-row identities order duplicates and zero padding without cube remapping");
    need(packet.volume().influences()[1].index[1]==7 &&
        packet.volume().influences()[1].neighbors==std::vector<std::int32_t>({3,1,3}),
        "packing does not rewrite original owned source metadata");
    fixture.influences[2].index[0]=0;
    fixture.influences[3].index[0]=255;
    auto changed=fixture.capture();
    need(changed.cubeIndices()==std::vector<std::uint32_t>({0,9,255}) &&
        identity(changed,2)[0]==0 && identity(changed,3)[0]==2,
        "default aliases and highest valid cube identity remain distinct from influence indices");
}
void rejectionAndReuse()
{
    Fixture fixture; const auto stable=fixture.capture();
    for(unsigned kind=0;kind<11;++kind)
    {
        auto packet=stable; auto volume=fixture.volume(); auto environment=fixture.environment;
        Id frame=701,revision=3; std::uint32_t level=2;
        SpatialProbeCheck expected=SpatialProbeCheck::InvalidIdentity;
        if(kind==0) frame=0;
        else if(kind==1) revision=0;
        else if(kind==2) volume.clear();
        else if(kind==3) volume=fixture.volume(702);
        else if(kind==4) volume=fixture.volume(701,4);
        else
        {
            expected=SpatialProbeCheck::InvalidData;
            if(kind==5) level=0;
            else if(kind==6) level=4;
            else if(kind==7) environment[3]=std::numeric_limits<float>::quiet_NaN();
            else if(kind==8) environment[8]=std::numeric_limits<float>::infinity();
            else
            {
                Fixture bad=fixture;
                if(kind==9) bad.influences[0].index[0]=3;
                else bad.influences[0].index[3]=1;
                volume=bad.volume();
            }
        }
        need(packet.capture(frame,revision,level,std::move(volume),environment)==expected &&
            !packet.ready() && packet.frame()==0 && packet.revision()==0 &&
            packet.volumeBytes().empty() && packet.cubeIndices().empty(),
            "invalid identity default level or transform atomically clears previously ready selector");
        need(packet.capture(701,3,2,fixture.volume())==SpatialProbeCheck::Ready && packet.ready(),
            "same selector can capture a corrected packet after rejection");
    }
    Fixture invalidPriority=fixture;
    invalidPriority.influences[1].index[3]=std::numeric_limits<std::int32_t>::min();
    auto packet=stable;
    need(packet.capture(701,3,2,invalidPriority.volume())==SpatialProbeCheck::InvalidData && !packet.ready(),
        "INT_MIN signed priority rejects before shader abs overflow");
    for(std::uint32_t level:{1u,2u,3u})
        need(packet.capture(701,3,level,fixture.volume())==SpatialProbeCheck::Ready && packet.probeLevel()==level,
            "all three ordinary active levels are metadata-valid");
    fixture.influences={sphere(0)}; fixture.buckets.fill(1);
    need(packet.capture(701,3,1,fixture.volume(701,3,1))==SpatialProbeCheck::Ready &&
        packet.cubeIndices()==std::vector<std::uint32_t>({0}) &&
        load<std::array<std::int32_t,4>>(packet,SpatialProbeVolumeSnapshot::countOffset)==
            std::array<std::int32_t,4>({1,1,1,0}),
        "observed default-only volume is valid without fake local images or elements");
    fixture=Fixture{}; std::swap(fixture.influences[1],fixture.influences[2]);
    need(packet.capture(702,4,3,fixture.volume(702,4),fixture.environment)==SpatialProbeCheck::Ready &&
        packet.validFor(702) && !packet.validFor(701) && packet.revision()==4 &&
        packet.cubeIndices()==std::vector<std::uint32_t>({0,3,9}),
        "packet reuse rebuilds mapping and identity after camera frame and influence order changes");
}
void limits()
{
    Fixture fixture; fixture.influences.assign(256,sphere(255,1));
    fixture.influences[0]=sphere(0); fixture.buckets.fill(256);
    auto packet=fixture.capture();
    need(packet.volume().influences().size()==256 &&
        packet.cubeIndices()==std::vector<std::uint32_t>({0,255}) &&
        identity(packet,255)[0]==1,
        "maximum influence count does not confuse repeated cube aliases with unique cube count");
    for(std::size_t row=1;row<=64;++row)
    {
        auto& influence=fixture.influences[row];
        influence.index[1]=0; influence.index[2]=64; influence.neighbors.assign(64,255);
    }
    need(packet.capture(701,3,2,fixture.volume())==SpatialProbeCheck::Ready &&
        identity(packet,64)[1]==1008 &&
        load<std::int32_t>(packet,SpatialProbeVolumeSnapshot::neighborOffset+4095*4)==255,
        "exact 4096 packed neighbor boundary preserves final influence identity");
    fixture.influences[65].index[1]=0; fixture.influences[65].index[2]=1;
    fixture.influences[65].neighbors={255};
    need(packet.capture(701,3,2,fixture.volume())==SpatialProbeCheck::Limit &&
        !packet.ready() && packet.volumeBytes().empty(),
        "padded aggregate neighbor overflow rejects the complete packet without partial metadata");
    fixture.influences.assign(256,sphere(1)); fixture.influences[0]=sphere(0);
    for(std::size_t row=1;row<fixture.influences.size();++row)
        fixture.influences[row].index[0]=static_cast<std::int32_t>(256-row);
    packet=fixture.capture();
    need(packet.cubeIndices().size()==256 && packet.cubeIndices()[1]==255 &&
        packet.cubeIndices().back()==1 && identity(packet,255)[0]==255,
        "all supported unique influences retain first-seen order without sorting or truncation");
}
}

int main()
{
    try
    {
        ownershipAndLayout(); neighborsAndAliases(); rejectionAndReuse(); limits();
        std::cout<<"[PASS] Portable spatial probe volume ownership/remap/ABI checks="<<checks<<'\n';
        return 0;
    }
    catch(const std::exception& error)
    {
        std::cerr<<"[FAIL] "<<error.what()<<'\n'; return 1;
    }
}
