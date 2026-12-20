// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <cstdlib>
#include <iostream>
#include <vector>
#include <cmath>
#include <cstring>
#include <limits>
static void require(bool ok,const char* message)
{
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
#include "firedodo_native_terrain_pipeline_test.h"
#include "firedodo_native_grass_pipeline_test.h"
#include "firedodo_native_tree_pipeline_test.h"
#include "firedodo_native_skinning_test.h"
#include "firedodo_native_alpha_mask_test.h"
#include "../firedodo_native_simple.h"
#include "../firedodo_gl_simple_texture_capture.h"
#include "firedodo_native_simple_uv_test.h"
#include "firedodo_native_simple_uv_recovery_test.h"
#include "firedodo_native_simple_texture_capacity_test.h"
using namespace firedodo_native;
using namespace firedodo_native_test;

static void runSimpleNormalRepair()
{
    const float nan=std::numeric_limits<float>::quiet_NaN();
    std::vector<GrassVertex> vertices(4);
    const std::array<std::array<float,3>,4> positions{{
        {{0,0,0}},{{2,0,0}},{{0,1,0}},{{0,0,3}}}};
    for(unsigned n=0;n<vertices.size();++n)
    {
        vertices[n].position=positions[n]; vertices[n].normal={{0,2,0}};
        vertices[n].uv={{.25f,.75f}}; vertices[n].color={{17,33,65,129}};
        vertices[n].weights={{.1f,1.2f,2.3f,3.4f}};
    }
    vertices[0].normal={{nan,0,0}}; vertices[2].normal={{0,0,0}};
    const auto original=vertices;
    const std::vector<std::uint32_t> indices{0,1,2,0,2,3};
    const auto originalIndices=indices;
    SimpleNormalRepairStats stats;
    require(repairSimpleNormals(vertices,indices,stats)==GrassCheck::Ready &&
        stats.repaired==2 && stats.fallback==0,"NaN and zero normals repaired without degenerate fallback");
    const std::array<float,3> expectedNormal{{float(3/std::sqrt(13.0)),0,float(2/std::sqrt(13.0))}};
    for(const auto vertex:{0u,2u}) for(unsigned c=0;c<3;++c)
        require(std::fabs(vertices[vertex].normal[c]-expectedNormal[c])<1e-7f,
            "repair uses winding and area-weighted incident triangle smooth normal");
    auto expected=original; expected[0].normal=vertices[0].normal; expected[2].normal=vertices[2].normal;
    require(std::memcmp(vertices.data(),expected.data(),vertices.size()*sizeof(GrassVertex))==0 &&
        indices==originalIndices,"finite normals and all other vertex/index attributes preserved bit-for-bit");
    require(repairSimpleNormals(vertices,indices,stats)==GrassCheck::Ready &&
        stats.repaired==0 && stats.fallback==0,"normal repair is idempotent and resets statistics");

    auto cancelled=original; cancelled[2].normal={{0,2,0}};
    const std::vector<std::uint32_t> opposite{0,1,2,0,2,1};
    require(repairSimpleNormals(cancelled,opposite,stats)==GrassCheck::Ready &&
        stats.repaired==1 && stats.fallback==0 && cancelled[0].normal==std::array<float,3>{{0,0,1}},
        "opposite winding cancellation chooses first nondegenerate incident triangle");

    std::vector<GrassVertex> degenerate(3);
    for(unsigned n=0;n<degenerate.size();++n)
    {
        degenerate[n].position={{float(n),0,0}}; degenerate[n].normal={{0,0,1}};
    }
    degenerate[0].normal={{nan,nan,nan}};
    const std::vector<std::uint32_t> triangle{0,1,2};
    require(repairSimpleNormals(degenerate,triangle,stats)==GrassCheck::Ready &&
        stats.repaired==1 && stats.fallback==1 && degenerate[0].normal==std::array<float,3>{{0,0,1}} &&
        triangle==std::vector<std::uint32_t>({0,1,2}),"zero-area triangle receives finite fallback without removing geometry");

    auto extreme=degenerate;
    const float maximum=std::numeric_limits<float>::max();
    extreme[0].position={{-maximum,-maximum,0}}; extreme[0].normal={{0,0,0}};
    extreme[1].position={{maximum,-maximum,0}}; extreme[2].position={{-maximum,maximum,0}};
    require(repairSimpleNormals(extreme,triangle,stats)==GrassCheck::Ready &&
        stats.repaired==1 && stats.fallback==0 && extreme[0].normal==std::array<float,3>{{0,0,1}},
        "double cross product prevents overflow for finite float positions");

    auto invalid=original; invalid[3].position[2]=std::numeric_limits<float>::infinity();
    auto before=invalid; stats={99,99};
    require(repairSimpleNormals(invalid,indices,stats)==GrassCheck::InvalidData &&
        stats.repaired==0 && stats.fallback==0 &&
        std::memcmp(invalid.data(),before.data(),invalid.size()*sizeof(GrassVertex))==0,
        "invalid position rejects atomically before changing normals");
    invalid=original; before=invalid; stats={99,99};
    auto invalidIndices=indices; invalidIndices.back()=99;
    require(repairSimpleNormals(invalid,invalidIndices,stats)==GrassCheck::InvalidData &&
        stats.repaired==0 && stats.fallback==0 &&
        std::memcmp(invalid.data(),before.data(),invalid.size()*sizeof(GrassVertex))==0,
        "invalid index rejects atomically before changing normals");
    invalidIndices={0,1};
    require(repairSimpleNormals(invalid,invalidIndices,stats)==GrassCheck::InvalidData &&
        std::memcmp(invalid.data(),before.data(),invalid.size()*sizeof(GrassVertex))==0,
        "incomplete triangle rejects atomically");
    std::cout<<"[PASS] Native simple normals: NaN/zero reconstruction, weighted winding, finite preservation, cancellation, degenerate fallback and atomic validation"<<std::endl;
}

struct MockSimpleTextureBindings
{
    static inline MockSimpleTextureBindings* current=nullptr;
    std::array<std::uint32_t,GrassSnapshot::maxTextures> bindings{};
    std::uint32_t active=0x84c0+7;
    unsigned queries=0,activations=0;
    void (*glGetIntegerv)(std::uint32_t,int*)=&getInteger;
    void (*glActiveTexture)(std::uint32_t)=&setActive;
    static void getInteger(std::uint32_t name,int* result)
    {
        ++current->queries;
        if(name==0x84e0) *result=static_cast<int>(current->active);
        else
        {
            require(name==0x8069 && current->active>=0x84c0 &&
                current->active-0x84c0<current->bindings.size(),"effective binding query names and units");
            *result=static_cast<int>(current->bindings[current->active-0x84c0]);
        }
    }
    static void setActive(std::uint32_t unit)
    {
        ++current->activations;
        current->active=unit;
    }
};

static void runSimpleTextureBindings()
{
    MockSimpleTextureBindings api; MockSimpleTextureBindings::current=&api;
    std::vector<std::uint32_t> output{999};
    // Requested texture name zero can still sample a bindFast default.
    api.bindings[0]=123;
    const auto original=api.active;
    require(captureSimpleTextureBindings(api,1,output)==GrassCheck::Ready &&
        output==std::vector<std::uint32_t>{123} && api.active==original,
        "effective default texture captured and original active unit restored");
    // Textureless faces sample the actual white texture binding; sparse
    // palette holes stay zero without rejecting independently used units.
    api.bindings[0]=456; api.bindings[1]=0; api.bindings[2]=789;
    require(captureSimpleTextureBindings(api,3,output)==GrassCheck::Ready &&
        output==std::vector<std::uint32_t>({456,0,789}) && api.active==original,
        "white texture and sparse indexed units preserve effective bindings");
    const auto queries=api.queries,activations=api.activations;
    require(captureSimpleTextureBindings(api,0,output)==GrassCheck::Missing && output.empty() &&
        api.queries==queries && api.activations==activations && api.active==original,
        "empty binding count rejects atomically without changing GL state");
    output={999};
    require(captureSimpleTextureBindings(api,GrassSnapshot::maxTextures+1,output)==GrassCheck::Limit &&
        output.empty() && api.queries==queries && api.activations==activations && api.active==original,
        "binding count limit rejects atomically without querying GL");
    output={999}; api.glActiveTexture=nullptr;
    require(captureSimpleTextureBindings(api,1,output)==GrassCheck::Unsupported && output.empty() &&
        api.queries==queries && api.active==original,"missing active-texture entry point rejects atomically");
    api.glActiveTexture=&MockSimpleTextureBindings::setActive;
    output={999}; api.glGetIntegerv=nullptr;
    require(captureSimpleTextureBindings(api,1,output)==GrassCheck::Unsupported && output.empty() &&
        api.activations==activations && api.active==original,"missing integer-query entry point rejects atomically");
    MockSimpleTextureBindings::current=nullptr;
    std::cout<<"[PASS] Native simple capture: effective default/white textures, sparse indexed bindings, active-unit restoration and atomic validation"<<std::endl;
}

static void runSimple(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    // Two independently textured faces from one indexed-texture batch.
    std::vector<GrassVertex> vertices(8);
    const std::array<std::array<float,3>,8> positions{{
        {{-1,-1,.25f}},{{-1,1,.25f}},{{0,-1,.25f}},{{0,1,.25f}},
        {{0,-1,.75f}},{{0,1,.75f}},{{1,-1,.75f}},{{1,1,.75f}}}};
    for(unsigned n=0;n<vertices.size();++n)
    {
        vertices[n].position=positions[n]; vertices[n].normal={0,0,1};
        vertices[n].uv={.5f,.5f}; vertices[n].color={128,255,64,192};
    }
    const std::vector<std::uint32_t> indices{0,2,1,2,3,1,4,6,5,6,7,5};
    vertices[0].normal={{std::numeric_limits<float>::quiet_NaN(),0,0}};
    vertices[4].normal={{0,0,0}};
    SimpleNormalRepairStats repairStats;
    require(repairSimpleNormals(vertices,indices,repairStats)==GrassCheck::Ready &&
        repairStats.repaired==2 && repairStats.fallback==0,"opaque GPU geometry repairs deliberately invalid normals");
    std::vector<std::uint32_t> textureIndices{0,0,0,0,1,1,1,1};
    std::vector<SimpleTextureBatch> batches;
    require(splitSimpleTextureBatch(vertices,indices,textureIndices,2,batches)==GrassCheck::Ready &&
        batches.size()==2 && batches[0].vertices.size()==4 && batches[1].vertices.size()==4 &&
        batches[1].indices==std::vector<std::uint32_t>({0,1,2,1,3,2}),"indexed batch splits into compact face draws");
    auto invalidIndices=indices; invalidIndices.back()=99;
    require(splitSimpleTextureBatch(vertices,invalidIndices,textureIndices,2,batches)==GrassCheck::InvalidData &&
        batches.empty(),"out-of-range geometry rejects atomically");
    textureIndices[1]=1;
    require(splitSimpleTextureBatch(vertices,indices,textureIndices,2,batches)==GrassCheck::InvalidData &&
        batches.empty(),"mixed texture indices within a triangle reject atomically");
    textureIndices[1]=0;
    require(splitSimpleTextureBatch(vertices,indices,textureIndices,1,batches)==GrassCheck::InvalidData,
        "out-of-range palette rejects");
    const std::vector<std::uint32_t> reversed{4,6,5,6,7,5,0,2,1,2,3,1,4,6,5};
    require(splitSimpleTextureBatch(vertices,reversed,textureIndices,2,batches)==GrassCheck::Ready &&
        batches.size()==3 && batches[0].textureIndex==1 && batches[1].textureIndex==0 &&
        batches[2].textureIndex==1,"texture runs preserve triangle order including equal-depth faces");
    require(splitSimpleTextureBatch(vertices,indices,textureIndices,2,batches)==GrassCheck::Ready,"valid batch recapture");
    std::array<SkyTextureSnapshot,2> textures;
    for(unsigned n=0;n<textures.size();++n)
    {
        auto& texture=textures[n]; texture.resource=800+n; texture.role=SkyTextureRole::Environment;
        texture.format=SkyTextureFormat::SRGBA8; texture.u=texture.v=SkyTextureWrap::Clamp;
        texture.filter=SkyTextureFilter::Point;
        // Zero texture alpha must not punch a hole in an opaque simple face.
        texture.mips={{1,1,n?std::vector<std::uint8_t>{64,128,255,0}:
                             std::vector<std::uint8_t>{255,64,128,0}}};
        texture.revision=skyTextureContentRevision(texture);
    }
    std::array<GrassDrawSource,2> sources;
    GrassFrameView view; view.width=view.height=16;
    GrassDrawMatrices matrix;
    for(unsigned diagonal=0;diagonal<4;++diagonal)
        matrix.modelViewProjection[diagonal*5]=matrix.modelView[diagonal*5]=1;
    matrix.normalTransform[0]=matrix.normalTransform[5]=matrix.normalTransform[10]=1;
    for(unsigned n=0;n<sources.size();++n)
    {
        sources[n].resource=810+n; sources[n].revision=1;
        sources[n].vertices=batches[n].vertices.data(); sources[n].vertexCount=batches[n].vertices.size();
        sources[n].indices=batches[n].indices.data(); sources[n].indexCount=batches[n].indices.size();
        sources[n].texture=&textures[n]; view.matrices.push_back(matrix);
    }
    GrassSnapshot snapshot;
    require(snapshot.capture({821,823,827,829},sources.data(),sources.size())==GrassCheck::Ready,
        "simple owns both geometry and texture snapshots");
    vertices.clear(); batches.clear(); textures={}; // producer memory is no longer needed
    GrassRenderer renderer; TerrainPipelineConfig config; std::string diagnostics;
    require(SUCCEEDED(renderer.create(device,queue,config,snapshot,&diagnostics,TexturedMeshMode::OpaqueSimple)),
        "opaque simple PSO creation");
    require(SUCCEEDED(renderer.record(snapshot,view)),"opaque simple geometry record");
    TerrainOutputSnapshot output;
    require(SUCCEEDED(renderer.snapshot(output)),"simple immutable G-buffer snapshot");
    std::array<CloudReadback,3> readbacks; CloudReadback depth;
    for(unsigned n=0;n<readbacks.size();++n)
        require(SUCCEEDED(readbacks[n].create(device,renderer.output(n),16,16)) &&
            SUCCEEDED(readbacks[n].record(renderer.readbackCommands(),renderer.output(n))),"simple MRT readback");
    require(SUCCEEDED(depth.create(device,renderer.depthOutput(),16,16)) &&
        SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())) &&
        SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"simple depth and fence retirement");
    for(unsigned side=0;side<2;++side)
    {
        std::array<float,4> diffuse{},specular{},normal{}; float z=0;
        const unsigned x=side?12:4;
        require(SUCCEEDED(readbacks[0].copyRgbaPixel(x,8,diffuse)) &&
            SUCCEEDED(readbacks[1].copyRgbaPixel(x,8,specular)) &&
            SUCCEEDED(readbacks[2].copyRgbaPixel(x,8,normal)) &&
            SUCCEEDED(depth.copyR32fPixel(x,8,z)),"simple face pixels");
        const auto decode=[](float value) { return value<=.04045f?value/12.92f:std::pow((value+.055f)/1.055f,2.4f); };
        const std::array<unsigned,3> texels=side?std::array<unsigned,3>{64,128,255}:std::array<unsigned,3>{255,64,128};
        const std::array<float,3> tint{128.f/255,1.f,64.f/255};
        for(unsigned c=0;c<3;++c)
            require(std::fabs(diffuse[c]-decode(texels[c]/255.f)*tint[c])<.006f,"simple sRGB texture and vertex RGB parity");
        for(float value:specular) require(std::fabs(value-192.f/255)<.0001f,"vertex alpha supplies all specular channels");
        require(diffuse[3]==0 && std::fabs(normal[0]-.5f)<.0001f && std::fabs(normal[1]-.5f)<.0001f &&
            std::fabs(normal[2]-192.f/255)<.0001f &&
            std::fabs(normal[3]-.34f)<.0001f && z==(side?.75f:.25f),"opaque alpha, encoded environment/atmosphere and exact native depth");
    }
    Frame frame; frame.number=821; frame.reset=Reset::FirstFrame; frame.preExposure=1;
    const Extent extent{16,16}; TerrainSceneFrameOwner owner; TerrainSceneInput input;
    require(owner.adopt(std::move(output),frame,extent,input,Opaque),"simple declares exact opaque coverage");
    CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"simple deferred commands");
    TerrainDeferredSceneFrame scene; TerrainLightingDiagnosticFrame lighting;
    TerrainLightingParameters parameters; parameters.lightDirection={0,0,1};
    parameters.sunlight={1,.8f,.6f}; parameters.ambient={.1f,.1f,.1f};
    require(SUCCEEDED(scene.record(device,commands.list(),input)) &&
        SUCCEEDED(lighting.record(device,commands.list(),scene,parameters,&diagnostics)),"native simple deferred lighting");
    std::array<TerrainLitSceneInput,LitSceneLayerSet::capacity> layers;
    LitSceneLayerSet geometry;
    for(auto& layer:layers) require(layer.bind(lighting,scene) && geometry.add(layer),"bounded native geometry layer admission");
    require(geometry.count()==LitSceneLayerSet::capacity && geometry.coverage()==Opaque,"native geometry coverage union");
    Targets targets; TerrainLitSceneComposer composer;
    const Config targetConfig{extent,extent}; const float sky[4]={.03f,.06f,.12f,1};
    require(SUCCEEDED(targets.create(device,targetConfig)) && SUCCEEDED(composer.create(device)) &&
        SUCCEEDED(composer.record(commands.list(),layers[0],targets.color.Get(),targets.depth.Get(),16,16,sky)),
        "native simple composes with its own depth over native background");
    std::array<D3D12_RESOURCE_BARRIER,2> barriers{};
    for(unsigned n=0;n<2;++n)
    {
        barriers[n].Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barriers[n].Transition={n?targets.depth.Get():targets.color.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            n?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE};
    }
    commands.list()->ResourceBarrier(2,barriers.data());
    CloudReadback lit,composed,composedDepth;
    require(SUCCEEDED(lit.create(device,lighting.color(),16,16)) && SUCCEEDED(lit.record(commands.list(),lighting.color())) &&
        SUCCEEDED(composed.create(device,targets.color.Get(),16,16)) && SUCCEEDED(composed.record(commands.list(),targets.color.Get())) &&
        SUCCEEDED(composedDepth.create(device,targets.depth.Get(),16,16)) &&
        SUCCEEDED(composedDepth.record(commands.list(),targets.depth.Get())) &&
        SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"native lit simple composition retires");
    std::vector<float> litPixels,composedPixels,z;
    require(SUCCEEDED(lit.copyRgba32f(litPixels)) && SUCCEEDED(composed.copyRgba32f(composedPixels)) &&
        SUCCEEDED(composedDepth.copyR32f(z)) && litPixels==composedPixels && z[8*16+4]==.25f &&
        z[8*16+12]==.75f,"composition preserves native object color and depth exactly");
    require(SUCCEEDED(renderer.record(snapshot,view)) && SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait()) &&
        renderer.resourceBuilds()==1 && renderer.targetGenerations()==1,"retired simple resource reuse");
    std::cout<<"[PASS] Native PASS_SIMPLE: indexed textures, opaque alpha, sRGB tint, specular/environment, depth, deferred lighting, composition and reuse"<<std::endl;
}

