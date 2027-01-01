// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file llfloaterpersonalweather.cpp
 * @brief Client-local Personal Weather & Enhanced EEP control floater implementation.
 */

#include "llviewerprecompiledheaders.h"
#include "llfloaterpersonalweather.h"

#include "llagent.h"
#include "llagentcamera.h"
#include "llbutton.h"
#include "llcheckboxctrl.h"
#include "llcombobox.h"
#include "llenvironment.h"
#include "lllineeditor.h"
#include "llpanel.h"
#include "llradiogroup.h"
#include "llscrolllistctrl.h"
#include "llsliderctrl.h"
#include "llspinctrl.h"
#include "lltabcontainer.h"
#include "lltextbox.h"
#include "lltimer.h"
#include "llviewercontrol.h"
#include "llviewerregion.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace
{
    // What lies under "Advanced" in the Waves tab, together with WildfireWaterGeoWaveScale, which is only on or off there
    constexpr std::array<const char*, 6> kAdvancedSeaSettings = {
        "WildfireWaterWaveStrength",
        "WildfireWaterWaveLengthScale",
        "WildfireWaterWaveSpeedScale",
        "WildfireWaterWaveSteepnessScale",
        "WildfireWaterWaveCrossSwell",
        "WildfireWaterShoreFoamStrength"};

    bool wavesMoveTheWater()
    {
        return gSavedSettings.getF32("WildfireWaterGeoWaveScale") > 1.0e-3f;
    }

    bool advancedSeaSettingsAreChanged()
    {
        return !wavesMoveTheWater() || std::any_of(kAdvancedSeaSettings.begin(), kAdvancedSeaSettings.end(), [](const char* name) {
            const LLControlVariablePtr control = gSavedSettings.getControl(name);
            return control.notNull() && std::fabs(control->getValue().asReal() - control->getDefault().asReal()) > 1.0e-3;
        });
    }
}

LLFloaterPersonalWeather::LLFloaterPersonalWeather(const LLSD& key)
    : LLFloater(key)
{
}

bool LLFloaterPersonalWeather::postBuild()
{
    mModeRadio = getChild<LLRadioGroup>("weather_mode_radio");
    mEnhEepStrengthSlider = getChild<LLSliderCtrl>("slider_enh_eep_strength");
    mWaterEnhancedCheck = getChild<LLCheckBoxCtrl>("chk_water_enhanced");
    mWaterWakesCheck = getChild<LLCheckBoxCtrl>("chk_water_wakes");
    mWaterSeaSlider = getChild<LLSliderCtrl>("slider_water_sea_state");
    mWaterSeaText = getChild<LLTextBox>("txt_water_sea_state");
    mWaterSeaAutoBtn = getChild<LLButton>("btn_water_sea_auto");
    mWaterAdvancedCheck = getChild<LLCheckBoxCtrl>("chk_water_advanced");
    mWaterAdvancedPanel = getChild<LLPanel>("panel_water_advanced");
    mWaterRealWavesCheck = getChild<LLCheckBoxCtrl>("chk_water_real_waves");
    mWaterWaveSlider = getChild<LLSliderCtrl>("slider_water_wave_strength");
    mWaterShoreFoamSlider = getChild<LLSliderCtrl>("slider_water_shore_foam");
    mWaterWhitecapSlider = findChild<LLSliderCtrl>("slider_water_whitecaps");
    mWaterWaveLengthSlider = findChild<LLSliderCtrl>("slider_water_wave_length");
    mWaterWaveSpeedSlider = findChild<LLSliderCtrl>("slider_water_wave_speed");
    mWaterWaveSteepnessSlider = findChild<LLSliderCtrl>("slider_water_wave_steepness");
    mWaterWaveCrossSwellSlider = findChild<LLSliderCtrl>("slider_water_wave_cross_swell");
    mWaterCrossAutoBtn = findChild<LLButton>("btn_water_cross_auto");
    mWaterResetAutoBtn = findChild<LLButton>("btn_water_reset_auto");
    mWavesStatus1Text = findChild<LLTextBox>("txt_waves_status_1");
    mWavesStatus2Text = findChild<LLTextBox>("txt_waves_status_2");
    mBtnClear = getChild<LLButton>("btn_preset_clear");
    mBtnFog = getChild<LLButton>("btn_preset_fog");
    mBtnRain = getChild<LLButton>("btn_preset_rain");
    mBtnThunderstorm = findChild<LLButton>("btn_preset_thunderstorm");
    mBtnBlizzard = getChild<LLButton>("btn_preset_blizzard");
    mPresetCombo = getChild<LLComboBox>("combo_weather_preset");
    mProfileCombo = getChild<LLComboBox>("combo_climate_profile");
    mTempCSlider = findChild<LLSliderCtrl>("slider_weather_temp_c");
    mTempAutoBtn = findChild<LLButton>("btn_temp_auto");
    mTempUnitBtn = findChild<LLButton>("btn_temp_unit");
    mVisibilitySlider = getChild<LLSliderCtrl>("slider_visibility");
    mVisibilityAutoBtn = getChild<LLButton>("btn_visibility_auto");
    mFogBaseZSlider = getChild<LLSliderCtrl>("slider_fog_base_z");
    mFogScaleHSlider = getChild<LLSliderCtrl>("slider_fog_scale_h");
    mRainScaleSlider = getChild<LLSliderCtrl>("slider_rain_scale");
    mWetnessScaleSlider = getChild<LLSliderCtrl>("slider_wetness_scale");
    mSnowCoverScaleSlider = getChild<LLSliderCtrl>("slider_snow_cover_scale");
    mWindScaleSlider = findChild<LLSliderCtrl>("slider_wind_scale");
    mWindDirSlider = findChild<LLSliderCtrl>("slider_wind_dir");
    mTransitionSlider = getChild<LLSliderCtrl>("slider_transition_sec");
    mShelterCheck = getChild<LLCheckBoxCtrl>("chk_shelter_occlusion");
    mAvatarWeatherCheck = findChild<LLCheckBoxCtrl>("chk_avatar_weather");
    mFlowingRainCheck = findChild<LLCheckBoxCtrl>("chk_flowing_rain");
    mFlowingRainStrengthSlider = findChild<LLSliderCtrl>("slider_flowing_rain_strength");
    mWindowRainDropsCheck = findChild<LLCheckBoxCtrl>("chk_window_rain_drops");
    mSnowTrailsCheck = findChild<LLCheckBoxCtrl>("chk_snow_trails");
    mSnowDepthCmSlider = findChild<LLSliderCtrl>("slider_snow_depth_cm");
    mSnowTrailQualityCombo = findChild<LLComboBox>("combo_snow_trail_quality");
    mTerrainSnowLiftCheck = findChild<LLCheckBoxCtrl>("chk_terrain_snow_lift");
    mVehAnimeshTracksCheck = findChild<LLCheckBoxCtrl>("chk_veh_animesh_tracks");
    mRainSplashesDripsCheck = findChild<LLCheckBoxCtrl>("chk_rain_splashes_drips");
    mSnowSpindriftBreathCheck = findChild<LLCheckBoxCtrl>("chk_snow_spindrift_breath");
    mSnowFootstepAudioCheck = findChild<LLCheckBoxCtrl>("chk_snow_footstep_audio");
    mKeepSnowCheck = findChild<LLCheckBoxCtrl>("chk_keep_snow");
    mThermalSurfaceFxCheck = findChild<LLCheckBoxCtrl>("chk_thermal_surface_fx");
    mThermalPhaseCouplingCheck = findChild<LLCheckBoxCtrl>("chk_thermal_phase_coupling");
    mHeatHazeCheck = findChild<LLCheckBoxCtrl>("chk_heat_haze");
    mHeatHazeStrengthSlider = findChild<LLSliderCtrl>("slider_heat_haze_strength");
    mSurfacesStatus1Text = findChild<LLTextBox>("txt_surfaces_status_1");
    mSurfacesStatus2Text = findChild<LLTextBox>("txt_surfaces_status_2");
    mVolCloudsCheck = getChild<LLCheckBoxCtrl>("chk_volumetric_clouds");
    mWeatherAudioCheck = getChild<LLCheckBoxCtrl>("chk_weather_audio");
    mWeatherAudioVolSlider = getChild<LLSliderCtrl>("slider_weather_audio_vol");
    mTriggerLightningBtn = findChild<LLButton>("btn_trigger_lightning");
    mFogBankCheck = getChild<LLCheckBoxCtrl>("chk_fog_bank");
    mFogBankVisSlider = getChild<LLSliderCtrl>("slider_fog_bank_vis");
    mCoastalFrontCheck = getChild<LLCheckBoxCtrl>("chk_coastal_front");
    mPreviewLockedCheck = getChild<LLCheckBoxCtrl>("chk_preview_locked");
    mPreviewTimelineSlider = getChild<LLSliderCtrl>("slider_preview_timeline");
    mPauseCloudsCheck = getChild<LLCheckBoxCtrl>("chk_pause_clouds");
    mStatusPhaseText = getChild<LLTextBox>("txt_weather_phase");
    mStatusMetricsText = getChild<LLTextBox>("txt_weather_metrics");

    // Schedule tab controls
    mScheduleEnabledCheck = findChild<LLCheckBoxCtrl>("chk_schedule_enabled");
    mScheduleRollNowBtn = findChild<LLButton>("btn_schedule_roll_now");
    mScheduleClockCombo = findChild<LLComboBox>("combo_schedule_clock");
    mScheduleCycleHoursSlider = findChild<LLSliderCtrl>("slider_schedule_cycle_hours");
    mScheduleSavedCombo = findChild<LLComboBox>("combo_schedule_saved");
    mScheduleLoadBtn = findChild<LLButton>("btn_schedule_load");
    mScheduleDeleteBtn = findChild<LLButton>("btn_schedule_delete");
    mScheduleNameEdit = findChild<LLLineEditor>("edit_schedule_name");
    mScheduleSaveBtn = findChild<LLButton>("btn_schedule_save");
    mScheduleNewBtn = findChild<LLButton>("btn_schedule_new");
    mScheduleSlotsList = findChild<LLScrollListCtrl>("list_schedule_slots");
    mSlotHourSpin = findChild<LLSpinCtrl>("spin_slot_hour");
    mSlotMinuteSpin = findChild<LLSpinCtrl>("spin_slot_minute");
    mSlotRandomCheck = findChild<LLCheckBoxCtrl>("chk_slot_random");
    mSlotTempCheck = findChild<LLCheckBoxCtrl>("chk_slot_temp");
    mSlotTempCSpin = findChild<LLSpinCtrl>("spin_slot_temp_c");
    mSlotPresetCombo = findChild<LLComboBox>("combo_slot_preset");
    mSlotPoolCombo = findChild<LLComboBox>("combo_slot_pool");
    mSlotRandomIntervalSlider = findChild<LLSliderCtrl>("slider_slot_random_interval");
    for (std::size_t ci = 0u; ci < mCustomPoolChecks.size(); ++ci)
    {
        char chkName[32] = {};
        std::snprintf(chkName, sizeof(chkName), "chk_custom_preset_%u", static_cast<unsigned>(ci));
        mCustomPoolChecks[ci] = findChild<LLCheckBoxCtrl>(chkName);
    }
    mSlotAddUpdateBtn = findChild<LLButton>("btn_slot_add_update");
    mSlotRemoveBtn = findChild<LLButton>("btn_slot_remove");
    mSlotJumpCycleBtn = findChild<LLButton>("btn_slot_jump_cycle");
    mSlotClearBtn = findChild<LLButton>("btn_slot_clear");
    mScheduleStatus1Text = findChild<LLTextBox>("txt_schedule_status_1");
    mScheduleStatus2Text = findChild<LLTextBox>("txt_schedule_status_2");

    if (mModeRadio)
    {
        mModeRadio->setCommitCallback([this](LLUICtrl*, const LLSD&) { onModeRadioChanged(); });
    }
    if (mBtnClear)
    {
        mBtnClear->setClickedCallback([this](LLUICtrl*, const LLSD&) {
            onPresetButtonClicked(firedodo_weather::WeatherPresetId::Clear);
        });
    }
    if (mBtnFog)
    {
        mBtnFog->setClickedCallback([this](LLUICtrl*, const LLSD&) {
            onPresetButtonClicked(firedodo_weather::WeatherPresetId::Fog);
        });
    }
    if (mBtnRain)
    {
        mBtnRain->setClickedCallback([this](LLUICtrl*, const LLSD&) {
            onPresetButtonClicked(firedodo_weather::WeatherPresetId::Rain);
        });
    }
    if (mBtnThunderstorm)
    {
        mBtnThunderstorm->setClickedCallback([this](LLUICtrl*, const LLSD&) {
            onPresetButtonClicked(firedodo_weather::WeatherPresetId::Thunderstorm);
        });
    }
    if (mBtnBlizzard)
    {
        mBtnBlizzard->setClickedCallback([this](LLUICtrl*, const LLSD&) {
            onPresetButtonClicked(firedodo_weather::WeatherPresetId::Blizzard);
        });
    }
    if (mPresetCombo)
    {
        mPresetCombo->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPresetComboChanged(); });
    }
    if (mProfileCombo)
    {
        mProfileCombo->setCommitCallback([this](LLUICtrl*, const LLSD&) { onProfileComboChanged(); });
    }
    if (mTempCSlider)
    {
        mTempCSlider->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTempSliderChanged(); });
    }
    if (mTempAutoBtn)
    {
        mTempAutoBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onTempAutoClicked(); });
    }
    if (mTempUnitBtn)
    {
        mTempUnitBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onTempUnitClicked(); });
    }

    auto bindSlider = [this](LLSliderCtrl* s) {
        if (s)
        {
            s->setCommitCallback([this](LLUICtrl* moved, const LLSD&) { onSliderParameterChanged(moved); });
        }
    };
    bindSlider(mEnhEepStrengthSlider);
    bindSlider(mWaterWaveSlider);
    bindSlider(mWaterShoreFoamSlider);
    bindSlider(mWaterWhitecapSlider);
    bindSlider(mWaterWaveLengthSlider);
    bindSlider(mWaterWaveSpeedSlider);
    bindSlider(mWaterWaveSteepnessSlider);
    bindSlider(mFogBaseZSlider);
    bindSlider(mFogScaleHSlider);
    bindSlider(mRainScaleSlider);
    bindSlider(mWetnessScaleSlider);
    bindSlider(mSnowCoverScaleSlider);
    bindSlider(mWindScaleSlider);
    bindSlider(mWindDirSlider);
    bindSlider(mTransitionSlider);
    bindSlider(mWeatherAudioVolSlider);
    bindSlider(mFogBankVisSlider);

    // The sliders with an Auto button of their own
    mVisibilitySlider->setCommitCallback([this](LLUICtrl*, const LLSD&) { onVisibilityChanged(); });
    mVisibilityAutoBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onVisibilityAutoClicked(); });
    mWaterSeaSlider->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWaterSeaChanged(); });
    mWaterSeaAutoBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onWaterSeaAutoClicked(); });
    if (mWaterWaveCrossSwellSlider)
    {
        mWaterWaveCrossSwellSlider->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWaterSwellChanged(); });
    }
    mWaterRealWavesCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWaterRealWavesChanged(); });
    mWaterEnhancedCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWaterEnhancedChanged(); });
    mWaterWakesCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWaterWakesChanged(); });
    mWaterAdvancedCheck->setCommitCallback(
        [this](LLUICtrl*, const LLSD&) { mWaterAdvancedPanel->setVisible(mWaterAdvancedCheck->get()); });

    if (mShelterCheck)
    {
        mShelterCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onShelterCheckChanged(); });
    }
    if (mAvatarWeatherCheck)
    {
        mAvatarWeatherCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onAvatarWeatherCheckChanged(); });
    }
    if (mFlowingRainCheck)
    {
        mFlowingRainCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mFlowingRainStrengthSlider)
    {
        mFlowingRainStrengthSlider->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mWindowRainDropsCheck)
    {
        mWindowRainDropsCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mSnowTrailsCheck)
    {
        mSnowTrailsCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mSnowDepthCmSlider)
    {
        mSnowDepthCmSlider->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mSnowTrailQualityCombo)
    {
        mSnowTrailQualityCombo->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mTerrainSnowLiftCheck)
    {
        mTerrainSnowLiftCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mVehAnimeshTracksCheck)
    {
        mVehAnimeshTracksCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mRainSplashesDripsCheck)
    {
        mRainSplashesDripsCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mSnowSpindriftBreathCheck)
    {
        mSnowSpindriftBreathCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mSnowFootstepAudioCheck)
    {
        mSnowFootstepAudioCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mKeepSnowCheck)
    {
        mKeepSnowCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mThermalSurfaceFxCheck)
    {
        mThermalSurfaceFxCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mThermalPhaseCouplingCheck)
    {
        mThermalPhaseCouplingCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mHeatHazeCheck)
    {
        mHeatHazeCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mHeatHazeStrengthSlider)
    {
        mHeatHazeStrengthSlider->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSurfaceControlsChanged(); });
    }
    if (mVolCloudsCheck)
    {
        mVolCloudsCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onVolCloudsCheckChanged(); });
    }
    if (mWeatherAudioCheck)
    {
        mWeatherAudioCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWeatherAudioCheckChanged(); });
    }
    if (mTriggerLightningBtn)
    {
        mTriggerLightningBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onTriggerLightningClicked(); });
    }
    if (auto* btnWater = findChild<LLButton>("btn_base_z_water"))
    {
        btnWater->setClickedCallback([this](LLUICtrl*, const LLSD&) { onSnapBaseZToWater(); });
    }
    if (auto* btnCam = findChild<LLButton>("btn_base_z_camera"))
    {
        btnCam->setClickedCallback([this](LLUICtrl*, const LLSD&) { onSnapBaseZToCamera(); });
    }
    if (auto* btnWindAuto = findChild<LLButton>("btn_wind_dir_auto"))
    {
        btnWindAuto->setClickedCallback([this](LLUICtrl*, const LLSD&) { onWindDirAutoClicked(); });
    }
    if (mWaterCrossAutoBtn)
    {
        mWaterCrossAutoBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onWaterCrossAutoClicked(); });
    }
    if (mWaterResetAutoBtn)
    {
        mWaterResetAutoBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onWaterResetAutoClicked(); });
    }
    if (mFogBankCheck)
    {
        mFogBankCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFogBankToggled(); });
    }
    if (auto* btnBankHere = findChild<LLButton>("btn_place_fog_bank"))
    {
        btnBankHere->setClickedCallback([this](LLUICtrl*, const LLSD&) { onPlaceFogBankHere(); });
    }
    if (mCoastalFrontCheck)
    {
        mCoastalFrontCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onCoastalFrontToggled(); });
    }
    if (auto* btnFrontHere = findChild<LLButton>("btn_start_coastal_front"))
    {
        btnFrontHere->setClickedCallback([this](LLUICtrl*, const LLSD&) { onStartCoastalFrontHere(); });
    }
    if (mPreviewLockedCheck)
    {
        mPreviewLockedCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPreviewLockedChanged(); });
    }
    if (mPreviewTimelineSlider)
    {
        mPreviewTimelineSlider->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPreviewTimelineChanged(); });
    }
    if (mPauseCloudsCheck)
    {
        mPauseCloudsCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPauseCloudsChanged(); });
    }
    if (auto* btnReset = findChild<LLButton>("btn_reset_shared"))
    {
        btnReset->setClickedCallback([this](LLUICtrl*, const LLSD&) { onResetSharedEnvironment(); });
    }

    if (mScheduleEnabledCheck)
    {
        mScheduleEnabledCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onScheduleEnabledChanged(); });
    }
    if (mScheduleRollNowBtn)
    {
        mScheduleRollNowBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onScheduleRollNowClicked(); });
    }
    if (mScheduleClockCombo)
    {
        mScheduleClockCombo->setCommitCallback([this](LLUICtrl*, const LLSD&) { onScheduleClockModeChanged(); });
    }
    if (mScheduleCycleHoursSlider)
    {
        mScheduleCycleHoursSlider->setCommitCallback([this](LLUICtrl*, const LLSD&) { onScheduleCycleHoursChanged(); });
    }
    if (mScheduleSavedCombo)
    {
        mScheduleSavedCombo->setCommitCallback([this](LLUICtrl*, const LLSD&) { onScheduleSavedSelected(); });
    }
    if (mScheduleLoadBtn)
    {
        mScheduleLoadBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onScheduleLoadClicked(); });
    }
    if (mScheduleSaveBtn)
    {
        mScheduleSaveBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onScheduleSaveClicked(); });
    }
    if (mScheduleDeleteBtn)
    {
        mScheduleDeleteBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onScheduleDeleteClicked(); });
    }
    if (mScheduleNewBtn)
    {
        mScheduleNewBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onScheduleNewClicked(); });
    }
    if (mScheduleSlotsList)
    {
        mScheduleSlotsList->setCommitOnSelectionChange(TRUE);
        mScheduleSlotsList->setCommitCallback([this](LLUICtrl*, const LLSD&) { onScheduleSlotSelected(); });
    }
    if (mSlotRandomCheck)
    {
        mSlotRandomCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSlotRandomCheckChanged(); });
    }
    if (mSlotTempCheck)
    {
        mSlotTempCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSlotTempCheckChanged(); });
    }
    if (mSlotPoolCombo)
    {
        mSlotPoolCombo->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSlotPoolComboChanged(); });
    }
    if (mSlotAddUpdateBtn)
    {
        mSlotAddUpdateBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onSlotAddUpdateClicked(); });
    }
    if (mSlotRemoveBtn)
    {
        mSlotRemoveBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onSlotRemoveClicked(); });
    }
    if (mSlotJumpCycleBtn)
    {
        mSlotJumpCycleBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onSlotJumpCycleClicked(); });
    }
    if (mSlotClearBtn)
    {
        mSlotClearBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onSlotClearClicked(); });
    }

    loadInitialScheduleIntoEditor();
    syncControlsFromSettings();
    updateStatusReadout();
    showAdvancedSea(advancedSeaSettingsAreChanged());
    return true;
}

