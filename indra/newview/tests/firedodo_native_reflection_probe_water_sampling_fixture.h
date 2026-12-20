// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Included inside probe_water_checkpoint_test, after the independent GL source.
// Sampling-only GPU regression: actual native helper text versus independent GL
// texture operations. It does not certify the complete class3 water program.
static std::vector<std::array<float,2>> samplingCoordinates()
{
    const float axis[]={-2.f,-1.25f,-1.f,-.25f,0.f,.25f,.5f,.75f,1.f,1.25f,2.f};
    std::vector<std::array<float,2>> result;
    for(float y:axis)for(float x:axis)result.push_back({x,y});
    for(float boundary:{.25f,.5f,.75f})for(float direction:{-1.f,1.f})
    {
        const float adjacent=std::nextafter(boundary,direction<0?0.f:1.f);
        result.push_back({adjacent,.375f});result.push_back({.625f,adjacent});
    }
    check(result.size()==133,"fixed authored UV census including boundary-adjacent float values");return result;
}
static std::string samplingNativeSource()
{
    return std::string(nativeWaterShader())+R"HLSL(
cbuffer SamplingAuthored:register(b9){float2 authoredUv;};
float4 samplingVs(uint id:SV_VertexID):SV_Position {
 float2 uv=float2((id<<1)&2,id&2);return float4(uv*float2(2,-2)+float2(-1,1),0,1);}
struct SamplingResult{float4 color:SV_Target0;float4 values:SV_Target1;};
SamplingResult samplingPs(float4 position:SV_Position){SamplingResult o;
 o.color=sampleWaterSceneColor(authoredUv,0);
 o.values=float4(sampleWaterSceneDepth(authoredUv,0),sampleWaterSceneExclusion(authoredUv,0),sceneExtent);return o;}
// Actual executed counterfactual: only the texture extent supplied to the same
// original point-address function is changed back to the render viewport.
SamplingResult wrongRenderExtentPs(float4 position:SV_Position){SamplingResult o;
 int2 pixel=waterNativePointPixel(authoredUv,WATER_NATIVE_COLOR_U,WATER_NATIVE_COLOR_V,uint2(sceneExtent));
 o.color=sceneColor.Load(int3(pixel,0));
 o.values=float4(sceneDepth.Load(int3(pixel,0)),exclusionMask.Load(int3(pixel,0)),sceneExtent);return o;}
float samplingMaskPs(float4 position:SV_Position):SV_Target0 {
 return sceneDepth.Load(int3(int2(position.xy),0))>.4?1:0;}
)HLSL";
}
static std::string samplingGlSource()
{
    // These are the original waterF texture operations, isolated from lighting,
    // wave interpolation and refraction arithmetic rather than reimplemented.
    return R"GLSL(
uniform sampler2D screenTex;uniform sampler2D depthMap;uniform sampler2D exclusionTex;
uniform vec2 authoredUv;layout(location=0)out vec4 sampledColor;layout(location=1)out vec4 sampledValues;
void main(){sampledColor=texture(screenTex,authoredUv);
sampledValues=vec4(texture(depthMap,authoredUv).r,texture(exclusionTex,authoredUv).r,256,256);}
)GLSL";
}
static std::vector<std::uint8_t> concatenate(const std::vector<std::uint8_t>& a,const std::vector<std::uint8_t>& b)
{auto result=a;result.insert(result.end(),b.begin(),b.end());return result;}

