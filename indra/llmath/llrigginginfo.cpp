/**
* @file llrigginginfo.cpp
* @brief  Functions for tracking rigged box extents
*
* $LicenseInfo:firstyear=2018&license=viewerlgpl$
* Second Life Viewer Source Code
* Copyright (C) 2018, Linden Research, Inc.
*
* This library is free software; you can redistribute it and/or
* modify it under the terms of the GNU Lesser General Public
* License as published by the Free Software Foundation;
* version 2.1 of the License only.
*
* This library is distributed in the hope that it will be useful,
* but WITHOUT ANY WARRANTY; without even the implied warranty of
* MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
* Lesser General Public License for more details.
*
* You should have received a copy of the GNU Lesser General Public
* License along with this library; if not, write to the Free Software
* Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
*
* Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
* $/LicenseInfo$
*/

#include "linden_common.h"

#include <array>
#include <atomic>
#include <bit>

#include "llmath.h"
#include "llrigginginfo.h"

//-----------------------------------------------------------------------------
// LLJointRiggingInfo
//-----------------------------------------------------------------------------
LLJointRiggingInfo::LLJointRiggingInfo()
{
    mRiggedExtents[0].clear();
    mRiggedExtents[1].clear();
    mIsRiggedTo = false;
}

bool LLJointRiggingInfo::isRiggedTo() const
{
    return mIsRiggedTo;
}

void LLJointRiggingInfo::setIsRiggedTo(bool val)
{
    mIsRiggedTo = val;
}

LLVector4a *LLJointRiggingInfo::getRiggedExtents()
{
    return mRiggedExtents;
}

const LLVector4a *LLJointRiggingInfo::getRiggedExtents() const
{
    return mRiggedExtents;
}

// Combine two rigging info states.
// - isRiggedTo if either of the source infos are rigged to
// - box is union of the two sources
void LLJointRiggingInfo::merge(const LLJointRiggingInfo& other)
{
    if (other.mIsRiggedTo)
    {
        if (mIsRiggedTo)
        {
            // Combine existing boxes
            update_min_max(mRiggedExtents[0], mRiggedExtents[1], other.mRiggedExtents[0]);
            update_min_max(mRiggedExtents[0], mRiggedExtents[1], other.mRiggedExtents[1]);
        }
        else
        {
            // Initialize box
            mIsRiggedTo = true;
            mRiggedExtents[0] = other.mRiggedExtents[0];
            mRiggedExtents[1] = other.mRiggedExtents[1];
        }
    }
}

//-----------------------------------------------------------------------------
// LLJointRiggingInfoTab
//-----------------------------------------------------------------------------
namespace
{
    constexpr S32 MOST_JOINTS = 256;
    std::atomic<S64> sTotalBytes{ 0 };
}

// One block of memory: which joints there are, and then what is known about each of them, in order.
struct alignas(16) LLJointRiggingInfoTab::Used
{
    std::array<U32, MOST_JOINTS / 32> mWhich{};
    std::array<U16, MOST_JOINTS / 32> mBefore{}; // how many there are before each word of mWhich
    S32 mCount = 0;

    LLJointRiggingInfo* infos() { return reinterpret_cast<LLJointRiggingInfo*>(this + 1); }
    bool has(S32 i) const { return (mWhich[i >> 5] >> (i & 31)) & 1u; }
    S32 at(S32 i) const { return mBefore[i >> 5] + std::popcount(mWhich[i >> 5] & ((1u << (i & 31)) - 1u)); }
    static S64 bytes(S32 count) { return static_cast<S64>(sizeof(Used) + count * sizeof(LLJointRiggingInfo)); }

    static Used* make(const std::array<U32, MOST_JOINTS / 32>& which)
    {
        S32 count = 0;
        for (U32 word : which) count += std::popcount(word);
        if (count == 0) return nullptr;
        void* room = ll_aligned_malloc_16(static_cast<size_t>(bytes(count)));
        if (!room) return nullptr;
        Used* used = ::new (room) Used;
        used->mWhich = which;
        for (size_t word = 1; word < which.size(); ++word)
        {
            used->mBefore[word] = static_cast<U16>(used->mBefore[word - 1] + std::popcount(which[word - 1]));
        }
        used->mCount = count;
        for (S32 i = 0; i < count; ++i) ::new (used->infos() + i) LLJointRiggingInfo;
        sTotalBytes.fetch_add(bytes(count), std::memory_order_relaxed);
        return used;
    }

