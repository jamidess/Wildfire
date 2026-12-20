// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// A geometric constant normal makes clear-texel contamination observable at
// thin/disconnected cutouts. GL owns its own source atlas and ray-depth oracle;
// no observed GL image is imported into the native producer or consumer.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#pragma push_macro("main")
#undef main
#define main cutoutDepthUnusedFoundationMain
#include "firedodo_native_impostor_depth_test.cpp"
#undef main
#pragma pop_macro("main")

namespace impostor_cutout_depth_test {
namespace depth=impostor_depth_test;
namespace base=impostor_test;
namespace gl=base::gl;
using Matrix=std::array<float,16>;
using Pixel=base::Pixel;
using Image=base::Image;
constexpr unsigned side=depth::side;
constexpr std::array<float,3> geometricNormal{{.28f,.36f,.88994384f}};
static unsigned cpuChecks=0,sourcePairs=0,mainPairs=0,directPairs=0,normalChecks=0;
static unsigned sourceIslands=0,mainIslands=0,emptyPixels=0,edgeFootprints=0;
static unsigned alphaControlPixels=0,nearControlPixels=0;
static unsigned floorCompositions=0,floorWins=0,cacheWins=0,planarFloorPixels=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
static Matrix projection(float nearPlane) {
    auto p=depth::projection(); constexpr float farPlane=4;
    p[10]=-farPlane/(farPlane-nearPlane); p[11]=-farPlane*nearPlane/(farPlane-nearPlane); return p;
}
static std::vector<avatar_test::Fixture> authored(const Matrix& p) {
    const std::array<float,3> distances{{2.f,1.00922f,2.96744f}};
    const std::array<Pixel,3> colors{{{{.19f,.43f,.71f,1}},{{.83f,.27f,.11f,1}},{{.72f,.55f,.13f,1}}}};
    std::vector<avatar_test::Fixture> result;
    for(unsigned owner=0;owner<3;++owner) {
        auto draw=depth::rectangle(-1,1,-1,1,distances[owner],colors[owner],p);
        draw.state.minimumAlpha=.5f;
        std::vector<Pixel> mask;
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
            bool covered=false;
            if(owner==0) covered=x>=6&&x<=9&&y>=5&&y<=10;
            else if(owner==1) covered=(y>=11&&y<=14&&(x==5||x==7||x==9||x==10))||
                (y==11&&x>=5&&x<=10)||(x==12&&y==13);
            else covered=(y>=1&&y<=4&&((x>=4&&x<=6)||(x>=9&&x<=11)))||
                (x==2&&y==2)||(x==13&&y==3);
            auto pixel=colors[owner]; pixel[3]=covered?1.f:0.f; mask.push_back(pixel);
        }
        draw.image=avatar_test::texture(199100+owner,mask,side,side);
        draw.image.filter=SkyTextureFilter::Point; draw.image.u=draw.image.v=SkyTextureWrap::Clamp;
        for(auto& vertex:draw.vertices) vertex.normal=geometricNormal;
        result.push_back(std::move(draw));
    }
    return result;
}
static unsigned components(const Image& image) {
    std::array<bool,side*side> visited{}; unsigned count=0;
    for(unsigned start=0;start<side*side;++start) if(!visited[start]&&image.depth[start]<1) {
        ++count; std::vector<unsigned> todo{start}; visited[start]=true;
        while(!todo.empty()) {
            const auto at=todo.back(); todo.pop_back(); const int x=static_cast<int>(at%side),y=static_cast<int>(at/side);
            for(const auto& offset:std::array<std::array<int,2>,4>{{{{-1,0}},{{1,0}},{{0,-1}},{{0,1}}}}) {
                const int nx=x+offset[0],ny=y+offset[1];
                if(nx<0||ny<0||nx>=static_cast<int>(side)||ny>=static_cast<int>(side)) continue;
                const auto next=static_cast<unsigned>(ny)*side+static_cast<unsigned>(nx);
                if(!visited[next]&&image.depth[next]<1) { visited[next]=true; todo.push_back(next); }
            }
        }
    }
    return count;
}
static std::array<float,2> encodedNormal(const ImpostorDepthCamera& source,const ImpostorDepthCamera& main) {
    Matrix inverse{}; require(impostorDepthInverse(source.view,inverse),"diagnostic geometric source inverse exists");
    const auto relative=depth::multiplyIndependent(main.view,inverse);
    auto n=depth::transform(relative,{{geometricNormal[0],geometricNormal[1],geometricNormal[2],0}});
    const double length=std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
    for(unsigned axis=0;axis<3;++axis) n[axis]/=length;
    const double divisor=std::sqrt(8*n[2]+8);
    return {{static_cast<float>(n[0]/divisor+.5),static_cast<float>(n[1]/divisor+.5)}};
}
static void cpu() {
    for(float nearPlane:{1.f,.504612f}) {
        auto camera=depth::camera(); camera.projection=projection(nearPlane);
        auto source=depth::source(authored(camera.projection)); source.depthCamera=camera;
        check(source.valid(),"close masked geometry and both positive source near planes share exact perspective source metadata");
        check(1.00922f>nearPlane&&2.96744f<4,"live-scale near/far geometry remains strictly inside source clip range");
        const auto normal=encodedNormal(camera,camera);
        check(std::isfinite(normal[0])&&std::isfinite(normal[1])&&normal[0]>.5f&&normal[1]>.5f,
            "authored geometric normal is finite and distinguishable from clear packed normal");
    }
    const auto geometry=authored(projection(.504612f)); unsigned opaque=0,clear=0;
    for(const auto& draw:geometry) for(std::size_t at=0;at<draw.image.mips[0].bytes.size();at+=16) {
        float alpha=0; std::memcpy(&alpha,draw.image.mips[0].bytes.data()+at+12,4); opaque+=alpha==1; clear+=alpha==0;
    }
    check(opaque>0&&clear>opaque,"authored thin hair/boots/islands retain a nontrivial empty moat and exact alpha mask");
    std::cout<<"[PASS] Cutout depth CPU="<<cpuChecks<<" nativeDevices=0 GLContexts=0"<<std::endl;
}

