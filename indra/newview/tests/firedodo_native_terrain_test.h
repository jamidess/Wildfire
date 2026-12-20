// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_native_terrain.h"

static firedodo_native::TerrainTexture terrainTexture(firedodo_native::TerrainTextureRole role,
                                                       std::uint64_t identity)
{
    using namespace firedodo_native;
    TerrainTexture texture;
    texture.resource=identity;
    texture.revision=identity+100;
    texture.role=role;
    texture.format=TerrainTextureFormat::LinearRGBA8;
    texture.mips={{2,2,std::vector<std::uint8_t>(16,static_cast<std::uint8_t>(identity))}};
    return texture;
}

static std::vector<firedodo_native::TerrainTexture> legacyTerrainTextures()
{
    using namespace firedodo_native;
    return {terrainTexture(TerrainTextureRole::LegacyDetail0,1),
            terrainTexture(TerrainTextureRole::LegacyDetail1,2),
            terrainTexture(TerrainTextureRole::LegacyDetail2,3),
            terrainTexture(TerrainTextureRole::LegacyDetail3,4),
            terrainTexture(TerrainTextureRole::AlphaRamp,5)};
}

static std::vector<firedodo_native::TerrainTexture> pbrTerrainTextures(std::int32_t detail,
                                                                      bool paintMap)
{
    using namespace firedodo_native;
    std::vector<TerrainTexture> result;
    std::uint64_t id=20;
    for(unsigned slot=0;slot<4;++slot)
        result.push_back(terrainTexture(static_cast<TerrainTextureRole>(
            static_cast<unsigned>(TerrainTextureRole::BaseColor0)+slot),id++));
    if(detail>=-2) for(unsigned slot=0;slot<4;++slot)
        result.push_back(terrainTexture(static_cast<TerrainTextureRole>(
            static_cast<unsigned>(TerrainTextureRole::Normal0)+slot),id++));
    if(detail>=-3) for(unsigned slot=0;slot<4;++slot)
        result.push_back(terrainTexture(static_cast<TerrainTextureRole>(
            static_cast<unsigned>(TerrainTextureRole::MetalRough0)+slot),id++));
    if(detail>=0) for(unsigned slot=0;slot<4;++slot)
        result.push_back(terrainTexture(static_cast<TerrainTextureRole>(
            static_cast<unsigned>(TerrainTextureRole::Emissive0)+slot),id++));
    result.push_back(terrainTexture(paintMap ? TerrainTextureRole::PaintMap
                                             : TerrainTextureRole::AlphaRamp,id));
    return result;
}

