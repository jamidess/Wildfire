// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace firedodo_native
{
enum class PbrMeshMode { Opaque, AlphaMask };
inline bool validPbrMeshMode(PbrMeshMode mode)
{
    return mode==PbrMeshMode::Opaque || mode==PbrMeshMode::AlphaMask;
}

struct PbrMeshVertex
{
    std::array<float,3> position{};
    std::array<float,3> normal{};
    std::array<float,2> uv{};
    std::array<std::uint8_t,4> color{};
    std::array<float,4> tangent{};
    // objectSkinV packs each joint index and its fractional influence together.
    std::array<float,4> weights{};
};

struct PbrMeshMaterial
{
    // Actual packed KHR uniforms: scale.xy/rotation.z, then offset.xy.
    std::array<std::array<float,8>,4> textureTransforms{{
        {{1,1,0,0,0,0,0,0}},{{1,1,0,0,0,0,0,0}},
        {{1,1,0,0,0,0,0,0}},{{1,1,0,0,0,0,0,0}}}};
    // GL_RED/GREEN/BLUE/ALPHA, or GL_ZERO/ONE; kept independent of pixels.
    std::array<std::array<std::uint32_t,4>,4> textureSwizzles{{
        {{6403,6404,6405,6406}},{{6403,6404,6405,6406}},
        {{6403,6404,6405,6406}},{{6403,6404,6405,6406}}}};
    float metallicFactor=1,roughnessFactor=1;
    std::array<float,3> emissiveColor{};
    float minimumAlpha=-1;
    bool doubleSided=false;
    bool emissiveEnabled=true;
};

struct PbrMeshDrawSource
{
    Id resource=0,revision=0;
    const PbrMeshVertex* vertices=nullptr;
    std::size_t vertexCount=0;
    const std::uint32_t* indices=nullptr;
    std::size_t indexCount=0;
    std::array<float,16> model{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    // Explicit row-major matrix, matching GrassDrawSource's convention.
    std::array<float,16> textureMatrix{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    PbrMeshMaterial material;
    // Base color, tangent normal, occlusion/roughness/metallic, emissive.
    std::array<const SkyTextureSnapshot*,4> textures{};
    bool skinned=false;
};

struct PbrMeshDraw
{
    Id resource=0,revision=0;
    std::uint32_t firstVertex=0,vertexCount=0,firstIndex=0,indexCount=0;
    std::array<std::uint32_t,4> textureIndices{};
    std::array<float,16> model{},textureMatrix{};
    PbrMeshMaterial material;
    bool skinned=false;
};

inline bool samePbrMeshTexture(const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{
    if(a.resource!=b.resource || a.revision!=b.revision || a.role!=b.role || a.format!=b.format ||
       a.u!=b.u || a.v!=b.v || a.filter!=b.filter || a.lastMip!=b.lastMip ||
       a.mips.size()!=b.mips.size()) return false;
    for(std::size_t i=0;i<a.mips.size();++i)
        if(a.mips[i].width!=b.mips[i].width || a.mips[i].height!=b.mips[i].height ||
           a.mips[i].bytes!=b.mips[i].bytes) return false;
    return true;
}

inline bool samePbrMeshMaterial(const PbrMeshMaterial& a,const PbrMeshMaterial& b)
{
    return a.textureTransforms==b.textureTransforms && a.textureSwizzles==b.textureSwizzles &&
        a.metallicFactor==b.metallicFactor && a.roughnessFactor==b.roughnessFactor &&
        a.emissiveColor==b.emissiveColor && a.minimumAlpha==b.minimumAlpha &&
        a.doubleSided==b.doubleSided && a.emissiveEnabled==b.emissiveEnabled;
}

// Immutable, deep-owned PASS_GLTF_PBR/PASS_GLTF_PBR_ALPHA_MASK input. No GL object is read by
// the native renderer, and missing material textures never become guessed defaults.
class PbrMeshSnapshot
{
    GrassIdentity mIdentity;
    std::vector<PbrMeshVertex> mVertices;
    std::vector<std::uint32_t> mIndices;
    std::vector<PbrMeshDraw> mDraws;
    std::vector<SkyTextureSnapshot> mTextures;
    PbrMeshMode mMode=PbrMeshMode::Opaque;
public:
    static constexpr std::size_t maxDraws=2048,maxVertices=1048576,maxIndices=3145728,maxTextures=512;
    void clear() { mIdentity={}; mVertices.clear(); mIndices.clear(); mDraws.clear(); mTextures.clear();
        mMode=PbrMeshMode::Opaque; }
    bool ready() const { return mIdentity.valid() && !mVertices.empty() && !mIndices.empty() &&
        !mDraws.empty() && !mTextures.empty(); }
    const GrassIdentity& identity() const { return mIdentity; }
    const std::vector<PbrMeshVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
    const std::vector<PbrMeshDraw>& draws() const { return mDraws; }
    const std::vector<SkyTextureSnapshot>& textures() const { return mTextures; }
    PbrMeshMode mode() const { return mMode; }

    GrassCheck capture(const GrassIdentity& identity,const PbrMeshDrawSource* sources,
        std::size_t count,GrassCaptureDiagnostic* diagnostic=nullptr,PbrMeshMode mode=PbrMeshMode::Opaque)
    {
        clear(); if(diagnostic) *diagnostic={};
        if(!identity.valid()) return GrassCheck::InvalidIdentity;
        if(!validPbrMeshMode(mode)) return GrassCheck::Unsupported;
        if(!sources || !count) return GrassCheck::Missing;
        if(count>maxDraws) return GrassCheck::Limit;
        std::size_t vertices=0,indices=0;
        std::unordered_set<const SkyTextureSnapshot*> validatedTextures;
        for(std::size_t draw=0;draw<count;++draw)
        {
            const auto& source=sources[draw];
            const auto invalid=[&](const char* attribute,std::size_t element,std::size_t component,float value) {
                if(diagnostic) *diagnostic={draw,element,component,attribute,value};
                return GrassCheck::InvalidData;
            };
            const auto finite=[&](const auto& values,const char* attribute,std::size_t element) {
                for(std::size_t i=0;i<values.size();++i) if(!std::isfinite(values[i]))
                { invalid(attribute,element,i,values[i]); return false; }
                return true;
            };
            if(!source.resource || !source.revision || !source.vertices || !source.indices ||
               !source.vertexCount || !source.indexCount) return GrassCheck::Missing;
            if(source.indexCount%3) return invalid("triangle-index-count",0,0,static_cast<float>(source.indexCount));
            if(source.vertexCount>maxVertices-vertices || source.indexCount>maxIndices-indices)
                return GrassCheck::Limit;
            if(!finite(source.model,"model",0) || !finite(source.textureMatrix,"texture-matrix",0) ||
               !finite(source.material.emissiveColor,"emissive",0)) return GrassCheck::InvalidData;
            const std::array<float,3> factors{{source.material.metallicFactor,source.material.roughnessFactor,
                source.material.minimumAlpha}};
            if(!finite(factors,"material-factors",0)) return GrassCheck::InvalidData;
            for(std::size_t role=0;role<4;++role)
            {
                if(!finite(source.material.textureTransforms[role],"texture-transform",role))
                    return GrassCheck::InvalidData;
                for(std::size_t component=0;component<4;++component)
                {
                    const auto selector=source.material.textureSwizzles[role][component];
                    if(selector!=0 && selector!=1 && (selector<6403 || selector>6406))
                        return invalid("texture-swizzle",role,component,static_cast<float>(selector));
                }
                if(!source.textures[role]) return GrassCheck::Missing;
                if(validatedTextures.find(source.textures[role])!=validatedTextures.end()) continue;
                const auto check=source.textures[role]->validate();
                if(check==SkyTextureCheck::Missing) return GrassCheck::Missing;
                if(check==SkyTextureCheck::Limit) return GrassCheck::Limit;
                if(check==SkyTextureCheck::InvalidIdentity) return GrassCheck::InvalidIdentity;
                if(check!=SkyTextureCheck::Ready || source.textures[role]->role!=SkyTextureRole::Environment)
                    return GrassCheck::Unsupported;
                validatedTextures.insert(source.textures[role]);
            }
            for(std::size_t vertex=0;vertex<source.vertexCount;++vertex)
            {
                const auto& input=source.vertices[vertex];
                if(!finite(input.position,"position",vertex) || !finite(input.normal,"normal",vertex) ||
                   !finite(input.uv,"uv",vertex) || !finite(input.tangent,"tangent",vertex) ||
                   !finite(input.weights,"weights",vertex))
                    return GrassCheck::InvalidData;
                if(source.skinned && !validSkinWeights(input.weights,SkinPalette::maxJoints))
                {
                    float sum=0;
                    for(float packed:input.weights) sum+=packed-std::floor(packed);
                    return invalid("skin-weights",vertex,4,sum);
                }
                if(input.normal[0]==0 && input.normal[1]==0 && input.normal[2]==0)
                    return invalid("zero-normal",vertex,0,0);
                if(input.tangent[0]==0 && input.tangent[1]==0 && input.tangent[2]==0)
                    return invalid("zero-tangent",vertex,0,0);
            }
            for(std::size_t index=0;index<source.indexCount;++index)
                if(source.indices[index]>=source.vertexCount)
                    return invalid("index",index,0,static_cast<float>(source.indices[index]));
            vertices+=source.vertexCount; indices+=source.indexCount;
        }
        PbrMeshSnapshot candidate; candidate.mVertices.reserve(vertices); candidate.mIndices.reserve(indices);
        candidate.mDraws.reserve(count);
        std::unordered_map<const SkyTextureSnapshot*,std::uint32_t> capturedTexturePointers;
        for(std::size_t index=0;index<count;++index)
        {
            const auto& source=sources[index]; PbrMeshDraw draw;
            draw.resource=source.resource; draw.revision=source.revision;
            draw.firstVertex=static_cast<std::uint32_t>(candidate.mVertices.size());
            draw.vertexCount=static_cast<std::uint32_t>(source.vertexCount);
            draw.firstIndex=static_cast<std::uint32_t>(candidate.mIndices.size());
            draw.indexCount=static_cast<std::uint32_t>(source.indexCount);
            draw.model=source.model; draw.textureMatrix=source.textureMatrix; draw.material=source.material;
            draw.skinned=source.skinned;
            for(std::size_t role=0;role<4;++role)
            {
                const auto captured=capturedTexturePointers.find(source.textures[role]);
                if(captured!=capturedTexturePointers.end())
                { draw.textureIndices[role]=captured->second; continue; }
                std::size_t texture=0;
                for(;texture<candidate.mTextures.size();++texture)
                    if(samePbrMeshTexture(candidate.mTextures[texture],*source.textures[role])) break;
                if(texture==candidate.mTextures.size())
                {
                    if(texture>=maxTextures) return GrassCheck::Limit;
                    candidate.mTextures.push_back(*source.textures[role]);
                }
                draw.textureIndices[role]=static_cast<std::uint32_t>(texture);
                capturedTexturePointers.emplace(source.textures[role],draw.textureIndices[role]);
            }
            candidate.mVertices.insert(candidate.mVertices.end(),source.vertices,source.vertices+source.vertexCount);
            for(std::size_t at=0;at<source.indexCount;++at)
                candidate.mIndices.push_back(draw.firstVertex+source.indices[at]);
            candidate.mDraws.push_back(draw);
        }
        candidate.mIdentity=identity; candidate.mMode=mode;
        *this=std::move(candidate); return GrassCheck::Ready;
    }
};

// drawRange's min/max interval may contain vertices that the submitted index
// list never reads. Keep only referenced vertices without changing triangles,
// corner order, attributes, or the final GL provoking corner. In particular,
// this does not repair invalid normals/tangents in vertices that are used.
inline GrassCheck compactPbrMeshIndexedVertices(std::vector<PbrMeshVertex>& vertices,
    std::vector<std::uint32_t>& indices,GrassCaptureDiagnostic* diagnostic=nullptr)
{
    if(diagnostic) *diagnostic={};
    if(vertices.empty() || indices.empty()) return GrassCheck::Missing;
    const auto invalid=[&](const char* attribute,std::size_t element,float value) {
        if(diagnostic) *diagnostic={0,element,0,attribute,value};
        return GrassCheck::InvalidData;
    };
    if(indices.size()%3)
        return invalid("triangle-index-count",0,static_cast<float>(indices.size()));
    if(vertices.size()>PbrMeshSnapshot::maxVertices || indices.size()>PbrMeshSnapshot::maxIndices)
        return GrassCheck::Limit;
    for(std::size_t index=0;index<indices.size();++index)
        if(indices[index]>=vertices.size())
            return invalid("index",index,static_cast<float>(indices[index]));
    try
    {
        const std::uint32_t absent=UINT32_MAX;
        std::vector<std::uint32_t> remap(vertices.size(),absent),compactedIndices;
        std::vector<PbrMeshVertex> compactedVertices;
        compactedVertices.reserve(std::min(vertices.size(),indices.size()));
        compactedIndices.reserve(indices.size());
        for(const auto index:indices)
        {
            if(remap[index]==absent)
            {
                remap[index]=static_cast<std::uint32_t>(compactedVertices.size());
                compactedVertices.emplace_back();
                std::memcpy(&compactedVertices.back(),&vertices[index],sizeof(PbrMeshVertex));
            }
            compactedIndices.push_back(remap[index]);
        }
        vertices=std::move(compactedVertices); indices=std::move(compactedIndices);
    }
    catch(...)
    {
        // Allocation failure never leaves a partly remapped caller packet.
        return GrassCheck::Limit;
    }
    return GrassCheck::Ready;
}

struct PbrMeshNormalRecovery
{
    std::size_t repairedNormals=0,triangleNormals=0,edgeFallbacks=0,axisFallbacks=0;
};

// Recover only undefined source normals. Area-weighted adjacent face normals
// use the actual submitted winding; a cancelling sum uses its largest face.
// Degenerate line geometry uses an edge-orthogonal normal, and coincident
// geometry uses +Z. No triangle, valid normal, or tangent is changed.
inline GrassCheck recoverPbrMeshInvalidNormals(std::vector<PbrMeshVertex>& vertices,
    const std::vector<std::uint32_t>& indices,PbrMeshNormalRecovery* recovery=nullptr,
    GrassCaptureDiagnostic* diagnostic=nullptr)
{
    if(recovery) *recovery={};
    if(diagnostic) *diagnostic={};
    if(vertices.empty() || indices.empty()) return GrassCheck::Missing;
    const auto invalid=[&](const char* attribute,std::size_t element,std::size_t component,float value) {
        if(diagnostic) *diagnostic={0,element,component,attribute,value};
        return GrassCheck::InvalidData;
    };
    if(vertices.size()>PbrMeshSnapshot::maxVertices || indices.size()>PbrMeshSnapshot::maxIndices)
        return GrassCheck::Limit;
    if(indices.size()%3)
        return invalid("triangle-index-count",0,0,static_cast<float>(indices.size()));
    for(std::size_t index=0;index<indices.size();++index)
        if(indices[index]>=vertices.size())
            return invalid("index",index,0,static_cast<float>(indices[index]));
    const auto badNormal=[](const PbrMeshVertex& vertex) {
        return !std::isfinite(vertex.normal[0]) || !std::isfinite(vertex.normal[1]) ||
            !std::isfinite(vertex.normal[2]) ||
            (vertex.normal[0]==0 && vertex.normal[1]==0 && vertex.normal[2]==0);
    };
    std::size_t damaged=0;
    for(std::size_t vertex=0;vertex<vertices.size();++vertex)
    {
        const auto& input=vertices[vertex];
        const auto finite=[&](const auto& values,const char* attribute) {
            for(std::size_t component=0;component<values.size();++component)
                if(!std::isfinite(values[component]))
                    { invalid(attribute,vertex,component,values[component]); return false; }
            return true;
        };
        if(!finite(input.position,"position") || !finite(input.uv,"uv")) return GrassCheck::InvalidData;
        if(badNormal(input)) ++damaged;
    }
    if(!damaged) return GrassCheck::Ready;
    using Vector=std::array<double,3>;
    const auto dot=[](const Vector& a,const Vector& b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; };
    const auto magnitude=[](const Vector& v) { return std::max({std::abs(v[0]),std::abs(v[1]),std::abs(v[2])}); };
    const auto unit=[&](Vector& v) {
        const double scale=magnitude(v);
        if(!(scale>0) || !std::isfinite(scale)) return false;
        for(auto& component:v) component/=scale;
        const double length=std::sqrt(dot(v,v));
        for(auto& component:v) component/=length;
        return true;
    };
    struct Work
    {
        std::size_t vertex=0;
        Vector sum{},dominant{},edge{};
        double dominantLength=0,edgeLength=0,summedArea=0;
        std::array<float,3> result{};
    };
    PbrMeshNormalRecovery recovered;
    try
    {
        std::vector<std::uint32_t> mapping(vertices.size(),UINT32_MAX);
        std::vector<Work> work; work.reserve(damaged);
        for(std::size_t vertex=0;vertex<vertices.size();++vertex)
        {
            if(!badNormal(vertices[vertex])) continue;
            Work entry; entry.vertex=vertex;
            mapping[vertex]=static_cast<std::uint32_t>(work.size()); work.push_back(entry);
        }
        for(std::size_t triangle=0;triangle<indices.size();triangle+=3)
        {
            std::array<Vector,3> positions{};
            for(unsigned corner=0;corner<3;++corner)
                for(unsigned component=0;component<3;++component)
                    positions[corner][component]=vertices[indices[triangle+corner]].position[component];
            Vector e1{},e2{};
            for(unsigned component=0;component<3;++component)
            {
                e1[component]=positions[1][component]-positions[0][component];
                e2[component]=positions[2][component]-positions[0][component];
            }
            const Vector face{{e1[1]*e2[2]-e1[2]*e2[1],e1[2]*e2[0]-e1[0]*e2[2],
                e1[0]*e2[1]-e1[1]*e2[0]}};
            const double faceLength=dot(face,face),area=magnitude(face);
            for(unsigned corner=0;corner<3;++corner)
            {
                const auto at=mapping[indices[triangle+corner]];
                if(at==UINT32_MAX) continue;
                auto& entry=work[at];
                for(unsigned component=0;component<3;++component) entry.sum[component]+=face[component];
                entry.summedArea+=area;
                if(faceLength>entry.dominantLength)
                    { entry.dominant=face; entry.dominantLength=faceLength; }
                for(unsigned next=1;next<=2;++next)
                {
                    Vector edge{};
                    for(unsigned component=0;component<3;++component)
                        edge[component]=positions[(corner+next)%3][component]-positions[corner][component];
                    const double length=dot(edge,edge);
                    if(length>entry.edgeLength) { entry.edge=edge; entry.edgeLength=length; }
                }
            }
        }
        for(auto& entry:work)
        {
            Vector normal=entry.sum;
            if(magnitude(normal)<=entry.summedArea*64*std::numeric_limits<double>::epsilon())
                normal=entry.dominant;
            if(unit(normal)) ++recovered.triangleNormals;
            else if(unit(entry.edge))
            {
                unsigned axis=0;
                for(unsigned component=1;component<3;++component)
                    if(std::abs(entry.edge[component])<std::abs(entry.edge[axis])) axis=component;
                normal={}; normal[axis]=1;
                // Projection is invariant to the sign of the edge, so adjacent
                // vertices on the same degenerate line choose a coherent normal.
                const double along=entry.edge[axis];
                for(unsigned component=0;component<3;++component) normal[component]-=entry.edge[component]*along;
                unit(normal); ++recovered.edgeFallbacks;
            }
            else { normal={{0,0,1}}; ++recovered.axisFallbacks; }
            for(unsigned component=0;component<3;++component) entry.result[component]=static_cast<float>(normal[component]);
            ++recovered.repairedNormals;
        }
        // Preserve the original packet until validation and all allocations end.
        for(const auto& entry:work) vertices[entry.vertex].normal=entry.result;
    }
    catch(...) { return GrassCheck::Limit; }
    if(recovery) *recovery=recovered;
    return GrassCheck::Ready;
}

struct PbrMeshTangentRecovery
{
    std::size_t repairedTangents=0,uvTangents=0,edgeFallbacks=0,axisFallbacks=0,repairedSigns=0;
};

// A source mesh can contain an unusable tangent after normalizing a degenerate
// tangent in LLVolume. Recover only those invalid components from the submitted
// geometry; valid tangent bytes, triangle order, and all other attributes stay
// unchanged. Strict snapshot validation still applies after this explicit step.
inline GrassCheck recoverPbrMeshInvalidTangents(std::vector<PbrMeshVertex>& vertices,
    const std::vector<std::uint32_t>& indices,PbrMeshTangentRecovery* recovery=nullptr,
    GrassCaptureDiagnostic* diagnostic=nullptr)
{
    if(recovery) *recovery={};
    if(diagnostic) *diagnostic={};
    if(vertices.empty() || indices.empty()) return GrassCheck::Missing;
    const auto invalid=[&](const char* attribute,std::size_t element,std::size_t component,float value) {
        if(diagnostic) *diagnostic={0,element,component,attribute,value};
        return GrassCheck::InvalidData;
    };
    if(vertices.size()>PbrMeshSnapshot::maxVertices || indices.size()>PbrMeshSnapshot::maxIndices)
        return GrassCheck::Limit;
    if(indices.size()%3)
        return invalid("triangle-index-count",0,0,static_cast<float>(indices.size()));
    for(std::size_t index=0;index<indices.size();++index)
        if(indices[index]>=vertices.size())
            return invalid("index",index,0,static_cast<float>(indices[index]));
    std::size_t damaged=0;
    for(std::size_t vertex=0;vertex<vertices.size();++vertex)
    {
        const auto& input=vertices[vertex];
        const auto finite=[&](const auto& values,const char* attribute) {
            for(std::size_t component=0;component<values.size();++component)
                if(!std::isfinite(values[component]))
                    { invalid(attribute,vertex,component,values[component]); return false; }
            return true;
        };
        if(!finite(input.position,"position") || !finite(input.normal,"normal") || !finite(input.uv,"uv"))
            return GrassCheck::InvalidData;
        if(input.normal[0]==0 && input.normal[1]==0 && input.normal[2]==0)
            return invalid("zero-normal",vertex,0,0);
        bool bad=false;
        for(const auto component:input.tangent) bad|=!std::isfinite(component);
        bad|=input.tangent[0]==0 && input.tangent[1]==0 && input.tangent[2]==0;
        if(bad) ++damaged;
    }
    if(!damaged) return GrassCheck::Ready;
    using Vector=std::array<double,3>;
    const auto dot=[](const Vector& a,const Vector& b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; };
    const auto magnitude=[](const Vector& v) { return std::max({std::abs(v[0]),std::abs(v[1]),std::abs(v[2])}); };
    const auto unit=[&](Vector& v) {
        const double scale=magnitude(v);
        if(!(scale>0) || !std::isfinite(scale)) return false;
        for(auto& component:v) component/=scale;
        const double length=std::sqrt(dot(v,v));
        for(auto& component:v) component/=length;
        return true;
    };
    const auto project=[&](const Vector& value,const Vector& normal) {
        Vector result=value; const double along=dot(value,normal);
        for(unsigned component=0;component<3;++component) result[component]-=normal[component]*along;
        // A parallel edge may leave only roundoff after Gram-Schmidt.
        if(magnitude(result)<=magnitude(value)*64*std::numeric_limits<double>::epsilon()) result={};
        return result;
    };
    struct Work
    {
        std::size_t vertex=0;
        Vector normal{},tangent{},bitangent{},edge{};
        double edgeLength=0;
        std::array<float,4> result{};
        bool badXyz=false,badSign=false;
    };
    PbrMeshTangentRecovery recovered;
    try
    {
        std::vector<std::uint32_t> mapping(vertices.size(),UINT32_MAX);
        std::vector<Work> work; work.reserve(damaged);
        for(std::size_t vertex=0;vertex<vertices.size();++vertex)
        {
            const auto& input=vertices[vertex]; Work entry;
            entry.badXyz=!std::isfinite(input.tangent[0]) || !std::isfinite(input.tangent[1]) ||
                !std::isfinite(input.tangent[2]) ||
                (input.tangent[0]==0 && input.tangent[1]==0 && input.tangent[2]==0);
            entry.badSign=!std::isfinite(input.tangent[3]);
            if(!entry.badXyz && !entry.badSign) continue;
            entry.vertex=vertex; entry.result=input.tangent;
            for(unsigned component=0;component<3;++component) entry.normal[component]=input.normal[component];
            unit(entry.normal);
            mapping[vertex]=static_cast<std::uint32_t>(work.size()); work.push_back(entry);
        }
        for(std::size_t triangle=0;triangle<indices.size();triangle+=3)
        {
            std::array<Vector,3> positions{};
            for(unsigned corner=0;corner<3;++corner)
                for(unsigned component=0;component<3;++component)
                    positions[corner][component]=vertices[indices[triangle+corner]].position[component];
            Vector e1{},e2{},tangent{},bitangent{};
            for(unsigned component=0;component<3;++component)
            {
                e1[component]=positions[1][component]-positions[0][component];
                e2[component]=positions[2][component]-positions[0][component];
            }
            const auto& uv0=vertices[indices[triangle]].uv;
            const auto& uv1=vertices[indices[triangle+1]].uv;
            const auto& uv2=vertices[indices[triangle+2]].uv;
            const double u1=double(uv1[0])-uv0[0],v1=double(uv1[1])-uv0[1];
            const double u2=double(uv2[0])-uv0[0],v2=double(uv2[1])-uv0[1];
            const double determinant=u1*v2-u2*v1;
            if(determinant!=0)
                for(unsigned component=0;component<3;++component)
                {
                    tangent[component]=(e1[component]*v2-e2[component]*v1)/determinant;
                    bitangent[component]=(e2[component]*u1-e1[component]*u2)/determinant;
                }
            for(unsigned corner=0;corner<3;++corner)
            {
                const auto at=mapping[indices[triangle+corner]];
                if(at==UINT32_MAX) continue;
                auto& entry=work[at];
                if(entry.badSign)
                    for(unsigned component=0;component<3;++component) entry.bitangent[component]+=bitangent[component];
                if(!entry.badXyz) continue;
                const auto projected=project(tangent,entry.normal);
                for(unsigned component=0;component<3;++component) entry.tangent[component]+=projected[component];
                for(unsigned next=1;next<=2;++next)
                {
                    Vector edge{};
                    for(unsigned component=0;component<3;++component)
                        edge[component]=positions[(corner+next)%3][component]-positions[corner][component];
                    edge=project(edge,entry.normal); const double length=dot(edge,edge);
                    if(length>entry.edgeLength) { entry.edge=edge; entry.edgeLength=length; }
                }
            }
        }
        for(auto& entry:work)
        {
            if(entry.badXyz)
            {
                if(unit(entry.tangent)) ++recovered.uvTangents;
                else if(unit(entry.edge)) { entry.tangent=entry.edge; ++recovered.edgeFallbacks; }
                else
                {
                    unsigned axis=0;
                    for(unsigned component=1;component<3;++component)
                        if(std::abs(entry.normal[component])<std::abs(entry.normal[axis])) axis=component;
                    Vector basis{}; basis[axis]=1;
                    entry.tangent=project(basis,entry.normal); unit(entry.tangent); ++recovered.axisFallbacks;
                }
                for(unsigned component=0;component<3;++component)
                    entry.result[component]=static_cast<float>(entry.tangent[component]);
            }
            if(entry.badSign)
            {
                Vector tangent{};
                for(unsigned component=0;component<3;++component) tangent[component]=entry.result[component];
                const Vector cross{{entry.normal[1]*tangent[2]-entry.normal[2]*tangent[1],
                    entry.normal[2]*tangent[0]-entry.normal[0]*tangent[2],
                    entry.normal[0]*tangent[1]-entry.normal[1]*tangent[0]}};
                entry.result[3]=dot(cross,entry.bitangent)<0?-1.f:1.f; ++recovered.repairedSigns;
            }
            ++recovered.repairedTangents;
        }
        // Commit only after validation and all allocations/calculations finish.
        for(const auto& entry:work) vertices[entry.vertex].tangent=entry.result;
    }
    catch(...) { return GrassCheck::Limit; }
    if(recovery) *recovery=recovered;
    return GrassCheck::Ready;
}

struct PbrMeshFrameRecovery
{
    PbrMeshNormalRecovery normals;
    PbrMeshTangentRecovery tangents;
    std::size_t parallelTangents=0;
};

// Recover an undefined normal/tangent frame as one atomic capture operation.
// A finite tangent that was parallel to a newly recovered normal cannot define
// a binormal, so reconstruct it too. Previously valid frames remain unchanged.
inline GrassCheck recoverPbrMeshInvalidFrames(std::vector<PbrMeshVertex>& vertices,
    const std::vector<std::uint32_t>& indices,PbrMeshFrameRecovery* recovery=nullptr,
    GrassCaptureDiagnostic* diagnostic=nullptr)
{
    if(recovery) *recovery={};
    if(diagnostic) *diagnostic={};
    const auto badNormal=[](const PbrMeshVertex& vertex) {
        return !std::isfinite(vertex.normal[0]) || !std::isfinite(vertex.normal[1]) ||
            !std::isfinite(vertex.normal[2]) ||
            (vertex.normal[0]==0 && vertex.normal[1]==0 && vertex.normal[2]==0);
    };
    bool needsNormals=false;
    for(const auto& vertex:vertices) if(badNormal(vertex)) { needsNormals=true; break; }
    PbrMeshFrameRecovery recovered;
    if(!needsNormals)
    {
        const auto check=recoverPbrMeshInvalidTangents(vertices,indices,&recovered.tangents,diagnostic);
        if(check==GrassCheck::Ready && recovery) *recovery=recovered;
        return check;
    }
    if(vertices.empty() || indices.empty()) return GrassCheck::Missing;
    if(vertices.size()>PbrMeshSnapshot::maxVertices || indices.size()>PbrMeshSnapshot::maxIndices)
        return GrassCheck::Limit;
    try
    {
        auto candidate=vertices;
        auto check=recoverPbrMeshInvalidNormals(candidate,indices,&recovered.normals,diagnostic);
        if(check!=GrassCheck::Ready) return check;
        for(std::size_t vertex=0;vertex<vertices.size();++vertex)
        {
            if(!badNormal(vertices[vertex])) continue;
            auto& input=candidate[vertex];
            if(!std::isfinite(input.tangent[0]) || !std::isfinite(input.tangent[1]) ||
                !std::isfinite(input.tangent[2])) continue;
            const double scale=std::max({std::abs(double(input.tangent[0])),
                std::abs(double(input.tangent[1])),std::abs(double(input.tangent[2]))});
            if(!(scale>0)) continue;
            std::array<double,3> normal{},tangent{};
            double normalLength=0;
            for(unsigned component=0;component<3;++component)
            {
                normal[component]=input.normal[component]; normalLength+=normal[component]*normal[component];
                tangent[component]=input.tangent[component]/scale;
            }
            normalLength=std::sqrt(normalLength);
            double along=0;
            for(unsigned component=0;component<3;++component)
                { normal[component]/=normalLength; along+=normal[component]*tangent[component]; }
            double projectedMagnitude=0;
            for(unsigned component=0;component<3;++component)
                projectedMagnitude=std::max(projectedMagnitude,std::abs(tangent[component]-normal[component]*along));
            // Recovered normals and the shader basis are float values. A
            // double residual can be nonzero while their float cross is zero.
            if(projectedMagnitude<=64*std::numeric_limits<float>::epsilon())
            {
                input.tangent[0]=input.tangent[1]=input.tangent[2]=0;
                ++recovered.parallelTangents;
            }
        }
        check=recoverPbrMeshInvalidTangents(candidate,indices,&recovered.tangents,diagnostic);
        if(check!=GrassCheck::Ready) return check;
        vertices=std::move(candidate);
    }
    catch(...) { return GrassCheck::Limit; }
    if(recovery) *recovery=recovered;
    return GrassCheck::Ready;
}
}
