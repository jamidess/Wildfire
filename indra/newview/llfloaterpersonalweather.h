// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file llfloaterpersonalweather.h
 * @brief Client-local Personal Weather & Enhanced EEP control floater.
 */

#ifndef LL_FLOATERPERSONALWEATHER_H
#define LL_FLOATERPERSONALWEATHER_H

#include "llfloater.h"
#include "firedodo_weather_director.h"

class LLButton;
class LLCheckBoxCtrl;
class LLComboBox;
class LLLineEditor;
class LLRadioGroup;
class LLScrollListCtrl;
class LLSliderCtrl;
class LLSpinCtrl;
class LLTextBox;

class LLFloaterPersonalWeather : public LLFloater
{
public:
    explicit LLFloaterPersonalWeather(const LLSD& key);
    ~LLFloaterPersonalWeather() override = default;

    bool postBuild() override;
    void onOpen(const LLSD& key) override;
    void draw() override;

private:
    void syncControlsFromSettings();
    void updateStatusReadout();
    void applyPresetSelection(firedodo_weather::WeatherPresetId presetId);

    void onModeRadioChanged();
    void onPresetButtonClicked(firedodo_weather::WeatherPresetId presetId);
    void onPresetComboChanged();
    void onProfileComboChanged();
    void onSliderParameterChanged();
    void onShelterCheckChanged();
    void onAvatarWeatherCheckChanged();
    void onVolCloudsCheckChanged();
    void onWeatherAudioCheckChanged();
    void onTriggerLightningClicked();
    void onSnapBaseZToWater();
    void onSnapBaseZToCamera();
    void onWindDirAutoClicked();
    void onWaterCrossAutoClicked();
    void onWaterGroupsAutoClicked();
    void onWaterResetAutoClicked();
    void onFogBankToggled();
    void onPlaceFogBankHere();
    void onCoastalFrontToggled();
    void onStartCoastalFrontHere();
    void onPreviewLockedChanged();
    void onPreviewTimelineChanged();
    void onPauseCloudsChanged();
    void onResetSharedEnvironment();

    // Personal Weather Schedule editor helpers & callbacks
    void loadInitialScheduleIntoEditor();
    void refreshSavedSchedulesCombo(const std::string& selectName);
    void refreshScheduleSlotsList(int selectRowIndex = -1);
    void syncScheduleControlsFromState();
    void pushEditingScheduleLive();
    void onScheduleEnabledChanged();
    void onScheduleRollNowClicked();
    void onScheduleClockModeChanged();
    void onScheduleCycleHoursChanged();
    void onScheduleSavedSelected();
    void onScheduleLoadClicked();
    void onScheduleSaveClicked();
    void onScheduleDeleteClicked();
    void onScheduleNewClicked();
    void onScheduleSlotSelected();
    void onSlotRandomCheckChanged();
    void onSlotPoolComboChanged();
    void onSlotAddUpdateClicked();
    void onSlotRemoveClicked();
    void onSlotJumpCycleClicked();
    void onSlotClearClicked();

