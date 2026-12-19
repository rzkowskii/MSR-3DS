#ifndef MSR_DASH_TARGET_H
#define MSR_DASH_TARGET_H
#include <citro2d.h>

/* The menus and dashboard only write colour. Match C2D_TargetClear's order
 * and byte order, but never issue a depth fill on a colour-only target. */
static inline void dashBeginPanel(C3D_RenderTarget *target, u32 colour)
{
	C2D_Flush();
	C3D_FrameSplit(0);
	C3D_RenderTargetClear(target, C3D_CLEAR_COLOR, __builtin_bswap32(colour), 0);
	C2D_SceneBegin(target);
}
#endif
