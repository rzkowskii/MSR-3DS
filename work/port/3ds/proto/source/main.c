#include "main_state.h"
#include "vfs.h"
#include "save_audio.h"
#include "handheld_store.h"
#include "time_trial.h"
#include "saves_vms.h"
#include "effects_draw.h"

/* libctru gives the main thread a 32 KiB stack unless this says otherwise (compendium: Halo3DS and AC3DS set
 * 1 MiB). The original frontend pages stack menusFeDraw, feDrawPage and the touch loop's buffers on it. */
u32 __stacksize__ = 0x100000;

static const struct LabConfig {const char *name;RenderExp exp;} labConfigs[LAB_CONFIGS]={
	{"base",{0}},{"nocull",{.nocull=true}},{"notex",{.notex=true}},{"notransp",{.notransp=true}},
	{"opaqueonly",{.opaqueonly=true}},{"scissor2",{.scissor2=true}},{"far600",{.far=600.0f}},
	{"far450",{.far=450.0f}},{"far300",{.far=300.0f}},{"nocull+notex",{.nocull=true,.notex=true}},
	{"frontorder",{.frontorder=true}}};
/* The renderer is in render_*.c: render_frame draws a RenderFrame, render_city and render_car own what is drawn. */
bool dashboardSoundAvailable(void)
{
#ifdef MSR_HW_BUILD
	return !g_qaAutopilot;
#else
	return false;
#endif
}
static float camDbgFov[CAMDBG_MAX]; static int camDbgView[CAMDBG_MAX]; static int camDbgCount,camDbgIndex=-1;
static void camDbgLoad(void)
{
	camDbgCount=0;
	FILE *f=fopen("sdmc:/3ds/msr3ds/camdebug.txt","r");
	if (!f) return;
	float fov; int view;
	while (camDbgCount<CAMDBG_MAX && fscanf(f,"%f %d",&fov,&view)==2) {camDbgFov[camDbgCount]=fov;camDbgView[camDbgCount]=view;camDbgCount++;}
	fclose(f);
}       /* look-back held: retail negates the eye z offset */
void syncCheatsFromFlow(void)
{
	cheatsInit(&raceCheats);
	if (!frontendActive || !feFlow.pack) return;
	raceCheats.todHour = feFlow.cheatHour;
	raceCheats.enabled[CHEAT_TOD] = feFlow.cheatHour != 0;
	for (int i = 0; i < feFlow.pack->cheatCount && i < MENUS_MAX_CHEATS; i++) {
		int id = cheatsIdFromCode(feFlow.pack->cheats[i]);
		if (id >= 0 && id != CHEAT_TOD) raceCheats.enabled[id] = feFlow.cheatOn[i];
	}
	raceCheats.adjDist = feFlow.adjCamDist;
	raceCheats.adjHeight = feFlow.adjCamHeight;
	raceCheats.adjRigidity = feFlow.adjCamRigidity;
}

bool readGhostFromDisk(GhostReplay *g, const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	static uint8_t buf[GHOST_FILE_MAX];
	size_t n = fread(buf, 1, sizeof buf, f);
	fclose(f);
	return n >= GHOST_HEADER_SIZE && ghostLoadBytes(g, buf, n);
}

size_t writeGhostToDisk(const GhostReplay *g, const char *path)
{
	static uint8_t buf[GHOST_FILE_MAX];
	size_t n = ghostSaveBytes(g, buf, sizeof buf);
	if (!n) return 0;
	if (feStore.paths.dir[0] && feStore.fs.makeDir) feStore.fs.makeDir(feStore.fs.user, feStore.paths.dir);
	FILE *f = fopen(path, "wb");
	if (!f) return 0;
	size_t w = fwrite(buf, 1, n, f);
	if (fclose(f) != 0 || w != n) return 0;
	return n;
}

void startGhostPlayback(VehicleSim *sim)
{
	if (!sim || !ghostLoaded.loaded) { ghostPlayActive = false; return; }
	uint8_t carState[GHOST_CAR_STATE_SIZE];
	if (ghostPlayReset(&ghostLoaded, NULL, carState, NULL)) {
		memcpy(sim->car, carState, GHOST_CAR_STATE_SIZE);
		sim->lastContacts = 0;
		ghostPlayActive = true;
	}
}

/* The launch has a separate viewed slot, including anonymous attract races.
 * A failed load or teardown must never leave the camera pointing at a freed car. */
static int watchedSlot(void)
{
	const int i=demoPlan.viewedCar;
	return demoActive && opponentsActive && i>0 && i<raceCars.count && i<CAM_SLOTS &&
	       raceCars.car[i].live && raceCars.car[i].sim ? i : 0;
}

void retailCamRestart(void)
{
	memset(&retailCam,0,sizeof retailCam);
	memcpy(retailCam.presets,camRetailPresets,sizeof retailCam.presets);
	for (int i=0;i<CAM_PLAYERS;i++) retailCam.view[i]=camRaceView();
	retailCam.blendAlt[0]=retailCam.blendAlt[1]=retailCam.blendAlt[2]=0.8f;
	cheatsAdjCamApply(&raceCheats,&retailCam);
	camChaseInit(&retailCam,retailCamObjs);
	const int slot=watchedSlot();
	const float *cars[1]={(const float*)(slot ? raceCars.car[slot].sim->car : vehicleSim.car)};
	if (demoActive) retailCam.tvMode[0]=1;
	camChaseReset(&retailCam,cars,1);
	retailCamReady=true;
}
void retailCamTick(bool finished)
{
	if (!retailCamReady) return;
	uint8_t viewports=1;
	retailCam.view[0]=retailCamWantView;
	const int slot=watchedSlot();
	const unsigned char *car=slot ? raceCars.car[slot].sim->car : vehicleSim.car;
	CamChaseIn in={.player=0,.carMatrix=(const float*)car,.carHandle=(uint32_t)slot+1u,.carSlot=slot,.carRecord=0,
	    .replayFlag=demoActive,
	    .paused=0,.finished=finished,.lookBackHeld=retailCamLookBack,.humans=1,.blendAltOn=eventReady && cityEvent.start.go,.tickRate=(eventReady && eventConfig.blanks>0)?eventConfig.refresh/eventConfig.blanks:30.0f};
	camTvTick(&retailCam,retailCamObjs,&in,car,&viewports);   /* T6: chase, then trackside after the finish */
	camFinishFrame(&retailCamObjs[0]);
	camProbeTick(&retailCam,in.blendAltOn);   /* T6 host probe */
	camRaceMirrorStep(&retailCam,retailCamObjs,&in,camMirrorOn());
}
bool readCityAudioDate(CityDate *date)
{
	if (qaCamposeActive()) { qaCamposeSceneDate(date); return true; }   /* QA pose: the request's clock */
	time_t now=time(NULL);
	struct tm calendar;
	if (now==(time_t)-1 || !gmtime_r(&now,&calendar)) return false;
	*date=(CityDate){calendar.tm_hour,calendar.tm_min,calendar.tm_sec,
	                 calendar.tm_mday,calendar.tm_mon+1,calendar.tm_year+1900};
	return true;
}
static SavesRaceProgress profileProgress(int race)
{
	return race>=0 && race<SAVES_RACES ? feStore.settings.progress[race] : (SavesRaceProgress){0};
}
static unsigned long profileCreditBits(const SavesRaceProgress *progress)
{
	uint32_t bits=0;
	if (progress->scoreKnown) memcpy(&bits,&progress->score,sizeof bits);
	return (unsigned long)bits;
}
/* Prepare a working copy. A race interruption must leave the profile record intact. */
static void sessionBeginAttempt(void)
{
	if (!frontendActive || feFlow.launch.raceIndex<0) return;
	SavesRaceRecord r;
	if (fsessRecord(&feStore,feFlow.launch.raceIndex,&r))
		cityKudos.record=sessionKudosBeginWithJoker(&r,feFlow.launch.jokerActive);
}
bool eventVersus(void)
{
	return cityEvs.active && (eventSetup.mode==EVENT_ONE_ON_ONE || eventSetup.mode==EVENT_STREET_RACE);
}
/* A single writer. Keep the step history off the nested save stack. */
static SaveAudio saveAudio;
static void sessionSaveDone(u64 end,int race)
{
	saveAudioEnd(&saveAudio,&feStore.fs);
	if (!saveAudio.count) return;
	/* A few short records leave room for the result and profile in the race writer. */
	unsigned peak=0;
	char buf[336];
	size_t used=0;
	for (unsigned i=0;i<saveAudio.count;i++) {
		if (saveAudio.step[i].ticks>saveAudio.step[peak].ticks) peak=i;
		int n=snprintf(buf+used,sizeof(buf)-used," %s=%.1f",saveAudio.step[i].name,
		               (double)saveAudio.step[i].ticks*1000.0/SYSCLOCK_ARM11);
		if (n<0 || (size_t)n>=sizeof(buf)-used) break;
		used+=(size_t)n;
		if (used>sizeof(buf)-64 || i+1==saveAudio.count) {
			diagLog("PERF SAVESTEPS session=%u race=%d%s",residencyClock.session,race,buf);
			used=0;
		}
	}
	diagLog("PERF SAVETIMING session=%u race=%d total_ms=%.1f calls=%u refill_ms=%.1f slowest=%s peak_ms=%.1f tail_ms=%.1f",
	        residencyClock.session,race,(double)(end-saveAudio.start)*1000.0/SYSCLOCK_ARM11,saveAudio.calls,
	        (double)saveAudio.refill*1000.0/SYSCLOCK_ARM11,saveAudio.step[peak].name,
	        (double)saveAudio.step[peak].ticks*1000.0/SYSCLOCK_ARM11,(double)(end-saveAudio.last)*1000.0/SYSCLOCK_ARM11);
}
/* A CAR CHALLENGE has its own commit (qa/evidence/E10): one call from sessionCommit. */
static bool sessionCommitCarChallenge(void)
{
	if (feFlow.launch.mode!=EVENT_CAR_CHALLENGE || feFlow.launch.raceIndex<0 || feFlow.launch.freeDrive) return false;
	bool earned=false;
	if (eventReady) fsessCircuitAttempt(&feStore,&feFlow,eventKindLapBest(&cityKind));
	saveAudioBegin(&saveAudio,&feStore.fs);
	const SavesResult res=fsessFinishCarChallenge(&feStore,&feFlow,cityEvent.completed>0,cityEvent.bestMs,cityDistance.lastLap,&earned);
	sessionSaveDone(svcGetSystemTick(),feFlow.launch.raceIndex);
	diagLog("CAR CHALLENGE race=%d car=%d slot=%d completed=%u best_ms=%ld target_ms=%ld earned=%u save=%s distance=%.1f",
	        feFlow.launch.raceIndex,feFlow.carChallengeCar,feFlow.carChallengeSlot,cityEvent.completed,
	        (long)cityEvent.bestMs,(long)feFlow.launch.targetMs,(unsigned)earned,res==SAVES_OK ? "ok" : "failed",(double)cityDistance.lastLap);
	SavesGarageSlot won;
	if (earned && savesGarageGet(&feStore.profile,feFlow.carChallengeSlot,&won))
		diagLog("CAR OPTIONS slot=%d car=%d windows=%d transmission=%d abs=%d roofs=%d/%d/%d plate=\"%s\"",
		        feFlow.carChallengeSlot,(int)won.carIdent,(int)won.windowsTint,(int)won.transmission,(int)won.abs,(int)won.roofDay,
		        (int)won.roofNight,(int)won.roofRain,won.registration);
	return true;
}
/* ONE ON ONE / STREET RACE value proposed by the pre-race page (event_session.c). */
int32_t eventRequestValue(int handicapSec)
{
	SavesRaceRecord r={0};
	fsessRecord(&feStore,feFlow.launch.raceIndex,&r);
	return evsRequest(&eventSetup,handicapSec,feFlow.launch.requestValue,!fsessMenuSettings(&feStore).metric,r.flags,r.target100);
}
/* The other cars as event_session.c needs them: their own gate crossings. */
EvsGrid eventGrid(unsigned expected)
{
	EvsGrid g={.cars=1+(int)expected,
	    .known=opponentsActive && opponentGatesMapped && raceCars.count==1+(int)expected && raceCars.count<=EVS_CARS};
	g.finished[0]=eventConfig.laps && cityEvent.completed==eventConfig.laps;
	g.finishMs[0]=cityEvent.crossingMs;
	g.gates[0]=cityEvent.crossings;
	for (int i=1;g.known && i<raceCars.count;i++) {
		const OpponentGateProgress *p=&opponentProgress[i];
		if (!raceCars.car[i].live) g.known=false;
		g.finished[i]=p->finished;
		g.finishMs[i]=p->finishMs;
		g.gates[i]=p->started ? p->laps*3+(p->nextGate ? p->nextGate : 3) : 0;
	}
	aiRaceFillGrid(&raceCars,&g);   /* finishing places by the original's race order */
	return g;
}
/* Score the retail writers' record and show it where the other kinds' Kudos live. */
void sessionEventScore(void)
{
	EventRulesRecord record={0};
	EventRulesScore score={0};
	cityKudos.finalized=true;
	cityKudos.scored=evsScore(&cityEvs,&cityKudos,&record,&score);
	if (!cityKudos.scored) {
		cityKudos.score=(KudosScore){0};
		return;
	}
	cityKudos.record=(KudosRecord){.flags=record.flags,.requestedTargetHundreds=record.field2,.timeMs=record.value4,
	    .styleTenBits=record.styleTenBits,.styleSixBits=record.styleSixBits,.penaltyA=record.penaltyA,.penaltyB=record.penaltyB};
	cityKudos.score=(KudosScore){score.event,score.style,score.penalty,score.total,score.tenths,
	    score.outcome==EVENTRULES_PASSED ? KUDOS_PASSED : score.outcome==EVENTRULES_ABORTED ? KUDOS_ABORTED : KUDOS_FAILED};
}
/* The record of a ONE ON ONE / STREET RACE, and of any quit Chapter event (0x8c0c35dc runs after a quit). */
static void sessionEventFill(FsessResult *cr,bool abandoned)
{
	if (!cityEvs.active && !cityEvs.placesUnknown) return;
	if (cr->race<0 || cr->race!=cityEvs.raceIndex || !eventReady) return;
	if (!abandoned && eventSetup.mode!=EVENT_ONE_ON_ONE && eventSetup.mode!=EVENT_STREET_RACE &&
	    eventSetup.mode!=EVENT_CHALLENGE) return;
	if (abandoned) {
		const EvsGrid grid=eventGrid(eventSetup.opponentCount);
		evsFinishCircuit(&cityEvs,&cityKind,&cityEvent,&eventConfig,&grid);
		sessionEventScore();
		feFlow.result.scoreKnown=cityKudos.scored;
		feFlow.result.attemptKudos=cityKudos.scored ? cityKudos.score.total : 0.0f;
	}
	cr->retail=true;
	cr->haveRecord=cityEvs.resultReady && cityKudos.scored;
	if (cr->haveRecord) {
		fsessRecord(&feStore,cr->race,&cr->record);
		cr->record.flags=cityKudos.record.flags;
		cr->record.target100=cityKudos.record.requestedTargetHundreds;
		cr->record.value4=cityKudos.record.timeMs;
		/* 0x8c0c3240 writes the counters of a passed, completed run only. */
		if ((cityKudos.record.flags&(4|8))==(4|8)) sessionSavedFromKudos(&cr->record,&cityKudos.record);
		cr->scoreStatus=cityKudos.score.outcome==KUDOS_PASSED ? FSESS_SCORE_PASSED : FSESS_SCORE_VERIFIED;
		cr->scoreTotal=cityKudos.score.total;
		cr->scoreEvent=cityKudos.score.event;cr->scoreStyle=cityKudos.score.style;cr->scorePenalty=cityKudos.score.penalty;
	}
	diagLog("EVENT RESULT race=%d mode=%u circuit=%u/%u quit=%u places_unknown=%u ready=%u place=%d points=%d request=%ld"
	        " flags=0x%02x field2=%d value4=%ld scored=%u total=%.1f",
	        cr->race,eventSetup.mode,eventSetup.circuitIndex+1u,eventSetup.circuitCount,(unsigned)cityEvs.quit,
	        (unsigned)cityEvs.placesUnknown,(unsigned)cityEvs.resultReady,cityEvs.place,cityEvs.points,(long)cityEvs.request,
	        (unsigned)cityEvs.record.flags,cityEvs.record.field2,(long)cityEvs.record.value4,(unsigned)cityKudos.scored,
	        (double)cityKudos.score.total);
}
void sessionCommit(bool abandoned)
{
	if (sessionCommitCarChallenge()) return;
	const char *previousPhase=diagCurrentPhase();
	diagMark("frame-autosave");
	const u64 prepareStart=svcGetSystemTick();
	/* HOTFIX-3.1: a finished event is always recorded. eventKudosAfter finalizes the record
	 * (scored, or completed + best time when no Kudos packet binds, e.g. MSRE v2). */
	if (!abandoned && !cityKudos.finalized && eventReady && cityEvent.phase==EVENT_RESULTS) {
		kudosRecordFinishUnscored(&cityKudos.record,cityEvent.bestMs,eventKindTargetMs(&cityKind,&eventConfig));
		cityKudos.finalized=true;
	}
	FsessResult cr={.race=feFlow.launch.raceIndex,.abandoned=abandoned,
	    .haveRecord=!abandoned && cityKudos.finalized,.bestLapMs=feFlow.result.bestLapMs};
	if (eventReady && cityEvent.phase==EVENT_RESULTS && cr.race==-1 &&
	    !feFlow.launch.freeDrive && eventSetup.mode==feFlow.launch.mode) {
		const bool attackFinish=feFlow.launch.source==MENUS_SRC_TIMEATTACK &&
		    !abandoned && feFlow.result.finished;
		const bool quickEnd=feFlow.launch.source==MENUS_SRC_QUICK &&
		    (abandoned ? feFlow.result.abandoned : cityEvent.completed==eventConfig.laps);
		if (attackFinish || quickEnd)
			cr.timeAttackTimes=eventKindRouteBest(&cityKind);
	}
	if (cr.race>=0 && eventReady) cr.timeAttackTimes=eventKindLapBest(&cityKind);
	if (cr.haveRecord) {
		fsessRecord(&feStore,cr.race,&cr.record);     /* keeps +1 driver and +12 bytes */
		const int32_t storedValue=cr.record.value4;
		sessionSavedFromKudos(&cr.record,&cityKudos.record);
		if (cr.race>=0 && eventReady && eventSetup.mode==EVENT_TIMED_RUN) {
			EventRulesRecord record={.value4=storedValue};
			if (eventKindRecord(&cityKind,&cityEvent,&eventConfig,&record)) {
				cr.timedRunRecord=true;
				cr.record.target100=record.field2;
				cr.record.value4=record.value4;
			}
		}
		if (cityKudos.scored) {
			cr.scoreStatus=cityKudos.score.outcome==KUDOS_PASSED ? FSESS_SCORE_PASSED : FSESS_SCORE_VERIFIED;
			cr.scoreTotal=cityKudos.score.total;
			cr.scoreEvent=cityKudos.score.event;cr.scoreStyle=cityKudos.score.style;cr.scorePenalty=cityKudos.score.penalty;
		}
	}
	sessionEventFill(&cr,abandoned);
	if (!g_dashPage) {
		printf("\x1b[30;1H%-39.39s","AUTOSAVING - please wait");
		fflush(stdout);
	}
	diagBeginPhase("frame-autosave-write");
	SavesRaceProgress before=profileProgress(cr.race);
	const u32 distanceBefore=feFlow.launch.trialKind ? savesGetU32(&feStore.profile,SAVES_OFF_DISTANCE) : 0;
	bool recordStored;
	const u64 commitStart=svcGetSystemTick();
	if (feFlow.launch.source==MENUS_SRC_TIMEATTACK && eventReady && !feFlow.launch.freeDrive && !feFlow.launch.trialKind) {
		/* E27/E30 (T4, 13 Dec): the results routine 0x8c0c35dc stores the car's mileage for a garage car, finished or not */
		const int32_t slot=savesGetI32(&feStore.profile,SAVES_OFF_CURRENT_SLOT);
		if (slot>=0 && slot<SAVES_GARAGE_SLOTS) {
			const size_t off=SAVES_OFF_GARAGE+(size_t)slot*0x40u+0x24u;
			EventResultState taState={0};
			taState.completed=cityEvent.completed>0;
			EvrTimeAttack ta={.hiredCar=savesGetI32(&feStore.profile,SAVES_OFF_HIRED_CAR),.garageSlot=slot,
			    .driven=cityDistance.driven,.lastLap=cityDistance.lastLap,
			    .odometer=savesGetF32(&feStore.profile,off),.distanceTotal=savesGetF32(&feStore.profile,SAVES_OFF_DISTANCE)};
			const float startOdometer=ta.odometer;
			evrTimeAttackResults(&taState,&ta);
			if (ta.distanceStored) {
				savesSetF32(&feStore.profile,off,ta.odometer);
				savesSetF32(&feStore.profile,SAVES_OFF_DISTANCE,ta.distanceTotal);
			}
			diagLog("TIME ATTACK mileage slot=%ld hired=%ld start=%.1f end=%.1f total=%.1f stored=%u abandoned=%u",(long)slot,
			        (long)savesGetI32(&feStore.profile,SAVES_OFF_HIRED_CAR),(double)startOdometer,(double)ta.odometer,
			        (double)ta.distanceTotal,(unsigned)ta.distanceStored,(unsigned)abandoned);
		}
	}
	saveAudioBegin(&saveAudio,&feStore.fs);
	SavesResult res=fsessCommitResult(&feStore,&cr,&feFlow,&recordStored);
	const u64 commitEnd=svcGetSystemTick();
	sessionSaveDone(commitEnd,cr.race);
	if (cr.race >= 0) {
		if (feFlow.result.save != MENUS_RESULT_SAVE_UNCHANGED)
			feFlow.result.save = res == SAVES_OK ? MENUS_RESULT_SAVE_OK : MENUS_RESULT_SAVE_FAILED;
	}
	if (res == SAVES_CATALOG_MISMATCH &&
	    (cr.race >= 0 || feFlow.launch.source == MENUS_SRC_TIMEATTACK || cr.timeAttackTimes)) {
		fsessSyncFlow(&feStore, &feFlow);
		feFlow.result.save = MENUS_RESULT_SAVE_FAILED;
		feFlow.message = "Save uses a different event catalog";
	}
	if (feFlow.launch.trialKind && feFlow.pack) {
		const MenusLaunch *loan=&feFlow.launch;
		const MenusCircuit *course=menusFindCircuit(feFlow.pack,loan->circuit);
		const int target=loan->trialKind==MENUS_TRIAL_SPEED && (unsigned)loan->speedCity<MENUS_SPEED_EVENTS ?
		    feFlow.pack->speedEvent[loan->speedCity].race : course ? course->timeAttackRace : -1;
		SavesRaceRecord tr={0};
		const bool found=savesRaceGet(&feStore.profile,target,&tr);
		diagLog("TRIAL result kind=%d race=%d best_ms=%ld driver=%d stored=%d slot=%ld distance_changed=%d save=%s",
		        loan->trialKind,target,(long)savesTimeAttackBest(&feStore.profile,target),
		        found && (tr.flags & 8) ? tr.driver : -1,recordStored,(long)savesGetI32(&feStore.profile,SAVES_OFF_CURRENT_SLOT),
		        distanceBefore!=savesGetU32(&feStore.profile,SAVES_OFF_DISTANCE),savesResultName(res));
	}
	SavesRaceProgress progress=profileProgress(cr.race);
	if (cr.race >= 0 && feFlow.result.save==MENUS_RESULT_SAVE_OK) {
		feFlow.result.recordSaved=recordStored;
		feFlow.result.bestLapSaved=progress.bestLapMs!=before.bestLapMs;
	}
	SavesRaceRecord saved={0};
	fsessRecord(&feStore,cr.race,&saved);
	diagBeginPhase("frame-autosave-finish");
	char progressLine[256];
	fsessProgressLine(&feStore,&feFlow,progressLine,sizeof progressLine);
	diagLog("%s",progressLine);
	diagLog("PROFILE save timing race=%d abandoned=%d setup_ms=%.1f commit_ms=%.1f",cr.race,abandoned,
	        (double)(commitStart-prepareStart)*1000.0/SYSCLOCK_ARM11,
	        (double)(commitEnd-commitStart)*1000.0/SYSCLOCK_ARM11);
	diagLog("PROFILE commit race=%d abandoned=%d record=%d flags=0x%02x time_ms=%ld scored=%d save=%s kudos=%.1f chapter=%ld"
	        " timing_best_ms=%lu timing_write=%d credit_known=%d credit_bits=%08lx catalog=%016llx",cr.race,abandoned,recordStored,
	        (unsigned)saved.flags,(long)saved.value4,cityKudos.scored,savesResultName(res),savesKudos(&feStore.profile),
	        (long)savesHighestChapter(&feStore.profile),(unsigned long)progress.bestLapMs,progress.bestLapMs!=before.bestLapMs,
	        progress.scoreKnown,profileCreditBits(&progress),(unsigned long long)feStore.settings.catalogId);
	/* Score breakdown of this attempt (penalty = contact penalty, style = Style Kudos), so a console log shows why a total came out as it did. */
	diagLog("KUDOS result race=%d abandoned=%d finalized=%d scored=%d outcome=%d event=%.1f style=%.1f penalty=%.1f total=%.1f"
	        " flags=0x%02x inputs=%d style_points=%d chains=%d penalty_a=%d penalty_b=%d profile_kudos=%.1f unlocked=%d chapter_done=%d",
	        cr.race,abandoned,cityKudos.finalized,cityKudos.scored,cityKudos.scored ? (int)cityKudos.score.outcome : -1,
	        (double)cityKudos.score.event,(double)cityKudos.score.style,(double)cityKudos.score.penalty,(double)cityKudos.score.total,
	        (unsigned)cityKudos.record.flags,cityKudos.inputsKnown,cityKudos.style.points,cityKudos.style.chains,
	        cityKudos.contact.penaltyA,cityKudos.contact.penaltyB,(double)savesKudos(&feStore.profile),
	        feFlow.resultUnlocked,feFlow.resultChapterDone);
	if (!g_dashPage) {
		consoleClear();
		menus3dsDraw(&feFlow,true);
	}
	diagMark(previousPhase);
}
static void logResidencyPhases(const ResidencyClock *clock)
{
	for (unsigned i=0;i<clock->count;i++)
		diagLog("RESIDENCY session=%u phase=%s ms=%.1f linear_free=%lu",clock->session,
		        clock->name[i],clock->ms[i],(unsigned long)clock->linearFree[i]);
}
/* Module statics a previous race session left behind (MENUS.md open item 2). */
static void sessionReset(void)
{
	renderFrameReset();
	renderCityReset();
	renderCourseReset();
	simAvailable=simActive=false;simDrawOffset=0;
	retailCamReady=false;
	bodyRequested=bodyReady=cityDriving=false;
	eventRequested=eventReady=kudosRequested=kudosReady=false;
	eventKudosRestart(&cityKudos);
	memset(&vehicleParams,0,sizeof vehicleParams);
	renderCarReset();
}
const char *prepareRaceCollisionLookups(VehicleSimConfig *config)
{
	if (!raceWallQuery.order) {
		if (vehicleGroundGridInit(&raceGround,&collisionGrid,config->groundRgb)) return "ground lookup initialization failed";
		if (wallQueryGridInit(&raceWallQuery,&collisionGrid)) {
			vehicleGroundGridFree(&raceGround);
			wallQueryGridFree(&raceWallQuery);
			return "wall lookup initialization failed";
		}
		diagLog("GROUND colour result=%u",(unsigned)vehicleGroundGridLoadColours(&raceGround,AP("selected_ground_colour.bin")));
	}
	config->sharedGround=&raceGround;
	config->sharedWallQuery=&raceWallQuery;
	return NULL;
}
static bool selectedRouteStartHeight(float *height)
{
	RoutePoint start=routeSample(&selectedRoute,0);
	bool grounded=collisionProbeHeight(&collisionGrid,start.x,start.z,height);
	diagLog("ROUTE START x=%.3f y=%.3f z=%.3f grounded=%u",start.x,*height,start.z,grounded);
	return grounded;
}
/* Steering/pedals: controls.c (UX1; lane 3.6 linear retail response, port rest-noise dead zone). */
void drawHud(const Race *race, float fps, const AssetConfig *assets,
                    bool assetsReady, bool cityReady, bool inspectCity, bool nativeControls)
{
	if (g_dashPage) return;   /* the citro2d dashboard owns the bottom screen */
	printf("\x1b[1;1H"
	       "MSR 3DS                OWNER ASSETS\n\n"
	       "LAPS %3u       SPEED %5.1f KM/H    \n"
	       "THIS LAP              %7.2f S   \n"
	       "LAST LAP              %7.2f S   \n"
	       "BEST LAP              %7.2f S   \n\n"
	       "%-38s\n"
	       "PACK %-31s\n"
	       "FPS %5.1f\n\n"
	       "%-38.38s\n"
	       "%-38.38s\n"
	       "%-38s\n"
	       "C-stick Look  SELECT Page (hold:debug)\n"
	       "%-38s\n"
	       "START  Pause / exit\n",
	       race->laps, fabsf(race->speed) * 3.6f, race->elapsed, race->lastLap, race->bestLap,
	       !assetsReady ? "COPY YOUR OWN ASSET PACK TO SD" :
	       inspectCity ? (renderCityInfo().batches ? "CITY INSPECTION - MATERIALS" : "CITY INSPECTION - UNTEXTURED") :
	       cityDriving ? (renderCarInfo().batches ? "CITY DRIVE - SOURCE CAR / TEST PHYSICS" : "CITY DRIVE - PROXY / TEST PHYSICS") :
	       "STILL VIEW - NOTHING TO DRIVE",
	       !assets->present ? "manifest missing" :
	       !assetsReady ? "asset load failed" :
	       assets->city[0] ? (cityReady ? "manifest + city loaded" : "city load failed") :
	       "manifest loaded", fps,
	       g_ctlCfg.layout ? "Classic controls: see Options" : "A/ZR Throttle     B/ZL Brake",
	       g_ctlCfg.layout >= 4 ? "D-pad steer   Pad Up/Down camera" :
	       g_ctlCfg.layout ? "Circle Pad steer   D-Right camera" : "Circle Pad / D-pad   Steer / orbit",
	       g_ctlCfg.layout ? "Y Look behind" :
	       nativeControls ? (g_ctlCfg.manual ? "X Camera  Y Handbrake  R/L Gear" : "X Camera  Y Handbrake  Hold L Reverse")
	                      : g_dashUi ? "X Camera" : "X Camera  Y Restart",
	       g_dashUi ? "D-up overlay   Touch REPORT" : "D-up overlay   SELECT + Down report");
	/* Row 18 is written by nothing else here (rows 1-17 above, the event block from 19, CAM at 27). */
	printf("\x1b[18;1H%-39s",eventReady && rgWrongWayShown(wwCar) ? "WRONG WAY" : "");
	if (g_labLine[0]) printf("\x1b[26;1H%-39.39s",g_labLine);   /* P1 perf lab progress */
	if (camDbgCount>0 && camDbgIndex>=0) printf("\x1b[27;1HCAM %d/%d  FOV %5.2f DEG VERT  VIEW %d   ",camDbgIndex+1,camDbgCount,camDbgFov[camDbgIndex],camDbgView[camDbgIndex]);
	if (eventRequested) {
		if (!eventReady) printf("\x1b[19;1HEVENT DATA INVALID - DRIVING DISABLED\n");
		else {
			const char *phase=cityEvent.phase==EVENT_COUNTDOWN ? "COUNTDOWN" :
			    cityEvent.phase==EVENT_APPROACH ? "CROSS START LINE" :
			    cityEvent.phase==EVENT_RACING ? "RACING" : "RESULTS";
			static const char *const modeNames[9]={"HOTLAP","TIMED RUN","TIME ATTACK","ONE ON ONE",
			    "HEAD TO HEAD","STREET RACE","CHALLENGE","CHAMPIONSHIP","CAR CHALLENGE"};
			const bool quickRace=frontendActive && feFlow.launch.source==MENUS_SRC_QUICK &&
			    !feFlow.launch.freeDrive && eventSetup.mode==EVENT_STREET_RACE;
			printf("\x1b[19;1H%-13s C%u/%u %s        \n"
			       "%-20s %2u                 \n",
			       quickRace ? "QUICK RACE" : modeNames[eventSetup.mode],eventSetup.circuitIndex+1u,eventSetup.circuitCount,
			       opponentsActive ? "AI OPPONENTS" :
			       eventKindSupport(&eventSetup)==EVENT_KIND_SOLO ? "RULES WIP" : "NO OPPONENTS",
			       phase,eventCountdown(&cityEvent));
			if (cityKind.timedOut || (eventSetup.mode==1 && cityEvent.phase==EVENT_RACING))
				printf("TIME LEFT %6.3f S                \n",cityKind.timeLeftMs/1000.0f);
			if (eventConfig.laps)
				printf("LAPS %u/%"PRIu32"  NEXT SPLIT %u            \n",cityEvent.completed,eventConfig.laps,cityEvent.nextGate+1);
			else
				printf("LAPS %u  NEXT SPLIT %u               \n",cityEvent.completed,cityEvent.nextGate+1);
			const float best=cityEvent.bestMs==EVENT_NO_TIME ? 0 : cityEvent.bestMs/1000.0f;
			if (quickRace || eventSetup.mode==EVENT_TIME_ATTACK) printf("BEST %6.3f S                           \n",best);
			else printf("TARGET %6.3f  BEST %6.3f S        \n",eventKindTargetMs(&cityKind,&eventConfig)/1000.0f,best);
			if (cityKudos.scored) printf("KUDOS %6.1f - TARGET %s       \n",cityKudos.score.total,
			    cityKudos.score.outcome==KUDOS_PASSED ? "MET   " : "FAILED");
			else if (quickRace || eventSetup.mode==EVENT_TIMED_RUN || eventSetup.mode==EVENT_TIME_ATTACK)
				printf("TIMING ONLY                         \n");
			else if (kudosRequested && !kudosReady) printf("KUDOS DATA INVALID                  \n");
			else if (!kudosReady) printf("KUDOS DATA MISSING                  \n");
			else if (cityKudos.finalized && kudosReady && !cityKudos.inputsKnown)
				printf("KUDOS PENDING: CONTACT INPUTS        \n");
			else if (cityKudos.finalized && kudosReady) printf("KUDOS CALCULATION FAILED            \n");
			else printf("KUDOS: RACE IN PROGRESS              \n");
			printf("STYLE %d CHAINS %d INPUTS %s         \n",cityKudos.style.points,cityKudos.style.chains,
			    cityKudos.inputsKnown ? "SUPPORTED" : "PENDING");
			printf("E %6.1f S %6.1f P %6.1f             \n",
			    cityKudos.score.event,cityKudos.score.style,cityKudos.score.penalty);
		}
	}
	/* The bottom console is CPU-written; Citro3D presents only the top target. */
	gfxFlushBuffers();
}
/* ------------------------------------------------------------------ audio (qa/integration/AUDIO-WIRE.md) */
void audioDiagLine(const char *text) {diagLog("%s",text);}
void audioCsvLine(const char *text) {if (audioCsv) fprintf(audioCsv,"# %s\n",text);}
/* ------------------------------------------------------------------ main */
/* V15: Attract Demo frame counter (live Ghost Attack I/O lives in ghost_replay.h, X1). */
static unsigned g_demoTicks;