struct NativeSampling {
    Com<ID3D12RootSignature> root;Com<ID3D12PipelineState> sample,wrong,maskPipeline;
    Com<ID3D12DescriptorHeap> srv,rtv;Com<ID3D12Resource> constants,mask;
    std::array<Com<ID3D12Resource>,2> outputs;Extent extent{};
    NativeSampling(ID3D12Device* device,ID3D12Resource* color,ID3D12Resource* depth,Extent size,unsigned wrap):extent(size)
    {
        const char* codes[]={"0","1","2"};
        const D3D_SHADER_MACRO defines[]={{"WATER_NATIVE_SCENE","1"},
            {"WATER_NATIVE_COLOR_POINT","1"},{"WATER_NATIVE_DEPTH_POINT","1"},{"WATER_NATIVE_EXCLUSION_POINT","1"},
            {"WATER_NATIVE_COLOR_U",codes[wrap]},{"WATER_NATIVE_COLOR_V",codes[wrap]},
            {"WATER_NATIVE_DEPTH_U",codes[wrap]},{"WATER_NATIVE_DEPTH_V",codes[wrap]},
            {"WATER_NATIVE_EXCLUSION_U",codes[wrap]},{"WATER_NATIVE_EXCLUSION_V",codes[wrap]},{nullptr,nullptr}};
        const auto source=samplingNativeSource();Com<ID3DBlob> vertex,good,bad,maskPixel,error,serialized;
        const auto compile=[&](const char* entry,const char* target,Com<ID3DBlob>& output) {
            const auto hr=D3DCompile(source.data(),source.size(),"actual-water-scene-sampling",defines,nullptr,entry,target,
                D3DCOMPILE_ENABLE_STRICTNESS,0,&output,&error);
            if(FAILED(hr) && error)std::cerr.write(static_cast<const char*>(error->GetBufferPointer()),std::streamsize(error->GetBufferSize()));
            check(SUCCEEDED(hr),std::string("compile appended entry on full actual nativeWaterShader: ")+entry);
        };
        compile("samplingVs","vs_5_0",vertex);compile("samplingPs","ps_5_0",good);
        compile("wrongRenderExtentPs","ps_5_0",bad);compile("samplingMaskPs","ps_5_0",maskPixel);
        D3D12_DESCRIPTOR_RANGE range{};range.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV;range.NumDescriptors=3;
        range.BaseShaderRegister=2;range.OffsetInDescriptorsFromTableStart=0;
        D3D12_ROOT_PARAMETER parameters[3]{};
        parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;parameters[0].Descriptor.ShaderRegister=0;
        parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[1].Constants.ShaderRegister=9;parameters[1].Constants.Num32BitValues=2;
        parameters[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[2].DescriptorTable={1,&range};
        for(auto& parameter:parameters)parameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        const D3D12_ROOT_SIGNATURE_DESC rd={3,parameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        check(SUCCEEDED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error)) &&
            SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root))),
            "sampling-only root retains actual WaterConstants b0 and original scene registers t2/t3/t4");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};pipelineDefaults(pd);pd.pRootSignature=root.Get();
        pd.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};pd.DepthStencilState.DepthEnable=FALSE;
        pd.NumRenderTargets=2;pd.RTVFormats[0]=pd.RTVFormats[1]=DXGI_FORMAT_R32G32B32A32_FLOAT;
        pd.BlendState.IndependentBlendEnable=TRUE;pd.BlendState.RenderTarget[1]=pd.BlendState.RenderTarget[0];
        pd.PS={good->GetBufferPointer(),good->GetBufferSize()};
        check(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&sample))),"actual point helper sampling PSO");
        pd.PS={bad->GetBufferPointer(),bad->GetBufferSize()};
        check(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&wrong))),"executed wrong-render-extent control PSO");
        pd.NumRenderTargets=1;pd.RTVFormats[0]=DXGI_FORMAT_R8_UNORM;pd.RTVFormats[1]=DXGI_FORMAT_UNKNOWN;
        pd.PS={maskPixel->GetBufferPointer(),maskPixel->GetBufferSize()};
        check(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&maskPipeline))),"independent asymmetric native R8 mask producer");
        D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=3;
        check(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv))),"sampling targets RTV ownership");
        hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        check(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&srv))),"sampling texture descriptor ownership");
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.DepthOrArraySize=d.MipLevels=1;
        d.SampleDesc.Count=1;d.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;d.Height=1;
        d.Width=samplingCoordinates().size();d.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        auto handle=rtv->GetCPUDescriptorHandleForHeapStart();const auto step=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        for(auto& output:outputs) {
            check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_RENDER_TARGET,
                nullptr,IID_PPV_ARGS(&output))),"owned complete sampling float output");
            device->CreateRenderTargetView(output.Get(),nullptr,handle);handle.ptr+=step;
        }
        d.Width=extent.width;d.Height=extent.height;d.Format=DXGI_FORMAT_R8_UNORM;
        check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_RENDER_TARGET,
            nullptr,IID_PPV_ARGS(&mask))),"original native R8 exclusion bytes without CPU image input");
        device->CreateRenderTargetView(mask.Get(),nullptr,handle);
        auto descriptor=srv->GetCPUDescriptorHandleForHeapStart();
        const auto srvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        ID3D12Resource* textures[]={color,depth,mask.Get()};
        const DXGI_FORMAT formats[]={DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R24_UNORM_X8_TYPELESS,DXGI_FORMAT_R8_UNORM};
        for(unsigned i=0;i<3;++i) {
            D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Format=formats[i];view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
            view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;view.Texture2D.MipLevels=1;
            device->CreateShaderResourceView(textures[i],&view,descriptor);descriptor.ptr+=srvStep;
        }
        heap.Type=D3D12_HEAP_TYPE_UPLOAD;d={};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=256;
        d.Height=d.DepthOrArraySize=d.MipLevels=1;d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,IID_PPV_ARGS(&constants))),"retained actual WaterConstants upload");
        const auto values=waterDrawConstants(WaterDrawMatrices{},WaterParameters{},sourceSize,sourceSize,11.f);
        void* data=nullptr;const D3D12_RANGE empty{};
        check(SUCCEEDED(constants->Map(0,&empty,&data)),"map actual sampling constant scalar block");
        std::memset(data,0,256);std::memcpy(data,values.data(),sizeof(values));constants->Unmap(0,nullptr);
    }
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::array<Readback,2>& good,std::array<Readback,2>& bad,Readback& maskRead)
    {
        transition(list,color,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(list,depth,D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        list->SetGraphicsRootSignature(root.Get());ID3D12DescriptorHeap* heaps[]={srv.Get()};list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootConstantBufferView(0,constants->GetGPUVirtualAddress());
        list->SetGraphicsRootDescriptorTable(2,srv->GetGPUDescriptorHandleForHeapStart());
        const float initial[2]={};list->SetGraphicsRoot32BitConstants(1,2,initial,0);
        auto maskRtv=rtv->GetCPUDescriptorHandleForHeapStart();
        maskRtv.ptr+=2*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        list->OMSetRenderTargets(1,&maskRtv,FALSE,nullptr);list->SetPipelineState(maskPipeline.Get());
        D3D12_VIEWPORT vp={0,0,float(extent.width),float(extent.height),0,1};
        D3D12_RECT rect={0,0,LONG(extent.width),LONG(extent.height)};
        list->RSSetViewports(1,&vp);list->RSSetScissorRects(1,&rect);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);list->DrawInstanced(3,1,0,0);
        transition(list,mask.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        maskRead.record(device,list,mask.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        const auto coordinates=samplingCoordinates();auto outputRtv=rtv->GetCPUDescriptorHandleForHeapStart();
        for(unsigned wrongExtent=0;wrongExtent<2;++wrongExtent) {
            list->OMSetRenderTargets(2,&outputRtv,TRUE,nullptr);list->SetPipelineState(wrongExtent?wrong.Get():sample.Get());
            for(unsigned at=0;at<coordinates.size();++at) {
                vp={float(at),0,1,1,0,1};rect={LONG(at),0,LONG(at+1),1};
                list->RSSetViewports(1,&vp);list->RSSetScissorRects(1,&rect);
                list->SetGraphicsRoot32BitConstants(1,2,coordinates[at].data(),0);list->DrawInstanced(3,1,0,0);
            }
            for(unsigned plane=0;plane<2;++plane)(wrongExtent?bad:good)[plane].record(device,list,outputs[plane].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET);
        }
        transition(list,color,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(list,depth,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
    }
};

struct GlSampling {
    GlOracle& gl;GLuint framebuffer=0,mask=0,maskProgram=0,program=0;std::array<GLuint,2> output{};
    PFNGLDRAWBUFFERSPROC drawBuffers=entry<PFNGLDRAWBUFFERSPROC>("glDrawBuffers");
    PFNGLUNIFORM2FVPROC uniform2=entry<PFNGLUNIFORM2FVPROC>("glUniform2fv");
    Extent extent{};
    GlSampling(GlOracle& oracle,Extent size,unsigned wrap):gl(oracle),extent(size)
    {
        const auto vertex=stock("class1/interface/copyV.glsl");program=gl.program(vertex,samplingGlSource());
        maskProgram=gl.program(vertex,R"GLSL(uniform sampler2D depthMap;out float mask;
void main(){mask=texelFetch(depthMap,ivec2(gl_FragCoord.xy),0).r>.4?1:0;})GLSL");
        gl.api.glGenFramebuffers(1,&framebuffer);gl.api.glBindFramebuffer(GL_FRAMEBUFFER,framebuffer);
        glGenTextures(1,&mask);glBindTexture(GL_TEXTURE_2D,mask);
        glTexImage2D(GL_TEXTURE_2D,0,GL_R8,extent.width,extent.height,0,GL_RED,GL_UNSIGNED_BYTE,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        gl.api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,mask,0);glDrawBuffer(GL_COLOR_ATTACHMENT0);
        check(gl.api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"independent GL R8 mask framebuffer");
        glDisable(GL_DEPTH_TEST);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);glDisable(GL_DITHER);glDisable(GL_SCISSOR_TEST);
        glViewport(0,0,extent.width,extent.height);gl.api.glUseProgram(maskProgram);
        gl.api.glUniform1i(gl.api.glGetUniformLocation(maskProgram,"depthMap"),0);
        gl.api.glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,gl.depth);gl.draw(maskProgram);
        glGenTextures(2,output.data());const GLenum attachments[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1};
        for(unsigned i=0;i<2;++i) {
            glBindTexture(GL_TEXTURE_2D,output[i]);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,GLsizei(samplingCoordinates().size()),1,0,GL_RGBA,GL_FLOAT,nullptr);
            gl.api.glFramebufferTexture2D(GL_FRAMEBUFFER,attachments[i],GL_TEXTURE_2D,output[i],0);
        }
        drawBuffers(2,attachments);
        check(gl.api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"independent GL sampling float outputs");
        const GLint wrapModes[]={GL_CLAMP_TO_EDGE,GL_REPEAT,GL_MIRRORED_REPEAT};
        const GLuint textures[]={gl.color,gl.depth,mask};const char* names[]={"screenTex","depthMap","exclusionTex"};
        gl.api.glUseProgram(program);
        for(unsigned i=0;i<3;++i) {
            gl.api.glActiveTexture(GL_TEXTURE0+i);glBindTexture(GL_TEXTURE_2D,textures[i]);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrapModes[wrap]);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrapModes[wrap]);
            gl.api.glUniform1i(gl.api.glGetUniformLocation(program,names[i]),GLint(i));
        }
        const auto coordinates=samplingCoordinates();const auto uv=gl.api.glGetUniformLocation(program,"authoredUv");
        check(uv>=0,"GL original texture operation consumes actual authored UV");
        for(unsigned at=0;at<coordinates.size();++at) {
            glViewport(GLint(at),0,1,1);uniform2(uv,1,coordinates[at].data());gl.draw(program);
        }
        gl.api.glActiveTexture(GL_TEXTURE0);check(glGetError()==GL_NO_ERROR && debugErrors==0,"independent original GL texture sampling executes cleanly");
    }
    std::vector<std::uint8_t> read() const
    {
        std::vector<std::uint8_t> result(samplingCoordinates().size()*32);
        for(unsigned i=0;i<2;++i)gl.api.glGetTextureImage(output[i],0,GL_RGBA,GL_FLOAT,GLsizei(result.size()/2),result.data()+i*result.size()/2);
        check(glGetError()==GL_NO_ERROR,"every GL sampling float component observed");return result;
    }
    std::vector<std::uint8_t> maskBytes() const
    {
        std::vector<std::uint8_t> raw(std::size_t(extent.width)*extent.height),result(raw.size());
        gl.api.glGetTextureImage(mask,0,GL_RED,GL_UNSIGNED_BYTE,GLsizei(raw.size()),raw.data());
        for(unsigned y=0;y<extent.height;++y)std::memcpy(result.data()+std::size_t(y)*extent.width,
            raw.data()+std::size_t(extent.height-1-y)*extent.width,extent.width);
        check(glGetError()==GL_NO_ERROR,"independent GL R8 bytes retain canonical top rows");return result;
    }
    ~GlSampling() {
        gl.api.glUseProgram(0);gl.api.glBindFramebuffer(GL_FRAMEBUFFER,0);
        gl.api.glDeleteProgram(program);gl.api.glDeleteProgram(maskProgram);gl.api.glDeleteFramebuffers(1,&framebuffer);
        glDeleteTextures(2,output.data());glDeleteTextures(1,&mask);gl.api.glActiveTexture(GL_TEXTURE0);
    }
};

