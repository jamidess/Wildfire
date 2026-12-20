// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace grass_orientation_test
{
namespace base=impostor_test;namespace inputs=orientation_test;namespace vertex=vertex_replay;namespace raster=raster_replay;namespace json=boost::json;
using namespace firedodo_native;template<class T> using Com=Microsoft::WRL::ComPtr<T>;using Pixel=std::array<float,4>;
struct Plan {unsigned width,height,seed,generation;};
constexpr std::array<Plan,4> plans{{{7,5,1,1},{7,5,2,1},{9,3,3,2},{1,7,4,3}}};
static unsigned checks=0;
static void check(bool value,const char* label) {++checks;require(value,label);}
static unsigned code(unsigned x,unsigned y,unsigned plane,unsigned lane,unsigned seed)
{const auto value=((x+1)*17+(y+1)*29+(plane+1)*37+(lane+1)*43+seed*7)%251+1;return value==128?129:value;}
static float depth(unsigned x,unsigned y,unsigned seed)
{return float(((x+1)*3+(y+1)*5+seed*7)%127+1)/256.f;}
static float value(DXGI_FORMAT format,unsigned x,unsigned y,unsigned plane,unsigned lane,unsigned seed)
{
    const unsigned n=code(x,y,plane,lane,seed);
    if(format==DXGI_FORMAT_R8G8B8A8_UNORM)return float((n*255+128)/256)/255.f;
    if(format==DXGI_FORMAT_R16G16B16A16_UNORM)return float((n*65535+128)/256)/65535.f;
    require(format==DXGI_FORMAT_R32G32B32A32_FLOAT||format==DXGI_FORMAT_R16G16B16A16_FLOAT,"bounded diagnostic pattern format");
    return float(n)/256.f;
}
struct Image {unsigned width=0,height=0;std::vector<std::vector<Pixel>> color;std::vector<float> z;};
static Image expected(const TerrainPipelineConfig& config,const Plan& plan,bool mirrored)
{
    Image result;result.width=plan.width;result.height=plan.height;result.color.resize(config.targets(),std::vector<Pixel>(plan.width*plan.height));result.z.resize(plan.width*plan.height);
    for(unsigned y=0;y<plan.height;++y)for(unsigned x=0;x<plan.width;++x) {const auto at=y*plan.width+x,sourceY=mirrored?plan.height-1-y:y;
        for(unsigned plane=0;plane<config.targets();++plane)for(unsigned lane=0;lane<4;++lane)result.color[plane][at][lane]=value(config.format(plane),x,sourceY,plane,lane,plan.seed);
        result.z[at]=depth(x,sourceY,plan.seed);}
    return result;
}
static std::uint64_t differences(const Image& a,const Image& b)
{
    require(a.width==b.width&&a.height==b.height&&a.color.size()==b.color.size()&&a.z.size()==b.z.size(),"comparison retains complete original extent and every plane");std::uint64_t result=0;
    for(unsigned at=0;at<a.z.size();++at) {bool changed=vertex::bits(a.z[at])!=vertex::bits(b.z[at]);
        for(unsigned plane=0;plane<a.color.size();++plane)for(unsigned lane=0;lane<4;++lane) {require(std::isfinite(a.color[plane][at][lane])&&std::isfinite(b.color[plane][at][lane]),"all compared color pixels finite");changed|=vertex::bits(a.color[plane][at][lane])!=vertex::bits(b.color[plane][at][lane]);}
        require(std::isfinite(a.z[at])&&std::isfinite(b.z[at]),"all compared depth pixels finite");result+=changed;}
    return result;
}
static TerrainPipelineConfig config(unsigned profile)
{TerrainPipelineConfig result;result.layout=profile==0?CloudTargetLayout::FloatDiagnostic:CloudTargetLayout::ViewerHDR;result.emissive=profile!=1;return result;}
static std::string shader()
{
    return R"(
cbuffer Pattern:register(b0){uint seed;};
float4 vs(uint id:SV_VertexID):SV_Position {float2 p[3]={float2(-1,-1),float2(-1,3),float2(3,-1)};return float4(p[id],.5,1);}
float4 pattern(uint2 p,uint plane){float4 result;[unroll]for(uint lane=0;lane<4;++lane){uint n=((p.x+1)*17+(p.y+1)*29+(plane+1)*37+(lane+1)*43+seed*7)%251+1;result[lane]=float(n==128?129:n)/256.;}return result;}
struct Out {float4 diffuse:SV_Target0;float4 specular:SV_Target1;float4 normal:SV_Target2;
#ifdef PATTERN_EMISSIVE
float4 emissive:SV_Target3;
#endif
float depth:SV_Depth;};
Out ps(float4 position:SV_Position){uint2 p=uint2(position.xy);Out result;result.diffuse=pattern(p,0);result.specular=pattern(p,1);result.normal=pattern(p,2);
#ifdef PATTERN_EMISSIVE
result.emissive=pattern(p,3);
#endif
result.depth=float(((p.x+1)*3+(p.y+1)*5+seed*7)%127+1)/256.;return result;}
)";
}
static Com<ID3DBlob> compile(const std::string& text,const char* entry,const char* profile,bool emissive)
{
    const D3D_SHADER_MACRO defines[]={{"PATTERN_EMISSIVE","1"},{nullptr,nullptr}};Com<ID3DBlob> result,error;
    const auto hr=D3DCompile(text.data(),text.size(),"grass-orientation-independent-pattern",emissive?defines:nullptr,nullptr,entry,profile,D3DCOMPILE_ENABLE_STRICTNESS,0,&result,&error);
    if(FAILED(hr)&&error)std::cerr.write(static_cast<const char*>(error->GetBufferPointer()),static_cast<std::streamsize>(error->GetBufferSize()));require(SUCCEEDED(hr),"independent bounded GPU pattern shader compiles");return result;
}
static void cpu()
{
    const std::array<float,16> matrix{{1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16}};
    for(auto mode:{TexturedMeshMode::GrassMask,TexturedMeshMode::OpaqueSimple,TexturedMeshMode::AlphaMask}) {
        const bool mirror=mode==TexturedMeshMode::AlphaMask;check(grassNativeMirroredRaster(mode)==mirror,"only actual AlphaMask selects GL numerical window Y");
        const auto changed=grassRasterProjection(matrix,mirror);for(unsigned lane=0;lane<16;++lane)check(changed[lane]==(mirror&&lane>=4&&lane<8?-matrix[lane]:matrix[lane]),"orientation changes only copied projection Y row");
        check(grassRasterFrontCounterClockwise(mirror)==!mirror,"projection reflection compensates winding");}
    GrassRasterOrientation fresh;check(!fresh.inputsHeld()&&fresh.output(0)==nullptr&&fresh.depthOutput()==nullptr&&fresh.retireInputs()==S_OK&&fresh.descriptorHeapBuilds()==0&&fresh.descriptorViewWrites()==0,"default orientation has no outputs, descriptor work or retained inputs");
    for(unsigned profile=0;profile<3;++profile) {const auto selected=config(profile);for(unsigned slot=0;slot<=selected.targets();++slot)check(grassOrientationSourcePlane(selected.targets(),slot)==(slot==3?selected.targets():slot==4?3:slot),"D32 and optional emissive use independent exact physical plane mapping");
        for(const auto& plan:plans) {const auto a=expected(selected,plan,false),b=expected(selected,plan,true);check(differences(a,a)==0&&differences(a,b)>0,"all-pixel patterns are asymmetric and exact self-comparison detects reflection");auto bad=b;std::swap(bad.color[0],bad.color[1]);check(differences(b,bad)>0,"per-role patterns detect swapped color planes");if(selected.emissive){bad=b;for(auto& p:bad.color[3])p={};check(differences(b,bad)==plan.width*plan.height,"nonzero fourth plane detects missing emissive at every pixel");}}
        check(differences(expected(selected,{1,7,5,3},true),expected(selected,{1,7,6,3},true))==7,"separate same-size source ownership controls change every color/depth pixel");
        (void)compile(shader(),"vs","vs_5_0",selected.emissive);(void)compile(shader(),"ps","ps_5_0",selected.emissive);}
    std::cout<<"PASS: grass orientation CPU="<<checks<<" profiles=3 frames=12 devices=0 GLContexts=0\n";
}
struct Pattern {
    Com<ID3D12RootSignature> root;Com<ID3D12PipelineState> pipeline;Com<ID3DBlob> vs,ps;
    void create(ID3D12Device* device,const TerrainPipelineConfig& selected) {
        const auto text=shader();vs=compile(text,"vs","vs_5_0",selected.emissive);ps=compile(text,"ps","ps_5_0",selected.emissive);
        D3D12_ROOT_PARAMETER parameter{};parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;parameter.Constants={0,0,1};parameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        const D3D12_ROOT_SIGNATURE_DESC layout{1,&parameter,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};Com<ID3DBlob> serialized,error;
        require(SUCCEEDED(D3D12SerializeRootSignature(&layout,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error))&&SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root))),"independent native pattern root");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};state.pRootSignature=root.Get();state.VS={vs->GetBufferPointer(),vs->GetBufferSize()};state.PS={ps->GetBufferPointer(),ps->GetBufferSize()};state.SampleMask=UINT_MAX;state.SampleDesc.Count=1;state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;state.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;state.RasterizerState.DepthClipEnable=TRUE;state.BlendState.IndependentBlendEnable=TRUE;state.NumRenderTargets=selected.targets();
        for(unsigned plane=0;plane<selected.targets();++plane){state.RTVFormats[plane]=selected.format(plane);auto& blend=state.BlendState.RenderTarget[plane];blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;}
        state.DSVFormat=DXGI_FORMAT_D32_FLOAT;state.DepthStencilState.DepthEnable=TRUE;state.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        require(SUCCEEDED(device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline))),"actual independent all-plane pattern PSO");
    }
    void record(ID3D12GraphicsCommandList* list,TerrainTargetSet& target,const TerrainPipelineConfig& selected,const Plan& plan,bool fresh) {
        std::array<D3D12_CPU_DESCRIPTOR_HANDLE,4> rtvs{};for(unsigned plane=0;plane<target.planes();++plane){const bool z=plane==selected.targets();if(!fresh)base::transition(list,target.resource(plane),D3D12_RESOURCE_STATE_COPY_SOURCE,z?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET);if(!z)rtvs[plane]=target.rtv(plane);}
        const auto dsv=target.dsv();list->OMSetRenderTargets(selected.targets(),rtvs.data(),FALSE,&dsv);list->SetGraphicsRootSignature(root.Get());list->SetPipelineState(pipeline.Get());list->SetGraphicsRoot32BitConstants(0,1,&plan.seed,0);
        const D3D12_VIEWPORT viewport{0,0,float(plan.width),float(plan.height),0,1};const D3D12_RECT scissor{0,0,static_cast<LONG>(plan.width),static_cast<LONG>(plan.height)};list->RSSetViewports(1,&viewport);list->RSSetScissorRects(1,&scissor);list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);list->DrawInstanced(3,1,0,0);
        for(unsigned plane=0;plane<target.planes();++plane)base::transition(list,target.resource(plane),plane==selected.targets()?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    }
};
struct Reads {
    std::array<CloudReadback,5> planes;unsigned count=0,width=0,height=0;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,const std::array<ID3D12Resource*,5>& resources,unsigned colors,unsigned w,unsigned h) {
        count=colors+1;width=w;height=h;for(unsigned plane=0;plane<count;++plane)require(SUCCEEDED(planes[plane].create(device,resources[plane],w,h))&&SUCCEEDED(planes[plane].record(list,resources[plane])),"full raw observation retains every color/depth pixel");}
    Image read() {
        Image result;result.width=width;result.height=height;result.color.resize(count-1,std::vector<Pixel>(width*height));result.z.resize(width*height);
        for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){const auto at=y*width+x;for(unsigned plane=0;plane<count-1;++plane)require(SUCCEEDED(planes[plane].copyRgbaPixel(x,y,result.color[plane][at])),"full native color observation");require(SUCCEEDED(planes[count-1].copyR32fPixel(x,y,result.z[at])),"full native D32 observation");}return result;
    }
};
static json::object save(raster::Files& files,const std::string& stem,const Image& image)
{json::array colors;for(unsigned plane=0;plane<image.color.size();++plane)colors.push_back(inputs::raw(files,stem+"-color"+std::to_string(plane)+".f32",image.color[plane].data(),image.color[plane].size()*sizeof(Pixel)));return {{"width",image.width},{"height",image.height},{"rows","top-first"},{"colors",colors},{"depth",inputs::raw(files,stem+"-depth.f32",image.z.data(),image.z.size()*sizeof(float))}};}
static std::array<ID3D12Resource*,5> resources(const TerrainTargetSet& targets)
{std::array<ID3D12Resource*,5> result{};for(unsigned at=0;at<targets.planes();++at)result[at]=targets.resource(at);return result;}
static std::array<ID3D12Resource*,5> resources(const GrassRasterOrientation& owner,unsigned colors)
{std::array<ID3D12Resource*,5> result{};for(unsigned at=0;at<colors;++at)result[at]=owner.output(at);result[colors]=owner.depthOutput();return result;}
struct Retirement {
    CloudCommandContext& commands;impostor_two_attachment_test::QueueGate* gate=nullptr;bool submitted=false;
    ~Retirement(){if(!submitted)return;if(gate&&!gate->released)gate->release();if(FAILED(commands.wait(30000)))ExitProcess(2);}
};
static json::object retainSources(raster::Files& files)
{
    json::object result;std::set<std::filesystem::path> seen;std::function<void(std::filesystem::path)> retain;
    retain=[&](std::filesystem::path path){path=std::filesystem::absolute(path).lexically_normal();if(!seen.insert(path).second)return;const auto relative=std::filesystem::relative(path,std::filesystem::current_path());require(relative.native().find(L"..")!=0,"test source closure remains local");const auto data=vertex::read(path,4u*1024u*1024u);result[relative.generic_u8string()]=inputs::raw(files,"source"+std::to_string(seen.size())+"-"+path.filename().u8string(),data.data(),data.size());std::istringstream stream(std::string(data.begin(),data.end()));std::string line;while(std::getline(stream,line)){const auto at=line.find("#include");if(at==std::string::npos)continue;const auto first=line.find('"',at+8);if(first==std::string::npos)continue;const auto last=line.find('"',first+1);if(last==std::string::npos)continue;const auto local=path.parent_path()/std::filesystem::u8path(line.substr(first+1,last-first-1));if(std::filesystem::is_regular_file(local))retain(local);}};
    retain("indra/newview/tests/firedodo_native_grass_orientation_test.cpp");retain("scripts/test_native_grass_orientation.ps1");return result;
}
// Separate additive ownership cases. The original twelve raster fixtures,
// extents, seeds and expected full-plane observations remain unchanged.
static json::array descriptorCacheCases(const std::filesystem::path& output,unsigned profile,ID3D12Device* device,
    const TerrainPipelineConfig& selected,GrassRasterOrientation& owner,Pattern& fill,CloudCommandContext& commands,TerrainTargetSet& previousRaw)
{
    const auto planes=selected.targets()+1;require(SUCCEEDED(owner.retireInputs())&&!owner.inputsHeld()&&owner.descriptorHeapBuilds()==1&&owner.descriptorViewWrites()==plans.size()*planes,"all original records used one heap and refreshed every view");
    previousRaw=TerrainTargetSet{}; // No source owner survives through the cache.
    json::array cases;Image prior;
    for(unsigned at=0;at<2;++at){const Plan plan{1,7,5+at,3};const auto name="profile"+std::to_string(profile)+"-descriptor-replacement"+std::to_string(at);raster::Files files(output/name);files.complete=true;
        auto sourceOwner=std::make_unique<TerrainTargetSet>();require(SUCCEEDED(sourceOwner->prepare(device,selected,plan.width,plan.height))&&SUCCEEDED(commands.begin(fill.pipeline.Get()))&&SUCCEEDED(sourceOwner->reserve(commands.fence(),commands.recordingValue())),"separately owned same-size replacement source has its own exact reservation");fill.record(commands.list(),*sourceOwner,selected,plan,true);Reads rawReads;rawReads.record(device,commands.list(),resources(*sourceOwner),selected.targets(),plan.width,plan.height);
        const auto buildsBefore=owner.descriptorHeapBuilds(),writesBefore=owner.descriptorViewWrites();const auto generationsBefore=owner.generations();const auto rejected=owner.record(commands.list(),*sourceOwner,plan.width+1,plan.height,commands.fence(),commands.recordingValue());
        const bool invalidAtomic=owner.descriptorHeapBuilds()==buildsBefore&&owner.descriptorViewWrites()==writesBefore&&owner.generations()==generationsBefore&&!owner.inputsHeld();require(rejected==E_INVALIDARG&&invalidAtomic,"wrong source extent rejects before heap, views, target generations or input cache mutate");
        require(SUCCEEDED(owner.record(commands.list(),*sourceOwner,plan.width,plan.height,commands.fence(),commands.recordingValue()))&&owner.inputsHeld()&&owner.generations()==3&&owner.descriptorHeapBuilds()==1&&owner.descriptorViewWrites()==(plans.size()+at+1)*planes,"same heap refreshes every current replacement view without depending on source allocation identity");const auto current=resources(owner,selected.targets());Reads reads;reads.record(device,commands.list(),current,selected.targets(),plan.width,plan.height);
        if(FAILED(commands.submit())||FAILED(commands.wait(30000)))ExitProcess(2);const auto raw=rawReads.read(),actual=reads.read();const auto rawMismatch=differences(raw,expected(selected,plan,false)),mismatch=differences(actual,expected(selected,plan,true));const auto stalePixels=at?differences(actual,prior):0;
        require(rawMismatch==0&&mismatch==0&&(!at||stalePixels==plan.width*plan.height),"every replacement color/depth pixel matches new source and the old-source control differs everywhere");const auto buildsAfter=owner.descriptorHeapBuilds(),writesAfter=owner.descriptorViewWrites();require(SUCCEEDED(owner.retireInputs())&&!owner.inputsHeld(),"completed replacement source releases all raw COM references");sourceOwner.reset();require(!owner.inputsHeld()&&owner.descriptorHeapBuilds()==buildsAfter&&owner.descriptorViewWrites()==writesAfter,"destroying a retired source owner leaves reusable heap storage without input references or hidden refresh work");
        const json::object report{{"profile",profile},{"replacement",at},{"width",plan.width},{"height",plan.height},{"seed",plan.seed},{"sourceOwnerDestroyed",true},{"previousSourceOwnerDestroyedBeforeCreation",true},{"raw",save(files,"raw",raw)},{"canonical",save(files,"canonical",actual)},{"rawCPUMismatchPixels",rawMismatch},{"canonicalCPUMismatchPixels",mismatch},{"stalePreviousSourceControlPixels",stalePixels},{"invalidExtentHRESULT",static_cast<std::int64_t>(rejected)},{"invalidExtentCacheUnchanged",invalidAtomic},{"descriptorHeapBuilds",buildsAfter},{"descriptorViewWrites",writesAfter},{"expectedViewWrites",(plans.size()+at+1)*planes},{"orientationGeneration",owner.generations()},{"inputReferencesHeldAfterSourceDestruction",owner.inputsHeld()},{"allPixelsCompared",plan.width*plan.height},{"croppedPixels",0},{"excludedPixels",0},{"toleranceApplied",false}};
        const auto text=json::serialize(report);files.write("report.json",text.data(),text.size());cases.push_back(json::object{{"directory",name},{"measurement",report}});prior=actual;
    }
    return cases;
}
static void gpu(const std::filesystem::path& output)
{
    raster::Files files(output);files.complete=true;const auto sources=retainSources(files);Com<ID3D12Debug> debug;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"real debug layer required");debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory;Com<IDXGIAdapter1> adapter;Com<ID3D12Device> device;require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"real native hardware factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at){DXGI_ADAPTER_DESC1 desc{};require(SUCCEEDED(adapter->GetDesc1(&desc)),"actual adapter metadata");if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))){std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl;break;}adapter.Reset();}
    require(device!=nullptr,"actual hardware required");Com<ID3D12InfoQueue> info;require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"all strict unfiltered native diagnostics retained");legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();D3D12_COMMAND_QUEUE_DESC queueDesc{};Com<ID3D12CommandQueue> queue;require(SUCCEEDED(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue))),"one shared direct queue");
    json::array profiles,descriptorCases;std::uint64_t compared=0;
    for(unsigned profile=0;profile<3;++profile){const auto selected=config(profile);GrassRasterOrientation owner;std::string diagnostic;require(SUCCEEDED(owner.create(device.Get(),selected,&diagnostic))&&owner.descriptorHeapBuilds()==0&&owner.descriptorViewWrites()==0&&!owner.inputsHeld(),"fresh production orientation owner has no descriptor heap, views or input references");Pattern fill;fill.create(device.Get(),selected);CloudCommandContext commands;require(SUCCEEDED(commands.create(device.Get(),queue.Get())),"one command/fence owner per format profile");TerrainTargetSet raw;TerrainOutputSnapshot old;Image oldImage;json::array frames;
        for(unsigned frame=0;frame<plans.size();++frame){const auto plan=plans[frame];const auto name="profile"+std::to_string(profile)+"-frame"+std::to_string(frame);raster::Files frameFiles(output/name);frameFiles.complete=true;
            require(SUCCEEDED(owner.retireInputs())&&!owner.inputsHeld(),"prior input references retire before raw reuse or resize");const auto prior=raw.generations();require(SUCCEEDED(raw.prepare(device.Get(),selected,plan.width,plan.height))&&raw.generations()==plan.generation,"raw target generation follows exact extent changes");require(SUCCEEDED(commands.begin(fill.pipeline.Get()))&&SUCCEEDED(raw.reserve(commands.fence(),commands.recordingValue())),"pattern and orientation share exact command reservation");fill.record(commands.list(),raw,selected,plan,prior!=raw.generations());Reads rawReads;rawReads.record(device.Get(),commands.list(),resources(raw),selected.targets(),plan.width,plan.height);
            require(SUCCEEDED(owner.record(commands.list(),raw,plan.width,plan.height,commands.fence(),commands.recordingValue()))&&owner.inputsHeld()&&owner.generations()==plan.generation&&owner.descriptorHeapBuilds()==1&&owner.descriptorViewWrites()==(frame+1)*(selected.targets()+1),"same-list production orientation refreshes every view in one heap across exact reuse/resize generations");const auto current=resources(owner,selected.targets());for(unsigned plane=0;plane<raw.planes();++plane)require(current[plane]&&current[plane]!=raw.resource(plane),"all canonical output roles are private and typed");
            if(!frame){require(SUCCEEDED(old.create(device.Get(),selected,current.data(),raw.planes()))&&SUCCEEDED(old.record(commands.list(),current.data(),raw.planes())),"deep prior snapshot owns the first normalized generation");}
            Reads reads;reads.record(device.Get(),commands.list(),current,selected.targets(),plan.width,plan.height);std::unique_ptr<impostor_two_attachment_test::QueueGate> gate;if(!frame)gate=std::make_unique<impostor_two_attachment_test::QueueGate>(device.Get(),queue.Get());Retirement retirement{commands,gate.get(),false};
            if(FAILED(commands.submit()))ExitProcess(2);retirement.submitted=true;json::value pending=nullptr;
            if(gate){const auto builds=owner.descriptorHeapBuilds(),writes=owner.descriptorViewWrites();const auto retired=owner.retireInputs(),replacement=owner.record(nullptr,raw,plan.width,plan.height,commands.fence(),commands.recordingValue());const bool same=resources(owner,selected.targets())==current,descriptorsSame=owner.descriptorHeapBuilds()==builds&&owner.descriptorViewWrites()==writes;pending=json::object{{"retireHRESULT",static_cast<std::int64_t>(retired)},{"recordHRESULT",static_cast<std::int64_t>(replacement)},{"outputsUnchanged",same},{"inputsHeld",owner.inputsHeld()},{"descriptorHeapBuilds",builds},{"descriptorViewWrites",writes},{"descriptorStateUnchanged",descriptorsSame}};require(retired==E_PENDING&&replacement==E_PENDING&&same&&owner.inputsHeld()&&descriptorsSame,"real held GPU fence rejects retirement and replacement without mutating heap, views or outputs");gate->release();}
            if(FAILED(commands.wait(30000)))ExitProcess(2);retirement.submitted=false;const auto actualRaw=rawReads.read(),actual=reads.read(),cpuRaw=expected(selected,plan,false),cpuCanonical=expected(selected,plan,true);const auto rawMismatch=differences(actualRaw,cpuRaw),mismatch=differences(actual,cpuCanonical);auto reversedRaw=actualRaw;for(unsigned y=0;y<plan.height;++y)for(unsigned x=0;x<plan.width;++x){const auto at=y*plan.width+x,from=(plan.height-1-y)*plan.width+x;reversedRaw.z[at]=actualRaw.z[from];for(unsigned plane=0;plane<selected.targets();++plane)reversedRaw.color[plane][at]=actualRaw.color[plane][from];}
            const auto transportMismatch=differences(actual,reversedRaw),wrongOrientation=differences(actual,actualRaw);auto swapped=actual;std::swap(swapped.color[0],swapped.color[1]);const auto wrongRole=differences(actual,swapped);auto lostFourth=actual;if(selected.emissive)for(auto& p:lostFourth.color[3])p={};const auto fourth=selected.emissive?differences(actual,lostFourth):0;
            const auto record=json::object{{"frame",frame},{"width",plan.width},{"height",plan.height},{"seed",plan.seed},{"rawTargetGeneration",raw.generations()},{"orientationGeneration",owner.generations()},{"raw",save(frameFiles,"raw",actualRaw)},{"canonical",save(frameFiles,"canonical",actual)},{"rawCPUMismatchPixels",rawMismatch},{"canonicalCPUMismatchPixels",mismatch},{"exactRowTransportMismatchPixels",transportMismatch},{"wrongOrientationPixels",wrongOrientation},{"wrongRolePixels",wrongRole},{"missingFourthPixels",fourth},{"pending",pending},{"allPixelsCompared",plan.width*plan.height},{"colorPlanes",selected.targets()},{"croppedPixels",0},{"excludedPixels",0},{"toleranceApplied",false}};const auto text=json::serialize(record);frameFiles.write("report.json",text.data(),text.size());frames.push_back(json::object{{"directory",name},{"measurement",record}});compared+=plan.width*plan.height;
            require(rawMismatch==0&&mismatch==0&&transportMismatch==0&&wrongOrientation>0&&wrongRole>0&&(!selected.emissive||fourth==plan.width*plan.height),"every full raw/canonical plane matches independent exact CPU math and all positive controls are decisive");require(SUCCEEDED(owner.retireInputs())&&!owner.inputsHeld(),"completed producer releases raw references but keeps canonical outputs");if(!frame)oldImage=actual;
        }
        const auto originalRawGenerations=raw.generations();const auto extras=descriptorCacheCases(output,profile,device.Get(),selected,owner,fill,commands,raw);for(const auto& extra:extras)descriptorCases.push_back(extra);
        require(SUCCEEDED(commands.begin()),"retained prior snapshot observation after all target and source owner replacements");std::array<ID3D12Resource*,5> retained{};for(unsigned at=0;at<old.count();++at)retained[at]=old.resource(at);Reads oldReads;oldReads.record(device.Get(),commands.list(),retained,selected.targets(),plans[0].width,plans[0].height);if(FAILED(commands.submit())||FAILED(commands.wait(30000)))ExitProcess(2);const auto oldAfter=oldReads.read();const auto retainedMismatch=differences(oldImage,oldAfter);raster::Files retainedFiles(output/("profile"+std::to_string(profile)+"-retained"));retainedFiles.complete=true;const auto oldProof=save(retainedFiles,"after-resizes",oldAfter);require(retainedMismatch==0,"deep prior snapshot remains bitwise immutable across reuse, both resizes and destroyed source replacements");
        profiles.push_back(json::object{{"profile",profile},{"layout",static_cast<unsigned>(selected.layout)},{"emissive",selected.emissive},{"colorPlanes",selected.targets()},{"frames",frames},{"retainedSnapshot",oldProof},{"retainedSnapshotDirectory","profile"+std::to_string(profile)+"-retained"},{"retainedSnapshotMismatchPixels",retainedMismatch},{"rawGenerations",originalRawGenerations}});
    }
    base::validateDebug();json::array messages;for(UINT64 at=0;at<info->GetNumStoredMessages();++at){SIZE_T size=0;require(SUCCEEDED(info->GetMessage(at,nullptr,&size)),"unfiltered diagnostic extent");std::vector<std::uint8_t> data(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());require(SUCCEEDED(info->GetMessage(at,message,&size)),"unfiltered diagnostic read");messages.push_back(json::object{{"index",at},{"ID",static_cast<unsigned>(message->ID)},{"severity",static_cast<unsigned>(message->Severity)},{"text",message->pDescription}});}
    const auto text=json::serialize(json::object{{"schema","firedodo-native-grass-orientation-regression-v1"},{"technicalStatus","pass"},{"profiles",profiles},{"profileCount",3},{"frameCount",12},{"allPixelsCompared",compared},{"descriptorCacheCases",descriptorCases},{"descriptorCacheFrameCount",6},{"descriptorCachePixelsCompared",42},{"sourceArtifacts",sources},{"unfilteredD3D12Messages",messages},{"graphicsDiagnosticsAccepted",true},{"rawPatternShader",shader()},{"rawPatternFormula","n=((x+1)*17+(y+1)*29+(plane+1)*37+(lane+1)*43+seed*7)%251+1; replace128with129; value=n/256; typed UNORM round-to-nearest; depth=(((x+1)*3+(y+1)*5+seed*7)%127+1)/256"},{"rendererImageInputs",0},{"cropPixels",0},{"excludedPixels",0},{"toleranceApplied",false}});files.write("report.json",text.data(),text.size());std::cout<<"PASS: real grass orientation profiles=3 frames=12 allPixels="<<compared<<" descriptorCacheFrames=6 descriptorCachePixels=42 exactMismatch=0 retainedSnapshotMismatch=0\n";
}
}
