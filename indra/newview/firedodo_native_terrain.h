// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include "firedodo_native_mip_bytes.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>
#include <utility>
#include <vector>

namespace firedodo_native
{
enum class TerrainMode { LegacyTextures, PbrMaterials };
enum class TerrainPaintMode { HeightBlend, PaintMap };
enum class TerrainTextureFormat { LinearRGBA8, SRGBA8, LinearRGBA32F };
enum class TerrainTextureWrap { Clamp, Repeat, Mirror };
enum class TerrainTextureFilter { Point, Linear, Trilinear };
enum class TerrainTextureComponent { Red, Green, Blue, Alpha, Zero, One };
enum class TerrainCheck { Ready, Missing, InvalidIdentity, Unsupported, Limit, InvalidData };

enum class TerrainTextureRole
{
    LegacyDetail0, LegacyDetail1, LegacyDetail2, LegacyDetail3, AlphaRamp,
    BaseColor0, BaseColor1, BaseColor2, BaseColor3,
    Normal0, Normal1, Normal2, Normal3,
    MetalRough0, MetalRough1, MetalRough2, MetalRough3,
    Emissive0, Emissive1, Emissive2, Emissive3,
    PaintMap
};

struct TerrainIdentity
{
    Id frame=0, epoch=0, resource=0, revision=0;
    bool valid() const { return frame && epoch && resource && revision; }
};

struct TerrainTextureMip
{
    std::uint32_t width=0, height=0;
    MipByteBuffer bytes;
};

struct TerrainTexture
{
    Id resource=0, revision=0;
    TerrainTextureRole role=TerrainTextureRole::LegacyDetail0;
    TerrainTextureFormat format=TerrainTextureFormat::LinearRGBA8;
    TerrainTextureWrap u=TerrainTextureWrap::Repeat, v=TerrainTextureWrap::Repeat;
    TerrainTextureFilter filter=TerrainTextureFilter::Linear;
    // The effective sampled channels. Keeping this explicit preserves GL
    // single-channel assets such as the terrain alpha ramp without rewriting
    // their owned texels.
    std::array<TerrainTextureComponent,4> swizzle{{TerrainTextureComponent::Red,
        TerrainTextureComponent::Green,TerrainTextureComponent::Blue,
        TerrainTextureComponent::Alpha}};
    // Zero-based inclusive final mip. The producer must explicitly limit a
    // chain that stops before 1x1 so native code never invents GL mips.
    bool hasLastMip=false;
    std::uint32_t lastMip=0;
    std::vector<TerrainTextureMip> mips;

    static constexpr std::uint64_t maxBytes=64ull*1024*1024;

    TerrainCheck validate() const
    {
        if(!resource || !revision) return TerrainCheck::InvalidIdentity;
        if(static_cast<unsigned>(role)>static_cast<unsigned>(TerrainTextureRole::PaintMap)
            || static_cast<unsigned>(format)>static_cast<unsigned>(TerrainTextureFormat::LinearRGBA32F)
            || static_cast<unsigned>(u)>static_cast<unsigned>(TerrainTextureWrap::Mirror)
            || static_cast<unsigned>(v)>static_cast<unsigned>(TerrainTextureWrap::Mirror)
            || static_cast<unsigned>(filter)>2) return TerrainCheck::Unsupported;
        for(const auto component:swizzle)
            if(static_cast<unsigned>(component)>static_cast<unsigned>(TerrainTextureComponent::One))
                return TerrainCheck::Unsupported;
        if(mips.empty()) return TerrainCheck::Missing;
        if(mips.size()>14) return TerrainCheck::Limit;
        if(hasLastMip && (lastMip>=14 || mips.size()!=std::size_t(lastMip)+1))
            return TerrainCheck::InvalidData;
        const std::uint64_t stride=format==TerrainTextureFormat::LinearRGBA32F ? 16 : 4;
        std::uint64_t total=0;
        std::uint32_t width=mips.front().width, height=mips.front().height;
        for(std::size_t level=0;level<mips.size();++level)
        {
            const auto& mip=mips[level];
            if(!mip.width || !mip.height) return TerrainCheck::InvalidData;
            if(mip.width>8192 || mip.height>8192) return TerrainCheck::Limit;
            if(mip.width!=width || mip.height!=height) return TerrainCheck::InvalidData;
            const std::uint64_t bytes=std::uint64_t(width)*height*stride;
            if(bytes>maxBytes-total) return TerrainCheck::Limit;
            if(mip.bytes.size()!=bytes) return TerrainCheck::InvalidData;
            total+=bytes;
            if(format==TerrainTextureFormat::LinearRGBA32F)
                for(std::size_t at=0;at<mip.bytes.size();at+=sizeof(float))
                {
                    float value=0.f;
                    std::memcpy(&value,mip.bytes.data()+at,sizeof(value));
                    if(!std::isfinite(value)) return TerrainCheck::InvalidData;
                }
            if(width==1 && height==1 && level+1<mips.size()) return TerrainCheck::InvalidData;
            width=width>1 ? width/2 : 1;
            height=height>1 ? height/2 : 1;
        }
        if(filter==TerrainTextureFilter::Trilinear && !hasLastMip
            && (mips.back().width!=1 || mips.back().height!=1))
            return TerrainCheck::InvalidData;
        return TerrainCheck::Ready;
    }
};

inline std::uint64_t terrainTextureContentRevision(const TerrainTexture& texture)
{
    std::uint64_t hash=1469598103934665603ull;
    const auto byte=[&](std::uint8_t value) { hash^=value; hash*=1099511628211ull; };
    const auto word=[&](std::uint64_t value) {
        for(unsigned shift=0;shift<64;shift+=8) byte(static_cast<std::uint8_t>(value>>shift));
    };
    word(static_cast<unsigned>(texture.role)); word(static_cast<unsigned>(texture.format));
    word(static_cast<unsigned>(texture.u)); word(static_cast<unsigned>(texture.v));
    word(static_cast<unsigned>(texture.filter));
    for(const auto component:texture.swizzle) word(static_cast<unsigned>(component));
    word(texture.hasLastMip); word(texture.lastMip); word(texture.mips.size());
    for(const auto& mip:texture.mips)
    {
        word(mip.width); word(mip.height); word(mip.bytes.size());
        for(const auto value:mip.bytes) byte(value);
    }
    return hash ? hash : 1;
}

inline void shareTerrainTextureMips(TerrainTexture& texture)
{
    for(auto& mip:texture.mips) mip.bytes.share();
}

inline bool sameTerrainTexturePixels(const TerrainTexture& a,const TerrainTexture& b) noexcept
{
    if(a.resource!=b.resource || a.format!=b.format || a.hasLastMip!=b.hasLastMip ||
        a.lastMip!=b.lastMip || a.mips.size()!=b.mips.size()) return false;
    for(std::size_t at=0;at<a.mips.size();++at)
        if(a.mips[at].width!=b.mips[at].width || a.mips[at].height!=b.mips[at].height ||
            a.mips[at].bytes!=b.mips[at].bytes) return false;
    return true;
}

struct TerrainMaterialSlot
{
    std::array<float,4> baseColor{{1.f,1.f,1.f,1.f}};
    float metallic=1.f;
    float roughness=1.f;
    std::array<float,3> emissive{{0.f,0.f,0.f}};
    float minimumAlpha=0.f;
    std::array<float,2> offset{{0.f,0.f}};
    std::array<float,2> scale{{1.f,1.f}};
    float rotation=0.f;
};

struct TerrainMaterialState
{
    TerrainMode mode=TerrainMode::LegacyTextures;
    TerrainPaintMode paint=TerrainPaintMode::HeightBlend;
    // Exact viewer levels: -4=base color, -3=metal/rough, -2=normal,
    // -1=occlusion, 0=emissive. Shader permutations and capture use this ABI.
    std::int32_t pbrDetailMode=0;
    std::uint32_t pbrPlanarSampleCount=1;
    float pbrTriplanarBlendFactor=4.f;
    float legacyDetailScale=1.f/16.f;
    float pbrDetailScale=1.f;
    float regionScale=256.f;
    std::array<float,4> objectPlaneS{{0.f,0.f,0.f,0.f}};
    std::array<float,4> objectPlaneT{{0.f,0.f,0.f,0.f}};
    std::array<TerrainMaterialSlot,4> slots;
    // Parcel-ownership overlays are a separate dynamic pass and cannot be
    // silently flattened into the initial terrain contract.
    bool parcelOwnershipOverlay=false;