/* UX1 dashboard data from the live race state (display only; nothing here feeds the simulation). */
static void fillDash(DashData *d,const Race *race,const VehicleSimState *player,const char *objective,bool bottom)
{
	d->demoMode = frontendActive && feFlow.launch.demoMode;
	d->demoElapsedSec = (float)g_demoTicks / 60.0f;
	const MenusSpeedRecord *speedRecord=frontendActive && feFlow.launch.trialKind==MENUS_TRIAL_SPEED &&
	    (unsigned)feFlow.launch.speedCity<MENUS_SPEED_EVENTS ? &feFlow.trials.speed[feFlow.launch.speedCity] : NULL;
	{ const int taC=frontendActive && feFlow.launch.source==MENUS_SRC_TIMEATTACK && feFlow.selectedCircuit>=0 && feFlow.selectedCircuit<MENUS_MAX_CIRCUITS ? feFlow.selectedCircuit : -1;
	  AiBrain *hudBrain=aiRaceBrain(&raceCars);
	  d->hudCovered=hudRaceFill(&d->hud,eventReady ? &cityEvent : NULL,&eventSetup,&cityKind,&(HudRaceInput){.wrongWay=rgWrongWayShown(wwCar)!=0,.scoring=(kudosReady || (eventVersus() && cityEvs.scoreInputs)) && cityKudos.inputsKnown,.hit=cityKudos.contact.cooldown!=0,.styleHeld=cityKudos.style.accumulator,.chain=cityKudos.style.points!=cityKudos.style.anchor,.fieldKnown=!eventSetup.opponentCount || (opponentsActive && opponentGatesMapped),
	      .recordMs=speedRecord ? speedRecord->best : taC>=0 ? feFlow.timeAttackSavedMs[taC] : 0,
	      .recordSplits={speedRecord ? speedRecord->splits[0] : taC>=0 ? feFlow.timeAttackSavedSplits[taC][0] : 0,
	                     speedRecord ? speedRecord->splits[1] : taC>=0 ? feFlow.timeAttackSavedSplits[taC][1] : 0},
	      .driver0=aiRaceDrivers(&raceCars),.aiClock=hudBrain ? aiRF(&hudBrain->mem,0x8c545718u) : 0.0f,
	      .rules=cityEvs.active ? &cityEvs.rules.s : NULL,.rulesLap=cityEvs.rules.cars[0].lap,.rulesSplit=cityEvs.rules.cars[0].sector,
	      .odometerOn=true,.odometerM=hudRaceOdometerValue()}); }
	d->metric=!frontendActive || feStore.settings.units==1;
	d->mapHidden=frontendActive && feStore.settings.inGameMap==0;
	d->speed=fabsf(race->speed)*(d->metric?3.6f:2.2369363f);
	d->gear=1;d->idleRpm=800.0f;
	if (player) {
		d->speed=player->speedMph*(d->metric?1.609344f:1.0f);
		d->gear=player->gear;d->rpm=player->engineRpm;d->maxRevs=player->maxRevs;
	}
	d->currentMs=d->lastMs=d->bestMs=d->split1Ms=d->split2Ms=-1;
	d->lap=0;
	if (!bottom && !eventReady) return;
	d->phase=frontendActive && feFlow.launch.freeDrive && feFlow.launch.source==MENUS_SRC_CHAPTER
	    ? "PRACTICE" : "FREE DRIVE";
	d->circuit=frontendActive && !eventReady ? feFlow.launch.circuit : NULL;
	if (eventReady) {
		d->laps=eventConfig.laps;
		d->lap=cityEvent.completed+1;
		if (frontendActive && eventSetup.mode==EVENT_TIMED_RUN && feFlow.launch.circuitCount>1) {
			d->stage=feFlow.launch.circuitIndex+1;
			d->stages=feFlow.launch.circuitCount;
		}
		d->phase=cityEvent.phase==EVENT_COUNTDOWN ? "COUNTDOWN" : cityEvent.phase==EVENT_APPROACH ? "CROSS THE LINE" :
		    cityEvent.phase==EVENT_RACING ? "RACING" : "FINISHED";
		if (cityEvent.phase==EVENT_COUNTDOWN) d->countdown=(int)eventCountdown(&cityEvent);
		/* eventStep rebases the lap clock at each start-line crossing. */
		d->remainingClock=eventSetup.mode==EVENT_TIMED_RUN;
		if (d->remainingClock)
			d->currentMs=cityKind.timeLeftMs;
		else if (cityEvent.phase==EVENT_RACING) d->currentMs=cityEvent.clock-cityEvent.startMs;
		else if (cityEvent.phase==EVENT_RESULTS) d->currentMs=cityEvent.lastMs;
		/* Splits, history, standings and map positions only appear on the lower LCD. */
		if (!bottom) return;
		if (cityEvent.completed) d->lastMs=cityEvent.lastMs;
		if (cityEvent.bestMs!=EVENT_NO_TIME) d->bestMs=cityEvent.bestMs;
		{ const unsigned rows=eventCompletedLapRows(&cityEvent);
		  const unsigned sRow=(cityEvent.split>0 && rows<EVENT_MAX_LAPS) ? rows : (rows>0 ? rows-1 : 0);
		  if (cityEvent.split>=1 || rows>0) {
		      if (cityEvent.times[sRow][2]>0 && cityEvent.times[sRow][2]<EVENT_NO_TIME) d->split1Ms=cityEvent.times[sRow][2];
		      if ((cityEvent.split>=2 || (cityEvent.split==0 && rows>0)) && cityEvent.times[sRow][1]>0 && cityEvent.times[sRow][1]<EVENT_NO_TIME) d->split2Ms=cityEvent.times[sRow][1];
		  }
		  const unsigned keep=rows>4 ? 4 : rows;
		  d->lapHistoryCount=keep;
		  d->lapHistoryFirst=keep ? (cityEvent.completed>=keep ? cityEvent.completed-keep+1 : 1) : 1;
		  for (unsigned k=0;k<keep;k++) d->lapHistoryMs[k]=cityEvent.times[rows-keep+k][0]; }   /* X3: V13 splits & lap history */
		if (eventSetup.mode==EVENT_HOTLAP && eventSetup.subtype<=HOTLAP_AVERAGE && eventConfig.targetMs) {
			int32_t measured=eventHotlapTime(&cityEvent,eventSetup.subtype);
			if (measured>0 && measured<EVENT_NO_TIME) {
				d->deltaValid=true;
				d->deltaMs=measured-eventKindTargetMs(&cityKind,&eventConfig);
			}
		}
		if (eventSetup.mode == EVENT_TIME_ATTACK && frontendActive &&
		    feFlow.launch.source == MENUS_SRC_TIMEATTACK && feFlow.pack &&
		    cityEvent.phase == EVENT_RACING) {
			int circuit = feFlow.selectedCircuit;
			if (circuit >= 0 && circuit < feFlow.pack->circuitCount) {
				int32_t reference = 0, measured = 0;
				if (cityEvent.split > 0 && cityEvent.split <= 2) {
					unsigned split = cityEvent.split;
					reference = speedRecord ? speedRecord->splits[split - 1] : feFlow.timeAttackSavedSplits[circuit][split - 1];
					measured = cityEvent.times[eventCompletedLapRows(&cityEvent)][3 - split];
					d->deltaLabel = split == 1 ? "S1 BEST" : "S2 BEST";
				} else if (cityEvent.completed > 0) {
					reference = speedRecord ? speedRecord->best : feFlow.timeAttackSavedMs[circuit];
					measured = cityEvent.lastMs;
					d->deltaLabel = "LAP BEST";
				}
				if (reference > 0 && measured > 0 && measured < EVENT_NO_TIME) {
					d->deltaValid = true;
					d->deltaMs = measured - reference;
				}
			}
		}
		d->objective=objective;
		if (cityKudos.scored) snprintf(d->kudos,sizeof d->kudos,"KUDOS %.1f %s",cityKudos.score.total,
		    cityKudos.score.outcome==KUDOS_PASSED ? "MET" : "FAILED");
		else if (kudosReady && cityKudos.inputsKnown)
			snprintf(d->kudos,sizeof d->kudos,"STYLE %d",cityKudos.style.points);
		else if (kudosReady)
			snprintf(d->kudos,sizeof d->kudos,"Style input lost");
		else if (evsOwnsResult(&cityEvs) && cityEvs.scoreInputs && cityKudos.inputsKnown)
			snprintf(d->kudos,sizeof d->kudos,"STYLE %d",cityKudos.style.points);
		else if (frontendActive && feFlow.launch.raceIndex>=0) {
			const bool timingOnly=eventSetup.mode!=EVENT_HOTLAP ||
			    eventKindSupport(&eventSetup)!=EVENT_KIND_SOLO;
			snprintf(d->kudos,sizeof d->kudos,"%s",timingOnly ? "Timing only" :
			    kudosRequested ? "Kudos input unusable" : "Kudos input missing");
		}
	} else if (race->timing) d->currentMs=(int32_t)(race->elapsed*1000.0f);
	d->playerValid=true;d->playerX=race->x;d->playerZ=race->z;d->playerYaw=race->yaw;
	for (int i=1;opponentsActive && i<raceCars.count && d->opponents<DASH_MAX_OPPONENTS;i++) {
		if (!raceCars.car[i].live) continue;
		float position[3];vehicleSimGetPosition(raceCars.car[i].sim,position);
		d->oppCar[d->opponents]=(unsigned)i;
		d->standingCar[i]=raceCars.car[i].source==RACE_INPUT_GHOST ? "GHOST" : raceCars.car[i].ident;
		d->oppX[d->opponents]=position[0];d->oppZ[d->opponents]=position[2];d->opponents++;
	}
	if (opponentsActive && raceCars.count>1) {
		unsigned n=raceCars.count>DASH_MAX_OPPONENTS+1 ? DASH_MAX_OPPONENTS+1 : (unsigned)raceCars.count;
		int rank[DASH_MAX_OPPONENTS+1]={0};
		for (unsigned i=0;i<n;i++) { int p=aiRacePlace(&raceCars,(int)i); rank[i]=p ? p : aiRaceRank(&raceCars,(int)i); }
		dashSortStandings(d->standingsOrder,rank,n); d->standingsCount=n;
	}   /* X3: V13 standings */
	d->soundAvailable=dashboardSoundAvailable();
	d->soundOn=g_soundOn && d->soundAvailable;
	d->soundNotice=d->soundAvailable ? audioPlayerNotice() : NULL;
	d->gearboxAvailable=player!=NULL;
	d->manual=d->gearboxAvailable && !vehicleSim.config.automatic;
	d->handbrake=player && player->handbrake;
	d->cameraName=camRaceName();
}
TickCaptureState captureRaceState(const VehicleSimState *state)
{
	return (TickCaptureState){
		.x=state->x, .y=state->y, .z=state->z, .yaw=state->yaw, .speed=state->speed,
		.phase=cityEvent.phase, .laps=cityEvent.completed, .nextGate=cityEvent.nextGate,
		.crossings=cityEvent.crossings, .contacts=state->contactFlags, .scored=cityKudos.scored,
		.clockMs=cityEvent.clock, .crossingMs=cityEvent.crossingMs, .bestMs=cityEvent.bestMs,
		.kudosTenths=cityKudos.score.tenths,
	};
}
/* Returns true if the system closed the app while the error was displayed. */
static bool waitOnLoadError(const char *phase, const char *error, const char *startAction)
{
	if (aptShouldClose()) return true;
	diagPhase(phase);
	diagLog("INIT ERROR: %s",error);diagFlush();
	printf("\n%s\nPress START to %s.\n",error,startAction);
	fflush(stdout);
	gfxFlushBuffers();
	while (aptMainLoop()) {
		hidScanInput();
		if (hidKeysDown() & KEY_START) return false;
		gspWaitForVBlank();
		diagProgress();
	}
	return true;
}
const char *collisionGridError(CollisionLoadResult result)
{
	static const char *const errors[] = {
		[COLLISION_LOAD_OK] = NULL,
		[COLLISION_LOAD_MISSING] = "Selected collision grid is missing",
		[COLLISION_LOAD_INVALID] = "Selected collision grid contains invalid data",
		[COLLISION_LOAD_IO] = "Could not read the selected collision grid from SD",
		[COLLISION_LOAD_MEMORY] = "Not enough memory for the selected collision grid",
		[COLLISION_LOAD_CANCELLED] = "cancelled",
		[COLLISION_LOAD_MISMATCH] = "Collision grid belongs to a different circuit pack",
	};
	return errors[result];
}
static CollisionLoadResult loadRaceCollisionGrid(RaceLoadControl *load, const uint32_t *expectedHash)
{
	diagBeginPhase("load-collision-grid");
	const u64 started=svcGetSystemTick();
	CollisionLoadResult result=collisionLoadGridMatchingWithProgress(&collisionGrid,AP("selected_collision.bin"),
	                                                                expectedHash,continueRaceLoad,load);
	const double elapsedMs=(double)(svcGetSystemTick()-started)*1000.0/SYSCLOCK_ARM11;
	const char *error=collisionGridError(result);
	diagLog("COLLISION selected_collision.bin %s",error ? error : "ready");
	if (result==COLLISION_LOAD_OK && expectedHash)
		diagLog("COLLISION binding=verified hash=%08lx",(unsigned long)*expectedHash);
	diagLog("COLLISION LOAD session=%u result=%u elapsed_ms=%.1f cells=%lu vertices=%lu",
	        residencyClock.session,(unsigned)result,elapsedMs,
	        result==COLLISION_LOAD_OK ? (unsigned long)collisionGrid.cellCount : 0ul,
	        result==COLLISION_LOAD_OK ? (unsigned long)collisionGrid.vertexCount : 0ul);
	return result;
}
void observeQaReplayTick(QaReplaySector *s,const DriveReplaySimObservation *observation,
                                VehicleSimPad pad,float before,float after)
{
	if (!s->ticks) s->entrySpeed=s->peakSpeed=before;
	s->ticks++;
	s->peakSpeed=fmaxf(s->peakSpeed,after);
	s->fullThrottle+=pad.throttle==255;
	s->fullThrottleBelowTarget+=pad.throttle==255 && before<observation->targetSpeed;
	s->brake+=pad.brake!=0;
	s->coast+=pad.throttle==0 && pad.brake==0;
	s->preview+=observation->targetSpeed<observation->profileSpeed;
	s->previewPedal+=observation->previewReducedPedal;
	s->steerClipped+=observation->steeringClipped;
	s->dynamicSteerClipped+=observation->dynamicSteeringClipped;
	s->speedCap+=observation->atSpeedCap;
	s->profileSum+=observation->profileSpeed;
	s->targetSum+=observation->targetSpeed;
	s->maxPreviewDrop=fmaxf(s->maxPreviewDrop,observation->profileSpeed-observation->targetSpeed);
}
void logQaReplaySector(const QaReplaySector *s,unsigned attempt,unsigned crossing,float exitSpeed)
{
	if (!s->ticks) return;
	diagLog("QA REPLAY sector v=1 attempt=%u crossing=%u ticks=%u entry_mps=%.2f exit_mps=%.2f peak_mps=%.2f"
	        " profile_mean_mps=%.2f target_mean_mps=%.2f max_preview_drop_mps=%.2f full_throttle=%u"
	        " full_throttle_below_target=%u brake=%u coast=%u preview=%u preview_pedal=%u steer_clipped=%u"
	        " dynamic_steer_clipped=%u speed_cap=%u",attempt,crossing,s->ticks,s->entrySpeed,exitSpeed,s->peakSpeed,
	        s->profileSum/s->ticks,s->targetSum/s->ticks,s->maxPreviewDrop,s->fullThrottle,s->fullThrottleBelowTarget,
	        s->brake,s->coast,s->preview,s->previewPedal,s->steerClipped,s->dynamicSteerClipped,s->speedCap);
}
static bool benchmarkFilePresent(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	fclose(f);
	return true;
}
/* Load one pack and own its race resources through the exit, error or completed benchmark. */
static const char *selectedAssetIdentity(const AssetConfig *assets, const MenusFlow *flow, const char *circuit,
                                         const MenusVehicle *vehicle)
{
	const struct { const char *name, *expected, *actual, *error; } fields[] = {
		{"circuit", circuit, assets->circuitId, "Wrong circuit in selected pack"},
		{"car", vehicle ? vehicle->carId : menusVar(flow->pack, "PackedCarId", ""),
		 assets->vehicleId, "Wrong vehicle in selected circuit pack"},
		{"paint", vehicle ? vehicle->paintSlot : menusVar(flow->pack, "PackedPaintSlot", ""),
		 assets->vehiclePaintSlot, "Wrong vehicle paint in selected circuit pack"},
		{"model", vehicle ? vehicle->renderModel : menusVar(flow->pack, "PackedRenderModel", ""),
		 assets->vehicleRenderModel, "Wrong vehicle model in selected circuit pack"},
	};
	for (unsigned i=0;i<sizeof fields/sizeof fields[0];i++) {
		if (i==0 && !vehicle && !assets->circuitId[0]) continue;
		if (fields[i].expected && *fields[i].expected && strcmp(fields[i].expected,fields[i].actual)) {
			diagLog("ASSET identity mismatch field=%s expected=%s packed=%s",fields[i].name,fields[i].expected,
			        fields[i].actual[0] ? fields[i].actual : "(missing)");
			return fields[i].error;
		}
	}
	return NULL;
}
static CityDate sceneSystemDate(void)
{
	const time_t now=time(NULL);
	struct tm date;
	if (now==(time_t)-1 || !gmtime_r(&now,&date)) return (CityDate){0};
	return (CityDate){date.tm_hour,date.tm_min,date.tm_sec,date.tm_mday,date.tm_mon+1,date.tm_year+1900};
}
/* A vehicle folder of the pack laid over the circuit's own identity: the garage's shared vehicles, and the QA pose request's car=. */
/* D38: the PLAYER's car folder is the pack's home city (menusHomeRegion, sf on the USA disc) in every city; opponents, ghosts
 * and anything that stands for them keep the circuit's region (menusVehicleRegionPath). A pack without the player's home-city
 * files still races on the circuit's region, with one log line a load; both missing is the caller's named error. */
