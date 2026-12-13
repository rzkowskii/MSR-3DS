/* QA camera-pose request: qa_campose.h has the grammar; tools/refcap_campose_check.py checks the coordinates it relies on. */
#ifdef __3DS__
#include <3ds.h>
#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "diag.h"
#include "effects_world.h"
#include "menus_flow.h"
#include "portmath.h"
#include "qa_campose.h"
#include "render_car.h"
#include "render_city.h"

/* The picture is read from the back buffer, which holds the frame submitted two frames earlier. */
#define SETTLE_FRAMES 4

typedef struct {
	char id[49];
	float eye[3],at[3],up[3],tanX,tanY,car[12];
	bool hasCar;
	bool brake;   /* pose token brake=1: the posed car's brake pedal is held (record +0x210 = 1.0), as in every reference capture */
} Pose;

static struct {
	bool active,failed,applied,carReady,carDrawn,skip;
	bool tiled;        /* header tiles=2x2: each pose is drawn four times, one 400x240 tile of an 800x480 picture each */
	unsigned tile;     /* 0..3 row-major: t0 top-left, t1 top-right, t2 bottom-left, t3 bottom-right */
	char sdRoot[64];
	CityDate date;
	char sky[8];   /* header sky=SkyCPV: the variant the original drew (it is random in clear weather) */
	int rain,fog;  /* header rain=0..5 fog=0..2 (default 0) */
	bool skyAny,paintGiven;   /* header sky=any: the variant is random on purpose (a picture that is not compared with a reference) */
	bool hasCarName;   /* header car=NAME paint=N */
	char car[32],carSlug[64],carModel[48];
	int paint;
	unsigned carAlternatives;
	Pose *poses;
	unsigned count,index,frames,written;
} s;
static _Alignas(16) uint8_t s_record[0x508];
static VehicleSim *s_sim;   /* the sim behind s_record: the road shadow needs its hull size and record (effects_world.c) */

static void fail(const char *what,unsigned line)
{
	diagLog("CAMPOSE ERROR %s line=%u",what,line);
	s.failed=true;
}

#ifndef MSR_HW_BUILD   /* the console build never reads a request */
static bool validId(const char *id)
{
	if (!id[0] || strlen(id)>48) return false;
	for (;*id;id++) if (!isalnum((unsigned char)*id) && *id!='_' && *id!='-' && *id!='.') return false;
	return true;
}

static bool parsePose(char *line,Pose *p)
{
	static const char space[]=" \t\r\n";
	char *token=strtok(line,space);
	if (!token || !validId(token)) return false;
	snprintf(p->id,sizeof p->id,"%s",token);
	float v[23];
	unsigned n=0;
	p->brake=false;
	while ((token=strtok(NULL,space))!=NULL) {
		char *end;
		if (!strcmp(token,"brake=1") || !strcmp(token,"brake=0")) {p->brake=token[6]=='1';continue;}
		if (n==23) return false;
		v[n]=strtof(token,&end);
		if (end==token || *end || !isfinite(v[n]) || fabsf(v[n])>1.0e6f) return false;
		n++;
	}
	if (n!=11 && n!=23) return false;
	memcpy(p->eye,v,12);memcpy(p->at,v+3,12);memcpy(p->up,v+6,12);
	p->tanX=v[9];p->tanY=v[10];
	if (!(fabsf(p->tanX)>0.01f && fabsf(p->tanX)<20.0f && p->tanY>0.01f && p->tanY<20.0f)) return false;
	/* A look-at needs a direction and an up vector that is not parallel to it. */
	const float d[3]={p->at[0]-p->eye[0],p->at[1]-p->eye[1],p->at[2]-p->eye[2]};
	const float c[3]={p->up[1]*d[2]-p->up[2]*d[1],p->up[2]*d[0]-p->up[0]*d[2],p->up[0]*d[1]-p->up[1]*d[0]};
	const float dd=d[0]*d[0]+d[1]*d[1]+d[2]*d[2],uu=p->up[0]*p->up[0]+p->up[1]*p->up[1]+p->up[2]*p->up[2];
	if (!(c[0]*c[0]+c[1]*c[1]+c[2]*c[2]>1.0e-6f*dd*uu) || !(dd>1.0e-6f) || !(uu>1.0e-6f)) return false;
	p->hasCar=n==23;
	if (p->brake && !p->hasCar) return false;   /* brake=1 needs a posed car */
	if (p->hasCar) memcpy(p->car,v+11,sizeof p->car);
	return true;
}

