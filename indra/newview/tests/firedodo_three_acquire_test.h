// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Standalone scheduling prototype, not the viewer's lighting/material pipeline.
class ThreeAcquireImage
{
    GL gl;
    GLuint program=0,fbo=0,target=0;
    unsigned generation=0;
    std::array<unsigned,3> revisions={};
    Pixels pixels() { gl.glBindFramebuffer(GL_FRAMEBUFFER,fbo); Pixels p(32*32*4); glReadPixels(0,0,32,32,GL_RGBA,GL_UNSIGNED_BYTE,p.data()); return p; }
public:
    static std::array<float,4> payload(unsigned slot,unsigned gen)
    {
        return {float(30+slot*70)/255.f,float(190-slot*50)/255.f,float(30+gen%19*8)/255.f,1};
    }
    ThreeAcquireImage()
    {
        program=gl.program("uniform sampler2D source; uniform int sampled; uniform vec4 tint;\n"
            "in vec2 vary_texcoord0; out vec4 fragColor;\n"
            "void main(){fragColor=sampled!=0?vec4(texture(source,vary_texcoord0).rgb,tint.a):tint;}");
        gl.glGenFramebuffers(1,&fbo); gl.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        target=texture(GL_RGBA8,32,32,GL_RGBA,GL_UNSIGNED_BYTE);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,target,0);
        require(gl.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"three acquire image target");
    }
    void begin(unsigned gen)
    {
        generation=gen;
        revisions={gen,gen,gen};
        gl.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glViewport(0,0,32,32);
        glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST);
        glDisable(GL_DITHER); glDisable(GL_FRAMEBUFFER_SRGB); glEnable(GL_BLEND);
        gl.glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE_MINUS_SRC_ALPHA);
        glClearColor(.04f,.07f,.1f,1); glClear(GL_COLOR_BUFFER_BIT);
    }
    void draw(unsigned slot,GLuint source=0)
    {
        auto tint=slot==3 ? std::array<float,4>{.1f,.9f,.2f,.4f} : payload(slot,revisions[slot]);
        if(slot<3) tint[3]=float(80+slot*40)/255.f;
        gl.glUseProgram(program); gl.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,source);
        gl.glUniform1i(gl.glGetUniformLocation(program,"source"),0);
        gl.glUniform1i(gl.glGetUniformLocation(program,"sampled"),source!=0);
        gl.glUniform4fv(gl.glGetUniformLocation(program,"tint"),1,tint.data());
        const Face face={-.9f+slot*.1f,-.9f+slot*.1f,.9f,.9f,0,{1,1,1,1}};
        quad(face);
    }
    void changeSuffix(unsigned first,unsigned revision)
    {
        for(unsigned slot=first;slot<3;++slot) revisions[slot]=revision;
    }
    void validate(unsigned committed)
    {
        const auto actual=pixels();
        const auto expected=revisions;
        const auto reset=[&](){ begin(generation); revisions=expected; };
        reset(); draw(0); draw(3); draw(1); draw(2); const auto reference=pixels();
        require(actual==reference,"three acquired outputs plus intervening ordinary GL preserve image");
        if(expected!=std::array<unsigned,3>{generation,generation,generation})
        {
            begin(generation); draw(0); draw(3); draw(1); draw(2);
            require(pixels()!=reference,"stale prepared material is detected after input change");
        }
        reset(); draw(0); draw(1); draw(2); draw(3);
        require(pixels()!=reference,"moving ordinary GL draw is detected");
        if(committed)
        {
            reset(); draw(0); draw(0); draw(3); draw(1); draw(2);
            require(pixels()!=reference,"replaying committed transparent output is detected");
        }
        gl.glUseProgram(0); glBindTexture(GL_TEXTURE_2D,0);
        require(glGetError()==GL_NO_ERROR,"three image validation status");
    }
    ~ThreeAcquireImage()
    {
        gl.glBindFramebuffer(GL_FRAMEBUFFER,0); gl.glDeleteFramebuffers(1,&fbo);
        glDeleteTextures(1,&target); gl.glDeleteProgram(program);
    }
};

// Test-only, all-or-nothing admission. Read each completion once; never wait,
// reserve a subset or invoke preparation when any required return is pending.
template<class ReadCompleted,class Prepare,class Fallback>
bool admitThreeOutputs(GLuint64 required,ReadCompleted readCompleted,Prepare prepare,Fallback fallback)
{
    bool available=true;
    for(unsigned slot=0;slot<3;++slot)
    {
        const GLuint64 completed=readCompleted(slot);
        available=available && completed!=~GLuint64(0) && completed>=required;
    }
    if(!available) { fallback(); return false; }
    prepare(); return true;
}