static bool vehicleExportReadable(const char *root)
{
	FILE *f=fopen(rootAsset(root,"vehicle_export.txt"),"rb");
	if (f) fclose(f);
	return f!=NULL;
}
static bool sharedVehicleRoot(const MenusVehicle *vehicle,const char *circuit,bool player,const MenusPack *pack,bool logFallback,
                              char *root,size_t size)
{
	if (player) {
		if (menusPlayerVehicleRegionPath(vehicle,SD_ROOT,pack,"",root,size) && vehicleExportReadable(root)) return true;
		if (!menusVehicleRegionPath(vehicle,SD_ROOT,circuit,"",root,size) || !vehicleExportReadable(root)) return false;
		if (logFallback)   /* the menu's probeSd (menus_3ds.c) has logged it already, once a car */
			diagLog("HOMECITY car %s has no %s files: circuit region used (%s)",vehicle->slug,menusHomeRegion(pack,NULL),circuit);
		return true;
	}
	return menusVehicleRegionPath(vehicle,SD_ROOT,circuit,"",root,size);
}
static const char *overlaySharedVehicle(AssetConfig *assets,const MenusVehicle *vehicle,bool player,const MenusPack *pack,
                                        bool logFallback,const char *circuit,char *vehicleRoot,size_t rootSize)
{
	if (!circuit || !assets->circuitId[0] || strcmp(circuit,assets->circuitId))
		return "Wrong circuit in shared pack";
	if (!sharedVehicleRoot(vehicle,circuit,player,pack,logFallback,vehicleRoot,rootSize))
		return player ? "Shared vehicle files missing in the home city and in the circuit's region" : "Shared vehicle path unavailable";
	AssetConfig overlay;
	const char *error=loadAssetConfig(&overlay,rootAsset(vehicleRoot,"vehicle_export.txt"),true,"MSRVEXPORT1",NULL);
	if (error) return error;
	char declaredRoot[128];
	if (!menusVehicleRegionPath(vehicle,SD_ROOT,overlay.circuitId,"",declaredRoot,sizeof declaredRoot) ||
	    strcmp(vehicleRoot,declaredRoot))
		return "Wrong registration region in vehicle export";
	if (!overlay.vehicleMeshFnv[0] || !overlay.vehicleParamsFnv[0] ||
	    !overlay.vehiclePoseFnv[0] || !overlay.vehicleMaterialsCrc[0])
		return "Incomplete shared vehicle identity";
	/* The rule: the circuit's own config stays; ONLY the vehicle fields come from the export. A new circuit field (a sidecar
	 * like city_cells or city_pvs, a sky field, a scene field) is therefore kept without touching this function; copying the
	 * circuit's fields into the export's config instead dropped cityCells and cityPvs for every shared vehicle (13 Dec 2026).
	 * A new field a vehicle export declares goes in the list below. host/scripts/event-othercar-load.txt checks the result. */
	AssetConfig merged=*assets;
#define VEHICLE_FIELD(f) memcpy(&merged.f,&overlay.f,sizeof merged.f)
	VEHICLE_FIELD(mesh); VEHICLE_FIELD(vehicleId); VEHICLE_FIELD(vehiclePaintSlot); VEHICLE_FIELD(vehicleRenderModel);
	VEHICLE_FIELD(vehiclePose); VEHICLE_FIELD(vehiclePoseFnv); VEHICLE_FIELD(vehicleMeshFnv); VEHICLE_FIELD(vehicleParamsFnv);
	VEHICLE_FIELD(vehicleMaterialsCrc); VEHICLE_FIELD(vehicleDriverMounts); VEHICLE_FIELD(vehicleDriverArchive);
	VEHICLE_FIELD(vehicleDriverGroup); VEHICLE_FIELD(window); VEHICLE_FIELD(playerWindow); VEHICLE_FIELD(highlight);
	VEHICLE_FIELD(lighting); VEHICLE_FIELD(lamps); VEHICLE_FIELD(steeringWheel); VEHICLE_FIELD(secondaryWindow);
	VEHICLE_FIELD(interior);
#undef VEHICLE_FIELD
	*assets=merged;
	return NULL;
}
/* E24: every car in Watch Demo is AI-controlled. Resolve the whole field
 * before loading slot zero so it uses the same paint and physics as the
 * selected opponent, without disturbing the current garage selection. */
static bool planDemo(const char *circuit)
{
	if (feFlow.launch.exhibition) {
		demoPlan=*menus3dsExhibitionPlan();
		return demoPlan.carCount>0;
	}
	if (feFlow.launch.demoIndex<0)
		return qrBuildQuickDemo(&fePack,circuit,feFlow.launch.quickOppCar,feFlow.launch.quickOppColour,
		                        &feFlow.randState,&demoPlan);
	uint8_t groupOpen[CAR_GROUP_MAX];
	for (int g=0;g<CAR_GROUP_MAX;g++) groupOpen[g]=feFlow.profile.carGroupOpen[g] ? 1u : 0u;
	return qrBuildPackDemo(&fePack,feFlow.launch.demoIndex,
	                       feFlow.launch.demoMode ? QR_DEMO_ATTRACT : QR_DEMO_OPTIONS,
	                       groupOpen,&feFlow.randState,&demoPlan);
}
const char *loadRaceAssets(AssetConfig *assets,const char *baseRoot,bool frontend,const char *circuit,
                                  const CityDate *rtc,char *sceneRoot,char *vehicleRoot,size_t rootSize)
{
	assetPathFrom(baseRoot,sceneRoot,rootSize,"");
	if (!sceneRoot[0]) return "Circuit pack path is too long";
	const char *error=loadAssetConfig(assets,rootAsset(baseRoot,"manifest.txt"),frontend,"MSR3",NULL);
	if (error) return error;
	ScenePhase phase=!strcmp(assets->sceneVariant,"night") ? SCENE_NIGHT : SCENE_DAY;
	int homeGmt=assets->sceneHasHomeGmt ? assets->sceneHomeGmt : 0;
	if (frontend) {   /* D28 (T5, 13 Dec): one zone for the menu and the race: the session's choice, else the profile's, else the pack's default */
		int zone=feStore.defaultHomeGmt;
		if (!evbHomeGmtOverride(&zone)) msrSettingsHomeGmt(&feStore.profile,&zone);
		homeGmt=zone;
	}
	citytimeSetHomeGmt(homeGmt);
	diagLog("HOME ZONE race home_gmt=%d frontend=%d",homeGmt,(int)frontend);   /* D28 host proof: the zone the race uses */
	if (assets->sceneHasHomeGmt) {
		if (circuit && strcmp(circuit,assets->circuitId)) return "Wrong circuit in selected pack";
		if (!sceneClockSelect(assets->circuitId,rtc,homeGmt,&phase))
			return "Could not select scene from console clock";
		bool night=phase==SCENE_NIGHT;
		diagLog("SCENE clock circuit=%s home_gmt=%d date=%04d-%02d-%02d hour=%02d:%02d:%02d selected=%s phase=%d",
		        assets->circuitId,homeGmt,(int)rtc->year,(int)rtc->month,(int)rtc->day,
		        (int)rtc->hour,(int)rtc->minute,(int)rtc->second,night ? "night" : "day",(int)phase);
		if (night) {
			assetPathFrom(baseRoot,sceneRoot,rootSize,"night/");
			if (!sceneRoot[0]) return "Night scene path is too long";
			AssetConfig alternate;
			uint32_t hash;
			error=loadAssetConfig(&alternate,rootAsset(sceneRoot,"manifest.txt"),true,"MSR3",&hash);
			if (error) return error;
			if (hash!=(uint32_t)strtoul(assets->nightManifestFnv,NULL,16))
				return "Night manifest differs from circuit pack";
			if (strcmp(alternate.sceneVariant,"night") || alternate.sceneHasHomeGmt ||
			    alternate.skyVariant!=assets->skyVariant ||
			    strcmp(alternate.circuitId,assets->circuitId) || strcmp(alternate.routeFnv,assets->routeFnv) ||
			    strcmp(alternate.vehicleId,assets->vehicleId) ||
			    strcmp(alternate.vehiclePaintSlot,assets->vehiclePaintSlot) ||
			    strcmp(alternate.vehicleRenderModel,assets->vehicleRenderModel) ||
			    strcmp(alternate.vehicleMeshFnv,assets->vehicleMeshFnv) ||
			    strcmp(alternate.vehicleParamsFnv,assets->vehicleParamsFnv))
				return "Night scene does not match selected circuit pack";
			*assets=alternate;
		}
	}
	if (assets->skyVariant) {
		if (!sceneSkyName(assets->circuitId,phase,assets->skyVariant,assets->skyName))
			return "Could not name the selected scene sky";
		if (phase==SCENE_DAWN || phase==SCENE_DUSK) {
			snprintf(assets->skyTexturePath,sizeof assets->skyTexturePath,"textures/%s.tex",assets->skyName);
			memcpy(assets->skyCrc,phase==SCENE_DAWN ? assets->dawnSkyCrc : assets->duskSkyCrc,sizeof assets->skyCrc);
		}
	}
	assetPathFrom(sceneRoot,vehicleRoot,rootSize,"");
	if (!frontend && qaCamposeCarRequested()) {   /* a pose request with car=NAME paint=N: that vehicle and paint from the pack */
		if (!qaCamposeCarResolve(assets->circuitId)) return "CAMPOSE car= or paint= is not in the pack";
		const MenusVehicle car={.slug=qaCamposeCarSlug(),.sharedCircuit=true};
		error=overlaySharedVehicle(assets,&car,true,NULL,true,assets->circuitId,vehicleRoot,rootSize);   /* the posed car stands for the player's */
		return error ? error : qaCamposeCarVerify(assets->vehicleId,assets->vehiclePaintSlot);
	}
	if (!frontend) return NULL;
	const MenusVehicle *vehicle=menusRaceVehicle(&feFlow);
	if (feFlow.launch.watchDemo) {
		if (!planDemo(assets->circuitId)) return "Could not build demo field";
		const bool night=!strcmp(assets->sceneVariant,"night");
		const char *slug=qrFindVehicleSlug(&fePack,demoPlan.carIdx[0],demoPlan.colour[0],night,false,NULL);
		if (slug) {
			vehicle=NULL;
			for (int i=0;i<fePack.vehicleCount;i++)
				if (fePack.vehicles[i].sharedCircuit && !strcmp(fePack.vehicles[i].slug,slug)) {
					vehicle=&fePack.vehicles[i];
					break;
				}
			if (!vehicle) return "Missing lead car in demo";
			diagLog("DEMO lead=%s",slug);
		} else if (feFlow.launch.demoIndex>=0 && fePack.demoGrids[feFlow.launch.demoIndex].count) {
			return "Missing lead car in demo";
		}
	}
	if (vehicle && vehicle->sharedCircuit) {
		error=overlaySharedVehicle(assets,vehicle,true,feFlow.pack,false,circuit,vehicleRoot,rootSize);
		if (error) return error;
	}
	return selectedAssetIdentity(assets,&feFlow,circuit,vehicle);
}
/* D35. The race packet supplies the rain flag, after the scene has been
 * chosen. Use the same check for later circuits before admitting the race.
 * A showroom choice without a garage record stays exactly as selected. */
