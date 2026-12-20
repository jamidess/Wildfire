// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Direct same-list orientation ownership and exact full-plane regression.
#pragma push_macro("main")
#undef main
#define main grassOrientationUnusedMain
#include "firedodo_native_impostor_simple_attachment_main_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_grass_orientation.h"
#include "firedodo_native_grass_orientation_test.h"

int main(int argc,char** argv)
{
    try {
        grass_orientation_test::cpu();
        if(argc==2&&!std::strcmp(argv[1],"--cpu-only"))return 0;
        require(argc==3&&!std::strcmp(argv[1],"--output"),"usage: --cpu-only | --output <new-directory>");
        grass_orientation_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));return 0;
    } catch(const std::exception& error) {std::cerr<<"FAIL: "<<error.what()<<'\n';return 1;}
}
