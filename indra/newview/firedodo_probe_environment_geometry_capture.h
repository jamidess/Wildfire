// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual completed source-eye Linden grass/tree draws, wholly separate from
// main-view diagnostic owners and rendered scene/probe images.
#pragma once
#include "firedodo_native_reflection_probe_viewer_capture.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_gl_probe_environment_raster.h"
#include "llface.h"
#include "llviewerregion.h"
#include "llframetimer.h"
#include "llviewershadermgr.h"
#include "llspatialpartition.h"
#include "lldrawable.h"
#include "pipeline.h"
#include "llrender.h"
#include <cstring>

extern bool gCubeSnapshot;
namespace firedodo_probe_environment_capture
{
using namespace firedodo_native;
inline bool active()
{
    auto& sink=probePbrViewerCapture();auto& actor=localProbeEnvironmentCapture();
    return gCubeSnapshot && !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender && sink.active() &&
        sink.capturesEnvironment() && actor.localMode && actor.active() &&
        actor.matchesFrame(static_cast<Id>(LLFrameTimer::getFrameCount()));
}
inline void fail(const char* reason) {localProbeEnvironmentCapture().fail(reason);}
inline bool reserve(std::size_t count,std::size_t stride=1)
{return localProbeEnvironmentCapture().reserveSource(count,stride);}
inline bool uniform(GLuint program,const char* name,GLenum expected,float* output)
{
    GLuint index=GL_INVALID_INDEX;glGetUniformIndices(program,1,&name,&index);
    if(index==GL_INVALID_INDEX)return false;
    GLint type=0,count=0,block=0;
    glGetActiveUniformsiv(program,1,&index,GL_UNIFORM_TYPE,&type);
    glGetActiveUniformsiv(program,1,&index,GL_UNIFORM_SIZE,&count);
    glGetActiveUniformsiv(program,1,&index,GL_UNIFORM_BLOCK_INDEX,&block);
    const auto at=glGetUniformLocation(program,name);
    if(type!=static_cast<GLint>(expected) || count!=1 || block!=-1 || at<0)return false;
    glGetUniformfv(program,at,output);return glGetError()==GL_NO_ERROR;
}
inline bool raster(GLuint program,const ReflectionProbeFaceObservation* source,std::string* diagnostic=nullptr)
{
    struct Api
    {
        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
        decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
        decltype(&::glGetDoublev) glGetDoublev=&::glGetDoublev;
        decltype(::glGetBooleani_v) glGetBooleani_v=::glGetBooleani_v;
        decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
        decltype(&::glGetError) glGetError=&::glGetError;
    } api;
    return captureProbeEnvironmentRaster(api,program,source,static_cast<Id>(LLFrameTimer::getFrameCount()),diagnostic);
}
inline bool raster(GLuint program)
{
    const auto* face=probePbrViewerCapture().current();
    return raster(program,face?&face->camera:nullptr);
}
template<class Matrices> bool matrices(GLuint program,Matrices& output)
{
    std::array<float,16> clip{},view{};std::array<float,9> normal{};
    if(!uniform(program,"modelview_projection_matrix",GL_FLOAT_MAT4,clip.data()) ||
        !uniform(program,"modelview_matrix",GL_FLOAT_MAT4,view.data()) ||
        !uniform(program,"normal_matrix",GL_FLOAT_MAT3,normal.data()))return false;
    output.modelViewProjection=treeClipFromOpenGL(clip);output.modelView=treeMatrixFromOpenGL(view);
    output.normalTransform=treeNormalFromOpenGL(normal);return output.valid();
}
inline bool boundTexture(GLuint program,GLuint& name)
{
    const char* uniformName="diffuseMap";GLuint index=GL_INVALID_INDEX;
    glGetUniformIndices(program,1,&uniformName,&index);if(index==GL_INVALID_INDEX)return false;
    GLint type=0,count=0,unit=-1,maximum=0,activeUnit=0;
    glGetActiveUniformsiv(program,1,&index,GL_UNIFORM_TYPE,&type);
    glGetActiveUniformsiv(program,1,&index,GL_UNIFORM_SIZE,&count);
    const auto at=glGetUniformLocation(program,uniformName);
    glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&maximum);
    if(type!=GL_SAMPLER_2D || count!=1 || at<0)return false;
    glGetUniformiv(program,at,&unit);if(unit<0 || unit>=maximum)return false;
    glGetIntegerv(GL_ACTIVE_TEXTURE,&activeUnit);glActiveTexture(GL_TEXTURE0+unit);
    GLint binding=0,sampler=0;glGetIntegerv(GL_TEXTURE_BINDING_2D,&binding);glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
    glActiveTexture(static_cast<GLenum>(activeUnit));name=static_cast<GLuint>(binding);
    return binding>0 && sampler==0 && glGetError()==GL_NO_ERROR;
}
inline bool scratchFits(std::size_t retainedBytes,std::size_t transientBytes) noexcept
{
    const auto remaining=localProbeEnvironmentCapture().remainingSource();
    return retainedBytes<=remaining && transientBytes<=remaining-retainedBytes;
}
inline bool texture(GLuint name,SkyTextureSnapshot& output)
{
    if(!reserve(14,sizeof(SkyTextureMip)))return false;
    struct Api
    {
        decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
        decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
        decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
        decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
        decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
    } api;
    auto* cache=probePbrViewerCapture().textureCache();
    if(captureCachedSkyTexture2D(cache,api,name,0,gGLManager.mHasAnisotropic,SkyTextureRole::Environment,name,output,
        nullptr,nullptr,SkyTextureSnapshot::maxBytes,localProbeEnvironmentCapture().remainingSource(),nullptr)!=SkyTextureCheck::Ready)
        return false;
    return localProbeEnvironmentCapture().reserveTextureMips(name,output);
}