const char *loadRaceRoof(AssetConfig *assets,const char *circuit,bool wet,char *vehicleRoot,size_t rootSize)
{
	if (feFlow.launch.watchDemo) return NULL;
	const MenusVehicle *choice=menusRaceVehicle(&feFlow);
	if (!choice || !choice->sharedCircuit) return NULL;
	const bool night=!strcmp(assets->sceneVariant,"night");
	const int style=fsessRaceRoof(&feStore,&feFlow,choice->carId,wet,night);
	if (style<0) return NULL;
	const MenusVehicle *variant=qrRoofVariant(feFlow.pack,choice,style);
	diagLog("CAR ROOF car=%s wet=%d night=%d preferred=%d model=%s",choice->carId,wet,night,style,variant->renderModel);
	if (variant==choice) return NULL;
	const char *error=overlaySharedVehicle(assets,variant,true,feFlow.pack,false,circuit,vehicleRoot,rootSize);
	return error ? error : selectedAssetIdentity(assets,&feFlow,circuit,variant);
}
bool chapterPacketIdentity(const EventSetup *setup,const MenusLaunch *launch)
{
	return setup->version==2 && setup->raceIndex==launch->raceIndex &&
	    setup->chapter==launch->chapter && setup->mode==launch->mode &&
	    setup->circuitIndex==launch->circuitIndex && setup->circuitCount==launch->circuitCount;
}
bool chapterPacketRules(const EventConfig *config,const MenusLaunch *launch)
{
	return config->laps==(unsigned)launch->laps &&
	    (launch->targetMs<0 || config->targetMs==(uint32_t)launch->targetMs);
}
static int raceSession(int benchmarkRace, bool hostTimingRequested, QaReplayProfile qaReplayProfile, QaDisplay qaDisplay,
                       const CityDate *sceneDate)
{
	sessionReset();
	resultsHoldReset(&g_resultsHold);
	RaceRadio radio={0};
	RaceSounds sounds={0};
	AudioStereoUi stereoUi={0};
	sessionError=NULL;
	residencyBegin(&residencyClock,&residencySessions,svcGetSystemTick(),SYSCLOCK_ARM11);
	diagStartSession(residencyClock.session);
	VfsStats vfsStart;
	vfs_get_stats(&vfsStart);
	diagPhase("load-manifest");
	const unsigned long linearAtEntry=linearSpaceFree();
	unsigned long linearAtReady=0;
	u64 runStart=0,runEnd=0;
	bool raceLogDrained=true;
	unsigned diagFrameNo=0;
	unsigned viewKey=~0u,viewAttempt=0,viewFrame=0;
	bool vehicleSubmitLogged=false;
	unsigned freeDriveViewAttempt=0;
	unsigned reducedSceneFrames=0;
	bool firstDriveFrameLogged=false;
	int sessionEnd=SESSION_EXIT;
	FILE *renderLog=NULL;
	bool timingFinished=false;
	TickCapture capture={0};
	DriveReplaySim *qaReplay=NULL;
	unsigned qaReplayTicks=0,qaReplayContactTicks=0,qaReplayGroundLostTicks=0;
	QaReplaySector qaSector={0};
	bool qaReplayFailed=false;
	unsigned timingAttempt=1;
	unsigned resultsSubmittedAttempt=0;
	unsigned captureHz=0;
	bool residencyPhasesLogged=false;
	const char *initError = NULL;
	const char *runError = NULL;
	RaceLoadView loadView = {0};
	RaceLoadControl load = {0};
	SceneFog sceneFog = {0};
	AssetConfig assets;
	char vehicleRoot[sizeof g_assetRoot];
	char meshPath[sizeof(ASSET_ROOT) + sizeof(assets.mesh)];
	char texturePath[sizeof(ASSET_ROOT) + sizeof(assets.texture)];
	char cityPath[sizeof(ASSET_ROOT) + sizeof(assets.city)];
	char cityArchivePath[sizeof(ASSET_ROOT) + sizeof(assets.cityTextureArchive)];
	char skyPath[sizeof(ASSET_ROOT) + sizeof(assets.sky)];
	if (!pollRaceLoad(&load)) goto loadCancelled;
	if (frontendActive && feFlow.launch.circuit && benchmarkRace < 0 && !hostTimingRequested &&
	    !g_qaAutopilot && !qaDisplay.consoleHud && !benchmarkFilePresent(baseAsset("render_test.txt")) &&
	    !gpuProbeRequested(baseAsset("gpu_probe.txt")) && !benchmarkFilePresent(SD_ROOT "diag_test.txt")) {
		load.playerEnabled = true;
		load.armed = !(hidKeysHeld() & KEY_B);
		load.touchArmed = !(hidKeysHeld() & KEY_TOUCH);
		const MenusCircuit *entry = menusFindCircuit(feFlow.pack, feFlow.launch.circuit);
		loadView.input = &load;
		loadView.circuit = feFlow.launch.circuit;
		loadView.name = entry ? entry->name : NULL;
		drawRaceLoad(&loadView, LOAD_VIEW_CIRCUIT, 0);
	}
	{
		PackStatus ps;
		char packMsg[200];
		diagBeginPhase("load-pack-stamp");
		const u64 packCheckStart = svcGetSystemTick();
		PackResult pr = packCheckWithProgress(g_assetRoot, PACK_PART_CORE, PACK_VERIFY_VEHICLE,
		                                    &ps, continueRaceLoad, &load);
		const double packCheckMs = (double)(svcGetSystemTick() - packCheckStart)*1000.0/SYSCLOCK_ARM11;
		packMessage(&ps, packMsg, sizeof packMsg);
		diagLog("PACK %s id=%s schema=%d files=%u indexed=%u dir_reads=%u %s", packResultName(pr), ps.packId,
		        ps.schema, ps.files, ps.indexedFiles, ps.directoryReads, ps.detail);
		diagLog("PACK CHECK elapsed_ms=%.1f", packCheckMs);
		if (pr == PACK_ERR_CANCELLED) goto loadCancelled;
		/* Packs built before 6.4 have no PACK.txt: warn but keep loading. */
		if (pr != PACK_OK && pr != PACK_ERR_NO_STAMP) {
			static char packError[200];
			snprintf(packError, sizeof packError, "%s", packMsg);
			initError = packError;
			goto cleanup;
		}
		if (pr == PACK_ERR_NO_STAMP && !loadView.circuit) printf("%.39s\n", "Note: pack has no PACK.txt stamp");
	}
	if (!pollRaceLoad(&load)) goto loadCancelled;
	diagMark("load-manifest");
	const int loadedHour=feFlow.launch.quickHour,loadedRain=feFlow.launch.rain,loadedFog=feFlow.launch.fog;
	citytimeForceHour(frontendActive ? feFlow.cheatHour : 0,
	                  frontendActive && feFlow.launch.source==MENUS_SRC_QUICK ? loadedHour : 0);
	initError=loadRaceAssets(&assets,g_assetRoot,frontendActive,feFlow.launch.circuit,sceneDate,
	                         g_sceneRoot,vehicleRoot,sizeof vehicleRoot);
	if (initError) goto cleanup;
	diagLog("SCENE circuit=%s variant=%s",assets.circuitId[0] ? assets.circuitId : "-",
	        assets.sceneVariant[0] ? assets.sceneVariant : "legacy");
	if (strcmp(g_sceneRoot,g_assetRoot)) {
		PackStatus ps;
		PackResult pr=packCheckWithProgress(g_sceneRoot,PACK_PART_CORE,PACK_VERIFY_VEHICLE,&ps,continueRaceLoad,&load);
		if (pr==PACK_ERR_CANCELLED) goto loadCancelled;
		if (pr!=PACK_OK) {
			static char scenePackError[200];
			packMessage(&ps,scenePackError,sizeof scenePackError);
			initError=scenePackError;
			goto cleanup;
		}
	}
	assetPath(texturePath, sizeof texturePath, assets.texture);
	assetPath(cityPath, sizeof cityPath, assets.city);
	assetPath(cityArchivePath, sizeof cityArchivePath, assets.cityTextureArchive);
	assetPath(skyPath, sizeof skyPath, assets.sky);
	RESIDENCY_MARK("manifest");
	if (!pollRaceLoad(&load)) goto loadCancelled;

	/* Validate frontend event timing before allocating graphics or opening audio. */
	bool namedRace=frontendActive && feFlow.launch.raceIndex>=0;
	const bool freeDrive=frontendActive && feFlow.launch.freeDrive;
	const bool timeAttack=frontendActive && feFlow.launch.source==MENUS_SRC_TIMEATTACK;
	const bool quickRace=frontendActive && feFlow.launch.source==MENUS_SRC_QUICK && !freeDrive;
	const bool trial=timeAttack && feFlow.launch.trialKind!=0;
	const bool routeRequired=namedRace || freeDrive || timeAttack || quickRace;
	const bool circuitBound=assets.routeFnv[0]!='\0';
	const bool routePreflight=routeRequired || circuitBound;
	const uint32_t collisionHash=(uint32_t)strtoul(assets.collisionFnv,NULL,16);
	const uint32_t *expectedGridHash=circuitBound ? &collisionHash : NULL;
	char eventRel[RACE_EVENT_REL_BYTES]="selected_event.bin";
	char eventPath[sizeof(ASSET_ROOT) + sizeof eventRel];
	char routePath[sizeof(ASSET_ROOT) + sizeof("selected_route.txt")];
	RouteFingerprint routeFingerprint={0};
	uint32_t eventPacketHash=0;
	if (namedRace) {
		const MenusLaunch *launch=&feFlow.launch;
		if (!launch->circuitCount || launch->circuitCount > MENUS_MAX_EVENT_CIRCUITS ||
		    launch->circuitIndex >= launch->circuitCount) {
			initError="Chapter circuit slot is out of range";
			goto cleanup;
		}
		snprintf(eventRel,sizeof eventRel,"events/R%03d_C%u.bin",launch->raceIndex,launch->circuitIndex);
	}
	assetPath(eventPath,sizeof eventPath,eventRel);
	assetPath(routePath,sizeof routePath,"selected_route.txt");
	if (routePreflight) {
		diagMark("load-selected-route");
		if (!routeLoadWithFingerprint(&selectedRoute,routePath,&routeFingerprint,true) || !routeFingerprint.available) {
			initError="Selected circuit route could not be loaded and verified";
			goto cleanup;
		}
		if (circuitBound && routeFingerprint.hash!=(uint32_t)strtoul(assets.routeFnv,NULL,16)) {
			initError="Route belongs to a different circuit pack";
			goto cleanup;
		}
		diagLog("ROUTE binding=%s hash=%08lx",circuitBound ? "verified" : "legacy",
		        (unsigned long)routeFingerprint.hash);
		if (!continueRaceLoad(&load)) goto loadCancelled;
	}
	if (namedRace) {
		diagMark("load-chapter-packet");
		const MenusLaunch *launch=&feFlow.launch;
		AssetPacketStatus packet=eventReadForRoute(&eventConfig,&eventSetup,eventPath,&routeFingerprint,&eventPacketHash);
		if (packet!=ASSET_PACKET_READY) {
			const char *status=packet==ASSET_PACKET_MISSING ? "missing" :
			    packet==ASSET_PACKET_IO ? "io-error" : "invalid";
			diagLog("FRONTEND event packet=%s status=%s",eventRel,status);
			initError=packet==ASSET_PACKET_MISSING ? "Race file missing from the circuit pack" :
			    packet==ASSET_PACKET_IO ? "Could not read the race file from SD" :
			    "Race file is invalid or belongs to a different route";
			goto cleanup;
		}
		bool identityMatches=chapterPacketIdentity(&eventSetup,launch);
		bool rulesMatch=chapterPacketRules(&eventConfig,launch);
		if (!identityMatches || !rulesMatch) {
			diagLog("FRONTEND rejected %s: packet v=%u race=%ld chapter=%ld mode=%u slot=%u count=%u laps=%lu target=%lu",
			        eventRel,eventSetup.version,(long)eventSetup.raceIndex,(long)eventSetup.chapter,eventSetup.mode,
			        eventSetup.circuitIndex,eventSetup.circuitCount,(unsigned long)eventConfig.laps,(unsigned long)eventConfig.targetMs);
			diagLog("FRONTEND expected race=%d chapter=%d mode=%d slot=%u count=%u laps=%d target=%ld",
			        launch->raceIndex,launch->chapter,launch->mode,launch->circuitIndex,
			        launch->circuitCount,launch->laps,(long)launch->targetMs);
			initError=identityMatches ? "Selected race laps or target differ from the menu" :
			                            "Selected race packet identifies a different event";
			goto cleanup;
		}
		eventRequested=true;
		RESIDENCY_MARK("chapter-packet");
		if (!pollRaceLoad(&load)) goto loadCancelled;
		const RaceLoadStatus stages=raceCheckLaterStages(launch,sceneDate,&load,&initError);
		if (stages==RACE_LOAD_CANCELLED) goto loadCancelled;
		if (stages!=RACE_LOAD_OK) goto cleanup;
	} else if (timeAttack || quickRace) {
		snprintf(eventRel,sizeof eventRel,"events/time_attack.bin");
		assetPath(eventPath,sizeof eventPath,eventRel);
		char legacyPath[sizeof eventPath];
		assetPath(legacyPath,sizeof legacyPath,"selected_event.bin");
		bool legacy=false;
		const unsigned courseMode = feFlow.launch.watchDemo ? EVENT_STREET_RACE : (unsigned)feFlow.launch.mode;
		const unsigned courseLaps = feFlow.launch.watchDemo ? 1u : (unsigned)feFlow.launch.laps;
		AssetPacketStatus packet=eventReadCourseForRoute(&eventConfig,&eventSetup,eventPath,legacyPath,
		    &routeFingerprint,courseMode,courseLaps,&eventPacketHash,&legacy);
		if (packet!=ASSET_PACKET_READY) {
			initError=packet==ASSET_PACKET_MISSING ? "Circuit timing file missing from the circuit pack" :
			    packet==ASSET_PACKET_IO ? "Could not read the circuit timing file from SD" :
			    "Circuit timing file is invalid or belongs to a different route";
			goto cleanup;
		}
		if (legacy) snprintf(eventRel,sizeof eventRel,"selected_event.bin");
		/* Demos have no lap limit. Keep the course's four-second start
		 * (E4-grid-all-race-kinds, 0x8c0123fc). Releasing ahead of the AI
		 * clock made the first collision step consume four seconds of travel. */
		if (feFlow.launch.watchDemo) eventConfig.laps = 0;
		if (trial || quickRace) {
			eventSetup.rain=(uint8_t)loadedRain;eventSetup.fog=(uint8_t)loadedFog;
		}
		if (trial) {
			const SavesGarageSlot *car=&feFlow.launch.trialCar;
			diagLog("TRIAL kind=%d city=%d circuit=%s car=%d paint=%d rain=%d fog=%d staged_m=%.3f",
			        feFlow.launch.trialKind,feFlow.launch.speedCity,feFlow.launch.circuit,(int)car->carIdent,
			        (int)car->colourIndex,loadedRain,loadedFog,(double)car->odometerM);
			/* Log only stock Speed Challenge plates. Trial files can contain personal plates. */
			if (feFlow.launch.trialKind==MENUS_TRIAL_SPEED)
				diagLog("TRIAL loan model=%s paint=%d plate=[%.8s]",assets.vehicleId,(int)car->colourIndex,car->registration);
		}
		if (quickRace) {
			if (!feFlow.launch.watchDemo && feFlow.launch.quickOppCount > 0) {
				eventSetup.mode = (uint8_t)(feFlow.launch.quickOppCount == 1 ? EVENT_ONE_ON_ONE : EVENT_STREET_RACE);
				eventSetup.opponentCount = (uint32_t)feFlow.launch.quickOppCount;
			}
			diagLog("QUICK RACE hour=%d rain=%d fog=%d opps=%d demo=%d",loadedHour,loadedRain,loadedFog,
			        feFlow.launch.quickOppCount,(int)feFlow.launch.watchDemo);
		}
		eventRequested=true;
		if (!pollRaceLoad(&load)) goto loadCancelled;
	}
	if (frontendActive) {
		initError=loadRaceRoof(&assets,feFlow.launch.circuit,(namedRace || quickRace || trial) && eventSetup.rain,
		                       vehicleRoot,sizeof vehicleRoot);
		if (initError) goto cleanup;
	}
	if (strcmp(vehicleRoot,g_sceneRoot)) {
		PackStatus ps;
		PackResult pr=packCheckWithProgress(vehicleRoot,PACK_PART_CORE,PACK_VERIFY_VEHICLE,&ps,continueRaceLoad,&load);
		if (pr==PACK_ERR_CANCELLED) goto loadCancelled;
		if (pr!=PACK_OK) {
			static char vehiclePackError[200];
			packMessage(&ps,vehiclePackError,sizeof vehiclePackError);
			initError=vehiclePackError;
			goto cleanup;
		}
	}
	assetPathFrom(vehicleRoot,meshPath,sizeof meshPath,assets.mesh);
	/* Explicit GPU probes can still run before the collision grid is required. */
	const bool collisionPreflight=routePreflight && !gpuProbeRequested(baseAsset("gpu_probe.txt"));
	float routeStartY=0.0f;
	bool routeGrounded=false;
	if (collisionPreflight) {
		const CollisionLoadResult result=loadRaceCollisionGrid(&load,expectedGridHash);
		if (result==COLLISION_LOAD_CANCELLED || !pollRaceLoad(&load)) goto loadCancelled;
		if (result!=COLLISION_LOAD_OK) {initError=collisionGridError(result);goto cleanup;}
		RESIDENCY_MARK("collision-grid");
		if (freeDrive) {
			routeGrounded=selectedRouteStartHeight(&routeStartY);
			if (!routeGrounded) {
				initError="Could not find a road surface at the route start";
				goto cleanup;
			}
		}
	}

	diagPhase("load-gpu");
	if (!renderFrameOpenGpu(&initError)) goto cleanup;
	bool *const cacheRangesReady=renderFrameCacheRanges();
	RESIDENCY_MARK("gpu");

	if (!loadView.circuit) {
		printf("\x1b[2JLoading MSR 3DS loader...\n");
		printf("SD root: %s\n", ASSET_ROOT);
		printf("manifest: %s\n", assets.present ? "found" : "not found");
	}

	diagMark("load-car");
	drawRaceLoad(&loadView, LOAD_VIEW_GEOMETRY, 0);
	if (!renderCourseBuild()) {
		initError = "Could not prepare scene vertex buffers";
		goto cleanup;
	}
	uint32_t carMeshHash = 0;
	bool carMeshRead = false, meshOk = false;
	const RaceLoadStatus carLoad=renderCarLoadMesh(&assets,vehicleRoot,meshPath,frontendActive,&load,
	    &carMeshHash,&carMeshRead,&meshOk,&initError);
	if (carLoad==RACE_LOAD_CANCELLED) goto loadCancelled;
	if (carLoad!=RACE_LOAD_OK) goto cleanup;
	RESIDENCY_MARK("car");
	/* A chapter's packet and car mesh hashes now suffice to check scoring. Do this once,
	 * before city assets, without declaring the body or event ready for driving. */
	const bool checkScore=namedRace && !freeDrive;
	RaceKudosInput kudosInput={0};
	if (checkScore) {
		diagMark("load-score");
		if (!pollRaceLoad(&load)) goto loadCancelled;
		raceLoadKudos(&kudosInput,namedRace,eventRel,eventPacketHash,carMeshHash,meshOk,benchmarkRace,assets.vehicleId);
		if (!pollRaceLoad(&load)) goto loadCancelled;
		RESIDENCY_MARK("score");
		initError=evsScoreBlocker(&cityEvs,&eventSetup,kudosReady);
		if (initError) goto cleanup;
	}
	diagMark("load-city");
	syncCheatsFromFlow();
	cheatsRaceLoad(&raceCheats,false,false);
	camRaceSetProjYScale(raceCheats.projYScale);
	camRaceSetExtraView(raceCheats.enabled[CHEAT_ADJCAM]);
	if (raceCheats.enabled[CHEAT_GRASS]) {
		CityDate grassClock;
		const bool grassNight=readCityAudioDate(&grassClock) && aiRaceNight(&grassClock,assets.circuitId);
		renderCitySetGrassCheat(true,grassNight);
	} else {
		renderCitySetGrassCheat(false,false);
	}
	const int weatherRain=(namedRace || quickRace || trial) ? eventSetup.rain : qaCamposeRain();
	const int weatherFog=(namedRace || quickRace || trial) ? eventSetup.fog : qaCamposeFog();
	bool cityOk = false;
	if (renderCityLoadMesh(assets.city[0] ? cityPath : NULL,AP("city_materials.txt"),assets.cityCells[0] ? AP(assets.cityCells) : NULL,weatherRain>=1,&load,&cityOk)!=RACE_LOAD_OK) goto loadCancelled;
	if (assets.cityTextureArchiveDeclared && !cityOk) {
		initError = "Could not prepare city mesh for texture archive";
		goto cleanup;
	}
	RESIDENCY_MARK("city");
	if (!pollRaceLoad(&load)) goto loadCancelled;
	diagMark("load-sky-glass-highlight");
	citytimeSkyWeather(weatherRain,weatherFog);
	const RaceLoadStatus scenery=raceLoadSky(&assets,skyPath,&load,cacheRangesReady,&initError);
	if (scenery==RACE_LOAD_CANCELLED) goto loadCancelled;
	if (scenery!=RACE_LOAD_OK) goto cleanup;
	if (assets.fogProfile[0]) {
		if (!sceneFogRead(&sceneFog, AP(assets.fogProfile)) ||
		    ((sceneFog.passes&SCENE_FOG_CITY) && !cityOk) ||
		    ((sceneFog.passes&SCENE_FOG_SKY) && !renderCityInfo().skyReady)) {
			initError="Could not load fog for the selected scene";
			goto cleanup;
		}
		diagLog("SCENE FOG path=%s density=%04x rgb=%06lx city=%u sky=%u",
		        assets.fogProfile,(unsigned)sceneFog.density,(unsigned long)sceneFog.rgb,
		        (unsigned)!!(sceneFog.passes&SCENE_FOG_CITY),(unsigned)!!(sceneFog.passes&SCENE_FOG_SKY));
	}
	else {CityDate fogDate;if (readCityAudioDate(&fogDate) && fogRaceApply(&sceneFog,rootAsset(SD_ROOT,"fog_race.bin"),assets.circuitId,&fogDate,renderCityInfo().skyReady,weatherRain,weatherFog)) diagLog("SCENE FOG original tables rgb=%06lx density=%04x draw_distance=%.1f",(unsigned long)sceneFog.rgb,(unsigned)sceneFog.density,(double)fogRaceFarClip());}
	const RaceLoadStatus layers=renderCarLoadLayers(&assets,vehicleRoot,&load,cacheRangesReady,&initError);
	if (layers==RACE_LOAD_CANCELLED) goto loadCancelled;
	if (layers!=RACE_LOAD_OK) goto cleanup;
	RESIDENCY_MARK("sky-glass-highlight");
	if (!pollRaceLoad(&load)) goto loadCancelled;
	diagMark("load-city-textures");
	drawRaceLoad(&loadView, LOAD_VIEW_CITY_TEXTURES, 0);
	/* A selected route either enters city driving or stops with a load error.
	 * The separate legacy sign texture is only used outside city driving. */
	if (!routeRequired) renderCourseLoadSign(texturePath,cacheRangesReady,&load);
	const bool texOk=renderCourseSignReady();
	if (!pollRaceLoad(&load)) goto loadCancelled;
	if (cityOk) {
		const char *archive = assets.cityTextureArchiveDeclared ? cityArchivePath : NULL;
		bool materialsOk = renderCityLoadMaterials(ASSET_ROOT,AP("city_materials.txt"),archive,&loadView,&load);
		if (!pollRaceLoad(&load)) goto loadCancelled;
		if (!materialsOk) {
			if (archive || frontendActive) {
				initError=archive ? "Could not load declared city texture archive" :
				                    "City textures missing or invalid. Re-copy the circuit pack";
				goto cleanup;
			}
			diagLog("CITY city_materials.txt rejected (capacity %u, batches %lu): city drawn untextured",MAX_CITY_BATCHES,(unsigned long)renderCityInfo().batches);
		}
	}
	if (assets.cityCutoutRef >= 0) {
		if (!renderCityInfo().explicitModes) {
			initError="City cutout reference requires explicit city material modes";
			goto cleanup;
		}
		diagLog("CITY CUTOUT ref=%u",(unsigned)assets.cityCutoutRef);
	}
	RESIDENCY_MARK("city-textures");
	if (!pollRaceLoad(&load)) goto loadCancelled;
	diagMark("load-materials");
	if (assets.cityTextureArchiveDeclared)
		diagLog("CITY texture archive loaded batches=%lu",(unsigned long)renderCityInfo().batches);
	/* The pack's own folder first, then the SD root. */
	{	/* The area's Horizon model, when the pack has it (queue P6); with it the selection is on unless "noselect". */
		CityDate hc;
		const bool hNight=!strcmp(assets.sceneVariant,"night") || (readCityAudioDate(&hc) && aiRaceNight(&hc,assets.circuitId));
		const RaceLoadStatus horizon=renderCityLoadHorizon(ASSET_ROOT,AP("models/horizon.msh"),AP("horizon_materials.txt"),hNight,&loadView,&load);
		if (horizon==RACE_LOAD_CANCELLED) goto loadCancelled;
	}
	renderExpLoad(&g_exp,AP("render_exp.txt"),SD_ROOT "render_exp.txt");
	{	char pvsFile[256]="",fogFile[256];
		if (assets.cityPvs[0]) snprintf(pvsFile,sizeof pvsFile,"%s",AP(assets.cityPvs));
		snprintf(fogFile,sizeof fogFile,"%s",rootAsset(SD_ROOT,"fog_race.bin"));
		renderCitySetSelection(g_exp.select || (renderCityHorizonReady() && !g_exp.noselect && !getenv("MSR_HOST_NOSELECT")),pvsFile[0] ? pvsFile : NULL,fogFile,assets.circuitId,&collisionGrid);
	}
	const RaceLoadStatus drawLists=renderCityBuildDrawLists(&load,&initError);
	if (drawLists==RACE_LOAD_CANCELLED) goto loadCancelled;
	if (drawLists!=RACE_LOAD_OK) goto cleanup;
	if (meshOk) {
		drawRaceLoad(&loadView, LOAD_VIEW_CAR_TEXTURES, 0);
		bool carMaterialsOk = renderCarLoadMaterials(&assets,vehicleRoot,&loadView,&load);
		if (!pollRaceLoad(&load)) goto loadCancelled;
		if ((frontendActive || assets.vehicleMaterialsCrc[0]) && !carMaterialsOk) {
			initError = "Car textures missing or invalid. Re-copy the circuit pack";
			goto cleanup;
		}
	}
	if (!pollRaceLoad(&load)) goto loadCancelled;
	const RaceLoadStatus attachments=renderCarLoadAttachments(&assets,vehicleRoot,qaDisplay.vehicleView,&loadView,&load,
	    residencyClock.session,&initError);
	if (attachments==RACE_LOAD_CANCELLED) goto loadCancelled;
	if (attachments!=RACE_LOAD_OK) goto cleanup;
	const int tint=frontendActive ? fsessRaceWindows(&feStore,&feFlow,assets.vehicleId) : SAVES_WINDOWS_DEFAULT;
	const RaceLoadStatus interior=renderCarLoadInterior(&assets,vehicleRoot,qaDisplay.vehicleView,tint,&loadView,&load,&initError);
	if (interior==RACE_LOAD_CANCELLED) goto loadCancelled;
	if (interior!=RACE_LOAD_OK) goto cleanup;
	const RaceLoadStatus carParts=renderCarLoadParts(&assets,vehicleRoot,meshOk,frontendActive,&initError);
	if (carParts==RACE_LOAD_CANCELLED) goto loadCancelled;
	if (carParts!=RACE_LOAD_OK) goto cleanup;
	RESIDENCY_MARK("materials");
	diagMark("load-shader");
	drawRaceLoad(&loadView, LOAD_VIEW_GRAPHICS, 0);
	if (!renderFrameLoadShader(&initError)) goto cleanup;
	camDbgLoad();
	{ MsrSettings msr; msrSettingsRead(&feStore.profile, &msr); camMirrorSetProfile(frontendActive && msr.mirror != 0, frontendActive && msr.mirrorLowDetail != 0); }   /* X3: V7 mirror setting */
	renderFrameSetup(benchmarkRace<0);
	if (g_exp.exp.frontorder || g_exp.lab) renderCityOrderLoad();
	renderFramePrimeTextures(&g_exp);
	if (!pollRaceLoad(&load)) goto loadCancelled;
	RESIDENCY_MARK("shader");
	if (!pollRaceLoad(&load)) goto loadCancelled;

	if (!collisionPreflight && gpuProbeRequested(baseAsset("gpu_probe.txt")) &&
	    renderFrameGpuProbe(baseAsset("gpu_probe.txt"),&load)!=RACE_LOAD_OK) goto loadCancelled;
	renderCitySetFog(&sceneFog,RENDER_NEAR,renderFrameFar());
	static Race race;
	raceRestart(&race);
	if (!loadView.circuit) consoleClear();
	float stepDebt = 0.0f, fps = 0.0f;
	bool highCamera = cityOk;
	bool inspectCity = cityOk;
	bool inspectRoute = false;
	float routeDistance = 0;
	diagMark("load-route-collision-event");
	drawRaceLoad(&loadView, LOAD_VIEW_RACE, 0);
	if (!routePreflight) routeLoadWithFingerprint(&selectedRoute,routePath,&routeFingerprint,false);
	const CollisionLoadResult gridResult=collisionPreflight ? COLLISION_LOAD_OK : loadRaceCollisionGrid(&load,expectedGridHash);
	if (gridResult==COLLISION_LOAD_CANCELLED || !pollRaceLoad(&load)) goto loadCancelled;
	const char *gridError=collisionGridError(gridResult);
	if (routePreflight && gridError) {initError=gridError;goto cleanup;}
	diagMark("load-route-collision-event");
	AssetPacketStatus bodyStatus=contactBodyRead(&vehicleContactBody,rootAsset(vehicleRoot,"selected_body.bin"),meshPath,
	    carMeshRead ? &carMeshHash : NULL);
	bodyRequested=bodyStatus!=ASSET_PACKET_MISSING;
	bodyReady=bodyStatus==ASSET_PACKET_READY;
	cityDriving=cityOk && selectedRoute.count && !gridError && (!bodyRequested || bodyReady);
	static const char *const packetStatus[] = {"absent","invalid","io-error","ready"};
	diagLog("CONTACT input=%s",packetStatus[bodyStatus]);
	if (namedRace || timeAttack || quickRace) {
		if (!cityDriving) {
			initError=!cityOk ? "Selected city mesh is missing or invalid" :
			    bodyStatus==ASSET_PACKET_IO ? "Could not read the selected vehicle body from SD" :
			    "Selected vehicle body contains invalid data";
			goto cleanup;
		}
		eventReady=true;
	} else if (freeDrive) {
		if (!cityDriving) {
			initError="Free drive needs a city, route and collision data";
			goto cleanup;
		}
		diagLog("EVENT input=skipped reason=free-drive");
	} else {
		/* Standalone diagnostics keep their own v1 or v2 event settings. */
		AssetPacketStatus eventStatus=eventReadForRoute(&eventConfig,&eventSetup,eventPath,
		    cityDriving ? &routeFingerprint : NULL,&eventPacketHash);
		eventRequested=eventStatus!=ASSET_PACKET_MISSING;
		eventReady=eventStatus==ASSET_PACKET_READY;
		diagLog("EVENT input=%s",packetStatus[eventStatus]);
		if (cityDriving && eventRequested && !eventReady) {
			initError=eventStatus==ASSET_PACKET_IO ? "Cannot drive: could not read selected_event.bin" :
			    "Cannot drive: selected_event.bin is invalid or for another route";
			goto cleanup;
		}
	}
	if (cityDriving && !eventReady && !routeGrounded) {
		routeGrounded=selectedRouteStartHeight(&routeStartY);
		if (!routeGrounded) {
			initError="Could not find a road surface at the route start";
			goto cleanup;
		}
	}
	diagLog("PACK body=%d native_collision=%d event=%d city=%d route_points=%lu collision_cells=%lu",bodyReady,bodyReady,eventRequested,cityOk,(unsigned long)selectedRoute.count,(unsigned long)collisionGrid.cellCount);
	if (eventReady) diagLog("EVENT %s v%u mode=%u subtype=%u circuit=%u/%u race=%ld spawn=%s support=%u",eventRel,eventSetup.version,eventSetup.mode,
	    eventSetup.subtype,eventSetup.circuitIndex+1u,eventSetup.circuitCount,(long)eventSetup.raceIndex,
	    eventSetup.spawnBlock==EVENT_SPAWN_RACESTARTPOS ? "RaceStartPos" : "StartPos",(unsigned)eventKindSupport(&eventSetup));
	char raceObjective[48]={0};
	updateRaceObjective(namedRace || quickRace ? &feFlow.launch : NULL,timeAttack,raceObjective,sizeof raceObjective);
	if (!checkScore)
		raceLoadKudos(&kudosInput,namedRace,eventRel,eventPacketHash,carMeshHash,meshOk,benchmarkRace,assets.vehicleId);
	const unsigned expectedOpponents=namedRace ? eventSetup.opponentCount :
	    (quickRace && !feFlow.launch.watchDemo ? (unsigned)feFlow.launch.quickOppCount : 0u);
	if (expectedOpponents>RACE_CARS_MAX-1) {
		initError="This race requires more opponents than the simulator supports";
		goto cleanup;
	}
	uint32_t paramsHash=0;
	bool paramsLoaded;
	const RaceLoadStatus vehicle=raceLoadVehicleAndOpponents(&assets,vehicleRoot,meshOk,expectedOpponents,eventRel,
	    &eventPacketHash,&paramsHash,&paramsLoaded,&loadView,&load,&initError);
	if (vehicle==RACE_LOAD_CANCELLED) goto loadCancelled;
	if (vehicle!=RACE_LOAD_OK) goto cleanup;
	controlsDefaultConfig(&g_ctlCfg);
	if (frontendActive && load.playerEnabled && !feFlow.launch.demoMode)
		handheldControls(handheldSession(),&g_ctlCfg);
	g_ctlState=(ControlsState){0};
	g_ctlCfg.manual=load.playerEnabled && (trial ? feFlow.launch.trialCar.transmission==0 : feStore.settings.transmission==1);
	g_ctlCfg.layout=load.playerEnabled && !benchmarkFilePresent(SD_ROOT "pad3ds.txt") ? fsessMenuSettings(&feStore).controlLayout : 0;   /* T6: pad3ds.txt = developer switch to the "3DS" map */
	if (meshOk && opponentSpecCount) renderCarPrepareBounds();
	if (cityDriving) {
		{ MsrSettings msr; msrSettingsRead(&feStore.profile, &msr); if (frontendActive && feStore.settings.defaultCamera==1 && msr.defaultCamera==2) camRaceSelect(true); else camRaceSelectRetail(frontendActive ? msr.defaultCamera : CAM_RACE_VIEW_BEHIND, msr.lastCamera); }   /* X3: V7 default/last camera */
		initError=restartCityDrive(&race,routeStartY,true,false);
		if (initError) goto cleanup;
		if (opponentSpecCount && opponentInitialCars!=1+opponentSpecCount) {
			initError="Could not start all required opponents";
			goto cleanup;
		}
		sessionBeginAttempt();inspectCity=false;
		highCamera=camRaceView()==CAM_RACE_VIEW_HOVER;
	}
	diagLog("HANDLING setup session=%u circuit=%s race=%d path=%s transmission=%s "
	        "params_loaded=%u params_fnv=%08lx mesh_fnv=%08lx route_fnv=%08lx event_fnv=%08lx",
	        residencyClock.session,frontendActive && feFlow.launch.circuit ? feFlow.launch.circuit : "standalone",
	        namedRace ? feFlow.launch.raceIndex : -1,simActive ? "vehicle_sim" : "none",
	        simActive ? (vehicleSim.config.automatic ? "auto" : "manual") : "unavailable",
	        (unsigned)paramsLoaded,(unsigned long)paramsHash,(unsigned long)carMeshHash,
	        (unsigned long)routeFingerprint.hash,(unsigned long)eventPacketHash);
	RESIDENCY_MARK("route-collision-event-sim");
	if (!pollRaceLoad(&load)) goto loadCancelled;
	{
		diagLog("RESIDENCY session=%u load_ms=%.1f linear_free=%lu",residencyClock.session,
		        residencyElapsedMs(&residencyClock,svcGetSystemTick()),(unsigned long)linearSpaceFree());
		logResidencyPhases(&residencyClock);
		residencyPhasesLogged=true;
		/* Same pack => same signature in every session; a drift means a static leaked from the previous session. */
		diagLog("RESIDENCY session=%u signature quads=%lu sign=%lu city_batches=%lu car_batches=%lu transparent=%lu parts=%u "
		        "route=%lu cells=%lu body=%d event=%d kudos=%d sim=%d/%d city_drive=%d",residencyClock.session,
		        (unsigned long)renderCourseQuads(),(unsigned long)renderCourseSignFirst(),(unsigned long)renderCityInfo().batches,(unsigned long)renderCarInfo().batches,
		        (unsigned long)renderCityInfo().transparentTriangles,renderCarInfo().parts,(unsigned long)selectedRoute.count,
		        (unsigned long)collisionGrid.cellCount,bodyReady,eventReady,kudosReady,simAvailable,simActive,cityDriving);
	}
	diagMark("load-dashboard");
	if (!loadView.circuit)
		drawHud(&race, 0.0f, &assets, meshOk && (routeRequired || texOk) && (!assets.city[0] || cityOk), cityOk, inspectCity,
		        load.playerEnabled && simActive);
	float inspectAngle = -0.65f;
	unsigned renderTestFrame = 0;
	unsigned groundQueries = 0, groundMisses = 0;
	float wheelTravel=0,wheelSteer=0;
	unsigned framebufferCaptures=0;
	unsigned driveSteps=0,driveContacts=0,driveMisses=0;
	unsigned bodyQueries=0,bodyQueryFailures=0,bodyOverlapSteps=0,bodyPeakOverlapReferences=0;
	FILE *testRequest = fopen(baseAsset("render_test.txt"), "rb");
	bool audioTestRun = testRequest != NULL || qaCamposeActive();   /* any QA request file: audio master locked at 0 */
	bool renderTest = false;
	bool routeTest = false;
	bool driveTest = false;
	bool glassTest = false;
	bool eventTest = false;
	unsigned eventFinishFrames=0;
	float replayLane=0;
	if (testRequest) {
		char magic[16] = {0};
		renderTest = fgets(magic, sizeof magic, testRequest) && !strcmp(magic, "MSRTEST1\n");
		routeTest = !strcmp(magic, "MSRROUTE1\n") && selectedRoute.count;
		driveTest = !strcmp(magic, "MSRDRIVE1\n") && cityDriving;
		glassTest = !strcmp(magic,"MSRGLASS1\n") && cityDriving;
		eventTest = !strcmp(magic,"MSREVENT1\n") && eventReady;
		driveTest = driveTest || glassTest || eventTest;
		if (driveTest && !glassTest && !eventTest) {   /* S6: follow this circuit's ai_path.bin when it has one, else the fixed script */
			if (!aiPathReady) loadOpponentPath();
			if (aiPathReady && driveRouteFromAiPath(&driveAiRoute,&aiPath,bodyReady ? vehicleContactBody.extent[0] : 0))
				diagLog("DRIVE ai_path follower segments=%u length=%.1f",driveAiRoute.count,driveAiRoute.length);
		}
		renderTest = renderTest || routeTest || driveTest;
		char laneLine[32]={0};
		if (fgets(laneLine,sizeof laneLine,testRequest) && !strncmp(laneLine,"LANE ",5)) {
			float lane=strtof(laneLine+5,NULL);
			if (isfinite(lane) && fabsf(lane)<=6.0f) replayLane=lane; /* diagnostic lateral offset of the scripted driver */
		}
		fclose(testRequest);
	}
	unsigned eventFrameLimit=3000;
#ifdef MSR_HOST_SCREEN_TEXT
	/* Q4 only. Follow the same clearance-adjusted line as the short sweep. Allow
	 * long Time Attacks to finish without changing the clock or any race rule. */
	const char *coverageLine=getenv("MSR_HOST_COVERAGE_LINE");
	const char *timedDriver=getenv("MSR_HOST_TIMED_DRIVER");
	const bool timedCoverage=(feFlow.launch.circuitCount>1 && eventSetup.mode==EVENT_TIMED_RUN) ||
	                         (feFlow.launch.circuitCount==1 && eventSetup.mode==EVENT_STREET_RACE);
	if ((eventTest || (g_qaAutopilot && frontendActive && benchmarkRace<0 && !renderTest &&
	                   (feFlow.launch.circuitCount>1 || (timedDriver && timedCoverage)))) && coverageLine && !strcmp(coverageLine,"ai")) {
		if (!aiPathReady) loadOpponentPath();
		if (aiPathReady && driveRouteFromAiPath(&driveAiRoute,&aiPath,bodyReady ? vehicleContactBody.extent[0] : 0))
			diagLog("DRIVE coverage ai_path segments=%u length=%.1f",driveAiRoute.count,driveAiRoute.length);
	}
	if (eventTest && coverageLine && (!strcmp(coverageLine,"ai") || !strcmp(coverageLine,"route"))) eventFrameLimit=9000;
#endif
	/* P1 perf lab: the MSRDRIVE1 request, or the next race the player starts from the menu, when render_exp.txt says "lab". */
	const bool labRun=g_exp.lab && cityDriving && !glassTest && !eventTest && benchmarkRace<0 && !capture.count &&
	    (driveTest || (!audioTestRun && frontendActive));
	unsigned labConfig=0,labTick=0;
	enum {LAB_INIT,LAB_RESTARTING,LAB_RUNNING} labPhase=LAB_INIT;
	bool labFinished=false;
	if (labRun) {
		g_labLine[0]=0;
		if (!driveTest) {   /* interactive start: the same scripted driver MSRDRIVE1 uses */
			driveTest=true;
			if (!aiPathReady) loadOpponentPath();
			if (aiPathReady && driveRouteFromAiPath(&driveAiRoute,&aiPath,bodyReady ? vehicleContactBody.extent[0] : 0))
				diagLog("DRIVE ai_path follower segments=%u length=%.1f",driveAiRoute.count,driveAiRoute.length);
		}
		diagLog("PERFLAB start configs=%d ticks=%u source=%s",LAB_CONFIGS,g_exp.labTicks,audioTestRun?"MSRDRIVE1":"menu");
	}
	/* Without a drivable city there is nothing the simulation can run: only the still views of a render test or a camera
	 * pose run may start (queue C4). Menu races were refused above; this is the standalone pack. */
	if (!cityDriving && !(renderTest && !driveTest) && !qaCamposeActive()) {
		initError=!assets.present ? "No asset pack: copy your own pack to the SD card" :
		    !cityOk ? "Cannot drive: this pack has no city" :
		    !selectedRoute.count ? "Cannot drive: this pack has no route" :
		    gridError ? gridError : "Cannot drive: selected_body.bin is invalid or unreadable";
		goto cleanup;
	}
	raceOpenDashboard(&loadView,audioTestRun,qaDisplay.consoleHud,labRun);
	if (!pollRaceLoad(&load)) goto loadCancelled;
	renderLog = renderTest ? fopen(baseAsset("render_test.csv"), "wb") : NULL;
	if (renderLog) raceWriteRenderHeader(renderLog,eventTest,glassTest);

	effectsWorldLoad(SD_ROOT,g_assetRoot,rootAsset(SD_ROOT,"fog_race.bin"),assets.circuitId,!strcmp(assets.sceneVariant,"night"),1+(int)expectedOpponents,sceneDate);
	effectsWorldSetTyreSmoke(msrSettingsTyreSmoke(&feStore.profile));
	effectsWorldCar(SD_ROOT,assets.vehicleId);
	effectsWorldStartLine(g_assetRoot,eventReady ? eventConfig.gates[0] : NULL,cityDriving ? &collisionGrid : NULL);
	/* Move the resident textures before audio and scratch compete for the
	 * same linear heap. Otherwise a busy grid can fall back to drawing
	 * whole city materials in the mirror, despite ample space after load. */
	renderFramePlaceTextures(&g_exp);
	if (!pollRaceLoad(&load)) goto loadCancelled;
	if (!raceLoadAudio(&sounds,&load,audioTestRun,assets.circuitId,vehicleRoot,&radio)) goto loadCancelled;

	static bool manualReportRequested;
	diagMark("load-race-setup");
	bool raceTimingEnabled=hostTimingRequested && eventReady && !renderTest && !manualReportRequested;
	bool selectionTimingPending=raceTimingEnabled && namedRace && feFlow.launch.source==MENUS_SRC_CHAPTER;
	RaceTimingWindow timingWindow=TIMING_ARMED;
	int timingRaceIndex=namedRace ? (int)eventSetup.raceIndex : -1;
#ifndef MSR_HW_BUILD
	if (benchmarkRace >= 0) {
		initError=tickCaptureLoad(&capture,SD_ROOT "host_tick_trace.bin",(unsigned)benchmarkRace);
		if (initError) goto cleanup;
		if (capture.count) {
			if (!namedRace || timingRaceIndex != benchmarkRace || !raceTimingEnabled
			    || !cityDriving || !simActive || opponentsActive || opponentSpecCount || eventSetup.mode != 0
			    || residencyClock.session != 1 || eventConfig.blanks == 0
			    || eventConfig.refresh / (float)eventConfig.blanks != 30.0f) {
				capture.status=TICK_CAPTURE_BAD_SETUP;
				initError="tick capture requires one native 30 Hz Chapter hotlap";
				goto cleanup;
			}
			captureHz=30;
		}
	}
#endif
	if (qaDisplay.firstFrame && (benchmarkRace<0 || capture.count || !raceTimingEnabled || timingRaceIndex!=benchmarkRace)) {
		initError="QA first-frame logging requires an ordinary Chapter timing run";
		goto cleanup;
	}
	if (qaDisplay.consoleHud && (qaDisplay.firstFrame || qaReplayProfile==QA_REPLAY_DISABLED || capture.count)) {
		initError="QA console HUD requires the Chapter replay without first-frame or paired capture";
		goto cleanup;
	}
	if (qaReplayProfile!=QA_REPLAY_DISABLED) {
		if (benchmarkRace < 0 || capture.count || !raceTimingEnabled || !namedRace || timingRaceIndex != benchmarkRace ||
		    !cityDriving || !simActive || opponentsActive || opponentSpecCount || eventSetup.mode != 0 ||
		    eventSetup.subtype != 0 || !eventReady || vehicleSim.config.tickRate != 30.0f) {
			initError="QA replay requires an ordinary solo native 30 Hz Chapter FASTEST HOTLAP";
			goto cleanup;
		}
		DriveReplaySimConfig config;
		driveReplaySimConfigForRate(&config,vehicleSim.config.tickRate);
		if (qaReplayProfile==QA_REPLAY_PREVIEW_150MS) config.previewTime=0.15f;
		if (qaReplayProfile==QA_REPLAY_STEER_LIMIT_30) config.stableK=30.0f;
		qaReplay=malloc(sizeof *qaReplay);
		if (!qaReplay || driveReplaySimInit(qaReplay,&selectedRoute,&config)) {
			initError="QA replay route preparation failed";
			goto cleanup;
		}
		diagLog("QA REPLAY driver=profile race=%d tick_rate=%.1f samples=%u lat_accel=%.1f brake_decel=%.1f stable_k=%.1f preview_s=%.2f",
		        benchmarkRace,config.tickRate,qaReplay->count,config.latAccel,config.brakeDecel,config.stableK,config.previewTime);
		if (qaDisplay.consoleHud) diagLog("QA CHAPTER HUD bottom=console");
		if (qaDisplay.vehicleView) diagLog("QA CHAPTER scene=vehicle-only while driving");
	}
#ifdef MSR_HOST_SCREEN_TEXT
	/* The diagnostic follower caps speed at 22 m/s. Drive the virtual pad
	 * with the existing braking controller for Q4 timed runs and street races. */
	if (timedDriver && g_qaAutopilot && frontendActive && benchmarkRace<0 && !qaReplay && !capture.count &&
	    timedCoverage &&
	    driveAiRoute.count && coverageLine && !strcmp(coverageLine,"ai")) {
		DriveReplaySimConfig config;
		driveReplaySimConfigForRate(&config,vehicleSim.config.tickRate);
		/* Preview and braking estimates steer the virtual pad only. */
		if (!strcmp(timedDriver,"early")) {
			config.latAccel=15.0f;
			config.brakeDecel=12.0f;
			config.previewTime=config.lookPerSpeed=0.28f;
		} else if (!strcmp(timedDriver,"balanced")) {
			config.latAccel=14.0f;
			config.brakeDecel=11.0f;
			config.previewTime=0.25f;
			config.lookPerSpeed=0.27f;
		} else if (!strcmp(timedDriver,"late")) {
			config.latAccel=14.0f;
			config.brakeDecel=11.0f;
			config.previewTime=0.22f;
			config.lookPerSpeed=0.21f;
		}
		qaReplay=malloc(sizeof *qaReplay);
		if (!qaReplay || driveReplaySimInit(qaReplay,&driveAiRoute,&config)) {
			initError="Timed Run coverage driver could not prepare the AI line";
			goto cleanup;
		}
		diagLog("DRIVE timed coverage samples=%u profile=%s",qaReplay->count,timedDriver);
	}
#endif
	/* Optional scratch must come after the race's required linear allocations. */
	renderCityPrepareScratch();
	if (!pollRaceLoad(&load)) goto loadCancelled;
	if (benchmarkRace>=0 && !capture.count && kudosReady) {
		static const char digits[]="0123456789abcdef";
		char hex[2*KUDOS_ASSET_PACKET_BYTES+1];
		for (unsigned i=0;i<KUDOS_ASSET_PACKET_BYTES;i++) {
			hex[2*i]=digits[kudosInput.packet[i]>>4];
			hex[2*i+1]=digits[kudosInput.packet[i]&15];
		}
		hex[sizeof hex-1]='\0';
		diagLog("BENCHMARK CHAPTER scoring input race=%d session=%u path=%s packet=%s",
		        benchmarkRace,residencyClock.session,kudosInput.rel,hex);
	}
	if (loadView.draws) {
		diagLog("LOAD UI updates=%u elapsed_ms=%.1f", loadView.draws,
		        (double)loadView.drawTicks * 1000.0 / SYSCLOCK_ARM11);
		if (!g_dashUi) consoleClear();
	}
	if (!pollRaceLoad(&load)) goto loadCancelled;
	const bool ordinaryChapter=namedRace && feFlow.launch.source==MENUS_SRC_CHAPTER &&
	                           benchmarkRace<0 && !g_qaAutopilot && !capture.count && !renderTest && !eventTest;
	diagBeginRaceLog();
	diagPhase("run");
	linearAtReady=linearSpaceFree();
	VfsStats vfsReady;
	vfs_get_stats(&vfsReady);
	diagLog("ARCHIVE LOAD session=%u lookups=%u index_reads=%u index_hits=%u run_reads=%u run_hits=%u data_reads=%u bytes=%llu demo=%d vpak=%u index_bytes=%llu",
	        residencyClock.session,vfsReady.lookups-vfsStart.lookups,vfsReady.indexReads-vfsStart.indexReads,
	        vfsReady.indexHits-vfsStart.indexHits,vfsReady.runTableReads-vfsStart.runTableReads,
	        vfsReady.runTableHits-vfsStart.runTableHits,vfsReady.dataReads-vfsStart.dataReads,vfsReady.dataBytes-vfsStart.dataBytes,(int)demoActive,
	        vfsReady.archiveVersion,vfsReady.indexBytes-vfsStart.indexBytes);
	runStart=svcGetSystemTick();
	HandheldPrefs *handheld=handheldSession();
	const bool nightPanel=frontendActive && !feFlow.launch.demoMode && !strcmp(assets.sceneVariant,"night") &&
	    !renderTest && !eventTest && !labRun && benchmarkRace<0 && !capture.count && !qaCamposeActive();
	if (nightPanel) diagLog("RENDER NIGHT level=%u",handheld->night);
	RaceCtx rc={
		.nightLift=nightPanel ? &handheld->night : NULL,
		.race=&race, .assets=&assets, .load=&load, .radio=&radio, .cityReady=cityOk,
		.assetsReady=meshOk && (routeRequired || texOk) && (!assets.city[0] || cityOk),
		.frameNo=&diagFrameNo, .attempt=&timingAttempt, .raceIndex=timingRaceIndex, .ordinaryChapter=ordinaryChapter,
		.timingWindow=&timingWindow, .timingFinished=&timingFinished,
		.countdownBank=sounds.countdownBank, .timedEvent=kudosInput.timedEvent, .renderLog=renderLog,
		.qaReplay=qaReplay, .qaReplayTicks=&qaReplayTicks, .qaReplayContactTicks=&qaReplayContactTicks,
		.qaReplayGroundLostTicks=&qaReplayGroundLostTicks, .qaSector=&qaSector,
		.capture=&capture,
		.rainBank=sounds.rainBank, .cityAudioNight=sounds.cityAudioNight, .cityAudioGmt=sounds.cityAudioGmt, .cityAudioDate=&sounds.cityAudioDate,
		.reverb=&sounds.reverb, .reception=&sounds.reception,
		.highCamera=&highCamera,
		.benchmarkRace=benchmarkRace, .labRun=labRun, .renderTest=renderTest, .qaReplayFailed=&qaReplayFailed, .driveSteps=&driveSteps,
		.raceTimingEnabled=&raceTimingEnabled, .selectionTimingPending=&selectionTimingPending, .eventTest=eventTest,
		.runError=&runError,
		.replayLane=replayLane, .wheelTravel=&wheelTravel, .wheelSteer=&wheelSteer, .driveContacts=&driveContacts,
		.driveMisses=&driveMisses, .bodyQueries=&bodyQueries, .bodyQueryFailures=&bodyQueryFailures,
		.bodyOverlapSteps=&bodyOverlapSteps, .bodyPeakOverlapReferences=&bodyPeakOverlapReferences,
		.timeAttack=timeAttack, .eventPacketHash=eventPacketHash, .carMeshHash=carMeshHash, .expectedOpponents=expectedOpponents,
		.glassTest=glassTest, .groundQueries=&groundQueries, .groundMisses=&groundMisses,
	};
	MenusState touchPage=MENUS_STATE_COUNT;
	int touchCursor=-1;
	bool dashboardDirty=true;
	g_demoTicks=0;
	{ MsrSettings msr; msrSettingsRead(&feStore.profile, &msr); camFlybyOpen(SD_ROOT "flyby.bin",SD_ROOT "tvcams.bin",assets.circuitId,frontendActive && !msr.flythroughOff && !demoActive && cityDriving && !freeDrive && benchmarkRace<0 && !eventTest && !renderTest && !capture.count && !labRun); }   /* T6/X3/X6 */
	TickCounter clk;
	osTickCounterStart(&clk);
	const uint32_t loopEntryResumeCount=g_lc.resumeCalls;
	renderFramePaceStart(renderTest || labRun || benchmarkRace>=0 || capture.count || qaCamposeActive(),&g_exp);
	u32 demoVblank=C3D_FrameCounter(0);
	RenderTickState tickNow=raceTickState(&rc);
	renderInterpHold(&tickNow);
	for (;;) {
		diagMark("frame-applet");
		if (!aptMainLoop()) {
			sessionEnd=SESSION_APPLET_EXIT;
			break;
		}
		diagMark("frame-input");
		diagFrameBegin();
		osTickCounterUpdate(&clk);
		const double frameGapMs=osTickCounterRead(&clk);
		float dt = (float)(frameGapMs / 1000.0);
		const char *timingInterruption=NULL;
		const char *manualReportReason=NULL;
		const bool appletResync=lifecycleConsumeResync(&g_lc)!=0;
		if (appletResync) {
			renderFrameInvalidate();
			if (g_dashUi) { dash3dsInvalidateMap(); dashboardDirty=true; }
			dt = 1.0f; /* force the suspend catch-up reset below */
			/* A resume from before Start can leave the frame-clock resync pending. */
			if (!selectionTimingPending || capture.count || g_lc.resumeCalls!=selectionResumeCount)
				timingInterruption="applet-resync";
		}
		if (dt > 0.25f) {
			/* Skip simulation and FPS catch-up after an applet suspend. */
			stepDebt = rc.fpsTime = rc.hudTime = dt = 0.0f;
			rc.frames = 0;
			if (simActive) vehicleSimRequestShift(&vehicleSim,VEHICLE_SHIFT_NONE);
			if (capture.count && !timingInterruption) timingInterruption="frame-gap";
		}
		if (appletResync) {
			diagLog("APPLET RESYNC origin=%s session=%u attempt=%u race=%d frame=%u gap_ms=%.1f"
			        " event_phase=%d event_ms=%ld laps=%u menu=%u suspend=%lu restore=%lu sleep=%lu wake=%lu resumes=%lu",
			        g_lc.resumeCalls==loopEntryResumeCount ? "before-loop" : "race-loop",
			        residencyClock.session,timingAttempt,timingRaceIndex,diagFrameNo,frameGapMs,
			        eventReady ? (int)cityEvent.phase : -1,eventReady ? (long)cityEvent.clock : 0L,
			        eventReady ? cityEvent.completed : 0u,(unsigned)(frontendActive && feFlow.state!=MENUS_RACE),
			        (unsigned long)g_lc.counts[LC_EV_SUSPEND],
			        (unsigned long)g_lc.counts[LC_EV_RESTORE],(unsigned long)g_lc.counts[LC_EV_SLEEP],
			        (unsigned long)g_lc.counts[LC_EV_WAKEUP],(unsigned long)g_lc.resumeCalls);
		}
		RaceInput input;
		bool labAbort=false;
		bool doRestart=raceReadInput(&input,benchmarkRace,diagFrameNo,labRun,&labAbort);
		if (frontendActive && feFlow.launch.demoMode) {
			/* Count display ticks at both 30 and 60 fps. Ignore the gap on wake. */
			const u32 now=C3D_FrameCounter(0);
			const unsigned limit=(unsigned)(feFlow.launch.demoTimeoutSec*60.0f);
			if (dt>0.0f) g_demoTicks+=now-demoVblank;
			demoVblank=now;
			if (limit && g_demoTicks>limit) g_demoTicks=limit;
			if ((input.pressed & KEY_START) || (limit && g_demoTicks>=limit)) {
				diagLog("ATTRACT demo exit ticks=%u circuit=%s", g_demoTicks, feFlow.launch.circuit ? feFlow.launch.circuit : "");
				sessionEnd=SESSION_FRONTEND;
				break;
			}
		}
		if (labRun) {
			if (labAbort || labFinished) {
				const bool completed=labFinished;
				diagLabNote(completed ? "PERFLAB done configs=%u" : "PERFLAB aborted configs=%u",labConfig);
				const char *done=g_exp.path;
				char donePath[sizeof g_exp.path+8];
				snprintf(donePath,sizeof donePath,"%s",done);
				char *dot=strrchr(donePath,'.');
				if (dot) snprintf(dot,sizeof donePath-(size_t)(dot-donePath),".done");
				const int renamed=rename(g_exp.path,donePath);
				diagLog("PERFLAB render_exp.txt renamed to render_exp.done rc=%d; the next race is normal play",renamed);
				if (renderLog) fprintf(renderLog,"# perf_lab_configs=%u\n",labConfig);
				g_labLine[0]=0;
				if (frontendActive) {
					static const char labNotice[]="Perf lab finished: see msr.log";
					fsessSyncFlow(&feStore,&feFlow);
					menusFlowLoadFailed(&feFlow,labNotice);
					sessionEnd=SESSION_FRONTEND;
				}
				break;
			}
			if (labPhase==LAB_INIT) {   /* start configuration labConfig: flags, far plane, then the Y-button restart path */
				const struct LabConfig *cfg=&labConfigs[labConfig];
				g_exp.exp=cfg->exp;
				renderFrameSetFar(g_exp.exp.far);
				renderFrameInvalidate();
				doRestart=true;
				labTick=0;
				labPhase=LAB_RESTARTING;
				snprintf(g_labLine,sizeof g_labLine,"PERF LAB %u/%d %s (START aborts)",labConfig+1,LAB_CONFIGS,cfg->name);
				rc.hudTime=1.0f;
				diagLog("PERFLAB begin cfg=%s n=%u/%d",cfg->name,labConfig+1,LAB_CONFIGS);
			}
		}
		bool raceMenuFrame=false;
		bool isPauseRestart=true;
		if (input.touchX>=0 || input.ctl.camera || input.ctl.viewStep) dashboardDirty=true;   /* raceDashboardInput consumes the tap */
		raceDashboardInput(&rc,&input,&doRestart,&inspectCity,&inspectRoute,&manualReportReason);
		if (!g_dashUi && (!frontendActive || feFlow.state==MENUS_RACE) && !(input.pressed & KEY_START)
		    && (input.held & KEY_SELECT) && (input.pressed & KEY_DDOWN))
			manualReportReason="manual (Select + D-pad down)";
		if (manualReportReason) {
			if (timingWindow==TIMING_ACTIVE || selectionTimingPending)
				diagRaceWindow("race-interrupt",residencyClock.session,timingAttempt,timingRaceIndex,diagFrameNo,"manual-report");
			selectionTimingPending=false;
			timingWindow=TIMING_CLOSED;
			raceTimingEnabled=false;
			manualReportRequested=true;
			/* Preserve the history already on screen before this tap. The
			 * subsequent ROAD VIEW records the submitted camera and effects. */
			char history[DASH_TRACE_TEXT];
			dashTraceText(&rc.frameTrace,history);
			diagLog("ROAD MARK session=%u attempt=%u frame=%u gap_ms=%.2f history_100us=%s reason=%s",
			        residencyClock.session,timingAttempt,diagFrameNo,frameGapMs,history,manualReportReason);
			diagReport(manualReportReason);
		}
		if (frontendActive) {
			if (demoActive && !feFlow.launch.demoMode) {
				demoElapsedSec += dt;
				if (qrDemoShouldExit(demoElapsedSec, feFlow.launch.demoTimeoutSec, (input.pressed & KEY_START) != 0)) {
					diagLog("WATCH DEMO exit elapsed=%.1fs start=%d", (double)demoElapsedSec, (int)((input.pressed & KEY_START) != 0));
					feFlow.state = menusDemoReturn(&feFlow.launch);
					sessionEnd = SESSION_FRONTEND;
					break;
				}
			}
			if (feFlow.state != MENUS_RESULTS) resultsHoldReset(&g_resultsHold);
			if (!demoActive && feFlow.state == MENUS_RACE && (input.pressed & KEY_START) && !(opponentsActive && aiRaceHolding(&raceCars))) { menusFlowPause(&feFlow); input.pressed = 0; }
			if (feFlow.state != MENUS_RACE) {
				raceMenuFrame=true;
				if (!timingInterruption) timingInterruption="menu";
				/* 4.1: the results hold 15 s after the finish, then the original requests exit(2), the frontend
				 * list (ENTRY_EXIT 0x8c073cb8 via raceStartExitDue; qa lanes/4.1 README item 10). Seconds from the
				 * first results frame; the clock starts at 1.0 so a zero stamp can mean not finished. A race with
				 * opponents has had those 15 s already (aiRaceHolding): its page waits for the player (E20). */
				/* Between the circuits of a series the original goes on to the next circuit after the hold
				 * (0x8c0c7cf6, qa/evidence/E16), so the "Next circuit" page waits and the event is not dropped. */
				if (feFlow.state == MENUS_RESULTS &&
				    resultsHoldApplies(feFlow.result.stageComplete,opponentsActive && aiRacePlayerDone(&raceCars)) &&
				    resultsHoldTick(&g_resultsHold,dt)) {
					diagLog("RESULTS hold exit(2) after %.1fs: back to the frontend",(double)resultsHoldElapsed(&g_resultsHold));
					resultsHoldReset(&g_resultsHold);
					sessionEnd=SESSION_FRONTEND;
					break;
				}
				if (feFlow.state != MENUS_PAUSE && stereoUi.open) {
					audioStereoClose(&stereoUi);
					raceRadioSetStereoPreview(&radio,false);
				}
				const bool tapStereo=feFlow.state==MENUS_PAUSE && !stereoUi.open && radio.started &&
				    g_dashPage && input.touchX>=0 && !menus3dsButtons(input.pressed) &&
				    touchPage==feFlow.state && touchCursor==feFlow.cursor &&
				    dashMenuHit(&g_raceMenuLayout,input.touchX,input.touchY)==DASH_MENU_STEREO;
				if (feFlow.state == MENUS_PAUSE && !stereoUi.open && radio.started && ((input.pressed & KEY_X) || tapStereo)) {
					audioStereoOpen(&stereoUi);
					raceRadioSetStereoPreview(&radio,true);
					dashMenuInvalidate(&g_raceMenuLayout);
					diagLog("CAR STEREO open source=%s",tapStereo?"touch":"pad");
					input.touchX = -1;
					input.pressed = 0;
				}
				if (stereoUi.open) {
					const unsigned buttons=menus3dsButtons(input.pressed);
					const bool tap=!buttons && g_dashPage && input.touchX>=0;
					const AudioStereoAction sa = tap ? audioStereoTouch(&stereoUi,radio.cdMode,input.touchX,input.touchY) :
					                                  audioStereoStep(&stereoUi,radio.cdMode,buttons);
					if (sa == AUDIO_STEREO_ACT_CLOSE) raceRadioSetStereoPreview(&radio,false);
					else if (sa == AUDIO_STEREO_ACT_UNPAUSE) { raceRadioSetStereoPreview(&radio,false); menusFlowStep(&feFlow,MENUS_BTN_START); consoleClear(); }
					else if (sa != AUDIO_STEREO_ACT_NONE) raceRadioStereoAction(&radio,sa);
					if (sa != AUDIO_STEREO_ACT_NONE) {
						AudioStereoStatus st;
						raceRadioGetStereoStatus(&radio,&st);
						diagLog("CAR STEREO source=%s action=%d mode=%s station=%d disc=%u track=%u state=%d",
						        tap?"touch":"pad",(int)sa,st.cdMode?"cd":"radio",st.station+1,
						        (unsigned)st.cdIndex+1,(unsigned)st.trackIndex+1,(int)st.playState);
						dashMenuInvalidate(&g_raceMenuLayout);
					}
					input.pressed = input.held = 0;
					input.ctl.steer=input.ctl.pedal=0.0f;input.ctl.camera=false;input.ctl.viewStep=0;input.ctl.lookYaw=input.ctl.lookPitch=0.0f;input.ctl.lookBack=false;
					dt = 0.0f;
				} else {
				const bool menuButton=menus3dsButtons(input.pressed)!=0;
				feFlow.raceCameraName=camRaceName();
				MenusAction fa = menus3dsPauseFrame(&feFlow, input.pressed);
				if (feFlow.state!=touchPage || feFlow.cursor!=touchCursor) dashMenuInvalidate(&g_raceMenuLayout);
				if (fa == MENUS_ACT_NONE && !menuButton && input.touchX>=0 && g_dashPage)
					fa = menus3dsTouchItem(&feFlow,dashMenuHit(&g_raceMenuLayout,input.touchX,input.touchY),g_raceMenuLayout.cursorItem);
				input.pressed = input.held = 0;
				input.ctl.steer=input.ctl.pedal=0.0f;input.ctl.camera=false;input.ctl.viewStep=0;input.ctl.lookYaw=input.ctl.lookPitch=0.0f;input.ctl.lookBack=false;
				if (fa == MENUS_ACT_START_RACE &&
				    (feFlow.launch.circuitCount > 1 || feFlow.launch.freeDrive != freeDrive ||
				     feFlow.launch.quickHour != loadedHour || feFlow.launch.rain != loadedRain || feFlow.launch.fog != loadedFog)) {
					sessionEnd=SESSION_RELOAD_STAGE;
					break;
				}
				if (fa == MENUS_ACT_START_RACE) {
					if (quickRace && !feFlow.launch.freeDrive)
						eventConfig.laps=feFlow.launch.laps;
					updateRaceObjective(namedRace || quickRace ? &feFlow.launch : NULL,timeAttack,raceObjective,sizeof raceObjective);
				}
				if (fa == MENUS_ACT_RESTART_RACE || fa == MENUS_ACT_START_RACE) { doRestart = true; isPauseRestart = (fa == MENUS_ACT_RESTART_RACE); consoleClear(); }
				else if (fa == MENUS_ACT_NEXT_STAGE) { sessionEnd=SESSION_NEXT_STAGE; break; }
				else if (fa == MENUS_ACT_RESUME) consoleClear();
				else if (fa == MENUS_ACT_TOGGLE_CAMERA) {
					highCamera=camRaceCycle();
					if (frontendActive) msrSettingsSetLastCamera(&feStore.profile,camRaceView());   /* X3: V7 lastCamera */
					feFlow.raceCameraName=camRaceName();
					menus3dsDraw(&feFlow, false);
				}
				else if (fa == MENUS_ACT_RESET_GHOST) {
					if (ghostActive && ghostLoaded.loaded && opponentsActive && raceCars.count > 1 && raceCars.car[1].live) {
						startGhostPlayback(raceCars.car[1].sim);
						diagLog("GHOST reset from pause");
					}
					feFlow.state = MENUS_RACE;
					consoleClear();
				}
				else if (fa == MENUS_ACT_ADJCAM) {
					raceCheats.adjDist=feFlow.adjCamDist;
					raceCheats.adjHeight=feFlow.adjCamHeight;
					raceCheats.adjRigidity=feFlow.adjCamRigidity;
					cheatsAdjCamApply(&raceCheats,&retailCam);
					camRaceSetView(5);
					retailCamWantView=5;
					highCamera=false;
					feFlow.raceCameraName=camRaceName();
					menus3dsDraw(&feFlow, false);
				}
				else if (fa == MENUS_ACT_END_TIME_ATTACK) {
					if (!eventReady || !eventKindEndCourseAttempt(&cityKind,&cityEvent)) {
						sessionEnd=SESSION_FRONTEND;
						break;
					}
					diagLog("TIME ATTACK finished laps=%u best_ms=%ld",cityEvent.completed,(long)cityEvent.bestMs);
				}
				else if (fa == MENUS_ACT_QUIT_RACE) {
					if (freeDrive) {
						sessionEnd=SESSION_FRONTEND;
						break;
					}
					if (quickRace && eventReady) eventKindEndCourseAttempt(&cityKind,&cityEvent);
					sessionCommit(true);
				}
				else if (feFlow.state != MENUS_PAUSE && feFlow.state != MENUS_CONFIRM &&
				         feFlow.state != MENUS_RESULTS && feFlow.state != MENUS_PRERACE) {
					if (feFlow.result.stageComplete) fsessSyncFlow(&feStore,&feFlow);
					sessionEnd=SESSION_FRONTEND;break;   /* left results: back to the frontend loop in main */
				}
				dt = 0.0f;
				}
			}
		} else if (input.pressed & KEY_START) break;
		if ((input.pressed & KEY_DUP) && !input.ctl.viewStep) rc.overlay=!rc.overlay;   /* T6: d-pad up is a camera button in Classic 1..3 */
		if (input.ctl.camera || input.ctl.viewStep) {
			if (demoActive) {
				int tv=retailCam.tvMode[0];
				camRaceReplayStep(input.ctl.viewStep ? input.ctl.viewStep : 1,&tv);
				retailCam.tvMode[0]=tv;
				highCamera=camRaceView()==CAM_RACE_VIEW_HOVER;
			} else {
				highCamera=input.ctl.viewStep ? camRaceStep(input.ctl.viewStep) : camRaceCycle();
				if (frontendActive) msrSettingsSetLastCamera(&feStore.profile,camRaceView());
			}
			diagLog("CAMERA view=%d name=%s frame=%u",camRaceView(),camRaceName(),diagFrameNo);
		}
		retailCamWantView=camRaceView();
		if (camDbgCount>0 && simActive) {
			static unsigned camDbgFrames;
			int idx=(int)(camDbgFrames/40u)%camDbgCount;
			if (camDbgFrames%40u==36u && camDbgFrames<40u*camDbgCount) {
				char shot[64];
				snprintf(shot,sizeof shot,SD_ROOT "camdbg_%d.ppm",idx+1);
				gfxFlushBuffers();
				captureFramebuffer(GFX_TOP,shot);
			}
			camDbgFrames++;
			if (idx!=camDbgIndex) {
				camDbgIndex=idx;
				renderFrameSetFov(camDbgFov[idx]);
			}
			retailCamWantView=camDbgView[idx];
		}
		retailCamLookBack = input.ctl.lookBack && !inspectCity;
		if (raceCheats.enabled[CHEAT_BUBBLE] && !(frontendActive && feFlow.state != MENUS_RACE)) {
			camRaceSetProjYScale(cheatsRaceFrame(&raceCheats, false));
			renderFrameRelens(false);
		}
		if (!g_dashUi) {
			/* automated / legacy console runs keep the old inspection keys */
			if ((input.pressed & KEY_SELECT) && !eventRequested) inspectCity = cityOk && !inspectCity;
			if ((input.pressed & KEY_L) && !g_ctlCfg.layout && !eventRequested && !(simActive && load.playerEnabled)) {
				inspectRoute = selectedRoute.count && !inspectRoute;
				if (inspectRoute) inspectCity = true;
			}
			if ((input.pressed & KEY_Y) && !g_ctlCfg.layout && !(simActive && load.playerEnabled)) doRestart=true;
		}
		if ((timingWindow==TIMING_ACTIVE || selectionTimingPending) && (timingInterruption || doRestart || inspectCity)) {
			const char *reason=doRestart ? "restart" : timingInterruption;
			diagRaceWindow("race-interrupt",residencyClock.session,timingAttempt,timingRaceIndex,diagFrameNo,reason?reason:"inspection");
			if (timingWindow==TIMING_ACTIVE) timingWindow=TIMING_CLOSED;
			selectionTimingPending=false;
		}
		if (capture.count && (timingInterruption || doRestart || inspectCity)) {
			capture.status=TICK_CAPTURE_INTERRUPTED;
			break;
		}
		if (doRestart) {
			diagLog("RACE RESTART frame=%u",diagFrameNo);
			raceRadioRestart(&radio);
			audioPlayerReceptionStop();
			audioReceptionReset(&sounds.reception,musicLevelIndex(radio.level));
			timingAttempt++;
			timingWindow=TIMING_ARMED;
			raceRestart(&race);
			camFlybyRestart();   /* T6 */
			{CityDate fogNow;if (readCityAudioDate(&fogNow)) fogRaceRestart(&fogNow);}   /* T5 */
			if (cityDriving) {
				runError=restartCityDrive(&race,routeStartY,false,isPauseRestart);
				if (runError) break;
				if (opponentSpecCount && opponentInitialCars!=1+opponentSpecCount) {
					runError="Could not restart all required opponents";
					break;
				}
				sessionBeginAttempt();
			}
			VehicleSimState resetPlayer={0};
			if (simActive) vehicleSimGetState(&vehicleSim,&resetPlayer);
			diagLog("HANDLING restart session=%u attempt=%u path=%s transmission=%s gear=%d "
			        "spawn=%.3f,%.3f,%.3f yaw=%.4f speed=%.3f",
			        residencyClock.session,timingAttempt,simActive ? "vehicle_sim" : "none",
			        simActive ? (vehicleSim.config.automatic ? "auto" : "manual") : "unavailable",
			        (int)resetPlayer.gear,race.x,race.y,race.z,race.yaw,race.speed);
			if (qaReplay) {
				qaReplay->haveIndex=0;
				qaReplayTicks=0;
				qaSector=(QaReplaySector){0};
				qaReplayContactTicks=qaReplayGroundLostTicks=0;
			}
			wheelTravel=wheelSteer=0;
			stepDebt = 0.0f;
			drawHud(&race, fps, &assets, meshOk && (routeRequired || texOk) && (!assets.city[0] || cityOk), cityOk, inspectCity,
			        load.playerEnabled && simActive);
		}

		/* Nothing is blended across a restart, a pause or a suspend (dt = 0). */
		if (doRestart || !(dt>0.0f)) {tickNow=raceTickState(&rc);renderInterpHold(&tickNow);}

		/* Only the human pad is converted here; every scripted and replay driver below already writes the Race.yaw convention. */
		float steer = controlsRaceSteer(input.ctl.steer);
		if (renderTest) {
			inspectCity = cityOk && !driveTest;
			inspectAngle = -0.65f + renderTestFrame * (6.2831853f / 360.0f);
			steer = 0.0f;
			if (routeTest) { inspectRoute = true; routeDistance = renderTestFrame * selectedRoute.length / 360.0f; }
		}
		float pedal = input.ctl.pedal;
		if (driveTest) {
			const unsigned scriptFrame=labRun ? labTick : renderTestFrame;
			pedal=scriptFrame<240?1.0f:scriptFrame<300?-1.0f:1.0f;
			steer=scriptFrame<120?0:scriptFrame<240?0.2f:scriptFrame<300?0:-0.2f;
		}
		if (inspectRoute && !renderTest) routeDistance += pedal * dt * 20.0f;
		if (inspectCity) {
			inspectAngle += steer * dt * 0.65f;
			steer = pedal = 0.0f;
		}
		if (simActive && g_ctlCfg.manual) {
			if (raceMenuFrame || doRestart || inspectCity || (eventReady && !eventCanDrive(&cityEvent)))
				vehicleSimRequestShift(&vehicleSim,VEHICLE_SHIFT_NONE);
			else {
				if (input.ctl.gearUp) vehicleSimRequestShift(&vehicleSim,VEHICLE_SHIFT_UP);
				if (input.ctl.gearDown) vehicleSimRequestShift(&vehicleSim,VEHICLE_SHIFT_DOWN);
			}
		}
		diagStage(DIAG_STAGE_INPUT);
		diagMark("frame-sim");
		diagTestHook(diagFrameNo);
		/* Timed races use the event cadence; route-only native handling uses the simulator cadence. */
		const float tickStep = eventReady ? (float)eventConfig.blanks / eventConfig.refresh :
		                       simActive ? 1.0f / vehicleSim.config.tickRate : 1.0f / 30.0f;
		/* Menu actions are consumed before the next driving frame. */
		if (raceMenuFrame) stepDebt=0.0f;
		else if (eventTest) stepDebt=tickStep*4;
		else if (driveTest) stepDebt=tickStep;
		else stepDebt += fminf(renderFrameStepTime(dt,tickStep), 0.1f);
		while (stepDebt >= tickStep) {
			if (camFlybyTick(tickStep,(input.held & KEY_A)!=0)) {stepDebt-=tickStep;continue;}   /* T6: the race waits */
			if (cityDriving) {
				if (!inspectCity) {
					RaceStep step;
					SIMSUB(SIMSUB_BEGIN,raceTickBegin(&rc,&step,&steer,&pedal));
					bool vehicleOk;
					SIMSUB(SIMSUB_VEHICLE,vehicleOk=raceTickVehicle(&rc,&step,&input,doRestart,&steer,&pedal,tickStep));
					if (!vehicleOk) break;
					SIMSUB(SIMSUB_EFFECTS,effectsWorldTick(simActive ? &vehicleSim : NULL,opponentsActive ? &raceCars : NULL,retailCamReady ? retailCamObjs[0].eye[0] : race.x));
					raceTickCounters(&rc,&step,steer);
					if (eventReady) {
						SIMSUB(SIMSUB_RULES,raceTickRules(&rc,&step));
						if (capture.count && !raceTickCaptureAppend(&rc,&step)) break;
					}
				}
			}
			stepDebt -= tickStep;
			tickNow=raceTickState(&rc);
			renderInterpTick(&tickNow);
			if (capture.count && capture.used==capture.count) break;
		}
		if (capture.status || qaReplayFailed || runError) break;
		if (camTvResultsStep(raceMenuFrame && feFlow.state==MENUS_RESULTS,(float)(frameGapMs/1000.0))) {raceTickCamera();tickNow=raceTickState(&rc);renderInterpHold(&tickNow);}   /* T6 */
		rc.fpsTime += dt;
		diagStage(DIAG_STAGE_SIM);
		raceSimHitchReport((unsigned)diagFrameNo,(long)cityEvent.clock);
		diagMark("frame-audio");
		VehicleSimState playerState;
		const VehicleSimState *player=NULL;
		if (simActive) {
			vehicleSimGetState(&vehicleSim,&playerState);
			player=&playerState;
		}
		raceAudioFrame(&rc,player,raceMenuFrame,diagFrameNo);
		rc.hudTime += dt;
		bool saveAfterResultPreview=raceCommitFinish(&rc);
		if (eventTest && cityEvent.phase==EVENT_RESULTS) {
			eventFinishFrames++;
			drawHud(&race,fps,&assets,meshOk && (routeRequired || texOk) && cityOk,cityOk,inspectCity,load.playerEnabled && simActive);
		}
		diagStage(DIAG_STAGE_SERVICES);
		diagMark("frame-prep");
		/* Keep the ordinary frame loop. The private QA view omits scene draws only while driving. */
		const bool drawScene=!(qaDisplay.vehicleView && eventCanDrive(&cityEvent));
		float carY;
		C3D_FVec eye, at;
		/* What is drawn: the last tick, or between the last two when frames come faster (render_interp.h). */
		tickNow=raceTickState(&rc);
		const RenderDrawState *seen=renderInterpFrame(&tickNow,stepDebt/tickStep,renderFrameBlends() && !inspectCity);
		raceCameraPose(&rc,seen,&input,inspectCity,inspectRoute,inspectAngle,routeDistance,&carY,&eye,&at);
		{   /* Host harness hook, inert on the console (no environment): what the pad did to the car and the camera
		     * (host/mirror_check.py). The car's right is forward x up, as in the original. */
			static int steerLog=-1;
			static unsigned steerLogFrame;
			if (steerLog<0) steerLog=getenv("MSR_HOST_STEERLOG")!=NULL;
			if (steerLog && simActive && steerLogFrame++%6u==0) {
				float carSteer;
				const float fx=pmSinf(race.yaw), fz=pmCosf(race.yaw);
				memcpy(&carSteer,vehicleSim.car+0x320,sizeof carSteer);
				diagLog("STEERPROBE pad=%.4f car=%.4f look=%.4f yaw=%.5f speed=%.3f eye_right=%.3f",input.ctl.steer,carSteer,
				        input.ctl.lookYaw,race.yaw,race.speed,(eye.x-race.x)*-fz+(eye.z-race.z)*fx);
			}
		}
		C3D_FVec up  = fv(0.0f, 1.0f, 0.0f);
		up.w = 0.0f;
		/* The frame's description: everything render_frame draws it from. */
		RenderFrame scene={.eye=eye,.at=at,.up=up,.drawScene=drawScene,.inspectCity=inspectCity,.cityDriving=cityDriving,
		    .carReady=meshOk,.vehicleView=qaDisplay.vehicleView,.checkWheels=renderTest,.dashboard=g_dashUi && g_dashPage,
		    .nightLift=rc.nightLift ? *rc.nightLift : 0,
		    .cityCutoutRef=assets.cityCutoutRef,.exp=g_exp.exp,
		    .cars={.player={.record=simActive ? seen->player->car : NULL,.x=seen->race.x,.y=seen->race.y,.z=seen->race.z,
		                    .yaw=seen->race.yaw,
		                    .face=simActive ? vehicleGroundCarFace(&raceGround,seen->player->car) : 0xffffffffu,
		                    .drawY=carY,.travel=seen->travel,.steer=seen->steer}},
		    /* Attached views: the original does not draw the player's own car. */
		    .hideOwnCar=simActive && retailCamReady && retailCamObjs[0].mode==2,
		    .mirror=simActive && retailCamReady && retailCamObjs[1].mode==3 ? &seen->mirror : NULL,
		    /* World effects (effects_world.h): shadows and skid marks on the road. */
		    .ground=&raceGround,.simPlayer=seen->player,.simOpponents=seen->opponents,
		    .drawDrop=simDrawOffset,.fogLevel=eventReady ? eventSetup.fog : 0};
		for (int i=1;opponentsActive && i<raceCars.count;i++) {
			const RaceCar *o=&seen->opponents->car[i];
			if (!o->live) continue;
			u8 gAlpha=0;
			if (ghostActive && o->source==RACE_INPUT_GHOST) {
				VehicleSimState gs;
				vehicleSimGetState(o->sim,&gs);
				const float distM=hypotf(gs.x-seen->race.x,gs.z-seen->race.z);
				gAlpha=ghostRenderAlpha(!feFlow.launch.ghostSolid,distM);
			}
			scene.cars.opponent[scene.cars.opponentCount++]=(RenderOpponentCar){.sim=o->sim,.drawOffset=o->drawOffset,
			    .travel=seen->opponentTravel[i],.steer=o->input.steer*0.6f,.slot=(unsigned)(i-1),
			    .face=vehicleGroundCarFace(&raceGround,o->sim->car),.ghostAlpha=gAlpha};
		}
		camFlybyScene(&scene);   /* T6 */
		if (!qaCamposeFrame(&scene,paramsLoaded && bodyReady && cityDriving ? &vehicleParams : NULL,&vehicleContactBody,&collisionGrid,renderExpChangesScene(&g_exp))) break;
		const bool drawCars=renderFrameShowsCars(&scene);
		renderFramePrepare(&scene);
		if (simActive) camProbeFrame(&input.ctl,vehicleSim.car,race.x,carY,race.z,race.yaw,race.speed,eye,at,drawCars && !scene.hideOwnCar);   /* T6 host probe */
		if (!renderFrameBegin(&scene,saveAfterResultPreview)) {
			if (saveAfterResultPreview) sessionCommit(false);
			if (capture.count && capture.used==capture.count) break;
			continue;
		}
		if (!drawScene && ++reducedSceneFrames==1)
			diagLog("QA CHAPTER scene first reduced frame=%u",diagFrameNo);
		/* Read the last SDK queue and CPU samples before submitting another frame. */
		float completedQueueMs, completedCpuMs, completedCommandMs;
		const bool priorFrameSample=renderFrameLastTimes(diagFrameNo,&completedQueueMs,&completedCpuMs,&completedCommandMs);
		diagMark("frame-draw");
		if (renderTest && renderTestFrame==180) {
			gfxFlushBuffers();
			framebufferCaptures+=captureFramebuffer(GFX_TOP,baseAsset("render_top.ppm"));
			framebufferCaptures+=captureFramebuffer(GFX_BOTTOM,baseAsset("render_bottom.ppm"));
		}
		if (eventTest && (renderTestFrame==30 || renderTestFrame==480 || eventFinishFrames==3)) {
			const char *top=eventFinishFrames==3 ? baseAsset("event_results_top.ppm") :
			    renderTestFrame==30 ? baseAsset("event_countdown_top.ppm") : baseAsset("event_racing_top.ppm");
			const char *bottom=eventFinishFrames==3 ? baseAsset("event_results_bottom.ppm") :
			    renderTestFrame==30 ? baseAsset("event_countdown_bottom.ppm") : baseAsset("event_racing_bottom.ppm");
			gfxFlushBuffers();
			framebufferCaptures+=captureFramebuffer(GFX_TOP,top);
			framebufferCaptures+=captureFramebuffer(GFX_BOTTOM,bottom);
		}
		qaCamposeCapture();
		RenderCarSubmit carSubmit={0};
		/* T5: fog follows the clock. After renderFrameBegin (the last frame's GPU work is over), before this one's draws. */
		{CityDate fogNow;if (!assets.fogProfile[0] && !(frontendActive && (feFlow.state==MENUS_PAUSE || feFlow.state==MENUS_CONFIRM)) && readCityAudioDate(&fogNow) && fogRaceRefresh(&sceneFog,&fogNow)) {renderCitySetFog(&sceneFog,RENDER_NEAR,renderFrameFar());if (!(fogRaceChanges()&(fogRaceChanges()-1u))) diagLog("SCENE FOG change=%u clock=%02d:%02d:%02d rgb=%06lx far_entry=%02x",fogRaceChanges(),(int)fogNow.hour,(int)fogNow.minute,(int)fogNow.second,(unsigned long)sceneFog.rgb,(unsigned)sceneFog.coefficient[0]);}}
		renderFrameDraw(&scene,&carSubmit);
		if (!scene.dashboard || (frontendActive && feFlow.state != MENUS_RACE)) dashboardDirty=true;
		if (scene.dashboard) {
			if (frontendActive && feFlow.state != MENUS_RACE) {
				rc.frameTrace.count=rc.frameTrace.next=0;
				touchPage=feFlow.state;
				touchCursor=feFlow.cursor;
				MenusViewLines menuLines;
				menus3dsApplyPageStyle(feFlow.state);
				if (saveAfterResultPreview) {
					menusViewSavingResult(&feFlow,menuLines);
					dash3dsDrawMenu(menuLines,&g_raceMenuLayout,NULL,NULL);
				} else if (stereoUi.open) {
					AudioStereoStatus st;
					raceRadioGetStereoStatus(&radio,&st);
					audioStereoRender(&stereoUi,&st,menuLines);
					dash3dsDrawStereo(menuLines,&stereoUi,&st);
				} else {
					menus3dsRender(&feFlow,menuLines);
					if (feFlow.state==MENUS_PAUSE && radio.started)
						dash3dsDrawPause(menuLines,&g_raceMenuLayout,menus3dsBackLabel(feFlow.state));
					else dash3dsDrawMenu(menuLines,&g_raceMenuLayout,menus3dsInputHint(feFlow.state),
					                     menus3dsBackLabel(feFlow.state));
				}
			} else {
				const bool refresh=renderFrameRefreshBottom(dashboardDirty || doRestart || !(dt>0.0f));
				DashData dd;
				memset(&dd,0,sizeof dd);
				char liveObjective[128],liveText[48];
				const char *shownObjective=raceObjective;
				if (refresh && evsChallengeLive(&cityEvs,liveText,sizeof liveText)) {   /* 0x8c05346e: pass count / lapped */
					snprintf(liveObjective,sizeof liveObjective,"%s  %s",raceObjective,liveText);
					shownObjective=liveObjective;
				}
				fillDash(&dd,&race,player,shownObjective,refresh);
				dd.nightPanel=nightPanel;
				dd.nightLift=scene.nightLift;
				dashTraceFrame(&rc.frameTrace,doRestart ? 0.0f : dt*1000.0f);
				if (refresh && rc.livePanel) {
					dd.trace=&rc.frameTrace;
					dd.marked=rc.markUntil && svcGetSystemTick()<rc.markUntil;
					dd.steer=simActive ? vehicleSim.appliedPad.steer : 127;
					dd.throttle=simActive ? vehicleSim.appliedPad.throttle : 0;
					dd.brake=simActive ? vehicleSim.appliedPad.brake : 0;
				}
				if (camFlybyActive()) { CityDate sys, loc; if (readCityAudioDate(&sys)) { citytimeCityClock(&sys, camFlybyCityGmt(), citytimeHomeGmt(), 0, 0, 30, &loc); dd.flybyHour=(int)loc.hour; dd.flybyMinute=(int)loc.minute; dd.flybyClockValid=true; } }   /* X3: V7 flyby clock */
				dash3dsDrawRace(renderFrameTarget(),&dd,refresh);
				dashboardDirty=false;
			}
			renderFrameAfterCitro2d();
		}
		renderFrameEnd();
		/* Correlate the heartbeat and a manual report with the actual
		 * camera and the submitted main-view road effects. No SD reads
		 * or per-frame formatted logging in the driving loop. */
		bool viewChanged=false;
		if (frontendActive && drawScene && cityDriving && !inspectCity && !camFlybyActive()) {
			unsigned key=(unsigned)camRaceView() | (scene.nightLift<<8) |
			             ((unsigned)scene.hideOwnCar<<12) | ((unsigned)(scene.mirror!=NULL)<<13) |
			             ((unsigned)scene.tvCamera<<14);
			viewChanged=key!=viewKey || timingAttempt!=viewAttempt;
			if (viewChanged || diagFrameNo-viewFrame>=120 || manualReportReason) {
				const unsigned *fx=effectsRoadTriangles();
				diagLog("ROAD VIEW session=%u attempt=%u frame=%u circuit=%s variant=%s rain=%d fog=%d"
				        " camera=%s tv=%u mirror=%u hidden=%u lift=%u cars=%u xyz=%.2f,%.2f,%.2f eye=%.2f,%.2f,%.2f"
				        " shadow_tris=%u tread_tris=%u beam_tris=%u smoke_tris=%u prev_gpu_ms=%.2f marker=%u",
				        residencyClock.session,timingAttempt,diagFrameNo,assets.circuitId,assets.sceneVariant,
				        weatherRain,scene.fogLevel,camRaceName(),(unsigned)scene.tvCamera,(unsigned)(scene.mirror!=NULL),
				        (unsigned)scene.hideOwnCar,scene.nightLift,(unsigned)scene.cars.opponentCount+1,
				        seen->race.x,seen->race.y,seen->race.z,eye.x,eye.y,eye.z,
				        fx[FX_SHADOW],fx[FX_TREAD],fx[FX_BEAM],fx[FX_SMOKE],priorFrameSample ? completedQueueMs : -1.0f,
				        (unsigned)(manualReportReason!=NULL));
				viewKey=key;viewAttempt=timingAttempt;viewFrame=diagFrameNo;
			}
		}
		if (freeDrive && freeDriveViewAttempt != timingAttempt && drawScene && !inspectCity) {
			freeDriveViewAttempt=timingAttempt;
			diagLog("FREE DRIVE VIEW session=%u attempt=%u frame=%u circuit=%s path=%s camera=%s"
			        " start_road_y=%.3f car=(%.3f,%.3f,%.3f) draw_y=%.3f eye=(%.3f,%.3f,%.3f)"
			        " target=(%.3f,%.3f,%.3f) player_queued=%u city_opaque_corners=%lu",
			        residencyClock.session,timingAttempt,diagFrameNo,feFlow.launch.circuit ? feFlow.launch.circuit : "-",
			        simActive ? "vehicle_sim" : "none",highCamera ? "high" : "chase",routeStartY,
			        race.x,race.y,race.z,carY,eye.x,eye.y,eye.z,at.x,at.y,at.z,
			        (unsigned)(drawCars && renderCarInfo().batches),(unsigned long)renderCityInfo().visibleOpaqueCorners);
		}
		if (!vehicleSubmitLogged && frontendActive && drawScene && drawCars && renderCarInfo().batches) {
			vehicleSubmitLogged=true;
			diagLog("CAR SUBMIT session=%u frame=%u id=%s paint=%s model=%s mesh=%08lx params=%08lx params_loaded=%u materials=%s interior_corners=%lu circuit=%s",
			        residencyClock.session,diagFrameNo,assets.vehicleId[0] ? assets.vehicleId : "-",
			        assets.vehiclePaintSlot[0] ? assets.vehiclePaintSlot : "-",
			        assets.vehicleRenderModel[0] ? assets.vehicleRenderModel : "-",
			        (unsigned long)carMeshHash,(unsigned long)paramsHash,(unsigned)paramsLoaded,
			        assets.vehicleMaterialsCrc[0] ? assets.vehicleMaterialsCrc : "-",
			        (unsigned long)carSubmit.interiorCorners,
			        feFlow.launch.circuit ? feFlow.launch.circuit : "-");
			if (assets.vehicleDriverMounts[0])
				diagLog("CAR DRIVER MOUNTS session=%u frame=%u %s",
				        residencyClock.session,diagFrameNo,assets.vehicleDriverMounts);
			if (assets.vehicleDriverArchive[0])
				diagLog("CAR DRIVER WHEEL session=%u frame=%u corners=%lu",
				        residencyClock.session,diagFrameNo,(unsigned long)carSubmit.driverWheelCorners);
		}
		if (saveAfterResultPreview) sessionCommit(false);
		diagMark("frame-log");
		const bool drivingFrame=simActive && cityDriving && drawScene && !inspectCity && !raceMenuFrame &&
		                        !camFlybyActive() && !demoActive && (!eventReady || eventCanDrive(&cityEvent));
		diagDriveFrame(diagFrameNo,drivingFrame ? timingAttempt : 0,priorFrameSample ? completedQueueMs : -1.0f,
		               completedCommandMs,viewChanged);
		diagFrameEnd(diagFrameNo++,priorFrameSample,completedQueueMs,completedCpuMs,C3D_GetCmdBufUsage());
		if (saveAfterResultPreview)
			diagLog("PROFILE finish preview submitted frame=%u",diagFrameNo-1);
		if (scene.dashboard && !saveAfterResultPreview && ordinaryChapter &&
		    feFlow.state == MENUS_RESULTS && feFlow.result.finished &&
		    !feFlow.result.abandoned && !feFlow.result.stageComplete &&
		    resultsSubmittedAttempt != timingAttempt) {
			resultsSubmittedAttempt=timingAttempt;
			diagLog("FRONTEND results race=%d session=%u attempt=%u laps=%u/%u frame=%u"
			        " target_ms=%lu best_ms=%ld scored=%u outcome=%u kudos_tenths=%ld",
			        feFlow.launch.raceIndex,residencyClock.session,timingAttempt,
			        cityEvent.completed,(unsigned)eventConfig.laps,diagFrameNo-1,
			        (unsigned long)eventConfig.targetMs,(long)cityEvent.bestMs,
			        (unsigned)cityKudos.scored,(unsigned)(cityKudos.scored?cityKudos.score.outcome:KUDOS_UNATTEMPTED),
			        cityKudos.scored?(long)cityKudos.score.tenths:0L);
		}
		if (qaDisplay.firstFrame && !firstDriveFrameLogged && timingWindow==TIMING_ACTIVE) {
			/* Observe submission once. Passing the conservative clip test does not establish visible pixels. */
			firstDriveFrameLogged=true;
			fpos origin;
			bool posed;
			const char *clip=renderFrameProbeFirstFrame(&scene,&origin,&posed);
			diagLog("QA FIRST FRAME race=%d session=%u attempt=%u frame=%u player_draw=%s posed=%u clip=%s"
			        " eye=(%.2f,%.2f,%.2f) target=(%.2f,%.2f,%.2f) up=(%.2f,%.2f,%.2f)"
			        " body_origin_view=(%.2f,%.2f,%.2f) sim_y=%.3f draw_offset=%.3f",
			        timingRaceIndex,residencyClock.session,timingAttempt,diagFrameNo-1,drawCars?"queued":"skipped",
			        (unsigned)(drawCars && posed),clip,eye.x,eye.y,eye.z,at.x,at.y,at.z,
			        up.x,up.y,up.z,origin.x,origin.y,origin.z,race.y,simActive?simDrawOffset:0.0f);
		}
		if (capture.count && capture.used==capture.count) break;
		if (benchmarkRace >= 0 && feFlow.state == MENUS_RESULTS) break;
		if (labRun && labPhase!=LAB_INIT && !labFinished) {
			const bool driving=!eventReady || eventCanDrive(&cityEvent);
			if (labPhase==LAB_RESTARTING) {   /* the restart and countdown frames are not measured: counting starts when the car may drive */
				if (driving) {
					diagLabBegin();
					labPhase=LAB_RUNNING;
				}
			} else if (driving && ++labTick>=g_exp.labTicks) {
				diagLabLine(labConfigs[labConfig].name,labTick,race.x,race.y,race.z);
				if (++labConfig>=LAB_CONFIGS) labFinished=true;
				else labPhase=LAB_INIT;
			}
		}
		if (renderTest) {
			if (renderLog && renderTestFrame % 30 == 0) {
				fprintf(renderLog, "%u,%.3f,%.4f,%"PRIu32",%.3f,%.4f,%.4f,%.4f,%.4f,%u,%.6f,%.6f\n", renderTestFrame, dt*1000.0f,
				        inspectAngle, linearSpaceFree(), routeDistance,race.x,race.y,race.z,race.speed,driveContacts,wheelTravel,wheelSteer);
				fflush(renderLog);
			}
			++renderTestFrame;
			if (eventTest ? (eventFinishFrames>=3 || renderTestFrame>=eventFrameLimit) : (!labRun && renderTestFrame>=360)) break;
		}

		soakRunFrame(race.x,race.z,race.speed,input.held);
		raceHudRefresh(&rc,&fps,inspectCity,drawScene);
	}
	runEnd=svcGetSystemTick();
	if (timingWindow==TIMING_ACTIVE)
		diagRaceWindow("race-interrupt",residencyClock.session,timingAttempt,timingRaceIndex,diagFrameNo,
		               sessionEnd==SESSION_APPLET_EXIT?"applet-exit":"loop-exit");
	diagBeginPhase("session-log-drain");
	raceLogDrained=diagEndRaceLog();
	const RaceTotals totals={
		.vehicleView=qaDisplay.vehicleView,
		.frame=renderFrameStats(),
		.reducedSceneFrames=reducedSceneFrames, .city=*renderCityStats(), .cars=*renderCarStats(),
		.race=&race, .eventTest=eventTest, .renderTestFrame=renderTestFrame,
		.framebufferCaptures=framebufferCaptures, .groundQueries=groundQueries, .groundMisses=groundMisses,
		.wheelTravel=wheelTravel, .replayLane=replayLane,
		.driveSteps=driveSteps, .driveContacts=driveContacts, .driveMisses=driveMisses, .bodyQueries=bodyQueries,
		.bodyQueryFailures=bodyQueryFailures, .bodyOverlapSteps=bodyOverlapSteps, .bodyPeakOverlapReferences=bodyPeakOverlapReferences,
	};
	raceLogRenderTotals(&totals);
	if (renderLog) raceWriteRenderFooter(renderLog,&totals);
	goto cleanup;

loadCancelled:
	sessionEnd=SESSION_APPLET_EXIT;
cleanup:;
	if (!runStart && load.cancelled) {
		sessionEnd=aptShouldClose() ? SESSION_APPLET_EXIT : SESSION_LOAD_CANCELLED;
		initError=NULL;
	}
	bool loadStopped=initError || !runStart;
	if (loadStopped) {
		if (!residencyPhasesLogged) logResidencyPhases(&residencyClock);
		if (initError)
			diagLog("LOAD FAILURE session=%u phase=%s reason=%s",residencyClock.session,diagCurrentPhase(),initError);
		else
			diagLog("LOAD CANCELLED session=%u phase=%s reason=%s",residencyClock.session,diagCurrentPhase(),
			        sessionEnd==SESSION_LOAD_CANCELLED ? "player-cancelled" : "applet-exit");
	}
	u64 teardownStart=svcGetSystemTick();
	bool renderLogComplete=true;
	if (renderLog) {
		diagBeginPhase(loadStopped ? "load-cleanup-render-log" : "session-cleanup-render-log");
		renderLogComplete=!ferror(renderLog);
		if (fclose(renderLog)!=0) renderLogComplete=false;
	}
	if (g_dashUi) {
		diagBeginPhase(loadStopped ? "load-cleanup-dashboard" : "session-cleanup-dashboard");
		dash3dsClose();g_dashUi=g_dashPage=false;menus3dsSetConsole(true);
		if (!aptShouldClose()) consoleClear();
	}
	/* Citro3D drains the render queue before the GPU buffers are released. */
	if (renderFrameGpuOpen()) {
		diagBeginPhase(loadStopped ? "load-cleanup-gpu" : "session-cleanup-gpu");
		renderFrameCloseGpu();
	}
	diagBeginPhase(loadStopped ? "load-cleanup-assets" : "session-cleanup-assets");
	effectsWorldUnload();
	renderCityFree();
	renderCourseFree();
	renderCarFree();
	diagBeginPhase(loadStopped ? "load-cleanup-audio-log" : "session-cleanup-audio-log");
	audioPlayerLog(audioDiagLine);
	diagBeginPhase(loadStopped ? "load-cleanup-audio-exit" : "session-cleanup-audio-exit");
	if (radio.started) {
		diagLog("AUDIO radio opens=%u failed=%u gave_up=%d",(unsigned)radio.audio.log_opens,(unsigned)radio.audio.log_open_fail,radio.audio.gave_up);
		char clip[64];
		if (radio_audio_path(clip,sizeof clip,radio.audio.firstPart,radio.audio.firstClip)==0)
			diagLog("AUDIO radio first=%s",clip);
		for (int voice=0;voice<2;++voice)
			if (radio_audio_path(clip,sizeof clip,radio.audio.lastPart[voice],radio.audio.lastClip[voice])==0)
				diagLog("AUDIO radio last voice=%d clip=%s",voice,clip);
	}
	if (frontendActive && radio.started) {
		AudioCdSettings cdAfter;
		raceRadioGetStereo(&radio,&cdAfter);
		menusProfileSetStereo(&cdAfter);
	}
	raceRadioStop(&radio);
	audioReverbFree(&sounds.reverb);
	bool audioStopped=audioPlayerRelease();   /* NDSP stays up for the frontend (or feAudioClose at the end of main releases it) */
	if (!audioStopped) {
		static const char message[]="MSR cleanup: music reader did not stop";
		svcOutputDebugString(message,sizeof message-1);
	}
	diagBeginPhase(loadStopped ? "load-cleanup-physics" : "session-cleanup-physics");
	free(qaReplay);
	if (opponentsActive) raceCarsFree(&raceCars);
	aiRaceUnload();
	opponentsActive=false;
	renderCarFreeOpponents();
	memset(&aiField,0,sizeof aiField);
	routeFree(&driveAiRoute);free(aiPathBuffer);aiPathBuffer=NULL;aiPathReady=false;opponentSpecCount=0;opponentPairs=true;demoActive=false;ghostActive=false;   /* INT5: the frontend loop may load another session */
	{   /* MRG4: log before clearing simActive, or the summary always says path=none */
		unsigned long long physN;double physAvg,physMax;residencyPhysicsTotals(&residencyClock,&physN,&physAvg,&physMax);
		const char *path=loadStopped?"not-started":simActive?"vehicle_sim":"none";
		diagLog("PHYSICS summary path=%s vehicle_sim_ticks=%llu avg_ms_per_tick=%.5f max_ms_per_tick=%.5f session=%u",
		        path,physN,physAvg,physMax,residencyClock.session);
	}
	if (simActive) vehicleSimFree(&vehicleSim);
	simActive=false;
	routeFree(&selectedRoute);
	vehicleGroundGridFree(&raceGround);
	wallQueryGridFree(&raceWallQuery);
	collisionFree(&collisionGrid);
	renderFrameFreeShader();
	if (!raceLogDrained && sessionEnd!=SESSION_APPLET_EXIT && !aptShouldClose()) {
		diagBeginPhase("session-log-drain-retry");
		raceLogDrained=diagEndRaceLog();
	}
	const char *cleanupError=!audioStopped ? "music reader did not stop" :
	    !raceLogDrained ? "race diagnostic log writer did not stop" :
	    !renderLogComplete ? "render diagnostic log incomplete" : NULL;
	diagBeginPhase(loadStopped ? "load-cleanup-summary" : "session-cleanup-summary");
	const unsigned long linearAfterTeardown=linearSpaceFree();
	diagLog("RESIDENCY session=%u teardown_ms=%.1f linear_free=%lu session_ms=%.1f",residencyClock.session,
	        (double)(svcGetSystemTick()-teardownStart)*1000.0/SYSCLOCK_ARM11,linearAfterTeardown,
	        residencyElapsedMs(&residencyClock,svcGetSystemTick()));
	if (loadStopped) {
		diagLog("SESSION PERF session=%u outcome=%s frames=0 load_elapsed_ms=%.1f linear_entry=%lu linear_after=%lu",
		        residencyClock.session,cleanupError?"teardown-failed":initError?"load-failed":"load-cancelled",
		        residencyElapsedMs(&residencyClock,teardownStart),linearAtEntry,linearAfterTeardown);
	} else {
		diagLog("SESSION PERF session=%u outcome=%s frames=%u load_to_run_ms=%.1f run_elapsed_ms=%.1f linear_entry=%lu linear_ready=%lu linear_after=%lu",
		        residencyClock.session,cleanupError?"teardown-failed":(qaReplayFailed || runError)?"run-failed":sessionEnd==SESSION_APPLET_EXIT?"run-cancelled":"run-ended",
		        diagFrameNo,residencyElapsedMs(&residencyClock,runStart),
		        (double)(runEnd-runStart)*1000.0/SYSCLOCK_ARM11,linearAtEntry,linearAtReady,linearAfterTeardown);
	}

	if (cleanupError) {
		tickCaptureFree(&capture);
		sessionError=cleanupError;
		diagLog("SESSION CLEANUP FAILED session=%u reason=%s",residencyClock.session,cleanupError);
		return SESSION_CLEANUP_ERROR;
	}
	if (sessionEnd==SESSION_APPLET_EXIT || ((initError || sessionEnd==SESSION_LOAD_CANCELLED) && aptShouldClose())) {
		tickCaptureFree(&capture);
		return SESSION_APPLET_EXIT;
	}
	if (runError) {
		tickCaptureFree(&capture);
		sessionError=runError;
		diagLog("SESSION RUN FAILED session=%u reason=%s",residencyClock.session,runError);
		/* The menu shows the reason; the standalone pack has no menu, so it waits on it. */
		if (!frontendActive && benchmarkRace<0 && waitOnLoadError("run-error-prompt",runError,"exit")) return SESSION_APPLET_EXIT;
		return SESSION_ERROR;
	}
	if (benchmarkRace >= 0 && runStart) diagFlush();
	if (benchmarkRace >= 0 && runStart && !diagLogComplete()) {
		tickCaptureFree(&capture);
		sessionError="race diagnostic log incomplete";
		return SESSION_ERROR;
	}
	if (capture.count) {
		if (!capture.status && capture.used != capture.count) capture.status=TICK_CAPTURE_SHORT_WINDOW;
		bool saved=tickCaptureSave(&capture,SD_ROOT "host_tick_trace.raw",residencyClock.session,timingAttempt,captureHz);
		diagLog("TICK CAPTURE race=%u session=%u attempt=%u recorded=%u expected=%u status=%u saved=%d",
		        capture.race,residencyClock.session,timingAttempt,capture.used,capture.count,capture.status,saved);
		bool complete=saved && !capture.status;
		tickCaptureFree(&capture);
		if (!initError) {
			if (complete) return SESSION_TICKS;
			sessionError=saved ? "tick capture incomplete" : "could not save tick capture";
			return SESSION_ERROR;
		}
	}
	if (!initError) {
		if (qaReplayFailed) {
			sessionError="QA replay lost the native simulation";
			return SESSION_ERROR;
		}
		if (benchmarkRace < 0) return sessionEnd;
		if (timingFinished) return SESSION_CHAPTER_COMPLETE;
		sessionError = "Chapter timing ended before a complete race window";
		return SESSION_ERROR;
	}
	sessionError=initError;
	if (benchmarkRace >= 0) return SESSION_ERROR;
	if (load.playerEnabled) {
		/* Discard input left over from loading before restoring the event menu. */
		hidScanInput();
		return SESSION_ERROR;
	}

	bool appletClosed=waitOnLoadError("load-error-prompt",initError,frontendActive?"return to the selection":"exit");
	return appletClosed ? SESSION_APPLET_EXIT : SESSION_ERROR;
}

