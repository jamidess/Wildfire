// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_pbr_mesh_test.h"

namespace firedodo_native_test
{
inline void meshRecoveryPreservesOtherAttributes(const std::vector<PbrMeshVertex>& before,
    const std::vector<PbrMeshVertex>& after)
{
    require(before.size()==after.size(),"tangent recovery preserves vertex count");
    for(std::size_t n=0;n<before.size();++n)
    {
        auto expected=before[n]; expected.tangent=after[n].tangent;
        require(std::memcmp(&expected,&after[n],sizeof(PbrMeshVertex))==0,
            "tangent recovery preserves positions, normals, UVs and colors byte-for-byte");
    }
}
inline void meshRecoveredBasisIsFinite(const PbrMeshVertex& vertex)
{
    double length=0,normalLength=0,dot=0;
    for(unsigned c=0;c<3;++c)
    {
        require(std::isfinite(vertex.tangent[c]),"recovered tangent direction is finite");
        length+=double(vertex.tangent[c])*vertex.tangent[c];
        normalLength+=double(vertex.normal[c])*vertex.normal[c];
        dot+=double(vertex.tangent[c])*vertex.normal[c];
    }
    require(std::fabs(length-1)<.00001 && std::fabs(dot)/std::sqrt(normalLength)<.00001,
        "recovered tangent is unit length and orthogonal to the actual normal");
    require(std::isfinite(vertex.tangent[3]),"recovered tangent sign is finite");
}
inline void runPbrMeshTangentRecovery(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const float nan=std::numeric_limits<float>::quiet_NaN();
    const auto fixtureVertices=[](const PbrMeshFixture& fixture)
        { return std::vector<PbrMeshVertex>(fixture.vertices.begin(),fixture.vertices.end()); };
    const auto fixtureIndices=[](const PbrMeshFixture& fixture)
        { return std::vector<std::uint32_t>(fixture.indices.begin(),fixture.indices.end()); };
    auto fixture=meshFixture(); auto vertices=fixtureVertices(fixture); auto indices=fixtureIndices(fixture);
    // Match the live failure: a referenced vertex with one nonfinite tangent
    // component, rather than an unreferenced drawRange hole.
    vertices[0].tangent[1]=nan;
    vertices[1].tangent={{3,.2f,.7f,-1}};
    vertices[2].tangent={{.4f,2,.2f,0}};
    const auto original=vertices; const auto originalIndices=indices;
    auto source=fixture.source(); source.vertices=vertices.data(); PbrMeshSnapshot strict;
    require(strict.capture({1801,1,1871,1},&source,1)==GrassCheck::InvalidData && !strict.ready(),
        "referenced live NaN tangent fails the strict owned snapshot before recovery");
    PbrMeshTangentRecovery stats; GrassCaptureDiagnostic diagnostic;
    require(recoverPbrMeshInvalidTangents(vertices,indices,&stats,&diagnostic)==GrassCheck::Ready &&
        stats.repairedTangents==1 && stats.uvTangents==1 && stats.edgeFallbacks==0 &&
        stats.axisFallbacks==0 && stats.repairedSigns==0,
        "referenced NaN tangent uses submitted geometry and UV derivative");
    require(std::fabs(vertices[0].tangent[0]-1)<.00001 &&
        std::fabs(vertices[0].tangent[1])<.00001 && std::fabs(vertices[0].tangent[2])<.00001 &&
        vertices[0].tangent[3]==1,"standard UV derivative recovers positive-X tangent and preserves finite sign");
    meshRecoveredBasisIsFinite(vertices[0]); meshRecoveryPreservesOtherAttributes(original,vertices);
    require(indices==originalIndices,"recovery preserves every triangle, winding and provoking corner");
    for(unsigned n=1;n<vertices.size();++n)
        require(std::memcmp(&vertices[n],&original[n],sizeof(PbrMeshVertex))==0,
            "finite source tangents preserve nonunit direction and signed or zero handedness exactly");
    source.vertices=vertices.data();
    require(strict.capture({1801,1,1871,1},&source,1)==GrassCheck::Ready,
        "geometry-derived recovery makes the live failure acceptable to strict packet validation");

    fixture=meshFixture(); vertices=fixtureVertices(fixture); indices=fixtureIndices(fixture);
    vertices[0].tangent={{3,.2f,.7f,nan}}; const auto signOnly=vertices;
    require(recoverPbrMeshInvalidTangents(vertices,indices,&stats)==GrassCheck::Ready &&
        stats.repairedTangents==1 && stats.repairedSigns==1 && stats.uvTangents==0 &&
        stats.edgeFallbacks==0 && stats.axisFallbacks==0,
        "invalid sign alone is repaired without replacing a finite source direction");
    require(std::memcmp(vertices[0].tangent.data(),signOnly[0].tangent.data(),3*sizeof(float))==0 &&
        vertices[0].tangent[3]==1,"sign-only recovery keeps original tangent xyz byte-for-byte");
    meshRecoveryPreservesOtherAttributes(signOnly,vertices);

    // Mirrored U reverses the derivative tangent and changes handedness. This
    // exercises sign inference when all four tangent components are missing.
    fixture=meshFixture();
    for(auto& vertex:fixture.vertices) { vertex.uv[0]=1-vertex.uv[0]; vertex.tangent={{nan,nan,nan,nan}}; }
    vertices=fixtureVertices(fixture); indices=fixtureIndices(fixture); const auto mirrored=vertices;
    require(recoverPbrMeshInvalidTangents(vertices,indices,&stats)==GrassCheck::Ready &&
        stats.repairedTangents==4 && stats.uvTangents==4 && stats.repairedSigns==4 &&
        stats.edgeFallbacks==0 && stats.axisFallbacks==0,"mirrored UV derivative recovers every missing tangent and sign");
    for(const auto& vertex:vertices)
    {
        meshRecoveredBasisIsFinite(vertex);
        require(std::fabs(vertex.tangent[0]+1)<.00001 && std::fabs(vertex.tangent[1])<.00001 &&
            std::fabs(vertex.tangent[2])<.00001 && vertex.tangent[3]==-1,
            "mirrored U recovers negative-X direction and negative handedness");
    }
    meshRecoveryPreservesOtherAttributes(mirrored,vertices);

    fixture=meshFixture();
    for(auto& vertex:fixture.vertices) { vertex.uv={{.25f,.5f}}; vertex.normal={{0,0,3}}; vertex.tangent={{0,0,0,0}}; }
    vertices=fixtureVertices(fixture); indices=fixtureIndices(fixture); const auto degenerateUv=vertices;
    require(recoverPbrMeshInvalidTangents(vertices,indices,&stats)==GrassCheck::Ready &&
        stats.repairedTangents==4 && stats.uvTangents==0 && stats.edgeFallbacks==4 &&
        stats.axisFallbacks==0 && stats.repairedSigns==0,
        "degenerate UVs use actual projected adjacent edges without dropping geometry");
    for(const auto& vertex:vertices)
    {
        meshRecoveredBasisIsFinite(vertex);
        require(vertex.tangent[3]==0,"direction repair preserves accepted finite zero handedness");
    }
    meshRecoveryPreservesOtherAttributes(degenerateUv,vertices);
    require(indices==fixtureIndices(fixture),"degenerate UV recovery retains original submitted triangle indices");
    auto repeated=degenerateUv;
    require(recoverPbrMeshInvalidTangents(repeated,indices)==GrassCheck::Ready &&
        std::memcmp(repeated.data(),vertices.data(),vertices.size()*sizeof(PbrMeshVertex))==0,
        "adjacent-edge tangent recovery is deterministic");

    for(auto& vertex:fixture.vertices) { vertex.position={{0,0,.4f}}; vertex.tangent={{nan,nan,nan,nan}}; }
    vertices=fixtureVertices(fixture); const auto coincident=vertices;
    require(recoverPbrMeshInvalidTangents(vertices,indices,&stats)==GrassCheck::Ready &&
        stats.repairedTangents==4 && stats.uvTangents==0 && stats.edgeFallbacks==0 &&
        stats.axisFallbacks==4 && stats.repairedSigns==4,
        "coincident geometry and UVs use deterministic normal-orthogonal axis fallback");
    for(const auto& vertex:vertices) { meshRecoveredBasisIsFinite(vertex); require(vertex.tangent[3]==1,"axis fallback supplies positive missing sign"); }
    meshRecoveryPreservesOtherAttributes(coincident,vertices);
    repeated=coincident;
    require(recoverPbrMeshInvalidTangents(repeated,indices)==GrassCheck::Ready &&
        std::memcmp(repeated.data(),vertices.data(),vertices.size()*sizeof(PbrMeshVertex))==0,
        "axis tangent recovery is deterministic");

    // Invalid geometry must still fail before committing any repaired tangent.
    for(unsigned invalidAttribute=0;invalidAttribute<6;++invalidAttribute)
    {
        fixture=meshFixture(); vertices=fixtureVertices(fixture); indices=fixtureIndices(fixture);
        vertices[0].tangent[0]=nan;
        if(invalidAttribute==0) vertices[2].position[1]=nan;
        if(invalidAttribute==1) vertices[2].normal={{0,0,0}};
        if(invalidAttribute==2) vertices[2].normal[0]=nan;
        if(invalidAttribute==3) vertices[2].uv[0]=std::numeric_limits<float>::infinity();
        if(invalidAttribute==4) indices[4]=99;
        if(invalidAttribute==5) indices.pop_back();
        const auto badVertices=vertices; const auto badIndices=indices;
        require(recoverPbrMeshInvalidTangents(vertices,indices,&stats,&diagnostic)==GrassCheck::InvalidData &&
            vertices.size()==badVertices.size() &&
            std::memcmp(vertices.data(),badVertices.data(),vertices.size()*sizeof(PbrMeshVertex))==0 &&
            indices==badIndices && stats.repairedTangents==0 && stats.repairedSigns==0,
            "bad position, normal, UV or triangle index rejects recovery atomically");
    }

    const auto rasterRecovery=[&](PbrMeshFixture invalid,PbrMeshFixture expected,MeshV2 uv,float flatSign,const char* label)
    {
        auto owned=fixtureVertices(invalid); const auto triangleIndices=fixtureIndices(invalid);
        require(recoverPbrMeshInvalidTangents(owned,triangleIndices,&stats)==GrassCheck::Ready,
            "missing tangent fixture recovers before owned GPU capture");
        auto draw=invalid.source(); draw.vertices=owned.data(); PbrMeshSnapshot packet;
        require(packet.capture({1801,1,1871,1},&draw,1)==GrassCheck::Ready,"recovered packet passes strict capture");
        PbrMeshRenderer renderer;
        require(SUCCEEDED(renderer.create(device,queue,meshConfig(),packet)) &&
            SUCCEEDED(renderer.record(packet,meshView())),"recovered tangents record four native MRTs");
        MeshReads reads; reads.record(device,renderer); packet.clear(); owned.clear();
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"recovered tangent GPU work retires");
        reads.compare(meshOracle(expected,meshMatrices(),uv,true,flatSign),8,8,.4f,
            CloudTargetLayout::FloatDiagnostic,label);
    };
    fixture=meshFixture(); fixture.vertices[1].tangent[3]=-1; auto expected=fixture;
    for(auto& vertex:fixture.vertices) vertex.tangent[1]=nan;
    fixture.vertices[2].tangent[3]=nan;
    rasterRecovery(fixture,expected,{{.53125f,.46875f}},-1,"recovered live NaN plus original last provoking sign");
    fixture=meshFixture();
    for(auto& vertex:fixture.vertices) { vertex.uv[0]=1-vertex.uv[0]; vertex.tangent={{nan,nan,nan,nan}}; }
    expected=fixture; for(auto& vertex:expected.vertices) vertex.tangent={{-1,0,0,-1}};
    rasterRecovery(fixture,expected,{{.46875f,.46875f}},-1,"recovered mirrored UV tangent and inferred handedness");
    std::cout<<"[PASS] Static PBR tangent recovery: referenced NaN live regression, valid bytes/signs preserved, UV/edge/axis bases, atomic invalid geometry, real four-MRT GLSL oracle and depth"<<std::endl;
}
}
