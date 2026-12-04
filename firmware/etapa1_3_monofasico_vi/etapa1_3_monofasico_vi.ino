/*
 * ============================================================================
 * PROJETO: Analisador de Qualidade de Energia Elétrica
 * ETAPA 1.3: Aquisição Monofásica Simultânea (Tensão + Corrente)
 *            Calibração NVS + Plotagem Osciloscópio com Zoom (ESP32 DevKit V1)
 * ============================================================================
 *
 * SENSORES SUPORTADOS:
 *   1) Tensão AC:   ZMPT101B    (alimentado em 3V3 para offset em ~1,65 V)
 *   2) Corrente AC: SCT-013-030 (30 A / 1 V, polarizado em ~1,65 V com
 *                                divisor 10k + 10k e capacitor de 10 uF)
 *
 * PINAGEM PADRÃO (LADO DO PINO 3V3 NA PROTOBOARD COMPACTA - Wi-Fi DESLIGADO):
 *   Fileira do 3V3 na ESP32 DevKit V1 (30 pinos): [3V3] -> [GND] -> [D15] -> [D2] -> [D4]
 *     - Tensão   (ZMPT101B OUT)   ---> Pino D4  (GPIO 4)
 *     - Corrente (SCT-013 P2 Tip) ---> Pino D15 (GPIO 15)
 *     (Obs.: Evite o pino D2 pois o LED interno altera o divisor de 10k/10k.)
 *
 * PINAGEM ALTERNATIVA (ADC1 - RECOMENDADA PARA ETAPAS FUTURAS COM WI-FI):
 *   Se tiver acesso ao outro lado da placa (ou usar jumpers fêmea-macho):
 *     - Troque PIN_TENSAO   para 35 (GPIO 35 - ADC1_CH7)
 *     - Troque PIN_CORRENTE para 34 (GPIO 34 - ADC1_CH6)
 *
 * ARQUITETURA DSP + PLOTTER EM MODO OSCILOSCÓPIO:
 *   - Amostragem simétrica intercalada (V-I-I-V) contínua a 1800 Hz (30 pts/ciclo
 *     de 60 Hz, passo 555 us) com sobreamostragem 2x (0,5 mV) e janela O(1) de
 *     6 ciclos (180 amostras = 100 ms) em int64_t + double.
 *   - Modo OSC (PADRÃO no Plotter Serial): captura 4 ciclos sincronizados por
 *     cruzamento por zero (Trigger) e interpola via spline Catmull-Rom para
 *     preencher os 500 pontos do Plotter Serial da Arduino IDE com ondas
 *     amplas, arredondadas e fáceis de visualizar (em vez de 60+ ciclos espremidos).
 *
 * COMANDOS SERIAL (115200 baud, Nova-linha):
 *   M0          -> Plotter: Tensão (V) + Corrente (mA) juntos [PADRÃO]
 *   M1          -> Plotter: Zoom só na Corrente (mA) + I_RMS
 *   M2          -> Plotter: Zoom só na Tensão (V) + V_RMS
 *   M3          -> Plotter: Diagnóstico Bruto mV (V_mV e I_mV)
 *   M4          -> Monitor: Painel Analisador Calmo (1 leitura/s)
 *   OSC / STREAM-> Alterna entre Modo Osciloscópio com Zoom e Fluxo Contínuo
 *   CICLOS 4    -> Quantos ciclos exibir na tela do Plotter (1 a 4; padrão: 4)
 *   HOLD 400    -> Pausa (ms) após desenhar cada quadro no modo OSC (0 = sem pausa)
 *   P           -> Pausa / Retoma rolagem na tela para digitar com calma
 *   CALV 127.8  -> Calibra Tensão com multímetro (salva na NVS)
 *   CALI 5.42   -> Calibra Corrente em Amperes (salva na NVS)
 *   CALIMA 450  -> Calibra Corrente em mA (salva na NVS)
 *   VOLTAS 2    -> Define nº de voltas no SCT-013-030 (k_I = 0.030 / N)
 *   AUTO        -> Ativa/desativa auto-escala visual da corrente no M0
 *   ISCALE 100  -> Escala manual da corrente no M0 (padrão: 1000 = mA)
 *   ZEROV/ZEROI -> Calibra zona morta (ruído de fundo) de V ou I
 *   HELP        -> Lista completa de comandos
 * ============================================================================
 */

#include <Arduino.h>
#include <Preferences.h>
#include <math.h>

// ======================== CONFIGURAÇÃO DE HARDWARE ==========================
// Padrão na lateral do 3V3 (protoboard compacta): D4 (Tensão) e D15 (Corrente)
// Para usar ADC1 (compatível com Wi-Fi futuro): mude para 35 (V) e 34 (I)
static const int PIN_TENSAO   = 4;
static const int PIN_CORRENTE = 15;

// ======================== PARÂMETROS DE AMOSTRAGEM ==========================
static const int FREQ_REDE_HZ         = 60;
static const int AMOSTRAS_POR_CICLO   = 30;   // 30 amostras/ciclo -> fs = 1800 Hz
static const int CICLOS_JANELA        = 6;    // Janela deslizante exata de 6 ciclos (100 ms)
static const int TAM_JANELA           = AMOSTRAS_POR_CICLO * CICLOS_JANELA; // 180 amostras
static const uint32_t PASSO_US        = 1000000UL / (FREQ_REDE_HZ * AMOSTRAS_POR_CICLO); // 555 us

// Parâmetros do Plotter Serial (Arduino IDE 1.8.19 exibe 500 pontos de largura)
static const int      PLOT_PONTOS_TELA    = 500;
static const uint32_t OSC_PASSO_ENVIO_US  = 2200; // ~454 pontos/s (~1,1s por varredura de 500 pts)
static const int      DIVISOR_STREAM_PLOT = 4;    // 450 Hz no modo STREAM contínuo

// Limites seguros em milivolts (alimentação / polarização em 3,3 V -> centro ~1650 mV)
static const uint16_t MV_MIN_SEGURO  = 200;
static const uint16_t MV_MAX_SEGURO  = 3050;

// ======================== MODOS DE VISUALIZAÇÃO =============================
enum ModoSaida {
  MODO_PLOT_VI_COMBINADO = 0, // M0: Plotter -> Tensão (V) + Corrente (mA ou escalada)
  MODO_PLOT_CORRENTE     = 1, // M1: Plotter -> Corrente instantânea (mA) + I_RMS (mA)
  MODO_PLOT_TENSAO       = 2, // M2: Plotter -> Tensão instantânea (V) + V_RMS (V)
  MODO_PLOT_BRUTO_MV     = 3, // M3: Plotter -> Sinais brutos em mV (V_mV e I_mV)
  MODO_MONITOR_CALMO     = 4  // M4: Monitor Serial -> Analisador numérico (1x/s)
};

