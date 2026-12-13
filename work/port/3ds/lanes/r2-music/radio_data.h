/* RDO1 is produced locally by builder/audio/stations.py for the supported disc.
 * All fields use little-endian integers. The 3DS is little-endian. */
#include <stdio.h>
#include <string.h>

typedef struct {
    uint16_t music;
    struct { uint16_t voice; uint8_t mode, cue; } tri[3];
    uint16_t t10, t12;
} StationSong;
typedef struct {
    char name[24];
    uint16_t voice[14];
    StationSong song[3];
} StationTable;
typedef struct {
    char magic[4];
    uint32_t bases[4];
    struct { uint16_t secs; uint8_t id, part; } gtab[249];
    int32_t voltab[256];
    uint8_t playlist[30], tmpl[14][4];
    StationTable stn[9];
} RadioData;
_Static_assert(sizeof(RadioData) == 3080, "Check RDO1 layout");
static RadioData radioData;

#define k_radio_gtab radioData.gtab
#define k_radio_voltab radioData.voltab
#define k_radio_playlist radioData.playlist
#define k_radio_tmpl radioData.tmpl
#define k_radio_stn radioData.stn

int radio_load_tables(const char *root)
{
    char path[192];
    int n = snprintf(path, sizeof path, "%stables.bin", root);
    if (n < 0 || (size_t)n >= sizeof path) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    int ok = fread(&radioData, 1, sizeof radioData, f) == sizeof radioData &&
             fgetc(f) == EOF && !ferror(f);
    fclose(f);
    if (!ok || memcmp(radioData.magic, "RDO1", 4)) return 0;
    /* Station scripts and playlist indices must match this disc revision. */
    uint32_t hash = 2166136261u;
    const unsigned char *bytes = (const unsigned char *)&radioData;
    for (size_t i = 0; i < sizeof radioData; i++)
        hash = (hash ^ bytes[i]) * 16777619u;
    return hash == 0xca74693au;
}
