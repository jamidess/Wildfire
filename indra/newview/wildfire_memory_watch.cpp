// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_memory_watch.cpp
 * @brief See the header.
 */

#include "llviewerprecompiledheaders.h"
#include "wildfire_memory_watch.h"

#include "llvolume.h"

#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <winternl.h>

namespace
{
    using Clock = std::chrono::steady_clock;
    using namespace std::chrono_literals;

    constexpr double kMB = 1.0 / (1024.0 * 1024.0);
    constexpr double kPagesToMB = 4096.0 / (1024.0 * 1024.0);

    // All that is counted goes on counting for as long as the viewer or the computer runs, and starts again at zero after
    // 4 billion. So only the difference between two of these says something.
    struct Look
    {
        Clock::time_point when{};
        std::uint32_t readBacks = 0u;   // how often the viewer had to wait for the disk, because something was not in the memory
        std::uint32_t notAtHand = 0u;   // the same, wherever it came from: also from the memory of the computer
        std::uint32_t pagesRead = 0u;   // read back from the disk, for all programs
        std::uint32_t pagesWritten = 0u; // put on the disk to make room, for all programs
    };

    class Watch
    {
    public:
        void start()
        {
            const std::lock_guard<std::mutex> lock(mMutex);
            if (mThread.joinable()) return;
            mStop = false;
            mThread = std::thread([this] { run(); });
        }

        void stop()
        {
            {
                const std::lock_guard<std::mutex> lock(mMutex);
                mStop = true;
            }
            mWake.notify_one();
            if (mThread.joinable()) mThread.join();
        }

        void noteFreeze(unsigned int frame, Clock::time_point began)
        {
            {
                const std::lock_guard<std::mutex> lock(mMutex);
                if (!mThread.joinable()) return;
                mFreeze = Freeze{frame, began, Clock::now()};
            }
            mWake.notify_one();
        }

    private:
        struct Freeze
        {
            unsigned int frame = 0u;
            Clock::time_point began{};
            Clock::time_point ended{};
        };

        void run()
        {
            ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL); // it hardly runs, but should be on time
            const HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
            mAsk = ntdll ? reinterpret_cast<Ask>(::GetProcAddress(ntdll, "NtQuerySystemInformation")) : nullptr;
            if (!mAsk) return;
            Look lastLine = look();
            mLooks.push_back(lastLine);
            for (;;)
            {
                std::optional<Freeze> freeze;
                {
                    std::unique_lock<std::mutex> lock(mMutex);
                    mWake.wait_for(lock, 1s, [this] { return mStop || mFreeze; });
                    if (mStop && !mFreeze) return;
                    freeze.swap(mFreeze);
                }
                MEMORYSTATUSEX memory{};
                memory.dwLength = sizeof(memory);
                ::GlobalMemoryStatusEx(&memory);
                // Once a second only while it matters. What a freeze is compared with is older otherwise, and that is fine.
                const Clock::time_point now = Clock::now();
                const bool lineIsDue = now - lastLine.when >= 10s;
                if (!freeze && !lineIsDue && memory.dwMemoryLoad < 80u) continue;
                const Look here = look();
                if (freeze)
                {
                    Look before = mLooks.front();
                    for (const Look& earlier : mLooks) if (earlier.when <= freeze->began) before = earlier;
                    say(("freeze frame=" + std::to_string(freeze->frame) + " ms=" + std::to_string(inMs(freeze->ended - freeze->began))).c_str(),
                        before, here, memory);
                }
                if (lineIsDue)
                {
                    say("every 10 s", lastLine, here, memory);
                    lastLine = here;
                }
                mLooks.push_back(here);
                while (mLooks.size() > 16u) mLooks.pop_front();
            }
        }

        static long long inMs(Clock::duration time) { return std::chrono::duration_cast<std::chrono::milliseconds>(time).count(); }

