// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_ngx_d3d12_exceptions.h"

#define NOMINMAX
#include <Windows.h>

#include <cstdio>

struct ID3D12GraphicsCommandList;

namespace
{
enum class Reply
{
    Success,
    SdkError,
    SdkPlatformError,
    Exception
};

Reply reply;
int token;
int callbackCount;
bool argumentsMatched;

int vendorReply()
{
    ++callbackCount;
    if (reply == Reply::Exception)
    {
        RaiseException(0xe0424644u, 0u, 0u, nullptr);
    }
    if (reply == Reply::SdkPlatformError)
    {
        return static_cast<int>(NVSDK_NGX_Result_FAIL_PlatformError);
    }
    return static_cast<int>(reply == Reply::Success ? NVSDK_NGX_Result_Success : NVSDK_NGX_Result_FAIL_InvalidParameter);
}

int create(ID3D12GraphicsCommandList* list, int feature, void* parameters, void** handle)
{
    argumentsMatched = !list && feature == 7 && parameters == &token && handle && !*handle;
    if (reply == Reply::Success && handle)
    {
        *handle = &token;
    }
    return vendorReply();
}

int evaluate(ID3D12GraphicsCommandList* list, void* handle, void* parameters, void* callback)
{
    argumentsMatched = !list && handle == &token && parameters == &token && !callback;
    return vendorReply();
}

int release(void* handle)
{
    argumentsMatched = handle == &token;
    return vendorReply();
}

bool verify(const char* name, int value, bool outputMatched = true)
{
    const auto result = static_cast<NVSDK_NGX_Result>(value);
    auto expected = NVSDK_NGX_Result_FAIL_InvalidParameter;
    if (reply == Reply::Success) expected = NVSDK_NGX_Result_Success;
    else if (reply == Reply::Exception || reply == Reply::SdkPlatformError) expected = NVSDK_NGX_Result_FAIL_PlatformError;
    const bool passed = callbackCount == 1 && argumentsMatched && outputMatched &&
        result == expected && (reply == Reply::Success ? NVSDK_NGX_SUCCEED(result) : NVSDK_NGX_FAILED(result));
    std::printf("%s reply=%d result=%08x %s\n", name, static_cast<int>(reply),
                static_cast<unsigned int>(result), passed ? "PASS" : "FAIL");
    callbackCount = 0;
    argumentsMatched = false;
    return passed;
}
}

int main()
{
    constexpr Reply outcomes[] = {Reply::Success, Reply::SdkError, Reply::SdkPlatformError, Reply::Exception};
    bool passed = true;
    for (Reply outcome : outcomes)
    {
        reply = outcome;
        void* handle = nullptr;
        auto* list = static_cast<ID3D12GraphicsCommandList*>(nullptr);
        const int created = firedodo_ngx::guardD3D12Call(create, list, 7, &token, &handle);
        passed = verify("create", created, handle == (outcome == Reply::Success ? &token : nullptr)) && passed;
        bool raised = outcome != Reply::Exception;
        const int evaluated = firedodo_ngx::guardD3D12CallObserved(&raised, evaluate, list, &token, &token, nullptr);
        passed = verify("evaluate", evaluated, raised == (outcome == Reply::Exception)) && passed;
        passed = verify("release", firedodo_ngx::guardD3D12Call(release, &token)) && passed;
    }
    return passed ? 0 : 1;
}