inline void testThreeAcquireInterop(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const auto status=[](const char* stage,int slot=-1)
    {
        const GLenum e=glGetError();
        if(e!=GL_NO_ERROR) std::cerr<<"Three acquire GL error="<<e<<" stage="<<stage<<" slot="<<slot<<std::endl;
        require(e==GL_NO_ERROR,stage);
    };
    status("three fixture initial status");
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
    ComPtr<ID3D12Fence> ready,returned[3],done,producerGate;
    ComPtr<ID3D12Resource> resources[3];
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12DescriptorHeap> rtv;
    GLuint sem[4]={},mem[3]={},tex[3]={};
    GLenum layouts[3]={GL_LAYOUT_GENERAL_EXT,GL_LAYOUT_GENERAL_EXT,GL_LAYOUT_GENERAL_EXT};
    genSem(4,sem); genMem(3,mem); glGenTextures(3,tex);
    status("three interop object names");
    const auto importFence=[&](ID3D12Fence* fence,GLuint name)
    {
        HANDLE handle=nullptr; check(device->CreateSharedHandle(fence,nullptr,GENERIC_ALL,nullptr,&handle));
        importSem(name,GL_HANDLE_TYPE_D3D12_FENCE_EXT,handle); CloseHandle(handle);
        status("three fence import");
    };
    check(device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&ready))); importFence(ready.Get(),sem[0]);
    check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&done)));
    check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&producerGate)));
    check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)));
    check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)));
    check(list->Close());
    D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=3;
    check(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv)));
    const auto step=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width=desc.Height=64; desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    for(unsigned slot=0;slot<3;++slot)
    {
        check(device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&returned[slot])));
        importFence(returned[slot].Get(),sem[slot+1]);
        check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_SHARED,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&resources[slot])));
        auto rt=rtv->GetCPUDescriptorHandleForHeapStart(); rt.ptr+=slot*step;
        device->CreateRenderTargetView(resources[slot].Get(),nullptr,rt);
        HANDLE handle=nullptr; check(device->CreateSharedHandle(resources[slot].Get(),nullptr,GENERIC_ALL,nullptr,&handle));
        importMem(mem[slot],0,GL_HANDLE_TYPE_D3D12_RESOURCE_EXT,handle);
        status("three memory import",static_cast<int>(slot));
        glBindTexture(GL_TEXTURE_2D,tex[slot]);
        status("three texture binding",static_cast<int>(slot));
        storage(GL_TEXTURE_2D,1,GL_RGBA8,64,64,mem[slot],0);
        CloseHandle(handle);
        status("three texture storage",static_cast<int>(slot));
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        status("three texture filtering",static_cast<int>(slot));
    }
    require(glGetError()==GL_NO_ERROR,"three package interop imports");
    ThreeAcquireImage image;
    ThreeAcquireImage fallbackImage;
    HANDLE completionEvent=CreateEvent(nullptr,FALSE,FALSE,nullptr);
    require(completionEvent!=nullptr,"three-output completion event");
    LARGE_INTEGER frequency; QueryPerformanceFrequency(&frequency);
    const auto now=[](){ LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; };
    const auto elapsed=[&](LONGLONG start){ return 1000.0*double(now()-start)/frequency.QuadPart; };
    unsigned generation=0;
    unsigned delayedReturns=0;
    unsigned rejectedAdmissions=0,acceptedAdmissions=0;
    unsigned delayedProducers=0,changedInputs=0;
    unsigned drawBoundaryErrors=0;
    // Warm A/B then ABBA. Each mode has identical writes, ordered draws and
    // independent returns; only GL acquisition placement/count differ.
    for(unsigned block=0;block<6;++block)
    {
        const bool shared=block==1 || block==3 || block==4;
        double enqueueMs=0,drainedMs=0;
        unsigned waits=0;
        const unsigned cycles=block<2?16:128;
        for(unsigned iteration=0;iteration<cycles;++iteration)
        {
            const GLuint64 value=++generation;
            check(allocator->Reset()); check(list->Reset(allocator.Get(),nullptr));
            for(unsigned slot=0;slot<3;++slot)
            {
                D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Transition.pResource=resources[slot].Get(); barrier.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_COMMON; barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_RENDER_TARGET;
                list->ResourceBarrier(1,&barrier);
                auto rt=rtv->GetCPUDescriptorHandleForHeapStart(); rt.ptr+=slot*step;
                const auto color=ThreeAcquireImage::payload(slot,generation);
                list->ClearRenderTargetView(rt,color.data(),0,nullptr);
                std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter); list->ResourceBarrier(1,&barrier);
            }
            check(list->Close());
            image.begin(generation);
            const auto start=now();
            for(unsigned slot=0;slot<3;++slot) if(value>1) check(queue->Wait(returned[slot].Get(),value-1));
            const bool delayProducer=block<2 && iteration>=12;
            if(delayProducer) check(queue->Wait(producerGate.Get(),value));
            ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists); check(queue->Signal(ready.Get(),value));
            std::thread releaseProducer;
            bool producerBlocked=false;
            HRESULT producerRelease=S_OK;
            if(delayProducer)
            {
                require(ready->GetCompletedValue()<value,"producer ready cannot pass withheld gate");
                // Release from another CPU thread: semaphore setup may itself
                // block in the driver. No GL calls are made by this thread.
                releaseProducer=std::thread([&]()
                {
                    Sleep(25);
                    producerBlocked=ready->GetCompletedValue()<value;
                    producerRelease=producerGate->Signal(value);
                });
            }
            const auto acquire=[&](unsigned first,unsigned count)
            {
                setValue(sem[0],GL_D3D12_FENCE_VALUE_EXT,&value);
                wait(sem[0],0,nullptr,count,tex+first,layouts); ++waits;
                require(glGetError()==GL_NO_ERROR,"three package acquire checked");
            };
            acquire(0,shared?3:1);
            if(releaseProducer.joinable())
            {
                releaseProducer.join(); check(producerRelease);
                require(producerBlocked,"producer remains pending until explicit CPU gate release");
                ++delayedProducers;
            }
            // Warmup blocks exercise simulated cancellation after 0..3
            // commits. Cancelled outputs still return; only the unconsumed
            // suffix falls back to ordinary GL using the same material.
            const unsigned committed=block<2?iteration%4:3;
            const bool inputChanged=delayProducer && committed<3;
            const bool injectBoundaryError=block<2 && iteration>=4 && iteration<8;
            if(inputChanged) { image.changeSuffix(committed,generation+1); ++changedInputs; }
            unsigned importedDraws=0;
            bool cancelled=false;
            const auto boundary=[&]()
            {
                if(injectBoundaryError && importedDraws==committed && !cancelled)
                {
                    // Deliberately invalid capability: generates an error but
                    // changes no GL state. Simulates a checked boundary failure,
                    // NOT an uncertain semaphore signal or a failed draw.
                    glEnable(0xffffffffu);
                    require(glGetError()==GL_INVALID_ENUM && glGetError()==GL_NO_ERROR,
                        "controlled post-draw boundary error observed and cleared");
                    cancelled=true; ++drawBoundaryErrors;
                }
            };
            boundary();
            const auto present=[&](unsigned slot)
            {
                const unsigned plannedRevision=generation;
                const unsigned currentRevision=inputChanged && slot>=committed ? generation+1 : generation;
                cancelled=cancelled || plannedRevision!=currentRevision ||
                    (!inputChanged && !injectBoundaryError && slot>=committed);
                image.draw(slot,cancelled?0:tex[slot]);
                if(!cancelled) ++importedDraws;
                boundary();
            };
            present(0);
            image.draw(3); // ordinary GL MUST remain between outputs 0 and 1
            if(!shared) acquire(1,2);
            present(1); present(2);
            require(importedDraws==committed,"changed or cancelled suffix never samples stale outputs or replays prefix");
            // Publish all reuse waits before consumer signals. Independent
            // return timelines cannot be satisfied by the producer ready value.
            for(unsigned slot=0;slot<3;++slot) check(queue->Wait(returned[slot].Get(),value));
            check(queue->Signal(done.Get(),value));
            require(done->GetCompletedValue()<value,"unreturned output blocks D3D reuse");
            const auto returnSlot=[&](unsigned slot)
            {
                setValue(sem[slot+1],GL_D3D12_FENCE_VALUE_EXT,&value);
                signal(sem[slot+1],0,nullptr,1,tex+slot,layouts);
                require(glGetError()==GL_NO_ERROR,"return even cancelled output");
            };
            // Warmup only: each slot is withheld for all four consumed-prefix
            // lengths, in both acquisition modes. Drain the OTHER returns
            // first so an unrelated unfinished return cannot mask this check.
            const unsigned held=block<2 && iteration<12 ? iteration/4 : 3;
            for(unsigned slot=0;slot<3;++slot) if(slot!=held) returnSlot(slot);
            if(held<3)
            {
                glFlush();
                const auto othersDone=[&]()
                {
                    for(unsigned slot=0;slot<3;++slot)
                        if(slot!=held && returned[slot]->GetCompletedValue()!=value) return false;
                    return true;
                };
                const auto otherDeadline=GetTickCount64()+5000;
                while(!othersDone() && GetTickCount64()<otherDeadline) Sleep(1);
                const bool othersComplete=othersDone();
                bool blocked=returned[held]->GetCompletedValue()<value && done->GetCompletedValue()<value;
                const auto holdUntil=GetTickCount64()+20;
                do
                {
                    blocked=blocked && returned[held]->GetCompletedValue()<value && done->GetCompletedValue()<value;
                    Sleep(1);
                } while(GetTickCount64()<holdUntil);
                unsigned reads=0,preparations=0,fallbacks=0;
                const bool admitted=admitThreeOutputs(value,
                    [&](unsigned slot){ ++reads; return returned[slot]->GetCompletedValue(); },
                    [&](){ ++preparations; },
                    [&]()
                    {
                        ++fallbacks;
                        // A new logical frame uses only ordinary GL. It must
                        // finish while the old generation's return is withheld.
                        fallbackImage.begin(generation+100);
                        fallbackImage.draw(0); fallbackImage.draw(3);
                        fallbackImage.draw(1); fallbackImage.draw(2);
                        fallbackImage.validate(0);
                    });
                const bool fallbackSafe=!admitted && reads==3 && preparations==0 && fallbacks==1
                    && returned[held]->GetCompletedValue()<value && done->GetCompletedValue()<value;
                // Publish the withheld return even if the observation failed.
                returnSlot(held); glFlush();
                require(othersComplete,"other two returns completed before isolated hold check");
                require(blocked,"each withheld return independently blocks D3D reuse");
                require(fallbackSafe,"busy slot rejects preparation and completes ordinary GL without releasing old generation");
                ++rejectedAdmissions;
                ++delayedReturns;
            }
            glFlush();
            enqueueMs+=elapsed(start);
            check(done->SetEventOnCompletion(value,completionEvent));
            require(WaitForSingleObject(completionEvent,5000)==WAIT_OBJECT_0,"three-output completion event bounded wait");
            require(done->GetCompletedValue()==value,"all returns complete before allocator reuse");
            drainedMs+=elapsed(start);
            if(held<3)
            {
                unsigned reads=0,preparations=0,fallbacks=0;
                const bool admitted=admitThreeOutputs(value,
                    [&](unsigned slot){ ++reads; return returned[slot]->GetCompletedValue(); },
                    [&](){ ++preparations; },[&](){ ++fallbacks; });
                require(admitted && reads==3 && preparations==1 && fallbacks==0,
                    "admission recovers after all returns complete");
                ++acceptedAdmissions;
            }
            image.validate(committed); // readback outside both timing intervals
        }
        require(waits==cycles*(shared?1u:2u),"one versus two acquisitions per cycle");
        std::cout<<"[THREE-ACQUIRE] block="<<block<<" warmup="<<(block<2)<<" shared="<<shared
            <<" cycles="<<cycles<<" waits="<<waits<<" enqueue-ms="<<enqueueMs<<" drained-ms="<<drainedMs
            <<" (synthetic clears; drained includes event wakeup; warmup includes fault delays; not viewer FPS)"<<std::endl;
    }
    require(delayedReturns==24,"three slots times four prefixes times two acquire modes");
    require(rejectedAdmissions==24 && acceptedAdmissions==24,"busy fallback and recovered admission coverage");
    require(delayedProducers==8 && changedInputs==6,"delayed producer and changed material coverage in both modes");
    require(drawBoundaryErrors==8,"checked errors after zero through three draws in both acquire modes");
    glFinish(); glBindTexture(GL_TEXTURE_2D,0);
    CloseHandle(completionEvent);
    glDeleteTextures(3,tex); delMem(3,mem); delSem(4,sem);
    require(glGetError()==GL_NO_ERROR,"three acquire cleanup");
    require(generation==544,"32 warmup plus 512 measured ordered images");
    std::cout<<"[PASS] Three-output acquisition: 544 ordered images, intervening GL and replay negative controls, cancellation cleanup and 24 isolated delayed-return checks"<<std::endl;
    std::cout<<"[PASS] Three-output admission: 24 busy-slot GL fallback images, zero preparation callbacks on rejection, 24 recovered admissions"<<std::endl;
    std::cout<<"[PASS] Three-output inputs: 8 delayed producer gates, 6 changed-material suffix fallbacks with stale-image negative controls"<<std::endl;
    std::cout<<"[PASS] Three-output cancellation: 8 real GL boundary errors retain consumed prefix and return every acquired output"<<std::endl;
}
