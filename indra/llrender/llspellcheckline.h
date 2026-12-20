// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Preserve the spell-check stroke sequence while sharing one texture/mode setup.
#pragma once
namespace ll_spellcheck
{
template<class Begin, class Vertex, class End>
void drawLine(int start, int end, int bottom, Begin begin, Vertex vertex, End finish)
{
    if (start + 1 >= end) return;
    begin();
    while (start + 1 < end)
    {
        vertex(start, bottom); vertex(start + 2, bottom - 2);
        if (start + 3 < end)
        {
            vertex(start + 2, bottom - 3); vertex(start + 4, bottom - 1);
        }
        start += 4;
    }
    finish();
}
}
