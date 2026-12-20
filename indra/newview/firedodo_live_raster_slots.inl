// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Included by firedodo_render_bridge.cpp after the live-raster size helpers.
// A slot owns target-specific D3D12 storage, scheduling state and GL imports.
class FiredodoScopedGLSceneTimer
{
    FiredodoLiveGBuffer::RasterSlot* active=nullptr;
public:
    explicit FiredodoScopedGLSceneTimer(FiredodoLiveGBuffer::RasterSlot& slot)
    {
        auto& perf=firedodo_perf::state();
        firedodo_perf::Scope cpuTimer(perf.handoff(firedodo_perf::HandoffStage::TimerBegin));
        if(!perf.collectGLTimestamps() || !glQueryCounter || !glGetQueryObjectui64v || !glGetQueryObjectiv) return;
        if(slot.glTimerPending)
        {
            GLint available=0;
            glGetQueryObjectiv(slot.glTimerQueries[1],GL_QUERY_RESULT_AVAILABLE,&available);
            if(!available) return; // never block or overwrite an in-flight query
            GLuint64 start=0,end=0;
            glGetQueryObjectui64v(slot.glTimerQueries[0],GL_QUERY_RESULT,&start);
            glGetQueryObjectui64v(slot.glTimerQueries[1],GL_QUERY_RESULT,&end);
            if(slot.glTimerEpoch==perf.epoch && end>=start) perf.glWaitResolveGPU.add(double(end-start)/1.e6);
            slot.glTimerPending=false;
        }
        if(!slot.glTimerQueries[0])
        {
            GLint bits=0; glGetQueryiv(GL_TIMESTAMP,GL_QUERY_COUNTER_BITS,&bits);
            if(!bits) return;
            glGenQueries(2,slot.glTimerQueries);
        }
        if(!slot.glTimerQueries[0] || !slot.glTimerQueries[1]) return;
        active=&slot; slot.glTimerEpoch=perf.epoch;
        glQueryCounter(slot.glTimerQueries[0],GL_TIMESTAMP);
    }
    ~FiredodoScopedGLSceneTimer()
    {
        firedodo_perf::Scope cpuTimer(firedodo_perf::state().handoff(firedodo_perf::HandoffStage::TimerEnd));
        if(active) { glQueryCounter(active->glTimerQueries[1],GL_TIMESTAMP); active->glTimerPending=true; }
    }
};

static void destroyLiveRasterStorageGL(FiredodoLiveGBuffer::RasterSlot& slot)
{
    const PFNGLDELETEMEMORYOBJECTSEXTPROC deleteMemoryObjects =
        reinterpret_cast<PFNGLDELETEMEMORYOBJECTSEXTPROC>(wglGetProcAddress("glDeleteMemoryObjectsEXT"));
    for (UINT i = 0; i < 6; ++i)
    {
        if (slot.glTextures[i]) glDeleteTextures(1, &slot.glTextures[i]);
        if (slot.glMemories[i] && deleteMemoryObjects) deleteMemoryObjects(1, &slot.glMemories[i]);
        slot.glTextures[i] = slot.glMemories[i] = 0;
    }
}

static void destroyLiveRasterInteropGL(FiredodoLiveGBuffer::RasterSlot& slot)
{
    if(slot.glTimerQueries[0]) glDeleteQueries(2,slot.glTimerQueries);
    slot.glTimerQueries[0]=slot.glTimerQueries[1]=0; slot.glTimerPending=false;
    const PFNGLDELETESEMAPHORESEXTPROC deleteSemaphores =
        reinterpret_cast<PFNGLDELETESEMAPHORESEXTPROC>(wglGetProcAddress("glDeleteSemaphoresEXT"));
    if (slot.glSemaphore && deleteSemaphores) deleteSemaphores(1, &slot.glSemaphore);
    slot.glSemaphore = 0;
}

static bool liveCommonReturnContextMatches(const FiredodoLiveGBuffer& live)
{
    return live.commonReturnContext && live.commonReturnContext==wglGetCurrentContext() &&
        live.commonReturnContextRevision==llgl_context::revision();
}

