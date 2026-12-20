// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include "../firedodo_native_water.h"

using namespace firedodo_native;
static void require(bool condition,const std::string& message)
{
    if(!condition) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}

struct Inputs
{
    Id frame=581,revision=37;
    std::array<Extent,4> extents{{{8,4},{16,8},{32,16},{64,32}}};
    std::array<std::array<float,16>,4> matrices{};
    std::array<float,4> clip{{8,32,96,256}};
    std::array<float,3> sun{{.4f,-.3f,.8f}},moon{{-.2f,.7f,-.4f}};
    std::array<float,2> resolution{{64,32}};
    float bias=-.0007f,offset=.014f,penumbra=1.3f;
    bool sunUp=true,contact=true,replace=false;
    std::array<float,16> projection{{1.7f,.1f,0,0,0,1.4f,.2f,0,0,0,-1.04f,-.21f,0,0,-1,0}};
    std::array<float,16> inverse{{.59f,0,.04f,0,0,.71f,0,0,0,0,0,-1,0,0,-4.76f,4.95f}};
    Inputs()
    {
        for(unsigned cascade=0;cascade<4;++cascade)
            matrices[cascade]={{.2f+float(cascade)*.03f,.01f,0,.47f,0,.15f,.02f,.49f,
                .04f,0,.08f,float(cascade)*.13f,0,0,0,1}};
    }
    WaterShadowCheck capture(WaterShadowSnapshot& output) const
    {
        return output.captureParameters(frame,revision,extents,matrices,clip,sun,moon,resolution,
            bias,offset,sunUp,contact,replace,penumbra,projection,inverse);
    }
    std::array<WaterShadowCascade,4> images(unsigned side=2) const
    {
        std::array<WaterShadowCascade,4> result{};
        for(unsigned cascade=0;cascade<4;++cascade)
        {
            result[cascade].width=result[cascade].height=side;
            result[cascade].depth.assign(side*side,.1f+float(cascade)*.2f);
        }
        return result;
    }
    WaterShadowCheck captureImages(WaterShadowSnapshot& output,std::array<WaterShadowCascade,4> cascades) const
    {
        return output.capture(frame,revision,std::move(cascades),matrices,clip,sun,moon,resolution,
            bias,offset,sunUp,contact,replace,penumbra,projection,inverse);
    }
};

static bool empty(const WaterShadowSnapshot& value)
{
    if(value.ready()||value.hasDepth()||value.frame()||value.revision()||value.valueCount()) return false;
    for(const auto& cascade:value.cascades()) if(cascade.width||cascade.height||!cascade.depth.empty()) return false;
    return value.matrices()==std::array<std::array<float,16>,4>{}&&value.clip()==std::array<float,4>{}&&
        value.projection()==std::array<float,16>{}&&value.inverseProjection()==std::array<float,16>{}&&
        !value.sunUp()&&!value.contactShadows()&&!value.replaceShadows();
}

// Independent implementation of the existing image-mode hash serialization.
// New parameter-only admission must not change historical diagnostic hashes.
static std::uint64_t legacyHash(const Inputs& source,const std::array<WaterShadowCascade,4>& cascades)
{
    std::uint64_t hash=1469598103934665603ull;
    const auto bytes=[&](const void* data,std::size_t count)
    {
        const auto* values=static_cast<const std::uint8_t*>(data);
        for(std::size_t index=0;index<count;++index) { hash^=values[index]; hash*=1099511628211ull; }
    };
    bytes(&source.frame,sizeof(source.frame)); bytes(&source.revision,sizeof(source.revision));
    for(const auto& cascade:cascades)
    {
        bytes(&cascade.width,sizeof(cascade.width)); bytes(&cascade.height,sizeof(cascade.height));
        bytes(cascade.depth.data(),cascade.depth.size()*sizeof(float));
    }
    bytes(source.matrices.data(),sizeof(source.matrices)); bytes(source.clip.data(),sizeof(source.clip));
    bytes(source.sun.data(),sizeof(source.sun)); bytes(source.moon.data(),sizeof(source.moon));
    bytes(source.resolution.data(),sizeof(source.resolution)); bytes(&source.bias,sizeof(source.bias));
    bytes(&source.offset,sizeof(source.offset)); bytes(&source.penumbra,sizeof(source.penumbra));
    bytes(source.projection.data(),sizeof(source.projection)); bytes(source.inverse.data(),sizeof(source.inverse));
    bytes(&source.sunUp,sizeof(source.sunUp)); bytes(&source.contact,sizeof(source.contact)); bytes(&source.replace,sizeof(source.replace));
    return hash;
}

