// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_login_view.cpp
 * @brief See the header.
 */

#include "llviewerprecompiledheaders.h"
#include "wildfire_login_view.h"

#include "fspanellogin.h"
#include "wildfire_film.h"
#include "wildfire_ui_controls.h"
#include "wildfire_ui_shapes.h"

#include "llappviewer.h"
#include "llfloaterreg.h"
#include "llimagepng.h"
#include "llnotificationsutil.h"
#include "llprogressview.h"
#include "llrender2dutils.h"
#include "llscrolllistitem.h"
#include "llsecapi.h"
#include "llslurl.h"
#include "llstartup.h"
#include "lltrans.h"
#include "llui.h"
#include "llversioninfo.h"
#include "llviewercontrol.h"
#include "llviewernetwork.h"
#include "llviewertexture.h"
#include "llviewerwindow.h"
#include "llwindow.h"

#if LL_WINDOWS
#include "llwin32headers.h"
#endif

using namespace wildfire_ui;

static LLPanelInjector<WildfireLoginView> register_wildfire_login_view("wildfire_login_view");

namespace
{
    constexpr F32 kFadeIn = 0.5f;           // seconds
    constexpr F32 kGlide = 0.24f;
    constexpr F32 kTriedAfter = 2.f;

    constexpr S32 kColumn = 760;            // how wide the part with the accounts gets
    constexpr S32 kFieldWidth = 300;
    constexpr S32 kFieldHeight = 48;
    constexpr S32 kButtonHeight = 52;
    constexpr S32 kGap = 26;                // between things in a row
    constexpr S32 kLinkHeight = 20;
    constexpr S32 kLinkGap = 6;             // between rows of links
    constexpr F32 kOver = 18.f;             // what is scrolled out of the accounts' part of the page has faded away this far out,
    constexpr F32 kFade = 20.f;             // and begins to here before that
    constexpr S32 kFarAway = 20000;

    const LLFontGL* plainFont()     { return font(400, 15.f); }
    const LLFontGL* linkFont()      { return font(400, 14.f); }

    // Quick at first and soft at the end.
    F32 eased(F32 part)
    {
        const F32 left = 1.f - llclamp(part, 0.f, 1.f);
        return 1.f - left * left * left;
    }

    // Things beside each other, which go on in a new row where there is no more room.
    class Row
    {
    public:
        Row(S32 left, S32 top, S32 width, S32 height, S32 gap, S32 row_gap)
        :   mLeft(left), mRight(left + width), mHeight(height), mGap(gap), mRowGap(row_gap), mX(left), mTop(top) {}

        // The place of the next one, if it is this wide.
        LLCoordGL next(S32 width)
        {
            if (mX > mLeft && mX + width > mRight)
            {
                mX = mLeft;
                mTop += mHeight + mRowGap;
            }
            const LLCoordGL place(mX, mTop);
            mX += width + mGap;
            return place;
        }
        void goTo(S32 x)            { mX = x; }
        S32 height() const          { return mHeight; }
        S32 bottom() const          { return mTop + mHeight; }

    private:
        S32 mLeft, mRight, mHeight, mGap, mRowGap, mX, mTop;
    };

    // Lies in the logs folder from when this screen is built until it has been seen for a while and its film has gone round
    // once, or until it is left. It says which of the two is tried.
    std::string trialMark()
    {
        return gDirUtilp->getExpandedFilename(LL_PATH_LOGS, "Wildfire.login_screen_trial");
    }

    bool marksTrial()
    {
        // The mark is the first viewer's. A second one could take it for a sign that the first has stopped.
        return !LLAppViewer::instance()->isSecondInstance();
    }

    std::string filmFile(const char* name)
    {
        return gDirUtilp->getExpandedFilename(LL_PATH_DEFAULT_SKIN, "films", name);
    }

    void mark(const char* what)
    {
        if (marksTrial()) llofstream(trialMark().c_str()) << what << std::endl;
    }

    void unmark()
    {
        if (marksTrial()) LLFile::remove(trialMark());
    }

    bool animationsAreOff()
    {
#if LL_WINDOWS
        BOOL moves = TRUE;
        return SystemParametersInfo(SPI_GETCLIENTAREAANIMATION, 0, &moves, 0) && !moves;
#else
        return false;
#endif
    }

    std::string passwordOf(const std::string& credential)
    {
        return gSecAPIHandler->loadCredential(credential)->getAuthenticator()["secret"].asString();
    }

    // An account is saved under its name as it was typed. A first and a last name are shown with capitals, as in the world.
    std::string shownName(std::string name)
    {
        std::size_t space = name.find(' ');
        if (space == std::string::npos) space = name.find_first_of("._");
        if (space == std::string::npos || space + 1 >= name.size()) return name;

        std::string last = name.substr(space + 1);
        LLStringUtil::toLower(last);
        if (last == "resident") return name.substr(0, space);

        name[space] = ' ';
        for (char* letter : { &name[0], &name[space + 1] })
        {
            // Not more than these: a letter from another alphabet is several bytes long.
            if (*letter >= 'a' && *letter <= 'z') *letter -= 'a' - 'A';
        }
        return name;
    }
}

// static
bool WildfireLoginView::mayTry()
{
    const bool chosen = gSavedSettings.getBOOL("WildfireInterface");
    if (!marksTrial()) return chosen;

    if (LLFile::isfile(trialMark()))
    {
        std::string what;
        llifstream(trialMark().c_str()) >> what;
        unmark();
        LL_WARNS("AppInit") << "The viewer stopped the last time while Wildfire's login screen was coming up: " << what << LL_ENDL;
        if (what != "film")
        {
            gSavedSettings.setBOOL("WildfireInterface", false);
            LLNotificationsUtil::add("WildfireLoginStopped");
            return false;
        }
        // It is likely to be the film, and the screen can do without. If it was not, the next time will tell.
        gSavedSettings.setBOOL("WildfireLoginFilm", false);
    }
    if (chosen) mark("screen");
    return chosen;
}

// It lies over the still picture where something moves: the flames, their light and the water. The rest of the still picture
// is sharper than the film's.
class WildfireLoginView::Film
{
public:
    Film();
    ~Film();

