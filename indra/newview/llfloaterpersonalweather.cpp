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
#include "llradiogroup.h"
#include "llsliderctrl.h"
#include "lltextbox.h"
#include "llviewercontrol.h"
#include "llviewerregion.h"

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

    syncControlsFromSettings();
    updateStatusReadout();
    return true;
}

void LLFloaterPersonalWeather::onOpen(const LLSD& key)
{
    LLFloater::onOpen(key);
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
            char buf[192] = {};
            std::snprintf(
                buf, sizeof(buf), "Preset: %s | Phase: %s (%d%%)%s%s",
                p.displayName,
                firedodo_weather::weatherPhaseDisplayName(snap.phase),
                static_cast<int>(snap.phaseProgress * 100.0f + 0.5f),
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
}

void LLFloaterPersonalWeather::applyPresetSelection(firedodo_weather::WeatherPresetId presetId)
{
    const auto& preset = firedodo_weather::getWeatherPresetParams(presetId);
    gSavedSettings.setS32("WildfireWeatherMode", 2);
    gSavedSettings.setString("WildfireWeatherPreset", preset.key);
    gSavedSettings.setF32("WildfireWeatherVisibilityM", preset.fogVisibilityM);
    gSavedSettings.setF32("WildfireWeatherFogScaleHeight", preset.fogScaleHeightM);
    // Selecting a weather preset starts steady continuous weather across the scene:
    // clear any lingering temporary Coastal Squall Front or Photo-Preview lock so rain/snow/cover never expire prematurely.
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
    gSavedSettings.setBOOL("WildfireWeatherPreviewLocked", FALSE);
    gSavedSettings.setBOOL("WildfireWeatherFogBankEnabled", FALSE);
    gSavedSettings.setBOOL("WildfireWeatherCoastalFrontEnabled", FALSE);
    firedodo_weather::globalWeatherDirector().resetToSharedEnvironment();
    firedodo_weather::publishGlobalWeatherSnapshot(
        firedodo_weather::globalWeatherDirector().currentSnapshot());
    syncControlsFromSettings();
    updateStatusReadout();
}
