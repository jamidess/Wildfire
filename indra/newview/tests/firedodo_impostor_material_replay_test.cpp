// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Independent real-material replay, never an import of a rendered GL image.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include "../firedodo_gl_water_term_replay.h"
#include "../firedodo_gl_shader_depth_readback.h"
#define FIREDODO_IMPOSTOR_RASTER_GPU_NO_MAIN 1
#include "firedodo_native_impostor_raster_gpu_test.cpp"
#undef FIREDODO_IMPOSTOR_RASTER_GPU_NO_MAIN
#include "../firedodo_impostor_material_witness.h"
#include <bcrypt.h>

namespace material_replay
{
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
using Image=helpers::Planes;
static unsigned cpuChecks=0;
static void demand(bool value,const std::string& text) { vertex::require(value,text); }
static void check(bool value,const char* text) { ++cpuChecks; demand(value,text); }
static void status(HRESULT value,const char* text) { vertex::hr(value,text); }
static std::string sha256(const std::vector<std::uint8_t>& bytes)
{
    std::vector<std::uint8_t> object,digest;
    struct Owner { BCRYPT_ALG_HANDLE algorithm=nullptr; BCRYPT_HASH_HANDLE hash=nullptr;
        ~Owner() { if(hash) BCryptDestroyHash(hash); if(algorithm) BCryptCloseAlgorithmProvider(algorithm,0); } } owner;
    demand(BCryptOpenAlgorithmProvider(&owner.algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0,"SHA256 provider");
    DWORD objectBytes=0,returned=0;
    demand(BCryptGetProperty(owner.algorithm,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&objectBytes),sizeof(objectBytes),&returned,0)>=0&&returned==sizeof(objectBytes),"SHA256 object size");
    object.resize(objectBytes); digest.resize(32);
    demand(BCryptCreateHash(owner.algorithm,&owner.hash,object.data(),objectBytes,nullptr,0,0)>=0,"SHA256 hash owner");
    demand(bytes.size()<=ULONG_MAX&&BCryptHashData(owner.hash,const_cast<PUCHAR>(bytes.data()),static_cast<ULONG>(bytes.size()),0)>=0&&
        BCryptFinishHash(owner.hash,digest.data(),static_cast<ULONG>(digest.size()),0)>=0,"complete SHA256 input digest");
    std::ostringstream text; text<<std::hex<<std::setfill('0'); for(auto value:digest) text<<std::setw(2)<<unsigned(value); return text.str();
}
static json::object proof(const std::filesystem::path& path,const std::vector<std::uint8_t>& bytes)
{ return {{"path",path.u8string()},{"bytes",bytes.size()},{"fnv1a64",vertex::hex(vertex::wire::hash(bytes,bytes.size()))},{"sha256",sha256(bytes)}}; }
static void finite(const Image& image)
{
    demand(image.width&&image.height&&image.width<=512&&image.height<=512,"bounded original viewport");
    const auto pixels=std::size_t(image.width)*image.height;
    for(const auto& plane:image.colors) { demand(plane.size()==pixels,"complete original material plane");
        for(const auto& pixel:plane) for(auto value:pixel) demand(std::isfinite(value),"every material sample including background is finite"); }
    demand(image.depth.size()==pixels,"complete original depth plane");
    for(auto value:image.depth) demand(std::isfinite(value)&&value>=0&&value<=1,"finite original D24 observation");
}
static json::object compare(const Image& a,const Image& b)
{
    finite(a); finite(b); demand(a.width==b.width&&a.height==b.height,"unchanged complete image dimensions");
    std::array<std::uint64_t,3> mismatches{},different{}; std::array<double,3> maximum{};
    std::uint64_t coverage=0,covered=0,depth=0; double depthMaximum=0;
    for(std::size_t at=0;at<a.depth.size();++at) {
        const bool ca=a.colors[2][at][3]!=0,cb=b.colors[2][at][3]!=0; coverage+=ca!=cb; covered+=ca||cb;
        for(unsigned plane=0;plane<3;++plane) { float error=0; bool bits=false;
            for(unsigned lane=0;lane<4;++lane) { const auto x=a.colors[plane][at][lane],y=b.colors[plane][at][lane];
                error=std::max(error,std::abs(x-y)); bits|=vertex::bits(x)!=vertex::bits(y); }
            mismatches[plane]+=error>=(plane==2?.00006f:.0041f); different[plane]+=bits; maximum[plane]=std::max(maximum[plane],double(error)); }
        const auto error=std::abs(a.depth[at]-b.depth[at]); depth+=error>2.f/16777215.f; depthMaximum=std::max(depthMaximum,double(error));
    }
    return {{"pixels",a.depth.size()},{"allPixelsCompared",true},{"coverageFrom","normalAlpha!=0; terminal mask omitted"},
        {"coverageMismatches",coverage},{"unionCoveredPixels",covered},{"colorMismatchPixels",json::array{mismatches[0],mismatches[1],mismatches[2]}},
        {"colorBitDifferentPixels",json::array{different[0],different[1],different[2]}},{"colorMaxError",json::array{maximum[0],maximum[1],maximum[2]}},
        {"colorBounds",json::array{.0041f,.0041f,.00006f}},{"colorMismatchOperator",">="},{"depthMismatchPixels",depth},
        {"depthMaxSteps",depthMaximum*16777215.},{"depthBound",2.f/16777215.f},{"depthMismatchOperator",">"}};
}
static json::object save(raster::Files& files,const std::string& stem,const Image& image)
{
    finite(image); json::array planes; const std::array<const char*,4> names{{"diffuse","specular","normal","depth"}};
    for(unsigned at=0;at<4;++at) {
        const auto* first=at<3?reinterpret_cast<const std::uint8_t*>(image.colors[at].data()):reinterpret_cast<const std::uint8_t*>(image.depth.data());
        const auto size=image.depth.size()*sizeof(float)*(at<3?4:1); const std::vector<std::uint8_t> bytes(first,first+size);
        const auto name=stem+"-"+names[at]+".f32"; files.write(name,bytes.data(),bytes.size()); auto declared=proof(name,bytes);
        declared["components"]=at<3?4:1; declared["meaning"]=names[at]; planes.push_back(std::move(declared));
    }
    return {{"width",image.width},{"height",image.height},{"rows","top-first"},{"scalar","IEEE754-binary32-little-endian"},{"allPixelsSaved",true},{"planes",std::move(planes)}};
}
static Image runNative(raster::NativeRaster& native,const ImpostorVertexWitness& witness,const AvatarSnapshot& source,bool floating)
{
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=false;
    config.colorFormat=floating?DXGI_FORMAT_R32G32B32A32_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;
    const bool mirrored=witness.formatVersion>=4&&witness.nativeRasterPolicy==3;
    AvatarGraphicsPipeline pipeline; std::string diagnostic;
    status(pipeline.create(native.device.Get(),config,source,&diagnostic,DXGI_FORMAT_D24_UNORM_S8_UINT,ImpostorSourceSamplingPolicy::CanonicalReference,0.f,mirrored),diagnostic.empty()?"actual canonical material pipeline":diagnostic.c_str());
    demand(pipeline.sourceRasterGeometry(),"source D24 pipeline uses separately compiled actual production triangle GS");
    AvatarResourceSet resources; status(resources.create(native.device.Get(),source),"actual owned original CPU geometry and every original material mip");
    TerrainTargetSet targets; const std::array<float,4> clear{}; const auto w=witness.extent.width,h=witness.extent.height;
    status(targets.prepare(native.device.Get(),config,w,h,DXGI_FORMAT_D24_UNORM_S8_UINT,&clear),"original source formats and D24 with exact optimized clear");
    ImpostorSourceOrientation orientation;
    if(mirrored) status(orientation.create(native.device.Get(),config),"actual source GPU orientation normalizer");
    const auto bytes=vertex::constants(witness); auto constants=vertex::buffer(native.device.Get(),bytes.size(),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
    vertex::upload(constants.Get(),bytes.data(),bytes.size()); CloudCommandContext commands;
    status(commands.create(native.device.Get(),native.queue.Get()),"actual native material replay commands"); status(commands.begin(pipeline.pipeline(source.states()[0])),"material source begin");
    auto* list=commands.list(); status(targets.reserve(commands.fence(),commands.recordingValue()),"original source targets retain actual producer fence");
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE,3> rtvs{};
    for(unsigned plane=0;plane<3;++plane) { rtvs[plane]=targets.rtv(plane); list->ClearRenderTargetView(rtvs[plane],clear.data(),0,nullptr); }
    const auto dsv=targets.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr); list->OMSetRenderTargets(3,rtvs.data(),FALSE,&dsv);
    list->SetGraphicsRootSignature(pipeline.root()); demand(resources.recordUploads(list),"original indexed streams and all material uploads");
    ID3D12DescriptorHeap* heaps[]={resources.srvHeap(),resources.samplerHeap()}; list->SetDescriptorHeaps(2,heaps);
    const D3D12_VIEWPORT viewport{0,0,float(w),float(h),0,1}; const D3D12_RECT scissor{0,0,LONG(w),LONG(h)};
    list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
    for(std::size_t at=0;at<source.draws().size();++at) { const auto& draw=source.draws()[at]; const auto& state=source.states()[at];
        list->SetPipelineState(pipeline.pipeline(state)); const auto blend=avatarNativeBlendConstant(state); list->OMSetBlendFactor(blend.data());
        list->SetGraphicsRootConstantBufferView(AvatarGraphicsPipeline::constantRoot,constants->GetGPUVirtualAddress()+at*AvatarGraphicsPipeline::constantStride);
        list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::textureRoot,resources.srv(draw.textureIndex));
        list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::samplerRoot,resources.sampler(draw.samplerIndex)); list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0); }
    for(unsigned plane=0;plane<4;++plane) helpers::base::transition(list,targets.resource(plane),plane==3?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    if(mirrored) status(orientation.record(list,targets,nullptr,w,h,commands.fence(),commands.recordingValue()),"same-list native source row normalization");
    helpers::Reads reads; reads.record(native.device.Get(),list,
        {{mirrored?orientation.output(0):targets.resource(0),mirrored?orientation.output(1):targets.resource(1),mirrored?orientation.output(2):targets.resource(2)}},
        mirrored?orientation.depthOutput():targets.depth(),w,h,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    const auto submitted=commands.submit(); if(FAILED(submitted)||FAILED(commands.wait(30000))) { std::cerr<<"FAIL: material native retirement uncertain; retaining submitted owners\n"<<std::flush; ExitProcess(2); }
    auto result=reads.read(); finite(result); return result;
}

struct GLMaterial
{
    impostor_test::Oracle& stock;
    struct ShaderDepthApi {
#define DEPTH_ENTRY(type,name) type name=vertex::entry<type>(#name);
        FIREDODO_WATER_REPLAY_GL(DEPTH_ENTRY)
        FIREDODO_SHADER_DEPTH_EXTRA_GL(DEPTH_ENTRY)
#undef DEPTH_ENTRY
    } shaderDepthApi;
#define LOAD(type,name) type name=vertex::entry<type>(#name);
    LOAD(PFNGLFENCESYNCPROC,glFenceSync) LOAD(PFNGLCLIENTWAITSYNCPROC,glClientWaitSync) LOAD(PFNGLDELETESYNCPROC,glDeleteSync)
    LOAD(PFNGLENABLEIPROC,glEnablei) LOAD(PFNGLDISABLEIPROC,glDisablei) LOAD(PFNGLCOLORMASKIPROC,glColorMaski)
    LOAD(PFNGLBLENDFUNCSEPARATEIPROC,glBlendFuncSeparatei) LOAD(PFNGLBLENDEQUATIONSEPARATEIPROC,glBlendEquationSeparatei)
    LOAD(PFNGLBLENDCOLORPROC,glBlendColor) LOAD(PFNGLCLIPCONTROLPROC,glClipControl)
    LOAD(PFNGLDRAWBUFFERSPROC,glDrawBuffers)
#undef LOAD
    explicit GLMaterial(impostor_test::Oracle& owner):stock(owner) {}
    Image run(const ImpostorVertexWitness& source,const ImpostorMaterialWitness& material,bool floating,std::vector<float>* shaderDepth=nullptr)
    {
        auto& api=stock.api; const unsigned w=source.extent.width,h=source.extent.height;
        GLuint framebuffer=0,depth=0; std::array<GLuint,3> colors{};
        api.glGenFramebuffers(1,&framebuffer); api.glBindFramebuffer(GL_FRAMEBUFFER,framebuffer); glGenTextures(3,colors.data());
        for(unsigned at=0;at<3;++at) {
            glBindTexture(GL_TEXTURE_2D,colors[at]); const GLint format=at==0?(floating?GL_RGBA32F:GL_RGBA8):at==1?GL_RGBA8:GL_RGBA16;
            glTexImage2D(GL_TEXTURE_2D,0,format,w,h,0,GL_RGBA,GL_FLOAT,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0+at,GL_TEXTURE_2D,colors[at],0);
        }
        glGenTextures(1,&depth); glBindTexture(GL_TEXTURE_2D,depth); glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH24_STENCIL8,w,h,0,GL_DEPTH_STENCIL,GL_UNSIGNED_INT_24_8,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_TEXTURE_2D,depth,0);
        const GLenum outputs[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2}; glDrawBuffers(3,outputs);
        demand(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"complete independent original3MRT/D24 target");
        glClipControl(GL_LOWER_LEFT,GL_NEGATIVE_ONE_TO_ONE); glDepthRange(0,1); glViewport(0,0,w,h);
        glDisable(GL_MULTISAMPLE); glDisable(GL_SCISSOR_TEST); glDisable(GL_RASTERIZER_DISCARD); glDisable(GL_POLYGON_OFFSET_FILL); glDisable(GL_COLOR_LOGIC_OP);
        for(unsigned plane=0;plane<4;++plane) { glColorMaski(plane,GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDisablei(GL_BLEND,plane); }
        glDisable(GL_DITHER); glDisable(GL_FRAMEBUFFER_SRGB); glDepthMask(GL_TRUE); glClearColor(0,0,0,0); glClearDepth(1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        std::vector<GLuint> textures(material.textures.size()); glGenTextures(static_cast<GLsizei>(textures.size()),textures.data()); glPixelStorei(GL_UNPACK_ALIGNMENT,1);
        for(std::size_t at=0;at<textures.size();++at) { const auto& image=material.textures[at]; glBindTexture(GL_TEXTURE_2D,textures[at]);
            const GLint format=image.format==SkyTextureFormat::SRGBA8?GL_SRGB8_ALPHA8:image.format==SkyTextureFormat::LinearRGBA32F?GL_RGBA32F:GL_RGBA8;
            for(std::size_t level=0;level<image.mips.size();++level) { const auto& mip=image.mips[level];
                glTexImage2D(GL_TEXTURE_2D,static_cast<GLint>(level),format,mip.width,mip.height,0,GL_RGBA,image.format==SkyTextureFormat::LinearRGBA32F?GL_FLOAT:GL_UNSIGNED_BYTE,mip.bytes.data()); }
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(image.mips.size()-1));
        }
        std::array<GLuint,2> buffers{}; api.glGenBuffers(2,buffers.data()); api.glBindVertexArray(stock.vao);
        api.glBindBuffer(GL_ARRAY_BUFFER,buffers[0]); api.glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(source.vertices.size()*sizeof(AvatarVertex)),source.vertices.data(),GL_STATIC_DRAW);
        api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffers[1]); api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,static_cast<GLsizeiptr>(source.indices.size()*4),source.indices.data(),GL_STATIC_DRAW);
        for(std::size_t at=0;at<source.draws.size();++at) {
            const auto& draw=source.draws[at]; const auto& pose=source.matrices[at]; const auto& state=source.states[at];
            const auto kind=!draw.body?0u:!pose.cloth?1u:3u; const auto current=stock.avatarPrograms[kind]; stock.program=current; api.glUseProgram(current);
            const auto location=[&](const char* name) { return api.glGetUniformLocation(current,name); };
            stock.matrix(location(draw.body?"projection_matrix":"modelview_projection_matrix"),1,GL_FALSE,source.rawGLProjection[at].data());
            if(draw.body) { stock.vec4(location("matrixPalette[0]"),45,pose.palette[0].data());
                if(pose.cloth) { stock.vec4(location("gWindDir"),1,pose.wind.data()); stock.vec4(location("gSinWaveParams"),1,pose.sine.data()); stock.vec4(location("gGravity"),1,pose.gravity.data()); } }
            else { stock.matrix(location("texture_matrix0"),1,GL_TRUE,pose.textureMatrix.data()); std::array<float,9> normal{};
                for(unsigned row=0;row<3;++row) for(unsigned lane=0;lane<3;++lane) normal[row*3+lane]=pose.normalTransform[row*4+lane];
                api.glUniformMatrix3fv(location("normal_matrix"),1,GL_TRUE,normal.data()); }
            stock.f("minimum_alpha",state.minimumAlpha); stock.f("mirror_flag",0); stock.f("has_planar_mirror",0);
            api.glUniform1i(location("diffuseMap"),0); api.glActiveTexture(GL_TEXTURE0); const auto& binding=material.bindings[at];
            glBindTexture(GL_TEXTURE_2D,textures[binding.textureIndex]); const auto& sampler=material.textures[material.samplerTextureIndices[binding.samplerIndex]];
            const auto wrap=[](SkyTextureWrap value) { return value==SkyTextureWrap::Repeat?GL_REPEAT:value==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE; };
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(sampler.u)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(sampler.v));
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,sampler.filter==SkyTextureFilter::Point?GL_NEAREST:sampler.filter==SkyTextureFilter::Linear?GL_LINEAR:sampler.filter==SkyTextureFilter::NearestMipLinear?GL_NEAREST_MIPMAP_LINEAR:GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,sampler.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR);
            const std::array<GLint,4> swizzle{{static_cast<GLint>(state.textureSwizzle[0]),static_cast<GLint>(state.textureSwizzle[1]),static_cast<GLint>(state.textureSwizzle[2]),static_cast<GLint>(state.textureSwizzle[3])}};
            glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,swizzle.data());
            const auto& observation=material.observations[at]; if(observation.dither==2) glEnable(GL_DITHER); else glDisable(GL_DITHER);
            if(observation.framebufferSrgb==2) glEnable(GL_FRAMEBUFFER_SRGB); else glDisable(GL_FRAMEBUFFER_SRGB);
            if(state.depthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST); glDepthFunc(state.depthFunction); glDepthMask(state.depthWrite?GL_TRUE:GL_FALSE);
            if(state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE); glCullFace(state.cullFace); glFrontFace(state.frontFace);
            glBlendColor(state.blendConstant[0],state.blendConstant[1],state.blendConstant[2],state.blendConstant[3]);
            for(unsigned plane=0;plane<3;++plane) { const auto& blend=state.blends[plane]; if(blend.enabled) glEnablei(GL_BLEND,plane); else glDisablei(GL_BLEND,plane);
                glBlendFuncSeparatei(plane,blend.sourceRgb,blend.destinationRgb,blend.sourceAlpha,blend.destinationAlpha); glBlendEquationSeparatei(plane,blend.equationRgb,blend.equationAlpha);
                const auto mask=state.colorWriteMasks[plane]; glColorMaski(plane,(mask&1)!=0,(mask&2)!=0,(mask&4)!=0,(mask&8)!=0); }
            std::vector<GLuint> enabled; const auto field=[&](const char* name,unsigned count,std::size_t offset,bool required) {
                const auto value=stock.attribute(current,name); demand(value>=0||!required,std::string("stock original material attribute: ")+name); if(value<0) return;
                stock.enable(value); stock.pointer(value,count,GL_FLOAT,GL_FALSE,sizeof(AvatarVertex),reinterpret_cast<const void*>(offset)); enabled.push_back(static_cast<GLuint>(value)); };
            field("position",3,offsetof(AvatarVertex,position),true); field("normal",3,offsetof(AvatarVertex,normal),true); field("texcoord0",2,offsetof(AvatarVertex,uv),true);
            field("weight",1,offsetof(AvatarVertex,weight),draw.body); field("clothing",4,offsetof(AvatarVertex,clothing),pose.cloth);
            glDrawElements(GL_TRIANGLES,static_cast<GLsizei>(draw.indexCount),GL_UNSIGNED_INT,reinterpret_cast<const void*>(std::size_t(draw.firstIndex)*4));
            for(auto value:enabled) stock.disable(value);
        }
        const auto fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0); demand(fence!=nullptr,"GL material observer retirement fence");
        const auto retired=glClientWaitSync(fence,GL_SYNC_FLUSH_COMMANDS_BIT,30000000000ull);
        if(retired!=GL_ALREADY_SIGNALED&&retired!=GL_CONDITION_SATISFIED) { std::cerr<<"FAIL: GL material retirement uncertain; preserving submitted owners\n"<<std::flush; ExitProcess(2); }
        glDeleteSync(fence); Image result; result.width=w; result.height=h; result.depth.resize(std::size_t(w)*h); std::vector<float> bottom(std::size_t(w)*h*4);
        glPixelStorei(GL_PACK_ALIGNMENT,1);
        for(unsigned plane=0;plane<3;++plane) { result.colors[plane].resize(std::size_t(w)*h); glReadBuffer(GL_COLOR_ATTACHMENT0+plane); glReadPixels(0,0,w,h,GL_RGBA,GL_FLOAT,bottom.data());
            for(unsigned y=0;y<h;++y) std::memcpy(result.colors[plane].data()+std::size_t(y)*w,bottom.data()+std::size_t(h-1-y)*w*4,std::size_t(w)*4*sizeof(float)); }
        glReadPixels(0,0,w,h,GL_DEPTH_COMPONENT,GL_FLOAT,bottom.data()); for(unsigned y=0;y<h;++y) std::copy_n(bottom.data()+std::size_t(h-1-y)*w,w,result.depth.data()+std::size_t(y)*w);
        if(shaderDepth) {
            int observedWidth=0,observedHeight=0; std::vector<float> observed;
            demand(firedodo_alpha_capture::readShaderDepth(shaderDepthApi,observedWidth,observedHeight,depth,observed)&&
                observedWidth==static_cast<int>(w)&&observedHeight==static_cast<int>(h)&&observed.size()==std::size_t(w)*h,
                "complete actual GL shader D24 reference; no legacy fallback");
            shaderDepth->resize(observed.size());
            for(unsigned y=0;y<h;++y) std::copy_n(observed.data()+std::size_t(h-1-y)*w,w,shaderDepth->data()+std::size_t(y)*w);
        }
        api.glBindVertexArray(stock.vao); api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0); api.glDeleteBuffers(2,buffers.data());
        glDeleteTextures(static_cast<GLsizei>(textures.size()),textures.data()); glDeleteTextures(3,colors.data()); glDeleteTextures(1,&depth);
        api.glBindFramebuffer(GL_FRAMEBUFFER,stock.fbo); api.glDeleteFramebuffers(1,&framebuffer); finite(result); return result;
    }
};

