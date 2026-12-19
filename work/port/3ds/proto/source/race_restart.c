#include "main_state.h"

static void wrongWayReset(void)
{
	memset(wwCar,0,sizeof wwCar);
	wwHave=false;wwStation=wwProgress=0.0f;wwLost=0;
	/* Route stations are fixed for the race; a table lets the projection skip the segments behind the window. */
	wwStationsCount=0;
	if (selectedRoute.count>=2 && selectedRoute.count<=WW_STATIONS_MAX) {
		routeSegmentStations(&selectedRoute,wwStations);
		wwStationsCount=selectedRoute.count;
	}
}

void wrongWayTick(float x0,float z0,float x1,float z1,float yaw)
{
	const float len=selectedRoute.length;
	float start=0.001f,end=len-0.001f,offset;
	double err;
	if (selectedRoute.count<2 || !(len>8.0f)) return;
	if (wwHave) {
		start=wwStation-30.0f; if (start<0.0f) start+=len;
		end=wwStation+30.0f; if (end>=len) end-=len;
	}
	if (routeProjectSectionFrom(&selectedRoute,(RoutePoint){x1,z1},start,end,wwStationsCount==selectedRoute.count ? wwStations : NULL,
	    &offset,&err)==ROUTE_SECTION_UNRESOLVED) {
		/* Off the window for a long time (or ambiguous): drop the stale progress so the next tick seeds from the whole route. */
		if (wwHave && ++wwLost>=WW_LOST_TICKS) { diagLog("WRONGWAY reseed after %u unresolved ticks",wwLost); wrongWayReset(); }
		return;
	}
	wwLost=0;
	float station=start+offset;
	if (station>=len) station-=len;
	if (!wwHave) { wwHave=true; wwProgress=station; }
	else {
		float d=station-wwStation;
		if (d<-len*0.5f) d+=len; else if (d>len*0.5f) d-=len;
		wwProgress+=d;
	}
	wwStation=station;
	const float axis[3]={-pmSinf(yaw),0.0f,-pmCosf(yaw)}, vel[3]={x1-x0,0.0f,z1-z0};
	memcpy(wwCar+0x20,axis,sizeof axis);
	memcpy(wwCar+0x40,vel,sizeof vel);
	int32_t before;
	memcpy(&before,wwCar+0x3e4,sizeof before);
	/* Host harness hook, inert on the console: lets a host run prove the banner draws. */
	static int force=-1;
	if (force<0) force=getenv("MSR_HOST_FORCE_WRONGWAY")!=NULL;
	int32_t n=rgWrongWayStep(wwCar,wwProgress,rgHeadingDot(wwCar));
	if (force) { n=61; memcpy(wwCar+0x3e4,&n,sizeof n); }
	if ((n==61 && before==60) || (n==0 && before>60)) diagLog("WRONGWAY %s counter=%d",n?"on":"off",(int)(n?n:before));
}

void stepOpponentGates(const GatePoint previous[RACE_CARS_MAX], unsigned attempt)
{
	for (int i=1;i<raceCars.count;i++) {
		OpponentGateProgress *progress=&opponentProgress[i];
		if (!raceCars.car[i].live || progress->finished) continue;
		float position[3];
		vehicleSimGetPosition(raceCars.car[i].sim,position);
		GatePoint current={position[0],position[1],position[2]};
		const unsigned gate=progress->nextGate;
		int32_t crossing;
		if (!eventGateForwardStep(&eventConfig,gate,opponentGateDirection[gate],cityEvent.clock,
		                          &previous[i],&current,&progress->touch,&crossing)) continue;
		if (!aiRaceHolding(&raceCars)) hudRaceOpponentGate(i,(int)progress->laps+(gate==0 && progress->started ? 1 : 0),(int)gate,crossing);   /* X3: V8 One-on-One split delta */
		if (progress->nextGate==0) {
			if (!aiRaceHolding(&raceCars)) hudRaceOpponentLap(i,progress->started,crossing);   /* T6: "Fastest Lap" of the HUD */
			if (progress->started && ++progress->laps==eventConfig.laps) {
				progress->finished=true;
				progress->finishMs=crossing;
				aiRaceCarFinished(&raceCars,i);
				diagLog("OPPONENT FINISH session=%u attempt=%u slot=%d roster_slot=%d laps=%u"
				        " crossing_ms=%ld confirmed_gate_clock_ms=%ld",
				        residencyClock.session,attempt,i,raceCars.car[i].rosterSlot,progress->laps,
				        (long)progress->finishMs,(long)cityEvent.clock);
			} else if (progress->started && !eventConfig.laps && eventSetup.mode==EVENT_CHALLENGE) {
				aiRaceCarLapped(&raceCars,i);   /* E19 */
				diagLog("OPPONENT LAP slot=%d laps=%u",i,progress->laps);
			}
			progress->started=true;
		}
		progress->nextGate=(progress->nextGate+1)%3;
	}
}

