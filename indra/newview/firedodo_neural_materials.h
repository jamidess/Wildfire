/**
 * @file firedodo_neural_materials.h
 * @brief Firedodo 3D-Guided Neural Material & Texture Synthesis
 *
 * <FS:Firedodo> Architecture for NVIDIA TensorRT / CUDA Neural Materials
 */

#ifndef FIREDODO_NEURAL_MATERIALS_H
#define FIREDODO_NEURAL_MATERIALS_H

#include "stdtypes.h"
#include "llimage.h"
#include "lluuid.h"
#include "v2math.h"
#include "v3math.h"
#include "m4math.h"

#include <string>
#include <unordered_set>
#include <mutex>
#include <memory>

struct Firedodo3DGuidancePack;

/**
 * Material classification hint for neural microdetail synthesis
 */
enum class EFiredodoMaterialClass
{
    Auto = 0,       // Automatically infer material class from chromaticity and frequency
    Skin,           // Organic pores, subtle subsurface micro-gradients
    Fabric,         // Orthogonal thread weave, subtle micro-fiber roughness
    Leather,        // Organic cellular grain, irregular micro-creases
    Metal,          // High-frequency anisotropic micro-scratches, specular sparkle
    StoneWood,      // Mineral fissures, cellular wood grain
    Generic         // General sharp PBR neural enhancement
};

/**
 * Neural synthesis quality mode
 */
enum class EFiredodoNeuralQuality
{
    Fast = 0,       // 2x upscale with edge-guided neural sharpening
    Balanced,      // 2x upscale with full microdetail neural residual
    High,          // 2x/4x upscale with material-specific pattern synthesis
    Ultra          // Maximum microdetail synthesis and screen-space PBR enhancement
};

/**
 * FiredodoNeuralMaterials:
 * Coordinates 3D-guided neural material synthesis and texture super-resolution
 * utilizing NVIDIA RTX Tensor Cores and CUDA architecture.
 */
class FiredodoNeuralMaterials
{
public:
    static FiredodoNeuralMaterials& getInstance();

    bool init();
    void shutdown();

    bool isInitialized() const { return mInitialized; }
    bool isHardwareAccelerated() const { return mHardwareAccelerated; }
    const std::string& getDeviceName() const { return mDeviceName; }
    U32 getComputeCapabilityMajor() const { return mComputeMajor; }
    U32 getComputeCapabilityMinor() const { return mComputeMinor; }
    U64 getTotalVRAMBytes() const { return mTotalVRAMBytes; }

    U32 getSynthesizedCount() const { return mSynthesizedCount; }
    U64 getScreenPassFramesCount() const { return mScreenPassFramesCount; }
    void clearCache();

    /**
     * Synthesize enhanced high-frequency microdetails for a world texture
     * conditioned on material classification.
     */
    bool synthesizeTexture(LLPointer<LLImageRaw>& rawImage, const LLUUID& id, EFiredodoMaterialClass hint = EFiredodoMaterialClass::Auto);

    /**
     * Screen-space 3D-guided neural material pass operating on deferred G-buffers
     * (Normals, Depth, ORM, and viewing angle).
     */
    bool synthesizeScreenSpaceMaterials(const Firedodo3DGuidancePack& pack);

private:
    FiredodoNeuralMaterials();
    ~FiredodoNeuralMaterials();

    // Prevent copies
    FiredodoNeuralMaterials(const FiredodoNeuralMaterials&) = delete;
    FiredodoNeuralMaterials& operator=(const FiredodoNeuralMaterials&) = delete;

    // CUDA Driver API Initialization
    bool initCudaDriver();
    void shutdownCudaDriver();

    // Material analysis heuristic
    EFiredodoMaterialClass classifyMaterial(const LLImageRaw* image) const;

    // Synthesis Kernels
    void executeNeuralKernel(const U8* src, S32 srcW, S32 srcH, S8 comps,
                             U8* dst, S32 dstW, S32 dstH,
                             EFiredodoMaterialClass matClass, F32 detailStrength, F32 sharpness);

    void enhanceTextureInPlace(U8* data, S32 width, S32 height, S8 comps,
                               EFiredodoMaterialClass matClass, F32 detailStrength, F32 sharpness);

    bool mInitialized = false;
    bool mHardwareAccelerated = false;
    void* mCudaModule = nullptr;

    std::string mDeviceName = "Unknown GPU";
    U32 mComputeMajor = 0;
    U32 mComputeMinor = 0;
    U64 mTotalVRAMBytes = 0;

    mutable std::mutex mCacheMutex;
    std::unordered_map<LLUUID, S32> mSynthesizedTextures;
    U32 mSynthesizedCount = 0;
    U64 mScreenPassFramesCount = 0;
    bool mScreenPassLogged = false;
};

#endif // FIREDODO_NEURAL_MATERIALS_H