struct Fixture { std::vector<std::uint8_t> vertexBytes,materialBytes; ImpostorVertexWitness vertex; ImpostorMaterialWitness material; };
static Fixture fixture(unsigned width=512,unsigned height=512)
{
    auto authored=helpers::authored(1,true);
    for(std::size_t at=0;at<authored.size();++at) {
        SkyTextureSnapshot image; image.resource=61010+at; image.revision=1; image.format=SkyTextureFormat::LinearRGBA8;
        image.filter=SkyTextureFilter::Trilinear; image.u=SkyTextureWrap::Mirror; image.v=SkyTextureWrap::Repeat; image.lastMip=2;
        for(unsigned level=0;level<3;++level) { SkyTextureMip mip; mip.width=mip.height=4u>>level;
            for(unsigned y=0;y<mip.height;++y) for(unsigned x=0;x<mip.width;++x) {
                mip.bytes.push_back(static_cast<std::uint8_t>(19+29*x+17*y+11*level+at*7));
                mip.bytes.push_back(static_cast<std::uint8_t>(211-19*x-13*y-level*7-at*3));
                mip.bytes.push_back(static_cast<std::uint8_t>(31+13*x+23*y+level*9+at*5));
                mip.bytes.push_back(255); }
            image.mips.push_back(std::move(mip)); }
        authored[at].image=std::move(image);
    }
    auto source=impostor_test::source(authored); source.identity={61001,61002,1,61003}; source.view.width=width; source.view.height=height;
    demand(source.valid(),"authored scalar/cloth/rigid original material source remains valid");
    std::vector<std::array<float,16>> projections;
    for(const auto& pose:source.view.matrices) { std::array<float,16> raw{};
        for(unsigned row=0;row<4;++row) for(unsigned lane=0;lane<4;++lane) raw[lane*4+row]=row==2?pose.sourceProjectionGLZ[lane]:pose.modelViewProjection[row*4+lane];
        projections.push_back(raw); }
    Fixture result; std::string diagnostic;
    demand(encodeImpostorVertexWitness(source,projections,result.vertexBytes,&diagnostic,2),"authored exact vertexv2 encode: "+diagnostic);
    demand(decodeImpostorVertexWitness(result.vertexBytes,result.vertex,&diagnostic)&&vertex::validInput(result.vertex,diagnostic),"authored vertexv2 validation: "+diagnostic);
    const std::vector<ImpostorMaterialRasterObservation> observations(authored.size(),ImpostorMaterialRasterObservation{1,1});
    demand(encodeImpostorMaterialWitness(source,result.vertexBytes,observations,result.materialBytes,&diagnostic),"authored exact materialv1 encode: "+diagnostic);
    demand(decodeImpostorMaterialWitness(result.materialBytes,result.vertexBytes,result.material,&diagnostic),"authored exact materialv1 decode: "+diagnostic); return result;
}
static void cpu()
{
    const auto source=fixture(); std::string diagnostic; AvatarSnapshot avatar;
    for(const auto capturedExtent:std::array<std::array<unsigned,2>,2>{{{{256,256}},{{256,512}}}}) {
        const auto bounded=fixture(capturedExtent[0],capturedExtent[1]);
        check(bounded.vertex.extent.width==capturedExtent[0]&&bounded.vertex.extent.height==capturedExtent[1]&&
            bounded.material.extent.width==capturedExtent[0]&&bounded.material.extent.height==capturedExtent[1],
            "square and rectangular original extents bind both complete immutable witnesses without padding");
        check(bounded.vertex.vertices.size()==source.vertex.vertices.size()&&bounded.vertex.indices==source.vertex.indices&&
            bounded.material.textures.size()==source.material.textures.size(),"extent handling preserves original indexed geometry and all materials");
    }
    check(source.vertex.formatVersion==2&&source.vertex.nativeRasterPolicy==1&&source.vertex.nativeRasterViewport==524800,"authored fixture uses actual bounded owned-GL-Z source policy");
    check(rehydrateImpostorMaterialAvatar(source.material,source.vertex,avatar,&diagnostic)&&avatar.indices()==source.vertex.indices&&avatar.vertices().size()==source.vertex.vertices.size(),"exact original source geometry and all material bindings rehydrate");
    check(source.material.textures.size()==4&&source.material.samplerTextureIndices.size()==1,"distinct original texels share only the exact sampler interpretation");
    for(const auto& texture:source.material.textures) check(texture.mips.size()==3&&texture.mips.back().width==1&&texture.filter==SkyTextureFilter::Trilinear,"all authored color mips retained through1x1");
    auto corrupt=source.materialBytes; corrupt.back()^=1; ImpostorMaterialWitness decoded;
    check(!decodeImpostorMaterialWitness(corrupt,source.vertexBytes,decoded,&diagnostic),"material corruption is rejected");
    corrupt=source.materialBytes; corrupt.pop_back(); check(!decodeImpostorMaterialWitness(corrupt,source.vertexBytes,decoded,&diagnostic),"material truncation is rejected");
    auto changedVertex=source.vertexBytes; changedVertex[12]^=1;
    check(!decodeImpostorMaterialWitness(source.materialBytes,changedVertex,decoded,&diagnostic),"different source vertex bytes cannot reuse material evidence");
    auto changed=source.material; changed.bindings[0].textureIndex=static_cast<std::uint32_t>(changed.textures.size());
    check(!rehydrateImpostorMaterialAvatar(changed,source.vertex,avatar,&diagnostic),"unknown material binding cannot be repaired");
    changed=source.material; changed.observations[0]={0,0}; std::vector<std::uint8_t> unknown;
    check(encodeImpostorMaterialWitness(changed,source.vertexBytes,unknown,&diagnostic)&&decodeImpostorMaterialWitness(unknown,source.vertexBytes,decoded,&diagnostic)&&decoded.observations[0].dither==0,"unknown state observations remain unknown without changing native admission");
    Image a; a.width=a.height=2; a.depth.resize(4,1); for(auto& plane:a.colors) plane.resize(4); auto b=a; b.colors[0][0][0]=2.f/255.f;
    check(raster::integer(compare(a,b).at("colorMismatchPixels").as_array()[0])==1,"original diffuse mismatch threshold retains two-byte interventions");
    check(sha256({})=="e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855","independent SHA256 artifact digest known vector");
    std::cout<<"PASS: material replay CPU="<<cpuChecks<<" devices=0 GLContexts=0\n";
}
static void exportFixture(const std::filesystem::path& directory)
{
    const auto source=fixture(); raster::Files files(directory);
    files.write("source-vertex-inputs.bin",source.vertexBytes.data(),source.vertexBytes.size());
    files.write("source-material-inputs.bin",source.materialBytes.data(),source.materialBytes.size());
    const auto text=json::serialize(json::object{{"schema","firedodo-impostor-material-replay-fixture-v1"},{"diagnosticOnly",true},{"liveCapture",false},
        {"inputVertex",proof("source-vertex-inputs.bin",source.vertexBytes)},{"inputMaterial",proof("source-material-inputs.bin",source.materialBytes)},
        {"scalarClothRigid",true},{"allMipLevels",3},{"textures",source.material.textures.size()},{"nativeRasterPolicy",source.vertex.nativeRasterPolicy}});
    files.write("fixture.json",text.data(),text.size()); files.complete=true;
    std::cout<<"PASS: CPU-only authored diagnostic fixture exported; no viewer or GPU touched; directory="<<directory.u8string()<<'\n';
}
static json::object textureProofs(const ImpostorMaterialWitness& material)
{
    json::array textures;
    for(const auto& texture:material.textures) { json::array levels;
        for(const auto& mip:texture.mips) levels.push_back(json::object{{"width",mip.width},{"height",mip.height},{"bytes",mip.bytes.size()},
            {"fnv1a64",vertex::hex(vertex::wire::hash(mip.bytes,mip.bytes.size()))},{"sha256",sha256(mip.bytes)}});
        textures.push_back(json::object{{"resource",texture.resource},{"revision",texture.revision},{"format",static_cast<unsigned>(texture.format)},
            {"filter",static_cast<unsigned>(texture.filter)},{"wrapU",static_cast<unsigned>(texture.u)},{"wrapV",static_cast<unsigned>(texture.v)},
            {"lastMip",texture.lastMip?json::value(*texture.lastMip):json::value(nullptr)},{"mips",std::move(levels)}}); }
    json::array samplers,bindings; for(const auto index:material.samplerTextureIndices) samplers.push_back(index);
    for(const auto& binding:material.bindings) bindings.push_back(json::object{{"textureIndex",binding.textureIndex},{"samplerIndex",binding.samplerIndex}});
    return {{"textures",std::move(textures)},{"samplerTextureIndices",std::move(samplers)},{"bindings",std::move(bindings)}};
}
}