class Grass;
inline Grass*& currentGrass() {static thread_local Grass* value=nullptr;return value;}
class Grass
{
    struct Owned
    {
        std::vector<GrassVertex> vertices;std::vector<std::uint32_t> indices;
        GrassDrawSource source;std::size_t texture=0;
    };
    std::vector<Owned> mDraws;std::vector<GLuint> mNames;std::vector<SkyTextureSnapshot> mTextures;
    GrassFrameView mView;Id mResource=0;bool mActive=false;
public:
    explicit Grass(const void* pool)
    {
        if(!active())return;
        if(currentGrass() || !reserve(1,sizeof(ProbeEnvironmentGrassBatch)))
        {fail("local-grass-scope-or-budget");return;}
        mResource=reinterpret_cast<std::uintptr_t>(pool);const auto extent=probePbrViewerCapture().current()->camera.extent;
        mView.width=extent.width;mView.height=extent.height;mActive=true;currentGrass()=this;
    }
    void after(const LLDrawInfo& draw) noexcept
    {
        if(!mActive || !active())return;
        auto& actor=localProbeEnvironmentCapture();auto& census=actor.localEnvironment.pass(ProbeEnvironmentFamily::Grass);
        ++census.drawn;
        try
        {
            const GLuint program=gDeferredNonIndexedDiffuseAlphaMaskProgram.mProgramObject;
            if(!program || !raster(program) || !draw.mVertexBuffer || !draw.mCount || draw.mEnd<draw.mStart ||
                draw.mTextureList.size()>1 || mDraws.size()>=GrassSnapshot::maxDraws)
            {fail("local-grass-draw-state-or-range");return;}
            const std::size_t count=std::size_t(draw.mEnd)-draw.mStart+1;
            auto* buffer=draw.mVertexBuffer.get();
            const std::size_t retainedDrawBytes=sizeof(GrassDraw)+sizeof(GrassDrawMatrices)+
                count*sizeof(GrassVertex)+std::size_t(draw.mCount)*sizeof(std::uint32_t);
            const std::size_t transientDrawBytes=sizeof(Owned)+sizeof(GrassDrawSource)+
                count*sizeof(GrassVertex)+std::size_t(draw.mCount)*sizeof(std::uint32_t);
            if(count>GrassSnapshot::maxVertices || draw.mCount>GrassSnapshot::maxIndices ||
                draw.mEnd>=buffer->getNumVerts() || draw.mOffset>buffer->getNumIndices() ||
                draw.mCount>buffer->getNumIndices()-draw.mOffset ||
                !scratchFits(retainedDrawBytes,transientDrawBytes) ||
                !reserve(1,sizeof(GrassDraw)+sizeof(GrassDrawMatrices)) ||
                !reserve(count,sizeof(GrassVertex)) || !reserve(draw.mCount,sizeof(std::uint32_t)))
            {fail("local-grass-original-range-or-budget");return;}
            const U32 vertexCount=static_cast<U32>(count); // Already bounded by maxVertices above.
            GLuint binding=0;if(!boundTexture(program,binding)){fail("local-grass-original-binding");return;}
            std::size_t image=0;for(;image<mNames.size();++image)if(mNames[image]==binding)break;
            if(image==mNames.size())
            {
                if(image>=GrassSnapshot::maxTextures || !reserve(1,sizeof(SkyTextureSnapshot)))
                {fail("local-grass-texture-count");return;}
                SkyTextureSnapshot original;if(!texture(binding,original)){fail("local-grass-original-texture");return;}
                mNames.push_back(binding);mTextures.push_back(std::move(original));
            }
            Owned owned;owned.texture=image;owned.vertices.resize(count);owned.indices.resize(draw.mCount);
            LLStrider<LLVector3> position,normal;LLStrider<LLVector2> uv;LLStrider<LLColor4U> color;LLStrider<U16> indices;
            if(!buffer->getVertexStrider(position,draw.mStart,static_cast<S32>(count)) ||
                !buffer->getNormalStrider(normal,draw.mStart,static_cast<S32>(count)) ||
                !buffer->getTexCoord0Strider(uv,draw.mStart,static_cast<S32>(count)) ||
                !buffer->getColorStrider(color,draw.mStart,static_cast<S32>(count)) ||
                !buffer->getIndexStrider(indices,draw.mOffset,draw.mCount))
            {buffer->unmapBuffer();fail("local-grass-original-striders");return;}
            for(U32 index=0;index<vertexCount;++index)
            {
                auto& value=owned.vertices[index];
                value.position={position[index].mV[0],position[index].mV[1],position[index].mV[2]};
                value.normal={normal[index].mV[0],normal[index].mV[1],normal[index].mV[2]};
                value.uv={uv[index].mV[0],uv[index].mV[1]};
                value.color={color[index].mV[0],color[index].mV[1],color[index].mV[2],color[index].mV[3]};
            }
            bool valid=true;for(U32 index=0;index<draw.mCount;++index)
            {
                const auto element=indices[index];if(element<draw.mStart || element>draw.mEnd){valid=false;break;}
                owned.indices[index]=element-draw.mStart;
            }
            buffer->unmapBuffer();if(!valid){fail("local-grass-index-range");return;}
            auto& source=owned.source;source.resource=reinterpret_cast<std::uintptr_t>(buffer);
            source.revision=probePbrViewerCapture().current()->source.frame;
            std::array<float,16> textureMatrix{};GrassDrawMatrices pose;
            if(!matrices(program,pose) || !uniform(program,"texture_matrix0",GL_FLOAT_MAT4,textureMatrix.data()) ||
                !uniform(program,"minimum_alpha",GL_FLOAT,&source.alphaCutoff) || source.alphaCutoff!=.5f)
            {fail("local-grass-linked-state");return;}
            source.textureMatrix=treeMatrixFromOpenGL(textureMatrix);
            if(draw.mModelMatrix)
            {std::array<float,16> model{};std::memcpy(model.data(),draw.mModelMatrix->mMatrix,sizeof(model));source.model=treeMatrixFromOpenGL(model);}
            mView.matrices.push_back(pose);mDraws.push_back(std::move(owned));
        }
        catch(...){fail("local-grass-ownership");}
    }
    ~Grass()
    {
        if(!mActive)return;currentGrass()=nullptr;if(!active())return;
        auto& actor=localProbeEnvironmentCapture();auto& census=actor.localEnvironment.pass(ProbeEnvironmentFamily::Grass);
        try
        {
            if(mDraws.empty()){census.observed=census.complete=true;return;}
            if(actor.localEnvironment.grass.size()>=64){fail("local-grass-pool-count");return;}
            std::vector<GrassDrawSource> sources;sources.reserve(mDraws.size());
            for(auto& owned:mDraws)
            {
                auto source=owned.source;source.vertices=owned.vertices.data();source.vertexCount=owned.vertices.size();
                source.indices=owned.indices.data();source.indexCount=owned.indices.size();source.texture=&mTextures[owned.texture];
                sources.push_back(source);
            }
            const auto* face=probePbrViewerCapture().current();ProbeEnvironmentGrassBatch batch;
            if(batch.geometry.capture({face->source.frame,face->ticket,mResource,face->source.frame},sources.data(),sources.size())!=GrassCheck::Ready ||
                !mView.valid(sources.size())){fail("local-grass-owned-snapshot");return;}
            batch.view=std::move(mView);actor.localEnvironment.grass.push_back(std::move(batch));
            census.captured+=sources.size();census.observed=census.complete=true;
        }
        catch(...){fail("local-grass-seal-ownership");}
    }
};
inline void afterGrass(const LLDrawInfo& draw) noexcept {if(auto* source=currentGrass())source->after(draw);}

