// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_ui_picture.h
 * @brief A picture that comes with the viewer, for the new interface.
 */

#pragma once

#include "llframetimer.h"
#include "llpointer.h"
#include "llrect.h"

#include <string>

class LLViewerFetchedTexture;

// It is read in the background, and fades in when it is there.
class WildfirePicture
{
public:
    // A file in the skin's folder of textures, and how many seconds it takes to fade in. It is used without smaller copies of
    // itself, so it should not be much more than twice as large as it is drawn: the renderer takes one that has such copies for a
    // picture of the world, and throws those away for good if nobody looks at them for half a second.
    WildfirePicture(const std::string& file, F32 fade_in);
    ~WildfirePicture();
    WildfirePicture(const WildfirePicture&) = delete;
    WildfirePicture& operator=(const WildfirePicture&) = delete;

    bool isHere();

    // Where it lies if it covers all of this area and keeps its shape.
    LLRect covering(const LLRect& area) const;
    void draw(const LLRect& place, F32 opacity);

private:
    LLPointer<LLViewerFetchedTexture> mImage;
    LLFrameTimer mSinceHere;
    F32 mFadeIn;
    bool mHere = false;
};
