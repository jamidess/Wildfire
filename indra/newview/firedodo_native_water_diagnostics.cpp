// <FS:Firedodo>
// firedodo_native_water_diagnostics.cpp
// Native D3D12 Water, PBR Mesh, Legacy Material, Bump, Alpha, Glow, and Fullbright diagnostic & scene validation passes.

#include "llviewerprecompiledheaders.h"
#include "firedodo_render_bridge_internal.h"

bool FiredodoRenderBridge::runNativePbrMeshDiagnostic(
    const firedodo_native::PbrMeshSnapshot& snapshot,
    const firedodo_native::GrassFrameView& view,
    const firedodo_native::TerrainLightingParameters* lightingParameters)
{
    // Each PBR pool is staged once and lit at the same late-lighting
    // boundary as the terrain and other meshes, before native water and DLSS.
    if(!nativeTerrainSkyPresentationIncludesPbrMesh() || !snapshot.ready() ||
       !view.valid(snapshot.draws().size()) || !lightingParameters || !lightingParameters->valid())
        return false;
    if(!initD3D12Backend() || !mD3D12Device || !mD3D12Queue) return false;
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    auto* layers=static_cast<NativeTerrainSkyTreeLayerSet*>(mNativeTerrainSkyTreeLayers);
    if(!layers)
    {
        layers=new NativeTerrainSkyTreeLayerSet();
        layers->frame=snapshot.identity().frame; layers->width=view.width; layers->height=view.height;
        mNativeTerrainSkyTreeLayers=layers;
    }
    if(layers->frame!=snapshot.identity().frame || layers->width!=view.width ||
       layers->height!=view.height || layers->pbrMeshCount(snapshot.mode())!=0 ||
       layers->owners.size()+layers->grassOwners.size()>=firedodo_native::LitSceneLayerSet::capacity-1)
    {
        LL_WARNS("Firedodo") << "NativePbrMeshOnce rejected stale, duplicate or excessive geometry layer." << LL_ENDL;
        return false;
    }
    auto candidate=std::make_unique<NativeGrassDiagnosticOwner>();
    candidate->pbrMode=snapshot.mode();
    candidate->pbrDrawCount=snapshot.draws().size();
    candidate->pbrRiggedDrawCount=static_cast<std::size_t>(std::count_if(
        snapshot.draws().begin(),snapshot.draws().end(),[](const auto& draw) { return draw.skinned; }));
    candidate->pbrRenderer=std::make_unique<firedodo_native::PbrMeshRenderer>();
    firedodo_native::TerrainPipelineConfig config;
    config.layout=firedodo_native::CloudTargetLayout::ViewerHDR; config.emissive=true;
    std::string diagnostics;
    HRESULT hr=candidate->pbrRenderer->create(device,queue,config,snapshot,&diagnostics);
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativePbrMeshOnce creation failed hr=0x" << std::hex << hr
            << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    }
    auto* owner=candidate.get();
    layers->grassOwners.push_back(std::move(candidate));
    owner->frame=snapshot.identity().frame; owner->revision=snapshot.identity().revision;
    owner->width=view.width; owner->height=view.height;
    auto& renderer=*owner->pbrRenderer;
    const auto fail=[&](const char* stage)
    {
        LL_WARNS("Firedodo") << "NativePbrMeshOnce FAIL frame=" << owner->frame
            << " stage=" << stage << " hr=0x" << std::hex << hr << std::dec
            << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    };
    hr=renderer.record(snapshot,view);
    if(SUCCEEDED(hr)) hr=renderer.snapshot(owner->outputSnapshot);
    for(unsigned index=0;SUCCEEDED(hr) && index<4;++index)
    {
        auto& readback=index==3?owner->emissiveReadback:owner->readbacks[index];
        hr=readback.create(device,renderer.output(index),view.width,view.height);
        if(SUCCEEDED(hr)) hr=readback.record(renderer.readbackCommands(),renderer.output(index));
    }
    if(SUCCEEDED(hr)) hr=owner->depthReadback.create(device,renderer.depthOutput(),view.width,view.height);
    if(SUCCEEDED(hr)) hr=owner->depthReadback.record(renderer.readbackCommands(),renderer.depthOutput());
    if(FAILED(hr)) return fail("material-record");
    hr=renderer.submit();
    if(FAILED(hr)) { owner->uncertain=renderer.poisoned(); return fail("material-submit"); }
    owner->submitted=true; hr=renderer.wait(5000);
    if(FAILED(hr)) { owner->uncertain=renderer.poisoned(); return fail("material-retire"); }
    owner->submitted=false;
    std::array<firedodo_native::CloudReadbackStats,4> materialStats{};
    firedodo_native::CloudReadbackStats depthStats;
    const std::uint64_t pixels=std::uint64_t(view.width)*view.height;
    for(unsigned index=0;index<4;++index)
    {
        auto& readback=index==3?owner->emissiveReadback:owner->readbacks[index];
        hr=readback.inspect(materialStats[index]);
        if(FAILED(hr) || !materialStats[index].finite || materialStats[index].pixels!=pixels)
            return fail("material-inspect");
    }
    hr=owner->depthReadback.inspect(depthStats);
    if(FAILED(hr) || !depthStats.finite || depthStats.pixels!=pixels ||
       depthStats.minimum<0.f || depthStats.maximum>1.f) return fail("depth-inspect");
    firedodo_native::Frame frame;
    frame.number=owner->frame; frame.reset=firedodo_native::Reset::FirstFrame;
    frame.preExposure=lightingParameters->preExposure;
    firedodo_native::TerrainSceneInput sceneInput;
    owner->sceneOwner=std::make_unique<firedodo_native::TerrainSceneFrameOwner>();
    owner->scene=std::make_unique<firedodo_native::TerrainDeferredSceneFrame>();
    owner->sceneCommands=std::make_unique<firedodo_native::CloudCommandContext>();
    hr=owner->sceneOwner->adopt(std::move(owner->outputSnapshot),frame,{view.width,view.height},
        sceneInput,owner->coverage())?S_OK:E_INVALIDARG;
    if(SUCCEEDED(hr)) hr=owner->sceneCommands->create(device,queue);
    if(SUCCEEDED(hr)) hr=owner->sceneCommands->begin();
    if(SUCCEEDED(hr)) hr=owner->scene->record(device,owner->sceneCommands->list(),sceneInput);
    if(SUCCEEDED(hr)) hr=owner->sceneCommands->submit();
    if(SUCCEEDED(hr))
    {
        owner->sceneSubmitted=true; hr=owner->sceneCommands->wait(5000);
        if(SUCCEEDED(hr)) owner->sceneSubmitted=false;
    }
    if(FAILED(hr))
    {
        owner->uncertain=owner->sceneCommands->poisoned(); return fail("scene-transfer");
    }
    LL_INFOS("Firedodo") << "NativePbrMeshOnce PASS frame=" << owner->frame
        << " extent=" << view.width << 'x' << view.height << " draws=" << snapshot.draws().size()
        << " vertices=" << snapshot.vertices().size() << " indices=" << snapshot.indices().size()
        << " textures=" << snapshot.textures().size() << " coverage=" << owner->coverage()
        << " alphaMask=" << (snapshot.mode()==firedodo_native::PbrMeshMode::AlphaMask)
        << " riggedDraws=" << std::count_if(snapshot.draws().begin(),snapshot.draws().end(),
            [](const auto& draw) { return draw.skinned; })
        << " emissiveNonzero=" << materialStats[3].nonzeroPixels
        << " path=owned-pbr-mesh,native-gpu-skinning,opaque-or-alpha-mask,four-material-mrt,scene-owned-depth,late-native-lighting" << LL_ENDL;
    return true;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationIncludesBump() const
{
    return nativeTerrainSkyPresentationIncludesLegacyMaterial();
}

bool FiredodoRenderBridge::runNativeBumpDiagnostic(
    const firedodo_native::LegacyMaterialSnapshot& snapshot,
    const firedodo_native::GrassFrameView& view,
    const firedodo_native::TerrainLightingParameters* lightingParameters)
{
    // The deferred BUMP pool is staged once and lit at the same late-lighting
    // boundary as the terrain and other meshes, before native water and DLSS.
    if(!nativeTerrainSkyPresentationIncludesBump() || !snapshot.ready() ||
       !view.valid(snapshot.draws().size()) || !lightingParameters || !lightingParameters->valid())
        return false;
    if(!initD3D12Backend() || !mD3D12Device || !mD3D12Queue) return false;
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    auto* layers=static_cast<NativeTerrainSkyTreeLayerSet*>(mNativeTerrainSkyTreeLayers);
    if(!layers)
    {
        layers=new NativeTerrainSkyTreeLayerSet();
        layers->frame=snapshot.identity().frame; layers->width=view.width; layers->height=view.height;
        mNativeTerrainSkyTreeLayers=layers;
    }
    if(layers->frame!=snapshot.identity().frame || layers->width!=view.width ||
       layers->height!=view.height || layers->bumpCount()!=0 ||
       layers->owners.size()+layers->grassOwners.size()>=firedodo_native::LitSceneLayerSet::capacity-1)
    {
        LL_WARNS("Firedodo") << "NativeBumpOnce rejected stale, duplicate or excessive geometry layer." << LL_ENDL;
        return false;
    }
    auto candidate=std::make_unique<NativeGrassDiagnosticOwner>();
    candidate->legacyMasked=std::any_of(snapshot.draws().begin(),snapshot.draws().end(),
        [](const auto& draw) { return draw.material.alphaMode==firedodo_native::LegacyMaterialAlphaMode::AlphaMask; });
    candidate->legacyDrawCount=snapshot.draws().size();
    candidate->legacyRiggedDrawCount=static_cast<std::size_t>(std::count_if(
        snapshot.draws().begin(),snapshot.draws().end(),[](const auto& draw) { return draw.skinned; }));
    candidate->bumpRenderer=std::make_unique<firedodo_native::BumpRenderer>();
    firedodo_native::TerrainPipelineConfig config;
    config.layout=firedodo_native::CloudTargetLayout::ViewerHDR; config.emissive=true;
    std::string diagnostics;
    HRESULT hr=candidate->bumpRenderer->create(device,queue,config,snapshot,&diagnostics);
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeBumpOnce creation failed hr=0x" << std::hex << hr
            << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    }
    auto* owner=candidate.get();
    layers->grassOwners.push_back(std::move(candidate));
    owner->frame=snapshot.identity().frame; owner->revision=snapshot.identity().revision;
    owner->width=view.width; owner->height=view.height;
    auto& renderer=*owner->bumpRenderer;
    const auto fail=[&](const char* stage)
    {
        LL_WARNS("Firedodo") << "NativeBumpOnce FAIL frame=" << owner->frame
            << " stage=" << stage << " hr=0x" << std::hex << hr << std::dec
            << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    };
    hr=renderer.record(snapshot,view);
    if(SUCCEEDED(hr)) hr=renderer.snapshot(owner->outputSnapshot);
    for(unsigned index=0;SUCCEEDED(hr) && index<4;++index)
    {
        auto& readback=index==3?owner->emissiveReadback:owner->readbacks[index];
        hr=readback.create(device,renderer.output(index),view.width,view.height);
        if(SUCCEEDED(hr)) hr=readback.record(renderer.readbackCommands(),renderer.output(index));
    }
    if(SUCCEEDED(hr)) hr=owner->depthReadback.create(device,renderer.depthOutput(),view.width,view.height);
    if(SUCCEEDED(hr)) hr=owner->depthReadback.record(renderer.readbackCommands(),renderer.depthOutput());
    if(FAILED(hr)) return fail("material-record");
    hr=renderer.submit();
    if(FAILED(hr)) { owner->uncertain=renderer.poisoned(); return fail("material-submit"); }
    owner->submitted=true; hr=renderer.wait(5000);
    if(FAILED(hr)) { owner->uncertain=renderer.poisoned(); return fail("material-retire"); }
    owner->submitted=false;
    std::array<firedodo_native::CloudReadbackStats,4> materialStats{};
    firedodo_native::CloudReadbackStats depthStats;
    const std::uint64_t pixels=std::uint64_t(view.width)*view.height;
    for(unsigned index=0;index<4;++index)
    {
        auto& readback=index==3?owner->emissiveReadback:owner->readbacks[index];
        hr=readback.inspect(materialStats[index]);
        if(FAILED(hr) || !materialStats[index].finite || materialStats[index].pixels!=pixels)
            return fail("material-inspect");
    }
    hr=owner->depthReadback.inspect(depthStats);
    if(FAILED(hr) || !depthStats.finite || depthStats.pixels!=pixels ||
       depthStats.minimum<0.f || depthStats.maximum>1.f) return fail("depth-inspect");
    firedodo_native::Frame frame;
    frame.number=owner->frame; frame.reset=firedodo_native::Reset::FirstFrame;
    frame.preExposure=lightingParameters->preExposure;
    firedodo_native::TerrainSceneInput sceneInput;
    owner->sceneOwner=std::make_unique<firedodo_native::TerrainSceneFrameOwner>();
    owner->scene=std::make_unique<firedodo_native::TerrainDeferredSceneFrame>();
    owner->sceneCommands=std::make_unique<firedodo_native::CloudCommandContext>();
    hr=owner->sceneOwner->adopt(std::move(owner->outputSnapshot),frame,{view.width,view.height},
        sceneInput,owner->coverage())?S_OK:E_INVALIDARG;
    if(SUCCEEDED(hr)) hr=owner->sceneCommands->create(device,queue);
    if(SUCCEEDED(hr)) hr=owner->sceneCommands->begin();
    if(SUCCEEDED(hr)) hr=owner->scene->record(device,owner->sceneCommands->list(),sceneInput);
    if(SUCCEEDED(hr)) hr=owner->sceneCommands->submit();
    if(SUCCEEDED(hr))
    {
        owner->sceneSubmitted=true; hr=owner->sceneCommands->wait(5000);
        if(SUCCEEDED(hr)) owner->sceneSubmitted=false;
    }
    if(FAILED(hr))
    {
        owner->uncertain=owner->sceneCommands->poisoned(); return fail("scene-transfer");
    }
    LL_INFOS("Firedodo") << "NativeBumpOnce PASS frame=" << owner->frame
        << " extent=" << view.width << 'x' << view.height << " draws=" << snapshot.draws().size()
        << " vertices=" << snapshot.vertices().size() << " indices=" << snapshot.indices().size()
        << " textures=" << snapshot.textures().size() << " coverage=" << owner->coverage()
        << " alphaMask=" << owner->legacyMasked
        << " riggedDraws=" << std::count_if(snapshot.draws().begin(),snapshot.draws().end(),
            [](const auto& draw) { return draw.skinned; })
        << " emissiveNonzero=" << materialStats[3].nonzeroPixels
        << " path=owned-deferred-bump,native-gpu-skinning,per-vertex-tbn,raw-cutoff-shine,four-material-mrt,scene-owned-depth,late-native-lighting" << LL_ENDL;
    return true;
}

bool FiredodoRenderBridge::runNativeLegacyMaterialDiagnostic(
    const firedodo_native::LegacyMaterialSnapshot& snapshot,
    const firedodo_native::GrassFrameView& view,
    const firedodo_native::TerrainLightingParameters* lightingParameters)
{
    // The legacy material pool is staged once and lit at the same late-lighting
    // boundary as the terrain and other meshes, before native water and DLSS.
    if(!nativeTerrainSkyPresentationIncludesLegacyMaterial() || !snapshot.ready() ||
       !view.valid(snapshot.draws().size()) || !lightingParameters || !lightingParameters->valid())
        return false;
    if(!initD3D12Backend() || !mD3D12Device || !mD3D12Queue) return false;
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    auto* layers=static_cast<NativeTerrainSkyTreeLayerSet*>(mNativeTerrainSkyTreeLayers);
    if(!layers)
    {
        layers=new NativeTerrainSkyTreeLayerSet();
        layers->frame=snapshot.identity().frame; layers->width=view.width; layers->height=view.height;
        mNativeTerrainSkyTreeLayers=layers;
    }
    if(layers->frame!=snapshot.identity().frame || layers->width!=view.width ||
       layers->height!=view.height || std::any_of(layers->grassOwners.begin(),layers->grassOwners.end(),
           [](const auto& layer) { return layer->legacyRenderer!=nullptr; }) ||
       layers->owners.size()+layers->grassOwners.size()>=firedodo_native::LitSceneLayerSet::capacity-1)
    {
        LL_WARNS("Firedodo") << "NativeLegacyMaterialOnce rejected stale, duplicate or excessive geometry layer." << LL_ENDL;
        return false;
    }
    auto candidate=std::make_unique<NativeGrassDiagnosticOwner>();
    candidate->legacyMasked=std::any_of(snapshot.draws().begin(),snapshot.draws().end(),
        [](const auto& draw) { return draw.material.alphaMode==firedodo_native::LegacyMaterialAlphaMode::AlphaMask; });
    candidate->legacyDrawCount=snapshot.draws().size();
    candidate->legacyRiggedDrawCount=static_cast<std::size_t>(std::count_if(
        snapshot.draws().begin(),snapshot.draws().end(),[](const auto& draw) { return draw.skinned; }));
    candidate->legacyRenderer=std::make_unique<firedodo_native::LegacyMaterialRenderer>();
    firedodo_native::TerrainPipelineConfig config;
    config.layout=firedodo_native::CloudTargetLayout::ViewerHDR; config.emissive=true;
    std::string diagnostics;
    HRESULT hr=candidate->legacyRenderer->create(device,queue,config,snapshot,&diagnostics);
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeLegacyMaterialOnce creation failed hr=0x" << std::hex << hr
            << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    }
    auto* owner=candidate.get();
    layers->grassOwners.push_back(std::move(candidate));
    owner->frame=snapshot.identity().frame; owner->revision=snapshot.identity().revision;
    owner->width=view.width; owner->height=view.height;
    auto& renderer=*owner->legacyRenderer;
    const auto fail=[&](const char* stage)
    {
        LL_WARNS("Firedodo") << "NativeLegacyMaterialOnce FAIL frame=" << owner->frame
            << " stage=" << stage << " hr=0x" << std::hex << hr << std::dec
            << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    };
    hr=renderer.record(snapshot,view);
    if(SUCCEEDED(hr)) hr=renderer.snapshot(owner->outputSnapshot);
    for(unsigned index=0;SUCCEEDED(hr) && index<4;++index)
    {
        auto& readback=index==3?owner->emissiveReadback:owner->readbacks[index];
        hr=readback.create(device,renderer.output(index),view.width,view.height);
        if(SUCCEEDED(hr)) hr=readback.record(renderer.readbackCommands(),renderer.output(index));
    }
    if(SUCCEEDED(hr)) hr=owner->depthReadback.create(device,renderer.depthOutput(),view.width,view.height);
    if(SUCCEEDED(hr)) hr=owner->depthReadback.record(renderer.readbackCommands(),renderer.depthOutput());
    if(FAILED(hr)) return fail("material-record");
    hr=renderer.submit();
    if(FAILED(hr)) { owner->uncertain=renderer.poisoned(); return fail("material-submit"); }
    owner->submitted=true; hr=renderer.wait(5000);
    if(FAILED(hr)) { owner->uncertain=renderer.poisoned(); return fail("material-retire"); }
    owner->submitted=false;
    std::array<firedodo_native::CloudReadbackStats,4> materialStats{};
    firedodo_native::CloudReadbackStats depthStats;
    const std::uint64_t pixels=std::uint64_t(view.width)*view.height;
    for(unsigned index=0;index<4;++index)
    {
        auto& readback=index==3?owner->emissiveReadback:owner->readbacks[index];
        hr=readback.inspect(materialStats[index]);
        if(FAILED(hr) || !materialStats[index].finite || materialStats[index].pixels!=pixels)
            return fail("material-inspect");
    }
    hr=owner->depthReadback.inspect(depthStats);
    if(FAILED(hr) || !depthStats.finite || depthStats.pixels!=pixels ||
       depthStats.minimum<0.f || depthStats.maximum>1.f) return fail("depth-inspect");
    firedodo_native::Frame frame;
    frame.number=owner->frame; frame.reset=firedodo_native::Reset::FirstFrame;
    frame.preExposure=lightingParameters->preExposure;
    firedodo_native::TerrainSceneInput sceneInput;
    owner->sceneOwner=std::make_unique<firedodo_native::TerrainSceneFrameOwner>();
    owner->scene=std::make_unique<firedodo_native::TerrainDeferredSceneFrame>();
    owner->sceneCommands=std::make_unique<firedodo_native::CloudCommandContext>();
    hr=owner->sceneOwner->adopt(std::move(owner->outputSnapshot),frame,{view.width,view.height},
        sceneInput,owner->coverage())?S_OK:E_INVALIDARG;
    if(SUCCEEDED(hr)) hr=owner->sceneCommands->create(device,queue);
    if(SUCCEEDED(hr)) hr=owner->sceneCommands->begin();
    if(SUCCEEDED(hr)) hr=owner->scene->record(device,owner->sceneCommands->list(),sceneInput);
    if(SUCCEEDED(hr)) hr=owner->sceneCommands->submit();
    if(SUCCEEDED(hr))
    {
        owner->sceneSubmitted=true; hr=owner->sceneCommands->wait(5000);
        if(SUCCEEDED(hr)) owner->sceneSubmitted=false;
    }
    if(FAILED(hr))
    {
        owner->uncertain=owner->sceneCommands->poisoned(); return fail("scene-transfer");
    }
    LL_INFOS("Firedodo") << "NativeLegacyMaterialOnce PASS frame=" << owner->frame
        << " extent=" << view.width << 'x' << view.height << " draws=" << snapshot.draws().size()
        << " vertices=" << snapshot.vertices().size() << " indices=" << snapshot.indices().size()
        << " textures=" << snapshot.textures().size() << " coverage=" << owner->coverage()
        << " alphaMask=" << owner->legacyMasked
        << " riggedDraws=" << std::count_if(snapshot.draws().begin(),snapshot.draws().end(),
            [](const auto& draw) { return draw.skinned; })
        << " emissiveNonzero=" << materialStats[3].nonzeroPixels
        << " path=owned-legacy-material,native-gpu-skinning,normal-specular-emissive,four-material-mrt,scene-owned-depth,late-native-lighting" << LL_ENDL;
    return true;
}

bool FiredodoRenderBridge::captureNativeWaterColorReference(
    firedodo_native::WaterColorReference& reference)
{
    reference={};
#if !LL_WINDOWS
    gGL.flush();
    GLint fbo=0,drawBuffer=0,viewport[4]={},type=0,name=0,level=0,samples=0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&fbo);
    glGetIntegerv(GL_DRAW_BUFFER0,&drawBuffer);
    glGetIntegerv(GL_VIEWPORT,viewport); glGetIntegerv(GL_SAMPLES,&samples);
    GLboolean mask[4]={}; glGetBooleanv(GL_COLOR_WRITEMASK,mask);
    bool valid=fbo>0 && drawBuffer==GL_COLOR_ATTACHMENT0 && !samples &&
        !glIsEnabled(GL_BLEND) && mask[0] && mask[1] && mask[2] &&
        viewport[0]==0 && viewport[1]==0 && viewport[2]>0 && viewport[3]>0 &&
        viewport[2]<=4096 && viewport[3]<=4096;
    if(valid)
    {
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
            GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&type);
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
            GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&name);
        if(type==GL_TEXTURE)
            glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
                GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL,&level);
        valid=type==GL_TEXTURE && name>0 && !level;
        if(valid)
        {
            GLint binding=0,format=0;
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&binding);
            glBindTexture(GL_TEXTURE_2D,static_cast<GLuint>(name));
            glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_INTERNAL_FORMAT,&format);
            glBindTexture(GL_TEXTURE_2D,static_cast<GLuint>(binding));
            reference.internalFormat=static_cast<std::uint32_t>(format);
            valid=firedodo_native::waterColorPrecisionFromGL(reference.internalFormat)!=
                firedodo_native::WaterColorPrecision::Unspecified;
            if(!valid) LL_WARNS("Firedodo") << "NativeWaterCompareOnce unsupported production color format=0x"
                << std::hex << format << std::dec << LL_ENDL;
        }
    }
    struct Api
    {
        void glBindBuffer(GLenum target,GLuint id) { ::glBindBuffer(target,id); }
        void glBindFramebuffer(GLenum target,GLuint id) { ::glBindFramebuffer(target,id); }
    } api;
    int width=viewport[2],height=viewport[3];
    if(valid)
    {
        try
        {
            valid=firedodo_alpha_capture::readRGBA(api,width,height,
                static_cast<GLuint>(name),reference.color) &&
                width==viewport[2] && height==viewport[3];
        }
        catch(const std::exception&) { valid=false; }
    }
    const auto error=glGetError(); valid=valid && error==GL_NO_ERROR;
    if(!valid)
    {
        reference={};
        LL_WARNS("Firedodo") << "NativeWaterCompareOnce reference rejected fbo=" << fbo
            << " drawBuffer=" << drawBuffer << " texture=" << name << " level=" << level
            << " samples=" << samples << " viewport=" << viewport[0] << ',' << viewport[1]
            << ',' << viewport[2] << ',' << viewport[3] << " glError=" << error << LL_ENDL;
        return false;
    }
    reference.frame=LLFrameTimer::getFrameCount(); reference.width=width; reference.height=height;
    reference.framebuffer=fbo; reference.texture=name; reference.drawBuffer=drawBuffer;
    const auto* prior=static_cast<const NativeWaterDiagnosticOwner*>(mNativeWaterDiagnostic);
    reference.nativeEpochBefore=prior?prior->epoch:0;
    return reference.valid();
#else
    return false;
#endif
}

void FiredodoRenderBridge::pollNativeWaterNormalFrameDiagnostic()
{
    auto* pending=static_cast<NativeWaterNormalFrameJob*>(mNativeWaterNormalFrameJob);
    if(!pending || !pending->worker.retire())return; // NEVER waits in a viewer frame
    std::unique_ptr<NativeWaterNormalFrameJob> job(pending);
    mNativeWaterNormalFrameJob=nullptr;
    auto* owner=job->owner.get();
    firedodo_native::WaterColorReference reference;reference.frame=job->frame;
    auto& result=*job->result;
    HRESULT hr=job->hr;
    if(job->worker.failed()) {
        hr=E_UNEXPECTED;result.complete=false;
        owner->uncertain=owner->uncertain || owner->submitted || owner->renderer.poisoned() ||
            owner->renderer.readbackCommands()!=nullptr;
    }
    if(job->worker.cancelled()) {hr=E_ABORT;result.complete=false;}
    LL_INFOS("Firedodo") << "NativeWaterNormalFrameAsync v1 frame=" << reference.frame
        << " state=completed cancelled=" << job->worker.cancelled()
        << " viewerFrame=" << LLFrameTimer::getFrameCount()
        << " workerFailed=" << job->worker.failed() << " hr=0x" << std::hex << hr << std::dec
        << " elapsedMs=" << (GetTickCount64()-job->startedAt)
        << " immutableCapture=1 diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
        for(unsigned phase=0;phase<21;++phase) {
            const auto& state=result.phases[phase];
            LL_INFOS("Firedodo") << "NativeWaterNormalFrameSplitPhase v1 frame=" << reference.frame << " phase=" << phase
                << " attempted=" << state.attempted << " operation=" << state.operation << " hr=0x" << std::hex << state.hr << std::dec
                << " retired=" << state.retired << " retainedResources=" << state.retained << " readable=" << state.readable
                << " exactPlaneBits=" << state.exactPlanes << " exactControl=" << state.exact()
                << " originalRootReplaced=0 diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
        }
        const auto& trace=result.trace;
        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNormalFrameSplitSummary v1 frame=" << reference.frame
            << " extent=" << owner->width << ',' << owner->height << " oddHeight=" << (owner->height%2==1)
            << " hr=0x" << std::hex << hr << std::dec << " complete=" << result.complete
            << " originalNineExact=" << result.phases[0].exact() << " samplerRestoreNineExact=" << result.phases[11].exact()
            << " inactiveNineExact=" << result.phases[12].exact() << " nativeLiteralNineExact=" << result.phases[13].exact()
            << " wrongOwnerNineExact=" << result.phases[14].exact() << " finalRestoreNineExact=" << result.phases[20].exact()
            << " fineRestoreNineExact=" << result.phases[16].exact() << " rowInactiveNineExact=" << result.phases[17].exact()
            << " rowWrongOwnerNineExact=" << result.phases[18].exact() << " fineCandidateMeasured=" << result.fineMeasured
            << " fineInvariantsAccepted=" << result.fineInvariantsAccepted() << " fineChangedSamples=" << result.fineChangedSamples
            << " rowChangedSamples=" << result.rowChangedSamples << " evenPacketExact=" << result.evenPacketExact
            << " evenRowNineExact=" << result.phases[19].exact() << " rowModel=implicit-plus-transport-minus-fine"
            << " fineAlphaChanges=" << result.fineAlphaChanges << " fineFadeChanges=" << result.fineFadeChanges
            << " fineOutsidePacketPlaneChanges=" << result.fineOutsidePacketChanges << " fineExactDepth=" << result.fineTrace.exactDepth
            << " fineCoverageAdded=" << result.fineTrace.coverageAdded << " fineCoverageLost=" << result.fineTrace.coverageLost
            << " fineBaselineMismatches=" << result.fineTrace.baseline.raw.mismatchedPixels
            << " fineCandidateMismatches=" << result.fineTrace.candidate.raw.mismatchedPixels
            << " fineInteriorCandidateMismatches=" << result.fineTrace.candidate.interiorRaw.mismatchedPixels
            << " fineCandidateMaximum=" << result.fineTrace.candidate.raw.maximumError
            << " fineCandidateMissing=" << result.fineTrace.candidate.nativeMissingPixels
            << " fineNewMismatches=" << result.fineTrace.newMismatches << " fineRecoveredMismatches=" << result.fineTrace.recoveredMismatches
            << " fineWorsened=" << result.fineTrace.worsePixels << " fineChangedRGB=" << result.fineTrace.changedRGBPixels
            << " fineOutsideGLChangeMaskChangedRGB=" << result.fineTrace.outsideMaskChangedRGB
            << " samplerAnchorsExact=" << result.anchorsExact << " samplerCovered=" << result.covered
            << " samplerUnavailable=" << result.unavailable << " changedSamples=" << result.sampleChanges
            << " transportChangedFromFine=" << result.transportChanges << " controlsAccepted=" << result.negativesAccepted()
            << " candidateMeasured=" << result.candidateMeasured << " invariantsAccepted=" << result.invariantsAccepted()
            << " exactDepth=" << trace.exactDepth << " alphaChanges=" << result.alphaChanges << " fadeChanges=" << result.fadeChanges
            << " outsidePacketPlaneChanges=" << result.outsidePacketChanges << " coverageAdded=" << trace.coverageAdded
            << " coverageLost=" << trace.coverageLost << " newMismatches=" << trace.newMismatches
            << " recoveredMismatches=" << trace.recoveredMismatches << " worsened=" << trace.worsePixels
            << " baselineMismatches=" << trace.baseline.raw.mismatchedPixels << " candidateMismatches=" << trace.candidate.raw.mismatchedPixels
            << " baselineMaximum=" << trace.baseline.raw.maximumError << " candidateMaximum=" << trace.candidate.raw.maximumError
            << " baselineMissing=" << trace.baseline.nativeMissingPixels << " candidateMissing=" << trace.candidate.nativeMissingPixels
            << " interiorBaselineMismatches=" << trace.baseline.interiorRaw.mismatchedPixels
            << " interiorCandidateMismatches=" << trace.candidate.interiorRaw.mismatchedPixels
            << " changedRGB=" << trace.changedRGBPixels << " outsideGLChangeMaskChangedRGB=" << trace.outsideMaskChangedRGB
            << " wholeFrameCompared=" << trace.complete << " threshold=.002 fixedSameCaptureMask=1 pixelBound=4194304 drawBound=32"
            << " submitted=" << owner->submitted << " uncertain=" << owner->uncertain
            << " nativeNormalsOnly=1 literalGLNormalUsed=0 privateExtendedRoot=1 originalRootReplaced=0"
            << " originalNotRebased=1 oldCombinedRejectionNotWaived=1 laterMatrixSkipped=1"
            << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present"
            << std::setprecision(6) << LL_ENDL;
        const auto emit=[&](const firedodo_native::WaterFrameStagePixel& point,const char* policy,const char* role,unsigned rank) {
            if(!point.valid)return;
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNormalFrameSplitPoint v1 frame=" << reference.frame
                << " policy=" << policy << " role=" << role << " rank=" << rank << " pixel=" << point.x << ',' << point.y
                << " baselineError=" << point.baselineError << " candidateError=" << point.candidateError
                << " baselineRGB=" << point.baseline[0] << ',' << point.baseline[1] << ',' << point.baseline[2]
                << " candidateRGB=" << point.candidate[0] << ',' << point.candidate[1] << ',' << point.candidate[2]
                << " productionRGB=" << point.production[0] << ',' << point.production[1] << ',' << point.production[2]
                << " diagnosticOnly=1 productionAccepted=0" << std::setprecision(6) << LL_ENDL;
        };
        if(result.candidateMeasured) {
            emit(trace.baselineWorst,"row","original-maximum",0);emit(trace.candidateWorst,"row","candidate-maximum",0);
            for(unsigned p=0;p<trace.regressionLocations;++p)emit(trace.largestRegressions[p],"row","regression",p);
            emit(trace.outsideMaskWorst,"row","outside-gl-mask",0);
        }
        if(result.fineMeasured) {
            const auto& fine=result.fineTrace;
            emit(fine.baselineWorst,"fine","original-maximum",0);emit(fine.candidateWorst,"fine","candidate-maximum",0);
            for(unsigned p=0;p<fine.regressionLocations;++p)emit(fine.largestRegressions[p],"fine","regression",p);
            emit(fine.outsideMaskWorst,"fine","outside-gl-mask",0);
        }
        for(unsigned p=0;p<result.witnessPhases.size();++p) {
            const auto& state=result.witnessPhases[p];
            LL_INFOS("Firedodo") << "NativeWaterNormalFrameWitnessPhase v1 frame=" << reference.frame << " phase=" << p
                << " attempted=" << state.attempted << " operation=" << state.operation << " hr=0x" << std::hex << state.hr << std::dec
                << " retired=" << state.retired << " retainedResources=" << state.retained << " readable=" << state.readable
                << " exactPlaneBits=" << state.exactPlanes << " exactControl=" << state.exact()
                << " diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
        }
        LL_INFOS("Firedodo") << "NativeWaterNormalFrameWitnessSummary v1 frame=" << reference.frame
            << " extent=" << owner->width << ',' << owner->height << " requested=" << result.witnessesRequested
            << " coreInvariantsAccepted=" << result.coreInvariantsAccepted() << " witnessesAccepted=" << result.witnessesAccepted()
            << " samplesExact=" << result.witnessSamplesExact << " count=" << result.witnessCount << " pointBound=7 waveBound=3"
            << " newMismatchLocations=" << trace.newMismatchLocations << " newMismatches=" << trace.newMismatches
            << " finalRestoreNineExact=" << result.witnessPhases[4].exact()
            << " fixedSameCaptureMask=1 threshold=.002 submitted=" << owner->submitted << " uncertain=" << owner->uncertain
            << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
        for(unsigned p=0;p<result.witnessCount;++p) {
            const auto& w=result.witnesses[p];
            emit(w.point,"row",w.role,w.rank);
            LL_INFOS("Firedodo") << "NativeWaterNormalFrameWitnessOwner v1 frame=" << reference.frame
                << " point=" << p << " role=" << w.role << " rank=" << w.rank << " pixel=" << w.point.x << ',' << w.point.y
                << " primitive=" << w.owner[0] << " draw=" << w.owner[1] << " available=" << w.owner[2]
                << " quadInBounds=" << w.quadInBounds
                << " quadTL=" << w.quadOwners[0][0] << ',' << w.quadOwners[0][1] << ',' << w.quadOwners[0][2]
                << " quadTR=" << w.quadOwners[1][0] << ',' << w.quadOwners[1][1] << ',' << w.quadOwners[1][2]
                << " quadBL=" << w.quadOwners[2][0] << ',' << w.quadOwners[2][1] << ',' << w.quadOwners[2][2]
                << " quadBR=" << w.quadOwners[3][0] << ',' << w.quadOwners[3][1] << ',' << w.quadOwners[3][2]
                << " origin=bottom-row-first quadOrigin=d3d12-screen diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
            for(unsigned wave=0;wave<3;++wave) {
                const auto& s=w.waves[wave];
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNormalFrameWitnessWave v1 frame=" << reference.frame
                    << " point=" << p << " wave=" << wave << " accepted=" << s.accepted << " uv=" << s.uv[0] << ',' << s.uv[1]
                    << " implicit=" << s.implicit[0] << ',' << s.implicit[1] << ',' << s.implicit[2] << ',' << s.implicit[3]
                    << " fine=" << s.fine[0] << ',' << s.fine[1] << ',' << s.fine[2] << ',' << s.fine[3]
                    << " transport=" << s.transport[0] << ',' << s.transport[1] << ',' << s.transport[2] << ',' << s.transport[3]
                    << " row=" << s.row[0] << ',' << s.row[1] << ',' << s.row[2] << ',' << s.row[3]
                    << " sameCapture=1 bitAnchored=" << s.accepted << " diagnosticOnly=1 productionAccepted=0" << std::setprecision(6) << LL_ENDL;
            }
        }
        LL_INFOS("Firedodo") << "NativeWaterNormalFrameOpticsSummary v1 frame=" << reference.frame
            << " extent=" << owner->width << ',' << owner->height << " requested=" << result.opticsRequested
            << " opticsAccepted=" << result.opticsAccepted() << " witnessesAccepted=" << result.witnessesAccepted()
            << " count=" << result.witnessCount << " pointBound=7 planeBound=5 candidatePhase=19 originalSource=retired-baseline"
            << " additionalGpuPasses=0 finalRestoreNineExact=" << result.witnessPhases[4].exact()
            << " sameCapture=1 originalNotRebased=1 fixedSameCaptureMask=1 threshold=.002"
            << " submitted=" << owner->submitted << " uncertain=" << owner->uncertain
            << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
        for(unsigned p=0;p<result.witnessCount;++p) {
            const auto& w=result.witnesses[p];const auto& o=w.optics;
            LL_INFOS("Firedodo") << "NativeWaterNormalFrameOpticsPoint v1 frame=" << reference.frame
                << " point=" << p << " pixel=" << w.point.x << ',' << w.point.y << " role=" << w.role << " rank=" << w.rank
                << " accepted=" << o.accepted() << " colorsAnchored=" << o.colorsAnchored << " readPlaneBits=" << o.readPlanes
                << " termsExact=" << o.exact() << " diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
            if(!o.accepted())continue;
            const auto originalComposed=firedodo_native::WaterColorTerms{o.original[0],o.original[1],o.original[2]}.clamped();
            const auto candidateComposed=firedodo_native::WaterColorTerms{o.candidate[0],o.candidate[1],o.candidate[2]}.clamped();
            double originalError=0,candidateError=0;
            for(unsigned c=0;c<3;++c) {
                originalError=std::max(originalError,std::abs(double(originalComposed[c])-w.point.baseline[c]));
                candidateError=std::max(candidateError,std::abs(double(candidateComposed[c])-w.point.candidate[c]));
            }
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNormalFrameOpticsComposition v1 frame=" << reference.frame
                << " point=" << p << " originalRGB=" << w.point.baseline[0] << ',' << w.point.baseline[1] << ',' << w.point.baseline[2]
                << " candidateRGB=" << w.point.candidate[0] << ',' << w.point.candidate[1] << ',' << w.point.candidate[2]
                << " originalComposed=" << originalComposed[0] << ',' << originalComposed[1] << ',' << originalComposed[2]
                << " candidateComposed=" << candidateComposed[0] << ',' << candidateComposed[1] << ',' << candidateComposed[2]
                << " originalCompositionError=" << originalError << " candidateCompositionError=" << candidateError
                << " cpuTermOracle=1 reconstructionObservedOnly=1 storedOutputNotReplaced=1 diagnosticOnly=1 productionAccepted=0"
                << std::setprecision(6) << LL_ENDL;
            for(unsigned plane=0;plane<5;++plane) {
                const auto& a=o.original[plane];const auto& b=o.candidate[plane];
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNormalFrameOpticsPlane v1 frame=" << reference.frame
                    << " point=" << p << " plane=" << plane << " semantic=" << firedodo_native::waterNormalOpticsPlaneName(plane)
                    << " original=" << a[0] << ',' << a[1] << ',' << a[2] << ',' << a[3]
                    << " candidate=" << b[0] << ',' << b[1] << ',' << b[2] << ',' << b[3]
                    << " exact=" << (std::memcmp(a.data(),b.data(),sizeof(a))==0)
                    << " sameCapture=1 readOnly=1 diagnosticOnly=1 productionAccepted=0" << std::setprecision(6) << LL_ENDL;
            }
        }
        LL_INFOS("Firedodo") << "NativeWaterNormalFrameRefractionSummary v1 frame=" << reference.frame
            << " extent=" << owner->width << ',' << owner->height << " requested=" << result.refractionRequested
            << " observerModel=" << (result.bufferedRefraction?"bounded-stage-buffer":"detached-clamp-export")
            << " bufferedRefraction=" << result.bufferedRefraction << " bufferReadPhaseBits=" << result.refractionBufferReadPhaseBits
            << " bufferCapacity=" << (result.bufferedRefraction?7:0) << " bufferStages=" << (result.bufferedRefraction?5:0)
            << " bufferBytes=" << (result.bufferedRefraction?sizeof(firedodo_native::WaterRefractionStageRecords):0)
            << " refractionAccepted=" << result.refractionAccepted() << " opticsAccepted=" << result.opticsAccepted()
            << " count=" << result.witnessCount << " pointBound=7 planeBound=5 phaseBound=3 additionalGpuPasses=3"
            << " originalMainPlaneBits=" << result.refractionMainPlaneBits[0] << " rowMainPlaneBits=" << result.refractionMainPlaneBits[1]
            << " finalRestoreNineExact=" << result.refractionPhases[2].exact()
            << " originalSource=retired-baseline rowSource=retired-color19 sameCapture=1 originalNotRebased=1"
            << " fixedSameCaptureMask=1 threshold=.002 guardThreshold=.05 submitted=" << owner->submitted << " uncertain=" << owner->uncertain
            << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
        for(unsigned p=0;p<result.refractionPhases.size();++p) {
            const auto& state=result.refractionPhases[p];
            LL_INFOS("Firedodo") << "NativeWaterNormalFrameRefractionPhase v1 frame=" << reference.frame << " phase=" << p
                << " attempted=" << state.attempted << " operation=" << state.operation << " hr=0x" << std::hex << state.hr << std::dec
                << " retired=" << state.retired << " retainedResources=" << state.retained << " readable=" << state.readable
                << " exactPlaneBits=" << state.exactPlanes << " exactControl=" << state.exact()
                << " diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
        }
        for(bool rowControl:{false,true}) {
        const auto& controlPhases=rowControl?result.rowObserverControlPhases:result.observerControlPhases;
        const auto& controlDrifts=rowControl?result.rowObserverControlDrift:result.observerControlDrift;
        const auto& controlReadBits=rowControl?result.rowObserverControlMainReadBits:result.observerControlMainReadBits;
        const auto& controlExactBits=rowControl?result.rowObserverControlMainExactBits:result.observerControlMainExactBits;
        const char* controlTag=rowControl?"NativeWaterNormalFrameRowObserverControl":"NativeWaterNormalFrameObserverControl";
        const char* controlSource=rowControl?"retired-color19":"retired-baseline";
        LL_INFOS("Firedodo") << controlTag << "Summary v1 frame=" << reference.frame
            << " extent=" << owner->width << ',' << owner->height << " requested=" << (rowControl?result.rowObserverControlsRequested:result.observerControlsRequested)
            << " complete=" << (rowControl?result.rowObserverControlsComplete:result.observerControlsComplete) << " controls=3 phaseBound=4"
            << " controlFamily=" << (result.observerLiteralExports?"literal-export":"dead-export")
            << " executionGate=" << (rowControl?"retired-color19-restored-original":"retired-original-restored-original")
            << " regularRowAttempted=" << result.refractionPhases[1].attempted
            << " finalRestoreNineExact=" << controlPhases[3].exact()
            << " source=" << controlSource << " sameCapture=1 originalNotRebased=1 stageBufferReads=0 admissionTolerance=0 admissionUnchanged=1"
            << " submitted=" << owner->submitted << " uncertain=" << owner->uncertain
            << " diagnosticOnly=1 productionAccepted=0 parityCertified=0" << LL_ENDL;
        for(unsigned control=0;control<controlPhases.size();++control) {
            const auto& state=controlPhases[control];
            const char* mode=control==0?(result.observerLiteralExports?"zero-export-early":"dead-export-early"):
                control==1?(result.observerLiteralExports?"dead-export-early":"dead-export-noearly"):
                control==2?"export-repeat":"original-restore";
            LL_INFOS("Firedodo") << controlTag << "Phase v1 frame=" << reference.frame
                << " phase=" << control << " mode=" << mode << " attempted=" << state.attempted
                << " operation=" << state.operation << " hr=0x" << std::hex << state.hr << std::dec
                << " retired=" << state.retired << " retainedResources=" << state.retained << " readable=" << state.readable
                << " exactPlaneBits=" << state.exactPlanes << " exactControl=" << state.exact()
                << " nineComparison=retired-baseline mainComparison=" << (control==3?"retired-baseline":controlSource)
                << " sameCapture=1 stageBufferReads=0 admissionUnchanged=1 diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
            if(control>=3)continue;
            const auto& drift=controlDrifts[control];
            LL_INFOS("Firedodo") << std::setprecision(17) << controlTag << "Drift v1 frame=" << reference.frame
                << " control=" << control << " mode=" << mode << " complete=" << drift.complete
                << " mainReadPlaneBits=" << controlReadBits[control]
                << " mainExactPlaneBits=" << controlExactBits[control]
                << " pixels=" << drift.pixels << " rgbaBitChangedPixels=" << drift.rgbaBitChanged
                << " rgbBitChangedPixels=" << drift.rgbBitChanged << " alphaBitChangedPixels=" << drift.alphaBitChanged
                << " maskChangedPixels=" << drift.maskChanged << " outsideMaskChangedPixels=" << drift.outsideMaskChanged
                << " maximumRGBDelta=" << drift.maximumRGB << " maximumAlphaDelta=" << drift.maximumAlpha
                << " pointCount=" << drift.count << " pointBound=8 source=" << controlSource << " sameCapture=1"
                << " stageBufferReads=0 admissionTolerance=0 admissionUnchanged=1 diagnosticOnly=1 productionAccepted=0"
                << std::setprecision(6) << LL_ENDL;
            for(unsigned point=0;point<drift.count;++point) {
                const auto& d=drift.largest[point];
                LL_INFOS("Firedodo") << std::setprecision(17) << controlTag << "Point v1 frame=" << reference.frame
                    << " control=" << control << " point=" << point << " pixel=" << d.x << ',' << d.y
                    << " originalRGBA=" << d.original[0] << ',' << d.original[1] << ',' << d.original[2] << ',' << d.original[3]
                    << " observerRGBA=" << d.observer[0] << ',' << d.observer[1] << ',' << d.observer[2] << ',' << d.observer[3]
                    << " rgbDelta=" << d.rgbDelta << " alphaDelta=" << d.alphaDelta << " inGLMask=" << d.inGLMask
                    << " source=" << controlSource << " sameCapture=1 stageBufferReads=0 admissionUnchanged=1 diagnosticOnly=1 productionAccepted=0"
                    << std::setprecision(6) << LL_ENDL;
            }
        }
        }
        // Heap-backed supplemental receipts; no production replacement or stage publication.
        firedodo_native::emitWaterObserverValueMasks(result.valueMasks,reference.frame,owner->width,owner->height,
            owner->submitted,owner->uncertain,[](const std::string& line) {
                LL_INFOS("Firedodo") << line << LL_ENDL;
            });
        for(unsigned phase=0;phase<2;++phase) {
            const auto& d=result.observerDrift[phase];
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNormalFrameObserverDriftSummary v1 frame=" << reference.frame
                << " phase=" << phase << " extent=" << owner->width << ',' << owner->height
                << " attempted=" << result.refractionPhases[phase].attempted << " complete=" << d.complete
                << " mainReadPlaneBits=" << result.refractionMainReadPlaneBits[phase]
                << " mainExactPlaneBits=" << result.refractionMainPlaneBits[phase]
                << " pixels=" << d.pixels << " rgbaBitChangedPixels=" << d.rgbaBitChanged
                << " rgbBitChangedPixels=" << d.rgbBitChanged << " alphaBitChangedPixels=" << d.alphaBitChanged
                << " maskChangedPixels=" << d.maskChanged << " outsideMaskChangedPixels=" << d.outsideMaskChanged
                << " aboveThreshold=" << d.aboveThreshold << " maximumRGBDelta=" << d.maximumRGB << " maximumAlphaDelta=" << d.maximumAlpha
                << " pointCount=" << d.count << " pointBound=8 witnessCount=" << (d.complete?result.witnessCount:0)
                << " witnessBound=7 source=" << (phase?"retired-color19":"retired-baseline")
                << " observer=private-refraction observerModel=" << (result.bufferedRefraction?"bounded-stage-buffer":"detached-clamp-export")
                << " bufferedRefraction=" << result.bufferedRefraction << " bufferReadPhaseBits=" << result.refractionBufferReadPhaseBits
                << " bufferCapacity=" << (result.bufferedRefraction?7:0) << " bufferStages=" << (result.bufferedRefraction?5:0)
                << " bufferBytes=" << (result.bufferedRefraction?sizeof(firedodo_native::WaterRefractionStageRecords):0)
                << " origin=bottom-row-first threshold=.002 fixedSameCaptureMask=1"
                << " additionalGpuPasses=0 admissionUnchanged=1 refractionAccepted=" << result.refractionAccepted()
                << " finalRestoreNineExact=" << result.refractionPhases[2].exact() << " submitted=" << owner->submitted << " uncertain=" << owner->uncertain
                << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present"
                << std::setprecision(6) << LL_ENDL;
            if(!d.complete)continue;
            const auto emitDrift=[&](const firedodo_native::WaterObserverDriftPoint& point,const char* tag,unsigned index,const char* role,unsigned rank) {
                if(!point.valid)return;
                LL_INFOS("Firedodo") << std::setprecision(17) << tag << " v1 frame=" << reference.frame << " phase=" << phase
                    << " point=" << index << " role=" << role << " rank=" << rank << " pixel=" << point.x << ',' << point.y
                    << " originalRGBA=" << point.original[0] << ',' << point.original[1] << ',' << point.original[2] << ',' << point.original[3]
                    << " observerRGBA=" << point.observer[0] << ',' << point.observer[1] << ',' << point.observer[2] << ',' << point.observer[3]
                    << " rgbDelta=" << point.rgbDelta << " alphaDelta=" << point.alphaDelta << " inGLMask=" << point.inGLMask
                    << " sameCapture=1 readOnly=1 admissionUnchanged=1 diagnosticOnly=1 productionAccepted=0"
                    << std::setprecision(6) << LL_ENDL;
            };
            for(unsigned p=0;p<d.count;++p)emitDrift(d.largest[p],"NativeWaterNormalFrameObserverDriftPoint",p,"largest-rgba-drift",p);
            for(unsigned p=0;p<result.witnessCount;++p)emitDrift(result.observerDriftWitnesses[phase][p],
                "NativeWaterNormalFrameObserverDriftWitness",p,result.witnesses[p].role,result.witnesses[p].rank);
        }
        for(unsigned phase=0;phase<2;++phase) {
            const auto& normal=result.observerNormalDrift[phase];const auto& d=normal.image;
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNormalFrameObserverNormalSummary v1 frame=" << reference.frame
                << " phase=" << phase << " plane=2 semantic=packed-normal-xyzw valueEncoding=decoded-float32 extent=" << owner->width << ',' << owner->height
                << " attempted=" << result.refractionPhases[phase].attempted << " complete=" << d.complete
                << " mainReadPlaneBits=" << result.refractionMainReadPlaneBits[phase] << " mainExactPlaneBits=" << result.refractionMainPlaneBits[phase]
                << " pixels=" << d.pixels << " xyzwBitChangedPixels=" << d.rgbaBitChanged
                << " xyzBitChangedPixels=" << d.rgbBitChanged << " wBitChangedPixels=" << d.alphaBitChanged
                << " changedComponents=" << normal.changedComponents[0] << ',' << normal.changedComponents[1] << ',' << normal.changedComponents[2] << ',' << normal.changedComponents[3]
                << " maximumComponentDelta=" << normal.maximumComponents[0] << ',' << normal.maximumComponents[1] << ',' << normal.maximumComponents[2] << ',' << normal.maximumComponents[3]
                << " maskChangedPixels=" << d.maskChanged << " outsideMaskChangedPixels=" << d.outsideMaskChanged
                << " pointCount=" << d.count << " pointBound=8 source=" << (phase?"retired-color19":"retired-baseline")
                << " observerModel=" << (result.bufferedRefraction?"bounded-stage-buffer":"detached-clamp-export")
                << " origin=bottom-row-first fixedSameCaptureColorMask=1 additionalGpuPasses=0 admissionTolerance=0 admissionUnchanged=1"
                << " refractionAccepted=" << result.refractionAccepted() << " finalRestoreNineExact=" << result.refractionPhases[2].exact()
                << " submitted=" << owner->submitted << " uncertain=" << owner->uncertain << " diagnosticOnly=1 productionAccepted=0 parityCertified=0"
                << std::setprecision(6) << LL_ENDL;
            if(!d.complete)continue;
            for(unsigned p=0;p<d.count;++p) {
                const auto& point=d.largest[p];
                const auto a=firedodo_native::waterObserverNormalBits(point.original),b=firedodo_native::waterObserverNormalBits(point.observer);
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNormalFrameObserverNormalPoint v1 frame=" << reference.frame
                    << " phase=" << phase << " plane=2 point=" << p << " rank=" << p << " pixel=" << point.x << ',' << point.y
                    << " originalXYZW=" << point.original[0] << ',' << point.original[1] << ',' << point.original[2] << ',' << point.original[3]
                    << " observerXYZW=" << point.observer[0] << ',' << point.observer[1] << ',' << point.observer[2] << ',' << point.observer[3]
                    << " originalBits=" << a[0] << ',' << a[1] << ',' << a[2] << ',' << a[3]
                    << " observerBits=" << b[0] << ',' << b[1] << ',' << b[2] << ',' << b[3]
                    << " xorBits=" << (a[0]^b[0]) << ',' << (a[1]^b[1]) << ',' << (a[2]^b[2]) << ',' << (a[3]^b[3])
                    << " maximumXYZDelta=" << point.rgbDelta << " wDelta=" << point.alphaDelta << " inGLColorMask=" << point.inGLMask
                    << " sameCapture=1 readOnly=1 admissionUnchanged=1 diagnosticOnly=1 productionAccepted=0" << std::setprecision(6) << LL_ENDL;
            }
        }
        const bool refractionStagesAccepted=result.refractionAccepted();
        for(unsigned p=0;p<result.witnessCount;++p) {
            const auto& w=result.witnesses[p];const auto& r=w.refraction;
            LL_INFOS("Firedodo") << "NativeWaterNormalFrameRefractionPoint v1 frame=" << reference.frame
                << " point=" << p << " pixel=" << w.point.x << ',' << w.point.y << " role=" << w.role << " rank=" << w.rank
                << " accepted=" << (refractionStagesAccepted && r.accepted()) << " colorsAnchored=" << r.colorsAnchored << " readPlaneBits=" << r.readPlanes
                << " stagesExact=" << r.exact() << " diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
            // Never publish partial points after a rejected read or restoration.
            if(!refractionStagesAccepted || !r.accepted())continue;
            for(unsigned plane=0;plane<5;++plane) {
                const auto& a=r.original[plane];const auto& b=r.candidate[plane];
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNormalFrameRefractionPlane v1 frame=" << reference.frame
                    << " point=" << p << " plane=" << plane << " semantic=" << firedodo_native::waterNormalRefractionPlaneName(plane)
                    << " original=" << a[0] << ',' << a[1] << ',' << a[2] << ',' << a[3]
                    << " candidate=" << b[0] << ',' << b[1] << ',' << b[2] << ',' << b[3]
                    << " exact=" << (std::memcmp(a.data(),b.data(),sizeof(a))==0)
                    << " sameCapture=1 readOnly=1 diagnosticOnly=1 productionAccepted=0" << std::setprecision(6) << LL_ENDL;
            }
        }

    // No uncertain/in-flight owner may be freed, including after cancellation.
    if(owner->submitted || owner->uncertain || owner->renderer.poisoned() ||
        owner->renderer.readbackCommands())mNativeWaterDiagnostic=job->owner.release();
    if(job->notify) {
        LLSD message;
        message["MESSAGE"]=job->worker.cancelled() || job->worker.failed() || !result.complete
            ? "Firedodo water measurement stopped/incomplete. Diagnostic details are saved in Firestorm.log."
            : "Firedodo water measurement finished. Diagnostic results are saved in Firestorm.log (not a parity approval).";
        LLNotificationsUtil::add("SystemMessage",message);
    }
}

void FiredodoRenderBridge::finishNativeWaterNormalFrameDiagnostic()
{
    auto* job=static_cast<NativeWaterNormalFrameJob*>(mNativeWaterNormalFrameJob);
    if(!job)return;
    job->notify=false;
    job->worker.cancel();
    job->worker.join(); // final application shutdown only, never backend toggles
    pollNativeWaterNormalFrameDiagnostic();
}

bool FiredodoRenderBridge::compareNativeWaterColor(
    const firedodo_native::WaterColorReference& reference,
    const std::function<bool(const firedodo_native::WaterColorErrorPixel&,int,
        firedodo_native::WaterProductionTermObservation&)>& productionTerms,
    const std::function<bool(const firedodo_native::WaterColorErrorPixel&,
        firedodo_native::WaterLiteralDepthObservation&)>& literalDepth,
    const std::function<bool(const firedodo_native::WaterColorErrorPixel&,
        const firedodo_native::WaterNormalControlSource&,const firedodo_native::WaterExplicitInputs&,
        firedodo_native::WaterExplicitSamples&)>& literalNormal,bool compactWaveUvOnly,
    const std::function<bool(const firedodo_native::WaterColorErrorPixel&,
        firedodo_native::WaterRefractionObservation&)>& refractionTerms,
    const std::function<bool(const firedodo_native::WaterColorErrorPixel&,
        firedodo_native::WaterRefractionProjectionObservation&)>& refractionProjection,
    const std::function<bool(const firedodo_native::WaterColorErrorPixel&,
        firedodo_native::WaterSharedDepthObservation&)>& sharedDepth,bool normalQuadOnly,bool normalSurvey,bool normalFrameOnly)
{
    if((compactWaveUvOnly && normalQuadOnly) || (normalSurvey && !normalQuadOnly) ||
        (normalFrameOnly && (compactWaveUvOnly || normalQuadOnly || normalSurvey))) {
        LL_WARNS("Firedodo") << "NativeWaterNormalQuadOnly rejected conflicting diagnostic routes." << LL_ENDL;
        return false;
    }
    auto* owner=static_cast<NativeWaterDiagnosticOwner*>(mNativeWaterDiagnostic);
    if(!reference.valid() || reference.frame!=LLFrameTimer::getFrameCount() || !owner ||
       !owner->validated || owner->submitted || owner->uncertain || !owner->sceneSampling.captured ||
       owner->frame!=reference.frame || owner->revision!=reference.frame ||
       !owner->epoch || owner->epoch==reference.nativeEpochBefore ||
       owner->width!=reference.width || owner->height!=reference.height ||
       !owner->renderer.output(0) || owner->renderer.output(0)->GetDesc().Format!=
            firedodo_native::waterColorFormat(firedodo_native::waterColorPrecisionFromGL(reference.internalFormat)))
    {
        LL_WARNS("Firedodo") << "NativeWaterCompareOnce rejected stale, incomplete or unretired native output."
            << LL_ENDL; return false;
    }
    firedodo_native::WaterColorReference after;
    if(!captureNativeWaterColorReference(after) || after.frame!=reference.frame ||
       after.width!=reference.width || after.height!=reference.height ||
       after.framebuffer!=reference.framebuffer || after.texture!=reference.texture ||
       after.drawBuffer!=reference.drawBuffer || after.internalFormat!=reference.internalFormat)
    {
        LL_WARNS("Firedodo") << "NativeWaterCompareOnce rejected changed production target."
            << LL_ENDL; return false;
    }
    std::vector<float> originalNativeColor; firedodo_native::WaterColorComparison comparison;
    constexpr float tolerance=.002f;
    bool measured=false;
    try
    {
        measured=SUCCEEDED(owner->readbacks[0].copyRgba32f(originalNativeColor,true)) &&
            firedodo_native::compareWaterColor(reference.color,after.color,originalNativeColor,
                reference.width,reference.height,tolerance,comparison);
    }
    catch(const std::exception&) { measured=false; }
    if(!measured)
    {
        LL_WARNS("Firedodo") << "NativeWaterCompareOnce rejected invalid/nonfinite data or no changed RGB pixels."
            << LL_ENDL; return false;
    }
    LL_INFOS("Firedodo") << "NativeWaterCompareOnce MEASURED frame=" << reference.frame
        << " extent=" << reference.width << 'x' << reference.height
        << " productionInternalFormat=0x" << std::hex << reference.internalFormat << std::dec
        << " nativeColorFormat=" << static_cast<unsigned>(owner->renderer.output(0)->GetDesc().Format)
        << " precisionMatched=1"
        << " sceneSamplersCaptured=1 sceneFiltersColorDepthExclusion="
        << static_cast<unsigned>(owner->sceneSampling.samplers[0].filter) << ','
        << static_cast<unsigned>(owner->sceneSampling.samplers[1].filter) << ','
        << static_cast<unsigned>(owner->sceneSampling.samplers[2].filter)
        << " changedRgbPixels=" << comparison.changedPixels << " nativeMissing="
        << comparison.nativeMissingPixels << " tolerance=" << tolerance
        << " raw={mismatched=" << comparison.raw.mismatchedPixels << ",mean="
        << comparison.raw.meanAbsoluteError << ",max=" << comparison.raw.maximumError << '}'
        << " clampedNative={mismatched=" << comparison.clamped.mismatchedPixels << ",mean="
        << comparison.clamped.meanAbsoluteError << ",max=" << comparison.clamped.maximumError << '}'
        << " interiorRaw={pixels=" << comparison.interiorPixels << ",mismatched="
        << comparison.interiorRaw.mismatchedPixels << ",mean="
        << comparison.interiorRaw.meanAbsoluteError << ",max=" << comparison.interiorRaw.maximumError
        << "} path=same-frame-production-color-before-after,bottom-row-first,rgb-only,changed-pixel-lower-bound"
        << " parityCertified=0 nativeColor=diagnostic no-replacement no-present" << LL_ENDL;
    if(normalFrameOnly) {
        if(mNativeWaterNormalFrameJob)return false;
        // Only owned snapshots, retired private resources and a strong device
        // reference cross the thread boundary. No GL/viewer callback.
        auto job=std::make_unique<NativeWaterNormalFrameJob>();
        job->device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
        job->frame=reference.frame;
        job->before=reference.color;job->after=std::move(after.color);
        job->owner.reset(owner);
        auto* work=job.get();
        bool started=false;
        try {
            started=work->worker.start([work](const std::atomic_bool& cancel) {
                auto* captured=work->owner.get();
                std::array<const firedodo_native::CloudReadback*,9> baseline{};
                for(unsigned p=0;p<9;++p)baseline[p]=p<3?&captured->readbacks[p]:
                    p==3?&captured->depthReadback:&captured->termReadbacks[p-4];
                if(captured->terms && captured->waveSource.ready())
                    work->hr=firedodo_native::measureWaterNormalFrame(captured->renderer,work->device.Get(),
                        captured->waveSource,captured->waveView,baseline,work->before,work->after,
                        captured->guardCandidateReadbacks,captured->normalFramePass,captured->submitted,
                        captured->uncertain,*work->result,true,true,true,true,true,true,true,true,&cancel);
            });
        }catch(...) {started=false;}
        if(!started) {
            job->owner.release(); // original bridge owner remains untouched
            LL_WARNS("Firedodo") << "NativeWaterNormalFrameAsync rejected worker startup." << LL_ENDL;
            return false;
        }
        mNativeWaterDiagnostic=nullptr;
        mNativeWaterNormalFrameJob=job.release();
        LL_INFOS("Firedodo") << "NativeWaterNormalFrameAsync v1 frame=" << reference.frame
            << " state=started viewerThreadReleased=1 immutableCapture=1 workerStackMiB=8"
            << " glCallbacks=0 overlappingJobs=0 diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
        LLSD message;
        message["MESSAGE"]="Firedodo water measurement is running in the background on a frozen scene. You can continue using the viewer; a message will appear when it finishes.";
        LLNotificationsUtil::add("SystemMessage",message);
        return true;
    }
    if(compactWaveUvOnly) {
        // Dedicated five-phase test. No old observer/viewport matrix, no GL
        // literal binding and no candidate output substituted for the original.
        if(!owner->terms || !owner->waveSource.ready()) {
            LL_WARNS("Firedodo") << "NativeWaterOriginalWaveUvSkipped v1 frame=" << reference.frame
                << " reason=missing-original-terms diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
            return true;
        }
        std::array<const firedodo_native::CloudReadback*,9> baseline{};
        for(unsigned p=0;p<9;++p)baseline[p]=p<3?&owner->readbacks[p]:p==3?&owner->depthReadback:&owner->termReadbacks[p-4];
        firedodo_native::WaterOriginalWaveUvFrame result;
        HRESULT hr=E_UNEXPECTED;
        try { hr=firedodo_native::measureWaterOriginalWaveUvFrame(owner->renderer,
            reinterpret_cast<ID3D12Device*>(mD3D12Device),owner->waveSource,owner->waveView,baseline,
            reference.color,after.color,owner->guardCandidateReadbacks,owner->submitted,owner->uncertain,result,
            firedodo_native::WaterOriginalWaveUvStage::DeltaModel,&owner->waveDeltaReferenceReadbacks); }
        catch(const std::exception&) { owner->uncertain=owner->uncertain || owner->submitted ||
            owner->renderer.poisoned() || owner->renderer.readbackCommands()!=nullptr; }
        for(unsigned phase=0;phase<result.phases.size();++phase) {
            const auto& state=result.phases[phase];
            LL_INFOS("Firedodo") << "NativeWaterOriginalWaveUvFrame v1 frame=" << reference.frame
                << " extent=" << owner->width << ',' << owner->height << " phase=" << phase
                << " model=compact-anchored-delta-v3"
                << " attempted=" << state.attempted << " operation=" << state.operation
                << " hr=0x" << std::hex << state.hr << std::dec << " retired=" << state.retired
                << " retainedOriginalVSRootRasterTargets=" << state.retained << " readable=" << state.readable
                << " exactPlaneBits=" << state.exactPlanes << " exactControl=" << result.exactControl(phase)
                << " samePixelBytecodeForInactiveAndActive=1 originalPixelBodyRecompiled=" << (phase==2 || phase==3)
                << " sceneExtentFromOriginalB0=1 clipPositionNotEdited=1 literalGLUVBound=0"
                << " immutableOriginalBaseline=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
        }
        const auto& trace=result.trace;
        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterOriginalWaveUvSummary v1 frame=" << reference.frame
            << " model=compact-anchored-delta-v3 snapIdentityBypass=1 anchoredDeltaAdditive=1"
            << " hr=0x" << std::hex << hr << std::dec << " complete=" << result.complete
            << " originalNinePlanesExact=" << result.exactControl(0) << " retainedNegativeNinePlanesExact=" << result.exactControl(1)
            << " compiledInactiveNinePlanesExact=" << result.exactControl(2) << " originalNinePlanesRestoreExact=" << result.exactControl(4)
            << " measured=" << result.candidateMeasured << " invariantsAccepted=" << result.invariantsAccepted()
            << " rgbImprovementAccepted=" << result.rgbImprovementAccepted()
            << " exactDepth=" << trace.exactDepth << " changedDepth=" << trace.changedDepthPixels
            << " maximumNativeDepthDelta=" << trace.maximumNativeDepthDelta << " alphaChanges=" << result.alphaChanges
            << " fadeChanges=" << result.fadeChanges << " changedRGB=" << trace.changedRGBPixels
            << " outsideMaskChangedRGB=" << trace.outsideMaskChangedRGB << " newMismatches=" << trace.newMismatches
            << " outsideMaskMaximumRGBDelta=" << trace.outsideMaskMaximumRGBDelta
            << " recoveredMismatches=" << trace.recoveredMismatches << " coverageAdded=" << trace.coverageAdded
            << " coverageLost=" << trace.coverageLost << " baselineMaximum=" << trace.baseline.raw.maximumError
            << " candidateMaximum=" << trace.candidate.raw.maximumError << " baselineMismatches=" << trace.baseline.raw.mismatchedPixels
            << " candidateMismatches=" << trace.candidate.raw.mismatchedPixels << " baselineMissing=" << trace.baseline.nativeMissingPixels
            << " candidateMissing=" << trace.candidate.nativeMissingPixels
            << " maskPixels=" << trace.baseline.changedPixels
            << " pointPlaneCount=" << result.pointPlaneCount << " pointPlanesComplete=" << result.pointPlanesComplete
            << " submitted=" << owner->submitted << " uncertain=" << owner->uncertain
            << " compactPlanesOnly=1 sameCaptureFixedMask=1 originalNotRebased=1 ninePlaneNegativeRequired=1"
            << " thresholdUnchanged=.002 wholeFrameCompared=1 olderDiagnosticMatrixSkipped=1"
            << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
        const auto emit=[&](const firedodo_native::WaterFrameStagePixel& point,const char* selection,unsigned rank) {
            if(!result.candidateMeasured || !point.valid)return;
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterOriginalWaveUvPoint v1 frame=" << reference.frame
                << " selection=" << selection << " rank=" << rank << " pixel=" << point.x << ',' << point.y
                << " baselineError=" << point.baselineError << " candidateError=" << point.candidateError
                << " baselineRGB=" << point.baseline[0] << ',' << point.baseline[1] << ',' << point.baseline[2]
                << " candidateRGB=" << point.candidate[0] << ',' << point.candidate[1] << ',' << point.candidate[2]
                << " productionRGB=" << point.production[0] << ',' << point.production[1] << ',' << point.production[2]
                << " controlsAccepted=" << result.negativesAccepted() << " restoreAccepted=" << result.exactControl(4)
                << " bottomRowFirst=1 locationOnly=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
                << std::setprecision(6) << LL_ENDL;
        };
        emit(trace.baselineWorst,"original-maximum",0);emit(trace.candidateWorst,"candidate-maximum",0);
        for(unsigned rank=0;rank<trace.regressionLocations;++rank)emit(trace.largestRegressions[rank],"regression",rank);
        emit(trace.outsideMaskWorst,"outside-mask-maximum",0);
        if(result.pointPlanesComplete && result.negativesAccepted() && result.exactControl(4)){
            const char* names[]={"diffuse","specular","normal","refraction","direct","reflection","direct-factors","highlight"};
            for(unsigned location=0;location<result.pointPlaneCount;++location){const auto& packet=result.pointPlanes[location];
                for(unsigned plane=0;plane<8;++plane){const auto& a=packet.baseline[plane];const auto& b=packet.candidate[plane];
                    LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterOriginalWaveUvTerms v1 frame=" << reference.frame
                        << " model=compact-anchored-delta-v3 location=" << location
                        << " pixel=" << packet.location.x << ',' << packet.location.y << " plane=" << names[plane]
                        << " baseline=" << a[0] << ',' << a[1] << ',' << a[2] << ',' << a[3]
                        << " candidate=" << b[0] << ',' << b[1] << ',' << b[2] << ',' << b[3]
                        << " exactBits=" << (std::memcmp(a.data(),b.data(),sizeof(a))==0)
                        << " originalNinePlaneCopies=1 retired=1 controlsAccepted=1 restoreAccepted=1 bottomRowFirst=1"
                        << " diagnosticOnly=1 productionAccepted=0 parityCertified=0" << std::setprecision(6) << LL_ENDL;
                }
            }
        }
        firedodo_native::WaterOriginalWaveRefractionFrame refraction;
        HRESULT refractionHr=E_UNEXPECTED;
        if(result.complete && result.candidateMeasured && result.negativesAccepted() && result.exactControl(4) &&
            result.pointPlanesComplete && !owner->submitted && !owner->uncertain)try {
            refractionHr=firedodo_native::measureWaterOriginalWaveRefractionFrame(owner->renderer,
                reinterpret_cast<ID3D12Device*>(mD3D12Device),owner->waveSource,owner->waveView,baseline,
                owner->waveDeltaReferenceReadbacks,result,owner->guardCandidateReadbacks,
                owner->submitted,owner->uncertain,refraction);
        }catch(const std::exception&){owner->uncertain=owner->uncertain || owner->submitted ||
            owner->renderer.poisoned() || owner->renderer.readbackCommands()!=nullptr;}
        for(unsigned phase=0;phase<refraction.phases.size();++phase){const auto& state=refraction.phases[phase];
            const bool delta=phase==2 || phase==4 || phase==5;
            LL_INFOS("Firedodo") << "NativeWaterOriginalWaveRefractionPhase v1 frame=" << reference.frame
                << " phase=" << phase << " reference=" << (delta?"retired-original-body-delta":"immutable-original")
                << " exportEnabled=" << (phase==3 || phase==4) << " waveDeltaEnabled=" << delta
                << " attempted=" << state.attempted << " operation=" << state.operation
                << " hr=0x" << std::hex << state.hr << std::dec << " retired=" << state.retired
                << " retainedOriginalVSRootRasterTargets=" << state.retained << " readable=" << state.readable
                << " exactPlaneBits=" << state.exactPlanes << " requiredPlaneBits=" << (phase==3 || phase==4?15:511)
                << " sameObserverPS=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
        }
        LL_INFOS("Firedodo") << "NativeWaterOriginalWaveRefractionSummary v1 frame=" << reference.frame
            << " model=controlled-refraction-v3 parentModel=compact-anchored-delta-v3 normalOutputSchedule=tail-v3"
            << " observerTransport=packed-eligible-v2 exportOffGsBytecodeExact="
            << (refraction.phases[1].retired && refraction.phases[1].retained &&
                refraction.phases[2].retired && refraction.phases[2].retained?2:0)
            << " extent=" << owner->width << ',' << owner->height << " hr=0x" << std::hex << refractionHr << std::dec
            << " complete=" << refraction.complete << " negativesAccepted=" << refraction.negativesAccepted()
            << " originalRestoreExact=" << refraction.exact(6) << " deltaRestoreExact=" << refraction.exact(5)
            << " mainAndD32Exact=" << (refraction.exact(3,15) && refraction.exact(4,15))
            << " pointsComplete=" << refraction.pointsComplete << " pointCount=" << refraction.pointCount
            << " interpretable=" << refraction.interpretable() << " submitted=" << owner->submitted << " uncertain=" << owner->uncertain
            << " sameObserverPS=1 candidateCopiesFromOriginalPhase3=1 originalNotRebased=1 literalGLUVBound=0"
            << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
        if(refraction.interpretable()){
            const char* names[]={"reference-prewarp","pre-post-guard","depth-z","fade-guard","chromatic-uv"};
            for(unsigned location=0;location<refraction.pointCount;++location){const auto& point=refraction.points[location];
                for(unsigned plane=0;plane<5;++plane){const auto& a=point.baseline[plane];const auto& b=point.candidate[plane];
                    LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterOriginalWaveRefractionPoint v1 frame=" << reference.frame
                        << " location=" << location << " pixel=" << point.location.x << ',' << point.location.y << " plane=" << names[plane]
                        << " baseline=" << a[0] << ',' << a[1] << ',' << a[2] << ',' << a[3]
                        << " candidate=" << b[0] << ',' << b[1] << ',' << b[2] << ',' << b[3]
                        << " exactBits=" << (std::memcmp(a.data(),b.data(),sizeof(a))==0)
                        << " sameCapture=1 retired=1 controlsAccepted=1 restoreAccepted=1 mainAndD32Exact=1"
                        << " bottomRowFirst=1 observerOnly=1 literalGLUVBound=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
                        << std::setprecision(6) << LL_ENDL;
                }
            }
        }
        unsigned pairedAccepted=0,pairedRejected=0,pairedGuardMismatches=0;
        bool projectionSelected=false;
        unsigned projectionLocation=0;
        firedodo_native::WaterRefractionProjectionObservation projection;
        bool bodyAuditSelected=false,bodyAuditDiscrepancy=false;
        unsigned bodyAuditLocation=0;
        firedodo_native::WaterRefractionProjectionObservation bodyAudit;
        if(refraction.interpretable() && refractionTerms){
            for(unsigned location=0;location<refraction.pointCount;++location){
                const auto& point=refraction.points[location];
                firedodo_native::WaterRefractionObservation gl;
                firedodo_native::WaterColorErrorPixel pixel;pixel.x=point.location.x;pixel.y=point.location.y;
                bool observed=false;try{observed=refractionTerms(pixel,gl);}catch(const std::exception&){observed=false;}
                const auto offset=(std::size_t(pixel.y)*owner->width+pixel.x)*4;
                observed=observed && gl.complete && gl.colorExact &&
                    gl.storageFormat==reference.internalFormat && offset+4<=after.color.size() &&
                    std::memcmp(gl.originalColor.data(),after.color.data()+offset,sizeof(gl.originalColor))==0;
                firedodo_native::WaterRefractionError originalError,deltaError;
                observed=observed && firedodo_native::compareWaterRefraction(gl.packet,point.baseline,originalError) &&
                    firedodo_native::compareWaterRefraction(gl.packet,point.candidate,deltaError);
                if(!observed){++pairedRejected;
                    LL_WARNS("Firedodo") << "NativeWaterOriginalWaveRefractionGLRejected v1 frame=" << reference.frame
                        << " location=" << location << " pixel=" << pixel.x << ',' << pixel.y
                        << " reason=missing-or-inexact-private-clone unsupportedIsNotAgreement=1 diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
                    continue;
                }
                ++pairedAccepted;pairedGuardMismatches+=originalError.guardMismatch;
                const bool discrepancy=originalError.guardMismatch ||
                    std::memcmp(&gl.packet[2][3],&point.baseline[2][3],sizeof(float))!=0;
                if(!bodyAuditSelected || (!bodyAuditDiscrepancy && discrepancy)){
                    bodyAuditSelected=true;bodyAuditDiscrepancy=discrepancy;bodyAuditLocation=location;
                    bodyAudit.originalGL=gl;bodyAudit.originalNative=point.baseline;bodyAudit.replayOnly=true;bodyAudit.isolateBodyColor=true;
                }
                // The first admitted equal-fetched-depth guard-or-Z discrepancy,
                // in original selection order. Never select by model recovery.
                firedodo_native::WaterProjectionInputs projectionInputs;
                if(!projectionSelected && firedodo_native::makeWaterRefractionProjectionInputs(gl.packet,point.baseline,projectionInputs)){
                    projectionSelected=true;projectionLocation=location;
                    projection.originalGL=gl;projection.originalNative=point.baseline;
                    projection.isolateBodyColor=true;
                }
                for(unsigned plane=0;plane<5;++plane){const auto& g=gl.packet[plane];const auto& n=point.baseline[plane];const auto& d=point.candidate[plane];
                    LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterOriginalWaveRefractionGLPoint v1 frame=" << reference.frame
                        << " location=" << location << " pixel=" << pixel.x << ',' << pixel.y << " plane=" << plane
                        << " gl=" << g[0] << ',' << g[1] << ',' << g[2] << ',' << g[3]
                        << " original=" << n[0] << ',' << n[1] << ',' << n[2] << ',' << n[3]
                        << " delta=" << d[0] << ',' << d[1] << ',' << d[2] << ',' << d[3]
                        << " storageFormat=" << gl.storageFormat << " exactStoredRGBA=1 sameProductionAfter=1 sameCapture=1"
                        << " nativeObserverControls=1 compilerPerturbationNotExcluded=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
                        << std::setprecision(6) << LL_ENDL;
                }
            }
        }
        LL_INFOS("Firedodo") << "NativeWaterOriginalWaveRefractionGLSummary v1 frame=" << reference.frame
            << " model=point-clone-refraction-v1 expected=" << refraction.pointCount
            << " nativeInterpretable=" << refraction.interpretable() << " providerPresent=" << bool(refractionTerms)
            << " accepted=" << pairedAccepted << " rejected=" << pairedRejected << " originalGuardMismatches=" << pairedGuardMismatches
            << " glPassesPerPoint=6 pointBound=12 noOldObserverMatrix=1 compilerPerturbationNotExcluded=1"
            << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
        bool projectionGL=false,projectionMatrix=false,projectionPass=false,projectionAccepted=false;
        HRESULT projectionHr=S_FALSE;
        firedodo_native::WaterProjectionSamples projectionNative{};
        bool bodyAuditAccepted=false;
        if(projectionSelected){bodyAuditSelected=true;bodyAuditLocation=projectionLocation;}
        if(projectionSelected && refractionProjection && !owner->submitted && !owner->uncertain){
            const auto& point=refraction.points[projectionLocation];
            firedodo_native::WaterColorErrorPixel pixel;pixel.x=point.location.x;pixel.y=point.location.y;
            const auto expectedGL=projection.originalGL;const auto expectedNative=projection.originalNative;
            try{projectionGL=refractionProjection(pixel,projection);}catch(const std::exception&){
                projection={};projection.stage=firedodo_native::WaterRefractionProjectionStage::ProviderException;projectionGL=false;}
            const bool callbackSucceeded=projectionGL;
            projectionGL=projectionGL && projection.valid() && projection.originalBodyExact &&
                std::memcmp(projection.originalGL.packet.data(),expectedGL.packet.data(),sizeof(expectedGL.packet))==0 &&
                std::memcmp(projection.originalGL.originalColor.data(),expectedGL.originalColor.data(),sizeof(expectedGL.originalColor))==0 &&
                projection.originalGL.storageFormat==expectedGL.storageFormat &&
                std::memcmp(projection.originalNative.data(),expectedNative.data(),sizeof(expectedNative))==0;
            if(!projectionGL && (callbackSucceeded || projection.stage==firedodo_native::WaterRefractionProjectionStage::Accepted ||
                projection.stage==firedodo_native::WaterRefractionProjectionStage::BodyAuditAccepted ||
                projection.stage==firedodo_native::WaterRefractionProjectionStage::NotStarted ||
                std::strcmp(firedodo_native::waterRefractionProjectionStageName(projection.stage),"invalid-stage")==0)){
                projection={};projection.stage=firedodo_native::WaterRefractionProjectionStage::BridgePacketRejected;}
            bodyAudit=projection;bodyAuditAccepted=projection.bodyReplayExact();
            projectionMatrix=projectionGL && std::memcmp(projection.matrix.data(),owner->projectionMatrixControl.data(),sizeof(projection.matrix))==0;
            if(projectionMatrix){
                projectionHr=owner->renderer.recordProjectionControl({projection.inputs});
                if(SUCCEEDED(projectionHr)){
                    projectionHr=owner->renderer.submit();
                    if(SUCCEEDED(projectionHr)){owner->submitted=true;projectionHr=owner->renderer.wait(30000);
                        if(SUCCEEDED(projectionHr))owner->submitted=false;}
                }
                owner->uncertain=owner->renderer.poisoned();projectionPass=SUCCEEDED(projectionHr);
                if(projectionPass)projectionHr=owner->renderer.copyProjectionControl(0,projectionNative);
                projectionAccepted=SUCCEEDED(projectionHr) && firedodo_native::waterRefractionProjectionNativeExact(
                    projection,owner->projectionMatrixControl,projectionNative);
            }
            if(projectionAccepted){
                for(unsigned row=0;row<4;++row)LL_INFOS("Firedodo") << std::setprecision(17)
                    << "NativeWaterOriginalWaveRefractionProjectionMatrix v1 frame=" << reference.frame
                    << " location=" << projectionLocation << " pixel=" << pixel.x << ',' << pixel.y << " row=" << row
                    << " values=" << projection.matrix[row*4] << ',' << projection.matrix[row*4+1] << ','
                    << projection.matrix[row*4+2] << ',' << projection.matrix[row*4+3]
                    << " layout=row-major source=active-original-gl-inverse-projection matrixBitEqual=1"
                    << " diagnosticOnly=1 productionAccepted=0 parityCertified=0" << std::setprecision(6) << LL_ENDL;
                for(unsigned sample=0;sample<3;++sample){const auto& in=projection.inputs[sample];const auto& g=projection.samples[sample];const auto& n=projectionNative[sample];
                    LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterOriginalWaveRefractionProjectionPoint v1 frame=" << reference.frame
                        << " location=" << projectionLocation << " pixel=" << pixel.x << ',' << pixel.y << " sample=" << sample
                        << " input=" << in[0] << ',' << in[1] << ',' << in[2] << ',' << in[3]
                        << " gl=" << g[0] << ',' << g[1] << ',' << g[2] << ',' << g[3]
                        << " native=" << n[0] << ',' << n[1] << ',' << n[2] << ',' << n[3]
                        << " glSampleSource=" << (sample<2?"original-body":"literal-helper") << " originalBodyRecheckExact=1"
                        << " sameCapture=1 matrixBitEqual=1 originalGLRecheckExact=1 glOwnReturnedZExact=1 nativeOwnReturnedZExact=1"
                        << " retired=1 noTextureSampling=" << (sample<2?0:1) << " nativeLiteralNoTextureSampling=1"
                        << " shaderContextNotEquivalent=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
                        << std::setprecision(6) << LL_ENDL;
                }
            }
        }
        if(!projectionSelected && bodyAuditSelected && refractionProjection && !owner->submitted && !owner->uncertain){
            const auto& point=refraction.points[bodyAuditLocation];
            firedodo_native::WaterColorErrorPixel pixel;pixel.x=point.location.x;pixel.y=point.location.y;
            const auto expectedGL=bodyAudit.originalGL;const auto expectedNative=bodyAudit.originalNative;
            bool observed=false;try{observed=refractionProjection(pixel,bodyAudit);}catch(const std::exception&){
                bodyAudit={};bodyAudit.stage=firedodo_native::WaterRefractionProjectionStage::ProviderException;}
            bodyAuditAccepted=observed && bodyAudit.validBodyAudit() &&
                std::memcmp(bodyAudit.originalGL.packet.data(),expectedGL.packet.data(),sizeof(expectedGL.packet))==0 &&
                std::memcmp(bodyAudit.originalGL.originalColor.data(),expectedGL.originalColor.data(),sizeof(expectedGL.originalColor))==0 &&
                bodyAudit.originalGL.storageFormat==expectedGL.storageFormat &&
                std::memcmp(bodyAudit.originalNative.data(),expectedNative.data(),sizeof(expectedNative))==0;
            if(!bodyAuditAccepted && (observed || bodyAudit.stage==firedodo_native::WaterRefractionProjectionStage::Accepted ||
                bodyAudit.stage==firedodo_native::WaterRefractionProjectionStage::BodyAuditAccepted ||
                bodyAudit.stage==firedodo_native::WaterRefractionProjectionStage::NotStarted ||
                std::strcmp(firedodo_native::waterRefractionProjectionStageName(bodyAudit.stage),"invalid-stage")==0)){
                bodyAudit={};bodyAudit.stage=firedodo_native::WaterRefractionProjectionStage::BridgePacketRejected;
            }
        }
        // Mutually exclusive with projection exports: base/body 12 + literal
        // depth 3 + mode-zero postcheck 1 stays within the existing 16-pass cap.
        bool sharedRequested=!projectionSelected && bodyAuditAccepted;
        bool sharedGL=false,sharedRetired=false,sharedAccepted=false;
        const char* sharedStage=projectionSelected?"projection-selected":(bodyAuditAccepted?"not-started":"body-not-admitted");
        firedodo_native::WaterSharedDepthObservation shared;
        firedodo_native::WaterDepthSamples sharedNative{};
        firedodo_native::WaterSharedDepthEvidence sharedEvidence;
        HRESULT sharedHr=S_FALSE;
        if(sharedRequested && sharedDepth && !owner->submitted && !owner->uncertain){
            shared.originalGL=bodyAudit.originalGL;shared.originalNative=bodyAudit.originalNative;
            shared.literal.width=owner->width;shared.literal.height=owner->height;
            shared.literal.sampler=owner->sceneSampling.samplers[1];
            const bool inputReady=owner->sceneSampling.captured && owner->sceneDepthControl.size()==std::size_t(owner->width)*owner->height &&
                firedodo_native::makeWaterSharedDepthInputs(shared.originalGL.packet,shared.originalNative,
                    owner->width,owner->height,shared.literal.sampler,shared.literal.inputs);
            const auto request=shared;
            const auto& point=refraction.points[bodyAuditLocation];
            firedodo_native::WaterColorErrorPixel pixel;pixel.x=point.location.x;pixel.y=point.location.y;
            sharedStage="input-rejected";
            if(inputReady){
                bool observed=false;
                try{observed=sharedDepth(pixel,shared);}catch(const std::exception&){shared={};shared.stage="provider-exception";}
                sharedGL=observed && shared.valid() && shared.literal.width==request.literal.width &&
                    shared.literal.height==request.literal.height &&
                    shared.literal.sampler.filter==request.literal.sampler.filter &&
                    shared.literal.sampler.u==request.literal.sampler.u && shared.literal.sampler.v==request.literal.sampler.v &&
                    std::memcmp(shared.literal.inputs.data(),request.literal.inputs.data(),sizeof(request.literal.inputs))==0 &&
                    std::memcmp(shared.originalGL.packet.data(),request.originalGL.packet.data(),sizeof(request.originalGL.packet))==0 &&
                    std::memcmp(shared.originalGL.originalColor.data(),request.originalGL.originalColor.data(),sizeof(request.originalGL.originalColor))==0 &&
                    shared.originalGL.storageFormat==request.originalGL.storageFormat &&
                    std::memcmp(shared.originalNative.data(),request.originalNative.data(),sizeof(request.originalNative))==0;
                sharedStage=sharedGL?"gl-accepted":shared.stage;
                if(!sharedGL && (observed || std::strcmp(sharedStage,"accepted")==0 || std::strcmp(sharedStage,"not-started")==0)){
                    shared={};sharedStage="bridge-packet-rejected";
                }
            }
            if(sharedGL){
                sharedHr=owner->renderer.recordDepthControl({shared.literal.inputs});
                if(SUCCEEDED(sharedHr)){sharedHr=owner->renderer.submit();
                    if(SUCCEEDED(sharedHr)){owner->submitted=true;sharedHr=owner->renderer.wait(30000);
                        if(SUCCEEDED(sharedHr))owner->submitted=false;}}
                owner->uncertain=owner->renderer.poisoned();
                sharedRetired=SUCCEEDED(sharedHr) && !owner->submitted && !owner->uncertain;
                sharedStage="native-pass-rejected";
                if(sharedRetired){
                    sharedHr=owner->renderer.copyDepthControl(0,sharedNative);
                    const bool copied=SUCCEEDED(sharedHr) && firedodo_native::validWaterDepthSamples(sharedNative);
                    sharedAccepted=copied && firedodo_native::waterSharedDepthEvidence(shared,sharedNative,owner->sceneDepthControl,sharedEvidence);
                    sharedStage=!copied?"native-copy-rejected":(!sharedEvidence.nativeOwnDepthExact?"native-own-depth-mismatch":
                        (!sharedEvidence.fetchCpuExact?"fetch-cpu-mismatch":"accepted"));
                }
            }
        }else if(sharedRequested && !sharedDepth)sharedStage="provider-unavailable";
        LL_INFOS("Firedodo") << "NativeWaterOriginalWaveRefractionSharedDepthSummary v1 frame=" << reference.frame
            << " model=shared-coordinate-depth-v1 location=" << bodyAuditLocation << " requested=" << sharedRequested
            << " stage=" << sharedStage << " providerPresent=" << bool(sharedDepth) << " glValid=" << sharedGL
            << " glDraws=" << shared.draws << " afterReplayStage=" << firedodo_native::waterRefractionReplayStageName(shared.afterReplay.stage)
            << " afterReplayDraws=" << shared.afterReplay.draws << " nativeRetired=" << sharedRetired
            << " nativeOwnDepthExact=" << sharedEvidence.nativeOwnDepthExact << " fetchCpuExact=" << sharedEvidence.fetchCpuExact
            << " apiSampleExactCount=" << (sharedAccepted?sharedEvidence.apiSampleExactCount:0) << " accepted=" << sharedAccepted
            << " rowCount=" << (sharedAccepted?3:0) << " hr=0x" << std::hex << sharedHr << std::dec
            << " submitted=" << owner->submitted << " uncertain=" << owner->uncertain
            << " pointBound=1 sampleCount=3 additionalGLPassBound=4 totalAdditionalGLPassBound=16"
            << " originalBodyRequired=1 projectionMutuallyExclusive=1 originalNotRebased=1 glOwnDepthRequired=1 nativeOwnDepthRequired=1"
            << " exactFetchCpuRequired=1 rejectedValuesWithheld=1 shaderContextNotEquivalent=1 nearestBoundaryNotCertified=1"
            << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
        if(sharedAccepted){const char* roles[3]={"gl-reference","gl-warp","native-warp"};
            for(unsigned sample=0;sample<3;++sample){const auto& input=shared.literal.inputs[sample];
                const auto& g=shared.literal.samples[sample];const auto& n=sharedNative[sample];
                const float cpu=owner->sceneDepthControl[std::size_t(input[3])*owner->width+unsigned(input[2])];
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterOriginalWaveRefractionSharedDepthPoint v1 frame=" << reference.frame
                    << " location=" << bodyAuditLocation << " pixel=" << refraction.points[bodyAuditLocation].location.x << ',' << refraction.points[bodyAuditLocation].location.y
                    << " sample=" << sample << " role=" << roles[sample] << " input=" << input[0] << ',' << input[1] << ',' << input[2] << ',' << input[3]
                    << " gl=" << g[0] << ',' << g[1] << ',' << g[2] << ',' << g[3]
                    << " native=" << n[0] << ',' << n[1] << ',' << n[2] << ',' << n[3] << " cpu=" << cpu
                    << " apiSampleExact=" << (std::memcmp(&g[0],&n[0],sizeof(float))==0)
                    << " width=" << shared.literal.width << " height=" << shared.literal.height << " format=" << shared.literal.format
                    << " filter=" << unsigned(shared.literal.sampler.filter) << " addressU=" << unsigned(shared.literal.sampler.u) << " addressV=" << unsigned(shared.literal.sampler.v)
                    << " sameCapture=1 sameLiteralUVBits=1 sameIntegerTexel=1 ownContextRequired=1 fetchCpuExact=1 retired=1"
                    << " originalNotRebased=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0" << std::setprecision(6) << LL_ENDL;
            }
        }
        firedodo_native::WaterDepthNeighborhood neighborhood{};
        const bool neighborhoodRequested=sharedAccepted && shared.literal.sampler.filter==firedodo_native::WaterSceneFilter::Point;
        const bool neighborhoodAccepted=neighborhoodRequested && firedodo_native::waterDepthNeighborhood(shared,sharedNative,owner->sceneDepthControl,neighborhood);
        unsigned neighborRows=0;
        if(neighborhoodAccepted)for(const auto& role:neighborhood)neighborRows+=role[0].localCount;
        LL_INFOS("Firedodo") << "NativeWaterOriginalWaveRefractionDepthNeighborhoodSummary v1 frame=" << reference.frame
            << " location=" << bodyAuditLocation << " model=owned-depth-local-values-v1 requested=" << neighborhoodRequested
            << " stage=" << (!sharedAccepted?"shared-not-admitted":!neighborhoodRequested?"filter-unsupported":neighborhoodAccepted?"accepted":"values-rejected")
            << " accepted=" << neighborhoodAccepted << " rowCount=" << (neighborhoodAccepted?3:0) << " neighborRows=" << neighborRows
            << " pointBound=1 sampleCount=3 neighborBound=9 additionalGPUCalls=0 sharedGatesRequired=1 ownedUploadOnly=1"
            << " rejectedValuesWithheld=1 localOnly=1 globalUnique=0 selectionCertified=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0" << LL_ENDL;
        if(neighborhoodAccepted)for(unsigned sample=0;sample<3;++sample){const auto& g=neighborhood[sample][0];const auto& n=neighborhood[sample][1];
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterOriginalWaveRefractionDepthNeighborhoodPoint v1 frame=" << reference.frame
                << " location=" << bodyAuditLocation << " sample=" << sample << " expected=" << g.expected[0] << ',' << g.expected[1]
                << " expectedDepth=" << g.expectedDepth << " neighborCount=" << g.localCount
                << " glMatches=" << g.matchingLocalTexels << " nativeMatches=" << n.matchingLocalTexels
                << " glExpected=" << g.expectedMatches << " nativeExpected=" << n.expectedMatches
                << " glUnique=" << g.uniqueLocalMatch[0] << ',' << g.uniqueLocalMatch[1]
                << " nativeUnique=" << n.uniqueLocalMatch[0] << ',' << n.uniqueLocalMatch[1]
                << " localOnly=1 selectionCertified=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0" << std::setprecision(6) << LL_ENDL;
            for(unsigned j=0;j<g.localCount;++j)LL_INFOS("Firedodo") << std::setprecision(17)
                << "NativeWaterOriginalWaveRefractionDepthNeighborhoodTexel v1 frame=" << reference.frame << " location=" << bodyAuditLocation
                << " sample=" << sample << " neighbor=" << j << " texel=" << g.localTexels[j][0] << ',' << g.localTexels[j][1]
                << " depth=" << g.localDepths[j] << " ownedUploadOnly=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0" << std::setprecision(6) << LL_ENDL;
        }
        const auto& instrumentation=bodyAudit.instrumentation;
        const bool instrumentationValid=instrumentation.valid() && (!instrumentation.started ||
            (bodyAudit.stage==firedodo_native::WaterRefractionProjectionStage::BodyReplayRejected &&
             bodyAudit.baseReplay.accepted() && bodyAudit.bodyReplay.stage==firedodo_native::WaterRefractionReplayStage::StoredColorMismatch &&
             bodyAudit.bodyReplay.draws==1));
        const bool instrumentationStarted=instrumentationValid && instrumentation.started;
        unsigned instrumentationDraws=0;
        if(instrumentationStarted){
            const char* names[5]={"base-before","forward-calls","unconditional-copy-no-exports","unconditional-observed-no-exports","base-after"};
            for(unsigned i=0;i<5;++i){const auto& control=instrumentation.controls[i];instrumentationDraws+=control.draws;
                LL_INFOS("Firedodo") << "NativeWaterOriginalWaveRefractionInstrumentationControl v1 frame=" << reference.frame
                    << " location=" << bodyAuditLocation << " control=" << i << " name=" << names[i]
                    << " cloneReady=" << (i==0 || i==4 || instrumentation.cloneReady[i-1])
                    << " stage=" << firedodo_native::waterRefractionReplayStageName(control.stage)
                    << " draws=" << control.draws << " exactStoredRGBA=" << control.colorAccepted()
                    << " mode=0 colorOnly=1 numericalExports=0 nativeComparisonNotAuthorized=1"
                    << " diagnosticOnly=1 productionAccepted=0 parityCertified=0" << LL_ENDL;
            }
        }
        LL_INFOS("Firedodo") << "NativeWaterOriginalWaveRefractionInstrumentationSummary v1 frame=" << reference.frame
            << " model=body-color-isolation-v6 location=" << bodyAuditLocation << " requested=1"
            << " triggered=" << instrumentationStarted << " statusValid=" << instrumentationValid
            << " complete=" << (instrumentationStarted && instrumentation.complete)
            << " interpretable=" << (instrumentationStarted && instrumentation.interpretable())
            << " controlCount=" << (instrumentationStarted?5:0) << " draws=" << instrumentationDraws
            << " trigger=body-stored-color-mismatch-only-v1 colorPassBound=5 additionalProgramBound=3"
            << " totalAdditionalGLPassBound=16 sameOriginalCapture=1 baseRecheckBeforeAfter=1"
            << " modeZeroOnly=1 numericalExports=0 nativeComparisonNotAuthorized=1"
            << " diagnosticOnly=1 productionAccepted=0 parityCertified=0" << LL_ENDL;
        LL_INFOS("Firedodo") << "NativeWaterOriginalWaveRefractionBodyAuditSummary v1 frame=" << reference.frame
            << " model=original-body-color-packet-v3 selectionRule=projection-else-first-discrepancy-or-first-admitted-v1"
            << " selected=" << bodyAuditSelected << " location=" << bodyAuditLocation
            << " providerPresent=" << bool(refractionProjection) << " source=" << (projectionSelected?"projection":"replay-only")
            << " stage=" << firedodo_native::waterRefractionProjectionStageName(bodyAudit.stage)
            << " baseReplayStage=" << firedodo_native::waterRefractionReplayStageName(bodyAudit.baseReplay.stage)
            << " baseReplayDraws=" << bodyAudit.baseReplay.draws
            << " bodyReplayStage=" << firedodo_native::waterRefractionReplayStageName(bodyAudit.bodyReplay.stage)
            << " bodyReplayDraws=" << bodyAudit.bodyReplay.draws
            << " originalBodyRecheckExact=" << bodyAuditAccepted << " accepted=" << bodyAuditAccepted
            << " bodyComparisonEvaluated=" << bodyAudit.bodyComparison.evaluated
            << " bodyStorageExact=" << bodyAudit.bodyComparison.storageExact
            << " bodyOriginalColorExact=" << bodyAudit.bodyComparison.originalColorExact
            << " bodyPacketPlaneExactBits=" << bodyAudit.bodyComparison.packetPlaneExactBits
            << " bodyPacketComponentExactBits=" << bodyAudit.bodyComparison.packetComponentExactBits
            << " depthIndependent=1 nativeComparisonNotAuthorized=1 numericalExports=0 rejectedValuesWithheld=1"
            << " pointBound=1 replayGLPassBound=12 totalAdditionalGLPassBound=16 noDuplicateProjectionReplay=1"
            << " bodyModeIsolated=0 bodyModePredicate=0 bodyObservesAllModes=1 originalHelperSourceUnchanged=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0" << LL_ENDL;
        LL_INFOS("Firedodo") << "NativeWaterOriginalWaveRefractionProjectionSummary v1 frame=" << reference.frame
            << " model=shared-input-projection-v17 selectionRule=equal-depth-guard-or-z-difference-v2 selected=" << projectionSelected << " location=" << projectionLocation
            << " providerPresent=" << bool(refractionProjection) << " glValid=" << projectionGL << " matrixBitEqual=" << projectionMatrix
            << " glStage=" << firedodo_native::waterRefractionProjectionStageName(projection.stage) << " rejectedValuesWithheld=1"
            << " baseReplayStage=" << firedodo_native::waterRefractionReplayStageName(projection.baseReplay.stage)
            << " baseReplayDraws=" << projection.baseReplay.draws
            << " bodyReplayStage=" << firedodo_native::waterRefractionReplayStageName(projection.bodyReplay.stage)
            << " bodyReplayDraws=" << projection.bodyReplay.draws
            << " bodyComparisonEvaluated=" << projection.bodyComparison.evaluated
            << " bodyStorageExact=" << projection.bodyComparison.storageExact
            << " bodyOriginalColorExact=" << projection.bodyComparison.originalColorExact
            << " bodyPacketPlaneExactBits=" << projection.bodyComparison.packetPlaneExactBits
            << " bodyPacketComponentExactBits=" << projection.bodyComparison.packetComponentExactBits
            << " bodyModeIsolated=0 bodyModePredicate=0 bodyObservesAllModes=1 originalHelperSourceUnchanged=1 bodyHelperCallBound=2"
            << " nativeRetired=" << projectionPass << " accepted=" << projectionAccepted << " hr=0x" << std::hex << projectionHr << std::dec
            << " submitted=" << owner->submitted << " uncertain=" << owner->uncertain
            << " pointBound=1 sampleCount=3 additionalGLPassBound=16 noTextureSampling=0 shaderContextNotEquivalent=1"
            << " glOwnSamplesOriginalBody=1 bodyObserverProgramBound=1"
            << " originalBodySceneDepthSampling=1 literalHelperNoTextureSampling=1"
            << " unsupportedIsNotAgreement=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
        if(!owner->submitted && !owner->uncertain)owner->waveDeltaReferenceReadbacks={};
        return true; // Preserve original comparison; never invoke old companions for this dedicated test.
    }
    // Repeat cached original VS/PS/root/PSO and the SAME immutable capture
    // before any companion. Never substitute its result for originalNativeColor.
    bool originalReplayAccepted=false;
    if(owner->terms && owner->waveSource.ready() && !owner->submitted && !owner->uncertain) {
        unsigned completed=0;
        bool controls=true;
        std::vector<float> originalDepth;
        HRESULT originalDepthHr=owner->depthReadback.copyR32f(originalDepth,true);
        controls=SUCCEEDED(originalDepthHr);
        for(unsigned phase=0;phase<2 && controls;++phase) {
            auto& copies=owner->originalReplayReadbacks;
            copies={}; // Previous phase must be retired; otherwise the loop stops.
            const char* operation="record-original"; bool retainedPipeline=false;
            HRESULT hr=owner->renderer.recordOriginalReplay(owner->waveSource,owner->waveView,retainedPipeline);
            for(unsigned plane=0;plane<2 && SUCCEEDED(hr);++plane) {
                operation=plane==0?"copy-original-color":"copy-original-depth";
                auto* resource=plane==0?owner->renderer.output(0):owner->renderer.depthOutput();
                hr=copies[plane].create(reinterpret_cast<ID3D12Device*>(mD3D12Device),resource,owner->width,owner->height);
                if(SUCCEEDED(hr)) hr=copies[plane].record(owner->renderer.readbackCommands(),resource);
            }
            if(SUCCEEDED(hr)) { operation="submit"; hr=owner->renderer.submit();
                if(SUCCEEDED(hr)) { owner->submitted=true; operation="retire"; hr=owner->renderer.wait(30000);
                    if(SUCCEEDED(hr)) owner->submitted=false; } }
            owner->uncertain=owner->renderer.poisoned() ||
                (FAILED(hr) && owner->renderer.readbackCommands()!=nullptr);
            const bool retired=SUCCEEDED(hr) && !owner->submitted && !owner->uncertain;
            firedodo_native::WaterBaselineTrace trace;
            bool exactColor=false,exactDepth=false;
            HRESULT colorReadHr=E_UNEXPECTED,depthReadHr=E_UNEXPECTED;
            if(retired) try {
                std::vector<float> color,depth;
                colorReadHr=copies[0].copyRgba32f(color,true); depthReadHr=copies[1].copyR32f(depth,true);
                exactColor=SUCCEEDED(colorReadHr) && firedodo_native::waterFrameBitsEqual(originalNativeColor,color);
                exactDepth=SUCCEEDED(depthReadHr) && firedodo_native::waterFrameBitsEqual(originalDepth,depth);
                if(SUCCEEDED(colorReadHr) && SUCCEEDED(depthReadHr))
                    firedodo_native::inspectWaterBaseline(originalNativeColor,color,originalDepth,depth,
                        reference.color,after.color,owner->width,owner->height,retired,trace);
            } catch(const std::bad_alloc&) { exactColor=exactDepth=false; trace={}; }
            controls=retired && retainedPipeline && exactColor && exactDepth && trace.complete;
            completed+=controls;
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterOriginalReplay v1 frame=" << reference.frame
                << " phase=" << phase << " operation=" << operation << " hr=0x" << std::hex << hr
                << " originalDepthHr=0x" << originalDepthHr << " colorReadHr=0x" << colorReadHr << " depthReadHr=0x" << depthReadHr << std::dec
                << " retainedOriginalPipeline=" << retainedPipeline << " retired=" << retired
                << " available=" << trace.complete << " exactOriginalRGBA=" << exactColor << " exactOriginalDepth=" << exactDepth
                << " accepted=" << controls << " rgbaBitPixels=" << trace.rgbaBitPixels << " rgbBitPixels=" << trace.rgbBitPixels
                << " alphaBitPixels=" << trace.alphaBitPixels << " channelBitPixels=" << trace.channelBitPixels[0] << ','
                << trace.channelBitPixels[1] << ',' << trace.channelBitPixels[2] << ',' << trace.channelBitPixels[3]
                << " maximumChannelDelta=" << trace.maximumChannelDelta[0] << ',' << trace.maximumChannelDelta[1] << ','
                << trace.maximumChannelDelta[2] << ',' << trace.maximumChannelDelta[3]
                << " outsideMaskChangedPixels=" << trace.outsideMaskChangedPixels
                << " coverageAdded=" << trace.coverageAdded << " coverageLost=" << trace.coverageLost
                << " depthBitPixels=" << trace.depthBitPixels << " maximumDepthDelta=" << trace.maximumDepthDelta
                << " sameOwnerSnapshotViewResources=1 beforeCompanions=1 cachedVSPSRootPSOAndTargets=1"
                << " originalNotRebased=1 exactBitsRequired=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
                << std::setprecision(6) << LL_ENDL;
            if(trace.complete && trace.first.valid) {
                const auto& point=trace.first;
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterOriginalReplayPoint v1 frame=" << reference.frame
                    << " phase=" << phase << " role=first pixel=" << point.x << ',' << point.y
                    << " originalRGBA=" << point.original[0] << ',' << point.original[1] << ',' << point.original[2] << ',' << point.original[3]
                    << " replayRGBA=" << point.fresh[0] << ',' << point.fresh[1] << ',' << point.fresh[2] << ',' << point.fresh[3]
                    << " originalDepth=" << point.originalDepth << " replayDepth=" << point.freshDepth
                    << " rgbDelta=" << point.rgbDelta << " alphaDelta=" << point.alphaDelta
                    << " productionMask=" << point.productionMask << " bottomRowFirst=1 causeUnclassified=1 diagnosticOnly=1"
                    << std::setprecision(6) << LL_ENDL;
            }
        }
        originalReplayAccepted=controls && completed==2;
        // On timeout retain the same readback/renderer owner. Never release
        // uncertain or recorded GPU destinations to let a companion proceed.
        if(!owner->submitted && !owner->uncertain) owner->originalReplayReadbacks={};
        LL_INFOS("Firedodo") << "NativeWaterOriginalReplaySummary v1 frame=" << reference.frame
            << " expected=2 completed=" << completed << " accepted=" << originalReplayAccepted
            << " originalDepthReadHr=0x" << std::hex << originalDepthHr << std::dec
            << " immutableOriginalBaseline=1 noObserverShader=1 downstreamRequiresExact=1 diagnosticOnly=1"
            << " productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
        if(!originalReplayAccepted) return true; // Original measurement remains valid, companions are unavailable.
    }
    firedodo_native::WaterColorErrorPixel guardResidualProbe;
    bool guardResidualSelected=false;
    float guardResidualError=0;
    // Paired native guard hypotheses, before observer variants. Each compares
    // against the SAME immutable original, not against an observer or the other
    // candidate. Never waive FULL-observer/original admission below.
    if(owner->terms && owner->waveSource.ready() && !owner->submitted && !owner->uncertain) {
        bool negativeAccepted=false,restoreAccepted=false;
        std::array<bool,4> activeAccepted{};
        std::array<firedodo_native::WaterFrameStageTrace,4> candidateTraces{};
        const char* candidateNames[]={"rounded-f32-via-double","raster-reference-raw-w-reciprocal","product-first-f32","product-first-rgb-only"};
        // Bounded SAME-capture RGBA anchor for the separate RGB-only causal
        // control. Not an observer, a new GL literal or a rebased original.
        std::vector<float> productFirstColor;
        for(unsigned phase=0;phase<6 && !owner->submitted && !owner->uncertain;++phase) {
            const bool active=phase>=1 && phase<=4;
            const unsigned variant=active?phase-1:0;
            auto& candidateTrace=candidateTraces[variant];
            const char* candidateName=active?candidateNames[variant]:phase==0?"inactive":"original-restore";
            // Each fixed hypothesis is independently admitted against the same
            // original. Failure of one must not suppress a different control.
            if(active && !negativeAccepted) continue;
            // Always restore even when any private candidate fails admission.
            auto& copies=owner->guardCandidateReadbacks; copies={};
            bool retained=false;
            const char* operation="record";
            HRESULT hr=phase==5?owner->renderer.recordOriginalReplay(owner->waveSource,owner->waveView,retained):
                owner->renderer.recordGuardCandidate(owner->waveSource,owner->waveView,
                    phase==4?firedodo_native::WaterWarpCandidate::ProductFirstRgbOnly:
                    phase==3?firedodo_native::WaterWarpCandidate::ProductFirst:
                    phase==2?firedodo_native::WaterWarpCandidate::RasterReference:
                    phase==1?firedodo_native::WaterWarpCandidate::Rounded:firedodo_native::WaterWarpCandidate::Inactive,retained);
            for(unsigned plane=0;plane<9 && SUCCEEDED(hr);++plane) {
                operation="copy-nine-targets";
                auto* resource=plane<3?owner->renderer.output(plane):plane==3?owner->renderer.depthOutput():
                    owner->renderer.termOutput(plane-4);
                hr=copies[plane].create(reinterpret_cast<ID3D12Device*>(mD3D12Device),resource,owner->width,owner->height);
                if(SUCCEEDED(hr)) hr=copies[plane].record(owner->renderer.readbackCommands(),resource);
            }
            if(SUCCEEDED(hr)) { operation="submit"; hr=owner->renderer.submit();
                if(SUCCEEDED(hr)) { owner->submitted=true; operation="retire"; hr=owner->renderer.wait(30000);
                    if(SUCCEEDED(hr)) owner->submitted=false; } }
            owner->uncertain=owner->renderer.poisoned() || (FAILED(hr) && owner->renderer.readbackCommands()!=nullptr);
            const bool retired=SUCCEEDED(hr) && !owner->submitted && !owner->uncertain;
            unsigned exactPlanes=0; bool readable=retired,alphaExact=false,fadeExact=false,productFirstRGBAExact=false;
            std::uint64_t alphaChanges=0,fadeChanges=0;
            if(retired) try {
                for(unsigned plane=0;plane<9 && readable;++plane) {
                    const auto& baseline=plane<3?owner->readbacks[plane]:plane==3?owner->depthReadback:owner->termReadbacks[plane-4];
                    bool exact=false;
                    readable=SUCCEEDED(baseline.comparePixelBits(copies[plane],true,exact));
                    if(readable && exact) exactPlanes|=1u<<plane;
                    if(active && readable && plane!=0 && plane!=3 && plane!=4) {
                        std::vector<float> originalPlane,candidatePlane;
                        readable=SUCCEEDED(baseline.copyRgba32f(originalPlane,true)) &&
                            SUCCEEDED(copies[plane].copyRgba32f(candidatePlane,true)) &&
                            originalPlane.size()==candidatePlane.size() && !originalPlane.empty();
                        std::uint64_t changedComponents=0; double maximumDelta=0;
                        std::array<std::uint64_t,4> channelChanges{};
                        std::array<double,4> channelMaximum{};
                        for(std::size_t at=0;at<candidatePlane.size() && readable;++at) {
                            readable=std::isfinite(originalPlane[at]) && std::isfinite(candidatePlane[at]);
                            const bool changed=std::memcmp(&originalPlane[at],&candidatePlane[at],sizeof(float))!=0;
                            const double delta=std::abs(double(originalPlane[at])-candidatePlane[at]);
                            changedComponents+=changed; channelChanges[at%4]+=changed;
                            channelMaximum[at%4]=std::max(channelMaximum[at%4],delta);
                            maximumDelta=std::max(maximumDelta,delta);
                        }
                        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterGuardCandidatePlane v6 frame=" << reference.frame
                            << " candidate=" << candidateName
                            << " phase=" << phase << " plane=" << plane << " readable=" << readable << " bitExact=" << exact
                            << " changedComponents=" << changedComponents << " maximumDelta=" << maximumDelta
                            << " changedRGBA=" << channelChanges[0] << ',' << channelChanges[1] << ','
                            << channelChanges[2] << ',' << channelChanges[3]
                            << " maximumDeltaRGBA=" << channelMaximum[0] << ',' << channelMaximum[1] << ','
                            << channelMaximum[2] << ',' << channelMaximum[3]
                            << " specularRedIsFinalGuardedDepth=" << (plane==1)
                            << " noEpsilonWaiver=1 diagnosticOnly=1 productionAccepted=0" << std::setprecision(6) << LL_ENDL;
                    }
                }
                if(active && readable) {
                    std::vector<float> color,depth,originalDepth;
                    readable=SUCCEEDED(copies[0].copyRgba32f(color,true)) && SUCCEEDED(copies[3].copyR32f(depth,true)) &&
                        SUCCEEDED(owner->depthReadback.copyR32f(originalDepth,true));
                    if(readable && color.size()==originalNativeColor.size()) {
                        for(std::size_t at=3;at<color.size();at+=4)
                            alphaChanges+=std::memcmp(&color[at],&originalNativeColor[at],sizeof(float))!=0;
                        alphaExact=alphaChanges==0;
                        readable=firedodo_native::makeWaterFramePairTrace(false,reference.color,after.color,
                            originalNativeColor,originalDepth,color,depth,owner->width,owner->height,tolerance,
                            originalReplayAccepted,negativeAccepted,candidateTrace);
                        if(readable && variant==2) productFirstColor=std::move(color);
                        if(readable && variant==3) productFirstRGBAExact=firedodo_native::waterFrameBitsEqual(productFirstColor,color);
                    } else readable=false;
                    // Refraction RGB may change; its W is the ORIGINAL fade.
                    std::vector<float> refraction,originalRefraction;
                    readable=readable && SUCCEEDED(copies[4].copyRgba32f(refraction,true)) &&
                        SUCCEEDED(owner->termReadbacks[0].copyRgba32f(originalRefraction,true)) &&
                        refraction.size()==originalRefraction.size() && !refraction.empty();
                    if(readable) {
                        for(std::size_t at=3;at<refraction.size();at+=4)
                            fadeChanges+=std::memcmp(&refraction[at],&originalRefraction[at],sizeof(float))!=0;
                        fadeExact=fadeChanges==0;
                    }
                }
            } catch(const std::bad_alloc&) { readable=false; }
            // Specular/normal/D32 and all four non-refraction terms must remain
            // BIT exact. A private PS compile can perturb unrelated arithmetic;
            // source intent alone is not proof of unchanged-region behavior.
            const unsigned invariantMask=firedodo_native::waterWarpCandidateInvariantBits;
            const bool controls=readable && retained && (active?
                (candidateTrace.complete && firedodo_native::waterWarpCandidateInvariants(exactPlanes,alphaExact,fadeExact,
                    !candidateTrace.coverageAdded && !candidateTrace.coverageLost) &&
                    (variant!=3 || productFirstRGBAExact)):exactPlanes==511u);
            if(phase==0) negativeAccepted=controls;
            if(active) activeAccepted[variant]=controls;
            if(phase==5) restoreAccepted=controls;
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterGuardCandidateFrame v6 frame=" << reference.frame
                << " candidate=" << candidateName
                << " phase=" << phase << " operation=" << operation << " hr=0x" << std::hex << hr << std::dec
                << " retired=" << retired << " retainedOriginalVSRootRasterTargets=" << retained
                << " readable=" << readable << " exactPlaneBits=" << exactPlanes << " requiredInvariantBits=" << invariantMask
                << " alphaChanges=" << alphaChanges << " fadeChanges=" << fadeChanges << " controlsExact=" << controls
                << " measured=" << (active && candidateTrace.complete)
                << " changedRGB=" << (active?candidateTrace.changedRGBPixels:0)
                << " outsideMaskChangedRGB=" << (active?candidateTrace.outsideMaskChangedRGB:0)
                << " newMismatches=" << (active?candidateTrace.newMismatches:0)
                << " recoveredMismatches=" << (active?candidateTrace.recoveredMismatches:0)
                << " coverageAdded=" << (active?candidateTrace.coverageAdded:0)
                << " coverageLost=" << (active?candidateTrace.coverageLost:0)
                << " changedDepth=" << (active?candidateTrace.changedDepthPixels:0)
                << " baselineMaximum=" << candidateTrace.baseline.raw.maximumError
                << " candidateMaximum=" << candidateTrace.candidate.raw.maximumError
                << " baselineMismatches=" << candidateTrace.baseline.raw.mismatchedPixels
                << " candidateMismatches=" << candidateTrace.candidate.raw.mismatchedPixels
                << " nativeSampleLevelAndOwnedMatrixOnly=1 shorelineReferenceUnchanged=1 epsilonUnchanged=.05"
                << " guardReferenceFromRaster=" << (active && variant==1)
                << " rasterBiasUsesReciprocalRawPSW=" << (active && variant==1)
                << " originalPreGuardRefractionUvUnchanged=1 rasterCoordinateIsHypothesisNotGLOracle=1"
                << " productFirstFixedSchedule=" << (active && variant>=2)
                << " originalGuardedDepthExportRetained=" << (active && variant==3)
                << " productFirstRGBACounterpartRequired=" << (active && variant==3)
                << " productFirstRGBACounterpartExact=" << productFirstRGBAExact
                << " guardFlipMaskUnobserved=1 compilerDependencyCandidate=1 sameCaptureFixedMask=1"
                << " originalNotRebased=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present"
                << std::setprecision(6) << LL_ENDL;
        }
        for(unsigned variant=0;variant<4;++variant) {
            const auto& candidateTrace=candidateTraces[variant];
            LL_INFOS("Firedodo") << "NativeWaterGuardCandidateSummary v6 frame=" << reference.frame
                << " candidate=" << candidateNames[variant]
                << " negativeAccepted=" << negativeAccepted << " activeInvariantsAccepted=" << activeAccepted[variant]
                << " originalNinePlaneRestoreAccepted=" << restoreAccepted
                << " accepted=" << (negativeAccepted && activeAccepted[variant] && restoreAccepted)
                << " sameCaptureIndependentCandidates=4 fixedScheduleNoViewportSelection=1"
                << " invariantMaskUnchanged=" << firedodo_native::waterWarpCandidateInvariantBits
                << " thresholdUnchanged=.002 productionAccepted=0 parityCertified=0 diagnosticOnly=1" << LL_ENDL;
            if(!candidateTrace.complete || !restoreAccepted) continue;
            const auto emit=[&](const firedodo_native::WaterFrameStagePixel& point,const char* selection,unsigned rank) {
                if(!point.valid) return;
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterGuardCandidatePoint v6 frame=" << reference.frame
                    << " candidate=" << candidateNames[variant]
                    << " selection=" << selection << " rank=" << rank << " pixel=" << point.x << ',' << point.y
                    << " baselineError=" << point.baselineError << " candidateError=" << point.candidateError
                    << " errorIncrease=" << point.errorIncrease << " interior=" << point.interior
                    << " baselineCovered=" << point.baselineCovered << " candidateCovered=" << point.candidateCovered
                    << " baselineRGB=" << point.baseline[0] << ',' << point.baseline[1] << ',' << point.baseline[2]
                    << " candidateRGB=" << point.candidate[0] << ',' << point.candidate[1] << ',' << point.candidate[2]
                    << " productionRGB=" << point.production[0] << ',' << point.production[1] << ',' << point.production[2]
                    << " negativeAccepted=" << negativeAccepted << " activeInvariantsAccepted=" << activeAccepted[variant]
                    << " restoreAccepted=" << restoreAccepted << " bottomRowFirst=1 guardFlipMaskUnobserved=1"
                    << " diagnosticOnly=1 productionAccepted=0 parityCertified=0" << std::setprecision(6) << LL_ENDL;
            };
            emit(candidateTrace.baselineWorst,"original-maximum",0);
            emit(candidateTrace.candidateWorst,"candidate-maximum",0);
            for(unsigned rank=0;rank<candidateTrace.regressionLocations;++rank)
                emit(candidateTrace.largestRegressions[rank],"regression",rank);
        }
        if(!owner->submitted && !owner->uncertain) owner->guardCandidateReadbacks={};
        if(!restoreAccepted) return true; // Keep original measurement; unsafe downstream companions are unavailable.
        guardResidualSelected=firedodo_native::waterGuardResidualProbe(candidateTraces[3],
            negativeAccepted && activeAccepted[3] && restoreAccepted,originalNativeColor,
            owner->width,owner->height,tolerance,guardResidualProbe);
        if(guardResidualSelected) guardResidualError=candidateTraces[3].candidateWorst.candidateError;
        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterGuardResidualSelection v1 frame=" << reference.frame
            << " selected=" << guardResidualSelected << " candidate=product-first-rgb-only"
            << " candidateAccepted=" << (negativeAccepted && activeAccepted[3] && restoreAccepted)
            << " pixel=" << guardResidualProbe.x << ',' << guardResidualProbe.y
            << " candidateError=" << guardResidualError << " originalBaselineError=" << guardResidualProbe.maximumError
            << " candidateSuppliesLocationOnly=1 originalRGBABitsRequired=1 originalNativeRGBRebound=1"
            << " originalTermGatesUnchanged=1 fullObserverGateNotWaived=1 pointBoundUnchanged=17"
            << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present"
            << std::setprecision(6) << LL_ENDL;
    }
    // Original-only viewport experiment. It does NOT bypass admission of the
    // different interpolation observer below. All phases retain cached VS/PS,
    // the original root/constants, and the same immutable nine-plane baseline.
    if(owner->terms && owner->waveSource.ready() && !owner->submitted && !owner->uncertain) {
        bool negativeAccepted=false,restoreAccepted=false,candidateMeasured=false;
        firedodo_native::WaterFrameStageTrace trace;
        for(unsigned phase=0;phase<3 && !owner->submitted && !owner->uncertain;++phase) {
            const bool active=phase==1;
            if(active && !negativeAccepted) {
                LL_INFOS("Firedodo") << "NativeWaterOriginalViewportSkipped v1 frame=" << reference.frame
                    << " phase=1 reason=original-nine-plane-pass-through-not-exact diagnosticOnly=1 productionAccepted=0" << LL_ENDL;
                continue;
            }
            auto& copies=owner->guardCandidateReadbacks; copies={};
            bool retained=false; const char* operation="record";
            HRESULT hr=phase==2?owner->renderer.recordOriginalReplay(owner->waveSource,owner->waveView,retained):
                owner->renderer.recordOriginalViewport(owner->waveSource,owner->waveView,active?
                    firedodo_native::WaterOriginalViewportStage::ViewportGate:
                    firedodo_native::WaterOriginalViewportStage::PassThrough,retained);
            for(unsigned plane=0;plane<9 && SUCCEEDED(hr);++plane) {
                operation="copy-nine-targets";
                auto* resource=plane<3?owner->renderer.output(plane):plane==3?owner->renderer.depthOutput():
                    owner->renderer.termOutput(plane-4);
                hr=copies[plane].create(reinterpret_cast<ID3D12Device*>(mD3D12Device),resource,owner->width,owner->height);
                if(SUCCEEDED(hr)) hr=copies[plane].record(owner->renderer.readbackCommands(),resource);
            }
            if(SUCCEEDED(hr)) { operation="submit"; hr=owner->renderer.submit();
                if(SUCCEEDED(hr)) { owner->submitted=true; operation="retire"; hr=owner->renderer.wait(30000);
                    if(SUCCEEDED(hr)) owner->submitted=false; } }
            owner->uncertain=owner->renderer.poisoned() || (FAILED(hr) && owner->renderer.readbackCommands()!=nullptr);
            const bool retired=SUCCEEDED(hr) && !owner->submitted && !owner->uncertain;
            bool readable=retired; unsigned exactPlanes=0;
            try {
                for(unsigned plane=0;plane<9 && readable;++plane) {
                    const auto& baseline=plane<3?owner->readbacks[plane]:plane==3?owner->depthReadback:owner->termReadbacks[plane-4];
                    bool exact=false; readable=SUCCEEDED(baseline.comparePixelBits(copies[plane],true,exact));
                    if(readable && exact) exactPlanes|=1u<<plane;
                    std::uint64_t changedComponents=0; double maximumDelta=0;
                    std::array<std::uint64_t,4> changes{};
                    if(active && readable) {
                        std::vector<float> originalPlane,candidatePlane;
                        readable=SUCCEEDED(plane==3?baseline.copyR32f(originalPlane,true):baseline.copyRgba32f(originalPlane,true)) &&
                            SUCCEEDED(plane==3?copies[plane].copyR32f(candidatePlane,true):copies[plane].copyRgba32f(candidatePlane,true)) &&
                            !originalPlane.empty() && originalPlane.size()==candidatePlane.size();
                        for(std::size_t at=0;at<candidatePlane.size() && readable;++at) {
                            readable=std::isfinite(originalPlane[at]) && std::isfinite(candidatePlane[at]);
                            const bool changed=std::memcmp(&originalPlane[at],&candidatePlane[at],sizeof(float))!=0;
                            changedComponents+=changed; changes[plane==3?0:at%4]+=changed;
                            maximumDelta=std::max(maximumDelta,std::abs(double(originalPlane[at])-candidatePlane[at]));
                        }
                    }
                    LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterOriginalViewportPlane v1 frame=" << reference.frame
                        << " phase=" << phase << " plane=" << plane << " readable=" << readable << " bitExact=" << exact
                        << " changedComponents=" << changedComponents << " maximumDelta=" << maximumDelta
                        << " changedRGBA=" << changes[0] << ',' << changes[1] << ',' << changes[2] << ',' << changes[3]
                        << " componentDeltasMeasured=" << active << " diagnosticOnly=1 productionAccepted=0"
                        << std::setprecision(6) << LL_ENDL;
                }
                if(active && readable && retained) {
                    std::vector<float> color,depth,originalDepth;
                    readable=SUCCEEDED(copies[0].copyRgba32f(color,true)) && SUCCEEDED(copies[3].copyR32f(depth,true)) &&
                        SUCCEEDED(owner->depthReadback.copyR32f(originalDepth,true));
                    candidateMeasured=readable && firedodo_native::makeWaterFramePairTrace(false,reference.color,after.color,
                        originalNativeColor,originalDepth,color,depth,owner->width,owner->height,tolerance,
                        originalReplayAccepted,negativeAccepted,trace);
                    if(candidateMeasured && guardResidualSelected) {
                        const auto at=(std::size_t(guardResidualProbe.y)*owner->width+guardResidualProbe.x)*4;
                        float error=0; for(unsigned c=0;c<3;++c) error=std::max(error,std::abs(after.color[at+c]-color[at+c]));
                        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterOriginalViewportResidual v1 frame=" << reference.frame
                            << " pixel=" << guardResidualProbe.x << ',' << guardResidualProbe.y
                            << " originalBaselineError=" << guardResidualProbe.maximumError << " candidateError=" << error
                            << " originalRGB=" << originalNativeColor[at] << ',' << originalNativeColor[at+1] << ',' << originalNativeColor[at+2]
                            << " candidateRGB=" << color[at] << ',' << color[at+1] << ',' << color[at+2]
                            << " productionRGB=" << after.color[at] << ',' << after.color[at+1] << ',' << after.color[at+2]
                            << " locationOnlyFromGuardCandidate=1 originalNotRebased=1 diagnosticOnly=1 productionAccepted=0"
                            << std::setprecision(6) << LL_ENDL;
                    }
                }
            } catch(const std::bad_alloc&) { readable=false; candidateMeasured=false; }
            const bool exactControl=readable && retained && exactPlanes==511u;
            if(phase==0) negativeAccepted=exactControl;
            if(phase==2) restoreAccepted=exactControl;
            LL_INFOS("Firedodo") << "NativeWaterOriginalViewportFrame v1 frame=" << reference.frame
                << " extent=" << owner->width << ',' << owner->height << " phase=" << phase
                << " operation=" << operation << " hr=0x" << std::hex << hr << std::dec
                << " retired=" << retired << " retainedOriginalVSPSRootRasterTargets=" << retained
                << " readable=" << readable << " exactPlaneBits=" << exactPlanes << " exactControl=" << exactControl
                << " fixedWholePrimitiveTransform=" << active << " sceneExtentFromOriginalB0=1 originalConstantsUnchanged=1"
                << " vertexZWPreservedBySource=1 rasterDepthNotAssumed=1 clippedPrimitivesUnchangedBySource=1"
                << " noObserverShader=1 noNewRootParameters=1 diagnosticOnly=1 productionAccepted=0 no-replacement no-present" << LL_ENDL;
        }
        const bool geometryAdmitted=negativeAccepted && restoreAccepted && candidateMeasured && trace.exactDepth &&
            !trace.coverageAdded && !trace.coverageLost && !trace.outsideMaskChangedRGB;
        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterOriginalViewportSummary v1 frame=" << reference.frame
            << " negativeNinePlanesExact=" << negativeAccepted << " originalNinePlanesRestoreExact=" << restoreAccepted
            << " measured=" << candidateMeasured << " geometryAdmitted=" << geometryAdmitted
            << " exactDepth=" << trace.exactDepth << " changedDepth=" << trace.changedDepthPixels
            << " maximumNativeDepthDelta=" << trace.maximumNativeDepthDelta
            << " changedRGB=" << trace.changedRGBPixels << " outsideMaskChangedRGB=" << trace.outsideMaskChangedRGB
            << " newMismatches=" << trace.newMismatches << " recoveredMismatches=" << trace.recoveredMismatches
            << " coverageAdded=" << trace.coverageAdded << " coverageLost=" << trace.coverageLost
            << " baselineMaximum=" << trace.baseline.raw.maximumError << " candidateMaximum=" << trace.candidate.raw.maximumError
            << " baselineMismatches=" << trace.baseline.raw.mismatchedPixels << " candidateMismatches=" << trace.candidate.raw.mismatchedPixels
            << " exactDepthRequiredForGeometryAdmission=1 immutableOriginalBaseline=1 sameCaptureFixedMask=1"
            << " fullObserverGateNotWaived=1 guardInvariantMaskNotChanged=1 thresholdUnchanged=.002"
            << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
        if(!owner->submitted && !owner->uncertain) owner->guardCandidateReadbacks={};
        if(!restoreAccepted) return true;
    }
    const auto& worst=comparison.worst;
    LL_INFOS("Firedodo") << "NativeWaterErrorLocation v1 frame=" << reference.frame
        << " origin=bottom-left histogramMetric=max-absolute-RGB"
        << " binsUpperInclusive=.002,.01,.05,.1,.25,.5,infinity counts="
        << comparison.histogram[0] << ',' << comparison.histogram[1] << ','
        << comparison.histogram[2] << ',' << comparison.histogram[3] << ','
        << comparison.histogram[4] << ',' << comparison.histogram[5] << ','
        << comparison.histogram[6] << " interiorCounts="
        << comparison.interiorHistogram[0] << ',' << comparison.interiorHistogram[1] << ','
        << comparison.interiorHistogram[2] << ',' << comparison.interiorHistogram[3] << ','
        << comparison.interiorHistogram[4] << ',' << comparison.interiorHistogram[5] << ','
        << comparison.interiorHistogram[6] << " worst=" << worst.x << ',' << worst.y
        << " max=" << worst.maximumError << " interior=" << worst.interior
        << " nativeMissing=" << worst.nativeMissing
        << " beforeRgb=" << worst.before[0] << ',' << worst.before[1] << ',' << worst.before[2]
        << " productionRgb=" << worst.production[0] << ',' << worst.production[1] << ',' << worst.production[2]
        << " nativeRgb=" << worst.native[0] << ',' << worst.native[1] << ',' << worst.native[2]
        << " attribution=unclassified parityCertified=0" << LL_ENDL;
    // Locate the folded candidate's remaining maximum BEFORE selecting sparse
    // probes. Keep its color copy separate from all immutable baseline owners;
    // only the location may influence selection, never original-term admission.
    firedodo_native::WaterColorErrorPixel foldedWorstProbe;
    bool foldedLocationMeasured=false;
    float foldedLocationError=0;
    if(owner->terms && owner->waveSource.ready() && !owner->submitted && !owner->uncertain) {
        HRESULT hr=owner->renderer.record(owner->waveSource,owner->waveView,false,false,true,false,true);
        if(SUCCEEDED(hr)) hr=owner->foldedLocationReadback.create(reinterpret_cast<ID3D12Device*>(mD3D12Device),
            owner->renderer.output(0),owner->width,owner->height);
        if(SUCCEEDED(hr)) hr=owner->foldedLocationReadback.record(owner->renderer.readbackCommands(),owner->renderer.output(0));
        if(SUCCEEDED(hr)) { hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; } }
        owner->uncertain=owner->renderer.poisoned();
        if(SUCCEEDED(hr)) try {
            std::vector<float> candidateColor;
            firedodo_native::WaterColorComparison candidateComparison;
            foldedLocationMeasured=SUCCEEDED(owner->foldedLocationReadback.copyRgba32f(candidateColor,true)) &&
                firedodo_native::compareWaterColor(reference.color,after.color,candidateColor,
                    reference.width,reference.height,tolerance,candidateComparison) &&
                firedodo_native::rebaseWaterProbePoint(candidateComparison.worst,originalNativeColor,
                    reference.width,reference.height,foldedWorstProbe);
            if(foldedLocationMeasured) foldedLocationError=candidateComparison.worst.maximumError;
        } catch(const std::exception&) { foldedLocationMeasured=false; foldedWorstProbe={}; }
        LL_INFOS("Firedodo") << "NativeWaterFoldedLocation v1 frame=" << reference.frame
            << " measured=" << foldedLocationMeasured << " hr=0x" << std::hex << hr << std::dec
            << " pixel=" << foldedWorstProbe.x << ',' << foldedWorstProbe.y << " candidateError=" << foldedLocationError
            << " originalBaselineError=" << foldedWorstProbe.maximumError
            << " nativeBaselineRebound=1 separateRetainedOwner=1 extraGpuPass=1 candidateColorNotAdmission=1"
            << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    }
    unsigned termPoints=0,termInvalid=0,termReconstructionFailed=0;
    unsigned productionTermPoints=0,productionTermRejected=0;
    unsigned directFactorPoints=0,directFactorRejected=0;
    unsigned highlightPoints=0,highlightRejected=0;
    unsigned uvProbeRejected=0;
    struct WavePoint {
        U32 x=0,y=0; int region=0;
        firedodo_native::WaterWavePacket gl;
        firedodo_native::WaterSamplingPacket sampling;
        firedodo_native::WaterExplicitInputs explicitInputs;
        firedodo_native::WaterExplicitSamples explicitSamples;
        firedodo_native::WaterRefractionPacket refraction;
        firedodo_native::WaterDepthInputs depthInputs;
        firedodo_native::WaterDepthSamples depthSamples;
        unsigned depthFormat=0,depthWidth=0,depthHeight=0;
        bool depthControl=false;
        firedodo_native::WaterProjectionInputs projectionInputs;
        firedodo_native::WaterProjectionSamples projectionSamples;
        std::array<float,16> projectionMatrix;
        bool projectionControl=false;
        firedodo_native::WaterReconstructionObservation reconstruction;
        std::array<float,3> measuredColor{};
        std::array<float,3> measuredNativeColor{};
        firedodo_native::WaterRefractionPacket nativeRefraction{};
        bool nativeRefractionValid=false;
        firedodo_native::WaterWavePacket nativeWaves{};
        bool nativeWavesValid=false;
        firedodo_native::WaterSamplingPacket nativeSampling{};
        bool nativeSamplingValid=false;
        firedodo_native::WaterCoordinatePacket nativeCoordinates{};
        bool nativeCoordinatesValid=false;
        firedodo_native::WaterExplicitSamples nativeExplicitAtGL{};
        bool nativeExplicitValid=false;
        firedodo_native::WaterExplicitSamples glExplicitAtNative{},nativeExplicitAtNative{};
        bool reverseNormalValid=false;
        bool nativeLodLiteralReady=false;
        bool originalFragmentPairSame=false;
        firedodo_native::WaterFragmentOwnership originalFragmentOwner;
        float nativeLodSampleMaximum=0;
        firedodo_native::WaterShadowObservation shadow;
        float originalGLShadow=0;
        firedodo_native::WaterVertexTriangleObservation vertexTriangle;
        firedodo_native::WaterFragmentOwnership nativeOwnership;
        std::array<float,4> glReplayColor{};
        firedodo_native::WaterRawRasterObservation rawRaster;
        firedodo_native::WaterGLFragmentOwnershipObservation glOwnership;
        firedodo_native::WaterGLInterpolationObservation interpolation;
        std::array<float,3> rawNativeReference{};
        bool rawRasterAccepted=false;
        bool vertexWaveAccepted=false;
        firedodo_native::WaterReflectionObservation reflection;
        std::array<float,4> glReflectionTerm{},nativeReflectionTerm{};
    };
    std::vector<WavePoint> wavePoints;
    wavePoints.reserve(17);
    std::vector<std::pair<U32,U32>> termLocations;
    unsigned duplicateTermLocations=0,boundedTermLocations=0;
    const auto logTerms=[&](const firedodo_native::WaterColorErrorPixel& point,int region)
    {
        if(!owner->terms || !point.valid || point.nativeMissing) return;
        const auto location=std::make_pair(point.x,point.y);
        if(std::find(termLocations.begin(),termLocations.end(),location)!=termLocations.end()) {
            ++duplicateTermLocations; return;
        }
        if(termLocations.size()>=17) { ++boundedTermLocations; return; }
        termLocations.push_back(location);
        firedodo_native::WaterColorTerms terms;
        bool valid=SUCCEEDED(owner->termReadbacks[0].copyRgbaPixel(point.x,point.y,terms.refraction,true)) &&
            SUCCEEDED(owner->termReadbacks[1].copyRgbaPixel(point.x,point.y,terms.direct,true)) &&
            SUCCEEDED(owner->termReadbacks[2].copyRgbaPixel(point.x,point.y,terms.reflection,true)) && terms.valid();
        if(!valid) {
            ++termInvalid;
            LL_WARNS("Firedodo") << "NativeWaterErrorTerms v1 rejected frame=" << reference.frame
                << " region=" << region << " pixel=" << point.x << ',' << point.y
                << " reason=invalid-or-nonfinite-native-terms" << LL_ENDL;
            return;
        }
        ++termPoints;
        const auto preClamp=terms.preClamp(),reconstructed=terms.clamped();
        float error=0;
        for(unsigned channel=0;channel<3;++channel)
            error=std::max(error,std::abs(reconstructed[channel]-point.native[channel]));
        const auto precision=firedodo_native::waterColorPrecisionFromGL(reference.internalFormat);
        const float storageTolerance=precision==firedodo_native::WaterColorPrecision::UNorm8?.00197f:
            precision==firedodo_native::WaterColorPrecision::Float16?.0005f:.00001f;
        const bool reconstructionPass=error<=storageTolerance;
        termReconstructionFailed+=!reconstructionPass;
        LL_INFOS("Firedodo") << "NativeWaterErrorTerms v1 frame=" << reference.frame
            << " region=" << region << " pixel=" << point.x << ',' << point.y
            << " origin=bottom-left interior=" << point.interior << " measuredError=" << point.maximumError
            << " refractedRgb=" << terms.refraction[0] << ',' << terms.refraction[1] << ',' << terms.refraction[2]
            << " fade=" << terms.refraction[3]
            << " punctualRgb=" << terms.direct[0] << ',' << terms.direct[1] << ',' << terms.direct[2]
            << " fresnel=" << terms.direct[3]
            << " reflectedRgb=" << terms.reflection[0] << ',' << terms.reflection[1] << ',' << terms.reflection[2]
            << " radianceFactor=" << terms.reflection[3]
            << " composedPreClampRgb=" << preClamp[0] << ',' << preClamp[1] << ',' << preClamp[2]
            << " reconstructedRgb=" << reconstructed[0] << ',' << reconstructed[1] << ',' << reconstructed[2]
            << " reconstructionError=" << error << " storageTolerance=" << storageTolerance
            << " reconstructionPass=" << reconstructionPass
            << " observation=native-only attribution=unclassified parityCertified=0" << LL_ENDL;
        if(productionTerms)
        {
            firedodo_native::WaterProductionTermObservation production;
            firedodo_native::WaterTermPairError pair;
            bool observed=false;
            try { observed=productionTerms(point,region,production); }
            catch(const std::exception&) { production={}; }
            const bool matched=observed && reconstructionPass &&
                firedodo_native::compareWaterTermPair(production,terms,point.production,
                    storageTolerance,pair);
            if(!matched) {
                ++productionTermRejected;
                LL_WARNS("Firedodo") << "NativeWaterProductionTerms v1 rejected frame=" << reference.frame
                    << " region=" << region << " pixel=" << point.x << ',' << point.y
                    << " observed=" << observed
                    << " reason=invalid-or-color-inconsistent-replay parityCertified=0" << LL_ENDL;
                return;
            }
            ++productionTermPoints;
            if(firedodo_native::waterReflectionProbeSlot(region)>=0)
                LL_INFOS("Firedodo") << "NativeWaterReflectionGLAdmission v2 frame=" << reference.frame
                << " region=" << region << " pixel=" << point.x << ',' << point.y << " complete=" << production.reflection.valid()
                << " exactColor=" << (production.reflection.color==production.color)
                << " exactTerm=" << (production.reflection.packet[4]==production.terms.reflection)
                << " unavailableIsNotAgreement=1" << LL_ENDL;
            LL_INFOS("Firedodo") << "NativeWaterProductionTerms v1 frame=" << reference.frame
                << " region=" << region << " pixel=" << point.x << ',' << point.y
                << " origin=bottom-left replayColorError=" << pair.replayColor
                << " compositionError=" << pair.productionComposition
                << " storageTolerance=" << storageTolerance
                << " glRefraction=" << production.terms.refraction[0] << ','
                << production.terms.refraction[1] << ',' << production.terms.refraction[2]
                << " glDirect=" << production.terms.direct[0] << ','
                << production.terms.direct[1] << ',' << production.terms.direct[2]
                << " glReflection=" << production.terms.reflection[0] << ','
                << production.terms.reflection[1] << ',' << production.terms.reflection[2]
                << " glFresnel=" << production.terms.direct[3]
                << " glFade=" << production.terms.refraction[3]
                << " glRadianceFactor=" << production.terms.reflection[3]
                << " nativeMinusGLRefraction=" << pair.refraction[0] << ',' << pair.refraction[1] << ',' << pair.refraction[2]
                << " nativeMinusGLDirect=" << pair.direct[0] << ',' << pair.direct[1] << ',' << pair.direct[2]
                << " nativeMinusGLReflection=" << pair.reflection[0] << ',' << pair.reflection[1] << ',' << pair.reflection[2]
                << " nativeMinusGLFresnel=" << pair.fresnel << " nativeMinusGLFade=" << pair.fade
                << " nativeMinusGLRadianceFactor=" << pair.radianceFactor
                << " observation=same-frame-production-shader-private-replay"
                << " attribution=unclassified parityCertified=0 no-replacement no-present" << LL_ENDL;
            // Refraction UV evidence must not disappear just because a separate
            // direct-light factorization is rejected at the same pixel. Original
            // replay color congruence remains mandatory; light gates below stay strict.
            const auto uvAdmission=firedodo_native::waterUvProbeAdmission(matched,production,wavePoints.size());
            if(uvAdmission==firedodo_native::WaterUvProbeAdmission::Ready) {
                wavePoints.push_back({point.x,point.y,region,production.waves,production.sampling,
                    production.explicitInputs,production.explicitSamples,production.refraction,
                    production.depthInputs,production.depthSamples,production.depthFormat,
                    production.depthWidth,production.depthHeight,production.depthControl,
                    production.projectionInputs,production.projectionSamples,production.projectionMatrix,production.projectionControl,
                    production.reconstruction,point.production,point.native});
                wavePoints.back().shadow=production.shadow;
                wavePoints.back().vertexTriangle=production.vertexTriangle;
                wavePoints.back().glReplayColor=production.color;
                wavePoints.back().rawRaster=production.rawRaster;
                wavePoints.back().glOwnership=production.glOwnership;
                wavePoints.back().interpolation=production.interpolation;
                wavePoints.back().reflection=production.reflection;
                wavePoints.back().glReflectionTerm=production.terms.reflection;
                wavePoints.back().nativeReflectionTerm=terms.reflection;
                wavePoints.back().originalGLShadow=production.directFactors[3];
                LL_INFOS("Firedodo") << "NativeWaterUvProbeAdmission v1 frame=" << reference.frame
                    << " region=" << region << " pixel=" << point.x << ',' << point.y
                    << " accepted=1 colorReplayMatched=1 lightGateIndependent=1 bound=17"
                    << " parityCertified=0 no-replacement no-present" << LL_ENDL;
            } else {
                ++uvProbeRejected;
                LL_WARNS("Firedodo") << "NativeWaterUvProbeAdmission v1 rejected frame=" << reference.frame
                    << " region=" << region << " pixel=" << point.x << ',' << point.y
                    << " reasonCode=" << static_cast<unsigned>(uvAdmission)
                    << " reasonCodes=0-ready-1-replay-2-waves-3-refraction-4-capacity"
                    << " unsupportedIsNotAgreement=1 parityCertified=0" << LL_ENDL;
            }
            std::array<float,4> nativeFactors{};
            firedodo_native::WaterDirectFactorError factors;
            const bool factorMatched=SUCCEEDED(owner->termReadbacks[3].copyRgbaPixel(
                point.x,point.y,nativeFactors,true)) &&
                firedodo_native::compareWaterDirectFactors(production,terms,nativeFactors,factors);
            if(!factorMatched) {
                ++directFactorRejected;
                LL_WARNS("Firedodo") << "NativeWaterDirectFactors v1 rejected frame=" << reference.frame
                    << " region=" << region << " pixel=" << point.x << ',' << point.y
                    << " reason=invalid-or-direct-inconsistent-factors parityCertified=0" << LL_ENDL;
            } else {
                ++directFactorPoints;
                LL_INFOS("Firedodo") << "NativeWaterDirectFactors v1 frame=" << reference.frame
                    << " region=" << region << " pixel=" << point.x << ',' << point.y
                    << " origin=bottom-left"
                    << " glUnshadowed=" << production.directFactors[0] << ','
                    << production.directFactors[1] << ',' << production.directFactors[2]
                    << " nativeUnshadowed=" << nativeFactors[0] << ',' << nativeFactors[1] << ',' << nativeFactors[2]
                    << " glShadow=" << production.directFactors[3] << " nativeShadow=" << nativeFactors[3]
                    << " nativeMinusGLShadow=" << factors.shadow
                    << " nativeMinusGLUnshadowed=" << factors.unshadowed[0] << ','
                    << factors.unshadowed[1] << ',' << factors.unshadowed[2]
                    << " lightDeltaAtGLShadow=" << factors.lightContribution[0] << ','
                    << factors.lightContribution[1] << ',' << factors.lightContribution[2]
                    << " shadowDeltaAtNativeLight=" << factors.shadowContribution[0] << ','
                    << factors.shadowContribution[1] << ',' << factors.shadowContribution[2]
                    << " glDirectReconstructionError=" << factors.productionReconstruction
                    << " nativeDirectReconstructionError=" << factors.nativeReconstruction
                    << " observation=same-frame-factorized-direct-light attribution=unclassified"
                    << " parityCertified=0 no-replacement no-present" << LL_ENDL;
                std::array<float,4> nativeHighlight{};
                firedodo_native::WaterHighlightError highlight;
                const bool highlightMatched=SUCCEEDED(owner->termReadbacks[4].copyRgbaPixel(
                    point.x,point.y,nativeHighlight,true)) &&
                    firedodo_native::compareWaterHighlight(production,nativeHighlight,nativeFactors,highlight);
                if(!highlightMatched) {
                    ++highlightRejected;
                    LL_WARNS("Firedodo") << "NativeWaterHighlightInputs v1 rejected frame=" << reference.frame
                        << " region=" << region << " pixel=" << point.x << ',' << point.y
                        << " reason=invalid-normal-brdf-or-atmosphere-reconstruction parityCertified=0" << LL_ENDL;
                } else {
                    ++highlightPoints;
                    LL_INFOS("Firedodo") << "NativeWaterHighlightInputs v1 frame=" << reference.frame
                        << " region=" << region << " pixel=" << point.x << ',' << point.y << " origin=bottom-left"
                        << " glDirectNormal=" << production.highlight[0] << ',' << production.highlight[1]
                        << ',' << production.highlight[2]
                        << " nativeDirectNormal=" << nativeHighlight[0] << ',' << nativeHighlight[1] << ',' << nativeHighlight[2]
                        << " nativeMinusGLNormal=" << highlight.normal[0] << ',' << highlight.normal[1] << ',' << highlight.normal[2]
                        << " glBarePunctualRed=" << production.highlight[3]
                        << " nativeBarePunctualRed=" << nativeHighlight[3] << " nativeMinusGLBareRed=" << highlight.bareRed
                        << " glSunlitTimesAtten=" << production.atmosphere[0] << ',' << production.atmosphere[1]
                        << ',' << production.atmosphere[2] << " glAuthoredRoughness=" << production.atmosphere[3]
                        << " nativeAtmosphereRedInferred=" << highlight.nativeAtmosphereRed
                        << " nativeAtmosphereRedKnown=" << highlight.nativeAtmosphereRedKnown
                        << " nativeMinusGLAtmosphereRedInferred=" << highlight.atmosphereRedDelta
                        << " glUnshadowedRedReconstructionError=" << highlight.productionReconstruction
                        << " observation=actual-direct-normal-and-pre-atmosphere-clamped-brdf"
                        << " nativeAtmosphere=derived-quotient-not-independent-observation"
                        << " attribution=unclassified parityCertified=0 no-replacement no-present" << LL_ENDL;
                }
            }
        }
    };
    logTerms(worst,-1);
    if(guardResidualSelected) logTerms(guardResidualProbe,-2);
    else if(foldedLocationMeasured) logTerms(foldedWorstProbe,-2);
    for(unsigned row=0;row<comparison.rows;++row) for(unsigned column=0;column<comparison.columns;++column)
    {
        const auto& region=comparison.regions[row*comparison.columns+column];
        const auto& point=region.worst;
        const auto ceilDivision=[](std::uint32_t value,unsigned divisor) {
            return (value+divisor-1)/divisor; };
        LL_INFOS("Firedodo") << "NativeWaterErrorRegion v1 frame=" << reference.frame
            << " column=" << column << " rowFromBottom=" << row
            << " boundsHalfOpen=" << ceilDivision(reference.width*column,comparison.columns) << ','
            << ceilDivision(reference.height*row,comparison.rows) << ','
            << ceilDivision(reference.width*(column+1),comparison.columns) << ','
            << ceilDivision(reference.height*(row+1),comparison.rows)
            << " changed=" << region.raw.samples << " mismatched=" << region.raw.mismatchedPixels
            << " nativeMissing=" << region.nativeMissingPixels << " mean=" << region.raw.meanAbsoluteError
            << " max=" << region.raw.maximumError << " interiorChanged=" << region.interiorRaw.samples
            << " interiorMismatched=" << region.interiorRaw.mismatchedPixels
            << " interiorMean=" << region.interiorRaw.meanAbsoluteError
            << " interiorMax=" << region.interiorRaw.maximumError
            << " nativeBrighter=" << region.nativeBrighterPixels << " nativeDarker=" << region.nativeDarkerPixels
            << " signedMeanNativeMinusProduction=" << region.signedMeanDelta[0] << ','
            << region.signedMeanDelta[1] << ',' << region.signedMeanDelta[2]
            << " worstValid=" << point.valid << " worst=" << point.x << ',' << point.y
            << " worstInterior=" << point.interior << " worstNativeMissing=" << point.nativeMissing
            << " beforeRgb=" << point.before[0] << ',' << point.before[1] << ',' << point.before[2]
            << " productionRgb=" << point.production[0] << ',' << point.production[1] << ',' << point.production[2]
            << " nativeRgb=" << point.native[0] << ',' << point.native[1] << ',' << point.native[2]
            << LL_ENDL;
        logTerms(point,static_cast<int>(row*comparison.columns+column));
    }
    LL_INFOS("Firedodo") << "NativeWaterErrorTermsSummary v1 frame=" << reference.frame
        << " enabled=" << owner->terms << " points=" << termPoints << " invalid=" << termInvalid
        << " reconstructionFailed=" << termReconstructionFailed
        << " observation=native-only attribution=unclassified parityCertified=0" << LL_ENDL;
    LL_INFOS("Firedodo") << "NativeWaterProductionTermsSummary v1 frame=" << reference.frame
        << " enabled=" << static_cast<bool>(productionTerms) << " points=" << productionTermPoints
        << " rejected=" << productionTermRejected
        << " observation=same-frame-production-shader-private-replay parityCertified=0" << LL_ENDL;
    LL_INFOS("Firedodo") << "NativeWaterDirectFactorsSummary v1 frame=" << reference.frame
        << " enabled=" << static_cast<bool>(productionTerms) << " points=" << directFactorPoints
        << " rejected=" << directFactorRejected << " parityCertified=0" << LL_ENDL;
    LL_INFOS("Firedodo") << "NativeWaterHighlightInputsSummary v1 frame=" << reference.frame
        << " enabled=" << static_cast<bool>(productionTerms) << " points=" << highlightPoints
        << " rejected=" << highlightRejected << " parityCertified=0" << LL_ENDL;
    LL_INFOS("Firedodo") << "NativeWaterUvProbeAdmissionSummary v1 frame=" << reference.frame
        << " expected=" << productionTermPoints << " queued=" << wavePoints.size()
        << " rejected=" << uvProbeRejected << " worstFirst=1 lightGateIndependent=1 bound=17"
        << " colorReplayRejections=" << productionTermRejected
        << " foldedWorstPrioritySecond=" << (foldedLocationMeasured && !guardResidualSelected)
        << " admittedGuardResidualPrioritySecond=" << guardResidualSelected
        << " residualSourceIsLocationOnly=1 originalTermGatesUnchanged=1"
        << " duplicateLocationsSkipped=" << duplicateTermLocations
        << " boundedLocationsSkipped=" << boundedTermLocations << " skippedIsNotAgreement=1 parityCertified=0" << LL_ENDL;
    const auto& coverage=comparison.coverage;
    LL_INFOS("Firedodo") << "NativeWaterCoverage v1 frame=" << reference.frame
        << " origin=bottom-left nativeCovered=" << coverage.nativePixels
        << " nativeCoveredUnchangedRgb=" << coverage.nativeUnchangedPixels
        << " missing=" << comparison.nativeMissingPixels
        << " missingInterior=" << coverage.missingInteriorPixels
        << " missingViewportBorder=" << coverage.missingViewportBorderPixels
        << " missingBoundsValid=" << (comparison.nativeMissingPixels!=0)
        << " missingBoundsHalfOpen=" << coverage.minX << ',' << coverage.minY << ','
        << coverage.maxX << ',' << coverage.maxY << " missingRows=" << coverage.missingRows
        << " maximumMissingRow=" << coverage.maximumMissingRow
        << " maximumMissingInRow=" << coverage.maximumMissingInRow
        << " nearestNativeChebyshev1,2,notWithin2=" << coverage.missingNeighborCounts[0] << ','
        << coverage.missingNeighborCounts[1] << ',' << coverage.missingNeighborCounts[2]
        << " unchangedRgbIsNotExtraGeometry=1 attribution=unclassified parityCertified=0" << LL_ENDL;
    for(unsigned index=0;index<comparison.regions.size();++index)
    {
        const auto& neighborhood=comparison.regions[index].worstMissing;
        const auto& point=neighborhood.pixel;
        if(!point.valid) continue;
        LL_INFOS("Firedodo") << "NativeWaterCoveragePoint v1 frame=" << reference.frame
            << " region=" << index << " pixel=" << point.x << ',' << point.y
            << " origin=bottom-left interior=" << point.interior
            << " productionMinusBefore=" << point.production[0]-point.before[0] << ','
            << point.production[1]-point.before[1] << ',' << point.production[2]-point.before[2]
            << " nativeRgb=" << point.native[0] << ',' << point.native[1] << ',' << point.native[2]
            << " neighborhood=5x5,bottom-row-first,bit=(dy+2)*5+dx+2 validMask=0x" << std::hex
            << neighborhood.validMask << " changedRgbMask=0x" << neighborhood.changedMask
            << " nativeCoverageMask=0x" << neighborhood.nativeMask << std::dec
            << " nearestNativeDistance=" << neighborhood.nearestDistance
            << " nearestNativeOffset=" << neighborhood.nearestDx << ',' << neighborhood.nearestDy
            << " attribution=unclassified parityCertified=0" << LL_ENDL;
    }
    // All original output/readbacks have been reviewed before reusing the five
    // private term targets. The captured source/view and sparse readback remain
    // owned through the same renderer's fence, including timeout/failure paths.
    unsigned waveAccepted=0,waveRejected=0;
    bool wavePass=false;
    if(!wavePoints.empty() && owner->waveSource.ready()) {
        HRESULT hr=owner->waveReadback.create(reinterpret_cast<ID3D12Device*>(mD3D12Device),
            static_cast<unsigned>(wavePoints.size()));
        if(SUCCEEDED(hr)) hr=owner->renderer.record(owner->waveSource,owner->waveView,true);
        for(unsigned point=0;SUCCEEDED(hr) && point<wavePoints.size();++point)
            for(unsigned plane=0;SUCCEEDED(hr) && plane<5;++plane)
                hr=owner->waveReadback.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                    point,plane,wavePoints[point].x,wavePoints[point].y);
        if(SUCCEEDED(hr)) {
            hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; }
        }
        owner->uncertain=owner->renderer.poisoned();
        wavePass=SUCCEEDED(hr);
        if(!wavePass) LL_WARNS("Firedodo") << "NativeWaterWaveInputs v1 pass failed frame=" << reference.frame
            << " hr=0x" << std::hex << hr << std::dec << " no-replacement no-present" << LL_ENDL;
        if(wavePass) for(unsigned point=0;point<wavePoints.size();++point) {
            firedodo_native::WaterWavePacket native{};
            bool valid=true;
            for(unsigned plane=0;plane<5;++plane)
                valid=valid && SUCCEEDED(owner->waveReadback.copy(point,plane,native[plane]));
            const auto& probePoint=wavePoints[point];
            firedodo_native::WaterWaveError error;
            valid=valid && firedodo_native::compareWaterWaves(probePoint.gl,native,error);
            if(!valid) { ++waveRejected; continue; }
            wavePoints[point].nativeWaves=native;
            wavePoints[point].nativeWavesValid=true;
            ++waveAccepted;
            const auto& gl=probePoint.gl;
            for(unsigned plane=0;plane<5;++plane)
                LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterWavePacket v1 frame=" << reference.frame
                    << " region=" << probePoint.region << " pixel=" << probePoint.x << ',' << probePoint.y
                    << " plane=" << plane << " gl=" << gl[plane][0] << ',' << gl[plane][1] << ',' << gl[plane][2] << ',' << gl[plane][3]
                    << " native=" << native[plane][0] << ',' << native[plane][1] << ',' << native[plane][2] << ',' << native[plane][3]
                    << " layout=waveUV01,waveUV2-viewXY,wave1-viewZ,wave2-vdu,wave3-distance"
                    << " separateInstrumentedPass=1 parityCertified=0" << std::setprecision(6) << LL_ENDL;
            LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterWaveInputs v1 frame=" << reference.frame
                << " region=" << probePoint.region << " pixel=" << probePoint.x << ',' << probePoint.y
                << " origin=bottom-left glUV=" << gl[0][0] << ',' << gl[0][1] << ',' << gl[0][2]
                << ',' << gl[0][3] << ',' << gl[1][0] << ',' << gl[1][1]
                << " nativeUV=" << native[0][0] << ',' << native[0][1] << ',' << native[0][2]
                << ',' << native[0][3] << ',' << native[1][0] << ',' << native[1][1]
                << " nativeMinusGLUV=" << error.uv[0] << ',' << error.uv[1] << ',' << error.uv[2]
                << ',' << error.uv[3] << ',' << error.uv[4] << ',' << error.uv[5]
                << " glView=" << gl[1][2] << ',' << gl[1][3] << ',' << gl[2][3]
                << " nativeMinusGLView=" << error.view[0] << ',' << error.view[1] << ',' << error.view[2]
                << " glVdu=" << gl[3][3] << " nativeMinusGLVdu=" << error.vdu
                << " glDistance=" << gl[4][3] << " nativeMinusGLDistance=" << error.distance
                << " nativeMinusGLWave1=" << error.waves[0] << ',' << error.waves[1] << ',' << error.waves[2]
                << " nativeMinusGLWave2=" << error.waves[3] << ',' << error.waves[4] << ',' << error.waves[5]
                << " nativeMinusGLWave3=" << error.waves[6] << ',' << error.waves[7] << ',' << error.waves[8]
                << " observation=same-source-view-separate-retired-wave-pass"
                << " attribution=unclassified parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
            const auto& textures=owner->waveSource.normalTextures();
            for(unsigned wave=0;wave<3;++wave) {
                const std::array<float,2> glUV=wave==0?std::array<float,2>{gl[0][0],gl[0][1]}:
                    (wave==1?std::array<float,2>{gl[0][2],gl[0][3]}:std::array<float,2>{gl[1][0],gl[1][1]});
                const std::array<float,2> nativeUV=wave==0?std::array<float,2>{native[0][0],native[0][1]}:
                    (wave==1?std::array<float,2>{native[0][2],native[0][3]}:std::array<float,2>{native[1][0],native[1][1]});
                firedodo_native::WaterPointSample glSample,nativeSample;
                const bool supported=!textures.empty() && owner->waveSource.parameters().blendFactor==0 &&
                    firedodo_native::sampleWaterPoint(textures[0],glUV,glSample) &&
                    firedodo_native::sampleWaterPoint(textures[0],nativeUV,nativeSample);
                float glError=0,nativeError=0;
                if(supported) for(unsigned c=0;c<3;++c) {
                    glError=std::max(glError,std::abs(gl[wave+2][c]-glSample.wave[c]));
                    nativeError=std::max(nativeError,std::abs(native[wave+2][c]-nativeSample.wave[c]));
                }
                LL_INFOS("Firedodo") << "NativeWaterPointSampleControl v1 frame=" << reference.frame
                    << " region=" << probePoint.region << " wave=" << wave << " supported=" << supported
                    << " textureFilter=" << (textures.empty()?-1:static_cast<int>(textures[0].filter))
                    << " capturedMips=" << (textures.empty()?0:textures[0].mips.size())
                    << " blend=" << owner->waveSource.parameters().blendFactor
                    << " glTexel=" << glSample.texel[0] << ',' << glSample.texel[1]
                    << " nativeTexel=" << nativeSample.texel[0] << ',' << nativeSample.texel[1]
                    << " glBoundaryDistance=" << glSample.boundaryDistance
                    << " nativeBoundaryDistance=" << nativeSample.boundaryDistance
                    << " glSampleError=" << glError << " nativeSampleError=" << nativeError
                    << " control=owned-point-base-mip-at-exported-uv-zero-blend"
                    << " edgeNearIsAmbiguous=1 unsupportedIsNotAgreement=1 parityCertified=0" << LL_ENDL;
            }
        }
    }
    LL_INFOS("Firedodo") << "NativeWaterWaveInputsSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " queued=" << wavePoints.size()
        << " pass=" << wavePass << " points=" << waveAccepted << " rejected=" << waveRejected
        << " sparseReadback=1 reusedFiveTargets=1 parityCertified=0" << LL_ENDL;
    // Query/derivative measurement is a separate retired pass, so the wave
    // packets above and all primary comparisons remain intact. No full-image
    // readback or additional render target is allocated.
    unsigned samplingAccepted=0,samplingRejected=0;
    bool samplingPass=false;
    if(wavePass && !owner->submitted && !owner->uncertain) {
        HRESULT hr=owner->samplingReadback.create(reinterpret_cast<ID3D12Device*>(mD3D12Device),
            static_cast<unsigned>(wavePoints.size()));
        if(SUCCEEDED(hr)) hr=owner->renderer.record(owner->waveSource,owner->waveView,false,true);
        for(unsigned point=0;SUCCEEDED(hr) && point<wavePoints.size();++point)
            for(unsigned plane=0;SUCCEEDED(hr) && plane<5;++plane)
                hr=owner->samplingReadback.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                    point,plane,wavePoints[point].x,wavePoints[point].y);
        if(SUCCEEDED(hr)) {
            hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; }
        }
        owner->uncertain=owner->renderer.poisoned(); samplingPass=SUCCEEDED(hr);
        if(!samplingPass) LL_WARNS("Firedodo") << "NativeWaterSamplingInputs v1 pass failed frame="
            << reference.frame << " hr=0x" << std::hex << hr << std::dec
            << " no-replacement no-present" << LL_ENDL;
        if(samplingPass) for(unsigned point=0;point<wavePoints.size();++point) {
            firedodo_native::WaterSamplingPacket native{};
            bool valid=true;
            for(unsigned plane=0;plane<5;++plane)
                valid=valid && SUCCEEDED(owner->samplingReadback.copy(point,plane,native[plane]));
            const auto& probePoint=wavePoints[point]; const auto& gl=probePoint.sampling;
            firedodo_native::WaterSamplingError error;
            valid=valid && firedodo_native::compareWaterSampling(gl,native,error);
            if(!valid) { ++samplingRejected;
                LL_WARNS("Firedodo") << "NativeWaterSamplingInputs v1 rejected frame=" << reference.frame
                    << " region=" << probePoint.region << " finiteGL="
                    << firedodo_native::validWaterSamplingPacket(gl) << " finiteNative="
                    << firedodo_native::validWaterSamplingPacket(native)
                    << " undefinedOrNonfiniteQueryIsNotAgreement=1" << LL_ENDL;
                continue; }
            ++samplingAccepted;
            wavePoints[point].nativeSampling=native;
            wavePoints[point].nativeSamplingValid=true;
            for(unsigned wave=0;wave<3;++wave) {
                const unsigned plane=3+wave/2,offset=(wave%2)*2;
                LL_INFOS("Firedodo") << "NativeWaterSamplingInputs v1 frame=" << reference.frame
                    << " region=" << probePoint.region << " pixel=" << probePoint.x << ',' << probePoint.y
                    << " wave=" << wave << " normalTexture=0 derivativeOrigin=bottom-left"
                    << " glDxDy=" << gl[wave][0] << ',' << gl[wave][1] << ',' << gl[wave][2] << ',' << gl[wave][3]
                    << " nativeMinusGLDxDy=" << error.derivatives[wave*4] << ',' << error.derivatives[wave*4+1]
                    << ',' << error.derivatives[wave*4+2] << ',' << error.derivatives[wave*4+3]
                    << " glQueryXY=" << gl[plane][offset] << ',' << gl[plane][offset+1]
                    << " nativeQueryClampedUnclamped=" << native[plane][offset] << ',' << native[plane][offset+1]
                    << " nativeMinusGLQuery=" << error.queries[wave*2] << ',' << error.queries[wave*2+1]
                    << " queryIsNotExactFootprint=1 observation=same-source-view-separate-retired-sampling-pass"
                    << " attribution=unclassified parityCertified=0 no-replacement no-present" << LL_ENDL;
            }
        }
    }
    LL_INFOS("Firedodo") << "NativeWaterSamplingInputsSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " pass=" << samplingPass
        << " points=" << samplingAccepted << " rejected=" << samplingRejected
        << " normalTexture=0 sparseReadback=1 reusedFiveTargets=1 parityCertified=0" << LL_ENDL;
    unsigned explicitAccepted=0,explicitRejected=0;
    bool explicitPass=false;
    if(samplingPass && !owner->submitted && !owner->uncertain) {
        std::vector<firedodo_native::WaterExplicitInputs> inputs;
        std::vector<unsigned> pointIndices;
        for(unsigned point=0;point<wavePoints.size();++point) {
            const auto& probe=wavePoints[point];
            if(!firedodo_native::validWaterExplicitPacket(probe.explicitInputs) ||
               !firedodo_native::validWaterExplicitPacket(probe.explicitSamples)) {
                ++explicitRejected;
                LL_WARNS("Firedodo") << "NativeWaterExplicitSample v1 rejected frame=" << reference.frame
                    << " region=" << probe.region << " stage=gl-input-or-result"
                    << " unsupportedIsNotAgreement=1" << LL_ENDL;
                continue;
            }
            inputs.push_back(probe.explicitInputs); pointIndices.push_back(point);
        }
        HRESULT hr=inputs.empty()?E_INVALIDARG:owner->renderer.recordExplicitNormal(inputs);
        if(SUCCEEDED(hr)) {
            hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; }
        }
        owner->uncertain=owner->renderer.poisoned(); explicitPass=SUCCEEDED(hr);
        if(!explicitPass) LL_WARNS("Firedodo") << "NativeWaterExplicitSample v1 pass failed frame="
            << reference.frame << " hr=0x" << std::hex << hr << std::dec << " no-replacement no-present" << LL_ENDL;
        if(explicitPass) for(unsigned point=0;point<pointIndices.size();++point) {
            const auto& probe=wavePoints[pointIndices[point]];
            firedodo_native::WaterExplicitSamples native{};
            std::array<std::array<float,3>,3> delta{};
            if(FAILED(owner->renderer.copyExplicitNormal(point,native)) ||
               !firedodo_native::compareWaterExplicitSamples(probe.explicitSamples,native,delta)) {
                ++explicitRejected;
                LL_WARNS("Firedodo") << "NativeWaterExplicitSample v1 rejected frame=" << reference.frame
                    << " region=" << probe.region << " stage=native-result finiteCoverageRequired=1" << LL_ENDL;
                continue;
            }
            ++explicitAccepted;
            wavePoints[pointIndices[point]].nativeExplicitAtGL=native;
            wavePoints[pointIndices[point]].nativeExplicitValid=true;
            for(unsigned wave=0;wave<3;++wave) {
                const auto& control=probe.explicitInputs[wave]; const auto& gl=probe.explicitSamples[wave];
                LL_INFOS("Firedodo") << "NativeWaterExplicitSample v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                    << " wave=" << wave << " normalTexture=0 sharedUV=" << control[0] << ',' << control[1]
                    << " sharedRequestedLod=" << control[2] << " lodSource=gl-query-y"
                    << " glDecoded=" << gl[0] << ',' << gl[1] << ',' << gl[2]
                    << " nativeDecoded=" << native[wave][0] << ',' << native[wave][1] << ',' << native[wave][2]
                    << " nativeMinusGL=" << delta[wave][0] << ',' << delta[wave][1] << ',' << delta[wave][2]
                    << " glExplicitMinusImplicit=" << gl[0]-probe.gl[wave+2][0] << ','
                    << gl[1]-probe.gl[wave+2][1] << ',' << gl[2]-probe.gl[wave+2][2]
                    << " implicitComparisonValid=" << (owner->waveSource.parameters().blendFactor==0)
                    << " control=literal-float32-uv-lod-textureLod-SampleLevel"
                    << " implicitFootprintNotReproduced=1 attribution=unclassified parityCertified=0"
                    << " no-replacement no-present" << LL_ENDL;
            }
        }
    }
    LL_INFOS("Firedodo") << "NativeWaterExplicitSampleSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " pass=" << explicitPass << " points=" << explicitAccepted
        << " rejected=" << explicitRejected << " normalTexture=0 targetExtent=3x17"
        << " existingNormalResources=1 parityCertified=0" << LL_ENDL;
    unsigned refractionAccepted=0,refractionRejected=0,guardMismatches=0,uvTraceAccepted=0,uvTraceRejected=0;
    bool refractionPass=false;
    if(explicitPass && !owner->submitted && !owner->uncertain) {
        HRESULT hr=owner->refractionReadback.create(reinterpret_cast<ID3D12Device*>(mD3D12Device),
            static_cast<unsigned>(wavePoints.size()));
        if(SUCCEEDED(hr)) hr=owner->renderer.record(owner->waveSource,owner->waveView,false,false,true);
        for(unsigned point=0;SUCCEEDED(hr) && point<wavePoints.size();++point)
            for(unsigned plane=0;SUCCEEDED(hr) && plane<5;++plane)
                hr=owner->refractionReadback.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                    point,plane,wavePoints[point].x,wavePoints[point].y);
        if(SUCCEEDED(hr)) {
            hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; }
        }
        owner->uncertain=owner->renderer.poisoned(); refractionPass=SUCCEEDED(hr);
        if(!refractionPass) LL_WARNS("Firedodo") << "NativeWaterRefractionInputs v1 pass failed frame="
            << reference.frame << " hr=0x" << std::hex << hr << std::dec << " no-replacement no-present" << LL_ENDL;
        if(refractionPass) for(unsigned point=0;point<wavePoints.size();++point) {
            firedodo_native::WaterRefractionPacket native{};
            bool valid=true;
            for(unsigned plane=0;plane<5;++plane)
                valid=valid && SUCCEEDED(owner->refractionReadback.copy(point,plane,native[plane]));
            const auto& probe=wavePoints[point]; const auto& gl=probe.refraction;
            firedodo_native::WaterRefractionError error;
            if(!valid || !firedodo_native::compareWaterRefraction(gl,native,error)) {
                ++refractionRejected;
                LL_WARNS("Firedodo") << "NativeWaterRefractionInputs v1 rejected frame=" << reference.frame
                    << " region=" << probe.region << " validGL=" << firedodo_native::validWaterRefractionPacket(gl)
                    << " validNative=" << firedodo_native::validWaterRefractionPacket(native)
                    << " undefinedIsNotAgreement=1" << LL_ENDL;
                continue;
            }
            wavePoints[point].nativeRefraction=native;
            wavePoints[point].nativeRefractionValid=true;
            ++refractionAccepted; guardMismatches+=error.guardMismatch;
            firedodo_native::WaterUvTrace uvTrace;
            if(probe.nativeWavesValid && firedodo_native::makeWaterUvTrace(probe.gl,probe.nativeWaves,
                gl,native,owner->width,owner->height,uvTrace)) {
                ++uvTraceAccepted;
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterUvTrace v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                    << " referenceDeltaTexels=" << uvTrace.referenceDeltaTexels[0] << ',' << uvTrace.referenceDeltaTexels[1]
                    << " clampedWarpDeltaTexels=" << uvTrace.clampedWarpDeltaTexels[0] << ',' << uvTrace.clampedWarpDeltaTexels[1]
                    << " clampedOffsetDeltaTexels=" << uvTrace.clampedOffsetDeltaTexels[0] << ',' << uvTrace.clampedOffsetDeltaTexels[1]
                    << " fadeWarpDeltaTexels=" << uvTrace.fadeWarpDeltaTexels[0] << ',' << uvTrace.fadeWarpDeltaTexels[1]
                    << " fadeOffsetDeltaTexels=" << uvTrace.fadeOffsetDeltaTexels[0] << ',' << uvTrace.fadeOffsetDeltaTexels[1]
                    << " guardedFinalDeltaTexels=" << uvTrace.finalDeltaTexels[0] << ',' << uvTrace.finalDeltaTexels[1]
                    << " weightedWaveDeltaDouble=" << uvTrace.blendedWaveDelta[0] << ',' << uvTrace.blendedWaveDelta[1] << ',' << uvTrace.blendedWaveDelta[2]
                    << " distanceDelta=" << uvTrace.distanceDelta << " fadeDelta=" << uvTrace.fadeDelta
                    << " guardMismatch=" << uvTrace.guardMismatch
                    << " observation=double-decomposition-of-exported-float32-packets"
                    << " offsetIncludesArithmetic=1 weightedWaveIsNotShaderRoundedRaw=1"
                    << " instrumentedPacketsMayPerturbArithmetic=1 parityCertified=0 no-replacement no-present"
                    << std::setprecision(6) << LL_ENDL;
            } else {
                ++uvTraceRejected;
                LL_WARNS("Firedodo") << "NativeWaterUvTrace v1 rejected frame=" << reference.frame
                    << " region=" << probe.region << " nativeWavesValid=" << probe.nativeWavesValid
                    << " unsupportedIsNotAgreement=1 parityCertified=0" << LL_ENDL;
            }
            // Keep all literal inputs/results, not just rounded deltas. Marker is
            // the observed branch; the margin is derived from exported scalars.
            for(unsigned plane=0;plane<5;++plane)
                LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterRefractionInputs v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                    << " origin=bottom-left plane=" << plane
                    << " gl=" << gl[plane][0] << ',' << gl[plane][1] << ',' << gl[plane][2] << ',' << gl[plane][3]
                    << " native=" << native[plane][0] << ',' << native[plane][1] << ',' << native[plane][2] << ',' << native[plane][3]
                    << " nativeMinusGL=" << error.delta[plane][0] << ',' << error.delta[plane][1] << ','
                    << error.delta[plane][2] << ',' << error.delta[plane][3]
                    << " guardMismatch=" << error.guardMismatch
                    << " glDerivedGuardMargin=" << gl[3][0]-(gl[2][3]-.05f)
                    << " nativeDerivedGuardMargin=" << native[3][0]-(native[2][3]-.05f)
                    << " layout=referenceUV-clampedWarp,fadeWarp-finalUV,referenceDepthZ-warpDepthZ,waterZ-rawFade-mask-guardMarker,redUV-blueUV"
                    << " guardMarker=1-retained-2-fallback observation=same-source-view-separate-retired-refraction-pass"
                    << " attribution=unclassified parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
        }
    }
    LL_INFOS("Firedodo") << "NativeWaterRefractionInputsSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " pass=" << refractionPass << " points=" << refractionAccepted
        << " rejected=" << refractionRejected << " guardMismatches=" << guardMismatches
        << " sparseReadback=1 reusedFiveTargets=1 parityCertified=0" << LL_ENDL;
    LL_INFOS("Firedodo") << "NativeWaterUvTraceSummary v1 frame=" << reference.frame
        << " expected=" << refractionAccepted << " points=" << uvTraceAccepted << " rejected=" << uvTraceRejected
        << " extraGpuPasses=0 lightGateIndependent=1 parityCertified=0" << LL_ENDL;
    unsigned depthAccepted=0,depthRejected=0;
    bool depthPass=false;
    if(refractionPass && !owner->submitted && !owner->uncertain) {
        std::vector<firedodo_native::WaterDepthInputs> inputs;
        std::vector<unsigned> pointIndices;
        for(unsigned point=0;point<wavePoints.size();++point) {
            const auto& probe=wavePoints[point];
            if(!probe.depthControl || probe.depthWidth!=owner->width || probe.depthHeight!=owner->height ||
               owner->sceneDepthControl.size()!=std::size_t(owner->width)*owner->height ||
               !firedodo_native::validWaterDepthInputs(probe.depthInputs,owner->width,owner->height) ||
               !firedodo_native::validWaterDepthSamples(probe.depthSamples)) {
                ++depthRejected;
                LL_WARNS("Firedodo") << "NativeWaterDepthControl v1 rejected frame=" << reference.frame
                    << " region=" << probe.region << " stage=gl-input-or-cpu-source"
                    << " glFormat=" << probe.depthFormat << " glExtent=" << probe.depthWidth << ',' << probe.depthHeight
                    << " unsupportedIsNotAgreement=1" << LL_ENDL;
                continue;
            }
            inputs.push_back(probe.depthInputs); pointIndices.push_back(point);
        }
        HRESULT hr=inputs.empty()?E_INVALIDARG:owner->renderer.recordDepthControl(inputs);
        if(SUCCEEDED(hr)) {
            hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; }
        }
        owner->uncertain=owner->renderer.poisoned(); depthPass=SUCCEEDED(hr);
        if(!depthPass) LL_WARNS("Firedodo") << "NativeWaterDepthControl v1 pass failed frame="
            << reference.frame << " hr=0x" << std::hex << hr << std::dec << " no-replacement no-present" << LL_ENDL;
        if(depthPass) for(unsigned point=0;point<pointIndices.size();++point) {
            const auto& probe=wavePoints[pointIndices[point]];
            firedodo_native::WaterDepthSamples native{};
            if(FAILED(owner->renderer.copyDepthControl(point,native))) { ++depthRejected; continue; }
            ++depthAccepted;
            for(unsigned sample=0;sample<3;++sample) {
                const auto& control=probe.depthInputs[sample]; const auto& gl=probe.depthSamples[sample];
                const auto& d3d=native[sample];
                const float cpu=owner->sceneDepthControl[std::size_t(control[3])*owner->width+unsigned(control[2])];
                LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterDepthControl v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " sample=" << sample
                    << " sharedUV=" << control[0] << ',' << control[1] << " sharedTexel=" << control[2] << ',' << control[3]
                    << " origin=bottom-left glFormat=" << probe.depthFormat << " nativeFormat=R32_FLOAT"
                    << " extent=" << owner->width << ',' << owner->height
                    << " depthFilter=" << static_cast<unsigned>(owner->sceneSampling.samplers[1].filter)
                    << " glSampleFetch=" << gl[0] << ',' << gl[1] << " nativeSampleLoad=" << d3d[0] << ',' << d3d[1]
                    << " uploadedCpuTexel=" << cpu << " nativeMinusGLSampleFetch=" << d3d[0]-gl[0] << ',' << d3d[1]-gl[1]
                    << " glFetchMinusCpu=" << gl[1]-cpu << " nativeLoadMinusCpu=" << d3d[1]-cpu
                    << " glSampleMinusFetch=" << gl[0]-gl[1] << " nativeSampleMinusLoad=" << d3d[0]-d3d[1]
                    << " control=literal-float32-uv-texel-textureLod-texelFetch-SampleLevel-Load"
                    << " sampleOrder=reference-clampedWarp-fadeWarp texelChoice=floor-addressed-uv"
                    << " nearestBoundaryNotCertified=1 no-inverse-projection attribution=unclassified parityCertified=0"
                    << " no-replacement no-present" << std::setprecision(6) << LL_ENDL;
            }
        }
    }
    LL_INFOS("Firedodo") << "NativeWaterDepthControlSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " pass=" << depthPass << " points=" << depthAccepted
        << " rejected=" << depthRejected << " targetExtent=3x17 parityCertified=0" << LL_ENDL;
    unsigned projectionAccepted=0,projectionRejected=0;
    bool projectionPass=false;
    if(depthPass && !owner->submitted && !owner->uncertain) {
        std::vector<firedodo_native::WaterProjectionInputs> inputs;
        std::vector<unsigned> indices;
        for(unsigned point=0;point<wavePoints.size();++point) {
            const auto& probe=wavePoints[point];
            const bool matrixEqual=std::memcmp(probe.projectionMatrix.data(),owner->projectionMatrixControl.data(),
                sizeof(probe.projectionMatrix))==0;
            if(!probe.projectionControl || !matrixEqual || !firedodo_native::validWaterProjectionInputs(probe.projectionInputs) ||
               !firedodo_native::validWaterProjectionSamples(probe.projectionSamples)) {
                ++projectionRejected;
                LL_WARNS("Firedodo") << "NativeWaterProjectionControl v1 rejected frame=" << reference.frame
                    << " region=" << probe.region << " stage=gl-input-or-matrix matrixBitEqual=" << matrixEqual
                    << " unsupportedIsNotAgreement=1" << LL_ENDL;
                continue;
            }
            inputs.push_back(probe.projectionInputs); indices.push_back(point);
        }
        HRESULT hr=inputs.empty()?E_INVALIDARG:owner->renderer.recordProjectionControl(inputs);
        if(SUCCEEDED(hr)) {
            hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; }
        }
        owner->uncertain=owner->renderer.poisoned(); projectionPass=SUCCEEDED(hr);
        if(!projectionPass) LL_WARNS("Firedodo") << "NativeWaterProjectionControl v1 pass failed frame="
            << reference.frame << " hr=0x" << std::hex << hr << std::dec << " no-replacement no-present" << LL_ENDL;
        if(projectionPass) for(unsigned point=0;point<indices.size();++point) {
            const auto& probe=wavePoints[indices[point]];
            firedodo_native::WaterProjectionSamples native{};
            if(FAILED(owner->renderer.copyProjectionControl(point,native))) { ++projectionRejected; continue; }
            ++projectionAccepted;
            for(unsigned sample=0;sample<3;++sample) {
                const auto& input=probe.projectionInputs[sample]; const auto& gl=probe.projectionSamples[sample];
                const auto& d3d=native[sample];
                LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterProjectionControl v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " sample=" << sample
                    << " sharedUVDepth=" << input[0] << ',' << input[1] << ',' << input[2]
                    << " glNdcHomZWFinalZ=" << gl[0] << ',' << gl[1] << ',' << gl[2] << ',' << gl[3]
                    << " nativeNdcHomZWFinalZ=" << d3d[0] << ',' << d3d[1] << ',' << d3d[2] << ',' << d3d[3]
                    << " nativeMinusGL=" << d3d[0]-gl[0] << ',' << d3d[1]-gl[1] << ',' << d3d[2]-gl[2] << ',' << d3d[3]-gl[3]
                    << " glDivideResidual=" << gl[3]-gl[1]/gl[2] << " nativeDivideResidual=" << d3d[3]-d3d[1]/d3d[2]
                    << " control=literal-float32-uv-depth-active-inverse-projection-production-helper"
                    << " matrixBitEqual=1"
                    << " sampleOrder=reference-clampedWarp-fadeWarp no-texture-sampling"
                    << " attribution=unclassified parityCertified=0 no-replacement no-present"
                    << std::setprecision(6) << LL_ENDL;
            }
        }
    }
    LL_INFOS("Firedodo") << "NativeWaterProjectionControlSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " pass=" << projectionPass << " points=" << projectionAccepted
        << " rejected=" << projectionRejected << " targetExtent=3x17 parityCertified=0" << LL_ENDL;
    unsigned arithmeticAccepted=0,arithmeticRejected=0;
    bool arithmeticMatrixLogged=false;
    for(const auto& probe:wavePoints) {
        if(!probe.nativeRefractionValid) {
            arithmeticRejected+=4;
            LL_WARNS("Firedodo") << "NativeWaterArithmetic v1 rejected frame=" << reference.frame
                << " region=" << probe.region << " stage=missing-native-refraction samples=4 unsupportedIsNotAgreement=1" << LL_ENDL;
            continue;
        }
        const bool matrixEqual=probe.projectionControl && std::memcmp(probe.projectionMatrix.data(),
            owner->projectionMatrixControl.data(),sizeof(probe.projectionMatrix))==0;
        if(matrixEqual && !arithmeticMatrixLogged) {
            arithmeticMatrixLogged=true;
            for(unsigned row=0;row<4;++row) LL_INFOS("Firedodo") << std::setprecision(9)
                << "NativeWaterArithmeticMatrix v1 frame=" << reference.frame << " row=" << row
                << " values=" << probe.projectionMatrix[row*4] << ',' << probe.projectionMatrix[row*4+1]
                << ',' << probe.projectionMatrix[row*4+2] << ',' << probe.projectionMatrix[row*4+3]
                << " layout=row-major source=active-gl-inverse-projection matrixBitEqual=1"
                << std::setprecision(6) << LL_ENDL;
        }
        for(unsigned api=0;api<2;++api) for(unsigned sample=0;sample<2;++sample) {
            const auto& packet=api?probe.nativeRefraction:probe.refraction;
            const std::array<float,3> input={packet[sample?1:0][0],packet[sample?1:0][1],packet[2][sample*2]};
            const float observedZ=packet[2][sample*2+1],waterZ=packet[3][0];
            firedodo_native::WaterArithmeticEvidence arithmetic;
            const bool valid=matrixEqual && firedodo_native::waterArithmeticEvidence(probe.projectionMatrix,input,arithmetic);
            if(!valid) {
                ++arithmeticRejected;
                LL_WARNS("Firedodo") << "NativeWaterArithmetic v1 rejected frame=" << reference.frame
                    << " region=" << probe.region << " api=" << (api?"native":"gl") << " sample=" << sample
                    << " matrixBitEqual=" << matrixEqual << " unsupportedIsNotAgreement=1" << LL_ENDL;
                continue;
            }
            ++arithmeticAccepted;
            std::ostringstream models; models<<std::setprecision(9);
            for(unsigned model=0;model<4;++model) {
                const auto& hypothesis=arithmetic.models[model];
                models << " [model=" << firedodo_native::waterArithmeticModelName(model) << " valid=" << hypothesis.valid;
                if(hypothesis.valid) models << " homZW=" << hypothesis.z << ',' << hypothesis.w
                    << " divideReciprocalZ=" << hypothesis.divide << ',' << hypothesis.reciprocal
                    << " minusObserved=" << hypothesis.divide-observedZ << ',' << hypothesis.reciprocal-observedZ
                    << " fallbackDivideReciprocal=" << firedodo_native::waterArithmeticGuard(waterZ,hypothesis.divide)
                    << ',' << firedodo_native::waterArithmeticGuard(waterZ,hypothesis.reciprocal);
                models << ']';
            }
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterArithmetic v1 frame=" << reference.frame
                << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " api=" << (api?"native":"gl")
                << " sample=" << sample << " actualUVDepth=" << input[0] << ',' << input[1] << ',' << input[2]
                << " observedZ=" << observedZ << " waterZ=" << waterZ
                << " packetWarpFallback=" << (packet[3][3]==2)
                << " referenceHomZWZ=" << arithmetic.referenceZ << ',' << arithmetic.referenceW << ',' << arithmetic.referenceDivide
                << models.str() << " observation=existing-unmodified-provider-refraction-packet"
                << " hypotheses=cpu-only-not-gpu-instructions round=nearest dotOrder=constant-z-y-x"
                << " sampleOrder=reference-fadeWarp referenceFallbackIsCounterfactual=1"
                << " extraGpuPasses=0 compilerLoweringNotCertified=1 parityCertified=0 no-replacement no-present"
                << std::setprecision(6) << LL_ENDL;
        }
    }
    LL_INFOS("Firedodo") << "NativeWaterArithmeticSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size()*4 << " samples=" << arithmeticAccepted << " rejected=" << arithmeticRejected
        << " extraGpuPasses=0 parityCertified=0" << LL_ENDL;
    for(const auto& probe:wavePoints) if(probe.nativeRefractionValid) {
        for(unsigned api=0;api<2;++api) for(unsigned sample=0;sample<2;++sample) {
            const auto& packet=api?probe.nativeRefraction:probe.refraction;
            const unsigned uvPlane=sample?1:0;
            const std::array<float,2> uv={packet[uvPlane][0],packet[uvPlane][1]};
            const float depth=packet[2][sample*2];
            firedodo_native::WaterDepthSelectionEvidence evidence;
            firedodo_native::WaterUvBoundaryEvidence boundary;
            const bool boundaryValid=firedodo_native::waterUvBoundaryEvidence(uv,owner->width,owner->height,boundary);
            const bool valid=firedodo_native::waterDepthSelectionEvidence(uv,depth,
                owner->width,owner->height,owner->sceneSampling.samplers[1],owner->sceneDepthControl,evidence);
            LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterDepthSelection v1 frame=" << reference.frame
                << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                << " api=" << (api?"native":"gl") << " sample=" << sample << " valid=" << valid
                << " actualUV=" << uv[0] << ',' << uv[1] << " actualDepth=" << depth
                << " cpuFloorTexel=" << evidence.expected[0] << ',' << evidence.expected[1]
                << " cpuFloorDepth=" << evidence.expectedDepth << " sampleMinusCpuFloor=" << depth-evidence.expectedDepth
                << " floorMatches=" << evidence.expectedMatches << " matchingLocalTexels=" << evidence.matchingLocalTexels
                << " uniqueLocalMatch=" << evidence.uniqueLocalMatch[0] << ',' << evidence.uniqueLocalMatch[1]
                << " literalBoundaryValid=" << boundaryValid << " literalScaledUV=" << boundary.scaled[0] << ',' << boundary.scaled[1]
                << " signedNearestIntegerTexels=" << boundary.nearestBoundaryDistance[0] << ',' << boundary.nearestBoundaryDistance[1]
                << " float32StepTexels=" << boundary.floatStepTexels[0] << ',' << boundary.floatStepTexels[1]
                << " boundaryIsUnaddressedCpuOnly=1 samplerRoundingNotCertified=1"
                << " selectionIsValueEvidenceNotActualTexelId=1 neighborhood=addressed-3x3"
                << " noGlobalUniquenessClaim=1 parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
        }
    }
    unsigned reconstructionAccepted=0,reconstructionRejected=0;
    bool reconstructionPass=false;
    if(projectionPass && !owner->submitted && !owner->uncertain && !wavePoints.empty()) {
        const char* reconstructionStage="create-sparse-readback";
        HRESULT hr=owner->reconstructionReadback.create(reinterpret_cast<ID3D12Device*>(mD3D12Device),unsigned(wavePoints.size()));
        if(SUCCEEDED(hr)) {
            reconstructionStage="record-renderer";
            hr=owner->renderer.record(owner->waveSource,owner->waveView,false,false,false,true);
        }
        if(SUCCEEDED(hr)) reconstructionStage="record-sparse-readback";
        for(unsigned point=0;SUCCEEDED(hr) && point<wavePoints.size();++point)
            for(unsigned plane=0;SUCCEEDED(hr) && plane<5;++plane)
                hr=owner->reconstructionReadback.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                    point,plane,wavePoints[point].x,wavePoints[point].y);
        if(SUCCEEDED(hr)) {
            // The baseline copy has retired and its representative colors were
            // retained above. CloudReadback::record is one-shot: replace that
            // retired buffer before recording the extra color-gate copy.
            reconstructionStage="create-fresh-color-readback";
            hr=owner->readbacks[0].create(reinterpret_cast<ID3D12Device*>(mD3D12Device),
                owner->renderer.output(0),owner->width,owner->height);
        }
        if(SUCCEEDED(hr)) {
            reconstructionStage="record-fresh-color-readback";
            hr=owner->readbacks[0].record(owner->renderer.readbackCommands(),owner->renderer.output(0));
        }
        if(SUCCEEDED(hr)) {
            reconstructionStage="submit";
            hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; reconstructionStage="wait-for-retirement";
                hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; }
        }
        owner->uncertain=owner->renderer.poisoned(); reconstructionPass=SUCCEEDED(hr);
        if(!reconstructionPass) {
            reconstructionRejected=unsigned(wavePoints.size());
            LL_WARNS("Firedodo") << "NativeWaterReconstruction v1 pass failed frame="
                << reference.frame << " stage=" << reconstructionStage << " hr=0x" << std::hex << hr << std::dec
                << " failedPassIsNotAgreement=1 no-replacement no-present" << LL_ENDL;
        }
        const auto precision=firedodo_native::waterColorPrecisionFromGL(reference.internalFormat);
        const float tolerance=precision==firedodo_native::WaterColorPrecision::UNorm8?.00197f:
            precision==firedodo_native::WaterColorPrecision::Float16?.0005f:.00001f;
        if(reconstructionPass) for(unsigned point=0;point<wavePoints.size();++point) {
            const auto& probe=wavePoints[point]; const auto& gl=probe.reconstruction;
            firedodo_native::WaterReconstructionPacket native{};
            std::array<float,4> color{};
            bool valid=gl.valid() && SUCCEEDED(owner->readbacks[0].copyRgbaPixel(probe.x,probe.y,color,true));
            for(unsigned plane=0;plane<5;++plane)
                valid=valid && SUCCEEDED(owner->reconstructionReadback.copy(point,plane,native[plane]));
            valid=valid && firedodo_native::validWaterReconstructionPacket(native);
            float glColorError=0,nativeColorError=0;
            for(unsigned channel=0;channel<3;++channel) {
                valid=valid && std::isfinite(color[channel]);
                glColorError=std::max(glColorError,std::abs(gl.color[channel]-probe.measuredColor[channel]));
                nativeColorError=std::max(nativeColorError,std::abs(color[channel]-probe.measuredNativeColor[channel]));
            }
            const bool congruent=valid && glColorError<=tolerance && nativeColorError<=tolerance;
            LL_INFOS("Firedodo") << "NativeWaterReconstructionColorGate v1 frame=" << reference.frame
                << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " valid=" << valid
                << " glColorError=" << glColorError << " nativeColorError=" << nativeColorError
                << " storageTolerance=" << tolerance << " accepted=" << congruent
                << " diagnosticPerturbationPossible=" << !congruent << " parityCertified=0" << LL_ENDL;
            if(!congruent) { ++reconstructionRejected; continue; }
            ++reconstructionAccepted;
            for(unsigned plane=0;plane<5;++plane)
                LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterReconstruction v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " plane=" << plane
                    << " gl=" << gl.packet[plane][0] << ',' << gl.packet[plane][1] << ',' << gl.packet[plane][2] << ',' << gl.packet[plane][3]
                    << " native=" << native[plane][0] << ',' << native[plane][1] << ',' << native[plane][2] << ',' << native[plane][3]
                    << " nativeMinusGL=" << native[plane][0]-gl.packet[plane][0] << ',' << native[plane][1]-gl.packet[plane][1]
                    << ',' << native[plane][2]-gl.packet[plane][2] << ',' << native[plane][3]-gl.packet[plane][3]
                    << " layout=referenceNdc-returnedZ,warpNdc-returnedZ,referenceHomZW-warpHomZW,referenceCoord-waterZ,viewPosition-coverage"
                    << " observation=separate-full-expression-instrumented-shader-color-gated"
                    << " compilerPerturbationNotExcluded=1 attribution=unclassified parityCertified=0 no-replacement no-present"
                    << std::setprecision(6) << LL_ENDL;
        }
    }
    LL_INFOS("Firedodo") << "NativeWaterReconstructionSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " pass=" << reconstructionPass << " points=" << reconstructionAccepted
        << " rejected=" << reconstructionRejected << " sparseReadback=1 reusedFiveTargets=1 parityCertified=0" << LL_ENDL;
    // Isolated candidate, never installed in production or presented. Compare
    // against the immutable before/after GL colors and retained native baseline,
    // independently of the extra instrumented GL reconstruction color gate.
    for(unsigned candidateVariant=0;candidateVariant<2;++candidateVariant) {
    const bool glReferenceCandidate=candidateVariant==1;
    const char* candidateLog=glReferenceCandidate?"NativeWaterGLReferenceCandidate":"NativeWaterFoldedCandidate";
    auto& candidateReadback=glReferenceCandidate?owner->glReferenceReadback:owner->foldedReadback;
    if(glReferenceCandidate) {
        const auto& matrices=owner->waveView.matrices;
        const auto logged=std::min<std::size_t>(matrices.size(),4);
        for(std::size_t draw=0;draw<logged;++draw) for(unsigned row=0;row<4;++row)
            LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterGLReferenceMatrix v1 frame=" << reference.frame
                << " draw=" << draw << " row=" << row << " captured=" << matrices[draw].glClipCaptured
                << " congruent=" << matrices[draw].validReferenceClip()
                << " originalGL=" << matrices[draw].glModelViewProjection[row*4] << ','
                << matrices[draw].glModelViewProjection[row*4+1] << ','
                << matrices[draw].glModelViewProjection[row*4+2] << ','
                << matrices[draw].glModelViewProjection[row*4+3]
                << " rasterD3D=" << matrices[draw].modelViewProjection[row*4] << ','
                << matrices[draw].modelViewProjection[row*4+1] << ','
                << matrices[draw].modelViewProjection[row*4+2] << ','
                << matrices[draw].modelViewProjection[row*4+3]
                << " totalDraws=" << matrices.size() << " loggedDraws=" << logged
                << " originalUniformNotInverseConversion=1 diagnosticOnly=1 no-replacement no-present"
                << std::setprecision(6) << LL_ENDL;
    }
    unsigned foldedAccepted=0,foldedRejected=unsigned(wavePoints.size());
    unsigned baselineGuardMismatch=0,foldedGuardMismatch=0,foldedChangedDepth=0;
    bool foldedPass=false,foldedMeasured=false;
    if(projectionPass && refractionPass && !owner->submitted && !owner->uncertain && !wavePoints.empty()) {
        const char* stage="create-sparse-readback";
        HRESULT hr=candidateReadback.create(reinterpret_cast<ID3D12Device*>(mD3D12Device),unsigned(wavePoints.size()));
        if(SUCCEEDED(hr)) {
            stage="record-renderer";
            hr=owner->renderer.record(owner->waveSource,owner->waveView,false,false,true,false,!glReferenceCandidate,glReferenceCandidate);
        }
        if(SUCCEEDED(hr)) stage="record-sparse-readback";
        for(unsigned point=0;SUCCEEDED(hr) && point<wavePoints.size();++point)
            for(unsigned plane=0;SUCCEEDED(hr) && plane<5;++plane)
                hr=candidateReadback.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                    point,plane,wavePoints[point].x,wavePoints[point].y);
        if(SUCCEEDED(hr)) {
            // Fresh one-shot copy after all previous work has retired. Keep
            // its CPU vector separate from the immutable original native RGB.
            stage="create-fresh-color-readback";
            hr=owner->readbacks[0].create(reinterpret_cast<ID3D12Device*>(mD3D12Device),
                owner->renderer.output(0),owner->width,owner->height);
        }
        if(SUCCEEDED(hr)) { stage="record-color-readback";
            hr=owner->readbacks[0].record(owner->renderer.readbackCommands(),owner->renderer.output(0)); }
        if(SUCCEEDED(hr)) {
            stage="submit"; hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; stage="wait-for-retirement";
                hr=owner->renderer.wait(30000); if(SUCCEEDED(hr)) owner->submitted=false; }
        }
        owner->uncertain=owner->renderer.poisoned(); foldedPass=SUCCEEDED(hr);
        if(!foldedPass) LL_WARNS("Firedodo") << candidateLog << " v1 pass failed frame=" << reference.frame
            << " stage=" << stage << " hr=0x" << std::hex << hr << std::dec
            << " failedPassIsNotAgreement=1 diagnosticOnly=1 no-replacement no-present" << LL_ENDL;
        firedodo_native::WaterColorComparison candidateComparison;
        if(foldedPass) try {
            std::vector<float> candidateColor;
            foldedMeasured=SUCCEEDED(owner->readbacks[0].copyRgba32f(candidateColor,true)) &&
                firedodo_native::compareWaterColor(reference.color,after.color,candidateColor,
                    reference.width,reference.height,tolerance,candidateComparison);
        } catch(const std::exception&) { foldedMeasured=false; }
        if(foldedMeasured) {
            if(!glReferenceCandidate) LL_INFOS("Firedodo") << "NativeWaterFoldedLocationReplay v1 frame=" << reference.frame
                << " measured=" << foldedLocationMeasured << " exactLocationAndMaximum="
                << (foldedLocationMeasured && foldedWorstProbe.x==candidateComparison.worst.x &&
                    foldedWorstProbe.y==candidateComparison.worst.y && foldedLocationError==candidateComparison.worst.maximumError)
                << " originalProbeRegion=-2 noCandidateColorAdmission=1 diagnosticOnly=1 no-replacement no-present" << LL_ENDL;
            LL_INFOS("Firedodo") << candidateLog << "Color v1 frame=" << reference.frame
                << " tolerance=" << tolerance << " changedRgbPixels=" << candidateComparison.changedPixels
                << " baselineRaw=" << comparison.raw.mismatchedPixels << ',' << comparison.raw.meanAbsoluteError << ',' << comparison.raw.maximumError
                << " candidateRaw=" << candidateComparison.raw.mismatchedPixels << ',' << candidateComparison.raw.meanAbsoluteError << ',' << candidateComparison.raw.maximumError
                << " baselineClamped=" << comparison.clamped.mismatchedPixels << ',' << comparison.clamped.meanAbsoluteError << ',' << comparison.clamped.maximumError
                << " candidateClamped=" << candidateComparison.clamped.mismatchedPixels << ',' << candidateComparison.clamped.meanAbsoluteError << ',' << candidateComparison.clamped.maximumError
                << " baselineInterior=" << comparison.interiorRaw.mismatchedPixels << ',' << comparison.interiorRaw.meanAbsoluteError << ',' << comparison.interiorRaw.maximumError
                << " candidateInterior=" << candidateComparison.interiorRaw.mismatchedPixels << ',' << candidateComparison.interiorRaw.meanAbsoluteError << ',' << candidateComparison.interiorRaw.maximumError
                << " baselineMissing=" << comparison.nativeMissingPixels << " candidateMissing=" << candidateComparison.nativeMissingPixels
                << " candidateWorstPixel=" << candidateComparison.worst.x << ',' << candidateComparison.worst.y
                << " candidateWorstProductionRgb=" << candidateComparison.worst.production[0] << ',' << candidateComparison.worst.production[1] << ',' << candidateComparison.worst.production[2]
                << " candidateWorstNativeRgb=" << candidateComparison.worst.native[0] << ',' << candidateComparison.worst.native[1] << ',' << candidateComparison.worst.native[2]
                << " statsOrder=mismatched-mean-max sameInputs=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
            for(unsigned region=0;region<comparison.regions.size();++region) {
                const auto& baselineRegion=comparison.regions[region];
                const auto& candidateRegion=candidateComparison.regions[region];
                LL_INFOS("Firedodo") << candidateLog << "Region v1 frame=" << reference.frame
                    << " region=" << region << " baselineRaw=" << baselineRegion.raw.mismatchedPixels << ','
                    << baselineRegion.raw.meanAbsoluteError << ',' << baselineRegion.raw.maximumError
                    << " candidateRaw=" << candidateRegion.raw.mismatchedPixels << ','
                    << candidateRegion.raw.meanAbsoluteError << ',' << candidateRegion.raw.maximumError
                    << " baselineMissing=" << baselineRegion.nativeMissingPixels << " candidateMissing=" << candidateRegion.nativeMissingPixels
                    << " statsOrder=mismatched-mean-max diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
            }
            for(unsigned point=0;point<wavePoints.size();++point) {
                const auto& probe=wavePoints[point]; const auto& gl=probe.refraction; const auto& baseline=probe.nativeRefraction;
                firedodo_native::WaterRefractionPacket candidate{};
                std::array<float,4> color{};
                bool valid=probe.nativeRefractionValid && firedodo_native::validWaterRefractionPacket(gl) &&
                    SUCCEEDED(owner->readbacks[0].copyRgbaPixel(probe.x,probe.y,color,true));
                for(unsigned plane=0;plane<5;++plane)
                    valid=valid && SUCCEEDED(candidateReadback.copy(point,plane,candidate[plane]));
                valid=valid && firedodo_native::validWaterRefractionPacket(candidate);
                float baselineError=0,candidateError=0;
                for(unsigned channel=0;channel<3;++channel) {
                    valid=valid && std::isfinite(color[channel]);
                    baselineError=std::max(baselineError,std::abs(probe.measuredNativeColor[channel]-probe.measuredColor[channel]));
                    candidateError=std::max(candidateError,std::abs(color[channel]-probe.measuredColor[channel]));
                }
                if(!valid) continue;
                ++foldedAccepted; --foldedRejected;
                baselineGuardMismatch+=baseline[3][3]!=gl[3][3]; foldedGuardMismatch+=candidate[3][3]!=gl[3][3];
                const bool changedDepth=candidate[2][0]!=baseline[2][0] || candidate[2][2]!=baseline[2][2];
                foldedChangedDepth+=changedDepth;
                LL_INFOS("Firedodo") << std::setprecision(9) << candidateLog << "Point v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                    << " guardGlBaselineCandidate=" << gl[3][3] << ',' << baseline[3][3] << ',' << candidate[3][3]
                    << " referenceUvGlBaselineCandidate=" << gl[0][0] << ',' << gl[0][1] << ','
                    << baseline[0][0] << ',' << baseline[0][1] << ',' << candidate[0][0] << ',' << candidate[0][1]
                    << " referenceDepthGlBaselineCandidate=" << gl[2][0] << ',' << baseline[2][0] << ',' << candidate[2][0]
                    << " warpDepthGlBaselineCandidate=" << gl[2][2] << ',' << baseline[2][2] << ',' << candidate[2][2]
                    << " warpZGlBaselineCandidate=" << gl[2][3] << ',' << baseline[2][3] << ',' << candidate[2][3]
                    << " baselineColorError=" << baselineError << " candidateColorError=" << candidateError
                    << " changedSampledDepth=" << changedDepth << " colorIsOriginalProductionGL=1"
                    << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
                for(unsigned plane=0;plane<5;++plane)
                    LL_INFOS("Firedodo") << std::setprecision(9) << candidateLog << "Packet v1 frame=" << reference.frame
                        << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " plane=" << plane
                        << " candidate=" << candidate[plane][0] << ',' << candidate[plane][1] << ',' << candidate[plane][2] << ',' << candidate[plane][3]
                        << " layout=unchanged-five-plane-refraction compilerLoweringNotCertified=1 diagnosticOnly=1 no-replacement no-present"
                        << std::setprecision(6) << LL_ENDL;
            }
        }
    }
    LL_INFOS("Firedodo") << candidateLog << "Summary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " pass=" << foldedPass << " measured=" << foldedMeasured
        << " points=" << foldedAccepted << " rejected=" << foldedRejected
        << " baselineGuardMismatch=" << baselineGuardMismatch << " candidateGuardMismatch=" << foldedGuardMismatch
        << " changedSampledDepth=" << foldedChangedDepth << " guardCountsOnlyAccepted=1 worstPointMayDuplicateRegion=1"
        << (glReferenceCandidate?" arithmetic=original-gl-clip-reference-direct baselineInverseProjection=1 rasterMatrixUnchanged=1":
            " arithmetic=precise-affine-folded-separate-constant-z-y-x") << " epsilonUnchanged=.05"
        << " extraGpuPasses=" << unsigned(foldedPass) << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    }
    // Reverse the existing shared-input control: use the baseline native UVs in
    // BOTH APIs. Keep full-expression samples separate from literal controls;
    // near-boundary SampleLevel results are not certified by a CPU floor rule.
    unsigned reverseAccepted=0,reverseRejected=0,reverseApiMismatch=0,reverseFetchMismatch=0;
    unsigned reverseNativeExpressionMismatch=0,reverseGlExpressionMismatch=0;
    bool reversePass=false;
    if(literalDepth && refractionPass && depthPass && !owner->submitted && !owner->uncertain) {
        std::vector<firedodo_native::WaterDepthInputs> inputs;
        std::vector<firedodo_native::WaterLiteralDepthObservation> glControls;
        std::vector<unsigned> indices;
        for(unsigned point=0;point<wavePoints.size();++point) {
            const auto& probe=wavePoints[point];
            firedodo_native::WaterLiteralDepthObservation gl;
            gl.format=probe.depthFormat; gl.width=owner->width; gl.height=owner->height;
            gl.sampler=owner->sceneSampling.samplers[1];
            bool valid=probe.nativeRefractionValid && probe.depthControl && probe.depthWidth==gl.width && probe.depthHeight==gl.height &&
                owner->sceneDepthControl.size()==std::size_t(gl.width)*gl.height &&
                firedodo_native::makeWaterDepthInputs(probe.nativeRefraction,gl.width,gl.height,gl.sampler,gl.inputs);
            const auto requested=gl;
            firedodo_native::WaterColorErrorPixel location; location.valid=true; location.x=probe.x; location.y=probe.y;
            if(valid) try { valid=literalDepth(location,gl); } catch(const std::exception&) { valid=false; }
            valid=valid && gl.valid() && gl.inputs==requested.inputs && gl.format==requested.format &&
                gl.width==requested.width && gl.height==requested.height && gl.sampler.filter==requested.sampler.filter &&
                gl.sampler.u==requested.sampler.u && gl.sampler.v==requested.sampler.v;
            if(!valid) {
                ++reverseRejected;
                LL_WARNS("Firedodo") << "NativeWaterReverseDepthControl v1 rejected frame=" << reference.frame
                    << " region=" << probe.region << " stage=literal-native-input-or-gl-replay"
                    << " unsupportedIsNotAgreement=1 no-replacement no-present" << LL_ENDL;
                continue;
            }
            inputs.push_back(gl.inputs); glControls.push_back(gl); indices.push_back(point);
        }
        HRESULT hr=inputs.empty()?E_INVALIDARG:owner->renderer.recordDepthControl(inputs);
        if(SUCCEEDED(hr)) {
            hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; }
        }
        owner->uncertain=owner->renderer.poisoned(); reversePass=SUCCEEDED(hr);
        if(!reversePass) {
            reverseRejected+=unsigned(indices.size());
            LL_WARNS("Firedodo") << "NativeWaterReverseDepthControl v1 pass failed frame=" << reference.frame
                << " hr=0x" << std::hex << hr << std::dec << " failedPassIsNotAgreement=1 no-replacement no-present" << LL_ENDL;
        }
        if(reversePass) for(unsigned point=0;point<indices.size();++point) {
            const auto& probe=wavePoints[indices[point]];
            const auto& gl=glControls[point]; firedodo_native::WaterDepthSamples native{};
            if(FAILED(owner->renderer.copyDepthControl(point,native)) || !firedodo_native::validWaterDepthSamples(native)) {
                ++reverseRejected; continue;
            }
            ++reverseAccepted;
            for(unsigned sample=0;sample<3;++sample) {
                const auto& input=gl.inputs[sample];
                const float cpu=owner->sceneDepthControl[std::size_t(input[3])*owner->width+unsigned(input[2])];
                const bool apiMismatch=gl.samples[sample][0]!=native[sample][0];
                const bool fetchMismatch=gl.samples[sample][1]!=cpu || native[sample][1]!=cpu;
                reverseApiMismatch+=apiMismatch; reverseFetchMismatch+=fetchMismatch;
                const bool fullAvailable=sample!=1;
                const unsigned depthIndex=sample==2?2:0;
                const float originalGL=fullAvailable?probe.refraction[2][depthIndex]:0;
                const float originalNative=fullAvailable?probe.nativeRefraction[2][depthIndex]:0;
                const bool nativeExpressionMismatch=fullAvailable && native[sample][0]!=originalNative;
                const bool glExpressionMismatch=fullAvailable && probe.depthSamples[sample][0]!=originalGL;
                reverseNativeExpressionMismatch+=nativeExpressionMismatch; reverseGlExpressionMismatch+=glExpressionMismatch;
                LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterReverseDepthControl v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " sample=" << sample
                    << " sharedNativeUV=" << input[0] << ',' << input[1] << " sharedTexel=" << input[2] << ',' << input[3]
                    << " glLiteralAtNativeUV=" << gl.samples[sample][0] << " nativeLiteralAtNativeUV=" << native[sample][0]
                    << " nativeMinusGLSample=" << native[sample][0]-gl.samples[sample][0] << " apiSampleMismatch=" << apiMismatch
                    << " glFetchNativeLoadCpu=" << gl.samples[sample][1] << ',' << native[sample][1] << ',' << cpu
                    << " exactFetchMismatch=" << fetchMismatch << " fullExpressionAvailable=" << fullAvailable
                    << " glFullNativeFullDepth=" << originalGL << ',' << originalNative
                    << " glLiteralAtGLUV=" << probe.depthSamples[sample][0]
                    << " nativeLiteralMinusFull=" << (fullAvailable?native[sample][0]-originalNative:0)
                    << " glLiteralMinusFull=" << (fullAvailable?probe.depthSamples[sample][0]-originalGL:0)
                    << " nativeLiteralExpressionMismatch=" << nativeExpressionMismatch << " glLiteralExpressionMismatch=" << glExpressionMismatch
                    << " sampleOrder=reference-clampedWarp-fadeWarp control=literal-native-float32-uv-both-apis"
                    << " origin=bottom-left nearestBoundaryNotCertified=1 fullExpressionCompilerPerturbationNotExcluded=1"
                    << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
            }
        }
    } else reverseRejected=unsigned(wavePoints.size());
    LL_INFOS("Firedodo") << "NativeWaterReverseDepthControlSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " pass=" << reversePass << " points=" << reverseAccepted << " rejected=" << reverseRejected
        << " sharedNativeUvSamples=" << reverseAccepted*3 << " apiSampleMismatch=" << reverseApiMismatch
        << " exactFetchMismatch=" << reverseFetchMismatch << " nativeLiteralExpressionMismatch=" << reverseNativeExpressionMismatch
        << " glLiteralExpressionMismatch=" << reverseGlExpressionMismatch << " fullExpressionSamples=" << reverseAccepted*2
        << " countsOnlyAccepted=1 reusedDepthControlTarget=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    unsigned reverseNormalAccepted=0,reverseNormalRejected=0,reverseNormalMismatch=0;
    bool reverseNormalPass=false;
    float reverseNormalMaximum=0;
    if(literalNormal && explicitPass && !owner->submitted && !owner->uncertain) {
        firedodo_native::WaterNormalControlSource source;
        const auto& textures=owner->waveSource.normalTextures();
        const bool sourceReady=!textures.empty() && firedodo_native::makeWaterNormalControlSource(textures[0],source);
        std::vector<firedodo_native::WaterExplicitInputs> inputs;
        std::vector<firedodo_native::WaterExplicitSamples> glResults;
        std::vector<unsigned> indices;
        for(unsigned point=0;point<wavePoints.size();++point) {
            const auto& probe=wavePoints[point];
            firedodo_native::WaterExplicitInputs requested{};
            firedodo_native::WaterExplicitSamples gl{};
            bool valid=sourceReady && probe.nativeWavesValid && probe.nativeSamplingValid && probe.nativeExplicitValid &&
                firedodo_native::makeWaterReverseNormalInputs(probe.nativeWaves,probe.sampling,requested);
            firedodo_native::WaterColorErrorPixel location; location.valid=true; location.x=probe.x; location.y=probe.y;
            if(valid) try { valid=literalNormal(location,source,requested,gl); } catch(const std::exception&) { valid=false; }
            valid=valid && firedodo_native::validWaterExplicitPacket(gl);
            if(!valid) {
                ++reverseNormalRejected;
                LL_WARNS("Firedodo") << "NativeWaterReverseNormalControl v1 rejected frame=" << reference.frame
                    << " region=" << probe.region << " stage=owned-source-or-literal-replay"
                    << " unsupportedIsNotAgreement=1 no-replacement no-present" << LL_ENDL;
                continue;
            }
            inputs.push_back(requested); glResults.push_back(gl); indices.push_back(point);
        }
        HRESULT hr=inputs.empty()?E_INVALIDARG:owner->renderer.recordExplicitNormal(inputs);
        if(SUCCEEDED(hr)) {
            hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; }
        }
        owner->uncertain=owner->renderer.poisoned(); reverseNormalPass=SUCCEEDED(hr);
        if(!reverseNormalPass) {
            reverseNormalRejected+=unsigned(indices.size());
            LL_WARNS("Firedodo") << "NativeWaterReverseNormalControl v1 pass failed frame=" << reference.frame
                << " hr=0x" << std::hex << hr << std::dec << " failedPassIsNotAgreement=1 no-replacement no-present" << LL_ENDL;
        }
        if(reverseNormalPass) for(unsigned point=0;point<indices.size();++point) {
            auto& probe=wavePoints[indices[point]]; const auto& gl=glResults[point];
            firedodo_native::WaterExplicitSamples native{};
            std::array<std::array<float,3>,3> delta{};
            if(FAILED(owner->renderer.copyExplicitNormal(point,native)) ||
               !firedodo_native::compareWaterExplicitSamples(gl,native,delta)) { ++reverseNormalRejected; continue; }
            probe.glExplicitAtNative=gl; probe.nativeExplicitAtNative=native;
            probe.reverseNormalValid=true;
            ++reverseNormalAccepted;
            const bool implicitAvailable=owner->waveSource.parameters().blendFactor==0;
            for(unsigned wave=0;wave<3;++wave) {
                const auto& input=inputs[point][wave]; const auto& glAtGL=probe.explicitSamples[wave];
                const auto& nativeAtGL=probe.nativeExplicitAtGL[wave];
                float maximum=0;
                for(float value:delta[wave]) maximum=std::max(maximum,std::abs(value));
                reverseNormalMismatch+=maximum!=0; reverseNormalMaximum=std::max(reverseNormalMaximum,maximum);
                LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterReverseNormalControl v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " wave=" << wave
                    << " normalTexture=0 source=" << source.resource << " ownedRevision=" << source.revision
                    << " sharedNativeUV=" << input[0] << ',' << input[1] << " sharedRequestedLod=" << input[2]
                    << " nativeQueryLod=" << probe.nativeSampling[3+wave/2][(wave%2)*2+1] << " lodSource=gl-query-y-both-directions"
                    << " glLiteralAtNativeUV=" << gl[wave][0] << ',' << gl[wave][1] << ',' << gl[wave][2]
                    << " nativeLiteralAtNativeUV=" << native[wave][0] << ',' << native[wave][1] << ',' << native[wave][2]
                    << " nativeMinusGL=" << delta[wave][0] << ',' << delta[wave][1] << ',' << delta[wave][2]
                    << " apiSampleMismatch=" << (maximum!=0) << " maximumDecodedError=" << maximum
                    << " glNativeUvMinusGlUv=" << gl[wave][0]-glAtGL[0] << ',' << gl[wave][1]-glAtGL[1] << ',' << gl[wave][2]-glAtGL[2]
                    << " nativeNativeUvMinusGlUv=" << native[wave][0]-nativeAtGL[0] << ',' << native[wave][1]-nativeAtGL[1] << ',' << native[wave][2]-nativeAtGL[2]
                    << " implicitComparisonAvailable=" << implicitAvailable
                    << " nativeLiteralMinusImplicit=" << (implicitAvailable?native[wave][0]-probe.nativeWaves[wave+2][0]:0) << ','
                    << (implicitAvailable?native[wave][1]-probe.nativeWaves[wave+2][1]:0) << ','
                    << (implicitAvailable?native[wave][2]-probe.nativeWaves[wave+2][2]:0)
                    << " textureIdentityAndPolicyChecked=1 liveContentRehash=0 implicitFootprintNotReproduced=1"
                    << " control=literal-native-float32-uv-shared-lod-both-apis diagnosticOnly=1 parityCertified=0 no-replacement no-present"
                    << std::setprecision(6) << LL_ENDL;
            }
        }
    } else reverseNormalRejected=unsigned(wavePoints.size());
    LL_INFOS("Firedodo") << "NativeWaterReverseNormalControlSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " pass=" << reverseNormalPass << " points=" << reverseNormalAccepted
        << " rejected=" << reverseNormalRejected << " sharedNativeUvSamples=" << reverseNormalAccepted*3
        << " apiSampleMismatch=" << reverseNormalMismatch << " maximumDecodedError=" << reverseNormalMaximum
        << " countsOnlyAccepted=1 reusedExplicitNormalTarget=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    // Reuse only retired targets/readback storage. Staged observations have
    // their own fresh color gate; agreement is not a production parity claim.
    unsigned coordinateAccepted=0,coordinateRejected=0;
    bool coordinatePass=false;
    if(!wavePoints.empty() && !owner->submitted && !owner->uncertain) {
        // WaterSparseReadback::create is deliberately one-shot: unlike the
        // full color readback it never releases a possibly pending buffer.
        // Previous reconstruction/candidate/control submissions have retired
        // at this gate; discard their already-consumed sparse owner explicitly.
        const char* coordinateStage="replace-retired-sparse-readback";
        owner->reconstructionReadback={};
        HRESULT hr=owner->reconstructionReadback.create(reinterpret_cast<ID3D12Device*>(mD3D12Device),unsigned(wavePoints.size()));
        if(SUCCEEDED(hr)) { coordinateStage="record-coordinate-renderer";
            hr=owner->renderer.record(owner->waveSource,owner->waveView,false,false,false,false,false,false,true); }
        if(SUCCEEDED(hr)) coordinateStage="record-sparse-copies";
        for(unsigned point=0;SUCCEEDED(hr) && point<wavePoints.size();++point)
            for(unsigned plane=0;SUCCEEDED(hr) && plane<5;++plane)
                hr=owner->reconstructionReadback.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                    point,plane,wavePoints[point].x,wavePoints[point].y);
        if(SUCCEEDED(hr)) { coordinateStage="create-fresh-color-readback";
            hr=owner->readbacks[0].create(reinterpret_cast<ID3D12Device*>(mD3D12Device),
                owner->renderer.output(0),owner->width,owner->height); }
        if(SUCCEEDED(hr)) { coordinateStage="record-fresh-color-copy";
            hr=owner->readbacks[0].record(owner->renderer.readbackCommands(),owner->renderer.output(0)); }
        if(SUCCEEDED(hr)) {
            coordinateStage="submit";
            hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; coordinateStage="wait-for-retirement"; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; }
        }
        owner->uncertain=owner->renderer.poisoned(); coordinatePass=SUCCEEDED(hr);
        if(!coordinatePass) LL_WARNS("Firedodo") << "NativeWaterCoordinates v1 pass failed frame=" << reference.frame
            << " stage=" << coordinateStage << " hr=0x" << std::hex << hr << std::dec
            << " failedPassIsNotAgreement=1 no-replacement no-present" << LL_ENDL;
        const auto precision=firedodo_native::waterColorPrecisionFromGL(reference.internalFormat);
        const float tolerance=precision==firedodo_native::WaterColorPrecision::UNorm8?.00197f:
            precision==firedodo_native::WaterColorPrecision::Float16?.0005f:.00001f;
        if(coordinatePass) for(unsigned point=0;point<wavePoints.size();++point) {
            const auto& probe=wavePoints[point]; const auto& observation=probe.reconstruction;
            const auto& gl=observation.coordinates;
            firedodo_native::WaterCoordinatePacket native{};
            std::array<float,4> color{};
            bool valid=observation.valid() && observation.coordinatesComplete && firedodo_native::validWaterCoordinatePacket(gl) &&
                SUCCEEDED(owner->readbacks[0].copyRgbaPixel(probe.x,probe.y,color,true));
            for(unsigned plane=0;plane<5;++plane)
                valid=valid && SUCCEEDED(owner->reconstructionReadback.copy(point,plane,native[plane]));
            valid=valid && firedodo_native::validWaterCoordinatePacket(native);
            float glColorError=0,nativeColorError=0;
            for(unsigned channel=0;channel<3;++channel) {
                valid=valid && std::isfinite(color[channel]);
                glColorError=std::max(glColorError,std::abs(observation.color[channel]-probe.measuredColor[channel]));
                nativeColorError=std::max(nativeColorError,std::abs(color[channel]-probe.measuredNativeColor[channel]));
            }
            const bool accepted=valid && glColorError<=tolerance && nativeColorError<=tolerance;
            LL_INFOS("Firedodo") << "NativeWaterCoordinateColorGate v1 frame=" << reference.frame
                << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                << " valid=" << valid << " glColorError=" << glColorError << " nativeColorError=" << nativeColorError
                << " storageTolerance=" << tolerance << " accepted=" << accepted
                << " diagnosticPerturbationPossible=" << !accepted << " parityCertified=0" << LL_ENDL;
            if(!accepted) { ++coordinateRejected; continue; }
            ++coordinateAccepted;
            wavePoints[point].nativeCoordinates=native;
            wavePoints[point].nativeCoordinatesValid=true;
            for(unsigned plane=0;plane<5;++plane)
                LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterCoordinates v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " plane=" << plane
                    << " gl=" << gl[plane][0] << ',' << gl[plane][1] << ',' << gl[plane][2] << ',' << gl[plane][3]
                    << " native=" << native[plane][0] << ',' << native[plane][1] << ',' << native[plane][2] << ',' << native[plane][3]
                    << " nativeMinusGL=" << native[plane][0]-gl[plane][0] << ',' << native[plane][1]-gl[plane][1]
                    << ',' << native[plane][2]-gl[plane][2] << ',' << native[plane][3]-gl[plane][3]
                    << " layout=referenceXYZ-distance,quotientXY-referenceUV,rawWaveXYZ-sqrtDistance,numeratorXY-offsetXY,unclampedWarpXY-coverage-reserved"
                    << " stagedExpression=1 colorGated=1 compilerPerturbationNotExcluded=1 diagnosticOnly=1"
                    << " parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
            LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterCoordinateBoundary v1 frame=" << reference.frame
                << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                << " referenceDeltaTexels=" << (double(native[1][2])-gl[1][2])*owner->width << ','
                << (double(native[1][3])-gl[1][3])*owner->height
                << " unclampedDeltaTexels=" << (double(native[4][0])-gl[4][0])*owner->width << ','
                << (double(native[4][1])-gl[4][1])*owner->height
                << " glStagedMinusOriginalReferenceTexels=" << (double(gl[1][2])-probe.refraction[0][0])*owner->width << ','
                << (double(gl[1][3])-probe.refraction[0][1])*owner->height
                << " nativeOriginalAvailable=" << probe.nativeRefractionValid
                << " nativeStagedMinusOriginalReferenceTexels=" << (probe.nativeRefractionValid?(double(native[1][2])-probe.nativeRefraction[0][0])*owner->width:0) << ','
                << (probe.nativeRefractionValid?(double(native[1][3])-probe.nativeRefraction[0][1])*owner->height:0)
                << " samplerRoundingNotCertified=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present"
                << std::setprecision(6) << LL_ENDL;
        }
    }
    if(!coordinatePass) coordinateRejected=unsigned(wavePoints.size());
    LL_INFOS("Firedodo") << "NativeWaterCoordinatesSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " pass=" << coordinatePass << " points=" << coordinateAccepted
        << " rejected=" << coordinateRejected << " bound=17 reusedFiveTargets=1 freshColorGate=1 extraGpuPasses=1"
        << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    unsigned shadowAccepted=0,shadowRejected=0;
    std::vector<firedodo_native::WaterShadowTapInputs> shadowInputs;
    std::vector<unsigned> shadowIndices;
    std::vector<float> shadowNativePcf(wavePoints.size(),std::numeric_limits<float>::quiet_NaN());
    bool shadowPass=false;
    if(!wavePoints.empty() && !owner->submitted && !owner->uncertain) {
        const char* stage="replace-retired-sparse-readback";
        owner->reconstructionReadback={};
        HRESULT hr=owner->reconstructionReadback.create(reinterpret_cast<ID3D12Device*>(mD3D12Device),unsigned(wavePoints.size()));
        if(SUCCEEDED(hr)) { stage="record-shadow-stages";
            hr=owner->renderer.record(owner->waveSource,owner->waveView,false,false,false,false,false,false,false,true); }
        if(SUCCEEDED(hr)) stage="record-sparse-copies";
        for(unsigned point=0;SUCCEEDED(hr) && point<wavePoints.size();++point)
            for(unsigned plane=0;SUCCEEDED(hr) && plane<5;++plane)
                hr=owner->reconstructionReadback.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                    point,plane,wavePoints[point].x,wavePoints[point].y);
        if(SUCCEEDED(hr)) { stage="create-fresh-color-readback";
            hr=owner->readbacks[0].create(reinterpret_cast<ID3D12Device*>(mD3D12Device),owner->renderer.output(0),owner->width,owner->height); }
        if(SUCCEEDED(hr)) { stage="record-fresh-color-copy";
            hr=owner->readbacks[0].record(owner->renderer.readbackCommands(),owner->renderer.output(0)); }
        if(SUCCEEDED(hr)) { stage="submit"; hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; stage="wait-for-retirement"; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; } }
        owner->uncertain=owner->renderer.poisoned(); shadowPass=SUCCEEDED(hr);
        if(!shadowPass) LL_WARNS("Firedodo") << "NativeWaterShadowStages v1 pass failed frame=" << reference.frame
            << " stage=" << stage << " hr=0x" << std::hex << hr << std::dec
            << " failedPassIsNotAgreement=1 no-replacement no-present" << LL_ENDL;
        const auto precision=firedodo_native::waterColorPrecisionFromGL(reference.internalFormat);
        const float tolerance=precision==firedodo_native::WaterColorPrecision::UNorm8?.00197f:
            precision==firedodo_native::WaterColorPrecision::Float16?.0005f:.00001f;
        if(shadowPass) for(unsigned point=0;point<wavePoints.size();++point) {
            const auto& probe=wavePoints[point]; const auto& gl=probe.shadow.packet;
            firedodo_native::WaterShadowPacket native{};
            std::array<float,4> color{},originalFactors{};
            bool valid=probe.shadow.valid() && SUCCEEDED(owner->readbacks[0].copyRgbaPixel(probe.x,probe.y,color,true)) &&
                SUCCEEDED(owner->termReadbacks[3].copyRgbaPixel(probe.x,probe.y,originalFactors,true));
            for(unsigned plane=0;plane<5;++plane)
                valid=valid && SUCCEEDED(owner->reconstructionReadback.copy(point,plane,native[plane]));
            valid=valid && firedodo_native::validWaterShadowPacket(native) && std::isfinite(originalFactors[3]);
            float glColorError=0,nativeColorError=0;
            for(unsigned channel=0;channel<3;++channel) {
                valid=valid && std::isfinite(color[channel]);
                glColorError=std::max(glColorError,std::abs(probe.shadow.color[channel]-probe.measuredColor[channel]));
                nativeColorError=std::max(nativeColorError,std::abs(color[channel]-probe.measuredNativeColor[channel]));
            }
            const float glShadowError=std::abs(gl[4][3]-probe.originalGLShadow);
            const float nativeShadowError=std::abs(native[4][3]-originalFactors[3]);
            const bool accepted=valid && glColorError<=tolerance && nativeColorError<=tolerance &&
                glShadowError<=1e-6f && nativeShadowError<=1e-6f;
            LL_INFOS("Firedodo") << "NativeWaterShadowColorGate v1 frame=" << reference.frame
                << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                << " valid=" << valid << " glColorError=" << glColorError << " nativeColorError=" << nativeColorError
                << " glShadowError=" << glShadowError << " nativeShadowError=" << nativeShadowError
                << " storageTolerance=" << tolerance << " accepted=" << accepted
                << " failedProbeIsNotAgreement=1 parityCertified=0" << LL_ENDL;
            if(!accepted) { ++shadowRejected; continue; }
            ++shadowAccepted;
            shadowNativePcf[point]=native[3][0];
            if(probe.shadow.tapsComplete && firedodo_native::validWaterShadowTapPacket(probe.shadow.taps)) {
                auto input=probe.shadow.taps;
                for(auto& tap:input) tap[3]=1;
                if(firedodo_native::validWaterShadowTapInputs(input)) {
                    shadowInputs.push_back(input); shadowIndices.push_back(point);
                }
            }
            for(unsigned plane=0;plane<5;++plane)
                LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterShadowStages v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " plane=" << plane
                    << " gl=" << gl[plane][0] << ',' << gl[plane][1] << ',' << gl[plane][2] << ',' << gl[plane][3]
                    << " native=" << native[plane][0] << ',' << native[plane][1] << ',' << native[plane][2] << ',' << native[plane][3]
                    << " nativeMinusGL=" << native[plane][0]-gl[plane][0] << ',' << native[plane][1]-gl[plane][1]
                    << ',' << native[plane][2]-gl[plane][2] << ',' << native[plane][3]-gl[plane][3]
                    << " layout=receiverXYZ-directionalCosine,normalXYZ-poissonFlag,cascadeWeights,cascadePcf,referenceUV-preContact-finalShadow"
                    << " absentCascadePcf=-1 colorAndShadowGated=1 compilerPerturbationNotExcluded=1"
                    << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
        }
    }
    if(!shadowPass) shadowRejected=unsigned(wavePoints.size());
    LL_INFOS("Firedodo") << "NativeWaterShadowStagesSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " pass=" << shadowPass << " points=" << shadowAccepted
        << " rejected=" << shadowRejected << " bound=17 reusedFiveTargets=1 freshColorGate=1 extraGpuPasses=1"
        << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    unsigned shadowControlPoints=0,shadowControlRejected=0,shadowTapDifferences=0;
    float shadowTapMaxDifference=0;
    bool shadowControlPass=false;
    if(!shadowInputs.empty() && !owner->submitted && !owner->uncertain) {
        const char* stage="record-literal-shadow-control";
        HRESULT hr=owner->renderer.recordShadowControl(shadowInputs);
        if(SUCCEEDED(hr)) { stage="submit"; hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; stage="wait-for-retirement"; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; } }
        owner->uncertain=owner->renderer.poisoned(); shadowControlPass=SUCCEEDED(hr);
        if(!shadowControlPass) LL_WARNS("Firedodo") << "NativeWaterShadowLiteral v1 pass failed frame=" << reference.frame
            << " stage=" << stage << " hr=0x" << std::hex << hr << std::dec
            << " failedPassIsNotAgreement=1 no-replacement no-present" << LL_ENDL;
        if(shadowControlPass) for(unsigned point=0;point<shadowInputs.size();++point) {
            firedodo_native::WaterShadowTapSamples samples{};
            if(FAILED(owner->renderer.copyShadowControl(point,samples))) { ++shadowControlRejected; continue; }
            ++shadowControlPoints;
            const auto& probe=wavePoints[shadowIndices[point]];
            float mean=0;
            for(unsigned tap=0;tap<16;++tap) {
                const auto& input=shadowInputs[point][tap];
                const float gl=probe.shadow.taps[tap][3],native=samples[tap][0],delta=native-gl;
                mean+=native; shadowTapMaxDifference=std::max(shadowTapMaxDifference,std::abs(delta));
                if(std::abs(delta)>1e-6f) ++shadowTapDifferences;
                LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterShadowLiteralTap v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " tap=" << tap
                    << " sharedGLInput=" << input[0] << ',' << input[1] << ',' << input[2]
                    << " glProductionComparison=" << gl << " nativeLiteralComparison=" << native << " delta=" << delta
                    << " glAnisotropy=" << probe.shadow.samplerAnisotropy << " nativeLinearComparison=1"
                    << " anisotropyMatches=" << (probe.shadow.samplerAnisotropy==1)
                    << " scope=cascade0-Poisson bindingAndBasePolicyGated=1 colorAndShadowGated=1"
                    << " noCoordinateRecompute=1 uploadedGLDepth=1 diagnosticOnly=1 parityCertified=0"
                    << " no-replacement no-present" << std::setprecision(6) << LL_ENDL;
            }
            LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterShadowLiteralMean v1 frame=" << reference.frame
                << " region=" << probe.region << " glPcf=" << probe.shadow.packet[3][0] << " nativeLiteralPcf=" << mean/16
                << " delta=" << mean/16-probe.shadow.packet[3][0] << " diagnosticOnly=1 parityCertified=0" << std::setprecision(6) << LL_ENDL;
        }
    }
    if(!shadowControlPass) shadowControlRejected=unsigned(shadowInputs.size());
    LL_INFOS("Firedodo") << "NativeWaterShadowLiteralSummary v1 frame=" << reference.frame
        << " eligible=" << shadowInputs.size() << " skipped=" << wavePoints.size()-shadowInputs.size()
        << " pass=" << shadowControlPass << " points=" << shadowControlPoints << " rejected=" << shadowControlRejected
        << " samples=" << shadowControlPoints*16 << " differingSamples=" << shadowTapDifferences
        << " maxComparisonDifference=" << shadowTapMaxDifference << " bound=17x16"
        << " scope=shared-input-comparison-only diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    // Four reconstructed tap batches: GL/GL, native/native, native/GL basis,
    // GL/native basis. Each baseline must reproduce captured production PCF
    // before rotation-only differences can be interpreted.
    std::array<std::vector<firedodo_native::WaterShadowTapInputs>,4> rotationInputs;
    std::vector<unsigned> rotationIndices;
    std::vector<float> rotationNativePcf;
    std::vector<float> rotationNativeTapZeroError;
    unsigned rotationConstructionRejected=0;
    unsigned shadowInputAccepted=0,shadowInputRejected=0;
    unsigned shadowInputSkipped=0;
    for(const auto& point:wavePoints) if(!point.shadow.inputsComplete) ++shadowInputSkipped;
    bool shadowInputPass=false;
    if(!wavePoints.empty() && !owner->submitted && !owner->uncertain) {
        const char* stage="replace-retired-sparse-readback";
        owner->reconstructionReadback={};
        HRESULT hr=owner->reconstructionReadback.create(reinterpret_cast<ID3D12Device*>(mD3D12Device),unsigned(wavePoints.size()));
        if(SUCCEEDED(hr)) { stage="record-shadow-inputs";
            hr=owner->renderer.record(owner->waveSource,owner->waveView,false,false,false,false,false,false,false,false,true); }
        if(SUCCEEDED(hr)) stage="record-sparse-copies";
        for(unsigned point=0;SUCCEEDED(hr) && point<wavePoints.size();++point)
            for(unsigned plane=0;SUCCEEDED(hr) && plane<5;++plane)
                hr=owner->reconstructionReadback.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                    point,plane,wavePoints[point].x,wavePoints[point].y);
        if(SUCCEEDED(hr)) { stage="create-fresh-color-readback";
            hr=owner->readbacks[0].create(reinterpret_cast<ID3D12Device*>(mD3D12Device),owner->renderer.output(0),owner->width,owner->height); }
        if(SUCCEEDED(hr)) { stage="record-fresh-color-copy";
            hr=owner->readbacks[0].record(owner->renderer.readbackCommands(),owner->renderer.output(0)); }
        if(SUCCEEDED(hr)) { stage="submit"; hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; stage="wait-for-retirement"; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; } }
        owner->uncertain=owner->renderer.poisoned(); shadowInputPass=SUCCEEDED(hr);
        if(!shadowInputPass) LL_WARNS("Firedodo") << "NativeWaterShadowInputs v1 pass failed frame=" << reference.frame
            << " stage=" << stage << " hr=0x" << std::hex << hr << std::dec
            << " failedPassIsNotAgreement=1 no-replacement no-present" << LL_ENDL;
        const auto precision=firedodo_native::waterColorPrecisionFromGL(reference.internalFormat);
        const float tolerance=precision==firedodo_native::WaterColorPrecision::UNorm8?.00197f:
            precision==firedodo_native::WaterColorPrecision::Float16?.0005f:.00001f;
        if(shadowInputPass) for(unsigned point=0;point<wavePoints.size();++point) {
            const auto& probe=wavePoints[point]; const auto& gl=probe.shadow.inputs;
            if(!probe.shadow.inputsComplete) continue;
            firedodo_native::WaterShadowInputPacket native{};
            std::array<float,4> color{},originalFactors{};
            bool valid=probe.shadow.valid() && probe.shadow.inputsComplete && SUCCEEDED(owner->readbacks[0].copyRgbaPixel(probe.x,probe.y,color,true)) &&
                SUCCEEDED(owner->termReadbacks[3].copyRgbaPixel(probe.x,probe.y,originalFactors,true));
            for(unsigned plane=0;plane<5;++plane)
                valid=valid && SUCCEEDED(owner->reconstructionReadback.copy(point,plane,native[plane]));
            valid=valid && firedodo_native::validWaterShadowInputPacket(native) && std::isfinite(originalFactors[3]);
            float glColorError=0,nativeColorError=0;
            for(unsigned channel=0;channel<3;++channel) {
                valid=valid && std::isfinite(color[channel]);
                glColorError=std::max(glColorError,std::abs(probe.shadow.color[channel]-probe.measuredColor[channel]));
                nativeColorError=std::max(nativeColorError,std::abs(color[channel]-probe.measuredNativeColor[channel]));
            }
            const float glShadowError=std::abs(gl[4][3]-probe.originalGLShadow);
            const float nativeShadowError=std::abs(native[4][3]-originalFactors[3]);
            const bool accepted=valid && glColorError<=tolerance && nativeColorError<=tolerance &&
                glShadowError<=1e-6f && nativeShadowError<=1e-6f;
            LL_INFOS("Firedodo") << "NativeWaterShadowInputColorGate v1 frame=" << reference.frame
                << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                << " valid=" << valid << " glColorError=" << glColorError << " nativeColorError=" << nativeColorError
                << " glShadowError=" << glShadowError << " nativeShadowError=" << nativeShadowError
                << " storageTolerance=" << tolerance << " accepted=" << accepted
                << " failedProbeIsNotAgreement=1 parityCertified=0" << LL_ENDL;
            if(!accepted) { ++shadowInputRejected; continue; }
            ++shadowInputAccepted;
            // Original shadow stages were consumed before replacing the sparse
            // owner; use only their separately retained admitted PCF.
            std::array<firedodo_native::WaterShadowTapInputs,4> controls{};
            const bool constructed=probe.shadow.tapsComplete && probe.shadow.samplerAnisotropy==1 &&
                std::isfinite(shadowNativePcf[point]) && shadowNativePcf[point]>=0 &&
                firedodo_native::makeWaterShadowRotationInputs(gl,gl,controls[0]) &&
                firedodo_native::makeWaterShadowRotationInputs(native,native,controls[1]) &&
                firedodo_native::makeWaterShadowRotationInputs(native,gl,controls[2]) &&
                firedodo_native::makeWaterShadowRotationInputs(gl,native,controls[3]);
            if(constructed) {
                float firstError=0;
                for(unsigned axis=0;axis<3;++axis)
                    firstError=std::max(firstError,std::abs(controls[1][0][axis]-native[4][axis]));
                for(unsigned mode=0;mode<4;++mode) rotationInputs[mode].push_back(controls[mode]);
                rotationIndices.push_back(point); rotationNativePcf.push_back(shadowNativePcf[point]);
                rotationNativeTapZeroError.push_back(firstError);
            } else ++rotationConstructionRejected;
            for(unsigned plane=0;plane<5;++plane)
                LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterShadowInputs v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " plane=" << plane
                    << " gl=" << gl[plane][0] << ',' << gl[plane][1] << ',' << gl[plane][2] << ',' << gl[plane][3]
                    << " native=" << native[plane][0] << ',' << native[plane][1] << ',' << native[plane][2] << ',' << native[plane][3]
                    << " nativeMinusGL=" << native[plane][0]-gl[plane][0] << ',' << native[plane][1]-gl[plane][1]
                    << ',' << native[plane][2]-gl[plane][2] << ',' << native[plane][3]-gl[plane][3]
                    << " layout=biasedShadowXYZ-nDotL,slope-bias-referenceZ-angle,screenUV-screenPixel,cosine-sine-inverseResolution,tapZeroXYZ-finalShadow"
                    << " scope=cascade0-Poisson colorAndShadowGated=1 compilerPerturbationNotExcluded=1"
                    << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
        }
    }
    if(!shadowInputPass) shadowInputRejected=unsigned(wavePoints.size())-shadowInputSkipped;
    LL_INFOS("Firedodo") << "NativeWaterShadowInputsSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " pass=" << shadowInputPass << " points=" << shadowInputAccepted
        << " eligible=" << wavePoints.size()-shadowInputSkipped << " skipped=" << shadowInputSkipped
        << " rejected=" << shadowInputRejected << " bound=17 reusedFiveTargets=1 freshColorGate=1 extraGpuPasses=1"
        << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    unsigned rotationAccepted=0,rotationRejected=rotationConstructionRejected;
    bool rotationPass=!rotationIndices.empty();
    std::array<std::vector<firedodo_native::WaterShadowTapSamples>,4> rotationSamples;
    std::array<std::vector<bool>,4> rotationReadable;
    for(unsigned mode=0;mode<4 && rotationPass;++mode) {
        if(owner->submitted || owner->uncertain) { rotationPass=false; break; }
        const char* stage="record-rotation-literal-batch";
        HRESULT hr=owner->renderer.recordShadowControl(rotationInputs[mode]);
        if(SUCCEEDED(hr)) { stage="submit"; hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; stage="wait-for-retirement"; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; } }
        owner->uncertain=owner->renderer.poisoned(); rotationPass=SUCCEEDED(hr);
        if(!rotationPass) {
            LL_WARNS("Firedodo") << "NativeWaterShadowRotation v1 pass failed frame=" << reference.frame
                << " mode=" << mode << " stage=" << stage << " hr=0x" << std::hex << hr << std::dec
                << " failedPassIsNotAgreement=1 no-replacement no-present" << LL_ENDL;
            break;
        }
        rotationSamples[mode].resize(rotationIndices.size()); rotationReadable[mode].resize(rotationIndices.size());
        for(unsigned point=0;point<rotationIndices.size();++point)
            rotationReadable[mode][point]=SUCCEEDED(owner->renderer.copyShadowControl(point,rotationSamples[mode][point]));
    }
    if(rotationPass) for(unsigned point=0;point<rotationIndices.size();++point) {
        const auto& probe=wavePoints[rotationIndices[point]];
        std::array<float,4> means{};
        bool readable=true;
        float glCoordinateError=0,glTapError=0;
        for(unsigned mode=0;mode<4;++mode) {
            readable=readable && rotationReadable[mode][point];
            for(unsigned tap=0;tap<16;++tap) means[mode]+=rotationSamples[mode][point][tap][0]/16;
        }
        for(unsigned tap=0;tap<16;++tap) {
            for(unsigned axis=0;axis<3;++axis)
                glCoordinateError=std::max(glCoordinateError,std::abs(rotationInputs[0][point][tap][axis]-probe.shadow.taps[tap][axis]));
            glTapError=std::max(glTapError,std::abs(rotationSamples[0][point][tap][0]-probe.shadow.taps[tap][3]));
        }
        const float glMeanError=std::abs(means[0]-probe.shadow.packet[3][0]);
        const float nativeMeanError=std::abs(means[1]-rotationNativePcf[point]);
        const bool accepted=readable && glCoordinateError<=1e-7f && rotationNativeTapZeroError[point]<=1e-7f &&
            glTapError<=1e-6f && glMeanError<=1e-6f && nativeMeanError<=1e-6f;
        LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterShadowRotationGate v1 frame=" << reference.frame
            << " region=" << probe.region << " readable=" << readable << " glAllTapCoordinateError=" << glCoordinateError
            << " nativeTapZeroCoordinateError=" << rotationNativeTapZeroError[point] << " glAllTapComparisonError=" << glTapError
            << " glPcfError=" << glMeanError << " nativePcfError=" << nativeMeanError << " accepted=" << accepted
            << " nativeAllTapCoordinatesUnobserved=1 failedProbeIsNotAgreement=1 parityCertified=0" << std::setprecision(6) << LL_ENDL;
        if(!accepted) { ++rotationRejected; continue; }
        ++rotationAccepted;
        LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterShadowRotation v1 frame=" << reference.frame
            << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
            << " glBaselinePcf=" << means[0] << " nativeBaselinePcf=" << means[1]
            << " nativeWithGLRotationPcf=" << means[2] << " glWithNativeRotationPcf=" << means[3]
            << " nativeRotationContribution=" << means[2]-means[1] << " nativeResidualAfterRotation=" << means[2]-means[0]
            << " glRotationContribution=" << means[3]-means[0] << " glResidualAfterRotation=" << means[3]-means[1]
            << " fixedReceiverDepthRadius=1 basisOnlySwap=1 scope=reconstructed-cascade0-Poisson"
            << " cpuArithmeticGated=1 productionCompilerPerturbationNotExcluded=1 diagnosticOnly=1 parityCertified=0"
            << " no-replacement no-present" << std::setprecision(6) << LL_ENDL;
    }
    if(!rotationPass) rotationRejected+=unsigned(rotationIndices.size());
    LL_INFOS("Firedodo") << "NativeWaterShadowRotationSummary v1 frame=" << reference.frame
        << " eligible=" << rotationIndices.size() << " constructionRejected=" << rotationConstructionRejected
        << " pass=" << rotationPass << " points=" << rotationAccepted << " rejected=" << rotationRejected
        << " skipped=" << wavePoints.size()-shadowInputAccepted << " acceptedSamples=" << rotationAccepted*64
        << " bound=4x17x16 extraGpuPasses=4 reusedLiteralTarget=1 scope=reconstructed-cascade0-Poisson"
        << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    // Observe reference arithmetic without substituting any production color,
    // shadow, refraction or raster input. Replaces the unsuccessful automatic
    // shadow-reference candidate; retained original coordinate/color gates are
    // independent copies from earlier retired observations.
    bool referenceStagePass=false,referenceStageMeasured=false;
    unsigned referenceStageAccepted=0,referenceStageRejected=0;
    unsigned referenceStageSkipped=0;
    unsigned ownershipAccepted=0,ownershipRejected=0,ownershipSame=0,ownershipDifferent=0,ownershipNoGL=0;
    unsigned rasterAccepted=0,rasterRejected=0;
    unsigned rawRasterAccepted=0,rawRasterRejected=0;
    unsigned fragmentPairAttempted=0,fragmentPairAcceptedCount=0,fragmentPairSameCount=0;
    for(const auto& point:wavePoints) if(!point.nativeCoordinatesValid) ++referenceStageSkipped;
    if(!wavePoints.empty() && !owner->submitted && !owner->uncertain) {
        const char* stage="replace-retired-sparse-readback";
        owner->reconstructionReadback={};
        HRESULT hr=owner->reconstructionReadback.create(reinterpret_cast<ID3D12Device*>(mD3D12Device),unsigned(wavePoints.size()));
        if(SUCCEEDED(hr)) { stage="record-reference-stages";
            hr=owner->renderer.record(owner->waveSource,owner->waveView,false,false,false,false,false,false,false,false,false,false,true); }
        if(SUCCEEDED(hr)) stage="record-sparse-copies";
        for(unsigned point=0;SUCCEEDED(hr) && point<wavePoints.size();++point)
            for(unsigned plane=0;SUCCEEDED(hr) && plane<5;++plane)
                hr=owner->reconstructionReadback.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                    point,plane,wavePoints[point].x,wavePoints[point].y);
        if(SUCCEEDED(hr)) { stage="create-fresh-color-readback";
            hr=owner->readbacks[0].create(reinterpret_cast<ID3D12Device*>(mD3D12Device),owner->renderer.output(0),owner->width,owner->height); }
        if(SUCCEEDED(hr)) { stage="record-fresh-color-copy";
            hr=owner->readbacks[0].record(owner->renderer.readbackCommands(),owner->renderer.output(0)); }
        if(SUCCEEDED(hr)) { stage="submit"; hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; stage="wait-for-retirement"; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; } }
        owner->uncertain=owner->renderer.poisoned(); referenceStagePass=SUCCEEDED(hr);
        if(!referenceStagePass) LL_WARNS("Firedodo") << "NativeWaterReferenceStages v1 pass failed frame=" << reference.frame
            << " stage=" << stage << " hr=0x" << std::hex << hr << std::dec
            << " failedPassIsNotAgreement=1 diagnosticOnly=1 no-replacement no-present" << LL_ENDL;
        firedodo_native::WaterColorComparison candidateComparison;
        if(referenceStagePass) try {
            std::vector<float> candidateColor;
            referenceStageMeasured=SUCCEEDED(owner->readbacks[0].copyRgba32f(candidateColor,true)) &&
                firedodo_native::compareWaterColor(reference.color,after.color,candidateColor,
                    reference.width,reference.height,tolerance,candidateComparison);
        } catch(const std::exception&) { referenceStageMeasured=false; }
        if(referenceStageMeasured) LL_INFOS("Firedodo") << "NativeWaterReferenceStagesColor v1 frame=" << reference.frame
            << " tolerance=" << tolerance << " changedRgbPixels=" << candidateComparison.changedPixels
            << " baselineRaw=" << comparison.raw.mismatchedPixels << ',' << comparison.raw.meanAbsoluteError << ',' << comparison.raw.maximumError
            << " candidateRaw=" << candidateComparison.raw.mismatchedPixels << ',' << candidateComparison.raw.meanAbsoluteError << ',' << candidateComparison.raw.maximumError
            << " baselineMissing=" << comparison.nativeMissingPixels << " candidateMissing=" << candidateComparison.nativeMissingPixels
            << " candidateWorstPixel=" << candidateComparison.worst.x << ',' << candidateComparison.worst.y
            << " statsOrder=mismatched-mean-max unclassifiedWholeFrameStats=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
        if(referenceStageMeasured) for(unsigned point=0;point<wavePoints.size();++point) {
            auto& probe=wavePoints[point];
            // Independent admission: a reconstruction clone rejection must not
            // suppress a color-congruent raw output observation at the worst pixel.
            // Existing coordinate, ownership and vertex-hypothesis gates below
            // are neither relaxed nor overwritten by this diagnostic.
            firedodo_native::WaterReferenceStagePacket rawPacket{};
            std::array<float,4> rawColor{};
            bool rawRead=SUCCEEDED(owner->readbacks[0].copyRgbaPixel(probe.x,probe.y,rawColor,true));
            for(unsigned plane=0;plane<5;++plane)
                rawRead=rawRead && SUCCEEDED(owner->reconstructionReadback.copy(point,plane,rawPacket[plane]));
            firedodo_native::WaterFragmentOwnership rawOwnership;
            const bool rawOwnerValid=rawRead && firedodo_native::decodeWaterFragmentOwnership(rawPacket,
                owner->waveSource.draws(),owner->waveSource.indices().size(),rawOwnership);
            firedodo_native::WaterRawRasterPair rawPair;
            const bool rawAccepted=rawOwnerValid && firedodo_native::waterRawRasterPair(probe.rawRaster,
                probe.glReplayColor,rawPacket,rawColor,probe.measuredNativeColor,probe.x,probe.y,rawPair);
            float rawGLColorError=0,rawNativeColorError=0;
            for(unsigned channel=0;channel<4;++channel)
                rawGLColorError=std::max(rawGLColorError,std::abs(probe.rawRaster.color[channel]-probe.glReplayColor[channel]));
            for(unsigned channel=0;channel<3;++channel)
                rawNativeColorError=std::max(rawNativeColorError,std::abs(rawColor[channel]-probe.measuredNativeColor[channel]));
            firedodo_native::WaterFragmentOwnership glFragmentOwner;
            const bool glFragmentAccepted=firedodo_native::admitWaterGLFragmentOwnership(probe.glOwnership,
                probe.rawRaster,probe.glReplayColor,probe.x,probe.y,glFragmentOwner);
            const bool drawMappingMatches=firedodo_native::waterGLDrawRangesMatch(probe.glOwnership.draws,
                owner->waveSource.draws());
            const auto fragmentProductionOffset=(std::size_t(probe.y)*reference.width+probe.x)*4;
            const bool originalStoredRGBAMatches=fragmentProductionOffset+4<=after.color.size() &&
                std::memcmp(probe.glOwnership.originalColor.data(),after.color.data()+fragmentProductionOffset,
                    sizeof(probe.glOwnership.originalColor))==0 && probe.glOwnership.storageFormat==after.internalFormat;
            const bool fragmentPairAccepted=rawAccepted && glFragmentAccepted && drawMappingMatches && originalStoredRGBAMatches;
            const bool fragmentSame=fragmentPairAccepted && glFragmentOwner.primitive==rawOwnership.primitive &&
                glFragmentOwner.draw==rawOwnership.draw && glFragmentOwner.localPrimitive==rawOwnership.localPrimitive;
            probe.originalFragmentPairSame=fragmentSame;
            if(fragmentSame) probe.originalFragmentOwner=glFragmentOwner;
            ++fragmentPairAttempted; fragmentPairAcceptedCount+=fragmentPairAccepted; fragmentPairSameCount+=fragmentSame;
            LL_INFOS("Firedodo") << "NativeWaterFragmentOwnershipPair v1 frame=" << reference.frame
                << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                << " glAccepted=" << glFragmentAccepted << " nativeRawAccepted=" << rawAccepted
                << " drawMappingMatches=" << drawMappingMatches << " accepted=" << fragmentPairAccepted
                << " exactOriginalStoredRGBAMatches=" << originalStoredRGBAMatches
                << " same=" << fragmentSame << " glPrimitive=" << glFragmentOwner.primitive
                << " glDraw=" << glFragmentOwner.draw << " glLocal=" << glFragmentOwner.localPrimitive
                << " nativePrimitive=" << rawOwnership.primitive << " nativeDraw=" << rawOwnership.draw
                << " nativeLocal=" << rawOwnership.localPrimitive
                << " glSource=private-fragment-gl_PrimitiveID cpuCoverageNotUsed=1"
                << " originalGLProductionColorGated=1 exactOriginalStoredRGBAGated=1 globalObserverRGBAGateUnchanged=1"
                << " failedProbeIsNotAgreement=1 compilerPerturbationNotExcluded=1"
                << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
            LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterRawRasterGate v1 frame=" << reference.frame
                << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                << " glComplete=" << probe.rawRaster.valid(probe.x,probe.y) << " nativeRead=" << rawRead
                << " nativeOwnershipValid=" << rawOwnerValid << " exactGLRGBAError=" << rawGLColorError
                << " exactNativeRGBError=" << rawNativeColorError << " accepted=" << rawAccepted
                << " originalGLProductionColorGated=1 independentOfReconstruction=1 failedProbeIsNotAgreement=1"
                << " diagnosticOnly=1 parityCertified=0" << std::setprecision(6) << LL_ENDL;
            if(rawAccepted) {
                probe.rawRasterAccepted=true;
                for(unsigned c=0;c<3;++c) probe.rawNativeReference[c]=rawPacket[0][c];
                ++rawRasterAccepted;
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterRawRaster v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                    << " nativePrimitive=" << rawOwnership.primitive << " nativeDraw=" << rawOwnership.draw
                    << " glReference=" << probe.rawRaster.reference[0] << ',' << probe.rawRaster.reference[1] << ',' << probe.rawRaster.reference[2]
                    << " nativeReference=" << rawPacket[0][0] << ',' << rawPacket[0][1] << ',' << rawPacket[0][2]
                    << " nativeMinusGLReference=" << rawPair.referenceDelta[0] << ',' << rawPair.referenceDelta[1] << ',' << rawPair.referenceDelta[2]
                    << " glFragCoord=" << probe.rawRaster.position[0] << ',' << probe.rawRaster.position[1]
                    << ',' << probe.rawRaster.position[2] << ',' << probe.rawRaster.position[3]
                    << " nativeRawPSPositionW=" << rawPair.denominator.nativePositionW
                    << " nativeReciprocalWDouble=" << rawPair.denominator.nativeReciprocalW
                    << " nativeMinusGLReciprocalW=" << rawPair.denominator.delta
                    << " source=separate-term-clone-raw-outputs unchangedCoordinateExpressions=1 unchangedProviders=1"
                    << " unchangedVertexInterfaces=1 exactGLRGBAAndNativeRGBGated=1 GLPrimitiveUnobserved=1"
                    << " nativeReciprocalIsCPUConversion=1 originalRasterExecutionsUnobserved=1 privateCompilerPerturbationNotExcluded=1"
                    << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
            } else ++rawRasterRejected;
            if(!probe.nativeCoordinatesValid) continue;
            firedodo_native::WaterReferenceStagePacket packet{};
            std::array<float,4> color{};
            bool valid=probe.reconstruction.valid() && probe.reconstruction.coordinatesComplete &&
                SUCCEEDED(owner->readbacks[0].copyRgbaPixel(probe.x,probe.y,color,true));
            for(unsigned plane=0;plane<5;++plane)
                valid=valid && SUCCEEDED(owner->reconstructionReadback.copy(point,plane,packet[plane]));
            valid=valid && firedodo_native::validWaterReferenceStagePacket(packet);
            float nativeColorError=0,baselineReferenceError=0;
            for(unsigned channel=0;channel<3;++channel) {
                valid=valid && std::isfinite(color[channel]);
                nativeColorError=std::max(nativeColorError,std::abs(color[channel]-probe.measuredNativeColor[channel]));
                baselineReferenceError=std::max(baselineReferenceError,
                    std::abs(packet[0][channel]-probe.nativeCoordinates[0][channel]));
            }
            // This is observation only: no color/shadow input substitution.
            // Require exact fresh color, plus agreement with the separately
            // admitted baseline reference before interpreting stage deltas.
            const bool accepted=valid && nativeColorError==0 && baselineReferenceError<=1e-5f;
            LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterReferenceStagesGate v1 frame=" << reference.frame
                << " region=" << probe.region << " valid=" << valid << " nativeColorError=" << nativeColorError
                << " baselineReferenceError=" << baselineReferenceError << " baselineReferenceTolerance=1e-5 accepted=" << accepted
                << " originalGLColorGated=1 failedProbeIsNotAgreement=1 diagnosticOnly=1 parityCertified=0"
                << std::setprecision(6) << LL_ENDL;
            if(!accepted) { ++referenceStageRejected; continue; }
            ++referenceStageAccepted;
            const bool ownershipValid=firedodo_native::decodeWaterFragmentOwnership(packet,
                owner->waveSource.draws(),owner->waveSource.indices().size(),probe.nativeOwnership);
            const bool glTriangleValid=firedodo_native::validWaterVertexTriangleObservation(probe.vertexTriangle);
            if(!ownershipValid) ++ownershipRejected;
            else {
                ++ownershipAccepted;
                if(!glTriangleValid) ++ownershipNoGL;
                else if(probe.nativeOwnership.primitive==probe.vertexTriangle.primitive) ++ownershipSame;
                else ++ownershipDifferent;
            }
            LL_INFOS("Firedodo") << "NativeWaterFragmentOwnership v1 frame=" << reference.frame
                << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                << " complete=" << ownershipValid << " nativeDraw=" << probe.nativeOwnership.draw
                << " nativeLocalPrimitive=" << probe.nativeOwnership.localPrimitive
                << " nativeGlobalPrimitive=" << probe.nativeOwnership.primitive
                << " glModelValid=" << glTriangleValid << " glModelPrimitive=" << probe.vertexTriangle.primitive
                << " samePrimitive=" << (ownershipValid && glTriangleValid &&
                    probe.nativeOwnership.primitive==probe.vertexTriangle.primitive)
                << " freshNativeColorGated=1 baselineReferenceGated=1 GLPrimitiveIsCPUHypothesis=1"
                << " privatePSOObservation=1 originalNativeRasterPSOUnobserved=1 driverSpecializationNotExcluded=1"
                << " failedProbeIsNotAgreement=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
            firedodo_native::WaterRasterDenominator raster;
            float rasterGLColorError=0;
            for(unsigned channel=0;channel<3;++channel)
                rasterGLColorError=std::max(rasterGLColorError,
                    std::abs(probe.reconstruction.color[channel]-probe.glReplayColor[channel]));
            const bool rasterValid=ownershipValid && glTriangleValid &&
                rasterGLColorError==0 &&
                probe.nativeOwnership.primitive==probe.vertexTriangle.primitive &&
                firedodo_native::waterRasterDenominator(probe.reconstruction,packet,probe.x,probe.y,raster);
            if(rasterValid) ++rasterAccepted; else ++rasterRejected;
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterRasterDenominator v1 frame=" << reference.frame
                << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " complete=" << rasterValid
                << " glFragCoord=" << probe.reconstruction.rasterPosition[0] << ',' << probe.reconstruction.rasterPosition[1]
                << ',' << probe.reconstruction.rasterPosition[2] << ',' << probe.reconstruction.rasterPosition[3]
                << " nativeRawPSPositionW=" << packet[2][3]
                << " glReciprocalW=" << raster.glReciprocalW << " nativeReciprocalWDouble=" << raster.nativeReciprocalW
                << " nativeMinusGLReciprocalW=" << raster.delta
                << " exactGLCloneColorError=" << rasterGLColorError
                << " exactColorAndReferenceGated=1 nativeOwnershipGated=1 GLPrimitiveIsCPUHypothesis=1"
                << " nativeReciprocalIsCPUConversion=1 extraNativeGpuPasses=0 extraGLPixelPasses=1"
                << " originalRasterExecutionsUnobserved=1 privateCompilerPerturbationNotExcluded=1"
                << " failedProbeIsNotAgreement=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present"
                << std::setprecision(6) << LL_ENDL;
            const auto& gl=probe.reconstruction.coordinates;
            std::array<std::array<float,2>,4> uv{{{{packet[3][0],packet[3][1]}},{{packet[3][2],packet[3][3]}},
                {{packet[4][0],packet[4][1]}},{{packet[4][2],packet[4][3]}}}};
            std::array<float,4> uvError{};
            std::array<double,2> divisionModelError{};
            for(unsigned mode=0;mode<4;++mode) for(unsigned axis=0;axis<2;++axis)
                uvError[mode]=std::max(uvError[mode],std::abs(uv[mode][axis]-gl[1][axis+2]));
            for(unsigned mode=0;mode<2;++mode) for(unsigned axis=0;axis<2;++axis) {
                const double quotient=double(packet[mode+1][axis])/double(packet[mode+1][2])*.5+.5;
                divisionModelError[mode]=std::max(divisionModelError[mode],std::abs(double(uv[mode][axis])-quotient));
            }
            LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterReferenceStagesReference v1 frame=" << reference.frame
                << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                << " gl=" << gl[0][0] << ',' << gl[0][1] << ',' << gl[0][2]
                << " nativeBaseline=" << packet[0][0] << ',' << packet[0][1] << ',' << packet[0][2]
                << " glMatrixMul=" << packet[1][0] << ',' << packet[1][1] << ',' << packet[1][2]
                << " separatedPrecise=" << packet[2][0] << ',' << packet[2][1] << ',' << packet[2][2]
                << " originalGLVertexValuesUnobserved=1 arithmeticHypothesesOnly=1 compilerPerturbationNotExcluded=1"
                << " diagnosticOnly=1 parityCertified=0" << std::setprecision(6) << LL_ENDL;
            LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterReferenceStagesUV v1 frame=" << reference.frame
                << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                << " gl=" << gl[1][2] << ',' << gl[1][3]
                << " nativeBaseline=" << probe.nativeCoordinates[1][2] << ',' << probe.nativeCoordinates[1][3]
                << " glPerspective=" << uv[0][0] << ',' << uv[0][1]
                << " precisePerspective=" << uv[1][0] << ',' << uv[1][1]
                << " glHomogeneousLinear=" << uv[2][0] << ',' << uv[2][1]
                << " preciseHomogeneousLinear=" << uv[3][0] << ',' << uv[3][1]
                << " maxUvError=" << uvError[0] << ',' << uvError[1] << ',' << uvError[2] << ',' << uvError[3]
                << " perspectiveDivisionDoubleModelError=" << divisionModelError[0] << ',' << divisionModelError[1]
                << " modelNotOriginalShaderOracle=1 noNoiseQuantization=1 productionColorAndShadowUnchanged=1"
                << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
        }
    }
    if(!referenceStageMeasured) referenceStageRejected=unsigned(wavePoints.size())-referenceStageSkipped;
    if(!referenceStageMeasured) rawRasterRejected=unsigned(wavePoints.size());
    LL_INFOS("Firedodo") << "NativeWaterFragmentOwnershipSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " attempted=" << fragmentPairAttempted
        << " accepted=" << fragmentPairAcceptedCount << " rejected=" << fragmentPairAttempted-fragmentPairAcceptedCount
        << " unavailable=" << wavePoints.size()-fragmentPairAttempted << " same=" << fragmentPairSameCount
        << " different=" << fragmentPairAcceptedCount-fragmentPairSameCount
        << " bound=17 extraGLPixelPassesPerPoint=4 extraNativeGpuPasses=0"
        << " exactOriginalStoredRGBAGated=1 globalObserverRGBAGateUnchanged=1"
        << " unavailableIsNotAgreement=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    LL_INFOS("Firedodo") << "NativeWaterRawRasterSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " points=" << rawRasterAccepted << " rejected=" << rawRasterRejected
        << " pass=" << referenceStagePass << " colorMeasured=" << referenceStageMeasured
        << " bound=17 extraGLPixelPassesPerPoint=3 extraNativeGpuPasses=0 independentOfReconstruction=1"
        << " establishedTermCloneUnchanged=1 productionDefaultUnchanged=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    // Fixed original-worst and location-only residual roles, three native
    // passes each. No region-grid fallback after an absent/failed exact gate.
    // Reuse the tiny readbacks only after the previous GPU work has retired.
    unsigned reflectionEligible=0,reflectionCompleted=0,reflectionAcceptedCount=0;
    bool reflectionAbort=false;
    for(int region : {-1,-2}) {
        const WavePoint* reflectionPoint=nullptr;
        for(const auto& probe:wavePoints) if(probe.region==region && probe.rawRasterAccepted &&
            probe.reflection.valid() && probe.reflection.color==probe.glReplayColor &&
            probe.reflection.packet[4]==probe.glReflectionTerm) { reflectionPoint=&probe; break; }
        reflectionEligible+=reflectionPoint!=nullptr;
        unsigned reflectionPasses=0; bool reflectionAccepted=false;
        if(reflectionPoint && !reflectionAbort && !owner->submitted && !owner->uncertain) {
            const auto& probe=*reflectionPoint;
            firedodo_native::WaterReflectionObservation native;
            for(unsigned s=0;s<36;++s) native.packet[5+s/4][s%4]=-1;
            HRESULT hr=S_OK; const char* stage="create-reflection-readback";
            bool colorsExact=true;
            for(unsigned pass=0;pass<3 && SUCCEEDED(hr);++pass) {
                const firedodo_native::WaterReflectionControl control{probe.x,probe.y,int(pass)-1};
                stage="create-reflection-readback";
                // WaterSparseReadback::create rejects an already allocated owner.
                // The preceding point/pass has retired before this reset; a failed
                // or unretired attempt aborts the remaining role below.
                owner->reflectionReadbacks[pass]={};
                hr=owner->reflectionReadbacks[pass].create(reinterpret_cast<ID3D12Device*>(mD3D12Device),1);
                if(SUCCEEDED(hr)) { stage="record-reflection-control";
                    hr=owner->renderer.record(owner->waveSource,owner->waveView,false,false,false,false,
                        false,false,false,false,false,false,false,nullptr,&control); }
                for(unsigned plane=0;plane<5 && SUCCEEDED(hr);++plane)
                    hr=owner->reflectionReadbacks[pass].record(owner->renderer.readbackCommands(),
                        owner->renderer.termOutput(plane),0,plane,probe.x,probe.y);
                if(SUCCEEDED(hr)) hr=owner->reflectionColors[pass].create(reinterpret_cast<ID3D12Device*>(mD3D12Device),
                    owner->renderer.output(0),owner->width,owner->height);
                if(SUCCEEDED(hr)) hr=owner->reflectionColors[pass].record(owner->renderer.readbackCommands(),owner->renderer.output(0));
                if(SUCCEEDED(hr)) { stage="submit-reflection-control"; hr=owner->renderer.submit();
                    if(SUCCEEDED(hr)) { owner->submitted=true; stage="retire-reflection-control";
                        hr=owner->renderer.wait(30000); if(SUCCEEDED(hr)) owner->submitted=false; } }
                owner->uncertain=owner->renderer.poisoned();
                if(FAILED(hr)) break;
                ++reflectionPasses; stage="map-reflection-control";
                hr=owner->reflectionColors[pass].copyRgbaPixel(probe.x,probe.y,native.color,true);
                for(unsigned c=0;c<3;++c) colorsExact=colorsExact && std::isfinite(native.color[c]) &&
                    native.color[c]==probe.measuredNativeColor[c];
                for(unsigned plane=0;plane<5 && SUCCEEDED(hr);++plane) {
                    std::array<float,4> values{};
                    hr=owner->reflectionReadbacks[pass].copy(0,plane,values);
                    const unsigned target=pass?5+(pass-1)*5+plane:plane;
                    if(target<native.packet.size()) native.packet[target]=values;
                    else for(float value:values) colorsExact=colorsExact && value==-1;
                }
                if(!colorsExact || (pass==0 && native.packet[4]!=probe.nativeReflectionTerm)) break;
            }
            native.complete=SUCCEEDED(hr) && reflectionPasses==3;
            reflectionAbort=FAILED(hr);
            reflectionAccepted=native.valid() && colorsExact && native.packet[4]==probe.nativeReflectionTerm;
            LL_INFOS("Firedodo") << "NativeWaterReflectionAdmission v2 frame=" << reference.frame
                << " region=" << region << " pixel=" << probe.x << ',' << probe.y << " nativePacketValid=" << native.valid()
                << " exactNativeColor=" << colorsExact << " exactNativeTerm=" << (native.packet[4]==probe.nativeReflectionTerm)
                << " completedPasses=" << reflectionPasses << " accepted=" << reflectionAccepted
                << " failedProbeIsNotAgreement=1" << LL_ENDL;
            if(FAILED(hr)) LL_WARNS("Firedodo") << "NativeWaterReflectionStages v2 failed frame=" << reference.frame
                << " region=" << region << " stage=" << stage << " hr=0x" << std::hex << hr << std::dec << LL_ENDL;
            if(reflectionAccepted) {
                const auto& gl=probe.reflection.packet;
                const bool selectionEqual=std::equal(gl.begin()+5,gl.end(),native.packet.begin()+5) && gl[1][3]==native.packet[1][3];
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterReflectionStages v2 frame=" << reference.frame
                    << " region=" << region << " pixel=" << probe.x << ',' << probe.y << " origin=bottom-left accepted=1"
                    << " glCount=" << gl[1][3] << " nativeCount=" << native.packet[1][3]
                    << " orderedSelectionEqual=" << selectionEqual
                    << " glPositionLod=" << gl[0][0] << ',' << gl[0][1] << ',' << gl[0][2] << ',' << gl[0][3]
                    << " nativePositionLod=" << native.packet[0][0] << ',' << native.packet[0][1] << ',' << native.packet[0][2] << ',' << native.packet[0][3]
                    << " glDirection=" << gl[1][0] << ',' << gl[1][1] << ',' << gl[1][2]
                    << " nativeDirection=" << native.packet[1][0] << ',' << native.packet[1][1] << ',' << native.packet[1][2]
                    << " glWeights=" << gl[2][0] << ',' << gl[2][1] << ',' << gl[2][2] << ',' << gl[2][3]
                    << " nativeWeights=" << native.packet[2][0] << ',' << native.packet[2][1] << ',' << native.packet[2][2] << ',' << native.packet[2][3]
                    << " glRadiance=" << gl[3][0] << ',' << gl[3][1] << ',' << gl[3][2]
                    << " nativeRadiance=" << native.packet[3][0] << ',' << native.packet[3][1] << ',' << native.packet[3][2]
                    << " source=independent-color-and-term-gated-provider-replays"
                    << " originalRawColorGated=1 globalObserverGateNotWaived=1 residualLocationOnly=1 originalNotRebased=1"
                    << " perCubeSamplingUnobserved=1 postProbeEffectsUnobserved=1 attribution=unclassified parityCertified=0 no-replacement no-present" << LL_ENDL;
                for(unsigned slot=0;slot<unsigned(std::max(gl[1][3],native.packet[1][3]));++slot)
                    LL_INFOS("Firedodo") << "NativeWaterReflectionSelection v2 frame=" << reference.frame
                        << " region=" << region << " pixel=" << probe.x << ',' << probe.y << " slot=" << slot
                        << " glVolumeIndex=" << gl[5+slot/4][slot%4]
                        << " nativeVolumeIndex=" << native.packet[5+slot/4][slot%4]
                        << " orderedDuplicatePreserved=1 cubeLayerUnobserved=1" << LL_ENDL;
            }
        }
        reflectionCompleted+=reflectionPasses;
        reflectionAcceptedCount+=reflectionAccepted;
        LL_INFOS("Firedodo") << "NativeWaterReflectionPointSummary v2 frame=" << reference.frame
            << " region=" << region << " eligible=" << (reflectionPoint?1:0)
            << " completedPasses=" << reflectionPasses << " accepted=" << reflectionAccepted
            << " aborted=" << reflectionAbort
            << " fixedWorstResidualRoles=1 failedSlotNotReplaced=1 passesPerPoint=3"
            << " unavailableIsNotAgreement=1 diagnosticOnly=1 productionAccepted=0 no-replacement no-present" << LL_ENDL;
    }
    LL_INFOS("Firedodo") << "NativeWaterReflectionStagesSummary v2 frame=" << reference.frame
        << " eligible=" << reflectionEligible << " completedPasses=" << reflectionCompleted
        << " accepted=" << reflectionAcceptedCount
        << " pointBound=" << firedodo_native::WaterReflectionProbeSchedule::pointBound
        << " passBound=" << firedodo_native::WaterReflectionProbeSchedule::pointBound*
            firedodo_native::WaterReflectionProbeSchedule::passesPerPoint
        << " fixedWorstResidualRoles=1 failedSlotNotReplaced=1 retiredReadbacksReused=1"
        << " unavailableIsNotAgreement=1 globalObserverGateNotWaived=1 diagnosticOnly=1 productionAccepted=0 no-replacement no-present" << LL_ENDL;

    // Independent native-query LOD control at the same native UVs. Retain the
    // shared-GL-LOD result as a negative/difference control; do not overwrite it.
    // Late admission requires the exact original raw-raster colors AND fresh
    // staged-coordinate colors. Reuse only the retired tiny normal target.
    unsigned nativeLodEligible=0,nativeLodSkipped=0,nativeLodRejected=0,nativeLodAccepted=0;
    unsigned nativeLodApiMismatch=0,nativeLodRemainingMismatch=0;
    bool nativeLodPass=false;
    if(literalNormal && !owner->submitted && !owner->uncertain && owner->waveSource.parameters().blendFactor==0) {
        firedodo_native::WaterNormalControlSource source;
        const auto& textures=owner->waveSource.normalTextures();
        const bool sourceReady=!textures.empty() && firedodo_native::makeWaterNormalControlSource(textures[0],source);
        std::vector<firedodo_native::WaterExplicitInputs> inputs,previousInputs;
        std::vector<firedodo_native::WaterExplicitSamples> glResults;
        std::vector<unsigned> indices;
        for(unsigned point=0;point<wavePoints.size();++point) {
            const auto& probe=wavePoints[point];
            if(!sourceReady || !probe.rawRasterAccepted || !probe.nativeCoordinatesValid ||
               !probe.nativeWavesValid || !probe.nativeSamplingValid || !probe.nativeExplicitValid || !probe.reverseNormalValid) {
                ++nativeLodSkipped; continue;
            }
            ++nativeLodEligible;
            firedodo_native::WaterExplicitInputs requested{},previous{};
            firedodo_native::WaterExplicitSamples gl{};
            bool valid=firedodo_native::makeWaterNativeLodNormalInputs(probe.nativeWaves,probe.nativeSampling,requested) &&
                firedodo_native::makeWaterReverseNormalInputs(probe.nativeWaves,probe.sampling,previous);
            for(unsigned wave=0;valid && wave<3;++wave)
                valid=requested[wave][0]==previous[wave][0] && requested[wave][1]==previous[wave][1] &&
                    requested[wave][3]==previous[wave][3];
            firedodo_native::WaterColorErrorPixel location; location.valid=true; location.x=probe.x; location.y=probe.y;
            if(valid) try { valid=literalNormal(location,source,requested,gl); } catch(const std::exception&) { valid=false; }
            valid=valid && firedodo_native::validWaterExplicitPacket(gl);
            if(!valid) {
                ++nativeLodRejected;
                LL_WARNS("Firedodo") << "NativeWaterNativeLodNormalControl v1 rejected frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                    << " stage=literal-input-or-owned-source-replay unsupportedIsNotAgreement=1 no-replacement no-present" << LL_ENDL;
                continue;
            }
            inputs.push_back(requested); previousInputs.push_back(previous); glResults.push_back(gl); indices.push_back(point);
        }
        if(!inputs.empty()) {
            HRESULT hr=owner->renderer.recordExplicitNormal(inputs);
            if(SUCCEEDED(hr)) { hr=owner->renderer.submit();
                if(SUCCEEDED(hr)) { owner->submitted=true; hr=owner->renderer.wait(30000);
                    if(SUCCEEDED(hr)) owner->submitted=false; } }
            owner->uncertain=owner->renderer.poisoned(); nativeLodPass=SUCCEEDED(hr);
            if(!nativeLodPass) {
                nativeLodRejected+=unsigned(indices.size());
                LL_WARNS("Firedodo") << "NativeWaterNativeLodNormalControl v1 pass failed frame=" << reference.frame
                    << " hr=0x" << std::hex << hr << std::dec << " failedPassIsNotAgreement=1 no-replacement no-present" << LL_ENDL;
            }
            if(nativeLodPass) for(unsigned point=0;point<indices.size();++point) {
                const auto& probe=wavePoints[indices[point]]; const auto& gl=glResults[point];
                firedodo_native::WaterExplicitSamples native{};
                firedodo_native::WaterNormalLodTrace trace;
                if(FAILED(owner->renderer.copyExplicitNormal(point,native)) ||
                   !firedodo_native::makeWaterNormalLodTrace(probe.nativeExplicitAtNative,gl,native,probe.nativeWaves,trace)) {
                    ++nativeLodRejected; continue;
                }
                ++nativeLodAccepted;
                wavePoints[indices[point]].nativeLodLiteralReady=trace.apiExact && trace.nativeLiteralMatchesImplicit &&
                    probe.glExplicitAtNative==probe.nativeExplicitAtNative &&
                    native!=probe.nativeExplicitAtNative;
                for(const auto& wave:trace.lodShift) for(double value:wave)
                    wavePoints[indices[point]].nativeLodSampleMaximum=std::max(
                        wavePoints[indices[point]].nativeLodSampleMaximum,static_cast<float>(std::abs(value)));
                for(unsigned wave=0;wave<3;++wave) {
                    bool apiExact=true,implicitExact=true;
                    for(unsigned c=0;c<3;++c) { apiExact=apiExact && trace.api[wave][c]==0;
                        implicitExact=implicitExact && trace.remainingImplicitResidual[wave][c]==0; }
                    nativeLodApiMismatch+=!apiExact; nativeLodRemainingMismatch+=!implicitExact;
                    const auto& requested=inputs[point][wave]; const auto& previous=previousInputs[point][wave];
                    LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNativeLodNormalSample v1 frame=" << reference.frame
                        << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " wave=" << wave
                        << " normalTexture=0 source=" << source.resource << " ownedRevision=" << source.revision
                        << " sharedNativeUV=" << requested[0] << ',' << requested[1]
                        << " previousSharedGlLod=" << previous[2] << " sharedNativeUnclampedLod=" << requested[2]
                        << " lodDelta=" << double(requested[2])-previous[2] << " exactUVAndMarkerRetained=1"
                        << " glAtNativeLod=" << gl[wave][0] << ',' << gl[wave][1] << ',' << gl[wave][2]
                        << " nativeAtNativeLod=" << native[wave][0] << ',' << native[wave][1] << ',' << native[wave][2]
                        << " nativeMinusGL=" << trace.api[wave][0] << ',' << trace.api[wave][1] << ',' << trace.api[wave][2]
                        << " lodContribution=" << trace.lodShift[wave][0] << ',' << trace.lodShift[wave][1] << ',' << trace.lodShift[wave][2]
                        << " remainingImplicitResidual=" << trace.remainingImplicitResidual[wave][0] << ',' << trace.remainingImplicitResidual[wave][1] << ',' << trace.remainingImplicitResidual[wave][2]
                        << " priorImplicitResidual=" << trace.priorImplicitResidual[wave][0] << ',' << trace.priorImplicitResidual[wave][1] << ',' << trace.priorImplicitResidual[wave][2]
                        << " apiExact=" << apiExact << " nativeLiteralMatchesImplicit=" << implicitExact
                        << " lodSource=native-query-unclamped-both-apis rawRasterAndFreshCoordinateColorGated=1 blendFactorZeroRequired=1"
                        << " implicitFootprintNotReproduced=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present"
                        << std::setprecision(6) << LL_ENDL;
                }
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNativeLodNormalPoint v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                    << " apiExact=" << trace.apiExact << " nativeLiteralMatchesImplicit=" << trace.nativeLiteralMatchesImplicit
                    << " weightedLodContribution=" << trace.weightedLodShift[0] << ',' << trace.weightedLodShift[1] << ',' << trace.weightedLodShift[2]
                    << " weightedRemainingResidual=" << trace.weightedRemainingResidual[0] << ',' << trace.weightedRemainingResidual[1] << ',' << trace.weightedRemainingResidual[2]
                    << " weightedPriorResidual=" << trace.weightedPriorResidual[0] << ',' << trace.weightedPriorResidual[1] << ',' << trace.weightedPriorResidual[2]
                    << " closureResidual=" << trace.closureResidual[0] << ',' << trace.closureResidual[1] << ',' << trace.closureResidual[2]
                    << " sharedGlLodControlRetained=1 doubleAlgebraOnObservedFloatPackets=1 implicitFootprintNotReproduced=1"
                    << " epsilonUnchanged=.05 diagnosticOnly=1 parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
            }
        }
    } else nativeLodSkipped=unsigned(wavePoints.size());
    LL_INFOS("Firedodo") << "NativeWaterNativeLodNormalSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " eligible=" << nativeLodEligible << " skipped=" << nativeLodSkipped
        << " pass=" << nativeLodPass << " points=" << nativeLodAccepted << " rejected=" << nativeLodRejected
        << " apiSampleMismatch=" << nativeLodApiMismatch << " remainingImplicitSampleMismatch=" << nativeLodRemainingMismatch
        << " samples=" << nativeLodAccepted*3 << " pointBound=17 completedExtraGpuPasses=" << nativeLodPass
        << " retiredTinyTargetReused=1 originalControlsRetained=1 countsOnlyAccepted=1 unavailableIsNotAgreement=1"
        << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;

    // One native full-pixel counterfactual: original implicit decoded samples
    // -> literal native samples (negative) -> native UV/shared GL LOD samples.
    // NO UV/depth/epsilon injection. Scissor/primitive/draw ownership limits
    // execution; a fresh cached-original point and exact nine-plane negative
    // gate are mandatory. This does not waive independent full-observer gates.
    std::vector<firedodo_native::WaterNormalDiagnosticCandidate> normalLiteralCandidates;
    for(const auto& probe:wavePoints) {
        float score=0;
        for(unsigned c=0;c<3;++c) score=std::max(score,std::abs(probe.measuredNativeColor[c]-probe.measuredColor[c]));
        normalLiteralCandidates.push_back({probe.x,probe.y,score,probe.nativeLodSampleMaximum,
            probe.nativeLodLiteralReady && probe.rawRasterAccepted && probe.nativeCoordinatesValid &&
            probe.nativeOwnership.complete && probe.nativeWavesValid && probe.reverseNormalValid});
    }
    const auto normalSelection=normalSurvey?
        firedodo_native::selectWaterNormalDiagnosticSurvey(normalLiteralCandidates,tolerance):
        firedodo_native::selectWaterNormalDiagnosticPoint(normalLiteralCandidates,tolerance);
    unsigned normalLiteralAttempted=0,normalLiteralAccepted=0,normalGradientAttempted=0;
    unsigned normalFineMeasured=0,normalGradientAccepted=0;
    unsigned normalObservationAttempted=0,normalObservationMeasured=0,normalObservationAccepted=0;
    unsigned normalPairedAttempted=0,normalPairedAccepted=0;
    bool normalSurveyStateRestored=true;
    for(auto index:normalSelection.indices) if((!normalSurvey || normalSurveyStateRestored) && !owner->submitted && !owner->uncertain) {
        ++normalLiteralAttempted;
        const auto& probe=wavePoints[index];
        // Persist only already owned, color-admitted observations. No new GPU
        // readback, generated mips, CPU-predicted primitive or shader change.
        // The full original observer RGBA gate remains independent and unwaived.
        bool replaySaved=false; std::string replayPath,replayStage="input-admission";
        try {
            const auto& textures=owner->waveSource.normalTextures();
            const auto& actual=probe.originalFragmentOwner;
            const bool admitted=probe.originalFragmentPairSame && actual.complete &&
                probe.nativeOwnership.complete && actual.primitive==probe.nativeOwnership.primitive &&
                actual.draw==probe.nativeOwnership.draw && actual.localPrimitive==probe.nativeOwnership.localPrimitive &&
                probe.nativeRefractionValid && probe.depthControl &&
                probe.depthWidth==owner->width && probe.depthHeight==owner->height &&
                firedodo_native::validWaterDepthInputs(probe.depthInputs,owner->width,owner->height) &&
                firedodo_native::validWaterDepthSamples(probe.depthSamples) && probe.projectionControl &&
                std::memcmp(probe.projectionMatrix.data(),owner->projectionMatrixControl.data(),sizeof(probe.projectionMatrix))==0 &&
                owner->sceneSampling.captured &&
                !textures.empty() && owner->waveSource.parameters().blendFactor==0;
            if(admitted) {
                replayStage="texture-or-depth-bounds";
                firedodo_native::WaterNormalReplay replay;
                replay.frame=reference.frame; replay.revision=owner->revision;
                replay.width=owner->width; replay.height=owner->height; replay.x=probe.x; replay.y=probe.y;
                replay.primitive=static_cast<unsigned>(actual.primitive);
                replay.draw=static_cast<unsigned>(actual.draw); replay.localPrimitive=static_cast<unsigned>(actual.localPrimitive);
                replay.refScale=owner->waveSource.parameters().refScale;
                replay.shoreline=owner->waveSource.parameters().shorelineFade;
                replay.depthSampler=owner->sceneSampling.samplers[1];
                replay.inverseProjection=probe.projectionMatrix;
                replay.waves={probe.gl,probe.nativeWaves}; replay.sampling={probe.sampling,probe.nativeSampling};
                replay.coordinates={probe.reconstruction.coordinates,probe.nativeCoordinates};
                replay.refraction={probe.refraction,probe.nativeRefraction};
                replay.atGL={probe.explicitSamples,probe.nativeExplicitAtGL};
                replay.atNative={probe.glExplicitAtNative,probe.nativeExplicitAtNative};
                replay.originalGLColor=probe.glOwnership.originalColor;
                std::size_t textureBytes=0;
                for(const auto& mip:textures[0].mips) textureBytes+=mip.bytes.size();
                const bool bounded=textureBytes<=firedodo_native::WaterNormalReplay::maxTextureBytes &&
                    SUCCEEDED(owner->readbacks[0].copyRgbaPixel(probe.x,probe.y,replay.originalNativeColor,true)) &&
                    firedodo_native::captureWaterNormalReplayDepth(owner->sceneDepthControl,replay);
                if(bounded) {
                    replayStage="encode-packet-or-texture-validation";
                    replay.texture=textures[0];
                    std::vector<std::uint8_t> bytes;
                    if(firedodo_native::encodeWaterNormalReplay(replay,bytes)) {
                        replayStage="create-private-directory";
                        // Fresh private directory prevents replacing earlier captures.
                        const std::string directory=gDirUtilp->getExpandedFilename(LL_PATH_LOGS,
                            "firedodo-water-normal-replay-"+LLUUID::generateNewID().asString());
                        if(LLFile::mkdir(directory)==0) {
                            replayStage="write-and-close";
                            replayPath=directory+"/normal-depth.wnrp";
                            std::ofstream out(replayPath,std::ios::binary);
                            out.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
                            out.close();
                            if(out) {
                                replayStage="readback-and-exact-roundtrip";
                                std::ifstream in(replayPath,std::ios::binary);
                                firedodo_native::WaterNormalReplay verified;
                                std::vector<std::uint8_t> roundtrip;
                                replaySaved=firedodo_native::readWaterNormalReplay(in,verified) &&
                                    firedodo_native::encodeWaterNormalReplay(verified,roundtrip) && bytes==roundtrip;
                                if(replaySaved) replayStage="complete";
                            }
                        }
                    }
                }
            }
        } catch(const std::exception& e) {
            replayStage="exception";
            LL_WARNS("Firedodo") << "NativeWaterNormalReplay v1 export exception=" << e.what() << LL_ENDL;
        }
        LL_INFOS("Firedodo") << "NativeWaterNormalReplay v1 frame=" << reference.frame
            << " pixel=" << probe.x << ',' << probe.y << " saved=" << replaySaved << " stage=" << replayStage << " path=" << replayPath
            << " pointBound=" << (normalSurvey?3:1) << " textureByteBound=8388608 depthRoiBound=64x64 blendZeroRequired=1"
            << " actualFragmentPairAndStoredGLRGBAGated=1 originalDepthControlAndExactMatrixGated=1"
            << " readbackRoundtripRequired=1 extraGpuPasses=0"
            << " globalObserverRGBAGateUnchanged=1 originalRasterExecutionNotCaptured=1"
            << " unavailableIsNotAgreement=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
        firedodo_native::WaterNormalLiteralControl control;
        control.x=probe.x; control.y=probe.y; control.width=owner->width; control.height=owner->height;
        control.draw=static_cast<unsigned>(probe.nativeOwnership.draw);
        control.primitive=static_cast<unsigned>(probe.nativeOwnership.primitive);
        for(unsigned wave=0;wave<3;++wave) {
            for(unsigned c=0;c<3;++c) control.samples[wave][c]=probe.nativeWaves[wave+2][c];
            control.samples[wave][3]=1;
        }
        using NinePoint=firedodo_native::WaterNormalLiteralPoint;
        NinePoint baseline{},negative{},candidate{},restored{};
        unsigned passes=0; bool originalExact=false,negativeExact=false,candidateMeasured=false,restoreExact=false;
        bool retained=true,activeInvariants=false; HRESULT hr=S_OK;
        const auto execute=[&](unsigned phase,NinePoint& values) {
            if(owner->submitted || owner->uncertain) return E_PENDING;
            bool phaseRetained=false;
            HRESULT status=phase==3?owner->renderer.recordOriginalReplay(owner->waveSource,owner->waveView,phaseRetained):
                owner->renderer.recordNormalLiteralControl(owner->waveSource,owner->waveView,control,phaseRetained);
            retained=retained && phaseRetained;
            // Owners stay attached on submission failure/timeout. Recreate
            // ONLY before the new submission, after previous retirement.
            if(SUCCEEDED(status)) {
                owner->normalLiteralTerms={};
                status=owner->normalLiteralTerms.create(reinterpret_cast<ID3D12Device*>(mD3D12Device),1);
            }
            for(unsigned plane=0;plane<4 && SUCCEEDED(status);++plane) {
                auto* resource=plane==3?owner->renderer.depthOutput():owner->renderer.output(plane);
                auto& copy=owner->guardCandidateReadbacks[plane]; copy={};
                status=copy.create(reinterpret_cast<ID3D12Device*>(mD3D12Device),resource,owner->width,owner->height);
                if(SUCCEEDED(status)) status=copy.record(owner->renderer.readbackCommands(),resource);
            }
            for(unsigned plane=0;plane<5 && SUCCEEDED(status);++plane)
                status=owner->normalLiteralTerms.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                    0,plane,probe.x,probe.y);
            if(SUCCEEDED(status)) { status=owner->renderer.submit();
                if(SUCCEEDED(status)) { owner->submitted=true; status=owner->renderer.wait(30000);
                    if(SUCCEEDED(status)) owner->submitted=false; } }
            owner->uncertain=owner->renderer.poisoned();
            if(FAILED(status)) return status;
            ++passes;
            for(unsigned plane=0;plane<4 && SUCCEEDED(status);++plane)
                status=plane==3?owner->guardCandidateReadbacks[plane].copyR32fPixel(probe.x,probe.y,values[plane][0],true):
                    owner->guardCandidateReadbacks[plane].copyRgbaPixel(probe.x,probe.y,values[plane],true);
            for(unsigned plane=0;plane<5 && SUCCEEDED(status);++plane)
                status=owner->normalLiteralTerms.copy(0,plane,values[plane+4]);
            for(const auto& row:values) for(float value:row) if(!std::isfinite(value)) return E_UNEXPECTED;
            return status;
        };
        control.active=false; hr=execute(0,baseline);
        const std::size_t offset=(std::size_t(probe.y)*owner->width+probe.x)*4;
        originalExact=SUCCEEDED(hr) && offset+4<=originalNativeColor.size() &&
            std::memcmp(baseline[0].data(),originalNativeColor.data()+offset,4*sizeof(float))==0;
        if(originalExact) {
            control.active=true; hr=execute(1,negative);
            negativeExact=SUCCEEDED(hr) && firedodo_native::waterNormalLiteralPointExact(baseline,negative);
        }
        if(negativeExact) {
            control.samples=probe.nativeExplicitAtNative; hr=execute(2,candidate);
            candidateMeasured=SUCCEEDED(hr);
            activeInvariants=candidateMeasured && firedodo_native::waterNormalLiteralIndependentExact(baseline,candidate);
        }
        // Even a rejected negative must restore cached original target contents.
        if(!owner->submitted && !owner->uncertain) {
            const HRESULT restoreHr=execute(3,restored);
            restoreExact=SUCCEEDED(restoreHr) && firedodo_native::waterNormalLiteralPointExact(baseline,restored);
            if(SUCCEEDED(hr)) hr=restoreHr;
            if(FAILED(restoreHr)) owner->uncertain=true;
        }
        float originalError=originalExact?0.f:-1.f,candidateError=candidateMeasured?0.f:-1.f;
        for(unsigned c=0;c<3;++c) {
            if(originalExact) originalError=std::max(originalError,std::abs(baseline[0][c]-probe.measuredColor[c]));
            if(candidateMeasured) candidateError=std::max(candidateError,std::abs(candidate[0][c]-probe.measuredColor[c]));
        }
        normalSurveyStateRestored=normalSurveyStateRestored && restoreExact;
        const bool interpretable=originalExact && negativeExact && candidateMeasured && activeInvariants && restoreExact && retained;
        normalLiteralAccepted+=interpretable;
        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNormalLiteralControl v1 frame=" << reference.frame
            << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
            << " nativeDraw=" << control.draw << " nativePrimitive=" << control.primitive
            << " completedPasses=" << passes << " hr=0x" << std::hex << hr << std::dec
            << " inactiveOriginalRGBAExact=" << originalExact << " nativeLiteralNinePlaneExact=" << negativeExact
            << " candidateMeasured=" << candidateMeasured << " alphaFadeD32Exact=" << activeInvariants
            << " cachedOriginalNinePointRestoreExact=" << restoreExact << " cachedVSRootRasterTargets=" << retained
            << " interpretable=" << interpretable << " originalError=" << originalError
            << " candidateError=" << candidateError << " tolerance=" << tolerance
            << " selection=" << firedodo_native::waterNormalDiagnosticRole(normalSelection,index)
            << " selectionSampleMaximum=" << probe.nativeLodSampleMaximum
            << " baselineAboveTolerance=" << (originalExact && originalError>tolerance)
            << " recoveredPoint=" << (interpretable && originalError>tolerance && candidateError<=tolerance)
            << " originalRGB=" << baseline[0][0] << ',' << baseline[0][1] << ',' << baseline[0][2]
            << " candidateRGB=" << candidate[0][0] << ',' << candidate[0][1] << ',' << candidate[0][2]
            << " glRGB=" << probe.measuredColor[0] << ',' << probe.measuredColor[1] << ',' << probe.measuredColor[2]
            << " originalFinalGuardedDepth=" << baseline[1][0] << " candidateFinalGuardedDepth=" << candidate[1][0]
            << " control=native-UV-shared-GL-requested-LOD-decoded-normal-samples bound=1"
            << " onePixelScissor=1 sourcePrimitiveDrawRestricted=1 allImplicitSamplesBeforeInjection=1"
            << " noUvDepthThresholdInjection=1 epsilonUnchanged=.05 fullObserverGateNotWaived=1"
            << " failedControlIsNotAgreement=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present"
            << std::setprecision(6) << LL_ENDL;
        // Literal control must be interpretable, but RGB recovery is NOT a
        // prerequisite for a derivative measurement. No GL gradients or LOD
        // are supplied. Default native gradients still must match all NINE
        // original point planes exactly before measuring fine gradients.
        if(interpretable && !owner->submitted && !owner->uncertain) {
            ++normalGradientAttempted;
            firedodo_native::WaterNormalLiteralPoint gradientOriginal{},gradientNegative{},gradientFine{},gradientRestore{};
            control.policy=firedodo_native::WaterNormalSamplePolicy::NativeGradient;
            control.active=false; passes=0;
            HRESULT gradientHr=execute(0,gradientOriginal);
            const bool inactiveExact=SUCCEEDED(gradientHr) &&
                firedodo_native::waterNormalLiteralPointExact(baseline,gradientOriginal);
            bool nativeGradientExact=false,fineMeasured=false,independentExact=false,gradientRestored=false;
            if(inactiveExact) {
                control.active=true; gradientHr=execute(1,gradientNegative);
                nativeGradientExact=SUCCEEDED(gradientHr) &&
                    firedodo_native::waterNormalLiteralPointExact(gradientOriginal,gradientNegative);
            }
            if(nativeGradientExact) {
                control.policy=firedodo_native::WaterNormalSamplePolicy::NativeFineGradient;
                gradientHr=execute(2,gradientFine); fineMeasured=SUCCEEDED(gradientHr);
                independentExact=fineMeasured &&
                    firedodo_native::waterNormalLiteralIndependentExact(gradientOriginal,gradientFine);
            }
            if(!owner->submitted && !owner->uncertain) {
                const HRESULT restoreHr=execute(3,gradientRestore);
                gradientRestored=SUCCEEDED(restoreHr) &&
                    firedodo_native::waterNormalLiteralPointExact(gradientOriginal,gradientRestore);
                if(SUCCEEDED(gradientHr)) gradientHr=restoreHr;
                if(FAILED(restoreHr)) owner->uncertain=true;
            }
            float fineError=fineMeasured?0.f:-1.f;
            if(fineMeasured) for(unsigned c=0;c<3;++c)
                fineError=std::max(fineError,std::abs(gradientFine[0][c]-probe.measuredColor[c]));
            const bool gradientInterpretable=inactiveExact && nativeGradientExact && fineMeasured &&
                independentExact && gradientRestored && retained;
            normalSurveyStateRestored=normalSurveyStateRestored && gradientRestored;
            normalFineMeasured+=fineMeasured;
            normalGradientAccepted+=gradientInterpretable;
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNormalGradientControl v1 frame=" << reference.frame
                << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                << " nativeDraw=" << control.draw << " nativePrimitive=" << control.primitive
                << " completedPasses=" << passes << " hr=0x" << std::hex << gradientHr << std::dec
                << " inactiveOriginalNinePlaneExact=" << inactiveExact
                << " defaultNativeGradientNinePlaneExact=" << nativeGradientExact
                << " fineMeasured=" << fineMeasured << " alphaFadeD32Exact=" << independentExact
                << " cachedOriginalNinePointRestoreExact=" << gradientRestored
                << " cachedVSRootRasterTargets=" << retained << " interpretable=" << gradientInterpretable
                << " originalError=" << originalError << " fineError=" << fineError << " tolerance=" << tolerance
                << " selection=" << firedodo_native::waterNormalDiagnosticRole(normalSelection,index)
                << " selectionSampleMaximum=" << probe.nativeLodSampleMaximum
                << " literalRecoveryRequired=0 baselineAboveTolerance=" << (originalError>tolerance)
                << " rgbImproved=" << (gradientInterpretable && fineError<originalError)
                << " rgbWorse=" << (gradientInterpretable && fineError>originalError)
                << " newMismatch=" << (gradientInterpretable && originalError<=tolerance && fineError>tolerance)
                << " recoveredPoint=" << (gradientInterpretable && originalError>tolerance && fineError<=tolerance)
                << " originalRGB=" << gradientOriginal[0][0] << ',' << gradientOriginal[0][1] << ',' << gradientOriginal[0][2]
                << " fineRGB=" << gradientFine[0][0] << ',' << gradientFine[0][1] << ',' << gradientFine[0][2]
                << " glRGB=" << probe.measuredColor[0] << ',' << probe.measuredColor[1] << ',' << probe.measuredColor[2]
                << " originalRefractionRGB=" << gradientOriginal[4][0] << ',' << gradientOriginal[4][1] << ',' << gradientOriginal[4][2]
                << " fineRefractionRGB=" << gradientFine[4][0] << ',' << gradientFine[4][1] << ',' << gradientFine[4][2]
                << " originalFresnel=" << gradientOriginal[5][3] << " fineFresnel=" << gradientFine[5][3]
                << " originalFinalGuardedDepth=" << gradientOriginal[1][0] << " fineFinalGuardedDepth=" << gradientFine[1][0]
                << " control=native-ddx_fine-ddy_fine-SampleGrad allSixSamplesUnconditionalBeforeSelection=1"
                << " noGLUVLodOrGradientInjection=1 onePixelScissor=1 sourcePrimitiveDrawRestricted=1 bound=1"
                << " failedControlIsNotAgreement=1 fullObserverGateNotWaived=1 epsilonUnchanged=.05"
                << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present"
                << std::setprecision(6) << LL_ENDL;
            bool pairedStateReady=true;
            if(gradientInterpretable && !owner->submitted && !owner->uncertain) {
                // Diagnostic only: same captured full optics, own native UV/W
                // and unconditional derivatives. Never changes normal rendering.
                NinePoint quadInactive{},quadNegative{},quadWrongOwner{},quadCandidate{},quadRestore{};
                control.policy=firedodo_native::WaterNormalSamplePolicy::QuadGradient;
                control.quadNativeFine=true; control.active=false; passes=0;
                HRESULT quadHr=execute(0,quadInactive);
                const bool quadInactiveExact=SUCCEEDED(quadHr) &&
                    firedodo_native::waterNormalLiteralPointExact(baseline,quadInactive);
                bool quadNegativeExact=false,quadWrongOwnerExact=false,quadMeasured=false,quadIndependent=false;
                bool quadValid=false,quadRestored=false,quadWrongOwnerMeasured=false;
                if(quadInactiveExact) {
                    control.active=true; quadHr=execute(1,quadNegative);
                    quadNegativeExact=SUCCEEDED(quadHr) &&
                        firedodo_native::waterNormalLiteralPointExact(gradientFine,quadNegative);
                }
                const unsigned originalPrimitive=control.primitive;
                const auto& selectedDraw=owner->waveSource.draws()[control.draw];
                const bool wrongOwnerAvailable=selectedDraw.indexCount/3>1;
                if(quadNegativeExact && wrongOwnerAvailable) {
                    control.quadNativeFine=false;
                    const auto wrongLocal=probe.nativeOwnership.localPrimitive==0?1u:0u;
                    control.primitive=static_cast<unsigned>(selectedDraw.firstIndex/3+wrongLocal);
                    quadHr=execute(1,quadWrongOwner);
                    quadWrongOwnerMeasured=SUCCEEDED(quadHr);
                    quadWrongOwnerExact=quadWrongOwnerMeasured &&
                        firedodo_native::waterNormalLiteralPointExact(baseline,quadWrongOwner);
                    control.primitive=originalPrimitive;
                }
                if(quadNegativeExact && quadWrongOwnerExact) {
                    control.quadNativeFine=false; quadHr=execute(2,quadCandidate);
                    quadMeasured=SUCCEEDED(quadHr);
                    quadIndependent=quadMeasured &&
                        firedodo_native::waterNormalLiteralIndependentExact(baseline,quadCandidate);
                    quadValid=quadMeasured && quadCandidate[8][3]==1.f;
                }
                if(!owner->submitted && !owner->uncertain) {
                    const HRESULT restoreHr=execute(3,quadRestore);
                    quadRestored=SUCCEEDED(restoreHr) &&
                        firedodo_native::waterNormalLiteralPointExact(baseline,quadRestore);
                    if(SUCCEEDED(quadHr))quadHr=restoreHr;
                    if(FAILED(restoreHr))owner->uncertain=true;
                }
                const bool quadInterpretable=quadInactiveExact && quadNegativeExact && quadWrongOwnerExact &&
                    quadMeasured && quadIndependent && quadValid && quadRestored && retained;
                normalSurveyStateRestored=normalSurveyStateRestored && quadRestored;
                float quadError=quadMeasured?0.f:-1.f;
                if(quadMeasured)for(unsigned c=0;c<3;++c)
                    quadError=std::max(quadError,std::abs(quadCandidate[0][c]-probe.measuredColor[c]));
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNormalQuadControl v1 frame=" << reference.frame
                    << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
                    << " width=" << control.width << " height=" << control.height
                    << " nativeDraw=" << control.draw << " nativePrimitive=" << originalPrimitive
                    << " completedPasses=" << passes << " hr=0x" << std::hex << quadHr << std::dec
                    << " inactiveOriginalNinePlaneExact=" << quadInactiveExact
                    << " matchedGraphFineNinePlaneExact=" << quadNegativeExact
                    << " wrongOwnerAvailable=" << wrongOwnerAvailable << " wrongOwnerNinePlaneExact=" << quadWrongOwnerExact
                    << " wrongOwnerMeasured=" << quadWrongOwnerMeasured
                    << " wrongOwnerExactPlaneMask=" << (quadWrongOwnerMeasured?
                        firedodo_native::waterNormalLiteralExactPlaneMask(baseline,quadWrongOwner):0)
                    << " candidateMeasured=" << quadMeasured << " candidateGradientValid=" << quadValid
                    << " alphaFadeD32Exact=" << quadIndependent << " cachedOriginalNinePointRestoreExact=" << quadRestored
                    << " cachedVSRootRasterTargets=" << retained << " interpretable=" << quadInterpretable
                    << " originalError=" << originalError << " fineError=" << fineError
                    << " candidateError=" << quadError << " tolerance=" << tolerance
                    << " rgbImproved=" << (quadInterpretable && quadError<originalError)
                    << " rgbWorse=" << (quadInterpretable && quadError>originalError)
                    << " newMismatch=" << (quadInterpretable && originalError<=tolerance && quadError>tolerance)
                    << " recoveredPoint=" << (quadInterpretable && originalError>tolerance && quadError<=tolerance)
                    << " originalRGB=" << baseline[0][0] << ',' << baseline[0][1] << ',' << baseline[0][2]
                    << " candidateRGB=" << quadCandidate[0][0] << ',' << quadCandidate[0][1] << ',' << quadCandidate[0][2]
                    << " glRGB=" << probe.measuredColor[0] << ',' << probe.measuredColor[1] << ',' << probe.measuredColor[2]
                    << " originalRefractionRGB=" << baseline[4][0] << ',' << baseline[4][1] << ',' << baseline[4][2]
                    << " candidateRefractionRGB=" << quadCandidate[4][0] << ',' << quadCandidate[4][1] << ',' << quadCandidate[4][2]
                    << " originalFinalGuardedDepth=" << baseline[1][0] << " candidateFinalGuardedDepth=" << quadCandidate[1][0]
                    << " nativeUVAndReciprocalWOnly=1 allSixSamplesUnconditionalBeforeSelection=1"
                    << " invalidGradientLeavesImplicitNormals=1 termHighlightAlphaValidityWitness=1"
                    << " sameCompiledCandidateNegative=0 separateFineAndWrongOwnerControls=1"
                    << " sameOwnedSceneLightProbeInputs=1 onePixelScissor=1 sourcePrimitiveDrawRestricted=1 bound=1"
                    << " noGLUVLodOrGradientInjection=1 epsilonUnchanged=.05 fullObserverGateNotWaived=1"
                    << " failedControlIsNotAgreement=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present"
                    << std::setprecision(6) << LL_ENDL;
                control.quadNativeFine=false;
                if(normalQuadOnly && quadRestored && retained && wrongOwnerAvailable &&
                    !owner->submitted && !owner->uncertain) {
                    // Independent two-stage diagnostic. The failed combined
                    // quad color observer above stays rejected, never rebased.
                    ++normalPairedAttempted; passes=0;
                    control.quadSamplesOnly=true; control.active=true;
                    for(unsigned wave=0;wave<3;++wave) {
                        control.samples[wave]=probe.nativeWaves[wave+2]; control.samples[wave][3]=1.f;
                    }
                    const auto nativeSamples=control.samples;
                    firedodo_native::WaterExplicitSamples transported{};
                    std::array<NinePoint,3> sampleFine{},sampleInvalid{},sampleTransport{};
                    std::array<bool,3> fineExact{},invalidExact{},transportValid{};
                    firedodo_native::WaterExplicitInputs nativeInputs{};
                    const bool nativeInputsValid=probe.nativeSamplingValid &&
                        firedodo_native::makeWaterExplicitInputs(probe.nativeWaves,probe.nativeSampling,nativeInputs);
                    HRESULT pairedHr=S_OK;
                    unsigned acceptedWaves=0,sampleChanges=0,transportChanges=0;
                    if(nativeInputsValid)for(unsigned wave=0;wave<3;++wave) {
                        control.quadSampleExportWave=wave; control.quadNativeFine=true;
                        const std::array<float,2> uv{{nativeInputs[wave][0],nativeInputs[wave][1]}};
                        const auto anchors=[&](const NinePoint& value) {
                            return firedodo_native::waterNormalPairedSampleAnchorsExact(baseline,value,nativeSamples[wave],uv);
                        };
                        pairedHr=execute(1,sampleFine[wave]);
                        fineExact[wave]=SUCCEEDED(pairedHr) && anchors(sampleFine[wave]) &&
                            firedodo_native::waterNormalPairedFineExact(sampleFine[wave]);
                        if(!fineExact[wave])break;
                        control.quadNativeFine=false; control.quadWrongReciprocalW=true;
                        pairedHr=execute(1,sampleInvalid[wave]);
                        invalidExact[wave]=SUCCEEDED(pairedHr) && anchors(sampleInvalid[wave]) &&
                            firedodo_native::waterNormalPairedInvalidExact(sampleFine[wave],sampleInvalid[wave]);
                        control.quadWrongReciprocalW=false;
                        if(!invalidExact[wave])break;
                        pairedHr=execute(1,sampleTransport[wave]);
                        transportValid[wave]=SUCCEEDED(pairedHr) && anchors(sampleTransport[wave]) &&
                            sampleTransport[wave][7][2]==1.f && ((control.height&1u) ||
                            std::memcmp(sampleTransport[wave][6].data(),sampleFine[wave][5].data(),sizeof(sampleFine[wave][5]))==0);
                        if(!transportValid[wave])break;
                        transported[wave]=sampleTransport[wave][6]; ++acceptedWaves;
                        for(unsigned c=0;c<3;++c) {
                            sampleChanges+=transported[wave][c]!=nativeSamples[wave][c];
                            transportChanges+=transported[wave][c]!=sampleFine[wave][5][c];
                        }
                    }
                    // Restore the ORIGINAL full-color graph, not the sampling
                    // graph, even if any anchor or negative was rejected.
                    NinePoint sampleRestore{},nativeNegative{},wrongOwner{},pairedCandidate{},pairedRestore{};
                    const auto restoreOriginal=[&](NinePoint& value) {
                        if(owner->submitted || owner->uncertain)return false;
                        const HRESULT restoreHr=execute(3,value);
                        if(SUCCEEDED(pairedHr))pairedHr=restoreHr;
                        if(FAILED(restoreHr))owner->uncertain=true;
                        return SUCCEEDED(restoreHr) && firedodo_native::waterNormalLiteralPointExact(baseline,value);
                    };
                    const bool sampleRestored=restoreOriginal(sampleRestore);
                    control.quadSamplesOnly=false; control.quadNativeFine=false;
                    control.quadWrongReciprocalW=false; control.quadSampleExportWave=0;
                    control.policy=firedodo_native::WaterNormalSamplePolicy::Literal;
                    bool nativeNegativeExact=false,wrongOwnerExact=false,pairedMeasured=false,pairedIndependent=false;
                    if(acceptedWaves==3 && sampleRestored && retained && !owner->uncertain) {
                        control.samples=nativeSamples;
                        pairedHr=execute(1,nativeNegative);
                        nativeNegativeExact=SUCCEEDED(pairedHr) &&
                            firedodo_native::waterNormalLiteralPointExact(baseline,nativeNegative);
                    }
                    if(nativeNegativeExact) {
                        control.samples=transported;
                        const auto wrongLocal=probe.nativeOwnership.localPrimitive==0?1u:0u;
                        control.primitive=static_cast<unsigned>(selectedDraw.firstIndex/3+wrongLocal);
                        pairedHr=execute(1,wrongOwner);
                        wrongOwnerExact=SUCCEEDED(pairedHr) && firedodo_native::waterNormalLiteralPointExact(baseline,wrongOwner);
                        control.primitive=originalPrimitive;
                    }
                    if(wrongOwnerExact) {
                        pairedHr=execute(2,pairedCandidate); pairedMeasured=SUCCEEDED(pairedHr);
                        pairedIndependent=pairedMeasured &&
                            firedodo_native::waterNormalLiteralIndependentExact(baseline,pairedCandidate);
                    }
                    const bool pairedRestored=restoreOriginal(pairedRestore);
                    pairedStateReady=sampleRestored && pairedRestored;
                    normalSurveyStateRestored=normalSurveyStateRestored && pairedStateReady;
                    const bool pairedInterpretable=acceptedWaves==3 && sampleRestored && nativeNegativeExact &&
                        wrongOwnerExact && pairedMeasured && pairedIndependent && pairedRestored && retained;
                    normalPairedAccepted+=pairedInterpretable;
                    float pairedError=pairedMeasured?0.f:-1.f;
                    if(pairedMeasured)for(unsigned c=0;c<3;++c)
                        pairedError=std::max(pairedError,std::abs(pairedCandidate[0][c]-probe.measuredColor[c]));
                    for(unsigned wave=0;wave<3;++wave) {
                        const auto& value=sampleTransport[wave];
                        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNormalPairedSample v1 frame=" << reference.frame
                            << " pixel=" << probe.x << ',' << probe.y << " wave=" << wave
                            << " width=" << control.width << " height=" << control.height
                            << " nativeDraw=" << control.draw << " nativePrimitive=" << originalPrimitive
                            << " fineExact=" << fineExact[wave] << " wrongWUnavailableFineFallbackExact=" << invalidExact[wave]
                            << " transportAnchorsValid=" << transportValid[wave]
                            << " accepted=" << (fineExact[wave] && invalidExact[wave] && transportValid[wave] && sampleRestored && retained)
                            << " nativeUV=" << value[7][0] << ',' << value[7][1]
                            << " implicitNormal=" << value[4][0] << ',' << value[4][1] << ',' << value[4][2]
                            << " fineNormal=" << sampleFine[wave][5][0] << ',' << sampleFine[wave][5][1] << ',' << sampleFine[wave][5][2]
                            << " transportedNormal=" << value[6][0] << ',' << value[6][1] << ',' << value[6][2]
                            << " samplingColorNotCertified=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
                            << std::setprecision(6) << LL_ENDL;
                    }
                    LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNormalPairedControl v1 frame=" << reference.frame
                        << " pixel=" << probe.x << ',' << probe.y << " width=" << control.width << " height=" << control.height
                        << " selection=" << firedodo_native::waterNormalDiagnosticRole(normalSelection,index)
                        << " survey=" << normalSurvey << " oddHeight=" << (control.height%2==1)
                        << " nativeDraw=" << control.draw << " nativePrimitive=" << originalPrimitive
                        << " completedPasses=" << passes << " extraPassBound=14 hr=0x" << std::hex << pairedHr << std::dec
                        << " nativeInputsValid=" << nativeInputsValid << " acceptedWaves=" << acceptedWaves
                        << " sampleOriginalNineRestoreExact=" << sampleRestored << " nativeLiteralNineExact=" << nativeNegativeExact
                        << " wrongOwnerNineExact=" << wrongOwnerExact << " candidateMeasured=" << pairedMeasured
                        << " alphaFadeD32Exact=" << pairedIndependent << " originalNineRestoreExact=" << pairedRestored
                        << " cachedVSRootRasterTargets=" << retained << " interpretable=" << pairedInterpretable
                        << " sampleChangedComponents=" << sampleChanges << " transportChangedFromFine=" << transportChanges
                        << " evenTransportNoEffect=" << (control.height%2==0 && acceptedWaves==3 && transportChanges==0)
                        << " originalError=" << originalError << " candidateError=" << pairedError << " tolerance=" << tolerance
                        << " recoveredPoint=" << (pairedInterpretable && originalError>tolerance && pairedError<=tolerance)
                        << " newMismatch=" << (pairedInterpretable && originalError<=tolerance && pairedError>tolerance)
                        << " rgbWorse=" << (pairedInterpretable && pairedError>originalError)
                        << " originalRGB=" << baseline[0][0] << ',' << baseline[0][1] << ',' << baseline[0][2]
                        << " candidateRGB=" << pairedCandidate[0][0] << ',' << pairedCandidate[0][1] << ',' << pairedCandidate[0][2]
                        << " glRGB=" << probe.measuredColor[0] << ',' << probe.measuredColor[1] << ',' << probe.measuredColor[2]
                        << " nativeUVGradientOnly=1 literalGLNormalUsed=0 combinedQuadRejectionNotWaived=1"
                        << " samplingColorNotCertified=1 twoStageLiteralColorMeasured=1 epsilonUnchanged=.05"
                        << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present"
                        << std::setprecision(6) << LL_ENDL;
                    control.samples=nativeSamples; control.primitive=originalPrimitive;
                }
            }
            if(gradientInterpretable && pairedStateReady && (!normalSurvey || normalSurveyStateRestored) &&
                !owner->submitted && !owner->uncertain) {
                ++normalObservationAttempted;
                control.policy=firedodo_native::WaterNormalSamplePolicy::Literal;
                control.observationWave=0; control.active=false; passes=0;
                NinePoint observationInactive{},observationRestore{};
                std::array<NinePoint,3> observations{};
                std::array<bool,3> observationMeasured{},observationIndependent{},observationDefault{},observationReference{};
                HRESULT observationHr=execute(0,observationInactive);
                const bool observationInactiveExact=SUCCEEDED(observationHr) &&
                    firedodo_native::waterNormalLiteralPointExact(baseline,observationInactive);
                unsigned wavesMeasured=0;
                if(observationInactiveExact) for(unsigned wave=0;wave<3;++wave) {
                    control.active=true; control.observationWave=wave;
                    observationHr=execute(1,observations[wave]);
                    if(FAILED(observationHr)) break;
                    observationMeasured[wave]=true; ++wavesMeasured;
                    observationIndependent[wave]=firedodo_native::waterNormalObservationIndependentExact(baseline,observations[wave]);
                    const std::array<float,4> implicit{{probe.nativeWaves[wave+2][0],probe.nativeWaves[wave+2][1],probe.nativeWaves[wave+2][2],1}};
                    observationDefault[wave]=firedodo_native::waterNormalObservationDefaultExact(observations[wave],implicit);
                    observationReference[wave]=probe.nativeSamplingValid &&
                        firedodo_native::waterNormalObservationReferenceExact(observations[wave],probe.nativeWaves,probe.nativeSampling,wave);
                    // Extra exported registers can perturb the PS. Rejected
                    // observation is unavailable, NOT an original input oracle.
                    if(!observationIndependent[wave] || !observationDefault[wave] || !observationReference[wave]) break;
                }
                bool observationRestored=false;
                if(!owner->submitted && !owner->uncertain) {
                    const HRESULT restoreHr=execute(3,observationRestore);
                    observationRestored=SUCCEEDED(restoreHr) &&
                        firedodo_native::waterNormalLiteralPointExact(baseline,observationRestore);
                    if(SUCCEEDED(observationHr)) observationHr=restoreHr;
                    if(FAILED(restoreHr)) owner->uncertain=true;
                }
                unsigned wavesAccepted=0;
                normalSurveyStateRestored=normalSurveyStateRestored && observationRestored;
                for(unsigned wave=0;wave<3;++wave) {
                    const auto& value=observations[wave];
                    const bool accepted=observationInactiveExact && observationMeasured[wave] && observationIndependent[wave] &&
                        observationDefault[wave] && observationReference[wave] && observationRestored && retained;
                    wavesAccepted+=accepted;
                    unsigned derivativeChanges=0,sampleChanges=0;
                    if(accepted) {
                        for(unsigned c=0;c<4;++c) derivativeChanges+=value[4][c]!=value[5][c];
                        for(unsigned c=0;c<3;++c) sampleChanges+=value[7][c]!=value[8][c];
                    }
                    LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNormalGradientObservation v1 frame=" << reference.frame
                        << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " wave=" << wave
                        << " nativeDraw=" << control.draw << " nativePrimitive=" << control.primitive
                        << " measured=" << observationMeasured[wave] << " accepted=" << accepted
                        << " inactiveOriginalNinePlaneExact=" << observationInactiveExact
                        << " originalColorSpecNormalD32FadeExact=" << observationIndependent[wave]
                        << " defaultNormalSampleExact=" << observationDefault[wave] << " originalUVGradientQueryLODExact=" << observationReference[wave]
                        << " cachedOriginalNinePointRestoreExact=" << observationRestored << " cachedVSRootRasterTargets=" << retained
                        << " nativeUV=" << value[6][0] << ',' << value[6][1]
                        << " defaultDXDY=" << value[4][0] << ',' << value[4][1] << ',' << value[4][2] << ',' << value[4][3]
                        << " fineDXDY=" << value[5][0] << ',' << value[5][1] << ',' << value[5][2] << ',' << value[5][3]
                        << " nativeImplicitQueryLOD=" << value[6][2] << " fineCalculatedLOD=" << value[6][3]
                        << " defaultNormal=" << value[7][0] << ',' << value[7][1] << ',' << value[7][2]
                        << " fineNormal=" << value[8][0] << ',' << value[8][1] << ',' << value[8][2]
                        << " derivativesChanged=" << derivativeChanges << " normalComponentsChanged=" << sampleChanges
                        << " changedCountsOnlyWhenAccepted=1 nativeTopLeftDy=1 calculatedFineLodNotHardwareOracle=1 lodCalculationRhoFloor=1e-30"
                        << " samplesAndDerivativesBeforeSelection=1 noNormalUVLodInjection=1 fullObserverGateNotWaived=1"
                        << " unavailableIsNotAgreement=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present"
                        << std::setprecision(6) << LL_ENDL;
                }
                normalObservationMeasured+=wavesMeasured; normalObservationAccepted+=wavesAccepted;
                LL_INFOS("Firedodo") << "NativeWaterNormalGradientObservationSummary v1 frame=" << reference.frame
                    << " expectedWaves=3 measured=" << wavesMeasured << " accepted=" << wavesAccepted
                    << " unavailable=" << (3-wavesAccepted) << " completedPasses=" << passes
                    << " hr=0x" << std::hex << observationHr << std::dec << " restored=" << observationRestored
                    << " extraPassBound=5 sameSelectedPoint=1 fullObserverGateNotWaived=1"
                    << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
                control.observationWave=3;
            }
        }
    }
    LL_INFOS("Firedodo") << "NativeWaterNormalDiagnosticSummary v1 frame=" << reference.frame
        << " expectedObservations=" << normalLiteralCandidates.size() << " selectorValid=" << normalSelection.valid
        << " eligibleObservations=" << normalSelection.eligibleObservations
        << " unavailableObservations=" << normalSelection.unavailableObservations
        << " aboveToleranceObservations=" << normalSelection.aboveToleranceObservations
        << " selected=" << normalSelection.indices.size() << " lodEffectFallback=" << normalSelection.fallback
        << " literalAttempted=" << normalLiteralAttempted << " literalAccepted=" << normalLiteralAccepted
        << " gradientAttempted=" << normalGradientAttempted << " fineMeasured=" << normalFineMeasured
        << " gradientInterpretable=" << normalGradientAccepted
        << " observationAttempted=" << normalObservationAttempted << " observationWavesMeasured=" << normalObservationMeasured
        << " observationWavesAccepted=" << normalObservationAccepted
        << " pairedAttempted=" << normalPairedAttempted << " pairedAccepted=" << normalPairedAccepted
        << " ownerSubmitted=" << owner->submitted << " ownerUncertain=" << owner->uncertain
        << " observationBound=17 pointBound=" << (normalSurvey?3:1)
        << " perPointPassBound=13 derivativeObservationExtraPassBound=5 pairedExtraPassBound=14 literalRecoveryRequired=0"
        << " productionToleranceUnchanged=.002 failedOrUnavailableIsNotAgreement=1"
        << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;

    if(normalQuadOnly) {
        if(normalSurvey)LL_INFOS("Firedodo") << "NativeWaterNormalSurveySummary v1 frame=" << reference.frame
            << " width=" << reference.width << " height=" << reference.height << " oddHeight=" << (reference.height%2==1)
            << " selected=" << normalSelection.indices.size() << " pointBound=3"
            << " pairedAttempted=" << normalPairedAttempted << " pairedAccepted=" << normalPairedAccepted
            << " lowErrorControls=" << std::count(normalSelection.roles.begin(),normalSelection.roles.end(),2u)
            << " originalStateRestored=" << normalSurveyStateRestored
            << " ownerSubmitted=" << owner->submitted << " ownerUncertain=" << owner->uncertain
            << " laterFactorPrimitiveMatrixSkipped=1 unavailableIsNotAgreement=1"
            << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
        LL_INFOS("Firedodo") << "NativeWaterNormalQuadOnlySummary v1 frame=" << reference.frame
            << " width=" << reference.width << " height=" << reference.height
            << " oddHeight=" << (reference.height%2==1)
            << " selected=" << normalSelection.indices.size()
            << " ownerSubmitted=" << owner->submitted << " ownerUncertain=" << owner->uncertain
            << " laterFactorPrimitiveMatrixSkipped=1 negativeAndRestoreGatesUnchanged=1"
            << " unavailableIsNotAgreement=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present"
            << LL_ENDL;
        return true; // The dedicated request never enters the later legacy matrix.
    }

    // Pair already retired forward/reverse literal controls with independently
    // color-admitted staged coordinates and exact original raw-raster colors.
    // No new GPU passes, mutation or implicit-footprint parity assumption.
    unsigned wavePathAccepted=0,wavePathRejected=0;
    for(const auto& probe:wavePoints) {
        firedodo_native::WaterWavePathInputs inputs;
        inputs.glWaves=probe.gl; inputs.nativeWaves=probe.nativeWaves;
        inputs.glCoordinates=probe.reconstruction.coordinates; inputs.nativeCoordinates=probe.nativeCoordinates;
        inputs.glAtGL=probe.explicitSamples; inputs.nativeAtGL=probe.nativeExplicitAtGL;
        inputs.glAtNative=probe.glExplicitAtNative; inputs.nativeAtNative=probe.nativeExplicitAtNative;
        inputs.blendFactor=owner->waveSource.parameters().blendFactor;
        inputs.refScale=owner->waveSource.parameters().refScale;
        inputs.width=owner->width; inputs.height=owner->height;
        inputs.originalRasterColorAccepted=probe.rawRasterAccepted;
        inputs.freshCoordinateColorAccepted=probe.nativeCoordinatesValid;
        firedodo_native::WaterWavePathTrace trace;
        const bool available=probe.nativeWavesValid && probe.nativeExplicitValid && probe.reverseNormalValid &&
            probe.reconstruction.coordinatesComplete && firedodo_native::makeWaterWavePathTrace(inputs,trace);
        if(!available) { ++wavePathRejected; continue; }
        ++wavePathAccepted;
        for(unsigned wave=0;wave<3;++wave)
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterWavePathSample v1 frame=" << reference.frame
                << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y << " wave=" << wave
                << " uvContribution=" << trace.uv[wave][0] << ',' << trace.uv[wave][1] << ',' << trace.uv[wave][2]
                << " apiContribution=" << trace.api[wave][0] << ',' << trace.api[wave][1] << ',' << trace.api[wave][2]
                << " glLiteralResidual=" << trace.glLiteralResidual[wave][0] << ',' << trace.glLiteralResidual[wave][1] << ',' << trace.glLiteralResidual[wave][2]
                << " nativeImplicitResidual=" << trace.nativeImplicitResidual[wave][0] << ',' << trace.nativeImplicitResidual[wave][1] << ',' << trace.nativeImplicitResidual[wave][2]
                << " sharedRequestedGlLod=1 blendFactorZeroRequired=1 implicitFootprintNotReproduced=1"
                << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterWavePath v1 frame=" << reference.frame
            << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
            << " apiAtGlExact=" << trace.apiAtGLExact << " apiAtNativeExact=" << trace.apiAtNativeExact
            << " glLiteralMatchesImplicit=" << trace.glLiteralMatchesImplicit
            << " nativeLiteralMatchesImplicit=" << trace.nativeLiteralMatchesImplicit
            << " weightedUv=" << trace.weightedUv[0] << ',' << trace.weightedUv[1] << ',' << trace.weightedUv[2]
            << " weightedApi=" << trace.weightedApi[0] << ',' << trace.weightedApi[1] << ',' << trace.weightedApi[2]
            << " weightedGlResidual=" << trace.weightedGlResidual[0] << ',' << trace.weightedGlResidual[1] << ',' << trace.weightedGlResidual[2]
            << " weightedNativeResidual=" << trace.weightedNativeResidual[0] << ',' << trace.weightedNativeResidual[1] << ',' << trace.weightedNativeResidual[2]
            << " weightedClosureResidual=" << trace.weightedClosureResidual[0] << ',' << trace.weightedClosureResidual[1] << ',' << trace.weightedClosureResidual[2]
            << " observedRawWaveDelta=" << trace.observedRawWaveDelta[0] << ',' << trace.observedRawWaveDelta[1] << ',' << trace.observedRawWaveDelta[2]
            << " waveArithmeticResidual=" << trace.waveArithmeticResidual[0] << ',' << trace.waveArithmeticResidual[1] << ',' << trace.waveArithmeticResidual[2]
            << " referenceTexels=" << trace.referenceTexels[0] << ',' << trace.referenceTexels[1]
            << " waveOffsetTexels=" << trace.waveOffsetTexels[0] << ',' << trace.waveOffsetTexels[1]
            << " distanceOffsetTexels=" << trace.distanceOffsetTexels[0] << ',' << trace.distanceOffsetTexels[1]
            << " offsetArithmeticTexels=" << trace.offsetArithmeticTexels[0] << ',' << trace.offsetArithmeticTexels[1]
            << " observedOffsetTexels=" << trace.observedOffsetTexels[0] << ',' << trace.observedOffsetTexels[1]
            << " additionArithmeticTexels=" << trace.additionArithmeticTexels[0] << ',' << trace.additionArithmeticTexels[1]
            << " observedUnclampedTexels=" << trace.observedUnclampedTexels[0] << ',' << trace.observedUnclampedTexels[1]
            << " doubleAlgebraOnObservedFloatPackets=1 unclampedOnly=1 rawRasterAndFreshCoordinateColorGated=1"
            << " roundingAndCompilerPerturbationNotExcluded=1 implicitFootprintNotReproduced=1"
            << " epsilonUnchanged=.05 extraGpuPasses=0 diagnosticOnly=1 parityCertified=0 no-replacement no-present"
            << std::setprecision(6) << LL_ENDL;
    }
    LL_INFOS("Firedodo") << "NativeWaterWavePathSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " points=" << wavePathAccepted << " rejected=" << wavePathRejected
        << " bound=17 extraGpuPasses=0 existingLiteralControlsOnly=1 unavailableIsNotAgreement=1"
        << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;

    // Independent water-Z (one pixel) and warped-scene-Z (four unique pixels)
    // controls. Warp adds an independent native calculation and third injection;
    // native-Z negative control must reproduce all baseline packet bits AND
    // original native RGB before either GL-Z or calculated-Z is interpretable.
    // A third, separately labelled one-pixel control covers DIFFERENT sampled
    // warped depths. Do not weaken the existing equal-depth arithmetic gates.
    // Its GL-Z injection asks only whether the guard branch explains RGB here;
    // it does not reproduce GL sampling or certify a production fix.
    // Fourth independent control substitutes UV ONLY at the guard's real native
    // depth lookup/reconstruction, not captured GL depth or either literal Z.
    // Reuse the same admitted boundary selection, exact negative and two-pass
    // bound. Rejected coordinate clones are never inputs to this intervention.
    for(unsigned guardKind=0;guardKind<4;++guardKind) {
    const bool uvBoundaryControl=guardKind==3;
    const bool warpControl=guardKind!=0,depthBoundaryControl=guardKind>=2;
    const unsigned guardPointBound=guardKind==1?4u:1u;
    const char* guardLog=uvBoundaryControl?"NativeWaterDepthUvGuardControl":depthBoundaryControl?"NativeWaterDepthBoundaryGuardControl":
        warpControl?"NativeWaterWarpGuardControl":"NativeWaterGuardControl";
    const unsigned guardOwnerBase=warpControl?2u:0u;
    std::vector<firedodo_native::WaterGuardPointCandidate> guardCandidates;
    guardCandidates.reserve(wavePoints.size());
    for(const auto& probe:wavePoints) {
        guardCandidates.push_back({probe.x,probe.y,0,false});
        if(!probe.rawRasterAccepted || !probe.nativeRefractionValid || !probe.nativeWavesValid ||
           !firedodo_native::validWaterRefractionPacket(probe.refraction) ||
           probe.refraction[3][3]==probe.nativeRefraction[3][3] ||
           probe.gl[2][3]!=probe.refraction[3][0] ||
           probe.nativeWaves[2][3]!=probe.nativeRefraction[3][0]) continue;
        if(depthBoundaryControl) {
            if(owner->sceneSampling.samplers[1].filter!=firedodo_native::WaterSceneFilter::Point ||
               !firedodo_native::waterDepthBoundaryGuardEligible(probe.refraction,probe.nativeRefraction)) continue;
        } else if(warpControl) {
            // Use the color-admitted base term export, never a rejected
            // instrumented reconstruction clone. Same fetched warped depth
            // but unequal reconstructed Z is the distinct hypothesis here.
            if(probe.refraction[2][2]!=probe.nativeRefraction[2][2] ||
               probe.refraction[2][3]==probe.nativeRefraction[2][3]) continue;
        } else if(probe.refraction[2][3]!=probe.nativeRefraction[2][3]) continue;
        const unsigned plane=warpControl?2u:3u,component=warpControl?3u:0u;
        float score=std::abs(probe.refraction[plane][component]-probe.nativeRefraction[plane][component]);
        if(warpControl) { score=0;
            for(unsigned c=0;c<3;++c) score=std::max(score,std::abs(probe.measuredNativeColor[c]-probe.measuredColor[c])); }
        guardCandidates.back().score=score; guardCandidates.back().eligible=true;
    }
    const auto guardIndices=firedodo_native::selectWaterGuardPoints(guardCandidates,guardPointBound);
    unsigned guardBatchMeasured=0,guardBatchAccepted=0,foldedBatchAccepted=0,guardBatchPasses=0;
    for(unsigned selection=0;selection<guardIndices.size();++selection) {
    const WavePoint* guardPoint=&wavePoints[guardIndices[selection]];
    unsigned guardPasses=0; bool guardMeasured=false,guardAccepted=false;
    bool nativeFoldedMeasured=false,nativeFoldedAccepted=false;
    float nativeFoldedZ=0;
    if(warpControl && !depthBoundaryControl && guardPoint && !owner->submitted && !owner->uncertain) {
        const auto& probe=*guardPoint;
        firedodo_native::WaterProjectionInputs inputs{};
        for(auto& input:inputs) input={{probe.nativeRefraction[1][0],probe.nativeRefraction[1][1],probe.nativeRefraction[2][2],1}};
        HRESULT hr=owner->renderer.recordProjectionControl({inputs},true);
        if(SUCCEEDED(hr)) { hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; } }
        owner->uncertain=owner->renderer.poisoned();
        firedodo_native::WaterProjectionSamples result{};
        if(SUCCEEDED(hr)) hr=owner->renderer.copyProjectionControl(0,result);
        nativeFoldedMeasured=SUCCEEDED(hr) && result[0]==result[1] && result[0]==result[2];
        if(nativeFoldedMeasured) nativeFoldedZ=result[0][3];
        LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterWarpFoldedCalculation v1 frame=" << reference.frame
            << " pixel=" << probe.x << ',' << probe.y << " measured=" << nativeFoldedMeasured
            << " hr=0x" << std::hex << hr << std::dec << " nativeUvDepth=" << inputs[0][0] << ',' << inputs[0][1] << ',' << inputs[0][2]
            << " nativeMatrix=1 resultZ=" << nativeFoldedZ << " observedGLZ=" << probe.refraction[2][3]
            << " glLiteralNotInput=1 bound=one-row-three-columns extraGpuPass=1 diagnosticOnly=1 no-replacement no-present"
            << std::setprecision(6) << LL_ENDL;
    }
    if(guardPoint && !owner->submitted && !owner->uncertain) {
        const auto& probe=*guardPoint;
        std::array<firedodo_native::WaterRefractionPacket,3> packets{};
        std::array<std::array<float,4>,3> colors{};
        const auto exactGuardBaseline=[&](const firedodo_native::WaterRefractionPacket& packet,
            const std::array<float,4>& color) {
            if(depthBoundaryControl) {
                std::array<float,4> originalRGBA{};
                const std::size_t offset=(std::size_t(probe.y)*owner->width+probe.x)*4;
                if(offset+4>originalNativeColor.size()) return false;
                std::copy_n(originalNativeColor.data()+offset,4,originalRGBA.data());
                return firedodo_native::waterDepthBoundaryGuardBaselineExact(
                    probe.nativeRefraction,packet,originalRGBA,color);
            }
            bool exact=packet==probe.nativeRefraction;
            for(unsigned c=0;c<3;++c) exact=exact && color[c]==probe.measuredNativeColor[c];
            return exact;
        };
        HRESULT hr=S_OK; const char* stage="create-guard-readback";
        for(unsigned pass=0;pass<(nativeFoldedMeasured?3u:2u) && SUCCEEDED(hr);++pass) {
            firedodo_native::WaterGuardControl control{probe.x,probe.y,
                warpControl?(pass==2?nativeFoldedZ:pass?probe.refraction[2][3]:probe.nativeRefraction[2][3]):
                    (pass?probe.refraction[3][0]:probe.nativeRefraction[3][0]),warpControl && !uvBoundaryControl};
            if(uvBoundaryControl) {
                control.waterZ=0; control.depthUv=true;
                const auto& packet=pass?probe.refraction:probe.nativeRefraction;
                control.guardUv={{packet[1][0],packet[1][1]}};
            }
            auto& packetReadback=owner->guardReadbacks[guardOwnerBase+pass];
            auto& colorReadback=owner->guardColors[guardOwnerBase+pass];
            stage="create-guard-readback";
            // Sparse owners are single-record. Recycle the owner slot only
            // here, after previous-point fences/maps and the submitted/poison
            // gates above. A timeout retains every in-flight resource.
            packetReadback={};
            hr=packetReadback.create(reinterpret_cast<ID3D12Device*>(mD3D12Device),1);
            if(SUCCEEDED(hr)) { stage="record-guard-control";
                hr=owner->renderer.record(owner->waveSource,owner->waveView,false,false,true,false,
                    false,false,false,false,false,false,false,&control); }
            for(unsigned plane=0;plane<5 && SUCCEEDED(hr);++plane) {
                stage="record-guard-packet";
                hr=packetReadback.record(owner->renderer.readbackCommands(),
                    owner->renderer.termOutput(plane),0,plane,probe.x,probe.y);
            }
            if(SUCCEEDED(hr)) { stage="create-guard-color";
                hr=colorReadback.create(reinterpret_cast<ID3D12Device*>(mD3D12Device),
                    owner->renderer.output(0),owner->width,owner->height); }
            if(SUCCEEDED(hr)) { stage="record-guard-color";
                hr=colorReadback.record(owner->renderer.readbackCommands(),owner->renderer.output(0)); }
            if(SUCCEEDED(hr)) { stage="submit-guard-control"; hr=owner->renderer.submit();
                if(SUCCEEDED(hr)) { owner->submitted=true; stage="retire-guard-control";
                    hr=owner->renderer.wait(30000); if(SUCCEEDED(hr)) owner->submitted=false; } }
            owner->uncertain=owner->renderer.poisoned();
            if(FAILED(hr)) break;
            ++guardPasses; stage="map-guard-control";
            hr=colorReadback.copyRgbaPixel(probe.x,probe.y,colors[pass],true);
            for(unsigned plane=0;plane<5 && SUCCEEDED(hr);++plane)
                hr=packetReadback.copy(0,plane,packets[pass][plane]);
            // Do not spend the second replay on an already incongruent control.
            if(pass==0 && SUCCEEDED(hr)) {
                if(!exactGuardBaseline(packets[0],colors[0])) break;
            }
        }
        guardMeasured=SUCCEEDED(hr) && guardPasses>=2;
        if(FAILED(hr)) LL_WARNS("Firedodo") << guardLog << " v1 failed frame=" << reference.frame
            << " stage=" << stage << " hr=0x" << std::hex << hr << std::dec
            << " failedProbeIsNotAgreement=1 diagnosticOnly=1 no-replacement no-present" << LL_ENDL;
        const bool exactBaseline=exactGuardBaseline(packets[0],colors[0]);
        float baselineError=0,candidateError=0;
        for(unsigned c=0;c<3;++c) {
            baselineError=std::max(baselineError,std::abs(probe.measuredNativeColor[c]-probe.measuredColor[c]));
            candidateError=std::max(candidateError,std::abs(colors[1][c]-probe.measuredColor[c]));
        }
        const bool unchanged=guardMeasured && (uvBoundaryControl?
            firedodo_native::waterDepthUvGuardInputsUnchanged(packets[0],packets[1]):warpControl?
            firedodo_native::waterWarpGuardControlInputsUnchanged(packets[0],packets[1],probe.refraction[2][3]):
            firedodo_native::waterGuardControlInputsUnchanged(packets[0],packets[1],probe.refraction[3][0]));
        bool finiteColor=true;
        for(const auto& color:colors) for(float c:color) finiteColor=finiteColor && std::isfinite(c);
        const bool candidateAlphaExact=firedodo_native::waterBaselineFloatBits(colors[0][3])==
            firedodo_native::waterBaselineFloatBits(colors[1][3]);
        guardAccepted=guardMeasured && exactBaseline && unchanged && finiteColor &&
            (!depthBoundaryControl || candidateAlphaExact);
        if(warpControl && !depthBoundaryControl) {
            const bool foldedInputsUnchanged=guardPasses==3 &&
                firedodo_native::waterWarpFoldedInputsUnchanged(packets[0],packets[2]) && packets[2][2][3]==nativeFoldedZ;
            nativeFoldedAccepted=guardMeasured && guardPasses==3 && exactBaseline && foldedInputsUnchanged && finiteColor;
            float error=0;
            for(unsigned c=0;c<3;++c) error=std::max(error,std::abs(colors[2][c]-probe.measuredColor[c]));
            LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterWarpFoldedControlPoint v1 frame=" << reference.frame
                << " pixel=" << probe.x << ',' << probe.y << " region=" << probe.region
                << " selection=" << selection << " measured=" << (guardPasses==3)
                << " exactBaselinePacketAndRGB=" << exactBaseline << " unchangedNonTargetPreGuardInputs=" << foldedInputsUnchanged
                << " accepted=" << nativeFoldedAccepted << " calculatedNativeWarpZ=" << nativeFoldedZ
                << " guardGlNativeComputed=" << probe.refraction[3][3] << ',' << packets[0][3][3] << ',' << packets[2][3][3]
                << " baselineColorError=" << baselineError << " computedColorError=" << error
                << " colorErrorsOnlyInterpretableWhenAccepted=1 nativeUvDepthAndMatrixOnly=1 glLiteralNotInput=1 epsilonUnchanged=.05"
                << " baselineVSBytecodeExact=1 singlePixelScissor=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present"
                << std::setprecision(6) << LL_ENDL;
        }
        LL_INFOS("Firedodo") << std::setprecision(9) << guardLog << "Point v1 frame=" << reference.frame
            << " region=" << probe.region << " pixel=" << probe.x << ',' << probe.y
            << " measured=" << guardMeasured << " exactBaselinePacketAndRGB=" << exactBaseline
            << " unchangedNonTargetPreGuardInputs=" << unchanged << " accepted=" << guardAccepted
            << " waterZGlNative=" << probe.refraction[3][0] << ',' << probe.nativeRefraction[3][0]
            << " warpZGlNative=" << probe.refraction[2][3] << ',' << probe.nativeRefraction[2][3]
            << " sampledWarpDepthGlNative=" << probe.refraction[2][2] << ',' << probe.nativeRefraction[2][2]
            << " sampledDepthDisagreementControl=" << depthBoundaryControl
            << " negativePacketAndOriginalRGBAExactRequired=" << depthBoundaryControl
            << " candidateAlphaExact=" << candidateAlphaExact
            << " guardMarginGlNative=" << probe.refraction[3][0]-(probe.refraction[2][3]-.05f)
            << ',' << probe.nativeRefraction[3][0]-(probe.nativeRefraction[2][3]-.05f)
            << " guardGlNativeControl=" << probe.refraction[3][3] << ',' << packets[0][3][3] << ',' << packets[1][3][3]
            << " baselineColorError=" << baselineError << " candidateColorError=" << candidateError
            << " colorErrorsOnlyInterpretableWhenAccepted=1 literalZOnlyAtGuard=" << !uvBoundaryControl << " shorelineFadeUnchanged=1"
            << " literalWarpZ=" << (warpControl && !uvBoundaryControl) << " literalWaterZ=" << !warpControl
            << " literalUvOnlyAtGuard=" << uvBoundaryControl
            << " originalRgbUvInputsRetained=" << uvBoundaryControl
            << " nativeUv=" << probe.nativeRefraction[1][0] << ',' << probe.nativeRefraction[1][1]
            << " glUv=" << probe.refraction[1][0] << ',' << probe.refraction[1][1]
            << " controlSampledDepth=" << packets[1][2][2] << " controlReconstructedZ=" << packets[1][2][3]
            << " controlSampledDepthMatchesGL=" << (guardMeasured && packets[1][2][2]==probe.refraction[2][2])
            << " nativeTextureSamplerAndMatrixOnly=" << uvBoundaryControl
            << " extraGLPasses=0 productionAccepted=0"
            << " baselineVSBytecodeExact=1 singlePixelScissor=1 privateCompilerPerturbationNotExcluded=1"
            << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
    }
    LL_INFOS("Firedodo") << guardLog << "Summary v1 frame=" << reference.frame
        << " eligible=" << bool(guardPoint) << " passes=" << guardPasses << " measured=" << guardMeasured
        << " pixel=" << guardPoint->x << ',' << guardPoint->y << " selection=" << selection
        << " accepted=" << guardAccepted << " bound=" << (warpControl && !depthBoundaryControl?
            "one-pixel-three-retired-passes":"one-pixel-two-retired-passes")
        << " nativeFoldedMeasured=" << nativeFoldedMeasured << " nativeFoldedAccepted=" << nativeFoldedAccepted << " epsilonUnchanged=.05"
        << " equalWarpDepthRequired=" << !warpControl << " equalSampledWarpDepthRequired=" << (warpControl && !depthBoundaryControl)
        << " unequalSampledWarpDepthRequired=" << depthBoundaryControl
        << " rawRasterColorGated=1 originalGLPrimitiveUnobserved=1 productionDefaultUnchanged=1"
        << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    guardBatchMeasured+=guardMeasured; guardBatchAccepted+=guardAccepted;
    foldedBatchAccepted+=nativeFoldedAccepted; guardBatchPasses+=guardPasses;
    }
    LL_INFOS("Firedodo") << guardLog << "BatchSummary v1 frame=" << reference.frame
        << " selectedUnique=" << guardIndices.size() << " measured=" << guardBatchMeasured
        << " accepted=" << guardBatchAccepted << " nativeFoldedAccepted=" << foldedBatchAccepted
        << " retiredInjectionPasses=" << guardBatchPasses << " pointBound=" << guardPointBound
        << " perPointCalculationPassBound=" << (warpControl && !depthBoundaryControl)
        << " perPointInjectionPassBound=" << (warpControl && !depthBoundaryControl?3:2)
        << " duplicatesExcluded=1 unavailableIsNotAgreement=1 diagnosticOnly=1 no-replacement no-present" << LL_ENDL;
    }
    LL_INFOS("Firedodo") << "NativeWaterRasterDenominatorSummary v1 frame=" << reference.frame
        << " points=" << rasterAccepted << " rejected=" << rasterRejected
        << " colorOrReferenceRejected=" << referenceStageRejected << " skipped=" << referenceStageSkipped
        << " extraNativeGpuPasses=0 extraGLPixelPassesPerPoint=1 unchangedVertexInterfaces=1"
        << " productionDefaultUnchanged=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    LL_INFOS("Firedodo") << "NativeWaterFragmentOwnershipSummary v1 frame=" << reference.frame
        << " pass=" << referenceStagePass << " colorMeasured=" << referenceStageMeasured
        << " points=" << ownershipAccepted << " invalidMetadata=" << ownershipRejected
        << " sameGLModelPrimitive=" << ownershipSame << " differentGLModelPrimitive=" << ownershipDifferent
        << " noGLModel=" << ownershipNoGL << " colorOrReferenceRejected=" << referenceStageRejected
        << " skipped=" << referenceStageSkipped
        << " bound=17 extraGpuPasses=0 reusedReferenceStageAlpha=1 productionDefaultUnchanged=1"
        << " GLPrimitiveIsCPUHypothesis=1 privatePSOObservation=1 originalNativeRasterPSOUnobserved=1"
        << " failedProbeIsNotAgreement=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    LL_INFOS("Firedodo") << "NativeWaterReferenceStagesSummary v1 frame=" << reference.frame
        << " expected=" << wavePoints.size() << " pass=" << referenceStagePass << " colorMeasured=" << referenceStageMeasured
        << " points=" << referenceStageAccepted << " rejected=" << referenceStageRejected << " skipped=" << referenceStageSkipped
        << " bound=17 extraGpuPasses=1 reusedFiveTargets=1 replacesUnsuccessfulShadowCandidate=1 freshColorReadback=1"
        << " productionDefaultUnchanged=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    // Exact retained baseline VS bytecode in a private no-raster SO companion.
    // No arithmetic replacement, no pixel/color writes, no original-PSO claim.
    unsigned vertexEligible=0,vertexAccepted=0,vertexRejected=0;
    unsigned vertexWaveAccepted=0,vertexWaveRejected=0,vertexWaveExact=0;
    unsigned setupModelsAccepted=0,setupModelsRejected=0;
    for(const auto& point:wavePoints) if(firedodo_native::validWaterVertexTriangleObservation(point.vertexTriangle)) ++vertexEligible;
    bool vertexPass=false; std::vector<firedodo_native::NativeWaterVertexOutput> nativeVertices;
    if(vertexEligible && !owner->submitted && !owner->uncertain) {
        const char* stage="record-baseline-vertex-output";
        HRESULT hr=owner->renderer.recordVertexOutput(owner->waveSource,owner->waveView);
        if(SUCCEEDED(hr)) { stage="submit"; hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; stage="wait-for-retirement"; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; } }
        if(SUCCEEDED(hr)) { stage="read-vertex-count-and-values"; hr=owner->renderer.copyVertexOutput(nativeVertices); }
        vertexPass=SUCCEEDED(hr); owner->uncertain=owner->renderer.poisoned();
        if(!vertexPass) LL_WARNS("Firedodo") << "NativeWaterD3D12VertexCapture v1 failed frame=" << reference.frame
            << " stage=" << stage << " hr=0x" << std::hex << hr << std::dec
            << " failedProbeIsNotAgreement=1 diagnosticOnly=1 no-replacement no-present" << LL_ENDL;
    }
    if(vertexPass) for(auto& point:wavePoints) if(firedodo_native::validWaterVertexTriangleObservation(point.vertexTriangle)) {
        const auto& gl=point.vertexTriangle;
        const bool pairing=gl.emittedCount==nativeVertices.size() && gl.primitive<nativeVertices.size()/3;
        if(!pairing) { ++vertexRejected; ++vertexWaveRejected; continue; }
        ++vertexAccepted;
        for(unsigned v=0;v<3;++v) {
            const auto& native=nativeVertices[gl.primitive*3+v]; const auto& value=gl.vertices[v];
            // D3D clip z is depth-remapped. Compare reference xyz directly;
            // compare clip z to the algebraic GL .5*(z+w) model, NOT reversal
            // of native rounding or a new GL output observation.
            LL_INFOS("Firedodo") << std::setprecision(9) << "NativeWaterD3D12VertexPair v1 frame=" << reference.frame
                << " region=" << point.region << " pixel=" << point.x << ',' << point.y
                << " primitive=" << gl.primitive << " vertex=" << v
                << " fragmentOwnershipValid=" << point.nativeOwnership.complete
                << " nativeFragmentPrimitive=" << point.nativeOwnership.primitive
                << " sameFragmentPrimitive=" << (point.nativeOwnership.complete && point.nativeOwnership.primitive==gl.primitive)
                << " glClip=" << value.clip[0] << ',' << value.clip[1] << ',' << value.clip[2] << ',' << value.clip[3]
                << " nativeClip=" << native.clip[0] << ',' << native.clip[1] << ',' << native.clip[2] << ',' << native.clip[3]
                << " nativeMinusGLClipXYW=" << double(native.clip[0])-value.clip[0] << ','
                << double(native.clip[1])-value.clip[1] << ',' << double(native.clip[3])-value.clip[3]
                << " depthRemapDoubleModelError=" << double(native.clip[2])-.5*(double(value.clip[2])+value.clip[3])
                << " glReference=" << value.reference[0] << ',' << value.reference[1] << ',' << value.reference[2]
                << " nativeReference=" << native.reference[0] << ',' << native.reference[1] << ',' << native.reference[2]
                << " nativeMinusGLReference=" << double(native.reference[0])-value.reference[0] << ','
                << double(native.reference[1])-value.reference[1] << ',' << double(native.reference[2])-value.reference[2]
                << " source=baseline-VS-bytecode-private-stream-output indexedOrderAndCountChecked=1"
                << " GLCloneColorAndReferenceGated=1 originalGLVertexValuesUnobserved=1"
                << " driverSpecializationNotExcluded=1 originalNativeRasterPSOUnobserved=1"
                << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
        }
        std::array<std::array<float,6>,3> nativeWave{};
        for(unsigned v=0;v<3;++v) nativeWave[v]=firedodo_native::nativeWaterVertexWaveCoordinates(nativeVertices[gl.primitive*3+v]);
        firedodo_native::WaterVertexWaveTrace trace;
        const bool waveAccepted=point.nativeWavesValid && firedodo_native::makeWaterVertexWaveTrace(gl,nativeWave,
            nativeVertices.size(),point.nativeOwnership.complete,point.nativeOwnership.primitive,
            point.rawRasterAccepted,point.nativeCoordinatesValid,trace);
        if(!waveAccepted) { ++vertexWaveRejected; continue; }
        ++vertexWaveAccepted; vertexWaveExact+=trace.allVertexExact;
        point.vertexWaveAccepted=true;
        for(unsigned v=0;v<3;++v) {
            const auto glWave=firedodo_native::waterVertexWaveCoordinates(gl.vertices[v]);
            for(unsigned wave=0;wave<3;++wave) {
                const unsigned c=wave*2;
                const unsigned uvPlane=wave==2?1:0,uvOffset=wave==1?2:0;
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterVertexWavePair v1 frame=" << reference.frame
                    << " region=" << point.region << " pixel=" << point.x << ',' << point.y
                    << " primitive=" << gl.primitive << " vertex=" << v << " wave=" << wave
                    << " glVertexUV=" << glWave[c] << ',' << glWave[c+1]
                    << " nativeVertexUV=" << nativeWave[v][c] << ',' << nativeWave[v][c+1]
                    << " nativeMinusGLVertexUV=" << trace.delta[v][c] << ',' << trace.delta[v][c+1]
                    << " vertexUVExact=" << (trace.delta[v][c]==0 && trace.delta[v][c+1]==0)
                    << " glFragmentUV=" << point.gl[uvPlane][uvOffset] << ',' << point.gl[uvPlane][uvOffset+1]
                    << " nativeFragmentUV=" << point.nativeWaves[uvPlane][uvOffset] << ',' << point.nativeWaves[uvPlane][uvOffset+1]
                    << " originalRawAndFreshCoordinateColorGated=1 sameNativePrivatePrimitiveAsGLModel=1 GLPrimitiveIsCPUHypothesis=1 indexedCountAndOrderChecked=1"
                    << " nativeSource=retained-baseline-VS-private-SO glSource=unchanged-source-private-TF-clone"
                    << " originalGLVertexValuesUnobserved=1 originalNativeRasterPSOUnobserved=1 driverSpecializationNotExcluded=1"
                    << " interpolationAndDerivativeAttributionUnclassified=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present"
                    << std::setprecision(6) << LL_ENDL;
            }
        }
        LL_INFOS("Firedodo") << "NativeWaterVertexWavePoint v1 frame=" << reference.frame
            << " region=" << point.region << " pixel=" << point.x << ',' << point.y
            << " allThreeVertexUVsExact=" << trace.allVertexExact
            << " clipAgreementNotImplied=1 interpolationAgreementNotImplied=1 derivativeAgreementNotImplied=1"
            << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
        std::array<firedodo_native::WaterVertexObservation,3> nativeSetup{};
        std::array<float,6> glFragment{},nativeFragment{};
        for(unsigned v=0;v<3;++v) {
            const auto& source=nativeVertices[gl.primitive*3+v];
            nativeSetup[v].clip=source.clip;
            for(unsigned c=0;c<3;++c) nativeSetup[v].reference[c]=source.reference[c];
            nativeSetup[v].reference[3]=source.bigWave[0]; nativeSetup[v].view[3]=source.bigWave[1];
            nativeSetup[v].littleWave=source.littleWave;
        }
        for(unsigned wave=0;wave<3;++wave) {
            const unsigned plane=wave==2?1:0,offset=wave==1?2:0;
            for(unsigned axis=0;axis<2;++axis) {
                glFragment[wave*2+axis]=point.gl[plane][offset+axis];
                nativeFragment[wave*2+axis]=point.nativeWaves[plane][offset+axis];
            }
        }
        for(const int bits:{-1,8}) {
            firedodo_native::WaterWaveSetupTrace setup;
            const bool modeled=firedodo_native::makeWaterWaveSetupTrace(gl.vertices,nativeSetup,
                glFragment,nativeFragment,reference.width,reference.height,point.x,point.y,bits,setup);
            if(!modeled) ++setupModelsRejected; else ++setupModelsAccepted;
            LL_INFOS("Firedodo") << "NativeWaterWaveSetupGate v1 frame=" << reference.frame
                << " region=" << point.region << " pixel=" << point.x << ',' << point.y
                << " primitive=" << gl.primitive << " fractionalBits=" << bits << " complete=" << modeled
                << " originalRawFreshCoordinateAndVertexCloneGated=1 nativePrivatePrimitiveMatchesGLCPUModel=1"
                << " GLPrimitiveUnobserved=1 failedModelIsNotAgreement=1 cpuHypothesisNotHardwareOracle=1"
                << " diagnosticOnly=1 no-replacement no-present" << LL_ENDL;
            if(!modeled) continue;
            for(unsigned wave=0;wave<3;++wave) {
                const unsigned c=wave*2;
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterWaveSetup v1 frame=" << reference.frame
                    << " region=" << point.region << " pixel=" << point.x << ',' << point.y
                    << " primitive=" << gl.primitive << " fractionalBits=" << bits << " wave=" << wave
                    << " glModel=" << setup.models[0].wave[c] << ',' << setup.models[0].wave[c+1]
                    << " glSetupNativeUVModel=" << setup.models[1].wave[c] << ',' << setup.models[1].wave[c+1]
                    << " nativeModel=" << setup.models[2].wave[c] << ',' << setup.models[2].wave[c+1]
                    << " nativeSetupGLUVModel=" << setup.models[3].wave[c] << ',' << setup.models[3].wave[c+1]
                    << " uvContribution=" << setup.uvContribution[c] << ',' << setup.uvContribution[c+1]
                    << " setupContribution=" << setup.setupContribution[c] << ',' << setup.setupContribution[c+1]
                    << " alternateUvContribution=" << setup.alternateUvContribution[c] << ',' << setup.alternateUvContribution[c+1]
                    << " alternateSetupContribution=" << setup.alternateSetupContribution[c] << ',' << setup.alternateSetupContribution[c+1]
                    << " glObservedMinusModel=" << setup.glModelResidual[c] << ',' << setup.glModelResidual[c+1]
                    << " nativeObservedMinusModel=" << setup.nativeModelResidual[c] << ',' << setup.nativeModelResidual[c+1]
                    << " observedNativeMinusGL=" << setup.observedDelta[c] << ',' << setup.observedDelta[c+1]
                    << " closureResidual=" << setup.closureResidual[c] << ',' << setup.closureResidual[c+1]
                    << " glModelReciprocalW=" << setup.models[0].reciprocalW
                    << " nativeModelReciprocalW=" << setup.models[2].reciprocalW
                    << " nativeDepthClipNotInverted=1 fixedHypothesesNotFitted=1 clippingCarriesAllSixUVs=1"
                    << " hybridInteractionOrderReported=1 cpuHypothesisNotHardwareOracle=1"
                    << " originalRasterExecutionsUnobserved=1 privateCompilerPerturbationNotExcluded=1"
                    << " interpolationAndDerivativeAttributionUnclassified=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present"
                    << std::setprecision(6) << LL_ENDL;
            }
        }
    }
    if(!vertexPass) { vertexRejected=vertexEligible; vertexWaveRejected=vertexEligible; }
    LL_INFOS("Firedodo") << "NativeWaterD3D12VertexSummary v1 frame=" << reference.frame
        << " eligible=" << vertexEligible << " pass=" << vertexPass << " emittedVertices=" << nativeVertices.size()
        << " points=" << vertexAccepted << " rejected=" << vertexRejected << " bound=" << firedodo_native::waterVertexProbeBound
        << " exactVSBytecodeReused=1 privateSOCompanion=1 noRasterization=1 productionDefaultUnchanged=1"
        << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    LL_INFOS("Firedodo") << "NativeWaterVertexWaveSummary v1 frame=" << reference.frame
        << " eligibleVertexPairs=" << vertexEligible << " pass=" << vertexPass << " points=" << vertexWaveAccepted
        << " rejected=" << vertexWaveRejected << " exactVertexUVPoints=" << vertexWaveExact
        << " extraGpuPasses=0 glFeedbackFloatsPerVertex=16 nativeSOFloatsPerVertex=13"
        << " geometryBudgetUnchanged=1 countsOnlyAdmitted=1 failedProbeIsNotAgreement=1"
        << " originalShadersUnchanged=1 interpolationAndDerivativeAttributionUnclassified=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    LL_INFOS("Firedodo") << "NativeWaterWaveSetupSummary v1 frame=" << reference.frame
        << " eligiblePoints=" << vertexWaveAccepted << " unavailablePoints=" << vertexEligible-vertexWaveAccepted
        << " expectedModels=" << vertexWaveAccepted*2 << " models=" << setupModelsAccepted << " rejectedModels=" << setupModelsRejected
        << " hypothesesPerPoint=2 hybridModelsPerHypothesis=4 extraGpuPasses=0 sourceShadersUnchanged=1"
        << " cpuHypothesisNotHardwareOracle=1 failedModelIsNotAgreement=1 productionDefaultUnchanged=1"
        << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    // Independent private VS/PS companion exports noperspective UV/w and 1/w.
    // It does not replace production interpolation or claim hidden original
    // hardware numerators. Reuse retired targets/readback, keeping old gates.
    bool interpolationPass=false,interpolationAttempted=false;
    unsigned interpolationAccepted=0,interpolationRejected=0;
    std::vector<firedodo_native::WaterPrimitiveStageSample> primitiveBaseline(wavePoints.size());
    unsigned primitiveEligible=0;
    if(vertexWaveAccepted && !owner->submitted && !owner->uncertain) {
        interpolationAttempted=true;
        const char* stage="replace-retired-sparse-readback";
        // Sparse slots are single-record owners, not resettable submissions.
        // The old fence is retired here; allocate a fresh bounded slot owner.
        owner->reconstructionReadback={};
        HRESULT hr=owner->reconstructionReadback.create(reinterpret_cast<ID3D12Device*>(mD3D12Device),unsigned(wavePoints.size()));
        if(SUCCEEDED(hr)) { stage="record-wave-interpolation";
            hr=owner->renderer.record(owner->waveSource,owner->waveView,
                false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true); }
        for(unsigned p=0;SUCCEEDED(hr) && p<wavePoints.size();++p)
            for(unsigned plane=0;SUCCEEDED(hr) && plane<5;++plane)
                hr=owner->reconstructionReadback.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                    p,plane,wavePoints[p].x,wavePoints[p].y);
        if(SUCCEEDED(hr)) {
            auto* depth=owner->renderer.depthOutput();
            hr=owner->primitiveStageDepth[0].create(reinterpret_cast<ID3D12Device*>(mD3D12Device),depth,owner->width,owner->height);
            if(SUCCEEDED(hr)) hr=owner->primitiveStageDepth[0].record(owner->renderer.readbackCommands(),depth);
        }
        if(SUCCEEDED(hr)) { stage="create-fresh-color";
            hr=owner->readbacks[0].create(reinterpret_cast<ID3D12Device*>(mD3D12Device),owner->renderer.output(0),owner->width,owner->height); }
        if(SUCCEEDED(hr)) { stage="record-fresh-color";
            hr=owner->readbacks[0].record(owner->renderer.readbackCommands(),owner->renderer.output(0)); }
        if(SUCCEEDED(hr)) { stage="submit"; hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; stage="retire"; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; } }
        owner->uncertain=owner->renderer.poisoned(); interpolationPass=SUCCEEDED(hr);
        if(!interpolationPass) LL_WARNS("Firedodo") << "NativeWaterInterpolation v1 pass failed frame=" << reference.frame
            << " stage=" << stage << " hr=0x" << std::hex << hr << std::dec
            << " failedProbeIsNotAgreement=1 diagnosticOnly=1 no-replacement no-present" << LL_ENDL;
        if(interpolationPass) for(unsigned p=0;p<wavePoints.size();++p) {
            const auto& point=wavePoints[p];
            if(!point.vertexWaveAccepted) continue;
            firedodo_native::WaterInterpolationPacket packet{}; std::array<float,4> color{};
            bool read=SUCCEEDED(owner->readbacks[0].copyRgbaPixel(point.x,point.y,color,true));
            for(unsigned plane=0;plane<5;++plane)
                read=read && SUCCEEDED(owner->reconstructionReadback.copy(p,plane,packet[plane]));
            const std::array<float,6> glUV={point.gl[0][0],point.gl[0][1],point.gl[0][2],point.gl[0][3],point.gl[1][0],point.gl[1][1]};
            const std::array<float,6> nativeUV={point.nativeWaves[0][0],point.nativeWaves[0][1],point.nativeWaves[0][2],point.nativeWaves[0][3],point.nativeWaves[1][0],point.nativeWaves[1][1]};
            firedodo_native::WaterInterpolationTrace trace;
            const bool accepted=read && firedodo_native::makeWaterInterpolationTrace(point.interpolation,
                point.rawRaster,point.glReplayColor,glUV,packet,color,point.measuredNativeColor,
                point.rawNativeReference,nativeUV,owner->waveSource.draws(),owner->waveSource.indices().size(),
                point.nativeOwnership,point.x,point.y,trace);
            if(accepted) ++interpolationAccepted; else ++interpolationRejected;
            // Keep only originally admitted evidence. An exact fresh native
            // depth match is an additional observer prerequisite, not a wider
            // tolerance or a substitute for the existing .05 GL/native gate.
            auto& primitiveSample=primitiveBaseline[p]; float originalDepth=0,freshDepth=0;
            primitiveSample.packet=packet; primitiveSample.color=color;
            const HRESULT freshDepthHr=accepted?owner->primitiveStageDepth[0].copyR32fPixel(point.x,point.y,freshDepth,true):E_UNEXPECTED;
            const HRESULT originalDepthHr=accepted?owner->depthReadback.copyR32fPixel(point.x,point.y,originalDepth,true):E_UNEXPECTED;
            primitiveSample.complete=accepted && SUCCEEDED(freshDepthHr) && SUCCEEDED(originalDepthHr) &&
                std::isfinite(freshDepth) && freshDepth>=0 && freshDepth<1 && freshDepth==originalDepth;
            primitiveSample.depth=freshDepth;
            if(primitiveSample.complete) ++primitiveEligible;
            if(accepted) LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterPrimitiveDepthGate v1 frame=" << reference.frame
                << " region=" << point.region << " pixel=" << point.x << ',' << point.y
                << " freshReadHr=0x" << std::hex << freshDepthHr << " originalReadHr=0x" << originalDepthHr << std::dec
                << " freshDepth=" << freshDepth << " originalDepth=" << originalDepth
                << " depthDelta=" << std::abs(double(freshDepth)-originalDepth) << " accepted=" << primitiveSample.complete
                << " typedScalarDepthReader=1 exactBaselineDepthRequired=1 failedReadIsNotAgreement=1 diagnosticOnly=1"
                << std::setprecision(6) << LL_ENDL;
            double nativeColorError=0,nativeUVError=0,nativeReferenceError=0;
            for(unsigned c=0;c<3;++c) {
                nativeColorError=std::max(nativeColorError,std::abs(double(color[c])-point.measuredNativeColor[c]));
                nativeReferenceError=std::max(nativeReferenceError,std::abs(double(packet[4][c])-point.rawNativeReference[c]));
            }
            for(unsigned c=0;c<6;++c) nativeUVError=std::max(nativeUVError,
                std::abs(double(c<4?packet[0][c]:packet[1][c-4])-nativeUV[c]));
            LL_INFOS("Firedodo") << "NativeWaterInterpolationGate v1 frame=" << reference.frame
                << " region=" << point.region << " pixel=" << point.x << ',' << point.y
                << " glComplete=" << point.interpolation.valid(point.x,point.y) << " nativeRead=" << read
                << " exactGLColor=" << (point.interpolation.color==point.glReplayColor)
                << " exactGLUV=" << (firedodo_native::waterInterpolationUV(point.interpolation.wave)==glUV)
                << " nativeRGBError=" << nativeColorError << " nativeUVError=" << nativeUVError
                << " nativeReferenceError=" << nativeReferenceError
                << " nativePrimitivePlusOne=" << packet[1][2] << " nativeDrawPlusOne=" << packet[1][3]
                << " accepted=" << accepted
                << " originalRawFreshCoordinateVertexAndPrivateOwnershipGated=1 exactFreshColorReferenceAndAllSixUVsRequired=1"
                << " failedProbeIsNotAgreement=1 privateCompilerPerturbationNotExcluded=1 diagnosticOnly=1 no-replacement no-present" << LL_ENDL;
            if(!accepted) continue;
            for(unsigned wave=0;wave<3;++wave) {
                const unsigned c=wave*2;
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterInterpolation v1 frame=" << reference.frame
                    << " region=" << point.region << " pixel=" << point.x << ',' << point.y << " wave=" << wave
                    << " glLinearNumerator=" << trace.glNumerator[c] << ',' << trace.glNumerator[c+1]
                    << " nativeLinearNumerator=" << trace.nativeNumerator[c] << ',' << trace.nativeNumerator[c+1]
                    << " nativeMinusGLNumerator=" << trace.numeratorDelta[c] << ',' << trace.numeratorDelta[c+1]
                    << " glLinearReciprocalW=" << trace.glLinearReciprocal << " nativeLinearReciprocalW=" << trace.nativeLinearReciprocal
                    << " glFragCoordW=" << trace.glHardwareReciprocal << " nativeGPUReciprocalPSW=" << trace.nativeShaderReciprocal
                    << " nativeRawPSW=" << trace.nativeRawPositionW
                    << " glObservedMinusLinearQuotient=" << trace.glQuotientResidual[c] << ',' << trace.glQuotientResidual[c+1]
                    << " nativeObservedMinusLinearQuotient=" << trace.nativeQuotientResidual[c] << ',' << trace.nativeQuotientResidual[c+1]
                    << " glCPUUVTimesHardwareReciprocalMinusExport=" << trace.glProductResidual[c] << ',' << trace.glProductResidual[c+1]
                    << " nativeCPUUVTimesGPUReciprocalMinusExport=" << trace.nativeProductResidual[c] << ',' << trace.nativeProductResidual[c+1]
                    << " source=private-noperspective-VS-varyings vertexDivisionIsGPU=1 fragmentProductIsNotNumeratorObservation=1"
                    << " originalHiddenInterpolationUnobserved=1 clippedLinearVaryingsMayDiffer=1 privateCompilerPerturbationNotExcluded=1"
                    << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
            }
        }
    }
    if(!interpolationPass) interpolationRejected=vertexWaveAccepted;
    LL_INFOS("Firedodo") << "NativeWaterInterpolationSummary v1 frame=" << reference.frame
        << " expectedPoints=" << wavePoints.size() << " eligiblePoints=" << vertexWaveAccepted
        << " unavailablePoints=" << wavePoints.size()-vertexWaveAccepted << " pass=" << interpolationPass
        << " accepted=" << interpolationAccepted << " rejected=" << interpolationRejected
        << " extraNativeGpuPasses=" << unsigned(interpolationAttempted) << " extraGLSparseDrawsPerPoint=7 reusedRetiredTargets=1 freshSparseOwner=1"
        << " originalShadersAndDefaultsUnchanged=1 privateCompilerPerturbationNotExcluded=1 failedProbeIsNotAgreement=1"
        << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    // Actual retained water geometry, constants and uploaded resources. Two
    // PRIVATE replays only; baseline raster/default/GL program is untouched.
    // All readback owners belong to the retained owner, including on timeout.
    firedodo_native::CloudReadbackStats primitiveBaselineColor;
    bool primitivePassAccepted=interpolationPass && primitiveEligible && !owner->submitted && !owner->uncertain &&
        SUCCEEDED(owner->readbacks[0].inspect(primitiveBaselineColor)) && primitiveBaselineColor.finite;
    // The interpolation replay may perturb compilation. Anchor the full-frame
    // observer to the immutable ORIGINAL color/depth, not merely its fresh
    // private predecessor. Decode only after retirement; no extra GPU pass.
    std::vector<float> primitiveOriginalDepth;
    bool primitiveFrameBaselineExact=false,primitiveOriginalRGBAExact=false,primitiveOriginalDepthExact=false;
    firedodo_native::WaterBaselineTrace primitiveBaselineDifference;
    HRESULT primitiveFreshColorHr=E_UNEXPECTED,primitiveFreshDepthHr=E_UNEXPECTED,primitiveOriginalDepthHr=E_UNEXPECTED;
    if(primitivePassAccepted) try {
        std::vector<float> freshColor,freshDepth;
        primitiveFreshColorHr=owner->readbacks[0].copyRgba32f(freshColor,true);
        primitiveFreshDepthHr=owner->primitiveStageDepth[0].copyR32f(freshDepth,true);
        primitiveOriginalDepthHr=owner->depthReadback.copyR32f(primitiveOriginalDepth,true);
        primitiveOriginalRGBAExact=SUCCEEDED(primitiveFreshColorHr) &&
            firedodo_native::waterFrameBitsEqual(originalNativeColor,freshColor);
        primitiveOriginalDepthExact=SUCCEEDED(primitiveFreshDepthHr) && SUCCEEDED(primitiveOriginalDepthHr) &&
            firedodo_native::waterFrameBitsEqual(primitiveOriginalDepth,freshDepth);
        primitiveFrameBaselineExact=originalReplayAccepted && primitiveOriginalRGBAExact && primitiveOriginalDepthExact;
        if(SUCCEEDED(primitiveFreshColorHr) && SUCCEEDED(primitiveFreshDepthHr) && SUCCEEDED(primitiveOriginalDepthHr))
            firedodo_native::inspectWaterBaseline(originalNativeColor,freshColor,primitiveOriginalDepth,freshDepth,
                reference.color,after.color,owner->width,owner->height,!owner->submitted && !owner->uncertain,
                primitiveBaselineDifference);
    } catch(const std::bad_alloc&) { primitiveFrameBaselineExact=false; }
    // The next GPU raster after interpolation is the cached ORIGINAL pipeline.
    // Its anchor is still the first immutable capture, never the observer.
    // Retained observer readbacks stay separate even when GPU targets restore.
    bool originalRestoreAccepted=false;
    const bool originalRestoreAttempted=primitivePassAccepted && originalReplayAccepted &&
        SUCCEEDED(primitiveOriginalDepthHr) && primitiveBaselineDifference.complete;
    if(originalRestoreAttempted) {
        auto& copies=owner->originalReplayReadbacks;
        copies={}; // All pre-controls and interpolation have retired.
        const char* operation="record-original-after-interpolation"; bool retainedPipeline=false;
        HRESULT hr=owner->renderer.recordOriginalReplay(owner->waveSource,owner->waveView,retainedPipeline);
        for(unsigned plane=0;plane<2 && SUCCEEDED(hr);++plane) {
            operation=plane==0?"copy-original-color":"copy-original-depth";
            auto* resource=plane==0?owner->renderer.output(0):owner->renderer.depthOutput();
            hr=copies[plane].create(reinterpret_cast<ID3D12Device*>(mD3D12Device),resource,owner->width,owner->height);
            if(SUCCEEDED(hr)) hr=copies[plane].record(owner->renderer.readbackCommands(),resource);
        }
        if(SUCCEEDED(hr)) { operation="submit"; hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; operation="retire"; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; } }
        owner->uncertain=owner->renderer.poisoned() ||
            (FAILED(hr) && owner->renderer.readbackCommands()!=nullptr);
        const bool retired=SUCCEEDED(hr) && !owner->submitted && !owner->uncertain;
        firedodo_native::WaterBaselineTrace trace;
        bool exactColor=false,exactDepth=false;
        HRESULT colorReadHr=E_UNEXPECTED,depthReadHr=E_UNEXPECTED;
        if(retired) try {
            std::vector<float> restoredColor,restoredDepth;
            colorReadHr=copies[0].copyRgba32f(restoredColor,true);
            depthReadHr=copies[1].copyR32f(restoredDepth,true);
            exactColor=SUCCEEDED(colorReadHr) && firedodo_native::waterFrameBitsEqual(originalNativeColor,restoredColor);
            exactDepth=SUCCEEDED(depthReadHr) && firedodo_native::waterFrameBitsEqual(primitiveOriginalDepth,restoredDepth);
            if(SUCCEEDED(colorReadHr) && SUCCEEDED(depthReadHr))
                firedodo_native::inspectWaterBaseline(originalNativeColor,restoredColor,primitiveOriginalDepth,restoredDepth,
                    reference.color,after.color,owner->width,owner->height,retired,trace);
        } catch(const std::bad_alloc&) { exactColor=exactDepth=false; trace={}; }
        originalRestoreAccepted=retired && retainedPipeline && exactColor && exactDepth && trace.complete;
        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterOriginalRestore v1 frame=" << reference.frame
            << " operation=" << operation << " hr=0x" << std::hex << hr
            << " originalDepthHr=0x" << primitiveOriginalDepthHr << " colorReadHr=0x" << colorReadHr
            << " depthReadHr=0x" << depthReadHr << std::dec
            << " retainedOriginalPipeline=" << retainedPipeline << " retired=" << retired
            << " available=" << trace.complete << " exactOriginalRGBA=" << exactColor << " exactOriginalDepth=" << exactDepth
            << " accepted=" << originalRestoreAccepted << " rgbaBitPixels=" << trace.rgbaBitPixels << " rgbBitPixels=" << trace.rgbBitPixels
            << " alphaBitPixels=" << trace.alphaBitPixels << " channelBitPixels=" << trace.channelBitPixels[0] << ','
            << trace.channelBitPixels[1] << ',' << trace.channelBitPixels[2] << ',' << trace.channelBitPixels[3]
            << " maximumChannelDelta=" << trace.maximumChannelDelta[0] << ',' << trace.maximumChannelDelta[1] << ','
            << trace.maximumChannelDelta[2] << ',' << trace.maximumChannelDelta[3]
            << " maskInteriorChangedPixels=" << trace.maskInteriorChangedPixels
            << " maskBoundaryChangedPixels=" << trace.maskBoundaryChangedPixels
            << " imageEdgeChangedPixels=" << trace.imageEdgeChangedPixels
            << " outsideMaskChangedPixels=" << trace.outsideMaskChangedPixels
            << " coverageAdded=" << trace.coverageAdded << " coverageLost=" << trace.coverageLost
            << " depthBitPixels=" << trace.depthBitPixels << " maximumDepthDelta=" << trace.maximumDepthDelta
            << " sameOwnerSnapshotViewResources=1 nextRasterAfterInterpolation=1 cachedVSPSRootPSOAndTargets=1"
            << " originalNotRebased=1 observerReadbacksRetained=1 exactBitsRequired=1 causeUnclassified=1"
            << " diagnosticOnly=1 productionAccepted=0 parityCertified=0" << std::setprecision(6) << LL_ENDL;
        if(trace.complete && trace.first.valid) {
            const auto& point=trace.first;
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterOriginalRestorePoint v1 frame=" << reference.frame
                << " role=first pixel=" << point.x << ',' << point.y
                << " originalRGBA=" << point.original[0] << ',' << point.original[1] << ',' << point.original[2] << ',' << point.original[3]
                << " restoredRGBA=" << point.fresh[0] << ',' << point.fresh[1] << ',' << point.fresh[2] << ',' << point.fresh[3]
                << " originalDepth=" << point.originalDepth << " restoredDepth=" << point.freshDepth
                << " rgbDelta=" << point.rgbDelta << " alphaDelta=" << point.alphaDelta
                << " productionMask=" << point.productionMask << " bottomRowFirst=1 causeUnclassified=1 diagnosticOnly=1"
                << std::setprecision(6) << LL_ENDL;
        }
        if(!owner->submitted && !owner->uncertain) owner->originalReplayReadbacks={};
    }
    // A successful restoration cannot waive any original-vs-observer bit.
    primitiveFrameBaselineExact=primitiveFrameBaselineExact && originalRestoreAccepted;
    primitivePassAccepted=primitivePassAccepted && originalRestoreAccepted;
    LL_INFOS("Firedodo") << "NativeWaterOriginalRestoreSummary v1 frame=" << reference.frame
        << " expected=1 attempted=" << originalRestoreAttempted << " accepted=" << originalRestoreAccepted
        << " preControlsAccepted=" << originalReplayAccepted << " observerAvailable=" << primitiveBaselineDifference.complete
        << " observerExactOriginalRGBA=" << primitiveOriginalRGBAExact << " observerExactOriginalDepth=" << primitiveOriginalDepthExact
        << " originalBaselineAccepted=" << primitiveFrameBaselineExact
        << " immutableOriginalBaseline=1 restorationCannotWaiveObserverMismatch=1 failedProbeIsNotAgreement=1"
        << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
    // Hold full observer copies fixed. CBV-only and VS-only controls share the
    // observer root/constant delivery. Original-PS controls precede separate
    // groups, a freshly compiled full-mask positive control, group pairs and
    // four mask15 omissions, minimal/singleton fields, mask6 UV/ID splits and
    // a whole-bit2 literal zero control with bit4 retained.
    // Each precision policy retains a DIFFERENT immutable pair anchor;
    // wave sum, normalized wave, surface normal, view vector and world view
    // cannot reuse anchors.
    // Each control is followed by original restoration BEFORE the next factor.
    bool factorControlsExact=originalRestoreAccepted;
    unsigned factorCompleted=0,factorRestored=0;
    bool fullPositiveCompleted=false,fullPositiveExact=false,fullPositiveBytecodeExact=false;
    bool precisionBaselineCompleted=false,precisionPairAvailable=false,precisionPairRGBAExact=false,precisionPairDepthExact=false;
    bool wavePrecisionBaselineCompleted=false,wavePrecisionPairAvailable=false,wavePrecisionPairRGBAExact=false,wavePrecisionPairDepthExact=false;
    bool normalizedWaveBaselineCompleted=false,normalizedWavePairAvailable=false,normalizedWavePairRGBAExact=false,normalizedWavePairDepthExact=false;
    bool surfaceNormalBaselineCompleted=false,surfaceNormalPairAvailable=false,surfaceNormalPairRGBAExact=false,surfaceNormalPairDepthExact=false;
    bool viewVectorBaselineCompleted=false,viewVectorPairAvailable=false,viewVectorPairRGBAExact=false,viewVectorPairDepthExact=false;
    bool worldViewBaselineCompleted=false,worldViewPairAvailable=false,worldViewPairRGBAExact=false,worldViewPairDepthExact=false;
    bool fieldOrderBaselineCompleted=false,fieldOrderPairAvailable=false,fieldOrderPairRGBAExact=false,fieldOrderPairDepthExact=false;
    bool normalGradientBaselineCompleted=false,normalGradientPairAvailable=false,normalGradientPairRGBAExact=false,normalGradientPairDepthExact=false;
    bool normalSamplePrecisionBaselineCompleted=false,normalSamplePrecisionPairAvailable=false,normalSamplePrecisionPairRGBAExact=false,normalSamplePrecisionPairDepthExact=false;
    bool shorelineMadBaselineCompleted=false,shorelineMadPairAvailable=false,shorelineMadPairRGBAExact=false,shorelineMadPairDepthExact=false;
    std::array<bool,2> lightBaselineCompleted{},lightPairAvailable{},lightPairRGBAExact{},lightPairDepthExact{};
    std::array<bool,2> lightActivityAvailable{},lightActivityProven{};
    bool noExportsBaselineCompleted=false;
    const auto runObserverFactor=[&](unsigned factor,bool restore,firedodo_native::WaterBaselineTrace& trace,bool& expectedExact) {
        expectedExact=false;
        auto& copies=restore?owner->originalReplayReadbacks:owner->observerFactorReadbacks;
        copies={};
        bool retained=false;
        const auto mode=static_cast<firedodo_native::WaterObserverIsolation>(factor+1);
        const char* operation=restore?"record-original":"record-factor";
        HRESULT hr=restore?owner->renderer.recordOriginalReplay(owner->waveSource,owner->waveView,retained):
            owner->renderer.recordObserverIsolation(owner->waveSource,owner->waveView,mode,retained);
        bool pixelBytecodeExact=false;
        const HRESULT pixelBytecodeHr=!restore && retained?
            owner->renderer.compareObserverIsolationPixelBytecode(mode,pixelBytecodeExact):E_UNEXPECTED;
        for(unsigned plane=0;plane<2 && SUCCEEDED(hr);++plane) {
            operation=plane==0?"copy-color":"copy-depth";
            auto* resource=plane==0?owner->renderer.output(0):owner->renderer.depthOutput();
            hr=copies[plane].create(reinterpret_cast<ID3D12Device*>(mD3D12Device),resource,owner->width,owner->height);
            if(SUCCEEDED(hr)) hr=copies[plane].record(owner->renderer.readbackCommands(),resource);
        }
        if(SUCCEEDED(hr)) { operation="submit"; hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; operation="retire"; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; } }
        owner->uncertain=owner->renderer.poisoned() ||
            (FAILED(hr) && owner->renderer.readbackCommands()!=nullptr);
        const bool retired=SUCCEEDED(hr) && !owner->submitted && !owner->uncertain;
        bool exactObserverRGBA=false,exactObserverDepth=false;
        HRESULT colorHr=E_UNEXPECTED,depthHr=E_UNEXPECTED,observerColorHr=E_UNEXPECTED,observerDepthHr=E_UNEXPECTED;
        if(retired) try {
            std::vector<float> factorColor,factorDepth;
            colorHr=copies[0].copyRgba32f(factorColor,true); depthHr=copies[1].copyR32f(factorDepth,true);
            if(SUCCEEDED(colorHr) && SUCCEEDED(depthHr))
                firedodo_native::inspectWaterBaseline(originalNativeColor,factorColor,primitiveOriginalDepth,factorDepth,
                    reference.color,after.color,owner->width,owner->height,retired,trace);
            observerColorHr=owner->readbacks[0].comparePixelBits(copies[0],true,exactObserverRGBA);
            observerDepthHr=owner->primitiveStageDepth[0].comparePixelBits(copies[1],true,exactObserverDepth);
            // Fixed location selected ONLY by the full observer before any
            // factor: distinguish the same perturbation from a new pixel.
            if(trace.complete && primitiveBaselineDifference.first.valid) {
                const auto& anchor=primitiveBaselineDifference.first;
                const auto at=std::size_t(anchor.y)*owner->width+anchor.x;
                bool exactOriginal=true,exactFullObserver=true;
                for(unsigned c=0;c<4;++c) {
                    const auto bits=firedodo_native::waterBaselineFloatBits(factorColor[at*4+c]);
                    exactOriginal=exactOriginal && bits==anchor.originalBits[c];
                    exactFullObserver=exactFullObserver && bits==anchor.freshBits[c];
                }
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterObserverFactorAnchor v18 frame=" << reference.frame
                    << " factor=" << factor << " stage=" << (restore?"restore":"control") << " pixel=" << anchor.x << ',' << anchor.y
                    << " exportMask=" << (restore?0u:firedodo_native::waterObserverExportMask(mode))
                    << " wave1ComponentMask=" << (restore?0u:firedodo_native::waterObserverWave1Components(mode))
                    << " constantZeroWave1Export=" << (!restore && firedodo_native::waterObserverConstantZeroWave1Export(mode))
                    << " preciseDiffuse=" << (!restore && firedodo_native::waterObserverPreciseDiffuse(mode))
                    << " preciseWaveSum=" << (!restore && firedodo_native::waterObserverPreciseWaveSum(mode))
                    << " preciseNormalizedWave=" << (!restore && firedodo_native::waterObserverPreciseNormalizedWave(mode))
                    << " preciseSurfaceNormal=" << (!restore && firedodo_native::waterObserverPreciseSurfaceNormal(mode))
                    << " preciseViewVector=" << (!restore && firedodo_native::waterObserverPreciseViewVector(mode))
                    << " preciseWorldView=" << (!restore && firedodo_native::waterObserverPreciseWorldView(mode))
                    << " outputFieldOrder=" << (!restore && firedodo_native::waterObserverOutputFieldOrder(mode))
                    << " normalGradients=" << (!restore && firedodo_native::waterObserverNormalGradients(mode))
                    << " preciseNormalSamples=" << (!restore && firedodo_native::waterObserverNormalSamplePrecision(mode))
                    << " shorelineMad=" << (!restore && firedodo_native::waterObserverShorelineMad(mode))
                    << " directProduct=" << (!restore && firedodo_native::waterObserverDirectProduct(mode))
                    << " reflectionProduct=" << (!restore && firedodo_native::waterObserverReflectionProduct(mode))
                    << " lightContributionZero=" << (!restore && (mode==firedodo_native::WaterObserverIsolation::PixelDirectContributionZero ||
                        mode==firedodo_native::WaterObserverIsolation::PixelReflectionContributionZero))
                    << " omittedWaveLinearExportMask=" << (restore?0u:firedodo_native::waterObserverOmittedWaveLinearExportMask(mode))
                    << " originalRGBA=" << anchor.original[0] << ',' << anchor.original[1] << ',' << anchor.original[2] << ',' << anchor.original[3]
                    << " fullObserverRGBA=" << anchor.fresh[0] << ',' << anchor.fresh[1] << ',' << anchor.fresh[2] << ',' << anchor.fresh[3]
                    << " factorRGBA=" << factorColor[at*4] << ',' << factorColor[at*4+1] << ',' << factorColor[at*4+2] << ',' << factorColor[at*4+3]
                    << " exactOriginalPixel=" << exactOriginal << " exactFullObserverPixel=" << exactFullObserver
                    << " originalDepth=" << anchor.originalDepth << " fullObserverDepth=" << anchor.freshDepth << " factorDepth=" << factorDepth[at]
                    << " productionMask=" << anchor.productionMask << " fixedFullObserverFirst=1 selectionBeforeFactors=1"
                    << " pointMatchNotWholeFrameAgreement=1 causeUnclassified=1 diagnosticOnly=1" << std::setprecision(6) << LL_ENDL;
            }
        } catch(const std::bad_alloc&) { trace={}; }
        const bool completed=retired && retained && trace.complete && SUCCEEDED(observerColorHr) && SUCCEEDED(observerDepthHr) &&
            (restore || SUCCEEDED(pixelBytecodeHr));
        const bool restored=completed && trace.exactRGBA && trace.exactDepth;
        expectedExact=restore?restored:firedodo_native::waterObserverFactorAgreement(mode,completed,
            trace.exactRGBA,trace.exactDepth,exactObserverRGBA,exactObserverDepth);
        if(!restore && mode==firedodo_native::WaterObserverIsolation::PixelFull) {
            fullPositiveCompleted=completed; fullPositiveExact=expectedExact;
            fullPositiveBytecodeExact=SUCCEEDED(pixelBytecodeHr) && pixelBytecodeExact;
        }
        if(!restore && (firedodo_native::waterObserverPreciseDiffuse(mode) || firedodo_native::waterObserverPreciseWaveSum(mode) ||
            firedodo_native::waterObserverPreciseNormalizedWave(mode) || firedodo_native::waterObserverPreciseSurfaceNormal(mode) ||
            firedodo_native::waterObserverPreciseViewVector(mode) || firedodo_native::waterObserverPreciseWorldView(mode))) {
            const bool wavePolicy=firedodo_native::waterObserverPreciseWaveSum(mode);
            const bool normalizedPolicy=firedodo_native::waterObserverPreciseNormalizedWave(mode);
            const bool surfacePolicy=firedodo_native::waterObserverPreciseSurfaceNormal(mode);
            const bool viewPolicy=firedodo_native::waterObserverPreciseViewVector(mode);
            const bool worldPolicy=firedodo_native::waterObserverPreciseWorldView(mode);
            auto& pairBaseline=worldPolicy?owner->observerWorldViewPrecisionBaselineReadbacks:
                viewPolicy?owner->observerViewVectorPrecisionBaselineReadbacks:
                surfacePolicy?owner->observerSurfaceNormalPrecisionBaselineReadbacks:
                normalizedPolicy?owner->observerNormalizedWavePrecisionBaselineReadbacks:
                wavePolicy?owner->observerWavePrecisionBaselineReadbacks:owner->observerPrecisionBaselineReadbacks;
            auto& pairBaselineCompleted=worldPolicy?worldViewBaselineCompleted:
                viewPolicy?viewVectorBaselineCompleted:
                surfacePolicy?surfaceNormalBaselineCompleted:
                normalizedPolicy?normalizedWaveBaselineCompleted:wavePolicy?wavePrecisionBaselineCompleted:precisionBaselineCompleted;
            auto& pairAvailable=worldPolicy?worldViewPairAvailable:
                viewPolicy?viewVectorPairAvailable:
                surfacePolicy?surfaceNormalPairAvailable:
                normalizedPolicy?normalizedWavePairAvailable:wavePolicy?wavePrecisionPairAvailable:precisionPairAvailable;
            auto& pairRGBAExact=worldPolicy?worldViewPairRGBAExact:
                viewPolicy?viewVectorPairRGBAExact:
                surfacePolicy?surfaceNormalPairRGBAExact:
                normalizedPolicy?normalizedWavePairRGBAExact:wavePolicy?wavePrecisionPairRGBAExact:precisionPairRGBAExact;
            auto& pairDepthExact=worldPolicy?worldViewPairDepthExact:
                viewPolicy?viewVectorPairDepthExact:
                surfacePolicy?surfaceNormalPairDepthExact:
                normalizedPolicy?normalizedWavePairDepthExact:wavePolicy?wavePrecisionPairDepthExact:precisionPairDepthExact;
            if(mode==firedodo_native::WaterObserverIsolation::PixelPreciseComputed ||
                mode==firedodo_native::WaterObserverIsolation::PixelPreciseWaveComputed ||
                mode==firedodo_native::WaterObserverIsolation::PixelPreciseNormalizedWaveComputed ||
                mode==firedodo_native::WaterObserverIsolation::PixelPreciseSurfaceNormalComputed ||
                mode==firedodo_native::WaterObserverIsolation::PixelPreciseViewVectorComputed ||
                mode==firedodo_native::WaterObserverIsolation::PixelPreciseWorldViewComputed) {
                pairBaselineCompleted=completed;
                if(completed) pairBaseline=std::move(copies);
            } else {
                HRESULT pairColorHr=E_UNEXPECTED,pairDepthHr=E_UNEXPECTED;
                firedodo_native::WaterBaselineTrace pairTrace;
                if(completed && pairBaselineCompleted) try {
                    pairColorHr=pairBaseline[0].comparePixelBits(copies[0],true,pairRGBAExact);
                    pairDepthHr=pairBaseline[1].comparePixelBits(copies[1],true,pairDepthExact);
                    std::vector<float> preciseBaseColor,preciseBaseDepth,preciseExportColor,preciseExportDepth;
                    if(SUCCEEDED(pairColorHr) && SUCCEEDED(pairDepthHr) &&
                        SUCCEEDED(pairBaseline[0].copyRgba32f(preciseBaseColor,true)) &&
                        SUCCEEDED(pairBaseline[1].copyR32f(preciseBaseDepth,true)) &&
                        SUCCEEDED(copies[0].copyRgba32f(preciseExportColor,true)) &&
                        SUCCEEDED(copies[1].copyR32f(preciseExportDepth,true)))
                        firedodo_native::inspectWaterBaseline(preciseBaseColor,preciseExportColor,preciseBaseDepth,preciseExportDepth,
                            reference.color,after.color,owner->width,owner->height,true,pairTrace);
                    pairAvailable=SUCCEEDED(pairColorHr) && SUCCEEDED(pairDepthHr) && pairTrace.complete &&
                        pairTrace.exactRGBA==pairRGBAExact && pairTrace.exactDepth==pairDepthExact;
                } catch(const std::bad_alloc&) { pairAvailable=false; }
                LL_INFOS("Firedodo") << std::setprecision(17)
                    << (worldPolicy?"NativeWaterObserverWorldViewPrecisionPair v1 frame=":
                        viewPolicy?"NativeWaterObserverViewVectorPrecisionPair v1 frame=":
                        surfacePolicy?"NativeWaterObserverSurfaceNormalPrecisionPair v1 frame=":
                        normalizedPolicy?"NativeWaterObserverNormalizedWavePrecisionPair v1 frame=":
                        wavePolicy?"NativeWaterObserverWavePrecisionPair v1 frame=":"NativeWaterObserverPrecisionPair v1 frame=") << reference.frame
                    << " baselineFactor=" << factor-1 << " exportFactor=" << factor << " baselineCompleted=" << pairBaselineCompleted
                    << " exportCompleted=" << completed << " available=" << pairAvailable
                    << " colorCompareHr=0x" << std::hex << pairColorHr << " depthCompareHr=0x" << pairDepthHr << std::dec
                    << " exactPairRGBA=" << pairRGBAExact << " exactPairDepth=" << pairDepthExact
                    << " rgbaBitPixels=" << pairTrace.rgbaBitPixels << " rgbBitPixels=" << pairTrace.rgbBitPixels
                    << " alphaBitPixels=" << pairTrace.alphaBitPixels << " channelBitPixels=" << pairTrace.channelBitPixels[0] << ','
                    << pairTrace.channelBitPixels[1] << ',' << pairTrace.channelBitPixels[2] << ',' << pairTrace.channelBitPixels[3]
                    << " maximumChannelDelta=" << pairTrace.maximumChannelDelta[0] << ',' << pairTrace.maximumChannelDelta[1] << ','
                    << pairTrace.maximumChannelDelta[2] << ',' << pairTrace.maximumChannelDelta[3]
                    << " outsideMaskChangedPixels=" << pairTrace.outsideMaskChangedPixels
                    << " maskInteriorChangedPixels=" << pairTrace.maskInteriorChangedPixels
                    << " maskBoundaryChangedPixels=" << pairTrace.maskBoundaryChangedPixels
                    << " coverageAdded=" << pairTrace.coverageAdded << " coverageLost=" << pairTrace.coverageLost
                    << " depthBitPixels=" << pairTrace.depthBitPixels
                    << " baselineExportMask=0 exportMask=6 componentMask=0 identicalPrecisionSourcePolicy=1"
                    << " transitiveColorDependencies=" << (!wavePolicy && !normalizedPolicy && !surfacePolicy && !viewPolicy && !worldPolicy) << " waveDependencyPolicy=" << wavePolicy
                    << " normalizedWaveDependencyPolicy=" << normalizedPolicy
                    << " surfaceNormalDependencyPolicy=" << surfacePolicy
                    << " viewVectorDependencyPolicy=" << viewPolicy
                    << " worldViewDependencyPolicy=" << worldPolicy
                    << " notSingleInstructionIntervention=1 sameRetainedVSRootResources=1 independentPrecisionPolicyAnchors=1"
                    << " pairReferenceSeparateFromOriginalAndFull=1 pairMatchCannotWaiveOriginalFullGate=1"
                    << " causeUnclassified=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0" << std::setprecision(6) << LL_ENDL;
                if(pairTrace.complete && pairTrace.first.valid) {
                    const auto& point=pairTrace.first;
                    LL_INFOS("Firedodo") << std::setprecision(17)
                        << (worldPolicy?"NativeWaterObserverWorldViewPrecisionPairPoint v1 frame=":
                            viewPolicy?"NativeWaterObserverViewVectorPrecisionPairPoint v1 frame=":
                            surfacePolicy?"NativeWaterObserverSurfaceNormalPrecisionPairPoint v1 frame=":
                            normalizedPolicy?"NativeWaterObserverNormalizedWavePrecisionPairPoint v1 frame=":
                            wavePolicy?"NativeWaterObserverWavePrecisionPairPoint v1 frame=":"NativeWaterObserverPrecisionPairPoint v1 frame=") << reference.frame
                        << " baselineFactor=" << factor-1 << " exportFactor=" << factor
                        << " role=first pixel=" << point.x << ',' << point.y
                        << " preciseComputedRGBA=" << point.original[0] << ',' << point.original[1] << ',' << point.original[2] << ',' << point.original[3]
                        << " preciseZeroExportRGBA=" << point.fresh[0] << ',' << point.fresh[1] << ',' << point.fresh[2] << ',' << point.fresh[3]
                        << " preciseComputedDepth=" << point.originalDepth << " preciseZeroExportDepth=" << point.freshDepth
                        << " productionMask=" << point.productionMask << " bottomRowFirst=1 originalNotRebased=1 diagnosticOnly=1"
                        << std::setprecision(6) << LL_ENDL;
                }
            }
        }
        if(!restore && firedodo_native::waterObserverOutputFieldOrder(mode)) {
            auto& pairBaseline=owner->observerOutputFieldOrderBaselineReadbacks;
            if(mode==firedodo_native::WaterObserverIsolation::PixelOutputFieldOrderComputed) {
                fieldOrderBaselineCompleted=completed;
                if(completed) pairBaseline=std::move(copies);
            } else {
                HRESULT pairColorHr=E_UNEXPECTED,pairDepthHr=E_UNEXPECTED;
                firedodo_native::WaterBaselineTrace pairTrace;
                if(completed && fieldOrderBaselineCompleted) try {
                    pairColorHr=pairBaseline[0].comparePixelBits(copies[0],true,fieldOrderPairRGBAExact);
                    pairDepthHr=pairBaseline[1].comparePixelBits(copies[1],true,fieldOrderPairDepthExact);
                    std::vector<float> baseColor,baseDepth,exportColor,exportDepth;
                    if(SUCCEEDED(pairColorHr) && SUCCEEDED(pairDepthHr) &&
                        SUCCEEDED(pairBaseline[0].copyRgba32f(baseColor,true)) &&
                        SUCCEEDED(pairBaseline[1].copyR32f(baseDepth,true)) &&
                        SUCCEEDED(copies[0].copyRgba32f(exportColor,true)) &&
                        SUCCEEDED(copies[1].copyR32f(exportDepth,true)))
                        firedodo_native::inspectWaterBaseline(baseColor,exportColor,baseDepth,exportDepth,
                            reference.color,after.color,owner->width,owner->height,true,pairTrace);
                    fieldOrderPairAvailable=SUCCEEDED(pairColorHr) && SUCCEEDED(pairDepthHr) && pairTrace.complete &&
                        pairTrace.exactRGBA==fieldOrderPairRGBAExact && pairTrace.exactDepth==fieldOrderPairDepthExact;
                } catch(const std::bad_alloc&) { fieldOrderPairAvailable=false; }
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterObserverOutputFieldOrderPair v1 frame=" << reference.frame
                    << " baselineFactor=" << factor-1 << " exportFactor=" << factor
                    << " baselineCompleted=" << fieldOrderBaselineCompleted << " exportCompleted=" << completed
                    << " available=" << fieldOrderPairAvailable << " colorCompareHr=0x" << std::hex << pairColorHr
                    << " depthCompareHr=0x" << pairDepthHr << std::dec
                    << " exactPairRGBA=" << fieldOrderPairRGBAExact << " exactPairDepth=" << fieldOrderPairDepthExact
                    << " rgbaBitPixels=" << pairTrace.rgbaBitPixels << " rgbBitPixels=" << pairTrace.rgbBitPixels
                    << " alphaBitPixels=" << pairTrace.alphaBitPixels << " channelBitPixels=" << pairTrace.channelBitPixels[0] << ','
                    << pairTrace.channelBitPixels[1] << ',' << pairTrace.channelBitPixels[2] << ',' << pairTrace.channelBitPixels[3]
                    << " maximumChannelDelta=" << pairTrace.maximumChannelDelta[0] << ',' << pairTrace.maximumChannelDelta[1] << ','
                    << pairTrace.maximumChannelDelta[2] << ',' << pairTrace.maximumChannelDelta[3]
                    << " outsideMaskChangedPixels=" << pairTrace.outsideMaskChangedPixels
                    << " maskInteriorChangedPixels=" << pairTrace.maskInteriorChangedPixels
                    << " maskBoundaryChangedPixels=" << pairTrace.maskBoundaryChangedPixels
                    << " imageEdgeChangedPixels=" << pairTrace.imageEdgeChangedPixels
                    << " coverageAdded=" << pairTrace.coverageAdded << " coverageLost=" << pairTrace.coverageLost
                    << " depthBitPixels=" << pairTrace.depthBitPixels << " maximumDepthDelta=" << pairTrace.maximumDepthDelta
                    << " baselineExportMask=0 exportMask=6 componentMask=0 identicalFieldOrderSourcePolicy=1 precisePolicy=0"
                    << " independentFieldOrderAnchor=1 sameRetainedVSRootResources=1 targetSemanticsUnchanged=1"
                    << " pairReferenceSeparateFromOriginalAndFull=1 pairMatchCannotWaiveOriginalFullGate=1"
                    << " nativeInstructionOrderUnobserved=1 causeUnclassified=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
                    << std::setprecision(6) << LL_ENDL;
                if(pairTrace.complete && pairTrace.first.valid) {
                    const auto& point=pairTrace.first;
                    LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterObserverOutputFieldOrderPairPoint v1 frame=" << reference.frame
                        << " baselineFactor=" << factor-1 << " exportFactor=" << factor << " pixel=" << point.x << ',' << point.y
                        << " computedRGBA=" << point.original[0] << ',' << point.original[1] << ',' << point.original[2] << ',' << point.original[3]
                        << " zeroExportRGBA=" << point.fresh[0] << ',' << point.fresh[1] << ',' << point.fresh[2] << ',' << point.fresh[3]
                        << " computedDepth=" << point.originalDepth << " zeroExportDepth=" << point.freshDepth
                        << " productionMask=" << point.productionMask << " bottomRowFirst=1 originalNotRebased=1 diagnosticOnly=1"
                        << std::setprecision(6) << LL_ENDL;
                }
            }
        }
        if(!restore && firedodo_native::waterObserverNormalGradients(mode)) {
            auto& pairBaseline=owner->observerNormalGradientBaselineReadbacks;
            if(mode==firedodo_native::WaterObserverIsolation::PixelNormalGradientComputed) {
                normalGradientBaselineCompleted=completed;
                if(completed) pairBaseline=std::move(copies);
            } else {
                HRESULT pairColorHr=E_UNEXPECTED,pairDepthHr=E_UNEXPECTED;
                firedodo_native::WaterBaselineTrace pairTrace;
                if(completed && normalGradientBaselineCompleted) try {
                    pairColorHr=pairBaseline[0].comparePixelBits(copies[0],true,normalGradientPairRGBAExact);
                    pairDepthHr=pairBaseline[1].comparePixelBits(copies[1],true,normalGradientPairDepthExact);
                    std::vector<float> baseColor,baseDepth,exportColor,exportDepth;
                    if(SUCCEEDED(pairColorHr) && SUCCEEDED(pairDepthHr) &&
                        SUCCEEDED(pairBaseline[0].copyRgba32f(baseColor,true)) &&
                        SUCCEEDED(pairBaseline[1].copyR32f(baseDepth,true)) &&
                        SUCCEEDED(copies[0].copyRgba32f(exportColor,true)) &&
                        SUCCEEDED(copies[1].copyR32f(exportDepth,true)))
                        firedodo_native::inspectWaterBaseline(baseColor,exportColor,baseDepth,exportDepth,
                            reference.color,after.color,owner->width,owner->height,true,pairTrace);
                    normalGradientPairAvailable=SUCCEEDED(pairColorHr) && SUCCEEDED(pairDepthHr) && pairTrace.complete &&
                        pairTrace.exactRGBA==normalGradientPairRGBAExact && pairTrace.exactDepth==normalGradientPairDepthExact;
                } catch(const std::bad_alloc&) { normalGradientPairAvailable=false; }
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterObserverNormalGradientPair v1 frame=" << reference.frame
                    << " baselineFactor=" << factor-1 << " exportFactor=" << factor
                    << " baselineCompleted=" << normalGradientBaselineCompleted << " exportCompleted=" << completed
                    << " available=" << normalGradientPairAvailable << " colorCompareHr=0x" << std::hex << pairColorHr
                    << " depthCompareHr=0x" << pairDepthHr << std::dec
                    << " exactPairRGBA=" << normalGradientPairRGBAExact << " exactPairDepth=" << normalGradientPairDepthExact
                    << " rgbaBitPixels=" << pairTrace.rgbaBitPixels << " rgbBitPixels=" << pairTrace.rgbBitPixels
                    << " alphaBitPixels=" << pairTrace.alphaBitPixels << " channelBitPixels=" << pairTrace.channelBitPixels[0] << ','
                    << pairTrace.channelBitPixels[1] << ',' << pairTrace.channelBitPixels[2] << ',' << pairTrace.channelBitPixels[3]
                    << " maximumChannelDelta=" << pairTrace.maximumChannelDelta[0] << ',' << pairTrace.maximumChannelDelta[1] << ','
                    << pairTrace.maximumChannelDelta[2] << ',' << pairTrace.maximumChannelDelta[3]
                    << " outsideMaskChangedPixels=" << pairTrace.outsideMaskChangedPixels
                    << " maskInteriorChangedPixels=" << pairTrace.maskInteriorChangedPixels
                    << " maskBoundaryChangedPixels=" << pairTrace.maskBoundaryChangedPixels
                    << " imageEdgeChangedPixels=" << pairTrace.imageEdgeChangedPixels
                    << " coverageAdded=" << pairTrace.coverageAdded << " coverageLost=" << pairTrace.coverageLost
                    << " depthBitPixels=" << pairTrace.depthBitPixels << " maximumDepthDelta=" << pairTrace.maximumDepthDelta
                    << " baselineExportMask=0 exportMask=6 componentMask=0 identicalNormalGradientSourcePolicy=1 explicitNormalSamples=6 precisePolicy=0"
                    << " independentNormalGradientAnchor=1 sameRetainedVSRootResources=1 targetSemanticsUnchanged=1"
                    << " pairReferenceSeparateFromOriginalAndFull=1 pairMatchCannotWaiveOriginalFullGate=1"
                    << " nativeInstructionOrderUnobserved=1 causeUnclassified=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
                    << std::setprecision(6) << LL_ENDL;
                if(pairTrace.complete && pairTrace.first.valid) {
                    const auto& point=pairTrace.first;
                    LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterObserverNormalGradientPairPoint v1 frame=" << reference.frame
                        << " baselineFactor=" << factor-1 << " exportFactor=" << factor << " pixel=" << point.x << ',' << point.y
                        << " computedRGBA=" << point.original[0] << ',' << point.original[1] << ',' << point.original[2] << ',' << point.original[3]
                        << " zeroExportRGBA=" << point.fresh[0] << ',' << point.fresh[1] << ',' << point.fresh[2] << ',' << point.fresh[3]
                        << " computedDepth=" << point.originalDepth << " zeroExportDepth=" << point.freshDepth
                        << " productionMask=" << point.productionMask << " bottomRowFirst=1 originalNotRebased=1 diagnosticOnly=1"
                        << std::setprecision(6) << LL_ENDL;
                }
            }
        }
        if(!restore && firedodo_native::waterObserverNormalSamplePrecision(mode)) {
            auto& pairBaseline=owner->observerNormalSamplePrecisionBaselineReadbacks;
            if(mode==firedodo_native::WaterObserverIsolation::PixelNormalSamplePreciseComputed) {
                normalSamplePrecisionBaselineCompleted=completed;
                if(completed) pairBaseline=std::move(copies);
            } else {
                HRESULT pairColorHr=E_UNEXPECTED,pairDepthHr=E_UNEXPECTED;
                firedodo_native::WaterBaselineTrace pairTrace;
                if(completed && normalSamplePrecisionBaselineCompleted) try {
                    pairColorHr=pairBaseline[0].comparePixelBits(copies[0],true,normalSamplePrecisionPairRGBAExact);
                    pairDepthHr=pairBaseline[1].comparePixelBits(copies[1],true,normalSamplePrecisionPairDepthExact);
                    std::vector<float> baseColor,baseDepth,exportColor,exportDepth;
                    if(SUCCEEDED(pairColorHr) && SUCCEEDED(pairDepthHr) &&
                        SUCCEEDED(pairBaseline[0].copyRgba32f(baseColor,true)) &&
                        SUCCEEDED(pairBaseline[1].copyR32f(baseDepth,true)) &&
                        SUCCEEDED(copies[0].copyRgba32f(exportColor,true)) &&
                        SUCCEEDED(copies[1].copyR32f(exportDepth,true)))
                        firedodo_native::inspectWaterBaseline(baseColor,exportColor,baseDepth,exportDepth,
                            reference.color,after.color,owner->width,owner->height,true,pairTrace);
                    normalSamplePrecisionPairAvailable=SUCCEEDED(pairColorHr) && SUCCEEDED(pairDepthHr) && pairTrace.complete &&
                        pairTrace.exactRGBA==normalSamplePrecisionPairRGBAExact && pairTrace.exactDepth==normalSamplePrecisionPairDepthExact;
                } catch(const std::bad_alloc&) { normalSamplePrecisionPairAvailable=false; }
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterObserverNormalSamplePrecisionPair v1 frame=" << reference.frame
                    << " baselineFactor=" << factor-1 << " exportFactor=" << factor
                    << " baselineCompleted=" << normalSamplePrecisionBaselineCompleted << " exportCompleted=" << completed
                    << " available=" << normalSamplePrecisionPairAvailable << " colorCompareHr=0x" << std::hex << pairColorHr
                    << " depthCompareHr=0x" << pairDepthHr << std::dec
                    << " exactPairRGBA=" << normalSamplePrecisionPairRGBAExact << " exactPairDepth=" << normalSamplePrecisionPairDepthExact
                    << " rgbaBitPixels=" << pairTrace.rgbaBitPixels << " rgbBitPixels=" << pairTrace.rgbBitPixels
                    << " alphaBitPixels=" << pairTrace.alphaBitPixels << " channelBitPixels=" << pairTrace.channelBitPixels[0] << ','
                    << pairTrace.channelBitPixels[1] << ',' << pairTrace.channelBitPixels[2] << ',' << pairTrace.channelBitPixels[3]
                    << " maximumChannelDelta=" << pairTrace.maximumChannelDelta[0] << ',' << pairTrace.maximumChannelDelta[1] << ','
                    << pairTrace.maximumChannelDelta[2] << ',' << pairTrace.maximumChannelDelta[3]
                    << " outsideMaskChangedPixels=" << pairTrace.outsideMaskChangedPixels
                    << " maskInteriorChangedPixels=" << pairTrace.maskInteriorChangedPixels
                    << " maskBoundaryChangedPixels=" << pairTrace.maskBoundaryChangedPixels
                    << " imageEdgeChangedPixels=" << pairTrace.imageEdgeChangedPixels
                    << " coverageAdded=" << pairTrace.coverageAdded << " coverageLost=" << pairTrace.coverageLost
                    << " depthBitPixels=" << pairTrace.depthBitPixels << " maximumDepthDelta=" << pairTrace.maximumDepthDelta
                    << " baselineExportMask=0 exportMask=6 componentMask=0 identicalNormalSamplePrecisionSourcePolicy=1 preciseNormalSamples=6 broadDiffusePrecision=0"
                    << " independentNormalSamplePrecisionAnchor=1 sameRetainedVSRootResources=1 targetSemanticsUnchanged=1"
                    << " pairReferenceSeparateFromOriginalAndFull=1 pairMatchCannotWaiveOriginalFullGate=1"
                    << " nativeInstructionOrderUnobserved=1 causeUnclassified=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
                    << std::setprecision(6) << LL_ENDL;
                if(pairTrace.complete && pairTrace.first.valid) {
                    const auto& point=pairTrace.first;
                    LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterObserverNormalSamplePrecisionPairPoint v1 frame=" << reference.frame
                        << " baselineFactor=" << factor-1 << " exportFactor=" << factor << " pixel=" << point.x << ',' << point.y
                        << " computedRGBA=" << point.original[0] << ',' << point.original[1] << ',' << point.original[2] << ',' << point.original[3]
                        << " zeroExportRGBA=" << point.fresh[0] << ',' << point.fresh[1] << ',' << point.fresh[2] << ',' << point.fresh[3]
                        << " computedDepth=" << point.originalDepth << " zeroExportDepth=" << point.freshDepth
                        << " productionMask=" << point.productionMask << " bottomRowFirst=1 originalNotRebased=1 diagnosticOnly=1"
                        << std::setprecision(6) << LL_ENDL;
                }
            }
        }
        if(!restore && firedodo_native::waterObserverShorelineMad(mode)) {
            auto& pairBaseline=owner->observerShorelineMadBaselineReadbacks;
            if(mode==firedodo_native::WaterObserverIsolation::PixelShorelineMadComputed) {
                shorelineMadBaselineCompleted=completed;
                if(completed) pairBaseline=std::move(copies);
            } else {
                HRESULT pairColorHr=E_UNEXPECTED,pairDepthHr=E_UNEXPECTED;
                firedodo_native::WaterBaselineTrace pairTrace;
                if(completed && shorelineMadBaselineCompleted) try {
                    pairColorHr=pairBaseline[0].comparePixelBits(copies[0],true,shorelineMadPairRGBAExact);
                    pairDepthHr=pairBaseline[1].comparePixelBits(copies[1],true,shorelineMadPairDepthExact);
                    std::vector<float> baseColor,baseDepth,exportColor,exportDepth;
                    if(SUCCEEDED(pairColorHr) && SUCCEEDED(pairDepthHr) &&
                        SUCCEEDED(pairBaseline[0].copyRgba32f(baseColor,true)) &&
                        SUCCEEDED(pairBaseline[1].copyR32f(baseDepth,true)) &&
                        SUCCEEDED(copies[0].copyRgba32f(exportColor,true)) &&
                        SUCCEEDED(copies[1].copyR32f(exportDepth,true)))
                        firedodo_native::inspectWaterBaseline(baseColor,exportColor,baseDepth,exportDepth,
                            reference.color,after.color,owner->width,owner->height,true,pairTrace);
                    shorelineMadPairAvailable=SUCCEEDED(pairColorHr) && SUCCEEDED(pairDepthHr) && pairTrace.complete &&
                        pairTrace.exactRGBA==shorelineMadPairRGBAExact && pairTrace.exactDepth==shorelineMadPairDepthExact;
                } catch(const std::bad_alloc&) { shorelineMadPairAvailable=false; }
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterObserverShorelineMadPair v1 frame=" << reference.frame
                    << " baselineFactor=" << factor-1 << " exportFactor=" << factor
                    << " baselineCompleted=" << shorelineMadBaselineCompleted << " exportCompleted=" << completed
                    << " available=" << shorelineMadPairAvailable << " colorCompareHr=0x" << std::hex << pairColorHr
                    << " depthCompareHr=0x" << pairDepthHr << std::dec
                    << " exactPairRGBA=" << shorelineMadPairRGBAExact << " exactPairDepth=" << shorelineMadPairDepthExact
                    << " rgbaBitPixels=" << pairTrace.rgbaBitPixels << " rgbBitPixels=" << pairTrace.rgbBitPixels
                    << " alphaBitPixels=" << pairTrace.alphaBitPixels << " channelBitPixels=" << pairTrace.channelBitPixels[0] << ','
                    << pairTrace.channelBitPixels[1] << ',' << pairTrace.channelBitPixels[2] << ',' << pairTrace.channelBitPixels[3]
                    << " maximumChannelDelta=" << pairTrace.maximumChannelDelta[0] << ',' << pairTrace.maximumChannelDelta[1] << ','
                    << pairTrace.maximumChannelDelta[2] << ',' << pairTrace.maximumChannelDelta[3]
                    << " outsideMaskChangedPixels=" << pairTrace.outsideMaskChangedPixels
                    << " maskInteriorChangedPixels=" << pairTrace.maskInteriorChangedPixels
                    << " maskBoundaryChangedPixels=" << pairTrace.maskBoundaryChangedPixels
                    << " imageEdgeChangedPixels=" << pairTrace.imageEdgeChangedPixels
                    << " coverageAdded=" << pairTrace.coverageAdded << " coverageLost=" << pairTrace.coverageLost
                    << " depthBitPixels=" << pairTrace.depthBitPixels << " maximumDepthDelta=" << pairTrace.maximumDepthDelta
                    << " baselineExportMask=0 exportMask=6 componentMask=0 identicalShorelineMadSourcePolicy=1 terminalAssignments=1 precisePolicy=0"
                    << " independentShorelineMadAnchor=1 sameRetainedVSRootResources=1 targetSemanticsUnchanged=1"
                    << " pairReferenceSeparateFromOriginalAndFull=1 pairMatchCannotWaiveOriginalFullGate=1"
                    << " nativeInstructionOrderUnobserved=1 causeUnclassified=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
                    << std::setprecision(6) << LL_ENDL;
                if(pairTrace.complete && pairTrace.first.valid) {
                    const auto& point=pairTrace.first;
                    LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterObserverShorelineMadPairPoint v1 frame=" << reference.frame
                        << " baselineFactor=" << factor-1 << " exportFactor=" << factor << " pixel=" << point.x << ',' << point.y
                        << " computedRGBA=" << point.original[0] << ',' << point.original[1] << ',' << point.original[2] << ',' << point.original[3]
                        << " zeroExportRGBA=" << point.fresh[0] << ',' << point.fresh[1] << ',' << point.fresh[2] << ',' << point.fresh[3]
                        << " computedDepth=" << point.originalDepth << " zeroExportDepth=" << point.freshDepth
                        << " productionMask=" << point.productionMask << " bottomRowFirst=1 originalNotRebased=1 diagnosticOnly=1"
                        << std::setprecision(6) << LL_ENDL;
                }
            }
        }
        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterObserverFactor v18 frame=" << reference.frame
            << " factor=" << factor << " stage=" << (restore?"restore":"control") << " operation=" << operation
            << " hr=0x" << std::hex << hr << " colorReadHr=0x" << colorHr << " depthReadHr=0x" << depthHr
            << " observerColorCompareHr=0x" << observerColorHr << " observerDepthCompareHr=0x" << observerDepthHr << std::dec
            << " retired=" << retired << " retainedShaders=" << retained << " available=" << trace.complete
            << " completed=" << completed << " exactOriginalRGBA=" << trace.exactRGBA << " exactOriginalDepth=" << trace.exactDepth
            << " exactObserverRGBA=" << exactObserverRGBA << " exactObserverDepth=" << exactObserverDepth
            << " originalVS=" << (restore || factor==0) << " observerVS=" << (!restore && factor!=0)
            << " originalPS=" << (restore || factor<2) << " observerCBV=" << !restore
            << " pixelExportGroup=" << (!restore && firedodo_native::waterObserverPixelGroup(mode))
            << " exportMask=" << (restore?0u:firedodo_native::waterObserverExportMask(mode))
            << " wave1ComponentMask=" << (restore?0u:firedodo_native::waterObserverWave1Components(mode))
            << " constantZeroWave1Export=" << (!restore && firedodo_native::waterObserverConstantZeroWave1Export(mode))
            << " preciseDiffuse=" << (!restore && firedodo_native::waterObserverPreciseDiffuse(mode))
            << " preciseWaveSum=" << (!restore && firedodo_native::waterObserverPreciseWaveSum(mode))
            << " preciseNormalizedWave=" << (!restore && firedodo_native::waterObserverPreciseNormalizedWave(mode))
            << " preciseSurfaceNormal=" << (!restore && firedodo_native::waterObserverPreciseSurfaceNormal(mode))
            << " preciseViewVector=" << (!restore && firedodo_native::waterObserverPreciseViewVector(mode))
            << " preciseWorldView=" << (!restore && firedodo_native::waterObserverPreciseWorldView(mode))
            << " outputFieldOrder=" << (!restore && firedodo_native::waterObserverOutputFieldOrder(mode))
            << " normalGradients=" << (!restore && firedodo_native::waterObserverNormalGradients(mode))
            << " preciseNormalSamples=" << (!restore && firedodo_native::waterObserverNormalSamplePrecision(mode))
            << " shorelineMad=" << (!restore && firedodo_native::waterObserverShorelineMad(mode))
            << " directProduct=" << (!restore && firedodo_native::waterObserverDirectProduct(mode))
            << " reflectionProduct=" << (!restore && firedodo_native::waterObserverReflectionProduct(mode))
            << " lightContributionZero=" << (!restore && (mode==firedodo_native::WaterObserverIsolation::PixelDirectContributionZero ||
                mode==firedodo_native::WaterObserverIsolation::PixelReflectionContributionZero))
            << " splitWave1OmittedHalfZero=" << (!restore &&
                (firedodo_native::waterObserverWave1Components(mode)==1 || firedodo_native::waterObserverWave1Components(mode)==2))
            << " omittedWaveLinearExportMask=" << (restore?0u:firedodo_native::waterObserverOmittedWaveLinearExportMask(mode))
            << " expectedReference=" << (!restore && mode==firedodo_native::WaterObserverIsolation::PixelFull?"full-observer":"original")
            << " exactExpectedRGBAAndDepth=" << expectedExact
            << " pixelBytecodeCompareAvailable=" << (!restore && SUCCEEDED(pixelBytecodeHr))
            << " pixelBytecodeExactFullObserver=" << (!restore && pixelBytecodeExact)
            << " rgbaBitPixels=" << trace.rgbaBitPixels << " rgbBitPixels=" << trace.rgbBitPixels
            << " alphaBitPixels=" << trace.alphaBitPixels << " channelBitPixels=" << trace.channelBitPixels[0] << ','
            << trace.channelBitPixels[1] << ',' << trace.channelBitPixels[2] << ',' << trace.channelBitPixels[3]
            << " maximumChannelDelta=" << trace.maximumChannelDelta[0] << ',' << trace.maximumChannelDelta[1] << ','
            << trace.maximumChannelDelta[2] << ',' << trace.maximumChannelDelta[3]
            << " maskInteriorChangedPixels=" << trace.maskInteriorChangedPixels << " maskBoundaryChangedPixels=" << trace.maskBoundaryChangedPixels
            << " outsideMaskChangedPixels=" << trace.outsideMaskChangedPixels << " imageEdgeChangedPixels=" << trace.imageEdgeChangedPixels
            << " coverageAdded=" << trace.coverageAdded << " coverageLost=" << trace.coverageLost
            << " depthBitPixels=" << trace.depthBitPixels << " maximumDepthDelta=" << trace.maximumDepthDelta
            << " immutableOriginalAndObserver=1 retainedVSRootRequired=1 privateGroupPSCompiledOnce=1 rasterStateFromOriginal=1"
            << " exactOriginalConstantPrefixRequired=1 sameOriginalTargetsRequired=1"
            << " availabilityNotAgreement=1 causeUnclassified=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
            << std::setprecision(6) << LL_ENDL;
        if(trace.complete && trace.first.valid) {
            const auto& point=trace.first;
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterObserverFactorPoint v18 frame=" << reference.frame
                << " factor=" << factor << " stage=" << (restore?"restore":"control") << " pixel=" << point.x << ',' << point.y
                << " exportMask=" << (restore?0u:firedodo_native::waterObserverExportMask(mode))
                << " wave1ComponentMask=" << (restore?0u:firedodo_native::waterObserverWave1Components(mode))
                << " constantZeroWave1Export=" << (!restore && firedodo_native::waterObserverConstantZeroWave1Export(mode))
                << " preciseDiffuse=" << (!restore && firedodo_native::waterObserverPreciseDiffuse(mode))
                << " preciseWaveSum=" << (!restore && firedodo_native::waterObserverPreciseWaveSum(mode))
                << " preciseNormalizedWave=" << (!restore && firedodo_native::waterObserverPreciseNormalizedWave(mode))
                << " preciseSurfaceNormal=" << (!restore && firedodo_native::waterObserverPreciseSurfaceNormal(mode))
                << " preciseViewVector=" << (!restore && firedodo_native::waterObserverPreciseViewVector(mode))
                << " preciseWorldView=" << (!restore && firedodo_native::waterObserverPreciseWorldView(mode))
                << " outputFieldOrder=" << (!restore && firedodo_native::waterObserverOutputFieldOrder(mode))
                << " normalGradients=" << (!restore && firedodo_native::waterObserverNormalGradients(mode))
                << " preciseNormalSamples=" << (!restore && firedodo_native::waterObserverNormalSamplePrecision(mode))
                << " shorelineMad=" << (!restore && firedodo_native::waterObserverShorelineMad(mode))
                << " directProduct=" << (!restore && firedodo_native::waterObserverDirectProduct(mode))
                << " reflectionProduct=" << (!restore && firedodo_native::waterObserverReflectionProduct(mode))
                << " lightContributionZero=" << (!restore && (mode==firedodo_native::WaterObserverIsolation::PixelDirectContributionZero ||
                    mode==firedodo_native::WaterObserverIsolation::PixelReflectionContributionZero))
                << " omittedWaveLinearExportMask=" << (restore?0u:firedodo_native::waterObserverOmittedWaveLinearExportMask(mode))
                << " originalRGBA=" << point.original[0] << ',' << point.original[1] << ',' << point.original[2] << ',' << point.original[3]
                << " factorRGBA=" << point.fresh[0] << ',' << point.fresh[1] << ',' << point.fresh[2] << ',' << point.fresh[3]
                << " originalBits=" << std::hex << point.originalBits[0] << ',' << point.originalBits[1] << ','
                << point.originalBits[2] << ',' << point.originalBits[3]
                << " factorBits=" << point.freshBits[0] << ',' << point.freshBits[1] << ',' << point.freshBits[2] << ',' << point.freshBits[3] << std::dec
                << " originalDepth=" << point.originalDepth << " factorDepth=" << point.freshDepth
                << " rgbDelta=" << point.rgbDelta << " alphaDelta=" << point.alphaDelta << " productionMask=" << point.productionMask
                << " bottomRowFirst=1 causeUnclassified=1 diagnosticOnly=1" << std::setprecision(6) << LL_ENDL;
        }
        if(!restore && firedodo_native::waterObserverLightProduct(mode)) {
            const bool direct=firedodo_native::waterObserverDirectProduct(mode) ||
                mode==firedodo_native::WaterObserverIsolation::PixelDirectContributionZero;
            const unsigned policy=direct?0u:1u;
            const bool negative=mode==firedodo_native::WaterObserverIsolation::PixelDirectContributionZero ||
                mode==firedodo_native::WaterObserverIsolation::PixelReflectionContributionZero;
            const bool computed=mode==firedodo_native::WaterObserverIsolation::PixelDirectProductComputed ||
                mode==firedodo_native::WaterObserverIsolation::PixelReflectionProductComputed;
            if(computed) {
                lightBaselineCompleted[policy]=completed;
                if(completed) owner->observerLightProductBaselineReadbacks[policy]=std::move(copies);
            } else {
                auto& baseline=negative?owner->observerNoExportsBaselineReadbacks:
                    owner->observerLightProductBaselineReadbacks[policy];
                const bool baselineCompleted=negative?noExportsBaselineCompleted:lightBaselineCompleted[policy];
                bool exactColor=false,exactDepth=false;
                HRESULT pairColorHr=E_UNEXPECTED,pairDepthHr=E_UNEXPECTED;
                firedodo_native::WaterBaselineTrace pair;
                if(completed && baselineCompleted) try {
                    pairColorHr=baseline[0].comparePixelBits(copies[0],true,exactColor);
                    pairDepthHr=baseline[1].comparePixelBits(copies[1],true,exactDepth);
                    std::vector<float> baseColor,baseDepth,freshColor,freshDepth;
                    if(SUCCEEDED(pairColorHr) && SUCCEEDED(pairDepthHr) &&
                        SUCCEEDED(baseline[0].copyRgba32f(baseColor,true)) &&
                        SUCCEEDED(baseline[1].copyR32f(baseDepth,true)) &&
                        SUCCEEDED(copies[0].copyRgba32f(freshColor,true)) &&
                        SUCCEEDED(copies[1].copyR32f(freshDepth,true)))
                        firedodo_native::inspectWaterBaseline(baseColor,freshColor,baseDepth,freshDepth,
                            reference.color,after.color,owner->width,owner->height,true,pair);
                } catch(const std::bad_alloc&) { pair={}; }
                const bool available=SUCCEEDED(pairColorHr) && SUCCEEDED(pairDepthHr) && pair.complete &&
                    pair.exactRGBA==exactColor && pair.exactDepth==exactDepth;
                const bool active=available && pair.rgbBitPixels>0 && pair.alphaBitPixels==0 && exactDepth &&
                    pair.coverageAdded==0 && pair.coverageLost==0;
                if(negative) { lightActivityAvailable[policy]=available; lightActivityProven[policy]=active; }
                else { lightPairAvailable[policy]=available; lightPairRGBAExact[policy]=exactColor; lightPairDepthExact[policy]=exactDepth; }
                LL_INFOS("Firedodo") << std::setprecision(17)
                    << (negative?"NativeWaterObserverLightActivity v1 frame=":"NativeWaterObserverLightProductPair v1 frame=") << reference.frame
                    << " policy=" << (direct?"direct":"reflection") << " baselineFactor=" << (negative?2u:factor-1)
                    << " factor=" << factor << " baselineCompleted=" << baselineCompleted << " controlCompleted=" << completed
                    << " available=" << available << " colorCompareHr=0x" << std::hex << pairColorHr
                    << " depthCompareHr=0x" << pairDepthHr << std::dec
                    << " exactPairRGBA=" << exactColor << " exactPairDepth=" << exactDepth << " activeContributionProven=" << (negative && active)
                    << " rgbaBitPixels=" << pair.rgbaBitPixels << " rgbBitPixels=" << pair.rgbBitPixels << " alphaBitPixels=" << pair.alphaBitPixels
                    << " channelBitPixels=" << pair.channelBitPixels[0] << ',' << pair.channelBitPixels[1] << ','
                    << pair.channelBitPixels[2] << ',' << pair.channelBitPixels[3]
                    << " maximumChannelDelta=" << pair.maximumChannelDelta[0] << ',' << pair.maximumChannelDelta[1] << ','
                    << pair.maximumChannelDelta[2] << ',' << pair.maximumChannelDelta[3]
                    << " maskInteriorChangedPixels=" << pair.maskInteriorChangedPixels << " maskBoundaryChangedPixels=" << pair.maskBoundaryChangedPixels
                    << " outsideMaskChangedPixels=" << pair.outsideMaskChangedPixels << " imageEdgeChangedPixels=" << pair.imageEdgeChangedPixels
                    << " coverageAdded=" << pair.coverageAdded << " coverageLost=" << pair.coverageLost
                    << " depthBitPixels=" << pair.depthBitPixels << " maximumDepthDelta=" << pair.maximumDepthDelta
                    << " baselineExportMask=0 exportMask=" << firedodo_native::waterObserverExportMask(mode)
                    << " componentMask=0 contributionZero=" << negative << " ownGroupedPairAnchor=" << !negative
                    << " unqualifiedNoExportsActivityAnchor=" << negative << " unavailableOrZeroIsNotActivityProof=1"
                    << " originalNotRebased=1 fullNotRebased=1 pairCannotWaiveOriginalFullGate=1"
                    << " nativeInstructionOrderUnobserved=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
                    << std::setprecision(6) << LL_ENDL;
                if(pair.complete && pair.first.valid) {
                    const auto& point=pair.first;
                    LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterObserverLightProductPoint v1 frame=" << reference.frame
                        << " policy=" << (direct?"direct":"reflection") << " factor=" << factor << " contributionZero=" << negative
                        << " pixel=" << point.x << ',' << point.y
                        << " baselineRGBA=" << point.original[0] << ',' << point.original[1] << ',' << point.original[2] << ',' << point.original[3]
                        << " controlRGBA=" << point.fresh[0] << ',' << point.fresh[1] << ',' << point.fresh[2] << ',' << point.fresh[3]
                        << " baselineDepth=" << point.originalDepth << " controlDepth=" << point.freshDepth
                        << " productionMask=" << point.productionMask << " bottomRowFirst=1 originalNotRebased=1 diagnosticOnly=1"
                        << std::setprecision(6) << LL_ENDL;
                }
            }
        }
        // Freeze the ordinary NOEXPORTS control independently of ORIGINAL and
        // FULL. Negatives must not mistake existing observer-rounding pixels
        // for an active contribution. Never move an unretired copy.
        if(!restore && mode==firedodo_native::WaterObserverIsolation::PixelNoExports) {
            noExportsBaselineCompleted=completed;
            if(completed) owner->observerNoExportsBaselineReadbacks=std::move(copies);
        }
        return restore?restored:completed;
    };
    bool factorRunnable=originalRestoreAccepted;
    for(unsigned factor=0;factor<firedodo_native::waterObserverIsolationCount && factorRunnable;++factor) {
        firedodo_native::WaterBaselineTrace control,restored;
        bool controlExact=false,restorationExact=false;
        const bool completed=runObserverFactor(factor,false,control,controlExact);
        factorCompleted+=completed;
        // Even a readable NONEXACT control must restore before moving on.
        const bool restoreCompleted=!owner->submitted && !owner->uncertain && runObserverFactor(factor,true,restored,restorationExact);
        factorRestored+=restoreCompleted;
        factorRunnable=completed && restoreCompleted;
        factorControlsExact=factorControlsExact && factorRunnable && controlExact && restorationExact;
        if(!owner->submitted && !owner->uncertain) { owner->observerFactorReadbacks={}; owner->originalReplayReadbacks={}; }
    }
    factorControlsExact=factorControlsExact && factorCompleted==firedodo_native::waterObserverIsolationCount &&
        factorRestored==firedodo_native::waterObserverIsolationCount;
    primitiveFrameBaselineExact=primitiveFrameBaselineExact && factorControlsExact;
    primitivePassAccepted=primitivePassAccepted && factorRunnable && precisionPairAvailable && wavePrecisionPairAvailable &&
        normalizedWavePairAvailable && surfaceNormalPairAvailable && viewVectorPairAvailable && worldViewPairAvailable &&
        fieldOrderPairAvailable && normalGradientPairAvailable && normalSamplePrecisionPairAvailable && shorelineMadPairAvailable &&
        lightPairAvailable[0] && lightPairAvailable[1];
    LL_INFOS("Firedodo") << "NativeWaterObserverFactorSummary v18 frame=" << reference.frame
        << " expected=" << firedodo_native::waterObserverIsolationCount << " completed=" << factorCompleted
        << " restored=" << factorRestored << " controlsExact=" << factorControlsExact
        << " fullObserverExactOriginalRGBA=" << primitiveOriginalRGBAExact << " fullObserverExactOriginalDepth=" << primitiveOriginalDepthExact
        << " originalBaselineAccepted=" << primitiveFrameBaselineExact
        << " retainedOriginalPSFirstTwoFactors=1 sharedObserverRootAndConstants=1 retainedObserverVSForPixelGroups=1"
        << " privateGroupPSCompiledOnce=1 exportMasks=0,3,12,16,31,15,19,28,14,13,11,7,6,2,4 fullObserverMask=31"
        << " leaveOneWaveLinearExportOutMasks=14,13,11,7 omittedExportBits=1,2,4,8"
        << " minimalWave1OwnershipLinear0Mask=6 singletonWave1OwnershipMask=2 singletonLinear0Mask=4"
        << " splitMask6Factors=17,18 splitWave1ComponentMasks=1,2 componentBit1=UVzw componentBit2=primitiveDrawIds"
        << " splitOmittedHalfLiteralZero=1 existingWholeExportSemanticsUnchanged=1 splitNotInstructionCauseProof=1"
        << " constantZeroWave1Factor=19 constantZeroExportMask=6 constantZeroComponentMask=0 bit4Retained=1"
        << " constantZeroUsesNoWave1UvOrOwnershipInputs=1 constantNotInstructionCauseProof=1"
        << " preciseComputedFactor=20 preciseZeroExportFactor=21 precisePairAvailable=" << precisionPairAvailable
        << " precisePairRGBAExact=" << precisionPairRGBAExact << " precisePairDepthExact=" << precisionPairDepthExact
        << " transitiveColorDependencyControl=1 precisePairCannotWaiveOriginalFullGate=1"
        << " wavePreciseComputedFactor=22 wavePreciseZeroExportFactor=23 wavePrecisePairAvailable=" << wavePrecisionPairAvailable
        << " wavePrecisePairRGBAExact=" << wavePrecisionPairRGBAExact << " wavePrecisePairDepthExact=" << wavePrecisionPairDepthExact
        << " waveOnlySourceDeclaration=1 independentPrecisionPolicyAnchors=1 wavePairCannotWaiveOriginalFullGate=1"
        << " normalizedWaveComputedFactor=24 normalizedWaveZeroExportFactor=25 normalizedWavePairAvailable=" << normalizedWavePairAvailable
        << " normalizedWavePairRGBAExact=" << normalizedWavePairRGBAExact << " normalizedWavePairDepthExact=" << normalizedWavePairDepthExact
        << " normalizedWavePairCannotWaiveOriginalFullGate=1"
        << " surfaceNormalComputedFactor=26 surfaceNormalZeroExportFactor=27 surfaceNormalPairAvailable=" << surfaceNormalPairAvailable
        << " surfaceNormalPairRGBAExact=" << surfaceNormalPairRGBAExact << " surfaceNormalPairDepthExact=" << surfaceNormalPairDepthExact
        << " surfaceNormalPairCannotWaiveOriginalFullGate=1"
        << " viewVectorComputedFactor=28 viewVectorZeroExportFactor=29 viewVectorPairAvailable=" << viewVectorPairAvailable
        << " viewVectorPairRGBAExact=" << viewVectorPairRGBAExact << " viewVectorPairDepthExact=" << viewVectorPairDepthExact
        << " viewVectorPairCannotWaiveOriginalFullGate=1"
        << " worldViewComputedFactor=30 worldViewZeroExportFactor=31 worldViewPairAvailable=" << worldViewPairAvailable
        << " worldViewPairRGBAExact=" << worldViewPairRGBAExact << " worldViewPairDepthExact=" << worldViewPairDepthExact
        << " worldViewPairCannotWaiveOriginalFullGate=1"
        << " outputFieldOrderComputedFactor=32 outputFieldOrderZeroExportFactor=33 outputFieldOrderPairAvailable=" << fieldOrderPairAvailable
        << " outputFieldOrderPairRGBAExact=" << fieldOrderPairRGBAExact << " outputFieldOrderPairDepthExact=" << fieldOrderPairDepthExact
        << " independentFieldOrderAnchor=1 outputFieldOrderPairCannotWaiveOriginalFullGate=1"
        << " normalGradientComputedFactor=34 normalGradientZeroExportFactor=35 normalGradientPairAvailable=" << normalGradientPairAvailable
        << " normalGradientPairRGBAExact=" << normalGradientPairRGBAExact << " normalGradientPairDepthExact=" << normalGradientPairDepthExact
        << " independentNormalGradientAnchor=1 explicitNormalSamples=6 normalGradientPairCannotWaiveOriginalFullGate=1"
        << " normalSamplePrecisionComputedFactor=36 normalSamplePrecisionZeroExportFactor=37 normalSamplePrecisionPairAvailable=" << normalSamplePrecisionPairAvailable
        << " normalSamplePrecisionPairRGBAExact=" << normalSamplePrecisionPairRGBAExact << " normalSamplePrecisionPairDepthExact=" << normalSamplePrecisionPairDepthExact
        << " independentNormalSamplePrecisionAnchor=1 preciseNormalSamples=6 normalSamplePrecisionPairCannotWaiveOriginalFullGate=1"
        << " shorelineMadComputedFactor=38 shorelineMadZeroExportFactor=39 shorelineMadPairAvailable=" << shorelineMadPairAvailable
        << " shorelineMadPairRGBAExact=" << shorelineMadPairRGBAExact << " shorelineMadPairDepthExact=" << shorelineMadPairDepthExact
        << " directProductComputedFactor=40 directProductZeroExportFactor=41 directProductPairAvailable=" << lightPairAvailable[0]
        << " directProductPairRGBAExact=" << lightPairRGBAExact[0] << " directProductPairDepthExact=" << lightPairDepthExact[0]
        << " reflectionProductComputedFactor=42 reflectionProductZeroExportFactor=43 reflectionProductPairAvailable=" << lightPairAvailable[1]
        << " reflectionProductPairRGBAExact=" << lightPairRGBAExact[1] << " reflectionProductPairDepthExact=" << lightPairDepthExact[1]
        << " directContributionZeroFactor=44 reflectionContributionZeroFactor=45 activityReferenceFactor=2"
        << " directActivityAvailable=" << lightActivityAvailable[0] << " directActivityProven=" << lightActivityProven[0]
        << " reflectionActivityAvailable=" << lightActivityAvailable[1] << " reflectionActivityProven=" << lightActivityProven[1]
        << " ownGroupedPairAnchors=1 independentUnqualifiedNoExportsAnchor=1 lightPairCannotWaiveOriginalFullGate=1"
        << " independentShorelineMadAnchor=1 terminalAssignments=1 precisePolicy=0 shorelineMadPairCannotWaiveOriginalFullGate=1"
        << " fullPositiveCompleted=" << fullPositiveCompleted << " fullPositiveExactObserver=" << fullPositiveExact
        << " fullPositivePixelBytecodeExactObserver=" << fullPositiveBytecodeExact
        << " positiveReferenceFullObserverOtherFactorsOriginal=1 originalFullObserverGateStillRequired=1"
        << " exactOriginalConstantPrefixRequired=1 sameOriginalTargetsRequired=1"
        << " groupOmissionMinimalSingletonControlsNotInstructionCauseProof=1 outsideMaskBitsRetained=1 noMismatchWaiver=1"
        << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
    LL_INFOS("Firedodo") << "NativeWaterPrimitiveFrameBaseline v1 frame=" << reference.frame
        << " exactOriginalRGBAAndDepth=" << primitiveFrameBaselineExact
        << " exactOriginalRGBA=" << primitiveOriginalRGBAExact << " exactOriginalDepth=" << primitiveOriginalDepthExact
        << " freshColorHr=0x" << std::hex << primitiveFreshColorHr << " freshDepthHr=0x" << primitiveFreshDepthHr
        << " originalDepthHr=0x" << primitiveOriginalDepthHr << std::dec
        << " retired=" << (!owner->submitted && !owner->uncertain)
        << " originalRawBaselineRequired=1 failedReadIsNotAgreement=1 noExtraGpuCopies=1 diagnosticOnly=1" << LL_ENDL;
    const auto& baselineDifference=primitiveBaselineDifference;
    LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterBaselineDifference v1 frame=" << reference.frame
        << " available=" << baselineDifference.complete << " pixels=" << baselineDifference.pixels
        << " maskPixels=" << baselineDifference.maskPixels << " rgbaBitPixels=" << baselineDifference.rgbaBitPixels
        << " rgbBitPixels=" << baselineDifference.rgbBitPixels << " alphaBitPixels=" << baselineDifference.alphaBitPixels
        << " alphaOnlyPixels=" << baselineDifference.alphaOnlyPixels << " numericRgbaPixels=" << baselineDifference.numericRgbaPixels
        << " bitOnlyPixels=" << baselineDifference.bitOnlyPixels
        << " channelBitPixels=" << baselineDifference.channelBitPixels[0] << ',' << baselineDifference.channelBitPixels[1]
        << ',' << baselineDifference.channelBitPixels[2] << ',' << baselineDifference.channelBitPixels[3]
        << " maximumChannelDelta=" << baselineDifference.maximumChannelDelta[0] << ',' << baselineDifference.maximumChannelDelta[1]
        << ',' << baselineDifference.maximumChannelDelta[2] << ',' << baselineDifference.maximumChannelDelta[3]
        << " maskChangedPixels=" << baselineDifference.maskChangedPixels
        << " outsideMaskChangedPixels=" << baselineDifference.outsideMaskChangedPixels
        << " imageEdgeChangedPixels=" << baselineDifference.imageEdgeChangedPixels
        << " maskBoundaryChangedPixels=" << baselineDifference.maskBoundaryChangedPixels
        << " maskInteriorChangedPixels=" << baselineDifference.maskInteriorChangedPixels
        << " coverageAdded=" << baselineDifference.coverageAdded << " coverageLost=" << baselineDifference.coverageLost
        << " depthBitPixels=" << baselineDifference.depthBitPixels << " maximumDepthDelta=" << baselineDifference.maximumDepthDelta
        << " exactRGBA=" << baselineDifference.exactRGBA << " exactDepth=" << baselineDifference.exactDepth
        << " originalBaselineAccepted=" << primitiveFrameBaselineExact
        << " admissionUnchanged=1 availabilityNotAgreement=1 alphaPositiveCoverageConvention=1 bottomRowFirst=1 maximumFivePoints=1"
        << " noExtraGpuCopies=1 noImageSizedScratch=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
        << std::setprecision(6) << LL_ENDL;
    if(baselineDifference.complete) {
        const firedodo_native::WaterBaselinePixel* points[]={&baselineDifference.first,&baselineDifference.worstRGB,
            &baselineDifference.worstAlpha,&baselineDifference.firstCoverage,&baselineDifference.firstOutsideMask};
        const char* roles[]={"first","worstRGB","worstAlpha","firstCoverage","firstOutsideMask"};
        for(unsigned p=0;p<5;++p) {
            const auto& point=*points[p]; if(!point.valid) continue;
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterBaselineDifferencePoint v1 frame=" << reference.frame
                << " role=" << roles[p] << " pixel=" << point.x << ',' << point.y
                << " originalRGBA=" << point.original[0] << ',' << point.original[1] << ',' << point.original[2] << ',' << point.original[3]
                << " freshRGBA=" << point.fresh[0] << ',' << point.fresh[1] << ',' << point.fresh[2] << ',' << point.fresh[3]
                << " originalBits=" << std::hex << point.originalBits[0] << ',' << point.originalBits[1] << ','
                << point.originalBits[2] << ',' << point.originalBits[3]
                << " freshBits=" << point.freshBits[0] << ',' << point.freshBits[1] << ',' << point.freshBits[2] << ',' << point.freshBits[3] << std::dec
                << " beforeRGBA=" << point.before[0] << ',' << point.before[1] << ',' << point.before[2] << ',' << point.before[3]
                << " productionRGBA=" << point.after[0] << ',' << point.after[1] << ',' << point.after[2] << ',' << point.after[3]
                << " originalDepth=" << point.originalDepth << " freshDepth=" << point.freshDepth
                << " rgbDelta=" << point.rgbDelta << " alphaDelta=" << point.alphaDelta
                << " productionMask=" << point.productionMask << " maskInterior=" << point.maskInterior << " imageEdge=" << point.imageEdge
                << " originalCovered=" << point.originalCovered << " freshCovered=" << point.freshCovered
                << " bitPatternsHex=1 stableBottomRowFirstTies=1 ownershipUnobserved=1 causeUnclassified=1"
                << " diagnosticOnly=1 productionAccepted=0 parityCertified=0" << std::setprecision(6) << LL_ENDL;
        }
    }
    for(unsigned stageIndex=0;stageIndex<2 && primitivePassAccepted;++stageIndex) {
        const auto primitiveStage=stageIndex==0?firedodo_native::WaterPrimitiveStage::PassThrough:
            firedodo_native::WaterPrimitiveStage::ViewportGate;
        auto& packets=owner->primitiveStagePackets[stageIndex];
        auto& colors=owner->primitiveStageColors[stageIndex];
        auto& depths=owner->primitiveStageDepth[stageIndex+1];
        auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
        const char* operation="allocate-owned-readbacks";
        HRESULT hr=packets.create(device,unsigned(wavePoints.size()));
        if(SUCCEEDED(hr)) { operation="record-private-primitive-stage";
            hr=owner->renderer.record(owner->waveSource,owner->waveView,
                false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,primitiveStage); }
        for(unsigned p=0;SUCCEEDED(hr) && p<wavePoints.size();++p) if(primitiveBaseline[p].complete) {
            for(unsigned plane=0;SUCCEEDED(hr) && plane<5;++plane)
                hr=packets.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                    p,plane,wavePoints[p].x,wavePoints[p].y);
        }
        if(SUCCEEDED(hr)) {
            auto* depth=owner->renderer.depthOutput();
            hr=depths.create(device,depth,owner->width,owner->height);
            if(SUCCEEDED(hr)) hr=depths.record(owner->renderer.readbackCommands(),depth);
        }
        if(SUCCEEDED(hr)) { operation="record-fresh-color";
            hr=colors.create(device,owner->renderer.output(0),owner->width,owner->height);
            if(SUCCEEDED(hr)) hr=colors.record(owner->renderer.readbackCommands(),owner->renderer.output(0)); }
        if(SUCCEEDED(hr)) { operation="submit"; hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; operation="retire"; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; } }
        owner->uncertain=owner->renderer.poisoned();
        firedodo_native::CloudReadbackStats measuredColor;
        const bool readable=SUCCEEDED(hr) && SUCCEEDED(colors.inspect(measuredColor)) && measuredColor.finite;
        unsigned accepted=0,rejected=0,clipped=0,changed=0,uvImproved=0,uvWorse=0;
        if(readable) for(unsigned p=0;p<wavePoints.size();++p) {
            if(!primitiveBaseline[p].complete) continue;
            const auto& point=wavePoints[p]; firedodo_native::WaterPrimitiveStageSample sample;
            sample.complete=SUCCEEDED(colors.copyRgbaPixel(point.x,point.y,sample.color,true)) &&
                SUCCEEDED(depths.copyR32fPixel(point.x,point.y,sample.depth,true));
            for(unsigned plane=0;plane<5;++plane)
                sample.complete=sample.complete && SUCCEEDED(packets.copy(p,plane,sample.packet[plane]));
            const std::array<float,6> glUV={point.gl[0][0],point.gl[0][1],point.gl[0][2],point.gl[0][3],point.gl[1][0],point.gl[1][1]};
            firedodo_native::WaterPrimitiveStageTrace trace;
            const bool admitted=firedodo_native::makeWaterPrimitiveStageTrace(primitiveStage,primitiveBaseline[p],sample,
                point.glReplayColor,glUV,owner->waveSource.draws(),nativeVertices,point.nativeOwnership,
                primitiveBaseline[p].complete,primitivePassAccepted,trace);
            if(!admitted) { ++rejected;
                LL_WARNS("Firedodo") << "NativeWaterPrimitiveStageGate v1 frame=" << reference.frame
                    << " stage=" << stageIndex << " region=" << point.region << " pixel=" << point.x << ',' << point.y
                    << " readable=" << sample.complete << " accepted=0 failedProbeIsNotAgreement=1"
                    << " originalAdmissionAndOwnershipRequired=1 depthGuard=.05 clippedFallbackMustBeExact=1"
                    << " diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
                continue;
            }
            ++accepted; clipped+=trace.baselineSOClipped; changed+=!trace.unchanged;
            uvImproved+=trace.candidateUVError<trace.baselineUVError; uvWorse+=trace.candidateUVError>trace.baselineUVError;
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterPrimitiveStagePoint v1 frame=" << reference.frame
                << " stage=" << stageIndex << " region=" << point.region << " pixel=" << point.x << ',' << point.y
                << " accepted=1 baselineSOClipped=" << trace.baselineSOClipped << " unchanged=" << trace.unchanged
                << " baselineUVError=" << trace.baselineUVError << " candidateUVError=" << trace.candidateUVError
                << " baselineRGBError=" << trace.baselineRGBError << " candidateRGBError=" << trace.candidateRGBError
                << " nativeReferenceDelta=" << trace.nativeReferenceDelta << " nativeDepthDelta=" << trace.depthDelta
                << " primitivePlusOne=" << sample.packet[1][2] << " drawPlusOne=" << sample.packet[1][3]
                << " baselineSOClassificationOnly=1 insertedGateDecisionUnobserved=1 retainedSameVSPSBytecode=1"
                << " originalRawFreshColorReferenceUVAndOwnershipAdmissionRetained=1 depthGuard=.05"
                << " derivativeAttributionUnclassified=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present"
                << std::setprecision(6) << LL_ENDL;
        }
        if(!readable) rejected=primitiveEligible;
        const bool exactFullColor=readable && measuredColor.hash==primitiveBaselineColor.hash;
        const bool controlAccepted=readable && accepted==primitiveEligible && !rejected &&
            (stageIndex!=0 || exactFullColor);
        LL_INFOS("Firedodo") << "NativeWaterPrimitiveStageSummary v1 frame=" << reference.frame << " stage=" << stageIndex
            << " operation=" << operation << " hr=0x" << std::hex << hr << std::dec
            << " pass=" << readable << " controlAccepted=" << controlAccepted << " exactFullColor=" << exactFullColor
            << " eligible=" << primitiveEligible << " unavailable=" << wavePoints.size()-primitiveEligible
            << " accepted=" << accepted << " rejected=" << rejected << " baselineSOClipped=" << clipped
            << " changed=" << changed << " uvImproved=" << uvImproved << " uvWorse=" << uvWorse
            << " stage0PassThrough=1 stage1WholePrimitiveGate=1 indexedDrawBatchesUnchanged=1"
            << " baselineDepthExactlyGated=1 fullSpecularAndNormalUnobserved=1 stageCostUnmeasured=1"
            << " productionAccepted=0 parityCertified=0 diagnosticOnly=1 no-replacement no-present" << LL_ENDL;
        firedodo_native::WaterFrameStageTrace frameTrace;
        bool frameMeasured=false;
        std::vector<float> candidateColor,candidateDepth;
        if(primitiveFrameBaselineExact && controlAccepted && !owner->submitted && !owner->uncertain) try {
            frameMeasured=SUCCEEDED(colors.copyRgba32f(candidateColor,true)) &&
                SUCCEEDED(depths.copyR32f(candidateDepth,true)) &&
                firedodo_native::makeWaterFrameStageTrace(primitiveStage,reference.color,after.color,
                    originalNativeColor,primitiveOriginalDepth,candidateColor,candidateDepth,owner->width,owner->height,
                    tolerance,primitiveFrameBaselineExact,controlAccepted,frameTrace);
        } catch(const std::bad_alloc&) { frameMeasured=false; }
        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterPrimitiveFrameSummary v1 frame=" << reference.frame
            << " stage=" << stageIndex << " measured=" << frameMeasured << " exactOriginalBaseline=" << primitiveFrameBaselineExact
            << " sparseControlAccepted=" << controlAccepted << " tolerance=" << tolerance
            << " fixedProductionMaskPixels=" << frameTrace.baseline.changedPixels
            << " baselineSamples=" << frameTrace.baseline.raw.samples << " candidateSamples=" << frameTrace.candidate.raw.samples
            << " baselineMismatched=" << frameTrace.baseline.raw.mismatchedPixels << " candidateMismatched=" << frameTrace.candidate.raw.mismatchedPixels
            << " baselineMeanRGBError=" << frameTrace.baseline.raw.meanAbsoluteError << " candidateMeanRGBError=" << frameTrace.candidate.raw.meanAbsoluteError
            << " baselineMaxRGBError=" << frameTrace.baseline.raw.maximumError << " candidateMaxRGBError=" << frameTrace.candidate.raw.maximumError
            << " interiorPixels=" << frameTrace.baseline.interiorPixels
            << " baselineInteriorMismatched=" << frameTrace.baseline.interiorRaw.mismatchedPixels << " candidateInteriorMismatched=" << frameTrace.candidate.interiorRaw.mismatchedPixels
            << " baselineInteriorMean=" << frameTrace.baseline.interiorRaw.meanAbsoluteError << " candidateInteriorMean=" << frameTrace.candidate.interiorRaw.meanAbsoluteError
            << " baselineInteriorMax=" << frameTrace.baseline.interiorRaw.maximumError << " candidateInteriorMax=" << frameTrace.candidate.interiorRaw.maximumError
            << " comparableCoveredPixels=" << frameTrace.comparablePixels << " unavailableCoveredPixels=" << frameTrace.unavailablePixels
            << " improved=" << frameTrace.improvedPixels << " worse=" << frameTrace.worsePixels << " equal=" << frameTrace.equalPixels
            << " regressionLocations=" << frameTrace.regressionLocations
            << " maxRGBErrorIncrease=" << frameTrace.largestRegressions[0].errorIncrease
            << " newMismatches=" << frameTrace.newMismatches << " recoveredMismatches=" << frameTrace.recoveredMismatches
            << " baselineMissing=" << frameTrace.baseline.nativeMissingPixels << " candidateMissing=" << frameTrace.candidate.nativeMissingPixels
            << " coverageAdded=" << frameTrace.coverageAdded << " coverageLost=" << frameTrace.coverageLost
            << " maskCoverageAdded=" << frameTrace.maskCoverageAdded << " maskCoverageLost=" << frameTrace.maskCoverageLost
            << " changedRGBPixels=" << frameTrace.changedRGBPixels << " outsideMaskChangedRGB=" << frameTrace.outsideMaskChangedRGB
            << " exactRGBA=" << frameTrace.exactRGBA << " exactDepth=" << frameTrace.exactDepth
            << " nativeDepthChangedPixels=" << frameTrace.changedDepthPixels << " maxNativeDepthDelta=" << frameTrace.maximumNativeDepthDelta
            << " nativeDepthDeltaOver05=" << frameTrace.depthBoundViolations
            << " fixedBeforeAfterMask=1 missingCoverageRetained=1 bottomRowFirst=1 nativePairDepthNotGLDepthProof=1"
            << " fullSpecularAndNormalUnobserved=1 stageCostUnmeasured=1 productionAccepted=0 parityCertified=0 diagnosticOnly=1"
            << std::setprecision(6) << LL_ENDL;
        if(frameMeasured) {
            // Literal same-frame paired colors/depth, bounded CPU selection
            // from the existing whole-image copies. These locations do not
            // inherit sparse primitive/UV admission from some other pixel.
            const auto logFramePoint=[&](const char* kind,int rank,int region,const firedodo_native::WaterFrameStagePixel& p) {
                if(!p.valid) return;
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterPrimitiveFramePoint v1 frame=" << reference.frame
                    << " stage=" << stageIndex << " kind=" << kind << " rank=" << rank << " region=" << region
                    << " pixel=" << p.x << ',' << p.y << " interior=" << p.interior
                    << " baselineCovered=" << p.baselineCovered << " candidateCovered=" << p.candidateCovered
                    << " baselineRGBError=" << p.baselineError << " candidateRGBError=" << p.candidateError
                    << " maxRGBErrorIncrease=" << p.errorIncrease
                    << " beforeRGBA=" << p.before[0] << ',' << p.before[1] << ',' << p.before[2] << ',' << p.before[3]
                    << " productionRGBA=" << p.production[0] << ',' << p.production[1] << ',' << p.production[2] << ',' << p.production[3]
                    << " originalNativeRGBA=" << p.baseline[0] << ',' << p.baseline[1] << ',' << p.baseline[2] << ',' << p.baseline[3]
                    << " candidateNativeRGBA=" << p.candidate[0] << ',' << p.candidate[1] << ',' << p.candidate[2] << ',' << p.candidate[3]
                    << " candidateMinusOriginalRGB=" << double(p.candidate[0])-p.baseline[0] << ','
                    << double(p.candidate[1])-p.baseline[1] << ',' << double(p.candidate[2])-p.baseline[2]
                    << " baselineNativeDepth=" << p.baselineDepth << " candidateNativeDepth=" << p.candidateDepth
                    << " nativeDepthDelta=" << double(p.candidateDepth)-p.baselineDepth
                    << " pairedFromOriginalFullFrame=1 fixedBeforeAfterMask=1 bothRGBErrorsMaxAbsolute=1 bottomRowFirst=1"
                    << " glAlphaNotCompared=1 ownershipAndUVUnobserved=1 derivativeAttributionUnclassified=1"
                    << " nativePairDepthNotGLDepthProof=1 productionAccepted=0 parityCertified=0 diagnosticOnly=1"
                    << std::setprecision(6) << LL_ENDL;
            };
            logFramePoint("original-maximum",-1,-1,frameTrace.baselineWorst);
            logFramePoint("candidate-maximum",-1,-1,frameTrace.candidateWorst);
            logFramePoint("lost-coverage",-1,-1,frameTrace.worstLostCoverage);
            for(unsigned rank=0;rank<frameTrace.regressionLocations;++rank)
                logFramePoint("largest-regression",int(rank),-1,frameTrace.largestRegressions[rank]);
            for(unsigned r=0;r<frameTrace.baseline.regions.size();++r) {
                const auto& b=frameTrace.baseline.regions[r]; const auto& c=frameTrace.candidate.regions[r];
                const auto& pair=frameTrace.pairedRegions[r];
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterPrimitiveFrameRegion v1 frame=" << reference.frame
                    << " stage=" << stageIndex << " region=" << r << " samples=" << b.raw.samples
                    << " baselineMismatched=" << b.raw.mismatchedPixels << " candidateMismatched=" << c.raw.mismatchedPixels
                    << " baselineMean=" << b.raw.meanAbsoluteError << " candidateMean=" << c.raw.meanAbsoluteError
                    << " baselineMax=" << b.raw.maximumError << " candidateMax=" << c.raw.maximumError
                    << " baselineMissing=" << b.nativeMissingPixels << " candidateMissing=" << c.nativeMissingPixels
                    << " worstValid=" << c.worst.valid << " candidateWorstPixel=" << c.worst.x << ',' << c.worst.y
                    << " candidateWorstInterior=" << c.worst.interior << " candidateWorstMissing=" << c.worst.nativeMissing
                    << " improved=" << pair.improved << " worse=" << pair.worse << " equal=" << pair.equal
                    << " unavailable=" << pair.unavailable << " newMismatches=" << pair.newMismatches
                    << " recoveredMismatches=" << pair.recoveredMismatches
                    << " diagnosticOnly=1" << std::setprecision(6) << LL_ENDL;
                logFramePoint("region-worst-regression",-1,int(r),pair.worstRegression);
            }
            for(unsigned bin=0;bin<frameTrace.baseline.histogram.size();++bin)
                LL_INFOS("Firedodo") << "NativeWaterPrimitiveFrameHistogram v1 frame=" << reference.frame
                    << " stage=" << stageIndex << " bin=" << bin
                    << " baseline=" << frameTrace.baseline.histogram[bin] << " candidate=" << frameTrace.candidate.histogram[bin]
                    << " baselineInterior=" << frameTrace.baseline.interiorHistogram[bin] << " candidateInterior=" << frameTrace.candidate.interiorHistogram[bin]
                    << " originalInclusiveLimits=.002,.01,.05,.1,.25,.5,inf diagnosticOnly=1" << LL_ENDL;
        }
        if(stageIndex==1 && frameMeasured && controlAccepted && !owner->submitted && !owner->uncertain) {
            firedodo_native::WaterNeighborhoodSelection selection;
            const bool selected=firedodo_native::selectWaterNeighborhood(frameTrace,owner->width,owner->height,selection);
            LL_INFOS("Firedodo") << "NativeWaterNeighborhoodSelection v1 frame=" << reference.frame
                << " selected=" << selected << " points=" << selection.count << " omitted=" << selection.omitted
                << " anchor=" << selection.anchorX << ',' << selection.anchorY
                << " lostCoverageAnchor=" << selection.lostCoverageAnchor
                << " boundedTo17=1 sameOwnedCapture=1 nativeOnly=1 diagnosticOnly=1" << LL_ENDL;
            std::array<std::array<firedodo_native::WaterNeighborhoodTrace,17>,2> observations{};
            bool replayAccepted=selected;
            for(unsigned phase=0;phase<2 && replayAccepted;++phase) {
                auto& neighborhoodPackets=owner->primitiveNeighborhoodPackets[phase];
                auto& neighborhoodColor=owner->primitiveNeighborhoodColors[phase];
                auto& neighborhoodDepth=owner->primitiveNeighborhoodDepth[phase];
                const auto replayStage=phase==0?firedodo_native::WaterPrimitiveStage::None:
                    firedodo_native::WaterPrimitiveStage::ViewportGate;
                const auto& expectedColor=phase==0?originalNativeColor:candidateColor;
                const auto& expectedDepth=phase==0?primitiveOriginalDepth:candidateDepth;
                HRESULT replayHr=neighborhoodPackets.create(device,selection.count);
                if(SUCCEEDED(replayHr)) replayHr=owner->renderer.record(owner->waveSource,owner->waveView,
                    false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,replayStage);
                for(unsigned p=0;SUCCEEDED(replayHr) && p<selection.count;++p)
                    for(unsigned plane=0;SUCCEEDED(replayHr) && plane<5;++plane)
                        replayHr=neighborhoodPackets.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                            p,plane,selection.points[p].x,selection.points[p].y);
                if(SUCCEEDED(replayHr)) replayHr=neighborhoodColor.create(device,owner->renderer.output(0),owner->width,owner->height);
                if(SUCCEEDED(replayHr)) replayHr=neighborhoodColor.record(owner->renderer.readbackCommands(),owner->renderer.output(0));
                if(SUCCEEDED(replayHr)) replayHr=neighborhoodDepth.create(device,owner->renderer.depthOutput(),owner->width,owner->height);
                if(SUCCEEDED(replayHr)) replayHr=neighborhoodDepth.record(owner->renderer.readbackCommands(),owner->renderer.depthOutput());
                if(SUCCEEDED(replayHr)) {
                    replayHr=owner->renderer.submit();
                    if(SUCCEEDED(replayHr)) { owner->submitted=true; replayHr=owner->renderer.wait(30000);
                        if(SUCCEEDED(replayHr)) owner->submitted=false; }
                }
                owner->uncertain=owner->renderer.poisoned();
                bool exactReplayColor=false,exactReplayDepth=false;
                if(SUCCEEDED(replayHr) && !owner->submitted && !owner->uncertain) try {
                    std::vector<float> replayColor,replayDepth;
                    exactReplayColor=SUCCEEDED(neighborhoodColor.copyRgba32f(replayColor,true)) &&
                        firedodo_native::waterFrameBitsEqual(expectedColor,replayColor);
                    exactReplayDepth=SUCCEEDED(neighborhoodDepth.copyR32f(replayDepth,true)) &&
                        firedodo_native::waterFrameBitsEqual(expectedDepth,replayDepth);
                } catch(const std::bad_alloc&) { exactReplayColor=exactReplayDepth=false; }
                replayAccepted=SUCCEEDED(replayHr) && !owner->submitted && !owner->uncertain && exactReplayColor && exactReplayDepth;
                LL_INFOS("Firedodo") << "NativeWaterNeighborhoodReplay v1 frame=" << reference.frame
                    << " phase=" << phase << " hr=0x" << std::hex << replayHr << std::dec
                    << " exactInitialFullRGBA=" << exactReplayColor << " exactInitialFullDepth=" << exactReplayDepth
                    << " retired=" << (!owner->submitted && !owner->uncertain) << " accepted=" << replayAccepted
                    << " fullBitComparison=1 unavailableIsNotAgreement=1 nativeOnly=1 parityCertified=0 diagnosticOnly=1" << LL_ENDL;
                if(!replayAccepted) break;
                unsigned observed=0,missing=0,unavailable=0;
                for(unsigned p=0;p<selection.count;++p) {
                    const auto& point=selection.points[p]; const auto index=std::size_t(point.y)*owner->width+point.x;
                    firedodo_native::WaterPrimitiveStageSample sample;
                    sample.complete=SUCCEEDED(neighborhoodColor.copyRgbaPixel(point.x,point.y,sample.color,true)) &&
                        SUCCEEDED(neighborhoodDepth.copyR32fPixel(point.x,point.y,sample.depth,true));
                    for(unsigned plane=0;plane<5;++plane)
                        sample.complete=sample.complete && SUCCEEDED(neighborhoodPackets.copy(p,plane,sample.packet[plane]));
                    std::array<float,4> pairedColor{};
                    for(unsigned c=0;c<4;++c) pairedColor[c]=expectedColor[index*4+c];
                    auto& observation=observations[phase][p];
                    const bool valid=firedodo_native::makeWaterNeighborhoodTrace(sample,pairedColor,expectedDepth[index],
                        owner->waveSource.draws(),nativeVertices,replayAccepted,observation);
                    observed+=valid; missing+=valid && !observation.covered; unavailable+=!valid;
                    LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNeighborhoodPoint v1 frame=" << reference.frame
                        << " phase=" << phase << " point=" << p << " roles=" << point.roles << " pixel=" << point.x << ',' << point.y
                        << " observed=" << valid << " covered=" << observation.covered << " ownerAvailable=" << observation.ownership.complete
                        << " primitive=" << observation.ownership.primitive << " draw=" << observation.ownership.draw
                        << " localPrimitive=" << observation.ownership.localPrimitive << " originalSOClipped=" << observation.originalSOClipped
                        << " rgba=" << sample.color[0] << ',' << sample.color[1] << ',' << sample.color[2] << ',' << sample.color[3]
                        << " depth=" << sample.depth << " sameInitialPixelRequired=1 clearIsAbsenceNotOwnerZero=1"
                        << " noBorrowedGLAdmission=1 originalSOClassificationOnly=1 insertedGateDecisionUnobserved=1"
                        << " productionAccepted=0 parityCertified=0 diagnosticOnly=1" << std::setprecision(6) << LL_ENDL;
                    if(!valid || !observation.covered) continue;
                    for(unsigned plane=0;plane<5;++plane) {
                        const auto& row=sample.packet[plane];
                        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNeighborhoodPacket v1 frame=" << reference.frame
                            << " phase=" << phase << " point=" << p << " plane=" << plane
                            << " values=" << row[0] << ',' << row[1] << ',' << row[2] << ',' << row[3]
                            << " nativeOnly=1 diagnosticOnly=1" << std::setprecision(6) << LL_ENDL;
                    }
                    for(unsigned corner=0;corner<3;++corner) {
                        const auto emitted=observation.ownership.primitive*3+corner;
                        const auto& clip=observation.originalSOClip[corner];
                        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterNeighborhoodTriangle v1 frame=" << reference.frame
                            << " phase=" << phase << " point=" << p << " primitive=" << observation.ownership.primitive
                            << " draw=" << observation.ownership.draw << " corner=" << corner
                            << " sourceIndex=" << owner->waveSource.indices()[emitted]
                            << " originalSOClip=" << clip[0] << ',' << clip[1] << ',' << clip[2] << ',' << clip[3]
                            << " originalSOOnly=1 insertedGateDecisionUnobserved=1 diagnosticOnly=1" << std::setprecision(6) << LL_ENDL;
                    }
                }
                LL_INFOS("Firedodo") << "NativeWaterNeighborhoodSummary v1 frame=" << reference.frame << " phase=" << phase
                    << " selected=" << selection.count << " observed=" << observed << " missing=" << missing << " unavailable=" << unavailable
                    << " missingNotAgreement=1 nativeOnly=1 diagnosticOnly=1" << LL_ENDL;
            }
            if(replayAccepted) for(unsigned p=0;p<selection.count;++p) {
                const auto& b=observations[0][p]; const auto& c=observations[1][p];
                const bool pair=b.complete && c.complete,owners=b.ownership.complete && c.ownership.complete;
                const bool ownerChanged=owners && (b.ownership.primitive!=c.ownership.primitive || b.ownership.draw!=c.ownership.draw);
                LL_INFOS("Firedodo") << "NativeWaterNeighborhoodPair v1 frame=" << reference.frame << " point=" << p
                    << " pixel=" << selection.points[p].x << ',' << selection.points[p].y << " observed=" << pair
                    << " lostCoverage=" << (pair && b.covered && !c.covered) << " addedCoverage=" << (pair && !b.covered && c.covered)
                    << " bothOwners=" << owners << " ownerChanged=" << ownerChanged
                    << " derivativeCauseUnclassified=1 productionAccepted=0 parityCertified=0 diagnosticOnly=1" << LL_ENDL;
            }
        }
        // Failed full pass-through is not permission to test a correction.
        // Gate-stage error/coverage regressions remain published measurements,
        // never a production acceptance decision.
        primitivePassAccepted=controlAccepted && frameMeasured && !owner->submitted && !owner->uncertain;
    }
    // UV-only control uses the real retained optics/resources, not reconstructed
    // inputs from log text. No normal frame, GL draw, replacement or present.
    // Original VS is retained; PS interface is extended/recompiled around the
    // retained body. This is NOT the identical-VS/PS position companion above.
    bool uvControlsAccepted=primitiveFrameBaselineExact && !owner->submitted && !owner->uncertain;
    std::vector<float> uvBaselineOwners;
    if(uvControlsAccepted) {
        // Prior observers have retired. Free their extra full-image buffers
        // before allocating this sequential set; never discard in-flight owners.
        for(auto& copy:owner->primitiveStageColors) copy={};
        for(auto& copy:owner->primitiveStageDepth) copy={};
        for(auto& copy:owner->primitiveNeighborhoodColors) copy={};
        for(auto& copy:owner->primitiveNeighborhoodDepth) copy={};
    }
    firedodo_native::WaterFrameStageTrace uvMeasuredFrame;
    for(unsigned phase=0;phase<3 && uvControlsAccepted;++phase) {
        const auto uvStage=phase==0?firedodo_native::WaterUvStage::None:
            phase==1?firedodo_native::WaterUvStage::PassThrough:firedodo_native::WaterUvStage::Correction;
        auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
        const char* operation="allocate-retired-UV-packets";
        owner->uvStagePackets={};
        HRESULT hr=owner->uvStagePackets.create(device,unsigned(wavePoints.size()));
        if(SUCCEEDED(hr)) { operation="record-private-UV-replay";
            hr=owner->renderer.record(owner->waveSource,owner->waveView,
                false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                firedodo_native::WaterPrimitiveStage::None,uvStage); }
        for(unsigned plane=0;SUCCEEDED(hr) && plane<5;++plane) {
            auto* resource=plane<3?owner->renderer.output(plane):
                plane==3?owner->renderer.termOutput(1):owner->renderer.depthOutput();
            hr=owner->uvStageReadbacks[plane].create(device,resource,owner->width,owner->height);
            if(SUCCEEDED(hr)) hr=owner->uvStageReadbacks[plane].record(owner->renderer.readbackCommands(),resource);
        }
        for(unsigned p=0;SUCCEEDED(hr) && p<wavePoints.size();++p) if(primitiveBaseline[p].complete)
            for(unsigned plane=0;SUCCEEDED(hr) && plane<5;++plane)
                hr=owner->uvStagePackets.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                    p,plane,wavePoints[p].x,wavePoints[p].y);
        if(SUCCEEDED(hr)) { operation="submit"; hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; operation="retire"; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; } }
        owner->uncertain=owner->renderer.poisoned();
        const bool retired=SUCCEEDED(hr) && !owner->submitted && !owner->uncertain;
        bool readable=false,ownerExact=false,depthExact=false,colorExact=false,sparseExact=true;
        bool specularExact=false,normalExact=false,fallbackExact=false,ownersValid=false;
        std::uint64_t ownerChanges=0,covered=0,clippedFallback=0,unclassified=0;
        std::array<std::uint64_t,3> changedMain{};
        std::array<double,3> maximumMain{};
        unsigned sparseObserved=0,sparseChangedUV=0,sparseClipped=0,sparseRejected=0;
        firedodo_native::WaterFrameStageTrace trace;
        std::vector<float> color,depth,owners;
        if(retired) try {
            readable=SUCCEEDED(owner->uvStageReadbacks[0].copyRgba32f(color,true)) &&
                SUCCEEDED(owner->uvStageReadbacks[4].copyR32f(depth,true)) &&
                SUCCEEDED(owner->uvStageReadbacks[3].copyRgba32f(owners,true)) &&
                color.size()==originalNativeColor.size() && depth.size()==primitiveOriginalDepth.size() &&
                owners.size()==color.size();
            if(readable) {
                colorExact=firedodo_native::waterFrameBitsEqual(color,originalNativeColor);
                depthExact=firedodo_native::waterFrameBitsEqual(depth,primitiveOriginalDepth);
                if(phase==0) uvBaselineOwners=owners;
                if(uvBaselineOwners.size()!=owners.size()) readable=false;
            }
            if(readable) {
                fallbackExact=true;
                firedodo_native::WaterUvOwnerTrace ownerTrace;
                ownersValid=firedodo_native::makeWaterUvOwnerTrace(uvBaselineOwners,owners,
                    owner->waveSource.draws(),nativeVertices,owner->width,owner->height,retired,ownerTrace);
                ownerExact=ownersValid && ownerTrace.exact;
                ownerChanges=ownerTrace.changedPixels; covered=ownerTrace.covered;
                clippedFallback=ownerTrace.clippedPixels;
                unclassified=ownersValid?0:depth.size();
                const auto& fallback=ownerTrace.originalSOFallback;
                readable=readable && ownersValid;
                if(readable) for(std::size_t p=0;p<depth.size();++p)
                    if(uvBaselineOwners[p*4+2]==0 && primitiveOriginalDepth[p]!=1) {
                        ownersValid=false; ownerExact=false; readable=false; break;
                    }
                for(unsigned plane=0;plane<3 && readable;++plane) {
                    std::vector<float> original,measured;
                    const std::vector<float>* b=&originalNativeColor,*c=&color;
                    if(plane) {
                        readable=SUCCEEDED(owner->readbacks[plane].copyRgba32f(original,true)) &&
                            SUCCEEDED(owner->uvStageReadbacks[plane].copyRgba32f(measured,true)) &&
                            original.size()==color.size() && measured.size()==color.size();
                        b=&original; c=&measured;
                    }
                    if(!readable) break;
                    const bool exact=firedodo_native::waterFrameBitsEqual(*b,*c);
                    if(plane==1) specularExact=exact;
                    if(plane==2) normalExact=exact;
                    for(std::size_t p=0;p<depth.size();++p) {
                        const auto at=p*4;
                        bool changed=false;
                        for(unsigned channel=0;channel<4;++channel) {
                            const auto i=at+channel;
                            readable=readable && std::isfinite((*b)[i]) && std::isfinite((*c)[i]);
                            changed=changed || std::memcmp(&(*b)[i],&(*c)[i],sizeof(float))!=0;
                            maximumMain[plane]=std::max(maximumMain[plane],std::abs(double((*c)[i])-(*b)[i]));
                        }
                        changedMain[plane]+=changed;
                        if(fallback[p] && changed) fallbackExact=false;
                    }
                }
                for(unsigned p=0;p<wavePoints.size();++p) if(primitiveBaseline[p].complete) {
                    firedodo_native::WaterInterpolationPacket packet{};
                    bool complete=true;
                    for(unsigned plane=0;plane<5;++plane)
                        complete=complete && SUCCEEDED(owner->uvStagePackets.copy(p,plane,packet[plane]));
                    for(const auto& row:packet) for(float value:row) complete=complete && std::isfinite(value);
                    if(!complete) { ++sparseRejected; sparseExact=false; continue; }
                    ++sparseObserved;
                    const bool equal=std::memcmp(packet.data(),primitiveBaseline[p].packet.data(),sizeof(packet))==0;
                    sparseExact=sparseExact && equal;
                    bool uvChanged=false;
                    for(unsigned c=0;c<6;++c) {
                        const unsigned row=c<4?0u:1u,channel=c<4?c:c-4;
                        uvChanged=uvChanged || packet[row][channel]!=primitiveBaseline[p].packet[row][channel];
                    }
                    sparseChangedUV+=uvChanged;
                    const auto& point=wavePoints[p];
                    bool clipped=false;
                    if(point.nativeOwnership.complete && nativeVertices.size()/3>point.nativeOwnership.primitive) {
                        for(unsigned v=0;v<3;++v) {
                            const auto& clip=nativeVertices[point.nativeOwnership.primitive*3+v].clip;
                            clipped=clipped || !(clip[3]>0 && std::abs(clip[0])<clip[3] &&
                                std::abs(clip[1])<clip[3] && clip[2]>0 && clip[2]<clip[3]);
                        }
                    }
                    if(clipped) { ++sparseClipped; fallbackExact=fallbackExact && equal; }
                    // No non-wave reference/linear varying may change in UV-only replay.
                    for(unsigned row=2;row<5;++row)
                        if(std::memcmp(packet[row].data(),primitiveBaseline[p].packet[row].data(),4*sizeof(float))!=0)
                            ++sparseRejected;
                    if(std::memcmp(&packet[1][2],&primitiveBaseline[p].packet[1][2],2*sizeof(float))!=0)
                        ++sparseRejected;
                }
            }
        } catch(const std::bad_alloc&) { readable=false; }
        const bool invariants=readable && ownerExact && depthExact && fallbackExact && !sparseRejected &&
            sparseObserved==primitiveEligible && sparseObserved>0;
        const bool controlAccepted=invariants && (phase==2 || (colorExact && specularExact && normalExact && sparseExact));
        bool measured=false;
        if(controlAccepted) try {
            measured=firedodo_native::makeWaterFramePairTrace(phase!=2,reference.color,after.color,
                originalNativeColor,primitiveOriginalDepth,color,depth,owner->width,owner->height,tolerance,
                primitiveFrameBaselineExact,uvControlsAccepted,trace);
        } catch(const std::bad_alloc&) { measured=false; }
        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterUvFrame v1 frame=" << reference.frame
            << " phase=" << phase << " operation=" << operation << " hr=0x" << std::hex << hr << std::dec
            << " retired=" << retired << " readable=" << readable << " controlAccepted=" << controlAccepted
            << " measured=" << measured << " fullOwnerExact=" << ownerExact << " ownerChanges=" << ownerChanges
            << " ownersValid=" << ownersValid << " fullD32Exact=" << depthExact
            << " originalColorExact=" << colorExact << " originalSpecularExact=" << specularExact
            << " originalNormalExact=" << normalExact << " covered=" << covered
            << " originalSOClippedPixels=" << clippedFallback << " unclassified=" << unclassified
            << " originalSOFallbackExact=" << fallbackExact << " sparseObserved=" << sparseObserved
            << " sparseAllFiveExact=" << sparseExact << " sparseChangedUV=" << sparseChangedUV
            << " sparseClipped=" << sparseClipped << " sparseRejected=" << sparseRejected
            << " changedMainPixels=" << changedMain[0] << ',' << changedMain[1] << ',' << changedMain[2]
            << " maxMainDelta=" << maximumMain[0] << ',' << maximumMain[1] << ',' << maximumMain[2]
            << " maskPixels=" << trace.baseline.changedPixels << " baselineMismatched=" << trace.baseline.raw.mismatchedPixels
            << " candidateMismatched=" << trace.candidate.raw.mismatchedPixels
            << " baselineMean=" << trace.baseline.raw.meanAbsoluteError << " candidateMean=" << trace.candidate.raw.meanAbsoluteError
            << " baselineMax=" << trace.baseline.raw.maximumError << " candidateMax=" << trace.candidate.raw.maximumError
            << " improved=" << trace.improvedPixels << " worse=" << trace.worsePixels << " equal=" << trace.equalPixels
            << " newMismatches=" << trace.newMismatches << " recoveredMismatches=" << trace.recoveredMismatches
            << " coverageAdded=" << trace.coverageAdded << " coverageLost=" << trace.coverageLost
            << " phase0FreshOriginalInterpolation=1 phase1InactiveUV=1 phase2UVOnlyCorrection=1"
            << " retainedActualVS=1 PSBodyRetainedNotSameBytecode=1 indexedBatchesUnchanged=1"
            << " fullOwnersAnchoredToFreshInterpolation=1 originalSOClassificationOnly=1 insertedGateUnobserved=1"
            << " sameOwnedLiveOpticsInputs=1 fixedProductionRGBMask=1 nativeDepthNotFullGLProof=1"
            << " sparseUVNotFullModelCertification=1 stageCostUnmeasured=1 productionAccepted=0 parityCertified=0"
            << " diagnosticOnly=1 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
        if(measured) for(unsigned rank=0;rank<trace.regressionLocations;++rank) {
            const auto& point=trace.largestRegressions[rank];
            const auto at=(std::size_t(point.y)*owner->width+point.x)*4;
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterUvFramePoint v1 frame=" << reference.frame
                << " phase=" << phase << " rank=" << rank << " pixel=" << point.x << ',' << point.y
                << " interior=" << point.interior << " baselineRGBError=" << point.baselineError
                << " candidateRGBError=" << point.candidateError << " increase=" << point.errorIncrease
                << " originalPrimitivePlusOne=" << uvBaselineOwners[at+2] << " originalDrawPlusOne=" << uvBaselineOwners[at+3]
                << " candidatePrimitivePlusOne=" << owners[at+2] << " candidateDrawPlusOne=" << owners[at+3]
                << " productionRGB=" << point.production[0] << ',' << point.production[1] << ',' << point.production[2]
                << " originalNativeRGB=" << point.baseline[0] << ',' << point.baseline[1] << ',' << point.baseline[2]
                << " candidateNativeRGB=" << point.candidate[0] << ',' << point.candidate[1] << ',' << point.candidate[2]
                << " originalD32=" << point.baselineDepth << " candidateD32=" << point.candidateDepth
                << " fixedRGBMask=1 bottomRowFirst=1 nativePairDepthNotGLProof=1 diagnosticOnly=1 parityCertified=0"
                << std::setprecision(6) << LL_ENDL;
        }
        uvControlsAccepted=controlAccepted && measured;
        if(phase==2 && uvControlsAccepted) uvMeasuredFrame=trace;
    }
    // Observe the SAME worst covered RGB regressions AND current residual
    // maximum, not unrelated prior sparse probes. Extra exports can perturb compilation: reject ALL paired
    // optics evidence unless each replay retains its whole main MRTs and D32.
    firedodo_native::WaterUvOpticsLocations uvOpticsLocations;
    std::array<std::array<firedodo_native::WaterUvOpticsSample,9>,2> uvOpticsSamples{};
    bool uvOpticsControls=uvMeasuredFrame.regressionLocations>0 &&
        firedodo_native::makeWaterUvOpticsLocations(uvMeasuredFrame,owner->width,owner->height,
            uvControlsAccepted,uvOpticsLocations);
    unsigned uvOpticsReplays=0,uvOpticsAccepted=0;
    for(unsigned observation=1;observation<4 && uvOpticsControls;++observation)
        for(unsigned mode=0;mode<2 && uvOpticsControls;++mode) {
            auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
            owner->uvOpticsPackets={};
            for(auto& readback:owner->uvOpticsReadbacks) readback={};
            const char* operation="allocate-retired-UV-optics-packets";
            HRESULT hr=owner->uvOpticsPackets.create(device,uvOpticsLocations.count);
            if(SUCCEEDED(hr)) { operation="record-private-UV-optics";
                hr=owner->renderer.record(owner->waveSource,owner->waveView,
                    false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                    firedodo_native::WaterPrimitiveStage::None,
                    mode?firedodo_native::WaterUvStage::Correction:firedodo_native::WaterUvStage::PassThrough,
                    static_cast<firedodo_native::WaterUvObservation>(observation)); }
            for(unsigned plane=0;SUCCEEDED(hr) && plane<4;++plane) {
                auto* resource=plane<3?owner->renderer.output(plane):owner->renderer.depthOutput();
                hr=owner->uvOpticsReadbacks[plane].create(device,resource,owner->width,owner->height);
                if(SUCCEEDED(hr)) hr=owner->uvOpticsReadbacks[plane].record(owner->renderer.readbackCommands(),resource);
            }
            if(SUCCEEDED(hr) && observation==3) {
                auto* resource=owner->renderer.termOutput(3);
                hr=owner->uvGuardFrameFactors[mode].create(device,resource,owner->width,owner->height);
                if(SUCCEEDED(hr)) hr=owner->uvGuardFrameFactors[mode].record(owner->renderer.readbackCommands(),resource);
            }
            for(unsigned rank=0;SUCCEEDED(hr) && rank<uvOpticsLocations.count;++rank)
                for(unsigned plane=0;SUCCEEDED(hr) && plane<5;++plane) {
                    const auto& point=uvOpticsLocations.points[rank];
                    hr=owner->uvOpticsPackets.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                        rank,plane,point.x,point.y);
                }
            if(SUCCEEDED(hr)) { operation="submit"; hr=owner->renderer.submit();
                if(SUCCEEDED(hr)) { owner->submitted=true; operation="retire"; hr=owner->renderer.wait(30000);
                    if(SUCCEEDED(hr)) owner->submitted=false; } }
            owner->uncertain=owner->renderer.poisoned();
            const bool retired=SUCCEEDED(hr) && !owner->submitted && !owner->uncertain;
            bool readable=retired,depthExact=false;
            std::array<bool,3> mainExact{};
            if(retired) {
                for(unsigned plane=0;plane<3 && readable;++plane) {
                    const auto& baseline=mode?owner->uvStageReadbacks[plane]:owner->readbacks[plane];
                    bool exact=false;
                    readable=SUCCEEDED(baseline.comparePixelBits(owner->uvOpticsReadbacks[plane],retired,exact));
                    mainExact[plane]=readable && exact;
                }
                // UV phase2 whole depth is already exact against original D32.
                readable=readable && SUCCEEDED(owner->uvStageReadbacks[4].comparePixelBits(
                    owner->uvOpticsReadbacks[3],retired,depthExact));
                // Main/whole-depth checks must pass BEFORE private packet use.
                readable=readable && mainExact[0] && mainExact[1] && mainExact[2] && depthExact;
                for(unsigned rank=0;rank<uvOpticsLocations.count && readable;++rank) {
                    auto& sample=uvOpticsSamples[mode][rank];
                    auto& packet=observation==1?sample.waves:observation==2?sample.sampling:sample.refraction;
                    for(unsigned plane=0;plane<5;++plane)
                        readable=readable && SUCCEEDED(owner->uvOpticsPackets.copy(rank,plane,packet[plane]));
                    for(const auto& row:packet) for(float value:row) readable=readable && std::isfinite(value);
                    readable=readable && (observation==1?firedodo_native::validWaterWavePacket(packet):
                        observation==2?firedodo_native::validWaterSamplingPacket(packet):
                        firedodo_native::validWaterRefractionPacket(packet));
                }
            }
            uvOpticsControls=readable;
            ++uvOpticsReplays;
            LL_INFOS("Firedodo") << "NativeWaterUvOpticsReplay v1 frame=" << reference.frame
                << " observation=" << observation << " mode=" << mode << " operation=" << operation
                << " hr=0x" << std::hex << hr << std::dec << " retired=" << retired << " readable=" << readable
                << " mainExact=" << mainExact[0] << ',' << mainExact[1] << ',' << mainExact[2]
                << " fullD32Exact=" << depthExact << " points=" << uvOpticsLocations.count
                << " controlAccepted=" << uvOpticsControls << " mode0Original mode1UVCorrection"
                << " wholeMainAgainstOwnInterpolation=1 noOriginalPSBytecodeClaim=1 diagnosticOnly=1"
                << " productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
        }
    if(uvOpticsControls && uvOpticsReplays==6)
        for(unsigned rank=0;rank<uvOpticsLocations.count;++rank) {
            const auto& point=uvOpticsLocations.points[rank];
            const auto& original=uvOpticsSamples[0][rank];
            const auto& candidate=uvOpticsSamples[1][rank];
            firedodo_native::WaterUvOpticsTrace trace;
            const bool accepted=firedodo_native::makeWaterUvOpticsTrace(original,candidate,
                owner->width,owner->height,true,trace);
            uvOpticsAccepted+=accepted;
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterUvOpticsPoint v1 frame=" << reference.frame
                << " rank=" << rank << " pixel=" << point.x << ',' << point.y << " accepted=" << accepted
                << " priorRegression=" << (rank<uvOpticsLocations.regressions)
                << " residualMaximum=" << (rank==uvOpticsLocations.residualIndex)
                << " interior=" << point.interior << " baselineRGBError=" << point.baselineError
                << " candidateRGBError=" << point.candidateError << " referenceExact=" << trace.referenceExact
                << " waterZExact=" << trace.waterZExact << " weightedNormalDelta=" << trace.weightedNormalDelta[0]
                << ',' << trace.weightedNormalDelta[1] << ',' << trace.weightedNormalDelta[2]
                << " warpTexelDelta=" << trace.warpTexelDelta[0] << ',' << trace.warpTexelDelta[1]
                << " finalTexelDelta=" << trace.finalTexelDelta[0] << ',' << trace.finalTexelDelta[1]
                << " guardChanged=" << trace.refractionDelta.guardMismatch
                << " allSixRetiredMainControlsExact=1 normal0QueryNotMipOracle=1 noGLAdmission=1"
                << " causalAttributionUnproven=1 diagnosticOnly=1 parityCertified=0"
                << std::setprecision(6) << LL_ENDL;
            if(!accepted) continue;
            for(unsigned observation=1;observation<4;++observation) for(unsigned plane=0;plane<5;++plane) {
                const auto& b=observation==1?original.waves:observation==2?original.sampling:original.refraction;
                const auto& c=observation==1?candidate.waves:observation==2?candidate.sampling:candidate.refraction;
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterUvOpticsPacket v1 frame=" << reference.frame
                    << " rank=" << rank << " pixel=" << point.x << ',' << point.y
                    << " priorRegression=" << (rank<uvOpticsLocations.regressions)
                    << " residualMaximum=" << (rank==uvOpticsLocations.residualIndex)
                    << " observation=" << observation << " plane=" << plane
                    << " original=" << b[plane][0] << ',' << b[plane][1] << ',' << b[plane][2] << ',' << b[plane][3]
                    << " candidate=" << c[plane][0] << ',' << c[plane][1] << ',' << c[plane][2] << ',' << c[plane][3]
                    << " observation1Waves2Sampling3Refraction=1 bottomRowFirst=1 diagnosticOnly=1 parityCertified=0"
                    << std::setprecision(6) << LL_ENDL;
            }
        }
    LL_INFOS("Firedodo") << "NativeWaterUvOpticsSummary v1 frame=" << reference.frame
        << " uvControlsAccepted=" << uvControlsAccepted << " regressionPoints=" << uvMeasuredFrame.regressionLocations
        << " opticsPoints=" << uvOpticsLocations.count << " residualIndex=" << uvOpticsLocations.residualIndex
        << " residualMaximumAdded=" << (uvOpticsLocations.count>uvOpticsLocations.regressions)
        << " replays=" << uvOpticsReplays << " allSixControlsExact=" << (uvOpticsControls && uvOpticsReplays==6)
        << " accepted=" << uvOpticsAccepted << " sameOwnedInputs=1 queryNotFullFootprint=1 noGLAdmission=1"
        << " causalAttributionUnproven=1 stageCostUnmeasured=1 productionAccepted=0 parityCertified=0"
        << " diagnosticOnly=1 no-replacement no-present" << LL_ENDL;
    // Bounded counterfactual: retain the UV-corrected optics and substitute
    // only ORIGINAL warped scene Z in the guard at up to two guard-flip pixels.
    // No hard-coded coordinates, epsilon/filter changes, or production route.
    bool uvGuardControls=uvOpticsControls && uvOpticsReplays==6 &&
        uvOpticsAccepted==uvOpticsLocations.count;
    unsigned uvGuardSelected=0,uvGuardAccepted=0;
    for(unsigned rank=0;rank<uvMeasuredFrame.regressionLocations && uvGuardControls && uvGuardSelected<2;++rank) {
        const auto& original=uvOpticsSamples[0][rank].refraction;
        const auto& candidate=uvOpticsSamples[1][rank].refraction;
        if(original[3][3]==candidate[3][3] || original[3][0]!=candidate[3][0] ||
           original[0][0]!=candidate[0][0] || original[0][1]!=candidate[0][1]) continue;
        ++uvGuardSelected;
        const auto& point=uvMeasuredFrame.largestRegressions[rank];
        for(unsigned mode=0;mode<2 && uvGuardControls;++mode) {
            auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
            owner->uvOpticsPackets={};
            for(auto& readback:owner->uvOpticsReadbacks) readback={};
            const firedodo_native::WaterUvGuardControl control{point.x,point.y,original[2][3],mode!=0};
            const char* operation="allocate-UV-guard-packet";
            HRESULT hr=owner->uvOpticsPackets.create(device,1);
            if(SUCCEEDED(hr)) { operation="record-UV-guard-control";
                hr=owner->renderer.record(owner->waveSource,owner->waveView,
                    false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                    firedodo_native::WaterPrimitiveStage::None,firedodo_native::WaterUvStage::Correction,
                    firedodo_native::WaterUvObservation::GuardRefraction,&control); }
            for(unsigned plane=0;SUCCEEDED(hr) && plane<4;++plane) {
                auto* resource=plane<3?owner->renderer.output(plane):owner->renderer.depthOutput();
                hr=owner->uvOpticsReadbacks[plane].create(device,resource,owner->width,owner->height);
                if(SUCCEEDED(hr)) hr=owner->uvOpticsReadbacks[plane].record(owner->renderer.readbackCommands(),resource);
            }
            for(unsigned plane=0;SUCCEEDED(hr) && plane<5;++plane)
                hr=owner->uvOpticsPackets.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                    0,plane,point.x,point.y);
            if(SUCCEEDED(hr)) { operation="submit"; hr=owner->renderer.submit();
                if(SUCCEEDED(hr)) { owner->submitted=true; operation="retire"; hr=owner->renderer.wait(30000);
                    if(SUCCEEDED(hr)) owner->submitted=false; } }
            owner->uncertain=owner->renderer.poisoned();
            const bool retired=SUCCEEDED(hr) && !owner->submitted && !owner->uncertain;
            bool readable=retired,depthExact=false,normalExact=false,inputsExact=false,packetExact=false;
            std::array<bool,3> outsideExact{},wholeExact{};
            firedodo_native::WaterRefractionPacket packet{};
            std::array<float,4> rgb{};
            if(retired) {
                for(unsigned plane=0;plane<3 && readable;++plane) {
                    readable=SUCCEEDED(owner->uvStageReadbacks[plane].comparePixelBits(
                        owner->uvOpticsReadbacks[plane],true,wholeExact[plane])) &&
                        SUCCEEDED(owner->uvStageReadbacks[plane].comparePixelBitsOutsidePoint(
                            owner->uvOpticsReadbacks[plane],true,point.x,point.y,outsideExact[plane]));
                }
                normalExact=wholeExact[2];
                readable=readable && SUCCEEDED(owner->uvStageReadbacks[4].comparePixelBits(
                    owner->uvOpticsReadbacks[3],true,depthExact)) && normalExact && depthExact &&
                    outsideExact[0] && outsideExact[1] && outsideExact[2] &&
                    (mode || (wholeExact[0] && wholeExact[1]));
                for(unsigned plane=0;plane<5 && readable;++plane)
                    readable=SUCCEEDED(owner->uvOpticsPackets.copy(0,plane,packet[plane]));
                if(readable) {
                    inputsExact=firedodo_native::waterUvGuardInputsExact(candidate,packet,control.warpedSceneZ,control.active);
                    packetExact=std::memcmp(packet.data(),candidate.data(),sizeof(packet))==0;
                    readable=inputsExact && (mode?packet[3][3]==original[3][3]:packetExact) &&
                        SUCCEEDED(owner->uvOpticsReadbacks[0].copyRgbaPixel(point.x,point.y,rgb,true));
                    for(float value:rgb) readable=readable && std::isfinite(value);
                }
            }
            double error=0;
            if(readable) for(unsigned c=0;c<3;++c)
                error=std::max(error,std::abs(double(rgb[c])-point.production[c]));
            uvGuardControls=readable;
            if(mode && readable) ++uvGuardAccepted;
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterUvGuardReplay v1 frame=" << reference.frame
                << " rank=" << rank << " pixel=" << point.x << ',' << point.y << " active=" << mode
                << " operation=" << operation << " hr=0x" << std::hex << hr << std::dec
                << " retired=" << retired << " controlAccepted=" << readable
                << " outsideMainExact=" << outsideExact[0] << ',' << outsideExact[1] << ',' << outsideExact[2]
                << " wholeMainExact=" << wholeExact[0] << ',' << wholeExact[1] << ',' << wholeExact[2]
                << " fullD32Exact=" << depthExact << " fullNormalExact=" << normalExact
                << " preGuardInputsExact=" << inputsExact << " inactivePacketExact=" << packetExact
                << " literalOriginalWarpZ=" << control.warpedSceneZ << " actualUVWarpZ=" << packet[2][3]
                << " originalGuard=" << original[3][3] << " UVGuard=" << candidate[3][3]
                << " controlledGuard=" << packet[3][3] << " originalRGBError=" << point.baselineError
                << " UVRGBError=" << point.candidateError << " controlledRGBError=" << error
                << " controlledRGB=" << rgb[0] << ',' << rgb[1] << ',' << rgb[2]
                << " sameUVCorrectedInputs=1 actualDepthExportRetained=1 onePixelDecisionOnly=1"
                << " unavailableIsNotAgreement=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present"
                << std::setprecision(6) << LL_ENDL;
            if(readable) for(unsigned plane=0;plane<5;++plane)
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterUvGuardPacket v1 frame=" << reference.frame
                    << " rank=" << rank << " active=" << mode << " plane=" << plane
                    << " value=" << packet[plane][0] << ',' << packet[plane][1] << ',' << packet[plane][2] << ',' << packet[plane][3]
                    << " bottomRowFirst=1 diagnosticOnly=1" << std::setprecision(6) << LL_ENDL;
        }
    }
    LL_INFOS("Firedodo") << "NativeWaterUvGuardSummary v1 frame=" << reference.frame
        << " selected=" << uvGuardSelected << " accepted=" << uvGuardAccepted
        << " allControlsExact=" << (uvGuardControls && uvGuardSelected>0 && uvGuardAccepted==uvGuardSelected)
        << " maximumPoints=2 guardFlipRegressionsOnly=1 notGlobalFix=1 stageCostUnmeasured=1"
        << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
    // Literal depth sampling/Load evidence at the SAME two admitted guard-flip
    // pixels. Reuse the tiny 3x17 depth probe and already owned t3/s5 inputs.
    // No main MRT, reconstruction, normal, sampler or production shader change.
    bool uvDepthControls=uvGuardControls && uvGuardSelected>0 && uvGuardAccepted==uvGuardSelected &&
        owner->sceneSampling.captured && owner->sceneSampling.samplers[1].filter==firedodo_native::WaterSceneFilter::Point &&
        owner->sceneDepthControl.size()==std::size_t(owner->width)*owner->height;
    std::array<firedodo_native::WaterUvDepthControl,2> uvDepthRequests{};
    std::array<unsigned,2> uvDepthRanks{};
    std::vector<firedodo_native::WaterDepthInputs> uvDepthInputs;
    unsigned uvDepthSelected=0,uvDepthAccepted=0;
    try {
        for(unsigned rank=0;rank<uvMeasuredFrame.regressionLocations && uvDepthControls && uvDepthSelected<2;++rank) {
            const auto& original=uvOpticsSamples[0][rank].refraction;
            const auto& candidate=uvOpticsSamples[1][rank].refraction;
            if(original[3][3]==candidate[3][3] || original[3][0]!=candidate[3][0] ||
               original[0][0]!=candidate[0][0] || original[0][1]!=candidate[0][1]) continue;
            uvDepthControls=firedodo_native::makeWaterUvDepthControl(original,candidate,owner->width,owner->height,
                owner->sceneSampling.samplers[1],uvDepthRequests[uvDepthSelected]);
            if(!uvDepthControls) break;
            const auto& request=uvDepthRequests[uvDepthSelected];
            uvDepthInputs.insert(uvDepthInputs.end(),request.inputs.begin(),request.inputs.end());
            uvDepthRanks[uvDepthSelected++]=rank;
        }
    } catch(const std::bad_alloc&) { uvDepthControls=false; }
    HRESULT uvDepthHr=E_INVALIDARG;
    bool uvDepthRetired=false;
    if(uvDepthControls && uvDepthSelected==uvGuardSelected && !owner->submitted && !owner->uncertain) {
        uvDepthHr=owner->renderer.recordDepthControl(uvDepthInputs);
        if(SUCCEEDED(uvDepthHr)) { uvDepthHr=owner->renderer.submit();
            if(SUCCEEDED(uvDepthHr)) { owner->submitted=true; uvDepthHr=owner->renderer.wait(30000);
                if(SUCCEEDED(uvDepthHr)) owner->submitted=false; } }
        owner->uncertain=owner->renderer.poisoned();
        uvDepthRetired=SUCCEEDED(uvDepthHr) && !owner->submitted && !owner->uncertain;
    }
    for(unsigned point=0;point<uvDepthSelected && uvDepthRetired;++point) {
        const unsigned rank=uvDepthRanks[point];
        const auto& location=uvMeasuredFrame.largestRegressions[rank];
        const auto& request=uvDepthRequests[point];
        std::array<firedodo_native::WaterDepthSamples,8> samples{};
        bool readable=true;
        for(unsigned row=0;row<8 && readable;++row)
            readable=SUCCEEDED(owner->renderer.copyDepthControl(point*8+row,samples[row]));
        firedodo_native::WaterUvDepthTrace trace;
        const bool accepted=readable && firedodo_native::inspectWaterUvDepthControl(request,samples,
            owner->sceneDepthControl,uvDepthControls,trace);
        uvDepthAccepted+=accepted;
        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterUvDepthPoint v1 frame=" << reference.frame
            << " rank=" << rank << " pixel=" << location.x << ',' << location.y
            << " retired=" << uvDepthRetired << " readable=" << readable << " controlAccepted=" << accepted
            << " replaySampleRasterExact=" << trace.rasterExact[0] << ',' << trace.rasterExact[1]
            << " all24LoadsCpuExact=" << trace.loadsCpuExact << " repeatedSamplesExact=" << trace.repeatedSamplesExact
            << " centerSamplesLoadExact=" << trace.centerExact[0] << ',' << trace.centerExact[1]
            << " sampleFloorLoadMatches=" << trace.floorMatches[0] << ',' << trace.floorMatches[1]
            << " matchingLocalTexels=" << trace.matchingLocalTexels[0] << ',' << trace.matchingLocalTexels[1]
            << " originalUniqueLocalMatch=" << trace.uniqueLocalMatch[0][0] << ',' << trace.uniqueLocalMatch[0][1]
            << " UVUniqueLocalMatch=" << trace.uniqueLocalMatch[1][0] << ',' << trace.uniqueLocalMatch[1][1]
            << " originalRasterDepth=" << request.rasterDepth[0] << " UVRasterDepth=" << request.rasterDepth[1]
            << " valueEvidenceNotActualTexelId=1 noGlobalUniquenessClaim=1 floorMismatchIsObservation=1"
            << " sameOwnedDepthAndPointSampler=1 priorMainAndGuardControlsRequired=1 unavailableIsNotAgreement=1"
            << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present"
            << std::setprecision(6) << LL_ENDL;
        if(readable) for(unsigned row=0;row<8;++row) for(unsigned column=0;column<3;++column) {
            const auto& input=request.inputs[row][column]; const auto& sample=samples[row][column];
            const float cpu=owner->sceneDepthControl[std::size_t(input[3])*owner->width+unsigned(input[2])];
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterUvDepthPacket v1 frame=" << reference.frame
                << " rank=" << rank << " row=" << row << " column=" << column << " controlAccepted=" << accepted
                << " UV=" << input[0] << ',' << input[1] << " addressedLoadTexel=" << input[2] << ',' << input[3]
                << " sampleLoad=" << sample[0] << ',' << sample[1] << " uploadedCpuDepth=" << cpu
                << " rows0LiteralCross1CentersCross2to4OriginalNeighborhood5to7UVNeighborhood=1"
                << " depthTextureRowsBottomFirst=1 diagnosticOnly=1 parityCertified=0"
                << std::setprecision(6) << LL_ENDL;
        }
    }
    LL_INFOS("Firedodo") << "NativeWaterUvDepthSummary v1 frame=" << reference.frame
        << " selected=" << uvDepthSelected << " rows=" << uvDepthInputs.size()
        << " hr=0x" << std::hex << uvDepthHr << std::dec << " retired=" << uvDepthRetired
        << " accepted=" << uvDepthAccepted << " allControlsExact=" <<
            (uvDepthRetired && uvDepthControls && uvDepthSelected>0 && uvDepthSelected==uvGuardSelected && uvDepthAccepted==uvDepthSelected)
        << " maximumPoints=2 reusedTarget3x17=1 valueEvidenceNotActualTexelId=1 stageCostUnmeasured=1"
        << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
    // Private whole-image branch preservation, derived from retired original/
    // UV factor exports, not selected RGB errors or a new epsilon. Its fifth
    // export re-observes actual primitive/draw ownership and both input markers.
    bool uvGuardFrameControls=uvOpticsControls && uvGuardControls &&
        (uvGuardSelected==0 || (uvDepthRetired && uvDepthAccepted==uvGuardSelected));
    firedodo_native::WaterUvGuardFrame frameGuard;
    std::vector<float> frameCandidateFactors;
    std::array<std::vector<float>,3> frameBaselineMain;
    unsigned uvGuardFrameAccepted=0;
    if(uvGuardFrameControls) try {
        std::vector<float> originalFactors;
        uvGuardFrameControls=SUCCEEDED(owner->uvGuardFrameFactors[0].copyRgba32f(originalFactors,true)) &&
            SUCCEEDED(owner->uvGuardFrameFactors[1].copyRgba32f(frameCandidateFactors,true)) &&
            firedodo_native::makeWaterUvGuardFrame(owner->waveSource.identity(),owner->width,owner->height,
                originalFactors,frameCandidateFactors,true,frameGuard);
        for(unsigned plane=0;plane<3 && uvGuardFrameControls;++plane)
            uvGuardFrameControls=SUCCEEDED(owner->uvStageReadbacks[plane].copyRgba32f(frameBaselineMain[plane],true));
    } catch(const std::bad_alloc&) { uvGuardFrameControls=false; }
    for(unsigned phase=0;phase<2 && uvGuardFrameControls;++phase) {
        frameGuard.active=phase!=0;
        auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
        owner->uvOpticsPackets={};
        const char* operation="allocate-retired-frame-guard-packets";
        HRESULT hr=owner->uvOpticsPackets.create(device,uvMeasuredFrame.regressionLocations);
        if(SUCCEEDED(hr)) { operation="record-private-frame-guard";
            hr=owner->renderer.record(owner->waveSource,owner->waveView,
                false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                firedodo_native::WaterPrimitiveStage::None,firedodo_native::WaterUvStage::Correction,
                firedodo_native::WaterUvObservation::FrameGuardRefraction,nullptr,&frameGuard); }
        for(unsigned plane=0;plane<6 && SUCCEEDED(hr);++plane) {
            auto* resource=plane<3?owner->renderer.output(plane):plane==3?owner->renderer.depthOutput():
                owner->renderer.termOutput(plane-1);
            hr=owner->uvGuardFrameReadbacks[plane].create(device,resource,owner->width,owner->height);
            if(SUCCEEDED(hr)) hr=owner->uvGuardFrameReadbacks[plane].record(owner->renderer.readbackCommands(),resource);
        }
        for(unsigned rank=0;rank<uvMeasuredFrame.regressionLocations && SUCCEEDED(hr);++rank)
            for(unsigned plane=0;plane<4 && SUCCEEDED(hr);++plane) {
                const auto& point=uvMeasuredFrame.largestRegressions[rank];
                hr=owner->uvOpticsPackets.record(owner->renderer.readbackCommands(),owner->renderer.termOutput(plane),
                    rank,plane,point.x,point.y);
            }
        if(SUCCEEDED(hr)) { operation="submit"; hr=owner->renderer.submit();
            if(SUCCEEDED(hr)) { owner->submitted=true; operation="retire"; hr=owner->renderer.wait(30000);
                if(SUCCEEDED(hr)) owner->submitted=false; } }
        owner->uncertain=owner->renderer.poisoned();
        const bool retired=SUCCEEDED(hr) && !owner->submitted && !owner->uncertain;
        bool controls=false,measured=false;
        unsigned sparseExact=0;
        firedodo_native::WaterUvGuardFrameTrace guardTrace;
        firedodo_native::WaterUvGuardFrameLocations guardLocations;
        firedodo_native::WaterFrameStageTrace originalTrace,uvTrace;
        std::array<std::vector<float>,3> main;
        if(retired) try {
            std::vector<float> depth,factors,owners;
            controls=SUCCEEDED(owner->uvGuardFrameReadbacks[3].copyR32f(depth,true)) &&
                SUCCEEDED(owner->uvGuardFrameReadbacks[4].copyRgba32f(factors,true)) &&
                SUCCEEDED(owner->uvGuardFrameReadbacks[5].copyRgba32f(owners,true));
            for(unsigned plane=0;plane<3 && controls;++plane)
                controls=SUCCEEDED(owner->uvGuardFrameReadbacks[plane].copyRgba32f(main[plane],true));
            controls=controls && firedodo_native::inspectWaterUvGuardFrame(frameGuard,factors,frameCandidateFactors,
                owners,uvBaselineOwners,depth,primitiveOriginalDepth,main,frameBaselineMain,true,guardTrace);
            for(unsigned rank=0;rank<uvMeasuredFrame.regressionLocations && controls;++rank) {
                const auto& baseline=uvOpticsSamples[1][rank].refraction;
                firedodo_native::WaterRefractionPacket packet{};
                for(unsigned plane=0;plane<4 && controls;++plane)
                    controls=SUCCEEDED(owner->uvOpticsPackets.copy(rank,plane,packet[plane]));
                for(unsigned row=0;row<4 && controls;++row) for(unsigned c=0;c<4;++c) {
                    if((row==1 && c>=2) || (row==3 && c==3)) continue;
                    controls=controls && std::memcmp(&packet[row][c],&baseline[row][c],sizeof(float))==0;
                }
                if(controls) ++sparseExact;
            }
            if(controls) measured=firedodo_native::makeWaterFramePairTrace(false,reference.color,after.color,
                originalNativeColor,primitiveOriginalDepth,main[0],depth,owner->width,owner->height,tolerance,
                primitiveFrameBaselineExact,true,originalTrace) &&
                firedodo_native::makeWaterFramePairTrace(phase==0,reference.color,after.color,
                    frameBaselineMain[0],primitiveOriginalDepth,main[0],depth,owner->width,owner->height,tolerance,
                    true,true,uvTrace);
            if(controls && measured) measured=firedodo_native::locateWaterUvGuardFrame(frameGuard,true,guardLocations) &&
                guardLocations.total==guardTrace.flips;
        } catch(const std::bad_alloc&) { controls=false; measured=false; }
        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterUvGuardFrame v1 frame=" << reference.frame
            << " phase=" << phase << " operation=" << operation << " hr=0x" << std::hex << hr << std::dec
            << " retired=" << retired << " controlAccepted=" << controls << " measured=" << measured
            << " covered=" << guardTrace.covered << " fullFrameGuardFlips=" << guardTrace.flips
            << " changedColor=" << guardTrace.changedColor << " changedSpecular=" << guardTrace.changedSpecular
            << " allOutsideFlipMainExact=" << guardTrace.complete << " fullOwnerMarkerInputsExact=" << guardTrace.complete
            << " fullNormalD32Exact=" << guardTrace.complete << " sparsePreGuardInputsExact=" << sparseExact
            << " maskPixels=" << originalTrace.baseline.changedPixels
            << " originalMismatched=" << originalTrace.baseline.raw.mismatchedPixels
            << " UVBaselineMismatched=" << uvTrace.baseline.raw.mismatchedPixels
            << " preservedMismatched=" << originalTrace.candidate.raw.mismatchedPixels
            << " originalMean=" << originalTrace.baseline.raw.meanAbsoluteError
            << " UVBaselineMean=" << uvTrace.baseline.raw.meanAbsoluteError
            << " preservedMean=" << originalTrace.candidate.raw.meanAbsoluteError
            << " preservedMax=" << originalTrace.candidate.raw.maximumError
            << " newVsOriginal=" << originalTrace.newMismatches << " recoveredVsOriginal=" << originalTrace.recoveredMismatches
            << " newVsUV=" << uvTrace.newMismatches << " recoveredVsUV=" << uvTrace.recoveredMismatches
            << " worseVsUV=" << uvTrace.worsePixels << " improvedVsUV=" << uvTrace.improvedPixels
            << " comparableVsUV=" << uvTrace.comparablePixels << " unavailableVsUV=" << uvTrace.unavailablePixels
            << " equalVsUV=" << uvTrace.equalPixels << " changedRGBVsUV=" << uvTrace.changedRGBPixels
            << " outsideMaskChangedRGBVsUV=" << uvTrace.outsideMaskChangedRGB
            << " regressionLocations=" << uvTrace.regressionLocations
            << " regressionLocationsOmitted=" << (uvTrace.worsePixels-uvTrace.regressionLocations)
            << " flipLocationsEmitted=" << (phase==1 && controls && measured?guardLocations.count:0)
            << " flipLocationsBoundOmitted=" << (guardLocations.total-guardLocations.count)
            << " flipLocationBound=32"
            << " coverageAdded=" << originalTrace.coverageAdded << " coverageLost=" << originalTrace.coverageLost
            << " originalMarkerSourceRetiredGpuExport=1 packedMarkersEightPixelsPerWord=1 actualOwnerExport=1"
            << " noEpsilonFilterChange=1 noSampledDepthSubstitution=1 stageCostUnmeasured=1"
            << " productionAccepted=0 parityCertified=0 diagnosticOnly=1 no-replacement no-present"
            << std::setprecision(6) << LL_ENDL;
        if(controls && measured) for(unsigned rank=0;rank<uvMeasuredFrame.regressionLocations;++rank) {
            const auto& point=uvMeasuredFrame.largestRegressions[rank];
            const auto at=(std::size_t(point.y)*owner->width+point.x)*4;
            float error=0; for(unsigned c=0;c<3;++c) error=std::max(error,std::abs(main[0][at+c]-after.color[at+c]));
            LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterUvGuardFramePoint v1 frame=" << reference.frame
                << " phase=" << phase << " rank=" << rank << " pixel=" << point.x << ',' << point.y
                << " originalGuard=" << frameGuard.marker(at/4,false) << " UVGuard=" << frameGuard.marker(at/4,true)
                << " originalRGBError=" << point.baselineError << " UVRGBError=" << point.candidateError
                << " preservedRGBError=" << error << " preservedRGB=" << main[0][at] << ',' << main[0][at+1] << ',' << main[0][at+2]
                << " priorRegressionLocationOnly=1 productionAccepted=0 parityCertified=0 diagnosticOnly=1"
                << std::setprecision(6) << LL_ENDL;
        }
        if(controls && measured) {
            // No additional GPU work or RGB-selected intervention. These are
            // already retired, fully admitted planes; selection only logs.
            const auto emitLocation=[&](const char* selection,unsigned rank,std::size_t pixel) {
                const auto at=pixel*4;
                float originalError=0,uvError=0,preservedError=0;
                bool mask=false,colorChanged=false;
                for(unsigned c=0;c<3;++c) {
                    originalError=std::max(originalError,std::abs(originalNativeColor[at+c]-after.color[at+c]));
                    uvError=std::max(uvError,std::abs(frameBaselineMain[0][at+c]-after.color[at+c]));
                    preservedError=std::max(preservedError,std::abs(main[0][at+c]-after.color[at+c]));
                    mask=mask || reference.color[at+c]!=after.color[at+c];
                    colorChanged=colorChanged || frameBaselineMain[0][at+c]!=main[0][at+c];
                }
                const bool uvCovered=frameBaselineMain[0][at+3]>0,preservedCovered=main[0][at+3]>0;
                const bool uvMismatch=!uvCovered || uvError>tolerance;
                const bool preservedMismatch=!preservedCovered || preservedError>tolerance;
                LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterUvGuardFrameLocation v1 frame=" << reference.frame
                    << " phase=" << phase << " selection=" << selection << " rank=" << rank
                    << " pixel=" << pixel%owner->width << ',' << pixel/owner->width
                    << " originalGuard=" << frameGuard.marker(pixel,false) << " UVGuard=" << frameGuard.marker(pixel,true)
                    << " primitivePlusOne=" << uvBaselineOwners[at+2] << " drawPlusOne=" << uvBaselineOwners[at+3]
                    << " fixedRGBMask=" << mask << " colorChangedVsUV=" << colorChanged
                    << " UVCovered=" << uvCovered << " preservedCovered=" << preservedCovered
                    << " originalRGBError=" << originalError << " UVRGBError=" << uvError
                    << " preservedRGBError=" << preservedError << " errorDeltaVsUV=" << double(preservedError)-uvError
                    << " newVsUV=" << (mask && !uvMismatch && preservedMismatch)
                    << " recoveredVsUV=" << (mask && uvMismatch && !preservedMismatch)
                    << " productionRGB=" << after.color[at] << ',' << after.color[at+1] << ',' << after.color[at+2]
                    << " originalRGB=" << originalNativeColor[at] << ',' << originalNativeColor[at+1] << ',' << originalNativeColor[at+2]
                    << " UVRGB=" << frameBaselineMain[0][at] << ',' << frameBaselineMain[0][at+1] << ',' << frameBaselineMain[0][at+2]
                    << " preservedRGB=" << main[0][at] << ',' << main[0][at+1] << ',' << main[0][at+2]
                    << " nativeD32=" << primitiveOriginalDepth[pixel]
                    << " fullControlsAccepted=1 ownerMarkerSourceValidated=1 bottomRowFirst=1"
                    << " diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present"
                    << std::setprecision(6) << LL_ENDL;
            };
            if(uvTrace.candidateWorst.valid) emitLocation("preserved-maximum",0,
                std::size_t(uvTrace.candidateWorst.y)*owner->width+uvTrace.candidateWorst.x);
            for(unsigned rank=0;rank<uvTrace.regressionLocations;++rank) {
                const auto& point=uvTrace.largestRegressions[rank];
                emitLocation("preserved-regression",rank,std::size_t(point.y)*owner->width+point.x);
            }
            if(phase==1) for(unsigned rank=0;rank<guardLocations.count;++rank)
                emitLocation("guard-flip",rank,guardLocations.pixels[rank]);
        }
        uvGuardFrameControls=controls && measured;
        uvGuardFrameAccepted+=uvGuardFrameControls;
    }
    LL_INFOS("Firedodo") << "NativeWaterUvGuardFrameSummary v1 frame=" << reference.frame
        << " priorOpticsControls=" << uvOpticsControls << " priorGuardControls=" << uvGuardControls
        << " selectedDepthControls=" << uvGuardSelected << " acceptedDepthControls=" << uvDepthAccepted
        << " packedFrameValid=" << frameGuard.valid() << " accepted=" << uvGuardFrameAccepted
        << " allControlsExact=" << (uvGuardFrameControls && uvGuardFrameAccepted==2)
        << " phasesInactiveThenActive=1 unavailableIsNotAgreement=1 productionAccepted=0 parityCertified=0 diagnosticOnly=1"
        << LL_ENDL;
    // Independent native-input candidate. No original-marker preservation,
    // GL literal Z or RGB-selected intervention; only the guard consumes folded Z.
    const bool uvCalculationEligible=uvOpticsControls && uvOpticsReplays==6 &&
        uvOpticsAccepted==uvOpticsLocations.count && !owner->submitted && !owner->uncertain;
    bool priorFoldedAccepted=false;
    std::vector<float> priorFoldedColor;
    for(unsigned depthMode=0;depthMode<2;++depthMode) {
        const bool floorDepth=depthMode!=0;
        bool uvFoldedControls=uvCalculationEligible && !owner->submitted && !owner->uncertain &&
            (!floorDepth || (priorFoldedAccepted && owner->sceneSampling.captured &&
                firedodo_native::waterUvFloorDepthSamplerAdmitted(owner->sceneSampling.samplers[1])));
        unsigned uvFoldedAccepted=0,uvFoldedSparseExact=0;
        std::array<std::vector<float>,5> uvFoldedBaselineTerms;
        std::vector<float> uvFoldedCalculated;
        std::vector<std::array<float,4>> uvCalculationEvidence;
        if(uvFoldedControls) try {
            for(unsigned plane=0;plane<3 && uvFoldedControls;++plane)
                uvFoldedControls=SUCCEEDED(owner->uvStageReadbacks[plane].copyRgba32f(frameBaselineMain[plane],true));
        } catch(const std::bad_alloc&) { uvFoldedControls=false; }
        for(unsigned phase=0;phase<2 && uvFoldedControls;++phase) {
            auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
            const firedodo_native::WaterUvFoldedControl control{phase!=0,floorDepth};
            const char* operation="record-native-UV-folded-guard";
            HRESULT hr=owner->renderer.record(owner->waveSource,owner->waveView,
                false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                firedodo_native::WaterPrimitiveStage::None,firedodo_native::WaterUvStage::Correction,
                firedodo_native::WaterUvObservation::FoldedGuardRefraction,nullptr,nullptr,&control);
            for(unsigned plane=0;plane<9 && SUCCEEDED(hr);++plane) {
                auto* resource=plane<3?owner->renderer.output(plane):plane==3?owner->renderer.depthOutput():
                    owner->renderer.termOutput(plane-4);
                hr=owner->uvFoldedFrameReadbacks[plane].create(device,resource,owner->width,owner->height);
                if(SUCCEEDED(hr)) hr=owner->uvFoldedFrameReadbacks[plane].record(owner->renderer.readbackCommands(),resource);
            }
            if(SUCCEEDED(hr)) { operation="submit"; hr=owner->renderer.submit();
                if(SUCCEEDED(hr)) { owner->submitted=true; operation="retire"; hr=owner->renderer.wait(30000);
                    if(SUCCEEDED(hr)) owner->submitted=false; } }
            owner->uncertain=owner->renderer.poisoned();
            const bool retired=SUCCEEDED(hr) && !owner->submitted && !owner->uncertain;
            bool controls=retired,measured=false;
            firedodo_native::WaterUvFoldedFrameTrace foldedTrace;
            firedodo_native::WaterFrameStageTrace originalTrace,uvTrace,priorFoldedTrace;
            std::array<std::vector<float>,5> terms;
            std::array<std::vector<float>,3> main;
            std::vector<float> depth;
            if(controls) try {
                controls=SUCCEEDED(owner->uvFoldedFrameReadbacks[3].copyR32f(depth,true));
                for(unsigned plane=0;plane<3 && controls;++plane)
                    controls=SUCCEEDED(owner->uvFoldedFrameReadbacks[plane].copyRgba32f(main[plane],true));
                for(unsigned plane=0;plane<5 && controls;++plane)
                    controls=SUCCEEDED(owner->uvFoldedFrameReadbacks[plane+4].copyRgba32f(terms[plane],true));
                if(!phase && controls) {
                    uvFoldedBaselineTerms=terms;
                    for(unsigned plane=0;plane<4 && controls;++plane) {
                        bool exact=false;
                        const auto& baseline=owner->uvStageReadbacks[plane<3?plane:4];
                        controls=SUCCEEDED(baseline.comparePixelBits(owner->uvFoldedFrameReadbacks[plane],true,exact)) && exact;
                    }
                    for(unsigned rank=0;rank<uvOpticsLocations.count && controls;++rank) {
                        const auto& point=uvOpticsLocations.points[rank];
                        const auto at=(std::size_t(point.y)*owner->width+point.x)*4;
                        const auto& baseline=uvOpticsSamples[1][rank].refraction;
                        for(unsigned row=0;row<4 && controls;++row)
                            controls=std::memcmp(&terms[row][at],baseline[row].data(),4*sizeof(float))==0;
                        if(controls) ++uvFoldedSparseExact;
                    }
                }
                controls=controls && firedodo_native::inspectWaterUvFoldedFrame(owner->width,owner->height,phase!=0,
                    terms,uvFoldedBaselineTerms,uvBaselineOwners,depth,primitiveOriginalDepth,main,frameBaselineMain,uvFoldedCalculated,true,foldedTrace);
                if(controls) measured=firedodo_native::makeWaterFramePairTrace(false,reference.color,after.color,
                    originalNativeColor,primitiveOriginalDepth,main[0],depth,owner->width,owner->height,tolerance,
                    primitiveFrameBaselineExact,true,originalTrace) &&
                    firedodo_native::makeWaterFramePairTrace(phase==0,reference.color,after.color,
                    frameBaselineMain[0],primitiveOriginalDepth,main[0],depth,owner->width,owner->height,tolerance,
                    true,true,uvTrace);
                if(controls && measured && floorDepth && phase)
                    measured=firedodo_native::makeWaterFramePairTrace(false,reference.color,after.color,
                        priorFoldedColor,primitiveOriginalDepth,main[0],depth,owner->width,owner->height,tolerance,
                        true,true,priorFoldedTrace);
                if(controls && measured && !floorDepth && phase) priorFoldedColor=main[0];
            } catch(const std::bad_alloc&) { controls=measured=false; }
            LL_INFOS("Firedodo") << std::setprecision(17) << (floorDepth?"NativeWaterUvLoadFrame v1 frame=":"NativeWaterUvFoldedFrame v1 frame=") << reference.frame
                << " phase=" << phase << " operation=" << operation << " hr=0x" << std::hex << hr << std::dec
                << " retired=" << retired << " controlAccepted=" << controls << " measured=" << measured
                << " sparsePriorInputsExact=" << uvFoldedSparseExact << " covered=" << foldedTrace.covered
                << " guardFlips=" << foldedTrace.flips << " changedWarpZ=" << foldedTrace.changedWarpZ
                << " maxWarpZDelta=" << foldedTrace.maxWarpZDelta << " changedColor=" << foldedTrace.changedColor
                << " changedSpecular=" << foldedTrace.changedSpecular << " maskPixels=" << uvTrace.candidate.changedPixels
                << " originalMismatched=" << originalTrace.baseline.raw.mismatchedPixels
                << " UVBaselineMismatched=" << uvTrace.baseline.raw.mismatchedPixels
                << " candidateMismatched=" << uvTrace.candidate.raw.mismatchedPixels
                << " originalMean=" << originalTrace.baseline.raw.meanAbsoluteError
                << " UVBaselineMean=" << uvTrace.baseline.raw.meanAbsoluteError
                << " candidateMean=" << uvTrace.candidate.raw.meanAbsoluteError
                << " originalMax=" << originalTrace.baseline.raw.maximumError
                << " UVBaselineMax=" << uvTrace.baseline.raw.maximumError << " candidateMax=" << uvTrace.candidate.raw.maximumError
                << " newVsUV=" << uvTrace.newMismatches << " recoveredVsUV=" << uvTrace.recoveredMismatches
                << " worseVsUV=" << uvTrace.worsePixels << " improvedVsUV=" << uvTrace.improvedPixels
                << " comparableVsUV=" << uvTrace.comparablePixels << " unavailableVsUV=" << uvTrace.unavailablePixels
                << " outsideMaskChangedRGB=" << uvTrace.outsideMaskChangedRGB
                << " coverageAdded=" << uvTrace.coverageAdded << " coverageLost=" << uvTrace.coverageLost
                << " floorDepth=" << floorDepth << " comparisonVsFoldedAvailable=" << (floorDepth && phase && measured)
                << " newVsFolded=" << priorFoldedTrace.newMismatches << " recoveredVsFolded=" << priorFoldedTrace.recoveredMismatches
                << " nativeUvDepthMatrixOnly=1 noGLZOrMarkerInput=1 originalReferenceFadeRetained=1"
                << " wholePairedPreGuardOwnerNormalD32Controls=1 inactiveMainByteGate=1 strictEpsilonUnchanged=.05"
                << " exportCompilerPerturbationNotExcluded=1 stageCostUnmeasured=1 productionAccepted=0 parityCertified=0"
                << " diagnosticOnly=1 no-replacement no-present" << std::setprecision(6) << LL_ENDL;
            if(controls && measured) {
                const auto emit=[&](const firedodo_native::WaterFrameStagePixel& point,const char* selection,unsigned rank,bool foldedBaseline=false) {
                    if(!point.valid) return;
                    const auto at=(std::size_t(point.y)*owner->width+point.x)*4;
                    LL_INFOS("Firedodo") << std::setprecision(17) << (floorDepth?"NativeWaterUvLoadFramePoint v1 frame=":"NativeWaterUvFoldedFramePoint v2 frame=") << reference.frame
                        << " phase=" << phase << " selection=" << selection << " rank=" << rank
                        << " pixel=" << point.x << ',' << point.y << " primitivePlusOne=" << terms[4][at]
                        << " drawPlusOne=" << terms[4][at+1] << " originalWarpZ=" << terms[4][at+2]
                        << " calculatedWarpZ=" << terms[4][at+3] << " waterZ=" << terms[3][at]
                        << " originalGuard=" << uvFoldedBaselineTerms[3][at+3] << " usedGuard=" << terms[3][at+3]
                        << " pairedBaselineKind=" << (foldedBaseline?"UV-folded-sampled-depth":"UV-only")
                        << " pairedBaselineRGBError=" << point.baselineError << " candidateRGBError=" << point.candidateError
                        << " productionRGB=" << point.production[0] << ',' << point.production[1] << ',' << point.production[2]
                        << " pairedBaselineRGB=" << point.baseline[0] << ',' << point.baseline[1] << ',' << point.baseline[2]
                        << " candidateRGB=" << point.candidate[0] << ',' << point.candidate[1] << ',' << point.candidate[2]
                        << " nativeOnlyCalculation=1 fullControlsAccepted=1 bottomRowFirst=1 diagnosticOnly=1 parityCertified=0"
                        << std::setprecision(6) << LL_ENDL;
                    if(phase && uvCalculationEvidence.size()==std::size_t(owner->width)*owner->height) {
                        const auto& e=uvCalculationEvidence[at/4];
                        LL_INFOS("Firedodo") << std::setprecision(17) << "NativeWaterUvDepthDecisionPoint v1 frame=" << reference.frame
                            << " floorDepth=" << floorDepth << " selection=" << selection << " rank=" << rank
                            << " pixel=" << point.x << ',' << point.y << " warpedUV=" << terms[1][at] << ',' << terms[1][at+1]
                            << " sampledDepth=" << terms[2][at+2] << " decisionDepth=" << e[1]
                            << " explicitTexel=" << e[2] << ',' << e[3] << " calculatedZ=" << e[0]
                            << " wholeCPUUploadGate=1 texelIsExplicitLoadNotSamplerIdentity=1 diagnosticOnly=1 parityCertified=0"
                            << std::setprecision(6) << LL_ENDL;
                    }
                };
                emit(uvTrace.baselineWorst,"prior-maximum",0);
                emit(uvTrace.candidateWorst,"residual-maximum",0);
                for(unsigned rank=0;rank<uvTrace.regressionLocations;++rank) emit(uvTrace.largestRegressions[rank],"regression",rank);
                if(floorDepth && phase && priorFoldedTrace.complete) {
                    emit(priorFoldedTrace.baselineWorst,"prior-folded-maximum",0,true);
                    for(unsigned rank=0;rank<priorFoldedTrace.regressionLocations;++rank)
                        emit(priorFoldedTrace.largestRegressions[rank],"regression-vs-folded",rank,true);
                }
            }
            uvFoldedControls=controls && measured; uvFoldedAccepted+=uvFoldedControls;
            if(!phase && uvFoldedControls) {
                HRESULT calculation=owner->renderer.recordUvFoldedCalculation();
                if(SUCCEEDED(calculation)) calculation=owner->renderer.submit();
                if(SUCCEEDED(calculation)) {
                    owner->submitted=true; calculation=owner->renderer.wait(30000);
                    if(SUCCEEDED(calculation)) owner->submitted=false;
                }
                owner->uncertain=owner->renderer.poisoned();
                bool copied=false;
                firedodo_native::WaterUvLoadFrameTrace depthTrace;
                if(SUCCEEDED(calculation) && !owner->submitted && !owner->uncertain) try {
                    calculation=owner->renderer.copyUvFoldedCalculation(uvFoldedCalculated);
                    copied=SUCCEEDED(calculation) && uvFoldedCalculated.size()==std::size_t(owner->width)*owner->height;
                    if(copied) calculation=owner->renderer.copyUvFoldedEvidence(uvCalculationEvidence);
                    copied=copied && SUCCEEDED(calculation) && firedodo_native::inspectWaterUvLoadFrame(
                        owner->width,owner->height,floorDepth,uvFoldedBaselineTerms,uvCalculationEvidence,
                        owner->sceneDepthControl,true,depthTrace);
                } catch(const std::bad_alloc&) { copied=false; }
                uvFoldedControls=copied;
                LL_INFOS("Firedodo") << "NativeWaterUvFoldedCalculationFrame v2 frame=" << reference.frame
                    << " hr=0x" << std::hex << calculation << std::dec << " copied=" << copied
                    << " retired=" << (!owner->submitted && !owner->uncertain)
                    << " pixels=" << uvFoldedCalculated.size() << " nativeInactiveUvDepthOwnedMatrixOnly=1"
                    << " floorDepth=" << floorDepth << " wholeCPUUploadGate=" << depthTrace.complete
                    << " covered=" << depthTrace.covered << " changedDecisionDepth=" << depthTrace.changedDepth
                    << " maxDepthDelta=" << depthTrace.maxDepthDelta << " pointClampRequired=" << floorDepth
                    << " separateComputePass=1 noGLZOrMarkerInput=1 diagnosticOnly=1 parityCertified=0" << LL_ENDL;
            }
        }
        LL_INFOS("Firedodo") << (floorDepth?"NativeWaterUvLoadFrameSummary v1 frame=":"NativeWaterUvFoldedFrameSummary v1 frame=") << reference.frame
            << " priorOpticsControls=" << uvOpticsControls << " accepted=" << uvFoldedAccepted
            << " allControlsExact=" << (uvFoldedControls && uvFoldedAccepted==2)
            << " phasesInactiveThenActive=1 boundedTwoRasterPassesOneCompute=1 noOracleDecision=1 diagnosticOnly=1"
            << " productionAccepted=0 parityCertified=0 no-replacement no-present" << LL_ENDL;
        if(!floorDepth) priorFoldedAccepted=uvFoldedControls && uvFoldedAccepted==2;
    }
    LL_INFOS("Firedodo") << "NativeWaterPrimitiveStageEligibility v1 frame=" << reference.frame
        << " originalInterpolationAccepted=" << interpolationAccepted << " eligible=" << primitiveEligible
        << " baselineDepthRejected=" << interpolationAccepted-primitiveEligible
        << " unavailableIsNotAgreement=1 diagnosticOnly=1 parityCertified=0 no-replacement no-present" << LL_ENDL;
    return true;
}

bool FiredodoRenderBridge::runNativeWaterDiagnostic(
    const firedodo_native::WaterSnapshot& snapshot,
    const firedodo_native::WaterFrameView& view,
    const firedodo_native::WaterSceneInputSnapshot* scene,bool optics,
    const firedodo_native::WaterLightingSnapshot* lighting,
    const firedodo_native::WaterProbeSnapshot* probe,
    const firedodo_native::WaterProbeArraySnapshot* localProbes,
    const firedodo_native::WaterProbeVolumeSnapshot* probeVolume,bool probeParallax,
    const firedodo_native::WaterIrradianceArraySnapshot* irradiance,
    const firedodo_native::WaterShadowSnapshot* shadow,bool contactShadow)
{
    if(mNativeWaterNormalFrameJob) {
        LL_WARNS("Firedodo") << "NativeWaterOnce rejected: background normal-frame job still owns the private renderer." << LL_ENDL;
        return false;
    }
    if(!snapshot.ready() || !view.valid(snapshot.draws().size()) ||
       (optics && !scene) || (lighting && !optics) || (probe && !lighting) ||
       (localProbes && !probe) || (probeVolume && !localProbes) ||
       (probeParallax && !probeVolume) || (irradiance && !probeParallax) ||
       (shadow && !irradiance) || (contactShadow && (!shadow || !shadow->contactShadows())) ||
       (scene && (!scene->ready() || scene->frame()!=snapshot.identity().frame ||
        scene->revision()!=snapshot.identity().revision || scene->width()!=view.width ||
        scene->height()!=view.height)) ||
        (lighting && (!lighting->ready() || lighting->frame()!=snapshot.identity().frame ||
         lighting->revision()!=snapshot.identity().revision)) ||
        (probe && (!probe->ready() || probe->frame()!=snapshot.identity().frame ||
         probe->revision()!=snapshot.identity().revision)) ||
        (localProbes && (!localProbes->ready() ||
         localProbes->frame()!=snapshot.identity().frame ||
         localProbes->revision()!=snapshot.identity().revision)) ||
        (probeVolume && (!probeVolume->ready() ||
         probeVolume->frame()!=snapshot.identity().frame ||
         probeVolume->revision()!=snapshot.identity().revision)) ||
        (irradiance && (!irradiance->ready() ||
         irradiance->frame()!=snapshot.identity().frame ||
         irradiance->revision()!=snapshot.identity().revision)) ||
        (shadow && (!shadow->ready() || shadow->frame()!=snapshot.identity().frame ||
         shadow->revision()!=snapshot.identity().revision)))
    {
        LL_WARNS("Firedodo") << "NativeWaterOnce rejected invalid owned input." << LL_ENDL;
        return false;
    }
    if(!initD3D12Backend() || !mD3D12Device || !mD3D12Queue)
    {
        LL_WARNS("Firedodo") << "NativeWaterOnce rejected unavailable D3D12 backend." << LL_ENDL;
        return false;
    }
    if(!releaseNativeWaterDiagnostic(5000)) return false;
    auto candidate=std::make_unique<NativeWaterDiagnosticOwner>();
    if(scene) candidate->sceneSampling=scene->sampling();
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    firedodo_native::TerrainPipelineConfig config;
    config.layout=firedodo_native::CloudTargetLayout::ViewerHDR;
    config.colorFormat=firedodo_native::waterColorFormat(snapshot.parameters().comparisonColorPrecision);
    candidate->terms=snapshot.parameters().comparisonColorPrecision!=
        firedodo_native::WaterColorPrecision::Unspecified;
    if(candidate->terms) { candidate->waveSource=snapshot; candidate->waveView=view;
        if(shadow) candidate->projectionMatrixControl=shadow->inverseProjection();
        if(scene) candidate->sceneDepthControl=scene->depth(); }
    std::string diagnostics;
    HRESULT hr=candidate->renderer.create(device,queue,config,snapshot,&diagnostics,scene,optics,
        lighting,probe,localProbes,probeVolume,probeParallax,irradiance,shadow,contactShadow,candidate->terms);
    if(SUCCEEDED(hr)) hr=candidate->renderer.record(snapshot,view);
    for(unsigned index=0;SUCCEEDED(hr) && index<candidate->readbacks.size();++index)
    {
        hr=candidate->readbacks[index].create(device,candidate->renderer.output(index),view.width,view.height);
        if(SUCCEEDED(hr)) hr=candidate->readbacks[index].record(candidate->renderer.readbackCommands(),
            candidate->renderer.output(index));
    }
    if(SUCCEEDED(hr)) hr=candidate->depthReadback.create(device,candidate->renderer.depthOutput(),view.width,view.height);
    if(candidate->terms) for(unsigned index=0;SUCCEEDED(hr) &&
        index<firedodo_native::WaterTermTargets::planeCount;++index)
    {
        hr=candidate->termReadbacks[index].create(device,candidate->renderer.termOutput(index),view.width,view.height);
        if(SUCCEEDED(hr)) hr=candidate->termReadbacks[index].record(candidate->renderer.readbackCommands(),
            candidate->renderer.termOutput(index));
    }
    if(SUCCEEDED(hr)) hr=candidate->depthReadback.record(candidate->renderer.readbackCommands(),candidate->renderer.depthOutput());
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeWaterOnce recording failed hr=0x" << std::hex << hr
            << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    }
    candidate->frame=snapshot.identity().frame; candidate->revision=snapshot.identity().revision;
    candidate->epoch=snapshot.identity().epoch;
    candidate->width=view.width; candidate->height=view.height;
    auto* owner=candidate.release(); mNativeWaterDiagnostic=owner;
    hr=owner->renderer.submit();
    if(FAILED(hr))
    {
        owner->uncertain=owner->renderer.poisoned();
        LL_WARNS("Firedodo") << "NativeWaterOnce submission failed hr=0x" << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=true; hr=owner->renderer.wait(scene?30000:5000);
    if(FAILED(hr))
    {
        owner->uncertain=owner->renderer.poisoned();
        LL_WARNS("Firedodo") << "NativeWaterOnce did not retire within bounded wait hr=0x" << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=false;
    std::array<firedodo_native::CloudReadbackStats,3> stats{};
    firedodo_native::CloudReadbackStats depthStats; bool inspected=true;
    for(unsigned index=0;index<stats.size();++index)
        inspected=inspected && SUCCEEDED(owner->readbacks[index].inspect(stats[index]));
    inspected=inspected && SUCCEEDED(owner->depthReadback.inspect(depthStats));
    const std::uint64_t pixels=static_cast<std::uint64_t>(view.width)*view.height;
    const bool passed=inspected && stats[0].pixels==pixels && stats[0].finite && stats[0].nonzeroPixels>0 &&
        stats[1].pixels==pixels && stats[1].finite &&
        (scene?stats[1].nonzeroPixels>0:stats[1].nonzeroPixels==0) &&
        stats[2].pixels==pixels && stats[2].finite && stats[2].nonzeroPixels>0 &&
        depthStats.pixels==pixels && depthStats.finite && depthStats.nonzeroPixels>0;
    owner->validated=passed;
    LL_INFOS("Firedodo") << (contactShadow?"NativeWaterContactShadowOnce ":
        (shadow?"NativeWaterShadowOnce ":
        (irradiance?"NativeWaterIrradianceOnce ":
        (probeParallax?"NativeWaterProbeParallaxOnce ":
        (probeVolume?"NativeWaterProbeSelectionOnce ":
        (localProbes?"NativeWaterLocalProbeOnce ":
        (probe?"NativeWaterProbeOnce ":(lighting?"NativeWaterLightingOnce ":(optics?"NativeWaterOpticsOnce ":
        (scene?"NativeWaterSceneOnce ":"NativeWaterOnce "))
        ))))))))
        << (passed?"PASS":"FAIL")
        << " frame=" << owner->frame << " revision=" << owner->revision
        << " extent=" << owner->width << 'x' << owner->height
        << " draws=" << snapshot.draws().size() << " vertices=" << snapshot.vertices().size()
        << " indices=" << snapshot.indices().size() << " normalTextures=" << snapshot.normalTextures().size()
        << " productionOptics=" << snapshot.parameters().productionOptics
        << " productionLighting=" << snapshot.parameters().productionLighting
        << " productionProbeSelection=" << snapshot.parameters().productionProbeSelection
        << " productionProbeLevel=" << snapshot.parameters().productionProbeLevel
        << " shorelineFade=" << snapshot.parameters().shorelineFade
        << " diffuseNonzero=" << stats[0].nonzeroPixels << " specularNonzero=" << stats[1].nonzeroPixels
        << " normalNonzero=" << stats[2].nonzeroPixels << " diffuseHash=0x" << std::hex << stats[0].hash
        << " normalHash=0x" << stats[2].hash << " depthHash=0x" << depthStats.hash << std::dec
        << (contactShadow
            ?" path=owned-water-planes,owned-normal-maps,owned-scene-color-depth-exclusion,owned-atmospheric-direct-light-and-shadow-cbv,owned-default-radiance-cube,owned-active-local-radiance-cube-array,owned-probe-volume-buffer,owned-default-and-local-irradiance-cube-array,owned-four-r32-directional-shadow-cascades,production-cascade-split-selection,legacy-or-rtx-comparison-pcf,owned-scene-depth-contact-raymarch,production-ten-step-dithered-contact-shadow,directional-light-attenuation,animated-blend,production-wave-distortion,chromatic-refraction,fresnel-factors,indexed-d3d12,offscreen-mrt,no-local-lights,no-replacement,no-present"
            :(shadow
            ?" path=owned-water-planes,owned-normal-maps,owned-scene-color-depth-exclusion,owned-atmospheric-direct-light-and-shadow-cbv,owned-default-radiance-cube,owned-active-local-radiance-cube-array,owned-probe-volume-buffer,owned-default-and-local-irradiance-cube-array,owned-four-r32-directional-shadow-cascades,production-cascade-split-selection,legacy-or-rtx-comparison-pcf,directional-light-attenuation,animated-blend,production-wave-distortion,chromatic-refraction,fresnel-factors,indexed-d3d12,offscreen-mrt,no-contact-shadow-sampling,no-local-lights,no-replacement,no-present"
            :(irradiance
            ?" path=owned-water-planes,owned-normal-maps,owned-scene-color-depth-exclusion,owned-atmospheric-direct-light-cbv,owned-default-radiance-cube,owned-active-local-radiance-cube-array,owned-probe-volume-buffer,owned-default-and-local-irradiance-cube-array,lod-zero-per-probe-ambient-mix,per-pixel-sphere-box-priority-neighbor-selection,sphere-box-radiance-and-irradiance-parallax,environment-rotation-after-parallax,diagnostic-irradiance-evidence-only,production-water-metallic-path-does-not-consume-diffuse-irradiance,animated-blend,production-wave-distortion,chromatic-refraction,fresnel-factors,indexed-d3d12,offscreen-mrt,no-local-lights,no-shadows,no-replacement,no-present"
            :(probeParallax
            ?" path=owned-water-planes,owned-normal-maps,owned-scene-color-depth-exclusion,owned-atmospheric-direct-light-cbv,owned-default-radiance-cube,owned-active-local-radiance-cube-array,owned-probe-volume-buffer,per-pixel-sphere-box-priority-neighbor-selection,sphere-box-parallax-correction,environment-rotation-after-parallax,animated-blend,production-wave-distortion,chromatic-refraction,fresnel-factors,indexed-d3d12,offscreen-mrt,no-irradiance,no-local-lights,no-shadows,no-replacement,no-present"
            :(probeVolume
            ?" path=owned-water-planes,owned-normal-maps,owned-scene-color-depth-exclusion,owned-atmospheric-direct-light-cbv,owned-default-radiance-cube,owned-active-local-radiance-cube-array,owned-probe-volume-buffer,per-pixel-sphere-box-priority-neighbor-selection,animated-blend,production-wave-distortion,chromatic-refraction,fresnel-factors,indexed-d3d12,offscreen-mrt,no-probe-parallax-correction,no-irradiance,no-local-lights,no-shadows,no-replacement,no-present"
            :(localProbes
            ?" path=owned-water-planes,owned-normal-maps,owned-scene-color-depth-exclusion,owned-atmospheric-direct-light-cbv,owned-default-radiance-cube,owned-active-local-radiance-cube-array,first-active-local-sample,animated-blend,production-wave-distortion,chromatic-refraction,fresnel-factors,indexed-d3d12,offscreen-mrt,no-probe-volume-selection,no-irradiance,no-local-lights,no-shadows,no-replacement,no-present"
            :(probe
            ?" path=owned-water-planes,owned-normal-maps,owned-scene-color-depth-exclusion,owned-atmospheric-direct-light-cbv,owned-default-radiance-cube,animated-blend,production-wave-distortion,chromatic-refraction,fresnel-factors,indexed-d3d12,offscreen-mrt,no-local-probe-elements,no-probe-volume-uniforms,no-irradiance,no-local-lights,no-shadows,no-replacement,no-present"
            :(lighting
            ?" path=owned-water-planes,owned-normal-maps,owned-scene-color-depth-exclusion,owned-atmospheric-direct-light-cbv,animated-blend,production-wave-distortion,chromatic-refraction,fresnel-factors,indexed-d3d12,offscreen-mrt,no-reflection-probes,no-local-lights,no-shadows,no-replacement,no-present"
            :(optics
            ?" path=owned-water-planes,owned-normal-maps,owned-scene-color-depth-exclusion,animated-blend,production-wave-distortion,chromatic-refraction,fresnel-factors,indexed-d3d12,offscreen-mrt,no-reflection-probes,no-atmospheric-lighting,no-replacement,no-present"
            :(scene
            ?" path=owned-water-planes,owned-normal-maps,owned-scene-color-depth-exclusion,animated-blend,indexed-d3d12,offscreen-mrt,no-reflection,no-refraction,no-replacement,no-present"
            :" path=owned-water-planes,owned-normal-maps,animated-blend,indexed-d3d12,offscreen-mrt,no-scene-color,no-reflection,no-refraction,no-replacement,no-present")
        )))))))))
        << LL_ENDL;
    return passed;
}

bool FiredodoRenderBridge::runNativeWaterPresentation(
    const firedodo_native::WaterSnapshot& snapshot,
    const firedodo_native::WaterFrameView& view,
    const firedodo_native::WaterSceneInputSnapshot* scene,
    bool optics,
    const firedodo_native::WaterLightingSnapshot* lighting,
    const firedodo_native::WaterProbeSnapshot* probe,
    const firedodo_native::WaterProbeArraySnapshot* localProbes,
    const firedodo_native::WaterProbeVolumeSnapshot* probeVolume,
    bool probeParallax,
    const firedodo_native::WaterIrradianceArraySnapshot* irradiance,
    const firedodo_native::WaterShadowSnapshot* shadow,
    bool contactShadow)
{
    pollNativeWaterNormalFrameDiagnostic();
    if(mNativeWaterNormalFrameJob) {
        LL_WARNS("Firedodo") << "NativeWaterPresentOnce rejected: background normal-frame job still owns the private renderer." << LL_ENDL;
        return false;
    }
    if(!snapshot.ready() || !view.valid(snapshot.draws().size()) ||
       (optics && !scene) || (lighting && !optics) || (probe && !lighting) ||
       (localProbes && !probe) || (probeVolume && !localProbes) ||
       (probeParallax && !probeVolume) || (irradiance && !probeParallax) ||
       (shadow && !irradiance) || (contactShadow && (!shadow || !shadow->contactShadows())) ||
       (scene && (!scene->ready() || scene->frame()!=snapshot.identity().frame ||
        scene->revision()!=snapshot.identity().revision || scene->width()!=view.width ||
        scene->height()!=view.height)) ||
        (lighting && (!lighting->ready() || lighting->frame()!=snapshot.identity().frame ||
         lighting->revision()!=snapshot.identity().revision)) ||
        (probe && (!probe->ready() || probe->frame()!=snapshot.identity().frame ||
         probe->revision()!=snapshot.identity().revision)) ||
        (localProbes && (!localProbes->ready() ||
         localProbes->frame()!=snapshot.identity().frame ||
         localProbes->revision()!=snapshot.identity().revision)) ||
        (probeVolume && (!probeVolume->ready() ||
         probeVolume->frame()!=snapshot.identity().frame ||
         probeVolume->revision()!=snapshot.identity().revision)) ||
        (irradiance && (!irradiance->ready() ||
         irradiance->frame()!=snapshot.identity().frame ||
         irradiance->revision()!=snapshot.identity().revision)) ||
        (shadow && (!shadow->ready() || shadow->frame()!=snapshot.identity().frame ||
         shadow->revision()!=snapshot.identity().revision)))
    {
        LL_WARNS("Firedodo") << "NativeWaterPresentOnce rejected invalid owned input." << LL_ENDL;
        return false;
    }
    if(!initD3D12Backend() || !mD3D12Device || !mD3D12Queue)
    {
        LL_WARNS("Firedodo") << "NativeWaterPresentOnce rejected unavailable D3D12 backend." << LL_ENDL;
        return false;
    }

    auto* prior=static_cast<NativeSkyDxgiPresentationOwner*>(mNativeNGXSkyPresentation);
    if(prior)
    {
        prior->pumpMessages();
        delete prior;
        mNativeNGXSkyPresentation=nullptr;
    }

    if(!releaseNativeWaterDiagnostic(5000)) return false;
    auto candidate=std::make_unique<NativeWaterDiagnosticOwner>();
    if(scene) candidate->sceneSampling=scene->sampling();
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    firedodo_native::TerrainPipelineConfig config;
    config.layout=firedodo_native::CloudTargetLayout::ViewerHDR;
    config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
    std::string diagnostics;
    HRESULT hr=candidate->renderer.create(device,queue,config,snapshot,&diagnostics,scene,optics,
        lighting,probe,localProbes,probeVolume,probeParallax,irradiance,shadow,contactShadow,false);
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeWaterPresentOnce creation failed hr=0x" << std::hex << hr
            << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    }
    hr=candidate->renderer.record(snapshot,view);
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeWaterPresentOnce recording failed hr=0x" << std::hex << hr
            << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    }
    candidate->frame=snapshot.identity().frame; candidate->revision=snapshot.identity().revision;
    candidate->epoch=snapshot.identity().epoch;
    candidate->width=view.width; candidate->height=view.height;
    hr=candidate->renderer.submit();
    if(FAILED(hr))
    {
        candidate->uncertain=candidate->renderer.poisoned();
        LL_WARNS("Firedodo") << "NativeWaterPresentOnce submission failed hr=0x" << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    candidate->submitted=true;

    auto presentation=std::make_unique<NativeSkyDxgiPresentationOwner>();
    firedodo_native::Extent waterExtent{view.width,view.height};
    hr=presentation->create(queue,waterExtent,false,
        L"Native D3D12 | Water presentation | Esc/close: return to Firestorm",
        L"Native D3D12 | Water presentation complete | Esc/close: return to Firestorm");
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeWaterPresentOnce DXGI presentation creation failed hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        candidate->renderer.wait(5000);
        return false;
    }

    firedodo_native::SdrToneMapConfig toneMap{};
    static LLCachedControl<bool> shouldAutoAdjust(gSavedSettings,
        "RenderSkyAutoAdjustLegacy",false);
    const LLSettingsSky::ptr_t sky=LLEnvironment::instance().getCurrentSky();
    if(sky && sky->getReflectionProbeAmbiance(shouldAutoAdjust())==0.f)
    {
        toneMap.transfer=firedodo_native::SdrTransfer::ViewerLegacyNoPost;
        toneMap.legacyGamma=llclamp(sky->getGamma(),.01f,8.f);
    }
    else
    {
        static LLCachedControl<U32> tonemapTypeSetting(gSavedSettings,"RenderTonemapType",1U);
        if(tonemapTypeSetting()==0U)
        {
            toneMap.transfer=firedodo_native::SdrTransfer::PbrNeutralSrgb;
        }
        else
        {
            toneMap.transfer=firedodo_native::SdrTransfer::AcesHillSrgb;
        }
    }

    auto sdr=std::make_unique<firedodo_native::SdrPresentConsumer>();
    hr=sdr->createForPresent(device,presentation->backbuffer.Get(),presentation->extent,toneMap);
    if(SUCCEEDED(hr))
    {
        hr=sdr->record(candidate->renderer.output(0),candidate->renderer.sceneColorResource());
    }
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeWaterPresentOnce SDR tone mapper failed hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        candidate->renderer.wait(5000);
        return false;
    }

    ID3D12CommandList* lists[]={ sdr->commands() };
    queue->ExecuteCommandLists(1,lists);

    HRESULT presentHr=presentation->present();
    if(FAILED(presentHr))
    {
        LL_WARNS("Firedodo") << "NativeWaterPresentOnce present failed hr=0x"
            << std::hex << presentHr << std::dec << LL_ENDL;
    }

    hr=candidate->renderer.wait(5000);
    if(SUCCEEDED(hr)) candidate->submitted=false;
    else candidate->uncertain=candidate->renderer.poisoned();

    presentation->allowClose();
    presentation->reveal();
    mNativeNGXSkyPresentation=presentation.release();
    mNativeWaterDiagnostic=candidate.release();

    LL_INFOS("Firedodo") << "NativeWaterPresentOnce PASS extent=" << view.width << "x" << view.height
        << " draws=" << snapshot.draws().size() << " vertices=" << snapshot.vertices().size()
        << " indices=" << snapshot.indices().size()
        << " normalTextures=" << snapshot.normalTextures().size()
        << " productionOptics=" << snapshot.parameters().productionOptics
        << " productionLighting=" << snapshot.parameters().productionLighting
        << " contactShadows=" << contactShadow
        << " path=native-water-renderer,sdr-tonemap,isolated-dxgi-window" << LL_ENDL;
    return true;
}

// </FS:Firedodo>