int main()
{
    Inputs input; WaterShadowSnapshot packet;
    require(empty(packet),"new shadow packet has no parameter or depth publication");
    require(input.capture(packet)==WaterShadowCheck::Ready&&packet.ready()&&!packet.hasDepth()&&
        packet.valueCount()==0&&packet.frame()==input.frame&&packet.revision()==input.revision,
        "parameter-only packet is ready without imported shadow pixels");
    for(unsigned cascade=0;cascade<4;++cascade)
        require(packet.cascades()[cascade].width==input.extents[cascade].width&&
            packet.cascades()[cascade].height==input.extents[cascade].height&&packet.cascades()[cascade].depth.empty(),
            "each actual cascade extent is owned without allocating its depth plane");
    require(packet.matrices()==input.matrices&&packet.clip()==input.clip&&packet.sunDirection()==input.sun&&
        packet.moonDirection()==input.moon&&packet.resolution()==input.resolution&&packet.bias()==input.bias&&
        packet.offset()==input.offset&&packet.penumbra()==input.penumbra&&packet.sunUp()==input.sunUp&&
        packet.contactShadows()==input.contact&&packet.replaceShadows()==input.replace&&
        packet.projection()==input.projection&&packet.inverseProjection()==input.inverse,
        "noncommutative matrices, signed bias and actual controls preserved exactly without invented transforms");
    const auto hash=packet.contentHash(); const auto owned=packet;
    input.matrices[2][7]=99; input.extents[3]={1,1}; input.clip[1]=41; input.projection[10]=-.5f;
    require(packet.contentHash()==hash&&packet.matrices()==owned.matrices()&&
        packet.cascades()[3].width==64&&packet.clip()==owned.clip()&&packet.projection()==owned.projection(),
        "caller mutations cannot change owned parameter-only packet");
    input=Inputs(); unsigned atomicFailures=0;
    const auto invalid=[&](const Inputs& candidate,WaterShadowCheck expected,const std::string& name)
    {
        require(input.capture(packet)==WaterShadowCheck::Ready,"valid packet before failure: "+name);
        require(candidate.capture(packet)==expected&&empty(packet),"parameter failure clears previous state atomically: "+name);
        ++atomicFailures;
    };
    auto bad=input; bad.frame=0; invalid(bad,WaterShadowCheck::InvalidIdentity,"zero frame");
    bad=input; bad.revision=0; invalid(bad,WaterShadowCheck::InvalidIdentity,"zero revision");
    for(unsigned cascade=0;cascade<4;++cascade)
    {
        bad=input; bad.extents[cascade].width=0; invalid(bad,WaterShadowCheck::Limit,"zero width");
        bad=input; bad.extents[cascade].height=0; invalid(bad,WaterShadowCheck::Limit,"zero height");
        bad=input; bad.extents[cascade].width=WaterShadowSnapshot::maxDimension+1; invalid(bad,WaterShadowCheck::Limit,"width bound");
        bad=input; bad.extents[cascade].height=std::numeric_limits<std::uint32_t>::max(); invalid(bad,WaterShadowCheck::Limit,"height overflow bound");
        for(unsigned lane=0;lane<16;++lane)
        {
            bad=input; bad.matrices[cascade][lane]=std::numeric_limits<float>::quiet_NaN();
            invalid(bad,WaterShadowCheck::InvalidData,"cascade matrix lane");
        }
    }
    const float infinity=std::numeric_limits<float>::infinity();
    for(unsigned lane=0;lane<4;++lane)
    { bad=input; bad.clip[lane]=infinity; invalid(bad,WaterShadowCheck::InvalidData,"clip lane"); }
    for(unsigned lane=0;lane<3;++lane)
    {
        bad=input; bad.sun[lane]=infinity; invalid(bad,WaterShadowCheck::InvalidData,"sun direction lane");
        bad=input; bad.moon[lane]=-infinity; invalid(bad,WaterShadowCheck::InvalidData,"moon direction lane");
    }
    for(unsigned lane=0;lane<2;++lane)
    {
        bad=input; bad.resolution[lane]=infinity; invalid(bad,WaterShadowCheck::InvalidData,"nonfinite resolution");
        bad=input; bad.resolution[lane]=0; invalid(bad,WaterShadowCheck::InvalidData,"zero resolution");
        bad=input; bad.resolution[lane]=-1; invalid(bad,WaterShadowCheck::InvalidData,"negative resolution");
    }
    for(unsigned lane=0;lane<16;++lane)
    {
        bad=input; bad.projection[lane]=infinity; invalid(bad,WaterShadowCheck::InvalidData,"projection lane");
        bad=input; bad.inverse[lane]=-infinity; invalid(bad,WaterShadowCheck::InvalidData,"inverse projection lane");
    }
    bad=input; bad.bias=infinity; invalid(bad,WaterShadowCheck::InvalidData,"bias");
    bad=input; bad.offset=std::numeric_limits<float>::quiet_NaN(); invalid(bad,WaterShadowCheck::InvalidData,"offset");
    bad=input; bad.penumbra=infinity; invalid(bad,WaterShadowCheck::InvalidData,"penumbra finite");
    bad=input; bad.penumbra=-.1f; invalid(bad,WaterShadowCheck::InvalidData,"penumbra negative");
    bad=input; for(auto& extent:bad.extents) extent={WaterShadowSnapshot::maxDimension,WaterShadowSnapshot::maxDimension};
    require(bad.capture(packet)==WaterShadowCheck::Ready&&packet.valueCount()==0&&!packet.hasDepth(),
        "maximum four-cascade metadata capture does not allocate a 256MiB imported depth image");
    require(input.capture(packet)==WaterShadowCheck::Ready,"valid retry after invalid parameters");
    for(unsigned field=0;field<10;++field)
    {
        auto changed=input;
        switch(field)
        {
        case 0: ++changed.frame; break; case 1: ++changed.revision; break;
        case 2: ++changed.extents[3].width; break; case 3: changed.matrices[3][9]+=.1f; break;
        case 4: changed.clip[2]+=1; break; case 5: changed.projection[7]+=.02f; break;
        case 6: changed.inverse[2]+=.03f; break; case 7: changed.sunUp=!changed.sunUp; break;
        case 8: changed.contact=!changed.contact; break; case 9: changed.replace=!changed.replace; break;
        }
        require(changed.capture(packet)==WaterShadowCheck::Ready&&packet.contentHash()!=hash,
            "current identities, last cascade and matrices/control mode contribute to owned hash");
    }
    auto images=input.images();
    require(input.captureImages(packet,images)==WaterShadowCheck::Ready&&packet.ready()&&packet.hasDepth()&&
        packet.valueCount()==16&&packet.contentHash()==legacyHash(input,images),
        "historical imported-depth mode and its exact diagnostic hash remain compatible");
    const auto imageHash=packet.contentHash(); images[3].depth[2]=.99f;
    require(packet.contentHash()==imageHash&&packet.cascades()[3].depth[2]!=.99f,"imported images stay deep-owned");
    require(input.capture(packet)==WaterShadowCheck::Ready&&packet.ready()&&!packet.hasDepth()&&packet.valueCount()==0&&
        packet.contentHash()==hash,"switching imported mode to parameter-only clears every stale depth plane");
    images=input.images(); images[3].depth[2]=1.2f;
    require(input.captureImages(packet,images)==WaterShadowCheck::InvalidData&&empty(packet),
        "failed imported image admission also clears prior parameter-only readiness");
    require(input.capture(packet)==WaterShadowCheck::Ready,"parameter-only valid retry after malformed imported image");
    packet.clear(); require(empty(packet),"explicit clear removes parameter-only readiness");
    std::cout<<"[PASS] Water shadow parameters: no depth images, exact owned matrices/controls/extents, "<<atomicFailures
        <<" atomic invalid cases, identity/hash changes, maximum metadata-only extents, legacy image/hash compatibility and mode replacement"<<std::endl;
    return 0;
}
