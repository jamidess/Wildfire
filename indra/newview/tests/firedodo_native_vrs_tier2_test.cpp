// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Positive Tier 2 proof of the native frontend component on actual D3D12 hardware.
#define main firedodo_m3_reference_main
#include "firedodo_native_m3_scene_profiles_test.cpp"
#undef main

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace
{
using namespace m3_scene_profiles_test;
namespace fs = std::filesystem;
constexpr UINT kBaseExtent = 1024;
constexpr UINT kResizedExtent = 1152;
constexpr UINT kUiStart = 16;
constexpr UINT kUiSide = 8;
constexpr unsigned kPairedSamples = 8;
constexpr UINT64 kStatsOffset = 2u * sizeof(UINT64);
constexpr UINT64 kQueryBytes = kStatsOffset + sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS);

void expectHr(HRESULT hr, const char* label)
{
    if (FAILED(hr))
    {
        std::ostringstream message;
        message << label << " (HRESULT 0x" << std::hex << static_cast<unsigned>(hr) << ')';
        throw std::runtime_error(message.str());
    }
}

Com<ID3D12Resource> resource(
    ID3D12Device& device, D3D12_HEAP_TYPE type, const D3D12_RESOURCE_DESC& desc,
    D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear = nullptr)
{
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = type;
    heap.CreationNodeMask = 1;
    heap.VisibleNodeMask = 1;
    Com<ID3D12Resource> result;
    expectHr(device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state,
        clear, IID_PPV_ARGS(&result)), "Allocate fixture D3D12 resource");
    return result;
}

D3D12_RESOURCE_DESC texture(UINT extent, DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags)
{
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = extent;
    desc.Height = extent;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.Flags = flags;
    return desc;
}

Com<ID3D12Resource> buffer(ID3D12Device& dev, UINT64 size, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state)
{
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = size;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return resource(dev, heap, desc, state);
}