    static void free(Used* used)
    {
        if (!used) return;
        sTotalBytes.fetch_sub(bytes(used->mCount), std::memory_order_relaxed);
        ll_aligned_free_16(used); // nothing in it needs to be destroyed
    }
};

LLJointRiggingInfoTab::LLJointRiggingInfoTab():
    mUsed(nullptr),
    mSize(0),
    mNeedsUpdate(true)
{
}

LLJointRiggingInfoTab::~LLJointRiggingInfoTab()
{
    clear();
}

S64 LLJointRiggingInfoTab::getTotalBytes()
{
    return sTotalBytes.load(std::memory_order_relaxed);
}

void LLJointRiggingInfoTab::clear()
{
    Used::free(mUsed);
    mUsed = nullptr;
    mSize = 0;
}

void LLJointRiggingInfoTab::assign(const LLJointRiggingInfo* all, S32 size)
{
    clear();
    mSize = llclamp(size, 0, MOST_JOINTS);
    llassert(mSize == size);
    std::array<U32, MOST_JOINTS / 32> which{};
    for (S32 i = 0; i < mSize; ++i)
    {
        if (all[i].isRiggedTo()) which[i >> 5] |= 1u << (i & 31);
    }
    mUsed = Used::make(which);
    if (!mUsed) return;
    for (S32 i = 0, at = 0; i < mSize; ++i)
    {
        if (mUsed->has(i)) mUsed->infos()[at++] = all[i];
    }
}

const LLJointRiggingInfo& LLJointRiggingInfoTab::operator[](S32 i) const
{
    static const LLJointRiggingInfo sNothing;
    return mUsed && i >= 0 && i < mSize && mUsed->has(i) ? mUsed->infos()[mUsed->at(i)] : sNothing;
}

void showDetails(const LLJointRiggingInfoTab& src, const std::string& str)
{
    S32 count_rigged = 0;
    S32 count_box = 0;
    LLVector4a zero_vec;
    zero_vec.clear();
    for (S32 i=0; i<src.size(); i++)
    {
        if (src[i].isRiggedTo())
        {
            count_rigged++;
            if ((!src[i].getRiggedExtents()[0].equals3(zero_vec)) ||
                (!src[i].getRiggedExtents()[1].equals3(zero_vec)))
            {
                count_box++;
            }
       }
    }
    LL_DEBUGS("RigSpammish") << "details: " << str << " has " << count_rigged << " rigged joints, of which " << count_box << " are non-empty" << LL_ENDL;
}

void LLJointRiggingInfoTab::merge(const LLJointRiggingInfoTab& src)
{
    //showDetails(*this, "input this");
    // Size should be either LL_CHARACTER_MAX_ANIMATED_JOINTS, or 0 if
    // no data. Not necessarily the same for both inputs.
    mSize = llmax(mSize, src.mSize);
    if (!src.mUsed) return;
    std::array<U32, MOST_JOINTS / 32> which = src.mUsed->mWhich;
    bool grows = !mUsed;
    for (size_t word = 0; mUsed && word < which.size(); ++word)
    {
        which[word] |= mUsed->mWhich[word];
        grows = grows || which[word] != mUsed->mWhich[word];
    }
    if (grows)
    {
        Used* more = Used::make(which);
        if (!more) return;
        for (S32 i = 0, at = 0; mUsed && at < mUsed->mCount; ++i)
        {
            if (mUsed->has(i)) more->infos()[more->at(i)] = mUsed->infos()[at++];
        }
        Used::free(mUsed);
        mUsed = more;
    }
    for (S32 i = 0, at = 0; at < src.mUsed->mCount; ++i)
    {
        if (src.mUsed->has(i)) mUsed->infos()[mUsed->at(i)].merge(src.mUsed->infos()[at++]);
    }
    //showDetails(src, "input src");
    //showDetails(*this, "output this");
}
