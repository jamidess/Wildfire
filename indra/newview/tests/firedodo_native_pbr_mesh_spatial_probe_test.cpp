// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// The probe provider is the complete unchanged stock reflectionProbeF. Its
// inputs below come from actual owned deferred material/depth planes. Only the
// frozen opaque scalar oracle handles the terminal GGX/IBL lighting equations.
#define NOMINMAX
#include <iostream>
#include <cstdlib>
static void require(bool,const char*);
#include "firedodo_native_pbr_mesh_test.h"
#include "firedodo_native_pbr_lighting_test.h"
#pragma push_macro("main")
#undef main
#define main opaqueSpatialUnusedAlphaMain
#include "firedodo_native_pbr_alpha_spatial_probe_test.cpp"
#undef main
#pragma pop_macro("main")

namespace mesh_spatial_test {
namespace frozen=firedodo_native_test;
namespace ordinary=spatial_alpha_test;
using Data=pbr_spatial_test::Data;
using Pixel=frozen::PbrVec4;
using Vec=frozen::PbrVec3;
static ID3D12InfoQueue* info=nullptr;
static ID3D12Device* diagnosticDevice=nullptr;
static ID3D12CommandQueue* diagnosticQueue=nullptr;
static unsigned checks=0,images=0,pairs=0;
static std::vector<std::pair<UINT64,UINT64>> samplers;
static std::vector<std::pair<UINT64,UINT64>> producerClears;
static void checkCpu(bool value,const char* label) { ++checks; require(value,label); }
struct Material {
    frozen::PbrMeshFixture fixture=frozen::meshFixture();
    GrassDrawMatrices pose=frozen::meshMatrices();
    TerrainPbrLightingSnapshot pbr=frozen::pbrLightingFixture(801);
    bool rigged=false,masked=false;
    explicit Material(bool skin=false,bool mask=false):rigged(skin),masked(mask) {
        for(auto& vertex:fixture.vertices) vertex.normal={{.3f,.4f,.8660254038f}};
        pose.modelView[11]=-1.7f;
        if(skin) {
            for(auto& vertex:fixture.vertices) vertex.weights={{.25f,1.75f,0,0}};
            pose.skin.joints={{{.8f,0,0,.1f,0,1.1f,0,-.2f,0,0,1.3f,.15f}},
                {{1.2f,0,0,-.1f,0,.9f,0,.2f,0,0,.7f,.25f}}};
            pose.modelView[3]=.05f; pose.modelView[7]=-.1f;
            pose.modelViewProjection[0]=1/1.1f; pose.modelViewProjection[5]=1/.95f;
            pose.modelViewProjection[10]=-.5f; pose.modelViewProjection[11]=-.25f;
            pbr.inverseProjection[0]=1.1f; pbr.inverseProjection[5]=.95f;
        } else {
            pose.modelViewProjection[10]=-.5f; pose.modelViewProjection[11]=.6f;
        }
        if(mask) {
            fixture.material.minimumAlpha=(173.f/255)*(211.f/255);
            for(unsigned y=0;y<4;++y) for(unsigned x=0;x<2;++x)
                fixture.textures[0].mips[0].bytes[(y*4+x)*4+3]=0;
            fixture.textures[0].revision=skyTextureContentRevision(fixture.textures[0]);
        }
    }
    float depth() const { return rigged?.3175f:.4f; }
    float eyeZ() const { return rigged?-1.135f:-1.3f; }
    GrassDrawMatrices oraclePose() const {
        auto result=pose;
        if(rigged) { result.normalTransform[0]=1.1f; result.normalTransform[5]=.95f; result.normalTransform[10]=.85f; }
        return result;
    }
};
struct Scene {
    TerrainDeferredSceneFrame native;
    std::array<std::array<Pixel,extent*extent>,4> planes{};
    std::array<float,extent*extent> depth{};
    TerrainPbrLightingSnapshot pbr;
    bool simple=false;
};
static Vec decodedNormal(const Scene& scene,unsigned index) {
    const auto& encoded=scene.planes[2][index];
    const float x=encoded[0]*4-2,y=encoded[1]*4-2,square=x*x+y*y;
    const float scale=std::sqrt((std::max)(0.f,1-square/4));
    return {{x*scale,y*scale,1-square/2}};
}
static Vec decodedEye(const Scene& scene,unsigned x,unsigned y) {
    const Pixel clip{{(x+.5f)*2/extent-1,1-(y+.5f)*2/extent,scene.depth[y*extent+x],1}};
    Pixel eye{};
    for(unsigned c=0;c<4;++c) for(unsigned row=0;row<4;++row)
        eye[c]+=clip[row]*scene.pbr.inverseProjection[row*4+c];
    return {{eye[0]/eye[3],eye[1]/eye[3],eye[2]/eye[3]}};
}
static Vec atmosphericAmbient(const Vec& normal,const TerrainLightingParameters& parameters) {
    const float opposite=frozen::pbrTestClamp(std::fabs(frozen::pbrTestDot(normal,parameters.lightDirection)));
    const float amount=1-.25f*opposite*opposite;
    Vec result{};
    for(unsigned c=0;c<3;++c) {
        const float cloud=parameters.ambient[c]+(1-parameters.ambient[c])*parameters.cloudShadow*.5f;
        result[c]=std::pow((std::max)(0.f,cloud),.9f)*.57f*amount;
        if(parameters.classicMode==0) result[c]=frozen::pbrDecode(result[c]);
        result[c]*=parameters.skyAmbientScale;
    }
    return result;
}
static void cpu() {
    pbr_spatial_test::cpu();
    for(bool skin:{false,true}) {
        const Material material(skin); Scene scene; scene.pbr=material.pbr; scene.depth.fill(material.depth());
        for(auto& pixel:scene.planes[2]) pixel={{.5f,.5f,0,.67f}};
        for(const auto xy:std::array<std::array<unsigned,2>,3>{{{{0,0}},{{8,8}},{{15,15}}}}) {
            const auto eye=decodedEye(scene,xy[0],xy[1]);
            const Vec expected{{((xy[0]+.5f)*2/extent-1)*(skin?1.1f:1.f),
                (1-(xy[1]+.5f)*2/extent)*(skin?.95f:1.f),material.eyeZ()}};
            for(unsigned c=0;c<3;++c) checkCpu(std::fabs(eye[c]-expected[c])<.000001f,
                "deferred row-vector inverse reconstructs actual static or weighted-skin eye projection at source depth");
        }
        checkCpu(decodedNormal(scene,0)==Vec{{0,0,1}},"actual deferred two-channel normal decode retains original mapped normal without extra normalization");
    }
    const auto source=terrainLightingDiagnosticShader();
    for(const auto entry:std::array<std::pair<const char*,const char*>,2>{{{"vs","vs_5_0"},{"ps","ps_5_0"}}}) {
        Com<ID3DBlob> code,diagnostic;
        const auto hr=D3DCompile(source.data(),source.size(),"opaque-spatial-cpu-source",nullptr,nullptr,
            entry.first,entry.second,D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&diagnostic);
        if(FAILED(hr)&&diagnostic) std::cerr<<static_cast<const char*>(diagnostic->GetBufferPointer());
        checkCpu(SUCCEEDED(hr)&&code&&code->GetBufferSize()>0,"full production deferred lighting VS/PS compiles without a GPU or GL context");
    }
    TerrainLightingDiagnosticFrame fresh;
    checkCpu(!fresh.valid()&&!fresh.color()&&!fresh.spatialProbesEnabled()&&fresh.spatialProbeLevel()==0&&
        fresh.spatialProbeInfluenceCount()==0&&fresh.spatialIrradianceCubeCount()==0&&fresh.spatialLocalRadianceCubeCount()==0,
        "unrecorded opaque spatial consumer exposes no successful admission telemetry");
    std::cout<<"[PASS] Opaque spatial CPU checks="<<checks<<" plus unchanged composite27; real deferred projection/normal, complete generated VS/PS compilation before device creation"<<std::endl;
}
static Scene produce(ID3D12Device* device,ID3D12CommandQueue* queue,Material material,bool simple=false) {
    Scene result; result.pbr=material.pbr; result.simple=simple;
    TerrainOutputSnapshot output;
    if(simple) {
        std::array<GrassVertex,4> vertices{};
        for(unsigned i=0;i<4;++i) {
            vertices[i].position=material.fixture.vertices[i].position;
            vertices[i].normal={{0,0,1}}; vertices[i].uv=material.fixture.vertices[i].uv; vertices[i].color={{255,255,255,255}};
        }
        GrassDrawSource source; source.resource=89920; source.revision=1; source.vertices=vertices.data(); source.vertexCount=4;
        source.indices=material.fixture.indices.data(); source.indexCount=6; source.texture=&material.fixture.textures[0];
        GrassSnapshot owned; require(owned.capture({801,1,89921,1},&source,1)==GrassCheck::Ready,"actual unchanged Simple material capture");
        GrassRenderer producer; auto config=frozen::meshConfig(CloudTargetLayout::ViewerHDR); config.emissive=false;
        auto camera=frozen::meshView(); camera.matrices[0]=material.pose;
        const auto producerBegin=info->GetNumStoredMessages();
        require(SUCCEEDED(producer.create(device,queue,config,owned,nullptr,TexturedMeshMode::OpaqueSimple)),"actual Simple deferred source resource creation");
        const auto clearBegin=info->GetNumStoredMessages();
        require(SUCCEEDED(producer.record(owned,camera)),"actual Simple geometry and inherited target clear record");
        producerClears.emplace_back(clearBegin,info->GetNumStoredMessages());
        require(SUCCEEDED(producer.snapshot(output)),"actual Simple deferred source before spatial preservation controls");
        samplers.emplace_back(producerBegin,info->GetNumStoredMessages());
        owned.clear(); require(SUCCEEDED(producer.submit())&&SUCCEEDED(producer.wait(30000)),"retire unchanged Simple typed material generation");
    } else {
        auto source=material.fixture.source(); source.skinned=material.rigged;
        PbrMeshSnapshot owned;
        require(owned.capture({801,1,89910,1},&source,1,nullptr,material.masked?PbrMeshMode::AlphaMask:PbrMeshMode::Opaque)==GrassCheck::Ready,
            "real opaque or mask PBR source with actual weighted rigging");
        PbrMeshRenderer producer; auto camera=frozen::meshView(); camera.matrices[0]=material.pose;
        const auto producerBegin=info->GetNumStoredMessages();
        require(SUCCEEDED(producer.create(device,queue,frozen::meshConfig(CloudTargetLayout::ViewerHDR),owned)),"actual typed PBR material renderer resource creation");
        const auto clearBegin=info->GetNumStoredMessages();
        require(SUCCEEDED(producer.record(owned,camera)),"actual PBR geometry and inherited target clear record");
        producerClears.emplace_back(clearBegin,info->GetNumStoredMessages());
        require(SUCCEEDED(producer.snapshot(output)),"actual typed PBR material/depth renderer before deferred scene ownership");
        samplers.emplace_back(producerBegin,info->GetNumStoredMessages());
        frozen::MeshReads reads; reads.record(device,producer);
        owned.clear(); require(SUCCEEDED(producer.submit())&&SUCCEEDED(producer.wait(30000)),"PBR material source upload outlives cleared caller packet");
        for(const auto xy:std::array<std::array<unsigned,2>,3>{{{{4,5}},{{8,8}},{{12,10}}}}) {
            const auto expected=frozen::meshOracle(material.fixture,material.oraclePose(),{{(xy[0]+.5f)/extent,1-(xy[1]+.5f)/extent}});
            reads.compare(expected,xy[0],xy[1],expected.discarded?1:material.depth(),CloudTargetLayout::ViewerHDR,
                "actual static/weighted/animated/masked PBR G-buffer matches frozen material scalar oracle");
        }
    }
    Frame frame; frame.number=801; frame.reset=Reset::FirstFrame;
    TerrainSceneFrameOwner owner; TerrainSceneInput input;
    require(owner.adopt(std::move(output),frame,{extent,extent},input,Opaque|(simple?0u:Pbr)|(material.masked?Alpha:0u)),
        "owned actual deferred scene retains mesh/mask coverage and source depth");
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"owned deferred scene private list");
    const auto before=info->GetNumStoredMessages();
    require(SUCCEEDED(result.native.record(device,commands.list(),input)),"actual native deferred scene owns all material and depth resources");
    samplers.emplace_back(before,info->GetNumStoredMessages());
    constexpr auto shaderRead=static_cast<D3D12_RESOURCE_STATES>(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    std::array<CloudReadback,4> reads; CloudReadback depth;
    for(unsigned role=0;role<4;++role) {
        auto* resource=result.native.resource(role==3?4:role); if(!resource) continue;
        frozen::meshBarrier(commands.list(),resource,shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(reads[role].create(device,resource,extent,extent))&&SUCCEEDED(reads[role].record(commands.list(),resource)),"read actual typed deferred material plane");
        frozen::meshBarrier(commands.list(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,shaderRead);
    }
    frozen::meshBarrier(commands.list(),result.native.depth(),shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(depth.create(device,result.native.depth(),extent,extent))&&SUCCEEDED(depth.record(commands.list(),result.native.depth())),"read actual native D32 deferred geometry depth");
    frozen::meshBarrier(commands.list(),result.native.depth(),D3D12_RESOURCE_STATE_COPY_SOURCE,shaderRead);
    material=Material{};
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"actual native deferred copies retire before source resource owners are released");
    owner=TerrainSceneFrameOwner{};
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        const unsigned at=y*extent+x;
        for(unsigned role=0;role<(simple?3u:4u);++role)
            require(SUCCEEDED(reads[role].copyRgbaPixel(x,y,result.planes[role][at])),"observed native deferred material fields feed independent stock GL");
        require(SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[at])),"observed native D32 feeds inverse projection and coverage");
        if(result.depth[at]<1) {
            const auto n=decodedNormal(result,at); const auto eye=decodedEye(result,x,y);
            for(float value:n) require(std::isfinite(value),"decoded actual native normal finite");
            for(float value:eye) require(std::isfinite(value),"decoded actual native eye finite");
            if(!simple) require(std::fabs(result.planes[2][at][3]-.67f)<.000031f,"actual typed PBR flag retained through owned deferred copy");
        }
    }
    return result;
}
struct DeferredStock:pbr_spatial_test::Stock {
    DeferredStock() {
        api.glDeleteProgram(program); program=api.glCreateProgram();
        std::ifstream file("indra/newview/app_settings/shaders/class3/deferred/reflectionProbeF.glsl");
        require(file.good(),"read complete unchanged spatial PBR reflection provider");
        const std::string source((std::istreambuf_iterator<char>(file)),{});
        const std::string vertex="#version 420 core\nvoid main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.-1.,0,1);}";
        const std::string fragment="#version 420 core\n#define REF_SAMPLE_COUNT 32\n#define REFMAP_LEVEL 3\n"+source+
            "\nuniform sampler2D oraclePosition,oracleNormal,oracleAmbient;"
            "layout(location=0) out vec4 irradiance_color;layout(location=1) out vec4 radiance_color;\n"
            "void main(){ivec2 p=ivec2(gl_FragCoord.xy);vec3 pos=texelFetch(oraclePosition,p,0).xyz;"
            "vec4 surface=texelFetch(oracleNormal,p,0);vec3 ambient=texelFetch(oracleAmbient,p,0).xyz;"
            "vec3 irr=ambient;vec3 rad=vec3(0);sampleReflectionProbes(irr,rad,vec2(0),pos,surface.xyz,1.-surface.w,false,ambient);"
            "irradiance_color=vec4(irr,float(probeInfluences));radiance_color=vec4(rad,float(probeInfluences));}\n";
        for(const auto& stage:std::array<std::pair<GLenum,std::string>,2>{{{GL_VERTEX_SHADER,vertex},{GL_FRAGMENT_SHADER,fragment}}}) {
            const auto shader=api.glCreateShader(stage.first); const char* bytes=stage.second.c_str();
            api.glShaderSource(shader,1,&bytes,nullptr); api.glCompileShader(shader); GLint success=0;
            api.glGetShaderiv(shader,GL_COMPILE_STATUS,&success);
            if(!success) { char log[8192]={}; api.glGetShaderInfoLog(shader,sizeof(log),nullptr,log); std::cerr<<log; }
            require(success!=0,"compile complete unchanged PBR stock reflection/irradiance provider with private two-target observer");
            api.glAttachShader(program,shader); api.glDeleteShader(shader);
        }
        api.glLinkProgram(program); GLint success=0; api.glGetProgramiv(program,GL_LINK_STATUS,&success);
        if(!success) { char log[8192]={}; api.glGetProgramInfoLog(program,sizeof(log),nullptr,log); std::cerr<<log; }
        require(success!=0,"link unchanged sampleReflectionProbes/doProbeSample with SSR and hero disabled");
        const GLuint block=api.glGetUniformBlockIndex(program,"ReflectionProbes");
        require(block!=GL_INVALID_INDEX,"actual PBR stock reflection UBO block");
        GLint size=0; api.glGetActiveUniformBlockiv(program,block,GL_UNIFORM_BLOCK_DATA_SIZE,&size);
        require(size==blockSize,"full stock PBR and ambient provider share the exact queried std140 layout");
        const char* names[]={"refBox[0]","refSphere[0]","refParams[0]","refIndex[0]","refNeighbor[0]","refBucket[0]","refmapCount"};
        for(unsigned i=0;i<7;++i) {
            GLuint field=GL_INVALID_INDEX; api.glGetUniformIndices(program,1,&names[i],&field);
            require(field!=GL_INVALID_INDEX,"actual PBR stock UBO member exists"); GLint offset=-1;
            api.glGetActiveUniformsiv(program,1,&field,GL_UNIFORM_OFFSET,&offset);
            require(offset==offsets[i],"unchanged provider UBO field layout retained exactly");
        }
        api.glUniformBlockBinding(program,block,0);
    }
    Result draw(const Data& data,const Scene& input,const TerrainLightingParameters& lighting) {
        const auto packet=data.capture(); std::vector<unsigned char> bytes(static_cast<std::size_t>(blockSize),0);
        const auto put=[&](GLint at,const void* source,std::size_t size) {
            require(at>=0&&static_cast<std::size_t>(at)+size<=bytes.size(),"PBR original stock UBO write bounds"); std::memcpy(bytes.data()+at,source,size);
        };
        for(std::size_t i=0;i<data.volume.influences.size();++i) {
            const auto& p=data.volume.influences[i]; const GLint n=static_cast<GLint>(i);
            put(offsets[0]+n*64,p.box.data(),sizeof(p.box)); put(offsets[1]+n*16,p.sphere.data(),sizeof(p.sphere));
            put(offsets[2]+n*16,p.parameters.data(),sizeof(p.parameters)); put(offsets[3]+n*16,p.index.data(),sizeof(p.index));
            if(p.index[1]>=0&&!p.neighbors.empty()) put(offsets[4]+p.index[1]*16,p.neighbors.data(),p.neighbors.size()*sizeof(std::int32_t));
        }
        for(unsigned i=0;i<256;++i) put(offsets[5]+static_cast<GLint>(i)*16,&data.volume.buckets[i],sizeof(std::int32_t));
        const GLint count=static_cast<GLint>(data.volume.influences.size()); put(offsets[6],&count,sizeof(count));
        api.glBindBuffer(GL_UNIFORM_BUFFER,ubo); api.glBufferData(GL_UNIFORM_BUFFER,blockSize,bytes.data(),GL_STATIC_DRAW);
        api.glBindBufferBase(GL_UNIFORM_BUFFER,0,ubo);
        std::array<GLuint,2> arrays{}; glGenTextures(2,arrays.data());
        api.glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,arrays[0]);
        for(unsigned level=0;level<5;++level) {
            const auto& defaultMip=packet.defaultRadiance().mips()[level]; const unsigned side=defaultMip.width;
            const std::size_t cubeValues=static_cast<std::size_t>(side)*side*24;
            std::vector<float> values(258u*cubeValues,0);
            std::copy(defaultMip.rgba.begin(),defaultMip.rgba.end(),values.begin());
            for(const auto& local:packet.localRadiance().cubes())
                std::copy(local.mips[level].rgba.begin(),local.mips[level].rgba.end(),values.begin()+local.cubeIndex*cubeValues);
            api.glTexImage3D(GL_TEXTURE_CUBE_MAP_ARRAY,static_cast<GLint>(level),GL_RGBA32F,side,side,258*6,0,GL_RGBA,GL_FLOAT,values.data());
        }
        glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR); glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        for(GLenum p:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R}) glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,p,GL_CLAMP_TO_EDGE);
        api.glActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,arrays[1]);
        const auto& ambient=packet.ambient().irradiance(); const auto side=ambient.cubes()[0].mips[0].width;
        const std::size_t ambientValues=static_cast<std::size_t>(side)*side*24;
        std::vector<float> irradiance(256u*ambientValues,0);
        for(const auto& local:ambient.cubes()) std::copy(local.mips[0].rgba.begin(),local.mips[0].rgba.end(),irradiance.begin()+local.cubeIndex*ambientValues);
        api.glTexImage3D(GL_TEXTURE_CUBE_MAP_ARRAY,0,GL_RGBA32F,side,side,256*6,0,GL_RGBA,GL_FLOAT,irradiance.data());
        glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        for(GLenum p:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R}) glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,p,GL_CLAMP_TO_EDGE);
        std::array<std::vector<float>,3> planes; for(auto& plane:planes) plane.resize(extent*extent*4);
        for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
            const auto index=y*extent+x;
            const bool covered=input.depth[index]<1;
            const auto eye=covered?decodedEye(input,x,y):Vec{{0,0,-1}};
            const auto normal=covered?decodedNormal(input,index):Vec{{0,0,1}};
            const auto ambientColor=atmosphericAmbient(normal,lighting);
            const unsigned at=((extent-1-y)*extent+x)*4;
            for(unsigned c=0;c<3;++c) {
                planes[0][at+c]=eye[c]; planes[1][at+c]=normal[c]; planes[2][at+c]=ambientColor[c];
            }
            planes[1][at+3]=covered?input.planes[1][index][1]:0;
        }
        std::array<GLuint,3> textures{}; glGenTextures(3,textures.data());
        for(unsigned i=0;i<3;++i) {
            api.glActiveTexture(GL_TEXTURE0+i); glBindTexture(GL_TEXTURE_2D,textures[i]);
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,extent,extent,0,GL_RGBA,GL_FLOAT,planes[i].data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        }
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); api.glUseProgram(program); api.glBindVertexArray(vao);
        api.glUniform1i(api.glGetUniformLocation(program,"oraclePosition"),0); api.glUniform1i(api.glGetUniformLocation(program,"oracleNormal"),1);
        api.glUniform1i(api.glGetUniformLocation(program,"oracleAmbient"),2); api.glUniform1i(api.glGetUniformLocation(program,"reflectionProbes"),3);
        api.glUniform1i(api.glGetUniformLocation(program,"irradianceProbes"),4); api.glUniform1i(api.glGetUniformLocation(program,"classic_mode"),lighting.classicMode>=.5f?1:0);
        uniformFloat(api.glGetUniformLocation(program,"max_probe_lod"),data.maxLod);
        api.glUniformMatrix3fv(api.glGetUniformLocation(program,"env_mat"),1,GL_TRUE,data.volume.environment.data());
        glViewport(0,0,extent,extent); glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST);
        glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS); glDrawArrays(GL_TRIANGLES,0,3);
        Result result;
        for(unsigned role=0;role<2;++role) {
            std::vector<float> bottom(extent*extent*4); auto& targetPixels=role==0?result.irradiance:result.radiance; targetPixels.resize(bottom.size());
            glReadBuffer(GL_COLOR_ATTACHMENT0+role); glReadPixels(0,0,extent,extent,GL_RGBA,GL_FLOAT,bottom.data());
            for(unsigned y=0;y<extent;++y) std::copy_n(bottom.begin()+(extent-1-y)*extent*4,extent*4,targetPixels.begin()+y*extent*4);
        }
        glReadBuffer(GL_COLOR_ATTACHMENT0); glDeleteTextures(3,textures.data()); glDeleteTextures(2,arrays.data());
        require(glGetError()==GL_NO_ERROR&&ordinary::gl_oracle::errors==0,"actual unchanged PBR spatial reflection/ambient GL execution clean");
        for(const auto* pixels:{&result.irradiance,&result.radiance}) for(float value:*pixels) require(std::isfinite(value)&&value>=0,"defined stock spatial PBR outputs finite/nonnegative");
        return result;
    }
};
static HRESULT record(TerrainLightingDiagnosticFrame& output,ID3D12Device* device,ID3D12GraphicsCommandList* list,
    const Scene& scene,const TerrainLightingParameters& lighting,const TerrainPbrLightingSnapshot* pbr,
    const PbrProbeSnapshot* spatial,std::string* diagnostic=nullptr,bool legacy=false,
    const TerrainSunShadowSnapshot* shadow=nullptr,const TerrainAmbientOcclusionSnapshot* ao=nullptr) {
    return output.record(device,list,scene.native,lighting,diagnostic,shadow,ao,nullptr,nullptr,nullptr,pbr,legacy,
        nullptr,nullptr,nullptr,nullptr,nullptr,{},spatial);
}
using Image=std::array<Pixel,extent*extent>;
static Image readImage(CloudReadback& color) {
    Image result{};
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
        require(SUCCEEDED(color.copyRgbaPixel(x,y,result[y*extent+x])),"opaque spatial full native HDR output readback");
    ++images; return result;
}
static Image draw(ID3D12Device* device,ID3D12CommandQueue* queue,const Scene& scene,
    const TerrainLightingParameters& lighting,const PbrProbeSnapshot* spatial,bool probes=true,bool legacy=false,
    float shadowValue=1,float aoValue=1,const TerrainPbrLightingSnapshot* terminal=nullptr) {
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"opaque spatial lighting private commands");
    auto packet=terminal?*terminal:scene.pbr; packet.probesEnabled=probes; auto probesOwned=spatial?*spatial:PbrProbeSnapshot{};
    if(legacy) {
        packet.legacyLightFunc=packet.brdf; packet.legacyLightFunc.u=packet.legacyLightFunc.v=SkyTextureWrap::Clamp;
        packet.legacyLightFunc.lastMip=0;
        packet.legacyLightFunc.revision=skyTextureContentRevision(packet.legacyLightFunc);
    }
    TerrainSunShadowSnapshot shadow; shadow.extent={extent,extent}; shadow.texels.assign(extent*extent,shadowValue);
    TerrainAmbientOcclusionSnapshot ao; ao.extent={extent,extent}; ao.texels.assign(extent*extent,aoValue);
    TerrainLightingDiagnosticFrame output; std::string diagnostic; const auto before=info->GetNumStoredMessages();
    const auto hr=record(output,device,commands.list(),scene,lighting,&packet,spatial?&probesOwned:nullptr,&diagnostic,legacy,
        shadowValue<1?&shadow:nullptr,aoValue<1?&ao:nullptr);
    samplers.emplace_back(before,info->GetNumStoredMessages());
    if(FAILED(hr)) std::cerr<<"Opaque spatial record0x"<<std::hex<<hr<<std::dec<<" probes="<<probes<<" legacy="<<legacy
        <<" simple="<<scene.simple<<" spatial="<<(spatial!=nullptr)<<" shadow="<<shadowValue<<" ao="<<aoValue<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&output.valid()&&output.coverage()==scene.native.coverage(),"actual opaque deferred PBR spatial pass records exact owned coverage");
    require(output.spatialProbesEnabled()==(spatial!=nullptr)&&output.spatialProbeLevel()==(spatial?3u:0u)&&
        output.spatialProbeInfluenceCount()==(spatial?spatial->ambient().volume().influences().size():0)&&
        output.spatialIrradianceCubeCount()==(spatial?spatial->ambient().irradiance().cubes().size():0)&&
        output.spatialLocalRadianceCubeCount()==(spatial?spatial->localRadiance().cubes().size():0),"success-only opaque spatial metadata counts actual original referenced banks");
    CloudReadback read; require(SUCCEEDED(read.create(device,output.color(),extent,extent))&&SUCCEEDED(read.record(commands.list(),output.color())),"opaque spatial HDR result staged readback");
    require(record(output,device,commands.list(),scene,lighting,&packet,spatial)==E_UNEXPECTED,"immutable opaque spatial consumer refuses duplicate generation");
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&
        SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(commands.submit()),"GPU consumption held behind independent ownership fence");
    packet={}; probesOwned.clear(); shadow.texels.clear(); ao.texels.clear();
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(commands.wait(30000)),"opaque spatial default/local/mips/volume staging outlives cleared caller packets");
    return readImage(read);
}
static TerrainPbrLightingSnapshot terminalProbe(const Scene& scene,const DeferredStock::Result& stock,unsigned index) {
    auto packet=scene.pbr; packet.probesEnabled=true; packet.maxProbeLod=0; packet.radianceScale=packet.irradianceScale=1;
    for(unsigned role=0;role<2;++role) {
        WaterProbeMip mip; mip.width=mip.height=1; mip.rgba.resize(24);
        const auto& pixels=role==0?stock.radiance:stock.irradiance;
        for(unsigned face=0;face<6;++face) { for(unsigned c=0;c<3;++c) mip.rgba[face*4+c]=pixels[index*4+c]; mip.rgba[face*4+3]=1; }
        auto& probe=role==0?packet.radiance:packet.irradiance;
        require(probe.capture(801,1,89930+role,1,{mip})==WaterProbeCheck::Ready,"actual stock GL opaque reflection/ambient fed to unchanged scalar opaque oracle as constant scale-one cubes");
    }
    return packet;
}
static void compare(const Image& actual,const Scene& scene,const TerrainLightingParameters& lighting,
    const DeferredStock::Result& stock,const char* label,float shadow=1,float screenAo=1) {
    unsigned covered=0;
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        const auto at=y*extent+x;
        if(scene.depth[at]>=1) { require(actual[at]==Pixel{{0,0,0,0}},"actual native mask holes emit exact RGBA0 before normal decode/probe selection"); continue; }
        ++covered;
        std::array<Pixel,4> material{}; for(unsigned role=0;role<4;++role) material[role]=scene.planes[role][at];
        const auto expected=frozen::pbrLightingOracle(material,scene.depth[at],x,y,extent,extent,lighting,terminalProbe(scene,stock,at),shadow,screenAo);
        for(unsigned c=0;c<3;++c) {
            const float tolerance=.0005f*(std::max)(1.f,std::fabs(expected[c]));
            if(std::fabs(actual[at][c]-expected[c])>=tolerance) {
                std::cerr<<"Opaque spatial "<<label<<" x="<<x<<" y="<<y<<" c="<<c<<" actual="<<actual[at][c]<<" expected="<<expected[c]<<std::endl;
                const auto terminal=terminalProbe(scene,stock,at);
                const auto baseline=draw(diagnosticDevice,diagnosticQueue,scene,lighting,nullptr,true,false,shadow,screenAo,&terminal);
                const auto normal=decodedNormal(scene,at),eye=decodedEye(scene,x,y);
                std::cerr.precision(10);
                std::cerr<<"Bounded diagnostic unchanged default-terminal="<<baseline[at][c]<<" scalar="<<expected[c]
                    <<" spatial="<<actual[at][c]<<" delta="<<actual[at][c]-expected[c]<<" bound="<<tolerance
                    <<" depth="<<scene.depth[at]<<" classic="<<lighting.classicMode<<" preExposure="<<lighting.preExposure
                    <<" encodedNormal="<<material[2][0]<<","<<material[2][1]<<" decoded="<<normal[0]<<","<<normal[1]<<","<<normal[2]
                    <<" eye="<<eye[0]<<","<<eye[1]<<","<<eye[2]<<" ORM="<<material[1][0]<<","<<material[1][1]<<","<<material[1][2]
                    <<" GLirr="<<stock.irradiance[at*4]<<","<<stock.irradiance[at*4+1]<<","<<stock.irradiance[at*4+2]
                    <<" GLrad="<<stock.radiance[at*4]<<","<<stock.radiance[at*4+1]<<","<<stock.radiance[at*4+2]<<std::endl;
            }
            require(std::isfinite(actual[at][c])&&std::fabs(actual[at][c]-expected[c])<tolerance,"actual stock probe outputs plus untouched opaque scalar BRDF match original .0005-relative bound");
        }
        require(actual[at][3]==1,"opaque spatial deferred final HDR alpha remains1");
    }
    require(covered>0,"actual PBR opaque or mask source has meaningful geometry coverage"); ++pairs;
}
static TerrainLightingParameters parameters(bool classic=false) {
    TerrainLightingParameters result;
    // A common low HDR range keeps all pixels under the original strict
    // opaque scalar bound at the unchanged half-float terminal consumer.
    // The retained high-range failure was reproduced by its old default path
    // with identical observed stock probe inputs; probe bounds stay unchanged.
    result.classicMode=classic?1.f:0.f; result.preExposure=.25f;
    result.ambient={{.24f,.33f,.42f}}; result.sunlight={{.4f,.6f,.8f}};
    result.lightDirection={{0,0,1}};
    result.blueDensity={{.04f,.06f,.02f}}; result.hazeDensity=.03f;
    result.densityMultiplier=.3f; result.cloudShadow=.2f;
    return result;
}
static void compareDefault(const Image& actual,const Scene& scene,const TerrainLightingParameters& lighting,bool probes) {
    auto packet=scene.pbr; packet.probesEnabled=probes;
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        const auto at=y*extent+x; if(scene.depth[at]>=1) continue;
        std::array<Pixel,4> material{}; for(unsigned role=0;role<4;++role) material[role]=scene.planes[role][at];
        const auto expected=frozen::pbrLightingOracle(material,scene.depth[at],x,y,extent,extent,lighting,packet);
        for(unsigned c=0;c<3;++c) require(std::isfinite(actual[at][c])&&
            std::fabs(actual[at][c]-expected[c])<.0005f*(std::max)(1.f,std::fabs(expected[c])),
            "null spatial enabled/disabled opaque lighting retains untouched default-only scalar equations and original strict bound");
        require(actual[at][3]==1,"unchanged null opaque lighting alpha remains1");
    }
}
static void mixedLayers(ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto pbrScene=produce(device,queue,Material(false,true));
    Data data; data.directional=true; const auto spatial=data.capture(); const auto lighting=parameters();
    for(float simpleDepth:{.6f,.2f}) {
        Material material; material.pose.modelViewProjection[11]=simpleDepth+.2f;
        material.pose.modelView[11]=-.9f-2*simpleDepth;
        const auto simpleScene=produce(device,queue,std::move(material),true);
        CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"actual mixed opaque layers private commands");
        TerrainLightingDiagnosticFrame pbrLight,simpleLight; const auto before=info->GetNumStoredMessages();
        require(SUCCEEDED(record(pbrLight,device,commands.list(),pbrScene,lighting,&pbrScene.pbr,&spatial))&&
            SUCCEEDED(record(simpleLight,device,commands.list(),simpleScene,lighting,&simpleScene.pbr,nullptr)),
            "actual spatial PBR and unchanged Simple independently bind their own deferred descriptor/constant banks");
        samplers.emplace_back(before,info->GetNumStoredMessages());
        TerrainLitSceneInput pbrLayer,simpleLayer; require(pbrLayer.bind(pbrLight,pbrScene.native)&&simpleLayer.bind(simpleLight,simpleScene.native),"actual mixed lit layers retain owned source depth");
        LitSceneLayerSet layers; require(layers.add(simpleLayer)&&layers.add(pbrLayer)&&layers.valid()&&layers.count()==2&&
            layers.coverage()==(Opaque|Pbr|Alpha),"actual mixed opaque spatial PBR mask/Simple layer set retains full coverage union");
        frozen_pbr::Target destination; destination.create(device); destination.clear(commands.list(),{{0,0,0,0}},false);
        std::array<TerrainLitSceneComposer,2> composers;
        for(unsigned n=0;n<2;++n) require(SUCCEEDED(composers[n].create(device))&&SUCCEEDED(composers[n].record(commands.list(),*layers.layer(n),
            destination.color.Get(),destination.depth.Get(),extent,extent)),"actual native mixed spatial layers compose with shared D32 occlusion");
        frozen::meshBarrier(commands.list(),destination.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        frozen::meshBarrier(commands.list(),destination.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        CloudReadback color,depth,pbrRead,simpleRead;
        require(SUCCEEDED(color.create(device,destination.color.Get(),extent,extent))&&SUCCEEDED(color.record(commands.list(),destination.color.Get()))&&
            SUCCEEDED(depth.create(device,destination.depth.Get(),extent,extent))&&SUCCEEDED(depth.record(commands.list(),destination.depth.Get()))&&
            SUCCEEDED(pbrRead.create(device,pbrLight.color(),extent,extent))&&SUCCEEDED(pbrRead.record(commands.list(),pbrLight.color()))&&
            SUCCEEDED(simpleRead.create(device,simpleLight.color(),extent,extent))&&SUCCEEDED(simpleRead.record(commands.list(),simpleLight.color())),"actual mixed spatial/native layer color and D32 readbacks");
        require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"actual mixed deferred lighting/composition retires before resource ownership release");
        const auto result=readImage(color),pbrPixels=readImage(pbrRead),simplePixels=readImage(simpleRead);
        for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
            const auto at=y*extent+x; const bool pbrWins=pbrScene.depth[at]<simpleScene.depth[at];
            const auto& expected=pbrWins?pbrPixels[at]:simplePixels[at];
            for(unsigned c=0;c<4;++c) require(std::fabs(result[at][c]-expected[c])<.003f,
                "mixed spatial PBR/Simple depth composition preserves actual lit color within unchanged half-float composition bound");
            float actualDepth=0; require(SUCCEEDED(depth.copyR32fPixel(x,y,actualDepth))&&
                actualDepth==(pbrWins?pbrScene.depth[at]:simpleScene.depth[at]),"actual mixed spatial PBR mask holes/near Simple preserve exact native depth winner");
        }
    }
    std::cout<<"[PASS] Actual mixed native spatial PBR mask and Simple composition restores independent descriptor banks, retains full coverage and resolves cutouts/nearer objects through exact D32"<<std::endl;
}
static void parity(DeferredStock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    unsigned classicDifferences=0;
    for(bool rigged:{false,true}) {
        const auto scene=produce(device,queue,Material(rigged));
        for(bool classic:{false,true}) for(unsigned kind=0;kind<12;++kind) {
            Data data; data.volume=ordinary::scenario(kind); data.directional=kind==11;
            const auto packet=data.capture(); const auto lighting=parameters(classic);
            const auto reference=stock.draw(data,scene,lighting);
            const auto actual=draw(device,queue,scene,lighting,&packet);
            const auto label=std::string("stock spatial kind=")+std::to_string(kind)+" rigged="+std::to_string(rigged)+" classic="+std::to_string(classic);
            compare(actual,scene,lighting,reference,label.c_str());
            if(classic) for(unsigned index=0;index<extent*extent;++index) {
                const auto ambient=atmosphericAmbient(decodedNormal(scene,index),lighting);
                for(unsigned c=0;c<3;++c) require(std::fabs(reference.irradiance[index*4+c]-ambient[c])<.000001f,
                    "actual stock classic preserves opak atmospheric ambient while local radiance remains active");
            }
            if(classic&&kind==0) {
                const auto fallback=draw(device,queue,scene,lighting,nullptr);
                for(unsigned i=0;i<extent*extent;++i) for(unsigned c=0;c<3;++c)
                    classicDifferences+=std::fabs(actual[i][c]-fallback[i][c])>.005f;
            }
        }
    }
    require(classicDifferences>0,"actual opaque classic spatial radiance visibly differs from preserved old default-only probe bank");
    std::array<DeferredStock::Result,3> mipResults;
    for(unsigned i=0;i<3;++i) {
        Material material; material.fixture.material.roughnessFactor=1;
        for(std::size_t pixel=0;pixel<material.fixture.textures[2].mips[0].bytes.size()/4;++pixel)
            material.fixture.textures[2].mips[0].bytes[pixel*4+1]=static_cast<std::uint8_t>(i==0?0:(i==1?128:255));
        material.fixture.textures[2].revision=skyTextureContentRevision(material.fixture.textures[2]);
        auto scene=produce(device,queue,std::move(material)); Data data; data.directional=true;
        const auto packet=data.capture(); const auto lighting=parameters(); mipResults[i]=stock.draw(data,scene,lighting);
        require(scene.planes[1][8*extent+8][1]==(i==0?0.f:(i==1?128/255.f:1.f)),
            "real typed ORM roughness0/128-over255/1 survives material quantization before raw probe LOD");
        compare(draw(device,queue,scene,lighting,&packet),scene,lighting,mipResults[i],
            "actual typed roughness0/fractional/1 samples directional full radiance mip chain before BRDF roughness floor");
    }
    unsigned mipChanges=0;
    for(std::size_t i=0;i<mipResults[0].radiance.size();++i)
        mipChanges+=std::fabs(mipResults[0].radiance[i]-mipResults[1].radiance[i])>.01f&&
            std::fabs(mipResults[1].radiance[i]-mipResults[2].radiance[i])>.01f;
    require(mipChanges>0,"actual GL fractional radiance mip interpolation differs from both endpoint mips");
    Data empty; empty.volume.influences.resize(1); const auto packet=empty.capture();
    const auto scene=produce(device,queue,Material{}); const auto lighting=parameters(); const auto reference=stock.draw(empty,scene,lighting);
    compare(draw(device,queue,scene,lighting,&packet),scene,lighting,reference,"explicit zero-local bank binds the actual independently owned spatial default cube");
    const Data data; const auto full=data.capture();
    const auto all=stock.draw(data,scene,lighting),stopped=stock.draw(Data{ordinary::scenario(5)},scene,lighting),
        ordered=stock.draw(Data{ordinary::scenario(4)},scene,lighting);
    require(all.irradiance[(8*extent+8)*4+3]==3&&stopped.irradiance[(8*extent+8)*4+3]==2&&ordered.irradiance[(8*extent+8)*4+3]==5,
        "actual stock preserves zero-count allocated neighbor block outer-break and ordered duplicate selection plus one default");
    require(full.defaultRadiance().arrayCubes()==258&&full.ambient().irradiance().arrayCubes()==256,
        "all actual stock comparisons retain distinct real radiance/irradiance array capacities and sparse source IDs");
    std::cout<<"[PASS] Opaque spatial stockGL/unchanged scalar parity: static+weighted skin, modern+classic, original typed decode, sphere/default/box/group/order/bucket/scales/fade, directional raw roughness mips and empty locals; classic differences="<<classicDifferences<<std::endl;
}
static void preservation(DeferredStock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Data data; data.directional=true; data.volume.faceColor=true; data.volume.environment={{0,0,1,0,1,0,-1,0,0}};
    const auto packet=data.capture();
    for(bool rigged:{false,true}) {
        Material material(rigged,true);
        material.pbr.specularOcclusion=true;
        material.fixture.animation[3]=.5f; material.fixture.animation[7]=.25f;
        material.fixture.material.textureTransforms[1]={{-1,1,.4f,0,.3f,.1f,0,0}};
        material.fixture.material.textureTransforms[2]={{1,-1,-.3f,0,.2f,.4f,0,0}};
        const auto scene=produce(device,queue,std::move(material));
        unsigned covered=0,holes=0; for(float z:scene.depth) { covered+=z<1; holes+=z==1; }
        require(covered>0&&holes>0,"actual alpha-mask material creates both native D32 covered pixels and cutout holes");
        auto lighting=parameters(); auto reference=stock.draw(data,scene,lighting);
        const auto actual=draw(device,queue,scene,lighting,&packet);
        compare(actual,scene,lighting,reference,"SL animation/KHR signed UV transforms alter real base mask/mapped normal/roughness before stock spatial probes");
        const auto repeated=draw(device,queue,scene,lighting,&packet);
        require(actual==repeated,"owned animated/masked deferred generation and opaque spatial resources replay deterministically across separate passes");
        lighting.ssaoIrradianceScale=.6f; lighting.ssaoIrradianceMax=.15f;
        lighting.ssaoEffectValue=.8f; lighting.ssaoEffectSaturation=.4f;
        reference=stock.draw(data,scene,lighting);
        const auto occluded=draw(device,queue,scene,lighting,&packet,true,false,.01f,.65f);
        compare(occluded,scene,lighting,reference,"spatial irradiance/reflection precede existing SSAO/desaturation/interior/specular occlusion and sun shadow",.01f,.65f);
        require(occluded!=actual,"actual shadow/SSAO/specular-occlusion fixture has a discriminating terminal lighting effect");
        std::cout<<"[PASS] Actual "<<(rigged?"weighted":"static")<<" animated PBR mask spatial lighting: covered="<<covered<<" holes="<<holes<<std::endl;
    }
    const auto scene=produce(device,queue,Material{}); const auto lighting=parameters();
    const auto oldDefault=draw(device,queue,scene,lighting,nullptr),oldDefaultAgain=draw(device,queue,scene,lighting,nullptr);
    require(oldDefault==oldDefaultAgain,"null spatial opaque default-only lighting remains bit-identical across independent resource generations");
    compareDefault(oldDefault,scene,lighting,true);
    const auto disabled=draw(device,queue,scene,lighting,nullptr,false),disabledAgain=draw(device,queue,scene,lighting,nullptr,false);
    require(disabled==disabledAgain&&disabled!=oldDefault,"null spatial disabled-policy path remains deterministic and discriminates the old default bank");
    compareDefault(disabled,scene,lighting,false);
    const auto simple=produce(device,queue,Material{},true);
    const auto legacy=draw(device,queue,simple,lighting,nullptr,true,true),legacyAgain=draw(device,queue,simple,lighting,nullptr,true,true);
    require(legacy==legacyAgain,"null spatial legacy-material policy preserves deterministic actual non-PBR legacy lighting branch");
    const auto simpleOld=draw(device,queue,simple,lighting,nullptr),simpleSpatial=draw(device,queue,simple,lighting,&packet);
    require(simpleOld==simpleSpatial,"non-PBR pixels preserve exact old default/environment inputs while independent spatial banks differ in every channel");
    require(simple.native.coverage()==Opaque&&scene.native.coverage()==(Opaque|Pbr),"typed deferred layers retain separate non-PBR and PBR coverage");
    mixedLayers(device,queue);
    std::cout<<"[PASS] Null/default/disabled/legacy bit identity and actual Simple non-PBR pixels unchanged with deliberately different spatial default/environment descriptors"<<std::endl;
}
static void admission(ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    const auto scene=produce(device,queue,Material{}); const auto lighting=parameters(); Data data; const auto valid=data.capture();
    PbrProbeSnapshot stale; require(stale.capture(data.ambient(802),data.defaultRadiance(802),data.localRadiance(802),3)==PbrProbeCheck::Ready,
        "actual individually valid spatial packet from different opaque scene frame");
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"opaque spatial strict retry list");
    TerrainLightingDiagnosticFrame retry; std::string diagnostic; const auto first=info->GetNumStoredMessages();
    const auto rejected=[&](const TerrainPbrLightingSnapshot* pbr,const PbrProbeSnapshot* spatial,bool legacy=false) {
        require(record(retry,device,commands.list(),scene,lighting,pbr,spatial,&diagnostic,legacy)==E_INVALIDARG&&
            !retry.valid()&&!retry.color()&&!retry.spatialProbesEnabled()&&retry.spatialProbeLevel()==0&&retry.spatialProbeInfluenceCount()==0&&
            retry.spatialIrradianceCubeCount()==0&&retry.spatialLocalRadianceCubeCount()==0&&info->GetNumStoredMessages()==first,
            "invalid supplied opaque spatial packet/policy fails before resource attempt and publishes no successful telemetry");
    };
    rejected(&scene.pbr,&stale); require(diagnostic=="opaque-pbr-spatial-probe-packet-frame","strict stale opaque packet reason");
    PbrProbeSnapshot missing; rejected(&scene.pbr,&missing);
    auto disabled=scene.pbr; disabled.probesEnabled=false; rejected(&disabled,&valid);
    require(diagnostic=="opaque-pbr-spatial-probe-policy","supplied spatial packet cannot silently reenable disabled opaque probe policy");
    rejected(nullptr,&valid); rejected(&scene.pbr,&valid,true);
    const auto before=info->GetNumStoredMessages();
    require(SUCCEEDED(record(retry,device,commands.list(),scene,lighting,&scene.pbr,&valid,&diagnostic))&&retry.valid()&&retry.spatialProbesEnabled(),
        "same opaque pass accepts corrected packet/frame/policy after all previous preallocation failures");
    samplers.emplace_back(before,info->GetNumStoredMessages());
    CloudReadback read; require(SUCCEEDED(read.create(device,retry.color(),extent,extent))&&SUCCEEDED(read.record(commands.list(),retry.color()))&&
        SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"corrected opaque spatial retry retires on actual owner queue");
    (void)readImage(read);
    D3D12_COMMAND_QUEUE_DESC description{}; Com<ID3D12CommandQueue> foreignQueue;
    require(SUCCEEDED(foreign->CreateCommandQueue(&description,IID_PPV_ARGS(&foreignQueue))),"distinct foreign opaque spatial queue");
    CloudCommandContext other; require(SUCCEEDED(other.create(foreign,foreignQueue.Get()))&&SUCCEEDED(other.begin()),"distinct foreign opaque spatial command list");
    TerrainLightingDiagnosticFrame badDevice; const auto unmodified=info->GetNumStoredMessages();
    require(record(badDevice,device,other.list(),scene,lighting,&scene.pbr,&valid)==E_INVALIDARG&&!badDevice.valid()&&
        !badDevice.spatialProbesEnabled()&&info->GetNumStoredMessages()==unmodified,"opaque spatial list/device mismatch rejects before any allocation/copy");
    require(record(badDevice,foreign,other.list(),scene,lighting,&scene.pbr,&valid)==E_INVALIDARG&&!badDevice.valid(),
        "foreign device cannot consume native source material/depth resources from another canonical device");
    PbrProbeResources resources,empty; const auto packet=valid;
    require(SUCCEEDED(resources.create(device,packet))&&resources.ready(),"actual independently owned opaque spatial four-resource bank");
    require(resources.defaultRadiance()->GetDesc().DepthOrArraySize==6&&resources.localRadiance()->GetDesc().DepthOrArraySize==12&&
        resources.irradiance()->GetDesc().DepthOrArraySize==18&&resources.volume()&&
        resources.defaultRadianceSrv().ViewDimension==D3D12_SRV_DIMENSION_TEXTURECUBE&&
        resources.localRadianceSrv().TextureCubeArray.NumCubes==2&&resources.irradianceSrv().TextureCubeArray.NumCubes==3,
        "actual four descriptors retain separate default cube, compact sparse local bank, compact irradiance and raw volume");
    Data only; only.volume.influences.resize(1);
    require(SUCCEEDED(empty.create(device,only.capture()))&&empty.ready()&&empty.localRadianceEmpty()&&empty.localRadiance()==nullptr&&
        empty.localRadianceSrv().ViewDimension==D3D12_SRV_DIMENSION_TEXTURECUBEARRAY,
        "actual opaque default-only bank keeps typed null local descriptor without GPU fake-cube allocation");
    CloudCommandContext uploads; require(SUCCEEDED(uploads.create(device,queue))&&SUCCEEDED(uploads.begin()),"opaque spatial owned staging list");
    require(!resources.record(other.list())&&resources.record(uploads.list())&&!resources.record(uploads.list())&&empty.record(uploads.list()),
        "opaque spatial bank refuses foreign replay and duplicate copies while admitting one actual owner upload");
    require(SUCCEEDED(uploads.submit())&&SUCCEEDED(uploads.wait(30000)),"opaque full mip/default/local/irradiance/volume staging retires on owner fence");
    std::cout<<"[PASS] Opaque spatial strict stale/missing/policy/legacy beforeallocation rejection and corrected retry, foreign-list/source refusal, four descriptor/lifetime banks and allocation-free typed null locals"<<std::endl;
}
static void denseSafety(DeferredStock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto scene=produce(device,queue,Material{}); const auto lighting=parameters();
    Data defined; defined.volume.influences.resize(2); defined.volume.influences[1]=ordinary::sphere(3,1,0,100);
    const auto reference=stock.draw(defined,scene,lighting);
    for(bool neighbors:{false,true}) {
        auto dense=defined;
        if(neighbors) { dense.volume.influences[1].index[1]=0; dense.volume.influences[1].index[2]=64; dense.volume.influences[1].neighbors.assign(64,1); }
        else for(unsigned i=0;i<39;++i) dense.volume.influences.push_back(ordinary::sphere(3,1,0,100));
        const auto packet=dense.capture(); const auto first=draw(device,queue,scene,lighting,&packet),second=draw(device,queue,scene,lighting,&packet);
        require(first==second,"opaque source-undefined dense selection produces deterministic finite bounded native result");
        compare(first,scene,lighting,reference,"homogeneous defined-color reference validates separate safe32-local+conditional-default extension");
    }
    std::cout<<"[PASS] Opaque native-only dense bound32local+default33 and >32 outer scan; no stock GL parity claim at undefined array boundary"<<std::endl;
}
static void validateDebug() {
    unsigned knownSampler=0,inheritedProducerClear=0;
    for(UINT64 i=0;i<info->GetNumStoredMessages();++i) {
        SIZE_T size=0; require(SUCCEEDED(info->GetMessage(i,nullptr,&size)),"retained opaque spatial diagnostic size");
        std::vector<unsigned char> bytes(size); auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(info->GetMessage(i,message,&size)),"retained opaque spatial diagnostic text");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"opaque spatial D3D12 error/corruption"); }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING) continue;
        const auto inside=std::any_of(samplers.begin(),samplers.end(),[i](const auto& r){return i>=r.first&&i<r.second;});
        const auto producerClear=std::any_of(producerClears.begin(),producerClears.end(),[i](const auto& r){return i>=r.first&&i<r.second;});
        if(producerClear&&message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE&&
            std::strstr(message->pDescription,"The application did not pass any clear value to resource creation.")) ++inheritedProducerClear;
        else if(inside&&std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++knownSampler;
        else { std::cerr<<message->pDescription<<std::endl; require(false,"new or unclassified opaque spatial D3D12 warning"); }
    }
    require(info->GetNumMessagesDiscardedByMessageCountLimit()==0,"opaque spatial diagnostics never filtered or discarded");
    std::cout<<"[PASS] Opaque spatial full HDR images="<<images<<" defined stockGL/opaque scalar pairs="<<pairs
        <<" new warnings/errors/corruption/discarded=0; inherited scoped sampler="<<knownSampler<<" inheritedProducerClear="<<inheritedProducerClear<<std::endl;
}
}
int main(int argc,char** argv) {
    mesh_spatial_test::cpu();
    if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"opaque spatial suite accepts optional --cpu-only only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"opaque spatial actual D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"opaque spatial DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc{}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"opaque spatial adapter metadata");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"opaque spatial hardware D3D12 required"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages))&&SUCCEEDED(messages->SetMessageCountLimit(100000)),"opaque spatial bounded unfiltered info queue");
    mesh_spatial_test::info=messages.Get(); D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"opaque spatial actual direct queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign;
    require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"opaque spatial actual foreign device");
    spatial_alpha_test::gl_oracle::Context context; mesh_spatial_test::DeferredStock stock;
    mesh_spatial_test::parity(stock,device.Get(),queue.Get());
    mesh_spatial_test::preservation(stock,device.Get(),queue.Get());
    mesh_spatial_test::admission(device.Get(),foreign.Get(),queue.Get());
    mesh_spatial_test::denseSafety(stock,device.Get(),queue.Get());
    mesh_spatial_test::validateDebug(); return 0;
}
