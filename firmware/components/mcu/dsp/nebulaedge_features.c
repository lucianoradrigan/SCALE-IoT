#include <math.h>
#include <stdint.h>
#include <string.h>
#include "nebulaedge_features.h"

/* Ver ml/features.py: el porqué de cada feature está allá, que es la
 * referencia. Acá solo lo que es propio del port. */

#define N      FEATURES_WINDOW_SIZE
#define M      (N / 2)                  // la FFT compleja que de verdad se hace
#define EPS    1e-12
#define Q      (N / 4)                  // cuarto de onda de la tabla de seno

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static const float ORDER_BANDS[6][2] = {
    {0.2f, 0.8f},   // jaula
    {0.8f, 1.5f},   // giro del eje
    {1.5f, 2.5f},   // 2x
    {2.5f, 4.5f},   // elemento rodante / pista exterior
    {4.5f, 8.0f},   // pista interior
    {8.0f, 16.0f},  // armónicos altos
};

/* COSTO EN EL MCU
 *
 * El ESP32-S3 tiene FPU de precisión simple: todo `double` y toda llamada a
 * cos/sin/sqrt en double se emula por software. La versión anterior hacía
 * ~8200 cos/sin en double por ventana (Hann y twiddles de recombinación), que
 * son siempre los mismos valores. Ahora:
 *   - una sola tabla de seno de cuarto de onda (N/4+1 floats, 2 KB),
 *     calculada en double una vez, da la ventana de Hann y los twiddles;
 *   - el cálculo por muestra y por bin es float;
 *   - solo quedan en double unas pocas operaciones escalares por llamada
 *     (orden de cada bin y bordes de banda), para no mover un bin de banda.
 *
 * UNA FFT REAL DE N COMO UNA COMPLEJA DE N/2
 *
 * La señal es real, así que la mitad de una FFT compleja de N sería trabajo
 * tirado. Se empaquetan las muestras pares como parte real y las impares como
 * imaginaria (z[k] = x[2k] + i x[2k+1]), se hace una FFT compleja de M = N/2 y
 * se recombina. Es la mitad de cálculo y la mitad de memoria: 8 KB de buffer
 * en vez de 16, que es lo que decide si entra junto a la arena de TFLM. */
static void init_tables(features_context_t *ctx) {
    for (int j = 0; j < M / 2; j++) {
        double a = -2.0 * M_PI * j / M;
        ctx->tw[2 * j] = (float)cos(a);
        ctx->tw[2 * j + 1] = (float)sin(a);
    }
    for (int j = 0; j <= Q; j++) {
        ctx->sin_q[j] = (float)sin(2.0 * M_PI * j / N);
    }
    ctx->tw_ready = 1;
}

/* cos y sin de 2*pi*k/N para k = 0..N/2, por simetría de la tabla. */
static inline float cos_n(const features_context_t *ctx, int k) {
    return k <= Q ? ctx->sin_q[Q - k] : -ctx->sin_q[k - Q];
}
static inline float sin_n(const features_context_t *ctx, int k) {
    return k <= Q ? ctx->sin_q[k] : ctx->sin_q[N / 2 - k];
}
/* Hann periódica de N puntos, simétrica: w[i] = w[N-i]. */
static inline float hann(const features_context_t *ctx, int i) {
    return 0.5f - 0.5f * cos_n(ctx, i <= N / 2 ? i : N - i);
}

/* FFT compleja radix-2, en el lugar, sobre ctx->z (M puntos). */
static void fft_m(features_context_t *ctx) {
    // Permutación por inversión de bits.
    for (int i = 1, j = 0; i < M; i++) {
        int bit = M >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float tr = ctx->z[2 * i], ti = ctx->z[2 * i + 1];
            ctx->z[2 * i] = ctx->z[2 * j];
            ctx->z[2 * i + 1] = ctx->z[2 * j + 1];
            ctx->z[2 * j] = tr;
            ctx->z[2 * j + 1] = ti;
        }
    }
    for (int len = 2; len <= M; len <<= 1) {
        int half = len >> 1, step = M / len;
        for (int i = 0; i < M; i += len) {
            for (int k = 0; k < half; k++) {
                float wr = ctx->tw[2 * k * step], wi = ctx->tw[2 * k * step + 1];
                float *a = &ctx->z[2 * (i + k)], *b = &ctx->z[2 * (i + k + half)];
                float br = b[0] * wr - b[1] * wi;
                float bi = b[0] * wi + b[1] * wr;
                b[0] = a[0] - br;
                b[1] = a[1] - bi;
                a[0] += br;
                a[1] += bi;
            }
        }
    }
}