static bool fileExists(const char *path)
{
	FILE *f=fopen(path,"rb");
	if (!f) return false;
	fclose(f);
	return true;
}

static bool rootCircuitIs(const char *circuit)
{
	char path[96],line[96],wanted[48];
	snprintf(path,sizeof path,"%smanifest.txt",s.sdRoot);
	snprintf(wanted,sizeof wanted,"circuit_id=%s",circuit);
	char *underscore=strrchr(wanted,'_');
	if (underscore>wanted+10) *underscore=' ';   /* STJAMES_27 is "STJAMES 27" in a manifest */
	FILE *f=fopen(path,"rb");
	if (!f) return false;
	bool found=false;
	while (!found && fgets(line,sizeof line,f)) {
		line[strcspn(line,"\r\n")]=0;
		found=!strcmp(line,wanted);
	}
	fclose(f);
	return found;
}

static bool parseHeader(char *line,char *assetRoot,size_t assetRootSize)
{
	static const char space[]=" \t\r\n";
	char *magic=strtok(line,space),*circuit=strtok(NULL,space);
	if (!magic || strcmp(magic,"MSRCAMPOSE1") || !circuit || !validId(circuit) || strchr(circuit,'.') ||
	    strlen(circuit)>32) return false;
	for (char *extra=strtok(NULL,space);extra;extra=strtok(NULL,space)) {
		int year,month,day,hour,minute,second=0,used=0;
		/* rtc=YYYY-MM-DDTHH:MM[:SS]: the seconds are kept (absent = 0) and reach the fog and sky lookups unrounded. */
		const bool withSeconds=sscanf(extra,"rtc=%4d-%2d-%2dT%2d:%2d:%2d%n",&year,&month,&day,&hour,&minute,&second,&used)==6 && !extra[used];
		if (withSeconds || (sscanf(extra,"rtc=%4d-%2d-%2dT%2d:%2d%n",&year,&month,&day,&hour,&minute,&used)==5 && !extra[used])) {
			if (year<1 || month<1 || month>12 || day<1 || day>31 || hour<0 || hour>23 || minute<0 || minute>59 ||
			    second<0 || second>59) return false;
			s.date=(CityDate){hour,minute,second,day,month,year};
		} else if (!strcmp(extra,"tiles=2x2")) {
			s.tiled=true;
		} else if (!strcmp(extra,"sky=any")) {
			s.skyAny=true;
		} else if (!strncmp(extra,"car=",4) && validId(extra+4) && strlen(extra+4)<sizeof s.car && !strchr(extra+4,'.')) {
			snprintf(s.car,sizeof s.car,"%s",extra+4);
			s.hasCarName=true;
		} else if (!strncmp(extra,"paint=",6) && extra[6]>='0' && extra[6]<='9' && (!extra[7] || (extra[7]>='0' && extra[7]<='9' && !extra[8]))) {
			s.paint=atoi(extra+6);
			s.paintGiven=true;
		} else if (strlen(extra)==10 && !strncmp(extra,"sky=Sky",7) && extra[7]>='1' && extra[7]<='3' &&
		           extra[8]>='1' && extra[8]<='4' && extra[9]>='1' && extra[9]<='3' && !extra[10]) {
			memcpy(s.sky,extra+4,6);
			s.sky[6]=0;
		} else if (!strncmp(extra,"rain=",5) && extra[5]>='0' && extra[5]<='5' && !extra[6]) {
			s.rain=extra[5]-'0';
		} else if (!strncmp(extra,"fog=",4) && extra[4]>='0' && extra[4]<='2' && !extra[5]) {
			s.fog=extra[4]-'0';
		} else return false;
	}
	if (s.hasCarName!=s.paintGiven) return false;   /* car= and paint= come together */
	if (!strcmp(circuit,"root")) return true;
	char path[160];
	snprintf(path,sizeof path,"%scircuits/%s/manifest.txt",s.sdRoot,circuit);
	if (fileExists(path)) {
		int n=snprintf(assetRoot,assetRootSize,"%scircuits/%s/",s.sdRoot,circuit);
		return n>0 && (size_t)n<assetRootSize;
	}
	return rootCircuitIs(circuit);
}
#endif

