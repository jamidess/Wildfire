// <FS:Firedodo>
// firedodo_render_bridge_world_diag_internal.h
// Sky, terrain, tree, grass, water, AO, SSR, and PBR diagnostic owners split from firedodo_render_bridge_internal.h (ARCH C7).
// Included via firedodo_render_bridge_internal.h.
#pragma once

// --- Shared block from firedodo_render_bridge.cpp (lines 3226-3445) ---
#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
struct NativeNGXBurstDiagnosticOwner
{
    std::array<std::unique_ptr<firedodo_native::FrameCommands>,3> commands;
};
struct NativeSkyDxgiPresentationOwner
{
    HINSTANCE instance=nullptr;
    HWND window=nullptr;
    bool classRegistered=false;
    bool closeEnabled=true;
    bool gpuRetired=false;
    bool resizePending=false,minimized=false;
    unsigned resizeCount=0;
    std::wstring completedTitle;
    firedodo_native::Extent extent{};
    firedodo_native::Extent pendingExtent{};
    Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> initial;
    Microsoft::WRL::ComPtr<IDXGISwapChain3> swap;
    Microsoft::WRL::ComPtr<ID3D12Resource> backbuffer;

    HRESULT acquireCurrentBackbuffer()
    {
        backbuffer.Reset();
        return swap ? swap->GetBuffer(swap->GetCurrentBackBufferIndex(),
            IID_PPV_ARGS(&backbuffer)) : E_UNEXPECTED;
    }

