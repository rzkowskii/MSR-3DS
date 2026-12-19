#include "main_state.h"
#include "kudos_setup.h"

/* The opponents of this session (ai_opponents.c has the rules): their cars, and the AI line for the grid. */
static RaceLoadStatus useOpponents(const char *why,bool meshReady,RaceLoadView *view,RaceLoadControl *load,
                                   const char **error)
{
	if (why) {diagLog("OPPONENTS none race=%d: %s",(int)eventSetup.raceIndex,why);return RACE_LOAD_OK;}
	if (!aiField.count) return RACE_LOAD_OK;
	loadOpponentPath();
	if (!aiPathReady) {diagLog("OPPONENTS none race=%d: ai_path.bin unusable",(int)eventSetup.raceIndex);return RACE_LOAD_OK;}
	if (meshReady) {
		const RaceLoadStatus cars=renderCarLoadRivals(&aiField,view,load,error);
		if (cars!=RACE_LOAD_OK) return cars;
	}
	opponentSpecCount=aiField.count;
	opponentPairs=aiField.pairs;
	memcpy(opponentSpecs,aiField.spec,sizeof opponentSpecs);
	if (!renderCarSetOpponents(meshReady,opponentSpecCount)) {*error="Not enough memory for the opponent cars";return RACE_LOAD_ERROR;}
	diagLog("OPPONENTS requested=%d pairs=%d ai_path=%d segments=%ld",opponentSpecCount,opponentPairs,aiPathReady,aiPathReady?(long)aiPath.count:0L);
	return RACE_LOAD_OK;
}

/* Logs the asset language that the circuit's city selects. */
static void raceLogCityLanguage(const char *circuitId)
{
	/* Lane 5.6: per-city asset language (FUN_8c015a60 city switch). Bank 2 SANFRAN, 1 LONDON, else Tokyo. */
	unsigned langBank=citytimeBankForCircuit(circuitId);
	int langCity=langBank==2?MSRC_SANFRAN:langBank==1?MSRC_LONDON:MSRC_TOKYO;
	u8 langSys=1;
	if (R_SUCCEEDED(cfguInit())) { CFGU_GetSystemLanguage(&langSys); cfguExit(); }
	diagLog("LANG city=%d console=%d asset=%d",langCity,msrLangFrom3ds(langSys),
	        msrLangForCity(langCity,msrLangFrom3ds(langSys)));
}

