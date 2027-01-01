// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_loading_view.cpp
 * @brief See the header.
 */

#include "llviewerprecompiledheaders.h"
#include "wildfire_loading_view.h"

#include "fspanellogin.h"
#include "wildfire_login_view.h"
#include "wildfire_ui_controls.h"
#include "wildfire_ui_shapes.h"

#include "llfocusmgr.h"
#include "lllocalcliprect.h"
#include "llprogressview.h"
#include "llslurl.h"
#include "llstartup.h"
#include "lltoast.h"
#include "lltrans.h"
#include "llviewercontrol.h"
#include "llviewerwindow.h"
#include "llwindow.h"

using namespace wildfire_ui;

namespace
{
    constexpr F32 kFade = 0.35f;            // seconds in which the login's words go and these come
    constexpr F32 kCross = 0.25f;           // one line of words over into the next
    constexpr F32 kToWorld = 0.5f;          // the fire over into the picture of the world
    constexpr F32 kToWorldMost = 1.5f;      // it is not waited for longer than this, if it cannot be read or the window is not drawn
    constexpr F32 kSlow = 10.f;             // a region that has not answered by then is slow
    constexpr F32 kPreparesAfter = 1.f;     // and the graphics take so long to prepare that it is worth telling
    constexpr F32 kWearablesMost = 10.f;    // LLStartUp waits no longer for what one wears

    constexpr S32 kGap = 24;                // between the words, the message and the buttons
    constexpr S32 kButtonHeight = 42;
    constexpr S32 kButtonGap = 12;
    constexpr S32 kLineHeight = 22;
    constexpr S32 kMessageLines = 3;
    constexpr S32 kMessagePad = 26;
    constexpr S32 kMessageLeast = 200;
    constexpr F32 kTitleSpacing = -0.19f;
    constexpr F32 kNumberSpacing = -0.05f;  // of its size
    constexpr F32 kRail = 3.f;

    // What the lines say.
    enum EWords { LOGGING_IN, CONNECTING, SLOW, LOADING, PREPARING, WHO_AND_WHERE, SERVER_SAYS, SECONDS, FIRST_TIME };

    const LLFontGL* plainFont() { return font(400, 15.f); }
    const LLFontGL* titleFont() { return font(600, 19.f); }
    const LLFontGL* numberFont(F32 size) { return font(600, size); }

    F32 seconds(const LLTimer& since) { return since.getElapsedTimeF32().value(); }

    void approach(F32& value, F32 to, F32 most)
    {
        value = value < to ? llmin(value + most, to) : llmax(value - most, to);
    }

    std::string accountAndPlace(const LLPanel& texts)
    {
        const LLSLURL& place = LLStartUp::getStartSLURL();
        const std::string where = place.getType() == LLSLURL::LOCATION ? place.getRegion() :
                                  texts.getString(place.getType() == LLSLURL::HOME_LOCATION ? "home" : "last_location");
        const std::string who = WildfireLoginView::shownName(LLStartUp::getUserId());
        return who.empty() || where.empty() ? who + where : who + ", " + where;
    }

    // The text in lines that are no wider than this. What there is no room for ends in three dots.
    std::vector<LLWString> broken(const LLFontGL* font, const LLWString& text, S32 room)
    {
        std::vector<LLWString> lines;
        std::size_t at = 0;
        while (at < text.size() && lines.size() < kMessageLines)
        {
            const std::size_t end = llmin(text.find('\n', at), text.size());
            const LLWString line = text.substr(at, end - at);
            const std::size_t fits = (std::size_t)font->maxDrawableChars(line.c_str(), (F32)room, S32_MAX, LLFontGL::WORD_BOUNDARY_IF_POSSIBLE);
            if (fits >= line.size())
            {
                lines.push_back(line);
                at = end + 1;
            }
            else if (lines.size() + 1 == kMessageLines || fits == 0)
            {
                lines.push_back(fitted(font, line, 0.f, (F32)room));
                break;
            }
            else
            {
                lines.push_back(line.substr(0, fits));
                at += fits;
                while (at < end && text[at] == ' ') ++at;
            }
        }
        return lines;
    }
}

// static
bool WildfireLoadingView::isChosen()
{
    return gSavedSettings.getBOOL("WildfireInterface") && !gSavedSettings.getBOOL("FSDisableLoginScreens") &&
           gSavedSettings.getString("PostFirstLoginIntroURL").empty();     // a film from the web is shown in Firestorm's
}

