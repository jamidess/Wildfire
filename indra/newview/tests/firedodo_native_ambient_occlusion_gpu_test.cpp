// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bounded native opaque-bank merge / AO / two-pass green blur proof.
// Stock sunLightSSAOF, aoUtil and BOTH complete blurLightF mains are linked
// unchanged. Only unrelated directional/spot shadow functions return one.
// Diagnostic GL/readback data never enters the native production pipeline.
// GL fixed-point conversion/dither is implementation-specific. Its UNORM
// stores are checked against exact adjacent byte candidates. Native raw R8
// conversion uses the SDK integer-ULP contract; final shader RN, half storage
// and every shader's independent arithmetic remain separately strict.
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_terrain_lighting.h"
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_gl_glow_capture.h"
#include "../firedodo_gl_glow_depth_bias.h"
#include "../firedodo_gl_water_absorption_capture.h"
#include "../firedodo_gl_ambient_occlusion_capture.h"
static void require(bool value,const char* text) {
    if(!value) { std::cerr<<"FAIL: "<<text<<std::endl; std::exit(1); }
}
#include "firedodo_native_pbr_mesh_test.h"
#include "firedodo_native_pbr_lighting_test.h"
#include "firedodo_native_legacy_material_test.h"
#include "firedodo_native_legacy_material_lighting_test.h"
// Reuse only frozen real producer/observer/context helpers. Its old main and
// old absorption suite are never called. Load dependencies globally first.
namespace absorption_reuse {
#include "firedodo_native_water_absorption_gpu_test.cpp"
}
namespace ao_test {
using namespace firedodo_native;
namespace infra=absorption_reuse::absorption_test;
namespace gl=absorption_reuse::stock_gl;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
using V2=std::array<double,2>; using V3=std::array<double,3>;
using M4=std::array<float,16>;
constexpr unsigned side=16,pixels=side*side;
static const std::array<V2,16> depthQueries{{{{0,0}},{{1,1}},{{1.5,-.5}},{{-.5,1.5}},
    {{.375,.5}},{{.40625,.53125}},{{.5,.75}},{{.625,.5}},{{.25,.25}},{{.4375,.4375}},
    {{.34375,.65625}},{{.46875,.71875}},{{-.015625,.515625}},{{1.015625,.484375}},{{.375,0}},{{.5,1}}}};
constexpr Id frameNumber=infra::frameNumber;
constexpr auto readState=infra::readState;
struct Api : infra::QueryApi {
    PFNGLUNIFORM2FVPROC glUniform2fv=gl::entry<PFNGLUNIFORM2FVPROC>("glUniform2fv");
    decltype(&::glGetTexParameteriv) glGetTexParameteriv=&::glGetTexParameteriv;
    decltype(&::glGetTexParameterfv) glGetTexParameterfv=&::glGetTexParameterfv;
    decltype(&::glGetTexLevelParameteriv) glGetTexLevelParameteriv=&::glGetTexLevelParameteriv;
};
static M4 inverse() {
    const auto g=infra::glInverse(true); M4 m{};
    for(unsigned c=0;c<4;++c) { m[c]=g[c]; m[4+c]=g[4+c]; m[8+c]=2*g[8+c]; m[12+c]=g[12+c]-g[8+c]; }
    return m;
}
static M4 glInverseFor(const M4& native) {
    M4 gl{}; for(unsigned c=0;c<4;++c) { gl[c]=native[c]; gl[4+c]=native[4+c]; gl[8+c]=native[8+c]*.5f; gl[12+c]=native[12+c]+native[8+c]*.5f; }
    return gl;
}
static GLint glWrap(SkyTextureWrap value) { return value==SkyTextureWrap::Repeat?GL_REPEAT:(value==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE); }
static float depthAt(double distance) {
    const double n=.25,f=128,a=-(f+n)/(f-n),b=-2*f*n/(f-n);
    return static_cast<float>((-a+b/distance+1)*.5);
}
struct Image { std::vector<float> depth=std::vector<float>(pixels,1),normal=std::vector<float>(pixels*4,0); };
static std::array<float,4> encoded(unsigned bank) {
    const unsigned x=bank==8?40960u:32768u,y=bank==5?36864u:32768u;
    return {{x/65535.f,y/65535.f,((bank+1)*4096u)/65535.f,0}};
}
static Image bankImage(unsigned bank,bool clearOnly=false) {
    Image image; if(clearOnly) return image;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        bool cover=false; double z=4.1;
        if(bank==0) { cover=x>1&&x<14&&y>1&&y<14; z=y>=11?47:4.1; }
        if(bank==1) { cover=x>=6&&x<=8&&y>=4&&y<=10; z=3.7; }
        if(bank==2) { cover=x>=6&&x<=8&&y>=4&&y<=10; z=5; } // later but hidden
        if(bank==3) { cover=x>=10&&x<=11&&y>=5&&y<=8; z=2.7; } // detached/thick
        if(bank==4) { cover=x>=3&&x<=5&&y>=11&&y<=12; z=46; }
        if(bank==5) { cover=x>=9&&x<=10&&y>=11&&y<=12; z=47; }
        if(bank==6) { cover=x==12&&y>=3&&y<=8; z=61; } // hidden behind the near floor
        if(bank==7) { cover=x>=2&&x<=4&&y==14; z=61; }
        if(bank==8) { cover=x>=6&&x<=8&&y>=4&&y<=10; z=3.7; } // exact depth tie, later normal wins
        if(cover) { const unsigned p=y*side+x; image.depth[p]=depthAt(z); const auto n=encoded(bank);
            std::copy(n.begin(),n.end(),image.normal.begin()+p*4); }
    }
    return image;
}
static Image mergeOracle(const std::vector<Image>& banks,bool firstTie=false,bool depthIgnored=false) {
    Image result;
    for(const auto& bank:banks) for(unsigned p=0;p<pixels;++p)
        if(bank.depth[p]<1&&(depthIgnored||(firstTie?bank.depth[p]<result.depth[p]:bank.depth[p]<=result.depth[p]))) {
            result.depth[p]=bank.depth[p]; std::copy_n(bank.normal.begin()+p*4,4,result.normal.begin()+p*4);
        }
    return result;
}
struct NativeBank {
    std::array<Com<ID3D12Resource>,4> source,upload;
    TerrainOutputSnapshot snapshot; TerrainSceneInput input; TerrainDeferredSceneFrame scene;
    void create(ID3D12Device* device,ID3D12GraphicsCommandList* list,const Image& image,Id frame=frameNumber) {
        TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR;
        std::array<ID3D12Resource*,4> raw{};
        for(unsigned k=0;k<4;++k) {
            const bool z=k==3; D3D12_RESOURCE_DESC desc{}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width=desc.Height=side; desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
            desc.Format=z?DXGI_FORMAT_R32_TYPELESS:config.format(k);
            desc.Flags=z?D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL:D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
            D3D12_CLEAR_VALUE clear{}; clear.Format=z?DXGI_FORMAT_D32_FLOAT:desc.Format; clear.DepthStencil.Depth=z?1.f:0.f;
            require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,&clear,IID_PPV_ARGS(&source[k]))),"owned native typed bank source");
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT rows=0; UINT64 rowBytes=0,total=0;
            device->GetCopyableFootprints(&desc,0,1,0,&footprint,&rows,&rowBytes,&total);
            D3D12_RESOURCE_DESC buffer{}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=total;
            buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            heap.Type=D3D12_HEAP_TYPE_UPLOAD; require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload[k]))),"native bank staging");
            unsigned char* mapped=nullptr; require(SUCCEEDED(upload[k]->Map(0,nullptr,reinterpret_cast<void**>(&mapped))),"map bounded bank staging");
            for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
                const unsigned p=y*side+x; auto* dst=mapped+footprint.Offset+y*footprint.Footprint.RowPitch;
                if(z) std::memcpy(dst+x*4,&image.depth[p],4);
                else if(k==2) { std::array<std::uint16_t,4> lanes{};
                    for(unsigned c=0;c<4;++c) lanes[c]=static_cast<std::uint16_t>(std::lround(image.normal[p*4+c]*65535));
                    std::memcpy(dst+x*8,lanes.data(),8);
                } else { const std::array<unsigned char,4> color{{static_cast<unsigned char>(k?17:170),static_cast<unsigned char>(k?31:190),static_cast<unsigned char>(k?47:210),0}}; std::memcpy(dst+x*4,color.data(),4); }
            }
            upload[k]->Unmap(0,nullptr); D3D12_TEXTURE_COPY_LOCATION dst{},src{};
            dst.pResource=source[k].Get(); dst.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            src.pResource=upload[k].Get(); src.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; src.PlacedFootprint=footprint;
            list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
            infra::transition(list,source[k].Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COPY_SOURCE); raw[k]=source[k].Get();
        }
        require(SUCCEEDED(snapshot.create(device,config,raw.data(),4))&&SUCCEEDED(snapshot.record(list,raw.data(),4)),"real typed native bank snapshot");
        Frame generation; generation.number=frame; generation.reset=Reset::FirstFrame;
        require(input.bind(snapshot,generation,{side,side},Opaque)&&SUCCEEDED(scene.record(device,list,input)),"real typed native bank deferred generation");
    }
};
struct ScalarRead {
    Com<ID3D12Resource> buffer; D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* texture) {
        const auto desc=texture->GetDesc(); format=desc.Format; UINT rows=0; UINT64 row=0,total=0;
        device->GetCopyableFootprints(&desc,0,1,0,&footprint,&rows,&row,&total);
        D3D12_RESOURCE_DESC bytes{}; bytes.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; bytes.Width=total;
        bytes.Height=bytes.DepthOrArraySize=bytes.MipLevels=1; bytes.SampleDesc.Count=1; bytes.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_READBACK;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&bytes,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&buffer))),"bounded scalar AO observer");
        infra::transition(list,texture,readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION src{},dst{}; src.pResource=texture; src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst.pResource=buffer.Get(); dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint=footprint;
        list->CopyTextureRegion(&dst,0,0,0,&src,nullptr); infra::transition(list,texture,D3D12_RESOURCE_STATE_COPY_SOURCE,readState);
    }
    static float half(std::uint16_t v) {
        const unsigned sign=v>>15,exponent=(v>>10)&31,mantissa=v&1023;
        const double n=exponent?std::ldexp(1.+mantissa/1024.,static_cast<int>(exponent)-15):std::ldexp(double(mantissa),-24);
        return static_cast<float>(sign?-n:n);
    }
    std::vector<float> values() const {
        unsigned char* data=nullptr; require(SUCCEEDED(buffer->Map(0,nullptr,reinterpret_cast<void**>(&data))),"read completed AO scalar observer");
        std::vector<float> result(pixels);
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
            const auto* row=data+footprint.Offset+y*footprint.Footprint.RowPitch; float value=0;
            if(format==DXGI_FORMAT_R8_UNORM) value=row[x]/255.f;
            else if(format==DXGI_FORMAT_R16_FLOAT) { std::uint16_t lane=0; std::memcpy(&lane,row+x*2,2); value=half(lane); }
            else { require(format==DXGI_FORMAT_R32_FLOAT,"supported independent scalar observer format"); std::memcpy(&value,row+x*4,4); }
            result[y*side+x]=value;
        }
        buffer->Unmap(0,nullptr); return result;
    }
};
struct NativeRawObserver {
    std::array<Com<IUnknown>,46> dependencies;
    Com<ID3D12RootSignature> root;
    Com<ID3D12DescriptorHeap> sources,samplers,rtv;
    Com<ID3D12Resource> constants,target;
    Com<ID3D12PipelineState> pipeline;
    ScalarRead readback;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,const AmbientOcclusionFrame& owner,unsigned phase=0,bool depthProbe=false) {
        require(owner.valid()&&owner.parameters().enabled&&phase<3&&(depthProbe||phase==0),"native raw/depth float observer requires enabled real AO generation and valid captured phase");
        // Retain and bind the ACTUAL production phase-zero root, descriptor
        // tables, constants and authored inputs. Only the destination format
        // changes. No packet reconstruction or duplicate input upload occurs.
        dependencies=owner.retainDependencies();
        require(SUCCEEDED(dependencies[1].As(&root))&&SUCCEEDED(dependencies[5].As(&sources))&&
            SUCCEEDED(dependencies[13].As(&constants))&&SUCCEEDED(dependencies[45].As(&samplers)),"production raw root/tables/constant provenance for R32 observer");
        Com<ID3DBlob> vertex,pixel; std::string diagnostic;
        std::string source=nativeAmbientOcclusionShader();
        if(depthProbe) {
            source+="\nfloat depthProbePs(float4 position:SV_Position):SV_Target { static const float2 queries[16]={";
            for(unsigned i=0;i<depthQueries.size();++i) {
                if(i) source+=","; source+="float2("+std::to_string(depthQueries[i][0])+","+std::to_string(depthQueries[i][1])+")";
            }
            source+="}; return getDepth(queries[(uint)position.x]); }\n";
        }
        require(SUCCEEDED(opaque_geometry_detail::compile(source.c_str(),"vs","vs_5_0",vertex,&diagnostic))&&
            SUCCEEDED(opaque_geometry_detail::compile(source.c_str(),depthProbe?"depthProbePs":"aoPs","ps_5_0",pixel,&diagnostic)),diagnostic.c_str());
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{}; pso.pRootSignature=root.Get();
        pso.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()}; pso.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        pso.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_RED;
        pso.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pso.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pso.RasterizerState.DepthClipEnable=TRUE; pso.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        pso.SampleMask=UINT_MAX; pso.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pso.NumRenderTargets=1; pso.RTVFormats[0]=DXGI_FORMAT_R32_FLOAT; pso.SampleDesc.Count=1;
        require(SUCCEEDED(device->CreateGraphicsPipelineState(&pso,IID_PPV_ARGS(&pipeline))),"same production raw AO shader with only R32 target format");
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width=desc.Height=side;
        desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Format=DXGI_FORMAT_R32_FLOAT;
        desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET; D3D12_CLEAR_VALUE clear{}; clear.Format=desc.Format; clear.Color[0]=1;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&target))),"native R32 arithmetic observer target");
        D3D12_DESCRIPTOR_HEAP_DESC view{}; view.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; view.NumDescriptors=1;
        require(SUCCEEDED(device->CreateDescriptorHeap(&view,IID_PPV_ARGS(&rtv))),"native raw observer target descriptor");
        const auto handle=rtv->GetCPUDescriptorHandleForHeapStart(); device->CreateRenderTargetView(target.Get(),nullptr,handle);
        ID3D12DescriptorHeap* heaps[]={sources.Get(),samplers.Get()}; list->SetDescriptorHeaps(2,heaps);
        list->SetGraphicsRootSignature(root.Get()); list->SetPipelineState(pipeline.Get());
        list->SetGraphicsRootConstantBufferView(0,constants->GetGPUVirtualAddress()+phase*256);
        auto sourceTable=sources->GetGPUDescriptorHandleForHeapStart(),samplerTable=samplers->GetGPUDescriptorHandleForHeapStart();
        sourceTable.ptr+=phase*4*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        samplerTable.ptr+=phase*4*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        list->SetGraphicsRootDescriptorTable(1,sourceTable); list->SetGraphicsRootDescriptorTable(2,samplerTable);
        const D3D12_VIEWPORT viewport={0,0,float(side),float(side),0,1}; const D3D12_RECT scissor={0,0,LONG(side),LONG(side)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor); list->OMSetRenderTargets(1,&handle,FALSE,nullptr);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); list->DrawInstanced(3,1,0,0);
        infra::transition(list,target.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,readState); readback.record(device,list,target.Get());
    }
};
static std::vector<float> readScalar(ID3D12Device* device,ID3D12CommandQueue* queue,ID3D12Resource* resource) {
    CloudCommandContext c; require(SUCCEEDED(c.create(device,queue))&&SUCCEEDED(c.begin()),"scalar observer list"); ScalarRead r; r.record(device,c.list(),resource);
    require(SUCCEEDED(c.submit())&&SUCCEEDED(c.wait(30000)),"scalar observer fence"); return r.values();
}
static Image readMerged(ID3D12Device* device,ID3D12CommandQueue* queue,const OpaqueGeometryFrame& merged) {
    CloudCommandContext c; require(SUCCEEDED(c.create(device,queue))&&SUCCEEDED(c.begin()),"merge observer list");
    CloudReadback normal,z; infra::transition(c.list(),merged.normal(),readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(normal.create(device,merged.normal(),side,side))&&SUCCEEDED(normal.record(c.list(),merged.normal())),"merged encoded normal observer");
    infra::transition(c.list(),merged.normal(),D3D12_RESOURCE_STATE_COPY_SOURCE,readState);
    infra::transition(c.list(),merged.depth(),readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(z.create(device,merged.depth(),side,side))&&SUCCEEDED(z.record(c.list(),merged.depth())),"merged D32 observer");
    infra::transition(c.list(),merged.depth(),D3D12_RESOURCE_STATE_COPY_SOURCE,readState);
    require(SUCCEEDED(c.submit())&&SUCCEEDED(c.wait(30000)),"merge observer fence"); Image result;
    require(SUCCEEDED(normal.copyRgba32f(result.normal))&&SUCCEEDED(z.copyR32f(result.depth)),"decode merged observations"); return result;
}
static AmbientOcclusionParameters parameters(unsigned kind) {
    AmbientOcclusionParameters p; p.frame=frameNumber; p.extent={side,side}; p.enabled=kind!=4;
    p.useGtao=kind>=2&&kind!=9&&kind!=10; p.lightMapHdr=kind!=1&&kind!=7&&kind!=10&&kind!=11; p.inverseProjection=inverse(); p.projectionScaleX=1.2f;
    p.ssaoRadius=73; p.ssaoMaxRadius=40; p.ssaoFactor=.6f; p.ssaoFactorInverse=1/.6f;
    p.gtaoRadius=kind==3?20.f:1.7f;
    p.depthWrapU=p.depthWrapV=kind==6?SkyTextureWrap::Clamp:SkyTextureWrap::Repeat;
    p.depthLinear=kind==9||kind==11;
    for(unsigned pass=0;pass<2;++pass) {
        auto& b=p.blur[pass]; b.frame=frameNumber; b.extent={side,side}; b.inverseProjection=p.inverseProjection;
        b.delta={{pass?0.f:1.f,pass?1.f:0.f}}; b.distFactor=.025f; b.kernScale=kind==8?1.25f:.9375f;
        b.kernel={{{{1,1,0}},{{.8f,.51f,1}},{{.4f,.17f,2}},{{.11f,.023f,3}}}};
        b.depthWrapU=b.depthWrapV=p.depthWrapU;
        b.lightWrapU=b.lightWrapV=kind==6?SkyTextureWrap::Clamp:SkyTextureWrap::Mirror;
        if(kind>=9) {
            b.depthLinear=pass==0?!p.depthLinear:p.depthLinear;
            // Independent phase addressing is part of the captured contract.
            // Raw uses Repeat; horizontal Mirror, vertical Repeat/Clamp.
            b.depthWrapU=pass?SkyTextureWrap::Repeat:SkyTextureWrap::Mirror;
            b.depthWrapV=pass?SkyTextureWrap::Clamp:SkyTextureWrap::Mirror;
        }
    }
    require(p.valid(),"independently authored captured AO packet"); return p;
}
static SkyTextureSnapshot noise(bool axial=false) {
    SkyTextureSnapshot n; n.resource=9781; n.revision=1; n.format=SkyTextureFormat::LinearRGBA32F;
    n.filter=SkyTextureFilter::Point; n.u=n.v=SkyTextureWrap::Repeat; n.mips={{128,128,std::vector<std::uint8_t>(128*128*16)}};
    for(unsigned y=0;y<128;++y) for(unsigned x=0;x<128;++x) {
        // Authored values are exact binary half values in the real RGB16F GL
        // noise asset; float ownership does not invent a different rotation.
        const float a=((x+y)&1)?-.6015625f:.6015625f,b=((x+2*y)&2)?-.798828125f:.798828125f;
        const std::array<float,4> texel{{axial?1.f:a,axial?0.f:b,0,1}};
        std::memcpy(n.mips[0].bytes.data()+(y*128+x)*16,texel.data(),16);
    }
    require(n.validate()==SkyTextureCheck::Ready,"owned finite authored SSAO noise"); return n;
}
static int addressCell(int cell,SkyTextureWrap wrap) {
    if(wrap==SkyTextureWrap::Clamp) return std::clamp(cell,0,int(side)-1);
    const int period=wrap==SkyTextureWrap::Repeat?int(side):int(2*side),positive=((cell%period)+period)%period;
    return wrap==SkyTextureWrap::Mirror&&positive>=int(side)?int(2*side)-1-positive:positive;
}
static int address(double value,SkyTextureWrap wrap) { return addressCell(static_cast<int>(std::floor(value*side)),wrap); }
static unsigned addressedPixel(int x,int y,SkyTextureWrap wrapU,SkyTextureWrap wrapV,bool nativeFlipFirst=false) {
    x=addressCell(x,wrapU); y=addressCell(y,wrapV);
    return unsigned((nativeFlipFirst?y:int(side)-1-y)*int(side)+x);
}
static unsigned point(V2 uv,SkyTextureWrap wrapU=SkyTextureWrap::Clamp,SkyTextureWrap wrapV=SkyTextureWrap::Clamp,bool nativeFlipFirst=false) {
    const int x=address(uv[0],wrapU);
    const int glY=address(nativeFlipFirst?1-uv[1]:uv[1],wrapV);
    if(nativeFlipFirst) return unsigned(glY*int(side)+x);
    return unsigned((int(side)-1-glY)*int(side)+x);
}
static double linearDepth(const Image& image,V2 uv,SkyTextureWrap wrapU,SkyTextureWrap wrapV,bool nativeFlipFirst=false) {
    if(nativeFlipFirst) uv[1]=1-uv[1];
    const double sx=uv[0]*side-.5,sy=uv[1]*side-.5;
    const int ix=static_cast<int>(std::floor(sx)),iy=static_cast<int>(std::floor(sy));
    const double fx=sx-ix,fy=sy-iy;
    const auto at=[&](int x,int y) { return double(image.depth[addressedPixel(x,y,wrapU,wrapV,nativeFlipFirst)]); };
    return (at(ix,iy)*(1-fx)+at(ix+1,iy)*fx)*(1-fy)+(at(ix,iy+1)*(1-fx)+at(ix+1,iy+1)*fx)*fy;
}
static V3 positionDepth(V2 uv,const M4& inv,double depth) {
    const std::array<double,4> clip{{uv[0]*2-1,uv[1]*2-1,depth,1}}; std::array<double,4> eye{};
    for(unsigned c=0;c<4;++c) for(unsigned r=0;r<4;++r) eye[c]+=clip[r]*inv[r*4+c];
    return {{eye[0]/eye[3],eye[1]/eye[3],eye[2]/eye[3]}};
}
static V3 position(const Image& image,V2 uv,const M4& inv,SkyTextureWrap wrapU=SkyTextureWrap::Clamp,SkyTextureWrap wrapV=SkyTextureWrap::Clamp,bool nativeFlipFirst=false,bool linear=false) {
    return positionDepth(uv,inv,linear?linearDepth(image,uv,wrapU,wrapV,nativeFlipFirst):image.depth[point(uv,wrapU,wrapV,nativeFlipFirst)]);
}
static V3 norm(const Image& image,V2 uv) {
    const unsigned p=point(uv); const double a=image.normal[p*4]*4-2,b=image.normal[p*4+1]*4-2,f=a*a+b*b;
    const double g=std::sqrt(1-f/4); return {{a*g,b*g,1-f/2}};
}
static V2 centre(unsigned p) { return {{((p%side)+.5)/side,1-((p/side)+.5)/side}}; }
static double gtao(const Image& image,const AmbientOcclusionParameters& p,V2 uv,V3 N,bool noThickness=false,bool noFade=false,bool wrongY=false) {
    const auto P=position(image,uv,p.inverseProjection,p.depthWrapU,p.depthWrapV,false,p.depthLinear); if(infra::dot(N,N)<.1||-P[2]>60) return 1;
    N=infra::unit(N); const double radius=std::max(double(p.gtaoRadius),.1),screen=std::clamp(radius*p.projectionScaleX*.5/-P[2],3./side,.22);
    const int x=static_cast<int>(uv[0]*side),y=static_cast<int>((wrongY?1-uv[1]:uv[1])*side);
    const double phi=((x&3)^((y&3)*2))/8.*3.14159265; double total=0;
    for(unsigned slice=0;slice<3;++slice) {
        const double angle=phi+slice*(3.14159265/3); const V2 dir{{std::cos(angle),std::sin(angle)}}; double horizons[2]={};
        for(unsigned sideIndex=0;sideIndex<2;++sideIndex) for(unsigned j=1;j<=3;++j) {
            const double t=std::pow(j/3.,1.35)*screen*(sideIndex?-1:1); const V2 sample{{uv[0]+dir[0]*t,uv[1]+dir[1]*t}};
            if(sample[0]<.001||sample[0]>.999||sample[1]<.001||sample[1]>.999) break;
            const auto S=position(image,sample,p.inverseProjection,p.depthWrapU,p.depthWrapV,false,p.depthLinear); const V3 D{{S[0]-P[0],S[1]-P[1],S[2]-P[2]}};
            const double d2=infra::dot(D,D),distance=std::sqrt(d2); if(distance<=.001||distance>=radius) continue;
            const double nd=infra::dot(D,N),thickness=noThickness?1:infra::clamp(1-std::max(0.,nd-.25*radius)/(radius*.35));
            horizons[sideIndex]=std::max(horizons[sideIndex],std::max(0.,nd/distance)*thickness*infra::clamp(1-d2/(radius*radius)));
        }
        total+=(horizons[0]+horizons[1])*.5;
    }
    const double raw=infra::clamp(1-(total/3)*p.ssaoFactor),mb=infra::clamp(raw*((1+.35*raw)/1.35));
    return 1+(mb-1)*(noFade?1:infra::clamp((60+P[2])/25));
}
static double ao(const Image& image,const AmbientOcclusionParameters& p,const SkyTextureSnapshot& n,unsigned pixel,bool nativeFlipFirst=false) {
    if(!p.enabled) return 1; const auto uv=centre(pixel); const auto P=position(image,uv,p.inverseProjection,p.depthWrapU,p.depthWrapV,false,p.depthLinear),N=norm(image,uv);
    if(p.useGtao) return gtao(image,p,uv,N);
    const unsigned nx=unsigned(std::floor(uv[0]*side))%128,ny=unsigned(std::floor(uv[1]*side))%128;
    std::array<float,4> random{}; std::memcpy(random.data(),n.mips[0].bytes.data()+(ny*128+nx)*16,16);
    const std::array<V2,8> kernel{{{{-.015625,0}},{{.0625,0}},{{0,.140625}},{{0,-.25}},
        {{.7071*.390625,.7071*.390625}},{{-.7071*.5625,-.7071*.5625}},{{-.7071*.765625,.7071*.765625}},{{.7071,-.7071}}}};
    const double scale=std::min(p.ssaoRadius/-P[2],double(p.ssaoMaxRadius)); double hidden=0,points=0;
    for(const auto& k:kernel) {
        const double dot=k[0]/side*random[0]+k[1]/side*random[1];
        const V2 sample{{uv[0]+scale*(k[0]/side-2*dot*random[0]),uv[1]+scale*(k[1]/side-2*dot*random[1])}};
        const auto S=position(image,sample,p.inverseProjection,p.depthWrapU,p.depthWrapV,nativeFlipFirst,p.depthLinear); const V3 diff{{P[0]-S[0],P[1]-S[1],P[2]-S[2]}},offset{{S[0]-.05*N[0]-P[0],S[1]-.05*N[1]-P[1],S[2]-.05*N[2]-P[2]}};
        hidden+=(infra::dot(offset,N)>0?1:0)*std::min(1/infra::dot(diff,diff),double(p.ssaoFactorInverse)); points+=diff[2]>-1?1:0;
    }
    // The stock points==0 case has neutral finite output after its clamp on
    // this linked GL target; all authored non-sky surfaces also have >0 data.
    return points?infra::clamp(1-std::min(p.ssaoFactor*hidden/points,1.)):1;
}
static double blur(const Image& image,const AmbientOcclusionBlurParameters& p,const std::vector<float>& source,unsigned pixel,bool wrongRed=false,bool noJitter=false) {
    const auto uv=centre(pixel); const auto N=norm(image,uv),P=position(image,uv,p.inverseProjection,p.depthWrapU,p.depthWrapV,false,p.depthLinear);
    // Clear encoded normal0 makes the stock plane comparison NaN <= tolerance
    // false for every neighbour. Return its centre normalization directly;
    // never convert floor(NaN) to a C++ integer in the independent observer.
    if(std::any_of(N.begin(),N.end(),[](double value) { return !std::isfinite(value); })) return source[pixel];
    V2 delta{{p.kernScale*p.delta[0]/(1+N[0]*N[0]),p.kernScale*p.delta[1]/(1+N[1]*N[1])}};
    for(auto& lane:delta) lane/=std::max(-P[2]*p.distFactor,1.);
    const unsigned component=wrongRed?0:1; double weight=p.kernel[0][component],value=weight*source[pixel];
    V2 pixelUv{{uv[0]*side,uv[1]*side}}; double phase=.5*(pixelUv[0]+pixelUv[1]); phase=(phase-std::floor(phase))*2;
    if(!noJitter) for(unsigned c=0;c<2;++c) pixelUv[c]+=(phase-.5)*p.kernel[1][2]*delta[c]*.5;
    std::array<std::array<double,3>,7> kernel{};
    for(unsigned i=0;i<4;++i) for(unsigned c=0;c<3;++c) kernel[i*2][c]=p.kernel[i][c];
    for(unsigned i=1;i<7;i+=2) for(unsigned c=0;c<3;++c) kernel[i][c]=(kernel[i-1][c]+kernel[i+1][c])*.5;
    for(unsigned s=0;s<2;++s) for(unsigned k=1;k<7;++k) {
        const V2 sample{{(pixelUv[0]+kernel[k][2]*delta[0]*2*(s?-1:1))/side,(pixelUv[1]+kernel[k][2]*delta[1]*2*(s?-1:1))/side}};
        const auto S=position(image,sample,p.inverseProjection,p.depthWrapU,p.depthWrapV,false,p.depthLinear); const double plane=infra::dot(N,{{S[0]-P[0],S[1]-P[1],S[2]-P[2]}});
        if(plane*plane<=P[2]*P[2]*.00005) { value+=source[point(sample,p.lightWrapU,p.lightWrapV)]*kernel[k][component]; weight+=kernel[k][component]; }
    }
    return std::max(value/weight,0.);
}
// This interval is ONLY for the actual GL hardware Linear sampler. Native
// getDepth uses four float Loads/lerps and keeps the original strict double
// arithmetic gate. The GL observer admits at most one local 1/256 texel step
// (the numeric D3D12_SUBTEXEL_FRACTIONAL_BIT_COUNT value); propagate the LOCAL
// four-texel gradient through eye reconstruction and every depth gate. This
// 1/256 is a BOUNDED FIXTURE hypothesis, checked against actual linked GL
// depth queries/float outputs on this adapter, not a normative GL guarantee.
// The SDK constant specifies D3D precision only. Never add blanket AO/output
// slack; report exact intervals and their maximum width. Integer wrapping is
// applied before Yflip (OpenGL4.6 section8.14).
struct Range { double lo=0,hi=0; };
static Range range(double v) { return {v,v}; }
static Range span(double a,double b) { return {std::min(a,b),std::max(a,b)}; }
static Range add(Range a,Range b) { return {a.lo+b.lo,a.hi+b.hi}; }
static Range negate(Range a) { return {-a.hi,-a.lo}; }
static Range subtract(Range a,Range b) { return add(a,negate(b)); }
static Range multiply(Range a,Range b) {
    const std::array<double,4> products{{a.lo*b.lo,a.lo*b.hi,a.hi*b.lo,a.hi*b.hi}};
    return {*std::min_element(products.begin(),products.end()),*std::max_element(products.begin(),products.end())};
}
static Range square(Range a) { return {a.lo<=0&&a.hi>=0?0:std::min(a.lo*a.lo,a.hi*a.hi),std::max(a.lo*a.lo,a.hi*a.hi)}; }
static Range saturate(Range a) { return {infra::clamp(a.lo),infra::clamp(a.hi)}; }
static Range maximum(Range a,Range b) { return {std::max(a.lo,b.lo),std::max(a.hi,b.hi)}; }
static Range linearDepthRange(const Image& image,V2 uv,SkyTextureWrap wrapU,SkyTextureWrap wrapV) {
    const double sx=uv[0]*side-.5,sy=uv[1]*side-.5;
    // The full-screen pixel-centre coordinates are exact binary fractions;
    // sampling a texel centre has no fractional coefficient quantization.
    if(sx==std::floor(sx)&&sy==std::floor(sy)) return range(linearDepth(image,uv,wrapU,wrapV));
    constexpr double step=1./double(1u<<D3D12_SUBTEXEL_FRACTIONAL_BIT_COUNT);
    const auto candidates=[&](double coordinate) {
        std::vector<double> values{coordinate-step,coordinate+step};
        const double edge=std::ceil(coordinate-step); if(edge<=coordinate+step) values.push_back(edge);
        return values;
    };
    Range result{1,0};
    for(double x:candidates(sx)) for(double y:candidates(sy)) {
        const double d=linearDepth(image,{{(x+.5)/side,(y+.5)/side}},wrapU,wrapV);
        result.lo=std::min(result.lo,d); result.hi=std::max(result.hi,d);
    }
    return result;
}
using PositionRange=std::array<Range,3>;
static PositionRange positionRange(const Image& image,V2 uv,const M4& inv,SkyTextureWrap wrapU,SkyTextureWrap wrapV,bool linear) {
    const Range d=linear?linearDepthRange(image,uv,wrapU,wrapV):range(image.depth[point(uv,wrapU,wrapV)]);
    // Each reconstructed component is an affine/affine function of depth.
    // Its derivative has a constant sign while W has no pole, so endpoints
    // bound it exactly rather than duplicating interval W in a quotient.
    const auto a=positionDepth(uv,inv,d.lo),b=positionDepth(uv,inv,d.hi);
    const double wa=(uv[0]*2-1)*inv[3]+(uv[1]*2-1)*inv[7]+d.lo*inv[11]+inv[15];
    const double wb=(uv[0]*2-1)*inv[3]+(uv[1]*2-1)*inv[7]+d.hi*inv[11]+inv[15];
    require(wa*wb>0,"bounded Linear sampler eye reconstruction has no inverse-projection pole");
    return {{span(a[0],b[0]),span(a[1],b[1]),span(a[2],b[2])}};
}
static Range dotRange(const PositionRange& a,V3 b) {
    Range result; for(unsigned c=0;c<3;++c) result=add(result,multiply(a[c],range(b[c]))); return result;
}
static PositionRange difference(const PositionRange& a,V3 b) {
    PositionRange result; for(unsigned c=0;c<3;++c) result[c]=subtract(a[c],range(b[c])); return result;
}
static Range squaredLength(const PositionRange& a) {
    Range result; for(const auto& c:a) result=add(result,square(c)); return result;
}
static Range rawGlRange(const Image& image,const AmbientOcclusionParameters& p,const SkyTextureSnapshot& n,unsigned pixel) {
    const double ideal=ao(image,p,n,pixel); if(!p.depthLinear||!p.enabled) return range(ideal);
    const V2 uv=centre(pixel); const auto P=position(image,uv,p.inverseProjection,p.depthWrapU,p.depthWrapV,false,true); auto N=norm(image,uv);
    if(std::any_of(N.begin(),N.end(),[](double v) { return !std::isfinite(v); })) return range(ideal);
    if(p.useGtao) {
        if(infra::dot(N,N)<.1||-P[2]>60) return range(1);
        N=infra::unit(N); const double radius=std::max(double(p.gtaoRadius),.1),screen=std::clamp(radius*p.projectionScaleX*.5/-P[2],3./side,.22);
        const int x=static_cast<int>(uv[0]*side),y=static_cast<int>(uv[1]*side);
        const double phi=((x&3)^((y&3)*2))/8.*3.14159265; Range total;
        for(unsigned slice=0;slice<3;++slice) {
            const double angle=phi+slice*(3.14159265/3); const V2 dir{{std::cos(angle),std::sin(angle)}}; std::array<Range,2> horizons{};
            for(unsigned sign=0;sign<2;++sign) for(unsigned j=1;j<=3;++j) {
                const double t=std::pow(j/3.,1.35)*screen*(sign?-1:1); const V2 sample{{uv[0]+dir[0]*t,uv[1]+dir[1]*t}};
                if(sample[0]<.001||sample[0]>.999||sample[1]<.001||sample[1]>.999) break;
                const auto D=difference(positionRange(image,sample,p.inverseProjection,p.depthWrapU,p.depthWrapV,true),P);
                const auto d2=squaredLength(D); if(d2.hi<=.000001||d2.lo>=radius*radius) continue;
                const auto nd=dotRange(D,N);
                const Range weight=saturate(subtract(range(1),multiply(maximum(range(0),subtract(nd,range(.25*radius))),range(1/(radius*.35)))));
                const Range falloff=saturate(subtract(range(1),multiply(d2,range(1/(radius*radius)))));
                const Range elevation{std::max(0.,nd.lo)/std::sqrt(std::max(d2.hi,.000001)),std::min(1.,std::max(0.,nd.hi)/std::sqrt(std::max(d2.lo,.000001)))};
                auto contribution=multiply(multiply(elevation,weight),falloff);
                if(d2.lo<=.000001||d2.hi>=radius*radius) contribution.lo=0;
                horizons[sign]=maximum(horizons[sign],contribution);
            }
            total=add(total,multiply(add(horizons[0],horizons[1]),range(.5)));
        }
        const auto raw=saturate(subtract(range(1),multiply(total,range(p.ssaoFactor/3))));
        const auto multibounce=saturate(multiply(raw,multiply(add(range(1),multiply(raw,range(.35))),range(1/1.35))));
        return add(range(1),multiply(subtract(multibounce,range(1)),range(infra::clamp((60+P[2])/25))));
    }
    const unsigned nx=unsigned(std::floor(uv[0]*side))%128,ny=unsigned(std::floor(uv[1]*side))%128;
    std::array<float,4> random{}; std::memcpy(random.data(),n.mips[0].bytes.data()+(ny*128+nx)*16,16);
    const std::array<V2,8> kernel{{{{-.015625,0}},{{.0625,0}},{{0,.140625}},{{0,-.25}},
        {{.7071*.390625,.7071*.390625}},{{-.7071*.5625,-.7071*.5625}},{{-.7071*.765625,.7071*.765625}},{{.7071,-.7071}}}};
    const double scale=std::min(p.ssaoRadius/-P[2],double(p.ssaoMaxRadius)); Range hidden,points;
    for(const auto& k:kernel) {
        const double dot=k[0]/side*random[0]+k[1]/side*random[1];
        const V2 sample{{uv[0]+scale*(k[0]/side-2*dot*random[0]),uv[1]+scale*(k[1]/side-2*dot*random[1])}};
        const auto D=difference(positionRange(image,sample,p.inverseProjection,p.depthWrapU,p.depthWrapV,true),P);
        const auto d2=squaredLength(D),funky=subtract(dotRange(D,N),range(.05*infra::dot(N,N)));
        const Range inverseDistance{std::min(d2.hi>0?1/d2.hi:double(p.ssaoFactorInverse),double(p.ssaoFactorInverse)),
            std::min(d2.lo>0?1/d2.lo:double(p.ssaoFactorInverse),double(p.ssaoFactorInverse))};
        if(funky.hi>0) hidden=add(hidden,{funky.lo>0?inverseDistance.lo:0,inverseDistance.hi});
        // D is S-P; stock counts P.z-S.z > -1, hence D.z < 1.
        points=add(points,{D[2].hi<1?1.:0.,D[2].lo<1?1.:0.});
    }
    if(points.hi==0) return range(1);
    const double minimum=points.lo>0?infra::clamp(1-p.ssaoFactor*hidden.hi/points.lo):0;
    return {minimum,infra::clamp(1-p.ssaoFactor*hidden.lo/points.hi)};
}
static Range blurGlRange(const Image& image,const AmbientOcclusionBlurParameters& p,const std::vector<float>& source,unsigned pixel) {
    const double ideal=blur(image,p,source,pixel); if(!p.depthLinear) return range(ideal);
    const auto uv=centre(pixel); const auto N=norm(image,uv),P=position(image,uv,p.inverseProjection,p.depthWrapU,p.depthWrapV,false,true);
    if(std::any_of(N.begin(),N.end(),[](double v) { return !std::isfinite(v); })) return range(ideal);
    V2 delta{{p.kernScale*p.delta[0]/(1+N[0]*N[0]),p.kernScale*p.delta[1]/(1+N[1]*N[1])}};
    for(auto& lane:delta) lane/=std::max(-P[2]*p.distFactor,1.);
    V2 origin{{uv[0]*side,uv[1]*side}}; double jitter=.5*(origin[0]+origin[1]); jitter=(jitter-std::floor(jitter))*2;
    for(unsigned c=0;c<2;++c) origin[c]+=(jitter-.5)*p.kernel[1][2]*delta[c]*.5;
    std::array<std::array<double,3>,7> kernel{};
    for(unsigned i=0;i<4;++i) for(unsigned c=0;c<3;++c) kernel[i*2][c]=p.kernel[i][c];
    for(unsigned i=1;i<7;i+=2) for(unsigned c=0;c<3;++c) kernel[i][c]=(kernel[i-1][c]+kernel[i+1][c])*.5;
    double sum=source[pixel]*p.kernel[0][1],weight=p.kernel[0][1]; std::vector<std::pair<double,double>> optional;
    for(unsigned sign=0;sign<2;++sign) for(unsigned tap=1;tap<7;++tap) {
        const V2 sample{{(origin[0]+kernel[tap][2]*delta[0]*2*(sign?-1:1))/side,(origin[1]+kernel[tap][2]*delta[1]*2*(sign?-1:1))/side}};
        const auto D=difference(positionRange(image,sample,p.inverseProjection,p.depthWrapU,p.depthWrapV,true),P);
        const auto plane2=square(dotRange(D,N)); const double tolerance=P[2]*P[2]*.00005;
        if(plane2.lo>tolerance) continue;
        const double value=source[point(sample,p.lightWrapU,p.lightWrapV)],w=kernel[tap][1];
        if(plane2.hi<=tolerance) { sum+=value*w; weight+=w; } else optional.emplace_back(value,w);
    }
    // Uncertain depth predicates select subsets of positive-weight taps. The
    // extremal normalized mean includes only optional values below/above the
    // evolving mean. This keeps constant images exactly1 even at a depth edge.
    std::sort(optional.begin(),optional.end()); double lowSum=sum,lowWeight=weight,highSum=sum,highWeight=weight;
    for(const auto& tap:optional) if(tap.first<lowSum/lowWeight) { lowSum+=tap.first*tap.second; lowWeight+=tap.second; }
    for(auto it=optional.rbegin();it!=optional.rend();++it) if(it->first>highSum/highWeight) { highSum+=it->first*it->second; highWeight+=it->second; }
    return {std::max(0.,lowSum/lowWeight),std::max(0.,highSum/highWeight)};
}
static double storageBound(double expected,bool halfStore) {
    // Separate actual target storage and a fixed 512-operation float envelope.
    // Native arithmetic uses explicit float Linear interpolation when selected;
    // hardware Linear sampling error is checked separately, never stored here.
    return (halfStore?infra::halfUlp(expected):.5/255.)+512*double(std::numeric_limits<float>::epsilon())*std::max(1.,std::abs(expected));
}
static double arithmeticEnvelope(double expected) {
    return 512*double(std::numeric_limits<float>::epsilon())*std::max(1.,std::abs(expected));
}
static bool arithmeticAccepted(double actual,double expected) {
    return std::isfinite(actual)&&std::isfinite(expected)&&std::abs(actual-expected)<=arithmeticEnvelope(expected);
}
static void closeArithmetic(double actual,double expected,const char* label,unsigned pixel,unsigned phase) {
    const double envelope=arithmeticEnvelope(expected);
    if(!arithmeticAccepted(actual,expected)) {
        std::cerr<<label<<" phase="<<phase<<" pixel="<<pixel<<" actual="<<actual<<" double="<<expected<<" fixedFloatEnvelope="<<envelope<<std::endl;
        require(false,label);
    }
}
static bool hardwareArithmeticAccepted(double actual,Range expected) {
    const double envelope=arithmeticEnvelope(std::max(std::abs(expected.lo),std::abs(expected.hi)));
    return std::isfinite(actual)&&std::isfinite(expected.lo)&&std::isfinite(expected.hi)&&
        actual>=expected.lo-envelope&&actual<=expected.hi+envelope;
}
static void closeHardwareArithmetic(double actual,Range expected,const char* label,unsigned pixel,unsigned phase) {
    const double envelope=arithmeticEnvelope(std::max(std::abs(expected.lo),std::abs(expected.hi)));
    if(!hardwareArithmeticAccepted(actual,expected)) {
        std::cerr.precision(17);
        std::cerr<<label<<" phase="<<phase<<" x="<<pixel%side<<" y="<<pixel/side<<" actual="<<actual
            <<" localSamplerPropagatedDoubleInterval="<<expected.lo<<","<<expected.hi<<" fixedFloatEnvelope="<<envelope<<std::endl;
        require(false,label);
    }
}
static std::array<int,2> glUnormCandidates(double shaderFloat) {
    const double byteUnits=infra::clamp(shaderFloat)*255;
    return {{static_cast<int>(std::floor(byteUnits)),static_cast<int>(std::ceil(byteUnits))}};
}
static bool glUnormAccepted(double actual,double shaderFloat) {
    if(!std::isfinite(actual)||!std::isfinite(shaderFloat)||actual<0||actual>1) return false;
    const auto candidates=glUnormCandidates(shaderFloat); const int byte=static_cast<int>(std::lround(actual*255));
    // OpenGL 4.6 sections 2.3.5 (Eq.2.3) and 17.3.8 permit either adjacent
    // fixed-point value even with DITHER disabled. This is an exact code
    // membership test, not a widened numerical error bound. The tiny final
    // term covers only the normalized float readback of a known integer byte.
    return (byte==candidates[0]||byte==candidates[1])&&
        std::abs(actual-double(byte)/255)<=2*double(std::numeric_limits<float>::epsilon());
}
static void closeGlUnorm(double actual,double shaderFloat,unsigned pixel,unsigned phase) {
    if(!glUnormAccepted(actual,shaderFloat)) {
        const auto candidates=glUnormCandidates(shaderFloat);
        std::cerr.precision(17);
        std::cerr<<"GL fixed conversion phase="<<phase<<" pixel="<<pixel<<" preStore="<<shaderFloat
            <<" actual="<<actual<<" actualByte="<<std::lround(actual*255)<<" allowedBytes="<<candidates[0]<<","<<candidates[1]<<std::endl;
        require(false,"actual GL UNORM store belongs to exact adjacent byte candidates from verified shader float");
    }
}
static double glUnormStorageEnvelope(double shaderFloat,double independentReference) {
    const auto candidates=glUnormCandidates(shaderFloat);
    return std::max(std::abs(double(candidates[0])/255-independentReference),
        std::abs(double(candidates[1])/255-independentReference))+2*double(std::numeric_limits<float>::epsilon());
}
static bool nativeRawUnormAccepted(double actual,double shaderFloat) {
    if(!std::isfinite(actual)||!std::isfinite(shaderFloat)||actual<0||actual>1) return false;
    const int byte=static_cast<int>(std::lround(actual*255));
    // This is the hardware RAW R8 RT store, not the final blur's explicit
    // floor(saturate(result)*255+.5). D3D12 permits 0.6 integer ULP for the
    // hardware float-to-integer conversion (SDK constant, d3d12.h), while
    // the final shader RN boundary remains checked by the old 0.5-LSB bound.
    return std::abs(double(byte)-infra::clamp(shaderFloat)*255)<=double(D3D12_FLOAT32_TO_INTEGER_TOLERANCE_IN_ULP)&&
        std::abs(actual-double(byte)/255)<=2*double(std::numeric_limits<float>::epsilon());
}
static void closeNativeRawUnorm(double actual,double shaderFloat,unsigned pixel) {
    if(!nativeRawUnormAccepted(actual,shaderFloat)) {
        std::cerr.precision(17);
        std::cerr<<"native raw R8 conversion pixel="<<pixel<<" observedShaderFloat="<<shaderFloat<<" byteUnits="<<infra::clamp(shaderFloat)*255
            <<" actual="<<actual<<" actualByte="<<std::lround(actual*255)<<" integerUlpLimit="<<D3D12_FLOAT32_TO_INTEGER_TOLERANCE_IN_ULP<<std::endl;
        require(false,"native raw R8 hardware conversion conforms to SDK 0.6 integer ULP from independently verified native shader arithmetic");
    }
}
static double nativeRawUnormStorageEnvelope(double shaderFloat,double independentReference) {
    return std::abs(infra::clamp(shaderFloat)-independentReference)+double(D3D12_FLOAT32_TO_INTEGER_TOLERANCE_IN_ULP)/255+
        2*double(std::numeric_limits<float>::epsilon());
}
static void describeBlur(const Image& image,const AmbientOcclusionBlurParameters& p,const std::vector<float>& source,unsigned pixel) {
    const auto uv=centre(pixel); const auto N=norm(image,uv),P=position(image,uv,p.inverseProjection,p.depthWrapU,p.depthWrapV);
    V2 delta{{p.kernScale*p.delta[0]/(1+N[0]*N[0]),p.kernScale*p.delta[1]/(1+N[1]*N[1])}};
    for(auto& lane:delta) lane/=std::max(-P[2]*p.distFactor,1.);
    V2 origin{{uv[0]*side,uv[1]*side}}; double jitter=.5*(origin[0]+origin[1]); jitter=(jitter-std::floor(jitter))*2;
    for(unsigned c=0;c<2;++c) origin[c]+=(jitter-.5)*p.kernel[1][2]*delta[c]*.5;
    std::array<std::array<double,3>,7> kernel{};
    for(unsigned i=0;i<4;++i) for(unsigned c=0;c<3;++c) kernel[i*2][c]=p.kernel[i][c];
    for(unsigned i=1;i<7;i+=2) for(unsigned c=0;c<3;++c) kernel[i][c]=(kernel[i-1][c]+kernel[i+1][c])*.5;
    std::cerr<<"[Blur taps] centre="<<source[pixel]<<" Pz="<<P[2]<<" normal="<<N[0]<<","<<N[1]<<","<<N[2]<<" delta="<<delta[0]<<","<<delta[1]<<" originPixels="<<origin[0]<<","<<origin[1]<<std::endl;
    for(unsigned sign=0;sign<2;++sign) for(unsigned tap=1;tap<7;++tap) {
        const V2 sample{{(origin[0]+kernel[tap][2]*delta[0]*2*(sign?-1:1))/side,(origin[1]+kernel[tap][2]*delta[1]*2*(sign?-1:1))/side}};
        const auto S=position(image,sample,p.inverseProjection,p.depthWrapU,p.depthWrapV); const auto depthPixel=point(sample,p.depthWrapU,p.depthWrapV),lightPixel=point(sample,p.lightWrapU,p.lightWrapV);
        const double d=infra::dot(N,{{S[0]-P[0],S[1]-P[1],S[2]-P[2]}});
        std::cerr<<" sign="<<sign<<" tap="<<tap<<" GLuv="<<sample[0]<<","<<sample[1]<<" depthIndex="<<depthPixel<<" lightIndex="<<lightPixel
            <<" depth="<<image.depth[depthPixel]<<" green="<<source[lightPixel]<<" weight="<<kernel[tap][1]<<" plane="<<d<<" accepted="<<(d*d<=P[2]*P[2]*.00005)<<std::endl;
    }
}
static void close(double actual,double expected,bool halfStore,const char* label,unsigned pixel) {
    const double tolerance=storageBound(expected,halfStore);
    if(!std::isfinite(actual)||!std::isfinite(expected)||std::abs(actual-expected)>tolerance) {
        std::cerr<<label<<" x="<<pixel%side<<" y="<<pixel/side<<" actual="<<actual<<" expected="<<expected<<" storage+float="<<tolerance<<std::endl;
        require(false,label);
    }
}
struct Stock {
    Api& api; GLuint aoProgram=0,blurProgram=0,invalidProgram=0,probeProgram=0,vao=0,vbo=0,fbo=0;
    std::array<GLuint,7> textures{};
    std::array<std::vector<float>,3> beforeStoreRgba,storedRgba;
    bool capturedDither=false;
    explicit Stock(Api& a):api(a) {
        const std::string fetch="uniform sampler2D normalMap; uniform sampler2D depthMap; uniform mat4 inv_proj;\n"
            "vec4 decodeNormal(vec4 enc); vec4 getNorm(vec2 uv){return decodeNormal(texture(normalMap,uv));}\n"
            "vec4 getPosition(vec2 uv){float d=texture(depthMap,uv).r;vec4 p=inv_proj*vec4(uv*2.-1.,2.*d-1.,1);p/=p.w;p.w=1.;return p;}\n"
            "float sampleDirectionalShadow(vec3 p,vec3 n,vec2 uv){return 1.;} float sampleSpotShadow(vec3 p,vec3 n,int i,vec2 uv){return 1.;}\n";
        const auto fragment=[&](GLuint program,const std::string& text) {
            const GLuint shader=api.glCreateShader(GL_FRAGMENT_SHADER); const char* bytes=text.c_str(); api.glShaderSource(shader,1,&bytes,nullptr); api.glCompileShader(shader);
            GLint good=0; api.glGetShaderiv(shader,GL_COMPILE_STATUS,&good); if(!good) { char log[8192]={}; api.glGetShaderInfoLog(shader,sizeof(log),nullptr,log); std::cerr<<log; }
            require(good!=0,"stock AO exact fetch provider compile"); api.glAttachShader(program,shader); api.glDeleteShader(shader);
        };
        const auto link=[&](bool blurMain,bool invalid) {
            const GLuint program=api.glCreateProgram(); api.attach(program,GL_VERTEX_SHADER,"class2/deferred/sunLightV.glsl","");
            if(invalid) fragment(program,"#version 420 core\nout vec4 frag_color;float calcGTAO(vec4 p,vec3 n,vec2 uv);void main(){frag_color=vec4(calcGTAO(vec4(0,0,-4,1),vec3(0),vec2(.5)));}");
            else api.attach(program,GL_FRAGMENT_SHADER,blurMain?"class1/deferred/blurLightF.glsl":"class2/deferred/sunLightSSAOF.glsl","");
            api.attach(program,GL_FRAGMENT_SHADER,"class1/deferred/globalF.glsl","");
            fragment(program,"#version 420 core\n"+fetch);
            if(!blurMain) api.attach(program,GL_FRAGMENT_SHADER,"class1/deferred/aoUtil.glsl","");
            api.glLinkProgram(program); GLint good=0; api.glGetProgramiv(program,GL_LINK_STATUS,&good);
            if(!good) { char log[8192]={}; api.glGetProgramInfoLog(program,sizeof(log),nullptr,log); std::cerr<<log; }
            require(good!=0,"link unchanged full stock AO or blur main"); return program;
        };
        aoProgram=link(false,false); blurProgram=link(true,false); invalidProgram=link(false,true);
        probeProgram=api.glCreateProgram(); api.attach(probeProgram,GL_VERTEX_SHADER,"class2/deferred/sunLightV.glsl","");
        fragment(probeProgram,"#version 420 core\nuniform sampler2D tags; uniform vec2 query; out vec4 frag_color; void main(){frag_color=texture(tags,query);}");
        api.glLinkProgram(probeProgram); GLint probeLinked=0; api.glGetProgramiv(probeProgram,GL_LINK_STATUS,&probeLinked); require(probeLinked!=0,"link actual GL Point wrap probe");
        api.glGenVertexArrays(1,&vao); api.glGenBuffers(1,&vbo); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        const float triangle[9]={-1,-1,0,3,-1,0,-1,3,0}; api.glBufferData(GL_ARRAY_BUFFER,sizeof(triangle),triangle,GL_STATIC_DRAW);
        api.glGenFramebuffers(1,&fbo); glGenTextures(static_cast<GLsizei>(textures.size()),textures.data());
    }
    void bind(GLuint program,const Image& image,const AmbientOcclusionParameters& p,const SkyTextureSnapshot& n) {
        api.glUseProgram(program); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        const GLint position=api.glGetAttribLocation(program,"position"); require(position>=0,"stock full-screen position active");
        api.glEnableVertexAttribArray(static_cast<GLuint>(position)); api.glVertexAttribPointer(static_cast<GLuint>(position),3,GL_FLOAT,GL_FALSE,3*sizeof(float),nullptr);
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glViewport(0,0,side,side); glDisable(GL_BLEND); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_ALWAYS); glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDepthRange(0,1);
        const auto setFloat=[&](const char* name,float value) { api.glUniform1f(api.glGetUniformLocation(program,name),value); };
        const auto inverseGl=glInverseFor(p.inverseProjection); api.glUniformMatrix4fv(api.glGetUniformLocation(program,"inv_proj"),1,GL_FALSE,inverseGl.data());
        const std::array<float,2> resolution{{float(side),float(side)}}; api.glUniform2fv(api.glGetUniformLocation(program,"screen_res"),1,resolution.data());
        setFloat("ssao_radius",p.ssaoRadius); setFloat("ssao_max_radius",p.ssaoMaxRadius); setFloat("ssao_factor",p.ssaoFactor); setFloat("ssao_factor_inv",p.ssaoFactorInverse);
        setFloat("gtao_radius",p.gtaoRadius); api.glUniform1i(api.glGetUniformLocation(program,"use_gtao"),p.useGtao?1:0);
        auto projection=infra::identity(); projection[0]=p.projectionScaleX; api.glUniformMatrix4fv(api.glGetUniformLocation(program,"projection_matrix"),1,GL_FALSE,projection.data());
        std::vector<float> normal(pixels*4),depth(pixels); for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
            const unsigned glPixel=y*side+x,nativePixel=(side-1-y)*side+x; depth[glPixel]=image.depth[nativePixel];
            std::copy_n(image.normal.begin()+nativePixel*4,4,normal.begin()+glPixel*4);
        }
        for(unsigned unit=0;unit<3;++unit) {
            api.glActiveTexture(GL_TEXTURE0+unit); api.glBindSampler(unit,0); glBindTexture(GL_TEXTURE_2D,textures[unit]);
            const GLint filter=unit==1&&p.depthLinear?GL_LINEAR:GL_NEAREST;
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,unit==2?GL_REPEAT:(unit==1?glWrap(p.depthWrapU):GL_CLAMP_TO_EDGE));
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,unit==2?GL_REPEAT:(unit==1?glWrap(p.depthWrapV):GL_CLAMP_TO_EDGE));
            if(unit==0) glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,normal.data());
            if(unit==1) glTexImage2D(GL_TEXTURE_2D,0,GL_R32F,side,side,0,GL_RED,GL_FLOAT,depth.data());
            if(unit==2) glTexImage2D(GL_TEXTURE_2D,0,GL_RGB16F,128,128,0,GL_RGBA,GL_FLOAT,n.mips[0].bytes.data());
            api.glUniform1i(api.glGetUniformLocation(program,unit==0?"normalMap":(unit==1?"depthMap":"noiseMap")),static_cast<GLint>(unit));
        }
    }
    void target(unsigned index,bool hdr) {
        api.glActiveTexture(GL_TEXTURE7); glBindTexture(GL_TEXTURE_2D,textures[index]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D,0,hdr?GL_RGBA16F:GL_RGBA8,side,side,0,GL_RGBA,GL_FLOAT,nullptr);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,textures[index],0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"owned stock AO/blur framebuffer");
    }
    void floatTarget() {
        api.glActiveTexture(GL_TEXTURE7); glBindTexture(GL_TEXTURE_2D,textures[6]);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,nullptr);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,textures[6],0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"unchanged GL program diagnostic pre-store float target");
    }
    std::vector<float> readRgba() {
        std::vector<float> glRgba(pixels*4),nativeRgba(pixels*4); glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,glRgba.data());
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) std::copy_n(glRgba.begin()+((side-1-y)*side+x)*4,4,nativeRgba.begin()+(y*side+x)*4);
        return nativeRgba;
    }
    std::vector<float> read() {
        const auto rgba=readRgba(); std::vector<float> green(pixels); for(unsigned p=0;p<pixels;++p) green[p]=rgba[p*4+1]; return green;
    }
    std::array<std::vector<float>,3> draw(const Image& image,const AmbientOcclusionParameters& p,const SkyTextureSnapshot& n) {
        capturedDither=glIsEnabled(GL_DITHER)!=0;
        bind(aoProgram,image,p,n); target(3,p.lightMapHdr); glDrawArrays(GL_TRIANGLES,0,3); std::array<std::vector<float>,3> result; result[0]=read(); storedRgba[0]=readRgba();
        floatTarget(); glDrawArrays(GL_TRIANGLES,0,3); beforeStoreRgba[0]=readRgba();
        AmbientOcclusionParameters captured; AmbientOcclusionNoiseBinding binding; std::string diagnostic; GLint unit=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&unit);
        require(captureAmbientOcclusionParameters(api,aoProgram,frameNumber,{side,side},true,p.lightMapHdr,captured,binding,diagnostic),diagnostic.c_str());
        GLint after=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&after); require(unit==after&&captured.inverseProjection==p.inverseProjection&&captured.useGtao==p.useGtao&&captured.ssaoFactor==p.ssaoFactor&&captured.depthWrapU==p.depthWrapU&&captured.depthWrapV==p.depthWrapV&&captured.depthLinear==p.depthLinear,"actual linked AO typed capture/orientation/wrap/filter and raw active-unit preservation");
        if(!p.useGtao) require(binding.texture==textures[2]&&binding.extent.width==128&&binding.internalFormat==GL_RGB16F,"actual linked authored SSAO RGB16F noise binding");
        for(unsigned pass=0;pass<2;++pass) {
            api.glUseProgram(blurProgram); const GLint position=api.glGetAttribLocation(blurProgram,"position"); api.glEnableVertexAttribArray(static_cast<GLuint>(position));
            api.glVertexAttribPointer(static_cast<GLuint>(position),3,GL_FLOAT,GL_FALSE,3*sizeof(float),nullptr);
            const auto g=glInverseFor(p.blur[pass].inverseProjection); api.glUniformMatrix4fv(api.glGetUniformLocation(blurProgram,"inv_proj"),1,GL_FALSE,g.data());
            const std::array<float,2> resolution{{float(side),float(side)}}; api.glUniform2fv(api.glGetUniformLocation(blurProgram,"screen_res"),1,resolution.data());
            api.glUniform1i(api.glGetUniformLocation(blurProgram,"normalMap"),0); api.glUniform1i(api.glGetUniformLocation(blurProgram,"depthMap"),1);
            api.glUniform2fv(api.glGetUniformLocation(blurProgram,"delta"),1,p.blur[pass].delta.data());
            api.glUniform1f(api.glGetUniformLocation(blurProgram,"dist_factor"),p.blur[pass].distFactor); api.glUniform1f(api.glGetUniformLocation(blurProgram,"kern_scale"),p.blur[pass].kernScale);
            for(unsigned k=0;k<4;++k) { const std::string name="kern["+std::to_string(k)+"]"; api.glUniform3fv(api.glGetUniformLocation(blurProgram,name.c_str()),1,p.blur[pass].kernel[k].data()); }
            api.glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D,textures[1]);
            const GLint depthFilter=p.blur[pass].depthLinear?GL_LINEAR:GL_NEAREST;
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,depthFilter); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,depthFilter);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,glWrap(p.blur[pass].depthWrapU)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,glWrap(p.blur[pass].depthWrapV));
            api.glActiveTexture(GL_TEXTURE3); api.glBindSampler(3,0); glBindTexture(GL_TEXTURE_2D,textures[3+pass]); api.glUniform1i(api.glGetUniformLocation(blurProgram,"lightMap"),3);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,glWrap(p.blur[pass].lightWrapU)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,glWrap(p.blur[pass].lightWrapV));
            target(4+pass,pass==0||p.lightMapHdr); glDrawArrays(GL_TRIANGLES,0,3); result[1+pass]=read(); storedRgba[1+pass]=readRgba();
            floatTarget(); glDrawArrays(GL_TRIANGLES,0,3); beforeStoreRgba[1+pass]=readRgba();
            AmbientOcclusionBlurParameters b; require(captureAmbientOcclusionBlur(api,blurProgram,frameNumber,{side,side},pass,b,diagnostic),diagnostic.c_str());
            glGetIntegerv(GL_ACTIVE_TEXTURE,&after); require(after==GL_TEXTURE7&&b.delta==p.blur[pass].delta&&b.kernel==p.blur[pass].kernel&&b.inverseProjection==p.inverseProjection&&b.lightWrapU==p.blur[pass].lightWrapU&&b.lightWrapV==p.blur[pass].lightWrapV&&b.depthWrapU==p.blur[pass].depthWrapU&&b.depthWrapV==p.blur[pass].depthWrapV&&b.depthLinear==p.blur[pass].depthLinear,"actual linked blur per-element reflection/wrap/filter and raw active-unit restoration");
        }
        require(glGetError()==GL_NO_ERROR,"unchanged stock AO and both complete blur mains are GL clean"); return result;
    }
    void failure(unsigned kind,unsigned phase,unsigned pixel,float native,double scalar) const {
        std::cerr.precision(17);
        std::cerr<<"[AO diagnostic] kind="<<kind<<" phase="<<phase<<" x="<<pixel%side<<" y="<<pixel/side<<" native="<<native<<" double="<<scalar
            <<" drawGL_DITHER="<<capturedDither<<" GL_FRAMEBUFFER_SRGB="<<(glIsEnabled(GL_FRAMEBUFFER_SRGB)!=0)<<" storedRGBA=";
        for(unsigned c=0;c<4;++c) std::cerr<<storedRgba[phase][pixel*4+c]<<",";
        std::cerr<<" unchangedShaderFloatRGBA="; for(unsigned c=0;c<4;++c) std::cerr<<beforeStoreRgba[phase][pixel*4+c]<<",";
        std::cerr<<" preStoreByteUnits="<<beforeStoreRgba[phase][pixel*4+1]*255<<std::endl;
    }
    void ditherControl(const Image& image,const AmbientOcclusionParameters& p,const SkyTextureSnapshot& n) {
        require(!p.lightMapHdr&&p.enabled,"explicit UNORM dither-only control packet");
        const GLboolean previous=glIsEnabled(GL_DITHER); glEnable(GL_DITHER);
        const auto on=draw(image,p,n); const auto onFloat=beforeStoreRgba;
        for(unsigned pixel=0;pixel<pixels;++pixel) {
            closeArithmetic(onFloat[0][pixel*4+1],ao(image,p,n,pixel),"dither-on raw stock arithmetic independent of target quantizer",pixel,0);
            for(unsigned phase=0;phase<2;++phase) closeArithmetic(onFloat[phase+1][pixel*4+1],blur(image,p.blur[phase],on[phase],pixel),"dither-on blur stock arithmetic independent of target quantizer",pixel,phase+1);
        }
        // draw() leaves the exact final-blur program/uniforms and source bank
        // bindings live. Only destination and DITHER switch below; none of the
        // actual normal/depth/horizontal textures are recreated or reuploaded.
        GLint program=0; glGetIntegerv(GL_CURRENT_PROGRAM,&program); require(static_cast<GLuint>(program)==blurProgram,"dither control retains unchanged final blur program");
        std::array<GLint,3> inputs{};
        const std::array<unsigned,3> units{{0,1,3}};
        for(unsigned k=0;k<3;++k) { api.glActiveTexture(GL_TEXTURE0+units[k]); glGetIntegerv(GL_TEXTURE_BINDING_2D,&inputs[k]); }
        require(static_cast<GLuint>(inputs[0])==textures[0]&&static_cast<GLuint>(inputs[1])==textures[1]&&static_cast<GLuint>(inputs[2])==textures[4],"same actual point inputs for both final dither states");
        glDisable(GL_DITHER); target(6,false);
        GLint offInternalFormat=0; glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_INTERNAL_FORMAT,&offInternalFormat);
        const GLboolean offDither=glIsEnabled(GL_DITHER);
        glDrawArrays(GL_TRIANGLES,0,3); const auto off=readRgba();
        floatTarget(); glDrawArrays(GL_TRIANGLES,0,3); const auto offFloat=readRgba();
        require(offFloat==onFloat[2],"changing DITHER leaves unchanged shader RGBA32F arithmetic bit-identical on same source objects");
        unsigned changed=0,maxSteps=0,nearestDisagreements=0,rejectedByteMutants=0;
        for(unsigned pixel=0;pixel<pixels;++pixel) for(unsigned c=0;c<4;++c) {
            const unsigned lane=pixel*4+c;
            const int nearest=static_cast<int>(std::floor(infra::clamp(onFloat[2][lane])*255+.5));
            const int onByte=static_cast<int>(std::lround(storedRgba[2][lane]*255)),offByte=static_cast<int>(std::lround(off[lane]*255));
            if(offByte!=nearest&&nearestDisagreements==0) {
                const double byteUnits=infra::clamp(onFloat[2][lane])*255;
                const double halfDistance=std::abs(byteUnits-std::floor(byteUnits)-.5);
                std::cerr.precision(17);
                std::cerr<<"[UNORM conversion observation] x="<<pixel%side<<" y="<<pixel/side<<" channel="<<c
                    <<" preStore="<<onFloat[2][lane]<<" byteUnits="<<byteUnits<<" distanceFromHalfByte="<<halfDistance
                    <<" nearestByte="<<nearest<<" offFloat="<<off[lane]<<" offByte="<<offByte
                    <<" onFloat="<<storedRgba[2][lane]<<" onByte="<<onByte
                    <<" offGL_DITHER="<<int(offDither)<<" offTargetGLInternalFormat="<<offInternalFormat<<std::endl;
            }
            nearestDisagreements+=offByte!=nearest?1u:0u;
            closeGlUnorm(off[lane],onFloat[2][lane],pixel,2);
            closeGlUnorm(storedRgba[2][lane],onFloat[2][lane],pixel,2);
            const auto candidates=glUnormCandidates(onFloat[2][lane]);
            if(candidates[0]>=2) { require(!glUnormAccepted(double(candidates[0]-2)/255,onFloat[2][lane]),"minus-two-byte mutant is rejected by exact GL store candidates"); ++rejectedByteMutants; }
            if(candidates[1]<=253) { require(!glUnormAccepted(double(candidates[1]+2)/255,onFloat[2][lane]),"plus-two-byte mutant is rejected by exact GL store candidates"); ++rejectedByteMutants; }
            const unsigned steps=static_cast<unsigned>(std::abs(onByte-offByte)); maxSteps=std::max(maxSteps,steps); changed+=steps?1u:0u;
            require(steps<=1,"measured on/off quantizer difference is at most one byte, separate from the strict arithmetic envelope");
        }
        for(unsigned k=0;k<3;++k) { GLint bound=0; api.glActiveTexture(GL_TEXTURE0+units[k]); glGetIntegerv(GL_TEXTURE_BINDING_2D,&bound); require(bound==inputs[k],"dither-only observer changes no input object"); }
        if(previous) glEnable(GL_DITHER); else glDisable(GL_DITHER);
        require(glIsEnabled(GL_DITHER)==previous&&!offDither&&rejectedByteMutants>0,"fixed-conversion control restores previous GL state and rejects incorrect store candidates");
        const double scalar=blur(image,p.blur[1],on[1],3*side+6);
        require(!arithmeticAccepted(scalar+2*arithmeticEnvelope(scalar),scalar),"wrong shader arithmetic cannot hide behind legal GL fixed-point conversion");
        const unsigned decisive=(3*side+6)*4+1;
        std::cout<<"[PASS] Separate actual-driver UNORM conversion/dither control: unchanged float="<<onFloat[2][decisive]<<" nearestByte="<<std::floor(onFloat[2][decisive]*255+.5)
            <<" onByte="<<std::lround(storedRgba[2][decisive]*255)<<" offByte="<<std::lround(off[decisive]*255)<<" nearestDisagreements="<<nearestDisagreements
            <<" changedChannels="<<changed<<" maxByteSteps="<<maxSteps<<" rejectedTwoByteMutants="<<rejectedByteMutants<<"; native fixed-conversion/dither parity is unclaimed"<<std::endl;
    }
    void invalidNormal() {
        api.glUseProgram(invalidProgram); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        const GLint position=api.glGetAttribLocation(invalidProgram,"position"); api.glEnableVertexAttribArray(static_cast<GLuint>(position)); api.glVertexAttribPointer(static_cast<GLuint>(position),3,GL_FLOAT,GL_FALSE,3*sizeof(float),nullptr);
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); target(3,true); glDrawArrays(GL_TRIANGLES,0,3);
        for(float value:read()) require(value==1,"unchanged calcGTAO explicit invalid-normal fast exit");
        std::cout<<"[PASS] Actual linked calcGTAO zero-normal branch (function control; not a fabricated valid encoded native surface)"<<std::endl;
    }
    void pointProbe() {
        api.glUseProgram(probeProgram); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        const GLint attr=api.glGetAttribLocation(probeProgram,"position"); api.glEnableVertexAttribArray(static_cast<GLuint>(attr)); api.glVertexAttribPointer(static_cast<GLuint>(attr),3,GL_FLOAT,GL_FALSE,3*sizeof(float),nullptr);
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glViewport(0,0,side,side); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST); glDisable(GL_DEPTH_TEST);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); api.glActiveTexture(GL_TEXTURE0); api.glBindSampler(0,0); glBindTexture(GL_TEXTURE_2D,textures[0]);
        std::vector<float> rows(pixels*4,0); for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const unsigned p=(y*side+x)*4; rows[p]=x/32.f; rows[p+1]=y/32.f; rows[p+3]=1; }
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,rows.data()); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT); api.glUniform1i(api.glGetUniformLocation(probeProgram,"tags"),0); target(3,true);
        for(const auto& test:std::array<std::pair<float,GLint>,5>{{{0.f,GL_REPEAT},{1.f,GL_REPEAT},{.5f,GL_REPEAT},{1.5f,GL_MIRRORED_REPEAT},{-.5f,GL_MIRRORED_REPEAT}}}) {
            api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,textures[0]); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,test.second);
            const std::array<float,2> query{{.375f,test.first}}; api.glUniform2fv(api.glGetUniformLocation(probeProgram,"query"),1,query.data()); glDrawArrays(GL_TRIANGLES,0,3);
            const auto result=read(); for(float value:result) require(value==result[0],"constant actual GL Point probe image");
            const float integerWrap=address(test.first,test.second==GL_REPEAT?SkyTextureWrap::Repeat:SkyTextureWrap::Mirror)/32.f;
            const float normalizedMirror=(test.first==1.5f||test.first==-.5f)?8/32.f:integerWrap;
            std::cout<<"[GL Point probe] v="<<test.first<<" wrap="<<(test.second==GL_REPEAT?"Repeat":"Mirror")<<" observedGLrow="<<result[0]*32<<" floorThenIntegerWrap="<<integerWrap*32<<" normalizedThenFloor="<<normalizedMirror*32<<std::endl;
            require(result[0]==integerWrap,"actual GL nearest mirror tie/seam follows integer texel wrapping");
        }
        require(glGetError()==GL_NO_ERROR,"actual GL Point wrap probes clean");
    }
    void linearProbe() {
        api.glUseProgram(probeProgram); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        const GLint attr=api.glGetAttribLocation(probeProgram,"position"); api.glEnableVertexAttribArray(static_cast<GLuint>(attr));
        api.glVertexAttribPointer(static_cast<GLuint>(attr),3,GL_FLOAT,GL_FALSE,3*sizeof(float),nullptr);
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glViewport(0,0,side,side); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST); glDisable(GL_DEPTH_TEST);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); api.glActiveTexture(GL_TEXTURE0); api.glBindSampler(0,0); glBindTexture(GL_TEXTURE_2D,textures[0]);
        std::vector<float> tags(pixels*4); std::array<Image,4> planes;
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
            const std::array<float,4> lanes{{x/32.f,y/32.f,(x+3*y)/128.f,1}};
            for(unsigned c=0;c<4;++c) { tags[(y*side+x)*4+c]=lanes[c]; planes[c].depth[(side-1-y)*side+x]=lanes[c]; }
        }
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,tags.data());
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        api.glUniform1i(api.glGetUniformLocation(probeProgram,"tags"),0); floatTarget(); unsigned changed=0;
        for(auto wrap:{SkyTextureWrap::Clamp,SkyTextureWrap::Repeat,SkyTextureWrap::Mirror}) for(const auto& query:depthQueries) {
            api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,textures[0]);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,glWrap(wrap)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,glWrap(wrap));
            const std::array<float,2> uv{{static_cast<float>(query[0]),static_cast<float>(query[1])}};
            api.glUniform2fv(api.glGetUniformLocation(probeProgram,"query"),1,uv.data()); glDrawArrays(GL_TRIANGLES,0,3); const auto result=readRgba();
            for(unsigned c=0;c<4;++c) {
                const double expected=linearDepth(planes[c],query,wrap,wrap); const double nearest=planes[c].depth[point(query,wrap,wrap)];
                for(unsigned pixel=0;pixel<pixels;++pixel) require(result[pixel*4+c]==expected,"actual GL Linear four-texel seam/tie image equals exact binary tagged-pixel interpolation");
                changed+=expected!=nearest?1u:0u;
            }
        }
        require(changed>0&&glGetError()==GL_NO_ERROR,"asymmetric Clamp/Repeat/Mirror linear probes are clean and distinguish Point");
        std::cout<<"[PASS] Actual GL Linear tagged-pixel probes: 48 full images, exact four-texel integer-wrap/Y-flip reference, Repeat0/1 and Mirror+/-period seams, Point differences="<<changed<<std::endl;
    }
    std::array<std::vector<float>,3> depthProbe(const AmbientOcclusionParameters& p) {
        // Reuse the SAME scene-depth object uploaded by the preceding stock
        // draw. No GL observer value is fed to a native resource or reference.
        api.glUseProgram(probeProgram); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        const GLint attr=api.glGetAttribLocation(probeProgram,"position"); api.glEnableVertexAttribArray(static_cast<GLuint>(attr));
        api.glVertexAttribPointer(static_cast<GLuint>(attr),3,GL_FLOAT,GL_FALSE,3*sizeof(float),nullptr);
        api.glUniform1i(api.glGetUniformLocation(probeProgram,"tags"),1); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); floatTarget();
        std::array<std::vector<float>,3> results;
        for(unsigned phase=0;phase<3;++phase) {
            const bool linear=phase?p.blur[phase-1].depthLinear:p.depthLinear;
            const auto wrapU=phase?p.blur[phase-1].depthWrapU:p.depthWrapU,wrapV=phase?p.blur[phase-1].depthWrapV:p.depthWrapV;
            api.glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D,textures[1]);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,linear?GL_LINEAR:GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,linear?GL_LINEAR:GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,glWrap(wrapU)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,glWrap(wrapV));
            for(const auto& q:depthQueries) {
                const std::array<float,2> uv{{static_cast<float>(q[0]),static_cast<float>(q[1])}};
                api.glUniform2fv(api.glGetUniformLocation(probeProgram,"query"),1,uv.data()); glDrawArrays(GL_TRIANGLES,0,3); const auto observed=readRgba();
                for(unsigned pixel=0;pixel<pixels;++pixel) require(observed[pixel*4]==observed[0],"constant actual GL depth-sampler query image");
                results[phase].push_back(observed[0]);
            }
        }
        require(glGetError()==GL_NO_ERROR,"actual scene-depth phase-filter probes GL clean"); return results;
    }
    ~Stock() { glDeleteTextures(static_cast<GLsizei>(textures.size()),textures.data()); api.glDeleteProgram(aoProgram); api.glDeleteProgram(blurProgram); api.glDeleteProgram(invalidProgram); api.glDeleteProgram(probeProgram);
        api.glDeleteBuffers(1,&vbo); api.glDeleteVertexArrays(1,&vao); api.glDeleteFramebuffers(1,&fbo); }
};
struct Generation {
    std::unique_ptr<OpaqueGeometryFrame> geometry;
    Image expected;
    std::vector<Com<ID3D12Resource>> sourceChecks;
    std::vector<infra::Inputs> before;
};
static Generation generation(ID3D12Device* device,ID3D12CommandQueue* queue,bool clearOnly=false) {
    CloudCommandContext produce; require(SUCCEEDED(produce.create(device,queue))&&SUCCEEDED(produce.begin()),"typed native nine-bank producer list");
    std::vector<std::unique_ptr<NativeBank>> banks; std::vector<Image> authored;
    const unsigned count=clearOnly?1:9;
    for(unsigned n=0;n<count;++n) { authored.push_back(bankImage(n,clearOnly)); banks.emplace_back(std::make_unique<NativeBank>()); banks.back()->create(device,produce.list(),authored.back()); }
    require(SUCCEEDED(produce.submit())&&SUCCEEDED(produce.wait(30000)),"complete native source-bank producer fence");
    Generation result; result.expected=mergeOracle(authored); result.geometry=std::make_unique<OpaqueGeometryFrame>();
    std::vector<const TerrainDeferredSceneFrame*> layers;
    for(const auto& bank:banks) {
        result.before.push_back(infra::readInputs(device,queue,bank->scene)); layers.push_back(&bank->scene);
        for(unsigned k=0;k<4;++k) result.sourceChecks.emplace_back(bank->scene.resource(k));
    }
    CloudCommandContext combine; require(SUCCEEDED(combine.create(device,queue))&&SUCCEEDED(combine.begin()),"native merge list");
    if(!clearOnly) {
        std::string diagnostic; const auto first=infra::info->GetNumStoredMessages();
        require(result.geometry->record(device,combine.list(),nullptr,0,&diagnostic)==E_INVALIDARG&&!result.geometry->valid(),"empty descriptor bank cannot invent frame/extent");
        std::array<const TerrainDeferredSceneFrame*,10> excess{}; excess.fill(layers[0]);
        require(result.geometry->record(device,combine.list(),excess.data(),excess.size(),&diagnostic)==E_INVALIDARG&&!result.geometry->valid(),"more than nine bank admissions fail atomically");
        auto invalid=layers; invalid[3]=nullptr;
        require(result.geometry->record(device,combine.list(),invalid.data(),invalid.size(),&diagnostic)==E_INVALIDARG&&infra::info->GetNumStoredMessages()==first,"null bank rejects before native commands/resources; same merge object retries");
    }
    std::string diagnostic; require(SUCCEEDED(result.geometry->record(device,combine.list(),layers.data(),layers.size(),&diagnostic)),diagnostic.c_str());
    // Destroy wrappers here; sourceChecks deliberately retains original byte
    // observers. The separate pendingOwnership() case tests sole ownership.
    banks.clear(); layers.clear();
    require(SUCCEEDED(combine.submit())&&SUCCEEDED(combine.wait(30000)),"native merge retains caller-destroyed banks through consumer fence");
    const auto actual=readMerged(device,queue,*result.geometry);
    require(actual.depth==result.expected.depth&&actual.normal==result.expected.normal,"full-image independent nearest-depth/later-tie typed normal merge");
    if(!clearOnly) { const auto wrongTie=mergeOracle(authored,true),wrongDepth=mergeOracle(authored,false,true);
        require(wrongTie.normal!=actual.normal&&wrongDepth.depth!=actual.depth,"late-depth-tie and hidden-later-bank negative controls are nonvacuous"); }
    for(unsigned bank=0;bank<count;++bank) {
        CloudCommandContext observer; require(SUCCEEDED(observer.create(device,queue))&&SUCCEEDED(observer.begin()),"source preservation observer list"); std::array<CloudReadback,4> reads;
        for(unsigned k=0;k<4;++k) {
            auto* source=result.sourceChecks[bank*4+k].Get(); infra::transition(observer.list(),source,readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
            require(SUCCEEDED(reads[k].create(device,source,side,side))&&SUCCEEDED(reads[k].record(observer.list(),source)),"original source byte observer after wrapper destruction");
            infra::transition(observer.list(),source,D3D12_RESOURCE_STATE_COPY_SOURCE,readState);
        }
        require(SUCCEEDED(observer.submit())&&SUCCEEDED(observer.wait(30000)),"source preservation fence");
        for(unsigned k=0;k<4;++k) { std::vector<float> observed;
            require(SUCCEEDED(k==3?reads[k].copyR32f(observed):reads[k].copyRgba32f(observed)),"decode original source byte observer");
            require(observed==(k==3?result.before[bank].depth:result.before[bank].planes[k]),"all source color/glow alpha/normal/depth bytes unchanged by merge"); }
    }
    result.sourceChecks.clear(); result.before.clear();
    std::cout<<"[PASS] "<<count<<" native typed banks: nearest depth, later LEQUAL tie, hidden-bank/sky controls, source states/bytes and owned wrapper destruction"<<std::endl; return result;
}
static void admission(ID3D12Device* device,ID3D12CommandQueue* queue,const OpaqueGeometryFrame& merged) {
    CloudCommandContext c; require(SUCCEEDED(c.create(device,queue))&&SUCCEEDED(c.begin()),"AO admission list");
    AmbientOcclusionFrame retry; std::string diagnostic; auto p=parameters(0); auto n=noise();
    const auto reject=[&](const AmbientOcclusionParameters& bad,const SkyTextureSnapshot* asset) {
        const auto first=infra::info->GetNumStoredMessages();
        require(retry.record(device,c.list(),merged,bad,asset,&diagnostic)==E_INVALIDARG&&!retry.valid()&&retry.resource()==nullptr&&infra::info->GetNumStoredMessages()==first,"invalid AO packet/asset rejects before commands/resources and preserves same-object retry"); };
    auto bad=p; ++bad.frame; reject(bad,&n); bad=p; --bad.extent.width; reject(bad,&n); bad=p; bad.inverseProjection.fill(0); reject(bad,&n);
    bad=p; bad.blur[0].delta={{0,1}}; reject(bad,&n); bad=p; bad.blur[1].frame++; reject(bad,&n); bad=p; bad.blur[0].kernel[0][1]=0; reject(bad,&n);
    bad=p; bad.ssaoFactor=std::numeric_limits<float>::quiet_NaN(); reject(bad,&n); reject(p,nullptr); auto malformed=n; malformed.u=SkyTextureWrap::Clamp; reject(p,&malformed);
    require(SUCCEEDED(retry.record(device,c.list(),merged,p,&n,&diagnostic)),diagnostic.c_str()); n={};
    require(SUCCEEDED(c.submit())&&SUCCEEDED(c.wait(30000)),"same-object AO retry retains noise asset through fence");
    require(retry.record(device,nullptr,merged,p)==E_UNEXPECTED,"record-once AO policy");
    std::cout<<"[PASS] AO admission: frame/extent/inverse/blur direction/generation/kernel/NaN/noise before commands, valid same-object retry, owned noise and record-once"<<std::endl;
}
struct Result { std::unique_ptr<AmbientOcclusionFrame> owner; std::array<std::vector<float>,3> planes,depthProbes; std::vector<float> rawFloat; M4 inverseProjection{}; };
static Result run(ID3D12Device* device,ID3D12CommandQueue* queue,const OpaqueGeometryFrame& merged,const AmbientOcclusionParameters& p,
    std::unique_ptr<OpaqueGeometryFrame>* destroyProducer=nullptr,bool depthProbes=false) {
    CloudCommandContext c; require(SUCCEEDED(c.create(device,queue))&&SUCCEEDED(c.begin()),"real native AO plus both blur list");
    Result r; r.inverseProjection=p.inverseProjection; r.owner=std::make_unique<AmbientOcclusionFrame>(); auto n=noise(); std::string diagnostic;
    require(SUCCEEDED(r.owner->record(device,c.list(),merged,p,p.enabled&&!p.useGtao?&n:nullptr,&diagnostic)),diagnostic.c_str());
    std::array<ScalarRead,3> reads; reads[0].record(device,c.list(),r.owner->raw()); reads[1].record(device,c.list(),r.owner->firstBlur()); reads[2].record(device,c.list(),r.owner->resource());
    NativeRawObserver rawObserver; if(p.enabled) rawObserver.record(device,c.list(),*r.owner);
    std::array<NativeRawObserver,3> probes;
    if(depthProbes) for(unsigned phase=0;phase<3;++phase) probes[phase].record(device,c.list(),*r.owner,phase,true);
    n={}; if(destroyProducer) destroyProducer->reset();
    require(SUCCEEDED(c.submit())&&SUCCEEDED(c.wait(30000)),"native AO owned parameters/noise/merge and same-list outputs consumer fence");
    for(unsigned phase=0;phase<3;++phase) r.planes[phase]=reads[phase].values();
    if(depthProbes) for(unsigned phase=0;phase<3;++phase) r.depthProbes[phase]=probes[phase].readback.values();
    if(p.enabled) r.rawFloat=rawObserver.readback.values(); return r;
}
static void pendingOwnership(ID3D12Device* device,ID3D12CommandQueue* queue,const std::array<std::vector<float>,3>& expected) {
    CloudCommandContext produce; require(SUCCEEDED(produce.create(device,queue))&&SUCCEEDED(produce.begin()),"sole-owner native bank source list");
    std::vector<std::unique_ptr<NativeBank>> banks;
    for(unsigned n=0;n<9;++n) { banks.emplace_back(std::make_unique<NativeBank>()); banks.back()->create(device,produce.list(),bankImage(n)); }
    require(SUCCEEDED(produce.submit())&&SUCCEEDED(produce.wait(30000)),"sole-owner bank source fence");
    CloudCommandContext pending; require(SUCCEEDED(pending.create(device,queue))&&SUCCEEDED(pending.begin()),"same-list merge then AO pending producer generation");
    auto merged=std::make_unique<OpaqueGeometryFrame>(); std::array<const TerrainDeferredSceneFrame*,9> layers{};
    for(unsigned n=0;n<9;++n) layers[n]=&banks[n]->scene;
    std::string diagnostic; require(SUCCEEDED(merged->record(device,pending.list(),layers.data(),layers.size(),&diagnostic)),diagnostic.c_str());
    auto ownedNoise=noise(); AmbientOcclusionFrame onlyOwner;
    require(SUCCEEDED(onlyOwner.record(device,pending.list(),*merged,parameters(0),&ownedNoise,&diagnostic)),diagnostic.c_str());
    std::array<ScalarRead,3> reads; reads[0].record(device,pending.list(),onlyOwner.raw()); reads[1].record(device,pending.list(),onlyOwner.firstBlur()); reads[2].record(device,pending.list(),onlyOwner.resource());
    // No source observer ComPtrs are created in this case. Every caller bank,
    // merge wrapper, and noise pixel asset dies BEFORE this shared submission.
    layers={}; banks.clear(); merged.reset(); ownedNoise={};
    require(SUCCEEDED(pending.submit())&&SUCCEEDED(pending.wait(30000)),"AO alone owns pending merge descriptors/PSO/banks/noise until shared consumer fence");
    for(unsigned phase=0;phase<3;++phase) require(reads[phase].values()==expected[phase],"same-list caller-destroyed native merge and AO full-image outputs remain bit-identical");
    std::cout<<"[PASS] Same-list 9-bank merge->AO->two blurs: all source/merge/noise wrappers destroyed before submission; only AO generation owns pending descriptors/PSO/resources; complete fenced images exact"<<std::endl;
}
static void linearCases(ID3D12Device* device,ID3D12CommandQueue* queue,Stock& stock,const OpaqueGeometryFrame& geometry,const Image& image,const SkyTextureSnapshot& n) {
    std::array<unsigned,3> filterChanges{}; unsigned probeDifferences=0,intervalMutants=0;
    double maximumSamplerWidth=0; unsigned singletonSamplerPixels=0;
    for(unsigned kind=9;kind<13;++kind) {
        const auto p=parameters(kind); auto actual=run(device,queue,geometry,p,nullptr,true);
        const GLboolean previous=glIsEnabled(GL_DITHER); if(!p.lightMapHdr) glDisable(GL_DITHER);
        const auto linked=stock.draw(image,p,n);
        if(previous) glEnable(GL_DITHER); else glDisable(GL_DITHER);
        require(glIsEnabled(GL_DITHER)==previous,"mixed-filter numerical fixture restores captured dither state");
        for(unsigned pixel=0;pixel<pixels;++pixel) {
            const double idealRaw=ao(image,p,n,pixel);
            closeArithmetic(actual.rawFloat[pixel],idealRaw,"native four-Load raw Linear/Point arithmetic remains strict",pixel,0);
            if(p.lightMapHdr) close(actual.planes[0][pixel],idealRaw,true,"native mixed-filter raw half target remains strict",pixel);
            else closeNativeRawUnorm(actual.planes[0][pixel],actual.rawFloat[pixel],pixel);
            std::array<double,3> nativeReference{{idealRaw,0,0}},glReference{{idealRaw,0,0}};
            std::array<Range,3> glSampler{{rawGlRange(image,p,n,pixel),{}, {}}};
            for(unsigned pass=0;pass<2;++pass) {
                nativeReference[pass+1]=blur(image,p.blur[pass],actual.planes[pass],pixel);
                glReference[pass+1]=blur(image,p.blur[pass],linked[pass],pixel);
                glSampler[pass+1]=blurGlRange(image,p.blur[pass],linked[pass],pixel);
                close(actual.planes[pass+1][pixel],nativeReference[pass+1],pass==0||p.lightMapHdr,"native independently selected blur depth filter stays strict",pixel);
                auto ignored=p.blur[pass]; ignored.depthLinear=!ignored.depthLinear;
                if(std::abs(blur(image,ignored,actual.planes[pass],pixel)-nativeReference[pass+1])>
                    4*storageBound(nativeReference[pass+1],pass==0||p.lightMapHdr)) ++filterChanges[pass+1];
            }
            auto ignored=p; ignored.depthLinear=!ignored.depthLinear;
            if(std::abs(ao(image,ignored,n,pixel)-idealRaw)>4*arithmeticEnvelope(idealRaw)) ++filterChanges[0];
            for(unsigned phase=0;phase<3;++phase) {
                const bool halfStore=phase==1||p.lightMapHdr; const double observedFloat=stock.beforeStoreRgba[phase][pixel*4+1];
                // Inputs to each GL blur are its ACTUAL preceding stored image.
                // Only depth's locally bounded hardware coefficients differ
                // from the independent ideal double sampler/equations.
                closeHardwareArithmetic(observedFloat,glSampler[phase],"unchanged stock Linear sampler propagated arithmetic",pixel,phase);
                if(halfStore) close(linked[phase][pixel],observedFloat,true,"GL mixed-filter half store from verified float arithmetic",pixel);
                else closeGlUnorm(linked[phase][pixel],observedFloat,pixel,phase);
                const double samplerEnvelope=std::max(std::abs(glSampler[phase].lo-glReference[phase]),std::abs(glSampler[phase].hi-glReference[phase]));
                maximumSamplerWidth=std::max(maximumSamplerWidth,glSampler[phase].hi-glSampler[phase].lo);
                singletonSamplerPixels+=glSampler[phase].hi==glSampler[phase].lo?1u:0u;
                const double nativeStore=phase?storageBound(nativeReference[phase],halfStore):
                    (p.lightMapHdr?storageBound(nativeReference[phase],true):nativeRawUnormStorageEnvelope(actual.rawFloat[pixel],nativeReference[phase]));
                const double glStore=halfStore?storageBound(observedFloat,true):glUnormStorageEnvelope(observedFloat,observedFloat);
                const double bound=std::abs(nativeReference[phase]-glReference[phase])+samplerEnvelope+
                    arithmeticEnvelope(glReference[phase])+nativeStore+glStore;
                if(std::abs(actual.planes[phase][pixel]-linked[phase][pixel])>bound) {
                    stock.failure(kind,phase,pixel,actual.planes[phase][pixel],glReference[phase]);
                    std::cerr<<" knownInputReferenceDelta="<<std::abs(nativeReference[phase]-glReference[phase])<<" localSamplerEnvelope="<<samplerEnvelope
                        <<" nativeStore="<<nativeStore<<" GLstore="<<glStore<<" derivedCrossBound="<<bound<<std::endl;
                    require(false,"mixed-filter actual GL/native parity has separate incoming-image, sampler and target-store bounds");
                }
                // Every locally computed acceptance interval rejects a float
                // outside its upper endpoint plus twice the fixed operation
                // envelope. Sampler error cannot excuse arbitrary arithmetic.
                const double e=arithmeticEnvelope(glSampler[phase].hi),mutant=glSampler[phase].hi+2*e;
                require(!hardwareArithmeticAccepted(mutant,glSampler[phase]),"wrong arithmetic outside local sampler interval is rejected"); ++intervalMutants;
            }
        }
        // Diagnostic same-input shaders call the ACTUAL production getDepth
        // with retained phase tables/CBs, and actual GL texture() on that same
        // authored depth object. Exact binary query coefficients avoid any
        // hardware fractional ambiguity in these boundary/tie controls.
        const auto glDepth=stock.depthProbe(p);
        for(unsigned phase=0;phase<3;++phase) {
            const bool linear=phase?p.blur[phase-1].depthLinear:p.depthLinear;
            const auto wrapU=phase?p.blur[phase-1].depthWrapU:p.depthWrapU,wrapV=phase?p.blur[phase-1].depthWrapV:p.depthWrapV;
            for(unsigned query=0;query<depthQueries.size();++query) {
                const auto uv=depthQueries[query]; const double expected=linear?linearDepth(image,uv,wrapU,wrapV):image.depth[point(uv,wrapU,wrapV)];
                const double other=linear?image.depth[point(uv,wrapU,wrapV)]:linearDepth(image,uv,wrapU,wrapV);
                const double precision=32*double(std::numeric_limits<float>::epsilon());
                for(unsigned y=0;y<side;++y) require(std::abs(actual.depthProbes[phase][y*side+query]-expected)<=precision,"actual native retained phase getDepth matches four-texel integer-wrap boundary oracle");
                require(std::abs(glDepth[phase][query]-expected)<=precision,"actual GL phase depth filter matches same independent boundary oracle");
                probeDifferences+=std::abs(expected-other)>precision?1u:0u;
            }
        }
        const auto after=readMerged(device,queue,geometry); require(after.depth==image.depth&&after.normal==image.normal,"mixed depth filters preserve original merged normal/D32 bytes and states");
        std::cout<<"[PASS] Mixed depth-filter image kind="<<kind<<" mode="<<(p.useGtao?"GTAO":"SSAO")<<" HDR="<<p.lightMapHdr
            <<" raw/blur0/blur1 Linear="<<p.depthLinear<<"/"<<p.blur[0].depthLinear<<"/"<<p.blur[1].depthLinear
            <<": all768 native ideal-double + unchanged stock hardware-interval pixels, strict target stores, 48 same-input phase depth probes"<<std::endl;
    }
    require(filterChanges[0]&&filterChanges[1]&&filterChanges[2]&&probeDifferences&&intervalMutants&&singletonSamplerPixels,
        "ignoring raw or either captured blur depth filter, boundary Point fallback and unconstrained arithmetic are all nonvacuous");
    std::cout<<"[PASS] Independent mixed-filter negative controls raw="<<filterChanges[0]<<" blur0="<<filterChanges[1]<<" blur1="<<filterChanges[2]
        <<" depthProbePointDifferences="<<probeDifferences<<" rejectedIntervalArithmeticMutants="<<intervalMutants<<" exactSamplerIntervals="<<singletonSamplerPixels
        <<" maximumLocallyPropagatedGLIntervalWidth="<<maximumSamplerWidth<<"; native float and all old Point/store bounds unchanged"<<std::endl;
}
static Result cases(ID3D12Device* device,ID3D12CommandQueue* queue,Stock& stock) {
    auto merged=generation(device,queue); admission(device,queue,*merged.geometry); const auto n=noise();
    stock.ditherControl(merged.expected,parameters(1),n);
    unsigned missing=0,redKernel=0,jitter=0,jitterCaseChanges=0,thickness=0,fade=0,orientation=0,rawConversionMutants=0; Result retained;
    for(unsigned kind=0;kind<9;++kind) {
        auto p=parameters(kind); const bool clearOnly=kind==5; Generation sky;
        if(clearOnly) sky=generation(device,queue,true);
        const auto& geometry=clearOnly?*sky.geometry:*merged.geometry; const auto& image=clearOnly?sky.expected:merged.expected;
        auto actual=run(device,queue,geometry,p); std::array<std::vector<float>,3> linked;
        if(p.enabled) {
            // Numerical UNORM disables only optional driver-specific dither;
            // GL's permitted adjacent fixed-conversion choice remains tested.
            // The same-input on/off case measures, but does not require, a
            // dither-induced difference. HDR retains its original GL state.
            const GLboolean previous=glIsEnabled(GL_DITHER); if(!p.lightMapHdr) glDisable(GL_DITHER);
            linked=stock.draw(image,p,n);
            if(previous) glEnable(GL_DITHER); else glDisable(GL_DITHER);
            require(glIsEnabled(GL_DITHER)==previous,"numerical UNORM fixture restores captured GL dither state");
        }
        for(unsigned pixel=0;pixel<pixels;++pixel) {
            const double raw=ao(image,p,n,pixel);
            if(p.enabled) closeArithmetic(actual.rawFloat[pixel],raw,"same production native raw aoPs R32 arithmetic vs independent double",pixel,0);
            if(p.lightMapHdr) close(actual.planes[0][pixel],raw,true,"native raw AO vs independent double stock AO",pixel);
            else {
                closeNativeRawUnorm(actual.planes[0][pixel],actual.rawFloat[pixel],pixel);
                const int byte=static_cast<int>(std::lround(actual.planes[0][pixel]*255));
                if(byte>0) {
                    require(!nativeRawUnormAccepted(double(byte)/255,(double(byte)-.61)/255),"0.61 integer-ULP raw converter mutant exceeds the SDK 0.6 contract"); ++rawConversionMutants;
                }
                if(byte>=2) { require(!nativeRawUnormAccepted(double(byte-2)/255,actual.rawFloat[pixel]),"minus-two-byte raw conversion mutant rejected"); ++rawConversionMutants; }
                if(byte<=253) { require(!nativeRawUnormAccepted(double(byte+2)/255,actual.rawFloat[pixel]),"plus-two-byte raw conversion mutant rejected"); ++rawConversionMutants; }
            }
            for(unsigned phase=0;phase<2;++phase) {
                const double reference=p.enabled?blur(image,p.blur[phase],actual.planes[phase],pixel):1;
                close(actual.planes[phase+1][pixel],reference,phase==0||p.lightMapHdr,"native blur normalized green/depth-plane/jitter vs independent double",pixel);
                if(p.enabled) {
                    const double glReference=blur(image,p.blur[phase],linked[phase],pixel);
                    closeArithmetic(stock.beforeStoreRgba[phase+1][pixel*4+1],glReference,"unchanged full stock blur RGBA32F arithmetic vs independent double",pixel,phase+1);
                    const bool halfStore=phase==0||p.lightMapHdr;
                    if(halfStore?std::abs(linked[phase+1][pixel]-glReference)>storageBound(glReference,true):
                        !glUnormAccepted(linked[phase+1][pixel],stock.beforeStoreRgba[phase+1][pixel*4+1])) {
                        stock.failure(kind,phase+1,pixel,actual.planes[phase+1][pixel],glReference);
                        describeBlur(image,p.blur[phase],linked[phase],pixel);
                    }
                    if(halfStore) close(linked[phase+1][pixel],glReference,true,"unchanged full stock blur main vs independent double",pixel);
                    else closeGlUnorm(linked[phase+1][pixel],stock.beforeStoreRgba[phase+1][pixel*4+1],pixel,phase+1);
                    if(std::abs(blur(image,p.blur[phase],actual.planes[phase],pixel,true)-reference)>storageBound(reference,phase==0||p.lightMapHdr)*4) ++redKernel;
                    if(std::abs(blur(image,p.blur[phase],actual.planes[phase],pixel,false,true)-reference)>storageBound(reference,phase==0||p.lightMapHdr)*4) {
                        ++jitter; if(kind==8) ++jitterCaseChanges;
                    }
                }
            }
            if(p.enabled) {
                closeArithmetic(stock.beforeStoreRgba[0][pixel*4+1],raw,"unchanged complete stock AO RGBA32F arithmetic vs independent double",pixel,0);
                if(p.lightMapHdr) close(linked[0][pixel],raw,true,"unchanged complete stock sunLightSSAOF/aoUtil vs independent double",pixel);
                else closeGlUnorm(linked[0][pixel],stock.beforeStoreRgba[0][pixel*4+1],pixel,0);
                for(unsigned phase=0;phase<3;++phase) {
                    const bool halfStore=phase==1||p.lightMapHdr;
                    // Each shader's arithmetic was checked independently
                    // above using its actual preceding stored image. A legal
                    // GL byte choice can therefore change later blur inputs.
                    // Account for that measured-input reference delta rather
                    // than assigning a blanket extra byte to every phase.
                    const double nativeReference=phase?blur(image,p.blur[phase-1],actual.planes[phase-1],pixel):raw;
                    const double glReference=phase?blur(image,p.blur[phase-1],linked[phase-1],pixel):raw;
                    const double glStorage=halfStore?storageBound(glReference,true):
                        glUnormStorageEnvelope(stock.beforeStoreRgba[phase][pixel*4+1],glReference);
                    const double nativeStorage=phase?storageBound(nativeReference,halfStore):
                        nativeRawUnormStorageEnvelope(actual.rawFloat[pixel],nativeReference);
                    const double tolerance=p.lightMapHdr?2*storageBound(linked[phase][pixel],true):
                        std::abs(nativeReference-glReference)+nativeStorage+glStorage;
                    if(std::abs(actual.planes[phase][pixel]-linked[phase][pixel])>tolerance) {
                        std::cerr<<"GL/native phase="<<phase<<" kind="<<kind<<" pixel="<<pixel<<" GL="<<linked[phase][pixel]<<" native="<<actual.planes[phase][pixel]
                            <<" nativeDouble="<<nativeReference<<" glDouble="<<glReference<<" inputReferenceDelta="<<std::abs(nativeReference-glReference)<<" bound="<<tolerance<<std::endl;
                        require(false,"actual unchanged linked GL versus native raw/horizontal/final AO target storage"); }
                }
                if(std::abs(1-raw)>storageBound(raw,p.lightMapHdr)*4) ++missing;
                if(p.useGtao&&image.depth[pixel]<1) {
                    const auto uv=centre(pixel); const auto N=norm(image,uv);
                    if(std::abs(gtao(image,p,uv,N,true)-raw)>storageBound(raw,p.lightMapHdr)*4) ++thickness;
                    if(std::abs(gtao(image,p,uv,N,false,true)-raw)>storageBound(raw,p.lightMapHdr)*4) ++fade;
                    if(std::abs(gtao(image,p,uv,N,false,false,true)-raw)>storageBound(raw,p.lightMapHdr)*4) ++orientation;
                }
            }
            if(!p.enabled||clearOnly) for(unsigned phase=0;phase<3;++phase) require(actual.planes[phase][pixel]==1,"disabled/clear-sky complete neutral AO image");
        }
        const auto after=readMerged(device,queue,geometry); require(after.depth==image.depth&&after.normal==image.normal,"AO and both blur preserve merged depth/normal bytes and states exactly");
        if(kind==0) retained=std::move(actual);
        std::cout<<"[PASS] AO image kind="<<kind<<" mode="<<(p.useGtao?"GTAO":"SSAO")<<" HDR="<<p.lightMapHdr<<" enabled="<<p.enabled<<": 256 raw + 256 horizontal + 256 final scalar/linked comparisons"
            <<(p.enabled?" + 256 same-native-shader R32 arithmetic observations":"")<<std::endl;
    }
    stock.invalidNormal();
    require(missing&&redKernel&&jitter&&jitterCaseChanges&&thickness&&fade&&orientation&&rawConversionMutants,"AO, normalized green kernel, dedicated jitter, GTAO thickness/distance fade/GL-origin and raw conversion negative controls are nonvacuous");
    std::cout<<"[PASS] Decisive wrong controls neutral="<<missing<<" redKernel="<<redKernel<<" noJitter="<<jitter<<" dedicatedJitterCase="<<jitterCaseChanges
        <<" noThickness="<<thickness<<" noFade="<<fade<<" wrongBayerY="<<orientation<<" rawConversionMutants="<<rawConversionMutants<<std::endl;
    linearCases(device,queue,stock,*merged.geometry,merged.expected,n);
    merged.geometry.reset(); require(readScalar(device,queue,retained.owner->resource())==retained.planes[2],"AO output survives merge-wrapper destruction and repeated consumption fence");
    pendingOwnership(device,queue,retained.planes); return retained;
}
static std::vector<float> light(ID3D12Device* device,ID3D12CommandQueue* queue,const TerrainDeferredSceneFrame& scene,
    infra::Family family,int classic,Result& aoResult,bool scalar,bool off,bool destroyOwner=false,bool decisiveControl=false) {
    CloudCommandContext c; require(SUCCEEDED(c.create(device,queue))&&SUCCEEDED(c.begin()),"common-family native AO lighting list");
    TerrainLightingDiagnosticFrame output; auto p=infra::parameters(classic); p.ssaoEffectValue=1; p.ssaoIrradianceScale=.8f;
    auto probes=infra::lighting(family,infra::packet(0)); probes.inverseProjection=aoResult.inverseProjection; TerrainAmbientOcclusionSnapshot cpu;
    if(decisiveControl) { p.ambient={{.8f,.8f,.8f}}; p.ssaoIrradianceScale=0; probes.irradianceScale=4; }
    cpu.extent={side,side}; cpu.texels=aoResult.planes[2]; std::string diagnostic;
    const bool pbr=family==infra::Family::PbrMesh||family==infra::Family::PbrTerrain||family==infra::Family::Legacy;
    HRESULT hr; { infra::BaselineScope baseline;
        hr=output.record(device,c.list(),scene,p,&diagnostic,nullptr,scalar?&cpu:nullptr,nullptr,nullptr,nullptr,pbr?&probes:nullptr,
            family==infra::Family::Legacy,nullptr,nullptr,off||scalar?nullptr:aoResult.owner.get()); }
    if(FAILED(hr)) std::cerr<<"common-family AO lighting hr="<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr),"real common-family native AO lighting consumer"); CloudReadback read;
    require(SUCCEEDED(read.create(device,output.color(),side,side))&&SUCCEEDED(read.record(c.list(),output.color())),"native direct AO lighting HDR observer");
    cpu={}; probes={}; if(destroyOwner) aoResult.owner.reset();
    require(SUCCEEDED(c.submit())&&SUCCEEDED(c.wait(30000)),"lighting retains caller-destroyed CPU/native AO generation through consumer fence");
    std::vector<float> result; require(SUCCEEDED(read.copyRgba32f(result)),"decode actual AO-lit common-family HDR"); return result;
}
static void lightingCases(ID3D12Device* device,ID3D12CommandQueue* queue,Result& aoResult) {
    unsigned changed=0,images=0;
    for(auto family:{infra::Family::Terrain,infra::Family::Simple,infra::Family::PbrMesh,infra::Family::PbrTerrain,infra::Family::Legacy}) {
        infra::Producer producer(family); { infra::BaselineScope baseline; producer.create(device,queue); }
        CloudCommandContext c; require(SUCCEEDED(c.create(device,queue))&&SUCCEEDED(c.begin()),"actual common-family deferred producer list");
        TerrainDeferredSceneFrame scene; require(SUCCEEDED(scene.record(device,c.list(),producer.input)),"actual common-family typed deferred MRT");
        require(SUCCEEDED(c.submit())&&SUCCEEDED(c.wait(30000)),"actual common-family deferred fence"); const auto before=infra::readInputs(device,queue,scene);
        if(family==infra::Family::Terrain) {
            CloudCommandContext admissionList; require(SUCCEEDED(admissionList.create(device,queue))&&SUCCEEDED(admissionList.begin()),"native AO lighting admission list");
            TerrainLightingDiagnosticFrame retry; AmbientOcclusionFrame missing; TerrainAmbientOcclusionSnapshot duplicate;
            duplicate.extent={side,side}; duplicate.texels=aoResult.planes[2]; std::string diagnostic;
            const auto first=infra::info->GetNumStoredMessages();
            require(retry.record(device,admissionList.list(),scene,infra::parameters(0),&diagnostic,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,false,nullptr,nullptr,&missing)==E_INVALIDARG&&!retry.valid(),"unready native AO lighting input fails before commands");
            require(retry.record(device,admissionList.list(),scene,infra::parameters(0),&diagnostic,nullptr,&duplicate,nullptr,nullptr,nullptr,nullptr,false,nullptr,nullptr,aoResult.owner.get())==E_INVALIDARG&&!retry.valid()&&infra::info->GetNumStoredMessages()==first,"CPU/native AO exclusivity fails before commands; same-object retry");
            auto wrongCamera=infra::lighting(infra::Family::PbrMesh,infra::packet(0)); wrongCamera.inverseProjection=aoResult.inverseProjection; wrongCamera.inverseProjection[0]+=.25f;
            require(retry.record(device,admissionList.list(),scene,infra::parameters(0),&diagnostic,nullptr,nullptr,nullptr,nullptr,nullptr,&wrongCamera,false,nullptr,nullptr,aoResult.owner.get())==E_INVALIDARG&&!retry.valid()&&infra::info->GetNumStoredMessages()==first,"conflicting existing lighting/AO camera rejects before commands; valid retry");
            { infra::BaselineScope baseline; require(SUCCEEDED(retry.record(device,admissionList.list(),scene,infra::parameters(0),&diagnostic,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,false,nullptr,nullptr,aoResult.owner.get())),"actual lighting same-object native AO valid retry"); }
            require(SUCCEEDED(admissionList.submit())&&SUCCEEDED(admissionList.wait(30000)),"lighting retry consumer fence");
        }
        unsigned familyChanged=0,exactChanged=0; double largestDelta=0; unsigned largestPixel=0,largestChannel=0; int largestClassic=0;
        std::array<std::vector<float>,2> observedCpu,observedOff;
        for(int classic=0;classic<2;++classic) {
            const auto cpu=light(device,queue,scene,family,classic,aoResult,true,false);
            const auto off=light(device,queue,scene,family,classic,aoResult,false,true);
            const auto gpu=light(device,queue,scene,family,classic,aoResult,false,false); images+=3;
            observedCpu[static_cast<unsigned>(classic)]=cpu; observedOff[static_cast<unsigned>(classic)]=off;
            require(cpu==gpu,"full native HDR image direct GPU AO SRV equals owned diagnostic CPU scalar AO samples exactly");
            for(unsigned pixel=0;pixel<pixels;++pixel) {
                require(cpu[pixel*4+3]==off[pixel*4+3],"AO preserves common-family output alpha/glow contract");
                for(unsigned channel=0;channel<3;++channel) {
                    const double delta=std::abs(double(cpu[pixel*4+channel])-off[pixel*4+channel]);
                    if(delta>infra::bound(cpu[pixel*4+channel])*4) ++familyChanged;
                    if(cpu[pixel*4+channel]!=off[pixel*4+channel]) ++exactChanged;
                    if(delta>largestDelta) { largestDelta=delta; largestPixel=pixel; largestChannel=channel; largestClassic=classic; }
                }
            }
        }
        // The original material fixtures deliberately have strong emission
        // and low textured diffuse/ORM. Their real one-half-step AO changes
        // need not exceed the conservative multi-half-step contrast gate.
        // Preserve those original classic0/1 CPU==GPU proofs unchanged, then
        // use controlled ambient(.8,.8,.8), AO scale0 and real probe scale4 for a
        // decisive independent disabled comparison on the SAME native MRT.
        const auto strongCpu=light(device,queue,scene,family,0,aoResult,true,false,false,true);
        const auto strongOff=light(device,queue,scene,family,0,aoResult,false,true,false,true);
        const auto strongGpu=light(device,queue,scene,family,0,aoResult,false,false,family==infra::Family::Legacy,true); images+=3;
        require(strongCpu==strongGpu,"controlled strong ambient native GPU AO equals owned scalar samples exactly on original real material MRT");
        unsigned strongChanged=0; double strongMaxDelta=0; unsigned strongMaxPixel=0,strongMaxChannel=0;
        for(unsigned pixel=0;pixel<pixels;++pixel) {
            require(strongCpu[pixel*4+3]==strongOff[pixel*4+3],"controlled ambient AO preserves material output alpha/glow");
            for(unsigned channel=0;channel<3;++channel) {
                const double delta=std::abs(double(strongCpu[pixel*4+channel])-strongOff[pixel*4+channel]);
                if(delta>4*infra::bound(strongCpu[pixel*4+channel])) ++strongChanged;
                if(delta>strongMaxDelta) { strongMaxDelta=delta; strongMaxPixel=pixel; strongMaxChannel=channel; }
            }
        }
        if(!strongChanged) {
            unsigned covered=0,coveredAo=0; double minimumAo=1;
            for(unsigned pixel=0;pixel<pixels;++pixel) if(before.depth[pixel]<1) {
                ++covered; minimumAo=std::min(minimumAo,double(aoResult.planes[2][pixel])); coveredAo+=aoResult.planes[2][pixel]<1?1u:0u;
            }
            const auto packet=infra::lighting(family,infra::packet(0)); const auto params=infra::parameters(largestClassic);
            std::cerr.precision(17);
            std::cerr<<"[Family AO diagnostic] family="<<infra::name(family)<<" coveredPixels="<<covered<<" coveredAoPixels="<<coveredAo<<" minimumCoveredAo="<<minimumAo
                <<" exactChangedRgbChannels="<<exactChanged<<" maxCpuVsOffDelta="<<largestDelta<<" classic="<<largestClassic<<" x="<<largestPixel%side<<" y="<<largestPixel/side<<" channel="<<largestChannel
                <<" cpu="<<observedCpu[static_cast<unsigned>(largestClassic)][largestPixel*4+largestChannel]<<" off="<<observedOff[static_cast<unsigned>(largestClassic)][largestPixel*4+largestChannel]
                <<" requiredContrast="<<4*infra::bound(observedCpu[static_cast<unsigned>(largestClassic)][largestPixel*4+largestChannel])
                <<" probesEnabled="<<packet.probesEnabled<<" irradianceScale="<<packet.irradianceScale<<" radianceScale="<<packet.radianceScale
                <<" ambient="<<params.ambient[0]<<","<<params.ambient[1]<<","<<params.ambient[2]<<" originalSsaoIrradianceScale=.8 strongAmbient=.8,.8,.8 strongSsaoIrradianceScale=0 strongProbeIrradianceScale=4"
                <<" strongMaxDelta="<<strongMaxDelta<<" strongX="<<strongMaxPixel%side<<" strongY="<<strongMaxPixel/side<<" strongChannel="<<strongMaxChannel
                <<" strongCpu="<<strongCpu[strongMaxPixel*4+strongMaxChannel]<<" strongOff="<<strongOff[strongMaxPixel*4+strongMaxChannel]
                <<" strongRequiredContrast="<<4*infra::bound(strongCpu[strongMaxPixel*4+strongMaxChannel])<<" strongContrastCount="<<strongChanged<<std::endl;
            unsigned printed=0;
            for(unsigned pixel=0;pixel<pixels&&printed<6;++pixel) if(before.depth[pixel]<1&&aoResult.planes[2][pixel]<1) {
                std::cerr<<" covered x="<<pixel%side<<" y="<<pixel/side<<" depth="<<before.depth[pixel]<<" AO="<<aoResult.planes[2][pixel]
                    <<" normalW="<<before.planes[2][pixel*4+3]<<" diffuseAlpha="<<before.planes[0][pixel*4+3]<<" albedo/ORM/emissive=";
                for(unsigned plane:{0u,1u,3u}) { for(unsigned channel=0;channel<3;++channel) std::cerr<<before.planes[plane][pixel*4+channel]<<","; std::cerr<<"/"; }
                std::cerr<<std::endl; ++printed;
            }
        }
        changed+=strongChanged; require(strongChanged>0,"each real common opaque family receives decisive native ambient occlusion in controlled strong-ambient comparison");
        const auto after=infra::readInputs(device,queue,scene); require(after.depth==before.depth&&after.planes==before.planes,"AO lighting preserves every material plane/glow alpha and D32 byte");
        std::cout<<"[PASS] Actual "<<infra::name(family)<<" producer, original classic0/1: native GPU AO vs exact scalar controls, originalContrastChannels="<<familyChanged
            <<" exactChangedChannels="<<exactChanged<<" originalMaxDelta="<<largestDelta
            <<"; strong classic0 ambient(.8,.8,.8)/SSAOirradianceScale=0/probeIrradianceScale=4 (probe packet omitted for terrain/Simple), decisiveContrastChannels="<<strongChanged
            <<" strongMaxDelta="<<strongMaxDelta<<" strongRequiredContrast="<<4*infra::bound(strongCpu[strongMaxPixel*4+strongMaxChannel])<<", immutable native MRT/D32"<<std::endl;
    }
    require(changed>0&&!aoResult.owner,"last actual lighting consumer retains caller-destroyed AO wrapper through fence");
    std::cout<<"[PASS] "<<images<<" common-family native lighting images; zero imported GL light-map images; wrong fixed-one channels="<<changed<<std::endl;
}
} // namespace ao_test
int main(int argc,char** argv) {
    using namespace ao_test; gl::Context context; Api api; Stock stock(api); stock.pointProbe(); stock.linearProbe();
    if(argc==2&&!std::strcmp(argv[1],"--point-probe-only")) return 0;
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"adapter description");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; }
        adapter.Reset();
    }
    require(device!=nullptr,"hardware D3D12 device"); Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"D3D12 info queue"); infra::info=messages.Get();
    require(SUCCEEDED(infra::info->SetMessageCountLimit(65536)),"bounded complete debug diagnostics; no filters or discarded messages");
    D3D12_COMMAND_QUEUE_DESC descriptor{}; Com<ID3D12CommandQueue> queue; require(SUCCEEDED(device->CreateCommandQueue(&descriptor,IID_PPV_ARGS(&queue))),"native direct queue");
    auto aoResult=cases(device.Get(),queue.Get(),stock); lightingCases(device.Get(),queue.Get(),aoResult); infra::checkDebug();
    require(glGetError()==GL_NO_ERROR&&gl::debugErrors==0,"actual unchanged linked stock AO/blur GL error/debug clean"); return 0;
}
