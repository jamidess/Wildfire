// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Headless COPY -> DIRECT texture consumer. No viewer, NGX, shaders or PSOs.
// CPU waits are bounded test-oracle drains, never normal streaming operations.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include "../firedodo_native_copy_queue.h"
#include "../firedodo_render_backend.h"

namespace
{
using namespace firedodo_native;
template<class T> using Com = Microsoft::WRL::ComPtr<T>;
unsigned checks = 0;
void need(bool value, const char* message)
{
    ++checks;
    if (!value) throw std::runtime_error(message);
}
void ok(HRESULT hr, const char* message) { need(SUCCEEDED(hr), message); }
std::string quote(const std::string& text)
{
    std::ostringstream out;
    out << '"';
    for (unsigned char c : text)
    {
        if (c == '"' || c == '\\') out << '\\' << c;
        else if (c == '\n') out << "\\n";
        else if (c == '\r') out << "\\r";
        else if (c == '\t') out << "\\t";
        else if (c < 32) out << '?';
        else out << c;
    }
    out << '"';
    return out.str();
}
void writeNew(const std::filesystem::path& path, const std::string& text)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Report must be a new file");
    DWORD written = 0;
    const bool success = text.size() <= MAXDWORD && WriteFile(file, text.data(),
        static_cast<DWORD>(text.size()), &written, nullptr) && written == text.size();
    CloseHandle(file);
    if (!success) throw std::runtime_error("Report write failed");
}
bool waitFence(ID3D12Fence* fence, UINT64 value, DWORD timeout = 5000)
{
    const ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < timeout)
    {
        const UINT64 completed = fence->GetCompletedValue();
        if (completed == UINT64_MAX) return false;
        if (completed >= value) return true;
        Sleep(1);
    }
    return false;
}

struct Readback
{
    Com<ID3D12Resource> resource;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints;
    UINT64 bytes = 0;
};

