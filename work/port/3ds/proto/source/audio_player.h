#ifndef MSR_AUDIO_PLAYER_H
#define MSR_AUDIO_PLAYER_H
/* 3DS audio playback layer on libctru NDSP (track: audioplayer; wiring: qa/integration/AUDIO-WIRE.md).
 *
 * MUTED BY DEFAULT, three independent locks (audioOutputPlan in audio_codec.h):
 *   1. compile time: unless the build defines AUDIO_ALLOW_SOUND (and not AUDIO_FORCE_MUTE) the master is pinned to 0.
 *      Use HW=1 for normal console audio.
 *   2. run time: AUDIO_INIT_TEST (any automated QA run) pins the master to 0; audioPlayerSetMuted(1) mutes at any time.
 *   3. audio.cfg: enabled=0 / master_volume=0 (the default, and a missing file) pin the master to 0.
 * Every master write goes through one gate that forces 0 while any lock holds; audioPlayerMasterAppliedMax() reports the
 * largest value ever given to the sink, so a log line proves silence.
 *
 * Sink: NULL by default (no ndspInit: buffers are decoded, hashed, and retired on a software clock at the stream rate);
 * NDSP only when audio.cfg has ndsp_output=1 (then the DSP really runs, still at master 0 while locked).
 * Channels: 0 music stream, 1-2 and 7-10 engine layers, 3-6 one-shot / looped SFX voices, of which the engine's reverse,
 * limiter and turbo loops borrow up to three while they sound (without an engine table 3-10 are all SFX voices).
 * Playback quality needs a listening test on the target console. */
#include "audio_codec.h"
#include <stdbool.h>

#define AUDIO_MAX_BANKS 4
#define AUDIO_INIT_TEST 1u     /* automated test run: master locked at 0 */
#define AUDIO_INIT_MUTED 2u    /* start with the runtime mute on (audioPlayerSetMuted(0) lifts it; locks still apply) */
#define AUDIO_INIT_TAP 4u      /* hash every buffer into the AUDIO tap even on a console build (audio.cfg audio_tap=1 does the same) */

typedef struct {
    int sink;                  /* AUDIO_SINK_NULL / AUDIO_SINK_NDSP (after any fallback) */
    unsigned muteReasons;      /* AUDIO_MUTE_* bits; 0 = audible */
    float masterApplied, masterAppliedMax, mixMax;
    uint32_t adds, underruns, ndspFallback;
    uint64_t digest;           /* audioTapDigest of the tap (all zero buffers when tapOn is 0) */
    int tapOn;                 /* 0 on a console run unless asked for: the tap costs two 64-bit multiplies per sample */
    uint32_t flushFailures;    /* DSP_FlushDataCache failures seen on music buffers (each retried on the next update) */
    uint32_t readersRetired;   /* reader threads that could not be joined within a slice and finished in the background */
    uint32_t hitches;          /* music stop/open calls that blocked the caller for more than 50 ms */
    int readerPriority, readerCore;   /* of the last music reader thread (-1 = none created); core -2 = default core */
} AudioPlayerStats;

/* root: pack root with trailing slash, e.g. "sdmc:/3ds/msr3ds/".  Returns 0 (any sink).  A failed ndspInit falls back to
 * the NULL sink, so the decode path still runs and is logged. */
int audioPlayerInit(const char *root, unsigned flags);
/* Boot-time prefetch for the frontend entry: reads audio.cfg once (kept until audioPlayerExit, so every later audioPlayerInit for the same
 * root skips the SD read) and, when audio.cfg or the build asks for the NDSP sink, runs ndspInit once and leaves it up exactly as
 * audioPlayerRelease does (the next audioPlayerInit takes it over; one that wants the NULL sink gives it back). Idempotent. Call it on
 * the game thread outside any frame loop. Playback after it is identical: audioPlayerInit decides everything from the same bytes.
 * A failed ndspInit changes nothing: audioPlayerInit tries again and falls back to the NULL sink with its notice, as before.
 * Does nothing while a player is open. Returns a mask of AUDIO_PREWARM_*; 0 = nothing left to do. */
enum { AUDIO_PREWARM_CFG = 1, AUDIO_PREWARM_DSP = 2, AUDIO_PREWARM_DSP_FAILED = 4, AUDIO_PREWARM_PLAYER_OPEN = 8 };
int audioPlayerPrewarm(const char *root);
/* Apply profile levels after init and before opening the race streams. */
void audioPlayerSetRaceLevels(unsigned music, unsigned effects, unsigned engine);
/* While the player is open, writes its music level 0..10 and its effects and engine slider bytes (the levels in effect,
 * whether or not audioPlayerSetRaceLevels was called). Closed: leaves all three as they are. */
