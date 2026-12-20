// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Standalone observational experiment. Existing main/source tests are compiled
// unchanged but never invoked by this diagnostic entry point.
#pragma push_macro("main")
#undef main
#define main alphaPrecisionUnusedMain
#include "firedodo_native_impostor_simple_attachment_main_test.cpp"
#undef main
#pragma pop_macro("main")
#include "firedodo_impostor_clip_words_probe.h"
#include "firedodo_impostor_alpha_precision_probe.h"

int main(int argc,char** argv)
{
    try {
        alpha_precision_probe::cpu();
        if(argc==2&&!std::strcmp(argv[1],"--cpu-only"))return 0;
        require(argc==3&&!std::strcmp(argv[1],"--output"),"usage: --cpu-only | --output <new-directory>");
        alpha_precision_probe::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));return 0;
    } catch(const std::exception& error) {std::cerr<<"FAIL: "<<error.what()<<'\n';return 1;}
}
