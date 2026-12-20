// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Scheduling experiment only: real GL-signaled fences and D3D12 buffer copies.
// No shared textures or viewer alpha composition are modeled here.
inline void testDelayedReturnQueueChain(ID3D12Device* device, ID3D12CommandQueue* queue)
{
    using namespace firedodo_bridge;
    const auto gen=entry<PFNGLGENSEMAPHORESEXTPROC>("glGenSemaphoresEXT");
    const auto del=entry<PFNGLDELETESEMAPHORESEXTPROC>("glDeleteSemaphoresEXT");
    const auto import=entry<PFNGLIMPORTSEMAPHOREWIN32HANDLEEXTPROC>("glImportSemaphoreWin32HandleEXT");
    const auto set=entry<PFNGLSEMAPHOREPARAMETERUI64VEXTPROC>("glSemaphoreParameterui64vEXT");
    const auto signal=entry<PFNGLSIGNALSEMAPHOREEXTPROC>("glSignalSemaphoreEXT");
    require(glGetError()==GL_NO_ERROR,"queue chain begins with clean GL status");
    HANDLE event=CreateEvent(nullptr,FALSE,FALSE,nullptr);
    require(event!=nullptr,"queue chain completion event");
    const auto completed=[&](ID3D12Fence* fence)
    {
        check(fence->SetEventOnCompletion(1,event));
        require(WaitForSingleObject(event,5000)==WAIT_OBJECT_0 &&
            fence->GetCompletedValue()==1,"queue chain completes within bounded timeout");
    };
    // Modes 2/3 are test-only relaxed pair admission, with either member's
    // consumer return withheld. Production admission remains unchanged.
    for (unsigned first=0;first<3;++first) for (unsigned mode=0;mode<4;++mode)
    {
        const bool releasedOnly=mode==1, pendingPair=mode>=2;
        ComPtr<ID3D12Fence> returns[3], done[3], controlDone;
        ComPtr<ID3D12Resource> upload, outputs[3];
        ComPtr<ID3D12CommandAllocator> allocators[3];
        ComPtr<ID3D12GraphicsCommandList> lists[3];
        ComPtr<ID3D12CommandQueue> controlQueue;
        D3D12_COMMAND_QUEUE_DESC qd={}; qd.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
        check(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&controlQueue)));
        check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&controlDone)));
        D3D12_RESOURCE_DESC bd={}; bd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        bd.Width=12; bd.Height=bd.DepthOrArraySize=bd.MipLevels=1;
        bd.SampleDesc.Count=1; bd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&bd,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload)));
        const unsigned payload=0x12340000u+first*16+mode*3;
        const unsigned payloads[3]={payload,payload+1,payload+2};
        void* mapped=nullptr; D3D12_RANGE empty={0,0};
        check(upload->Map(0,&empty,&mapped)); std::memcpy(mapped,payloads,sizeof(payloads)); upload->Unmap(0,nullptr);
        GLuint sem[3]={}; gen(3,sem);
        for (unsigned i=0;i<3;++i)
        {
            check(device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&returns[i])));
            check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&done[i])));
            HANDLE shared=nullptr;
            check(device->CreateSharedHandle(returns[i].Get(),nullptr,GENERIC_ALL,nullptr,&shared));
            import(sem[i],GL_HANDLE_TYPE_D3D12_FENCE_EXT,shared); CloseHandle(shared);
            heap.Type=D3D12_HEAP_TYPE_READBACK;
            check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&bd,
                D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&outputs[i])));
            check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocators[i])));
            check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocators[i].Get(),nullptr,IID_PPV_ARGS(&lists[i])));
            lists[i]->CopyBufferRegion(outputs[i].Get(),0,upload.Get(),i*4,4);
            check(lists[i]->Close());
        }
        require(glGetError()==GL_NO_ERROR,"queue chain fence imports");
        const auto returned=[&](unsigned i) { return returns[i]->GetCompletedValue()==1; };
        const auto pair=planLiveRasterPair(3,first,[](unsigned){return true;},returned,[](unsigned){return false;});
        require(!pair.valid,"all delayed returns reject initial pair");
        const auto selection=selectLiveRasterSlot(3,first,[](unsigned){return true;},returned,releasedOnly);
        require(selection.choice==(releasedOnly ? LiveRasterSlotChoice::ReleaseDeferred : LiveRasterSlotChoice::PendingRelease),
            "production selector distinguishes deferred and queued fallback");
        bool submitted[3]={};
        const auto submit=[&](unsigned i)
        {
            require(!submitted[i],"each slot submitted once, no allocator reuse while in flight");
            check(queue->Wait(returns[i].Get(),1));
            ID3D12CommandList* list=lists[i].Get(); queue->ExecuteCommandLists(1,&list);
            check(queue->Signal(done[i].Get(),1)); submitted[i]=true;
        };
        const auto release=[&](unsigned i)
        {
            const GLuint64 value=1; set(sem[i],GL_D3D12_FENCE_VALUE_EXT,&value);
            signal(sem[i],0,nullptr,0,nullptr,nullptr);
            require(glGetError()==GL_NO_ERROR,"GL returns scheduling fence");
        };
        if (!releasedOnly && !pendingPair) { require(selection.index==first,"round-robin fallback slot"); submit(first); }
        else if (releasedOnly) require(selection.index==3,"deferral reserves no slot");
        // Later slots are now returned, while the first stays deliberately held.
        const unsigned b=(first+1)%3, c=(first+2)%3;
        const unsigned held=mode==3 ? b : first;
        for (unsigned i=0;i<3;++i) if(i!=held) release(i);
        glFinish();
        require(!returned(held),"designated return remains withheld");
        for (unsigned i=0;i<3;++i) if(i!=held) require(returned(i),"other returns completed");
        if (pendingPair)
        {
            // Deliberately bypass only the release readiness hint. No allocator
            // is in flight and no slot is leased in this controlled fixture.
            // This is NOT a change to the production planner or a speed test.
            const auto relaxed=planLiveRasterPair(3,first,[](unsigned){return true;},
                [](unsigned){return true;},[](unsigned){return false;});
            require(relaxed.valid && relaxed.first==first && relaxed.second==b,
                "test-only pending pair retains ordered distinct slots");
            require(!submitted[first] && !submitted[b],"pair reserves unused allocators");
            check(queue->Wait(returns[first].Get(),1));
            check(queue->Wait(returns[b].Get(),1));
            ID3D12CommandList* pairLists[]={lists[first].Get(),lists[b].Get()};
            queue->ExecuteCommandLists(2,pairLists);
            check(queue->Signal(done[first].Get(),1));
            check(queue->Signal(done[b].Get(),1));
            submitted[first]=submitted[b]=true;
        }
        if (releasedOnly)
        {
            const auto recovered=planLiveRasterPair(3,first,[](unsigned){return true;},returned,[](unsigned){return false;});
            require(recovered.valid && recovered.first==b && recovered.second==c,"deferred path admits returned pair");
        }
        if (!pendingPair) submit(b);
        submit(c);
        check(controlQueue->Signal(controlDone.Get(),1)); completed(controlDone.Get());
        if (!releasedOnly)
        {
            HANDLE blockedEvent=CreateEvent(nullptr,FALSE,FALSE,nullptr);
            require(blockedEvent!=nullptr,"queue chain blocked event");
            check(done[c]->SetEventOnCompletion(1,blockedEvent));
            require(WaitForSingleObject(blockedEvent,50)==WAIT_TIMEOUT,"later job cannot bypass first queue wait");
            for (const auto& fence : done) require(fence->GetCompletedValue()==0,"all three slots remain producer-pending");
            release(held); glFinish();
            completed(done[c].Get());
            require(WaitForSingleObject(blockedEvent,5000)==WAIT_OBJECT_0,"blocked event completes after GL return");
            CloseHandle(blockedEvent);
        }
        else
        {
            completed(done[c].Get());
            require(done[b]->GetCompletedValue()==1 && done[first]->GetCompletedValue()==0 && !returned(first),
                "later jobs complete while withheld slot remains unsubmitted");
            release(first); glFinish(); submit(first); completed(done[first].Get());
        }
        for (unsigned i=0;i<3;++i)
        {
            require(done[i]->GetCompletedValue()==1,"all slots drained before retirement");
            D3D12_RANGE read={0,4}; check(outputs[i]->Map(0,&read,&mapped));
            unsigned actual=0; std::memcpy(&actual,mapped,4); outputs[i]->Unmap(0,&empty);
            require(actual==payloads[i],"each GPU copy executed with its distinct slot payload");
        }
        del(3,sem); require(glGetError()==GL_NO_ERROR,"queue chain GL cleanup");
    }
    CloseHandle(event);
    std::cout<<"[PASS] Delayed GL return queue chain: 3 rotations x single/deferred/pair-first-held/pair-second-held, independent-queue control, blocked successors and distinct verified GPU copies"<<std::endl;
}
