// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_outfit_requests.h
 * @brief Sees to it that avatars near the camera do not stay without their outfits in a full club.
 */

#pragma once

namespace wildfire_outfit_requests
{
    // Main thread, once per frame. Looks at the avatars once a second and asks the simulator for them again when
    // wildfire_outfit_request_policy.h says so.
    void update();
}
