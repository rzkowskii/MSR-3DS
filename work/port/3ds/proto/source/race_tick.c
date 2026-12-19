#include "main_state.h"

/* Last step of a submitted frame: the frame-rate count and the console HUD on the bottom screen. */
void raceHudRefresh(RaceCtx *c,float *fps,bool inspectCity,bool drawScene)
{
	c->frames++;
	if (c->fpsTime >= 1.0f) {
		*fps = c->frames / c->fpsTime;
		c->frames = 0;
		c->fpsTime = 0.0f;
	}
	if (c->hudTime >= 0.13f) {
		drawHud(c->race, *fps, c->assets, c->assetsReady, c->cityReady, inspectCity,
		        c->load->playerEnabled && simActive);
		c->hudTime = 0.0f;
		if (c->overlay && !g_dashPage) printf("\x1b[28;1H%-39.39s\x1b[29;1H%-39.39s","frame ms/in/sim/draw/gpu/linear:",diagOverlay());
		if (!g_dashPage) {
			const char *footer=g_dashUi ? DASH_DEBUG_ROW_TEXT : "msr3ds " MSR_BUILD_ID;
			if (!drawScene) footer="QA: VEHICLE VIEW";
			printf("\x1b[30;1H%-39.39s",footer);
		}
	}
}

/* Reads the pad and the touch screen. Returns true when the host harness forces a restart on this frame. */
bool raceReadInput(RaceInput *input,int benchmarkRace,unsigned frameNo,bool labRun,bool *labAbort)
{
	hidScanInput();
	circlePosition c;
	hidCircleRead(&c);
	input->held = hidKeysHeld();
	input->pressed = hidKeysDown();
	if (benchmarkRace >= 0) {
		input->held = input->pressed = 0;
		c.dx = c.dy = 0;
	}
	*labAbort=labRun && (input->pressed & KEY_START);
	if (labRun) {input->held = input->pressed = 0;c.dx = c.dy = 0;}   /* the lab ignores the pad; START (read above) aborts */
	const circlePosition look=camCstick(benchmarkRace<0 && !labRun);
	g_ctlCfg.sampleVblanks=renderFrameInputVblanks();
	controlsUpdate(&input->ctl,&g_ctlState,&g_ctlCfg,input->held,input->pressed,c.dx,c.dy,look.dx,look.dy);
	bool restart=false;
	{   /* Host harness hook, inert on the console (no environment): one restart at frame N, so a host run can prove the 4.4 reset. */
		static long forceFrame=-2;
		if (forceFrame==-2) {const char *e=getenv("MSR_HOST_FORCE_RESTART");forceFrame=e ? atol(e) : -1;}
		if (forceFrame>=0 && (long)frameNo==forceFrame) restart=true;
	}
	input->touchX=input->touchY=-1;
	if (g_dashUi && (input->pressed & KEY_TOUCH)) {touchPosition tp;hidTouchRead(&tp);input->touchX=tp.px;input->touchY=tp.py;}
	return restart;
}

/* Bottom screen while the dashboard is open: page keys, the debug console's touch row and the race buttons. */
void raceDashboardInput(RaceCtx *c,RaceInput *input,bool *doRestart,bool *inspectCity,bool *inspectRoute,
                               const char **reportReason)
{
	if (g_dashUi && (input->ctl.pageToggle || input->ctl.debugToggle)) {
		g_dashPage=input->ctl.debugToggle ? false : !g_dashPage;
		menus3dsSetConsole(!g_dashPage);
		consoleClear();
		c->hudTime=1.0f;
	}
	if (g_dashUi && input->touchX>=0 && !g_dashPage) {
		/* debug console touch row (row 30) */
		DashDebugButton db=dashDebugHit(input->touchX,input->touchY);
		if (db==DASH_DBG_CITY) *inspectCity=c->cityReady && !*inspectCity;
		else if (db==DASH_DBG_ROUTE) {*inspectRoute=selectedRoute.count && !*inspectRoute;if (*inspectRoute) *inspectCity=true;}
		else if (db==DASH_DBG_REPORT) *reportReason="manual (touch)";
		else if (db==DASH_DBG_DASH) {g_dashPage=true;menus3dsSetConsole(false);}
		input->touchX=-1;
	}
	bool menuUp=frontendActive && feFlow.state != MENUS_RACE;
	if (!menuUp || !g_dashPage) dashMenuInvalidate(&g_raceMenuLayout);
	if (g_dashUi && input->touchX>=0 && g_dashPage && !menuUp) {
		switch (dashHitButton(input->touchX,input->touchY)) {
		case DASH_BTN_PAUSE: if (frontendActive) {menusFlowPause(&feFlow);menuUp=true;} break;
		case DASH_BTN_RESTART: *doRestart=true; break;
		case DASH_BTN_CAMERA: input->ctl.camera=true; break;
		case DASH_BTN_GEARBOX:
			if (simActive && c->load->playerEnabled) {
				g_ctlCfg.manual=!g_ctlCfg.manual;
				vehicleSimSetAutomatic(&vehicleSim,!g_ctlCfg.manual);
				feStore.settings.transmission=g_ctlCfg.manual?1:0;
				feStore.dirty=true;
				input->ctl.gearUp=input->ctl.gearDown=false;
			}
			break;
		case DASH_BTN_SOUND:
			if (!dashboardSoundAvailable() || audioPlayerNotice()) break;
			g_soundOn=!g_soundOn;
			audioPlayerSetMuted(!g_soundOn || g_qaAutopilot);   /* QA autopilot stays muted; locks still apply: compiled (non-HW builds) and test-run */
			if (frontendActive) {
				feStore.settings.reserved[CTL_SETTINGS_SOUND_BYTE]=ctlSoundToByte(feStore.settings.reserved[CTL_SETTINGS_SOUND_BYTE],g_soundOn);
				feStore.dirty=true;
			}
			diagLog("UX1 sound toggle=%d %s",g_soundOn,audioPlayerStatus());
			break;
		case DASH_BTN_NONE:
			if (!frontendActive || feStore.settings.inGameMap) dash3dsMapTap(input->touchX,input->touchY);
			break;
		case DASH_BTN_LIVE:
			if (c->livePanel && dashMarkHit(input->touchX,input->touchY) && diagRaceRecording()) {
				*reportReason="manual (live)";
				c->markUntil=svcGetSystemTick()+SYSCLOCK_ARM11*2ull;
				break;
			}
			c->livePanel=!c->livePanel;
			diagLog("DASH LIVE enabled=%d",c->livePanel);
			break;
		case DASH_BTN_NIGHT:
			if (c->nightLift) {
				*c->nightLift=(*c->nightLift+1u)%3u;
				diagLog("RENDER NIGHT level=%u touch=1",*c->nightLift);
			}
			break;
		case DASH_BTN_DEBUG: g_dashPage=false;menus3dsSetConsole(true);consoleClear();c->hudTime=1.0f; break;
		default: break;
		}
		input->touchX=-1;
	}
}

/* Once per rendered frame, after the simulation ticks: engine, tyres and contacts, weather, the menu hold and the radio.
 * player is NULL without the native simulation. */
