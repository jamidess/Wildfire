// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_exclusion.h"
#include "firedodo_native_tree.h"
#include <cstring>
#include <string>

namespace firedodo_native
{
// Read-only observation of the actual linked draw-color program and effective
// GL raster state. Inactive modelview/waterPlane/waterSign are never required.
template<class Api>
bool captureWaterExclusionDrawState(Api& api,std::uint32_t program,Extent extent,
    WaterExclusionDrawState& state,std::string& diagnostic,bool hasClipControl=false)
{
    state={}; diagnostic.clear();
    if(!program || !extent.valid() || !api.glGetProgramiv || !api.glGetActiveUniform ||
       !api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetIntegerv ||
       !api.glGetDoublev || !api.glGetBooleanv || !api.glIsEnabled || !api.glGetError)
        { diagnostic="missing-water-exclusion-state-entry-point"; return false; }
    const auto integer=[&](std::uint32_t name) { int value=0; api.glGetIntegerv(name,&value); return value; };
    if(integer(0x8b8d)!=static_cast<int>(program))
        { diagnostic="water-exclusion-current-program"; return false; }
    int linked=0,uniformCount=0,nameCapacity=0;
    api.glGetProgramiv(program,0x8b82,&linked);
    api.glGetProgramiv(program,0x8b86,&uniformCount);
    api.glGetProgramiv(program,0x8b87,&nameCapacity);
    if(api.glGetError()!=0 || !linked || uniformCount<=0 || uniformCount>4096 || nameCapacity<=0 || nameCapacity>4096)
        { diagnostic="water-exclusion-program-metadata"; return false; }
    bool hasMvp=false,hasColor=false;
    try
    {
        std::vector<char> name(static_cast<std::size_t>(nameCapacity));
        for(int index=0;index<uniformCount;++index)
        {
            int length=0,size=0; std::uint32_t type=0;
            api.glGetActiveUniform(program,static_cast<std::uint32_t>(index),nameCapacity,&length,&size,&type,name.data());
            if(api.glGetError()!=0 || length<0 || length>=nameCapacity)
                { diagnostic="water-exclusion-uniform-metadata"; return false; }
            const std::string uniform(name.data(),static_cast<std::size_t>(length));
            if(uniform=="modelview_projection_matrix")
            {
                if(hasMvp || size!=1 || type!=0x8b5c) { diagnostic="water-exclusion-mvp-type"; return false; }
                hasMvp=true;
            }
            if(uniform=="color")
            {
                if(hasColor || size!=1 || type!=0x8b52) { diagnostic="water-exclusion-color-type"; return false; }
                hasColor=true;
            }
        }
    }
    catch(...) { diagnostic="water-exclusion-metadata-allocation"; return false; }
    if(!hasMvp || !hasColor) { diagnostic="missing-water-exclusion-linked-uniform"; return false; }
    const int mvp=api.glGetUniformLocation(program,"modelview_projection_matrix"),
        color=api.glGetUniformLocation(program,"color");
    if(api.glGetError()!=0 || mvp<0 || color<0) { diagnostic="missing-water-exclusion-uniform-location"; return false; }
    std::array<float,16> clip{}; std::array<float,4> rgba{};
    api.glGetUniformfv(program,mvp,clip.data()); api.glGetUniformfv(program,color,rgba.data());
    for(float component:rgba) if(!std::isfinite(component)) { diagnostic="nonfinite-water-exclusion-color"; return false; }
    WaterExclusionDrawState candidate; candidate.modelViewProjection=treeClipFromOpenGL(clip); candidate.value=rgba[0];
    if(api.glIsEnabled(0x0be2) || api.glIsEnabled(0x0b90) || api.glIsEnabled(0x8037) || api.glIsEnabled(0x8c89) ||
       api.glIsEnabled(0x0bf2) || api.glIsEnabled(0x809e) || api.glIsEnabled(0x80a0) || api.glIsEnabled(0x8e51) ||
       api.glIsEnabled(0x8f9d) || api.glIsEnabled(0x8d69))
        { diagnostic="unsupported-water-exclusion-fragment-state"; return false; }
    for(unsigned plane=0;plane<8;++plane) if(api.glIsEnabled(0x3000+plane))
        { diagnostic="unsupported-water-exclusion-user-clip-distance"; return false; }
    int viewport[4]={},polygon[2]={}; api.glGetIntegerv(0x0ba2,viewport); api.glGetIntegerv(0x0b40,polygon);
    if(integer(0x9126)&1) polygon[1]=polygon[0];
    if(polygon[0]!=0x1b02 || polygon[1]!=0x1b02)
        { diagnostic="unsupported-water-exclusion-polygon-mode"; return false; }
    if(viewport[0]!=0 || viewport[1]!=0 || viewport[2]!=static_cast<int>(extent.width) || viewport[3]!=static_cast<int>(extent.height))
        { diagnostic="unsupported-water-exclusion-viewport"; return false; }
    if(api.glIsEnabled(0x0c11))
    {
        int box[4]={}; api.glGetIntegerv(0x0c10,box);
        if(box[0]>0 || box[1]>0 || std::int64_t(box[0])+box[2]<extent.width || std::int64_t(box[1])+box[3]<extent.height)
            { diagnostic="unsupported-water-exclusion-scissor"; return false; }
    }
    double range[2]={}; api.glGetDoublev(0x0b70,range);
    if(range[0]!=0 || range[1]!=1 || (hasClipControl &&
       (integer(0x935c)!=0x8ca1 || integer(0x935d)!=0x935e)))
        { diagnostic="unsupported-water-exclusion-depth-range-or-clip-control"; return false; }
    unsigned char write=0,colorMask[4]={}; api.glGetBooleanv(0x0b72,&write); api.glGetBooleanv(0x0c23,colorMask);
    if(!colorMask[0]) { diagnostic="unsupported-water-exclusion-red-write-mask"; return false; }
    candidate.depthTest=api.glIsEnabled(0x0b71)!=0; candidate.depthWrite=write!=0;
    candidate.depthClamp=api.glIsEnabled(0x864f)!=0;
    candidate.depthFunction=static_cast<std::uint32_t>(integer(0x0b74));
    candidate.cullEnabled=api.glIsEnabled(0x0b44)!=0;
    candidate.cullFace=static_cast<std::uint32_t>(integer(0x0b45));
    candidate.frontFace=static_cast<std::uint32_t>(integer(0x0b46));
    if(api.glGetError()!=0) { diagnostic="water-exclusion-state-query"; return false; }
    if(!candidate.valid()) { diagnostic="unsupported-water-exclusion-draw-state"; return false; }
    state=std::move(candidate); return true;
}
}
