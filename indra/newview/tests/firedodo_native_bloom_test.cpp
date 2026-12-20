// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Native target/readback boilerplate shared; extraction, sampling, stock
// kernel, per-pass strength and transfer expectations are independent scalars.
#define main firedodo_bloom_legacy_harness_main
#pragma warning(push)
#pragma warning(disable:4716)
#include "firedodo_native_legacy_alpha_test.cpp"
#pragma warning(pop)
#undef main
#include "../firedodo_native_bloom_scene.h"

namespace bloom_test
{
using Pixel=std::array<double,4>;
struct Plane
{
    unsigned width=0,height=0; std::vector<Pixel> pixels;
    Plane()=default;
    Plane(unsigned w,unsigned h):width(w),height(h),pixels(std::size_t(w)*h) {}
    Pixel& at(unsigned x,unsigned y) { return pixels[std::size_t(y)*width+x]; }
    const Pixel& at(unsigned x,unsigned y) const { return pixels[std::size_t(y)*width+x]; }
};
double bound(double value,double low=0,double high=1) { return std::max(low,std::min(high,value)); }
double half(double v)
{
    if(v==0) return 0; const double sign=v<0?-1:1; v=std::abs(v);
    const double step=std::exp2(std::max(-24.,std::floor(std::log2(v))-10));
    return sign*std::min(65504.,std::nearbyint(v/step)*step);
}
double halfStored(double v)
{
    if(v==0) return 0; const double sign=v<0?-1:1; v=std::abs(v);
    const double step=std::exp2(std::max(-24.,std::floor(std::log2(v))-10));
    // D3D high-to-low floating-point render-target conversion rounds toward
    // zero, unlike the input fixture's chosen nearest half representation.
    return sign*std::min(65504.,std::floor(v/step)*step);
}
double encode(double c) { c=bound(c); return c<.0031308?12.92*c:1.055*std::pow(c,1./2.4)-.055; }
double smooth(double value) { const double t=bound(value-9999); return t*t*(3-2*t); }
Pixel stored(Pixel p,bool hdr)
{
    for(auto& c:p) c=hdr?halfStored(c):std::nearbyint(bound(c)*255)/255; return p;
}
Pixel filtered(const Plane& plane,double u,double v)
{
    const double fx=u*plane.width-.5,fy=v*plane.height-.5;
    const auto x=static_cast<int>(std::floor(fx)),y=static_cast<int>(std::floor(fy));
    // Texture units interpolate with fixed subtexel precision. D3D's eight
    // fractional bits affect the 1.3-width taps, and stock gain amplifies that
    // error if the oracle incorrectly assumes infinite precision per sample.
    const double tx=std::nearbyint((fx-x)*256)/256,ty=std::nearbyint((fy-y)*256)/256;
    Pixel value{};
    const auto coord=[](int index,unsigned count){return static_cast<unsigned>(std::max(0,std::min(static_cast<int>(count)-1,index)));};
    for(unsigned dy=0;dy<2;++dy) for(unsigned dx=0;dx<2;++dx)
    {
        const auto& p=plane.at(coord(x+dx,plane.width),coord(y+dy,plane.height));
        const double weight=(dx?tx:1-tx)*(dy?ty:1-ty);
        for(unsigned c=0;c<4;++c) value[c]+=p[c]*weight;
    }
    return value;
}
Pixel transferred(Pixel p,const SdrToneMapConfig& tone)
{
    for(unsigned c=0;c<3;++c) p[c]=std::max(0.,p[c]);
    if(tone.transfer==SdrTransfer::CapturedLegacySky) for(unsigned c=0;c<3;++c) p[c]=bound(p[c]);
    else if(tone.transfer==SdrTransfer::ViewerLegacyNoPost)
        for(unsigned c=0;c<3;++c) p[c]=1-std::pow(1-encode(p[c]),tone.legacyGamma);
    else if(tone.transfer==SdrTransfer::DiagnosticReinhard)
        for(unsigned c=0;c<3;++c) p[c]=std::pow(p[c]/(1+p[c]),1./2.2);
    else if(tone.transfer==SdrTransfer::LinearSrgb)
        for(unsigned c=0;c<3;++c) p[c]=encode(p[c]);
    else if(tone.transfer==SdrTransfer::AcesHillSrgb)
    {
        Pixel exposed=p;
        for(unsigned c=0;c<3;++c) exposed[c]*=tone.manualExposure;
        p=exposed;
        const auto m=[](Pixel v,const std::array<Pixel,3>& matrix) { Pixel result=v;
            for(unsigned c=0;c<3;++c) result[c]=matrix[c][0]*v[0]+matrix[c][1]*v[1]+matrix[c][2]*v[2]; return result; };
        p=m(p,{{{{.59719,.35458,.04823,0}},{{.076,.90834,.01566,0}},{{.0284,.13383,.83777,0}}}});
        for(unsigned c=0;c<3;++c) p[c]=(p[c]*(p[c]+.0245786)-.000090537)/(p[c]*(.983729*p[c]+.432951)+.238081);
        p=m(p,{{{{1.60475,-.53108,-.07367,0}},{{-.10208,1.10813,-.00605,0}},{{-.00327,-.07276,1.07602,0}}}});
        for(unsigned c=0;c<3;++c)
            p[c]=encode(exposed[c]*(1-tone.tonemapMix)+bound(p[c])*tone.tonemapMix);
    }
    else
    {
        Pixel exposed=p;
        for(unsigned c=0;c<3;++c) exposed[c]*=tone.manualExposure;
        p=exposed;
        // Stock tonemapUtilF subtracts the black offset before compression.
        // This independent scalar oracle must not repeat the native omission.
        const double minimum=std::min({p[0],p[1],p[2]});
        const double offset=minimum<.08?minimum-6.25*minimum*minimum:.04;
        for(unsigned c=0;c<3;++c) p[c]-=offset;
        const double peak=std::max({p[0],p[1],p[2]});
        if(peak>=.76)
        {
            const double newPeak=1-.24*.24/(peak+.24-.76),g=1-1/(.15*(peak-newPeak)+1);
            for(unsigned c=0;c<3;++c) p[c]=p[c]*newPeak/peak*(1-g)+newPeak*g;
        }
        for(unsigned c=0;c<3;++c)
            p[c]=encode(exposed[c]*(1-tone.tonemapMix)+p[c]*tone.tonemapMix);
    }
    for(unsigned c=0;c<3;++c) p[c]=bound(p[c]); return p;
}
Plane source(bool pattern)
{
    Plane result(extent,extent);
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
    {
        const Pixel p=pattern?Pixel{{.1+.07*(x/4),.04+.10*(y/4),.2+.04*((x+y)/4),x>=7&&x<=8&&y>=7&&y<=8?.8:0}}:
            Pixel{{.4,.2,.7,.6}};
        for(unsigned c=0;c<4;++c) result.at(x,y)[c]=half(p[c]);
    }
    return result;
}
SkyTextureSnapshot noiseImage()
{
    SkyTextureSnapshot result; result.resource=19001; result.role=SkyTextureRole::Environment;
    result.format=SkyTextureFormat::LinearRGBA32F; result.filter=SkyTextureFilter::Point;
    result.u=result.v=SkyTextureWrap::Repeat; SkyTextureMip mip; mip.width=mip.height=128; mip.bytes.resize(128*128*16);
    for(unsigned y=0;y<128;++y) for(unsigned x=0;x<128;++x)
    {
        const V4 p{{float(int(x%8)-3)/4,float(int(y%8)-3)/4,float(int((x+y)%8)-3)/4,0}};
        std::memcpy(mip.bytes.data()+(y*128+x)*16,p.data(),16);
    }
    result.mips.push_back(std::move(mip)); result.revision=skyTextureContentRevision(result); return result;
}
Pixel noiseAt(const SkyTextureSnapshot& noise,double u,double v)
{
    const auto coord=[](double value,unsigned count,SkyTextureWrap wrap) {
        int index=static_cast<int>(std::floor(value*count)),n=static_cast<int>(count);
        if(wrap==SkyTextureWrap::Clamp) return std::max(0,std::min(n-1,index));
        if(wrap==SkyTextureWrap::Mirror) { index=(index%(2*n)+2*n)%(2*n); return index<n?index:2*n-1-index; }
        return (index%n+n)%n;
    };
    V4 p{}; std::memcpy(p.data(),noise.mips[0].bytes.data()+(coord(v,128,noise.v)*128+coord(u,128,noise.u))*16,16);
    return {{p[0],p[1],p[2],p[3]}};
}
Plane oracle(const Plane& src,const BloomParameters& params,const SdrToneMapConfig& tone,const SkyTextureSnapshot* noise)
{
    const auto glowSize=params.glowExtent(); Plane output(glowSize.width,glowSize.height);
    if(!params.iterations) return output;
    Plane sdr(src.width,src.height);
    for(unsigned y=0;y<src.height;++y) for(unsigned x=0;x<src.width;++x)
    {
        auto p=transferred(src.at(x,y),tone); for(auto& c:p) c=halfStored(c); sdr.at(x,y)=p;
    }
    for(unsigned y=0;y<output.height;++y) for(unsigned x=0;x<output.width;++x)
    {
        const double u=(x+.5)/output.width,v=(y+.5)/output.height; auto p=filtered(sdr,u,v);
        double lum=0,warm=0;
        for(unsigned c=0;c<3;++c) { lum+=p[c]*params.lumWeights[c]; warm=std::max(warm,p[c]*params.warmthWeights[c]); }
        const double a=std::max(p[3],((1-params.warmthAmount)*smooth(lum)+params.warmthAmount*smooth(warm))*params.maxExtractAlpha);
        if(params.noise)
        {
            const auto n=noiseAt(*noise,u*output.width/128.,(1-v)*output.height/128.);
            for(unsigned c=0;c<3;++c) p[c]=std::max(0.,p[c]+n[c]/64);
        }
        for(unsigned c=0;c<3;++c) p[c]*=a; p[3]=a*a; output.at(x,y)=stored(p,params.hdr);
    }
    constexpr double weights[]={.25,.5,.8,1.,1.,.8,.5,.25};
    const unsigned resolution=std::min(1024u,1u<<params.resolutionPow);
    const double delta=params.width/resolution*(params.resolutionPow<9?.5:1);
    for(int pass=0;pass<params.iterations*2;++pass)
    {
        Plane next(output.width,output.height);
        for(unsigned y=0;y<output.height;++y) for(unsigned x=0;x<output.width;++x)
        {
            const double u=(x+.5)/output.width,v=(y+.5)/output.height; Pixel p{};
            for(unsigned k=0;k<8;++k)
            {
                const auto tap=filtered(output,u+(pass%2?0:delta*(k-3.5)),v+(pass%2?delta*(k-3.5):0));
                for(unsigned c=0;c<4;++c) p[c]+=weights[k]*tap[c];
            }
            for(unsigned c=0;c<3;++c) p[c]=std::max(0.,p[c]*params.strength);
            p[3]=std::max(0.,p[3]); next.at(x,y)=stored(p,params.hdr);
        }
        output=std::move(next);
    }
    return output;
}
struct Result { Plane bloom; Image source; std::array<V4,extent*extent> presentation{}; };
Result draw(ID3D12Device* device,ID3D12CommandQueue* queue,const Plane& sourceImage,BloomParameters params,
    SdrToneMapConfig tone, bool present=false)
{
    auto noise=noiseImage(); BloomSceneRecorder recorder; std::string diagnostic;
    const auto hr=recorder.create(device,801,{extent,extent},params,tone,params.noise?&noise:nullptr,&diagnostic);
    if(FAILED(hr)) std::cerr<<"bloom create 0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&recorder.ready()&&!recorder.recorded()&&recorder.matchesDevice(device),"native bloom owner creation");
    noise={}; // Texture data must be owned before first upload record.
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native bloom commands");
    target.clear(commands.list(),{{0,0,0,0}},true);
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
    {
        const auto& p=sourceImage.at(x,y); const V4 value{{float(p[0]),float(p[1]),float(p[2]),float(p[3])}};
        const D3D12_RECT rect={LONG(x),LONG(y),LONG(x+1),LONG(y+1)};
        commands.list()->ClearRenderTargetView(target.rtv->GetCPUDescriptorHandleForHeapStart(),value.data(),1,&rect);
    }
    require(FAILED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent+1,extent))&&!recorder.recorded(),"bloom invalid extent leaves corrected record available");
    require(FAILED(recorder.record(commands.list(),target.color.Get(),target.color.Get(),extent,extent))&&!recorder.recorded(),"bloom source/depth alias rejects before writes");
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent))&&recorder.recorded(),"native bloom records exactly once");
    require(FAILED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"bloom generation cannot replay");
    target.forReadback(commands.list()); CloudReadback rgb,depth,bloom;
    require(SUCCEEDED(rgb.create(device,target.color.Get(),extent,extent))&&SUCCEEDED(rgb.record(commands.list(),target.color.Get()))&&
        SUCCEEDED(depth.create(device,target.depth.Get(),extent,extent))&&SUCCEEDED(depth.record(commands.list(),target.depth.Get())),"bloom source/depth readback");
    auto* bloomTexture=recorder.finalBloom(); const auto glowExtent=params.glowExtent();
    if(params.enabled)
    {
        require(bloomTexture&&bloomTexture->GetDesc().Format==(params.hdr?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM),"captured native glow format");
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={bloomTexture,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE};
        commands.list()->ResourceBarrier(1,&barrier);
        require(SUCCEEDED(bloom.create(device,bloomTexture,glowExtent.width,glowExtent.height))&&SUCCEEDED(bloom.record(commands.list(),bloomTexture)),"native bloom image readback");
        std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter); commands.list()->ResourceBarrier(1,&barrier);
    }
    else require(bloomTexture==nullptr,"disabled bloom allocates no result image");
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"native bloom authoritative fence");
    Result result;
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
    {
        require(SUCCEEDED(rgb.copyRgbaPixel(x,y,result.source.pixels[y*extent+x]))&&SUCCEEDED(depth.copyR32fPixel(x,y,result.source.depth[y*extent+x])),"source/depth image decode");
        for(unsigned c=0;c<4;++c) close(result.source.pixel(x,y)[c],float(sourceImage.at(x,y)[c]),"bloom preserves every native HDR lane",0);
        close(result.source.depth[y*extent+x],x<extent/2?.2f:1.f,"bloom preserves every native depth sample",0);
    }
    if(params.enabled)
    {
        result.bloom=Plane(glowExtent.width,glowExtent.height);
        for(unsigned y=0;y<glowExtent.height;++y) for(unsigned x=0;x<glowExtent.width;++x)
        {
            V4 pixel{}; require(SUCCEEDED(bloom.copyRgbaPixel(x,y,pixel)),"bloom pixel decode");
            for(unsigned c=0;c<4;++c) result.bloom.at(x,y)[c]=pixel[c];
        }
    }
    if(present)
    {
        SdrPresentConsumer consumer; require(SUCCEEDED(consumer.create(device,{extent,extent},tone)),"native SDR consumer owner");
        require(consumer.record(target.color.Get(),nullptr,target.color.Get())==E_INVALIDARG&&consumer.commands()==nullptr,
            "SDR consumer rejects aliased source/bloom before commands and allows corrected retry");
        require(SUCCEEDED(consumer.record(target.color.Get(),nullptr,bloomTexture)),"native SDR consumer after-tone bloom");
        ID3D12CommandList* lists[]={consumer.commands()}; queue->ExecuteCommandLists(1,lists);
        CloudCommandContext presentRead; require(SUCCEEDED(presentRead.create(device,queue))&&SUCCEEDED(presentRead.begin()),"present readback list");
        CloudReadback read; require(SUCCEEDED(read.create(device,consumer.target(),extent,extent))&&SUCCEEDED(read.record(presentRead.list(),consumer.target())),"present result readback");
        require(SUCCEEDED(presentRead.submit())&&SUCCEEDED(presentRead.wait(30000)),"presentation consumer final fence before owners release");
        for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
            require(SUCCEEDED(read.copyRgbaPixel(x,y,result.presentation[y*extent+x])),"present pixel");
    }
    return result;
}
void compare(const Plane& actual,const Plane& expected,double tolerance)
{
    require(actual.width==expected.width&&actual.height==expected.height,"oracle result extent");
    for(std::size_t i=0;i<actual.pixels.size();++i) for(unsigned c=0;c<4;++c)
    {
        // With fixed subtexel addressing and round-to-zero half stores in
        // the oracle, allow one endpoint half ULP for each of the fixture's
        // four blur stores when float32 shader math crosses a truncation.
        // This scales with representable precision, including near zero.
        const double magnitude=std::abs(expected.pixels[i][c]);
        const double halfUlp=magnitude==0?std::exp2(-24.):
            std::exp2(std::max(-24.,std::floor(std::log2(magnitude))-10));
        const double allowed=std::max(tolerance,4*halfUlp);
        if(std::abs(actual.pixels[i][c]-expected.pixels[i][c])>allowed)
            std::cerr<<"at="<<i%actual.width<<","<<i/actual.width<<" channel="<<c<<std::endl;
        close(float(actual.pixels[i][c]),float(expected.pixels[i][c]),"independent bloom full-image scalar oracle",float(allowed));
    }
}
void stockKernel(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    BloomParameters params; params.noise=false; params.resolutionPow=5; params.iterations=2; params.strength=.73f;
    SdrToneMapConfig tone; tone.transfer=SdrTransfer::CapturedLegacySky;
    for(bool pattern:{false,true}) for(bool hdr:{false,true})
    {
        params.hdr=hdr; params.strength=hdr?.73f:.325f;
        const auto src=source(pattern); const auto image=draw(device,queue,src,params,tone);
        // UNORM blending/filtering can differ from the scalar oracle by one
        // byte per store. Stock's growing kernel amplifies earlier stores;
        // bound the error through all stages rather than assuming sum one.
        double unormError=1./255;
        for(int pass=0;pass<params.iterations*2;++pass)
            unormError=unormError*(5.1*params.strength)+1./255;
        compare(image.bloom,oracle(src,params,tone,nullptr),hdr?.0025:unormError);
    }
    params.hdr=true; params.resolutionPow=9; params.iterations=1; params.width=0; params.strength=1;
    auto src=source(false); compare(draw(device,queue,src,params,tone).bloom,oracle(src,params,tone,nullptr),.001);
    params.resolutionPow=10; params.width=1.3f;
    src=source(true); compare(draw(device,queue,src,params,tone).bloom,oracle(src,params,tone,nullptr),.003);
    params.resolutionPow=3; params.width=0; params.iterations=2; params.strength=1.3f;
    src=source(false); for(auto& p:src.pixels) p={{half(.8),half(.6),half(.4),half(1.75)}};
    compare(draw(device,queue,src,params,tone).bloom,oracle(src,params,tone,nullptr),.02);
    std::cout<<"[PASS] Bloom full-image stock oracle: SRC_ALPHA/ONE extraction (RGB*A, A*A), original Firestorm eight fractional taps, clamp sampling, horizontal/vertical order, per-pass strength, resolution clamp/delta and native HDR16F versus UNORM8"<<std::endl;
}
void defaultModerateGlow(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    BloomParameters params; params.noise=false;
    SdrToneMapConfig tone; tone.transfer=SdrTransfer::CapturedLegacySky;
    auto src=source(false); for(auto& p:src.pixels) p={{1,1,1,half(26./255)}};
    const auto result=draw(device,queue,src,params,tone);
    compare(result.bloom,oracle(src,params,tone,nullptr),.004);
    int normalizedByte=26,stockByte=26;
    for(unsigned pass=0;pass<4;++pass)
    {
        normalizedByte=static_cast<int>(std::nearbyint(normalizedByte*.325));
        stockByte=std::min(255,static_cast<int>(std::nearbyint(stockByte*5.1*.325)));
    }
    require(normalizedByte==0&&stockByte==196,"independent byte oracle isolates normalized-kernel default glow loss");
    for(const auto& pixel:result.bloom.pixels)
        close(float(pixel[0]),196.f/255,"stock default four-pass moderate glow survives RGBA8",.004f);
    std::cout<<"[PASS] Default RGBA8 moderate glow survives original Firestorm kernel: 26 -> 43 -> 71 -> 118 -> 196 bytes; broken normalized kernel ends at zero"<<std::endl;
}
void transferAndExtraction(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    BloomParameters params; params.noise=false; params.hdr=true; params.resolutionPow=3;
    params.width=0; params.iterations=1; params.strength=.9f;
    auto src=source(false); for(auto& p:src.pixels) p={{half(1.7),half(.6),half(.13),half(.8)}};
    for(unsigned mode=0;mode<5;++mode)
    {
        SdrToneMapConfig tone; tone.transfer=static_cast<SdrTransfer>(mode); tone.legacyGamma=1.7f;
        const auto result=draw(device,queue,src,params,tone,true); const auto expected=oracle(src,params,tone,nullptr);
        compare(result.bloom,expected,.0025);
        const auto display=transferred(src.at(0,0),tone); const auto blur=expected.at(256,4);
        for(const auto& pixel:result.presentation)
        {
            for(unsigned c=0;c<3;++c) close(pixel[c],float(std::nearbyint(bound(display[c]+blur[c])*255)/255),"native bloom is added after tone/gamma transfer before final UNORM clipping",.004f);
            close(pixel[3],1,"native SDR presentation alpha remains one",0);
        }
    }
    SdrToneMapConfig tone; tone.transfer=SdrTransfer::CapturedLegacySky;
    src=source(false); for(auto& p:src.pixels) p={{1,1,1,0}};
    params.lumWeights={{9999.5f,0,0}}; params.warmthWeights={{10000,0,0}};
    params.maxExtractAlpha=.8f; params.warmthAmount=.25f;
    compare(draw(device,queue,src,params,tone).bloom,oracle(src,params,tone,nullptr),.002);
    params.lumWeights={{1,0,0}}; params.warmthWeights={{1,.5f,.7f}};
    compare(draw(device,queue,src,params,tone).bloom,oracle(src,params,tone,nullptr),0);
    std::cout<<"[PASS] Bloom five independent SDR transfers and after-tone presentation combine; exact stock 9999 threshold, smoothstep luminance/warmth mixture, maxExtractAlpha and zero-alpha suppression"<<std::endl;
}
void noiseAndDisabled(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    BloomParameters params; params.noise=true; params.hdr=true; params.resolutionPow=5;
    params.width=0; params.iterations=1; params.strength=1;
    const auto src=source(false); const auto noise=noiseImage(); SdrToneMapConfig tone; tone.transfer=SdrTransfer::CapturedLegacySky;
    compare(draw(device,queue,src,params,tone).bloom,oracle(src,params,tone,&noise),.0015);
    params.noise=false; params.iterations=0;
    compare(draw(device,queue,src,params,tone).bloom,oracle(src,params,tone,nullptr),0);
    params.enabled=false; const auto disabled=draw(device,queue,src,params,tone);
    require(disabled.bloom.pixels.empty(),"disabled native bloom result absent");
    std::cout<<"[PASS] Bloom owns signed point noise before caller destruction, GL row orientation and 1/64 dither, zero-iteration/disabled paths, native source/depth preservation"<<std::endl;
}
void admission(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    BloomParameters p; p.noise=false; BloomSceneRecorder recorder;
    require(FAILED(recorder.create(device,0,{extent,extent},p))&&!recorder.ready(),"zero frame bloom admission");
    p.iterations=-1; require(FAILED(recorder.create(device,801,{extent,extent},p))&&!recorder.ready(),"negative iteration admission");
    p.iterations=1; p.width=std::numeric_limits<float>::quiet_NaN();
    require(FAILED(recorder.create(device,801,{extent,extent},p))&&!recorder.ready(),"nonfinite kernel settings admission");
    p.width=1; p.noise=true;
    require(FAILED(recorder.create(device,801,{extent,extent},p))&&!recorder.ready(),"actual noise requires owned image");
    auto noise=noiseImage(); V4 invalid{{2,0,0,0}}; std::memcpy(noise.mips[0].bytes.data(),invalid.data(),16);
    require(FAILED(recorder.create(device,801,{extent,extent},p,{},&noise))&&!recorder.ready(),"outside signed-unit noise admission");
    p.noise=false; p.hdr=true; p.strength=1.3f; p.iterations=3;
    require(std::pow(double(p.strength),6)<32768&&std::pow(5.1*double(p.strength),6)>32768,
        "HDR limit regression distinguishes stock kernel gain from normalized gain");
    require(FAILED(recorder.create(device,801,{extent,extent},p))&&!recorder.ready(),
        "stock kernel cumulative HDR gain overflow rejected before allocation");
    p.iterations=2; require(p.valid(),"stock HDR above-one finite gain remains supported");
    p.iterations=4;
    for(float strength:{0.f,.325f})
    {
        p.strength=strength;
        require(FAILED(recorder.create(device,801,{extent,extent},p))&&!recorder.ready(),
            "stock alpha kernel gain rejects half overflow even when RGB strength is zero or default");
    }
    p.hdr=false; p.strength=.325f; p.iterations=1;
    p.noise=false;
    require(SUCCEEDED(recorder.create(device,801,{extent,extent},p))&&recorder.ready(),"corrected bloom create remains available after invalid admission");
    require(FAILED(recorder.create(device,801,{extent,extent},p)),"successful bloom owner cannot be overwritten");
    Com<IDXGIFactory4> factory; Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))&&SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&
        SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"distinct device admission control");
    Target target,foreignTarget; target.create(device); foreignTarget.create(foreign.Get());
    SdrPresentConsumer consumer; require(SUCCEEDED(consumer.create(device,{extent,extent})),"foreign bloom SDR consumer");
    require(consumer.record(target.color.Get(),nullptr,foreignTarget.color.Get())==E_INVALIDARG&&consumer.commands()==nullptr,
        "SDR bloom from foreign device rejects before opening commands");
    require(consumer.record(foreignTarget.color.Get())==E_INVALIDARG&&consumer.commands()==nullptr,
        "foreign SDR scene source rejects before commands");
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"foreign resource record control");
    require(recorder.record(commands.list(),foreignTarget.color.Get(),target.depth.Get(),extent,extent)==E_INVALIDARG&&!recorder.recorded(),
        "foreign bloom scene source rejects before transition");
    require(recorder.record(commands.list(),target.color.Get(),foreignTarget.depth.Get(),extent,extent)==E_INVALIDARG&&!recorder.recorded(),
        "foreign bloom depth rejects before transition");
    require(!recorder.matchesDevice(foreign.Get())&&!recorder.matchesDevice(nullptr)&&recorder.matchesDevice(device),
        "bloom canonical device identity");
    std::cout<<"[PASS] Bloom strict frame/settings/noise/canonical-device/SDR-alias admission and corrected create/record retry"<<std::endl;
}
}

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
    bloom_test::admission(device.Get(),queue.Get()); bloom_test::stockKernel(device.Get(),queue.Get());
    bloom_test::defaultModerateGlow(device.Get(),queue.Get());
    bloom_test::transferAndExtraction(device.Get(),queue.Get()); bloom_test::noiseAndDisabled(device.Get(),queue.Get());
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i)
    {
        SIZE_T size=0; messages->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(messages->GetMessage(i,message,&size)),"debug read");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"D3D12 debug error/corruption"); }
    }
    std::cout<<"[PASS] Native bloom hardware D3D12 debug layer: no errors/corruption"<<std::endl;
}
