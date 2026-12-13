#ifndef MSR_GPUPROBE_H
#define MSR_GPUPROBE_H
#include <3ds.h>
#include <citro3d.h>
#include <stdbool.h>
/* Staged GPU bring-up self-test (idea from the AC3DS port, where Azahar rendered fine and the console showed a
 * black screen). Run once at start when the pack folder contains gpu_probe.txt. Stages, in order:
 *   0 clear only, 1 game shader bound with no draw, 2 flat triangle, 3 textured triangle, 4 perspective triangle.
 * Each stage must retire on the GPU within 5 s; a stall reads the GPU busy register, writes msr-gpuprobe.txt and
 * parks (the buffers may still be in use, so nothing is freed). Pixels at the screen centre are read back after
 * stages 2-4 and must show the expected colour. Results go to msr.log, msr-gpuprobe.txt and the bottom screen. */
typedef struct {
    C3D_RenderTarget *target;
    C3D_AttrInfo *attrs;                 /* the game's position/uv/colour layout */
    int locProjection,locModelView,locUvScale;
    unsigned clearColor;                 /* RGBA8 */
    int sabotageStage;                   /* test only: skip the draw of this stage (marker file text 'sabotage3') to prove the probe can fail; -1 = off */
} GpuProbeEnv;
/* Returns true when every stage passed. On a GPU stall it does not return. */
bool gpuProbeRun(const GpuProbeEnv *env);
bool gpuProbeRequested(const char *markerPath);
#endif
