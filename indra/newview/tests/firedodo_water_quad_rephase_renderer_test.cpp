// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Resource-bearing ACTUAL native water shader, synthetic maps/basic (not viewer
// optics/lighting) fixture. Test-only friend scope; no runtime selector or API.
#define NOMINMAX
#define FIREDODO_WATER_OUTPUT_SHAPE_TEST
#include <windows.h>
#include <d3d12sdklayers.h>
#include <dxgi1_2.h>
#include <iostream>
#include <cstdlib>
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_water_renderer.h"
#include "firedodo_water_quad_rephase_source_control.h"
#include "firedodo_water_explicit_fixture.h"
#ifdef FIREDODO_WATER_QUAD_REPHASE_ORIGINAL_TEXTURE46591
#include "../firedodo_water_normal_replay_io.h"
#include <fstream>
#endif
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"d3dcompiler.lib")
static void require(bool ok,const char* text) {if(!ok){std::cerr<<"FAIL: "<<text<<std::endl;std::exit(1);}}
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
#ifdef FIREDODO_WATER_QUAD_REPHASE_ORIGINAL_TEXTURE46591
// Fingerprint decoded finite FP32 components, preserving each component's bits.
// Raw resource comparisons above remain authoritative; this permits independent
// archive comparison of ORIGINAL outputs across active-only compiler controls.
static std::uint64_t originalTextureValuesHash(const std::vector<float>& values){
    std::uint64_t hash=1469598103934665603ull;
    for(float value:values){std::uint32_t bits=0;std::memcpy(&bits,&value,4);
        for(unsigned shift=0;shift<32;shift+=8){hash^=(bits>>shift)&255u;hash*=1099511628211ull;}}
    return hash;
}
#endif

