// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_ui_controls.cpp
 * @brief See the header.
 */

#include "llviewerprecompiledheaders.h"
#include "wildfire_ui_controls.h"

#include "wildfire_ui_shapes.h"

#include "llkeyboard.h"
#include "llpopupview.h"
#include "llscrolllistcell.h"
#include "llscrolllistitem.h"
#include "llui.h"
#include "llwindow.h"

static LLDefaultChildRegistry::Register<WildfireButton> register_wildfire_button("wildfire_button");
static LLDefaultChildRegistry::Register<WildfireField> register_wildfire_field("wildfire_field");
static LLDefaultChildRegistry::Register<WildfirePick> register_wildfire_pick("wildfire_pick");

using namespace wildfire_ui;

namespace
{
    constexpr F32 kButtonPad = 34.f;    // beside the words of the glowing button
    constexpr F32 kTick = 17.f;         // the box to tick, and the room before its words
    constexpr F32 kTickGap = 9.f;
    constexpr F32 kSignLeft = 13.f;     // the sign on the film's button, and the room around its words
    constexpr F32 kSign = 13.f;
    constexpr F32 kSignGap = 9.f;
    constexpr F32 kSignRight = 15.f;
    constexpr F32 kPillPad = 20.f;      // beside the words of a quiet button
    constexpr F32 kArrowRoom = 26.f;    // after the words of a choice
    constexpr S32 kFieldSide = 14;      // the box around a choice while it is typed in reaches out this far
    const LLColor4 kMarked = rgb(0x8f5027);     // behind marked text, which is white

    constexpr S32 kListPad = 6;         // between a list and the edge of the box it lies in
    constexpr S32 kListGap = 17;        // from the middle of the words to that box
    constexpr S32 kRowHeight = 30;
    constexpr S32 kRowPad = 12;         // beside the words of a row
    constexpr S32 kBarRoom = 8;         // for the bar beside a long list

    LLRectf grown(const LLRectf& box, F32 by)
    {
        return LLRectf(box.mLeft - by, box.mTop + by, box.mRight + by, box.mBottom - by);
    }

    Shade fire(F32 light, F32 opacity)
    {
        const auto lit = [&](U32 hex)
        {
            const LLColor4 color = rgb(hex);
            return LLColor4(llmin(color.mV[VRED] * light, 1.f), llmin(color.mV[VGREEN] * light, 1.f),
                            llmin(color.mV[VBLUE] * light, 1.f), opacity);
        };
        return Shade(lit(0xffbd7c), lit(0xff8c38), 0.46f, lit(0xea6518));
    }

    // The light that large letters give off, as if they were one bar as high as the small letters are.
    void titleGlow(const LLFontGL* font, F32 x, F32 baseline, F32 width, F32 opacity)
    {
        const F32 high = 0.5f * font->getAscenderHeight();
        glow(LLRectf(x, baseline + high, x + width, baseline), 26.f, rgb(0xff8228, 0.16f * opacity));
    }

    Shade titleShade(F32 opacity)
    {
        Shade along(rgb(0xffffff, opacity), rgb(0xffdfb6, opacity), 0.70f, rgb(0xff9d50, opacity));
        along.begins = 0.34f;
        return along;
    }
}

LLColor4 wildfire_ui::textColor(F32 opacity)  { return rgb(0xf4f6fb, opacity); }
LLColor4 wildfire_ui::quietColor(F32 opacity) { return rgb(0xd3dcee, opacity); }
LLColor4 wildfire_ui::warmColor(F32 opacity)  { return rgb(0xffd2a1, opacity); }

void wildfire_ui::drawTitle(const LLFontGL* font, const LLWString& text, F32 x, F32 baseline, F32 spacing, F32 opacity)
{
    titleGlow(font, x, baseline, textWidth(font, text, spacing), opacity);
    drawText(font, text, x, baseline, spacing, titleShade(opacity));
}

void wildfire_ui::drawTitleNumber(const LLFontGL* font, const LLWString& text, F32 x, F32 baseline, F32 spacing, F32 opacity)
{
    titleGlow(font, x, baseline, countingWidth(font, text, spacing), opacity);
    drawCounting(font, text, x, baseline, spacing, titleShade(opacity));
}

void wildfire_ui::drawKeyboardRing(const LLRect& box, F32 opacity)
{
    const LLRectf around = grown(snapped(box), 6.f);
    roundLine(around, llmin(10.f, 0.5f * around.getHeight()), 2.f, rgb(0xffc49a, opacity));
}

