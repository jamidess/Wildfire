// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual COPY -> COMPUTE conversion -> opaque completed token -> resident asset.
// No viewer, normal-renderer activation, CPU-pixel mirror or GPU-unsafe mutant.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <d3dcompiler.h>
#include <cstring>
#include "../firedodo_native_shader_cache.h"
#pragma push_macro("D3DCompile")
#undef D3DCompile
static bool mipNaiveFilter = false;
// Optional test-only numerical mutant. It changes ONLY area-filter HLSL;
// every descriptor, barrier, allocation, queue and completion body is unchanged.
static HRESULT WINAPI mipTestCompile(LPCVOID bytes, SIZE_T size, LPCSTR name,
    const D3D_SHADER_MACRO* defines, ID3DInclude* include, LPCSTR entry, LPCSTR target,
    UINT flags, UINT effects, ID3DBlob** code, ID3DBlob** errors)
{
    static const char naive[] =
        "Texture2D<float4> image:register(t0);RWTexture2D<float4> result:register(u0);"
        "[numthreads(8,8,1)]void main(uint3 p:SV_DispatchThreadID){uint w,h,sw,sh;"
        "result.GetDimensions(w,h);if(p.x>=w||p.y>=h)return;image.GetDimensions(sw,sh);"
        "uint2 a=min(p.xy*2,uint2(sw-1,sh-1));uint2 b=min(a+uint2(1,0),uint2(sw-1,sh-1));"
        "uint2 c=min(a+uint2(0,1),uint2(sw-1,sh-1));uint2 d=min(a+uint2(1,1),uint2(sw-1,sh-1));"
        "result[p.xy]=(image.Load(int3(a,0))+image.Load(int3(b,0))+image.Load(int3(c,0))+image.Load(int3(d,0)))*.25;}";
    if (mipNaiveFilter && name && std::strcmp(name,"native-texture-area-mips") == 0)
    { bytes = naive; size = sizeof(naive)-1; }
    return firedodo_native::compileCachedD3DShader(bytes,size,name,defines,include,entry,target,flags,effects,code,errors);
}
#define D3DCompile mipTestCompile
#include "../firedodo_native_texture_finalizer.h"
#undef D3DCompile
#pragma pop_macro("D3DCompile")

// GrassResourceSet now transitively includes the finalizer. Install its test
// compiler hook before loading that fixture, rather than losing it to pragma once.
#define main texture_finalizer_fixture_unused_main
#include "firedodo_native_viewer_texture_test.cpp"
#undef main
#include "../firedodo_native_asset_cache.h"
#include <cmath>
#include <iomanip>