// ======================== ESTADO GLOBAL =====================================
Preferences prefs;
ModoSaida modoAtual = MODO_PLOT_VI_COMBINADO;

bool     streamPausado        = false;
uint32_t pausaTemporariaAteMs = 0;

// Parâmetros de calibração persistidos na NVS
float fatorTensao    = 0.50000f; // V_AC / mV_AC (ZMPT101B)
float limiarRuidoVMv = 4.0f;     // Zona morta da tensão (mV rms)

int   voltasSct      = 2;        // Padrão do guia SCT-013-030 (2 voltas)
float fatorCorrente  = 0.01500f; // A_AC / mV_AC -> (30 A / 1000 mV) / 2 voltas = 0.015 A/mV
float limiarRuidoIMv = 0.8f;     // Zona morta da corrente (~12 mA em N=2)

// Escala visual da corrente no modo combinado M0
bool  autoEscalaPlot  = false;
float escalaPlotI     = 1000.0f; // 1000.0 = exibe em mA por padrão
float escalaAutoAtual = 1000.0f;

// Configuração do Modo Osciloscópio (Zoom no Plotter Serial)
bool     modoOscAtivo    = true; // Padrão: 4 ciclos suaves preenchendo os 500 pts
int      ciclosNaTela    = 4;    // 1 a 4 ciclos exibidos na tela inteira
uint32_t holdOscMs       = 400;  // Pausa de 400 ms ao completar o quadro de 500 pts

// Buffers circulares em unidades de 0,5 mV (resultado da soma de 2 leituras simétricas)
uint16_t bufV2x[TAM_JANELA];
uint16_t bufI2x[TAM_JANELA];
int      idxJanela   = 0;
int64_t  somaV2x     = 0;
int64_t  somaQuadV2x = 0;
int64_t  somaI2x     = 0;
int64_t  somaQuadI2x = 0;

// Grandezas instantâneas e RMS atualizadas a 1800 Hz
float offsetDcVMv = 1650.0f;
float vRmsVMv     = 0.0f;
float vRmsVolts   = 0.0f;
float vInstVolts  = 0.0f;
float ultimoVMv   = 1650.0f;

float offsetDcIMv = 1650.0f;
float vRmsIMv     = 0.0f;
float iRmsAmps    = 0.0f;
float iInstAmps   = 0.0f;
float ultimoIMv   = 1650.0f;

// Snapshot e estado de transmissão do quadro Osciloscópio (não-bloqueante)
float     oscBufV[TAM_JANELA];
float     oscBufI[TAM_JANELA];
float     oscTriggerPos     = 1.0f;
float     oscVrms           = 0.0f;
float     oscIrms           = 0.0f;
ModoSaida oscModoFrame      = MODO_PLOT_VI_COMBINADO;
bool      oscFrameEmEnvio   = false;
bool      oscAguardandoHold = false;
int       oscPontoAtual     = 0;
uint32_t  oscUltimoEnvioUs  = 0;
uint32_t  oscFimHoldMs      = 0;

// Monitoramento de excursão min/max para detectar saturação ou erro de ligação
uint16_t minVMvRecente = 3300, maxVMvRecente = 0;
uint16_t minIMvRecente = 3300, maxIMvRecente = 0;

// Temporizadores
uint32_t proximoSampleUs   = 0;
uint32_t ultimoMonitorMs   = 0;
uint32_t ultimoAutoEscMs   = 0;
int      contadorDecimacao = 0;

// Buffer não-bloqueante para comandos Serial
char cmdBuffer[64];
int  cmdLen = 0;

// ======================== PROTÓTIPOS ========================================
void carregarCalibracaoNVS();
void salvarCalibracaoNVS();
void inicializarJanelas();
void lerAmostraSimetrica(uint16_t &outV2x, uint16_t &outI2x);
void processarAmostraTempoReal();
void atualizarAutoEscalaPlot();
void reiniciarFrameOsciloscopio();
void capturarFrameOsciloscopio();
float catmullRom(float p0, float p1, float p2, float p3, float t);
float avaliarSinalInterpolado(const float *buf, float pos);
void processarEnvioOsciloscopio();
void enviarLinhaPlotter(ModoSaida modo, float vVal, float iVal, float vRms, float iRms);
void enviarSaidaMonitorCalmo();
void lerSerialNaoBloqueante();
void executarComando(String cmd);
void calibrarTensaoComMultimetro(float vRefVolts);
void calibrarCorrenteComReferencia(float iRefAmps);
void calibrarZeroCanal(bool calV, bool calI);
void mostrarStatus();
void mostrarAjuda();

// ======================== SETUP =============================================
void setup() {
  Serial.begin(115200);
  delay(350);

  // Configura resolução e atenuação global antes de inicializar os canais ADC (Core 3.x)
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);
  analogReadMilliVolts(PIN_TENSAO);
  analogReadMilliVolts(PIN_CORRENTE);

  carregarCalibracaoNVS();
  inicializarJanelas();

  Serial.println();
  Serial.println(F("=================================================================="));
  Serial.println(F("  ANALISADOR DE ENERGIA - ETAPA 1.3 (MONOFASICO: TENSAO + CORRENTE)"));
  Serial.print(F("  ESP32 DevKit V1 | Tensao: GPIO "));
  Serial.print(PIN_TENSAO);
  Serial.print(F(" | Corrente: GPIO "));
  Serial.println(PIN_CORRENTE);
  Serial.println(F("  Plotter: Modo OSC (4 ciclos suaves) | Troque com CICLOS 1..4 ou STREAM"));
  Serial.println(F("=================================================================="));

  proximoSampleUs = micros();
}