void raceAudioFrame(RaceCtx *c,const VehicleSimState *player,bool raceMenuFrame,unsigned frameNo)
{
	if (!player) audioPlayerEngineUpdateState(800.0f,0.0f,0,48.0f,0);   /* no simulation (a still view): idle; else the engine steps per simulation step above */
	audioPlayerEngineFrameEnd();   /* the pop's half-speed dip lasts to the last rate write of the frame (A2) */
	if (raceMenuFrame || !simActive || (eventRequested && (!eventReady || !eventCanDrive(&cityEvent)))) {
		audioPlayerTyreStop();
		audioPlayerContactStop();
	}
	/* Weather follows the race scene, including the countdown. */
	if (raceMenuFrame || !simActive) {
		audioPlayerRainStop();
		audioPlayerReceptionStop();
		if (c->reception) audioReceptionReset(c->reception,musicLevelIndex(c->radio->level));
	}
	{   /* Pause, Results and Quit menus: engine and beds silent; Resume restores them. Music level: race_radio.c */
		static bool lastRaceHold;
		if (raceMenuFrame!=lastRaceHold) {
			lastRaceHold=raceMenuFrame;
			diagLog("AUDIO race hold=%d state=%d music=%s",raceMenuFrame?1:0,(int)feFlow.state,c->radio->started?"radio":"stream");
		}
		audioPlayerRaceHold(raceMenuFrame,0);
	}
	raceRadioUpdate(c->radio,raceRadioMenuMutes(raceMenuFrame,&feFlow));
	if (frameNo && !(frameNo%1800)) audioPlayerLog(audioDiagLine);
}

/* Opponent positions before a simulation step. True when this step must test them against the gates. */
static bool raceTickOpponentGatePoints(GatePoint opponentPrevious[RACE_CARS_MAX])
{
	const bool trackOpponentGates=eventReady && opponentsActive && opponentGatesMapped &&
	    simActive && (eventCanDrive(&cityEvent) || aiRaceHolding(&raceCars) ||
	    ((cityEvs.quickGrid || eventVersus()) && cityEvent.phase==EVENT_COUNTDOWN && evsCarReleased(&cityEvs,&cityEvent,1)));
	if (trackOpponentGates) {
		for (int i=1;i<raceCars.count;i++) {
			if (!raceCars.car[i].live) continue;
			float position[3];
			vehicleSimGetPosition(raceCars.car[i].sim,position);
			opponentPrevious[i]=(GatePoint){position[0],position[1],position[2]};
		}
	}
	return trackOpponentGates;
}

/* Opponent wheel travel, the AI's race order and the periodic OPPONENTS line, after a step that succeeded. */
static void raceTickOpponentOrder(void)
{
	for (int i=1;opponentsActive && i<raceCars.count;i++) {
		const uint8_t *o=raceCars.car[i].sim->car;float d[3],r[3];
		memcpy(d,o+0x40,sizeof d);memcpy(r,o+0x20,sizeof r);
		opponentTravel[i]-=d[0]*r[0]+d[2]*r[2];   /* travel = displacement along -row2 */
	}
	if (opponentsActive && raceCars.count<=RACE_CARS_MAX) {
		const int n=raceCars.count;
		for (int i=0;i<n;i++) rankProgress[i]=aiRaceProgress(&raceCars,i);
		if (cityEvent.clock>=opponentStateNextMs) {
			logOpponentState();
			opponentStateNextMs=cityEvent.clock+5000;
		}
		kudosDriverRecords=aiRaceDrivers(&raceCars);kudosDriverCount=n;
		const int pos=kudosRacePosition(kudosDriverRecords,0,kudosDriverCount);
		if (pos!=rankPlayerLast) {
			diagLog("RACEORDER player position=%d of %d progress_m=%.1f",pos+1,n,(double)rankProgress[0]);
			rankPlayerLast=pos;
		}
	} else {kudosDriverRecords=NULL;kudosDriverCount=1;}
}

/* The AI's progress records for CHALLENGE OVERTAKE and LAP (event_session.h). */
static EvsProgress eventProgress(void)
{
	EvsProgress p={0};
	AiBrain *brain=opponentsActive && eventSetup.mode==EVENT_CHALLENGE ? aiRaceBrain(&raceCars) : NULL;
	if (!brain || raceCars.count>CHALLENGE_CARS) return p;
	p.cars=raceCars.count;
	p.trackLength=aiRaceLapLength(&raceCars);
	for (int i=0;i<p.cars;i++) p.record[i]=aiBrainBlock(brain,i);
	return p;
}