/* Starts audio for a race: mixer, levels, banks, city sound, engine, then radio or music. False: load cancelled. */
bool raceLoadAudio(RaceSounds *out,RaceLoadControl *load,bool audioTestRun,const char *circuitId,const char *vehicleRoot,RaceRadio *radio)
{
	/* Audio: muted by three locks (build without AUDIO_ALLOW_SOUND, any render_test.txt run, audio.cfg default) and on the
	 * NULL sink (no NDSP) unless audio.cfg says ndsp_output=1. Every buffer is hashed into the AUDIO tap lines. */
	/* UX1: interactive runs start with the runtime mute on unless the player's sound toggle is on (bottom screen). Automated
	 * runs, including QA autopilot, lock the master to 0 before audio starts. */
	diagMark("load-audio");
	memset(out,0,sizeof *out);
	out->rainBank=-1;
	const unsigned long linearBeforeAudio=linearSpaceFree();   /* audio starts after the city, car and textures: the tightest point */
	audioPlayerInit(g_assetRoot,(audioTestRun || g_qaAutopilot)?AUDIO_INIT_TEST:(g_soundOn?0u:AUDIO_INIT_MUTED));
	if (load->playerEnabled) {
		const MenusSettings settings = fsessMenuSettings(&feStore);
		audioPlayerSetRaceLevels(settings.musicVolume, settings.sfxVolume, settings.engineVolume);
	}
	audioSettingsApply("race",&feStore.profile,fsessMenuSettings(&feStore));
	diagLog("MEM audio-init linear_free before=%lu after=%lu %s",linearBeforeAudio,(unsigned long)linearSpaceFree(),audioPlayerStatus());
	if (!pollRaceLoad(load)) return false;
	out->countdownBank=eventReady && eventConfig.countdownMs
	    ? audioPlayerLoadBank("audio/sfx/COMMONBANK.mss") : -1;
	if (!pollRaceLoad(load)) return false;
	AudioCityTable cityAudio={0};
	int cityAudioRc=audioPlayerCheckCityTable(circuitId,&cityAudio);
	diagLog("AUDIO city table rc=%d layouts=%u emitters=%u bank=%u",
	        cityAudioRc,cityAudio.layoutCount,cityAudio.emitterCount,cityAudio.cityBank);
	out->cityAudioNight=-1;
	out->cityAudioGmt=0;
	/* Normal standalone and profile races use the default setup path.
	 * The port profile has no field for a player-selected home GMT offset. */
	if (readCityAudioDate(&out->cityAudioDate))
	{
		int32_t phaseGmt=0;
		int cityPhase=citytimeAudioRacePhase(&out->cityAudioDate,citytimeBankForCircuit(circuitId),citytimeHomeGmt(),&phaseGmt);
		if (cityPhase>=0)
			diagLog("CITYTIME race init phase=%d night=%d GMT=%ld",cityPhase,cityPhase==4,(long)phaseGmt);
	}
	raceLogCityLanguage(circuitId);
	if (cityAudioRc==1 && readCityAudioDate(&out->cityAudioDate))
		out->cityAudioNight=citytimeAudioRaceLayout(&out->cityAudioDate,cityAudio.cityBank,citytimeHomeGmt(),&out->cityAudioGmt);
	if (out->cityAudioNight>=0)
		diagLog("AUDIO city race layout night=%d rain=%u GMT=%ld",
		        out->cityAudioNight,eventReady?eventSetup.rain:0,(long)out->cityAudioGmt);
	if (!pollRaceLoad(load)) return false;
	if (eventReady && audioWeatherBank(eventSetup.rain)) out->rainBank=audioPlayerLoadBank(audioWeatherBank(eventSetup.rain));
	{
		char bankRel[64]={0};
		int audioEngineBank=-1,audioEngineRc=-1;
		FILE *selection=fopen(baseAsset("audio/selected_engine.txt"),"rb");
		if (selection) {
			if (fgets(bankRel,sizeof bankRel,selection)) bankRel[strcspn(bankRel,"\r\n")]=0;
			fclose(selection);
		}
		if (!pollRaceLoad(load)) return false;
		{int carSet=-1;   /* the garage car's own SoundSet bank (A2) when the pack carries it; otherwise the circuit's selector stays */
		const int own=audioPlayerEngineBankForCar(vehicleRoot,bankRel,sizeof bankRel,&carSet);
		if (carSet>=0) diagLog("AUDIO engine soundset=%d own_bank=%d bank=%s",carSet,own,bankRel);}
		if (bankRel[0]) audioEngineBank=audioPlayerLoadBank(bankRel);
		if (!pollRaceLoad(load)) return false;
		if (audioEngineBank>=0) {
			float maxRevs;memcpy(&maxRevs,(const uint8_t *)vehicleParams.def+0x38,4);   /* CARS.INI MaxRevs (0 when no carparams) */
			AudioEngineInput engineIn;audioEngineInputFromCar(800.0f,0.0f,maxRevs,(int8_t)((const uint8_t *)vehicleParams.def)[0xfe],&engineIn);
			audioEngineRc=audioPlayerEngineStart(audioEngineBank,engineIn.idleRpm,engineIn.maxRpm);
			diagLog("AUDIO engine soundPitch=%d pitch_scale=%.3f idle_rpm=%.0f max_rpm=%.0f",
			        (int)(int8_t)((const uint8_t *)vehicleParams.def)[0xfe],(double)(1.0f+(float)engineIn.pitchTrimQ8/256.0f),
			        (double)engineIn.idleRpm,(double)engineIn.maxRpm);
			diagLog("AUDIO engine layers rc=%d bank=%s%s",audioPlayerEngineLayerStatus(),bankRel,audioPlayerEngineSilentWhy());   /* rc<=0: silent, and the line says why */
		}
		if (!pollRaceLoad(load)) return false;
		/* Reserve the engine and weather first. A bank opened by the first
		 * nearby city emitter otherwise reads the SD card inside a driving tick. */
		if (out->cityAudioNight>=0) {
			const unsigned long before=linearSpaceFree();
			const int added=audioPlayerPreloadCityBanks();
			diagLog("AUDIO city preload added=%d linear_free before=%lu after=%lu",
			        added,before,(unsigned long)linearSpaceFree());
			if (!pollRaceLoad(load)) return false;
		}
		char musicRel[64]="audio/music/london_00.msa";
		selection=fopen(AP("audio/selected_music.txt"),"rb");
		if (selection) {
			char selected[64];
			if (fgets(selected,sizeof selected,selection) && strchr(selected,'\n')) {
				selected[strcspn(selected,"\r\n")]=0;
				if (strncmp(selected,"audio/music/",12)==0 && !strchr(selected+12,'/') &&
				    !strchr(selected+12,'\\') && selected[12] &&
				    strcmp(selected+12,".")!=0 && strcmp(selected+12,"..")!=0)
					snprintf(musicRel,sizeof musicRel,"%s",selected);
			}
			fclose(selection);
		}
		raceRadioSetConditions(radio,circuitId,readCityAudioDate(&out->cityAudioDate)&&citytimeAudioRaceLayout(&out->cityAudioDate,citytimeBankForCircuit(circuitId),citytimeHomeGmt(),&(int32_t){0})==1,eventReady?eventSetup.rain:0);
		{AudioCdSettings cdCfg;audioCdReadSave(&feStore.profile,&cdCfg);raceRadioConfigureStereo(radio,&cdCfg);}
		if (raceRadioStart(radio, ASSET_ROOT, SD_ROOT "radio/", (uint32_t)svcGetSystemTick())) {
			diagLog("AUDIO %s engine_bank=\"%s\" slot=%d engine_rc=%d radio_city=%u radio_station=%u",
			        audioPlayerStatus(),bankRel,audioEngineBank,audioEngineRc,(unsigned)radio->audio.rad.city,(unsigned)radio->audio.rad.stn);
		} else {
			int musicRc=audioPlayerMusicOpen(musicRel,1);
			diagLog("AUDIO %s engine_bank=\"%s\" slot=%d engine_rc=%d music_rc=%d music=\"%s\"",
			        audioPlayerStatus(),bankRel,audioEngineBank,audioEngineRc,musicRc,musicRel);
		}
		int reverbRc=audioReverbLoad(baseAsset("audio/reverb.bin"),&out->reverb);
		audioReceptionReset(&out->reception,musicLevelIndex(radio->level));
		if (reverbRc!=0)
			diagLog("AUDIO reverb rc=%d polys=%u points=%u",reverbRc,(unsigned)out->reverb.polyCount,(unsigned)out->reverb.totalPoints);
	}
	diagLog("MEM audio-loaded linear_free=%lu (banks, engine, radio prime)",(unsigned long)linearSpaceFree());
	if (!pollRaceLoad(load)) return false;
	return true;
}

