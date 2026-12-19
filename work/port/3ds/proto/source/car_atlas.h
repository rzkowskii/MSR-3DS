#ifndef MSR_CAR_ATLAS_H
#define MSR_CAR_ATLAS_H
#include "ai_cardetail.h"
#include "render_assets.h"
#include "vehicle_parts.h"

/* Optional load-time batching before indexing. The first packed batch owns the
 * resulting texture. The caller keeps the returned address for the UV scale. */
enum { CAR_ATLAS_FACTOR = 32768 };
C3D_Tex *carAtlasBuild(CityBatch *batches,u32 count,fuv *uv,u32 factor,const CarDetail *detail);
C3D_Tex *carWheelAtlas(CityBatch *b,u32 count,fuv *uv,int factor,const CarDetail *d,const VehiclePart *const *parts);
/* Called before making detail views. Match only immutable 2D textures.
 * Both arrays contain count batches and src must outlive dst. */
u32 carShareTextures(CityBatch *dst,const CityBatch *src,u32 count,C3D_Tex **atlas,C3D_Tex **wheelAtlas);
#endif
