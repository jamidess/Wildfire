/**
 * @file llglslshader.cpp
 * @brief GLSL helper functions and state.
 *
 * $LicenseInfo:firstyear=2005&license=viewerlgpl$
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

#include "linden_common.h"

#include "llglslshader.h"
#include "firedodo_shader_registration_probe.h"

#include "llshadermgr.h"
#include "llfile.h"
#include "llrender.h"
#include "llvertexbuffer.h"
#include "llrendertarget.h"

#include "hbxxh.h"
#include "llsdserialize.h"
#include <atomic>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

#if LL_DARWIN
#include "OpenGL/OpenGL.h"
#endif

 // Print-print list of shader included source files that are linked together via glAttachShader()
 // i.e. On macOS / OSX the AMD GLSL linker will display an error if a varying is left in an undefined state.
#define DEBUG_SHADER_INCLUDES 0

// Lots of STL stuff in here, using namespace std to keep things more readable
using std::vector;
using std::pair;
using std::make_pair;
using std::string;

GLuint LLGLSLShader::sCurBoundShader = 0;
LLGLSLShader* LLGLSLShader::sCurBoundShaderPtr = NULL;
S32 LLGLSLShader::sIndexedTextureChannels = 0;
U32 LLGLSLShader::sMaxGLTFMaterials = 0;
U32 LLGLSLShader::sMaxGLTFNodes = 0;
bool LLGLSLShader::sProfileEnabled = false;
bool LLGLSLShader::sCanProfile = true;
std::set<LLGLSLShader*> LLGLSLShader::sInstances;
LLGLSLShader::defines_map_t LLGLSLShader::sGlobalDefines;
U64 LLGLSLShader::sTotalTimeElapsed = 0;
U32 LLGLSLShader::sTotalTrianglesDrawn = 0;
U64 LLGLSLShader::sTotalSamplesDrawn = 0;
U32 LLGLSLShader::sTotalBinds = 0;
boost::json::value LLGLSLShader::sDefaultStats;

//UI shader -- declared here so llui_libtest will link properly
LLGLSLShader    gUIProgram;
LLGLSLShader    gSolidColorProgram;

// NOTE: Keep gShaderConsts* and LLGLSLShader::ShaderConsts_e in sync!
const std::string gShaderConstsKey[LLGLSLShader::NUM_SHADER_CONSTS] =
{
      "LL_SHADER_CONST_CLOUD_MOON_DEPTH"
    , "LL_SHADER_CONST_STAR_DEPTH"
};

// NOTE: Keep gShaderConsts* and LLGLSLShader::ShaderConsts_e in sync!
const std::string gShaderConstsVal[LLGLSLShader::NUM_SHADER_CONSTS] =
{
      "0.99998" // SHADER_CONST_CLOUD_MOON_DEPTH // SL-14113
    , "0.99999" // SHADER_CONST_STAR_DEPTH       // SL-14113
};


bool shouldChange(const LLVector4& v1, const LLVector4& v2)
{
    return v1 != v2;
}

//===============================
// LLGLSL Shader implementation
//===============================

//static
void LLGLSLShader::initProfile()
{
    sProfileEnabled = true;
    sTotalTimeElapsed = 0;
    sTotalTrianglesDrawn = 0;
    sTotalSamplesDrawn = 0;
    sTotalBinds = 0;

    for (auto ptr : sInstances)
    {
        ptr->clearStats();
    }
}


struct LLGLSLShaderCompareTimeElapsed
{
    bool operator()(const LLGLSLShader* const& lhs, const LLGLSLShader* const& rhs)
    {
        return lhs->mTimeElapsed < rhs->mTimeElapsed;
    }
};

//static
void LLGLSLShader::finishProfile(boost::json::value& statsv)
{
    sProfileEnabled = false;

    if (! statsv.is_null())
    {
        std::vector<LLGLSLShader*> sorted(sInstances.begin(), sInstances.end());
        std::sort(sorted.begin(), sorted.end(), LLGLSLShaderCompareTimeElapsed());

        auto& stats = statsv.as_object();
        auto shadersit = stats.emplace("shaders", boost::json::array_kind).first;
        auto& shaders = shadersit->value().as_array();
        bool unbound = false;
        for (auto ptr : sorted)
        {
            if (ptr->mBinds == 0)
            {
                unbound = true;
            }
            else
            {
                auto& shaderit = shaders.emplace_back(boost::json::object_kind);
                ptr->dumpStats(shaderit.as_object());
            }
        }

        constexpr float mega = 1'000'000.f;
        float totalTimeMs = sTotalTimeElapsed / mega;
        LL_INFOS() << "-----------------------------------" << LL_ENDL;
        LL_INFOS() << "Total rendering time: " << llformat("%.4f ms", totalTimeMs) << LL_ENDL;
        LL_INFOS() << "Total samples drawn: " << llformat("%.4f million", sTotalSamplesDrawn / mega) << LL_ENDL;
        LL_INFOS() << "Total triangles drawn: " << llformat("%.3f million", sTotalTrianglesDrawn / mega) << LL_ENDL;
        LL_INFOS() << "-----------------------------------" << LL_ENDL;
        auto totalsit = stats.emplace("totals", boost::json::object_kind).first;
        auto& totals = totalsit->value().as_object();
        totals.emplace("time", totalTimeMs / 1000.0);
        totals.emplace("binds", sTotalBinds);
        totals.emplace("samples", sTotalSamplesDrawn);
        totals.emplace("triangles", sTotalTrianglesDrawn);

        auto unusedit = stats.emplace("unused", boost::json::array_kind).first;
        auto& unused = unusedit->value().as_array();
        if (unbound)
        {
            LL_INFOS() << "The following shaders were unused: " << LL_ENDL;
            for (auto ptr : sorted)
            {
                if (ptr->mBinds == 0)
                {
                    LL_INFOS() << ptr->mName << LL_ENDL;
                    unused.emplace_back(ptr->mName);
                }
            }
        }
    }
}

void LLGLSLShader::clearStats()
{
    mTrianglesDrawn = 0;
    mTimeElapsed = 0;
    mSamplesDrawn = 0;
    mBinds = 0;
}

void LLGLSLShader::dumpStats(boost::json::object& stats)
{
    stats.emplace("name", mName);
    auto filesit = stats.emplace("files", boost::json::array_kind).first;
    auto& files = filesit->value().as_array();
    LL_INFOS() << "=============================================" << LL_ENDL;
    LL_INFOS() << mName << LL_ENDL;
    for (U32 i = 0; i < mShaderFiles.size(); ++i)
    {
        LL_INFOS() << mShaderFiles[i].first << LL_ENDL;
        files.emplace_back(mShaderFiles[i].first);
    }
    LL_INFOS() << "=============================================" << LL_ENDL;

    constexpr float  mega = 1'000'000.f;
    constexpr double giga = 1'000'000'000.0;
    F32 ms = mTimeElapsed / mega;
    F32 seconds = ms / 1000.f;

    F32 pct_tris = (F32)mTrianglesDrawn / (F32)sTotalTrianglesDrawn * 100.f;
    F32 tris_sec = (F32)(mTrianglesDrawn / mega);
    tris_sec /= seconds;

    F32 pct_samples = (F32)((F64)mSamplesDrawn / (F64)sTotalSamplesDrawn) * 100.f;
    F32 samples_sec = (F32)(mSamplesDrawn / giga);
    samples_sec /= seconds;

    F32 pct_binds = (F32)mBinds / (F32)sTotalBinds * 100.f;

    LL_INFOS() << "Triangles Drawn: " << mTrianglesDrawn << " " << llformat("(%.2f pct of total, %.3f million/sec)", pct_tris, tris_sec) << LL_ENDL;
    LL_INFOS() << "Binds: " << mBinds << " " << llformat("(%.2f pct of total)", pct_binds) << LL_ENDL;
    LL_INFOS() << "SamplesDrawn: " << mSamplesDrawn << " " << llformat("(%.2f pct of total, %.3f billion/sec)", pct_samples, samples_sec) << LL_ENDL;
    LL_INFOS() << "Time Elapsed: " << mTimeElapsed << " " << llformat("(%.2f pct of total, %.5f ms)\n", (F32)((F64)mTimeElapsed / (F64)sTotalTimeElapsed) * 100.f, ms) << LL_ENDL;
    stats.emplace("time", seconds);
    stats.emplace("binds", mBinds);
    stats.emplace("samples", mSamplesDrawn);
    stats.emplace("triangles", mTrianglesDrawn);
}

//static
void LLGLSLShader::startProfile()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;
    if (sProfileEnabled && sCurBoundShaderPtr)
    {
        sCurBoundShaderPtr->placeProfileQuery();
    }

}

//static
void LLGLSLShader::stopProfile()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    if (sProfileEnabled && sCurBoundShaderPtr)
    {
        sCurBoundShaderPtr->unbind();
    }
}

namespace
{
constexpr GLuint kFiredodoSyntheticProgramBase = 0x40000000u;
std::atomic<GLuint> sFiredodoNextSyntheticProgram{kFiredodoSyntheticProgramBase};

std::string extractZeroGlShaderStem(const std::string& path)
{
    const size_t slash = path.find_last_of("/\\");
    std::string base = (slash == std::string::npos) ? path : path.substr(slash + 1);
    if (base.size() > 5 && base.compare(base.size() - 5, 5, ".glsl") == 0)
    {
        base.erase(base.size() - 5);
    }
    return base;
}

U32 synthesizeZeroGlAttributeMask(
    const std::vector<std::pair<std::string, GLenum>>& shaderFiles,
    const LLShaderFeatures& features)
{
    std::string stem;
    for (const auto& kv : shaderFiles)
    {
        if (kv.second == GL_VERTEX_SHADER)
        {
            stem = extractZeroGlShaderStem(kv.first);
            break;
        }
    }

    const bool isOcclusionV =
        (stem.rfind("occlusion", 0) == 0 && !stem.empty() && stem.back() == 'V');
    const bool isGlowCombineV =
        (stem.rfind("glowcombine", 0) == 0 && !stem.empty() && stem.back() == 'V');

    if (stem == "copyV" ||
        stem == "clipV" ||
        stem == "debugV" ||
        isOcclusionV ||
        isGlowCombineV ||
        stem == "reflectionprobeV" ||
        stem == "benchmarkV" ||
        stem == "irradianceGenV" ||
        stem == "radianceGenV" ||
        stem == "splattexturerectV" ||
        stem == "postDeferredNoTCV")
    {
        return LLVertexBuffer::MAP_VERTEX;
    }
    if (stem == "solidcolorV" ||
        stem == "highlightV" ||
        stem == "onetexturefilterV")
    {
        // Must NOT set MAP_COLOR so LLRender::color4* routes tint to uniform DIFFUSE_COLOR.
        return LLVertexBuffer::MAP_VERTEX | LLVertexBuffer::MAP_TEXCOORD0;
    }
    if (stem == "highlightNormV" ||
        stem == "highlightSpecV")
    {
        return LLVertexBuffer::MAP_VERTEX |
               LLVertexBuffer::MAP_TEXCOORD0 |
               LLVertexBuffer::MAP_TEXCOORD1 |
               LLVertexBuffer::MAP_TEXCOORD2;
    }
    if (stem == "twotexturecompareV")
    {
        return LLVertexBuffer::MAP_VERTEX |
               LLVertexBuffer::MAP_TEXCOORD0 |
               LLVertexBuffer::MAP_TEXCOORD1;
    }
    if (stem == "pbrTerrainBakeV")
    {
        return LLVertexBuffer::MAP_VERTEX | LLVertexBuffer::MAP_TEXCOORD1;
    }
    if (stem == "pathfindingNoNormalV")
    {
        return LLVertexBuffer::MAP_VERTEX | LLVertexBuffer::MAP_COLOR;
    }
    if (stem == "pathfindingV")
    {
        return LLVertexBuffer::MAP_VERTEX |
               LLVertexBuffer::MAP_NORMAL |
               LLVertexBuffer::MAP_COLOR;
    }
    if (stem == "normaldebugV")
    {
        return LLVertexBuffer::MAP_VERTEX |
               LLVertexBuffer::MAP_NORMAL |
               LLVertexBuffer::MAP_TANGENT;
    }
    if (stem == "diffuseNoColorV")
    {
        return LLVertexBuffer::MAP_VERTEX |
               LLVertexBuffer::MAP_NORMAL |
               LLVertexBuffer::MAP_TEXCOORD0;
    }

    return LLVertexBuffer::MAP_VERTEX |
           LLVertexBuffer::MAP_TEXCOORD0 |
           LLVertexBuffer::MAP_COLOR |
           (features.mIndexedTextureChannels > 1 ? LLVertexBuffer::MAP_TEXTURE_INDEX : 0u);
}
} // namespace

void LLGLSLShader::placeProfileQuery(bool for_runtime)
{
    (void)for_runtime;
}

bool LLGLSLShader::readProfileQuery(bool for_runtime, bool force_read)
{
    (void)for_runtime;
    (void)force_read;
    mProfilePending = false;
    return true;
}

namespace
{

struct FiredodoNativeUiShaderState
{
    F32 diffuseColor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    F32 clipPlane[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    F32 minimumAlpha = 0.0f;
    bool hasMinimumAlpha = false;
};

struct FiredodoShaderStateTable
{
    std::mutex mutex;
    std::unordered_map<const LLGLSLShader*, FiredodoNativeUiShaderState> map;
};

FiredodoShaderStateTable& firedodoShaderStateTable() noexcept
{
    // Intentionally heap-allocated so global LLGLSLShader destructors at CRT exit
    // never race against thread_local or static-storage container teardown.
    static FiredodoShaderStateTable* const sTable = new FiredodoShaderStateTable();
    return *sTable;
}

void firedodoRecordShaderUniform1f(const LLGLSLShader* shader, U32 index, F32 val) noexcept
{
    if (!shader) return;
    if (index == LLShaderMgr::MINIMUM_ALPHA)
    {
        auto& tbl = firedodoShaderStateTable();
        std::lock_guard<std::mutex> lock(tbl.mutex);
        auto& st = tbl.map[shader];
        st.minimumAlpha = val;
        st.hasMinimumAlpha = true;
    }
}

void firedodoRecordShaderUniform4f(const LLGLSLShader* shader, U32 index, F32 x, F32 y, F32 z, F32 w) noexcept
{
    if (!shader) return;
    if (index == LLShaderMgr::DIFFUSE_COLOR)
    {
        auto& tbl = firedodoShaderStateTable();
        std::lock_guard<std::mutex> lock(tbl.mutex);
        auto& st = tbl.map[shader];
        st.diffuseColor[0] = x;
        st.diffuseColor[1] = y;
        st.diffuseColor[2] = z;
        st.diffuseColor[3] = w;
    }
}

void firedodoRecordShaderNamedUniform1f(const LLGLSLShader* shader, const std::string& name, F32 val) noexcept
{
    if (!shader) return;
    if (name == "minimum_alpha")
    {
        auto& tbl = firedodoShaderStateTable();
        std::lock_guard<std::mutex> lock(tbl.mutex);
        auto& st = tbl.map[shader];
        st.minimumAlpha = val;
        st.hasMinimumAlpha = true;
    }
}

void firedodoRecordShaderNamedUniform4f(const LLGLSLShader* shader, const std::string& name, F32 x, F32 y, F32 z, F32 w) noexcept
{
    if (!shader) return;
    if (name == "color")
    {
        auto& tbl = firedodoShaderStateTable();
        std::lock_guard<std::mutex> lock(tbl.mutex);
        auto& st = tbl.map[shader];
        st.diffuseColor[0] = x;
        st.diffuseColor[1] = y;
        st.diffuseColor[2] = z;
        st.diffuseColor[3] = w;
    }
    else if (name == "clip_plane")
    {
        auto& tbl = firedodoShaderStateTable();
        std::lock_guard<std::mutex> lock(tbl.mutex);
        auto& st = tbl.map[shader];
        st.clipPlane[0] = x;
        st.clipPlane[1] = y;
        st.clipPlane[2] = z;
        st.clipPlane[3] = w;
    }
}
} // namespace

// Shader kind values:
// 0 = Ui (vertexColor_or_diffuse * tex0)
// 1 = SolidColor (vec4(diffuseColor.rgb, tex0.a * diffuseColor.a))
// 2 = AlphaMask (vertexColor_or_diffuse * tex0, discard alpha < minimumAlpha)
// 3 = Highlight (max(diffuseColor * tex0, 0))
// 4 = Clip (eye-space clip_plane discard + max(diffuseColor, 0))
// 5 = Debug (max(diffuseColor, 0), untextured)
void firedodoQueryNativeUiBoundShaderSemantics(
    U32& outShaderKind,
    F32 (&outDiffuseColor)[4],
    F32 (&outClipPlane)[4],
    F32& outMinimumAlpha) noexcept
{
    outShaderKind = 0u;
    outDiffuseColor[0] = 1.0f;
    outDiffuseColor[1] = 1.0f;
    outDiffuseColor[2] = 1.0f;
    outDiffuseColor[3] = 1.0f;
    outClipPlane[0] = 0.0f;
    outClipPlane[1] = 0.0f;
    outClipPlane[2] = 0.0f;
    outClipPlane[3] = 0.0f;
    outMinimumAlpha = 0.0f;

    const LLGLSLShader* shader = LLGLSLShader::sCurBoundShaderPtr;
    if (!shader)
    {
        return;
    }

    bool hasMinAlpha = false;
    {
        auto& tbl = firedodoShaderStateTable();
        std::lock_guard<std::mutex> lock(tbl.mutex);
        const auto it = tbl.map.find(shader);
        if (it != tbl.map.end())
        {
            for (size_t i = 0; i < 4; ++i)
            {
                outDiffuseColor[i] = it->second.diffuseColor[i];
                outClipPlane[i] = it->second.clipPlane[i];
            }
            outMinimumAlpha = it->second.minimumAlpha;
            hasMinAlpha = it->second.hasMinimumAlpha;
        }
    }

    const std::string& name = shader->mName;
    if (shader == &gSolidColorProgram ||
        name.find("Solid Color") != std::string::npos)
    {
        outShaderKind = 1u;
    }
    else if (name.find("Debug") != std::string::npos)
    {
        outShaderKind = 5u;
    }
    else if (name.find("Clip") != std::string::npos)
    {
        outShaderKind = 4u;
    }
    else if (name.find("Highlight") != std::string::npos)
    {
        outShaderKind = 3u;
    }
    else if (shader->mFeatures.hasAlphaMask || name.find("Alpha Mask") != std::string::npos)
    {
        outShaderKind = 2u;
        if (!hasMinAlpha)
        {
            outMinimumAlpha = 0.004f;
        }
    }
    else
    {
        outShaderKind = 0u;
    }
}

LLGLSLShader::LLGLSLShader()
    : mProgramObject(0),
    mAttributeMask(0),
    mTotalUniformSize(0),
    mActiveTextureChannels(0),
    mShaderLevel(0),
    mShaderGroup(SG_DEFAULT),
    mFeatures(),
    mUniformsDirty(false),
    mTimerQuery(0),
    mSamplesQuery(0),
    mPrimitivesQuery(0)
{

}

LLGLSLShader::~LLGLSLShader()
{
    auto& tbl = firedodoShaderStateTable();
    std::lock_guard<std::mutex> lock(tbl.mutex);
    tbl.map.erase(this);
}

void LLGLSLShader::unload()
{
    mShaderFiles.clear();
    mDefines.clear();
    mFeatures = LLShaderFeatures();

    unloadInternal();
}

void LLGLSLShader::unloadInternal()
{
    invalidateUniform1iState();
    sInstances.erase(this);

    if (sCurBoundShaderPtr == this || (mProgramObject != 0 && sCurBoundShader == mProgramObject))
    {
        sCurBoundShader = 0;
        sCurBoundShaderPtr = NULL;
    }

    mAttribute.clear();
    mTexture.clear();
    mUniform.clear();
    mUniformMap.clear();
    mValue.clear();
    mProgramObject = 0;
    mTimerQuery = 0;
    mSamplesQuery = 0;
    mPrimitivesQuery = 0;
    mProfilePending = false;
}

namespace
{
    thread_local FiredodoShaderRegistrationProbe* sShaderRegistrationProbe = nullptr;
}

FiredodoShaderRegistrationProbe* firedodoShaderRegistrationProbeForTest() noexcept
{
    return sShaderRegistrationProbe;
}

FiredodoShaderRegistrationProbe* firedodoExchangeShaderRegistrationProbeForTest(
    FiredodoShaderRegistrationProbe* probe) noexcept
{
    auto* previous = sShaderRegistrationProbe;
    sShaderRegistrationProbe = probe;
    return previous;
}

bool LLGLSLShader::createShader()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    unloadInternal();

    sInstances.insert(this);

    //reloading, reset matrix hash values
    for (U32 i = 0; i < LLRender::NUM_MATRIX_MODES; ++i)
    {
        mMatHash[i] = 0xFFFFFFFF;
    }
    mLightHash = 0xFFFFFFFF;

    llassert_always(!mShaderFiles.empty());

    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    const S32 maxUboBytes = (gGLManager.mMaxUniformBlockSize > 0)
        ? gGLManager.mMaxUniformBlockSize
        : (firedodoIsNativeD3D12ZeroGlModeActive() ? 65536 : 0);
    if (maxUboBytes > 0 && sMaxGLTFMaterials == 0)
    {
        sMaxGLTFNodes = static_cast<U32>(maxUboBytes / (16 * 3));
        sMaxGLTFMaterials = static_cast<U32>(maxUboBytes / (16 * 12));
    }

    mShaderHash = hash();

    GLuint handle = sFiredodoNextSyntheticProgram.fetch_add(1u, std::memory_order_relaxed);
    if (handle < kFiredodoSyntheticProgramBase)
    {
        handle = kFiredodoSyntheticProgramBase;
    }
    mProgramObject = handle;
    mUsingBinaryProgram = false;

    bool success = true;
    for (auto fileIter = mShaderFiles.begin(); fileIter != mShaderFiles.end(); ++fileIter)
    {
        GLuint shaderhandle = LLShaderMgr::instance()->loadShaderFile(
            fileIter->first, mShaderLevel, fileIter->second, &mDefines, mFeatures.mIndexedTextureChannels);
        if (shaderhandle)
        {
            attachObject(shaderhandle);
            if (auto* probe = firedodoShaderRegistrationProbeForTest())
            {
                probe->attach(*this, shaderhandle, false);
            }
        }
        else
        {
            success = false;
        }
    }

    if (!LLShaderMgr::instance()->attachShaderFeatures(this))
    {
        unloadInternal();
        return false;
    }

    if (success)
    {
        success = mapAttributes();
    }
    if (success)
    {
        success = mapUniforms();
    }
    if (!success)
    {
        unloadInternal();
        return false;
    }

    if (mFeatures.mIndexedTextureChannels > 0)
    {
        llassert(mFeatures.mIndexedTextureChannels == LLGLSLShader::sIndexedTextureChannels);
        llassert(mActiveTextureChannels <= 16);
    }

    if (auto* probe = firedodoShaderRegistrationProbeForTest())
    {
        probe->registered(*this);
    }
    return true;
}

bool LLGLSLShader::attachVertexObject(std::string object_path)
{
    const auto& objects = LLShaderMgr::instance()->mVertexShaderObjects;
    if (const auto found = objects.find(object_path); found != objects.end())
    {
        if (auto* probe = firedodoShaderRegistrationProbeForTest())
        {
            probe->attach(*this, found->second, true);
        }
        return true;
    }
    LL_SHADER_LOADING_WARNS() << "Attempting to attach shader object: '" << object_path << "' that hasn't been compiled." << LL_ENDL;
    return false;
}

bool LLGLSLShader::attachFragmentObject(std::string object_path)
{
    if (mUsingBinaryProgram)
        return true;

    const auto& objects = LLShaderMgr::instance()->mFragmentShaderObjects;
    if (const auto found = objects.find(object_path); found != objects.end())
    {
        if (auto* probe = firedodoShaderRegistrationProbeForTest())
        {
            probe->attach(*this, found->second, true);
        }
        return true;
    }
    LL_SHADER_LOADING_WARNS() << "Attempting to attach shader object: '" << object_path << "' that hasn't been compiled." << LL_ENDL;
    return false;
}

void LLGLSLShader::attachObject(GLuint object)
{
    if (mUsingBinaryProgram)
        return;

    if (object == 0)
    {
        LL_SHADER_LOADING_WARNS() << "Attempting to attach non existing shader object. " << LL_ENDL;
    }
}

void LLGLSLShader::attachObjects(GLuint* objects, S32 count)
{
    if (mUsingBinaryProgram)
        return;

    for (S32 i = 0; i < count; i++)
    {
        attachObject(objects[i]);
    }
}

bool LLGLSLShader::mapAttributes()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    const auto& reservedAttribs = LLShaderMgr::instance()->mReservedAttribs;
    mAttribute.clear();
#if LL_RELEASE_WITH_DEBUG_INFO
    mAttribute.resize(reservedAttribs.size(), { -1, NULL });
#else
    mAttribute.resize(reservedAttribs.size(), -1);
#endif

    mAttributeMask = synthesizeZeroGlAttributeMask(mShaderFiles, mFeatures);
    for (U32 i = 0; i < reservedAttribs.size(); ++i)
    {
        if ((mAttributeMask & (1u << i)) != 0u)
        {
            const S32 index = static_cast<S32>(i);
#if LL_RELEASE_WITH_DEBUG_INFO
            mAttribute[i] = { index, reservedAttribs[i].c_str() };
#else
            mAttribute[i] = index;
#endif
        }
    }
    return true;
}

void LLGLSLShader::mapUniform(GLint index)
{
    (void)index;
}

void LLGLSLShader::clearPermutations()
{
    mDefines.clear();
}

void LLGLSLShader::addPermutation(std::string name, std::string value)
{
    mDefines[name] = value;
}

void LLGLSLShader::addConstant(const LLGLSLShader::eShaderConsts shader_const)
{
    addPermutation(gShaderConstsKey[shader_const], gShaderConstsVal[shader_const]);
}

void LLGLSLShader::removePermutation(std::string name)
{
    mDefines.erase(name);
}

GLint LLGLSLShader::mapUniformTextureChannel(GLint location, GLenum type, GLint size)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    if ((type >= GL_SAMPLER_1D && type <= GL_SAMPLER_2D_RECT_SHADOW) ||
        type == GL_SAMPLER_2D_MULTISAMPLE ||
        type == GL_SAMPLER_CUBE_MAP_ARRAY)
    {
        GLint ret = mActiveTextureChannels;
        if (size == 1)
        {
            mSamplerRevision.write(location);
            mActiveTextureChannels++;
        }
        else
        {
            llassert(size <= 16);
            size = llmin(size, 16);
            mActiveTextureChannels += size;
            mSamplerRevision.write(location, size);
        }
        return ret;
    }
    return -1;
}

bool LLGLSLShader::mapUniforms()
{
    invalidateUniform1iState();
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    const auto& reserved = LLShaderMgr::instance()->mReservedUniforms;
    const U32 numReserved = static_cast<U32>(reserved.size());

    mTotalUniformSize = 0;
    mActiveTextureChannels = 0;
    mUniform.clear();
    mUniformMap.clear();
    mTexture.clear();
    mValue.clear();

    mUniform.resize(numReserved, -1);
    mTexture.resize(numReserved, -1);

    for (U32 i = 0; i < numReserved; ++i)
    {
        const GLint loc = static_cast<GLint>(i);
        mUniform[i] = loc;
        mUniformMap[LLStaticHashedString(reserved[i])] = loc;
    }

    GLint nextLoc = static_cast<GLint>(numReserved);
    const char* const kFiredodoSamplers[] =
    {
        "firedodoAlbedo",
        "firedodoNormal",
        "firedodoMaterial",
        "firedodoDepth",
        "firedodoSceneDepth",
        "firedodoSourceUV",
        "tex0",
        "tex1",
        "tex2",
        "tex3",
        "dither_tex",
        "glowMap",
        "screenMap",
        "clip_plane"
    };
    for (const char* name : kFiredodoSamplers)
    {
        const LLStaticHashedString hashed(name);
        if (mUniformMap.find(hashed) == mUniformMap.end())
        {
            mUniformMap[hashed] = nextLoc++;
        }
    }

    if (mFeatures.mIndexedTextureChannels > 0)
    {
        // Indexed texture shaders sample via tex0..texN; leave DIFFUSE_MAP = -1.
        mActiveTextureChannels = mFeatures.mIndexedTextureChannels;
    }
    else
    {
        mTexture[LLShaderMgr::DIFFUSE_MAP] = 0;
        mTexture[LLShaderMgr::NORMAL_MAP] = 1;
        mTexture[LLShaderMgr::SPECULAR_MAP] = 2;
        mTexture[LLShaderMgr::EMISSIVE_MAP] = 3;
        mTexture[LLShaderMgr::DEFERRED_DEPTH] = 4;
        mTexture[LLShaderMgr::DEFERRED_SHADOW0] = 5;
        mTexture[LLShaderMgr::DEFERRED_SHADOW1] = 6;
        mTexture[LLShaderMgr::DEFERRED_SHADOW2] = 7;
        mTexture[LLShaderMgr::DEFERRED_SHADOW3] = 8;
        mTexture[LLShaderMgr::DEFERRED_SHADOW4] = 9;
        mTexture[LLShaderMgr::DEFERRED_SHADOW5] = 10;
        mTexture[LLShaderMgr::METALLIC_ROUGHNESS_MAP] = 11;
        mTexture[LLShaderMgr::OCCLUSION_MAP] = 12;
        mActiveTextureChannels = 13;
    }

    return true;
}

bool LLGLSLShader::link(bool suppress_errors)
{
    (void)suppress_errors;
    invalidateUniform1iState();
    return true;
}

void LLGLSLShader::bind()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    gGL.flush();
    if (sCurBoundShaderPtr != this)
    {
        LLVertexBuffer::unbind();
        sCurBoundShader = mProgramObject;
        sCurBoundShaderPtr = this;
    }
    if (mUniformsDirty)
    {
#if LL_WINDOWS
        // The manager can defer application until this program needs the lists.
        mUniformsDirty = false;
#endif
        if (LLShaderMgr::instance())
        {
            LLShaderMgr::instance()->updateShaderUniforms(this);
        }
#if !LL_WINDOWS
        mUniformsDirty = false;
#endif
    }
}

void LLGLSLShader::bind(U8 variant)
{
    llassert_always(mGLTFVariants.size() == LLGLSLShader::NUM_GLTF_VARIANTS);
    llassert_always(variant < LLGLSLShader::NUM_GLTF_VARIANTS);
    mGLTFVariants[variant].bind();
}

void LLGLSLShader::bind(bool rigged)
{
    if (rigged)
    {
        llassert_always(mRiggedVariant);
        mRiggedVariant->bind();
    }
    else
    {
        bind();
    }
}

void LLGLSLShader::unbind(void)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;
    gGL.flush();
    LLVertexBuffer::unbind();
    sCurBoundShader = 0;
    sCurBoundShaderPtr = NULL;
}

S32 LLGLSLShader::bindTexture(const std::string& uniform, LLTexture* texture, LLTexUnit::eTextureType mode)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    S32 channel = 0;
    channel = getUniformLocation(uniform);

    return bindTexture(channel, texture, mode);
}

S32 LLGLSLShader::bindTexture(S32 uniform, LLTexture* texture, LLTexUnit::eTextureType mode)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    if (uniform < 0 || uniform >= (S32)mTexture.size())
    {
        LL_WARNS_ONCE("Shader") << "Uniform index out of bounds. Size: " << (S32)mUniform.size() << " index: " << uniform << LL_ENDL;
        llassert(false);
        return -1;
    }

    uniform = mTexture[uniform];

    if (uniform > -1)
    {
        gGL.getTexUnit(uniform)->bindFast(texture);
    }

    return uniform;
}

S32 LLGLSLShader::bindTexture(S32 uniform, LLRenderTarget* texture, bool depth, LLTexUnit::eTextureFilterOptions mode, U32 index)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    if (uniform < 0 || uniform >= (S32)mTexture.size())
    {
        LL_WARNS_ONCE("Shader") << "Uniform index out of bounds. Size: " << (S32)mUniform.size() << " index: " << uniform << LL_ENDL;
        llassert(false);
        return -1;
    }

    uniform = getTextureChannel(uniform);

    if (uniform > -1)
    {
        gGL.getTexUnit(uniform)->bind(texture, depth);
        gGL.getTexUnit(uniform)->setTextureFilteringOption(mode);
    }

    return uniform;
}

S32 LLGLSLShader::bindTexture(const std::string& uniform, LLRenderTarget* texture, bool depth, LLTexUnit::eTextureFilterOptions mode)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    S32 channel = 0;
    channel = getUniformLocation(uniform);

    return bindTexture(channel, texture, depth, mode);
}

S32 LLGLSLShader::unbindTexture(const std::string& uniform, LLTexUnit::eTextureType mode)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    S32 channel = 0;
    channel = getUniformLocation(uniform);

    return unbindTexture(channel);
}

S32 LLGLSLShader::unbindTexture(S32 uniform, LLTexUnit::eTextureType mode)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    if (uniform < 0 || uniform >= (S32)mTexture.size())
    {
        LL_WARNS_ONCE("Shader") << "Uniform index out of bounds. Size: " << (S32)mUniform.size() << " index: " << uniform << LL_ENDL;
        llassert(false);
        return -1;
    }

    uniform = mTexture[uniform];

    if (uniform > -1)
    {
        gGL.getTexUnit(uniform)->unbindFast(mode);
    }

    return uniform;
}

S32 LLGLSLShader::getTextureChannel(S32 uniform) const
{
    return mTexture[uniform];
}

S32 LLGLSLShader::enableTexture(S32 uniform, LLTexUnit::eTextureType mode)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    if (uniform < 0 || uniform >= (S32)mTexture.size())
    {
        LL_WARNS_ONCE("Shader") << "Uniform index out of bounds. Size: " << (S32)mUniform.size() << " index: " << uniform << LL_ENDL;
        llassert(false);
        return -1;
    }


    S32 index = mTexture[uniform];
    if (index != -1)
    {
        gGL.getTexUnit(index)->activate();
        gGL.getTexUnit(index)->enable(mode);
    }
    return index;
}

S32 LLGLSLShader::disableTexture(S32 uniform, LLTexUnit::eTextureType mode)
{
    (void)mode;
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    if (uniform < 0 || uniform >= (S32)mTexture.size())
    {
        LL_WARNS_ONCE("Shader") << "Uniform index out of bounds. Size: " << (S32)mUniform.size() << " index: " << uniform << LL_ENDL;
        llassert(false);
        return -1;
    }

    S32 index = mTexture[uniform];
    if (index < 0)
    {
        return index;
    }

    LLTexUnit* tex_unit = gGL.getTexUnit(index);
    if (!tex_unit)
    {
        LL_WARNS_ONCE("Shader") << "Invalid texture unit at index: " << index << LL_ENDL;
        return index;
    }

    if (tex_unit->getCurrType() != LLTexUnit::TT_NONE)
    {
        tex_unit->disable();
    }

    return index;
}

void LLGLSLShader::uniform1i(U32 index, GLint x)
{
    (void)index;
    (void)x;
    llassert(sCurBoundShaderPtr == this);
}

void LLGLSLShader::uniform1f(U32 index, GLfloat x)
{
    llassert(sCurBoundShaderPtr == this);
    firedodoRecordShaderUniform1f(this, index, x);
}

void LLGLSLShader::fastUniform1f(U32 index, GLfloat x)
{
    llassert(sCurBoundShaderPtr == this);
    firedodoRecordShaderUniform1f(this, index, x);
}

void LLGLSLShader::uniform2f(U32 index, GLfloat x, GLfloat y)
{
    (void)index;
    (void)x;
    (void)y;
    llassert(sCurBoundShaderPtr == this);
}

void LLGLSLShader::uniform3f(U32 index, GLfloat x, GLfloat y, GLfloat z)
{
    llassert(sCurBoundShaderPtr == this);
    firedodoRecordShaderUniform4f(this, index, x, y, z, 1.0f);
}

void LLGLSLShader::uniform4f(U32 index, GLfloat x, GLfloat y, GLfloat z, GLfloat w)
{
    llassert(sCurBoundShaderPtr == this);
    firedodoRecordShaderUniform4f(this, index, x, y, z, w);
}

void LLGLSLShader::uniform1iv(U32 index, U32 count, const GLint* v)
{
    (void)index;
    (void)count;
    (void)v;
    llassert(sCurBoundShaderPtr == this);
}

void LLGLSLShader::uniform4iv(U32 index, U32 count, const GLint* v)
{
    (void)index;
    (void)count;
    (void)v;
    llassert(sCurBoundShaderPtr == this);
}

void LLGLSLShader::uniform1fv(U32 index, U32 count, const GLfloat* v)
{
    llassert(sCurBoundShaderPtr == this);
    if (v && count >= 1) firedodoRecordShaderUniform1f(this, index, v[0]);
}

void LLGLSLShader::uniform2fv(U32 index, U32 count, const GLfloat* v)
{
    (void)index;
    (void)count;
    (void)v;
    llassert(sCurBoundShaderPtr == this);
}

void LLGLSLShader::uniform3fv(U32 index, U32 count, const GLfloat* v)
{
    llassert(sCurBoundShaderPtr == this);
    if (v && count >= 1) firedodoRecordShaderUniform4f(this, index, v[0], v[1], v[2], 1.0f);
}

void LLGLSLShader::uniform4fv(U32 index, U32 count, const GLfloat* v)
{
    llassert(sCurBoundShaderPtr == this);
    if (v && count >= 1) firedodoRecordShaderUniform4f(this, index, v[0], v[1], v[2], v[3]);
}

void LLGLSLShader::uniform4uiv(U32 index, U32 count, const GLuint* v)
{
    (void)index;
    (void)count;
    (void)v;
    llassert(sCurBoundShaderPtr == this);
}

void LLGLSLShader::uniformMatrix2fv(U32 index, U32 count, GLboolean transpose, const GLfloat* v)
{
    (void)index;
    (void)count;
    (void)transpose;
    (void)v;
    llassert(sCurBoundShaderPtr == this);
}

void LLGLSLShader::uniformMatrix3fv(U32 index, U32 count, GLboolean transpose, const GLfloat* v)
{
    (void)index;
    (void)count;
    (void)transpose;
    (void)v;
    llassert(sCurBoundShaderPtr == this);
}

void LLGLSLShader::uniformMatrix3x4fv(U32 index, U32 count, GLboolean transpose, const GLfloat* v)
{
    (void)index;
    (void)count;
    (void)transpose;
    (void)v;
    llassert(sCurBoundShaderPtr == this);
}

void LLGLSLShader::uniformMatrix4fv(U32 index, U32 count, GLboolean transpose, const GLfloat* v)
{
    (void)index;
    (void)count;
    (void)transpose;
    (void)v;
    llassert(sCurBoundShaderPtr == this);
}

GLint LLGLSLShader::getUniformLocation(const LLStaticHashedString& uniform)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    GLint ret = -1;
    if (mProgramObject)
    {
        LLStaticStringTable<GLint>::iterator iter = mUniformMap.find(uniform);
        if (iter != mUniformMap.end())
        {
            ret = iter->second;
        }
    }

    return ret;
}

GLint LLGLSLShader::getUniformLocation(U32 index)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    GLint ret = -1;
    if (mProgramObject)
    {
        if (index >= mUniform.size())
        {
            LL_WARNS_ONCE("Shader") << "Uniform index " << index << " out of bounds " << (S32)mUniform.size() << " index: " << index << LL_ENDL;
            return ret;
        }
        return mUniform[index];
    }

    return ret;
}

GLint LLGLSLShader::getAttribLocation(U32 attrib)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;

    if (attrib < mAttribute.size())
    {
        return mAttribute[attrib];
    }
    else
    {
        return -1;
    }
}

void LLGLSLShader::uniform1i(const LLStaticHashedString& uniform, GLint v)
{
    (void)uniform;
    (void)v;
}

void LLGLSLShader::uniform1iv(const LLStaticHashedString& uniform, U32 count, const GLint* v)
{
    (void)uniform;
    (void)count;
    (void)v;
}

void LLGLSLShader::uniform4iv(const LLStaticHashedString& uniform, U32 count, const GLint* v)
{
    (void)uniform;
    (void)count;
    (void)v;
}

void LLGLSLShader::uniform2i(const LLStaticHashedString& uniform, GLint i, GLint j)
{
    (void)uniform;
    (void)i;
    (void)j;
}

void LLGLSLShader::uniform1f(const LLStaticHashedString& uniform, GLfloat v)
{
    firedodoRecordShaderNamedUniform1f(this, uniform.String(), v);
}

void LLGLSLShader::uniform2f(const LLStaticHashedString& uniform, GLfloat x, GLfloat y)
{
    (void)uniform;
    (void)x;
    (void)y;
}

void LLGLSLShader::uniform3f(const LLStaticHashedString& uniform, GLfloat x, GLfloat y, GLfloat z)
{
    firedodoRecordShaderNamedUniform4f(this, uniform.String(), x, y, z, 1.0f);
}

void LLGLSLShader::uniform4f(const LLStaticHashedString& uniform, GLfloat x, GLfloat y, GLfloat z, GLfloat w)
{
    firedodoRecordShaderNamedUniform4f(this, uniform.String(), x, y, z, w);
}

void LLGLSLShader::uniform1fv(const LLStaticHashedString& uniform, U32 count, const GLfloat* v)
{
    if (v && count >= 1) firedodoRecordShaderNamedUniform1f(this, uniform.String(), v[0]);
}

void LLGLSLShader::uniform2fv(const LLStaticHashedString& uniform, U32 count, const GLfloat* v)
{
    (void)uniform;
    (void)count;
    (void)v;
}

void LLGLSLShader::uniform3fv(const LLStaticHashedString& uniform, U32 count, const GLfloat* v)
{
    if (v && count >= 1) firedodoRecordShaderNamedUniform4f(this, uniform.String(), v[0], v[1], v[2], 1.0f);
}

void LLGLSLShader::uniform4fv(const LLStaticHashedString& uniform, U32 count, const GLfloat* v)
{
    if (v && count >= 1) firedodoRecordShaderNamedUniform4f(this, uniform.String(), v[0], v[1], v[2], v[3]);
}

void LLGLSLShader::uniform4uiv(const LLStaticHashedString& uniform, U32 count, const GLuint* v)
{
    (void)uniform;
    (void)count;
    (void)v;
}

void LLGLSLShader::uniformMatrix4fv(const LLStaticHashedString& uniform, U32 count, GLboolean transpose, const GLfloat* v)
{
    (void)uniform;
    (void)count;
    (void)transpose;
    (void)v;
}

void LLGLSLShader::vertexAttrib4f(U32 index, GLfloat x, GLfloat y, GLfloat z, GLfloat w)
{
    (void)index;
    (void)x;
    (void)y;
    (void)z;
    (void)w;
}

void LLGLSLShader::vertexAttrib4fv(U32 index, GLfloat* v)
{
    (void)index;
    (void)v;
}

void LLGLSLShader::setMinimumAlpha(F32 minimum)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;
    gGL.flush();
    uniform1f(LLShaderMgr::MINIMUM_ALPHA, minimum);
}

void LLShaderUniforms::apply(LLGLSLShader* shader)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;
    for (auto& uniform : mIntegers)
    {
        shader->uniform1i(uniform.mUniform, uniform.mValue);
    }

    for (auto& uniform : mFloats)
    {
        shader->uniform1f(uniform.mUniform, uniform.mValue);
    }

    for (auto& uniform : mVectors)
    {
        shader->uniform4fv(uniform.mUniform, 1, uniform.mValue.mV);
    }

    for (auto& uniform : mVector3s)
    {
        shader->uniform3fv(uniform.mUniform, 1, uniform.mValue.mV);
    }
}

LLUUID LLGLSLShader::hash()
{
    HBXXH128 hash_obj;
    hash_obj.update(mName);
    hash_obj.update(&mShaderGroup, sizeof(mShaderGroup));
    hash_obj.update(&mShaderLevel, sizeof(mShaderLevel));
    for (const auto& shdr_pair : mShaderFiles)
    {
        hash_obj.update(shdr_pair.first);
        hash_obj.update(&shdr_pair.second, sizeof(GLenum));
    }
    for (const auto& define_pair : mDefines)
    {
        hash_obj.update(define_pair.first);
        hash_obj.update(define_pair.second);

    }
    for (const auto& define_pair : LLGLSLShader::sGlobalDefines)
    {
        hash_obj.update(define_pair.first);
        hash_obj.update(define_pair.second);

    }
    hash_obj.update(&mFeatures, sizeof(LLShaderFeatures));
    hash_obj.update(gGLManager.mGLVendor);
    hash_obj.update(gGLManager.mGLRenderer);
    hash_obj.update(gGLManager.mGLVersionString);
    return hash_obj.digest();
}

#if LL_PROFILER_ENABLE_RENDER_DOC
void LLGLSLShader::setLabel(const char* label) {
    LL_LABEL_OBJECT_GL(GL_PROGRAM, mProgramObject, strlen(label), label);
}
#endif