    LLRadioGroup* mModeRadio = nullptr;
    LLSliderCtrl* mEnhEepStrengthSlider = nullptr;
    LLSliderCtrl* mWaterWaveSlider = nullptr;
    LLSliderCtrl* mWaterGeoWaveSlider = nullptr;
    LLSliderCtrl* mWaterShoreFoamSlider = nullptr;
    LLSliderCtrl* mWaterWaveLengthSlider = nullptr;
    LLSliderCtrl* mWaterWaveSpeedSlider = nullptr;
    LLSliderCtrl* mWaterWaveSteepnessSlider = nullptr;
    LLSliderCtrl* mWaterWaveCrossSwellSlider = nullptr;
    LLSliderCtrl* mWaterWaveGroupSlider = nullptr;
    LLButton* mWaterCrossAutoBtn = nullptr;
    LLButton* mWaterGroupsAutoBtn = nullptr;
    LLButton* mWaterResetAutoBtn = nullptr;
    LLTextBox* mWavesStatus1Text = nullptr;
    LLTextBox* mWavesStatus2Text = nullptr;
    LLButton* mBtnClear = nullptr;
    LLButton* mBtnFog = nullptr;
    LLButton* mBtnRain = nullptr;
    LLButton* mBtnThunderstorm = nullptr;
    LLButton* mBtnBlizzard = nullptr;
    LLComboBox* mPresetCombo = nullptr;
    LLComboBox* mProfileCombo = nullptr;
    LLSliderCtrl* mVisibilitySlider = nullptr;
    LLSliderCtrl* mFogBaseZSlider = nullptr;
    LLSliderCtrl* mFogScaleHSlider = nullptr;
    LLSliderCtrl* mRainScaleSlider = nullptr;
    LLSliderCtrl* mWetnessScaleSlider = nullptr;
    LLSliderCtrl* mSnowCoverScaleSlider = nullptr;
    LLSliderCtrl* mWindScaleSlider = nullptr;
    LLSliderCtrl* mWindDirSlider = nullptr;
    LLSliderCtrl* mTransitionSlider = nullptr;
    LLCheckBoxCtrl* mShelterCheck = nullptr;
    LLCheckBoxCtrl* mAvatarWeatherCheck = nullptr;
    LLCheckBoxCtrl* mVolCloudsCheck = nullptr;
    LLCheckBoxCtrl* mWeatherAudioCheck = nullptr;
    LLSliderCtrl* mWeatherAudioVolSlider = nullptr;
    LLButton* mTriggerLightningBtn = nullptr;
    LLCheckBoxCtrl* mFogBankCheck = nullptr;
    LLSliderCtrl* mFogBankVisSlider = nullptr;
    LLCheckBoxCtrl* mCoastalFrontCheck = nullptr;
    LLCheckBoxCtrl* mPreviewLockedCheck = nullptr;
    LLSliderCtrl* mPreviewTimelineSlider = nullptr;
    LLCheckBoxCtrl* mPauseCloudsCheck = nullptr;
    LLTextBox* mStatusPhaseText = nullptr;
    LLTextBox* mStatusMetricsText = nullptr;

    // Schedule tab controls
    LLCheckBoxCtrl* mScheduleEnabledCheck = nullptr;
    LLButton* mScheduleRollNowBtn = nullptr;
    LLComboBox* mScheduleClockCombo = nullptr;
    LLSliderCtrl* mScheduleCycleHoursSlider = nullptr;
    LLComboBox* mScheduleSavedCombo = nullptr;
    LLButton* mScheduleLoadBtn = nullptr;
    LLButton* mScheduleDeleteBtn = nullptr;
    LLLineEditor* mScheduleNameEdit = nullptr;
    LLButton* mScheduleSaveBtn = nullptr;
    LLButton* mScheduleNewBtn = nullptr;
    LLScrollListCtrl* mScheduleSlotsList = nullptr;
    LLSpinCtrl* mSlotHourSpin = nullptr;
    LLSpinCtrl* mSlotMinuteSpin = nullptr;
    LLCheckBoxCtrl* mSlotRandomCheck = nullptr;
    LLComboBox* mSlotPresetCombo = nullptr;
    LLComboBox* mSlotPoolCombo = nullptr;
    LLSliderCtrl* mSlotRandomIntervalSlider = nullptr;
    std::array<LLCheckBoxCtrl*, 12> mCustomPoolChecks{};
    LLButton* mSlotAddUpdateBtn = nullptr;
    LLButton* mSlotRemoveBtn = nullptr;
    LLButton* mSlotJumpCycleBtn = nullptr;
    LLButton* mSlotClearBtn = nullptr;
    LLTextBox* mScheduleStatus1Text = nullptr;
    LLTextBox* mScheduleStatus2Text = nullptr;

    firedodo_weather::WeatherSchedule mEditingSchedule;
    std::string mScheduleToastText;
    F64 mScheduleToastExpireSec = 0.0;
};

#endif // LL_FLOATERPERSONALWEATHER_H