static void testNativeTerrain()
{
    using namespace firedodo_native;
    TerrainSnapshot snapshot;
    TerrainIdentity identity{44,3,500,9};
    TerrainMaterialState material;
    material.objectPlaneS={.0625f,0.f,0.f,0.f};
    material.objectPlaneT={0.f,.0625f,0.f,0.f};
    auto textures=legacyTerrainTextures();
    std::vector<TerrainVertex> first(4),second(3);
    first[1].position={10.f,20.f,1.f}; first[2].position={11.f,20.f,1.f};
    first[3].position={10.f,21.f,1.f};
    second[0].position={30.f,40.f,2.f}; second[1].position={31.f,40.f,2.f};
    second[2].position={30.f,41.f,2.f};
    const std::uint32_t firstIndices[]={99,0,1,2};
    const std::uint32_t secondIndices[]={0,1,2};
    TerrainDrawSource sources[2];
    sources[0].resource=600; sources[0].revision=1;
    sources[0].vertices=first.data(); sources[0].vertexCount=first.size();
    sources[0].indices=firstIndices; sources[0].indexCount=4;
    sources[0].firstIndex=1; sources[0].selectedIndexCount=3; sources[0].baseVertex=1;
    sources[0].model[12]=82.f; sources[0].previousModel[12]=81.5f;
    sources[0].historyValid=true;
    sources[1].resource=601; sources[1].revision=2;
    sources[1].vertices=second.data(); sources[1].vertexCount=second.size();
    sources[1].indices=secondIndices; sources[1].indexCount=3;
    sources[1].selectedIndexCount=3;
    TerrainGeometrySnapshot geometry;
    require(geometry.capture(identity,sources,2)==TerrainCheck::Ready
        && geometry.readyFor(44,3) && geometry.vertices().size()==7
        && geometry.indices()==std::vector<std::uint32_t>({1,2,3,4,5,6}),
        "geometry-only terrain milestone owns and rebases the same draw batch");
    first[1].position[1]=777.f;
    require(geometry.vertices()[1].position[1]==20.f,
        "geometry-only terrain snapshot survives producer mutation");
    first[1].position[1]=20.f;
    require(snapshot.capture(identity,material,textures.data(),textures.size(),sources,2)==TerrainCheck::Ready,
        "native terrain owns a valid legacy draw batch");
    TerrainSnapshot fromGeometry;
    require(fromGeometry.capture(identity,material,textures.data(),textures.size(),geometry)==TerrainCheck::Ready
        && fromGeometry.indices()==geometry.indices() && fromGeometry.draws().size()==2,
        "complete terrain packet can consume the certified owned geometry milestone");
    auto staleGeometryIdentity=identity; staleGeometryIdentity.frame++;
    require(fromGeometry.capture(staleGeometryIdentity,material,textures.data(),textures.size(),geometry)
        ==TerrainCheck::InvalidIdentity && !fromGeometry.ready(),
        "complete terrain packet rejects geometry from another frame");
    require(snapshot.readyFor(44,3) && !snapshot.readyFor(43,3) && !snapshot.readyFor(44,4),
        "native terrain readiness is frame and epoch scoped");
    require(snapshot.vertices().size()==7 && snapshot.indices()==std::vector<std::uint32_t>({1,2,3,4,5,6})
        && snapshot.draws().size()==2 && snapshot.draws()[1].firstIndex==3,
        "native terrain packs selected triangle ranges with rebased per-draw geometry");
    require(snapshot.draws()[0].historyValid && snapshot.draws()[0].model[12]==82.f
        && snapshot.draws()[0].previousModel[12]==81.5f,
        "native terrain preserves current and previous transforms");
    const auto ownedPosition=snapshot.vertices()[1].position[0];
    const auto ownedPixel=snapshot.textures()[0].mips[0].bytes[0];
    first[1].position[0]=999.f; textures[0].mips[0].bytes[0]=255;
    require(snapshot.vertices()[1].position[0]==ownedPosition
        && snapshot.textures()[0].mips[0].bytes[0]==ownedPixel,
        "native terrain snapshot owns geometry and texture pixels");

    TerrainMaterialState pbr;
    pbr.mode=TerrainMode::PbrMaterials; pbr.paint=TerrainPaintMode::PaintMap;
    pbr.pbrDetailMode=0; pbr.slots[2].metallic=.4f; pbr.slots[2].roughness=.7f;
    pbr.slots[2].emissive={.2f,.1f,0.f}; pbr.slots[2].rotation=.5f;
    auto pbrTextures=pbrTerrainTextures(0,true);
    require(snapshot.capture(identity,pbr,pbrTextures.data(),pbrTextures.size(),sources,2)==TerrainCheck::Ready
        && snapshot.textures().size()==17 && snapshot.material().slots[2].metallic==.4f,
        "native terrain owns complete four-layer PBR state and paint map");
    for(std::int32_t detail=-4;detail<=0;++detail)
    {
        pbr.pbrDetailMode=detail; pbr.paint=TerrainPaintMode::HeightBlend;
        auto required=pbrTerrainTextures(detail,false);
        require(snapshot.capture(identity,pbr,required.data(),required.size(),sources,2)==TerrainCheck::Ready,
            "each supported PBR detail tier has an exact required texture set");
        required.pop_back();
        require(snapshot.capture(identity,pbr,required.data(),required.size(),sources,2)==TerrainCheck::Missing,
            "PBR height blend requires an owned alpha ramp");
    }
    pbr.pbrDetailMode=0; pbr.paint=TerrainPaintMode::PaintMap;
    pbr.pbrPlanarSampleCount=3; pbr.pbrTriplanarBlendFactor=4.f;
    pbr.slots[1].minimumAlpha=1.25f;
    pbrTextures=pbrTerrainTextures(0,true);
    require(snapshot.capture(identity,pbr,pbrTextures.data(),pbrTextures.size(),sources,2)==TerrainCheck::Ready &&
        snapshot.material().pbrPlanarSampleCount==3 && snapshot.material().slots[1].minimumAlpha==1.25f,
        "PBR captures triplanar controls and viewer raw alpha cutoff above one");
    auto invalidPbr=pbr; invalidPbr.pbrDetailMode=1;
    require(snapshot.capture(identity,invalidPbr,pbrTextures.data(),pbrTextures.size(),sources,2)==TerrainCheck::Unsupported,
        "PBR rejects obsolete positive detail tiers");
    invalidPbr=pbr; invalidPbr.pbrPlanarSampleCount=2;
    require(snapshot.capture(identity,invalidPbr,pbrTextures.data(),pbrTextures.size(),sources,2)==TerrainCheck::Unsupported,
        "PBR rejects unsupported planar sampling cardinality");
    invalidPbr=pbr; invalidPbr.pbrTriplanarBlendFactor=0;
    require(snapshot.capture(identity,invalidPbr,pbrTextures.data(),pbrTextures.size(),sources,2)==TerrainCheck::InvalidData,
        "PBR rejects invalid triplanar sharpness");
    auto doubleDecoded=pbrTextures; doubleDecoded[0].format=TerrainTextureFormat::SRGBA8;
    require(snapshot.capture(identity,pbr,doubleDecoded.data(),doubleDecoded.size(),sources,2)==TerrainCheck::Ready &&
        snapshot.textures()[0].format==TerrainTextureFormat::SRGBA8,
        "PBR preserves actual GL sRGB sampling format before its explicit shader decode");

    textures=legacyTerrainTextures();
    auto duplicate=textures.front(); duplicate.resource=70; duplicate.revision=71;
    textures.push_back(duplicate);
    require(snapshot.capture(identity,material,textures.data(),textures.size(),sources,2)==TerrainCheck::InvalidData,
        "native terrain rejects duplicate texture semantics");
    textures=legacyTerrainTextures(); textures.pop_back();
    require(snapshot.capture(identity,material,textures.data(),textures.size(),sources,2)==TerrainCheck::Missing,
        "legacy terrain requires four detail maps and alpha ramp");
    require(!snapshot.ready(),"failed recapture clears prior terrain readiness");

    textures=legacyTerrainTextures();
    auto invalidIdentity=identity; invalidIdentity.revision=0;
    require(snapshot.capture(invalidIdentity,material,textures.data(),textures.size(),sources,2)
        ==TerrainCheck::InvalidIdentity,"terrain collection identity is mandatory");
    auto badSource=sources[0]; badSource.selectedIndexCount=2;
    require(snapshot.capture(identity,material,textures.data(),textures.size(),&badSource,1)
        ==TerrainCheck::InvalidData,"terrain draw ranges must contain complete triangles");
    badSource=sources[0]; badSource.primitiveRestart=true;
    require(geometry.capture(identity,&badSource,1)==TerrainCheck::Unsupported && !geometry.ready(),
        "failed geometry-only recapture clears prior readiness");
    require(snapshot.capture(identity,material,textures.data(),textures.size(),&badSource,1)
        ==TerrainCheck::Unsupported,"initial terrain contract rejects primitive restart");
    badSource=sources[0]; badSource.baseVertex=3;
    require(snapshot.capture(identity,material,textures.data(),textures.size(),&badSource,1)
        ==TerrainCheck::InvalidData,"terrain indices cannot escape their owned vertex source");
    badSource=sources[0]; badSource.model[0]=std::numeric_limits<float>::infinity();
    require(snapshot.capture(identity,material,textures.data(),textures.size(),&badSource,1)
        ==TerrainCheck::InvalidData,"terrain transforms must be finite");
    badSource=sources[0]; first[0].uv0[0]=std::numeric_limits<float>::quiet_NaN();
    require(snapshot.capture(identity,material,textures.data(),textures.size(),&badSource,1)
        ==TerrainCheck::InvalidData,"terrain vertices must be finite");
    first[0].uv0[0]=0.f;
    auto overlay=material; overlay.parcelOwnershipOverlay=true;
    require(snapshot.capture(identity,overlay,textures.data(),textures.size(),sources,2)
        ==TerrainCheck::Unsupported,"parcel ownership remains an explicit separate pass");

    std::vector<TerrainDrawSource> tooMany(TerrainSnapshot::maxDraws+1,sources[1]);
    require(snapshot.capture(identity,material,textures.data(),textures.size(),tooMany.data(),tooMany.size())
        ==TerrainCheck::Limit,"terrain snapshot enforces bounded draw ownership");
    auto badTexture=textures; badTexture[0].mips[0].bytes.pop_back();
    require(snapshot.capture(identity,material,badTexture.data(),badTexture.size(),sources,2)
        ==TerrainCheck::InvalidData,"terrain texture payloads are size validated");

    auto alphaSwizzled=textures;
    const auto defaultRevision=terrainTextureContentRevision(alphaSwizzled[4]);
    alphaSwizzled[4].swizzle={{TerrainTextureComponent::Zero,TerrainTextureComponent::Zero,
        TerrainTextureComponent::Zero,TerrainTextureComponent::Red}};
    alphaSwizzled[4].revision=terrainTextureContentRevision(alphaSwizzled[4]);
    require(alphaSwizzled[4].revision!=defaultRevision
        && snapshot.capture(identity,material,alphaSwizzled.data(),alphaSwizzled.size(),sources,2)==TerrainCheck::Ready
        && snapshot.textures()[4].swizzle[3]==TerrainTextureComponent::Red,
        "terrain owns representable GL alpha-ramp swizzle and includes it in content identity");
    alphaSwizzled[4].swizzle[0]=static_cast<TerrainTextureComponent>(99);
    require(snapshot.capture(identity,material,alphaSwizzled.data(),alphaSwizzled.size(),sources,2)
        ==TerrainCheck::Unsupported,"terrain rejects unrepresentable texture swizzles");

    std::cout<<"[PASS] Native terrain contract: owned geometry/material/textures, identity, PBR tiers, limits and failure clearing"<<std::endl;
}
