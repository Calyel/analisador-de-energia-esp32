/*
  ============================================================================
  ANALISADOR DE QUALIDADE DE ENERGIA ELÉTRICA (QEE) — ESP32 (OTIMIZADO)
  ============================================================================
  Placa Alvo : ESP32 clássico (ESP32-WROOM-32 / DEVKITV2)
  Arduino IDE: pacote "esp32 by Espressif Systems" v3.x (zero libs extras!)
  Contrato   : ARQUITETURA.md (Seções 4, 5 e 6)

  Core 1 -> Aquisição (Simulado 12-bit ou ADC1 DMA 46.080 Hz) + DSP + 3x FFT
  Core 0 -> Buffer RAM (45 pacotes) + JSON + Wi-Fi/NTP/HTTP + Console Serial

  Para configurar modo, calibração e Wi-Fi, edite apenas a aba "config.h".
  ============================================================================
*/

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"

#ifdef ARDUINO_ARCH_ESP32
  #include <Arduino.h>
  #include <Preferences.h>
  #include <WiFi.h>
  #include <HTTPClient.h>
  #include <time.h>
  #include <freertos/FreeRTOS.h>
  #include <freertos/task.h>
  #include <freertos/semphr.h>
  #if MODO_AQUISICAO == MODO_ADC_DMA
    #include <esp_err.h>
    #include "esp_adc/adc_continuous.h"
    #include "esp_adc/adc_cali.h"
    #include "esp_adc/adc_cali_scheme.h"
    #if !defined(ESP_ARDUINO_VERSION_MAJOR) || (ESP_ARDUINO_VERSION_MAJOR < 3)
      #error "Requer pacote ESP32 Arduino Core 3.x (ESP-IDF 5.x)!"
    #endif
  #endif
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static const float TWO_PI_F       = 6.2831853072f;
static const float GRAUS_PARA_RAD = 0.0174532925f;
static const float RAD_PARA_GRAUS = 57.295779513f;
static const float RAW_PARA_MV = ADC_FUNDO_ESCALA_MV / (float)ADC_MAX_RAW;
static const float MV_PARA_RAW = (float)ADC_MAX_RAW / ADC_FUNDO_ESCALA_MV;

// ============================================================================
//  1. AQUISIÇÃO — MODO SIMULADO (ADC 12-bit + 21,7 µs) OU ADC1 DMA REAL
// ============================================================================

static volatile uint8_t g_cenario_atual = (uint8_t)CENARIO_NORMAL;

static const char* const NOMES_CENARIOS[NUM_CENARIOS_SIMULACAO] = {
  "Normal (127V / FP ~0.95)",
  "Afundamento tensao Fase A (-20%)",
  "Desequilibrio trifasico + Neutro alto",
  "Harmonicas elevadas (2a..25a)",
  "Frequencia oscilando (60 +/- 0.45 Hz)",
  "Fator de potencia baixo (indutivo Q+)",
  "Carga capacitiva (Q negativo)",
  "Sobretensao trifasica (+9%)"
};

#if MODO_AQUISICAO == MODO_SIMULADO

static const char* simulador_nome_cenario(CenarioSimulacao c) {
  return ((uint8_t)c < NUM_CENARIOS_SIMULACAO) ? NOMES_CENARIOS[c] : "Desconhecido";
}

// Perfis harmônicos (ordens 2..25) mantidos em Flash (const) — zero RAM!
static const float HARM_V_NORM[NUM_HARMONICAS] = {
  0, 0.018f, 0, 0.014f, 0, 0.009f, 0, 0.004f, 0, 0.003f, 0, 0.002f,
  0, 0.001f, 0, 0.001f, 0, 0.001f, 0, 0, 0, 0, 0, 0
};
static const float HARM_I_NORM[NUM_HARMONICAS] = {
  0.002f, 0.051f, 0.001f, 0.038f, 0, 0.022f, 0, 0.011f, 0, 0.008f, 0, 0.005f,
  0, 0.003f, 0, 0.002f, 0, 0.002f, 0, 0.001f, 0, 0.001f, 0, 0.001f
};
static const float HARM_V_ALTO[NUM_HARMONICAS] = {
  0.008f, 0.045f, 0, 0.072f, 0, 0.048f, 0, 0.022f, 0, 0.018f, 0, 0.012f,
  0, 0.008f, 0, 0.006f, 0, 0.005f, 0, 0.004f, 0, 0.003f, 0, 0.003f
};
static const float HARM_I_ALTO[NUM_HARMONICAS] = {
  0.015f, 0.280f, 0.010f, 0.220f, 0, 0.140f, 0, 0.090f, 0, 0.065f, 0, 0.045f,
  0, 0.032f, 0, 0.025f, 0, 0.020f, 0, 0.015f, 0, 0.012f, 0, 0.010f
};

// Tabela rápida de seno (512 pts + interpolação linear sem floorf: 2 KB, erro < 2e-5)
static const uint16_t SIN_LUT_MASK = 511;
static float   *s_sin_lut = NULL;
static float    s_theta = 0.0f, s_osc_theta = 0.0f;
static uint32_t s_prng = 0x12345678u, s_seq_bloco = 0;
#ifdef ARDUINO_ARCH_ESP32
static TickType_t s_ultimo_tick = 0;
static bool       s_tick_ok = false;
#endif

static inline float sin_rapido(float rad) {
  const float pos = rad * (512.0f / TWO_PI_F);
  int32_t i0 = (int32_t)pos;
  if (pos < (float)i0) i0--;
  const float frac = pos - (float)i0;
  const uint16_t idx = (uint16_t)(i0 & SIN_LUT_MASK);
  return s_sin_lut[idx] + frac * (s_sin_lut[idx + 1] - s_sin_lut[idx]);
}

static inline float sim_ruido(float amp) {
  uint32_t x = s_prng;
  x ^= x << 13; x ^= x >> 17; x ^= x << 5;
  s_prng = x;
  return amp * (((float)(x & 0x00FFFFFFu) * (1.0f / 8388607.5f)) - 1.0f);
}

static inline uint16_t sim_mv_para_raw(float mv) {
  if (mv <= 0.0f) return 0;
  if (mv >= ADC_FUNDO_ESCALA_MV) return ADC_MAX_RAW;
  return (uint16_t)(mv * MV_PARA_RAW + 0.5f);
}

static void sim_carregar_cenario(CenarioSimulacao cen, ParamsCenario *p) {
  *p = {
    {127.4f, 126.9f, 127.8f}, {5.12f, 4.95f, 5.05f},
    {0.0f, -0.2f, -0.1f},     {18.4f, 17.9f, 18.2f},
    60.0f, 0.02f, 0.15f, 1.2f, HARM_V_NORM, HARM_I_NORM
  };
  switch (cen) {
    case CENARIO_AFUNDAMENTO_FASE_A:
      p->v_rms[0] = 101.6f; p->v_rms[1] = 127.0f; p->v_rms[2] = 127.0f; p->i_rms[0] = 4.20f;
      break;
    case CENARIO_DESEQUILIBRIO:
      p->v_rms[0] = 127.0f; p->v_rms[1] = 116.5f; p->v_rms[2] = 135.5f;
      p->ang_v_desvio[1] = -3.5f; p->ang_v_desvio[2] = +2.8f;
      p->i_rms[0] = 14.0f; p->i_rms[1] = 10.0f; p->i_rms[2] = 5.5f;
      break;
    case CENARIO_HARMONICAS:
      p->harm_v = HARM_V_ALTO; p->harm_i = HARM_I_ALTO;
      break;
    case CENARIO_FREQ_OSCILANDO:
      p->f_osc_amp = 0.45f; p->f_osc_freq = 0.12f;
      break;
    case CENARIO_FP_BAIXO_INDUTIVO:
      p->i_rms[0] = 8.50f; p->i_rms[1] = 8.40f; p->i_rms[2] = 8.60f;
      p->phi_deg[0] = 49.5f; p->phi_deg[1] = 49.0f; p->phi_deg[2] = 50.0f;
      break;
    case CENARIO_FP_CAPACITIVO:
      p->i_rms[0] = 6.20f; p->i_rms[1] = 6.15f; p->i_rms[2] = 6.25f;
      p->phi_deg[0] = -26.0f; p->phi_deg[1] = -25.8f; p->phi_deg[2] = -26.2f;
      break;
    case CENARIO_SOBRETENSAO:
      p->v_rms[0] = 138.5f; p->v_rms[1] = 139.2f; p->v_rms[2] = 137.8f;
      break;
    default: break;
  }
}

static inline float sim_onda(float amp, float ang, const uint8_t *ord, const float *pes, uint8_t q) {
  float v = sin_rapido(ang);
  for (uint8_t i = 0; i < q; i++) v += pes[i] * sin_rapido((float)ord[i] * ang);
  return amp * v;
}

static bool aquisicao_iniciar() {
  if (!s_sin_lut) s_sin_lut = (float *)calloc(513, sizeof(float));
  if (!s_sin_lut) return false;
  for (uint16_t i = 0; i <= 512; i++) s_sin_lut[i] = sinf((TWO_PI_F / 512.0f) * (float)i);
  s_seq_bloco = 0;
#ifdef ARDUINO_ARCH_ESP32
  s_tick_ok = false;
#endif
  return true;
}