// This positive oracle reconstructs GL's independently rasterized source D24.
// Normal is an independent geometric invariant: all source primitives have the
// same known normal, including every legitimate isolated opaque source texel.
// It intentionally does not make filtering clear normal(0,0) a requirement.
struct Oracle {
    base::Oracle& stock; GLuint program=0;
    explicit Oracle(base::Oracle& owner):stock(owner) {
        program=stock.api.glCreateProgram(); const auto prefix=stock.prefixSimple();
        const std::string vertex=R"(
uniform mat4 sourceProjection,sourceView,mainProjection,mainView;
in vec2 texcoord0;out vec2 sourceUV;
void main(){sourceUV=texcoord0;vec4 p=inverse(sourceProjection)*vec4(texcoord0*2-1,.5,1);p/=p.w;
p=mainProjection*mainView*inverse(sourceView)*p;gl_Position=vec4(p.xy,0,p.w);}
)";
        const std::string fragment=R"(
uniform mat4 sourceProjection,sourceView,mainProjection,mainView;
uniform sampler2D diffuseMap,specularMap,sourceDepth;
uniform float minimum_alpha,maskThreshold;uniform vec3 geometricNormal;
in vec2 sourceUV;out vec4 frag_data[4];
vec4 encodeNormal(vec3 n,float env,float flag);
void main(){if(any(lessThan(sourceUV,vec2(0)))||any(greaterThan(sourceUV,vec2(1))))discard;
vec4 color=texture(diffuseMap,sourceUV);if(color.a<minimum_alpha)discard;
float d=texture(sourceDepth,sourceUV).r;if(d<0||d>=maskThreshold)discard;
vec4 eye=inverse(sourceProjection)*vec4(sourceUV*2-1,d,1);if(eye.w<=0)discard;eye/=eye.w;
vec4 clip=mainProjection*mainView*inverse(sourceView)*eye;if(clip.w<=0||clip.z<0||clip.z>clip.w)discard;
gl_FragDepth=clip.z/clip.w;vec3 n=normalize(mat3(mainView*inverse(sourceView))*geometricNormal);
frag_data[0]=vec4(color.rgb,0);frag_data[1]=texture(specularMap,sourceUV);
frag_data[2]=encodeNormal(n,0,GBUFFER_FLAG_HAS_ATMOS);frag_data[3]=vec4(0);}
)";
        stock.attach(program,GL_VERTEX_SHADER,prefix+vertex);
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl"));
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+fragment); stock.outputLocation(program,0,"frag_data");
        stock.link(program,"independent GL cutout ray-depth and authored geometric normal oracle");
    }
    void draw(const ImpostorBillboardDraw& input,const base::GlTargets& atlas,const ImpostorDepthCamera& source) {
        stock.program=program; auto& api=stock.api; api.glUseProgram(program);
        for(const auto& item:std::array<std::pair<const char*,const Matrix*>,4>{{{"sourceProjection",&source.projection},{"sourceView",&source.view},
            {"mainProjection",&input.depthCamera.projection},{"mainView",&input.depthCamera.view}}})
            stock.matrix(api.glGetUniformLocation(program,item.first),1,GL_TRUE,item.second->data());
        stock.f("minimum_alpha",input.state.minimumAlpha); stock.f("maskThreshold",impostorMaskWindowZ);
        stock.vec3(api.glGetUniformLocation(program,"geometricNormal"),1,geometricNormal.data());
        for(unsigned plane=0;plane<3;++plane) {
            api.glActiveTexture(GL_TEXTURE0+plane); glBindTexture(GL_TEXTURE_2D,plane==2?atlas.depth:atlas.colors[plane]);
            const auto filter=plane==1?GL_LINEAR:GL_NEAREST;
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_MIRRORED_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_MIRRORED_REPEAT);
            const char* names[]={"diffuseMap","specularMap","sourceDepth"}; api.glUniform1i(api.glGetUniformLocation(program,names[plane]),static_cast<GLint>(plane));
        }
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE); glDisable(GL_BLEND); glDisable(GL_CULL_FACE);
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(stock.vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer);
        api.glBufferData(GL_ARRAY_BUFFER,sizeof(input.vertices),input.vertices.data(),GL_STATIC_DRAW);
        const auto location=stock.attribute(program,"texcoord0"); require(location>=0,"cutout depth oracle consumes canonical source-frustum UVs");
        stock.enable(location); stock.pointer(location,2,GL_FLOAT,GL_FALSE,sizeof(ImpostorBillboardVertex),reinterpret_cast<const void*>(offsetof(ImpostorBillboardVertex,uv)));
        glDrawArrays(GL_TRIANGLES,0,6); stock.disable(location); api.glDeleteBuffers(1,&buffer);
    }
    ~Oracle() { stock.api.glUseProgram(0); stock.api.glDeleteProgram(program); }
};

