// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <dxgi1_6.h>
#include "../firedodo_water_normal_replay_io.h"
#include "../firedodo_native_sky_upload.h"
#include "../firedodo_native_water_explicit_sample.h"
#include <fstream>
#include <iostream>
#include <iomanip>
#include <cstdlib>
#include <type_traits>
#ifdef FIREDODO_ORIGINAL_NORMAL_DEBUG_TEST
#include <d3d12sdklayers.h>
#endif

#pragma comment(lib,"opengl32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"d3dcompiler.lib")
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
static void require(bool ok,const char* message) {
    // Failure terminates the isolated process without releasing in-flight GPU owners.
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
static bool exact(const WaterExplicitSamples& a,const WaterExplicitSamples& b) {
    return std::memcmp(a.data(),b.data(),sizeof(a))==0;
}
template<class T> static T entry(const char* name) {
    auto p=wglGetProcAddress(name);
    require(p && p!=reinterpret_cast<PROC>(1) && p!=reinterpret_cast<PROC>(2) &&
        p!=reinterpret_cast<PROC>(3) && p!=reinterpret_cast<PROC>(-1),name);
    return reinterpret_cast<T>(p);
}
struct GLContext {
    HWND window=nullptr; HDC dc=nullptr; HGLRC context=nullptr;
    GLContext() {
        WNDCLASSW wc={}; wc.style=CS_OWNDC; wc.lpfnWndProc=DefWindowProcW;
        wc.hInstance=GetModuleHandleW(nullptr); wc.lpszClassName=L"FiredodoOriginalNormalReplay";
        require(RegisterClassW(&wc)!=0,"register hidden GL context");
        window=CreateWindowW(wc.lpszClassName,L"",WS_POPUP,0,0,32,32,nullptr,nullptr,wc.hInstance,nullptr);
        require(window!=nullptr,"hidden GL window"); dc=GetDC(window);
        PIXELFORMATDESCRIPTOR pf={}; pf.nSize=sizeof(pf); pf.nVersion=1;
        pf.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL; pf.iPixelType=PFD_TYPE_RGBA; pf.cColorBits=32;
        const auto format=ChoosePixelFormat(dc,&pf);
        require(format && SetPixelFormat(dc,format,&pf),"GL pixel format");
        context=wglCreateContext(dc); require(context && wglMakeCurrent(dc,context),"hidden GL context");
    }
    ~GLContext() {
        wglMakeCurrent(nullptr,nullptr); wglDeleteContext(context); ReleaseDC(window,dc); DestroyWindow(window);
        UnregisterClassW(L"FiredodoOriginalNormalReplay",GetModuleHandleW(nullptr));
    }
};
static std::vector<WaterExplicitSamples> runGL(const SkyTextureSnapshot& texture,
    const std::vector<WaterExplicitInputs>& points,const std::vector<WaterExplicitInputs>* gradients=nullptr) {
    require(!gradients || gradients->size()==points.size(),"matching literal GL gradient count");
    GLContext context;
#define GL_ENTRY(type,name) const auto name=entry<type>(#name)
    GL_ENTRY(PFNGLCREATESHADERPROC,glCreateShader); GL_ENTRY(PFNGLSHADERSOURCEPROC,glShaderSource);
    GL_ENTRY(PFNGLCOMPILESHADERPROC,glCompileShader); GL_ENTRY(PFNGLGETSHADERIVPROC,glGetShaderiv);
    GL_ENTRY(PFNGLGETSHADERINFOLOGPROC,glGetShaderInfoLog); GL_ENTRY(PFNGLDELETESHADERPROC,glDeleteShader);
    GL_ENTRY(PFNGLCREATEPROGRAMPROC,glCreateProgram); GL_ENTRY(PFNGLATTACHSHADERPROC,glAttachShader);
    GL_ENTRY(PFNGLLINKPROGRAMPROC,glLinkProgram); GL_ENTRY(PFNGLGETPROGRAMIVPROC,glGetProgramiv);
    GL_ENTRY(PFNGLUSEPROGRAMPROC,glUseProgram); GL_ENTRY(PFNGLDELETEPROGRAMPROC,glDeleteProgram);
    GL_ENTRY(PFNGLGETUNIFORMLOCATIONPROC,glGetUniformLocation); GL_ENTRY(PFNGLUNIFORM4FVPROC,glUniform4fv);
    GL_ENTRY(PFNGLUNIFORM1IPROC,glUniform1i); GL_ENTRY(PFNGLACTIVETEXTUREPROC,glActiveTexture);
    GL_ENTRY(PFNGLGENFRAMEBUFFERSPROC,glGenFramebuffers); GL_ENTRY(PFNGLBINDFRAMEBUFFERPROC,glBindFramebuffer);
    GL_ENTRY(PFNGLFRAMEBUFFERTEXTURE2DPROC,glFramebufferTexture2D);
    GL_ENTRY(PFNGLCHECKFRAMEBUFFERSTATUSPROC,glCheckFramebufferStatus);
    GL_ENTRY(PFNGLDELETEFRAMEBUFFERSPROC,glDeleteFramebuffers);
#undef GL_ENTRY
    std::cout<<"GL vendor="<<glGetString(GL_VENDOR)<<" renderer="<<glGetString(GL_RENDERER)
        <<" version="<<glGetString(GL_VERSION)<<"\n";
    const char* sources[2]={
        "#version 420 compatibility\nvoid main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2-1,0,1);}",
        "#version 420 compatibility\nuniform sampler2D normalMap;uniform vec4 inputs[3];out vec4 frag_color;"
        "void main(){int wave=min(int(gl_FragCoord.x),2);frag_color=vec4(textureLod(normalMap,inputs[wave].xy,inputs[wave].z).rgb*2-1,1);}"};
    if(gradients) sources[1]=
        "#version 420 compatibility\nuniform sampler2D normalMap;uniform vec4 inputs[3];uniform vec4 gradients[3];out vec4 frag_color;"
        "void main(){int wave=min(int(gl_FragCoord.x),2);frag_color=vec4(textureGrad(normalMap,inputs[wave].xy,gradients[wave].xy,gradients[wave].zw).rgb*2-1,1);}";
    const GLuint program=glCreateProgram();
    for(unsigned stage=0;stage<2;++stage) {
        const GLuint shader=glCreateShader(stage?GL_FRAGMENT_SHADER:GL_VERTEX_SHADER);
        glShaderSource(shader,1,&sources[stage],nullptr); glCompileShader(shader); GLint ok=0;
        glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
        if(!ok) { char log[4096]={}; glGetShaderInfoLog(shader,sizeof(log),nullptr,log); std::cerr<<log; }
        require(ok!=0,"explicit GL shader compile"); glAttachShader(program,shader); glDeleteShader(shader);
    }
    glLinkProgram(program); GLint linked=0; glGetProgramiv(program,GL_LINK_STATUS,&linked);
    require(linked!=0,"explicit GL program link"); glUseProgram(program);
    GLuint textures[2]={}; glGenTextures(2,textures); glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,textures[0]);
    require(texture.format==SkyTextureFormat::LinearRGBA8 && texture.filter==SkyTextureFilter::Trilinear &&
        texture.u==SkyTextureWrap::Repeat && texture.v==SkyTextureWrap::Repeat,"original RGBA8 trilinear repeat admission");
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(texture.mips.size()-1));
    glPixelStorei(GL_UNPACK_ALIGNMENT,1); glPixelStorei(GL_PACK_ALIGNMENT,1);
    for(unsigned level=0;level<texture.mips.size();++level) {
        const auto& mip=texture.mips[level];
        glTexImage2D(GL_TEXTURE_2D,static_cast<GLint>(level),GL_RGBA8,static_cast<GLsizei>(mip.width),
            static_cast<GLsizei>(mip.height),0,GL_RGBA,GL_UNSIGNED_BYTE,mip.bytes.data());
        std::vector<std::uint8_t> roundtrip(mip.bytes.size());
        glGetTexImage(GL_TEXTURE_2D,static_cast<GLint>(level),GL_RGBA,GL_UNSIGNED_BYTE,roundtrip.data());
        require(roundtrip==mip.bytes,"GL all original mip bytes exact after upload");
    }
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D,textures[1]);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,3,1,0,GL_RGBA,GL_FLOAT,nullptr);
    GLuint framebuffer=0; glGenFramebuffers(1,&framebuffer); glBindFramebuffer(GL_FRAMEBUFFER,framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,textures[1],0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0); glReadBuffer(GL_COLOR_ATTACHMENT0);
    require(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"GL private 3x1 target");
    glViewport(0,0,3,1); glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_DITHER);
    glDisable(GL_FRAMEBUFFER_SRGB); glDisable(GL_SCISSOR_TEST); glActiveTexture(GL_TEXTURE0);
    const auto input=glGetUniformLocation(program,"inputs[0]");
    require(input>=0,"GL literal input uniform"); glUniform1i(glGetUniformLocation(program,"normalMap"),0);
    const auto gradient=glGetUniformLocation(program,"gradients[0]");
    require(!gradients || gradient>=0,"GL literal gradient uniform");
    std::vector<WaterExplicitSamples> results(points.size());
    for(unsigned point=0;point<points.size();++point) {
        glUniform4fv(input,3,points[point][0].data());
        if(gradients) glUniform4fv(gradient,3,(*gradients)[point][0].data());
        glDrawArrays(GL_TRIANGLES,0,3);
        glReadPixels(0,0,3,1,GL_RGBA,GL_FLOAT,results[point].data());
        require(glGetError()==GL_NO_ERROR && validWaterExplicitPacket(results[point]),"GL original-data finite sampling");
    }
    glUseProgram(0); glBindFramebuffer(GL_FRAMEBUFFER,0); glDeleteFramebuffers(1,&framebuffer);
    glDeleteTextures(2,textures); glDeleteProgram(program); return results;
}
template<class Probe=WaterExplicitSampleProbe>
static std::vector<WaterExplicitSamples> runNative(const SkyTextureSnapshot& texture,
    const std::vector<WaterExplicitInputs>& points,const std::vector<WaterExplicitInputs>* gradients=nullptr) {
#ifdef FIREDODO_ORIGINAL_NORMAL_DEBUG_TEST
    Com<ID3D12Debug> debug;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"original-normal debug interface");debug->EnableDebugLayer();