static bool aquisicao_ler_bloco(BlocoAmostrasRaw *bloco) {
  ParamsCenario p;
  sim_carregar_cenario((CenarioSimulacao)g_cenario_atual, &p);

  // Compacta apenas harmônicas ativas e calcula amplitudes 1x por bloco
  uint8_t ord_v[NUM_HARMONICAS], ord_i[NUM_HARMONICAS], qv = 0, qi = 0;
  float   pes_v[NUM_HARMONICAS], pes_i[NUM_HARMONICAS], s2v = 1.0f, s2i = 1.0f;
  for (uint8_t k = 0; k < NUM_HARMONICAS; k++) {
    if (p.harm_v[k] > 0.0f) { ord_v[qv] = k + HARMONICA_MIN; pes_v[qv++] = p.harm_v[k]; s2v += p.harm_v[k] * p.harm_v[k]; }
    if (p.harm_i[k] > 0.0f) { ord_i[qi] = k + HARMONICA_MIN; pes_i[qi++] = p.harm_i[k]; s2i += p.harm_i[k] * p.harm_i[k]; }
  }
  const float fv = 1.4142135624f / sqrtf(s2v), fi = 1.4142135624f / sqrtf(s2i);
  const float nv = (SCT013_N_VOLTAS > 0) ? (float)SCT013_N_VOLTAS : 1.0f;
  const float ts = 1.0f / (float)TAXA_AMOSTRAGEM_CH_HZ;
  const float d_osc = TWO_PI_F * p.f_osc_freq * ts;

  float av[3], ai[3], bp[3], pr[3];
  for (uint8_t f = 0; f < 3; f++) {
    av[f] = p.v_rms[f] * fv * (1000.0f / CALIB_V_POR_VOLT_ADC[f]);
    ai[f] = p.i_rms[f] * fi * ((1000.0f * nv) / CALIB_A_POR_VOLT_ADC[f]);
    bp[f] = (-120.0f * (float)f + p.ang_v_desvio[f]) * GRAUS_PARA_RAD;
    pr[f] = p.phi_deg[f] * GRAUS_PARA_RAD;
  }

  for (uint16_t i = 0; i < TAMANHO_JANELA_FFT; i++) {
    const float w_inst = TWO_PI_F * (p.f_base + p.f_osc_amp * sin_rapido(s_osc_theta));
    const float dt_ang = w_inst * ATRASO_DMA_CH_SEG;

    for (uint8_t f = 0; f < 3; f++) {
      const uint8_t cv = 2 * f, ci = cv + 1;
      const float ang_v = s_theta + dt_ang * (float)cv + bp[f];
      const float ang_i = s_theta + dt_ang * (float)ci + bp[f] - pr[f];
      bloco->raw[cv][i] = sim_mv_para_raw(OFFSET_NOMINAL_V_MV + sim_onda(av[f], ang_v, ord_v, pes_v, qv) + sim_ruido(p.ruido_mv));
      bloco->raw[ci][i] = sim_mv_para_raw(OFFSET_NOMINAL_I_MV + sim_onda(ai[f], ang_i, ord_i, pes_i, qi) + sim_ruido(p.ruido_mv));
    }

    s_theta += w_inst * ts;       if (s_theta >= TWO_PI_F) s_theta -= TWO_PI_F;
    s_osc_theta += d_osc;         if (s_osc_theta >= TWO_PI_F) s_osc_theta -= TWO_PI_F;
  }

  bloco->sequencia = ++s_seq_bloco;
#ifdef ARDUINO_ARCH_ESP32
  const TickType_t periodo = pdMS_TO_TICKS(133), agora = xTaskGetTickCount();
  if (!s_tick_ok || (agora - s_ultimo_tick) > (periodo * 2)) {
    s_ultimo_tick = agora; s_tick_ok = true;
    vTaskDelay(pdMS_TO_TICKS(20));
  } else {
    vTaskDelayUntil(&s_ultimo_tick, periodo);
  }
#endif
  return true;
}

static inline float aquisicao_raw_para_mv(uint16_t r) { return (float)(r > ADC_MAX_RAW ? ADC_MAX_RAW : r) * RAW_PARA_MV; }
static const char*  aquisicao_nome_modo() { return "SIMULADO (ADC 12-bit + 21.7us)"; }
static uint32_t     aquisicao_overruns()  { return 0; }

#elif defined(ARDUINO_ARCH_ESP32) // MODO_ADC_DMA (Hardware Real)

static const adc_channel_t CANAIS_ADC1[NUM_CANAIS_ADC] = {
  ADC_CHANNEL_0, ADC_CHANNEL_3, ADC_CHANNEL_6, ADC_CHANNEL_7, ADC_CHANNEL_4, ADC_CHANNEL_5
};
static const uint32_t DMA_FRAME_BYTES = NUM_CANAIS_ADC * 128 * SOC_ADC_DIGI_RESULT_BYTES;

static int8_t  s_ch_para_slot[10];
static adc_continuous_handle_t s_adc_hdl = NULL;
static adc_cali_handle_t       s_cali_hdl = NULL;
static bool      s_cali_ok = false;
static uint16_t *s_lut_mv = NULL;
static uint8_t  *s_dma_buf = NULL;
static uint32_t  s_dma_overruns = 0, s_seq_bloco = 0;

static bool aquisicao_iniciar() {
  if (!s_lut_mv)  s_lut_mv  = (uint16_t *)calloc(ADC_MAX_RAW + 1, sizeof(uint16_t));
  if (!s_dma_buf) s_dma_buf = (uint8_t  *)heap_caps_calloc(1, DMA_FRAME_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  if (!s_lut_mv || !s_dma_buf) return false;

  for (uint8_t i = 0; i < 10; i++) s_ch_para_slot[i] = -1;
  for (uint8_t s = 0; s < NUM_CANAIS_ADC; s++) s_ch_para_slot[(uint8_t)CANAIS_ADC1[s]] = (int8_t)s;

  s_cali_ok = false;
#if ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
  adc_cali_line_fitting_config_t ccfg = {};
  ccfg.unit_id = ADC_UNIT_1; ccfg.atten = ADC_ATTEN_DB_12; ccfg.bitwidth = ADC_BITWIDTH_12;
  #if CONFIG_IDF_TARGET_ESP32
  ccfg.default_vref = 1100;
  #endif
  s_cali_ok = (adc_cali_create_scheme_line_fitting(&ccfg, &s_cali_hdl) == ESP_OK);
#elif ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
  adc_cali_curve_fitting_config_t ccfg = {};
  ccfg.unit_id = ADC_UNIT_1; ccfg.atten = ADC_ATTEN_DB_12; ccfg.bitwidth = ADC_BITWIDTH_12;
  s_cali_ok = (adc_cali_create_scheme_curve_fitting(&ccfg, &s_cali_hdl) == ESP_OK);
#endif

  for (uint16_t r = 0; r <= ADC_MAX_RAW; r++) {
    int mv = 0;
    if (s_cali_ok && adc_cali_raw_to_voltage(s_cali_hdl, (int)r, &mv) == ESP_OK)
      s_lut_mv[r] = (uint16_t)(mv < 0 ? 0 : (mv > 65535 ? 65535 : mv));
    else
      s_lut_mv[r] = (uint16_t)((float)r * RAW_PARA_MV + 0.5f);
  }

  adc_continuous_handle_cfg_t hcfg = {};
  hcfg.max_store_buf_size = DMA_FRAME_BYTES * 4;
  hcfg.conv_frame_size    = DMA_FRAME_BYTES;
  hcfg.flags.flush_pool   = 1;
  if (adc_continuous_new_handle(&hcfg, &s_adc_hdl) != ESP_OK) return false;

  adc_digi_pattern_config_t pat[NUM_CANAIS_ADC] = {};
  for (uint8_t i = 0; i < NUM_CANAIS_ADC; i++) {
    pat[i].atten = ADC_ATTEN_DB_12; pat[i].channel = (uint8_t)CANAIS_ADC1[i];
    pat[i].unit  = ADC_UNIT_1;      pat[i].bit_width = SOC_ADC_DIGI_MAX_BITWIDTH;
  }

  adc_continuous_config_t dcfg = {};
  dcfg.pattern_num = NUM_CANAIS_ADC; dcfg.adc_pattern = pat;
  dcfg.sample_freq_hz = TAXA_DMA_AGREGADA_HZ; dcfg.conv_mode = ADC_CONV_SINGLE_UNIT_1;
#if CONFIG_IDF_TARGET_ESP32
  dcfg.format = ADC_DIGI_OUTPUT_FORMAT_TYPE1;
#else
  dcfg.format = ADC_DIGI_OUTPUT_FORMAT_TYPE2;
#endif
  if (adc_continuous_config(s_adc_hdl, &dcfg) != ESP_OK) return false;
  if (adc_continuous_start(s_adc_hdl) != ESP_OK) return false;
  s_dma_overruns = 0; s_seq_bloco = 0;
  return true;
}

static bool aquisicao_ler_bloco(BlocoAmostrasRaw *bloco) {
  if (!s_adc_hdl) return false;
  const uint8_t MASK_COMPLETA = (uint8_t)((1u << NUM_CANAIS_ADC) - 1u); // 0x3F para 6 canais
  uint16_t idx = 0, frame[NUM_CANAIS_ADC] = {0};
  uint8_t  mask_frame = 0;

  while (idx < TAMANHO_JANELA_FFT) {
    uint32_t lidos = 0;
    esp_err_t err = adc_continuous_read(s_adc_hdl, s_dma_buf, DMA_FRAME_BYTES, &lidos, 500);
    if (err == ESP_ERR_TIMEOUT) { s_dma_overruns++; continue; }
    if (err == ESP_ERR_INVALID_STATE) {
      s_dma_overruns++;
      adc_continuous_flush_pool(s_adc_hdl);
      mask_frame = 0;
      continue;
    }
    if (err != ESP_OK) { s_dma_overruns++; return false; }

    for (uint32_t pos = 0; pos + SOC_ADC_DIGI_RESULT_BYTES <= lidos; pos += SOC_ADC_DIGI_RESULT_BYTES) {
      const adc_digi_output_data_t *p = (const adc_digi_output_data_t *)&s_dma_buf[pos];
#if CONFIG_IDF_TARGET_ESP32
      uint8_t ch = p->type1.channel; uint16_t val = p->type1.data;
#else
      uint8_t ch = p->type2.channel; uint16_t val = p->type2.data;
#endif
      if (ch >= 10) continue;
      int8_t slot = s_ch_para_slot[ch];
      if (slot < 0) continue;

      const uint8_t bit = (uint8_t)(1u << slot);
      // No ESP32 clássico, o DMA I2S0 entrega pares de 16 bits invertidos (1,0,3,2,5,4);
      // usar máscara de bits aceita qualquer ordem dentro da varredura sem descartar amostras.
      if (mask_frame & bit) {
        s_dma_overruns++;
        mask_frame = 0;
      }
      frame[slot] = val;
      mask_frame |= bit;
      if (mask_frame == MASK_COMPLETA) {
        for (uint8_t c = 0; c < NUM_CANAIS_ADC; c++) bloco->raw[c][idx] = frame[c];
        mask_frame = 0;
        if (++idx >= TAMANHO_JANELA_FFT) break;
      }
    }
  }
  bloco->sequencia = ++s_seq_bloco;
  return true;
}

static inline float aquisicao_raw_para_mv(uint16_t r) { return (float)s_lut_mv[r > ADC_MAX_RAW ? ADC_MAX_RAW : r]; }
static const char*  aquisicao_nome_modo() { return s_cali_ok ? "ADC1_DMA_REAL (eFuse OK)" : "ADC1_DMA_REAL (linear)"; }
static uint32_t     aquisicao_overruns()  { return s_dma_overruns; }

#endif

// ============================================================================
//  2. MOTOR DSP (100% FLOAT FPU + 3x FFT REAL-PAIR + COMPENSAÇÃO 21,7 µs)
// ============================================================================

// Parâmetros de calibração em RAM (carregados do config.h e sobrescritos pela NVS)
static float   g_calib_v[3] = { CALIB_V_POR_VOLT_ADC[0], CALIB_V_POR_VOLT_ADC[1], CALIB_V_POR_VOLT_ADC[2] };
static float   g_calib_a[3] = { CALIB_A_POR_VOLT_ADC[0], CALIB_A_POR_VOLT_ADC[1], CALIB_A_POR_VOLT_ADC[2] };
static uint8_t g_voltas_sct = SCT013_N_VOLTAS;

static float (*s_sinais)[TAMANHO_JANELA_FFT] = NULL; // 24 KB na heap
static float  *s_fft_re = NULL;                      // 4 KB (reusado como LPF de Va)
static float  *s_fft_im = NULL;                      // 4 KB
static float  *s_hann   = NULL;                      // 4 KB
static float   s_hist_m2[NUM_CANAIS_ADC], s_hist_m1[NUM_CANAIS_ADC];
static bool    s_tem_hist = false;
static float   s_lpf_b0, s_lpf_b1, s_lpf_b2, s_lpf_a1, s_lpf_a2, s_soma_hann = 1.0f;

static inline float clampf_val(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }

static float envolver_deg(float d) {
  while (d >  180.0f) d -= 360.0f;
  while (d <= -180.0f) d += 360.0f;
  return fabsf(d) < 1e-4f ? 0.0f : d;
}

static void fft_radix2(float *re, float *im, uint16_t n) {
  for (uint16_t i = 1, j = 0; i < n; i++) {
    uint16_t bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      float tr = re[i]; re[i] = re[j]; re[j] = tr;
      float ti = im[i]; im[i] = im[j]; im[j] = ti;
    }
  }
  for (uint16_t len = 2; len <= n; len <<= 1) {
    const uint16_t meio = len >> 1;
    const float ang = -TWO_PI_F / (float)len, wlr = cosf(ang), wli = sinf(ang);
    for (uint16_t i = 0; i < n; i += len) {
      float wr = 1.0f, wi = 0.0f;
      for (uint16_t k = 0; k < meio; k++) {
        const uint16_t a = i + k, b = a + meio;
        const float ur = re[a], ui = im[a];
        const float vr = re[b] * wr - im[b] * wi, vi = re[b] * wi + im[b] * wr;
        re[a] = ur + vr; im[a] = ui + vi;
        re[b] = ur - vr; im[b] = ui - vi;
        const float nwr = wr * wlr - wi * wli;
        wi = wr * wli + wi * wlr; wr = nwr;
      }
    }
  }
}

