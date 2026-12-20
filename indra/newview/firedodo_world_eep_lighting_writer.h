// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_world_eep_lighting.h"

class LLSettingsBase;

namespace firedodo_world_eep_lighting
{
    // Keep the existing virtual uniform preparation and capture only the two
    // writes to the selected sky and its own uniform array.
    struct SkyWriter;
    inline thread_local SkyWriter* activeWriter = nullptr;

    struct SkyWriter
    {
        SkyWriter(const LLSettingsBase* settings, const void* target,
                  FiredodoWorldEepLighting& lighting) noexcept
            : output(lighting), mSettings(settings), mTarget(target), mPrevious(activeWriter)
        {
            activeWriter = this;
        }

        ~SkyWriter() { activeWriter = mPrevious; }
        SkyWriter(const SkyWriter&) = delete;
        SkyWriter& operator=(const SkyWriter&) = delete;

        static SkyWriter* find(const LLSettingsBase* settings, const void* target) noexcept
        {
            auto* writer = activeWriter;
            return writer && writer->mSettings == settings && writer->mTarget == target ? writer : nullptr;
        }

        FiredodoWorldEepLighting& output;
        bool wroteBase = false;
        bool wroteSpecial = false;

    private:
        const LLSettingsBase* mSettings;
        const void* mTarget;
        SkyWriter* mPrevious;
    };
}