bool wildfire_ui::cameWithTheTabKey()
{
    return gKeyboard && gKeyboard->getKeyDown(KEY_TAB);
}

//---------------------------------------------------------------------------
// WildfireButton
//---------------------------------------------------------------------------
WildfireButton::Params::Params()
:   look("look", "words")
{
}

WildfireButton::WildfireButton(const Params& p)
:   LLButton(p),
    mWords(LLFontGL::getFontSansSerif()),
    mSpacing(0.f),
    mColor(quietColor()),
    mHoverColor(warmColor()),
    mRing(false),
    mLook(p.look() == "fire" ? FIRE : p.look() == "title" ? TITLE : p.look() == "check" ? CHECK : p.look() == "film" ? FILM :
          p.look() == "pill" ? PILL : WORDS)
{
    mHoverHandCursor = true;
    if (mLook == CHECK)
    {
        setCommitOnReturn(false);   // the Enter key is for the screen's own button, as with the viewer's other boxes to tick
    }
}

void WildfireButton::setWords(const LLFontGL* font, F32 spacing)
{
    mWords = font;
    mSpacing = spacing;
}

void WildfireButton::setColors(const LLColor4& color, const LLColor4& hover)
{
    mColor = color;
    mHoverColor = hover;
}

S32 WildfireButton::wantedWidth() const
{
    const F32 words = textWidth(mWords, getCurrentLabel().getWString(), mSpacing);
    return llceil(words + (mLook == FIRE ? 2.f * kButtonPad : mLook == CHECK ? kTick + kTickGap :
                           mLook == FILM ? kSignLeft + kSign + kSignGap + kSignRight : mLook == PILL ? 2.f * kPillPad : 0.f));
}

bool WildfireButton::isDown() const
{
    if (gKeyboard && hasFocus() && gKeyboard->getKeyDown(' ')) return true;
    if (gFocusMgr.getMouseCapture() != this) return false;

    S32 x = 0, y = 0;
    LLUI::getInstance()->getMousePositionLocal(this, &x, &y);
    return pointInView(x, y);
}

void WildfireButton::draw()
{
    const F32 opacity = getDrawContext().mAlpha * (isInEnabledChain() ? 1.f : 0.45f);
    if (mLook == FIRE)
    {
        drawFire(opacity);
    }
    else if (mLook == CHECK)
    {
        drawCheck(opacity);
    }
    else if (mLook == FILM)
    {
        drawFilm(opacity);
    }
    else if (mLook == PILL)
    {
        drawPill(opacity);
    }
    else
    {
        const LLWString words = fitted(mWords, getCurrentLabel().getWString(), mSpacing, (F32)getRect().getWidth() + 1.f);
        const F32 baseline = baselineFor(mWords, 0.5f * (F32)getRect().getHeight());
        if (mLook == TITLE)
        {
            drawTitle(mWords, words, 0.f, baseline, mSpacing, opacity);
        }
        else
        {
            drawText(mWords, words, 0.f, baseline, mSpacing, (isOver() ? mHoverColor : mColor) % opacity);
        }
    }

    if (mRing && hasFocus() && (mLook == FIRE || mLook == FILM || mLook == PILL))
    {
        const LLRectf around = grown(snapped(getLocalRect()), 6.f);
        roundLine(around, 0.5f * around.getHeight(), 2.f, rgb(0xffc49a, opacity));
    }
    else if (mRing && hasFocus())
    {
        // Around the letters. The line they stand in may be a lot higher.
        const S32 middle = getRect().getHeight() / 2, half = llceil(0.42f * (F32)mWords->getLineHeight());
        drawKeyboardRing(LLRect(0, middle + half, getRect().getWidth(), middle - half), opacity);
    }
}

void WildfireButton::drawFire(F32 opacity) const
{
    const LLRectf box = snapped(getLocalRect());
    const F32 radius = 0.5f * box.getHeight();
    const bool over = isOver(), down = isDown();

    const F32 spread = over ? 2.f : -4.f, fall = 8.f;
    LLRectf light = grown(box, spread);
    light.mTop -= fall;
    light.mBottom -= fall;
    glow(light, over ? 62.f : 46.f, rgb(0xff761c, (over ? 0.95f : 0.85f) * opacity));

    roundLine(grown(box, 1.f), radius + 1.f, 1.f, over ? rgb(0xffbe7d, 0.6f * opacity) : rgb(0xffaa5f, 0.35f * opacity));
    roundBox(box, radius, fire(down ? 0.92f : over ? 1.08f : 1.f, opacity));
    topLight(box, radius, 1.f, rgb(0xfff0d7, (over ? 0.85f : 0.75f) * opacity));

    const LLWString& words = getCurrentLabel().getWString();
    const F32 width = textWidth(mWords, words, mSpacing);
    drawText(mWords, words, 0.5f * ((F32)getRect().getWidth() - width), baselineFor(mWords, 0.5f * (F32)getRect().getHeight()),
             mSpacing, rgb(0x210f02, opacity));
}

