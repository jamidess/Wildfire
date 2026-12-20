// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual source PSOs, CB uploads, triangle GS and atlas paths. Saved GL planes
// and TF words are independent comparisons only; no GL image enters D3D12.
#define FIREDODO_RASTER_REPLAY_NO_MAIN 1
#include "firedodo_impostor_raster_replay_test.cpp"
#undef FIREDODO_RASTER_REPLAY_NO_MAIN
#pragma push_macro("main")
#undef main
#define main rasterIntegrationUnusedMeshMain
#include "firedodo_native_impostor_mesh_attachment_test.cpp"
#undef main
#pragma pop_macro("main")

namespace impostor_raster_gpu_test
{
namespace base=impostor_test;
namespace mesh=impostor_mesh_attachment_test;
namespace replay=raster_replay;
namespace vertex=vertex_replay;
namespace json=boost::json;
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
static unsigned cpuChecks=0,smallPairs=0,metadataPairs=0,fallbackPairs=0,scopeChecks=0,uvPhaseDifference=0,depthOnlyPairs=0;
static unsigned depthOnlyAttachmentProductionPairs=0;
static Com<ID3D12InfoQueue> retainedDebug;
struct GLRecord { GLenum source=0,type=0,severity=0; GLuint id=0; std::string text; };
static std::vector<GLRecord> retainedGL;
static std::uint64_t glCorrectnessIssues=0,glDriverPerformance=0,glOtherNotifications=0;
static bool glRetentionFailure=false;
static void APIENTRY observeGL(GLenum source,GLenum type,GLuint id,GLenum severity,GLsizei length,const GLchar* text,const void*)
{
    // Keep notifications and every driver performance event as well. Driver
    // lazy-state specialization observations are classified separately from
    // GL errors, undefined behavior, high severity and other warning types.
    const bool correctness=type==GL_DEBUG_TYPE_ERROR||type==GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR||
        severity==GL_DEBUG_SEVERITY_HIGH||(severity!=GL_DEBUG_SEVERITY_NOTIFICATION&&type!=GL_DEBUG_TYPE_PERFORMANCE);
    glCorrectnessIssues+=correctness;
    if(type==GL_DEBUG_TYPE_PERFORMANCE&&!correctness) ++glDriverPerformance;
    if(severity==GL_DEBUG_SEVERITY_NOTIFICATION&&type!=GL_DEBUG_TYPE_PERFORMANCE&&!correctness) ++glOtherNotifications;
    try {
        if(retainedGL.size()>=100000) { glRetentionFailure=true; return; }
        GLRecord record; record.source=source; record.type=type; record.id=id; record.severity=severity;
        if(text) record.text.assign(text,length>=0?static_cast<std::size_t>(length):std::strlen(text));
        std::cerr<<"GL retained type="<<type<<" severity="<<severity<<" id="<<id<<" "<<record.text<<'\n';
        retainedGL.push_back(std::move(record));
    } catch(...) { glRetentionFailure=true; }
}
static json::array glMessages()
{
    json::array result;
    for(const auto& record:retainedGL) result.push_back(json::object{{"source",record.source},{"type",record.type},
        {"id",record.id},{"severity",record.severity},{"text",record.text},
        {"classification",record.type==GL_DEBUG_TYPE_PERFORMANCE&&record.severity!=GL_DEBUG_SEVERITY_HIGH?
            "driver-performance-observation":"correctness-or-notification"}});
    return result;
}
static void demand(bool value,const char* label) { vertex::require(value,label); }
static void check(bool value,const char* label) { ++cpuChecks; demand(value,label); }
static void status(HRESULT value,const char* label) { vertex::hr(value,label); }

struct Planes
{
    unsigned width=0,height=0;
    std::array<std::vector<base::Pixel>,3> colors;
    std::vector<float> depth;
};
struct DepthRead
{
    Com<ID3D12Resource> buffer; D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes=0; unsigned width=0,height=0; bool packed=true;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* source,unsigned w,unsigned h)
    {
        width=w; height=h; const auto original=source->GetDesc(); packed=original.Format==DXGI_FORMAT_R24G8_TYPELESS;
        demand(packed||original.Format==DXGI_FORMAT_R32_TYPELESS||original.Format==DXGI_FORMAT_D32_FLOAT,"actual D24 or main D32 readback only");
        device->GetCopyableFootprints(&original,0,1,0,&footprint,nullptr,nullptr,&bytes);
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC desc{}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=bytes;
        desc.Height=desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        status(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&buffer)),"actual source depth readback allocation");
        D3D12_TEXTURE_COPY_LOCATION input{}; input.pResource=source; input.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION output{}; output.pResource=buffer.Get(); output.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; output.PlacedFootprint=footprint;
        list->CopyTextureRegion(&output,0,0,0,&input,nullptr);
    }
    std::vector<float> read() const
    {
        void* mapped=nullptr; const D3D12_RANGE range{0,static_cast<SIZE_T>(bytes)},empty{};
        status(buffer->Map(0,&range,&mapped),"retired source depth map"); std::vector<float> result(std::size_t(width)*height);
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
            const auto* pixel=static_cast<const std::uint8_t*>(mapped)+footprint.Offset+std::size_t(y)*footprint.Footprint.RowPitch+x*4;
            if(packed) { std::uint32_t value=0; std::memcpy(&value,pixel,4); result[std::size_t(y)*width+x]=float(value&0xffffffu)/16777215.f; }
            else std::memcpy(&result[std::size_t(y)*width+x],pixel,4);
        }
        buffer->Unmap(0,&empty); return result;
    }
};
struct Reads
{
    unsigned width=0,height=0; std::array<CloudReadback,3> colors; DepthRead depth;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,const std::array<ID3D12Resource*,3>& resources,
        ID3D12Resource* sourceDepth,unsigned w,unsigned h,D3D12_RESOURCE_STATES colorState,D3D12_RESOURCE_STATES depthState)
    {
        width=w; height=h;
        for(unsigned plane=0;plane<3;++plane) {
            if(colorState!=D3D12_RESOURCE_STATE_COPY_SOURCE) base::transition(list,resources[plane],colorState,D3D12_RESOURCE_STATE_COPY_SOURCE);
            status(colors[plane].create(device,resources[plane],w,h),"actual source material readback allocation");
            status(colors[plane].record(list,resources[plane]),"actual source material readback copy");
            if(colorState!=D3D12_RESOURCE_STATE_COPY_SOURCE) base::transition(list,resources[plane],D3D12_RESOURCE_STATE_COPY_SOURCE,colorState);
        }
        if(depthState!=D3D12_RESOURCE_STATE_COPY_SOURCE) base::transition(list,sourceDepth,depthState,D3D12_RESOURCE_STATE_COPY_SOURCE);
        depth.record(device,list,sourceDepth,w,h);
        if(depthState!=D3D12_RESOURCE_STATE_COPY_SOURCE) base::transition(list,sourceDepth,D3D12_RESOURCE_STATE_COPY_SOURCE,depthState);
    }
    Planes read() const
    {
        Planes result; result.width=width; result.height=height;
        for(unsigned plane=0;plane<3;++plane) {
            std::vector<float> words; status(colors[plane].copyRgba32f(words),"retired actual source complete material plane");
            demand(words.size()==std::size_t(width)*height*4,"all source material pixels retained exactly once");
            result.colors[plane].resize(std::size_t(width)*height);
            static_assert(sizeof(base::Pixel)==sizeof(float)*4,"raw material pixel layout");
            std::memcpy(result.colors[plane].data(),words.data(),words.size()*sizeof(float));
        }
        result.depth=depth.read(); return result;
    }
};
template<class Owner> static void retire(Owner& owner)
{
    const auto submitted=owner.submit();
    if(FAILED(submitted)||FAILED(owner.wait(30000))) {
        std::cerr<<"FAIL: actual source retirement uncertain; preserving submitted owners by process termination\n"<<std::flush;
        ExitProcess(2);
    }
}
static Planes avatar(ID3D12Device* device,ID3D12CommandQueue* queue,const AvatarSnapshot& source,const AvatarFrameView& view,
    DXGI_FORMAT format,float expectedPacked)
{
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=false;
    AvatarRenderer owner; std::string diagnostic;
    status(owner.create(device,queue,config,source,&diagnostic,format),diagnostic.empty()?"actual production avatar renderer creation":diagnostic.c_str());
    status(owner.record(source,view),"actual production avatar renderer records original indexed draws");
    demand(owner.sourceRasterViewport()==expectedPacked,"actual renderer CB upload proves expected optional raster activation");
    demand(owner.sourceRasterMode()==(format==DXGI_FORMAT_D24_UNORM_S8_UINT?
        selectImpostorAvatarSourceRaster(source,view).mode:ImpostorAvatarRasterMode::Disabled),"actual renderer exposes its typed depth/snap selection");
    Reads reads; reads.record(device,owner.readbackCommands(),{{owner.output(0),owner.output(1),owner.output(2)}},owner.depthOutput(),
        view.width,view.height,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    retire(owner); return reads.read();
}
static base::Produced atlas(ID3D12Device* device,ID3D12CommandQueue* queue,const ImpostorGenerationSource& source,float expectedPacked)
{
    NativeImpostorAtlas owner; std::string diagnostic;
    status(owner.create(device,queue,source,&diagnostic),diagnostic.empty()?"actual production native atlas creation":diagnostic.c_str());
    status(owner.record(),"actual production native atlas records source and terminal mask");
    demand(owner.sourceRasterViewport()==expectedPacked,"actual atlas renderer CB upload proves expected optional raster activation");
    demand(owner.sourceRasterMode()==selectImpostorAvatarSourceRaster(source.avatar,source.view).mode,
        "actual attachment atlas exposes avatar-only typed raster selection");
    Reads reads; reads.record(device,owner.readbackCommands(),{{owner.output(0),owner.output(1),owner.output(2)}},owner.depthOutput(),
        source.view.width,source.view.height,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,owner.depthOutputState());
    retire(owner); const auto pixels=reads.read(); base::Produced result; result.image=owner.image();
    demand(result.image.valid()&&pixels.depth.size()==base::side*base::side,"retired small source native atlas lease");
    for(unsigned plane=0;plane<3;++plane) std::copy(pixels.colors[plane].begin(),pixels.colors[plane].end(),result.pixels.planes[plane].begin());
    std::copy(pixels.depth.begin(),pixels.depth.end(),result.pixels.depth.begin()); return result;
}
static void metadata(AvatarDrawMatrices& pose)
{
    // Explicit authored-fixture adaptation, matching the independent stock
    // oracle's original GL upload. This does not upgrade decoded v1 evidence.
    for(unsigned lane=0;lane<4;++lane) pose.sourceProjectionGLZ[lane]=2*pose.modelViewProjection[8+lane]-pose.modelViewProjection[12+lane];
    pose.hasSourceProjectionGLZ=true; pose.sourceRasterSubpixelBits=8;
    demand(validImpostorAvatarRasterProjection(pose),"authored fixture GL projection has exact forward correspondence");
}
static void metadata(AvatarFrameView& view) { for(auto& pose:view.matrices) metadata(pose); }
static std::vector<base::Fixture> authored(unsigned phase=0,bool alpha=true)
{
    auto body=base::flatBody(.72f,alpha); body.state.minimumAlpha=0;
    for(auto& vertex:body.vertices) { vertex.position[0]*=.63f; vertex.position[1]*=.63f; vertex.normal={{0,0,1}}; }
    if(alpha) body.activeCloth();
    body.image=frozen_pbr::texture(58001,{{.2f,.4f,.7f,1}});
    auto eye=base::Fixture(false,false,phase); eye.pose.modelViewProjection[10]=0; eye.pose.modelViewProjection[11]=.35f;
    for(auto& vertex:eye.vertices) { vertex.position[0]=vertex.position[0]*.15f+.35f; vertex.position[1]=vertex.position[1]*.15f+.35f; vertex.normal={{0,0,1}}; }
    eye.image=frozen_pbr::texture(58002,{{.9f,.1f,.2f,1},{.1f,.8f,.3f,1},{.2f,.3f,.9f,1},{.8f,.7f,.1f,1}},2,2);
    std::vector<base::Fixture> result{eye,body};
    if(alpha) for(unsigned part=0;part<2;++part) {
        auto cutout=base::flatBody(part?.25f:.45f); cutout.state.scope=AvatarDrawScope::ImpostorGeneration;
        cutout.state.transparentBody=true; cutout.state.minimumAlpha=.2f;
        cutout.pose.textureMatrix[3]=phase?.5f:0.f; cutout.pose.textureMatrix[7]=phase?.5f:0.f;
        for(auto& vertex:cutout.vertices) { vertex.position[0]=vertex.position[0]*.26f+(part?.15f:-.15f); vertex.position[1]=vertex.position[1]*.26f+.13f; vertex.normal={{0,0,1}}; }
        cutout.image=frozen_pbr::texture(58003+part,{{.8f,.3f,.1f,0},{.3f,.8f,.2f,.2f},{.2f,.4f,.8f,.5f},{.7f,.5f,.2f,1}},2,2);
        if(part) {
            cutout.state.blendEnabled=true; auto& blend=cutout.state.blends[0]; blend.enabled=true;
            blend.sourceRgb=blend.sourceAlpha=GL_ONE; blend.destinationRgb=blend.destinationAlpha=GL_ZERO;
            cutout.state.colorWriteMasks[0]=7; cutout.state.colorWriteMasks[1]=3;
        }
        result.push_back(std::move(cutout));
    }
    for(auto& fixture:result) { fixture.state.scope=AvatarDrawScope::ImpostorGeneration; metadata(fixture.pose); }
    return result;
}
static AvatarSnapshot authoredSnapshot(const std::vector<base::Fixture>& fixtures)
{ return base::inherited::snapshot(fixtures); }
static bool identical(const Planes& a,const Planes& b)
{
    if(a.width!=b.width||a.height!=b.height||a.depth.size()!=b.depth.size()) return false;
    if(std::memcmp(a.depth.data(),b.depth.data(),a.depth.size()*sizeof(float))) return false;
    for(unsigned plane=0;plane<3;++plane)
        if(a.colors[plane].size()!=b.colors[plane].size()||std::memcmp(a.colors[plane].data(),b.colors[plane].data(),a.colors[plane].size()*sizeof(base::Pixel))) return false;
    return true;
}
static void cpu()
{
    for(unsigned phase=0;phase<2;++phase) {
        const auto fixtures=authored(phase); const auto source=base::source(fixtures);
        check(source.valid(),"authored alpha/cloth/UV/indexed-mask fixtures remain a complete source transaction");
        check(impostorAvatarRasterViewport(source.avatar,source.view)==packImpostorAvatarRasterViewport(base::side,base::side),"authored alpha/cloth/UV fixtures activate bounded native raster path");
    }
    const auto fixtures=authored(0,false); const auto source=base::source(fixtures);
    auto missing=source.view; for(auto& pose:missing.matrices) pose.hasSourceProjectionGLZ=false;
    check(impostorAvatarRasterViewport(source.avatar,missing)==0,"missing metadata keeps baseline without rejecting source");
    auto unknown=source.view; for(auto& pose:unknown.matrices) pose.sourceRasterSubpixelBits=0;
    check(impostorAvatarRasterViewport(source.avatar,unknown)==0,"unknown source precision keeps baseline");
    auto clipped=fixtures; clipped[1].vertices[0].position[0]=2.f; const auto clippedSource=base::source(clipped);
    check(clippedSource.valid()&&impostorAvatarRasterViewport(clippedSource.avatar,clippedSource.view)==0&&
        selectImpostorAvatarRaster(clippedSource.avatar,clippedSource.view).mode==ImpostorAvatarRasterMode::DepthOnly,
        "clipped source selects late depth while optional XY snapping remains disabled");
    for(unsigned roots=1;roots<=2;++roots) {
        std::vector<mesh::Mesh> meshes{mesh::Mesh(0,roots==2)}; if(roots==2) meshes.emplace_back(1);
        auto packet=mesh::collect(meshes); metadata(packet.view);
        check(packet.valid()&&packet.depthCamera.enabled&&impostorAvatarRasterViewport(packet.avatar,packet.view)>0,"one/two indexed meshes plus complete bounded source body activate metadata path");
    }
    std::cout<<"[PASS] native impostor raster integration CPU="<<cpuChecks<<" GPU=0 contexts=0\n";
}
static AvatarSnapshot frozenSnapshot(const replay::FullInput& full)
{
    const auto white=frozen_pbr::texture(59001,{{1,1,1,1}}); std::vector<std::vector<std::uint32_t>> local(full.witness.draws.size());
    std::vector<AvatarDrawSource> sources; sources.reserve(full.witness.draws.size());
    for(std::size_t at=0;at<full.witness.draws.size();++at) {
        const auto& draw=full.witness.draws[at]; const auto& state=full.witness.states[at];
        demand(state.colorWriteMasks[2]==15&&!state.blends[2].enabled,"frozen neutral-normal oracle has captured full normal writes without blending");
        auto& order=local[at]; order.reserve(draw.indexCount);
        for(std::size_t index=draw.firstIndex;index<draw.firstIndex+draw.indexCount;++index) {
            const auto value=full.witness.indices[index]; demand(value>=draw.firstVertex&&value<draw.firstVertex+draw.vertexCount,"frozen original draw local index interval"); order.push_back(value-draw.firstVertex);
        }
        AvatarDrawSource source; source.resource=draw.resource; source.revision=draw.revision; source.body=draw.body;
        source.vertices=full.witness.vertices.data()+draw.firstVertex; source.vertexCount=draw.vertexCount;
        source.indices=order.data(); source.indexCount=order.size(); source.texture=&white; source.state=state; sources.push_back(source);
    }
    AvatarSnapshot result; demand(result.capture(full.witness.snapshotIdentity,sources.data(),sources.size())==GrassCheck::Ready,"production snapshot owns every frozen original vertex and index with neutral authored material");
    demand(result.vertices().size()==full.witness.vertices.size()&&result.indices()==full.witness.indices&&
        !std::memcmp(result.vertices().data(),full.witness.vertices.data(),result.vertices().size()*sizeof(AvatarVertex)),"no frozen vertices, triangles or draw order are replaced or dropped"); return result;
}
static AvatarFrameView explicitlyAdaptV1Metadata(const replay::FullInput& full)
{
    demand(full.witness.formatVersion==1,"test adaptation is explicitly limited to original v1 witness");
    AvatarFrameView result; result.width=full.witness.extent.width; result.height=full.witness.extent.height; result.matrices=full.witness.matrices;
    for(std::size_t at=0;at<result.matrices.size();++at) {
        auto& pose=result.matrices[at]; demand(!pose.hasSourceProjectionGLZ&&!pose.sourceRasterSubpixelBits,"v1 decoder has not silently upgraded metadata");
        for(unsigned lane=0;lane<4;++lane) pose.sourceProjectionGLZ[lane]=full.witness.rawGLProjection[at][lane*4+2];
        pose.hasSourceProjectionGLZ=true; pose.sourceRasterSubpixelBits=8;
        demand(validImpostorAvatarRasterProjection(pose),"test-owned exact captured GL Z-row matches unchanged native projection");
    }
    return result;
}
static replay::Image rasterImage(const Planes& source)
{
    demand(source.width==replay::extent&&source.height==replay::extent,"frozen original viewport retained"); replay::Image result;
    for(std::size_t at=0;at<replay::pixelCount;++at) for(unsigned lane=0;lane<4;++lane) result.normal[at*4+lane]=source.colors[2][at][lane];
    result.depth=source.depth; result.finish(); return result;
}
static json::object frozen(const replay::Case& current,const replay::FullInput& full,replay::GLRaster& gl,replay::NativeRaster& native,replay::Files& files)
{
    const auto source=frozenSnapshot(full); const auto view=explicitlyAdaptV1Metadata(full); const auto packed=impostorAvatarRasterViewport(source,view);
    demand(packed==packImpostorAvatarRasterViewport(512,512),"full frozen source passes production packet eligibility before GPU work");
    const auto reference=gl.runFull(full); const auto actual=rasterImage(avatar(native.device.Get(),native.queue.Get(),source,view,DXGI_FORMAT_D24_UNORM_S8_UINT,packed));
    const auto comparison=replay::compare(reference,actual);
    std::cout<<"[MEASURE] actual production triangle GS "<<current.name<<" "<<json::serialize(comparison)<<'\n';
    return {{"name",current.name},{"sourceFrame",current.frame},
        {"identity",json::object{{"avatar",current.identity.avatar},{"resource",current.identity.resource},
            {"generation",current.identity.generation},{"backend",current.identity.backend}}},
        {"inputWitness",full.inputs.at("witness")},{"inputGLVertexOutput",full.inputs.at("glVertexOutput")},
        {"inputNativeVertexOutput",full.inputs.at("nativeVertexOutput")},
        {"metadataAdaptation","explicit-test-owned-v1-raw-GL-Z-row-and-observed-8bit-subpixel"},
        {"draws",source.draws().size()},{"vertices",source.vertices().size()},{"indices",source.indices().size()},
        {"productionAvatarRenderer",true},{"productionTriangleGS",true},{"actualPackedViewport",packed},{"allPixelComparisonToGL",comparison},
        {"independentGL",files.image(current.name+"--production-reference",reference)}, {"actualNative",files.image(current.name+"--production-triangle-gs",actual)}};
}
static void runAuthoredCases(base::Oracle& stock,mesh::IndexedOracle& indexed,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    base::Image firstPhase{};
    for(unsigned phase=0;phase<2;++phase) {
        const auto fixtures=authored(phase); const auto packet=base::source(fixtures); const auto packed=impostorAvatarRasterViewport(packet.avatar,packet.view);
        demand(packed>0,"alpha/cloth/UV source fixture actually enables raster correction");
        base::GlTargets target(stock,true); const auto expected=stock.generate(target,fixtures); const auto actual=atlas(device,queue,packet,packed);
        base::compareAtlas(actual.pixels,expected,"actual triangle GS: opaque body, alpha-cutout hair/lashes, cloth, two UV phases, indexed masks/blend"); ++smallPairs;
        if(!phase) firstPhase=actual.pixels;
        else { uvPhaseDifference=impostor_blend_test::differences(firstPhase,actual.pixels);
            demand(uvPhaseDifference>0,"authored animated rigid UV phases decisively change original source pixels"); }
    }
    for(unsigned phase=0;phase<2;++phase) {
        std::vector<mesh::Mesh> meshes{mesh::Mesh(0,phase!=0)}; if(phase) meshes.emplace_back(1);
        auto packet=mesh::collect(meshes); metadata(packet.view); const auto packed=impostorAvatarRasterViewport(packet.avatar,packet.view);
        demand(packed>0&&packet.valid()&&packet.depthCamera.enabled,"actual combined indexed mesh source activates native avatar raster and fourth MRT");
        base::GlTargets target(stock,true); const auto expected=mesh::stockGenerate(stock,indexed,target,meshes); const auto actual=atlas(device,queue,packet,packed);
        base::compareAtlas(actual.pixels,expected,"actual metadata triangle GS with one/two original SIMPLE indexed mesh roots"); ++smallPairs;
        mesh::GeometryOracle geometry(stock,target,meshes); mesh::compareGeometry(mesh::readGeometry(device,queue,actual.image),geometry,meshes.size()); ++metadataPairs;
    }
    {
        // A positive XY-clipped source must exercise the actual record/CB
        // path, rather than merely a diagnostic pipeline with prepacked CBs.
        auto fixtures=authored(0,false); fixtures[1].vertices[0].position[0]=2.f;
        const auto packet=base::source(fixtures); const auto selected=selectImpostorAvatarRaster(packet.avatar,packet.view);
        demand(packet.valid()&&selected.mode==ImpostorAvatarRasterMode::DepthOnly&&selected.viewport==0,
            "positive clipped integration packet selects late depth without XY snapping");
        base::GlTargets target(stock,true); target.bind(); for(const auto& fixture:fixtures) stock.draw(fixture);
        const auto expectedRaw=target.read();
        const auto recorded=avatar(device,queue,packet.avatar,packet.view,DXGI_FORMAT_D24_UNORM_S8_UINT,0);
        base::Image actualRaw;
        for(unsigned plane=0;plane<3;++plane) std::copy(recorded.colors[plane].begin(),recorded.colors[plane].end(),actualRaw.planes[plane].begin());
        std::copy(recorded.depth.begin(),recorded.depth.end(),actualRaw.depth.begin());
        base::compareAtlas(actualRaw,expectedRaw,"actual AvatarRenderer typed depth-only CB and GS versus unchanged stock GL clipped source"); ++depthOnlyPairs;
        const auto expected=stock.generate(target,fixtures); const auto actual=atlas(device,queue,packet,0);
        base::compareAtlas(actual.pixels,expected,"actual native atlas delegates typed depth-only record and exact terminal mask"); ++depthOnlyPairs;
    }
    for(unsigned roots=1;roots<=2;++roots) {
        std::vector<mesh::Mesh> meshes{mesh::Mesh(0,roots==2)}; if(roots==2) meshes.emplace_back(1);
        auto packet=mesh::collect(meshes); auto fixtures=mesh::body();
        demand(fixtures.size()==packet.avatar.draws().size(),"attachment mode2 oracle owns the exact collected body/rigid draw family");
        const auto body=std::find_if(fixtures.begin(),fixtures.end(),[](const base::Fixture& fixture) { return fixture.pose.body; });
        demand(body!=fixtures.end(),"attachment mode2 case retains a real body draw"); body->vertices[0].position[0]=2.f;
        // Recapture only the authored avatar stream with its original source
        // identity and draw resources. SIMPLE geometry, views, states, census,
        // root mask and depth camera stay on the actual collector's packet.
        std::vector<AvatarDrawSource> draws; draws.reserve(fixtures.size());
        for(std::size_t at=0;at<fixtures.size();++at) draws.push_back(fixtures[at].draw(packet.avatar.draws()[at].resource));
        AvatarSnapshot changedAvatar;
        demand(changedAvatar.capture(packet.avatar.identity(),draws.data(),draws.size())==GrassCheck::Ready,
            "attachment mode2 case owns the modified original avatar indices and material streams");
        packet.avatar=std::move(changedAvatar); packet.view=base::inherited::view(fixtures); metadata(packet.view);
        const auto selected=selectImpostorAvatarRaster(packet.avatar,packet.view);
        demand(packet.valid()&&packet.depthCamera.enabled&&packet.simpleAttachment.ready()&&
            packet.census.simpleAttachmentMeshRoots==roots&&selected.mode==ImpostorAvatarRasterMode::DepthOnly&&selected.viewport==0,
            "one/two original SIMPLE mesh prefixes retain their source camera and select typed avatar late-depth only");
        base::GlTargets target(stock,true); target.bind(); for(const auto& mesh:meshes) indexed.draw(mesh);
        for(const auto& fixture:fixtures) stock.draw(fixture); impostor_post_test::mask(stock);
        const auto expected=target.read(); const auto actual=atlas(device,queue,packet,0);
        base::compareAtlas(actual.pixels,expected,"actual attachment recorder SIMPLE prefix plus typed mode2 avatar CB versus independent stock GL");
        mesh::GeometryOracle geometry(stock,target,meshes);
        mesh::compareGeometry(mesh::readGeometry(device,queue,actual.image),geometry,meshes.size());
        ++depthOnlyAttachmentProductionPairs;
    }
}
static void fallback(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const auto originals=authored(0,false); const auto source=base::source(originals);
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=false;
    for(unsigned mode=0;mode<3;++mode) {
        auto fixtures=originals;
        if(mode==2) fixtures[1].vertices[0].position[0]=2.f;
        auto packet=base::source(fixtures);
        for(auto& pose:packet.view.matrices) { if(mode==0) pose.hasSourceProjectionGLZ=false; else pose.sourceRasterSubpixelBits=0; }
        demand(impostorAvatarRasterViewport(packet.avatar,packet.view)==0,"fallback packet is ineligible without losing rendering admission");
        const auto actual=avatar(device,queue,packet.avatar,packet.view,DXGI_FORMAT_D24_UNORM_S8_UINT,0);
        auto ordinary=fixtures; for(auto& fixture:ordinary) fixture.state.scope=AvatarDrawScope::MainOpaque;
        const auto main=authoredSnapshot(ordinary); const auto baseline=avatar(device,queue,main,packet.view,DXGI_FORMAT_D24_UNORM_S8_UINT,0);
        demand(identical(actual,baseline),"flag-zero source GS passthrough is bitwise identical in all source material and depth planes to canonical no-GS"); ++fallbackPairs;
    }
    auto ordinary=originals; for(auto& fixture:ordinary) fixture.state.scope=AvatarDrawScope::MainOpaque;
    const auto main=authoredSnapshot(ordinary); const auto view=base::inherited::view(ordinary);
    AvatarGraphicsPipeline mainPipeline; status(mainPipeline.create(device,config,main,nullptr,DXGI_FORMAT_D32_FLOAT),"ordinary main D32 pipeline creation");
    demand(!mainPipeline.sourceRasterGeometry(),"D32 Main pipeline contains no source GS"); ++scopeChecks;
    auto without=view; for(auto& pose:without.matrices) pose.hasSourceProjectionGLZ=false;
    demand(identical(avatar(device,queue,main,view,DXGI_FORMAT_D32_FLOAT,0),avatar(device,queue,main,without,DXGI_FORMAT_D32_FLOAT,0)),"D32 main output is bitwise unchanged by source-only metadata"); ++fallbackPairs;
    auto mixed=originals; mixed[0].state.scope=AvatarDrawScope::MainOpaque; const auto mixedSource=authoredSnapshot(mixed);
    AvatarGraphicsPipeline mixedPipeline; status(mixedPipeline.create(device,config,mixedSource,nullptr,DXGI_FORMAT_D24_UNORM_S8_UINT),"mixed-scope D24 pipeline creation");
    demand(!mixedPipeline.sourceRasterGeometry()&&!mixedPipeline.contains(source.avatar),"mixed-scope D24 contains no source GS and cannot reuse it for a later all-source packet"); ++scopeChecks;
    demand(identical(avatar(device,queue,mixedSource,view,DXGI_FORMAT_D24_UNORM_S8_UINT,0),avatar(device,queue,main,view,DXGI_FORMAT_D24_UNORM_S8_UINT,0)),"mixed-scope D24 preserves canonical no-GS rendering"); ++fallbackPairs;
}
static json::array debugMessages()
{
    json::array messages; if(!retainedDebug) return messages;
    const auto stored=retainedDebug->GetNumStoredMessages();
    for(UINT64 at=0;at<stored;++at) {
        SIZE_T size=0; status(retainedDebug->GetMessage(at,nullptr,&size),"unfiltered debug message size"); std::vector<std::uint8_t> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data()); status(retainedDebug->GetMessage(at,message,&size),"unfiltered debug message body");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_WARNING) {
            std::cerr<<"D3D12 unfiltered severity="<<unsigned(message->Severity)<<" id="<<unsigned(message->ID)<<" "<<message->pDescription<<'\n';
            messages.push_back(json::object{{"severity",unsigned(message->Severity)},{"id",unsigned(message->ID)},{"text",std::string(message->pDescription)}});
        }
    }
    demand(retainedDebug->GetNumMessagesDiscardedByMessageCountLimit()==0,"debug queue retains every message without discard"); return messages;
}
}