static bool dsp_iniciar() {
  if (!s_sinais) s_sinais = (float (*)[TAMANHO_JANELA_FFT])calloc(NUM_CANAIS_ADC, sizeof(*s_sinais));
  if (!s_fft_re) s_fft_re = (float *)calloc(TAMANHO_JANELA_FFT, sizeof(float));
  if (!s_fft_im) s_fft_im = (float *)calloc(TAMANHO_JANELA_FFT, sizeof(float));
  if (!s_hann)   s_hann   = (float *)calloc(TAMANHO_JANELA_FFT, sizeof(float));
  if (!s_sinais || !s_fft_re || !s_fft_im || !s_hann) return false;

  s_soma_hann = 0.0f;
  for (uint16_t i = 0; i < TAMANHO_JANELA_FFT; i++) {
    s_hann[i] = 0.5f * (1.0f - cosf(TWO_PI_F * (float)i / (float)TAMANHO_JANELA_FFT));
    s_soma_hann += s_hann[i];
  }
  // Butterworth passa-baixas 2ª ordem, fc = 100 Hz @ 7680 Hz
  const float K = tanf((float)M_PI * 100.0f / (float)TAXA_AMOSTRAGEM_CH_HZ);
  const float K2 = K * K, s2K = 1.4142135624f * K, norm = 1.0f / (1.0f + s2K + K2);
  s_lpf_b0 = K2 * norm; s_lpf_b1 = 2.0f * s_lpf_b0; s_lpf_b2 = s_lpf_b0;
  s_lpf_a1 = 2.0f * (K2 - 1.0f) * norm; s_lpf_a2 = (1.0f - s2K + K2) * norm;
  memset(s_hist_m2, 0, sizeof(s_hist_m2));
  memset(s_hist_m1, 0, sizeof(s_hist_m1));
  s_tem_hist = false;
  return true;
}

// Filtra Va (fase-zero em s_fft_re), mede frequência e retorna índice do trigger da forma_onda
static float medir_freq_e_trigger(const float *va, float va_rms, uint16_t *trig_out) {
  *trig_out = 0;
  if (va_rms < 5.0f) return 0.0f;

  const uint16_t N = TAMANHO_JANELA_FFT;
  float x1 = va[0], x2 = va[0], y1 = va[0], y2 = va[0];
  for (uint16_t i = 0; i < N; i++) {
    float x0 = va[i], y0 = s_lpf_b0 * x0 + s_lpf_b1 * x1 + s_lpf_b2 * x2 - s_lpf_a1 * y1 - s_lpf_a2 * y2;
    s_fft_re[i] = y0; x2 = x1; x1 = x0; y2 = y1; y1 = y0;
  }
  x1 = s_fft_re[N - 1]; x2 = x1; y1 = x1; y2 = x1;
  for (int i = (int)N - 1; i >= 0; i--) {
    float x0 = s_fft_re[i], y0 = s_lpf_b0 * x0 + s_lpf_b1 * x1 + s_lpf_b2 * x2 - s_lpf_a1 * y1 - s_lpf_a2 * y2;
    s_fft_re[i] = y0; x2 = x1; x1 = x0; y2 = y1; y1 = y0;
  }

  float z_ini = -1.0f, z_fim = -1.0f;
  int ult = -80;
  uint16_t cnt = 0;
  for (uint16_t i = 64; i < N - 64; i++) {
    if (s_fft_re[i - 1] < 0.0f && s_fft_re[i] >= 0.0f && ((int)i - ult) >= 80) {
      float den = s_fft_re[i] - s_fft_re[i - 1];
      float z = (float)(i - 1) + (den > 1e-6f ? (-s_fft_re[i - 1] / den) : 0.0f);
      if (cnt == 0) {
        z_ini = z;
        if (i < N - FORMA_ONDA_AMOSTRAS - 1) *trig_out = i;
      }
      z_fim = z; ult = (int)i; cnt++;
    }
  }
  if (cnt < 2 || (z_fim - z_ini) < 10.0f) return FREQ_NOMINAL_HZ;
  float f = ((float)(cnt - 1) * (float)TAXA_AMOSTRAGEM_CH_HZ) / (z_fim - z_ini);
  return (f >= 45.0f && f <= 65.0f) ? f : FREQ_NOMINAL_HZ;
}

static void seq_simetricas(const float re[3], const float im[3], float *m1, float *m2) {
  const float c = -0.5f, s = 0.8660254038f;
  float r1 = re[0] + (c * re[1] - s * im[1]) + (c * re[2] + s * im[2]);
  float i1 = im[0] + (s * re[1] + c * im[1]) + (-s * re[2] + c * im[2]);
  float r2 = re[0] + (c * re[1] + s * im[1]) + (c * re[2] - s * im[2]);
  float i2 = im[0] + (-s * re[1] + c * im[1]) + (s * re[2] + c * im[2]);
  *m1 = sqrtf(r1 * r1 + i1 * i1) * (1.0f / 3.0f);
  *m2 = sqrtf(r2 * r2 + i2 * i2) * (1.0f / 3.0f);
}