// ======================== LOOP PRINCIPAL ====================================
void loop() {
  // 1. Leitura 100% não-bloqueante de comandos do usuário
  lerSerialNaoBloqueante();

  // 2. Amostragem determinística contínua a 1800 Hz (555 us) - nunca para!
  uint32_t agoraUs = micros();
  if ((int32_t)(agoraUs - proximoSampleUs) >= 0) {
    proximoSampleUs += PASSO_US;
    if ((int32_t)(agoraUs - proximoSampleUs) > (int32_t)(PASSO_US * 4)) {
      proximoSampleUs = agoraUs + PASSO_US;
    }

    processarAmostraTempoReal();

    bool emPausa = streamPausado || ((int32_t)(millis() - pausaTemporariaAteMs) < 0);

    // Se estiver em modo STREAM contínuo, envia a 450 Hz como osciloscópio corrido
    if (!modoOscAtivo && !emPausa && modoAtual != MODO_MONITOR_CALMO) {
      contadorDecimacao++;
      if (contadorDecimacao >= DIVISOR_STREAM_PLOT) {
        contadorDecimacao = 0;
        enviarLinhaPlotter(modoAtual,
                           (modoAtual == MODO_PLOT_BRUTO_MV) ? ultimoVMv : vInstVolts,
                           (modoAtual == MODO_PLOT_BRUTO_MV) ? ultimoIMv : iInstAmps,
                           vRmsVolts, iRmsAmps);
      }
    }
  }

  // 3. Se estiver no modo OSC (Zoom), gerencia varredura de 500 pts não-bloqueante
  if (modoOscAtivo && modoAtual != MODO_MONITOR_CALMO) {
    bool emPausa = streamPausado || ((int32_t)(millis() - pausaTemporariaAteMs) < 0);
    if (!emPausa) {
      processarEnvioOsciloscopio();
    }
  }

  // 4. Atualização suave da auto-escala visual (se habilitada com o comando AUTO)
  if (autoEscalaPlot && (millis() - ultimoAutoEscMs >= 500)) {
    ultimoAutoEscMs = millis();
    atualizarAutoEscalaPlot();
  }

  // 5. Modo M4: Painel Analisador Calmo no Monitor Serial (1x por segundo)
  if (modoAtual == MODO_MONITOR_CALMO) {
    bool emPausa = streamPausado || ((int32_t)(millis() - pausaTemporariaAteMs) < 0);
    if (!emPausa && (millis() - ultimoMonitorMs >= 1000)) {
      ultimoMonitorMs = millis();
      enviarSaidaMonitorCalmo();
    }
  }
}

// ======================== NÚCLEO DE AQUISIÇÃO E DSP O(1) ====================

void lerAmostraSimetrica(uint16_t &outV2x, uint16_t &outI2x) {
  uint32_t v1 = analogReadMilliVolts(PIN_TENSAO);
  uint32_t i1 = analogReadMilliVolts(PIN_CORRENTE);
  uint32_t i2 = analogReadMilliVolts(PIN_CORRENTE);
  uint32_t v2 = analogReadMilliVolts(PIN_TENSAO);

  outV2x = (uint16_t)(v1 + v2);
  outI2x = (uint16_t)(i1 + i2);
}

void inicializarJanelas() {
  somaV2x = 0;
  somaQuadV2x = 0;
  somaI2x = 0;
  somaQuadI2x = 0;

  uint16_t vIni = 3300, iIni = 3300;
  lerAmostraSimetrica(vIni, iIni);

  for (int k = 0; k < TAM_JANELA; k++) {
    bufV2x[k] = vIni;
    bufI2x[k] = iIni;
    somaV2x     += (int64_t)vIni;
    somaQuadV2x += (int64_t)vIni * (int64_t)vIni;
    somaI2x     += (int64_t)iIni;
    somaQuadI2x += (int64_t)iIni * (int64_t)iIni;
  }
  idxJanela = 0;
}

void processarAmostraTempoReal() {
  uint16_t novoV2x = 0, novoI2x = 0;
  lerAmostraSimetrica(novoV2x, novoI2x);

  uint16_t antigoV2x = bufV2x[idxJanela];
  uint16_t antigoI2x = bufI2x[idxJanela];

  somaV2x     += (int64_t)novoV2x - (int64_t)antigoV2x;
  somaQuadV2x += (int64_t)novoV2x * (int64_t)novoV2x - (int64_t)antigoV2x * (int64_t)antigoV2x;

  somaI2x     += (int64_t)novoI2x - (int64_t)antigoI2x;
  somaQuadI2x += (int64_t)novoI2x * (int64_t)novoI2x - (int64_t)antigoI2x * (int64_t)antigoI2x;

  bufV2x[idxJanela] = novoV2x;
  bufI2x[idxJanela] = novoI2x;

  idxJanela++;
  if (idxJanela >= TAM_JANELA) {
    idxJanela = 0;
  }

  ultimoVMv = (float)novoV2x * 0.5f;
  ultimoIMv = (float)novoI2x * 0.5f;

  uint16_t vMvInt = (uint16_t)(novoV2x >> 1);
  uint16_t iMvInt = (uint16_t)(novoI2x >> 1);
  if (vMvInt < minVMvRecente) minVMvRecente = vMvInt;
  if (vMvInt > maxVMvRecente) maxVMvRecente = vMvInt;
  if (iMvInt < minIMvRecente) minIMvRecente = iMvInt;
  if (iMvInt > maxIMvRecente) maxIMvRecente = iMvInt;

  double mediaV2x     = (double)somaV2x / (double)TAM_JANELA;
  double mediaQuadV2x = (double)somaQuadV2x / (double)TAM_JANELA;
  double varV2x       = mediaQuadV2x - (mediaV2x * mediaV2x);
  if (varV2x < 0.0) varV2x = 0.0;

  offsetDcVMv = (float)(mediaV2x * 0.5);
  vRmsVMv     = (float)(0.5 * sqrt(varV2x));

  if (vRmsVMv < limiarRuidoVMv) {
    vRmsVolts  = 0.0f;
    vInstVolts = 0.0f;
  } else {
    vRmsVolts  = vRmsVMv * fatorTensao;
    vInstVolts = (ultimoVMv - offsetDcVMv) * fatorTensao;
  }

  double mediaI2x     = (double)somaI2x / (double)TAM_JANELA;
  double mediaQuadI2x = (double)somaQuadI2x / (double)TAM_JANELA;
  double varI2x       = mediaQuadI2x - (mediaI2x * mediaI2x);
  if (varI2x < 0.0) varI2x = 0.0;

  offsetDcIMv = (float)(mediaI2x * 0.5);
  vRmsIMv     = (float)(0.5 * sqrt(varI2x));

  if (vRmsIMv < limiarRuidoIMv) {
    iRmsAmps  = 0.0f;
    iInstAmps = 0.0f;
  } else {
    iRmsAmps  = vRmsIMv * fatorCorrente;
    iInstAmps = (ultimoIMv - offsetDcIMv) * fatorCorrente;
  }
}