/* Rules, timing and Kudos for one update of an event race: gates, countdown cue, end conditions, scoring, lap fields. */
void raceTickRules(RaceCtx *c,RaceStep *s)
{
	GatePoint current={c->race->x,c->race->y,c->race->z};
	const EventPhase phaseBefore=cityEvent.phase;
	if (c->ordinaryChapter && phaseBefore==EVENT_APPROACH && cityEvent.clock==0) {
		const VehicleSimPad pad=vehicleSim.appliedPad;
		diagLog("FRONTEND drive enabled race=%d session=%u attempt=%u frame=%u"
		        " held_ticks=%u tick_hz=%.3f steer=%u throttle=%u brake=%u",
		        c->raceIndex,residencyClock.session,*c->attempt,*c->frameNo,
		        cityEvent.phaseTicks,eventConfig.refresh/(double)eventConfig.blanks,
		        (unsigned)pad.steer,(unsigned)pad.throttle,(unsigned)pad.brake);
	}
	/* Grid contacts have no reviewed native category yet. Clean
	 * movement has no contact timer/progress dependency. */
	eventKudosBefore(&cityKudos,&cityEvent,false,true,true,s->simFlags,s->simClass,kudosRacePosition(kudosDriverRecords,0,kudosDriverCount));
	unsigned gate=cityEvent.nextGate;
	const int32_t previousClock=cityEvent.clock;
	const unsigned lapsDoneBefore=cityEvent.completed;
	const bool startCueWindow=c->countdownBank>=0 &&
	    (cityEvent.phase==EVENT_COUNTDOWN || cityEvent.phase==EVENT_APPROACH);
	bool crossed=eventKindDriveStep(&cityKind,&cityEvent,&s->previous,&current);
	const EvsProgress progress=eventProgress();
	const int32_t lapsBefore=cityEvs.rules.cars[0].lapsDone;
	evsDriveTick(&cityEvs,&cityEvent,crossed,vehicleSim.car,(int16_t)cityKudos.contact.penaltyB,&progress);
	hudRaceOdometerTick(vehicleSim.car);   /* X3: V8 odometer 0x8c0c8b80 */
	{   /* the original's live challenge line (0x8c05346e); logged on change for the host checks; counters: E27 */
		static char lastLive[48];
		char live[48]="";
		evsChallengeLive(&cityEvs,live,sizeof live);
		if (strcmp(live,lastLive)) {
			snprintf(lastLive,sizeof lastLive,"%s",live);
			if (*live) diagLog("CHALLENGE live text=\"%s\" race=%d",live,c->raceIndex);
		}
		static int32_t lastCur=-1,lastTar=-1; static int lastKind=-1,lastVis=-1;
		EvsChallengeCounter cc;   /* E27: the numbers of the same panel, as T6's HUD reads them */
		if (evsChallengeCounter(&cityEvs,&cc) && (cc.kind!=lastKind || cc.current!=lastCur || cc.target!=lastTar || cc.visible!=lastVis)) {
			lastKind=cc.kind; lastCur=cc.current; lastTar=cc.target; lastVis=cc.visible;
			diagLog("CHALLENGE counter kind=%d current=%d target=%d remaining=%d visible=%d race=%d",(int)cc.kind,(int)cc.current,(int)cc.target,(int)cc.remaining,cc.visible?1:0,c->raceIndex);
		}
	}
	evdTick(&cityDistance,vehicleSim.car);   /* E26: 0x8c0c8b80 */
	if (cityEvent.completed>lapsDoneBefore) evdLap(&cityDistance);
	if (progress.cars && !eventConfig.laps && cityEvs.rules.cars[0].lapsDone>lapsBefore) aiRaceCarLapped(&raceCars,0);
	if (c->ordinaryChapter && crossed && phaseBefore==EVENT_APPROACH && cityEvent.phase==EVENT_RACING) {
		diagLog("FRONTEND start line race=%d session=%u attempt=%u frame=%u gate=%u"
		        " crossing_ms=%ld laps=%u native=1",
		        c->raceIndex,residencyClock.session,*c->attempt,*c->frameNo,gate,
		        (long)cityEvent.crossingMs,cityEvent.completed);
	}
	if (cityEvent.phase==EVENT_RACING && (s->previous.x!=current.x || s->previous.z!=current.z))
		wrongWayTick(s->previous.x,s->previous.z,current.x,current.z,c->race->yaw);
	if (startCueWindow) {
		const uint32_t cue=eventStartHud(&cityEvent).sound;
		if (cue) {
			const unsigned program=(cue>>8)&0xffu; /* retail slot-1 key */
			const int voice=audioPlayerPlaySfx(c->countdownBank,program,1.0f,220.0f/255.0f,0.0f,0);
			diagLog("AUDIO countdown program=%u voice=%d",program,voice);
		}
	}
	const bool playerFinished=crossed && cityEvent.phase==EVENT_RESULTS;
	if (s->trackOpponentGates && (cityEvent.clock!=previousClock || cityEvent.phase==EVENT_COUNTDOWN ||
	    aiRaceHolding(&raceCars)))
		stepOpponentGates(s->opponentPrevious,*c->attempt);
	if (c->qaReplay && crossed) {
		diagLog("QA REPLAY gate attempt=%u crossing=%u gate=%u crossing_ms=%ld phase=%u laps=%u"
		        " drive_ticks=%u contact_ticks=%u ground_lost_ticks=%u",*c->attempt,cityEvent.crossings,gate,
		        (long)cityEvent.crossingMs,(unsigned)cityEvent.phase,cityEvent.completed,*c->qaReplayTicks,
		        *c->qaReplayContactTicks,*c->qaReplayGroundLostTicks);
		logQaReplaySector(c->qaSector,*c->attempt,cityEvent.crossings,c->race->speed);
		*c->qaSector=(QaReplaySector){0};
	}
	/* Kind end conditions (TIMED RUN limit) before Kudos sees the phase. */
	const bool enteredResults=eventKindStep(&cityKind,&cityEvent,&eventConfig);
	if (playerFinished || enteredResults) aiRacePlayerEnd(&raceCars,playerFinished);
	if (enteredResults) logOpponentProgress(*c->attempt,c->raceIndex,playerFinished);
	if (enteredResults && aiRaceDrivers(&raceCars)) {
		char places[64]="";
		for (int i=0,used=0;i<raceCars.count && used<(int)sizeof places-8;i++)
			used+=snprintf(places+used,sizeof places-(size_t)used,"%s%d",i?",":"",aiRacePlace(&raceCars,i));
		diagLog("OPPONENTS places (car 0 = player)=%s player_finished=%u",places,(unsigned)playerFinished);
	}
	if (enteredResults && c->renderLog)
		fprintf(c->renderLog,"# event_kind mode=%u timed_out=%u elapsed_ms=%ld time_left_ms=%ld value_ms=%ld\n",
		    eventSetup.mode,cityKind.timedOut,(long)cityKind.elapsedMs,(long)cityKind.timeLeftMs,(long)cityKind.valueMs);
	if (*c->timingWindow==TIMING_ACTIVE && cityEvent.phase==EVENT_RESULTS) {
		diagRaceWindow("race-finish",residencyClock.session,*c->attempt,c->raceIndex,*c->frameNo,
		               cityKind.timedOut?"time-limit":"results");
		*c->timingWindow=TIMING_CLOSED;
		*c->timingFinished=true;
	}
	KudosVector basis={-pmSinf(c->race->yaw),0,-pmCosf(c->race->yaw)};
	KudosVector velocity={current.x-s->previous.x,current.y-s->previous.y,current.z-s->previous.z};
	kudosMotionFromCar(vehicleSim.car,&basis,&velocity);
	const KudosContext *context=kudosReady && !evsOwnsResult(&cityEvs) ? &cityKudosContext : NULL;
	bool resultReady;
	if (eventSetup.mode==EVENT_TIMED_RUN) {
		EventRulesRecord record={0};
		bool haveRecord=eventKindRecord(&cityKind,&cityEvent,&eventConfig,&record);
		resultReady=eventKudosAfterTimedRun(&cityKudos,&cityEvent,context,
		                                  haveRecord ? &record : NULL,
		                                  c->timedEvent ? c->timedEvent->circuitLaps : NULL,
		                                  c->timedEvent ? (unsigned)c->timedEvent->circuitCount : 0,
		                                  basis,velocity,true);
	} else {
		resultReady=eventKudosAfterHotlap(&cityKudos,&cityEvent,context,cityKind.valueMs,
		                                 eventKindTargetMs(&cityKind,&eventConfig),basis,velocity,true);
	}
	if (resultReady) {
		if (c->renderLog) {
			fprintf(c->renderLog,"# event_kudos_ready=%u scored=%u flags=%u tenths=%"PRId32" outcome=%u\n",
			    kudosReady,cityKudos.scored,cityKudos.record.flags,cityKudos.score.tenths,cityKudos.score.outcome);
			fprintf(c->renderLog,"# event_counters_known=%u style=%d chains=%d penalty_a=%d penalty_b=%d clock_frames=%.0f clock_seconds=%.9g\n",
			    cityKudos.inputsKnown,cityKudos.style.points,cityKudos.style.chains,cityKudos.contact.penaltyA,
			    cityKudos.contact.penaltyB,cityKudos.clock.frames,cityKudos.clock.seconds);
		}
	}
	if (c->qaReplay && cityEvent.completed>c->race->laps)
		diagLog("QA REPLAY lap attempt=%u lap=%u time_ms=%ld best_ms=%ld drive_ticks=%u",
		        *c->attempt,cityEvent.completed,(long)cityEvent.lastMs,(long)cityEvent.bestMs,*c->qaReplayTicks);
	c->race->laps=cityEvent.completed;
	c->race->timing=cityEvent.phase==EVENT_RACING;
	c->race->elapsed=c->race->timing ? (cityEvent.clock-cityEvent.startMs)/1000.0f : 0;
	c->race->lastLap=cityEvent.lastMs/1000.0f;
	c->race->bestLap=cityEvent.bestMs==EVENT_NO_TIME ? 0 : cityEvent.bestMs/1000.0f;
	if (crossed && c->renderLog) {
		fprintf(c->renderLog,"# event_crossing=%u ms=%"PRId32" laps=%u next=%u phase=%u best=%"PRId32"\n",
		        cityEvent.crossings,cityEvent.crossingMs,cityEvent.completed,cityEvent.nextGate,cityEvent.phase,cityEvent.bestMs);
	}
}

/* Tick capture (host chapter runs only), before an update: checks the dispatch count and plays the planned pad.
 * False ends the session. */