namespace
{
constexpr std::uint64_t finalizerEpoch = 7401, outputId = 9201;
constexpr double numericTolerance = 1e-5;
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
struct FinalizerState
{
    Fixture fixture;
    NativeTextureFinalizer producer;
    NativeAssetCache large, tightCache;
    Com<ID3D12Fence> postGate, copyTail, postTail;
    Com<ID3D12Device5> lossDevice;
    Com<ID3D12Fence> lossProbe;
    NativeFinalizedTexture lossN, lossN1;
    UINT64 copyTailValue = 0, postTailValue = 0, directReserved = 0;
    bool producerCreated = false, largeCreated = false, smallCreated = false, everQueued = false;
    bool closed = false;
    bool removalIssued = false;
    std::vector<Readback> readbacks;
    std::vector<std::unique_ptr<SampleKeep>> samples;
    bool close() noexcept
    {
        if (removalIssued) return false; // Never query, signal, wait or drain after owned device removal.
        if (closed) return true;
        if (postGate && FAILED(postGate->Signal(1))) return false;
        if (!fixture.releaseGateNoThrow() || !fixture.drain()) return false;
        if (producerCreated && everQueued)
        {
            auto* copy = producer.copyQueue(); auto* post = producer.postQueue();
            if (copy && (!copyTail || FAILED(copy->Signal(copyTail.Get(), ++copyTailValue)) ||
                !waitFence(copyTail.Get(), copyTailValue))) return false;
            if (post && (!postTail || FAILED(post->Signal(postTail.Get(), ++postTailValue)) ||
                !waitFence(postTail.Get(), postTailValue))) return false;
            if (FAILED(producer.poll())) return false;
        }
        if (directReserved)
        {
            // Test-owned DIRECT reservations not submitted on a failed path
            // are resolved only by a real tail Signal after all possible uses.
            if (FAILED(fixture.direct()->Signal(fixture.consumerFence(), directReserved)) ||
                !waitFence(fixture.consumerFence(), directReserved)) return false;
            if ((largeCreated && FAILED(large.retire(directReserved))) ||
                (smallCreated && FAILED(tightCache.retire(directReserved)))) return false;
        }
        if (largeCreated) { large.clear(); largeCreated = false; }
        if (smallCreated) { tightCache.clear(); smallCreated = false; }
        if (producerCreated)
        {
            const auto start = GetTickCount64();
            for (;;)
            {
                const HRESULT hr = producer.closeNonBlocking();
                if (hr == S_OK) { producerCreated = false; break; }
                if (FAILED(hr) || GetTickCount64()-start >= 5000) return false;
                Sleep(1);
            }
        }
        closed = true; return true;
    }
};
class FinalizerOwner
{
    std::unique_ptr<FinalizerState> state = std::make_unique<FinalizerState>();
public:
    FinalizerState& get() { return *state; }
    void quarantine() noexcept { (void)state.release(); }
    ~FinalizerOwner() { if (state && !state->close()) (void)state.release(); }
};

NativeFinalizedTexture waitToken(FinalizerState& state, NativeTextureFinalizeTicket ticket)
{
    const auto start = GetTickCount64(); NativeFinalizedTexture token;
    for (;;)
    {
        need(state.producer.pump(1,1) == S_OK, "bounded finalizer pump is healthy");
        const HRESULT hr = state.producer.takeCompleted(ticket, token);
        if (hr == S_OK) { need(token.valid(), "observed producer completion mints valid token"); return token; }
        need(hr == E_PENDING && !token.valid(), "pending producer never exports an output token");
        if (GetTickCount64()-start >= 5000) throw std::runtime_error("finalizer completion timeout");
        Sleep(1);
    }
}

NativeTextureFinalizePlan fullPlan()
{ NativeTextureFinalizePlan p; p.mipMode = NativeTextureMipMode::FullChainAreaBox; return p; }

SkyTextureSnapshot mipSource(unsigned width, unsigned height, std::uint64_t revision, unsigned kind)
{
    SkyTextureSnapshot source; source.resource = 8201; source.revision = revision;
    source.format = SkyTextureFormat::LinearRGBA8; source.filter = SkyTextureFilter::Trilinear;
    source.lastMip = 0;
    SkyTextureMip mip; mip.width = width; mip.height = height; mip.bytes.resize(std::size_t(width)*height*4);
    for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x)
    {
        auto* p = mip.bytes.data() + (std::size_t(y)*width+x)*4;
        p[0] = static_cast<std::uint8_t>((x*17+y*83+17)%256);
        p[1] = static_cast<std::uint8_t>((x*127+y*157+83)%256);
        p[2] = static_cast<std::uint8_t>((x*231+y*17+127)%256);
        p[3] = static_cast<std::uint8_t>(((x+y)%2) ? 0 : 255);
        if (kind == 1) { p[0] = x == 4 ? 255 : 0; p[1] = x+1 == width ? 255 : 0; p[2] = x == 0 ? 255 : 0; p[3] = 0; }
        if (kind == 2) { p[0] = y+1 == height ? 255 : 0; p[1] = y == 0 ? 255 : 0; p[2] = y == 8 ? 157 : 0; p[3] = 127; }
        if (kind == 3) { p[0] = (x+1 == width && y+1 == height) ? 255 : 0; p[1] = (!x && !y) ? 255 : 0; p[3] = 255; }
        if (kind == 5) { p[0] = 17; p[1] = 83; p[2] = 231; p[3] = 127; }
        if (kind == 6) p[3] = 255;
        if (revision == 2) for (unsigned c = 0; c < 4; ++c) p[c] = static_cast<std::uint8_t>(255-p[c]);
    }
    source.mips.push_back(std::move(mip)); return source;
}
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
void analyticalChecks()
{
    const auto a = makeReference(mipSource(11,1,1,1));
    need(a.size() == 4 && std::abs(a[2].values[0]-7.0/55) < 1e-12 &&
        std::abs(a[2].values[4]-3.0/55) < 1e-12 && std::abs(a.back().values[0]-1.0/11) < 1e-12,
        "independent 11-to-5-to-2 oracle differs from direct-base box");
    auto center = mipSource(5,1,1,1); std::fill(center.mips[0].bytes.begin(), center.mips[0].bytes.end(), std::uint8_t{0});
    center.mips[0].bytes[8] = 255; const auto b = makeReference(center);
    need(std::abs(b[1].values[0]-.2) < 1e-12 && std::abs(b[1].values[4]-.2) < 1e-12,
        "odd center straddles both area boxes instead of naive 2x2");
    const auto c = makeReference(mipSource(5,3,1,3));
    need(c.size() == 3 && c[1].values[0] == 0 && std::abs(c[1].values[4]-2.0/15) < 1e-12 &&
        std::abs(c.back().values[0]-1.0/15) < 1e-12, "last NPOT corner survives through 1x1");
    const auto d = makeReference(mipSource(1,17,1,2));
    need(d.size() == 5 && referencePixels(d) == 32, "skinny mip byte accounting is exact, not four thirds");
}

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