    TerrainCheck validate() const
    {
        if(static_cast<unsigned>(mode)>1 || static_cast<unsigned>(paint)>1)
            return TerrainCheck::Unsupported;
        if(parcelOwnershipOverlay || pbrDetailMode<-4 || pbrDetailMode>0 ||
           (pbrPlanarSampleCount!=1 && pbrPlanarSampleCount!=3)) return TerrainCheck::Unsupported;
        const auto finite=[](float value) { return std::isfinite(value); };
        if(!finite(legacyDetailScale) || !finite(pbrDetailScale) || !finite(regionScale)
            || !finite(pbrTriplanarBlendFactor) || legacyDetailScale<=0.f ||
            pbrDetailScale<=0.f || regionScale<=0.f || pbrTriplanarBlendFactor<=0.f)
            return TerrainCheck::InvalidData;
        for(const float value:objectPlaneS) if(!finite(value)) return TerrainCheck::InvalidData;
        for(const float value:objectPlaneT) if(!finite(value)) return TerrainCheck::InvalidData;
        for(const auto& slot:slots)
        {
            for(const float value:slot.baseColor) if(!finite(value)) return TerrainCheck::InvalidData;
            for(const float value:slot.emissive) if(!finite(value)) return TerrainCheck::InvalidData;
            for(const float value:slot.offset) if(!finite(value)) return TerrainCheck::InvalidData;
            for(const float value:slot.scale) if(!finite(value)) return TerrainCheck::InvalidData;
            if(!finite(slot.metallic) || !finite(slot.roughness) || !finite(slot.minimumAlpha)
                || !finite(slot.rotation) || slot.metallic<0.f || slot.metallic>1.f
                || slot.roughness<0.f || slot.roughness>1.f
                || slot.minimumAlpha<0.f)
                return TerrainCheck::InvalidData;
        }
        return TerrainCheck::Ready;
    }
};

struct TerrainVertex
{
    std::array<float,3> position{{0.f,0.f,0.f}};
    std::array<float,3> normal{{0.f,0.f,1.f}};
    std::array<float,4> tangent{{1.f,0.f,0.f,1.f}};
    std::array<float,2> uv0{{0.f,0.f}};
    std::array<float,2> uv1{{0.f,0.f}};
};

struct TerrainDrawSource
{
    Id resource=0, revision=0;
    const TerrainVertex* vertices=nullptr;
    std::size_t vertexCount=0;
    const std::uint32_t* indices=nullptr;
    std::size_t indexCount=0;
    std::uint32_t firstIndex=0, selectedIndexCount=0, baseVertex=0;
    std::array<float,16> model{{1.f,0.f,0.f,0.f, 0.f,1.f,0.f,0.f,
                               0.f,0.f,1.f,0.f, 0.f,0.f,0.f,1.f}};
    std::array<float,16> previousModel{{1.f,0.f,0.f,0.f, 0.f,1.f,0.f,0.f,
                                       0.f,0.f,1.f,0.f, 0.f,0.f,0.f,1.f}};
    bool historyValid=false;
    bool primitiveRestart=false;
};

struct TerrainDraw
{
    Id resource=0, revision=0;
    std::uint32_t firstIndex=0, indexCount=0;
    std::array<float,16> model{};
    std::array<float,16> previousModel{};
    bool historyValid=false;
    // Index of the deep-owned material/texture batch for this draw. All
    // batches share one geometry generation and native depth target.
    std::uint32_t materialBatch=0;
};

struct TerrainDrawMatrices
{
    // Row-major storage, column-vector multiplication in HLSL.
    std::array<float,16> modelViewProjection{};
    std::array<float,16> modelView{};
    std::array<float,16> normalTransform{};
    bool valid() const
    {
        for(float value:modelViewProjection) if(!std::isfinite(value)) return false;
        for(float value:modelView) if(!std::isfinite(value)) return false;
        for(float value:normalTransform) if(!std::isfinite(value)) return false;
        return true;
    }
};

struct TerrainFrameView
{
    std::uint32_t width=0,height=0;
    std::array<float,4> clear{{0.f,0.f,0.f,0.f}};
    std::vector<TerrainDrawMatrices> matrices;
    bool valid(std::size_t draws) const
    {
        if(!width || !height || width>4096 || height>4096 || matrices.size()!=draws) return false;
        for(float value:clear) if(!std::isfinite(value)) return false;
        for(const auto& value:matrices) if(!value.valid()) return false;
        return true;
    }
};

struct TerrainPlaneParity
{
    std::uint64_t pixels=0,coveredPixels=0,mismatchedPixels=0;
    double meanAbsoluteError=0;
    float maximumError=0;
    bool finite=true;
    bool valid() const { return pixels && coveredPixels && finite; }
    bool matches() const { return valid() && !mismatchedPixels; }
    bool withinRasterEdgeBudget(std::uint64_t pixelBudget,double fractionBudget,
                                float errorBudget) const
    {
        return valid() && std::isfinite(fractionBudget) && fractionBudget>=0 &&
            std::isfinite(errorBudget) && errorBudget>=0 &&
            mismatchedPixels<=pixelBudget &&
            double(mismatchedPixels)/double(coveredPixels)<=fractionBudget &&
            maximumError<=errorBudget;
    }
};

struct TerrainParityReference
{
    std::uint32_t width=0,height=0;
    std::array<std::vector<float>,3> before;
    std::vector<float> depth;
    bool valid() const
    {
        if(!width || !height) return false;
        const std::size_t pixels=std::size_t(width)*height;
        const std::size_t values=std::size_t(width)*height*4;
        return values<=std::size_t(16777216)*4 &&
            before[0].size()==values && before[1].size()==values && before[2].size()==values &&
            depth.size()==pixels;
    }
};

// Build the exact visibility mask for the OpenGL terrain pass. A pixel belongs
// to the reference only when at least one MRT component changed between the
// snapshots immediately before and after that pass. This excludes terrain that
// the isolated D3D12 diagnostic draws behind existing scene depth, while still
// exposing pixels that OpenGL drew but D3D12 failed to cover.
inline bool buildTerrainChangeMask(const std::array<std::vector<float>,3>& before,
                                   const std::array<std::vector<float>,3>& after,
                                   std::uint32_t width,std::uint32_t height,
                                   std::vector<float>& coverage)
{
    coverage.clear();
    if(!width || !height) return false;
    const std::size_t pixels=std::size_t(width)*height;
    const std::size_t values=pixels*4;
    if(pixels>16777216) return false;
    for(unsigned plane=0;plane<3;++plane)
        if(before[plane].size()!=values || after[plane].size()!=values) return false;
    coverage.assign(values,0.f);
    for(std::size_t pixel=0;pixel<pixels;++pixel)
    {
        const std::size_t offset=pixel*4;
        bool changed=false;
        for(unsigned plane=0;plane<3;++plane) for(unsigned component=0;component<4;++component)
        {
            const float oldValue=before[plane][offset+component];
            const float newValue=after[plane][offset+component];
            if(!std::isfinite(oldValue) || !std::isfinite(newValue)) return false;
            changed=changed || oldValue!=newValue;
        }
        if(changed) coverage[offset+3]=1.f;
    }
    return true;
}

// Remove the one-pixel boundary of an exact MRT-change mask.  This separates
// API raster/sample ownership at triangle and alpha-cutout silhouettes from
// shader arithmetic over pixels whose complete 3x3 neighbourhood is covered.
inline bool erodeTerrainCoverageMask(const std::vector<float>& coverage,
                                     std::uint32_t width,std::uint32_t height,
                                     std::vector<float>& interior)
{
    interior.clear();
    if(width<3 || height<3) return false;
    const std::size_t pixels=std::size_t(width)*height;
    if(pixels>16777216 || coverage.size()!=pixels*4) return false;
    interior.assign(pixels*4,0.f);
    auto covered=[&](std::uint32_t x,std::uint32_t y)
    {
        const std::size_t offset=(std::size_t(y)*width+x)*4;
        bool value=false;
        for(unsigned component=0;component<4;++component)
        {
            const float sample=coverage[offset+component];
            if(!std::isfinite(sample)) return -1;
            value=value || std::abs(sample)>1e-7f;
        }
        return value?1:0;
    };
    for(std::uint32_t y=1;y+1<height;++y) for(std::uint32_t x=1;x+1<width;++x)
    {
        bool keep=true;
        for(int dy=-1;dy<=1 && keep;++dy) for(int dx=-1;dx<=1;++dx)
        {
            const int state=covered(static_cast<std::uint32_t>(int(x)+dx),
                                    static_cast<std::uint32_t>(int(y)+dy));
            if(state<0) return false;
            keep=keep && state!=0;
        }
        if(keep) interior[(std::size_t(y)*width+x)*4+3]=1.f;
    }
    return true;
}

// Compare one bottom-row-first RGBA plane against a native result, using an
// externally supplied exact coverage mask.
inline bool compareTerrainPlane(const std::vector<float>& reference,
                                const std::vector<float>& actual,
                                const std::vector<float>& coverage,
                                std::uint32_t width,std::uint32_t height,
                                float tolerance,TerrainPlaneParity& stats)
{
    stats={};
    if(!width || !height || !std::isfinite(tolerance) || tolerance<0) return false;
    const std::size_t pixels=std::size_t(width)*height;
    if(pixels>16777216 || reference.size()!=pixels*4 || actual.size()!=pixels*4
        || coverage.size()!=pixels*4) return false;
    stats.pixels=pixels;
    double absoluteError=0;
    for(std::size_t pixel=0;pixel<pixels;++pixel)
    {
        const std::size_t offset=pixel*4;
        bool covered=false;
        for(unsigned component=0;component<4;++component)
        {
            const float mask=coverage[offset+component];
            if(!std::isfinite(mask)) { stats.finite=false; return false; }
            covered=covered || std::abs(mask)>1e-7f;
        }
        if(!covered) continue;
        ++stats.coveredPixels;
        bool mismatch=false;
        for(unsigned component=0;component<4;++component)
        {
            const float expected=reference[offset+component],value=actual[offset+component];
            const float error=std::abs(expected-value);
            stats.finite=stats.finite && std::isfinite(expected) && std::isfinite(value)
                && std::isfinite(error);
            if(std::isfinite(error))
            {
                absoluteError+=error;
                stats.maximumError=std::max(stats.maximumError,error);
            }
            mismatch=mismatch || !std::isfinite(error) || error>tolerance;
        }
        stats.mismatchedPixels+=mismatch;
    }
    if(stats.coveredPixels)
        stats.meanAbsoluteError=absoluteError/(double(stats.coveredPixels)*4.0);
    return stats.valid();
}

// Compare scalar GL/D3D depth over the same exact color-change coverage used
// by the MRT parity check. Both inputs use OpenGL's bottom-row-first ordering.
inline bool compareTerrainDepth(const std::vector<float>& reference,
                                const std::vector<float>& actual,
                                const std::vector<float>& coverage,
                                std::uint32_t width,std::uint32_t height,
                                float tolerance,TerrainPlaneParity& stats)
{
    stats={};
    if(!width || !height || !std::isfinite(tolerance) || tolerance<0) return false;
    const std::size_t pixels=std::size_t(width)*height;
    if(pixels>16777216 || reference.size()!=pixels || actual.size()!=pixels ||
       coverage.size()!=pixels*4) return false;
    stats.pixels=pixels;
    double absoluteError=0;
    for(std::size_t pixel=0;pixel<pixels;++pixel)
    {
        bool covered=false;
        for(unsigned component=0;component<4;++component)
        {
            const float value=coverage[pixel*4+component];
            if(!std::isfinite(value)) { stats.finite=false; return false; }
            covered=covered || value!=0;
        }
        if(!covered) continue;
        const float expected=reference[pixel],observed=actual[pixel];
        if(!std::isfinite(expected) || !std::isfinite(observed))
        {
            stats.finite=false;
            return false;
        }
        const float error=std::abs(expected-observed);
        absoluteError+=error;
        stats.maximumError=std::max(stats.maximumError,error);
        stats.mismatchedPixels+=error>tolerance;
        ++stats.coveredPixels;
    }
    if(stats.coveredPixels)
        stats.meanAbsoluteError=absoluteError/double(stats.coveredPixels);
    return stats.valid();
}

struct TerrainDepthCodeDistribution
{
    static constexpr std::array<std::uint32_t,9> thresholds={{1,2,4,8,16,32,64,256,1024}};
    std::uint64_t coveredPixels=0;
    std::array<std::uint64_t,thresholds.size()> above{};
    double meanCodes=0;
    std::uint32_t maximumCodes=0;
    bool finite=true;
    bool valid() const { return coveredPixels && finite; }
};

// Express GL D24 and native D32 disagreement in normalized 24-bit depth codes.
// This reveals a broad sub-code/interpolation offset independently from the
// sparse large errors produced when APIs select opposite raster-edge samples.
inline bool terrainDepthCodeDistribution(const std::vector<float>& reference,
                                         const std::vector<float>& actual,
                                         const std::vector<float>& coverage,
                                         std::uint32_t width,std::uint32_t height,
                                         TerrainDepthCodeDistribution& stats)
{
    stats={};
    if(!width || !height) return false;
    const std::size_t pixels=std::size_t(width)*height;
    if(pixels>16777216 || reference.size()!=pixels || actual.size()!=pixels ||
       coverage.size()!=pixels*4) return false;
    constexpr double maximumCode=16777215.0;
    double codeTotal=0;
    for(std::size_t pixel=0;pixel<pixels;++pixel)
    {
        bool covered=false;
        for(unsigned component=0;component<4;++component)
        {
            const float value=coverage[pixel*4+component];
            if(!std::isfinite(value)) { stats.finite=false; return false; }
            covered=covered || value!=0;
        }
        if(!covered) continue;
        const float expected=reference[pixel],observed=actual[pixel];
        if(!std::isfinite(expected) || !std::isfinite(observed) ||
           expected<0 || expected>1 || observed<0 || observed>1)
        {
            stats.finite=false;
            return false;
        }
        const auto expectedCode=static_cast<std::int64_t>(std::llround(double(expected)*maximumCode));
        const auto observedCode=static_cast<std::int64_t>(std::llround(double(observed)*maximumCode));
        const auto signedDifference=expectedCode-observedCode;
        const auto difference=static_cast<std::uint32_t>(signedDifference<0?-signedDifference:signedDifference);
        codeTotal+=difference;
        stats.maximumCodes=std::max(stats.maximumCodes,difference);
        for(std::size_t index=0;index<stats.thresholds.size();++index)
            stats.above[index]+=difference>stats.thresholds[index];
        ++stats.coveredPixels;
    }
    if(stats.coveredPixels) stats.meanCodes=codeTotal/double(stats.coveredPixels);
    return stats.valid();
}

inline std::array<float,16> terrainMatrixFromOpenGL(const std::array<float,16>& columnMajor)
{
    std::array<float,16> output{};
    for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
        output[row*4+column]=columnMajor[column*4+row];
    return output;
}

inline std::array<float,16> terrainClipFromOpenGL(const std::array<float,16>& columnMajor)
{
    auto output=terrainMatrixFromOpenGL(columnMajor);
    // OpenGL [-w,w] to D3D [0,w] clip depth.
    for(unsigned column=0;column<4;++column)
        output[8+column]=.5f*output[8+column]+.5f*output[12+column];
    return output;
}

// Geometry-only milestone used before texture readback is allowed into the
// viewer. It still owns every byte and uses the same bounded draw format as
// the complete material snapshot below.
class TerrainGeometrySnapshot
{
public:
    static constexpr std::size_t maxDraws=1024;
    static constexpr std::size_t maxVertices=262144;
    static constexpr std::size_t maxIndices=786432;