void logOpponentProgress(unsigned attempt,int raceIndex,bool playerFinished)
{
	if (!opponentSpecCount) return;
	const char *reason=playerFinished ? "finish" : cityKind.timedOut ? "timeout" : "other";
	const long playerFinishMs=playerFinished ? (long)cityEvent.crossingMs : -1L;
	diagLog("OPPONENT SNAPSHOT session=%u attempt=%u race=%d stage=%u stages=%u reason=%s"
	        " gate_clock_ms=%ld player_finish_ms=%ld admitted=%d gates_mapped=%u rows=%d",
	        residencyClock.session,attempt,raceIndex,(unsigned)eventSetup.circuitIndex+1,
	        (unsigned)eventSetup.circuitCount,reason,(long)cityEvent.clock,playerFinishMs,
	        opponentInitialCars>0 ? opponentInitialCars-1 : 0,(unsigned)opponentGatesMapped,opponentSpecCount);
	const OpponentGateProgress unavailable={0};
	for (int rosterSlot=1;rosterSlot<=opponentSpecCount;rosterSlot++) {
		int slot=1;
		while (slot<opponentInitialCars && raceCars.car[slot].rosterSlot!=rosterSlot) slot++;
		const RaceCar *car=slot<opponentInitialCars ? &raceCars.car[slot] : NULL;
		const OpponentGateProgress *progress=car ? &opponentProgress[slot] : &unavailable;
		const char *driver=car ? (car->source==RACE_INPUT_AI ? "ai" : "script") : "none";
		const char *status="not-started";
		double distance=0.0, horizontalError=-1.0;
		if (!car) {
			status=opponentInitialCars<0 ? "not-initialized" : "init-failed";
		} else if (progress->finished) {
			status="finished";
			distance=(double)progress->laps*selectedRoute.length;
		} else if (!opponentsActive || !car->live) {
			status="simulation-lost";
		} else if (!opponentGatesMapped) {
			status="gates-unmapped";
		} else if (progress->started) {
			const unsigned next=progress->nextGate, previous=(next+2)%3;
			float position[3], offset;
			vehicleSimGetPosition(car->sim,position);
			status="position-unknown";
			RouteSectionProjection projection=routeProjectSection(&selectedRoute,(RoutePoint){position[0],position[2]},
			    opponentGateStation[previous],opponentGateStation[next],&offset,&horizontalError);
			if (projection!=ROUTE_SECTION_UNRESOLVED) {
				float sectionStart=opponentGateStation[previous]-opponentGateStation[0];
				if (sectionStart<0.0f) sectionStart+=selectedRoute.length;
				distance=(double)progress->laps*selectedRoute.length+sectionStart+offset;
				status=projection==ROUTE_SECTION_BOUNDARY ? "section-boundary" : "projected";
			}
		}
		diagLog("OPPONENT PROGRESS session=%u attempt=%u slot=%d roster_slot=%d driver=%s status=%s laps=%u next_gate=%u"
		        " route_distance=%.3f horizontal_error=%.3f finish_ms=%ld",
		        residencyClock.session,attempt,car ? slot : -1,rosterSlot,driver,status,progress->laps,
		        progress->nextGate,distance,horizontalError,
		        progress->finished ? (long)progress->finishMs : -1L);
	}
}