// Keep every recorded/submitted DIRECT owner until an actual test-tail fence.
// On an unprovable failure the whole owner is retained to process exit.
class Fixture
{
    struct State
    {
        Com<ID3D12Device> device;
        Com<ID3D12InfoQueue> info;
        Com<ID3D12CommandQueue> direct;
        Com<ID3D12Fence> consumerFence, gate, drainFence;
        UINT64 drainValue = 0;
        bool needsDrain = false;
        std::vector<Com<ID3D12Resource>> resources;
        std::vector<Com<ID3D12CommandAllocator>> allocators;
        std::vector<Com<ID3D12GraphicsCommandList>> lists;
    };
    std::unique_ptr<State> state = std::make_unique<State>();
public:
    ~Fixture()
    {
        if (!state || !state->needsDrain) return;
        if (state->gate) state->gate->Signal(1);
        if (!drain()) (void)state.release();
    }
    ID3D12Device* device() const { return state->device.Get(); }
    ID3D12CommandQueue* direct() const { return state->direct.Get(); }
    ID3D12Fence* consumerFence() const { return state->consumerFence.Get(); }
    ID3D12InfoQueue* info() const { return state->info.Get(); }
    bool initialize(bool gpuValidation, std::string& adapterName)
    {
        Com<ID3D12Debug> debug;
        if (FAILED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) return false;
        debug->EnableDebugLayer();
        if (gpuValidation)
        {
            Com<ID3D12Debug1> validation;
            if (FAILED(debug.As(&validation))) return false;
            validation->SetEnableGPUBasedValidation(TRUE);
            validation->SetEnableSynchronizedCommandQueueValidation(TRUE);
        }
        Com<IDXGIFactory6> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
        for (UINT index = 0;; ++index)
        {
            Com<IDXGIAdapter1> adapter;
            const HRESULT found = factory->EnumAdapterByGpuPreference(index,
                DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter));
            if (found == DXGI_ERROR_NOT_FOUND) break;
            if (FAILED(found)) return false;
            DXGI_ADAPTER_DESC1 desc{};
            if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
            if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                IID_PPV_ARGS(&state->device))))
            {
                const int bytes = WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1,
                    nullptr, 0, nullptr, nullptr);
                if (bytes > 1)
                {
                    std::vector<char> text(static_cast<std::size_t>(bytes));
                    WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, text.data(), bytes, nullptr, nullptr);
                    adapterName = text.data();
                }
                break;
            }
        }
        if (!state->device || FAILED(state->device.As(&state->info))) return false;
        ok(state->info->SetMessageCountLimit(8192), "InfoQueue capacity");
        D3D12_COMMAND_QUEUE_DESC desc{};
        desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        ok(device()->CreateCommandQueue(&desc, IID_PPV_ARGS(&state->direct)), "DIRECT queue");
        ok(device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state->consumerFence)), "consumer fence");
        ok(device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state->gate)), "delay gate");
        ok(device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state->drainFence)), "test drain fence");
        need(direct()->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT, "DIRECT queue type");
        return true;
    }
    void blockConsumer()
    {
        state->needsDrain = true;
        ok(direct()->Wait(state->gate.Get(), 1), "queue delayed consumer");
    }
    void releaseConsumer() { ok(state->gate->Signal(1), "release test-only gate"); }
    bool drain()
    {
        if (!state->needsDrain) return true;
        if (!state->direct || !state->drainFence ||
            FAILED(direct()->Signal(state->drainFence.Get(), ++state->drainValue)) ||
            !waitFence(state->drainFence.Get(), state->drainValue)) return false;
        state->needsDrain = false;
        return true;
    }
    Readback copyTexture(ID3D12Resource* texture)
    {
        need(texture != nullptr, "readback source");
        const auto desc = texture->GetDesc();
        Readback out;
        out.footprints.resize(desc.MipLevels);
        device()->GetCopyableFootprints(&desc, 0, desc.MipLevels, 0,
            out.footprints.data(), nullptr, nullptr, &out.bytes);
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC buffer{};
        buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width = out.bytes;
        buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
        buffer.SampleDesc.Count = 1;
        buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ok(device()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&out.resource)), "readback allocation");
        Com<ID3D12CommandAllocator> allocator;
        Com<ID3D12GraphicsCommandList> list;
        ok(device()->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&allocator)), "consumer allocator");
        ok(device()->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(),
            nullptr, IID_PPV_ARGS(&list)), "consumer list");
        // This immutable read-only resource is COMMON after COPY completion;
        // COPY_SOURCE is implicitly promoted and decays at execution end.
        for (UINT level = 0; level < desc.MipLevels; ++level)
        {
            D3D12_TEXTURE_COPY_LOCATION from{}, to{};
            from.pResource = texture;
            from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            from.SubresourceIndex = level;
            to.pResource = out.resource.Get();
            to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            to.PlacedFootprint = out.footprints[level];
            list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        }
        ok(list->Close(), "close consumer list");
        state->resources.push_back(out.resource);
        state->allocators.push_back(allocator);
        state->lists.push_back(list);
        state->needsDrain = true;
        ID3D12CommandList* lists[] = {list.Get()};
        direct()->ExecuteCommandLists(1, lists);
        return out;
    }
    void checkPixels(const Readback& readback, const SkyTextureSnapshot& expected)
    {
        need(readback.footprints.size() == expected.mips.size(), "all mip footprints");
        void* memory = nullptr;
        D3D12_RANGE range{0, static_cast<SIZE_T>(readback.bytes)};
        ok(readback.resource->Map(0, &range, &memory), "map completed readback");
        bool same = true;
        const unsigned pixelBytes = expected.format == SkyTextureFormat::LinearRGBA32F ? 16u : 4u;
        for (std::size_t level = 0; level < expected.mips.size(); ++level)
        {
            const auto& mip = expected.mips[level];
            const auto& footprint = readback.footprints[level];
            for (unsigned y = 0; y < mip.height; ++y)
            {
                const auto* row = static_cast<const std::uint8_t*>(memory) + footprint.Offset +
                    static_cast<std::size_t>(y) * footprint.Footprint.RowPitch;
                same = same && std::memcmp(row, mip.bytes.data() +
                    static_cast<std::size_t>(y) * mip.width * pixelBytes,
                    static_cast<std::size_t>(mip.width) * pixelBytes) == 0;
            }
        }
        D3D12_RANGE empty{0, 0};
        readback.resource->Unmap(0, &empty);
        need(same, "byte-exact all-mip content after COPY -> DIRECT");
    }
};