void audioPlayerLevels(unsigned *music, unsigned *effectsByte, unsigned *engineByte);
/* The original's six effect categories (qa/evidence/T2-audio-settings.md S-1). OTHER_CARS carries the opponents' engine
 * voices (audioPlayerOpponentTick). */
enum { AUDIO_CAT_ENGINE, AUDIO_CAT_PLAYER_CAR, AUDIO_CAT_OTHER_CARS, AUDIO_CAT_AMBIENT, AUDIO_CAT_EVENT, AUDIO_CAT_MENU,
       AUDIO_CATEGORIES };
/* Volume byte 0..255 of categories 1..5 (audio_settings.c; ENGINE is ignored: it is the engine level above). Kept across
 * audioPlayerInit, so it may be called before it. */
void audioPlayerSetCategoryByte(unsigned category, unsigned byte);
/* The profile's sound mode: NDSP output stereo or mono (S-9). Effect gains and pans do not change (S-10). Kept across init. */
void audioPlayerSetStereo(int stereo);
/* Race start (S-5): categories 0..3 restart from 0 and rise by 8 per 30 Hz race frame (one Tick) to their slider bytes. */
void audioPlayerRaceFadeStart(void);
void audioPlayerRaceFadeTick(void);
/* False if the music reader is still owned by the worker after the join limit. Also shuts NDSP down, including an
 * NDSP left running by audioPlayerRelease. Safe to call when the player is not open. */
bool audioPlayerExit(void);
/* Like audioPlayerExit (readers joined, voices and wave buffers cleared, banks freed) but leaves ndspInit in place for
 * the next audioPlayerInit, so a race session handed over from the frontend (and back) runs one ndspInit for the whole
 * app. Call audioPlayerExit once at the very end to release the DSP. */
bool audioPlayerRelease(void);
/* Waits up to maxMs (polling 5 ms) for the one-shot SFX voices to finish so a hand-over does not cut a cue short.
 * Returns 1 if a voice was still playing at the cap. No wait on the NULL sink, while muted, or paused. */
int audioPlayerDrainSfx(unsigned maxMs);
/* Call once per frame to submit ready music buffers and advance the NULL sink clock. */
void audioPlayerUpdate(void);
/* Between save steps, submit ready music only. No reader waits, file
 * operations, bank completions, frame progression or mixer updates. */
void audioPlayerRefillMusic(void);
/* Player-visible reason sound cannot play (NDSP failed to start, e.g. "No sound: /3ds/dspfirm.cdc missing - run DSP1
 * once"), or NULL. Never blocks: the game keeps running on the silent NULL sink. */
const char *audioPlayerNotice(void);
/* Cheap check usable before audioPlayerInit (menus): NULL, or the notice for a missing /3ds/dspfirm.cdc. */
const char *audioPlayerPreflightNotice(void);
/* Runtime master mute; unmuting restores the planned master, which is 0 while any lock holds. */
void audioPlayerSetMuted(int muted);

/* Call while loading to prime the sink and start background refills. rel is under the pack root. */
int audioPlayerMusicOpen(const char *rel, int loop);
/* The same stream opened on the reader thread: returns at once; a clip that cannot be opened ends the voice instead of failing
 * here. For the frontend, where a synchronous open and first fill would stall the game thread. */
int audioPlayerMusicOpenAsync(const char *rel, int loop);
void audioPlayerMusicStop(void);
int audioPlayerMusicPlaying(void);
/* Gain 0..1 of that stream, now and for the next open (music_fade.h musicIndexGain). Not for the radio voices. */
void audioPlayerMusicSetGain(float gain);
/* The player's music volume 0..10 from audioPlayerSetRaceLevels (default 7). */
unsigned audioPlayerMusicSetting(void);

/* Two independent non-looping radio voices. root ends with '/'. */
int audioPlayerMusicVoiceOpenAt(int voice, const char *root, const char *rel);
void audioPlayerMusicVoiceStop(int voice);
int audioPlayerMusicVoiceBusy(int voice);
uint32_t audioPlayerMusicVoiceFrames(int voice);
uint32_t audioPlayerMusicVoiceRate(int voice);
void audioPlayerMusicVoiceGain(int voice, float gain);
void audioPlayerMusicVoicePause(int voice, int paused);

/* Checks the active circuit's optional table: 1 valid, 0 absent, negative invalid. */
int audioPlayerCheckCityTable(const char *circuit, AudioCityTable *info);

/* Tick transport for a verified listener/layout selection. */
void audioPlayerCitySetAxes(const float right[3], const float forward[3]);
void audioPlayerCityTick(unsigned night, unsigned weather, unsigned override,
                         const float eye[3], float near, int warm, unsigned localSeconds);
void audioPlayerCityStop(void);

/* E3-16 tunnel radio reception static (COMMONBANK progs 6 & 33 looped, category EVENT; borrows the last two city voices
 * while sounding). startVoices/stopVoices are edge flags; noiseByte is -1 (unchanged) or 0..255. */
