// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Separate single-texture physical draws in one attachment root. The original
// twenty-four source/consumer fixtures are compiled unchanged and not invoked.
#define FIREDODO_MASK_ATTACHMENT_GPU_NO_MAIN 1
#include "firedodo_native_impostor_alpha_mask_attachment_test.cpp"
#undef FIREDODO_MASK_ATTACHMENT_GPU_NO_MAIN
#include "firedodo_impostor_face_textures_regression_test.h"

int wmain(int argc, wchar_t** argv)
{
    try
    {
        face_textures_test::cpu();
        if (argc == 2 && std::wstring(argv[1]) == L"--cpu-only")
            return 0;
        mask_attachment_test::require(argc == 3 && std::wstring(argv[1]) == L"--output", "usage: --cpu-only | --output <new-directory>");
        face_textures_test::gpu(std::filesystem::absolute(argv[2]));
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << '\n';
        try
        {
            if (impostor_raster_gpu_test::retainedDebug)
                (void)impostor_raster_gpu_test::debugMessages();
        }
        catch (...)
        {
        }
        impostor_raster_gpu_test::retainedDebug.Reset();
        return 1;
    }
}