void atualizarAutoEscalaPlot() {
  if (iRmsAmps < 0.002f || vRmsVolts < 5.0f) return;

  static const float degraus[] = {1.0f, 5.0f, 10.0f, 20.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f};
  float alvo = (0.75f * vRmsVolts) / iRmsAmps;

  float melhor = degraus[0];
  float menorErro = fabsf(degraus[0] - alvo);
  for (int i = 1; i < (int)(sizeof(degraus) / sizeof(degraus[0])); i++) {
    float err = fabsf(degraus[i] - alvo);
    if (err < menorErro) {
      menorErro = err;
      melhor = degraus[i];
    }
  }

  if (melhor > escalaAutoAtual * 1.9f || melhor < escalaAutoAtual * 0.52f) {
    escalaAutoAtual = melhor;
  }
}

// ======================== MODO OSCILOSCÓPIO (ZOOM + TRIGGER) ================

void reiniciarFrameOsciloscopio() {
  oscFrameEmEnvio   = false;
  oscAguardandoHold = false;
  oscPontoAtual     = 0;
}

float catmullRom(float p0, float p1, float p2, float p3, float t) {
  float t2 = t * t;
  float t3 = t2 * t;
  return 0.5f * (
    (2.0f * p1) +
    (-p0 + p2) * t +
    (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
    (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3
  );
}

float avaliarSinalInterpolado(const float *buf, float pos) {
  int i1 = (int)floorf(pos);
  float t = pos - (float)i1;
  int i0 = (i1 > 0) ? (i1 - 1) : 0;
  int i2 = (i1 + 1 < TAM_JANELA) ? (i1 + 1) : (TAM_JANELA - 1);
  int i3 = (i1 + 2 < TAM_JANELA) ? (i1 + 2) : (TAM_JANELA - 1);
  i1 = constrain(i1, 0, TAM_JANELA - 1);
  return catmullRom(buf[i0], buf[i1], buf[i2], buf[i3], t);
}

void capturarFrameOsciloscopio() {
  oscModoFrame = modoAtual;
  oscVrms = vRmsVolts;
  oscIrms = iRmsAmps;

  bool semV = (vRmsVMv < limiarRuidoVMv);
  bool semI = (vRmsIMv < limiarRuidoIMv);

  // Reconstrói os últimos 6 ciclos em ordem cronológica (0 = mais antigo)
  for (int k = 0; k < TAM_JANELA; k++) {
    int idx = (idxJanela + k) % TAM_JANELA;
    float vMv = (float)bufV2x[idx] * 0.5f;
    float iMv = (float)bufI2x[idx] * 0.5f;

    if (oscModoFrame == MODO_PLOT_BRUTO_MV) {
      oscBufV[k] = vMv;
      oscBufI[k] = iMv;
    } else {
      oscBufV[k] = semV ? 0.0f : (vMv - offsetDcVMv) * fatorTensao;
      oscBufI[k] = semI ? 0.0f : (iMv - offsetDcIMv) * fatorCorrente;
    }
  }

  // Seleciona o sinal e nível de referência para o Trigger de subida
  const float *sigTrig = nullptr;
  float nivelTrig = 0.0f;

  if (oscModoFrame == MODO_PLOT_CORRENTE) {
    if (!semI) { sigTrig = oscBufI; nivelTrig = 0.0f; }
  } else if (oscModoFrame == MODO_PLOT_BRUTO_MV) {
    if (!semV) { sigTrig = oscBufV; nivelTrig = offsetDcVMv; }
    else if (!semI) { sigTrig = oscBufI; nivelTrig = offsetDcIMv; }
  } else {
    if (!semV) { sigTrig = oscBufV; nivelTrig = 0.0f; }
    else if (!semI) { sigTrig = oscBufI; nivelTrig = 0.0f; }
  }

  int nAmostrasPlot = ciclosNaTela * AMOSTRAS_POR_CICLO; // máx 4 * 30 = 120
  int maxSearchIdx  = TAM_JANELA - nAmostrasPlot - 3;   // >= 57 (quase 2 ciclos de busca)

  oscTriggerPos = 1.0f;
  if (sigTrig != nullptr) {
    for (int i = 2; i <= maxSearchIdx; i++) {
      float a = sigTrig[i - 1] - nivelTrig;
      float b = sigTrig[i] - nivelTrig;
      if (a < 0.0f && b >= 0.0f) {
        float denom = b - a;
        float frac  = (denom > 1e-6f) ? (-a / denom) : 0.0f;
        oscTriggerPos = (float)(i - 1) + frac;
        break;
      }
    }
  }

  oscPontoAtual     = 0;
  oscFrameEmEnvio   = true;
  oscAguardandoHold = false;
  oscUltimoEnvioUs  = micros() - OSC_PASSO_ENVIO_US;
}

void processarEnvioOsciloscopio() {
  if (oscAguardandoHold) {
    if ((int32_t)(millis() - oscFimHoldMs) >= 0) {
      oscAguardandoHold = false;
      capturarFrameOsciloscopio();
    }
    return;
  }

  if (!oscFrameEmEnvio) {
    capturarFrameOsciloscopio();
  }

  uint32_t agoraUs = micros();
  if ((int32_t)(agoraUs - oscUltimoEnvioUs) < (int32_t)OSC_PASSO_ENVIO_US) {
    return;
  }
  if (Serial.availableForWrite() < 40) {
    return;
  }

  oscUltimoEnvioUs = agoraUs;

  float nAmostrasPlot = (float)(ciclosNaTela * AMOSTRAS_POR_CICLO);
  float pos = oscTriggerPos + ((float)oscPontoAtual / (float)PLOT_PONTOS_TELA) * nAmostrasPlot;

  float vInterp = avaliarSinalInterpolado(oscBufV, pos);
  float iInterp = avaliarSinalInterpolado(oscBufI, pos);

  enviarLinhaPlotter(oscModoFrame, vInterp, iInterp, oscVrms, oscIrms);

  oscPontoAtual++;
  if (oscPontoAtual >= PLOT_PONTOS_TELA) {
    oscFrameEmEnvio = false;
    if (holdOscMs > 0) {
      oscAguardandoHold = true;
      oscFimHoldMs = millis() + holdOscMs;
    }
  }
}

// ======================== SAÍDAS SERIAL (PLOTTER E MONITOR) =================

void enviarLinhaPlotter(ModoSaida modo, float vVal, float iVal, float vRms, float iRms) {
  if (Serial.availableForWrite() < 36) return;

  if (modo == MODO_PLOT_VI_COMBINADO) {
    float mult = autoEscalaPlot ? escalaAutoAtual : escalaPlotI;
    Serial.print(F("V:"));
    Serial.print(vVal, 1);
    if (!autoEscalaPlot && fabsf(mult - 1000.0f) < 0.1f) {
      Serial.print(F(",I_mA:"));
    } else {
      Serial.print(F(",I_Esc:"));
    }
    Serial.println(iVal * mult, 1);
  } else if (modo == MODO_PLOT_CORRENTE) {
    Serial.print(F("i_mA:"));
    Serial.print(iVal * 1000.0f, 1);
    Serial.print(F(",I_RMS_mA:"));
    Serial.println(iRms * 1000.0f, 1);
  } else if (modo == MODO_PLOT_TENSAO) {
    Serial.print(F("v_V:"));
    Serial.print(vVal, 1);
    Serial.print(F(",V_RMS:"));
    Serial.println(vRms, 1);
  } else if (modo == MODO_PLOT_BRUTO_MV) {
    Serial.print(F("V_mV:"));
    Serial.print(vVal, 0);
    Serial.print(F(",I_mV:"));
    Serial.println(iVal, 0);
  }
}

void enviarSaidaMonitorCalmo() {
  float potAparenteVA = vRmsVolts * iRmsAmps;

  Serial.print(F("V_RMS: "));
  Serial.print(vRmsVolts, 2);
  Serial.print(F(" V | I_RMS: "));
  Serial.print(iRmsAmps * 1000.0f, 1);
  Serial.print(F(" mA ("));
  Serial.print(iRmsAmps, 4);
  Serial.print(F(" A) | S: "));
  Serial.print(potAparenteVA, 2);
  Serial.print(F(" VA | Off[V:"));
  Serial.print(offsetDcVMv, 0);
  Serial.print(F(" I:"));
  Serial.print(offsetDcIMv, 0);
  Serial.print(F(" mV] | FaixaV["));
  Serial.print(minVMvRecente);
  Serial.print(F(".."));
  Serial.print(maxVMvRecente);
  Serial.print(F("] FaixaI["));
  Serial.print(minIMvRecente);
  Serial.print(F(".."));
  Serial.print(maxIMvRecente);
  Serial.print(F("]"));

  if (offsetDcVMv > 2600.0f || offsetDcVMv < 600.0f) {
    Serial.print(F(" [VERIFIQUE 3V3/GND ZMPT101B]"));
  } else if (minVMvRecente <= MV_MIN_SEGURO || maxVMvRecente >= MV_MAX_SEGURO) {
    Serial.print(F(" [ALERTA V: CEIFANDO! AJUSTE TRIMPOT]"));
  }

  if (offsetDcIMv > 2600.0f || offsetDcIMv < 600.0f) {
    Serial.print(F(" [VERIFIQUE DIVISOR 10k/10k SCT-013]"));
  } else if (minIMvRecente <= MV_MIN_SEGURO || maxIMvRecente >= MV_MAX_SEGURO) {
    Serial.print(F(" [ALERTA I: SATURANDO! REDUZA VOLTAS]"));
  }
  Serial.println();

  minVMvRecente = 3300; maxVMvRecente = 0;
  minIMvRecente = 3300; maxIMvRecente = 0;
}

// ======================== COMANDOS E CALIBRAÇÃO =============================

void lerSerialNaoBloqueante() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (cmdLen > 0) {
        cmdBuffer[cmdLen] = '\0';
        String comando = String(cmdBuffer);
        cmdLen = 0;
        executarComando(comando);
      }
    } else if (cmdLen < (int)sizeof(cmdBuffer) - 1) {
      cmdBuffer[cmdLen++] = c;
    }
  }
}