/* A Timed Run over several circuits: checks every later circuit's pack, route, race file and collision grid before the
 * first one starts. */
RaceLoadStatus raceCheckLaterStages(const MenusLaunch *launch,const CityDate *sceneDate,RaceLoadControl *load,
                                           const char **error)
{
	if (launch->raceIndex>=0 && launch->circuitIndex==0 && launch->circuitCount>1) {
		const MenusEvent *e=&feFlow.pack->events[launch->raceIndex];
		for (unsigned slot=1; slot<launch->circuitCount; slot++) {
			const char *circuit=e->circuits[slot];
			const char *dir;
			MenusPackStatus packStatus=menusCircuitPackStatus(menusFindCircuit(feFlow.pack,circuit),
			    feFlow.probe,feFlow.probeUser,&dir);
			if (packStatus!=MENUS_PACK_FOUND) {
				const char *reason=menusPackStatusBlocker(packStatus);
				snprintf(stageLoadError,sizeof stageLoadError,"%s: %s",circuit,reason);
				*error=stageLoadError;
				return RACE_LOAD_ERROR;
			}
			char path[sizeof g_assetRoot + RACE_EVENT_REL_BYTES];
			static AssetConfig stageAssets;
			char stageBaseRoot[sizeof g_assetRoot], stageSceneRoot[sizeof g_assetRoot];
			char stageVehicleRoot[sizeof g_assetRoot];
			const int32_t raceHomeGmt=citytimeHomeGmt();   /* a later stage's pack must not move this race's clock */
			const char *stageError=menusVehiclePath(&feFlow,SD_ROOT,dir,"",stageBaseRoot,sizeof stageBaseRoot) ?
			    loadRaceAssets(&stageAssets,stageBaseRoot,true,circuit,sceneDate,
			                   stageSceneRoot,stageVehicleRoot,sizeof stageSceneRoot) : "Circuit pack path is too long";
			citytimeSetHomeGmt(raceHomeGmt);
			if (stageError) {
				snprintf(stageLoadError,sizeof stageLoadError,"%s: %s",circuit,stageError);
				*error=stageLoadError;
				return RACE_LOAD_ERROR;
			}
			assetPathFrom(stageSceneRoot,path,sizeof path,"selected_route.txt");
			Route route={0};
			RouteFingerprint fingerprint={0};
			bool routeOk=path[0] &&
			    routeLoadWithFingerprint(&route,path,&fingerprint,true) && fingerprint.available;
			routeFree(&route);
			if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
			if (!routeOk) {
				snprintf(stageLoadError,sizeof stageLoadError,"%s: route verification failed",circuit);
				*error=stageLoadError;
				return RACE_LOAD_ERROR;
			}
			if (stageAssets.routeFnv[0] && fingerprint.hash!=(uint32_t)strtoul(stageAssets.routeFnv,NULL,16)) {
				snprintf(stageLoadError,sizeof stageLoadError,"%s: route belongs to a different circuit pack",circuit);
				*error=stageLoadError;
				return RACE_LOAD_ERROR;
			}
			char stageFile[RACE_EVENT_REL_BYTES];
			int len=snprintf(stageFile,sizeof stageFile,"events/R%03d_C%u.bin",launch->raceIndex,slot);
			bool pathOk=len>=0 && (size_t)len<sizeof stageFile;
			if (pathOk) assetPathFrom(stageSceneRoot,path,sizeof path,stageFile);
			pathOk=pathOk && path[0];
			EventConfig config={0};
			EventSetup setup={0};
			MenusLaunch expected=*launch;
			expected.circuitIndex=slot;
			expected.laps=e->circuitLaps[slot];
			AssetPacketStatus packet=!pathOk ? ASSET_PACKET_INVALID :
			    eventReadForRoute(&config,&setup,path,&fingerprint,NULL);
			if (packet!=ASSET_PACKET_READY || !chapterPacketIdentity(&setup,&expected) ||
			    !chapterPacketRules(&config,&expected)) {
				const char *reason=packet==ASSET_PACKET_MISSING ? "race file missing" :
				    packet==ASSET_PACKET_IO ? "race file unreadable" : "race file invalid or mismatched";
				diagLog("FRONTEND preflight rejected stage=%u circuit=%s reason=%s",slot,circuit,reason);
				snprintf(stageLoadError,sizeof stageLoadError,"%s: %s",circuit,reason);
				*error=stageLoadError;
				return RACE_LOAD_ERROR;
			}
			stageError=loadRaceRoof(&stageAssets,circuit,setup.rain,stageVehicleRoot,sizeof stageVehicleRoot);
			if (stageError) {
				snprintf(stageLoadError,sizeof stageLoadError,"%s: %s",circuit,stageError);
				*error=stageLoadError;
				return RACE_LOAD_ERROR;
			}
			if (stageAssets.collisionFnv[0]) {
				const uint32_t stageHash=(uint32_t)strtoul(stageAssets.collisionFnv,NULL,16);
				CollisionGrid grid={0};
				assetPathFrom(stageSceneRoot,path,sizeof path,"selected_collision.bin");
				CollisionLoadResult result=path[0] ? collisionLoadGridMatchingWithProgress(&grid,path,&stageHash,
				    continueRaceLoad,load) : COLLISION_LOAD_INVALID;
				collisionFree(&grid);
				if (result==COLLISION_LOAD_CANCELLED) return RACE_LOAD_CANCELLED;
				if (result!=COLLISION_LOAD_OK) {
					snprintf(stageLoadError,sizeof stageLoadError,"%s: %s",circuit,collisionGridError(result));
					*error=stageLoadError;
					return RACE_LOAD_ERROR;
				}
				diagLog("COLLISION preflight stage=%u circuit=%s binding=verified hash=%08lx",
				        slot,circuit,(unsigned long)stageHash);
			}
			if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		}
	}
	return RACE_LOAD_OK;
}

