// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_film.h
 * @brief Short films in the interface: the pictures of a film one after the other, none of them skipped, without sound.
 *
 * A thread of its own decodes some pictures ahead with the decoder that is part of Windows. Where there is none, or the
 * file cannot be read, there is no film, and whoever wanted to show it goes on with a still picture.
 */

#pragma once

#include "stdtypes.h"

#include <memory>
#include <string>
#include <vector>

class WildfireFilm
{
public:
    // Where the film goes round: after the picture "last" comes "again". The first of the file is number 0.
    struct Round
    {
        S32 last;
        S32 again;
    };

    // Which parts of the film are seen: 0 is nothing and 255 all of it, in rows from the top. It covers the film's picture,
    // whatever its own size. Without one all is seen.
    struct Mask
    {
        S32 width = 0;
        S32 height = 0;
        std::vector<U8> seen;
    };

    // A picture, or rather the part of it where something is seen: rows from the top, red, green, blue and how much is seen.
    struct Picture
    {
        S32 number = -1;
        std::vector<U8> pixels;
    };

    // That part's place in the film's own picture. It is known when there is a first picture.
    struct Place
    {
        S32 left = 0, top = 0, width = 0, height = 0;
        S32 film_width = 0, film_height = 0;
    };

    // Begins to decode at once.
    WildfireFilm(const std::string& file, Round round, Mask mask = Mask());
    // Does not wait for the thread, which ends when the picture that it is busy with is ready.
    ~WildfireFilm();
    WildfireFilm(const WildfireFilm&) = delete;
    WildfireFilm& operator=(const WildfireFilm&) = delete;

    // Are enough pictures decoded to begin?
    bool isReady() const;
    // It cannot be played. There will be no more pictures.
    bool hasFailed() const;

    // The next picture, or null if it is not decoded yet. It may be used until the next call.
    const Picture* next();
    const Place& place() const;

    // A film is only even if the viewer draws one picture for each refresh of the screen, no more and no less. Whoever
    // draws one says so every time, and what decides about the pace asks: how many refreshes a second there are, or 0 if
    // there is no film on the screen just now. Main thread only.
    static void noteDrawn(F64 refreshes_per_second);
    static F64 pace();

    // Of the screen that this window is on, or for the most part.
    static F64 refreshesPerSecond(void* window);

private:
    struct Work;
    std::shared_ptr<Work> mWork;
};

// When it is time for the next picture. A film has 24 pictures a second and a screen for example 60, so a picture stands
// for two and for three of the screen's refreshes in turn. That has to be counted in refreshes: with the time alone,
// which is never read at quite the same moment, a picture now and then stands for one too many, and it shows.
class WildfireFilmClock
{
public:
    explicit WildfireFilmClock(F64 pictures_per_second = 24.) : mPace(pictures_per_second) {}

    // To be asked once each time the screen is drawn. It is never time for more than one picture: after an interruption
    // the film goes on from where it was.
    bool isTime(F64 now, F64 refreshes_per_second);

private:
    F64 perRefresh(F64 refreshes_per_second) const;

    F64 mPace;
    F64 mPart = -1.;        // how much of the time of the picture that is shown has passed
    F64 mLast = 0.;
    F64 mEach = 1.;         // how many refreshes there have been to a drawing lately
};