    // Draws it over the still picture, which lies here. False when it has been turned off and has faded out.
    bool draw(const LLRect& page, bool on, F32 step);
    bool hasFailed() const          { return mFilm.hasFailed(); }
    // Has it gone round once, or will it never? Then it has done all that it ever does.
    bool wasTried() const           { return mFilm.hasFailed() || mWentRound; }

private:
    static WildfireFilm::Mask whatMoves();
    void show(const WildfireFilm::Picture& picture);

    WildfireFilm mFilm;
    WildfireFilmClock mClock;
    // Its pictures take turns in these. The viewer is ahead of the thread that hands over to the graphics card, and a new
    // picture in the place of the one before would be seen in a drawing that was made earlier.
    std::array<LLPointer<LLViewerTexture>, 3> mImages;
    LLFrameTimer mSinceAsked;       // for the screen's refreshes
    F64 mRefreshes = 0.;
    F32 mOpacity = 0.f;
    bool mDue = false;              // it is time for the next picture
    S32 mNumber = -1;               // of the one that is shown
    bool mWentRound = false;
    S32 mShown = 0;
    S32 mLate = 0;
};

WildfireLoginView::WildfireLoginView()
:   mPicture("windows/wildfire_login_still.jpg"),
    mMark("windows/wildfire_login_mark.png"),
    mStill(animationsAreOff())
{
}

WildfireLoginView::~WildfireLoginView()
{
    endTrial();
}

void WildfireLoginView::endTrial()
{
    if (mTried) return;
    mTried = true;
    unmark();
}

bool WildfireLoginView::postBuild()
{
    mLogin = getParentByType<FSPanelLogin>();
    mNames = getChild<LLComboBox>("username_combo");
    mChosenName = getChild<WildfireButton>("chosen_account");
    mUserEdit = getChild<WildfireField>("username_edit");
    mPasswordEdit = getChild<WildfireField>("password_edit");
    mShowPassword = getChild<WildfireButton>("password_show_btn");
    mHidePassword = getChild<WildfireButton>("password_hide_btn");
    mRememberName = getChild<WildfireButton>("remember_username_check");
    mRememberPassword = getChild<WildfireButton>("remember_check");
    mConnect = getChild<WildfireButton>("connect_btn");
    mPlace = getChild<WildfirePick>("start_location_combo");
    mGrid = getChild<WildfirePick>("server_combo");
    mMode = getChild<WildfirePick>("mode_combo");
    mNewPassword = getChild<WildfireButton>("password_new_btn");
    mRemove = getChild<WildfireButton>("remove_user_btn");
    mAnotherLine.button = getChild<WildfireButton>("another_account_btn");
    mBack = getChild<WildfireButton>("saved_accounts_btn");
    for (const char* name : { "preferences_btn", "grid_status_btn", "forgot_password_btn", "create_account_btn", "version_btn",
                              "firestorm_login_btn" })
    {
        mLinks.push_back(getChild<WildfireButton>(name));
    }
    mFilmButton = getChild<WildfireButton>("film_btn");

    const LLFontGL* choice = font(500, 16.f);
    for (WildfireField* field : { mUserEdit, mPasswordEdit })
    {
        field->setFont(font(400, 16.f));
    }
    for (WildfireButton* button : { mRememberName, mRememberPassword })
    {
        button->setWords(plainFont());
    }
    for (WildfireButton* button : { mShowPassword, mHidePassword, mNewPassword, mRemove })
    {
        button->setWords(linkFont());
    }
    for (WildfireButton* link : mLinks)
    {
        link->setWords(linkFont());
    }
    const LLColor4 dim = rgb(0xb3bed4);
    for (WildfireButton* button : { mNewPassword, mRemove, getChild<WildfireButton>("version_btn") })
    {
        button->setColors(dim, warmColor());
    }
    mConnect->setWords(font(700, 17.f));
    mBack->setWords(choice);
    mAnotherLine.button->setColors(rgb(0xffc48f), warmColor());
    mPlace->setWords(choice, plainFont());
    mGrid->setWords(choice, plainFont());
    mMode->setWords(linkFont(), linkFont());
    mModeWords = utf8str_to_wstring(getString("mode"));
    mFilmButton->setWords(font(500, 14.f));

    LLStringUtil::format_map_t args;
    args["VERSION"] = LLVersionInfo::instance().getShortVersion();
    getChild<WildfireButton>("version_btn")->setLabel(getString("version", args));

    mUserEdit->setKeystrokeCallback([this](LLLineEditor*, void*) { nameTyped(); }, nullptr);
    mUserEdit->setFocusLostCallback([this](LLFocusableElement*) { if (mNew) mLogin->onSelectUser(); });
    mAnotherLine.button->setCommitCallback([this](LLUICtrl*, const LLSD&) { anotherAccount(true); giveFocus(); });
    mBack->setCommitCallback([this](LLUICtrl*, const LLSD&) { savedAccounts(); });
    mNewPassword->setCommitCallback([this](LLUICtrl*, const LLSD&) { newPassword(); });
    const auto opens = [this](const char* button, const char* floater)
    {
        getChild<WildfireButton>(button)->setCommitCallback([floater](LLUICtrl*, const LLSD&) { LLFloaterReg::showInstance(floater); });
    };
    opens("preferences_btn", "preferences");
    opens("grid_status_btn", "grid_status");
    opens("version_btn", "sl_about");
    getChild<WildfireButton>("forgot_password_btn")->setCommitCallback([](LLUICtrl*, const LLSD&) { FSPanelLogin::onClickForgotPassword(nullptr); });
    getChild<WildfireButton>("create_account_btn")->setCommitCallback([](LLUICtrl*, const LLSD&) { FSPanelLogin::onClickNewAccount(nullptr); });
    getChild<WildfireButton>("firestorm_login_btn")->setCommitCallback([](LLUICtrl*, const LLSD&) { gSavedSettings.setBOOL("WildfireInterface", false); });
    mFilmButton->setCommitCallback([](LLUICtrl*, const LLSD&) { gSavedSettings.setBOOL("WildfireLoginFilm", !gSavedSettings.getBOOL("WildfireLoginFilm")); });
    return true;
}