void LLFloaterPersonalWeather::onOpen(const LLSD& key)
{
    LLFloater::onOpen(key);
    refreshSavedSchedulesCombo(mEditingSchedule.name);
    syncControlsFromSettings();
    updateStatusReadout();
    if (advancedSeaSettingsAreChanged())
    {
        showAdvancedSea(true); // or nobody would see why the sea is not as the weather has it
    }
}

void LLFloaterPersonalWeather::showAdvancedSea(bool show)
{
    mWaterAdvancedCheck->set(show);
    mWaterAdvancedPanel->setVisible(show);
}

void LLFloaterPersonalWeather::draw()
{
    updateStatusReadout();
    LLFloater::draw();
}

void LLFloaterPersonalWeather::syncControlsFromSettings()
{
    const S32 rawMode = std::clamp(gSavedSettings.getS32("WildfireWeatherMode"), 0, 2);
    const bool enhancedActive = (rawMode == 1);
    const bool personalActive = (rawMode == 2);
    const std::string presetKey = gSavedSettings.getString("WildfireWeatherPreset");
    const auto presetId = firedodo_weather::parseWeatherPresetKey(presetKey);

    if (mModeRadio)
    {
        mModeRadio->setSelectedIndex(rawMode);
    }
    if (mEnhEepStrengthSlider)
    {
        mEnhEepStrengthSlider->setValue(gSavedSettings.getF32("WildfireEnhancedEepStrength"));
        mEnhEepStrengthSlider->setEnabled(enhancedActive);
    }
    // The sea. What is on Auto gets its value in showAutoValues().
    if (mWaterWaveSlider)
    {
        mWaterWaveSlider->setValue(firedodo_weather::seaHeightFactor(gSavedSettings.getF32("WildfireWaterWaveStrength")));
    }
    if (mWaterShoreFoamSlider)
    {
        mWaterShoreFoamSlider->setValue(gSavedSettings.getF32("WildfireWaterShoreFoamStrength"));
    }
    if (mWaterWhitecapSlider)
    {
        mWaterWhitecapSlider->setValue(gSavedSettings.getF32("WildfireWaterWhitecapStrength"));
    }
    if (mWaterWaveLengthSlider)
    {
        mWaterWaveLengthSlider->setValue(gSavedSettings.getF32("WildfireWaterWaveLengthScale"));
    }
    if (mWaterWaveSpeedSlider)
    {
        mWaterWaveSpeedSlider->setValue(gSavedSettings.getF32("WildfireWaterWaveSpeedScale"));
    }
    if (mWaterWaveSteepnessSlider)
    {
        mWaterWaveSteepnessSlider->setValue(gSavedSettings.getF32("WildfireWaterWaveSteepnessScale"));
    }
    const bool waterEnhanced = gSavedSettings.getBOOL("WildfireWaterEnhanced");
    mWaterEnhancedCheck->set(waterEnhanced);
    mWaterWakesCheck->set(gSavedSettings.getBOOL("WildfireWaterWakesEnabled"));
    mWaterWakesCheck->setEnabled(waterEnhanced);
    mWaterRealWavesCheck->set(wavesMoveTheWater());
    mWaterSeaAutoBtn->setToggleState(gSavedSettings.getF32("WildfireWaterSeaState") < 0.0f);
    if (mWaterCrossAutoBtn)
    {
        mWaterCrossAutoBtn->setToggleState(gSavedSettings.getF32("WildfireWaterWaveCrossSwell") < 0.0f);
    }
    const std::array<LLUICtrl*, 12> seaControls = {
        mWaterSeaSlider, mWaterSeaAutoBtn, mWaterWhitecapSlider, mWaterWaveSlider, mWaterWaveLengthSlider, mWaterWaveSpeedSlider,
        mWaterWaveSteepnessSlider, mWaterWaveCrossSwellSlider, mWaterCrossAutoBtn, mWaterShoreFoamSlider, mWaterRealWavesCheck,
        mWaterResetAutoBtn};
    for (LLUICtrl* control : seaControls)
    {
        if (control)
        {
            control->setEnabled(waterEnhanced);
        }
    }

    if (mBtnClear)        mBtnClear->setToggleState(personalActive && presetId == firedodo_weather::WeatherPresetId::Clear);
    if (mBtnFog)          mBtnFog->setToggleState(personalActive && presetId == firedodo_weather::WeatherPresetId::Fog);
    if (mBtnRain)         mBtnRain->setToggleState(personalActive && presetId == firedodo_weather::WeatherPresetId::Rain);
    if (mBtnThunderstorm) mBtnThunderstorm->setToggleState(personalActive && presetId == firedodo_weather::WeatherPresetId::Thunderstorm);
    if (mBtnBlizzard)     mBtnBlizzard->setToggleState(personalActive && presetId == firedodo_weather::WeatherPresetId::Blizzard);

    if (mPresetCombo)
    {
        mPresetCombo->setValue(LLSD(presetKey));
        mPresetCombo->setEnabled(personalActive);
    }
    if (mProfileCombo)
    {
        mProfileCombo->setValue(LLSD(gSavedSettings.getString("WildfireWeatherClimateProfile")));
        mProfileCombo->setEnabled(personalActive);
    }
    const bool tempAuto = gSavedSettings.getBOOL("WildfireWeatherTempAuto");
    const bool tempUnitF = gSavedSettings.getBOOL("WildfireWeatherTempUnitF");
    if (mTempCSlider)
    {
        const auto curSnap = firedodo_weather::readGlobalWeatherSnapshot();
        const F32 displayC = (tempAuto && curSnap.active)
            ? curSnap.temperatureC
            : gSavedSettings.getF32("WildfireWeatherTempC");
        mTempCSlider->setValue(displayC);
        mTempCSlider->setEnabled(personalActive);
    }
    if (mTempAutoBtn)
    {
        mTempAutoBtn->setToggleState(tempAuto);
        mTempAutoBtn->setEnabled(personalActive);
    }
    if (mTempUnitBtn)
    {
        mTempUnitBtn->setLabel(tempUnitF ? "F" : "C");
        mTempUnitBtn->setEnabled(personalActive);
    }

    // Clear weather has no fog to look through.
    const bool fogUiEnabled = personalActive && presetId != firedodo_weather::WeatherPresetId::Clear;
    mVisibilitySlider->setEnabled(fogUiEnabled);
    mVisibilityAutoBtn->setEnabled(fogUiEnabled);
    mVisibilityAutoBtn->setToggleState(gSavedSettings.getBOOL("WildfireWeatherVisibilityAuto"));
    if (mFogBaseZSlider)
    {
        mFogBaseZSlider->setValue(gSavedSettings.getF32("WildfireWeatherFogBaseZ"));
        mFogBaseZSlider->setEnabled(personalActive);
    }
    if (mFogScaleHSlider)
    {
        mFogScaleHSlider->setValue(gSavedSettings.getF32("WildfireWeatherFogScaleHeight"));
        mFogScaleHSlider->setEnabled(personalActive);
    }
    if (mRainScaleSlider)
    {
        mRainScaleSlider->setValue(gSavedSettings.getF32("WildfireWeatherRainScale"));
        mRainScaleSlider->setEnabled(personalActive);
    }
    if (mWetnessScaleSlider)
    {
        mWetnessScaleSlider->setValue(gSavedSettings.getF32("WildfireWeatherWetnessScale"));
        mWetnessScaleSlider->setEnabled(personalActive);
    }
    if (mSnowCoverScaleSlider)
    {
        mSnowCoverScaleSlider->setValue(gSavedSettings.getF32("WildfireWeatherSnowCoverScale"));
        mSnowCoverScaleSlider->setEnabled(personalActive);
    }
    if (mWindScaleSlider)
    {
        mWindScaleSlider->setValue(gSavedSettings.getF32("WildfireWeatherWindScale"));
        mWindScaleSlider->setEnabled(enhancedActive || personalActive);
    }
    if (mWindDirSlider)
    {
        // Fynd 21: Slider min_val is -5 with increment 5; map negative saved Auto (-1) to -5 so
        // touching any other slider never rounds -1 up to 0 and locks Wind Dir to 0 deg!
        const F32 savedWindDir = gSavedSettings.getF32("WildfireWeatherWindDirectionDeg");
        mWindDirSlider->setValue((savedWindDir < 0.0f) ? -5.0f : savedWindDir);
        mWindDirSlider->setEnabled(enhancedActive || personalActive);
    }
    if (mTransitionSlider)
    {
        mTransitionSlider->setValue(gSavedSettings.getF32("WildfireWeatherTransitionSec"));
        mTransitionSlider->setEnabled(personalActive && !gSavedSettings.getBOOL("WildfireWeatherPreviewLocked"));
    }
    const bool shelterEnabled = gSavedSettings.getBOOL("WildfireWeatherShelterOcclusion");
    if (mShelterCheck)
    {
        mShelterCheck->set(shelterEnabled);
        mShelterCheck->setEnabled(personalActive);
    }
    if (mAvatarWeatherCheck)
    {
        mAvatarWeatherCheck->set(gSavedSettings.getBOOL("WildfireWeatherAvatarSurface"));
        mAvatarWeatherCheck->setEnabled(personalActive);
    }
    const bool flowRainEnabled = gSavedSettings.getBOOL("WildfireWeatherFlowingRain");
    if (mFlowingRainCheck)
    {
        mFlowingRainCheck->set(flowRainEnabled);
        mFlowingRainCheck->setEnabled(personalActive);
    }
    if (mFlowingRainStrengthSlider)
    {
        mFlowingRainStrengthSlider->setValue(gSavedSettings.getF32("WildfireWeatherFlowingRainStrength"));
        mFlowingRainStrengthSlider->setEnabled(personalActive && flowRainEnabled);
    }
    if (mWindowRainDropsCheck)
    {
        mWindowRainDropsCheck->set(gSavedSettings.getBOOL("WildfireWeatherWindowRainDrops"));
        mWindowRainDropsCheck->setEnabled(personalActive && flowRainEnabled);
    }
    const bool snowTrailsEnabled = gSavedSettings.getBOOL("WildfireWeatherSnowTrails");
    if (mSnowTrailsCheck)
    {
        mSnowTrailsCheck->set(snowTrailsEnabled);
        mSnowTrailsCheck->setEnabled(personalActive);
    }
    if (mSnowDepthCmSlider)
    {
        mSnowDepthCmSlider->setValue(gSavedSettings.getF32("WildfireWeatherSnowDepthCm"));
        mSnowDepthCmSlider->setEnabled(personalActive && snowTrailsEnabled);
    }
    if (mSnowTrailQualityCombo)
    {
        const U32 qual = (gSavedSettings.getU32("WildfireWeatherSnowTrailQuality") >= 1u) ? 1u : 0u;
        mSnowTrailQualityCombo->setValue(LLSD(qual == 1u ? "1" : "0"));
        mSnowTrailQualityCombo->setEnabled(personalActive && snowTrailsEnabled);
    }
    if (mTerrainSnowLiftCheck)
    {
        mTerrainSnowLiftCheck->set(gSavedSettings.getBOOL("WildfireWeatherTerrainSnowLift"));
        mTerrainSnowLiftCheck->setEnabled(personalActive && snowTrailsEnabled && shelterEnabled);
    }
    if (mVehAnimeshTracksCheck)
    {
        mVehAnimeshTracksCheck->set(gSavedSettings.getBOOL("WildfireWeatherVehicleAnimeshTracks"));
        mVehAnimeshTracksCheck->setEnabled(personalActive && snowTrailsEnabled);
    }
    if (mRainSplashesDripsCheck)
    {
        mRainSplashesDripsCheck->set(gSavedSettings.getBOOL("WildfireWeatherRainSplashesAndDrips"));
        mRainSplashesDripsCheck->setEnabled(personalActive && shelterEnabled);
    }
    if (mSnowSpindriftBreathCheck)
    {
        mSnowSpindriftBreathCheck->set(gSavedSettings.getBOOL("WildfireWeatherSnowSpindriftAndBreath"));
        mSnowSpindriftBreathCheck->setEnabled(personalActive && shelterEnabled);
    }
    const bool audioEnabled = gSavedSettings.getBOOL("WildfireWeatherAudioEnabled");
    if (mSnowFootstepAudioCheck)
    {
        mSnowFootstepAudioCheck->set(gSavedSettings.getBOOL("WildfireWeatherSnowFootstepAudio"));
        mSnowFootstepAudioCheck->setEnabled(personalActive && audioEnabled);
    }
    if (mKeepSnowCheck)
    {
        mKeepSnowCheck->set(gSavedSettings.getBOOL("WildfireWeatherKeepSnow"));
        mKeepSnowCheck->setEnabled(personalActive);
    }
    if (mThermalSurfaceFxCheck)
    {
        mThermalSurfaceFxCheck->set(gSavedSettings.getBOOL("WildfireWeatherThermalSurfaceFx"));
        mThermalSurfaceFxCheck->setEnabled(personalActive);
    }
    if (mThermalPhaseCouplingCheck)
    {
        mThermalPhaseCouplingCheck->set(gSavedSettings.getBOOL("WildfireWeatherTempPhaseCoupling"));
        mThermalPhaseCouplingCheck->setEnabled(personalActive);
    }
    const bool heatHazeOn = gSavedSettings.getBOOL("WildfireWeatherHeatHaze");
    if (mHeatHazeCheck)
    {
        mHeatHazeCheck->set(heatHazeOn);
        mHeatHazeCheck->setEnabled(personalActive);
    }
    if (mHeatHazeStrengthSlider)
    {
        mHeatHazeStrengthSlider->setValue(gSavedSettings.getF32("WildfireWeatherHeatHazeStrength"));
        mHeatHazeStrengthSlider->setEnabled(personalActive && heatHazeOn);
    }
    if (mVolCloudsCheck)
    {
        mVolCloudsCheck->set(gSavedSettings.getBOOL("WildfireWeatherVolumetricClouds"));
        mVolCloudsCheck->setEnabled(enhancedActive || personalActive);
    }
    if (mWeatherAudioCheck)
    {
        mWeatherAudioCheck->set(audioEnabled);
        mWeatherAudioCheck->setEnabled(personalActive);
    }
    if (mWeatherAudioVolSlider)
    {
        mWeatherAudioVolSlider->setValue(gSavedSettings.getF32("WildfireWeatherAudioVolume"));
        mWeatherAudioVolSlider->setEnabled(personalActive && audioEnabled);
    }
    if (mTriggerLightningBtn)
    {
        mTriggerLightningBtn->setEnabled(personalActive);
    }

    const bool bankEnabled = gSavedSettings.getBOOL("WildfireWeatherFogBankEnabled");
    if (mFogBankCheck)
    {
        mFogBankCheck->set(bankEnabled);
        mFogBankCheck->setEnabled(personalActive);
    }
    if (mFogBankVisSlider)
    {
        mFogBankVisSlider->setValue(gSavedSettings.getF32("WildfireWeatherFogBankVisibilityM"));
        mFogBankVisSlider->setEnabled(personalActive && bankEnabled);
    }
    if (mCoastalFrontCheck)
    {
        mCoastalFrontCheck->set(gSavedSettings.getBOOL("WildfireWeatherCoastalFrontEnabled"));
        mCoastalFrontCheck->setEnabled(personalActive);
    }

    const bool previewLocked = gSavedSettings.getBOOL("WildfireWeatherPreviewLocked");
    if (mPreviewLockedCheck)
    {
        mPreviewLockedCheck->set(previewLocked);
        mPreviewLockedCheck->setEnabled(personalActive);
    }
    if (mPreviewTimelineSlider)
    {
        mPreviewTimelineSlider->setValue(gSavedSettings.getF32("WildfireWeatherPreviewTimeline"));
        mPreviewTimelineSlider->setEnabled(personalActive && previewLocked);
    }
    if (mPauseCloudsCheck)
    {
        mPauseCloudsCheck->set(LLEnvironment::instance().isCloudScrollPaused());
    }
    showAutoValues(firedodo_weather::readGlobalWeatherSnapshot());
    syncScheduleControlsFromState();
}

