/* El icono de las fuentes de NeoFX (data/neofx-n.svg de cada plugin). OBS pide uno por tema: sirve el mismo. */
#pragma once
#include <obs-module.h>

/* OBS libera con bfree la ruta que recibe: hay que darle una copia nueva cada vez. */
static const char *neofx_icono(void *tipo)
{
	UNUSED_PARAMETER(tipo);
	return obs_module_file("neofx-n.svg");
}
