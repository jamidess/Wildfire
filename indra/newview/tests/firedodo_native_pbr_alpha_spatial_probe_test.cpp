// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Spatial PBR ambient/reflection are observed from the complete unchanged
// stock reflectionProbeF. Frozen PBR scalar equations handle the terminal BRDF.
#pragma push_macro("main")
#undef main
#define main pbrSpatialUnusedOrdinaryMain
#include "firedodo_native_simple_alpha_spatial_irradiance_test.cpp"
#undef main
#pragma pop_macro("main")
// All production/SDK headers were included globally above. Keep the unguarded
// frozen legacy/PBR fixture definitions and their unused mains private.
namespace frozen_pbr {
#pragma push_macro("validation")
#pragma push_macro("animatedUvsAndNoCutoff")
#pragma push_macro("glareLightingAndOwnedPackets")
#pragma push_macro("riggedDepthAndClip")
#pragma push_macro("orderedFamilies")
#pragma push_macro("forwardFogOrder")
#define validation pbrSpatialUnusedLegacyValidation
#define animatedUvsAndNoCutoff pbrSpatialUnusedLegacyAnimatedUvs
#define glareLightingAndOwnedPackets pbrSpatialUnusedLegacyGlare
#define riggedDepthAndClip pbrSpatialUnusedLegacyRigged
#define orderedFamilies pbrSpatialUnusedLegacyOrdered
#define forwardFogOrder pbrSpatialUnusedLegacyFog
#pragma push_macro("main")
#undef main
#define main pbrSpatialUnusedPbrMain
#include "firedodo_native_pbr_alpha_test.cpp"
#undef main
#pragma pop_macro("main")
#pragma pop_macro("forwardFogOrder")
#pragma pop_macro("orderedFamilies")
#pragma pop_macro("riggedDepthAndClip")
#pragma pop_macro("glareLightingAndOwnedPackets")
#pragma pop_macro("animatedUvsAndNoCutoff")
#pragma pop_macro("validation")
}
#include "../firedodo_native_pbr_probe.h"
#include "../firedodo_native_pbr_probe_resources.h"
#include "../firedodo_pbr_probe_capture.h"