void WildfireButton::drawFilm(F32 opacity) const
{
    const LLRectf box = snapped(getLocalRect());
    const F32 radius = 0.5f * box.getHeight(), middle = 0.5f * (F32)getRect().getHeight();
    const LLColor4 warm = rgb(0xffb473, opacity);
    roundBox(box, radius, rgb(0x080d1b, 0.7f * opacity));
    roundLine(box, radius, 1.f, isOver() ? warm : rgb(0xd6e2ff, 0.3f * opacity));

    if (getToggleState())
    {
        for (F32 left : { kSignLeft + 2.f, kSignLeft + 8.f })
        {
            roundBox(snapped(LLRectf(left, middle + 5.f, left + 3.f, middle - 5.f)), 0.f, warm);
        }
    }
    else
    {
        const F32 left = kSignLeft + 3.5f, right = kSignLeft + 10.5f;
        solid({ LLVector2(left, middle + 4.f), LLVector2(left, middle - 4.f), LLVector2(right, middle) }, 1.f, warm);
    }
    const F32 left = kSignLeft + kSign + kSignGap, room = (F32)getRect().getWidth() - left - kSignRight + 1.f;
    drawText(mWords, fitted(mWords, getCurrentLabel().getWString(), mSpacing, room), left, baselineFor(mWords, middle), mSpacing, textColor(opacity));
}

void WildfireButton::drawPill(F32 opacity) const
{
    const LLRectf box = snapped(getLocalRect());
    const F32 radius = 0.5f * box.getHeight(), room = (F32)getRect().getWidth() - 2.f * kPillPad + 1.f;
    if (isDown()) roundBox(box, radius, rgb(0xffffff, 0.1f * opacity));
    roundLine(box, radius, 1.f, isOver() || getToggleState() ? rgb(0xffb473, opacity) : rgb(0xffffff, 0.34f * opacity));

    const LLWString words = fitted(mWords, getCurrentLabel().getWString(), mSpacing, room);
    drawText(mWords, words, 0.5f * ((F32)getRect().getWidth() - textWidth(mWords, words, mSpacing)),
             baselineFor(mWords, 0.5f * (F32)getRect().getHeight()), mSpacing, textColor(opacity));
}

void WildfireButton::drawCheck(F32 opacity) const
{
    const F32 middle = 0.5f * (F32)getRect().getHeight();
    const LLRectf box = snapped(LLRectf(0.f, middle + 0.5f * kTick, kTick, middle - 0.5f * kTick));
    const bool over = isOver();
    if (getToggleState())
    {
        roundBox(box, 3.f, over ? rgb(0xffa257, opacity) : rgb(0xff8c38, opacity));
        const auto at = [&](F32 x, F32 y) { return LLVector2(box.mLeft + x, box.mBottom + y); };
        strokes({ at(4.1f, 8.6f), at(7.2f, 5.3f), at(12.9f, 11.9f) }, 2.f, rgb(0x210f02, opacity));
    }
    else
    {
        roundBox(box, 3.f, rgb(0x080d1b, 0.72f * opacity));
        roundLine(box, 3.f, 1.f, over ? warmColor(opacity) : rgb(0xd6e2ff, 0.55f * opacity));
    }
    drawText(mWords, getCurrentLabel().getWString(), kTick + kTickGap, baselineFor(mWords, middle), mSpacing,
             (over ? mHoverColor : mColor) % opacity);
}

void WildfireButton::onFocusReceived()
{
    mRing = cameWithTheTabKey();
    LLButton::onFocusReceived();
}

void WildfireButton::onFocusLost()
{
    mRing = false;
    LLButton::onFocusLost();
}

bool WildfireButton::handleMouseDown(S32 x, S32 y, MASK mask)
{
    mRing = false;
    return LLButton::handleMouseDown(x, y, mask);
}