    TerrainCheck capture(const TerrainIdentity& identity,
                         const TerrainDrawSource* sources, std::size_t sourceCount)
    {
        clear();
        if(!identity.valid()) return mStatus=TerrainCheck::InvalidIdentity;
        if(!sources || !sourceCount) return mStatus=TerrainCheck::Missing;
        if(sourceCount>maxDraws) return mStatus=TerrainCheck::Limit;
        std::size_t totalVertices=0,totalIndices=0;
        for(std::size_t i=0;i<sourceCount;++i)
        {
            const auto check=validate(sources[i],totalVertices,totalIndices);
            if(check!=TerrainCheck::Ready) return mStatus=check;
            totalVertices+=sources[i].vertexCount;
            totalIndices+=sources[i].selectedIndexCount;
        }
        mIdentity=identity;
        mVertices.reserve(totalVertices); mIndices.reserve(totalIndices); mDraws.reserve(sourceCount);
        for(std::size_t i=0;i<sourceCount;++i)
        {
            const auto& source=sources[i];
            const auto vertexBase=static_cast<std::uint32_t>(mVertices.size());
            const auto first=static_cast<std::uint32_t>(mIndices.size());
            mVertices.insert(mVertices.end(),source.vertices,source.vertices+source.vertexCount);
            for(std::size_t at=0;at<source.selectedIndexCount;++at)
                mIndices.push_back(vertexBase+source.baseVertex+source.indices[source.firstIndex+at]);
            mDraws.push_back({source.resource,source.revision,first,source.selectedIndexCount,
                source.model,source.previousModel,source.historyValid});
        }
        return mStatus=TerrainCheck::Ready;
    }
    void clear()
    { mStatus=TerrainCheck::Missing; mIdentity={}; mVertices.clear(); mIndices.clear(); mDraws.clear(); }
    bool ready() const { return mStatus==TerrainCheck::Ready; }
    bool readyFor(Id frame,Id epoch) const
    { return ready() && mIdentity.frame==frame && mIdentity.epoch==epoch; }
    TerrainCheck status() const { return mStatus; }
    const TerrainIdentity& identity() const { return mIdentity; }
    const std::vector<TerrainVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
    const std::vector<TerrainDraw>& draws() const { return mDraws; }

private:
    static bool finite(const TerrainVertex& vertex)
    {
        for(const float value:vertex.position) if(!std::isfinite(value)) return false;
        for(const float value:vertex.normal) if(!std::isfinite(value)) return false;
        for(const float value:vertex.tangent) if(!std::isfinite(value)) return false;
        for(const float value:vertex.uv0) if(!std::isfinite(value)) return false;
        for(const float value:vertex.uv1) if(!std::isfinite(value)) return false;
        return true;
    }
    static bool finite(const std::array<float,16>& matrix)
    { for(const float value:matrix) if(!std::isfinite(value)) return false; return true; }
    static TerrainCheck validate(const TerrainDrawSource& source,
                                 std::size_t priorVertices,std::size_t priorIndices)
    {
        if(!source.resource || !source.revision) return TerrainCheck::InvalidIdentity;
        if(source.primitiveRestart) return TerrainCheck::Unsupported;
        if(!source.vertices || !source.vertexCount || !source.indices || !source.indexCount
            || !source.selectedIndexCount) return TerrainCheck::Missing;
        if(source.selectedIndexCount%3 || source.firstIndex>source.indexCount
            || source.selectedIndexCount>source.indexCount-source.firstIndex)
            return TerrainCheck::InvalidData;
        if(source.vertexCount>maxVertices-priorVertices
            || source.selectedIndexCount>maxIndices-priorIndices) return TerrainCheck::Limit;
        if(!finite(source.model) || !finite(source.previousModel)) return TerrainCheck::InvalidData;
        for(std::size_t vertex=0;vertex<source.vertexCount;++vertex)
            if(!finite(source.vertices[vertex])) return TerrainCheck::InvalidData;
        for(std::size_t at=0;at<source.selectedIndexCount;++at)
            if(std::uint64_t(source.baseVertex)+source.indices[source.firstIndex+at]>=source.vertexCount)
                return TerrainCheck::InvalidData;
        return TerrainCheck::Ready;
    }