/* Top level: BOOT -> FRONTEND (one flow step per vblank, 60 Hz like list 0x8c10ad00) ->
 * RACE (raceSession; original handling at the race rate, qa/TICKRATE.md) -> RESULTS +
 * autosave -> FRONTEND ... -> EXIT. An absent catalog or explicit render/GPU test
 * request selects standalone. An unusable catalog stops interactive boot. */
static void lcPause(void *u) { (void)u; diagWatchdogSetPaused(true); audioPlayerPause(); }
static void lcFlush(void *u)
{
	(void)u;
	if (frontendActive) fsessPullFlow(&feStore, &feFlow);
	if (!frontendActive || !feStore.dirty) { diagLog("LIFECYCLE flush skipped (clean)"); return; }
	diagBeginPhase("lifecycle-flush-write");
	SavesResult r = fsessSaveIfDirty(&feStore);
	diagBeginPhase("lifecycle-flush-finish");
	diagPollReports();
	diagLog("LIFECYCLE flush save=%s", savesResultName(r));
	if (r != SAVES_OK) feFlow.saveNotice = feFlow.message = fsessSaveNoticeFor(&feStore);
}
static void lcResume(void *u)
{
	(void)u;
	diagWatchdogSetPaused(false);
	menus3dsInvalidateDisplayProbes();
	audioPlayerResume();
}