SkyTextureSnapshot texture(std::uint64_t resource, std::uint64_t revision, std::uint8_t seed,
    SkyTextureFormat format = SkyTextureFormat::LinearRGBA8)
{
    SkyTextureSnapshot result;
    result.resource = resource;
    result.revision = revision;
    result.format = format;
    result.role = SkyTextureRole::Environment;
    result.filter = SkyTextureFilter::Trilinear;
    for (unsigned level = 0; level < 2; ++level)
    {
        SkyTextureMip mip;
        mip.width = level ? 1u : 3u;
        mip.height = level ? 1u : 2u;
        const unsigned bytes = format == SkyTextureFormat::LinearRGBA32F ? 16u : 4u;
        std::vector<std::uint8_t> data(static_cast<std::size_t>(mip.width) * mip.height * bytes);
        if (bytes == 16)
        {
            for (std::size_t pos = 0; pos < data.size(); pos += sizeof(float))
            {
                const float value = static_cast<float>(seed + level) / 255.f;
                std::memcpy(data.data() + pos, &value, sizeof(value));
            }
        }
        else
            for (std::size_t pos = 0; pos < data.size(); ++pos)
                data[pos] = static_cast<std::uint8_t>(seed + level + pos);
        mip.bytes = data;
        result.mips.push_back(std::move(mip));
    }
    need(result.validate() == SkyTextureCheck::Ready, "valid CPU snapshot");
    return result;
}
NativeCopyTextureView waitReady(NativeCopyQueue& queue, NativeCopyTextureTicket ticket)
{
    const ULONGLONG start = GetTickCount64();
    NativeCopyTextureView view;
    while (GetTickCount64() - start < 5000)
    {
        ok(queue.poll(), "poll copy completion");
        const HRESULT hr = queue.ready(ticket, view);
        if (hr == S_OK) return view;
        ok(hr, "ready pending rather than invalid");
        Sleep(1);
    }
    throw std::runtime_error("COPY completion deadline");
}
void waitClose(NativeCopyQueue& queue)
{
    const ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < 5000)
    {
        ok(queue.poll(), "poll before close");
        const HRESULT hr = queue.closeNonBlocking();
        if (hr == S_OK) return;
        ok(hr, "close pending");
        Sleep(1);
    }
    throw std::runtime_error("nonblocking close remained pending");
}

struct DebugSummary { unsigned expectedWrongAllocator = 0, warnings = 0; };
DebugSummary checkDebug(ID3D12InfoQueue* info, bool expectWrongAllocator)
{
    need(info->GetNumMessagesDiscardedByMessageCountLimit() == 0, "no discarded validation messages");
    DebugSummary summary;
    const UINT64 count = info->GetNumStoredMessages();
    for (UINT64 index = 0; index < count; ++index)
    {
        SIZE_T bytes = 0;
        ok(info->GetMessage(index, nullptr, &bytes), "validation message size");
        std::vector<std::uint8_t> storage(bytes);
        auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        ok(info->GetMessage(index, message, &bytes), "validation message");
        if (expectWrongAllocator && message->ID == D3D12_MESSAGE_ID_WRONG_COMMAND_ALLOCATOR_TYPE)
            ++summary.expectedWrongAllocator;
        else if (message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION ||
                 message->Severity == D3D12_MESSAGE_SEVERITY_ERROR)
            throw std::runtime_error(message->pDescription ? message->pDescription : "unexpected D3D12 error");
        if (message->Severity == D3D12_MESSAGE_SEVERITY_WARNING) ++summary.warnings;
    }
    if (expectWrongAllocator) need(summary.expectedWrongAllocator > 0, "expected wrong-allocator diagnostic");
    return summary;
}

