// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reuse the native target/readback harness. The deformation and visibility
// oracle below is analytical and does not call the production skin helpers.
#define main firedodo_base_alpha_test_main
// The reused program's entry point has main's implicit return and is never
// called by this runner. Renaming it removes that language special case.
#pragma warning(push)
#pragma warning(disable:4716)
#include "firedodo_native_alpha_blend_test.cpp"
#pragma warning(pop)
#undef main
#include "../firedodo_native_ordered_alpha_scene.h"

namespace
{
void riggedGlCapture()
{
    using firedodo_alpha_capture_test::State;
    using firedodo_alpha_capture_test::Api;
    State state; Api api(state); state.uniforms.erase("modelview_projection_matrix");
    state.uniforms.erase("normal_matrix");
    state.add("projection_matrix",{2,0,0,0,0,3,0,0,0,0,4,-1,.25f,-.5f,-2,0});
    state.depthWrite=true;
    AlphaBlendDrawState draw; GrassDrawMatrices pose; std::array<float,16> animation{};
    std::vector<std::uint32_t> textures,samplers; std::string diagnostic;
    const int active=state.active;
    const auto capture=[&](bool fullbright) {
        return captureAlphaBlendDrawState(api,97,fullbright,draw,pose,animation,2,textures,samplers,diagnostic,true);
    };
    require(capture(false) && state.normalQueries==0 && state.active==active,
        "rigged SIMPLE captures projection without optimized-out normal or combined MVP");
    require(pose.modelViewProjection==std::array<float,16>{{2,0,0,.25f,0,3,0,-.5f,0,0,1.5f,-1,0,0,-1,0}} &&
        pose.modelView==std::array<float,16>{{1,5,9,13,2,6,10,14,3,7,11,15,4,8,12,16}} &&
        pose.normalTransform==std::array<float,12>{{1,0,0,0,0,1,0,0,0,0,1,0}} &&
        animation[3]==.75f && animation[7]==-.25f && draw.depthWrite,
        "rigged actual projection clip conversion, separate modelview, animated UV and depth-write captured");
    require(textures==std::vector<std::uint32_t>({301,911}) &&
        samplers==std::vector<std::uint32_t>({17,29}),"rigged shuffled sampler palette captured");
    require(capture(true) && state.normalQueries==0 && draw.fullbright,"rigged FULLBRIGHT retains projection semantics");
    state.failedUniform="projection_matrix";
    require(!capture(false) && diagnostic=="uniform-query:projection_matrix" && state.active==active,
        "rigged actual projection query failure rejects");
    state.failedUniform.clear(); state.uniforms.erase("projection_matrix");
    require(!capture(false) && diagnostic=="missing-uniform:projection_matrix",
        "rigged projection absence rejects without invented combined MVP");
    std::cout<<"[PASS] Rigged GL capture mocks: actual projection/modelview, optimized normal skipped, animated UV, depth-write and sampler state"<<std::endl;
}
struct SkinFixture
{
    Fixture mesh;
    bool skinned=true;
    AlphaBlendDrawSource source(Id id) const
    {
        auto result=mesh.source(id); result.geometry.skinned=skinned; return result;
    }
};
SkinFixture hair(bool fullbright=true,float phase=0)
{
    SkinFixture result; result.mesh=fixture(9501,.2f);
    for(auto& v:result.mesh.vertices)
    {
        v.position[0]*=.5f; v.position[1]*=.5f;
        v.normal={{1,0,1}}; v.color={{255,255,255,128}};
        v.weights={{.25f,1.75f,109.f,0}}; // zero influence may name an absent joint
    }
    const std::array<V4,4> pixels{{{{.8f,.2f,.4f,1}},{{.1f,.7f,.2f,0}},
        {{.4f,.3f,.9f,.5f}},{{.6f,.8f,.1f,1}}}};
    std::memcpy(result.mesh.texture.mips[0].bytes.data(),pixels.data(),sizeof(pixels));
    result.mesh.texture.revision=skyTextureContentRevision(result.mesh.texture);
    result.mesh.state.minimumAlpha=.1f; result.mesh.state.fullbright=fullbright;
    result.mesh.state.depthWrite=true; result.mesh.state.cullMode=AlphaBlendCullMode::None;
    result.mesh.animation[3]=phase;
    result.mesh.pose.skin.joints={{{1,0,0,-.5f, 0,.5f,0,0, 0,0,1,.1f}},
        {{.5f,0,0,.5f, 0,1,0,.25f, 0,0,2,.2f}}};
    result.mesh.pose.modelView[3]=-.0625f;
    result.mesh.pose.modelView[7]=-.1875f;
    result.mesh.pose.modelView[11]=.075f;
    // Rigged modelViewProjection carries the actual projection matrix.
    result.mesh.pose.modelViewProjection[0]=1.25f;
    result.mesh.pose.modelViewProjection[5]=1.5f;
    result.mesh.pose.modelViewProjection[10]=.5f;
    result.mesh.pose.modelViewProjection[11]=.025f;
    return result;
}
AlphaBlendSnapshot skinSnapshot(const std::vector<SkinFixture>& inputs)
{
    std::vector<AlphaBlendDrawSource> sources;
    for(std::size_t n=0;n<inputs.size();++n) sources.push_back(inputs[n].source(9601+n));
    AlphaBlendSnapshot packet;
    require(packet.capture({9401,1,9701,1},sources.data(),sources.size())==GrassCheck::Ready,
        "rigged alpha deep-owned source admission");
    return packet;
}
GrassFrameView skinView(const std::vector<SkinFixture>& inputs)
{
    GrassFrameView result; result.width=result.height=extent;
    for(const auto& input:inputs) result.matrices.push_back(input.mesh.pose);
    return result;
}
Image readTarget(ID3D12Device* device,Target& target,CloudCommandContext& commands)
{
    target.forReadback(commands.list()); CloudReadback rgb,depth;
    require(SUCCEEDED(rgb.create(device,target.color.Get(),extent,extent)) &&
        SUCCEEDED(rgb.record(commands.list(),target.color.Get())) &&
        SUCCEEDED(depth.create(device,target.depth.Get(),extent,extent)) &&
        SUCCEEDED(depth.record(commands.list(),target.depth.Get())),"rigged HDR/depth readback");
    require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"rigged native fence retired");
    Image result;
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
        require(SUCCEEDED(rgb.copyRgbaPixel(x,y,result.pixels[y*extent+x])) &&
            SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[y*extent+x])),"rigged readback pixel");
    return result;
}
Image renderSkin(ID3D12Device* device,ID3D12CommandQueue* queue,
    const std::vector<SkinFixture>& inputs,bool occluder=false,bool destroyInputs=false)
{
    auto producer=inputs; auto packet=skinSnapshot(producer); auto camera=skinView(producer);
    AlphaBlendSceneRecorder recorder; std::string diagnostics;
    require(SUCCEEDED(recorder.create(device,packet,camera,TerrainLightingParameters{},&diagnostics)),
        "rigged native recorder pipeline");
    require(recorder.riggedCount()==static_cast<std::size_t>(std::count_if(inputs.begin(),inputs.end(),
        [](const auto& input){return input.skinned;})),"rigged native draw count");
    if(destroyInputs)
    {
        for(auto& input:producer) { input.mesh.pose.skin.joints.clear(); input.mesh.vertices={}; input.mesh.texture={}; }
        packet.clear(); camera={}; producer.clear(); producer.shrink_to_fit();
    }
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"rigged command begin");
    target.clear(commands.list(),{{.125f,.25f,.375f,.75f}},occluder);
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),
        "rigged draw into native opaque target");
    return readTarget(device,target,commands);
}
void skinOracle(const Image& image,bool fullbright,float phase,bool occluder,bool staticBehind=false)
{
    unsigned survivors=0,holes=0,occluded=0,deformed=0;
    const std::array<V4,4> texture{{{{.8f,.2f,.4f,1}},{{.1f,.7f,.2f,0}},
        {{.4f,.3f,.9f,.5f}},{{.6f,.8f,.1f,1}}}};
    const V4 clear{{.125f,.25f,.375f,.75f}};
    // Independently weighted affine: .25*joint0 + .75*joint1.
    const float normalZ=1.75f/std::sqrt(.625f*.625f+1.75f*1.75f);
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
    {
        const float nx=2.f*(x+.5f)/extent-1,ny=1-2.f*(y+.5f)/extent;
        const float px=(nx/1.25f-.1875f)/.625f,py=(ny/1.5f)/.875f;
        const bool covered=std::fabs(px)<.5f && std::fabs(py)<.5f;
        V4 expected=clear; float expectedDepth=occluder && x<extent/2?.2f:1.f;
        bool drawn=false;
        if(covered)
        {
            const float u=px+.5f+phase,v=py+.5f;
            const auto wrap=[](float value) { const int i=static_cast<int>(std::floor(value*2)); return (i%2+2)%2; };
            const auto tap=texture[wrap(v)*2+wrap(u)]; const float a=tap[3]*128/255.f;
            if((fullbright?tap[3]:a)>=.1f)
            {
                if(expectedDepth<.325f) ++occluded;
                else
                {
                    V4 shaded{{linear(tap[0]),linear(tap[1]),linear(tap[2]),a}};
                    if(!fullbright) for(unsigned c=0;c<3;++c) shaded[c]*=normalZ;
                    for(unsigned c=0;c<3;++c) expected[c]=shaded[c]*a+clear[c]*(1-a);
                    expected[3]=clear[3]*(1-a); expectedDepth=.325f; drawn=true; ++survivors;
                    if(std::fabs(nx)>.5f || std::fabs(ny)>.5f) ++deformed;
                }
            }
            else ++holes;
        }
        if(staticBehind && expectedDepth>=.9f)
        {
            expected={{linear(.2f),linear(.4f),linear(.8f),0}}; expectedDepth=.9f;
        }
        for(unsigned c=0;c<4;++c) close(image.pixel(x,y)[c],expected[c],"analytical weighted alpha pixel",.003f);
        close(image.depth[y*extent+x],expectedDepth,"analytical weighted native depth",.00001f);
        (void)drawn;
    }
    require(survivors>8 && holes>4 && deformed>0,"oracle proves deformed silhouette and texture alpha holes");
    if(occluder) require(occluded>4,"oracle proves native opaque depth occlusion");
}
void riggedAdmission(ID3D12Device* device)
{
    auto input=hair(); auto packet=skinSnapshot({input}); auto camera=skinView({input});
    AlphaBlendSceneRecorder recorder; std::string diagnostic;
    camera.matrices[0].skin.joints.resize(1);
    require(recorder.create(device,packet,camera,TerrainLightingParameters{},&diagnostic)==E_INVALIDARG &&
        diagnostic.find("skin-weight-palette-reference")!=std::string::npos && !recorder.ready(),
        "actual one-joint palette rejects a positive joint1 influence");
    camera=skinView({input});
    require(SUCCEEDED(recorder.create(device,packet,camera,TerrainLightingParameters{},&diagnostic)),
        "invalid skin admission records no attempted GPU generation");
    AlphaBlendSceneRecorder missing; camera.matrices[0].skin.joints.clear();
    require(missing.create(device,packet,camera,TerrainLightingParameters{},&diagnostic)==E_INVALIDARG,
        "rigged alpha refuses absent palette");
    input.skinned=false; packet=skinSnapshot({input}); camera=skinView({input}); AlphaBlendSceneRecorder extraneous;
    require(extraneous.create(device,packet,camera,TerrainLightingParameters{})==E_INVALIDARG,
        "static alpha refuses a rigged matrix packet");
    input=hair(); camera=skinView({input}); camera.matrices[0].skin.joints.resize(111);
    packet=skinSnapshot({input}); AlphaBlendSceneRecorder oversized;
    require(oversized.create(device,packet,camera,TerrainLightingParameters{})==E_INVALIDARG,
        "joint palette above stock110 maximum rejects");
    camera=skinView({input}); camera.matrices[0].skin.joints[0][0]=std::numeric_limits<float>::infinity();
    AlphaBlendSceneRecorder nonfinite;
    require(nonfinite.create(device,packet,camera,TerrainLightingParameters{})==E_INVALIDARG,"nonfinite palette rejects");
    for(auto& vertex:input.mesh.vertices) vertex.weights={{0,1,109,0}};
    auto source=input.source(9601);
    require(packet.capture({9401,1,9701,1},&source,1)==GrassCheck::InvalidData && !packet.ready(),
        "integer-only skin weights reject atomically");
    std::cout<<"[PASS] Rigged alpha ownership/admission: actual palette references, zero lanes,110 limit, finite matrices, atomic invalid weights"<<std::endl;
}
SkinFixture flat(Id id,V4 color,bool rigged)
{
    SkinFixture result; result.mesh=fixture(id,.5f); result.skinned=rigged;
    constant(result.mesh,color); result.mesh.state.fullbright=true;
    result.mesh.state.cullMode=AlphaBlendCullMode::None;
    for(auto& vertex:result.mesh.vertices) { vertex.color={{255,255,255,255}}; vertex.weights={{.25f,1.75f,0,0}}; }
    if(rigged) result.mesh.pose.skin.joints={{{1,0,0,0,0,1,0,0,0,0,1,0}},{{1,0,0,0,0,1,0,0,0,0,1,0}}};
    return result;
}
void rangeOrdering(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const std::vector<SkinFixture> a{flat(9801,{{.8f,.1f,.1f,.3f}},true),
        flat(9802,{{.1f,.1f,.9f,.4f}},false),flat(9803,{{.4f,.6f,.1f,.6f}},true)};
    const std::vector<SkinFixture> b{flat(9804,{{.1f,.7f,.1f,.5f}},false)};
    auto first=std::make_unique<AlphaBlendSceneRecorder>(),second=std::make_unique<AlphaBlendSceneRecorder>();
    require(SUCCEEDED(first->create(device,skinSnapshot(a),skinView(a),TerrainLightingParameters{})) &&
        SUCCEEDED(second->create(device,skinSnapshot(b),skinView(b),TerrainLightingParameters{})),"range resource banks");
    Target target,other; target.create(device); other.create(device); CloudCommandContext commands,otherCommands;
    require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()) &&
        SUCCEEDED(otherCommands.create(device,queue)) && SUCCEEDED(otherCommands.begin()),"range command contexts");
    target.clear(commands.list(),{{.125f,.25f,.375f,.75f}},false);
    require(FAILED(first->recordRange(commands.list(),target.color.Get(),target.depth.Get(),extent,extent,3,1)) &&
        FAILED(first->recordRange(commands.list(),target.color.Get(),target.depth.Get(),extent,extent,0,0)) &&
        !first->recorded(),"invalid ranges reject before uploads");
    require(SUCCEEDED(first->recordRange(commands.list(),target.color.Get(),target.depth.Get(),extent,extent,0,1)) &&
        first->recorded(),"first range admits one upload generation");
    require(FAILED(first->recordRange(commands.list(),target.color.Get(),target.depth.Get(),extent,extent,0,1)),
        "duplicate range rejects before commands");
    require(FAILED(first->recordRange(commands.list(),other.color.Get(),other.depth.Get(),extent,extent,1,1)) &&
        FAILED(first->recordRange(otherCommands.list(),target.color.Get(),target.depth.Get(),extent,extent,1,1)),
        "range target/list changes reject without consuming draw");
    require(SUCCEEDED(second->record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)) &&
        SUCCEEDED(first->recordRange(commands.list(),target.color.Get(),target.depth.Get(),extent,extent,1,2)),
        "interleaved families rebind root SRV, heaps, constants, vertices and state");
    require(FAILED(first->record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"full replay after ranges rejects");
    require(SUCCEEDED(otherCommands.list()->Close()),"unused range validation list closed");
    const auto image=readTarget(device,target,commands);
    V4 expected{{.125f,.25f,.375f,.75f}};
    for(const auto* input:{&a[0],&b[0],&a[1],&a[2]})
    {
        V4 tap{}; std::memcpy(tap.data(),input->mesh.texture.mips[0].bytes.data(),16);
        for(unsigned c=0;c<3;++c) tap[c]=linear(tap[c]);
        expected=composite(tap,expected,input->mesh.state);
    }
    for(const auto& pixel:image.pixels) for(unsigned c=0;c<4;++c)
        close(pixel[c],expected[c],"interleaved run ordering oracle",.003f);
    // Exercise the actual parent run tape with one bank for each family.
    first=std::make_unique<AlphaBlendSceneRecorder>(); second=std::make_unique<AlphaBlendSceneRecorder>();
    require(SUCCEEDED(first->create(device,skinSnapshot(a),skinView(a),TerrainLightingParameters{})) &&
        SUCCEEDED(second->create(device,skinSnapshot(b),skinView(b),TerrainLightingParameters{})),"ordered run resource banks");
    OrderedAlphaSceneRecording ordered;
    require(ordered.append(std::move(first),std::move(second),{{AlphaShaderFamily::Simple,0,1},
        {AlphaShaderFamily::LegacyMaterial,0,1},{AlphaShaderFamily::Simple,1,2}}),"sorted family run tape admission");
    Target sorted; sorted.create(device); CloudCommandContext sortedCommands;
    require(SUCCEEDED(sortedCommands.create(device,queue)) && SUCCEEDED(sortedCommands.begin()),"sorted native commands");
    sorted.clear(sortedCommands.list(),{{.125f,.25f,.375f,.75f}},false);
    require(SUCCEEDED(ordered.record(sortedCommands.list(),sorted.color.Get(),sorted.depth.Get(),extent,extent)),"sorted family replay");
    const auto sortedImage=readTarget(device,sorted,sortedCommands);
    for(const auto& pixel:sortedImage.pixels) for(unsigned c=0;c<4;++c)
        close(pixel[c],expected[c],"parent ordered run tape oracle",.003f);
    std::cout<<"[PASS] Alpha range banks: one upload per family, exact interleave, mixed skin/static palettes, invalid/duplicate/list/target rejection"<<std::endl;
}
}
int main()
{
    riggedGlCapture();
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"rigged debug layer");
    debug->EnableDebugLayer(); Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"rigged DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
        IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n)
    {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) &&
            SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"rigged hardware device"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages)),"rigged debug queue");
    D3D12_COMMAND_QUEUE_DESC qd={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue))),"rigged direct queue");
    riggedAdmission(device.Get());
    for(bool fullbright:{true,false}) for(float phase:{0.f,.5f})
    {
        const auto image=renderSkin(device.Get(),queue.Get(),{hair(fullbright,phase)},false,true);
        skinOracle(image,fullbright,phase,false);
        const auto occluded=renderSkin(device.Get(),queue.Get(),{hair(fullbright,phase)},true,true);
        skinOracle(occluded,fullbright,phase,true);
    }
    auto maximum=hair();
    const auto pair=maximum.mesh.pose.skin.joints;
    maximum.mesh.pose.skin.joints.resize(110);
    maximum.mesh.pose.skin.joints[109]=pair[0]; maximum.mesh.pose.skin.joints[108]=pair[1];
    for(auto& vertex:maximum.mesh.vertices) vertex.weights={{110.25f,108.75f,0,0}};
    skinOracle(renderSkin(device.Get(),queue.Get(),{maximum},false,true),true,0,false);
    auto negative=hair();
    for(auto& vertex:negative.mesh.vertices) vertex.weights={{-.75f,1.75f,0,0}};
    skinOracle(renderSkin(device.Get(),queue.Get(),{negative},false,true),true,0,false);
    auto background=flat(9901,{{.2f,.4f,.8f,1}},false);
    for(auto& vertex:background.mesh.vertices) vertex.position[2]=.9f;
    background.mesh.state.depthWrite=true;
    skinOracle(renderSkin(device.Get(),queue.Get(),{hair(),background},false,true),true,0,false,true);
    std::cout<<"[PASS] Rigged SIMPLE/FULLBRIGHT analytical GPU oracle: two-joint weighted deformation, endpoint normals, animated UV, alpha holes, native depth, caller destruction"<<std::endl;
    rangeOrdering(device.Get(),queue.Get());
    for(UINT64 n=0;n<messages->GetNumStoredMessages();++n)
    {
        SIZE_T bytes=0; messages->GetMessage(n,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(messages->GetMessage(n,message,&bytes)),"rigged diagnostic read");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION)
        { std::cerr<<message->pDescription<<std::endl; require(false,"rigged debug errors/corruption"); }
    }
    std::cout<<"[PASS] Rigged alpha and ordered ranges D3D12 debug: no errors/corruption"<<std::endl;
}