static int mirror(int index) {
    constexpr int period=2*static_cast<int>(side); index=(index%period+period)%period;
    return index<static_cast<int>(side)?index:period-1-index;
}
struct Taps { std::array<double,2> uv{}; unsigned point=0; std::array<unsigned,4> normal{}; };
static Taps diagnosticTaps(unsigned at,const ImpostorDepthCamera& source,const ImpostorDepthCamera& main) {
    Matrix inverseP{},inverseV{};
    require(impostorDepthInverse(main.projection,inverseP)&&impostorDepthInverse(main.view,inverseV),"diagnostic main camera inverses exist");
    const double x=double(at%side)+.5,y=double(at/side)+.5;
    auto eye=depth::transform(inverseP,{{x*2/side-1,1-y*2/side,.5,1}});
    for(unsigned axis=0;axis<3;++axis) eye[axis]/=eye[3]; eye[3]=1;
    const auto world=depth::transform(inverseV,eye),sourceEye=depth::transform(source.view,world),clip=depth::transform(source.projection,sourceEye);
    Taps result; result.uv={{clip[0]/clip[3]*.5+.5,1-(clip[1]/clip[3]*.5+.5)}};
    const int px=static_cast<int>(std::floor(result.uv[0]*side)),py=static_cast<int>(std::floor(result.uv[1]*side));
    result.point=static_cast<unsigned>(mirror(py))*side+static_cast<unsigned>(mirror(px));
    const int bx=static_cast<int>(std::floor(result.uv[0]*side-.5)),by=static_cast<int>(std::floor(result.uv[1]*side-.5));
    for(unsigned tap=0;tap<4;++tap) result.normal[tap]=static_cast<unsigned>(mirror(by+static_cast<int>(tap/2)))*side+
        static_cast<unsigned>(mirror(bx+static_cast<int>(tap%2)));
    return result;
}
static void printTaps(unsigned at,const Image& actual,const Image& source,const ImpostorDepthCamera& sourceCamera,
    const ImpostorDepthCamera& main,const std::array<float,2>& normal) {
    const auto taps=diagnosticTaps(at,sourceCamera,main);
    std::cerr<<"Cutout invariant failure output="<<at%side<<","<<at/side<<" actualPacked="<<actual.planes[2][at][0]<<","<<actual.planes[2][at][1]
        <<" geometricPacked="<<normal[0]<<","<<normal[1]<<" actualMainDepth="<<actual.depth[at]
        <<" diagnosticNativeUV="<<taps.uv[0]<<","<<taps.uv[1]<<" pointTexel="<<taps.point%side<<","<<taps.point/side
        <<" actualSourceAlpha="<<source.planes[0][taps.point][3]<<" actualSourceD24="<<source.depth[taps.point]<<std::endl;
    for(unsigned tap=0;tap<4;++tap) {
        const auto index=taps.normal[tap]; const auto& packed=source.planes[2][index];
        std::cerr<<"  actualNativeNormalTap"<<tap<<"="<<index%side<<","<<index/side<<" packed="<<packed[0]<<","<<packed[1]<<","<<packed[2]<<","<<packed[3]
            <<" alpha="<<source.planes[0][index][3]<<" depth="<<source.depth[index]<<std::endl;
    }
}
static void normalInvariant(const Image& actual,const Image& source,const ImpostorDepthCamera& sourceCamera,const ImpostorDepthCamera& main) {
    const auto expected=encodedNormal(sourceCamera,main); unsigned failures=0;
    for(unsigned at=0;at<side*side;++at) if(actual.depth[at]<1) {
        const auto taps=diagnosticTaps(at,sourceCamera,main); bool clear=false,opaque=false;
        for(const auto tap:taps.normal) { clear|=source.planes[0][tap][3]==0; opaque|=source.planes[0][tap][3]==1; }
        edgeFootprints+=clear&&opaque; ++normalChecks;
        const auto& actualNormal=actual.planes[2][at];
        const bool valid=std::isfinite(actualNormal[0])&&std::isfinite(actualNormal[1])&&
            std::fabs(actualNormal[0]-expected[0])<.00006f&&std::fabs(actualNormal[1]-expected[1])<.00006f;
        if(!valid&&failures++<8) printTaps(at,actual,source,sourceCamera,main,expected);
    }
    require(failures==0,"all surviving point-covered cutout/island normals retain their independent constant geometric normal at original normal bound");
}
static Image directGL(base::Oracle& stock,base::GlTargets& target,const std::vector<avatar_test::Fixture>& geometry) {
    target.bind(); for(const auto& draw:geometry) stock.draw(draw); return target.read();
}
static avatar_test::Fixture floorGeometry(const ImpostorDepthCamera& source) {
    // Actual independent 3D slab, deliberately between torso and boots. This
    // checks the composition boundary without guessing a live floor equation
    // or demanding a deterministic winner for near-coplanar D24 rounding.
    auto slab=depth::rectangle(-1,1,-1,-.1f,2.7f,{{.13f,.72f,.28f,1}},source.projection);
    for(auto& vertex:slab.vertices) vertex.normal={{0,0,1}};
    return slab;
}
static avatar_test::Fixture mainFloor(avatar_test::Fixture slab,const ImpostorDepthCamera& main) {
    slab.pose.modelViewProjection=main.projection; slab.state.scope=AvatarDrawScope::MainOpaque;
    for(unsigned row=0;row<3;++row) for(unsigned joint=0;joint<15;++joint)
        std::copy_n(main.view.begin()+row*4,4,slab.pose.palette[row*15+joint].begin());
    return slab;
}
static void floorCompare(const Image& actual,const Image& expected,const Image& source,
    const ImpostorDepthCamera& sourceCamera,const ImpostorDepthCamera& main,const char* label) {
    unsigned failures=0;
    for(unsigned at=0;at<side*side;++at) {
        bool valid=std::isfinite(actual.depth[at])&&std::fabs(actual.depth[at]-expected.depth[at])<.00002f;
        for(unsigned channel=0;channel<4;++channel) valid=valid&&std::isfinite(actual.planes[2][at][channel])&&
            std::fabs(actual.planes[2][at][channel]-expected.planes[2][at][channel])<.00006f;
        if(!valid&&failures++<8) {
            std::cerr<<label<<" expectedDepth="<<expected.depth[at]<<" actualDepth="<<actual.depth[at]<<std::endl;
            printTaps(at,actual,source,sourceCamera,main,encodedNormal(sourceCamera,main));
        }
    }
    require(failures==0,"independent GL floor/cache composition retains original depth/normal bounds without phantom winning geometry");
    ++floorCompositions;
}
static void floorComposition(base::Oracle& stock,Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* queue,
    const base::GlTargets& sourceGL,const Image& sourcePixels,const ImpostorDepthCamera& sourceCamera,
    const ImpostorDepthCamera& main,const ImpostorBillboardDraw& draw,depth::NativeOutput& cached) {
    const auto authoredFloor=floorGeometry(sourceCamera),drawFloor=mainFloor(authoredFloor,main);
    auto slab=depth::direct(device,queue,{authoredFloor},main);
    base::GlTargets target(stock,false); target.bind(); oracle.draw(draw,sourceGL,sourceCamera); stock.draw(drawFloor);
    const auto expected=target.read();
    for(unsigned at=0;at<side*side;++at) if(cached.pixels.depth[at]<1&&slab.pixels.depth[at]<1) {
        floorWins+=slab.pixels.depth[at]<cached.pixels.depth[at];
        cacheWins+=cached.pixels.depth[at]<slab.pixels.depth[at];
    }
    auto cacheScene=depth::adopt(device,queue,std::move(cached.snapshot));
    auto floorScene=depth::adopt(device,queue,std::move(slab.snapshot));
    Image preserved;
    for(bool reverse:{false,true}) {
        const auto merged=depth::merge(device,queue,*cacheScene,*floorScene,reverse);
        floorCompare(merged,expected,sourcePixels,sourceCamera,main,"preserved depth/floor"); preserved=merged;
    }
    auto planar=draw; planar.depthCamera.enabled=false;
    for(auto& vertex:planar.vertices) vertex.position={{(vertex.uv[0]*2-1)*2/sourceCamera.projection[0],
        (vertex.uv[1]*2-1)*2/sourceCamera.projection[5],-2}};
    auto planarOutput=depth::consume(device,queue,base::frame({planar}),true);
    target.bind(); stock.terminalDraw(planar,sourceGL); stock.draw(drawFloor); const auto planarExpected=target.read();
    auto planarScene=depth::adopt(device,queue,std::move(planarOutput.snapshot));
    for(bool reverse:{false,true}) {
        const auto merged=depth::merge(device,queue,*planarScene,*floorScene,reverse);
        floorCompare(merged,planarExpected,sourcePixels,sourceCamera,main,"stock planar/floor control");
        for(unsigned at=0;at<side*side;++at) planarFloorPixels+=std::fabs(merged.depth[at]-preserved.depth[at])>.00002f;
    }
}
static void cases(base::Oracle& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Oracle oracle(stock); unsigned generation=71;
    for(float nearPlane:{1.f,.504612f}) {
        auto sourceCamera=depth::camera(); sourceCamera.projection=projection(nearPlane);
        const auto geometry=authored(sourceCamera.projection); auto input=depth::source(geometry,generation++); input.depthCamera=sourceCamera;
        base::GlTargets sourceGL(stock,true),target(stock,false);
        const auto expectedSource=stock.generate(sourceGL,geometry); auto native=depth::produce(device,queue,input);
        base::compareAtlas(native.pixels,expectedSource,"masked close hair/boots and legitimate islands retain exact independent source D24/material"); ++sourcePairs;
        const auto islands=components(native.pixels); require(islands>=3,"actual source includes preserved disconnected opaque islands and empty moats"); sourceIslands+=islands;
        normalInvariant(native.pixels,native.pixels,sourceCamera,sourceCamera);
        auto main=sourceCamera; main.frame=depth::mainFrame; auto draw=depth::draw(native.image,main);
        target.bind(); oracle.draw(draw,sourceGL,sourceCamera); const auto expected=target.read();
        auto actual=depth::consume(device,queue,base::frame({draw}),true);
        normalInvariant(actual.pixels,native.pixels,sourceCamera,main);
        depth::compare(actual.pixels,expected,"same-camera close cutout cache has no phantom source-empty material/depth fragments"); ++mainPairs;
        const auto trueGL=directGL(stock,target,geometry); depth::compare(actual.pixels,trueGL,"same-camera point-aligned cutout cache equals independent direct GL 3D"); ++directPairs;
        const auto trueNative=depth::direct(device,queue,geometry,main); depth::compare(actual.pixels,trueNative.pixels,"same-camera point-aligned cutout cache equals independent direct native 3D"); ++directPairs;
        require(components(actual.pixels)==components(trueGL)&&components(actual.pixels)==islands,
            "same-camera depth consumer preserves every legitimate disconnected component without creating or removing one");
        for(unsigned at=0;at<side*side;++at) if(trueGL.depth[at]>=1) {
            require(actual.pixels.depth[at]==1&&actual.pixels.planes[0][at]==Pixel{}&&actual.pixels.planes[2][at]==Pixel{},
                "authored empty source moat remains completely clear in depth, diffuse and normal"); ++emptyPixels;
        }
        auto unmasked=geometry; for(auto& fixture:unmasked) fixture.state.minimumAlpha=0;
        const auto filled=directGL(stock,target,unmasked);
        for(unsigned at=0;at<side*side;++at) alphaControlPixels+=trueGL.depth[at]>=1&&filled.depth[at]<1;
        require(alphaControlPixels>0,"ignored cutout alpha creates decisive false coverage; positive disconnected mask is nonvacuous");
        floorComposition(stock,oracle,device,queue,sourceGL,native.pixels,sourceCamera,main,draw,actual);
        for(unsigned view=0;view<2;++view) {
            main=sourceCamera; main.frame=depth::mainFrame;
            if(view==0) main.view={{.96f,0,.28f,0,0,1,0,0,-.28f,0,.96f,0,0,0,0,1}};
            main.projection[0]=view==0?.875f:.8f; main.projection[5]=view==0?.9375f:.9f;
            main.projection[2]=view==0?.125f:.09375f; main.projection[6]=view==0?-.0625f:-.03125f;
            draw=depth::draw(native.image,main); target.bind(); oracle.draw(draw,sourceGL,sourceCamera); const auto warpedExpected=target.read();
            auto warped=depth::consume(device,queue,base::frame({draw}),true);
            std::cout<<"[CASE] Cutout source near="<<nearPlane<<" changedView="<<view<<std::endl;
            normalInvariant(warped.pixels,native.pixels,sourceCamera,main);
            depth::compare(warped.pixels,warpedExpected,"changed-view cutout rays match independent GL source sampling while preserving geometric normals"); ++mainPairs;
            require(components(warped.pixels)==components(warpedExpected),"changed-view legitimate texel-footprint islands match independent GL feature coverage");
            mainIslands+=components(warped.pixels);
            if(view==0) floorComposition(stock,oracle,device,queue,sourceGL,native.pixels,sourceCamera,main,draw,warped);
        }
        auto wrong=sourceCamera; wrong.projection=projection(nearPlane==1.f?.504612f:1.f);
        main=sourceCamera; main.frame=depth::mainFrame; draw=depth::draw(native.image,main);
        target.bind(); oracle.draw(draw,sourceGL,wrong); const auto wrongNear=target.read();
        for(unsigned at=0;at<side*side;++at) nearControlPixels+=std::fabs(wrongNear.depth[at]-expected.depth[at])>.00002f;
        require(nearControlPixels>0,"independently wrong source near metadata produces decisive incorrect reconstructed depth");
    }
    require(edgeFootprints>0,"changed-view cutouts genuinely combine valid and clear source-normal footprints");
    require(floorWins>0&&cacheWins>0&&planarFloorPixels>0,
        "real slab both hides and yields to actual cache depth; unchanged planar proxy is a decisive different-depth floor control");
}
}