void executarComando(String cmd) {
  cmd.trim();
  if (cmd.length() == 0) return;

  String upper = cmd;
  upper.toUpperCase();

  pausaTemporariaAteMs = millis() + 5000UL;
  reiniciarFrameOsciloscopio();

  if (upper == "P" || upper == "PAUSA" || upper == "PAUSE") {
    streamPausado = !streamPausado;
    pausaTemporariaAteMs = 0;
    if (streamPausado) {
      Serial.println(F("\n>>> [TELA PAUSADA] Envie comandos com calma. Envie 'P' para retomar. <<<"));
      mostrarStatus();
    } else {
      Serial.println(F("\n>>> [RETOMANDO LEITURA EM TEMPO REAL...] <<<\n"));
    }
    return;
  }

  if (upper == "M0") {
    modoAtual = MODO_PLOT_VI_COMBINADO;
    streamPausado = false;
    pausaTemporariaAteMs = millis() + 1000UL;
    Serial.println(F("\n>>> Modo M0: Plot Tensão (V) + Corrente (Abra o Plotter Serial!) <<<\n"));
  } else if (upper == "M1") {
    modoAtual = MODO_PLOT_CORRENTE;
    streamPausado = false;
    pausaTemporariaAteMs = millis() + 1000UL;
    Serial.println(F("\n>>> Modo M1: Plot exclusivo da Corrente (mA) <<<\n"));
  } else if (upper == "M2") {
    modoAtual = MODO_PLOT_TENSAO;
    streamPausado = false;
    pausaTemporariaAteMs = millis() + 1000UL;
    Serial.println(F("\n>>> Modo M2: Plot exclusivo da Tensão (V) <<<\n"));
  } else if (upper == "M3") {
    modoAtual = MODO_PLOT_BRUTO_MV;
    streamPausado = false;
    pausaTemporariaAteMs = millis() + 1000UL;
    Serial.println(F("\n>>> Modo M3: Plot Bruto em mV (V_mV e I_mV) <<<\n"));
  } else if (upper == "M4") {
    modoAtual = MODO_MONITOR_CALMO;
    streamPausado = false;
    pausaTemporariaAteMs = millis() + 800UL;
    Serial.println(F("\n>>> Modo M4: Monitor Calmo (1 linha por segundo) <<<\n"));
  } else if (upper == "OSC") {
    modoOscAtivo = true;
    salvarCalibracaoNVS();
    pausaTemporariaAteMs = millis() + 1000UL;
    Serial.print(F("\n>>> Modo OSC ativado: "));
    Serial.print(ciclosNaTela);
    Serial.println(F(" ciclos suaves com trigger na tela do Plotter! <<<\n"));
  } else if (upper == "STREAM") {
    modoOscAtivo = false;
    salvarCalibracaoNVS();
    pausaTemporariaAteMs = millis() + 1000UL;
    Serial.println(F("\n>>> Modo STREAM ativado: fluxo continuo 450 Hz (sem zoom) <<<\n"));
  } else if (upper.startsWith("CICLOS")) {
    int c = upper.substring(6).toInt();
    if (c >= 1 && c <= 4) {
      ciclosNaTela = c;
      modoOscAtivo = true;
      salvarCalibracaoNVS();
      pausaTemporariaAteMs = millis() + 1000UL;
      Serial.print(F("\n>>> Zoom ajustado para "));
      Serial.print(ciclosNaTela);
      Serial.println(F(" ciclo(s) na tela inteira do Plotter! <<<\n"));
    } else {
      Serial.println(F("\n# Uso: CICLOS 1, CICLOS 2, CICLOS 3 ou CICLOS 4 (padrao: 4)\n"));
    }
  } else if (upper.startsWith("HOLD")) {
    long h = upper.substring(4).toInt();
    if (h >= 0 && h <= 5000) {
      holdOscMs = (uint32_t)h;
      pausaTemporariaAteMs = millis() + 1000UL;
      Serial.print(F("\n>>> Pausa entre quadros OSC: "));
      Serial.print(holdOscMs);
      Serial.println(F(" ms <<<\n"));
    } else {
      Serial.println(F("\n# Uso: HOLD 400 (entre 0 e 5000 ms)\n"));
    }
  } else if (upper.startsWith("CALV")) {
    float vRef = upper.substring(4).toFloat();
    if (vRef >= 20.0f && vRef <= 400.0f) {
      calibrarTensaoComMultimetro(vRef);
    } else {
      Serial.println(F("\n# Uso: CALV 127.8 (com ZMPT101B ligado na tomada)\n"));
    }
  } else if (upper.startsWith("CALIMA")) {
    float iMa = upper.substring(6).toFloat();
    if (iMa >= 5.0f && iMa <= 30000.0f) {
      calibrarCorrenteComReferencia(iMa / 1000.0f);
    } else {
      Serial.println(F("\n# Uso: CALIMA 450 (informando a corrente da carga em mA)\n"));
    }
  } else if (upper.startsWith("CALI")) {
    float iRef = upper.substring(4).toFloat();
    if (iRef >= 0.005f && iRef <= 30.0f) {
      calibrarCorrenteComReferencia(iRef);
    } else {
      Serial.println(F("\n# Uso: CALI 1.50 (em Amperes) ou CALIMA 450 (em mA)\n"));
    }
  } else if (upper.startsWith("VOLTAS")) {
    int n = upper.substring(6).toInt();
    if (n >= 1 && n <= 30) {
      voltasSct = n;
      fatorCorrente = (30.0f / 1000.0f) / (float)voltasSct;
      salvarCalibracaoNVS();
      Serial.print(F("\n# [SCT-013-030] N = "));
      Serial.print(voltasSct);
      Serial.print(F(" volta(s) -> k_I teorico = "));
      Serial.print(fatorCorrente, 5);
      Serial.println(F(" A/mV (Salvo na NVS)\n"));
    } else {
      Serial.println(F("\n# Uso: VOLTAS 2 (entre 1 e 30)\n"));
    }
  } else if (upper == "ZEROV") {
    calibrarZeroCanal(true, false);
  } else if (upper == "ZEROI") {
    calibrarZeroCanal(false, true);
  } else if (upper == "ZERO") {
    calibrarZeroCanal(true, true);
  } else if (upper.startsWith("NOISEV")) {
    float nv = upper.substring(6).toFloat();
    if (nv >= 0.0f && nv <= 50.0f) {
      limiarRuidoVMv = nv;
      salvarCalibracaoNVS();
      Serial.print(F("\n# Zona morta Tensao = "));
      Serial.print(limiarRuidoVMv, 2);
      Serial.println(F(" mV_rms\n"));
    }
  } else if (upper.startsWith("NOISEI")) {
    float ni = upper.substring(6).toFloat();
    if (ni >= 0.0f && ni <= 50.0f) {
      limiarRuidoIMv = ni;
      salvarCalibracaoNVS();
      Serial.print(F("\n# Zona morta Corrente = "));
      Serial.print(limiarRuidoIMv, 2);
      Serial.println(F(" mV_rms\n"));
    }
  } else if (upper == "V+") {
    fatorTensao *= 1.01f; salvarCalibracaoNVS();
    Serial.print(F("\n# Ganho Tensao +1%: ")); Serial.println(fatorTensao, 5);
  } else if (upper == "V-") {
    fatorTensao *= 0.99f; salvarCalibracaoNVS();
    Serial.print(F("\n# Ganho Tensao -1%: ")); Serial.println(fatorTensao, 5);
  } else if (upper == "I+") {
    fatorCorrente *= 1.01f; salvarCalibracaoNVS();
    Serial.print(F("\n# Ganho Corrente +1%: ")); Serial.println(fatorCorrente, 5);
  } else if (upper == "I-") {
    fatorCorrente *= 0.99f; salvarCalibracaoNVS();
    Serial.print(F("\n# Ganho Corrente -1%: ")); Serial.println(fatorCorrente, 5);
  } else if (upper.startsWith("GAINV")) {
    float gv = upper.substring(5).toFloat();
    if (gv > 0.001f && gv < 20.0f) {
      fatorTensao = gv; salvarCalibracaoNVS();
      Serial.print(F("\n# Novo k_V salvo: ")); Serial.println(fatorTensao, 5);
    }
  } else if (upper.startsWith("GAINI")) {
    float gi = upper.substring(5).toFloat();
    if (gi > 0.0001f && gi < 5.0f) {
      fatorCorrente = gi; salvarCalibracaoNVS();
      Serial.print(F("\n# Novo k_I salvo: ")); Serial.println(fatorCorrente, 5);
    }
  } else if (upper == "AUTO") {
    autoEscalaPlot = !autoEscalaPlot;
    if (autoEscalaPlot) {
      atualizarAutoEscalaPlot();
      Serial.print(F("\n# Auto-escala visual da corrente ATIVADA (fator atual: x"));
      Serial.print(escalaAutoAtual, 0);
      Serial.println(F(")\n"));
    } else {
      Serial.print(F("\n# Auto-escala DESATIVADA. Usando ISCALE fixo: x"));
      Serial.println(escalaPlotI, 0);
    }
    salvarCalibracaoNVS();
  } else if (upper.startsWith("ISCALE")) {
    String arg = upper.substring(6);
    arg.trim();
    if (arg == "AUTO") {
      autoEscalaPlot = true;
      atualizarAutoEscalaPlot();
      salvarCalibracaoNVS();
      Serial.println(F("\n# Auto-escala visual da corrente ATIVADA.\n"));
    } else {
      float sc = arg.toFloat();
      if (sc >= 1.0f && sc <= 50000.0f) {
        autoEscalaPlot = false;
        escalaPlotI = sc;
        salvarCalibracaoNVS();
        Serial.print(F("\n# Escala visual I no M0 definida para x"));
        Serial.println(escalaPlotI, 0);
      } else {
        Serial.println(F("\n# Uso: ISCALE 1000 (mA), ISCALE 100, ou ISCALE AUTO\n"));
      }
    }
  } else if (upper == "STATUS") {
    mostrarStatus();
  } else if (upper == "RESET") {
    fatorTensao    = 0.50000f;
    limiarRuidoVMv = 4.0f;
    voltasSct      = 2;
    fatorCorrente  = 0.01500f;
    limiarRuidoIMv = 0.8f;
    autoEscalaPlot = false;
    escalaPlotI    = 1000.0f;
    modoOscAtivo   = true;
    ciclosNaTela   = 4;
    holdOscMs      = 400;
    salvarCalibracaoNVS();
    Serial.println(F("\n# Parametros restaurados para o padrao.\n"));
  } else if (upper == "HELP" || upper == "?") {
    pausaTemporariaAteMs = millis() + 8000UL;
    mostrarAjuda();
  } else {
    Serial.println(F("\n# Comando invalido. Envie HELP para ver os comandos ou P para pausar.\n"));
  }
}

