// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * Optional observer of the CPU shader registration used by the ZeroGL viewer.
 */
#pragma once

#include "stdtypes.h"

#include <map>
#include <string>

class LLGLSLShader;

class FiredodoShaderRegistrationProbe
{
public:
    using Defines = std::map<std::string, std::string>;

    virtual ~FiredodoShaderRegistrationProbe() = default;
    virtual void load(U32 object, const std::string& file, U32 stage, S32 shaderClass,
                      S32 indexedChannels, const Defines* stageDefines, const Defines& globalDefines) = 0;
    virtual void attach(const LLGLSLShader& program, U32 object, bool helper) = 0;
    virtual void registered(const LLGLSLShader& program) = 0;
};

FiredodoShaderRegistrationProbe* firedodoShaderRegistrationProbeForTest() noexcept;
FiredodoShaderRegistrationProbe* firedodoExchangeShaderRegistrationProbeForTest(
    FiredodoShaderRegistrationProbe* probe) noexcept;
