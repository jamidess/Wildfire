// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Main sun/contact visibility -> actual light-map target storage -> two
// unchanged stock blurLight mains. GL observations never seed native inputs.
#pragma push_macro("main")
#undef main
#define main directionalFilterUnusedContactMain
#include "firedodo_native_directional_contact_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_directional_shadow_filter_parameters.h"

namespace directional_filter_test
{
using namespace firedodo_native;
namespace base=directional_contact_test;
namespace body=base::body;
namespace gl=base::gl;
using Matrix=base::Matrix; using Image=base::Image; using Pixel=base::Pixel;
using V2=std::array<double,2>; using V3=std::array<double,3>;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned width=base::width,height=base::height,pixels=base::pixels;
constexpr Id frameNumber=base::frameNumber;
constexpr auto readState=base::readState;
static unsigned cpuChecks=0,imageSets=0,phaseChecks=0,stores=0,admissionChecks=0,heldPairs=0;
static unsigned greenControls=0,skipControls=0,axisControls=0,swapControls=0,jitterControls=0,depthControls=0,guardControls=0;
static double maximumSamplerInterval=0,maximumCrossApiDifference=0;
static unsigned varyingDifferencePixels=0,checkerDifferencePixels=0;
static double maximumVaryingDifference=0,maximumCheckerDifference=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
static double clamp(double x) { return (std::max)(0.,(std::min)(x,1.)); }
static double arithmetic(double x) { return 512*double(std::numeric_limits<float>::epsilon())*(std::max)(1.,std::abs(x)); }
static double halfUlp(double x) { x=std::abs(x); if(x<std::ldexp(1.,-14)) return std::ldexp(1.,-24); int e=0; std::frexp(x,&e); return std::ldexp(1.,e-11); }
static double storageBound(double x,bool halfStore) { return (halfStore?halfUlp(x):.5/255.)+arithmetic(x); }
static bool halfMember(double x) { if(!std::isfinite(x)||std::abs(x)>65504) return false; const double steps=x/halfUlp(x); return steps==std::round(steps); }
static bool byteMember(double x) { return std::isfinite(x)&&x>=0&&x<=1&&std::abs(x-std::round(x*255)/255)<=2*double(std::numeric_limits<float>::epsilon()); }
static bool glUnormAccepted(double actual,double shaderFloat)
{
    if(!std::isfinite(actual)||!std::isfinite(shaderFloat)||actual<0||actual>1) return false;
    const double units=clamp(shaderFloat)*255; const auto byte=static_cast<int>(std::lround(actual*255));
    return (byte==static_cast<int>(std::floor(units))||byte==static_cast<int>(std::ceil(units)))&&std::abs(actual-double(byte)/255)<=2*double(std::numeric_limits<float>::epsilon());
}
static bool nativeRawUnormAccepted(double actual,double shaderFloat)
{
    const auto byte=static_cast<int>(std::lround(actual*255));
    return std::isfinite(actual)&&actual>=0&&actual<=1&&std::abs(double(byte)-clamp(shaderFloat)*255)<=double(D3D12_FLOAT32_TO_INTEGER_TOLERANCE_IN_ULP)&&std::abs(actual-double(byte)/255)<=2*double(std::numeric_limits<float>::epsilon());
}
static DirectionalShadowFilterParameters parameters(const base::Fixture& fixture,unsigned kind)
{
    DirectionalShadowFilterParameters p; p.frame=frameNumber; p.extent={width,height}; p.blurEnabled=kind<4; p.lightMapHdr=(kind&1)==0;
    for(unsigned phase=0;phase<2;++phase) {
        auto& b=p.blur[phase]; b.frame=frameNumber; b.extent={width,height}; b.inverseProjection=base::nativeInverse(fixture.contact.inverseProjection);
        b.delta={{phase?0.f:1.f,phase?1.f:0.f}}; b.distFactor=phase?3.71f:2.43f; b.kernScale=phase?1.87f:1.37f;
        b.kernel={{{{.43f,.071f,0}},{{.24f,.59f,.71f}},{{.11f,.031f,1.83f}},{{.037f,.29f,3.27f}}}};
        if(phase) { b.kernel[0][0]=.61f; b.kernel[1][0]=.19f; b.kernel[2][0]=.083f; b.kernel[3][0]=.021f; }
        b.depthLinear=kind==2?phase==0:(kind==3?phase==1:false);
        b.depthWrapU=phase?SkyTextureWrap::Mirror:SkyTextureWrap::Repeat; b.depthWrapV=phase?SkyTextureWrap::Repeat:SkyTextureWrap::Clamp;
        b.lightWrapU=phase?SkyTextureWrap::Clamp:SkyTextureWrap::Mirror; b.lightWrapV=phase?SkyTextureWrap::Repeat:SkyTextureWrap::Clamp;
    }
    return p;
}
static base::Fixture fixture()
{
    auto f=base::fixture();
    for(auto& owner:f.owners) for(auto& vertex:owner.vertices) vertex.normal={{0,0,1}};
    // The nearer head occupies a finite horizontal silhouette, so both blur
    // axes, checkerboard jitter and the discontinuity guard are observable.
    for(auto& vertex:f.owners[1].vertices) vertex.position[0]=vertex.position[0]<0?-.1f:.1f;
    return f;
}
static void cpu()
{
    const auto f=fixture(); const auto p=parameters(f,0); check(p.validFor(frameNumber,{width,height}),"main directional red-filter packet has two actual camera/phase/sampler/kernel generations");
    auto redOnly=p; for(auto& b:redOnly.blur) for(auto& k:b.kernel) k[1]=0;
    check(redOnly.valid(),"red-only directional filter does not require AO green weights");
    for(unsigned kind=0;kind<12;++kind) {
        auto bad=p;
        if(kind==0) ++bad.frame;
        else if(kind==1) ++bad.extent.height;
        else if(kind==2) ++bad.blur[0].frame;
        else if(kind==3) ++bad.blur[1].extent.width;
        else if(kind==4) bad.blur[0].delta={{0,1}};
        else if(kind==5) bad.blur[1].delta={{1,0}};
        else if(kind==6) bad.blur[0].kernel[0][0]=0;
        else if(kind==7) bad.blur[1].kernel[1][0]=-.1f;
        else if(kind==8) bad.blur[0].kernScale=std::numeric_limits<float>::quiet_NaN();
        else if(kind==9) bad.blur[1].inverseProjection.fill(0);
        else if(kind==10) bad.blur[0].depthWrapU=static_cast<SkyTextureWrap>(99);
        else bad.blur[1].lightWrapV=static_cast<SkyTextureWrap>(99);
        check(!bad.validFor(frameNumber,{width,height})&&p.validFor(frameNumber,{width,height}),"wrong phase/frame/extent/active-red kernel/camera/sampler rejects atomically");
    }
    for(bool hdr:{false,true}) { auto off=p; off.blurEnabled=false; off.lightMapHdr=hdr; check(off.valid(),"disabled blur retains actual raw final target quantization mode"); }
    std::cout<<"[PASS] Main directional filter CPU="<<cpuChecks<<" nativeDevices=0 GLContexts=0"<<std::endl;
}
struct Range { double lo=0,hi=0; };
static Range span(double a,double b) { return {(std::min)(a,b),(std::max)(a,b)}; }
static Range square(Range a) { return {a.lo<=0&&a.hi>=0?0:(std::min)(a.lo*a.lo,a.hi*a.hi),(std::max)(a.lo*a.lo,a.hi*a.hi)}; }
static unsigned address(int x,unsigned addressExtent,SkyTextureWrap wrap)
{
    if(wrap==SkyTextureWrap::Clamp) return static_cast<unsigned>((std::max)(0,(std::min)(x,int(addressExtent)-1)));
    const int period=wrap==SkyTextureWrap::Repeat?int(addressExtent):2*int(addressExtent); x%=period; if(x<0) x+=period;
    if(wrap==SkyTextureWrap::Mirror&&x>=int(addressExtent)) x=period-1-x; return static_cast<unsigned>(x);
}
static unsigned point(V2 uv,SkyTextureWrap u,SkyTextureWrap v)
{ return (height-1-address(static_cast<int>(std::floor(uv[1]*height)),height,v))*width+address(static_cast<int>(std::floor(uv[0]*width)),width,u); }
static Pixel nativeCoordinates(unsigned at)
{
    const float x=(float(at%width)+.5f)/float(width),y=1-(float(at/width)+.5f)/float(height);
    const float px=x*float(width),py=y*float(height); float checker=.5f*(px+py); checker-=std::floor(checker); checker*=2;
    return {{x,y,checker,0}};
}
static double linearDepth(const Image& image,V2 uv,SkyTextureWrap u,SkyTextureWrap v)
{
    const double sx=uv[0]*width-.5,sy=uv[1]*height-.5; const int x=static_cast<int>(std::floor(sx)),y=static_cast<int>(std::floor(sy)); const double a=sx-x,b=sy-y;
    const auto depth=[&](int px,int py) { return double(image.depth[(height-1-address(py,height,v))*width+address(px,width,u)]); };
    return (depth(x,y)*(1-a)+depth(x+1,y)*a)*(1-b)+(depth(x,y+1)*(1-a)+depth(x+1,y+1)*a)*b;
}
static Range depthRange(const Image& image,V2 uv,const AmbientOcclusionBlurParameters& p)
{
    if(!p.depthLinear) { const double d=image.depth[point(uv,p.depthWrapU,p.depthWrapV)]; return {d,d}; }
    const double sx=uv[0]*width-.5,sy=uv[1]*height-.5;
    if(sx==std::floor(sx)&&sy==std::floor(sy)) { const double d=linearDepth(image,uv,p.depthWrapU,p.depthWrapV); return {d,d}; }
    // Same bounded fixture hypothesis as existing AO/projector proofs: local
    // one-subtexel coefficient interval, independently checked against actual
    // full GL output. This is not a blanket OpenGL precision guarantee.
    constexpr double step=1./double(1u<<D3D12_SUBTEXEL_FRACTIONAL_BIT_COUNT);
    const auto choices=[&](double x) { std::vector<double> c{x-step,x+step}; const double edge=std::ceil(x-step); if(edge<=x+step) c.push_back(edge); return c; };
    Range result{1,0}; for(double x:choices(sx)) for(double y:choices(sy)) { const double d=linearDepth(image,{{(x+.5)/width,(y+.5)/height}},p.depthWrapU,p.depthWrapV); result.lo=(std::min)(result.lo,d); result.hi=(std::max)(result.hi,d); }
    return result;
}
static V3 position(V2 uv,const Matrix& inverse,double depth)
{
    const std::array<double,4> ndc{{uv[0]*2-1,uv[1]*2-1,depth,1}}; std::array<double,4> eye{};
    for(unsigned c=0;c<4;++c) for(unsigned r=0;r<4;++r) eye[c]+=ndc[r]*inverse[r*4+c];
    require(std::isfinite(eye[3])&&eye[3]!=0,"independent directional blur reconstruction has finite nonzero W"); return {{eye[0]/eye[3],eye[1]/eye[3],eye[2]/eye[3]}};
}
static V3 normal(const Image& image,unsigned at)
{
    const double x=image.normal[at][0]*4-2,y=image.normal[at][1]*4-2,g=std::sqrt((std::max)(0.,1-(x*x+y*y)*.25)); return {{x*g,y*g,1-(x*x+y*y)*.5}};
}
static double dot(V3 a,V3 b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
static Range blurReference(const Image& image,const AmbientOcclusionBlurParameters& p,const std::vector<float>& source,unsigned at,const Pixel& actualCoordinates,bool green=false,bool noJitter=false,bool noGuard=false)
{
    const V2 uv{{actualCoordinates[0],actualCoordinates[1]}}; const auto N=normal(image,point(uv,SkyTextureWrap::Clamp,SkyTextureWrap::Clamp)); const auto centerDepth=depthRange(image,uv,p); const auto P=position(uv,p.inverseProjection,(centerDepth.lo+centerDepth.hi)*.5);
    V2 delta{{p.kernScale*p.delta[0]/(1+N[0]*N[0]),p.kernScale*p.delta[1]/(1+N[1]*N[1])}}; for(auto& x:delta) x/=(std::max)(-P[2]*p.distFactor,1.);
    // The exact rational pixel centre is NOT the actual GL varying on a
    // nonsquare/non-power-of-two viewport. Observe the original vertex
    // varying and checker input, rather than hiding a floor-branch change
    // inside an arbitrary blur tolerance. Native uses its actual documented
    // SV_Position -> float divide/remultiply sequence independently.
    V2 origin{{double(float(actualCoordinates[0]*float(width))),double(float(actualCoordinates[1]*float(height)))}}; const double jitter=actualCoordinates[2];
    if(!noJitter) for(unsigned c=0;c<2;++c) origin[c]+=(jitter-.5)*p.kernel[1][2]*delta[c]*.5;
    std::array<std::array<double,3>,7> kernel{}; for(unsigned k=0;k<4;++k) for(unsigned c=0;c<3;++c) kernel[k*2][c]=p.kernel[k][c];
    for(unsigned k=1;k<7;k+=2) for(unsigned c=0;c<3;++c) kernel[k][c]=(kernel[k-1][c]+kernel[k+1][c])*.5;
    const unsigned component=green?1u:0u; double sum=source[at]*kernel[0][component],weight=kernel[0][component]; std::vector<std::pair<double,double>> optional;
    const double tolerance=P[2]*P[2]*.00005;
    for(unsigned sign=0;sign<2;++sign) for(unsigned k=1;k<7;++k) {
        const V2 sample{{(origin[0]+kernel[k][2]*delta[0]*2*(sign?-1:1))/width,(origin[1]+kernel[k][2]*delta[1]*2*(sign?-1:1))/height}};
        const auto d=depthRange(image,sample,p); const auto a=position(sample,p.inverseProjection,d.lo),b=position(sample,p.inverseProjection,d.hi);
        const auto plane=span(dot(N,{{a[0]-P[0],a[1]-P[1],a[2]-P[2]}}),dot(N,{{b[0]-P[0],b[1]-P[1],b[2]-P[2]}})); const auto plane2=square(plane);
        const double value=source[point(sample,p.lightWrapU,p.lightWrapV)],w=kernel[k][component];
        if(noGuard||plane2.hi<=tolerance) { sum+=value*w; weight+=w; }
        else if(plane2.lo<=tolerance) optional.emplace_back(value,w);
    }
    std::sort(optional.begin(),optional.end()); double lowSum=sum,lowWeight=weight,highSum=sum,highWeight=weight;
    for(const auto& x:optional) if(x.first<lowSum/lowWeight) { lowSum+=x.first*x.second; lowWeight+=x.second; }
    for(auto x=optional.rbegin();x!=optional.rend();++x) if(x->first>highSum/highWeight) { highSum+=x->first*x->second; highWeight+=x->second; }
    return {(std::max)(0.,lowSum/lowWeight),(std::max)(0.,highSum/highWeight)};
}
static void within(double actual,Range expected,const char* label,unsigned at,unsigned phase,double store=0)
{
    const double e=arithmetic((std::max)(std::abs(expected.lo),std::abs(expected.hi)))+store;
    if(!std::isfinite(actual)||actual<expected.lo-e||actual>expected.hi+e) { std::cerr<<label<<" phase="<<phase<<" x="<<at%width<<" y="<<at/width<<" actual="<<actual<<" localInterval="<<expected.lo<<","<<expected.hi<<" arithmeticPlusStore="<<e<<std::endl; require(false,label); }
    maximumSamplerInterval=(std::max)(maximumSamplerInterval,expected.hi-expected.lo);
}
enum class Control { None,NoJitter,NoGuard };
struct GlResult
{
    std::vector<float> rawFloat,rawStored;
    std::array<std::vector<float>,2> floating,stored;
    std::array<std::vector<Pixel>,2> coordinates;
};
struct Stock
{
    body::Stock& owner; base::SunOracle sun; GLuint program=0,fbo=0,floatTarget=0,coordinateTarget=0; std::array<GLuint,2> targets{};
    explicit Stock(body::Stock& s,Control control=Control::None):owner(s),sun(s)
    {
        auto& api=owner.api; program=api.glCreateProgram(); const auto macros=owner.prefixSimple();
        owner.attach(program,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile("class1/deferred/blurLightV.glsl"));
        for(const char* file:{"class1/deferred/globalF.glsl","class1/deferred/deferredUtil.glsl","class1/environment/srgbF.glsl"}) owner.attach(program,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(file));
        auto source=alpha_ssr_test::sourceFile("class1/deferred/blurLightF.glsl");
        const auto replaceAll=[&](const std::string& before,const std::string& after) { unsigned replacements=0; std::size_t at=0; while((at=source.find(before,at))!=std::string::npos) { source.replace(at,before.size(),after); at+=after.size(); ++replacements; } require(replacements>0,"separate blur negative oracle locates actual source statement"); };
        if(control==Control::NoJitter) replaceAll("tc += ( (tc_mod - 0.5) * kern[1].z * dlt * 0.5 );","tc += vec2(0.0);");
        if(control==Control::NoGuard) replaceAll("if (d*d <= pointplanedist_tolerance_pow2)","if (true)");
        owner.attach(program,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n#define main blurSourceMain\n"+source+R"(
#undef main
out vec4 oracleCoordinates;
void main() {
    blurSourceMain();
    vec2 pixel=vary_fragcoord*screen_res;
    float checker=.5*(pixel.x+pixel.y); checker-=floor(checker); checker*=2.;
    oracleCoordinates=vec4(vary_fragcoord,checker,0);
}
)"); owner.outputLocation(program,0,"frag_color"); owner.outputLocation(program,1,"oracleCoordinates"); owner.link(program,"unchanged complete stock blurLight main plus observational varying/checker output");
        api.glGenFramebuffers(1,&fbo); glGenTextures(2,targets.data()); glGenTextures(1,&floatTarget); glGenTextures(1,&coordinateTarget);
        for(auto texture:{targets[0],targets[1],floatTarget,coordinateTarget}) { glBindTexture(GL_TEXTURE_2D,texture); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,width,height,0,GL_RGBA,GL_FLOAT,nullptr); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST); }
    }
    static Matrix glInverse(const Matrix& native)
    {
        Matrix result{}; for(unsigned c=0;c<4;++c) { result[c]=native[c]; result[4+c]=native[4+c]; result[8+c]=native[8+c]*.5f; result[12+c]=native[12+c]+native[8+c]*.5f; } return result;
    }
    void sunStorage(GLint format)
    {
        owner.api.glBindFramebuffer(GL_FRAMEBUFFER,sun.fbo); glBindTexture(GL_TEXTURE_2D,sun.color); glTexImage2D(GL_TEXTURE_2D,0,format,width,height,0,GL_RGBA,GL_FLOAT,nullptr);
        require(owner.api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"full actual main sun target storage switches without changing source shader or geometry");
    }
    static GLint wrap(SkyTextureWrap x) { return x==SkyTextureWrap::Repeat?GL_REPEAT:(x==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE); }
    std::vector<float> read()
    {
        std::vector<Pixel> rgba(pixels); glReadPixels(0,0,width,height,GL_RGBA,GL_FLOAT,rgba.data()); std::vector<float> result(pixels);
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) result[y*width+x]=rgba[(height-1-y)*width+x][0]; return result;
    }
    std::vector<Pixel> readCoordinates()
    {
        std::vector<Pixel> bottom(pixels),result(pixels); glReadBuffer(GL_COLOR_ATTACHMENT1); glReadPixels(0,0,width,height,GL_RGBA,GL_FLOAT,bottom.data()); glReadBuffer(GL_COLOR_ATTACHMENT0);
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) result[y*width+x]=bottom[(height-1-y)*width+x]; return result;
    }
    void setup(const base::GlTargets& geometry,GLuint light,const AmbientOcclusionBlurParameters& p)
    {
        auto& api=owner.api; owner.program=program; api.glUseProgram(program); api.glBindVertexArray(sun.vao); api.glBindBuffer(GL_ARRAY_BUFFER,sun.vbo);
        const auto location=owner.attribute(program,"position"); require(location>=0,"actual blur vertex position is active"); owner.enable(static_cast<GLuint>(location)); owner.pointer(static_cast<GLuint>(location),3,GL_FLOAT,GL_FALSE,3*sizeof(float),nullptr);
        const auto inverse=glInverse(p.inverseProjection); owner.matrix(api.glGetUniformLocation(program,"inv_proj"),1,GL_FALSE,inverse.data());
        const std::array<float,2> filterExtent{{float(width),float(height)}}; owner.vec2(api.glGetUniformLocation(program,"screen_res"),1,filterExtent.data()); owner.vec2(api.glGetUniformLocation(program,"delta"),1,p.delta.data());
        owner.f("kern_scale",p.kernScale); owner.f("dist_factor",p.distFactor);
        for(unsigned k=0;k<4;++k) { const auto name="kern["+std::to_string(k)+"]"; owner.vec3(api.glGetUniformLocation(program,name.c_str()),1,p.kernel[k].data()); }
        const auto bind=[&](unsigned unit,GLuint texture,const char* name) { api.glActiveTexture(GL_TEXTURE0+unit); gl::entry<PFNGLBINDSAMPLERPROC>("glBindSampler")(unit,0); glBindTexture(GL_TEXTURE_2D,texture); api.glUniform1i(api.glGetUniformLocation(program,name),static_cast<GLint>(unit)); };
        bind(1,geometry.depth,"depthMap"); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,p.depthLinear?GL_LINEAR:GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,p.depthLinear?GL_LINEAR:GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(p.depthWrapU)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(p.depthWrapV));
        bind(2,geometry.colors[2],"normalMap"); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        bind(3,light,"lightMap"); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(p.lightWrapU)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(p.lightWrapV));
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glViewport(0,0,width,height); glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDrawBuffer(GL_COLOR_ATTACHMENT0);
    }
    void target(GLuint texture,GLint format)
    {
        auto& api=owner.api; api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,texture); glTexImage2D(GL_TEXTURE_2D,0,format,width,height,0,GL_RGBA,GL_FLOAT,nullptr);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0); api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT1,GL_TEXTURE_2D,coordinateTarget,0);
        const GLenum route[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1}; gl::entry<PFNGLDRAWBUFFERSPROC>("glDrawBuffers")(2,route);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"actual independent directional blur plus observational coordinate attachments");
    }
    GlResult draw(const base::GlTargets& geometry,const base::Fixture& f,const DirectionalShadowFilterParameters& p,bool dither=false,
        const base::GlTargets* alternateDepth=nullptr,bool swapPhases=false,bool wrongAxis=false,bool green=false)
    {
        if(dither) glEnable(GL_DITHER); else glDisable(GL_DITHER);
        GlResult result; sunStorage(GL_RGBA32F); result.rawFloat=sun.draw(geometry,f.shadow,f.contact);
        sunStorage(p.lightMapHdr?GL_RGBA16F:GL_RGBA8); result.rawStored=sun.draw(geometry,f.shadow,f.contact);
        if(!p.blurEnabled) { result.stored[0]=result.stored[1]=result.rawStored; result.floating[0]=result.floating[1]=result.rawFloat; return result; }
        for(unsigned phase=0;phase<2;++phase) {
            auto b=p.blur[swapPhases?1-phase:phase]; if(wrongAxis) std::swap(b.delta[0],b.delta[1]); if(green) for(auto& k:b.kernel) k[0]=k[1];
            const auto source=phase?targets[0]:sun.color; setup(alternateDepth?*alternateDepth:geometry,source,b);
            target(floatTarget,GL_RGBA32F); glDrawArrays(GL_TRIANGLES,0,3); result.floating[phase]=read(); result.coordinates[phase]=readCoordinates();
            target(targets[phase],phase==0||p.lightMapHdr?GL_RGBA16F:GL_RGBA8); glDrawArrays(GL_TRIANGLES,0,3); result.stored[phase]=read();
        }
        require(glGetError()==GL_NO_ERROR&&gl::errors==0,"full stock raw sun and both actual blur mains have no GL feedback or invalid sampler use"); return result;
    }
    ~Stock() { auto& api=owner.api; api.glUseProgram(0); api.glDeleteProgram(program); api.glDeleteFramebuffers(1,&fbo); glDeleteTextures(2,targets.data()); glDeleteTextures(1,&floatTarget); glDeleteTextures(1,&coordinateTarget); }
};
struct NativeResult
{
    std::unique_ptr<DirectionalShadowVisibilityFrame> owner;
    std::vector<float> rawFloat,rawStored,first,final;
};
struct ScalarRead
{
    Com<ID3D12Resource> buffer; D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* source)
    {
        require(source!=nullptr,"native filter scalar observer resource exists"); const auto desc=source->GetDesc(); format=desc.Format; UINT rows=0; UINT64 row=0,total=0;
        device->GetCopyableFootprints(&desc,0,1,0,&footprint,&rows,&row,&total); D3D12_RESOURCE_DESC bytes{}; bytes.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; bytes.Width=total;
        bytes.Height=bytes.DepthOrArraySize=bytes.MipLevels=1; bytes.SampleDesc.Count=1; bytes.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR; D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_READBACK;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&bytes,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&buffer))),"bounded native directional filter R8/R16/R32 diagnostic observer");
        opaque_geometry_detail::transition(list,source,readState,D3D12_RESOURCE_STATE_COPY_SOURCE); D3D12_TEXTURE_COPY_LOCATION from{},to{};
        from.pResource=source; from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; to.pResource=buffer.Get(); to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; to.PlacedFootprint=footprint;
        list->CopyTextureRegion(&to,0,0,0,&from,nullptr); opaque_geometry_detail::transition(list,source,D3D12_RESOURCE_STATE_COPY_SOURCE,readState);
    }
    std::vector<float> values() const
    {
        const unsigned char* mapped=nullptr; void* pointer=nullptr; require(SUCCEEDED(buffer->Map(0,nullptr,&pointer)),"retired scalar directional filter diagnostic map"); mapped=static_cast<const unsigned char*>(pointer); std::vector<float> result(pixels);
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
            const auto* row=mapped+footprint.Offset+y*footprint.Footprint.RowPitch; float value=0;
            if(format==DXGI_FORMAT_R8_UNORM) value=row[x]/255.f;
            else if(format==DXGI_FORMAT_R16_FLOAT) { std::uint16_t bits=0; std::memcpy(&bits,row+x*2,2); value=readbackDecodeHalf(bits); }
            else { require(format==DXGI_FORMAT_R32_FLOAT,"bounded filter observer only expected scalar target formats"); std::memcpy(&value,row+x*4,4); }
            result[y*width+x]=value;
        }
        buffer->Unmap(0,nullptr); return result;
    }
};
static NativeResult run(ID3D12Device* device,ID3D12CommandQueue* queue,base::NativeGeneration& generation,const base::Fixture& f,
    DirectionalShadowFilterParameters p,bool destroy=false)
{
    auto renderer=std::make_unique<DirectionalShadowRenderer>(); auto bank=base::emptyBank(f.shadow); std::string diagnostic;
    require(SUCCEEDED(renderer->create(device,bank)),"native directional filter owns actual native-generated same-frame map producer"); bank.clear();
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(renderer->record(commands.list())),"raw directional maps before same-list main visibility and filter");
    NativeResult result; result.owner=std::make_unique<DirectionalShadowVisibilityFrame>();
    require(SUCCEEDED(result.owner->record(device,commands.list(),*renderer,*generation.merged,&f.contact,&diagnostic)),"real whole opaque main contact visibility precedes two-pass filter");
    auto* raw=result.owner->rawResource(); require(raw&&result.owner->resource()==raw,"raw unfiltered R32 owner exists before native filter admission");
    const auto hr=result.owner->recordFilter(device,commands.list(),*generation.merged,p,&diagnostic); if(FAILED(hr)) std::cerr<<"native directional filter hr="<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&result.owner->resource()!=nullptr&&result.owner->rawResource()==raw,"filtered wrapper retains original raw generation and publishes exact new final visibility");
    require(result.owner->filterRawResource()->GetDesc().Format==(p.lightMapHdr?DXGI_FORMAT_R16_FLOAT:DXGI_FORMAT_R8_UNORM),"actual native raw light-map storage retains captured HDR/UNORM format");
    require((result.owner->firstBlurResource()!=nullptr)==p.blurEnabled&&result.owner->resource()->GetDesc().Format==DXGI_FORMAT_R32_FLOAT,"actual native first-half and finalR32 ABI match blur enabled mode");
    if(p.blurEnabled) require(result.owner->firstBlurResource()->GetDesc().Format==DXGI_FORMAT_R16_FLOAT,"horizontal blur is physically stored in its actual R16_FLOAT target");
    std::array<ScalarRead,4> reads; reads[0].record(device,commands.list(),raw); reads[1].record(device,commands.list(),result.owner->filterRawResource());
    if(p.blurEnabled) reads[2].record(device,commands.list(),result.owner->firstBlurResource()); reads[3].record(device,commands.list(),result.owner->resource());
    // Destroy/overwrite copied caller metadata before its commands execute.
    p={}; Com<ID3D12Fence> gate;
    if(destroy) { require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1)),"held native filter consumer gate"); renderer.reset(); generation.merged.reset(); generation.owners.clear(); }
    require(SUCCEEDED(commands.submit()),"native raw/quantize/horizontal/vertical filter submit once");
    if(destroy) { require(commands.ready()==E_PENDING,"sole production filter retains all raw/opaque/map predecessors before its held fence retires"); require(SUCCEEDED(gate->Signal(1)),"release native filter final consumer gate"); ++heldPairs; }
    require(SUCCEEDED(commands.wait(30000)),"decode native directional filter stages only after actual final fence");
    result.rawFloat=reads[0].values(); result.rawStored=reads[1].values(); result.final=reads[3].values();
    if(result.owner->firstBlurResource()) result.first=reads[2].values(); else result.first=result.rawStored;
    return result;
}
static unsigned different(const std::vector<float>& first,const std::vector<float>& second,double multiplier=4)
{
    require(first.size()==pixels&&second.size()==pixels,"directional filter negative full-image dimensions"); unsigned changes=0;
    for(unsigned at=0;at<pixels;++at) changes+=std::abs(first[at]-second[at])>multiplier*storageBound(second[at],true)?1u:0u; return changes;
}
static void verify(const Image& glGeometry,const Image& nativeGeometry,const DirectionalShadowFilterParameters& p,const NativeResult& actual,const GlResult& stock)
{
    base::compare(actual.rawFloat,stock.rawFloat,"filter precursor full independent main sun/contact retains existing general .006 visibility bound");
    for(unsigned at=0;at<pixels;++at) {
        if(p.lightMapHdr) { require(std::abs(actual.rawStored[at]-actual.rawFloat[at])<=storageBound(actual.rawFloat[at],true),"native raw half store retains existing halfULP+512float envelope"); require(std::abs(stock.rawStored[at]-stock.rawFloat[at])<=storageBound(stock.rawFloat[at],true),"actual GL raw half store retains existing halfULP+512float envelope"); }
        else { require(nativeRawUnormAccepted(actual.rawStored[at],actual.rawFloat[at]),"native raw R8 conforms to existing SDK .6 integerULP conversion"); require(glUnormAccepted(stock.rawStored[at],stock.rawFloat[at]),"actual GL raw UNORM belongs to exact two adjacent byte candidates independent of DITHER pattern"); }
        ++stores;
    }
    if(!p.blurEnabled) {
        require(actual.final==actual.rawStored,"blur disabled finalR32 is an exact copy of actual quantized raw light map");
        require(stock.stored[1]==stock.rawStored,"no stock blur pass runs while blur disabled"); ++imageSets; return;
    }
    for(unsigned phase=0;phase<2;++phase) {
        const auto& nativeInput=phase?actual.first:actual.rawStored; const auto& glInput=phase?stock.stored[0]:stock.rawStored;
        const auto& nativeOutput=phase?actual.final:actual.first; const auto& glOutput=stock.stored[phase]; const bool halfStore=phase==0||p.lightMapHdr;
        for(unsigned at=0;at<pixels;++at) {
            const auto nativeCoord=nativeCoordinates(at); const auto nativeRef=blurReference(nativeGeometry,p.blur[phase],nativeInput,at,nativeCoord),glRef=blurReference(glGeometry,p.blur[phase],glInput,at,stock.coordinates[phase][at]);
            double uvDelta=0; for(unsigned c=0;c<2;++c) uvDelta=(std::max)(uvDelta,std::abs(double(nativeCoord[c])-stock.coordinates[phase][at][c]));
            const double checkerDelta=std::abs(double(nativeCoord[2])-stock.coordinates[phase][at][2]); varyingDifferencePixels+=uvDelta>0?1u:0u; checkerDifferencePixels+=checkerDelta>.5?1u:0u;
            maximumVaryingDifference=(std::max)(maximumVaryingDifference,uvDelta); maximumCheckerDifference=(std::max)(maximumCheckerDifference,checkerDelta);
            within(stock.floating[phase][at],glRef,"unchanged full GL blur RED arithmetic vs independent local sampler/plane interval",at,phase);
            const double nativeStore=halfStore?(std::max)(halfUlp(nativeRef.lo),halfUlp(nativeRef.hi)):.5/255.;
            within(nativeOutput[at],nativeRef,"native two-pass RED blur vs independent local sampler/plane arithmetic and actual target store",at,phase,nativeStore);
            if(halfStore) require(std::abs(glOutput[at]-stock.floating[phase][at])<=storageBound(stock.floating[phase][at],true),"actual stock per-pass half target storage bound");
            else require(glUnormAccepted(glOutput[at],stock.floating[phase][at]),"actual stock final UNORM exact adjacent candidates with DITHER observed as output only");
            if(phase) require(p.lightMapHdr?halfMember(nativeOutput[at]):byteMember(nativeOutput[at]),"native final R32 exactly belongs to intended half/UNORM representable grid, not merely within a storage error envelope");
            maximumCrossApiDifference=(std::max)(maximumCrossApiDifference,std::abs(double(nativeOutput[at])-glOutput[at])); ++stores;
        }
        ++phaseChecks;
    }
    ++imageSets;
}
static void admission(ID3D12Device* device,ID3D12CommandQueue* queue,const base::NativeGeneration& geometry,const base::Fixture& f,const DirectionalShadowFilterParameters& p)
{
    auto bank=base::emptyBank(f.shadow); DirectionalShadowRenderer renderer; require(SUCCEEDED(renderer.create(device,bank)),"filter admission real native caster dependency");
    CloudCommandContext commands,other; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(other.create(device,queue))&&SUCCEEDED(other.begin()),"distinct actual native filter command-list identities");
    DirectionalShadowVisibilityFrame retry; const auto first=base::accepted::info->GetNumStoredMessages();
    require(retry.recordFilter(device,commands.list(),*geometry.merged,p)==E_INVALIDARG&&!retry.valid()&&base::accepted::info->GetNumStoredMessages()==first,"filter cannot precede actual raw native visibility"); ++admissionChecks;
    require(SUCCEEDED(renderer.record(commands.list()))&&SUCCEEDED(retry.record(device,commands.list(),renderer,*geometry.merged,&f.contact)),"same-object raw prerequisite valid retry"); auto* raw=retry.rawResource(); const auto before=base::accepted::info->GetNumStoredMessages();
    const auto reject=[&](const DirectionalShadowFilterParameters& bad,ID3D12GraphicsCommandList* list=static_cast<ID3D12GraphicsCommandList*>(nullptr)) {
        require(retry.recordFilter(device,list?list:commands.list(),*geometry.merged,bad)==E_INVALIDARG&&retry.resource()==raw&&!retry.filterRawResource()&&!retry.firstBlurResource()&&base::accepted::info->GetNumStoredMessages()==before,"invalid filter packet/list rejected before target allocation or commands, preserving raw owner and retry"); ++admissionChecks;
    };
    auto bad=p; ++bad.frame; reject(bad); bad=p; ++bad.extent.width; reject(bad); bad=p; bad.blur[0].kernel[0][0]=0; reject(bad); bad=p; bad.blur[1].delta={{1,0}}; reject(bad);
    bad=p; bad.blur[0].inverseProjection[0]*=1.2f; require(bad.valid(),"independently valid alternate phase camera remains detectably foreign to actual raw eye"); reject(bad);
    reject(p,other.list()); require(SUCCEEDED(retry.recordFilter(device,commands.list(),*geometry.merged,p)),"same filter object accepts exact corrected source after preallocation rejects");
    require(retry.recordFilter(device,commands.list(),*geometry.merged,p)==E_UNEXPECTED,"filter records once after valid complete generation"); require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"filter admission valid retry completes authoritative fence");
}
static void cases(body::Stock& owner,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const auto f=fixture(); base::GlTargets source(owner); source.generate(f.owners); const auto glGeometry=source.read(); auto generation=base::generate(device,queue,f); const auto nativeGeometry=base::readMerged(device,queue,*generation.merged);
    require(nativeGeometry.depth==glGeometry.depth&&nativeGeometry.normal==glGeometry.normal,"new filter fixture owns byte-identical independently rasterized binary-exact main geometry");
    admission(device,queue,generation,f,parameters(f,0)); Stock stock(owner),noJitter(owner,Control::NoJitter),noGuard(owner,Control::NoGuard);
    auto torso=f; torso.owners.resize(1); base::GlTargets isolated(owner); isolated.generate(torso.owners);
    for(unsigned kind=0;kind<6;++kind) {
        const auto p=parameters(f,kind); const auto expected=stock.draw(source,f,p,kind==1||kind==3); const auto actual=run(device,queue,generation,f,p); verify(glGeometry,nativeGeometry,p,actual,expected);
        if(!p.blurEnabled) continue;
        // Driver DITHER state is identical in every mutant/control pair; it
        // cannot be the reason a missing algorithmic step appears decisive.
        const auto reference=stock.draw(source,f,p,false);
        const auto green=stock.draw(source,f,p,false,nullptr,false,false,true); greenControls+=different(green.stored[1],reference.stored[1]);
        skipControls+=different(reference.stored[0],reference.stored[1]);
        axisControls+=different(stock.draw(source,f,p,false,nullptr,false,true).stored[1],reference.stored[1]);
        swapControls+=different(stock.draw(source,f,p,false,nullptr,true).stored[1],reference.stored[1]);
        jitterControls+=different(noJitter.draw(source,f,p).stored[1],reference.stored[1]);
        depthControls+=different(stock.draw(source,f,p,false,&isolated).stored[1],reference.stored[1]);
        guardControls+=different(noGuard.draw(source,f,p).stored[1],reference.stored[1]);
        std::cout<<"[PASS] Main directional filter kind="<<kind<<" HDR="<<p.lightMapHdr<<" phaseDepthLinear="<<p.blur[0].depthLinear<<","<<p.blur[1].depthLinear<<" actual full stock stages and native stored stages checked independently"<<std::endl;
    }
    require(greenControls&&skipControls&&axisControls&&swapControls&&jitterControls&&depthControls&&guardControls,"RED/AOcolumn, missingphase, axis/order, checkerjitter, foreigndepth and missingplane guard negatives are all decisive beyond inherited storage envelopes");
    const auto after=base::readMerged(device,queue,*generation.merged); require(after.depth==nativeGeometry.depth&&after.normal==nativeGeometry.normal,"native raw/quantize/both filter passes preserve complete actual opaque D32/normal bytes and states");
    auto held=base::generate(device,queue,f); const auto p=parameters(f,2); const auto expected=stock.draw(source,f,p); const auto retained=run(device,queue,held,f,p,true); verify(glGeometry,nativeGeometry,p,retained,expected);
    base::validateDebug();
}
}

