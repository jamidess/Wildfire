// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <algorithm>
// Opt-in manual presentation of already GPU-validated native frames. The
// viewer is not involved. Both images use identical explicit SDR tone mapping.
namespace firedodo_native_test
{
struct CapturedFrame { Com<ID3D12Resource> color; Config config; };
using LiveDraw=std::function<bool(ID3D12Resource*,ID3D12Resource*,Config)>;
using LiveRunner=std::function<void(LiveDraw,std::function<Config()>)>;
struct PreviewState { unsigned frame=0,count=6,width=1280,height=720; bool dlss=true,dirty=true,playing=false,minimized=false,sizing=false,live=false,restart=false; };
inline LRESULT CALLBACK previewProc(HWND hwnd,UINT message,WPARAM w,LPARAM l)
{
    auto* state=reinterpret_cast<PreviewState*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(message==WM_NCCREATE) {
        state=static_cast<PreviewState*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(state));
    }
    if(message==WM_CLOSE) { DestroyWindow(hwnd); return 0; }
    if(message==WM_ENTERSIZEMOVE && state) { state->sizing=true; return 0; }
    if(message==WM_EXITSIZEMOVE && state) { state->sizing=false; state->dirty=true; return 0; }
    if(message==WM_DESTROY) { PostQuitMessage(0); return 0; }
    if(message==WM_PAINT) { PAINTSTRUCT ps; BeginPaint(hwnd,&ps); EndPaint(hwnd,&ps); if(state) state->dirty=true; return 0; }
    if(message==WM_SIZE && state) {
        state->width=LOWORD(l); state->height=HIWORD(l);
        state->minimized=w==SIZE_MINIMIZED || !state->width || !state->height;
        state->dirty=true; return 0;
    }
    if(message==WM_TIMER && state && state->playing && !state->minimized) { state->frame=(state->frame+1)%state->count; state->dirty=true; return 0; }
    if(message==WM_KEYDOWN && state) {
        if(w==VK_ESCAPE) DestroyWindow(hwnd);
        else if(w==VK_SPACE) state->dlss=!state->dlss;
        else if(w=='R' && state->live && !(l&(1LL<<30))) state->restart=true;
        else if(w=='P') state->playing=!state->playing;
        else if(w==VK_RIGHT) { state->playing=false; state->frame=(state->frame+1)%state->count; }
        else if(w==VK_LEFT) { state->playing=false; state->frame=(state->frame+state->count-1)%state->count; }
        state->dirty=true; return 0;
    }
    return DefWindowProcW(hwnd,message,w,l);
}
inline void preview(IDXGIFactory6* factory,ID3D12Device* device,ID3D12CommandQueue* queue,
    const std::vector<CapturedFrame>& reference,const std::vector<CapturedFrame>& dlss,bool interactive,bool animated=false,
    std::function<void(unsigned,unsigned)> rebuild={},LiveRunner liveRunner={})
{
    require(static_cast<bool>(liveRunner) || (reference.size()==(animated?120u:6u) && dlss.size()==reference.size()),"native preview paired captures");
    PreviewState state;
    state.live=static_cast<bool>(liveRunner);
    state.count=liveRunner?120u:static_cast<unsigned>(reference.size()); state.playing=animated;
    HINSTANCE instance=GetModuleHandleW(nullptr);
    WNDCLASSW wc={}; wc.lpfnWndProc=previewProc; wc.hInstance=instance;
    wc.lpszClassName=L"FiredodoNativeD3D12Preview"; wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
    require(RegisterClassW(&wc)!=0,"native window class");
    RECT rect={0,0,1280,720}; AdjustWindowRect(&rect,WS_OVERLAPPEDWINDOW,FALSE);
    HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"Native D3D12 preview",WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,CW_USEDEFAULT,rect.right-rect.left,rect.bottom-rect.top,nullptr,nullptr,instance,&state);
    require(hwnd!=nullptr,"native preview window");
    DXGI_SWAP_CHAIN_DESC1 swapDesc={}; swapDesc.Width=1280; swapDesc.Height=720;
    swapDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; swapDesc.SampleDesc.Count=1;
    swapDesc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT; swapDesc.BufferCount=2;
    swapDesc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    Com<IDXGISwapChain1> initial; Com<IDXGISwapChain3> swap;
    require(SUCCEEDED(factory->CreateSwapChainForHwnd(queue,hwnd,&swapDesc,nullptr,nullptr,&initial))
        && SUCCEEDED(initial.As(&swap)),"native D3D12 swapchain");
    require(SUCCEEDED(factory->MakeWindowAssociation(hwnd,DXGI_MWA_NO_ALT_ENTER)),"native window association");
    const char* source=R"(
