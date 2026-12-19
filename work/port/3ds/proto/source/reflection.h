#ifndef MSR_REFLECTION_H
#define MSR_REFLECTION_H
#include <stdbool.h>
#include <stdint.h>
typedef struct {float *xyz;uint32_t count;} ReflectionNormals;
bool reflectionLoad(ReflectionNormals *normals,const char *path,uint32_t expected);
/* Stored ENV normals retain their source quantization (squared length >= .98). */
bool reflectionLoadStored(ReflectionNormals *normals,const char *path,uint32_t expected);
void reflectionFree(ReflectionNormals *normals);
/* Repeat-equivalent source world-position offsets, bounded for short UVs. */
void reflectionPhase(float worldX,float worldZ,float phase[2]);
/* Player-window RGB from lighting and source scaled squared-distance metric. */
uint32_t reflectionIntensity(uint32_t lighting,float distanceMetric,bool selectedPlayer);
/* Source object +0x4f8 visibility fade; limit is already mode-adjusted. */
float reflectionVisibility(float distanceSquared,float limitSquared);
/* Original HighMap basis: half vector, sideways axis, orthogonal up axis.
 * Matrix uses the exported mesh axes and the unshifted car origin. Output is three rows. */
bool reflectionHighlightBasis(const float transform[16],const float eye[3],
                              const float light[3],float basis[9]);
/* Outputs intensity, U, V; preserves signed intensity and unshifted UVs. */
void reflectionHighlightVertex(const float basis[9],const float normal[3],float output[3]);
/* Source projection against the player's right/forward basis vectors. */
void reflectionUv(const float normal[3],const float right[3],const float forward[3],
                  float offsetU,float offsetV,float uv[2]);
#endif
