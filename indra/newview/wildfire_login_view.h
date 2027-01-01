// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_login_view.h
 * @brief Wildfire's own login screen: the saved accounts as names over a film, and the chosen one's fields under it.
 *
 * It is only what is seen. FSPanelLogin still holds the accounts, the passwords and the grids and does the logging in, for
 * this screen as for Firestorm's. The two find each other through the names of the controls in panel_wildfire_login.xml
 * and through the few calls below.
 */

#pragma once

#include "llcoord.h"
#include "llframetimer.h"
#include "llpanel.h"
#include "wildfire_ui_picture.h"

#include <map>
#include <memory>
#include <vector>

class FSPanelLogin;
class LLComboBox;
class LLFontGL;
class WildfireButton;
class WildfireField;
class WildfirePick;

class WildfireLoginView : public LLPanel
{
public:
    WildfireLoginView();
    ~WildfireLoginView() override;

    // Is this the screen that was chosen? A fault in it must not keep anybody out of the viewer: if the viewer disappeared
    // the last time while it was coming up the answer is no, Firestorm's is chosen again, and the person is told so.
    static bool mayTry();

    // An account is saved under its name as it was typed. This is how the name is shown.
    static std::string shownName(std::string account);

    bool postBuild() override;
    void draw() override;
    bool handleKeyHere(KEY key, MASK mask) override;
    bool handleScrollWheel(S32 x, S32 y, S32 clicks) override;

    // From the login panel: the list of saved accounts was filled anew, one of them was removed, a name was put in the
    // fields, another grid was chosen, the list of grids was filled anew, something was typed.
    void accountsChanged();
    void accountRemoved();
    void fieldsSet();
    void gridChosen();
    void gridsChanged();
    void typing();

    // Is another grid than this one shown as the chosen one?
    bool showsOtherGrid(const std::string& grid) const;

    // Is there a name and a password to log in with? If not, what is missing gets asked for.
    bool readyToConnect();
    void giveFocus();

    // For Wildfire's loading screen, which lies over this one until the login server has answered. The picture covers the
    // whole window, and not only this screen: then it stands still when it is another that draws it.
    void drawPicture(const LLRect& window);
    void drawStill(const LLRect& window, F32 opacity);
    // Is there nothing else to see here any more?
    bool wordsAreGone() const { return mWords <= 0.f; }
    // And when somebody did not want to wait for a region any longer, the next one of these tells them what they can do.
    static void regionWasSlow() { sRegionWasSlow = true; }

private:
    // A line of the list. It glides to its new place when another account is chosen.
    struct Line
    {
        static constexpr F32 NOWHERE = -1.e6f;

        WildfireButton* button = nullptr;
        F32 from = NOWHERE;
        F32 top = NOWHERE;
    };

    struct Account : Line
    {
        std::string credential;     // what it is saved under: the name, "@" and the grid
        std::string name;
        std::string grid;
        LLWString note;             // the grid's name, if it is not the usual one
        bool hasPassword = false;
    };

    // How things are placed on a page of this size, in the interface's units from the top left.
    struct Page
    {
        S32 left, width;            // the column that everything stands in
        S32 top, bottom;            // the part of it that belongs to the accounts
        S32 row, big;               // the height of a name, and of the chosen one
        bool low;                   // there is no room for the logo
    };

    void endTrial();

    void arrange();
    void arrangeTitle();
    S32 arrangeForm(S32 top, bool place);       // both return the height, and place things only if asked to
    S32 arrangeFooter(S32 top, bool place);
    void arrangeFilmButton();
    void put(LLView* view, S32 left, S32 top, S32 width, S32 height);
    void glideTo(Line& line, S32 top);

    // What moves in the picture. Without it there is the still one.
    class Film;

    void drawFilm(const LLRect& page);
    void drawShades();
    void drawHeader();
    void drawAccounts();
    void drawForm();
    void drawFooter();
    F32 seen(F32 top, F32 height) const;    // how much shows of what stands here, near the ends of the accounts' part
    F32 passed(const LLFrameTimer& since, F32 time) const;

    S32 find(const std::string& credential) const;
    void choose(S32 index);
    void chooseAny();
    void anotherAccount(bool asked_for);        // if not, it is for the lack of a saved one
    void savedAccounts();
    void newPassword();
    void nameTyped();
    void nameThePlace();
    void startGliding();
    bool wantsPassword() const;
    bool hasSavedPassword() const;
    void ask(const std::string& message, WildfireField* field);
    void focusOn(LLUICtrl* control);

    FSPanelLogin* mLogin = nullptr;

    // Hidden, but where the login panel keeps the names and which of them is chosen.
    LLComboBox* mNames = nullptr;

    WildfireButton* mChosenName = nullptr;
    WildfireField* mUserEdit = nullptr;
    WildfireField* mPasswordEdit = nullptr;
    WildfireButton* mShowPassword = nullptr;
    WildfireButton* mHidePassword = nullptr;
    WildfireButton* mRememberName = nullptr;
    WildfireButton* mRememberPassword = nullptr;
    WildfireButton* mConnect = nullptr;
    WildfirePick* mPlace = nullptr;
    std::string mPlaceNamed;                // what its shown name was found for
    std::map<std::string, std::string> mFavorites;  // the names of the places that have been in its list
    WildfirePick* mGrid = nullptr;
    WildfirePick* mMode = nullptr;
    WildfireButton* mNewPassword = nullptr;
    WildfireButton* mRemove = nullptr;
    WildfireButton* mBack = nullptr;
    std::vector<WildfireButton*> mLinks;    // along the lower edge, the last of them to the right
    WildfireButton* mFilmButton = nullptr;

    std::vector<Account> mAccounts;
    std::vector<WildfireButton*> mNameButtons;  // kept when there are fewer names than before
    Line mAnotherLine;
    S32 mChosen = -1;
    S32 mLastChosen = 0;
    bool mNew = false;                      // the fields are for an account that is not saved
    bool mAskedForNew = false;              // and it was asked for
    bool mRememberNameOff = false;          // as it was when the account was chosen: nothing new is saved for it either

    Page mPage{};
    LLWString mTitle;
    const LLFontGL* mTitleFont = nullptr;
    F32 mTitleSpacing = 0.f;
    S32 mTitleTop = 0;
    LLWString mMessage;
    S32 mMessageTop = 0;
    LLWString mModeWords;
    LLCoordGL mModeWordsAt;
    S32 mFooterTop = 0;

    F32 mScroll = 0.f;          // how far the accounts have been moved up, where they are going, and the end of them
    F32 mScrollTo = 0.f;
    F32 mScrollMost = 0.f;
    S32 mBlockTop = 0;          // the chosen account's place among them, when it was last brought into view
    S32 mBlockHeight = 0;
    S32 mRoom = 0;
    bool mKeepInView = true;

    WildfirePicture mPicture;
    std::unique_ptr<Film> mFilm;
    WildfirePicture mMark;
    LLFrameTimer mSinceDrawn;
    F32 mStep = 0.f;            // seconds since it was drawn the last time. The viewer's own number for it is 0 until one is in the world
    LLFrameTimer mSinceShown;
    LLFrameTimer mSinceMoved;
    F32 mWords = 0.f;           // how much is seen of what stands on the picture, from 0 to 1
    bool mShown = false;
    bool mTried = false;        // it has been on the screen for a while and the film has gone round, or it was left
    bool mStill = false;        // Windows is set to show no animations
    static bool sRegionWasSlow;
};