//---------------------------------------------------------------------------
// The accounts
//---------------------------------------------------------------------------
S32 WildfireLoginView::find(const std::string& credential) const
{
    for (std::size_t i = 0; i < mAccounts.size(); ++i)
    {
        if (mAccounts[i].credential == credential) return (S32)i;
    }
    return -1;
}

void WildfireLoginView::accountsChanged()
{
    mAccounts.clear();
    bool any_password = false;
    for (const LLScrollListItem* item : mNames->getChild<LLScrollListCtrl>("ComboBox")->getAllData())
    {
        Account account;
        account.credential = item->getValue().asString();
        const std::size_t at = account.credential.find('@');
        if (at == std::string::npos) continue;

        account.name = shownName(account.credential.substr(0, at));
        account.grid = account.credential.substr(at + 1);
        const std::string grid = LLGridManager::getInstance()->getGridLabel(account.grid);
        if (grid != SECOND_LIFE_MAIN_LABEL)
        {
            account.note = utf8str_to_wstring(grid);
        }
        account.hasPassword = !passwordOf(account.credential).empty();
        any_password = any_password || account.hasPassword;

        const std::size_t index = mAccounts.size();
        if (index == mNameButtons.size())
        {
            WildfireButton::Params params;
            params.name("account_" + std::to_string(index));
            params.tab_stop(false);     // the arrow keys go through the names
            WildfireButton* button = LLUICtrlFactory::create<WildfireButton>(params);
            button->setColors(rgb(0xc3cfe6), warmColor());
            button->setCommitCallback([this, index](LLUICtrl*, const LLSD&) { choose((S32)index); giveFocus(); });
            addChild(button);
            mNameButtons.push_back(button);
        }
        account.button = mNameButtons[index];
        account.button->setLabel(account.name);
        mAccounts.push_back(account);
    }
    if (!any_password)
    {
        // Somebody who saves no passwords knows it, and need not be told on every line.
        for (Account& account : mAccounts) account.hasPassword = true;
    }

    mPage = Page();     // the new names get their font
    mChosen = find(mNames->getValue().asString());
    if (mNew && mChosen >= 0 && mUserEdit->getText().empty())
    {
        // Filling the list has chosen one of them. Those who have just asked for the empty fields keep them.
        if (mAskedForNew)
        {
            nameTyped();
        }
        else
        {
            choose(mChosen);
        }
    }
}

void WildfireLoginView::accountRemoved()
{
    if (mAccounts.empty())
    {
        anotherAccount(false);
    }
    else
    {
        choose(llmin(mLastChosen, (S32)mAccounts.size() - 1));
    }
    giveFocus();
}

void WildfireLoginView::choose(S32 index)
{
    startGliding();
    mNew = false;
    mNames->selectByValue(mAccounts[index].credential);
    mLogin->mPreviousUsername.clear();      // or it would not be read again
    mLogin->onSelectUser();
}

void WildfireLoginView::chooseAny()
{
    // One that belongs to the chosen grid, which may have been asked for on the command line.
    const std::string grid = LLGridManager::getInstance()->getGrid();
    for (std::size_t i = 0; i < mAccounts.size(); ++i)
    {
        if (mAccounts[i].grid == grid)
        {
            choose((S32)i);
            return;
        }
    }
    anotherAccount(false);
}

void WildfireLoginView::anotherAccount(bool asked_for)
{
    startGliding();
    mNew = true;
    mAskedForNew = asked_for;
    mUserEdit->clear();
    nameTyped();
    mPasswordEdit->clear();
    mLogin->mPasswordModified = false;
    mLogin->mPreviousUsername.clear();
}

void WildfireLoginView::savedAccounts()
{
    choose(llclamp(mLastChosen, 0, (S32)mAccounts.size() - 1));
    giveFocus();
}

void WildfireLoginView::newPassword()
{
    if (wantsPassword())
    {
        // The saved one, after all.
        mLogin->mPreviousUsername.clear();
        mLogin->onSelectUser();
    }
    else
    {
        mPasswordEdit->clear();
        mLogin->mPasswordModified = true;
    }
    giveFocus();
}

void WildfireLoginView::nameTyped()
{
    // The login panel reads the name from its box of names. It is put there as it is typed: one that begins like a saved
    // name is not to be exchanged for it.
    mNames->clear();
    mNames->setLabel(mUserEdit->getText());
    mLogin->onUsernameTextChanged();
}

void WildfireLoginView::nameThePlace()
{
    // The login panel writes the place that was chosen as "Region/128/128/25". A favorite is shown by its own name instead,
    // also after a change to an account that does not have it, and a region that was typed without a point in it is shown
    // without one.
    LLScrollListCtrl* list = mPlace->getChild<LLScrollListCtrl>("ComboBox");
    const std::string text = mPlace->getSimple();
    const std::string named = text + '\n' + std::to_string(list->getItemCount()) + '\n' + mNames->getValue().asString();
    if (named == mPlaceNamed) return;

    mPlaceNamed = named;
    for (const LLScrollListItem* item : list->getAllData())
    {
        const LLSLURL place(item->getValue().asString());
        if (place.getType() == LLSLURL::LOCATION)
        {
            mFavorites[place.getLocationString()] = item->getColumn(0)->getValue().asString();
        }
    }

    std::string shown;
    if (mPlace->getCurrentIndex() < 0 && text.find('/') != std::string::npos)
    {
        static const std::string its_middle = "/128/128/0";
        if (const auto favorite = mFavorites.find(text); favorite != mFavorites.end())
        {
            shown = favorite->second;
        }
        else if (LLStringUtil::endsWith(text, its_middle))
        {
            shown = text.substr(0, text.size() - its_middle.size());
        }
    }
    mPlace->setShown(shown);
}