static bool ensureLiveCommonReturnFence(FiredodoLiveGBuffer& live)
{
    if (live.commonReturnSemaphore) return liveCommonReturnContextMatches(live);
    if (!wglGetCurrentContext() || glGetError()!=GL_NO_ERROR) return false;
    const auto gen=reinterpret_cast<PFNGLGENSEMAPHORESEXTPROC>(wglGetProcAddress("glGenSemaphoresEXT"));
    const auto import=reinterpret_cast<PFNGLIMPORTSEMAPHOREWIN32HANDLEEXTPROC>(wglGetProcAddress("glImportSemaphoreWin32HandleEXT"));
    const auto del=reinterpret_cast<PFNGLDELETESEMAPHORESEXTPROC>(wglGetProcAddress("glDeleteSemaphoresEXT"));
    if (!gen || !import || !del) return false;
    FiredodoLiveGBuffer::Com<ID3D12Fence> fence;
    if (FAILED(live.device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&fence)))) return false;
    HANDLE handle=nullptr;
    if (FAILED(live.device->CreateSharedHandle(fence.Get(),nullptr,GENERIC_ALL,nullptr,&handle))) return false;
    GLuint semaphore=0; gen(1,&semaphore);
    if (semaphore) import(semaphore,GL_HANDLE_TYPE_D3D12_FENCE_EXT,handle);
    CloseHandle(handle);
    if (!semaphore || glGetError()!=GL_NO_ERROR)
    { if (semaphore) del(1,&semaphore); return false; }
    live.commonReturnFence=std::move(fence); live.commonReturnSemaphore=semaphore;
    live.commonReturnContext=wglGetCurrentContext();
    live.commonReturnContextRevision=llgl_context::revision();
    return true;
}

// One synchronous alpha-pair scope; no resource destruction or slot reuse may
// intervene between acquisition and this checked return. Failures stay poisoned.
static bool finishLiveCommonReturn(FiredodoLiveGBuffer& live)
{
    if (!live.commonReturn) return true;
    auto& model=*live.commonReturn;
    auto& perf=firedodo_perf::state();
    firedodo_perf::Scope cpu(perf.commonReturnCPU);
    const auto fail=[&]()
    {
        model.poison(); live.submissionPoisoned=true;
        if (liveCommonReturnContextMatches(live)) glFinish();
        if (perf.enabled) ++perf.commonReturnFailures;
        return false;
    };
    if (!liveCommonReturnContextMatches(live) || live.submissionPoisoned ||
        model.phase()==firedodo_bridge::CommonReturn::Phase::Poisoned ||
        live.commonReturnSequence==~U64(0)) return fail();
    firedodo_bridge::CommonReturn::Ticket ticket;
    if (!model.seal(1,++live.commonReturnSequence,ticket)) return fail();
    GLuint textures[12]{}; GLenum layouts[12]{}; unsigned count=0;
    for (unsigned i=0;i<2;++i)
    {
        const auto generation=live.commonReturnGenerations[i];
        if (generation.slot>=live.rasterSlotCount) return fail();
        const auto& slot=live.rasters[generation.slot];
        if (slot.d3dReadyValue!=generation.ready || !slot.commonReturnLeased) return fail();
        if (!(ticket.mask&(1u<<i))) continue;
        for (GLuint texture : slot.glTextures)
        {
            if (!texture) return fail();
            textures[count]=texture; layouts[count++]=GL_LAYOUT_GENERAL_EXT;
        }
    }
    if (count)
    {
        const auto set=reinterpret_cast<PFNGLSEMAPHOREPARAMETERUI64VEXTPROC>(wglGetProcAddress("glSemaphoreParameterui64vEXT"));
        const auto signal=reinterpret_cast<PFNGLSIGNALSEMAPHOREEXTPROC>(wglGetProcAddress("glSignalSemaphoreEXT"));
        if (!set || !signal || glGetError()!=GL_NO_ERROR) return fail();
        const GLuint64 value=ticket.value;
        firedodo_perf::measureReleaseSignal(
            [&]() { set(live.commonReturnSemaphore,GL_D3D12_FENCE_VALUE_EXT,&value); },
            [&]() { signal(live.commonReturnSemaphore,0,nullptr,count,textures,layouts); });
        firedodo_perf::measureReleaseFlush([]() { glFlush(); });
        if (glGetError()!=GL_NO_ERROR) return fail();
    }
    if (!model.commit(ticket,true)) return fail();
    for (unsigned i=0;i<2;++i)
    {
        const auto generation=live.commonReturnGenerations[i];
        auto& slot=live.rasters[generation.slot];
        firedodo_bridge::CommonReturn::Ticket dependency;
        if (!model.canScheduleReuse(generation)) return fail();
        if (model.dependency(generation,dependency))
        {
            slot.consumerFence=live.commonReturnFence; slot.glReleaseValue=dependency.value;
            // The checked common signal has returned this acquisition too.
            // Never let pair-acquire cleanup issue a second independent return.
            live.pairAcquire.released(generation.slot,generation.ready);
        }
        slot.presentationLeased=false;
        slot.havePresentationTransforms=false;
        slot.commonReturnLeased=false;
    }
    if (perf.enabled)
    {
        if (ticket.mask==3) ++perf.commonReturnPairs;
        else if (ticket.mask) ++perf.commonReturnPartial;
    }
    live.commonReturn.reset();
    return true;
}