static void alinhar_tempo_inplace(float *x, uint16_t n, float alpha, uint8_t ch) {
  float pm2 = x[n - 2], pm1 = x[n - 1];
  if (fabsf(alpha) >= 1e-6f) {
    float u = -alpha;
    float l0 = (u * (u + 1.0f) * (u - 1.0f)) * (-1.0f / 6.0f);
    float l1 = (u * (u + 2.0f) * (u - 1.0f)) * 0.5f;
    float l2 = ((u + 2.0f) * (u + 1.0f) * (u - 1.0f)) * -0.5f;
    float l3 = (u * (u + 2.0f) * (u + 1.0f)) * (1.0f / 6.0f);
    float y0 = s_tem_hist ? s_hist_m2[ch] : x[0];
    float y1 = s_tem_hist ? s_hist_m1[ch] : x[0];
    float y2 = x[0];
    for (uint16_t i = 0; i < n - 1; i++) {
      float y3 = x[i + 1];
      if (i == 0 && !s_tem_hist)      x[i] = y2;
      else if (i == 1 && !s_tem_hist) x[i] = (1.0f - alpha) * y2 + alpha * y1;
      else                            x[i] = l0 * y0 + l1 * y1 + l2 * y2 + l3 * y3;
      y0 = y1; y1 = y2; y2 = y3;
    }
    x[n - 1] = (1.0f - alpha) * y2 + alpha * y1;
  }
  s_hist_m2[ch] = pm2; s_hist_m1[ch] = pm1;
}

// Processa 1 bloco de 1024x6 amostras e acumula direto no Agregador1Hz (zero struct intermediária!)
static void dsp_processar_e_acumular(const BlocoAmostrasRaw *bloco, Agregador1Hz *agg, DiagnosticoADC *diag) {
  const uint16_t N = TAMANHO_JANELA_FFT;
  const float invN = 1.0f / (float)N;
  const float nv   = (g_voltas_sct > 0) ? (float)g_voltas_sct : 1.0f;
  float rms[NUM_CANAIS_ADC];

  // 1) Raw -> mV -> remoção DC -> grandeza física -> RMS (100% float FPU)
  for (uint8_t c = 0; c < NUM_CANAIS_ADC; c++) {
    float s_mv = 0.0f, mn = 1e9f, mx = -1e9f;
    uint32_t s_raw = 0;
    for (uint16_t i = 0; i < N; i++) {
      uint16_t r = bloco->raw[c][i];
      float mv = aquisicao_raw_para_mv(r);
      s_sinais[c][i] = mv;
      s_mv += mv; s_raw += r;
      if (mv < mn) mn = mv;
      if (mv > mx) mx = mv;
    }
    float off = s_mv * invN;

    // RMS em milivolts do canal (usado para deadband e calibração pela Serial)
    float sq_mv = 0.0f;
    for (uint16_t i = 0; i < N; i++) {
      float dm = s_sinais[c][i] - off;
      sq_mv += dm * dm;
    }
    float rms_mv = sqrtf(sq_mv * invN);
    if (diag) {
      diag->offset_mv[c] = off; diag->min_mv[c] = mn; diag->max_mv[c] = mx;
      diag->offset_raw[c] = (float)s_raw * invN; diag->rms_mv[c] = rms_mv;
    }

    const bool eh_corrente = ((c & 1) != 0);
    const float deadband = eh_corrente ? DEADBAND_I_MV : DEADBAND_V_MV;
    if (!CANAL_ATIVO[c] || rms_mv < deadband) {
      memset(s_sinais[c], 0, N * sizeof(float));
      rms[c] = 0.0f;
      continue;
    }

    uint8_t f = c >> 1;
    float ganho = eh_corrente ? ((g_calib_a[f] / nv) * 0.001f) : (g_calib_v[f] * 0.001f);
    for (uint16_t i = 0; i < N; i++) {
      s_sinais[c][i] = (s_sinais[c][i] - off) * ganho;
    }
    rms[c] = rms_mv * ganho;
  }

  // 2) Frequência + índice de trigger da forma_onda (reusa s_fft_re)
  uint16_t trig = 0;
  const float freq = medir_freq_e_trigger(s_sinais[CH_VA], rms[CH_VA], &trig);
  const float f_ref = (freq >= 45.0f && freq <= 65.0f) ? freq : FREQ_NOMINAL_HZ;

  // 3) Fasores fundamentais por recorrência trigonométrica (0 sin/cos no laço!) + compensação 21,7 µs
  float fre[NUM_CANAIS_ADC] = {0}, fim[NUM_CANAIS_ADC] = {0};
  const float w_ref = TWO_PI_F * f_ref / (float)TAXA_AMOSTRAGEM_CH_HZ;
  const float cw = cosf(w_ref), sw = sinf(w_ref);
  float cr = 1.0f, ci = 0.0f;
  for (uint16_t i = 0; i < N; i++) {
    const float wc = s_hann[i] * cr, ws = s_hann[i] * ci;
    for (uint8_t c = 0; c < NUM_CANAIS_ADC; c++) {
      fre[c] += s_sinais[c][i] * wc;
      fim[c] -= s_sinais[c][i] * ws;
    }
    const float ncr = cr * cw - ci * sw;
    ci = cr * sw + ci * cw; cr = ncr;
  }

  const float esc = 2.0f / s_soma_hann;
  for (uint8_t c = 0; c < NUM_CANAIS_ADC; c++) {
    float r0 = fre[c] * esc, i0 = fim[c] * esc;
    float phi = -TWO_PI_F * f_ref * ((float)c * ATRASO_DMA_CH_SEG);
    if (c & 1) phi += CALIB_FASE_EXTRA_DEG[c >> 1] * GRAUS_PARA_RAD;
    float cs = cosf(phi), sn = sinf(phi);
    fre[c] = r0 * cs - i0 * sn;
    fim[c] = r0 * sn + i0 * cs;
  }

  // Assimetria (componentes simétricas)
  const float vre[3] = {fre[CH_VA], fre[CH_VB], fre[CH_VC]}, vim[3] = {fim[CH_VA], fim[CH_VB], fim[CH_VC]};
  const float ire[3] = {fre[CH_IA], fre[CH_IB], fre[CH_IC]}, iim[3] = {fim[CH_IA], fim[CH_IB], fim[CH_IC]};
  float v1, v2, i1, i2;
  seq_simetricas(vre, vim, &v1, &v2);
  seq_simetricas(ire, iim, &i1, &i2);

  // 4) 3x FFT complexa empacotando (Vp + j*Ip) -> 2x mais rápido que 6 FFTs separadas!
  const float bin_por_h = f_ref / RESOLUCAO_FFT_HZ;
  const int k1 = (int)(bin_por_h + 0.5f);
  for (uint8_t f = 0; f < 3; f++) {
    const uint8_t cv = 2 * f, ci_ch = cv + 1;
    const bool v_ok = (rms[cv] >= 5.0f), i_ok = (rms[ci_ch] >= 0.02f);
    if (!v_ok && !i_ok) continue;

    for (uint16_t i = 0; i < N; i++) {
      s_fft_re[i] = v_ok ? (s_sinais[cv][i]    * s_hann[i]) : 0.0f;
      s_fft_im[i] = i_ok ? (s_sinais[ci_ch][i] * s_hann[i]) : 0.0f;
    }
    fft_radix2(s_fft_re, s_fft_im, N);

    // Energia da fundamental (subgrupo +-2 bins) usando simetria conjugada de sinais reais
    float e1v = 0.0f, e1i = 0.0f;
    for (int k = k1 - 2; k <= k1 + 2; k++) {
      if (k >= 1 && k < N / 2) {
        const float a = s_fft_re[k], b = s_fft_im[k], c = s_fft_re[N - k], d = s_fft_im[N - k];
        e1v += (a + c) * (a + c) + (b - d) * (b - d);
        e1i += (b + d) * (b + d) + (c - a) * (c - a);
      }
    }

    float etot_v = 0.0f, etot_i = 0.0f;
    for (uint8_t ord = HARMONICA_MIN; ord <= HARMONICA_MAX; ord++) {
      const int kh = (int)((float)ord * bin_por_h + 0.5f);
      float ehv = 0.0f, ehi = 0.0f;
      for (int k = kh - 2; k <= kh + 2; k++) {
        if (k >= 1 && k < N / 2) {
          const float a = s_fft_re[k], b = s_fft_im[k], c = s_fft_re[N - k], d = s_fft_im[N - k];
          ehv += (a + c) * (a + c) + (b - d) * (b - d);
          ehi += (b + d) * (b + d) + (c - a) * (c - a);
        }
      }
      const uint8_t hidx = ord - HARMONICA_MIN;
      if (v_ok && e1v > 1e-6f) { agg->h2[cv][hidx]    += 10000.0f * (ehv / e1v); etot_v += ehv; }
      if (i_ok && e1i > 1e-6f) { agg->h2[ci_ch][hidx] += 10000.0f * (ehi / e1i); etot_i += ehi; }
    }
    if (v_ok && e1v > 1e-6f) agg->thdv2[f] += 10000.0f * (etot_v / e1v);
    if (i_ok && e1i > 1e-6f) agg->thdi2[f] += 10000.0f * (etot_i / e1i);
  }

  // 5) Alinhamento temporal cúbico (para P verdadeira, Kirchhoff i_N e forma_onda)
  for (uint8_t c = 0; c < NUM_CANAIS_ADC; c++) {
    float alpha = (float)c * (1.0f / (float)NUM_CANAIS_ADC);
    if (c & 1) {
      alpha = clampf_val(alpha - (CALIB_FASE_EXTRA_DEG[c >> 1] * (1.0f / 360.0f)) * ((float)TAXA_AMOSTRAGEM_CH_HZ / f_ref), 0.0f, 0.99f);
    }
    alinhar_tempo_inplace(s_sinais[c], N, alpha, c);
  }
  s_tem_hist = true;

  // 6) Kirchhoff i_N, P ativa e acumulação direta no agregador de 1 Hz
  float s_in2 = 0.0f;
  for (uint16_t i = 0; i < N; i++) {
    float in = -(s_sinais[CH_IA][i] + s_sinais[CH_IB][i] + s_sinais[CH_IC][i]);
    s_in2 += in * in;
  }

  const float ang_va = (rms[CH_VA] >= 5.0f) ? atan2f(fim[CH_VA], fre[CH_VA]) : 0.0f;
  agg->n++;
  agg->freq += freq;
  agg->in2  += s_in2 * invN;
  agg->av   += (v1 > 1.0f)  ? (100.0f * v2 / v1) : 0.0f;
  agg->ai   += (i1 > 0.02f) ? (100.0f * i2 / i1) : 0.0f;

  for (uint8_t f = 0; f < 3; f++) {
    const uint8_t cv = 2 * f, ci_ch = cv + 1;
    float svi = 0.0f;
    for (uint16_t i = 0; i < N; i++) svi += s_sinais[cv][i] * s_sinais[ci_ch][i];

    agg->v2[f] += rms[cv] * rms[cv];
    agg->i2[f] += rms[ci_ch] * rms[ci_ch];
    agg->p[f]  += (svi * invN) * 0.001f;
    agg->q[f]  += 0.0005f * (fim[cv] * fre[ci_ch] - fre[cv] * fim[ci_ch]);

    const float av = (f == 0 || rms[cv] < 5.0f) ? 0.0f : (atan2f(fim[cv], fre[cv]) - ang_va);
    const float ai = (rms[ci_ch] < 0.02f || rms[CH_VA] < 5.0f) ? 0.0f : (atan2f(fim[ci_ch], fre[ci_ch]) - ang_va);
    agg->vc[f] += cosf(av); agg->vs[f] += sinf(av);
    agg->ic[f] += cosf(ai); agg->is[f] += sinf(ai);
  }

  memcpy(agg->fo_va, &s_sinais[CH_VA][trig], sizeof(agg->fo_va));
  memcpy(agg->fo_ia, &s_sinais[CH_IA][trig], sizeof(agg->fo_ia));
  agg->fo_ok = true;
}

