#include "main_state.h"

void raceLogRenderTotals(const RaceTotals *t)
{
	const CityInfo city=renderCityInfo();
	if (opponentsActive && raceCars.brain) {
		const float rate=vehicleSim.config.tickRate;
		diagLog("GRID MOTION session=%u ticks=%u hz=%.2f go=%u released=%u peak_mps=%.2f slot=%u tick=%u failures=%u",
		        residencyClock.session,raceCars.ticks,(double)rate,raceCars.goTick,raceCars.firstRunningTick,
		        (double)(sqrtf(raceCars.peakStepSquared)*rate),raceCars.peakSlot,raceCars.peakTick,raceCars.failures);
	}
	diagLog("GPU cache session=%u command_list_frames=%u heap_flush_frames=%u ranges_ready=%d",
	        residencyClock.session,t->frame.cacheCommandFrames,t->frame.cacheHeapFrames,t->frame.cacheRangesReady);
	if (t->vehicleView) diagLog("QA CHAPTER scene reduced_frames=%u",t->reducedSceneFrames);
	if (g_dashUi) {
		unsigned cached, lines;
		dash3dsMapDrawCounts(&cached,&lines);
		diagLog("DASH MAP session=%u cached_frames=%u line_frames=%u",residencyClock.session,cached,lines);
	}
	if (t->city.opaqueDraws || t->city.opaqueCulled)
		diagLog("RENDER OPAQUE session=%u draws=%llu culled=%llu corners=%llu culled_corners=%llu",
		        residencyClock.session,t->city.opaqueDraws,t->city.opaqueCulled,t->city.opaqueCorners,t->city.opaqueCulledCorners);
	if (city.batches)
		diagLog("RENDER CITY TRIM session=%u edge_chunks=%zu trimmed_corners=%llu",
		        residencyClock.session,t->city.opaqueEdgeChunks,t->city.opaqueEdgeTrimmedCorners);
	if (t->city.orderViews)
		diagLog("RENDER ORDER session=%u front_views=%u moved_draws=%llu",residencyClock.session,t->city.orderViews,
		        t->city.orderMoved);
	if (t->city.cellViews || t->city.cellFallbacks)
		diagLog("RENDER CELLS session=%u views=%u whole_material_views=%u nodes=%llu corners=%llu back_corners=%llu peak_corners=%lu outside_corners=%llu",
		        residencyClock.session,t->city.cellViews,t->city.cellFallbacks,t->city.cellNodes,t->city.cellCorners,
		        t->city.cellBackCorners,(unsigned long)t->city.cellPeakCorners,t->city.cellOutsideCorners);
	if (t->city.cellPlanned || t->city.mirrorPlanned)
		diagLog("RENDER INDEX session=%u main=%llu copied=%llu mirror=%llu mirror_copied=%llu",
		        residencyClock.session,t->city.cellPlanned,t->city.cellWritten,t->city.mirrorPlanned,t->city.mirrorWritten);
	if (city.batches)
		diagLog("RENDER CITY VIEW session=%u rebuilt_frames=%u reused_frames=%u reused_index_frames=%u",
		        residencyClock.session,t->city.cityViewRebuiltFrames,t->city.cityViewReusedFrames,t->city.transparentIndexReusedFrames);
	diagLog("RENDER STATE session=%u opaque_draws=%llu opaque_alpha_updates=%llu car_material_batches=%llu car_material_draws=%llu car_texture_binds=%llu",
	        residencyClock.session,t->city.opaqueDraws,t->city.opaqueAlphaUpdates,t->cars.materials.batches,t->cars.materials.draws,t->cars.materials.textureBinds);
	if (city.batches)
		diagLog("RENDER CITY TEXTURES session=%u opaque_binds=%llu transparent_binds=%llu opaque_submissions=%llu",
		        residencyClock.session,t->city.opaqueTextureBinds,t->city.transparentTextureBinds,t->city.opaqueSubmissions);
	diagLog("RENDER OPPONENTS session=%u eligible=%llu distance_culled=%llu frustum_culled=%llu drawn=%llu wheel_groups=%lu wheel_saved=%lu",
	        residencyClock.session,t->cars.opponentsEligible,t->cars.opponentsDistant,t->cars.opponentsOffscreen,t->cars.opponentsDrawn,
	        (unsigned long)t->cars.wheelGroups,(unsigned long)t->cars.wheelDrawsSaved);
	if (city.transparentTriangles)
		diagLog("RENDER TRANSPARENT session=%u triangles=%llu culled=%llu submissions=%llu material_runs=%llu indexed_frames=%llu",
		        residencyClock.session,t->city.transparentDraws,t->city.transparentCulled,t->city.transparentSubmissions,t->city.transparentMaterialRuns,t->city.transparentIndexedFrames);
	if (t->city.transparentSortCalls)
		diagLog("RENDER TRANSPARENT SORT session=%u candidates=%u already_ordered=%u",
		        residencyClock.session,t->city.transparentSortCalls,t->city.transparentAlreadyOrdered);
	if (t->cars.highlightBasisFrames)
		diagLog("RENDER HIGHLIGHT session=%u basis_frames=%llu eligible_corners=%llu prepared_corners=%llu submitted_corners=%llu",
		        residencyClock.session,t->cars.highlightBasisFrames,t->cars.highlightEligibleCorners,
		        t->cars.highlightPreparedCorners,t->cars.highlightSubmittedCorners);
}

