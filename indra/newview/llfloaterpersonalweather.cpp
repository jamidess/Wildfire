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
#include "llradiogroup.h"
#include "llscrolllistctrl.h"
#include "llsliderctrl.h"
#include "llspinctrl.h"
#include "lltextbox.h"
#include "lltimer.h"
#include "llviewercontrol.h"
#include "llviewerregion.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

LLFloaterPersonalWeather::LLFloaterPersonalWeather(const LLSD& key)
    : LLFloater(key)
{
}

bool LLFloaterPersonalWeather::postBuild()
{
    mModeRadio = getChild<LLRadioGroup>("weather_mode_radio");
    mEnhEepStrengthSlider = getChild<LLSliderCtrl>("slider_enh_eep_strength");
    mWaterWaveSlider = getChild<LLSliderCtrl>("slider_water_wave_strength");
    mWaterGeoWaveSlider = getChild<LLSliderCtrl>("slider_water_geo_wave_scale");
    mWaterShoreFoamSlider = getChild<LLSliderCtrl>("slider_water_shore_foam");
    mWaterWaveLengthSlider = findChild<LLSliderCtrl>("slider_water_wave_length");
    mWaterWaveSpeedSlider = findChild<LLSliderCtrl>("slider_water_wave_speed");
    mWaterWaveSteepnessSlider = findChild<LLSliderCtrl>("slider_water_wave_steepness");
    mWaterWaveCrossSwellSlider = findChild<LLSliderCtrl>("slider_water_wave_cross_swell");
    mWaterWaveGroupSlider = findChild<LLSliderCtrl>("slider_water_wave_groups");
    mWaterCrossAutoBtn = findChild<LLButton>("btn_water_cross_auto");
    mWaterGroupsAutoBtn = findChild<LLButton>("btn_water_groups_auto");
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
    mVisibilitySlider = getChild<LLSliderCtrl>("slider_visibility");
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

    auto bindSlider = [this](LLSliderCtrl* s) {
        if (s)
        {
            s->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSliderParameterChanged(); });
        }
    };
    bindSlider(mEnhEepStrengthSlider);
    bindSlider(mWaterWaveSlider);
    bindSlider(mWaterGeoWaveSlider);
    bindSlider(mWaterShoreFoamSlider);
    bindSlider(mWaterWaveLengthSlider);
    bindSlider(mWaterWaveSpeedSlider);
    bindSlider(mWaterWaveSteepnessSlider);
    bindSlider(mWaterWaveCrossSwellSlider);
    bindSlider(mWaterWaveGroupSlider);
    bindSlider(mVisibilitySlider);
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

    if (mShelterCheck)
    {
        mShelterCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onShelterCheckChanged(); });
    }
    if (mAvatarWeatherCheck)
    {
        mAvatarWeatherCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onAvatarWeatherCheckChanged(); });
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
    if (mWaterGroupsAutoBtn)
    {
        mWaterGroupsAutoBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onWaterGroupsAutoClicked(); });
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
    return true;
}