#ifndef MSR_HW_BUILD
static const char *readChapterRequest(int *race)
{
	FILE *request = fopen(SD_ROOT "host_chapter.txt", "rb");
	if (!request) return errno == ENOENT ? NULL : "could not open host_chapter.txt";
	static const char prefix[] = "MSRCHAPTER1 ";
	char line[20];
	size_t size = fread(line, 1, sizeof line, request);
	bool complete = feof(request) && !ferror(request);
	if (fclose(request) != 0 || !complete) return "could not read complete host_chapter.txt";
	size_t first = sizeof prefix - 1;
	if (size <= first + 1 || size > first + 4 || memcmp(line, prefix, first) || line[size - 1] != '\n')
		return "invalid host_chapter.txt format";
	int index = 0;
	for (size_t i = first; i + 1 < size; i++) {
		if (line[i] < '0' || line[i] > '9') return "invalid Chapter race index";
		index = index * 10 + line[i] - '0';
	}
	if (index >= MENUS_MAX_EVENTS) return "Chapter race index is out of range";
	*race = index;
	return NULL;
}

static bool readQaReplayProfile(QaReplayProfile *profile)
{
	static const char preview150[]="preview=0.15\n";
	static const char steerLimit30[]="stable_k=30\n";
	FILE *file=fopen(SD_ROOT "qa_replay_driver.txt","rb");
	if (!file) return errno==ENOENT;
	char text[16];
	size_t size=fread(text,1,sizeof text,file);
	bool complete=feof(file) && !ferror(file);
	if (fclose(file)!=0 || !complete) return false;
	if (!size) *profile=QA_REPLAY_DEFAULT;
	else if (size==sizeof preview150-1 && !memcmp(text,preview150,size)) *profile=QA_REPLAY_PREVIEW_150MS;
	else if (size==sizeof steerLimit30-1 && !memcmp(text,steerLimit30,size)) *profile=QA_REPLAY_STEER_LIMIT_30;
	else return false;
	return true;
}

