// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bounded retirement proof for commands already submitted to a D3D11
// immediate context.  The event query is ordered after prior context work;
// success therefore proves that work has retired before NGX state is released.
#pragma once

#include <d3d11.h>
#include <windows.h>

namespace firedodo_native
{
inline HRESULT drainD3D11(ID3D11Device* device,
                          ID3D11DeviceContext* context,
                          DWORD timeoutMs)
{
    if (!device || !context || timeoutMs == INFINITE)
    {
        return E_INVALIDARG;
    }

    D3D11_QUERY_DESC desc{};
    desc.Query = D3D11_QUERY_EVENT;
    ID3D11Query* query = nullptr;
    HRESULT result = device->CreateQuery(&desc, &query);
    if (FAILED(result) || !query)
    {
        return FAILED(result) ? result : E_FAIL;
    }

    context->End(query);
    context->Flush();

    const ULONGLONG started = GetTickCount64();
    for (;;)
    {
        BOOL complete = FALSE;
        result = context->GetData(query, &complete, sizeof(complete), 0);
        if (result == S_OK && complete)
        {
            query->Release();
            return S_OK;
        }
        if (FAILED(result))
        {
            query->Release();
            return result;
        }
        if (GetTickCount64() - started >= timeoutMs)
        {
            query->Release();
            return HRESULT_FROM_WIN32(WAIT_TIMEOUT);
        }
        Sleep(1);
    }
}
}
