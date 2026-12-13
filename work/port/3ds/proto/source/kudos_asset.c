#if !defined(__3DS__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "kudos_asset.h"
#include "asset_hash.h"
#include "kudos_setup.h"
#include "event.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static uint32_t word(const unsigned char *p)
{
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static float number(const unsigned char *p)
{
    uint32_t bits=word(p);float result;memcpy(&result,&bits,4);return result;
}
static bool matchesAsset(const char *path,size_t limit,const uint32_t *loadedHash,uint32_t expected)
{
    return loadedHash ? *loadedHash==expected : assetFileMatches(path,limit,expected);
}
static KudosAssetStatus openFailure(const char *path)
{
    if (errno!=ENOENT) return KUDOS_ASSET_IO;
    /* SDMC may decline to open a directory as a file. Confirm absence. */
    struct stat st;
#ifdef __3DS__
    int found=stat(path,&st);
#else
    int found=lstat(path,&st);
#endif
    return found!=0 && errno==ENOENT ? KUDOS_ASSET_MISSING : KUDOS_ASSET_IO;
}
static KudosAssetStatus loadContext(KudosContext *context,const char *path,const char *eventPath,
                                    const uint32_t *eventHash,const char *vehiclePath,const uint32_t *meshHash,
                                    int32_t targetMs,uint8_t *acceptedPacket)
{
    if (!path) return KUDOS_ASSET_MISSING;
    FILE *f=fopen(path,"rb");
    if (!f) return openFailure(path);
    if (!context) {
        struct stat st;
        bool regular=fstat(fileno(f),&st)==0 && S_ISREG(st.st_mode);
        return fclose(f)==0 && regular ? KUDOS_ASSET_UNUSED : KUDOS_ASSET_IO;
    }
    unsigned char bytes[KUDOS_ASSET_PACKET_BYTES];
    size_t count=fread(bytes,1,sizeof bytes,f);
    int extra=count==sizeof bytes ? fgetc(f) : EOF;
    bool readFailed=ferror(f);
    if (fclose(f)!=0 || readFailed) return KUDOS_ASSET_IO;
    if (count!=sizeof bytes || extra!=EOF || memcmp(bytes,"MSRK",4) || word(bytes+4)!=1 || word(bytes+40) ||
        word(bytes+16)!=(uint32_t)targetMs || word(bytes+20)>127 || word(bytes+24)>127) return KUDOS_ASSET_INVALID;
    KudosContext candidate;
    if (!kudosContextInit(&candidate,targetMs,kudosChapterByte((int32_t)word(bytes+20),KUDOS_CHAPTER_NUMBER),word(bytes+24),
                           number(bytes+28),number(bytes+32),number(bytes+36)) ||
        !matchesAsset(eventPath,EVENT_PACKET_V2,eventHash,word(bytes+8)) ||
        !matchesAsset(vehiclePath,ASSET_MESH_MAX_BYTES,meshHash,word(bytes+12))) return KUDOS_ASSET_INVALID;
    *context=candidate;
    if (acceptedPacket) memcpy(acceptedPacket,bytes,sizeof bytes);
    return KUDOS_ASSET_READY;
}

bool kudosContextLoad(KudosContext *context,const char *path,const char *eventPath,
                       const char *vehiclePath,int32_t targetMs)
{
    return context && loadContext(context,path,eventPath,NULL,vehiclePath,NULL,targetMs,NULL)==KUDOS_ASSET_READY;
}

bool kudosContextLoadWithMeshHash(KudosContext *context,const char *path,const char *eventPath,
                                uint32_t meshHash,int32_t targetMs)
{
    return context && loadContext(context,path,eventPath,NULL,NULL,&meshHash,targetMs,NULL)==KUDOS_ASSET_READY;
}

bool kudosContextLoadWithAssetHashes(KudosContext *context,const char *path,uint32_t eventHash,
                                    uint32_t meshHash,int32_t targetMs)
{
    return context && loadContext(context,path,NULL,&eventHash,NULL,&meshHash,targetMs,NULL)==KUDOS_ASSET_READY;
}

KudosAssetLoad kudosContextLoadSelected(KudosContext *context,const char *eventScoringPath,const char *legacyPath,
                                      uint32_t eventHash,uint32_t meshHash,int32_t targetMs,
                                      uint8_t acceptedPacket[KUDOS_ASSET_PACKET_BYTES])
{
    KudosAssetStatus status=loadContext(context,eventScoringPath,NULL,&eventHash,NULL,&meshHash,targetMs,acceptedPacket);
    if (status!=KUDOS_ASSET_MISSING) return (KudosAssetLoad){status,true};
    status=loadContext(context,legacyPath,NULL,&eventHash,NULL,&meshHash,targetMs,acceptedPacket);
    return (KudosAssetLoad){status,false};
}

bool kudosOpponentsLoad(EventRulesContext *context,const char *path,uint32_t eventHash,uint32_t meshHash,
                        unsigned opponentCount,int32_t chapter)
{
    unsigned char bytes[KUDOS_ASSET_OPPONENT_BYTES+1];
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    size_t count=fread(bytes,1,sizeof bytes,f);
    if (fclose(f)!=0 || count!=KUDOS_ASSET_OPPONENT_BYTES || memcmp(bytes,"MSRK",4) || word(bytes+4)!=2 ||
        word(bytes+8)!=eventHash || word(bytes+12)!=meshHash || word(bytes+16)!=opponentCount ||
        !opponentCount || opponentCount>5 || chapter<0 ||
        kudosChapterByte((int32_t)word(bytes+20),KUDOS_CHAPTER_NUMBER)!=chapter || word(bytes+24)>127 ||
        word(bytes+24)<word(bytes+20) || word(bytes+52)) return false;
    EventRulesContext c=*context;
    c.opponentCount=(uint8_t)opponentCount;
    c.chapter=chapter;
    c.chapterCount=(int32_t)word(bytes+24);
    c.playerScale=number(bytes+28);
    if (!(c.playerScale>=0.1f && c.playerScale<=16.0f)) return false;
    for (unsigned i=0;i<opponentCount;i++) {
        c.opponentScale[i]=number(bytes+32+4*i);
        if (!(c.opponentScale[i]>=0.1f && c.opponentScale[i]<=16.0f)) return false;
    }
    *context=c;
    return true;
}