namespace firedodo_native {
// Separate single-TU implementation of the existing test-only friend. Keep the
// exact original objects alive; candidate destruction is illegal before fence.
class WaterOutputShapeTestAccess {
    WaterRenderer* mRenderer=nullptr;WaterGraphicsPipeline mSaved;
    ID3D12RootSignature* mRoot=nullptr;ID3D12PipelineState* mPso=nullptr;
    const void* mVS=nullptr;const void* mPS=nullptr;
public:
    static bool retired(const WaterRenderer& r) {return r.m && !r.m->poisoned && !r.m->recorded && SUCCEEDED(r.m->commands.ready());}
    HRESULT install(WaterRenderer& r,unsigned policy,bool& exact) {
        exact=false;if(mRenderer || !retired(r) || policy>2)return E_UNEXPECTED;
        auto& original=r.m->pipeline;if(original.mRasterState.NumRenderTargets!=3 || original.mInterpolation)return E_INVALIDARG;
        std::string source;if(!waterOfflineQuadRephaseSource(nativeWaterShader(),source))return E_UNEXPECTED;
#ifdef FIREDODO_WATER_QUAD_REPHASE_COMPILER_PRECISE_WAVE
        if(policy){std::string preciseSource;if(!waterObserverPreciseWaveSource(source.c_str(),preciseSource))return E_UNEXPECTED;source=std::move(preciseSource);}
#endif
        const D3D_SHADER_MACRO inactive[]={{nullptr,nullptr}},enabled[]={{"WATER_QUAD_REPHASE_ACTIVE","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO fine[]={{"WATER_QUAD_REPHASE_ACTIVE","1"},{"WATER_QUAD_REPHASE_NATIVE_FINE","1"},{nullptr,nullptr}};
        Microsoft::WRL::ComPtr<ID3DBlob> pixel,baseline,error;
        auto hr=D3DCompile(nativeWaterShader(),std::strlen(nativeWaterShader()),"native-water",inactive,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&baseline,&error);if(FAILED(hr))return hr;
        if(baseline->GetBufferSize()!=original.mPixelBytecode->GetBufferSize() ||
            std::memcmp(baseline->GetBufferPointer(),original.mPixelBytecode->GetBufferPointer(),baseline->GetBufferSize()))return E_UNEXPECTED;
        hr=D3DCompile(source.c_str(),source.size(),"native-water",policy==2?enabled:policy==1?fine:inactive,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS
#ifdef FIREDODO_WATER_QUAD_REPHASE_COMPILER_NOOPT
            | (policy?D3DCOMPILE_SKIP_OPTIMIZATION:0)
#endif
            ,0,&pixel,&error);if(FAILED(hr))return hr;
        exact=baseline->GetBufferSize()==pixel->GetBufferSize() &&
            std::memcmp(baseline->GetBufferPointer(),pixel->GetBufferPointer(),pixel->GetBufferSize())==0;
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        auto state=original.mRasterState;state.InputLayout={layout,3};state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        Microsoft::WRL::ComPtr<ID3D12PipelineState> pso;hr=r.m->device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pso));if(FAILED(hr))return hr;
        WaterGraphicsPipeline candidate;candidate.mRoot=original.mRoot;candidate.mSerializedRoot=original.mSerializedRoot;
        candidate.mVertexBytecode=original.mVertexBytecode;candidate.mPixelBytecode=pixel;candidate.mPipeline=pso;
        candidate.mRasterState=state;candidate.mRasterState.InputLayout={};
        mRoot=original.root();mPso=original.pipeline();mVS=original.vertexBytecode().pShaderBytecode;mPS=original.pixelBytecode().pShaderBytecode;
        mRenderer=&r;std::swap(original,candidate);std::swap(mSaved,candidate);return S_OK;
    }
    bool retained() const {return mRenderer && mRenderer->m->pipeline.root()==mRoot &&
        mRenderer->m->pipeline.vertexBytecode().pShaderBytecode==mVS && mRenderer->m->pipeline.pipeline()!=mPso;}
    bool restore() {
        if(!mRenderer || !retired(*mRenderer))return false;
        auto& p=mRenderer->m->pipeline;std::swap(p,mSaved);mRenderer=nullptr;
        return p.root()==mRoot && p.pipeline()==mPso && p.vertexBytecode().pShaderBytecode==mVS && p.pixelBytecode().pShaderBytecode==mPS;
    }
    ~WaterOutputShapeTestAccess(){if(mRenderer && !restore())std::terminate();}
};
}
#ifdef FIREDODO_WATER_QUAD_REPHASE_ORIGINAL_TEXTURE46591
int main(int argc,char** argv) {
#else
int main() {
#endif
    using namespace firedodo_native;
#ifdef FIREDODO_WATER_QUAD_REPHASE_ORIGINAL_TEXTURE46591
    require(argc==2,"Usage: water-original-texture-renderer46591.exe canonical normal-depth.wnrp");
    std::ifstream file(argv[1],std::ios::binary);WaterNormalReplay replay;
    require(readWaterNormalReplay(file,replay) && replay.frame==46591 && replay.width==1544 && replay.height==1335 &&
        replay.x==628 && replay.y==1030 && replay.primitive==14894 && replay.draw==7 && replay.localPrimitive==46 &&
        replay.texture.resource==3947 && replay.texture.revision==9865571360290721318ull && replay.texture.mips.size()==6,
        "canonical original capture/source/texture identity before renderer work");
    std::vector<std::uint8_t> originalPacket;require(encodeWaterNormalReplay(replay,originalPacket),"canonical immutable capture bytes");
    std::cout<<"RephaseOriginalTexture46591Input frame="<<replay.frame<<" extent="<<replay.width<<','<<replay.height
        <<" pixel="<<replay.x<<','<<replay.y<<" primitive="<<replay.primitive<<" draw="<<replay.draw<<" local="<<replay.localPrimitive
        <<" texture="<<replay.texture.resource<<" revision="<<replay.texture.revision
        <<" mips=6 singleOriginalTextureBothSlots=1 syntheticGeometry=1 basicOpticsOnly=1 captureGeometryReplayed=0 viewerFullColorReplayed=0 productionAccepted=0 parityCertified=0\n";
#endif
    Com<ID3D12Debug> debug;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"debug layer available");debug->EnableDebugLayer();
    Com<IDXGIFactory1> factory;require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"factory");
    Com<ID3D12Device> device;SIZE_T memory=0;DXGI_ADAPTER_DESC1 chosen{};
    for(UINT i=0;;++i){Com<IDXGIAdapter1> adapter;const auto hr=factory->EnumAdapters1(i,&adapter);if(hr==DXGI_ERROR_NOT_FOUND)break;
        require(SUCCEEDED(hr),"adapter enumeration");DXGI_ADAPTER_DESC1 desc{};adapter->GetDesc1(&desc);
        if(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE || (device && desc.DedicatedVideoMemory<=memory))continue;
        Com<ID3D12Device> candidate;if(SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&candidate)))){
            device=candidate;memory=desc.DedicatedVideoMemory;chosen=desc;}}
    require(device!=nullptr,"hardware device");std::wcout<<L"RephaseRendererAdapter "<<chosen.Description<<std::endl;
    Com<ID3D12InfoQueue> info;require(SUCCEEDED(device.As(&info)),"info queue");
    Com<ID3D12CommandQueue> queue;D3D12_COMMAND_QUEUE_DESC q{};require(SUCCEEDED(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue))),"queue");
    unsigned cases=0,changedNormals=0,changedVersusFine=0,evenFineMismatchCases=0;
    for(unsigned fixture=0;fixture<6;++fixture) {
        const bool perspective=fixture>=2,clipped=fixture>=4;const unsigned height=fixture%2?64:63;
        std::array<WaterVertex,4> vertices{};const float sx=clipped?120.f:50.f;
        for(unsigned v=0;v<4;++v){vertices[v].position={{v&1u?sx:-sx,v&2u?50.f:-50.f,.5f}};vertices[v].normal={{0,0,1}};vertices[v].uv={{float(v&1u),float(v/2)}};}
        const std::array<std::uint32_t,6> indices{{0,1,2,1,3,2}};WaterDrawSource draw;draw.resource=900;draw.revision=901;
        draw.vertices=vertices.data();draw.vertexCount=4;draw.indices=indices.data();draw.indexCount=6;
#ifdef FIREDODO_WATER_QUAD_REPHASE_ORIGINAL_TEXTURE46591
        std::array<SkyTextureSnapshot,1> textures{{replay.texture}};
#else
        std::array<SkyTextureSnapshot,2> textures{{firedodo_native_test::waterExplicitFixture(),firedodo_native_test::waterExplicitFixture()}};
        textures[1].resource=720;for(auto& mip:textures[1].mips)for(std::size_t c=0;c<mip.bytes.size();c+=4)std::swap(mip.bytes[c],mip.bytes[c+1]);
        textures[1].revision=skyTextureContentRevision(textures[1]);
#endif
        WaterParameters parameters;parameters.phaseTime=17;parameters.blendFactor=.35f;
        parameters.waveDirection1={{.7f,.3f}};parameters.waveDirection2={{.2f,.8f}};parameters.normalScale={{2,2,2}};
        WaterSnapshot source;require(source.capture({823,827,829,839},&draw,1,textures.data(),textures.size(),parameters)==WaterCheck::Ready,"owned water fixture");
#ifdef FIREDODO_WATER_QUAD_REPHASE_ORIGINAL_TEXTURE46591
        require(source.normalTextures().size()==1 && source.normalTextures()[0].resource==replay.texture.resource &&
            source.normalTextures()[0].revision==replay.texture.revision && source.normalTextures()[0].mips.size()==6,
            "actual renderer source retains original texture identity/range");
        for(unsigned level=0;level<6;++level)require(source.normalTextures()[0].mips[level].bytes==replay.texture.mips[level].bytes,
            "actual renderer snapshot owns every original mip byte");
#endif
        WaterFrameView view;view.width=64;view.height=height;WaterDrawMatrices m;
        m.modelViewProjection[0]=m.modelViewProjection[5]=.01f;m.modelViewProjection[10]=1;m.modelViewProjection[15]=1;
        if(perspective){m.modelViewProjection[12]=.002f;m.modelViewProjection[13]=.003f;}
        for(unsigned c=0;c<4;++c)m.modelView[c*5]=1;m.normalTransform[0]=m.normalTransform[5]=m.normalTransform[10]=1;view.matrices.push_back(m);
        TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;WaterRenderer renderer;
        require(SUCCEEDED(renderer.create(device.Get(),queue.Get(),config,source)),"actual basic renderer creation");
        std::array<CloudReadback,4> baseline,fineBaseline;std::array<std::vector<float>,4> immutable;
        for(unsigned pass=0;pass<6;++pass) {
            WaterOutputShapeTestAccess access;bool bytecodeExact=false;
            if(pass>=1 && pass<=3)require(SUCCEEDED(access.install(renderer,pass-1,bytecodeExact)) && access.retained() &&
                bytecodeExact==(pass==1),"inactive PS exact or active PS changed; retained VS/root");
            require(SUCCEEDED(renderer.record(source,view)),"actual fixture record");
            if(pass>=1 && pass<=3)require(!access.restore(),"cannot restore candidate before retirement");
            std::array<CloudReadback,4> copies;auto& reads=pass==0?baseline:pass==2?fineBaseline:copies;
            for(unsigned plane=0;plane<4;++plane){auto* resource=plane<3?renderer.output(plane):renderer.depthOutput();
                require(SUCCEEDED(reads[plane].create(device.Get(),resource,64,height)) &&
                    SUCCEEDED(reads[plane].record(renderer.readbackCommands(),resource)),"four original owned plane copies");}
            require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"actual GPU fence retired");
            if(pass>=1 && pass<=3)require(access.restore() && !access.restore(),"exact object restoration once after retirement");
            unsigned exactPlanes=0,fineExactPlanes=0;bool normalChanged=false;
            for(unsigned plane=0;plane<4;++plane){CloudReadbackStats stats;require(SUCCEEDED(reads[plane].inspect(stats)) && stats.finite,"finite actual outputs");
                std::vector<float> values;require(SUCCEEDED(plane==3?reads[plane].copyR32f(values,true):reads[plane].copyRgba32f(values,true)),"retired decoded values");
#ifdef FIREDODO_WATER_QUAD_REPHASE_ORIGINAL_TEXTURE46591
                std::cout<<"RephaseOriginalTexture46591Plane fixture="<<fixture<<" pass="<<pass<<" plane="<<plane
                    <<" components="<<values.size()<<" finite=1 decodedFloatBitsHash="<<originalTextureValuesHash(values)
                    <<" rawOriginalComparisonRetained=1 originalCaptureTextureReplayed=1 productionAccepted=0\n";
#endif
                if(pass==0){immutable[plane]=values;require(stats.nonzeroPixels>0 || plane==1,"covered nonvacuous originals");}
                else {bool exact=false;require(SUCCEEDED(baseline[plane].comparePixelBits(reads[plane],true,exact)),"raw original plane comparison");exactPlanes+=exact;
                    if(pass==1 || pass>=4 || plane==3)require(exact,"inactive and both restored originals exact; candidate D32 exact");
                    if(pass==3){bool fineExact=false;require(SUCCEEDED(fineBaseline[plane].comparePixelBits(reads[plane],true,fineExact)),"separate native fine comparator");fineExactPlanes+=fineExact;
#ifdef FIREDODO_WATER_QUAD_REPHASE_COMPILER_ISOLATION
                        std::vector<float> fineValues;require(SUCCEEDED(plane==3?fineBaseline[plane].copyR32f(fineValues,true):fineBaseline[plane].copyRgba32f(fineValues,true)),"fine raw values");
                        require(fineValues.size()==values.size(),"same compiler isolation extent");
                        unsigned differences=0;std::size_t first=values.size();float maximum=0;
                        for(std::size_t c=0;c<values.size();++c)if(std::memcmp(&values[c],&fineValues[c],sizeof(float))){++differences;if(first==values.size())first=c;maximum=std::max(maximum,std::abs(values[c]-fineValues[c]));}
                        std::cout<<"RephaseCompilerPlane fixture="<<fixture<<" plane="<<plane<<" exact="<<fineExact<<" differentComponents="<<differences
                            <<" maximum="<<maximum<<" firstComponent="<<first;
                        if(first<values.size()){std::uint32_t fineBits=0,candidateBits=0;std::memcpy(&fineBits,&fineValues[first],4);std::memcpy(&candidateBits,&values[first],4);
                            std::cout<<" fineBits="<<fineBits<<" candidateBits="<<candidateBits;}
                        std::cout<<" sameOriginalVSRoot=1 originalTextureUVUnchanged=1 productionAccepted=0\n";
#endif
                    }
                    if(plane==2)normalChanged=!exact;
                    if(plane==0)for(std::size_t p=3;p<values.size();p+=4)require(std::memcmp(&values[p],&immutable[0][p],sizeof(float))==0,"actual alpha/coverage preserved");}
            }
            changedNormals+=pass==3 && normalChanged;changedVersusFine+=pass==3 && fineExactPlanes<4;
            // Record the failed even-height candidate parity gate as rejection,
            // not agreement. It does not weaken original restoration/D32 gates.
            const bool evenFineRejected=pass==3 && height%2==0 && fineExactPlanes!=4;
            evenFineMismatchCases+=evenFineRejected;
            std::cout<<"RephaseRendererCase fixture="<<fixture<<" extent=64,"<<height<<" perspective="<<perspective<<" clipped="<<clipped
                <<" pass="<<pass<<" candidate="<<(pass==3)<<" nativeFine="<<(pass==2)<<" inactive="<<(pass==1)<<" exactPlanes="<<exactPlanes
                <<" fineExactPlanes="<<fineExactPlanes<<" normalChanged="<<normalChanged<<" evenFineRejected="<<evenFineRejected
                <<" alphaCoverageExact=1 d32Exact=1 originalNotRebased=1 syntheticMaps="
#ifdef FIREDODO_WATER_QUAD_REPHASE_ORIGINAL_TEXTURE46591
                <<"0 originalCaptureTextureReplayed=1"
#else
                <<"1"
#endif
                <<" basicOpticsOnly=1 productionAccepted=0\n";
        }
        for(unsigned plane=0;plane<4;++plane){std::vector<float> fresh;require(SUCCEEDED(plane==3?baseline[plane].copyR32f(fresh,true):baseline[plane].copyRgba32f(fresh,true)) &&
            fresh==immutable[plane],"immutable originals survive all companions");}++cases;
    }
    for(UINT64 i=0;i<info->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;info->GetMessage(i,nullptr,&size);std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());require(SUCCEEDED(info->GetMessage(i,message,&size)),"debug message");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR){std::cerr<<message->pDescription;require(false,"actual renderer debug errors");}}
    require(cases==6 && changedNormals>0 && changedVersusFine>0
#ifndef FIREDODO_WATER_QUAD_REPHASE_COMPILER_ISOLATION
        && evenFineMismatchCases==1
#endif
        ,
        "six actual fixtures and nonvacuous rephase-versus-fine sampling; one failed even gate retained as rejection");