void LLFloaterPersonalWeather::onOpen(const LLSD& key)
{
    LLFloater::onOpen(key);
    refreshSavedSchedulesCombo(mEditingSchedule.name);
    syncControlsFromSettings();
    updateStatusReadout();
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
    const auto& presetParams = firedodo_weather::getWeatherPresetParams(presetId);

    if (mModeRadio)
    {
        mModeRadio->setSelectedIndex(rawMode);
    }
    if (mEnhEepStrengthSlider)
    {
        mEnhEepStrengthSlider->setValue(gSavedSettings.getF32("WildfireEnhancedEepStrength"));
        mEnhEepStrengthSlider->setEnabled(enhancedActive);
    }
    if (mWaterWaveSlider)
    {
        mWaterWaveSlider->setValue(gSavedSettings.getF32("WildfireWaterWaveStrength"));
        mWaterWaveSlider->setEnabled(enhancedActive || personalActive);
    }
    if (mWaterGeoWaveSlider)
    {
        mWaterGeoWaveSlider->setValue(gSavedSettings.getF32("WildfireWaterGeoWaveScale"));
        mWaterGeoWaveSlider->setEnabled(enhancedActive || personalActive);
    }
    if (mWaterShoreFoamSlider)
    {
        mWaterShoreFoamSlider->setValue(gSavedSettings.getF32("WildfireWaterShoreFoamStrength"));
        mWaterShoreFoamSlider->setEnabled(enhancedActive || personalActive);
    }
    const bool wavesUiEnabled = (enhancedActive || personalActive);
    if (mWaterWaveLengthSlider)
    {
        mWaterWaveLengthSlider->setValue(gSavedSettings.getF32("WildfireWaterWaveLengthScale"));
        mWaterWaveLengthSlider->setEnabled(wavesUiEnabled);
    }
    if (mWaterWaveSpeedSlider)
    {
        mWaterWaveSpeedSlider->setValue(gSavedSettings.getF32("WildfireWaterWaveSpeedScale"));
        mWaterWaveSpeedSlider->setEnabled(wavesUiEnabled);
    }
    if (mWaterWaveSteepnessSlider)
    {
        mWaterWaveSteepnessSlider->setValue(gSavedSettings.getF32("WildfireWaterWaveSteepnessScale"));
        mWaterWaveSteepnessSlider->setEnabled(wavesUiEnabled);
    }
    if (mWaterWaveCrossSwellSlider)
    {
        mWaterWaveCrossSwellSlider->setValue(gSavedSettings.getF32("WildfireWaterWaveCrossSwell"));
        mWaterWaveCrossSwellSlider->setEnabled(wavesUiEnabled);
    }
    if (mWaterWaveGroupSlider)
    {
        mWaterWaveGroupSlider->setValue(gSavedSettings.getF32("WildfireWaterWaveGroupStrength"));
        mWaterWaveGroupSlider->setEnabled(wavesUiEnabled);
    }
    if (mWaterCrossAutoBtn) mWaterCrossAutoBtn->setEnabled(wavesUiEnabled);
    if (mWaterGroupsAutoBtn) mWaterGroupsAutoBtn->setEnabled(wavesUiEnabled);
    if (mWaterResetAutoBtn) mWaterResetAutoBtn->setEnabled(wavesUiEnabled);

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

    const F32 visOverride = gSavedSettings.getF32("WildfireWeatherVisibilityM");
    const F32 displayVis = (visOverride > 1.0f) ? visOverride : presetParams.fogVisibilityM;
    if (mVisibilitySlider)
    {
        mVisibilitySlider->setValue(displayVis);
        mVisibilitySlider->setEnabled(personalActive && presetId != firedodo_weather::WeatherPresetId::Clear);
    }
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
        mWindDirSlider->setValue(gSavedSettings.getF32("WildfireWeatherWindDirectionDeg"));
        mWindDirSlider->setEnabled(enhancedActive || personalActive);
    }
    if (mTransitionSlider)
    {
        mTransitionSlider->setValue(gSavedSettings.getF32("WildfireWeatherTransitionSec"));
        mTransitionSlider->setEnabled(personalActive && !gSavedSettings.getBOOL("WildfireWeatherPreviewLocked"));
    }
    if (mShelterCheck)
    {
        mShelterCheck->set(gSavedSettings.getBOOL("WildfireWeatherShelterOcclusion"));
        mShelterCheck->setEnabled(personalActive);
    }
    if (mAvatarWeatherCheck)
    {
        mAvatarWeatherCheck->set(gSavedSettings.getBOOL("WildfireWeatherAvatarSurface"));
        mAvatarWeatherCheck->setEnabled(personalActive);
    }
    if (mVolCloudsCheck)
    {
        mVolCloudsCheck->set(gSavedSettings.getBOOL("WildfireWeatherVolumetricClouds"));
        mVolCloudsCheck->setEnabled(enhancedActive || personalActive);
    }
    const bool audioEnabled = gSavedSettings.getBOOL("WildfireWeatherAudioEnabled");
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
    syncScheduleControlsFromState();
}