// static
WildfireLoadingView* WildfireLoadingView::create(LLView* over)
{
    WildfireLoadingView* view = new WildfireLoadingView;
    if (!view->buildFromFile("panel_wildfire_loading.xml") || !view->mBack || !view->mQuit)
    {
        LL_WARNS("AppInit") << "Wildfire's loading screen could not be built" << LL_ENDL;
        delete view;
        return nullptr;
    }
    over->addChild(view);
    view->setShape(over->getLocalRect());
    view->arrange();    // the fonts are read here
    return view;
}

WildfireLoadingView::WildfireLoadingView()
:   mWorld("windows/wildfire_world_still.jpg", 0.f)
{
}

bool WildfireLoadingView::postBuild()
{
    mBack = findChild<WildfireButton>("back_btn");
    mQuit = findChild<WildfireButton>("quit_btn");
    if (!mBack || !mQuit) return false;

    for (WildfireButton* button : { mBack, mQuit })
    {
        button->setWords(font(500, 15.f));
    }
    mBack->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        if (mStage != REGION || mGoingBack) return;
        mGoingBack = true;
        if (mBack->getToggleState()) WildfireLoginView::regionWasSlow();
        LLStartUp::goBackToLogin();
    });
    mQuit->setLabel(LLTrans::getString("Quit"));
    mQuit->setCommitCallback([](LLUICtrl*, const LLSD&) { LLProgressView::onCancelButtonClicked(nullptr); });
    return true;
}

void WildfireLoadingView::begin()
{
    static_cast<WildfireLoading&>(*this) = WildfireLoading();
    mWho = accountAndPlace(*this);
}

void WildfireLoadingView::setMessage(const std::string& message)
{
    // The last steps of the start have none. It stays until the end.
    const LLWString text = utf8str_to_wstring(message);
    if (text.empty() || text == mMessage) return;

    mMessage = text;
    mMessageHasLink = message.find("://") != std::string::npos;
    mMessageRoom = 0;
}

bool WildfireLoadingView::isLeavingLogin()
{
    if (!FSPanelLogin::getWildfire()) return false;

    if (!mLeaving)
    {
        mLeaving = true;
        mSinceLeaving.reset();
    }
    return mWorldShown < 1.f && seconds(mSinceLeaving) < kToWorldMost;
}

bool WildfireLoadingView::handleKeyHere(KEY key, MASK mask)
{
    if (key == KEY_TAB && (mask == MASK_NONE || mask == MASK_SHIFT))
    {
        // Only among these buttons. The login's fields may still be there under them.
        if (mask == MASK_SHIFT)
        {
            focusPrevItem(false);
        }
        else
        {
            focusNextItem(false);
        }
        return true;
    }
    return false;
}

bool WildfireLoadingView::handleHover(S32 x, S32 y, MASK mask)
{
    if (!childrenHandleHover(x, y, mask))
    {
        getWindow()->setCursor(mMessageHasLink && mMessagePlace.pointInRect(x, y) ? UI_CURSOR_HAND : UI_CURSOR_WORKING);
    }
    return true;
}

bool WildfireLoadingView::handleMouseUp(S32 x, S32 y, MASK mask)
{
    if (!childrenHandleMouseUp(x, y, mask) && mMessageHasLink && mMessagePlace.pointInRect(x, y))
    {
        LLProgressView::onClickMessage(gViewerWindow->getProgressView());
    }
    return true;
}

//---------------------------------------------------------------------------
// What it says
//---------------------------------------------------------------------------
void WildfireLoading::Line::say(S32 kind, const std::string& text, bool beside_number)
{
    if (now.kind != kind || now.beside_number != beside_number)
    {
        part = now.kind < 0 ? 1.f : 0.f;
        before = now;
    }
    now = { kind, utf8str_to_wstring(text), beside_number };
}

F32 WildfireLoadingView::ownPart(bool preparing, F32 ready) const
{
    const EStartupState state = LLStartUp::getStartupState();
    if (state < STATE_PRECACHE)
    {
        return 0.15f * (F32)(state - STATE_INVENTORY_SEND) / (F32)(STATE_PRECACHE - STATE_INVENTORY_SEND);
    }
    if (state == STATE_PRECACHE)
    {
        // LLStartUp counts this step from 60 to 90, and waits there for the graphics if they are not ready by then.
        return 0.15f + 0.75f * llmin(llclamp((mPercent - 60.f) / 30.f, 0.f, 1.f), preparing ? ready : 1.f);
    }
    if (state == STATE_WEARABLES_WAIT)
    {
        return 0.90f + 0.09f * llmin(seconds(mSinceWearables) / kWearablesMost, 1.f);
    }
    return 1.f;
}

