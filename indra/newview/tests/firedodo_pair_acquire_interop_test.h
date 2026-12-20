// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Included inside firedodo_mixed_test after HiddenGL/GL and check/entry helpers.
// Real imported textures and shared fences, not CPU-transfer image fixtures.
inline void testPairAcquireInterop(ID3D12Device* device, ID3D12CommandQueue* queue,
                                  bool commonRelease = false, bool faultCases = false, bool compositionCases = false,
                                  int semaphoreTopology = -1, int loadOrder = -1,
                                  unsigned sharedWidth = 128, unsigned sharedHeight = 128,
                                  bool sizeComparison = false)
{
    require(sharedWidth>0 && sharedWidth<=4096 && sharedHeight>0 && sharedHeight<=4096,
        "bounded shared-texture fixture dimensions");
    require(loadOrder<0 || (semaphoreTopology==0 && !commonRelease && !faultCases && !compositionCases),
        "GL load comparison retains original semaphore topology");
    std::optional<AcquireGLLoad> glLoad;
    if(loadOrder>=0) glLoad.emplace();
    require(semaphoreTopology<0 || (!commonRelease && !faultCases && !compositionCases),
        "semaphore topology comparison uses ordinary returns only");
    LARGE_INTEGER frequency; QueryPerformanceFrequency(&frequency);
    const auto now=[]() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; };
    double acquireSetMs=0, returnSetMs=0, waitMs=0, signalMs=0;
    double glLoadMs=0, submitMs=0, firstSetMs=0, laterSetMs=0;
    unsigned cycleAcquires=0;
    unsigned acquireSetCount=0, returnSetCount=0;
    require(!faultCases || commonRelease,"return fault cases require dedicated return fence");
    require(!compositionCases || commonRelease,"ordered image fixture requires common return");
    std::optional<CommonReturnImage> image;
    if(compositionCases) image.emplace();
    while (glGetError()!=GL_NO_ERROR) {}
    std::cout << "Pair interop GL renderer: " << glGetString(GL_RENDERER) << std::endl;
    const auto glCheck=[](const char* stage)
    {
        const GLenum error=glGetError();
        if (error!=GL_NO_ERROR) std::cerr << "Pair interop GL error " << error << " at " << stage << std::endl;
        require(error==GL_NO_ERROR,stage);
    };
    const auto genSem=entry<PFNGLGENSEMAPHORESEXTPROC>("glGenSemaphoresEXT");
    const auto delSem=entry<PFNGLDELETESEMAPHORESEXTPROC>("glDeleteSemaphoresEXT");
    const auto importSem=entry<PFNGLIMPORTSEMAPHOREWIN32HANDLEEXTPROC>("glImportSemaphoreWin32HandleEXT");
    const auto setValue=entry<PFNGLSEMAPHOREPARAMETERUI64VEXTPROC>("glSemaphoreParameterui64vEXT");
    const auto wait=entry<PFNGLWAITSEMAPHOREEXTPROC>("glWaitSemaphoreEXT");
    const auto signal=entry<PFNGLSIGNALSEMAPHOREEXTPROC>("glSignalSemaphoreEXT");
    const auto genMem=entry<PFNGLCREATEMEMORYOBJECTSEXTPROC>("glCreateMemoryObjectsEXT");
    const auto delMem=entry<PFNGLDELETEMEMORYOBJECTSEXTPROC>("glDeleteMemoryObjectsEXT");
    const auto importMem=entry<PFNGLIMPORTMEMORYWIN32HANDLEEXTPROC>("glImportMemoryWin32HandleEXT");
    const auto storage=entry<PFNGLTEXSTORAGEMEM2DEXTPROC>("glTexStorageMem2DEXT");
    ComPtr<ID3D12Fence> fences[2], completion;
    ComPtr<ID3D12Fence> returnFence;
    GLuint returnSemaphore=0;
    ComPtr<ID3D12CommandAllocator> allocators[2];
    ComPtr<ID3D12GraphicsCommandList> lists[2];
    ComPtr<ID3D12Resource> resources[12];
    ComPtr<ID3D12DescriptorHeap> rtv;
    GLuint semaphores[2]={}, memories[12]={}, textures[12]={};
    GLuint acquireSemaphores[2]={};
    GLenum layouts[12];
    genSem(2,semaphores); genMem(12,memories); glGenTextures(12,textures);
    glCheck("pair interop object names");
    for (unsigned i=0; i<2; ++i)
    {
        check(device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&fences[i])));
        HANDLE handle=nullptr;
        check(device->CreateSharedHandle(fences[i].Get(),nullptr,GENERIC_ALL,nullptr,&handle));
        importSem(semaphores[i],GL_HANDLE_TYPE_D3D12_FENCE_EXT,handle); CloseHandle(handle);
        glCheck("pair interop fence import");
        acquireSemaphores[i]=semaphores[i];
        if (semaphoreTopology==1)
        {
            // Separate GL object, SAME D3D fence and numeric timeline.
            genSem(1,&acquireSemaphores[i]);
            check(device->CreateSharedHandle(fences[i].Get(),nullptr,GENERIC_ALL,nullptr,&handle));
            importSem(acquireSemaphores[i],GL_HANDLE_TYPE_D3D12_FENCE_EXT,handle);
            CloseHandle(handle); glCheck("separate acquire object imports same fence");
        }
        check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocators[i])));
        check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocators[i].Get(),nullptr,IID_PPV_ARGS(&lists[i])));
        check(lists[i]->Close());
    }
    check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&completion)));
    if (commonRelease)
    {
        // Dedicated GL-only signal timeline: producer ready values must never
        // accidentally satisfy a consumer return dependency.
        check(device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&returnFence)));
        HANDLE handle=nullptr;
        check(device->CreateSharedHandle(returnFence.Get(),nullptr,GENERIC_ALL,nullptr,&handle));
        genSem(1,&returnSemaphore);
        importSem(returnSemaphore,GL_HANDLE_TYPE_D3D12_FENCE_EXT,handle);
        CloseHandle(handle);
        glCheck("dedicated pair return fence import");
    }
    D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=12;
    check(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv)));
    const UINT step=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_RESOURCE_DESC td={}; td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width=sharedWidth; td.Height=sharedHeight; td.DepthOrArraySize=td.MipLevels=1; td.SampleDesc.Count=1;
    td.Format=DXGI_FORMAT_R8G8B8A8_UNORM; td.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    for (unsigned i=0; i<12; ++i)
    {
        layouts[i]=GL_LAYOUT_GENERAL_EXT;
        check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_SHARED,&td,D3D12_RESOURCE_STATE_COMMON,
            nullptr,IID_PPV_ARGS(&resources[i])));
        auto handleRT=rtv->GetCPUDescriptorHandleForHeapStart(); handleRT.ptr+=SIZE_T(i)*step;
        device->CreateRenderTargetView(resources[i].Get(),nullptr,handleRT);
        HANDLE handle=nullptr;
        check(device->CreateSharedHandle(resources[i].Get(),nullptr,GENERIC_ALL,nullptr,&handle));
        importMem(memories[i],0,GL_HANDLE_TYPE_D3D12_RESOURCE_EXT,handle);
        glCheck("pair interop memory import");
        glBindTexture(GL_TEXTURE_2D,textures[i]);
        storage(GL_TEXTURE_2D,1,GL_RGBA8,sharedWidth,sharedHeight,memories[i],0);
        CloseHandle(handle);
        glCheck("pair interop texture storage");
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    }
    glBindTexture(GL_TEXTURE_2D,0);
    require(glGetError()==GL_NO_ERROR,"pair acquire imports twelve shared textures");
    unsigned sharedWaits=0, independentWaits=0, cleanupReturns=0;
    unsigned commonSignals=0, cancelledPairs=0, partialPairs=0, completePairs=0;
    unsigned singleAcquires=0, rejectedReturns=0;
    GLuint64 lastReturns[2]={};
    const auto timed=[&](double& sum, auto operation)
    {
        if (semaphoreTopology<0) { operation(); return; }
        const auto start=now(); operation();
        sum+=1000.0*double(now()-start)/double(frequency.QuadPart);
    };
    const auto acquire=[&](unsigned slot, const GLuint64& value, unsigned count, GLuint* ids, GLenum* ls)
    {
        const double before=acquireSetMs;
        timed(acquireSetMs,[&](){setValue(acquireSemaphores[slot],GL_D3D12_FENCE_VALUE_EXT,&value);});
        (cycleAcquires++ ? laterSetMs : firstSetMs)+=acquireSetMs-before;
        timed(waitMs,[&](){wait(acquireSemaphores[slot],0,nullptr,count,ids,ls);});
        ++acquireSetCount;
    };
    const auto cyclesStart=now();
    for (unsigned cycle=0; cycle<18; ++cycle)
    {
        cycleAcquires=0;
        // Deliberately different numeric fence sequences: values from two
        // independent fences must never be compared or substituted.
        const GLuint64 previous[2]={2*cycle,1000+2*cycle};
        const GLuint64 ready[2]={previous[0]+1,previous[1]+1};
        const GLuint64 release[2]={ready[0]+1,ready[1]+1};
        using ReturnModel=firedodo_bridge::CommonReturn;
        const ReturnModel::Generation generations[2]={{0,ready[0]},{1,ready[1]}};
        ReturnModel returnModel(1,cycle+1,generations[0],generations[1]);
        const bool grouped=!faultCases && (compositionCases || (cycle%2)==0);
        // Fault fixture alternates cancellation before second acquire and full
        // acquisition. Never release texture barriers for an unacquired package.
        const unsigned acquired=faultCases && cycle%2==0 ? 1u : 2u;
        if (acquired==1) ++singleAcquires;
        // 0: cancel before either composition, 1: cancel neighbour, 2: full pair.
        const unsigned presented=faultCases ? (cycle/2)%(acquired+1) : cycle%3;
        const GLuint64 returnValue=10000+cycle;
        if (commonRelease)
        {
            if (presented==0) ++cancelledPairs;
            else if (presented==1) ++partialPairs;
            else ++completePairs;
        }
        for (unsigned slot=0; slot<2; ++slot)
        {
            if (cycle)
            {
                if (commonRelease)
                {
                    if (lastReturns[slot]) check(queue->Wait(returnFence.Get(),lastReturns[slot]));
                }
                else check(queue->Wait(fences[slot].Get(),previous[slot]));
            }
            check(allocators[slot]->Reset()); check(lists[slot]->Reset(allocators[slot].Get(),nullptr));
            for (unsigned plane=0; plane<6; ++plane)
            {
                const unsigned i=slot*6+plane;
                D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Transition.pResource=resources[i].Get();
                barrier.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_COMMON;
                barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_RENDER_TARGET;
                lists[slot]->ResourceBarrier(1,&barrier);
                auto handleRT=rtv->GetCPUDescriptorHandleForHeapStart(); handleRT.ptr+=SIZE_T(i)*step;
                const float color[4]={float(10+cycle*7)/255.f,float(20+i*17)/255.f,float(200-cycle*3)/255.f,1};
                lists[slot]->ClearRenderTargetView(handleRT,color,0,nullptr);
                std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
                lists[slot]->ResourceBarrier(1,&barrier);
            }
            check(lists[slot]->Close());
        }
        ID3D12CommandList* submitted[2]={lists[0].Get(),lists[1].Get()};
        if(loadOrder==1) timed(glLoadMs,[&](){glLoad->enqueue(cycle);});
        timed(submitMs,[&]()
        {
            queue->ExecuteCommandLists(2,submitted);
            check(queue->Signal(fences[0].Get(),ready[0])); check(queue->Signal(fences[1].Get(),ready[1]));
        });
        if(loadOrder==0) timed(glLoadMs,[&](){glLoad->enqueue(cycle);});
        firedodo_bridge::LivePairAcquire acquisition; acquisition.enabled=true;
        if (grouped)
        {
            acquire(1,ready[1],12,textures,layouts); ++sharedWaits;
        }
        else for (unsigned slot=0; slot<acquired; ++slot)
        {
            acquire(slot,ready[slot],6,textures+slot*6,layouts); ++independentWaits;
        }
        require(glGetError()==GL_NO_ERROR,"pair acquire semaphore wait");
        if (commonRelease) for (unsigned slot=0;slot<acquired;++slot)
            require(returnModel.acquired(generations[slot]),"model records checked acquisition");
        if (acquired==2)
            require(acquisition.begin(0,1,ready[0],ready[1]),"record acquired pair generations");
        const auto returnSlot=[&](unsigned slot,std::uint64_t generation)
        {
            require(generation==ready[slot],"return exact pair generation");
            timed(returnSetMs,[&](){setValue(semaphores[slot],GL_D3D12_FENCE_VALUE_EXT,&release[slot]);});
            timed(signalMs,[&](){signal(semaphores[slot],0,nullptr,6,textures+slot*6,layouts);});
            ++returnSetCount;
            return glGetError()==GL_NO_ERROR;
        };
        if(image)
        {
            image->begin(cycle);
            const auto present=[&](unsigned slot)
            {
                if(slot>=presented) return firedodo_bridge::LivePresentationOutcome{false,false};
                image->composite(slot,textures[slot*6]);
                require(returnModel.composited(generations[slot]),"record actual GL composite immediately");
                // Alternate pre-next-draw cancellation and post-draw failure.
                const bool postFailure=cycle%2 && slot+1==presented;
                return firedodo_bridge::LivePresentationOutcome{!postFailure,true};
            };
            const auto outcome=firedodo_bridge::presentLivePair(
                [&](){return present(0);},[&](){return acquired==2;},[&](){return present(1);});
            require(outcome.consumed==presented && returnModel.consumedPrefix()==presented,
                "actual composite failure preserves consumed prefix for fallback");
        }
        for (unsigned slot=0; !image && slot<presented; ++slot)
        {
            for (unsigned plane=0; plane<6; ++plane)
            {
                const unsigned i=slot*6+plane;
                std::vector<unsigned char> pixels(size_t(sharedWidth)*sharedHeight*4);
                glBindTexture(GL_TEXTURE_2D,textures[i]);
                glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
                for (size_t pixel=0; pixel<size_t(sharedWidth)*sharedHeight; ++pixel)
                    require(pixels[pixel*4]==10+cycle*7 && pixels[pixel*4+1]==20+i*17 &&
                        pixels[pixel*4+2]==200-cycle*3 && pixels[pixel*4+3]==255,
                        "shared acquisition exposes current D3D12 writes on every plane");
            }
            glBindTexture(GL_TEXTURE_2D,0);
            if (commonRelease) require(returnModel.composited(generations[slot]),
                                      "model records consumed prefix after test readback");
            if (!commonRelease)
            {
                require(returnSlot(slot,ready[slot]),"return composited slot");
                acquisition.released(slot,ready[slot]);
            }
        }
        if (commonRelease)
        {
            ReturnModel::Ticket ticket;
            require(returnModel.seal(99,returnValue,ticket) && ticket.mask==((1u<<acquired)-1),
                    "model seals exactly the acquired generation set");
            // Cleanup after failure bypasses the terminal model ONLY to retire
            // this offline fixture. It must never rehabilitate poisoned state.
            const auto attemptReturn=[&](unsigned fault, bool publish=true)
            {
                if (fault==1) glEnable(0xffffffffu); // earlier error
                if (glGetError()!=GL_NO_ERROR) { returnModel.commit(ticket,false); return false; }
                setValue(returnSemaphore,GL_D3D12_FENCE_VALUE_EXT,&returnValue);
                // Zero is not a generated/imported semaphore object. Invalid
                // layouts are not a reliable fault injection on this driver.
                signal(fault==2 ? 0u : returnSemaphore,0,nullptr,acquired*6,textures,layouts);
                if (fault==3) glEnable(0xffffffffu); // error after valid signal
                if (glGetError()!=GL_NO_ERROR) { returnModel.commit(ticket,false); return false; }
                return !publish || returnModel.commit(ticket,true);
            };
            if (faultCases)
            {
                const auto savedFirst=lastReturns[0], savedSecond=lastReturns[1];
                require(!attemptReturn(cycle%3+1),"injected return error must reject commit");
                ++rejectedReturns;
                ReturnModel::Ticket dependency;
                require(returnModel.phase()==ReturnModel::Phase::Poisoned &&
                        returnModel.pendingMask()==((1u<<acquired)-1) &&
                        !returnModel.dependency(generations[0],dependency) &&
                        !returnModel.canScheduleReuse(generations[0]) &&
                        !returnModel.canScheduleReuse(generations[1]) &&
                        returnModel.consumedPrefix()==presented &&
                        lastReturns[0]==savedFirst && lastReturns[1]==savedSecond,
                        "failed return must preserve ownership and dependencies");
                // No D3D reuse is enqueued after the failure. Drain GL before
                // test-only cleanup; a valid signal may already have executed.
                glFinish(); glCheck("fault recovery drain");
                if (cycle%3!=2)
                    require(returnFence->GetCompletedValue()<returnValue,
                            "precheck/invalid-semaphore failure must not signal return");
                require(attemptReturn(0,false),"test-only cleanup returns acquired resources");
                require(returnModel.phase()==ReturnModel::Phase::Poisoned &&
                        !returnModel.commit(ticket,true),"cleanup must not rehabilitate failed model");
            }
            // Normal fixture: enqueue reuse dependencies BEFORE GL signals.
            // Fault fixture: enqueue only AFTER drained, checked cleanup.
            // Markers on this single queue check progress, not independent
            // queues or asynchronous resource overwrite races.
            for (unsigned slot=0; slot<2; ++slot)
            {
                // An unacquired second package has no new consumer dependency.
                if (slot<acquired) check(queue->Wait(returnFence.Get(),returnValue));
                check(queue->Signal(completion.Get(),cycle*2+slot+1));
            }
            if (!faultCases) require(completion->GetCompletedValue()==cycle*2,
                    "unsignaled common return must block subsequent D3D work");
            if (!faultCases) require(returnFence->GetCompletedValue()<returnValue,
                    "producer signals must not advance the return timeline");
            // Includes every acquired texture, even cancelled/unread outputs.
            if (!faultCases) require(attemptReturn(0),"common pair return signal");
            ++commonSignals;
            if (!faultCases) require(returnModel.pendingMask()==0 &&
                returnModel.consumedPrefix()==presented,"successful return closes ownership without replay");
            const auto unacquiredReturn=lastReturns[1];
            for (unsigned slot=0; slot<acquired; ++slot)
            {
                ReturnModel::Ticket dependency;
                if (!faultCases)
                {
                    require(returnModel.canScheduleReuse(generations[slot]) &&
                            returnModel.dependency(generations[slot],dependency) &&
                            dependency.fence==99 && dependency.value==returnValue,
                            "model publishes dedicated return dependency for exact generation");
                    lastReturns[slot]=dependency.value;
                }
                else lastReturns[slot]=returnValue; // drained fixture cleanup, NOT model recovery
            }
            if (acquired==1) require(lastReturns[1]==unacquiredReturn,
                                    "unacquired package must not inherit common return");
            const ULONGLONG start=GetTickCount64();
            while (completion->GetCompletedValue()<cycle*2+2 && GetTickCount64()-start<5000) Sleep(1);
            require(completion->GetCompletedValue()==cycle*2+2,
                    "both package reuse dependencies complete after common GL return");
            if(image) image->finish(returnModel.consumedPrefix());
            continue;
        }
        require(acquisition.finish([&](unsigned slot,std::uint64_t generation)
        { ++cleanupReturns; return returnSlot(slot,generation); }),"return cancelled pair outputs");
        for (unsigned slot=0; slot<2; ++slot) check(queue->Wait(fences[slot].Get(),release[slot]));
        check(queue->Signal(completion.Get(),cycle+1));
        const ULONGLONG start=GetTickCount64();
        while (completion->GetCompletedValue()<cycle+1 && GetTickCount64()-start<5000) Sleep(1);
        require(completion->GetCompletedValue()==cycle+1,"pair release completion before allocator reuse");
        if(glLoad) glLoad->validate(cycle);
    }
    const double cyclesMs=1000.0*double(now()-cyclesStart)/double(frequency.QuadPart);
    if (semaphoreTopology>=0)
    {
        require(acquireSetCount==27 && returnSetCount==36,"topology comparison identical call counts");
        std::cout<<(sizeComparison ? "[INTEROP-SIZE]" : loadOrder<0 ? "[TOPOLOGY]" : "[GLLOAD]")
            <<" size="<<sharedWidth<<"x"<<sharedHeight<<" separate="<<semaphoreTopology
            <<" submit-after-load="<<loadOrder<<" cycles=18 acquire-count="<<acquireSetCount
            <<" return-count="<<returnSetCount<<" acquire-set-ms="<<acquireSetMs<<" wait-ms="<<waitMs
            <<" return-set-ms="<<returnSetMs<<" signal-ms="<<signalMs<<" drained-cycles-ms="<<cyclesMs
            <<" first-set-ms="<<firstSetMs<<" later-set-ms="<<laterSetMs
            <<" load-enqueue-ms="<<glLoadMs<<" submit-ms="<<submitMs
            <<" (includes readback validation and Sleep(1) completion polling; not viewer frame time)"<<std::endl;
    }
    require(sharedWaits==(faultCases ? 0u : compositionCases ? 18u : 9u) &&
            independentWaits==(faultCases ? 27u : compositionCases ? 0u : 18u) && cleanupReturns==(commonRelease ? 0u : 18u),
            "shared/independent/cancel coverage");
    if (commonRelease)
    {
        if (faultCases) require(singleAcquires==9 && rejectedReturns==18 && commonSignals==18,
                                "early acquire cancellation and three error modes covered");
        else require(commonSignals==18 && cancelledPairs==6 && partialPairs==6 && completePairs==6,
                "common release full/partial/cancel coverage");
        delSem(1,&returnSemaphore);
    }
    if (semaphoreTopology==1) delSem(2,acquireSemaphores);
    glDeleteTextures(12,textures); delMem(12,memories); delSem(2,semaphores);
    require(glGetError()==GL_NO_ERROR,"pair acquisition resource cleanup");
    if(image) std::cout<<"[PASS] Common return ordered GL composition: 18 image comparisons, order/replay controls, "
        <<(faultCases ? "partial acquisition and poisoned-return cleanup" : "one shared acquire and one shared return")<<std::endl;
    std::cout << (faultCases ?
        "[PASS] Common return faults: 9 early-acquire cancellations, 18 pre/signal/post errors, unpublished failure ownership and drained cleanup" : commonRelease ?
        "[PASS] Common pair return interop: dedicated fence, 12 textures, 18 generations, full/partial/cancel, both reuse dependencies" :
        "[PASS] Pair acquire real GL/D3D12 interop: 12 textures, 18 generations, shared/separate waits, full/partial/cancel returns") << std::endl;
}