#ifdef FIREDODO_WATER_QUAD_REPHASE_COMPILER_ISOLATION
    std::cout<<"RephaseCompilerPolicy skipOptimization="
#ifdef FIREDODO_WATER_QUAD_REPHASE_COMPILER_NOOPT
        <<1
#else
        <<0
#endif
        <<" preciseWave="
#ifdef FIREDODO_WATER_QUAD_REPHASE_COMPILER_PRECISE_WAVE
        <<1
#else
        <<0
#endif
        <<" activePSOnly=1 originalPSOriginalFlags=1 originalVSRootRetained=1 evenFineMismatchCases="<<evenFineMismatchCases
        <<" originalAllPlanesRestored=1 originalCaptureTextureReplayed="
#ifdef FIREDODO_WATER_QUAD_REPHASE_ORIGINAL_TEXTURE46591
        <<1
#else
        <<0
#endif
        <<" basicOpticsOnly=1 candidateRejected=1 productionAccepted=0 parityCertified=0\n";
#endif
#ifdef FIREDODO_WATER_QUAD_REPHASE_ORIGINAL_TEXTURE46591
    std::vector<std::uint8_t> after;require(encodeWaterNormalReplay(replay,after) && after==originalPacket,"canonical original texture packet immutable");
    std::cout<<"RephaseOriginalTexture46591Complete inputImmutable=1 originalSnapshotMipBytesExact=1 allOriginalTextureSlots=1 originalRendererVS=1"
        <<" originalRootRasterRetained=1 productionAccepted=0 parityCertified=0\n";
#endif
    std::cout<<"PASS RephaseRenderer cases="<<cases<<" passes=36 changedNormalCases="<<changedNormals<<" changedVersusFine="<<changedVersusFine
        <<" evenFineMismatchCases="<<evenFineMismatchCases<<" candidateRejected=1 inactiveOriginalExact=1 originalRestoresExact=1 retainedVSRoot=1 alphaCoverageD32Exact=1 immutableOriginalsExact=1 debugErrors=0 originalCaptureTextureReplayed="
#ifdef FIREDODO_WATER_QUAD_REPHASE_ORIGINAL_TEXTURE46591
        <<1
#else
        <<0
#endif
        <<" viewerOpticsNotReplayed=1 productionAccepted=0 parityCertified=0\n";
}
