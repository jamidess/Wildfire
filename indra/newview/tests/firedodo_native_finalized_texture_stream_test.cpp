// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual inbox -> dedicated finalized stream -> internal typed cache -> DIRECT oracle.
// No viewer, bridge activation, runtime package or unsafe GPU mutant.
#define main firedodo_mip_stream_reference_fixture_main
#include "firedodo_native_viewer_texture_test.cpp"
#undef main
#include "../firedodo_native_finalized_texture_stream.h"
#include <d3dcompiler.h>
#include <cmath>
#include <iomanip>

namespace
{
constexpr std::uint64_t streamEpoch = 8401;
constexpr double numericTolerance = 1e-5;
// Pure f64 integral and readback oracle copied verbatim from mip fixture SHA256
// f0ca4fa1b6d09408f1779c82058556a2fd5620157edfb24ea81e22eb35f9bc75.
struct RefLevel { unsigned width = 0, height = 0; std::vector<double> values; };
using Reference = std::vector<RefLevel>;

// Independent continuous prefix integral: the shader uses integer overlap taps.
// Each f64 rectangle integral needs four cumulative samples; no shader filter is copied.
Reference makeReference(const SkyTextureSnapshot& source)
{
    const auto& input = source.mips[0]; Reference result;
    RefLevel base; base.width = input.width; base.height = input.height;
    for (const auto b : input.bytes) base.values.push_back(static_cast<double>(b)/255.0);
    result.push_back(std::move(base));
    while (result.back().width > 1 || result.back().height > 1)
    {
        const auto& a = result.back(); const auto w = a.width, h = a.height;
        std::vector<double> prefix(std::size_t(w+1)*(h+1)*4, 0);
        const auto at = [w](unsigned x, unsigned y, unsigned c) { return (std::size_t(y)*(w+1)+x)*4+c; };
        for (unsigned y = 1; y <= h; ++y) for (unsigned x = 1; x <= w; ++x) for (unsigned c = 0; c < 4; ++c)
            prefix[at(x,y,c)] = a.values[(std::size_t(y-1)*w+x-1)*4+c] + prefix[at(x-1,y,c)] +
                prefix[at(x,y-1,c)] - prefix[at(x-1,y-1,c)];
        const auto integral = [&](double x, double y, unsigned c)
        {
            const auto ix = (std::min)(static_cast<unsigned>(std::floor(x)), w);
            const auto iy = (std::min)(static_cast<unsigned>(std::floor(y)), h);
            const double fx = ix < w ? x-ix : 0, fy = iy < h ? y-iy : 0;
            double value = prefix[at(ix,iy,c)];
            if (fx > 0) value += fx*(prefix[at(ix+1,iy,c)]-prefix[at(ix,iy,c)]);
            if (fy > 0) value += fy*(prefix[at(ix,iy+1,c)]-prefix[at(ix,iy,c)]);
            if (fx > 0 && fy > 0) value += fx*fy*a.values[(std::size_t(iy)*w+ix)*4+c];
            return value;
        };
        RefLevel b; b.width = w > 1 ? w/2 : 1; b.height = h > 1 ? h/2 : 1;
        b.values.resize(std::size_t(b.width)*b.height*4);
        for (unsigned y = 0; y < b.height; ++y) for (unsigned x = 0; x < b.width; ++x)
        {
            const double x0 = double(x)*w/b.width, x1 = double(x+1)*w/b.width;
            const double y0 = double(y)*h/b.height, y1 = double(y+1)*h/b.height;
            for (unsigned c = 0; c < 4; ++c)
                b.values[(std::size_t(y)*b.width+x)*4+c] =
                    (integral(x1,y1,c)-integral(x0,y1,c)-integral(x1,y0,c)+integral(x0,y0,c))/((x1-x0)*(y1-y0));
        }
        result.push_back(std::move(b));
    }
    return result;
}
std::uint64_t referencePixels(const Reference& ref)
{ std::uint64_t count = 0; for (const auto& l : ref) count += std::uint64_t(l.width)*l.height; return count; }
struct OracleResult { double error = 0; std::uint64_t channels = 0, endpoints = 0; std::string levels; };
OracleResult compareMips(const Readback& readback, const Reference& ref)
{
    need(readback.footprints.size() == ref.size(), "readback covers every actual subresource");
    for (std::size_t l = 0; l < ref.size(); ++l)
    {
        const auto& a = ref[l]; const auto& fp = readback.footprints[l];
        need(fp.Footprint.Width == a.width && fp.Footprint.Height == a.height &&
            fp.Footprint.Format == DXGI_FORMAT_R32G32B32A32_FLOAT && fp.Footprint.RowPitch >= a.width*16 &&
            fp.Offset + std::uint64_t(a.height-1)*fp.Footprint.RowPitch + std::uint64_t(a.width)*16 <= readback.bytes,
            "every expected mip read is inside its actual mapped footprint");
    }
    void* mapped = nullptr; const D3D12_RANGE range{0,static_cast<SIZE_T>(readback.bytes)};
    ok(readback.resource->Map(0, &range, &mapped), "map all mip footprints after DIRECT retirement");
    OracleResult out; bool valid = true, endpoints = true; std::ostringstream rows;
    for (std::size_t l = 0; l < ref.size(); ++l)
    {
        const auto& a = ref[l]; const auto& fp = readback.footprints[l]; double error = 0; std::uint64_t finite = 0;
        valid = valid && fp.Footprint.Width == a.width && fp.Footprint.Height == a.height &&
            fp.Footprint.Format == DXGI_FORMAT_R32G32B32A32_FLOAT;
        for (unsigned y = 0; y < a.height; ++y) for (unsigned x = 0; x < a.width; ++x) for (unsigned c = 0; c < 4; ++c)
        {
            float f = 0; std::memcpy(&f, static_cast<const std::uint8_t*>(mapped) + fp.Offset +
                y*fp.Footprint.RowPitch + x*16+c*4, 4);
            const double expected = a.values[(std::size_t(y)*a.width+x)*4+c];
            if (std::isfinite(f)) ++finite;
            const double e = std::abs(double(f)-expected); error = (std::max)(error,e);
            valid = valid && std::isfinite(f) && e <= numericTolerance;
            if (l == 0 && (expected == 0 || expected == 1))
            { const float exact = static_cast<float>(expected); ++out.endpoints; endpoints = endpoints && std::memcmp(&f,&exact,4) == 0; }
            ++out.channels;
        }
        if (l) rows << ',';
        rows << "{\"width\":" << a.width << ",\"height\":" << a.height << ",\"channels\":" << a.values.size()
            << ",\"finite_channels\":" << finite << ",\"max_abs_error\":" << std::setprecision(17) << error << '}';
        out.error = (std::max)(out.error,error);
    }
    const D3D12_RANGE none{0,0}; readback.resource->Unmap(0,&none);
    need(valid && out.channels == referencePixels(ref)*4, "all levels pixels channels match recursive f64 area oracle within1e-5");
    need(endpoints, "base conversion 0/255 endpoints retain exact float values");
    out.levels = rows.str(); return out;
}

struct SampleKeep
{
    Com<ID3D12Resource> output, readback;
    Com<ID3D12DescriptorHeap> views, sampler;
    Com<ID3D12RootSignature> root;
    Com<ID3D12PipelineState> pso;
    Com<ID3D12CommandAllocator> allocator;
    Com<ID3D12GraphicsCommandList> list;
    std::uint64_t pixels = 0;
};
struct StreamTestState
{
    Fixture fixture;
    ViewerTextureInbox inbox{ViewerTextureInboxLimits{2*1024*1024,1024*1024,16,32,512}};
    std::unique_ptr<NativeFinalizedTextureStream> stream;
    Com<ID3D12Fence> postGate, copyTail, postTail;
    UINT64 copyTailValue = 0, postTailValue = 0, directReserved = 0;
    std::vector<Readback> readbacks;
    std::vector<std::unique_ptr<SampleKeep>> samples;
    bool created = false;
    bool close() noexcept
    {
        if (!created) return true;
        if (!stream || FAILED(stream->failureReason())) return false; // Whole-state quarantine; no GPU work after latched failure.
        if ((postGate && FAILED(postGate->Signal(1))) || !fixture.releaseGateNoThrow() || !fixture.drain()) return false;
        auto* copy = stream->copyQueue(); auto* post = stream->postQueue();
        if (copy && (FAILED(copy->Signal(copyTail.Get(),++copyTailValue)) || !waitFence(copyTail.Get(),copyTailValue))) return false;
        if (post && (FAILED(post->Signal(postTail.Get(),++postTailValue)) || !waitFence(postTail.Get(),postTailValue))) return false;
        // This is the sole actual DIRECT scalar domain used by the component.
        // A failed-path reservation is fulfilled by a real queue tail after all possible uses.
        if (directReserved && (FAILED(fixture.direct()->Signal(fixture.consumerFence(),directReserved)) ||
            !waitFence(fixture.consumerFence(),directReserved))) return false;
        const auto actual = fixture.consumerFence()->GetCompletedValue();
        if (actual == UINT64_MAX || FAILED(stream->retire(actual))) return false;
        const auto start = GetTickCount64();
        for (;;)
        {
            const HRESULT hr = stream->closeNonBlocking();
            if (hr == S_OK) { created = false; stream.reset(); return true; }
            if (FAILED(hr) || GetTickCount64()-start >= 5000) return false;
            Sleep(1);
        }
    }
};
class StreamTestOwner
{
    std::unique_ptr<StreamTestState> state = std::make_unique<StreamTestState>();
public:
    StreamTestState& get() { return *state; }
    void quarantine() noexcept { (void)state.release(); }
    ~StreamTestOwner() { if (state && !state->close()) (void)state.release(); }
};
SampleKeep& recordLinearSamples(StreamTestState& state, const NativeCachedTextureLease& lease, std::uint64_t pixels)
{
    state.samples.push_back(std::make_unique<SampleKeep>()); auto& p = *state.samples.back(); auto* device = state.fixture.device();
    p.pixels = pixels*2;
    const char hlsl[] = "Texture2D<float4> image:register(t0);SamplerState sampleState:register(s0);"
        "RWStructuredBuffer<float4> output:register(u0);cbuffer Bounds:register(b0){uint capacity;}"
        "[numthreads(64,1,1)]void main(uint3 id:SV_DispatchThreadID){if(id.x>=capacity)return;"
        "uint w,h,levels;image.GetDimensions(0,w,h,levels);uint count=w*h;uint i=id.x%count;"
        "float2 uv=(float2(i%w,i/w)+.5)/float2(w,h);"
        "output[id.x]=image.SampleLevel(sampleState,uv,id.x<count?0:levels+3);}";
    Com<ID3DBlob> shader, errors, signature;
    const HRESULT hr = D3DCompile(hlsl,sizeof(hlsl)-1,"actual-cache-mip-sampler",nullptr,nullptr,"main","cs_5_0",
        D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_WARNINGS_ARE_ERRORS,0,&shader,&errors);
    if (FAILED(hr)) throw std::runtime_error(errors ? static_cast<const char*>(errors->GetBufferPointer()) : "mip probe shader compile");
    D3D12_DESCRIPTOR_RANGE ranges[2]{};
    ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; ranges[0].NumDescriptors = 1;
    ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER; ranges[1].NumDescriptors = 1;
    D3D12_ROOT_PARAMETER params[4]{};
    for (unsigned i = 0; i < 2; ++i) { params[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[i].DescriptorTable.NumDescriptorRanges = 1; params[i].DescriptorTable.pDescriptorRanges = &ranges[i]; }
    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; params[3].Constants.Num32BitValues = 1;
    D3D12_ROOT_SIGNATURE_DESC root{}; root.NumParameters = 4; root.pParameters = params;
    ok(D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&signature,&errors),"real sampler root serialize");
    ok(device->CreateRootSignature(0,signature->GetBufferPointer(),signature->GetBufferSize(),IID_PPV_ARGS(&p.root)),"real sampler root");
    D3D12_COMPUTE_PIPELINE_STATE_DESC ps{}; ps.pRootSignature = p.root.Get(); ps.CS = {shader->GetBufferPointer(),shader->GetBufferSize()};
    ok(device->CreateComputePipelineState(&ps,IID_PPV_ARGS(&p.pso)),"real resident mip sampler PSO");
    D3D12_DESCRIPTOR_HEAP_DESC hd{}; hd.NumDescriptors = 1; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    ok(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&p.views)),"resident mip SRV descriptor");
    device->CreateShaderResourceView(lease.texture,&lease.srv,p.views->GetCPUDescriptorHandleForHeapStart());
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
    ok(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&p.sampler)),"actual cache sampler heap");
    device->CreateSampler(&lease.sampler,p.sampler->GetCPUDescriptorHandleForHeapStart());
    D3D12_RESOURCE_DESC buffer{}; buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width = p.pixels*16;
    buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1; buffer.SampleDesc.Count = 1;
    buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; buffer.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    ok(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&p.output)),"sample result DEFAULT");
    heap.Type = D3D12_HEAP_TYPE_READBACK; buffer.Flags = D3D12_RESOURCE_FLAG_NONE;
    ok(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&p.readback)),"sample result readback");
    ok(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&p.allocator)),"sample DIRECT allocator");
    ok(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,p.allocator.Get(),p.pso.Get(),IID_PPV_ARGS(&p.list)),"sample DIRECT list");
    texture_finalizer_detail::transition(p.list.Get(),lease.texture,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    texture_finalizer_detail::transition(p.list.Get(),p.output.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    ID3D12DescriptorHeap* heaps[]{p.views.Get(),p.sampler.Get()}; p.list->SetDescriptorHeaps(2,heaps);
    p.list->SetComputeRootSignature(p.root.Get()); p.list->SetComputeRootDescriptorTable(0,p.views->GetGPUDescriptorHandleForHeapStart());
    p.list->SetComputeRootDescriptorTable(1,p.sampler->GetGPUDescriptorHandleForHeapStart());
    p.list->SetComputeRootUnorderedAccessView(2,p.output->GetGPUVirtualAddress());
    p.list->SetComputeRoot32BitConstant(3,static_cast<UINT>(p.pixels),0);
    p.list->Dispatch(static_cast<UINT>((p.pixels+63)/64),1,1);
    texture_finalizer_detail::transition(p.list.Get(),lease.texture,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON);
    texture_finalizer_detail::transition(p.list.Get(),p.output.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
    p.list->CopyBufferRegion(p.readback.Get(),0,p.output.Get(),0,p.pixels*16); ok(p.list->Close(),"close sampler list");
    ID3D12CommandList* lists[]{p.list.Get()}; state.fixture.markExternalExecutionPossible();
    state.fixture.direct()->ExecuteCommandLists(1,lists); return p;
}

double compareLinearSamples(const SampleKeep& read, const Reference& reference)
{
    const auto& base = reference.front();
    need(read.pixels == std::uint64_t(base.width)*base.height*2,"Linear probe covers every base center twice");
    void* mapped = nullptr; const D3D12_RANGE range{0,static_cast<SIZE_T>(read.pixels*16)};
    ok(read.readback->Map(0,&range,&mapped),"map actual Linear samples after DIRECT completion");
    bool valid = true; double error = 0;
    for (std::uint64_t sample = 0; sample < read.pixels; ++sample) for (unsigned c = 0; c < 4; ++c)
    {
        float value = 0; std::memcpy(&value,static_cast<const std::uint8_t*>(mapped)+(sample*4+c)*4,4);
        const double expected = base.values[static_cast<std::size_t>(sample%(read.pixels/2))*4+c];
        const double difference = std::abs(double(value)-expected); error = (std::max)(error,difference);
        valid = valid && std::isfinite(value) && difference <= numericTolerance;
    }
    const D3D12_RANGE none{0,0}; read.readback->Unmap(0,&none);
    need(valid,"actual preserved Linear sampler clamps LOD0 and above-final LOD to base image"); return error;
}
NativeFinalizedTextureStreamConfig streamConfig()
{
    NativeFinalizedTextureStreamConfig config;
    config.maxEntries = 2; config.cpuBytes = 1024*1024;
    config.finalizer.sourceCopy.slotCount = 2; config.finalizer.sourceCopy.uploadBytes = 1024*1024;
    config.finalizer.sourceCopy.destinationBytes = 4*1024*1024; config.finalizer.sourceCopy.maxVersions = 4;
    config.finalizer.maxJobs = 2; config.finalizer.maxLiveOutputs = 4; config.finalizer.maxOutputBytes = 8*1024*1024;
    config.cacheBudget.maxEntries = 2; config.cacheBudget.maxResidentBytes = 8*1024*1024;
    config.cacheBudget.maxStagingBytes = 4096; return config;
}
void startStream(StreamTestState& state, const NativeFinalizedTextureStreamConfig& config = streamConfig())
{
    need(!state.created,"previous stream explicitly closed before a new family");
    state.inbox.configure(true,streamEpoch); state.stream = std::make_unique<NativeFinalizedTextureStream>();
    need(state.stream->create(state.fixture.device(),streamEpoch,state.inbox,config) == S_OK,"dedicated inbox has actual finalized-stream owner");
    state.created = true;
    ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.postGate)),"fresh external post gate");
    ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.copyTail)),"fresh test COPY tail");
    ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.postTail)),"fresh test COMPUTE tail");
    state.copyTailValue = state.postTailValue = 0;
    need(state.stream->pump(1,0,0,0) == S_OK,"consume initial inbox reset without admission");
}
SkyTextureSnapshot offer(StreamTestState& state, std::uint64_t resource, unsigned seed = 1)
{
    SkyTextureSnapshot expected; expected.resource = resource; expected.format = SkyTextureFormat::LinearRGBA8;
    expected.filter = SkyTextureFilter::Linear; expected.lastMip = 0;
    SkyTextureMip mip; mip.width = 11; mip.height = 7; mip.bytes.resize(11*7*4);
    for (unsigned y = 0; y < 7; ++y) for (unsigned x = 0; x < 11; ++x)
    {
        auto* pixel = mip.bytes.data()+(y*11+x)*4;
        pixel[0] = static_cast<std::uint8_t>((x*17+y*83+seed*31)%256);
        pixel[1] = static_cast<std::uint8_t>((x*127+y*157+seed*71)%256);
        pixel[2] = static_cast<std::uint8_t>((x*231+y*17+seed*23)%256);
        pixel[3] = static_cast<std::uint8_t>(((x+y+seed)%2) ? 0 : 255);
    }
    expected.mips.push_back(std::move(mip)); std::vector<std::uint8_t> raw(expected.mips[0].bytes.data(),expected.mips[0].bytes.data()+expected.mips[0].bytes.size());
    auto prepared = state.inbox.prepareRaw(resource,raw.data(),raw.size(),11,7,4);
    need(bool(prepared),"real inbox prepares independently owned immutable RGBA8 source"); expected.revision = prepared.revision();
    std::fill(raw.begin(),raw.end(),std::uint8_t{0});
    need(state.inbox.publish(std::move(prepared)),"publish real prepared inbox event after source mutation"); return expected;
}
NativeCachedTextureLease waitAcquire(StreamTestState& state, std::uint64_t resource, std::uint64_t revision)
{
    const auto reservation = ++state.directReserved; const auto start = GetTickCount64();
    NativeCachedTextureLease lease;
    for (;;)
    {
        const HRESULT pump = state.stream->pump(2,1,1,1024*1024);
        const HRESULT acquired = SUCCEEDED(pump) ? state.stream->acquire(resource,streamEpoch,reservation,lease) : pump;
        if (acquired == S_OK && lease.version == revision) break;
        if (FAILED(pump) || (acquired != E_PENDING && acquired != S_OK && acquired != S_FALSE) || GetTickCount64()-start >= 5000)
            throw std::runtime_error("latest finalized stream acquisition timeout or failure");
        Sleep(1);
    }
    need(lease.valid() && lease.resourceId == resource && lease.version == revision,"only actual completed latest version becomes borrowed resident lease");
    need(lease.texture->GetDesc().Format == DXGI_FORMAT_R32G32B32A32_FLOAT && lease.srv.Texture2D.MipLevels == 4 &&
        lease.sampler.MaxLOD == 0 && !lease.pendingUpload,"full generated chain preserves inbox Linear sampler and GPU-only residency"); return lease;
}
void finishDirect(StreamTestState& state)
{
    ok(state.fixture.direct()->Signal(state.fixture.consumerFence(),state.directReserved),"actual sole-domain DIRECT queue signals reserved consumer tail");
    need(waitFence(state.fixture.consumerFence(),state.directReserved) && state.fixture.drain(),"actual DIRECT completion before retirement/oracle mapping");
    const auto observed = state.fixture.consumerFence()->GetCompletedValue();
    need(observed != UINT64_MAX && observed >= state.directReserved && state.stream->retire(observed) == S_OK,"stream retirement uses actual observed DIRECT scalar only");
}
void waitPostSubmissions(StreamTestState& state, std::uint64_t minimum)
{
    const auto start = GetTickCount64();
    for (;;)
    {
        const HRESULT hr = state.stream->pump(2,1,1,1024*1024);
        if (FAILED(hr) || GetTickCount64()-start >= 5000) throw std::runtime_error("stream post submission timeout");
        if (state.stream->telemetry().finalizer.postSubmissions >= minimum) break;
        Sleep(1);
    }
    need(state.stream->telemetry().finalizer.postSubmissions >= minimum,"real post Execute was submitted behind external test gate");
}
void releasePost(StreamTestState& state)
{
    ok(state.postGate->Signal(1),"release external test post gate");
    ok(state.stream->postQueue()->Signal(state.postTail.Get(),++state.postTailValue),"separate actual COMPUTE test tail");
    need(waitFence(state.postTail.Get(),state.postTailValue),"observe actual submitted post work without signaling producer fence externally");
}
std::string immutableAndPoll(StreamTestState& state)
{
    auto invalidConfig = streamConfig(); invalidConfig.finalizer.maxLiveOutputs = invalidConfig.maxEntries;
    NativeFinalizedTextureStream invalid;
    need(invalid.create(state.fixture.device(),streamEpoch,state.inbox,invalidConfig) == E_INVALIDARG,"configuration requires replacement output headroom beyond resident entries");
    startStream(state); const auto resource = ViewerTextureInbox::allocateResourceToken(); const auto source = offer(state,resource);
    const auto before = state.stream->telemetry();
    for (unsigned n = 0; n < 3; ++n) need(state.stream->pump(0,0,0,0) == S_OK,"zero-budget pump is healthy poll only");
    const auto polled = state.stream->telemetry();
    need(polled.acceptedUpdates == before.acceptedUpdates && polled.finalizer.copy.copySubmissions == before.finalizer.copy.copySubmissions &&
        polled.finalizer.postSubmissions == before.finalizer.postSubmissions && state.inbox.telemetry().queued == 1,"poll-only neither consumes inbox nor executes COPY or COMPUTE");
    const auto start = GetTickCount64();
    while (!state.stream->telemetry().completedUnpublished)
    { if (FAILED(state.stream->pump(2,1,1,1024*1024)) || GetTickCount64()-start >= 5000) throw std::runtime_error("initial candidate completion timeout"); Sleep(1); }
    NativeCachedTextureLease invalidLease;
    need(state.stream->acquire(resource,streamEpoch,0,invalidLease) == E_INVALIDARG && !invalidLease.valid() && state.stream->telemetry().published == 0,
        "zero DIRECT reservation rejects without importing completed candidate");
    const auto lease = waitAcquire(state,resource,source.revision); const auto ref = makeReference(source);
    state.readbacks.push_back(state.fixture.copyTexture(lease.texture)); auto& sampled = recordLinearSamples(state,lease,11*7);
    finishDirect(state); const auto numeric = compareMips(state.readbacks.back(),ref); const auto samplerError = compareLinearSamples(sampled,ref);
    need(state.stream->acquire(resource,streamEpoch,state.directReserved,invalidLease) == E_INVALIDARG && !invalidLease.valid(),
        "already actually retired DIRECT reservation cannot create a new borrowed lease");
    const auto ready = state.stream->lookup(resource,streamEpoch); const auto completed = state.stream->telemetry();
    need(ready.reason == TextureCopyMiss::Ready && ready.publishedRevision == source.revision && !ready.pendingRevision,"ready lookup reports only actually imported publication");
    for (unsigned n = 0; n < 3; ++n) { (void)state.stream->lookup(resource,streamEpoch); need(state.stream->pump(0,0,0,0) == S_OK,"repeated demand remains poll-only"); }
    const auto repeated = state.stream->telemetry();
    need(repeated.finalizer.copy.copySubmissions == completed.finalizer.copy.copySubmissions && repeated.finalizer.postSubmissions == completed.finalizer.postSubmissions,
        "repeated demand for published immutable version never reuploads or redispatches");
    need(state.close(),"immutable/sampler family closes before diagnostics");
    std::ostringstream row; row << std::setprecision(17) << "{\"name\":\"immutable_poll_linear_sampling\",\"completed\":true,\"all_mip_channels\":" << numeric.channels
        << ",\"base_sample_channels\":" << sampled.pixels*4 << ",\"max_abs_error\":" << numeric.error << ",\"sample_max_abs_error\":" << samplerError
        << ",\"preserved_linear_max_lod\":0,\"no_duplicate_submission\":true}"; return row.str();
}
std::string pendingAndHeadroom(StreamTestState& state)
{
    startStream(state); const auto a = ViewerTextureInbox::allocateResourceToken(), b = ViewerTextureInbox::allocateResourceToken();
    const auto first = offer(state,a,2); const auto oldLease = waitAcquire(state,a,first.revision);
    const auto other = offer(state,b,3); (void)waitAcquire(state,b,other.revision);
    need(state.stream->telemetry().published == 2,"configured cache is full with two useful resident entries");
    state.fixture.blockConsumer(2); state.readbacks.push_back(state.fixture.copyTexture(oldLease.texture)); const auto oldRead = state.readbacks.size()-1;
    ok(state.stream->postQueue()->Wait(state.postGate.Get(),1),"test gate holds only superseding post work");
    const auto submits = state.stream->telemetry().finalizer.postSubmissions; const auto next = offer(state,a,4); waitPostSubmissions(state,submits+1);
    const auto waiting = state.stream->lookup(a,streamEpoch); NativeCachedTextureLease preserved;
    need(waiting.reason == TextureCopyMiss::Ready && waiting.publishedRevision == first.revision && waiting.pendingRevision == next.revision &&
        state.stream->acquire(a,streamEpoch,++state.directReserved,preserved) == S_OK && preserved.version == first.revision,"COPY complete but post pending preserves published N and its lease");
    need(state.stream->telemetry().finalizer.liveOutputs >= 3,"full resident cache retains admission headroom for in-flight replacement");
    releasePost(state); const auto latest = waitAcquire(state,a,next.revision);
    state.readbacks.push_back(state.fixture.copyTexture(latest.texture)); const auto newRead = state.readbacks.size()-1;
    need(state.fixture.consumerFence()->GetCompletedValue() < state.directReserved && state.stream->telemetry().finalizer.liveOutputs >= 3,"new publication retains N allocation while actual DIRECT use remains blocked");
    state.fixture.releaseConsumer(); finishDirect(state);
    const auto oldResult = compareMips(state.readbacks[oldRead],makeReference(first)), newResult = compareMips(state.readbacks[newRead],makeReference(next));
    need(state.stream->telemetry().finalizer.liveOutputs == 2 && state.stream->lookup(b,streamEpoch).publishedRevision == other.revision,"actual retirement releases superseded N while unrelated full-cache entry stays published");
    need(state.close(),"full-cache pending replacement family closes");
    std::ostringstream row; row << "{\"name\":\"pending_preserves_n_full_cache_headroom\",\"completed\":true,\"all_mip_channels\":" << oldResult.channels+newResult.channels
        << ",\"cache_entries\":2,\"old_held_until_direct\":true,\"replacement_admitted\":true}"; return row.str();
}
std::string coalescedCancellation(StreamTestState& state)
{
    startStream(state); const auto resource = ViewerTextureInbox::allocateResourceToken();
    ok(state.stream->postQueue()->Wait(state.postGate.Get(),1),"external gate holds first revision's post");
    const auto first = offer(state,resource,5); waitPostSubmissions(state,1);
    const auto second = offer(state,resource,6); need(state.stream->pump(1,1,0,1024*1024) == S_OK,"consume superseding event and cancel old post publication intent");
    const auto latest = offer(state,resource,7); need(state.stream->pump(1,1,0,1024*1024) == S_OK,"coalesce another revision under retained cancelled work");
    const auto pending = state.stream->lookup(resource,streamEpoch);
    need(pending.reason != TextureCopyMiss::Ready && pending.pendingRevision == latest.revision && first.revision < second.revision && second.revision < latest.revision,"coalesced demand exposes latest revision without stale publication");
    releasePost(state); const auto lease = waitAcquire(state,resource,latest.revision);
    state.readbacks.push_back(state.fixture.copyTexture(lease.texture)); finishDirect(state); const auto numeric = compareMips(state.readbacks.back(),makeReference(latest));
    const auto cancelled = state.stream->telemetry();
    need(cancelled.coalescedUpdates >= 2 && cancelled.finalizer.cancelledAfterPost >= 1 && cancelled.publishedUpdates == 1 &&
        state.stream->lookup(resource,streamEpoch).publishedRevision == latest.revision,"cancelled executed revision never resurrects after completion");
    const auto completedCandidate = offer(state,resource,16); const auto candidateStart = GetTickCount64();
    while (!state.stream->telemetry().completedUnpublished)
    { if (FAILED(state.stream->pump(2,1,1,1024*1024)) || GetTickCount64()-candidateStart >= 5000) throw std::runtime_error("completed candidate gate timeout"); Sleep(1); }
    const auto queuedNewer = offer(state,resource,17); NativeCachedTextureLease olderPublished;
    need(state.stream->acquire(resource,streamEpoch,++state.directReserved,olderPublished) == S_OK && olderPublished.version == latest.revision &&
        state.stream->lookup(resource,streamEpoch).pendingRevision == queuedNewer.revision && queuedNewer.revision > completedCandidate.revision,
        "newer queued inbox revision prevents importing older completed candidate before event pop");
    const auto newestLease = waitAcquire(state,resource,queuedNewer.revision);
    state.readbacks.push_back(state.fixture.copyTexture(newestLease.texture)); finishDirect(state);
    const auto newestNumeric = compareMips(state.readbacks.back(),makeReference(queuedNewer)); const auto final = state.stream->telemetry();
    need(final.publishedUpdates == 2,"only latest revision publishes after completed-candidate cancellation");
    need(state.close(),"coalescing/cancellation family closes");
    std::ostringstream row; row << "{\"name\":\"coalesced_revision_cancellation\",\"completed\":true,\"coalesced_updates\":" << final.coalescedUpdates
        << ",\"cancelled_after_post\":" << final.finalizer.cancelledAfterPost << ",\"published_updates\":" << final.publishedUpdates
        << ",\"all_mip_channels\":" << numeric.channels+newestNumeric.channels << ",\"completed_candidate_skipped_before_newer_event\":true}"; return row.str();
}
std::string budgetPreservesN(StreamTestState& state)
{
    auto config = streamConfig(); D3D12_RESOURCE_DESC description{}; description.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    description.Width = 11; description.Height = 7; description.DepthOrArraySize = 1; description.MipLevels = 4;
    description.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; description.SampleDesc.Count = 1; description.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    const auto allocation = state.fixture.device()->GetResourceAllocationInfo(0,1,&description).SizeInBytes;
    need(allocation >= 4096 && allocation != UINT64_MAX,"tight budget is measured from actual full-chain allocation"); config.cacheBudget.maxResidentBytes = allocation;
    startStream(state,config); const auto resource = ViewerTextureInbox::allocateResourceToken(); const auto first = offer(state,resource,8);
    (void)waitAcquire(state,resource,first.revision); const auto next = offer(state,resource,9); const auto start = GetTickCount64();
    while (!state.stream->telemetry().completedUnpublished)
    { if (FAILED(state.stream->pump(2,1,1,1024*1024)) || GetTickCount64()-start >= 5000) throw std::runtime_error("budget candidate completion timeout"); Sleep(1); }
    NativeCachedTextureLease fallback; const auto before = state.stream->telemetry();
    need(state.stream->acquire(resource,streamEpoch,++state.directReserved,fallback) == S_OK && fallback.version == first.revision,"failed NEW cache import returns usable N without destructive switch");
    const auto after = state.stream->telemetry(); const auto lookup = state.stream->lookup(resource,streamEpoch);
    need(after.importBudgetRetries > before.importBudgetRetries && lookup.publishedRevision == first.revision && lookup.pendingRevision == next.revision &&
        after.finalizer.outputBytes == 2*allocation && after.finalizer.liveOutputs == 2,"budget pressure retains completed unpublished N+1 and charged published N exactly");
    state.readbacks.push_back(state.fixture.copyTexture(fallback.texture)); finishDirect(state); const auto numeric = compareMips(state.readbacks.back(),makeReference(first));
    for (unsigned n = 0; n < 3; ++n) need(state.stream->pump(0,0,0,0) == S_OK,"budget backpressure supports observation-only pump");
    const auto polled = state.stream->telemetry();
    need(polled.finalizer.copy.copySubmissions == after.finalizer.copy.copySubmissions && polled.finalizer.postSubmissions == after.finalizer.postSubmissions,"completed candidate retries never duplicate producer work");
    need(state.close(),"budget pressure family closes");
    std::ostringstream row; row << "{\"name\":\"budget_preserves_published_n\",\"completed\":true,\"allocation_bytes\":" << allocation
        << ",\"charged_old_and_new\":" << after.finalizer.outputBytes << ",\"import_budget_retries\":" << after.importBudgetRetries
        << ",\"all_mip_channels\":" << numeric.channels << '}'; return row.str();
}
std::string removeResetRetention(StreamTestState& state)
{
    startStream(state); const auto resource = ViewerTextureInbox::allocateResourceToken(); const auto first = offer(state,resource,10);
    const auto oldLease = waitAcquire(state,resource,first.revision); state.fixture.blockConsumer(3);
    state.readbacks.push_back(state.fixture.copyTexture(oldLease.texture)); const auto oldRead = state.readbacks.size()-1;
    ok(state.stream->postQueue()->Wait(state.postGate.Get(),1),"hold superseding work before removal");
    const auto posts = state.stream->telemetry().finalizer.postSubmissions; (void)offer(state,resource,11); waitPostSubmissions(state,posts+1);
    state.inbox.remove(resource); NativeCachedTextureLease rejected;
    need(state.stream->lookup(resource,streamEpoch).reason == TextureCopyMiss::Removed &&
        state.stream->acquire(resource,streamEpoch,++state.directReserved,rejected) == S_FALSE && !rejected.valid(),"queued removal blocks new lookup and borrow before event consumption");
    need(state.stream->pump(1,1,1,1024*1024) == S_OK,"consume removal without reclaiming old DIRECT or pending post owners");
    const auto held = state.stream->telemetry().finalizer;
    need(held.liveOutputs >= 2 && held.outputBytes > 0,"remove retains both real old DIRECT owner and cancelled post output");
    const auto previousGeneration = state.stream->telemetry().generation;
    state.inbox.configure(false,streamEpoch); state.inbox.configure(true,streamEpoch);
    need(state.stream->lookup(resource,streamEpoch).reason == TextureCopyMiss::Removed && state.stream->telemetry().generation != previousGeneration &&
        state.stream->acquire(resource,streamEpoch,++state.directReserved,rejected) != S_OK && !rejected.valid(),"same-epoch generation reset immediately revokes old publication");
    need(state.stream->pump(1,0,0,0) == S_OK,"reset processed with admission disabled");
    const auto stagedA = offer(state,resource,12);
    need(state.stream->pump(1,0,0,0) == S_OK,"new generation stages one bounded payload while old DIRECT remains protected");
    const auto stagedB = offer(state,resource,13);
    need(state.stream->pump(1,0,0,0) == S_OK && state.stream->telemetry().cpuBytes == 11*7*4 &&
        state.stream->lookup(resource,streamEpoch).reason == TextureCopyMiss::Removed && stagedB.revision > stagedA.revision,
        "second same-generation staged update coalesces while older publication stays revoked");
    releasePost(state); state.fixture.releaseConsumer(); finishDirect(state);
    const auto numeric = compareMips(state.readbacks[oldRead],makeReference(first));
    need(state.stream->pump(0,0,0,0) == S_OK && state.stream->telemetry().published == 0 && state.stream->telemetry().finalizer.liveOutputs == 0 &&
        state.stream->telemetry().cpuBytes == 11*7*4,"old cancellation retires without dropping latest new-generation CPU payload");
    const auto stagedLease = waitAcquire(state,resource,stagedB.revision);
    state.readbacks.push_back(state.fixture.copyTexture(stagedLease.texture)); finishDirect(state);
    const auto stagedNumeric = compareMips(state.readbacks.back(),makeReference(stagedB));

    NativeCachedTextureLease heldAgain;
    need(state.stream->acquire(resource,streamEpoch,++state.directReserved,heldAgain) == S_OK,"borrow new-generation output for independent disable-before-observe ledger case");
    state.fixture.blockConsumer(4); state.readbacks.push_back(state.fixture.copyTexture(heldAgain.texture));
    state.inbox.configure(false,streamEpoch); state.inbox.configure(true,streamEpoch);
    (void)state.stream->lookup(resource,streamEpoch);
    need(state.stream->pump(1,0,0,0) == S_OK,"consume independent next reset while actual DIRECT remains blocked");
    (void)offer(state,resource,14);
    need(state.stream->pump(1,0,0,0) == S_OK && state.stream->telemetry().cpuBytes == 11*7*4,"stage charged CPU payload before disabling inbox");
    state.inbox.configure(false,streamEpoch); state.fixture.releaseConsumer();
    // finishDirect calls retire directly: no intervening lookup/pump observes disabled inbox.
    finishDirect(state);
    need(state.stream->telemetry().cpuBytes == 0 && state.stream->telemetry().pending == 0,"direct retire before disabled-inbox observation reclaims staged CPU charge exactly");
    state.inbox.configure(true,streamEpoch); need(state.stream->pump(1,0,0,0) == S_OK,"disabled generation can reset cleanly after CPU ledger release");
    const auto freshResource = ViewerTextureInbox::allocateResourceToken(); const auto fresh = offer(state,freshResource,15);
    const auto freshLease = waitAcquire(state,freshResource,fresh.revision);
    need(freshLease.resourceId != resource && state.stream->lookup(resource,streamEpoch).reason != TextureCopyMiss::Ready,"fresh generation supports a new lifetime while revoked old lifetime stays unavailable");
    need(state.close(),"remove/reset lifetime family closes");
    std::ostringstream row; row << "{\"name\":\"remove_reset_direct_retention\",\"completed\":true,\"held_outputs_before_retirement\":" << held.liveOutputs
        << ",\"all_mip_channels\":" << numeric.channels+stagedNumeric.channels << ",\"immediate_remove_gate\":true,\"immediate_generation_gate\":true,\"fresh_generation_works\":true,\"staged_latest_coalesced\":true,\"disabled_retire_cpu_ledger_zero\":true}"; return row.str();
}
std::string closePendingStream(StreamTestState& state)
{
    startStream(state); const auto resource = ViewerTextureInbox::allocateResourceToken();
    const auto first = offer(state,resource,13); (void)waitAcquire(state,resource,first.revision); finishDirect(state);
    need(state.stream->telemetry().maxDirectReservation > 0 &&
        state.stream->telemetry().completedDirectValue >= state.stream->telemetry().maxDirectReservation,"post-close regression begins after a real prior DIRECT reservation retired");
    ok(state.stream->postQueue()->Wait(state.postGate.Get(),1),"external gate blocks close-pending replacement post");
    const auto submitted = state.stream->telemetry().finalizer.postSubmissions;
    (void)offer(state,resource,14); waitPostSubmissions(state,submitted+1); const auto before = state.stream->telemetry().finalizer;
    for (unsigned n = 0; n < 3; ++n) need(state.stream->closeNonBlocking() == S_FALSE,"repeated close remains pending after prior DIRECT retirement while post is blocked");
    NativeCachedTextureLease rejected;
    need(state.stream->lookup(resource,streamEpoch).reason == TextureCopyMiss::Closing &&
        state.stream->acquire(resource,streamEpoch,++state.directReserved,rejected) != S_OK && !rejected.valid(),"closing denies new borrowed publication");
    const auto held = state.stream->telemetry();
    // Published N may retire immediately; the pending post owner must remain charged.
    need(held.closing && !held.poisoned && held.finalizer.outputBytes > 0 && held.finalizer.outputBytes <= before.outputBytes &&
        held.finalizer.postCompletions < held.finalizer.postSubmissions,"close retries retain in-flight post allocation without poison");
    releasePost(state);
    ok(state.stream->copyQueue()->Signal(state.copyTail.Get(),++state.copyTailValue),"actual close-regression COPY tail");
    need(waitFence(state.copyTail.Get(),state.copyTailValue),"close-regression COPY tail completed");
    const auto closeStart = GetTickCount64(); HRESULT closed = S_FALSE;
    while (closed == S_FALSE && GetTickCount64()-closeStart < 5000) { closed = state.stream->closeNonBlocking(); if (closed == S_FALSE) Sleep(1); }
    need(closed == S_OK,"close succeeds after actual post tail with no fresh retire after cache clearing");
    state.created = false; state.stream.reset();

    startStream(state); const auto directResource = ViewerTextureInbox::allocateResourceToken(); const auto directSource = offer(state,directResource,15);
    const auto lease = waitAcquire(state,directResource,directSource.revision); state.fixture.blockConsumer(5);
    state.readbacks.push_back(state.fixture.copyTexture(lease.texture)); const auto read = state.readbacks.size()-1;
    for (unsigned n = 0; n < 3; ++n) need(state.stream->closeNonBlocking() == S_FALSE,"close stays pending while actual borrowed DIRECT read remains blocked");
    need(state.stream->telemetry().finalizer.liveOutputs == 1 && state.fixture.consumerFence()->GetCompletedValue() < state.directReserved,
        "close retains resident output until actual DIRECT reservation completes");
    state.fixture.releaseConsumer(); finishDirect(state); const auto numeric = compareMips(state.readbacks[read],makeReference(directSource));
    need(state.close(),"close succeeds after actual COMPUTE and DIRECT tails");
    std::ostringstream row; row << "{\"name\":\"close_pending_retries\",\"completed\":true,\"blocked_post_close_results\":[1,1,1],"
        << "\"blocked_direct_close_results\":[1,1,1],\"prior_direct_retired_post_pending\":true,\"no_fresh_retire_after_cache_clear\":true,"
        << "\"all_mip_channels\":" << numeric.channels << ",\"actual_tail_then_close\":true}"; return row.str();
}
void streamDiagnostics(ID3D12InfoQueue* info, std::ostringstream& data)
{
    unsigned errors = 0, corruptions = 0, warnings = 0;
    data << ",\"debug\":{\"discarded\":" << info->GetNumMessagesDiscardedByMessageCountLimit() << ",\"messages\":[";
    for (UINT64 n = 0; n < info->GetNumStoredMessages(); ++n)
    {
        SIZE_T size = 0; ok(info->GetMessage(n,nullptr,&size),"actual debug size"); std::vector<std::uint8_t> bytes(size);
        auto* message = reinterpret_cast<D3D12_MESSAGE*>(bytes.data()); ok(info->GetMessage(n,message,&size),"actual debug message");
        if (n) data << ',';
        data << "{\"id\":" << static_cast<unsigned>(message->ID) << ",\"severity\":" << static_cast<unsigned>(message->Severity)
            << ",\"description\":" << quote(message->pDescription ? message->pDescription : "") << '}';
        errors += message->Severity == D3D12_MESSAGE_SEVERITY_ERROR; corruptions += message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION;
        warnings += message->Severity == D3D12_MESSAGE_SEVERITY_WARNING;
    }
    data << "],\"errors\":" << errors << ",\"corruptions\":" << corruptions << ",\"warnings\":" << warnings << '}';
}
}
int main(int argc, char** argv)
{
    std::filesystem::path output; bool gbv = false;
    for (int n = 1; n < argc; ++n)
    { const std::string arg = argv[n]; if (arg == "--output" && n+1 < argc) output = std::filesystem::u8path(argv[++n]);
        else if (arg == "--gpu-validation") gbv = true; else return 2; }
    if (output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path())) return 2;
    std::string adapter, failure, status = "FAIL"; int code = 1; std::ostringstream data;
    try
    {
        StreamTestOwner owner; auto& state = owner.get();
        if (!state.fixture.initialize(gbv,adapter)) { status = "NOT_RUN"; code = 77; failure = "Hardware/debug/validation unavailable"; }
        else
        {
            try
            {
                std::vector<std::string> families;
                families.push_back(immutableAndPoll(state)); families.push_back(pendingAndHeadroom(state));
                families.push_back(coalescedCancellation(state)); families.push_back(budgetPreservesN(state));
                families.push_back(removeResetRetention(state)); families.push_back(closePendingStream(state));
                data << ",\"families\":["; for (std::size_t n = 0; n < families.size(); ++n) { if (n) data << ','; data << families[n]; } data << ']';
                need(state.close(),"all component families closed before diagnostic collection");
            }
            catch (...)
            {
                const bool terminalBeforeClose = state.stream && FAILED(state.stream->failureReason());
                const bool cleaned = state.close(); data << ",\"failure_cleanup_complete\":" << (cleaned ? "true" : "false");
                const bool terminal = terminalBeforeClose || (state.stream && FAILED(state.stream->failureReason()));
                if (terminal) data << ",\"terminal_failure_diagnostics_skipped\":true";
                else streamDiagnostics(state.fixture.info(),data);
                if (!cleaned) owner.quarantine(); throw;
            }
            data << ",\"cleanup_complete\":true"; streamDiagnostics(state.fixture.info(),data);
            need(checkDebug(state.fixture.info()) == 0,"no finalized stream D3D12 validation warnings after cleanup"); status = "PASS"; code = 0;
        }
    }
    catch (const std::exception& error) { failure = error.what(); }
    const auto report = "{\"schema\":\"firedodo-native-finalized-texture-stream-gpu-v1\",\"status\":" + quote(status) +
        ",\"adapter\":" + quote(adapter) + ",\"checks\":" + std::to_string(checks) + ",\"gpu_validation\":" + (gbv ? "true" : "false") +
        ",\"failure\":" + quote(failure) + ",\"process_id\":" + std::to_string(GetCurrentProcessId()) +
        ",\"viewer_contact\":false,\"normal_viewer_activation\":false,\"dedicated_inbox\":true,\"mip_mode\":\"FullChainAreaBox\",\"sampler\":\"Linear\",\"numeric_tolerance\":1e-5" + data.str() + "}\n";
    try { writeNew(output,report); } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
    std::cout << report; return code;
}