bool qaCamposeBoot(const char *sdRoot,char *assetRoot,size_t assetRootSize)
{
#ifdef MSR_HW_BUILD
	(void)sdRoot;(void)assetRoot;(void)assetRootSize;
	return false;
#else
	char path[96],line[512];
	snprintf(s.sdRoot,sizeof s.sdRoot,"%s",sdRoot);
	snprintf(path,sizeof path,"%sqa_campose.txt",s.sdRoot);
	FILE *f=fopen(path,"rb");
	if (!f) return false;
	s.active=true;
	s.date=(CityDate){12,0,0,15,6,2001};
	s.sky[0]=0;
	s.rain=s.fog=0;
	s.tiled=false;s.tile=0;
	s.skyAny=s.hasCarName=s.paintGiven=false;
	s.car[0]=s.carSlug[0]=s.carModel[0]=0;
	s.paint=0;
	s.carAlternatives=0;
	s.poses=calloc(QA_CAMPOSE_MAX,sizeof *s.poses);
	if (!s.poses) fail("out of memory",0);
	unsigned number=0;
	while (!s.failed && fgets(line,sizeof line,f)) {
		number++;
		if (!strchr(line,'\n') && !feof(f)) {fail("line too long",number);break;}
		if (number==1) {
			if (!parseHeader(line,assetRoot,assetRootSize)) fail("bad header or circuit not in the pack",number);
			continue;
		}
		if (line[strspn(line," \t\r\n")]==0 || line[0]=='#') continue;
		if (s.count==QA_CAMPOSE_MAX) fail("too many poses",number);
		else if (!parsePose(line,&s.poses[s.count])) fail("bad pose",number);
		else s.count++;
	}
	fclose(f);
	/* The game reads render_test.txt from the selected pack; the host harness and the runners put it in the SD root. */
	char packTest[160];
	snprintf(path,sizeof path,"%srender_test.txt",s.sdRoot);
	snprintf(packTest,sizeof packTest,"%srender_test.txt",assetRoot);
	if (fileExists(path) || fileExists(packTest)) fail("render_test.txt is present too",0);
	if (!s.failed && !s.sky[0] && !s.skyAny) fail("header has no sky=SkyCPV: the sky variant would be random (boot second) and the frame colours not comparable with a reference; name the variant the reference shows, or sky=any when no reference is involved",1);
	if (!s.failed && !s.count) fail("no poses",number);
	if (s.failed) s.count=0;
	diagLog("CAMPOSE request poses=%u root=%s rtc=%04d-%02d-%02dT%02d:%02d:%02d rain=%d fog=%d",s.count,assetRoot,
	        (int)s.date.year,(int)s.date.month,(int)s.date.day,(int)s.date.hour,(int)s.date.minute,(int)s.date.second,s.rain,s.fog);
	if (s.hasCarName) diagLog("CAMPOSE request car=%s paint=%d",s.car,s.paint);
	return true;
#endif
}

bool qaCamposeActive(void) {return s.active;}

void qaCamposeSky(char name[8])
{
	if (s.active && s.sky[0]) memcpy(name,s.sky,7);
}

int qaCamposeRain(void) {return s.active ? s.rain : 0;}
int qaCamposeFog(void) {return s.active ? s.fog : 0;}

void qaCamposeSceneDate(CityDate *date)
{
	if (s.active) *date=s.date;
}

bool qaCamposeCarRequested(void) {return s.active && s.hasCarName;}
const char *qaCamposeCarSlug(void) {return s.carSlug;}

#ifndef MSR_HW_BUILD
static int compareSlug(const void *a,const void *b) {return strcmp((const char *)a,(const char *)b);}

