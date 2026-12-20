// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "../firedodo_native_frontend_backend.h"
#include "../firedodo_native_grass_pipeline.h"
#include "../firedodo_native_pbr_mesh_renderer.h"
#include "../firedodo_native_legacy_material_renderer.h"
#include "../firedodo_native_bump_pipeline.h"
#include "../firedodo_water_uv_folded_compute.h"

namespace m2_frontend_resources_test
{
using namespace firedodo_native;
template <class T>
using Com = Microsoft::WRL::ComPtr<T>;

static unsigned gChecks = 0;

static void require(bool condition, const char* message)
{
    ++gChecks;
    if (!condition)
    {
        throw std::runtime_error(std::string("M2 check failed: ") + (message ? message : "unknown"));
    }
}

static SkyTextureSnapshot makeTestTexture(
    Id resourceId,
    std::uint64_t revision,
    std::uint8_t r0,
    std::uint8_t g0,
    std::uint8_t b0,
    std::uint8_t a0 = 255)
{
    SkyTextureSnapshot snap{};
    snap.resource = resourceId;
    snap.revision = revision;
    snap.role = SkyTextureRole::Environment;
    snap.format = SkyTextureFormat::LinearRGBA8;
    snap.u = SkyTextureWrap::Repeat;
    snap.v = SkyTextureWrap::Repeat;
    snap.filter = SkyTextureFilter::Trilinear;

    SkyTextureMip mip0{};
    mip0.width = 2;
    mip0.height = 2;
    mip0.bytes = {
        r0, g0, b0, a0,
        r0, g0, b0, a0,
        r0, g0, b0, a0,
        r0, g0, b0, a0};

    SkyTextureMip mip1{};
    mip1.width = 1;
    mip1.height = 1;
    mip1.bytes = {r0, g0, b0, a0};

    snap.mips = {mip0, mip1};
    return snap;
}

static NativeVertexBufferContract makeSceneQuadBuffer(Id bufferId, std::uint64_t revision, float zDepth)
{
    NativeVertexBufferContract buf{};
    buf.bufferId = bufferId;
    buf.revision = revision;
    buf.vertices.resize(4);

    const float coords[4][2] = {
        {-0.65f, -0.65f},
        { 0.65f, -0.65f},
        { 0.65f,  0.65f},
        {-0.65f,  0.65f}};
    const float uvs[4][2] = {
        {0.f, 0.f},
        {1.f, 0.f},
        {1.f, 1.f},
        {0.f, 1.f}};

    for (unsigned i = 0; i < 4; ++i)
    {
        auto& v = buf.vertices[i];
        v.position = {coords[i][0], coords[i][1], zDepth};
        v.normal = {0.f, 0.f, 1.f};
        v.uv = {uvs[i][0], uvs[i][1]};
        v.color = {255, 255, 255, 255};
        v.weights = {0.f, 0.f, 0.f, 0.f};
    }
    buf.indices = {0, 1, 2, 0, 2, 3};
    return buf;
}

static NativeFrontendFramePacket makeFramePacket(Id frameNo, Id epoch, std::uint64_t texRevision = 1)
{
    NativeFrontendFramePacket pkt{};
    pkt.frame.number = frameNo;
    pkt.frame.previous = frameNo > 1 ? (frameNo - 1) : 0;
    pkt.frame.reset = (frameNo == 1) ? Reset::FirstFrame : Reset::None;
    pkt.epoch = epoch;

    pkt.camera.frame = frameNo;
    pkt.camera.epoch = epoch;
    pkt.camera.viewport = {64, 64};
    pkt.camera.nearClip = 0.1f;
    pkt.camera.farClip = 100.0f;
    pkt.camera.fovYRadians = 1.04719755f;

    pkt.sceneTarget.targetId = 10;
    pkt.sceneTarget.epoch = epoch;
    pkt.sceneTarget.extent = {64, 64};
    pkt.sceneTarget.colorTargetCount = 1;
    pkt.sceneTarget.colorFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    pkt.sceneTarget.depthFormat = DXGI_FORMAT_D32_FLOAT;
    pkt.sceneTarget.hasDepth = true;

    pkt.uiTarget = pkt.sceneTarget;
    pkt.uiTarget.targetId = 11;
    pkt.sceneClearColor = {0.05f, 0.08f, 0.12f, 1.0f};

    // Scene draw 1: PBR mesh quad
    NativeSceneDrawCommand sceneDraw1{};
    sceneDraw1.drawId = 1;
    sceneDraw1.vertexBufferId = 500;
    sceneDraw1.vertexBufferRevision = 1;
    sceneDraw1.firstIndex = 0;
    sceneDraw1.indexCount = 6;
    sceneDraw1.material.materialId = 300;
    sceneDraw1.material.revision = texRevision;
    sceneDraw1.material.family = NativeMaterialFamily::PbrOpaque;
    sceneDraw1.material.baseColorFactor = {0.9f, 0.8f, 0.7f, 1.0f};
    sceneDraw1.material.emissiveFactor = {0.04f, 0.02f, 0.01f};
    sceneDraw1.material.metallicFactor = 0.3f;
    sceneDraw1.material.roughnessFactor = 0.45f;
    sceneDraw1.material.slotCount = 2;
    sceneDraw1.material.slots[0].assetId = 1001;
    sceneDraw1.material.slots[0].contentRevision = texRevision;
    sceneDraw1.material.slots[0].role = SkyTextureRole::Environment;
    sceneDraw1.material.slots[0].sampler.format = SkyTextureFormat::LinearRGBA8;
    sceneDraw1.material.slots[0].sampler.filter = SkyTextureFilter::Trilinear;
    sceneDraw1.material.slots[1].assetId = 1002;
    sceneDraw1.material.slots[1].contentRevision = texRevision;
    sceneDraw1.material.slots[1].role = SkyTextureRole::Environment;
    sceneDraw1.material.slots[1].sampler.format = SkyTextureFormat::LinearRGBA8;
    sceneDraw1.material.slots[1].sampler.filter = SkyTextureFilter::Trilinear;

    sceneDraw1.shader.program = NativeShaderProgramKind::PbrMesh;
    sceneDraw1.shader.featureMask = 0x3u;
    sceneDraw1.renderState.blendMode = NativeBlendMode::Opaque;
    sceneDraw1.renderState.cullMode = NativeCullMode::None;
    sceneDraw1.renderState.depthEnable = true;
    sceneDraw1.renderState.depthWrite = true;
    pkt.sceneDraws.push_back(sceneDraw1);

    // Scene draw 2: Alpha-mask simple quad
    NativeSceneDrawCommand sceneDraw2 = sceneDraw1;
    sceneDraw2.drawId = 2;
    sceneDraw2.material.materialId = 301;
    sceneDraw2.material.family = NativeMaterialFamily::SimpleAlphaMask;
    sceneDraw2.material.alphaCutoff = 0.25f;
    sceneDraw2.shader.program = NativeShaderProgramKind::SimpleAlphaMask;
    pkt.sceneDraws.push_back(sceneDraw2);

    // 2D UI draw (LLRender replacement) in top-left 16x16 scissor region
    NativeUiDrawCommand uiDraw{};
    uiDraw.textureAssetId = 1003;
    uiDraw.textureRevision = 1;
    uiDraw.renderState.blendMode = NativeBlendMode::AlphaBlend;
    uiDraw.renderState.cullMode = NativeCullMode::None;
    uiDraw.renderState.depthEnable = false;
    uiDraw.renderState.depthWrite = false;
    uiDraw.renderState.scissorEnable = true;
    uiDraw.renderState.scissorRect = {4, 4, 20, 20};
    uiDraw.vertices = {
        {{4.f,  4.f, 0.f}, {0.f, 0.f}, {255, 220, 40, 255}},
        {{20.f, 4.f, 0.f}, {1.f, 0.f}, {255, 220, 40, 255}},
        {{20.f, 20.f, 0.f}, {1.f, 1.f}, {255, 220, 40, 255}},
        {{4.f,  20.f, 0.f}, {0.f, 1.f}, {255, 220, 40, 255}},
    };
    uiDraw.indices = {0, 1, 2, 0, 2, 3};
    pkt.uiDraws.push_back(uiDraw);

    return pkt;
}

static void runCpuTests()
{
    // 1. Direct GL call inventory verification
    require(validateDirectGlCallInventory() == NativeGlIsolationCheck::Ready,
        "direct GL call inventory covers all 8 viewer domains with M2 CPU replacements");
    const auto& inv = directGlCallInventory();
    require(inv.size() == static_cast<std::size_t>(DirectGlDomain::Count),
        "direct GL call inventory count matches DirectGlDomain::Count");

    // 2. Strict GL isolation guard & audit tracker
    NativeGlAuditTracker tracker;
    require(!tracker.beginScope(0, 1, true), "rejects frame 0 in GL isolation scope");
    require(!tracker.beginScope(1, 0, true), "rejects epoch 0 in GL isolation scope");
    require(!tracker.beginScope(1, 1, true, 1u), "rejects non-zero allowedMask in strict native mode");

    {
        NativeGlIsolationScope scope(tracker, 10, 2, true);
        require(scope.opened(), "opens strict native GL isolation scope");
        require(!tracker.beginScope(11, 2, true), "rejects nested beginScope while active");
        require(scope.validate() == NativeGlIsolationCheck::Ready,
            "clean strict native scope validates Ready");

        // Record each forbidden GL category and verify hard failure
        const NativeGlDependencyCategory categories[] = {
            NativeGlDependencyCategory::UniformQuery,
            NativeGlDependencyCategory::StateBindingQuery,
            NativeGlDependencyCategory::TexturePixelReadback,
            NativeGlDependencyCategory::RenderedTargetImport,
            NativeGlDependencyCategory::ShaderProgramBinding,
            NativeGlDependencyCategory::DirectGlDrawOrState,
            NativeGlDependencyCategory::LegacyFallback};

        for (auto cat : categories)
        {
            require(!tracker.record(cat, "test-gl-call-site"),
                "strict native scope rejects every GL dependency category");
            require(tracker.count(cat) == 1, "tracks count per GL dependency category");
        }
        require(tracker.unexpectedViolations() == 7, "tracks all 7 unexpected GL violations");
        require(tracker.firstViolation().valid() &&
                tracker.firstViolation().category == NativeGlDependencyCategory::UniformQuery &&
                tracker.firstViolation().frame == 10 &&
                tracker.firstViolation().epoch == 2,
            "preserves first violation metadata");
        require(scope.validate() == NativeGlIsolationCheck::UnexpectedGlDependency,
            "strict scope fails acceptance on any GL dependency");
    }
    require(!tracker.active(), "scope destructor closes tracker scope");

    // 3. CPU camera, matrix, and normal transform contracts
    NativeCameraStateContract cam{};
    cam.frame = 5;
    cam.epoch = 1;
    cam.viewport = {128, 128};
    cam.view = {
        2.f, 0.f, 0.f, 1.f,
        0.f, 3.f, 0.f, 2.f,
        0.f, 0.f, 4.f, 3.f,
        0.f, 0.f, 0.f, 1.f};
    require(cam.valid(), "valid camera contract");

    std::array<float, 16> model = {
        1.f, 0.f, 0.f, 4.f,
        0.f, 1.f, 0.f, 5.f,
        0.f, 0.f, 1.f, 6.f,
        0.f, 0.f, 0.f, 1.f};
    GrassDrawMatrices derived{};
    require(cam.deriveDrawMatrices(model, derived),
        "derives modelView, modelViewProjection, and inverse-transpose normalTransform on CPU");
    require(std::fabs(derived.normalTransform[0] - 0.5f) < 1e-5f &&
            std::fabs(derived.normalTransform[5] - (1.f / 3.f)) < 1e-5f &&
            std::fabs(derived.normalTransform[10] - 0.25f) < 1e-5f,
        "inverse-transpose normalTransform matches analytical diagonal scale inverse");

    // Singular matrix rejection
    std::array<float, 16> singularModel = model;
    singularModel[0] = 0.f;
    require(!cam.deriveDrawMatrices(singularModel, derived),
        "rejects singular model matrix in CPU normalTransform derivation");

    // 4. Frame packet, material, shader, vertex buffer, render target, and UI contract edge cases
    const auto validPkt = makeFramePacket(1, 1);
    require(validPkt.valid(), "authored M2 frame packet is valid");
    require(validPkt.sceneDraws[0].shader.permutationKey() !=
            validPkt.sceneDraws[1].shader.permutationKey(),
        "different shader programs produce distinct permutation keys");

    auto badEpochPkt = validPkt;
    badEpochPkt.uiTarget.epoch = 99;
    require(!badEpochPkt.valid(), "rejects mismatched UI target epoch");

    auto badScissorPkt = validPkt;
    badScissorPkt.uiDraws[0].renderState.scissorRect = {0, 0, 999, 20};
    require(!badScissorPkt.valid(), "rejects UI scissor exceeding target bounds");

    auto badRiggedPkt = validPkt;
    badRiggedPkt.sceneDraws[0].material.rigged = true;
    require(!badRiggedPkt.valid(), "rejects rigged material without skinning joints");

    auto badVb = makeSceneQuadBuffer(500, 1, 0.f);
    badVb.indices.push_back(99);
    require(!badVb.valid(), "rejects non-triangle/out-of-bounds indices in NativeVertexBufferContract");

    // 5. Frontend-to-recorder CPU translation for Grass, PBR, LegacyMaterial, and Bump without GL
    {
        auto multiPkt = makeFramePacket(1, 1, 1);
        // Add GrassMask, LegacyMaterial, and Bump draws to multiPkt
        NativeSceneDrawCommand grassDraw = multiPkt.sceneDraws[0];
        grassDraw.drawId = 10;
        grassDraw.material.materialId = 310;
        grassDraw.material.family = NativeMaterialFamily::GrassMask;
        grassDraw.material.alphaCutoff = 0.5f;
        grassDraw.shader.program = NativeShaderProgramKind::GrassMask;
        multiPkt.sceneDraws.push_back(grassDraw);

        NativeSceneDrawCommand legacyDraw = multiPkt.sceneDraws[0];
        legacyDraw.drawId = 11;
        legacyDraw.material.materialId = 311;
        legacyDraw.material.family = NativeMaterialFamily::LegacyMaterial;
        legacyDraw.material.alphaCutoff = 0.0f;
        legacyDraw.shader.program = NativeShaderProgramKind::LegacyMaterial;
        multiPkt.sceneDraws.push_back(legacyDraw);

        NativeSceneDrawCommand bumpDraw = multiPkt.sceneDraws[0];
        bumpDraw.drawId = 12;
        bumpDraw.material.materialId = 312;
        bumpDraw.material.family = NativeMaterialFamily::Bump;
        bumpDraw.material.alphaCutoff = 0.25f;
        bumpDraw.shader.program = NativeShaderProgramKind::Bump;
        multiPkt.sceneDraws.push_back(bumpDraw);

        const std::vector<SkyTextureSnapshot> cpuTex = {
            makeTestTexture(1001, 1, 210, 95, 55),
            makeTestTexture(1002, 1, 128, 128, 255),
            makeTestTexture(1003, 1, 250, 230, 50)};
        const std::vector<NativeVertexBufferContract> cpuBuf = {
            makeSceneQuadBuffer(500, 1, 0.25f)};

        GrassSnapshot grassSnap{};
        GrassFrameView grassView{};
        require(populateFromFrontendDraw(
                    multiPkt, cpuBuf, cpuTex, grassSnap, grassView, TexturedMeshMode::GrassMask) &&
                grassSnap.ready() && grassView.valid(grassSnap.draws().size()),
            "populates GrassSnapshot and GrassFrameView from frontend packet on CPU without GL");

        PbrMeshSnapshot pbrSnap{};
        GrassFrameView pbrView{};
        require(populateFromFrontendDraw(
                    multiPkt, cpuBuf, cpuTex, pbrSnap, pbrView, PbrMeshMode::Opaque) &&
                pbrSnap.ready() && pbrView.valid(pbrSnap.draws().size()),
            "populates PbrMeshSnapshot and GrassFrameView from frontend packet on CPU without GL");

        LegacyMaterialSnapshot legacySnap{};
        GrassFrameView legacyView{};
        require(populateFromFrontendDraw(
                    multiPkt, cpuBuf, cpuTex, legacySnap, legacyView) &&
                legacySnap.ready() && legacyView.valid(legacySnap.draws().size()),
            "populates LegacyMaterialSnapshot and GrassFrameView from frontend packet on CPU without GL");

        LegacyMaterialSnapshot bumpSnap{};
        GrassFrameView bumpView{};
        require(BumpRenderer::populateFromFrontendDraw(
                    multiPkt, cpuBuf, cpuTex, bumpSnap, bumpView) &&
                validBumpSnapshot(bumpSnap) && bumpView.valid(bumpSnap.draws().size()),
            "populates valid Bump snapshot and GrassFrameView from frontend packet on CPU without GL");
    }
}

static void checkD3D12DebugMessages(ID3D12Device* device)
{
    Com<ID3D12InfoQueue> infoQueue;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&infoQueue))) || !infoQueue)
        return;

    const UINT64 count = infoQueue->GetNumStoredMessages();
    for (UINT64 i = 0; i < count; ++i)
    {
        SIZE_T len = 0;
        infoQueue->GetMessage(i, nullptr, &len);
        if (len == 0) continue;
        std::vector<std::uint8_t> buf(len);
        auto* msg = reinterpret_cast<D3D12_MESSAGE*>(buf.data());
        if (SUCCEEDED(infoQueue->GetMessage(i, msg, &len)))
        {
            if (msg->Severity == D3D12_MESSAGE_SEVERITY_ERROR ||
                msg->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION)
            {
                throw std::runtime_error(
                    std::string("D3D12 debug layer error: ") +
                    (msg->pDescription ? msg->pDescription : "unknown"));
            }
        }
    }
}

