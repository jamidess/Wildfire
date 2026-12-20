// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Caller-list PBR opaque/mask geometry for a native probe source eye.
#pragma once

#include "firedodo_native_pbr_mesh_pipeline.h"
#include "firedodo_native_pbr_mesh_resources.h"
#include "firedodo_native_probe_simple_geometry.h"
#include "firedodo_native_probe_legacy_geometry.h"
#include "firedodo_native_probe_bump_geometry.h"
#include "firedodo_native_probe_environment_geometry.h"
#include "firedodo_native_terrain_targets.h"
#include "firedodo_native_terrain_deferred_scene.h"

#include <array>
#include <cstring>
#include <new>
#include <string>
#include <vector>

namespace firedodo_native
{
// An observed empty material family is distinct from an omitted invocation.
// Empty families carry default geometry/view; a nonempty family owns all of
// its source-eye transforms and material assets independently of the caller.
struct ProbePbrGeometryBatch
{
    PbrMeshMode mode=PbrMeshMode::Opaque;
    bool observed=false;
    PbrMeshSnapshot geometry;
    GrassFrameView view;
};

inline bool probePbrGeometryInputEmpty(const PbrMeshSnapshot& geometry,const GrassFrameView& view)
{
    const auto& id=geometry.identity();
    return !id.frame && !id.epoch && !id.resource && !id.revision &&
        geometry.vertices().empty() && geometry.indices().empty() && geometry.draws().empty() &&
        geometry.textures().empty() && !view.width && !view.height && view.matrices.empty() &&
        view.clear==std::array<float,4>{};
}

// One-use owner of original geometry, material assets, source-eye transforms
// and their native G-buffer. It records on the producer's DIRECT list and owns
// no queue, command context, submission or wait. The containing producer must
// retain this entire owner through its authoritative submission fence, even
// when a later recording stage fails or the source generation is canceled.
class ProbePbrGeometryFrame
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    struct BatchInput
    {
        PbrMeshMode mode=PbrMeshMode::Opaque;
        bool observed=false;
        const PbrMeshSnapshot* geometry=nullptr;
        const GrassFrameView* view=nullptr;
    };
    struct BatchResources
    {
        PbrMeshResourceSet resources;
        Com<ID3D12Resource> constants,skinPalette;
        std::vector<UINT64> skinOffsets;
    };
    Com<ID3D12Device> mDevice;
    Com<ID3D12GraphicsCommandList> mList;
    std::vector<ProbePbrGeometryBatch> mBatches;
    std::vector<BatchResources> mBatchResources;
    std::vector<ProbeSimpleGeometryBatch> mSimpleBatches;
    std::vector<ProbeSimpleGeometryResources> mSimpleResources;
    ProbeLegacyGeometryBatch mLegacyBatch;
    ProbeLegacyGeometryResources mLegacyResources;
    ProbeBumpGeometryBatch mBumpBatch;
    ProbeBumpGeometryResources mBumpResources;
    ProbeEnvironmentBatch mEnvironmentBatch;
    ProbeEnvironmentGeometryResources mEnvironmentResources;
    Frame mFrame;
    Extent mExtent;
    TerrainPipelineConfig mConfig;
    PbrMeshGraphicsPipeline mPipeline;
    TerrainTargetSet mTargets;
    TerrainOutputSnapshot mSnapshot;
    TerrainSceneInput mInput;
    TerrainDeferredSceneFrame mDeferred;
    bool mAttempted=false,mRecorded=false;

    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
    static HRESULT upload(ID3D12Device* device,const void* data,UINT64 bytes,
        Com<ID3D12Resource>& output)
    {
        if(!data || !bytes)return E_INVALIDARG;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=bytes;desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output));
        if(FAILED(hr))return hr;
        void* mapped=nullptr;const D3D12_RANGE empty{0,0};
        hr=output->Map(0,&empty,&mapped);if(FAILED(hr))return hr;
        std::memcpy(mapped,data,static_cast<std::size_t>(bytes));
        const D3D12_RANGE written{0,static_cast<SIZE_T>(bytes)};
        output->Unmap(0,&written);return S_OK;
    }
    static HRESULT validateInputs(const BatchInput* batches,std::size_t count,
        Frame frame,Extent extent,std::string* diagnostics,bool allowEmpty=false)
    {
        const auto fail=[&](const char* stage) {
            if(diagnostics)*diagnostics=stage;return E_INVALIDARG;
        };
        if(!frame.valid() || frame.number==invalidCompletion || !extent.valid() || !batches ||
            !count || count>2)
            return fail("probe-pbr-geometry-batch-frame-extent");
        if(count==2 && (batches[0].mode!=PbrMeshMode::Opaque || batches[1].mode!=PbrMeshMode::AlphaMask))
            return fail("probe-pbr-geometry-batch-order");
        const GrassFrameView* firstView=nullptr;
        for(std::size_t batchIndex=0;batchIndex<count;++batchIndex)
        {
            const auto& batch=batches[batchIndex];
            if(!batch.observed || !validPbrMeshMode(batch.mode) || !batch.geometry || !batch.view)
                return fail("probe-pbr-geometry-batch-admission");
            const auto& source=*batch.geometry;const auto& view=*batch.view;
            if(probePbrGeometryInputEmpty(source,view))continue;
            if(!source.ready() || source.mode()!=batch.mode || source.identity().frame!=frame.number ||
                !view.valid(source.draws().size()) || view.width!=extent.width || view.height!=extent.height)
                return fail("probe-pbr-geometry-source-frame-view");
            if(firstView && firstView->clear!=view.clear)
                return fail("probe-pbr-geometry-batch-clear");
            if(!firstView)firstView=&view;
            for(std::size_t index=0;index<source.draws().size();++index)
            {
                const auto& draw=source.draws()[index];const auto& palette=view.matrices[index].skin.joints;
                if(draw.skinned!=!palette.empty())return fail("probe-pbr-geometry-skin-palette");
                if(draw.firstVertex>source.vertices().size() ||
                    draw.vertexCount>source.vertices().size()-draw.firstVertex)
                    return fail("probe-pbr-geometry-vertex-range");
                if(draw.skinned)for(std::size_t vertex=draw.firstVertex;
                    vertex<static_cast<std::size_t>(draw.firstVertex)+draw.vertexCount;++vertex)
                    if(!validSkinWeights(source.vertices()[vertex].weights,palette.size()))
                        return fail("probe-pbr-geometry-skin-weights");
            }
        }
        // The bounded contribution currently requires actual PBR geometry.
        // Two observed empty families do not imply a clear-only scene source.
        if(!firstView && !allowEmpty)return fail("probe-pbr-geometry-batches-empty");
        return S_OK;
    }
    static std::array<BatchInput,2> inputs(const std::vector<ProbePbrGeometryBatch>& batches)
    {
        std::array<BatchInput,2> result{};
        for(std::size_t index=0;index<batches.size() && index<result.size();++index)
            result[index]={batches[index].mode,batches[index].observed,&batches[index].geometry,&batches[index].view};
        return result;
    }
    HRESULT prepareBatch(ID3D12Device* device,const ProbePbrGeometryBatch& batch,BatchResources& resources)
    {
        const auto& source=batch.geometry;const auto& view=batch.view;
        if(!source.ready())return S_OK;
        HRESULT hr=resources.resources.create(device,source);if(FAILED(hr))return hr;
        std::vector<std::uint8_t> constants(source.draws().size()*PbrMeshDrawConstants::stride,0);
        for(std::size_t index=0;index<source.draws().size();++index)
        {
            const PbrMeshDrawConstants data(view.matrices[index],source.draws()[index]);
            std::memcpy(constants.data()+index*PbrMeshDrawConstants::stride,data.data.data(),sizeof(data.data));
        }
        hr=upload(device,constants.data(),constants.size(),resources.constants);if(FAILED(hr))return hr;
        // Preserve the established static identity row and complete rigged
        // palettes, with exactly the original PbrMeshRenderer offsets.
        std::vector<std::array<float,12>> joints{{{1,0,0,0, 0,1,0,0, 0,0,1,0}}};
        resources.skinOffsets.resize(source.draws().size(),0);
        for(std::size_t index=0;index<source.draws().size();++index)
        {
            const auto& palette=view.matrices[index].skin.joints;if(palette.empty())continue;
            resources.skinOffsets[index]=joints.size()*sizeof(joints[0]);
            joints.insert(joints.end(),palette.begin(),palette.end());
        }
        return upload(device,joints.data(),joints.size()*sizeof(joints[0]),resources.skinPalette);
    }
    HRESULT recordInternal(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const BatchInput* batches,std::size_t count,Frame frame,Extent extent,std::string* diagnostics,
        const std::vector<ProbeSimpleGeometryBatch>* simple=nullptr,
        const ProbeLegacyGeometryBatch* legacy=nullptr,const ProbeBumpGeometryBatch* bump=nullptr,
        const ProbeEnvironmentBatch* environment=nullptr)
    {
        const auto fail=[&](HRESULT hr,const char* stage) {
            if(diagnostics)*diagnostics=std::string(stage)+
                (diagnostics->empty()?std::string{}:std::string(": ")+*diagnostics);
            return hr;
        };
        if(mAttempted)return fail(E_UNEXPECTED,"probe-pbr-geometry-already-attempted");
        if(!device || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT)
            return fail(E_INVALIDARG,"probe-pbr-geometry-device-list");
        HRESULT hr=validateInputs(batches,count,frame,extent,diagnostics,
            simple!=nullptr || legacy!=nullptr || bump!=nullptr || environment!=nullptr);
        if(FAILED(hr))return hr;
        Com<IUnknown> identity,listIdentity;Com<ID3D12Device> listDevice;
        hr=device->QueryInterface(IID_PPV_ARGS(&identity));
        if(FAILED(hr))return fail(hr,"probe-pbr-geometry-device-identity");
        hr=list->GetDevice(IID_PPV_ARGS(&listDevice));
        if(FAILED(hr))return fail(hr,"probe-pbr-geometry-list-device");
        hr=listDevice.As(&listIdentity);
        if(FAILED(hr) || identity.Get()!=listIdentity.Get())
            return fail(E_INVALIDARG,"probe-pbr-geometry-list-device-identity");
        // All caller/list/frame/pose admission precedes resource creation and
        // commands. CPU ownership is independent of the caller's next face.
        mAttempted=true;mDevice=device;mList=list;mBatches.resize(count);mBatchResources.resize(count);
        for(std::size_t index=0;index<count;++index)
        {
            mBatches[index].mode=batches[index].mode;mBatches[index].observed=batches[index].observed;
            mBatches[index].geometry=*batches[index].geometry;mBatches[index].view=*batches[index].view;
        }
        if(simple){mSimpleBatches=*simple;mSimpleResources.resize(mSimpleBatches.size());}
        if(legacy)mLegacyBatch=*legacy;
        if(bump)mBumpBatch=*bump;
        if(environment)mEnvironmentBatch=*environment;
        mFrame=frame;mExtent=extent;mConfig.layout=CloudTargetLayout::ViewerHDR;
        mConfig.emissive=true;
        hr=mPipeline.create(device,mConfig,diagnostics);
        if(FAILED(hr))return fail(hr,"probe-pbr-geometry-pipeline");
        for(std::size_t index=0;index<count;++index)
        {
            hr=prepareBatch(device,mBatches[index],mBatchResources[index]);
            if(FAILED(hr))return fail(hr,"probe-pbr-geometry-batch-resources");
        }
        for(std::size_t index=0;index<mSimpleBatches.size();++index)
        {
            hr=mSimpleResources[index].create(device,mConfig,mSimpleBatches[index],diagnostics);
            if(FAILED(hr))return fail(hr,"probe-simple-geometry-batch-resources");
        }
        if(legacy)
        {
            hr=mLegacyResources.create(device,mConfig,mLegacyBatch,diagnostics);
            if(FAILED(hr))return fail(hr,"probe-legacy-geometry-batch-resources");
        }
        if(bump)
        {
            hr=mBumpResources.create(device,mConfig,mBumpBatch,diagnostics);
            if(FAILED(hr))return fail(hr,"probe-bump-geometry-batch-resources");
        }
        if(environment)
        {
            hr=mEnvironmentResources.create(device,mConfig,mEnvironmentBatch,diagnostics);
            if(FAILED(hr))return fail(hr,"probe-environment-geometry-batch-resources");
        }
        const auto& clear=view().clear;
        hr=mTargets.prepare(device,mConfig,extent.width,extent.height,
            DXGI_FORMAT_D32_FLOAT,&clear);
        if(FAILED(hr))return fail(hr,"probe-pbr-geometry-targets");
        std::array<ID3D12Resource*,5> planes{};
        for(unsigned index=0;index<planes.size();++index)planes[index]=mTargets.resource(index);
        hr=mSnapshot.create(device,mConfig,planes.data(),static_cast<unsigned>(planes.size()));
        if(FAILED(hr))return fail(hr,"probe-pbr-geometry-snapshot-create");

        D3D12_CPU_DESCRIPTOR_HANDLE handles[4]{};
        for(unsigned index=0;index<4;++index)
        {
            handles[index]=mTargets.rtv(index);
            list->ClearRenderTargetView(handles[index],clear.data(),0,nullptr);
        }
        const auto dsv=mTargets.dsv();
        list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
        list->OMSetRenderTargets(4,handles,FALSE,&dsv);
        list->SetGraphicsRootSignature(mPipeline.root());
        const D3D12_VIEWPORT viewport{0,0,float(extent.width),float(extent.height),0,1};
        const D3D12_RECT scissor{0,0,LONG(extent.width),LONG(extent.height)};
        list->RSSetViewports(1,&viewport);list->RSSetScissorRects(1,&scissor);
        // Stock deferred pool order: Simple opaque, BUMP static/rigged, legacy
        // material passes, PBR opaque, terrain, grass, PBR mask, tree, Simple
        // mask. Existing callers omit environment families and retain their
        // exact original order and depth generation.
        if(simple && !mSimpleResources[0].record(list))
            return fail(E_UNEXPECTED,"probe-simple-opaque-geometry-upload-record");
        if(bump && !mBumpResources.record(list))
            return fail(E_UNEXPECTED,"probe-bump-geometry-upload-record");
        if(legacy && !mLegacyResources.record(list))
            return fail(E_UNEXPECTED,"probe-legacy-geometry-upload-record");
        // Both material families draw into this one G-buffer. Alpha discard
        // leaves prior opaque color and depth intact; LESS_EQUAL preserves the
        // original later mask winner at equal depth. Never clear between them.
        for(std::size_t batchIndex=0;batchIndex<count;++batchIndex)
        {
            const auto& source=mBatches[batchIndex].geometry;auto& resources=mBatchResources[batchIndex];
            if(source.ready())
            {
                list->SetGraphicsRootSignature(mPipeline.root());
                if(!resources.resources.recordUploads(list))return fail(E_UNEXPECTED,"probe-pbr-geometry-upload-record");
                ID3D12DescriptorHeap* heaps[]{resources.resources.srvHeap(),resources.resources.samplerHeap()};
                list->SetDescriptorHeaps(2,heaps);
                list->SetGraphicsRootDescriptorTable(PbrMeshGraphicsPipeline::samplerRoot,resources.resources.sampler());
                for(std::size_t index=0;index<source.draws().size();++index)
                {
                    const auto& draw=source.draws()[index];
                    list->SetPipelineState(mPipeline.pipeline(draw.material.doubleSided));
                    list->SetGraphicsRootConstantBufferView(PbrMeshGraphicsPipeline::constantRoot,
                        resources.constants->GetGPUVirtualAddress()+index*PbrMeshDrawConstants::stride);
                    list->SetGraphicsRootDescriptorTable(PbrMeshGraphicsPipeline::textureRoot,
                        resources.resources.srv(static_cast<unsigned>(index)));
                    list->SetGraphicsRootShaderResourceView(PbrMeshGraphicsPipeline::skinRoot,
                        resources.skinPalette->GetGPUVirtualAddress()+resources.skinOffsets[index]);
                    list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
                }
            }
            // These callbacks also run when the adjacent PBR family is an
            // explicit empty invocation, including a terrain/sky-only eye.
            if(environment && batchIndex==0 && (!mEnvironmentResources.recordTerrain(list) ||
                !mEnvironmentResources.recordGrass(list)))return fail(E_UNEXPECTED,"probe-environment-terrain-grass-record");
            if(environment && batchIndex==1 && !mEnvironmentResources.recordTrees(list))
                return fail(E_UNEXPECTED,"probe-environment-tree-record");
        }
        if(simple && !mSimpleResources[1].record(list))
            return fail(E_UNEXPECTED,"probe-simple-mask-geometry-upload-record");
        for(unsigned index=0;index<planes.size();++index)
            transition(list,planes[index],index==4?D3D12_RESOURCE_STATE_DEPTH_WRITE:
                D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        hr=mSnapshot.record(list,planes.data(),static_cast<unsigned>(planes.size()));
        if(FAILED(hr))return fail(hr,"probe-pbr-geometry-snapshot-record");
        std::uint32_t coverage=Coverage::Opaque;
        if(!simple)coverage|=Coverage::Pbr;
        for(const auto& batch:mBatches)
        {
            if(simple && batch.geometry.ready())coverage|=Coverage::Pbr;
            if(batch.mode==PbrMeshMode::AlphaMask && (!simple || batch.geometry.ready()))coverage|=Coverage::Alpha;
        }
        for(const auto& batch:mSimpleBatches)
            if(batch.mode==TexturedMeshMode::AlphaMask && batch.geometry.ready())coverage|=Coverage::Alpha;
        if(mLegacyBatch.geometry.hasAlphaMask())coverage|=Coverage::Alpha;
        if(mBumpBatch.geometry.hasAlphaMask())coverage|=Coverage::Alpha;
        if(environment)
        {
            for(const auto& terrain:mEnvironmentBatch.terrain)
                if(terrain.snapshot.hasPbrMaterials())coverage|=Coverage::Pbr;
            if(!mEnvironmentBatch.grass.empty() || !mEnvironmentBatch.trees.empty())coverage|=Coverage::Alpha;
        }
        if(!mInput.bind(mSnapshot,frame,extent,coverage))
            return fail(E_INVALIDARG,"probe-pbr-geometry-deferred-input");
        hr=mDeferred.record(device,list,mInput);
        if(FAILED(hr))return fail(hr,"probe-pbr-geometry-deferred-record");
        mRecorded=true;return S_OK;
    }
public:
    ProbePbrGeometryFrame()=default;
    ProbePbrGeometryFrame(const ProbePbrGeometryFrame&)=delete;
    ProbePbrGeometryFrame& operator=(const ProbePbrGeometryFrame&)=delete;
    // TerrainSceneInput points at this owner's snapshot; keep its address
    // stable throughout producer recording and retirement.
    ProbePbrGeometryFrame(ProbePbrGeometryFrame&&)=delete;
    ProbePbrGeometryFrame& operator=(ProbePbrGeometryFrame&&)=delete;
    static HRESULT validate(const PbrMeshSnapshot& source,const GrassFrameView& view,
        Frame frame,Extent extent,std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();
        const BatchInput batch{source.mode(),true,&source,&view};
        return validateInputs(&batch,1,frame,extent,diagnostics);
    }
    static HRESULT validateBatches(const std::vector<ProbePbrGeometryBatch>& batches,
        Frame frame,Extent extent,std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();const auto batchInputs=inputs(batches);
        return validateInputs(batchInputs.data(),batches.size(),frame,extent,diagnostics);
    }
    static HRESULT validateMixed(const std::vector<ProbePbrGeometryBatch>& batches,
        const std::vector<ProbeSimpleGeometryBatch>& simple,Frame frame,Extent extent,
        std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();
        const auto fail=[&](const char* stage) {
            if(diagnostics)*diagnostics=stage;return E_INVALIDARG;
        };
        if(batches.size()!=2)return fail("probe-mixed-geometry-pbr-count");
        const auto batchInputs=inputs(batches);
        HRESULT hr=validateInputs(batchInputs.data(),batches.size(),frame,extent,diagnostics,true);
        if(FAILED(hr))return hr;
        hr=validateProbeSimpleGeometryBatches(simple,frame,extent,diagnostics);if(FAILED(hr))return hr;
        const GrassFrameView* firstView=nullptr;
        const auto accept=[&](const auto& family) {
            for(const auto& batch:family)if(batch.geometry.ready())
            {
                if(firstView && firstView->clear!=batch.view.clear)return false;
                if(!firstView)firstView=&batch.view;
            }
            return true;
        };
        if(!accept(batches) || !accept(simple))return fail("probe-mixed-geometry-batch-clear");
        if(!firstView)return fail("probe-mixed-geometry-batches-empty");
        return S_OK;
    }
    static HRESULT validateMaterialScene(const std::vector<ProbePbrGeometryBatch>& batches,
        const std::vector<ProbeSimpleGeometryBatch>& simple,const ProbeLegacyGeometryBatch& legacy,
        Frame frame,Extent extent,std::string* diagnostics=nullptr,bool allowAllEmpty=false)
    {
        if(diagnostics)diagnostics->clear();
        const auto fail=[&](const char* stage) {
            if(diagnostics)*diagnostics=stage;return E_INVALIDARG;
        };
        if(batches.size()!=2)return fail("probe-material-geometry-pbr-count");
        const auto batchInputs=inputs(batches);
        HRESULT hr=validateInputs(batchInputs.data(),batches.size(),frame,extent,diagnostics,true);
        if(FAILED(hr))return hr;
        hr=validateProbeSimpleGeometryBatches(simple,frame,extent,diagnostics);if(FAILED(hr))return hr;
        hr=validateProbeLegacyGeometryBatch(legacy,frame,extent,diagnostics);if(FAILED(hr))return hr;
        const GrassFrameView* firstView=nullptr;
        const auto accept=[&](const auto& family) {
            for(const auto& batch:family)if(batch.geometry.ready())
            {
                if(firstView && firstView->clear!=batch.view.clear)return false;
                if(!firstView)firstView=&batch.view;
            }
            return true;
        };
        if(!accept(batches) || !accept(simple))return fail("probe-material-geometry-batch-clear");
        if(legacy.geometry.ready())
        {
            if(firstView && firstView->clear!=legacy.view.clear)return fail("probe-material-geometry-batch-clear");
            if(!firstView)firstView=&legacy.view;
        }
        // A post-only source may request a clear G-buffer after separately
        // proving actual forward draws. Existing material callers stay strict.
        if(!firstView && !allowAllEmpty)return fail("probe-material-geometry-batches-empty");
        return S_OK;
    }
    static HRESULT validateBumpScene(const std::vector<ProbePbrGeometryBatch>& batches,
        const std::vector<ProbeSimpleGeometryBatch>& simple,const ProbeLegacyGeometryBatch& legacy,
        const ProbeBumpGeometryBatch& bump,Frame frame,Extent extent,
        std::string* diagnostics=nullptr,bool allowAllEmpty=false)
    {
        HRESULT hr=validateMaterialScene(batches,simple,legacy,frame,extent,diagnostics,true);
        if(FAILED(hr))return hr;
        hr=validateProbeBumpGeometryBatch(bump,frame,extent,diagnostics);if(FAILED(hr))return hr;
        const GrassFrameView* firstView=nullptr;
        for(const auto& batch:batches)if(batch.geometry.ready()){firstView=&batch.view;break;}
        if(!firstView)for(const auto& batch:simple)if(batch.geometry.ready()){firstView=&batch.view;break;}
        if(!firstView && legacy.geometry.ready())firstView=&legacy.view;
        if(bump.geometry.ready())
        {
            if(firstView && firstView->clear!=bump.view.clear)
            {if(diagnostics)*diagnostics="probe-bump-geometry-batch-clear";return E_INVALIDARG;}
            if(!firstView)firstView=&bump.view;
        }
        if(!firstView && !allowAllEmpty)
        {if(diagnostics)*diagnostics="probe-bump-geometry-batches-empty";return E_INVALIDARG;}
        return S_OK;
    }
    static HRESULT validateEnvironmentScene(const std::vector<ProbePbrGeometryBatch>& batches,
        const std::vector<ProbeSimpleGeometryBatch>& simple,const ProbeLegacyGeometryBatch& legacy,
        const ProbeBumpGeometryBatch& bump,const ProbeEnvironmentBatch& environment,Frame frame,Extent extent,
        std::string* diagnostics=nullptr,bool allowAllEmpty=false)
    {
        HRESULT hr=validateBumpScene(batches,simple,legacy,bump,frame,extent,diagnostics,true);
        if(FAILED(hr))return hr;
        if(!probeEnvironmentWorldGeometryValid(environment,frame.number,extent,diagnostics))return E_INVALIDARG;
        const auto fail=[&](const char* stage){if(diagnostics)*diagnostics=stage;return E_INVALIDARG;};
        bool objectDraws=legacy.geometry.ready() || bump.geometry.ready();
        for(const auto& batch:batches)if(batch.geometry.ready())
        {objectDraws=true;if(batch.view.clear!=std::array<float,4>{})return fail("probe-environment-pbr-clear");}
        for(const auto& batch:simple)if(batch.geometry.ready())
        {objectDraws=true;if(batch.view.clear!=std::array<float,4>{})return fail("probe-environment-simple-clear");}
        if((legacy.geometry.ready() && legacy.view.clear!=std::array<float,4>{}) ||
            (bump.geometry.ready() && bump.view.clear!=std::array<float,4>{}))
            return fail("probe-environment-material-clear");
        if(!allowAllEmpty && !objectDraws && !probeEnvironmentDrawCount(environment))
            return fail("probe-environment-geometry-batches-empty");
        // The producer additionally validates sky census/phase/projection
        // against its exact face observation before admitting the packet.
        return S_OK;
    }
    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const PbrMeshSnapshot& source,const GrassFrameView& view,Frame frame,Extent extent,
        std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();
        const BatchInput batch{source.mode(),true,&source,&view};
        try{return recordInternal(device,list,&batch,1,frame,extent,diagnostics);}
        catch(const std::bad_alloc&)
        { if(diagnostics)*diagnostics="probe-pbr-geometry-allocation";return E_OUTOFMEMORY; }
    }
    HRESULT recordBatches(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const std::vector<ProbePbrGeometryBatch>& batches,Frame frame,Extent extent,
        std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();
        const auto batchInputs=inputs(batches);
        try{return recordInternal(device,list,batchInputs.data(),batches.size(),frame,extent,diagnostics);}
        catch(const std::bad_alloc&)
        {if(diagnostics)*diagnostics="probe-pbr-geometry-allocation";return E_OUTOFMEMORY;}
    }
    HRESULT recordMixed(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const std::vector<ProbePbrGeometryBatch>& batches,const std::vector<ProbeSimpleGeometryBatch>& simple,
        Frame frame,Extent extent,std::string* diagnostics=nullptr)
    {
        if(diagnostics)diagnostics->clear();
        const HRESULT hr=validateMixed(batches,simple,frame,extent,diagnostics);if(FAILED(hr))return hr;
        const auto batchInputs=inputs(batches);
        try{return recordInternal(device,list,batchInputs.data(),batches.size(),frame,extent,diagnostics,&simple);}
        catch(const std::bad_alloc&)
        {if(diagnostics)*diagnostics="probe-mixed-geometry-allocation";return E_OUTOFMEMORY;}
    }
    HRESULT recordMaterialScene(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const std::vector<ProbePbrGeometryBatch>& batches,const std::vector<ProbeSimpleGeometryBatch>& simple,
        const ProbeLegacyGeometryBatch& legacy,Frame frame,Extent extent,std::string* diagnostics=nullptr,
        bool allowAllEmpty=false)
    {
        if(diagnostics)diagnostics->clear();
        const HRESULT hr=validateMaterialScene(batches,simple,legacy,frame,extent,diagnostics,allowAllEmpty);
        if(FAILED(hr))return hr;
        const auto batchInputs=inputs(batches);
        try{return recordInternal(device,list,batchInputs.data(),batches.size(),frame,extent,diagnostics,&simple,&legacy);}
        catch(const std::bad_alloc&)
        {if(diagnostics)*diagnostics="probe-material-geometry-allocation";return E_OUTOFMEMORY;}
    }
    HRESULT recordBumpScene(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const std::vector<ProbePbrGeometryBatch>& batches,const std::vector<ProbeSimpleGeometryBatch>& simple,
        const ProbeLegacyGeometryBatch& legacy,const ProbeBumpGeometryBatch& bump,
        Frame frame,Extent extent,std::string* diagnostics=nullptr,bool allowAllEmpty=false)
    {
        if(diagnostics)diagnostics->clear();
        const HRESULT hr=validateBumpScene(batches,simple,legacy,bump,frame,extent,diagnostics,allowAllEmpty);
        if(FAILED(hr))return hr;
        const auto batchInputs=inputs(batches);
        try{return recordInternal(device,list,batchInputs.data(),batches.size(),frame,extent,diagnostics,&simple,&legacy,&bump);}
        catch(const std::bad_alloc&)
        {if(diagnostics)*diagnostics="probe-bump-geometry-allocation";return E_OUTOFMEMORY;}
    }
    HRESULT recordEnvironmentScene(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const std::vector<ProbePbrGeometryBatch>& batches,const std::vector<ProbeSimpleGeometryBatch>& simple,
        const ProbeLegacyGeometryBatch& legacy,const ProbeBumpGeometryBatch& bump,
        const ProbeEnvironmentBatch& environment,Frame frame,Extent extent,std::string* diagnostics=nullptr,
        bool allowAllEmpty=false)
    {
        if(diagnostics)diagnostics->clear();
        const HRESULT hr=validateEnvironmentScene(batches,simple,legacy,bump,environment,frame,extent,diagnostics,allowAllEmpty);
        if(FAILED(hr))return hr;
        const auto batchInputs=inputs(batches);
        try{return recordInternal(device,list,batchInputs.data(),batches.size(),frame,extent,diagnostics,
            &simple,&legacy,&bump,&environment);}
        catch(const std::bad_alloc&)
        {if(diagnostics)*diagnostics="probe-environment-geometry-allocation";return E_OUTOFMEMORY;}
    }
    bool attempted() const {return mAttempted;}
    bool recorded() const {return mRecorded;}
    const TerrainDeferredSceneFrame& deferred() const {return mDeferred;}
    const std::vector<ProbePbrGeometryBatch>& batches() const {return mBatches;}
    const std::vector<ProbeSimpleGeometryBatch>& simpleBatches() const {return mSimpleBatches;}
    const ProbeLegacyGeometryBatch& legacyBatch() const {return mLegacyBatch;}
    const ProbeBumpGeometryBatch& bumpBatch() const {return mBumpBatch;}
    const ProbeEnvironmentBatch& environmentBatch() const {return mEnvironmentBatch;}
    // Preserve the legacy first-geometry accessors, including mask-only input.
    const PbrMeshSnapshot& source() const
    {
        for(const auto& batch:mBatches)if(batch.geometry.ready())return batch.geometry;
        static const PbrMeshSnapshot empty;return empty;
    }
    const GrassFrameView& view() const
    {
        for(const auto& batch:mBatches)if(batch.geometry.ready())return batch.view;
        for(const auto& batch:mSimpleBatches)if(batch.geometry.ready())return batch.view;
        if(mLegacyBatch.geometry.ready())return mLegacyBatch.view;
        if(mBumpBatch.geometry.ready())return mBumpBatch.view;
        static const GrassFrameView empty;return empty;
    }
    const Frame& frame() const {return mFrame;}
    Extent extent() const {return mExtent;}
};
}
