// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_native_impostor_raster.h"
#include "../firedodo_native_impostor_sampling.h"
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace impostor_raster_test
{
using namespace firedodo_native;
static unsigned checks=0;
static void require(bool condition,const char* label)
{ ++checks; if(!condition) throw std::runtime_error(label); }
static constexpr std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
static std::uint32_t bits(float value)
{ std::uint32_t result=0; std::memcpy(&result,&value,sizeof(result)); return result; }
static float scalar(std::uint32_t value)
{ float result=0; std::memcpy(&result,&value,sizeof(result)); return result; }

struct Fixture
{
    std::array<AvatarVertex,3> vertices{};
    std::array<std::uint32_t,3> indices{{2,0,1}};
    SkyTextureSnapshot texture;
    AvatarDrawState state;
    AvatarDrawMatrices pose;
    Fixture() {
        vertices[0].position={{-.5f,-.5f,.5f}};
        vertices[1].position={{.5f,-.5f,.5f}};
        vertices[2].position={{0,.5f,.5f}};
        for(unsigned at=0;at<vertices.size();++at) {
            vertices[at].normal={{0,0,1}}; vertices[at].uv={{static_cast<float>(at)*.25f,scalar(1)}};
            vertices[at].weight=1.5f;
        }
        texture.resource=701; texture.revision=2;
        texture.mips.push_back({1,1,{40,100,200,255}});
        state.scope=AvatarDrawScope::ImpostorGeneration;
        pose.modelViewProjection=identity;
        pose.sourceProjectionGLZ={{0,0,2,-1}};
        pose.hasSourceProjectionGLZ=true; pose.sourceRasterSubpixelBits=8;
        pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    }
    AvatarDrawSource draw(Id resource=702) const {
        AvatarDrawSource result;
        result.resource=resource; result.revision=3;
        result.vertices=vertices.data(); result.vertexCount=vertices.size();
        result.indices=indices.data(); result.indexCount=indices.size();
        result.texture=&texture; result.state=state; result.body=pose.body;
        return result;
    }
    void body(bool cloth=false) {
        pose.body=true; pose.cloth=cloth;
        for(unsigned joint=0;joint<15;++joint) {
            pose.palette[joint]={{1,0,0,0}};
            pose.palette[joint+15]={{0,1,0,0}};
            pose.palette[joint+30]={{0,0,1,0}};
        }
        if(cloth) {
            pose.wind={{.05f,.03f,0,.02f}}; pose.sine={{1,2,3,.1f}}; pose.gravity={{0,0,-.01f,0}};
            for(auto& vertex:vertices) vertex.clothing={{.01f,.01f,0,.1f}};
        }
    }
};
static AvatarSnapshot capture(const std::vector<Fixture>& fixtures)
{
    std::vector<AvatarDrawSource> draws;
    for(std::size_t at=0;at<fixtures.size();++at) draws.push_back(fixtures[at].draw(702+at));
    AvatarSnapshot result;
    require(result.capture({801,1,802,1},draws.data(),draws.size())==GrassCheck::Ready,
        "fixture captures original independently indexed immutable avatar draws");
    return result;
}
static AvatarFrameView view(const std::vector<Fixture>& fixtures,std::uint32_t width=512,std::uint32_t height=512)
{
    AvatarFrameView result; result.width=width; result.height=height;
    for(const auto& input:fixtures) result.matrices.push_back(input.pose);
    return result;
}
static float admit(const Fixture& fixture,std::uint32_t width=512,std::uint32_t height=512)
{ return impostorAvatarRasterViewport(capture({fixture}),view({fixture},width,height)); }

static void packing()
{
    static_assert(sizeof(float)==4 && std::numeric_limits<float>::is_iec559,"test requires IEEE754 binary32");
    for(std::uint32_t height=1;height<=512;++height) for(std::uint32_t width=1;width<=512;++width) {
        const auto packed=packImpostorAvatarRasterViewport(width,height);
        std::uint32_t decodedWidth=0,decodedHeight=0;
        const auto expected=width | (height<<10);
        require(static_cast<std::uint32_t>(packed)==expected && packed==static_cast<float>(expected) &&
            bits(packed)==bits(static_cast<float>(expected)) &&
            decodeImpostorAvatarRasterViewport(packed,decodedWidth,decodedHeight) &&
            decodedWidth==width && decodedHeight==height,
            "every 1..512 rectangular viewport is an exact unique integer float round trip");
    }
    for(const auto width:{0u,513u,1024u,UINT32_MAX}) for(const auto height:{0u,1u,512u,513u,UINT32_MAX})
        require(packImpostorAvatarRasterViewport(width,height)==0,
            "packing refuses zero/overflow widths before any shift or conversion");
    for(const auto height:{0u,513u,1024u,UINT32_MAX})
        require(packImpostorAvatarRasterViewport(1,height)==0,"packing refuses zero/overflow heights");
    for(float malformed:{0.f,-0.f,-1.f,.5f,1024.f,1025.5f,1537.f,static_cast<float>(513u | (1u<<10)),
        static_cast<float>(1u | (513u<<10)),static_cast<float>(UINT32_MAX),
        std::numeric_limits<float>::infinity(),-std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::quiet_NaN(),scalar(1)}) {
        std::uint32_t width=7,height=9;
        require(!decodeImpostorAvatarRasterViewport(malformed,width,height) && !width && !height,
            "decode refuses malformed reserved values and clears outputs without stale extents");
    }
    const auto packed=packImpostorAvatarRasterViewport(512,512);
    for(float malformed:{std::nextafter(packed,0.f),std::nextafter(packed,std::numeric_limits<float>::infinity())}) {
        std::uint32_t width=0,height=0;
        require(!decodeImpostorAvatarRasterViewport(malformed,width,height),
            "adjacent binary32 values cannot silently round into the reserved viewport integer");
    }
}

static void eligibility()
{
    Fixture rigid;
    const auto packet=capture({rigid}); const auto frame=view({rigid});
    const auto authoredVertices=rigid.vertices; const auto authoredIndices=rigid.indices;
    const auto packetVertices=packet.vertices(); const auto packetIndices=packet.indices();
    const auto matrices=frame.matrices; const auto state=packet.states()[0];
    require(impostorAvatarRasterViewport(packet,frame)==packImpostorAvatarRasterViewport(512,512),
        "complete interior rigid source with original draw state is eligible");
    require(impostorAvatarRasterViewport(packet,view({rigid},256,128))==packImpostorAvatarRasterViewport(256,128),
        "asymmetric source viewport is packed without a 512-only policy");
    require(authoredIndices==rigid.indices && packetIndices==packet.indices() &&
        std::memcmp(authoredVertices.data(),rigid.vertices.data(),sizeof(authoredVertices))==0 &&
        std::memcmp(packetVertices.data(),packet.vertices().data(),packetVertices.size()*sizeof(AvatarVertex))==0 &&
        std::memcmp(matrices[0].modelViewProjection.data(),frame.matrices[0].modelViewProjection.data(),sizeof(identity))==0 &&
        sameAvatarDrawState(state,packet.states()[0]),
        "eligibility never changes authored/owned vertex bits, primitive order, state or projection");
    AvatarSnapshot empty;
    require(impostorAvatarRasterViewport(empty,frame)==0,"missing source disables adjustment rather than inventing an input");
    for(unsigned malformed=0;malformed<5;++malformed) {
        auto changed=frame;
        if(malformed==0) changed.width=0;
        else if(malformed==1) changed.height=513;
        else if(malformed==2) changed.matrices.clear();
        else if(malformed==3) changed.matrices[0].body=true;
        else changed.matrices[0].modelViewProjection[0]=std::numeric_limits<float>::quiet_NaN();
        require(impostorAvatarRasterViewport(packet,changed)==0,"unknown extent/pose/count disables source-only adjustment");
    }
    auto main=rigid; main.state.scope=AvatarDrawScope::MainOpaque;
    require(admit(main)==0,"ordinary main-scene draw never admits the impostor raster variant");
    require(impostorAvatarRasterViewport(capture({rigid,main}),view({rigid,main}))==0,
        "one main draw in a mixed packet disables adjustment for the entire original source");
    Fixture body; body.body(); Fixture cloth; cloth.body(true);
    require(admit(body)>0 && admit(cloth)>0,"finite interior skinned and active-cloth transformed positions admit");
    for(unsigned axis=0;axis<2;++axis) for(float direction:{-1.f,1.f}) {
        auto changed=rigid; changed.vertices[0].position[axis]=direction;
        require(admit(changed)==0,"clip XY boundary disables adjustment before hardware clipping");
        changed.vertices[0].position[axis]=direction*1.01f;
        require(admit(changed)==0,"outside XY source disables adjustment without input clamping");
        changed.vertices[0].position[axis]=direction*(1.f-1.f/512.f);
        require(admit(changed)==0,"less than one full source pixel of XY guard band disables adjustment");
        changed.vertices[0].position[axis]=direction*(1.f-2.f/512.f);
        require(admit(changed)>0,"exactly one source pixel of original XY guard band is eligible");
    }
    for(float z:{0.f,1.f,-.01f,1.01f,1e-6f,1.f-1e-6f}) {
        auto changed=rigid; changed.vertices[0].position[2]=z;
        require(admit(changed)==0,"near/far clipping or insufficient relative Z guard band disables adjustment");
    }
    for(float w:{0.f,-1.f,scalar(0x80000000u)}) {
        auto changed=frame; changed.matrices[0].modelViewProjection[15]=w;
        require(impostorAvatarRasterViewport(packet,changed)==0,"zero/behind-camera W disables adjustment");
    }
    auto smallW=rigid;
    for(auto& vertex:smallW.vertices) for(auto& lane:vertex.position) lane*=1e-20f;
    auto smallView=view({smallW}); smallView.matrices[0].modelViewProjection[15]=1e-20f;
    smallView.matrices[0].sourceProjectionGLZ[3]=-1e-20f;
    require(impostorAvatarRasterViewport(capture({smallW}),smallView)>0,
        "positive finite small homogeneous W uses relative clip guards without an arbitrary world-space cutoff");
    auto nearZero=frame; nearZero.matrices[0].modelViewProjection[15]=1e-20f;
    require(impostorAvatarRasterViewport(packet,nearZero)==0,
        "near-zero W with unchanged geometry is outside clip bounds and safely disables adjustment");
    auto movedBody=body; movedBody.pose.palette[1][3]=2.f;
    require(admit(movedBody)==0,"guard checks transformed skinned position rather than authored local geometry only");
    auto collapsed=frame; collapsed.matrices[0].normalTransform={};
    require(impostorAvatarRasterViewport(packet,collapsed)==0,"undefined transformed normal disables optional adjustment");
    auto overflow=frame;
    overflow.matrices[0].modelViewProjection[0]=std::numeric_limits<float>::max();
    overflow.matrices[0].modelViewProjection[3]=std::numeric_limits<float>::max();
    require(impostorAvatarRasterViewport(packet,overflow)==0,"finite matrix with nonfinite projected result disables adjustment");
    // Fault injection acts only on a private fixture copy to verify the public
    // snapshot's strict per-draw ownership checks; production exposes const data.
    for(unsigned malformed=0;malformed<5;++malformed) {
        auto changed=packet;
        if(malformed==0) const_cast<std::vector<std::uint32_t>&>(changed.indices())[0]=3;
        else if(malformed==1) const_cast<std::vector<AvatarDraw>&>(changed.draws())[0].firstVertex=1;
        else if(malformed==2) const_cast<std::vector<AvatarDraw>&>(changed.draws())[0].firstIndex=1;
        else if(malformed==3) const_cast<std::vector<AvatarDraw>&>(changed.draws())[0].indexCount=2;
        else const_cast<std::vector<AvatarDrawState>&>(changed.states())[0].scope=static_cast<AvatarDrawScope>(99);
        require(impostorAvatarRasterViewport(changed,frame)==0,
            "malformed original index ranges/state disable adjustment without repairing immutable source geometry");
    }
    auto crossDraw=capture({rigid,rigid});
    const_cast<std::vector<std::uint32_t>&>(crossDraw.indices())[0]=3;
    require(impostorAvatarRasterViewport(crossDraw,view({rigid,rigid}))==0,
        "globally in-range index still refuses crossing its immutable original draw's owned vertex range");
    auto extraVertices=std::vector<AvatarVertex>(rigid.vertices.begin(),rigid.vertices.end());
    extraVertices.push_back(rigid.vertices[0]); extraVertices.back().position[0]=2;
    auto unindexed=rigid.draw(); unindexed.vertices=extraVertices.data(); unindexed.vertexCount=extraVertices.size();
    AvatarSnapshot unindexedSource;
    require(unindexedSource.capture({801,1,802,1},&unindexed,1)==GrassCheck::Ready &&
        impostorAvatarRasterViewport(unindexedSource,frame)==0,
        "guard checks every original captured vertex, including an unindexed vertex, without compacting the source");
    auto badIndex=rigid; badIndex.indices[0]=3;
    const auto invalid=badIndex.draw(); AvatarSnapshot refused;
    require(refused.capture({801,1,802,1},&invalid,1)==GrassCheck::InvalidData && !refused.ready(),
        "capture independently refuses out-of-range original indices without producing a ready source");
}

static void metadataAndConstants()
{
    Fixture source; const auto original=source.pose;
    require(original.valid() && validImpostorAvatarRasterProjection(original),
        "exact owned GL row forwards to all four original native clip-Z words");
    for(unsigned invalid=0;invalid<7;++invalid) {
        auto changed=source;
        if(invalid==0) changed.pose.hasSourceProjectionGLZ=false;
        else if(invalid==1) changed.pose.sourceRasterSubpixelBits=0;
        else if(invalid==2) changed.pose.sourceRasterSubpixelBits=7;
        else if(invalid==3) changed.pose.sourceRasterSubpixelBits=9;
        else if(invalid==4) changed.pose.sourceProjectionGLZ[0]=.01f;
        else if(invalid==5) changed.pose.sourceProjectionGLZ[2]=std::numeric_limits<float>::quiet_NaN();
        else changed.pose.modelViewProjection[8]=-0.f;
        require(!validImpostorAvatarRasterProjection(changed.pose) && admit(changed)==0,
            "missing/unknown/nonfinite/inconsistent or sign-bit-mismatched metadata disables only optional raster path");
        if(invalid!=5) require(changed.pose.valid(),"unknown source metadata does not narrow ordinary finite rendering admission");
    }
    auto absent=original; absent.hasSourceProjectionGLZ=false;
    absent.sourceProjectionGLZ[0]=std::numeric_limits<float>::quiet_NaN();
    require(absent.valid() && !validImpostorAvatarRasterProjection(absent),
        "absent metadata is ignored by ordinary pose validity rather than inventing a source row");
    auto nonfinite=original; nonfinite.sourceProjectionGLZ[0]=std::numeric_limits<float>::infinity();
    require(!nonfinite.valid(),"published nonfinite owned source row is invalid");
    const auto packet=capture({source}); const auto frame=view({source});
    require(impostorAvatarRasterViewport(packet.vertices(),packet.draws(),packet.states(),frame.matrices,
        packet.indices(),frame.width,frame.height)==impostorAvatarRasterViewport(packet,frame),
        "geometry-only witness overload recomputes identical policy from original indices and owned state");
    auto invalidIndices=packet.indices(); invalidIndices[0]=3;
    require(impostorAvatarRasterViewport(packet.vertices(),packet.draws(),packet.states(),frame.matrices,
        invalidIndices,frame.width,frame.height)==0,
        "independent geometry witness refuses a globally invalid original index");
    const auto packed=packImpostorAvatarRasterViewport(512,256);
    std::array<float,236> initial{}; for(std::size_t at=0;at<initial.size();++at) initial[at]=static_cast<float>(at)+.25f;
    auto enabled=initial; applyImpostorAvatarRasterConstants(original,packed,enabled);
    require(enabled[39]==packed&&std::equal(original.sourceProjectionGLZ.begin(),original.sourceProjectionGLZ.end(),enabled.begin()+8),
        "eligible source constants restore exact captured GL row for unchanged VS and signal separate GS");
    for(std::size_t at=0;at<initial.size();++at) {
        const auto expected=at==39?packed:at>=8&&at<12?original.sourceProjectionGLZ[at-8]:at<16?original.modelViewProjection[at]:initial[at];
        require(bits(enabled[at])==bits(expected),"constant application preserves all unrelated palette/material/UV/state words");
    }
    for(unsigned disabled=0;disabled<5;++disabled) {
        auto pose=original; float value=packed;
        if(disabled==0) value=0;
        else if(disabled==1) value=1025.5f;
        else if(disabled==2) pose.hasSourceProjectionGLZ=false;
        else if(disabled==3) pose.sourceRasterSubpixelBits=7;
        else pose.sourceProjectionGLZ[0]=.1f;
        auto constants=enabled; applyImpostorAvatarRasterConstants(pose,value,constants);
        require(constants[39]==0&&std::equal(pose.modelViewProjection.begin(),pose.modelViewProjection.end(),constants.begin()),
            "disabled or stale source metadata always restores original native MVP and clears prior adjustment flag");
        for(std::size_t at=16;at<constants.size();++at) if(at!=39)
            require(bits(constants[at])==bits(initial[at]),"disabled source constants preserve every unrelated word");
    }
    require(original.sourceProjectionGLZ==source.pose.sourceProjectionGLZ&&original.modelViewProjection==source.pose.modelViewProjection&&
        original.sourceRasterSubpixelBits==source.pose.sourceRasterSubpixelBits,
        "constant application leaves independently owned source pose and precision immutable");
}

static void shaderContract()
{
    const auto triangle=nativeImpostorAvatarRasterGeometryShader();
    const auto point=nativeImpostorAvatarRasterGeometryShader(true);
    const std::string helper=nativeImpostorRasterPositionShader();
    require(triangle.find("float4 drawData:packoffset(c9)")!=std::string::npos&&
        triangle.find("struct VOut { float4 position:SV_Position; float3 normal:NORMAL; float2 uv:TEXCOORD0; };")!=std::string::npos,
        "separate GS owns only reserved drawData.w at original CB register and exact canonical varying signature");
    require(triangle.find(helper)!=std::string::npos&&triangle.find("precise float sum=output.position.z+output.position.w;")!=std::string::npos&&
        triangle.find("precise float z=sum*.5;")!=std::string::npos&&triangle.find("output.position.z=z;")!=std::string::npos,
        "separate GS retains verified ordered binary32 late depth conversion followed by shared XY snap");
    require(triangle.find("VOut output=input;")!=std::string::npos&&triangle.find("if(drawData.w>0")!=std::string::npos&&
        triangle.find("drawData.w<=524800")!=std::string::npos&&triangle.find("floor(drawData.w)==drawData.w")!=std::string::npos,
        "zero/malformed reserved flag leaves unchanged VOut and never executes depth or XY arithmetic");
    require(triangle.find("TriangleStream<VOut>")!=std::string::npos&&triangle.find("[maxvertexcount(3)]")!=std::string::npos&&
        triangle.find("stream.RestartStrip();")!=std::string::npos&&triangle.find("point VOut input[1]")==std::string::npos,
        "production triangle GS emits all three original vertices in order and ends each strip");
    require(point.find("PointStream<VOut>")!=std::string::npos&&point.find("[maxvertexcount(1)]")!=std::string::npos&&
        point.find("point VOut input[1]")!=std::string::npos&&point.find("RestartStrip")==std::string::npos,
        "diagnostic point GS uses identical shared vertex conversion without changing production primitive semantics");
    require(triangle.find("VIn")==std::string::npos&&triangle.find("VOut vs(")==std::string::npos&&
        triangle.find("#define vs")==std::string::npos&&triangle.find("float4 ps(")==std::string::npos,
        "GS contains no canonical VS/PS source or macro wrapper that could alter their compilation");
    for(const char* operation:{"precise float nx=clip.x/clip.w;", "precise float x0=nx*.5;", "precise float x1=x0+.5;",
        "precise float x2=x1*width;", "precise float x3=x2*256;", "precise float sx=round(x3)/256;",
        "precise float x4=sx/(width*.5);", "precise float x5=x4-1;", "precise float cx=x5*clip.w;",
        "precise float ny=clip.y/clip.w;", "precise float y2=y1*height;", "precise float sy=round(y3)/256;",
        "precise float y4=sy/(height*.5);", "clip.x=cx; clip.y=cy;"})
        require(helper.find(operation)!=std::string::npos,"shared helper retains verified binary32 XY operation order");
    require(helper.find("clip.z=")==std::string::npos&&helper.find("clip.w=")==std::string::npos&&
        helper.find("normal")==std::string::npos&&helper.find("uv")==std::string::npos&&
        helper.find("1-ny")==std::string::npos&&helper.find("packedViewport>>10u")!=std::string::npos,
        "XY helper preserves Z/W and non-position varyings with the lower-left viewport convention");
}

static void depthOnly()
{
    Fixture clipped; clipped.vertices[0].position[0]=1.01f;
    const auto packet=capture({clipped}); const auto frame=view({clipped},256,256);
    const auto selected=selectImpostorAvatarRaster(packet,frame);
    require(selected.mode==ImpostorAvatarRasterMode::DepthOnly && selected.viewport==0 && selected.constantFlag()==-1.f,
        "otherwise valid XY-clipped source selects explicit late depth without a packed viewport");
    require(impostorAvatarRasterViewport(packet,frame)==0,
        "v1/v2 and sampling callers retain legacy snap-only viewport meaning");
    require(selectImpostorSourceSamplingPolicy(ImpostorSourceSamplingPolicy::Auto,true,static_cast<float>(selected.viewport))==
        ImpostorSourceSamplingPolicy::CanonicalReference,"depth-only source cannot enable quad-row sampling");
    for(unsigned fault=0;fault<9;++fault) {
        auto bad=clipped;
        if(fault==0) bad.vertices[2].position[2]=0;
        else if(fault==1) bad.vertices[2].position[2]=1;
        else if(fault==2) bad.vertices[2].position[0]=std::numeric_limits<float>::infinity();
        else if(fault==3) bad.pose.hasSourceProjectionGLZ=false;
        else if(fault==4) bad.pose.sourceRasterSubpixelBits=7;
        else if(fault==5) bad.pose.modelViewProjection[15]=0;
        else if(fault==6) bad.state.scope=AvatarDrawScope::MainOpaque;
        else if(fault==7) bad.pose.sourceProjectionGLZ[0]=.125f;
        else bad.pose.modelViewProjection[15]=-1;
        auto positions=packet.vertices();
        std::copy(bad.vertices.begin(),bad.vertices.end(),positions.begin());
        auto states=packet.states(); states[0]=bad.state;
        require(selectImpostorAvatarRaster(positions,packet.draws(),states,{bad.pose},packet.indices(),256,256).mode==
            ImpostorAvatarRasterMode::Disabled,"an early XY violation cannot hide a later unsafe position, scope or projection");
    }
    auto indexTape=packet.indices(); indexTape.back()=99;
    require(selectImpostorAvatarRaster(packet.vertices(),packet.draws(),packet.states(),frame.matrices,indexTape,256,256).mode==
        ImpostorAvatarRasterMode::Disabled,"depth-only mode validates the complete original index tape");
    std::array<float,236> constants{};
    for(std::size_t at=0;at<constants.size();++at) constants[at]=static_cast<float>(at)+.125f;
    const auto initial=constants;
    applyImpostorAvatarRasterConstants(clipped.pose,selected,constants);
    for(std::size_t at=0;at<constants.size();++at) {
        const auto expected=at==39?-1.f:at>=8&&at<12?clipped.pose.sourceProjectionGLZ[at-8]:
            at<16?clipped.pose.modelViewProjection[at]:initial[at];
        require(bits(constants[at])==bits(expected),"typed late-depth constants preserve all original non-Z/non-flag words");
    }
    auto legacy=constants; applyImpostorAvatarRasterConstants(clipped.pose,-1.f,legacy);
    require(legacy[39]==0&&std::equal(clipped.pose.modelViewProjection.begin(),clipped.pose.modelViewProjection.end(),legacy.begin()),
        "legacy float API cannot accidentally opt into the new depth-only flag");
    auto invalid=selected; invalid.viewport=524800;
    applyImpostorAvatarRasterConstants(clipped.pose,invalid,constants);
    require(constants[39]==0&&std::equal(clipped.pose.modelViewProjection.begin(),clipped.pose.modelViewProjection.end(),constants.begin()),
        "malformed typed selection restores baseline rather than mixing depth-only with XY snapping");
}

}

int main()
{
    try {
        impostor_raster_test::packing();
        impostor_raster_test::eligibility();
        impostor_raster_test::metadataAndConstants();
        impostor_raster_test::shaderContract();
        impostor_raster_test::depthOnly();
        std::cout<<"[PASS] Native impostor raster CPU="<<impostor_raster_test::checks<<std::endl;
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<"[FAIL] Native impostor raster CPU: "<<error.what()<<std::endl;
        return 1;
    }
}