Texture2D<float4> image:register(t0);
cbuffer Size:register(b0) { float2 outputSize; };
float4 vs(uint id:SV_VertexID):SV_Position {
 float2 p[3]={float2(-1,-1),float2(-1,3),float2(3,-1)}; return float4(p[id],0,1);
}
float4 ps(float4 p:SV_Position):SV_Target {
 uint w,h; image.GetDimensions(w,h);
 float3 c=max(image.Load(int3(min(uint2(p.xy*float2(w,h)/outputSize),uint2(w-1,h-1)),0)).rgb,0);
 return float4(pow(c/(1+c),1.0/2.2),1);
})";
    auto vs=compile(source,"vs","vs_5_0"), ps=compile(source,"ps","ps_5_0");
    D3D12_DESCRIPTOR_RANGE range={}; range.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV; range.NumDescriptors=1;
    D3D12_ROOT_PARAMETER param={}; param.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    param.DescriptorTable={1,&range}; param.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_PARAMETER params[2]={param,{}};
    params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; params[1].Constants.Num32BitValues=2;
    params[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rd={}; rd.NumParameters=2; rd.pParameters=params;
    Com<ID3DBlob> blob,error; Com<ID3D12RootSignature> root;
    require(SUCCEEDED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error)),"preview root serialize");
    require(SUCCEEDED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root))),"preview root");
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get();
    pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
    pd.SampleMask=UINT_MAX; pd.SampleDesc.Count=1; pd.NumRenderTargets=1; pd.RTVFormats[0]=swapDesc.Format;
    pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    pd.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    Com<ID3D12PipelineState> pipeline; require(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&pipeline))),"preview PSO");
    Com<ID3D12DescriptorHeap> rtvs,views; D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.NumDescriptors=2; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtvs))),"preview RTV heap");
    hd.NumDescriptors=1; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&views))),"preview SRV heap");
    std::array<Com<ID3D12Resource>,2> backs;
    const UINT stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    auto acquireBackbuffers=[&]() { for(unsigned i=0;i<2;++i) {
        require(SUCCEEDED(swap->GetBuffer(i,IID_PPV_ARGS(&backs[i]))),"native backbuffer");
        auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart(); rtv.ptr+=i*stride;
        device->CreateRenderTargetView(backs[i].Get(),nullptr,rtv);
    } };
    acquireBackbuffers();
    unsigned bufferWidth=1280,bufferHeight=720,resizeCount=0;
    Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list; Com<ID3D12Fence> fence;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))),"preview allocator");
    require(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),pipeline.Get(),IID_PPV_ARGS(&list))),"preview list");
    require(SUCCEEDED(list->Close()),"preview initial close");
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"preview fence");
    HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"preview event"); UINT64 signal=0;
    if(!interactive) {
        // Exercise the message policy without showing/minimizing a user window.
        const unsigned previousFrame=state.frame;
        SendMessageW(hwnd,WM_SIZE,SIZE_MINIMIZED,0);
        SendMessageW(hwnd,WM_TIMER,1,0);
        require(state.minimized && state.frame==previousFrame,"minimized playback freezes and zero-size defers");
        RECT client={}; require(GetClientRect(hwnd,&client)!=0,"restore client extent");
        SendMessageW(hwnd,WM_SIZE,SIZE_RESTORED,MAKELPARAM(client.right,client.bottom));
        require(!state.minimized && state.dirty,"restore schedules redraw");
    }
    if(interactive) ShowWindow(hwnd,SW_SHOW);
    if(interactive && animated) require(SetTimer(hwnd,1,17,nullptr)!=0,"native playback timer");
    bool running=true; unsigned automaticFrames=0;
    auto currentConfig=[&]() -> Config {
        if(!running) return {};
        const unsigned w=std::clamp(state.width,320u,1920u),h=std::clamp(state.height,180u,1080u);
        return {{w/2,h/2},{w,h}};
    };
    auto draw=[&](ID3D12Resource* liveColor,ID3D12Resource* liveReference,Config liveConfig) -> bool {
      while(running) {
        MSG msg;
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            if(msg.message==WM_QUIT) running=false;
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
        if(!running) break;
        if(state.minimized || state.sizing) { WaitMessage(); continue; }
        if(!liveRunner && !state.dirty) { WaitMessage(); continue; }
        state.dirty=false;
        if(state.width!=bufferWidth || state.height!=bufferHeight) {
            // Every prior submission and Present was retired below. Release
            // all backbuffer references before ResizeBuffers; zero sizes defer.
            require(fence->GetCompletedValue()>=signal,"resize requires GPU drain");
            for(auto& back:backs) back.Reset();
            require(SUCCEEDED(swap->ResizeBuffers(2,state.width,state.height,swapDesc.Format,0)),"native ResizeBuffers");
            bufferWidth=state.width; bufferHeight=state.height; ++resizeCount;
            acquireBackbuffers();
            require(backs[0]->GetDesc().Width==bufferWidth && backs[0]->GetDesc().Height==bufferHeight,"resized physical buffer extent");
            if(rebuild) {
                rebuild(bufferWidth,bufferHeight);
                require(reference.size()==state.count && dlss.size()==state.count,"rebuilt paired sequence");
                state.frame=0;
            }
        }
        if(liveRunner) {
            const auto wanted=currentConfig();
            if(state.restart) { state.restart=false; return false; }
            if(liveConfig.output.width!=wanted.output.width || liveConfig.output.height!=wanted.output.height)
                return false; // Producer drains this batch and recreates history.
        }
        std::wstring title=L"Native D3D12 | "+std::wstring(state.dlss?L"DLSS":L"Nearest reference")
            +L" | frame "+std::to_wstring(state.frame+1)+L"/"+std::to_wstring(state.count)
            +(animated?L" | recorded jitter/motion; CUT at 61 | P: pause":L"")
            +L" | Space: A/B  Left/Right: frame  Esc: close";
        if(rebuild) {
            const auto& c=dlss[state.frame].config;
            title+=L" | scene "+std::to_wstring(c.render.width)+L"x"+std::to_wstring(c.render.height)
                +L" -> "+std::to_wstring(c.output.width)+L"x"+std::to_wstring(c.output.height);
        }
        if(liveRunner) title=L"Native D3D12 LIVE | "+std::wstring(state.dlss?L"DLSS":L"Nearest input")
            +L" | frame "+std::to_wstring(signal+1)+L" | "+std::to_wstring(liveConfig.render.width)+L"x"+std::to_wstring(liveConfig.render.height)
            +L" -> "+std::to_wstring(liveConfig.output.width)+L"x"+std::to_wstring(liveConfig.output.height)+L" | Space: A/B  R: rebuild history  Esc: close";
        SetWindowTextW(hwnd,title.c_str());
        auto* color=liveRunner ? (state.dlss?liveColor:liveReference) : (state.dlss?dlss:reference)[state.frame].color.Get();
        D3D12_SHADER_RESOURCE_VIEW_DESC sd={}; sd.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        sd.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels=1; sd.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        device->CreateShaderResourceView(color,&sd,views->GetCPUDescriptorHandleForHeapStart());
        require(SUCCEEDED(allocator->Reset()) && SUCCEEDED(list->Reset(allocator.Get(),pipeline.Get())),"preview safe reset");
        unsigned index=swap->GetCurrentBackBufferIndex(); auto* back=backs[index].Get();
        transition(list.Get(),back,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(list.Get(),color,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart(); rtv.ptr+=index*stride;
        list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
        D3D12_VIEWPORT vp={0,0,static_cast<float>(bufferWidth),static_cast<float>(bufferHeight),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(bufferWidth),static_cast<LONG>(bufferHeight)};
        list->RSSetViewports(1,&vp); list->RSSetScissorRects(1,&scissor);
        list->SetGraphicsRootSignature(root.Get()); ID3D12DescriptorHeap* heaps[]={views.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootDescriptorTable(0,views->GetGPUDescriptorHandleForHeapStart());
        const float size[]={static_cast<float>(bufferWidth),static_cast<float>(bufferHeight)};
        list->SetGraphicsRoot32BitConstants(1,2,size,0);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); list->DrawInstanced(3,1,0,0);
        transition(list.Get(),color,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list.Get(),back,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PRESENT);
        require(SUCCEEDED(list->Close()),"preview close"); ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
        require(SUCCEEDED(swap->Present(1,0)),"native present");
        require(SUCCEEDED(queue->Signal(fence.Get(),++signal)) && SUCCEEDED(fence->SetEventOnCompletion(signal,event))
            && WaitForSingleObject(event,5000)==WAIT_OBJECT_0,"native presentation retirement");
        if(!interactive) {
            if(liveRunner && automaticFrames%30==15) SendMessageW(hwnd,WM_KEYDOWN,'R',0);
            const unsigned resizeStep=liveRunner?automaticFrames/30:automaticFrames;
            if(resizeStep<6 && (!liveRunner || automaticFrames%30==0)) {
                // Real hidden-window WM_SIZE -> drained ResizeBuffers, including odd extents.
                const int widths[]={803,1001,641,1280,200,2200}, heights[]={451,577,361,720,100,1200};
                RECT next={0,0,widths[resizeStep],heights[resizeStep]};
                AdjustWindowRect(&next,WS_OVERLAPPEDWINDOW,FALSE);
                require(SetWindowPos(hwnd,nullptr,0,0,next.right-next.left,next.bottom-next.top,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE)!=0,"automatic native resize");
            }
            if(++automaticFrames==(liveRunner?240u:2*state.count)) DestroyWindow(hwnd);
            else { state.frame=automaticFrames/2; state.dlss=(automaticFrames%2)==0; state.dirty=true; }
        }
        return true;
      }
      return false;
    };
    if(liveRunner) liveRunner(draw,currentConfig);
    else while(draw(nullptr,nullptr,{})) {}
    if(!interactive) {
        require(resizeCount>=6,"six actual swapchain resizes");
        std::cout<<"[PASS] Native presentation: six physical resizes; synthetic minimize/restore message policy"<<std::endl;
    }
    CloseHandle(event); UnregisterClassW(wc.lpszClassName,instance);
}
}