void calibrarTensaoComMultimetro(float vRefVolts) {
  const int amostrasCal = AMOSTRAS_POR_CICLO * 30;
  int64_t sV2 = 0, sQV2 = 0;
  uint32_t tUs = micros();

  for (int i = 0; i < amostrasCal; i++) {
    while ((int32_t)(micros() - tUs) < 0) {}
    tUs += PASSO_US;
    uint16_t v2x = (uint16_t)(analogReadMilliVolts(PIN_TENSAO) + analogReadMilliVolts(PIN_TENSAO));
    sV2  += (int64_t)v2x;
    sQV2 += (int64_t)v2x * (int64_t)v2x;
  }

  double media = (double)sV2 / (double)amostrasCal;
  double var   = ((double)sQV2 / (double)amostrasCal) - (media * media);
  float rmsMv  = (var > 0.0) ? (float)(0.5 * sqrt(var)) : 0.0f;

  Serial.println(F("\n=================================================================="));
  if (rmsMv < limiarRuidoVMv) {
    Serial.println(F("  [FALHA CALV] Sinal AC ausente no ZMPT101B! Ligue na tomada."));
    Serial.println(F("==================================================================\n"));
    proximoSampleUs = micros();
    return;
  }

  fatorTensao = vRefVolts / rmsMv;
  salvarCalibracaoNVS();
  proximoSampleUs = micros();

  Serial.println(F("  [TENSAO CALIBRADA E SALVA NA NVS]"));
  Serial.print(F("  V_ref: ")); Serial.print(vRefVolts, 2);
  Serial.print(F(" V | Sensor: ")); Serial.print(rmsMv, 2);
  Serial.print(F(" mV_rms | Offset: ")); Serial.print((float)(media * 0.5), 1);
  Serial.print(F(" mV | k_V = ")); Serial.print(fatorTensao, 5);
  Serial.println(F(" V/mV"));
  Serial.println(F("==================================================================\n"));
}