SampleKeep& recordSamples(FinalizerState& state, const NativeCachedTextureLease& lease, std::uint64_t pixels)
{
    state.samples.push_back(std::make_unique<SampleKeep>()); auto& p = *state.samples.back(); auto* device = state.fixture.device();
    p.pixels = pixels+1;
    const char hlsl[] = "Texture2D<float4> image:register(t0); SamplerState sampleState:register(s0);"
        "RWStructuredBuffer<float4> output:register(u0); cbuffer Bounds:register(b0){uint capacity;}"
        "[numthreads(64,1,1)] void main(uint3 id:SV_DispatchThreadID){if(id.x>=capacity)return;"
        "uint w,h,levels; image.GetDimensions(0,w,h,levels); uint index=id.x;"
        "for(uint l=0;l<levels;++l){uint available;image.GetDimensions(l,w,h,available);uint count=w*h;"
        "if(index<count){float2 uv=(float2(index%w,index/w)+.5)/float2(w,h);output[id.x]=image.SampleLevel(sampleState,uv,l);return;}index-=count;}"
        "output[id.x]=index==0?image.SampleLevel(sampleState,float2(.5,.5),levels+3):float4(-100,-200,-300,-400);}";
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
double compareSamples(const SampleKeep& read, const Reference& ref)
{
    const D3D12_RANGE range{0,static_cast<SIZE_T>(read.pixels*16)}; void* mapped = nullptr;
    ok(read.readback->Map(0,&range,&mapped),"map actual SampleLevel results after DIRECT retirement");
    std::size_t index = 0; double error = 0; bool valid = true;
    for (const auto& l : ref) for (const double expected : l.values)
    { float f = 0; std::memcpy(&f,static_cast<const std::uint8_t*>(mapped)+index++*4,4);
        error = (std::max)(error,std::abs(double(f)-expected)); valid = valid && std::isfinite(f) && std::abs(double(f)-expected) <= numericTolerance; }
    for (unsigned c = 0; c < 4; ++c)
    { float f = 0; std::memcpy(&f,static_cast<const std::uint8_t*>(mapped)+index++*4,4);
        const double expected = ref.back().values[c]; error = (std::max)(error,std::abs(double(f)-expected));
        valid = valid && std::isfinite(f) && std::abs(double(f)-expected) <= numericTolerance; }
    const D3D12_RANGE none{0,0}; read.readback->Unmap(0,&none);
    need(valid && index == read.pixels*4,"actual imported SRV and sampler expose every mip and clamp above last LOD"); return error;
}

void createProducer(FinalizerState& state)
{
    need(!state.producerCreated,"previous producer is explicitly closed"); state.closed = false; state.everQueued = false;
    NativeTextureFinalizerConfig c; c.sourceCopy.deviceEpoch = finalizerEpoch;
    c.sourceCopy.slotCount = 1; c.sourceCopy.uploadBytes = 1024*1024; c.sourceCopy.destinationBytes = 4*1024*1024;
    c.sourceCopy.maxVersions = 2; c.maxJobs = 2; c.maxLiveOutputs = 4; c.maxOutputBytes = 8*1024*1024;
    need(state.producer.create(state.fixture.device(),c) == S_OK,"create real full-mip producer"); state.producerCreated = true;
    ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.postGate)),"new post gate");
    ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.copyTail)),"new copy tail");
    ok(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.postTail)),"new post tail");
    state.copyTailValue = state.postTailValue = 0;
}
void assertMetadata(const NativeFinalizedTexture& token, const Reference& ref)
{
    const auto i = token.info(); const auto desc = token.resource()->GetDesc(); const auto srv = token.srv();
    need(token.valid() && i.mipMode == NativeTextureMipMode::FullChainAreaBox && i.mipLevels == ref.size() &&
        i.logicalBytes == referencePixels(ref)*16 && desc.MipLevels == ref.size() &&
        srv.Texture2D.MostDetailedMip == 0 && srv.Texture2D.MipLevels == ref.size() &&
        i.completion.timeline.kind == QueueKind::Compute && i.state == D3D12_RESOURCE_STATE_COMMON,
        "full-chain token binds exact dimensions logical bytes full SRV and final COMPUTE point");
}
struct Case { const char* name; unsigned width, height, kind; };
const Case cases[]{ {"one_by_one",1,1,0}, {"skinny_x_recurrence",11,1,1}, {"skinny_y",1,17,2},
    {"odd_corner",5,3,3}, {"odd_asymmetric",11,7,4}, {"even_constant",8,4,5} };
