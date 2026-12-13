/* asset_config.c: see asset_config.h. */
#include "asset_config.h"
#include "asset_hash.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_MESH "models/vehicle.msh"
#define DEFAULT_TEX "textures/texture.tex"

bool validAssetRelativePath(const char *path)
{
	/* The manifest is a local data contract, not a general SD file browser. */
	return path[0] != '\0' && path[0] != '/' && strstr(path, "..") == NULL &&
	       strchr(path, ':') == NULL && strlen(path) < sizeof(((AssetConfig *)0)->mesh);
}

static void setAssetDefaults(AssetConfig *cfg)
{
	strncpy(cfg->mesh, DEFAULT_MESH, sizeof(cfg->mesh) - 1);
	strncpy(cfg->texture, DEFAULT_TEX, sizeof(cfg->texture) - 1);
	cfg->mesh[sizeof(cfg->mesh) - 1] = '\0';
	cfg->circuitId[0] = '\0';
	cfg->vehicleId[0] = '\0';
	cfg->vehiclePaintSlot[0] = '\0';
	cfg->vehicleRenderModel[0] = '\0';
	cfg->vehiclePose[0] = '\0';
	cfg->vehiclePoseFnv[0] = '\0';
	cfg->vehicleMeshFnv[0] = cfg->vehicleParamsFnv[0] = '\0';
	cfg->vehicleMaterialsCrc[0] = '\0';
	cfg->vehicleDriverMounts[0] = '\0';
	cfg->vehicleDriverArchive[0] = '\0';
	cfg->vehicleDriverGroup = '\0';
	cfg->texture[sizeof(cfg->texture) - 1] = '\0';
	cfg->city[0] = '\0';
	cfg->cityTextureArchive[0] = '\0';
	cfg->cityCells[0] = '\0';
	cfg->sky[0] = '\0';
	cfg->skyTexturePath[0] = '\0';
	cfg->fogProfile[0] = '\0';
	cfg->window[0] = '\0';
	cfg->playerWindow[0] = '\0';
	cfg->highlight[0] = '\0';
	cfg->lighting[0] = '\0';
	cfg->lamps[0] = '\0';
	cfg->steeringWheel[0] = '\0';
	cfg->secondaryWindow[0] = '\0';
	cfg->interior[0] = '\0';
	cfg->sceneVariant[0] = '\0';
	cfg->routeFnv[0] = cfg->collisionFnv[0] = '\0';
	cfg->nightManifestFnv[0] = '\0';
	cfg->skyName[0] = cfg->skyCrc[0] = cfg->dawnSkyCrc[0] = cfg->duskSkyCrc[0] = '\0';
	cfg->skyVariant = 0;
	cfg->sceneHasHomeGmt = false;
	cfg->sceneHomeGmt = 0;
	cfg->cityCutoutRef = -1;
	cfg->present = false;
	cfg->cityTextureArchiveDeclared = false;
}