class Tree
{
    struct Owned {std::vector<TreeVertex> vertices;std::vector<std::uint32_t> indices;TreeDrawSource source;};
    std::vector<Owned> mDraws;TreeFrameView mView;TreeMaterialState mMaterial;SkyTextureSnapshot mTexture;
    Id mResource=0;GLuint mBinding=0;bool mActive=false;
public:
    explicit Tree(const void* pool)
    {
        if(!active())return;
        if(!reserve(1,sizeof(ProbeEnvironmentTreeBatch))){fail("local-tree-scope-budget");return;}
        mResource=reinterpret_cast<std::uintptr_t>(pool);const auto extent=probePbrViewerCapture().current()->camera.extent;
        mView.width=extent.width;mView.height=extent.height;mActive=true;
    }
    void after(LLFace& face,LLGLSLShader& shader) noexcept
    {
        if(!mActive || !active())return;
        auto& actor=localProbeEnvironmentCapture();auto& census=actor.localEnvironment.pass(ProbeEnvironmentFamily::Tree);++census.drawn;
        try
        {
            auto* buffer=face.getVertexBuffer();const auto program=shader.mProgramObject;
            if(!buffer || !face.getDrawable() || !face.getDrawable()->getRegion() || !program ||
                program!=gDeferredTreeProgram.mProgramObject || !raster(program) || mDraws.size()>=TreeGeometrySnapshot::maxDraws)
            {fail("local-tree-draw-state");return;}
            const auto vertices=buffer->getNumVerts(),count=buffer->getNumIndices();
            const std::size_t retainedDrawBytes=sizeof(TreeDraw)+sizeof(TreeDrawMatrices)+
                std::size_t(vertices)*sizeof(TreeVertex)+std::size_t(count)*sizeof(std::uint32_t);
            const std::size_t transientDrawBytes=sizeof(Owned)+sizeof(TreeDrawSource)+
                std::size_t(vertices)*sizeof(TreeVertex)+std::size_t(count)*sizeof(std::uint32_t);
            if(!vertices || !count || vertices>TreeGeometrySnapshot::maxVertices || count>TreeGeometrySnapshot::maxIndices ||
                !scratchFits(retainedDrawBytes,transientDrawBytes) ||
                !reserve(1,sizeof(TreeDraw)+sizeof(TreeDrawMatrices)) ||
                !reserve(vertices,sizeof(TreeVertex)) || !reserve(count,sizeof(std::uint32_t)))
            {fail("local-tree-original-range-or-budget");return;}
            GLuint binding=0;if(!boundTexture(program,binding)){fail("local-tree-original-binding");return;}
            if(mBinding && binding!=mBinding){fail("local-tree-pool-texture-changed");return;}
            if(!mBinding)
            {
                if(!texture(binding,mTexture)){fail("local-tree-original-texture");return;}mBinding=binding;
                std::array<float,16> textureMatrix{};
                if(!uniform(program,"texture_matrix0",GL_FLOAT_MAT4,textureMatrix.data()) ||
                    !uniform(program,"minimum_alpha",GL_FLOAT,&mMaterial.alphaCutoff) || mMaterial.alphaCutoff!=.5f)
                {fail("local-tree-linked-material");return;}
                mMaterial.textureMatrix=treeMatrixFromOpenGL(textureMatrix);
            }
            Owned owned;owned.vertices.resize(vertices);owned.indices.resize(count);
            LLStrider<LLVector3> position,normal;LLStrider<LLVector2> uv;LLStrider<U16> indices;
            if(!buffer->getVertexStrider(position,0,vertices) || !buffer->getNormalStrider(normal,0,vertices) ||
                !buffer->getTexCoord0Strider(uv,0,vertices) || !buffer->getIndexStrider(indices,0,count))
            {buffer->unmapBuffer();fail("local-tree-original-striders");return;}
            for(U32 index=0;index<vertices;++index)
            {
                auto& value=owned.vertices[index];value.position={position[index].mV[0],position[index].mV[1],position[index].mV[2]};
                value.normal={normal[index].mV[0],normal[index].mV[1],normal[index].mV[2]};value.uv={uv[index].mV[0],uv[index].mV[1]};
            }
            bool valid=true;for(U32 index=0;index<count;++index)
            {if(indices[index]>=vertices){valid=false;break;}owned.indices[index]=indices[index];}
            buffer->unmapBuffer();if(!valid){fail("local-tree-index-range");return;}
            TreeDrawMatrices pose;if(!matrices(program,pose)){fail("local-tree-linked-matrices");return;}
            auto& source=owned.source;source.resource=reinterpret_cast<std::uintptr_t>(buffer);
            source.revision=probePbrViewerCapture().current()->source.frame;
            std::array<float,16> model{};std::memcpy(model.data(),face.getDrawable()->getRegion()->mRenderMatrix.mMatrix,sizeof(model));
            source.model=treeMatrixFromOpenGL(model);source.previousModel=source.model;
            mDraws.push_back(std::move(owned));mView.matrices.push_back(pose);
        }
        catch(...){fail("local-tree-ownership");}
    }
    ~Tree()
    {
        if(!mActive || !active())return;
        auto& actor=localProbeEnvironmentCapture();auto& census=actor.localEnvironment.pass(ProbeEnvironmentFamily::Tree);
        try
        {
            if(mDraws.empty()){census.observed=census.complete=true;return;}
            if(actor.localEnvironment.trees.size()>=2048){fail("local-tree-pool-count");return;}
            std::vector<TreeDrawSource> sources;sources.reserve(mDraws.size());
            for(auto& owned:mDraws)
            {auto source=owned.source;source.vertices=owned.vertices.data();source.vertexCount=owned.vertices.size();
                source.indices=owned.indices.data();source.indexCount=owned.indices.size();sources.push_back(source);}
            const auto* face=probePbrViewerCapture().current();TreeGeometrySnapshot geometry;ProbeEnvironmentTreeBatch batch;
            const TreeIdentity identity{face->source.frame,face->ticket,mResource,face->source.frame};
            if(geometry.capture(identity,sources.data(),sources.size())!=TreeCheck::Ready ||
                batch.geometry.capture(identity,mMaterial,mTexture,geometry)!=TreeCheck::Ready || !mView.valid(sources.size()))
            {fail("local-tree-owned-snapshot");return;}
            batch.view=std::move(mView);actor.localEnvironment.trees.push_back(std::move(batch));
            census.captured+=sources.size();census.observed=census.complete=true;
        }
        catch(...){fail("local-tree-seal-ownership");}
    }
};
}