namespace pbr_spatial_test {
namespace scalar=frozen_pbr::pbr_alpha_test;
namespace ordinary=spatial_alpha_test;
using scalar::PFixture;
using V3=scalar::V3;
using UV=scalar::UV;
using Image=frozen_pbr::Image;
static ID3D12InfoQueue* info=nullptr;
static std::vector<std::pair<UINT64,UINT64>> clears,samplers;
static unsigned checks=0,images=0;
static void checkCpu(bool value,const char* label) { ++checks; require(value,label); }
static WaterProbeMip radianceMip(std::uint32_t cube,unsigned mip,bool directional) {
    WaterProbeMip result; result.width=result.height=(std::max)(1u,16u>>mip);
    result.rgba.resize(static_cast<std::size_t>(result.width)*result.height*24);
    const V3 color=cube==0?V3{{.1,.22,.35}}:(cube==3?V3{{.85,.27,.16}}:V3{{.18,.75,.4}});
    for(unsigned face=0;face<6;++face) for(unsigned p=0;p<result.width*result.height;++p) {
        const auto at=(face*result.width*result.height+p)*4;
        for(unsigned c=0;c<3;++c) result.rgba[at+c]=static_cast<float>(color[c]+.09*mip*(c+1)+(directional?.07*face*(c+1):0));
        result.rgba[at+3]=1;
    }
    return result;
}
struct Data {
    ordinary::Data volume;
    bool directional=false;
    float maxLod=3;
    AlphaProbeSnapshot ambient(Id frame=801,Id revision=1) const {
        WaterProbeVolumeSnapshot owned;
        require(owned.capture(frame,revision,89001,256,volume.influences,volume.buckets)==WaterProbeVolumeCheck::Ready,"PBR actual256-capacity irradiance volume ownership");
        std::vector<WaterProbeCubeElement> cubes;
        for(auto index:alphaProbeIrradianceCubeIndices(owned)) {
            WaterProbeCubeElement cube; cube.cubeIndex=index; cube.mips.push_back(ordinary::cube(index,volume.faceColor)); cubes.push_back(std::move(cube));
        }
        WaterIrradianceArraySnapshot irradiance;
        require(irradiance.capture(frame,revision,89002,256,std::move(cubes))==WaterIrradianceCheck::Ready,"PBR actual256-capacity irradiance array ownership");
        AlphaProbeSnapshot result;
        require(result.capture(frame,revision,3,std::move(owned),std::move(irradiance),volume.environment)==AlphaProbeCheck::Ready,"PBR inherited ordinary automatic selector and owned camera transform"); return result;
    }
    WaterProbeSnapshot defaultRadiance(Id frame=801,Id revision=1,Id resource=89003,std::uint32_t capacity=258) const {
        std::vector<WaterProbeMip> mips;
        for(unsigned mip=0;mip<5;++mip) mips.push_back(radianceMip(0,mip,directional));
        WaterProbeSnapshot result;
        require(result.capture(frame,revision,resource,capacity,std::move(mips))==WaterProbeCheck::Ready,"PBR actual default radiance full mip chain ownership"); return result;
    }
    WaterProbeArraySnapshot localRadiance(Id frame=801,Id revision=1,Id resource=89003,std::uint32_t capacity=258) const {
        std::vector<WaterProbeCubeElement> cubes;
        const auto indices=alphaProbeIrradianceCubeIndices(ambient().volume());
        for(std::size_t i=1;i<indices.size();++i) {
            WaterProbeCubeElement cube; cube.cubeIndex=indices[i];
            for(unsigned mip=0;mip<5;++mip) cube.mips.push_back(radianceMip(cube.cubeIndex,mip,directional));
            cubes.push_back(std::move(cube));
        }
        WaterProbeArraySnapshot result;
        const auto state=cubes.empty()?result.captureEmpty(frame,revision,resource,capacity):
            result.capture(frame,revision,resource,capacity,std::move(cubes));
        require(state==WaterProbeArrayCheck::Ready,"PBR referenced local full mip ownership or explicit default-only empty bank"); return result;
    }
    PbrProbeSnapshot capture() const {
        PbrProbeSnapshot result;
        require(result.capture(ambient(),defaultRadiance(),localRadiance(),maxLod)==PbrProbeCheck::Ready,"complete independently owned spatial PBR ambient/default/local packet"); return result;
    }
};
static void cpu() {
    const Data data; auto packet=data.capture();
    checkCpu(packet.ready()&&packet.validFor(801)&&!packet.validFor(802)&&packet.frame()==801&&packet.revision()==1&&
        packet.ambient().irradiance().arrayCubes()==256&&packet.defaultRadiance().arrayCubes()==258&&
        packet.localRadiance().arrayCubes()==258&&packet.localRadiance().cubes()[0].cubeIndex==3&&packet.localRadiance().cubes()[1].cubeIndex==9,
        "real irradiance256/radiance258 capacities and sparse0/3/9 identities retained without false equality gate");
    const auto stable=packet.defaultRadiance().contentHash(),localHash=packet.localRadiance().contentHash();
    auto owned=packet; packet.clear();
    checkCpu(!packet.ready()&&owned.ready()&&owned.defaultRadiance().contentHash()==stable&&owned.localRadiance().contentHash()==localHash,
        "all spatial PBR texels/mips/volume metadata survive independent caller destruction");
    for(unsigned kind=0;kind<15;++kind) {
        auto ambient=data.ambient(); auto global=data.defaultRadiance(); auto local=data.localRadiance(); float maxLod=3;
        if(kind==0) ambient.clear();
        else if(kind==1) global.clear();
        else if(kind==2) local.clear();
        else if(kind==3) global=data.defaultRadiance(802);
        else if(kind==4) local=data.localRadiance(801,2);
        else if(kind==5) local=data.localRadiance(801,1,89004);
        else if(kind==6) local=data.localRadiance(801,1,89003,257);
        else if(kind>=7&&kind<=11) {
            auto cubes=local.cubes();
            if(kind==7) cubes.pop_back();
            else if(kind==8) std::swap(cubes[0],cubes[1]);
            else if(kind==9) { auto extra=cubes[0]; extra.cubeIndex=11; cubes.push_back(extra); }
            else if(kind==10) for(auto& c:cubes) c.mips.pop_back();
            else for(auto& c:cubes) { for(unsigned i=0;i<c.mips.size();++i) c.mips[i]=radianceMip(c.cubeIndex,i+1,false); }
            require(local.capture(801,1,89003,258,std::move(cubes))==WaterProbeArrayCheck::Ready,"negative local identity/layout source remains individually valid");
        } else if(kind==12) maxLod=-1;
        else if(kind==13) maxLod=17;
        else maxLod=std::numeric_limits<float>::quiet_NaN();
        packet=owned;
        checkCpu(packet.capture(std::move(ambient),std::move(global),std::move(local),maxLod)!=PbrProbeCheck::Ready&&!packet.ready(),
            "invalid present spatial PBR frame/resource/capacity/reference/mip/LOD rejects atomically without a stale generation");
    }
    for(float maxLod:{0.f,3.f,16.f})
        checkCpu(packet.capture(data.ambient(),data.defaultRadiance(),data.localRadiance(),maxLod)==PbrProbeCheck::Ready,"raw zero/configured/max16 probe LOD retained without a BRDF roughness floor");
    Data only; only.volume.influences.resize(1); const auto defaultOnly=only.capture();
    checkCpu(defaultOnly.ready()&&defaultOnly.localRadiance().emptyValidated()&&defaultOnly.localRadiance().valueCount()==0,
        "default-only PBR volume admits explicit zero-local radiance ownership");
    std::uint64_t bytes=0;
    checkCpu(pbrLocalRadianceBudget(WaterProbeSnapshot::maxValues,8,bytes)==WaterProbeArrayCheck::Ready&&bytes==WaterProbeArraySnapshot::maxValues,
        "local radiance budget equality keeps unchanged64m-value bound");
    checkCpu(pbrLocalRadianceBudget(WaterProbeSnapshot::maxValues,9,bytes)==WaterProbeArrayCheck::Limit&&bytes>WaterProbeArraySnapshot::maxValues,
        "whole local bank over budget rejects before any GL readback rather than partial capture");
    checkCpu(pbrLocalRadianceBudget(1,(std::numeric_limits<std::size_t>::max)(),bytes)==WaterProbeArrayCheck::Limit&&bytes==0,
        "malformed SIZE_MAX local cube count cannot overflow preflight multiplication");
    for(std::uint64_t count:{0ull,WaterProbeSnapshot::maxValues+1})
        checkCpu(pbrLocalRadianceBudget(count,1,bytes)==WaterProbeArrayCheck::InvalidData&&bytes==0,"malformed default value count rejected without allocation");
    PbrProbeResources resources;
    checkCpu(resources.create(nullptr,owned)==E_INVALIDARG&&!resources.ready(),"spatial PBR resource admission requires a real device");
    std::cout<<"[PASS] Spatial PBR CPU strict ownership/capacity/mip/reference/budget checks="<<checks<<std::endl;
}
struct Geometry { scalar::V3 eye{},normal{{0,0,1}},tangent{{1,0,0}}; };
static Geometry geometry(const PFixture& input,unsigned x,unsigned y) {
    Geometry result;
    const auto& m=input.pose.modelViewProjection; const auto& v=input.pose.modelView;
    const double ndcX=2.*(x+.5)/extent-1,ndcY=1-2.*(y+.5)/extent;
    if(input.skinned) {
        std::array<double,12> joint{}; double total=0;
        for(float w:input.vertices[0].weights) total+=w-std::floor(w);
        for(float w:input.vertices[0].weights) {
            const double amount=(w-std::floor(w))/total; if(amount==0) continue;
            const auto index=static_cast<std::size_t>(std::floor(w));
            for(unsigned c=0;c<12;++c) joint[c]+=amount*input.pose.skin.joints[index][c];
        }
        const double z=joint[10]*input.vertices[0].position[2]+joint[11];
        result.eye={{(ndcX-m[3])/m[0],(ndcY-m[7])/m[5],v[10]*z+v[11]}};
        V3 normal{},tangent{};
        for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) {
            normal[r]+=joint[r*4+c]*input.vertices[0].normal[c]; tangent[r]+=joint[r*4+c]*input.vertices[0].tangent[c];
        }
        result.normal={}; result.tangent={};
        for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) {
            result.normal[r]+=v[r*4+c]*normal[c]; result.tangent[r]+=v[r*4+c]*tangent[c];
        }
    } else {
        const V3 p{{(ndcX-m[3])/m[0],(ndcY-m[7])/m[5],input.vertices[0].position[2]}};
        for(unsigned r=0;r<3;++r) {
            result.eye[r]=v[r*4+3]; result.normal[r]=result.tangent[r]=0;
            for(unsigned c=0;c<3;++c) {
                result.eye[r]+=v[r*4+c]*p[c]; result.normal[r]+=input.pose.normalTransform[r*4+c]*input.vertices[0].normal[c];
                result.tangent[r]+=input.pose.normalTransform[r*4+c]*input.vertices[0].tangent[c];
            }
        }
    }
    return result;
}
struct Surface { V3 normal{}; double roughness=0; };
static Surface surface(const PFixture& input,const Geometry& g,bool front=true) {
    const UV uv{{input.vertices[0].uv[0],input.vertices[0].uv[1]}};
    const auto sampled=[&](unsigned role) {
        const auto raw=scalar::tap(input.textures[role],scalar::transformed(uv,input.material.textureTransforms[role],input.animation));
        V4 out{}; for(unsigned c=0;c<4;++c) { const auto sw=input.material.textureSwizzles[role][c]; out[c]=sw==0?0:(sw==1?1:raw[sw-6403]); } return out;
    };
    const auto n=scalar::unit(g.normal); const auto frame=scalar::transformedTangent(g.tangent,n,input.vertices[0].tangent[3],input.material.textureTransforms[1],input.animation);
    const V3 tangent{{frame[0],frame[1],frame[2]}}; const auto binormal=scalar::scale(scalar::cross(n,tangent),frame[3]);
    const auto tap=sampled(1),orm=sampled(2); Surface result;
    result.normal=scalar::unit(scalar::add(scalar::add(scalar::scale(tangent,tap[0]*2-1),scalar::scale(binormal,tap[1]*2-1)),scalar::scale(n,tap[2]*2-1)));
    if(!front) result.normal=scalar::scale(result.normal,-1);
    result.roughness=orm[1]*input.material.roughnessFactor; return result;
}
static PFixture fixture(bool skinned=false) {
    PFixture result; if(!skinned) return result;
    result.skinned=true;
    result.pose.skin.joints={{{.8f,0,0,.1f,0,1.1f,0,-.2f,0,0,1.3f,.15f}},{{1.2f,0,0,-.1f,0,.9f,0,.2f,0,0,.7f,.25f}}};
    result.pose.modelView[3]=.07f; result.pose.modelView[7]=-.09f;
    result.pose.modelViewProjection[0]=1/1.1f; result.pose.modelViewProjection[3]=-.02f/1.1f;
    result.pose.modelViewProjection[5]=1/.95f; result.pose.modelViewProjection[7]=-.01f/.95f;
    result.pose.modelViewProjection[11]=1.35f;
    for(auto& vertex:result.vertices) vertex.normal={{.6f,0,.8f}};
    return result;
}
struct Stock:ordinary::gl_oracle::Stock {
    GLuint reflectionTarget=0;
    PFNGLDRAWBUFFERSPROC drawBuffers=ordinary::gl_oracle::entry<PFNGLDRAWBUFFERSPROC>("glDrawBuffers");
    PFNGLUNIFORM1FPROC uniformFloat=ordinary::gl_oracle::entry<PFNGLUNIFORM1FPROC>("glUniform1f");
    Stock() {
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
            "vec3 irr=ambient;vec3 rad=vec3(0);sampleReflectionProbes(irr,rad,vec2(0),pos,surface.xyz,1.-surface.w,true,ambient);"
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
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glGenTextures(1,&reflectionTarget); glBindTexture(GL_TEXTURE_2D,reflectionTarget);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,extent,extent,0,GL_RGBA,GL_FLOAT,nullptr);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT1,GL_TEXTURE_2D,reflectionTarget,0);
        const GLenum attachments[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1}; drawBuffers(2,attachments);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE&&glGetError()==GL_NO_ERROR,
            "actual PBR stock irradiance/radiance two-target float framebuffer");
    }
    struct Result { std::vector<float> irradiance,radiance; };
    Result draw(const Data& data,const PFixture& input,const TerrainLightingParameters& lighting,
        const AlphaBlendAtmosphereParameters* fog=nullptr,bool front=true) {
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
            const auto g=geometry(input,x,y); const auto s=surface(input,g,front); const auto atmosphere=scalar::atmosphere(g.eye,s.normal,lighting,fog);
            const unsigned at=((extent-1-y)*extent+x)*4;
            for(unsigned c=0;c<3;++c) {
                planes[0][at+c]=static_cast<float>(g.eye[c]); planes[1][at+c]=static_cast<float>(s.normal[c]); planes[2][at+c]=static_cast<float>(atmosphere.ambient[c]);
            }
            planes[1][at+3]=static_cast<float>(s.roughness);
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
    ~Stock() { glDeleteTextures(1,&reflectionTarget); }
};
static TerrainPbrLightingSnapshot terminalProbe(const Stock::Result& stock,unsigned at) {
    auto result=scalar::pLighting(); result.maxProbeLod=0; result.radianceScale=result.irradianceScale=1;
    for(unsigned role=0;role<2;++role) {
        WaterProbeMip mip; mip.width=mip.height=1; mip.rgba.resize(24);
        const auto& pixels=role==0?stock.radiance:stock.irradiance;
        for(unsigned face=0;face<6;++face) { for(unsigned c=0;c<3;++c) mip.rgba[face*4+c]=pixels[at+c]; mip.rgba[face*4+3]=1; }
        auto& target=role==0?result.radiance:result.irradiance;
        require(target.capture(801,1,89100+role,1,{mip})==WaterProbeCheck::Ready,"independently observed stock PBR inputs passed as constant scale-one scalar-oracle cubes");
    }
    return result;
}
static V4 expected(const PFixture& input,const TerrainLightingParameters& lighting,const Stock::Result& stock,unsigned x,unsigned y,
    const AlphaBlendAtmosphereParameters* fog=nullptr,bool front=true) {
    const auto g=geometry(input,x,y); const auto probe=terminalProbe(stock,(y*extent+x)*4);
    return scalar::oracle(input,g.eye,{{input.vertices[0].uv[0],input.vertices[0].uv[1]}},g.normal,g.tangent,front,lighting,probe,nullptr,fog,input.vertices[0].tangent[3]);
}
static Image draw(ID3D12Device* device,ID3D12CommandQueue* queue,PFixture input,const TerrainLightingParameters& lighting,
    const TerrainPbrLightingSnapshot& pbr,const PbrProbeSnapshot* spatial,const AlphaBlendAtmosphereParameters* fog=nullptr,
    V4 background={{0,0,0,0}},bool occluder=false) {
    auto mesh=scalar::pSnapshot({input}); auto camera=scalar::pView({input}); auto owned=pbr;
    auto spatialOwned=spatial?*spatial:PbrProbeSnapshot{}; auto atmosphere=fog?*fog:AlphaBlendAtmosphereParameters{};
    PbrAlphaSceneRecorder recorder; std::string diagnostic; const auto before=info->GetNumStoredMessages();
    const auto hr=recorder.create(device,mesh,camera,lighting,&diagnostic,fog?&atmosphere:nullptr,&owned,nullptr,nullptr,spatial?&spatialOwned:nullptr);
    samplers.emplace_back(before,info->GetNumStoredMessages());
    if(FAILED(hr)) std::cerr<<"PBR spatial create0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&recorder.ready()&&!recorder.recorded(),"actual owned spatial PBR recorder creation");
    require(recorder.spatialReflectionDrawCount()==(spatial?1u:0u)&&recorder.riggedSpatialReflectionDrawCount()==(spatial&&input.skinned?1u:0u),
        "spatial PBR telemetry represents both modern/classic and actual static/rigged consumers");
    mesh={}; camera={}; owned={}; spatialOwned.clear(); atmosphere={}; input={};
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"spatial PBR caller command generation");
    const auto clearStart=info->GetNumStoredMessages(); target.clear(commands.list(),background,occluder); clears.emplace_back(clearStart,info->GetNumStoredMessages());
    require(FAILED(recorder.recordRange(commands.list(),target.color.Get(),target.depth.Get(),extent,extent,0,0))&&!recorder.recorded(),"invalid empty PBR range cannot consume spatial upload generation");
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent))&&recorder.recorded(),"actual PBR spatial native replay after every original cube/mip/volume/mesh/skin owner retires");
    require(FAILED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"spatial PBR immutable generation refuses duplicate replay");
    ++images; return frozen_pbr::readback(device,target,commands);
}
static void check(const Image& image,const PFixture& input,const TerrainLightingParameters& lighting,const Stock::Result& stock,
    const char* label,const AlphaBlendAtmosphereParameters* fog=nullptr,V4 background={{0,0,0,0}},bool front=true,bool occluder=false) {
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        auto value=expected(input,lighting,stock,x,y,fog,front);
        if(input.state.blendEnabled) value=particle_alpha_test::blend(value,background,input.state);
        if(occluder&&x<extent/2) value=background;
        // Same untouched absolute .004 bound used by the frozen PBR alpha
        // scalar suite. New cube selection/LOD cases do not get a looser bound.
        scalar::checkPixel(image,value,label,x,y,.004f);
        frozen_pbr::close(image.depth[y*extent+x],occluder&&x<extent/2?.2f:(input.state.depthWrite?.5f:1.f),"spatial PBR preserves native depth policy and opaque occlusion",.000001f);
    }
}
static void parity(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    auto lighting=frozen_pbr::directLighting(); lighting.preExposure=1.4f;
    const auto pbr=scalar::pLighting(); unsigned cases=0,classicChanges=0;
    for(bool skinned:{false,true}) for(bool classic:{false,true}) for(unsigned kind=0;kind<12;++kind) {
        Data data; data.volume=ordinary::scenario(kind); data.directional=kind==11;
        auto input=fixture(skinned); lighting.classicMode=classic?1.f:0.f;
        const auto packet=data.capture(); const auto reference=stock.draw(data,input,lighting);
        const auto actual=draw(device,queue,input,lighting,pbr,&packet);
        check(actual,input,lighting,reference,"complete unchanged stock spatial reflection/irradiance plus untouched PBR BRDF/normal/sun/emissive oracle"); ++cases;
        if(classic&&kind==0) {
            const auto absent=draw(device,queue,input,lighting,pbr,nullptr);
            for(unsigned n=0;n<extent*extent;++n) for(unsigned c=0;c<3;++c) classicChanges+=std::abs(actual.pixels[n][c]-absent.pixels[n][c])>.008f;
            for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
                const auto g=geometry(input,x,y); const auto s=surface(input,g); const auto atmosphere=scalar::atmosphere(g.eye,s.normal,lighting,nullptr);
                for(unsigned c=0;c<3;++c) frozen_pbr::close(reference.irradiance[(y*extent+x)*4+c],static_cast<float>(atmosphere.ambient[c]),"classic stock skips spatial irradiance while keeping local radiance",.000001f);
            }
        }
    }
    require(classicChanges>0,"classic spatial reflection differs visibly from default-only radiance");
    lighting.classicMode=0; Data mipData; mipData.directional=true; auto input=fixture();
    input.material.roughnessFactor=1;
    std::array<Stock::Result,3> mips;
    for(unsigned i=0;i<3;++i) {
        input.textures[2]=frozen_pbr::texture(89120,{{.7f,i*.5f,.4f,1}});
        const auto packet=mipData.capture(); mips[i]=stock.draw(mipData,input,lighting);
        check(draw(device,queue,input,lighting,pbr,&packet),input,lighting,mips[i],"raw roughness0/.5/1 samples directional multi-mip cube at0/1.5/3 before BRDF roughness floor"); ++cases;
    }
    unsigned changed=0;
    for(std::size_t i=0;i<mips[0].radiance.size();++i) changed+=std::abs(mips[0].radiance[i]-mips[1].radiance[i])>.01f&&std::abs(mips[1].radiance[i]-mips[2].radiance[i])>.01f;
    require(changed>0,"fractional radiance mip interpolation is discriminating independently of BRDF");
    Data defaultOnly; defaultOnly.volume.influences.resize(1); const auto packet=defaultOnly.capture();
    input=fixture(); const auto reference=stock.draw(defaultOnly,input,lighting);
    check(draw(device,queue,input,lighting,pbr,&packet),input,lighting,reference,"actual default-only cube plus explicitly empty local bank yields stock reflection without fake radiance"); ++cases;
    std::cout<<"[PASS] Spatial PBR defined stock GL/untouched scalar pairs="<<cases<<": sphere/default/box/group/neighbors/buckets/scales/fade/env, static+weighted rigged, classic+modern, full directional mip LOD0/1.5/3; classic differences="<<classicChanges<<std::endl;
}
static void preservation(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Data data; data.directional=true; data.volume.faceColor=true; data.volume.environment={{0,0,1,0,1,0,-1,0,0}};
    const auto packet=data.capture(); const auto pbr=scalar::pLighting(); auto lighting=frozen_pbr::directLighting(); lighting.preExposure=1.5f;
    auto input=fixture(true);
    input.textures[0]=frozen_pbr::texture(89130,{{.8f,.2f,.4f,.2f},{.2f,.7f,.5f,.7f},{.3f,.4f,.9f,.4f},{.9f,.2f,.6f,.9f}},2,2);
    input.textures[1]=frozen_pbr::texture(89131,{{.5f,.5f,1,1},{.7f,.4f,.9f,1},{.35f,.6f,.95f,1},{.6f,.7f,.8f,1}},2,2);
    input.textures[2]=frozen_pbr::texture(89132,{{.7f,.2f,.4f,1},{.5f,.5f,.6f,1},{.8f,.9f,.3f,1},{.6f,.7f,.8f,1}},2,2);
    input.animation[3]=.5f; input.animation[7]=.5f;
    input.material.textureTransforms[1]={{-1,1,.4f,0,.3f,.1f,0,0}};
    input.material.textureTransforms[2]={{1,-1,-.3f,0,.2f,.4f,0,0}};
    input.hasLights=true; input.lights.position[1]={{0,0,0,1}}; input.lights.direction[1]={{0,0,-1,0}};
    input.lights.attenuation[1][2]=1; input.lights.deferredAttenuation[1]={{4,.7f}}; input.lights.diffuse[1]={{.3f,.7f,.5f,0}};
    for(bool front:{false,true}) {
        input.indices=front?std::array<std::uint32_t,6>{{0,2,1,2,3,1}}:std::array<std::uint32_t,6>{{0,1,2,2,1,3}};
        const auto reference=stock.draw(data,input,lighting,nullptr,front);
        check(draw(device,queue,input,lighting,pbr,&packet),input,lighting,reference,"animated base/normal/ORM UVs and signed KHR/SL tangent transform precede spatial reflection with true double-sided mapped normal",nullptr,{{0,0,0,0}},front);
    }
    input.indices={{0,2,1,2,3,1}}; input.state.blendEnabled=true; input.state.depthWrite=false;
    const V4 background{{.1f,.2f,.3f,.8f}};
    auto reference=stock.draw(data,input,lighting);
    check(draw(device,queue,input,lighting,pbr,&packet,nullptr,background),input,lighting,reference,"spatial PBR preserves sampled-alpha/tint/separate blend and authored depth",nullptr,background);
    input.state.blendEnabled=false; input.state.waterPlane={{0,0,1,0}}; input.state.waterSign=-1;
    AlphaBlendAtmosphereParameters fog; fog.waterFogColor={{.2f,.4f,.6f,1}}; fog.waterFogDensity=12; fog.waterFogKS=.6f;
    reference=stock.draw(data,input,lighting,&fog);
    check(draw(device,queue,input,lighting,pbr,&packet,&fog),input,lighting,reference,"spatial PBR irradiance/reflection/BRDF/local sum precedes underwater fog",&fog);
    input.state.waterPlane={{0,0,1,2}}; input.state.waterSign=1;
    fog.blueHorizon={{.3f,.5f,.7f}}; fog.hazeHorizon=.2f; fog.distanceMultiplier=3; fog.skyHdrScale=1.3f;
    lighting.blueDensity={{.05f,.09f,.02f}}; lighting.hazeDensity=.03f; lighting.densityMultiplier=.4f;
    reference=stock.draw(data,input,lighting,&fog);
    check(draw(device,queue,input,lighting,pbr,&packet,&fog),input,lighting,reference,"spatial PBR full terminal color precedes atmospheric fog and exposure",&fog);
    input=fixture(); lighting=frozen_pbr::directLighting(); reference=stock.draw(data,input,lighting);
    check(draw(device,queue,input,lighting,pbr,&packet,nullptr,{{0,0,0,0}},true),input,lighting,reference,"opaque native D32 still hides spatial PBR alpha",nullptr,{{0,0,0,0}},true,true);
    std::cout<<"[PASS] Spatial PBR preserves animated base/normal/roughness, KHR tangent/double-sided skin, local light, alpha/depth, underwater/atmosphere fog and exposure order"<<std::endl;
}
static void admission(ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    Data data; const auto valid=data.capture(); auto input=fixture(); const auto mesh=scalar::pSnapshot({input}); const auto camera=scalar::pView({input});
    auto pbr=scalar::pLighting(); auto lighting=frozen_pbr::directLighting();
    PbrProbeSnapshot stale;
    require(stale.capture(data.ambient(802),data.defaultRadiance(802),data.localRadiance(802),3)==PbrProbeCheck::Ready,"strict individually valid stale PBR spatial generation");
    PbrAlphaSceneRecorder retry; std::string diagnostic; const auto first=info->GetNumStoredMessages();
    require(FAILED(retry.create(device,mesh,camera,lighting,&diagnostic,nullptr,&pbr,nullptr,nullptr,&stale))&&!retry.ready()&&
        info->GetNumStoredMessages()==first,"stale spatial PBR rejects atomically before any resource attempt");
    auto disabled=pbr; disabled.probesEnabled=false;
    require(FAILED(retry.create(device,mesh,camera,lighting,&diagnostic,nullptr,&disabled,nullptr,nullptr,&valid))&&!retry.ready()&&
        diagnostic=="pbr-spatial-probes-disabled"&&info->GetNumStoredMessages()==first,"supplied spatial PBR cannot silently reenable disabled probe policy");
    const auto before=info->GetNumStoredMessages();
    require(SUCCEEDED(retry.create(device,mesh,camera,lighting,&diagnostic,nullptr,&pbr,nullptr,nullptr,&valid))&&retry.ready(),"same material recorder admits corrected frame/enabled policy after both invalid attempts");
    samplers.emplace_back(before,info->GetNumStoredMessages());
    frozen_pbr::Target local,wrong; local.create(device); wrong.create(foreign);
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"PBR strict admission local list");
    const auto clear=info->GetNumStoredMessages(); local.clear(commands.list(),{{0,0,0,0}},false); clears.emplace_back(clear,info->GetNumStoredMessages());
    require(FAILED(retry.record(commands.list(),wrong.color.Get(),local.depth.Get(),extent,extent))&&!retry.recorded()&&
        FAILED(retry.record(commands.list(),local.color.Get(),wrong.depth.Get(),extent,extent))&&!retry.recorded(),"foreign material destination cannot mutate spatial upload generation");
    require(SUCCEEDED(retry.record(commands.list(),local.color.Get(),local.depth.Get(),extent,extent))&&
        SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"same-owner/same-device corrected spatial PBR retry retires normally");
    PbrProbeResources resources;
    require(SUCCEEDED(resources.create(device,valid))&&resources.ready()&&!resources.localRadianceEmpty()&&
        resources.defaultRadiance()->GetDesc().DepthOrArraySize==6&&resources.defaultRadiance()->GetDesc().MipLevels==5&&
        resources.localRadiance()->GetDesc().DepthOrArraySize==12&&resources.localRadiance()->GetDesc().MipLevels==5&&
        resources.irradiance()->GetDesc().DepthOrArraySize==18,"spatial PBR actual default6/local12/irradiance18 layers and full radiance mip chains");
    Data defaultData; defaultData.volume.influences.resize(1); PbrProbeResources empty;
    require(SUCCEEDED(empty.create(device,defaultData.capture()))&&empty.ready()&&empty.localRadianceEmpty()&&
        empty.localRadiance()==nullptr&&empty.localRadianceSrv().ViewDimension==D3D12_SRV_DIMENSION_TEXTURECUBEARRAY,
        "default-only spatial PBR keeps typed NULL local bank without allocation or fake radiance");
    D3D12_COMMAND_QUEUE_DESC queueDesc{}; Com<ID3D12CommandQueue> foreignQueue;
    require(SUCCEEDED(foreign->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&foreignQueue))),"actual foreign queue for pre-copy device refusal");
    CloudCommandContext foreignCommands,uploads;
    require(SUCCEEDED(foreignCommands.create(foreign,foreignQueue.Get()))&&SUCCEEDED(foreignCommands.begin())&&
        SUCCEEDED(uploads.create(device,queue))&&SUCCEEDED(uploads.begin()),"isolated spatial PBR upload identity controls");
    require(!resources.record(foreignCommands.list())&&resources.record(uploads.list())&&!resources.record(uploads.list())&&
        empty.record(uploads.list()),"spatial default/local/irradiance upload bank refuses foreign list and duplicates, then records once on actual owner list");
    require(SUCCEEDED(uploads.submit())&&SUCCEEDED(uploads.wait(30000)),"retire all owned PBR probe staging uploads through actual native fence");
    const auto noProbe=draw(device,queue,input,lighting,disabled,nullptr);
    const auto expectedNoProbe=scalar::oracle(input,scalar::eye(),{{.1,.1}},{{0,0,1}},{{1,0,0}},true,lighting,disabled);
    scalar::checkPixel(noProbe,expectedNoProbe,"null spatial plus disabled probe policy retains existing atmosphere-only material path");
    std::cout<<"[PASS] Spatial PBR strict stale/policy before-resource rejection, corrected owner retry, foreign-device pre-copy/record refusal; true default/local/irradiance layer counts, typed NULL and staged ownership"<<std::endl;
}
static void ordered(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Data data; const auto packet=data.capture(); const auto probe=scalar::pLighting(); const auto lighting=frozen_pbr::directLighting();
    auto pbrFixture=fixture(); pbrFixture.state.blendEnabled=true; pbrFixture.state.depthWrite=false;
    const auto reference=stock.draw(data,pbrFixture,lighting);
    auto pbr=std::make_unique<PbrAlphaSceneRecorder>(); const auto first=info->GetNumStoredMessages();
    require(SUCCEEDED(pbr->create(device,scalar::pSnapshot({pbrFixture}),scalar::pView({pbrFixture}),lighting,nullptr,nullptr,&probe,nullptr,nullptr,&packet)),"sorted PBR bank owns its spatial irradiance/radiance maps");
    samplers.emplace_back(first,info->GetNumStoredMessages());
    frozen_pbr::Fixture legacyFixture; legacyFixture.state.blendEnabled=true; legacyFixture.state.depthWrite=false;
    auto legacy=std::make_unique<LegacyAlphaSceneRecorder>(); const auto legacyFirst=info->GetNumStoredMessages();
    require(SUCCEEDED(legacy->create(device,frozen_pbr::snapshot({legacyFixture}),frozen_pbr::view({legacyFixture}),lighting)),"unchanged legacy bank in spatial PBR sorted tape");
    samplers.emplace_back(legacyFirst,info->GetNumStoredMessages());
    std::array<GrassVertex,4> vertices{};
    for(unsigned i=0;i<4;++i) { vertices[i].position=legacyFixture.vertices[i].position; vertices[i].normal={{0,0,1}}; vertices[i].uv={{.1f,.1f}}; vertices[i].color={{255,255,255,128}}; }
    auto image=frozen_pbr::texture(89200,{{.1f,.7f,.3f,.4f}}); std::array<AlphaBlendDrawSource,2> sources{};
    for(unsigned i=0;i<2;++i) {
        auto& s=sources[i]; s.geometry.resource=89201+i; s.geometry.revision=1; s.geometry.vertices=vertices.data(); s.geometry.vertexCount=4;
        s.geometry.indices=legacyFixture.indices.data(); s.geometry.indexCount=6; s.geometry.texture=&image;
        s.state.fullbright=true; s.state.cullMode=AlphaBlendCullMode::None;
    }
    AlphaBlendSnapshot simplePacket; require(simplePacket.capture({801,1,89203,1},sources.data(),2)==GrassCheck::Ready,"sorted actual Simple geometry/material bank");
    GrassFrameView view; view.width=view.height=extent; view.matrices={frozen_pbr::matrices(),frozen_pbr::matrices()};
    auto simple=std::make_unique<AlphaBlendSceneRecorder>(); const auto simpleFirst=info->GetNumStoredMessages();
    require(SUCCEEDED(simple->create(device,simplePacket,view,lighting)),"sorted actual Simple source before and after spatial PBR family");
    samplers.emplace_back(simpleFirst,info->GetNumStoredMessages());
    OrderedAlphaSceneRecording sorted;
    require(sorted.append(std::move(simple),std::move(legacy),{{AlphaShaderFamily::Simple,0,1},{AlphaShaderFamily::LegacyMaterial,0,1},
        {AlphaShaderFamily::PbrMaterial,0,1},{AlphaShaderFamily::Simple,1,1}},std::move(pbr)),"Simple-Legacy-SpatialPBR-Simple original ordered family stream");
    simplePacket={}; view={}; image={}; sources={}; vertices={}; legacyFixture={};
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"sorted spatial PBR caller list");
    const V4 background{{.1f,.2f,.3f,.8f}}; const auto clear=info->GetNumStoredMessages(); target.clear(commands.list(),background,false); clears.emplace_back(clear,info->GetNumStoredMessages());
    require(SUCCEEDED(sorted.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"mixed families restore independent SRV/root/constant banks around spatial PBR draws");
    const auto result=frozen_pbr::readback(device,target,commands); ++images;
    const auto over=[](V4 source,V4 destination) { for(unsigned c=0;c<3;++c) source[c]=source[c]*source[3]+destination[c]*(1-source[3]); source[3]=destination[3]*(1-source[3]); return source; };
    const V4 simpleColor{{frozen_pbr::linear(.1f),frozen_pbr::linear(.7f),frozen_pbr::linear(.3f),.4f*128/255.f}};
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        auto color=over(simpleColor,background); color=over({{frozen_pbr::linear(.8f),frozen_pbr::linear(.4f),frozen_pbr::linear(.2f),.5f}},color);
        color=over(expected(pbrFixture,lighting,reference,x,y),color); color=over(simpleColor,color);
        scalar::checkPixel(result,color,"full-image unchanged scalar sorted-family blend with independently linked spatial PBR reflection",x,y);
    }
    std::cout<<"[PASS] Actual Simple-Legacy-SpatialPBR-Simple owned ordered tape restores independent resource banks and preserves sorted alpha"<<std::endl;
}
static void denseSafety(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Data defined; defined.volume.influences.resize(2); defined.volume.influences[1]=ordinary::sphere(3,1,0,100);
    const auto input=fixture(); const auto lighting=frozen_pbr::directLighting(); const auto pbr=scalar::pLighting();
    const auto reference=stock.draw(defined,input,lighting);
    for(bool neighbor:{false,true}) {
        Data dense=defined;
        if(neighbor) { dense.volume.influences[1].index[1]=0; dense.volume.influences[1].index[2]=64; dense.volume.influences[1].neighbors.assign(64,1); }
        else for(unsigned i=0;i<39;++i) dense.volume.influences.push_back(ordinary::sphere(3,1,0,100));
        const auto packet=dense.capture(); const auto first=draw(device,queue,input,lighting,pbr,&packet),second=draw(device,queue,input,lighting,pbr,&packet);
        require(first.pixels==second.pixels&&first.depth==second.depth,"spatial PBR dense source-undefined selection has deterministic safe bounded output");
        check(first,input,lighting,reference,"homogeneous safe32local+conditionaldefault extension remains finite and agrees with separate defined-color reference");
    }
    std::cout<<"[PASS] Spatial PBR native-only dense structural bounds:32locals+default33 and >32 scan; no GL parity claim for stock undefined array overflow"<<std::endl;
}
static void validateDebug() {
    unsigned knownClear=0,knownSampler=0;
    for(UINT64 i=0;i<info->GetNumStoredMessages();++i) {
        SIZE_T size=0; require(SUCCEEDED(info->GetMessage(i,nullptr,&size)),"PBR spatial retained diagnostic size");
        std::vector<unsigned char> bytes(size); auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(info->GetMessage(i,message,&size)),"PBR spatial retained diagnostic text");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"PBR spatial D3D12 error/corruption"); }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING) continue;
        const auto inside=[&](const auto& ranges) { return std::any_of(ranges.begin(),ranges.end(),[i](const auto& r){return i>=r.first&&i<r.second;}); };
        if(inside(clears)&&(message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++knownClear;
        else if(inside(samplers)&&std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++knownSampler;
        else { std::cerr<<message->pDescription<<std::endl; require(false,"new/unclassified PBR spatial D3D12 warning"); }
    }
    require(info->GetNumMessagesDiscardedByMessageCountLimit()==0,"PBR spatial diagnostics never blanket-filtered or discarded");
    std::cout<<"[PASS] Spatial PBR D3D12 debug images="<<images<<" new warnings/errors/corruption/discarded=0; inherited bounded clear="<<knownClear<<" sampler="<<knownSampler<<std::endl;
}
}
int main(int argc,char** argv) {
    pbr_spatial_test::cpu();
    if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"PBR spatial suite accepts optional --cpu-only only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"actual PBR spatial D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"PBR spatial DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc{}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"PBR spatial actual adapter metadata");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"PBR spatial hardware D3D12 required"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages))&&SUCCEEDED(messages->SetMessageCountLimit(100000)),"PBR spatial bounded unfiltered info queue");
    pbr_spatial_test::info=messages.Get(); D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"PBR spatial actual direct queue");
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign;
    require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"actual foreign PBR spatial device");
    spatial_alpha_test::gl_oracle::Context context; pbr_spatial_test::Stock stock;
    pbr_spatial_test::admission(device.Get(),foreign.Get(),queue.Get());
    pbr_spatial_test::parity(stock,device.Get(),queue.Get());
    pbr_spatial_test::preservation(stock,device.Get(),queue.Get());
    pbr_spatial_test::ordered(stock,device.Get(),queue.Get());
    pbr_spatial_test::denseSafety(stock,device.Get(),queue.Get());
    pbr_spatial_test::validateDebug(); return 0;
}