#endif
    Com<IDXGIFactory4> factory; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    Com<ID3D12Device> device; Com<IDXGIAdapter1> adapter; DXGI_ADAPTER_DESC1 description={};
    for(unsigned index=0;;++index) {
        const auto hr=factory->EnumAdapters1(index,&adapter);
        if(hr==DXGI_ERROR_NOT_FOUND) break;
        require(SUCCEEDED(hr) && adapter!=nullptr,"hardware adapter enumeration");
        require(SUCCEEDED(adapter->GetDesc1(&description)),"adapter identity");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) &&
            SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"hardware D3D12 adapter, no WARP fallback");
#ifdef FIREDODO_ORIGINAL_NORMAL_DEBUG_TEST
    Com<ID3D12InfoQueue> info;require(SUCCEEDED(device.As(&info)),"original-normal debug info queue");
#endif
    std::wcout<<L"D3D12 adapter="<<description.Description<<L" vendor="<<description.VendorId
        <<L" LUID="<<description.AdapterLuid.HighPart<<L","<<description.AdapterLuid.LowPart<<L"\n";
    Com<ID3D12CommandQueue> queue; D3D12_COMMAND_QUEUE_DESC q={}; q.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    require(SUCCEEDED(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue))),"private native queue");
    Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(q.Type,IID_PPV_ARGS(&allocator))) &&
        SUCCEEDED(device->CreateCommandList(0,q.Type,allocator.Get(),nullptr,IID_PPV_ARGS(&list))),"private native commands");
    SkyTextureUpload upload; require(SUCCEEDED(upload.create(device.Get(),texture)) && upload.record(list.Get()),"all original normal mips upload");
    Com<ID3D12DescriptorHeap> textures,samplers; D3D12_DESCRIPTOR_HEAP_DESC h={};
    h.NumDescriptors=1; h.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE; h.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    require(SUCCEEDED(device->CreateDescriptorHeap(&h,IID_PPV_ARGS(&textures))),"normal SRV heap");
    h.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
    require(SUCCEEDED(device->CreateDescriptorHeap(&h,IID_PPV_ARGS(&samplers))),"normal sampler heap");
    device->CreateShaderResourceView(upload.texture.Get(),&upload.srv,textures->GetCPUDescriptorHandleForHeapStart());
    device->CreateSampler(&upload.sampler,samplers->GetCPUDescriptorHandleForHeapStart());
    Probe probe; require(SUCCEEDED(probe.create(device.Get())),"native literal sampling probe creation");
    if constexpr(std::is_same_v<Probe,WaterExplicitSampleProbe>) {
        require(!gradients && probe.record(list.Get(),textures.Get(),samplers.Get(),points),"existing native literal normal probe");
    } else {
        require(gradients && probe.record(list.Get(),textures.Get(),samplers.Get(),points,*gradients),"test-only original normal gradient probe");
    }
    const auto desc=upload.texture->GetDesc(); UINT64 bytes=0;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints(texture.mips.size());
    device->GetCopyableFootprints(&desc,0,desc.MipLevels,0,footprints.data(),nullptr,nullptr,&bytes);
    D3D12_RESOURCE_DESC buffer={}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=bytes;
    buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_READBACK; Com<ID3D12Resource> readback;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,
        nullptr,IID_PPV_ARGS(&readback))),"native original mip byte readback");
    D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={upload.texture.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE};
    list->ResourceBarrier(1,&barrier);
    for(unsigned level=0;level<texture.mips.size();++level) {
        D3D12_TEXTURE_COPY_LOCATION from={},to={}; from.pResource=upload.texture.Get();
        from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; from.SubresourceIndex=level;
        to.pResource=readback.Get(); to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; to.PlacedFootprint=footprints[level];
        list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
    }
    require(SUCCEEDED(list->Close()),"close native sampling"); ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
    Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"native fence");
    HANDLE event=CreateEvent(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"native fence event");
    require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event)) &&
        WaitForSingleObject(event,30000)==WAIT_OBJECT_0,"native work retired before readback/release"); CloseHandle(event);
    void* mapped=nullptr; D3D12_RANGE range={0,static_cast<SIZE_T>(bytes)};
    require(SUCCEEDED(readback->Map(0,&range,&mapped)),"original mip readback map");
    for(unsigned level=0;level<texture.mips.size();++level) {
        const auto& mip=texture.mips[level]; const auto& fp=footprints[level];
        for(unsigned row=0;row<mip.height;++row) require(std::memcmp(mip.bytes.data()+std::size_t(row)*mip.width*4,
            static_cast<const std::uint8_t*>(mapped)+fp.Offset+std::size_t(row)*fp.Footprint.RowPitch,std::size_t(mip.width)*4)==0,
            "native all original mip bytes exact after upload");
    }
    const D3D12_RANGE empty={0,0}; readback->Unmap(0,&empty);
    std::vector<WaterExplicitSamples> results(points.size());
    for(unsigned point=0;point<points.size();++point) require(SUCCEEDED(probe.copy(point,results[point])),"native finite literal samples");