/* Primer bin k (1..M+1) cuyo orden k*bin_order es >= edge. Misma comparación
 * en double que la definición, evaluada solo cerca del borde. */
static int first_bin(double bin_order, double edge) {
    double guess = ceil(edge / bin_order);
    int k = guess < 1.0 ? 1 : guess > (double)(M + 1) ? M + 1 : (int)guess;
    while (k > 1 && (k - 1) * bin_order >= edge) k--;
    while (k <= M && k * bin_order < edge) k++;
    return k;
}

/* |X[k]|^2 de la FFT real de N puntos de lo que haya en ctx->z (ya empaquetado),
 * para k = 1..M, acumulado por banda de orden. Escribe en `out[6]` la fracción
 * de la potencia total (sin el bin DC) que cae en cada banda. Las fracciones no
 * dependen de la escala de la señal, así que sirve igual con cuentas crudas. */
static void band_fractions(features_context_t *ctx, float fs_hz, float rpm, float *out) {
    fft_m(ctx);

    double f_shaft = rpm / 60.0;
    double bin_order = (fs_hz / (double)N) / f_shaft;     // orden de cada bin k: k * bin_order
    int edge[7];                                          // bandas contiguas: [edge[b], edge[b+1])
    for (int b = 0; b < 6; b++) edge[b] = first_bin(bin_order, ORDER_BANDS[b][0]);
    edge[6] = first_bin(bin_order, ORDER_BANDS[5][1]);
    float band[6] = {0};
    float total = 0;
    int b = 0;

    for (int k = 1; k <= M; k++) {
        // X[k] = (Z[k] + conj(Z[M-k]))/2 + e^{-2*pi*i*k/N} (Z[k] - conj(Z[M-k]))/(2i)
        int k1 = k % M, k2 = (M - k) % M;
        float zr = ctx->z[2 * k1], zi = ctx->z[2 * k1 + 1];
        float cr = ctx->z[2 * k2], ci = -ctx->z[2 * k2 + 1];
        float er = 0.5f * (zr + cr), ei = 0.5f * (zi + ci);       // parte par
        float or_ = 0.5f * (zi - ci), oi = -0.5f * (zr - cr);     // parte impar: (Z - conj)/(2i)
        float wr = cos_n(ctx, k), wi = -sin_n(ctx, k);
        float xr = er + wr * or_ - wi * oi;
        float xi = ei + wr * oi + wi * or_;
        float p = xr * xr + xi * xi;

        total += p;
        while (b < 6 && k >= edge[b + 1]) b++;
        if (b < 6 && k >= edge[b]) band[b] += p;
    }

    for (int i = 0; i < 6; i++) {
        out[i] = total > EPS ? band[i] / total : 0.0f;
    }
}

/* Temporales [0..7] a partir de sumas ya acumuladas, en unidades físicas.
 * Solo operaciones escalares: una vez por ventana. */
static void temporal(float out[8], float mean_sq, float m2, float m3, float m4,
                     float abs_mean, float sqrt_mean, float peak, float p2p) {
    float rms = sqrtf(mean_sq);
    float std = sqrtf(m2);
    out[0] = rms;
    out[1] = std > EPS ? m4 / (m2 * m2) : 3.0f;
    out[2] = std > EPS ? m3 / (m2 * std) : 0.0f;
    out[3] = rms > EPS ? peak / rms : 0.0f;
    out[4] = abs_mean > EPS ? rms / abs_mean : 0.0f;
    out[5] = abs_mean > EPS ? peak / abs_mean : 0.0f;
    out[6] = sqrt_mean > EPS ? peak / (sqrt_mean * sqrt_mean) : 0.0f;
    out[7] = p2p;
}

static int prepare(features_context_t *ctx, size_t n) {
    if (n != N) return -1;
    if (!ctx->tw_ready) init_tables(ctx);
    return 0;
}