// The sea, the old swell and the visibility: what the user has set, or on Auto what the weather gives right now
void LLFloaterPersonalWeather::showAutoValues(const firedodo_weather::FiredodoWeatherFrameSnapshot& snap)
{
    const auto show = [](LLSliderCtrl* slider, F32 value) {
        if (slider && !slider->hasFocus() && std::fabs(slider->getValueF32() - value) > 0.51f * slider->getIncrement())
        {
            slider->setValue(value);
        }
    };
    const F32 ownSea = gSavedSettings.getF32("WildfireWaterSeaState");
    const std::size_t sea = firedodo_weather::seaLevelForWind((ownSea >= 0.0f) ? firedodo_weather::seaWindForLevel(ownSea) : snap.seaWindMs);
    show(mWaterSeaSlider, static_cast<F32>(sea));
    mWaterSeaText->setText(std::string(snap.hasEnhancedWater() ? firedodo_weather::kSeaLevelName[sea] : "Flat"));

    const F32 ownSwell = gSavedSettings.getF32("WildfireWaterWaveCrossSwell");
    show(mWaterWaveCrossSwellSlider, (ownSwell >= 0.0f) ? ownSwell : snap.sea.swellShare);

    F32 visibility = gSavedSettings.getF32("WildfireWeatherVisibilityM");
    if (gSavedSettings.getBOOL("WildfireWeatherVisibilityAuto") || visibility <= 1.0f)
    {
        visibility = (snap.fogExtinction > 1e-5f) ? (3.912023f / snap.fogExtinction) : mVisibilitySlider->getMaxValue();
    }
    show(mVisibilitySlider, llclamp(visibility, mVisibilitySlider->getMinValue(), mVisibilitySlider->getMaxValue()));
}