/* The "#" footer lines of render_test.csv. */
void raceWriteRenderFooter(FILE *renderLog,const RaceTotals *t)
{
	diagBeginPhase("session-render-log-footer");
	if (t->eventTest) {
		fprintf(renderLog,"# completed_timing_event=%u laps=%u crossings=%u\n",cityEvent.phase==EVENT_RESULTS,cityEvent.completed,cityEvent.crossings);
		unsigned rows=eventCompletedLapRows(&cityEvent);
		for (unsigned i=0;i<rows;i++) fprintf(renderLog,"# event_lap=%u total_ms=%"PRId32" split2_ms=%"PRId32" split1_ms=%"PRId32"\n",
		    cityEvent.completed-rows+i+1,cityEvent.times[i][0],cityEvent.times[i][1],cityEvent.times[i][2]);
	}
	{
		unsigned long long physN;double physAvg,physMax;residencyPhysicsTotals(&residencyClock,&physN,&physAvg,&physMax);
		fprintf(renderLog,"# physics_path_final=%s vehicle_sim_ticks=%llu avg_ms_per_tick=%.5f max_ms_per_tick=%.5f\n",simActive?"vehicle_sim":"none",physN,physAvg,physMax);
	}
	fprintf(renderLog, "# completed_frames=%u\n", t->renderTestFrame);
	fprintf(renderLog,"# highlight_peak_groups=%"PRIu32" highlight_peak_corners=%"PRIu32"\n",t->cars.highlightPeakGroups,t->cars.highlightPeakCorners);
	fprintf(renderLog,"# highlight_basis_frames=%llu eligible_corners=%llu prepared_corners=%llu submitted_corners=%llu\n",
	        t->cars.highlightBasisFrames,t->cars.highlightEligibleCorners,t->cars.highlightPreparedCorners,t->cars.highlightSubmittedCorners);
	fprintf(renderLog, "# command_buffer_peak=%.6f\n",t->frame.commandBufferPeak);
	fprintf(renderLog, "# opaque_city_draws=%llu culled=%llu corners=%llu culled_corners=%llu\n",
	        t->city.opaqueDraws,t->city.opaqueCulled,t->city.opaqueCorners,t->city.opaqueCulledCorners);
	fprintf(renderLog, "# city_view_rebuilt_frames=%u reused_frames=%u reused_index_frames=%u\n",
	        t->city.cityViewRebuiltFrames,t->city.cityViewReusedFrames,t->city.transparentIndexReusedFrames);
	fprintf(renderLog, "# opaque_alpha_updates=%llu car_material_batches=%llu car_material_draws=%llu car_texture_binds=%llu\n",
	        t->city.opaqueAlphaUpdates,t->cars.materials.batches,t->cars.materials.draws,t->cars.materials.textureBinds);
	fprintf(renderLog, "# opponents_eligible=%llu distance_culled=%llu frustum_culled=%llu drawn=%llu\n",
	        t->cars.opponentsEligible,t->cars.opponentsDistant,t->cars.opponentsOffscreen,t->cars.opponentsDrawn);
	fprintf(renderLog, "# transparent_draws=%llu culled=%llu\n",t->city.transparentDraws,t->city.transparentCulled);
	fprintf(renderLog, "# transparent_submissions=%llu material_runs=%llu\n",t->city.transparentSubmissions,t->city.transparentMaterialRuns);
	fprintf(renderLog, "# transparent_indexed_frames=%llu\n",t->city.transparentIndexedFrames);
	fprintf(renderLog, "# framebuffer_captures=%u\n",t->framebufferCaptures);
	fprintf(renderLog, "# ground_queries=%u ground_misses=%u\n", t->groundQueries, t->groundMisses);
	fprintf(renderLog, "# wheel_matrix_max_error=%.9g wheel_travel=%.6f\n",t->cars.wheelMatrixError,t->wheelTravel);
	/* native_collision is the body the simulation collides with; rejected_edges belonged to the removed stand-in (queue C4). */
	fprintf(renderLog,"# native_collision=%u replay_lane=%.3f drive_steps=%u drive_contacts=%u rejected_edges=0\n",bodyReady,t->replayLane,t->driveSteps,t->driveContacts);
	fprintf(renderLog,"# body_requested=%u body_ready=%u queries=%u failures=%u overlap_steps=%u peak_overlap_references=%u\n",
	    bodyRequested,bodyReady,t->bodyQueries,t->bodyQueryFailures,t->bodyOverlapSteps,t->bodyPeakOverlapReferences);
	if (opponentsActive) {
		unsigned live=0;for (int i=1;i<raceCars.count;i++) live+=raceCars.car[i].live;
		fprintf(renderLog,"# opponents_final live=%u ticks=%u pair_contacts=%u rejected=%u player_pair_frames=%u\n",
		        live,raceCars.ticks,raceCars.pairContacts,raceCars.failures,raceCars.car[0].pairFrames);
	}
	fprintf(renderLog, "# drive_steps=%u drive_contacts=%u drive_misses=%u final=%.4f,%.4f,%.4f,%.4f\n",
	        t->driveSteps,t->driveContacts,t->driveMisses,t->race->x,t->race->y,t->race->z,t->race->speed);
	audioCsv=renderLog;audioPlayerLog(audioCsvLine);audioCsv=NULL;
}