static bool agg_finalizar(
  Agregador1Hz *a, uint32_t seq, const char *ts_utc,
  bool inc_h, bool inc_fo, PacoteMedicao *pac, SnapshotFormaOnda *fo
) {
  if (a->n == 0) return false;
  memset(pac, 0, sizeof(*pac));
  const float inv = 1.0f / (float)a->n;
  pac->sequencia = seq;
  if (ts_utc && ts_utc[0]) strncpy(pac->timestamp_utc, ts_utc, sizeof(pac->timestamp_utc) - 1);
  pac->frequencia_hz    = a->freq * inv;
  pac->neutro_i_rms     = sqrtf(a->in2 * inv);
  pac->assimetria_v_pct = a->av * inv;
  pac->assimetria_i_pct = a->ai * inv;

  float pt = 0.0f, qt = 0.0f, st = 0.0f;
  for (uint8_t f = 0; f < 3; f++) {
    MetricasFase *m = &pac->fases[f];
    m->v_rms     = sqrtf(a->v2[f] * inv);
    m->i_rms     = sqrtf(a->i2[f] * inv);
    m->p_kw      = a->p[f] * inv;
    m->q_kvar    = a->q[f] * inv;
    m->s_kva     = (m->v_rms * m->i_rms) * 0.001f;
    m->fp        = (m->s_kva > 0.001f) ? clampf_val(fabsf(m->p_kw) / m->s_kva, 0.0f, 1.0f) : 1.0f;
    m->thd_v_pct = sqrtf(a->thdv2[f] * inv);
    m->thd_i_pct = sqrtf(a->thdi2[f] * inv);
    m->angulo_v_deg = (f == 0) ? 0.0f : envolver_deg(atan2f(a->vs[f], a->vc[f]) * RAD_PARA_GRAUS);
    m->angulo_i_deg = (m->i_rms >= 0.02f) ? envolver_deg(atan2f(a->is[f], a->ic[f]) * RAD_PARA_GRAUS) : 0.0f;
    pt += m->p_kw; qt += m->q_kvar; st += m->s_kva;
  }
  pac->total_p_kw = pt; pac->total_q_kvar = qt; pac->total_s_kva = st;
  pac->total_fp   = (st > 0.001f) ? clampf_val(fabsf(pt) / st, 0.0f, 1.0f) : 1.0f;

  pac->incluir_harmonicas = inc_h;
  if (inc_h) {
    for (uint8_t c = 0; c < NUM_CANAIS_ADC; c++)
      for (uint8_t h = 0; h < NUM_HARMONICAS; h++)
        pac->harmonicas_cpct[c][h] = (uint16_t)clampf_val(sqrtf(a->h2[c][h] * inv) * 100.0f + 0.5f, 0.0f, 65535.0f);
  }
  pac->incluir_forma_onda = inc_fo && a->fo_ok;
  if (fo && a->fo_ok) {
    fo->sequencia = seq; fo->taxa_hz = TAXA_AMOSTRAGEM_CH_HZ;
    memcpy(fo->v_a, a->fo_va, sizeof(fo->v_a));
    memcpy(fo->i_a, a->fo_ia, sizeof(fo->i_a));
    fo->valida = true;
  }
  memset(a, 0, sizeof(*a));
  return true;
}

// ============================================================================
//  3. BUFFER CIRCULAR EM RAM (45 PACOTES) + SERIALIZADOR JSON (SEÇÃO 6.2)
// ============================================================================

struct BufferRAM {
  PacoteMedicao *itens;
  uint16_t cabeca, cauda, qtd;
  uint32_t descartados;
#ifdef ARDUINO_ARCH_ESP32
  SemaphoreHandle_t mtx;
#endif
};

static BufferRAM g_buf_ram;

static bool buf_iniciar() {
  PacoteMedicao *ptr = g_buf_ram.itens ? g_buf_ram.itens
                     : (PacoteMedicao *)calloc(BUFFER_RAM_CAPACIDADE, sizeof(PacoteMedicao));
  if (!ptr) return false;
#ifdef ARDUINO_ARCH_ESP32
  SemaphoreHandle_t mtx = g_buf_ram.mtx ? g_buf_ram.mtx : xSemaphoreCreateMutex();
  if (!mtx) return false;
#endif
  memset(&g_buf_ram, 0, sizeof(g_buf_ram));
  g_buf_ram.itens = ptr;
#ifdef ARDUINO_ARCH_ESP32
  g_buf_ram.mtx = mtx;
#endif
  return true;
}

static inline void buf_lock()   {
#ifdef ARDUINO_ARCH_ESP32
  if (g_buf_ram.mtx) xSemaphoreTake(g_buf_ram.mtx, portMAX_DELAY);
#endif
}
static inline void buf_unlock() {
#ifdef ARDUINO_ARCH_ESP32
  if (g_buf_ram.mtx) xSemaphoreGive(g_buf_ram.mtx);
#endif
}

static void buf_enfileirar(const PacoteMedicao *p) {
  buf_lock();
  if (g_buf_ram.qtd >= BUFFER_RAM_CAPACIDADE) {
    g_buf_ram.cabeca = (uint16_t)((g_buf_ram.cabeca + 1) % BUFFER_RAM_CAPACIDADE);
    g_buf_ram.qtd--; g_buf_ram.descartados++;
  }
  g_buf_ram.itens[g_buf_ram.cauda] = *p;
  g_buf_ram.cauda = (uint16_t)((g_buf_ram.cauda + 1) % BUFFER_RAM_CAPACIDADE);
  g_buf_ram.qtd++;
  buf_unlock();
}

static bool buf_espiar(PacoteMedicao *dst) {
  buf_lock(); bool ok = (g_buf_ram.qtd > 0);
  if (ok) *dst = g_buf_ram.itens[g_buf_ram.cabeca];
  buf_unlock(); return ok;
}

static bool buf_desenfileirar() {
  buf_lock(); bool ok = (g_buf_ram.qtd > 0);
  if (ok) { g_buf_ram.cabeca = (uint16_t)((g_buf_ram.cabeca + 1) % BUFFER_RAM_CAPACIDADE); g_buf_ram.qtd--; }
  buf_unlock(); return ok;
}

static uint16_t buf_qtd()  { buf_lock(); uint16_t q = g_buf_ram.qtd; buf_unlock(); return q; }
static uint32_t buf_desc() { buf_lock(); uint32_t d = g_buf_ram.descartados; buf_unlock(); return d; }

static inline float jfloat(float v) { return (!isfinite(v) || fabsf(v) < 1e-6f) ? 0.0f : v; }

static void jfmt(JsonWriter *w, const char *fmt, ...) {
  if (w->ovf) return;
  size_t rem = w->cap - w->pos;
  va_list ap; va_start(ap, fmt);
  int n = vsnprintf(w->p + w->pos, rem, fmt, ap);
  va_end(ap);
  if (n < 0 || (size_t)n >= rem) w->ovf = true;
  else w->pos += (size_t)n;
}

static void jfase(JsonWriter *w, const char *k, const MetricasFase *m, bool comma) {
  jfmt(w, "\"%s\":{\"v_rms\":%.2f,\"i_rms\":%.3f,\"p_kw\":%.4f,\"q_kvar\":%.4f,"
          "\"s_kva\":%.4f,\"fp\":%.3f,\"thd_v_pct\":%.2f,\"thd_i_pct\":%.2f,"
          "\"angulo_v_deg\":%.2f,\"angulo_i_deg\":%.2f}%s",
       k, jfloat(m->v_rms), jfloat(m->i_rms), jfloat(m->p_kw), jfloat(m->q_kvar),
       jfloat(m->s_kva), jfloat(m->fp), jfloat(m->thd_v_pct), jfloat(m->thd_i_pct),
       jfloat(m->angulo_v_deg), jfloat(m->angulo_i_deg), comma ? "," : "");
}