void runCopyCases(Fixture& fixture, std::ostringstream& measurements)
{
    using namespace firedodo_render;
    NativeCopyQueueConfig config;
    config.deviceEpoch = 37;
    config.slotCount = 1;
    config.uploadBytes = 4096;
    config.destinationBytes = 1024 * 1024;
    config.maxVersions = 2;
    NativeCopyQueue queue;
    need(queue.create(fixture.device(), config) == S_OK, "create bounded COPY backend");
    need(queue.telemetry().actualCopyQueueType, "actual backend queue has COPY type");
    TimelineKey directKey;
    need(queue.registerConsumerTimeline(QueueKind::Direct, fixture.direct(), fixture.consumerFence(), directKey) == S_OK &&
        directKey.valid() && directKey.deviceEpoch == config.deviceEpoch,
        "bind exact DIRECT consumer timeline");
    TimelineKey rejectedKey;
    need(FAILED(queue.registerConsumerTimeline(QueueKind::Copy, fixture.direct(), fixture.consumerFence(), rejectedKey)) &&
        !rejectedKey.valid(), "reject COPY kind as consumer");
    need(FAILED(queue.registerConsumerTimeline(QueueKind::Compute, fixture.direct(), fixture.consumerFence(), rejectedKey)) &&
        !rejectedKey.valid(), "reject wrong actual queue kind");
    need(FAILED(queue.registerConsumerTimeline(QueueKind::Direct, fixture.direct(), fixture.consumerFence(), rejectedKey)) &&
        !rejectedKey.valid(), "reject duplicate physical consumer fence");

    const auto record = queue.backendRecord();
    BackendRegistry registry;
    need(registry.registerBackend(record) == RegistryCheck::Ready, "register actual hardware capabilities");
    CapabilityRequest request;
    request.requiredFeatures = AsyncTextureUpload | CompleteCpuMipChain;
    request.uploadBytes = 1024;
    request.texture = TextureRequest{TextureFormat::RGBA8Linear,
        CopyDestination | ShaderSample, 3, 2, 2};
    need(registry.query(record.key, request) == QueryResult::Supported, "portable frontend query supported");
    request.requiredFeatures |= AsyncGeometryUpload;
    need(registry.query(record.key, request) == QueryResult::UnsupportedFeature,
        "texture pilot does not overclaim geometry");
    request.requiredFeatures = GpuMipGeneration;
    need(registry.query(record.key, request) == QueryResult::UnsupportedFeature,
        "texture pilot does not overclaim GPU mip generation");
    request.requiredFeatures = AsyncTextureUpload;
    request.uploadBytes = 8192;
    need(registry.query(record.key, request) == QueryResult::LimitExceeded,
        "frontend sees bounded single-upload limit");
    need(!queue.supportsFormat(static_cast<SkyTextureFormat>(999)), "unsupported texture format");

    NativeCopyTextureTicket cancelled;
    need(queue.enqueueTexture(texture(100, 1, 3), cancelled) == S_OK, "stage cancellable CPU texture");
    NativeCopyTextureView view;
    need(queue.ready(cancelled, view) == S_FALSE, "unsubmitted copy is not published");
    need(queue.cancel(cancelled) == S_OK, "cancel before submit");
    need(queue.telemetry().queuedJobs == 0 && queue.telemetry().liveVersions == 0,
        "cancel returns bounded staging and destination");
    need(FAILED(queue.ready(cancelled, view)), "cancelled serial cannot alias reuse");

    auto original = texture(100, 2, 11);
    const auto expectedOriginal = original;
    NativeCopyTextureTicket first, newer;
    need(queue.enqueueTexture(original, first) == S_OK, "stage first immutable revision");
    original.mips[0].bytes[0] ^= 0xff; // Caller storage may die/change immediately after enqueue.
    need(queue.enqueueTexture(texture(100, 3, 99), newer) == S_FALSE && !newer.valid(),
        "full upload slot applies backpressure before more allocation");
    need(queue.submitPending(1) == S_OK, "submit actual COPY list");
    const auto firstView = waitReady(queue, first);
    need(firstView.copyCompletion.timeline == queue.copyTimeline() &&
        firstView.copyCompletion.timeline.kind == QueueKind::Copy &&
        firstView.copyCompletion.timeline.deviceEpoch == config.deviceEpoch,
        "published view carries typed COPY completion");
    auto stale = first;
    ++stale.deviceEpoch;
    need(FAILED(queue.ready(stale, view)), "reject stale texture epoch");

    NativeCopyConsumerLease unused;
    auto staleConsumer = directKey;
    ++staleConsumer.deviceEpoch;
    need(FAILED(queue.acquire(first, staleConsumer, unused, view)) && !unused.valid(),
        "reject stale consumer epoch before acquisition");
    need(queue.acquire(first, directKey, unused, view) == S_OK, "reserve consumer before execution");
    need(queue.cancel(unused) == S_OK && FAILED(queue.cancel(unused)), "cancel unexecuted lease exactly once");
    fixture.blockConsumer();
    NativeCopyConsumerLease held;
    need(queue.acquire(first, directKey, held, view) == S_OK, "hold revision N for delayed DIRECT reader");
    const auto oldReadback = fixture.copyTexture(view.texture);
    CompletionPoint firstConsumer;
    need(queue.seal(held, firstConsumer) == S_OK, "signal consumer completion after actual DIRECT use");
    need(firstConsumer.timeline == directKey, "consumer fence remains separate from COPY");

    const auto expectedNew = texture(100, 3, 99);
    need(queue.enqueueTexture(expectedNew, newer) == S_OK, "reuse COPY staging while DIRECT reader is blocked");
    need(queue.latestReady(100, view) == S_OK && view.ticket.serial == first.serial,
        "revision N stays ready while N+1 is staged");
    need(queue.submitPending(1) == S_OK, "submit newer immutable version");
    waitReady(queue, newer);
    need(queue.latestReady(100, view) == S_OK && view.ticket.serial == newer.serial,
        "publish N+1 after its COPY completion");
    need(fixture.consumerFence()->GetCompletedValue() < firstConsumer.value,
        "COPY completes independently of delayed DIRECT consumption");
    need(queue.telemetry().uploadBytesInUse == 0 && queue.telemetry().uploadSlotReuses >= 2,
        "upload slots retire on COPY rather than consumer fence");
    need(queue.retire(first) == S_FALSE, "old destination remains retained for DIRECT");
    NativeCopyTextureTicket overflow;
    need(queue.enqueueTexture(texture(100, 4, 27), overflow) == S_FALSE,
        "old retained destination enforces version budget");

    fixture.releaseConsumer();
    need(waitFence(fixture.consumerFence(), firstConsumer.value) && fixture.drain(),
        "bounded test drain of old consumer");
    fixture.checkPixels(oldReadback, expectedOriginal);
    ok(queue.poll(), "retire completed old destination");
    need(FAILED(queue.ready(first, view)), "retired old serial is invalid");

    std::vector<NativeCopyConsumerLease> reservations;
    for (unsigned i = 0; i < 32; ++i)
    {
        NativeCopyConsumerLease lease;
        const HRESULT hr = queue.acquire(newer, directKey, lease, view);
        if (hr == S_FALSE) break;
        need(hr == S_OK, "bounded consumer reservation");
        reservations.push_back(lease);
    }
    need(!reservations.empty() && reservations.size() < 32, "consumer lease count is bounded");
    for (const auto& lease : reservations) need(queue.cancel(lease) == S_OK, "release unexecuted consumer hold");

    NativeCopyConsumerLease newConsumer;
    need(queue.acquire(newer, directKey, newConsumer, view) == S_OK, "acquire newest revision");
    const auto newReadback = fixture.copyTexture(view.texture);
    CompletionPoint newPoint;
    need(queue.seal(newConsumer, newPoint) == S_OK, "seal newest consumer");
    need(waitFence(fixture.consumerFence(), newPoint.value) && fixture.drain(), "drain newest readback");
    fixture.checkPixels(newReadback, expectedNew);
    ok(queue.poll(), "observe newest reader");
    need(queue.retire(newer) == S_OK, "reclaim destination after every timeline is complete");

    unsigned formatOracles = 1;
    std::uint64_t revision = 4;
    for (auto format : {SkyTextureFormat::SRGBA8, SkyTextureFormat::LinearRGBA32F})
    {
        if (!queue.supportsFormat(format)) continue;
        const auto expected = texture(100, revision++, 51, format);
        NativeCopyTextureTicket ticket;
        need(queue.enqueueTexture(expected, ticket) == S_OK, "stage another supported pixel format");
        need(queue.submitPending(1) == S_OK, "submit format copy");
        waitReady(queue, ticket);
        NativeCopyConsumerLease lease;
        need(queue.acquire(ticket, directKey, lease, view) == S_OK, "acquire format revision");
        const auto readback = fixture.copyTexture(view.texture);
        CompletionPoint point;
        need(queue.seal(lease, point) == S_OK, "seal format consumer");
        need(waitFence(fixture.consumerFence(), point.value) && fixture.drain(), "drain format consumer");
        fixture.checkPixels(readback, expected);
        ok(queue.poll(), "observe format consumer");
        need(queue.retire(ticket) == S_OK, "retire format revision");
        ++formatOracles;
    }

    NativeCopyTextureTicket submittedCancel;
    need(queue.enqueueTexture(texture(100, revision++, 18), submittedCancel) == S_OK, "stage submitted cancellation");
    need(queue.submitPending(1) == S_OK, "submit before cancellation");
    need(queue.cancel(submittedCancel) == S_FALSE, "submitted cancellation retains until observed completion");
    const ULONGLONG cancelStart = GetTickCount64();
    while (queue.telemetry().liveVersions && GetTickCount64() - cancelStart < 5000)
    {
        ok(queue.poll(), "poll submitted cancellation");
        Sleep(1);
    }
    need(queue.telemetry().liveVersions == 0 && queue.telemetry().uploadBytesInUse == 0,
        "submitted cancellation reclaims only after COPY completes");
    const auto metrics = queue.telemetry();
    NativeCopyTextureTicket closeQueued;
    need(queue.enqueueTexture(texture(100, revision, 81), closeQueued) == S_OK, "stage before close");
    waitClose(queue);
    need(registry.unregisterBackend(record.key) == RegistryCheck::Ready, "unregister closed backend explicitly");
    need(registry.query(record.key, request) == QueryResult::NotRegistered, "no stale backend selection");

    NativeCopyQueue budget;
    auto limited = config;
    limited.destinationBytes = 1;
    need(budget.create(fixture.device(), limited) == S_OK, "create strict resident-byte budget");
    need(budget.enqueueTexture(texture(1, 1, 7), overflow) == E_OUTOFMEMORY,
        "reject destination larger than resident budget before allocation");
    need(budget.telemetry().liveVersions == 0, "failed admission publishes nothing");
    waitClose(budget);

    measurements << ",\"format_byte_oracles\":" << formatOracles
        << ",\"copy_submissions\":" << metrics.copySubmissions
        << ",\"copy_completions\":" << metrics.copyCompletions
        << ",\"upload_slot_reuses\":" << metrics.uploadSlotReuses
        << ",\"bounded_consumer_holds\":" << reservations.size()
        << ",\"independent_copy_direct_completion\":true"
        << ",\"old_and_new_revision_byte_oracles\":true"
        << ",\"normal_streaming_cpu_waits_added\":false";
}
}

