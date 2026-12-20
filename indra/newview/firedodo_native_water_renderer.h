// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_cloud_commands.h"
#include "firedodo_native_water_resources.h"
#include "firedodo_native_water_pipeline.h"
#include "firedodo_native_terrain_targets.h"
#include "firedodo_native_water_term_targets.h"
#include "firedodo_native_water_explicit_sample.h"
#include "firedodo_native_water_shadow_sample.h"
#include "firedodo_water_reference_buffer.h"
#include "firedodo_water_uv_guard_frame_buffer.h"
#include "firedodo_water_uv_folded_compute.h"
#include "firedodo_water_guard_control.h"
#include "firedodo_water_reflection_probe.h"
#include "firedodo_native_water_vertex_output.h"

#include <algorithm>
#include <array>
#include <memory>

namespace firedodo_native
{
class WaterRenderer
{
    friend class WaterNormalFrameDiagnostic; // private diagnostic, never a production replacement
#ifdef FIREDODO_WATER_OUTPUT_SHAPE_TEST
    // Test-executable access only; no runtime source override API.
    friend class WaterOutputShapeTestAccess;
#endif
    struct State
    {
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        TerrainPipelineConfig config;
        WaterGraphicsPipeline pipeline;
        WaterOriginalWaveUvStage privateWaveUvStage=WaterOriginalWaveUvStage::None;
        WaterGraphicsPipeline reflectionPipeline;
        WaterGraphicsPipeline wavePipeline;
        WaterGraphicsPipeline samplingPipeline;
        WaterGraphicsPipeline refractionPipeline;
        WaterGraphicsPipeline reconstructionPipeline;
        WaterGraphicsPipeline foldedPipeline;
        std::array<WaterGraphicsPipeline,6> warpCandidatePipelines;
        WaterGraphicsPipeline normalLiteralPipeline;
        WaterGraphicsPipeline glReferencePipeline;
        WaterGraphicsPipeline coordinatePipeline;
        WaterGraphicsPipeline shadowStagePipeline;
        WaterGraphicsPipeline shadowInputPipeline;
        WaterGraphicsPipeline shadowReferencePipeline;
        WaterGraphicsPipeline referenceStagePipeline;
        WaterGraphicsPipeline interpolationPipeline;
        std::array<WaterGraphicsPipeline,waterObserverIsolationCount> observerIsolationPipelines;
        WaterGraphicsPipeline guardControlPipeline;
        WaterGraphicsPipeline warpGuardControlPipeline;
        WaterGraphicsPipeline depthUvGuardControlPipeline;
        WaterReferenceBuffer glReferenceBuffer;
        WaterUvGuardFrameBuffer uvGuardFrameBuffer;
        WaterUvFoldedCompute uvFoldedCompute;
        bool uvFoldedOutput=false,uvFoldedRetired=false,uvFoldedReady=false,uvFoldedInactive=false;
        bool uvFoldedFloorDepth=false;
        WaterIdentity uvFoldedIdentity{};
        std::vector<WaterReferenceDrawConstants> uvFoldedConstants;
        NativeWaterVertexOutputBuffer vertexOutputBuffer;
        bool vertexOutput=false,vertexRetired=false;
        CloudCommandContext commands;
        WaterResourceSet resources;
        TerrainTargetSet targets;
        WaterTermTargets terms;
        WaterExplicitSampleProbe explicitProbe;
        WaterExplicitSampleProbe depthProbe;
        WaterExplicitSampleProbe projectionProbe;
        WaterExplicitSampleProbe foldedProjectionProbe;
        bool foldedProjectionOutput=false;
        WaterShadowSampleProbe shadowSampleProbe;
        bool shadowSampleOutput=false,shadowSampleRetired=false;
        std::array<float,16> inverseProjection{};
        bool projectionOutput=false,projectionRetired=false;
        bool explicitOutput=false,explicitRetired=false;
        bool depthControlOutput=false,depthControlRetired=false;
        bool termDiagnostics=false;
        WaterColorOutput colorOutput=WaterColorOutput::DiagnosticFade;
        WaterIdentity identity{};
        bool poisoned=false,output=false,recorded=false,optics=false,lighting=false,probe=false,
            localProbes=false,probeVolume=false,probeParallax=false,irradiance=false,shadow=false,
            contactShadow=false,productionOptics=false,productionLighting=false,
            productionProbeSelection=false,class2CpuSky=false;
        std::uint32_t productionProbeLevel=0;
        WaterColorPrecision comparisonColorPrecision=WaterColorPrecision::Unspecified;
    };
    std::unique_ptr<State> m;
    void discardFolded() {
        m->uvFoldedOutput=m->uvFoldedRetired=m->uvFoldedReady=m->uvFoldedInactive=false;
    }
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to)
    {
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};
        list->ResourceBarrier(1,&barrier);
    }