void WildfireLoginView::fieldsSet()
{
    const std::string name = mNames->getValue().asString();
    const S32 index = find(name);
    if (index >= 0)
    {
        if (index != mChosen || mNew) startGliding();
        mNew = false;
        mChosen = mLastChosen = index;
        mUserEdit->clear();
        mRememberNameOff = !mRememberName->getToggleState();
    }
    else if (!name.empty())
    {
        mNew = mAskedForNew = true;
        mUserEdit->setText(name);
    }
    else if (mNew && !mUserEdit->getText().empty())
    {
        nameTyped();
    }
    else
    {
        chooseAny();
    }
    mMessage.clear();
}

void WildfireLoginView::gridChosen()
{
    const std::string chosen = mNames->getValue().asString();
    const std::string here = FSPanelLogin::credentialName();
    if (mNew && (mAskedForNew || !mUserEdit->getText().empty())) return;    // what is typed goes with any grid
    if (here == chosen && mLogin->mPasswordModified) return;                // and nothing has changed for this one

    if (mNames->selectByValue(here))
    {
        FSPanelLogin::setFields(gSecAPIHandler->loadCredential(here));
        mLogin->mPasswordModified = false;
    }
    else if (mNames->selectByValue(chosen))
    {
        // The chosen account belongs to another grid. Its name may well be right here too, but its password is not known.
        if (!mLogin->mPasswordModified) mPasswordEdit->clear();
        mChosen = mLastChosen = find(chosen);
    }
    else
    {
        chooseAny();
    }
}

bool WildfireLoginView::showsOtherGrid(const std::string& grid) const
{
    // When a link to a place is opened while this screen is up, LLStartUp tells the grid manager before the login panel.
    // Only the box of grids still knows then that the grid is a new one.
    return mShown && mGrid->isInVisibleChain() && mGrid->getValue().asString() != grid;
}

void WildfireLoginView::gridsChanged()
{
#if OPENSIM && !SINGLEGRID
    mGrid->add(getString("add_grid"), LLSD(std::string()));
#endif
}

void WildfireLoginView::typing()
{
    mMessage.clear();
}

bool WildfireLoginView::wantsPassword() const
{
    return mLogin->mPasswordModified || mPasswordEdit->getText().empty();
}

bool WildfireLoginView::hasSavedPassword() const
{
    return !mNew && FSPanelLogin::credentialName() == mAccounts[mChosen].credential && !passwordOf(mAccounts[mChosen].credential).empty();
}

void WildfireLoginView::ask(const std::string& message, WildfireField* field)
{
    mMessage = utf8str_to_wstring(getString(message));
    focusOn(field);
}

void WildfireLoginView::focusOn(LLUICtrl* control)
{
    // What is not on the page cannot keep the focus. It may just have been given a place there.
    mKeepInView = true;
    arrange();
    control->setFocus(true);
}

bool WildfireLoginView::readyToConnect()
{
    if (mNew) mLogin->onSelectUser();       // the Enter key does not leave the field, which is when a name is read
    if (mNames->getValue().asString().empty())
    {
        ask("ask_username", mUserEdit);
        return false;
    }
    if (mPasswordEdit->getText().empty())
    {
        ask("ask_password", mPasswordEdit);
        return false;
    }
    if (!mNew && !mLogin->mPasswordModified)
    {
        // The box for it is not shown with a saved password, and what is saved stays saved.
        mRememberPassword->setValue(true);
    }
    return true;
}

void WildfireLoginView::giveFocus()
{
    WildfireField* field = mNew && mUserEdit->getText().empty() ? mUserEdit : mNew || wantsPassword() ? mPasswordEdit : nullptr;
    if (field)
    {
        focusOn(field);
        field->selectAll();
    }
    else
    {
        focusOn(mChosenName);
    }
}

bool WildfireLoginView::handleKeyHere(KEY key, MASK mask)
{
    mKeepInView = true;
    const S32 step = mask != MASK_NONE ? 0 : key == KEY_DOWN ? 1 : key == KEY_UP ? -1 : 0;
    if (step != 0 && !mNew && mChosen >= 0 && mChosenName->hasFocus())
    {
        const S32 count = (S32)mAccounts.size();
        choose((mChosen + step + count) % count);
        mChosenName->showKeyboardRing();
        return true;
    }
    if (key == KEY_ESCAPE)
    {
        // Back to the saved accounts, or to the saved password. Where there is no way back, all stays as it is.
        if (mNew && !mAccounts.empty())
        {
            savedAccounts();
        }
        else if (hasSavedPassword() && wantsPassword())
        {
            newPassword();
        }
        return true;
    }
    return LLPanel::handleKeyHere(key, mask);
}

bool WildfireLoginView::handleScrollWheel(S32 x, S32 y, S32 clicks)
{
    if (!LLPanel::handleScrollWheel(x, y, clicks))
    {
        mScrollTo = llclamp(mScrollTo + (F32)(clicks * mPage.row), 0.f, mScrollMost);
    }
    return true;
}

//---------------------------------------------------------------------------
// Where everything stands
//---------------------------------------------------------------------------
F32 WildfireLoginView::passed(const LLFrameTimer& since, F32 time) const
{
    return mStill ? 1.f : eased(since.getElapsedTimeF32() / time);
}

void WildfireLoginView::startGliding()
{
    mSinceMoved.reset();
    for (Account& account : mAccounts)
    {
        account.from = account.top;
    }
    mAnotherLine.from = mAnotherLine.top;
    mKeepInView = true;
}

void WildfireLoginView::put(LLView* view, S32 left, S32 top, S32 width, S32 height)
{
    // What has been moved out of the list must not be in the way of the mouse. It stays visible, so the keyboard reaches it.
    if (seen((F32)top, (F32)height) <= 0.f && top < mFooterTop) left -= kFarAway;

    const S32 upper = getRect().getHeight() - top;
    view->setShape(LLRect(left, upper, left + width, upper - height));
}

void WildfireLoginView::glideTo(Line& line, S32 top)
{
    if (line.from == Line::NOWHERE) line.from = (F32)top;
    line.top = lerp(line.from, (F32)top, passed(mSinceMoved, kGlide));
    put(line.button, mPage.left, ll_round(line.top), llmin(line.button->wantedWidth(), mPage.width), mPage.row);
}