//---------------------------------------------------------------------------
// WildfireField
//---------------------------------------------------------------------------
WildfireField::Params::Params()
{
}

WildfireField::WildfireField(const Params& p)
:   LLLineEditor(p),
    mRing(false)
{
    setBgImage(nullptr);
    setBgImageFocused(nullptr);
    setFgColor(textColor());
    setTentativeFgColor(rgb(0xaab6cd));
    setCursorColor(textColor());
    mHighlightColor = kMarked;
    mHighlightTextColor = LLColor4::white;
}

void WildfireField::draw()
{
    const F32 opacity = getDrawContext().mAlpha;
    const LLRectf box = snapped(getLocalRect());
    roundBox(box, 12.f, rgb(0x080d1b, 0.72f * opacity));
    roundLine(box, 12.f, 1.f, hasFocus() ? rgb(0xffb473, opacity) : rgb(0xd6e2ff, 0.34f * opacity));
    if (mRing && hasFocus())
    {
        drawKeyboardRing(getLocalRect(), opacity);
    }

    // The cursor and marked text are as high as the line of text, not as the box around it.
    mBorderThickness = llmax(0, (getRect().getHeight() - getFont()->getLineHeight() - 4) / 2);
    LLLineEditor::draw();
}

void WildfireField::onFocusReceived()
{
    mRing = cameWithTheTabKey();
    LLLineEditor::onFocusReceived();
}

void WildfireField::onFocusLost()
{
    mRing = false;
    LLLineEditor::onFocusLost();
}

//---------------------------------------------------------------------------
// WildfirePick
//---------------------------------------------------------------------------
WildfirePick::Params::Params()
{
    combo_editor.highlight_color = kMarked;
    combo_editor.highlight_text_color = LLColor4::white;
    combo_editor.show_label_focused = true;
}

WildfirePick::WildfirePick(const Params& p)
:   LLComboBox(p),
    mWords(LLFontGL::getFontSansSerif()),
    mListWords(LLFontGL::getFontSansSerif()),
    mChoiceBefore(-1),
    mShownChoice(-1),
    mTyping(false),
    mOver(false),
    mRing(false)
{
    if (mTextEntry)
    {
        mTextEntry->setBgImage(nullptr);
        mTextEntry->setBgImageFocused(nullptr);
        mTextEntry->setFgColor(textColor());
        mTextEntry->setTentativeFgColor(rgb(0xaab6cd));
        mTextEntry->setCursorColor(textColor());
        mTextEntry->setTextPadding(0, 0);
    }
}

void WildfirePick::setWords(const LLFontGL* font, const LLFontGL* list_font)
{
    mWords = font;
    mListWords = list_font;
    if (mTextEntry)
    {
        mTextEntry->setFont(font);
    }
}

std::string WildfirePick::words() const
{
    return mTextEntry ? mTextEntry->getText() : getSelectedItemLabel();
}

std::string WildfirePick::shown() const
{
    return mShown.empty() ? words() : mShown;
}

bool WildfirePick::isTyping() const
{
    return mTyping && mTextEntry && hasFocus();
}

S32 WildfirePick::wantedWidth(S32 most) const
{
    if (isTyping()) return most;
    return llmin(most, llceil(textWidth(mWords, utf8str_to_wstring(shown())) + kArrowRoom));
}

void WildfirePick::draw()
{
    // While its list is open all of it is drawn on top of everything else, and not where it belongs too.
    const bool open = mList->getVisible();
    if (open && !LLPopupView::isDrawing()) return;

    const F32 opacity = getDrawContext().mAlpha * (isInEnabledChain() ? 1.f : 0.45f);
    const S32 width = getRect().getWidth(), height = getRect().getHeight();
    const LLRectf list = snapped(LLRect(mList->getRect()).stretch(kListPad));
    if (open)
    {
        // Under the words, which it reaches when the list opens upwards.
        LLRectf shadow = list;
        shadow.mTop -= 10.f;
        shadow.mBottom -= 10.f;
        glow(shadow, 34.f, LLColor4(0.f, 0.f, 0.f, 0.55f * opacity));
    }

    const F32 middle = 0.5f * (F32)height;
    if (isTyping())
    {
        const LLRectf box = snapped(LLRect(-kFieldSide, height / 2 + 21, width + 4, height / 2 - 21));
        roundBox(box, 12.f, rgb(0x080d1b, 0.85f * opacity));
        roundLine(box, 12.f, 1.f, rgb(0xffb473, opacity));
        const S32 half = llmin(height / 2, mTextEntry->getFont()->getLineHeight() / 2 + 3);
        mTextEntry->setShape(LLRect(0, height / 2 + half, width - (S32)kArrowRoom + 4, height / 2 - half));
        drawChild(mTextEntry);
    }
    else
    {
        const LLWString line = fitted(mWords, utf8str_to_wstring(shown()), 0.f, (F32)width - kArrowRoom + 1.f);
        drawText(mWords, line, 0.f, baselineFor(mWords, middle), 0.f, (mOver || open ? warmColor(opacity) : textColor(opacity)));
        if (mRing && hasFocus())
        {
            drawKeyboardRing(LLRect(0, height / 2 + 14, width, height / 2 - 14), opacity);
        }
    }
    const F32 left = (F32)width - 16.f, low = middle - 7.f;
    strokes({ LLVector2(left + 2.1f, low + 9.1f), LLVector2(left + 7.f, low + 4.2f), LLVector2(left + 11.9f, low + 9.1f) },
            2.1f, rgb(0xffc48f, opacity));

    if (open)
    {
        drawList(list, opacity);
    }
}