static bool raceTickCaptureInput(RaceCtx *c,RaceStep *s,float *steer,float *pedal)
{
	s->dispatchBefore=residencyClock.physicsCount;
	if (s->dispatchBefore!=c->capture->used || c->capture->used>=c->capture->count) {
		diagLog("TICK CAPTURE dispatch gap before tick=%u count=%u physics=%llu",
		        c->capture->used,c->capture->count,s->dispatchBefore);
		c->capture->status=TICK_CAPTURE_DISPATCH_GAP;
		return false;
	}
	if (!c->capture->started) {
		vehicleSimGetState(&vehicleSim,&s->st);
		TickCaptureState initial=captureRaceState(&s->st);
		if (!tickCaptureBegin(c->capture,&initial)) {
			c->capture->status=TICK_CAPTURE_BAD_STATE;
			return false;
		}
	}
	VehicleSimInput planned=vehicleSimInputForPad(c->capture->schedule[c->capture->used]);
	*steer=planned.steer;
	*pedal=planned.pedal;
	return true;
}

/* Tick capture, after an update of an event race: records the observed state. False ends the session. */
bool raceTickCaptureAppend(RaceCtx *c,RaceStep *s)
{
	const unsigned long long dispatchAfter=residencyClock.physicsCount;
	if (dispatchAfter!=s->dispatchBefore+1) {
		diagLog("TICK CAPTURE dispatch gap after tick=%u before=%llu after=%llu",
		        c->capture->used,s->dispatchBefore,dispatchAfter);
		c->capture->status=TICK_CAPTURE_DISPATCH_GAP;
		return false;
	}
	TickCaptureState observed=captureRaceState(&s->st);
	if (!tickCaptureAppend(c->capture,vehicleSim.appliedPad,(uint32_t)s->dispatchBefore,
	                       (uint32_t)dispatchAfter,&observed)) {
		c->capture->status=TICK_CAPTURE_BAD_STATE;
		return false;
	}
	if (cityEvent.phase==EVENT_RESULTS && c->capture->used<c->capture->count) {
		c->capture->status=TICK_CAPTURE_EARLY_RESULTS;
		return false;
	}
	return true;
}

/* Contact, tyre, rain and city sounds for one simulation step. Runs before the camera step, so it hears from the
 * previous camera position. */
static void raceTickSounds(RaceCtx *c,const RaceStep *s,float tickStep)
{
	float preContact[3],contactNormal[3];
	memcpy(preContact,vehicleSim.car+0x3a0,sizeof preContact);
	memcpy(contactNormal,vehicleSim.car+0x354,sizeof contactNormal);
	audioPlayerContactTick(s->simFlags,preContact[0],preContact[2],contactNormal[0],contactNormal[2]);
	{ float wheel[4]; for (unsigned i=0; i<4; i++) memcpy(&wheel[i],vehicleSim.car+0x5c+0x6c*i+8,sizeof wheel[i]); audioPlayerWheelImpactTick(wheel,eventSetup.rain,c->rainBank); }
	float skid[4], velocity[3];
	int16_t surfaces[4];
	for (unsigned i=0; i<4; i++) {
		memcpy(&skid[i],vehicleSim.car+0xac+0x6c*i,sizeof skid[i]);
		memcpy(&surfaces[i],vehicleSim.car+0xb8+0x6c*i,sizeof surfaces[i]);
	}
	memcpy(velocity,vehicleSim.car+0x40,sizeof velocity);
	audioPlayerTyreTick(skid[0]+skid[1]+skid[2]+skid[3],
	                    hypotf(velocity[0],velocity[2]),surfaces);
	if (c->rainBank>=0 && retailCamReady) {
		float carPos[3];
		memcpy(carPos,vehicleSim.car+0x30,sizeof carPos);
		const float *eye=&retailCamObjs[0].m[12];
		float dx=eye[0]-carPos[0], dy=eye[1]-carPos[1], dz=eye[2]-carPos[2];
		audioPlayerRainTick(c->rainBank,eventSetup.rain,dy*dy+dx*dx+dz*dz);
	}
	if (c->cityAudioNight>=0 && retailCamReady && readCityAudioDate(c->cityAudioDate)) {
		c->cityAudioWarmup+=tickStep;
		const float *eye=&retailCamObjs[0].m[12];
		audioPlayerCitySetAxes(&retailCamObjs[0].m[0],&retailCamObjs[0].m[8]);
		audioPlayerCityTick((unsigned)c->cityAudioNight,eventReady?eventSetup.rain:0,0,
		                    eye,AUDIO_CITY_NEAR_DISTANCE,c->cityAudioWarmup>=5.0f,
		                    (unsigned)citytimeAudioClockSeconds(c->cityAudioDate,c->cityAudioGmt));
	}
	if (c->reverb && c->reverb->polyCount>0u && c->reception) {
		float carMat[16];
		memcpy(carMat,vehicleSim.car,sizeof carMat);
		uint8_t inTunnel=0, edge=0;
		audioReverbDetect(c->reverb,carMat,hypotf(velocity[0],velocity[2]),c->reception->inTunnel,&inTunnel,&edge);
		AudioReceptionStep rstep;
		audioReceptionStep(c->reception,inTunnel,edge,c->radio->started && !c->radio->cdMode,musicLevelIndex(c->radio->level),&rstep);
		audioPlayerReceptionTick(rstep.startVoices,rstep.stopVoices,rstep.noiseByte);
		if (rstep.radioMaster>=0) raceRadioSetReception(c->radio,rstep.radioMaster);
	}
}

/* The camera step that belongs to one simulation step. */
void raceTickCamera(void)
{
	retailCamTick(!demoActive && eventReady && cityEvent.phase==EVENT_RESULTS);   /* retail: one camera step per 30 Hz render */
}

/* The six-layer engine mixer for one simulation step; runs after the camera step. */
static void raceTickEngineSound(RaceCtx *c,const RaceStep *s)
{
	if (audioPlayerEngineLayerStatus()>0) {   /* six-layer engine (engine_layers.msel): one mixer step per simulation step */
		AudioEngineInput engineIn;
		audioEngineInputFromCar(s->st.engineRpm,s->st.throttle,s->st.maxRevs,s->st.soundPitch,&engineIn);
		float distanceSq=48.0f;   /* the mixer's distance cap; both native fallback chase positions exceed it */
		if (retailCamReady && !*c->highCamera) {
			float carPos[3];
			memcpy(carPos,vehicleSim.car+0x30,sizeof carPos);
			const float *eye=&retailCamObjs[0].m[12];
			const float dx=eye[0]-carPos[0],dy=eye[1]-carPos[1],dz=eye[2]-carPos[2];
			distanceSq=dx*dx+dy*dy+dz*dz;
		}
		audioPlayerEngineCar(vehicleSim.car,(const uint8_t *)vehicleParams.def);   /* speed, driver, Turbo for the extra voices */
		audioPlayerEngineUpdateState(engineIn.rpm,engineIn.throttle,s->st.gear,distanceSq,engineIn.pitchTrimQ8);
	}
}

/* The opponents' engine voices for one simulation step (D17, qa/evidence/A2-opp-engine.md): the computer driven cars as the
 * sound sees them, heard from the camera that the city sounds use. */
static void raceTickOpponentSound(void)
{
	AudioOppCar cars[AUDIO_OPP_CARS_MAX];
	int n=0;
	for (int i=1;opponentsActive && i<raceCars.count && n<AUDIO_OPP_CARS_MAX;i++) {
		VehicleSimState st;
		if (!raceCars.car[i].live || raceCars.car[i].source!=RACE_INPUT_AI) continue;
		vehicleSimGetState(raceCars.car[i].sim,&st);
		AudioOppCar *oc=&cars[n++];
		*oc=(AudioOppCar){i,st.engineRpm,st.throttle,{st.x,st.y,st.z},{0},st.contactFlags,{0}};
		for (unsigned w=0; w<4; w++) memcpy(&oc->slip[w],raceCars.car[i].sim->car+0xac+0x6c*w,sizeof oc->slip[w]);   /* the original's skid voice reads these */
		memcpy(oc->velocity,raceCars.car[i].sim->car+0x3a0,sizeof oc->velocity);   /* the impact voice reads car+0x3a0 (0x8c028a48): the displacement snapshot of this step's start, one tick older than +0x40 (A2-opp-impact-speed.md) */
	}
	if (retailCamReady) audioPlayerOpponentTick(cars,n,&retailCamObjs[0].m[12],&retailCamObjs[0].m[0],&retailCamObjs[0].m[8]);
}

