// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Diagnostic CPU preparation outcome. This never grants publication or GPU readiness.
#pragma once
#include <cstdint>

namespace firedodo_native
{
enum class TexturePrepareRawReason : std::uint8_t
{
    NotObserved, Prepared, UploadUnavailable, Disabled, InvalidResource, NullPixels,
    InvalidExtent, UnsupportedComponents, ByteCountMismatch, TextureByteLimit,
    DiscardOutOfRange, SequenceExhausted, TagExhausted, StaleUpload, BusyUpload,
    Removed, EntriesFull, JobsFull, ByteBudget, PayloadConstructionFailed
};

inline const char* texturePrepareRawReasonName(TexturePrepareRawReason value) noexcept
{
    switch (value)
    {
#define FIREDODO_PREPARE_REASON_NAME(name) case TexturePrepareRawReason::name: return #name;
    FIREDODO_PREPARE_REASON_NAME(NotObserved) FIREDODO_PREPARE_REASON_NAME(Prepared)
    FIREDODO_PREPARE_REASON_NAME(UploadUnavailable) FIREDODO_PREPARE_REASON_NAME(Disabled)
    FIREDODO_PREPARE_REASON_NAME(InvalidResource) FIREDODO_PREPARE_REASON_NAME(NullPixels)
    FIREDODO_PREPARE_REASON_NAME(InvalidExtent) FIREDODO_PREPARE_REASON_NAME(UnsupportedComponents)
    FIREDODO_PREPARE_REASON_NAME(ByteCountMismatch) FIREDODO_PREPARE_REASON_NAME(TextureByteLimit)
    FIREDODO_PREPARE_REASON_NAME(DiscardOutOfRange) FIREDODO_PREPARE_REASON_NAME(SequenceExhausted)
    FIREDODO_PREPARE_REASON_NAME(TagExhausted) FIREDODO_PREPARE_REASON_NAME(StaleUpload)
    FIREDODO_PREPARE_REASON_NAME(BusyUpload) FIREDODO_PREPARE_REASON_NAME(Removed)
    FIREDODO_PREPARE_REASON_NAME(EntriesFull) FIREDODO_PREPARE_REASON_NAME(JobsFull)
    FIREDODO_PREPARE_REASON_NAME(ByteBudget) FIREDODO_PREPARE_REASON_NAME(PayloadConstructionFailed)
#undef FIREDODO_PREPARE_REASON_NAME
    }
    return "Unknown";
}
}