void WildfireLoginView::arrange()
{
    if (!mNew && mChosen < 0) chooseAny();

    const S32 width = getRect().getWidth(), height = getRect().getHeight();
    Page page;
    page.left = ll_round(llclamp(0.05f * (F32)width, 28.f, 76.f));
    page.width = llmin(kColumn, ll_round(0.88f * (F32)width));
    page.low = height <= 480;
    page.top = page.low ? 44 : 104;
    page.row = height <= 700 ? 32 : 38;
    page.big = height <= 700 ? 58 : 70;
    const S32 footer = arrangeFooter(0, false);
    mFooterTop = height - kGap - footer;
    page.bottom = mFooterTop - 22;
    if (page.row != mPage.row)
    {
        const F32 size = page.row == 32 ? 21.f : 24.f;
        for (WildfireButton* button : mNameButtons) button->setWords(font(500, size), -0.018f * size);
        mAnotherLine.button->setWords(font(500, size), -0.018f * size);
    }
    mPage = page;
    nameThePlace();
    arrangeFooter(mFooterTop, true);
    arrangeTitle();
    arrangeFilmButton();

    // The names before the chosen one, its own part of the page, and the names after it.
    const S32 count = (S32)mAccounts.size();
    const S32 before = mNew ? 0 : mChosen * page.row;
    const S32 block = page.big + arrangeForm(0, false);
    const S32 whole = mNew ? block : (count - 1) * page.row + block + page.row;
    const S32 room = page.bottom - page.top;

    mScrollMost = (F32)llmax(0, whole - room);
    if (mKeepInView || before != mBlockTop || block != mBlockHeight || room != mRoom)
    {
        // Some of its neighbours are shown too, or nobody would know that there are any.
        const S32 beside = llclamp((room - block) / 2, 0, 2 * page.row);
        mScrollTo = llmin(llmax(mScrollTo, (F32)(before + block + beside - room)), (F32)(before - beside));
        mBlockTop = before;
        mBlockHeight = block;
        mRoom = room;
        mKeepInView = false;
    }
    mScrollTo = llclamp(mScrollTo, 0.f, mScrollMost);
    const F32 part = mStill || passed(mSinceMoved, kGlide) < 1.f ? 1.f : llmin(1.f, 16.f * mStep);
    mScroll += (mScrollTo - mScroll) * part;
    if (fabsf(mScrollTo - mScroll) < 0.5f) mScroll = mScrollTo;

    S32 y = page.top + (whole > room ? -ll_round(mScroll) : (room - whole) / 2);
    for (S32 i = 0; i < (S32)mNameButtons.size(); ++i)
    {
        const bool in_list = !mNew && i < count && i != mChosen;
        mNameButtons[i]->setVisible(in_list);
        if (in_list) glideTo(mAccounts[i], y + (i < mChosen ? i * page.row : block + (i - 1) * page.row));
    }
    mAnotherLine.button->setVisible(!mNew);
    if (!mNew) glideTo(mAnotherLine, y + block + (count - 1) * page.row);

    y += before;
    mTitleTop = y;
    mChosenName->setVisible(!mNew);
    if (!mNew)
    {
        // It comes from here when another account is chosen.
        mAccounts[mChosen].top = mAccounts[mChosen].from = (F32)(y + (page.big - page.row) / 2);
        put(mChosenName, page.left, y, llceil(textWidth(mTitleFont, mTitle, mTitleSpacing)), page.big);
    }
    arrangeForm(y + page.big, true);
}

void WildfireLoginView::arrangeTitle()
{
    // In steps, so that a window that is being made larger does not need a font of its own for every width on the way.
    const F32 width = (F32)getRect().getWidth(), room = llmin(width - 2.f * (F32)mPage.left, (F32)kColumn);
    F32 size = mPage.big == 58 ? 46.f : llclamp(4.f * (F32)ll_round(0.041f * width / 4.f), 40.f, 60.f);
    const LLWString text = utf8str_to_wstring(mNew ? getString(mAccounts.empty() ? "welcome" : "another_account") : mAccounts[mChosen].name);
    const auto spacing = [](F32 size) { return -0.045f * size; };
    while (size > 30.f && textWidth(font(600, size), text, spacing(size)) > room) size -= 4.f;

    mTitleFont = font(600, size);
    mTitleSpacing = spacing(size);
    mTitle = fitted(mTitleFont, text, mTitleSpacing, room);
    if (!mNew)
    {
        mChosenName->setWords(mTitleFont, mTitleSpacing);
        mChosenName->setLabel(mAccounts[mChosen].name);
    }
}

void WildfireLoginView::arrangeFilmButton()
{
    const bool on = gSavedSettings.getBOOL("WildfireLoginFilm");
    mFilmButton->setVisible(!mFilm || !mFilm->hasFailed());
    mFilmButton->setToggleState(on);
    mFilmButton->setLabel(getString(on ? "pause_film" : "play_film"));

    // In the upper right corner. A low page has just enough room for it between the menu bar and the accounts.
    const S32 side = ll_round(llclamp(0.026f * (F32)getRect().getWidth(), 20.f, 36.f));
    const S32 width = llmin(mFilmButton->wantedWidth(), getRect().getWidth() - 2 * side);
    LLRect place;
    place.setLeftTopAndSize(getRect().getWidth() - side - width, getRect().getHeight() - (mPage.low ? 20 : 30), width, mPage.low ? 24 : 40);
    mFilmButton->setShape(place);
}