void WildfireLoadingView::follow(F32 step)
{
    // It does not turn back. While it fades out after a click on the way back LLStartUp is at the login again.
    const EStartupState state = LLStartUp::getStartupState();
    const bool let_in = LLStartUp::isLetIn();
    if (let_in) mGoingBack = false;     // it was too late
    if (!mGoingBack)
    {
        if (state >= STATE_WORLD_INIT && mStage == SERVER) mStage = REGION;
        if (let_in) mStage = OWN;
        if (state >= STATE_SEED_GRANTED_WAIT && !mRegionAsked)
        {
            mRegionAsked = true;
            mSinceRegionAsked.reset();
        }
        if (state < STATE_WEARABLES_WAIT) mSinceWearables.reset();
    }

    const F32 waited = mRegionAsked ? seconds(mSinceRegionAsked) : 0.f;
    const bool slow = mStage == REGION && waited >= kSlow;
    std::string prepares;
    F32 ready = 0.f;
    const bool preparing = mStage == OWN && LLStartUp::isPreparingGraphics(prepares, ready);
    if (!preparing) mSincePreparing.reset();

    if (mGoingBack)
    {
        // What it said last is still right.
    }
    else if (mStage == SERVER)
    {
        mTitle.say(LOGGING_IN, LLTrans::getString("LoginInProgressNoFrozen"), false);
        mUnder.say(mServerSays.empty() ? WHO_AND_WHERE : SERVER_SAYS, mServerSays.empty() ? mWho : mServerSays, false);
    }
    else if (slow)
    {
        LLStringUtil::format_map_t args;
        args["SECONDS"] = std::to_string((S32)waited);
        mTitle.say(SLOW, getString("slow"), false);
        mUnder.say(SECONDS, getString("slow_since", args), false);
    }
    else if (mStage == REGION)
    {
        mTitle.say(CONNECTING, LLTrans::getString("LoginConnectingToRegion"), false);
        mUnder.say(WHO_AND_WHERE, mWho, false);
    }
    else if (preparing && seconds(mSincePreparing) > kPreparesAfter)
    {
        mTitle.say(PREPARING, prepares, true);
        mUnder.say(FIRST_TIME, getString("first_time"), true);
    }
    else
    {
        mTitle.say(LOADING, LLTrans::getString("LoginPrecaching"), true);
        mUnder.say(WHO_AND_WHERE, mWho, true);
    }
    for (Line* line : { &mTitle, &mUnder })
    {
        approach(line->part, 1.f, step / kCross);
    }

    if (mStage == OWN)
    {
        mOwnPart = llmax(mOwnPart, ownPart(preparing, ready));
        mOwnPartShown += (mOwnPart - mOwnPartShown) * llmin(5.f * step, 1.f);
        if (mOwnPart - mOwnPartShown < 0.002f) mOwnPartShown = mOwnPart;
    }

    const bool can_go_back = mStage == REGION && !mGoingBack;
    if (!can_go_back && gFocusMgr.childHasKeyboardFocus(mBack))
    {
        setFocus(true);
    }
    mBack->setToggleState(slow);
    mBack->setEnabled(mStage == REGION);
    approach(mBackShown, mStage == REGION ? 1.f : 0.f, step / kCross);
    mBack->setVisible(mBackShown > 0.f);
    approach(mNumberShown, mStage == OWN ? 1.f : 0.f, step / kToWorld);
    approach(mMessageShown, mMessage.empty() ? 0.f : 1.f, step / kToWorld);
}

