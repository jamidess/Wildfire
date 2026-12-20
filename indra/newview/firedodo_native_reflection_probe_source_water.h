// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_reflection_probe_source_scene.h"
#include "firedodo_native_reflection_probe_water_checkpoint.h"
#include "firedodo_native_water_scene_recorder.h"
#include "firedodo_native_terrain_compose.h"

namespace firedodo_native
{
// All source-water images are produced on the caller's native list. Original
// normal assets and observed scalar probe-volume metadata are the only uploads.
// No native queue submission, CPU wait, scene readback or imported cube bank.
class DefaultProbeSourceWater final:public ReflectionProbeSourceWaterRecording
{
    std::shared_ptr<WaterExclusionRenderer> mExclusion;
    ReflectionProbeWaterCheckpoint mCheckpoint;
    std::vector<std::unique_ptr<NativeWaterSceneRecorder>> mWater;
    std::vector<std::unique_ptr<WaterSceneComposer>> mComposers;
    ReflectionProbeGpuSourceInputs mEnvironment;
    bool mAttempted=false,mRecorded=false;
public:
    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const ReflectionProbeSourceScene& source,const ReflectionProbeGpuSourceInputs& environment,
        ID3D12Resource* color,ID3D12Resource* depth) override
    {
        if(mAttempted)return E_UNEXPECTED;
        if(!device || !list || !environment.matchesDevice(device) ||
            !environment.matchesIdentity(source.identity) || !color || !depth ||
            environment.aliases(color) || environment.aliases(depth))return E_INVALIDARG;
        mAttempted=true;mEnvironment=environment;
        if(source.water.empty()){mRecorded=true;return S_OK;}
        if(!source.waterCopySampling.captured || source.waterCopySampling.depthUnused ||
            !source.waterSampling.captured || !source.exclusion.ready() ||
            !reflectionProbeSourceSameExtent(source.waterCheckpointExtent,source.exclusionExtent))return E_INVALIDARG;
        if(source.defaultProbeInfluence.index[1]!=-1 || source.defaultProbeInfluence.index[2]!=0 ||
            !source.defaultProbeInfluence.neighbors.empty())return E_INVALIDARG;
        for(const auto& batch:source.water)
            if(batch.snapshot.parameters().underwater ? !batch.camera.empty() :
                (!batch.camera.matches(batch.snapshot.identity().frame,batch.snapshot.identity().revision) ||
                    !batch.camera.matchesProjectionGL(source.observation.projection)))return E_INVALIDARG;
        mExclusion=std::make_shared<WaterExclusionRenderer>();
        HRESULT hr=mExclusion->create(device,source.exclusion);if(FAILED(hr))return hr;
        hr=mCheckpoint.create(device,source.observation.extent,source.waterCheckpointExtent,
            source.waterCopySampling);if(FAILED(hr))return hr;
        // Stock copies the opaque scene once, before the water draw batches.
        hr=mExclusion->record(list);if(FAILED(hr))return hr;
        hr=mCheckpoint.record(list,color,depth);if(FAILED(hr))return hr;
        for(const auto& batch:source.water)
        {
            const auto& identity=batch.snapshot.identity();
            WaterProbeArraySnapshot local;
            const Id nativeResource=environment.radiance.info().resource;
            if(local.captureEmpty(identity.frame,identity.revision,nativeResource,1)!=WaterProbeArrayCheck::Ready)
                return E_INVALIDARG;
            // Only the binding index changes. Sphere, fade, z-near, priorities
            // and phase weights originate in the actual source scalar UBO.
            auto influence=source.defaultProbeInfluence;
            influence.index[0]=0;
            if(influence.parameters[0]!=environment.irradianceScale ||
                influence.parameters[1]!=environment.radianceScale)return E_INVALIDARG;
            WaterProbeVolumeSnapshot volume;
            std::array<std::int32_t,WaterProbeVolumeSnapshot::bucketCount> buckets{};
            buckets.fill(1);
            if(volume.capture(identity.frame,identity.revision,nativeResource,1,{influence},buckets)!=WaterProbeVolumeCheck::Ready)
                return E_INVALIDARG;
            NativeWaterSceneInputs inputs;
            hr=inputs.captureProbeCheckpoint(device,identity.frame,identity.revision,
                source.observation.extent,source.waterCheckpointExtent,mExclusion->texture(),source.waterSampling);
            if(FAILED(hr))return hr;
            auto water=std::make_unique<NativeWaterSceneRecorder>();
            TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;
            config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
            if(batch.snapshot.parameters().underwater)
                hr=water->create(device,config,batch.snapshot,batch.view,inputs);
            else hr=water->create(device,config,batch.snapshot,batch.view,inputs,nullptr,&batch.lighting,
                nullptr,&local,&volume,true,nullptr,nullptr,false,nullptr,nullptr,false,nullptr,&mEnvironment,&batch.camera);
            if(FAILED(hr))return hr;
            auto composer=std::make_unique<WaterSceneComposer>();hr=composer->create(device);if(FAILED(hr))return hr;
            // Retain before recording: even a later error must not release
            // any descriptor/resource referenced by this pending caller list.
            mWater.push_back(std::move(water));mComposers.push_back(std::move(composer));
            auto& draw=*mWater.back();
            hr=draw.record(list,mCheckpoint.color(),mCheckpoint.depth(),batch.view.width,batch.view.height);
            if(FAILED(hr))return hr;
            hr=mComposers.back()->record(list,draw.outputColor(),color,batch.view.width,batch.view.height,
                false,draw.outputDepth(),depth,draw.outputCoverage());if(FAILED(hr))return hr;
        }
        mRecorded=true;return S_OK;
    }
    bool recorded() const {return mRecorded;}
    unsigned sceneUploadCount() const {
        unsigned value=0;for(const auto& draw:mWater)value+=draw->sceneUploadCount();return value;
    }
    bool checkpointRecorded() const {return mCheckpoint.recorded();}
};
}