void updateRaceObjective(const MenusLaunch *launch,bool timeAttack,char *text,size_t capacity)
{
	selectedEventTargetMs=0;
	if (!eventReady) return;
	if (launch) {
		if (eventSetup.mode==EVENT_HOTLAP) selectedEventTargetMs=launch->hotlapTargetMs;
		else if (eventSetup.mode==EVENT_TIMED_RUN) selectedEventTargetMs=launch->timedRunLimitMs;
		else if (eventSetup.mode==EVENT_CHALLENGE && eventSetup.subtype==CHALLENGE_LAP && launch->raceIndex>=0)
			selectedEventTargetMs=eventRequestValue(0);   /* the LAP clock is the requested time */
	}
	const int32_t targetMs=selectedEventTargetMs>0 ? selectedEventTargetMs : (int32_t)eventConfig.targetMs;
	if (launch && eventSetup.mode==EVENT_HOTLAP)
		diagLog("HOTLAP objective race=%d nominal_ms=%lu requested_ms=%ld",launch->raceIndex,
		        (unsigned long)eventConfig.targetMs,(long)targetMs);
	if (timeAttack) {
		snprintf(text,capacity,"TIME ATTACK");
	} else if (launch && launch->source==MENUS_SRC_QUICK) {
		snprintf(text,capacity,"QUICK RACE");
	} else if (launch && launch->raceIndex>=0 &&
	           (eventSetup.mode==EVENT_ONE_ON_ONE || eventSetup.mode==EVENT_STREET_RACE || eventSetup.mode==EVENT_CHALLENGE)) {
		evsObjective(&eventSetup,eventRequestValue(launch->handicapSec),!fsessMenuSettings(&feStore).metric,text,capacity);
	} else if (eventSetup.mode==EVENT_HOTLAP && eventSetup.subtype==HOTLAP_AVERAGE) {
		char target[16];
		dashFormatTime(targetMs,target,sizeof target);
		snprintf(text,capacity,"AVERAGE LAP %s",target);
	} else {
		dashObjectiveText(eventSetup.mode,targetMs,0,0,text,capacity);
	}
}

/* Console-log evidence that the other racers exist and move (host --expect and the next hardware log). */
void logOpponentState(void)
{
	char text[384];
	int moving=0;
	for (int i=1;i<raceCars.count;i++) {
		VehicleSimState s;
		vehicleSimGetState(raceCars.car[i].sim,&s);
		moving+=raceCars.car[i].live && fabsf(s.speed)>1.0f;
	}
	int used=snprintf(text,sizeof text,"OPPONENTS state t_ms=%ld cars=%d moving=%d",(long)cityEvent.clock,raceCars.count,moving);
	for (int i=1;i<raceCars.count && used<(int)sizeof text-64;i++) {
		VehicleSimState s;
		vehicleSimGetState(raceCars.car[i].sim,&s);
		used+=snprintf(text+used,sizeof text-(size_t)used," | c%d live=%d v=%.1f s=%.0f r=%d",
		               i,(int)raceCars.car[i].live,(double)s.speed,(double)rankProgress[i],aiRaceRank(&raceCars,i));
	}
	diagLog("%s",text);
	const AiBrain *brain=aiRaceBrain(&raceCars);
	if (brain && brain->mem.faults)
		diagLog("OPPONENTS AI FAULT unmapped=0x%08lx count=%lu",(unsigned long)brain->mem.faultAddr,(unsigned long)brain->mem.faults);
}

/* Host harness only (getenv is NULL on the console): MSR_HOST_SIM_FAIL = lookup, init, height, restart or tick:<step>
 * makes that part of the simulation fail, for the refusals of host/refuse_check.py. */
bool hostSimFail(const char *what)
{
	const char *wanted=getenv("MSR_HOST_SIM_FAIL");
	return wanted && !strcmp(wanted,what);
}