/* One step of the ported handling for the player and every opponent: pad, tick, then race state, sounds and camera from
 * it. False ends the session: a failed tick (c->runError says why), or a tick capture or QA replay that cannot continue. */
bool raceTickVehicle(RaceCtx *c,RaceStep *s,const RaceInput *input,bool doRestart,float *steer,float *pedal,
                            float tickStep)
{
	/* Ported original handling (host order: tools/test_vehicle_event.c).
	 * Steer: Race.yaw convention (positive = left turn); A = pedal +1, B = pedal -1 (set above). */
	bool canDrive=!eventReady || eventCanDrive(&cityEvent);
	DriveReplaySimObservation qaControl;
	if (c->qaReplay && canDrive) driveReplaySimInputObserved(c->qaReplay,c->race,steer,pedal,&qaControl);
	if (c->capture->count && !raceTickCaptureInput(c,s,steer,pedal)) return false;
	const bool liveDriveInput=c->benchmarkRace<0 && !c->renderTest && !g_qaAutopilot && !c->labRun && !demoActive;
	/* Countdown holds the car inside VehicleSim after the pad has been read. */
	const bool applyDriveInput=canDrive ||
	    (eventReady && cityEvent.phase==EVENT_COUNTDOWN && (liveDriveInput || c->capture->count));
	VehicleSimInput simIn={
		.steer=applyDriveInput ? *steer : 0.0f,
		.pedal=applyDriveInput ? *pedal : 0.0f,
		.handbrake=canDrive && c->load->playerEnabled && !doRestart && (input->ctl.handbrake || eventKudosHostHandbrake()),
		.reverse=canDrive && c->load->playerEnabled && !doRestart && input->ctl.reverse,
	};
	if (applyDriveInput && liveDriveInput) {
		VehicleSimState pre={0}; if (input->ctl.reverse) vehicleSimGetState(&vehicleSim,&pre);
		simIn.pedal=controlsReverseAccelerates(&g_ctlCfg,&input->ctl,pre.gear) ? 1.0f : input->ctl.accel;
		simIn.brake=input->ctl.brake;
	}
	if (ghostActive && !demoActive && eventReady) {
		vehicleSim.directInput = 0;
		if (cityEvent.phase == EVENT_RACING && (!ghostLapStarted || cityEvent.completed > ghostLastLaps)) {
			if (ghostLapStarted && cityEvent.completed > ghostLastLaps) {
				const unsigned doneIdx = cityEvent.completed - 1u;
				const int32_t lapMs = doneIdx < EVENT_MAX_LAPS ? cityEvent.times[doneIdx][0] : 0;
				const int32_t split1 = doneIdx < EVENT_MAX_LAPS ? cityEvent.times[doneIdx][2] : 0;
				const int32_t split2 = doneIdx < EVENT_MAX_LAPS ? cityEvent.times[doneIdx][1] : 0;
				if (lapMs > 0 && (ghostBestLapMs == 0 || lapMs <= ghostBestLapMs)) {
					GhostHeader hdr = {0};
					hdr.valid = 1;
					savesNameGet(&feStore.profile, 0, hdr.firstName);
					savesNameGet(&feStore.profile, 1, hdr.secondName);
					savesNameGet(&feStore.profile, 2, hdr.nickname);
					int slot = feFlow.profile.garageSlot;
					if (slot >= 0 && slot < SAVES_GARAGE_SLOTS) savesGarageGet(&feStore.profile, slot, &hdr.car);
					hdr.lapTimeMs = lapMs;
					hdr.split1Ms = split1;
					hdr.split2Ms = split2;
					hdr.fogLevel = eventSetup.fog;
					hdr.rainLevel = eventSetup.rain;
					float finalMtx[16] = {0};
					memcpy(finalMtx, vehicleSim.car, sizeof finalMtx);
					if (ghostRecFinish(&ghostRec, &hdr, finalMtx)) {
						size_t savedBytes = writeGhostToDisk(&ghostRec, ghostSavePath);
						if (savedBytes) {
							ghostLoaded = ghostRec;
							ghostBestLapMs = lapMs;
							diagLog("GHOST saved path=%s lap_ms=%ld bytes=%zu", ghostSavePath, (long)lapMs, savedBytes);
						}
					}
				}
			}
			uint8_t setupSnap[GHOST_SETUP_SIZE] = {0}, bodySnap[GHOST_BODY_SIZE] = {0};
			CollisionStepBody bSnap;
			if (!vehicleSimBodyExport(&vehicleSim, &bSnap)) {
				size_t bc = sizeof bSnap < GHOST_BODY_SIZE ? sizeof bSnap : GHOST_BODY_SIZE;
				memcpy(bodySnap, &bSnap, bc);
			}
			ghostRecBegin(&ghostRec, setupSnap, vehicleSim.car, bodySnap);
			if (ghostLoaded.loaded && opponentsActive && raceCars.count > 1 && raceCars.car[1].live)
				startGhostPlayback(raceCars.car[1].sim);
			ghostLapStarted = true;
			ghostLastLaps = cityEvent.completed;
		}
		if (ghostLapStarted && canDrive) {
			/* Retail 0x8c03bad4 runs 0x8c03c282 (car sign = -simIn.steer, normalized pedal A/B)
			 * -> 0x8c0115fc -> 0x8c0acf9c (fdiv feedback into car+0x320/324/328) -> 0x8c03c14e.
			 * Under -ffp-contract=off, 0x8c0115fc -> 0x8c0acf9c is idempotent on all 255 steer
			 * and 256 pedal bytes; directInput = 1 stops holdStage from overwriting fdiv with fmul. */
			float gAccel = simIn.pedal > 0.0f ? simIn.pedal : 0.0f;
			float gBrake = simIn.pedal < 0.0f ? -simIn.pedal : 0.0f;
			if (simIn.brake > gBrake) gBrake = simIn.brake;
			GhostInput gi = {.steer = -simIn.steer, .brake = gBrake, .accel = gAccel,
			    .flags = (uint8_t)((simIn.handbrake ? GHOST_FLAG_HANDBRAKE : 0u) |
			                       (input->ctl.gearUp ? GHOST_FLAG_SHIFT_UP : 0u) |
			                       ((simIn.reverse || input->ctl.gearDown) ? GHOST_FLAG_SHIFT_DN : 0u))};
			GhostInput fb = gi;
			if (ghostRecStep(&ghostRec, &gi, &fb)) {
				/* 0x8c0acf9c: quantization feedback keeps recording and playback bit-identical. */
				simIn.steer = -fb.steer;
				simIn.brake = fb.brake;
				simIn.pedal = fb.accel;
				vehicleSim.directInput = 1;
			}
			if (ghostPlayActive && opponentsActive && raceCars.count > 1 && raceCars.car[1].live) {
				VehicleSim *gSim = raceCars.car[1].sim;
				VehicleSimState gSt;
				vehicleSimGetState(gSim, &gSt);
				GhostInput gIn = {0};
				if (ghostPlayStep(&ghostLoaded, gSim->config.automatic, gSt.gear, &gIn)) {
					/* 0x8c0acba4 writes car-sign fdiv floats and flags directly to car+0x320..0x332. */
					memcpy(gSim->car + 0x320, &gIn.steer, 4);
					memcpy(gSim->car + 0x324, &gIn.accel, 4);
					memcpy(gSim->car + 0x328, &gIn.brake, 4);
					gSim->car[0x32c] = (gIn.flags & GHOST_FLAG_HANDBRAKE) ? 1u : 0u;
					gSim->car[0x32d] = (gIn.flags & GHOST_FLAG_SHIFT_UP) ? 1u : 0u;
					gSim->car[0x32e] = (gIn.flags & GHOST_FLAG_SHIFT_DN) ? 1u : 0u;
					gSim->car[0x32f] = (uint8_t)(gIn.flags & 0x20u);
					gSim->car[0x330] = 0;
					gSim->car[0x332] = 0;
					/* Port-sign steer for drawn front wheels (matches ai_race.c:292). */
					raceCars.car[1].input = (VehicleSimInput){
						.steer = -gIn.steer, .pedal = gIn.accel, .brake = gIn.brake,
						.handbrake = (gIn.flags & GHOST_FLAG_HANDBRAKE) != 0,
						.reverse = (gIn.flags & GHOST_FLAG_SHIFT_DN) != 0
					};
				} else {
					const float z = 0.0f;
					memcpy(gSim->car + 0x320, &z, 4);
					memcpy(gSim->car + 0x324, &z, 4);
					memcpy(gSim->car + 0x328, &z, 4);
					gSim->car[0x32c] = 0;
					gSim->car[0x32d] = 0;
					gSim->car[0x32e] = 0;
					gSim->car[0x32f] = 0;
					gSim->car[0x330] = 0;
					gSim->car[0x332] = 0;
					raceCars.car[1].input = (VehicleSimInput){0};
				}
				gSim->directInput = 1;
			}
		}
	}
	if (opponentsActive && eventReady && (cityEvs.quickGrid || eventVersus()) && cityEvent.phase!=EVENT_RESULTS) {
		/* Each car has its own release delay D+0x2c (qa/evidence/E7-b), before or after the player's. */
		vehicleSimSetRunning(&vehicleSim,canDrive);
		for (int i=1;i<raceCars.count;i++) {
			if (!raceCars.car[i].live) continue;
			const bool released=evsCarReleased(&cityEvs,&cityEvent,i);
			vehicleSimSetRunning(raceCars.car[i].sim,released);
			if (released && !opponentReleaseTick) {
				opponentReleaseTick=(unsigned)cityEvent.start.frames;
				diagLog("EVENT opponent released slot=%d held_ticks=%u",i,opponentReleaseTick);
			}
		}
	} else if (opponentsActive) raceCarsSetRunning(&raceCars,canDrive);
	else vehicleSimSetRunning(&vehicleSim,canDrive);
	u64 simStart=svcGetSystemTick();
	/* raceCarsTick: 0x8c03bad4 for every car (LOOP A, one car-pairs 0x8c09c214, 0x8c09d888); car 0 = vehicleSim */
	int simRc=opponentsActive ? raceCarsTick(&raceCars,&collisionGrid,&simIn) : vehicleSimTick(&vehicleSim,&collisionGrid,&simIn);
	u64 simTicks=svcGetSystemTick()-simStart;
	diagPhysicsTick(simTicks);
	residencyPhysicsTick(&residencyClock,simTicks);
	static long failStep=-2;   /* host harness, see hostSimFail */
	if (failStep==-2) {const char *e=getenv("MSR_HOST_SIM_FAIL");failStep=e && !strncmp(e,"tick:",5) ? atol(e+5) : -1;}
	if (failStep>=0 && *c->driveSteps==(unsigned)failStep) simRc=99;
	if (simRc) {
		if (c->capture->count) {
			diagLog("TICK CAPTURE simulation failed rc=%d tick=%u",simRc,c->capture->used);
			c->capture->status=TICK_CAPTURE_SIM_FAILED;
			return false;
		}
		if (c->qaReplay) {
			diagLog("QA REPLAY native simulation failed rc=%d drive_ticks=%u",simRc,*c->qaReplayTicks);
			*c->qaReplayFailed=true;
			return false;
		}
		static char tickError[80];
		snprintf(tickError,sizeof tickError,"Race stopped: the car simulation failed (%d at step %u)",simRc,*c->driveSteps);
		*c->runError=tickError;
		return false;
	} else {
		raceTickOpponentOrder();
		vehicleSimGetState(&vehicleSim,&s->st);
		if (c->qaReplay && canDrive) {
			VehicleSimPad pad=vehicleSim.appliedPad;
			observeQaReplayTick(c->qaSector,&qaControl,pad,c->race->speed,s->st.speed);
			*c->qaReplayContactTicks+=s->st.wallContacts!=0;
			*c->qaReplayGroundLostTicks+=s->st.groundLost!=0;
			if (++*c->qaReplayTicks==1) {
				c->qaDriveStart=s->previous;
				c->qaFirstMotionLogged=false;
				diagLog("QA REPLAY first input attempt=%u steer=%u throttle=%u brake=%u held_ticks=%u",
				        *c->attempt,(unsigned)pad.steer,(unsigned)pad.throttle,(unsigned)pad.brake,cityEvent.phaseTicks);
			}
			if (!c->qaFirstMotionLogged && hypotf(s->st.x-c->qaDriveStart.x,s->st.z-c->qaDriveStart.z)>=0.01f) {
				diagLog("QA REPLAY first motion attempt=%u drive_tick=%u physics_hz=%.3f threshold_m=0.01"
				        " start_x=%.6f start_z=%.6f x=%.6f z=%.6f speed_mps=%.6f",
				        *c->attempt,*c->qaReplayTicks,vehicleSim.config.tickRate,c->qaDriveStart.x,c->qaDriveStart.z,s->st.x,s->st.z,s->st.speed);
				c->qaFirstMotionLogged=true;
			}
		}
		c->race->x=s->st.x;c->race->y=s->st.y;c->race->z=s->st.z;c->race->yaw=s->st.yaw;c->race->speed=s->st.speed;
		s->simFlags=s->st.contactFlags;s->simClass=s->st.contactClass;
		SIMSUB(SIMSUB_SOUNDS,raceTickSounds(c,s,tickStep));
		SIMSUB(SIMSUB_CAMERA,raceTickCamera());
		SIMSUB(SIMSUB_ENGINE,raceTickEngineSound(c,s));
		SIMSUB(SIMSUB_OPPSOUND,raceTickOpponentSound());
	}
	return true;
}

