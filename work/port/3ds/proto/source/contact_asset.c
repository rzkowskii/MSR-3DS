#if !defined(__3DS__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "contact_asset.h"
#include "asset_hash.h"
#include "asset_packet_read.h"
#include <math.h>
#include <string.h>
static uint32_t word(const unsigned char *p)
{
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static float number(const unsigned char *p)
{
    uint32_t bits=word(p);float value;memcpy(&value,&bits,4);return value;
}
AssetPacketStatus contactBodyRead(ContactBody *out,const char *packetPath,const char *meshPath,const uint32_t *meshHash)
{
    if (!out) return ASSET_PACKET_INVALID;
    unsigned char bytes[40];
    size_t size;
    AssetPacketStatus status=assetPacketRead(packetPath,bytes,sizeof bytes,&size);
    if (status!=ASSET_PACKET_READY) return status;
    if (size!=sizeof bytes || memcmp(bytes,"MSCB",4) || word(bytes+4)!=1 || word(bytes+12)) return ASSET_PACKET_INVALID;
    ContactBody candidate;
    for (unsigned i=0;i<3;i++) {
        candidate.centre[i]=number(bytes+16+4*i);candidate.extent[i]=number(bytes+28+4*i);
        if (!isfinite(candidate.centre[i]) || fabsf(candidate.centre[i])>32 ||
            !isfinite(candidate.extent[i]) || candidate.extent[i]<0 || candidate.extent[i]>32) return ASSET_PACKET_INVALID;
    }
    if (candidate.extent[0]>=16 || candidate.extent[2]>=32 ||
        !contactLocalRectangle(candidate.local,candidate.extent[0],candidate.extent[2])) return ASSET_PACKET_INVALID;
    uint32_t expected=word(bytes+8);
    if (meshHash ? *meshHash!=expected : (!meshPath || !assetFileMatches(meshPath,ASSET_MESH_MAX_BYTES,expected)))
        return ASSET_PACKET_INVALID;
    *out=candidate;return ASSET_PACKET_READY;
}

bool contactBodyLoad(ContactBody *out,const char *packetPath,const char *meshPath)
{
    return contactBodyRead(out,packetPath,meshPath,NULL)==ASSET_PACKET_READY;
}

bool contactBodyLoadWithMeshHash(ContactBody *out,const char *packetPath,uint32_t meshHash)
{
    return contactBodyRead(out,packetPath,NULL,&meshHash)==ASSET_PACKET_READY;
}