    TerrainCheck mStatus=TerrainCheck::Missing;
    TerrainIdentity mIdentity{};
    std::vector<TerrainVertex> mVertices;
    std::vector<std::uint32_t> mIndices;
    std::vector<TerrainDraw> mDraws;
};

// CPU-owned producer/consumer boundary for the future native terrain pass.
// It deliberately captures the exact mip/sampler interpretation and copies
// face geometry per draw. The first contract favors deterministic ownership
// over deduplication; no viewer or GL lifetime survives capture().
class TerrainSnapshot
{
    struct MaterialBatch
    {
        TerrainMaterialState material;
        std::vector<TerrainTexture> textures;
    };
public:
    static constexpr std::size_t maxDraws=1024;
    static constexpr std::size_t maxVertices=262144;
    static constexpr std::size_t maxIndices=786432;
    static constexpr std::size_t maxTextures=22;
    // 64*22 sampler descriptors stays below the D3D12 shader-visible heap
    // limit, while geometry retains the existing whole-generation bounds.
    static constexpr std::size_t maxMaterialBatches=64;
    // Keep the original one-packet maximum texture budget even when region
    // pools are combined, rather than multiplying it by the batch bound.
    static constexpr std::uint64_t maxTextureBytes=maxTextures*TerrainTexture::maxBytes;