void LLFloaterPersonalWeather::updateStatusReadout()
{
    const auto snap = firedodo_weather::readGlobalWeatherSnapshot();
    showAutoValues(snap);
    if (mStatusPhaseText)
    {
        if (snap.enhancedEepActive)
        {
            char buf[160] = {};
            std::snprintf(
                buf, sizeof(buf),
                "Mode: Enhanced EEP (Strength: %d%% | Sea: %s)",
                static_cast<int>(snap.enhancedEepStrength * 100.0f + 0.5f),
                firedodo_weather::kSeaLevelName[firedodo_weather::seaLevelForWind(snap.seaWindMs)]);
            mStatusPhaseText->setText(std::string(buf));
        }
        else if (!snap.active)
        {
            mStatusPhaseText->setText(std::string("Mode: Shared Environment (EEP Default)"));
        }
        else
        {
            const auto& p = firedodo_weather::getWeatherPresetParams(snap.targetPreset);
            const bool useF = gSavedSettings.getBOOL("WildfireWeatherTempUnitF");
            const float dispTemp = useF ? (snap.temperatureC * 1.8f + 32.0f) : snap.temperatureC;
            const float dispFeels = useF ? (snap.feelsLikeC * 1.8f + 32.0f) : snap.feelsLikeC;
            const char* unitTag = useF ? "F" : "C";
            if (mTempCSlider && gSavedSettings.getBOOL("WildfireWeatherTempAuto") && !mTempCSlider->hasFocus())
            {
                mTempCSlider->setValue(snap.temperatureC);
            }
            char buf[240] = {};
            std::snprintf(
                buf, sizeof(buf), "Preset: %s | %.1f%s (Feels %.0f%s) | %s%s%s",
                p.displayName,
                dispTemp, unitTag,
                dispFeels, unitTag,
                firedodo_weather::weatherPhaseDisplayName(snap.phase),
                snap.scheduleActive ? " | Sched" : "",
                snap.coastalFrontActive ? " | Squall" : (snap.fogBankActive ? " | Bank" : ""));
            mStatusPhaseText->setText(std::string(buf));
        }
    }
    if (mStatusMetricsText)
    {
        if (snap.enhancedEepActive)
        {
            mStatusMetricsText->setText(std::string("EEP cloud shadows, haze & waves refined (precipitation stays manual)"));
        }
        else if (!snap.active)
        {
            mStatusMetricsText->setText(std::string("Weather effects inactive (0.00 ms)"));
        }
        else
        {
            const float effVis = (snap.fogExtinction > 1e-5f) ? (3.912023f / snap.fogExtinction) : 0.0f;
            const float windSpd = std::sqrt(snap.windXY[0] * snap.windXY[0] + snap.windXY[1] * snap.windXY[1]);
            char buf[240] = {};
            if (effVis > 0.5f)
            {
                std::snprintf(
                    buf, sizeof(buf),
                    "Rain: %d%% | Snow: %d%% | Wind: %.1fm/s | Vis: %.0fm | Cover: %d%%",
                    static_cast<int>(snap.rainIntensity * 100.0f + 0.5f),
                    static_cast<int>(snap.snowIntensity * 100.0f + 0.5f),
                    windSpd,
                    effVis,
                    static_cast<int>(snap.snowCover * 100.0f + 0.5f));
            }
            else
            {
                std::snprintf(
                    buf, sizeof(buf),
                    "Rain: %d%% | Snow: %d%% | Wind: %.1fm/s | Wet: %d%% | Cover: %d%%",
                    static_cast<int>(snap.rainIntensity * 100.0f + 0.5f),
                    static_cast<int>(snap.snowIntensity * 100.0f + 0.5f),
                    windSpd,
                    static_cast<int>(snap.wetness * 100.0f + 0.5f),
                    static_cast<int>(snap.snowCover * 100.0f + 0.5f));
            }
            mStatusMetricsText->setText(std::string(buf));
        }
    }
    if (mPauseCloudsCheck)
    {
        mPauseCloudsCheck->set(LLEnvironment::instance().isCloudScrollPaused());
    }

    // Update Waves tab live telemetry
    if (mWavesStatus1Text && mWavesStatus2Text)
    {
        if (!snap.hasEnhancedWater())
        {
            mWavesStatus1Text->setText(std::string("Flat water (Enhanced Water is off)"));
            mWavesStatus2Text->setText(std::string());
        }
        else if (snap.waterWaveStrength <= 1e-3f)
        {
            mWavesStatus1Text->setText(std::string(snap.hasWaterWakes() ? "Flat water (Wave Height is 0 | Wakes active)" : "Flat water (Wave Height is 0)"));
            mWavesStatus2Text->setText(std::string());
        }
        else
        {
            const bool manualSea = gSavedSettings.getF32("WildfireWaterSeaState") >= 0.0f;
            char w1[224] = {};
            std::snprintf(
                w1, sizeof(w1),
                "Sea wind: %.1f m/s (%s) | Waves: %.1f m high, %.0f m long",
                snap.seaWindMs, manualSea ? "Manual" : "Auto", snap.sea.heightM, snap.sea.lengthM);
            mWavesStatus1Text->setText(std::string(w1));

            char w2[224] = {};
            std::snprintf(
                w2, sizeof(w2),
                "White foam: %.1f%% of the open water%s",
                snap.sea.foamShare * 100.0f,
                (!snap.active && !snap.enhancedEepActive) ? " (Shared Env sky)" : "");
            mWavesStatus2Text->setText(std::string(w2));
        }
    }

    // Update Surfaces tab live telemetry
    if (mSurfacesStatus1Text && mSurfacesStatus2Text)
    {
        if (!snap.active)
        {
            mSurfacesStatus1Text->setText(std::string("Flowing Rain: Inactive (switch Mode to Personal Weather)"));
            mSurfacesStatus2Text->setText(std::string("Snow Trails: Inactive (switch Mode to Personal Weather)"));
        }
        else
        {
            char s1[224] = {};
            if (snap.frostCover > 0.02f || snap.iceFreeze > 0.02f)
            {
                std::snprintf(
                    s1, sizeof(s1),
                    "Thermal: Frost %d%% | Ice %d%% | Flow:%s | Wet:%d%%",
                    static_cast<int>(snap.frostCover * 100.0f + 0.5f),
                    static_cast<int>(snap.iceFreeze * 100.0f + 0.5f),
                    snap.hasFlowingRain() ? "On" : "Off",
                    static_cast<int>(snap.wetness * 100.0f + 0.5f));
            }
            else if (snap.hasHeatHaze() || snap.hasHeatSteam())
            {
                std::snprintf(
                    s1, sizeof(s1),
                    "Thermal: Heat Haze %d%% | Steam %d%% | Wet:%d%%",
                    static_cast<int>(snap.heatHazeIntensity * 100.0f + 0.5f),
                    static_cast<int>(snap.heatSteamIntensity * 100.0f + 0.5f),
                    static_cast<int>(snap.wetness * 100.0f + 0.5f));
            }
            else if (!snap.flowingRainEnabled)
            {
                std::snprintf(s1, sizeof(s1), "Flowing Rain: Disabled");
            }
            else if (snap.hasFlowingRain())
            {
                std::snprintf(
                    s1, sizeof(s1),
                    "Flowing Rain: Active (%d%%) | Window Drops: %s | Wet: %d%%",
                    static_cast<int>(snap.flowingRainStrength * 100.0f + 0.5f),
                    snap.windowRainDropsEnabled ? "On" : "Off",
                    static_cast<int>(snap.wetness * 100.0f + 0.5f));
            }
            else
            {
                std::snprintf(
                    s1, sizeof(s1),
                    "Flowing Rain: Ready (%d%%, waiting for rain/wetness)",
                    static_cast<int>(snap.flowingRainStrength * 100.0f + 0.5f));
            }
            mSurfacesStatus1Text->setText(std::string(s1));

            char s2[256] = {};
            const char* qTag = (snap.snowTrailQuality >= 1u) ? "Ultra 1024 / 36m" : "Standard 512 / 24m";
            const F32 snowCoverScaleVal = gSavedSettings.getF32("WildfireWeatherSnowCoverScale");
            if (!snap.snowTrailsEnabled)
            {
                std::snprintf(s2, sizeof(s2), "Snow Trails: Disabled");
            }
            else if (snap.hasSnowTrails())
            {
                const bool blanket3DOn =
                    snap.terrainSnowLiftEnabled && snap.shelterOcclusionEnabled &&
                    (snap.snowDepthCm > 0.3f) && (snap.snowCover > 0.04f);
                std::snprintf(
                    s2, sizeof(s2),
                    "Snow: %.1fcm | Cover:%d%% | 3D Blanket:%s | %s | Veh/Ani:%s",
                    snap.snowDepthCm,
                    static_cast<int>(snap.snowCover * 100.0f + 0.5f),
                    blanket3DOn ? "On" : "Wait",
                    (snap.snowTrailQuality >= 1u) ? "1024" : "512",
                    snap.vehicleAnimeshTracksEnabled ? "On" : "Off");
            }
            else if (snowCoverScaleVal <= 0.02f && snap.snowDepthCm > 0.1f)
            {
                std::snprintf(
                    s2, sizeof(s2),
                    "3D Snow Blanket/Trails: Off (Snow Cover slider is 0%% on Weather tab)");
            }
            else if (snap.snowDepthCm <= 0.3f)
            {
                std::snprintf(
                    s2, sizeof(s2),
                    "3D Snow Blanket/Trails: Off (Snow Depth is 0.0 cm)");
            }
            else
            {
                std::snprintf(
                    s2, sizeof(s2),
                    "3D Snow Blanket/Trails: Ready (%.1f cm | %s, waiting for snow)",
                    snap.snowDepthCm,
                    qTag);
            }
            mSurfacesStatus2Text->setText(std::string(s2));
        }
    }

    // Update Schedule tab live telemetry
    const bool showToast = !mScheduleToastText.empty() && (LLTimer::getElapsedSeconds() < mScheduleToastExpireSec);
    if (mScheduleStatus1Text && mScheduleStatus2Text)
    {
        if (snap.scheduleActive)
        {
            const std::string clockStr = firedodo_weather::formatScheduleDayMinuteHHMM(snap.scheduleDayMinute);
            const std::string activeSlotStr = firedodo_weather::formatScheduleDayMinuteHHMM(static_cast<float>(snap.scheduleActiveSlotStartMin));
            const auto& curPreset = firedodo_weather::getWeatherPresetParams(snap.targetPreset);
            const char* clockTag = snap.scheduleEepFallback
                ? "EEP Fixed -> Local"
                : firedodo_weather::weatherScheduleClockModeDisplayName(snap.scheduleClockMode);
            char line1[256] = {};
            if (snap.scheduleIsRandomSlot)
            {
                std::snprintf(
                    line1, sizeof(line1),
                    "Clock %s (%s) | %s Random (%s) -> %s",
                    clockStr.c_str(),
                    clockTag,
                    activeSlotStr.c_str(),
                    firedodo_weather::weatherRandomPoolDisplayName(snap.scheduleRandomPool),
                    curPreset.displayName);
            }
            else
            {
                std::snprintf(
                    line1, sizeof(line1),
                    "Clock %s (%s) | Active %s: %s",
                    clockStr.c_str(),
                    clockTag,
                    activeSlotStr.c_str(),
                    curPreset.displayName);
            }
            mScheduleStatus1Text->setText(std::string(line1));

            if (showToast)
            {
                mScheduleStatus2Text->setText(mScheduleToastText);
            }
            else
            {
                const std::string nextSlotStr = firedodo_weather::formatScheduleDayMinuteHHMM(static_cast<float>(snap.scheduleNextSlotStartMin));
                const std::string nextDesc = snap.scheduleNextSlotIsRandom
                    ? (std::string("Random (") + firedodo_weather::weatherRandomPoolDisplayName(snap.scheduleNextSlotRandomPool) + ")")
                    : std::string(firedodo_weather::getWeatherPresetParams(snap.scheduleNextSlotFixedPreset).displayName);
                char line2[256] = {};
                if (snap.scheduleIsRandomSlot)
                {
                    const int remSec = std::max(0, static_cast<int>(snap.scheduleRandomRemainingSec + 0.5f));
                    std::snprintf(
                        line2, sizeof(line2),
                        "Next slot %s (%s) | Next random roll: %dm %02ds",
                        nextSlotStr.c_str(),
                        nextDesc.c_str(),
                        remSec / 60,
                        remSec % 60);
                }
                else
                {
                    std::snprintf(
                        line2, sizeof(line2),
                        "Next slot %s: %s (Name: %s)",
                        nextSlotStr.c_str(),
                        nextDesc.c_str(),
                        mEditingSchedule.name.c_str());
                }
                mScheduleStatus2Text->setText(std::string(line2));
            }
        }
        else
        {
            const bool schedChecked = gSavedSettings.getBOOL("WildfireWeatherScheduleEnabled");
            const bool previewLocked = gSavedSettings.getBOOL("WildfireWeatherPreviewLocked");
            if (schedChecked && previewLocked)
            {
                mScheduleStatus1Text->setText(std::string("Schedule paused while Photo Preview Timeline is locked"));
            }
            else if (schedChecked && mEditingSchedule.entries.empty())
            {
                mScheduleStatus1Text->setText(std::string("Schedule enabled, but has 0 slots — add a slot below"));
            }
            else if (schedChecked)
            {
                mScheduleStatus1Text->setText(std::string("Schedule ready (switch Environment Mode to Personal Weather)"));
            }
            else
            {
                mScheduleStatus1Text->setText(std::string("Schedule disabled (enable above in Personal Weather mode)"));
            }
            if (showToast)
            {
                mScheduleStatus2Text->setText(mScheduleToastText);
            }
            else
            {
                mScheduleStatus2Text->setText(std::string("Tip: Add slots like 05:30 Fog, 08:30 Random, 17:30 Clear, then Save."));
            }
        }
    }
}