//---------------------------------------------------------------------------
// Where it stands
//---------------------------------------------------------------------------
void WildfireLoadingView::arrange()
{
    const S32 width = getRect().getWidth(), height = getRect().getHeight();
    const bool low = height <= 480;
    mSide = ll_round(llclamp(0.05f * (F32)width, 28.f, 76.f));
    // In steps, so that a window that is being made larger does not need a font of its own for every width on the way.
    mNumberSize = low ? 36.f : llclamp(4.f * (F32)ll_round(0.046f * (F32)width / 4.f), 44.f, 64.f);
    mNumberRoom = llceil(countingWidth(numberFont(mNumberSize), utf8str_to_wstring("100%"), kNumberSpacing * mNumberSize) + 0.3f * mNumberSize);

    // The words get the room that the longest of them needs in this language, so that the message beside them stands still.
    const S32 room = width - 2 * mSide, back = mBack->wantedWidth(), quit = mQuit->wantedWidth();
    const S32 buttons = back + kButtonGap + quit;
    const auto wide = [](const LLFontGL* font, const std::string& text, F32 spacing)
    {
        return llceil(countingWidth(font, utf8str_to_wstring(text), spacing)) + 2;
    };
    LLStringUtil::format_map_t args;
    args["SECONDS"] = "000";
    args["[DONE]"] = args["[TOTAL]"] = "0000";
    S32 words = llclamp(ll_round(0.36f * (F32)room), 300, 500);
    for (const std::string& title : { LLTrans::getString("LoginInProgressNoFrozen"), LLTrans::getString("LoginConnectingToRegion"), getString("slow") })
    {
        words = llmax(words, wide(titleFont(), title, kTitleSpacing));
    }
    words = llmax(words, wide(plainFont(), getString("slow_since", args), 0.f), mNumberRoom + wide(plainFont(), getString("first_time"), 0.f));
    words = llmax(words, mNumberRoom + wide(titleFont(), LLTrans::getString("LoginPreparingGraphics", args), kTitleSpacing));

    const bool beside = words + kGap + buttons <= room;
    const S32 foot = low ? 20 : 44;
    mWordsRoom = beside ? words : room;
    mMiddle = foot + 36 + (beside ? 0 : kButtonHeight + 14);
    mBand = mMiddle + 36 + (low ? 50 : 130);

    const S32 buttons_middle = beside ? mMiddle : foot + kButtonHeight / 2;
    const auto put = [&](WildfireButton* button, S32 left, S32 wide)
    {
        button->setShape(LLRect(left, buttons_middle + kButtonHeight / 2, left + wide, buttons_middle - kButtonHeight / 2));
    };
    if (beside)
    {
        put(mQuit, width - mSide - quit, quit);
        put(mBack, width - mSide - buttons, back);
    }
    else
    {
        // Under the words, and so that Quit does not move when the other one goes.
        const S32 quit_room = llmin(quit, room), back_room = llmin(back, llmax(room - quit_room - kButtonGap, 1));
        put(mQuit, mSide, quit_room);
        put(mBack, mSide + quit_room + kButtonGap, back_room);
    }

    const S32 left = mSide + words + kGap, message_room = width - mSide - buttons - kGap - left - kMessagePad;
    if (!beside || message_room < kMessageLeast)
    {
        mMessageLines.clear();
        mMessageRoom = 0;
        mMessagePlace = LLRect();
        return;
    }
    if (message_room != mMessageRoom)
    {
        mMessageRoom = message_room;
        mMessageLines = broken(plainFont(), mMessage, message_room);
    }
    const S32 high = kLineHeight * (S32)mMessageLines.size();
    mMessagePlace.set(left, mMiddle + (high + 1) / 2, left + kMessagePad + message_room, mMiddle - high / 2);
}

//---------------------------------------------------------------------------
// What is seen
//---------------------------------------------------------------------------
void WildfireLoadingView::draw()
{
    const F32 step = llmin(seconds(mSinceDrawn), 0.1f);
    mSinceDrawn.reset();
    approach(mShown, 1.f, step / kFade);
    const bool alert = LLNotificationsUI::LLToast::isAlertToastShown();
    if (!alert && isInEnabledChain() && !gFocusMgr.childHasKeyboardFocus(this))
    {
        setFocus(true);     // the world's interface is made under this one meanwhile, and its chat bar asks for the keyboard
    }
    follow(step);
    arrange();

    WildfireLoginView* login = FSPanelLogin::getWildfire();
    if ((mLeaving || !login) && mWorld.isHere())
    {
        approach(mWorldShown, 1.f, step / kToWorld);
    }
    drawPicture();

    LLViewDrawContext context(eased(mShown));
    const F32 opacity = getDrawContext().mAlpha, width = (F32)getRect().getWidth(), high = (F32)mBand, bend = 0.45f * high;
    const auto dark = [opacity](F32 how) { return rgb(0x050810, how * opacity); };
    fadeUp(LLRectf(0.f, bend, width, 0.f), dark(0.9f), dark(0.7f));
    fadeUp(LLRectf(0.f, high, width, bend), dark(0.7f), dark(0.f));

    const F32 middle = (F32)mMiddle;
    drawLine(mTitle, titleFont(), kTitleSpacing, middle + 11.5f, textColor(opacity), true);
    drawLine(mUnder, plainFont(), 0.f, middle - 14.f, rgb(0xcfd3df, opacity), mUnder.now.kind == SECONDS);
    if (mNumberShown > 0.f)
    {
        const LLFontGL* large = numberFont(mNumberSize);
        const LLWString number = utf8str_to_wstring(std::to_string(llfloor(100.f * mOwnPartShown + 0.001f)) + "%");
        drawTitleNumber(large, number, (F32)mSide, baselineFor(large, middle), kNumberSpacing * mNumberSize, opacity * mNumberShown);
    }
    drawMessage(opacity * mMessageShown);
    drawRail(opacity);
    drawChild(mQuit);
    if (mBack->getVisible())
    {
        LLViewDrawContext fading(mBackShown);
        drawChild(mBack);
    }

    // An alert takes every click until it has been answered. In the window it lies under this view, where nobody would see it.
    if (alert)
    {
        getRootView()->getChildView("popup_holder")->draw();
    }

    // From the next time on all of the picture is drawn from here, and not by the login.
    mCovers = mShown >= 1.f && (!login || login->wordsAreGone());
}

