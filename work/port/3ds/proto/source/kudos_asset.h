#ifndef MSR_KUDOS_ASSET_H
#define MSR_KUDOS_ASSET_H
#include "kudos.h"
#include "eventrules.h"

typedef enum {
    KUDOS_ASSET_MISSING, KUDOS_ASSET_INVALID, KUDOS_ASSET_IO, KUDOS_ASSET_READY, KUDOS_ASSET_UNUSED
} KudosAssetStatus;
typedef struct { KudosAssetStatus status; bool eventSpecific; } KudosAssetLoad;
#define KUDOS_ASSET_PACKET_BYTES 44

bool kudosContextLoad(KudosContext *context,const char *path,const char *eventPath,
                       const char *vehiclePath,int32_t targetMs);
/* meshHash is FNV-1a over the complete validated mesh file. */
bool kudosContextLoadWithMeshHash(KudosContext *context,const char *path,const char *eventPath,
                                uint32_t meshHash,int32_t targetMs);
/* Both fingerprints come from the event and mesh accepted for this session. */
bool kudosContextLoadWithAssetHashes(KudosContext *context,const char *path,uint32_t eventHash,
                                    uint32_t meshHash,int32_t targetMs);
/* An absent eventScoringPath may fall back to legacyPath. A NULL context checks
 * which input is present without accepting it for scoring. When supplied,
 * acceptedPacket receives the exact packet only on success. */
KudosAssetLoad kudosContextLoadSelected(KudosContext *context,const char *eventScoringPath,const char *legacyPath,
                                      uint32_t eventHash,uint32_t meshHash,int32_t targetMs,
                                      uint8_t acceptedPacket[KUDOS_ASSET_PACKET_BYTES]);
/* MSRK v2, 56 bytes: score inputs of a STREET RACE or ONE ON ONE (car Scale of
 * the player and of every opponent), bound to the event and the player's mesh.
 * On success sets opponentCount/Scale, chapter, chapterCount and playerScale.
 * `chapter` is the stored stage byte (kudos_setup.h); the file word +20 is the 1-based
 * chapter number, byte + 1, and is compared through kudosChapterByte. */
#define KUDOS_ASSET_OPPONENT_BYTES 56
#define KUDOS_ASSET_RIVALS 5
/* The car data such a score reads; kudos_inputs.h takes it from the frontend pack. */
typedef struct { float player, rival[KUDOS_ASSET_RIVALS]; int rivals, chapterCount; } KudosCars;
bool kudosOpponentsLoad(EventRulesContext *context,const char *path,uint32_t eventHash,uint32_t meshHash,
                        unsigned opponentCount,int32_t chapter);
#endif
