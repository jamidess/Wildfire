// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// This fixture links the complete stock alpha/shadow fragment source. GL map
// pixels are authored independently; native inputs are captured caster geometry.
// Neither observed GL shadow nor atlas pixels are uploaded to D3D12.
namespace impostor_post_test { namespace shadow_fixture
{
constexpr unsigned mapSize=32;
using Matrix=std::array<float,16>;
enum class Shape { Left,Top,Right,Full };
using Shapes=std::array<Shape,4>;
static unsigned shadowPairs=0,shadowPixels=0,bypassPixels=0,matrixPixels=0,biasPixels=0;
static unsigned directionPixels=0,cascadePixels=0,nativeMapPixels=0,admissionChecks=0;
static unsigned perPassPixels=0,screenPixels=0;
static unsigned retainedProducerPairs=0,destroyedUnrecordedChecks=0;
static const Shapes shapes{{Shape::Left,Shape::Top,Shape::Right,Shape::Full}};
static Matrix identity() { return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}}; }
static bool covered(Shape shape,unsigned x,unsigned y,bool native)
{
    if(shape==Shape::Left) return x<mapSize/2;
    if(shape==Shape::Right) return x>=mapSize/2;
    if(shape==Shape::Top) return native?y<mapSize/2:y>=mapSize/2;
    return true;
}
static DirectionalShadowParameters parameters()
{
    DirectionalShadowParameters p; p.identity={801,1,4210,1}; p.inverseProjection=identity();
    p.clip={{4,8,16,32}};
    for(unsigned at=0;at<4;++at) {
        p.cascadeExtent[at]={mapSize,mapSize};
        p.eyeToShadow[at]={{.5f,0,0,.5f,0,.5f,0,.5f,0,0,-.5f,0,0,0,0,1}};
    }
    return p;
}
static std::shared_ptr<const DirectionalShadowSnapshot> casters(const DirectionalShadowParameters& p)
{
    std::array<std::array<GrassVertex,4>,4> vertices{};
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    std::array<DirectionalShadowCasterSource,4> draw{};
    std::array<DirectionalShadowCascadeSource,4> cascades{};
    for(unsigned at=0;at<4;++at) {
        const float left=shapes[at]==Shape::Right?0.f:-1.f;
        const float right=shapes[at]==Shape::Left?0.f:1.f;
        const float bottom=shapes[at]==Shape::Top?0.f:-1.f;
        const std::array<std::array<float,3>,4> positions{{{{left,bottom,.25f}},{{left,1,.25f}},{{right,bottom,.25f}},{{right,1,.25f}}}};
        for(unsigned vertex=0;vertex<4;++vertex) vertices[at][vertex].position=positions[vertex];
        auto& source=draw[at]; source.geometry.resource=4220+at; source.geometry.revision=1;
        source.geometry.vertices=vertices[at].data(); source.geometry.vertexCount=4;
        source.geometry.indices=indices.data(); source.geometry.indexCount=indices.size();
        source.matrices.modelViewProjection=source.matrices.modelView=identity(); source.state.cullEnabled=false;
        cascades[at]={true,&source,1};
    }
    auto owned=std::make_shared<DirectionalShadowSnapshot>(); GrassCaptureDiagnostic detail;
    require(owned->capture(p,cascades,&detail)==GrassCheck::Ready,"source shadow bank owns four actual caster tapes before caller arrays expire");
    return owned;
}
static void verifyNativeMaps(ID3D12Device* device,ID3D12CommandQueue* queue,const DirectionalShadowSnapshot& source)
{
    DirectionalShadowRenderer renderer; const auto begin=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.create(device,source)),"independent source-bank native map verifier creates four actual caster maps");
    base::samplerSpans.emplace_back(begin,base::accepted::info->GetNumStoredMessages());
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"source-bank independent native verifier direct list");
    const auto clear=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.record(commands.list())),"source caster snapshot independently rasterizes four native D32 maps");
    base::clearSpans.emplace_back(clear,base::accepted::info->GetNumStoredMessages());
    std::array<CloudReadback,4> reads;
    for(unsigned at=0;at<4;++at) {
        auto* resource=renderer.resource(at);
        base::transition(commands.list(),resource,directional_shadow_detail::shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(reads[at].create(device,resource,mapSize,mapSize))&&SUCCEEDED(reads[at].record(commands.list(),resource)),"source-map verification reads produced depth without any GL transfer");
        base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,directional_shadow_detail::shaderRead);
    }
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"independent source-caster bank verification retires");
    for(unsigned at=0;at<4;++at) for(unsigned y=0;y<mapSize;++y) for(unsigned x=0;x<mapSize;++x) {
        float value=0; require(SUCCEEDED(reads[at].copyR32fPixel(x,y,value)),"native source shadow map typed depth read");
        require(std::fabs(value-(covered(shapes[at],x,y,true)?.25f:1.f))<.0000001f,"all native source shadow map pixels match independent caster footprints and top-left Y");
        ++nativeMapPixels;
    }
}
struct GlMaps
{
    PostOracle& oracle; std::array<GLuint,4> images{};
    explicit GlMaps(PostOracle& source):oracle(source)
    {
        glGenTextures(4,images.data());
        for(unsigned at=0;at<4;++at) {
            std::array<float,mapSize*mapSize> values{};
            for(unsigned y=0;y<mapSize;++y) for(unsigned x=0;x<mapSize;++x) values[y*mapSize+x]=covered(shapes[at],x,y,false)?.25f:1.f;
            oracle.api.glActiveTexture(GL_TEXTURE8+at); glBindTexture(GL_TEXTURE_2D,images[at]);
            glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT32F,mapSize,mapSize,0,GL_DEPTH_COMPONENT,GL_FLOAT,values.data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_FUNC,GL_LEQUAL);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
        }
    }
    void bind(const DirectionalShadowParameters& p,const std::array<float,2>& screen,bool bypass)
    {
        // Stock setup intentionally uses cube_snapshot1 for prior no-shadow
        // tests. The real generation is not a cube snapshot: prove this branch.
        oracle.api.glUniform1i(oracle.api.glGetUniformLocation(oracle.program,"cube_snapshot"),bypass?1:0);
        oracle.api.glUniform1i(oracle.api.glGetUniformLocation(oracle.program,"sun_up_factor"),p.sunUp?1:0);
        oracle.api.glUniform1i(oracle.api.glGetUniformLocation(oracle.program,"rtx_contact_shadows"),0);
        oracle.api.glUniform1i(oracle.api.glGetUniformLocation(oracle.program,"rtx_replace_shadows"),p.replaceShadows?1:0);
        oracle.f("rtx_shadow_penumbra",p.penumbra); oracle.f("shadow_bias",p.bias); oracle.f("shadow_offset",p.offset);
        oracle.v3("sun_dir",p.sunDirection); oracle.v3("moon_dir",p.moonDirection); oracle.v4("shadow_clip",p.clip);
        const std::array<float,2> size{{float(mapSize),float(mapSize)}};
        oracle.vec2(oracle.api.glGetUniformLocation(oracle.program,"shadow_res"),1,size.data());
        oracle.vec2(oracle.api.glGetUniformLocation(oracle.program,"screen_res"),1,screen.data());
        for(unsigned at=0;at<4;++at) {
            oracle.api.glActiveTexture(GL_TEXTURE8+at); glBindTexture(GL_TEXTURE_2D,images[at]);
            const auto name=std::string("shadowMap")+std::to_string(at);
            oracle.api.glUniform1i(oracle.api.glGetUniformLocation(oracle.program,name.c_str()),static_cast<GLint>(8+at));
            const auto matrixName=std::string("shadow_matrix[")+std::to_string(at)+"]";
            oracle.matrix(oracle.api.glGetUniformLocation(oracle.program,matrixName.c_str()),1,GL_TRUE,p.eyeToShadow[at].data());
        }
    }
    ~GlMaps() { glDeleteTextures(4,images.data()); }
};
static TerrainLightingParameters lighting(const DirectionalShadowParameters& p)
{
    auto light=alpha::lighting(true); light.lightDirection=p.sunUp?p.sunDirection:p.moonDirection;
    return light;
}
static base::Image stockGenerate(base::Oracle& deferred,PostOracle& post,base::GlTargets& target,
    const Eyes& invocations,const std::array<DirectionalShadowParameters,2>& params,
    const std::array<float,2>& screen,bool bypass=false)
{
    target.bind(); for(const auto& input:body()) deferred.draw(input);
    post.seed(invocations[0][0].state.avatarSkin.palette); GlMaps maps(post); TargetApi api;
    for(unsigned pass=0;pass<2;++pass) {
        std::array<GLuint,2> cubes{}; post.setup(lighting(params[pass]),alpha::accepted::probe(),nullptr,cubes);
        maps.bind(params[pass],screen,bypass); glFlush(); ImpostorAvatarDrawBufferScope scope;
        require(scope.begin(api)&&scope.readyForDraw(),"shadowed source post scope narrows physical output to diffuse0");
        for(const auto& input:invocations[pass]) (void)post.eyeDraw(input);
        glFlush(); require(scope.end(api),"shadowed source post scope restores exact MRT route");
        glDeleteTextures(2,cubes.data()); ++scopeRestores;
    }
    mask(deferred); return target.read();
}
static ImpostorGenerationSource nativeSource(const Eyes& inputs,
    const std::shared_ptr<const DirectionalShadowSnapshot>& bank,
    const std::array<DirectionalShadowParameters,2>& params,const std::array<float,2>& screen)
{
    auto result=generation(body(),inputs,true);
    for(unsigned pass=0;pass<2;++pass) {
        auto& post=result.avatarPost[pass]; post.lighting=lighting(params[pass]);
        post.directionalShadowPermutation=true; post.shadowCasters=bank;
        post.shadowParameters=params[pass]; post.shadowScreenResolution=screen;
    }
    return result;
}
static base::Produced pair(base::Oracle& deferred,PostOracle& post,ID3D12Device* device,ID3D12CommandQueue* queue,
    const std::shared_ptr<const DirectionalShadowSnapshot>& bank,const std::array<DirectionalShadowParameters,2>& params,
    const std::array<float,2>& screen,const char* label)
{
    const auto inputs=eyes(); SourceTargets target(deferred,true);
    const auto expected=stockGenerate(deferred,post,target,inputs,params,screen);
    auto source=nativeSource(inputs,bank,params,screen); require(source.valid(),"same captured native shadow bank and two actual receiver uniform packets form complete source");
    auto actual=base::produce(device,queue,std::move(source),true); base::compareAtlas(actual.pixels,expected,label);
    auto quad=base::billboard(actual.image); quad.textureMatrix={{.79f,.13f,0,.1731f,-.07f,.83f,0,.2137f,0,0,1,0,0,0,0,1}};
    base::GlTargets terminal(deferred,false); terminal.bind(); deferred.terminalDraw(quad,target);
    base::compareTerminal(base::consume(device,queue,base::frame({quad}),true),terminal.read(),"shadowed native atlas reaches genuine independently rendered stock billboard");
    ++shadowPairs; return actual;
}
static void unchangedMaterialPlanes(const base::Image& first,const base::Image& second)
{
    require(first.depth==second.depth,"directional eye shadow leaves chronological source D24 exact");
    for(unsigned at=0;at<base::side*base::side;++at) {
        require(first.planes[0][at][3]==second.planes[0][at][3],"directional eye shadow leaves binary final coverage exact");
        require(first.planes[1][at]==second.planes[1][at]&&first.planes[2][at]==second.planes[2][at],"directional eye shadow never changes specular/normal source planes");
    }
}
static void admission(ID3D12Device* device,ID3D12CommandQueue* queue,
    const std::shared_ptr<const DirectionalShadowSnapshot>& bank,
    const std::array<DirectionalShadowParameters,2>& params,const std::array<float,2>& screen)
{
    const auto original=nativeSource(eyes(),bank,params,screen); NativeImpostorAtlas retry;
    const auto clean=base::accepted::info->GetNumStoredMessages();
    for(unsigned mode=0;mode<8;++mode) {
        auto bad=original;
        if(mode==0) bad.avatarPost[0].shadowCasters.reset();
        else if(mode==1) bad.avatarPost[1].directionalShadowPermutation=false;
        else if(mode==2) ++bad.avatarPost[0].shadowParameters.identity.frame;
        else if(mode==3) ++bad.avatarPost[1].shadowParameters.cascadeExtent[0].width;
        else if(mode==4) bad.avatarPost[0].shadowScreenResolution[0]=0;
        else if(mode==5) bad.avatarPost[0].shadowParameters.eyeToShadow[0]={};
        else if(mode==6) bad.avatarPost[0].shadows=std::make_shared<DirectionalShadowRenderer>();
        else { auto foreign=parameters(); ++foreign.identity.resource; bad.avatarPost[1].shadowCasters=casters(foreign); }
        require(!bad.valid()&&retry.create(device,queue,bad)==E_INVALIDARG&&!retry.image().valid()&&!retry.readbackCommands()&&
            base::accepted::info->GetNumStoredMessages()==clean,"bad source-local shadow packet rejects before allocation and exact same owner remains retryable");
        ++admissionChecks;
    }
    auto source=original; auto mutableBank=std::make_shared<DirectionalShadowSnapshot>(*bank);
    for(auto& pass:source.avatarPost) pass.shadowCasters=mutableBank;
    const auto begin=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(retry.create(device,queue,source)),"corrected source-local shadow inputs create after all preallocation negatives");
    base::samplerSpans.emplace_back(begin,base::accepted::info->GetNumStoredMessages());
    const auto expectedBytes=std::uint64_t(4)*mapSize*mapSize*sizeof(float);
    require(retry.transientShadowBytes()==expectedBytes,"created atlas accounts for its exact private four-map transient bytes");
    mutableBank->clear(); source={}; mutableBank.reset();
    const auto clear=base::accepted::info->GetNumStoredMessages(); require(SUCCEEDED(retry.record()),"atlas same list records local maps before both real eye receivers");
    base::clearSpans.emplace_back(clear,base::accepted::info->GetNumStoredMessages());
    Com<ID3D12Fence> gate;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(retry.submit()),"atlas own producer fence holds local maps and post receivers together");
    require(retry.ready()==E_PENDING&&!retry.image().valid()&&retry.transientShadowBytes()==expectedBytes,"one atlas fence forbids publication and retains all transient maps while native post draws are pending");
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(retry.wait(30000))&&retry.image().valid()&&retry.transientShadowBytes()==0,
        "source-local maps and all post invocations retire under single atlas fence and release private transient maps");
}
static void recorderScope(ID3D12Device* device,ID3D12CommandQueue* queue,
    const DirectionalShadowSnapshot& bank,const DirectionalShadowParameters& receiver,const std::array<float,2>& screen)
{
    DirectionalShadowRenderer maps; const auto mapBegin=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(maps.create(device,bank)),"same-list admission fixture prepares actual unrecorded native maps");
    base::samplerSpans.emplace_back(mapBegin,base::accepted::info->GetNumStoredMessages());
    const auto original=generation(body(),eyes(),true); const auto& post=original.avatarPost[0];
    AlphaBlendSceneRecorder ordinary,prepared;
    const auto clean=base::accepted::info->GetNumStoredMessages();
    require(ordinary.create(device,post.avatar,post.view,post.lighting,nullptr,nullptr,&post.pbr,&maps)==E_INVALIDARG&&!ordinary.ready(),
        "ordinary MainScene still refuses maps without original recorded proof");
    require(ordinary.create(device,post.avatar,post.view,post.lighting,nullptr,nullptr,&post.pbr,&maps,nullptr,
        AlphaBlendTargetScope::MainScene,true,&receiver,&screen)==E_INVALIDARG&&!ordinary.ready(),
        "same-list preparation cannot weaken ordinary MainScene admission");
    require(prepared.create(device,post.avatar,post.view,post.lighting,nullptr,nullptr,&post.pbr,&maps,nullptr,
        AlphaBlendTargetScope::ImpostorAvatarAlpha,false,&receiver,&screen)==E_INVALIDARG&&!prepared.ready()&&
        base::accepted::info->GetNumStoredMessages()==clean,"receiver overrides alone cannot certify a bare unrecorded source map owner");
    admissionChecks+=3;
    const auto begin=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(prepared.create(device,post.avatar,post.view,post.lighting,nullptr,nullptr,&post.pbr,&maps,nullptr,
        AlphaBlendTargetScope::ImpostorAvatarAlpha,true,&receiver,&screen)),"explicit source scope prepares exact same-list map descriptors without waiting for a different producer");
    base::samplerSpans.emplace_back(begin,base::accepted::info->GetNumStoredMessages());
    TerrainPipelineConfig config; TerrainTargetSet targets;
    require(SUCCEEDED(targets.prepare(device,config,base::side,base::side,DXGI_FORMAT_D24_UNORM_S8_UINT)),"same-list source scope owns actual RGBA8/D24 target contracts");
    CloudCommandContext commands,other;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&
        SUCCEEDED(other.create(device,queue))&&SUCCEEDED(other.begin()),"two distinct actual native direct lists prove producer-list identity");
    const auto before=base::accepted::info->GetNumStoredMessages();
    require(prepared.record(commands.list(),targets.resource(0),targets.depth(),base::side,base::side)==E_INVALIDARG&&!prepared.recorded()&&
        base::accepted::info->GetNumStoredMessages()==before,"prepared receiver refuses before maps were recorded and remains retryable without commands");
    ++admissionChecks;
    const auto clear=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(maps.record(commands.list())),"actual source maps record on precise later receiver list");
    base::clearSpans.emplace_back(clear,base::accepted::info->GetNumStoredMessages());
    const auto foreign=base::accepted::info->GetNumStoredMessages();
    require(prepared.record(other.list(),targets.resource(0),targets.depth(),base::side,base::side)==E_INVALIDARG&&!prepared.recorded()&&
        base::accepted::info->GetNumStoredMessages()==foreign,"recorded same-device foreign-list map producer cannot certify standalone atlas receiver");
    ++admissionChecks;
    const auto targetClear=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(targets.reserve(commands.fence(),commands.recordingValue())),"source scope target remains owned through true direct-list completion");
    const auto rtv=targets.rtv(0),dsv=targets.dsv(); const Pixel zero{};
    commands.list()->ClearRenderTargetView(rtv,zero.data(),0,nullptr);
    commands.list()->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
    base::clearSpans.emplace_back(targetClear,base::accepted::info->GetNumStoredMessages());
    require(SUCCEEDED(prepared.record(commands.list(),targets.resource(0),targets.depth(),base::side,base::side))&&
        SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"correct same-list retry renders atlas-local shadowed receiver under one authoritative fence");
}
static base::Image retainedProducer(ID3D12Device* device,ID3D12CommandQueue* queue,
    const DirectionalShadowSnapshot& bank,const DirectionalShadowParameters& receiver,
    const std::array<float,2>& screen,unsigned destroyMode)
{
    auto maps=std::make_unique<DirectionalShadowRenderer>();
    const auto mapBegin=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(maps->create(device,bank)),"prepared receiver lifetime fixture creates independent caster map owner");
    base::samplerSpans.emplace_back(mapBegin,base::accepted::info->GetNumStoredMessages());
    auto source=generation(body(),eyes(),true); auto post=source.avatarPost[0]; AlphaBlendSceneRecorder prepared;
    const auto begin=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(prepared.create(device,post.avatar,post.view,post.lighting,nullptr,nullptr,&post.pbr,maps.get(),nullptr,
        AlphaBlendTargetScope::ImpostorAvatarAlpha,true,&receiver,&screen)),"prepared receiver owns map recording proof and complete immutable producer dependencies at creation");
    base::samplerSpans.emplace_back(begin,base::accepted::info->GetNumStoredMessages()); source={}; post={};
    TerrainPipelineConfig config; TerrainTargetSet targets;
    require(SUCCEEDED(targets.prepare(device,config,base::side,base::side,DXGI_FORMAT_D24_UNORM_S8_UINT)),"retained producer fixture source RGBA8/D24 targets");
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"retained shadow producer and receiver use same actual direct list");
    const auto clear=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(maps->record(commands.list())),"native map producer records all caster inputs before its caller owner can expire");
    base::clearSpans.emplace_back(clear,base::accepted::info->GetNumStoredMessages());
    if(destroyMode==1) {
        auto moved=std::make_unique<DirectionalShadowRenderer>(std::move(*maps)); maps.reset(); moved.reset();
    } else if(destroyMode==2) maps.reset();
    const auto targetClear=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(targets.reserve(commands.fence(),commands.recordingValue())),"held receiver submission reserves exact source targets");
    const auto rtv=targets.rtv(0),dsv=targets.dsv(); const Pixel zero{};
    commands.list()->ClearRenderTargetView(rtv,zero.data(),0,nullptr);
    commands.list()->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
    base::clearSpans.emplace_back(targetClear,base::accepted::info->GetNumStoredMessages());
    require(SUCCEEDED(prepared.record(commands.list(),targets.resource(0),targets.depth(),base::side,base::side)),
        "retained shared recording proof permits exact-list receiver after producer owner destruction or move");
    base::transition(commands.list(),targets.resource(0),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    base::transition(commands.list(),targets.depth(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    CloudReadback color; require(SUCCEEDED(color.create(device,targets.resource(0),base::side,base::side))&&
        SUCCEEDED(color.record(commands.list(),targets.resource(0))),"held shadow receiver color is observed without caller producer owner");
    base::Depth24Readback depth; depth.record(device,commands.list(),targets.depth());
    Com<ID3D12Fence> gate;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&
        SUCCEEDED(commands.submit()),"hold true same-list final receiver fence while original source/post/caster owners are gone");
    require(commands.ready()==E_PENDING,"actual final receiver fence remains pending while shared proof and all producer dependencies are retained");
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(commands.wait(30000)),"native caster uploads, PSOs, descriptors, map targets and receiver survive final held fence");
    base::Image result; result.depth=depth.read(); unsigned visible=0;
    for(unsigned y=0;y<base::side;++y) for(unsigned x=0;x<base::side;++x) {
        auto& pixel=result.planes[0][y*base::side+x]; require(SUCCEEDED(color.copyRgbaPixel(x,y,pixel)),"retired retained-producer shadow receiver typed RGBA8 color");
        visible+=pixel[0]>0||pixel[1]>0||pixel[2]>0;
    }
    require(visible>0,"producer lifetime regression renders genuine post-eye pixels"); return result;
}
static void producerOwnership(ID3D12Device* device,ID3D12CommandQueue* queue,
    const DirectionalShadowSnapshot& bank,const DirectionalShadowParameters& receiver,const std::array<float,2>& screen)
{
    auto maps=std::make_unique<DirectionalShadowRenderer>(); const auto mapBegin=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(maps->create(device,bank)),"destroyed-unrecorded fixture creates native prepared map owner");
    base::samplerSpans.emplace_back(mapBegin,base::accepted::info->GetNumStoredMessages());
    const auto source=generation(body(),eyes(),true); const auto& post=source.avatarPost[0]; AlphaBlendSceneRecorder prepared;
    const auto begin=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(prepared.create(device,post.avatar,post.view,post.lighting,nullptr,nullptr,&post.pbr,maps.get(),nullptr,
        AlphaBlendTargetScope::ImpostorAvatarAlpha,true,&receiver,&screen)),"unrecorded preparation retains safe immutable recording proof without borrowing caller renderer");
    base::samplerSpans.emplace_back(begin,base::accepted::info->GetNumStoredMessages()); maps.reset();
    TerrainPipelineConfig config; TerrainTargetSet targets;
    require(SUCCEEDED(targets.prepare(device,config,base::side,base::side,DXGI_FORMAT_D24_UNORM_S8_UINT)),"destroyed-unrecorded fixture RGBA8/D24 targets");
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"destroyed-unrecorded preparation has actual direct consumer list");
    const auto clean=base::accepted::info->GetNumStoredMessages();
    require(prepared.record(commands.list(),targets.resource(0),targets.depth(),base::side,base::side)==E_INVALIDARG&&!prepared.recorded()&&
        base::accepted::info->GetNumStoredMessages()==clean,"destroyed unrecorded producer safely refuses exact-list receiver without UAF or commands");
    ++destroyedUnrecordedChecks;
    const auto retained=retainedProducer(device,queue,bank,receiver,screen,0);
    for(unsigned mode:{1u,2u}) {
        const auto expired=retainedProducer(device,queue,bank,receiver,screen,mode);
        require(expired.planes[0]==retained.planes[0]&&expired.depth==retained.depth,
            "moving/destroying caller map owner before receiver record preserves all real color/D24 pixels exactly through held fence");
        ++retainedProducerPairs;
    }
}
static void cases(base::Oracle& deferred,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    PostOracle post(true); auto bank=casters(parameters()); verifyNativeMaps(device,queue,*bank);
    const std::array<float,2> screen{{37,29}};
    const std::array<DirectionalShadowParameters,2> baseline{{parameters(),parameters()}};
    auto actual=pair(deferred,post,device,queue,bank,baseline,screen,"classic true HAS_SUN_SHADOW source with independent 5-tap PCF map fixture");
    SourceTargets control(deferred,true); const auto inputs=eyes();
    const auto shadowed=stockGenerate(deferred,post,control,inputs,baseline,screen);
    const auto bypass=stockGenerate(deferred,post,control,inputs,baseline,screen,true);
    bypassPixels=differences(shadowed,bypass); require(bypassPixels>0,"wrong cube_snapshot1 bypass changes actual post-eye cached color beyond original bounds");
    const auto unshadowed=base::produce(device,queue,generation(body(),inputs,true),true);
    shadowPixels=differences(actual.pixels,unshadowed.pixels); require(shadowPixels>0,"actual native post-eye shadow contribution is visible beyond unchanged RGBA8 bounds");
    unchangedMaterialPlanes(actual.pixels,unshadowed.pixels);
    auto changed=baseline; for(auto& p:changed) for(auto& matrix:p.eyeToShadow) matrix[3]=2;
    auto moved=pair(deferred,post,device,queue,bank,changed,screen,"actual off-center per-pass receiver shadow matrices affect sampled source cache");
    matrixPixels=differences(shadowed,stockGenerate(deferred,post,control,inputs,changed,screen));
    require(matrixPixels>0&&differences(actual.pixels,moved.pixels)>0,"wrong receiver matrices detect an actual source shadow contribution in both APIs");
    changed=baseline; for(auto& p:changed) p.bias=-.7f;
    auto biased=pair(deferred,post,device,queue,bank,changed,screen,"actual linked comparison bias preserves source cache shadow receiver semantics");
    biasPixels=differences(shadowed,stockGenerate(deferred,post,control,inputs,changed,screen));
    require(biasPixels>0&&differences(actual.pixels,biased.pixels)>0,"wrong linked bias has decisive post-eye source contrast in both APIs");
    changed=baseline; for(auto& p:changed) { p.clip={{.25f,.5f,2,8}}; p.sunUp=false; p.moonDirection={{.6f,0,.8f}}; p.offset=.5f; }
    auto moon=pair(deferred,post,device,queue,bank,changed,screen,"moon direction/offset and genuine alternate cascade affect owned source receiver");
    const auto moonExpected=stockGenerate(deferred,post,control,inputs,changed,screen);
    directionPixels=differences(shadowed,moonExpected);
    require(directionPixels>0&&differences(actual.pixels,moon.pixels)>0,"moon selection and alternate cascade actually change source cache in both APIs");
    auto wrongCascade=changed; for(auto& p:wrongCascade) p.clip=baseline[0].clip;
    cascadePixels=differences(moonExpected,stockGenerate(deferred,post,control,inputs,wrongCascade,screen));
    require(cascadePixels>0,"actual different captured cascade footprints make wrong cascade selection observable");
    changed=baseline; for(auto& p:changed) { p.replaceShadows=true; p.penumbra=1.2f; }
    (void)pair(deferred,post,device,queue,bank,changed,screen,"actual 16-tap Poisson replacement uses linked screen_res independent from 16px atlas extent");
    const auto smooth=stockGenerate(deferred,post,control,inputs,changed,screen);
    const std::array<float,2> wrongScreen{{float(base::side),float(base::side)}};
    screenPixels=differences(smooth,stockGenerate(deferred,post,control,inputs,changed,wrongScreen));
    require(screenPixels>0,"substituting source atlas dimensions for actual linked screen_res changes genuine rotated PCF pixels");
    changed=baseline; for(auto& matrix:changed[1].eyeToShadow) matrix[3]=2;
    auto separatePasses=pair(deferred,post,device,queue,bank,changed,screen,"two real eye passes retain distinct linked shadow receiver uniforms on one native map bank");
    perPassPixels=differences(shadowed,stockGenerate(deferred,post,control,inputs,changed,screen));
    require(perPassPixels>0&&differences(actual.pixels,separatePasses.pixels)>0,"wrong reuse of first pass receiver constants changes actual second source eye invocation");
    admission(device,queue,bank,baseline,screen); recorderScope(device,queue,*bank,baseline[0],screen);
    producerOwnership(device,queue,*bank,baseline[0],screen);
    // Every scoped atlas owner and caller source expires inside this lambda.
    // The sole returned frame is the only surviving cached image lease, and
    // consume holds its final GPU fence while it clears the caller frame.
    auto soleFrame=[&]() { auto source=nativeSource(inputs,bank,baseline,screen);
        auto generated=base::produce(device,queue,std::move(source),true); return base::frame({base::billboard(generated.image)}); }();
    auto referenceTarget=SourceTargets(deferred,true); (void)stockGenerate(deferred,post,referenceTarget,inputs,baseline,screen);
    auto draw=soleFrame.draws[0]; base::GlTargets terminal(deferred,false); terminal.bind(); deferred.terminalDraw(draw,referenceTarget);
    draw={}; bank.reset(); actual={}; moved={}; biased={}; moon={}; separatePasses={};
    base::compareTerminal(base::consume(device,queue,std::move(soleFrame),true),terminal.read(),"sole consumer retains shadowed atlas after producer/source/map callers expire");
    std::cout<<"[PASS] Impostor classic same-list shadow pairs="<<shadowPairs<<" nativeMapPixels="<<nativeMapPixels
        <<" shadowPixels="<<shadowPixels<<" cubeBypass="<<bypassPixels<<" wrongMatrix="<<matrixPixels<<" wrongBias="<<biasPixels
        <<" moonDirection="<<directionPixels<<" wrongCascade="<<cascadePixels<<" preallocationNegatives="<<admissionChecks
        <<" wrongSecondPass="<<perPassPixels<<" wrongScreenResolution="<<screenPixels
        <<" retainedProducerPairs="<<retainedProducerPairs<<" destroyedUnrecordedChecks="<<destroyedUnrecordedChecks
        <<" producerFenceHeld=1 finalConsumerFenceHeld=1 externalProducerTicket=0 GLShadowOrAtlasUploadsToNative=0 originalBounds=.0041/.00006 D24Steps=2"<<std::endl;
}
} }
