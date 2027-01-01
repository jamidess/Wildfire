// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_special_scene.h"
#include "firedodo_native_present_consumer.h"
#include "firedodo_native_readback_finite.h"
#include <d3d12.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace firedodo_native
{
struct CloudReadbackStats
{
    std::uint64_t hash=1469598103934665603ull;
    std::uint64_t pixels=0,nonzeroPixels=0;
    float minimum=std::numeric_limits<float>::infinity();
    float maximum=-std::numeric_limits<float>::infinity();
    bool finite=true;
    bool valid() const { return pixels && finite && nonzeroPixels!=0; }
};

// Scalar witnesses from an existing RGBA scan, not proof of coverage by themselves.
struct CloudReadbackAlphaStats
{
    std::uint64_t zeroPixels=0,materialPixels=0,onePixels=0;
};
struct CloudReadbackDepthStats
{
    std::uint64_t activePixels=0;
};

struct CloudAdditiveReadbackStats
{
    std::uint64_t pixels=0,mismatchedPixels=0;
    float maximumError=0;
    bool finite=true;
    bool valid() const { return pixels && finite && !mismatchedPixels; }
};

struct CloudSdrReadbackStats
{
    std::uint64_t pixels=0,mismatchedChannels=0;
    float maximumError=0;
    bool finite=true;
    bool valid() const { return pixels && finite && !mismatchedChannels; }
};

// Diagnostic COPY_SOURCE consumer for supported cloud/scene textures. The caller must
// record the copy before scheduler submission, retain this owner through GPU
// completion, and call inspect only after the scheduler reports ready.
class CloudReadback
{
    Microsoft::WRL::ComPtr<ID3D12Resource> mBuffer;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT mFootprint={};
    UINT64 mBytes=0;
    unsigned mWidth=0,mHeight=0;
    unsigned mPixelBytes=0;
    unsigned mComponents=0;
    DXGI_FORMAT mFormat=DXGI_FORMAT_UNKNOWN;
    bool mRecorded=false;

    static unsigned pixelBytes(DXGI_FORMAT format)
    {
        switch(format) {
        case DXGI_FORMAT_R32G32B32A32_FLOAT: return 16;
        case DXGI_FORMAT_R32G32_FLOAT:
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
        case DXGI_FORMAT_R16G16B16A16_UNORM: return 8;
        case DXGI_FORMAT_R32_FLOAT:
        case DXGI_FORMAT_R32_TYPELESS:
        case DXGI_FORMAT_R10G10B10A2_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM: return 4;
        case DXGI_FORMAT_R16_FLOAT: return 2;
        default: return 0;
        }
    }
    static unsigned components(DXGI_FORMAT format)
    {
        if(format==DXGI_FORMAT_R32G32_FLOAT) return 2;
        if(format==DXGI_FORMAT_R32_FLOAT || format==DXGI_FORMAT_R32_TYPELESS ||
           format==DXGI_FORMAT_R16_FLOAT) return 1;
        return pixelBytes(format)?4:0;
    }
    static float half(std::uint16_t value)
    {
        return readbackDecodeHalf(value);
    }
    static void decode(DXGI_FORMAT format,const unsigned char* bytes,float (&values)[4])
    {
        std::fill_n(values,4,0.f);
        if(format==DXGI_FORMAT_R16_FLOAT) {
            std::uint16_t packed=0; std::memcpy(&packed,bytes,sizeof(packed));
            values[0]=half(packed); return;
        }
        if(format==DXGI_FORMAT_R32G32B32A32_FLOAT) { std::memcpy(values,bytes,sizeof(values)); return; }
        if(format==DXGI_FORMAT_R32G32_FLOAT) { std::memcpy(values,bytes,sizeof(float)*2); return; }
        if(format==DXGI_FORMAT_R32_FLOAT || format==DXGI_FORMAT_R32_TYPELESS) {
            std::memcpy(values,bytes,sizeof(float)); return;
        }
        if(format==DXGI_FORMAT_R8G8B8A8_UNORM) {
            for(unsigned n=0;n<4;++n) values[n]=bytes[n]/255.f;
            return;
        }
        if(format==DXGI_FORMAT_R10G10B10A2_UNORM) {
            std::uint32_t packed=0; std::memcpy(&packed,bytes,sizeof(packed));
            for(unsigned n=0;n<3;++n) values[n]=((packed>>(n*10))&1023)/1023.f;
            values[3]=((packed>>30)&3)/3.f; return;
        }
        for(unsigned n=0;n<4;++n) {
            std::uint16_t packed=0; std::memcpy(&packed,bytes+n*2,sizeof(packed));
            values[n]=format==DXGI_FORMAT_R16G16B16A16_FLOAT?half(packed):packed/65535.f;
        }
    }
public:
    HRESULT create(ID3D12Device* device,ID3D12Resource* source,unsigned width,unsigned height,
        unsigned maximumDimension=4096)
    {
        *this={};
        if(!device || !source || !width || !height || !maximumDimension ||
           maximumDimension>D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
           width>maximumDimension || height>maximumDimension) return E_INVALIDARG;
        const auto sourceDesc=source->GetDesc();
        const unsigned bytes=pixelBytes(sourceDesc.Format);
        if(sourceDesc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
           !bytes || sourceDesc.Width!=width ||
           sourceDesc.Height!=height || sourceDesc.DepthOrArraySize!=1 || sourceDesc.MipLevels!=1 ||
           sourceDesc.SampleDesc.Count!=1)
            return E_INVALIDARG;
        CloudReadback candidate;
        device->GetCopyableFootprints(&sourceDesc,0,1,0,&candidate.mFootprint,nullptr,nullptr,&candidate.mBytes);
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=candidate.mBytes; desc.Height=1; desc.DepthOrArraySize=1; desc.MipLevels=1;
        desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        const HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&candidate.mBuffer));
        if(FAILED(hr)) return hr;
        candidate.mWidth=width; candidate.mHeight=height; candidate.mPixelBytes=bytes;
        candidate.mComponents=components(sourceDesc.Format);
        candidate.mFormat=sourceDesc.Format; *this=std::move(candidate); return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* source)
    {
        if(!list || !source || !mBuffer || mRecorded) return E_INVALIDARG;
        D3D12_TEXTURE_COPY_LOCATION src={}; src.pResource=source;
        src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION dst={}; dst.pResource=mBuffer.Get();
        dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint=mFootprint;
        list->CopyTextureRegion(&dst,0,0,0,&src,nullptr); mRecorded=true; return S_OK;
    }
    HRESULT inspect(CloudReadbackStats& stats) const
    { return inspect(stats,nullptr); }
    HRESULT inspect(CloudReadbackStats& stats,CloudReadbackAlphaStats* alpha) const
    { return inspect(stats,alpha,nullptr); }
    HRESULT inspect(CloudReadbackStats& stats,CloudReadbackAlphaStats* alpha,CloudReadbackDepthStats* depth) const
    {
        stats={};
        if(alpha) *alpha={};
        if(depth) *depth={};
        if(!mBuffer || !mRecorded) return E_UNEXPECTED;
        if(alpha && mComponents!=4) return E_INVALIDARG;
        if(depth && mFormat!=DXGI_FORMAT_R32_FLOAT && mFormat!=DXGI_FORMAT_R32_TYPELESS) return E_INVALIDARG;
        void* mapped=nullptr; D3D12_RANGE range={0,static_cast<SIZE_T>(mBytes)};
        const HRESULT hr=mBuffer->Map(0,&range,&mapped); if(FAILED(hr)) return hr;
        for(unsigned y=0;y<mHeight;++y)
        {
            const auto* row=static_cast<const unsigned char*>(mapped)+mFootprint.Offset+
                std::size_t(y)*mFootprint.Footprint.RowPitch;
            for(unsigned x=0;x<mWidth;++x)
            {
                const auto* bytes=row+std::size_t(x)*mPixelBytes;
                float values[4]; decode(mFormat,bytes,values); bool nonzero=false;
                for(unsigned component=0;component<mComponents;++component)
                {
                    const float value=values[component];
                    stats.finite=stats.finite && std::isfinite(value);
                    if(std::isfinite(value)) { stats.minimum=std::min(stats.minimum,value); stats.maximum=std::max(stats.maximum,value); }
                    nonzero=nonzero || std::abs(value)>1e-7f;
                }
                stats.nonzeroPixels+=nonzero;
                if(alpha)
                {
                    alpha->zeroPixels+=values[3]==0.f;
                    alpha->materialPixels+=std::abs(values[3]-.34f)<.01f;
                    alpha->onePixels+=values[3]==1.f;
                }
                if(depth) depth->activePixels+=values[0]<1.f;
                for(unsigned n=0;n<mPixelBytes;++n) { stats.hash^=bytes[n]; stats.hash*=1099511628211ull; }
                ++stats.pixels;
            }
        }
        D3D12_RANGE empty={0,0}; mBuffer->Unmap(0,&empty); return S_OK;
    }

    // Whole-image finite-only predicate for diagnostics which do not consume
    // inspect's hash/min/max/nonzero statistics. Caller must prove retirement.
    // Successful finite=true covers every pixel component, excluding padding;
    // it does NOT establish exact image equality or stage admission.
    HRESULT inspectFinitePixels(bool retired,std::uint64_t& pixels,bool& finite) const
    {
        pixels=0;finite=false;
        if(!retired || !mBuffer || !mRecorded || !mWidth || !mHeight)return E_UNEXPECTED;
        void* mapped=nullptr;const D3D12_RANGE range={0,static_cast<SIZE_T>(mBytes)};
        const HRESULT hr=mBuffer->Map(0,&range,&mapped);if(FAILED(hr))return hr;
        const D3D12_RANGE empty={0,0};
        if(!mapped) {mBuffer->Unmap(0,&empty);return E_UNEXPECTED;}
        bool allFinite=true;
        for(unsigned y=0;y<mHeight && allFinite;++y) {
            const auto* row=static_cast<const unsigned char*>(mapped)+mFootprint.Offset+
                std::size_t(y)*mFootprint.Footprint.RowPitch;
            allFinite=readbackFiniteRow(mFormat,row,mWidth);
        }
        mBuffer->Unmap(0,&empty);
        pixels=std::uint64_t(mWidth)*mHeight;finite=allFinite;return S_OK;
    }

    // Exact same-format whole-image control without hashes or float decoding.
    // Ignore uninitialized footprint row padding, compare EVERY pixel byte.
    // Both owners must remain alive and their fences must have retired.
    HRESULT comparePixelBits(const CloudReadback& other,bool bothRetired,bool& exact) const
    {
        exact=false;
        if(!bothRetired || !mBuffer || !other.mBuffer || !mRecorded || !other.mRecorded)
            return E_UNEXPECTED;
        if(mFormat!=other.mFormat || mWidth!=other.mWidth || mHeight!=other.mHeight ||
           !mPixelBytes || mPixelBytes!=other.mPixelBytes) return E_INVALIDARG;
        const D3D12_RANGE aRange={0,static_cast<SIZE_T>(mBytes)},bRange={0,static_cast<SIZE_T>(other.mBytes)};
        void* a=nullptr; void* b=nullptr;
        HRESULT hr=mBuffer->Map(0,&aRange,&a); if(FAILED(hr)) return hr;
        hr=other.mBuffer->Map(0,&bRange,&b);
        const D3D12_RANGE empty={0,0};
        if(FAILED(hr)) { mBuffer->Unmap(0,&empty); return hr; }
        bool equal=true;
        for(unsigned y=0;y<mHeight && equal;++y) {
            const auto* aRow=static_cast<const unsigned char*>(a)+mFootprint.Offset+
                std::size_t(y)*mFootprint.Footprint.RowPitch;
            const auto* bRow=static_cast<const unsigned char*>(b)+other.mFootprint.Offset+
                std::size_t(y)*other.mFootprint.Footprint.RowPitch;
            equal=std::memcmp(aRow,bRow,std::size_t(mWidth)*mPixelBytes)==0;
        }
        other.mBuffer->Unmap(0,&empty); mBuffer->Unmap(0,&empty);
        exact=equal; return S_OK;
    }

    // Explicit single-pixel intervention control. Every other pixel byte must
    // match; this does NOT relax comparePixelBits or exclude row padding as data.
    HRESULT comparePixelBitsOutsidePoint(const CloudReadback& other,bool bothRetired,
        unsigned x,unsigned bottomY,bool& exact) const
    {
        exact=false;
        if(!bothRetired || !mBuffer || !other.mBuffer || !mRecorded || !other.mRecorded)
            return E_UNEXPECTED;
        if(mFormat!=other.mFormat || mWidth!=other.mWidth || mHeight!=other.mHeight ||
           !mPixelBytes || mPixelBytes!=other.mPixelBytes || x>=mWidth || bottomY>=mHeight)
            return E_INVALIDARG;
        const D3D12_RANGE aRange={0,static_cast<SIZE_T>(mBytes)},bRange={0,static_cast<SIZE_T>(other.mBytes)};
        void* a=nullptr; void* b=nullptr;
        HRESULT hr=mBuffer->Map(0,&aRange,&a); if(FAILED(hr)) return hr;
        hr=other.mBuffer->Map(0,&bRange,&b); const D3D12_RANGE empty={0,0};
        if(FAILED(hr)) { mBuffer->Unmap(0,&empty); return hr; }
        bool equal=true;
        for(unsigned y=0;y<mHeight && equal;++y) {
            const auto* aRow=static_cast<const unsigned char*>(a)+mFootprint.Offset+
                std::size_t(y)*mFootprint.Footprint.RowPitch;
            const auto* bRow=static_cast<const unsigned char*>(b)+other.mFootprint.Offset+
                std::size_t(y)*other.mFootprint.Footprint.RowPitch;
            if(y==mHeight-1-bottomY) {
                const auto before=std::size_t(x)*mPixelBytes,after=before+mPixelBytes;
                equal=std::memcmp(aRow,bRow,before)==0 &&
                    std::memcmp(aRow+after,bRow+after,std::size_t(mWidth)*mPixelBytes-after)==0;
            } else equal=std::memcmp(aRow,bRow,std::size_t(mWidth)*mPixelBytes)==0;
        }
        other.mBuffer->Unmap(0,&empty); mBuffer->Unmap(0,&empty);
        exact=equal; return S_OK;
    }

    // Export the retired diagnostic texture as tightly packed float RGBA.
    // Reversing the rows produces the same bottom-row-first convention as
    // OpenGL glGetTexImage, allowing direct cross-API pixel comparisons.
    HRESULT copyRgba32f(std::vector<float>& pixels,bool bottomRowFirst=false) const
    {
        pixels.clear();
        if(!mBuffer || !mRecorded || !mWidth || !mHeight) return E_UNEXPECTED;
        try { pixels.resize(std::size_t(mWidth)*mHeight*4); }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
        void* mapped=nullptr;
        D3D12_RANGE range={0,static_cast<SIZE_T>(mBytes)};
        const HRESULT hr=mBuffer->Map(0,&range,&mapped);
        if(FAILED(hr)) { pixels.clear(); return hr; }
        for(unsigned y=0;y<mHeight;++y)
        {
            const auto* row=static_cast<const unsigned char*>(mapped)+mFootprint.Offset+
                std::size_t(y)*mFootprint.Footprint.RowPitch;
            const unsigned destinationY=bottomRowFirst?mHeight-1-y:y;
            for(unsigned x=0;x<mWidth;++x)
            {
                float values[4]; decode(mFormat,row+std::size_t(x)*mPixelBytes,values);
                std::copy_n(values,4,pixels.data()+(std::size_t(destinationY)*mWidth+x)*4);
            }
        }
        D3D12_RANGE empty={0,0};
        mBuffer->Unmap(0,&empty);
        return S_OK;
    }

    // Read a bounded diagnostic point without allocating/decoding a full image.
    // Like other exports, caller must prove GPU retirement before mapping.
    HRESULT copyRgbaPixel(unsigned x,unsigned y,std::array<float,4>& pixel,
        bool bottomRowFirst=false) const
    {
        pixel={};
        if(!mBuffer || !mRecorded || mComponents!=4) return E_UNEXPECTED;
        if(x>=mWidth || y>=mHeight) return E_INVALIDARG;
        const unsigned sourceY=bottomRowFirst?mHeight-1-y:y;
        const auto offset=mFootprint.Offset+std::size_t(sourceY)*mFootprint.Footprint.RowPitch+
            std::size_t(x)*mPixelBytes;
        void* mapped=nullptr;
        const D3D12_RANGE range={static_cast<SIZE_T>(offset),static_cast<SIZE_T>(offset+mPixelBytes)};
        const HRESULT hr=mBuffer->Map(0,&range,&mapped); if(FAILED(hr)) return hr;
        float values[4]; decode(mFormat,static_cast<const unsigned char*>(mapped)+offset,values);
        std::copy_n(values,4,pixel.begin());
        const D3D12_RANGE empty={0,0}; mBuffer->Unmap(0,&empty); return S_OK;
    }

    // Typed bounded depth/scalar observation. Do not weaken copyRgbaPixel's
    // four-component contract; whole depth-stencil copies still precede this
    // CPU point read, and the caller must prove fence retirement before mapping.
    HRESULT copyR32fPixel(unsigned x,unsigned y,float& pixel,bool bottomRowFirst=false) const
    {
        pixel=0;
        if(!mBuffer || !mRecorded || mComponents!=1 ||
           (mFormat!=DXGI_FORMAT_R32_FLOAT && mFormat!=DXGI_FORMAT_R32_TYPELESS)) return E_UNEXPECTED;
        if(x>=mWidth || y>=mHeight) return E_INVALIDARG;
        const unsigned sourceY=bottomRowFirst?mHeight-1-y:y;
        const auto offset=mFootprint.Offset+std::size_t(sourceY)*mFootprint.Footprint.RowPitch+
            std::size_t(x)*sizeof(float);
        void* mapped=nullptr;
        const D3D12_RANGE range={static_cast<SIZE_T>(offset),static_cast<SIZE_T>(offset+sizeof(float))};
        const HRESULT hr=mBuffer->Map(0,&range,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(&pixel,static_cast<const unsigned char*>(mapped)+offset,sizeof(float));
        const D3D12_RANGE empty={0,0}; mBuffer->Unmap(0,&empty); return S_OK;
    }

    // Export a retired single-component R32 readback without expanding it to
    // RGBA. Reversing rows matches OpenGL texture readback ordering.
    HRESULT copyR32f(std::vector<float>& pixels,bool bottomRowFirst=false) const
    {
        pixels.clear();
        if(!mBuffer || !mRecorded || !mWidth || !mHeight || mComponents!=1 ||
           (mFormat!=DXGI_FORMAT_R32_FLOAT && mFormat!=DXGI_FORMAT_R32_TYPELESS))
            return E_UNEXPECTED;
        try { pixels.resize(std::size_t(mWidth)*mHeight); }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
        void* mapped=nullptr;
        D3D12_RANGE range={0,static_cast<SIZE_T>(mBytes)};
        const HRESULT hr=mBuffer->Map(0,&range,&mapped);
        if(FAILED(hr)) { pixels.clear(); return hr; }
        for(unsigned y=0;y<mHeight;++y)
        {
            const auto* row=static_cast<const unsigned char*>(mapped)+mFootprint.Offset+
                std::size_t(y)*mFootprint.Footprint.RowPitch;
            const unsigned destinationY=bottomRowFirst?mHeight-1-y:y;
            std::memcpy(pixels.data()+std::size_t(destinationY)*mWidth,row,
                std::size_t(mWidth)*sizeof(float));
        }
        D3D12_RANGE empty={0,0};
        mBuffer->Unmap(0,&empty);
        return S_OK;
    }

    // Validate the scene compositor independently of summary hashes. The
    // inputs and result must be retired RGBA16F readbacks of identical extent.
    // Scene alpha is cleared to one and intentionally excluded from additive
    // writes; RGB is compared against the source sum with an FP16-sized
    // relative tolerance.
    static HRESULT inspectAdditiveRgb(const CloudReadback* const* sources,unsigned sourceCount,
        const CloudReadback& result,
        CloudAdditiveReadbackStats& stats)
    {
        stats={};
        const auto compatible=[&](const CloudReadback& value) {
            return value.mBuffer && value.mRecorded &&
                value.mFormat==DXGI_FORMAT_R16G16B16A16_FLOAT &&
                value.mWidth==result.mWidth && value.mHeight==result.mHeight &&
                value.mPixelBytes==result.mPixelBytes && value.mComponents==4;
        };
        if(!sources || sourceCount<1 || sourceCount>5 || !compatible(result)) return E_INVALIDARG;
        const CloudReadback* reads[6]={};
        for(unsigned n=0;n<sourceCount;++n)
        {
            if(!sources[n] || !compatible(*sources[n])) return E_INVALIDARG;
            reads[n]=sources[n];
        }
        reads[sourceCount]=&result;
        const unsigned readCount=sourceCount+1;
        void* mapped[6]={};
        for(unsigned n=0;n<readCount;++n)
        {
            const D3D12_RANGE range={0,static_cast<SIZE_T>(reads[n]->mBytes)};
            const HRESULT hr=reads[n]->mBuffer->Map(0,&range,&mapped[n]);
            if(FAILED(hr))
            {
                const D3D12_RANGE empty={0,0};
                while(n) reads[--n]->mBuffer->Unmap(0,&empty);
                return hr;
            }
        }
        for(unsigned y=0;y<result.mHeight;++y)
        for(unsigned x=0;x<result.mWidth;++x)
        {
            float values[6][4]={};
            for(unsigned n=0;n<readCount;++n)
            {
                const auto* bytes=static_cast<const unsigned char*>(mapped[n])+
                    reads[n]->mFootprint.Offset+std::size_t(y)*reads[n]->mFootprint.Footprint.RowPitch+
                    std::size_t(x)*reads[n]->mPixelBytes;
                decode(reads[n]->mFormat,bytes,values[n]);
            }
            bool mismatch=false;
            for(unsigned component=0;component<3;++component)
            {
                float expected=0;
                for(unsigned n=0;n<sourceCount;++n) expected+=values[n][component];
                const float error=std::abs(values[sourceCount][component]-expected);
                const float tolerance=std::max(.001f,std::abs(expected)*.001f);
                stats.finite=stats.finite && std::isfinite(expected) &&
                    std::isfinite(values[sourceCount][component]);
                stats.maximumError=std::max(stats.maximumError,error);
                mismatch=mismatch || !std::isfinite(error) || error>tolerance;
            }
            const float alphaError=std::abs(values[sourceCount][3]-1.f);
            stats.finite=stats.finite && std::isfinite(values[sourceCount][3]);
            stats.maximumError=std::max(stats.maximumError,alphaError);
            mismatch=mismatch || !std::isfinite(alphaError) || alphaError>.001f;
            stats.mismatchedPixels+=mismatch;
            ++stats.pixels;
        }
        const D3D12_RANGE empty={0,0};
        for(unsigned n=0;n<readCount;++n) reads[n]->mBuffer->Unmap(0,&empty);
        return S_OK;
    }
    static HRESULT inspectAdditiveRgb(const CloudReadback& sourceA,
        const CloudReadback& sourceB,const CloudReadback& result,
        CloudAdditiveReadbackStats& stats)
    {
        const CloudReadback* sources[]={&sourceA,&sourceB};
        return inspectAdditiveRgb(sources,2,result,stats);
    }
    static HRESULT inspectAdditiveRgb(const CloudReadback& sourceA,
        const CloudReadback& sourceB,const CloudReadback& sourceC,
        const CloudReadback& result,CloudAdditiveReadbackStats& stats)
    {
        const CloudReadback* sources[]={&sourceA,&sourceB,&sourceC};
        return inspectAdditiveRgb(sources,3,result,stats);
    }

    // Independent oracle for the typed WindLight scene compositor. Haze is
    // the opaque base, sun/moon snapshots already contain premultiplied RGB,
    // stars are premultiplied additive, and the separately rendered cloud
    // snapshot is straight-alpha source-over. Scene alpha starts and remains
    // one; RGB is compared with an FP16-sized relative tolerance.
    static HRESULT inspectSpecialSceneRgb(const CloudReadback* const* sources,
        const SpecialSourceKind* kinds,unsigned sourceCount,const CloudReadback& result,
        CloudAdditiveReadbackStats& stats)
    {
        stats={};
        const auto compatible=[&](const CloudReadback& value) {
            return value.mBuffer && value.mRecorded &&
                value.mFormat==DXGI_FORMAT_R16G16B16A16_FLOAT &&
                value.mWidth==result.mWidth && value.mHeight==result.mHeight &&
                value.mPixelBytes==result.mPixelBytes && value.mComponents==4;
        };
        if(!sources || !kinds || sourceCount<1 || sourceCount>5 || !compatible(result))
            return E_INVALIDARG;
        const CloudReadback* reads[6]={};
        for(unsigned n=0;n<sourceCount;++n)
        {
            if(!sources[n] || !compatible(*sources[n]) ||
               (n && static_cast<unsigned>(kinds[n])<=static_cast<unsigned>(kinds[n-1])))
                return E_INVALIDARG;
            reads[n]=sources[n];
        }
        reads[sourceCount]=&result;
        const unsigned readCount=sourceCount+1;
        void* mapped[6]={};
        for(unsigned n=0;n<readCount;++n)
        {
            const D3D12_RANGE range={0,static_cast<SIZE_T>(reads[n]->mBytes)};
            const HRESULT hr=reads[n]->mBuffer->Map(0,&range,&mapped[n]);
            if(FAILED(hr))
            {
                const D3D12_RANGE empty={0,0};
                while(n) reads[--n]->mBuffer->Unmap(0,&empty);
                return hr;
            }
        }
        for(unsigned y=0;y<result.mHeight;++y)
        for(unsigned x=0;x<result.mWidth;++x)
        {
            float values[6][4]={};
            for(unsigned n=0;n<readCount;++n)
            {
                const auto* bytes=static_cast<const unsigned char*>(mapped[n])+
                    reads[n]->mFootprint.Offset+std::size_t(y)*reads[n]->mFootprint.Footprint.RowPitch+
                    std::size_t(x)*reads[n]->mPixelBytes;
                decode(reads[n]->mFormat,bytes,values[n]);
            }
            float expected[3]={};
            for(unsigned n=0;n<sourceCount;++n)
            {
                const float coverage=std::min(1.f,std::max(0.f,values[n][3]));
                switch(kinds[n])
                {
                case SpecialSourceKind::SkyHaze:
                case SpecialSourceKind::SkyStar:
                    for(unsigned c=0;c<3;++c) expected[c]+=values[n][c];
                    break;
                case SpecialSourceKind::SkySun:
                case SpecialSourceKind::SkyMoon:
                    for(unsigned c=0;c<3;++c)
                        expected[c]=values[n][c]+expected[c]*(1.f-coverage);
                    break;
                case SpecialSourceKind::SkyCloud:
                    for(unsigned c=0;c<3;++c)
                        expected[c]=values[n][c]*coverage+expected[c]*(1.f-coverage);
                    break;
                }
            }
            bool mismatch=false;
            for(unsigned c=0;c<3;++c)
            {
                const float error=std::abs(values[sourceCount][c]-expected[c]);
                const float tolerance=std::max(.003f,std::abs(expected[c])*.003f);
                stats.finite=stats.finite && std::isfinite(expected[c]) &&
                    std::isfinite(values[sourceCount][c]);
                stats.maximumError=std::max(stats.maximumError,error);
                mismatch=mismatch || !std::isfinite(error) || error>tolerance;
            }
            const float alphaError=std::abs(values[sourceCount][3]-1.f);
            stats.finite=stats.finite && std::isfinite(values[sourceCount][3]);
            stats.maximumError=std::max(stats.maximumError,alphaError);
            mismatch=mismatch || !std::isfinite(alphaError) || alphaError>.003f;
            stats.mismatchedPixels+=mismatch;
            ++stats.pixels;
        }
        const D3D12_RANGE empty={0,0};
        for(unsigned n=0;n<readCount;++n) reads[n]->mBuffer->Unmap(0,&empty);
        return S_OK;
    }

    // Compare the native presentation mapping against an independent CPU
    // oracle. Source must be retired RGBA16F and result retired RGBA8. The
    // Pixel-centred nearest source-texel mapping and one-code UNORM tolerance
    // exactly match raster SV_Position semantics in SdrPresentConsumer while
    // remaining independent of its shader implementation.
    static HRESULT inspectSdrToneMap(const CloudReadback& source,
        const CloudReadback& result,CloudSdrReadbackStats& stats,
        SdrToneMapConfig toneMap={},float dynamicExposure=1.f)
    {
        stats={};
        if(!source.mBuffer || !source.mRecorded || !result.mBuffer || !result.mRecorded ||
           source.mFormat!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
           result.mFormat!=DXGI_FORMAT_R8G8B8A8_UNORM || !toneMap.valid() ||
           !std::isfinite(dynamicExposure) || dynamicExposure<0.f)
            return E_INVALIDARG;
        void* sourceMapped=nullptr; void* resultMapped=nullptr;
        D3D12_RANGE sourceRange={0,static_cast<SIZE_T>(source.mBytes)};
        HRESULT hr=source.mBuffer->Map(0,&sourceRange,&sourceMapped);
        if(FAILED(hr)) return hr;
        D3D12_RANGE resultRange={0,static_cast<SIZE_T>(result.mBytes)};
        hr=result.mBuffer->Map(0,&resultRange,&resultMapped);
        if(FAILED(hr)) {
            D3D12_RANGE empty={0,0}; source.mBuffer->Unmap(0,&empty); return hr;
        }
        // Independent stock display oracle, evaluated in double rather than
        // calling or sharing the production shader's arithmetic. Tone curves
        // mix in linear space; legacy/NO_POST and diagnostic transfers do not
        // consume the active HDR manual exposure and tonemap controls.
        const auto srgb=[](double value) {
            value=std::clamp(value,0.0,1.0);
            return value<.0031308 ? value*12.92 : 1.055*std::pow(value,1.0/2.4)-.055;
        };
        const auto display=[&](const float* input) {
            std::array<double,3> color{};
            for(unsigned i=0;i<3;++i) color[i]=std::max(double(input[i]),0.0);
            if(toneMap.transfer==SdrTransfer::CapturedLegacySky) {
                for(double& value:color) value=std::clamp(value,0.0,1.0);
            } else if(toneMap.transfer==SdrTransfer::ViewerLegacyNoPost) {
                for(double& value:color) value=1-std::pow(1-srgb(value),double(toneMap.legacyGamma));
            } else if(toneMap.transfer==SdrTransfer::LinearSrgb) {
                for(double& value:color) value=srgb(value);
            } else if(toneMap.transfer==SdrTransfer::DiagnosticReinhard) {
                for(double& value:color) value=std::pow(value/(1+value),1.0/2.2);
            } else {
                for(double& value:color) value*=double(toneMap.manualExposure)*double(dynamicExposure);
                const auto exposed=color;
                if(toneMap.transfer==SdrTransfer::AgxPunchySrgb) {
                    constexpr double insetM[3][3]={
                        {0.842479062253094,0.0784335999999992,0.0792237451477643},
                        {0.0423282422610123,0.878468636469772,0.0791661274605434},
                        {0.0423756549057051,0.0784336,0.879142973793104}};
                    constexpr double outsetM[3][3]={
                        {1.19687900512017,-0.0980208811401368,-0.0990297440797205},
                        {-0.0528968517574562,1.15190312990417,-0.0989611768448433},
                        {-0.0529716355144438,-0.0980434501171241,1.15107367264116}};
                    std::array<double,3> curved{};
                    for(unsigned row=0;row<3;++row) {
                        double ins=0;
                        for(unsigned col=0;col<3;++col) ins+=insetM[row][col]*(exposed[col]*1.30);
                        const double t=(std::clamp(std::log2(std::max(ins,1e-10)),-10.2,2.4)+10.2)/12.6;
                        const double t2=t*t, t4=t2*t2;
                        curved[row]=15.5*t4*t2-40.14*t4*t+31.96*t4-6.868*t2*t+0.4298*t2+0.1191*t-0.00232;
                    }
                    for(unsigned row=0;row<3;++row) {
                        double outC=0;
                        for(unsigned col=0;col<3;++col) outC+=outsetM[row][col]*curved[col];
                        color[row]=std::pow(std::clamp(outC,0.0,1.0),1.45*2.2);
                    }
                    const double luma=0.2126*color[0]+0.7152*color[1]+0.0722*color[2];
                    const double peak=std::max(color[0],std::max(color[1],color[2]));
                    const double st=std::clamp((peak-0.55)/(0.98-0.55),0.0,1.0);
                    const double satBoost=1.0+0.14*(1.0-st*st*(3.0-2.0*st));
                    for(double& value:color) value=std::clamp(luma+(value-luma)*satBoost,0.0,1.0);
                } else if(toneMap.transfer==SdrTransfer::AcesHillSrgb) {
                    constexpr double inputMatrix[3][3]={
                        {.59719,.35458,.04823},{.07600,.90834,.01566},{.02840,.13383,.83777}};
                    constexpr double outputMatrix[3][3]={
                        {1.60475,-.53108,-.07367},{-.10208,1.10813,-.00605},{-.00327,-.07276,1.07602}};
                    std::array<double,3> fit{};
                    for(unsigned row=0;row<3;++row) {
                        double value=0;
                        for(unsigned column=0;column<3;++column) value+=inputMatrix[row][column]*exposed[column];
                        fit[row]=(value*(value+.0245786)-.000090537)/
                            (value*(.983729*value+.4329510)+.238081);
                    }
                    for(unsigned row=0;row<3;++row) {
                        color[row]=0;
                        for(unsigned column=0;column<3;++column) color[row]+=outputMatrix[row][column]*fit[column];
                        color[row]=std::clamp(color[row],0.0,1.0);
                    }
                } else {
                    const double least=std::min(color[0],std::min(color[1],color[2]));
                    const double offset=least<.08?least-6.25*least*least:.04;
                    for(double& value:color) value-=offset;
                    const double peak=std::max(color[0],std::max(color[1],color[2]));
                    constexpr double compression=.8-.04,desaturation=.15;
                    if(peak>=compression) {
                        const double d=1-compression,newPeak=1-d*d/(peak+d-compression);
                        const double grey=1-1/(desaturation*(peak-newPeak)+1);
                        for(double& value:color) {
                            value*=newPeak/peak;
                            value=value*(1-grey)+newPeak*grey;
                        }
                    }
                }
                for(unsigned i=0;i<3;++i) color[i]=srgb(exposed[i]*(1-double(toneMap.tonemapMix))+
                    color[i]*double(toneMap.tonemapMix));
            }
            return color;
        };
        constexpr float tolerance=1.f/255.f+1e-6f;
        for(unsigned y=0;y<result.mHeight;++y)
        for(unsigned x=0;x<result.mWidth;++x)
        {
            const unsigned sx=std::min(source.mWidth-1,static_cast<unsigned>(
                ((std::uint64_t(x)*2u+1u)*source.mWidth)/(std::uint64_t(result.mWidth)*2u)));
            const unsigned sy=std::min(source.mHeight-1,static_cast<unsigned>(
                ((std::uint64_t(y)*2u+1u)*source.mHeight)/(std::uint64_t(result.mHeight)*2u)));
            const auto* sourceBytes=static_cast<const unsigned char*>(sourceMapped)+
                source.mFootprint.Offset+std::size_t(sy)*source.mFootprint.Footprint.RowPitch+
                std::size_t(sx)*source.mPixelBytes;
            const auto* resultBytes=static_cast<const unsigned char*>(resultMapped)+
                result.mFootprint.Offset+std::size_t(y)*result.mFootprint.Footprint.RowPitch+
                std::size_t(x)*result.mPixelBytes;
            float input[4],actual[4]; decode(source.mFormat,sourceBytes,input);
            decode(result.mFormat,resultBytes,actual);
            const auto rgb=display(input);
            for(unsigned component=0;component<4;++component)
            {
                const float expected=component==3?1.f:static_cast<float>(rgb[component]);
                const float error=std::abs(actual[component]-expected);
                stats.finite=stats.finite && std::isfinite(input[component]) &&
                    std::isfinite(actual[component]) && std::isfinite(expected);
                stats.maximumError=std::max(stats.maximumError,error);
                stats.mismatchedChannels+=!std::isfinite(error) || error>tolerance;
            }
            ++stats.pixels;
        }
        D3D12_RANGE empty={0,0};
        result.mBuffer->Unmap(0,&empty); source.mBuffer->Unmap(0,&empty);
        return S_OK;
    }
};
}
