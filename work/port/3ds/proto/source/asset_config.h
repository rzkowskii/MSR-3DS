#ifndef MSR_ASSET_CONFIG_H
#define MSR_ASSET_CONFIG_H
/* The pack manifest (manifest.txt, and vehicle_export.txt of a shared car) and asset path building. Portable. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SD_ROOT "sdmc:/3ds/msr3ds/"
/* Size of a pack root path (SD_ROOT, a circuit sub-pack or a shared car folder). */
#define ASSET_ROOT_BYTES 128

typedef struct {
	char mesh[192];
	char circuitId[32];
	char vehicleId[32];
	char vehiclePaintSlot[4];
	char vehicleRenderModel[40];
	char vehiclePose[192];
	char vehiclePoseFnv[9];
	char vehicleMeshFnv[9], vehicleParamsFnv[9];
	char vehicleMaterialsCrc[9];
	char vehicleDriverMounts[128];
	char vehicleDriverArchive[29];
	char vehicleDriverGroup;
	char texture[192];
	char city[192];
	char cityTextureArchive[192];
	char cityCells[192];     /* city_cells=: the city's box tree sidecar (city_cells_format.h); empty: none */
	char cityPvs[192];       /* city_pvs=: the area's visibility sets (city_select.h); empty: none */
	char sky[192];
	char skyTexturePath[192];
	char fogProfile[192];
	char window[192];
	char playerWindow[192];
	char highlight[192];
	char lighting[192];
	char lamps[192];
	char steeringWheel[192];
	char secondaryWindow[192];
	char interior[192];
	char sceneVariant[6];
	char routeFnv[9], collisionFnv[9], nightManifestFnv[9];
	char skyName[8], skyCrc[9], dawnSkyCrc[9], duskSkyCrc[9];
	unsigned skyVariant;
	bool sceneHasHomeGmt;
	int sceneHomeGmt;
	int cityCutoutRef;
	bool present;
	bool cityTextureArchiveDeclared;
} AssetConfig;

/* True for a plain relative path inside a pack. */
bool validAssetRelativePath(const char *path);
/* Reads the manifest at path. NULL on success, else the reason; cfg then holds the defaults. A missing file is an error
 * only when required. magic is the header line. parsedHash (may be NULL) receives the FNV of the file. */
const char *loadAssetConfig(AssetConfig *cfg, const char *path, bool required,const char *magic,
                            uint32_t *parsedHash);
/* root + relative into out; out is empty when it does not fit. */
void assetPathFrom(const char *root,char *out,size_t size,const char *relative);
/* root + relative in one of eight rotating buffers, shared by every caller. */
const char *rootAsset(const char *root,const char *relative);

#endif
