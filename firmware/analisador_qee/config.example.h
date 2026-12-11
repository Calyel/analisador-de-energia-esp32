#ifndef CONFIG_H
#define CONFIG_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

// ============================================================================
//  ANALISADOR DE QUALIDADE DE ENERGIA ELÉTRICA (QEE) — CONFIGURAÇÃO (MODELO)
//  Copie este arquivo para "config.h" e ajuste Wi-Fi, API e calibração.
// ============================================================================
//  PARA MIGRAR DO SIMULADO PARA SENSORES REAIS:
//   1. Troque MODO_AQUISICAO para MODO_ADC_DMA.
//   2. Ajuste CALIB_V_POR_VOLT_ADC, CALIB_A_POR_VOLT_ADC e SCT013_N_VOLTAS
//      em bancada (use o comando 'c' na Serial para conferir offset/ceifamento).
//   3. Preencha Wi-Fi / API / chave e mude HABILITAR_WIFI_HTTP para 1.
// ============================================================================

// ------------------------- 1. Modo de Aquisição -----------------------------
#define MODO_SIMULADO 0
#define MODO_ADC_DMA  1

// >>> TROQUE APENAS ESTA LINHA QUANDO CONECTAR OS SENSORES REAIS <<<
#define MODO_AQUISICAO MODO_SIMULADO

// ------------------------- 2. Wi-Fi e Backend Django ------------------------
// 0 = testa só pelo Monitor Serial | 1 = envia POST JSON (1 Hz) para o Django
#define HABILITAR_WIFI_HTTP 1

#define WIFI_SSID           "SEU_WIFI"
#define WIFI_SENHA          "SUA_SENHA"
#define API_URL             "http://<IP_DA_SUA_MAQUINA>/api/v1/medicoes/"
#define DEVICE_ID           "esp32-bancada-01"
#define DEVICE_API_KEY      "troque-pela-chave-do-dispositivo"
#define NTP_SERVIDOR_1      "pool.ntp.org"
#define NTP_SERVIDOR_2      "a.st1.ntp.br"

// ------------------------- 3. Calibração de Bancada (Seção 4.3) -------------
// Canais ativos no hardware (desative com false os canais ainda desconectados
// para evitar leitura de ruído flutuante nas fases B/C durante testes monofásicos)
static const bool    CANAL_ATIVO[6]          = { true, true, true, true, true, true }; // Va, Ia, Vb, Ib, Vc, Ic
static const float   DEADBAND_V_MV           = 5.0f;  // abaixo disso (mV rms) zera tensão
static const float   DEADBAND_I_MV           = 1.0f;  // abaixo disso (mV rms) zera corrente

// Fatores físicos por Volt AC no pino do ADC (ajuste com multímetro True-RMS):
static const float   CALIB_V_POR_VOLT_ADC[3] = { 357.57f, 357.57f, 357.57f }; // Va, Vb, Vc
static const float   CALIB_A_POR_VOLT_ADC[3] = {  30.0f,   30.0f,   30.0f };  // Ia, Ib, Ic
static const uint8_t SCT013_N_VOLTAS         = 2;                             // voltas na garra
static const float   CALIB_FASE_EXTRA_DEG[3] = { 0.0f, 0.0f, 0.0f };          // ajuste extra V-I (°)

// Offsets nominais do condicionador (usados no simulador e fallback linear)
static const float OFFSET_NOMINAL_V_MV = 1500.0f; // ZMPT101B (5V -> 2,5V) * 0,6
static const float OFFSET_NOMINAL_I_MV = 1650.0f; // SCT-013-030 (Vcc/2 = 1,65V)
static const float ADC_FUNDO_ESCALA_MV = 3150.0f; // atenuação 12 dB (~3,15 V)

// ------------------------- 4. Serial e Envio --------------------------------
static const uint32_t SERIAL_BAUD               = 115200;
static const bool     SERIAL_AUTO_RESUMO_INICIO = true;   // resumo a cada 1 s
static const bool     SERIAL_AUTO_JSON_INICIO   = false;  // JSON bruto a cada 1 s
static const bool     DEMO_AUTO_INICIO          = false;  // alterna cenários (15 s)
static const uint16_t DEMO_TROCA_SEG            = 15;
static const uint8_t  ENVIO_HARMONICAS_A_CADA_N = 1;      // 1 = todo pacote, 0 = off
static const uint8_t  ENVIO_FORMA_ONDA_A_CADA_N = 1;