S32 WildfireLoginView::arrangeForm(S32 top, bool place)
{
    const S32 left = mPage.left, width = mPage.width, field = llmin(kFieldWidth, width);
    const bool password = mNew || wantsPassword();
    const auto show = [place](LLView* view, bool on)
    {
        if (place && (bool)view->getVisible() != on) view->setVisible(on);
        return on;
    };
    const auto add = [this, place](Row& row, LLView* view, S32 wide)
    {
        const LLCoordGL at = row.next(wide);
        if (place) put(view, at.mX, at.mY, wide, row.height());
        return at;
    };

    S32 y = top + (mNew ? 20 : 10);
    const bool name = show(mUserEdit, mNew);
    const bool remember_name = show(mRememberName, name || (password && mRememberNameOff));
    if (name)
    {
        Row row(left, y, width, kFieldHeight, 18, 0);
        add(row, mUserEdit, field);
        add(row, mRememberName, mRememberName->wantedWidth());
        y = row.bottom() + 14;
    }

    show(mPasswordEdit, password);
    show(mRememberPassword, password);
    show(mShowPassword, password && !mLogin->mShowPassword);
    show(mHidePassword, password && mLogin->mShowPassword);
    if (password)
    {
        Row row(left, y, width, kFieldHeight, 18, 0);
        const LLCoordGL at = add(row, mPasswordEdit, field);
        if (place)
        {
            WildfireButton* button = mLogin->mShowPassword ? mHidePassword : mShowPassword;
            const S32 wide = button->wantedWidth();
            put(button, at.mX + field - 14 - wide, at.mY + (kFieldHeight - kLinkHeight) / 2, wide, kLinkHeight);
        }
        if (remember_name && !name) add(row, mRememberName, mRememberName->wantedWidth());
        add(row, mRememberPassword, mRememberPassword->wantedWidth());
        y = row.bottom();
        if (!mMessage.empty())
        {
            if (place) mMessageTop = y + 8;
            y += 8 + 22;
        }
        y += mNew ? 22 : 14;
    }

    Row row(left, y, width, kButtonHeight, kGap, 0);
    add(row, mConnect, mConnect->wantedWidth());
    for (WildfirePick* pick : { mPlace, mGrid })
    {
        LLView* holder = pick->getParent();
        if (holder->getVisible()) add(row, holder, pick->wantedWidth(llmin(260, width)));
    }
    if (show(mBack, mNew && !mAccounts.empty())) add(row, mBack, mBack->wantedWidth());
    y = row.bottom();

    show(mRemove, !mNew);
    if (show(mNewPassword, hasSavedPassword()) && place)
    {
        mNewPassword->setLabel(getString(password ? "saved_password" : "new_password"));
    }
    if (!mNew)
    {
        Row links(left, y + 12, width, kLinkHeight, kGap, kLinkGap);
        if (hasSavedPassword()) add(links, mNewPassword, mNewPassword->wantedWidth());
        add(links, mRemove, mRemove->wantedWidth());
        y = links.bottom() + 22;
    }
    return y - top;
}

S32 WildfireLoginView::arrangeFooter(S32 top, bool place)
{
    const S32 side = place ? mPage.left : ll_round(llclamp(0.05f * (F32)getRect().getWidth(), 28.f, 76.f));
    const S32 width = getRect().getWidth() - 2 * side;
    const S32 words = llceil(textWidth(linkFont(), mModeWords)) + 7, mode = words + mMode->wantedWidth(160);
    const S32 last = mLinks.back()->wantedWidth();

    Row row(side, top, width, kLinkHeight, kGap, kLinkGap);
    S32 used = 0;
    for (WildfireButton* link : mLinks)
    {
        if (link == mLinks.back()) break;
        const S32 wide = link->wantedWidth();
        const LLCoordGL at = row.next(wide);
        used += wide + kGap;
        if (place) put(link, at.mX, at.mY, wide, kLinkHeight);
    }
    if (used + mode + kGap + last <= width) row.goTo(side + width - mode - kGap - last);

    const LLCoordGL mode_at = row.next(mode), last_at = row.next(last);
    if (place)
    {
        mModeWordsAt = mode_at;
        put(mMode, mode_at.mX + words, mode_at.mY, mode - words, kLinkHeight);
        put(mLinks.back(), last_at.mX, last_at.mY, last, kLinkHeight);
    }
    return row.bottom() - top;
}

//---------------------------------------------------------------------------
// What is seen
//---------------------------------------------------------------------------
F32 WildfireLoginView::seen(F32 top, F32 height) const
{
    constexpr F32 around = 7.f;     // letters do not fill their line
    const F32 from_top = top + around - (F32)mPage.top, from_bottom = (F32)mPage.bottom - (top + height - around);
    return llclamp((llmin(from_top, from_bottom) + kOver) / kFade, 0.f, 1.f);
}

void WildfireLoginView::draw()
{
    // After Log In the loading screen lies over this one until the login server has answered. If the viewer stops then, it is
    // not because of this one.
    const LLProgressView* loading = gViewerWindow->getProgressView();
    if (loading && loading->coversAll())
    {
        endTrial();
        return;
    }

    mStep = llmin(mSinceDrawn.getElapsedTimeAndResetF32(), 0.1f);
    if (!mShown)
    {
        mShown = true;
        mSinceShown.reset();
    }
    else if (mSinceShown.getElapsedTimeF32() > kTriedAfter && (!mFilm || mFilm->wasTried()))
    {
        endTrial();
    }

    arrange();
    drawPicture();

    LLViewDrawContext context(passed(mSinceShown, kFadeIn));
    drawHeader();
    drawAccounts();
    drawForm();
    drawFooter();
    if (mFilmButton->getVisible()) drawChild(mFilmButton);
}

WildfireLoginView::Picture::Picture(const std::string& file)
:   image(LLViewerTextureManager::getFetchedTextureFromFile(file, FTT_LOCAL_FILE, true, LLGLTexture::BOOST_UI))
{
    // It comes from the skin's own folder, with smaller copies of itself, so it is smooth at every size.
    image->setAddressMode(LLTexUnit::TAM_CLAMP);
    image->getGLTexture()->setAllowCompression(false);
    // It has to be there at once when it is needed again, also after a while in a window that was minimized or very low.
    image->setNoDelete();
}

WildfireLoginView::Picture::~Picture()
{
    // Nobody looks at it in the world, so there it may leave the graphics card's memory.
    image->forceActive();
}

bool WildfireLoginView::Picture::isHere()
{
    if (!shown && image->hasGLTexture() && image->getOriginalWidth() > 0)
    {
        shown = true;
        since.reset();
    }
    return shown;
}

