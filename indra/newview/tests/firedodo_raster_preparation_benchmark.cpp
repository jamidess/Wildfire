// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Synthetic host-side preparation benchmark, NOT a viewer/GPU FPS benchmark.
// cl /O2 /EHsc /std:c++17 /W4 /WX firedodo_raster_preparation_benchmark.cpp
#include "../firedodo_raster_preparation.h"
#include <array>
#include <chrono>
#include <iostream>
#include <vector>
#include <cstdlib>

struct FixtureDraw
{
    std::array<float, 63> constants{};
    std::array<float, 16> world{}, camera{}, prior{};
    bool valid = true;
};

// Prevent dead-store elimination of preparation for the unselected groups in
// the old-path model. No link-time optimization is used for this benchmark.
__declspec(noinline) void prepare(FixtureDraw& draw)
{
    for (size_t row=0; row<4; ++row)
        for (size_t column=0; column<4; ++column)
        {
            float value=0;
            for (size_t k=0; k<4; ++k)
                value+=draw.world[row*4+k]*draw.camera[k*4+column];
            draw.constants[row*4+column]=value;
        }
    for (size_t i=0; i<16; ++i) draw.constants[32+i]=draw.world[i];
    const size_t columns[]={0,1,3};
    for (size_t column=0; column<3; ++column)
        for (size_t row=0; row<4; ++row)
            draw.constants[48+column*4+row]=draw.prior[row*4+columns[column]];
    draw.constants[30]=draw.constants[31]=1;
    draw.constants[60]=draw.constants[61]=draw.constants[62]=1;
}

__declspec(noinline) void run(std::vector<FixtureDraw>& draws, size_t selected, bool optimized)
{
    if (optimized)
    {
        if (!firedodo_bridge::prepareRasterDraws(draws.size(),selected,
            [&](size_t i){return draws[i].valid;},[&](size_t i){prepare(draws[i]);}))
            std::abort();
    }
    else for (auto& draw : draws)
    {
        if (!draw.valid) std::abort();
        prepare(draw);
    }
}

int main()
{
    volatile float checksum=0;
    constexpr size_t iterations=200000;
    for (size_t count : {size_t(1),size_t(8),size_t(16)})
    {
        std::vector<FixtureDraw> source(count);
        for (size_t i=0;i<count;++i)
            for (size_t j=0;j<16;++j)
            {
                source[i].world[j]=float(i+j+1)*.03125f;
                source[i].camera[j]=float(j+1)*.0625f;
                source[i].prior[j]=float(i+2*j)*.125f;
            }
        for (size_t selected=0;selected<count;++selected)
        {
            auto reference=source, optimized=source;
            run(reference,selected,false); run(optimized,selected,true);
            if (reference[selected].constants!=optimized[selected].constants) return 1;
            for (size_t i=0;i<count;++i)
                if (optimized[i].prior!=source[i].prior ||
                    (i!=selected && optimized[i].constants!=source[i].constants)) return 2;
        }
        // Alternate phase order and print each round rather than a best case.
        for (size_t round=0;round<3;++round)
            for (size_t phase=0;phase<2;++phase)
            {
                const bool optimized=((round+phase)%2)!=0;
                auto draws=source;
                const auto start=std::chrono::steady_clock::now();
                for (size_t iteration=0;iteration<iterations;++iteration)
                {
                    const size_t selected=iteration%count;
                    run(draws,selected,optimized);
                    checksum+=draws[selected].constants[0];
                }
                const double ns=std::chrono::duration<double,std::nano>(
                    std::chrono::steady_clock::now()-start).count()/iterations;
                std::cout<<"groups="<<count<<" round="<<round<<" optimized="<<optimized
                         <<" ns/preparation="<<ns<<'\n';
            }
    }
    std::cout<<"Synthetic constant equivalence/history checks passed; checksum="<<checksum<<'\n';
}