int main(int argc, char** argv)
{
    std::filesystem::path output;
    bool gpuValidation = false;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--output" && i + 1 < argc) output = std::filesystem::u8path(argv[++i]);
        else if (arg == "--gpu-validation") gpuValidation = true;
        else { std::cerr << "Unknown or incomplete argument\n"; return 2; }
    }
    if (output.empty() || std::filesystem::exists(output) ||
        !std::filesystem::is_directory(output.parent_path())) return 2;
    std::string adapter, failure;
    std::string status = "FAIL";
    std::ostringstream measurements;
    int code = 1;
    try
    {
        Fixture fixture;
        if (!fixture.initialize(gpuValidation, adapter))
        {
            status = "NOT_RUN";
            failure = "Required hardware D3D12 adapter, debug layer, infoqueue or requested validation unavailable";
            code = 77;
        }
        else
        {
            runCopyCases(fixture, measurements);
            need(fixture.drain(), "final test DIRECT drain");
            checkDebug(fixture.info(), false);
            fixture.info()->ClearStoredMessages();
            Com<ID3D12CommandAllocator> wrong;
            Com<ID3D12GraphicsCommandList> invalid;
            ok(fixture.device()->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&wrong)), "negative-test allocator");
            const HRESULT rejected = fixture.device()->CreateCommandList(0,
                D3D12_COMMAND_LIST_TYPE_COPY, wrong.Get(), nullptr, IID_PPV_ARGS(&invalid));
            need(FAILED(rejected) && !invalid, "COPY must reject DIRECT allocator before execution");
            const auto negative = checkDebug(fixture.info(), true);
            measurements << ",\"expected_wrong_allocator_diagnostics\":" << negative.expectedWrongAllocator;
            status = "PASS";
            code = 0;
        }
    }
    catch (const std::exception& error) { failure = error.what(); }
    const std::string report = "{\"schema\":\"firedodo-f1-copy-queue-gpu-v1\",\"status\":" + quote(status) +
        ",\"adapter\":" + quote(adapter) + ",\"checks\":" + std::to_string(checks) +
        ",\"gpu_validation\":" + (gpuValidation ? "true" : "false") +
        ",\"failure\":" + quote(failure) +
        ",\"scope\":\"Headless immutable texture COPY/DIRECT byte oracle; no viewer, shader draw, performance or device-loss certification\"" +
        measurements.str() + "}\n";
    try { writeNew(output, report); }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
    std::cout << report;
    return code;
}
