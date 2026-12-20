// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Fixed-input sampler controls only. No production shader or renderer changes.
#define FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN 1
#include "firedodo_impostor_material_replay_test.cpp"
#undef FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN

namespace sampling_replay
{
namespace material=material_replay;
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
using Image=material::Image;
static unsigned checks=0;
static void demand(bool value,const std::string& text) { vertex::require(value,text); }
static void status(HRESULT value,const char* text) { vertex::hr(value,text); }
static void check(bool value,const char* text) { ++checks; demand(value,text); }
static const char* samplingHLSL=R"(
cbuffer FixedInputs:register(b0) { float4 fixedInput[3]; uint4 textureSwizzle; };
Texture2D<float4> diffuseMap:register(t0); SamplerState diffuseSampler:register(s0);
float4 vs(uint id:SV_VertexID):SV_Position {
    return float4(id==2?3:-1,id==1?3:-1,0,1);
}
struct POut { float4 sampled:SV_Target0; float4 echoA:SV_Target1; float4 echoB:SV_Target2; };
float component(float4 value,uint lane) { if(lane==4)return 0; if(lane==5)return 1; return value[lane]; }
POut ps() {
    float4 value;
    if(fixedInput[1].w==0) value=diffuseMap.SampleLevel(diffuseSampler,fixedInput[0].xy,fixedInput[1].z);
    else value=diffuseMap.SampleGrad(diffuseSampler,fixedInput[0].xy,fixedInput[0].zw,fixedInput[1].xy);
    POut output; output.sampled=float4(component(value,textureSwizzle.x),component(value,textureSwizzle.y),component(value,textureSwizzle.z),component(value,textureSwizzle.w));
    output.echoA=fixedInput[0]; output.echoB=fixedInput[1]; return output;
}
)";
static const char* samplingVS=R"(#version 450 core
void main() { gl_Position=vec4(gl_VertexID==2?3:-1,gl_VertexID==1?3:-1,0,1); }
)";
static const char* samplingFS=R"(#version 450 core
uniform sampler2D diffuseMap; uniform vec4 fixedInput[3];
layout(location=0) out vec4 sampled; layout(location=1) out vec4 echoA; layout(location=2) out vec4 echoB;
void main() {
    if(fixedInput[1].w==0) sampled=textureLod(diffuseMap,fixedInput[0].xy,fixedInput[1].z);
    else sampled=textureGrad(diffuseMap,fixedInput[0].xy,fixedInput[0].zw,-fixedInput[1].xy);
    echoA=fixedInput[0]; echoB=fixedInput[1];
}
)";
struct Sample { std::array<float,12> input{}; std::string uvOrigin,gradientOrigin,lodOrigin; };
struct Observed { std::array<float,4> uvDx{},dyLod{}; };
static json::array values(const float* data,std::size_t count)
{ json::array out; for(std::size_t at=0;at<count;++at) out.push_back(data[at]); return out; }
static json::array bits(const float* data,std::size_t count)
{ json::array out; for(std::size_t at=0;at<count;++at) out.push_back(vertex::bits(data[at])); return out; }
static std::vector<Sample> samples(const std::array<Observed,2>& observed,unsigned lastMip)
{
    demand(lastMip<=13,"bounded exact accessible mip range");
    for(const auto& item:observed) for(const auto* plane:{&item.uvDx,&item.dyLod})
        for(auto value:*plane) demand(std::isfinite(value),"every CPU constant from the UV observer is finite");
    const std::array<const char*,2> origins{{"gl","nativeSnap"}};
    std::vector<std::pair<std::string,float>> lods;
    for(unsigned at=0;at<=lastMip;++at) lods.emplace_back("integer-"+std::to_string(at),float(at));
    lods.emplace_back("observer-gl",observed[0].dyLod[3]); lods.emplace_back("observer-nativeSnap",observed[1].dyLod[3]);
    const float floor=std::floor(observed[0].dyLod[3]);
    lods.emplace_back("gl-floor-plus-quarter",floor+.25f); lods.emplace_back("gl-floor-plus-half",floor+.5f);
    lods.emplace_back("gl-floor-plus-three-quarters",floor+.75f);
    lods.emplace_back("gl-minus-one-256",observed[0].dyLod[3]-1.f/256.f); lods.emplace_back("gl-plus-one-256",observed[0].dyLod[3]+1.f/256.f);
    lods.emplace_back("gl-minus-one-16",observed[0].dyLod[3]-1.f/16.f); lods.emplace_back("gl-plus-one-16",observed[0].dyLod[3]+1.f/16.f);
    lods.emplace_back("gl-minus-one-8",observed[0].dyLod[3]-1.f/8.f); lods.emplace_back("gl-plus-one-8",observed[0].dyLod[3]+1.f/8.f);
    std::vector<Sample> out;
    for(unsigned uv=0;uv<2;++uv) {
        for(const auto& lod:lods) { Sample item; item.uvOrigin=origins[uv]; item.lodOrigin=lod.first;
            item.input[0]=observed[uv].uvDx[0]; item.input[1]=observed[uv].uvDx[1];
            item.input[6]=std::clamp(lod.second,0.f,float(lastMip)); out.push_back(std::move(item)); }
        for(unsigned gradient=0;gradient<2;++gradient) { Sample item; item.uvOrigin=origins[uv]; item.gradientOrigin=origins[gradient];
            item.input[0]=observed[uv].uvDx[0]; item.input[1]=observed[uv].uvDx[1];
            item.input[2]=observed[gradient].uvDx[2]; item.input[3]=observed[gradient].uvDx[3];
            item.input[4]=observed[gradient].dyLod[0]; item.input[5]=observed[gradient].dyLod[1]; item.input[7]=1; out.push_back(std::move(item)); }
    }
    demand(!out.empty()&&out.size()<=512,"bounded fixed-input sample list without deduplication"); return out;
}
static void bound(const json::object& declared,const std::vector<std::uint8_t>& bytes)
{
    raster::boundBytes(declared,bytes,64u*1024u*1024u);
    demand(std::string(declared.at("sha256").as_string())==material::sha256(bytes),"exact frozen input SHA256");
}
struct Inputs {
    json::object uv; std::vector<std::uint8_t> uvBytes; std::array<Observed,2> observed{};
    unsigned draw=0,x=0,y=0; json::array planes;
};
static Inputs inputs(const std::filesystem::path& path,const std::vector<std::uint8_t>& vertexBytes,const std::vector<std::uint8_t>& materialBytes)
{
    Inputs result; result.uvBytes=vertex::read(path,8u*1024u*1024u); result.uv=json::parse(std::string(result.uvBytes.begin(),result.uvBytes.end())).as_object();
    demand(result.uv.at("schema")=="firedodo-impostor-uv-replay-v1"&&result.uv.at("technicalStatus")=="complete"&&
        result.uv.at("diagnosticOnly").as_bool()&&!result.uv.at("parityAccepted").as_bool(),"complete strictly diagnostic original UV report");
    bound(result.uv.at("inputVertex").as_object(),vertexBytes); bound(result.uv.at("inputMaterial").as_object(),materialBytes);
    demand(raster::integer(result.uv.at("width"))==512&&raster::integer(result.uv.at("height"))==512,"original UV report source extent");
    const auto& pixel=result.uv.at("knownPixel").as_object(); result.x=static_cast<unsigned>(raster::integer(pixel.at("x"),511)); result.y=static_cast<unsigned>(raster::integer(pixel.at("y"),511));
    demand(pixel.at("rows")=="top-first","original observed pixel coordinate convention");
    const std::array<const char*,2> origins{{"gl","nativeSnap"}};
    for(unsigned origin=0;origin<2;++origin) {
        const auto& known=pixel.at(origins[origin]).as_object(); demand(known.at("covered").as_bool(),"known diagnostic point is covered in both APIs");
        const auto owner=raster::number(known.at("drawIndexPlusOne")); demand(owner>=1&&owner<=64&&owner==std::floor(owner),"integral known original source owner");
        if(origin==0) result.draw=unsigned(owner)-1; else demand(result.draw==unsigned(owner)-1,"same original geometric draw owner in both APIs");
        const auto& image=result.uv.at("images").as_object().at(origins[origin]).as_object();
        const auto& declaredPlanes=image.at("planes").as_array(); demand(declaredPlanes.size()==4,"complete original UV four-plane observation");
        for(unsigned plane=0;plane<4;++plane) {
            auto proof=declaredPlanes[plane].as_object(); const std::filesystem::path relative=std::filesystem::u8path(std::string(proof.at("path").as_string()));
            demand(!relative.has_parent_path()&&relative.has_filename(),"UV artifact name stays in its declared directory"); const auto full=path.parent_path()/relative;
            const auto bytes=vertex::read(full,4u*512u*512u*sizeof(float)); bound(proof,bytes);
            const auto components=plane==3?1u:4u; demand(bytes.size()==std::size_t(512)*512*components*sizeof(float),"every original observer pixel retained");
            proof["path"]=full.u8string(); proof["origin"]=origins[origin]; proof["planeIndex"]=plane; result.planes.push_back(std::move(proof));
            if(plane<3) { std::array<float,4> observed{}; const auto offset=(std::size_t(result.y)*512+result.x)*4*sizeof(float); std::memcpy(observed.data(),bytes.data()+offset,sizeof(observed));
                const auto expected=raster::words<4>(known.at("bits").as_array()[plane]); demand(std::memcmp(observed.data(),expected.data(),sizeof(observed))==0,"fixed CPU constants bind exact original raw UV/gradient pixel words");
                if(plane==0) result.observed[origin].uvDx=observed; else if(plane==1) result.observed[origin].dyLod=observed;
                else demand(observed[0]==owner&&observed[2]!=0,"original raw owner and coverage bind the reported known pixel"); }
        }
    }
    return result;
}
static Image runNative(raster::NativeRaster& native,const AvatarSnapshot& source,unsigned drawIndex,const std::vector<Sample>& fixed)
{
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic; config.emissive=false;
    AvatarGraphicsPipeline signature; status(signature.create(native.device.Get(),config,source,nullptr,DXGI_FORMAT_D24_UNORM_S8_UINT),"exact original root signature only");
    const auto vs=vertex::compile(samplingHLSL,"vs","vs_5_0"),ps=vertex::compile(samplingHLSL,"ps","ps_5_0");
    D3D12_GRAPHICS_PIPELINE_STATE_DESC state{}; state.pRootSignature=signature.root();
    state.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; state.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
    state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
    state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; state.RasterizerState.CullMode=D3D12_CULL_MODE_NONE; state.RasterizerState.DepthClipEnable=TRUE;
    state.NumRenderTargets=3; state.BlendState.IndependentBlendEnable=TRUE;
    for(unsigned at=0;at<3;++at) { auto& blend=state.BlendState.RenderTarget[at]; blend.BlendEnable=FALSE;
        blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE; blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
        blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD; blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL; state.RTVFormats[at]=DXGI_FORMAT_R32G32B32A32_FLOAT; }
    state.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT; state.DepthStencilState.DepthEnable=FALSE; state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline; status(native.device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline)),"independent fixed-input geometry-free pipeline");
    AvatarResourceSet resources; status(resources.create(native.device.Get(),source),"original material resources and sampler descriptors");
    std::vector<std::uint8_t> bytes(fixed.size()*256); const auto& swizzle=source.states()[drawIndex].textureSwizzle;
    for(std::size_t at=0;at<fixed.size();++at) { std::memcpy(bytes.data()+at*256,fixed[at].input.data(),48);
        std::array<std::uint32_t,4> channels{}; for(unsigned lane=0;lane<4;++lane) { const auto value=swizzle[lane]; channels[lane]=value==0?4:value==1?5:value-6403; }
        std::memcpy(bytes.data()+at*256+48,channels.data(),sizeof(channels)); }
    auto cb=vertex::buffer(native.device.Get(),bytes.size(),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ); vertex::upload(cb.Get(),bytes.data(),bytes.size());
    TerrainTargetSet targets; const std::array<float,4> clear{}; const auto width=static_cast<unsigned>(fixed.size());
    status(targets.prepare(native.device.Get(),config,width,1,DXGI_FORMAT_D24_UNORM_S8_UINT,&clear),"fixed-input sample and exact input echo targets");
    CloudCommandContext commands; status(commands.create(native.device.Get(),native.queue.Get()),"owned fixed-input command context"); status(commands.begin(pipeline.Get()),"fixed-input native begin");
    auto* list=commands.list(); status(targets.reserve(commands.fence(),commands.recordingValue()),"fixed-input targets retain exact producer fence");
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE,3> rtvs{}; for(unsigned at=0;at<3;++at) { rtvs[at]=targets.rtv(at); list->ClearRenderTargetView(rtvs[at],clear.data(),0,nullptr); }
    const auto dsv=targets.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr); list->OMSetRenderTargets(3,rtvs.data(),FALSE,&dsv);
    list->SetGraphicsRootSignature(signature.root()); demand(resources.recordUploads(list),"original mip uploads without any rendered-color/depth input");
    ID3D12DescriptorHeap* heaps[]={resources.srvHeap(),resources.samplerHeap()}; list->SetDescriptorHeaps(2,heaps);
    const auto& draw=source.draws()[drawIndex]; list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::textureRoot,resources.srv(draw.textureIndex));
    list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::samplerRoot,resources.sampler(draw.samplerIndex)); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    for(unsigned at=0;at<width;++at) { const D3D12_VIEWPORT viewport{float(at),0,1,1,0,1}; const D3D12_RECT scissor{LONG(at),0,LONG(at+1),1};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->SetGraphicsRootConstantBufferView(AvatarGraphicsPipeline::constantRoot,cb->GetGPUVirtualAddress()+std::size_t(at)*256); list->DrawInstanced(3,1,0,0); }
    helpers::Reads reads; reads.record(native.device.Get(),list,{{targets.resource(0),targets.resource(1),targets.resource(2)}},targets.depth(),width,1,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_DEPTH_WRITE);
    const auto submitted=commands.submit(); if(FAILED(submitted)||FAILED(commands.wait(30000))) { std::cerr<<"FAIL: fixed-input native retirement uncertain; retaining owners by termination\n"<<std::flush; ExitProcess(2); }
    auto out=reads.read(); material::finite(out); return out;
}
struct GLFixed {
    impostor_test::Oracle& stock;
#define LOAD(type,name) type name=vertex::entry<type>(#name);
    LOAD(PFNGLFENCESYNCPROC,glFenceSync) LOAD(PFNGLCLIENTWAITSYNCPROC,glClientWaitSync) LOAD(PFNGLDELETESYNCPROC,glDeleteSync)
    LOAD(PFNGLDISABLEIPROC,glDisablei) LOAD(PFNGLCOLORMASKIPROC,glColorMaski) LOAD(PFNGLDRAWBUFFERSPROC,glDrawBuffers)
#undef LOAD
    explicit GLFixed(impostor_test::Oracle& owner):stock(owner) {}
    Image run(const ImpostorVertexWitness& witness,const ImpostorMaterialWitness& material,unsigned drawIndex,const std::vector<Sample>& fixed)
    {
        auto& api=stock.api; const auto program=api.glCreateProgram(); stock.attach(program,GL_VERTEX_SHADER,samplingVS); stock.attach(program,GL_FRAGMENT_SHADER,samplingFS); stock.link(program,"separate fixed-input sampling shaders");
        stock.program=program; api.glUseProgram(program); api.glBindVertexArray(stock.vao); const auto width=static_cast<unsigned>(fixed.size());
        GLuint framebuffer=0; std::array<GLuint,3> targets{}; api.glGenFramebuffers(1,&framebuffer); api.glBindFramebuffer(GL_FRAMEBUFFER,framebuffer); glGenTextures(3,targets.data());
        for(unsigned at=0;at<3;++at) { glBindTexture(GL_TEXTURE_2D,targets[at]); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,width,1,0,GL_RGBA,GL_FLOAT,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0+at,GL_TEXTURE_2D,targets[at],0); }
        const GLenum buffers[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2}; glDrawBuffers(3,buffers);
        demand(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"complete fixed-input GL MRTs");
        glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST); glDisable(GL_MULTISAMPLE); glDisable(GL_RASTERIZER_DISCARD);
        glDisable(GL_DITHER); glDisable(GL_FRAMEBUFFER_SRGB); glDisable(GL_COLOR_LOGIC_OP); glDisable(GL_POLYGON_OFFSET_FILL);
        for(unsigned at=0;at<3;++at) { glColorMaski(at,GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDisablei(GL_BLEND,at); }
        glClearColor(0,0,0,0); glClear(GL_COLOR_BUFFER_BIT); api.glActiveTexture(GL_TEXTURE0);
        const auto& binding=material.bindings[drawIndex]; const auto& image=material.textures[binding.textureIndex]; const auto& sampler=material.textures[material.samplerTextureIndices[binding.samplerIndex]];
        GLuint texture=0; glGenTextures(1,&texture); glBindTexture(GL_TEXTURE_2D,texture); glPixelStorei(GL_UNPACK_ALIGNMENT,1);
        const GLint format=image.format==SkyTextureFormat::SRGBA8?GL_SRGB8_ALPHA8:image.format==SkyTextureFormat::LinearRGBA32F?GL_RGBA32F:GL_RGBA8;
        for(std::size_t at=0;at<image.mips.size();++at) { const auto& mip=image.mips[at]; glTexImage2D(GL_TEXTURE_2D,static_cast<GLint>(at),format,mip.width,mip.height,0,GL_RGBA,image.format==SkyTextureFormat::LinearRGBA32F?GL_FLOAT:GL_UNSIGNED_BYTE,mip.bytes.data()); }
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(image.mips.size()-1));
        // GL default MAX_LOD is deliberately retained. Native uses the original production sampler descriptor; image MAX_LEVEL and SRV restrict actual mip images.
        const auto wrap=[](SkyTextureWrap value) { return value==SkyTextureWrap::Repeat?GL_REPEAT:value==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE; };
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(sampler.u)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(sampler.v));
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,sampler.filter==SkyTextureFilter::Point?GL_NEAREST:sampler.filter==SkyTextureFilter::Linear?GL_LINEAR:sampler.filter==SkyTextureFilter::NearestMipLinear?GL_NEAREST_MIPMAP_LINEAR:GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,sampler.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR);
        const auto& original=witness.states[drawIndex].textureSwizzle; const std::array<GLint,4> swizzle{{static_cast<GLint>(original[0]),static_cast<GLint>(original[1]),static_cast<GLint>(original[2]),static_cast<GLint>(original[3])}};
        glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,swizzle.data()); api.glUniform1i(api.glGetUniformLocation(program,"diffuseMap"),0);
        const auto location=api.glGetUniformLocation(program,"fixedInput[0]"); demand(location>=0,"fixed uniform input live in sampling and echo");
        for(unsigned at=0;at<width;++at) { glViewport(at,0,1,1); stock.vec4(location,2,fixed[at].input.data()); glDrawArrays(GL_TRIANGLES,0,3); }
        const auto fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0); demand(fence!=nullptr,"fixed-input GL retirement fence");
        const auto retired=glClientWaitSync(fence,GL_SYNC_FLUSH_COMMANDS_BIT,30000000000ull);
        if(retired!=GL_ALREADY_SIGNALED&&retired!=GL_CONDITION_SATISFIED) { std::cerr<<"FAIL: fixed-input GL retirement uncertain; retaining owners by termination\n"<<std::flush; ExitProcess(2); }
        glDeleteSync(fence); Image out; out.width=width; out.height=1; out.depth.resize(width,1); glPixelStorei(GL_PACK_ALIGNMENT,1);
        for(unsigned at=0;at<3;++at) { out.colors[at].resize(width); glReadBuffer(GL_COLOR_ATTACHMENT0+at); glReadPixels(0,0,width,1,GL_RGBA,GL_FLOAT,out.colors[at].data()); }
        api.glUseProgram(0); api.glDeleteProgram(program); glDeleteTextures(1,&texture); glDeleteTextures(3,targets.data()); api.glBindFramebuffer(GL_FRAMEBUFFER,stock.fbo); api.glDeleteFramebuffers(1,&framebuffer);
        material::finite(out); return out;
    }
};
static json::object comparison(const Image& gl,const Image& native)
{
    demand(gl.width==native.width&&gl.height==1&&native.height==1,"same fixed-input sample extent");
    std::array<std::uint64_t,4> different{}; std::array<double,4> maximum{}; std::uint64_t mismatches=0;
    for(std::size_t at=0;at<gl.colors[0].size();++at) { float error=0;
        for(unsigned lane=0;lane<4;++lane) { const auto a=gl.colors[0][at][lane],b=native.colors[0][at][lane]; const auto delta=std::abs(a-b);
            different[lane]+=vertex::bits(a)!=vertex::bits(b); maximum[lane]=std::max(maximum[lane],double(delta)); error=std::max(error,delta); }
        mismatches+=error>=.0041f; }
    return {{"samples",gl.width},{"allSamplesCompared",true},{"observationOnly",true},{"floatAcceptanceThreshold",nullptr},
        {"bitDifferentSamples",json::array{different[0],different[1],different[2],different[3]}},{"maxAbs",json::array{maximum[0],maximum[1],maximum[2],maximum[3]}},
        {"rgba8OriginalBound",.0041f},{"mismatchSamplesAtOriginalRGBA8Bound",mismatches},{"mismatchOperator",">="}};
}
static bool exactEcho(const Image& image,const std::vector<Sample>& fixed)
{
    for(std::size_t at=0;at<fixed.size();++at) for(unsigned plane=0;plane<2;++plane)
        if(std::memcmp(image.colors[plane+1][at].data(),fixed[at].input.data()+plane*4,4*sizeof(float))!=0) return false;
    return true;
}
static json::object save(raster::Files& files,const char* stem,const Image& image)
{
    json::object out; const std::array<const char*,3> suffix{{"","-input-a","-input-b"}};
    for(unsigned at=0;at<3;++at) { const auto name=std::string(stem)+suffix[at]+".f32"; const auto* data=reinterpret_cast<const std::uint8_t*>(image.colors[at].data());
        const std::vector<std::uint8_t> bytes(data,data+image.colors[at].size()*sizeof(impostor_test::Pixel)); files.write(name,bytes.data(),bytes.size());
        out[at==0?"sample":at==1?"inputA":"inputB"]=material::proof(name,bytes); }
    return out;
}
static void cpu()
{
    std::array<Observed,2> observed{}; observed[0].uvDx={{.1f,.2f,.01f,.02f}}; observed[0].dyLod={{.03f,.04f,3.9644647f,3.9644647f}};
    observed[1].uvDx={{.11f,.21f,.015f,.025f}}; observed[1].dyLod={{.035f,.045f,3.9644644f,3.9644644f}};
    const auto fixed=samples(observed,5); check(fixed.size()==38,"six integer mip levels plus eleven fractional controls and two gradients per UV");
    check(fixed[0].uvOrigin=="gl"&&fixed[19].uvOrigin=="nativeSnap","deterministic full UV cross order");
    check(fixed[6].lodOrigin=="observer-gl"&&vertex::bits(fixed[6].input[6])==vertex::bits(observed[0].dyLod[3]),"observer LOD exact raw float bits preserved");
    check(fixed[7].lodOrigin=="observer-nativeSnap"&&vertex::bits(fixed[7].input[6])==vertex::bits(observed[1].dyLod[3]),"native LOD remains independent CPU constant");
    check(fixed[17].gradientOrigin=="gl"&&fixed[18].gradientOrigin=="nativeSnap"&&fixed[18].input[0]==observed[0].uvDx[0],"gradient cross keeps GL UV while changing derivative source");
    check(fixed[17].input[4]==observed[0].dyLod[0]&&std::signbit(-fixed[17].input[4])!=std::signbit(fixed[17].input[4]),"GL shader negates top-first dY only in textureGrad call");
    for(const auto& item:fixed) { check(item.input[7]==(item.gradientOrigin.empty()?0.f:1.f),"method encoded as exact float zero or one");
        check(std::all_of(item.input.begin()+8,item.input.end(),[](float x){return vertex::bits(x)==0;}),"unused CPU constant words retain positive zero"); }
    const auto edge=samples(observed,0); check(edge.size()==28,"zero accessible last mip retains all non-deduplicated fractional controls");
    check(std::all_of(edge.begin(),edge.end(),[](const Sample& item){return item.input[6]==0;}),"all explicit levels clamp to exact accessible last mip");
    Image a; a.width=2; a.height=1; a.depth.resize(2,1); for(auto& plane:a.colors) plane.resize(2); auto b=a; b.colors[0][1][0]=vertex::scalar(1);
    const auto measured=comparison(a,b); check(raster::integer(measured.at("bitDifferentSamples").as_array()[0])==1&&raster::integer(measured.at("mismatchSamplesAtOriginalRGBA8Bound"))==0,"subnormal sampler differences retained below old acceptance bound");
    b.colors[0][1][0]=.0041f; check(raster::integer(comparison(a,b).at("mismatchSamplesAtOriginalRGBA8Bound"))==1,"original >= color-bound observation remains exact");
    bool rejected=false; try { (void)samples(observed,14); } catch(const std::exception&) { rejected=true; } check(rejected,"unsupported mip bound is rejected before GPU allocation");
    auto invalid=observed; invalid[0].uvDx[0]=std::numeric_limits<float>::quiet_NaN(); rejected=false;
    try { (void)samples(invalid,5); } catch(const std::exception&) { rejected=true; } check(rejected,"nonfinite observer coordinate rejected before GPU allocation");
    Image echo; echo.width=static_cast<unsigned>(fixed.size()); echo.height=1; echo.depth.resize(fixed.size(),1); for(auto& plane:echo.colors) plane.resize(fixed.size());
    for(std::size_t at=0;at<fixed.size();++at) for(unsigned plane=0;plane<2;++plane) std::copy_n(fixed[at].input.data()+4*plane,4,echo.colors[plane+1][at].data());
    check(exactEcho(echo,fixed),"GPU echo verifier accepts exact CPU constants including all unused method words"); echo.colors[2][0][2]=vertex::scalar(1);
    check(!exactEcho(echo,fixed),"one-bit GPU echo corruption fails technical completion independently of sample tolerance");
    std::cout<<"PASS: fixed-input sampler CPU="<<checks<<" devices=0 GLContexts=0\n";
}
}

