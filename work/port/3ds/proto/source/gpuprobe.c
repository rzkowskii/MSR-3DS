#include "gpuprobe.h"
#include "diag.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define STAGE_TIMEOUT_MS 5000
#define ROOT "sdmc:/3ds/msr3ds/"
typedef struct { float x,y,z; } Pos;
typedef struct { s16 u,v; } Uv;
typedef struct { u8 r,g,b,a; } Col;
static char results[1536];static size_t resultLen;
static void note(const char *fmt,...) __attribute__((format(printf,1,2)));
static void note(const char *fmt,...)
{
    char line[200];va_list ap;va_start(ap,fmt);vsnprintf(line,sizeof line,fmt,ap);va_end(ap);
    diagLog("GPUPROBE %s",line);printf("%s\n",line);
    size_t n=strlen(line);if (resultLen+n+2<sizeof results) {memcpy(results+resultLen,line,n);resultLen+=n;results[resultLen++]='\n';results[resultLen]=0;}
}
static void writeResults(const char *verdict)
{
    FILE *f=fopen(ROOT "msr-gpuprobe.txt","wb");if (!f) return;
    fprintf(f,"MSR 3DS staged GPU probe: %s\n%s",verdict,results);fclose(f);
}
bool gpuProbeRequested(const char *markerPath){return access(markerPath,F_OK)==0;}
/* Waits for the previous frame to retire (SYNCDRAW + NONBLOCK polling). Returns elapsed ms or -1 on timeout. */
static double beginFrame(void)
{
    u64 t0=svcGetSystemTick();
    while (!C3D_FrameBegin(C3D_FRAME_SYNCDRAW|C3D_FRAME_NONBLOCK)) {
        double elapsed=(svcGetSystemTick()-t0)*1000.0/SYSCLOCK_ARM11;
        if (elapsed>STAGE_TIMEOUT_MS) return -1;
        svcSleepThread(500000);
    }
    return (svcGetSystemTick()-t0)*1000.0/SYSCLOCK_ARM11;
}
static void parkOnStall(int stage,const char *name)
{
    u32 busy=0;GSPGPU_ReadHWRegs(0x400034,&busy,4);
    note("S%d %s STALL: GPU queue did not retire in %d ms; busy register 0x400034=%08lx (bit31 P3D, bit30 PPF, bit26/27 PSC)",stage,name,STAGE_TIMEOUT_MS,(unsigned long)busy);
    diagPhase("gpuprobe-stalled");diagFlush();writeResults("STALLED");
    printf("\nGPU did not respond. Hold POWER to turn off,\nthen send the msr* files from the SD card.\n");
    for (;;) svcSleepThread(1000000000LL);
}
static bool centrePixel(u8 *r,u8 *g,u8 *b)
{
    GSPGPU_FramebufferFormat fmt=gfxGetScreenFormat(GFX_TOP);
    if (fmt!=GSP_BGR8_OES) return false;
    gfxFlushBuffers();
    u16 columns=0;   /* 400, or 800 in wide mode */
    u8 *buffer=gfxGetFramebuffer(GFX_TOP,GFX_LEFT,NULL,&columns);
    GSPGPU_InvalidateDataCache(buffer,columns*240*3);
    const u8 *p=buffer+((columns/2)*240+239-120)*3;
    *b=p[0];*g=p[1];*r=p[2];return true;
}
bool gpuProbeRun(const GpuProbeEnv *e)
{
    static const char *names[]={"clear","game-shader-empty","flat-triangle","textured-triangle","perspective-triangle"};
    const int stageCount=sizeof names/sizeof names[0];
    resultLen=0;results[0]=0;diagPhase("gpuprobe");
    bool allOk=false,texOk=false;
    C3D_Tex tex;
    Pos *pos=linearAlloc(3*sizeof(Pos));Uv *uv=linearAlloc(3*sizeof(Uv));Col *col=linearAlloc(3*sizeof(Col));
    if (!pos||!uv||!col) {note("allocation failed (linear free %lu KiB)",(unsigned long)(linearSpaceFree()/1024));goto done;}
    C3D_BufInfo bufs;BufInfo_Init(&bufs);
    if (BufInfo_Add(&bufs,pos,sizeof *pos,1,0x0)<0||BufInfo_Add(&bufs,uv,sizeof *uv,1,0x1)<0||BufInfo_Add(&bufs,col,sizeof *col,1,0x2)<0) {note("buffer setup failed");goto done;}
    texOk=C3D_TexInit(&tex,8,8,GPU_RGB565);
    if (!texOk) {note("texture allocation failed");goto done;}
    u16 *t=tex.data;for (int i=0;i<64;i++) t[i]=0x07E0; /* green */
    C3D_TexFlush(&tex);C3D_TexSetFilter(&tex,GPU_NEAREST,GPU_NEAREST);
    C3D_Mtx identity,persp,view;Mtx_Identity(&identity);
    Mtx_PerspTilt(&persp,C3D_AngleFromDegrees(62.0f),C3D_AspectRatioTop,0.5f,900.0f,false);
    Mtx_Identity(&view);Mtx_Translate(&view,0,0,-3.0f,true); /* right-handed projection as in the game: -z is forward */
    allOk=true;
    /* Display latency differs between runs and emulators, so each triangle stage is sampled after the next three
     * frames begin and passes if either sample shows the expected colour (an empty clear frame in between is a
     * different colour, so a miss cannot pass). Stages 5 and 6 are empty frames that flush the pipeline. */
    static const u8 want[5][3]={{0,0,0},{0,0,0},{255,0,0},{0,255,0},{0,0,255}};   /* S2 red, S3 green (texture), S4 blue */
    u8 sr[9]={0},sg[9]={0},sb[9]={0};bool sampled[9]={false};
    for (int stage=0;stage<=7;stage++) {
        double wait=beginFrame();
        int previous=stage?stage-1:0;
        const char *previousName=previous<stageCount?names[previous]:"flush";
        if (wait<0) parkOnStall(previous,previousName);
        if (stage>=1) note("S%d %s retired (wait %.1f ms, gpu drawing %.2f ms)",previous,previousName,wait,C3D_GetDrawingTime());
        sampled[stage]=centrePixel(&sr[stage],&sg[stage],&sb[stage]);
        if (sampled[stage]) note("frame-begin %d: centre pixel=%u,%u,%u",stage,sr[stage],sg[stage],sb[stage]);
        if (stage>=stageCount) {C3D_RenderTargetClear(e->target,C3D_CLEAR_ALL,e->clearColor,0);C3D_FrameDrawOn(e->target);C3D_FrameEnd(0);continue;} /* flush frames must still present */
        diagPhase(names[stage]);
        C3D_RenderTargetClear(e->target,C3D_CLEAR_ALL,e->clearColor,0);
        C3D_FrameDrawOn(e->target);
        if (stage>=1) {
            C3D_SetAttrInfo(e->attrs);
            C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,e->locProjection,stage==4?&persp:&identity);
            C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,e->locModelView,stage==4?&view:&identity);
            C3D_FVUnifSet(GPU_VERTEX_SHADER,e->locUvScale,1.0f/8,1.0f/8,1.0f/8,1.0f/8);
            C3D_CullFace(GPU_CULL_NONE);C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
        }
        if (stage>=2) {
            const bool textured=stage==3;
            static const Pos flat[3]={{-2,-2,-0.5f},{2,-2,-0.5f},{0,2,-0.5f}},world[3]={{-4,-3,0},{4,-3,0},{0,4,0}};
            memcpy(pos,stage==4?world:flat,sizeof flat);
            for (int i=0;i<3;i++) {uv[i]=(Uv){(s16)(i*2),(s16)(i==2?8:0)};col[i]=stage==4?(Col){0,0,255,255}:textured?(Col){255,255,255,255}:(Col){255,0,0,255};}
            GSPGPU_FlushDataCache(pos,3*sizeof(Pos));GSPGPU_FlushDataCache(uv,3*sizeof(Uv));GSPGPU_FlushDataCache(col,3*sizeof(Col));
            C3D_TexEnv *env=C3D_GetTexEnv(0);C3D_TexEnvInit(env);
            if (textured) {C3D_TexBind(0,&tex);C3D_TexEnvSrc(env,C3D_Both,GPU_TEXTURE0,GPU_PRIMARY_COLOR,0);C3D_TexEnvFunc(env,C3D_Both,GPU_MODULATE);}
            else {C3D_TexEnvSrc(env,C3D_Both,GPU_PRIMARY_COLOR,0,0);C3D_TexEnvFunc(env,C3D_Both,GPU_REPLACE);}
            C3D_SetBufInfo(&bufs);
            if (stage==e->sabotageStage) note("S%d %s: draw deliberately skipped (sabotage self-test)",stage,names[stage]);
            else C3D_DrawArrays(GPU_TRIANGLES,0,3);
        }
        C3D_FrameEnd(0);
    }
    for (int k=2;k<=4;k++) {
        bool readable=sampled[k+1]&&sampled[k+2]&&sampled[k+3],ok=!readable;
        for (int back=1;back<=3&&readable;back++) {
            int i=k+back;
            ok|=abs((int)sr[i]-want[k][0])<70&&abs((int)sg[i]-want[k][1])<70&&abs((int)sb[i]-want[k][2])<70;
        }
        allOk&=ok;
        note("S%d %s %s (expected %u,%u,%u at the screen centre)",k,names[k],!readable?"retired, framebuffer not readable so pixel check skipped":ok?"PASS":"FAIL: colour never appeared",want[k][0],want[k][1],want[k][2]);
    }
    note("%s",allOk?"ALL STAGES PASSED":"ONE OR MORE STAGES FAILED (see lines above)");
done:
    if (texOk) C3D_TexDelete(&tex);
    if (pos) linearFree(pos);
    if (uv) linearFree(uv);
    if (col) linearFree(col);
    writeResults(allOk?"PASSED":"FAILED");diagFlush();
    return allOk;
}
