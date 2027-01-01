// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_film.cpp
 * @brief See the header.
 */

#include "llviewerprecompiledheaders.h"
#include "wildfire_film.h"

#include "llerror.h"
#include "llstring.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <emmintrin.h>
#include <exception>
#include <mutex>
#include <thread>

#include "llwin32headers.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#pragma comment(lib, "mfuuid.lib") // only names of formats, no code

using Microsoft::WRL::ComPtr;

namespace
{
    // The part of Windows that reads films. It is missing in the editions without media, so it is looked for and not linked.
    class MediaFoundation
    {
    public:
        MediaFoundation()
        {
            const HMODULE platform = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            const HMODULE reader = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            find(platform, "MFStartup", mStart);
            find(platform, "MFShutdown", mEnd);
            find(platform, "MFCreateFile", mOpenFile);
            find(platform, "MFCreateMediaType", mCreateType);
            find(reader, "MFCreateSourceReaderFromByteStream", mCreateReader);
            mUsesCom = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
            mStarted = mStart && mEnd && mOpenFile && mCreateType && mCreateReader && SUCCEEDED(mStart(MF_VERSION, MFSTARTUP_LITE));
        }

        ~MediaFoundation()
        {
            if (mStarted) mEnd();
            if (mUsesCom) CoUninitialize();
        }

        // Opens the picture part of a film. The pictures come as they are stored: brightness and colour apart.
        ComPtr<IMFSourceReader> open(const std::string& file) const
        {
            constexpr DWORD all = (DWORD)MF_SOURCE_READER_ALL_STREAMS, pictures = (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM;
            ComPtr<IMFByteStream> bytes;
            ComPtr<IMFSourceReader> reader;
            ComPtr<IMFMediaType> type;
            if (mStarted &&
                SUCCEEDED(mOpenFile(MF_ACCESSMODE_READ, MF_OPENMODE_FAIL_IF_NOT_EXIST, MF_FILEFLAGS_NONE, ll_convert<std::wstring>(file).c_str(), &bytes)) &&
                SUCCEEDED(mCreateReader(bytes.Get(), nullptr, &reader)) &&
                SUCCEEDED(reader->SetStreamSelection(all, FALSE)) &&
                SUCCEEDED(reader->SetStreamSelection(pictures, TRUE)) &&
                SUCCEEDED(mCreateType(&type)) &&
                SUCCEEDED(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video)) &&
                SUCCEEDED(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12)) &&
                SUCCEEDED(reader->SetCurrentMediaType(pictures, nullptr, type.Get())))
            {
                return reader;
            }
            return nullptr;
        }

    private:
        template <class F> static void find(HMODULE library, const char* name, F*& function)
        {
            function = library ? reinterpret_cast<F*>(GetProcAddress(library, name)) : nullptr;
        }