void calibrarCorrenteComReferencia(float iRefAmps) {
  const int amostrasCal = AMOSTRAS_POR_CICLO * 30;
  int64_t sI2 = 0, sQI2 = 0;
  uint32_t tUs = micros();

  for (int i = 0; i < amostrasCal; i++) {
    while ((int32_t)(micros() - tUs) < 0) {}
    tUs += PASSO_US;
    uint16_t i2x = (uint16_t)(analogReadMilliVolts(PIN_CORRENTE) + analogReadMilliVolts(PIN_CORRENTE));
    sI2  += (int64_t)i2x;
    sQI2 += (int64_t)i2x * (int64_t)i2x;
  }

  double media = (double)sI2 / (double)amostrasCal;
  double var   = ((double)sQI2 / (double)amostrasCal) - (media * media);
  float rmsMv  = (var > 0.0) ? (float)(0.5 * sqrt(var)) : 0.0f;

  Serial.println(F("\n=================================================================="));
  if (rmsMv < 0.4f) {
    Serial.println(F("  [FALHA CALI] Sinal AC muito baixo no SCT-013!"));
    Serial.print(F("  Lido: ")); Serial.print(rmsMv, 2);
    Serial.println(F(" mV_rms. Ligue uma carga e passe apenas 1 fio na garra."));
    Serial.println(F("==================================================================\n"));
    proximoSampleUs = micros();
    return;
  }

  fatorCorrente = iRefAmps / rmsMv;
  salvarCalibracaoNVS();
  proximoSampleUs = micros();

  Serial.println(F("  [CORRENTE CALIBRADA E SALVA NA NVS]"));
  Serial.print(F("  I_ref: ")); Serial.print(iRefAmps, 4);
  Serial.print(F(" A (")); Serial.print(iRefAmps * 1000.0f, 1);
  Serial.print(F(" mA) | Sensor: ")); Serial.print(rmsMv, 2);
  Serial.print(F(" mV_rms | Offset: ")); Serial.print((float)(media * 0.5), 1);
  Serial.print(F(" mV | k_I = ")); Serial.print(fatorCorrente, 5);
  Serial.println(F(" A/mV"));
  Serial.println(F("==================================================================\n"));
}

void calibrarZeroCanal(bool calV, bool calI) {
  Serial.println(F("\n=================================================================="));
  if (calV) {
    if (vRmsVMv > 25.0f) {
      Serial.println(F("  [ZEROV IGNORADO] Desconecte o ZMPT101B da tomada antes de ZEROV."));
    } else {
      limiarRuidoVMv = fmaxf(2.5f, vRmsVMv * 2.0f);
      Serial.print(F("  [ZEROV OK] Offset_V=")); Serial.print(offsetDcVMv, 1);
      Serial.print(F(" mV | Zona morta V=")); Serial.print(limiarRuidoVMv, 2);
      Serial.println(F(" mV_rms"));
    }
  }
  if (calI) {
    if (vRmsIMv > 8.0f) {
      Serial.println(F("  [ZEROI IGNORADO] Desligue a carga do SCT-013 antes de ZEROI."));
    } else {
      limiarRuidoIMv = fmaxf(0.5f, vRmsIMv * 1.8f);
      Serial.print(F("  [ZEROI OK] Offset_I=")); Serial.print(offsetDcIMv, 1);
      Serial.print(F(" mV | Zona morta I=")); Serial.print(limiarRuidoIMv, 2);
      Serial.println(F(" mV_rms"));
      Serial.println(F("  Dica: Para cargas LED (~1 mV), use NOISEI 0 ou VOLTAS 10."));
    }
  }
  salvarCalibracaoNVS();
  Serial.println(F("==================================================================\n"));
}

