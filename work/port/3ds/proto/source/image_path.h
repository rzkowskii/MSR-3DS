#ifndef MSR_IMAGE_PATH_H
#define MSR_IMAGE_PATH_H

#include <string.h>
#include "asset_config.h"

/* Only the immutable top-level members that the public packer produces.
 * Saves, diagnostic switches and play reports always use the writable SD.
 * An older SD install cannot shadow missing data in a damaged image. */
#define MSR_IMAGE_PATH_BYTES 512
static inline const char *imageReadPath(const char *path, char *buffer)
{
	static const char *const assets[] = {
		"PACK-SHA256.txt", "PACK.txt", "ai_data.bin", "ai_path.bin", "ai_speed.bin",
		"audio", "bg", "car_groups.txt", "car_materials.txt", "car_parts.txt",
		"carpose_parts.txt", "circuit_maps.bin", "city_cells.bin", "city_materials.txt",
		"city_pvs.bin", "city_textures.bin", "demo_grid.txt", "effects", "events",
		"fe", "flyby.bin", "fog_race.bin", "frontend.msrfe", "frontend_music",
		"horizon_materials.txt", "hud_attract.txt", "hud_fonts.bin", "hud_page0.texf",
		"hud_page1.texf", "hud_page2.texf", "hud_page3.texf", "manifest.txt", "models",
		"msr.vpak", "msr_text.bin", "night", "player_driver", "radio", "selected_body.bin",
		"selected_carparams.bin", "selected_collision.bin", "selected_event.bin",
		"selected_ground_colour.bin", "selected_kudos.bin", "selected_route.txt",
		"sky_selection.txt", "startline_materials.txt", "textures", "tvcams.bin", "vms_icon.bin"
	};
	if (!path || strncmp(path, SD_ROOT, sizeof SD_ROOT - 1)) return path;
	const char *name = path + sizeof SD_ROOT - 1;
	size_t first = strcspn(name, "/");
	for (size_t i = 0; i < sizeof assets / sizeof *assets; i++) {
		if (strncmp(name, assets[i], first) || assets[i][first]) continue;
		size_t len = strlen(name);
		if (len + sizeof "romfs:/" > MSR_IMAGE_PATH_BYTES) return "romfs:/invalid-path";
		memcpy(buffer, "romfs:/", sizeof "romfs:/" - 1);
		memcpy(buffer + sizeof "romfs:/" - 1, name, len + 1);
		return buffer;
	}
	return path;
}
#endif
