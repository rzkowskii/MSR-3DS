#include "kudos_position.h"
#include <string.h>

int32_t kudosRacePosition(const uint8_t *drivers,int32_t driverIndex,int32_t carCount)
{
    if (!drivers || driverIndex<0 || driverIndex>=carCount || carCount>6) return 0;
    int32_t position;
    memcpy(&position,drivers+(size_t)driverIndex*0x28c+0x1f4,sizeof position);
    /* The tracker only writes 0..carCount-1; anything else is an unset record. */
    return position>=0 && position<carCount ? position : 0;
}
