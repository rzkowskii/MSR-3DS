#ifndef MSR_CONTACT_ASSET_H
#define MSR_CONTACT_ASSET_H
#include "asset_packet.h"
#include "contact_geometry.h"
#include <stdint.h>
typedef struct {
    float centre[3],extent[3];
    ContactPoint local[4];
} ContactBody;
/* Owner packet v1, bound to the exact runtime vehicle mesh. */
bool contactBodyLoad(ContactBody *body,const char *packetPath,const char *meshPath);
/* meshHash is FNV-1a over the complete validated mesh file. */
bool contactBodyLoadWithMeshHash(ContactBody *body,const char *packetPath,uint32_t meshHash);
/* Use meshHash when supplied. A missing optional packet and a failed read
 * have distinct results. The body is published only when ready. */
AssetPacketStatus contactBodyRead(ContactBody *body,const char *packetPath,const char *meshPath,
                                  const uint32_t *meshHash);
#endif