int main()
{
    runSimpleNormalRepair();
    runSimpleDegenerateUVRepair();
    runSimpleUVRecovery();
    runSimpleTextureBindings();
    runSimpleTextureCapacityCpu();
    Com<ID3D12Debug> debug;
    if(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
            IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n)
    {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) &&
            SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"D3D12 hardware required");
    Com<ID3D12InfoQueue> messages; device.As(&messages);
    D3D12_COMMAND_QUEUE_DESC queueDesc={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue))),"direct queue");
    runGrassRenderer(device.Get(),queue.Get());
    runTreeRenderer(device.Get(),queue.Get());
    runSimple(device.Get(),queue.Get());
    runSimpleTextureCapacityGpu(device.Get(),queue.Get());
    runSimpleDegenerateUVGpu(device.Get(),queue.Get());
    runSimpleUVRecoveryGpu(device.Get(),queue.Get());
    runSimpleSkinning(device.Get(),queue.Get());
    runAlphaMask(device.Get(),queue.Get());
    runTerrainMaterialPools(device.Get(),queue.Get());
    if(messages) for(UINT64 n=0;n<messages->GetNumStoredMessages();++n)
    {
        SIZE_T bytes=0; messages->GetMessage(n,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(messages->GetMessage(n,message,&bytes)),"debug message read");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION)
            { std::cerr<<message->pDescription<<std::endl; require(false,"D3D12 debug error"); }
    }
    if(messages) std::cout<<"[PASS] D3D12 debug layer: no errors/corruption"<<std::endl;
}
