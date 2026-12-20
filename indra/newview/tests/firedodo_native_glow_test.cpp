// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Share only native target, fence and readback boilerplate. Glow expectations
// independently transcribe unchanged emissiveF/pbrglowV/F stock equations.
#define main firedodo_glow_legacy_harness_main
#pragma warning(push)
#pragma warning(disable:4716)
#include "firedodo_native_legacy_alpha_test.cpp"
#pragma warning(pop)
#undef main
#include "../firedodo_native_glow_scene.h"

namespace glow_test
{
struct Glow
{
    std::array<GrassVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    SkyTextureSnapshot base=texture(18001,{{.7f,.2f,.8f,.4f}});
    SkyTextureSnapshot emission=texture(18002,{{.8f,.3f,.2f,.99f}});
    GlowDrawState state;
    GrassDrawMatrices pose=matrices();
    std::array<float,16> animation{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    bool skinned=false;
    Glow()
    {
        const std::array<std::array<float,3>,4> p{{{{-1,-1,.5f}},{{-1,1,.5f}},{{1,-1,.5f}},{{1,1,.5f}}}};
        for(unsigned i=0;i<4;++i) { vertices[i].position=p[i]; vertices[i].normal={{0,0,1}};
            vertices[i].uv={{.1f,.1f}}; vertices[i].color={{17,31,92,128}}; vertices[i].weights={{.25f,1.75f,109,0}}; }
        state.raster.cullMode=AlphaBlendCullMode::None; state.raster.depthWrite=false;
        state.raster.waterPlane={{0,0,0,-1}}; // Stock glow has no alpha water clip.
    }
    void uv(float u,float v) { for(auto& vertex:vertices) vertex.uv={{u,v}}; }
    GlowDrawSource source(Id id) const
    {
        GlowDrawSource result; result.state=state; auto& g=result.geometry;
        g.resource=id; g.revision=1; g.vertices=vertices.data(); g.vertexCount=vertices.size();
        g.indices=indices.data(); g.indexCount=indices.size(); g.texture=&base;
        g.textureMatrix=animation; g.skinned=skinned; result.emissiveTexture=state.pbr?&emission:nullptr; return result;
    }
};
GlowSnapshot capture(const std::vector<Glow>& input)
{
    std::vector<GlowDrawSource> sources;
    for(std::size_t i=0;i<input.size();++i) sources.push_back(input[i].source(18100+i));
    GlowSnapshot result;
    require(result.capture({801,1,18200,1},sources.data(),sources.size())==GrassCheck::Ready,"owned glow snapshot"); return result;
}
GrassFrameView camera(const std::vector<Glow>& input)
{
    GrassFrameView result; result.width=result.height=extent;
    for(const auto& glow:input) result.matrices.push_back(glow.pose); return result;
}
Image draw(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Glow> input,
    bool occluder=false,V4 background={{.3f,.6f,1.2f,.15f}},float nativeDepth=1)
{
    auto packet=capture(input); auto viewPacket=camera(input); GlowSceneRecorder recorder; std::string diagnostic;
    const auto hr=recorder.create(device,packet,viewPacket,&diagnostic);
    if(FAILED(hr)) std::cerr<<"glow create 0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&recorder.ready()&&!recorder.recorded(),"native glow recorder admission");
    // All input storage disappears before any uploads are recorded.
    input.clear(); input.shrink_to_fit(); packet={}; viewPacket={};
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"glow native command context");
    target.clear(commands.list(),background,occluder);
    if(nativeDepth!=1) commands.list()->ClearDepthStencilView(target.dsv->GetCPUDescriptorHandleForHeapStart(),
        D3D12_CLEAR_FLAG_DEPTH,nativeDepth,0,0,nullptr);
    require(FAILED(recorder.recordRange(commands.list(),target.color.Get(),target.depth.Get(),extent,extent,0,0))&&!recorder.recorded(),
        "invalid glow range rejected before publishing uploads");
    require(FAILED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent+1,extent))&&!recorder.recorded(),
        "invalid glow extent rejected before publishing uploads");
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"native glow draw");
    require(FAILED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"glow generation single use");
    return readback(device,target,commands);
}
void rgbUnchanged(const Image& image,V4 background={{.3f,.6f,1.2f,.15f}})
{
    for(const auto& pixel:image.pixels) for(unsigned c=0;c<3;++c) close(pixel[c],background[c],"glow leaves native RGB unchanged");
}
SkyTextureSnapshot rawBytes(Id id,std::initializer_list<std::array<unsigned char,4>> pixels,
    unsigned width,unsigned height,SkyTextureFormat format)
{
    SkyTextureSnapshot result; result.resource=id; result.role=SkyTextureRole::Environment;
    result.format=format; result.filter=SkyTextureFilter::Point; result.u=result.v=SkyTextureWrap::Repeat;
    SkyTextureMip mip; mip.width=width; mip.height=height; mip.bytes.resize(pixels.size()*4);
    std::memcpy(mip.bytes.data(),pixels.begin(),mip.bytes.size()); result.mips.push_back(std::move(mip));
    result.revision=skyTextureContentRevision(result); return result;
}
void simpleAlpha(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    Glow simple; simple.state.minimumAlpha=.99f; simple.state.raster.minimumAlpha=.99f;
    const auto image=draw(device,queue,{simple}); rgbUnchanged(image);
    close(image.pixel()[3],.15f+.4f*(128.f/255),"stock Simple glow ignores alpha cutoff and accumulates vertex emissive alpha");
    for(float depth:image.depth) close(depth,1,"Simple glow depth writes remain disabled");
    simple.base=texture(18001,{{.9f,.1f,.2f,0}}); const auto zero=draw(device,queue,{simple}); rgbUnchanged(zero);
    close(zero.pixel()[3],.15f,"zero base alpha produces no glow but preserves destination alpha");
    simple.base=texture(18001,{{.9f,.1f,.2f,-.8f}}); const auto negative=draw(device,queue,{simple});
    close(negative.pixel()[3],.15f,"Simple glow clamps negative alpha before additive accumulation");
    simple.base=texture(18001,{{0,0,0,1.5f}}); auto second=simple;
    for(auto& v:second.vertices) v.color[3]=255;
    second.base=texture(18003,{{0,0,0,.75f}});
    const auto hdr=draw(device,queue,{simple,second}); rgbUnchanged(hdr);
    close(hdr.pixel()[3],.15f+1.5f*(128.f/255)+.75f,"native HDR alpha accumulates glow beyond one without clamping");
    std::cout<<"[PASS] Simple glow stock alpha oracle: emissive stream, no invented cutoff/water clip, zero/negative alpha, HDR additive accumulation, RGB and depth preservation"<<std::endl;
}
void pbrEmission(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    Glow pbr; pbr.state.pbr=true; pbr.state.emissiveColor={{.7f,1.3f,.5f}};
    const float glow=std::max({linear(.8f)*.7f,linear(.3f)*1.3f,linear(.2f)*.5f})*(128.f/255);
    const auto image=draw(device,queue,{pbr}); rgbUnchanged(image);
    close(image.pixel()[3],.15f+glow,"PBR emission RGB decoded from sRGB then factor/max/emissive-alpha");
    pbr.state.minimumAlpha=.4f;
    close(draw(device,queue,{pbr}).pixel()[3],.15f+glow,"PBR exact cutoff equality survives");
    pbr.state.minimumAlpha=std::nextafter(.4f,1.f);
    close(draw(device,queue,{pbr}).pixel()[3],.15f,"PBR strict less-than cutoff excludes immediately below cutoff");
    pbr.state.minimumAlpha=0; pbr.base=texture(18001,{{.1f,.2f,.3f,0}});
    close(draw(device,queue,{pbr}).pixel()[3],.15f+glow,"PBR alphaMode BLEND cutoff zero permits emissive even transparent base");
    pbr.state.minimumAlpha=-1;
    close(draw(device,queue,{pbr}).pixel()[3],.15f+glow,"actual PBR BLEND minus-one cutoff permits transparent base glow");
    for(auto& v:pbr.vertices) { v.color[0]=255; v.color[1]=0; v.color[2]=0; }
    close(draw(device,queue,{pbr}).pixel()[3],.15f+glow,"PBR TYPE_EMISSIVE RGB ignored; only its alpha scales emission");
    // Captured SRGBA8 means actual GL_SRGB8_ALPHA8 storage. Its sampler converts
    // RGB before stock pbrglowF explicitly srgb_to_linear converts again.
    // Preserve both conversions, including swizzle AFTER hardware sampling.
    pbr.emission=rawBytes(18002,{{{204,77,51,8}}},1,1,SkyTextureFormat::SRGBA8);
    const float srgbGlow=std::max({linear(linear(204.f/255))*.7f,linear(linear(77.f/255))*1.3f,linear(linear(51.f/255))*.5f})*(128.f/255);
    close(draw(device,queue,{pbr}).pixel()[3],.15f+srgbGlow,"PBR actual SRGBA8 sampler conversion precedes stock explicit shader conversion");
    pbr.emission.format=SkyTextureFormat::LinearRGBA8; pbr.emission.revision=skyTextureContentRevision(pbr.emission);
    const float byteGlow=std::max({linear(204.f/255)*.7f,linear(77.f/255)*1.3f,linear(51.f/255)*.5f})*(128.f/255);
    close(draw(device,queue,{pbr}).pixel()[3],.15f+byteGlow,"PBR linear RGBA8 raw emission receives stock explicit sRGB decode");
    pbr.base=rawBytes(18001,{{{128,33,245,0}}},1,1,SkyTextureFormat::SRGBA8);
    pbr.state.textureSwizzles[0]={{6403,6404,6405,6403}}; pbr.state.minimumAlpha=.21f;
    close(draw(device,queue,{pbr}).pixel()[3],.15f+byteGlow,"PBR base alpha swizzle observes hardware-decoded RGB");
    pbr.state.minimumAlpha=.22f;
    close(draw(device,queue,{pbr}).pixel()[3],.15f,"PBR base decoded RGB swizzle strict cutoff");
    std::cout<<"[PASS] PBR glow independent emission oracle: sRGB/raw image parity and swizzle order, exact minimum alpha, BLEND minus-one/zero cutoff, emissive factor/max channel and TYPE_EMISSIVE alpha only"<<std::endl;
}
void animationAndSwizzles(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    Glow simple; simple.base=texture(18001,{{0,0,0,.2f},{0,0,0,.7f},{0,0,0,.35f},{0,0,0,.9f}},2,2);
    close(draw(device,queue,{simple}).pixel()[3],.15f+.2f*(128.f/255),"Simple glow unanimated alpha cell");
    simple.animation[3]=.5f;
    close(draw(device,queue,{simple}).pixel()[3],.15f+.7f*(128.f/255),"Simple glow animated alpha cell");
    simple.state.textureSwizzles[0]={{6403,6404,6405,1}};
    close(draw(device,queue,{simple}).pixel()[3],.15f+128.f/255,"Simple glow actual constant-one alpha swizzle");
    Glow pbr; pbr.state.pbr=true; pbr.state.minimumAlpha=.5f; pbr.state.emissiveColor={{1,1,1}};
    pbr.base=texture(18001,{{0,0,0,.2f},{0,0,0,.7f},{0,0,0,.35f},{0,0,0,.9f}},2,2);
    pbr.emission=texture(18002,{{.1f,.2f,.3f,1},{.8f,.1f,.1f,1},{.1f,.6f,.1f,1},{.1f,.1f,.9f,1}},2,2);
    close(draw(device,queue,{pbr}).pixel()[3],.15f,"PBR base role rejects first atlas cell");
    pbr.state.textureTransforms[0][4]=.5f;
    close(draw(device,queue,{pbr}).pixel()[3],.15f+linear(.3f)*(128.f/255),"PBR base KHR offset does not alter independent emissive role");
    pbr.state.textureTransforms[1][4]=.5f;
    close(draw(device,queue,{pbr}).pixel()[3],.15f+linear(.8f)*(128.f/255),"PBR emissive KHR selects second independent atlas cell");
    pbr.state.textureTransforms[1][4]=0; pbr.state.textureTransforms[1][5]=-.5f;
    close(draw(device,queue,{pbr}).pixel()[3],.15f+linear(.6f)*(128.f/255),"PBR UV handedness applies negative KHR Y offset as positive SL image row");
    pbr.state.textureSwizzles[1]={{0,1,0,6406}};
    close(draw(device,queue,{pbr}).pixel()[3],.15f+128.f/255,"PBR actual zero/one emissive swizzle precedes factor and maximum");
    pbr.state.minimumAlpha=-1; pbr.state.textureSwizzles[1]={{6403,6404,6405,6406}};
    pbr.state.textureTransforms[1]={{1,1,1.57079632679f,0,0,0,0,0}};
    close(draw(device,queue,{pbr}).pixel()[3],.15f+linear(.8f)*(128.f/255),"PBR positive KHR rotation matches stock clockwise matrix constructor");
    pbr.animation[3]=.5f;
    close(draw(device,queue,{pbr}).pixel()[3],.15f+linear(.9f)*(128.f/255),"PBR animation precedes rotated KHR transform without shearing");
    pbr.animation[3]=0; pbr.state.textureTransforms[1]={{-1,1,0,0,0,0,0,0}};
    close(draw(device,queue,{pbr}).pixel()[3],.15f+linear(.8f)*(128.f/255),"PBR negative KHR scale uses captured image repeat sampler");
    std::cout<<"[PASS] Glow owns animated UVs, independent base/emission KHR transforms, SL handedness and role swizzles"<<std::endl;
}
void depthCullAndSkin(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    Glow glow; auto image=draw(device,queue,{glow},true); rgbUnchanged(image);
    close(image.pixel(4,8)[3],.15f,"native opaque D32 occludes glow");
    close(image.pixel(12,8)[3],.15f+.4f*(128.f/255),"native unoccluded D32 permits glow");
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
        close(image.depth[y*extent+x],x<extent/2?.2f:1.f,"read-only glow preserves native depth at every pixel");
    glow.state.raster.depthWrite=true; image=draw(device,queue,{glow});
    for(float d:image.depth) close(d,.5f,"effective static glow depth writes retained");
    glow.state.raster.cullMode=AlphaBlendCullMode::Back;
    close(draw(device,queue,{glow}).pixel()[3],.15f+.4f*(128.f/255),"counterclockwise source face retained under effective back-face GL winding");
    glow.state.raster.cullMode=AlphaBlendCullMode::Front;
    close(draw(device,queue,{glow}).pixel()[3],.15f,"effective front-face glow cull removes counterclockwise face");
    glow.state.raster.cullMode=AlphaBlendCullMode::None; glow.skinned=true;
    for(auto& v:glow.vertices) { v.position[0]*=.5f; v.position[1]*=.5f; }
    // Two unequal joint translations prove fract(weight4), normalized weights
    // and row-ordered palette rather than a static fallback transform.
    glow.pose.skin.joints={{{1,0,0,-.5f,0,1,0,0,0,0,1,0}},{{1,0,0,.5f,0,1,0,0,0,0,1,0}}};
    glow.pose.modelView={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    const auto rigged=draw(device,queue,{glow}); rgbUnchanged(rigged);
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
    {
        const bool covered=x>=6&&x<14&&y>=4&&y<12;
        close(rigged.pixel(x,y)[3],.15f+(covered?.4f*(128.f/255):0),"owned rigged glow palette translation coverage");
        close(rigged.depth[y*extent+x],covered?.5f:1.f,"effective rigged glow depth behavior");
    }
    glow.state.pbr=true; glow.state.minimumAlpha=.4f;
    const auto pbrSkin=draw(device,queue,{glow});
    close(pbrSkin.pixel(10,8)[3],.15f+linear(.8f)*(128.f/255),"PBR glow uses owned normalized skin palette too");
    close(pbrSkin.pixel(4,8)[3],.15f,"PBR glow skinned mesh does not fall back to static coverage");
    glow.state.pbr=false; glow.state.colorWriteMask=8; glow.state.raster.blendSource=1; glow.state.raster.depthWrite=false;
    auto nextGroup=glow; nextGroup.base=texture(18005,{{0,0,0,.7f}});
    const auto indexedGroups=draw(device,queue,{glow,nextGroup}); rgbUnchanged(indexedGroups);
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
    {
        const bool covered=x>=6&&x<14&&y>=4&&y<12;
        close(indexedGroups.pixel(x,y)[3],.15f+(covered?(.4f+.7f)*(128.f/255):0),
            "split indexed rigged opaque groups each retain independent owned current skin palette and actual texture");
    }
    std::cout<<"[PASS] Glow native depth/culling and static/PBR skin ownership survive caller destruction"<<std::endl;
}
void admission(ID3D12Device* device)
{
    Glow glow; auto source=glow.source(18101); GlowSnapshot packet; GrassCaptureDiagnostic detail;
    source.state.raster.blendSource=1;
    require(packet.capture({801,1,18200,1},&source,1,&detail)==GrassCheck::InvalidData&&!packet.ready(),"non-alpha-only blend rejected atomically");
    source=glow.source(18101); source.state.pbr=true;
    require(packet.capture({801,1,18200,1},&source,1)==GrassCheck::Missing&&!packet.ready(),"missing actual PBR emission resource rejected");
    source.emissiveTexture=&glow.emission; source.state.emissiveColor[2]=std::numeric_limits<float>::infinity();
    require(packet.capture({801,1,18200,1},&source,1)==GrassCheck::InvalidData&&!packet.ready(),"late nonfinite glow factor rejected atomically");
    source=glow.source(18101); source.state.colorWriteMask=8; source.state.polygonOffsetFill=true;
    for(float invalidUnit:{0.f,-0x1p-23f,std::numeric_limits<float>::infinity()})
    {
        source.state.polygonOffsetDepthUnit=invalidUnit;
        require(packet.capture({801,1,18200,1},&source,1)==GrassCheck::InvalidData&&!packet.ready(),
            "offset-enabled snapshot refuses missing/negative/nonfinite measured GL depth unit");
    }
    source.state.polygonOffsetDepthUnit=0x1p-23f;
    require(packet.capture({801,1,18200,1},&source,1)==GrassCheck::Ready,"correct calibrated offset snapshot retry owns unit");
    glow.skinned=true; packet=capture({glow}); auto viewPacket=camera({glow}); GlowSceneRecorder recorder;
    require(FAILED(recorder.create(device,packet,viewPacket))&&!recorder.ready(),"missing rigged glow palette admission fails");
    viewPacket.matrices[0].skin.joints={{{1,0,0,0,0,1,0,0,0,0,1,0}},{{1,0,0,0,0,1,0,0,0,0,1,0}}};
    require(SUCCEEDED(recorder.create(device,packet,viewPacket))&&recorder.ready(),"invalid rigged admission can retry corrected palette");
    std::cout<<"[PASS] Glow strict snapshot/state/resource/skin admission and corrected retry"<<std::endl;
}
void opaqueStates(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    Glow simple; simple.state.colorWriteMask=8; simple.state.raster.blendSource=1;
    const float emissive=.4f*(128.f/255);
    const auto additive=draw(device,queue,{simple}); rgbUnchanged(additive);
    close(additive.pixel()[3],.15f+emissive,"actual opaque Simple ONE/ONE alpha-only mask preserves HDR RGB and adds glow");
    Glow pbr; pbr.state.pbr=true; pbr.state.minimumAlpha=-1; pbr.state.colorWriteMask=8;
    pbr.state.raster.blendEnabled=false;
    const float emission=linear(.8f)*(128.f/255);
    const auto replacement=draw(device,queue,{pbr}); rgbUnchanged(replacement);
    close(replacement.pixel()[3],emission,"actual opaque PBR inherited disabled blend replaces alpha without changing RGB");
    const auto ordered=draw(device,queue,{pbr,simple}); rgbUnchanged(ordered);
    close(ordered.pixel()[3],emission+emissive,"opaque stock pool order PBR replacement precedes Simple addition");
    pbr.state.raster.blendEnabled=true;
    pbr.state.raster.blendSource=pbr.state.raster.alphaBlendSource=0x302;
    pbr.state.raster.blendDestination=pbr.state.raster.alphaBlendDestination=0x303;
    close(draw(device,queue,{pbr}).pixel()[3],emission*emission+.15f*(1-emission),
        "alpha-only capture retains effective custom PBR alpha blending instead of inventing additive state");
    const V4 background{{.3f,.6f,1.2f,.15f}};
    for(float plane:{.125f,.5f,.875f})
    {
        for(auto& vertex:simple.vertices) vertex.position[2]=plane;
        const float behind=static_cast<float>(plane-1.5/16777215.0);
        simple.state.polygonOffsetFill=false;
        close(draw(device,queue,{simple},false,background,behind).pixel()[3],.15f,
            "coplanar opaque glow immediately behind native D32 fails without captured offset at near/mid/deep depth");
        simple.state.polygonOffsetFill=true; simple.state.polygonOffsetDepthBits=24; simple.state.polygonOffsetDepthUnit=0x1p-23f;
        simple.state.polygonOffsetFactor=0; simple.state.polygonOffsetUnits=-1;
        const auto biased=draw(device,queue,{simple},false,background,behind); rgbUnchanged(biased);
        close(biased.pixel()[3],.15f+emissive,"measured GL D24 unit crosses 1.5-step boundary independently of D32 exponent");
        for(float z:biased.depth) close(z,behind,"read-only biased glow preserves native D32 depth",.00000001f);
    }
    for(auto& vertex:simple.vertices) vertex.position[2]=vertex.position[0]<0?.3f:.7f;
    simple.state.polygonOffsetFill=false;
    const auto noSlope=draw(device,queue,{simple},false,background,.49f);
    simple.state.polygonOffsetFill=true; simple.state.polygonOffsetFactor=-1; simple.state.polygonOffsetUnits=0;
    const auto slope=draw(device,queue,{simple},false,background,.49f); rgbUnchanged(slope);
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
    {
        close(noSlope.pixel(x,y)[3],.15f+(x<8?emissive:0),"unbiased sloped glow exact independent pixel coverage");
        close(slope.pixel(x,y)[3],.15f+(x<9?emissive:0),"GL polygon factor -1 uses maximum depth derivative, not constant D32 PSO bias");
        close(slope.depth[y*extent+x],.49f,"sloped alpha-only glow preserves depth",.00000001f);
    }
    std::cout<<"[PASS] Opaque Simple/PBR effective alpha mask and additive/replacement/custom blend, stock pool ordering, D24 units and slope bias independent coverage, unchanged native HDR RGB/depth"<<std::endl;
}
}

#ifndef FIREDODO_GLOW_TEST_HELPERS_ONLY
int main()
{
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 debug"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i)
    {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"hardware GPU"); Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"debug messages");
    D3D12_COMMAND_QUEUE_DESC qd={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue))),"GPU queue");
    glow_test::admission(device.Get()); glow_test::simpleAlpha(device.Get(),queue.Get());
    glow_test::pbrEmission(device.Get(),queue.Get()); glow_test::animationAndSwizzles(device.Get(),queue.Get());
    glow_test::depthCullAndSkin(device.Get(),queue.Get());
    glow_test::opaqueStates(device.Get(),queue.Get());
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i)
    {
        SIZE_T size=0; messages->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(messages->GetMessage(i,message,&size)),"debug read");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"D3D12 debug error/corruption"); }
    }
    std::cout<<"[PASS] Native glow hardware D3D12 debug layer: no errors/corruption"<<std::endl;
}
#endif
