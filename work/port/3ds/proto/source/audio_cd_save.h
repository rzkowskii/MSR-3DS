#ifndef MSR_AUDIO_CD_SAVE_H
#define MSR_AUDIO_CD_SAVE_H
/* Save-block persistence for D9 CD/Radio stereo settings (MSR.BIN 0x8c06949a / 0x8c069694, save +0x120..+0x170).
 * Header-only over saves_profile.h and settings_msr.h so audio_cd.c stays free of profile-store dependencies. */
#include "audio_cd.h"
#include "saves_profile.h"
#include "settings_msr.h"

/* Read retail stereo block (+0x120..+0x170) inside a SavesProfile. Absent block -> new-profile defaults (radioOn=true). */
static inline void audioCdReadSave(const SavesProfile *profile, AudioCdSettings *cfg)
{
    audioCdSettingsDefault(cfg);
    if (!profile || !cfg) return;
    if (!msrSettingsPresent(profile)) return;

    const int32_t radioOn = savesGetI32(profile, AUDIO_SAVE_OFF_RADIO_ON);
    const int32_t cdIdx = savesGetI32(profile, AUDIO_SAVE_OFF_CD_INDEX);
    const int32_t pCount = savesGetI32(profile, AUDIO_SAVE_OFF_PERSONAL_COUNT);
    const int32_t mode = savesGetI32(profile, AUDIO_SAVE_OFF_CD_PLAY_MODE);

    if (radioOn == 0 || radioOn == 1) cfg->radioOn = radioOn != 0;
    if (cdIdx >= 0 && cdIdx < (int32_t)AUDIO_CD_COUNT) cfg->cdIndex = (uint8_t)cdIdx;
    if (mode >= 0 && mode <= (int32_t)AUDIO_CD_MODE_SHUFFLE) cfg->playMode = (uint8_t)mode;
    if (pCount >= 0 && pCount <= (int32_t)AUDIO_CD_PERSONAL_MAX) {
        cfg->personalCount = (uint8_t)pCount;
        for (int32_t i = 0; i < pCount; i++) {
            int32_t tid = savesGetI32(profile, AUDIO_SAVE_OFF_PERSONAL_LIST + (uint32_t)i * 4u);
            if (tid < 0 || tid >= (int32_t)AUDIO_CD_TRACK_COUNT) tid = 0;
            cfg->personalTracks[i] = (uint8_t)tid;
        }
    }
}

static inline void audioCdWriteSave(SavesProfile *profile, const AudioCdSettings *cfg)
{
    if (!profile || !cfg) return;
    if (!msrSettingsPresent(profile)) msrSettingsInit(profile);
    savesSetI32(profile, AUDIO_SAVE_OFF_RADIO_ON, cfg->radioOn ? 1 : 0);
    savesSetI32(profile, AUDIO_SAVE_OFF_CD_INDEX, (int32_t)(cfg->cdIndex < AUDIO_CD_COUNT ? cfg->cdIndex : 0u));
    savesSetI32(profile, AUDIO_SAVE_OFF_CD_PLAY_MODE,
                (int32_t)(cfg->playMode <= AUDIO_CD_MODE_SHUFFLE ? cfg->playMode : AUDIO_CD_MODE_NORMAL));
    const uint8_t cnt = cfg->personalCount <= AUDIO_CD_PERSONAL_MAX ? cfg->personalCount : AUDIO_CD_PERSONAL_MAX;
    savesSetI32(profile, AUDIO_SAVE_OFF_PERSONAL_COUNT, (int32_t)cnt);
    for (uint8_t i = 0; i < cnt; i++) {
        const uint8_t tid = cfg->personalTracks[i] < AUDIO_CD_TRACK_COUNT ? cfg->personalTracks[i] : 0u;
        savesSetI32(profile, AUDIO_SAVE_OFF_PERSONAL_LIST + (uint32_t)i * 4u, (int32_t)tid);
    }
}
#endif
