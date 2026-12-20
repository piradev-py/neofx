/* Otros complementos (StreamElements, por ejemplo) leen los ajustes de los filtros desde su propio hilo
 * mientras OBS guarda. obs_data no admite lecturas y escrituras a la vez: si nuestro filtro escribe en
 * sus ajustes al guardar, la memoria se corrompe y OBS se cierra. */
static volatile LONG leer_ajustes;

static DWORD WINAPI lector(void *p)
{
	while (leer_ajustes) {
		obs_data_t *a = obs_source_get_settings(p);
		obs_data_get_json(a);
		obs_data_release(a);
	}
	return 0;
}

static void probar_concurrencia(const char *nombre)
{
	obs_source_t *f = filtro(nombre);
	leer_ajustes = 1;
	HANDLE hilo = CreateThread(NULL, 0, lector, f, 0, NULL);
	encender(nombre, true);
	fotogramas(3);
	for (int i = 0; i < 20000; i++) {
		if (i % 5000 == 2500)
			encender(nombre, i % 10000 > 5000);
		obs_data_t *apartados = obs_data_create();
		obs_data_release(obs_save_source(f));
		al_guardar(apartados, true, NULL);
		obs_data_release(apartados);
	}
	leer_ajustes = 0;
	WaitForSingleObject(hilo, INFINITE);
	CloseHandle(hilo);
	comprobar(HeapValidate(GetProcessHeap(), 0, NULL), "guardar mientras otro complemento lee los ajustes");
	encender(nombre, false);
	fotogramas(5);
	esperar_quieto();
	obs_source_release(f);
}
