#if !defined(__3DS__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "vehicle_groundcolour.h"
#include "asset_hash.h"
#include "asset_packet_read.h"
#include <stdlib.h>
#include <string.h>

_Static_assert(sizeof(CollisionVertex)==12,"collision vertex is three packed floats");

GroundColourResult vehicleGroundGridLoadColours(VehicleGroundGrid *g,const char *path)
{
    if (!g||!g->table||!g->grid) return GROUND_COLOUR_INVALID;
    const CollisionGrid *grid=g->grid;
    FILE *file;
    AssetPacketStatus opened=assetPacketOpen(path,&file);
    if (opened!=ASSET_PACKET_READY) return opened==ASSET_PACKET_MISSING ? GROUND_COLOUR_MISSING : GROUND_COLOUR_IO;
    struct { char magic[4]; uint32_t version,vertices,colours,vertexHash,colourHash; } h;
    _Static_assert(sizeof h==24,"ground colour header");
    GroundColourResult result=GROUND_COLOUR_INVALID;
    uint8_t *colours=NULL;
    if (fread(&h,1,sizeof h,file)!=sizeof h || memcmp(h.magic,"MSGC",4) || h.version!=1 || !h.colours || h.colours>h.vertices ||
        h.vertices>32768) goto done;
    if (h.vertices!=grid->vertexCount ||
        h.vertexHash!=assetFnv32(ASSET_FNV32_INIT,grid->vertices,(size_t)grid->vertexCount*sizeof *grid->vertices)) {
        result=GROUND_COLOUR_MISMATCH;goto done;
    }
    colours=malloc((size_t)h.colours*4);
    if (!colours) {result=GROUND_COLOUR_MEMORY;goto done;}
    if (fread(colours,4,h.colours,file)!=h.colours || fgetc(file)!=EOF ||
        h.colourHash!=assetFnv32(ASSET_FNV32_INIT,colours,(size_t)h.colours*4)) goto done;
    for (uint32_t i=0;i<grid->cellCount;i++)
        for (uint32_t j=0;j<grid->cells[i].count;j++)
            for (int k=0;k<3;k++)
                if ((grid->cells[i].triangles[j].index[k]&0x7fffu)>=h.colours) {result=GROUND_COLOUR_MISMATCH;goto done;}
    result=GROUND_COLOUR_OK;
done:
    if (ferror(file)) result=GROUND_COLOUR_IO;
    if (fclose(file)!=0) result=GROUND_COLOUR_IO;
    if (result!=GROUND_COLOUR_OK) {free(colours);return result;}
    free(g->colours);g->colours=colours;
    return result;
}
