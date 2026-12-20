// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Observe one completed stock deferred point/spot cube draw without GL mutation.
#pragma once
#include "firedodo_native_probe_light_clip.h"
#include "llgl.h"
#include "llglslshader.h"
#include "llvertexbuffer.h"
#include "llviewershadermgr.h"
#include <cstring>
#include <limits>
#include <string>

namespace firedodo_probe_default_light_clip_capture
{
// Call only immediately after the original mCubeVB->drawRange(TRIANGLE_FAN,
// 0,7,8,...) with this same shader and buffer. The draw API owns and synchronizes
// its exact buffer binding before submission. This is a trusted stock-callsite
// observation, not an attestation against arbitrary external GL state changes.
// The retained CPU mirror is read directly: getVertexStrider/map/unmap would
// mark regions for upload and could change buffer bindings on a later flush.
// False retains fully observed linked inputs when only the clip proof failed;
// observation failures leave output empty. No full-screen or RTXDI shader fits.
inline bool capture(bool spot,LLGLSLShader& shader,LLVertexBuffer& buffer,
    firedodo_native::Id frame,firedodo_native::Extent extent,
    firedodo_native::ProbeLightClipProof& output,std::string& diagnostic,
    unsigned* plane=nullptr)
{
    using namespace firedodo_native;
    output={};diagnostic.clear();
    if(plane)*plane=(std::numeric_limits<unsigned>::max)();
    const auto reject=[&](const char* reason){diagnostic=reason;return false;};
    if(!frame || frame==invalidCompletion || !extent.valid())return reject("source-frame-or-extent");
    if(&shader!=(spot?&gDeferredSpotLightProgram:&gDeferredLightProgram) ||
        !shader.mProgramObject || LLGLSLShader::sCurBoundShaderPtr!=&shader ||
        LLGLSLShader::sCurBoundShader!=shader.mProgramObject)return reject("stock-box-shader");
    if(shader.mShaderFiles.size()!=2 || shader.mShaderFiles[0].first!="deferred/pointLightV.glsl" ||
        shader.mShaderFiles[0].second!=GL_VERTEX_SHADER ||
        shader.mShaderFiles[1].first!=(spot?"deferred/spotLightF.glsl":"deferred/pointLightF.glsl") ||
        shader.mShaderFiles[1].second!=GL_FRAGMENT_SHADER)return reject("stock-box-shader-files");
    if(!glGetUniformIndices || !glGetActiveUniformsiv || !glGetUniformLocation ||
        !glGetUniformfv || !glGetProgramiv)return reject("missing-uniform-query-api");
    if(glGetError()!=GL_NO_ERROR)return reject("upstream-gl-error");
    GLint current=0,linked=0,viewport[4]{},depthMode=0;
    glGetIntegerv(GL_CURRENT_PROGRAM,&current);glGetProgramiv(shader.mProgramObject,GL_LINK_STATUS,&linked);
    glGetIntegerv(GL_VIEWPORT,viewport);glGetIntegerv(GL_CLIP_DEPTH_MODE,&depthMode);
    const bool depthClamp=glIsEnabled(GL_DEPTH_CLAMP)!=GL_FALSE;
    if(glGetError()!=GL_NO_ERROR)return reject("draw-state-query-error");
    if(current!=static_cast<GLint>(shader.mProgramObject) || !linked)return reject("actual-current-program");
    if(viewport[0] || viewport[1] || viewport[2]!=static_cast<GLint>(extent.width) ||
        viewport[3]!=static_cast<GLint>(extent.height))return reject("actual-source-viewport");
    if(depthMode!=GL_NEGATIVE_ONE_TO_ONE && depthMode!=GL_ZERO_TO_ONE)return reject("clip-depth-mode");
    const auto read=[&](const char* name,GLenum expected,float* destination) {
        GLuint index=GL_INVALID_INDEX;glGetUniformIndices(shader.mProgramObject,1,&name,&index);
        if(index==GL_INVALID_INDEX)return false;
        GLint type=0,count=0,block=-2;
        glGetActiveUniformsiv(shader.mProgramObject,1,&index,GL_UNIFORM_TYPE,&type);
        glGetActiveUniformsiv(shader.mProgramObject,1,&index,GL_UNIFORM_SIZE,&count);
        glGetActiveUniformsiv(shader.mProgramObject,1,&index,GL_UNIFORM_BLOCK_INDEX,&block);
        if(type!=static_cast<GLint>(expected) || count!=1 || block!=-1)return false;
        const auto location=glGetUniformLocation(shader.mProgramObject,name);
        if(location<0)return false;
        glGetUniformfv(shader.mProgramObject,location,destination);
        return glGetError()==GL_NO_ERROR;
    };
    ProbeLightClipProof candidate;candidate.frame=frame;candidate.extent=extent;
    candidate.kind=spot?ProbeLightClipKind::SpotBox:ProbeLightClipKind::PointBox;
    candidate.depthClamp=depthClamp;candidate.depthMode=depthMode==GL_ZERO_TO_ONE?
        ProbeLightClipDepth::ZeroToOne:ProbeLightClipDepth::NegativeOneToOne;
    if(!read("center",GL_FLOAT_VEC3,candidate.center.data()))return reject("linked-center");
    if(!read("size",GL_FLOAT,&candidate.size))return reject("linked-size");
    if(!read("modelview_projection_matrix",GL_FLOAT_MAT4,candidate.modelViewProjectionGL.data()))
        return reject("linked-modelview-projection");
    // All eight actual vertices bound the cube regardless of which original
    // eight-index fan the stock draw selected. No vertex/index data is copied
    // to GL or read from a rendered image by this observation.
    if(buffer.getNumVerts()!=8 || buffer.getNumIndices()!=64 ||
        buffer.getTypeMask()!=LLVertexBuffer::MAP_VERTEX ||
        buffer.getIndicesType()!=GL_UNSIGNED_SHORT || buffer.getIndicesStride()!=sizeof(U16) ||
        !buffer.getMappedData() || !buffer.getMappedIndices())return reject("original-cube-buffer");
    const std::size_t stride=LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX];
    const std::size_t offset=buffer.getOffset(LLVertexBuffer::TYPE_VERTEX);
    if(stride<3*sizeof(float) || offset>buffer.getSize() ||
        8*stride>std::size_t(buffer.getSize())-offset || buffer.getIndicesSize()<64*sizeof(U16))
        return reject("original-cube-bounds");
    const auto* positions=buffer.getMappedData()+offset;
    for(unsigned vertex=0;vertex<8;++vertex)
        std::memcpy(candidate.positions[vertex].data(),positions+vertex*stride,3*sizeof(float));
    for(unsigned element=0;element<64;++element)
    {
        U16 index=0;std::memcpy(&index,buffer.getMappedIndices()+element*sizeof(U16),sizeof(index));
        if(index>=8)return reject("original-cube-index");
    }
    if(glGetError()!=GL_NO_ERROR)return reject("completed-observation-gl-error");
    output=candidate;
    return probeLightClipProvenEmpty(output,frame,extent,&diagnostic,plane);
}
}