void numericalCases(FinalizerState& state, std::ostringstream& data)
{
    analyticalChecks(); data << ",\"oracle_self_checks\":true,\"numeric_tolerance\":" << numericTolerance << ",\"numeric_cases\":[";
    try
    {
    for (unsigned k = 0; k < 6; ++k)
    {
        const auto& c = cases[k]; createProducer(state); auto source = mipSource(c.width,c.height,1,c.kind); const auto ref = makeReference(source);
        NativeTextureFinalizeTicket ticket{}; need(state.producer.enqueue(source,outputId,1,fullPlan(),ticket) == S_OK,"enqueue declared full-chain shader writer");
        state.everQueued = true; source.mips[0].bytes[0] ^= 255;
        auto token = waitToken(state,ticket); assertMetadata(token,ref); const auto allocation = token.info().allocationBytes;
        NativeAssetCacheBudget budget; budget.maxResidentBytes = allocation*2; budget.maxEntries = 2; budget.maxStagingBytes = 4096;
        need(state.large.create(state.fixture.device(),budget,finalizerEpoch) == S_OK,"create actual resident mip cache"); state.largeCreated = true;
        NativeCachedTextureLease imported, lease; const auto fv = ++state.directReserved;
        need(state.large.registerFinalizedGpuTexture(token,fv,imported) == S_OK &&
            state.large.acquireResidentTexture(outputId,1,fv,lease) == S_OK,"typed import and acquire actual full-chain resident lease");
        need(lease.srv.Texture2D.MipLevels == ref.size() && lease.sampler.MaxLOD == static_cast<float>(ref.size()-1),
            "actual Trilinear cache descriptor and sampler preserve full mip range");
        state.readbacks.push_back(state.fixture.copyTexture(lease.texture)); auto& sample = recordSamples(state,lease,referencePixels(ref));
        ok(state.fixture.direct()->Signal(state.fixture.consumerFence(),fv),"actual DIRECT sampler completion");
        need(state.fixture.drain(),"retire full readback and SampleLevel use");
        const auto pixels = compareMips(state.readbacks.back(),ref); const auto sampleError = compareSamples(sample,ref);
        need(k != 5 || (pixels.error <= 1e-7 && sampleError <= 1e-7),"constant RGBA uses a stricter predeclared1e-7 bound");
        const auto t = state.producer.telemetry(); need(t.postSubmissions == 1 && t.postCompletions == 1 &&
            t.baseDispatches == 1 && t.mipDispatches == ref.size()-1,"one final submission covers base plus all reduction dispatches");
        token.reset(); need(state.large.retire(fv) == S_OK && state.large.invalidateAsset(outputId),"retire last consumer before releasing full mip storage");
        need(state.producer.telemetry().outputBytes == 0 && state.close(),"full-chain allocation charge returns to zero before next case");
        if (k) data << ',';
        data << std::setprecision(17) << "{\"name\":" << quote(c.name) << ",\"completed\":true,\"width\":" << c.width << ",\"height\":" << c.height
            << ",\"mip_levels\":" << ref.size() << ",\"logical_bytes\":" << referencePixels(ref)*16 << ",\"allocation_bytes\":" << allocation
            << ",\"compared_channels\":" << pixels.channels << ",\"endpoint_channels\":" << pixels.endpoints << ",\"sampled_channels\":" << sample.pixels*4
            << ",\"max_abs_error\":" << pixels.error << ",\"sample_max_abs_error\":" << sampleError << ",\"levels\":[" << pixels.levels << ']'
            << ",\"base_dispatches\":1,\"mip_dispatches\":" << ref.size()-1
            << ",\"all_levels_pixels_channels\":true,\"actual_cache_SampleLevel_all_centers_and_above_max\":true,\"caller_mutation_isolated\":true,\"safe_close\":true}";
    }
    }
    catch (...) { data << ']'; throw; }
    data << ']';
}

