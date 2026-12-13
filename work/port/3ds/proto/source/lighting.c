#include "lighting.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

void lightingDirection(uint8_t index,float normal[3])
{
    float angle=(index>>4)*0.3838750123977661f;
    normal[0]=cosf(angle);normal[1]=(index&15)*0.125f-1.0f;normal[2]=sinf(angle);
    if (normal[1]!=0) {
        /* The original uses this ratio, not its square root. Do not normalize. */
        float scale=(1.0f-normal[1]*normal[1])/(normal[0]*normal[0]+normal[2]*normal[2]);
        normal[0]*=scale;normal[2]*=scale;
    }
}
bool lightingBuild(const float directions[256][3],const float transform[16],const float worldLight[3],float table[256])
{
    float length=sqrtf(worldLight[0]*worldLight[0]+worldLight[1]*worldLight[1]+worldLight[2]*worldLight[2]);
    if (!isfinite(length) || length<1e-12f) return false;
    float light[3]={worldLight[0]/length,worldLight[1]/length,worldLight[2]/length},local[3];
    for (unsigned i=0;i<3;i++) {
        local[i]=(transform[i*4]*light[0]+transform[i*4+1]*light[1]+transform[i*4+2]*light[2])*0.45f;
        if (!isfinite(local[i])) return false;
    }
    for (unsigned i=0;i<256;i++) {
        float value=directions[i][1]*local[1];
        value+=directions[i][0]*local[0];value+=directions[i][2]*local[2];value+=0.55f;
        table[i]=value>1.0f ? 1.0f : value;
    }
    return true;
}
void lightingFree(VehicleLighting *lighting)
{free(lighting->corners);lighting->corners=NULL;lighting->count=0;lighting->uvFactor=0;}
bool lightingLoad(VehicleLighting *lighting,const char *path,uint32_t expectedCorners)
{
    struct {char magic[4];uint16_t version,stride;uint32_t count,reserved;} h;
    _Static_assert(sizeof(h)==16,"vehicle lighting header");
    _Static_assert(sizeof(VehicleLightCorner)==12,"vehicle lighting corner");
    FILE *f=fopen(path,"rb");if (!f) return false;
    bool ok=fread(&h,sizeof h,1,f)==1 && !memcmp(h.magic,"MSVL",4) && (h.version==1 || h.version==2) && h.stride==12 &&
        !h.reserved && h.count==expectedCorners && h.count && h.count<=60000;
    VehicleLightCorner *corners=ok ? malloc(h.count*sizeof(*corners)) : NULL;
    ok=ok && corners && fread(corners,sizeof(*corners),h.count,f)==h.count && fgetc(f)==EOF && !ferror(f);
    fclose(f);
    uint32_t uvFactor=ok && h.version==2 ? 2048 : 4096;
    float uvMin=-32768.0f/uvFactor, uvMax=32767.0f/uvFactor;
    for (uint32_t i=0;ok && i<h.count;i++) {
        VehicleLightCorner c=corners[i];
        ok=c.index<=256 && isfinite(c.u) && isfinite(c.v) && c.u>=uvMin && c.u<=uvMax &&
            1-c.v>=uvMin && 1-c.v<=uvMax;
    }
    if (!ok) {free(corners);return false;}
    lightingFree(lighting);lighting->corners=corners;lighting->count=h.count;lighting->uvFactor=uvFactor;
    for (unsigned i=0;i<256;i++) lightingDirection(i,lighting->directions[i]);
    return true;
}
void lightingTint(uint32_t face,const uint8_t values[257],uint8_t rgb[257][3])
{
    unsigned channel[3]={(face>>16)&255,(face>>8)&255,face&255};
    for (unsigned i=0;i<256;i++)
        for (unsigned c=0;c<3;c++) rgb[i][c]=(uint8_t)((channel[c]*values[i]+127)/255);
    for (unsigned c=0;c<3;c++) rgb[256][c]=values[256];
}
uint32_t lightingWheelFace(uint32_t face,float side)
{
    if (!(side>0)) side=0;
    if (side>1) side=1;
    uint32_t out=0;
    for (unsigned shift=0;shift<32;shift+=8) out|=(uint32_t)((float)((face>>shift)&255)*side)<<shift;
    return out;
}
uint32_t lightingDiscFace(uint32_t wheelFace,float heat)
{
    float glow=heat*60.0f;
    if (!(glow>0)) glow=0;
    if (glow>255) glow=255;
    int red=(int)((wheelFace>>16)&255)+(int)glow,green=(int)((wheelFace>>8)&255),blue=(int)(wheelFace&255),over=0;
    if (red>255) {over=red-255;red=255;}
    green=green>over ? green-over : 0;
    blue=blue>over ? blue-over : 0;
    return (wheelFace&0xff000000u)|(uint32_t)(red>>1)<<16|(uint32_t)(green>>1)<<8|(uint32_t)(blue>>1);
}
uint32_t lightingPlateFace(uint32_t face,bool night)
{
    if (!night) return face;
    uint32_t out=face&0xff000000u;
    for (unsigned shift=0;shift<24;shift+=8) {
        uint32_t c=(face>>shift)&255;
        out|=(c>0xbf ? 255u : c+0x40)<<shift;
    }
    return out;
}
uint32_t lightingDriverFace(uint32_t face,unsigned roof)
{
    const uint32_t take=roof ? 0x50 : 0x40;
    uint32_t out=face&0xff000000u;
    for (unsigned shift=0;shift<24;shift+=8) {
        uint32_t c=(face>>shift)&255;
        out|=(c>take ? c-take : 0u)<<shift;
    }
    return out;
}
bool lightingPlateLoad(const char *path,uint32_t corners,LightingSpan *plate)
{
    *plate=(LightingSpan){0,0};
    FILE *f=fopen(path,"rb");if (!f) return false;
    char text[48];
    size_t n=fread(text,1,sizeof text-1,f);
    fclose(f);
    text[n]=0;
    unsigned long first,count;
    int used=0;
    if (sscanf(text,"MSRNP1 %lu %lu%n",&first,&count,&used)!=2 || strcmp(text+used,"\n") ||
        !count || count%3 || first%3 || first>corners || count>corners-first) return false;
    *plate=(LightingSpan){(uint32_t)first,(uint32_t)count};
    return true;
}
static void tintSpan(const VehicleLighting *lighting,const uint8_t values[257],uint32_t face,LightingSpan span,uint8_t (*rgba)[4])
{
    if (span.first>lighting->count || span.count>lighting->count-span.first) return;
    const unsigned channel[3]={(face>>16)&255,(face>>8)&255,face&255};
    for (uint32_t i=span.first;i<span.first+span.count;i++) {
        const uint32_t id=lighting->corners[i].index;
        for (unsigned c=0;c<3;c++) rgba[i][c]=id<256 ? (uint8_t)((channel[c]*values[id]+127)/255) : values[256];
        rgba[i][3]=255;
    }
}
void lightingCarParts(const VehicleLighting *lighting,const uint8_t values[257],uint32_t face,const float side[2],const uint8_t *car,
                      const LightingSpan part[12],LightingSpan plate,bool night,uint8_t (*rgba)[4])
{
    /* The original sets the plate node unlit (0x8c033d38:220) and draws it flat: car+0x3d0 by day, the saturating +0x40
     * by night (0x8c0371c4:1745-1770); the directional values never touch it (qa/evidence/E123-e120-sceptic.md, 2A). */
    if (plate.count && plate.first<=lighting->count && plate.count<=lighting->count-plate.first) {
        const uint32_t flat=lightingPlateFace(face,night);
        for (uint32_t i=plate.first;i<plate.first+plate.count;i++) {
            rgba[i][0]=(flat>>16)&255;rgba[i][1]=(flat>>8)&255;rgba[i][2]=flat&255;rgba[i][3]=255;
        }
    }
    for (unsigned i=0;i<12;i++) {
        if (!part[i].count) continue;
        const unsigned k=i&3;
        uint32_t colour=lightingWheelFace(face,side[k&1]);
        if (i>=4 && i<8) {
            float heat=0;
            if (car) memcpy(&heat,car+0x5c+0x6c*k+0x68,sizeof heat);
            colour=lightingDiscFace(colour,heat);
        }
        tintSpan(lighting,values,colour,part[i],rgba);
    }
}
