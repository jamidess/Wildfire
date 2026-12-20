// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"
#include "firedodo_native_directional_shadow_geometry.h"
#include "firedodo_native_directional_shadow_mask.h"

#include <algorithm>

namespace firedodo_native
{
inline GrassCheck filterDirectionalShadowTriangles(const std::vector<std::uint32_t>& indices,
    std::size_t vertexCount,std::vector<std::uint32_t>& filtered,std::size_t& repeatedCount)
{
    repeatedCount=0;
    const auto fail=[&](GrassCheck check) { filtered.clear(); return check; };
    if(indices.size()%3) return fail(GrassCheck::InvalidData);
    try
    {
        std::size_t repeated=0;
        for(std::size_t triangle=0;triangle<indices.size();triangle+=3)
        {
            const auto a=indices[triangle],b=indices[triangle+1],c=indices[triangle+2];
            // Even a no-coverage primitive must have a valid source index tape.
            if(a>=vertexCount || b>=vertexCount || c>=vertexCount)
                return fail(GrassCheck::InvalidData);
            repeated+=a==b || b==c || c==a;
        }
        std::vector<std::uint32_t> candidate;
        candidate.reserve(indices.size()-repeated*3);
        for(std::size_t triangle=0;triangle<indices.size();triangle+=3)
        {
            const auto a=indices[triangle],b=indices[triangle+1],c=indices[triangle+2];
            // Stock NoGeometry faces use [0,0,0]. Repeated source indices
            // cannot produce triangle coverage in these vertex/fragment-only
            // shadow programs, regardless of the captured skin transform.
            // Keep every distinct-index primitive, with no area/weight test.
            if(a==b || b==c || c==a) continue;
            candidate.push_back(a); candidate.push_back(b); candidate.push_back(c);
        }
        // The source and destination may alias; publish only after all reads.
        filtered=std::move(candidate); repeatedCount=repeated;
        return GrassCheck::Ready;
    }
    catch(...) { return fail(GrassCheck::Limit); }
}

inline bool directionalShadowMatrixValid(const std::array<float,16>& values)
{
    double matrix[4][4]{};
    for(unsigned row=0;row<4;++row)
    {
        double scale=0;
        for(unsigned column=0;column<4;++column)
        {
            const float value=values[row*4+column]; if(!std::isfinite(value)) return false;
            scale=(std::max)(scale,std::abs(double(value))); matrix[row][column]=value;
        }
        if(scale==0) return false;
        for(double& value:matrix[row]) value/=scale;
    }
    for(unsigned column=0;column<4;++column)
    {
        unsigned pivot=column;
        for(unsigned row=column+1;row<4;++row)
            if(std::abs(matrix[row][column])>std::abs(matrix[pivot][column])) pivot=row;
        if(std::abs(matrix[pivot][column])<1e-12) return false;
        for(unsigned at=column;at<4;++at) std::swap(matrix[column][at],matrix[pivot][at]);
        for(unsigned row=column+1;row<4;++row)
        {
            const double factor=matrix[row][column]/matrix[column][column];
            for(unsigned at=column+1;at<4;++at) matrix[row][at]-=factor*matrix[column][at];
        }
    }
    return true;
}
// Captured light-space draws, never a copy of OpenGL shadow-map pixels.
enum class DirectionalShadowMask { Opaque, LegacyMask, PbrMask, AvatarBlend, AvatarMask };
enum class DirectionalShadowAvatarPart { None, Body, Hair, Lashes, Skirt };

// System-avatar avatarSkinV uses a scalar weight and raw vec4 rows in three
// banks at 0,15,30. These rows already transform into this light pass's eye
// space. They must never enter objectSkin110 or receive modelView a second time.
struct DirectionalShadowAvatarPose
{
    bool enabled=false;
    std::array<std::array<float,4>,45> palette{};
    bool valid() const {
        for(const auto& row:palette) for(float value:row) if(!std::isfinite(value)) return false;
        return true;
    }
};
inline bool validDirectionalShadowAvatarWeight(float weight)
{
    // Exact terminal14 needs only rows14,29,44; every value below14 retains
    // the authored adjacent blend. No clamping or renormalization is applied.
    return std::isfinite(weight) && weight>=0 && weight<=14.f;
}
inline bool validDirectionalShadowAvatarVertex(const GrassVertex& vertex,
    const DirectionalShadowAvatarPose& pose,const std::array<float,16>& projection,
    const float* shadowTargetWidth=nullptr)
{
    if(!validDirectionalShadowAvatarWeight(vertex.weights[0])) return false;
    const auto index=static_cast<unsigned>(std::floor(vertex.weights[0]));
    const float weight=vertex.weights[0]-std::floor(vertex.weights[0]);
    std::array<float,4> position{{0,0,0,1}};
    for(unsigned axis=0;axis<3;++axis) {
        std::array<float,4> row{};
        for(unsigned lane=0;lane<4;++lane) {
            const float first=pose.palette[index+axis*15][lane];
            row[lane]=index==14?first:first+
                weight*(pose.palette[index+axis*15+1][lane]-first);
            if(!std::isfinite(row[lane])) return false;
        }
        position[axis]=row[0]*vertex.position[0]+row[1]*vertex.position[1]+
            row[2]*vertex.position[2]+row[3];
        if(!std::isfinite(position[axis])) return false;
    }
    for(unsigned row=0;row<4;++row) {
        float value=0;
        for(unsigned lane=0;lane<4;++lane) value+=projection[row*4+lane]*position[lane];
        if(!std::isfinite(value)) return false;
        if(row==0 && shadowTargetWidth &&
            !std::isfinite(.5f*(*shadowTargetWidth-1)*value)) return false;
    }
    // The normal is dead in the linked avatar shadow programs; cloth is absent.
    // Finite clip W=0 and vertices behind the light remain valid source inputs.
    return true;
}

struct DirectionalShadowDrawState
{
    DirectionalShadowMask mask=DirectionalShadowMask::Opaque;
    bool depthTest=true,depthWrite=true,depthClamp=false,cullEnabled=true;
    std::uint32_t depthFunction=0x0201,cullFace=0x0405,frontFace=0x0901;
    bool polygonOffsetFill=false;
    float polygonOffsetFactor=0,polygonOffsetUnits=0,polygonOffsetDepthUnit=0;
    float minimumAlpha=.5f;
    // AvatarBlend multiplies alpha by the linked color.a; AvatarMask does not.
    // Both use the linked target width for the stock striped alpha discard.
    // Preserve its linked value, including0: the avatar pool does not upload
    // this uniform in every shadow pass. It is independent of the map extent.
    float avatarAlpha=1,shadowTargetWidth=0;
    std::array<float,8> baseColorTransform{{1,1,0,0,0,0,0,0}};
    std::array<std::uint32_t,4> textureSwizzle{{6403,6404,6405,6406}};
    bool valid() const
    {
        if(static_cast<unsigned>(mask)>static_cast<unsigned>(DirectionalShadowMask::AvatarMask) ||
            depthFunction<0x0200 || depthFunction>0x0207 ||
            (cullFace!=0x0404 && cullFace!=0x0405) ||
            (frontFace!=0x0900 && frontFace!=0x0901) ||
            !std::isfinite(minimumAlpha) || minimumAlpha<0 || minimumAlpha>1 ||
            !std::isfinite(avatarAlpha) || !std::isfinite(shadowTargetWidth) ||
            !std::isfinite(polygonOffsetFactor) || std::abs(polygonOffsetFactor)>65536 ||
            !std::isfinite(polygonOffsetUnits) || std::abs(polygonOffsetUnits)>65536 ||
            !std::isfinite(polygonOffsetDepthUnit) ||
            (polygonOffsetFill && (polygonOffsetDepthUnit<.5f/16777215.f ||
                polygonOffsetDepthUnit>16.f/16777215.f))) return false;
        for(float value:baseColorTransform) if(!std::isfinite(value)) return false;
        for(auto selector:textureSwizzle)
            if(selector!=0 && selector!=1 && (selector<6403 || selector>6406)) return false;
        return true;
    }
};

struct DirectionalShadowParameters
{
    GrassIdentity identity;
    std::array<Extent,4> cascadeExtent{};
    // Row-major matrices multiplying column vectors. These are the actual
    // main-eye -> normalized GL shadow texture transforms, including bias.
    // Native depth-map sampling flips their normalized Y exactly once.
    std::array<std::array<float,16>,4> eyeToShadow{};
    // Existing native lighting convention: row vector * row-major matrix.
    // It is already converted to D3D depth [0,1], unlike caster/eyeToShadow
    // matrices above which multiply column vectors.
    std::array<float,16> inverseProjection{};
    std::array<float,4> clip{};
    std::array<float,3> sunDirection{{0,0,1}},moonDirection{{0,0,1}};
    float bias=0,offset=0,penumbra=1;
    bool enabled=true,sunUp=true,replaceShadows=false;
    bool mapActive(unsigned index) const { return enabled && index<4; }
    bool valid() const
    {
        if(!identity.valid() || !std::isfinite(bias) || !std::isfinite(offset) ||
            !std::isfinite(penumbra) || penumbra<0 || penumbra>65536) return false;
        for(unsigned cascade=0;cascade<4;++cascade)
        {
            const auto extent=cascadeExtent[cascade];
            if(extent.width>4096 || extent.height>4096 || !std::isfinite(clip[cascade]) ||
                (enabled && (!extent.width || !extent.height || clip[cascade]<=0 ||
                    (cascade && clip[cascade]<=clip[cascade-1])))) return false;
            // Stock shadowUtil has one shadow_res uniform for all cascades.
            // This bounded producer admits that actual equal-map contract.
            if(enabled && (extent.width!=cascadeExtent[0].width ||
                extent.height!=cascadeExtent[0].height)) return false;
            for(float value:eyeToShadow[cascade]) if(!std::isfinite(value)) return false;
            if(enabled && !directionalShadowMatrixValid(eyeToShadow[cascade])) return false;
        }
        for(float value:inverseProjection) if(!std::isfinite(value)) return false;
        if(enabled && !directionalShadowMatrixValid(inverseProjection)) return false;
        for(const auto& direction:{sunDirection,moonDirection})
        {
            float square=0;
            for(float value:direction) { if(!std::isfinite(value)) return false; square+=value*value; }
            if(!std::isfinite(square) || (enabled && square<1e-12f)) return false;
        }
        return true;
    }
};

struct DirectionalShadowCasterSource
{
    // Only Opaque permits a null texture. Normals are inactive in the stock
    // shadow programs. Static MVP already includes the actual object model;
    // object-rigged MVP is projection, with owned modelView and joint palette.
    // An enabled avatarPose instead owns raw45 light-eye rows and projection;
    // geometry.skinned remains false and its scalar is geometry.weights[0].
    GrassDrawSource geometry;
    const DirectionalShadowMaskImage* maskImage=nullptr;
    GrassDrawMatrices matrices;
    DirectionalShadowDrawState state;
    DirectionalShadowAvatarPose avatarPose;
    DirectionalShadowAvatarPart avatarPart=DirectionalShadowAvatarPart::None;
};
struct DirectionalShadowCascadeSource
{
    // A cleared, skipped cascade is complete with no draws. Missing a cascade
    // termination is not permission to present partially captured shadows.
    bool complete=false;
    const DirectionalShadowCasterSource* draws=nullptr;
    std::size_t drawCount=0;
};
struct DirectionalShadowCasterDraw
{
    GrassDraw geometry;
    GrassDrawMatrices matrices;
    DirectionalShadowDrawState state;
    DirectionalShadowAvatarPose avatarPose;
    DirectionalShadowAvatarPart avatarPart=DirectionalShadowAvatarPart::None;
};
struct DirectionalShadowCascadeDraws { std::size_t first=0,count=0; };

template<unsigned MapCount,class ParameterPacket>
class SharedShadowCasterSnapshot
{
    static_assert(MapCount==2 || MapCount==4,"Only the actual two-projector or four-directional map banks are admitted");
    ParameterPacket mParameters;
    std::array<DirectionalShadowCascadeDraws,MapCount> mCascades{};
    std::vector<GrassVertex> mVertices;
    std::vector<std::uint32_t> mIndices;
    std::vector<DirectionalShadowCasterDraw> mDraws;
    std::vector<DirectionalShadowMaskImage> mTextures;
    std::uint64_t mTextureBytes=0;
    std::size_t mGeometryReuses=0,mIndexReuses=0,mIndexSpanReuses=0,mIndexSpanSaved=0;
    bool mReady=false;
public:
    // The actual light-cull passes may replay each source caster. This bounds the
    // full draw tape. Exact shader-input geometry and exact local index tapes
    // are independently stored once across maps. Transforms/materials/palettes
    // remain per draw. Unique resources retain their bounds; no caster is dropped.
    static constexpr std::size_t maxDraws=32768;
    static constexpr std::size_t maxVertices=4*GrassSnapshot::maxVertices;
    static constexpr std::size_t maxIndices=4*GrassSnapshot::maxIndices;
    static_assert(maxVertices<=static_cast<std::size_t>((std::numeric_limits<std::int32_t>::max)()),
        "Every owned shadow vertex range must fit the signed native base vertex");
    static constexpr std::size_t maxTextures=2048;
    static constexpr std::uint64_t maxTextureBytes=512ull*1024*1024;
    void clear() { *this=SharedShadowCasterSnapshot{}; }
    bool ready() const { return mReady; }
    const GrassIdentity& identity() const { return mParameters.identity; }
    const ParameterPacket& parameters() const { return mParameters; }
    const std::array<DirectionalShadowCascadeDraws,MapCount>& cascades() const { return mCascades; }
    const std::vector<GrassVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
    const std::vector<DirectionalShadowCasterDraw>& draws() const { return mDraws; }
    const std::vector<DirectionalShadowMaskImage>& textures() const { return mTextures; }
    std::uint64_t textureBytes() const { return mTextureBytes; }
    std::size_t geometryReuses() const { return mGeometryReuses; }
    std::size_t indexReuses() const { return mIndexReuses; }
    std::size_t indexSpanReuses() const { return mIndexSpanReuses; }
    std::size_t indexSpanSavedIndices() const { return mIndexSpanSaved; }

