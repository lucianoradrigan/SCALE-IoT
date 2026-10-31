#include <math.h>
#include <stdint.h>
#include <string.h>
#include "nebulaedge_features.h"
#include "nebulaedge_cos_q31.h"

/* DSP ENTERA DEL NODO
 *
 * Las mismas 20 features que nebulaedge_features.c (la referencia, que sigue
 * siendo la de paridad con Python y la que genera el dataset), pero desde las
 * cuentas int16 crudas del BMI270. Todo lo que es por muestra o por bin es
 * entero (suma, mul, mulh, shift): no hace falta FPU ni soft-float para la
 * ventana, solo ~40 operaciones float al final y un par de double para ubicar
 * los bordes de banda.
 *
 * Por qué alcanza:
 *  - la entrada es de 16 bits, así que suma, suma de cuadrados, |x|, pico,
 *    máximo y mínimo son exactos en int32/int64;
 *  - la conversión a m/s^2 es lineal (raw * rango/32768 * g0): rms (f0) y
 *    pico a pico (f7) se multiplican por ms2_per_lsb al final, y las otras 18
 *    son razones donde la escala se cancela;
 *  - las 12 de banda son fracciones de potencia, así que la FFT puede tener
 *    cualquier ganancia: corre en punto flotante por bloque (la entrada se
 *    sube a ~2^29 y cada etapa radix-2 divide por 2, que el mulh por un
 *    twiddle Q31 da gratis), y no puede desbordar.
 *
 * El modelo ve cada feature normalizada y cuantizada a int8 con paso de
 * 0.0385 desviaciones; la diferencia con la referencia es del orden de 1e-5
 * desviaciones (tests/test_features_int.c lo verifica). */

#define N      FEATURES_WINDOW_SIZE
#define M      (N / 2)

static const float ORDER_BANDS[6][2] = {
    {0.2f, 0.8f},   // jaula
    {0.8f, 1.5f},   // giro del eje
    {1.5f, 2.5f},   // 2x
    {2.5f, 4.5f},   // elemento rodante / pista exterior
    {4.5f, 8.0f},   // pista interior
    {8.0f, 16.0f},  // armónicos altos
};

/* cos(2*pi*i/N) en Q31 para cualquier i, por simetría de la tabla de cuarto de onda. */
static int32_t cos_q31(int i) {
    i &= N - 1;
    if (i <= N / 4) return FEATURES_COS_Q31[i];
    if (i <= N / 2) return -FEATURES_COS_Q31[N / 2 - i];
    if (i <= 3 * N / 4) return -FEATURES_COS_Q31[i - N / 2];
    return FEATURES_COS_Q31[N - i];
}
static int32_t sin_q31(int i) { return cos_q31(i - N / 4); }

/* a*w/2 con w en Q31: la palabra alta del producto de 64 bits, un mulh en RV32M. */
static inline int32_t mulh(int32_t a, int32_t w) { return (int32_t)(((int64_t)a * w) >> 32); }

/* Hann en Q30: 0.5 - 0.5*cos = (2^31 - cos_q31) / 4. */
static inline int32_t hann_q30(int i) { return (int32_t)((((int64_t)1 << 31) - cos_q31(i)) >> 2); }

static int bits_u32(uint32_t v) {
    int b = 0;
    while (v) { b++; v >>= 1; }
    return b;
}

/* Shift que deja max|v * hann_q30| cerca de 2^29. */
static int block_shift(uint32_t vmax) { return bits_u32(vmax ? vmax : 1) + 1; }