/* Start of one update: opens the timing window, notes where the car and the opponents are, and lets the scripted
 * driver take the pad. */
void raceTickBegin(RaceCtx *c,RaceStep *s,float *steer,float *pedal)
{
	if (*c->raceTimingEnabled && *c->timingWindow==TIMING_ARMED && eventCanDrive(&cityEvent)) {
		diagRaceWindow("race-start",residencyClock.session,*c->attempt,c->raceIndex,*c->frameNo,"drive-enabled");
		*c->timingWindow=TIMING_ACTIVE;
		*c->selectionTimingPending=false;
	}
	s->oldX=c->race->x;s->oldZ=c->race->z;s->oldYaw=c->race->yaw;
	s->previous=(GatePoint){c->race->x,c->race->y,c->race->z};
	if (!c->qaReplay && !c->capture->count && (c->eventTest || driveAiRoute.count || (g_qaAutopilot && selectedRoute.count && (!frontendActive || feFlow.state==MENUS_RACE))))
		{driveReplayInput(driveAiRoute.count?&driveAiRoute:&selectedRoute,c->race,c->replayLane,steer,pedal);*steer=eventKudosHostSteer(*steer);}
	s->trackOpponentGates=raceTickOpponentGatePoints(s->opponentPrevious);
	s->dispatchBefore=0;
	s->simFlags=0;s->simClass=0;
}

