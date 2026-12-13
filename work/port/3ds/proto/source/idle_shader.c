#include "idle_shader.h"

#include <3ds.h>
#include <citro3d.h>
#include "vshader_shbin.h"

/* Citro3D 1.7.1 keeps the previous program across Fini and Init. Its next
 * bind dereferences that program, so leave one live until the final exit. */
static shaderProgram_s idleProgram;
static DVLB_s *idleDvlb;

bool idleShaderPrepare(void)
{
	if (idleDvlb) return true;
	DVLB_s *dvlb = DVLB_ParseFile((u32 *)vshader_shbin, vshader_shbin_size);
	if (!dvlb) return false;
	if (!dvlb->numDVLE || R_FAILED(shaderProgramInit(&idleProgram))) {
		DVLB_Free(dvlb);
		return false;
	}
	if (R_FAILED(shaderProgramSetVsh(&idleProgram, &dvlb->DVLE[0]))) {
		shaderProgramFree(&idleProgram);
		DVLB_Free(dvlb);
		return false;
	}
	idleDvlb = dvlb;
	return true;
}

void idleShaderBind(void)
{
	if (idleDvlb) C3D_BindProgram(&idleProgram);
}

void idleShaderRelease(void)
{
	if (!idleDvlb) return;
	shaderProgramFree(&idleProgram);
	DVLB_Free(idleDvlb);
	idleDvlb = NULL;
}