    TerrainCheck capture(const TerrainIdentity& identity,
                         const TerrainMaterialState& material,
                         const TerrainTexture* textures, std::size_t textureCount,
                         const TerrainDrawSource* sources, std::size_t sourceCount)
    {
        clear();
        if(!identity.valid()) return mStatus=TerrainCheck::InvalidIdentity;
        const auto materialCheck=material.validate();
        if(materialCheck!=TerrainCheck::Ready) return mStatus=materialCheck;
        if(!textures || !textureCount || !sources || !sourceCount) return mStatus=TerrainCheck::Missing;
        if(textureCount>maxTextures || sourceCount>maxDraws) return mStatus=TerrainCheck::Limit;

        std::array<bool,maxTextures> seen{};
        for(std::size_t i=0;i<textureCount;++i)
        {
            const auto check=textures[i].validate();
            if(check!=TerrainCheck::Ready) return mStatus=check;
            const auto role=static_cast<unsigned>(textures[i].role);
            if(role>=seen.size()) return mStatus=TerrainCheck::Unsupported;
            if(seen[role]) return mStatus=TerrainCheck::InvalidData;
            seen[role]=true;
        }
        if(!requiredTexturesPresent(material,seen)) return mStatus=TerrainCheck::Missing;

        std::size_t totalVertices=0,totalIndices=0;
        for(std::size_t i=0;i<sourceCount;++i)
        {
            const auto& source=sources[i];
            if(!source.resource || !source.revision) return mStatus=TerrainCheck::InvalidIdentity;
            if(source.primitiveRestart) return mStatus=TerrainCheck::Unsupported;
            if(!source.vertices || !source.vertexCount || !source.indices || !source.indexCount
                || !source.selectedIndexCount) return mStatus=TerrainCheck::Missing;
            if(source.selectedIndexCount%3) return mStatus=TerrainCheck::InvalidData;
            if(source.firstIndex>source.indexCount
                || source.selectedIndexCount>source.indexCount-source.firstIndex)
                return mStatus=TerrainCheck::InvalidData;
            if(source.vertexCount>maxVertices-totalVertices
                || source.selectedIndexCount>maxIndices-totalIndices)
                return mStatus=TerrainCheck::Limit;
            if(!finite(source.model) || !finite(source.previousModel)) return mStatus=TerrainCheck::InvalidData;
            for(std::size_t vertex=0;vertex<source.vertexCount;++vertex)
                if(!finite(source.vertices[vertex])) return mStatus=TerrainCheck::InvalidData;
            for(std::size_t at=0;at<source.selectedIndexCount;++at)
            {
                const std::uint64_t index=std::uint64_t(source.baseVertex)
                    + source.indices[source.firstIndex+at];
                if(index>=source.vertexCount) return mStatus=TerrainCheck::InvalidData;
            }
            totalVertices+=source.vertexCount;
            totalIndices+=source.selectedIndexCount;
        }

        mIdentity=identity;
        mMaterial=material;
        mTextures.assign(textures,textures+textureCount);
        mVertices.reserve(totalVertices);
        mIndices.reserve(totalIndices);
        mDraws.reserve(sourceCount);
        for(std::size_t i=0;i<sourceCount;++i)
        {
            const auto& source=sources[i];
            const auto vertexBase=static_cast<std::uint32_t>(mVertices.size());
            const auto first=static_cast<std::uint32_t>(mIndices.size());
            mVertices.insert(mVertices.end(),source.vertices,source.vertices+source.vertexCount);
            for(std::size_t at=0;at<source.selectedIndexCount;++at)
                mIndices.push_back(vertexBase+source.baseVertex+source.indices[source.firstIndex+at]);
            mDraws.push_back({source.resource,source.revision,first,source.selectedIndexCount,
                source.model,source.previousModel,source.historyValid});
        }
        return mStatus=TerrainCheck::Ready;
    }

