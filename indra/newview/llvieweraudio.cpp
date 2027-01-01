/**
 * @file llvieweraudio.cpp
 * @brief Audio functions that used to be in viewer.cpp
 *
 * $LicenseInfo:firstyear=2002&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "llaudioengine.h"
#include "llagent.h"
#include "llagentcamera.h"
#include "llappviewer.h"
#include "lldeferredsounds.h"
#include "llvieweraudio.h"
#include "llviewercamera.h"
#include "llviewercontrol.h"
#include "llviewerwindow.h"
#include "llvoiceclient.h"
#include "llviewermedia.h"
#include "llviewerregion.h"
#include "llworld.h"
#include "llprogressview.h"
#include "llcallbacklist.h"
#include "llstartup.h"
#include "llviewerparcelmgr.h"
#include "llparcel.h"
#include "llviewermessage.h"

#include "llstreamingaudio.h"

#include "llvoavatarself.h"
#include "lldir.h"
#include "llenvironment.h"
#include "llsettingswater.h"
#include "firedodo_weather_director.h"
#include "firedodo_weather_audio.h"

/////////////////////////////////////////////////////////
const U32 FMODEX_DECODE_BUFFER_SIZE = 1000; // in milliseconds
const U32 FMODEX_STREAM_BUFFER_SIZE = 7000; // in milliseconds

LLViewerAudio::LLViewerAudio() :
    mDone(true),
    mFadeState(FADE_IDLE),
    mFadeTime(),
    mIdleListnerActive(false),
    mForcedTeleportFade(false),
    mWasPlaying(false)
{
    mTeleportFailedConnection = LLViewerParcelMgr::getInstance()->
        setTeleportFailedCallback(boost::bind(&LLViewerAudio::onTeleportFailed, this));
    mTeleportFinishedConnection = LLViewerParcelMgr::getInstance()->
        setTeleportFinishedCallback(boost::bind(&LLViewerAudio::onTeleportFinished, this, _1, _2));
    mTeleportStartedConnection = LLViewerMessage::getInstance()->
        setTeleportStartedCallback(boost::bind(&LLViewerAudio::onTeleportStarted, this));
}

LLViewerAudio::~LLViewerAudio()
{
    mTeleportFailedConnection.disconnect();
    mTeleportFinishedConnection.disconnect();
    mTeleportStartedConnection.disconnect();
}

void LLViewerAudio::registerIdleListener()
{
    if (!mIdleListnerActive)
    {
        mIdleListnerActive = true;
        doOnIdleRepeating(boost::bind(boost::bind(&LLViewerAudio::onIdleUpdate, this)));
    }
}

void LLViewerAudio::startInternetStreamWithAutoFade(const std::string &streamURI)
{
    LL_DEBUGS("AudioEngine") << "Start with outo fade: " << streamURI << LL_ENDL;

    // Old and new stream are identical
    if (mNextStreamURI == streamURI)
    {
        /// <FS:CR> FIRE-8419 - Don't return here. It can keep the user from toggling audio streams off/on.
        /// We handle identical stream URIs with FIRE-7093 anyways.
        //return;
        LL_DEBUGS() << "Identical URI's: " << mNextStreamURI << " and " << streamURI << LL_ENDL;
        // </FS:CR>
    }

    if (!gAudiop)
    {
        LL_WARNS("AudioEngine") << "LLAudioEngine instance doesn't exist!" << LL_ENDL;
        return;
    }

    // Record the URI we are going to be switching to
    mNextStreamURI = streamURI;

    // <FS:Ansariel> Optional audio stream fading
    if (!gSavedSettings.getBOOL("FSFadeAudioStream"))
    {
        gAudiop->startInternetStream(mNextStreamURI);
        return;
    }
    // </FS:Ansariel>

    switch (mFadeState)
    {
    case FADE_IDLE:
        // If a stream is playing fade it out first
        if (!gAudiop->getInternetStreamURL().empty())
        {
            // The order of these tests is important, state FADE_OUT will be processed below
            mFadeState = FADE_OUT;
        }
        // Otherwise the new stream can be faded in
        else
        {
            mFadeState = FADE_IN;

            LLStreamingAudioInterface *stream = gAudiop->getStreamingAudioImpl();
            if (stream && stream->supportsAdjustableBufferSizes())
                stream->setBufferSizes(FMODEX_STREAM_BUFFER_SIZE, FMODEX_DECODE_BUFFER_SIZE);

            gAudiop->startInternetStream(mNextStreamURI);
        }

        startFading();
        break;

    case FADE_OUT:
        startFading();
        break;

    case FADE_IN:
        break;

    default:
        LL_WARNS() << "Unknown fading state: " << mFadeState << LL_ENDL;
        return;
    }

    registerIdleListener();
}

// A return of false from onIdleUpdate means it will be called again next idle update.
// A return of true means we have finished with it and the callback will be deleted.
bool LLViewerAudio::onIdleUpdate()
{
    bool fadeIsFinished = false;

    // There is a delay in the login sequence between when the parcel information has
    // arrived and the music stream is started and when the audio system is called to set
    // initial volume levels.  This code extends the fade time so you hear a full fade in.
    if ((LLStartUp::getStartupState() < STATE_STARTED))
    {
        stream_fade_timer.reset();
        stream_fade_timer.setTimerExpirySec(mFadeTime);
    }

    if (mDone)
    {
        //  This should be a rare or never occurring state.
        if (mFadeState == FADE_IDLE)
        {
            deregisterIdleListener();
            fadeIsFinished = true; // Stop calling onIdleUpdate
        }

        // we have finished the current fade operation
        if (mFadeState == FADE_OUT)
        {
            if (gAudiop)
            {
                // Clear URI
                LL_DEBUGS("AudioEngine") << "Done with audio fade" << LL_ENDL;
                gAudiop->startInternetStream(LLStringUtil::null);
                gAudiop->stopInternetStream();
            }

            if (!mNextStreamURI.empty())
            {
                mFadeState = FADE_IN;

                if (gAudiop)
                {
                    LL_DEBUGS("AudioEngine") << "Audio fade in: " << mNextStreamURI << LL_ENDL;
                    LLStreamingAudioInterface *stream = gAudiop->getStreamingAudioImpl();
                    if(stream && stream->supportsAdjustableBufferSizes())
                        stream->setBufferSizes(FMODEX_STREAM_BUFFER_SIZE, FMODEX_DECODE_BUFFER_SIZE);

                    gAudiop->startInternetStream(mNextStreamURI);
                }

                startFading();
            }
            else
            {
                mFadeState = FADE_IDLE;
                deregisterIdleListener();
                fadeIsFinished = true; // Stop calling onIdleUpdate
            }
        }
        else if (mFadeState == FADE_IN)
        {
            if (gAudiop && mNextStreamURI != gAudiop->getInternetStreamURL())
            {
                mFadeState = FADE_OUT;
                startFading();
            }
            else
            {
                mFadeState = FADE_IDLE;
                deregisterIdleListener();
                fadeIsFinished = true; // Stop calling onIdleUpdate
            }
        }
    }

    return fadeIsFinished;
}

void LLViewerAudio::stopInternetStreamWithAutoFade()
{
    // <FS:Ansariel> Optional audio stream fading
    if (!gSavedSettings.getBOOL("FSFadeAudioStream"))
    {
        mNextStreamURI = LLStringUtil::null;
        gAudiop->stopInternetStream();
        return;
    }
    // </FS:Ansariel>

    mFadeState = FADE_IDLE;
    mNextStreamURI = LLStringUtil::null;
    mDone = true;

    if (gAudiop)
    {
        LL_DEBUGS("AudioEngine") << "Stop audio fade" << LL_ENDL;
        gAudiop->startInternetStream(LLStringUtil::null);
        gAudiop->stopInternetStream();
    }
}

void LLViewerAudio::startFading()
{
    // <FS:Ansariel> Make fadint time configurable again
    //const F32 AUDIO_MUSIC_FADE_IN_TIME = 3.0f;
    //const F32 AUDIO_MUSIC_FADE_OUT_TIME = 2.0f;
    F32 AUDIO_MUSIC_FADE_IN_TIME = gSavedSettings.getF32("FSAudioMusicFadeIn");
    F32 AUDIO_MUSIC_FADE_OUT_TIME = gSavedSettings.getF32("FSAudioMusicFadeOut");
    // </FS:Ansariel>
    // This minimum fade time prevents divide by zero and negative times
    const F32 AUDIO_MUSIC_MINIMUM_FADE_TIME = 0.01f;

    if (mDone)
    {
        // The fade state here should only be one of FADE_IN or FADE_OUT, but, in case it is not,
        // rather than check for both states assume a fade in and check for the fade out case.
        mFadeTime = LLViewerAudio::getInstance()->getFadeState() == LLViewerAudio::FADE_OUT ?
            AUDIO_MUSIC_FADE_OUT_TIME : AUDIO_MUSIC_FADE_IN_TIME;

        // Prevent invalid fade time
        mFadeTime = llmax(mFadeTime, AUDIO_MUSIC_MINIMUM_FADE_TIME);

        stream_fade_timer.reset();
        stream_fade_timer.setTimerExpirySec(mFadeTime);
        mDone = false;
    }
}

F32 LLViewerAudio::getFadeVolume()
{
    F32 fade_volume = 1.0f;

    if (stream_fade_timer.hasExpired())
    {
        mDone = true;
        // If we have been fading out set volume to 0 until the next fade state occurs to prevent
        // an audio transient.
        if (LLViewerAudio::getInstance()->getFadeState() == LLViewerAudio::FADE_OUT)
        {
            fade_volume = 0.0f;
        }
    }

    if (!mDone)
    {
        // Calculate how far we are into the fade time
        fade_volume = stream_fade_timer.getElapsedTimeF32() / mFadeTime;

        if (LLViewerAudio::getInstance()->getFadeState() == LLViewerAudio::FADE_OUT)
        {
            // If we are not fading in then we are fading out, so invert the fade
            // direction; start loud and move towards zero volume.
            fade_volume = 1.0f - fade_volume;
        }
    }

    return fade_volume;
}

void LLViewerAudio::onTeleportStarted()
{
    if (gAudiop && !LLViewerAudio::getInstance()->getForcedTeleportFade())
    {
        // Even though the music was turned off it was starting up (with autoplay disabled) occasionally
        // after a failed teleport or after an intra-parcel teleport.  Also, the music sometimes was not
        // restarting after a successful intra-parcel teleport. Setting mWasPlaying fixes these issues.
        LLViewerAudio::getInstance()->setWasPlaying(!gAudiop->getInternetStreamURL().empty());

        // <FS:Ansariel> Optional audio stream fading
        if (!gSavedSettings.getBOOL("FSFadeAudioStream"))
        {
            return;
        }
        // </FS:Ansariel>

        // <FS:TM> FIRE-7093 - Don't attempt to switch music streams when the URL hasn't changed
        if (mNextStreamURI == gAudiop->getInternetStreamURL())
        {
            return;
        }
        //</FS:TM>

        LLViewerAudio::getInstance()->setForcedTeleportFade(true);
        LLViewerAudio::getInstance()->startInternetStreamWithAutoFade(LLStringUtil::null);
        LLViewerAudio::getInstance()->setNextStreamURI(LLStringUtil::null);
    }
}

void LLViewerAudio::onTeleportFailed()
{
    // Calling audio_update_volume makes sure that the music stream is properly set to be restored to
    // its previous value
    audio_update_volume(false);

    if (gAudiop && mWasPlaying)
    {
        LLParcel* parcel = LLViewerParcelMgr::getInstance()->getAgentParcel();
        if (parcel)
        {
            mNextStreamURI = parcel->getMusicURL();
            LL_INFOS() << "Teleport failed -- setting music stream to " << mNextStreamURI << LL_ENDL;
        }
    }
    mWasPlaying = false;
}

void LLViewerAudio::onTeleportFinished(const LLVector3d& pos, const bool& local)
{
    // Calling audio_update_volume makes sure that the music stream is properly set to be restored to
    // its previous value
    audio_update_volume(false);

    if (gAudiop && local && mWasPlaying)
    {
        LLParcel* parcel = LLViewerParcelMgr::getInstance()->getAgentParcel();
        if (parcel)
        {
            mNextStreamURI = parcel->getMusicURL();
            LL_INFOS() << "Intraparcel teleport -- setting music stream to " << mNextStreamURI << LL_ENDL;
        }
    }
    mWasPlaying = false;
}

void init_audio()
{
    if (!gAudiop)
    {
        LL_WARNS() << "Failed to create an appropriate Audio Engine" << LL_ENDL;
        return;
    }
    LLVector3d lpos_global = gAgentCamera.getCameraPositionGlobal();
    LLVector3 lpos_global_f;

    lpos_global_f.setVec(lpos_global);

    gAudiop->setListener(lpos_global_f,
                          LLVector3::zero,  // LLViewerCamera::getInstance()->getVelocity(),    // !!! BUG need to replace this with smoothed velocity!
                          LLViewerCamera::getInstance()->getUpAxis(),
                          LLViewerCamera::getInstance()->getAtAxis());

// load up our initial set of sounds we'll want so they're in memory and ready to be played

    bool mute_audio = gSavedSettings.getBOOL("MuteAudio");

    if (!mute_audio && false == gSavedSettings.getBOOL("NoPreload"))
    {
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndAlert")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndBadKeystroke")));
        //gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndChatFromObject")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndClick")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndClickRelease")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndHealthReductionF")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndHealthReductionM")));
        //gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndIncomingChat")));
        //gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndIncomingIM")));
        //gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndInvApplyToObject")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndInvalidOp")));
        //gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndInventoryCopyToInv")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndMoneyChangeDown")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndMoneyChangeUp")));
        //gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndObjectCopyToInv")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndObjectCreate")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndObjectDelete")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndObjectRezIn")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndObjectRezOut")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndSnapshot")));
        //gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndStartAutopilot")));
        //gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndStartFollowpilot")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndStartIM")));
        //gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndStopAutopilot")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndTeleportOut")));
        //gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndTextureApplyToObject")));
        //gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndTextureCopyToInv")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndTyping")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndWindowClose")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndWindowOpen")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndRestart")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndChatMention")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndRestartOpenSim"))); // <FS:Ansariel> Preload OpenSim restart sound
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndScriptFloaterOpen"))); // <FS:PP> Separate sound for opening script dialogs
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndScriptFloaterClose"))); // <FS:Zi> Separate sound for closing script dialogs
        // <FS:Zi> Pie menu
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndPieMenuAppear")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndPieMenuHide")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndPieMenuSliceHighlight0")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndPieMenuSliceHighlight1")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndPieMenuSliceHighlight2")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndPieMenuSliceHighlight3")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndPieMenuSliceHighlight4")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndPieMenuSliceHighlight5")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndPieMenuSliceHighlight6")));
        gAudiop->preloadSound(LLUUID(gSavedSettings.getString("UISndPieMenuSliceHighlight7")));
        // </FS:Zi> Pie menu
    }

    audio_update_volume(true);

    // Phase 4: Initialize LGPL hybrid weather audio engine with optional local user drop-in override dirs.
    if (gDirUtilp)
    {
        const std::string userWeatherDir = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "weather_sounds");
        const std::string appWeatherDir  = gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, "sounds", "weather");
        firedodo_weather::WeatherAudioEngine::instance().initialize(userWeatherDir, appWeatherDir);
    }
}

namespace firedodo_d3d12_cutover
{
    bool firedodoTryReadPublishedOceanWaveHeight(float camX, float camY, float& outWaveDispZ) noexcept;
}

namespace
{
    // Section 9E: Smooth camera submergence factor [0..1] across effective wave-displaced waterline
    // (preferring live GPU FFT ocean height with CPU Gerstner fallback) to eliminate harsh air/water audio pops.
    float firedodoComputeSmoothCameraSubmergence01() noexcept
    {
        LLViewerRegion* region = gAgent.getRegion();
        LLViewerCamera* cam = LLViewerCamera::getInstance();
        if (!region || !cam)
        {
            return 0.0f;
        }
        const LLVector3 camPos = cam->getOrigin();
        const float baseWaterZ = region->getWaterHeight();
        const auto weatherSnap = firedodo_weather::readGlobalWeatherSnapshot();

        float waveOffsetZ = 0.0f;
        if (weatherSnap.hasEnhancedWater() &&
            weatherSnap.waterWaveStrength > 1e-3f &&
            weatherSnap.waterGeoWaveScale > 1e-3f)
        {
            // Flat water until the graphics card has told how high the wave at the camera is
            if (!firedodo_d3d12_cutover::firedodoTryReadPublishedOceanWaveHeight(
                    camPos.mV[VX], camPos.mV[VY], waveOffsetZ))
            {
                waveOffsetZ = 0.0f;
            }
        }

        const float effectiveWaterZ = baseWaterZ + waveOffsetZ;
        // Smooth transition band across +/- 0.35 m around the waterline
        const float signedDepth = effectiveWaterZ - camPos.mV[VZ];
        const float t = std::clamp((signedDepth + 0.35f) / 0.70f, 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }
} // namespace

void audio_update_volume(bool force_update)
{
    static LLCachedControl<F32> master_volume(gSavedSettings, "AudioLevelMaster");
    static LLCachedControl<bool> mute_audio_setting(gSavedSettings, "MuteAudio");
    static LLCachedControl<bool> mute_when_minimized(gSavedSettings, "MuteWhenMinimized");
    bool mute_audio = mute_audio_setting();

    if (!gViewerWindow->getActive() && mute_when_minimized())
    {
        mute_audio = true;
    }
    F32 mute_volume = mute_audio ? 0.0f : 1.0f;

    if (gAudiop)
    {
        // Sound Effects

        gAudiop->setMasterGain (master_volume());

        const F32 AUDIO_LEVEL_DOPPLER = 1.f;
        gAudiop->setDopplerFactor(AUDIO_LEVEL_DOPPLER);

        const F32 AUDIO_LEVEL_ROLLOFF = 1.f;
        const F32 AUDIO_LEVEL_UNDERWATER_ROLLOFF = 5.f;
        const float submerge01 = firedodoComputeSmoothCameraSubmergence01();
        if (submerge01 <= 1e-4f && !LLViewerCamera::getInstance()->cameraUnderWater())
        {
            gAudiop->setRolloffFactor(AUDIO_LEVEL_ROLLOFF);
        }
        else if (submerge01 >= 0.9999f)
        {
            gAudiop->setRolloffFactor(AUDIO_LEVEL_UNDERWATER_ROLLOFF);
        }
        else
        {
            const F32 smoothRolloff =
                AUDIO_LEVEL_ROLLOFF + (AUDIO_LEVEL_UNDERWATER_ROLLOFF - AUDIO_LEVEL_ROLLOFF) * submerge01;
            gAudiop->setRolloffFactor(smoothRolloff);
        }

        bool progress_view_visible = gViewerWindow->getShowProgress();
        gAudiop->setMuted(mute_audio || progress_view_visible);

        //Play any deferred sounds when unmuted
        if(!gAudiop->getMuted())
        {
            LLDeferredSounds::instance().playdeferredSounds();
        }

        if (force_update)
        {
            audio_update_wind(true);
        }

        static LLCachedControl<bool> mute_sounds(gSavedSettings, "MuteSounds");
        static LLCachedControl<bool> mute_ui(gSavedSettings, "MuteUI");
        static LLCachedControl<bool> mute_ambient(gSavedSettings, "MuteAmbient");
        static LLCachedControl<bool> mute_music(gSavedSettings, "MuteMusic");
        static LLCachedControl<F32> al_sfx(gSavedSettings, "AudioLevelSFX");
        static LLCachedControl<F32> al_ui(gSavedSettings, "AudioLevelUI");
        static LLCachedControl<F32> al_ambient(gSavedSettings, "AudioLevelAmbient");
        static LLCachedControl<F32> al_music(gSavedSettings, "AudioLevelMusic");
        // handle secondary gains
        gAudiop->setSecondaryGain(LLAudioEngine::AUDIO_TYPE_SFX,
                                  mute_sounds() ? 0.f : al_sfx());
        gAudiop->setSecondaryGain(LLAudioEngine::AUDIO_TYPE_UI,
                                  mute_ui() ? 0.f : al_ui());
        gAudiop->setSecondaryGain(LLAudioEngine::AUDIO_TYPE_AMBIENT,
                                  mute_ambient() ? 0.f : al_ambient());

        // Streaming Music

        if (!progress_view_visible && LLViewerAudio::getInstance()->getForcedTeleportFade())
        {
            LLViewerAudio::getInstance()->setWasPlaying(!gAudiop->getInternetStreamURL().empty());
            LLViewerAudio::getInstance()->setForcedTeleportFade(false);
        }

        F32 fade_volume = LLViewerAudio::getInstance()->getFadeVolume();

        F32 music_volume = mute_volume * master_volume * al_music() * fade_volume;
        gAudiop->setInternetStreamGain (mute_music() ? 0.f : music_volume);
    }

    // Streaming Media
    static LLCachedControl<bool> media_muted(gSavedSettings, "MuteMedia");
    static LLCachedControl<F32> media_volume(gSavedSettings, "AudioLevelMedia");
    LLViewerMedia::getInstance()->setVolume( media_muted() ? 0.0f : (mute_volume * master_volume() * media_volume()));

    // Voice, this is parametric singleton, it gets initialized when ready
    if (LLVoiceClient::instanceExists())
    {
        static LLCachedControl<bool> voice_mute(gSavedSettings, "MuteVoice");
        static LLCachedControl<F32> voice_volume_setting(gSavedSettings, "AudioLevelVoice");
        static LLCachedControl<F32> voice_mic_setting(gSavedSettings, "AudioLevelMic");
        F32 voice_volume = mute_volume * master_volume() * voice_volume_setting();
        LLVoiceClient *voice_inst = LLVoiceClient::getInstance();
        voice_inst->setVoiceVolume(voice_mute() ? 0.f : voice_volume);
        voice_inst->setMicGain(voice_mute() ? 0.f : voice_mic_setting());

        if (!gViewerWindow->getActive() && mute_when_minimized())
        {
            voice_inst->setMuteMic(true);
        }
        else
        {
            voice_inst->setMuteMic(false);
        }
    }
}

void audio_update_listener()
{
    if (gAudiop)
    {
        // update listener position because agent has moved
        static LLUICachedControl<S32> mEarLocation("MediaSoundsEarLocation", 0);
        LLVector3d ear_position;
        switch(mEarLocation)
        {
        case 0:
        default:
            ear_position = gAgentCamera.getCameraPositionGlobal();
            break;

        case 1:
            ear_position = gAgent.getPositionGlobal();
            break;
        }
        LLVector3d lpos_global = ear_position;
        LLVector3 lpos_global_f;
        lpos_global_f.setVec(lpos_global);

        gAudiop->setListener(lpos_global_f,
                             // LLViewerCamera::getInstance()VelocitySmoothed,
                             // LLVector3::zero,
                             gAgent.getVelocity(),    // !!! *TODO: need to replace this with smoothed velocity!
                             LLViewerCamera::getInstance()->getUpAxis(),
                             LLViewerCamera::getInstance()->getAtAxis());
    }
}

void audio_update_wind(bool force_update)
{
#ifdef kAUDIO_ENABLE_WIND

    LLViewerRegion* region = gAgent.getRegion();
    if (region)
    {
        // Scale down the contribution of weather-simulation wind to the
        // ambient wind noise.  Wind velocity averages 3.5 m/s, with gusts to 7 m/s
        // whereas steady-state avatar walk velocity is only 3.2 m/s.
        // Without this the world feels desolate on first login when you are
        // standing still.
        static LLUICachedControl<F32> wind_level("AudioLevelWind", 0.5f);
        LLVector3 scaled_wind_vec = gWindVec * wind_level;

        // Mix in the avatar's motion, subtract because when you walk north,
        // the apparent wind moves south.
        LLVector3 final_wind_vec = scaled_wind_vec - gAgent.getVelocity();

        // rotate the wind vector to be listener (agent) relative
        gRelativeWindVec = gAgent.getFrameAgent().rotateToLocal( final_wind_vec );

        // don't use the setter setMaxWindGain() because we don't
        // want to screw up the fade-in on startup by setting actual source gain
        // outside the fade-in.
        static LLCachedControl<bool> mute_audio(gSavedSettings, "MuteAudio");
        static LLCachedControl<bool> mute_ambient(gSavedSettings, "MuteAmbient");
        static LLCachedControl<F32> level_master(gSavedSettings, "AudioLevelMaster");
        static LLCachedControl<F32> level_ambient(gSavedSettings, "AudioLevelAmbient");

        F32 master_volume  = mute_audio() ? 0.f : level_master();
        F32 ambient_volume = mute_ambient() ? 0.f : level_ambient();
        F32 max_wind_volume = master_volume * ambient_volume;

        const F32 WIND_SOUND_TRANSITION_TIME = 2.f;
        // amount to change volume this frame
        F32 volume_delta = (LLFrameTimer::getFrameDeltaTimeF32() / WIND_SOUND_TRANSITION_TIME) * max_wind_volume;
        if (force_update)
        {
            // initialize wind volume (force_update) by using large volume_delta
            // which is sufficient to completely turn off or turn on wind noise
            volume_delta = 1.f;
        }

        if (!gAudiop)
        {
            LL_WARNS("AudioEngine") << "LLAudioEngine instance doesn't exist!" << LL_ENDL;
            return;
        }

        // Phase 4: Drive LGPL Hybrid Weather Audio (rain, indoor roof patter, wind/blizzard, delayed thunder)
        const auto wSnap = firedodo_weather::readGlobalWeatherSnapshot();
        static LLCachedControl<bool> mute_when_min(gSavedSettings, "MuteWhenMinimized");
        const bool minimizedMuted = (!gViewerWindow->getActive() && mute_when_min());
        const bool progressMuted = gViewerWindow->getShowProgress();
        const bool canAudible = wSnap.hasWeatherAudio() && !minimizedMuted && !progressMuted;

        // Mute legacy SL flying wind synth while Wildfire Weather Audio is active so flying avatars
        // don't hear SL's resonant whistling LLWindGen layered on top of local weather wind.
        if (gAgent.getFlying() && isAgentAvatarValid() && !gAgentAvatarp->mBelowWater && !canAudible)
        {
            // volume decreases/increases smoothly up to max_wind_volume
            gAudiop->mMaxWindGain = llmin(gAudiop->mMaxWindGain + volume_delta, max_wind_volume);
        }
        else
        {
            // volume decreases by volume_delta, down to no less than 0
            gAudiop->mMaxWindGain = llmax(gAudiop->mMaxWindGain - volume_delta, 0.f);
        }

        gAudiop->updateWind(gRelativeWindVec, gAgentCamera.getCameraPositionAgent()[VZ] - gAgent.getRegion()->getWaterHeight());

        {
            firedodo_weather::WeatherAudioControlState aCtrl{};
            aCtrl.active = canAudible;
            aCtrl.masterVolume = canAudible ? (max_wind_volume * wSnap.weatherAudioVolume) : 0.0f;
            if (canAudible)
            {
                const LLVector3 camPos = LLViewerCamera::getInstance()->getOrigin();
                const float frontW = wSnap.evalCoastalFrontWeightAtXY(camPos.mV[VX], camPos.mV[VY]);
                aCtrl.rainIntensity = wSnap.rainIntensity * frontW;
                aCtrl.snowIntensity = wSnap.snowIntensity * frontW;
                aCtrl.temperatureC = wSnap.temperatureC;
                const float wx = wSnap.windXY[0];
                const float wy = wSnap.windXY[1];
                const float wSpeed = std::sqrt(wx * wx + wy * wy);
                aCtrl.windSpeedMs = wSpeed;
                aCtrl.windGustiness = wSnap.windGustiness;
                if (wSpeed > 1e-3f)
                {
                    aCtrl.windDirXY = {wx / wSpeed, wy / wSpeed};
                }
                const LLVector3 camLeft = LLViewerCamera::getInstance()->getLeftAxis();
                const LLVector3 camAt = LLViewerCamera::getInstance()->getAtAxis();
                const float rx = -camLeft.mV[VX];
                const float ry = -camLeft.mV[VY];
                const float rLen = std::sqrt(rx * rx + ry * ry);
                if (rLen > 1e-4f)
                {
                    aCtrl.listenerRightXY = {rx / rLen, ry / rLen};
                }
                const float fx = camAt.mV[VX];
                const float fy = camAt.mV[VY];
                const float fLen = std::sqrt(fx * fx + fy * fy);
                if (fLen > 1e-4f)
                {
                    aCtrl.listenerForwardXY = {fx / fLen, fy / fLen};
                }
                if (wSnap.shelterOcclusionEnabled)
                {
                    firedodo_weather::readWeatherAudioShelterMetrics(
                        aCtrl.underRoof, aCtrl.enclosure, aCtrl.roofDistM);
                }
                aCtrl.underwaterFactor = firedodoComputeSmoothCameraSubmergence01();
                aCtrl.wetness = wSnap.wetness * wSnap.evalCoastalFrontSurfaceWakeAtXY(camPos.mV[VX], camPos.mV[VY]);
                aCtrl.sleetFactor = (wSnap.rainIntensity > 0.05f && wSnap.snowIntensity > 0.05f)
                    ? std::clamp(std::min(wSnap.rainIntensity, wSnap.snowIntensity) * 3.0f, 0.0f, 1.0f)
                    : 0.0f;
                // V18: Attenuate hail audio by coastal squall front weight just like rain and snow.
                aCtrl.hailIntensity = wSnap.hailIntensity * frontW;
                if (LLViewerRegion* regWater = gAgent.getRegion())
                {
                    const float waterZ = regWater->getWaterHeight();
                    const float altAboveWater = camPos.mV[VZ] - waterZ;
                    if (altAboveWater > -3.0f && altAboveWater < 26.0f)
                    {
                        // Cached radial horizontal distance-to-water probe (CPU RAM heightmap, zero GPU stall)
                        static LLVector3 sLastWaterProbePos(0.0f, 0.0f, -1e6f);
                        static F64 sLastWaterProbeTime = -10.0;
                        static float sCachedShoreProx = 0.0f;
                        const F64 nowSec = LLTimer::getTotalSeconds();
                        if ((nowSec - sLastWaterProbeTime) >= 0.15 ||
                            (camPos - sLastWaterProbePos).magVecSquared() > 0.25f)
                        {
                            sLastWaterProbeTime = nowSec;
                            sLastWaterProbePos = camPos;
                            float minDistM = 999.0f;
                            auto isWaterAt = [&](float px, float py) -> bool {
                                LLVector3 probePt(px, py, camPos.mV[VZ]);
                                LLVector3 localPt;
                                if (!LLWorld::getInstance()->resolveRegionAgent(localPt, probePt))
                                {
                                    return false;
                                }
                                return LLWorld::getInstance()->resolveLandHeightAgent(probePt) < (waterZ + 0.35f);
                            };
                            if (isWaterAt(camPos.mV[VX], camPos.mV[VY]))
                            {
                                minDistM = 0.0f;
                            }
                            else
                            {
                                static constexpr float kRadii[6] = {2.0f, 5.0f, 8.5f, 12.5f, 17.5f, 23.0f};
                                static constexpr float kCos8[8] = {1.0f, 0.7071f, 0.0f, -0.7071f, -1.0f, -0.7071f, 0.0f, 0.7071f};
                                static constexpr float kSin8[8] = {0.0f, 0.7071f, 1.0f, 0.7071f, 0.0f, -0.7071f, -1.0f, -0.7071f};
                                for (float r : kRadii)
                                {
                                    bool hit = false;
                                    for (int d = 0; d < 8; ++d)
                                    {
                                        if (isWaterAt(camPos.mV[VX] + kCos8[d] * r, camPos.mV[VY] + kSin8[d] * r))
                                        {
                                            minDistM = r;
                                            hit = true;
                                            break;
                                        }
                                    }
                                    if (hit) break;
                                }
                            }
                            // Squared smoothstep gives a gentle perceptual rolloff over ~23 m without a cliff at the edge.
                            const float tDist = std::clamp((minDistM - 1.5f) / 21.5f, 0.0f, 1.0f);
                            const float sDist = 1.0f - tDist * tDist * (3.0f - 2.0f * tDist);
                            sCachedShoreProx = sDist * sDist;
                        }
                        const float tAlt = std::clamp((altAboveWater - 3.0f) / 20.0f, 0.0f, 1.0f);
                        const float sAlt = 1.0f - tAlt * tAlt * (3.0f - 2.0f * tAlt);
                        const float altProx = sAlt * sAlt;
                        aCtrl.waterProximity01 = sCachedShoreProx * altProx;
                        aCtrl.oceanEnergy01 = (wSnap.waterWaveStrength > 1e-3f) ? std::clamp(wSnap.sea.heightM / 1.1f, 0.0f, 1.0f) : 0.0f;
                    }
                }
                aCtrl.lightningBoltId = wSnap.lightningBoltId;
                aCtrl.thunderCancelSerial = wSnap.thunderCancelSerial;
                aCtrl.lightningDistanceM = wSnap.lightningDistanceM;
                aCtrl.lightningDirXY = wSnap.lightningDirXY;
                if (wSnap.hasSnowFootstepAudio())
                {
                    firedodo_weather::readWeatherSnowFootstepEvent(
                        aCtrl.snowStepSerial, aCtrl.snowStepIntensity, aCtrl.snowStepPanR, aCtrl.snowStepIsSlush);
                }
            }
            firedodo_weather::WeatherAudioEngine::instance().update(aCtrl);
        }
    }
#endif
}