/* vehicles/<folder>/<region>/vehicle_export.txt names vehicle_id, vehicle_paint_slot and vehicle_render_model. */
static bool exportHolds(const char *path,const char *car,int paint,char *model,size_t modelSize)
{
	FILE *f=fopen(path,"rb");
	if (!f) return false;
	char line[256];
	bool carOk=false,paintOk=false;
	model[0]=0;
	while (fgets(line,sizeof line,f)) {
		line[strcspn(line,"\r\n")]=0;
		if (!strncmp(line,"vehicle_id=",11)) carOk=!strcmp(line+11,car);
		else if (!strncmp(line,"vehicle_paint_slot=",19)) paintOk=atoi(line+19)==paint && line[19]>='0' && line[19]<='9';
		else if (!strncmp(line,"vehicle_render_model=",21)) snprintf(model,modelSize,"%.*s",(int)modelSize-1,line+21);
	}
	fclose(f);
	return carOk && paintOk;
}
#endif

bool qaCamposeCarResolve(const char *circuitId)
{
#ifdef MSR_HW_BUILD
	(void)circuitId;
	return false;
#else
	if (!s.active || !s.hasCarName || !circuitId) return false;
	char dir[96];
	snprintf(dir,sizeof dir,"%svehicles",s.sdRoot);
	DIR *d=opendir(dir);
	enum {MAX_FOLDERS=1024,NAME=64};
	char (*names)[NAME]=d ? calloc(MAX_FOLDERS,NAME) : NULL;
	unsigned count=0;
	if (names) {
		const struct dirent *e;
		while (count<MAX_FOLDERS && (e=readdir(d))!=NULL)
			if (e->d_name[0]!='.' && strlen(e->d_name)<NAME) snprintf(names[count++],NAME,"%s",e->d_name);
	}
	if (d) closedir(d);
	if (names) qsort(names,count,NAME,compareSlug);
	unsigned matches=0;
	for (unsigned i=0;i<count;i++) {
		const MenusVehicle v={.slug=names[i],.sharedCircuit=true};
		char path[192],model[48];
		/* D38: the posed car stands for the player's: the home city's folder, the circuit's region when that has no files
		 * (the same order as main.c sharedVehicleRoot). */
		FILE *home=menusPlayerVehicleRegionPath(&v,s.sdRoot,NULL,"vehicle_export.txt",path,sizeof path) ? fopen(path,"rb") : NULL;
		if (home) fclose(home);
		else if (!menusVehicleRegionPath(&v,s.sdRoot,circuitId,"vehicle_export.txt",path,sizeof path)) continue;
		if (!exportHolds(path,s.car,s.paint,model,sizeof model)) continue;
		if (!matches++) {
			snprintf(s.carSlug,sizeof s.carSlug,"%s",names[i]);
			snprintf(s.carModel,sizeof s.carModel,"%s",model);
		}
	}
	free(names);
	s.carAlternatives=matches>1 ? matches-1 : 0;
	if (!matches) {
		diagLog("CAMPOSE ERROR car=%s paint=%d is not in the pack (no vehicles/*/<region of %s>/vehicle_export.txt has that vehicle_id and paint slot)",
		        s.car,s.paint,circuitId);
		s.failed=true;
		s.count=0;
		return false;
	}
	diagLog("CAMPOSE car=%s paint=%d folder=%s model=%s other_folders=%u (the first in sorted order is drawn)",s.car,s.paint,s.carSlug,s.carModel,s.carAlternatives);
	return true;
#endif
}

const char *qaCamposeCarVerify(const char *vehicleId,const char *paintSlot)
{
	char wanted[8];
	snprintf(wanted,sizeof wanted,"%d",s.paint);
	if (strcmp(vehicleId,s.car) || strcmp(paintSlot,wanted)) {
		diagLog("CAMPOSE ERROR the vehicle loaded from %s is %s paint %s, not car=%s paint=%d",s.carSlug,vehicleId,paintSlot,s.car,s.paint);
		s.failed=true;
		s.count=0;
		return "CAMPOSE vehicle does not match car= paint=";
	}
	return NULL;
}

