// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// The build-local parent copy changes its entrypoint name only. Its original
// 96 artifacts, source/filter GLSL, hardware checks and strict report remain
// available to their unchanged independent auditor.
#ifndef FIREDODO_NATIVE_MODERN_MATERIAL_ALPHA_PARENT_FIXTURE
#error The test script supplies the otherwise unchanged entrypoint-renamed binding fixture.
#endif
#define FIREDODO_NATIVE_MODERN_MATERIAL_ALPHA_FIXTURE 1
#include FIREDODO_NATIVE_MODERN_MATERIAL_ALPHA_PARENT_FIXTURE

int main(int argc,char** argv)
{
    namespace modern=probe_binding_test::modern_material_alpha_test;
    modern::cpu();
    if(argc==2 && !std::strcmp(argv[1],"--cpu-only"))
    {
        probe_binding_test::cpu();return 0;
    }
    ::require(argc==3 && (!std::strcmp(argv[1],"--output") || !std::strcmp(argv[1],"--modern-only")),
        "usage: --cpu-only | --output <new-directory> | --modern-only <new-diagnostic-directory>");
    modern::modernOnlyRequested=!std::strcmp(argv[1],"--modern-only");
    const auto output=std::filesystem::absolute(std::filesystem::u8path(argv[2]));
    ::require(!std::filesystem::exists(output) && std::filesystem::create_directories(output),
        "modern material evidence root is create-only");
    modern::evidenceFolder=output/"modern";
    const auto binding=(output/"binding").u8string();
    char executable[]="modern-material-alpha-inherited-binding",option[]="--output";
    std::vector<char> path(binding.begin(),binding.end());path.push_back(0);
    char* arguments[]={executable,option,path.data()};
    const int result=modernMaterialAlphaInheritedBindingMain(3,arguments);
    ::require(result==0 && modern::completed,"modern source evidence completed on the inherited hardware campaign");
    return result;
}