        decltype(&MFStartup) mStart;
        decltype(&MFShutdown) mEnd;
        decltype(&MFCreateFile) mOpenFile;
        decltype(&MFCreateMediaType) mCreateType;
        decltype(&MFCreateSourceReaderFromByteStream) mCreateReader;
        bool mUsesCom = false;
        bool mStarted = false;
    };

    // The mask at the size of the film's own picture.
    std::vector<U8> enlarged(const WildfireFilm::Mask& mask, S32 width, S32 height)
    {
        std::vector<U8> seen((size_t)width * height, 255);
        if (mask.width < 1 || mask.height < 1 || mask.seen.size() < (size_t)mask.width * mask.height) return seen;

        const auto place = [](S32 i, S32 size, S32 of, S32& first, S32& second, F32& part)
        {
            const F32 at = std::clamp(((F32)i + 0.5f) * (F32)of / (F32)size - 0.5f, 0.f, (F32)(of - 1));
            first = (S32)at;
            second = std::min(first + 1, of - 1);
            part = at - (F32)first;
        };
        for (S32 y = 0; y < height; ++y)
        {
            S32 upper, lower;
            F32 down;
            place(y, height, mask.height, upper, lower, down);
            for (S32 x = 0; x < width; ++x)
            {
                S32 left, right;
                F32 along;
                place(x, width, mask.width, left, right, along);
                const auto at = [&mask](S32 column, S32 row) { return (F32)mask.seen[(size_t)row * mask.width + column]; };
                const F32 top = at(left, upper) + (at(right, upper) - at(left, upper)) * along;
                const F32 bottom = at(left, lower) + (at(right, lower) - at(left, lower)) * along;
                seen[(size_t)y * width + x] = (U8)(top + (bottom - top) * down + 0.5f);
            }
        }
        return seen;
    }

    // The smallest part of the picture outside which nothing is seen, a little larger so that its edges can be drawn
    // softly. Its columns come in eights, as many as are worked out at a time.
    WildfireFilm::Place partSeen(const std::vector<U8>& seen, S32 width, S32 height)
    {
        S32 left = width, right = 0, top = height, bottom = 0;
        for (S32 y = 0; y < height; ++y)
        {
            for (S32 x = 0; x < width; ++x)
            {
                if (!seen[(size_t)y * width + x]) continue;
                left = std::min(left, x);
                right = std::max(right, x + 1);
                top = std::min(top, y);
                bottom = y + 1;
            }
        }
        WildfireFilm::Place place;
        place.film_width = width;
        place.film_height = height;
        if (left >= right) return place;

        place.left = std::max(0, left - 2) & ~7;
        place.top = std::max(0, top - 2);
        place.width = std::min((right + 2 + 7) & ~7, width & ~7) - place.left;
        place.height = std::min(bottom + 2, height) - place.top;
        return place;
    }

    // A picture as it is stored, in the colours of films in HD (ITU-R BT.709, black at 16 and white at 235), to the
    // screen's red, green and blue. The colour has half the picture's width and height: its samples lie on every other
    // column and between two rows, and what is between them is mixed from the nearest, or edges would show steps.
    void toScreen(const U8* stored, S32 stride, S32 stored_height, const WildfireFilm::Place& place, const std::vector<U8>& seen, U8* pixels)
    {
        const U8* colours = stored + (size_t)stride * stored_height;
        const S32 colour_rows = place.film_height / 2, colour_columns = place.film_width / 2;
        const S32 first = place.left / 2, count = place.width / 2;
        std::vector<S16> mixed((size_t)(count + 1) * 2);    // the two parts of the colour side by side, times four

        const __m128i zero = _mm_setzero_si128();
        const __m128i black = _mm_set1_epi16(16), grey = _mm_set1_epi16(128 * 8), one = _mm_set1_epi16(1);
        const auto pair = [](S16 a, S16 b) { return _mm_set1_epi32((S32)((U32)(U16)a | ((U32)(U16)b << 16))); };
        const __m128i to_light = pair(9539, 4096);          // times 8192, and a half
        const __m128i to_red = pair(0, 1836), to_green = pair(-218, -546), to_blue = pair(2163, 0);     // times 1024

        for (S32 row = 0; row < place.height; ++row)
        {
            const S32 y = place.top + row;
            const U8* near_row = colours + (size_t)stride * (y / 2);
            const U8* far_row = colours + (size_t)stride * std::clamp(y / 2 + (y % 2 ? 1 : -1), 0, colour_rows - 1);
            for (S32 i = 0; i <= count; ++i)
            {
                const S32 at = std::min(first + i, colour_columns - 1) * 2;
                mixed[(size_t)i * 2] = (S16)(near_row[at] * 3 + far_row[at]);
                mixed[(size_t)i * 2 + 1] = (S16)(near_row[at + 1] * 3 + far_row[at + 1]);
            }

            const U8* light = stored + (size_t)stride * y + place.left;
            const U8* seen_here = seen.data() + (size_t)y * place.film_width + place.left;
            U8* out = pixels + (size_t)row * place.width * 4;
            for (S32 x = 0; x < place.width; x += 8)
            {
                const __m128i here = _mm_loadu_si128((const __m128i*)&mixed[x]);
                const __m128i next = _mm_loadu_si128((const __m128i*)&mixed[(size_t)x + 2]);
                const __m128i even = _mm_add_epi16(here, here), odd = _mm_add_epi16(here, next);
                const __m128i colour[2] = { _mm_sub_epi16(_mm_unpacklo_epi32(even, odd), grey), _mm_sub_epi16(_mm_unpackhi_epi32(even, odd), grey) };
                const __m128i bright = _mm_sub_epi16(_mm_unpacklo_epi8(_mm_loadl_epi64((const __m128i*)(light + x)), zero), black);
                const __m128i lit[2] = { _mm_madd_epi16(_mm_unpacklo_epi16(bright, one), to_light), _mm_madd_epi16(_mm_unpackhi_epi16(bright, one), to_light) };
                const auto mix = [&colour, &lit](const __m128i& with)
                {
                    const __m128i low = _mm_srai_epi32(_mm_add_epi32(lit[0], _mm_madd_epi16(colour[0], with)), 13);
                    const __m128i high = _mm_srai_epi32(_mm_add_epi32(lit[1], _mm_madd_epi16(colour[1], with)), 13);
                    const __m128i words = _mm_packs_epi32(low, high);
                    return _mm_packus_epi16(words, words);
                };
                const __m128i red_green = _mm_unpacklo_epi8(mix(to_red), mix(to_green));
                const __m128i blue_seen = _mm_unpacklo_epi8(mix(to_blue), _mm_loadl_epi64((const __m128i*)(seen_here + x)));
                _mm_storeu_si128((__m128i*)(out + (size_t)x * 4), _mm_unpacklo_epi16(red_green, blue_seen));
                _mm_storeu_si128((__m128i*)(out + (size_t)x * 4 + 16), _mm_unpackhi_epi16(red_green, blue_seen));
            }
        }
    }
}