/* Puts the player and the opponents on the start. Returns NULL, or why the car cannot be driven. */
const char *restartCityDrive(Race *race,float routeStartY,bool enteringStage,bool isRestart)
{
	static char startError[80];
	/* Review 4.4: the AI's driver records are rebuilt below only when opponents are; drop the Kudos pointer first so a
	 * restart without opponents (or a failed one) cannot read the previous attempt's race order. */
	kudosDriverRecords=NULL;kudosDriverCount=1;
	diagLog("RACEORDER restart records=%s",kudosDriverRecords ? "stale" : "none");
	opponentInitialCars=-1;
	opponentGatesMapped=false;
	wrongWayReset();
	effectsWorldReset();
	memset(opponentProgress,0,sizeof opponentProgress);
	RoutePoint a=routeSample(&selectedRoute,0),b=routeSample(&selectedRoute,3);
	if (eventReady) {
		a=(RoutePoint){eventConfig.spawn.x,eventConfig.spawn.z};
		/* Source object forward is negative local Z; the clean-room driver
		 * uses positive Z. The source matrix uses headingPoint - spawn. */
		b=(RoutePoint){2*a.x-eventConfig.headingPoint.x,2*a.z-eventConfig.headingPoint.z};
		const int32_t seriesElapsedMs=!frontendActive ? 0 :
		    enteringStage ? feFlow.launch.timedRunCarriedMs : cityKind.elapsedMs;
		if (frontendActive && !eventSetup.circuitIndex) fsessRaceStartEx(&feStore,&feFlow,isRestart);
		/* E30/G11. The staged record is separate from the current garage slot, even on Retry. */
		const SavesGarageSlot *loan=frontendActive && feFlow.launch.trialKind ? &feFlow.launch.trialCar : NULL;
		const int32_t slot=frontendActive ? savesGetI32(&feStore.profile,SAVES_OFF_CURRENT_SLOT) : -1;
		const int32_t hired=loan ? loan->carIdent : frontendActive ? savesGetI32(&feStore.profile,SAVES_OFF_HIRED_CAR) : -1;
		const float garageOdometer=slot>=0 && slot<SAVES_GARAGE_SLOTS ?
		    savesGetF32(&feStore.profile,SAVES_OFF_GARAGE+(size_t)slot*0x40u+0x24u) : 0.0f;
		const float staged=loan ? loan->odometerM : 0.0f;
		evdStartAt(&cityDistance,evrMileageStart(hired,(int32_t)eventSetup.mode,garageOdometer,staged));
		if (loan) diagLog("TRIAL start kind=%d hired=%d odometer_m=%.3f",feFlow.launch.trialKind,(int)hired,(double)cityDistance.driven);
		if (frontendActive && feFlow.launch.raceIndex>=0) {
			if (!eventSetup.circuitIndex) {
				SavesRaceRecord r={0};
				fsessRecord(&feStore,feFlow.launch.raceIndex,&r);
				evsBegin(&cityEvs,&eventSetup,eventRequestValue(feFlow.launch.handicapSec),r.flags,r.target100,r.value4);
				evsSetUnits(&cityEvs,!fsessMenuSettings(&feStore).metric);
				evsSetJoker(&cityEvs,feFlow.launch.jokerActive);
			}
			evsStartCircuit(&cityEvs,&eventSetup,&eventConfig);
			if (eventVersus())
				diagLog("EVENT grid race=%d circuit=%u delay_player_s=%.1f delay_opponent_s=%.1f request=%ld",
				        feFlow.launch.raceIndex,eventSetup.circuitIndex+1u,(double)cityEvs.rules.s.startOffset[0],
				        (double)cityEvs.rules.s.startOffset[1],(long)cityEvs.request);
		} else if (frontendActive && !demoActive && feFlow.launch.source==MENUS_SRC_QUICK &&
		           !feFlow.launch.freeDrive && feFlow.launch.quickOppCount>0) {
			evsQuickGrid(&cityEvs,&eventConfig,qrPlan.playerStartDelaySec,qrPlan.oppStartDelaySec);
			diagLog("QUICK RACE grid mode=%u opps=%d delay_player_s=%.1f delay_opp_s=%.1f",
			        (unsigned)eventSetup.mode,qrPlan.oppCount,(double)cityEvs.rules.s.startOffset[0],
			        (double)cityEvs.rules.s.startOffset[1]);
		} else cityEvs.active=cityEvs.quickGrid=false;
		opponentReleaseTick=0;
		eventRestart(&cityEvent,&eventConfig);
		hudRaceOdometerReset(loan ? staged : garageOdometer);
		eventKindRestart(&cityKind,&eventSetup,&eventConfig,selectedEventTargetMs,seriesElapsedMs);
		if (eventSetup.mode==EVENT_TIMED_RUN) {
			diagLog("TIMED RUN clock slot=%u entering=%u elapsed_ms=%ld left_ms=%ld",
			        (unsigned)eventSetup.circuitIndex,(unsigned)enteringStage,
			        (long)cityKind.elapsedMs,(long)cityKind.timeLeftMs);
		}
		eventKudosRestart(&cityKudos);
		if (enteringStage && frontendActive && feFlow.launch.circuitIndex>0) {
			eventKudosNextCircuit(&cityKudos,&timedRunStageStart);
		}
	}
	float spawnY=eventReady ? eventConfig.spawn.y : routeStartY;
	*race=(Race){.x=a.x,.y=spawnY,.z=a.z,.yaw=pmAtan2f(b.x-a.x,b.z-a.z)};
	if (eventReady) collisionProbeHeight(&collisionGrid,a.x,a.z,&race->y);
	if (simAvailable) {
		/* Events use the marker direction. Route-only driving follows the route tangent. */
		float dirX=eventReady ? eventConfig.spawn.x-eventConfig.headingPoint.x : b.x-a.x;
		float dirZ=eventReady ? eventConfig.spawn.z-eventConfig.headingPoint.z : b.z-a.z;
		if (opponentsActive) {raceCarsFree(&raceCars);opponentsActive=false;}
		if (simActive) vehicleSimFree(&vehicleSim);
		simActive=false;
		VehicleSimConfig vc;vehicleSimConfigDefault(&vc);
		if (eventReady) {
			vc.tickRate=eventConfig.refresh / (float)eventConfig.blanks;
			vc.gripCondition=eventSetup.rain;
		}
		const char *lookupError=prepareRaceCollisionLookups(&vc);
		if (hostSimFail("lookup")) lookupError="ground lookup initialization failed";
		if (lookupError) {
			snprintf(startError,sizeof startError,"Cannot drive: %s",lookupError);
			return startError;
		}
		VehicleSimConfig playerConfig=vc;
		playerConfig.automatic=!g_ctlCfg.manual;
		if (demoActive) playerConfig.control=0;
		if (frontendActive) {
			const SavesGarageSlot *loan=feFlow.launch.trialKind ? &feFlow.launch.trialCar : NULL;
			playerConfig.abs=loan ? loan->abs!=0 : feStore.settings.abs!=0;
			playerConfig.automatic=loan ? loan->transmission!=0 : feStore.settings.transmission!=1;
			g_ctlCfg.manual=!playerConfig.automatic;
			diagLog("VSIMCFG menu transmission=%s abs=%d",playerConfig.automatic?"auto":"manual",(int)playerConfig.abs);
		}
		/* With opponents on the slot grid the player starts last, behind the line, so that every car's laps count. */
		if (opponentSpecCount && !ghostActive && eventReady && !(eventSetup.mode==EVENT_TIMED_RUN || (eventSetup.mode==6 && eventSetup.subtype==9)))
			raceCarsGridPlayer(&a.x,&a.z,dirX,dirZ,opponentSpecCount);
		int rc=vehicleSimInit(&vehicleSim,&vehicleParams,&vehicleContactBody,&collisionGrid,&playerConfig,a.x,a.z,dirX,dirZ);
		if (!rc && (hostSimFail("init") || (!enteringStage && hostSimFail("restart")))) {vehicleSimFree(&vehicleSim);rc=99;}
		VehicleSimState st;
		if (!rc) vehicleSimGetState(&vehicleSim,&st);
		if (rc) {
			snprintf(startError,sizeof startError,"Cannot drive: the car could not be put on the start (%d)",rc);
			return startError;
		} else if (!eventReady && (fabsf(vehicleSim.spawnGroundY-routeStartY)>1.0f ||
		           !isfinite(st.y) || fabsf(st.y-vehicleSim.spawnGroundY)>1.0f || hostSimFail("height"))) {
			snprintf(startError,sizeof startError,"Cannot drive: start height differs (road %.2f, sim %.2f, car %.2f)",
			         routeStartY,vehicleSim.spawnGroundY,st.y);
			vehicleSimFree(&vehicleSim);
			return startError;
		} else {
			simDrawOffset=st.y-vehicleSim.spawnGroundY;
			race->x=st.x;race->y=st.y;race->z=st.z;race->yaw=st.yaw;race->speed=0;
			simActive=true;
			if (!demoActive) retailCamRestart();
			diagLog("PHYSICS path=vehicle_sim spawn=%.3f,%.3f,%.3f yaw=%.4f gear=%d draw_offset=%.4f tick_rate=%.1f grip_condition=%d",
			        st.x,st.y,st.z,st.yaw,(int)st.gear,simDrawOffset,vehicleSim.config.tickRate,(int)vehicleSim.config.gripCondition);
			if (!eventReady) diagLog("PHYSICS route-only start ground=%.3f",vehicleSim.spawnGroundY);
			if (ghostActive) {
				ghostLapStarted=false;
				ghostLastLaps=0;
				ghostPlayActive=false;
				if (opponentSpecCount==1 && ghostLoaded.loaded) {
					opponentSpecs[0].spawnX=st.x;
					opponentSpecs[0].spawnZ=st.z;
					opponentSpecs[0].dirX=dirX;
					opponentSpecs[0].dirZ=dirZ;
					int n=raceCarsInit(&raceCars,&vehicleSim,&vehicleContactBody,&collisionGrid,&vc,&selectedRoute,
					                   opponentSpecs,1,false);
					opponentInitialCars=n;
					opponentsActive=n>1;
					if (opponentsActive) {
						startGhostPlayback(raceCars.car[1].sim);
						diagLog("GHOST playback ready lap_ms=%ld frames=%ld",(long)ghostLoaded.header.lapTimeMs,(long)ghostLoaded.header.frameCount);
					}
				}
			} else if (demoActive || opponentSpecCount) {
				const int gridCars=opponentSpecCount+1;
				const bool gridSpread=eventReady && (eventSetup.mode==EVENT_TIMED_RUN || (eventSetup.mode==6 && eventSetup.subtype==9));
				const char *gridKind=opponentSpecCount ? aiFieldPlace(opponentSpecs,opponentSpecCount,gridSpread,&aiPath,a.x,a.z,dirX,dirZ) : "slots";
				diagLog("OPPONENT GRID kind=%s cars=%d mode=%u subtype=%u",gridKind ? gridKind : "no-ai-line",
				        gridCars,eventReady?(unsigned)eventSetup.mode:0u,eventReady?(unsigned)eventSetup.subtype:0u);
				int n=raceCarsInit(&raceCars,&vehicleSim,&vehicleContactBody,&collisionGrid,&vc,&selectedRoute,
				                   opponentSpecs,gridKind ? opponentSpecCount : 0,opponentPairs);
				aiFieldPlayer(&aiField,&raceCars);
				if (demoActive) raceCarsSetCar0Ai(&raceCars);
				/* The original AI drives them or there are none. */
				const char *brainError=aiRaceStart(&raceCars,&(AiRaceRequest){.packRoot=SD_ROOT,.sceneRoot=ASSET_ROOT,
				    .setup=eventReady?&eventSetup:NULL,.config=eventReady?&eventConfig:NULL,
				    .startDelay=(cityEvs.active || cityEvs.quickGrid)?cityEvs.rules.s.startOffset:NULL,.grid=&collisionGrid});
				if (brainError) {
					diagLog("OPPONENTS none: AI not available: %s",brainError);
					raceCarsFree(&raceCars);n=1;
				} else diagLog("OPPONENTS ai=original lap_m=%.1f notes=%s",(double)aiRaceLapLength(&raceCars),
				               aiRaceNotes()[0]?aiRaceNotes():"-");
				opponentInitialCars=n;
				opponentsActive=demoActive ? (raceCars.brain!=NULL) : (n>1);
				if (demoActive) {
					if (!opponentsActive || n!=gridCars) return "Demo AI could not start";
					demoElapsedSec=0.0f;
					retailCamRestart();
				}
				memset(opponentGateStation,0,sizeof opponentGateStation);
				for (unsigned i=0;i<3;i++)
					opponentGateDirection[i]=eventGateRouteDirection(eventConfig.gates[i],&selectedRoute,
					                                                &opponentGateStation[i]);
				const float *station=opponentGateStation;
				float first=station[1]-station[0], second=station[2]-station[0];
				if (first<0) first+=selectedRoute.length;
				if (second<0) second+=selectedRoute.length;
				opponentGatesMapped=opponentGateDirection[0] && opponentGateDirection[1] &&
				    opponentGateDirection[2] && first>0 && first<second && second<selectedRoute.length;
				diagLog("OPPONENT GATES mapped=%u directions=%d,%d,%d stations=%.3f,%.3f,%.3f",
				        opponentGatesMapped,opponentGateDirection[0],opponentGateDirection[1],
				        opponentGateDirection[2],station[0],station[1],station[2]);
				for (int i=0;i<RACE_CARS_MAX;i++) opponentTravel[i]=rankProgress[i]=0;
				opponentStateNextMs=0;rankPlayerLast=-1;
				float nearestGap=-1.0f;   /* settled distance from the player to the closest opponent (overlap check) */
				for (int i=1;i<n;i++) {
					VehicleSimState os;
					vehicleSimGetState(raceCars.car[i].sim,&os);
					const float gap=hypotf(os.x-st.x,os.z-st.z);
					if (nearestGap<0.0f || gap<nearestGap) nearestGap=gap;
				}
				diagLog("OPPONENTS cars=%d requested=%d failed=%u pairs=%d ai_path=%d driver=%s nearest_gap_m=%.1f",n,opponentSpecCount,raceCars.failures,opponentPairs,
				        aiPathReady,n>1?"ai":"none",(double)nearestGap);
			}
		}
	}
	return NULL;
}

