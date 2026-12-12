/**
 * @file lldrawpoolterrain.cpp
 * @brief LLDrawPoolTerrain class implementation
 *
 * $LicenseInfo:firstyear=2002&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "lldrawpoolterrain.h"

#include "llfasttimer.h"

#include "llagent.h"
#include "llviewercontrol.h"
#include "lldrawable.h"
#include "llface.h"
#include "llsky.h"
#include "llsurface.h"
#include "llsurfacepatch.h"
#include "llviewerregion.h"
#include "llvlcomposition.h"
#include "llviewerparcelmgr.h"      // for gRenderParcelOwnership
#include "llviewerparceloverlay.h"
#include "llvosurfacepatch.h"
#include "llviewercamera.h"
#include "llviewertexturelist.h" // To get alpha gradients
#include "llworld.h"
#include "pipeline.h"
#include "llviewershadermgr.h"
#include "llrender.h"
#include "llenvironment.h"
#include "llsettingsvo.h"
#include "firedodo_native_terrain.h"
#include "firedodo_native_terrain_lighting.h"
#include "firedodo_render_bridge.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_directional_shadow_capture.h"
#include "firedodo_native_reflection_probe_viewer_capture.h"
#include "firedodo_probe_environment_geometry_capture.h"
#include "firedodo_native_probe_diagnostic.h"

#include <algorithm>
#include <stdexcept>

const F32 DETAIL_SCALE = 1.f/16.f;
int DebugDetailMap = 0;

S32 LLDrawPoolTerrain::sPBRDetailMode = 0;
F32 LLDrawPoolTerrain::sDetailScale = DETAIL_SCALE;
F32 LLDrawPoolTerrain::sPBRDetailScale = DETAIL_SCALE;
static LLGLSLShader* sShader = NULL;
extern bool gCubeSnapshot;

#if !LL_WINDOWS
static bool nativeTerrainMainView()
{
    return !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender && !gCubeSnapshot;
}
static bool nativeDefaultProbeTerrainView()
{
    return gCubeSnapshot && !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender &&
        firedodo_native::environmentProbeViewerCapture().active();
}

// This capture has its own per-pool staging and never arms/consumes a main-view
// diagnostic flag. All source buffers are copied before their GL draw.
static void captureDefaultProbeTerrainGeometry(const LLDrawPoolTerrain* pool,
    const std::vector<LLFace*>& faces) noexcept
{
    using namespace firedodo_native;
    auto& source=environmentProbeViewerCapture();
    if(!nativeDefaultProbeTerrainView() || faces.empty()) return;
    try
    {
        if(!source.matchesFrame(static_cast<Id>(LLFrameTimer::getFrameCount())))
            { source.fail("default-source-terrain-observed-frame"); return; }
        source.beginTerrain(static_cast<Id>(reinterpret_cast<std::uintptr_t>(pool)));
        if(!source.active()) return;
        if(faces.size()>TerrainGeometrySnapshot::maxDraws)
            { source.fail("default-source-terrain-draw-limit"); return; }
        struct Owned
        {
            std::vector<TerrainVertex> vertices;
            std::vector<std::uint32_t> indices;
            LLVertexBuffer* buffer=nullptr;
            LLViewerRegion* region=nullptr;
            U32 first=0,indexStart=0;
        };
        if(!source.reserveSource(faces.size(),sizeof(Owned)+sizeof(TerrainDrawSource)+sizeof(TerrainDraw)*2+
            sizeof(TerrainDrawMatrices)+sizeof(ReflectionProbeSourceTerrainBatch)))return;
        std::vector<Owned> storage; storage.reserve(faces.size());
        std::size_t totalVertices=0,totalIndices=0;
        for(LLFace* face:faces)
        {
            if(!face || !face->getDrawable() || !face->getDrawable()->getVObj() ||
                !face->getDrawable()->getVObj()->getRegion() || !face->getVertexBuffer() ||
                !face->getGeomCount() || !face->getIndicesCount())
                { source.fail("default-source-terrain-geometry-missing"); return; }
            if(face->getGeomCount()>TerrainGeometrySnapshot::maxVertices-totalVertices ||
                face->getIndicesCount()>TerrainGeometrySnapshot::maxIndices-totalIndices)
                { source.fail("default-source-terrain-geometry-limit"); return; }
            if(!source.reserveSource(face->getGeomCount(),sizeof(TerrainVertex)*3) ||
                !source.reserveSource(face->getIndicesCount(),sizeof(std::uint32_t)*3))return;
            totalVertices+=face->getGeomCount(); totalIndices+=face->getIndicesCount();
            Owned owned; owned.buffer=face->getVertexBuffer();
            owned.region=face->getDrawable()->getVObj()->getRegion();
            owned.first=face->getGeomIndex(); owned.indexStart=face->getIndicesStart();
            if(source.boundedSource() && (owned.first>owned.buffer->getNumVerts() ||
                face->getGeomCount()>owned.buffer->getNumVerts()-owned.first ||
                owned.indexStart>owned.buffer->getNumIndices() ||
                face->getIndicesCount()>owned.buffer->getNumIndices()-owned.indexStart))
                {source.fail("local-environment-terrain-original-range");return;}
            owned.vertices.resize(face->getGeomCount()); owned.indices.resize(face->getIndicesCount());
            LLStrider<LLVector3> position,normal;
            LLStrider<LLVector4a> tangent;
            LLStrider<LLVector2> uv0,uv1;
            LLStrider<U16> indices;
            const S32 vertices=static_cast<S32>(owned.vertices.size()),count=static_cast<S32>(owned.indices.size());
            const bool mapped=owned.buffer->getVertexStrider(position,owned.first,vertices) &&
                owned.buffer->getNormalStrider(normal,owned.first,vertices) &&
                owned.buffer->getTangentStrider(tangent,owned.first,vertices) &&
                owned.buffer->getTexCoord0Strider(uv0,owned.first,vertices) &&
                owned.buffer->getTexCoord1Strider(uv1,owned.first,vertices) &&
                owned.buffer->getIndexStrider(indices,owned.indexStart,count);
            if(!mapped) { owned.buffer->unmapBuffer(); source.fail("default-source-terrain-striders"); return; }
            bool valid=true;
            for(U32 index=0;index<static_cast<U32>(vertices);++index)
            {
                auto& output=owned.vertices[index];
                output.position={position[index].mV[0],position[index].mV[1],position[index].mV[2]};
                output.normal={normal[index].mV[0],normal[index].mV[1],normal[index].mV[2]};
                const auto* t=tangent[index].getF32ptr(); output.tangent={t[0],t[1],t[2],t[3]};
                output.uv0={uv0[index].mV[0],uv0[index].mV[1]};
                output.uv1={uv1[index].mV[0],uv1[index].mV[1]};
            }
            for(U32 index=0;index<static_cast<U32>(count);++index)
            {
                const U32 element=indices[index];
                if(element<owned.first || element-owned.first>=static_cast<U32>(vertices)) { valid=false; break; }
                owned.indices[index]=element-owned.first;
            }
            owned.buffer->unmapBuffer();
            if(!valid) { source.fail("default-source-terrain-index-range"); return; }
            storage.push_back(std::move(owned));
        }
        std::vector<TerrainDrawSource> draws; draws.reserve(storage.size());
        for(const auto& owned:storage)
        {
            TerrainDrawSource draw;
            draw.resource=static_cast<Id>(reinterpret_cast<std::uintptr_t>(owned.buffer));
            draw.revision=(Id(owned.buffer->getTypeMask())<<32) ^
                (Id(owned.buffer->getNumVerts())<<16) ^ owned.buffer->getNumIndices() ^
                (Id(owned.first)<<1) ^ owned.indexStart;
            if(!draw.revision) draw.revision=1;
            draw.vertices=owned.vertices.data(); draw.vertexCount=owned.vertices.size();
            draw.indices=owned.indices.data(); draw.indexCount=owned.indices.size();
            draw.selectedIndexCount=static_cast<std::uint32_t>(owned.indices.size());
            std::memcpy(draw.model.data(),owned.region->mRenderMatrix.mMatrix,sizeof(F32)*16);
            draw.previousModel=draw.model; draws.push_back(draw);
        }
        const Id frame=source.scene()->observation.frame;
        const TerrainIdentity identity{frame,source.ticket.generation,source.terrainPool,frame};
        if(source.terrainGeometry.capture(identity,draws.data(),draws.size())!=TerrainCheck::Ready)
            source.fail("default-source-terrain-geometry-invalid");
    }
    catch(...) { source.fail("default-source-terrain-geometry-ownership"); }
}

static void captureDefaultProbeTerrainMaterial(const firedodo_native::TerrainMaterialState& material,
    const std::vector<std::pair<firedodo_native::TerrainTextureRole,S32>>& units,
    const std::string& diagnostic) noexcept
{
    using namespace firedodo_native;
    auto& source=environmentProbeViewerCapture();
    if(!nativeDefaultProbeTerrainView()) return;
    try
    {
        if(!diagnostic.empty() || material.validate()!=TerrainCheck::Ready ||
            !source.terrainPool || !source.terrainGeometry.ready() || units.empty() ||
            units.size()>TerrainSnapshot::maxTextures)
            { source.fail("default-source-terrain-material-or-geometry"); return; }
        if(source.boundedSource())
        {
            // Same-level defaults own a distinct source actor, without a local
            // PBR collector. Validate against this terrain invocation's camera.
            const auto* scene=source.scene();
            std::string rasterDiagnostic;
            if(!sShader || !firedodo_probe_environment_capture::raster(sShader->mProgramObject,
                scene?&scene->observation:nullptr,&rasterDiagnostic))
            {
                const std::string reason="local-environment-terrain-raster-domain:"+
                    (sShader?rasterDiagnostic:std::string("program-missing"));
                source.fail(reason.c_str()); // fail() copies this text into its owned diagnostic.
                return;
            }
        }
        struct Api
        {
            decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
            decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
            decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
            decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
            decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
        } api;
        GLint original=0,maximum=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&original);
        glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&maximum);
        struct Restore { GLint unit; ~Restore() { if(unit>=GL_TEXTURE0) glActiveTexture(static_cast<GLenum>(unit)); } } restore{original};
        if(!source.reserveSource(units.size(),sizeof(TerrainTexture)+sizeof(TerrainMaterialState)))return;
        auto* cache=source.activeTextureCache();
        std::vector<TerrainTexture> textures; textures.reserve(units.size());
        for(const auto& unit:units)
        {
            if(unit.second<0 || unit.second>=maximum) { source.fail("default-source-terrain-texture-unit"); return; }
            glActiveTexture(GL_TEXTURE0+static_cast<GLenum>(unit.second));
            GLint binding=0,sampler=0; glGetIntegerv(GL_TEXTURE_BINDING_2D,&binding); glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
            if(!binding) { source.fail("default-source-terrain-texture-binding"); return; }
            SkyTextureSnapshot texture; std::array<GLint,4> swizzle{{GL_RED,GL_GREEN,GL_BLUE,GL_ALPHA}};
            std::string reason;
            if(!source.reserveSource(14,sizeof(TerrainTextureMip)))return;
            const auto remainingSource=source.remainingSource();
            const auto textureByteBudget=source.boundedSource()?remainingSource:SkyTextureSnapshot::maxBytes;
            const auto textureCheck=captureCachedSkyTexture2D(cache,api,static_cast<GLuint>(binding),static_cast<GLuint>(sampler),
                gGLManager.mHasAnisotropic,SkyTextureRole::Environment,static_cast<Id>(binding),texture,&reason,&swizzle,
                SkyTextureSnapshot::maxBytes,textureByteBudget,nullptr);
            if(textureCheck!=SkyTextureCheck::Ready)
            {
                source.fail("default-source-terrain-original-texture");
                try
                {
                    LL_WARNS("Firedodo") << formatProbeTerrainTextureCaptureFailure(
                        gPipeline.mReflectionMapManager.firedodoCurrentSource(),static_cast<std::uint32_t>(unit.first),
                        unit.second,static_cast<std::uint32_t>(binding),textureCheck,remainingSource,textureByteBudget,reason) << LL_ENDL;
                }
                catch(...) {} // Diagnostic allocation must not replace the stable capture failure.
                return;
            }
            if(!source.reserveTextureMips(static_cast<std::uint32_t>(binding),texture))return;
            TerrainTexture output; output.resource=texture.resource; output.role=unit.first;
            output.format=static_cast<TerrainTextureFormat>(texture.format);
            output.u=static_cast<TerrainTextureWrap>(texture.u); output.v=static_cast<TerrainTextureWrap>(texture.v);
            output.filter=static_cast<TerrainTextureFilter>(texture.filter);
            const auto component=[](GLint value) {
                switch(value) {
                case GL_RED:return TerrainTextureComponent::Red; case GL_GREEN:return TerrainTextureComponent::Green;
                case GL_BLUE:return TerrainTextureComponent::Blue; case GL_ALPHA:return TerrainTextureComponent::Alpha;
                case GL_ZERO:return TerrainTextureComponent::Zero; case GL_ONE:return TerrainTextureComponent::One;
                default:return TerrainTextureComponent::Red;
                }
            };
            for(unsigned channel=0;channel<4;++channel) output.swizzle[channel]=component(swizzle[channel]);
            output.hasLastMip=texture.lastMip.has_value(); output.lastMip=texture.lastMip?*texture.lastMip:0;
            for(auto& mip:texture.mips) output.mips.push_back({mip.width,mip.height,std::move(mip.bytes)});
            bool cachedRevision=false;
            const std::array<std::uint8_t,4> swizzleKey{{
                static_cast<std::uint8_t>(output.swizzle[0]),static_cast<std::uint8_t>(output.swizzle[1]),
                static_cast<std::uint8_t>(output.swizzle[2]),static_cast<std::uint8_t>(output.swizzle[3])}};
            if(cache && !sampler)
            {
                if(auto* entry=cache->find(static_cast<std::uint32_t>(binding)))
                {
                    for(const auto& item:entry->terrainRevisions)
                    {
                        if(item.role==static_cast<std::uint32_t>(output.role) && item.swizzle==swizzleKey &&
                            item.format==static_cast<std::uint8_t>(output.format) &&
                            item.u==static_cast<std::uint8_t>(output.u) &&
                            item.v==static_cast<std::uint8_t>(output.v) &&
                            item.filter==static_cast<std::uint8_t>(output.filter) &&
                            item.hasLastMip==output.hasLastMip && item.lastMip==output.lastMip)
                        {
                            output.revision=item.revision;
                            cachedRevision=true;
                            break;
                        }
                    }
                }
            }
            if(!cachedRevision)
            {
                output.revision=terrainTextureContentRevision(output);
                if(cache && !sampler)
                {
                    if(auto* entry=cache->find(static_cast<std::uint32_t>(binding)))
                    {
                        entry->terrainRevisions.push_back({static_cast<std::uint32_t>(output.role),swizzleKey,
                            static_cast<std::uint8_t>(output.format),static_cast<std::uint8_t>(output.u),
                            static_cast<std::uint8_t>(output.v),static_cast<std::uint8_t>(output.filter),
                            output.hasLastMip,output.lastMip,output.revision});
                    }
                }
            }
            textures.push_back(std::move(output));
        }
        if(source.terrainSnapshot.capture(source.terrainGeometry.identity(),material,std::move(textures),
            source.terrainGeometry)!=TerrainCheck::Ready)
            { source.fail("default-source-terrain-owned-material-invalid"); return; }
        source.terrainMaterialReady=true;
    }
    catch(...) { source.fail("default-source-terrain-material-ownership"); }
}
#endif
static LLTrace::BlockTimerStatHandle FTM_SHADOW_TERRAIN("Terrain Shadow");

#if !LL_WINDOWS
static firedodo_native::TerrainGeometrySnapshot& nativeTerrainGeometrySnapshot()
{
    static firedodo_native::TerrainGeometrySnapshot snapshot;
    return snapshot;
}

static firedodo_native::TerrainSnapshot& nativeTerrainMaterialSnapshot()
{
    static firedodo_native::TerrainSnapshot snapshot;
    return snapshot;
}

static firedodo_native::TerrainFrameView& nativeTerrainFrameView()
{
    static firedodo_native::TerrainFrameView view;
    return view;
}

static firedodo_native::TerrainLightingParameters& nativeTerrainLightingParameters()
{
    static firedodo_native::TerrainLightingParameters parameters;
    return parameters;
}

static bool& nativeTerrainMatrixCapturePending()
{
    static bool pending=false;
    return pending;
}

static bool& nativeTerrainMaterialCapturePending()
{
    static bool pending=false;
    return pending;
}

static bool& nativeTerrainSubmissionPending()
{
    static bool pending=false;
    return pending;
}

static bool& nativeTerrainParityPending()
{
    static bool pending=false;
    return pending;
}

static bool& nativeTerrainSceneTransferPending()
{
    static bool pending=false;
    return pending;
}

static bool& nativeTerrainLightingPending()
{
    static bool pending=false;
    return pending;
}

static bool& nativeTerrainSunShadowPending()
{
    static bool pending=false;
    return pending;
}

static bool& nativeTerrainAmbientOcclusionPending()
{
    static bool pending=false;
    return pending;
}

static bool& nativeTerrainPointLightsPending()
{
    static bool pending=false;
    return pending;
}

static bool& nativeTerrainSpotLightsPending()
{
    static bool pending=false;
    return pending;
}

static bool& nativeTerrainCompositionPending()
{
    static bool pending=false;
    return pending;
}

static bool& nativeTerrainResolvePending()
{
    static bool pending=false;
    return pending;
}

static bool& nativeTerrainDlssPending()
{
    static bool pending=false;
    return pending;
}

static bool& nativeTerrainDlssSdrPending()
{
    static bool pending=false;
    return pending;
}

static bool& nativeTerrainDlssPresentPending()
{
    static bool pending=false;
    return pending;
}

static bool& nativeTerrainSkyPresentPending()
{
    static bool pending=false;
    return pending;
}

struct NativeTerrainSkyAggregate
{
    firedodo_native::Id frame=0;
    firedodo_native::TerrainSnapshot snapshot;
    firedodo_native::TerrainFrameView view;
    firedodo_native::TerrainLightingParameters lighting;
    unsigned pools=0;
    bool failed=false;

    void clear()
    {
        frame=0; snapshot.clear(); view={}; lighting={}; pools=0;
        failed=false;
    }

    bool append(const firedodo_native::TerrainSnapshot& source,
        const firedodo_native::TerrainFrameView& sourceView,
        const firedodo_native::TerrainLightingParameters& sourceLighting)
    {
        if(failed) return false;
        if(!source.ready() || !sourceView.valid(source.draws().size()))
        {
            failed=true;
            return false;
        }
        if(!frame)
        {
            frame=source.identity().frame;
            snapshot=source; view=sourceView; lighting=sourceLighting; pools=1;
            return true;
        }
        if(frame!=source.identity().frame || view.width!=sourceView.width ||
           view.height!=sourceView.height)
        {
            failed=true;
            return false;
        }
        const auto check=snapshot.appendMaterialPools(source);
        if(check!=firedodo_native::TerrainCheck::Ready)
        {
            LL_WARNS("Firedodo") << "NativeSkyTerrainAggregate append rejected check="
                << static_cast<unsigned>(check) << " frame=" << frame
                << " materialBatches=" << snapshot.materialBatchCount() << LL_ENDL;
            failed=true;
            return false;
        }
        view.matrices.insert(view.matrices.end(),sourceView.matrices.begin(),
            sourceView.matrices.end());
        ++pools;
        const bool valid=view.valid(snapshot.draws().size());
        failed=!valid;
        return valid;
    }
};

static NativeTerrainSkyAggregate& nativeTerrainSkyAggregate()
{
    static NativeTerrainSkyAggregate aggregate;
    return aggregate;
}
#endif


LLDrawPoolTerrain::LLDrawPoolTerrain(LLViewerTexture *texturep) :
    LLFacePool(POOL_TERRAIN),
    mTexturep(texturep)
{
    // Hack!

    // <FS:PP> Attempt to speed up things a little
    // sDetailScale = 1.f/gSavedSettings.getF32("RenderTerrainScale");
    // sPBRDetailScale = 1.f/gSavedSettings.getF32("RenderTerrainPBRScale");
    // sPBRDetailMode = gSavedSettings.getS32("RenderTerrainPBRDetail");
    static LLCachedControl<F32> RenderTerrainScale(gSavedSettings, "RenderTerrainScale");
    static LLCachedControl<F32> RenderTerrainPBRScale(gSavedSettings, "RenderTerrainPBRScale");
    static LLCachedControl<S32> RenderTerrainPBRDetail(gSavedSettings, "RenderTerrainPBRDetail");
    sDetailScale = 1.f/RenderTerrainScale;
    sPBRDetailScale = 1.f/RenderTerrainPBRScale;
    sPBRDetailMode = RenderTerrainPBRDetail();
    // </FS:PP>
    mAlphaRampImagep = LLViewerTextureManager::getFetchedTexture(IMG_ALPHA_GRAD);


    //gGL.getTexUnit(0)->bind(mAlphaRampImagep.get());
    mAlphaRampImagep->setAddressMode(LLTexUnit::TAM_CLAMP);

    m2DAlphaRampImagep = LLViewerTextureManager::getFetchedTexture(IMG_ALPHA_GRAD_2D);

    //gGL.getTexUnit(0)->bind(m2DAlphaRampImagep.get());
    m2DAlphaRampImagep->setAddressMode(LLTexUnit::TAM_CLAMP);

    mTexturep->setBoostLevel(LLGLTexture::BOOST_TERRAIN);

    //gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
}

LLDrawPoolTerrain::~LLDrawPoolTerrain()
{
    llassert( gPipeline.findPool( getType(), getTexture() ) == NULL );
}

bool LLDrawPoolTerrain::flushNativeSkyTerrainDiagnostic()
{
#if !LL_WINDOWS
    auto& aggregate=nativeTerrainSkyAggregate();
    auto& bridge=FiredodoRenderBridge::getInstance();
    if(aggregate.failed)
    {
        LL_WARNS("Firedodo") << "NativeSkyTerrainAggregate FAIL reason=incompatible-pool"
            << " frame=" << aggregate.frame << " pools=" << aggregate.pools
            << LL_ENDL;
        aggregate.clear();
        bridge.cancelNativeTerrainSkyPresentation("incompatible-terrain-pool");
        return false;
    }
    if(!aggregate.frame || !aggregate.snapshot.ready() ||
       !aggregate.view.valid(aggregate.snapshot.draws().size()) ||
       !bridge.nativeTerrainSkyPresentationMatches(aggregate.frame,
            aggregate.view.width,aggregate.view.height))
    {
        if(aggregate.frame)
        {
            aggregate.clear();
            bridge.cancelNativeTerrainSkyPresentation(
                "stale-or-mismatched-terrain-aggregate");
        }
        return true;
    }
    const auto frame=aggregate.frame;
    const auto pools=aggregate.pools;
    const auto material_batches=aggregate.snapshot.materialBatchCount();
    const auto draws=aggregate.snapshot.draws().size();
    const auto vertices=aggregate.snapshot.vertices().size();
    const auto indices=aggregate.snapshot.indices().size();
    const bool submitted=bridge.runNativeTerrainDiagnostic(
        aggregate.snapshot,aggregate.view,nullptr,true,&aggregate.lighting,
        true,true,true,true,true,true,true,true,true,true);
    LL_INFOS("Firedodo") << "NativeSkyTerrainAggregate "
        << (submitted?"PASS":"FAIL") << " frame=" << frame
        << " extent=" << aggregate.view.width << 'x' << aggregate.view.height
        << " pools=" << pools << " materialBatches=" << material_batches
        << " skippedIncompatiblePools=0"
        << " draws=" << draws << " vertices=" << vertices
        << " indices=" << indices << LL_ENDL;
    aggregate.clear();
    if(!submitted)
        bridge.cancelNativeTerrainSkyPresentation("terrain-submission-failed");
    return submitted;
#else
    return true;
#endif
}

U32 LLDrawPoolTerrain::getVertexDataMask()
{
    if (LLPipeline::sShadowRender)
    {
        return LLVertexBuffer::MAP_VERTEX;
    }
    else if (LLGLSLShader::sCurBoundShaderPtr)
    {
        return VERTEX_DATA_MASK & ~(LLVertexBuffer::MAP_TEXCOORD2 | LLVertexBuffer::MAP_TEXCOORD3);
    }
    else
    {
        return VERTEX_DATA_MASK;
    }
}

void LLDrawPoolTerrain::prerender()
{
    static LLCachedControl<S32> render_terrain_pbr_detail(gSavedSettings, "RenderTerrainPBRDetail");
    sPBRDetailMode = render_terrain_pbr_detail;
}

void LLDrawPoolTerrain::boostTerrainDetailTextures()
{
    // Hack! Get the region that this draw pool is rendering from!
    LLViewerRegion *regionp = mDrawFace[0]->getDrawable()->getVObj()->getRegion();
    LLVLComposition *compp = regionp->getComposition();
    compp->boost();
}

void LLDrawPoolTerrain::beginDeferredPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_RENDER_TERRAIN);
    LLFacePool::beginRenderPass(pass);
}

void LLDrawPoolTerrain::endDeferredPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_RENDER_TERRAIN);
    LLFacePool::endRenderPass(pass);
    sShader->unbind();
}

void LLDrawPoolTerrain::renderDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_RENDER_TERRAIN);
    if (mDrawFace.empty())
    {
        return;
    }

    boostTerrainDetailTextures();

    renderFullShader();

    // Special-case for land ownership feedback
    // <FS:Ansariel> Use faster LLCachedControls for frequently visited locations
    //if (gSavedSettings.getBOOL("ShowParcelOwners"))
    static LLCachedControl<bool> showParcelOwners(gSavedSettings, "ShowParcelOwners");
    if (showParcelOwners)
    // </FS:Ansariel>
    {
        hilightParcelOwners();
    }

}

void LLDrawPoolTerrain::beginShadowPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_SHADOW_TERRAIN);
    LLFacePool::beginRenderPass(pass);
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    gDeferredShadowProgram.bind();

    LLEnvironment& environment = LLEnvironment::instance();
    gDeferredShadowProgram.uniform1i(LLShaderMgr::SUN_UP_FACTOR, environment.getIsSunUp() ? 1 : 0);
}

void LLDrawPoolTerrain::endShadowPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_SHADOW_TERRAIN);
    LLFacePool::endRenderPass(pass);
    gDeferredShadowProgram.unbind();
}

void LLDrawPoolTerrain::renderShadow(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_SHADOW_TERRAIN);
    if (mDrawFace.empty())
    {
        return;
    }
    //LLGLEnable offset(GL_POLYGON_OFFSET);
    //glCullFace(GL_FRONT);
    drawLoop();
    //glCullFace(GL_BACK);
}


void LLDrawPoolTerrain::drawLoop()
{
    if (!mDrawFace.empty())
    {
#if !LL_WINDOWS
        auto& probeCapture=firedodo_native::environmentProbeViewerCapture();
        const bool capture_probe=nativeDefaultProbeTerrainView();
        if(capture_probe)
        {
            if(!probeCapture.matchesFrame(static_cast<firedodo_native::Id>(LLFrameTimer::getFrameCount())) ||
                probeCapture.terrainPool!=static_cast<firedodo_native::Id>(reinterpret_cast<std::uintptr_t>(this)) ||
                !probeCapture.terrainMaterialReady)
                probeCapture.fail("default-source-terrain-draw-without-owned-material");
            else
            {
                GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
                probeCapture.terrainView={};
                if(viewport[2]<=0 || viewport[3]<=0)
                    probeCapture.fail("default-source-terrain-viewport");
                else
                {
                    probeCapture.terrainView.width=static_cast<std::uint32_t>(viewport[2]);
                    probeCapture.terrainView.height=static_cast<std::uint32_t>(viewport[3]);
                    try { probeCapture.terrainView.matrices.reserve(mDrawFace.size()); }
                    catch(...) { probeCapture.fail("default-source-terrain-view-ownership"); }
                }
            }
        }
        const bool capture_matrices=nativeTerrainMainView() && nativeTerrainMatrixCapturePending();
        const bool parity_requested=nativeTerrainParityPending();
        const bool lighting_requested=nativeTerrainLightingPending();
        const bool sun_shadow_requested=nativeTerrainSunShadowPending();
        const bool ambient_occlusion_requested=nativeTerrainAmbientOcclusionPending();
        const bool point_lights_requested=nativeTerrainPointLightsPending();
        const bool spot_lights_requested=nativeTerrainSpotLightsPending();
        const bool composition_requested=nativeTerrainCompositionPending();
        const bool resolve_requested=nativeTerrainResolvePending();
        const bool dlss_requested=nativeTerrainDlssPending();
        const bool dlss_sdr_requested=nativeTerrainDlssSdrPending();
        const bool dlss_present_requested=nativeTerrainDlssPresentPending();
        const bool sky_terrain_present_requested=nativeTerrainSkyPresentPending();
        auto& native_view=nativeTerrainFrameView();
        auto& native_lighting=nativeTerrainLightingParameters();
        firedodo_native::TerrainParityReference parity_reference;
        if (capture_matrices)
        {
            native_view={};
            GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
            if (viewport[2]>0 && viewport[3]>0)
            {
                native_view.width=static_cast<std::uint32_t>(viewport[2]);
                native_view.height=static_cast<std::uint32_t>(viewport[3]);
                native_view.matrices.reserve(mDrawFace.size());
            }
            if(lighting_requested)
            {
                native_lighting={};
                LLEnvironment& environment=LLEnvironment::instance();
                const bool sun_up=environment.getIsSunUp();
                const bool moon_up=environment.getIsMoonUp();
                LLSettingsSky::ptr_t sky=environment.getCurrentSky();
                if(sky)
                {
                    LLVector3 world_direction=sun_up ? environment.getSunDirection()
                        : environment.getMoonDirection();
                    LLColor3 direct=sun_up ? sky->getSunlightColor() : sky->getMoonlightColor();
                    if(!sun_up && !moon_up)
                    {
                        world_direction.setVec(0.f,1.f,0.f);
                        direct.setVec(0.f,0.f,0.f);
                    }
                    glm::vec4 eye_direction=gGL.getModelviewMatrix()*glm::vec4(
                        world_direction.mV[0],world_direction.mV[1],world_direction.mV[2],0.f);
                    const float length=glm::length(glm::vec3(eye_direction));
                    if(length>0.f && std::isfinite(length)) eye_direction/=length;
                    native_lighting.lightDirection={{eye_direction.x,eye_direction.y,eye_direction.z}};
                    F32 maximum=llmax(direct.mV[0],direct.mV[1],direct.mV[2]);
                    if(maximum>1.f) direct*=1.f/maximum;
                    for(F32& component:direct.mV) component=llclamp(component,0.f,1.f);
                    static LLCachedControl<bool> auto_adjust(gSavedSettings,
                        "RenderSkyAutoAdjustLegacy", false);
                    static LLCachedControl<F32> sun_scale(gSavedSettings,
                        "RenderSkyAutoAdjustSunColorScale", 1.f);
                    if(sun_up && auto_adjust && sky->canAutoAdjust()) direct*=sun_scale;
                    LLColor4 ambient=sky->getTotalAmbient();
                    static LLCachedControl<F32> ambient_adjust(gSavedSettings,
                        "RenderSkyAutoAdjustAmbientScale", .75f);
                    if(auto_adjust && sky->canAutoAdjust() && sky->getReflectionProbeAmbiance()==0.f)
                        ambient*=ambient_adjust;
                    LLColor3 blue_density=sky->getBlueDensity();
                    static LLCachedControl<F32> blue_density_adjust(gSavedSettings,
                        "RenderSkyAutoAdjustBlueDensityScale", 1.f);
                    if(auto_adjust && sky->canAutoAdjust()) blue_density*=blue_density_adjust;
                    const LLVector4 light_norm=environment.getClampedLightNorm();
                    static LLCachedControl<bool> hdr(gSavedSettings,"RenderHDREnabled",false);
                    static LLCachedControl<F32> sunlight_scale(gSavedSettings,
                        "RenderSkySunlightScale",1.5f);
                    static LLCachedControl<F32> sunlight_hdr_scale(gSavedSettings,
                        "RenderHDRSkySunlightScale",1.5f);
                    static LLCachedControl<F32> ambient_scale(gSavedSettings,
                        "RenderSkyAmbientScale",1.5f);
                    native_lighting.sunlight={{direct.mV[0],direct.mV[1],direct.mV[2]}};
                    native_lighting.ambient={{ambient.mV[0],ambient.mV[1],ambient.mV[2]}};
                    native_lighting.lightNorm={{light_norm.mV[0],light_norm.mV[1],light_norm.mV[2]}};
                    native_lighting.blueDensity={{blue_density.mV[0],blue_density.mV[1],blue_density.mV[2]}};
                    native_lighting.classicMode=sky->canAutoAdjust() && !auto_adjust?1.f:0.f;
                    native_lighting.skyAmbientScale=ambient_scale;
                    native_lighting.skySunlightScale=hdr?sunlight_hdr_scale:sunlight_scale;
                    native_lighting.cloudShadow=sky->getCloudShadow();
                    native_lighting.hazeDensity=sky->getHazeDensity();
                    native_lighting.densityMultiplier=sky->getDensityMultiplier();
                    native_lighting.maxY=sky->getMaxY();
                    native_lighting.preExposure=1.f;
                    native_lighting.ssaoIrradianceScale=
                        gSavedSettings.getF32("RenderSSAOIrradianceScale");
                    native_lighting.ssaoIrradianceMax=
                        gSavedSettings.getF32("RenderSSAOIrradianceMax");
                    const LLVector3 ssao_effect=gSavedSettings.getVector3("RenderSSAOEffect");
                    native_lighting.ssaoEffectValue=ssao_effect.mV[0];
                    native_lighting.ssaoEffectSaturation=ssao_effect.mV[1];
                }
                else
                {
                    // Fail closed: the default packet is valid, so explicitly
                    // invalidate a capture that has no frame-local sky state.
                    native_lighting.preExposure=0.f;
                }
            }
            if(parity_requested && native_view.width && native_view.height)
            {
                FiredodoRenderBridge::getInstance().captureNativeTerrainParityBaseline(
                    parity_reference,native_view.width,native_view.height);
            }
        }
#endif
        for (std::vector<LLFace*>::iterator iter = mDrawFace.begin();
             iter != mDrawFace.end(); iter++)
        {
            LLFace *facep = *iter;

            llassert(gGL.getMatrixMode() == LLRender::MM_MODELVIEW);
            LLRenderPass::applyModelMatrix(&facep->getDrawable()->getRegion()->mRenderMatrix);

#if !LL_WINDOWS
            if(capture_probe && probeCapture.active())
            {
                try
                {
                    gGL.syncMatrices();
                    const glm::mat4 model_view=gGL.getModelviewMatrix();
                    const glm::mat4 clip=gGL.getProjectionMatrix()*model_view;
                    const glm::mat4 normal=glm::transpose(glm::inverse(model_view));
                    std::array<float,16> clip_gl{},view_gl{},normal_gl{};
                    std::memcpy(clip_gl.data(),glm::value_ptr(clip),sizeof(clip_gl));
                    std::memcpy(view_gl.data(),glm::value_ptr(model_view),sizeof(view_gl));
                    std::memcpy(normal_gl.data(),glm::value_ptr(normal),sizeof(normal_gl));
                    firedodo_native::TerrainDrawMatrices matrices;
                    matrices.modelViewProjection=firedodo_native::terrainClipFromOpenGL(clip_gl);
                    matrices.modelView=firedodo_native::terrainMatrixFromOpenGL(view_gl);
                    matrices.normalTransform=firedodo_native::terrainMatrixFromOpenGL(normal_gl);
                    probeCapture.terrainView.matrices.push_back(std::move(matrices));
                }
                catch(...) { probeCapture.fail("default-source-terrain-view-ownership"); }
            }

            if (capture_matrices && native_view.width && native_view.height)
            {
                gGL.syncMatrices();
                const glm::mat4 model_view=gGL.getModelviewMatrix();
                const glm::mat4 clip=gGL.getProjectionMatrix()*model_view;
                const glm::mat4 normal=glm::transpose(glm::inverse(model_view));
                std::array<float,16> clip_gl{},model_view_gl{},normal_gl{};
                std::memcpy(clip_gl.data(),glm::value_ptr(clip),sizeof(clip_gl));
                std::memcpy(model_view_gl.data(),glm::value_ptr(model_view),sizeof(model_view_gl));
                std::memcpy(normal_gl.data(),glm::value_ptr(normal),sizeof(normal_gl));
                firedodo_native::TerrainDrawMatrices matrices;
                matrices.modelViewProjection=firedodo_native::terrainClipFromOpenGL(clip_gl);
                matrices.modelView=firedodo_native::terrainMatrixFromOpenGL(model_view_gl);
                matrices.normalTransform=firedodo_native::terrainMatrixFromOpenGL(normal_gl);
                native_view.matrices.push_back(std::move(matrices));
            }
#endif

            facep->renderIndexed();
#if !LL_WINDOWS
            if(capture_probe && probeCapture.active())
                ++probeCapture.scene()->census.pass(firedodo_native::ReflectionProbeSourcePass::Terrain).drawn;
            firedodo_directional_shadow_capture::afterTerrain(*facep);
#endif
        }
#if !LL_WINDOWS
        if(capture_probe && probeCapture.active())
            probeCapture.finishTerrain(static_cast<firedodo_native::Id>(reinterpret_cast<std::uintptr_t>(this)));
        if (capture_matrices)
        {
            const auto& snapshot=nativeTerrainMaterialSnapshot();
            const bool complete=snapshot.ready()
                && native_view.valid(snapshot.draws().size());
            const bool submit_requested=nativeTerrainSubmissionPending();
            bool submitted=false;
            if(complete && submit_requested)
            {
                auto& bridge=FiredodoRenderBridge::getInstance();
                if(sky_terrain_present_requested)
                {
                    // One main-view frame can contain several terrain pools.
                    // Accumulate them all and submit once from renderFinalize,
                    // after the final pool has drawn. Reflection/probe passes
                    // are excluded by the staged sky frame+extent identity.
                    submitted=bridge.nativeTerrainSkyPresentationMatches(
                        snapshot.identity().frame,native_view.width,native_view.height) &&
                        nativeTerrainSkyAggregate().append(snapshot,native_view,native_lighting);
                }
                else
                    submitted=bridge.runNativeTerrainDiagnostic(
                        snapshot,native_view,parity_requested?&parity_reference:nullptr,
                        nativeTerrainSceneTransferPending(),
                        lighting_requested?&native_lighting:nullptr,sun_shadow_requested,
                        ambient_occlusion_requested,point_lights_requested,spot_lights_requested,
                        composition_requested,resolve_requested,dlss_requested,dlss_sdr_requested,
                        dlss_present_requested,false);
            }
            std::uint64_t hash=1469598103934665603ull;
            for(const auto& matrices:native_view.matrices)
            {
                const auto* bytes=reinterpret_cast<const std::uint8_t*>(&matrices);
                for(std::size_t index=0;index<sizeof(matrices);++index)
                    { hash^=bytes[index]; hash*=1099511628211ull; }
            }
            LL_INFOS("Firedodo") << (snapshot.material().mode==firedodo_native::TerrainMode::PbrMaterials?
                "NativeTerrainPbrMatrices v1 complete=":"NativeTerrainLegacyMatrices v1 complete=") <<complete
                <<" frame="<<LLFrameTimer::getFrameCount()
                <<" draws="<<native_view.matrices.size()
                <<" expectedDraws="<<snapshot.draws().size()
                <<" viewport="<<native_view.width<<"x"<<native_view.height
                <<" matrixHash=0x"<<std::hex<<hash<<std::dec
                <<" nativeSubmission="<<submitted<<LL_ENDL;
            if(!complete) native_view={};
            nativeTerrainMatrixCapturePending()=false;
            nativeTerrainSubmissionPending()=false;
            nativeTerrainParityPending()=false;
            nativeTerrainSceneTransferPending()=false;
            nativeTerrainLightingPending()=false;
            nativeTerrainSunShadowPending()=false;
            nativeTerrainAmbientOcclusionPending()=false;
            nativeTerrainPointLightsPending()=false;
            nativeTerrainSpotLightsPending()=false;
            nativeTerrainCompositionPending()=false;
            nativeTerrainResolvePending()=false;
            nativeTerrainDlssPending()=false;
            nativeTerrainDlssSdrPending()=false;
            nativeTerrainDlssPresentPending()=false;
            nativeTerrainSkyPresentPending()=false;
        }
#endif
    }
}

void LLDrawPoolTerrain::renderFullShader()
{
    const bool use_local_materials = gLocalTerrainMaterials.makeMaterialsReady(true, false);
    // Hack! Get the region that this draw pool is rendering from!
    LLViewerRegion *regionp = mDrawFace[0]->getDrawable()->getVObj()->getRegion();
    LLVLComposition *compp = regionp->getComposition();
    const bool use_textures = !use_local_materials && (compp->getMaterialType() == LLTerrainMaterials::Type::TEXTURE);

    if (use_textures)
    {
        captureNativeTerrainInventory(false, true, TERRAIN_PAINT_TYPE_HEIGHTMAP_WITH_NOISE);
        captureNativeTerrainGeometry(true);
        // Use textures
        sShader = &gDeferredTerrainProgram;
        sShader->bind();
        renderFullShaderTextures();
    }
    else
    {
        // Use materials
        U32 paint_type = use_local_materials ? gLocalTerrainMaterials.getPaintType() : compp->getPaintType();
        paint_type = llclamp(paint_type, 0, TERRAIN_PAINT_TYPE_COUNT);
        captureNativeTerrainInventory(use_local_materials, false, paint_type);
        captureNativeTerrainGeometry(false);
        sShader = &gDeferredPBRTerrainProgram[paint_type];
        sShader->bind();
        renderFullShaderPBR(use_local_materials);
    }
}

void LLDrawPoolTerrain::captureNativeTerrainGeometry(bool legacy_textures)
{
#if !LL_WINDOWS
    if(nativeDefaultProbeTerrainView())
    {
        captureDefaultProbeTerrainGeometry(this,mDrawFace);
        return;
    }
    if(!nativeTerrainMainView()) return;
    nativeTerrainMaterialCapturePending()=false;
    static LLCachedControl<bool> capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainCaptureOnce", false);
    static LLCachedControl<bool> legacy_capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainLegacyCaptureOnce", false);
    static LLCachedControl<bool> matrix_capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainLegacyMatricesOnce", false);
    static LLCachedControl<bool> native_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainOnce", false);
    static LLCachedControl<bool> parity_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainParityOnce", false);
    static LLCachedControl<bool> scene_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainSceneOnce", false);
    static LLCachedControl<bool> lighting_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainLightingOnce", false);
    static LLCachedControl<bool> shadow_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainShadowOnce", false);
    static LLCachedControl<bool> ssao_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainSSAOOnce", false);
    static LLCachedControl<bool> point_lights_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainPointLightsOnce", false);
    static LLCachedControl<bool> spot_lights_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainSpotLightsOnce", false);
    static LLCachedControl<bool> compose_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainComposeOnce", false);
    static LLCachedControl<bool> resolve_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainResolveOnce", false);
    static LLCachedControl<bool> dlss_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainDLSSOnce", false);
    static LLCachedControl<bool> dlss_sdr_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainDLSSSdrOnce", false);
    static LLCachedControl<bool> dlss_present_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainDLSSPresentOnce", false);
    const bool sky_terrain_present_once=FiredodoRenderBridge::getInstance().
        nativeTerrainSkyPresentationPending();
    if ((!capture_once && !legacy_capture_once && !matrix_capture_once && !native_once && !parity_once &&
         !scene_once && !lighting_once && !shadow_once && !ssao_once && !point_lights_once &&
         !spot_lights_once && !compose_once && !resolve_once && !dlss_once && !dlss_sdr_once &&
         !dlss_present_once && !sky_terrain_present_once)
        || mDrawFace.empty())
    {
        return;
    }
    if (capture_once)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainCaptureOnce", false);
    nativeTerrainMaterialCapturePending()=true;

    struct FaceStorage
    {
        std::vector<firedodo_native::TerrainVertex> vertices;
        std::vector<std::uint32_t> indices;
        LLVertexBuffer* buffer=nullptr;
        LLViewerRegion* region=nullptr;
        U32 geom_index=0,index_start=0;
    };
    std::vector<FaceStorage> storage;
    storage.reserve(mDrawFace.size());
    firedodo_native::TerrainCheck preparation=firedodo_native::TerrainCheck::Ready;

    for (LLFace* facep : mDrawFace)
    {
        if (!facep || !facep->getDrawable() || !facep->getVertexBuffer()
            || !facep->getGeomCount() || !facep->getIndicesCount())
        {
            preparation=firedodo_native::TerrainCheck::Missing;
            break;
        }
        FaceStorage face;
        face.buffer=facep->getVertexBuffer();
        face.region=facep->getDrawable()->getVObj()->getRegion();
        face.geom_index=facep->getGeomIndex();
        face.index_start=facep->getIndicesStart();
        face.vertices.resize(facep->getGeomCount());
        face.indices.resize(facep->getIndicesCount());

        LLStrider<LLVector3> position,normal;
        LLStrider<LLVector4a> tangent;
        LLStrider<LLVector2> uv0,uv1;
        LLStrider<U16> indices;
        const S32 vertex_count=static_cast<S32>(face.vertices.size());
        const S32 index_count=static_cast<S32>(face.indices.size());
        const U32 vertex_count_u=static_cast<U32>(vertex_count);
        const U32 index_count_u=static_cast<U32>(index_count);
        const bool mapped=face.buffer->getVertexStrider(position,face.geom_index,vertex_count)
            && face.buffer->getNormalStrider(normal,face.geom_index,vertex_count)
            && face.buffer->getTangentStrider(tangent,face.geom_index,vertex_count)
            && face.buffer->getTexCoord0Strider(uv0,face.geom_index,vertex_count)
            && face.buffer->getTexCoord1Strider(uv1,face.geom_index,vertex_count)
            && face.buffer->getIndexStrider(indices,face.index_start,index_count);
        if (!mapped)
        {
            face.buffer->unmapBuffer();
            preparation=firedodo_native::TerrainCheck::Missing;
            break;
        }
        for (U32 vertex=0;vertex<vertex_count_u;++vertex)
        {
            auto& output=face.vertices[vertex];
            output.position={position[vertex].mV[0],position[vertex].mV[1],position[vertex].mV[2]};
            output.normal={normal[vertex].mV[0],normal[vertex].mV[1],normal[vertex].mV[2]};
            const F32* tangent_value=tangent[vertex].getF32ptr();
            output.tangent={tangent_value[0],tangent_value[1],tangent_value[2],tangent_value[3]};
            output.uv0={uv0[vertex].mV[0],uv0[vertex].mV[1]};
            output.uv1={uv1[vertex].mV[0],uv1[vertex].mV[1]};
        }
        for (U32 index=0;index<index_count_u;++index)
        {
            const U32 absolute=indices[index];
            if (absolute<face.geom_index || absolute>=face.geom_index+vertex_count_u)
            {
                preparation=firedodo_native::TerrainCheck::InvalidData;
                break;
            }
            face.indices[index]=absolute-face.geom_index;
        }
        face.buffer->unmapBuffer();
        if (preparation!=firedodo_native::TerrainCheck::Ready) break;
        storage.push_back(std::move(face));
    }

    auto& snapshot=nativeTerrainGeometrySnapshot();
    static firedodo_native::Id epoch=0;
    const auto frame=static_cast<firedodo_native::Id>(LLFrameTimer::getFrameCount());
    const auto region=mDrawFace[0]->getDrawable()->getVObj()->getRegion();
    std::vector<firedodo_native::TerrainDrawSource> sources;
    sources.reserve(storage.size());
    if (preparation==firedodo_native::TerrainCheck::Ready)
    {
        for (const auto& face:storage)
        {
            firedodo_native::TerrainDrawSource source;
            source.resource=static_cast<firedodo_native::Id>(reinterpret_cast<std::uintptr_t>(face.buffer));
            source.revision=(static_cast<firedodo_native::Id>(face.buffer->getTypeMask())<<32)
                ^ (static_cast<firedodo_native::Id>(face.buffer->getNumVerts())<<16)
                ^ face.buffer->getNumIndices() ^ (static_cast<firedodo_native::Id>(face.geom_index)<<1)
                ^ face.index_start;
            if (!source.revision) source.revision=1;
            source.vertices=face.vertices.data(); source.vertexCount=face.vertices.size();
            source.indices=face.indices.data(); source.indexCount=face.indices.size();
            source.selectedIndexCount=static_cast<std::uint32_t>(face.indices.size());
            std::memcpy(source.model.data(),face.region->mRenderMatrix.mMatrix,sizeof(F32)*16);
            source.previousModel=source.model;
            sources.push_back(source);
        }
        firedodo_native::TerrainIdentity identity;
        identity.frame=frame; identity.epoch=++epoch;
        identity.resource=static_cast<firedodo_native::Id>(reinterpret_cast<std::uintptr_t>(region));
        identity.revision=frame;
        preparation=snapshot.capture(identity,sources.data(),sources.size());
    }
    else
    {
        snapshot.clear();
    }

    std::uint64_t hash=1469598103934665603ull;
    const auto hash_bytes=[&](const void* data,std::size_t count)
    {
        const auto* bytes=static_cast<const std::uint8_t*>(data);
        for(std::size_t i=0;i<count;++i) { hash^=bytes[i]; hash*=1099511628211ull; }
    };
    if (snapshot.ready())
    {
        hash_bytes(snapshot.vertices().data(),snapshot.vertices().size()*sizeof(snapshot.vertices()[0]));
        hash_bytes(snapshot.indices().data(),snapshot.indices().size()*sizeof(snapshot.indices()[0]));
    }
    LL_INFOS("Firedodo") << "NativeTerrainCapture v1 complete="<<snapshot.ready()
        <<" frame="<<frame<<" check="<<static_cast<unsigned>(preparation)
        <<" mode="<<(legacy_textures?"legacy":"pbr")
        <<" region="<<region->getRegionID()
        <<" faces="<<snapshot.draws().size()<<" vertices="<<snapshot.vertices().size()
        <<" indices="<<snapshot.indices().size()<<" hash=0x"<<std::hex<<hash<<std::dec
        <<" ownedGeometry="<<snapshot.ready()
        <<" materialSnapshot=0 textureSnapshot=0 nativeSubmission=0"
        <<" nativeMaterialSupport=1"
        <<LL_ENDL;
#else
    (void)legacy_textures;
#endif
}

void LLDrawPoolTerrain::captureNativeTerrainLegacySnapshot(const S32* texture_units,
    const LLVector4& object_plane_s,const LLVector4& object_plane_t)
{
#if !LL_WINDOWS
    if(!nativeDefaultProbeTerrainView() && (!nativeTerrainMainView() || !nativeTerrainMaterialCapturePending())) return;
    firedodo_native::TerrainMaterialState material;
    material.mode=firedodo_native::TerrainMode::LegacyTextures;
    material.paint=firedodo_native::TerrainPaintMode::HeightBlend;
    material.legacyDetailScale=sDetailScale;
    for(U32 component=0;component<4;++component)
    {
        material.objectPlaneS[component]=object_plane_s.mV[component];
        material.objectPlaneT[component]=object_plane_t.mV[component];
    }
    std::vector<std::pair<firedodo_native::TerrainTextureRole,S32>> units;
    for(U32 slot=0;slot<5;++slot)
        units.emplace_back(static_cast<firedodo_native::TerrainTextureRole>(slot),texture_units[slot]);
    captureNativeTerrainSnapshot(material,units);
#else
    (void)texture_units;
    (void)object_plane_s;
    (void)object_plane_t;
#endif
}

void LLDrawPoolTerrain::captureNativeTerrainSnapshot(
    const firedodo_native::TerrainMaterialState& material,
    const std::vector<std::pair<firedodo_native::TerrainTextureRole,S32>>& texture_units,
    const std::string& source_diagnostic)
{
#if !LL_WINDOWS
    if(nativeDefaultProbeTerrainView())
    {
        captureDefaultProbeTerrainMaterial(material,texture_units,source_diagnostic);
        return;
    }
    if(!nativeTerrainMainView()) return;
    static LLCachedControl<bool> capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainLegacyCaptureOnce", false);
    static LLCachedControl<bool> matrix_capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainLegacyMatricesOnce", false);
    static LLCachedControl<bool> native_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainOnce", false);
    static LLCachedControl<bool> parity_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainParityOnce", false);
    static LLCachedControl<bool> scene_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainSceneOnce", false);
    static LLCachedControl<bool> lighting_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainLightingOnce", false);
    static LLCachedControl<bool> shadow_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainShadowOnce", false);
    static LLCachedControl<bool> ssao_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainSSAOOnce", false);
    static LLCachedControl<bool> point_lights_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainPointLightsOnce", false);
    static LLCachedControl<bool> spot_lights_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainSpotLightsOnce", false);
    static LLCachedControl<bool> compose_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainComposeOnce", false);
    static LLCachedControl<bool> resolve_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainResolveOnce", false);
    static LLCachedControl<bool> dlss_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainDLSSOnce", false);
    static LLCachedControl<bool> dlss_sdr_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainDLSSSdrOnce", false);
    static LLCachedControl<bool> dlss_present_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainDLSSPresentOnce", false);
    const bool sky_terrain_present_once=FiredodoRenderBridge::getInstance().
        nativeTerrainSkyPresentationPending();
    if (!capture_once && !matrix_capture_once && !native_once && !parity_once && !scene_once &&
        !lighting_once && !shadow_once && !ssao_once && !point_lights_once &&
        !spot_lights_once && !compose_once && !resolve_once && !dlss_once && !dlss_sdr_once &&
        !dlss_present_once && !sky_terrain_present_once) return;
    const bool compare_parity=parity_once;
    const bool spot_lights_scene=spot_lights_once;
    const bool point_lights_scene=point_lights_once;
    const bool local_lights_scene=point_lights_scene || spot_lights_scene;
    const bool dlss_present_scene=dlss_present_once || sky_terrain_present_once;
    const bool dlss_sdr_scene=dlss_sdr_once || dlss_present_scene;
    const bool dlss_scene=dlss_once || dlss_sdr_scene;
    const bool resolve_scene=resolve_once || dlss_scene;
    const bool compose_scene=compose_once || resolve_scene;
    const bool light_scene=lighting_once || shadow_once || ssao_once || local_lights_scene ||
        compose_scene;
    const bool shadow_scene=shadow_once || ssao_once || local_lights_scene || compose_scene;
    const bool ssao_scene=ssao_once || local_lights_scene || compose_scene;
    const bool transfer_scene=scene_once || light_scene;
    const bool submit_native=native_once || compare_parity || transfer_scene;
    const bool capture_matrices=matrix_capture_once || submit_native;
    if(capture_once) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainLegacyCaptureOnce", false);
    if(matrix_capture_once) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainLegacyMatricesOnce", false);
    if(native_once) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainOnce", false);
    if(parity_once) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainParityOnce", false);
    if(scene_once) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainSceneOnce", false);
    if(lighting_once) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainLightingOnce", false);
    if(shadow_once) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainShadowOnce", false);
    if(ssao_once) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainSSAOOnce", false);
    if(point_lights_once)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainPointLightsOnce", false);
    if(spot_lights_once)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainSpotLightsOnce", false);
    if(compose_once)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainComposeOnce", false);
    if(resolve_once)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainResolveOnce", false);
    if(dlss_once)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainDLSSOnce", false);
    if(dlss_sdr_once)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainDLSSSdrOnce", false);
    if(dlss_present_once)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainDLSSPresentOnce", false);

    auto& geometry=nativeTerrainGeometrySnapshot();
    const auto frame=static_cast<firedodo_native::Id>(LLFrameTimer::getFrameCount());
    firedodo_native::TerrainCheck check=source_diagnostic.empty()?material.validate():
        firedodo_native::TerrainCheck::InvalidData;
    std::vector<firedodo_native::TerrainTexture> owned_textures(texture_units.size());
    std::string diagnostic=source_diagnostic;
    if(check!=firedodo_native::TerrainCheck::Ready && diagnostic.empty()) diagnostic="material-validation";
    std::vector<GLuint> texture_names(texture_units.size());
    GLint original_active=0,maximum_units=0;
    glGetIntegerv(GL_ACTIVE_TEXTURE,&original_active);
    glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&maximum_units);
    if(check==firedodo_native::TerrainCheck::Ready)
    {
        if(texture_units.empty() || texture_units.size()>firedodo_native::TerrainSnapshot::maxTextures ||
           original_active<GL_TEXTURE0 || maximum_units<=0)
        {
            check=firedodo_native::TerrainCheck::InvalidData;
            diagnostic="invalid-texture-binding-range";
        }
        for(std::size_t slot=0;check==firedodo_native::TerrainCheck::Ready && slot<texture_units.size();++slot)
        {
            const auto unit=texture_units[slot].second;
            if(unit<0 || unit>=maximum_units)
            {
                check=firedodo_native::TerrainCheck::Missing;
                diagnostic="inactive texture role="+std::to_string(static_cast<unsigned>(texture_units[slot].first));
                break;
            }
            glActiveTexture(GL_TEXTURE0+static_cast<GLenum>(unit));
            GLint name=0; glGetIntegerv(GL_TEXTURE_BINDING_2D,&name);
            texture_names[slot]=static_cast<GLuint>(name);
            if(!texture_names[slot])
            {
                check=firedodo_native::TerrainCheck::Missing;
                diagnostic="missing effective texture role="+std::to_string(static_cast<unsigned>(texture_units[slot].first));
            }
        }
    }
    if(original_active>=GL_TEXTURE0) glActiveTexture(static_cast<GLenum>(original_active));
    struct Api
    {
        decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
        decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
        decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
        decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
        decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
    } api;
    for (U32 slot=0;check==firedodo_native::TerrainCheck::Ready && slot<owned_textures.size();++slot)
    {
        firedodo_native::SkyTextureSnapshot captured;
        std::array<GLint,4> captured_swizzle{{GL_RED,GL_GREEN,GL_BLUE,GL_ALPHA}};
        std::string texture_diagnostic;
        firedodo_native::SkyTextureCheck texture_check;
        try
        {
            texture_check=firedodo_native::captureSkyTexture2D(api,texture_names[slot],0,
                gGLManager.mHasAnisotropic,firedodo_native::SkyTextureRole::Environment,
                texture_names[slot],captured,&texture_diagnostic,&captured_swizzle);
        }
        catch (const std::exception&)
        {
            texture_check=firedodo_native::SkyTextureCheck::Limit;
            texture_diagnostic="capture-exception";
        }
        if (texture_check!=firedodo_native::SkyTextureCheck::Ready)
        {
            check=static_cast<firedodo_native::TerrainCheck>(texture_check);
            diagnostic="role="+std::to_string(static_cast<unsigned>(texture_units[slot].first))+
                " texture="+std::to_string(texture_names[slot])+" "+texture_diagnostic;
            break;
        }
        auto& output=owned_textures[slot];
        output.resource=captured.resource; output.role=texture_units[slot].first;
        output.format=static_cast<firedodo_native::TerrainTextureFormat>(captured.format);
        output.u=static_cast<firedodo_native::TerrainTextureWrap>(captured.u);
        output.v=static_cast<firedodo_native::TerrainTextureWrap>(captured.v);
        output.filter=static_cast<firedodo_native::TerrainTextureFilter>(captured.filter);
        const auto component=[](GLint value) {
            using Component=firedodo_native::TerrainTextureComponent;
            switch(value)
            {
                case GL_RED: return Component::Red;
                case GL_GREEN: return Component::Green;
                case GL_BLUE: return Component::Blue;
                case GL_ALPHA: return Component::Alpha;
                case GL_ZERO: return Component::Zero;
                case GL_ONE: return Component::One;
                default: return Component::Red;
            }
        };
        for(U32 channel=0;channel<output.swizzle.size();++channel)
            output.swizzle[channel]=component(captured_swizzle[channel]);
        output.hasLastMip=captured.lastMip.has_value();
        output.lastMip=captured.lastMip ? *captured.lastMip : 0;
        output.mips.reserve(captured.mips.size());
        for (auto& mip:captured.mips)
            output.mips.push_back({mip.width,mip.height,std::move(mip.bytes)});
        output.revision=firedodo_native::terrainTextureContentRevision(output);
    }

    firedodo_native::TerrainSnapshot snapshot;
    if (check==firedodo_native::TerrainCheck::Ready)
    {
        if (!geometry.ready() || geometry.identity().frame!=frame)
        {
            check=firedodo_native::TerrainCheck::InvalidIdentity;
            diagnostic="geometry-frame-mismatch";
        }
        else
        {
            check=snapshot.capture(geometry.identity(),material,owned_textures.data(),
                owned_textures.size(),geometry);
        }
    }

    std::uint64_t bytes=0,hash=1469598103934665603ull;
    for(const auto& texture:owned_textures) for(const auto& mip:texture.mips)
    {
        bytes+=mip.bytes.size();
        for(const auto value:mip.bytes) { hash^=value; hash*=1099511628211ull; }
    }
    LL_INFOS("Firedodo") << (material.mode==firedodo_native::TerrainMode::PbrMaterials?
        "NativeTerrainPbrCapture v1 complete=":"NativeTerrainLegacyCapture v1 complete=") <<snapshot.ready()
        <<" frame="<<frame<<" check="<<static_cast<unsigned>(check)
        <<" faces="<<snapshot.draws().size()<<" vertices="<<snapshot.vertices().size()
        <<" indices="<<snapshot.indices().size()<<" textures="<<snapshot.textures().size()
        <<" textureBytes="<<bytes<<" textureHash=0x"<<std::hex<<hash<<std::dec
        <<" mode="<<static_cast<unsigned>(material.mode)<<" detailScale="<<material.legacyDetailScale
        <<" pbrDetail="<<material.pbrDetailMode<<" planarSamples="<<material.pbrPlanarSampleCount
        <<" triplanarBlend="<<material.pbrTriplanarBlendFactor<<" paint="<<static_cast<unsigned>(material.paint)
        <<" ownedMaterial="<<snapshot.ready()<<" ownedTextures="<<snapshot.ready()
        <<" nativeSubmission=0 diagnostic="<<diagnostic<<LL_ENDL;
    if(capture_matrices && snapshot.ready())
    {
        nativeTerrainMaterialSnapshot()=std::move(snapshot);
        nativeTerrainMatrixCapturePending()=true;
        nativeTerrainSubmissionPending()=submit_native;
        nativeTerrainParityPending()=compare_parity;
        nativeTerrainSceneTransferPending()=transfer_scene;
        nativeTerrainLightingPending()=light_scene;
        nativeTerrainSunShadowPending()=shadow_scene;
        nativeTerrainAmbientOcclusionPending()=ssao_scene;
        nativeTerrainPointLightsPending()=point_lights_scene;
        nativeTerrainSpotLightsPending()=spot_lights_scene;
        nativeTerrainCompositionPending()=compose_scene;
        nativeTerrainResolvePending()=resolve_scene;
        nativeTerrainDlssPending()=dlss_scene;
        nativeTerrainDlssSdrPending()=dlss_sdr_scene;
        nativeTerrainDlssPresentPending()=dlss_present_scene;
        nativeTerrainSkyPresentPending()=sky_terrain_present_once;
    }
    else if(capture_matrices)
    {
        if(sky_terrain_present_once) nativeTerrainSkyAggregate().failed=true;
        nativeTerrainMaterialSnapshot().clear();
        nativeTerrainFrameView()={};
        nativeTerrainLightingParameters()={};
        nativeTerrainMatrixCapturePending()=false;
        nativeTerrainSubmissionPending()=false;
        nativeTerrainParityPending()=false;
        nativeTerrainSceneTransferPending()=false;
        nativeTerrainLightingPending()=false;
        nativeTerrainSunShadowPending()=false;
        nativeTerrainAmbientOcclusionPending()=false;
        nativeTerrainPointLightsPending()=false;
        nativeTerrainSpotLightsPending()=false;
        nativeTerrainCompositionPending()=false;
        nativeTerrainResolvePending()=false;
        nativeTerrainDlssPending()=false;
        nativeTerrainDlssSdrPending()=false;
        nativeTerrainDlssPresentPending()=false;
        nativeTerrainSkyPresentPending()=false;
    }
#else
    (void)material;
    (void)texture_units;
    (void)source_diagnostic;
#endif
}

void LLDrawPoolTerrain::captureNativeTerrainInventory(bool use_local_materials,
                                                       bool use_textures,
                                                       U32 paint_type)
{
    static LLCachedControl<bool> capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainInventoryOnce", false);
    if (!capture_once || mDrawFace.empty())
    {
        return;
    }
    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeTerrainInventoryOnce", false);

    LLViewerRegion* regionp = mDrawFace[0]->getDrawable()->getVObj()->getRegion();
    LLVLComposition* compp = regionp ? regionp->getComposition() : nullptr;
    const U32 required_mask = LLVertexBuffer::MAP_VERTEX | LLVertexBuffer::MAP_NORMAL |
        LLVertexBuffer::MAP_TANGENT | LLVertexBuffer::MAP_TEXCOORD0 |
        LLVertexBuffer::MAP_TEXCOORD1;
    std::set<LLVertexBuffer*> buffers;
    U64 vertices=0,indices=0;
    U32 invalid_faces=0,missing_attributes=0,foreign_regions=0;
    for (LLFace* facep : mDrawFace)
    {
        if (!facep || !facep->getDrawable() || !facep->getVertexBuffer())
        {
            ++invalid_faces;
            continue;
        }
        LLVertexBuffer* buffer=facep->getVertexBuffer();
        buffers.insert(buffer);
        vertices+=facep->getGeomCount();
        indices+=facep->getIndicesCount();
        if ((buffer->getTypeMask()&required_mask)!=required_mask) ++missing_attributes;
        if (static_cast<U32>(facep->getGeomIndex())+facep->getGeomCount()>buffer->getNumVerts()
            || facep->getIndicesStart()+facep->getIndicesCount()>buffer->getNumIndices()
            || facep->getIndicesCount()%3) ++invalid_faces;
        if (facep->getDrawable()->getVObj()->getRegion()!=regionp) ++foreign_regions;
    }

    U32 texture_roles=0,fallback_roles=0,texture_pixels=0;
    const auto account=[&](LLViewerTexture* texture, bool fallback)
    {
        ++texture_roles;
        fallback_roles+=fallback ? 1u : 0u;
        if (texture && texture->getWidth()>0 && texture->getHeight()>0)
            texture_pixels+=static_cast<U32>(texture->getWidth()*texture->getHeight());
    };
    if (use_textures && compp)
    {
        for (U32 slot=0;slot<LLVLComposition::ASSET_COUNT;++slot)
        {
            LLViewerTexture* texture=LLPipeline::sRenderTextures
                ? compp->mDetailTextures[slot].get()
                : LLViewerFetchedTexture::sDefaultDiffuseImagep.get();
            account(texture,!LLPipeline::sRenderTextures || !compp->mDetailTextures[slot]);
        }
        account(mAlphaRampImagep.get(),!mAlphaRampImagep);
    }
    else if (compp)
    {
        LLPointer<LLFetchedGLTFMaterial> (*fetched)[LLVLComposition::ASSET_COUNT]
            = &compp->mDetailRenderMaterials;
        if (use_local_materials) fetched=&gLocalTerrainMaterials.mDetailRenderMaterials;
        for (U32 slot=0;slot<LLVLComposition::ASSET_COUNT;++slot)
        {
            const LLFetchedGLTFMaterial* material=(*fetched)[slot].get();
            account(material && material->mBaseColorTexture
                ? material->mBaseColorTexture.get() : LLViewerFetchedTexture::sWhiteImagep.get(),
                !material || !material->mBaseColorTexture);
            if (sPBRDetailMode>=TERRAIN_PBR_DETAIL_NORMAL)
                account(material && material->mNormalTexture
                    ? material->mNormalTexture.get() : LLViewerFetchedTexture::sFlatNormalImagep.get(),
                    !material || !material->mNormalTexture);
            if (sPBRDetailMode>=TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
                account(material && material->mMetallicRoughnessTexture
                    ? material->mMetallicRoughnessTexture.get() : LLViewerFetchedTexture::sWhiteImagep.get(),
                    !material || !material->mMetallicRoughnessTexture);
            if (sPBRDetailMode>=TERRAIN_PBR_DETAIL_EMISSIVE)
                account(material && material->mEmissiveTexture
                    ? material->mEmissiveTexture.get() : LLViewerFetchedTexture::sWhiteImagep.get(),
                    !material || !material->mEmissiveTexture);
        }
        if (paint_type==TERRAIN_PAINT_TYPE_PBR_PAINTMAP)
        {
            LLViewerTexture* paint=use_local_materials
                ? gLocalTerrainMaterials.getPaintMap() : compp->getPaintMap();
            account(paint ? paint : LLViewerTexture::sBlackImagep.get(),!paint);
        }
        else
        {
            account(m2DAlphaRampImagep.get(),!m2DAlphaRampImagep);
        }
    }

    const bool complete=regionp && compp && !invalid_faces && !missing_attributes
        && !foreign_regions && indices && !(indices%3) && texture_roles;
    LL_INFOS("Firedodo") << "NativeTerrainInventory v1 complete="<<complete
        <<" frame="<<LLFrameTimer::getFrameCount()
        <<" region="<<(regionp ? regionp->getRegionID().asString() : std::string("none"))
        <<" mode="<<(use_textures ? "legacy" : "pbr")
        <<" localMaterials="<<use_local_materials
        <<" paint="<<paint_type<<" pbrDetail="<<sPBRDetailMode
        <<" faces="<<mDrawFace.size()<<" vbos="<<buffers.size()
        <<" vertices="<<vertices<<" indices="<<indices
        <<" invalidFaces="<<invalid_faces
        <<" missingAttributes="<<missing_attributes
        <<" foreignRegions="<<foreign_regions
        <<" textureRoles="<<texture_roles<<" fallbackRoles="<<fallback_roles
        <<" baseTexturePixels="<<texture_pixels
        <<" ownershipOverlaySeparate=1 ownedSnapshot=0 nativeSubmission=0"
        <<LL_ENDL;
}

void LLDrawPoolTerrain::renderFullShaderTextures()
{
    // Hack! Get the region that this draw pool is rendering from!
    LLViewerRegion *regionp = mDrawFace[0]->getDrawable()->getVObj()->getRegion();
    LLVLComposition *compp = regionp->getComposition();

// [SL:KB] - Patch: Render-TextureToggle (Catznip-4.0)
    LLViewerTexture *detail_texture0p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[0] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture1p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[1] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture2p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[2] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture3p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[3] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
// [/SL:KB]
//  LLViewerTexture *detail_texture0p = compp->mDetailTextures[0];
//  LLViewerTexture *detail_texture1p = compp->mDetailTextures[1];
//  LLViewerTexture *detail_texture2p = compp->mDetailTextures[2];
//  LLViewerTexture *detail_texture3p = compp->mDetailTextures[3];

    LLVector3d region_origin_global = gAgent.getRegion()->getOriginGlobal();
    F32 offset_x = (F32)fmod(region_origin_global.mdV[VX], 1.0/(F64)sDetailScale)*sDetailScale;
    F32 offset_y = (F32)fmod(region_origin_global.mdV[VY], 1.0/(F64)sDetailScale)*sDetailScale;

    LLVector4 tp0, tp1;

    tp0.setVec(sDetailScale, 0.0f, 0.0f, offset_x);
    tp1.setVec(0.0f, sDetailScale, 0.0f, offset_y);

    //
    // detail texture 0
    //
    S32 detail0 = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0);
    gGL.getTexUnit(detail0)->bind(detail_texture0p);
    gGL.getTexUnit(detail0)->setTextureAddressMode(LLTexUnit::TAM_WRAP);
    gGL.getTexUnit(detail0)->activate();

    LLGLSLShader* shader = LLGLSLShader::sCurBoundShaderPtr;
    llassert(shader);

    shader->uniform4fv(LLShaderMgr::OBJECT_PLANE_S, 1, tp0.mV);
    shader->uniform4fv(LLShaderMgr::OBJECT_PLANE_T, 1, tp1.mV);

    LLSettingsWater::ptr_t pwater = LLEnvironment::instance().getCurrentWater();

    //
    // detail texture 1
    //
    S32 detail1 = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL1);
    gGL.getTexUnit(detail1)->bind(detail_texture1p);
    gGL.getTexUnit(detail1)->setTextureAddressMode(LLTexUnit::TAM_WRAP);
    gGL.getTexUnit(detail1)->activate();

    // detail texture 2
    //
    S32 detail2 = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL2);
    gGL.getTexUnit(detail2)->bind(detail_texture2p);
    gGL.getTexUnit(detail2)->setTextureAddressMode(LLTexUnit::TAM_WRAP);
    gGL.getTexUnit(detail2)->activate();


    // detail texture 3
    //
    S32 detail3 = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL3);
    gGL.getTexUnit(detail3)->bind(detail_texture3p);
    gGL.getTexUnit(detail3)->setTextureAddressMode(LLTexUnit::TAM_WRAP);
    gGL.getTexUnit(detail3)->activate();

    //
    // Alpha Ramp
    //
    S32 alpha_ramp = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_ALPHARAMP);
    gGL.getTexUnit(alpha_ramp)->bind(m2DAlphaRampImagep);
    gGL.getTexUnit(alpha_ramp)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);

    const S32 native_units[5]={detail0,detail1,detail2,detail3,alpha_ramp};
    captureNativeTerrainLegacySnapshot(native_units,tp0,tp1);

    // GL_BLEND disabled by default
    drawLoop();

    // Disable multitexture
    sShader->disableTexture(LLViewerShaderMgr::TERRAIN_ALPHARAMP);
    sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0);
    sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL1);
    sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL2);
    sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL3);

    gGL.getTexUnit(alpha_ramp)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(alpha_ramp)->disable();
    gGL.getTexUnit(alpha_ramp)->activate();

    gGL.getTexUnit(detail3)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(detail3)->disable();
    gGL.getTexUnit(detail3)->activate();

    gGL.getTexUnit(detail2)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(detail2)->disable();
    gGL.getTexUnit(detail2)->activate();

    gGL.getTexUnit(detail1)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(detail1)->disable();
    gGL.getTexUnit(detail1)->activate();

    //----------------------------------------------------------------------------
    // Restore Texture Unit 0 defaults

    gGL.getTexUnit(detail0)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(detail0)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(detail0)->activate();
}

// *TODO: Investigate use of bindFast for PBR terrain textures
void LLDrawPoolTerrain::renderFullShaderPBR(bool use_local_materials)
{
    // Hack! Get the region that this draw pool is rendering from!
    LLViewerRegion *regionp = mDrawFace[0]->getDrawable()->getVObj()->getRegion();
    LLVLComposition *compp = regionp->getComposition();
    LLPointer<LLFetchedGLTFMaterial> (*fetched_materials)[LLVLComposition::ASSET_COUNT] = &compp->mDetailRenderMaterials;

    constexpr U32 terrain_material_count = LLVLComposition::ASSET_COUNT;
#ifdef SHOW_ASSERT
    constexpr U32 shader_material_count = 1 + LLViewerShaderMgr::TERRAIN_DETAIL3_BASE_COLOR - LLViewerShaderMgr::TERRAIN_DETAIL0_BASE_COLOR;
    llassert(shader_material_count == terrain_material_count);
#endif

    if (use_local_materials)
    {
        // Override region terrain with the global local override terrain
        fetched_materials = &gLocalTerrainMaterials.mDetailRenderMaterials;
    }
    const LLGLTFMaterial* materials[terrain_material_count];
    for (U32 i = 0; i < terrain_material_count; ++i)
    {
        materials[i] = (*fetched_materials)[i].get();
        if (!materials[i]) { materials[i] = &LLGLTFMaterial::sDefault; }
    }

    U32 paint_type = use_local_materials ? gLocalTerrainMaterials.getPaintType() : compp->getPaintType();
    paint_type = llclamp(paint_type, 0, TERRAIN_PAINT_TYPE_COUNT);

    S32 detail_basecolor[terrain_material_count];
    S32 detail_normal[terrain_material_count];
    S32 detail_metalrough[terrain_material_count];
    S32 detail_emissive[terrain_material_count];
    std::fill_n(detail_normal,terrain_material_count,-1);
    std::fill_n(detail_metalrough,terrain_material_count,-1);
    std::fill_n(detail_emissive,terrain_material_count,-1);

    for (U32 i = 0; i < terrain_material_count; ++i)
    {
        LLViewerTexture* detail_basecolor_texturep = nullptr;
        LLViewerTexture* detail_normal_texturep = nullptr;
        LLViewerTexture* detail_metalrough_texturep = nullptr;
        LLViewerTexture* detail_emissive_texturep = nullptr;

        const LLFetchedGLTFMaterial* fetched_material = (*fetched_materials)[i].get();
        if (fetched_material)
        {
            detail_basecolor_texturep = fetched_material->mBaseColorTexture;
            detail_normal_texturep = fetched_material->mNormalTexture;
            detail_metalrough_texturep = fetched_material->mMetallicRoughnessTexture;
            detail_emissive_texturep = fetched_material->mEmissiveTexture;
        }

        detail_basecolor[i] = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_BASE_COLOR + i);
        if (detail_basecolor_texturep)
        {
            gGL.getTexUnit(detail_basecolor[i])->bind(detail_basecolor_texturep);
        }
        else
        {
            gGL.getTexUnit(detail_basecolor[i])->bind(LLViewerFetchedTexture::sWhiteImagep);
        }
        gGL.getTexUnit(detail_basecolor[i])->setTextureAddressMode(LLTexUnit::TAM_WRAP);
        gGL.getTexUnit(detail_basecolor[i])->activate();

        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_NORMAL)
        {
            detail_normal[i] = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_NORMAL + i);
            if (detail_normal_texturep)
            {
                gGL.getTexUnit(detail_normal[i])->bind(detail_normal_texturep);
            }
            else
            {
                gGL.getTexUnit(detail_normal[i])->bind(LLViewerFetchedTexture::sFlatNormalImagep);
            }
            gGL.getTexUnit(detail_normal[i])->setTextureAddressMode(LLTexUnit::TAM_WRAP);
            gGL.getTexUnit(detail_normal[i])->activate();
        }

        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
        {
            detail_metalrough[i] = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_METALLIC_ROUGHNESS + i);
            if (detail_metalrough_texturep)
            {
                gGL.getTexUnit(detail_metalrough[i])->bind(detail_metalrough_texturep);
            }
            else
            {
                gGL.getTexUnit(detail_metalrough[i])->bind(LLViewerFetchedTexture::sWhiteImagep);
            }
            gGL.getTexUnit(detail_metalrough[i])->setTextureAddressMode(LLTexUnit::TAM_WRAP);
            gGL.getTexUnit(detail_metalrough[i])->activate();
        }

        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_EMISSIVE)
        {
            detail_emissive[i] = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_EMISSIVE + i);
            if (detail_emissive_texturep)
            {
                gGL.getTexUnit(detail_emissive[i])->bind(detail_emissive_texturep);
            }
            else
            {
                gGL.getTexUnit(detail_emissive[i])->bind(LLViewerFetchedTexture::sWhiteImagep);
            }
            gGL.getTexUnit(detail_emissive[i])->setTextureAddressMode(LLTexUnit::TAM_WRAP);
            gGL.getTexUnit(detail_emissive[i])->activate();
        }
    }

    LLGLSLShader* shader = LLGLSLShader::sCurBoundShaderPtr;
    llassert(shader);

    // Like for PBR materials, PBR terrain texture transforms are defined by
    // the KHR_texture_transform spec, but with the following notable
    // differences:
    //   1) The PBR UV origin is defined as the Southwest corner of the region,
    //      with positive U facing East and positive V facing South.
    //   2) There is an additional scaling factor RenderTerrainPBRScale. If
    //      we've done our math right, RenderTerrainPBRScale should not affect the
    //      overall behavior of KHR_texture_transform
    //   3) There is only one texture transform per material, whereas
    //      KHR_texture_transform supports one texture transform per texture info.
    //      i.e. this isn't fully compliant with KHR_texture_transform, but is
    //      compliant when all texture infos used by a material have the same
    //      texture transform.
    LLGLTFMaterial::TextureTransform::PackTight transforms_packed[terrain_material_count];
#if !LL_WINDOWS
    LLGLTFMaterial::TextureTransform native_transforms[terrain_material_count];
#endif
    for (U32 i = 0; i < terrain_material_count; ++i)
    {
        const LLFetchedGLTFMaterial* fetched_material = (*fetched_materials)[i].get();
        LLGLTFMaterial::TextureTransform transform;
        if (fetched_material)
        {
            transform = fetched_material->mTextureTransform[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR];
#ifdef SHOW_ASSERT
            // Assert condition where the contents of the texture transforms
            // differ per texture info - we currently don't support this case.
            for (U32 ti = 1; ti < LLGLTFMaterial::GLTF_TEXTURE_INFO_COUNT; ++ti)
            {
                llassert(fetched_material->mTextureTransform[0] == fetched_material->mTextureTransform[ti]);
            }
#endif
        }
        // *NOTE: Notice here we are combining the scale from
        // RenderTerrainPBRScale into the KHR_texture_transform. This only
        // works if the scale is uniform and no other transforms are
        // applied to the terrain UVs.
#if !LL_WINDOWS
        native_transforms[i]=transform; // Preserve the raw KHR transform; native applies the same detail scale.
#endif
        transform.mScale.mV[VX] *= sPBRDetailScale;
        transform.mScale.mV[VY] *= sPBRDetailScale;

        transform.getPackedTight(transforms_packed[i]);
    }
    const U32 transform_param_count = LLGLTFMaterial::TextureTransform::PACK_TIGHT_SIZE * terrain_material_count;
    constexpr U32 vec4_size = 4;
    const U32 transform_vec4_count = (transform_param_count + (vec4_size - 1)) / vec4_size;
    llassert(transform_vec4_count == 5); // If false, need to update shader
    shader->uniform4fv(LLShaderMgr::TERRAIN_TEXTURE_TRANSFORMS, transform_vec4_count, (F32*)transforms_packed);

    LLSettingsWater::ptr_t pwater = LLEnvironment::instance().getCurrentWater();

    //
    // Alpha Ramp or paint map
    //
    S32 alpha_ramp = -1;
    S32 paint_map = -1;
    if (paint_type == TERRAIN_PAINT_TYPE_HEIGHTMAP_WITH_NOISE)
    {
        alpha_ramp = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_ALPHARAMP);
        gGL.getTexUnit(alpha_ramp)->bind(m2DAlphaRampImagep);
        gGL.getTexUnit(alpha_ramp)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
    }
    else if (paint_type == TERRAIN_PAINT_TYPE_PBR_PAINTMAP)
    {
        paint_map = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_PAINTMAP);
        LLViewerTexture* tex_paint_map = use_local_materials ? gLocalTerrainMaterials.getPaintMap() : compp->getPaintMap();
        // If no paintmap is available, fall back to rendering just material slot 1 (by binding the appropriate image)
        if (!tex_paint_map) { tex_paint_map = LLViewerTexture::sBlackImagep.get(); }
        // This is a paint map for four materials, but we save a channel by
        // storing the paintmap as the "difference" between slot 1 and the
        // other 3 slots.
        llassert(tex_paint_map->getComponents() == 3);
        gGL.getTexUnit(paint_map)->bind(tex_paint_map);
        gGL.getTexUnit(paint_map)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);

        shader->uniform1f(LLShaderMgr::REGION_SCALE, regionp->getWidth());
    }

    //
    // GLTF uniforms
    //

    LLColor4 base_color_factors[terrain_material_count];
    F32 metallic_factors[terrain_material_count];
    F32 roughness_factors[terrain_material_count];
    LLColor3 emissive_colors[terrain_material_count];
    F32 minimum_alphas[terrain_material_count];
    for (U32 i = 0; i < terrain_material_count; ++i)
    {
        const LLGLTFMaterial* material = materials[i];

        base_color_factors[i] = material->mBaseColor;
        metallic_factors[i] = material->mMetallicFactor;
        roughness_factors[i] = material->mRoughnessFactor;
        emissive_colors[i] = material->mEmissiveColor;
        // glTF 2.0 Specification 3.9.4. Alpha Coverage
        // mAlphaCutoff is only valid for LLGLTFMaterial::ALPHA_MODE_MASK
        // Use 0 here due to GLTF terrain blending (LLGLTFMaterial::bind uses
        // -1 for easier debugging)
        F32 min_alpha = -0.0f;
        if (material->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK)
        {
            // dividing the alpha cutoff by transparency here allows the shader to compare against
            // the alpha value of the texture without needing the transparency value
            min_alpha = material->mAlphaCutoff/material->mBaseColor.mV[3];
        }
        minimum_alphas[i] = min_alpha;
    }
    shader->uniform4fv(LLShaderMgr::TERRAIN_BASE_COLOR_FACTORS, terrain_material_count, (F32*)base_color_factors);
    if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
    {
        shader->uniform4f(LLShaderMgr::TERRAIN_METALLIC_FACTORS, metallic_factors[0], metallic_factors[1], metallic_factors[2], metallic_factors[3]);
        shader->uniform4f(LLShaderMgr::TERRAIN_ROUGHNESS_FACTORS, roughness_factors[0], roughness_factors[1], roughness_factors[2], roughness_factors[3]);
    }
    if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_EMISSIVE)
    {
        shader->uniform3fv(LLShaderMgr::TERRAIN_EMISSIVE_COLORS, terrain_material_count, (F32*)emissive_colors);
    }
    shader->uniform4f(LLShaderMgr::TERRAIN_MINIMUM_ALPHAS, minimum_alphas[0], minimum_alphas[1], minimum_alphas[2], minimum_alphas[3]);

#if !LL_WINDOWS
    if((nativeTerrainMainView() && nativeTerrainMaterialCapturePending()) || nativeDefaultProbeTerrainView())
    {
        using namespace firedodo_native;
        TerrainMaterialState native_material;
        native_material.mode=TerrainMode::PbrMaterials;
        native_material.paint=static_cast<TerrainPaintMode>(paint_type);
        native_material.pbrDetailScale=sPBRDetailScale;
        native_material.regionScale=regionp->getWidth();
        std::string source_diagnostic;
        // Shader permutations, including the two-decimal triplanar factor,
        // describe the code that actually drew this frame. Settings may have
        // changed while a shader reload is pending.
        const auto permutation=[&](const char* name)->std::string
        {
            const auto local=shader->mDefines.find(name);
            if(local!=shader->mDefines.end()) return local->second;
            const auto global=LLGLSLShader::sGlobalDefines.find(name);
            if(global!=LLGLSLShader::sGlobalDefines.end()) return global->second;
            throw std::invalid_argument(std::string("missing terrain permutation ")+name);
        };
        try
        {
            native_material.pbrDetailMode=std::stoi(permutation("TERRAIN_PBR_DETAIL"));
            native_material.pbrPlanarSampleCount=static_cast<std::uint32_t>(
                std::stoi(permutation("TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT")));
            native_material.pbrTriplanarBlendFactor=std::stof(permutation("TERRAIN_TRIPLANAR_BLEND_FACTOR"));
            const auto compiled_paint=std::stoi(permutation("TERRAIN_PAINT_TYPE"));
            if(compiled_paint!=static_cast<S32>(paint_type)) source_diagnostic="paint-permutation-mismatch";
            if(native_material.pbrDetailMode!=llclamp(sPBRDetailMode,TERRAIN_PBR_DETAIL_MIN,TERRAIN_PBR_DETAIL_MAX))
                source_diagnostic="detail-permutation-binding-mismatch";
        }
        catch(const std::exception& error)
        {
            source_diagnostic=std::string("terrain-permutation: ")+error.what();
        }
        std::vector<std::pair<TerrainTextureRole,S32>> native_units;
        native_units.reserve(17);
        for(U32 slot=0;slot<terrain_material_count;++slot)
        {
            const auto* material=materials[slot];
            auto& output=native_material.slots[slot];
            std::copy_n(base_color_factors[slot].mV,4,output.baseColor.begin());
            output.metallic=metallic_factors[slot];
            output.roughness=roughness_factors[slot];
            std::copy_n(emissive_colors[slot].mV,3,output.emissive.begin());
            output.minimumAlpha=minimum_alphas[slot];
            output.scale={{native_transforms[slot].mScale.mV[VX],native_transforms[slot].mScale.mV[VY]}};
            output.offset={{native_transforms[slot].mOffset.mV[VX],native_transforms[slot].mOffset.mV[VY]}};
            output.rotation=native_transforms[slot].mRotation;
            if(!std::isfinite(output.minimumAlpha) && source_diagnostic.empty())
                source_diagnostic="nonfinite minimumAlpha slot="+std::to_string(slot)+
                    " cutoff="+std::to_string(material->mAlphaCutoff)+
                    " baseAlpha="+std::to_string(material->mBaseColor.mV[3]);
            native_units.emplace_back(static_cast<TerrainTextureRole>(
                static_cast<unsigned>(TerrainTextureRole::BaseColor0)+slot),detail_basecolor[slot]);
            if(native_material.pbrDetailMode>=TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
                native_units.emplace_back(static_cast<TerrainTextureRole>(
                    static_cast<unsigned>(TerrainTextureRole::MetalRough0)+slot),detail_metalrough[slot]);
            if(native_material.pbrDetailMode>=TERRAIN_PBR_DETAIL_NORMAL)
                native_units.emplace_back(static_cast<TerrainTextureRole>(
                    static_cast<unsigned>(TerrainTextureRole::Normal0)+slot),detail_normal[slot]);
            if(native_material.pbrDetailMode>=TERRAIN_PBR_DETAIL_EMISSIVE)
                native_units.emplace_back(static_cast<TerrainTextureRole>(
                    static_cast<unsigned>(TerrainTextureRole::Emissive0)+slot),detail_emissive[slot]);
        }
        native_units.emplace_back(paint_type==TERRAIN_PAINT_TYPE_PBR_PAINTMAP?
            TerrainTextureRole::PaintMap:TerrainTextureRole::AlphaRamp,
            paint_type==TERRAIN_PAINT_TYPE_PBR_PAINTMAP?paint_map:alpha_ramp);
        captureNativeTerrainSnapshot(native_material,native_units,source_diagnostic);
    }
#endif

    // GL_BLEND disabled by default
    drawLoop();

    // Disable multitexture

    if (paint_type == TERRAIN_PAINT_TYPE_HEIGHTMAP_WITH_NOISE)
    {
        sShader->disableTexture(LLViewerShaderMgr::TERRAIN_ALPHARAMP);

        gGL.getTexUnit(alpha_ramp)->unbind(LLTexUnit::TT_TEXTURE);
        gGL.getTexUnit(alpha_ramp)->disable();
        gGL.getTexUnit(alpha_ramp)->activate();
    }
    else if (paint_type == TERRAIN_PAINT_TYPE_PBR_PAINTMAP)
    {
        sShader->disableTexture(LLViewerShaderMgr::TERRAIN_PAINTMAP);

        gGL.getTexUnit(paint_map)->unbind(LLTexUnit::TT_TEXTURE);
        gGL.getTexUnit(paint_map)->disable();
        gGL.getTexUnit(paint_map)->activate();
    }

    for (U32 i = 0; i < terrain_material_count; ++i)
    {
        sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_BASE_COLOR + i);
        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_NORMAL)
        {
            sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_NORMAL + i);
        }
        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
        {
            sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_METALLIC_ROUGHNESS + i);
        }
        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_EMISSIVE)
        {
            sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_EMISSIVE + i);
        }

        gGL.getTexUnit(detail_basecolor[i])->unbind(LLTexUnit::TT_TEXTURE);
        gGL.getTexUnit(detail_basecolor[i])->disable();
        gGL.getTexUnit(detail_basecolor[i])->activate();

        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_NORMAL)
        {
            gGL.getTexUnit(detail_normal[i])->unbind(LLTexUnit::TT_TEXTURE);
            gGL.getTexUnit(detail_normal[i])->disable();
            gGL.getTexUnit(detail_normal[i])->activate();
        }

        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
        {
            gGL.getTexUnit(detail_metalrough[i])->unbind(LLTexUnit::TT_TEXTURE);
            gGL.getTexUnit(detail_metalrough[i])->disable();
            gGL.getTexUnit(detail_metalrough[i])->activate();
        }

        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_EMISSIVE)
        {
            gGL.getTexUnit(detail_emissive[i])->unbind(LLTexUnit::TT_TEXTURE);
            gGL.getTexUnit(detail_emissive[i])->disable();
            gGL.getTexUnit(detail_emissive[i])->activate();
        }
    }
}

void LLDrawPoolTerrain::hilightParcelOwners()
{
    { //use fullbright shader for highlighting
        LLGLSLShader* old_shader = sShader;
        sShader->unbind();
        sShader = &gDeferredHighlightProgram;
        sShader->bind();
        gGL.diffuseColor4f(1, 1, 1, 1);
        LLGLEnable polyOffset(GL_POLYGON_OFFSET_FILL);
#if !LL_WINDOWS
        extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
        extern bool firedodoIsNativeD3D12UiPassScopeActive() noexcept;
        if (!firedodoIsNativeD3D12ZeroGlModeActive() && !firedodoIsNativeD3D12UiPassScopeActive())
        {
            glPolygonOffset(-1.0f, -1.0f);
        }
#endif
        renderOwnership();
        sShader = old_shader;
        sShader->bind();
    }

}

void LLDrawPoolTerrain::renderFull4TU()
{
#if !LL_WINDOWS
    // Hack! Get the region that this draw pool is rendering from!
    LLViewerRegion *regionp = mDrawFace[0]->getDrawable()->getVObj()->getRegion();
    LLVLComposition *compp = regionp->getComposition();
// [SL:KB] - Patch: Render-TextureToggle (Catznip-4.0)
    LLViewerTexture *detail_texture0p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[0] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture1p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[1] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture2p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[2] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture3p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[3] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
// [/SL:KB]
//  LLViewerTexture *detail_texture0p = compp->mDetailTextures[0];
//  LLViewerTexture *detail_texture1p = compp->mDetailTextures[1];
//  LLViewerTexture *detail_texture2p = compp->mDetailTextures[2];
//  LLViewerTexture *detail_texture3p = compp->mDetailTextures[3];

    LLVector3d region_origin_global = gAgent.getRegion()->getOriginGlobal();
    F32 offset_x = (F32)fmod(region_origin_global.mdV[VX], 1.0/(F64)sDetailScale)*sDetailScale;
    F32 offset_y = (F32)fmod(region_origin_global.mdV[VY], 1.0/(F64)sDetailScale)*sDetailScale;

    LLVector4 tp0, tp1;

    tp0.setVec(sDetailScale, 0.0f, 0.0f, offset_x);
    tp1.setVec(0.0f, sDetailScale, 0.0f, offset_y);

    gGL.blendFunc(LLRender::BF_ONE_MINUS_SOURCE_ALPHA, LLRender::BF_SOURCE_ALPHA);

    //----------------------------------------------------------------------------
    // Pass 1/1

    //
    // Stage 0: detail texture 0
    //
    gGL.getTexUnit(0)->activate();
    gGL.getTexUnit(0)->bind(detail_texture0p);

    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);

    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    //
    // Stage 1: Generate alpha ramp for detail0/detail1 transition
    //

    gGL.getTexUnit(1)->bind(m2DAlphaRampImagep.get());
    gGL.getTexUnit(1)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(1)->activate();

    //
    // Stage 2: Interpolate detail1 with existing based on ramp
    //
    gGL.getTexUnit(2)->bind(detail_texture1p);
    gGL.getTexUnit(2)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(2)->activate();

    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    //
    // Stage 3: Modulate with primary (vertex) color for lighting
    //
    gGL.getTexUnit(3)->bind(detail_texture1p);
    gGL.getTexUnit(3)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(3)->activate();

    gGL.getTexUnit(0)->activate();

    // GL_BLEND disabled by default
    drawLoop();

    //----------------------------------------------------------------------------
    // Second pass

    // Stage 0: Write detail3 into base
    //
    gGL.getTexUnit(0)->activate();
    gGL.getTexUnit(0)->bind(detail_texture3p);

    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    //
    // Stage 1: Generate alpha ramp for detail2/detail3 transition
    //
    gGL.getTexUnit(1)->bind(m2DAlphaRampImagep);
    gGL.getTexUnit(1)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(1)->activate();

    // Set the texture matrix
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.translatef(-2.f, 0.f, 0.f);

    //
    // Stage 2: Interpolate detail2 with existing based on ramp
    //
    gGL.getTexUnit(2)->bind(detail_texture2p);
    gGL.getTexUnit(2)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(2)->activate();

    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    //
    // Stage 3: Generate alpha ramp for detail1/detail2 transition
    //
    gGL.getTexUnit(3)->bind(m2DAlphaRampImagep);
    gGL.getTexUnit(3)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(3)->activate();

    // Set the texture matrix
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.translatef(-1.f, 0.f, 0.f);
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    gGL.getTexUnit(0)->activate();
    {
        LLGLEnable blend(GL_BLEND);
        drawLoop();
    }

    LLVertexBuffer::unbind();
    // Disable multitexture
    gGL.getTexUnit(3)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(3)->disable();
    gGL.getTexUnit(3)->activate();

    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    gGL.getTexUnit(2)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(2)->disable();
    gGL.getTexUnit(2)->activate();

    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    gGL.getTexUnit(1)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(1)->disable();
    gGL.getTexUnit(1)->activate();

    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    // Restore blend state
    gGL.setSceneBlendType(LLRender::BT_ALPHA);

    //----------------------------------------------------------------------------
    // Restore Texture Unit 0 defaults

    gGL.getTexUnit(0)->activate();
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);


    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.matrixMode(LLRender::MM_MODELVIEW);
#endif
}

void LLDrawPoolTerrain::renderFull2TU()
{
#if !LL_WINDOWS
    // Hack! Get the region that this draw pool is rendering from!
    LLViewerRegion *regionp = mDrawFace[0]->getDrawable()->getVObj()->getRegion();
    LLVLComposition *compp = regionp->getComposition();
// [SL:KB] - Patch: Render-TextureToggle (Catznip-4.0)
    LLViewerTexture *detail_texture0p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[0] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture1p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[1] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture2p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[2] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture3p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[3] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
// [/SL:KB]
//  LLViewerTexture *detail_texture0p = compp->mDetailTextures[0];
//  LLViewerTexture *detail_texture1p = compp->mDetailTextures[1];
//  LLViewerTexture *detail_texture2p = compp->mDetailTextures[2];
//  LLViewerTexture *detail_texture3p = compp->mDetailTextures[3];

    LLVector3d region_origin_global = gAgent.getRegion()->getOriginGlobal();
    F32 offset_x = (F32)fmod(region_origin_global.mdV[VX], 1.0/(F64)sDetailScale)*sDetailScale;
    F32 offset_y = (F32)fmod(region_origin_global.mdV[VY], 1.0/(F64)sDetailScale)*sDetailScale;

    LLVector4 tp0, tp1;

    tp0.setVec(sDetailScale, 0.0f, 0.0f, offset_x);
    tp1.setVec(0.0f, sDetailScale, 0.0f, offset_y);

    gGL.blendFunc(LLRender::BF_ONE_MINUS_SOURCE_ALPHA, LLRender::BF_SOURCE_ALPHA);

    //----------------------------------------------------------------------------
    // Pass 1/4

    //
    // Stage 0: Render detail 0 into base
    //
    gGL.getTexUnit(0)->bind(detail_texture0p);
    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);

    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    drawLoop();

    //----------------------------------------------------------------------------
    // Pass 2/4

    //
    // Stage 0: Generate alpha ramp for detail0/detail1 transition
    //
    gGL.getTexUnit(0)->bind(m2DAlphaRampImagep);

    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);

    //
    // Stage 1: Write detail1
    //
    gGL.getTexUnit(1)->bind(detail_texture1p);
    gGL.getTexUnit(1)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(1)->activate();

    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    gGL.getTexUnit(0)->activate();
    {
        LLGLEnable blend(GL_BLEND);
        drawLoop();
    }
    //----------------------------------------------------------------------------
    // Pass 3/4

    //
    // Stage 0: Generate alpha ramp for detail1/detail2 transition
    //
    gGL.getTexUnit(0)->bind(m2DAlphaRampImagep);

    // Set the texture matrix
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.translatef(-1.f, 0.f, 0.f);
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    //
    // Stage 1: Write detail2
    //
    gGL.getTexUnit(1)->bind(detail_texture2p);
    gGL.getTexUnit(1)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(1)->activate();

    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    {
        LLGLEnable blend(GL_BLEND);
        drawLoop();
    }

    //----------------------------------------------------------------------------
    // Pass 4/4

    //
    // Stage 0: Generate alpha ramp for detail2/detail3 transition
    //
    gGL.getTexUnit(0)->activate();
    gGL.getTexUnit(0)->bind(m2DAlphaRampImagep);
    // Set the texture matrix
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.translatef(-2.f, 0.f, 0.f);
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    // Stage 1: Write detail3
    gGL.getTexUnit(1)->bind(detail_texture3p);
    gGL.getTexUnit(1)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(1)->activate();

    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    gGL.getTexUnit(0)->activate();
    {
        LLGLEnable blend(GL_BLEND);
        drawLoop();
    }

    // Restore blend state
    gGL.setSceneBlendType(LLRender::BT_ALPHA);

    // Disable multitexture

    gGL.getTexUnit(1)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(1)->disable();
    gGL.getTexUnit(1)->activate();

    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    //----------------------------------------------------------------------------
    // Restore Texture Unit 0 defaults

    gGL.getTexUnit(0)->activate();
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);

    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.matrixMode(LLRender::MM_MODELVIEW);
#endif
}


void LLDrawPoolTerrain::renderSimple()
{
    LLVector4 tp0, tp1;

    //----------------------------------------------------------------------------
    // Pass 1/1

    // Stage 0: Base terrain texture pass
    mTexturep->addTextureStats(1024.f*1024.f);

    gGL.getTexUnit(0)->activate();
    gGL.getTexUnit(0)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(0)->bind(mTexturep);

    LLVector3 origin_agent = mDrawFace[0]->getDrawable()->getVObj()->getRegion()->getOriginAgent();
    F32 tscale = 1.f/256.f;
    tp0.setVec(tscale, 0.f, 0.0f, -1.f*(origin_agent.mV[0]/256.f));
    tp1.setVec(0.f, tscale, 0.0f, -1.f*(origin_agent.mV[1]/256.f));

    sShader->uniform4fv(LLShaderMgr::OBJECT_PLANE_S, 1, tp0.mV);
    sShader->uniform4fv(LLShaderMgr::OBJECT_PLANE_T, 1, tp1.mV);

    drawLoop();

    //----------------------------------------------------------------------------
    // Restore Texture Unit 0 defaults

    gGL.getTexUnit(0)->activate();
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.matrixMode(LLRender::MM_MODELVIEW);
}

//============================================================================

void LLDrawPoolTerrain::renderOwnership()
{
    LLGLSPipelineAlpha gls_pipeline_alpha;

    llassert(!mDrawFace.empty());

    // Each terrain pool is associated with a single region.
    // We need to peek back into the viewer's data to find out
    // which ownership overlay texture to use.
    LLFace                  *facep              = mDrawFace[0];
    LLDrawable              *drawablep          = facep->getDrawable();
    const LLViewerObject    *objectp                = drawablep->getVObj();
    const LLVOSurfacePatch  *vo_surface_patchp  = (LLVOSurfacePatch *)objectp;
    LLSurfacePatch          *surface_patchp     = vo_surface_patchp->getPatch();
    LLSurface               *surfacep           = surface_patchp->getSurface();
    LLViewerRegion          *regionp            = surfacep->getRegion();
    LLViewerParcelOverlay   *overlayp           = regionp->getParcelOverlay();
    LLViewerTexture         *texturep           = overlayp->getTexture();

    gGL.getTexUnit(0)->bind(texturep);

    // *NOTE: Because the region is 256 meters wide, but has 257 pixels, the
    // texture coordinates for pixel 256x256 is not 1,1. This makes the
    // ownership map not line up with the selection. We address this with
    // a texture matrix multiply.
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.pushMatrix();

    const F32 TEXTURE_FUDGE = 257.f / 256.f;
    gGL.scalef( TEXTURE_FUDGE, TEXTURE_FUDGE, 1.f );
    for (std::vector<LLFace*>::iterator iter = mDrawFace.begin();
         iter != mDrawFace.end(); iter++)
    {
        LLFace *facep = *iter;
        facep->renderIndexed();
    }

    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.popMatrix();
    gGL.matrixMode(LLRender::MM_MODELVIEW);
}


void LLDrawPoolTerrain::dirtyTextures(const std::set<LLViewerFetchedTexture*>& textures)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    LLViewerFetchedTexture* tex = LLViewerTextureManager::staticCastToFetchedTexture(mTexturep) ;
    if (tex && textures.find(tex) != textures.end())
    {
        for (std::vector<LLFace*>::iterator iter = mReferences.begin();
             iter != mReferences.end(); iter++)
        {
            LLFace *facep = *iter;
            gPipeline.markTextured(facep->getDrawable());
        }
    }
}

LLViewerTexture *LLDrawPoolTerrain::getTexture()
{
    return mTexturep;
}

LLViewerTexture *LLDrawPoolTerrain::getDebugTexture()
{
    return mTexturep;
}


LLColor3 LLDrawPoolTerrain::getDebugColor() const
{
    return LLColor3(0.f, 0.f, 1.f);
}