// ======================== NVS E DIAGNÓSTICO =================================

void carregarCalibracaoNVS() {
  prefs.begin("energia_1f", true);
  bool inicializado = prefs.getBool("init", false);

  if (inicializado) {
    fatorTensao    = prefs.getFloat("k_v", 0.50000f);
    limiarRuidoVMv = prefs.getFloat("noise_v", 4.0f);
    voltasSct      = prefs.getInt("n_voltas", 2);
    fatorCorrente  = prefs.getFloat("k_i", 0.01500f);
    limiarRuidoIMv = prefs.getFloat("noise_i", 0.8f);
    autoEscalaPlot = prefs.getBool("auto_isc", false);
    escalaPlotI    = prefs.getFloat("i_scale", 1000.0f);
    modoOscAtivo   = prefs.getBool("osc_mode", true);
    ciclosNaTela   = constrain(prefs.getInt("osc_cic", 4), 1, 4);
    prefs.end();
  } else {
    prefs.end();
    Preferences prefsV;
    prefsV.begin("zmpt101b", true);
    fatorTensao    = prefsV.getFloat("k_cal", 0.50000f);
    limiarRuidoVMv = prefsV.getFloat("noise_mv", 4.0f);
    prefsV.end();
    salvarCalibracaoNVS();
  }
}

void salvarCalibracaoNVS() {
  prefs.begin("energia_1f", false);
  prefs.putBool("init", true);
  prefs.putFloat("k_v", fatorTensao);
  prefs.putFloat("noise_v", limiarRuidoVMv);
  prefs.putInt("n_voltas", voltasSct);
  prefs.putFloat("k_i", fatorCorrente);
  prefs.putFloat("noise_i", limiarRuidoIMv);
  prefs.putBool("auto_isc", autoEscalaPlot);
  prefs.putFloat("i_scale", escalaPlotI);
  prefs.putBool("osc_mode", modoOscAtivo);
  prefs.putInt("osc_cic", ciclosNaTela);
  prefs.end();
}

void mostrarStatus() {
  Serial.println(F("\n------------------ STATUS ANALISADOR MONOFASICO ------------------"));
  Serial.print(F("  Pinos ADC:    Tensao=GPIO ")); Serial.print(PIN_TENSAO);
  Serial.print(F(" | Corrente=GPIO ")); Serial.println(PIN_CORRENTE);
  Serial.print(F("  V_RMS:        ")); Serial.print(vRmsVolts, 2);
  Serial.print(F(" V (Sensor: ")); Serial.print(vRmsVMv, 2);
  Serial.print(F(" mV_rms | Offset: ")); Serial.print(offsetDcVMv, 1); Serial.println(F(" mV)"));
  Serial.print(F("  I_RMS:        ")); Serial.print(iRmsAmps * 1000.0f, 1);
  Serial.print(F(" mA / ")); Serial.print(iRmsAmps, 4);
  Serial.print(F(" A (Sensor: ")); Serial.print(vRmsIMv, 2);
  Serial.print(F(" mV_rms | Offset: ")); Serial.print(offsetDcIMv, 1); Serial.println(F(" mV)"));
  Serial.print(F("  Calibração V: k_V=")); Serial.print(fatorTensao, 5);
  Serial.print(F(" V/mV | Zona morta=")); Serial.print(limiarRuidoVMv, 2); Serial.println(F(" mV"));
  Serial.print(F("  Calibração I: k_I=")); Serial.print(fatorCorrente, 5);
  Serial.print(F(" A/mV (Voltas=")); Serial.print(voltasSct);
  Serial.print(F(") | Zona morta=")); Serial.print(limiarRuidoIMv, 2); Serial.println(F(" mV"));
  Serial.print(F("  Plotter:      "));
  if (modoOscAtivo) {
    Serial.print(F("OSC Zoom (")); Serial.print(ciclosNaTela);
    Serial.print(F(" ciclos / 500 pts | Hold=")); Serial.print(holdOscMs); Serial.println(F(" ms)"));
  } else {
    Serial.println(F("STREAM continuo (450 Hz)"));
  }
  Serial.println(F("------------------------------------------------------------------\n"));
}

void mostrarAjuda() {
  Serial.println(F("\n======================= COMANDOS DISPONIVEIS ====================="));
  Serial.println(F("  M0           -> Plotter: Tensao + Corrente juntos (PADRAO)"));
  Serial.println(F("  M1           -> Plotter: Zoom so na Corrente (mA)"));
  Serial.println(F("  M2           -> Plotter: Zoom so na Tensao (V)"));
  Serial.println(F("  M3           -> Plotter: Sinais brutos em mV (V_mV e I_mV)"));
  Serial.println(F("  M4           -> Monitor: Painel calmo 1x/segundo (V, I, S, Offsets)"));
  Serial.println(F("  OSC / STREAM -> Modo Osciloscopio com Zoom vs Fluxo Continuo"));
  Serial.println(F("  CICLOS 1..4  -> Quantos ciclos mostrar na tela (padrao: 4)"));
  Serial.println(F("  HOLD 400     -> Pausa entre quadros OSC em ms (0 = continuo)"));
  Serial.println(F("  P            -> PAUSA / RETOMA a tela para digitar e ler com calma"));
  Serial.println(F("  CALV 127.8   -> Calibra Tensao com o valor do multimetro"));
  Serial.println(F("  CALI 5.40    -> Calibra Corrente em Amperes (alicate amperimetro)"));
  Serial.println(F("  CALIMA 450   -> Calibra Corrente em miliamperes"));
  Serial.println(F("  VOLTAS 2     -> Calibracao teorica do SCT-013-030 (k_I = 0.030/N)"));
  Serial.println(F("  ZEROV/ZEROI  -> Calibra zona morta sem rede (V) ou sem carga (I)"));
  Serial.println(F("  NOISEI 0     -> Ajusta zona morta da corrente em mV (0 desliga)"));
  Serial.println(F("  AUTO / ISCALE-> Auto-escala ou escala fixa da corrente no M0"));
  Serial.println(F("  STATUS/RESET -> Mostra ou reseta os parametros salvos na NVS"));
  Serial.println(F("==================================================================\n"));
}