/* Raíz cuadrada entera de 32 bits, redondeada al más cercano. */
static uint32_t isqrt_round(uint32_t v) {
    uint32_t r = 0, bit = 1u << 30, x = v;
    while (bit > x) bit >>= 2;
    while (bit) {
        if (x >= r + bit) { x -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return x > r ? r + 1 : r;               // x = v - r^2; sube si v > r^2 + r
}

/* FFT compleja radix-2 en el lugar sobre z (M puntos), ganancia 1/2 por etapa. */
static void fft_m(int32_t *z) {
    // Permutación por inversión de bits.
    for (int i = 1, j = 0; i < M; i++) {
        int bit = M >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            int32_t tr = z[2 * i], ti = z[2 * i + 1];
            z[2 * i] = z[2 * j];
            z[2 * i + 1] = z[2 * j + 1];
            z[2 * j] = tr;
            z[2 * j + 1] = ti;
        }
    }
    for (int len = 2; len <= M; len <<= 1) {
        int half = len >> 1, step = M / len;
        for (int k = 0; k < half; k++) {
            // e^{-2*pi*i*k*step/M} = e^{-2*pi*i*(2*k*step)/N}
            int32_t wr = cos_q31(2 * k * step), wi = -sin_q31(2 * k * step);
            for (int i = 0; i < M; i += len) {
                int32_t *a = &z[2 * (i + k)], *b = &z[2 * (i + k + half)];
                int32_t br = mulh(b[0], wr) - mulh(b[1], wi);     // (b*w)/2
                int32_t bi = mulh(b[0], wi) + mulh(b[1], wr);
                int32_t ar = a[0] >> 1, ai = a[1] >> 1;
                a[0] = ar + br;
                a[1] = ai + bi;
                b[0] = ar - br;
                b[1] = ai - bi;
            }
        }
    }
}

/* Primer bin k >= 0 con k*bin_order >= edge, con la misma expresión double
 * que la referencia, así cada bin cae en la misma banda. */
static int first_bin(double edge, double bin_order) {
    double k0 = edge / bin_order;
    if (!(k0 <= M)) return M + 1;           // fuera del espectro (o rpm absurda)
    int k = (int)k0;
    while (k > 0 && k * bin_order >= edge) k--;
    while (k * bin_order < edge) k++;
    return k;
}

/* Como band_fractions() de la referencia: |X[k]|^2 de la FFT real de N puntos
 * de lo empaquetado en z, k = 1..M, y la fracción por banda de orden. */
static void band_fractions(int32_t *z, float fs_hz, float rpm, float *out) {
    fft_m(z);

    double bin_order = (fs_hz / (double)N) / (rpm / 60.0);
    int klo[6], khi[6];
    for (int b = 0; b < 6; b++) {
        klo[b] = first_bin(ORDER_BANDS[b][0], bin_order);
        khi[b] = first_bin(ORDER_BANDS[b][1], bin_order);    // banda b = [klo, khi)
    }

    uint64_t band[6] = {0}, total = 0;
    for (int k = 1; k <= M; k++) {
        // X[k] = (Z[k] + conj(Z[M-k]))/2 + e^{-2*pi*i*k/N} (Z[k] - conj(Z[M-k]))/(2i)
        int k1 = k % M, k2 = (M - k) % M;
        int32_t zr = z[2 * k1], zi = z[2 * k1 + 1];
        int32_t cr = z[2 * k2], ci = -z[2 * k2 + 1];
        int32_t er = (zr >> 1) + (cr >> 1), ei = (zi >> 1) + (ci >> 1);    // parte par
        int32_t or_ = (zi >> 1) - (ci >> 1), oi = (cr >> 1) - (zr >> 1);  // parte impar
        int32_t wr = cos_q31(k), wi = -sin_q31(k);
        int32_t xr = (er >> 1) + mulh(or_, wr) - mulh(oi, wi);             // X[k]/2
        int32_t xi = (ei >> 1) + mulh(oi, wr) + mulh(or_, wi);
        // |X/2|^2 < 2^61; >> 12 deja margen para sumar los M bins en 64 bits.
        uint64_t p = ((uint64_t)((int64_t)xr * xr) + (uint64_t)((int64_t)xi * xi)) >> 12;

        total += p;
        for (int b = 0; b < 6; b++) {
            if (k >= klo[b] && k < khi[b]) band[b] += p;
        }
    }

    for (int b = 0; b < 6; b++) {
        out[b] = total ? (float)band[b] / (float)total : 0.0f;
    }
}

int features_extract_raw(features_raw_context_t *ctx, const int16_t *x, size_t n,
                         float ms2_per_lsb, float fs_hz, float rpm, float out[FEATURES_COUNT]) {
    if (n != N) {
        return -1;
    }

    /* ---- temporales: acumuladores enteros exactos ---- */
    int32_t sum = 0, mx = x[0], mn = x[0];
    uint32_t sum_abs = 0, peak = 0, sum_sqrt_q8 = 0;
    uint64_t sum_sq = 0;
    for (int i = 0; i < N; i++) {
        int32_t v = x[i];
        uint32_t av = (uint32_t)(v < 0 ? -v : v);
        sum += v;
        sum_sq += (uint32_t)(v * v);
        sum_abs += av;
        sum_sqrt_q8 += isqrt_round(av << 16);         // sqrt(|x|) * 256
        if (av > peak) peak = av;
        if (v > mx) mx = v;
        if (v < mn) mn = v;
    }
    /* Momentos centrales en torno a la media entera redondeada mu; al final se
     * corrigen por la parte fraccionaria d = media - mu (|d| <= 0.5). */
    int32_t mu = (sum >= 0 ? sum + N / 2 : sum - N / 2) / N;
    uint32_t cmax = (uint32_t)(mx - mu > mu - mn ? mx - mu : mu - mn);
    int sh4 = 2 * bits_u32(cmax * cmax) + 11 - 63;  // deja sum(c^4) < 2^63
    if (sh4 < 0) sh4 = 0;
    uint64_t s2 = 0, s4 = 0;
    int64_t s3 = 0;
    for (int i = 0; i < N; i++) {
        int32_t c = x[i] - mu;
        uint32_t c2 = (uint32_t)c * (uint32_t)c;    // |c| <= 65535, cabe
        s2 += c2;
        s3 += (int64_t)c2 * c;
        s4 += ((uint64_t)c2 * c2) >> sh4;
    }

    /* ---- de acá en adelante float, ~40 operaciones por ventana ---- */
    float d = (float)(sum - mu * N) / N;
    float e2 = (float)s2 / N, e3 = (float)s3 / N, e4 = (float)s4 * (float)(1u << sh4) / N;
    float m2 = e2 - d * d;
    float m3 = e3 - 3 * d * e2 + 2 * d * d * d;
    float m4 = e4 - 4 * d * e3 + 6 * d * d * e2 - 3 * d * d * d * d;
    float rms = sqrtf((float)sum_sq / N);            // en cuentas
    float abs_mean = (float)sum_abs / N;
    float sqrt_mean = (float)sum_sqrt_q8 / (256.0f * N);

    out[0] = rms * ms2_per_lsb;
    out[1] = m2 > 0 ? m4 / (m2 * m2) : 3.0f;
    out[2] = m2 > 0 ? m3 / (m2 * sqrtf(m2)) : 0.0f;
    out[3] = rms > 0 ? (float)peak / rms : 0.0f;
    out[4] = abs_mean > 0 ? rms / abs_mean : 0.0f;
    out[5] = abs_mean > 0 ? (float)peak / abs_mean : 0.0f;
    out[6] = sqrt_mean > 0 ? (float)peak / (sqrt_mean * sqrt_mean) : 0.0f;
    out[7] = (float)(mx - mn) * ms2_per_lsb;

    if (rpm / 60.0f <= 1e-12f) {
        memset(&out[8], 0, 12 * sizeof(float));
        return 0;
    }

    /* ---- orden: FFT de la señal con Hann ---- */
    int sh = block_shift(peak);
    for (int i = 0; i < N; i++) {
        ctx->z[i] = (int32_t)(((int64_t)x[i] * hann_q30(i)) >> sh);
    }
    band_fractions(ctx->z, fs_hz, rpm, &out[8]);

    /* ---- envolvente: |diferencia de primer orden| sin media, con Hann ----
     * Exacta en enteros como N*|dx| - sum|dx| (la media escalada por N). Dos
     * pasadas (máximo, después carga) para no necesitar otro buffer de N. */
    uint32_t env_sum = 0, dmax = 0;
    for (int i = 1; i < N; i++) {
        int32_t dd = x[i] - x[i - 1];
        uint32_t ad = (uint32_t)(dd < 0 ? -dd : dd);
        env_sum += ad;
        if (ad > dmax) dmax = ad;
    }
    // El mínimo de |dx| es 0 (la primera muestra), así que |e| <= max(dmax*N - sum, sum).
    uint32_t hi = dmax * N - env_sum;
    sh = block_shift(hi > env_sum ? hi : env_sum);
    for (int i = 0; i < N; i++) {
        int32_t dd = i ? x[i] - x[i - 1] : 0;
        int32_t e = (dd < 0 ? -dd : dd) * N - (int32_t)env_sum;
        ctx->z[i] = (int32_t)(((int64_t)e * hann_q30(i)) >> sh);
    }
    band_fractions(ctx->z, fs_hz, rpm, &out[14]);

    return 0;
}