void WildfirePick::showList()
{
    if (!mList->getVisible())
    {
        mChoiceBefore = getCurrentIndex();
        mWordsBefore = words();
        mShownChoice = -1;
    }
    mList->setLineHeight(kRowHeight);
    LLComboBox::showList();

    // As wide as its rows are in these letters, with the letters in line with those of the closed box.
    const S32 count = mList->getItemCount(), border = mList->getRequiredRect().getHeight() - count * kRowHeight;
    F32 widest = 0.f;
    for (const LLScrollListItem* item : mList->getAllData())
    {
        widest = llmax(widest, textWidth(mListWords, utf8str_to_wstring(item->getColumn(0)->getValue().asString())));
    }
    const S32 width = llclamp(llceil(widest) + 2 * kRowPad + kBarRoom, getRect().getWidth() + kRowPad, 460);

    LLRect screen;
    const LLView* root = getRootView();
    root->localRectToOtherView(root->getLocalRect(), &screen, this);
    screen.stretch(-kListPad - 4);

    const S32 middle = getRect().getHeight() / 2, away = kListGap + kListPad;
    const bool below = mList->getRect().mTop <= middle;
    const S32 room = below ? middle - away - screen.mBottom : screen.mTop - middle - away;
    const S32 height = llmin(count, llmax(1, (room - border) / kRowHeight)) * kRowHeight + border;
    LLRect box;
    box.setLeftTopAndSize(-kRowPad, below ? middle - away : middle + away + height, width, height);
    mList->setShape(box);
    mList->translateIntoRect(screen);
}

void WildfirePick::drawList(const LLRectf& box, F32 opacity)
{
    const LLRect& list = mList->getRect();
    roundBox(box, 14.f, rgb(0x0e1526, 0.98f * opacity));
    roundLine(box, 14.f, 1.f, rgb(0xd6e2ff, 0.22f * opacity));

    // The list itself is never drawn. It knows which rows there are, and where the mouse and the keyboard are among them.
    mList->setLineHeight(kRowHeight);
    const S32 choice = mList->getFirstSelectedIndex();
    if (choice != mShownChoice)
    {
        // The keyboard moved. The wheel may go anywhere.
        mShownChoice = choice;
        mList->scrollToShowSelected();
    }
    const std::vector<LLScrollListItem*> rows = mList->getAllData();
    LLRect area = mList->getItemListRect();
    const S32 first = mList->getScrollPos(), shown = area.getHeight() / kRowHeight, count = (S32)rows.size();
    area.translate(list.mLeft, list.mBottom);
    if (count > shown)
    {
        area.mRight = list.mRight - kBarRoom;
        const F32 height = (F32)area.getHeight(), top = (F32)area.mTop - height * (F32)first / (F32)count;
        roundBox(LLRectf((F32)list.mRight - 5.f, top, (F32)list.mRight - 1.f, top - height * (F32)shown / (F32)count), 2.f, rgb(0xd6e2ff, 0.34f * opacity));
    }
    for (S32 i = first; i < llmin(count, first + shown); ++i)
    {
        const LLRect row(area.mLeft, area.mTop - (i - first) * kRowHeight, area.mRight, area.mTop - (i - first + 1) * kRowHeight);
        const F32 middle = 0.5f * (F32)(row.mTop + row.mBottom);
        const LLScrollListCell* cell = rows[i]->getColumn(0);
        if (!cell->isText())
        {
            const LLRectf line = snapped(LLRectf((F32)(row.mLeft + kRowPad), middle, (F32)(row.mRight - kRowPad), middle - 1.f));
            fadeAcross(line, rgb(0xd6e2ff, 0.18f * opacity), rgb(0xd6e2ff, 0.18f * opacity));
            continue;
        }
        const bool over = i == mList->getHighlightedItemInx(), chosen = choice >= 0 ? rows[i]->getSelected() : cell->getValue().asString() == mShown;
        if (over || chosen)
        {
            roundBox(snapped(row), 8.f, chosen ? rgb(0xff8c38, (over ? 0.34f : 0.26f) * opacity) : rgb(0xd6e2ff, 0.12f * opacity));
        }
        const LLWString words = fitted(mListWords, utf8str_to_wstring(cell->getValue().asString()), 0.f, (F32)(row.getWidth() - 2 * kRowPad + 1));
        drawText(mListWords, words, (F32)(row.mLeft + kRowPad), baselineFor(mListWords, middle), 0.f, textColor(opacity));
    }
}