void WildfireLoginView::drawImage(Picture& picture, S32 left, S32 bottom, S32 width, S32 height, F32 opacity) const
{
    if (!picture.isHere()) return;

    // In memory it lies in the corner of a larger one, whose sides are powers of two.
    LLViewerFetchedTexture* image = picture.image;
    const LLRectf part(0.f, (F32)image->getOriginalHeight() / (F32)image->getFullHeight(), (F32)image->getOriginalWidth() / (F32)image->getFullWidth(), 0.f);
    gl_draw_scaled_image(left, bottom, width, height, image, LLColor4::white % (opacity * passed(picture.since, kFadeIn)), part);
}

WildfireLoginView::Film::Film()
    // It ends nearly as it begins, and from picture 238 to picture 2 is a step like the others in it. The first two and the last
    // hardly move. With them the fire would seem to stop for a moment each time round.
:   mFilm(filmFile("wildfire_login_loop.mp4"), { 238, 2 }, whatMoves())
{
}

WildfireLoginView::Film::~Film()
{
    if (mShown == 0) return;
    LL_INFOS("Film") << "The login's film: " << mShown << " pictures were shown, " << mLate << " of them late, on a screen with " << mRefreshes
                     << " refreshes a second" << LL_ENDL;
}

// static
WildfireFilm::Mask WildfireLoginView::Film::whatMoves()
{
    WildfireFilm::Mask mask;
    LLPointer<LLImagePNG> file = new LLImagePNG;
    LLPointer<LLImageRaw> image = new LLImageRaw;
    if (file->load(filmFile("wildfire_login_loop_mask.png")) && file->decode(image, 0.f) && image->getData())
    {
        mask.width = image->getWidth();
        mask.height = image->getHeight();
        mask.seen.reserve((size_t)mask.width * mask.height);
        for (S32 row = mask.height - 1; row >= 0; --row)
        {
            for (S32 x = 0; x < mask.width; ++x)
            {
                mask.seen.push_back(image->getData()[((size_t)row * mask.width + x) * image->getComponents()]);
            }
        }
    }
    return mask;
}

void WildfireLoginView::Film::show(const WildfireFilm::Picture& picture)
{
    ++mShown;
    mWentRound = mWentRound || picture.number < mNumber;
    mNumber = picture.number;

    const WildfireFilm::Place& place = mFilm.place();
    LLPointer<LLViewerTexture>& image = mImages[mShown % mImages.size()];
    if (image.isNull())
    {
        // The sides of what the graphics card gets have to be powers of two. The picture lies in a corner of it.
        const S32 side = (S32)get_next_power_two((U32)llmax(place.width, place.height), 4096);
        LLPointer<LLImageRaw> empty = new LLImageRaw(side, side, 4);
        empty->clear();
        image = LLViewerTextureManager::getLocalTexture(empty.get(), false);
        image->setAddressMode(LLTexUnit::TAM_CLAMP);
    }
    image->setSubImage(picture.pixels.data(), place.width, place.height, 0, 0, place.width, place.height);
}

bool WildfireLoginView::Film::draw(const LLRect& page, bool on, F32 step)
{
    if (mFilm.hasFailed() || (mShown == 0 && !mFilm.isReady())) return on;

    if (mRefreshes <= 0. || mSinceAsked.getElapsedTimeF32() > 1.f)
    {
        mRefreshes = WildfireFilm::refreshesPerSecond(gViewerWindow->getPlatformWindow());
        mSinceAsked.reset();
    }
    WildfireFilm::noteDrawn(mRefreshes);

    if (mClock.isTime(LLTimer::getTotalSeconds(), mRefreshes)) mDue = true;
    if (mDue)
    {
        // If it is late the one before stays. None is left out.
        if (const WildfireFilm::Picture* picture = mFilm.next())
        {
            show(*picture);
            mDue = false;
        }
        else
        {
            ++mLate;
        }
    }

    mOpacity = llclamp(mOpacity + (on ? step : -step) / kFadeIn, 0.f, 1.f);

    // How many of the film's pixels there are to a unit of the page. Half a pixel at the edges is left out, for there is
    // nothing beyond them to mix it with.
    const WildfireFilm::Place& place = mFilm.place();
    const F32 across = (F32)place.film_width / (F32)page.getWidth(), down = (F32)place.film_height / (F32)page.getHeight();
    const S32 left = llceil(((F32)place.left + 0.5f) / across), right = llfloor(((F32)(place.left + place.width) - 0.5f) / across);
    const S32 top = llceil(((F32)place.top + 0.5f) / down), bottom = llfloor(((F32)(place.top + place.height) - 0.5f) / down);
    LLViewerTexture* image = mImages[mShown % mImages.size()];
    const F32 side = (F32)image->getFullWidth();
    const LLRectf part(((F32)left * across - (F32)place.left) / side, ((F32)top * down - (F32)place.top) / side,
                       ((F32)right * across - (F32)place.left) / side, ((F32)bottom * down - (F32)place.top) / side);
    gl_draw_scaled_image(page.mLeft + left, page.mTop - bottom, right - left, bottom - top, image, LLColor4::white % mOpacity, part);
    return on || mOpacity > 0.f;
}

void WildfireLoginView::drawPicture()
{
    const F32 width = (F32)getRect().getWidth(), height = (F32)getRect().getHeight();
    gl_rect_2d(getLocalRect(), rgb(0x070c18));
    if (mPicture.isHere())
    {
        // It covers the page and keeps its shape.
        const F32 wide = (F32)mPicture.image->getOriginalWidth(), high = (F32)mPicture.image->getOriginalHeight();
        const F32 scale = llmax(width / wide, height / high);
        LLRect page;
        page.setOriginAndSize(0, 0, llceil(wide * scale), llceil(high * scale));
        page.translate(((S32)width - page.getWidth()) / 2, ((S32)height - page.getHeight()) / 2);
        drawImage(mPicture, page.mLeft, page.mBottom, page.getWidth(), page.getHeight(), 1.f);

        drawFilm(page);
    }

    // Darker behind the words.
    const F32 shown = passed(mSinceShown, kFadeIn);
    const auto shade = [shown](F32 opacity) { return rgb(0x050a18, opacity * shown); };
    fadeAcross(LLRectf(0.f, height, 440.f, 0.f), shade(0.46f), shade(0.30f));
    fadeAcross(LLRectf(440.f, height, 820.f, 0.f), shade(0.30f), shade(0.f));
    const F32 low = (F32)(getRect().getHeight() - mPage.bottom) + 82.f;
    fadeUp(LLRectf(0.f, low, width, 0.f), rgb(0x050812, 0.84f * shown), rgb(0x050812, 0.f));
}

