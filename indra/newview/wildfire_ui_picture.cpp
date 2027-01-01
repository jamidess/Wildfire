// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_ui_picture.cpp
 * @brief See the header.
 */

#include "llviewerprecompiledheaders.h"
#include "wildfire_ui_picture.h"

#include "wildfire_ui_shapes.h"

#include "llrender2dutils.h"
#include "llviewertexture.h"

WildfirePicture::WildfirePicture(const std::string& file, F32 fade_in)
:   mImage(LLViewerTextureManager::getFetchedTextureFromFile(file, FTT_LOCAL_FILE, false, LLGLTexture::BOOST_UI)),
    mFadeIn(fade_in)
{
    mImage->setAddressMode(LLTexUnit::TAM_CLAMP);
    mImage->getGLTexture()->setAllowCompression(false);
    // It has to be there at once when it is needed again, also after a while in a window that was minimized or very low.
    mImage->setNoDelete();
}

WildfirePicture::~WildfirePicture()
{
    // Nobody looks at it in the world, so there it may leave the graphics card's memory.
    mImage->forceActive();
}

bool WildfirePicture::isHere()
{
    if (!mHere && mImage->hasGLTexture() && mImage->getOriginalWidth() > 0)
    {
        mHere = true;
        mSinceHere.reset();
    }
    return mHere;
}

LLRect WildfirePicture::covering(const LLRect& area) const
{
    LLViewerFetchedTexture* image = mImage.get();
    const F32 wide = (F32)llmax(image->getOriginalWidth(), 1), high = (F32)llmax(image->getOriginalHeight(), 1);
    const F32 scale = llmax((F32)area.getWidth() / wide, (F32)area.getHeight() / high);
    LLRect place;
    place.setOriginAndSize(area.mLeft, area.mBottom, llceil(wide * scale), llceil(high * scale));
    place.translate((area.getWidth() - place.getWidth()) / 2, (area.getHeight() - place.getHeight()) / 2);
    return place;
}

void WildfirePicture::draw(const LLRect& place, F32 opacity)
{
    if (!isHere()) return;

    if (mFadeIn > 0.f) opacity *= wildfire_ui::eased(mSinceHere.getElapsedTimeF32() / mFadeIn);
    // In memory it lies in the corner of a larger one, whose sides are powers of two.
    const LLRectf part(0.f, (F32)mImage->getOriginalHeight() / (F32)mImage->getFullHeight(), (F32)mImage->getOriginalWidth() / (F32)mImage->getFullWidth(), 0.f);
    gl_draw_scaled_image(place.mLeft, place.mBottom, place.getWidth(), place.getHeight(), mImage, LLColor4::white % opacity, part);
}