    GrassCheck capture(const ParameterPacket& parameters,
        const std::array<DirectionalShadowCascadeSource,MapCount>& sources,
        GrassCaptureDiagnostic* diagnostic=nullptr,
        DirectionalShadowGeometryStore::IndexHasher indexHash=directionalShadowIndexTapeHash)
    {
        clear(); if(diagnostic) *diagnostic={};
        if(!parameters.identity.valid()) return GrassCheck::InvalidIdentity;
        if(!parameters.valid()) return GrassCheck::InvalidData;
        try
        {
            SharedShadowCasterSnapshot candidate; candidate.mParameters=parameters;
            struct TextureSource { const SkyTextureSnapshot* full=nullptr;
                const DirectionalShadowMaskImage* compact=nullptr; std::uint32_t selector=0; };
            std::vector<TextureSource> textureSources;
            std::unordered_multimap<std::uint64_t,GrassDraw> geometryRanges;
            struct IndexRange { std::uint32_t first=0,count=0; };
            std::unordered_multimap<std::uint64_t,IndexRange> indexRanges;
            if(!indexHash) indexHash=directionalShadowIndexTapeHash;
            DirectionalShadowIndexSpanMatcher spanMatcher(indexHash);
            std::vector<IndexRange> spanTapes;
            for(unsigned cascade=0;cascade<MapCount;++cascade)
            {
                const auto& source=sources[cascade];
                if(!source.complete || (source.drawCount && !source.draws)) return GrassCheck::Missing;
                if(!parameters.mapActive(cascade) && source.drawCount) return GrassCheck::InvalidData;
                if(!parameters.mapActive(cascade) && (!candidate.mParameters.cascadeExtent[cascade].width ||
                    !candidate.mParameters.cascadeExtent[cascade].height))
                    candidate.mParameters.cascadeExtent[cascade]={1,1};
                if(source.drawCount>maxDraws-candidate.mDraws.size())
                {
                    if(diagnostic) *diagnostic={candidate.mDraws.size(),source.drawCount,cascade,
                        "shadow-draw-count-limit",float(maxDraws)};
                    return GrassCheck::Limit;
                }
                candidate.mCascades[cascade]={candidate.mDraws.size(),source.drawCount};
                for(std::size_t index=0;index<source.drawCount;++index)
                {
                    const auto& caster=source.draws[index]; const auto& geometry=caster.geometry;
                    const auto invalid=[&](const char* attribute,std::size_t element=0,
                        std::size_t component=0,float value=0) {
                        if(diagnostic) *diagnostic={candidate.mDraws.size(),element,component,attribute,value};
                        return GrassCheck::InvalidData;
                    };
                    if(!caster.state.valid()) return invalid("shadow-state");
                    if(!geometry.resource || !geometry.revision || !geometry.vertices || !geometry.indices ||
                        !geometry.vertexCount || !geometry.indexCount) return GrassCheck::Missing;
                    if(geometry.indexCount%3) return invalid("shadow-triangle-index-count");
                    if(geometry.vertexCount>maxVertices)
                    {
                        if(diagnostic) *diagnostic={candidate.mDraws.size(),geometry.vertexCount,cascade,
                            "shadow-vertex-count-limit",float(maxVertices)};
                        return GrassCheck::Limit;
                    }
                    if(geometry.indexCount>maxIndices)
                    {
                        if(diagnostic) *diagnostic={candidate.mDraws.size(),geometry.indexCount,cascade,
                            "shadow-index-count-limit",float(maxIndices)};
                        return GrassCheck::Limit;
                    }
                    const bool avatar=caster.avatarPose.enabled;
                    const bool avatarAlpha=caster.state.mask==DirectionalShadowMask::AvatarBlend ||
                        caster.state.mask==DirectionalShadowMask::AvatarMask;
                    if(!caster.avatarPose.valid() ||
                        static_cast<unsigned>(caster.avatarPart)>static_cast<unsigned>(DirectionalShadowAvatarPart::Skirt) ||
                        avatar!=(caster.avatarPart!=DirectionalShadowAvatarPart::None) ||
                        (avatarAlpha && !avatar) ||
                        (avatar && (geometry.skinned || !caster.matrices.skin.joints.empty() ||
                            (caster.state.mask!=DirectionalShadowMask::Opaque && !avatarAlpha))))
                        return invalid("shadow-avatar-pose-or-mode");
                    if(!caster.matrices.valid() || geometry.skinned!=!caster.matrices.skin.joints.empty())
                        return invalid("shadow-matrices-palette");
                    if(!directionalShadowMatrixValid(caster.matrices.modelViewProjection) ||
                        (geometry.skinned && !directionalShadowMatrixValid(caster.matrices.modelView)))
                        return invalid("shadow-singular-draw-matrix");
                    for(float value:geometry.textureMatrix) if(!std::isfinite(value))
                        return invalid("shadow-texture-matrix");
                    for(std::size_t vertex=0;vertex<geometry.vertexCount;++vertex)
                    {
                        const auto& value=geometry.vertices[vertex];
                        for(unsigned component=0;component<3;++component)
                            if(!std::isfinite(value.position[component]))
                                return invalid("shadow-position",vertex,component,value.position[component]);
                        if(caster.state.mask!=DirectionalShadowMask::Opaque)
                            for(unsigned component=0;component<2;++component)
                                if(!std::isfinite(value.uv[component]))
                                    return invalid("shadow-uv",vertex,component,value.uv[component]);
                        if(geometry.skinned && !validSkinWeights(value.weights,caster.matrices.skin.joints.size()))
                            return invalid("shadow-skin-weight",vertex);
                        if(avatar && !validDirectionalShadowAvatarWeight(value.weights[0]))
                            return invalid("shadow-avatar-adjacent-weight",vertex,0,value.weights[0]);
                        if(avatar && !validDirectionalShadowAvatarVertex(value,caster.avatarPose,
                            caster.matrices.modelViewProjection,avatarAlpha?&caster.state.shadowTargetWidth:nullptr))
                            return invalid("shadow-avatar-transformed-position",vertex);
                    }
                    for(std::size_t at=0;at<geometry.indexCount;++at)
                        if(geometry.indices[at]>=geometry.vertexCount)
                            return invalid("shadow-index",at,0,float(geometry.indices[at]));
                    const DirectionalShadowGeometryView geometryView{geometry.vertices,
                        geometry.vertexCount,geometry.indices,geometry.indexCount,0};
                    const auto geometryHash=directionalShadowGeometryHash(geometryView);
                    const auto matches=geometryRanges.equal_range(geometryHash);
                    const GrassDraw* sharedRange=nullptr;
                    for(auto at=matches.first;at!=matches.second;++at) {
                        const auto& range=at->second;
                        const DirectionalShadowGeometryView storedView{
                            candidate.mVertices.data()+range.firstVertex,range.vertexCount,
                            candidate.mIndices.data()+range.firstIndex,range.indexCount,0};
                        if(directionalShadowGeometryEqual(geometryView,storedView)) {
                            sharedRange=&range; break;
                        }
                    }
                    if(!sharedRange && geometry.vertexCount>maxVertices-candidate.mVertices.size()) {
                        if(diagnostic) *diagnostic={candidate.mDraws.size(),geometry.vertexCount,cascade,
                            "shadow-vertex-count-limit",float(maxVertices)};
                        return GrassCheck::Limit;
                    }
                    const DirectionalShadowIndexTapeView indexView{geometry.indices,geometry.indexCount,0};
                    std::uint64_t tapeHash=0;
                    const IndexRange* sharedIndexRange=nullptr;
                    IndexRange containedRange; bool reusedSpan=false;
                    if(!sharedRange)
                    {
                        tapeHash=indexHash(indexView); const auto indexMatches=indexRanges.equal_range(tapeHash);
                        for(auto at=indexMatches.first;at!=indexMatches.second;++at) {
                            const auto& range=at->second;
                            if(directionalShadowIndexTapeEqual(indexView,
                                {candidate.mIndices.data()+range.first,range.count,0})) {
                                sharedIndexRange=&range; break;
                            }
                        }
                        DirectionalShadowIndexSpan span;
                        if(!sharedIndexRange && spanMatcher.find(indexView,[&](std::size_t tape) {
                            return candidate.mIndices.data()+spanTapes[tape].first;
                        },span)) {
                            containedRange={static_cast<std::uint32_t>(spanTapes[span.tape].first+span.offset),
                                static_cast<std::uint32_t>(span.count)};
                            sharedIndexRange=&containedRange; reusedSpan=true;
                        }
                    }
                    if(!sharedRange && !sharedIndexRange && geometry.indexCount>maxIndices-candidate.mIndices.size()) {
                        if(diagnostic) *diagnostic={candidate.mDraws.size(),geometry.indexCount,cascade,
                            "shadow-index-count-limit",float(maxIndices)};
                        return GrassCheck::Limit;
                    }
                    DirectionalShadowCasterDraw draw; draw.matrices=caster.matrices; draw.state=caster.state;
                    draw.avatarPose=caster.avatarPose; draw.avatarPart=caster.avatarPart;
                    draw.geometry.resource=geometry.resource; draw.geometry.revision=geometry.revision;
                    draw.geometry.firstVertex=sharedRange?sharedRange->firstVertex:static_cast<std::uint32_t>(candidate.mVertices.size());
                    draw.geometry.vertexCount=static_cast<std::uint32_t>(geometry.vertexCount);
                    draw.geometry.firstIndex=sharedRange?sharedRange->firstIndex:sharedIndexRange?
                        sharedIndexRange->first:static_cast<std::uint32_t>(candidate.mIndices.size());
                    draw.geometry.indexCount=static_cast<std::uint32_t>(geometry.indexCount);
                    draw.geometry.textureMatrix=geometry.textureMatrix; draw.geometry.skinned=geometry.skinned;
                    draw.geometry.textureIndex=UINT32_MAX;
                    if(caster.state.mask!=DirectionalShadowMask::Opaque)
                    {
                        if(!geometry.texture && !caster.maskImage) return GrassCheck::Missing;
                        if(geometry.texture && caster.maskImage) return invalid("shadow-mask-image-double-source");
                        const std::uint32_t selector=caster.state.textureSwizzle[3];
                        std::size_t image=0;
                        for(;image<textureSources.size();++image)
                            if(textureSources[image].full==geometry.texture &&
                                textureSources[image].compact==caster.maskImage &&
                                textureSources[image].selector==selector) break;
                        if(image==textureSources.size())
                        {
                            DirectionalShadowMaskImage packed;
                            const DirectionalShadowMaskImage* mask=caster.maskImage;
                            const auto checked=mask?mask->validate():packDirectionalShadowMask(*geometry.texture,selector,packed);
                            if(checked==SkyTextureCheck::Limit) return GrassCheck::Limit;
                            if(checked!=SkyTextureCheck::Ready) return invalid("shadow-mask-image");
                            if(!mask) mask=&packed;
                            if(mask->selector!=selector) return invalid("shadow-mask-image-selector");
                            for(image=0;image<candidate.mTextures.size();++image)
                                if(candidate.mTextures[image].resource==mask->resource &&
                                    candidate.mTextures[image].revision==mask->revision) break;
                            if(image==candidate.mTextures.size())
                            {
                                if(image>=maxTextures) return GrassCheck::Limit;
                                const auto bytes=mask->bytes();
                                if(bytes>maxTextureBytes-candidate.mTextureBytes)
                                {
                                    if(diagnostic) *diagnostic={candidate.mDraws.size(),std::size_t(bytes),cascade,
                                        "shadow-mask-byte-limit",float(maxTextureBytes)};
                                    return GrassCheck::Limit;
                                }
                                candidate.mTextureBytes+=bytes; candidate.mTextures.push_back(*mask);
                                textureSources.push_back({geometry.texture,caster.maskImage,selector});
                            }
                            else if(directionalShadowMaskContentRevision(candidate.mTextures[image])!=
                                directionalShadowMaskContentRevision(*mask)) return invalid("shadow-image-identity-conflict");
                        }
                        draw.geometry.textureIndex=static_cast<std::uint32_t>(image);
                    }
                    if(sharedRange) ++candidate.mGeometryReuses;
                    else {
                        candidate.mVertices.insert(candidate.mVertices.end(),geometry.vertices,
                            geometry.vertices+geometry.vertexCount);
                        if(sharedIndexRange) {
                            ++candidate.mIndexReuses;
                            if(reusedSpan) {
                                ++candidate.mIndexSpanReuses; candidate.mIndexSpanSaved+=geometry.indexCount;
                                indexRanges.emplace(tapeHash,containedRange);
                            }
                        }
                        else {
                            candidate.mIndices.insert(candidate.mIndices.end(),geometry.indices,
                                geometry.indices+geometry.indexCount);
                            const IndexRange range{draw.geometry.firstIndex,draw.geometry.indexCount};
                            spanMatcher.add(indexView,spanTapes.size()); spanTapes.push_back(range);
                            indexRanges.emplace(tapeHash,range);
                        }
                        geometryRanges.emplace(geometryHash,draw.geometry);
                    }
                    candidate.mDraws.push_back(std::move(draw));
                }
            }
            candidate.mReady=true; *this=std::move(candidate); return GrassCheck::Ready;
        }
        catch(...) { return GrassCheck::Limit; }
    }
};
using DirectionalShadowSnapshot=SharedShadowCasterSnapshot<4,DirectionalShadowParameters>;
}