void audioPlayerReceptionStop(void);
void audioPlayerReceptionTick(int startVoices, int stopVoices, int noiseByte);

/* Loads a .mss bank into linear memory; returns the slot (0..AUDIO_MAX_BANKS-1) or <0. */
int audioPlayerLoadBank(const char *rel);
/* Loads the common bank and the circuit's city bank now (after audioPlayerCheckCityTable succeeded), records them as audioPlayerCityTick would
 * on its first key (A.city.commonBank / A.city.bank), so the tick never loads one: the linearAlloc and SD read happen at the call, not in a
 * race frame. Idempotent (a bank already loaded, or one whose load failed, is not tried again); returns the number of banks loaded by this
 * call; 0 without the player or a city table. Call from the race load, after audioPlayerCheckCityTable. */
int audioPlayerPreloadCityBanks(void);
/* The same load on a helper thread: returns the reserved slot at once (or <0: -6 helper busy or not startable, the caller can
 * use audioPlayerLoadBank), nothing is read on the calling thread. The bank is usable when audioPlayerBankState says 1; the
 * game thread finishes the load inside audioPlayerUpdate. Cues on a slot that is not ready yet return -1. */
int audioPlayerLoadBankAsync(const char *rel);
/* 1 loaded, 0 still loading, <0 failed (-3 missing, -4 no memory, -5 bad file) or no such bank (-1). Never blocks. */
int audioPlayerBankState(int slot);
/* Waits for a bank that is still loading (at most the rest of its read), then answers like audioPlayerBankState. */
int audioPlayerBankWait(int slot);
void audioPlayerFreeBank(int slot);
/* Plays the first layer of SMPB program `prog`; pitch multiplies the entry rate; volume is the original's volume byte
 * divided by 255 (it goes through the level law of audio_codec.h with the SFX setting and the cue's category); pan -1..1.
 * Returns voice or <0. */
int audioPlayerPlayCue(unsigned category, int slot, int prog, float pitch, float volume, float pan, int loop);
/* PlayCue in category EVENT: the race countdown's (S-8). Every other cue names its category with PlayCue. */
int audioPlayerPlaySfx(int slot, int prog, float pitch, float volume, float pan, int loop);
void audioPlayerStopVoice(int voice);
/* Once per vehicle tick. X/Z are the pre-step displacement snapshot (car+0x3a0/+0x3a8). */
void audioPlayerRainStop(void);
void audioPlayerRainTick(int slot, unsigned weather, float squaredDistance);
void audioPlayerTyreStop(void);
void audioPlayerTyreTick(float slip, float speed, const int16_t surfaces[4]);
void audioPlayerTyreSeed(uint32_t seed);   /* tests: restart the cue's RNG stream (and its jitter) */
void audioPlayerContactStop(void);
void audioPlayerContactTick(unsigned contactFlags, float previousX, float previousZ,
                            float normalX, float normalZ);

/* Engine: uses the bank's engine table (car banks).  idle/max in the game's rpm units (CARS.INI MaxRevs). */
int audioPlayerEngineStart(int slot, float idleRpm, float maxRpm);
/* After audioPlayerEngineStart: >0 the six-layer retail law (audio/engine_layers.msel, sfx_engine.c) drives six voices;
 * else the engine is silent: 0 no table in the pack, <0 a table was present but refused (-1 unreadable, -2 invalid,
 * -3 does not match the bank).  The six layers use channels 1, 2 and 7..10; the generic SFX ring then has four voices
 * (see audio_player.c on the extra engine voices). */
int audioPlayerEngineLayerStatus(void);
/* "" while the six layers drive the engine (or no engine was started); else a log suffix saying why it is silent and what
 * to rebuild. */
const char *audioPlayerEngineSilentWhy(void);
/* Inputs of the six-layer mixer, one call per simulation step: the car's published rpm and throttle (0..1), signed gear
 * (-1 reverse), squared distance from the camera eye to the car origin (48 or more when the camera is past the cap), and
 * SoundPitch (signed, additive Q8).  Does nothing without a layer table. */
void audioPlayerEngineUpdateState(float rpm, float throttle, int gear, float distanceSq, int pitchTrimQ8);
/* Before the step: car is the 0x420+ byte car record (velocity x/z at +0x40/+0x48, driver kind at +0x418), def the CARS.INI
 * definition (Turbo at +0xfc; NULL = none). Feeds the reverse and turbo voices. */
