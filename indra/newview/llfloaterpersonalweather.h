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
class LLPanel;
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
    void selectWavesTab();

private:
    void syncControlsFromSettings();
    void showAutoValues(const firedodo_weather::FiredodoWeatherFrameSnapshot& snap);
    void showAdvancedSea(bool show);
    void updateStatusReadout();
    void applyPresetSelection(firedodo_weather::WeatherPresetId presetId);

    void onModeRadioChanged();
    void onPresetButtonClicked(firedodo_weather::WeatherPresetId presetId);
    void onPresetComboChanged();
    void onProfileComboChanged();
    void onTempSliderChanged();
    void onTempAutoClicked();
    void onTempUnitClicked();
    void onSliderParameterChanged(LLUICtrl* moved);
    void onShelterCheckChanged();
    void onAvatarWeatherCheckChanged();
    void onSurfaceControlsChanged();
    void onVolCloudsCheckChanged();
    void onWeatherAudioCheckChanged();
    void onTriggerLightningClicked();
    void onSnapBaseZToWater();
    void onSnapBaseZToCamera();
    void onWindDirAutoClicked();
    void onVisibilityChanged();
    void onVisibilityAutoClicked();
    void onWaterSeaChanged();
    void onWaterSeaAutoClicked();
    void onWaterSwellChanged();
    void onWaterCrossAutoClicked();
    void onWaterRealWavesChanged();
    void onWaterEnhancedChanged();
    void onWaterWakesChanged();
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
    void onSlotTempCheckChanged();
    void onSlotPoolComboChanged();
    void onSlotAddUpdateClicked();
    void onSlotRemoveClicked();
    void onSlotJumpCycleClicked();
    void onSlotClearClicked();

    LLRadioGroup* mModeRadio = nullptr;
    LLSliderCtrl* mEnhEepStrengthSlider = nullptr;
    LLCheckBoxCtrl* mWaterEnhancedCheck = nullptr;
    LLCheckBoxCtrl* mWaterWakesCheck = nullptr;
    LLSliderCtrl* mWaterSeaSlider = nullptr;
    LLTextBox* mWaterSeaText = nullptr;
    LLButton* mWaterSeaAutoBtn = nullptr;
    LLCheckBoxCtrl* mWaterAdvancedCheck = nullptr;
    LLPanel* mWaterAdvancedPanel = nullptr;
    LLCheckBoxCtrl* mWaterRealWavesCheck = nullptr;
    LLSliderCtrl* mWaterWaveSlider = nullptr;
    LLSliderCtrl* mWaterShoreFoamSlider = nullptr;
    LLSliderCtrl* mWaterWhitecapSlider = nullptr;
    LLSliderCtrl* mWaterWaveLengthSlider = nullptr;
    LLSliderCtrl* mWaterWaveSpeedSlider = nullptr;
    LLSliderCtrl* mWaterWaveSteepnessSlider = nullptr;
    LLSliderCtrl* mWaterWaveCrossSwellSlider = nullptr;
    LLButton* mWaterCrossAutoBtn = nullptr;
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
    LLSliderCtrl* mTempCSlider = nullptr;
    LLButton* mTempAutoBtn = nullptr;
    LLButton* mTempUnitBtn = nullptr;
    LLSliderCtrl* mVisibilitySlider = nullptr;
    LLButton* mVisibilityAutoBtn = nullptr;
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
    LLCheckBoxCtrl* mFlowingRainCheck = nullptr;
    LLSliderCtrl* mFlowingRainStrengthSlider = nullptr;
    LLCheckBoxCtrl* mWindowRainDropsCheck = nullptr;
    LLCheckBoxCtrl* mSnowTrailsCheck = nullptr;
    LLSliderCtrl* mSnowDepthCmSlider = nullptr;
    LLComboBox* mSnowTrailQualityCombo = nullptr;
    LLCheckBoxCtrl* mTerrainSnowLiftCheck = nullptr;
    LLCheckBoxCtrl* mVehAnimeshTracksCheck = nullptr;
    LLCheckBoxCtrl* mRainSplashesDripsCheck = nullptr;
    LLCheckBoxCtrl* mSnowSpindriftBreathCheck = nullptr;
    LLCheckBoxCtrl* mSnowFootstepAudioCheck = nullptr;
    LLCheckBoxCtrl* mKeepSnowCheck = nullptr;
    LLCheckBoxCtrl* mThermalSurfaceFxCheck = nullptr;
    LLCheckBoxCtrl* mThermalPhaseCouplingCheck = nullptr;
    LLCheckBoxCtrl* mHeatHazeCheck = nullptr;
    LLSliderCtrl* mHeatHazeStrengthSlider = nullptr;
    LLTextBox* mSurfacesStatus1Text = nullptr;
    LLTextBox* mSurfacesStatus2Text = nullptr;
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
    LLCheckBoxCtrl* mSlotTempCheck = nullptr;
    LLSpinCtrl* mSlotTempCSpin = nullptr;
    LLComboBox* mSlotPresetCombo = nullptr;
    LLComboBox* mSlotPoolCombo = nullptr;
    LLSliderCtrl* mSlotRandomIntervalSlider = nullptr;
    std::array<LLCheckBoxCtrl*, 13> mCustomPoolChecks{};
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
