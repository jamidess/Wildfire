// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_simple.h"
#include "firedodo_native_impostor_mesh_source.h"
#include <cstring>

namespace firedodo_native
{
struct ImpostorMeshSourceStreamField
{
    const std::uint8_t* data=nullptr;
    std::size_t bytes=0,stride=0;
};
struct ImpostorMeshSourceStreamInput
{
    ImpostorMeshSourceStreamField positions,normals,uvs,colors,weights;
    const std::uint8_t* indices=nullptr;
    std::size_t indexBytes=0;
    std::uint32_t first=0,last=0,offset=0,count=0;
    std::size_t paletteSize=1;
    bool rigged=false,indexed=false;
};
// Absolute VBO and index-element ranges of one already certified source face.
// The enclosing proof owns the avatar/node identity; the stream lowering still
// verifies that each face references only its own vertex interval and that the
// face tape exactly partitions the single executed physical invocation.
struct ImpostorMeshSourceFaceRange
{
    std::uint16_t node=0;
    std::uint32_t first=0,last=0,offset=0,count=0;
};

// Same raw COLOR4U, packed weight4, and integer selector interpretation as the
// ordinary SIMPLE/MASK collector. Only the existing contiguous splitter drops
// unreferenced VBO padding; it preserves physical triangle and material order.
inline bool captureImpostorMeshSourceStream(const ImpostorMeshSourceStreamInput& input,
    std::vector<SimpleTextureBatch>& output)
{
    output.clear();
    if(input.last<input.first || !input.indices || !input.count || input.count%3 ||
       !input.paletteSize || input.paletteSize>32 || (!input.indexed && input.paletteSize!=1)) return false;
    const auto selected=std::uint64_t(input.last)-input.first+1;
    if(selected>GrassSnapshot::maxVertices || input.count>GrassSnapshot::maxIndices ||
       input.offset>input.indexBytes/sizeof(std::uint16_t) ||
       input.count>input.indexBytes/sizeof(std::uint16_t)-input.offset) return false;
    const auto span=[&](const ImpostorMeshSourceStreamField& field,std::size_t width) {
        return field.data && field.stride>=width && field.stride<=4096 &&
            input.first<=field.bytes/field.stride &&
            selected<=(field.bytes-std::size_t(input.first)*field.stride)/field.stride;
    };
    if(!span(input.positions,input.indexed?16u:12u) || !span(input.normals,12) ||
       !span(input.uvs,8) || !span(input.colors,4) || (input.rigged && !span(input.weights,16))) return false;
    try {
        std::vector<GrassVertex> vertices(static_cast<std::size_t>(selected));
        std::vector<std::uint32_t> indices(input.count),selectors(static_cast<std::size_t>(selected));
        for(std::size_t at=0;at<selected;++at) {
            const auto source=std::size_t(input.first)+at; auto& vertex=vertices[at];
            const auto* p=input.positions.data+source*input.positions.stride;
            std::memcpy(vertex.position.data(),p,12);
            std::memcpy(vertex.normal.data(),input.normals.data+source*input.normals.stride,12);
            std::memcpy(vertex.uv.data(),input.uvs.data+source*input.uvs.stride,8);
            std::memcpy(vertex.color.data(),input.colors.data+source*input.colors.stride,4);
            if(input.rigged) std::memcpy(vertex.weights.data(),input.weights.data+source*input.weights.stride,16);
            if(input.indexed) std::memcpy(&selectors[at],p+12,4);
        }
        for(std::size_t at=0;at<input.count;++at) {
            std::uint16_t index=0;
            std::memcpy(&index,input.indices+(std::size_t(input.offset)+at)*sizeof(index),sizeof(index));
            if(index<input.first || index>input.last) return false;
            indices[at]=std::uint32_t(index)-input.first;
        }
        return splitSimpleTextureBatch(vertices,indices,selectors,input.paletteSize,output)==GrassCheck::Ready;
    } catch(...) { output.clear(); return false; }
}

// A physical draw can contain faces from several nodes on the same avatar.
// Lower each certified face in physical index order, retaining a distinct run
// boundary even when adjacent nodes happen to sample the same material.
inline bool captureImpostorMeshSourceStream(const ImpostorMeshSourceStreamInput& input,
    const std::vector<ImpostorMeshSourceFaceRange>& ranges,std::vector<SimpleTextureBatch>& output,
    std::vector<std::uint16_t>& runNodes,std::vector<ImpostorMeshSourceRunSpan>& runSpans)
{
    output.clear();runNodes.clear();runSpans.clear();
    if(input.last<input.first || !input.count || input.count%3 || ranges.empty() ||
       ranges.size()>ImpostorMeshSourcePacket::maxDraws) return false;
    const auto physicalEnd=std::uint64_t(input.offset)+input.count;
    if(physicalEnd>std::numeric_limits<std::uint32_t>::max()) return false;
    std::uint64_t next=input.offset;
    try {
        std::vector<SimpleTextureBatch> lowered;
        std::vector<std::uint16_t> nodes;
        std::vector<ImpostorMeshSourceRunSpan> spans;
        for(const auto& range:ranges) {
            if(range.node>=ImpostorMeshSourcePacket::maxNodes || range.last<range.first ||
               range.first<input.first || range.last>input.last || range.offset!=next ||
               !range.count || range.count%3 || range.count>physicalEnd-next) return false;
            auto selected=input;selected.first=range.first;selected.last=range.last;
            selected.offset=range.offset;selected.count=range.count;
            std::vector<SimpleTextureBatch> groups;
            if(!captureImpostorMeshSourceStream(selected,groups) || groups.empty() ||
               groups.size()>ImpostorMeshSourcePacket::maxDraws-lowered.size()) return false;
            const auto faceEnd=next+range.count;
            for(auto& group:groups) {
                if(group.indices.empty() || group.indices.size()%3 ||
                   group.indices.size()>faceEnd-next || next>std::numeric_limits<std::uint32_t>::max()) return false;
                spans.push_back({static_cast<std::uint32_t>(next),static_cast<std::uint32_t>(group.indices.size())});
                nodes.push_back(range.node);next+=group.indices.size();
                lowered.push_back(std::move(group));
            }
            if(next!=faceEnd) return false;
        }
        if(next!=physicalEnd) return false;
        output=std::move(lowered);runNodes=std::move(nodes);runSpans=std::move(spans);return true;
    } catch(...) { output.clear();runNodes.clear();runSpans.clear();return false; }
}
}