static void runGpuTests(const std::filesystem::path& outputDir)
{
    require(!std::filesystem::exists(outputDir) &&
            std::filesystem::create_directories(outputDir),
        "creates fresh GPU evidence directory");

    Com<ID3D12Debug> debug;
    if (SUCCEEDED(::D3D12GetDebugInterface(IID_PPV_ARGS(&debug))) && debug)
    {
        debug->EnableDebugLayer();
    }

    Com<IDXGIFactory6> factory;
    require(SUCCEEDED(::CreateDXGIFactory1(IID_PPV_ARGS(&factory))), "creates DXGI factory");

    Com<IDXGIAdapter1> adapter;
    Com<ID3D12Device> device;
    DXGI_ADAPTER_DESC1 chosenDesc{};
    for (UINT idx = 0;
         factory->EnumAdapterByGpuPreference(
             idx, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)) != DXGI_ERROR_NOT_FOUND;
         ++idx)
    {
        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        if (!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
            SUCCEEDED(::D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))))
        {
            chosenDesc = desc;
            break;
        }
        adapter.Reset();
    }
    require(device != nullptr, "acquires hardware D3D12 device");

    D3D12_COMMAND_QUEUE_DESC qDesc{};
    qDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&qDesc, IID_PPV_ARGS(&queue))),
        "creates direct command queue");

    // -------------------------------------------------------------------------
    // TestG1 & TestG2 & TestG3: NativeAssetCache byte-exact sharing, versioning,
    // sampler-view reuse, buffer invalidation/eviction, delayed consumer fence
    // protection, and exhaustion.
    // -------------------------------------------------------------------------
    {
        NativeAssetCacheBudget cacheBudget{};
        cacheBudget.maxResidentBytes = 64ull * 1024ull;
        cacheBudget.maxStagingBytes = 256ull * 1024ull;
        cacheBudget.maxEntries = 8;

        NativeAssetCache cache;
        require(SUCCEEDED(cache.create(device.Get(), cacheBudget, 1)),
            "creates NativeAssetCache on epoch 1");

        const auto texA = makeTestTexture(1001, 1, 220, 60, 40);
        const auto texBByteExact = makeTestTexture(1002, 1, 220, 60, 40);

        NativeCachedTextureLease leaseA{};
        NativeCachedTextureLease leaseB{};
        NativeAssetCacheCheck check = NativeAssetCacheCheck::Ready;

        require(SUCCEEDED(cache.acquireTexture(texA, 1, leaseA, &check)) &&
                check == NativeAssetCacheCheck::Ready && leaseA.valid(),
            "acquires primary texture 1001");
        require(SUCCEEDED(cache.acquireTexture(texBByteExact, 1, leaseB, &check)) &&
                check == NativeAssetCacheCheck::Ready && leaseB.valid(),
            "acquires byte-exact duplicate texture 1002");

        require(leaseA.texture == leaseB.texture && leaseB.sharedStorage,
            "byte-exact textures share a single underlying ID3D12Resource");

        const auto repAfterShare = cache.queryResidency();
        require(repAfterShare.byteExactSharedHits == 1 &&
                repAfterShare.uniqueGpuTextures == 1 &&
                repAfterShare.liveTextureEntries == 2 &&
                repAfterShare.logicalReferencedBytes == 2 * repAfterShare.uniqueGpuResidentBytes,
            "tracks global unique GPU residency separately from logical referenced bytes");

        // Re-acquire 1001 at fence 2 -> cache hit without recreating resource
        NativeCachedTextureLease leaseAHit{};
        require(SUCCEEDED(cache.acquireTexture(texA, 2, leaseAHit, &check)) &&
                leaseAHit.texture == leaseA.texture &&
                cache.queryResidency().textureHits == 1,
            "re-acquiring unchanged texture hits persistent cache");

        // Re-acquire 1001 with different sampler parameters (Clamp + Linear) -> updates view descriptor and hits cache without versionUpgrade
        auto texAClamp = texA;
        texAClamp.u = SkyTextureWrap::Clamp;
        texAClamp.v = SkyTextureWrap::Clamp;
        texAClamp.filter = SkyTextureFilter::Linear;
        NativeCachedTextureLease leaseAClamp{};
        require(SUCCEEDED(cache.acquireTexture(texAClamp, 2, leaseAClamp, &check)) &&
                leaseAClamp.texture == leaseA.texture &&
                leaseAClamp.sampler.AddressU == D3D12_TEXTURE_ADDRESS_MODE_CLAMP &&
                cache.queryResidency().textureHits == 2 &&
                cache.queryResidency().versionUpgrades == 0,
            "changing sampler state on same texture revision updates descriptor view and reuses GPU storage without thrashing");

        // Delayed consumer fence protection on texture 1001
        require(SUCCEEDED(cache.extendConsumerFence(1001, 10)),
            "extends consumer fence for texture 1001 to fence 10");

        // Upgrade texture 1001 to revision 2 with different pixel colors while fence 10 is in flight
        const auto texAv2 = makeTestTexture(1001, 2, 40, 190, 230);
        NativeCachedTextureLease leaseAv2{};
        require(SUCCEEDED(cache.acquireTexture(texAv2, 3, leaseAv2, &check)) &&
                leaseAv2.texture != leaseA.texture &&
                cache.queryResidency().versionUpgrades == 1,
            "upgrading texture revision creates new GPU texture and retires previous version");

        // Break sharing on 1002 by invalidating 1002 too
        require(cache.consumeMutatedTextures({1002}) == 1,
            "invalidates 1002 so original shared storage moves to pending retirement protected by fence 10");
        require(cache.queryResidency().pendingRetirementCount == 1 &&
                cache.queryResidency().pendingRetirementBytes > 0,
            "shared storage with extended consumer fence 10 is held in pending retirement");

        require(SUCCEEDED(cache.retire(5)) &&
                cache.queryResidency().pendingRetirementCount == 1,
            "retiring fence 5 preserves storage protected by delayed consumer fence 10");

        require(SUCCEEDED(cache.retire(10)) &&
                cache.queryResidency().pendingRetirementCount == 0 &&
                cache.queryResidency().delayedConsumerRetirements == 1,
            "retiring fence 10 releases delayed-consumer retired storage");

        // Test vertex buffer invalidation and delayed retirement
        const auto vbTest = makeSceneQuadBuffer(777, 1, 0.1f);
        NativeCachedBufferLease bufLease{};
        require(SUCCEEDED(cache.acquireVertexBuffer(vbTest, 12, bufLease, &check)) &&
                bufLease.valid(),
            "acquires cached vertex buffer 777 at fence 12");
        require(cache.invalidateAsset(777) &&
                cache.queryResidency().pendingRetirementCount == 1,
            "invalidating in-flight vertex buffer moves it to pending retirement until fence 12 retires");
        require(SUCCEEDED(cache.retire(12)) &&
                cache.queryResidency().pendingRetirementCount == 0,
            "retiring fence 12 releases invalidated vertex buffer");

        // Test device-epoch transition blocked while in-flight work exists
        NativeCachedTextureLease busyLease{};
        require(SUCCEEDED(cache.acquireTexture(makeTestTexture(1009, 1, 90, 90, 90), 20, busyLease, &check)),
            "acquires texture at fence 20");
        require(cache.advanceDeviceEpoch(device.Get(), 2) == E_PENDING,
            "refuses device-epoch advance while fence 20 is still in flight");
        require(SUCCEEDED(cache.retire(20)) &&
                SUCCEEDED(cache.advanceDeviceEpoch(device.Get(), 2)) &&
                cache.deviceEpoch() == 2 &&
                cache.queryResidency().epochInvalidations == 1,
            "advances device epoch cleanly after in-flight fences retire");

        // Test processNativeAssetCache() singleton & invalidateDevice
        auto& procCache = processNativeAssetCache();
        procCache.clear();
        require(SUCCEEDED(procCache.create(device.Get(), cacheBudget, 1)),
            "initializes processNativeAssetCache()");
        NativeCachedBufferLease procBufLease{};
        require(SUCCEEDED(procCache.acquireVertexBuffer(vbTest, 1, procBufLease, &check)),
            "acquires vertex buffer in processNativeAssetCache()");
        require(procCache.invalidateDevice(device.Get()) == 1 &&
                procCache.queryResidency().liveBufferEntries == 0,
            "processNativeAssetCache().invalidateDevice clears device entries on shutdown");
    }

    // -------------------------------------------------------------------------
    // TestG4: NativeResourceArena fenced ring reuse, delayed consumer fence
    // protection, bounded retiredRanges coalescing, and deterministic exhaustion.
    // -------------------------------------------------------------------------
    {
        NativeResourceArenaBudget arenaBudget{};
        arenaBudget.uploadArenaBytes = 1024;
        arenaBudget.cbvArenaBytes = 512;
        arenaBudget.srvDescriptorCapacity = 4;
        arenaBudget.samplerDescriptorCapacity = 2;

        NativeResourceArena arena;
        NativeArenaCheck arenaCheck = NativeArenaCheck::Ready;
        require(SUCCEEDED(arena.initialize(device.Get(), 1, arenaBudget, &arenaCheck)) &&
                arenaCheck == NativeArenaCheck::Ready,
            "initializes NativeResourceArena with tight explicit budgets");

        NativeCbvAllocation cbv1{}, cbv2{}, cbv3{};
        const std::uint64_t dummyCbv = 0x12345678ULL;
        require(SUCCEEDED(arena.allocateCbv(&dummyCbv, sizeof(dummyCbv), 1, cbv1, &arenaCheck)),
            "allocates first 256B CBV slice at fence 1");
        require(SUCCEEDED(arena.allocateCbv(&dummyCbv, sizeof(dummyCbv), 2, cbv2, &arenaCheck)),
            "allocates second 256B CBV slice at fence 2 (filling 512B CBV arena)");
        require(FAILED(arena.allocateCbv(&dummyCbv, sizeof(dummyCbv), 2, cbv3, &arenaCheck)) &&
                arenaCheck == NativeArenaCheck::CbvBudgetExhausted,
            "deterministically reports CbvBudgetExhausted when in-flight CBVs fill arena");

        // Extend cbv1's consumer fence to 10 (delayed consumer protection!)
        require(SUCCEEDED(arena.extendConsumerFence(cbv1.leaseId, 10, &arenaCheck)),
            "extends cbv1 lease to delayed consumer fence 10");

        // Retire fence 2: cbv2 retires, but cbv1 remains protected until fence 10!
        require(SUCCEEDED(arena.retire(2, &arenaCheck)),
            "retires fence 2 while cbv1 stays protected until fence 10");
        require(arena.stats().cbvInFlightBytes == 256,
            "cbv1 remains in-flight (256B) after fence 2 retires");

        // Non-monotonic fence value returns FenceOrderRegression without poisoning the arena
        require(arena.retire(1, &arenaCheck) == E_INVALIDARG &&
                arenaCheck == NativeArenaCheck::FenceOrderRegression &&
                !arena.poisoned(),
            "non-monotonic fence returns FenceOrderRegression without poisoning arena");

        // One 256B allocation at fence 3 succeeds by reusing cbv2's retired slot,
        // while a second 256B allocation is blocked by cbv1's delayed consumer lease!
        NativeCbvAllocation cbvReused{}, cbvBlocked{};
        require(SUCCEEDED(arena.allocateCbv(&dummyCbv, sizeof(dummyCbv), 3, cbvReused, &arenaCheck)) &&
                cbvReused.offsetBytes == cbv2.offsetBytes &&
                arena.stats().cbvReusedSlices == 1,
            "reuses retired cbv2 slot while avoiding delayed-consumer cbv1 slot");
        require(FAILED(arena.allocateCbv(&dummyCbv, sizeof(dummyCbv), 3, cbvBlocked, &arenaCheck)) &&
                arenaCheck == NativeArenaCheck::CbvBudgetExhausted,
            "blocks overwrite of delayed-consumer cbv1 slot before fence 10");

        // Now retire fence 10 -> cbv1 is released and can be reused!
        require(SUCCEEDED(arena.retire(10, &arenaCheck)) &&
                arena.stats().cbvInFlightBytes == 0,
            "retiring fence 10 releases delayed-consumer cbv1 slot");

        // Verify SRV, Sampler, and Upload budget exhaustion as well
        NativeDescriptorTableAllocation srvFull{}, srvOverflow{};
        require(SUCCEEDED(arena.allocateSrvTable(4, 11, srvFull, &arenaCheck)),
            "allocates full 4-descriptor SRV table");
        require(FAILED(arena.allocateSrvTable(1, 11, srvOverflow, &arenaCheck)) &&
                arenaCheck == NativeArenaCheck::SrvDescriptorBudgetExhausted,
            "deterministically reports SrvDescriptorBudgetExhausted");

        NativeDescriptorTableAllocation sampFull{}, sampOverflow{};
        require(SUCCEEDED(arena.allocateSamplerTable(2, 11, sampFull, &arenaCheck)),
            "allocates full 2-descriptor Sampler table");
        require(FAILED(arena.allocateSamplerTable(1, 11, sampOverflow, &arenaCheck)) &&
                arenaCheck == NativeArenaCheck::SamplerDescriptorBudgetExhausted,
            "deterministically reports SamplerDescriptorBudgetExhausted");

        NativeUploadAllocation upFull{}, upOverflow{};
        require(SUCCEEDED(arena.allocateUpload(1024, 16, 11, upFull, &arenaCheck)),
            "allocates full 1024B upload ring");
        require(FAILED(arena.allocateUpload(16, 16, 11, upOverflow, &arenaCheck)) &&
                arenaCheck == NativeArenaCheck::UploadBudgetExhausted,
            "deterministically reports UploadBudgetExhausted");

        require(SUCCEEDED(arena.retire(11, &arenaCheck)),
            "retires fence 11 across all 4 tracks");

        // Run 40 frames of allocate + retire and verify retiredRanges are coalesced (bounded <= 4)
        for (std::uint64_t f = 12; f < 52; ++f)
        {
            NativeCbvAllocation c{};
            require(SUCCEEDED(arena.allocateCbv(&dummyCbv, sizeof(dummyCbv), f, c, &arenaCheck)) &&
                    SUCCEEDED(arena.retire(f, &arenaCheck)),
                "allocates and retires CBV slice in loop");
        }
        require(arena.retiredRangeIntervalCount() <= 4,
            "RangeTrack coalesces retired intervals so retiredRanges never grows unboundedly");

        require(arena.stats().committedBackingAllocations == 4,
            "arena never reallocates backing D3D12 resources after initialization");
    }

    // -------------------------------------------------------------------------
    // TestG5: PSO / RootSignature / Shader caching across existing native
    // pipelines (Grass, GrassOrientation, PBR Mesh, Legacy Material, Bump, and
    // WaterUvFoldedCompute compute pipeline).
    // -------------------------------------------------------------------------
    {
        auto& globalPsoCache = processNativePipelineCache();
        globalPsoCache.setDeviceEpoch(1);
        invalidateCachedD3DShaders();
        const auto psoBefore = globalPsoCache.stats();

        TerrainPipelineConfig cfg{};
        cfg.layout = CloudTargetLayout::ViewerHDR;
        cfg.emissive = true;

        GrassGraphicsPipeline grass1, grass2;
        GrassRasterOrientation orient1, orient2;
        PbrMeshGraphicsPipeline pbr1, pbr2;
        LegacyMaterialGraphicsPipeline leg1, leg2;
        BumpGraphicsPipeline bump1, bump2;
        WaterUvFoldedCompute comp1, comp2;

        D3D12_HEAP_PROPERTIES defaultHeap{};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC warpDesc{};
        warpDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        warpDesc.Width = 16;
        warpDesc.Height = 16;
        warpDesc.DepthOrArraySize = 1;
        warpDesc.MipLevels = 1;
        warpDesc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        warpDesc.SampleDesc.Count = 1;
        Com<ID3D12Resource> warpTex;
        require(SUCCEEDED(device->CreateCommittedResource(
                    &defaultHeap, D3D12_HEAP_FLAG_NONE, &warpDesc,
                    D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&warpTex))),
            "creates R32G32B32A32_FLOAT input texture for WaterUvFoldedCompute");

        require(SUCCEEDED(grass1.create(device.Get(), cfg)) &&
                SUCCEEDED(orient1.create(device.Get(), cfg)) &&
                SUCCEEDED(pbr1.create(device.Get(), cfg)) &&
                SUCCEEDED(leg1.create(device.Get(), cfg)) &&
                SUCCEEDED(bump1.create(device.Get(), cfg)) &&
                SUCCEEDED(comp1.prepare(device.Get(), warpTex.Get(), warpTex.Get())),
            "builds initial Grass, GrassOrientation, PBR, LegacyMaterial, Bump, and WaterUvFoldedCompute pipelines");

        const auto psoMid = globalPsoCache.stats();
        const auto shaderMid = cachedD3DShaderStats();

        require(SUCCEEDED(grass2.create(device.Get(), cfg)) &&
                SUCCEEDED(orient2.create(device.Get(), cfg)) &&
                SUCCEEDED(pbr2.create(device.Get(), cfg)) &&
                SUCCEEDED(leg2.create(device.Get(), cfg)) &&
                SUCCEEDED(bump2.create(device.Get(), cfg)) &&
                SUCCEEDED(comp2.prepare(device.Get(), warpTex.Get(), warpTex.Get())) &&
                comp1.pipeline() == comp2.pipeline(),
            "builds second instances of Grass, GrassOrientation, PBR, LegacyMaterial, Bump, and WaterUvFoldedCompute pipelines");

        const auto psoAfter = globalPsoCache.stats();
        const auto shaderAfter = cachedD3DShaderStats();

        require(grass1.root() == grass2.root() &&
                grass1.pipeline() == grass2.pipeline() &&
                pbr1.root() == pbr2.root() &&
                pbr1.pipeline(false) == pbr2.pipeline(false) &&
                leg1.root() == leg2.root() &&
                leg1.pipeline() == leg2.pipeline() &&
                bump1.root() == bump2.root() &&
                bump1.pipeline() == bump2.pipeline(),
            "second pipeline instances reuse exact cached ID3D12RootSignature and ID3D12PipelineState pointers");
        require((psoAfter.rootSigHits - psoMid.rootSigHits) >= 6 &&
                (psoAfter.graphicsPsoHits - psoMid.graphicsPsoHits) >= 6 &&
                (psoAfter.graphicsPsoMisses - psoMid.graphicsPsoMisses) == 0 &&
                (psoAfter.computePsoHits - psoMid.computePsoHits) >= 1 &&
                (psoAfter.computePsoMisses - psoMid.computePsoMisses) == 0 &&
                (shaderAfter.hits - shaderMid.hits) >= 9 &&
                (shaderAfter.misses - shaderMid.misses) == 0,
            "processNativePipelineCache (graphics + compute) and shader cache record 100% hits on repeated pipeline creation");
        (void)psoBefore;
    }

    // -------------------------------------------------------------------------
    // TestG6, TestG7 & TestG8: Unified M2 NativeFrontendBackendExecutor
    // multi-pass 3D Scene + 2D UI execution, connected native recorders
    // (GrassRenderer, PbrMeshRenderer, LegacyMaterialRenderer, BumpRenderer),
    // peak vs steady-state proof, epoch mismatch rejection, and hard GL
    // isolation failure.
    // -------------------------------------------------------------------------
    NativePipelineCache psoCache;
    psoCache.setDeviceEpoch(1);
    processNativePipelineCache().setDeviceEpoch(1);
    invalidateCachedD3DShaders();

    NativeAssetCache assetCache;
    require(SUCCEEDED(assetCache.create(device.Get(), {}, 1)),
        "creates M2 executor asset cache");

    NativeResourceArena resourceArena;
    require(SUCCEEDED(resourceArena.initialize(device.Get(), 1)),
        "initializes M2 executor resource arena");

    NativeFrontendBackendExecutor executor;
    require(SUCCEEDED(executor.initialize(device.Get(), 1)),
        "initializes M2 NativeFrontendBackendExecutor");

    std::vector<SkyTextureSnapshot> sourceTextures = {
        makeTestTexture(1001, 1, 210, 95, 55),
        makeTestTexture(1002, 1, 210, 95, 55), // byte-exact with 1001!
        makeTestTexture(1003, 1, 250, 230, 50)};
    std::vector<NativeVertexBufferContract> sourceBuffers = {
        makeSceneQuadBuffer(500, 1, 0.25f)};

    NativeGlAuditTracker glTracker;
    std::vector<NativeFrontendFrameReceipt> frameReceipts;
    constexpr unsigned kTotalFrames = 6;

    for (unsigned f = 1; f <= kTotalFrames; ++f)
    {
        const auto pkt = makeFramePacket(f, 1, 1);
        NativeFrontendFrameReceipt receipt{};
        NativeFrontendBackendCheck execCheck = NativeFrontendBackendCheck::Ready;
        require(SUCCEEDED(executor.executeFrame(
                    pkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker,
                    receipt, &execCheck)) &&
                execCheck == NativeFrontendBackendCheck::Ready,
            "executes complete M2 native frame (3D scene + 2D UI) without GL");

        require(receipt.glUnexpectedViolations == 0 && receipt.glTotalDependencies == 0,
            "zero GL calls/queries/imports during native frame execution");
        require(receipt.nonBackgroundScenePixelCount > 400 &&
                receipt.uiOverlayPixelCount == 16 * 16,
            "both 3D scene pass and 2D scissored UI pass produce expected non-background pixels");

        if (f == 1)
        {
            require(receipt.uploadedTextureCount >= 2 &&
                    receipt.psoCacheMissesDelta >= 2 &&
                    receipt.rootSigMissesDelta >= 2 &&
                    receipt.shaderMissesDelta >= 4 &&
                    receipt.assetTextureMissesDelta >= 2 &&
                    receipt.assetBufferMissesDelta == 1 &&
                    receipt.renderTargetReallocationsDelta == 1,
                "Frame 1 performs cold-start uploads, shader/PSO builds, and render target allocation");
        }
        else
        {
            require(receipt.uploadedTextureCount == 0 &&
                    receipt.psoCacheMissesDelta == 0 &&
                    receipt.psoCacheHitsDelta >= 2 &&
                    receipt.rootSigMissesDelta == 0 &&
                    receipt.rootSigHitsDelta >= 2 &&
                    receipt.shaderMissesDelta == 0 &&
                    receipt.shaderHitsDelta >= 4 &&
                    receipt.assetTextureMissesDelta == 0 &&
                    receipt.assetTextureHitsDelta >= 4 &&
                    receipt.assetBufferMissesDelta == 0 &&
                    receipt.assetBufferHitsDelta >= 2 &&
                    receipt.renderTargetReallocationsDelta == 0 &&
                    receipt.arenaCbvReusedSlicesDelta >= 2 &&
                    receipt.arenaSrvReusedTablesDelta >= 3 &&
                    receipt.arenaUploadReusedSlicesDelta >= 1,
                "Steady-state frames 2..6 reuse all textures, vertex buffers, shaders, RootSigs, PSOs, render targets, and arena slices with 0 misses/reallocations");

            require(receipt.rgba8Readback == frameReceipts[0].rgba8Readback,
                "Steady-state frame RGBA8 output is bit-exact with Frame 1");
        }
        frameReceipts.push_back(std::move(receipt));
    }

    // Execute connected existing native recorders (GrassRenderer, PbrMeshRenderer,
    // LegacyMaterialRenderer, BumpRenderer) from NativeFrontendFramePacket across 2 frames!
    NativeConnectedRecordersReceipt connectedReceipt1{}, connectedReceipt2{};
    {
        auto recPkt1 = makeFramePacket(1, 1, 1);
        NativeSceneDrawCommand grassDraw = recPkt1.sceneDraws[0];
        grassDraw.drawId = 10;
        grassDraw.material.materialId = 310;
        grassDraw.material.family = NativeMaterialFamily::GrassMask;
        grassDraw.material.alphaCutoff = 0.5f;
        grassDraw.shader.program = NativeShaderProgramKind::GrassMask;
        recPkt1.sceneDraws.push_back(grassDraw);

        NativeSceneDrawCommand legacyDraw = recPkt1.sceneDraws[0];
        legacyDraw.drawId = 11;
        legacyDraw.material.materialId = 311;
        legacyDraw.material.family = NativeMaterialFamily::LegacyMaterial;
        legacyDraw.material.alphaCutoff = 0.0f;
        legacyDraw.shader.program = NativeShaderProgramKind::LegacyMaterial;
        recPkt1.sceneDraws.push_back(legacyDraw);

        NativeSceneDrawCommand bumpDraw = recPkt1.sceneDraws[0];
        bumpDraw.drawId = 12;
        bumpDraw.material.materialId = 312;
        bumpDraw.material.family = NativeMaterialFamily::Bump;
        bumpDraw.material.alphaCutoff = 0.25f;
        bumpDraw.shader.program = NativeShaderProgramKind::Bump;
        recPkt1.sceneDraws.push_back(bumpDraw);

        auto recPkt2 = recPkt1;
        recPkt2.frame.number = 2;
        recPkt2.frame.previous = 1;
        recPkt2.frame.reset = Reset::None;
        recPkt2.camera.frame = 2;

        NativeFrontendBackendCheck recCheck = NativeFrontendBackendCheck::Ready;
        require(SUCCEEDED(executor.executeConnectedNativeRecorders(
                    recPkt1, sourceTextures, sourceBuffers, glTracker, connectedReceipt1, &recCheck)) &&
                recCheck == NativeFrontendBackendCheck::Ready &&
                connectedReceipt1.grassExecuted &&
                connectedReceipt1.pbrExecuted &&
                connectedReceipt1.legacyMaterialExecuted &&
                connectedReceipt1.bumpExecuted &&
                connectedReceipt1.glUnexpectedViolations == 0,
            "executes connected GrassRenderer, PbrMeshRenderer, LegacyMaterialRenderer, and BumpRenderer from M2 frontend packet on Frame 1");

        require(SUCCEEDED(executor.executeConnectedNativeRecorders(
                    recPkt2, sourceTextures, sourceBuffers, glTracker, connectedReceipt2, &recCheck)) &&
                recCheck == NativeFrontendBackendCheck::Ready &&
                connectedReceipt2.grassResourceBuilds == 1 &&
                connectedReceipt2.pbrResourceBuilds == 1 &&
                connectedReceipt2.legacyMaterialResourceBuilds == 1 &&
                connectedReceipt2.bumpResourceBuilds == 1 &&
                connectedReceipt2.grassTargetGenerations == 1 &&
                connectedReceipt2.pbrTargetGenerations == 1 &&
                connectedReceipt2.legacyMaterialTargetGenerations == 1 &&
                connectedReceipt2.bumpTargetGenerations == 1 &&
                connectedReceipt2.glUnexpectedViolations == 0,
            "connected native recorders reuse all GPU resources and G-buffer targets on steady-state Frame 2 with 0 rebuilds");
    }

    const auto finalResidency = assetCache.queryResidency();
    const auto finalArenaStats = resourceArena.stats();
    require(finalResidency.pendingUploadStagingBytes == 0 &&
            finalResidency.steadyStateGpuResidentBytes > 0 &&
            finalResidency.steadyStateGpuResidentBytes <= finalResidency.peakGpuResidentBytes &&
            finalResidency.byteExactSharedHits >= 1 &&
            finalArenaStats.committedBackingAllocations == 4,
        "steady-state residency retires all upload staging and allocates 0 new backing buffers");

    // Verify depthFunc (Never) and Multiply blend mode in executeFrame
    {
        auto depthNeverPkt = makeFramePacket(7, 1, 1);
        depthNeverPkt.uiDraws.clear();
        for (auto& d : depthNeverPkt.sceneDraws)
        {
            d.renderState.depthFunc = NativeDepthFunc::Never;
            d.renderState.blendMode = NativeBlendMode::Multiply;
        }
        NativeFrontendFrameReceipt depthNeverReceipt{};
        NativeFrontendBackendCheck depthCheck = NativeFrontendBackendCheck::Ready;
        require(SUCCEEDED(executor.executeFrame(
                    depthNeverPkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker,
                    depthNeverReceipt, &depthCheck)) &&
                depthCheck == NativeFrontendBackendCheck::Ready &&
                depthNeverReceipt.nonBackgroundScenePixelCount == 0,
            "NativeDepthFunc::Never rejects all scene fragments on GPU");
    }

    // Verify texture revision mismatch rejection on executor
    {
        auto badRevPkt = makeFramePacket(8, 1, 999);
        NativeFrontendFrameReceipt badReceipt{};
        NativeFrontendBackendCheck badCheck = NativeFrontendBackendCheck::Ready;
        require(FAILED(executor.executeFrame(
                    badRevPkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker,
                    badReceipt, &badCheck)) &&
                badCheck == NativeFrontendBackendCheck::InvalidFramePacket,
            "executor rejects scene draw with mismatched texture revision");
    }

    // Verify device-epoch mismatch rejection on executor
    {
        auto stalePkt = makeFramePacket(9, 2, 1);
        NativeFrontendFrameReceipt badReceipt{};
        NativeFrontendBackendCheck badCheck = NativeFrontendBackendCheck::Ready;
        require(FAILED(executor.executeFrame(
                    stalePkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker,
                    badReceipt, &badCheck)) &&
                badCheck == NativeFrontendBackendCheck::DeviceEpochMismatch,
            "executor rejects frame packet with mismatched deviceEpoch");
    }

    // Verify hard acceptance failure when an unexpected GL dependency occurs on glTracker
    {
        glTracker.reset();
        glTracker.record(NativeGlDependencyCategory::UniformQuery, "injected-glGetUniformfv");
        require(glTracker.unexpectedViolations() == 1,
            "injected GL uniform query increments unexpectedViolations");
        auto glFailPkt = makeFramePacket(10, 1, 1);
        NativeFrontendFrameReceipt glFailReceipt{};
        NativeFrontendBackendCheck glFailCheck = NativeFrontendBackendCheck::Ready;
        require(FAILED(executor.executeFrame(
                    glFailPkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker,
                    glFailReceipt, &glFailCheck)) &&
                glFailCheck == NativeFrontendBackendCheck::GlIsolationViolation &&
                glFailReceipt.glUnexpectedViolations == 1,
            "executor.executeFrame hard-fails with GlIsolationViolation when GL dependency is recorded");
        glTracker.reset();
    }

    checkD3D12DebugMessages(device.Get());

    // Write binary readbacks and report.json
    {
        std::ofstream f1(outputDir / "frame1_rgba8.bin", std::ios::binary);
        f1.write(
            reinterpret_cast<const char*>(frameReceipts[0].rgba8Readback.data()),
            static_cast<std::streamsize>(frameReceipts[0].rgba8Readback.size()));
        require(bool(f1), "writes frame1_rgba8.bin");

        std::ofstream f6(outputDir / "frame6_steady_rgba8.bin", std::ios::binary);
        f6.write(
            reinterpret_cast<const char*>(frameReceipts.back().rgba8Readback.data()),
            static_cast<std::streamsize>(frameReceipts.back().rgba8Readback.size()));
        require(bool(f6), "writes frame6_steady_rgba8.bin");
    }

    std::ofstream report(outputDir / "report.json");
    report << "{\n"
           << "  \"schema\": \"firedodo-native-m2-frontend-resources-v1\",\n"
           << "  \"status\": \"pass\",\n"
           << "  \"hardwareGPUExecuted\": true,\n"
           << "  \"checksPassed\": " << gChecks << ",\n"
           << "  \"directGlInventoryDomains\": " << directGlCallInventory().size() << ",\n"
           << "  \"glDependenciesInNativeFrames\": 0,\n"
           << "  \"glUnexpectedViolationsInNativeFrames\": 0,\n"
           << "  \"connectedRecordersExecuted\": true,\n"
           << "  \"connectedGrassSteadyResourceBuilds\": " << connectedReceipt2.grassResourceBuilds << ",\n"
           << "  \"connectedPbrSteadyResourceBuilds\": " << connectedReceipt2.pbrResourceBuilds << ",\n"
           << "  \"connectedLegacyMaterialSteadyResourceBuilds\": " << connectedReceipt2.legacyMaterialResourceBuilds << ",\n"
           << "  \"connectedBumpSteadyResourceBuilds\": " << connectedReceipt2.bumpResourceBuilds << ",\n"
           << "  \"framesExecuted\": " << kTotalFrames << ",\n"
           << "  \"frame1ScenePixels\": " << frameReceipts[0].nonBackgroundScenePixelCount << ",\n"
           << "  \"frame1UiPixels\": " << frameReceipts[0].uiOverlayPixelCount << ",\n"
           << "  \"steadyStateBitExactWithFrame1\": true,\n"
           << "  \"steadyStateUploadsPerFrame\": 0,\n"
           << "  \"steadyStatePsoMissesPerFrame\": 0,\n"
           << "  \"steadyStateRootSigMissesPerFrame\": 0,\n"
           << "  \"steadyStateShaderMissesPerFrame\": 0,\n"
           << "  \"steadyStateAssetMissesPerFrame\": 0,\n"
           << "  \"steadyStateRenderTargetReallocations\": 0,\n"
           << "  \"arenaCommittedBackingAllocations\": " << finalArenaStats.committedBackingAllocations << ",\n"
           << "  \"arenaCbvReusedSlices\": " << finalArenaStats.cbvReusedSlices << ",\n"
           << "  \"arenaSrvReusedTables\": " << finalArenaStats.srvReusedTables << ",\n"
           << "  \"arenaUploadReusedSlices\": " << finalArenaStats.uploadReusedSlices << ",\n"
           << "  \"arenaRetiredRangeIntervals\": " << resourceArena.retiredRangeIntervalCount() << ",\n"
           << "  \"assetByteExactSharedHits\": " << finalResidency.byteExactSharedHits << ",\n"
           << "  \"assetUniqueGpuTextures\": " << finalResidency.uniqueGpuTextures << ",\n"
           << "  \"assetLiveTextureEntries\": " << finalResidency.liveTextureEntries << ",\n"
           << "  \"assetLogicalReferencedBytes\": " << finalResidency.logicalReferencedBytes << ",\n"
           << "  \"assetUniqueGpuResidentBytes\": " << finalResidency.uniqueGpuResidentBytes << ",\n"
           << "  \"assetPeakGpuResidentBytes\": " << finalResidency.peakGpuResidentBytes << ",\n"
           << "  \"assetSteadyStateGpuResidentBytes\": " << finalResidency.steadyStateGpuResidentBytes << ",\n"
           << "  \"assetPendingUploadStagingBytes\": " << finalResidency.pendingUploadStagingBytes << ",\n"
           << "  \"dxgiLocalUsageBytes\": " << finalResidency.dxgiLocalUsageBytes << ",\n"
           << "  \"dxgiLocalBudgetBytes\": " << finalResidency.dxgiLocalBudgetBytes << ",\n"
           << "  \"processWorkingSetBytes\": " << finalResidency.processWorkingSetBytes << "\n"
           << "}\n";
    report.close();
    require(bool(report), "writes M2 GPU evidence report.json");
}
} // namespace m2_frontend_resources_test

int main(int argc, char** argv)
{
    try
    {
        const bool cpuOnly = (argc == 2 && std::strcmp(argv[1], "--cpu-only") == 0);
        const bool gpuRun = (argc == 3 && std::strcmp(argv[1], "--output") == 0);
        if (!cpuOnly && !gpuRun)
        {
            std::cerr << "Usage: --cpu-only | --output <new-directory>" << std::endl;
            return 1;
        }

        m2_frontend_resources_test::runCpuTests();
        if (cpuOnly)
        {
            std::cout << "PASS M2 frontend & persistent D3D12 resources CPU checks="
                      << m2_frontend_resources_test::gChecks << std::endl;
            return 0;
        }

        const auto outPath = std::filesystem::absolute(std::filesystem::u8path(argv[2]));
        m2_frontend_resources_test::runGpuTests(outPath);
        std::cout << "PASS M2 frontend & persistent D3D12 resources CPU+GPU checks="
                  << m2_frontend_resources_test::gChecks << std::endl;
        return 0;
    }
    catch (const std::exception& ex)
    {
        std::cerr << "FAIL M2 frontend & persistent D3D12 resources: " << ex.what() << std::endl;
        return 1;
    }
}