/* The sky mesh and its texture (chosen by city clock when the pack has the variant). The scene fog stays in
 * raceSession: in a function of its own the console compiler inlines AP() there and warns of truncation. */
RaceLoadStatus raceLoadSky(const AssetConfig *assets,const char *skyMeshPath,RaceLoadControl *load,
    bool *cacheRangesReady,const char **error)
{
	if (assets->sky[0]) {
		const RaceLoadStatus mesh=renderCityLoadSkyMesh(skyMeshPath,load,error);
		if (mesh!=RACE_LOAD_OK) return mesh;
		char skyPath[sizeof(ASSET_ROOT) + sizeof(assets->sky)];
		assetPath(skyPath, sizeof skyPath, assets->skyTexturePath[0] ? assets->skyTexturePath : "textures/stjames_sky.tex");
		const char *skyCrc=assets->skyCrc;   /* the identity binding names the fixed sky texture of the pack only */
		{
			/* Lane 2.4: sky by city clock (retail 0x8c076a20). Optional pack files textures/sky_<SkyCPV>.tex
			 * (tools/area_sky.py --variants-city N); without the chosen file the pack's fixed sky stays. */
			CityDate skyDate;
			char skyName[8]={0};
			if (readCityAudioDate(&skyDate)) scenerySeedOnce((uint32_t)skyDate.second);
			int skyPhase=readCityAudioDate(&skyDate)?citytimeSkyChoice(&skyDate,citytimeBankForCircuit(assets->circuitId),sceneryRand,skyName):-1;
			if (skyPhase>0) {
				qaCamposeSky(skyName);   /* QA pose request: the reference's variant */
				char skyRel[40],skyAlt[sizeof skyPath];
				snprintf(skyRel,sizeof skyRel,"textures/sky_%s.tex",skyName);
				assetPath(skyAlt,sizeof skyAlt,skyRel);
				FILE *skyProbe=fopen(skyAlt,"rb");
				if (skyProbe) {fclose(skyProbe);memcpy(skyPath,skyAlt,sizeof skyPath);skyCrc=NULL;}
				diagLog("SKY choice name=%s phase=%d file=%s variant_rand=boot_second",skyName,skyPhase,skyProbe?"pack":"missing, fixed sky kept");
			}
		}
		const RaceLoadStatus texture=renderCityLoadSkyTexture(skyPath,cacheRangesReady,load,skyCrc,error);
		if (texture!=RACE_LOAD_OK) return texture;
		if (assets->skyName[0]) diagLog("SCENE sky name=%s crc=%s path=%s",assets->skyName,assets->skyCrc,skyPath);
	}
	return RACE_LOAD_OK;
}

