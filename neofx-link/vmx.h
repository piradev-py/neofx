/* Lo que se usa de libvmx (MIT, Open Media Transport), el códec del modo CPU. Su cabecera es solo C++.
 * El código está en .herramientas\libvmx, commit 31724bb. */
#include <stdint.h>

typedef struct VMX_INSTANCE VMX_INSTANCE;
typedef struct {
	int width, height;
} VMX_SIZE;

#define VMX_PERFIL 133 /* VMX_PROFILE_OMT_LQ: unos 90 Mbit/s a 1080p60 */
#define VMX_BT601 601
#define VMX_BT709 709

VMX_INSTANCE *VMX_Create(VMX_SIZE tamano, int perfil, int color);
void VMX_Destroy(VMX_INSTANCE *v);
int VMX_EncodeNV12(VMX_INSTANCE *v, uint8_t *y, int paso_y, uint8_t *uv, int paso_uv, int entrelazado);
int VMX_SaveTo(VMX_INSTANCE *v, uint8_t *destino, int tope);
int VMX_LoadFrom(VMX_INSTANCE *v, uint8_t *datos, int n);
int VMX_DecodeUYVY(VMX_INSTANCE *v, uint8_t *destino, int paso);

/* Va delante de cada imagen VMX: el que recibe lo necesita para descomprimirla. */
struct imagen_vmx {
	uint16_t ancho, alto;
	uint8_t bt601, completo, libre[2];
};