static bool readEmptyQaRequest(const char *path,bool *requested)
{
	FILE *file=fopen(path,"rb");
	if (!file) return errno==ENOENT;
	bool empty=fgetc(file)==EOF && feof(file) && !ferror(file);
	if (fclose(file)!=0 || !empty) return false;
	*requested=true;
	return true;
}
#endif

static bool frontendSoundOn(void)
{
	return ctlSoundFromByte(feStore.settings.reserved[CTL_SETTINGS_SOUND_BYTE])!=0;
}

static const char *trialRequest(MenusFlow *f, MenusTrialRequest op, MenusTrialEntry *out)
{
	/* E125. Listing and previewing files also use the card. */
	dash3dsStopReader();
	if (op==TRIAL_WRITE) saveAudioBegin(&saveAudio,&feStore.fs);
	const char *error=timeTrialRequest(&feStore,f,op,out);
	if (op==TRIAL_WRITE) {
		saveAudioEnd(&saveAudio,&feStore.fs);
		diagLog("TRIAL save=%s circuit=%d weather=%d slot=%d",error ? error : "OK",
		        f->trials.circuit,f->trials.weather,f->trials.slot);
	}
	return error;
}

static void saveFrontendMenu(MenusAction a)
{
	if (a == MENUS_ACT_CHEAT_AUTO) {
		fsessApplyAutoCheat(&feStore, &feFlow, menusCheatActive(&feFlow, "AUTO"));
		return;
	}
	if (a == MENUS_ACT_CHALL_SKIP) {
		SavesResult r = fsessGrantCarChallengeSkip(&feStore, &feFlow);
		diagLog("CAR CHALLENGE skip car=%d save=%s", feFlow.carChallengeCar, savesResultName(r));
		return;
	}
	if (a == MENUS_ACT_DISCARD_CAR) {
		float loss = 0.0f;
		int slot = feFlow.discardSlot;
		SavesResult r = fsessDiscardCar(&feStore, &feFlow, slot, &loss);
		diagLog("GARAGE discard slot=%d loss=%.1f save=%s kudos=%.1f",
		        slot, (double)loss, savesResultName(r), (double)savesKudos(&feStore.profile));
		if (r == SAVES_OK) {
			static char msg[64];
			if (loss > 0.0f) snprintf(msg, sizeof msg, "Car discarded (-%.1f Kudos)", (double)loss);
			else snprintf(msg, sizeof msg, "Car discarded");
			feFlow.message = msg;
		} else {
			feFlow.message = fsessSaveNoticeFor(&feStore);
		}
		return;
	}
	fsessPullFlow(&feStore, &feFlow);
	const bool settings = a == MENUS_ACT_SAVE_SETTINGS;
	if (settings) {
		audioSettingsSeedAbsent(&feStore.profile);
		fsessApplyMenuSettings(&feStore, feFlow.settingsDraft);
		feAudioSetSound(frontendSoundOn());
		audioSettingsApply("settings", &feStore.profile, fsessMenuSettings(&feStore));
		{
			int tz = 0;
			if (evbHomeGmt(&fePack, &tz)) citytimeSetHomeGmt(tz);
		}
	}
	diagBeginPhase("frontend-save-write");
	SavesResult r = fsessSaveNow(&feStore);
	diagBeginPhase("frontend-save-finish");
	diagPollReports();
	diagLog("PROFILE save (%s)=%s", settings ? "settings" : "home", savesResultName(r));
	fsessSyncFlow(&feStore, &feFlow);
	if (settings) {
		feFlow.settingsDraft = feFlow.settings;
		feFlow.settingsSaveFailed = r != SAVES_OK;
	}
	feFlow.message = r == SAVES_OK ? (settings ? "Settings saved" : "Game saved") : fsessSaveNoticeFor(&feStore);
}

