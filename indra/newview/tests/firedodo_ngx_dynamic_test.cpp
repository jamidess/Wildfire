// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Real /MD certificate for the viewer's public NGX D3D12 dynamic ABI.
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <iterator>
#include <string>
#include "../firedodo_native_session.h"
#include "../firedodo_ngx_dynamic_dispatch.h"

using Microsoft::WRL::ComPtr;

static void require(bool value,const char* message)
{
    if(!value) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}

static void traceNgx(const char* message)
{
    std::cout<<"[STEP] "<<message<<std::endl;
}

int main()
{
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    std::cout<<"[STEP] locate NGX shim"<<std::endl;
    wchar_t shimPath[32768]={};
    DWORD length=GetFullPathNameW(L"build-vc170-64\\newview\\Release\\firedodo_ngx_d3d12_shim.dll",
        static_cast<DWORD>(std::size(shimPath)),shimPath,nullptr);
    require(length && length<std::size(shimPath),"absolute NGX shim path");
    HMODULE module=LoadLibraryW(shimPath);
    require(module!=nullptr,"load CRT-isolated NGX shim");
    std::cout<<"[STEP] resolve exports"<<std::endl;
    auto dispatch=firedodo_native::resolveDlssShimDispatch(
        [&](const char* name) { return GetProcAddress(module,name); });
    require(dispatch.valid(),"all seven shimmed public D3D12 exports");
    const auto incomplete=firedodo_native::resolveDlssShimDispatch(
        [&](const char* name) {
            return std::strcmp(name,"Firedodo_NGX_D3D12_Shutdown1")==0 ?
                static_cast<FARPROC>(nullptr):GetProcAddress(module,name);
        });
    require(!incomplete.valid(),"missing shim export fails closed");
    dispatch.trace=&traceNgx;

    std::cout<<"[STEP] create D3D12 device"<<std::endl;
    ComPtr<IDXGIFactory6> factory;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<ID3D12Device> device;
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,
        DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;
        ++index)
    {
        DXGI_ADAPTER_DESC1 desc={};
        adapter->GetDesc1(&desc);
        if(desc.VendorId==0x10de && !(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) &&
           SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,
               IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"NVIDIA D3D12 device");
    D3D12_COMMAND_QUEUE_DESC queueDesc={};
    ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue))),
        "DIRECT queue");

    wchar_t runtime[32768]={},data[32768]={};
    DWORD pathLength=GetFullPathNameW(L"third_party\\NVIDIA-DLSS\\v310.9.1",
        static_cast<DWORD>(std::size(runtime)),runtime,nullptr);
    require(pathLength && pathLength<std::size(runtime),"absolute DLSS runtime path");
    pathLength=GetFullPathNameW(L"build-vc170-64",
        static_cast<DWORD>(std::size(data)),data,nullptr);
    require(pathLength && pathLength<std::size(data),"absolute NGX data path");

    firedodo_native::NgxOwnership ownership;
    firedodo_native::NgxLease lease;
    require(ownership.acquire(firedodo_native::NgxOwner::NativeD3D12,lease)==
        firedodo_native::NgxOwnershipResult::Granted,"native lease");
    firedodo_native::Session session(dispatch);
    std::cout<<"[STEP] open dynamic session"<<std::endl;
    const HRESULT opened=session.open(device.Get(),queue.Get(),ownership,lease,
        "24480451-f00d-421a-ab97-8e6f1f42d2a0","7.2.5",data,runtime);
    std::cout<<"[INFO] session open HRESULT=0x"<<std::hex
        <<static_cast<unsigned long>(opened)<<" NGX=0x"
        <<static_cast<unsigned int>(session.dlss().lastNgxResult())<<std::dec<<std::endl;
    if(FAILED(opened) && session.opened()) {
        std::cout<<"[STEP] close partial dynamic session"<<std::endl;
        require(SUCCEEDED(session.close(5000)),"bounded partial dynamic NGX session close");
        require(ownership.release(lease,true,true)==
            firedodo_native::NgxOwnershipResult::Granted,"partial native lease release");
        FreeLibrary(module);
    }
    require(SUCCEEDED(opened),"dynamic public NGX D3D12 session open");
    std::cout<<"[STEP] close dynamic session"<<std::endl;
    require(SUCCEEDED(session.close(5000)),"bounded dynamic NGX session close");
    require(ownership.release(lease,true,true)==
        firedodo_native::NgxOwnershipResult::Granted,"native lease release");
    FreeLibrary(module);
    std::cout<<"[PASS] Dynamic NGX D3D12 /MD session: seven exports, open, bounded close and lease release"<<std::endl;
    return 0;
}
