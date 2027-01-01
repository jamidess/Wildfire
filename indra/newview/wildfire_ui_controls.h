// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_ui_controls.h
 * @brief The new interface's own buttons, text fields and choices.
 *
 * They are the viewer's usual ones underneath: they take the same attributes in XUI, keep their settings and answer to the
 * keyboard in the same way. Only what is seen is drawn here, from numbers instead of from pictures.
 */

#pragma once

#include "llbutton.h"
#include "llcombobox.h"
#include "lllineeditor.h"

namespace wildfire_ui
{
    // The colours that several of the controls and the views around them share.
    LLColor4 textColor(F32 opacity = 1.f);
    LLColor4 quietColor(F32 opacity = 1.f);
    LLColor4 warmColor(F32 opacity = 1.f);

    // The one large line of a screen, white that turns into fire.
    void drawTitle(const LLFontGL* font, const LLWString& text, F32 x, F32 baseline, F32 spacing, F32 opacity);
    // And a large number that changes.
    void drawTitleNumber(const LLFontGL* font, const LLWString& text, F32 x, F32 baseline, F32 spacing, F32 opacity);

    // The line around what the keyboard would act on. It is shown to those who move with the Tab key only.
    void drawKeyboardRing(const LLRect& box, F32 opacity);
    bool cameWithTheTabKey();
}

// <wildfire_button look="fire"> is the one glowing button of a screen, "title" its large line, "words" some words to click,
// "check" a box to tick with its words after it, "film" what a film is stopped with, or started if it is not toggled on, and
// "pill" a quiet one with a line around it, which is warm if it is toggled on.
class WildfireButton : public LLButton
{
public:
    struct Params : public LLInitParam::Block<Params, LLButton::Params>
    {
        Optional<std::string> look;
        Params();
    };

    void setWords(const LLFontGL* font, F32 spacing = 0.f);
    void setColors(const LLColor4& color, const LLColor4& hover);
    // The width that shows all of it.
    S32 wantedWidth() const;
    // For those who came here with other keys than Tab.
    void showKeyboardRing() { mRing = true; }

    void draw() override;
    void onFocusReceived() override;
    void onFocusLost() override;
    bool handleMouseDown(S32 x, S32 y, MASK mask) override;

protected:
    friend class LLUICtrlFactory;
    WildfireButton(const Params& p);

    bool isOver() const { return mNeedsHighlight && isInEnabledChain(); }
    bool isDown() const;

    const LLFontGL* mWords;
    F32 mSpacing;
    LLColor4 mColor;
    LLColor4 mHoverColor;
    bool mRing;     // the keyboard brought us here

private:
    enum ELook { WORDS, TITLE, FIRE, CHECK, FILM, PILL };

    void drawFire(F32 opacity) const;
    void drawCheck(F32 opacity) const;
    void drawFilm(F32 opacity) const;
    void drawPill(F32 opacity) const;

    ELook mLook;
};

// A text field in a round box of its own.
class WildfireField : public LLLineEditor
{
public:
    struct Params : public LLInitParam::Block<Params, LLLineEditor::Params>
    {
        Params();
    };

    void draw() override;
    void onFocusReceived() override;
    void onFocusLost() override;

protected:
    friend class LLUICtrlFactory;
    WildfireField(const Params& p);

    bool mRing;
};

// A choice that is shown as its own words with a small arrow after them. A click opens the list. Where the box allows typing,
// the entry without a value ("<Type region name>") turns the words into a field, and so does typing when the keyboard is here.
class WildfirePick : public LLComboBox
{
public:
    struct Params : public LLInitParam::Block<Params, LLComboBox::Params>
    {
        Params();
    };

    void setWords(const LLFontGL* font, const LLFontGL* list_font);
    // What to show in place of the box's own text, which may be something that only the viewer reads. Empty for that text.
    void setShown(const std::string& words) { mShown = words; }
    // The width that shows all of it, or "most" if that is less.
    S32 wantedWidth(S32 most) const;
    bool isTyping() const;

    void draw() override;
    void onCommit() override;
    void onFocusReceived() override;
    void onFocusLost() override;
    void onTextEntry(LLLineEditor* line_editor) override;
    void showList() override;

    bool handleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleDoubleClick(S32 x, S32 y, MASK mask) override;
    bool handleRightMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleHover(S32 x, S32 y, MASK mask) override;
    bool handleScrollWheel(S32 x, S32 y, S32 clicks) override;
    void onMouseLeave(S32 x, S32 y, MASK mask) override;

protected:
    friend class LLUICtrlFactory;
    WildfirePick(const Params& p);

private:
    std::string words() const;
    std::string shown() const;
    void startTyping();
    void drawList(const LLRectf& box, F32 opacity);

    const LLFontGL* mWords;
    const LLFontGL* mListWords;
    std::string mShown;
    std::string mWordsBefore;   // what was chosen when the list was opened
    S32 mChoiceBefore;
    S32 mShownChoice;           // the row that the list was last turned to
    bool mTyping;
    bool mOver;
    bool mRing;
};