    // Append another independently captured terrain pool from the same frame.
    // Firestorm owns one LLDrawPoolTerrain per terrain texture/region, so a
    // main-view terrain generation can span several snapshots.  The combined
    // native producer is valid only while all pools share the exact material
    // and sampled texture interpretation; incompatible pools fail closed
    // rather than being drawn with the first pool's resources.
    TerrainCheck appendCompatible(const TerrainSnapshot& source)
    {
        if(!ready() || !source.ready() || mIdentity.frame!=source.mIdentity.frame)
            return TerrainCheck::InvalidIdentity;
        if(materialBatchCount()!=1 || source.materialBatchCount()!=1)
            return TerrainCheck::Unsupported;
        if(!sameMaterial(mMaterial,source.mMaterial) ||
           mTextures.size()!=source.mTextures.size()) return TerrainCheck::Unsupported;
        for(std::size_t index=0;index<mTextures.size();++index)
            if(!sameTexture(mTextures[index],source.mTextures[index]))
                return TerrainCheck::Unsupported;
        if(source.mDraws.size()>maxDraws-mDraws.size() ||
           source.mVertices.size()>maxVertices-mVertices.size() ||
           source.mIndices.size()>maxIndices-mIndices.size()) return TerrainCheck::Limit;

        const auto vertexBase=static_cast<std::uint32_t>(mVertices.size());
        const auto indexBase=static_cast<std::uint32_t>(mIndices.size());
        mVertices.insert(mVertices.end(),source.mVertices.begin(),source.mVertices.end());
        mIndices.reserve(mIndices.size()+source.mIndices.size());
        for(const auto value:source.mIndices) mIndices.push_back(vertexBase+value);
        mDraws.reserve(mDraws.size()+source.mDraws.size());
        for(auto draw:source.mDraws)
        {
            draw.firstIndex+=indexBase;
            mDraws.push_back(std::move(draw));
        }
        return TerrainCheck::Ready;
    }