static void destroyLiveCommonReturnGL(FiredodoLiveGBuffer& live)
{
    if (live.commonReturnSemaphore && liveCommonReturnContextMatches(live))
    {
        const auto del=reinterpret_cast<PFNGLDELETESEMAPHORESEXTPROC>(wglGetProcAddress("glDeleteSemaphoresEXT"));
        if (del) del(1,&live.commonReturnSemaphore);
        live.commonReturnSemaphore=0;
    }
}

static bool createLiveRasterStorage(FiredodoLiveGBuffer& live, UINT width, UINT height,
                                    FiredodoLiveGBuffer::RasterSlot& slot,
                                    const char*& failureStage, HRESULT& hr)
{
    failureStage = nullptr;
    hr = S_OK;
    const PFNGLCREATEMEMORYOBJECTSEXTPROC createMemoryObjects =
        reinterpret_cast<PFNGLCREATEMEMORYOBJECTSEXTPROC>(wglGetProcAddress("glCreateMemoryObjectsEXT"));
    const PFNGLIMPORTMEMORYWIN32HANDLEEXTPROC importMemory =
        reinterpret_cast<PFNGLIMPORTMEMORYWIN32HANDLEEXTPROC>(wglGetProcAddress("glImportMemoryWin32HandleEXT"));
    const PFNGLTEXSTORAGEMEM2DEXTPROC textureStorageMemory =
        reinterpret_cast<PFNGLTEXSTORAGEMEM2DEXTPROC>(wglGetProcAddress("glTexStorageMem2DEXT"));
    if (!live.device || !width || !height || !createMemoryObjects || !importMemory || !textureStorageMemory)
    {
        failureStage = "live raster slot prerequisites";
        hr = E_NOINTERFACE;
        return false;
    }

    HANDLE handles[6] = {};
    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC colorDesc = {};
    colorDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    colorDesc.Width = width;
    colorDesc.Height = height;
    colorDesc.DepthOrArraySize = 1;
    colorDesc.MipLevels = 1;
    colorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    colorDesc.SampleDesc.Count = 1;
    colorDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    colorDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    for (UINT i = 0; i < 3 && !failureStage; ++i)
    {
        if (FAILED(hr = live.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED, &colorDesc,
                D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(slot.colors[i].ReleaseAndGetAddressOf()))) || !slot.colors[i] ||
            FAILED(hr = live.device->CreateSharedHandle(slot.colors[i].Get(), nullptr, GENERIC_ALL, nullptr, &handles[i])) || !handles[i])
        {
            failureStage = "live raster slot color creation";
        }
    }
    D3D12_RESOURCE_DESC motionDesc = colorDesc;
    motionDesc.Format = DXGI_FORMAT_R32G32_FLOAT;
    if (!failureStage &&
        (FAILED(hr = live.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED, &motionDesc,
            D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(slot.motion.ReleaseAndGetAddressOf()))) || !slot.motion ||
         FAILED(hr = live.device->CreateSharedHandle(slot.motion.Get(), nullptr, GENERIC_ALL, nullptr, &handles[3])) || !handles[3]))
    {
        failureStage = "live raster slot motion creation";
    }
    D3D12_RESOURCE_DESC depthDesc = colorDesc;
    depthDesc.Format = DXGI_FORMAT_R32_FLOAT;
    depthDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE depthClear = {};
    depthClear.Format = DXGI_FORMAT_R32_FLOAT;
    depthClear.Color[0] = 1.f;
    if (!failureStage &&
        (FAILED(hr = live.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED, &depthDesc,
            D3D12_RESOURCE_STATE_COMMON, &depthClear, IID_PPV_ARGS(slot.depth.ReleaseAndGetAddressOf()))) || !slot.depth ||
         FAILED(hr = live.device->CreateSharedHandle(slot.depth.Get(), nullptr, GENERIC_ALL, nullptr, &handles[4])) || !handles[4]))
    {
        failureStage = "live raster slot surface depth creation";
    }
    D3D12_RESOURCE_DESC depthStencilDesc = colorDesc;
    depthStencilDesc.Format = DXGI_FORMAT_D32_FLOAT;
    depthStencilDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_CLEAR_VALUE depthStencilClear = {};
    depthStencilClear.Format = DXGI_FORMAT_D32_FLOAT;
    depthStencilClear.DepthStencil.Depth = 1.f;
    if (!failureStage &&
        (FAILED(hr = live.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &depthStencilDesc,
            D3D12_RESOURCE_STATE_COMMON, &depthStencilClear,
            IID_PPV_ARGS(slot.depthStencil.ReleaseAndGetAddressOf()))) || !slot.depthStencil))
    {
        failureStage = "live raster slot private depth-stencil creation";
    }
    D3D12_RESOURCE_DESC hybridDesc = colorDesc;
    hybridDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    if (!failureStage &&
        (FAILED(hr = live.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED, &hybridDesc,
            D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(slot.hybrid.ReleaseAndGetAddressOf()))) || !slot.hybrid ||
         FAILED(hr = live.device->CreateSharedHandle(slot.hybrid.Get(), nullptr, GENERIC_ALL, nullptr, &handles[5])) || !handles[5]))
    {
        failureStage = "live raster slot hybrid creation";
    }

    if (!failureStage)
    {
        D3D12_DESCRIPTOR_HEAP_DESC rtvDesc = {};
        rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvDesc.NumDescriptors = 5;
        D3D12_DESCRIPTOR_HEAP_DESC dsvDesc = {};
        dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dsvDesc.NumDescriptors = 1;
        D3D12_DESCRIPTOR_HEAP_DESC hybridHeapDesc = {};
        hybridHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        hybridHeapDesc.NumDescriptors = 6;
        hybridHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (FAILED(hr = live.device->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(slot.rtv.ReleaseAndGetAddressOf()))) || !slot.rtv ||
            FAILED(hr = live.device->CreateDescriptorHeap(&dsvDesc, IID_PPV_ARGS(slot.dsv.ReleaseAndGetAddressOf()))) || !slot.dsv ||
            FAILED(hr = live.device->CreateDescriptorHeap(&hybridHeapDesc,
                IID_PPV_ARGS(slot.hybridSrvUav.ReleaseAndGetAddressOf()))) || !slot.hybridSrvUav)
        {
            failureStage = "live raster slot descriptor heaps";
        }
    }
    if (!failureStage)
    {
        const UINT rtvStep = live.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        auto rtvHandle = slot.rtv->GetCPUDescriptorHandleForHeapStart();
        for (UINT i = 0; i < 3; ++i)
        {
            auto handle = rtvHandle;
            handle.ptr += static_cast<SIZE_T>(i) * rtvStep;
            live.device->CreateRenderTargetView(slot.colors[i].Get(), nullptr, handle);
        }
        D3D12_RENDER_TARGET_VIEW_DESC motionRtv = {};
        motionRtv.Format = DXGI_FORMAT_R32G32_FLOAT;
        motionRtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        rtvHandle.ptr += static_cast<SIZE_T>(3) * rtvStep;
        live.device->CreateRenderTargetView(slot.motion.Get(), &motionRtv, rtvHandle);
        D3D12_RENDER_TARGET_VIEW_DESC depthRtv = {};
        depthRtv.Format = DXGI_FORMAT_R32_FLOAT;
        depthRtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        rtvHandle.ptr += rtvStep;
        live.device->CreateRenderTargetView(slot.depth.Get(), &depthRtv, rtvHandle);
        D3D12_DEPTH_STENCIL_VIEW_DESC depthDsv = {};
        depthDsv.Format = DXGI_FORMAT_D32_FLOAT;
        depthDsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        live.device->CreateDepthStencilView(slot.depthStencil.Get(), &depthDsv,
                                             slot.dsv->GetCPUDescriptorHandleForHeapStart());

        D3D12_SHADER_RESOURCE_VIEW_DESC inputSrv = {};
        inputSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        inputSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        inputSrv.Texture2D.MipLevels = 1;
        const DXGI_FORMAT formats[5] = { DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM,
                                         DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R32G32_FLOAT,
                                         DXGI_FORMAT_R32_FLOAT };
        ID3D12Resource* inputs[5] =
            { slot.colors[0].Get(), slot.colors[1].Get(), slot.colors[2].Get(), slot.motion.Get(), slot.depth.Get() };
        auto inputHandle = slot.hybridSrvUav->GetCPUDescriptorHandleForHeapStart();
        const UINT inputStep = live.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        for (UINT i = 0; i < 5; ++i)
        {
            inputSrv.Format = formats[i];
            live.device->CreateShaderResourceView(inputs[i], &inputSrv, inputHandle);
            inputHandle.ptr += inputStep;
        }
        D3D12_UNORDERED_ACCESS_VIEW_DESC outputUav = {};
        outputUav.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        outputUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        live.device->CreateUnorderedAccessView(slot.hybrid.Get(), nullptr, &outputUav, inputHandle);
    }

    GLint savedTexture = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &savedTexture);
    if (!failureStage)
    {
        while (glGetError() != GL_NO_ERROR) {}
        const GLenum formats[6] = { GL_RGBA8, GL_RGBA8, GL_RGBA8, GL_RG32F, GL_R32F, GL_RGBA8 };
        for (UINT i = 0; i < 6; ++i)
        {
            createMemoryObjects(1, &slot.glMemories[i]);
            importMemory(slot.glMemories[i], 0, GL_HANDLE_TYPE_D3D12_RESOURCE_EXT, handles[i]);
            glGenTextures(1, &slot.glTextures[i]);
            glBindTexture(GL_TEXTURE_2D, slot.glTextures[i]);
            textureStorageMemory(GL_TEXTURE_2D, 1, formats[i], width, height, slot.glMemories[i], 0);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        }
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(savedTexture));
        if (glGetError() != GL_NO_ERROR)
        {
            failureStage = "live raster slot GL imports";
            hr = E_FAIL;
        }
    }
    for (HANDLE& handle : handles)
    {
        if (handle) { CloseHandle(handle); handle = nullptr; }
    }
    if (!failureStage && !live.initializeRasterSlot(slot))
    {
        failureStage = "live raster slot scheduler creation";
        hr = E_FAIL;
    }
    if (failureStage)
    {
        destroyLiveRasterStorageGL(slot);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(savedTexture));
        return false;
    }
    return true;
}