// All that the thread works with. It lives as long as either of the two needs it.
struct WildfireFilm::Work
{
    static constexpr S32 AHEAD = 8;     // pictures, a third of a second

    void run();
    bool play();                        // false if there is something wrong
    Picture* roomForOne();              // null if the film is to stop
    void add();

    std::string file;
    Round round;
    Mask mask;
    Place place;
    std::array<Picture, AHEAD> pictures;
    std::mutex lock;
    std::condition_variable room;
    U64 made = 0;                       // how many have been decoded, taken and given back, all in all
    U64 taken = 0;
    U64 given_back = 0;
    bool stop = false;
    std::atomic<bool> failed{false};
};

static F64 sPace = 0.;
static std::chrono::steady_clock::time_point sDrawn;

WildfireFilm::WildfireFilm(const std::string& file, Round round, Mask mask)
:   mWork(std::make_shared<Work>())
{
    mWork->file = file;
    mWork->round = round;
    mWork->mask = std::move(mask);
    std::thread([work = mWork] { work->run(); }).detach();
}

WildfireFilm::~WildfireFilm()
{
    {
        const std::lock_guard<std::mutex> guard(mWork->lock);
        mWork->stop = true;
    }
    mWork->room.notify_one();
    sPace = 0.;
}

bool WildfireFilm::isReady() const
{
    const std::lock_guard<std::mutex> guard(mWork->lock);
    return mWork->made >= Work::AHEAD / 2;
}

bool WildfireFilm::hasFailed() const
{
    return mWork->failed;
}

const WildfireFilm::Place& WildfireFilm::place() const
{
    return mWork->place;
}

const WildfireFilm::Picture* WildfireFilm::next()
{
    const Picture* picture = nullptr;
    {
        const std::lock_guard<std::mutex> guard(mWork->lock);
        mWork->given_back = mWork->taken;
        if (mWork->made > mWork->taken) picture = &mWork->pictures[mWork->taken++ % Work::AHEAD];
    }
    mWork->room.notify_one();
    return picture;
}

// static
void WildfireFilm::noteDrawn(F64 refreshes_per_second)
{
    sPace = refreshes_per_second;
    sDrawn = std::chrono::steady_clock::now();
}

// static
F64 WildfireFilm::pace()
{
    using namespace std::chrono_literals;
    return sPace > 0. && std::chrono::steady_clock::now() - sDrawn < 250ms ? sPace : 0.;
}

// static
F64 WildfireFilm::refreshesPerSecond(void* window)
{
    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (GetMonitorInfoW(MonitorFromWindow((HWND)window, MONITOR_DEFAULTTONEAREST), &monitor) &&
        EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1)
    {
        return (F64)mode.dmDisplayFrequency;
    }
    return 60.;
}

WildfireFilm::Picture* WildfireFilm::Work::roomForOne()
{
    std::unique_lock<std::mutex> guard(lock);
    room.wait(guard, [this] { return stop || made - given_back < AHEAD; });
    return stop ? nullptr : &pictures[made % AHEAD];
}

void WildfireFilm::Work::add()
{
    const std::lock_guard<std::mutex> guard(lock);
    ++made;
}

void WildfireFilm::Work::run()
{
    // It has little to do, but must be on time also when all the processors are busy with something else.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    bool played = false;
    try
    {
        played = play();
    }
    catch (const std::exception& failure)
    {
        LL_WARNS("Film") << failure.what() << LL_ENDL;
    }
    if (!played)
    {
        LL_WARNS("Film") << "Cannot play " << file << LL_ENDL;
        failed = true;
    }
}

