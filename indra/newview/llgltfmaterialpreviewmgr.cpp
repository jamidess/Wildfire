/**
 * @file llgltfmaterialpreviewmgr.cpp
 *
 * $LicenseInfo:firstyear=2023&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2023, Linden Research, Inc.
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

#include "llgltfmaterialpreviewmgr.h"

#include <cstdlib>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

#include "llavatarappearancedefines.h"
#include "llenvironment.h"
#include "llselectmgr.h"
#include "llviewercamera.h"
#include "llviewercontrol.h"
#include "llviewerobject.h"
#include "llviewershadermgr.h"
#include "llviewertexturelist.h"
#include "llviewerwindow.h"
#include "llvolumemgr.h"
#include "pipeline.h"
#include "firedodo_viewer_d3d12_scopes_internal.h"
#include "firedodo_z2_material_geometry_probe.h"

LLGLTFMaterialPreviewMgr gGLTFMaterialPreviewMgr;

namespace firedodo_z2_material_geometry
{
static thread_local Probe* sProbe = nullptr;

Probe* exchangeProbeForTest(Probe* probe) noexcept
{
    return std::exchange(sProbe, probe);
}
}

extern void firedodoQueryVertexBufferSerialAndEpoch(
    const LLVertexBuffer*, std::uint64_t&, std::uint32_t&) noexcept;

namespace
{
    constexpr S32 FULLY_LOADED = 0;
    constexpr S32 NOT_LOADED = 99;
};

LLGLTFPreviewTexture::MaterialLoadLevels::MaterialLoadLevels()
{
    for (U32 i = 0; i < LLGLTFMaterial::GLTF_TEXTURE_INFO_COUNT; ++i)
    {
        levels[i] = NOT_LOADED;
    }
}

bool LLGLTFPreviewTexture::MaterialLoadLevels::isFullyLoaded()
{
    for (U32 i = 0; i < LLGLTFMaterial::GLTF_TEXTURE_INFO_COUNT; ++i)
    {
        if (levels[i] != FULLY_LOADED) { return false; }
    }
    return true;
}

S32& LLGLTFPreviewTexture::MaterialLoadLevels::operator[](size_t i)
{
    llassert(i >= 0 && i < LLGLTFMaterial::GLTF_TEXTURE_INFO_COUNT);
    return levels[i];
}

const S32& LLGLTFPreviewTexture::MaterialLoadLevels::operator[](size_t i) const
{
    llassert(i >= 0 && i < LLGLTFMaterial::GLTF_TEXTURE_INFO_COUNT);
    return levels[i];
}

bool LLGLTFPreviewTexture::MaterialLoadLevels::operator<(const MaterialLoadLevels& other) const
{
    bool less = false;
    for (U32 i = 0; i < LLGLTFMaterial::GLTF_TEXTURE_INFO_COUNT; ++i)
    {
        if (((*this)[i] > other[i])) { return false; }
        less = less || ((*this)[i] < other[i]);
    }
    return less;
}

bool LLGLTFPreviewTexture::MaterialLoadLevels::operator>(const MaterialLoadLevels& other) const
{
    bool great = false;
    for (U32 i = 0; i < LLGLTFMaterial::GLTF_TEXTURE_INFO_COUNT; ++i)
    {
        if (((*this)[i] < other[i])) { return false; }
        great = great || ((*this)[i] > other[i]);
    }
    return great;
}

namespace
{
    void fetch_texture_for_ui(LLPointer<LLViewerFetchedTexture>& img, const LLUUID& id)
    {
        if (!img && id.notNull())
        {
            if (LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(id))
            {
                LLViewerObject* obj = LLSelectMgr::getInstance()->getSelection()->getFirstObject();
                if (obj)
                {
                    LLViewerTexture* viewerTexture = obj->getBakedTextureForMagicId(id);
                    img = viewerTexture ? dynamic_cast<LLViewerFetchedTexture*>(viewerTexture) : NULL;
                }
            }
            else
            {
                img = LLViewerTextureManager::getFetchedTexture(id, FTT_DEFAULT, true, LLGLTexture::BOOST_NONE, LLViewerTexture::LOD_TEXTURE);
            }
        }
        if (img)
        {
            img->setBoostLevel(LLGLTexture::BOOST_PREVIEW);
            img->forceToSaveRawImage(0);
        }
    };

    // *NOTE: Does not use the same conventions as texture discard level. Lower is better.
    S32 get_texture_load_level(const LLPointer<LLViewerFetchedTexture>& texture)
    {
        if (!texture) { return FULLY_LOADED; }
        const S32 raw_level = texture->getDiscardLevel();
        if (raw_level < 0) { return NOT_LOADED; }
        return raw_level;
    }

    LLGLTFPreviewTexture::MaterialLoadLevels get_material_load_levels(LLFetchedGLTFMaterial& material)
    {
        llassert(!material.isFetching());

        using MaterialTextures = LLPointer<LLViewerFetchedTexture>*[LLGLTFMaterial::GLTF_TEXTURE_INFO_COUNT];

        MaterialTextures textures;

        textures[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR] = &material.mBaseColorTexture;
        textures[LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL] = &material.mNormalTexture;
        textures[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS] = &material.mMetallicRoughnessTexture;
        textures[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE] = &material.mEmissiveTexture;

        LLGLTFPreviewTexture::MaterialLoadLevels levels;

        for (U32 i = 0; i < LLGLTFMaterial::GLTF_TEXTURE_INFO_COUNT; ++i)
        {
            fetch_texture_for_ui(*textures[i], material.mTextureId[i]);
            levels[i] = get_texture_load_level(*textures[i]);
        }

        return levels;
    }

    // Is the material loaded enough to start rendering a preview?
    bool is_material_loaded_enough_for_ui(LLFetchedGLTFMaterial& material)
    {
        if (material.isFetching())
        {
            return false;
        }

        LLGLTFPreviewTexture::MaterialLoadLevels levels = get_material_load_levels(material);

        for (U32 i = 0; i < LLGLTFMaterial::GLTF_TEXTURE_INFO_COUNT; ++i)
        {
            if (levels[i] == NOT_LOADED)
            {
                return false;
            }
        }

        return true;
    }

};  // namespace

LLGLTFPreviewTexture::LLGLTFPreviewTexture(LLPointer<LLFetchedGLTFMaterial> material, S32 width)
    : LLViewerDynamicTexture(width, width, 4, EOrder::ORDER_MIDDLE, false)
    , mGLTFMaterial(material)
{
}

// static
LLPointer<LLGLTFPreviewTexture> LLGLTFPreviewTexture::create(LLPointer<LLFetchedGLTFMaterial> material)
{
    return new LLGLTFPreviewTexture(material, LLPipeline::MAX_PREVIEW_WIDTH);
}

bool LLGLTFPreviewTexture::needsRender()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_UI;

    if (!mShouldRender && mBestLoad.isFullyLoaded()) { return false; }
    MaterialLoadLevels current_load = get_material_load_levels(*mGLTFMaterial.get());
    if (current_load < mBestLoad)
    {
        mShouldRender = true;
        mBestLoad = current_load;
        return true;
    }
    return mShouldRender;
}

void LLGLTFPreviewTexture::preRender(bool clear_depth)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_UI;

    llassert(mShouldRender);
    if (!mShouldRender) { return; }

    LLViewerDynamicTexture::preRender(clear_depth);
}


namespace {

struct GLTFPreviewModel
{
    GLTFPreviewModel(LLPointer<LLDrawInfo>& info, const LLMatrix4& mat)
    : mDrawInfo(info)
    , mModelMatrix(mat)
    {
        mDrawInfo->mModelMatrix = &mModelMatrix;
    }
    GLTFPreviewModel(GLTFPreviewModel&) = delete;
    ~GLTFPreviewModel()
    {
        // No model matrix necromancy
        llassert(gGLLastMatrix != &mModelMatrix);
        gGLLastMatrix = nullptr;
    }
    LLPointer<LLDrawInfo> mDrawInfo;
    LLMatrix4 mModelMatrix; // Referenced by mDrawInfo
};

using PreviewSpherePart = std::unique_ptr<GLTFPreviewModel>;
using PreviewSphere = std::vector<PreviewSpherePart>;

struct PreviewSphereRange
{
    U16 first;
    U16 last;
    U32 count;
    U32 offset;
};

constexpr U32 kPreviewSphereMask =
    LLVertexBuffer::MAP_VERTEX | LLVertexBuffer::MAP_NORMAL | LLVertexBuffer::MAP_TEXCOORD0 |
    LLVertexBuffer::MAP_COLOR | LLVertexBuffer::MAP_TANGENT;

struct PreviewSphereGeometry
{
    LLPointer<LLVertexBuffer> buffer;
    std::vector<PreviewSphereRange> ranges;
    U32 vertices = 0;
    U32 indices = 0;

    bool hasCpuGeometry() const
    {
        return buffer.notNull() && !ranges.empty() && buffer->getTypeMask() == kPreviewSphereMask &&
            buffer->getNumVerts() == vertices && buffer->getNumIndices() == indices &&
            buffer->getIndicesStride() == sizeof(U16) && buffer->getMappedData() && buffer->getMappedIndices();
    }
};

PreviewSphereGeometry create_preview_sphere_geometry(const LLColor4U& vertex_color)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_UI;

    LLPrimitive prim;
    prim.init_primitive(LL_PCODE_VOLUME);
    LLVolumeParams params;
    params.setType(LL_PCODE_PROFILE_CIRCLE_HALF, LL_PCODE_PATH_CIRCLE);
    params.setBeginAndEndS(0.f, 1.f);
    params.setBeginAndEndT(0.f, 1.f);
    params.setRatio(1, 1);
    params.setShear(0, 0);
    constexpr auto MAX_LOD = LLVolumeLODGroup::NUM_LODS - 1;
    prim.setVolume(params, MAX_LOD);

    LLVolume* volume = prim.getVolume();
    llassert(volume);
    if (!volume)
    {
        return {};
    }
    for (LLVolumeFace& face : volume->getVolumeFaces())
    {
        face.createTangents();
    }

    PreviewSphereGeometry geometry;
    geometry.ranges.reserve(volume->getNumFaces());
    LLPointer<LLVertexBuffer> buf = new LLVertexBuffer(kPreviewSphereMask);
    U32 nv = 0;
    U32 ni = 0;
    for (LLVolumeFace& face : volume->getVolumeFaces())
    {
        nv += face.mNumVertices;
        ni += face.mNumIndices;
    }
    if (nv == 0 || ni == 0 || nv > static_cast<U32>((std::numeric_limits<U16>::max)()) + 1u ||
        ni > static_cast<U32>((std::numeric_limits<S32>::max)()) || !buf->allocateBuffer(nv, ni) ||
        buf->getIndicesStride() != sizeof(U16))
    {
        return {};
    }

    // UV hacks
    // Higher factor helps to see more details on the preview sphere
    const LLVector2 uv_factor(2.0f, 2.0f);
    // Offset places center of material in center of view
    const LLVector2 uv_offset(-0.5f, -0.5f);

    LLStrider<U16> indices;
    LLStrider<LLVector4a> positions;
    LLStrider<LLVector4a> normals;
    LLStrider<LLVector2> texcoords;
    LLStrider<LLColor4U> colors;
    LLStrider<LLVector4a> tangents;
    if (!buf->getIndexStrider(indices) || !buf->getVertexStrider(positions) || !buf->getNormalStrider(normals) ||
        !buf->getTexCoord0Strider(texcoords) || !buf->getColorStrider(colors) || !buf->getTangentStrider(tangents))
    {
        return {};
    }
    U32 index_offset = 0;
    U32 vertex_offset = 0;
    for (const LLVolumeFace& face : volume->getVolumeFaces())
    {
        for (S32 i = 0; i < face.mNumIndices; ++i)
        {
            *indices++ = face.mIndices[i] + vertex_offset;
        }
        for (S32 v = 0; v < face.mNumVertices; ++v)
        {
            *positions++ = face.mPositions[v];
            *normals++ = face.mNormals[v];
            LLVector2 uv(face.mTexCoords[v]);
            uv.scaleVec(uv_factor);
            uv += uv_offset;
            *texcoords++ = uv;
            *colors++ = vertex_color;
            *tangents++ = face.mTangents[v];
        }

        geometry.ranges.push_back({U16(vertex_offset), U16(vertex_offset + face.mNumVertices - 1),
                                   static_cast<U32>(face.mNumIndices), index_offset});
        index_offset += face.mNumIndices;
        vertex_offset += face.mNumVertices;
    }

    buf->unmapBuffer();
    geometry.buffer = buf;
    geometry.vertices = nv;
    geometry.indices = ni;
    return geometry;
}

PreviewSphere create_preview_sphere(LLPointer<LLFetchedGLTFMaterial>& material, const LLMatrix4& model_matrix)
{
    const bool nativeWhite = firedodoIsNativeD3D12ZeroGlModeActive() || firedodoIsNativeD3D12UiPassScopeActive();
    const auto geometry = create_preview_sphere_geometry(nativeWhite ? LLColor4U::white : LLColor4U(material->mBaseColor));
    PreviewSphere preview_sphere;
    preview_sphere.reserve(geometry.ranges.size());
    for (const auto& range : geometry.ranges)
    {
        LLPointer<LLDrawInfo> info = new LLDrawInfo(
            range.first, range.last, range.count, range.offset, nullptr, geometry.buffer.get());
        info->mGLTFMaterial = material;
        preview_sphere.emplace_back(std::make_unique<GLTFPreviewModel>(info, model_matrix));
    }
    return preview_sphere;
}

void set_preview_sphere_material(PreviewSphere& preview_sphere, LLPointer<LLFetchedGLTFMaterial>& material,
                                 firedodo_z2_material_geometry::Probe* probe)
{
    llassert(!preview_sphere.empty());
    if (preview_sphere.empty()) { return; }

    const bool useNativePbrPreview =
        firedodoIsNativeD3D12ZeroGlModeActive() || firedodoIsNativeD3D12UiPassScopeActive();
    const LLColor4U vertex_color =
        useNativePbrPreview ? LLColor4U::white : LLColor4U(material->mBaseColor);

    // See comments about unmapBuffer in llvertexbuffer.h
    for (PreviewSpherePart& part : preview_sphere)
    {
        LLDrawInfo* info = part->mDrawInfo.get();
        info->mGLTFMaterial = material;
        LLVertexBuffer* buf = info->mVertexBuffer.get();
        LLStrider<LLColor4U> colors;
        const S32 count = info->mEnd - info->mStart + 1;
        if (buf->getColorStrider(colors, info->mStart, count))
        {
            for (S32 i = 0; i < count; ++i)
            {
                *colors++ = vertex_color;
            }
            if (probe) probe->legacyColorWrites += static_cast<U32>(count);
        }
        buf->unmapBuffer();
    }
}

struct PreviewSphereMaterialCache
{
    PreviewSphere legacy;
    LLPointer<LLFetchedGLTFMaterial> lastOwnedMaterial;
};

PreviewSphereMaterialCache& get_preview_sphere_material_cache()
{
    static PreviewSphereMaterialCache cache;
    return cache;
}

PreviewSphere& get_preview_sphere(LLPointer<LLFetchedGLTFMaterial>& material, const LLMatrix4& model_matrix,
                                  firedodo_z2_material_geometry::Probe* probe = nullptr)
{
    auto& cache = get_preview_sphere_material_cache();
    if (cache.legacy.empty())
    {
        cache.legacy = create_preview_sphere(material, model_matrix);
    }
    else
    {
        set_preview_sphere_material(cache.legacy, material, probe);
    }
    if (!cache.legacy.empty()) cache.lastOwnedMaterial = nullptr;
    return cache.legacy;
}

const PreviewSphereGeometry* get_owned_preview_sphere(LLPointer<LLFetchedGLTFMaterial>& material)
{
    static PreviewSphereGeometry sphere;
    if (!sphere.hasCpuGeometry())
    {
        // An unsuccessful allocation must not disable the owned preview for later swatches.
        sphere = create_preview_sphere_geometry(LLColor4U::white);
        if (!sphere.hasCpuGeometry())
        {
            return nullptr;
        }
    }

    // Keep the most recently submitted material alive as the legacy LLDrawInfo entries did.
    // The RTT recorder snapshots texture identifiers while the commands are queued.
    auto& cache = get_preview_sphere_material_cache();
    if (cache.lastOwnedMaterial.isNull())
    {
        for (auto& part : cache.legacy)
        {
            part->mDrawInfo->mGLTFMaterial = nullptr;
        }
    }
    cache.lastOwnedMaterial = material;
    return &sphere;
}

// Final, direct modifications to shader constants, just before render
void fixup_shader_constants(LLGLSLShader& shader)
{
    // Sunlight intensity of 0 no matter what
    shader.uniform1i(LLShaderMgr::SUN_UP_FACTOR, 1);
    shader.uniform3fv(LLShaderMgr::SUNLIGHT_COLOR, 1, LLColor3::white.mV);
    shader.uniform1f(LLShaderMgr::DENSITY_MULTIPLIER, 0.0f);

    // Ignore sun shadow (if enabled)
    for (U32 i = 0; i < 6; i++)
    {
        const S32 channel = shader.getTextureChannel(LLShaderMgr::DEFERRED_SHADOW0+i);
        if (channel != -1)
        {
            gGL.getTexUnit(channel)->bind(LLViewerFetchedTexture::sWhiteImagep, true);
        }
    }
}

// Set a variable to a value temporarily, and restor the variable's old value
// when this object leaves scope.
template<typename T>
struct SetTemporarily
{
    T* mRef;
    T mOldVal;
    SetTemporarily(T* var, T temp_val)
    {
        mRef = var;
        mOldVal = *mRef;
        *mRef = temp_val;
    }
    ~SetTemporarily()
    {
        *mRef = mOldVal;
    }
};

}; // namespace

bool LLGLTFPreviewTexture::render()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_UI;

    if (!mShouldRender || mGLTFMaterial.isNull()) { return false; }

    if (firedodoIsNativeD3D12ZeroGlModeActive() || firedodoIsNativeD3D12UiPassScopeActive())
    {
        const float kClear[4] = {0.f, 0.f, 0.f, 0.f};
        firedodoRecordNativeD3D12BoundTargetOrMainClear(true, kClear, true, 1.0f);

        LLGLDisable stencil(GL_STENCIL_TEST);
        LLGLDisable scissor(GL_SCISSOR_TEST);

        LLViewerCamera camera;
        constexpr F32 fill_ratio = 0.8f;
        constexpr F32 object_radius = 0.5f;
        const F32 object_distance = (object_radius / fill_ratio) * tan(camera.getDefaultFOV());
        const LLVector3 object_position(0.0, -object_distance, 0.0);
        LLMatrix4 object_transform;
        object_transform.translate(object_position);

        const LLVector3 origin(0.0, 0.0, 0.0);
        camera.lookAt(origin, object_position);
        camera.setAspect(mFullHeight > 0 ? (static_cast<F32>(mFullWidth) / static_cast<F32>(mFullHeight)) : 1.0f);
        const LLRect texture_rect(0, mFullHeight, mFullWidth, 0);
        camera.setPerspective(NOT_FOR_SELECTION, texture_rect.mLeft, texture_rect.mBottom, texture_rect.getWidth(), texture_rect.getHeight(), false, camera.getNear(), MAX_FAR_CLIP * 2.f);

        auto* const registeredProbe = firedodo_z2_material_geometry::sProbe;
        auto* const probe = registeredProbe && registeredProbe->target == this ? registeredProbe : nullptr;
        static const bool forceLegacy = [] {
            const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_Z2_MATERIAL_GEOMETRY");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        const bool wantsOwned = !forceLegacy && firedodoIsNativeD3D12ZeroGlModeActive();
        const auto* ownedSphere = wantsOwned ? get_owned_preview_sphere(mGLTFMaterial) : nullptr;
        const auto* legacySphere = ownedSphere ? nullptr : &get_preview_sphere(mGLTFMaterial, object_transform, probe);
        if (probe) probe->fallback = wantsOwned && !ownedSphere;
        if (legacySphere && legacySphere->empty())
        {
            return false;
        }

        const bool isMask = mGLTFMaterial->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK;
        const bool isBlend = mGLTFMaterial->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND;
        LLGLSLShader& uiShader = isMask ? gAlphaMaskProgram : gUIProgram;
        uiShader.bind();
        if (isMask)
        {
            uiShader.setMinimumAlpha(mGLTFMaterial->mAlphaCutoff);
        }

        LLViewerTexture* baseTex = mGLTFMaterial->mBaseColorTexture.get();
        LLViewerTexture* normalTex = mGLTFMaterial->mNormalTexture.get();
        LLViewerTexture* mrTex = mGLTFMaterial->mMetallicRoughnessTexture.get();
        LLViewerTexture* emissiveTex = mGLTFMaterial->mEmissiveTexture.get();
        // Warm GLTexture/UI cache backing on auxiliary PBR maps before setting descriptor
        if (normalTex) { gGL.getTexUnit(0)->bind(normalTex, true); }
        if (mrTex) { gGL.getTexUnit(0)->bind(mrTex, true); }
        if (emissiveTex) { gGL.getTexUnit(0)->bind(emissiveTex, true); }
        if (baseTex)
        {
            gGL.getTexUnit(0)->bind(baseTex, true);
        }
        else
        {
            gGL.getTexUnit(0)->bind(LLViewerFetchedTexture::sWhiteImagep, true);
        }

        FiredodoNativeRtt3DPreviewParams rttParams{};
        rttParams.clearDepthOnBegin = false; // Already cleared above with color+depth
        rttParams.doubleSided = mGLTFMaterial->mDoubleSided;

        FiredodoNativeRttGltfPreviewMaterialDesc pbrDesc{};
        pbrDesc.baseColorFactor[0] = mGLTFMaterial->mBaseColor.mV[0];
        pbrDesc.baseColorFactor[1] = mGLTFMaterial->mBaseColor.mV[1];
        pbrDesc.baseColorFactor[2] = mGLTFMaterial->mBaseColor.mV[2];
        pbrDesc.baseColorFactor[3] = mGLTFMaterial->mBaseColor.mV[3];
        pbrDesc.emissiveFactor[0] = mGLTFMaterial->mEmissiveColor.mV[0];
        pbrDesc.emissiveFactor[1] = mGLTFMaterial->mEmissiveColor.mV[1];
        pbrDesc.emissiveFactor[2] = mGLTFMaterial->mEmissiveColor.mV[2];
        pbrDesc.metallicFactor = mGLTFMaterial->mMetallicFactor;
        pbrDesc.roughnessFactor = mGLTFMaterial->mRoughnessFactor;
        pbrDesc.alphaCutoff = mGLTFMaterial->mAlphaCutoff;
        pbrDesc.normalScale = 1.0f;
        pbrDesc.occlusionStrength = 1.0f;
        pbrDesc.alphaMode = static_cast<uint32_t>(mGLTFMaterial->mAlphaMode);
        pbrDesc.doubleSided = mGLTFMaterial->mDoubleSided;
        pbrDesc.baseColorTex = baseTex;
        pbrDesc.normalTex = normalTex;
        pbrDesc.metallicRoughnessTex = mrTex;
        pbrDesc.emissiveTex = emissiveTex;

        {
            gGL.flush();
            FiredodoNativeRtt3DPreviewScope rtt3dScope(true, &rttParams);
            FiredodoNativeRttGltfPreviewMaterialScope pbrScope(true, pbrDesc);
            LLGLDepthTest depth_test(GL_TRUE, GL_TRUE, GL_LEQUAL);
            LLGLEnable blend(isBlend ? GL_BLEND : 0);
            LLGLEnable cull_face(!mGLTFMaterial->mDoubleSided ? GL_CULL_FACE : 0);
            LLGLDisable no_cull_face(mGLTFMaterial->mDoubleSided ? GL_CULL_FACE : 0);
            gGL.color4f(1.f, 1.f, 1.f, 1.f);
            gGL.matrixMode(LLRender::MM_MODELVIEW);
            gGL.pushMatrix();
            gGL.multMatrix(reinterpret_cast<const GLfloat*>(object_transform.mMatrix));
            const auto submit = [&](LLVertexBuffer& buffer, const PreviewSphereRange& range, bool owned) {
                buffer.setBuffer();
                buffer.drawRange(LLRender::TRIANGLES, range.first, range.last, range.count, range.offset);
                if (probe)
                {
                    ++(owned ? probe->ownedDraws : probe->legacyDraws);
                    probe->indices += range.count;
                    for (U32 value : {static_cast<U32>(range.first), static_cast<U32>(range.last), range.count, range.offset})
                    {
                        probe->rangeDigest = (probe->rangeDigest ^ value) * 1099511628211ULL;
                    }
                    firedodoQueryVertexBufferSerialAndEpoch(&buffer, probe->vboSerial, probe->vboEpoch);
                }
            };
            if (ownedSphere)
            {
                for (const auto& range : ownedSphere->ranges)
                {
                    if (range.count > 0)
                    {
                        submit(*ownedSphere->buffer.get(), range, true);
                    }
                }
            }
            else
            {
                for (const auto& part : *legacySphere)
                {
                    const LLDrawInfo* info = part->mDrawInfo.get();
                    if (info && info->mVertexBuffer.notNull() && info->mCount > 0)
                    {
                        submit(*info->mVertexBuffer.get(), {info->mStart, info->mEnd, info->mCount, info->mOffset}, false);
                    }
                }
            }
            gGL.popMatrix();
            gGL.flush();
        }

        uiShader.unbind();
        gGLLastMatrix = nullptr;
        return true;
    }
#if !LL_WINDOWS
    else
    {
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }
#endif

    LLGLDepthTest(GL_FALSE);
    LLGLDisable stencil(GL_STENCIL_TEST);
    LLGLDisable scissor(GL_SCISSOR_TEST);
    SetTemporarily<bool> no_dof(&LLPipeline::RenderDepthOfField, false);
    SetTemporarily<bool> no_glow(&LLPipeline::sRenderGlow, false);
    SetTemporarily<bool> no_ssr(&LLPipeline::RenderScreenSpaceReflections, false);
    SetTemporarily<U32> no_aa(&LLPipeline::RenderFSAAType, U32(0));
    SetTemporarily<LLPipeline::RenderTargetPack*> use_auxiliary_render_target(&gPipeline.mRT, &gPipeline.mAuxillaryRT);

    LLVector3 light_dir3(1.0f, 1.0f, 1.0f);
    light_dir3.normalize();
    const LLVector4 light_dir = LLVector4(light_dir3, 0);
    const S32 old_local_light_count = gSavedSettings.get<S32>("RenderLocalLightCount");
    gSavedSettings.set<S32>("RenderLocalLightCount", 0);

    gPipeline.mReflectionMapManager.forceDefaultProbeAndUpdateUniforms();

    LLViewerCamera camera;

    // Calculate the object distance at which the object of a given radius will
    // span the partial width of the screen given by fill_ratio.
    // Assume the primitive has a scale of 1 (this is the default).
    constexpr F32 fill_ratio = 0.8f;
    constexpr F32 object_radius = 0.5f;
    const F32 object_distance = (object_radius / fill_ratio) * tan(camera.getDefaultFOV());
    // Negative coordinate shows the textures on the sphere right-side up, when
    // combined with the UV hacks in create_preview_sphere
    const LLVector3 object_position(0.0, -object_distance, 0.0);
    LLMatrix4 object_transform;
    object_transform.translate(object_position);

    // Set up camera and viewport
    const LLVector3 origin(0.0, 0.0, 0.0);
    camera.lookAt(origin, object_position);
    camera.setAspect((F32)(mFullWidth / mFullHeight));
    const LLRect texture_rect(0, mFullHeight, mFullWidth, 0);
    camera.setPerspective(NOT_FOR_SELECTION, texture_rect.mLeft, texture_rect.mBottom, texture_rect.getWidth(), texture_rect.getHeight(), false, camera.getNear(), MAX_FAR_CLIP*2.f);

    // Generate sphere object on-the-fly. Discard afterwards. (Vertex buffer is
    // discarded, but the sphere should be cached in LLVolumeMgr.)
    PreviewSphere& preview_sphere = get_preview_sphere(mGLTFMaterial, object_transform);

    gPipeline.setupHWLights();
    glm::mat4 mat = get_current_modelview();
    glm::vec4 transformed_light_dir(light_dir);
    transformed_light_dir = mat * transformed_light_dir;
    SetTemporarily<LLVector4> force_sun_direction_high_graphics(&gPipeline.mTransformedSunDir, LLVector4(transformed_light_dir));
    // Override lights to ensure the sun is always shining from a certain direction (low graphics)
    // See also force_sun_direction_high_graphics and fixup_shader_constants
    {
        LLLightState* light = gGL.getLight(0);
        light->setPosition(light_dir);
        constexpr bool sun_up = true;
        light->setSunPrimary(sun_up);
    }

    LLRenderTarget& screen = gPipeline.mAuxillaryRT.screen;

    // *HACK: Force reset of the model matrix
    gGLLastMatrix = nullptr;

#if 0
    if (mGLTFMaterial->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_OPAQUE || mGLTFMaterial->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK)
    {
        // *TODO: Opaque/alpha mask rendering
    }
    else
#endif
    {
        // Alpha blend rendering

        screen.bindTarget();
        if (firedodoIsNativeD3D12ZeroGlModeActive() || firedodoIsNativeD3D12UiPassScopeActive())
        {
            const float kClear[4] = {0.f, 0.f, 0.f, 0.f};
            firedodoRecordNativeD3D12BoundTargetOrMainClear(true, kClear, true, 1.0f);
        }
#if !LL_WINDOWS
        else
        {
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        }
#endif

        LLGLSLShader& shader = gDeferredPBRAlphaProgram;

        gPipeline.bindDeferredShader(shader);
        fixup_shader_constants(shader);

        for (PreviewSpherePart& part : preview_sphere)
        {
            LLRenderPass::pushGLTFBatch(*part->mDrawInfo);
        }

        gPipeline.unbindDeferredShader(shader);

        screen.flush();
    }

    // *HACK: Hide mExposureMap from generateExposure
    gPipeline.mExposureMap.swapFBORefs(gPipeline.mLastExposure);

    gPipeline.copyScreenSpaceReflections(&screen, &gPipeline.mSceneMap);
    gPipeline.generateLuminance(&screen, &gPipeline.mLuminanceMap);
    gPipeline.generateExposure(&gPipeline.mLuminanceMap, &gPipeline.mExposureMap, /*use_history = */ false);
    gPipeline.gammaCorrect(&screen, &gPipeline.mPostPingMap);
    LLVertexBuffer::unbind();
    gPipeline.generateGlow(&gPipeline.mPostPingMap);
    gPipeline.combineGlow(&gPipeline.mPostPingMap, &screen);
    gPipeline.renderDoF(&screen, &gPipeline.mPostPingMap);
    gPipeline.applyFXAA(&gPipeline.mPostPingMap, &screen);

    // *HACK: Restore mExposureMap (it will be consumed by generateExposure next frame)
    gPipeline.mExposureMap.swapFBORefs(gPipeline.mLastExposure);

    // Final render

    gDeferredPostNoDoFProgram.bind();

    // From LLPipeline::renderFinalize: "Whatever is last in the above post processing chain should _always_ be rendered directly here.  If not, expect problems."
    gDeferredPostNoDoFProgram.bindTexture(LLShaderMgr::DEFERRED_DIFFUSE, &screen);
    gDeferredPostNoDoFProgram.bindTexture(LLShaderMgr::DEFERRED_DEPTH, mBoundTarget, true);

    {
        LLGLDepthTest depth_test(GL_TRUE, GL_TRUE, GL_ALWAYS);
        gPipeline.mScreenTriangleVB->setBuffer();
        gPipeline.mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
    }

    gDeferredPostNoDoFProgram.unbind();

    // Clean up
    gPipeline.setupHWLights();
    gPipeline.mReflectionMapManager.forceDefaultProbeAndUpdateUniforms(false);
    gSavedSettings.set<S32>("RenderLocalLightCount", old_local_light_count);

    return true;
}

void LLGLTFPreviewTexture::postRender(bool success)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_UI;

    if (!mShouldRender) { return; }
    mShouldRender = false;

    LLViewerDynamicTexture::postRender(success);
}

LLPointer<LLViewerTexture> LLGLTFMaterialPreviewMgr::getPreview(LLPointer<LLFetchedGLTFMaterial> &material)
{
    if (!material)
    {
        return nullptr;
    }

    static LLCachedControl<bool> sUIPreviewMaterial(gSavedSettings, "UIPreviewMaterial", false);
    if (!sUIPreviewMaterial)
    {
        fetch_texture_for_ui(material->mBaseColorTexture, material->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR]);
        return material->mBaseColorTexture;
    }

    if (!is_material_loaded_enough_for_ui(*material))
    {
        return nullptr;
    }

    return LLGLTFPreviewTexture::create(material);
}