static bool createLiveRasterInterop(FiredodoLiveGBuffer& live, FiredodoLiveGBuffer::RasterSlot& slot,
                                    const char*& failureStage, HRESULT& hr)
{
    failureStage = nullptr;
    hr = S_OK;
    const PFNGLGENSEMAPHORESEXTPROC generateSemaphores =
        reinterpret_cast<PFNGLGENSEMAPHORESEXTPROC>(wglGetProcAddress("glGenSemaphoresEXT"));
    const PFNGLIMPORTSEMAPHOREWIN32HANDLEEXTPROC importSemaphore =
        reinterpret_cast<PFNGLIMPORTSEMAPHOREWIN32HANDLEEXTPROC>(wglGetProcAddress("glImportSemaphoreWin32HandleEXT"));
    if (!generateSemaphores || !importSemaphore)
    {
        failureStage = "live raster slot semaphore entry points";
        hr = E_NOINTERFACE;
        return false;
    }
    HANDLE handle = nullptr;
    if (FAILED(hr = live.device->CreateFence(0, D3D12_FENCE_FLAG_SHARED,
                                              IID_PPV_ARGS(slot.interopFence.ReleaseAndGetAddressOf()))) || !slot.interopFence ||
        FAILED(hr = live.device->CreateSharedHandle(slot.interopFence.Get(), nullptr, GENERIC_ALL, nullptr, &handle)) || !handle)
    {
        failureStage = "live raster slot shared fence creation";
    }
    else
    {
        while (glGetError() != GL_NO_ERROR) {}
        generateSemaphores(1, &slot.glSemaphore);
        importSemaphore(slot.glSemaphore, GL_HANDLE_TYPE_D3D12_FENCE_EXT, handle);
        if (!slot.glSemaphore || glGetError() != GL_NO_ERROR)
        {
            failureStage = "live raster slot shared fence import";
            hr = E_FAIL;
        }
    }
    if (handle) CloseHandle(handle);
    if (failureStage)
    {
        destroyLiveRasterInteropGL(slot);
        slot.interopFence.Reset();
        return false;
    }
    slot.interopValue = slot.interopFence->GetCompletedValue();
    return true;
}