static void jharm(JsonWriter *w, const char *k, const uint16_t cp[NUM_HARMONICAS], bool comma) {
  jfmt(w, "\"%s\":[", k);
  for (uint8_t i = 0; i < NUM_HARMONICAS; i++) jfmt(w, i ? ",%.2f" : "%.2f", (float)cp[i] * 0.01f);
  jfmt(w, "]%s", comma ? "," : "");
}

static size_t serializar_json(
  const char *dev_id, const PacoteMedicao *p, const SnapshotFormaOnda *fo, char *out, size_t cap
) {
  if (!p || !out || cap < 256) return 0;
  JsonWriter w = { out, cap, 0, false };

  jfmt(&w, "{\"device_id\":\"%s\",", dev_id);
  if (p->timestamp_utc[0]) jfmt(&w, "\"timestamp\":\"%s\",", p->timestamp_utc);
  else                     jfmt(&w, "\"timestamp\":null,");
  jfmt(&w, "\"frequencia_hz\":%.3f,\"fases\":{", jfloat(p->frequencia_hz));
  jfase(&w, "a", &p->fases[0], true);
  jfase(&w, "b", &p->fases[1], true);
  jfase(&w, "c", &p->fases[2], false);
  jfmt(&w, "},\"neutro\":{\"i_rms\":%.3f,\"origem\":\"kirchhoff\"},"
           "\"terra\":{\"v_rms\":null,\"i_rms\":null},"
           "\"totais\":{\"p_kw\":%.4f,\"q_kvar\":%.4f,\"s_kva\":%.4f,"
           "\"fp\":%.3f,\"assimetria_v_pct\":%.2f,\"assimetria_i_pct\":%.2f}",
       jfloat(p->neutro_i_rms), jfloat(p->total_p_kw), jfloat(p->total_q_kvar),
       jfloat(p->total_s_kva), jfloat(p->total_fp), jfloat(p->assimetria_v_pct), jfloat(p->assimetria_i_pct));

  if (p->incluir_harmonicas) {
    jfmt(&w, ",\"harmonicas\":{\"ordens\":[");
    for (uint8_t o = HARMONICA_MIN; o <= HARMONICA_MAX; o++) jfmt(&w, o == HARMONICA_MIN ? "%u" : ",%u", o);
    jfmt(&w, "],");
    jharm(&w, "v_a", p->harmonicas_cpct[CH_VA], true);  jharm(&w, "v_b", p->harmonicas_cpct[CH_VB], true);
    jharm(&w, "v_c", p->harmonicas_cpct[CH_VC], true);  jharm(&w, "i_a", p->harmonicas_cpct[CH_IA], true);
    jharm(&w, "i_b", p->harmonicas_cpct[CH_IB], true);  jharm(&w, "i_c", p->harmonicas_cpct[CH_IC], false);
    jfmt(&w, "}");
  }

  if (p->incluir_forma_onda && fo && fo->valida) {
    jfmt(&w, ",\"forma_onda\":{\"taxa_hz\":%lu,\"v_a\":[", (unsigned long)fo->taxa_hz);
    for (uint16_t i = 0; i < FORMA_ONDA_AMOSTRAS; i++) jfmt(&w, i ? ",%.1f" : "%.1f", jfloat(fo->v_a[i]));
    jfmt(&w, "],\"i_a\":[");
    for (uint16_t i = 0; i < FORMA_ONDA_AMOSTRAS; i++) jfmt(&w, i ? ",%.2f" : "%.2f", jfloat(fo->i_a[i]));
    jfmt(&w, "]}");
  }

  jfmt(&w, "}");
  if (w.ovf) { out[0] = '\0'; return 0; }
  return w.pos;
}

// ============================================================================
//  4. WI-FI, NTP, HTTP POST, CONSOLE SERIAL E TASKS DUAL-CORE (ESP32)
// ============================================================================
#ifdef ARDUINO_ARCH_ESP32

static SemaphoreHandle_t g_mtx_estado = NULL;
static PacoteMedicao     g_ult_pacote, s_pac_c1, s_pac_c0;
static SnapshotFormaOnda g_ult_forma,  s_fo_c1,  s_fo_c0;
static DiagnosticoADC    g_ult_diag,   s_diag_c1, s_diag_c0;
static bool              g_novo_pacote = false;

static BlocoAmostrasRaw *s_bloco_c1 = NULL;
static Agregador1Hz     *s_agg_c1   = NULL;
static char             *s_json_buf = NULL;

static bool     g_http_ativo  = (HABILITAR_WIFI_HTTP != 0), g_ntp_cfg = false;
static uint32_t g_ult_wifi_ms = 0, g_prox_http_ms = 0, g_enviados_ok = 0, g_falhas_http = 0;
static int16_t  g_ult_http_code = 0;
static bool     g_auto_resumo = SERIAL_AUTO_RESUMO_INICIO, g_auto_json = SERIAL_AUTO_JSON_INICIO;
static bool     g_demo_auto   = DEMO_AUTO_INICIO;
static uint32_t g_demo_seg    = 0;

static void obter_timestamp_utc(char *dst, size_t cap) {
  dst[0] = '\0';
  time_t agora = 0; time(&agora);
  if (agora < 1704067200 || cap < 21) return;
  struct tm t; gmtime_r(&agora, &t);
  strftime(dst, cap, "%Y-%m-%dT%H:%M:%SZ", &t);
}

static void rede_manter_e_enviar() {
  if (!g_http_ativo) return;

  if (WiFi.status() != WL_CONNECTED) {
    uint32_t agora = millis();
    if (g_ult_wifi_ms == 0 || (agora - g_ult_wifi_ms) >= WIFI_RECONNECT_MS) {
      g_ult_wifi_ms = agora;
      Serial.printf("[REDE] Conectando ao Wi-Fi \"%s\"...\n", WIFI_SSID);
      WiFi.mode(WIFI_STA); WiFi.setSleep(false); WiFi.begin(WIFI_SSID, WIFI_SENHA);
    }
    return;
  }

  if (!g_ntp_cfg) {
    configTime(0, 0, NTP_SERVIDOR_1, NTP_SERVIDOR_2);
    g_ntp_cfg = true;
    Serial.printf("[REDE] Wi-Fi OK! IP: %s\n", WiFi.localIP().toString().c_str());
  }

  if (millis() < g_prox_http_ms) return;
  PacoteMedicao p;
  if (!buf_espiar(&p)) return;

  uint16_t ocup = buf_qtd();
  const SnapshotFormaOnda *fo = (ocup == 1 && s_fo_c0.valida && s_fo_c0.sequencia == p.sequencia) ? &s_fo_c0 : NULL;
  if (!fo) p.incluir_forma_onda = false;

  size_t len = serializar_json(DEVICE_ID, &p, fo, s_json_buf, TAMANHO_BUFFER_JSON);
  if (len == 0) { buf_desenfileirar(); g_falhas_http++; return; }

  HTTPClient http;
  http.setConnectTimeout(HTTP_TIMEOUT_MS);
  http.setTimeout(HTTP_TIMEOUT_MS);
  if (!http.begin(API_URL)) { g_falhas_http++; g_prox_http_ms = millis() + HTTP_RETRY_BACKOFF_MS; return; }
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Device-Key", DEVICE_API_KEY);

  int code = http.POST((uint8_t *)s_json_buf, len);
  g_ult_http_code = (int16_t)code;
  if (code >= 200 && code < 300) {
    buf_desenfileirar(); g_enviados_ok++;
    g_prox_http_ms = (ocup > 1) ? (millis() + 50) : 0;
  } else if (code == 400) {
    Serial.printf("[HTTP] 400 Bad Request: %s\n", http.getString().c_str());
    buf_desenfileirar(); g_falhas_http++; g_prox_http_ms = millis() + HTTP_RETRY_BACKOFF_MS;
  } else {
    g_falhas_http++;
    Serial.printf("[HTTP] Falha POST (code=%d, fila=%u/%u). Retry %lu ms.\n",
                  code, (unsigned)ocup, (unsigned)BUFFER_RAM_CAPACIDADE, (unsigned long)HTTP_RETRY_BACKOFF_MS);
    g_prox_http_ms = millis() + HTTP_RETRY_BACKOFF_MS;
  }
  http.end();
}

// ---------------- CALIBRACAO NVS + SERIAL ----------------
static void cal_carregar_nvs() {
  Preferences prefs;
  if (!prefs.begin("qee_cal", true)) return;
  const char *kv[3] = {"va", "vb", "vc"};
  const char *ki[3] = {"ia", "ib", "ic"};
  for (uint8_t f = 0; f < 3; f++) {
    g_calib_v[f] = prefs.getFloat(kv[f], CALIB_V_POR_VOLT_ADC[f]);
    g_calib_a[f] = prefs.getFloat(ki[f], CALIB_A_POR_VOLT_ADC[f]);
  }
  uint8_t nv = prefs.getUChar("voltas", SCT013_N_VOLTAS);
  if (nv >= 1 && nv <= 20) g_voltas_sct = nv;
  prefs.end();
}

static void cal_salvar_nvs() {
  Preferences prefs;
  if (!prefs.begin("qee_cal", false)) {
    Serial.println(F("[CAL] Erro ao abrir NVS para salvar."));
    return;
  }
  const char *kv[3] = {"va", "vb", "vc"};
  const char *ki[3] = {"ia", "ib", "ic"};
  for (uint8_t f = 0; f < 3; f++) {
    prefs.putFloat(kv[f], g_calib_v[f]);
    prefs.putFloat(ki[f], g_calib_a[f]);
  }
  prefs.putUChar("voltas", g_voltas_sct);
  prefs.end();
}