    // Region pools need not share texture assets or object-plane offsets.
    // Preserve each legacy/PBR pool's sampled interpretation instead of dropping it or
    // rendering its geometry with the first pool's material. Validation is
    // transactional; no bytes are appended on identity/type/limit failure.
    TerrainCheck appendMaterialPools(const TerrainSnapshot& source)
    {
        if(!ready() || !source.ready() || this==&source ||
           mIdentity.frame!=source.mIdentity.frame)
            return TerrainCheck::InvalidIdentity;
        if(materialBatchCount()>maxMaterialBatches-source.materialBatchCount() ||
           source.mDraws.size()>maxDraws-mDraws.size() ||
           source.mVertices.size()>maxVertices-mVertices.size() ||
           source.mIndices.size()>maxIndices-mIndices.size() ||
           source.textureBytes()>maxTextureBytes-textureBytes()) return TerrainCheck::Limit;
        const auto vertexBase=static_cast<std::uint32_t>(mVertices.size());
        const auto indexBase=static_cast<std::uint32_t>(mIndices.size());
        const auto materialBase=static_cast<std::uint32_t>(materialBatchCount());
        mAdditionalMaterials.reserve(mAdditionalMaterials.size()+source.materialBatchCount());
        for(std::size_t batch=0;batch<source.materialBatchCount();++batch)
            mAdditionalMaterials.push_back({source.materialAt(batch),source.texturesAt(batch)});
        mVertices.insert(mVertices.end(),source.mVertices.begin(),source.mVertices.end());
        mIndices.reserve(mIndices.size()+source.mIndices.size());
        for(const auto value:source.mIndices) mIndices.push_back(vertexBase+value);
        mDraws.reserve(mDraws.size()+source.mDraws.size());
        for(auto draw:source.mDraws)
        {
            draw.firstIndex+=indexBase;
            draw.materialBatch+=materialBase;
            mDraws.push_back(std::move(draw));
        }
        return TerrainCheck::Ready;
    }

    TerrainCheck capture(const TerrainIdentity& identity,
                         const TerrainMaterialState& material,
                         const TerrainTexture* textures, std::size_t textureCount,
                         const TerrainGeometrySnapshot& geometry)
    {
        clear();
        if(!identity.valid() || !geometry.readyFor(identity.frame,identity.epoch))
            return mStatus=TerrainCheck::InvalidIdentity;
        const auto materialCheck=material.validate();
        if(materialCheck!=TerrainCheck::Ready) return mStatus=materialCheck;
        if(!textures || !textureCount || geometry.draws().empty()) return mStatus=TerrainCheck::Missing;
        if(textureCount>maxTextures || geometry.draws().size()>maxDraws
            || geometry.vertices().size()>maxVertices || geometry.indices().size()>maxIndices)
            return mStatus=TerrainCheck::Limit;
        std::array<bool,maxTextures> seen{};
        for(std::size_t i=0;i<textureCount;++i)
        {
            const auto check=textures[i].validate();
            if(check!=TerrainCheck::Ready) return mStatus=check;
            const auto role=static_cast<unsigned>(textures[i].role);
            if(role>=seen.size()) return mStatus=TerrainCheck::Unsupported;
            if(seen[role]) return mStatus=TerrainCheck::InvalidData;
            seen[role]=true;
        }
        if(!requiredTexturesPresent(material,seen)) return mStatus=TerrainCheck::Missing;
        mIdentity=identity; mMaterial=material;
        mTextures.assign(textures,textures+textureCount);
        mVertices=geometry.vertices(); mIndices=geometry.indices(); mDraws=geometry.draws();
        return mStatus=TerrainCheck::Ready;
    }

    // Transfer original image ownership without creating a second texel copy.
    // Unlike the legacy pointer overload, failure is transactional for both
    // this snapshot and the caller's vector, including allocation failure.
    TerrainCheck capture(const TerrainIdentity& identity,
                         const TerrainMaterialState& material,
                         std::vector<TerrainTexture>&& textures,
                         const TerrainGeometrySnapshot& geometry)
    {
        if(&textures==&mTextures) return TerrainCheck::InvalidData;
        const auto textureCount=textures.size();
        if(!identity.valid() || !geometry.readyFor(identity.frame,identity.epoch))
            return TerrainCheck::InvalidIdentity;
        const auto materialCheck=material.validate();
        if(materialCheck!=TerrainCheck::Ready) return materialCheck;
        if(!textureCount || geometry.draws().empty()) return TerrainCheck::Missing;
        if(textureCount>maxTextures || geometry.draws().size()>maxDraws
            || geometry.vertices().size()>maxVertices || geometry.indices().size()>maxIndices)
            return TerrainCheck::Limit;
        std::array<bool,maxTextures> seen{};
        for(std::size_t i=0;i<textureCount;++i)
        {
            const auto check=textures[i].validate();
            if(check!=TerrainCheck::Ready) return check;
            const auto role=static_cast<unsigned>(textures[i].role);
            if(role>=seen.size()) return TerrainCheck::Unsupported;
            if(seen[role]) return TerrainCheck::InvalidData;
            seen[role]=true;
        }
        if(!requiredTexturesPresent(material,seen)) return TerrainCheck::Missing;
        TerrainSnapshot candidate;
        try
        {
            candidate.mIdentity=identity; candidate.mMaterial=material;
            // Every potentially allocating operation finishes before any
            // original texture ownership leaves the caller.
            candidate.mVertices=geometry.vertices();
            candidate.mIndices=geometry.indices();
            candidate.mDraws=geometry.draws();
        }
        catch(...) { return TerrainCheck::Limit; }
        candidate.mStatus=TerrainCheck::Ready;
        candidate.mTextures.swap(textures);
        swapOwned(candidate); // Only noexcept swaps remain after ownership moves.
        return TerrainCheck::Ready;
    }

