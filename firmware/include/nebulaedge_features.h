#ifndef NEBULAEDGE_FEATURES
#define NEBULAEDGE_FEATURES

#include <stddef.h>
#include <stdint.h>

/* Port a C de ml/features.py: 20 features de vibración a partir de una ventana
 * cruda. Python es la REFERENCIA; esto tiene que dar lo mismo, porque el
 * modelo se entrenó con lo que da Python.
 *
 * C portable a propósito: no incluye nada de ESP-IDF, así se compila también en
 * el Mac y se compara contra Python ventana por ventana
 * (ml/check_features_c.py) antes de llevarlo a la placa.
 *
 * Tiene que calzar con FEATURE_SET_VERSION de ml/features.py. Si cambia algo
 * que mueva los números -una banda, la ventana de Hann, el orden-, se suben
 * las dos. */

#define FEATURES_SET_VERSION  1
#define FEATURES_COUNT        20
#define FEATURES_WINDOW_SIZE  2048

/* Calcula las features de `x` (FEATURES_WINDOW_SIZE muestras) en `out`.
 * Devuelve 0, o -1 si `n` no es FEATURES_WINDOW_SIZE.
 *
 * No es reentrante: usa un buffer estático de 12 KB para las FFT, en vez de
 * pedirlos al heap en cada llamada (en INFER el bloque contiguo libre ronda
 * los 30 KB). Se llama desde una sola task. */
typedef struct {
    float z[2048], tw[1024];
    int tw_ready;
} features_context_t;
int features_extract_ctx(features_context_t *ctx, const float *x, size_t n,
                         float fs_hz, float rpm, float out[FEATURES_COUNT]);
int features_extract(const float *x, size_t n, float fs_hz, float rpm, float out[FEATURES_COUNT]);

/* La misma extracción en enteros, para el nodo (nebulaedge_features_int.c):
 * `x` son las cuentas int16 crudas del eje y `ms2_per_lsb` la sensibilidad
 * con que el driver las pasa a m/s^2 (bmi270_min_acc_ms2_per_lsb). Devuelve
 * las mismas 20 features en las mismas unidades, sin FPU para la ventana.
 * Contexto de 8 KB en vez de 12, y la ventana int16 ocupa la mitad. */
typedef struct {
    int32_t z[FEATURES_WINDOW_SIZE];
} features_raw_context_t;
int features_extract_raw(features_raw_context_t *ctx, const int16_t *x, size_t n,
                         float ms2_per_lsb, float fs_hz, float rpm, float out[FEATURES_COUNT]);

#endif