    static LRESULT CALLBACK windowProc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam)
    {
        auto* owner=reinterpret_cast<NativeSkyDxgiPresentationOwner*>(
            GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(message==WM_NCCREATE)
        {
            owner=static_cast<NativeSkyDxgiPresentationOwner*>(
                reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(owner));
        }
        if(message==WM_CLOSE)
        {
            if(!owner || owner->closeEnabled) DestroyWindow(hwnd);
            return 0;
        }
        if(message==WM_KEYDOWN && wparam==VK_ESCAPE)
        {
            if(!owner || owner->closeEnabled) DestroyWindow(hwnd);
            return 0;
        }
        if(message==WM_SIZE && owner)
        {
            owner->minimized=wparam==SIZE_MINIMIZED;
            if(!owner->minimized)
            {
                const firedodo_native::Extent next{
                    static_cast<unsigned>(LOWORD(lparam)),
                    static_cast<unsigned>(HIWORD(lparam))};
                if(next.valid() && (next.width!=owner->extent.width ||
                    next.height!=owner->extent.height))
                {
                    owner->pendingExtent=next;
                    owner->resizePending=true;
                }
            }
        }
        if(message==WM_NCDESTROY && owner)
        {
            owner->window=nullptr;
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);
        }
        if(message==WM_PAINT)
        {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd,&paint);
            EndPaint(hwnd,&paint);
            return 0;
        }
        return DefWindowProcW(hwnd,message,wparam,lparam);
    }

    HRESULT create(ID3D12CommandQueue* queue,firedodo_native::Extent sourceExtent,
        bool updateSequence=false,const wchar_t* requestedTitle=nullptr,
        const wchar_t* requestedCompletedTitle=nullptr)
    {
        if(!queue || !sourceExtent.valid() || !pfn_CreateDXGIFactory1) return E_INVALIDARG;
        closeEnabled=!updateSequence;
        constexpr wchar_t className[]=L"FiredodoNativeCapturedSkyPreview";
        instance=GetModuleHandleW(nullptr);
        WNDCLASSW windowClass={};
        windowClass.lpfnWndProc=windowProc;
        windowClass.hInstance=instance;
        windowClass.lpszClassName=className;
        windowClass.hCursor=LoadCursor(nullptr,IDC_ARROW);
        if(!RegisterClassW(&windowClass)) return HRESULT_FROM_WIN32(GetLastError());
        classRegistered=true;

        constexpr unsigned maximumWidth=1280,maximumHeight=720;
        const double scale=std::min(static_cast<double>(maximumWidth)/sourceExtent.width,
            static_cast<double>(maximumHeight)/sourceExtent.height);
        extent.width=std::max(1u,static_cast<unsigned>(std::lround(sourceExtent.width*scale)));
        extent.height=std::max(1u,static_cast<unsigned>(std::lround(sourceExtent.height*scale)));
        RECT rectangle={0,0,static_cast<LONG>(extent.width),static_cast<LONG>(extent.height)};
        if(!AdjustWindowRect(&rectangle,WS_OVERLAPPEDWINDOW,FALSE))
            return HRESULT_FROM_WIN32(GetLastError());
        const wchar_t* defaultTitle=updateSequence?
            L"Native D3D12 | 60-frame pipeline-reuse test | Close enabled when complete":
            L"Native D3D12 | Captured sky DLSS | Esc/close: return to Firestorm";
        const wchar_t* title=requestedTitle?requestedTitle:defaultTitle;
        completedTitle=requestedCompletedTitle?requestedCompletedTitle:
            L"Native D3D12 | Captured sky DLSS sequence complete | Esc/close: return to Firestorm";
        window=CreateWindowExW(0,className,title,
            WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,rectangle.right-rectangle.left,
            rectangle.bottom-rectangle.top,nullptr,nullptr,instance,this);
        if(!window) return HRESULT_FROM_WIN32(GetLastError());

        HRESULT hr=pfn_CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        DXGI_SWAP_CHAIN_DESC1 description={};
        description.Width=extent.width;
        description.Height=extent.height;
        description.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        description.SampleDesc.Count=1;
        description.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        description.BufferCount=2;
        description.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
        if(SUCCEEDED(hr)) hr=factory->CreateSwapChainForHwnd(queue,window,&description,
            nullptr,nullptr,&initial);
        if(SUCCEEDED(hr)) hr=initial.As(&swap);
        if(SUCCEEDED(hr)) hr=factory->MakeWindowAssociation(window,DXGI_MWA_NO_ALT_ENTER);
        if(SUCCEEDED(hr)) hr=acquireCurrentBackbuffer();
        return hr;
    }
    HRESULT present() { return swap ? swap->Present(1,0) : E_UNEXPECTED; }
    void reveal()
    {
        if(window)
        {
            ShowWindow(window,SW_SHOWNOACTIVATE);
            SetWindowPos(window,HWND_TOP,0,0,0,0,
                SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
            UpdateWindow(window);
        }
    }
    void allowClose()
    {
        closeEnabled=true;
        if(window) SetWindowTextW(window,completedTitle.c_str());
    }
    void pumpMessages()
    {
        if(!window) return;
        MSG message{};
        while(PeekMessageW(&message,window,0,0,PM_REMOVE))
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    HRESULT prepareForFrame()
    {
        pumpMessages();
        if(!alive()) return HRESULT_FROM_WIN32(ERROR_CANCELLED);
        backbuffer.Reset();
        if(resizePending && !minimized)
        {
            const HRESULT resized=swap->ResizeBuffers(2,pendingExtent.width,
                pendingExtent.height,DXGI_FORMAT_R8G8B8A8_UNORM,0);
            if(FAILED(resized)) return resized;
            extent=pendingExtent;
            resizePending=false;
            ++resizeCount;
        }
        return acquireCurrentBackbuffer();
    }
    bool alive() const { return window && IsWindow(window); }
    ~NativeSkyDxgiPresentationOwner()
    {
        backbuffer.Reset(); swap.Reset(); initial.Reset(); factory.Reset();
        if(window && IsWindow(window)) DestroyWindow(window);
        if(classRegistered) UnregisterClassW(L"FiredodoNativeCapturedSkyPreview",instance);
    }
};
struct NativeNGXSkyDiagnosticOwner
{
    std::unique_ptr<firedodo_native::SceneResolver> resolver;
    std::unique_ptr<firedodo_native::ResolvedSceneQueue> queue;
    firedodo_native::CloudReadback readback;
    firedodo_native::CloudReadback rawSceneReadback;
    std::array<firedodo_native::CloudReadback,
        firedodo_native::SpecialSceneInput::capacity> oracleLayerReadbacks{};
    std::array<firedodo_native::CloudReadbackStats,
        firedodo_native::SpecialSceneInput::capacity> oracleLayerStats{};
    std::array<firedodo_native::SpecialSourceKind,
        firedodo_native::SpecialSceneInput::capacity> oracleLayerKinds{};
    unsigned oracleLayerCount=0;
    std::unique_ptr<firedodo_native::SdrPresentConsumer> presentation;
    std::unique_ptr<NativeSkyDxgiPresentationOwner> dxgiPresentation;
    firedodo_native::CloudReadback presentationReadback;
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> presentationReadAllocator;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> presentationReadList;
    firedodo_native::ResolvedSceneSubmission submission;
    firedodo_native::Submission* timeline=nullptr;
    firedodo_native::Extent render{},output{};
    static constexpr unsigned maximumFrames=60;
    std::array<firedodo_native::CloudReadbackStats,maximumFrames> stats{};
    std::array<firedodo_native::CloudReadbackStats,maximumFrames> presentationStats{};
    std::array<firedodo_native::CloudSdrReadbackStats,maximumFrames> presentationParity{};
    firedodo_native::SdrToneMapConfig toneMap{};
    firedodo_native::CloudReadbackStats rawSceneStats{};
    firedodo_native::Id lastFrame=0;
    unsigned accepted=0,target=1,presentationRebinds=0;
    bool burst=false,visiblePresentation=false,liveSequence=false,reference=false,preClamp=false;
    bool legacySkyDecode=false;
    bool dumpOracle=false;
    bool autoExposure=true,uncertain=false;
    std::string oracleDirectory;
};
#endif

// --- Shared block from firedodo_render_bridge.cpp (lines 4148-5498) ---
struct NativeSkyHazeDiagnosticOwner
{
    firedodo_native::SkyHazeRenderer renderer;
    firedodo_native::CloudOutputSnapshot snapshot;
    firedodo_native::CloudReadback emissiveReadback,composedReadback;
    std::unique_ptr<firedodo_native::CloudCommandContext> consumer;
    std::unique_ptr<firedodo_native::CloudSceneFrame> scene;
    firedodo_native::Id sceneFenceIdentity=0;
    firedodo_native::Id frame=0,revision=0;
    U32 width=0,height=0;
    bool submitted=false,consumerSubmitted=false,paired=false,uncertain=false;
};

struct NativeSkyStarDiagnosticOwner
{
    firedodo_native::SkyStarRenderer renderer;
    firedodo_native::CloudOutputSnapshot snapshot;
    firedodo_native::CloudReadback readback,emissiveReadback,composedReadback;
    std::unique_ptr<firedodo_native::CloudCommandContext> consumer;
    std::unique_ptr<firedodo_native::CloudSceneFrame> scene;
    firedodo_native::Id sceneFenceIdentity=0;
    firedodo_native::Id frame=0,revision=0;
    U32 width=0,height=0;
    bool deferred=false,paired=false,submitted=false,consumerSubmitted=false,uncertain=false;
};

struct NativeSkyBodyDiagnosticOwner
{
    firedodo_native::SkyBodyRenderer renderer;
    firedodo_native::CloudOutputSnapshot snapshot;
    firedodo_native::CloudReadback emissiveReadback,composedReadback;
    std::unique_ptr<firedodo_native::CloudCommandContext> consumer;
    std::unique_ptr<firedodo_native::CloudSceneFrame> scene;
    firedodo_native::Id sceneFenceIdentity=0;
    firedodo_native::Id frame=0,revision=0;
    firedodo_native::SkyBodyKind kind=firedodo_native::SkyBodyKind::Sun;
    U32 width=0,height=0;
    bool paired=false,submitted=false,consumerSubmitted=false,uncertain=false;
};

struct NativeSkyBodyDiagnosticSet
{
    std::array<std::unique_ptr<NativeSkyBodyDiagnosticOwner>,2> owners{};
};

struct NativeAmbientOcclusionCaptureApi
{
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
    decltype(::glGetUniformIndices) glGetUniformIndices=::glGetUniformIndices;
    decltype(::glGetActiveUniformsiv) glGetActiveUniformsiv=::glGetActiveUniformsiv;
    decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
    decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
    decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
    decltype(&::glGetError) glGetError=&::glGetError;
    decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
    decltype(&::glGetDoublev) glGetDoublev=&::glGetDoublev;
    decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
    decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
    decltype(&::glGetTexParameteriv) glGetTexParameteriv=&::glGetTexParameteriv;
    decltype(&::glGetTexParameterfv) glGetTexParameterfv=&::glGetTexParameterfv;
    decltype(&::glGetTexLevelParameteriv) glGetTexLevelParameteriv=&::glGetTexLevelParameteriv;
    decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
    decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
    decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
    decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
    decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
};
struct NativeSystemAvatarShadowCensus
{
    std::size_t draws=0,body=0,hair=0,lashes=0,skirt=0;
};
template<class Snapshot>
inline NativeSystemAvatarShadowCensus countNativeSystemAvatarShadowCasters(const Snapshot& snapshot)
{
    NativeSystemAvatarShadowCensus result;
    for(const auto& draw:snapshot.draws())
    {
        if(!draw.avatarPose.enabled) continue;
        ++result.draws;
        switch(draw.avatarPart)
        {
        case firedodo_native::DirectionalShadowAvatarPart::Body: ++result.body; break;
        case firedodo_native::DirectionalShadowAvatarPart::Hair: ++result.hair; break;
        case firedodo_native::DirectionalShadowAvatarPart::Lashes: ++result.lashes; break;
        case firedodo_native::DirectionalShadowAvatarPart::Skirt: ++result.skirt; break;
        default: break; // Snapshot admission rejects unsupported categories.
        }
    }
    return result;
}
struct NativeAmbientOcclusionCaptureOwner
{
    firedodo_native::Id frame=0;
    firedodo_native::Extent extent;
    bool enabled=false,lightMapHdr=true,rawCaptured=false;
    std::array<bool,2> blurCaptured{{false,false}};
    firedodo_native::AmbientOcclusionParameters parameters;
    firedodo_native::SkyTextureSnapshot noise;
    firedodo_native::ProjectorShadowParameters projectorParameters;
    bool projectorCaptured=false;
    firedodo_native::DirectionalContactShadowParameters directionalContact;
    bool directionalContactCaptured=false;
    std::string directionalContactDiagnostic;
    std::string projectorDiagnostic;
    std::string diagnostic;
    bool matches(U64 candidate,U32 width,U32 height) const
    { return frame==candidate && extent.width==width && extent.height==height; }
    bool ready() const
    { return diagnostic.empty() && rawCaptured && (!enabled ||
        (blurCaptured[0] && blurCaptured[1])) && parameters.valid(); }
};

struct NativeSsrHistoryOwner
{
    std::shared_ptr<firedodo_native::SsrSceneHistory> scene;
    std::array<float,16> modelViewGL{},projectionGL{};
    LLUUID region;
};

struct NativeTerrainDiagnosticOwner
{
    firedodo_native::TerrainRenderer renderer;
    std::array<firedodo_native::CloudReadback,3> readbacks{};
    firedodo_native::CloudReadback depthReadback;
    firedodo_native::TerrainOutputSnapshot outputSnapshot;
    std::unique_ptr<firedodo_native::TerrainSceneFrameOwner> sceneOwner;
    std::unique_ptr<firedodo_native::TerrainDeferredSceneFrame> scene;
    std::unique_ptr<firedodo_native::TerrainLightingDiagnosticFrame> lighting;
    std::unique_ptr<firedodo_native::DirectionalShadowRenderer> directionalShadows;
    std::shared_ptr<firedodo_native::DirectionalShadowVisibilityFrame> directionalVisibility;
    std::unique_ptr<firedodo_native::CloudCommandContext> directionalShadowCommands;
    std::size_t directionalShadowCasterDraws=0;
    NativeSystemAvatarShadowCensus directionalAvatarShadowCasters;
    bool directionalShadowSubmitted=false;
    std::unique_ptr<firedodo_native::ProjectorShadowRenderer> projectorShadows;
    std::array<std::unique_ptr<firedodo_native::ProjectorShadowVisibilityFrame>,2> projectorVisibility;
    std::unique_ptr<firedodo_native::CloudCommandContext> projectorShadowCommands;
    std::size_t projectorShadowCasterDraws=0;
    NativeSystemAvatarShadowCensus projectorAvatarShadowCasters;
    bool projectorShadowSubmitted=false;
    std::shared_ptr<firedodo_native::TerrainSpotProjectorResources> spotProjectors;
    std::shared_ptr<firedodo_native::CloudCommandContext> spotProjectorCommands;
    bool spotProjectorsSubmitted=false;
    std::size_t spotProjectorConsumers=0;
    std::unique_ptr<firedodo_native::OpaqueGeometryFrame> opaqueGeometry;
    std::unique_ptr<firedodo_native::AmbientOcclusionFrame> ambientOcclusion;
    std::unique_ptr<firedodo_native::CloudCommandContext> ambientOcclusionCommands;
    bool ambientOcclusionSubmitted=false;
    std::unique_ptr<firedodo_native::Targets> composedTargets;
    std::unique_ptr<firedodo_native::TerrainLitSceneComposer> composer;
    std::unique_ptr<firedodo_native::CloudCommandContext> sceneCommands;
    firedodo_native::CloudReadback lightingReadback;
    firedodo_native::CloudReadback composedColorReadback,composedDepthReadback,resolvedColorReadback;
#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    std::unique_ptr<firedodo_native::DlssSceneResolver> terrainDlssResolver;
    std::unique_ptr<firedodo_native::ResolvedSceneQueue> terrainDlssQueue;
    firedodo_native::ResolvedSceneSubmission terrainDlssSubmission;
    firedodo_native::Submission* terrainDlssTimeline=nullptr;
    std::unique_ptr<firedodo_native::SdrPresentConsumer> terrainDlssSdr;
    std::unique_ptr<NativeSkyDxgiPresentationOwner> terrainDlssPresentation;
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> terrainDlssSdrReadAllocator;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> terrainDlssSdrReadList;
#endif
    firedodo_native::CloudReadback terrainDlssReadback,terrainDlssSdrReadback;
    firedodo_native::TerrainLightingParameters lightingParameters;
    firedodo_native::TerrainPbrLightingSnapshot pbrLighting;
    firedodo_native::TerrainPbrLightingSnapshot nativeOpaquePbrLighting;
    firedodo_native::ReflectionProbeGpuSourceInputs nativeOpaqueInputs;
    std::shared_ptr<const firedodo_native::ReflectionProbePublishedGeneration> nativeOpaquePublication;
    bool nativeSceneProbesRequested=false,nativeSceneProbesRejected=false;
    firedodo_native::NativeProbeOrdinaryResolution nativeSceneProbes;
    std::vector<std::uint8_t> nativeSceneProbeUniformBytes;
    U64 nativeSceneProbeBackendEpoch=0;
    std::array<float,16> nativeSceneProbeProjection{};
    float nativeSceneProbeMaxLod=0;
    bool nativeSceneProbeSpecularOcclusion=false;
    std::size_t nativeSceneProbeProviders=0;
    std::uint64_t nativeSceneProbeBankBytes=0;
    std::shared_ptr<firedodo_native::NativeOrdinaryProbeResources> nativeSceneFinalProbes;
    std::size_t nativeOpaqueProbeConsumers=0;
    std::size_t nativeAlphaProbeConsumers=0;
    std::uint32_t class2SkyObserved=0;
    bool class2SkyRejected=false;
    firedodo_native::AlphaProbeSnapshot simpleSpatialProbes;
    firedodo_native::PbrProbeSnapshot pbrSpatialProbes;
    std::unique_ptr<firedodo_native::OrderedAlphaSceneRecording> preWaterAlpha,postWaterAlpha,opaqueGlow;
    std::unique_ptr<firedodo_native::FullbrightShinySceneRecorder> opaqueFullbrightShiny;
    std::unique_ptr<firedodo_native::PostBumpSceneRecorder> opaquePostBump;
    std::unique_ptr<firedodo_native::FullbrightSceneRecorder> opaqueFullbright,opaqueFullbrightMask;
    std::unique_ptr<firedodo_native::PostDeferredBumpSequence> opaqueBumpSequence;
    std::unique_ptr<firedodo_native::AlphaBlendSceneRecorder> avatarAlpha;
    std::size_t avatarAlphaHairDraws=0,avatarAlphaLashDraws=0,avatarAlphaSkirtDraws=0;
    std::size_t avatarAlphaDepthOnlyDraws=0,avatarAlphaRgbOnlyDraws=0;
    std::shared_ptr<firedodo_native::WaterExclusionRenderer> waterExclusion;
    std::shared_ptr<firedodo_native::WaterHazeRenderer> waterHaze;
    bool waterHazeEnabled=false;
    int waterHazeAboveWater=1;
    std::size_t waterHazeDraws=0;
    std::unique_ptr<firedodo_native::NativeWaterSceneRecorder> nativeWater;
    std::unique_ptr<firedodo_native::NativeWaterOpaqueHazeRecording> opaqueWaterHaze;
    std::size_t opaqueGlowPbrDraws=0,opaqueGlowRiggedDraws=0;
    std::size_t legacyDirectionalShadowDraws=0;
    std::size_t pbrDirectionalShadowDraws=0;
    std::size_t pbrSpatialReflectionDraws=0,riggedPbrSpatialReflectionDraws=0;
    std::size_t pbrSsrDraws=0,riggedPbrSsrDraws=0;
    std::size_t pbrSsrPreWaterDraws=0,pbrSsrPostWaterDraws=0;
    std::size_t legacySsrDraws=0,riggedLegacySsrDraws=0;
    std::size_t legacySsrPreWaterDraws=0,legacySsrPostWaterDraws=0;
    std::size_t opaqueLegacySsrLayers=0,opaqueLegacySsrDraws=0,opaqueLegacySsrRiggedDraws=0;
    std::size_t legacySpatialReflectionDraws=0,riggedLegacySpatialReflectionDraws=0;
    std::size_t legacySpatialPreWaterDraws=0,legacySpatialPostWaterDraws=0;
    std::size_t opaqueLegacySpatialReflectionLayers=0,opaqueLegacySpatialReflectionDraws=0;
    std::size_t opaqueRiggedLegacySpatialReflectionDraws=0;
    std::size_t opaqueSimpleDiffuseLayers=0,opaqueSimpleDiffuseDraws=0,opaqueRiggedSimpleDiffuseDraws=0;
    std::size_t opaqueSimpleDiffuseMaskDraws=0,opaqueSimpleDiffuseSpatialLayers=0;
    std::size_t opaqueSimpleShinyLayers=0,opaqueSimpleShinyDraws=0,opaqueRiggedSimpleShinyDraws=0;
    std::size_t opaqueSimpleShinySpatialLayers=0,opaqueSimpleShinySpatialDraws=0;
    std::size_t opaqueSimpleShinySsrLayers=0,opaqueSimpleShinySsrDraws=0,opaqueRiggedSimpleShinySsrDraws=0;
    std::size_t opaquePbrSpatialReflectionLayers=0,opaquePbrSpatialReflectionDraws=0,opaqueRiggedPbrSpatialReflectionDraws=0;
    std::size_t simpleDirectionalShadowDraws=0,particleDirectionalShadowDraws=0;
    std::size_t simpleLocalLightDraws=0,simpleSpotLightDraws=0;
    std::size_t simpleActiveLocalLights=0,riggedSimpleLocalLightDraws=0;
    std::size_t simpleDefaultIrradianceDraws=0,riggedSimpleDefaultIrradianceDraws=0;
    std::size_t simpleSpatialIrradianceDraws=0,riggedSimpleSpatialIrradianceDraws=0;
    std::unique_ptr<firedodo_native::BloomSceneRecorder> bloom;
    std::shared_ptr<firedodo_native::ExposureSceneRecorder> exposure;
    firedodo_native::CloudReadback exposureReadback;
    firedodo_native::DeferredSkyColorPolicy deferredSkyPolicy;
    firedodo_native::WaterAbsorptionSnapshot waterAbsorption;
    Microsoft::WRL::ComPtr<ID3D12Resource> stagedWater;
    bool hasPbr=false,emissive=false;
    std::size_t terrainPbrDrawCount=0,terrainPbrMaterialBatchCount=0;
    bool terrainPbrSpatialReflection=false;
    firedodo_native::SsrInput ssrInput;
    std::unique_ptr<NativeSsrHistoryOwner> ssrCandidate;
    std::array<float,16> ssrModelViewGL{},ssrProjectionGL{};
    LLUUID ssrRegion;
    bool ssrRequested=false,terrainSsr=false;
    std::size_t opaqueSsrLayers=0,opaqueSsrDraws=0,opaqueSsrRiggedDraws=0;
    firedodo_native::Id frame=0,revision=0;
    U32 width=0,height=0;
    bool submitted=false,sceneSubmitted=false,sunShadowPending=false;
    bool ambientOcclusionPending=false,pointLightsPending=false,spotLightsPending=false;
    bool compositionPending=false,resolvePending=false,dlssPending=false,dlssSdrPending=false;
    bool dlssPresentPending=false,skyTerrainPresentPending=false;
    bool uncertain=false;
};

inline bool nativeSceneProbeScopeCurrent(const NativeTerrainDiagnosticOwner& owner,
    ID3D12Device* device,ID3D12CommandQueue* queue,U64 backendEpoch)
{
    using namespace firedodo_native;
    static LLCachedControl<bool> sSceneProbes(gSavedSettings, "RenderExperimentalD3D12NativeSceneProbes", false);
    if(!owner.nativeSceneProbesRequested || owner.nativeSceneProbesRejected ||
        !sSceneProbes() || !LLPipeline::sReflectionProbesEnabled || gCubeSnapshot ||
        LLPipeline::sReflectionRender || LLPipeline::sShadowRender || LLPipeline::sRenderingHUDs || LLPipeline::sImpostorRender ||
        !owner.nativeSceneProbes.ready() || owner.nativeSceneProbeBackendEpoch!=backendEpoch ||
        owner.nativeSceneProbes.device.Get()!=device || owner.nativeSceneProbes.queue.Get()!=queue ||
        owner.nativeSceneProbes.selection.spatial.probeLevel()!=static_cast<U32>(LLPipeline::sReflectionProbeLevel) ||
        !gPipeline.mReflectionMapManager.firedodoOrdinarySelectionCurrent(owner.nativeSceneProbes.selection,
            owner.nativeSceneProbeUniformBytes))return false;
    for(unsigned lane=0;lane<16;++lane)
        if(owner.nativeSceneProbes.selection.view[lane]!=static_cast<float>(gGLModelView[lane]))return false;
    const auto projection=get_current_projection();
    for(unsigned lane=0;lane<16;++lane)
        if(owner.nativeSceneProbeProjection[lane]!=glm::value_ptr(projection)[lane])return false;
    return true;
}

inline std::shared_ptr<firedodo_native::NativeOrdinaryProbeResources> nativeSceneProbeResources(
    NativeTerrainDiagnosticOwner& owner,ID3D12Device* device,ID3D12CommandQueue* queue,U64 backendEpoch,
    std::string& diagnostic,bool finalComposition=false)
{
    using namespace firedodo_native;
    if(!nativeSceneProbeScopeCurrent(owner,device,queue,backendEpoch))
        {diagnostic="ordinary-native-probe-provider-manager-camera-or-selection-changed";return {};}
    if(finalComposition && owner.nativeSceneFinalProbes)return owner.nativeSceneFinalProbes;
    // This is a bounded logical packed-bank pressure limit. It does not claim
    // to measure driver heap residency, resource alignment or all scene memory.
    constexpr std::uint64_t limit=256ull*1024*1024;
    std::uint64_t bytes=0;
    const auto add=[&](std::uint64_t count,std::uint64_t stride) {
        if(!stride || bytes>limit || count>(limit-bytes)/stride)return false;
        bytes+=count*stride;return true;};
    const auto& selection=owner.nativeSceneProbes.selection;
    const auto& rad=owner.nativeSceneProbes.elements[0].publication.radiance;
    const auto format=rad.srv().Format;
    const std::uint64_t texelBytes=format==DXGI_FORMAT_R16G16B16A16_FLOAT?8:
        (format==DXGI_FORMAT_R11G11B10_FLOAT || format==DXGI_FORMAT_R8G8B8A8_UNORM)?4:0;
    const auto rows=selection.spatial.cubeIndices().size();
    bool bounded=texelBytes && rows && rad.info().mipLevels<=16 &&
        add(selection.spatial.volumeBytes().size(),1) &&
        add(WaterProbeVolumeBuffer::byteSize,1) && add(1,65536);
    for(unsigned mip=0;bounded && rows>1 && mip<rad.info().mipLevels;++mip)
    {
        const std::uint64_t side=(std::max)(1u,rad.info().extent.width>>mip);
        bounded=add(side*side*6,texelBytes*static_cast<std::uint64_t>(rows-1));
    }
    bounded=bounded && add(16u*16u*6u,texelBytes*static_cast<std::uint64_t>(rows)) &&
        owner.nativeSceneProbeBankBytes<=limit && bytes<=limit-owner.nativeSceneProbeBankBytes;
    if(!bounded){diagnostic="ordinary-native-probe-packed-bank-limit-256MiB";return {};}
    auto resources=std::make_shared<NativeOrdinaryProbeResources>();
    const HRESULT hr=resources->create(device,queue,owner.nativeSceneProbes.selection,owner.nativeSceneProbes.elements);
    if(FAILED(hr)){diagnostic="ordinary-native-probe-bank-create";return {};}
    owner.nativeSceneProbeBankBytes+=bytes;++owner.nativeSceneProbeProviders;
    if(finalComposition)owner.nativeSceneFinalProbes=resources;
    return resources;
}

inline bool captureNativeSceneProbeSelection(NativeTerrainDiagnosticOwner& owner,
    NativeLocalProbeUpdateOwner* source,ID3D12Device* device,ID3D12CommandQueue* queue,U64 backendEpoch,
    const void* provider,U64 frame,GLuint program)
{
    using namespace firedodo_native;
    if(!owner.nativeSceneProbesRequested)return true;
    const auto fail=[&](const std::string& reason){
        owner.nativeSceneProbesRejected=true;
        const char* bankState=!source?"missing":source->invalidated?"invalidated":!source->registry?"no-registry":"active";
        const std::size_t completeRows=source && source->registry?source->registry->completeSize():0;
        const std::size_t bootstrapRows=source && source->registry?source->registry->bootstrapSize():0;
        const Id nextSerial=source && source->schedule.next()?source->schedule.next()->sourceSerial:0;
        const std::size_t rejectedCaptures=source?source->schedule.rejectedCount():0;
        LL_WARNS("Firedodo") << "NativeSceneProbeSelection FAIL frame=" << frame << " reason=" << reason
            << " bankState=" << bankState << " completeRows=" << completeRows
            << " bootstrapRows=" << bootstrapRows << " nextSerial=" << nextSerial
            << " rejectedCaptures=" << rejectedCaptures
            << " probeImageImports=0 bootstrapFallback=0 sourceDomainRelabels=0" << LL_ENDL;return false;};
    if(owner.nativeSceneProbes.ready())return nativeSceneProbeScopeCurrent(owner,device,queue,backendEpoch);
    if(owner.nativeSceneProbesRejected || !source || source->invalidated || !source->registry ||
        source->device!=device || source->queue!=queue || !nativeProbeSourceUpdatesRequested() ||
        gCubeSnapshot || !LLPipeline::sReflectionProbesEnabled || !gDeferredSoftenProgram.isComplete() ||
        program!=gDeferredSoftenProgram.mProgramObject || LLGLSLShader::sCurBoundShaderPtr!=&gDeferredSoftenProgram)
        return fail("native-completed-bank-or-main-soften-unavailable");
    try
    {
        const auto level=LLPipeline::sReflectionProbeLevel;
        if(level<1 || level>3)return fail("native-completed-bank-requires-probe-level-one-to-three");
        std::string linked;
        const auto own=gDeferredSoftenProgram.mDefines.find("REFMAP_LEVEL");
        if(own!=gDeferredSoftenProgram.mDefines.end())linked=own->second;
        else {const auto global=LLGLSLShader::sGlobalDefines.find("REFMAP_LEVEL");
            if(global!=LLGLSLShader::sGlobalDefines.end())linked=global->second;}
        if(linked!=std::to_string(level) || !gDeferredSoftenProgram.mFeatures.hasReflectionProbes)
            return fail("native-completed-bank-linked-probe-profile");
        if(!glGetUniformIndices || !glGetActiveUniformsiv || !glGetUniformLocation || !glGetUniformfv ||
            !glGetUniformiv || !glGetUniformBlockIndex || !glGetProgramiv)
            return fail("native-completed-bank-missing-linked-observer-entry");
        GLint currentProgram=0,linkedProgram=0;glGetIntegerv(GL_CURRENT_PROGRAM,&currentProgram);
        glGetProgramiv(program,GL_LINK_STATUS,&linkedProgram);
        if(currentProgram<=0 || static_cast<GLuint>(currentProgram)!=program || !linkedProgram || glGetError()!=GL_NO_ERROR)
            return fail("native-completed-bank-current-linked-program");
        auto& manager=gPipeline.mReflectionMapManager;const auto& data=manager.firedodoProbeData();
        if(data.heroProbeCount)return fail("native-completed-bank-hero-probe-profile-unsupported");
        struct Api {
            decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
            decltype(::glGetActiveUniformBlockiv) glGetActiveUniformBlockiv=::glGetActiveUniformBlockiv;
            decltype(::glGetIntegeri_v) glGetIntegeri_v=::glGetIntegeri_v;
            decltype(::glGetInteger64i_v) glGetInteger64i_v=::glGetInteger64i_v;
            decltype(::glGetNamedBufferParameteriv) glGetNamedBufferParameteriv=::glGetNamedBufferParameteriv;
            decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
            decltype(::glGetUniformIndices) glGetUniformIndices=::glGetUniformIndices;
            decltype(::glGetActiveUniformsiv) glGetActiveUniformsiv=::glGetActiveUniformsiv;
            decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
            decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
            decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
            decltype(&::glGetError) glGetError=&::glGetError;
        } api;
        ProbeUniformBufferObservation binding;std::string diagnostic;
        if(!captureProbeUniformBufferBinding(api,program,glGetUniformBlockIndex(program,"ReflectionProbes"),
            manager.firedodoProbeUniformBufferName(),sizeof(data),binding,diagnostic))return fail(diagnostic);
        ProbeOrdinarySelectionObservation selection;std::array<float,16> view{};
        std::array<float,9> environment{{gGLModelView[0],gGLModelView[1],gGLModelView[2],
            gGLModelView[4],gGLModelView[5],gGLModelView[6],gGLModelView[8],gGLModelView[9],gGLModelView[10]}};
        const auto uniform=[&](const char* name,GLenum expected)->GLint {
            GLuint index=GL_INVALID_INDEX;glGetUniformIndices(program,1,&name,&index);
            if(index==GL_INVALID_INDEX)return -1;
            GLint type=0,count=0;glGetActiveUniformsiv(program,1,&index,GL_UNIFORM_TYPE,&type);
            glGetActiveUniformsiv(program,1,&index,GL_UNIFORM_SIZE,&count);
            return type==static_cast<GLint>(expected) && count==1?glGetUniformLocation(program,name):-1;
        };
        const auto mirrorAt=uniform("has_planar_mirror",GL_INT);GLint mirror=0;
        if(mirrorAt>=0)glGetUniformiv(program,mirrorAt,&mirror);
        if(mirror)return fail("native-completed-bank-planar-mirror-unsupported");
        std::array<float,9> environmentGL{};
        const auto envAt=uniform("env_mat",GL_FLOAT_MAT3),lodAt=uniform("max_probe_lod",GL_FLOAT);
        const auto specularAt=uniform("use_specular_occlusion",GL_INT);GLint specular=-1;float maximumLod=-1;
        if(envAt<0 || lodAt<0 || specularAt<0)return fail("native-completed-bank-linked-scalar-layout");
        glGetUniformfv(program,envAt,environmentGL.data());glGetUniformfv(program,lodAt,&maximumLod);
        glGetUniformiv(program,specularAt,&specular);
        for(unsigned row=0;row<3;++row)for(unsigned column=0;column<3;++column)
            if(environment[row*3+column]!=environmentGL[column*3+row])return fail("native-completed-bank-linked-camera-rotation");
        if((specular!=0 && specular!=1) || glGetError()!=GL_NO_ERROR)
            return fail("native-completed-bank-linked-scalar-values");
        for(unsigned lane=0;lane<16;++lane)view[lane]=static_cast<float>(gGLModelView[lane]);
        std::vector<std::uint8_t> bytes;
        if(!manager.firedodoCaptureOrdinarySelection(frame,static_cast<U32>(level),view,environment,selection,bytes))
            return fail("native-completed-bank-unsettled-or-invalid-main-selection");
        NativeProbeOrdinaryResolution resolved;
        const auto check=source->registry->resolveOrdinary(selection,resolved,&diagnostic);
        if(check!=NativeProbeRegistryCheck::Ready)return fail(diagnostic.empty()?"native-completed-selected-bank-incomplete":diagnostic);
        const auto& defaults=resolved.elements[0].publication;
        if(maximumLod!=static_cast<float>(defaults.witness->config.radianceMipLevels()-1))
            return fail("native-completed-bank-linked-mip-profile");
        if(defaults.witness->identity.provider!=reinterpret_cast<std::uintptr_t>(provider))
            return fail("native-completed-bank-provider-changed");
        owner.nativeOpaqueInputs.radiance=defaults.radiance;owner.nativeOpaqueInputs.irradiance=defaults.irradiance;
        const auto& global=selection.spatial.volume().influences()[0];
        owner.nativeOpaqueInputs.radianceScale=global.parameters[1];owner.nativeOpaqueInputs.irradianceScale=global.parameters[0];
        owner.nativeOpaquePublication=defaults.witness;owner.nativeSceneProbes=std::move(resolved);
        owner.nativeSceneProbeUniformBytes=std::move(bytes);owner.nativeSceneProbeBackendEpoch=backendEpoch;
        owner.nativeSceneProbeMaxLod=maximumLod;owner.nativeSceneProbeSpecularOcclusion=specular!=0;
        const auto projection=get_current_projection();
        std::copy_n(glm::value_ptr(projection),16,owner.nativeSceneProbeProjection.begin());
        LL_INFOS("Firedodo") << "NativeSceneProbeSelection FROZEN frame=" << frame
            << " revision=" << selection.revision << " rows=" << selection.rows.size()
            << " managerEpoch=" << selection.managerEpoch << " defaultGeneration=" << defaults.witness->generation
            << " probeImageImports=0 bootstrapRows=0 sourceDomainRelabels=0" << LL_ENDL;
        return nativeSceneProbeScopeCurrent(owner,device,queue,backendEpoch);
    }
    catch(...){return fail("native-completed-bank-selection-exception");}
}

// Preview history is full native render-resolution HDR + final scene depth.
// It is deliberately separate from the viewer's last OpenGL frame and from
// DLSS history. First/reset preview seeds it; later native previews consume it.
inline bool captureNativeSsrInput(NativeTerrainDiagnosticOwner& owner,void*& storage,
    ID3D12Device* device,std::string& diagnostics)
{
    diagnostics.clear();
    auto* prior=static_cast<NativeSsrHistoryOwner*>(storage);
    owner.ssrInput={}; owner.terrainSsr=false;
    owner.opaqueSsrLayers=owner.opaqueSsrDraws=owner.opaqueSsrRiggedDraws=0;
    owner.legacySsrDraws=owner.riggedLegacySsrDraws=0;
    owner.legacySsrPreWaterDraws=owner.legacySsrPostWaterDraws=0;
    owner.opaqueLegacySsrLayers=owner.opaqueLegacySsrDraws=owner.opaqueLegacySsrRiggedDraws=0;
    if(!owner.ssrRequested)
    {
        delete prior; storage=nullptr;
        return true;
    }
    // Stock copies into UNORM when HDR is disabled. This first native SSR
    // stage retains physical HDR16F history and must not silently claim that
    // quantized/clamped history-copy path is equivalent.
    if(gGLManager.mGLVersion<=4.05f || !gSavedSettings.getBOOL("RenderHDREnabled"))
    { diagnostics="native-ssr-requires-hdr-history"; return false; }
    const auto projection=get_current_projection();
    std::memcpy(owner.ssrProjectionGL.data(),glm::value_ptr(projection),sizeof(owner.ssrProjectionGL));
    for(unsigned index=0;index<16;++index) owner.ssrModelViewGL[index]=gGLModelView[index];
    owner.ssrRegion=gAgent.getRegion()?gAgent.getRegion()->getRegionID():LLUUID::null;
    firedodo_native::SsrParameters parameters;
    // Original GL column-major bytes represent the transposed matrix when
    // consumed by a row-vector mul against row-major HLSL constants.
    parameters.projection=owner.ssrProjectionGL;
    parameters.inverseProjection=firedodo_native::terrainLightingInverseProjection(owner.ssrProjectionGL);
    struct Api
    {
        decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
        decltype(::glGetUniformIndices) glGetUniformIndices=::glGetUniformIndices;
        decltype(::glGetActiveUniformsiv) glGetActiveUniformsiv=::glGetActiveUniformsiv;
        decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
        decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
        decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
        decltype(::glGetIntegeri_v) glGetIntegeri_v=::glGetIntegeri_v;
        decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
        decltype(&::glGetError) glGetError=&::glGetError;
    } api;
    const auto program=gDeferredSoftenProgram.mProgramObject;
    if(!gDeferredSoftenProgram.isComplete() ||
       !firedodo_native::captureSsrControls(api,program,owner.frame,{owner.width,owner.height},parameters,&diagnostics) ||
       !firedodo_native::captureSsrSamplerBindings(api,program,&diagnostics) ||
       !gPipeline.mSceneMap.getNumTextures() || !gPipeline.mSceneMap.getDepth() ||
       !firedodo_native::captureSsrSamplerMetadata(api,gPipeline.mSceneMap.getTexture(0),
           gPipeline.mSceneMap.getDepth(),parameters,&diagnostics))
    {
        if(diagnostics.empty()) diagnostics="missing-effective-ssr-program-or-scene-metadata";
        return false;
    }
    const char* reset="first-native-preview";
    if(prior)
    {
        if(!prior->scene || !prior->scene->valid() || !prior->scene->matchesDevice(device)) reset="device-or-source";
        else if(prior->scene->extent().width!=owner.width || prior->scene->extent().height!=owner.height) reset="extent";
        else if(prior->scene->frame()>=owner.frame) reset="frame-order";
        else if(prior->projectionGL!=owner.ssrProjectionGL) reset="projection";
        else if(prior->region!=owner.ssrRegion) reset="region";
        else reset=nullptr;
        if(reset) { delete prior; prior=nullptr; storage=nullptr; }
    }
    if(prior)
    {
        const auto inverseDelta=glm::make_mat4(prior->modelViewGL.data())*
            glm::inverse(glm::make_mat4(owner.ssrModelViewGL.data()));
        std::memcpy(parameters.inverseModelViewDelta.data(),glm::value_ptr(inverseDelta),sizeof(parameters.inverseModelViewDelta));
        owner.ssrInput.history=prior->scene;
    }
    owner.ssrInput.parameters=parameters;
    if(!parameters.valid() || (prior && !owner.ssrInput.validFor(owner.frame,{owner.width,owner.height})))
    { diagnostics="invalid-native-ssr-camera-or-history"; return false; }
    LL_INFOS("Firedodo") << "NativeSSRParameters PASS frame=" << owner.frame
        << " sourceFrame=" << (prior?prior->scene->frame():0)
        << " historyMode=" << (prior?"previous-native-preview":"seed-native-preview")
        << " nonconsecutivePreviewHistory=1 reset=" << (reset?reset:"none")
        << " iterations=" << parameters.iterationCount << " rays=" << parameters.glossySampleCount
        << " rayStep=" << parameters.rayStep << " distanceBias=" << parameters.distanceBias
        << " depthRejectBias=" << parameters.depthRejectBias
        << " adaptiveMultiplier=" << parameters.adaptiveStepMultiplier
        << " colorLinear=" << parameters.colorLinear << " depthLinear=" << parameters.depthLinear
        << " colorWrap=" << static_cast<unsigned>(parameters.colorWrapU) << ',' << static_cast<unsigned>(parameters.colorWrapV)
        << " depthWrap=" << static_cast<unsigned>(parameters.depthWrapU) << ',' << static_cast<unsigned>(parameters.depthWrapV)
        << " poisson=owned-linked128 sceneImageReadbacks=0" << LL_ENDL;
    return true;
}

struct NativeTreeDiagnosticOwner
{
    firedodo_native::TreeRenderer renderer;
    std::array<firedodo_native::CloudReadback,3> readbacks{};
    firedodo_native::CloudReadback depthReadback;
    firedodo_native::TerrainOutputSnapshot outputSnapshot;
    std::unique_ptr<firedodo_native::TerrainSceneFrameOwner> sceneOwner;
    std::unique_ptr<firedodo_native::TerrainDeferredSceneFrame> scene;
    std::unique_ptr<firedodo_native::TerrainLightingDiagnosticFrame> lighting;
    std::shared_ptr<firedodo_native::DirectionalShadowVisibilityFrame> directionalVisibility;
    std::unique_ptr<firedodo_native::Targets> composedTargets;
    std::unique_ptr<firedodo_native::TerrainLitSceneComposer> composer;
    std::unique_ptr<firedodo_native::CloudCommandContext> sceneCommands;
    firedodo_native::CloudReadback lightingReadback,composedColorReadback,composedDepthReadback;
    firedodo_native::Id frame=0,revision=0;
    U32 width=0,height=0;
    bool submitted=false,sceneSubmitted=false,uncertain=false;
};

// One explicit standalone packet globally; no scene/presentation admission.
struct NativeRetainedGrassOnceOwner
{
    firedodo_native::RetainedGrassOnceJob job;
    firedodo_native::RetainedOnceKey key{};
    void* device=nullptr; void* queue=nullptr;
    U64 cacheInstallSerial=0,lastFrame=~U64(0),sourceFrame=0;
    S32 windowWidth=0,windowHeight=0;
    firedodo_native::NativeOnceResult logged=firedodo_native::NativeOnceResult::Inactive;
    bool retiring=false;
    bool textureMipGeneration=false; // Latched at admission; setting changes affect the next job.
    bool textureMipSampling=false; // Explicit GeneratedTrilinear policy for captured Linear only.
    bool reuseCopySource=false; // Latched; exact published COPY source, no private reupload.
    bool reuseMipOutput=false; // One bounded prior-packet memo; independent per-job DIRECT domain.
};

struct NativeGrassDiagnosticOwner
{
    firedodo_native::GrassRenderer renderer;
    // Textured geometry shares deferred ownership and composition, while PBR
    // retains its own rasterizer and four material attachments.
    std::unique_ptr<firedodo_native::PbrMeshRenderer> pbrRenderer;
    std::unique_ptr<firedodo_native::LegacyMaterialRenderer> legacyRenderer;
    std::unique_ptr<firedodo_native::BumpRenderer> bumpRenderer;
    std::unique_ptr<firedodo_native::AvatarRenderer> avatarRenderer;
    std::unique_ptr<firedodo_native::NativeImpostorBillboardFrame> impostorRenderer;
    std::unique_ptr<firedodo_native::NativeImpostorSourceObservation> impostorObservation;
    std::string impostorObservationDirectory;
    std::size_t impostorDrawCount=0,impostorDepthDrawCount=0;
    bool nativeSceneImpostorCompatible=false;
    std::size_t avatarBodyDrawCount=0,avatarRigidDrawCount=0,avatarClothDrawCount=0;
    bool legacyMasked=false;
    std::array<firedodo_native::CloudReadback,3> readbacks{};
    firedodo_native::CloudReadback depthReadback;
    firedodo_native::TerrainOutputSnapshot outputSnapshot;
    std::unique_ptr<firedodo_native::TerrainSceneFrameOwner> sceneOwner;
    std::unique_ptr<firedodo_native::TerrainDeferredSceneFrame> scene;
    std::unique_ptr<firedodo_native::TerrainLightingDiagnosticFrame> lighting;
    std::shared_ptr<firedodo_native::DirectionalShadowVisibilityFrame> directionalVisibility;
    std::unique_ptr<firedodo_native::CloudCommandContext> sceneCommands;
    firedodo_native::CloudReadback lightingReadback;
    firedodo_native::CloudReadback emissiveReadback;
    firedodo_native::CloudReadback directionalVisibilityReadback;
    firedodo_native::Id frame=0,revision=0;
    U32 width=0,height=0;
    bool submitted=false,sceneSubmitted=false,uncertain=false;
    firedodo_native::TexturedMeshMode mode=firedodo_native::TexturedMeshMode::GrassMask;
    firedodo_native::PbrMeshMode pbrMode=firedodo_native::PbrMeshMode::Opaque;
    std::size_t pbrDrawCount=0,pbrRiggedDrawCount=0;
    std::size_t legacyDrawCount=0,legacyRiggedDrawCount=0;
    std::size_t simpleDrawCount=0,simpleRiggedDrawCount=0;
    std::size_t simpleShinyDrawCount=0,simpleShinyRiggedDrawCount=0;
    bool systemAvatar() const { return avatarRenderer!=nullptr || impostorRenderer!=nullptr; }
    bool pbrMesh() const { return pbrRenderer!=nullptr; }
    bool legacyMaterial() const { return legacyRenderer!=nullptr || bumpRenderer!=nullptr; }
    std::uint32_t coverage() const
    {
        if(systemAvatar()) return firedodo_native::Opaque|firedodo_native::Alpha;
        if(legacyMaterial()) return firedodo_native::Opaque|(legacyMasked?firedodo_native::Alpha:0u);
        if(pbrMesh()) return firedodo_native::Opaque|firedodo_native::Pbr|
            (pbrMode==firedodo_native::PbrMeshMode::AlphaMask?firedodo_native::Alpha:0u);
        return firedodo_native::Opaque|
            (mode==firedodo_native::TexturedMeshMode::OpaqueSimple?0u:firedodo_native::Alpha);
    }
};

struct NativeWaterDiagnosticOwner
{
    firedodo_native::WaterRenderer renderer;
    std::array<firedodo_native::CloudReadback,3> readbacks{};
    std::array<firedodo_native::CloudReadback,firedodo_native::WaterTermTargets::planeCount> termReadbacks{};
    bool terms=false;
    firedodo_native::WaterSnapshot waveSource;
    firedodo_native::WaterFrameView waveView;
    firedodo_native::WaterSparseReadback waveReadback;
    firedodo_native::WaterSparseReadback samplingReadback;
    firedodo_native::WaterSparseReadback refractionReadback;
    firedodo_native::WaterSparseReadback reconstructionReadback;
    firedodo_native::WaterSparseReadback foldedReadback;
    firedodo_native::CloudReadback foldedLocationReadback;
    // Original replay control copies remain owned even on an uncertain wait.
    std::array<firedodo_native::CloudReadback,2> originalReplayReadbacks;
    // Guard-only candidate: reuse nine copies ONLY after retirement. Original
    // three MRTs, five terms and D32 remain immutable in their initial owners.
    std::array<firedodo_native::CloudReadback,9> guardCandidateReadbacks;
    // Retain private frame PSOs/root/heap/packet through unknown fences.
    std::unique_ptr<firedodo_native::WaterNormalFrameDiagnostic> normalFramePass;
    // Retired immutable original-body delta images; survive unknown fences in
    // the same owner as all private companion destinations.
    std::array<firedodo_native::CloudReadback,9> waveDeltaReferenceReadbacks;
    // Tiny term copies for a one-pixel normal counterfactual. Primary/D32
    // copies reuse retired guardCandidateReadbacks[0..3], never in flight.
    firedodo_native::WaterSparseReadback normalLiteralTerms;
    std::array<firedodo_native::CloudReadback,2> observerFactorReadbacks;
    std::array<firedodo_native::CloudReadback,2> observerPrecisionBaselineReadbacks;
    std::array<firedodo_native::CloudReadback,2> observerWavePrecisionBaselineReadbacks;
    std::array<firedodo_native::CloudReadback,2> observerNormalizedWavePrecisionBaselineReadbacks;
    std::array<firedodo_native::CloudReadback,2> observerSurfaceNormalPrecisionBaselineReadbacks;
    std::array<firedodo_native::CloudReadback,2> observerViewVectorPrecisionBaselineReadbacks;
    std::array<firedodo_native::CloudReadback,2> observerWorldViewPrecisionBaselineReadbacks;
    std::array<firedodo_native::CloudReadback,2> observerOutputFieldOrderBaselineReadbacks;
    std::array<firedodo_native::CloudReadback,2> observerNormalGradientBaselineReadbacks;
    std::array<firedodo_native::CloudReadback,2> observerNormalSamplePrecisionBaselineReadbacks;
    std::array<firedodo_native::CloudReadback,2> observerShorelineMadBaselineReadbacks;
    std::array<std::array<firedodo_native::CloudReadback,2>,2> observerLightProductBaselineReadbacks;
    std::array<firedodo_native::CloudReadback,2> observerNoExportsBaselineReadbacks;
    firedodo_native::WaterSparseReadback glReferenceReadback;
    std::array<firedodo_native::WaterSparseReadback,5> guardReadbacks;
    std::array<firedodo_native::CloudReadback,5> guardColors;
    std::array<firedodo_native::WaterSparseReadback,3> reflectionReadbacks;
    std::array<firedodo_native::CloudReadback,3> reflectionColors;
    firedodo_native::WaterSceneSampling sceneSampling;
    std::array<firedodo_native::WaterSparseReadback,2> primitiveStagePackets;
    std::array<firedodo_native::CloudReadback,2> primitiveStageColors;
    // Depth-stencil CopyTextureRegion must copy the whole subresource, not a
    // sparse box. Keep these full depth copies until the same fence retires.
    std::array<firedodo_native::CloudReadback,3> primitiveStageDepth;
    // Private bounded neighborhood replays stay owned across failed waits.
    std::array<firedodo_native::WaterSparseReadback,2> primitiveNeighborhoodPackets;
    std::array<firedodo_native::CloudReadback,2> primitiveNeighborhoodColors,primitiveNeighborhoodDepth;
    // Sequential private UV replay copies: three MRTs, owner/UV packet, D32.
    // Retained on failed submission/wait, reused ONLY after retirement.
    std::array<firedodo_native::CloudReadback,5> uvStageReadbacks;
    firedodo_native::WaterSparseReadback uvStagePackets;
    std::array<firedodo_native::CloudReadback,4> uvOpticsReadbacks;
    std::array<firedodo_native::CloudReadback,2> uvGuardFrameFactors;
    std::array<firedodo_native::CloudReadback,6> uvGuardFrameReadbacks;
    // Whole native-only folded-warp companion copies survive uncertain fences.
    std::array<firedodo_native::CloudReadback,9> uvFoldedFrameReadbacks;
    firedodo_native::WaterSparseReadback uvOpticsPackets;
    std::vector<float> sceneDepthControl; // diagnostic-only copy of the actual uploaded floats
    std::array<float,16> projectionMatrixControl{};
    firedodo_native::CloudReadback depthReadback;
    firedodo_native::Id frame=0,revision=0,epoch=0;
    U32 width=0,height=0;
    bool submitted=false,uncertain=false,validated=false;
};

struct NativeWaterNormalFrameJob
{
    std::unique_ptr<NativeWaterDiagnosticOwner> owner;
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    std::vector<float> before,after;
    std::unique_ptr<firedodo_native::WaterNormalFrameResult> result=
        std::make_unique<firedodo_native::WaterNormalFrameResult>();
    firedodo_native::Id frame=0;
    HRESULT hr=E_INVALIDARG;
    ULONGLONG startedAt=GetTickCount64();
    bool notify=true;
    // Destroy/join the worker before any data it accesses (reverse member order).
    firedodo_native::BackgroundDiagnostic worker;
};

struct NativeTerrainSkyTreeLayerSet
{
    std::vector<std::unique_ptr<NativeTreeDiagnosticOwner>> owners;
    std::vector<std::unique_ptr<NativeGrassDiagnosticOwner>> grassOwners;
    firedodo_native::Id frame=0;
    U32 width=0,height=0;
    bool consumerPending=false;
    bool simpleAttachmentMainRequired=false;
    firedodo_native::ImpostorSimpleAttachmentMainTicket simpleAttachmentMainTicket;
    firedodo_native::ImpostorSimpleAttachmentMainStats simpleAttachmentMainStats;
    std::size_t texturedCount(firedodo_native::TexturedMeshMode mode) const
    {
        return static_cast<std::size_t>(std::count_if(grassOwners.begin(),grassOwners.end(),
            [mode](const auto& owner) { return !owner->systemAvatar() && !owner->pbrMesh() && !owner->legacyMaterial() && owner->mode==mode; }));
    }
    std::size_t avatarCount() const
    {
        return static_cast<std::size_t>(std::count_if(grassOwners.begin(),grassOwners.end(),
            [](const auto& owner) { return owner->systemAvatar(); }));
    }
    std::size_t avatarBodyLayerCount() const
    {
        return static_cast<std::size_t>(std::count_if(grassOwners.begin(),grassOwners.end(),
            [](const auto& owner) { return owner->avatarRenderer!=nullptr; }));
    }
    std::size_t impostorCount() const
    {
        return static_cast<std::size_t>(std::count_if(grassOwners.begin(),grassOwners.end(),
            [](const auto& owner) { return owner->impostorRenderer!=nullptr; }));
    }
    std::size_t impostorDrawCount() const
    {
        std::size_t count=0; for(const auto& owner:grassOwners) count+=owner->impostorDrawCount; return count;
    }
    std::size_t impostorDepthDrawCount() const
    {
        std::size_t count=0; for(const auto& owner:grassOwners) count+=owner->impostorDepthDrawCount; return count;
    }
    std::size_t avatarDrawCount(unsigned kind) const
    {
        std::size_t result=0;
        for(const auto& owner:grassOwners) if(owner->systemAvatar())
            result+=kind==0?owner->avatarBodyDrawCount:kind==1?owner->avatarRigidDrawCount:owner->avatarClothDrawCount;
        return result;
    }
    std::size_t bumpCount() const
    {
        return static_cast<std::size_t>(std::count_if(grassOwners.begin(),grassOwners.end(),
            [](const auto& owner) { return owner->bumpRenderer!=nullptr; }));
    }
    std::size_t legacyMaterialCount() const
    {
        return static_cast<std::size_t>(std::count_if(grassOwners.begin(),grassOwners.end(),
            [](const auto& owner) { return owner->legacyMaterial(); }));
    }
    std::size_t grassCount() const { return texturedCount(firedodo_native::TexturedMeshMode::GrassMask); }
    std::size_t simpleCount() const { return texturedCount(firedodo_native::TexturedMeshMode::OpaqueSimple); }
    std::size_t alphaMaskCount() const { return texturedCount(firedodo_native::TexturedMeshMode::AlphaMask); }
    std::size_t pbrMeshCount() const
    {
        return static_cast<std::size_t>(std::count_if(grassOwners.begin(),grassOwners.end(),
            [](const auto& owner) { return owner->pbrMesh(); }));
    }
    std::size_t pbrMeshCount(firedodo_native::PbrMeshMode mode) const
    {
        return static_cast<std::size_t>(std::count_if(grassOwners.begin(),grassOwners.end(),
            [mode](const auto& owner) { return owner->pbrMesh() && owner->pbrMode==mode; }));
    }
};

// Match the viewer's opaque pool order when LESS_EQUAL resolves equal-depth
// faces. A PBR layer must not move behind/above another pool just because its
// resources are stored in a different diagnostic owner vector.
// Measure the native receiver itself. Covered counts include hidden faces in
// this layer; the bounded material sample is diagnostic, never rendering input.
inline void logNativeDirectionalShadowReceiver(const NativeGrassDiagnosticOwner& layer,
    std::size_t index,const firedodo_native::TerrainLightingParameters& parameters)
{
    if(!layer.directionalVisibility) return;
    std::vector<float> visibility,depth;
    if(FAILED(layer.directionalVisibilityReadback.copyR32f(visibility)) ||
       FAILED(layer.depthReadback.copyR32f(depth)) || visibility.size()!=depth.size() ||
       depth.size()!=std::size_t(layer.width)*layer.height)
    {
        LL_WARNS("Firedodo") << "NativeDirectionalShadowReceiver measurement unavailable frame="
            << layer.frame << " layer=" << index << LL_ENDL;
        return;
    }
    std::uint64_t covered=0,shadowed=0,deepShadow=0;
    float minimum=1.f,maximum=0.f;
    for(std::size_t pixel=0;pixel<depth.size();++pixel)
    {
        if(depth[pixel]>=1.f) continue;
        const float value=visibility[pixel];
        if(!std::isfinite(value) || value<0.f || value>1.f)
        {
            LL_WARNS("Firedodo") << "NativeDirectionalShadowReceiver nonfinite/out-of-range measurement frame="
                << layer.frame << " layer=" << index << LL_ENDL;
            return;
        }
        ++covered; shadowed+=value<.999f; deepShadow+=value<.05f;
        minimum=std::min(minimum,value); maximum=std::max(maximum,value);
    }
    std::size_t sampled=0,fullbright=0,fullEnvironment=0,directShadowed=0;
    const U32 columns=std::min(layer.width,64u),rows=std::min(layer.height,64u);
    for(U32 row=0;row<rows;++row) for(U32 column=0;column<columns;++column)
    {
        const U32 x=static_cast<U32>((std::uint64_t(column)*2+1)*layer.width/(columns*2));
        const U32 y=static_cast<U32>((std::uint64_t(row)*2+1)*layer.height/(rows*2));
        const auto pixel=std::size_t(y)*layer.width+x;
        if(depth[pixel]>=1.f) continue;
        std::array<float,4> diffuse{},normal{};
        if(FAILED(layer.readbacks[0].copyRgbaPixel(x,y,diffuse)) ||
           FAILED(layer.readbacks[2].copyRgbaPixel(x,y,normal))) continue;
        ++sampled; fullbright+=diffuse[3]>=.999f;
        fullEnvironment+=!layer.pbrMesh() && normal[2]>=.999f;
        const float fx=normal[0]*4-2,fy=normal[1]*4-2;
        const float f=fx*fx+fy*fy,g=std::sqrt(std::max(0.f,1-f*.25f));
        float direct=llclamp(fx*g*parameters.lightDirection[0]+fy*g*parameters.lightDirection[1]+
            (1-f*.5f)*parameters.lightDirection[2],0.f,1.f);
        if((layer.legacyMaterial() || layer.systemAvatar()) && parameters.classicMode>.5f) direct=std::pow(direct,1.2f);
        // Stock legacy min(N.L, visibility) and emissive bypass differ from
        // the PBR visibility multiplier. State which samples can lose sun.
        directShadowed+=diffuse[3]<.999f && direct>1e-6f &&
            (layer.pbrMesh()?visibility[pixel]<.999f:
                std::max(visibility[pixel],diffuse[3])<direct-1e-6f);
    }
    const char* family=layer.systemAvatar()?"system-avatar":layer.legacyMaterial()?"legacy-material":layer.pbrMesh()?"pbr":
        layer.mode==firedodo_native::TexturedMeshMode::OpaqueSimple?"simple":"legacy-mask";
    LL_INFOS("Firedodo") << "NativeDirectionalShadowReceiver frame=" << layer.frame
        << " layer=" << index << " family=" << family << " coveredPixels=" << covered
        << " shadowedPixels=" << shadowed << " deepShadowPixels=" << deepShadow
        << " visibilityRange=" << minimum << ',' << maximum
        << " materialSamples=" << sampled << " sampleFullbright=" << fullbright
        << " sampleFullEnvironment=" << fullEnvironment << " sampleDirectShadowed=" << directShadowed
        << " nativeVisibility=1 sampleGridLimit=64x64 includesHiddenLayerFaces=1" << LL_ENDL;
}

struct NativeOrderedGeometryLayer
{
    U32 pool;
    const firedodo_native::TerrainLightingDiagnosticFrame* lighting;
    const firedodo_native::TerrainDeferredSceneFrame* scene;
};

inline std::vector<NativeOrderedGeometryLayer> collectNativeOrderedGeometry(
    const NativeTerrainDiagnosticOwner& terrain,const NativeTerrainSkyTreeLayerSet* layers,
    bool includeTree,bool includeTextured)
{
    std::vector<NativeOrderedGeometryLayer> ordered{{LLDrawPool::POOL_TERRAIN,terrain.lighting.get(),terrain.scene.get()}};
    if(layers && includeTree)
        for(const auto& tree:layers->owners)
            ordered.push_back({LLDrawPool::POOL_TREE,tree->lighting.get(),tree->scene.get()});
    if(layers && includeTextured)
        for(const auto& mesh:layers->grassOwners)
        {
            const U32 pool=mesh->systemAvatar()?LLDrawPool::POOL_AVATAR:mesh->bumpRenderer?LLDrawPool::POOL_BUMP:mesh->legacyMaterial()?LLDrawPool::POOL_MATERIALS:mesh->pbrMesh()?
                (mesh->pbrMode==firedodo_native::PbrMeshMode::AlphaMask?
                    LLDrawPool::POOL_GLTF_PBR_ALPHA_MASK:LLDrawPool::POOL_GLTF_PBR):
                (mesh->mode==firedodo_native::TexturedMeshMode::OpaqueSimple?LLDrawPool::POOL_SIMPLE:
                (mesh->mode==firedodo_native::TexturedMeshMode::AlphaMask?LLDrawPool::POOL_ALPHA_MASK:
                LLDrawPool::POOL_GRASS));
            ordered.push_back({pool,mesh->lighting.get(),mesh->scene.get()});
        }
    if(ordered.size()>firedodo_native::LitSceneLayerSet::capacity) return {};
    std::stable_sort(ordered.begin(),ordered.end(),[](const auto& a,const auto& b) { return a.pool<b.pool; });
    return ordered;
}

inline bool bindNativeOrderedGeometry(const NativeTerrainDiagnosticOwner& terrain,
    const NativeTerrainSkyTreeLayerSet* layers,bool includeTree,bool includeTextured,
    std::array<firedodo_native::TerrainLitSceneInput,firedodo_native::LitSceneLayerSet::capacity>& inputs,
    firedodo_native::LitSceneLayerSet& geometry)
{
    const auto ordered=collectNativeOrderedGeometry(terrain,layers,includeTree,includeTextured);
    if(ordered.empty() || ordered.size()>inputs.size()) return false;
    for(std::size_t index=0;index<ordered.size();++index)
    {
        const auto& layer=ordered[index];
        if(!layer.lighting || !layer.scene || !inputs[index].bind(*layer.lighting,*layer.scene) ||
           !geometry.add(inputs[index])) return false;
    }
    return geometry.valid();
}

inline bool releaseNativeTreeOwner(NativeTreeDiagnosticOwner* owner,U32 timeoutMs)
{
    if(!owner) return true;
    if(owner->uncertain) return false;
    if(owner->submitted)
    {
        const HRESULT retired=owner->renderer.wait(timeoutMs);
        if(FAILED(retired)) return false;
        owner->submitted=false;
    }
    if(owner->sceneSubmitted)
    {
        if(!owner->sceneCommands) return false;
        const HRESULT retired=owner->sceneCommands->wait(timeoutMs);
        if(FAILED(retired)) return false;
        owner->sceneSubmitted=false;
    }
    return true;
}

inline bool releaseNativeGrassOwner(NativeGrassDiagnosticOwner* owner,U32 timeoutMs)
{
    if(!owner) return true;
    if(owner->uncertain) return false;
    if(owner->submitted)
    {
        const HRESULT retired=owner->impostorRenderer?owner->impostorRenderer->wait(timeoutMs):
            owner->avatarRenderer?owner->avatarRenderer->wait(timeoutMs):
            owner->bumpRenderer?owner->bumpRenderer->wait(timeoutMs):
            owner->legacyMaterial()?owner->legacyRenderer->wait(timeoutMs):
            owner->pbrMesh()?owner->pbrRenderer->wait(timeoutMs):
            owner->renderer.wait(timeoutMs);
        if(FAILED(retired)) return false;
        owner->submitted=false;
    }
    if(owner->sceneSubmitted)
    {
        if(!owner->sceneCommands) return false;
        const HRESULT retired=owner->sceneCommands->wait(timeoutMs);
        if(FAILED(retired)) return false;
        owner->sceneSubmitted=false;
    }
    return true;
}

inline bool releaseNativeTerrainSkyTreeLayers(void*& storage,U32 timeoutMs)
{
    auto* layers=static_cast<NativeTerrainSkyTreeLayerSet*>(storage);
    if(!layers) return true;
    // Producer retirement alone does not retire the DLSS scene consumer.
    if(layers->consumerPending) return false;
    for(auto& owner:layers->owners)
        if(!releaseNativeTreeOwner(owner.get(),timeoutMs)) return false;
    for(auto& owner:layers->grassOwners)
        if(!releaseNativeGrassOwner(owner.get(),timeoutMs)) return false;
    delete layers;
    storage=nullptr;
    return true;
}

struct NativeTerrainTreeSceneDiagnosticOwner
{
    firedodo_native::CloudCommandContext commands;
    firedodo_native::CloudSceneRing scene;
    firedodo_native::CloudReadback colorReadback,depthReadback;
    firedodo_native::Ticket ticket;
    firedodo_native::Id fenceIdentity=0;
    U64 frame=0;
    U32 width=0,height=0;
    bool submitted=false,uncertain=false;
};

struct NativeCloudDiagnosticOwner
{
    struct Pending
    {
        firedodo_native::CloudFrameTicket ticket;
        firedodo_native::CloudOutputSnapshot snapshot;
        std::unique_ptr<firedodo_native::SpecialSceneFrameOwner> specialScene;
        std::array<firedodo_native::CloudReadback,4> readbacks;
        std::unique_ptr<firedodo_native::CloudSceneFrame> scene;
        firedodo_native::CloudSceneSubmission sceneSubmission;
        firedodo_native::Id sceneFenceIdentity=0;
        firedodo_native::CloudReadback composedReadback,pairedReadback,starReadback,sceneDepthReadback,sceneMotionReadback;
        std::array<firedodo_native::CloudReadback,2> bodyReadbacks{};
        std::unique_ptr<firedodo_native::CloudCommandContext> consumer;
        firedodo_native::Id frame=0,revision=0;
        U32 width=0,height=0;
        unsigned planes=0,specialSources=0;
        bool asynchronous=false,active=false,snapshotReady=false;
        std::array<bool,2> bodyPresent{};
        bool deferred=false,paired=false,fullSky=false,starPresent=false;
        bool sceneQueued=false,producerReleased=false,consumerSubmitted=false;
    };
    firedodo_native::CloudFrameScheduler scheduler;
    firedodo_native::CloudPipelineConfig config;
    std::array<Pending,firedodo_native::CloudRendererRing::capacity> pending{};
    std::unique_ptr<firedodo_native::CloudSceneQueue> sceneQueue;
    firedodo_native::Id scenePreviousFrame=0;
    U32 sceneWidth=0,sceneHeight=0;
    bool uncertain=false;
};

inline std::array<NativeCloudDiagnosticOwner::Pending*,firedodo_native::CloudRendererRing::capacity>
orderedNativeCloudPending(NativeCloudDiagnosticOwner& owner,std::size_t& count)
{
    std::array<NativeCloudDiagnosticOwner::Pending*,firedodo_native::CloudRendererRing::capacity> ordered{};
    count=0;
    for(auto& pending:owner.pending)
        if(pending.active) ordered[count++]=&pending;
    std::sort(ordered.begin(),ordered.begin()+count,
        [](const auto* left,const auto* right) { return left->frame<right->frame; });
    return ordered;
}

inline bool logNativeCloudCompletion(NativeCloudDiagnosticOwner& owner,
                              NativeCloudDiagnosticOwner::Pending& pending)
{
    std::array<firedodo_native::CloudReadbackStats,4> stats{};
    bool outputPass=pending.planes>0 && pending.planes<=stats.size();
    bool anyNonzero=false;
    for(unsigned n=0;n<pending.planes;++n)
    {
        const HRESULT inspected=pending.readbacks[n].inspect(stats[n]);
        outputPass=outputPass && SUCCEEDED(inspected) && stats[n].pixels && stats[n].finite &&
            stats[n].pixels==static_cast<std::size_t>(pending.width)*pending.height;
        anyNonzero=anyNonzero || stats[n].nonzeroPixels!=0;
    }
    outputPass=outputPass && anyNonzero;
    firedodo_native::CloudReadbackStats composedStats,pairedStats,starStats;
    std::array<firedodo_native::CloudReadbackStats,2> bodyStats{};
    firedodo_native::CloudAdditiveReadbackStats additiveStats;
    firedodo_native::CloudReadbackStats sceneDepthStats,sceneMotionStats;
    bool compositionPass=!pending.deferred;
    bool auxiliaryPass=!pending.sceneQueued;
    if(pending.deferred)
    {
        const HRESULT inspected=pending.composedReadback.inspect(composedStats);
        const HRESULT pairedInspected=pending.paired ? pending.pairedReadback.inspect(pairedStats) : S_OK;
        const HRESULT starInspected=pending.starPresent ? pending.starReadback.inspect(starStats) : S_OK;
        bool bodyInspected=true;
        for(unsigned n=0;n<bodyStats.size();++n)
            if(pending.bodyPresent[n])
                bodyInspected=bodyInspected && SUCCEEDED(pending.bodyReadbacks[n].inspect(bodyStats[n]));
        const firedodo_native::CloudReadback* additiveSources[5]={};
        firedodo_native::SpecialSourceKind additiveKinds[5]={};
        unsigned additiveCount=0;
        if(pending.paired)
        {
            additiveSources[additiveCount]=&pending.pairedReadback;
            additiveKinds[additiveCount++]=firedodo_native::SpecialSourceKind::SkyHaze;
        }
        for(unsigned n=0;n<pending.bodyPresent.size();++n)
            if(pending.bodyPresent[n])
            {
                additiveSources[additiveCount]=&pending.bodyReadbacks[n];
                additiveKinds[additiveCount++]=n==0?
                    firedodo_native::SpecialSourceKind::SkySun:
                    firedodo_native::SpecialSourceKind::SkyMoon;
            }
        if(pending.starPresent)
        {
            additiveSources[additiveCount]=&pending.starReadback;
            additiveKinds[additiveCount++]=firedodo_native::SpecialSourceKind::SkyStar;
        }
        if(pending.paired)
        {
            additiveSources[additiveCount]=&pending.readbacks[3];
            additiveKinds[additiveCount++]=firedodo_native::SpecialSourceKind::SkyCloud;
        }
        const HRESULT additiveInspected=pending.paired ?
            firedodo_native::CloudReadback::inspectSpecialSceneRgb(additiveSources,additiveKinds,
                additiveCount,pending.composedReadback,additiveStats) : S_OK;
        if(pending.sceneQueued)
        {
            const HRESULT depthInspected=pending.sceneDepthReadback.inspect(sceneDepthStats);
            const HRESULT motionInspected=pending.sceneMotionReadback.inspect(sceneMotionStats);
            const auto pixels=static_cast<std::uint64_t>(pending.width)*pending.height;
            auxiliaryPass=SUCCEEDED(depthInspected) && SUCCEEDED(motionInspected) &&
                sceneDepthStats.finite && sceneDepthStats.pixels==pixels &&
                sceneDepthStats.nonzeroPixels==pixels && sceneDepthStats.minimum==1.f &&
                sceneDepthStats.maximum==1.f && sceneMotionStats.finite &&
                sceneMotionStats.pixels==pixels && !sceneMotionStats.nonzeroPixels &&
                sceneMotionStats.minimum==0.f && sceneMotionStats.maximum==0.f;
        }
        const bool frameRetired=pending.sceneQueued ? owner.sceneQueue &&
            SUCCEEDED(owner.sceneQueue->release(pending.sceneSubmission)) :
            pending.scene && pending.consumer && pending.sceneFenceIdentity &&
            SUCCEEDED(pending.scene->retire(pending.sceneFenceIdentity,pending.consumer->submitted()));
        compositionPass=frameRetired && SUCCEEDED(inspected) && composedStats.valid() && pending.planes==4;
        if(pending.paired)
        {
            compositionPass=compositionPass && SUCCEEDED(pairedInspected) && pairedStats.valid() &&
                SUCCEEDED(starInspected) && (!pending.starPresent ||
                    (starStats.finite && starStats.pixels==stats[3].pixels)) &&
                bodyInspected &&
                SUCCEEDED(additiveInspected) && additiveStats.valid() &&
                pairedStats.pixels==stats[3].pixels && composedStats.pixels==stats[3].pixels &&
                (!pending.starPresent || starStats.pixels==stats[3].pixels);
            for(unsigned n=0;n<bodyStats.size();++n)
                if(pending.bodyPresent[n])
                    // Present source geometry can still be wholly off screen.
                    // Its finite, correctly sized empty output is valid.
                    compositionPass=compositionPass && bodyStats[n].finite &&
                        bodyStats[n].pixels==stats[3].pixels;
        }
        else
            compositionPass=compositionPass && composedStats.hash==stats[3].hash &&
                composedStats.pixels==stats[3].pixels && composedStats.minimum==stats[3].minimum &&
                composedStats.maximum==stats[3].maximum;
        outputPass=outputPass && compositionPass && auxiliaryPass;
    }
    const char* result=outputPass ? "PASS" : "OUTPUT_FAIL";
    LL_INFOS("Firedodo") << (pending.fullSky ? "NativeSkyFull " :
        pending.paired ? "NativeSkyCloudPair " :
        pending.sceneQueued ? "NativeCloudSceneBurst " :
        pending.deferred ? "NativeCloudDeferredOnce " :
        pending.asynchronous ? "NativeCloudBurst " : "NativeCloudOnce ") << result << " frame="
        << pending.frame << " revision=" << pending.revision << " extent=" << pending.width << 'x' << pending.height
        << " slot=" << pending.ticket.slot << " generation=" << pending.ticket.generation
        << " planes=" << pending.planes << " specialSources=" << pending.specialSources
        << " readback=" << (outputPass ? "PASS" : "FAIL");
    if(pending.sceneQueued)
        LL_CONT << " sceneSlot=" << pending.sceneSubmission.slot
            << " sceneGeneration=" << pending.sceneSubmission.generation
            << " sceneInput={typed=" << pending.sceneSubmission.typed
            << ",frame=" << pending.sceneSubmission.frame.number
            << ",extent=" << pending.sceneSubmission.extent.width << 'x'
            << pending.sceneSubmission.extent.height
            << ",coverage=0x" << std::hex << pending.sceneSubmission.coverage << std::dec << '}';
    for(unsigned n=0;n<pending.planes;++n)
        LL_CONT << " p" << n << "={finite=" << stats[n].finite
            << ",nonzeroPixels=" << stats[n].nonzeroPixels << '/' << stats[n].pixels
            << ",range=" << stats[n].minimum << ',' << stats[n].maximum
            << ",hash=0x" << std::hex << stats[n].hash << std::dec << '}';
    if(pending.deferred)
        LL_CONT << " hdrScene={pass=" << compositionPass << ",finite=" << composedStats.finite
            << ",nonzeroPixels=" << composedStats.nonzeroPixels << '/' << composedStats.pixels
            << ",range=" << composedStats.minimum << ',' << composedStats.maximum
            << ",hash=0x" << std::hex << composedStats.hash << std::dec << '}';
    if(pending.paired)
        LL_CONT << " hazeEmissive={finite=" << pairedStats.finite
            << ",nonzeroPixels=" << pairedStats.nonzeroPixels << '/' << pairedStats.pixels
            << ",range=" << pairedStats.minimum << ',' << pairedStats.maximum
            << ",hash=0x" << std::hex << pairedStats.hash << std::dec << '}';
    if(pending.starPresent)
        LL_CONT << " starEmissive={finite=" << starStats.finite
            << ",nonzeroPixels=" << starStats.nonzeroPixels << '/' << starStats.pixels
            << ",range=" << starStats.minimum << ',' << starStats.maximum
            << ",hash=0x" << std::hex << starStats.hash << std::dec << '}';
    for(unsigned n=0;n<bodyStats.size();++n)
        if(pending.bodyPresent[n])
            LL_CONT << (n==0 ? " sunEmissive={finite=" : " moonEmissive={finite=")
                << bodyStats[n].finite << ",nonzeroPixels=" << bodyStats[n].nonzeroPixels
                << '/' << bodyStats[n].pixels << ",range=" << bodyStats[n].minimum << ','
                << bodyStats[n].maximum << ",hash=0x" << std::hex << bodyStats[n].hash
                << std::dec << '}';
    if(pending.paired)
        LL_CONT
            << " typedComposition={finite=" << additiveStats.finite
            << ",mismatchedPixels=" << additiveStats.mismatchedPixels << '/' << additiveStats.pixels
            << ",maximumError=" << additiveStats.maximumError << '}';
    if(pending.sceneQueued)
        LL_CONT << " sceneDepth={pass=" << auxiliaryPass << ",finite=" << sceneDepthStats.finite
            << ",nonzeroPixels=" << sceneDepthStats.nonzeroPixels << '/' << sceneDepthStats.pixels
            << ",range=" << sceneDepthStats.minimum << ',' << sceneDepthStats.maximum
            << ",hash=0x" << std::hex << sceneDepthStats.hash << std::dec << '}'
            << " sceneMotion={pass=" << auxiliaryPass << ",finite=" << sceneMotionStats.finite
            << ",nonzeroPixels=" << sceneMotionStats.nonzeroPixels << '/' << sceneMotionStats.pixels
            << ",range=" << sceneMotionStats.minimum << ',' << sceneMotionStats.maximum
            << ",hash=0x" << std::hex << sceneMotionStats.hash << std::dec << '}';
    LL_CONT
        << " path=owned-input,d3d12-offscreen,owned-output-snapshot,later-d3d12-consumer"
        << (pending.paired ? ",typed-special-scene-input,sky-coverage,same-frame-same-extent" : "")
        << (pending.fullSky ? ",haze-optional-sun-optional-moon-optional-star-cloud-order" : "")
        << (pending.deferred ? ",native-hdr-emissive-compose,frame-ring-scene-resolve-compose" : "")
        << (pending.sceneQueued ? ",three-slot-scene-queue,coherent-recording-view" : "")
        << ",ordered-submit,no-present" << LL_ENDL;
    return outputPass;
}

inline bool buildNativeSkyInput(firedodo_native::SpecialSceneInput& input,
                         NativeCloudDiagnosticOwner::Pending& pending,
                         const firedodo_native::CloudOutputSnapshot* pairedHaze,
                         const firedodo_native::CloudOutputSnapshot* pairedSun,
                         const firedodo_native::CloudOutputSnapshot* pairedMoon,
                         const firedodo_native::CloudOutputSnapshot* pairedStar)
{
    const firedodo_native::Extent extent{pending.width,pending.height};
    unsigned expected=0;
    if(pairedHaze)
    {
        if(!input.add(firedodo_native::SpecialSourceKind::SkyHaze,*pairedHaze,pending.frame,extent)) return false;
        ++expected;
    }
    if(pairedSun)
    {
        if(!input.add(firedodo_native::SpecialSourceKind::SkySun,*pairedSun,pending.frame,extent)) return false;
        ++expected;
    }
    if(pairedMoon)
    {
        if(!input.add(firedodo_native::SpecialSourceKind::SkyMoon,*pairedMoon,pending.frame,extent)) return false;
        ++expected;
    }
    if(pairedStar)
    {
        if(!input.add(firedodo_native::SpecialSourceKind::SkyStar,*pairedStar,pending.frame,extent)) return false;
        ++expected;
    }
    if(!input.add(firedodo_native::SpecialSourceKind::SkyCloud,pending.snapshot,pending.frame,extent)) return false;
    return input.valid() && input.count()==expected+1;
}

inline HRESULT submitNativeCloudConsumer(NativeCloudDiagnosticOwner& owner,
                                  NativeCloudDiagnosticOwner::Pending& pending,
                                  ID3D12Device* device,ID3D12CommandQueue* queue,
                                  const firedodo_native::CloudOutputSnapshot* pairedHaze=nullptr,
                                  const firedodo_native::CloudOutputSnapshot* pairedSun=nullptr,
                                  const firedodo_native::CloudOutputSnapshot* pairedMoon=nullptr,
                                  const firedodo_native::CloudOutputSnapshot* pairedStar=nullptr)
{
    if(!pending.active || !pending.producerReleased || !pending.snapshotReady ||
       pending.consumer || pending.consumerSubmitted || !device || !queue) return E_INVALIDARG;
    if((pairedSun || pairedMoon || pairedStar) && !pairedHaze) return E_INVALIDARG;
    const auto* cloudSnapshot=&pending.snapshot;
    if(pending.specialScene)
    {
        if(pairedHaze || pairedSun || pairedMoon || pairedStar) return E_INVALIDARG;
        pairedHaze=pending.specialScene->snapshot(firedodo_native::SpecialSourceKind::SkyHaze);
        pairedSun=pending.specialScene->snapshot(firedodo_native::SpecialSourceKind::SkySun);
        pairedMoon=pending.specialScene->snapshot(firedodo_native::SpecialSourceKind::SkyMoon);
        pairedStar=pending.specialScene->snapshot(firedodo_native::SpecialSourceKind::SkyStar);
        cloudSnapshot=pending.specialScene->snapshot(firedodo_native::SpecialSourceKind::SkyCloud);
        if(!cloudSnapshot || !pending.specialScene->valid()) return E_INVALIDARG;
    }
    if(pending.deferred && (pending.asynchronous || pending.paired))
    {
        const firedodo_native::Config sceneConfig{{pending.width,pending.height},{pending.width,pending.height}};
        if(!owner.sceneQueue)
        {
            auto candidate=std::make_unique<firedodo_native::CloudSceneQueue>();
            HRESULT hr=candidate->create(device,queue,sceneConfig,firedodo_native::FrameRing::capacity);
            if(FAILED(hr)) return hr;
            owner.sceneQueue=std::move(candidate); owner.sceneWidth=pending.width; owner.sceneHeight=pending.height;
        }
        if(owner.sceneWidth!=pending.width || owner.sceneHeight!=pending.height) return DXGI_ERROR_INVALID_CALL;
        const firedodo_native::Frame sceneFrame{pending.frame,owner.scenePreviousFrame,
            owner.scenePreviousFrame?firedodo_native::Reset::None:firedodo_native::Reset::FirstFrame};
        HRESULT hr=S_OK;
        if(pairedHaze)
        {
            firedodo_native::SpecialSceneInput input=pending.specialScene ?
                pending.specialScene->input(sceneFrame) :
                firedodo_native::SpecialSceneInput(sceneFrame,{pending.width,pending.height});
            if(!pending.specialScene &&
               !buildNativeSkyInput(input,pending,pairedHaze,pairedSun,pairedMoon,pairedStar))
                return E_INVALIDARG;
            if(!input.valid()) return E_INVALIDARG;
            hr=owner.sceneQueue->begin(input,pending.sceneSubmission);
        }
        else hr=owner.sceneQueue->begin(*cloudSnapshot,sceneFrame,pending.sceneSubmission);
        if(FAILED(hr)) return hr;
        pending.sceneQueued=true;
        firedodo_native::SpecialSceneRecording sceneRecording;
        hr=owner.sceneQueue->recording(pending.sceneSubmission,sceneRecording);
        if(FAILED(hr)) return hr;
        auto* commands=sceneRecording.commands;
        for(unsigned n=0;SUCCEEDED(hr) && n<pending.planes;++n)
        {
            auto* output=cloudSnapshot->resource(n);
            hr=pending.readbacks[n].create(device,output,pending.width,pending.height);
            if(SUCCEEDED(hr)) hr=pending.readbacks[n].record(commands,output);
        }
        if(SUCCEEDED(hr) && pairedHaze)
            hr=pending.pairedReadback.create(device,pairedHaze->resource(3),pending.width,pending.height);
        if(SUCCEEDED(hr) && pairedHaze)
            hr=pending.pairedReadback.record(commands,pairedHaze->resource(3));
        if(SUCCEEDED(hr) && pairedSun)
            hr=pending.bodyReadbacks[0].create(device,pairedSun->resource(3),pending.width,pending.height);
        if(SUCCEEDED(hr) && pairedSun)
            hr=pending.bodyReadbacks[0].record(commands,pairedSun->resource(3));
        if(SUCCEEDED(hr) && pairedMoon)
            hr=pending.bodyReadbacks[1].create(device,pairedMoon->resource(3),pending.width,pending.height);
        if(SUCCEEDED(hr) && pairedMoon)
            hr=pending.bodyReadbacks[1].record(commands,pairedMoon->resource(3));
        if(SUCCEEDED(hr) && pairedStar)
            hr=pending.starReadback.create(device,pairedStar->resource(3),pending.width,pending.height);
        if(SUCCEEDED(hr) && pairedStar)
            hr=pending.starReadback.record(commands,pairedStar->resource(3));
        auto* finalColor=sceneRecording.finalColor;
        if(SUCCEEDED(hr)) hr=pending.composedReadback.create(device,finalColor,pending.width,pending.height);
        if(SUCCEEDED(hr)) hr=pending.composedReadback.record(commands,finalColor);
        auto* sceneDepth=sceneRecording.depth;
        auto* sceneMotion=sceneRecording.motion;
        const auto transition=[commands](ID3D12Resource* resource,D3D12_RESOURCE_STATES before,
            D3D12_RESOURCE_STATES after) {
            D3D12_RESOURCE_BARRIER barrier={};
            barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
            commands->ResourceBarrier(1,&barrier);
        };
        if(SUCCEEDED(hr) && (!sceneDepth || !sceneMotion)) hr=E_UNEXPECTED;
        if(SUCCEEDED(hr)) transition(sceneDepth,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(SUCCEEDED(hr)) transition(sceneMotion,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(SUCCEEDED(hr)) hr=pending.sceneDepthReadback.create(device,sceneDepth,pending.width,pending.height);
        if(SUCCEEDED(hr)) hr=pending.sceneDepthReadback.record(commands,sceneDepth);
        if(SUCCEEDED(hr)) hr=pending.sceneMotionReadback.create(device,sceneMotion,pending.width,pending.height);
        if(SUCCEEDED(hr)) hr=pending.sceneMotionReadback.record(commands,sceneMotion);
        if(SUCCEEDED(hr))
        {
            transition(sceneDepth,D3D12_RESOURCE_STATE_COPY_SOURCE,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            transition(sceneMotion,D3D12_RESOURCE_STATE_COPY_SOURCE,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }
        if(SUCCEEDED(hr)) hr=owner.sceneQueue->submit(pending.sceneSubmission);
        if(FAILED(hr)) { owner.sceneQueue->poison(); return hr; }
        owner.scenePreviousFrame=pending.frame; pending.consumerSubmitted=true; return S_OK;
    }
    auto consumer=std::make_unique<firedodo_native::CloudCommandContext>();
    HRESULT hr=consumer->create(device,queue);
    if(SUCCEEDED(hr)) hr=consumer->begin();
    for(unsigned n=0;SUCCEEDED(hr) && n<pending.planes;++n)
    {
        auto* output=cloudSnapshot->resource(n);
        hr=pending.readbacks[n].create(device,output,pending.width,pending.height);
        if(SUCCEEDED(hr)) hr=pending.readbacks[n].record(consumer->list(),output);
    }
    if(SUCCEEDED(hr) && pending.deferred)
    {
        const firedodo_native::Config sceneConfig{{pending.width,pending.height},{pending.width,pending.height}};
        pending.sceneFenceIdentity=reinterpret_cast<firedodo_native::Id>(consumer->fence());
        pending.scene=std::make_unique<firedodo_native::CloudSceneFrame>();
        const auto ownerIdentity=reinterpret_cast<firedodo_native::Id>(pending.scene.get());
        hr=pending.scene->create(device,sceneConfig,ownerIdentity,pending.sceneFenceIdentity);
        firedodo_native::Frame sceneFrame{pending.frame,0,firedodo_native::Reset::FirstFrame};
        if(SUCCEEDED(hr) && pairedHaze)
        {
            firedodo_native::SpecialSceneInput input=pending.specialScene ?
                pending.specialScene->input(sceneFrame) :
                firedodo_native::SpecialSceneInput(sceneFrame,{pending.width,pending.height});
            if(!pending.specialScene &&
               !buildNativeSkyInput(input,pending,pairedHaze,pairedSun,pairedMoon,pairedStar))
                hr=E_INVALIDARG;
            else if(!input.valid()) hr=E_INVALIDARG;
            else hr=pending.scene->record(consumer->list(),input);
        }
        else if(SUCCEEDED(hr)) hr=pending.scene->record(consumer->list(),*cloudSnapshot,sceneFrame);
        if(SUCCEEDED(hr) && pairedHaze)
            hr=pending.pairedReadback.create(device,pairedHaze->resource(3),pending.width,pending.height);
        if(SUCCEEDED(hr) && pairedHaze)
            hr=pending.pairedReadback.record(consumer->list(),pairedHaze->resource(3));
        if(SUCCEEDED(hr) && pairedSun)
            hr=pending.bodyReadbacks[0].create(device,pairedSun->resource(3),pending.width,pending.height);
        if(SUCCEEDED(hr) && pairedSun)
            hr=pending.bodyReadbacks[0].record(consumer->list(),pairedSun->resource(3));
        if(SUCCEEDED(hr) && pairedMoon)
            hr=pending.bodyReadbacks[1].create(device,pairedMoon->resource(3),pending.width,pending.height);
        if(SUCCEEDED(hr) && pairedMoon)
            hr=pending.bodyReadbacks[1].record(consumer->list(),pairedMoon->resource(3));
        if(SUCCEEDED(hr) && pairedStar)
            hr=pending.starReadback.create(device,pairedStar->resource(3),pending.width,pending.height);
        if(SUCCEEDED(hr) && pairedStar)
            hr=pending.starReadback.record(consumer->list(),pairedStar->resource(3));
        if(SUCCEEDED(hr)) hr=pending.composedReadback.create(device,
            pending.scene->finalColor(),pending.width,pending.height);
        if(SUCCEEDED(hr)) hr=pending.composedReadback.record(consumer->list(),pending.scene->finalColor());
        if(SUCCEEDED(hr)) hr=pending.scene->seal(consumer->recordingValue());
    }
    if(SUCCEEDED(hr)) hr=consumer->submit();
    pending.consumer=std::move(consumer);
    pending.consumerSubmitted=SUCCEEDED(hr);
    return hr;
}

// --- Shared block from firedodo_render_bridge.cpp (lines 5940-5976) ---
inline bool captureNativeLegacyLightFunc(firedodo_native::SkyTextureSnapshot& output)
{
    gGL.flush();
    bool captured=false;
    try { captured=firedodo_native::captureLegacyLightFunc(gPipeline.mLightFunc,output); }
    catch(const std::exception&) { output={}; }
    LL_INFOS("Firedodo") << "NativeLegacyMaterialLightFuncCapture " << (captured?"PASS":"FAIL")
        << " source=" << gPipeline.mLightFunc << " min=nearest mag=linear owned=1" << LL_ENDL;
    return captured;
}

inline bool nativeWorldCpuSkyLutPolicy(const firedodo_native::SkyTextureSnapshot& value,bool legacy)
{
    using namespace firedodo_native;
    if(!value.resource || value.mips.size()!=1 || value.lastMip!=0u ||
       (value.filter!=SkyTextureFilter::Point && value.filter!=SkyTextureFilter::Linear))return false;
    const auto integer=[&](GLenum key){GLint result=0;glGetTextureParameteriv(static_cast<GLuint>(value.resource),key,&result);return result;};
    const auto wrap=[](SkyTextureWrap mode){return mode==SkyTextureWrap::Clamp?GL_CLAMP_TO_EDGE:
        mode==SkyTextureWrap::Repeat?GL_REPEAT:GL_MIRRORED_REPEAT;};
    const GLint filter=value.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR;
    if(integer(GL_TEXTURE_MIN_FILTER)!=filter || integer(GL_TEXTURE_MAG_FILTER)!=(legacy?GL_LINEAR:filter) ||
       integer(GL_TEXTURE_WRAP_S)!=wrap(value.u) || integer(GL_TEXTURE_WRAP_T)!=wrap(value.v) ||
       integer(GL_TEXTURE_BASE_LEVEL)!=0 || integer(GL_TEXTURE_COMPARE_MODE)!=GL_NONE)return false;
    const std::array<GLenum,4> fields{{GL_TEXTURE_SWIZZLE_R,GL_TEXTURE_SWIZZLE_G,GL_TEXTURE_SWIZZLE_B,GL_TEXTURE_SWIZZLE_A}};
    const std::array<GLint,4> expected{{GL_RED,GL_GREEN,GL_BLUE,GL_ALPHA}};
    for(unsigned lane=0;lane<4;++lane)if(integer(fields[lane])!=expected[lane])return false;
    GLint width=0,height=0;glGetTextureLevelParameteriv(static_cast<GLuint>(value.resource),0,GL_TEXTURE_WIDTH,&width);
    glGetTextureLevelParameteriv(static_cast<GLuint>(value.resource),0,GL_TEXTURE_HEIGHT,&height);
    GLfloat bias=0,minimum=0,maximum=0,anisotropy=1;
    glGetTextureParameterfv(static_cast<GLuint>(value.resource),GL_TEXTURE_LOD_BIAS,&bias);
    glGetTextureParameterfv(static_cast<GLuint>(value.resource),GL_TEXTURE_MIN_LOD,&minimum);
    glGetTextureParameterfv(static_cast<GLuint>(value.resource),GL_TEXTURE_MAX_LOD,&maximum);
    if(gGLManager.mHasAnisotropic)glGetTextureParameterfv(static_cast<GLuint>(value.resource),0x84fe,&anisotropy);
    return glGetError()==GL_NO_ERROR && width==static_cast<GLint>(value.mips[0].width) &&
        height==static_cast<GLint>(value.mips[0].height) && bias==0 && std::isfinite(minimum) &&
        std::isfinite(maximum) && minimum<=0 && maximum>=0 && anisotropy==1;
}

// --- Shared block from firedodo_render_bridge.cpp (lines 6127-6358) ---
inline bool captureNativePbrLighting(firedodo_native::Id frame,
    firedodo_native::TerrainPbrLightingSnapshot& output,
    firedodo_native::ReflectionProbeGpuSourceInputs* nativeDefaults=nullptr)
{
    using namespace firedodo_native;
    if(!LLPipeline::sReflectionProbesEnabled && output.hasClass2CpuSky()) return output.validFor(frame);
    TerrainPbrLightingSnapshot candidate; candidate.frame=frame;
    std::array<float,16> glProjection{};
    const glm::mat4 projection=get_current_projection();
    std::memcpy(glProjection.data(),glm::value_ptr(projection),sizeof(glProjection));
    candidate.inverseProjection=terrainLightingInverseProjection(glProjection);
    candidate.environmentTransform={{gGLModelView[0],gGLModelView[1],gGLModelView[2],
        gGLModelView[4],gGLModelView[5],gGLModelView[6],gGLModelView[8],gGLModelView[9],gGLModelView[10]}};
    candidate.specularOcclusion=gSavedSettings.getBOOL("RenderSpecularOcclusion");
    struct Api
    {
        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
        decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
        decltype(::glGetTextureSubImage) glGetTextureSubImage=::glGetTextureSubImage;
        decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
        decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
        decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
        decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
    } api;
    const char* stage="brdf-lut"; std::string diagnostics;
    bool captured=false;
    try
    {
        gGL.flush();
        const auto lut=gPipeline.mPbrBrdfLut.getTexture(0);
        captured=captureSkyTexture2D(api,lut,0,gGLManager.mHasAnisotropic,
            SkyTextureRole::Environment,lut,candidate.brdf,&diagnostics)==SkyTextureCheck::Ready;
        // Level zero still uses the sky/default probe; it only removes local
        // probe influence selection. Use the renderer's actual enable state.
        candidate.probesEnabled=LLPipeline::sReflectionProbesEnabled;
        if(captured && candidate.probesEnabled)
        {
            auto& manager=gPipeline.mReflectionMapManager;
            const auto cubes=manager.firedodoRadianceCubeCount();
            const auto& data=manager.firedodoProbeData();
            stage="default-probe-readiness";
            captured=manager.firedodoActiveMapCount()>0 && data.refIndex[0][0]==0 &&
                std::isfinite(data.refParams[0].mV[2]) && data.refParams[0].mV[2]>0.f;
            if(!captured) diagnostics="reason=default-probe-not-ready";
            else if(!nativeDefaults)
            {
                stage="default-radiance";
                captured=captureWaterDefaultRadiance(api,manager.firedodoRadianceTextureName(),
                    manager.firedodoProbeResolution(),cubes,frame,frame,candidate.radiance,&diagnostics)==WaterProbeCheck::Ready;
            }
            if(captured && !nativeDefaults)
            {
                stage="default-irradiance";
                WaterIrradianceArraySnapshot irradiance;
                const auto texture=manager.firedodoIrradianceTextureName();
                captured=captureWaterIrradiance(api,texture,manager.firedodoIrradianceResolution(),
                    manager.firedodoIrradianceCubeCount(),std::vector<std::uint32_t>{0},
                    frame,frame,irradiance,&diagnostics)==WaterIrradianceCheck::Ready;
                if(captured) captured=candidate.irradiance.capture(frame,frame,texture,
                    manager.firedodoIrradianceCubeCount(),
                    irradiance.cubes()[0].mips)==WaterProbeCheck::Ready;
            }
            candidate.maxProbeLod=manager.firedodoMaxProbeLOD();
            candidate.irradianceScale=data.refParams[0].mV[0];
            candidate.radianceScale=data.refParams[0].mV[1];
            std::copy_n(data.refSphere[0].mV,3,candidate.defaultProbeCenterEye.begin());
            // Automatically placed probes use a fixed sky sphere in GLSL.
            candidate.defaultProbeRadius=4096.f;
            if(captured && nativeDefaults)
            {
                // Main-view metadata is still observed above. No GL cube
                // image query or upload belongs to this alternative provider.
                stage="native-default-publication";
                nativeDefaults->radianceScale=candidate.radianceScale;
                nativeDefaults->irradianceScale=candidate.irradianceScale;
                captured=nativeDefaults->valid();
            }
        }
        else if(captured)
        {
            // The world path must first witness the actual bound main-view
            // shader. An unobserved fallback never invents zero reflection.
            captured=false; stage="reflection-fallback";
            diagnostics="reason=class2-main-world-binding-not-witnessed";
        }
    }
    catch(const std::exception&) { captured=false; diagnostics="reason=exception"; }
    const auto nativeMetadata=nativeDefaults?nativeDefaults->metadata():ReflectionProbeSourceInputs{};
    captured=captured && candidate.validFor(frame,nativeDefaults?&nativeMetadata:nullptr);
    LL_INFOS("Firedodo") << "NativePbrTerrainLightingCapture " << (captured?"PASS":"FAIL")
        << " frame=" << frame << " stage=" << stage << " defaultProbes=" << candidate.probesEnabled
        << " brdfOwned=" << (candidate.brdf.validate()==SkyTextureCheck::Ready)
        << " radianceOwned=" << candidate.radiance.ready() << " irradianceOwned=" << candidate.irradiance.ready()
        << " nativeDefaults=" << (nativeDefaults && nativeDefaults->valid())
        << " probeImageImports=" << (nativeDefaults?0:(captured?2:0))
        << " spatialProbes=0 " << diagnostics << LL_ENDL;
    if(captured) output=std::move(candidate);
    return captured;
}


inline bool captureNativeAlphaProbes(firedodo_native::Id frame,std::uint32_t level,
    const firedodo_native::TerrainPbrLightingSnapshot& lighting,
    firedodo_native::AlphaProbeSnapshot& output)
{
    using namespace firedodo_native;
    AlphaProbeSnapshot candidate;
    WaterProbeVolumeSnapshot volume;
    WaterIrradianceArraySnapshot irradiance;
    const char* stage="policy"; std::string diagnostic;
    bool captured=level>0 && level<=3 && lighting.validFor(frame) && lighting.probesEnabled;
    std::size_t boxCount=0,manualCount=0;
    try
    {
        if(captured)
        {
            auto& manager=gPipeline.mReflectionMapManager;
            stage="volume";
            // Irradiance has no radiance scratch cubes. Each reference must fit
            // the actual array that this ordinary-alpha stage will sample.
            captured=captureAlphaProbeVolume(manager.firedodoProbeData(),frame,frame,
                manager.firedodoProbeUniformBufferName(),manager.firedodoIrradianceCubeCount(),
                volume,&diagnostic)==WaterProbeVolumeCheck::Ready;
            if(captured)
            {
                for(const auto& influence:volume.influences())
                {
                    if(influence.index[3]<0) ++boxCount;
                    if(influence.index[3]!=0) ++manualCount;
                }
                stage="irradiance"; gGL.flush();
                struct Api
                {
                    decltype(::glGetTextureSubImage) glGetTextureSubImage=::glGetTextureSubImage;
                    decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                    decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
                    decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
                } api;
                captured=captureWaterIrradiance(api,manager.firedodoIrradianceTextureName(),
                    manager.firedodoIrradianceResolution(),manager.firedodoIrradianceCubeCount(),
                    alphaProbeIrradianceCubeIndices(volume),frame,frame,irradiance,&diagnostic)==WaterIrradianceCheck::Ready;
            }
            if(captured)
            {
                stage="owned-packet";
                const auto check=candidate.capture(frame,frame,level,std::move(volume),std::move(irradiance),
                    lighting.environmentTransform);
                captured=candidate.validFor(frame);
                diagnostic=captured?"ready":
                    "spatial-probe-packet-check-"+std::to_string(static_cast<unsigned>(check));
            }
        }
    }
    catch(const std::exception&) { captured=false; diagnostic="exception"; }
    LL_INFOS("Firedodo") << "NativeAlphaSpatialIrradianceProbeCapture " << (captured?"PASS":"FAIL")
        << " frame=" << frame << " stage=" << stage << " probeLevel=" << level
        << " influences=" << candidate.volume().influences().size()
        << " boxes=" << boxCount << " manual=" << manualCount
        << " neighbors=" << candidate.volume().neighborCount()
        << " irradianceCubes=" << candidate.irradiance().cubes().size()
        << " irradianceValues=" << candidate.irradiance().valueCount()
        << " radianceReadbacks=0 sceneImageReadbacks=0 reason=" << diagnostic << LL_ENDL;
    if(captured) output=std::move(candidate);
    return captured;
}


inline bool captureNativePbrProbes(firedodo_native::Id frame,
    const firedodo_native::TerrainPbrLightingSnapshot& lighting,
    const firedodo_native::AlphaProbeSnapshot& ambient,
    firedodo_native::PbrProbeSnapshot& output)
{
    using namespace firedodo_native;
    PbrProbeSnapshot candidate; WaterProbeArraySnapshot local;
    const char* stage="policy"; std::string diagnostic;
    std::vector<std::uint32_t> cubeIndices; std::uint64_t requiredValues=0;
    bool captured=lighting.validFor(frame) && lighting.probesEnabled && ambient.validFor(frame);
    try
    {
        if(captured)
        {
            const auto& cubes=ambient.irradiance().cubes();
            for(std::size_t index=1;index<cubes.size();++index) cubeIndices.push_back(cubes[index].cubeIndex);
            stage="radiance-source";
            auto& manager=gPipeline.mReflectionMapManager;
            captured=lighting.radiance.resource()==manager.firedodoRadianceTextureName() &&
                lighting.radiance.arrayCubes()==manager.firedodoRadianceCubeCount();
            if(!captured) diagnostic="stale-default-radiance-source";
            if(captured)
            {
                stage="radiance-budget";
                const auto check=pbrLocalRadianceBudget(lighting.radiance.valueCount(),cubeIndices.size(),requiredValues);
                captured=check==WaterProbeArrayCheck::Ready;
                if(!captured) diagnostic="local-radiance-preflight-check-"+std::to_string(static_cast<unsigned>(check));
            }
            if(captured)
            {
                stage="local-radiance"; gGL.flush();
                struct Api
                {
                    decltype(::glGetTextureSubImage) glGetTextureSubImage=::glGetTextureSubImage;
                    decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                    decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
                    decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
                } api;
                captured=captureWaterLocalRadiance(api,manager.firedodoRadianceTextureName(),
                    manager.firedodoProbeResolution(),manager.firedodoRadianceCubeCount(),cubeIndices,
                    frame,ambient.revision(),local,&diagnostic)==WaterProbeArrayCheck::Ready;
            }
            if(captured)
            {
                stage="owned-packet";
                const auto check=candidate.capture(ambient,lighting.radiance,std::move(local),lighting.maxProbeLod);
                captured=candidate.validFor(frame);
                diagnostic=captured?"ready":"pbr-spatial-probe-check-"+std::to_string(static_cast<unsigned>(check));
            }
        }
    }
    catch(const std::exception&) { captured=false; diagnostic="exception"; }
    LL_INFOS("Firedodo") << "NativePbrSpatialProbeCapture " << (captured?"PASS":"FAIL")
        << " frame=" << frame << " stage=" << stage
        << " probeLevel=" << ambient.probeLevel() << " influences=" << ambient.volume().influences().size()
        << " localRadianceCubes=" << cubeIndices.size() << " requiredRadianceValues=" << requiredValues
        << " radianceValueLimit=" << WaterProbeArraySnapshot::maxValues
        << " radianceValues=" << candidate.localRadiance().valueCount()
        << " emptyLocalBankValidated=" << candidate.localRadiance().emptyValidated()
        << " mips=" << candidate.defaultRadiance().mips().size()
        << " maxProbeLod=" << candidate.maxProbeLod()
        << " irradianceReused=1 defaultRadianceReused=1 sceneImageReadbacks=0 reason=" << diagnostic << LL_ENDL;
    if(captured) output=std::move(candidate);
    return captured;
}
// </FS:Firedodo>