#ifdef FIREDODO_ORIGINAL_NORMAL_DEBUG_TEST
    for(UINT64 i=0;i<info->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T length=0;require(SUCCEEDED(info->GetMessage(i,nullptr,&length)),"debug message size");
        std::vector<std::uint8_t> messageBytes(length);auto* message=reinterpret_cast<D3D12_MESSAGE*>(messageBytes.data());
        require(SUCCEEDED(info->GetMessage(i,message,&length)),"debug message read");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR){std::cerr<<message->pDescription;require(false,"original-normal debug errors");}}
#endif
    return results;
}
#ifndef FIREDODO_ORIGINAL_NORMAL_GRADIENT_TEST
int main(int argc,char** argv) {
    require(argc==2,"Usage: water-normal-replay-gpu.exe normal-depth.wnrp");
    std::ifstream file(argv[1],std::ios::binary); WaterNormalReplay replay;
    require(readWaterNormalReplay(file,replay),"original packet validated before GPU creation");
    std::vector<WaterExplicitInputs> points(12);
    for(unsigned uv=0;uv<2;++uv) for(unsigned lod=0;lod<2;++lod)
        require(makeWaterExplicitInputs(replay.waves[uv],replay.sampling[lod],points[uv+2*lod]),"four captured UV/LOD combinations");
    points[4]=points[0]; points[5]=points[0];
    for(auto& wave:points[4]) wave[2]=0;
    for(auto& wave:points[5]) wave[2]=float(replay.texture.mips.size()-1);
    for(unsigned sweep=0;sweep<5;++sweep) {
        points[6+sweep]=points[0]; points[6+sweep][1][2]+=float(int(sweep)-2)/256.f;
    }
    points[11]=points[0];
    std::cout<<std::setprecision(17)<<"Original normal sampling frame="<<replay.frame<<" pixel="<<replay.x<<","<<replay.y
        <<" mipBytesRevision="<<replay.texture.revision<<" pointSets="<<points.size()<<"\n";
    const auto gl=runGL(replay.texture,points),native=runNative(replay.texture,points);
    require(exact(gl[0],replay.atGL[0]) && exact(native[0],replay.atGL[1]) &&
        exact(gl[1],replay.atNative[0]) && exact(native[1],replay.atNative[1]),"offline samples exactly reproduce all stored shared-LOD observations");
    require(exact(gl[0],gl[11]) && exact(native[0],native[11]),"original sample anchor unchanged after LOD controls");
    unsigned exactPairs=0,implicitExact=0,glImplicitExact=0,changedLodComponents=0;
    for(unsigned point=0;point<points.size();++point) {
        const bool pair=exact(gl[point],native[point]); exactPairs+=pair;
        std::cout<<"set="<<point<<" APIBitExact="<<pair;
        for(unsigned wave=0;wave<3;++wave) {
            std::cout<<" wave="<<wave<<" UVLOD="<<points[point][wave][0]<<","<<points[point][wave][1]<<","<<points[point][wave][2]
                <<" GL="<<gl[point][wave][0]<<","<<gl[point][wave][1]<<","<<gl[point][wave][2]
                <<" native="<<native[point][wave][0]<<","<<native[point][wave][1]<<","<<native[point][wave][2];
        }
        std::cout<<"\n";
    }
    for(unsigned wave=0;wave<3;++wave) for(unsigned c=0;c<3;++c) {
        implicitExact+=std::memcmp(&native[3][wave][c],&replay.waves[1][wave+2][c],sizeof(float))==0;
        glImplicitExact+=std::memcmp(&gl[0][wave][c],&replay.waves[0][wave+2][c],sizeof(float))==0;
        changedLodComponents+=std::memcmp(&native[1][wave][c],&native[3][wave][c],sizeof(float))!=0;
    }
    require(exactPairs==points.size() && implicitExact==9 && glImplicitExact==9 && changedLodComponents>0,
        "API agreement and nonvacuous original LOD effect with both stored implicit sample anchors");
    require(exact(gl[0],gl[1]) && exact(gl[2],gl[3]),"captured UV delta has no sample effect at either measured LOD");
    require(!exact(gl[0],gl[4]) && !exact(gl[0],gl[5]),"mip-zero/last controls actually alter original normal samples");
    std::cout<<"PASS sharedStoredObservations=12 exactAPIPairs="<<exactPairs*3<<" ownLODImplicitComponents="<<implicitExact
        <<" glOwnLODImplicitComponents="<<glImplicitExact<<" changedLODComponents="<<changedLodComponents
        <<" capturedUVEffectComponents=0 uploadMipBytesExactBothAPIs=1 originalAnchorRestoreExact=1"
        <<" originalImplicitFootprintReplayed=0 fullRasterReplayed=0 physicalAdapterIdentityCertified=0 productionAccepted=0 parityCertified=0\n";
    return 0;
}
#endif
