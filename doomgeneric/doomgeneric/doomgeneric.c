#include <stdio.h>

#include "m_argv.h"
#include "i_system.h"

#include "doomgeneric.h"

pixel_t* DG_ScreenBuffer = NULL;

void M_FindResponseFile(void);
void D_DoomMain (void);
void *DG_AllocateScreen(size_t size);


void doomgeneric_Create(int argc, char **argv)
{
	// save arguments
    myargc = argc;
    myargv = argv;

	M_FindResponseFile();

	DG_ScreenBuffer = DG_AllocateScreen(DOOMGENERIC_RESX * DOOMGENERIC_RESY * sizeof *DG_ScreenBuffer);
	if (!DG_ScreenBuffer) I_Error("Could not allocate the screen buffer");

	DG_Init();

	D_DoomMain ();
}

