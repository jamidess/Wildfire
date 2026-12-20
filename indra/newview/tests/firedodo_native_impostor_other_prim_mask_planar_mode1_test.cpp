// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define FIREDODO_MASK_ATTACHMENT_GPU_NO_MAIN 1
#include "firedodo_native_impostor_alpha_mask_attachment_test.cpp"
#undef FIREDODO_MASK_ATTACHMENT_GPU_NO_MAIN
#include "firedodo_impostor_face_textures_regression_test.h"
#include "../firedodo_impostor_indexed_attachment.h"
#include "firedodo_impostor_indexed_batch_regression_test.h"
#include "../firedodo_gl_impostor_sampler_capture.h"
#include "firedodo_impostor_indexed_sampler_regression_test.h"
#include "firedodo_impostor_filtered_sampling_regression_test.h"
#include "firedodo_impostor_filtered_coverage_regression_test.h"
#include "firedodo_impostor_prim_faces_regression_test.h"
#include "firedodo_impostor_prim_faces_mode3_regression_test.h"
#include "../firedodo_impostor_other_prim_depth_policy.h"
#include "../firedodo_impostor_other_prim_planar_policy.h"
#include "../firedodo_impostor_world_warm_request.h"
#include "../firedodo_impostor_world_mask_source.h"
#include "../firedodo_impostor_world_observation.h"
#include "../firedodo_impostor_world_exclusion.h"
#include "../firedodo_impostor_attachment_material_map.h"
#include "firedodo_impostor_other_prim_mask_planar_mode1_regression_test.h"
int wmain(int argc,wchar_t** argv)
{
    try {
        other_prim_mask_planar_mode1_test::cpu();
        if(argc==2&&std::wstring(argv[1])==L"--cpu-only")return 0;
        mask_attachment_test::require(argc==3&&std::wstring(argv[1])==L"--output","usage: --cpu-only | --output <new-directory>");
        other_prim_mask_planar_mode1_test::gpu(std::filesystem::absolute(argv[2]));return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAIL OTHER MASK prim planar mode1: "<<error.what()<<'\n';
        try{if(impostor_raster_gpu_test::retainedDebug)(void)impostor_raster_gpu_test::debugMessages();}catch(...){}
        impostor_raster_gpu_test::retainedDebug.Reset();return 1;
    }
}