void publicationCase(FinalizerState& state, std::ostringstream& data)
{
    createProducer(state); const auto source = mipSource(257,129,1,6); const auto ref = makeReference(source), newerRef = makeReference(mipSource(257,129,2,6));
    NativeTextureFinalizeTicket first{}, second{};
    need(state.producer.enqueue(source,outputId,1,fullPlan(),first) == S_OK,"admit large NPOT full-chain N"); state.everQueued = true;
    auto n = waitToken(state,first); assertMetadata(n,ref); const auto allocation = n.info().allocationBytes;
    NativeAssetCacheBudget budget; budget.maxResidentBytes = allocation*2; budget.maxEntries = 2; budget.maxStagingBytes = 4096;
    auto tight = budget; tight.maxResidentBytes = allocation;
    need(state.large.create(state.fixture.device(),budget,finalizerEpoch) == S_OK &&
        state.tightCache.create(state.fixture.device(),tight,finalizerEpoch) == S_OK,"create measured OLD plus NEW and single-allocation budgets");
    state.largeCreated = state.smallCreated = true; NativeCachedTextureLease firstLease, tightLease, held;
    const auto fv = ++state.directReserved;
    need(state.large.registerFinalizedGpuTexture(n,fv,firstLease) == S_OK && state.tightCache.registerFinalizedGpuTexture(n,fv,tightLease) == S_OK &&
        state.large.acquireResidentTexture(outputId,1,fv,held) == S_OK,"publish N and hold actual DIRECT consumer");
    // Earlier successful contexts close/release gate value1; value2 is still fresh.
    state.fixture.blockConsumer(2); state.readbacks.push_back(state.fixture.copyTexture(held.texture)); const auto firstRead = state.readbacks.size()-1;
    auto& sampleN = recordSamples(state,held,referencePixels(ref));
    ok(state.fixture.direct()->Signal(state.fixture.consumerFence(),fv),"sealed real blocked DIRECT N consumer");
    ok(state.producer.postQueue()->Wait(state.postGate.Get(),1),"separate gate blocks full mip chain post Execute");
    need(state.producer.enqueue(mipSource(257,129,2,6),outputId,2,fullPlan(),second) == S_OK,"admit N+1 full-chain writer");
    const auto start = GetTickCount64();
    for (;;)
    {
        need(state.producer.pump(1,1) == S_OK,"bounded admission while actual post queue blocked"); const auto t = state.producer.telemetry();
        if (t.copy.copyCompletions == 2 && t.postSubmissions == 2)
        { need(t.copy.uploadBytesInUse == 0 && t.postCompletions == 1 && t.baseDispatches == 2 &&
            t.mipDispatches == 2*(ref.size()-1),"all source staging free but finalizer cannot observe blocked full chain complete"); break; }
        if (GetTickCount64()-start > 5000) throw std::runtime_error("blocked full-chain admission timeout"); Sleep(1);
    }
    NativeFinalizedTexture pending; const HRESULT pendingHr = state.producer.takeCompleted(second,pending);
    NativeCachedTextureLease rejected, stillN; NativeAssetCacheCheck check{};
    const HRESULT pendingImport = state.large.registerFinalizedGpuTexture(pending,state.directReserved+1,rejected,&check);
    need(pendingHr == E_PENDING && !pending.valid() && pendingImport == E_INVALIDARG && !rejected.valid() &&
        state.large.acquireResidentTexture(outputId,1,fv,stillN) == S_OK && stillN.texture == held.texture,
        "COPY complete cannot publish partial mip token or replace old N");
    ok(state.postGate->Signal(1),"release only full-chain post test gate"); auto n1 = waitToken(state,second); assertMetadata(n1,newerRef);
    need(n1.info().allocationBytes == allocation,"identical full mip resource descriptions have equal actual allocation");
    const auto fv2 = ++state.directReserved; const HRESULT budgetHr = state.tightCache.registerFinalizedGpuTexture(n1,fv2,rejected,&check);
    need(budgetHr == E_OUTOFMEMORY && !rejected.valid() && state.tightCache.acquireResidentTexture(outputId,1,fv,tightLease) == S_OK &&
        tightLease.texture == held.texture,"budget rejection is transactional and preserves N");
    NativeCachedTextureLease imported, lease;
    need(state.large.registerFinalizedGpuTexture(n1,fv2,imported) == S_OK && state.large.acquireResidentTexture(outputId,2,fv2,lease) == S_OK &&
        lease.texture != held.texture,"N+1 publication retains old DIRECT N storage independently");
    state.readbacks.push_back(state.fixture.copyTexture(lease.texture)); const auto secondRead = state.readbacks.size()-1;
    auto& sampleN1 = recordSamples(state,lease,referencePixels(newerRef));
    ok(state.fixture.direct()->Signal(state.fixture.consumerFence(),fv2),"seal N+1 actual resident reader"); n.reset(); n1.reset();
    const auto heldBudget = state.producer.telemetry();
    need(state.fixture.consumerFence()->GetCompletedValue() < fv && heldBudget.outputBytes == allocation*2 && heldBudget.liveOutputs == 2,
        "cache storage charges both full mip allocations after tokens taken while DIRECT still pending");
    state.fixture.releaseConsumer(); need(state.fixture.drain(),"retire actual old and new resident mip consumers");
    const auto a = compareMips(state.readbacks[firstRead],ref), b = compareMips(state.readbacks[secondRead],newerRef);
    const double sampleError = (std::max)(compareSamples(sampleN,ref),compareSamples(sampleN1,newerRef));
    need(state.large.retire(fv2) == S_OK && state.tightCache.retire(fv2) == S_OK && state.tightCache.invalidateAsset(outputId),"retire old N caches after DIRECT proof");
    const auto oldGone = state.producer.telemetry(); need(oldGone.outputBytes == allocation && oldGone.liveOutputs == 1,"only N+1 full resource charge remains");
    need(state.large.invalidateAsset(outputId),"invalidate safely retired N+1"); const auto allGone = state.producer.telemetry();
    need(allGone.outputBytes == 0 && allGone.liveOutputs == 0 && state.close(),"full-chain owners and charges close safely");
    data << std::setprecision(17) << ",\"publication_case\":{\"completed\":true,\"width\":257,\"height\":129,\"mip_levels\":" << ref.size()
        << ",\"logical_bytes\":" << referencePixels(ref)*16 << ",\"allocation_bytes\":" << allocation
        << ",\"held_old_and_new\":" << heldBudget.outputBytes << ",\"after_old_retired\":" << oldGone.outputBytes << ",\"after_final_retired\":0"
        << ",\"pending_take_i32\":" << static_cast<std::int32_t>(pendingHr) << ",\"pending_import_i32\":" << static_cast<std::int32_t>(pendingImport)
        << ",\"budget_reject_i32\":" << static_cast<std::int32_t>(budgetHr) << ",\"max_abs_error\":" << (std::max)(a.error,b.error)
        << ",\"sample_max_abs_error\":" << sampleError << ",\"compared_channels\":" << a.channels+b.channels
        << ",\"copy_done_staging_free_post_blocked\":true,\"pending_token_empty\":true,\"pending_import_rejected\":true,\"prior_n_preserved\":true"
        << ",\"direct_consumer_retains_n\":true,\"transactional_budget_reject\":true,\"actual_allocation_OLD_plus_NEW\":true"
        << ",\"all_mips_actual_readback_and_sampler\":true,\"safe_close\":true}";
}
void beginLifecycle(FinalizerState& state)
{
    need(state.closed && !state.producerCreated, "previous producer was explicitly closed before next independent lifecycle case");
    state.closed = false; state.everQueued = false; state.directReserved = 0;
    state.copyTailValue = state.postTailValue = 0;
    NativeTextureFinalizerConfig config;
    config.sourceCopy.deviceEpoch = finalizerEpoch; config.sourceCopy.slotCount = 1;
    config.sourceCopy.uploadBytes = 65536; config.sourceCopy.destinationBytes = 4*65536;
    config.sourceCopy.maxVersions = 2; config.maxJobs = 1; config.maxLiveOutputs = 1;
    config.maxOutputBytes = 2*65536;
    need(state.producer.create(state.fixture.device(), config) == S_OK, "create separate lifecycle producer context");
    state.producerCreated = true;
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.postGate)), "fresh lifecycle post gate");
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.copyTail)), "fresh lifecycle COPY tail");
    ok(state.fixture.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.postTail)), "fresh lifecycle post tail");
}
NativeTextureFinalizeTicket enqueueLifecycle(FinalizerState& state, std::uint64_t revision)
{
    NativeTextureFinalizeTicket ticket{};
    need(state.producer.enqueue(mipSource(7, 5, 1, 4), outputId+1, revision, fullPlan(), ticket) == S_OK && ticket.valid(),
        "admit independent lifecycle source and declared output writer");
    state.everQueued = true; return ticket;
}
NativeTextureFinalizeTicket blockPostLifecycle(FinalizerState& state)
{
    ok(state.producer.postQueue()->Wait(state.postGate.Get(), 1), "test-only gate blocks lifecycle post execution");
    const auto ticket = enqueueLifecycle(state, 1); const auto start = GetTickCount64();
    for (;;)
    {
        need(state.producer.pump(1,1) == S_OK, "schedule actual post list and exclusive seal before cancel/close");
        const auto t = state.producer.telemetry();
        if (t.copy.copyCompletions == 1 && t.postSubmissions == 1)
        {
            need(t.postCompletions == 0 && t.baseDispatches == 1 && t.mipDispatches == 2 && t.outputBytes > 0 && t.copy.residentDestinationBytes > 0 &&
                t.copy.uploadBytesInUse == 0, "actual submitted COMPUTE is pending with source/output owned and staging free");
            return ticket;
        }
        if (GetTickCount64()-start >= 5000) throw std::runtime_error("lifecycle post admission timeout");
        Sleep(1);
    }
}
void releasePostAndDrain(FinalizerState& state)
{
    ok(state.postGate->Signal(1), "release only lifecycle test gate");
    ok(state.producer.postQueue()->Signal(state.postTail.Get(), ++state.postTailValue), "separate actual lifecycle COMPUTE tail");
    need(waitFence(state.postTail.Get(), state.postTailValue), "actual lifecycle COMPUTE commands retired without signaling producer fence externally");
}
void observePostRetirement(FinalizerState& state)
{
    const auto start = GetTickCount64();
    for (;;)
    {
        need(state.producer.poll() == S_OK, "observe exact component post completion without admission");
        if (state.producer.telemetry().postCompletions == 1) return;
        if (GetTickCount64()-start >= 5000) throw std::runtime_error("component post observation timeout");
        Sleep(1);
    }
}
std::string preExecuteCancel(FinalizerState& state)
{
    beginLifecycle(state);
    const auto first = enqueueLifecycle(state, 1);
    need(state.producer.cancel(first) == S_OK, "pre-execute cancel removes unsent COPY and declared writer");
    const auto beforeAny = state.producer.telemetry();
    need(beforeAny.copy.copySubmissions == 0 && beforeAny.postSubmissions == 0 && beforeAny.outputBytes == 0 &&
        beforeAny.liveJobs == 0 && beforeAny.copy.uploadBytesInUse == 0, "pre-execute cancel frees only never-executed ownership");
    const auto second = enqueueLifecycle(state, 2); const auto start = GetTickCount64();
    for (;;)
    {
        need(state.producer.pump(1,0) == S_OK, "COPY-only phase never admits post work");
        if (state.producer.telemetry().copy.copyCompletions == 1) break;
        if (GetTickCount64()-start >= 5000) throw std::runtime_error("COPY-only cancellation timeout");
        Sleep(1);
    }
    for (unsigned n = 0; n < 3; ++n) need(state.producer.poll() == S_OK, "poll observes without hidden post Execute");
    need(state.producer.telemetry().postSubmissions == 0, "poll must not admit shader work");
    need(state.producer.cancel(second) == S_OK, "cancel COPY-complete source before post Execute");
    NativeFinalizedTexture empty;
    need(state.producer.takeCompleted(second, empty) == E_INVALIDARG && !empty.valid(), "cancelled unexecuted writer cannot mint token");
    const auto after = state.producer.telemetry();
    need(after.cancelledBeforePost == 2 && after.postSubmissions == 0 && after.copy.copySubmissions == 1 &&
        after.outputBytes == 0 && after.liveOutputs == 0 && after.liveJobs == 0, "both pre-post cancellation routes release safe owners");
    need(state.close(), "pre-execute case closes normally");
    return "{\"name\":\"pre_execute_cancel\",\"completed\":true,\"before_any_execute_cancelled\":true,"
        "\"copy_complete_before_post_cancelled\":true,\"poll_no_admission\":true,\"cancelled_before_post\":2,"
        "\"copy_submissions\":1,\"post_submissions\":0,\"output_bytes_after\":0,\"safe_close\":true}";
}
std::string postExecuteCancel(FinalizerState& state)
{
    beginLifecycle(state); const auto ticket = blockPostLifecycle(state);
    const auto before = state.producer.telemetry();
    const HRESULT cancelHr = state.producer.cancel(ticket); NativeFinalizedTexture empty;
    const HRESULT takeHr = state.producer.takeCompleted(ticket, empty);
    need(cancelHr == S_FALSE && takeHr == E_ABORT && !empty.valid(), "post-execute cancel withdraws intent but retains pending GPU work");
    need(state.producer.poll() == S_OK, "observe still-blocked cancelled post");
    const auto held = state.producer.telemetry();
    need(held.outputBytes == before.outputBytes && held.liveOutputs == 1 &&
        held.copy.residentDestinationBytes == before.copy.residentDestinationBytes && held.copy.liveVersions == 1 &&
        held.postSubmissions == 1 && held.postCompletions == 0, "cancel cannot reclaim submitted source/output before exact post fence");
    releasePostAndDrain(state); observePostRetirement(state);
    const auto after = state.producer.telemetry();
    need(after.outputBytes == 0 && after.liveOutputs == 0 && after.liveJobs == 0 &&
        after.copy.residentDestinationBytes == 0 && after.copy.liveVersions == 0 &&
        after.postCompletions == 1 && after.cancelledAfterPost == 1, "cancel releases only after actual post retirement");
    need(state.producer.takeCompleted(ticket, empty) == E_INVALIDARG && !empty.valid(), "retired cancelled post never becomes a completed asset");
    need(state.close(), "post-cancel case closes normally");
    std::ostringstream out;
    out << "{\"name\":\"post_execute_cancel\",\"completed\":true,\"cancel_i32\":" << static_cast<std::int32_t>(cancelHr)
        << ",\"take_i32\":" << static_cast<std::int32_t>(takeHr) << ",\"output_bytes_held\":" << held.outputBytes
        << ",\"source_bytes_held\":" << held.copy.residentDestinationBytes
        << ",\"post_submissions\":1,\"post_completions_before\":0,\"post_completions_after\":1,\"output_bytes_after\":0,"
        "\"source_bytes_after\":0,\"cancelled_after_post\":1,\"actual_tail_retired\":true,\"no_completed_asset\":true,\"safe_close\":true}";
    return out.str();
}
std::string closePending(FinalizerState& state)
{
    beginLifecycle(state); const auto ticket = blockPostLifecycle(state);
    const auto before = state.producer.telemetry();
    for (unsigned n = 0; n < 3; ++n) need(state.producer.closeNonBlocking() == S_FALSE, "close-pending retries never report S_OK while shader is blocked");
    NativeFinalizedTexture empty;
    need(state.producer.takeCompleted(ticket, empty) == E_ABORT && !empty.valid(), "closing producer never exports a pending output");
    const auto held = state.producer.telemetry();
    need(held.closing && !held.poisoned && held.outputBytes == before.outputBytes && held.liveOutputs == 1 &&
        held.copy.residentDestinationBytes == before.copy.residentDestinationBytes && held.postSubmissions == 1 &&
        held.postCompletions == 0 && held.cancelledAfterPost == 1, "repeated close retains both GPU owners without repeated cancellation");
    releasePostAndDrain(state); observePostRetirement(state);
    const auto after = state.producer.telemetry();
    need(after.outputBytes == 0 && after.liveOutputs == 0 && after.liveJobs == 0 && after.postCompletions == 1 &&
        after.copy.residentDestinationBytes == 0 && after.copy.liveVersions == 0,
        "closing output and source are released only after real post completion");
    const HRESULT closed = state.producer.closeNonBlocking();
    need(closed == S_OK, "close succeeds after exact submitted work retires"); state.producerCreated = false;
    need(state.producer.closeNonBlocking() == S_OK && state.close(), "duplicate final close is harmless");
    std::ostringstream out;
    out << "{\"name\":\"close_pending\",\"completed\":true,\"blocked_close_i32\":[1,1,1],\"take_i32\":-2147467260,"
        "\"output_bytes_held\":" << held.outputBytes << ",\"source_bytes_held\":" << held.copy.residentDestinationBytes
        << ",\"cancelled_after_post\":1,\"post_completions_after\":1,\"output_bytes_after\":0,\"source_bytes_after\":0,\"closed_i32\":"
        << static_cast<std::int32_t>(closed) << ",\"actual_tail_retired\":true,\"safe_close\":true}";
    return out.str();
}
std::string explicitPoison(FinalizerState& state)
{
    beginLifecycle(state); const auto ticket = blockPostLifecycle(state); const auto before = state.producer.telemetry();
    state.producer.poisonUncertainSubmission(E_ABORT); state.producer.poisonUncertainSubmission(E_FAIL);
    NativeFinalizedTexture empty;
    const HRESULT pollHr = state.producer.poll(), takeHr = state.producer.takeCompleted(ticket, empty);
    const HRESULT closeHr = state.producer.closeNonBlocking();
    need(pollHr == E_ABORT && takeHr == E_ABORT && closeHr == E_ABORT && !empty.valid() &&
        state.producer.failureReason() == E_ABORT, "explicit poison preserves first failure and refuses publication/close");
    releasePostAndDrain(state); const auto after = state.producer.telemetry();
    need(after.poisoned && after.outputBytes == before.outputBytes && after.liveOutputs == 1 &&
        after.copy.residentDestinationBytes == before.copy.residentDestinationBytes && after.copy.liveVersions == 1 &&
        after.postSubmissions == 1 && after.postCompletions == 0 && state.producer.poll() == E_ABORT,
        "terminal poison does not invent observation or reclaim ownership after test tail");
    need(state.fixture.device()->GetDeviceRemovedReason() == S_OK, "explicit policy poison is not actual device removal");
    std::ostringstream out;
    out << "{\"name\":\"explicit_poison\",\"completed\":true,\"poll_i32\":" << static_cast<std::int32_t>(pollHr)
        << ",\"take_i32\":" << static_cast<std::int32_t>(takeHr) << ",\"close_i32\":" << static_cast<std::int32_t>(closeHr)
        << ",\"output_bytes_before\":" << before.outputBytes << ",\"output_bytes_after\":" << after.outputBytes
        << ",\"source_bytes_before\":" << before.copy.residentDestinationBytes << ",\"source_bytes_after\":" << after.copy.residentDestinationBytes
        << ",\"post_submissions\":1,\"post_completions_after\":0,\"actual_tail_retired\":true,\"first_failure_preserved\":true,"
        "\"publication_refused\":true,\"policy_poison_only\":true,\"device_removed\":false}";
    return out.str();
}
void lifecycleCases(FinalizerState& state, std::ostringstream& data)
{
    const auto pre = preExecuteCancel(state), post = postExecuteCancel(state), close = closePending(state), poison = explicitPoison(state);
    data << ",\"lifecycle_cases\":[" << pre << ',' << post << ',' << close << ',' << poison << ']';
}

