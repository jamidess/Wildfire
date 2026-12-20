// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_pbr_mesh_test.h"

namespace firedodo_native_test
{
inline void meshNormalRecoveryPreservesOtherAttributes(const std::vector<PbrMeshVertex>& before,
    const std::vector<PbrMeshVertex>& after)
{
    require(before.size()==after.size(),"normal recovery preserves vertex count");
    for(std::size_t n=0;n<before.size();++n)
    {
        auto expected=before[n]; expected.normal=after[n].normal;
        require(std::memcmp(&expected,&after[n],sizeof(PbrMeshVertex))==0,
            "normal recovery preserves positions, UVs, colors and even invalid tangent bytes");
    }
}
inline void meshRecoveredNormalIsFinite(const PbrMeshVertex& vertex)
{
    double length=0;
    for(float component:vertex.normal)
    {
        require(std::isfinite(component),"recovered normal is finite");
        length+=double(component)*component;
    }
    require(std::fabs(length-1)<.00001,"recovered normal is unit length");
}
inline void runPbrMeshNormalRecovery(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const float nan=std::numeric_limits<float>::quiet_NaN();
    const auto fixtureVertices=[](const PbrMeshFixture& fixture)
        { return std::vector<PbrMeshVertex>(fixture.vertices.begin(),fixture.vertices.end()); };
    const auto fixtureIndices=[](const PbrMeshFixture& fixture)
        { return std::vector<std::uint32_t>(fixture.indices.begin(),fixture.indices.end()); };
    auto fixture=meshFixture(); auto vertices=fixtureVertices(fixture); auto indices=fixtureIndices(fixture);
    vertices[0].normal[0]=nan; vertices[0].tangent={{nan,0,0,nan}};
    vertices[1].normal={{.25f,2,-.75f}}; vertices[2].normal={{0,0,3}}; vertices[3].normal={{0,0,-1}};
    const auto original=vertices; const auto originalIndices=indices;
    PbrMeshNormalRecovery stats; GrassCaptureDiagnostic diagnostic;
    require(recoverPbrMeshInvalidNormals(vertices,indices,&stats,&diagnostic)==GrassCheck::Ready &&
        stats.repairedNormals==1 && stats.triangleNormals==1 && stats.edgeFallbacks==0 && stats.axisFallbacks==0,
        "referenced live NaN normal derives from submitted winding-consistent triangles");
    require(vertices[0].normal==MeshV3{{0,0,1}},"ordinary quad restores positive-Z normal");
    meshRecoveredNormalIsFinite(vertices[0]); meshNormalRecoveryPreservesOtherAttributes(original,vertices);
    require(indices==originalIndices,"normal recovery retains every triangle and original provoking corner");
    for(unsigned n=1;n<vertices.size();++n)
        require(std::memcmp(&vertices[n],&original[n],sizeof(PbrMeshVertex))==0,
            "valid nonunit normals and all accompanying attributes remain byte-exact");

    for(unsigned reverse=0;reverse<2;++reverse)
    {
        fixture=meshFixture();
        for(auto& vertex:fixture.vertices) { vertex.normal={{nan,nan,nan}}; if(reverse) vertex.position[0]=-vertex.position[0]; }
        vertices=fixtureVertices(fixture); indices=fixtureIndices(fixture);
        if(!reverse) { std::swap(indices[0],indices[1]); std::swap(indices[3],indices[4]); }
        const auto mirrored=vertices;
        require(recoverPbrMeshInvalidNormals(vertices,indices,&stats)==GrassCheck::Ready &&
            stats.repairedNormals==4 && stats.triangleNormals==4 && stats.edgeFallbacks==0 && stats.axisFallbacks==0,
            "reversed winding or mirrored positions recover all winding-derived normals");
        for(const auto& vertex:vertices)
        {
            meshRecoveredNormalIsFinite(vertex);
            require(vertex.normal==MeshV3{{0,0,-1}},"reversed face orientation restores negative-Z normal");
        }
        meshNormalRecoveryPreservesOtherAttributes(mirrored,vertices);
    }

    // Different face areas must weight the result rather than averaging unit
    // normals. The common corner sees +4Z and +2Y face cross products.
    fixture=meshFixture(); vertices.assign(5,fixture.vertices[0]);
    const std::array<MeshV3,5> bentPositions{{{{0,0,0}},{{2,0,0}},{{0,2,0}},{{0,0,2}},{{1,0,0}}}};
    for(unsigned n=0;n<vertices.size();++n) vertices[n].position=bentPositions[n];
    vertices[0].normal={{nan,0,0}}; indices={0,1,2,0,3,4}; const auto bent=vertices;
    require(recoverPbrMeshInvalidNormals(vertices,indices,&stats)==GrassCheck::Ready && stats.repairedNormals==1 &&
        stats.triangleNormals==1,"nonplanar adjacent faces recover an area-weighted normal");
    const float rootFive=std::sqrt(5.f);
    require(std::fabs(vertices[0].normal[0])<.00001 && std::fabs(vertices[0].normal[1]-1/rootFive)<.00001 &&
        std::fabs(vertices[0].normal[2]-2/rootFive)<.00001,"recovered normal matches independent area-weighted face-cross oracle");
    meshNormalRecoveryPreservesOtherAttributes(bent,vertices);

    // An exact +2Z, -1Z, -1Z cancellation must pick the uniquely dominant
    // submitted face instead of normalizing zero or choosing a global axis.
    vertices.assign(7,fixture.vertices[0]);
    const std::array<MeshV3,7> cancelPositions{{{{0,0,0}},{{2,0,0}},{{0,1,0}},{{1,0,0}},{{0,1,0}},{{1,0,0}},{{0,1,0}}}};
    for(unsigned n=0;n<vertices.size();++n) vertices[n].position=cancelPositions[n];
    vertices[0].normal={{0,0,0}}; indices={0,1,2,0,4,3,0,6,5}; const auto canceled=vertices;
    require(recoverPbrMeshInvalidNormals(vertices,indices,&stats)==GrassCheck::Ready &&
        stats.repairedNormals==1 && stats.triangleNormals==1 && stats.edgeFallbacks==0 && stats.axisFallbacks==0 &&
        vertices[0].normal==MeshV3{{0,0,1}},"opposing adjacent face cancellation uses dominant face winding");
    meshNormalRecoveryPreservesOtherAttributes(canceled,vertices);

    vertices.assign(3,fixture.vertices[0]);
    for(unsigned n=0;n<vertices.size();++n) { vertices[n].position={{float(n)-1,0,0}}; vertices[n].normal={{nan,nan,nan}}; }
    indices={0,1,2}; const auto line=vertices;
    require(recoverPbrMeshInvalidNormals(vertices,indices,&stats)==GrassCheck::Ready &&
        stats.repairedNormals==3 && stats.triangleNormals==0 && stats.edgeFallbacks==3 && stats.axisFallbacks==0,
        "collinear faces derive deterministic normals orthogonal to adjacent edges");
    for(const auto& vertex:vertices) { meshRecoveredNormalIsFinite(vertex); require(std::fabs(vertex.normal[0])<.00001,"line fallback is perpendicular to the actual edge"); }
    meshNormalRecoveryPreservesOtherAttributes(line,vertices);
    auto repeated=line;
    require(recoverPbrMeshInvalidNormals(repeated,indices)==GrassCheck::Ready &&
        std::memcmp(repeated.data(),vertices.data(),vertices.size()*sizeof(PbrMeshVertex))==0,
        "collinear normal fallback is deterministic");
    vertices=line;
    for(auto& vertex:vertices) vertex.position={{0,0,.4f}};
    const auto coincident=vertices;
    require(recoverPbrMeshInvalidNormals(vertices,indices,&stats)==GrassCheck::Ready &&
        stats.repairedNormals==3 && stats.triangleNormals==0 && stats.edgeFallbacks==0 && stats.axisFallbacks==3,
        "coincident faces supply a finite positive-Z normal");
    for(const auto& vertex:vertices) { meshRecoveredNormalIsFinite(vertex); require(vertex.normal==MeshV3{{0,0,1}},"coincident normal fallback is positive Z"); }
    meshNormalRecoveryPreservesOtherAttributes(coincident,vertices);

    for(unsigned invalidAttribute=0;invalidAttribute<4;++invalidAttribute)
    {
        fixture=meshFixture(); vertices=fixtureVertices(fixture); indices=fixtureIndices(fixture); vertices[0].normal[0]=nan;
        if(invalidAttribute==0) vertices[2].position[1]=nan;
        if(invalidAttribute==1) vertices[2].uv[0]=std::numeric_limits<float>::infinity();
        if(invalidAttribute==2) indices[4]=99;
        if(invalidAttribute==3) indices.pop_back();
        const auto badVertices=vertices; const auto badIndices=indices;
        require(recoverPbrMeshInvalidNormals(vertices,indices,&stats,&diagnostic)==GrassCheck::InvalidData &&
            vertices.size()==badVertices.size() && std::memcmp(vertices.data(),badVertices.data(),vertices.size()*sizeof(PbrMeshVertex))==0 &&
            indices==badIndices && stats.repairedNormals==0,
            "bad position, UV or triangle indices reject normal recovery atomically");
        PbrMeshFrameRecovery frameStats;
        require(recoverPbrMeshInvalidFrames(vertices,indices,&frameStats,&diagnostic)==GrassCheck::InvalidData &&
            std::memcmp(vertices.data(),badVertices.data(),vertices.size()*sizeof(PbrMeshVertex))==0 &&
            indices==badIndices && frameStats.normals.repairedNormals==0 &&
            frameStats.tangents.repairedTangents==0 && frameStats.parallelTangents==0,
            "malformed geometry rejects the complete frame repair before committing any attribute");
    }

    // Repeated frames exercise the complete capture preprocessing sequence.
    // Strict validation still rejects the packet before both steps finish.
    PbrMeshRenderer renderer;
    for(unsigned frame=0;frame<3;++frame)
    {
        fixture=meshFixture(); if(frame) fixture.vertices[1].tangent[3]=-1;
        const auto expected=fixture;
        for(auto& vertex:fixture.vertices)
        {
            if(frame==0) { vertex.normal={{nan,nan,nan}}; vertex.tangent={{nan,nan,nan,nan}}; }
            else if(frame==1) { vertex.normal={{0,0,0}}; vertex.tangent[0]=vertex.tangent[1]=vertex.tangent[2]=0; }
            else { vertex.normal[0]=nan; vertex.tangent[1]=nan; }
        }
        vertices=fixtureVertices(fixture); indices=fixtureIndices(fixture);
        require(compactPbrMeshIndexedVertices(vertices,indices)==GrassCheck::Ready,"full repair pipeline first compacts indexed geometry");
        const auto damagedFrame=vertices;
        auto source=fixture.source(); source.vertices=vertices.data(); source.indices=indices.data(); PbrMeshSnapshot packet;
        const GrassIdentity identity{1801+frame,1,1871,1};
        require(packet.capture(identity,&source,1)==GrassCheck::InvalidData && !packet.ready(),"damaged frame fails strict capture before repairs");
        require(recoverPbrMeshInvalidNormals(vertices,indices,&stats)==GrassCheck::Ready && stats.repairedNormals==4 &&
            stats.triangleNormals==4,"full frame recovers all invalid normals");
        source.vertices=vertices.data();
        require(packet.capture(identity,&source,1)==GrassCheck::InvalidData && !packet.ready(),"normal-only repair leaves invalid tangents subject to strict validation");
        PbrMeshTangentRecovery tangentStats;
        require(recoverPbrMeshInvalidTangents(vertices,indices,&tangentStats)==GrassCheck::Ready &&
            tangentStats.repairedTangents==4 && tangentStats.uvTangents==4 &&
            tangentStats.repairedSigns==(frame==0?4:0),"full frame repairs tangent direction and only missing handedness");
        auto coupledFrame=damagedFrame; PbrMeshFrameRecovery frameStats;
        require(recoverPbrMeshInvalidFrames(coupledFrame,indices,&frameStats)==GrassCheck::Ready &&
            frameStats.normals.repairedNormals==4 && frameStats.tangents.repairedTangents==4 &&
            frameStats.parallelTangents==0 &&
            std::memcmp(coupledFrame.data(),vertices.data(),vertices.size()*sizeof(PbrMeshVertex))==0,
            "atomic complete-frame wrapper matches independently sequenced normal and tangent recovery");
        vertices=std::move(coupledFrame);
        source.vertices=vertices.data();
        require(packet.capture(identity,&source,1)==GrassCheck::Ready,"complete normal/tangent pipeline produces strict owned packet");
        if(!frame) require(SUCCEEDED(renderer.create(device,queue,meshConfig(),packet)),"recovered frame creates real native rasterizer");
        require(SUCCEEDED(renderer.record(packet,meshView())),"subsequent recovered frames record without stale poisoned state");
        MeshReads reads; reads.record(device,renderer); packet.clear(); vertices.clear(); indices.clear();
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"recovered multi-frame GPU work retires");
        reads.compare(meshOracle(expected,meshMatrices(),{{.53125f,.46875f}},true,frame?-1.f:1.f),8,8,.4f,
            CloudTargetLayout::FloatDiagnostic,"complete repeated-frame normal and tangent recovery");
    }
    fixture=meshFixture();
    fixture.material.textureTransforms[1][2]=std::acos(-1.f)*.5f;
    for(auto& vertex:fixture.vertices) vertex.tangent={{1,0,0,-1}};
    const auto expectedParallel=fixture;
    for(auto& vertex:fixture.vertices) { vertex.normal[0]=nan; vertex.tangent={{0,0,2,-1}}; }
    vertices=fixtureVertices(fixture); indices=fixtureIndices(fixture);
    PbrMeshFrameRecovery frameStats;
    require(recoverPbrMeshInvalidFrames(vertices,indices,&frameStats)==GrassCheck::Ready &&
        frameStats.normals.repairedNormals==4 && frameStats.parallelTangents==4 &&
        frameStats.tangents.repairedTangents==4 && frameStats.tangents.uvTangents==4 &&
        frameStats.tangents.repairedSigns==0,
        "formerly invalid normal with finite parallel tangent explicitly reconstructs a usable coupled frame");
    for(const auto& vertex:vertices)
        require(vertex.normal==MeshV3{{0,0,1}} && vertex.tangent==MeshV4{{1,0,0,-1}},
            "coupled repair restores UV tangent and preserves original negative handedness");
    auto parallelSource=fixture.source(); parallelSource.vertices=vertices.data(); PbrMeshSnapshot parallelPacket;
    require(parallelPacket.capture({1804,1,1871,1},&parallelSource,1)==GrassCheck::Ready &&
        SUCCEEDED(renderer.record(parallelPacket,meshView())),"coupled repaired frame records rotated normal texture");
    MeshReads parallelReads; parallelReads.record(device,renderer); parallelPacket.clear(); vertices.clear();
    require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"coupled repaired normal/tangent frame retires");
    parallelReads.compare(meshOracle(expectedParallel,meshMatrices(),{{.53125f,.46875f}},true,-1),8,8,.4f,
        CloudTargetLayout::FloatDiagnostic,"90-degree normal KHR with coupled normal/parallel-tangent recovery");

    fixture=meshFixture(); vertices=fixtureVertices(fixture); indices=fixtureIndices(fixture);
    vertices[0].tangent={{0,0,2,0}};
    const auto originallyValid=vertices;
    require(recoverPbrMeshInvalidFrames(vertices,indices,&frameStats)==GrassCheck::Ready &&
        frameStats.normals.repairedNormals==0 && frameStats.tangents.repairedTangents==0 &&
        frameStats.parallelTangents==0 &&
        std::memcmp(vertices.data(),originallyValid.data(),vertices.size()*sizeof(PbrMeshVertex))==0,
        "coupled frame recovery leaves accepted original normals and finite tangent bytes untouched");
    vertices[0].normal[0]=nan; vertices[0].tangent={{2,.25f,.01f,0}};
    const auto finiteOblique=vertices;
    require(recoverPbrMeshInvalidFrames(vertices,indices,&frameStats)==GrassCheck::Ready &&
        frameStats.normals.repairedNormals==1 && frameStats.parallelTangents==0 &&
        frameStats.tangents.repairedTangents==0 &&
        std::memcmp(vertices[0].tangent.data(),finiteOblique[0].tangent.data(),4*sizeof(float))==0,
        "normal repair preserves usable finite oblique tangents and accepted zero handedness");
    // Float shader arithmetic can collapse a nominally nonzero double
    // projection. These exact source values have a zero float cross product.
    vertices.assign(3,fixture.vertices[0]); indices={0,1,2};
    const std::array<MeshV3,3> roundedPositions{{{{0,0,0}},{{.8f,-.6f,0}},{{0,0,-1}}}};
    const std::array<MeshV2,3> roundedUvs{{{{0,0}},{{1,0}},{{0,1}}}};
    for(unsigned n=0;n<vertices.size();++n)
    {
        vertices[n].position=roundedPositions[n]; vertices[n].uv=roundedUvs[n];
        vertices[n].normal={{nan,nan,nan}}; vertices[n].tangent={{.75f,1,0,-1}};
    }
    auto roundedNormalOnly=vertices;
    require(recoverPbrMeshInvalidNormals(roundedNormalOnly,indices)==GrassCheck::Ready,
        "rounding fixture first derives the actual normal from the submitted triangle");
    const auto& roundedNormal=roundedNormalOnly[0].normal;
    const float shaderCross=roundedNormal[0]*1.f-roundedNormal[1]*.75f;
    require(shaderCross==0,"float shader cross product demonstrates parallel tangent despite nonzero double residual");
    require(recoverPbrMeshInvalidFrames(vertices,indices,&frameStats)==GrassCheck::Ready &&
        frameStats.normals.repairedNormals==3 && frameStats.parallelTangents==3 &&
        frameStats.tangents.repairedTangents==3 && frameStats.tangents.uvTangents==3 &&
        frameStats.tangents.repairedSigns==0,"coupled repair treats shader-float parallel directions as unusable");
    for(const auto& vertex:vertices)
    {
        double dot=0,length=0;
        for(unsigned c=0;c<3;++c) { dot+=double(vertex.normal[c])*vertex.tangent[c]; length+=double(vertex.tangent[c])*vertex.tangent[c]; }
        require(std::fabs(dot)<.00001 && std::fabs(length-1)<.00001 && vertex.tangent[3]==-1 &&
            std::fabs(vertex.tangent[0]-.8f)<.00001 && std::fabs(vertex.tangent[1]+.6f)<.00001 &&
            std::fabs(vertex.tangent[2])<.00001,
            "float-parallel repair restores a finite unit UV tangent orthogonal to repaired normal and preserves handedness");
    }
    std::cout<<"[PASS] Static PBR normal recovery: referenced NaN, exact valid normals/tangent bytes, winding/mirror, weighted/dominant faces, line/coincident bases, atomic malformed geometry, repeated complete GPU frames and rotated coupled parallel-tangent repair"<<std::endl;
}
}
