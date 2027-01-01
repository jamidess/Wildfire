// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_loading_view.h
 * @brief Wildfire's own loading screen, from Log In until the world is there.
 *
 * The fire in the login's picture goes on burning while the login server answers. Then a picture of the world fades in over
 * it, and that one is still: from there on the viewer is now and then busy for so long at a time that nothing could move
 * evenly. Nothing else moves either. The words fade over into others where they stand, and say whom the viewer waits for.
 *
 * LLProgressView, which is Firestorm's loading screen, draws this one in its own place during a login. It is made when the login
 * is shown, since the fire would stop for that when somebody logs in, and goes when the world is there.
 */

#pragma once

#include "llpanel.h"
#include "lltimer.h"
#include "wildfire_ui_picture.h"

#include <string>
#include <vector>

class LLFontGL;
class WildfireButton;

// What belongs to one login. The next one begins with all of it as it is written here.
struct WildfireLoading
{
    enum EStage { SERVER, REGION, OWN };    // whom it waits for: the login server, the region, the viewer itself

    // A line of words. The next one fades in while the one before fades out.
    struct Line
    {
        struct Words
        {
            S32 kind = -1;              // the same words with another number in them are of the same kind
            LLWString text;
            bool beside_number = false;
        };
        void say(S32 kind, const std::string& text, bool beside_number);

        Words now, before;
        F32 part = 1.f;
    };

    EStage mStage = SERVER;
    bool mGoingBack = false;
    bool mRegionAsked = false;
    bool mLeaving = false;              // the picture of the world comes over the fire
    bool mCovers = false;
    LLTimer mSinceRegionAsked;
    LLTimer mSinceLeaving;
    LLTimer mSincePreparing;
    LLTimer mSinceWearables;
    LLTimer mSinceDrawn;

    F32 mPercent = 0.f;
    F32 mOwnPart = 0.f;                 // of the viewer's own work, from 0 to 1, and as much of it as is shown
    F32 mOwnPartShown = 0.f;

    Line mTitle;
    Line mUnder;
    std::string mWho;                   // the account and the place
    std::string mServerSays;            // the login server, when it asks for patience
    LLWString mMessage;
    bool mMessageHasLink = false;
    std::vector<LLWString> mMessageLines;
    S32 mMessageRoom = 0;               // that it was broken into lines for
    LLRect mMessagePlace;

    F32 mShown = 0.f;                   // how much is seen of it, of the picture of the world, of the way back, of the number
    F32 mWorldShown = 0.f;              // and the rail, and of the message
    F32 mBackShown = 0.f;
    F32 mNumberShown = 0.f;
    F32 mMessageShown = 0.f;
};

class WildfireLoadingView : public LLPanel, private WildfireLoading
{
public:
    // Is this the one to show for a login?
    static bool isChosen();
    // Null if it cannot be built. Then it is Firestorm's that is shown.
    static WildfireLoadingView* create(LLView* over);

    WildfireLoadingView();

    // Somebody logs in.
    void begin();

    bool postBuild() override;
    void draw() override;
    // None of the buttons gets it before somebody asks for one: the Enter key may still be down from the login, or from an alert.
    void setFocus(bool focus) override { LLUICtrl::setFocus(focus); }
    bool handleKeyHere(KEY key, MASK mask) override;
    bool handleHover(S32 x, S32 y, MASK mask) override;
    bool handleMouseUp(S32 x, S32 y, MASK mask) override;

    // What the grid has to say today.
    void setMessage(const std::string& message);
    // And what its login server says while it is waited for.
    void setServerSays(const std::string& text) { mServerSays = text; }
    // How far the start has come, as LLStartUp counts it: from 0 to 100.
    void setPercent(F32 percent) { mPercent = percent; }

    // Is nothing seen of the login under it? Then the login's picture with the fire is drawn from here.
    bool coversAll() const { return mCovers; }
    // Does the fire still burn? Once this has been asked the picture of the world fades in over it.
    bool isLeavingLogin();

private:
    void follow(F32 step);
    F32 ownPart(bool preparing, F32 ready) const;
    void arrange();
    void drawPicture();
    void drawLine(const Line& line, const LLFontGL* font, F32 spacing, F32 middle, const LLColor4& color, bool counts) const;
    void drawMessage(F32 opacity);
    void drawRail(F32 opacity) const;

    WildfirePicture mWorld;
    WildfireButton* mBack = nullptr;
    WildfireButton* mQuit = nullptr;

    // Where things stand on a page of this width, in the interface's units.
    S32 mSide = 0;
    S32 mMiddle = 0;                    // of the row of words, from the lower edge
    S32 mBand = 0;                      // how high the darker part behind it is
    S32 mWordsRoom = 0;
    F32 mNumberSize = 0.f;
    S32 mNumberRoom = 0;
};