/* Loads the Kudos scoring input of a scored event and checks a Timed Run's against its first circuit. */
void raceLoadKudos(RaceKudosInput *out,bool namedRace,const char *eventRel,uint32_t eventPacketHash,uint32_t carMeshHash,
                          bool meshOk,int benchmarkRace,const char *carId)
{
	static const char legacyKudosRel[]="selected_kudos.bin";
	const char *namedKudosPath=NULL;
	if (namedRace) {
		/* Replace the selected event's .bin extension with .kudos. */
		int stem=(int)strlen(eventRel)-4;
		snprintf(out->namedRel,sizeof out->namedRel,"%.*s.kudos",stem,eventRel);
		namedKudosPath=AP(out->namedRel);
	}
	/* Chapter packets have passed the route, identity and rule checks before city load.
	 * updateRaceObjective sets selectedEventTargetMs later, so read this launch's limit directly. */
	const bool packetReady=namedRace || eventReady;
	const bool timedScoring=namedRace && eventSetup.mode==EVENT_TIMED_RUN && feFlow.launch.timedRunLimitMs>0;
	out->timedEvent=timedScoring ? &feFlow.pack->events[feFlow.launch.raceIndex] : NULL;
	const bool hotlapScoring=eventSetup.mode==EVENT_HOTLAP && eventSetup.circuitCount==1 &&
	    eventKindSupport(&eventSetup)==EVENT_KIND_SOLO;
	const bool challengeScoring=namedRace && eventSetup.mode==EVENT_CHALLENGE && evsHandles(&eventSetup);
	KudosContext *scoring=packetReady && (hotlapScoring || timedScoring || challengeScoring) && meshOk ? &cityKudosContext : NULL;
	memset(out->packet,0,sizeof out->packet);
	KudosAssetLoad kudos=kudosContextLoadSelected(scoring,namedKudosPath,timedScoring ? NULL : AP(legacyKudosRel),
	    eventPacketHash,carMeshHash,eventConfig.targetMs,benchmarkRace>=0 ? out->packet : NULL);
	/* The pack knows every car; the race's .kudos file only the one it was built for (older packs). */
	const bool fromPack=namedRace && scoring && benchmarkRace<0 && feFlow.pack &&
	    kudosInputsSolo(feFlow.pack,carId,kudosChapterByte(eventSetup.chapter,KUDOS_CHAPTER_INDEX),(int32_t)eventConfig.targetMs,scoring);
	if (fromPack) kudos=(KudosAssetLoad){KUDOS_ASSET_READY,true};
	if (timedScoring && kudos.status==KUDOS_ASSET_READY) {
		cityKudosContext.slowMs=(cityKudosContext.slowMs/1000)*1000;
		if (cityKudosContext.chapter!=kudosChapterByte(feFlow.launch.chapter,KUDOS_CHAPTER_INDEX) ||
		    cityKudosContext.slowMs!=feFlow.timedRunDefaultMs)
			kudos.status=KUDOS_ASSET_INVALID;
	}
	if (timedScoring && feFlow.launch.circuitIndex==0) {
		timedRunSeriesScoringReady=kudos.status==KUDOS_ASSET_READY;
		if (timedRunSeriesScoringReady) {
			timedRunSeriesContext=cityKudosContext;
		}
	} else if (timedScoring && kudos.status==KUDOS_ASSET_READY &&
	           /* The car mesh differs by region (number plate); each file already binds its circuit's mesh. */
	           (!timedRunSeriesScoringReady ||
	            timedRunSeriesContext.carScale!=cityKudosContext.carScale ||
	            timedRunSeriesContext.chapterCount!=cityKudosContext.chapterCount ||
	            timedRunSeriesContext.timeAdjustment!=cityKudosContext.timeAdjustment ||
	            timedRunSeriesContext.chapterAdjustment!=cityKudosContext.chapterAdjustment)) {
		diagLog("KUDOS Timed Run scoring context differs from circuit one");
		kudos.status=KUDOS_ASSET_INVALID;
	}
	if (timedScoring && kudos.status!=KUDOS_ASSET_READY) timedRunSeriesScoringReady=false;
	if (!eventSetup.circuitIndex) cityEvs.scoreInputs=false;   /* never carry the previous race's score inputs */
	if (namedRace && meshOk && (eventSetup.mode==EVENT_ONE_ON_ONE || eventSetup.mode==EVENT_STREET_RACE)) {
		const MenusEvent *e=&feFlow.pack->events[feFlow.launch.raceIndex];
		uint8_t laps[EVENTRULES_MAX_CIRCUITS]={0};
		for (int i=0;i<e->circuitCount && i<EVENTRULES_MAX_CIRCUITS;i++)
			laps[i]=(uint8_t)(e->circuitCount==1 ? e->laps : e->circuitLaps[i]);
		KudosCars cars;
		const bool packCars=kudosInputsVersus(feFlow.pack,carId,feFlow.launch.raceIndex,&cars);
		const bool ready=evsLoadScoreInputs(&cityEvs,&eventSetup,laps,packCars ? &cars : NULL,namedKudosPath,eventPacketHash,carMeshHash);
		diagLog("KUDOS opponent inputs race=%d ready=%u source=%s car=%s",feFlow.launch.raceIndex,(unsigned)ready,packCars ? "pack" : "file",carId);
	}
	kudosRequested=kudos.status!=KUDOS_ASSET_MISSING;
	kudosReady=kudos.status==KUDOS_ASSET_READY;
	if (eventSetup.mode==EVENT_CHALLENGE) evsChallengeScoreInputs(&cityEvs,&eventSetup,kudosReady ? &cityKudosContext : NULL);
	static const char *const kudosStatus[]={"absent","invalid","io-error","ready","unused"};
	out->rel=fromPack ? "frontend.msrfe" : kudos.eventSpecific ? out->namedRel : legacyKudosRel;
	diagLog("KUDOS input path=%s status=%s car=%s",out->rel,kudosStatus[kudos.status],carId);
}