int main(int argc,char** argv)
{
    using namespace directional_filter_test; cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"standalone main directional filter suite accepts only CPUOnly flag");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"main filter D3D12 debug layer"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"main filter hardware DXGI factory");
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++index) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"main filter hardware adapter identity");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset();
    }
    require(device!=nullptr,"main filter actual hardware device"); Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"main filter bounded unfiltered debug queue"); legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue; require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"single native main filter direct queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get(); gl::Context context; body::Stock stock;
    cases(stock,device.Get(),queue.Get());
    std::cout<<"[PASS] Main directional filter CPU="<<cpuChecks<<" imageSets="<<imageSets<<" phaseImages="<<phaseChecks<<" storedPixels="<<stores<<" negatives AOgreen="<<greenControls<<" skip="<<skipControls<<" axis="<<axisControls<<" swap="<<swapControls<<" checkerJitter="<<jitterControls<<" wrongDepth="<<depthControls<<" noGuard="<<guardControls
        <<" preallocation="<<admissionChecks<<" heldConsumer="<<heldPairs<<" maxLocalSamplerInterval="<<maximumSamplerInterval<<" observedCrossApiDifference="<<maximumCrossApiDifference<<" varyingDifferencePixels="<<varyingDifferencePixels<<" checkerBranchDifferences="<<checkerDifferencePixels<<" maxVaryingDifference="<<maximumVaryingDifference<<" maxCheckerDifference="<<maximumCheckerDifference
        <<" perBackendActualInputSemanticOracle=1 directFilteredPixelIdentityClaim=0 originalArithmetic=512floatEpsilon actualHalfULP=1 GLUnorm=exactAdjacentBytes nativeRawR8=SDK.6ULP nativeFinalR8=.5LSB rawVisibilityBound=.006 GLImportsToNative=0 extraProducerWaits=0"<<std::endl;
    return 0;
}
