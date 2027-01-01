// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_memory_watch.h
 * @brief Writes down how short of memory the computer is, and how much had to be read back from the disk.
 *
 * When the memory runs out, Windows puts a part of the viewer on the disk. The picture stands still while it is read
 * back, and nothing else in the log says so.
 */

#pragma once

#include <chrono>

namespace wildfire_memory_watch
{
    // A thread of its own looks, because the answer takes Windows some ms. It writes a line in the log every ten seconds.
    void start();
    void stop();

    // Main thread, after a frame that took far too long. What was read back meanwhile comes into the log a moment later.
    void noteFreeze(unsigned int frame, std::chrono::steady_clock::time_point began);
}
