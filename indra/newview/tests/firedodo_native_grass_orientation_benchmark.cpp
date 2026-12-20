// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bounded offscreen measurement. This never launches or modifies the viewer.
#pragma push_macro("main")
#undef main
#define main grassOrientationBenchmarkUnusedMain
#include "firedodo_native_grass_orientation_test.cpp"
#undef main
#pragma pop_macro("main")
#include "firedodo_native_grass_orientation_benchmark.h"

int main(int argc,char** argv)
{
    try {
        grass_orientation_benchmark::cpu();
        if(argc==2&&!std::strcmp(argv[1],"--cpu-only"))return 0;
        require(argc==3&&!std::strcmp(argv[1],"--output"),"usage: --cpu-only | --output <new-directory>");
        grass_orientation_benchmark::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));return 0;
    } catch(const std::exception& error) {std::cerr<<"FAIL: "<<error.what()<<'\n';return 1;}
}