const char *loadVehicleParamsFile(const char *path,VehicleCarParams *params,uint32_t *hash)
{
	FILE *f=fopen(path,"rb");
	if (!f) return errno==ENOENT ? "car parameter file missing" : "could not open car parameter file";
	uint8_t bytes[VEHICLE_PARAMS_BYTES];
	size_t size=fread(bytes,1,sizeof bytes,f);
	bool trailing=size==sizeof bytes && fgetc(f)!=EOF;
	bool readFailed=ferror(f);
	if (fclose(f)!=0 || readFailed) return "could not read car parameter file";
	if (size!=sizeof bytes || trailing || vehicleParamsLoad(params,bytes,(uint32_t)size)) return "invalid car parameter file";
	if (hash) *hash=assetFnv32(ASSET_FNV32_INIT,bytes,size);
	return NULL;
}

void loadOpponentPath(void)
{
	FILE *f=fopen(AP("ai_path.bin"),"rb");
	if (!f) {
		if (errno!=ENOENT) diagLog("OPPONENTS could not open ai_path.bin errno=%d",errno);
		return;
	}
	long size=fseek(f,0,SEEK_END)==0 ? ftell(f) : -1;
	uint8_t *buffer=NULL;
	if (size>0 && size<(1<<20) && fseek(f,0,SEEK_SET)==0) buffer=malloc((size_t)size);
	bool complete=buffer && fread(buffer,1,(size_t)size,f)==(size_t)size && fgetc(f)==EOF && !ferror(f);
	AiPath path={0};
	if (fclose(f)!=0 || !complete || aiPathLoadContainer(&path,buffer,(size_t)size,(uint32_t)(uintptr_t)buffer,0)<0 ||
	    path.count<=2 || !isfinite(path.lapLength) || path.lapLength<=0.0f) {
		free(buffer);
		diagLog("OPPONENTS ai_path.bin unusable");
		return;
	}
	aiPath=path;
	aiPathBuffer=buffer;
	aiPathReady=true;
}