#ifndef FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN
int wmain(int argc,wchar_t** argv)
{
    namespace test=material_replay; namespace json=boost::json;
    try {
        if(argc==2&&std::wstring(argv[1])==L"--cpu-only") { test::cpu(); return 0; }
        if(argc==3&&std::wstring(argv[1])==L"--export-fixture") { test::cpu(); test::exportFixture(std::filesystem::absolute(argv[2])); return 0; }
        test::demand(argc==7&&std::wstring(argv[1])==L"--vertex"&&std::wstring(argv[3])==L"--material"&&std::wstring(argv[5])==L"--output",
            "usage: --cpu-only | --export-fixture <newdir> | --vertex <bin> --material <bin> --output <newdir>");
        const auto vertexPath=std::filesystem::absolute(argv[2]),materialPath=std::filesystem::absolute(argv[4]),output=std::filesystem::absolute(argv[6]);
        const auto vertexBytes=vertex_replay::read(vertexPath,firedodo_native::ImpostorVertexWitness::maxFileBytes);
        const auto materialBytes=vertex_replay::read(materialPath,static_cast<std::size_t>(firedodo_native::ImpostorMaterialWitness::maxFileBytes));
        firedodo_native::ImpostorVertexWitness witness; firedodo_native::ImpostorMaterialWitness material; std::string diagnostic;
        test::demand(firedodo_native::decodeImpostorVertexWitness(vertexBytes,witness,&diagnostic)&&vertex_replay::validInput(witness,diagnostic),"original vertex witness: "+diagnostic);
        test::demand(firedodo_native::decodeImpostorMaterialWitness(materialBytes,vertexBytes,material,&diagnostic),"exact bound material witness: "+diagnostic);
        firedodo_native::AvatarSnapshot source; test::demand(firedodo_native::rehydrateImpostorMaterialAvatar(material,witness,source,&diagnostic),"exact material/geometry binding: "+diagnostic);
        test::demand(witness.extent.width&&witness.extent.width<=512&&witness.extent.height&&witness.extent.height<=512,
            "retain every original source pixel at its bounded captured extent; no resizing or padding");
        raster_replay::Files files(output); vertex_replay::GLContext context; vertex_replay::GLReplay identity;
        auto callback=vertex_replay::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback"); callback(impostor_raster_gpu_test::observeGL,nullptr);
        glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        impostor_test::Oracle stock; test::GLMaterial gl(stock); raster_replay::NativeRaster native(identity.luid);
        test::status(native.info->SetMessageCountLimit(100000),"retain all unfiltered native messages"); impostor_raster_gpu_test::retainedDebug=native.info;
        std::vector<float> unormShaderDepth,floatShaderDepth;
        const auto glUnorm=gl.run(witness,material,false,&unormShaderDepth),nativeUnorm=test::runNative(native,witness,source,false);
        const auto glFloat=gl.run(witness,material,true,&floatShaderDepth),nativeFloat=test::runNative(native,witness,source,true);
        auto shaderUnorm=glUnorm,shaderFloat=glFloat; shaderUnorm.depth=unormShaderDepth; shaderFloat.depth=floatShaderDepth;
        const auto saveDepth=[&](const char* name,const std::vector<float>& values) {
            const auto* first=reinterpret_cast<const std::uint8_t*>(values.data()); const std::vector<std::uint8_t> bytes(first,first+values.size()*sizeof(float));
            files.write(name,bytes.data(),bytes.size()); auto record=test::proof(name,bytes); record["components"]=1; record["meaning"]="depth"; return record;
        };
        const auto helperBytes=vertex_replay::read("indra/newview/firedodo_gl_shader_depth_readback.h",1024u*1024u);
        const json::object shaderDepthReference{{"method","actual-GL-texelFetch-D24-to-private-R32F"},
            {"helper",test::proof("firedodo_gl_shader_depth_readback.h",helperBytes)},
            {"glOriginal",saveDepth("gl-original-shader-depth.f32",unormShaderDepth)},
            {"glFP32",saveDepth("gl-fp32-shader-depth.f32",floatShaderDepth)},
            {"comparisons",json::object{{"originalRGBA8Comparison",test::compare(shaderUnorm,nativeUnorm)},
                {"FP32DiffuseComparison",test::compare(shaderFloat,nativeFloat)},{"GLFormatControl",test::compare(shaderUnorm,shaderFloat)},
                {"legacyOriginalControl",test::compare(shaderUnorm,glUnorm)},{"legacyFP32Control",test::compare(shaderFloat,glFloat)}}}};
        const auto unorm=test::compare(glUnorm,nativeUnorm),floating=test::compare(glFloat,nativeFloat);
        const auto messages=impostor_raster_gpu_test::debugMessages(); json::array glErrors;
        for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR) break; glErrors.push_back(error); if(at==63) impostor_raster_gpu_test::glRetentionFailure=true; }
        const bool technical=messages.empty()&&impostor_raster_gpu_test::glCorrectnessIssues==0&&!impostor_raster_gpu_test::glRetentionFailure&&glErrors.empty();
        bool known=true; json::array observations; for(const auto& observation:material.observations) { known&=observation.dither!=0&&observation.framebufferSrgb!=0;
            observations.push_back(json::object{{"dither",observation.dither},{"framebufferSrgb",observation.framebufferSrgb}}); }
        json::object shaderFiles;
        for(const auto* name:{"class1/avatar/avatarSkinV.glsl","class1/deferred/avatarV.glsl","class1/deferred/diffuseNoColorV.glsl",
            "class1/deferred/globalF.glsl","class1/deferred/deferredUtil.glsl","class1/deferred/avatarF.glsl","class1/deferred/diffuseAlphaMaskNoColorF.glsl"}) {
            const auto bytes=vertex_replay::read(std::filesystem::path("indra/newview/app_settings/shaders")/name,1024u*1024u); shaderFiles[name]=test::proof(name,bytes); }
        const bool mirrored=witness.formatVersion==4&&witness.nativeRasterPolicy==3;
        const std::string canonical=firedodo_native::nativeAvatarShader(),geometry=mirrored?
            firedodo_native::nativeImpostorMirroredAvatarRasterGeometryShader():firedodo_native::nativeImpostorAvatarRasterGeometryShader();
        const std::vector<std::uint8_t> canonicalBytes(canonical.begin(),canonical.end()),geometryBytes(geometry.begin(),geometry.end());
        files.write("canonical-avatar.hlsl",canonical.data(),canonical.size()); files.write("production-source-gs.hlsl",geometry.data(),geometry.size());
        json::object report{{"schema","firedodo-impostor-material-replay-v1"},{"diagnosticOnly",true},{"parityAccepted",false},{"technicalStatus",technical?"complete":"failed"},
            {"fullSourceParityStatus","not-accepted-attachment-geometry-and-post-passes-omitted"},{"fullSceneParityStatus","not-measured"},{"originalViewerCompilerContext",false},
            {"identity",json::object{{"avatar",witness.identity.avatar},{"resource",witness.identity.resource},{"generation",witness.identity.generation},{"backend",witness.identity.backend}}},
            {"snapshotIdentity",json::object{{"frame",witness.snapshotIdentity.frame},{"epoch",witness.snapshotIdentity.epoch},{"resource",witness.snapshotIdentity.resource},{"revision",witness.snapshotIdentity.revision}}},
            {"sourceFrame",witness.snapshotIdentity.frame},{"width",witness.extent.width},{"height",witness.extent.height},{"draws",source.draws().size()},{"vertices",source.vertices().size()},{"indices",source.indices().size()},
            {"textureCount",material.textures.size()},{"samplerCount",material.samplerTextureIndices.size()},{"materialProvenance",test::textureProofs(material)},
            {"inputVertex",test::proof(vertexPath,vertexBytes)},{"inputMaterial",test::proof(materialPath,materialBytes)},
            {"nativeCanonicalShader",test::proof("canonical-avatar.hlsl",canonicalBytes)},{"nativeGeometryShader",test::proof("production-source-gs.hlsl",geometryBytes)},
            {"stockGLShaderFiles",std::move(shaderFiles)},{"samePhysicalAdapterByLuid",true},{"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
            {"nativeVertexInput","original CPU geometry and exact original index/draw order"},{"GLImageImports",0},{"renderedImageInputs",0},
            {"attachmentGeometry",false},{"postLighting",false},{"terminalAlphaMask",false},{"nativeRasterPolicy",witness.nativeRasterPolicy},{"nativeRasterViewport",witness.nativeRasterViewport},
            {"observedDrawStates",std::move(observations)},{"observedGLDitherSrgbKnownForEveryDraw",known},{"stateDependentParityClaim",false},
            {"unknownObservationPolicy","offline-disabled baseline; state-dependent claim skipped"},
            {"originalRGBA8Comparison",unorm},{"FP32DiffuseComparison",floating},{"GLFormatControl",test::compare(glUnorm,glFloat)},{"nativeFormatControl",test::compare(nativeUnorm,nativeFloat)},
            {"separation","same GL program and same canonical native VS/GS/PS; only RTV0 RGBA8 versus RGBA32F; MRT1RGBA8/MRT2RGBA16UNORM/D24 unchanged"},
            {"images",json::object{{"glOriginal",test::save(files,"gl-original",glUnorm)},{"nativeOriginal",test::save(files,"native-original",nativeUnorm)},
                {"glFP32",test::save(files,"gl-fp32",glFloat)},{"nativeFP32",test::save(files,"native-fp32",nativeFloat)}}},
            {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",impostor_raster_gpu_test::glMessages()},{"GLGetErrors",glErrors},
            {"GLCorrectnessIssues",impostor_raster_gpu_test::glCorrectnessIssues},{"GLDriverPerformanceObservations",impostor_raster_gpu_test::glDriverPerformance},
            {"GLNotifications",impostor_raster_gpu_test::glOtherNotifications},{"GLRetentionFailure",impostor_raster_gpu_test::glRetentionFailure}};
        report["shaderDepthReference"]=shaderDepthReference;
        const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true;
        std::cout<<"MEASURE originalRGBA8="<<json::serialize(unorm)<<"\nMEASURE FP32Diffuse="<<json::serialize(floating)<<'\n';
        std::cout<<"MEASURE actualShaderDepth="<<json::serialize(shaderDepthReference.at("comparisons"))<<'\n';
        test::demand(technical,"zero unfiltered D3D warnings/errors and zero GL correctness diagnostics required; numerical differences remain diagnostic observations");
        std::cout<<"PASS: real material replay complete; no full source acceptance; report="<<output.u8string()<<"/report.json\n";
        impostor_raster_gpu_test::retainedDebug.Reset(); return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n';
        try { if(impostor_raster_gpu_test::retainedDebug) (void)impostor_raster_gpu_test::debugMessages(); } catch(...) {}
        impostor_raster_gpu_test::retainedDebug.Reset(); return 1; }
}

#endif // FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN
