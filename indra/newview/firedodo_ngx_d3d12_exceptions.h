// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#ifndef FIREDODO_HAS_NVIDIA_NGX_SDK
#  if defined(__has_include) && __has_include(<nvsdk_ngx_defs.h>)
#    define FIREDODO_HAS_NVIDIA_NGX_SDK 1
#  else
#    define FIREDODO_HAS_NVIDIA_NGX_SDK 0
#  endif
#endif

#if FIREDODO_HAS_NVIDIA_NGX_SDK
#  include <nvsdk_ngx_defs.h>
#endif

#include <excpt.h>

namespace firedodo_ngx
{
template<class Function, class... Args>
int guardD3D12CallObserved(bool* exceptionRaised, Function function, Args... args)
{
    if (exceptionRaised)
    {
        *exceptionRaised = false;
    }
    __try
    {
        return function(args...);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        if (exceptionRaised)
        {
            *exceptionRaised = true;
        }
#if FIREDODO_HAS_NVIDIA_NGX_SDK
        // NGX recognizes failures by their result family, so -1 appears successful.
        return static_cast<int>(NVSDK_NGX_Result_FAIL_PlatformError);
#else
        return -1;
#endif
    }
}

template<class Function, class... Args>
int guardD3D12Call(Function function, Args... args)
{
    return guardD3D12CallObserved(nullptr, function, args...);
}
}