    void clear()
    {
        mStatus=TerrainCheck::Missing;
        mIdentity={};
        mMaterial={};
        mTextures.clear(); mAdditionalMaterials.clear();
        mVertices.clear(); mIndices.clear(); mDraws.clear();
    }
    bool ready() const { return mStatus==TerrainCheck::Ready; }
    bool readyFor(Id frame,Id epoch) const
    { return ready() && mIdentity.frame==frame && mIdentity.epoch==epoch; }
    TerrainCheck status() const { return mStatus; }
    const TerrainIdentity& identity() const { return mIdentity; }
    const TerrainMaterialState& material() const { return mMaterial; }
    const std::vector<TerrainTexture>& textures() const { return mTextures; }
    std::size_t materialBatchCount() const { return ready()?1+mAdditionalMaterials.size():0; }
    const TerrainMaterialState& materialAt(std::size_t batch) const
        { return batch?mAdditionalMaterials.at(batch-1).material:mMaterial; }
    const std::vector<TerrainTexture>& texturesAt(std::size_t batch) const
        { return batch?mAdditionalMaterials.at(batch-1).textures:mTextures; }
    std::uint64_t textureBytes() const
    {
        std::uint64_t bytes=0;
        for(std::size_t batch=0;batch<materialBatchCount();++batch)
            for(const auto& texture:texturesAt(batch))
                for(const auto& mip:texture.mips) bytes+=mip.bytes.size();
        return bytes;
    }
    bool hasPbrMaterials() const
    {
        for(std::size_t batch=0;batch<materialBatchCount();++batch)
            if(materialAt(batch).mode==TerrainMode::PbrMaterials) return true;
        return false;
    }
    bool requiresEmissive() const
    {
        for(std::size_t batch=0;batch<materialBatchCount();++batch)
            if(materialAt(batch).mode==TerrainMode::PbrMaterials &&
               materialAt(batch).pbrDetailMode==0) return true;
        return false;
    }
    const std::vector<TerrainVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
    const std::vector<TerrainDraw>& draws() const { return mDraws; }

private:
    void swapOwned(TerrainSnapshot& other) noexcept
    {
        static_assert(std::is_nothrow_swappable<TerrainIdentity>::value &&
            std::is_nothrow_swappable<TerrainMaterialState>::value,
            "Terrain scalar metadata commit must not throw");
        static_assert(noexcept(mTextures.swap(other.mTextures)) &&
            noexcept(mAdditionalMaterials.swap(other.mAdditionalMaterials)) &&
            noexcept(mVertices.swap(other.mVertices)) && noexcept(mIndices.swap(other.mIndices)) &&
            noexcept(mDraws.swap(other.mDraws)),"Terrain owner commit must not allocate or throw");
        std::swap(mStatus,other.mStatus);std::swap(mIdentity,other.mIdentity);std::swap(mMaterial,other.mMaterial);
        mTextures.swap(other.mTextures);mAdditionalMaterials.swap(other.mAdditionalMaterials);
        mVertices.swap(other.mVertices);mIndices.swap(other.mIndices);mDraws.swap(other.mDraws);
    }

    static bool sameMaterial(const TerrainMaterialState& a,const TerrainMaterialState& b)
    {
        if(a.mode!=b.mode || a.paint!=b.paint || a.pbrDetailMode!=b.pbrDetailMode ||
           a.pbrPlanarSampleCount!=b.pbrPlanarSampleCount ||
           a.pbrTriplanarBlendFactor!=b.pbrTriplanarBlendFactor ||
           a.legacyDetailScale!=b.legacyDetailScale || a.pbrDetailScale!=b.pbrDetailScale ||
           a.regionScale!=b.regionScale || a.objectPlaneS!=b.objectPlaneS ||
           a.objectPlaneT!=b.objectPlaneT ||
           a.parcelOwnershipOverlay!=b.parcelOwnershipOverlay) return false;
        for(std::size_t index=0;index<a.slots.size();++index)
        {
            const auto& x=a.slots[index]; const auto& y=b.slots[index];
            if(x.baseColor!=y.baseColor || x.metallic!=y.metallic ||
               x.roughness!=y.roughness || x.emissive!=y.emissive ||
               x.minimumAlpha!=y.minimumAlpha || x.offset!=y.offset ||
               x.scale!=y.scale || x.rotation!=y.rotation) return false;
        }
        return true;
    }
    static bool sameTexture(const TerrainTexture& a,const TerrainTexture& b)
    {
        return a.role==b.role && a.format==b.format && a.u==b.u && a.v==b.v &&
            a.filter==b.filter && a.swizzle==b.swizzle &&
            a.hasLastMip==b.hasLastMip && a.lastMip==b.lastMip &&
            terrainTextureContentRevision(a)==terrainTextureContentRevision(b);
    }
    static bool finite(const TerrainVertex& vertex)
    {
        for(const float value:vertex.position) if(!std::isfinite(value)) return false;
        for(const float value:vertex.normal) if(!std::isfinite(value)) return false;
        for(const float value:vertex.tangent) if(!std::isfinite(value)) return false;
        for(const float value:vertex.uv0) if(!std::isfinite(value)) return false;
        for(const float value:vertex.uv1) if(!std::isfinite(value)) return false;
        return true;
    }
    static bool finite(const std::array<float,16>& matrix)
    { for(const float value:matrix) if(!std::isfinite(value)) return false; return true; }
    static bool requiredTexturesPresent(const TerrainMaterialState& material,
                                        const std::array<bool,maxTextures>& seen)
    {
        const auto has=[&](TerrainTextureRole role) { return seen[static_cast<unsigned>(role)]; };
        if(material.mode==TerrainMode::LegacyTextures)
            return has(TerrainTextureRole::LegacyDetail0) && has(TerrainTextureRole::LegacyDetail1)
                && has(TerrainTextureRole::LegacyDetail2) && has(TerrainTextureRole::LegacyDetail3)
                && has(TerrainTextureRole::AlphaRamp);
        for(unsigned slot=0;slot<4;++slot)
        {
            if(!has(static_cast<TerrainTextureRole>(static_cast<unsigned>(TerrainTextureRole::BaseColor0)+slot)))
                return false;
            if(material.pbrDetailMode>=-2
                && !has(static_cast<TerrainTextureRole>(static_cast<unsigned>(TerrainTextureRole::Normal0)+slot)))
                return false;
            if(material.pbrDetailMode>=-3
                && !has(static_cast<TerrainTextureRole>(static_cast<unsigned>(TerrainTextureRole::MetalRough0)+slot)))
                return false;
            if(material.pbrDetailMode==0
                && !has(static_cast<TerrainTextureRole>(static_cast<unsigned>(TerrainTextureRole::Emissive0)+slot)))
                return false;
        }
        return material.paint==TerrainPaintMode::PaintMap
            ? has(TerrainTextureRole::PaintMap) : has(TerrainTextureRole::AlphaRamp);
    }

    TerrainCheck mStatus=TerrainCheck::Missing;
    TerrainIdentity mIdentity{};
    TerrainMaterialState mMaterial{};
    std::vector<TerrainTexture> mTextures;
    std::vector<MaterialBatch> mAdditionalMaterials;
    std::vector<TerrainVertex> mVertices;
    std::vector<std::uint32_t> mIndices;
    std::vector<TerrainDraw> mDraws;
};
}