static void sampleCheckpoint(ID3D12Device* device,ID3D12CommandQueue* queue,ReflectionProbeWaterCheckpoint& checkpoint,
    GlOracle& gl,Extent extent,const std::filesystem::path& folder,const std::string& name)
{
    static bool sourcesSaved=false;
    if(!sourcesSaved) {
        const auto coordinates=samplingCoordinates();std::vector<std::uint8_t> raw(coordinates.size()*sizeof(coordinates[0]));
        std::memcpy(raw.data(),coordinates.data(),raw.size());save(folder/"sampling-coordinates-f32.bin",raw);
        const auto native=samplingNativeSource(),oracle=samplingGlSource();
        save(folder/"sampling-native.hlsl",{native.begin(),native.end()});save(folder/"sampling-oracle.glsl",{oracle.begin(),oracle.end()});
        const auto original=stock("class3/environment/waterF.glsl");
        check(original.find("texture(exclusionTex, distort).r")!=std::string::npos &&
            original.find("texture(depthMap, distort).r")!=std::string::npos &&
            original.find("texture(screenTex, distort2).g")!=std::string::npos,"sampling-only oracle retains original class3 texture operations");
        save(folder/"sampling-stock-waterF.glsl",{original.begin(),original.end()});sourcesSaved=true;
    }
    const char* wraps[]={"clamp","repeat","mirror"};
    for(unsigned wrap=0;wrap<3;++wrap) {
        NativeSampling native(device,checkpoint.color(),checkpoint.depth(),extent,wrap);
        CloudCommandContext commands;check(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"sampling caller-list recording");
        std::array<Readback,2> good,bad;Readback mask;
        native.record(device,commands.list(),checkpoint.color(),checkpoint.depth(),good,bad,mask);
        GlSampling oracle(gl,extent,wrap);const auto expected=oracle.read(),glMask=oracle.maskBytes();
        check(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"actual native sampling and executed counterfactual retire");
        const auto actual=concatenate(good[0].read(true),good[1].read(true));
        const auto counterfactual=concatenate(bad[0].read(true),bad[1].read(true)),nativeMask=mask.read(true);
        const auto prefix="sampling-"+name+"-"+wraps[wrap];
        save(folder/(prefix+"-native-f32.bin"),actual);save(folder/(prefix+"-gl-f32.bin"),expected);
        save(folder/(prefix+"-wrong-render-extent-f32.bin"),counterfactual);
        if(!wrap) {save(folder/("sampling-"+name+"-native-mask-r8.bin"),nativeMask);save(folder/("sampling-"+name+"-gl-mask-r8.bin"),glMask);}
        check(nativeMask==glMask && std::find(nativeMask.begin(),nativeMask.end(),0)!=nativeMask.end() &&
            std::find(nativeMask.begin(),nativeMask.end(),255)!=nativeMask.end(),"all independently GPU-produced asymmetric mask bytes match");
        check(actual==expected,"every original RGB/depth/mask point sample is bit exact at independent texture/render extents");
        const auto count=samplingCoordinates().size();unsigned rgbWrong=0,depthWrong=0,maskWrong=0;
        for(std::size_t i=0;i<count;++i) {
            bool rgb=false;for(unsigned c=0;c<3;++c)rgb=rgb || word(counterfactual,i*16+c*4)!=word(expected,i*16+c*4);rgbWrong+=rgb;
            depthWrong+=word(counterfactual,count*16+i*16)!=word(expected,count*16+i*16);
            maskWrong+=word(counterfactual,count*16+i*16+4)!=word(expected,count*16+i*16+4);
            for(unsigned axis=0;axis<2;++axis) {
                float render=0;const auto bits=word(actual,count*16+i*16+8+axis*4);std::memcpy(&render,&bits,4);
                check(render==float(sourceSize),"actual b0 sceneExtent remains the square render viewport");
            }
        }
        if(extent.width!=sourceSize || extent.height!=sourceSize)check(rgbWrong && depthWrong && maskWrong,
            "actual wrong-render-extent control is decisive independently for RGB/depth/exclusion");
        else check(actual==counterfactual,"same extent native point path preserves its existing output bits");
        std::cout<<"sampling extent="<<extent.width<<"x"<<extent.height<<" wrap="<<wraps[wrap]
            <<" authoredUvs="<<count<<" rgbWrong="<<rgbWrong<<" depthWrong="<<depthWrong<<" maskWrong="<<maskWrong<<std::endl;
    }
}