void LLFloaterPersonalWeather::applyPresetSelection(firedodo_weather::WeatherPresetId presetId)
{
    const auto& preset = firedodo_weather::getWeatherPresetParams(presetId);
    gSavedSettings.setS32("WildfireWeatherMode", 2);
    gSavedSettings.setString("WildfireWeatherPreset", preset.key);
    const auto curProfile = firedodo_weather::parseWeatherClimateProfileKey(
        gSavedSettings.getString("WildfireWeatherClimateProfile"));
    if (!firedodo_weather::isWeatherPresetCompatibleWithClimate(presetId, curProfile))
    {
        const auto nextProfile = firedodo_weather::recommendedClimateForPreset(presetId);
        gSavedSettings.setString("WildfireWeatherClimateProfile", firedodo_weather::weatherClimateProfileKey(nextProfile));
    }
    gSavedSettings.setBOOL("WildfireWeatherVisibilityAuto", TRUE);
    gSavedSettings.setF32("WildfireWeatherFogScaleHeight", preset.fogScaleHeightM);
    // Selecting a manual preset pauses any active Personal Schedule and clears temporary overrides
    // so the chosen weather stays steady until the user changes it or re-enables the schedule.
    gSavedSettings.setBOOL("WildfireWeatherScheduleEnabled", FALSE);
    gSavedSettings.setBOOL("WildfireWeatherCoastalFrontEnabled", FALSE);
    gSavedSettings.setBOOL("WildfireWeatherPreviewLocked", FALSE);

    if (presetId == firedodo_weather::WeatherPresetId::Fog)
    {
        if (LLViewerRegion* regionp = gAgent.getRegion())
        {
            const F32 waterZ = regionp->getWaterHeight();
            if (std::isfinite(waterZ))
            {
                gSavedSettings.setF32("WildfireWeatherFogBaseZ", waterZ + preset.fogBaseOffsetZ);
            }
        }
    }

    firedodo_weather::globalWeatherDirector().requestTemporalHistoryReset();
    syncControlsFromSettings();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onModeRadioChanged()
{
    if (!mModeRadio)
    {
        return;
    }
    const S32 selected = std::clamp(mModeRadio->getSelectedIndex(), 0, 2);
    gSavedSettings.setS32("WildfireWeatherMode", selected);
    if (selected <= 0)
    {
        firedodo_weather::globalWeatherDirector().resetToSharedEnvironment();
        firedodo_weather::publishGlobalWeatherSnapshot(
            firedodo_weather::globalWeatherDirector().currentSnapshot());
    }
    else
    {
        firedodo_weather::globalWeatherDirector().requestTemporalHistoryReset();
    }
    syncControlsFromSettings();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onPresetButtonClicked(firedodo_weather::WeatherPresetId presetId)
{
    applyPresetSelection(presetId);
}

void LLFloaterPersonalWeather::onPresetComboChanged()
{
    if (!mPresetCombo)
    {
        return;
    }
    const std::string key = mPresetCombo->getValue().asString();
    applyPresetSelection(firedodo_weather::parseWeatherPresetKey(key));
}

void LLFloaterPersonalWeather::onProfileComboChanged()
{
    if (!mProfileCombo)
    {
        return;
    }
    const std::string profileKey = mProfileCombo->getValue().asString();
    gSavedSettings.setString("WildfireWeatherClimateProfile", profileKey);
    const auto newProfile = firedodo_weather::parseWeatherClimateProfileKey(profileKey);
    const auto curPreset = firedodo_weather::parseWeatherPresetKey(
        gSavedSettings.getString("WildfireWeatherPreset"));
    if (!firedodo_weather::isWeatherPresetCompatibleWithClimate(curPreset, newProfile))
    {
        const auto safePresetId = firedodo_weather::recommendedPresetForClimate(newProfile, curPreset);
        const auto& safePreset = firedodo_weather::getWeatherPresetParams(safePresetId);
        gSavedSettings.setString("WildfireWeatherPreset", safePreset.key);
        gSavedSettings.setBOOL("WildfireWeatherVisibilityAuto", TRUE);
        gSavedSettings.setF32("WildfireWeatherFogScaleHeight", safePreset.fogScaleHeightM);
        firedodo_weather::globalWeatherDirector().requestTemporalHistoryReset();
    }
    syncControlsFromSettings();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onTempSliderChanged()
{
    if (!mTempCSlider)
    {
        return;
    }
    const F32 cVal = std::clamp<F32>(static_cast<F32>(mTempCSlider->getValue().asReal()), -25.0f, 45.0f);
    gSavedSettings.setBOOL("WildfireWeatherTempAuto", FALSE);
    gSavedSettings.setF32("WildfireWeatherTempC", cVal);
    if (mTempAutoBtn)
    {
        mTempAutoBtn->setToggleState(FALSE);
    }
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onTempAutoClicked()
{
    const bool newAuto = !gSavedSettings.getBOOL("WildfireWeatherTempAuto");
    gSavedSettings.setBOOL("WildfireWeatherTempAuto", newAuto);
    if (!newAuto)
    {
        const auto curSnap = firedodo_weather::readGlobalWeatherSnapshot();
        if (curSnap.active)
        {
            gSavedSettings.setF32("WildfireWeatherTempC", curSnap.temperatureC);
        }
    }
    syncControlsFromSettings();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onTempUnitClicked()
{
    const bool newUnitF = !gSavedSettings.getBOOL("WildfireWeatherTempUnitF");
    gSavedSettings.setBOOL("WildfireWeatherTempUnitF", newUnitF);
    syncControlsFromSettings();
    updateStatusReadout();
}

// Stores the slider that the user has moved, and only that one: the others may show what the weather gives right now.
void LLFloaterPersonalWeather::onSliderParameterChanged(LLUICtrl* moved)
{
    const auto store = [moved](const LLSliderCtrl* slider, const char* setting) {
        if (slider && slider == moved)
        {
            gSavedSettings.setF32(setting, slider->getValueF32());
        }
    };
    store(mEnhEepStrengthSlider, "WildfireEnhancedEepStrength");
    store(mWaterShoreFoamSlider, "WildfireWaterShoreFoamStrength");
    store(mWaterWhitecapSlider, "WildfireWaterWhitecapStrength");
    store(mWaterWaveLengthSlider, "WildfireWaterWaveLengthScale");
    store(mWaterWaveSpeedSlider, "WildfireWaterWaveSpeedScale");
    store(mWaterWaveSteepnessSlider, "WildfireWaterWaveSteepnessScale");
    store(mFogBaseZSlider, "WildfireWeatherFogBaseZ");
    store(mFogScaleHSlider, "WildfireWeatherFogScaleHeight");
    store(mRainScaleSlider, "WildfireWeatherRainScale");
    store(mWetnessScaleSlider, "WildfireWeatherWetnessScale");
    store(mSnowCoverScaleSlider, "WildfireWeatherSnowCoverScale");
    store(mWindScaleSlider, "WildfireWeatherWindScale");
    const bool manualSea = gSavedSettings.getF32("WildfireWaterSeaState") >= 0.0f;
    if (manualSea && mWindScaleSlider && mWindScaleSlider == moved)
    {
        // Moving Wind Strength hands sea control back to Auto so Wind Strength never feels overridden.
        gSavedSettings.setF32("WildfireWaterSeaState", -1.0f);
        if (mWaterSeaAutoBtn)
        {
            mWaterSeaAutoBtn->setToggleState(true);
        }
    }
    store(mTransitionSlider, "WildfireWeatherTransitionSec");
    store(mWeatherAudioVolSlider, "WildfireWeatherAudioVolume");
    store(mFogBankVisSlider, "WildfireWeatherFogBankVisibilityM");
    if (mWaterWaveSlider && mWaterWaveSlider == moved)
    {
        gSavedSettings.setF32("WildfireWaterWaveStrength", firedodo_weather::seaWavesForHeightFactor(mWaterWaveSlider->getValueF32()));
    }
    if (mWindDirSlider && mWindDirSlider == moved)
    {
        const F32 uiWindDir = mWindDirSlider->getValueF32();
        gSavedSettings.setF32("WildfireWeatherWindDirectionDeg", (uiWindDir < 0.0f) ? -1.0f : uiWindDir);
    }
    // Parameter sliders take effect continuously without wiping persistent snow trails,
    // ocean foam, cloud, or volumetric fog history (mode/preset/preview switches still reset).
}

void LLFloaterPersonalWeather::onShelterCheckChanged()
{
    if (!mShelterCheck)
    {
        return;
    }
    gSavedSettings.setBOOL("WildfireWeatherShelterOcclusion", mShelterCheck->get());
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onAvatarWeatherCheckChanged()
{
    if (!mAvatarWeatherCheck)
    {
        return;
    }
    gSavedSettings.setBOOL("WildfireWeatherAvatarSurface", mAvatarWeatherCheck->get());
}

void LLFloaterPersonalWeather::onSurfaceControlsChanged()
{
    if (mFlowingRainCheck)
    {
        gSavedSettings.setBOOL("WildfireWeatherFlowingRain", mFlowingRainCheck->get());
    }
    if (mFlowingRainStrengthSlider)
    {
        gSavedSettings.setF32("WildfireWeatherFlowingRainStrength", static_cast<F32>(mFlowingRainStrengthSlider->getValue().asReal()));
    }
    if (mWindowRainDropsCheck)
    {
        gSavedSettings.setBOOL("WildfireWeatherWindowRainDrops", mWindowRainDropsCheck->get());
    }
    if (mSnowTrailsCheck)
    {
        gSavedSettings.setBOOL("WildfireWeatherSnowTrails", mSnowTrailsCheck->get());
    }
    if (mSnowDepthCmSlider)
    {
        gSavedSettings.setF32("WildfireWeatherSnowDepthCm", static_cast<F32>(mSnowDepthCmSlider->getValue().asReal()));
    }
    if (mSnowTrailQualityCombo)
    {
        const U32 q = (mSnowTrailQualityCombo->getValue().asInteger() >= 1) ? 1u : 0u;
        gSavedSettings.setU32("WildfireWeatherSnowTrailQuality", q);
    }
    if (mTerrainSnowLiftCheck)
    {
        gSavedSettings.setBOOL("WildfireWeatherTerrainSnowLift", mTerrainSnowLiftCheck->get());
    }
    if (mVehAnimeshTracksCheck)
    {
        gSavedSettings.setBOOL("WildfireWeatherVehicleAnimeshTracks", mVehAnimeshTracksCheck->get());
    }
    if (mRainSplashesDripsCheck)
    {
        gSavedSettings.setBOOL("WildfireWeatherRainSplashesAndDrips", mRainSplashesDripsCheck->get());
    }
    if (mSnowSpindriftBreathCheck)
    {
        gSavedSettings.setBOOL("WildfireWeatherSnowSpindriftAndBreath", mSnowSpindriftBreathCheck->get());
    }
    if (mSnowFootstepAudioCheck)
    {
        gSavedSettings.setBOOL("WildfireWeatherSnowFootstepAudio", mSnowFootstepAudioCheck->get());
    }
    if (mKeepSnowCheck)
    {
        gSavedSettings.setBOOL("WildfireWeatherKeepSnow", mKeepSnowCheck->get());
    }
    if (mThermalSurfaceFxCheck)
    {
        gSavedSettings.setBOOL("WildfireWeatherThermalSurfaceFx", mThermalSurfaceFxCheck->get());
    }
    if (mThermalPhaseCouplingCheck)
    {
        gSavedSettings.setBOOL("WildfireWeatherTempPhaseCoupling", mThermalPhaseCouplingCheck->get());
    }
    if (mHeatHazeCheck)
    {
        gSavedSettings.setBOOL("WildfireWeatherHeatHaze", mHeatHazeCheck->get());
    }
    if (mHeatHazeStrengthSlider)
    {
        gSavedSettings.setF32("WildfireWeatherHeatHazeStrength", static_cast<F32>(mHeatHazeStrengthSlider->getValue().asReal()));
    }
    syncControlsFromSettings();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onVolCloudsCheckChanged()
{
    if (!mVolCloudsCheck)
    {
        return;
    }
    gSavedSettings.setBOOL("WildfireWeatherVolumetricClouds", mVolCloudsCheck->get());
    firedodo_weather::globalWeatherDirector().requestTemporalHistoryReset();
}

void LLFloaterPersonalWeather::onWeatherAudioCheckChanged()
{
    if (!mWeatherAudioCheck)
    {
        return;
    }
    gSavedSettings.setBOOL("WildfireWeatherAudioEnabled", mWeatherAudioCheck->get());
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onTriggerLightningClicked()
{
    gSavedSettings.setS32("WildfireWeatherMode", 2);
    firedodo_weather::globalWeatherDirector().requestManualLightning();
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onSnapBaseZToWater()
{
    F32 waterZ = 20.0f;
    if (LLViewerRegion* regionp = gAgent.getRegion())
    {
        waterZ = regionp->getWaterHeight();
    }
    gSavedSettings.setF32("WildfireWeatherFogBaseZ", waterZ + 2.0f);
    firedodo_weather::globalWeatherDirector().requestTemporalHistoryReset();
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onSnapBaseZToCamera()
{
    const LLVector3 camPos = gAgentCamera.getCameraPositionAgent();
    if (camPos.isFinite())
    {
        gSavedSettings.setF32("WildfireWeatherFogBaseZ", camPos.mV[VZ] - 1.5f);
        firedodo_weather::globalWeatherDirector().requestTemporalHistoryReset();
        syncControlsFromSettings();
    }
}

void LLFloaterPersonalWeather::onWindDirAutoClicked()
{
    gSavedSettings.setF32("WildfireWeatherWindDirectionDeg", -1.0f);
    syncControlsFromSettings();
}

// Moving a slider that is on Auto takes it over from the weather. Clicking Auto hands it back, or keeps what it shows.
void LLFloaterPersonalWeather::onVisibilityChanged()
{
    gSavedSettings.setF32("WildfireWeatherVisibilityM", mVisibilitySlider->getValueF32());
    gSavedSettings.setBOOL("WildfireWeatherVisibilityAuto", FALSE);
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onVisibilityAutoClicked()
{
    if (gSavedSettings.getBOOL("WildfireWeatherVisibilityAuto"))
    {
        onVisibilityChanged();
        return;
    }
    gSavedSettings.setBOOL("WildfireWeatherVisibilityAuto", TRUE);
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onWaterSeaChanged()
{
    gSavedSettings.setF32("WildfireWaterSeaState", mWaterSeaSlider->getValueF32());
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onWaterSeaAutoClicked()
{
    const bool wasAuto = gSavedSettings.getF32("WildfireWaterSeaState") < 0.0f;
    gSavedSettings.setF32("WildfireWaterSeaState", wasAuto ? mWaterSeaSlider->getValueF32() : -1.0f);
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onWaterSwellChanged()
{
    gSavedSettings.setF32("WildfireWaterWaveCrossSwell", mWaterWaveCrossSwellSlider->getValueF32());
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onWaterCrossAutoClicked()
{
    const bool wasAuto = gSavedSettings.getF32("WildfireWaterWaveCrossSwell") < 0.0f;
    gSavedSettings.setF32("WildfireWaterWaveCrossSwell", (wasAuto && mWaterWaveCrossSwellSlider) ? mWaterWaveCrossSwellSlider->getValueF32() : -1.0f);
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onWaterRealWavesChanged()
{
    if (mWaterRealWavesCheck->get())
    {
        gSavedSettings.getControl("WildfireWaterGeoWaveScale")->resetToDefault(true);
    }
    else
    {
        gSavedSettings.setF32("WildfireWaterGeoWaveScale", 0.0f);
    }
}

void LLFloaterPersonalWeather::selectWavesTab()
{
    if (LLTabContainer* tabs = findChild<LLTabContainer>("weather_tabs"))
    {
        tabs->selectTabByName("panel_weather_waves");
    }
}

void LLFloaterPersonalWeather::onWaterEnhancedChanged()
{
    if (!mWaterEnhancedCheck)
    {
        return;
    }
    gSavedSettings.setBOOL("WildfireWaterEnhanced", mWaterEnhancedCheck->get());
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onWaterWakesChanged()
{
    if (!mWaterWakesCheck)
    {
        return;
    }
    gSavedSettings.setBOOL("WildfireWaterWakesEnabled", mWaterWakesCheck->get());
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onWaterResetAutoClicked()
{
    for (const char* name : kAdvancedSeaSettings)
    {
        gSavedSettings.getControl(name)->resetToDefault(true);
    }
    gSavedSettings.getControl("WildfireWaterGeoWaveScale")->resetToDefault(true);
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onFogBankToggled()
{
    if (!mFogBankCheck)
    {
        return;
    }
    gSavedSettings.setBOOL("WildfireWeatherFogBankEnabled", mFogBankCheck->get());
    firedodo_weather::globalWeatherDirector().requestTemporalHistoryReset();
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onPlaceFogBankHere()
{
    const LLVector3 camPos = gAgentCamera.getCameraPositionAgent();
    if (camPos.isFinite())
    {
        gSavedSettings.setS32("WildfireWeatherMode", 2);
        gSavedSettings.setBOOL("WildfireWeatherFogBankEnabled", TRUE);
        gSavedSettings.setF32("WildfireWeatherFogBankX", camPos.mV[VX]);
        gSavedSettings.setF32("WildfireWeatherFogBankY", camPos.mV[VY]);
        gSavedSettings.setF32("WildfireWeatherFogBankZ", camPos.mV[VZ]);
        firedodo_weather::globalWeatherDirector().requestTemporalHistoryReset();
        syncControlsFromSettings();
    }
}

void LLFloaterPersonalWeather::onCoastalFrontToggled()
{
    if (!mCoastalFrontCheck)
    {
        return;
    }
    gSavedSettings.setBOOL("WildfireWeatherCoastalFrontEnabled", mCoastalFrontCheck->get());
    if (mCoastalFrontCheck->get())
    {
        firedodo_weather::globalWeatherDirector().restartCoastalFront();
    }
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onStartCoastalFrontHere()
{
    const LLVector3 camPos = gAgentCamera.getCameraPositionAgent();
    if (camPos.isFinite())
    {
        gSavedSettings.setS32("WildfireWeatherMode", 2);
        const std::string curPreset = gSavedSettings.getString("WildfireWeatherPreset");
        const auto curPresetId = firedodo_weather::parseWeatherPresetKey(curPreset);
        const auto& curPresetParams = firedodo_weather::getWeatherPresetParams(curPresetId);
        // V7: Any dry preset (Clear, Partly Cloudy, Overcast, Fog, Mist) has zero rain/snow/hail;
        // switch to Rain when starting a squall so the approaching front visibly precipitates.
        if (curPresetParams.rainRate <= 0.02f && curPresetParams.snowRate <= 0.02f && curPresetParams.hailRate <= 0.02f)
        {
            applyPresetSelection(firedodo_weather::WeatherPresetId::Rain);
        }
        // V7: Align the squall approach direction with active Wind Dir (or current wind vector when Auto).
        F32 headingDeg = gSavedSettings.getF32("WildfireWeatherWindDirectionDeg");
        if (!std::isfinite(headingDeg) || headingDeg < 0.0f)
        {
            const auto snap = firedodo_weather::readGlobalWeatherSnapshot();
            const float wLenSq = snap.windXY[0] * snap.windXY[0] + snap.windXY[1] * snap.windXY[1];
            if (wLenSq > 1e-4f)
            {
                headingDeg = std::atan2(snap.windXY[1], snap.windXY[0]) * 57.2957795f;
                if (headingDeg < 0.0f) headingDeg += 360.0f;
            }
            else
            {
                headingDeg = gSavedSettings.getF32("WildfireWeatherCoastalFrontHeading");
            }
        }
        gSavedSettings.setF32("WildfireWeatherCoastalFrontHeading", headingDeg);
        const F32 rad = headingDeg * 0.017453292519943295f;
        // Anchor 55m upwind of the camera so the squall visually sweeps across the view.
        gSavedSettings.setF32("WildfireWeatherCoastalFrontX", camPos.mV[VX] - std::cos(rad) * 55.0f);
        gSavedSettings.setF32("WildfireWeatherCoastalFrontY", camPos.mV[VY] - std::sin(rad) * 55.0f);
        gSavedSettings.setBOOL("WildfireWeatherCoastalFrontEnabled", TRUE);
        firedodo_weather::globalWeatherDirector().restartCoastalFront();
        syncControlsFromSettings();
    }
}

void LLFloaterPersonalWeather::onPreviewLockedChanged()
{
    if (!mPreviewLockedCheck)
    {
        return;
    }
    const bool locked = mPreviewLockedCheck->get();
    gSavedSettings.setBOOL("WildfireWeatherPreviewLocked", locked);
    firedodo_weather::globalWeatherDirector().requestTemporalHistoryReset();
    syncControlsFromSettings();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onPreviewTimelineChanged()
{
    if (!mPreviewTimelineSlider)
    {
        return;
    }
    const F32 pos01 = static_cast<F32>(mPreviewTimelineSlider->getValue().asReal());
    gSavedSettings.setF32("WildfireWeatherPreviewTimeline", pos01);
    firedodo_weather::globalWeatherDirector().requestTemporalHistoryReset();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onPauseCloudsChanged()
{
    if (!mPauseCloudsCheck)
    {
        return;
    }
    if (mPauseCloudsCheck->get())
    {
        LLEnvironment::instance().pauseCloudScroll();
    }
    else
    {
        LLEnvironment::instance().resumeCloudScroll();
    }
}

void LLFloaterPersonalWeather::onResetSharedEnvironment()
{
    gSavedSettings.setS32("WildfireWeatherMode", 0);
    gSavedSettings.setBOOL("WildfireWeatherScheduleEnabled", FALSE);
    gSavedSettings.setBOOL("WildfireWeatherPreviewLocked", FALSE);
    gSavedSettings.setBOOL("WildfireWeatherFogBankEnabled", FALSE);
    gSavedSettings.setBOOL("WildfireWeatherCoastalFrontEnabled", FALSE);
    firedodo_weather::globalWeatherDirector().resetToSharedEnvironment();
    firedodo_weather::publishGlobalWeatherSnapshot(
        firedodo_weather::globalWeatherDirector().currentSnapshot());
    syncControlsFromSettings();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::loadInitialScheduleIntoEditor()
{
    const std::string savedName = gSavedSettings.getString("WildfireWeatherScheduleName");
    firedodo_weather::WeatherSchedule loaded;
    if (!savedName.empty() && firedodo_weather::loadWeatherScheduleByName(savedName, loaded))
    {
        mEditingSchedule = std::move(loaded);
    }
    else
    {
        mEditingSchedule = firedodo_weather::makeBuiltInWeatherSchedule("Nordic Day");
    }
    const S32 clockMode = std::clamp<S32>(gSavedSettings.getS32("WildfireWeatherScheduleClockMode"), 0, 2);
    mEditingSchedule.clockMode = static_cast<firedodo_weather::WeatherScheduleClockMode>(clockMode);
    mEditingSchedule.cycleHours = std::clamp<F32>(gSavedSettings.getF32("WildfireWeatherScheduleCycleHours"), 0.25f, 24.0f);
    firedodo_weather::normalizeWeatherSchedule(mEditingSchedule);
    firedodo_weather::globalWeatherDirector().setActiveSchedule(mEditingSchedule);

    refreshSavedSchedulesCombo(mEditingSchedule.name);
    if (mScheduleNameEdit)
    {
        mScheduleNameEdit->setText(mEditingSchedule.name);
    }
    refreshScheduleSlotsList(mEditingSchedule.entries.empty() ? -1 : 0);
}

void LLFloaterPersonalWeather::refreshSavedSchedulesCombo(const std::string& selectName)
{
    if (!mScheduleSavedCombo)
    {
        return;
    }
    mScheduleSavedCombo->removeall();
    const auto names = firedodo_weather::listSavedWeatherSchedules();
    for (const auto& name : names)
    {
        mScheduleSavedCombo->add(name, LLSD(name));
    }
    if (!selectName.empty() && mScheduleSavedCombo->selectByValue(LLSD(selectName)))
    {
        return;
    }
    if (!names.empty())
    {
        mScheduleSavedCombo->selectNthItem(0);
    }
}

void LLFloaterPersonalWeather::refreshScheduleSlotsList(int selectRowIndex)
{
    if (!mScheduleSlotsList)
    {
        return;
    }
    mScheduleSlotsList->deleteAllItems();
    for (std::size_t i = 0u; i < mEditingSchedule.entries.size(); ++i)
    {
        const auto& e = mEditingSchedule.entries[i];
        LLSD row;
        row["id"] = static_cast<S32>(i);
        row["columns"][0]["column"] = "col_time";
        row["columns"][0]["value"] = firedodo_weather::formatScheduleDayMinuteHHMM(static_cast<float>(e.startMinute));
        row["columns"][1]["column"] = "col_weather";
        std::string weatherDesc;
        if (e.isRandom)
        {
            if (e.randomPool == firedodo_weather::WeatherRandomPool::CustomMask)
            {
                const std::uint32_t effMask =
                    firedodo_weather::weatherRandomPoolPresetMask(e.randomPool, e.customPresetMask);
                unsigned count = 0u;
                for (unsigned bi = 0u; bi < static_cast<unsigned>(firedodo_weather::WeatherPresetId::Count); ++bi)
                {
                    if ((effMask & (1u << bi)) != 0u) ++count;
                }
                char cBuf[64] = {};
                std::snprintf(cBuf, sizeof(cBuf), "Random: Custom (%u presets)", count);
                weatherDesc = cBuf;
            }
            else
            {
                weatherDesc =
                    std::string("Random: ") + firedodo_weather::weatherRandomPoolDisplayName(e.randomPool);
            }
            char ivBuf[24] = {};
            std::snprintf(ivBuf, sizeof(ivBuf), "%um", static_cast<unsigned>(e.randomIntervalMin));
            row["columns"][2]["column"] = "col_interval";
            row["columns"][2]["value"] = std::string(ivBuf);
        }
        else
        {
            weatherDesc =
                std::string(firedodo_weather::getWeatherPresetParams(e.fixedPreset).displayName);
            row["columns"][2]["column"] = "col_interval";
            row["columns"][2]["value"] = std::string("-");
        }
        if (e.hasTempOverride)
        {
            char tBuf[24] = {};
            std::snprintf(tBuf, sizeof(tBuf), " (%.0fC)", e.targetTempC);
            weatherDesc += tBuf;
        }
        row["columns"][1]["value"] = weatherDesc;
        mScheduleSlotsList->addElement(row, ADD_BOTTOM);
    }

    if (selectRowIndex >= 0 && selectRowIndex < static_cast<int>(mEditingSchedule.entries.size()))
    {
        mScheduleSlotsList->selectByID(LLSD(static_cast<S32>(selectRowIndex)));
        onScheduleSlotSelected();
    }
    else if (!mEditingSchedule.entries.empty())
    {
        mScheduleSlotsList->selectByID(LLSD(0));
        onScheduleSlotSelected();
    }
}

void LLFloaterPersonalWeather::syncScheduleControlsFromState()
{
    const bool schedEnabled = gSavedSettings.getBOOL("WildfireWeatherScheduleEnabled");
    const S32 clockMode = std::clamp<S32>(gSavedSettings.getS32("WildfireWeatherScheduleClockMode"), 0, 2);
    const F32 cycleHours = std::clamp<F32>(gSavedSettings.getF32("WildfireWeatherScheduleCycleHours"), 0.25f, 24.0f);
    const bool isLocalCycle = (clockMode == 1);
    const bool isRandomSlot = mSlotRandomCheck ? static_cast<bool>(mSlotRandomCheck->get()) : false;

    if (mScheduleEnabledCheck)
    {
        mScheduleEnabledCheck->set(schedEnabled);
    }
    if (mScheduleRollNowBtn)
    {
        mScheduleRollNowBtn->setEnabled(schedEnabled);
    }
    if (mScheduleClockCombo)
    {
        mScheduleClockCombo->setValue(LLSD(clockMode));
    }
    if (mScheduleCycleHoursSlider)
    {
        mScheduleCycleHoursSlider->setValue(cycleHours);
        mScheduleCycleHoursSlider->setEnabled(isLocalCycle);
    }
    if (mScheduleDeleteBtn && mScheduleSavedCombo)
    {
        const std::string selName = mScheduleSavedCombo->getValue().asString();
        mScheduleDeleteBtn->setEnabled(firedodo_weather::isSavedUserWeatherSchedule(selName));
    }
    if (mSlotPresetCombo)
    {
        mSlotPresetCombo->setEnabled(!isRandomSlot);
    }
    if (mSlotPoolCombo)
    {
        mSlotPoolCombo->setEnabled(isRandomSlot);
    }
    if (mSlotTempCSpin)
    {
        const bool slotTempOn = mSlotTempCheck ? static_cast<bool>(mSlotTempCheck->get()) : false;
        mSlotTempCSpin->setEnabled(slotTempOn);
    }
    const bool isCustomPool = isRandomSlot && mSlotPoolCombo &&
        (firedodo_weather::parseWeatherRandomPoolKey(mSlotPoolCombo->getValue().asString()) ==
         firedodo_weather::WeatherRandomPool::CustomMask);
    if (mSlotRandomIntervalSlider)
    {
        mSlotRandomIntervalSlider->setEnabled(isRandomSlot);
    }
    for (LLCheckBoxCtrl* chk : mCustomPoolChecks)
    {
        if (chk)
        {
            chk->setEnabled(isCustomPool);
        }
    }
    if (mSlotJumpCycleBtn)
    {
        const bool hasSel = mScheduleSlotsList && (mScheduleSlotsList->getFirstSelected() != nullptr);
        mSlotJumpCycleBtn->setEnabled(isLocalCycle && hasSel);
    }
    if (mSlotRemoveBtn)
    {
        const bool hasSel = mScheduleSlotsList && (mScheduleSlotsList->getFirstSelected() != nullptr);
        mSlotRemoveBtn->setEnabled(hasSel);
    }
}

void LLFloaterPersonalWeather::pushEditingScheduleLive()
{
    mEditingSchedule.clockMode = static_cast<firedodo_weather::WeatherScheduleClockMode>(
        std::clamp<S32>(gSavedSettings.getS32("WildfireWeatherScheduleClockMode"), 0, 2));
    mEditingSchedule.cycleHours = std::clamp<F32>(
        gSavedSettings.getF32("WildfireWeatherScheduleCycleHours"), 0.25f, 24.0f);
    firedodo_weather::normalizeWeatherSchedule(mEditingSchedule);
    firedodo_weather::globalWeatherDirector().setActiveSchedule(mEditingSchedule);
}

void LLFloaterPersonalWeather::onScheduleEnabledChanged()
{
    if (!mScheduleEnabledCheck)
    {
        return;
    }
    const bool enable = static_cast<bool>(mScheduleEnabledCheck->get());
    gSavedSettings.setBOOL("WildfireWeatherScheduleEnabled", enable);
    if (enable)
    {
        gSavedSettings.setS32("WildfireWeatherMode", 2);
        gSavedSettings.setBOOL("WildfireWeatherPreviewLocked", FALSE);
        gSavedSettings.setBOOL("WildfireWeatherCoastalFrontEnabled", FALSE);
        pushEditingScheduleLive();
        firedodo_weather::globalWeatherDirector().requestTemporalHistoryReset();
    }
    syncControlsFromSettings();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onScheduleRollNowClicked()
{
    gSavedSettings.setS32("WildfireWeatherMode", 2);
    gSavedSettings.setBOOL("WildfireWeatherScheduleEnabled", TRUE);
    gSavedSettings.setBOOL("WildfireWeatherPreviewLocked", FALSE);
    pushEditingScheduleLive();
    // V21: Check whether the active slot is actually Random before claiming weather was rolled.
    const auto curSnap = firedodo_weather::globalWeatherDirector().currentSnapshot();
    bool activeIsRandom = curSnap.scheduleActive ? curSnap.scheduleIsRandomSlot : false;
    if (!curSnap.scheduleActive && !mEditingSchedule.entries.empty())
    {
        S32 selIdx = 0;
        if (mScheduleSlotsList)
        {
            if (LLScrollListItem* item = mScheduleSlotsList->getFirstSelected())
            {
                const S32 idx = item->getValue().asInteger();
                if (idx >= 0 && static_cast<std::size_t>(idx) < mEditingSchedule.entries.size())
                {
                    selIdx = idx;
                }
            }
        }
        activeIsRandom = mEditingSchedule.entries[static_cast<std::size_t>(selIdx)].isRandom;
    }
    if (activeIsRandom)
    {
        firedodo_weather::globalWeatherDirector().requestScheduleRandomRollNow();
        mScheduleToastText = "Rolled new random weather for active Random slot.";
    }
    else
    {
        mScheduleToastText = "Active slot is fixed (not Random) - select or enable a Random slot to roll.";
    }
    mScheduleToastExpireSec = LLTimer::getElapsedSeconds() + 3.5;
    syncControlsFromSettings();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onScheduleClockModeChanged()
{
    if (!mScheduleClockCombo)
    {
        return;
    }
    const S32 mode = std::clamp<S32>(mScheduleClockCombo->getValue().asInteger(), 0, 2);
    gSavedSettings.setS32("WildfireWeatherScheduleClockMode", mode);
    pushEditingScheduleLive();
    syncScheduleControlsFromState();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onScheduleCycleHoursChanged()
{
    if (!mScheduleCycleHoursSlider)
    {
        return;
    }
    const F32 hrs = std::clamp<F32>(static_cast<F32>(mScheduleCycleHoursSlider->getValue().asReal()), 0.25f, 24.0f);
    gSavedSettings.setF32("WildfireWeatherScheduleCycleHours", hrs);
    pushEditingScheduleLive();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onScheduleSavedSelected()
{
    syncScheduleControlsFromState();
}

void LLFloaterPersonalWeather::onScheduleLoadClicked()
{
    if (!mScheduleSavedCombo)
    {
        return;
    }
    const std::string chosen = mScheduleSavedCombo->getValue().asString();
    if (chosen.empty())
    {
        return;
    }
    firedodo_weather::WeatherSchedule loaded;
    if (!firedodo_weather::loadWeatherScheduleByName(chosen, loaded))
    {
        mScheduleToastText = "Could not load schedule '" + chosen + "'.";
        mScheduleToastExpireSec = LLTimer::getElapsedSeconds() + 4.0;
        return;
    }
    mEditingSchedule = std::move(loaded);
    gSavedSettings.setString("WildfireWeatherScheduleName", mEditingSchedule.name);
    gSavedSettings.setS32("WildfireWeatherScheduleClockMode", static_cast<S32>(mEditingSchedule.clockMode));
    gSavedSettings.setF32("WildfireWeatherScheduleCycleHours", mEditingSchedule.cycleHours);
    if (mScheduleNameEdit)
    {
        mScheduleNameEdit->setText(mEditingSchedule.name);
    }
    firedodo_weather::globalWeatherDirector().setActiveSchedule(mEditingSchedule);
    refreshScheduleSlotsList(mEditingSchedule.entries.empty() ? -1 : 0);
    mScheduleToastText = "Loaded schedule '" + mEditingSchedule.name + "'.";
    mScheduleToastExpireSec = LLTimer::getElapsedSeconds() + 3.5;
    syncScheduleControlsFromState();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onScheduleSaveClicked()
{
    std::string saveName = mScheduleNameEdit ? mScheduleNameEdit->getText() : mEditingSchedule.name;
    // Trim leading/trailing whitespace
    while (!saveName.empty() && (saveName.front() == ' ' || saveName.front() == '\t')) saveName.erase(saveName.begin());
    while (!saveName.empty() && (saveName.back() == ' ' || saveName.back() == '\t')) saveName.pop_back();
    if (saveName.empty())
    {
        saveName = "My Weather Schedule";
    }
    mEditingSchedule.name = saveName;
    if (mScheduleNameEdit)
    {
        mScheduleNameEdit->setText(saveName);
    }
    pushEditingScheduleLive();

    std::string err;
    if (firedodo_weather::saveWeatherScheduleToUserSettings(mEditingSchedule, &err))
    {
        gSavedSettings.setString("WildfireWeatherScheduleName", mEditingSchedule.name);
        refreshSavedSchedulesCombo(mEditingSchedule.name);
        mScheduleToastText = "Saved '" + mEditingSchedule.name + "' to user_settings/weather_schedules/.";
    }
    else
    {
        mScheduleToastText = "Save failed: " + err;
    }
    mScheduleToastExpireSec = LLTimer::getElapsedSeconds() + 4.5;
    syncScheduleControlsFromState();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onScheduleDeleteClicked()
{
    if (!mScheduleSavedCombo)
    {
        return;
    }
    const std::string target = mScheduleSavedCombo->getValue().asString();
    if (target.empty() || !firedodo_weather::isSavedUserWeatherSchedule(target))
    {
        mScheduleToastText = "Built-in templates cannot be deleted.";
        mScheduleToastExpireSec = LLTimer::getElapsedSeconds() + 3.5;
        return;
    }
    if (firedodo_weather::deleteSavedWeatherSchedule(target))
    {
        mScheduleToastText = "Deleted saved schedule '" + target + "'.";
        refreshSavedSchedulesCombo("Nordic Day");
    }
    else
    {
        mScheduleToastText = "Could not delete '" + target + "'.";
    }
    mScheduleToastExpireSec = LLTimer::getElapsedSeconds() + 4.0;
    syncScheduleControlsFromState();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onScheduleNewClicked()
{
    mEditingSchedule = firedodo_weather::WeatherSchedule{};
    mEditingSchedule.name = "My Day";
    mEditingSchedule.clockMode = static_cast<firedodo_weather::WeatherScheduleClockMode>(
        std::clamp<S32>(gSavedSettings.getS32("WildfireWeatherScheduleClockMode"), 0, 2));
    mEditingSchedule.cycleHours = std::clamp<F32>(
        gSavedSettings.getF32("WildfireWeatherScheduleCycleHours"), 0.25f, 24.0f);
    mEditingSchedule.entries = {
        {360u,  false, firedodo_weather::WeatherPresetId::Fog,   firedodo_weather::WeatherRandomPool::NordicCoast, 0x1FFFu, 15u},
        {540u,  true,  firedodo_weather::WeatherPresetId::Clear, firedodo_weather::WeatherRandomPool::NordicCoast, 0x1FFFu, 15u},
        {1080u, false, firedodo_weather::WeatherPresetId::Clear, firedodo_weather::WeatherRandomPool::NordicCoast, 0x1FFFu, 15u},
    };
    if (mScheduleNameEdit)
    {
        mScheduleNameEdit->setText(mEditingSchedule.name);
    }
    pushEditingScheduleLive();
    refreshScheduleSlotsList(0);
    mScheduleToastText = "Created new starter schedule (edit slots and click Save).";
    mScheduleToastExpireSec = LLTimer::getElapsedSeconds() + 4.0;
    syncScheduleControlsFromState();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onScheduleSlotSelected()
{
    if (!mScheduleSlotsList)
    {
        return;
    }
    LLScrollListItem* item = mScheduleSlotsList->getFirstSelected();
    if (!item)
    {
        syncScheduleControlsFromState();
        return;
    }
    const S32 idx = item->getValue().asInteger();
    if (idx < 0 || static_cast<std::size_t>(idx) >= mEditingSchedule.entries.size())
    {
        syncScheduleControlsFromState();
        return;
    }
    const auto& e = mEditingSchedule.entries[static_cast<std::size_t>(idx)];
    if (mSlotHourSpin)
    {
        mSlotHourSpin->setValue(static_cast<S32>(e.startMinute / 60u));
    }
    if (mSlotMinuteSpin)
    {
        mSlotMinuteSpin->setValue(static_cast<S32>(e.startMinute % 60u));
    }
    if (mSlotRandomCheck)
    {
        mSlotRandomCheck->set(e.isRandom);
    }
    if (mSlotTempCheck)
    {
        mSlotTempCheck->set(e.hasTempOverride);
    }
    if (mSlotTempCSpin)
    {
        mSlotTempCSpin->setValue(static_cast<F32>(e.targetTempC));
    }
    if (mSlotPresetCombo)
    {
        mSlotPresetCombo->setValue(LLSD(firedodo_weather::weatherPresetKey(e.fixedPreset)));
    }
    if (mSlotPoolCombo)
    {
        mSlotPoolCombo->setValue(LLSD(firedodo_weather::weatherRandomPoolKey(e.randomPool)));
    }
    if (mSlotRandomIntervalSlider)
    {
        mSlotRandomIntervalSlider->setValue(static_cast<F32>(e.randomIntervalMin));
    }
    const std::uint32_t previewMask =
        firedodo_weather::weatherRandomPoolPresetMask(e.randomPool, e.customPresetMask);
    for (std::size_t ci = 0u; ci < mCustomPoolChecks.size(); ++ci)
    {
        if (mCustomPoolChecks[ci])
        {
            mCustomPoolChecks[ci]->set((previewMask & (1u << ci)) != 0u);
        }
    }
    syncScheduleControlsFromState();
}

void LLFloaterPersonalWeather::onSlotRandomCheckChanged()
{
    syncScheduleControlsFromState();
}

void LLFloaterPersonalWeather::onSlotTempCheckChanged()
{
    syncScheduleControlsFromState();
}

void LLFloaterPersonalWeather::onSlotPoolComboChanged()
{
    if (mSlotPoolCombo)
    {
        const auto pool = firedodo_weather::parseWeatherRandomPoolKey(mSlotPoolCombo->getValue().asString());
        if (pool != firedodo_weather::WeatherRandomPool::CustomMask)
        {
            const std::uint32_t mask = firedodo_weather::weatherRandomPoolPresetMask(pool, 0x1FFFu);
            for (std::size_t ci = 0u; ci < mCustomPoolChecks.size(); ++ci)
            {
                if (mCustomPoolChecks[ci])
                {
                    mCustomPoolChecks[ci]->set((mask & (1u << ci)) != 0u);
                }
            }
        }
    }
    syncScheduleControlsFromState();
}

void LLFloaterPersonalWeather::onSlotAddUpdateClicked()
{
    const S32 hh = mSlotHourSpin ? std::clamp<S32>(mSlotHourSpin->getValue().asInteger(), 0, 23) : 6;
    const S32 mm = mSlotMinuteSpin ? std::clamp<S32>(mSlotMinuteSpin->getValue().asInteger(), 0, 59) : 0;
    const std::uint16_t startMin = static_cast<std::uint16_t>(hh * 60 + mm);

    firedodo_weather::WeatherScheduleEntry entry{};
    entry.startMinute = startMin;
    entry.isRandom = mSlotRandomCheck ? static_cast<bool>(mSlotRandomCheck->get()) : false;
    entry.fixedPreset = mSlotPresetCombo
        ? firedodo_weather::parseWeatherPresetKey(mSlotPresetCombo->getValue().asString())
        : firedodo_weather::WeatherPresetId::Clear;
    entry.randomPool = mSlotPoolCombo
        ? firedodo_weather::parseWeatherRandomPoolKey(mSlotPoolCombo->getValue().asString())
        : firedodo_weather::WeatherRandomPool::NordicCoast;
    std::uint32_t customMask = 0u;
    for (std::size_t ci = 0u; ci < mCustomPoolChecks.size(); ++ci)
    {
        if (mCustomPoolChecks[ci] && mCustomPoolChecks[ci]->get())
        {
            customMask |= (1u << ci);
        }
    }
    entry.customPresetMask = (customMask != 0u) ? customMask : 1u;
    entry.randomIntervalMin = mSlotRandomIntervalSlider
        ? static_cast<std::uint16_t>(std::clamp<S32>(static_cast<S32>(mSlotRandomIntervalSlider->getValue().asReal() + 0.5), 1, 180))
        : 15u;
    entry.hasTempOverride = mSlotTempCheck ? static_cast<bool>(mSlotTempCheck->get()) : false;
    entry.targetTempC = mSlotTempCSpin
        ? std::clamp<F32>(static_cast<F32>(mSlotTempCSpin->getValue().asReal()), -25.0f, 45.0f)
        : 16.0f;

    mEditingSchedule.entries.push_back(entry);
    pushEditingScheduleLive();

    int newIdx = -1;
    for (std::size_t i = 0u; i < mEditingSchedule.entries.size(); ++i)
    {
        if (mEditingSchedule.entries[i].startMinute == startMin)
        {
            newIdx = static_cast<int>(i);
            break;
        }
    }
    refreshScheduleSlotsList(newIdx);
    mScheduleToastText = "Updated slot at " + firedodo_weather::formatScheduleDayMinuteHHMM(static_cast<float>(startMin)) + " (click Save to keep).";
    mScheduleToastExpireSec = LLTimer::getElapsedSeconds() + 3.5;
    syncScheduleControlsFromState();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onSlotRemoveClicked()
{
    if (!mScheduleSlotsList)
    {
        return;
    }
    LLScrollListItem* item = mScheduleSlotsList->getFirstSelected();
    if (!item)
    {
        return;
    }
    const S32 idx = item->getValue().asInteger();
    if (idx < 0 || static_cast<std::size_t>(idx) >= mEditingSchedule.entries.size())
    {
        return;
    }
    mEditingSchedule.entries.erase(mEditingSchedule.entries.begin() + idx);
    pushEditingScheduleLive();
    const int nextSel = mEditingSchedule.entries.empty()
        ? -1
        : std::min<int>(idx, static_cast<int>(mEditingSchedule.entries.size()) - 1);
    refreshScheduleSlotsList(nextSel);
    syncScheduleControlsFromState();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onSlotJumpCycleClicked()
{
    if (!mScheduleSlotsList)
    {
        return;
    }
    LLScrollListItem* item = mScheduleSlotsList->getFirstSelected();
    if (!item)
    {
        return;
    }
    const S32 idx = item->getValue().asInteger();
    if (idx < 0 || static_cast<std::size_t>(idx) >= mEditingSchedule.entries.size())
    {
        return;
    }
    const float targetMin = static_cast<float>(mEditingSchedule.entries[static_cast<std::size_t>(idx)].startMinute);
    gSavedSettings.setS32("WildfireWeatherMode", 2);
    gSavedSettings.setBOOL("WildfireWeatherScheduleEnabled", TRUE);
    gSavedSettings.setS32("WildfireWeatherScheduleClockMode", 1);
    gSavedSettings.setBOOL("WildfireWeatherPreviewLocked", FALSE);
    pushEditingScheduleLive();
    firedodo_weather::globalWeatherDirector().jumpLocalCycleToMinute(targetMin);
    mScheduleToastText = "Jumped Compressed Cycle to " + firedodo_weather::formatScheduleDayMinuteHHMM(targetMin) + ".";
    mScheduleToastExpireSec = LLTimer::getElapsedSeconds() + 3.5;
    syncControlsFromSettings();
    updateStatusReadout();
}

void LLFloaterPersonalWeather::onSlotClearClicked()
{
    mEditingSchedule.entries.clear();
    pushEditingScheduleLive();
    refreshScheduleSlotsList(-1);
    mScheduleToastText = "Cleared all schedule slots.";
    mScheduleToastExpireSec = LLTimer::getElapsedSeconds() + 3.0;
    syncScheduleControlsFromState();
    updateStatusReadout();
}
