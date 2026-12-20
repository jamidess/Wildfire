// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_rr_guide_submission.h"

using firedodo_rr::sameSubmittedFrame;

static_assert(sameSubmittedFrame(42u, 42u, 42u, 42u));
static_assert(!sameSubmittedFrame(0u, 0u, 0u, 0u));
static_assert(!sameSubmittedFrame(0u, 42u, 42u, 42u));
// Same resource and extent can be reused with no new prepass on submission 42.
static_assert(!sameSubmittedFrame(42u, 42u, 41u, 42u));
static_assert(!sameSubmittedFrame(42u, 42u, 41u, 41u));
static_assert(!sameSubmittedFrame(42u, 42u, 42u, 41u));
static_assert(!sameSubmittedFrame(42u, 42u, 42u, 0u));
static_assert(!sameSubmittedFrame(41u, 42u, 42u, 42u));
static_assert(!sameSubmittedFrame(42u, 41u, 41u, 41u));
static_assert(sameSubmittedFrame(43u, 43u, 43u, 43u));