void finalizerDiagnostics(ID3D12InfoQueue* info, std::ostringstream& data)
{
    unsigned errors = 0, corruptions = 0, warnings = 0;
    data << ",\"debug\":{\"discarded\":" << info->GetNumMessagesDiscardedByMessageCountLimit() << ",\"messages\":[";
    for (UINT64 n = 0; n < info->GetNumStoredMessages(); ++n)
    {
        SIZE_T size = 0; ok(info->GetMessage(n, nullptr, &size), "actual debug size");
        std::vector<std::uint8_t> bytes(size); auto* m = reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        ok(info->GetMessage(n, m, &size), "actual debug message");
        if (n) data << ',';
        data << "{\"id\":" << static_cast<unsigned>(m->ID) << ",\"severity\":" << static_cast<unsigned>(m->Severity)
            << ",\"description\":" << quote(m->pDescription ? m->pDescription : "") << '}';
        errors += m->Severity == D3D12_MESSAGE_SEVERITY_ERROR;
        corruptions += m->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION;
        warnings += m->Severity == D3D12_MESSAGE_SEVERITY_WARNING;
    }
    data << "],\"errors\":" << errors << ",\"corruptions\":" << corruptions << ",\"warnings\":" << warnings << '}';
}
}

int main(int argc, char** argv)
{
    std::filesystem::path output; bool gbv = false;
    for (int n = 1; n < argc; ++n)
    { const std::string arg = argv[n]; if (arg == "--output" && n+1 < argc) output = std::filesystem::u8path(argv[++n]);
        else if (arg == "--naive-filter") mipNaiveFilter = true;
        else if (arg == "--gpu-validation") gbv = true; else return 2; }
    if (output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path())) return 2;
    std::string adapter, failure, status = "FAIL"; int code = 1; std::ostringstream data;
    try
    {
        FinalizerOwner owner; auto& state = owner.get();
        if (!state.fixture.initialize(gbv,adapter)) { status = "NOT_RUN"; code = 77; failure = "Hardware/debug/validation unavailable"; }
        else
        {
            try { numericalCases(state,data); publicationCase(state,data); lifecycleCases(state,data); }
            catch (...)
            {
                const bool cleaned = state.close();
                data << ",\"failure_cleanup_complete\":" << (cleaned ? "true" : "false");
                finalizerDiagnostics(state.fixture.info(),data);
                if (!cleaned) owner.quarantine();
                throw;
            }
            finalizerDiagnostics(state.fixture.info(),data); need(checkDebug(state.fixture.info()) == 0,"no mip validation warnings");
            owner.quarantine(); data << ",\"poison_owner_quarantined\":true"; status = "PASS"; code = 0;
        }
    }
    catch (const std::exception& e) { failure = e.what(); }
    const auto report = "{\"schema\":\"firedodo-native-texture-mips-gpu-v1\",\"status\":" + quote(status) +
        ",\"adapter\":" + quote(adapter) + ",\"checks\":" + std::to_string(checks) + ",\"gpu_validation\":" + (gbv ? "true" : "false") +
        ",\"failure\":" + quote(failure) + ",\"process_id\":" + std::to_string(GetCurrentProcessId()) +
        ",\"viewer_contact\":false,\"normal_viewer_activation\":false,\"numerical_mutant\":" + (mipNaiveFilter ? "true" : "false") +
        ",\"mip_mode\":\"FullChainAreaBox\"" + data.str() + "}\n";
    try { writeNew(output,report); } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
    std::cout << report; return code;
}