/* After the car has moved: wheel travel and steer for drawing, drive and body-contact counters. */
void raceTickCounters(RaceCtx *c,const RaceStep *s,float steer)
{
	*c->wheelTravel+=(c->race->x-s->oldX)*pmSinf(c->race->yaw)+(c->race->z-s->oldZ)*pmCosf(c->race->yaw);
	*c->wheelSteer=steer*0.6f;
	(*c->driveSteps)++;*c->driveContacts+=s->st.wallContacts;*c->driveMisses+=s->st.groundLost!=0;
	if (bodyReady) {
		CollisionBodyQuery query;
		(*c->bodyQueries)++;
		if (!collisionBodyQuery(&collisionGrid,&vehicleContactBody,(ContactPoint){c->race->x,c->race->z},c->race->y,
		    -pmSinf(c->race->yaw),-pmCosf(c->race->yaw),&query)) (*c->bodyQueryFailures)++;
		else {
			*c->bodyOverlapSteps+=query.overlapReferences!=0;
			if (query.overlapReferences>*c->bodyPeakOverlapReferences) *c->bodyPeakOverlapReferences=query.overlapReferences;
		}
	}
}

/* Commit a finished race before the next frame can process Quit or Restart.
 * sessionCommit supplies a completion record if scoring did not finish. Returns true when the record is to be saved
 * after the result preview frame instead of here. */
bool raceCommitFinish(const RaceCtx *c)
{
	bool saveAfterResultPreview=false;
	/* With opponents the places are taken 15 s after the player's race ends (ai_race.h). */
	if (frontendActive && feFlow.state == MENUS_RACE && eventReady && cityEvent.phase == EVENT_RESULTS &&
	    !(opponentsActive && aiRaceHolding(&raceCars))) {
		diagMark("frame-finish");
		int32_t stageTotalMs = 0;
		if (c->timeAttack) {
			if (cityEvent.completed) stageTotalMs=cityEvent.startMs-cityKind.raceStartMs;
		} else {
			unsigned rows=eventCompletedLapRows(&cityEvent);
			for (unsigned lap=0;lap<rows;lap++) stageTotalMs+=cityEvent.times[lap][0];
		}
		if (eventSetup.mode == EVENT_TIMED_RUN) {
			diagLog("TIMED RUN stage race=%d slot=%u count=%u packet_fnv=%08lx mesh_fnv=%08lx "
			        "laps=%u/%u stage_lap_ms=%ld carried_ms=%ld elapsed_ms=%ld left_ms=%ld timeout=%u "
			        "score_input=%u counters_known=%u style=%d chains=%d penalty_a=%d penalty_b=%d",
			        feFlow.launch.raceIndex,feFlow.launch.circuitIndex,feFlow.launch.circuitCount,
			        (unsigned long)c->eventPacketHash,(unsigned long)c->carMeshHash,
			        cityEvent.completed,(unsigned)eventConfig.laps,(long)stageTotalMs,
			        (long)feFlow.launch.timedRunCarriedMs,(long)cityKind.elapsedMs,(long)cityKind.timeLeftMs,
			        (unsigned)cityKind.timedOut,(unsigned)kudosReady,(unsigned)cityKudos.inputsKnown,
			        cityKudos.style.points,cityKudos.style.chains,cityKudos.contact.penaltyA,cityKudos.contact.penaltyB);
		}
		bool moreCircuits=false;
		if (evsOwnsResult(&cityEvs)) {
			const EvsGrid grid=eventGrid(c->expectedOpponents);
			moreCircuits=evsFinishCircuit(&cityEvs,&cityKind,&cityEvent,&eventConfig,&grid);
			sessionEventScore();
		}
		if (opponentsActive) diagLog("OPPONENTS result %s",aiRaceSummary(&raceCars));
		if (c->benchmarkRace < 0 && (moreCircuits || (eventSetup.mode == EVENT_TIMED_RUN && !cityKind.timedOut &&
		    feFlow.launch.circuitIndex + 1 < feFlow.launch.circuitCount))) {
			if (eventReady) fsessCommitStage(&feStore,&feFlow,eventKindLapBest(&cityKind));
			timedRunStageStart = cityKudos;
			timedRunStageStart.inputsKnown = cityKudos.inputsKnown && (kudosReady || eventVersus());
			feFlow.launch.timedRunCarriedMs = cityKind.elapsedMs;
			feFlow.launch.timedRunCompletedLapsMs += stageTotalMs;
			MenusRaceResult stage = {.finished=true,.stageComplete=true,.totalMs=stageTotalMs,
			    .bestLapMs=cityEvent.bestMs,.objectiveMs=cityKind.timeLeftMs};
			if (eventVersus()) {
				stage.place=cityEvs.place;
				stage.cars=1+(int)c->expectedOpponents;
				stage.points=cityEvs.points;
			}
			menusFlowRaceFinished(&feFlow,&stage);
			if (!g_dashPage) {
				consoleClear();
				menus3dsDraw(&feFlow,true);
			}
		} else {
			MenusRaceResult fr = {0};
			fr.rivalsEntered = c->expectedOpponents;
			fr.rivalFinishesKnown = opponentGatesMapped;
			for (int slot = 1; slot < opponentInitialCars; slot++)
				if (opponentProgress[slot].finished) fr.rivalsFinished++;
			fr.finished = !cityKind.timedOut && (!c->timeAttack || eventKindRouteBest(&cityKind)!=NULL);
			fr.totalMs = feFlow.launch.timedRunCompletedLapsMs + stageTotalMs;
			fr.bestLapMs = feFlow.launch.circuitCount > 1 ? 0 : cityEvent.bestMs;
			fr.kudos = cityKudos.scored && cityKudos.score.outcome == KUDOS_PASSED ? cityKudos.score.total : 0.0f;
			fr.timedOut = cityKind.timedOut;
			EventRulesRecord objective = {0};
			if (eventConfig.targetMs > 0 && feFlow.launch.targetMs > 0 &&
			    (eventSetup.circuitCount==1 || eventSetup.mode==EVENT_TIMED_RUN) &&
			    eventSetup.mode==feFlow.launch.mode && eventConfig.targetMs==(uint32_t)feFlow.launch.targetMs &&
			    (eventSetup.mode==EVENT_TIMED_RUN || eventSetup.mode==EVENT_HOTLAP) &&
			    eventKindRecord(&cityKind,&cityEvent,&eventConfig,&objective) &&
			    objective.value4 >= (eventSetup.mode==EVENT_TIMED_RUN ? 0 : 1) &&
			    objective.value4 < EVENT_NO_TIME) {
				fr.objectiveKnown = true;
				fr.objectiveMet = (objective.flags & EVENT_RULES_TARGET_MET) != 0;
				fr.objectiveAverage = eventSetup.mode==EVENT_HOTLAP && eventSetup.subtype==HOTLAP_AVERAGE;
				fr.objectiveMs = objective.value4;
			}
			fr.scoreKnown = cityKudos.scored;
			fr.attemptKudos = cityKudos.scored ? cityKudos.score.total : 0.0f;
			if (eventSetup.mode==EVENT_ONE_ON_ONE || eventSetup.mode==EVENT_STREET_RACE) {
				fr.placesUnknown=cityEvs.placesUnknown;
				if (fr.placesUnknown) fr.finished=false;
				if (cityEvs.resultReady) {
					const bool quickStreet = feFlow.launch.source == MENUS_SRC_QUICK &&
					                         feFlow.launch.raceIndex == -1 &&
					                         eventSetup.mode == EVENT_STREET_RACE;
					fr.place=cityEvs.place;
					fr.cars=1+(int)c->expectedOpponents;
					fr.points=cityEvs.points;
					if (!quickStreet) {
						if (eventSetup.mode==EVENT_STREET_RACE && eventSetup.circuitCount>1) fr.pointsNeeded=cityEvs.request;
						else if (eventSetup.mode==EVENT_STREET_RACE) fr.placeNeeded=cityEvs.request;
						else if (feFlow.launch.source==MENUS_SRC_QUICK && eventSetup.mode==EVENT_ONE_ON_ONE) fr.placeNeeded=1;
						fr.objectiveKnown=true;
						fr.objectiveMet=(cityEvs.record.flags & EVENT_RULES_TARGET_MET)!=0;
					}
				}
			}
			if (eventSetup.mode==EVENT_CHALLENGE && cityEvs.placesUnknown) {   /* nothing recorded: the page says why */
				fr.placesUnknown=true;
				fr.finished=false;
				fr.challengeType=eventSetup.subtype;
			}
			if (eventSetup.mode==EVENT_CHALLENGE && cityEvs.resultReady) {
				fr.finished=(cityEvs.record.flags&4)!=0;   /* the clock ending it is the normal end */
				fr.timedOut=false;
				fr.objectiveKnown=true;
				fr.objectiveMet=(cityEvs.record.flags&(4|EVENT_RULES_TARGET_MET))==(4|EVENT_RULES_TARGET_MET);
				fr.challengeValue=evsChallengeValue(&cityEvs);
				fr.challengeTarget=cityEvs.request;
				fr.challengeType=eventSetup.subtype;
			}
			menusFlowRaceFinished(&feFlow, &fr);
			/* MSR_HOST_RESULT_PREVIEW (host harness only, getenv is NULL on the console): take the console's
			 * save-after-preview path although the QA autopilot is driving, so the host run covers it. */
			saveAfterResultPreview=feFlow.launch.raceIndex >= 0 && g_dashUi && g_dashPage && c->benchmarkRace < 0 &&
			                       (!g_qaAutopilot || getenv("MSR_HOST_RESULT_PREVIEW")) && !c->capture->count && !c->renderTest && !c->eventTest;
			if (!saveAfterResultPreview) sessionCommit(false);
			if (c->benchmarkRace >= 0 && !c->capture->count) {
				diagLog("BENCHMARK CHAPTER result race=%d session=%u attempt=%u frame=%u finish=%s laps=%u/%u "
				        "target_ms=%lu best_ms=%ld scored=%u outcome=%u kudos_tenths=%ld",
				        c->benchmarkRace,residencyClock.session,*c->attempt,*c->frameNo,cityKind.timedOut?"time-limit":"results",
				        cityEvent.completed,(unsigned)eventConfig.laps,(unsigned long)eventConfig.targetMs,(long)cityEvent.bestMs,
				        (unsigned)cityKudos.scored,(unsigned)(cityKudos.scored?cityKudos.score.outcome:KUDOS_UNATTEMPTED),
				        cityKudos.scored?(long)cityKudos.score.tenths:0L);
			}
		}
	}
	return saveAfterResultPreview;
}