/* Legacy standalone sessions can run without a manifest. Menu-launched races require one. */
const char *loadAssetConfig(AssetConfig *cfg, const char *path, bool required,const char *magic,
                                   uint32_t *parsedHash)
{
	setAssetDefaults(cfg);
	FILE *f = fopen(path, "rb");
	if (!f) {
		if (errno != ENOENT) return "Could not open asset manifest";
		return required ? "Selected circuit pack manifest is missing" : NULL;
	}
	const struct { const char *name; char *path; } fields[] = {
		{"vehicle", cfg->mesh}, {"texture", cfg->texture}, {"city", cfg->city},
		{"city_texture_archive", cfg->cityTextureArchive}, {"sky", cfg->sky},
		{"city_cells", cfg->cityCells}, {"city_pvs", cfg->cityPvs},
		{"sky_texture", cfg->skyTexturePath}, {"scene_fog", cfg->fogProfile},
		{"window", cfg->window}, {"player_window", cfg->playerWindow},
		{"highlight", cfg->highlight}, {"lighting", cfg->lighting}, {"vehicle_pose", cfg->vehiclePose},
		{"vehicle_lamps", cfg->lamps},
		{"steering_wheel", cfg->steeringWheel},
		{"secondary_window", cfg->secondaryWindow},
		{"vehicle_interior", cfg->interior},
	};
	const char *error = NULL;
	bool headerSeen = false;
	uint32_t hash = ASSET_FNV32_INIT;
	char line[256];
	for (;;) {
		size_t length = 0;
		int ch;
		while ((ch = fgetc(f)) != EOF && ch != '\n') {
			if (ch == '\0' || length == sizeof line - 1) {
				error = "Invalid asset manifest line";
				break;
			}
			line[length++] = (char)ch;
		}
		if (error || (ch == EOF && length == 0)) break;
		if (parsedHash) {
			hash = assetFnv32(hash, line, length);
			if (ch == '\n') hash = assetFnv32(hash, "\n", 1);
		}
		if (length && line[length - 1] == '\r') length--;
		line[length] = '\0';
		if (strchr(line, '\r')) {
			error = "Invalid asset manifest line";
			break;
		}
		char *p = line;
		while (*p == ' ' || *p == '\t') p++;
		if (*p == '#' || *p == '\0') continue;
		if (!headerSeen) {
			if (strcmp(p, magic)) {
				error = "Invalid asset manifest header";
				break;
			}
			headerSeen = true;
			continue;
		}
		char *eq = strchr(p, '=');
		if (!eq || eq == p) {
			error = "Invalid asset manifest entry";
			break;
		}
		*eq++ = '\0';
		char *end = eq + strlen(eq);
		while (end > eq && (end[-1] == ' ' || end[-1] == '\t'))
			*--end = '\0';
		if (!strcmp(p, "scene_variant")) {
			if (strcmp(magic, "MSR3") || cfg->sceneVariant[0] || (strcmp(eq, "day") && strcmp(eq, "night"))) {
				error = "Invalid or duplicate scene variant";
				break;
			}
			memcpy(cfg->sceneVariant, eq, strlen(eq) + 1);
			continue;
		}
		if (!strcmp(p, "scene_home_gmt")) {
			char *tail;
			long offset = strtol(eq, &tail, 10);
			if (strcmp(magic, "MSR3") || cfg->sceneHasHomeGmt || tail == eq || *tail ||
			    (*eq != '-' && (*eq < '0' || *eq > '9')) || offset < -12 || offset > 14) {
				error = "Invalid or duplicate scene home GMT";
				break;
			}
			cfg->sceneHasHomeGmt = true;
			cfg->sceneHomeGmt = (int)offset;
			continue;
		}
		if (!strcmp(p, "scene_sky_variant")) {
			if (strcmp(magic, "MSR3") || cfg->skyVariant || strlen(eq) != 1 || *eq < '1' || *eq > '3') {
				error = "Invalid or duplicate scene sky variant";
				break;
			}
			cfg->skyVariant = (unsigned)(*eq - '0');
			continue;
		}
		char *fingerprint = !strcmp(p, "route_fnv") ? cfg->routeFnv :
		                    !strcmp(p, "collision_fnv") ? cfg->collisionFnv :
		                    !strcmp(p, "night_manifest_fnv") ? cfg->nightManifestFnv :
		                    !strcmp(p, "sky_crc") ? cfg->skyCrc :
		                    !strcmp(p, "sky_dawn_crc") ? cfg->dawnSkyCrc :
		                    !strcmp(p, "sky_dusk_crc") ? cfg->duskSkyCrc : NULL;
		if (fingerprint) {
			if (strcmp(magic, "MSR3") || *fingerprint || strlen(eq) != 8 ||
			    strspn(eq, "0123456789abcdef") != 8) {
				error = "Invalid or duplicate asset fingerprint";
				break;
			}
			memcpy(fingerprint, eq, 9);
			continue;
		}
		if (!strcmp(p, "city_cutout_ref")) {
			const size_t n = strspn(eq, "0123456789");
			if (cfg->cityCutoutRef >= 0 || !n || n > 3 || eq[n] || atoi(eq) > 255) {
				error = "Invalid or duplicate city cutout reference";
				break;
			}
			cfg->cityCutoutRef = atoi(eq);
			continue;
		}
		if (!strcmp(p, "circuit_id")) {
			size_t n = strspn(eq, "ABCDEFGHIJKLMNOPQRSTUVWXYZ");
			if (cfg->circuitId[0] || !n || n + 3 >= sizeof cfg->circuitId ||
			    eq[n] != ' ' || strspn(eq + n + 1, "0123456789") != 2 || eq[n + 3]) {
				error = "Invalid or duplicate circuit identifier";
				break;
			}
			memcpy(cfg->circuitId, eq, n + 4);
			continue;
		}
		char *vehicleFnv = !strcmp(p, "vehicle_mesh_fnv") ? cfg->vehicleMeshFnv :
		                   !strcmp(p, "vehicle_params_fnv") ? cfg->vehicleParamsFnv :
		                   !strcmp(p, "vehicle_pose_fnv") ? cfg->vehiclePoseFnv :
		                   !strcmp(p, "vehicle_materials_crc") ? cfg->vehicleMaterialsCrc : NULL;
		if (vehicleFnv) {
			if (*vehicleFnv || strlen(eq) != 8 || strspn(eq, "0123456789abcdef") != 8) {
				error = "Invalid or duplicate vehicle fingerprint";
				break;
			}
			memcpy(vehicleFnv, eq, 9);
			continue;
		}
		if (!strcmp(p, "vehicle_driver_archive")) {
			size_t n = strspn(eq, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
			if (cfg->vehicleDriverArchive[0] || !n || n > 24 || strcmp(eq + n, ".DRV")) {
				error = "Invalid or duplicate vehicle driver archive";
				break;
			}
			memcpy(cfg->vehicleDriverArchive, eq, n + sizeof ".DRV");
			continue;
		}
		if (!strcmp(p, "vehicle_driver_group")) {
			if (cfg->vehicleDriverGroup || eq[0] < '0' || eq[0] > '5' || eq[1]) {
				error = "Invalid or duplicate vehicle driver group";
				break;
			}
			cfg->vehicleDriverGroup = eq[0];
			continue;
		}
		if (!strcmp(p, "vehicle_driver_mounts")) {
			float v[6];
			int consumed = 0;
			size_t n = strlen(eq);
			if (cfg->vehicleDriverMounts[0] || n < 3 || n >= sizeof cfg->vehicleDriverMounts ||
			    (eq[0] != '0' && eq[0] != '1') || eq[1] != ' ' ||
			    sscanf(eq + 2, "%f %f %f %f %f %f%n", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &consumed) != 6 ||
			    (size_t)consumed + 2 != n ||
			    !isfinite(v[0]) || !isfinite(v[1]) || !isfinite(v[2]) ||
			    !isfinite(v[3]) || !isfinite(v[4]) || !isfinite(v[5])) {
				error = "Invalid or duplicate vehicle driver mounts";
				break;
			}
			memcpy(cfg->vehicleDriverMounts, eq, n + 1);
			continue;
		}
		if (!strcmp(p, "vehicle_id")) {
			size_t n = strspn(eq, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
			if (cfg->vehicleId[0] || !n || n >= sizeof cfg->vehicleId || eq[n]) {
				error = "Invalid or duplicate vehicle identifier";
				break;
			}
			memcpy(cfg->vehicleId, eq, n + 1);
			continue;
		}
		if (!strcmp(p, "vehicle_paint_slot")) {
			size_t n = strspn(eq, "0123456789");
			if (cfg->vehiclePaintSlot[0] || !n || n >= sizeof cfg->vehiclePaintSlot || eq[n]) {
				error = "Invalid or duplicate vehicle paint slot";
				break;
			}
			memcpy(cfg->vehiclePaintSlot, eq, n + 1);
			continue;
		}
		if (!strcmp(p, "vehicle_render_model")) {
			size_t n = strspn(eq, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
			const char *suffix = eq + n;
			if (cfg->vehicleRenderModel[0] || !n || n > 31 ||
			    (strcmp(suffix, ".NRM_FEC") && strcmp(suffix, ".HRD_FEC") && strcmp(suffix, ".SFT_FEC") &&
			     strcmp(suffix, ".NRM_CTH") && strcmp(suffix, ".HRD_CTH") && strcmp(suffix, ".SFT_CTH") &&
			     strcmp(suffix, ".NRM_RAC") && strcmp(suffix, ".HRD_RAC") && strcmp(suffix, ".SFT_RAC"))) {
				error = "Invalid or duplicate vehicle render model";
				break;
			}
			memcpy(cfg->vehicleRenderModel, eq, n + sizeof ".HRD_FEC");
			continue;
		}
		for (size_t i = 0; i < sizeof fields / sizeof fields[0]; i++) {
			if (strcmp(p, fields[i].name)) continue;
			if (!validAssetRelativePath(eq)) {
				error = "Invalid asset manifest path";
				break;
			}
			if (fields[i].path == cfg->cityTextureArchive) {
				if (cfg->cityTextureArchiveDeclared) {
					error = "Duplicate city texture archive entry";
					break;
				}
				cfg->cityTextureArchiveDeclared = true;
			}
			if (fields[i].path == cfg->fogProfile && cfg->fogProfile[0]) {
				error = "Duplicate scene fog entry";
				break;
			}
			memcpy(fields[i].path, eq, strlen(eq) + 1);
			break;
		}
		if (error) break;
	}
	bool readFailed = ferror(f);
	if (fclose(f) != 0 || readFailed) error = "Could not read asset manifest";
	if (!error && !headerSeen) error = "Invalid asset manifest header";
	if (!error && ((!!cfg->routeFnv[0] != !!cfg->collisionFnv[0]) ||
	               (cfg->routeFnv[0] && !cfg->circuitId[0])))
		error = "Incomplete circuit fingerprint";
	if (!error && cfg->sceneVariant[0] && (!cfg->routeFnv[0] || !cfg->city[0] || !cfg->sky[0]))
		error = "Scene variant requires route, collision, city and sky";
	if (!error && (cfg->sceneHasHomeGmt != (cfg->nightManifestFnv[0] != '\0') ||
	               (cfg->sceneHasHomeGmt && strcmp(cfg->sceneVariant, "day"))))
		error = "Incomplete automatic scene declaration";
	bool twilight = cfg->sceneHasHomeGmt && cfg->skyVariant;
	if (!error && ((!!cfg->skyVariant != !!cfg->skyCrc[0]) ||
	               (!!cfg->dawnSkyCrc[0] != twilight) || (!!cfg->duskSkyCrc[0] != twilight) ||
	               (cfg->skyVariant && (!cfg->sceneVariant[0] || !cfg->skyTexturePath[0]))))
		error = "Incomplete scene sky declaration";
	if (!error && cfg->cityTextureArchiveDeclared && !cfg->city[0])
		error = "City texture archive requires a city mesh";
	if (!error && cfg->skyTexturePath[0] && !cfg->sky[0])
		error = "Sky texture requires a sky mesh";
	if (!error && cfg->cityCutoutRef >= 0 && !cfg->city[0])
		error = "City cutout reference requires a city mesh";
	if (error) setAssetDefaults(cfg);
	else {
		cfg->present = true;
		if (parsedHash) *parsedHash = hash;
	}
	return error;
}

void assetPathFrom(const char *root,char *out,size_t size,const char *relative)
{
	int n = snprintf(out, size, "%s%s", root, relative);
	if (n < 0 || (size_t)n >= size) out[0] = '\0';   /* too long: fail the load instead of opening a truncated path */
}

const char *rootAsset(const char *root,const char *relative)
{
	static char ring[8][256];
	static unsigned next;
	char *out = ring[next++ & 7];
	snprintf(out, sizeof ring[0], "%s%s", root, relative);
	return out;
}