static void swapLiveRasterStorage(FiredodoLiveGBuffer::RasterSlot& target,
                                  FiredodoLiveGBuffer::RasterSlot& replacement)
{
    std::swap(target.allocator, replacement.allocator);
    std::swap(target.list, replacement.list);
    for (UINT i = 0; i < 3; ++i) std::swap(target.colors[i], replacement.colors[i]);
    std::swap(target.motion, replacement.motion);
    std::swap(target.depth, replacement.depth);
    std::swap(target.depthStencil, replacement.depthStencil);
    std::swap(target.hybrid, replacement.hybrid);
    std::swap(target.readback, replacement.readback);
    std::swap(target.motionReadback, replacement.motionReadback);
    std::swap(target.rtv, replacement.rtv);
    std::swap(target.dsv, replacement.dsv);
    std::swap(target.hybridSrvUav, replacement.hybridSrvUav);
    std::swap(target.footprint, replacement.footprint);
    std::swap(target.motionFootprint, replacement.motionFootprint);
    std::swap(target.readbackBytes, replacement.readbackBytes);
    std::swap(target.motionReadbackBytes, replacement.motionReadbackBytes);
    for (UINT i = 0; i < 6; ++i)
    {
        std::swap(target.glMemories[i], replacement.glMemories[i]);
        std::swap(target.glTextures[i], replacement.glTextures[i]);
    }
}