void LLFloaterPersonalWeather::updateStatusReadout()
{
    const auto snap = firedodo_weather::readGlobalWeatherSnapshot();
    if (mStatusPhaseText)
    {
        if (snap.enhancedEepActive)
        {
            char buf[160] = {};
            std::snprintf(
                buf, sizeof(buf),
                "Mode: Enhanced EEP (Strength: %d%% | Water Waves: %d%%)",
                static_cast<int>(snap.enhancedEepStrength * 100.0f + 0.5f),
                static_cast<int>(snap.waterWaveStrength * 100.0f + 0.5f));
            mStatusPhaseText->setText(std::string(buf));
        }
        else if (!snap.active)
        {
            mStatusPhaseText->setText(std::string("Mode: Shared Environment (EEP Default)"));
        }
        else
        {
            const auto& p = firedodo_weather::getWeatherPresetParams(snap.targetPreset);
            char buf[224] = {};
            std::snprintf(
                buf, sizeof(buf), "Preset: %s | Phase: %s (%d%%)%s%s%s",
                p.displayName,
                firedodo_weather::weatherPhaseDisplayName(snap.phase),
                static_cast<int>(snap.phaseProgress * 100.0f + 0.5f),
                snap.scheduleActive ? " | Schedule" : "",
                snap.fogBankActive ? " | Bank" : "",
                snap.coastalFrontActive ? " | Squall Front" : "");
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
        if (!snap.active && !snap.enhancedEepActive)
        {
            mWavesStatus1Text->setText(std::string("Active: Flat water (Shared Environment)"));
            mWavesStatus2Text->setText(std::string("Bands (Long/Mid/Chop): - | Cross: - | Sets: -"));
        }
        else if (snap.waterWaveStrength <= 1e-3f)
        {
            mWavesStatus1Text->setText(std::string("Active: Flat water (Water Waves = 0.00)"));
            mWavesStatus2Text->setText(std::string("Bands (Long/Mid/Chop): 0.00 / 0.00 / 0.00"));
        }
        else
        {
            char w1[224] = {};
            std::snprintf(
                w1, sizeof(w1),
                "Effective: Length %.2fx | Pace %.2fx | Steep %.2f | Swell %d%%",
                snap.waterWaveEffLengthScale,
                snap.waterWaveEffSpeedScale,
                snap.waterWaveSteepness,
                static_cast<int>(snap.waterWaveSwellEnergy * 100.0f + 0.5f));
            mWavesStatus1Text->setText(std::string(w1));

            char w2[224] = {};
            std::snprintf(
                w2, sizeof(w2),
                "Bands (L/M/C): %.2f / %.2f / %.2f | Cross %d%% | Sets %d%%",
                snap.waterWaveLongWeight,
                snap.waterWaveMidWeight,
                snap.waterWaveChopWeight,
                static_cast<int>(snap.waterWaveCrossSwell * 100.0f + 0.5f),
                static_cast<int>(snap.waterWaveGroupStrength * 100.0f + 0.5f));
            mWavesStatus2Text->setText(std::string(w2));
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
    gSavedSettings.setF32("WildfireWeatherVisibilityM", preset.fogVisibilityM);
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
    gSavedSettings.setString("WildfireWeatherClimateProfile", mProfileCombo->getValue().asString());
    firedodo_weather::globalWeatherDirector().requestTemporalHistoryReset();
}

void LLFloaterPersonalWeather::onSliderParameterChanged()
{
    if (mEnhEepStrengthSlider)
    {
        gSavedSettings.setF32("WildfireEnhancedEepStrength", static_cast<F32>(mEnhEepStrengthSlider->getValue().asReal()));
    }
    if (mWaterWaveSlider)
    {
        gSavedSettings.setF32("WildfireWaterWaveStrength", static_cast<F32>(mWaterWaveSlider->getValue().asReal()));
    }
    if (mWaterGeoWaveSlider)
    {
        gSavedSettings.setF32("WildfireWaterGeoWaveScale", static_cast<F32>(mWaterGeoWaveSlider->getValue().asReal()));
    }
    if (mWaterShoreFoamSlider)
    {
        gSavedSettings.setF32("WildfireWaterShoreFoamStrength", static_cast<F32>(mWaterShoreFoamSlider->getValue().asReal()));
    }
    if (mWaterWaveLengthSlider)
    {
        gSavedSettings.setF32("WildfireWaterWaveLengthScale", static_cast<F32>(mWaterWaveLengthSlider->getValue().asReal()));
    }
    if (mWaterWaveSpeedSlider)
    {
        gSavedSettings.setF32("WildfireWaterWaveSpeedScale", static_cast<F32>(mWaterWaveSpeedSlider->getValue().asReal()));
    }
    if (mWaterWaveSteepnessSlider)
    {
        gSavedSettings.setF32("WildfireWaterWaveSteepnessScale", static_cast<F32>(mWaterWaveSteepnessSlider->getValue().asReal()));
    }
    if (mWaterWaveCrossSwellSlider)
    {
        gSavedSettings.setF32("WildfireWaterWaveCrossSwell", static_cast<F32>(mWaterWaveCrossSwellSlider->getValue().asReal()));
    }
    if (mWaterWaveGroupSlider)
    {
        gSavedSettings.setF32("WildfireWaterWaveGroupStrength", static_cast<F32>(mWaterWaveGroupSlider->getValue().asReal()));
    }
    if (mVisibilitySlider)
    {
        gSavedSettings.setF32("WildfireWeatherVisibilityM", static_cast<F32>(mVisibilitySlider->getValue().asReal()));
    }
    if (mFogBaseZSlider)
    {
        gSavedSettings.setF32("WildfireWeatherFogBaseZ", static_cast<F32>(mFogBaseZSlider->getValue().asReal()));
    }
    if (mFogScaleHSlider)
    {
        gSavedSettings.setF32("WildfireWeatherFogScaleHeight", static_cast<F32>(mFogScaleHSlider->getValue().asReal()));
    }
    if (mRainScaleSlider)
    {
        gSavedSettings.setF32("WildfireWeatherRainScale", static_cast<F32>(mRainScaleSlider->getValue().asReal()));
    }
    if (mWetnessScaleSlider)
    {
        gSavedSettings.setF32("WildfireWeatherWetnessScale", static_cast<F32>(mWetnessScaleSlider->getValue().asReal()));
    }
    if (mSnowCoverScaleSlider)
    {
        gSavedSettings.setF32("WildfireWeatherSnowCoverScale", static_cast<F32>(mSnowCoverScaleSlider->getValue().asReal()));
    }
    if (mWindScaleSlider)
    {
        gSavedSettings.setF32("WildfireWeatherWindScale", static_cast<F32>(mWindScaleSlider->getValue().asReal()));
    }
    if (mWindDirSlider)
    {
        gSavedSettings.setF32("WildfireWeatherWindDirectionDeg", static_cast<F32>(mWindDirSlider->getValue().asReal()));
    }
    if (mTransitionSlider)
    {
        gSavedSettings.setF32("WildfireWeatherTransitionSec", static_cast<F32>(mTransitionSlider->getValue().asReal()));
    }
    if (mWeatherAudioVolSlider)
    {
        gSavedSettings.setF32("WildfireWeatherAudioVolume", static_cast<F32>(mWeatherAudioVolSlider->getValue().asReal()));
    }
    if (mFogBankVisSlider)
    {
        gSavedSettings.setF32("WildfireWeatherFogBankVisibilityM", static_cast<F32>(mFogBankVisSlider->getValue().asReal()));
    }
    firedodo_weather::globalWeatherDirector().requestTemporalHistoryReset();
}

void LLFloaterPersonalWeather::onShelterCheckChanged()
{
    if (!mShelterCheck)
    {
        return;
    }
    gSavedSettings.setBOOL("WildfireWeatherShelterOcclusion", mShelterCheck->get());
}

void LLFloaterPersonalWeather::onAvatarWeatherCheckChanged()
{
    if (!mAvatarWeatherCheck)
    {
        return;
    }
    gSavedSettings.setBOOL("WildfireWeatherAvatarSurface", mAvatarWeatherCheck->get());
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

void LLFloaterPersonalWeather::onWaterCrossAutoClicked()
{
    gSavedSettings.setF32("WildfireWaterWaveCrossSwell", -1.0f);
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onWaterGroupsAutoClicked()
{
    gSavedSettings.setF32("WildfireWaterWaveGroupStrength", -1.0f);
    syncControlsFromSettings();
}

void LLFloaterPersonalWeather::onWaterResetAutoClicked()
{
    gSavedSettings.setF32("WildfireWaterWaveLengthScale", 1.0f);
    gSavedSettings.setF32("WildfireWaterWaveSpeedScale", 1.0f);
    gSavedSettings.setF32("WildfireWaterWaveSteepnessScale", 1.0f);
    gSavedSettings.setF32("WildfireWaterWaveCrossSwell", -1.0f);
    gSavedSettings.setF32("WildfireWaterWaveGroupStrength", -1.0f);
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
        if (curPreset == "clear")
        {
            applyPresetSelection(firedodo_weather::WeatherPresetId::Rain);
        }
        const F32 headingDeg = gSavedSettings.getF32("WildfireWeatherCoastalFrontHeading");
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
        if (e.isRandom)
        {
            if (e.randomPool == firedodo_weather::WeatherRandomPool::CustomMask)
            {
                const std::uint32_t effMask =
                    firedodo_weather::weatherRandomPoolPresetMask(e.randomPool, e.customPresetMask);
                unsigned count = 0u;
                for (unsigned bi = 0u; bi < 12u; ++bi)
                {
                    if ((effMask & (1u << bi)) != 0u) ++count;
                }
                char cBuf[64] = {};
                std::snprintf(cBuf, sizeof(cBuf), "Random: Custom (%u presets)", count);
                row["columns"][1]["value"] = std::string(cBuf);
            }
            else
            {
                row["columns"][1]["value"] =
                    std::string("Random: ") + firedodo_weather::weatherRandomPoolDisplayName(e.randomPool);
            }
            char ivBuf[24] = {};
            std::snprintf(ivBuf, sizeof(ivBuf), "%um", static_cast<unsigned>(e.randomIntervalMin));
            row["columns"][2]["column"] = "col_interval";
            row["columns"][2]["value"] = std::string(ivBuf);
        }
        else
        {
            row["columns"][1]["value"] =
                std::string(firedodo_weather::getWeatherPresetParams(e.fixedPreset).displayName);
            row["columns"][2]["column"] = "col_interval";
            row["columns"][2]["value"] = std::string("-");
        }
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
    firedodo_weather::globalWeatherDirector().requestScheduleRandomRollNow();
    mScheduleToastText = "Rolled new random weather for active Random slot.";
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
        {360u,  false, firedodo_weather::WeatherPresetId::Fog,   firedodo_weather::WeatherRandomPool::NordicCoast, 0x0FFFu, 15u},
        {540u,  true,  firedodo_weather::WeatherPresetId::Clear, firedodo_weather::WeatherRandomPool::NordicCoast, 0x0FFFu, 15u},
        {1080u, false, firedodo_weather::WeatherPresetId::Clear, firedodo_weather::WeatherRandomPool::NordicCoast, 0x0FFFu, 15u},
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

void LLFloaterPersonalWeather::onSlotPoolComboChanged()
{
    if (mSlotPoolCombo)
    {
        const auto pool = firedodo_weather::parseWeatherRandomPoolKey(mSlotPoolCombo->getValue().asString());
        if (pool != firedodo_weather::WeatherRandomPool::CustomMask)
        {
            const std::uint32_t mask = firedodo_weather::weatherRandomPoolPresetMask(pool, 0x0FFFu);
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