void WildfireLoginView::drawFilm(const LLRect& page)
{
    const bool on = gSavedSettings.getBOOL("WildfireLoginFilm");
    if (on && !mFilm)
    {
        mTried = false;
        mark("film");
        mFilm = std::make_unique<Film>();
    }
    if (mFilm && !mFilm->draw(page, on, mStep)) mFilm.reset();
}

void WildfireLoginView::drawHeader()
{
    if (mPage.low) return;

    const LLFontGL* bold = font(600, 21.f);
    const LLWString name = utf8str_to_wstring(LLTrans::getString("APP_NAME"));
    const F32 left = (F32)(mPage.left + 48), spacing = -0.42f;
    // A narrow window has no room for both this and the film's button, which is wider in some languages than in others.
    if (mFilmButton->getVisible() && left + textWidth(bold, name, spacing) + 12.f > (F32)mFilmButton->getRect().mLeft) return;

    const F32 opacity = getDrawContext().mAlpha;
    const S32 side = 46, top = getRect().getHeight() - 40;
    drawImage(mMark, mPage.left - 8, top - side, side, side, opacity);
    drawText(bold, name, left, baselineFor(bold, (F32)(top - side / 2)), spacing, textColor(opacity));
}

void WildfireLoginView::drawAccounts()
{
    if (mNew) return;

    const LLFontGL* small = font(400, 13.f);
    const LLFontGL* strong = font(500, 13.f);
    for (S32 i = 0; i < (S32)mAccounts.size(); ++i)
    {
        const Account& account = mAccounts[i];
        const F32 part = seen(account.top, (F32)mPage.row);
        if (i == mChosen || part <= 0.f) continue;

        LLViewDrawContext context(part);
        const F32 opacity = getDrawContext().mAlpha;
        drawChild(account.button);
        const LLRect& name = account.button->getRect();
        F32 x = (F32)name.mRight + 14.f;
        const F32 middle = (F32)name.getCenterY();
        if (!account.note.empty())
        {
            drawText(small, account.note, x, baselineFor(small, middle - 1.f), 0.f, rgb(0xa3b0ca, opacity));
            x += textWidth(small, account.note) + 14.f;
        }
        if (!account.hasPassword)
        {
            const LLWString words = utf8str_to_wstring(getString("password_needed"));
            const LLRectf pill = snapped(LLRectf(x - 1.f, middle + 12.f, x + 19.f + textWidth(strong, words), middle - 12.f));
            roundBox(pill, 12.f, rgb(0x080d1b, 0.72f * opacity));
            roundLine(pill, 12.f, 1.f, rgb(0xd6e2ff, 0.26f * opacity));
            drawText(strong, words, x + 9.f, baselineFor(strong, middle + 0.5f), 0.f, rgb(0xdfe6f4, opacity));
        }
    }

    const F32 part = seen(mAnotherLine.top, (F32)mPage.row);
    if (part > 0.f)
    {
        LLViewDrawContext context(part);
        drawChild(mAnotherLine.button);
    }
}

void WildfireLoginView::drawForm()
{
    LLViewDrawContext context(passed(mSinceMoved, kGlide));
    const F32 height = (F32)getRect().getHeight();
    if (mNew)
    {
        const F32 middle = height - (F32)mTitleTop - 0.5f * (F32)mPage.big, opacity = getDrawContext().mAlpha * seen((F32)mTitleTop, (F32)mPage.big);
        drawTitle(mTitleFont, mTitle, (F32)mPage.left, baselineFor(mTitleFont, middle), mTitleSpacing, opacity);
    }
    if ((mNew || wantsPassword()) && !mMessage.empty())
    {
        const F32 middle = height - (F32)mMessageTop - 11.f, opacity = getDrawContext().mAlpha * seen((F32)mMessageTop, 22.f);
        drawText(plainFont(), mMessage, (F32)mPage.left, baselineFor(plainFont(), middle), 0.f, rgb(0xffcf9c, opacity));
    }

    // The button that shows the password lies on the field it belongs to.
    for (LLView* view : std::initializer_list<LLView*>{ mChosenName, mConnect, mUserEdit, mRememberName, mPasswordEdit, mShowPassword, mHidePassword,
                                                        mRememberPassword, mPlace->getParent(), mGrid->getParent(), mBack, mNewPassword, mRemove })
    {
        const F32 part = view->getVisible() ? seen(height - (F32)view->getRect().mTop, (F32)view->getRect().getHeight()) : 0.f;
        if (part <= 0.f) continue;

        LLViewDrawContext near_the_end(part);
        drawChild(view);
    }
}

void WildfireLoginView::drawFooter()
{
    const F32 height = (F32)getRect().getHeight(), opacity = getDrawContext().mAlpha;
    for (WildfireButton* link : mLinks)
    {
        drawChild(link);
    }
    drawText(linkFont(), mModeWords, (F32)mModeWordsAt.mX, baselineFor(linkFont(), height - (F32)mModeWordsAt.mY - 0.5f * kLinkHeight), 0.f,
             rgb(0xb3bed4, opacity));
    drawChild(mMode);

    std::string preparing;
    F32 ready = 0.f;
    if (LLStartUp::isPreparingGraphics(preparing, ready))
    {
        const LLWString words = utf8str_to_wstring(preparing);
        drawText(linkFont(), words, (F32)(getRect().getWidth() - mPage.left) - textWidth(linkFont(), words),
                 baselineFor(linkFont(), height - (F32)mFooterTop + 14.f + 0.5f * kLinkHeight), 0.f, rgb(0xb3bed4, opacity));
    }
}