static void cal_resetar_nvs() {
  Preferences prefs;
  if (prefs.begin("qee_cal", false)) {
    prefs.clear();
    prefs.end();
  }
  for (uint8_t f = 0; f < 3; f++) {
    g_calib_v[f] = CALIB_V_POR_VOLT_ADC[f];
    g_calib_a[f] = CALIB_A_POR_VOLT_ADC[f];
  }
  g_voltas_sct = SCT013_N_VOLTAS;
  Serial.println(F("[CAL] Calibracao restaurada para os padroes de config.h."));
}

static void cal_ajustar_v(uint8_t f, float v_ref) {
  static const char fn[3] = {'A', 'B', 'C'};
  if (f >= 3 || v_ref <= 0.1f) { Serial.println(F("[CAL] Valor de tensao invalido.")); return; }
  float rms_mv = s_diag_c0.rms_mv[2 * f];
  if (rms_mv < 1.0f) {
    Serial.printf("[CAL] Sinal em V%c muito baixo (%.2f mV rms). Verifique o sensor/CANAL_ATIVO.\n", fn[f], rms_mv);
    return;
  }
  g_calib_v[f] = v_ref / (rms_mv * 0.001f);
  cal_salvar_nvs();
  Serial.printf("[CAL] V%c calibrada para %.2f V (rms_adc=%.2f mV -> CALIB_V=%.2f) [salvo na NVS]\n",
                fn[f], v_ref, rms_mv, g_calib_v[f]);
}

static void cal_ajustar_i(uint8_t f, float i_ref_a) {
  static const char fn[3] = {'A', 'B', 'C'};
  if (f >= 3 || i_ref_a <= 0.001f) { Serial.println(F("[CAL] Valor de corrente invalido.")); return; }
  float rms_mv = s_diag_c0.rms_mv[2 * f + 1];
  if (rms_mv < 0.2f) {
    Serial.printf("[CAL] Sinal em I%c muito baixo (%.2f mV rms). Verifique o SCT-013/CANAL_ATIVO.\n", fn[f], rms_mv);
    return;
  }
  float nv = (float)(g_voltas_sct > 0 ? g_voltas_sct : 1);
  g_calib_a[f] = (i_ref_a * nv) / (rms_mv * 0.001f);
  cal_salvar_nvs();
  Serial.printf("[CAL] I%c calibrada para %.3f A (rms_adc=%.2f mV, voltas=%u -> CALIB_A=%.2f) [salvo na NVS]\n",
                fn[f], i_ref_a, rms_mv, (unsigned)g_voltas_sct, g_calib_a[f]);
}

static void imprimir_ajuda() {
  Serial.println(F("\n================ ANALISADOR QEE — ESP32 ================"));
  Serial.printf("Modo: %s\n", aquisicao_nome_modo());
  Serial.println(F("Comandos: ? ajuda | s resumo | j JSON | h harmonicas | w forma_onda"));
  Serial.println(F("          c calib/ADC | n rede/RAM | a auto-resumo | p auto-JSON"));
  Serial.println(F("          d demo auto | e liga/desliga Wi-Fi/HTTP"));
  Serial.println(F("Calibracao (enviar com Nova-linha):"));
  Serial.println(F("          va/vb/vc <V>   | ia/ib/ic <A> | ima/imb/imc <mA>"));
  Serial.println(F("          voltas <N>     | resetcal"));
#if MODO_AQUISICAO == MODO_SIMULADO
  Serial.println(F("Cenarios (0..7):"));
  for (uint8_t i = 0; i < NUM_CENARIOS_SIMULACAO; i++)
    Serial.printf("  %u - %s\n", i, simulador_nome_cenario((CenarioSimulacao)i));
#endif
  Serial.println(F("========================================================\n"));
}

static void imprimir_resumo(const PacoteMedicao *p) {
  if (p->sequencia == 0) { Serial.println(F("Aguardando 1o pacote...")); return; }
  Serial.printf("\n===== Pacote #%lu | %s", (unsigned long)p->sequencia, aquisicao_nome_modo());
#if MODO_AQUISICAO == MODO_SIMULADO
  Serial.printf(" | Cenario %u: %s", g_cenario_atual, simulador_nome_cenario((CenarioSimulacao)g_cenario_atual));
#endif
  Serial.println(F(" ====="));
  Serial.printf("UTC: %s | Freq: %.3f Hz\n", p->timestamp_utc[0] ? p->timestamp_utc : "null", p->frequencia_hz);
  Serial.printf("V RMS (V)  : A=%6.2f  B=%6.2f  C=%6.2f  | Ang V: %+6.2f / %+6.2f / %+6.2f\n",
                p->fases[0].v_rms, p->fases[1].v_rms, p->fases[2].v_rms,
                p->fases[0].angulo_v_deg, p->fases[1].angulo_v_deg, p->fases[2].angulo_v_deg);
  Serial.printf("I RMS (A)  : A=%6.3f  B=%6.3f  C=%6.3f  | In(Kirchhoff)=%.3f A\n",
                p->fases[0].i_rms, p->fases[1].i_rms, p->fases[2].i_rms, p->neutro_i_rms);
  Serial.printf("Potencias  : P=%.3f kW | Q=%+.3f kVAR (%s) | S=%.3f kVA | FP=%.3f\n",
                p->total_p_kw, p->total_q_kvar, p->total_q_kvar >= 0 ? "ind" : "cap", p->total_s_kva, p->total_fp);
  Serial.printf("THD V/I (%%): V=(%.2f, %.2f, %.2f) | I=(%.2f, %.2f, %.2f)\n",
                p->fases[0].thd_v_pct, p->fases[1].thd_v_pct, p->fases[2].thd_v_pct,
                p->fases[0].thd_i_pct, p->fases[1].thd_i_pct, p->fases[2].thd_i_pct);
  Serial.printf("Assimetria : V=%.2f%% | I=%.2f%% | HTTP=%s | Fila RAM=%u/%u\n",
                p->assimetria_v_pct, p->assimetria_i_pct,
                g_http_ativo ? (WiFi.status() == WL_CONNECTED ? "ON" : "SEM_WIFI") : "OFF",
                (unsigned)buf_qtd(), (unsigned)BUFFER_RAM_CAPACIDADE);
}

static void imprimir_json(const PacoteMedicao *p, const SnapshotFormaOnda *fo) {
  if (p->sequencia == 0) return;
  size_t n = serializar_json(DEVICE_ID, p, fo, s_json_buf, TAMANHO_BUFFER_JSON);
  Serial.printf("\n--- JSON (%u bytes) ---\n%s\n", (unsigned)n, s_json_buf);
}

static void imprimir_harmonicas(const PacoteMedicao *p) {
  if (p->sequencia == 0 || !p->incluir_harmonicas) return;
  Serial.println(F("\nOrd |   Va    Vb    Vc  |   Ia    Ib    Ic  (% fundamental)"));
  for (uint8_t i = 0; i < NUM_HARMONICAS; i++)
    Serial.printf("H%02u | %5.2f %5.2f %5.2f | %5.2f %5.2f %5.2f\n", HARMONICA_MIN + i,
                  p->harmonicas_cpct[CH_VA][i]*0.01f, p->harmonicas_cpct[CH_VB][i]*0.01f, p->harmonicas_cpct[CH_VC][i]*0.01f,
                  p->harmonicas_cpct[CH_IA][i]*0.01f, p->harmonicas_cpct[CH_IB][i]*0.01f, p->harmonicas_cpct[CH_IC][i]*0.01f);
}

static void imprimir_diag_adc(const DiagnosticoADC *d) {
  static const char *const nm[6] = {"Va(36)", "Ia(39)", "Vb(34)", "Ib(35)", "Vc(32)", "Ic(33)"};
  Serial.println(F("\nCanal  | Off mV | RMS mV | Min mV | Max mV | Status"));
  for (uint8_t c = 0; c < 6; c++) {
    const char *st = !CANAL_ATIVO[c] ? "INATIVO" :
                     (d->min_mv[c] < 150 || d->max_mv[c] > 2950) ? "CEIFAMENTO!" :
                     (d->min_mv[c] >= 300 && d->max_mv[c] <= 2500) ? "OTIMO" : "OK";
    Serial.printf("%-6s | %6.1f | %6.2f | %6.1f | %6.1f | %s\n",
                  nm[c], d->offset_mv[c], d->rms_mv[c], d->min_mv[c], d->max_mv[c], st);
  }
  Serial.printf("Calib V: [%.2f, %.2f, %.2f] | Calib I: [%.2f, %.2f, %.2f] | Voltas SCT: %u\n",
                g_calib_v[0], g_calib_v[1], g_calib_v[2],
                g_calib_a[0], g_calib_a[1], g_calib_a[2], (unsigned)g_voltas_sct);
  Serial.printf("DSP: %lu us / 133333 us | Overruns DMA: %lu | Heap livre: %lu B\n",
                (unsigned long)d->tempo_dsp_us, (unsigned long)d->overruns_dma, (unsigned long)ESP.getFreeHeap());
}

