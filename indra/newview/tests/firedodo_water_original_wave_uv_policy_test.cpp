#define NOMINMAX
#include <utility>
#include <cstdlib>
#include <iostream>
#include <limits>
#include "../firedodo_water_original_wave_uv_frame.h"
static void require(bool ok,const char* why){if(!ok){std::cerr<<"FAIL: "<<why<<'\n';std::exit(1);}}
#include "firedodo_water_frame_stage_test.h"
#include "firedodo_water_original_wave_uv_frame_test.h"
int main(){runFrameStageAdmission();runFrameStageLocalization();firedodo_native_test::runWaveUvFrameAdmission();}