void WildfireLoadingView::drawPicture()
{
    WildfireLoginView* login = FSPanelLogin::getWildfire();
    const LLRect window = getLocalRect();
    const F32 opacity = getDrawContext().mAlpha;
    if (!login)
    {
        gl_rect_2d(window, rgb(0x070c18, opacity));
    }
    else if (gViewerWindow->getProgressView()->coversAll())
    {
        login->drawPicture(window);
    }
    else
    {
        // The login draws it, but does not reach up to where the menu bar is.
        LLRect above;
        login->localRectToOtherView(login->getLocalRect(), &above, this);
        above.set(window.mLeft, window.mTop, window.mRight, above.mTop);
        if (above.getHeight() > 0)
        {
            LLLocalClipRect clip(above);
            login->drawStill(window, opacity * eased(mShown));
        }
    }
    if (mWorldShown > 0.f) mWorld.draw(mWorld.covering(window), mWorldShown * opacity);
}

void WildfireLoadingView::drawLine(const Line& line, const LLFontGL* font, F32 spacing, F32 middle, const LLColor4& color, bool counts) const
{
    const auto drawn = [&](const Line::Words& words, F32 part)
    {
        if (words.kind < 0 || part <= 0.f) return;

        const F32 left = (F32)(mSide + (words.beside_number ? mNumberRoom : 0)), room = (F32)(mSide + mWordsRoom) - left;
        const F32 baseline = baselineFor(font, middle);
        if (counts && countingWidth(font, words.text, spacing) <= room)
        {
            drawCounting(font, words.text, left, baseline, spacing, color % part);
        }
        else
        {
            drawText(font, fitted(font, words.text, spacing, room), left, baseline, spacing, color % part);
        }
    };
    drawn(line.before, 1.f - line.part);
    drawn(line.now, line.part);
}

void WildfireLoadingView::drawMessage(F32 opacity)
{
    if (mMessageLines.empty() || opacity <= 0.f) return;

    const LLRectf line = snapped(mMessagePlace);
    roundBox(LLRectf(line.mLeft, line.mTop, line.mLeft + pixel(), line.mBottom), 0.f, rgb(0xffffff, 0.2f * opacity));
    F32 middle = (F32)mMessagePlace.mTop - 0.5f * (F32)kLineHeight;
    for (const LLWString& text : mMessageLines)
    {
        drawText(plainFont(), text, (F32)(mMessagePlace.mLeft + kMessagePad), baselineFor(plainFont(), middle), 0.f, rgb(0xdfe2ea, opacity));
        middle -= (F32)kLineHeight;
    }
}

void WildfireLoadingView::drawRail(F32 opacity) const
{
    const F32 width = (F32)getRect().getWidth(), end = mOwnPartShown * width, shown = opacity * mNumberShown;
    roundBox(LLRectf(0.f, kRail, width, 0.f), 0.f, rgb(0xffffff, 0.16f * opacity));
    if (shown <= 0.f) return;

    const F32 bright = 0.72f * end;
    glow(LLRectf(-2.f, kRail + 2.f, end + 2.f, -2.f), 20.f, rgb(0xff8026, 0.8f * shown));
    fadeAcross(LLRectf(0.f, kRail, bright, 0.f), rgb(0xbe4212, 0.25f * shown), rgb(0xff8c38, shown));
    fadeAcross(LLRectf(bright, kRail, end, 0.f), rgb(0xff8c38, shown), rgb(0xffe7c2, shown));

    const LLRectf head(end - 6.f, 0.5f * kRail + 5.5f, end + 5.f, 0.5f * kRail - 5.5f);
    glow(LLRectf(head.mLeft - 9.f, head.mTop + 9.f, head.mRight + 9.f, head.mBottom - 9.f), 26.f, rgb(0xff963a, 0.9f * shown));
    roundBox(head, 5.5f, rgb(0xfff6e4, shown));
}
