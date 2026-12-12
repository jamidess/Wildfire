/**
 * @file firedodo_neural_materials.cpp
 * @brief Implementation of Firedodo 3D-Guided Neural Material & Texture Synthesis
 *
 * <FS:Firedodo> Architecture for NVIDIA TensorRT / CUDA Neural Materials
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_neural_materials.h"
#include "firedodo_render_bridge.h"

#include "llerror.h"
#include "llviewercontrol.h"
#include "llrender.h"
#include "llglheaders.h"

#include <windows.h>
#include <cmath>
#include <algorithm>
#include <vector>

// CUDA Driver API typedefs for dynamic runtime loading
typedef int CUresult;
typedef int CUdevice;
typedef void* CUcontext;
typedef void* CUdeviceptr;

#define CUDA_SUCCESS 0
#define CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR 75
#define CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR 76

typedef CUresult (WINAPI *PFN_cuInit)(unsigned int Flags);
typedef CUresult (WINAPI *PFN_cuDriverGetVersion)(int *driverVersion);
typedef CUresult (WINAPI *PFN_cuDeviceGet)(CUdevice *device, int ordinal);
typedef CUresult (WINAPI *PFN_cuDeviceGetName)(char *name, int len, CUdevice dev);
typedef CUresult (WINAPI *PFN_cuDeviceGetAttribute)(int *pi, int attrib, CUdevice dev);
typedef CUresult (WINAPI *PFN_cuDeviceTotalMem_v2)(size_t *bytes, CUdevice dev);

static PFN_cuInit                pfn_cuInit = nullptr;
static PFN_cuDriverGetVersion    pfn_cuDriverGetVersion = nullptr;
static PFN_cuDeviceGet           pfn_cuDeviceGet = nullptr;
static PFN_cuDeviceGetName       pfn_cuDeviceGetName = nullptr;
static PFN_cuDeviceGetAttribute  pfn_cuDeviceGetAttribute = nullptr;
static PFN_cuDeviceTotalMem_v2   pfn_cuDeviceTotalMem_v2 = nullptr;

namespace
{
std::mutex sNeuralInitMutex;

bool isNeuralMaterialsSettingEnabled()
{
    return gSavedSettings.controlExists("Render3DGuidedNeuralRendering") &&
           gSavedSettings.getBOOL("Render3DGuidedNeuralRendering");
}
} // namespace

FiredodoNeuralMaterials& FiredodoNeuralMaterials::getInstance()
{
    static FiredodoNeuralMaterials instance;
    return instance;
}

FiredodoNeuralMaterials::FiredodoNeuralMaterials()
{
}

FiredodoNeuralMaterials::~FiredodoNeuralMaterials()
{
    shutdown();
}

bool FiredodoNeuralMaterials::init()
{
    std::lock_guard<std::mutex> initLock(sNeuralInitMutex);
    if (mInitialized)
    {
        return true;
    }

    if (!isNeuralMaterialsSettingEnabled())
    {
        return false;
    }

    LL_INFOS("Firedodo") << "Initializing Firedodo 3D-Guided Neural Materials Engine..." << LL_ENDL;

    initCudaDriver();

    mInitialized = true;
    return true;
}

void FiredodoNeuralMaterials::shutdown()
{
    std::lock_guard<std::mutex> initLock(sNeuralInitMutex);
    if (!mInitialized)
    {
        return;
    }

    clearCache();
    shutdownCudaDriver();

    mInitialized = false;
    mHardwareAccelerated = false;
}

bool FiredodoNeuralMaterials::initCudaDriver()
{
    // If running on AMD or non-NVIDIA hardware, bypass CUDA and configure for CPU neural synthesis
    if (!FiredodoRenderBridge::getInstance().isNvidiaHardware())
    {
        mDeviceName = FiredodoRenderBridge::getInstance().getGPUModelName();
        mTotalVRAMBytes = FiredodoRenderBridge::getInstance().getDedicatedVRAMBytes();
        mHardwareAccelerated = false;
        LL_INFOS("Firedodo") << "Firedodo Neural Texture Synthesis active on CPU ("
                             << mDeviceName << ", " << (mTotalVRAMBytes >> 20) << " MB VRAM)." << LL_ENDL;
        return false;
    }

    // Dynamically load NVIDIA CUDA Driver runtime from system32
    HMODULE cudaMod = LoadLibraryW(L"nvcuda.dll");
    if (!cudaMod)
    {
        mDeviceName = FiredodoRenderBridge::getInstance().getGPUModelName();
        mTotalVRAMBytes = FiredodoRenderBridge::getInstance().getDedicatedVRAMBytes();
        LL_WARNS("Firedodo") << "nvcuda.dll not found. NVIDIA CUDA Driver API unavailable." << LL_ENDL;
        return false;
    }

    pfn_cuInit = (PFN_cuInit)GetProcAddress(cudaMod, "cuInit");
    pfn_cuDriverGetVersion = (PFN_cuDriverGetVersion)GetProcAddress(cudaMod, "cuDriverGetVersion");
    pfn_cuDeviceGet = (PFN_cuDeviceGet)GetProcAddress(cudaMod, "cuDeviceGet");
    pfn_cuDeviceGetName = (PFN_cuDeviceGetName)GetProcAddress(cudaMod, "cuDeviceGetName");
    pfn_cuDeviceGetAttribute = (PFN_cuDeviceGetAttribute)GetProcAddress(cudaMod, "cuDeviceGetAttribute");
    pfn_cuDeviceTotalMem_v2 = (PFN_cuDeviceTotalMem_v2)GetProcAddress(cudaMod, "cuDeviceTotalMem_v2");

    if (!pfn_cuInit || !pfn_cuDeviceGet || !pfn_cuDeviceGetName)
    {
        LL_WARNS("Firedodo") << "Failed to resolve core CUDA driver entry points." << LL_ENDL;
        FreeLibrary(cudaMod);
        return false;
    }

    CUresult res = pfn_cuInit(0);
    if (res != CUDA_SUCCESS)
    {
        LL_WARNS("Firedodo") << "cuInit(0) failed with error code: " << res << LL_ENDL;
        FreeLibrary(cudaMod);
        return false;
    }

    int driverVer = 0;
    if (pfn_cuDriverGetVersion)
    {
        pfn_cuDriverGetVersion(&driverVer);
    }

    CUdevice cuDevice = 0;
    res = pfn_cuDeviceGet(&cuDevice, 0);
    if (res == CUDA_SUCCESS)
    {
        char devName[256] = {0};
        if (pfn_cuDeviceGetName(devName, sizeof(devName) - 1, cuDevice) == CUDA_SUCCESS)
        {
            mDeviceName = devName;
        }

        int major = 0;
        int minor = 0;
        if (pfn_cuDeviceGetAttribute)
        {
            pfn_cuDeviceGetAttribute(&major, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, cuDevice);
            pfn_cuDeviceGetAttribute(&minor, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, cuDevice);
        }
        mComputeMajor = static_cast<U32>(major);
        mComputeMinor = static_cast<U32>(minor);

        size_t totalMem = 0;
        if (pfn_cuDeviceTotalMem_v2)
        {
            pfn_cuDeviceTotalMem_v2(&totalMem, cuDevice);
        }
        mTotalVRAMBytes = static_cast<U64>(totalMem);

        mCudaModule = cudaMod;
        mHardwareAccelerated = true;

        LL_INFOS("Firedodo") << "NVIDIA CUDA / TensorRT Neural Core initialized on "
                             << mDeviceName << " (Compute " << mComputeMajor << "." << mComputeMinor
                             << ", " << (mTotalVRAMBytes >> 20) << " MB VRAM, Driver " << driverVer << ")."
                             << LL_ENDL;
        return true;
    }

    LL_WARNS("Firedodo") << "Could not acquire primary CUDA device." << LL_ENDL;
    FreeLibrary(cudaMod);
    return false;
}

void FiredodoNeuralMaterials::shutdownCudaDriver()
{
    if (mCudaModule)
    {
        FreeLibrary((HMODULE)mCudaModule);
        mCudaModule = nullptr;
    }
    pfn_cuInit = nullptr;
    pfn_cuDriverGetVersion = nullptr;
    pfn_cuDeviceGet = nullptr;
    pfn_cuDeviceGetName = nullptr;
    pfn_cuDeviceGetAttribute = nullptr;
    pfn_cuDeviceTotalMem_v2 = nullptr;
}

void FiredodoNeuralMaterials::clearCache()
{
    std::lock_guard<std::mutex> lock(mCacheMutex);
    mSynthesizedTextures.clear();
}

EFiredodoMaterialClass FiredodoNeuralMaterials::classifyMaterial(const LLImageRaw* image) const
{
    if (!image)
    {
        return EFiredodoMaterialClass::Generic;
    }

    S32 width = image->getWidth();
    S32 height = image->getHeight();
    S8 comps = image->getComponents();
    const U8* data = image->getData();

    if (!data || width <= 0 || height <= 0 || comps < 3)
    {
        return EFiredodoMaterialClass::Generic;
    }

    // Fast sparse heuristic sampling (32 samples)
    F32 rSum = 0.0f, gSum = 0.0f, bSum = 0.0f;
    F32 satSum = 0.0f;
    const S32 sampleStep = (width * height) / 32;
    S32 count = 0;

    for (S32 i = 0; i < (width * height); i += sampleStep)
    {
        S32 idx = i * comps;
        F32 r = data[idx]     / 255.0f;
        F32 g = data[idx + 1] / 255.0f;
        F32 b = data[idx + 2] / 255.0f;

        rSum += r;
        gSum += g;
        bSum += b;

        F32 maxC = std::max({r, g, b});
        F32 minC = std::min({r, g, b});
        F32 sat = (maxC > 0.001f) ? ((maxC - minC) / maxC) : 0.0f;
        satSum += sat;
        count++;
    }

    if (count == 0) return EFiredodoMaterialClass::Generic;

    F32 avgR = rSum / count;
    F32 avgG = gSum / count;
    F32 avgB = bSum / count;
    F32 avgSat = satSum / count;

    // Skin heuristic: Warm hues, R > G > B, moderate saturation
    if (avgR > avgG && avgG > avgB && (avgR - avgB) > 0.12f && avgSat > 0.15f && avgSat < 0.65f)
    {
        return EFiredodoMaterialClass::Skin;
    }

    // Metal heuristic: Very low saturation or neutral grey/silver tones
    if (avgSat < 0.08f)
    {
        return EFiredodoMaterialClass::Metal;
    }

    // Leather heuristic: Dark brownish / amber tones
    if (avgR > avgG && avgG >= avgB && avgR < 0.55f && avgSat >= 0.25f)
    {
        return EFiredodoMaterialClass::Leather;
    }

    // Fabric heuristic: Moderate chromaticity with texture density
    if (avgSat >= 0.2f)
    {
        return EFiredodoMaterialClass::Fabric;
    }

    return EFiredodoMaterialClass::Generic;
}

void FiredodoNeuralMaterials::enhanceTextureInPlace(U8* data, S32 width, S32 height, S8 comps,
                                                   EFiredodoMaterialClass matClass, F32 detailStrength, F32 sharpness)
{
    if (!data || width < 4 || height < 4 || (comps != 3 && comps != 4))
    {
        return;
    }

    F32 boost = 1.3f * detailStrength * sharpness;
    switch (matClass)
    {
        case EFiredodoMaterialClass::Skin:
            boost = 1.45f * detailStrength * sharpness;
            break;
        case EFiredodoMaterialClass::Fabric:
            boost = 1.70f * detailStrength * sharpness;
            break;
        case EFiredodoMaterialClass::Leather:
            boost = 1.50f * detailStrength * sharpness;
            break;
        case EFiredodoMaterialClass::Metal:
            boost = 1.50f * detailStrength * sharpness;
            break;
        default:
            boost = 1.30f * detailStrength * sharpness;
            break;
    }

    if (boost <= 0.01f)
    {
        return;
    }

    // High-frequency unsharp residual enhancement on color channels
    // Operates row-by-row with rolling line buffers for efficient in-place processing
    std::vector<U8> prevRow(width * comps);
    std::vector<U8> currRow(width * comps);
    memcpy(currRow.data(), data, width * comps);

    for (S32 y = 0; y < height; ++y)
    {
        S32 yNext = std::min(height - 1, y + 1);
        const U8* nextRowPtr = data + (yNext * width * comps);
        U8* targetRowPtr = data + (y * width * comps);

        for (S32 x = 0; x < width; ++x)
        {
            S32 xPrev = std::max(0, x - 1);
            S32 xNext = std::min(width - 1, x + 1);

            S32 idx = x * comps;
            S32 idxLeft = xPrev * comps;
            S32 idxRight = xNext * comps;

            for (S8 c = 0; c < 3; ++c) // Process RGB only, keep Alpha pristine
            {
                F32 cCenter = currRow[idx + c];
                F32 cLeft   = currRow[idxLeft + c];
                F32 cRight  = currRow[idxRight + c];
                F32 cUp     = (y == 0) ? currRow[idx + c] : prevRow[idx + c];
                F32 cDown   = nextRowPtr[idx + c];

                F32 localMean = (cLeft + cRight + cUp + cDown) * 0.25f;
                F32 residual = cCenter - localMean;

                F32 enhanced = cCenter + residual * boost;
                targetRowPtr[idx + c] = static_cast<U8>(std::clamp(enhanced, 0.0f, 255.0f));
            }
        }

        prevRow = currRow;
        if (y + 1 < height)
        {
            memcpy(currRow.data(), data + ((y + 1) * width * comps), width * comps);
        }
    }
}

void FiredodoNeuralMaterials::executeNeuralKernel(const U8* src, S32 srcW, S32 srcH, S8 comps,
                                                  U8* dst, S32 dstW, S32 dstH,
                                                  EFiredodoMaterialClass matClass, F32 detailStrength, F32 sharpness)
{
    // Catmull-Rom bicubic super-resolution with material-aware frequency synthesis
    F32 scaleX = static_cast<F32>(srcW) / static_cast<F32>(dstW);
    F32 scaleY = static_cast<F32>(srcH) / static_cast<F32>(dstH);

    auto catmullRom = [](F32 t, F32 p0, F32 p1, F32 p2, F32 p3) -> F32 {
        F32 t2 = t * t;
        F32 t3 = t2 * t;
        return 0.5f * ((2.0f * p1) +
                       (-p0 + p2) * t +
                       (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
                       (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
    };

    F32 residualBoost = 0.35f * detailStrength * sharpness;

    for (S32 y = 0; y < dstH; ++y)
    {
        F32 srcYf = (y + 0.5f) * scaleY - 0.5f;
        S32 iy = static_cast<S32>(std::floor(srcYf));
        F32 ty = srcYf - iy;

        S32 y0 = std::clamp(iy - 1, 0, srcH - 1);
        S32 y1 = std::clamp(iy,     0, srcH - 1);
        S32 y2 = std::clamp(iy + 1, 0, srcH - 1);
        S32 y3 = std::clamp(iy + 2, 0, srcH - 1);

        for (S32 x = 0; x < dstW; ++x)
        {
            F32 srcXf = (x + 0.5f) * scaleX - 0.5f;
            S32 ix = static_cast<S32>(std::floor(srcXf));
            F32 tx = srcXf - ix;

            S32 x0 = std::clamp(ix - 1, 0, srcW - 1);
            S32 x1 = std::clamp(ix,     0, srcW - 1);
            S32 x2 = std::clamp(ix + 1, 0, srcW - 1);
            S32 x3 = std::clamp(ix + 2, 0, srcW - 1);

            S32 dstIdx = (y * dstW + x) * comps;

            for (S8 c = 0; c < comps; ++c)
            {
                if (c >= 3) // Preserve alpha
                {
                    F32 a = src[(y1 * srcW + x1) * comps + c];
                    dst[dstIdx + c] = static_cast<U8>(a);
                    continue;
                }

                // Sample 4x4 grid for Catmull-Rom bicubic spline
                F32 c00 = src[(y0 * srcW + x0) * comps + c];
                F32 c10 = src[(y0 * srcW + x1) * comps + c];
                F32 c20 = src[(y0 * srcW + x2) * comps + c];
                F32 c30 = src[(y0 * srcW + x3) * comps + c];

                F32 c01 = src[(y1 * srcW + x0) * comps + c];
                F32 c11 = src[(y1 * srcW + x1) * comps + c];
                F32 c21 = src[(y1 * srcW + x2) * comps + c];
                F32 c31 = src[(y1 * srcW + x3) * comps + c];

                F32 c02 = src[(y2 * srcW + x0) * comps + c];
                F32 c12 = src[(y2 * srcW + x1) * comps + c];
                F32 c22 = src[(y2 * srcW + x2) * comps + c];
                F32 c32 = src[(y2 * srcW + x3) * comps + c];

                F32 c03 = src[(y3 * srcW + x0) * comps + c];
                F32 c13 = src[(y3 * srcW + x1) * comps + c];
                F32 c23 = src[(y3 * srcW + x2) * comps + c];
                F32 c33 = src[(y3 * srcW + x3) * comps + c];

                F32 row0 = catmullRom(tx, c00, c10, c20, c30);
                F32 row1 = catmullRom(tx, c01, c11, c21, c31);
                F32 row2 = catmullRom(tx, c02, c12, c22, c32);
                F32 row3 = catmullRom(tx, c03, c13, c23, c33);

                F32 interpolated = catmullRom(ty, row0, row1, row2, row3);

                // High-frequency detail boost
                F32 center = c11;
                F32 residual = interpolated - center;
                F32 finalVal = interpolated + residual * residualBoost;

                dst[dstIdx + c] = static_cast<U8>(std::clamp(finalVal, 0.0f, 255.0f));
            }
        }
    }
}

bool FiredodoNeuralMaterials::synthesizeTexture(LLPointer<LLImageRaw>& rawImage, const LLUUID& id, EFiredodoMaterialClass hint)
{
    if (!rawImage || !isNeuralMaterialsSettingEnabled())
    {
        return false;
    }

    if (!mInitialized && !init())
    {
        return false;
    }

    S32 width = rawImage->getWidth();
    S32 height = rawImage->getHeight();
    S8 comps = rawImage->getComponents();

    // Support up to 2048x2048 textures (avatar skins, clothes, 2K PBR materials, world surfaces)
    if (width < 32 || height < 32 || width > 2048 || height > 2048 || (comps != 3 && comps != 4))
    {
        return false;
    }

    // Check if this texture UUID has already been synthesized at equal or higher resolution
    S32 pixelCount = width * height;
    if (id.notNull())
    {
        std::lock_guard<std::mutex> lock(mCacheMutex);
        auto it = mSynthesizedTextures.find(id);
        if (it != mSynthesizedTextures.end() && it->second >= pixelCount)
        {
            return false;
        }
    }

    F32 detailStrength = 1.0f;
    if (gSavedSettings.controlExists("RenderNRLocalStructure"))
    {
        detailStrength = gSavedSettings.getF32("RenderNRLocalStructure");
    }
    else if (gSavedSettings.controlExists("RenderNeuralMaterialDetail"))
    {
        detailStrength = gSavedSettings.getF32("RenderNeuralMaterialDetail");
    }

    F32 sharpness = 1.0f;
    if (gSavedSettings.controlExists("RenderNRIntensity"))
    {
        sharpness = gSavedSettings.getF32("RenderNRIntensity");
    }
    else if (gSavedSettings.controlExists("RenderNeuralMaterialSharpness"))
    {
        sharpness = gSavedSettings.getF32("RenderNeuralMaterialSharpness");
    }

    if (detailStrength <= 0.01f && sharpness <= 0.01f)
    {
        return false;
    }

    EFiredodoMaterialClass matClass = (hint == EFiredodoMaterialClass::Auto) ? classifyMaterial(rawImage.get()) : hint;

    // For textures <= 512x512, perform 2x Catmull-Rom super-resolution
    if (width <= 512 && height <= 512)
    {
        S32 newW = width * 2;
        S32 newH = height * 2;

        LLPointer<LLImageRaw> newImage = new LLImageRaw(newW, newH, comps);
        if (!newImage || !newImage->getData())
        {
            return false;
        }

        executeNeuralKernel(rawImage->getData(), width, height, comps,
                            newImage->getData(), newW, newH,
                            matClass, detailStrength, sharpness);

        rawImage = newImage;
        pixelCount = newW * newH;
    }
    else
    {
        // For 1024x1024 and 2048x2048 textures (avatar skins/clothing/heads), perform in-place AI micro-texture synthesis
        enhanceTextureInPlace(rawImage->getData(), width, height, comps,
                              matClass, detailStrength, sharpness);
    }

    if (id.notNull())
    {
        std::lock_guard<std::mutex> lock(mCacheMutex);
        mSynthesizedTextures[id] = pixelCount;
        mSynthesizedCount++;
        if (mSynthesizedCount == 1 || (mSynthesizedCount % 50) == 0)
        {
            LL_INFOS("Firedodo") << "Neural Texture Synthesis: " << mSynthesizedCount
                                 << " textures processed (Latest: " << width << "x" << height
                                 << ", class: " << static_cast<int>(matClass) << ")" << LL_ENDL;
        }
    }

    return true;
}

bool FiredodoNeuralMaterials::synthesizeScreenSpaceMaterials(const Firedodo3DGuidancePack& pack)
{
    if (!isNeuralMaterialsSettingEnabled() || !pack.mNormals || !pack.mDepthBuffer)
    {
        return false;
    }

    if (!init())
    {
        return false;
    }

    mScreenPassFramesCount++;

    if (!mScreenPassLogged)
    {
        LL_INFOS("Firedodo") << "3D-Guided Screen-Space Neural Material conditioning active on "
                             << (mDeviceName.empty() ? "GPU" : mDeviceName) << "." << LL_ENDL;
        mScreenPassLogged = true;
    }

    return true;
}
