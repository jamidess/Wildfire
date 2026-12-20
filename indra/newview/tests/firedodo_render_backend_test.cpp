// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Standalone CPU capability/registration behavior. No device or viewer fixture.
#include "../firedodo_render_backend.h"

#include <cstdio>

namespace
{
using namespace firedodo_render;
unsigned checks = 0;
unsigned failures = 0;

void check(bool condition, const char* message)
{
    ++checks;
    if (!condition)
    {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

const BackendKey gl{10, 3, BackendKind::OpenGL};
const BackendKey native{20, 5, BackendKind::D3D12};

BackendRecord makeGl()
{
    BackendRecord result{};
    result.key = gl;
    result.capabilities.features = NativeScene | NativePresent | CompleteCpuMipChain;
    result.capabilities.formatUsage = {ShaderSample | RenderTarget, ShaderSample, 0};
    result.capabilities.limits = {1024, 11, 1024 * 1024};
    return result;
}

BackendRecord makeNative()
{
    BackendRecord result{};
    result.key = native;
    result.capabilities.features = AsyncTextureUpload | AsyncGeometryUpload | CompleteCpuMipChain;
    result.capabilities.formatUsage = {CopyDestination | ShaderSample | RenderTarget,
        CopyDestination | ShaderSample, CopyDestination | ShaderSample};
    result.capabilities.limits = {4096, 8, 4 * 1024 * 1024};
    return result;
}

CapabilityRequest textureRequest()
{
    CapabilityRequest result{};
    result.requiredFeatures = AsyncTextureUpload | CompleteCpuMipChain;
    result.uploadBytes = 4096;
    result.texture = TextureRequest{TextureFormat::RGBA8Srgb, CopyDestination | ShaderSample, 32, 32, 6};
    return result;
}

void missingAndExactIdentity()
{
    BackendRegistry registry;
    auto request = textureRequest();
    check(registry.query(native, request) == QueryResult::NotRegistered, "missing backend is explicit");
    check(registry.registerBackend(makeGl()) == RegistryCheck::Ready, "register GL metadata");
    check(registry.query(native, request) == QueryResult::NotRegistered, "missing native never falls back to GL");
    check(registry.registerBackend(makeNative()) == RegistryCheck::Ready, "register native metadata");
    check(registry.query(native, request) == QueryResult::Supported, "exact owner advertises requested upload");
    check(registry.query({20, 4, BackendKind::D3D12}, request) == QueryResult::StaleEpoch,
        "old device epoch cannot borrow current capabilities");
    check(registry.query({20, 6, BackendKind::D3D12}, request) == QueryResult::StaleEpoch,
        "unregistered future epoch cannot borrow capabilities");
    check(registry.query({99, 5, BackendKind::D3D12}, request) == QueryResult::NotRegistered,
        "wrong owner identity is not a kind lookup");
    check(registry.query({20, 5, BackendKind::OpenGL}, request) == QueryResult::NotRegistered,
        "wrong kind cannot alias owner identity");
    check(registry.query(gl, request) == QueryResult::UnsupportedFeature,
        "known backend may explicitly lack async upload");
    CapabilityRequest present;
    present.requiredFeatures = NativePresent;
    check(registry.query(gl, present) == QueryResult::Supported, "pure feature query needs no fabricated texture");
    check(registry.query(native, present) == QueryResult::UnsupportedFeature,
        "native backend metadata does not imply native presentation");
}

void formatsAndLimits()
{
    BackendRegistry registry;
    check(registry.registerBackend(makeNative()) == RegistryCheck::Ready, "format test registers owner");
    auto request = textureRequest();
    request.requiredFeatures |= GpuMipGeneration;
    check(registry.query(native, request) == QueryResult::UnsupportedFeature,
        "complete CPU chain support does not imply GPU mip generation");
    request = textureRequest();
    request.texture->usage |= RenderTarget;
    check(registry.query(native, request) == QueryResult::UnsupportedFormat,
        "sampling support does not imply render-target usage for same format");
    request.texture->format = TextureFormat::RGBA8Linear;
    check(registry.query(native, request) == QueryResult::Supported,
        "different explicitly supported format may satisfy requested usage");
    request.texture->format = TextureFormat::RGBA32Float;
    request.texture->usage = CopyDestination | ShaderSample;
    check(registry.query(native, request) == QueryResult::Supported, "float format advertises exact usage");
    request.texture->width = 4097;
    check(registry.query(native, request) == QueryResult::LimitExceeded, "width over extent limit rejected");
    request.texture->width = 32;
    request.texture->height = 4097;
    check(registry.query(native, request) == QueryResult::LimitExceeded, "height over extent limit rejected");
    request.texture->width = request.texture->height = 512;
    request.texture->mipLevels = 9;
    check(registry.query(native, request) == QueryResult::LimitExceeded,
        "valid mip chain can exceed advertised backend mip limit");
    request.texture->mipLevels = 8;
    request.uploadBytes = 4 * 1024 * 1024;
    check(registry.query(native, request) == QueryResult::Supported, "exact byte and mip limits supported");
    ++request.uploadBytes;
    check(registry.query(native, request) == QueryResult::LimitExceeded, "one byte over upload limit rejected");
    request = {};
    request.requiredFeatures = AsyncGeometryUpload;
    request.uploadBytes = 4 * 1024 * 1024 + 1;
    check(registry.query(native, request) == QueryResult::LimitExceeded,
        "geometry feature-only query still checks upload limit");
    auto absentFloat = makeNative();
    absentFloat.key.identity = 30;
    absentFloat.capabilities.formatUsage[static_cast<std::size_t>(TextureFormat::RGBA32Float)] = 0;
    check(registry.registerBackend(absentFloat) == RegistryCheck::Ready, "different same-kind owner permitted");
    request = textureRequest();
    request.texture->format = TextureFormat::RGBA32Float;
    check(registry.query(absentFloat.key, request) == QueryResult::UnsupportedFormat,
        "zero usage means format unsupported even if another backend supports it");
}

void explicitReplacementAndBound()
{
    BackendRegistry registry;
    auto record = makeNative();
    check(registry.registerBackend(record) == RegistryCheck::Ready, "replacement test registers owner");
    record.capabilities.features |= NativePresent;
    check(registry.registerBackend(record) == RegistryCheck::Duplicate, "same key cannot silently replace metadata");
    CapabilityRequest present;
    present.requiredFeatures = NativePresent;
    check(registry.query(native, present) == QueryResult::UnsupportedFeature, "duplicate leaves original metadata intact");
    record.key.deviceEpoch = 6;
    check(registry.registerBackend(record) == RegistryCheck::ReplacementRequiresUnregister,
        "new epoch requires explicit removal of exact old owner");
    check(registry.unregisterBackend(record.key) == RegistryCheck::StaleEpoch && registry.size() == 1,
        "wrong epoch cannot unregister current owner");
    check(registry.unregisterBackend({20, 5, BackendKind::OpenGL}) == RegistryCheck::NotRegistered,
        "wrong kind cannot unregister current owner");
    check(registry.unregisterBackend(native) == RegistryCheck::Ready && registry.size() == 0,
        "exact unregister frees metadata slot");
    check(registry.registerBackend(record) == RegistryCheck::Ready, "replacement admitted only after removal");
    check(registry.query(native, present) == QueryResult::StaleEpoch, "old key becomes stale after replacement");
    check(registry.query(record.key, present) == QueryResult::Supported, "new epoch exposes new metadata");
    check(registry.registerBackend(makeGl()) == RegistryCheck::Ready && registry.size() == BackendRegistry::capacity,
        "two records fill registry");
    auto third = makeNative();
    third.key.identity = 99;
    check(registry.registerBackend(third) == RegistryCheck::CapacityExceeded && registry.size() == 2,
        "third independent owner rejected without growth");
    check(registry.unregisterBackend({99, 5, BackendKind::D3D12}) == RegistryCheck::NotRegistered,
        "failed registration left no owner");
    check(registry.unregisterBackend(record.key) == RegistryCheck::Ready &&
        registry.query(gl, CapabilityRequest{NativePresent, 0, {}}) == QueryResult::Supported,
        "unregister compaction preserves other record");
    check(registry.unregisterBackend(record.key) == RegistryCheck::NotRegistered,
        "double unregister has explicit result");
    check(registry.registerBackend(third) == RegistryCheck::Ready && registry.size() == 2,
        "freed slot can be reused by explicit new owner");
}

void invalidRequestsAndRecords()
{
    BackendRegistry registry;
    check(registry.registerBackend(makeNative()) == RegistryCheck::Ready, "invalid tests register valid owner");
    auto request = textureRequest();
    const auto invalid64 = std::numeric_limits<std::uint64_t>::max();
    const auto invalid32 = std::numeric_limits<std::uint32_t>::max();
    check(registry.query({}, request) == QueryResult::InvalidRequest, "zero backend key invalid");
    check(registry.query({20, invalid64, BackendKind::D3D12}, request) == QueryResult::InvalidRequest,
        "epoch sentinel invalid");
    check(registry.query({20, 5, static_cast<BackendKind>(255)}, request) == QueryResult::InvalidRequest,
        "unknown backend kind invalid");
    check(registry.query(native, {}) == QueryResult::InvalidRequest, "empty capability request invalid");
    request.requiredFeatures |= 1u << 31;
    check(registry.query(native, request) == QueryResult::InvalidRequest, "unknown requested feature bit invalid");
    request = textureRequest();
    request.texture->format = static_cast<TextureFormat>(255);
    check(registry.query(native, request) == QueryResult::InvalidRequest, "invalid texture enum cannot index array");
    request = textureRequest();
    request.texture->usage = 0;
    check(registry.query(native, request) == QueryResult::InvalidRequest, "texture query must request actual usage");
    request.texture->usage = 1u << 31;
    check(registry.query(native, request) == QueryResult::InvalidRequest, "unknown requested usage bit invalid");
    request = textureRequest();
    request.texture->width = 0;
    check(registry.query(native, request) == QueryResult::InvalidRequest, "zero width invalid");
    request.texture->width = invalid32;
    check(registry.query(native, request) == QueryResult::InvalidRequest, "unbounded width sentinel invalid");
    request = textureRequest();
    request.texture->mipLevels = 0;
    check(registry.query(native, request) == QueryResult::InvalidRequest, "zero mip count invalid");
    request.texture->mipLevels = 7;
    check(registry.query(native, request) == QueryResult::InvalidRequest,
        "more levels than physical extent allows is invalid rather than unsupported");
    request = textureRequest();
    request.uploadBytes = invalid64;
    check(registry.query(native, request) == QueryResult::InvalidRequest, "unbounded upload request invalid");
    auto record = makeGl();
    record.key.identity = 0;
    check(registry.registerBackend(record) == RegistryCheck::InvalidArgument, "zero owner record rejected");
    record = makeGl();
    record.capabilities.features |= 1u << 31;
    check(registry.registerBackend(record) == RegistryCheck::InvalidArgument, "unknown advertised feature rejected");
    record = makeGl();
    record.capabilities.formatUsage[0] |= 1u << 31;
    check(registry.registerBackend(record) == RegistryCheck::InvalidArgument, "unknown advertised format usage rejected");
    record = makeGl();
    record.capabilities.limits.maxUploadBytes = 0;
    check(registry.registerBackend(record) == RegistryCheck::InvalidArgument, "zero upload bound rejected");
    record.capabilities.limits.maxUploadBytes = invalid64;
    check(registry.registerBackend(record) == RegistryCheck::InvalidArgument, "unbounded upload sentinel rejected");
    record = makeGl();
    record.capabilities.limits.maxTextureExtent = 0;
    check(registry.registerBackend(record) == RegistryCheck::InvalidArgument, "zero extent bound rejected");
    record.capabilities.limits.maxTextureExtent = invalid32;
    check(registry.registerBackend(record) == RegistryCheck::InvalidArgument, "unbounded extent sentinel rejected");
    record = makeGl();
    record.capabilities.limits.maxMipLevels = 0;
    check(registry.registerBackend(record) == RegistryCheck::InvalidArgument, "zero mip bound rejected");
    record.capabilities.limits.maxMipLevels = 12;
    check(registry.registerBackend(record) == RegistryCheck::InvalidArgument,
        "impossible advertised mip bound rejected");
    check(registry.unregisterBackend({}) == RegistryCheck::InvalidArgument && registry.size() == 1,
        "invalid unregister cannot change registry");
    check(registry.query(native, textureRequest()) == QueryResult::Supported,
        "rejected metadata and requests leave valid record intact");
}
}

int main()
{
    missingAndExactIdentity();
    formatsAndLimits();
    explicitReplacementAndBound();
    invalidRequestsAndRecords();
    std::printf("%s: %u checks, %u failures\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures ? 1 : 0;
}