// ============================================================================
//  CONTRATO FIXO (ARQUITETURA.md Seções 4, 5 e 6) — Não precisa alterar
// ============================================================================
static const uint8_t  NUM_CANAIS_ADC        = 6;
static const uint16_t ADC_MAX_RAW           = 4095;
static const float    FREQ_NOMINAL_HZ       = 60.0f;
static const uint32_t TAXA_AMOSTRAGEM_CH_HZ = 7680;             // 128 amostras/ciclo
static const uint32_t TAXA_DMA_AGREGADA_HZ  = 46080;            // 6 * 7680 Hz
static const float    ATRASO_DMA_CH_SEG     = 1.0f / 46080.0f;  // 21,7014 µs
static const uint16_t TAMANHO_JANELA_FFT    = 1024;             // 8 ciclos = 133,33 ms
static const float    RESOLUCAO_FFT_HZ      = 7.5f;             // 7680 / 1024
static const uint8_t  HARMONICA_MIN         = 2;
static const uint8_t  HARMONICA_MAX         = 25;
static const uint8_t  NUM_HARMONICAS        = 24;               // ordens 2..25
static const uint16_t FORMA_ONDA_AMOSTRAS   = 128;              // 1 ciclo @ 7680 Hz
static const uint32_t INTERVALO_ENVIO_MS    = 1000;             // 1 pacote/segundo
static const uint16_t BUFFER_RAM_CAPACIDADE = 45;               // 45 s em RAM (sem Flash)
static const uint16_t TAMANHO_BUFFER_JSON   = 4608;             // payload completo ~3,2 KB
static const uint32_t HTTP_TIMEOUT_MS       = 3000;
static const uint32_t HTTP_RETRY_BACKOFF_MS = 2000;
static const uint32_t WIFI_RECONNECT_MS     = 5000;

// Pinagem fixa ADC1 intercalada (Seção 4.2):
//   0: Va (GPIO 36/CH0) | 1: Ia (GPIO 39/CH3) | 2: Vb (GPIO 34/CH6)
//   3: Ib (GPIO 35/CH7) | 4: Vc (GPIO 32/CH4) | 5: Ic (GPIO 33/CH5)
enum CanalADC : uint8_t { CH_VA = 0, CH_IA = 1, CH_VB = 2, CH_IB = 3, CH_VC = 4, CH_IC = 5 };

enum CenarioSimulacao : uint8_t {
  CENARIO_NORMAL             = 0,
  CENARIO_AFUNDAMENTO_FASE_A = 1,
  CENARIO_DESEQUILIBRIO      = 2,
  CENARIO_HARMONICAS         = 3,
  CENARIO_FREQ_OSCILANDO     = 4,
  CENARIO_FP_BAIXO_INDUTIVO  = 5,
  CENARIO_FP_CAPACITIVO      = 6,
  CENARIO_SOBRETENSAO        = 7,
  NUM_CENARIOS_SIMULACAO     = 8
};

// Structs declaradas aqui para o gerador automático de protótipos da Arduino IDE
struct BlocoAmostrasRaw {
  uint16_t raw[NUM_CANAIS_ADC][TAMANHO_JANELA_FFT];
  uint32_t sequencia;
};

struct DiagnosticoADC {
  float    offset_mv[NUM_CANAIS_ADC], min_mv[NUM_CANAIS_ADC], max_mv[NUM_CANAIS_ADC], offset_raw[NUM_CANAIS_ADC], rms_mv[NUM_CANAIS_ADC];
  uint32_t overruns_dma, tempo_dsp_us;
};

struct MetricasFase {
  float v_rms, i_rms, p_kw, q_kvar, s_kva, fp;
  float thd_v_pct, thd_i_pct, angulo_v_deg, angulo_i_deg;
};

struct PacoteMedicao {
  uint32_t sequencia;
  char     timestamp_utc[25];
  float    frequencia_hz;
  MetricasFase fases[3];
  float    neutro_i_rms;
  float    total_p_kw, total_q_kvar, total_s_kva, total_fp;
  float    assimetria_v_pct, assimetria_i_pct;
  bool     incluir_harmonicas;
  uint16_t harmonicas_cpct[NUM_CANAIS_ADC][NUM_HARMONICAS]; // % * 100
  bool     incluir_forma_onda;
};

struct SnapshotFormaOnda {
  uint32_t sequencia, taxa_hz;
  float    v_a[FORMA_ONDA_AMOSTRAS], i_a[FORMA_ONDA_AMOSTRAS];
  bool     valida;
};

struct Agregador1Hz {
  uint16_t n;
  float freq, in2, av, ai;
  float v2[3], i2[3], p[3], q[3], thdv2[3], thdi2[3];
  float vc[3], vs[3], ic[3], is[3];
  float h2[NUM_CANAIS_ADC][NUM_HARMONICAS];
  float fo_va[FORMA_ONDA_AMOSTRAS], fo_ia[FORMA_ONDA_AMOSTRAS];
  bool  fo_ok;
};

struct ParamsCenario {
  float v_rms[3], i_rms[3], ang_v_desvio[3], phi_deg[3];
  float f_base, f_osc_amp, f_osc_freq, ruido_mv;
  const float *harm_v, *harm_i;
};

struct JsonWriter { char *p; size_t cap, pos; bool ovf; };

#endif // CONFIG_H