public:
    // Same snapshot, indexed draw order and baseline VS bytecode. Private SO
    // PSO only: no render/depth targets, clipping or fragment invocation.
    HRESULT recordVertexOutput(const WaterSnapshot& source,const WaterFrameView& view)
    {
        if(!m || m->poisoned || !source.ready() || !view.valid(source.draws().size()) ||
           source.identity().resource!=m->identity.resource || source.identity().revision!=m->identity.revision ||
           source.parameters().productionOptics!=m->productionOptics ||
           source.parameters().productionLighting!=m->productionLighting ||
           source.parameters().productionProbeSelection!=m->productionProbeSelection ||
           (m->productionProbeSelection && source.parameters().productionProbeLevel!=m->productionProbeLevel) ||
           source.parameters().comparisonColorPrecision!=m->comparisonColorPrecision ||
           source.indices().size()>waterVertexProbeBound) return E_INVALIDARG;
        HRESULT hr=m->commands.ready(); if(FAILED(hr)) return hr;
        m->vertexOutput=m->vertexRetired=false;
        hr=m->pipeline.createVertexOutput(m->device.Get()); if(FAILED(hr)) return hr;
        hr=m->vertexOutputBuffer.create(m->device.Get(),source.indices().size()); if(FAILED(hr)) return hr;
        hr=m->commands.begin(m->pipeline.vertexOutputPipeline()); if(FAILED(hr)) return hr;
        discardFolded();
        m->poisoned=true; m->output=m->explicitOutput=m->depthControlOutput=m->projectionOutput=m->shadowSampleOutput=false;
        m->vertexOutput=m->vertexRetired=false;
        auto* list=m->commands.list(); list->SetGraphicsRootSignature(m->pipeline.vertexOutputRoot());
        if(!m->resources.recordUploads(list)) return E_UNEXPECTED;
        list->SetGraphicsRootConstantBufferView(WaterGraphicsPipeline::lightingRoot,m->resources.lightingAddress());
        float inputMode=m->resources.hasScene()?1.f:0.f;
        if(m->optics) inputMode=2.f; if(m->lighting) inputMode=3.f; if(m->probe) inputMode=4.f;
        if(m->localProbes) inputMode=5.f; if(m->probeVolume) inputMode=6.f;
        if(m->probeParallax) inputMode=7.f; if(m->irradiance) inputMode=8.f;
        if(m->shadow) inputMode=9.f; if(m->contactShadow) inputMode=10.f;
        m->vertexOutputBuffer.begin(list);
        for(std::size_t index=0;index<m->resources.draws().size();++index) {
            const auto constants=waterDrawConstants(view.matrices[index],source.parameters(),view.width,view.height,inputMode);
            list->SetGraphicsRoot32BitConstants(WaterGraphicsPipeline::constantRoot,WaterGraphicsPipeline::constantWords,constants.data(),0);
            const auto& draw=m->resources.draws()[index]; list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        m->vertexOutputBuffer.end(list); m->poisoned=false; m->vertexOutput=true; m->recorded=true; return S_OK;
    }
    HRESULT copyVertexOutput(std::vector<NativeWaterVertexOutput>& output) const
    {
        output.clear(); if(!m || m->poisoned || !m->vertexOutput || !m->vertexRetired || m->recorded) return E_UNEXPECTED;
        return m->vertexOutputBuffer.copy(output);
    }
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,
        const TerrainPipelineConfig& config,const WaterSnapshot& source,
        std::string* diagnostics=nullptr,const WaterSceneInputSnapshot* scene=nullptr,
        bool optics=false,const WaterLightingSnapshot* lighting=nullptr,
        const WaterProbeSnapshot* probe=nullptr,
        const WaterProbeArraySnapshot* localProbes=nullptr,
        const WaterProbeVolumeSnapshot* probeVolume=nullptr,bool probeParallax=false,
        const WaterIrradianceArraySnapshot* irradiance=nullptr,
        const WaterShadowSnapshot* shadow=nullptr,bool contactShadow=false,bool termDiagnostics=false,
        WaterColorOutput colorOutput=WaterColorOutput::DiagnosticFade,
        const DirectionalShadowRenderer* nativeShadows=nullptr)
    {
        if(m) return E_UNEXPECTED;
        const bool class2=lighting && lighting->policy().class2CpuSky;
        if(!device || !queue || !source.ready() || !config.valid() || (optics && !scene) ||
           (lighting && (!optics || !scene)) || (probe && (!lighting || !optics || !scene)) ||
           (localProbes && !probe) || (probeVolume && !localProbes) ||
           (probeParallax && !probeVolume) || (irradiance && !probeParallax) ||
           (shadow && !irradiance && !class2) || (contactShadow && (!shadow || !shadow->contactShadows())) ||
           (source.parameters().productionOptics && (!optics || !shadow)) ||
           (source.parameters().productionLighting &&
            (!lighting || !lighting->hasProductionAtmosphere())) ||
           (source.parameters().productionProbeSelection && !class2 && (!probeVolume || !probeParallax)) ||
           (source.parameters().comparisonColorPrecision!=WaterColorPrecision::Unspecified &&
            config.format(0)!=waterColorFormat(source.parameters().comparisonColorPrecision)) ||
           (termDiagnostics && (!source.parameters().productionOptics || (!irradiance && !class2) || !shadow)) ||
           (colorOutput!=WaterColorOutput::DiagnosticFade && colorOutput!=WaterColorOutput::ResolvedCoverage &&
            colorOutput!=WaterColorOutput::RasterCoverage) ||
           (colorOutput!=WaterColorOutput::DiagnosticFade &&
            (!source.parameters().productionOptics || termDiagnostics)))
            return E_INVALIDARG;
        if(!waterShadowInputsValid(device,shadow,nativeShadows)) return E_INVALIDARG;
        auto candidate=std::make_unique<State>(); candidate->device=device; candidate->config=config;
        HRESULT hr=candidate->commands.create(device,queue); if(FAILED(hr)) return hr;
        hr=colorOutput!=WaterColorOutput::DiagnosticFade?
            candidate->pipeline.createResolvedCoverage(device,config,diagnostics,
                colorOutput==WaterColorOutput::RasterCoverage,nullptr,false,class2):
            class2?candidate->pipeline.createClass2CpuSky(device,config,diagnostics,termDiagnostics):
                candidate->pipeline.create(device,config,diagnostics,termDiagnostics);
        if(FAILED(hr)) return hr;
        candidate->colorOutput=colorOutput;
        candidate->termDiagnostics=termDiagnostics;
        hr=candidate->resources.create(device,source,scene,lighting,probe,localProbes,probeVolume,
            irradiance,shadow,nativeShadows);
        if(FAILED(hr)) return hr;
        candidate->identity=source.identity(); candidate->optics=optics;
        candidate->lighting=lighting!=nullptr;
        candidate->probe=probe!=nullptr;
        candidate->localProbes=localProbes!=nullptr;
        candidate->probeVolume=probeVolume!=nullptr;
        candidate->probeParallax=probeParallax;
        candidate->irradiance=irradiance!=nullptr;
        candidate->shadow=shadow!=nullptr;
        candidate->contactShadow=contactShadow;
        candidate->productionOptics=source.parameters().productionOptics;
        if(shadow) candidate->inverseProjection=shadow->inverseProjection();
        candidate->productionLighting=source.parameters().productionLighting;
        candidate->class2CpuSky=class2;
        candidate->productionProbeSelection=source.parameters().productionProbeSelection;
        candidate->productionProbeLevel=source.parameters().productionProbeLevel;
        candidate->comparisonColorPrecision=source.parameters().comparisonColorPrecision;
        m=std::move(candidate); return S_OK;
    }
    HRESULT record(const WaterSnapshot& source,const WaterFrameView& view,bool waves=false,bool sampling=false,bool refraction=false,bool reconstruction=false,bool folded=false,bool glReference=false,bool coordinates=false,bool shadowStages=false,bool shadowInputs=false,bool shadowReference=false,bool referenceStages=false,const WaterGuardControl* guardControl=nullptr,const WaterReflectionControl* reflectionControl=nullptr,bool interpolation=false,WaterPrimitiveStage primitiveStage=WaterPrimitiveStage::None,WaterUvStage uvStage=WaterUvStage::None,WaterUvObservation uvObservation=WaterUvObservation::Interpolation,const WaterUvGuardControl* uvGuard=nullptr,const WaterUvGuardFrame* uvFrame=nullptr,const WaterUvFoldedControl* uvFolded=nullptr,WaterObserverIsolation isolation=WaterObserverIsolation::None,WaterWarpCandidate warpCandidate=WaterWarpCandidate::None,const WaterNormalLiteralControl* normalLiteral=nullptr,WaterOriginalViewportStage originalViewport=WaterOriginalViewportStage::None)
    {
        // The old private observers compile the class3 pixel provider. They
        // cannot silently replace the explicitly selected class2 program.
        if(m && m->class2CpuSky && (waves || sampling || refraction || reconstruction || folded ||
            glReference || coordinates || shadowStages || shadowInputs || shadowReference || referenceStages ||
            guardControl || reflectionControl || interpolation || primitiveStage!=WaterPrimitiveStage::None ||
            uvStage!=WaterUvStage::None || uvGuard || uvFrame || uvFolded ||
            isolation!=WaterObserverIsolation::None || warpCandidate!=WaterWarpCandidate::None || normalLiteral ||
            originalViewport!=WaterOriginalViewportStage::None)) return E_INVALIDARG;
        if(!m || m->poisoned ||
           !validWaterOriginalViewportStage(originalViewport) || (originalViewport!=WaterOriginalViewportStage::None &&
               (!m->termDiagnostics || !m->productionOptics || m->recorded || source.identity().frame!=m->identity.frame ||
                waves || sampling || refraction || reconstruction || folded || glReference || coordinates || shadowStages ||
                shadowInputs || shadowReference || referenceStages || guardControl || reflectionControl || interpolation ||
                primitiveStage!=WaterPrimitiveStage::None || uvStage!=WaterUvStage::None ||
                uvObservation!=WaterUvObservation::Interpolation || uvGuard || uvFrame || uvFolded ||
                isolation!=WaterObserverIsolation::None || warpCandidate!=WaterWarpCandidate::None || normalLiteral)) ||
           (normalLiteral && (!normalLiteral->valid() || m->recorded || !m->termDiagnostics || !m->productionOptics ||
                source.parameters().blendFactor!=0 || source.identity().frame!=m->identity.frame ||
                normalLiteral->width!=view.width || normalLiteral->height!=view.height ||
                normalLiteral->draw>=m->resources.draws().size() || waves || sampling || refraction || reconstruction ||
                folded || glReference || coordinates || shadowStages || shadowInputs || shadowReference || referenceStages ||
                guardControl || reflectionControl || interpolation || primitiveStage!=WaterPrimitiveStage::None ||
                uvStage!=WaterUvStage::None || uvObservation!=WaterUvObservation::Interpolation || uvGuard || uvFrame || uvFolded ||
                isolation!=WaterObserverIsolation::None || warpCandidate!=WaterWarpCandidate::None)) ||
           !validWaterWarpCandidate(warpCandidate) || (warpCandidate!=WaterWarpCandidate::None &&
               (!m->termDiagnostics || !m->productionOptics || m->recorded || source.identity().frame!=m->identity.frame ||
                waves || sampling || refraction || reconstruction || folded || glReference || coordinates || shadowStages ||
                shadowInputs || shadowReference || referenceStages || guardControl || reflectionControl || interpolation ||
                primitiveStage!=WaterPrimitiveStage::None || uvStage!=WaterUvStage::None ||
                uvGuard || uvFrame || uvFolded || isolation!=WaterObserverIsolation::None)) ||
           !validWaterObserverIsolation(isolation) || (isolation!=WaterObserverIsolation::None &&
               (!interpolation || !referenceStages || primitiveStage!=WaterPrimitiveStage::None || uvStage!=WaterUvStage::None ||
                uvGuard || uvFrame || uvFolded || source.identity().frame!=m->identity.frame)) ||
           ((uvObservation==WaterUvObservation::GuardRefraction)!=(uvGuard!=nullptr)) ||
           ((uvObservation==WaterUvObservation::FrameGuardRefraction)!=(uvFrame!=nullptr)) ||
           ((uvObservation==WaterUvObservation::FoldedGuardRefraction)!=(uvFolded!=nullptr)) ||
           (uvFolded && (uvStage!=WaterUvStage::Correction || uvGuard || uvFrame)) ||
           (uvFrame && (!uvFrame->matches(source.identity(),view.width,view.height) || uvStage!=WaterUvStage::Correction || uvGuard)) ||
           (uvGuard && (!uvGuard->valid(view.width,view.height) || uvStage!=WaterUvStage::Correction)) ||
           !validWaterUvObservation(uvObservation) || (uvObservation!=WaterUvObservation::Interpolation && uvStage==WaterUvStage::None) ||
           !validWaterPrimitiveStage(primitiveStage) || (primitiveStage!=WaterPrimitiveStage::None && !interpolation) ||
           !validWaterUvStage(uvStage) || (uvStage!=WaterUvStage::None &&
               (!interpolation || primitiveStage!=WaterPrimitiveStage::None)) ||
           (interpolation && (!referenceStages || guardControl || reflectionControl)) ||
           (reflectionControl && (!reflectionControl->valid(view.width,view.height) || !m->termDiagnostics || !m->productionOptics || !m->productionProbeSelection || !m->probeVolume || waves || sampling || refraction || reconstruction || folded || glReference || coordinates || shadowStages || shadowInputs || shadowReference || referenceStages || guardControl)) ||
           ((waves || sampling || refraction || reconstruction || coordinates || shadowStages || shadowInputs) && !m->termDiagnostics) ||
           (guardControl && (!guardControl->valid(view.width,view.height) || !refraction || waves || sampling || reconstruction || folded || glReference || coordinates || shadowStages || shadowInputs || shadowReference || referenceStages)) ||
           unsigned(waves)+unsigned(sampling)+unsigned(refraction)+unsigned(reconstruction)+unsigned(coordinates)+unsigned(shadowStages)+unsigned(shadowInputs)>1 || ((refraction || reconstruction || coordinates || shadowStages || shadowInputs) && !m->productionOptics) ||
           ((coordinates || shadowStages || shadowInputs) && (folded || glReference)) || ((shadowStages || shadowInputs) && !m->shadow) ||
           (folded && (!m->termDiagnostics || !refraction || waves || sampling || reconstruction)) ||
           (glReference && (!m->termDiagnostics || !refraction || waves || sampling || reconstruction || folded)) ||
           (shadowReference && (!m->termDiagnostics || !m->shadow || !m->productionOptics || waves || sampling || refraction || reconstruction || folded || glReference || coordinates || shadowStages || shadowInputs || referenceStages)) ||
           (referenceStages && (!m->termDiagnostics || !m->productionOptics || waves || sampling || refraction || reconstruction || folded || glReference || coordinates || shadowStages || shadowInputs || shadowReference)) ||
           !source.ready() || !view.valid(source.draws().size()) ||
           (m->colorOutput!=WaterColorOutput::DiagnosticFade && view.clear[3]!=0.f) ||
           source.identity().resource!=m->identity.resource ||
           source.identity().revision!=m->identity.revision ||
           (m->resources.nativeDirectionalShadows() && source.identity().frame!=m->identity.frame) ||
           source.parameters().productionOptics!=m->productionOptics ||
           source.parameters().productionLighting!=m->productionLighting ||
           source.parameters().productionProbeSelection!=m->productionProbeSelection ||
           source.parameters().comparisonColorPrecision!=m->comparisonColorPrecision ||
           (m->productionProbeSelection &&
            source.parameters().productionProbeLevel!=m->productionProbeLevel)) return E_INVALIDARG;
        const bool referenceConstants=glReference || shadowReference || referenceStages || guardControl || reflectionControl;
        if(referenceConstants && !reflectionControl && !guardControl) for(const auto& matrices:view.matrices) if(!matrices.validReferenceClip()) return E_INVALIDARG;
        if(m->resources.hasScene() && (m->resources.sceneWidth()!=view.width ||
           m->resources.sceneHeight()!=view.height)) return E_INVALIDARG;
        if(uvFolded && uvFolded->active && (!m->uvFoldedReady || !m->uvFoldedRetired ||
            uvFolded->floorDepth!=m->uvFoldedFloorDepth ||
            !m->uvFoldedCompute.matches(view.width,view.height) || source.identity().frame!=m->uvFoldedIdentity.frame ||
            source.identity().resource!=m->uvFoldedIdentity.resource || source.identity().revision!=m->uvFoldedIdentity.revision)) return E_INVALIDARG;
        if(uvFolded && uvFolded->floorDepth) {
            const auto& sampler=m->resources.sceneDepthSampler();
            if(!m->resources.sceneDepthResource() || !waterUvFloorDepthSamplerAdmitted(sampler)) return E_INVALIDARG;
        }
        HRESULT hr=m->commands.ready(); if(FAILED(hr)) return hr;
        if(normalLiteral) {
            const auto& draw=m->resources.draws()[normalLiteral->draw];
            const unsigned base=draw.firstIndex/3,count=draw.indexCount/3;
            if(normalLiteral->primitive<base || normalLiteral->primitive-base>=count) return E_INVALIDARG;
            WaterGraphicsPipeline candidate;
            hr=candidate.createNormalLiteralControl(m->device.Get(),m->pipeline,*normalLiteral,normalLiteral->primitive-base);
            if(FAILED(hr)) return hr;
            if(!candidate.normalLiteralIdentity(m->pipeline)) return E_UNEXPECTED;
            // ready() has established retirement; never release an in-flight PSO.
            m->normalLiteralPipeline=std::move(candidate);
        }
        if(warpCandidate!=WaterWarpCandidate::None) {
            auto& candidate=m->warpCandidatePipelines[static_cast<unsigned>(warpCandidate)-1];
            if(!candidate.pipeline()) {
                hr=candidate.createWarpCandidate(m->device.Get(),m->pipeline,warpCandidate); if(FAILED(hr)) return hr;
            }
            if(!candidate.warpCandidateIdentity(m->pipeline,warpCandidate)) return E_UNEXPECTED;
        }
        if(uvFrame) { hr=m->uvGuardFrameBuffer.update(m->device.Get(),*uvFrame); if(FAILED(hr)) return hr; }
        m->vertexOutput=m->vertexRetired=false;
        if(waves && !m->wavePipeline.pipeline()) {
            hr=m->wavePipeline.create(m->device.Get(),m->config,nullptr,true,true);
            if(FAILED(hr)) return hr;
        }
        if(sampling && !m->samplingPipeline.pipeline()) {
            hr=m->samplingPipeline.create(m->device.Get(),m->config,nullptr,true,false,true);
            if(FAILED(hr)) return hr;
        }
        if(refraction && !folded && !glReference && !m->refractionPipeline.pipeline()) {
            hr=m->refractionPipeline.create(m->device.Get(),m->config,nullptr,true,false,false,true);
            if(FAILED(hr)) return hr;
        }
        if(reconstruction && !m->reconstructionPipeline.pipeline()) {
            hr=m->reconstructionPipeline.create(m->device.Get(),m->config,nullptr,true,false,false,false,true);
            if(FAILED(hr)) return hr;
        }
        if(folded && !m->foldedPipeline.pipeline()) {
            hr=m->foldedPipeline.create(m->device.Get(),m->config,nullptr,true,false,false,true,false,true);
            if(FAILED(hr)) return hr;
        }
        if(glReference && !m->glReferencePipeline.pipeline()) {
            hr=m->glReferencePipeline.create(m->device.Get(),m->config,nullptr,true,false,false,true,false,false,true);
            if(FAILED(hr)) return hr;
        }
        if(coordinates && !m->coordinatePipeline.pipeline()) {
            hr=m->coordinatePipeline.create(m->device.Get(),m->config,nullptr,true,false,false,false,false,false,false,true);
            if(FAILED(hr)) return hr;
        }
        if(shadowStages && !m->shadowStagePipeline.pipeline()) {
            hr=m->shadowStagePipeline.create(m->device.Get(),m->config,nullptr,true,false,false,false,false,false,false,false,true);
            if(FAILED(hr)) return hr;
        }
        if(shadowInputs && !m->shadowInputPipeline.pipeline()) {
            hr=m->shadowInputPipeline.create(m->device.Get(),m->config,nullptr,true,false,false,false,false,false,false,false,false,true);
            if(FAILED(hr)) return hr;
        }
        if(shadowReference && !m->shadowReferencePipeline.pipeline()) {
            hr=m->shadowReferencePipeline.create(m->device.Get(),m->config,nullptr,true,false,false,false,false,false,false,false,false,false,true);
            if(FAILED(hr)) return hr;
        }
        if(interpolation && !m->interpolationPipeline.pipeline()) {
            hr=m->interpolationPipeline.create(m->device.Get(),m->config,nullptr,
                true,false,false,false,false,false,false,false,false,false,false,true,false,false,false,true);
            if(FAILED(hr)) return hr;
        }
        if(referenceStages && !interpolation && !m->referenceStagePipeline.pipeline()) {
            hr=m->referenceStagePipeline.create(m->device.Get(),m->config,nullptr,true,false,false,false,false,false,false,false,false,false,false,true);
            if(FAILED(hr)) return hr;
        }
        if(isolation!=WaterObserverIsolation::None) {
            auto& control=m->observerIsolationPipelines[static_cast<unsigned>(isolation)-1];
            if(!control.pipeline()) {
                hr=control.createObserverIsolation(m->device.Get(),m->pipeline,m->interpolationPipeline,isolation);
                if(FAILED(hr)) return hr;
            }
            if(!control.isolationIdentity(m->pipeline,m->interpolationPipeline,isolation)) return E_UNEXPECTED;
        }
        if(guardControl && !guardControl->depthUv && !guardControl->warpedSceneZ && !m->guardControlPipeline.pipeline()) {
            hr=m->guardControlPipeline.create(m->device.Get(),m->config,nullptr,true,false,false,true,false,false,false,false,false,false,false,false,true);
            if(FAILED(hr)) return hr;
        }
        if(guardControl && guardControl->warpedSceneZ && !m->warpGuardControlPipeline.pipeline()) {
            hr=m->warpGuardControlPipeline.create(m->device.Get(),m->config,nullptr,true,false,false,true,false,false,false,false,false,false,false,false,true,false,true);
            if(FAILED(hr)) return hr;
        }
        if(reflectionControl && !m->reflectionPipeline.pipeline()) {
            hr=m->reflectionPipeline.create(m->device.Get(),m->config,nullptr,true,false,false,false,false,false,false,false,false,false,false,false,false,true);
            if(FAILED(hr)) return hr;
        }
        if(guardControl && guardControl->depthUv && !m->depthUvGuardControlPipeline.pipeline()) {
            hr=m->depthUvGuardControlPipeline.create(m->device.Get(),m->config,nullptr,true,false,false,true,
                false,false,false,false,false,false,false,false,true,false,false,false,true);
            if(FAILED(hr)) return hr;
        }
        if(guardControl || reflectionControl) {
            const auto baseline=m->pipeline.vertexBytecode(),control=(reflectionControl?m->reflectionPipeline:
                guardControl->depthUv?m->depthUvGuardControlPipeline:
                guardControl->warpedSceneZ?m->warpGuardControlPipeline:m->guardControlPipeline).vertexBytecode();
            if(baseline.BytecodeLength!=control.BytecodeLength ||
               std::memcmp(baseline.pShaderBytecode,control.pShaderBytecode,baseline.BytecodeLength)!=0)
                return E_UNEXPECTED;
        }
        float inputMode=m->resources.hasScene()?1.f:0.f;
        if(m->optics) inputMode=2.f;
        if(m->lighting) inputMode=3.f;
        if(m->probe) inputMode=4.f;
        if(m->localProbes) inputMode=5.f;
        if(m->probeVolume) inputMode=6.f;
        if(m->probeParallax) inputMode=7.f;
        if(m->irradiance) inputMode=8.f;
        if(m->shadow) inputMode=9.f;
        if(m->contactShadow) inputMode=10.f;
        if(referenceConstants) {
            std::vector<WaterReferenceDrawConstants> packets(view.matrices.size());
            for(std::size_t index=0;index<packets.size();++index) {
                if(reflectionControl || guardControl) {
                    // Reflection/guard observe the unchanged native VS. They need
                    // only baseline b0; do not invent a GL clip matrix merely
                    // to reuse this fence-owned aligned CBV allocation.
                    const auto baseline=waterDrawConstants(view.matrices[index],source.parameters(),view.width,view.height,inputMode);
                    std::copy(baseline.begin(),baseline.end(),packets[index].begin());
                } else if(!packWaterReferenceDrawConstants(view.matrices[index],source.parameters(),view.width,view.height,inputMode,packets[index]))
                    return E_INVALIDARG;
                if(isolation!=WaterObserverIsolation::None) {
                    const auto baseline=waterDrawConstants(view.matrices[index],source.parameters(),view.width,view.height,inputMode);
                    if(std::memcmp(baseline.data(),packets[index].data(),sizeof(baseline))!=0) return E_UNEXPECTED;
                }
            }
            if(uvFolded) {
                if(uvFolded->active) {
                    if(packets.size()!=m->uvFoldedConstants.size()) return E_INVALIDARG;
                    for(std::size_t index=0;index<packets.size();++index)
                        if(std::memcmp(packets[index].data(),m->uvFoldedConstants[index].data(),sizeof(WaterReferenceDrawConstants))!=0) return E_INVALIDARG;
                }
                if(!uvFolded->active) m->uvFoldedConstants=packets;
            }
            hr=m->glReferenceBuffer.update(m->device.Get(),packets); if(FAILED(hr)) return hr;
        }
        auto& selectedPipeline=warpCandidate!=WaterWarpCandidate::None?m->warpCandidatePipelines[static_cast<unsigned>(warpCandidate)-1]:isolation!=WaterObserverIsolation::None?m->observerIsolationPipelines[static_cast<unsigned>(isolation)-1]:interpolation?m->interpolationPipeline:reflectionControl?m->reflectionPipeline:guardControl?(guardControl->depthUv?m->depthUvGuardControlPipeline:guardControl->warpedSceneZ?m->warpGuardControlPipeline:m->guardControlPipeline):referenceStages?m->referenceStagePipeline:shadowReference?m->shadowReferencePipeline:shadowInputs?m->shadowInputPipeline:shadowStages?m->shadowStagePipeline:(coordinates?m->coordinatePipeline:(glReference?m->glReferencePipeline:(folded?m->foldedPipeline:(reconstruction?m->reconstructionPipeline:(refraction?m->refractionPipeline:
            (sampling?m->samplingPipeline:(waves?m->wavePipeline:m->pipeline)))))));
        if(primitiveStage!=WaterPrimitiveStage::None) {
            hr=selectedPipeline.createPrimitiveStages(m->device.Get()); if(FAILED(hr)) return hr;
        }
        auto* rasterPipeline=primitiveStage==WaterPrimitiveStage::None?selectedPipeline.pipeline():
            selectedPipeline.primitiveStagePipeline(primitiveStage);
        auto* rasterRoot=primitiveStage==WaterPrimitiveStage::None?selectedPipeline.root():selectedPipeline.primitiveStageRoot();
        if(originalViewport!=WaterOriginalViewportStage::None) {
            if(&selectedPipeline!=&m->pipeline) return E_UNEXPECTED;
            hr=m->pipeline.createOriginalViewportStages(m->device.Get()); if(FAILED(hr)) return hr;
            if(!m->pipeline.originalViewportIdentity()) return E_UNEXPECTED;
            rasterPipeline=m->pipeline.originalViewportPipeline(originalViewport);
            // Original root is unchanged: the GS uses sceneExtent in existing b0.
        }
        if(m->privateWaveUvStage!=WaterOriginalWaveUvStage::None){
            if(&selectedPipeline!=&m->pipeline || originalViewport!=WaterOriginalViewportStage::None ||
                !m->pipeline.originalWaveUvIdentity())return E_UNEXPECTED;
            rasterPipeline=m->pipeline.originalWaveUvPipeline(m->privateWaveUvStage);
            if(!rasterPipeline)return E_INVALIDARG;
        }
        if(uvStage!=WaterUvStage::None) {
            hr=selectedPipeline.createUvStages(m->device.Get(),nullptr,uvObservation); if(FAILED(hr)) return hr;
            rasterPipeline=selectedPipeline.uvStagePipeline(uvStage,uvObservation);
            rasterRoot=selectedPipeline.uvStageRoot();
        }
        m->resources.retireUploads(); m->output=false;
        m->explicitOutput=false; m->explicitRetired=false;
        m->depthControlOutput=false; m->depthControlRetired=false;
        m->projectionOutput=false; m->projectionRetired=false;
        m->shadowSampleOutput=false; m->shadowSampleRetired=false;
        const auto prior=m->targets.generations();
        hr=m->targets.prepare(m->device.Get(),m->config,view.width,view.height); if(FAILED(hr)) return hr;
        const bool fresh=prior!=m->targets.generations();
        bool freshTerms=false;
        if(m->termDiagnostics) {
            hr=m->terms.prepare(m->device.Get(),m->targets,view.width,view.height,freshTerms);
            // Main targets may already have been reallocated in RT state. Do
            // not retry with a stale COPY_SOURCE-state assumption after failure.
            if(FAILED(hr)) { m->poisoned=true; return hr; }
        }
        // Even inactive PS bytecode declares t32: bind an owned valid buffer,
        // though its zero enablement means the uninitialized contents are never read.
        if(uvFolded && !uvFolded->active) {
            hr=m->uvFoldedCompute.prepare(m->device.Get(),m->terms.resource(1),m->terms.resource(2),m->resources.sceneDepthResource());
            if(FAILED(hr)) return hr;
        }
        // Immutable native shadow maps must never be rebound as any water
        // render/depth attachment. Reject before starting or emitting commands.
        for(unsigned index=0;index<m->targets.planes();++index)
            if(m->resources.shadowInputAliases(m->targets.resource(index))) return E_INVALIDARG;
        if(m->termDiagnostics) for(unsigned index=0;index<WaterTermTargets::planeCount;++index)
            if(m->resources.shadowInputAliases(m->terms.resource(index))) return E_INVALIDARG;
        hr=m->commands.begin(rasterPipeline); if(FAILED(hr)) return hr;
        discardFolded();
        m->poisoned=true; auto* list=m->commands.list();
        hr=m->targets.reserve(m->commands.fence(),m->commands.recordingValue()); if(FAILED(hr)) return hr;
        if(referenceConstants) {
            hr=m->glReferenceBuffer.reserve(m->commands.fence(),m->commands.recordingValue()); if(FAILED(hr)) return hr;
        }
        if(uvFrame) { hr=m->uvGuardFrameBuffer.reserve(m->commands.fence(),m->commands.recordingValue()); if(FAILED(hr)) return hr; }
        D3D12_CPU_DESCRIPTOR_HANDLE handles[WaterTermTargets::targetCount]={};
        for(unsigned index=0;index<m->targets.planes();++index)
        {
            const bool depth=index==3;
            if(!fresh) transition(list,m->targets.resource(index),D3D12_RESOURCE_STATE_COPY_SOURCE,
                depth?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET);
            if(!depth) { handles[index]=m->targets.rtv(index);
                list->ClearRenderTargetView(handles[index],view.clear.data(),0,nullptr); }
        }
        if(m->termDiagnostics) for(unsigned index=0;index<WaterTermTargets::targetCount;++index)
            handles[index]=m->terms.rtv(index);
        if(m->termDiagnostics) for(unsigned index=0;index<WaterTermTargets::planeCount;++index) {
            handles[index+3]=m->terms.rtv(index+3);
            if(!freshTerms) transition(list,m->terms.resource(index),D3D12_RESOURCE_STATE_COPY_SOURCE,
                D3D12_RESOURCE_STATE_RENDER_TARGET);
            const float clear[4]={};
            list->ClearRenderTargetView(handles[index+3],clear,0,nullptr);
        }
        const auto dsv=m->targets.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
        list->OMSetRenderTargets(m->termDiagnostics?WaterTermTargets::targetCount:3,handles,FALSE,&dsv);
        list->SetGraphicsRootSignature(rasterRoot);
        if(primitiveStage!=WaterPrimitiveStage::None) {
            const float extent[]={static_cast<float>(view.width),static_cast<float>(view.height)};
            list->SetGraphicsRoot32BitConstants(WaterPrimitiveStages::viewportRoot,2,extent,0);
        }
        if(uvStage!=WaterUvStage::None) {
            const float extent[]={static_cast<float>(view.width),static_cast<float>(view.height)};
            list->SetGraphicsRoot32BitConstants(WaterUvStages::viewportRoot,2,extent,0);
            std::array<std::uint32_t,4> guardWords{};
            if(uvGuard) {
                guardWords[0]=uvGuard->x; guardWords[1]=view.height-1-uvGuard->y;
                std::memcpy(&guardWords[2],&uvGuard->warpedSceneZ,sizeof(float));
                guardWords[3]=uvGuard->active?1u:0u;
            }
            if(uvFrame) {
                guardWords[3]=uvFrame->active?1u:0u;
                list->SetGraphicsRootShaderResourceView(WaterUvStages::guardFrameRoot,m->uvGuardFrameBuffer.address());
            }
            if(uvFolded) {
                guardWords[3]=uvFolded->active?1u:0u;
                list->SetGraphicsRootShaderResourceView(WaterUvStages::foldedRoot,m->uvFoldedCompute.address());
            }
            list->SetGraphicsRoot32BitConstants(WaterUvStages::guardRoot,4,guardWords.data(),0);
        }
        if(!m->resources.recordUploads(list)) return E_UNEXPECTED;
        ID3D12DescriptorHeap* heaps[]={m->resources.srvHeap(),m->resources.samplerHeap()};
        list->SetDescriptorHeaps(2,heaps);
        list->SetGraphicsRootDescriptorTable(WaterGraphicsPipeline::textureRoot,m->resources.srv());
        list->SetGraphicsRootDescriptorTable(WaterGraphicsPipeline::samplerRoot,m->resources.sampler());
        list->SetGraphicsRootConstantBufferView(WaterGraphicsPipeline::lightingRoot,
            m->resources.lightingAddress());
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(view.width),static_cast<float>(view.height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(view.width),static_cast<LONG>(view.height)};
        if(normalLiteral) {
            const LONG x=static_cast<LONG>(normalLiteral->x),y=static_cast<LONG>(view.height-1-normalLiteral->y);
            scissor={x,y,x+1,y+1};
        }
        if(reflectionControl) {
            const LONG x=static_cast<LONG>(reflectionControl->x),y=static_cast<LONG>(view.height-1-reflectionControl->y);
            scissor={x,y,x+1,y+1};
            list->SetGraphicsRoot32BitConstants(WaterGraphicsPipeline::primitiveRoot,1,&reflectionControl->page,0);
        }
        if(guardControl) {
            const LONG x=static_cast<LONG>(guardControl->x),y=static_cast<LONG>(view.height-1-guardControl->y);
            scissor={x,y,x+1,y+1};
            if(guardControl->depthUv)
                list->SetGraphicsRoot32BitConstants(WaterGraphicsPipeline::primitiveRoot,2,guardControl->guardUv.data(),0);
            else list->SetGraphicsRoot32BitConstants(WaterGraphicsPipeline::primitiveRoot,1,&guardControl->waterZ,0);
        }
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        for(std::size_t index=0;index<m->resources.draws().size();++index)
        {
            if(normalLiteral) list->SetPipelineState(index==normalLiteral->draw?
                m->normalLiteralPipeline.pipeline():m->pipeline.pipeline());
            if(referenceConstants) list->SetGraphicsRootConstantBufferView(WaterGraphicsPipeline::constantRoot,
                m->glReferenceBuffer.address(index));
            else {
                const auto constants=waterDrawConstants(view.matrices[index],source.parameters(),view.width,view.height,inputMode);
                static_assert(constants.size()==WaterGraphicsPipeline::constantWords,"default water root ABI unchanged");
                list->SetGraphicsRoot32BitConstants(WaterGraphicsPipeline::constantRoot,
                    WaterGraphicsPipeline::constantWords,constants.data(),0);
            }
            const auto& draw=m->resources.draws()[index];
            if(referenceStages) {
                const std::uint32_t ownership[]={draw.firstIndex/3,static_cast<std::uint32_t>(index)};
                list->SetGraphicsRoot32BitConstants(WaterGraphicsPipeline::primitiveRoot,2,ownership,0);
            }
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        for(unsigned index=0;index<m->targets.planes();++index)
            transition(list,m->targets.resource(index),index==3?D3D12_RESOURCE_STATE_DEPTH_WRITE:
                D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(m->termDiagnostics) for(unsigned index=0;index<WaterTermTargets::planeCount;++index)
            transition(list,m->terms.resource(index),D3D12_RESOURCE_STATE_RENDER_TARGET,
                D3D12_RESOURCE_STATE_COPY_SOURCE);
        m->uvFoldedInactive=uvFolded && !uvFolded->active;
        if(m->uvFoldedInactive) { m->uvFoldedIdentity=source.identity(); m->uvFoldedFloorDepth=uvFolded->floorDepth; }
        m->poisoned=false; m->output=true; m->recorded=true; return S_OK;
    }
    HRESULT recordNormalLiteralControl(const WaterSnapshot& source,const WaterFrameView& view,
        const WaterNormalLiteralControl& control,bool& retainedPipeline) {
        retainedPipeline=false;
        if(!m || m->poisoned || m->recorded || !m->targets.resource(0) || !m->targets.depth()) return E_INVALIDARG;
        const auto desc=m->targets.resource(0)->GetDesc();
        if(desc.Width!=view.width || desc.Height!=view.height) return E_INVALIDARG;
        auto* color=m->targets.resource(0); auto* depth=m->targets.depth(); const auto generation=m->targets.generations();
        const HRESULT hr=record(source,view,false,false,false,false,false,false,false,false,false,false,false,nullptr,nullptr,
            false,WaterPrimitiveStage::None,WaterUvStage::None,WaterUvObservation::Interpolation,nullptr,nullptr,nullptr,
            WaterObserverIsolation::None,WaterWarpCandidate::None,&control);
        if(FAILED(hr)) return hr;
        retainedPipeline=m->normalLiteralPipeline.normalLiteralIdentity(m->pipeline) &&
            color==m->targets.resource(0) && depth==m->targets.depth() && generation==m->targets.generations();
        if(!retainedPipeline) { m->poisoned=true; return E_UNEXPECTED; }
        return S_OK;
    }
    HRESULT recordObserverIsolation(const WaterSnapshot& source,const WaterFrameView& view,
        WaterObserverIsolation mode,bool& retainedShaders) {
        retainedShaders=false;
        if(!m || m->poisoned || m->recorded || mode==WaterObserverIsolation::None || !validWaterObserverIsolation(mode) ||
            source.identity().frame!=m->identity.frame || !m->targets.resource(0) || !m->targets.depth()) return E_INVALIDARG;
        const auto desc=m->targets.resource(0)->GetDesc();
        if(desc.Width!=view.width || desc.Height!=view.height) return E_INVALIDARG;
        auto* color=m->targets.resource(0); auto* depth=m->targets.depth();
        const auto generation=m->targets.generations();
        const HRESULT hr=record(source,view,false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,
            true,WaterPrimitiveStage::None,WaterUvStage::None,WaterUvObservation::Interpolation,nullptr,nullptr,nullptr,mode);
        if(FAILED(hr)) return hr;
        retainedShaders=m->observerIsolationPipelines[static_cast<unsigned>(mode)-1].isolationIdentity(
            m->pipeline,m->interpolationPipeline,mode) && color==m->targets.resource(0) &&
            depth==m->targets.depth() && generation==m->targets.generations();
        if(!retainedShaders) { m->poisoned=true; return E_UNEXPECTED; }
        return S_OK;
    }
    HRESULT compareObserverIsolationPixelBytecode(WaterObserverIsolation mode,bool& exact) const {
        exact=false;
        if(!m || mode==WaterObserverIsolation::None || !validWaterObserverIsolation(mode)) return E_INVALIDARG;
        const auto& control=m->observerIsolationPipelines[static_cast<unsigned>(mode)-1];
        if(!control.isolationIdentity(m->pipeline,m->interpolationPipeline,mode)) return E_UNEXPECTED;
        return control.comparePixelBytecode(m->interpolationPipeline,exact);
    }
    // Private candidate PS shares the cached ORIGINAL VS/root/raster ABI.
    // Caller retains immutable original constants/inputs and must gate outputs.
    HRESULT recordGuardFoldedCandidate(const WaterSnapshot& source,const WaterFrameView& view,bool active,bool& retainedPipeline) {
        return recordGuardCandidate(source,view,active?WaterWarpCandidate::Folded:WaterWarpCandidate::Inactive,retainedPipeline);
    }
    HRESULT recordGuardCandidate(const WaterSnapshot& source,const WaterFrameView& view,WaterWarpCandidate mode,bool& retainedPipeline) {
        retainedPipeline=false;
        if(!validWaterWarpCandidate(mode) || mode==WaterWarpCandidate::None ||
            !m || m->poisoned || m->recorded || !m->termDiagnostics || !m->productionOptics ||
            source.identity().frame!=m->identity.frame || !m->targets.resource(0) || !m->targets.depth()) return E_INVALIDARG;
        const auto desc=m->targets.resource(0)->GetDesc();
        if(desc.Width!=view.width || desc.Height!=view.height) return E_INVALIDARG;
        auto* color=m->targets.resource(0); auto* depth=m->targets.depth(); const auto generation=m->targets.generations();
        auto* root=m->pipeline.root(); auto* raster=m->pipeline.pipeline();
        const auto vertex=m->pipeline.vertexBytecode(),pixel=m->pipeline.pixelBytecode();
        const HRESULT hr=record(source,view,false,false,false,false,false,false,false,false,false,false,false,
            nullptr,nullptr,false,WaterPrimitiveStage::None,WaterUvStage::None,WaterUvObservation::Interpolation,
            nullptr,nullptr,nullptr,WaterObserverIsolation::None,mode);
        if(FAILED(hr)) return hr;
        retainedPipeline=m->warpCandidatePipelines[static_cast<unsigned>(mode)-1].warpCandidateIdentity(m->pipeline,mode) &&
            root==m->pipeline.root() && raster==m->pipeline.pipeline() &&
            vertex.pShaderBytecode==m->pipeline.vertexBytecode().pShaderBytecode &&
            pixel.pShaderBytecode==m->pipeline.pixelBytecode().pShaderBytecode &&
            color==m->targets.resource(0) && depth==m->targets.depth() && generation==m->targets.generations();
        if(!retainedPipeline) { m->poisoned=true; return E_UNEXPECTED; }
        return S_OK;
    }
    HRESULT recordOriginalViewport(const WaterSnapshot& source,const WaterFrameView& view,
        WaterOriginalViewportStage stage,bool& retainedPipeline) {
        retainedPipeline=false;
        if(stage==WaterOriginalViewportStage::None || !validWaterOriginalViewportStage(stage) ||
            !m || m->poisoned || m->recorded || !m->termDiagnostics || !m->productionOptics ||
            source.identity().frame!=m->identity.frame || !m->targets.resource(0) || !m->targets.depth()) return E_INVALIDARG;
        const auto desc=m->targets.resource(0)->GetDesc();
        if(desc.Width!=view.width || desc.Height!=view.height) return E_INVALIDARG;
        auto* color=m->targets.resource(0); auto* depth=m->targets.depth(); const auto generation=m->targets.generations();
        auto* root=m->pipeline.root(); auto* raster=m->pipeline.pipeline();
        const auto vertex=m->pipeline.vertexBytecode(),pixel=m->pipeline.pixelBytecode();
        const HRESULT hr=record(source,view,false,false,false,false,false,false,false,false,false,false,false,
            nullptr,nullptr,false,WaterPrimitiveStage::None,WaterUvStage::None,WaterUvObservation::Interpolation,
            nullptr,nullptr,nullptr,WaterObserverIsolation::None,WaterWarpCandidate::None,nullptr,stage);
        if(FAILED(hr)) return hr;
        retainedPipeline=m->pipeline.originalViewportIdentity() && root==m->pipeline.root() && raster==m->pipeline.pipeline() &&
            vertex.pShaderBytecode==m->pipeline.vertexBytecode().pShaderBytecode &&
            pixel.pShaderBytecode==m->pipeline.pixelBytecode().pShaderBytecode &&
            color==m->targets.resource(0) && depth==m->targets.depth() && generation==m->targets.generations();
        if(!retainedPipeline) { m->poisoned=true; return E_UNEXPECTED; }
        return S_OK;
    }
    // Diagnostic API only; ordinary record/presentation never selects this.
    HRESULT recordOriginalWaveUv(const WaterSnapshot& source,const WaterFrameView& view,
        WaterOriginalWaveUvStage stage,bool& retainedPipeline){
        retainedPipeline=false;
        if(stage==WaterOriginalWaveUvStage::None || !validWaterOriginalWaveUvStage(stage) || !m || m->poisoned || m->recorded ||
            m->privateWaveUvStage!=WaterOriginalWaveUvStage::None || !m->termDiagnostics || !m->productionOptics ||
            source.identity().frame!=m->identity.frame || !m->targets.resource(0) || !m->targets.depth())return E_INVALIDARG;
        const auto desc=m->targets.resource(0)->GetDesc();if(desc.Width!=view.width || desc.Height!=view.height)return E_INVALIDARG;
        auto* color=m->targets.resource(0);auto* depth=m->targets.depth();const auto generation=m->targets.generations();
        auto* root=m->pipeline.root();auto* raster=m->pipeline.pipeline();const auto vertex=m->pipeline.vertexBytecode(),pixel=m->pipeline.pixelBytecode();
        HRESULT hr=waterOriginalWaveRefractionStage(stage)?m->pipeline.createOriginalWaveRefractionStages(m->device.Get()):
            m->pipeline.createOriginalWaveUvStages(m->device.Get());if(FAILED(hr))return hr;
        m->privateWaveUvStage=stage;
        try{hr=record(source,view);}catch(...){m->privateWaveUvStage=WaterOriginalWaveUvStage::None;throw;}
        m->privateWaveUvStage=WaterOriginalWaveUvStage::None;
        if(FAILED(hr))return hr;
        retainedPipeline=m->pipeline.originalWaveUvIdentity() && root==m->pipeline.root() && raster==m->pipeline.pipeline() &&
            vertex.pShaderBytecode==m->pipeline.vertexBytecode().pShaderBytecode && pixel.pShaderBytecode==m->pipeline.pixelBytecode().pShaderBytecode &&
            color==m->targets.resource(0) && depth==m->targets.depth() && generation==m->targets.generations();
        if(!retainedPipeline){m->poisoned=true;return E_UNEXPECTED;}return S_OK;
    }
    HRESULT recordOriginalReplay(const WaterSnapshot& source,const WaterFrameView& view,bool& retainedPipeline) {
        retainedPipeline=false;
        if(!m || m->poisoned || m->recorded || source.identity().frame!=m->identity.frame ||
            !m->targets.resource(0) || !m->targets.depth()) return E_INVALIDARG;
        const auto desc=m->targets.resource(0)->GetDesc();
        if(desc.Width!=view.width || desc.Height!=view.height) return E_INVALIDARG;
        const auto vertex=m->pipeline.vertexBytecode(),pixel=m->pipeline.pixelBytecode();
        auto* root=m->pipeline.root(); auto* raster=m->pipeline.pipeline();
        auto* color=m->targets.resource(0); auto* depth=m->targets.depth();
        const auto generation=m->targets.generations();
        if(!vertex.pShaderBytecode || !pixel.pShaderBytecode || !root || !raster) return E_UNEXPECTED;
        const HRESULT hr=record(source,view); if(FAILED(hr)) return hr;
        const auto afterVertex=m->pipeline.vertexBytecode(),afterPixel=m->pipeline.pixelBytecode();
        retainedPipeline=vertex.pShaderBytecode==afterVertex.pShaderBytecode && vertex.BytecodeLength==afterVertex.BytecodeLength &&
            pixel.pShaderBytecode==afterPixel.pShaderBytecode && pixel.BytecodeLength==afterPixel.BytecodeLength &&
            root==m->pipeline.root() && raster==m->pipeline.pipeline() && color==m->targets.resource(0) &&
            depth==m->targets.depth() && generation==m->targets.generations();
        if(!retainedPipeline) { m->poisoned=true; return E_UNEXPECTED; }
        return S_OK;
    }
    HRESULT recordUvFoldedCalculation() {
        if(!m || m->poisoned || !m->termDiagnostics || !m->productionOptics || !m->output ||
            !m->uvFoldedInactive || m->recorded) return E_UNEXPECTED;
        HRESULT hr=m->commands.ready(); if(FAILED(hr)) return hr;
        hr=m->uvFoldedCompute.prepare(m->device.Get(),m->terms.resource(1),m->terms.resource(2),m->resources.sceneDepthResource()); if(FAILED(hr)) return hr;
        hr=m->commands.begin(m->uvFoldedCompute.pipeline()); if(FAILED(hr)) return hr;
        discardFolded(); m->poisoned=true;
        m->output=m->explicitOutput=m->depthControlOutput=m->projectionOutput=m->shadowSampleOutput=m->vertexOutput=false;
        if(!m->uvFoldedCompute.record(m->commands.list(),m->device.Get(),m->terms.resource(1),m->terms.resource(2),m->inverseProjection,
            m->resources.sceneDepthResource(),m->uvFoldedFloorDepth)) return E_UNEXPECTED;
        m->poisoned=false; m->uvFoldedOutput=true; m->recorded=true; return S_OK;
    }
    HRESULT copyUvFoldedCalculation(std::vector<float>& result) const {
        result.clear(); if(!m || m->poisoned || !m->uvFoldedOutput || !m->uvFoldedRetired || m->recorded) return E_UNEXPECTED;
        return m->uvFoldedCompute.copy(result);
    }
    HRESULT copyUvFoldedEvidence(std::vector<std::array<float,4>>& result) const {
        result.clear(); if(!m || m->poisoned || !m->uvFoldedOutput || !m->uvFoldedRetired || m->recorded) return E_UNEXPECTED;
        return m->uvFoldedCompute.copyEvidence(result);
    }
    HRESULT recordExplicitNormal(const std::vector<WaterExplicitInputs>& points)
    {
        if(!m || m->poisoned || !m->termDiagnostics || points.empty() ||
           points.size()>WaterExplicitSampleProbe::maximumPoints) return E_INVALIDARG;
        for(const auto& point:points) if(!validWaterExplicitPacket(point)) return E_INVALIDARG;
        HRESULT hr=m->commands.ready(); if(FAILED(hr)) return hr;
        hr=m->explicitProbe.create(m->device.Get()); if(FAILED(hr)) return hr;
        m->resources.retireUploads(); m->output=false; m->explicitOutput=false; m->explicitRetired=false;
        m->depthControlOutput=false; m->depthControlRetired=false;
        m->projectionOutput=false; m->projectionRetired=false;
        m->shadowSampleOutput=false; m->shadowSampleRetired=false;
        hr=m->commands.begin(m->explicitProbe.pipeline()); if(FAILED(hr)) return hr;
        discardFolded();
        m->vertexOutput=m->vertexRetired=false;
        m->poisoned=true;
        if(!m->resources.recordUploads(m->commands.list()) ||
           !m->explicitProbe.record(m->commands.list(),m->resources.srvHeap(),m->resources.samplerHeap(),points))
            return E_UNEXPECTED;
        m->poisoned=false; m->explicitOutput=true; m->recorded=true; return S_OK;
    }
    HRESULT copyExplicitNormal(unsigned point,WaterExplicitSamples& result) const
    {
        result={};
        if(!m || m->poisoned || !m->explicitOutput || !m->explicitRetired) return E_UNEXPECTED;
        return m->explicitProbe.copy(point,result);
    }
    HRESULT recordDepthControl(const std::vector<WaterDepthInputs>& points)
    {
        if(!m || m->poisoned || !m->termDiagnostics || !m->resources.hasScene() || points.empty() ||
           points.size()>WaterExplicitSampleProbe::maximumPoints) return E_INVALIDARG;
        for(const auto& point:points)
            if(!validWaterDepthInputs(point,m->resources.sceneWidth(),m->resources.sceneHeight())) return E_INVALIDARG;
        HRESULT hr=m->commands.ready(); if(FAILED(hr)) return hr;
        hr=m->depthProbe.create(m->device.Get(),true); if(FAILED(hr)) return hr;
        m->resources.retireUploads(); m->output=false; m->explicitOutput=false; m->explicitRetired=false;
        m->depthControlOutput=false; m->depthControlRetired=false;
        m->projectionOutput=false; m->projectionRetired=false;
        m->shadowSampleOutput=false; m->shadowSampleRetired=false;
        hr=m->commands.begin(m->depthProbe.pipeline()); if(FAILED(hr)) return hr;
        discardFolded();
        m->vertexOutput=m->vertexRetired=false;
        m->poisoned=true;
        if(!m->resources.recordUploads(m->commands.list()) ||
           !m->depthProbe.record(m->commands.list(),m->resources.srvHeap(),m->resources.samplerHeap(),
               points,m->resources.sceneWidth(),m->resources.sceneHeight())) return E_UNEXPECTED;
        m->poisoned=false; m->depthControlOutput=true; m->recorded=true; return S_OK;
    }
    HRESULT copyDepthControl(unsigned point,WaterDepthSamples& result) const
    {
        result={};
        if(!m || m->poisoned || !m->depthControlOutput || !m->depthControlRetired) return E_UNEXPECTED;
        return m->depthProbe.copy(point,result);
    }
    HRESULT recordShadowControl(const std::vector<WaterShadowTapInputs>& points)
    {
        if(!m || m->poisoned || !m->termDiagnostics || !m->shadow || points.empty() ||
           points.size()>WaterShadowSampleProbe::maximumPoints) return E_INVALIDARG;
        for(const auto& point:points) if(!validWaterShadowTapInputs(point)) return E_INVALIDARG;
        HRESULT hr=m->commands.ready(); if(FAILED(hr)) return hr;
        hr=m->shadowSampleProbe.create(m->device.Get()); if(FAILED(hr)) return hr;
        m->resources.retireUploads(); m->output=false; m->explicitOutput=false; m->explicitRetired=false;
        m->depthControlOutput=false; m->depthControlRetired=false;
        m->projectionOutput=false; m->projectionRetired=false;
        m->shadowSampleOutput=false; m->shadowSampleRetired=false;
        hr=m->commands.begin(m->shadowSampleProbe.pipeline()); if(FAILED(hr)) return hr;
        discardFolded();
        m->vertexOutput=m->vertexRetired=false;
        m->poisoned=true;
        if(!m->resources.recordUploads(m->commands.list()) ||
           !m->shadowSampleProbe.record(m->commands.list(),m->resources.srvHeap(),m->resources.samplerHeap(),points))
            return E_UNEXPECTED;
        m->poisoned=false; m->shadowSampleOutput=true; m->recorded=true; return S_OK;
    }
    HRESULT copyShadowControl(unsigned point,WaterShadowTapSamples& result) const
    {
        result={};
        if(!m || m->poisoned || !m->shadowSampleOutput || !m->shadowSampleRetired) return E_UNEXPECTED;
        return m->shadowSampleProbe.copy(point,result);
    }
    HRESULT recordProjectionControl(const std::vector<WaterProjectionInputs>& points,bool folded=false)
    {
        if(!m || m->poisoned || !m->termDiagnostics || !m->productionOptics || points.empty() ||
           points.size()>WaterExplicitSampleProbe::maximumPoints) return E_INVALIDARG;
        for(const auto& point:points) if(!validWaterProjectionInputs(point)) return E_INVALIDARG;
        HRESULT hr=m->commands.ready(); if(FAILED(hr)) return hr;
        auto& probe=folded?m->foldedProjectionProbe:m->projectionProbe;
        hr=probe.create(m->device.Get(),false,true,folded); if(FAILED(hr)) return hr;
        m->resources.retireUploads(); m->output=false; m->explicitOutput=false; m->explicitRetired=false;
        m->depthControlOutput=false; m->depthControlRetired=false;
        m->projectionOutput=false; m->projectionRetired=false;
        m->shadowSampleOutput=false; m->shadowSampleRetired=false;
        hr=m->commands.begin(probe.pipeline()); if(FAILED(hr)) return hr;
        discardFolded();
        m->vertexOutput=m->vertexRetired=false;
        m->poisoned=true;
        if(!probe.record(m->commands.list(),m->resources.srvHeap(),m->resources.samplerHeap(),
            points,0,0,&m->inverseProjection)) return E_UNEXPECTED;
        m->poisoned=false; m->projectionOutput=true; m->foldedProjectionOutput=folded; m->recorded=true; return S_OK;
    }
    HRESULT copyProjectionControl(unsigned point,WaterProjectionSamples& result) const
    {
        result={};
        if(!m || m->poisoned || !m->projectionOutput || !m->projectionRetired) return E_UNEXPECTED;
        return (m->foldedProjectionOutput?m->foldedProjectionProbe:m->projectionProbe).copy(point,result);
    }
    ID3D12GraphicsCommandList* readbackCommands() const { return m && !m->poisoned && m->recorded?m->commands.list():nullptr; }
    ID3D12Resource* output(unsigned index) const { return m && !m->poisoned && m->output?m->targets.resource(index):nullptr; }
    ID3D12Resource* sceneColorResource() const { return m && !m->poisoned && m->resources.hasScene()?m->resources.sceneColorResource():nullptr; }
    ID3D12Resource* sceneDepthResource() const { return m && !m->poisoned && m->resources.hasScene()?m->resources.sceneDepthResource():nullptr; }
    ID3D12Resource* depthOutput() const { return m && !m->poisoned && m->output?m->targets.depth():nullptr; }
    bool resolvedCoverage() const { return m && m->colorOutput==WaterColorOutput::ResolvedCoverage; }
    bool rasterCoverage() const { return m && m->colorOutput==WaterColorOutput::RasterCoverage; }
    bool nativeDirectionalShadows() const { return m && m->resources.nativeDirectionalShadows(); }
    unsigned shadowDepthUploadCount() const { return m?m->resources.shadowDepthUploadCount():0u; }
    ID3D12Resource* termOutput(unsigned index) const
        { return m && m->termDiagnostics && !m->poisoned && m->output?m->terms.resource(index):nullptr; }
    bool poisoned() const { return m && (m->poisoned || m->commands.poisoned()); }
    HRESULT submit() { if(!m || m->poisoned || !m->recorded) return E_UNEXPECTED;
        m->recorded=false; const HRESULT hr=m->commands.submit(); if(FAILED(hr)) { m->poisoned=true; m->output=false; } return hr; }
    HRESULT wait(DWORD timeout=5000) { if(!m || m->poisoned || (!m->output && !m->explicitOutput && !m->depthControlOutput && !m->projectionOutput && !m->shadowSampleOutput && !m->vertexOutput && !m->uvFoldedOutput) || m->recorded) return E_UNEXPECTED;
        HRESULT hr=m->commands.wait(timeout); if(FAILED(hr)) { if(m->commands.poisoned()) { m->poisoned=true; m->output=false; } return hr; }
        m->resources.retireUploads(); hr=m->commands.ready();
        if(SUCCEEDED(hr) && m->explicitOutput) m->explicitRetired=true;
        if(SUCCEEDED(hr) && m->depthControlOutput) m->depthControlRetired=true;
        if(SUCCEEDED(hr) && m->projectionOutput) m->projectionRetired=true;
        if(SUCCEEDED(hr) && m->shadowSampleOutput) m->shadowSampleRetired=true;
        if(SUCCEEDED(hr) && m->vertexOutput) m->vertexRetired=true;
        if(SUCCEEDED(hr) && m->uvFoldedOutput) m->uvFoldedRetired=m->uvFoldedReady=true;
        return hr; }
};
}