/* Wheel impact one-shot (A4): compression[i] = wheel record i +0x08 float; rainBank = the weather bank slot or -1. */
void audioPlayerWheelImpactTick(const float compression[4], unsigned rainLevel, int rainBank);
void audioPlayerEngineCar(const uint8_t *car, const uint8_t *def);
/* Bank of the race's car (audio_codec.h, audioEngineBankForCar): writes "audio/sfx/<BANK>.mss" of the car's own SoundSet into
 * bankRel and returns 1 when the pack holds that bank and its layer table; returns 0 and leaves bankRel (the pack's selector
 * bank) alone otherwise.  *soundSet (optional) is the car's SoundSet, or -1 when vehicleRoot names no car. */
int audioPlayerEngineBankForCar(const char *vehicleRoot, char *bankRel, size_t size, int *soundSet);
void audioPlayerEngineSeed(uint32_t seed);   /* tests: restart the pop's random stream, after audioPlayerEngineStart */
void audioPlayerEngineFrameEnd(void);        /* once per rendered frame, after its simulation steps: ends the pop's dip */

/* Opponent engines (D17, qa/evidence/A2-opp-engine.md). One opponent as the sound sees it: index is the retail car list
 * index (the player is 0, so opponents are 1..), rpm and throttle are car+0x304 and car+0x324 as the sim publishes them,
 * pos is car+0x30..0x38. Only computer driven cars (car+0x418 == 0) are passed; the caller filters. */
typedef struct {
    int index; float rpm, throttle; float pos[3];
    float slip[4];              /* car+0xac, +0x118, +0x184, +0x1f0: per wheel slip (the skid voice, 0x8c028744) */
    uint16_t contactFlags;      /* car+0x344 (the impact voice, 0x8c028a48) */
    float velocity[3];          /* car+0x3a0 (the impact voice's speed: the step-start snapshot of car+0x40) */
} AudioOppCar;
#define AUDIO_OPP_CARS_MAX 8
#ifndef AUDIO_OPP_SLOTS
#define AUDIO_OPP_SLOTS 3     /* cars voiced at once, two city-pool channels each; measured in qa/evidence/A2-opp-engine.md (tests build with 2) */
#endif
/* Once per simulation step, after the player's engine step. The nearest cars within 240 units (AUDIO_OPP_SLOTS of them)
 * get the original's two looped engine voices each, on channels borrowed from the city pool (a voice that is not heard
 * returns them); eye is the listener, right and forward the camera axes. A car changes voice only when another is clearly
 * nearer for several steps. Does nothing while a race menu holds the sound or the player is paused. */
void audioPlayerOpponentTick(const AudioOppCar *cars, int count, const float eye[3], const float right[3],
                             const float forward[3]);
/* The original's base pitch of list index i (0x8c021b8c): 0x100 for car 0, then +4, -4, +8, -8 ... */
int audioOppBasePitch(int index);
/* Silences and forgets every opponent voice (race end, bank freed, shutdown). Idempotent. */
void audioPlayerOpponentStop(void);
void audioPlayerEngineStop(void);

float audioPlayerMasterVolume(void);       /* the master currently applied to the sink (0 unless every lock is open) */
float audioPlayerMasterAppliedMax(void);   /* largest master ever applied this session */
float audioPlayerHeadroom(void);           /* the port's headroom factor k (audio_codec.h) folded into every NDSP mix value; read only */
const char *audioPlayerStatus(void);
/* Race menu up (hold=1) or closed (0): silences the engine, tyre, contact, rain and city voices; holdMusic also pauses the
 * music stream. The race passes 0: race music keeps running and race_radio.c only sets its volume (E3-14). Idempotent. */
void audioPlayerRaceHold(int hold, int holdMusic);
void audioPlayerPause(void);    /* lifecycle: silence the sink, keep state and locks */
void audioPlayerResume(void);   /* lifecycle: re-apply the lock-gated master */
const AudioTap *audioPlayerTap(void);
void audioPlayerStats(AudioPlayerStats *out);
/* Stream queue of a music voice, allocated once by audioPlayerInit (E52): its depth in buffers of 4096 frames (the preferred 10, 4 after
 * a fallback, 0 = the voice cannot stream) and the linear bytes it holds (stereo worst case). Opens allocate nothing. */
int audioPlayerMusicVoiceDepth(int voice);
size_t audioPlayerMusicVoiceQueueBytes(int voice);
/* SD time of the music reader threads since boot (fopen, fread, fseek made on a reader thread; the game-thread synchronous open is not
 * counted). ticks: sum, reads: number of calls, maxTicks: the longest single call (since the last call with resetMax=1). All 268 MHz
 * ticks; ticks and reads wrap at 2^32: subtract an earlier snapshot with unsigned arithmetic. Game thread; lock-free. */
typedef struct { uint32_t ticks, reads, maxTicks; } AudioReaderIo;
void audioPlayerReaderIoTicks(AudioReaderIo *out, int resetMax);
/* Writes the AUDIO summary lines (one per active tap channel plus a totals line) through `line`. */
void audioPlayerLog(void (*line)(const char *text));
#endif
