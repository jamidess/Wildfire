// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Deterministic frame-wall A/B/A + B/A/B scheduler; no graphics calls.
#pragma once
#include <algorithm>
#include <array>
#include <vector>

namespace firedodo_compare
{
struct Result
{
    std::vector<double> frames;
    unsigned presented=0;
    double sum=0;
    void add(double ms, bool replacement) { frames.push_back(ms); sum+=ms; presented+=replacement; }
    double mean() const { return frames.empty()?0:sum/frames.size(); }
    double percentile(double q) const
    {
        auto sorted=frames;
        std::sort(sorted.begin(),sorted.end());
        return sorted.empty()?0:sorted[static_cast<unsigned>(q*(sorted.size()-1))];
    }
};
struct Run
{
    enum class Event { None, Phase, Complete, Abort };
    static constexpr double warmupMs=10000, measureMs=30000;
    static constexpr unsigned phaseCount=6;
    static bool phaseEnabled(unsigned index) { return index%2==1; }
    bool active=false;
    int phase=0, width=0, height=0;
    double started=0, previous=0;
    std::array<Result,phaseCount> results;
    bool replacement() const { return phaseEnabled(phase); }
    bool valid() const
    {
        for(unsigned i=0;i<phaseCount;++i)
        {
            const auto& r=results[i];
            if(r.frames.empty() || r.sum<measureMs-100 ||
                (phaseEnabled(i) ? r.presented<.95*r.frames.size() : r.presented!=0)) return false;
        }
        return phase==phaseCount && !active;
    }
    void start(double now, int w, int h)
    {
        *this=Run{}; active=true; started=previous=now; width=w; height=h;
    }
    Event tick(double now, bool healthy, bool presented)
    {
        if(!active) return Event::None;
        if(!healthy || now<previous) { active=false; return Event::Abort; }
        const double begin=started+warmupMs, end=begin+measureMs;
        // Exclude frames crossing the warmup or end boundaries rather than
        // including a partial interval or a transition from the previous mode.
        if(previous>=begin && now<=end) results[phase].add(now-previous,presented);
        previous=now;
        if(now<end) return Event::None;
        if(++phase==phaseCount) { active=false; return Event::Complete; }
        started=previous=now;
        return Event::Phase;
    }
};
}