static void markChapterSelection(const MenusLaunch *launch, int benchmarkRace)
{
	if (launch->source != MENUS_SRC_CHAPTER || launch->raceIndex < 0 ||
	    (benchmarkRace >= 0 && launch->raceIndex != benchmarkRace)) return;
	selectionResumeCount = g_lc.resumeCalls;
	diagRaceWindow("event-selection",residencySessions+1,1,launch->raceIndex,0,
	               benchmarkRace < 0 ? "chapter-manual" : "chapter-scripted");
}

static void chapterBenchmarkFailed(int race, const char *reason)
{
	diagLog("BENCHMARK CHAPTER failed race=%d reason=%s", race, reason);
	diagFlush();
}

static void loadVmsIcon(void)
{
	uint8_t art[SAVES_VMS_ART_BYTES + 1];
	FILE *file = fopen(SD_ROOT "vms_icon.bin", "rb");
	size_t len = 0;
	if (file) {
		len = fread(art, 1, sizeof art, file);
		if (ferror(file)) len = 0;
		if (fclose(file)) len = 0;
	}
	diagLog("PROFILE VMS icon=%s", savesVmsSetIcon(art, len) ? "single" : "blank");
}

int main(void)
{
#ifdef MSR_ROMFS
	/* A self-contained cartridge still keeps progress on the emulated SD. */
	mkdir("sdmc:/3ds", 0777);
	mkdir(SD_ROOT, 0777);
	Result imageMount = romfsInit();
#endif
#ifdef MSR_HW_BUILD
	diagInit(SD_ROOT,"msr3ds " MSR_BUILD_ID " HW=1");
#else
	diagInit(SD_ROOT,"msr3ds " MSR_BUILD_ID " HW=0");
#endif
#ifdef MSR_ROMFS
	diagLog("IMAGE RomFS mount=%08lx, saves on SD", (unsigned long)imageMount);
#endif
	diagSdBench();
	msrLangBoot(SD_ROOT);
	/* The lower display already uses RGB565 in both console and C2D paths.
	 * Request it up front. libctru does not shrink the default BGR8 buffers. */
	gfxInit(GSP_BGR8_OES,GSP_RGB565_OES,false);
	{ LcHooks lh = { lcPause, lcResume, lcFlush, NULL }; lifecycleReset(&g_lc, &lh); lifecycleInstall3ds(&g_lc); }
	renderLoadSetConsole(consoleInit(GFX_BOTTOM, NULL));
	int benchmarkRace = -1;
	bool hostTimingRequested = false;
	QaReplayProfile qaReplayProfile = QA_REPLAY_DISABLED;
	QaDisplay qaDisplay={0};
	const char *benchmarkError = NULL;
	const char *catalogError = NULL;
	char catalogLoadNotice[192];
	static PackRevReport packRev;   /* data_rev of the pack root (packstamp.h) */
	const bool packRevRefused = packRevCheck(SD_ROOT, &packRev);
	diagLog("%s", packRev.log);
	if (packRev.notice[0] && !packRevRefused) printf("%s\n", packRev.notice);
#ifndef MSR_HW_BUILD
	benchmarkError = readChapterRequest(&benchmarkRace);
	if (!benchmarkError && !readQaReplayProfile(&qaReplayProfile))
		benchmarkError="qa_replay_driver.txt must be empty or contain preview=0.15 or stable_k=30 followed by LF";
	if (!benchmarkError && !readEmptyQaRequest(SD_ROOT "qa_first_frame.txt",&qaDisplay.firstFrame))
		benchmarkError="could not read qa_first_frame.txt as an empty file";
	if (!benchmarkError && !readEmptyQaRequest(SD_ROOT "qa_console_hud.txt",&qaDisplay.consoleHud))
		benchmarkError="could not read qa_console_hud.txt as an empty file";
	if (!benchmarkError && !readEmptyQaRequest(SD_ROOT "qa_vehicle_view.txt",&qaDisplay.vehicleView))
		benchmarkError="could not read qa_vehicle_view.txt as an empty file";
	if (!benchmarkError && qaDisplay.vehicleView && !qaDisplay.consoleHud)
		benchmarkError="qa_vehicle_view.txt needs the private QA console HUD";
	if (!benchmarkError && qaDisplay.consoleHud && (qaReplayProfile==QA_REPLAY_DISABLED || qaDisplay.firstFrame))
		benchmarkError="qa_console_hud.txt needs the replay driver and no first-frame capture";
	if (!benchmarkError && (qaReplayProfile!=QA_REPLAY_DISABLED || qaDisplay.firstFrame) && benchmarkRace<0)
		benchmarkError="QA replay and first-frame logging require host_chapter.txt";
	hostTimingRequested = benchmarkFilePresent(SD_ROOT "host_timing.txt");
#endif
	{
		FILE *t = fopen(SD_ROOT "render_test.txt", "rb"), *g = fopen(SD_ROOT "gpu_probe.txt", "rb");
		bool automated = qaCamposeBoot(SD_ROOT,g_assetRoot,sizeof g_assetRoot) || t || g;
		{ FILE *ap = fopen(SD_ROOT "qa_autopilot.txt", "rb"); g_qaAutopilot = ap != NULL; if (ap) fclose(ap); }
		if (t) fclose(t);
		if (g) fclose(g);
		if (benchmarkRace >= 0 && (automated || benchmarkFilePresent(SD_ROOT "diag_test.txt")))
			benchmarkError = "Chapter timing conflicts with another diagnostic request";
		if (!benchmarkError && benchmarkRace >= 0 && (!g_qaAutopilot || !hostTimingRequested))
			benchmarkError = "Chapter timing requires host_timing.txt and qa_autopilot.txt";
		MenusCatalogLoad catalog = {MENUS_CATALOG_ABSENT, NULL};
		if (!packRevRefused && !benchmarkError && !automated && !aptShouldClose()) {
			diagPhase("fe-loadpack");
			catalog = menus3dsLoadPack(&fePack, SD_ROOT);
			if (catalog.status == MENUS_CATALOG_UNUSABLE) {
				if (benchmarkRace >= 0) catalogError = catalog.error;
				else {
					snprintf(catalogLoadNotice, sizeof catalogLoadNotice,
					         "%s\nCatalog: " SD_ROOT "frontend.msrfe", catalog.error);
					catalogError = catalogLoadNotice;
				}
			} else if (catalog.status == MENUS_CATALOG_ABSENT) {
				if (benchmarkRace >= 0) catalogError = "frontend.msrfe is missing";
				else diagLog("FRONTEND catalog absent, using standalone mode");
			}
		}
		if (catalog.status == MENUS_CATALOG_LOADED && !aptShouldClose()) {
			SavesFs fs;
			savesFsPosix(&fs);
			diagPhase("fe-init");
			if (benchmarkRace < 0 && handheldLoad(&fs,SD_ROOT,handheldSession())) {
				const HandheldPrefs *pref=handheldSession();
				diagLog("3DS SETUP loaded screen=%u night=%u pad=%u pedals=%u",
				        pref->screenSet ? (pref->wide ? 800u : 400u) : 0u,pref->night,pref->pad,pref->pedals);
			}
			menus3dsInit(&feFlow, &fePack, SD_ROOT);
			feFlow.trialRequest=trialRequest;
			feFlow.packNotice = packRev.notice[0] ? packRev.notice : NULL;
			diagPhase("fe-store");
			loadVmsIcon();
			if (!fsessStoreInit(&feStore, &fs, SD_ROOT)) diagLog("PROFILE: save path too long");
			/* Car groups and the car -> CAR CHALLENGE race map come from the frontend pack (fsessStoreLoad -> admitCarCatalog).
			 * An older pack without car rows keeps the 4.7 feed: car_groups.txt, absent or inconsistent = no car unlocks. */
			static CarPack carPack;
			if (!fePack.carGroupCount || !fePack.carCount) {
				CarPackStatus carStatus = carPackLoad(&carPack, SD_ROOT);
				if (carStatus == CAR_PACK_OK && carPackMatchesPack(&carPack, &fePack)) {
					feStore.legacyGroups = carPack.groups;
					feStore.legacyGroupCount = carPack.groupCount;
					feStore.legacyCarChallengeRace = carPack.carChallengeRace;
					feStore.legacyCarCount = carPack.carCount;
					diagLog("CARS groups=%d cars=%d challenges=%d first_race=%d no_challenge=%d (car_groups.txt, pack has no car rows)",
					        carPack.groupCount, carPack.carCount, carPack.challengeCount, carPack.firstChallengeRace, carPack.notFound);
				} else diagLog("CARS car unlocks off: car_groups.txt %s", carStatus == CAR_PACK_ABSENT ? "absent" :
				               carStatus == CAR_PACK_BAD ? "unusable" : "does not match frontend.msrfe");
			}
			diagPhase("fe-load");
			SavesResult load = fsessStoreLoad(&feStore, &fePack);
			menusProfileBind(&feStore, &fePack);   /* T6: the original save select, details and file save pages */
			diagLog("PROFILE load=%s kudos=%.1f chapter=%ld table=%d races=%d active_catalog=%016llx", savesResultName(load),
			        savesKudos(&feStore.profile), (long)savesHighestChapter(&feStore.profile),
			        feStore.chaptersReady, feStore.chapters.raceCount,(unsigned long long)feStore.catalogId);
			if (feStore.asideSet || feStore.asideBack)
				diagLog("PROFILE aside: moved_to_old=%d reloaded_old=%d (0 = none)", feStore.asideSet, feStore.asideBack);
			if (benchmarkRace >= 0) {
				SavesRaceRecord loadedRecord;
				if (fsessRecord(&feStore, benchmarkRace, &loadedRecord)) {
					SavesRaceProgress progress=profileProgress(benchmarkRace);
					diagLog("BENCHMARK CHAPTER profile load=%s race=%d flags=0x%02x time_ms=%ld"
					        " timing_best_ms=%lu credit_known=%d credit_bits=%08lx catalog=%016llx",
					        savesResultName(load), benchmarkRace, (unsigned)loadedRecord.flags,
					        (long)loadedRecord.value4,(unsigned long)progress.bestLapMs,progress.scoreKnown,profileCreditBits(&progress),
					        (unsigned long long)feStore.settings.catalogId);
				}
			}
			if (load != SAVES_OK && load != SAVES_RECOVERED_TMP && load != SAVES_RECOVERED_BAK) audioSettingsNewProfile(&feStore.profile); else audioSettingsSeedAbsent(&feStore.profile);   /* A: before any camera or radio word is written */
			if (load == SAVES_NOT_FOUND && R_SUCCEEDED(cfguInit())) {
				/* Lane 5.6: a new profile takes the console language (text tables JA/EN/DE/FR/ES; IT/US -> EN). */
				u8 sysLang = 0;
				if (R_SUCCEEDED(CFGU_GetSystemLanguage(&sysLang)))
					feStore.settings.language = (uint8_t)msrLangTextTable(msrLangFrom3ds(sysLang));
				cfguExit();
				diagLog("PROFILE new: language=%u (3DS cfg %u)", feStore.settings.language, sysLang);
			}
			if (!catalogError) {
				diagPhase("fe-sync");
				fsessSyncFlow(&feStore, &feFlow);
#ifdef MSR_HW_BUILD
				feFlow.settingsSoundAvailable = true;
				feFlow.soundNotice = audioPlayerPreflightNotice();   /* no ndspInit yet: just check /3ds/dspfirm.cdc */
				if (feFlow.soundNotice) diagLog("AUDIO %s",feFlow.soundNotice);
#endif
				feAudioPrewarm(SD_ROOT);   /* T2: audio.cfg read and ndspInit once, here at boot, not in the first feAudioOpen (A-boot-prefetch.md) */
				menus3dsSetTouchUi(true);   /* use the normal frontend for interactive and Chapter runs */
				frontendActive = true;
			}
		}
	}
	if (!benchmarkError && benchmarkRace >= 0 && catalogError) benchmarkError = catalogError;
	int rc = 0;
	bool nextChapterStage = false;
	unsigned returnedChapterSession = 0;
	bool reloadChapterStage = false;
	CityDate sceneDate={0};
	char stageReturnNotice[128];
	const char *appletExitAt = NULL;
	if (aptShouldClose()) appletExitAt = "boot";
	else if (packRevRefused) {
		rc = 1;
		if (waitOnLoadError("pack-rev-prompt",packRev.refusal,"exit")) appletExitAt = "boot";
	} else if (benchmarkError) {
		chapterBenchmarkFailed(benchmarkRace, benchmarkError);
		rc = 1;
	} else if (catalogError) {
		rc = 1;
		if (waitOnLoadError("fe-error-prompt",catalogError,"exit")) appletExitAt = "boot";
	} else if (!frontendActive) {
		sceneDate=sceneSystemDate();
		qaCamposeSceneDate(&sceneDate);
		int end = raceSession(-1, hostTimingRequested, QA_REPLAY_DISABLED, (QaDisplay){0}, &sceneDate);
		if (end == SESSION_APPLET_EXIT) appletExitAt = "session";
		rc = end == SESSION_ERROR || end == SESSION_CLEANUP_ERROR ? 1 : 0;
	} else for (;;) {
		diagPhase("frontend");
		/* Frontend-owned audio: open before the menus run (stays open across Save), closed before a race session. */
		audioSettingsApply("frontend",&feStore.profile,fsessMenuSettings(&feStore));
		if (!nextChapterStage) feAudioOpen(SD_ROOT, benchmarkRace >= 0 || g_qaAutopilot, frontendSoundOn(), fsessMenuSettings(&feStore).musicVolume);
		feFlow.settings = fsessMenuSettings(&feStore);
		MenusAction a = nextChapterStage ? MENUS_ACT_START_RACE :
		    menus3dsRun(&feFlow, benchmarkRace, hostTimingRequested ? markChapterSelection : NULL,
		                saveFrontendMenu, returnedChapterSession);
		const bool retainSceneDate=reloadChapterStage;
		nextChapterStage = false;
		returnedChapterSession = 0;
		reloadChapterStage = false;
		diagBeginPhase("frontend-action");
		diagPollReports();
		if (aptShouldClose()) {
			appletExitAt = "frontend";
			break;
		}
		if (benchmarkRace >= 0 && (a != MENUS_ACT_START_RACE || feFlow.launch.source != MENUS_SRC_CHAPTER ||
		                           feFlow.launch.raceIndex != benchmarkRace)) {
			chapterBenchmarkFailed(benchmarkRace, feFlow.message ? feFlow.message : "menu did not launch the requested event");
			rc = 1;
			break;
		}
		if (a == MENUS_ACT_SAVE_GAME || a == MENUS_ACT_SAVE_SETTINGS || a == MENUS_ACT_DISCARD_CAR ||
		    a == MENUS_ACT_CHEAT_AUTO || a == MENUS_ACT_CHALL_SKIP) {
			printf("\x1b[30;1H%-39.39s", a == MENUS_ACT_SAVE_SETTINGS ? "Saving settings..." :
			       a == MENUS_ACT_DISCARD_CAR ? "Discarding car..." :
			       a == MENUS_ACT_CHEAT_AUTO ? "Updating unlocks..." :
			       a == MENUS_ACT_CHALL_SKIP ? "Awarding car..." : "Writing Save Game ...");
			fflush(stdout);
			saveFrontendMenu(a);
			continue;
		}
		fsessPullFlow(&feStore, &feFlow);
		if (a != MENUS_ACT_START_RACE && a != MENUS_ACT_START_DEMO) break;  /* EXIT_APP or the applet is closing */
		const bool launchingDemo = (a == MENUS_ACT_START_DEMO);
		if (launchingDemo) feFlow.state = MENUS_RACE;
		if (!menusVehiclePath(&feFlow,SD_ROOT,feFlow.launch.packDir,"",g_assetRoot,sizeof g_assetRoot)) {
			const char *reason = "circuit pack path is too long";
			snprintf(g_assetRoot, sizeof g_assetRoot, "%s", SD_ROOT);
			if (benchmarkRace >= 0) {
				chapterBenchmarkFailed(benchmarkRace, reason);
				rc = 1;
				break;
			}
			fsessSyncFlow(&feStore, &feFlow);
			menusFlowLoadFailed(&feFlow, reason);
			continue;
		}
		if (benchmarkRace >= 0 && feFlow.launch.circuitCount != 1) {
			chapterBenchmarkFailed(benchmarkRace, "benchmark requires a single circuit");
			rc = 1;
			break;
		}
		if (benchmarkRace >= 0 && (benchmarkFilePresent(baseAsset("render_test.txt")) || benchmarkFilePresent(baseAsset("gpu_probe.txt"))
		                           || benchmarkFilePresent(baseAsset("diag_test.txt")))) {
			chapterBenchmarkFailed(benchmarkRace, "selected circuit has a conflicting diagnostic request");
			rc = 1;
			break;
		}
		diagLog("FRONTEND launch race=%d mode=%d circuit=%s laps=%d target_ms=%ld hotlap_target_ms=%ld timed_limit_ms=%ld root=%s",
		        feFlow.launch.raceIndex, feFlow.launch.mode, feFlow.launch.circuit, feFlow.launch.laps,
		        (long)feFlow.launch.targetMs, (long)feFlow.launch.hotlapTargetMs, (long)feFlow.launch.timedRunLimitMs, g_assetRoot);
		if (!feAudioHandoff()) {   /* one NDSP owner at a time: the race session opens its own, on the same ndspInit */
			static const char message[]="MSR frontend audio: music reader did not stop";
			svcOutputDebugString(message,sizeof message-1);
		}
		consoleClear();
		if (!retainSceneDate) sceneDate=sceneSystemDate();
		int end = raceSession(benchmarkRace, hostTimingRequested, qaReplayProfile, qaDisplay, &sceneDate);
		soakRunRaceEnd(end);
		snprintf(g_assetRoot, sizeof g_assetRoot, "%s", SD_ROOT);
		if (launchingDemo) {
			feFlow.launch.demoMode = false;
			feFlow.launch.watchDemo = false;
			feFlow.state = feFlow.attractReturn;
			feFlow.frames = feFlow.idleFrames = 0;
			if (end == SESSION_APPLET_EXIT) { appletExitAt = "session"; break; }
			continue;
		}
		if (end == SESSION_APPLET_EXIT) {
			appletExitAt = "session";
			break;
		}
		if (benchmarkRace >= 0) {
			if (end == SESSION_TICKS || end == SESSION_CHAPTER_COMPLETE) {
				diagBeginPhase("benchmark-completion-log");
				diagLog("BENCHMARK %s completed race=%d",end == SESSION_TICKS ? "TICKS" : "CHAPTER",benchmarkRace);
				diagFlush();
			} else {
				fsessSyncFlow(&feStore, &feFlow);
				chapterBenchmarkFailed(benchmarkRace, sessionError ? sessionError : "incomplete session");
				rc = 1;
			}
			break;
		}
		if (end == SESSION_CLEANUP_ERROR) {
			diagLog("SESSION EXIT: %s",sessionError);
			rc = 1;
			break;
		}
		if (end == SESSION_RELOAD_STAGE) {
			nextChapterStage = true;
			reloadChapterStage = true;
			continue;
		}
		if (end == SESSION_NEXT_STAGE) {
			const char *why = menusFlowAdvanceTimedRun(&feFlow);
			if (!why) nextChapterStage = true;
			else {
				menus3dsInvalidateDisplayProbes();
				fsessSyncFlow(&feStore, &feFlow);
				snprintf(stageReturnNotice, sizeof stageReturnNotice, "After circuit %u of %u: %s",
				         (unsigned)feFlow.launch.circuitIndex + 1, (unsigned)feFlow.launch.circuitCount, why);
				menusFlowLoadFailed(&feFlow, stageReturnNotice);
			}
			continue;
		}
		if (end == SESSION_EXIT) break;
		cheatsResetAfterRace(&raceCheats);
		menusCheatsResetAfterRace(&feFlow);
		camRaceSetProjYScale(CAM_PIXEL_ASPECT);
		camRaceSetExtraView(false);
		if (end == SESSION_FRONTEND && feFlow.launch.source == MENUS_SRC_CHAPTER &&
		    feFlow.prev == MENUS_RESULTS && feFlow.state == MENUS_EVENTS &&
		    feFlow.result.finished && !feFlow.result.abandoned && !feFlow.result.stageComplete)
			returnedChapterSession = residencyClock.session;
		if (end == SESSION_ERROR || end == SESSION_LOAD_CANCELLED) {
			/* A live load error may contradict the cached pack status. */
			if (end == SESSION_ERROR) menus3dsInvalidateDisplayProbes();
			/* Discard provisional attempt flags before redrawing the selection. */
			fsessSyncFlow(&feStore, &feFlow);
			const char *notice = end == SESSION_LOAD_CANCELLED ? "Loading cancelled" : sessionError;
			if (feFlow.launch.circuitIndex > 0 && end == SESSION_LOAD_CANCELLED) {
				snprintf(stageReturnNotice, sizeof stageReturnNotice,
				         "%s cancelled. Retry starts at circuit 1.", feFlow.launch.circuit);
				notice = stageReturnNotice;
			} else if (feFlow.launch.circuitIndex > 0 && notice) {
				snprintf(stageReturnNotice, sizeof stageReturnNotice, "%s: %s",
				         feFlow.launch.circuit, notice);
				notice = stageReturnNotice;
			}
			menusFlowLoadFailed(&feFlow, notice);
			if (end == SESSION_LOAD_CANCELLED) menus3dsAwaitBackRelease();
		}
	}
	feAudioClose();
	if (frontendActive) {
		fsessPullFlow(&feStore, &feFlow);
		if (feStore.dirty) {
			diagBeginPhase("exit-save-write");
			SavesResult r = fsessSaveIfDirty(&feStore);
			diagBeginPhase("exit-save-finish");
			diagPollReports();
			diagLog("PROFILE save (exit)=%s", savesResultName(r));
		}
	}
	menusPackFree(&fePack);
	idleShaderRelease();
	if (appletExitAt) {
		diagLog("APPLET EXIT phase=%s", appletExitAt);
		if (benchmarkRace >= 0) {
			chapterBenchmarkFailed(benchmarkRace, "applet-exit");
			rc = 1;
		}
	}
	lifecycleUninstall3ds();
	DiagShutdownResult shutdown=diagShutdown(rc == 0 || appletExitAt != NULL || catalogError != NULL);
	if (shutdown==DIAG_SHUTDOWN_WORKER_BUSY) return 1;
#ifdef MSR_ROMFS
	vfs_reset();
	if (R_SUCCEEDED(imageMount)) romfsExit();
#endif
	gfxExit();
	return shutdown==DIAG_SHUTDOWN_OK ? rc : 1;
}