#ifndef FIREDODO_IMPOSTOR_SAMPLING_REPLAY_NO_MAIN
int wmain(int argc,wchar_t** argv)
{
    namespace test=sampling_replay; namespace json=boost::json;
    try {
        if(argc==2&&std::wstring(argv[1])==L"--cpu-only") { test::cpu(); return 0; }
        test::demand(argc==9&&std::wstring(argv[1])==L"--vertex"&&std::wstring(argv[3])==L"--material"&&std::wstring(argv[5])==L"--uv-report"&&std::wstring(argv[7])==L"--output",
            "usage: --cpu-only | --vertex <bin> --material <bin> --uv-report <completed-observation-report> --output <newdir>");
        const auto vertexPath=std::filesystem::absolute(argv[2]),materialPath=std::filesystem::absolute(argv[4]),uvPath=std::filesystem::absolute(argv[6]),output=std::filesystem::absolute(argv[8]);
        const auto vertexBytes=vertex_replay::read(vertexPath,firedodo_native::ImpostorVertexWitness::maxFileBytes),materialBytes=vertex_replay::read(materialPath,static_cast<std::size_t>(firedodo_native::ImpostorMaterialWitness::maxFileBytes));
        firedodo_native::ImpostorVertexWitness witness; firedodo_native::ImpostorMaterialWitness captured; std::string diagnostic;
        test::demand(firedodo_native::decodeImpostorVertexWitness(vertexBytes,witness,&diagnostic)&&vertex_replay::validInput(witness,diagnostic),"original owned vertex witness: "+diagnostic);
        test::demand(firedodo_native::decodeImpostorMaterialWitness(materialBytes,vertexBytes,captured,&diagnostic),"original bound material witness: "+diagnostic);
        firedodo_native::AvatarSnapshot source; test::demand(firedodo_native::rehydrateImpostorMaterialAvatar(captured,witness,source,&diagnostic),"original source inputs: "+diagnostic);
        const auto input=test::inputs(uvPath,vertexBytes,materialBytes); test::demand(input.draw<captured.bindings.size(),"observed original draw exists");
        const auto& uvIdentity=input.uv.at("identity").as_object();
        test::demand(raster_replay::integer(input.uv.at("sourceFrame"))==witness.snapshotIdentity.frame&&raster_replay::integer(uvIdentity.at("avatar"))==witness.identity.avatar&&
            raster_replay::integer(uvIdentity.at("resource"))==witness.identity.resource&&raster_replay::integer(uvIdentity.at("generation"))==witness.identity.generation&&raster_replay::integer(uvIdentity.at("backend"))==witness.identity.backend,
            "UV report exact identity and source-frame binding");
        const auto& binding=captured.bindings[input.draw]; const auto& image=captured.textures[binding.textureIndex]; const auto samplerTexture=captured.samplerTextureIndices[binding.samplerIndex]; const auto& sampler=captured.textures[samplerTexture];
        const auto lastMip=static_cast<unsigned>(std::min(image.mips.size(),sampler.mips.size())-1); const auto fixed=test::samples(input.observed,lastMip);
        raster_replay::Files files(output); vertex_replay::GLContext context; vertex_replay::GLReplay identity;
        const auto callback=vertex_replay::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback"); callback(impostor_raster_gpu_test::observeGL,nullptr); glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        impostor_test::Oracle stock; test::GLFixed gl(stock); raster_replay::NativeRaster native(identity.luid); test::status(native.info->SetMessageCountLimit(100000),"retain every native diagnostic message"); impostor_raster_gpu_test::retainedDebug=native.info;
        const auto glImage=gl.run(witness,captured,input.draw,fixed),nativeImage=test::runNative(native,source,input.draw,fixed);
        const bool echo=test::exactEcho(glImage,fixed)&&test::exactEcho(nativeImage,fixed); const auto messages=impostor_raster_gpu_test::debugMessages(); json::array glErrors;
        for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR) break; glErrors.push_back(error); if(at==63) impostor_raster_gpu_test::glRetentionFailure=true; }
        const bool technical=echo&&messages.empty()&&impostor_raster_gpu_test::glCorrectnessIssues==0&&!impostor_raster_gpu_test::glRetentionFailure&&glErrors.empty();
        std::vector<std::uint8_t> constants; for(const auto& item:fixed) { const auto* start=reinterpret_cast<const std::uint8_t*>(item.input.data()); constants.insert(constants.end(),start,start+48); }
        files.write("inputs.f32",constants.data(),constants.size()); json::array samples;
        for(std::size_t at=0;at<fixed.size();++at) { const auto& item=fixed[at]; const auto& a=glImage.colors[0][at]; const auto& b=nativeImage.colors[0][at]; bool different=false; float error=0;
            for(unsigned lane=0;lane<4;++lane) { different|=vertex_replay::bits(a[lane])!=vertex_replay::bits(b[lane]); error=std::max(error,std::abs(a[lane]-b[lane])); }
            samples.push_back(json::object{{"index",at},{"method",item.gradientOrigin.empty()?"level":"grad"},{"uvOrigin",item.uvOrigin},
                {"gradientOrigin",item.gradientOrigin.empty()?json::value(nullptr):json::value(item.gradientOrigin)},{"lodOrigin",item.lodOrigin.empty()?json::value(nullptr):json::value(item.lodOrigin)},
                {"inputValues",test::values(item.input.data(),12)},{"inputBits",test::bits(item.input.data(),12)},
                {"glValues",test::values(a.data(),4)},{"glBits",test::bits(a.data(),4)},{"nativeValues",test::values(b.data(),4)},{"nativeBits",test::bits(b.data(),4)},
                {"bitDifferent",different},{"maxAbs",error}}); }
        json::object shaders; const std::array<std::pair<const char*,std::string>,3> sources{{{"sampling.hlsl",test::samplingHLSL},{"sampling-vs.glsl",test::samplingVS},{"sampling-fs.glsl",test::samplingFS}}};
        for(const auto& item:sources) { const std::vector<std::uint8_t> bytes(item.second.begin(),item.second.end()); files.write(item.first,bytes.data(),bytes.size()); shaders[item.first]=material_replay::proof(item.first,bytes); }
        json::array swizzle; for(auto value:witness.states[input.draw].textureSwizzle) swizzle.push_back(value);
        const auto comparison=test::comparison(glImage,nativeImage);
        json::object report{{"schema","firedodo-impostor-sampling-replay-v1"},{"diagnosticOnly",true},{"parityAccepted",false},{"noProductionAcceptance",true},
            {"technicalStatus",technical?"complete":"failed"},{"fullSourceParityStatus","not-accepted-diagnostic-sampler-only"},{"fullSceneParityStatus","not-measured"},
            {"identity",input.uv.at("identity")},
            {"snapshotIdentity",json::object{{"frame",witness.snapshotIdentity.frame},{"epoch",witness.snapshotIdentity.epoch},{"resource",witness.snapshotIdentity.resource},{"revision",witness.snapshotIdentity.revision}}},
            {"sourceFrame",witness.snapshotIdentity.frame},{"width",512},{"height",512},{"sourceExtent",json::object{{"width",512},{"height",512}}},
            {"samplingTargetExtent",json::object{{"width",fixed.size()},{"height",1}}},{"sampleCount",fixed.size()},{"sourceDrawIndex",input.draw},{"textureIndex",binding.textureIndex},{"samplerIndex",binding.samplerIndex},{"samplerTextureIndex",samplerTexture},{"swizzle",std::move(swizzle)},{"lastAccessibleMip",lastMip},
            {"sourcePixel",json::object{{"x",input.x},{"y",input.y},{"rows","top-first"}}},{"materialProvenance",material_replay::textureProofs(captured)},
            {"inputVertex",material_replay::proof(vertexPath,vertexBytes)},{"inputMaterial",material_replay::proof(materialPath,materialBytes)},{"inputUVReport",material_replay::proof(uvPath,input.uvBytes)},{"uvPlaneInputs",input.planes},
            {"inputConstants",material_replay::proof("inputs.f32",constants)},{"inputLayout","12 little-endian IEEE754 binary32 words: u,v,dxU,dxV,dyTopU,dyTopV,LOD,mode(0level1grad),0,0,0,0"},
            {"shaderArtifacts",std::move(shaders)},{"samples",std::move(samples)},{"comparison",comparison},{"outputs",json::object{{"gl",test::save(files,"gl",glImage)},{"native",test::save(files,"native",nativeImage)}}},
            {"gpuInputEchoExact",echo},{"allSamplesSaved",true},{"allSampleBitsRetained",true},{"sameCPUInputBitsBothAPIs",true},{"observedUVAsDiagnosticConstants",true},{"originalTextureMipBytes",true},
            {"GLSceneColorDepthInputs",0},{"productionRendererChanged",false},{"geometryInputs",0},{"interpolatedVaryingInputs",0},{"blending",false},{"alphaDiscard",false},{"dither",false},{"framebufferSrgb",false},
            {"originalViewerCompilerContext",false},{"samePhysicalAdapterByLuid",true},{"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
            {"derivativeOrientation","CPU dy is top-first; native SampleGrad uses dyTop, GL textureGrad uses -dyTop; sign reversal of an entire derivative vector preserves isotropic footprint"},
            {"estimatedLODIsHardwareMipWeight",false},{"sampleControlsProveImplicitSampling",false},{"limitations","fixed explicit LOD/gradient controls isolate API sampler outputs; no proof of implicit derivative selection, original stage compiler context or final scene parity"},
            {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",impostor_raster_gpu_test::glMessages()},{"GLGetErrors",std::move(glErrors)},
            {"GLCorrectnessIssues",impostor_raster_gpu_test::glCorrectnessIssues},{"GLDriverPerformanceObservations",impostor_raster_gpu_test::glDriverPerformance},{"GLNotifications",impostor_raster_gpu_test::glOtherNotifications},{"GLRetentionFailure",impostor_raster_gpu_test::glRetentionFailure}};
        const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true;
        std::cout<<"MEASURE fixed-input sampling="<<json::serialize(comparison)<<'\n'; test::demand(technical,"exact uploaded constant echoes and zero API correctness issues required; sample differences remain observations");
        std::cout<<"PASS: fixed-input sampling diagnostic complete; report="<<output.u8string()<<"/report.json\n"; impostor_raster_gpu_test::retainedDebug.Reset(); return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n'; try { if(impostor_raster_gpu_test::retainedDebug) (void)impostor_raster_gpu_test::debugMessages(); } catch(...) {}
        impostor_raster_gpu_test::retainedDebug.Reset(); return 1; }
}
#endif // FIREDODO_IMPOSTOR_SAMPLING_REPLAY_NO_MAIN