/* The record of a car settled on the road under the pose, then moved to exactly the requested matrix. */
static bool buildCarRecord(const VehicleCarParams *params,const ContactBody *body,const CollisionGrid *grid,const Pose *p)
{
	if (!params || !body || !grid || !renderCarInfo().poseReady) return false;
	vehicleSimFree(s_sim);
	free(s_sim);
	s_sim=calloc(1,sizeof *s_sim);
	if (!s_sim) return false;
	VehicleSimConfig config;
	vehicleSimConfigDefault(&config);
	const bool ok=!vehicleSimInit(s_sim,params,body,grid,&config,p->car[9],p->car[11],-p->car[6],-p->car[8]);
	if (ok) {
		memcpy(s_record,s_sim->car,sizeof s_record);
		for (unsigned row=0;row<4;row++) memcpy(s_record+16*row,p->car+3*row,3*sizeof(float));
		memcpy(s_sim->car,s_record,sizeof s_record);
	} else {
		vehicleSimFree(s_sim);
		free(s_sim);
		s_sim=NULL;
	}
	return ok;
}

static void finish(void)
{
	diagLog("CAMPOSE done poses=%u written=%u",s.count,s.written);
	free(s.poses);
	s.poses=NULL;
	if (s_sim) vehicleSimFree(s_sim);
	free(s_sim);
	s_sim=NULL;
}

bool qaCamposeFrame(RenderFrame *scene,const VehicleCarParams *params,const ContactBody *body,const CollisionGrid *grid,
                    bool renderExperiment)
{
	if (!s.active) return true;
	/* A render experiment would silently change what is drawn. The game also reads one from the day/night scene folder,
	 * which is only known after the load, so the game says whether it read one. */
	if (renderExperiment && s.count) {
		fail("render_exp.txt is present too",0);
		s.count=0;
	}
	if (s.index>=s.count) {
		finish();
		return false;
	}
	const Pose *p=&s.poses[s.index];
	if (!s.applied) {
		s.applied=true;
		s.frames=0;
		renderFrameInvalidate();   /* the city visibility is kept by eye and target only; up and the angles may differ */
		s.carReady=p->hasCar && buildCarRecord(params,body,grid,p);
		s.skip=p->hasCar && !s.carReady;   /* a picture without the requested car must not count as written */
		if (s.skip) fail("could not place the car",s.index+2);
		else if (s.carReady) {
			vehicleGroundCarColour(scene->ground,s_record);   /* the road colour under the posed car */
			memcpy(s_sim->car+0x3d0,s_record+0x3d0,4);
			if (p->brake) {const float one=1.0f;memcpy(s_record+0x210,&one,4);memcpy(s_sim->car+0x210,&one,4);}   /* before effectsWorldPose: its flare fade reads it */
			renderCarPrimeLamps(s_record);   /* the brake and reverse lamps start at the record's state, not at the previous pose's fade */
		}
		if (!s.carReady) renderCarPrimeLamps(NULL);
		effectsWorldPose(p->eye,p->at,p->up,s.carReady ? s_record : NULL,s.rain,s.fog);
		char carText[256]="";
		if (s.hasCarName) snprintf(carText,sizeof carText," vehicle=%s paint=%d folder=%s model=%s",s.car,s.paint,s.carSlug,s.carModel);
		diagLog("CAMPOSE pose id=%s eye=(%.3f,%.3f,%.3f) at=(%.3f,%.3f,%.3f) up=(%.4f,%.4f,%.4f) tan=(%.5f,%.5f) car=%d mirrored=%d clock=%04d-%02d-%02dT%02d:%02d:%02d%s",
		        p->id,p->eye[0],p->eye[1],p->eye[2],p->at[0],p->at[1],p->at[2],p->up[0],p->up[1],p->up[2],
		        fabsf(p->tanX),p->tanY,s.carReady,p->tanX<0,
		        (int)s.date.year,(int)s.date.month,(int)s.date.day,(int)s.date.hour,(int)s.date.minute,(int)s.date.second,carText);
	}
	s.frames++;
	scene->eye=FVec3_New(p->eye[0],p->eye[1],p->eye[2]);
	scene->at=FVec3_New(p->at[0],p->at[1],p->at[2]);
	scene->up=FVec3_New(p->up[0],p->up[1],p->up[2]);
	scene->eye.w=scene->at.w=1.0f;
	scene->up.w=0.0f;
	/* Every frame: nothing else that sets the lens may win. */
	renderFrameSetLens(2.0f*atanf(p->tanY),fabsf(p->tanX)/p->tanY);
	renderFrameQaTile(s.tiled ? (int)s.tile : -1);   /* QA tiles: the projection the picture is DRAWN with (render_frame.c); culling keeps the full one */
	/* No HUD or dashboard, no mirror, no opponents (they have no requested pose) and nothing laid from the race's cars. */
	scene->dashboard=false;
	scene->mirror=NULL;
	scene->cars.opponentCount=0;
	scene->simPlayer=s.carReady ? s_sim : NULL;   /* the posed car's road shadow (the original draws it) */
	scene->simOpponents=NULL;
	scene->hideOwnCar=!s.carReady;
	scene->fogLevel=s.fog;
	if (s.carReady) {
		scene->cars.player=(RenderPlayerCar){.record=s_record,.x=p->car[9],.y=p->car[10],.z=p->car[11],
		    .yaw=pmAtan2f(-p->car[6],-p->car[8]),.face=vehicleGroundCarFace(scene->ground,s_record),.drawY=p->car[10]};
		scene->posedHalfX=body->extent[0];
		scene->posedHalfZ=body->extent[2];
	}
	s.carDrawn=s.carReady && renderFrameShowsCars(scene) && renderCarInfo().batches;
	return true;
}