int features_extract_ctx(features_context_t *ctx, const float *x, size_t n, float fs_hz, float rpm, float out[FEATURES_COUNT]) {
    if (prepare(ctx, n)) {
        return -1;
    }

    /* ---- temporales ---- */
    float sum = 0, sum_sq = 0, sum_abs = 0, sum_sqrt = 0;
    float peak = 0, mx = x[0], mn = x[0];
    for (int i = 0; i < N; i++) {
        float v = x[i], av = fabsf(v);
        sum += v;
        sum_sq += v * v;
        sum_abs += av;
        sum_sqrt += sqrtf(av);
        if (av > peak) peak = av;
        if (v > mx) mx = v;
        if (v < mn) mn = v;
    }
    float mean = sum / N;
    float m2 = 0, m3 = 0, m4 = 0;
    for (int i = 0; i < N; i++) {
        float c = x[i] - mean, c2 = c * c;
        m2 += c2;
        m3 += c2 * c;
        m4 += c2 * c2;
    }
    temporal(out, sum_sq / N, m2 / N, m3 / N, m4 / N, sum_abs / N, sum_sqrt / N, peak, mx - mn);

    if (rpm / 60.0f <= EPS) {
        memset(&out[8], 0, 12 * sizeof(float));
        return 0;
    }

    /* ---- orden: FFT de la señal con Hann ---- */
    for (int i = 0; i < N; i++) {
        ctx->z[i] = x[i] * hann(ctx, i);
    }
    band_fractions(ctx, fs_hz, rpm, &out[8]);

    /* ---- envolvente: |diferencia de primer orden| sin media, con Hann ----
     * np.diff(x, prepend=x[0]): la primera vale 0. */
    float env_sum = 0;
    for (int i = 1; i < N; i++) {
        env_sum += fabsf(x[i] - x[i - 1]);
    }
    float env_mean = env_sum / N;
    for (int i = 0; i < N; i++) {
        float e = (i ? fabsf(x[i] - x[i - 1]) : 0.0f) - env_mean;
        ctx->z[i] = e * hann(ctx, i);
    }
    band_fractions(ctx, fs_hz, rpm, &out[14]);

    return 0;
}

/* Misma salida a partir de las cuentas crudas del sensor (int16) y su escala
 * física por cuenta. Las sumas de la señal, de su valor absoluto, de sus
 * cuadrados y de la envolvente son enteras y exactas; la escala se aplica una
 * vez al final, y solo a lo que tiene unidades (rms, pico, pico a pico, momentos).
 * Las bandas se calculan directamente sobre las cuentas: son fracciones. */
int features_extract_i16(features_context_t *ctx, const int16_t *x, size_t n, float scale,
                         float fs_hz, float rpm, float out[FEATURES_COUNT]) {
    if (prepare(ctx, n) || !(scale > 0.0f) || !isfinite(scale)) {
        return -1;
    }

    /* ---- temporales: sumas enteras exactas (2048 * 32768^2 < 2^41) ---- */
    int64_t sum = 0, sum_sq = 0, sum_abs = 0;
    float sum_sqrt = 0;
    int32_t peak = 0, mx = x[0], mn = x[0];
    for (int i = 0; i < N; i++) {
        int32_t v = x[i], av = v < 0 ? -v : v;
        sum += v;
        sum_sq += (int64_t)v * v;
        sum_abs += av;
        sum_sqrt += sqrtf((float)av);
        if (av > peak) peak = av;
        if (v > mx) mx = v;
        if (v < mn) mn = v;
    }
    float mean = (float)sum / N;
    float m2 = 0, m3 = 0, m4 = 0;
    for (int i = 0; i < N; i++) {
        float c = (float)x[i] - mean, c2 = c * c;
        m2 += c2;
        m3 += c2 * c;
        m4 += c2 * c2;
    }
    const float s2 = scale * scale;
    temporal(out, (float)sum_sq / N * s2, m2 / N * s2, m3 / N * s2 * scale, m4 / N * s2 * s2,
             (float)sum_abs / N * scale, sum_sqrt / N * sqrtf(scale),
             (float)peak * scale, (float)(mx - mn) * scale);

    if (rpm / 60.0f <= EPS) {
        memset(&out[8], 0, 12 * sizeof(float));
        return 0;
    }

    for (int i = 0; i < N; i++) {
        ctx->z[i] = (float)x[i] * hann(ctx, i);
    }
    band_fractions(ctx, fs_hz, rpm, &out[8]);

    int64_t env_sum = 0;
    for (int i = 1; i < N; i++) {
        int32_t d = (int32_t)x[i] - x[i - 1];
        env_sum += d < 0 ? -d : d;
    }
    float env_mean = (float)env_sum / N;
    for (int i = 0; i < N; i++) {
        int32_t d = i ? (int32_t)x[i] - x[i - 1] : 0;
        ctx->z[i] = ((float)(d < 0 ? -d : d) - env_mean) * hann(ctx, i);
    }
    band_fractions(ctx, fs_hz, rpm, &out[14]);

    return 0;
}

/* Compatibility entry point for upstream parity tests; serialized use only. */
int features_extract(const float *x, size_t n, float fs, float rpm, float out[FEATURES_COUNT]) {
    static features_context_t workspace;
    return features_extract_ctx(&workspace,x,n,fs,rpm,out);
}