/* The player car's handling data and the opponent roster. A drive without the data is refused with the file's name. */
RaceLoadStatus raceLoadVehicleAndOpponents(const AssetConfig *assets,const char *vehicleRoot,
    bool meshOk,unsigned expectedOpponents,const char *eventRel,uint32_t *eventPacketHash,
    uint32_t *paramsHash,bool *paramsLoaded,RaceLoadView *view,RaceLoadControl *load,const char **error)
{
	static char driveError[80];
	const char *paramsError=loadVehicleParamsFile(rootAsset(vehicleRoot,"selected_carparams.bin"),&vehicleParams,paramsHash);
	*paramsLoaded=!paramsError;
	if (cityDriving && paramsError) {
		snprintf(driveError,sizeof driveError,"Cannot drive: %s (selected_carparams.bin)",paramsError);
		*error=driveError;
		return RACE_LOAD_ERROR;
	}
	if (assets->vehicleParamsFnv[0] && (!*paramsLoaded ||
	    *paramsHash != (uint32_t)strtoul(assets->vehicleParamsFnv, NULL, 16))) {
		*error = "Vehicle parameters differ from the selected pack. Re-copy the matching pack";
		return RACE_LOAD_ERROR;
	}
	if (*paramsLoaded) diagLog("PHYSICS carparams_fnv=%08lx bytes=%u",(unsigned long)*paramsHash,(unsigned)VEHICLE_PARAMS_BYTES);
	if (cityDriving) {   /* an invalid or unreadable body has already cleared cityDriving: only a missing one is left */
		if (!bodyReady) {*error="Cannot drive: car body file missing (selected_body.bin)";return RACE_LOAD_ERROR;}
		simAvailable=true;
	}
	if (frontendActive && feFlow.launch.watchDemo) {
		demoActive = true;
		const bool night = !strcmp(assets->sceneVariant,"night");
		const char *why = aiFieldLoadDemo(&aiField, SD_ROOT, ASSET_ROOT, assets->circuitId, night,
		                                 vehicleRoot, assets->vehicleId, &fePack, &demoPlan);
		const RaceLoadStatus rivals = useOpponents(why, meshOk, view, load, error);
		if (rivals != RACE_LOAD_OK) return rivals;
		/* A single-car demo is valid. Never silently drop the other cars from a larger field. */
		if (why || opponentSpecCount != demoPlan.carCount - 1) {
			*error = "Demo car or AI data is missing or invalid";
			return RACE_LOAD_ERROR;
		}
		diagLog("WATCH DEMO loaded cars=%d timeout=%.0fs source=%d index=%d viewed=%d",
		        demoPlan.carCount, (double)demoPlan.timeoutSec, demoPlan.origin, feFlow.launch.demoIndex, demoPlan.viewedCar);
		return RACE_LOAD_OK;
	} else if (frontendActive && feFlow.launch.source == MENUS_SRC_QUICK && !feFlow.launch.freeDrive &&
	           feFlow.launch.quickOppCount > 0) {
		qrBuildFieldPlan(&fePack, feFlow.launch.quickOppCar, feFlow.launch.quickOppColour,
		                 feFlow.launch.handicapSec, &qrPlan);
		CityDate clock;
		const bool night = readCityAudioDate(&clock) && aiRaceNight(&clock, assets->circuitId);
		const char *why = aiFieldLoadQuickRace(&aiField, SD_ROOT, ASSET_ROOT, assets->circuitId, night, eventSetup.rain != 0,
		                                       vehicleRoot, assets->vehicleId, &fePack, &qrPlan);
		if (!why) diagLog("QUICK RACE opponents loaded count=%d mode=%u", aiField.count, (unsigned)qrPlan.mode);
		const RaceLoadStatus rivals = useOpponents(why, meshOk, view, load, error);
		if (rivals == RACE_LOAD_OK && !opponentSpecCount) {
			*error = "Opponent AI data is not usable in this pack";
			return RACE_LOAD_ERROR;
		}
		return rivals;
	} else if (frontendActive && feFlow.launch.source == MENUS_SRC_TIMEATTACK && !feFlow.launch.freeDrive &&
	           feFlow.launch.ghostAttack && simAvailable && eventReady) {
		ghostActive = true;
		memset(&ghostLoaded, 0, sizeof ghostLoaded);
		ghostBestLapMs = 0;
		int taRace = 0;
		const MenusCircuit *mc = feFlow.launch.circuit ? menusFindCircuit(&fePack, feFlow.launch.circuit) : NULL;
		if (mc && mc->timeAttackRace >= 0) taRace = mc->timeAttackRace;
		ghostFilePath(SD_ROOT, taRace, ghostSavePath, sizeof ghostSavePath);
		if (readGhostFromDisk(&ghostLoaded, ghostSavePath) && ghostLoaded.loaded) {
			ghostBestLapMs = ghostLoaded.header.lapTimeMs;
			opponentSpecs[0] = (RaceOpponentSpec){.params = &vehicleParams, .body = &vehicleContactBody,
			    .source = RACE_INPUT_GHOST, .ident = assets->vehicleId};
			opponentSpecCount = 1;
			opponentPairs = false;
			if (!renderCarSetOpponents(meshOk, 1)) {
				*error = "Not enough memory for the ghost car";
				return RACE_LOAD_ERROR;
			}
			diagLog("GHOST loaded path=%s lap_ms=%ld", ghostSavePath, (long)ghostBestLapMs);
		} else {
			diagLog("GHOST none yet at %s (recording active)", ghostSavePath);
		}
		return RACE_LOAD_OK;
	} else if (expectedOpponents) {
		diagMark("load-opponent-roster");
		char rosterRel[RACE_EVENT_REL_BYTES+sizeof ".opponents"];
		snprintf(rosterRel,sizeof rosterRel,"%.*s.opponents",(int)strlen(eventRel)-4,eventRel);
		CityDate clock;
		const bool night=readCityAudioDate(&clock) && aiRaceNight(&clock,assets->circuitId);
		const char *why=aiFieldLoad(&aiField,&(AiFieldRequest){.packRoot=SD_ROOT,.sceneRoot=ASSET_ROOT,.rosterRel=rosterRel,
		    .eventFnv=*eventPacketHash,.expected=expectedOpponents,.circuit=assets->circuitId,
		    .night=night,.playerRoot=vehicleRoot,.playerIdent=assets->vehicleId});
		if (!why) diagLog("OPPONENT ROSTER loaded path=%s count=%d night=%d",rosterRel,aiField.count,(int)night);
		const RaceLoadStatus rivals=useOpponents(why,meshOk,view,load,error);
		/* Without the other cars such a race has no result, and the menu offered it: say so instead of running it alone. */
		if (rivals==RACE_LOAD_OK && !opponentSpecCount && aiSetupNeedsOpponents(&eventSetup)) {
			*error="Opponent data is not usable in this pack";
			return RACE_LOAD_ERROR;
		}
		return rivals;
	} else if (!frontendActive && simAvailable && eventReady) {
		return useOpponents(aiFieldLoadDeveloper(&aiField,ASSET_ROOT,&vehicleParams),meshOk,view,load,error);
	}
	return RACE_LOAD_OK;
}