int main(int argc,char** argv) {
    namespace test=impostor_cutout_depth_test;
    test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"cutout depth suite accepts only --cpu-only");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"cutout depth actual debug layer"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"cutout depth DXGI factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"cutout depth hardware description");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"cutout depth suite requires real hardware"); Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"cutout depth retains bounded complete diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"cutout depth actual producer/consumer queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    spatial_alpha_test::gl_oracle::Context context; impostor_test::Oracle stock;
    test::cases(stock,device.Get(),queue.Get()); impostor_test::validateDebug();
    std::cout<<"[PASS] Native impostor CUTOUT_DEPTH CPU="<<test::cpuChecks<<" sourcePairs="<<test::sourcePairs<<" mainPairs="<<test::mainPairs
        <<" directPairs="<<test::directPairs<<" constantNormals="<<test::normalChecks<<" sourceIslands="<<test::sourceIslands
        <<" mainIslands="<<test::mainIslands<<" emptyMoat="<<test::emptyPixels<<" edgeFootprints="<<test::edgeFootprints
        <<" ignoredAlpha="<<test::alphaControlPixels<<" wrongNear="<<test::nearControlPixels
        <<" floorCompositions="<<test::floorCompositions<<" floorWins="<<test::floorWins<<" cacheWins="<<test::cacheWins<<" planarFloor="<<test::planarFloorPixels
        <<" originalMaterial=.0041 originalNormal=.00006 originalD24Steps=2 originalD32=.00002 GLAtlasUploadsToNative=0 changedViewDirect3DIdentityClaim=0"<<std::endl;
    return 0;
}