static void executar_comando_linha(char *cmd) {
  while (*cmd == ' ' || *cmd == '\t') cmd++;
  if (!*cmd) return;
  for (char *p = cmd; *p && *p != ' ' && *p != '\t'; p++) *p = (char)tolower((unsigned char)*p);

  float val = 0.0f;
  if (sscanf(cmd, "va %f", &val) == 1)      cal_ajustar_v(0, val);
  else if (sscanf(cmd, "vb %f", &val) == 1) cal_ajustar_v(1, val);
  else if (sscanf(cmd, "vc %f", &val) == 1) cal_ajustar_v(2, val);
  else if (sscanf(cmd, "ia %f", &val) == 1) cal_ajustar_i(0, val);
  else if (sscanf(cmd, "ib %f", &val) == 1) cal_ajustar_i(1, val);
  else if (sscanf(cmd, "ic %f", &val) == 1) cal_ajustar_i(2, val);
  else if (sscanf(cmd, "ima %f", &val) == 1) cal_ajustar_i(0, val * 0.001f);
  else if (sscanf(cmd, "imb %f", &val) == 1) cal_ajustar_i(1, val * 0.001f);
  else if (sscanf(cmd, "imc %f", &val) == 1) cal_ajustar_i(2, val * 0.001f);
  else if (sscanf(cmd, "voltas %f", &val) == 1) {
    int nv = (int)(val + 0.5f);
    if (nv >= 1 && nv <= 20) {
      g_voltas_sct = (uint8_t)nv;
      cal_salvar_nvs();
      Serial.printf("[CAL] Voltas no SCT-013 ajustadas para %u [salvo na NVS]\n", (unsigned)g_voltas_sct);
    } else {
      Serial.println(F("[CAL] Voltas deve ser entre 1 e 20."));
    }
  } else if (strcmp(cmd, "resetcal") == 0) {
    cal_resetar_nvs();
  } else {
    Serial.printf("[SER] Comando desconhecido: '%s' (digite ? para ajuda)\n", cmd);
  }
}

static void executar_comando_char(char ch) {
  if (ch >= '0' && ch <= '7') {
#if MODO_AQUISICAO == MODO_SIMULADO
    g_cenario_atual = (uint8_t)(ch - '0'); g_demo_seg = 0;
    Serial.printf("\n>>> Cenario %u: %s\n", g_cenario_atual, simulador_nome_cenario((CenarioSimulacao)g_cenario_atual));
#else
    Serial.println(F("\n[AVISO] Cenarios apenas em MODO_SIMULADO."));
#endif
  } else if (ch == '?') imprimir_ajuda();
  else if (ch == 's' || ch == 'S') imprimir_resumo(&s_pac_c0);
  else if (ch == 'j' || ch == 'J') imprimir_json(&s_pac_c0, &s_fo_c0);
  else if (ch == 'h' || ch == 'H') imprimir_harmonicas(&s_pac_c0);
  else if (ch == 'c' || ch == 'C') imprimir_diag_adc(&s_diag_c0);
  else if (ch == 'w' || ch == 'W') {
    Serial.println(F("\nIdx |  Va (V)  |  Ia (A)"));
    for (uint16_t i = 0; i < FORMA_ONDA_AMOSTRAS; i += 8)
      Serial.printf("%3u | %+8.2f | %+7.3f\n", i, s_fo_c0.v_a[i], s_fo_c0.i_a[i]);
  } else if (ch == 'n' || ch == 'N') {
    Serial.printf("\n[REDE] HTTP=%s | WiFi=%s | Fila=%u/%u (desc=%lu) | OK=%lu | Falhas=%lu | Code=%d | Heap=%lu B\n",
                  g_http_ativo ? "ON" : "OFF",
                  WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "OFF",
                  (unsigned)buf_qtd(), (unsigned)BUFFER_RAM_CAPACIDADE, (unsigned long)buf_desc(),
                  (unsigned long)g_enviados_ok, (unsigned long)g_falhas_http,
                  (int)g_ult_http_code, (unsigned long)ESP.getFreeHeap());
  } else if (ch == 'a' || ch == 'A') { g_auto_resumo = !g_auto_resumo; Serial.printf("Auto-resumo: %s\n", g_auto_resumo ? "ON" : "OFF"); }
  else if (ch == 'p' || ch == 'P')   { g_auto_json   = !g_auto_json;   Serial.printf("Auto-JSON: %s\n", g_auto_json ? "ON" : "OFF"); }
  else if (ch == 'd' || ch == 'D')   { g_demo_auto   = !g_demo_auto; g_demo_seg = 0; Serial.printf("Demo auto: %s\n", g_demo_auto ? "ON" : "OFF"); }
  else if (ch == 'e' || ch == 'E')   {
    g_http_ativo = !g_http_ativo;
    if (!g_http_ativo) { WiFi.disconnect(true); WiFi.mode(WIFI_OFF); g_ntp_cfg = false; }
    else g_ult_wifi_ms = 0;
    Serial.printf("Wi-Fi/HTTP: %s\n", g_http_ativo ? "ON" : "OFF");
  }
}

static void tratar_serial() {
  static char s_cmd_buf[48];
  static uint8_t s_cmd_len = 0;

  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == '\r' || ch == '\n') {
      if (s_cmd_len > 0) {
        s_cmd_buf[s_cmd_len] = '\0';
        executar_comando_linha(s_cmd_buf);
        s_cmd_len = 0;
      }
      continue;
    }
    if (s_cmd_len == 0) {
      char lc = (char)tolower((unsigned char)ch);
      if ((ch >= '0' && ch <= '7') || ch == '?' ||
          lc == 's' || lc == 'j' || lc == 'h' || lc == 'c' || lc == 'w' ||
          lc == 'n' || lc == 'a' || lc == 'p' || lc == 'd' || lc == 'e') {
        executar_comando_char(ch);
        continue;
      }
    }
    if (s_cmd_len < sizeof(s_cmd_buf) - 1) s_cmd_buf[s_cmd_len++] = ch;
  }
}

static void task_dsp_core1(void *) {
  memset(s_agg_c1, 0, sizeof(*s_agg_c1));
  uint32_t ult_ms = millis(), seq = 0;

  for (;;) {
    if (!aquisicao_ler_bloco(s_bloco_c1)) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }

    uint32_t t0 = micros();
    dsp_processar_e_acumular(s_bloco_c1, s_agg_c1, &s_diag_c1);
    s_diag_c1.tempo_dsp_us = micros() - t0;
    s_diag_c1.overruns_dma = aquisicao_overruns();

    if (xSemaphoreTake(g_mtx_estado, pdMS_TO_TICKS(5)) == pdTRUE) {
      g_ult_diag = s_diag_c1;
      xSemaphoreGive(g_mtx_estado);
    }

    if ((millis() - ult_ms) >= INTERVALO_ENVIO_MS) {
      ult_ms = millis(); seq++;
      bool inc_h  = (ENVIO_HARMONICAS_A_CADA_N > 0) && ((seq % ENVIO_HARMONICAS_A_CADA_N) == 0);
      bool inc_fo = (ENVIO_FORMA_ONDA_A_CADA_N > 0) && ((seq % ENVIO_FORMA_ONDA_A_CADA_N) == 0);
      char ts[25] = {0};
      obter_timestamp_utc(ts, sizeof(ts));

      if (agg_finalizar(s_agg_c1, seq, ts, inc_h, inc_fo, &s_pac_c1, &s_fo_c1)) {
        buf_enfileirar(&s_pac_c1);
        if (xSemaphoreTake(g_mtx_estado, pdMS_TO_TICKS(10)) == pdTRUE) {
          g_ult_pacote = s_pac_c1; g_ult_forma = s_fo_c1; g_novo_pacote = true;
          xSemaphoreGive(g_mtx_estado);
        }
      }
    }
  }
}

static void task_rede_core0(void *) {
  for (;;) {
    bool novo = false;
    if (xSemaphoreTake(g_mtx_estado, pdMS_TO_TICKS(10)) == pdTRUE) {
      s_pac_c0 = g_ult_pacote; s_fo_c0 = g_ult_forma; s_diag_c0 = g_ult_diag;
      novo = g_novo_pacote; g_novo_pacote = false;
      xSemaphoreGive(g_mtx_estado);
    }

    tratar_serial();
    if (novo) {
      if (g_auto_resumo) imprimir_resumo(&s_pac_c0);
      if (g_auto_json)   imprimir_json(&s_pac_c0, &s_fo_c0);
#if MODO_AQUISICAO == MODO_SIMULADO
      if (g_demo_auto && ++g_demo_seg >= DEMO_TROCA_SEG) {
        g_demo_seg = 0;
        g_cenario_atual = (uint8_t)((g_cenario_atual + 1) % NUM_CENARIOS_SIMULACAO);
        Serial.printf("\n>>> [DEMO] Cenario %u: %s\n", g_cenario_atual, simulador_nome_cenario((CenarioSimulacao)g_cenario_atual));
      }
#endif
    }
    rede_manter_e_enviar();
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

void setup() {
  Serial.begin(SERIAL_BAUD);
  delay(400);
  g_mtx_estado = xSemaphoreCreateMutex();
  s_bloco_c1   = (BlocoAmostrasRaw *)calloc(1, sizeof(BlocoAmostrasRaw));
  s_agg_c1     = (Agregador1Hz     *)calloc(1, sizeof(Agregador1Hz));
  s_json_buf   = (char             *)calloc(TAMANHO_BUFFER_JSON, 1);

  if (!g_mtx_estado || !s_bloco_c1 || !s_agg_c1 || !s_json_buf ||
      !buf_iniciar() || !dsp_iniciar() || !aquisicao_iniciar()) {
    Serial.println(F("[ERRO FATAL] Falha ao alocar RAM ou iniciar aquisicao."));
    for (;;) delay(1000);
  }
  if (!g_http_ativo) WiFi.mode(WIFI_OFF);

  cal_carregar_nvs();
  imprimir_ajuda();
  Serial.flush();

  xTaskCreatePinnedToCore(task_dsp_core1,  "QEE_DSP",  6144, NULL, 2, NULL, 1);
  xTaskCreatePinnedToCore(task_rede_core0, "QEE_Rede", 8192, NULL, 2, NULL, 0);
}

void loop() { vTaskDelay(pdMS_TO_TICKS(1000)); }

#endif // ARDUINO_ARCH_ESP32
