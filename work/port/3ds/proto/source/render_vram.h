#ifndef MSR_RENDER_VRAM_H
#define MSR_RENDER_VRAM_H
/* Textures in video memory (queue P7): a loaded texture is moved there, in place, while there is room, and its pixels
 * stay in ordinary memory so that they can be written again after a suspend. The GPU reads them from its own memory
 * instead of the memory it shares with the CPU. The picture is the same.
 * Only place textures outside a frame. Reserve room if more targets are due at race load. */
#include <3ds.h>
#include <citro3d.h>
#include <stdbool.h>

/* Moves tex (including any mipmap chain and ETC1/ETC1A4 formats) to video memory; false when it stays where it is
 * (no room, already there, or no memory for the copy). Filters and wrap are kept; pointers to tex stay valid, and
 * C3D_TexDelete frees it as before. */
bool renderVramPlace(C3D_Tex *tex);
/* Minimum space to leave during the first pass. Zero restores the normal 64 KiB minimum. */
void renderVramReserve(u32 bytes);
/* One log line with what was moved. */
void renderVramLog(void);
/* After a suspend, outside a frame: writes every moved texture's pixels again. */
void renderVramRestore(void);
/* Forgets the moved textures and frees the copies. Call when their owners delete them. */
void renderVramRelease(void);

#endif