/* The "#" header lines of render_test.csv and its column row. */
void raceWriteRenderHeader(FILE *renderLog,bool eventTest,bool glassTest)
{
	const CarInfo car=renderCarInfo();
	const CityInfo city=renderCityInfo();
	fprintf(renderLog,"# event_replay=%u physics_ticks_per_frame=%u scoring_verified=0 countdown_cadence_verified=0\n",eventTest,eventTest?4:1);
	fprintf(renderLog, "# collision_vertices=%"PRIu32" collision_cells=%"PRIu32"\n", collisionGrid.vertexCount, collisionGrid.cellCount);
	fprintf(renderLog, "# vehicle_parts=%u\n",car.parts);
	fprintf(renderLog,"# vehicle_lighting_corners=%"PRIu32" uv_scale=%u\n",car.lightingCorners,car.uvScale);
	fprintf(renderLog,"# camera_scenario=%s\n",glassTest?"inside_glass":"standard");
	fprintf(renderLog,"# physics_path=%s sim_available=%u sim_active=%u reason=\"%s\"\n",simActive?"vehicle_sim":"none",simAvailable,simActive,
	        simActive?"vehicle_sim":"still view");
	fprintf(renderLog,"# opponents=%d requested=%d pairs=%u ai_path=%u car_pose=%u driver=%s\n",opponentsActive?raceCars.count-1:0,opponentSpecCount,
	        opponentPairs,aiPathReady,car.poseReady,opponentSpecCount?"ai":"scripted");   /* no roster: only the scripted test input */
	fprintf(renderLog, "# transparent_city_triangles=%"PRIu32"\n",city.transparentTriangles);
	fprintf(renderLog, "# source_sky_triangles=%"PRIu32"\n",city.skyTriangles);
	fprintf(renderLog, "# source_window_triangles=%"PRIu32"\n",car.windowTriangles);
	fprintf(renderLog,"# body_highlight_triangles=%"PRIu32" strips=%"PRIu32"\n",car.highlightTriangles,car.highlightStrips);
	fprintf(renderLog, "# player_window_triangles=%"PRIu32" shade_triangles=%"PRIu32" tint_level=%u lighting=ffffff distance_profile=preview\n",
	        car.playerWindowTriangles,car.shadeTriangles,car.windowTintLevel);
	fprintf(renderLog, "# MSR render replay %s; batches=%"PRIu32" corners=%"PRIu32" linear_free=%"PRIu32"\n",
	        MSR_BUILD_ID, city.batches, city.corners, linearSpaceFree());
	fprintf(renderLog, "frame,dt_ms,angle,linear_free,route_distance,x,y,z,speed,contacts,wheel_travel,wheel_steer\n");
}

/* F3: the sub-stage times (ms) of the ticks of one frame. A frame whose sim stage sums over 20 ms logs one line; the
 * host may lower the limit with MSR_SIMHITCH_MS (the console has no environment) so a test can force the line. */
double simSub[SIMSUB_COUNT];

void raceSimHitchReport(unsigned frame,long clock)
{
	static double limitMs=-1.0;
	if (limitMs<0.0) {
		const char *e=getenv("MSR_SIMHITCH_MS");
		limitMs=e ? atof(e) : 20.0;
		if (limitMs<0.0) limitMs=20.0;
	}
	double sum=0.0;
	for (int i=0;i<SIMSUB_COUNT;i++) sum+=simSub[i];
	if (sum>limitMs)
		diagLog("SIMHITCH frame=%u clock=%ld begin=%.1f vehicle=%.1f sounds=%.1f camera=%.1f engine=%.1f opp=%.1f effects=%.1f rules=%.1f (vehicle includes sounds, camera, engine, opp)",
		        frame,clock,simSub[SIMSUB_BEGIN],simSub[SIMSUB_VEHICLE],simSub[SIMSUB_SOUNDS],simSub[SIMSUB_CAMERA],simSub[SIMSUB_ENGINE],
		        simSub[SIMSUB_OPPSOUND],simSub[SIMSUB_EFFECTS],simSub[SIMSUB_RULES]);
	memset(simSub,0,sizeof simSub);
}