// Replace all retained raster slots transactionally. Per-slot fences and all
// generation-wide geometry, material, pipeline and history state stay alive.
static bool resizeLiveGBufferRaster(FiredodoLiveGBuffer& live, UINT width, UINT height,
                                    const char*& failureStage, HRESULT& hr)
{
    failureStage = nullptr;
    hr = S_OK;
    if (live.commonReturn || live.submissionPoisoned ||
        (live.commonReturnSemaphore && !liveCommonReturnContextMatches(live)) ||
        !live.device || !width || !height || !live.ready())
    {
        failureStage = "live raster resize prerequisites";
        hr = E_PENDING;
        return false;
    }
    for (const auto& slot : live.rasters)
    {
        if (slot.samplePending)
        {
            failureStage = "live raster resize sample pending";
            hr = E_PENDING;
            return false;
        }
    }
    std::array<FiredodoLiveGBuffer::RasterSlot, FiredodoLiveGBuffer::rasterSlotCount> replacements;
    for (UINT i = 0; i < FiredodoLiveGBuffer::rasterSlotCount; ++i)
    {
        if (!createLiveRasterStorage(live, width, height, replacements[i], failureStage, hr))
        {
            for (auto& replacement : replacements) destroyLiveRasterStorageGL(replacement);
            return false;
        }
    }
    glFinish();
    for (UINT i = 0; i < FiredodoLiveGBuffer::rasterSlotCount; ++i)
    {
        auto& slot = live.rasters[i];
        destroyLiveRasterStorageGL(slot);
        swapLiveRasterStorage(slot, replacements[i]);
        slot.completionValue = 0;
        slot.d3dReadyValue = slot.glReleaseValue = slot.glWaitedValue = 0;
        slot.producerGLWaitValue = 0;
        slot.consumerFence.Reset(); slot.producerGLWaitFence.Reset();
        slot.commonReturnLeased=false;
        slot.interopValue = slot.interopFence ? slot.interopFence->GetCompletedValue() : 0;
        slot.samplePending = false;
        slot.presentationTransforms.clear();
        slot.havePresentationTransforms = false;
        slot.hybridValidity.invalidate();
        slot.viewportScale[0] = slot.viewportScale[1] = 1.f;
    }
    live.rasterWidth = width;
    live.rasterHeight = height;
    live.nextRasterSlot = 0;
    live.visibleCompositeLogged = false;
    live.screenCompositeLogged = false;
    ++live.rasterResizes;
    return true;
}