static bool writeTopScreen(const char *path,bool mirrored)
{
	const GSPGPU_FramebufferFormat format=gfxGetScreenFormat(GFX_TOP);
	if (format!=GSP_BGR8_OES && format!=GSP_RGB565_OES) return false;
	const unsigned bpp=format==GSP_BGR8_OES ? 3 : 2;
	u8 *buffer=gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,NULL);
	GSPGPU_InvalidateDataCache(buffer,400*240*bpp);
	FILE *f=fopen(path,"wb");
	if (!f) return false;
	bool ok=fprintf(f,"P6\n400 240\n255\n")>0;
	u8 row[400*3];
	for (unsigned y=0;ok && y<240;y++) {
		for (unsigned x=0;x<400;x++) {
			const u8 *in=buffer+((mirrored ? 399-x : x)*240+239-y)*bpp;
			u8 *out=row+x*3;
			if (bpp==3) {out[0]=in[2];out[1]=in[1];out[2]=in[0];}
			else {
				const unsigned c=in[0]|((unsigned)in[1]<<8),r=c>>11,g=(c>>5)&63,b=c&31;
				out[0]=(r<<3)|(r>>2);out[1]=(g<<2)|(g>>4);out[2]=(b<<3)|(b>>2);
			}
		}
		ok=fwrite(row,3,400,f)==400;
	}
	if (fclose(f)) ok=false;
	return ok;
}

void qaCamposeCapture(void)
{
	if (!s.active || s.index>=s.count || s.frames<SETTLE_FRAMES) return;
	const Pose *p=&s.poses[s.index];
	if (!s.skip) {
		char path[128];
		if (s.tiled) snprintf(path,sizeof path,"%scampose_%s_t%u.ppm",s.sdRoot,p->id,s.tile);
		else snprintf(path,sizeof path,"%scampose_%s.ppm",s.sdRoot,p->id);
		gfxFlushBuffers();
		if (writeTopScreen(path,p->tanX<0)) {
			if (s.tiled && s.tile<3) {   /* the next tile of the same pose: the same scene, settled again */
				s.tile++;
				s.frames=0;
				return;
			}
			s.tile=0;
			s.written++;
			const CityInfo city=renderCityInfo();
			diagLog("CAMPOSE written id=%s city_corners=%u opaque_draws=%u transparent=%u car=%d",p->id,(unsigned)city.visibleOpaqueCorners,(unsigned)city.visibleOpaqueDraws,
			        (unsigned)city.visibleTransparentTriangles,s.carDrawn);
		} else fail("could not write the picture",s.index+2);
	}
	s.index++;
	s.applied=false;
}
#endif