/* The bottom screen and the sound toggle for this race. */
void raceOpenDashboard(RaceLoadView *loadView,bool audioTestRun,bool consoleHud,bool labRun)
{
	/* UX1: interactive runs only (no QA request file): citro2d dashboard on the bottom screen, lap clock on the top.
	 * Automated runs keep the console HUD exactly as before (their bottom-screen captures are receipts). */
	g_soundOn=CTL_SOUND_DEFAULT_ON;   /* console build: on unless the profile says the player chose off; other builds stay off */
	if (frontendActive) {
		g_soundOn=ctlSoundFromByte(feStore.settings.reserved[CTL_SETTINGS_SOUND_BYTE])!=0;
	}
	drawRaceLoad(loadView, LOAD_VIEW_READY, 0);
	g_dashUi=!audioTestRun && !consoleHud && !labRun && dash3dsOpen();
	g_dashPage=g_dashUi;
	if (g_dashUi) {
		{ MsrSettings msr; msrSettingsRead(&feStore.profile, &msr); dash3dsSetMapScaled(selectedRoute.points,selectedRoute.count,frontendActive && msr.scaleMap != 0); }
		dash3dsSetHudDir(SD_ROOT);
		menus3dsSetConsole(false);
		if (frontendActive) {
			/* The pause page art is two 256 KB SD reads (176 ms dash spike at the first pause on the console, 5 Dec log). */
			const u64 bgStarted=svcGetSystemTick();
			const bool bgResident=menus3dsPrefetchPauseBackground();
			diagLog("RESIDENCY session=%u pause_bg_ms=%.1f resident=%d",residencyClock.session,
			        (svcGetSystemTick()-bgStarted)*1000.0/SYSCLOCK_ARM11,bgResident);
		}
	}
	if (consoleHud || labRun) menus3dsSetConsole(true);
	diagLog("UX1 dashboard=%d qa_autopilot=%d manual=%d sound_toggle=%d hw_build=%d",g_dashUi,g_qaAutopilot,g_ctlCfg.manual,g_soundOn,
#ifdef MSR_HW_BUILD
	        1
#else
	        0
#endif
	        );
}
