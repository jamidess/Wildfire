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
class LLRadioGroup;
class LLSliderCtrl;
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
    void onVolCloudsCheckChanged();
    void onWeatherAudioCheckChanged();
    void onTriggerLightningClicked();
    void onSnapBaseZToWater();
    void onSnapBaseZToCamera();
    void onWindDirAutoClicked();
    void onFogBankToggled();
    void onPlaceFogBankHere();
    void onCoastalFrontToggled();
    void onStartCoastalFrontHere();
    void onPreviewLockedChanged();
    void onPreviewTimelineChanged();
    void onPauseCloudsChanged();
    void onResetSharedEnvironment();

    LLRadioGroup* mModeRadio = nullptr;
    LLSliderCtrl* mEnhEepStrengthSlider = nullptr;
    LLSliderCtrl* mWaterWaveSlider = nullptr;
    LLSliderCtrl* mWaterGeoWaveSlider = nullptr;
    LLSliderCtrl* mWaterShoreFoamSlider = nullptr;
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
};

#endif // LL_FLOATERPERSONALWEATHER_H