/* The live objects render_interp keeps tick states of. */
RenderTickState raceTickState(const RaceCtx *c)
{
	const bool cam=simActive && retailCamReady;
	return (RenderTickState){.race=c->race,.player=simActive ? &vehicleSim : NULL,.opponents=opponentsActive ? &raceCars : NULL,
	    .cam=cam ? &retailCamObjs[0] : NULL,.mirror=cam ? &retailCamObjs[1] : NULL,.view=retailCam.view[0],
	    .travel=*c->wheelTravel,.steer=*c->wheelSteer,.opponentTravel=opponentTravel};
}

/* The frame's camera: the chase eye and target (retail chase when it is running), the look/orbit stick, then the
 * inspection and glass-test views. carY is the height the player car is drawn at. */
void raceCameraPose(const RaceCtx *c,const RenderDrawState *seen,const RaceInput *input,bool inspectCity,
                           bool inspectRoute,float inspectAngle,float routeDistance,float *carY,C3D_FVec *eye,C3D_FVec *at)
{
	float fx = pmSinf(seen->race.yaw), fz = pmCosf(seen->race.yaw);
	*carY = seen->race.y - (simActive ? simDrawOffset : 0.0f);   /* render height: the sim's car record sits simDrawOffset above the tyre contact level */
	float distance = *c->highCamera ? 10.4f : 6.7f;
	float height = *c->highCamera ? 6.0f : 2.85f;
	*eye = fv(seen->race.x - fx * distance, *carY+height, seen->race.z - fz * distance);
	*at  = fv(seen->race.x + fx * 2.6f, *carY+0.8f, seen->race.z + fz * 2.6f);
	/* camera_race.c: the retail camera replaces that fallback pose, then the C-stick look. */
	float camEye[3]={eye->x,eye->y,eye->z}, camAt[3]={at->x,at->y,at->z};
	float drop=simDrawOffset;
	float centre[3]={seen->race.x,*carY,seen->race.z};
	if (demoActive && seen->opponents && demoPlan.viewedCar>0 && demoPlan.viewedCar<seen->opponents->count) {
		const RaceCar *car=&seen->opponents->car[demoPlan.viewedCar];
		if (car->live && car->sim) {
			memcpy(centre,car->sim->car+0x30,sizeof centre);
			drop=car->drawOffset;
			centre[1]-=drop;
		}
	}
	camRaceFrame(simActive && retailCamReady ? &seen->cam : NULL,drop,centre,
	             g_dashUi && !inspectCity ? &input->ctl : NULL,camEye,camAt);
	*eye = fv(camEye[0],camEye[1],camEye[2]);
	*at = fv(camAt[0],camAt[1],camAt[2]);
	if (inspectCity) {
		float radius = *c->highCamera ? 310.0f : 190.0f;
		*eye = fv(pmSinf(inspectAngle) * radius, *c->highCamera ? 210.0f : 105.0f,
		         pmCosf(inspectAngle) * radius);
		*at = fv(0.0f, 8.0f, 0.0f);
	}
	if (inspectCity && inspectRoute) {
		RoutePoint behind = routeSample(&selectedRoute, routeDistance - 12.0f);
		RoutePoint ahead = routeSample(&selectedRoute, routeDistance + 12.0f);
		float behindHeight=0, aheadHeight=0;
		*c->groundQueries += 2;
		bool haveBehind=collisionProbeHeight(&collisionGrid,behind.x,behind.z,&behindHeight);
		bool haveAhead=collisionProbeHeight(&collisionGrid,ahead.x,ahead.z,&aheadHeight);
		*c->groundMisses += !haveBehind + !haveAhead;
		if (haveBehind || haveAhead) {
			if (!haveBehind) behindHeight=aheadHeight;
			if (!haveAhead) aheadHeight=behindHeight;
			*eye = fv(behind.x, behindHeight+(*c->highCamera ? 18.0f : 6.0f), behind.z);
			*at = fv(ahead.x, aheadHeight+1.0f, ahead.z);
		}
	}
	if (c->glassTest) {
		*eye=fv(c->race->x,*carY+0.85f,c->race->z);
		*at=fv(c->race->x+fx*4,*carY+0.85f,c->race->z+fz*4);
	}
}