#ifndef FIREDODO_IMPOSTOR_RASTER_GPU_NO_MAIN
int wmain(int argc,wchar_t** argv)
{
    namespace test=impostor_raster_gpu_test; namespace json=boost::json;
    try {
        if(argc==2&&std::wstring(argv[1])==L"--cpu-only") { test::cpu(); return 0; }
        const bool hasFrozen=argc==5&&std::wstring(argv[1])==L"--probes"&&std::wstring(argv[3])==L"--output";
        vertex_replay::require(hasFrozen||(argc==3&&std::wstring(argv[1])==L"--output"),"usage: --cpu-only | [--probes <JSON>] --output <new-directory>");
        test::cpu(); const auto output=std::filesystem::absolute(argv[hasFrozen?4:2]);
        std::filesystem::path input; std::vector<std::uint8_t> bytes; std::vector<raster_replay::Case> cases;
        if(hasFrozen) { input=std::filesystem::absolute(argv[2]); bytes=vertex_replay::read(input,8u*1024u*1024u);
            cases=raster_replay::parse(json::parse(std::string(bytes.begin(),bytes.end()))); }
        std::vector<raster_replay::FullInput> full; for(const auto& current:cases) full.push_back(raster_replay::loadFull(current));
        raster_replay::Files files(output); vertex_replay::GLContext context; vertex_replay::GLReplay identity; raster_replay::GLRaster gl;
        gl.glDebugMessageCallback(test::observeGL,nullptr);
        raster_replay::NativeRaster native(identity.luid); test::retainedDebug=native.info;
        test::status(native.info->SetMessageCountLimit(100000),"retain every production debug message");
        legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=native.info.Get();
        mesh_spatial_test::diagnosticDevice=native.device.Get(); mesh_spatial_test::diagnosticQueue=native.queue.Get();
        json::array measured; bool numericalPass=true;
        for(std::size_t at=0;at<cases.size();++at) {
            auto result=test::frozen(cases[at],full[at],gl,native,files);
            const auto& comparison=result.at("allPixelComparisonToGL").as_object();
            numericalPass&=raster_replay::integer(comparison.at("coverageXorPixels"))==0&&raster_replay::integer(comparison.at("normalMismatchPixels"))==0&&raster_replay::integer(comparison.at("depthMismatchPixels"))==0;
            measured.push_back(std::move(result));
        }
        { impostor_test::Oracle stock; impostor_mesh_attachment_test::IndexedOracle indexed(stock);
          test::runAuthoredCases(stock,indexed,native.device.Get(),native.queue.Get()); test::fallback(native.device.Get(),native.queue.Get()); }
        const auto messages=test::debugMessages(); const auto glMessages=test::glMessages(); json::array glErrors;
        for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR) break;
            glErrors.push_back(error); if(at==63) test::glRetentionFailure=true; }
        const bool pass=numericalPass&&messages.empty()&&test::glCorrectnessIssues==0&&glErrors.empty()&&!test::glRetentionFailure;
        json::object report{{"schema","firedodo-native-impostor-raster-gpu-v1"},{"technicalStatus",pass?"pass":"fail"},
            {"fullViewerSourceParityAccepted",false},{"originalLiveSourceFailureRetained",true},{"fullSceneParity","not-measured"},
            {"GLImageImports",0},{"nativeGeometryFromOriginalCPUInputs",true},{"samePhysicalAdapterByLuid",true},
            {"input",input.u8string()},{"inputBytes",bytes.size()},{"inputFNV1a64",vertex_replay::hex(vertex_replay::wire::hash(bytes,bytes.size()))},
            {"frozenPairs",cases.size()},{"frozenProductionCases",std::move(measured)},{"smallSourcePairs",test::smallPairs},{"metadataPairs",test::metadataPairs},
            {"bitwiseFallbackPairs",test::fallbackPairs},{"scopeAbsenceChecks",test::scopeChecks},{"uvPhaseDifferences",test::uvPhaseDifference},
            {"positiveDepthOnlyProductionPairs",test::depthOnlyPairs},
            {"positiveDepthOnlyAttachmentProductionPairs",test::depthOnlyAttachmentProductionPairs},
            {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",glMessages},{"GLGetErrors",glErrors},
            {"GLCorrectnessIssues",test::glCorrectnessIssues},{"GLDriverPerformanceObservations",test::glDriverPerformance},
            {"GLNotifications",test::glOtherNotifications},{"GLRetentionFailure",test::glRetentionFailure},
            {"GLClassification","error/undefined/high/other-nonnotification-warning fail; low-or-medium performance observations retained"}};
        const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true;
        test::demand(pass,"actual production raster GPU acceptance requires original all-pixel bounds, zero D3D warnings/errors and zero GL correctness issues");
        std::cout<<"[PASS] native impostor raster production GPU: frozenCases="<<cases.size()<<" frozenPixelsPerCase=262144 smallSourcePairs="<<test::smallPairs
            <<" metadataPairs="<<test::metadataPairs<<" bitwiseFallbackPairs="<<test::fallbackPairs<<" scopeChecks="<<test::scopeChecks<<" depthOnlyProductionPairs="<<test::depthOnlyPairs
            <<" depthOnlyAttachmentProductionPairs="<<test::depthOnlyAttachmentProductionPairs
            <<" GLPerformanceObservations="<<test::glDriverPerformance<<" GLCorrectnessIssues="<<test::glCorrectnessIssues<<" GLImports=0 report="<<output.u8string()<<"/report.json\n";
        test::retainedDebug.Reset(); return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAIL: "<<error.what()<<'\n';
        try { if(test::retainedDebug) (void)test::debugMessages(); } catch(...) {}
        test::retainedDebug.Reset(); return 1;
    }
}

#endif // FIREDODO_IMPOSTOR_RASTER_GPU_NO_MAIN