bool WildfireFilm::Work::play()
{
    constexpr DWORD stream = (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM;
    const MediaFoundation media;
    const ComPtr<IMFSourceReader> reader = media.open(file);
    if (!reader) return false;

    S32 stored_width = 0, stored_height = 0;
    std::vector<U8> seen;
    const auto prepare = [&]
    {
        ComPtr<IMFMediaType> type;
        UINT32 width = 0, height = 0;
        if (FAILED(reader->GetCurrentMediaType(stream, &type)) || FAILED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height)) ||
            width < 16 || height < 16 || width > 4096 || height > 4096)
        {
            return false;
        }
        stored_width = (S32)width;
        stored_height = (S32)height;
        // It can be stored a little larger than it is shown.
        MFVideoArea shown{};
        if (SUCCEEDED(type->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, (UINT8*)&shown, sizeof(shown), nullptr)))
        {
            width = std::min(width, (UINT32)shown.Area.cx);
            height = std::min(height, (UINT32)shown.Area.cy);
        }
        seen = enlarged(mask, (S32)width, (S32)height);
        place = partSeen(seen, (S32)width, (S32)height);
        return place.width > 0;
    };

    S32 number = 0, wanted = 0;     // of the picture that is decoded next, and of the first one that is to be shown
    for (;;)
    {
        if (number > round.last)
        {
            PROPVARIANT start{};
            start.vt = VT_I8;
            if (FAILED(reader->SetCurrentPosition(GUID_NULL, start))) return false;
            number = 0;
            wanted = round.again;
        }

        DWORD what = 0;
        ComPtr<IMFSample> sample;
        if (FAILED(reader->ReadSample(stream, 0, nullptr, &what, nullptr, &sample)) || (what & MF_SOURCE_READERF_ENDOFSTREAM)) return false;
        if ((!stored_width || (what & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)) && (made || !prepare())) return false;
        if (!sample) continue;
        if (number++ < wanted) continue;

        Picture* picture = roomForOne();
        if (!picture) return true;

        ComPtr<IMFMediaBuffer> buffer;
        BYTE* bytes = nullptr;
        DWORD size = 0;
        if (FAILED(sample->ConvertToContiguousBuffer(&buffer)) || FAILED(buffer->Lock(&bytes, nullptr, &size))) return false;
        const bool whole = size >= (DWORD)stored_width * stored_height * 3 / 2;
        if (whole)
        {
            picture->number = number - 1;
            picture->pixels.resize((size_t)place.width * place.height * 4);
            toScreen(bytes, stored_width, stored_height, place, seen, picture->pixels.data());
        }
        buffer->Unlock();
        if (!whole) return false;
        add();
    }
}

F64 WildfireFilmClock::perRefresh(F64 refreshes_per_second) const
{
    // Every picture for as many refreshes, if that makes the film only a little faster or slower than it was made. Nobody
    // sees that. Or two pictures in five refreshes, which is what a screen with 60 (or 59.94, called 59 or 60) needs.
    const F64 part = mPace / refreshes_per_second;
    const F64 even = 1. / std::max(1., std::round(1. / part));
    if (std::fabs(even / part - 1.) < 0.07) return even;
    const F64 fifths = std::round(part * 5.) / 5.;
    return std::fabs(fifths / part - 1.) < 0.02 ? fifths : part;
}

bool WildfireFilmClock::isTime(F64 now, F64 refreshes_per_second)
{
    const F64 refreshes = refreshes_per_second > 0. ? refreshes_per_second : 60.;
    const F64 step = perRefresh(refreshes);
    const F64 start = std::min(0.1, step / 2.);     // between the steps, so that the smallest inaccuracy does not make a difference
    const F64 passed = std::max(0., (now - mLast) * refreshes);
    mLast = now;
    if (mPart < 0.)
    {
        mPart = start;
        return true;
    }

    // A drawing is one refresh, also if it comes sooner or later than that: some of them are waiting to be shown, and after
    // an interruption nothing has to be made up for. The time decides only where the viewer has been drawing less often
    // than the screen is refreshed for a while, or more often.
    mEach += (std::min(passed, 2.5) - mEach) * 0.05;
    mPart += (std::fabs(mEach - 1.) < 0.15 ? 1. : passed) * step;
    if (mPart < 1.) return false;
    mPart = mPart < 2. ? mPart - 1. : start;
    return true;
}
