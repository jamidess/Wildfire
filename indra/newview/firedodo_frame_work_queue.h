// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Spread streaming work across frames while preserving queued ownership and retries.
#pragma once

#include <cstddef>
#include <list>

namespace firedodo_frame_work
{
// A failed item stays queued behind the remaining work. Visit each item that was
// present at entry at most once, even if processing appends more work. Always
// attempt one item so a small or exhausted budget cannot starve the queue.
template<class Value, class Process, class BudgetExpired>
std::size_t processQueue(std::list<Value>& queue, Process process, BudgetExpired budgetExpired)
{
    std::size_t remaining = queue.size();
    std::size_t processed = 0;
    auto iter = queue.begin();
    while (remaining > 0 && iter != queue.end())
    {
        --remaining;
        auto current = iter++;
        if (process(*current))
        {
            queue.erase(current);
        }
        else
        {
            queue.splice(queue.end(), queue, current);
        }
        ++processed;
        if (budgetExpired()) break;
    }
    return processed;
}
}