void transition(ID3D12GraphicsCommandList& list, ID3D12Resource& tex,
                D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {&tex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    list.ResourceBarrier(1, &barrier);
}

struct Surface
{
    NativeFrontendBackendExecutor::ExternalSceneProfileTargetView view{};
    Com<ID3D12Resource> color;
    Com<ID3D12Resource> depth;
    Com<ID3D12DescriptorHeap> rtv;
    Com<ID3D12DescriptorHeap> dsv;
    Com<ID3D12Resource> imageReadback;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT colorFootprint{};
    UINT64 imageReadbackBytes = 0;

    Surface(ID3D12Device& dev, UINT extent)
    {
        const auto desc = texture(extent, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        D3D12_CLEAR_VALUE colorClear{};
        colorClear.Format = desc.Format;
        colorClear.Color[0] = 0.04f;
        colorClear.Color[1] = 0.06f;
        colorClear.Color[2] = 0.09f;
        colorClear.Color[3] = 1.0f;
        D3D12_CLEAR_VALUE depthClear{};
        depthClear.Format = DXGI_FORMAT_D32_FLOAT;
        depthClear.DepthStencil.Depth = 1.0f;
        color = resource(dev, D3D12_HEAP_TYPE_DEFAULT, desc, D3D12_RESOURCE_STATE_RENDER_TARGET, &colorClear);
        depth = resource(dev, D3D12_HEAP_TYPE_DEFAULT,
            texture(extent, DXGI_FORMAT_D32_FLOAT, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL),
            D3D12_RESOURCE_STATE_DEPTH_WRITE, &depthClear);
        D3D12_DESCRIPTOR_HEAP_DESC descriptor{};
        descriptor.NumDescriptors = 1;
        descriptor.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        expectHr(dev.CreateDescriptorHeap(&descriptor, IID_PPV_ARGS(&rtv)), "Create fixture RTV heap");
        descriptor.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        expectHr(dev.CreateDescriptorHeap(&descriptor, IID_PPV_ARGS(&dsv)), "Create fixture DSV heap");
        view.colorTarget = color.Get();
        view.depthTarget = depth.Get();
        view.rtvHandle = rtv->GetCPUDescriptorHandleForHeapStart();
        view.dsvHandle = dsv->GetCPUDescriptorHandleForHeapStart();
        view.width = view.height = extent;
        dev.CreateRenderTargetView(color.Get(), nullptr, view.rtvHandle);
        dev.CreateDepthStencilView(depth.Get(), nullptr, view.dsvHandle);
        dev.GetCopyableFootprints(&desc, 0, 1, 0, &colorFootprint, nullptr, nullptr, &imageReadbackBytes);
        imageReadback = buffer(dev, imageReadbackBytes, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
    }

    void copyImage(ID3D12GraphicsCommandList& list)
    {
        transition(list, *color.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = color.Get();
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = imageReadback.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint = colorFootprint;
        list.CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        transition(list, *color.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    }

    std::vector<std::uint8_t> readImage()
    {
        const D3D12_RANGE read{0, static_cast<SIZE_T>(imageReadbackBytes)};
        const D3D12_RANGE noWrites{};
        void* mapping = nullptr;
        expectHr(imageReadback->Map(0, &read, &mapping), "Map generated QA raster");
        const auto* pixels = static_cast<const std::uint8_t*>(mapping) + colorFootprint.Offset;
        const std::size_t stride = static_cast<std::size_t>(view.width) * 4u;
        std::vector<std::uint8_t> packed(stride * view.height);
        for (UINT y = 0; y < view.height; ++y)
            std::memcpy(packed.data() + y * stride, pixels + static_cast<std::size_t>(y) *
                colorFootprint.Footprint.RowPitch, stride);
        imageReadback->Unmap(0, &noWrites);
        return packed;
    }
};

struct RateImage
{
    Com<ID3D12Resource> value;
    UINT tiles = 0;
};

struct Sample
{
    UINT64 applications = 0;
    UINT64 psInvocations = 0;
    double gpuMs = 0.0;
    std::vector<std::uint8_t> rgba;
};

NativeSceneProfilePacket scene(Id frame, UINT extent, bool withUi)
{
    auto packet = makeBaseProfilePacket(frame, 1, NativeCameraProfileKind::MainScene);
    auto& base = packet.basePacket;
    base.camera.viewport = {extent, extent};
    base.sceneTarget.extent = {extent, extent};
    base.uiTarget.extent = {extent, extent};
    auto& material = base.sceneDraws.front().material;
    material.emissiveFactor = {0.7f, 0.7f, 0.7f};
    auto& emission = material.slots[3];
    emission.sampler.filter = SkyTextureFilter::Point;
    emission.sampler.lastMip = 0u;
    emission.uvRow0 = {static_cast<float>(extent) / 13.0f, 0.f, 0.f, 0.f};
    emission.uvRow1 = {0.f, static_cast<float>(extent) / 15.0f, 0.f, 0.f};
    if (withUi)
    {
        NativeUiDrawCommand ui{};
        ui.textureAssetId = 2011;
        ui.textureRevision = 1;
        ui.renderState.blendMode = NativeBlendMode::AlphaBlend;
        ui.renderState.cullMode = NativeCullMode::None;
        ui.renderState.depthEnable = false;
        ui.renderState.depthWrite = false;
        ui.renderState.scissorEnable = true;
        constexpr int x0 = static_cast<int>(kUiStart);
        constexpr int x1 = static_cast<int>(kUiStart + kUiSide);
        constexpr float a = static_cast<float>(x0);
        constexpr float b = static_cast<float>(x1);
        ui.renderState.scissorRect = {x0, x0, x1, x1};
        ui.vertices = {
            {{a, a, 0.f}, {0.f, 0.f}, {255, 255, 255, 255}},
            {{b, a, 0.f}, {1.f, 0.f}, {255, 255, 255, 255}},
            {{b, b, 0.f}, {1.f, 1.f}, {255, 255, 255, 255}},
            {{a, b, 0.f}, {0.f, 1.f}, {255, 255, 255, 255}},
        };
        ui.indices = {0, 1, 2, 0, 2, 3};
        base.uiDraws.push_back(ui);
    }
    return packet;
}

SkyTextureSnapshot makeWorldChecker()
{
    auto value = makeCheckerTexture(2004, 1, 20, 20, 20, 255, 200, 165, 100, 255);
    value.mips.resize(1);
    value.lastMip = 0u;
    return value;
}

class Probe
{
public:
    explicit Probe(ID3D12Device& dev) : mDev(dev)
    {
        mPso.setDeviceEpoch(1);
        processNativePipelineCache().setDeviceEpoch(1);
        invalidateCachedD3DShaders();
        expectHr(mAssets.create(&dev, {}, 1), "Initialize native QA assets");
        NativeResourceArenaBudget budget{};
        budget.uploadArenaBytes = 8ull * 1024ull * 1024ull;
        budget.cbvArenaBytes = 2ull * 1024ull * 1024ull;
        budget.srvDescriptorCapacity = 2048;
        budget.samplerDescriptorCapacity = 1024;
        expectHr(mArena.initialize(&dev, 1, budget), "Initialize native descriptor arena");
        expectHr(mExecutor.initialize(&dev, 1), "Initialize native frontend executor");
        mQueue = mExecutor.commandQueue();
        require(mQueue != nullptr, "Native frontend direct queue is available");
        expectHr(mQueue->GetTimestampFrequency(&mFrequency), "Read actual direct-queue timestamp frequency");
        require(mFrequency > 0, "Timestamp frequency is valid");
        expectHr(dev.CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&mAllocator)),
                 "Allocate diagnostic command allocator");
        expectHr(dev.CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, mAllocator.Get(), nullptr,
            IID_PPV_ARGS(&mList)), "Create measured direct command list");
        expectHr(mList->Close(), "Close initial command list");
        expectHr(dev.CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&mFence)), "Create proof retirement fence");
        const D3D12_QUERY_HEAP_DESC times{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2, 0};
        const D3D12_QUERY_HEAP_DESC stats{D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS, 1, 0};
        expectHr(dev.CreateQueryHeap(&times, IID_PPV_ARGS(&mTimes)), "Create timestamp queries");
        expectHr(dev.CreateQueryHeap(&stats, IID_PPV_ARGS(&mStatistics)), "Create actual pipeline statistics query");
        mQueryReadback = buffer(dev, kQueryBytes, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
        mDone = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        require(mDone != nullptr, "Create waitable direct queue completion event");
    }

    ~Probe() { if (mDone) CloseHandle(mDone); }

    RateImage makeRateImage(UINT extent, UINT tile, D3D12_SHADING_RATE rate)
    {
        RateImage result;
        result.tiles = (extent + tile - 1u) / tile;
        const auto desc = texture(result.tiles, DXGI_FORMAT_R8_UINT, D3D12_RESOURCE_FLAG_NONE);
        result.value = resource(mDev, D3D12_HEAP_TYPE_DEFAULT, desc, D3D12_RESOURCE_STATE_COPY_DEST);
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT copy{};
        UINT64 size = 0;
        mDev.GetCopyableFootprints(&desc, 0, 1, 0, &copy, nullptr, nullptr, &size);
        auto upload = buffer(mDev, size, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
        const D3D12_RANGE noRead{};
        void* mapping = nullptr;
        expectHr(upload->Map(0, &noRead, &mapping), "Map explicit rate-image upload");
        auto* bytes = static_cast<std::uint8_t*>(mapping) + copy.Offset;
        for (UINT y = 0; y < result.tiles; ++y)
            std::memset(bytes + static_cast<std::size_t>(y) * copy.Footprint.RowPitch,
                static_cast<int>(rate), result.tiles);
        upload->Unmap(0, nullptr);
        reset();
        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = upload.Get();
        src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint = copy;
        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = result.value.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        mList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        transition(*mList.Get(), *result.value.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_SHADING_RATE_SOURCE);
        execute();
        return result;
    }

    Sample render(Surface& surface, const RateImage* rate, UINT tile, bool ui, bool readImage, bool warmed = true)
    {
        const auto applicationsBefore = mExecutor.hardwareVrsApplications();
        mExecutor.setHardwareVrsState(rate ? rate->value.Get() : nullptr,
            rate ? rate->tiles : 0, rate ? rate->tiles : 0, tile, true);
        reset();
        const auto packet = scene(++mFrame, surface.view.width, ui);
        mList->EndQuery(mTimes.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0);
        mList->BeginQuery(mStatistics.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0);
        NativeSceneProfileReceipt receipt{};
        NativeFrontendBackendCheck state = NativeFrontendBackendCheck::Ready;
        expectHr(mExecutor.recordSceneProfileToCommandList(mList.Get(), surface.view, mFenceValue + 1,
            packet, mTextures, mBuffers, mAssets, mArena, mPso, mGl, receipt, nullptr, &state),
            "Record the real native M3 QA scene and optional UI");
        require(state == NativeFrontendBackendCheck::Ready && receipt.frameReceipt.sceneDrawCount == 1 &&
                receipt.frameReceipt.uiDrawCount == static_cast<unsigned>(ui) &&
                receipt.frameReceipt.glUnexpectedViolations == 0 && receipt.frameReceipt.glTotalDependencies == 0,
                "Exactly one native opaque draw and the requested UI draw were recorded");
        if (warmed)
            require(receipt.frameReceipt.uploadedTextureCount == 0 && receipt.frameReceipt.psoCacheMissesDelta == 0 &&
                    receipt.frameReceipt.shaderMissesDelta == 0, "Measured samples reuse warmed textures, PSOs and shaders");
        mList->EndQuery(mStatistics.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0);
        mList->EndQuery(mTimes.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 1);
        mList->ResolveQueryData(mTimes.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, 2, mQueryReadback.Get(), 0);
        mList->ResolveQueryData(mStatistics.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0, 1,
            mQueryReadback.Get(), kStatsOffset);
        if (readImage) surface.copyImage(*mList.Get());
        execute();
        expectHr(mAssets.retire(mFenceValue), "Retire native asset leases after direct fence");
        expectHr(mArena.retire(mFenceValue), "Retire native descriptor leases after direct fence");

        void* mapping = nullptr;
        const D3D12_RANGE read{0, static_cast<SIZE_T>(kQueryBytes)};
        const D3D12_RANGE noWrites{};
        expectHr(mQueryReadback->Map(0, &read, &mapping), "Map completed pipeline statistics and timestamp query");
        std::array<UINT64, 2> ticks{};
        D3D12_QUERY_DATA_PIPELINE_STATISTICS stats{};
        std::memcpy(ticks.data(), mapping, sizeof(ticks));
        std::memcpy(&stats, static_cast<const std::uint8_t*>(mapping) + kStatsOffset, sizeof(stats));
        mQueryReadback->Unmap(0, &noWrites);
        require(ticks[1] > ticks[0] && stats.PSInvocations > 0 && stats.IAVertices > 0,
                "Real GPU queries observed timestamp progress, IA work and pixel shader invocations");
        Sample result;
        result.applications = mExecutor.hardwareVrsApplications() - applicationsBefore;
        result.psInvocations = stats.PSInvocations;
        result.gpuMs = 1000.0 * static_cast<double>(ticks[1] - ticks[0]) / static_cast<double>(mFrequency);
        if (readImage) result.rgba = surface.readImage();
        return result;
    }

private:
    void reset()
    {
        expectHr(mAllocator->Reset(), "Reset the completed diagnostic command allocator");
        expectHr(mList->Reset(mAllocator.Get(), nullptr), "Reset the measured direct command list");
    }

    void execute()
    {
        expectHr(mList->Close(), "Close measured native command list");
        ID3D12CommandList* submission[] = {mList.Get()};
        mQueue->ExecuteCommandLists(1, submission);
        expectHr(mQueue->Signal(mFence.Get(), ++mFenceValue), "Signal the measured native direct-queue fence");
        if (mFence->GetCompletedValue() < mFenceValue)
        {
            expectHr(mFence->SetEventOnCompletion(mFenceValue, mDone), "Wait for exact measured direct fence");
            require(WaitForSingleObject(mDone, 20000) == WAIT_OBJECT_0, "Measured direct work completed");
        }
        expectHr(mDev.GetDeviceRemovedReason(), "D3D12 device remains healthy");
    }

    ID3D12Device& mDev;
    NativeFrontendBackendExecutor mExecutor;
    NativeAssetCache mAssets;
    NativeResourceArena mArena;
    NativePipelineCache mPso;
    NativeGlAuditTracker mGl;
    ID3D12CommandQueue* mQueue = nullptr;
    Com<ID3D12CommandAllocator> mAllocator;
    Com<ID3D12GraphicsCommandList> mList;
    Com<ID3D12Fence> mFence;
    Com<ID3D12QueryHeap> mTimes;
    Com<ID3D12QueryHeap> mStatistics;
    Com<ID3D12Resource> mQueryReadback;
    HANDLE mDone = nullptr;
    UINT64 mFrequency = 0;
    UINT64 mFenceValue = 0;
    Id mFrame = 0;
    const std::vector<SkyTextureSnapshot> mTextures = {
        makeSolidTexture(2001, 1, 40, 60, 90, 255),
        makeSolidTexture(2002, 1, 128, 128, 255, 255),
        makeSolidTexture(2003, 1, 220, 128, 5, 255),
        makeWorldChecker(),
        makeCheckerTexture(2011, 1, 240, 40, 140, 255, 35, 235, 70, 255),
    };
    const std::vector<NativeVertexBufferContract> mBuffers = {
        makeQuadBuffer(500, 1, -0.95f, -0.95f, 0.95f, 0.95f, 0.35f),
    };
};

using Pixel = std::array<std::uint8_t, 4>;

std::vector<Pixel> uiChecker(const Sample& sample, UINT extent)
{
    const auto pixel = [&](UINT x, UINT y) {
        Pixel result{};
        const std::size_t offset = 4u * (static_cast<std::size_t>(y) * extent + x);
        std::copy_n(sample.rgba.data() + offset, result.size(), result.data());
        return result;
    };
    const std::array<Pixel, 2> colors{pixel(kUiStart, kUiStart), pixel(kUiStart + 1, kUiStart)};
    require(colors[0] != colors[1] && colors[0][3] == 255u && colors[1][3] == 255u,
            "The opaque UI control must distinguish adjacent pixels at the true shading rate");
    std::vector<Pixel> signature;
    for (UINT y = 0; y < kUiSide; ++y)
    {
        for (UINT x = 0; x < kUiSide; ++x)
        {
            const auto out = pixel(kUiStart + x, kUiStart + y);
            require(out == colors[(x + y) & 1u], "Actual native UI draw preserves the one-pixel checker");
            signature.push_back(out);
        }
    }
    return signature;
}

struct Difference
{
    UINT64 pixels = 0;
    unsigned maxChannel = 0;
};

Difference compareRgb(const Sample& a, const Sample& b)
{
    require(!a.rgba.empty() && a.rgba.size() == b.rgba.size(), "Comparable full-size color readbacks");
    Difference out;
    for (std::size_t i = 0; i < a.rgba.size(); i += 4u)
    {
        unsigned rgb = 0;
        for (std::size_t c = 0; c < 3u; ++c)
            rgb = std::max(rgb, static_cast<unsigned>(
                std::abs(static_cast<int>(a.rgba[i + c]) - static_cast<int>(b.rgba[i + c]))));
        if (rgb != 0) ++out.pixels;
        out.maxChannel = std::max(out.maxChannel, rgb);
    }
    return out;
}

void savePixels(const fs::path& output, const char* filename, const Sample& sample)
{
    std::ofstream data(output / filename, std::ios::binary);
    data.write(reinterpret_cast<const char*>(sample.rgba.data()), static_cast<std::streamsize>(sample.rgba.size()));
    data.close();
    require(bool(data), "Save exact QA color readback");
}

unsigned debugWarningsAndErrors(ID3D12Device& dev)
{
    Com<ID3D12InfoQueue> info;
    expectHr(dev.QueryInterface(IID_PPV_ARGS(&info)), "Read actual D3D12 Debug Layer queue");
    unsigned unexpected = 0;
    for (UINT64 i = 0; i < info->GetNumStoredMessages(); ++i)
    {
        SIZE_T bytes = 0;
        expectHr(info->GetMessage(i, nullptr, &bytes), "Read Debug Layer message size");
        std::vector<std::uint8_t> storage(bytes);
        auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        expectHr(info->GetMessage(i, message, &bytes), "Read Debug Layer message");
        if (message->Severity <= D3D12_MESSAGE_SEVERITY_WARNING)
        {
            std::cerr << "D3D12 debug " << message->ID << ": " << message->pDescription << '\n';
            ++unexpected;
        }
    }
    return unexpected;
}

void writeSample(std::ostream& out, const Sample& sample)
{
    out << "{\"applications\":" << sample.applications << ",\"psInvocations\":" << sample.psInvocations
        << ",\"gpuMs\":" << sample.gpuMs << '}';
}

void writeSamples(std::ostream& out, const std::vector<Sample>& samples)
{
    out << '[';
    for (std::size_t i = 0; i < samples.size(); ++i)
    {
        if (i != 0) out << ',';
        writeSample(out, samples[i]);
    }
    out << ']';
}

int run(bool debug, const fs::path& output)
{
    Com<ID3D12Debug> layer;
    if (debug)
    {
        if (FAILED(::D3D12GetDebugInterface(IID_PPV_ARGS(&layer))) || !layer)
        {
            std::cerr << "D3D12 Debug Layer unavailable\n";
            return 77;
        }
        layer->EnableDebugLayer();
    }
    Com<IDXGIFactory6> factory;
    expectHr(::CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "Create DXGI factory");
    Com<IDXGIAdapter1> adapter;
    Com<ID3D12Device> device;
    DXGI_ADAPTER_DESC1 adapterDesc{};
    D3D12_FEATURE_DATA_D3D12_OPTIONS6 options{};
    for (UINT index = 0; ; ++index)
    {
        const HRESULT found = factory->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
            IID_PPV_ARGS(&adapter));
        if (found == DXGI_ERROR_NOT_FOUND) break;
        expectHr(found, "Enumerate high-performance DXGI adapter");
        expectHr(adapter->GetDesc1(&adapterDesc), "Read adapter identity");
        if ((adapterDesc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0 &&
            SUCCEEDED(::D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS6, &options, sizeof(options))) &&
            options.VariableShadingRateTier == D3D12_VARIABLE_SHADING_RATE_TIER_2 &&
            options.ShadingRateImageTileSize > 0)
            break;
        device.Reset();
        adapter.Reset();
    }
    if (!device)
    {
        std::cerr << "No hardware D3D12 adapter exposes a Tier 2 shading-rate image\n";
        return 77;
    }
    const auto tile = options.ShadingRateImageTileSize;
    Probe probe(*device.Get());
    Surface base(*device.Get(), kBaseExtent);
    Surface resized(*device.Get(), kResizedExtent);
    const auto fineImage = probe.makeRateImage(kBaseExtent, tile, D3D12_SHADING_RATE_1X1);
    const auto coarseImage = probe.makeRateImage(kBaseExtent, tile, D3D12_SHADING_RATE_2X2);
    const auto resizedImage = probe.makeRateImage(kResizedExtent, tile, D3D12_SHADING_RATE_2X2);
    require(coarseImage.tiles * tile < kResizedExtent && resizedImage.tiles * tile >= kResizedExtent,
            "The old rate image cannot cover the real resized target");

    (void)probe.render(base, nullptr, tile, true, false, false);
    const auto absent = probe.render(base, nullptr, tile, true, true);
    const auto fine = probe.render(base, &fineImage, tile, true, true);
    const auto coarse = probe.render(base, &coarseImage, tile, true, true);
    const auto fineWorld = probe.render(base, &fineImage, tile, false, false);
    const auto coarseWorld = probe.render(base, &coarseImage, tile, false, false);
    require(absent.applications == 0 && fine.applications == 1 && coarse.applications == 1 &&
            fineWorld.applications == 1 && coarseWorld.applications == 1 &&
            absent.psInvocations == fine.psInvocations && absent.rgba == fine.rgba &&
            coarseWorld.psInvocations < fineWorld.psInvocations,
            "Tier 2 image is applied, and 2x2 lowers native opaque shader invocations");
    require(fine.psInvocations > fineWorld.psInvocations && coarse.psInvocations > coarseWorld.psInvocations &&
            fine.psInvocations - fineWorld.psInvocations == coarse.psInvocations - coarseWorld.psInvocations &&
            uiChecker(fine, kBaseExtent) == uiChecker(coarse, kBaseExtent),
            "Actual UI still shades at one-pixel rate after the coarse opaque draw");
    const auto baseDiff = compareRgb(fine, coarse);
    require(baseDiff.pixels > 0, "Coarse shading changes high-frequency world samples");

    std::vector<Sample> fineSamples, coarseSamples;
    for (unsigned i = 0; i < kPairedSamples; ++i)
    {
        if (i % 2u != 0)
            coarseSamples.push_back(probe.render(base, &coarseImage, tile, true, false));
        fineSamples.push_back(probe.render(base, &fineImage, tile, true, false));
        if (i % 2u == 0)
            coarseSamples.push_back(probe.render(base, &coarseImage, tile, true, false));
        require(fineSamples.back().applications == 1 && coarseSamples.back().applications == 1 &&
                fineSamples.back().psInvocations == fine.psInvocations &&
                coarseSamples.back().psInvocations == coarse.psInvocations,
                "Alternating timing pairs retain the same physical VRS and scene workload");
    }

    const auto resizedAbsent = probe.render(resized, nullptr, tile, true, true);
    const auto resizedStale = probe.render(resized, &coarseImage, tile, true, true);
    const auto resizedFresh = probe.render(resized, &resizedImage, tile, true, true);
    require(resizedAbsent.applications == 0 && resizedStale.applications == 0 &&
            resizedAbsent.psInvocations == resizedStale.psInvocations && resizedAbsent.rgba == resizedStale.rgba,
            "Undersized pre-resize VRS image falls back to the exact no-image result");
    require(resizedFresh.applications == 1 && resizedFresh.psInvocations < resizedStale.psInvocations &&
            uiChecker(resizedAbsent, kResizedExtent) == uiChecker(resizedFresh, kResizedExtent),
            "A fresh rate image restores coarse shading without coarsening UI after resize");
    const auto resizedDiff = compareRgb(resizedAbsent, resizedFresh);
    require(resizedDiff.pixels > 0, "Refreshed rate image changes world shading after resize");

    savePixels(output, "base-absent.rgba", absent);
    savePixels(output, "base-1x1.rgba", fine);
    savePixels(output, "base-2x2.rgba", coarse);
    savePixels(output, "resized-absent.rgba", resizedAbsent);
    savePixels(output, "resized-stale.rgba", resizedStale);
    savePixels(output, "resized-fresh.rgba", resizedFresh);
    const unsigned debugIssues = debug ? debugWarningsAndErrors(*device.Get()) : 0u;
    require(debugIssues == 0, "D3D12 Debug Layer observed zero warnings and errors");

    const auto luid = device->GetAdapterLuid();
    std::ofstream report(output / "component_report.json");
    report << std::setprecision(12) << "{\n"
           << "\"schema\":\"firedodo.vrs_tier2_component_capture.v1\","
           << "\"mode\":\"" << (debug ? "debug" : "retail") << "\","
           << "\"vendorId\":" << adapterDesc.VendorId << ",\"deviceId\":" << adapterDesc.DeviceId
           << ",\"adapterLuidHigh\":" << static_cast<UINT>(luid.HighPart) << ",\"adapterLuidLow\":" << luid.LowPart
           << ",\"vrsTier\":" << static_cast<unsigned>(options.VariableShadingRateTier) << ",\"tileSize\":" << tile
           << ",\"baseExtent\":" << kBaseExtent << ",\"resizedExtent\":" << kResizedExtent
           << ",\"debugWarningsErrors\":" << debugIssues << ",\"samples\":{";
    const std::array<std::pair<const char*, const Sample*>, 8> cases{{
        {"baseAbsent", &absent}, {"base1x1", &fine}, {"base2x2", &coarse},
        {"worldOnly1x1", &fineWorld}, {"worldOnly2x2", &coarseWorld},
        {"resizedAbsent", &resizedAbsent}, {"resizedStale", &resizedStale}, {"resizedFresh", &resizedFresh},
    }};
    for (std::size_t i = 0; i < cases.size(); ++i)
    {
        if (i != 0) report << ',';
        report << '"' << cases[i].first << "\":";
        writeSample(report, *cases[i].second);
    }
    report << "},\"timingPairs\":{\"1x1\":";
    writeSamples(report, fineSamples);
    report << ",\"2x2\":";
    writeSamples(report, coarseSamples);
    report << "},\"baseDifference\":{\"pixels\":" << baseDiff.pixels << ",\"maxChannel\":" << baseDiff.maxChannel
           << "},\"resizedDifference\":{\"pixels\":" << resizedDiff.pixels << ",\"maxChannel\":" << resizedDiff.maxChannel
           << "},\"uiInvocations\":" << fine.psInvocations - fineWorld.psInvocations << "}\n";
    report.close();
    require(bool(report), "Save hardware VRS proof report");
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    try
    {
        require(argc == 4 && (std::string(argv[1]) == "--retail" || std::string(argv[1]) == "--debug") &&
                std::string(argv[2]) == "--output-dir", "Use --retail or --debug with --output-dir");
        const fs::path output(argv[3]);
        require(!fs::exists(output) && fs::create_directories(output), "Create a fresh component proof directory");
        return run(std::string(argv[1]) == "--debug", output);
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