void WildfirePick::startTyping()
{
    // What was typed the last time can be changed, a choice from the list is begun anew.
    const std::string typed = mChoiceBefore < 0 ? mWordsBefore : std::string();
    clear();
    mTyping = true;
    mTextEntry->setText(typed);
    mTextEntry->setFocus(true);
    mTextEntry->selectAll();
}

void WildfirePick::onCommit()
{
    const LLScrollListItem* item = mList->getFirstSelected();
    if (mTextEntry && item && item->getValue().asString().empty())
    {
        startTyping();
        return;
    }
    mTyping = false;
    LLComboBox::onCommit();
}

void WildfirePick::onTextEntry(LLLineEditor* line_editor)
{
    if (line_editor->getText() != getSelectedItemLabel())
    {
        if (!mTyping)
        {
            mChoiceBefore = getCurrentIndex();
            mWordsBefore = getSelectedItemLabel();
        }
        mTyping = true;
    }
    LLComboBox::onTextEntry(line_editor);
}

void WildfirePick::onFocusReceived()
{
    mRing = cameWithTheTabKey();
    LLComboBox::onFocusReceived();
}

void WildfirePick::onFocusLost()
{
    if (mTyping && mTextEntry && mTextEntry->getText().empty())
    {
        // Nothing was typed. What was chosen before still stands.
        if (!setCurrentByIndex(mChoiceBefore))
        {
            mTextEntry->setText(mWordsBefore);
        }
        setControlValue(getValue());
    }
    mTyping = false;
    mRing = false;
    LLComboBox::onFocusLost();
}

bool WildfirePick::handleMouseDown(S32 x, S32 y, MASK mask)
{
    mRing = false;
    if ((mList->getVisible() && mList->getRect().pointInRect(x, y)) || (isTyping() && mTextEntry->getRect().pointInRect(x, y)))
    {
        return LLComboBox::handleMouseDown(x, y, mask);
    }
    onButtonMouseDown();
    return true;
}

bool WildfirePick::handleDoubleClick(S32 x, S32 y, MASK mask)
{
    if ((mList->getVisible() && mList->getRect().pointInRect(x, y)) || (isTyping() && mTextEntry->getRect().pointInRect(x, y)))
    {
        return LLComboBox::handleDoubleClick(x, y, mask);
    }
    return handleMouseDown(x, y, mask);
}

bool WildfirePick::handleRightMouseDown(S32 x, S32 y, MASK mask)
{
    return isTyping() ? LLComboBox::handleRightMouseDown(x, y, mask) : true;
}

bool WildfirePick::handleHover(S32 x, S32 y, MASK mask)
{
    mOver = getLocalRect().pointInRect(x, y);
    if (mList->getVisible() || isTyping())
    {
        return LLComboBox::handleHover(x, y, mask);
    }
    getWindow()->setCursor(UI_CURSOR_HAND);
    return true;
}

void WildfirePick::onMouseLeave(S32 x, S32 y, MASK mask)
{
    mOver = false;
    LLComboBox::onMouseLeave(x, y, mask);
}

bool WildfirePick::handleScrollWheel(S32 x, S32 y, S32 clicks)
{
    // Only the open list turns with the wheel. A closed box would change its choice while the page around it is scrolled.
    return mList->getVisible() && LLComboBox::handleScrollWheel(x, y, clicks);
}