        static void say(const char* why, const Look& before, const Look& now, const MEMORYSTATUSEX& memory)
        {
            PROCESS_MEMORY_COUNTERS_EX mine{};
            mine.cb = sizeof(mine);
            ::GetProcessMemoryInfo(::GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mine), sizeof(mine));
            const LLVolumeFace::MemoryUse meshes = LLVolumeFace::getMemoryUse();
            LL_INFOS("Firedodo") << "[WildfireMemory] " << why
                << " freeRamMB=" << static_cast<double>(memory.ullAvailPhys) * kMB
                << " ofRamMB=" << static_cast<double>(memory.ullTotalPhys) * kMB
                << " mineInRamMB=" << static_cast<double>(mine.WorkingSetSize) * kMB
                << " mineAltogetherMB=" << static_cast<double>(mine.PrivateUsage) * kMB
                << " readBacks=" << now.readBacks - before.readBacks
                << " notAtHand=" << now.notAtHand - before.notAtHand
                << " allProgramsReadBackMB=" << static_cast<double>(now.pagesRead - before.pagesRead) * kPagesToMB
                << " allProgramsPutOnDiskMB=" << static_cast<double>(now.pagesWritten - before.pagesWritten) * kPagesToMB
                << " inMs=" << inMs(now.when - before.when)
                << " meshesPackedMB=" << static_cast<double>(meshes.mPackedBytes) * kMB
                << " meshesOpenMB=" << static_cast<double>(meshes.mOpenBytes) * kMB
                << " meshesOpened=" << meshes.mOpened
                << " jointTablesMB=" << static_cast<double>(LLJointRiggingInfoTab::getTotalBytes()) * kMB
                << LL_ENDL;
        }

        Look look()
        {
            Look out;
            // SYSTEM_PERFORMANCE_INFORMATION. The numbers are not in the header, but have been in the same places since Windows XP.
            ULONG got = 0u;
            std::uint32_t computer[256] = {};
            if (mAsk(SystemPerformanceInformation, computer, sizeof(computer), &got) >= 0)
            {
                out.pagesRead = computer[20];
                out.pagesWritten = computer[24];
            }
            LONG answer = 0;
            for (int tries = 0; tries < 4; ++tries)
            {
                if (mBuffer.empty()) mBuffer.resize(1u << 20u);
                answer = mAsk(SystemProcessInformation, mBuffer.data(), static_cast<ULONG>(mBuffer.size()), &got);
                if (answer != static_cast<LONG>(0xC0000004)) break; // STATUS_INFO_LENGTH_MISMATCH
                mBuffer.resize(std::size_t{got} + (256u << 10u)); // more may start in the meantime
            }
            out.when = Clock::now();
            if (answer < 0) return out;
            const HANDLE me = reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(::GetCurrentProcessId()));
            for (const std::uint8_t* at = mBuffer.data();;)
            {
                const auto& program = *reinterpret_cast<const SYSTEM_PROCESS_INFORMATION*>(at);
                if (program.UniqueProcessId == me)
                {
                    // WorkingSetPrivateSize, HardFaultCount and so on, since Windows 7.
                    std::memcpy(&out.readBacks, program.Reserved1 + 8, sizeof(out.readBacks));
                    PROCESS_MEMORY_COUNTERS mine{};
                    if (::GetProcessMemoryInfo(::GetCurrentProcess(), &mine, sizeof(mine))) out.notAtHand = mine.PageFaultCount;
                    return out;
                }
                if (program.NextEntryOffset == 0u) return out;
                at += program.NextEntryOffset;
            }
        }

        using Ask = LONG(NTAPI*)(SYSTEM_INFORMATION_CLASS, void*, ULONG, ULONG*);
        Ask mAsk = nullptr;
        std::vector<std::uint8_t> mBuffer;
        std::deque<Look> mLooks; // the last ones, the oldest first

        std::mutex mMutex;
        std::condition_variable mWake;
        std::optional<Freeze> mFreeze;
        bool mStop = false;
        std::thread mThread;
    };

    Watch& watch()
    {
        static Watch* const sWatch = new Watch; // for good: a thread that still runs must not lose it when the viewer closes
        return *sWatch;
    }
}

void wildfire_memory_watch::start()
{
    watch().start();
}

void wildfire_memory_watch::stop()
{
    watch().stop();
}

void wildfire_memory_watch::noteFreeze(unsigned int frame, std::chrono::steady_clock::time_point began)
{
    watch().noteFreeze(frame, began);
}
