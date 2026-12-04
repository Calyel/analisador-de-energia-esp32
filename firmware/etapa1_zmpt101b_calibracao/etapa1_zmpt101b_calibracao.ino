/*
 * ============================================================================
 * PROJETO: Analisador de Qualidade de Energia Elétrica
 * ETAPA 1.1: Tensão em Tempo Real + Calibração + Modo Osciloscópio
 *            (ZMPT101B + ESP32 DevKit V1)
 * ============================================================================
 *
 * LIGAÇÕES (TODAS DO MESMO LADO DO PINO 3V3 DA ESP32 DEVKIT V1 - 30 PINOS):
 *   Fileira do 3V3: [3V3] -> [GND] -> [D15] -> [D2] -> [D4]
 *   - VCC do ZMPT101B  ---> Pino 3V3 da ESP32
 *   - GND do ZMPT101B  ---> Pino GND da ESP32 (ao lado do 3V3)
 *   - OUT do ZMPT101B  ---> Pino D4 (GPIO 4) da ESP32 (mesmo lado do 3V3!)
 *
 * ARQUITETURA DSP + MODO OSCILOSCÓPIO:
 *   - Amostragem contínua a 1800 Hz (30 amostras/ciclo de 60 Hz, passo de 555 us)
 *     e janela deslizante O(1) de 6 ciclos (180 amostras = 100 ms) em int64_t + double.
 *   - Modo OSC (PADRÃO no Plotter Serial): captura 4 ciclos sincronizados por
 *     cruzamento por zero (Trigger) e interpola via Catmull-Rom para preencher
 *     os 500 pontos do Plotter Serial com senoides amplas, suaves e nítidas.
 *
 * COMANDOS VIA SERIAL (115200 baud, Nova-linha):
 *   M0          -> Plotter: Senoide v_AC + V_RMS em Volts [PADRÃO]
 *   M1          -> Plotter: Sinal bruto mV + Offset_mV (Ajuste do Trimpot)
 *   M2          -> Monitor: Multímetro Calmo (1 leitura por segundo)
 *   OSC / STREAM-> Alterna entre Modo Osciloscópio com Zoom e Fluxo Contínuo
 *   CICLOS 1..4 -> Quantos ciclos exibir na tela do Plotter (padrão: 4)
 *   HOLD 400    -> Pausa (ms) entre quadros OSC (0 = rolagem contínua)
 *   P           -> Pausa / Retoma a tela para digitar e ler com calma
 *   CAL 127.8   -> Calibra automaticamente com a leitura do multímetro
 *   ZERO        -> Calibra ruído de fundo (com a tomada AC desligada)
 *   HELP        -> Lista todos os comandos
 * ============================================================================
 */

#include <Arduino.h>
#include <Preferences.h>
#include <math.h>

// ======================== CONFIGURAÇÃO DE HARDWARE ==========================
static const int PIN_ZMPT = 4; // Pino D4 (GPIO 4) - mesmo lado do 3V3 e GND

// ======================== PARÂMETROS DE AMOSTRAGEM ==========================
static const int FREQ_REDE_HZ        = 60;
static const int AMOSTRAS_POR_CICLO  = 30;   // fs = 1800 Hz
static const int CICLOS_JANELA       = 6;    // Janela deslizante de 6 ciclos (100 ms)
static const int TAM_JANELA          = AMOSTRAS_POR_CICLO * CICLOS_JANELA; // 180 amostras
static const uint32_t PASSO_US       = 1000000UL / (FREQ_REDE_HZ * AMOSTRAS_POR_CICLO); // 555 us

static const int      PLOT_PONTOS_TELA    = 500;
static const uint32_t OSC_PASSO_ENVIO_US  = 2200; // ~454 pontos/s
static const int      DIVISOR_STREAM_PLOT = 4;    // 450 Hz no modo STREAM

static const uint16_t MV_MIN_SEGURO  = 200;
static const uint16_t MV_MAX_SEGURO  = 3050;

// ======================== MODOS DE VISUALIZAÇÃO =============================
enum ModoSaida {
  MODO_ONDA_TEMPO_REAL = 0, // M0: Plotter -> Senoide v_AC (V) + V_RMS (V)
  MODO_TRIMPOT_MV      = 1, // M1: Plotter -> Sinal bruto (mV) + Offset_mV
  MODO_MULTIMETRO_RMS  = 2  // M2: Monitor -> Leitura calma 1x por segundo
};

// ======================== ESTADO GLOBAL =====================================
Preferences prefs;
ModoSaida modoAtual = MODO_ONDA_TEMPO_REAL;

bool     streamPausado        = false;
uint32_t pausaTemporariaAteMs = 0;

// Parâmetros de calibração persistidos na NVS
float fatorCalibracao = 0.50000f;
float limiarRuidoMv   = 4.0f;

// Configuração do Modo Osciloscópio (Zoom no Plotter Serial)
bool     modoOscAtivo    = true;
int      ciclosNaTela    = 4;
uint32_t holdOscMs       = 400;

// Buffer circular para soma deslizante O(1)
uint16_t bufferMv[TAM_JANELA];
int      idxJanela   = 0;
int64_t  somaMv      = 0;
int64_t  somaQuadMv  = 0;

// Grandezas instantâneas atualizadas a 1800 Hz
float offsetDcMv  = 1650.0f;
float vRmsMv      = 0.0f;
float vRmsVolts   = 0.0f;
float vInstVolts  = 0.0f;
uint16_t ultimoMv = 1650;

// Snapshot e estado do Osciloscópio
float     oscBuf[TAM_JANELA];
float     oscTriggerPos     = 1.0f;
float     oscVrms           = 0.0f;
float     oscOffsetMv       = 1650.0f;
ModoSaida oscModoFrame      = MODO_ONDA_TEMPO_REAL;
bool      oscFrameEmEnvio   = false;
bool      oscAguardandoHold = false;
int       oscPontoAtual     = 0;
uint32_t  oscUltimoEnvioUs  = 0;
uint32_t  oscFimHoldMs      = 0;

uint16_t minMvRecente = 3300;
uint16_t maxMvRecente = 0;

uint32_t proximoSampleUs    = 0;
uint32_t ultimoMultimetroMs = 0;
int      contadorDecimacao  = 0;

char cmdBuffer[48];
int  cmdLen = 0;

// ======================== PROTÓTIPOS ========================================
void carregarCalibracaoNVS();
void salvarCalibracaoNVS();
void inicializarJanela();
void processarAmostraTempoReal();
void reiniciarFrameOsciloscopio();
float catmullRom(float p0, float p1, float p2, float p3, float t);
float avaliarSinalInterpolado(const float *buf, float pos);
void capturarFrameOsciloscopio();
void processarEnvioOsciloscopio();
void enviarLinhaPlotter(ModoSaida modo, float val, float refRms, float refOffset);
void lerSerialNaoBloqueante();
void executarComando(String cmd);
void calibrarComMultimetro(float vRefVolts);
void calibrarZero();
void mostrarStatus();
void mostrarAjuda();

// ======================== SETUP =============================================
void setup() {
  Serial.begin(115200);
  delay(350);

  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);
  analogReadMilliVolts(PIN_ZMPT);

  carregarCalibracaoNVS();
  inicializarJanela();

  Serial.println();
  Serial.println(F("================================================================"));
  Serial.println(F("  ZMPT101B EM TEMPO REAL - ESP32 DevKit V1 (Pino D4 / GPIO 4)"));
  Serial.println(F("  Plotter: Modo OSC (4 ciclos suaves) | CICLOS 1..4 ou STREAM"));
  Serial.println(F("  Comandos: P (Pausa) | M0..M2 | CAL 127.8 | HELP"));
  Serial.println(F("================================================================"));

  proximoSampleUs = micros();
}

// ======================== LOOP PRINCIPAL ====================================
void loop() {
  lerSerialNaoBloqueante();

  uint32_t agoraUs = micros();
  if ((int32_t)(agoraUs - proximoSampleUs) >= 0) {
    proximoSampleUs += PASSO_US;
    if ((int32_t)(agoraUs - proximoSampleUs) > (int32_t)(PASSO_US * 4)) {
      proximoSampleUs = agoraUs + PASSO_US;
    }

    processarAmostraTempoReal();

    bool emPausa = streamPausado || ((int32_t)(millis() - pausaTemporariaAteMs) < 0);

    if (!modoOscAtivo && !emPausa && modoAtual != MODO_MULTIMETRO_RMS) {
      contadorDecimacao++;
      if (contadorDecimacao >= DIVISOR_STREAM_PLOT) {
        contadorDecimacao = 0;
        enviarLinhaPlotter(modoAtual,
                           (modoAtual == MODO_TRIMPOT_MV) ? (float)ultimoMv : vInstVolts,
                           vRmsVolts, offsetDcMv);
      }
    }
  }

  if (modoOscAtivo && modoAtual != MODO_MULTIMETRO_RMS) {
    bool emPausa = streamPausado || ((int32_t)(millis() - pausaTemporariaAteMs) < 0);
    if (!emPausa) {
      processarEnvioOsciloscopio();
    }
  }

  if (modoAtual == MODO_MULTIMETRO_RMS) {
    bool emPausa = streamPausado || ((int32_t)(millis() - pausaTemporariaAteMs) < 0);
    uint32_t agoraMs = millis();

    if (!emPausa && (agoraMs - ultimoMultimetroMs >= 1000)) {
      ultimoMultimetroMs = agoraMs;

      Serial.print(F("V_RMS: "));
      Serial.print(vRmsVolts, 2);
      Serial.print(F(" V | V_Pico_Teorico: "));
      Serial.print(vRmsVolts * 1.4142f, 1);
      Serial.print(F(" V | Sensor_AC: "));
      Serial.print(vRmsMv, 2);
      Serial.print(F(" mV_rms | Offset_DC: "));
      Serial.print(offsetDcMv, 0);
      Serial.print(F(" mV | Faixa["));
      Serial.print(minMvRecente);
      Serial.print(F(".."));
      Serial.print(maxMvRecente);
      Serial.print(F(" mV] | Ganho: "));
      Serial.print(fatorCalibracao, 5);

      if (offsetDcMv > 2600.0f || offsetDcMv < 600.0f) {
        Serial.print(F(" | [VERIFIQUE FIO GND/3V3: Offset esperado ~1650 mV]"));
      } else if (minMvRecente <= MV_MIN_SEGURO || maxMvRecente >= MV_MAX_SEGURO) {
        Serial.print(F(" | [ALERTA: ONDA CEIFANDO! GIRE O TRIMPOT]"));
      }
      Serial.println();

      minMvRecente = 3300;
      maxMvRecente = 0;
    }
  }
}

// ======================== NÚCLEO DSP O(1) EM TEMPO REAL =====================

void inicializarJanela() {
  somaMv = 0;
  somaQuadMv = 0;
  uint16_t leituraInicial = (uint16_t)analogReadMilliVolts(PIN_ZMPT);

  for (int i = 0; i < TAM_JANELA; i++) {
    bufferMv[i] = leituraInicial;
    somaMv     += (int64_t)leituraInicial;
    somaQuadMv += (int64_t)leituraInicial * (int64_t)leituraInicial;
  }
  idxJanela = 0;
}

void processarAmostraTempoReal() {
  uint16_t novoMv = (uint16_t)analogReadMilliVolts(PIN_ZMPT);
  uint16_t antigoMv = bufferMv[idxJanela];

  somaMv     += (int64_t)novoMv - (int64_t)antigoMv;
  somaQuadMv += (int64_t)novoMv * (int64_t)novoMv - (int64_t)antigoMv * (int64_t)antigoMv;

  bufferMv[idxJanela] = novoMv;
  idxJanela++;
  if (idxJanela >= TAM_JANELA) {
    idxJanela = 0;
  }

  ultimoMv = novoMv;
  if (novoMv < minMvRecente) minMvRecente = novoMv;
  if (novoMv > maxMvRecente) maxMvRecente = novoMv;

  double mediaMv     = (double)somaMv / (double)TAM_JANELA;
  double mediaQuad   = (double)somaQuadMv / (double)TAM_JANELA;
  double varianciaMv = mediaQuad - (mediaMv * mediaMv);
  if (varianciaMv < 0.0) varianciaMv = 0.0;

  offsetDcMv = (float)mediaMv;
  vRmsMv     = (float)sqrt(varianciaMv);

  if (vRmsMv < limiarRuidoMv) {
    vRmsVolts  = 0.0f;
    vInstVolts = 0.0f;
  } else {
    vRmsVolts  = vRmsMv * fatorCalibracao;
    vInstVolts = ((float)novoMv - offsetDcMv) * fatorCalibracao;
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
  oscVrms      = vRmsVolts;
  oscOffsetMv  = offsetDcMv;
  bool semSinal = (vRmsMv < limiarRuidoMv);

  for (int k = 0; k < TAM_JANELA; k++) {
    int idx = (idxJanela + k) % TAM_JANELA;
    float mv = (float)bufferMv[idx];
    if (oscModoFrame == MODO_TRIMPOT_MV) {
      oscBuf[k] = mv;
    } else {
      oscBuf[k] = semSinal ? 0.0f : (mv - offsetDcMv) * fatorCalibracao;
    }
  }

  int nAmostrasPlot = ciclosNaTela * AMOSTRAS_POR_CICLO;
  int maxSearchIdx  = TAM_JANELA - nAmostrasPlot - 3;
  float nivelTrig   = (oscModoFrame == MODO_TRIMPOT_MV) ? oscOffsetMv : 0.0f;

  oscTriggerPos = 1.0f;
  if (!semSinal) {
    for (int i = 2; i <= maxSearchIdx; i++) {
      float a = oscBuf[i - 1] - nivelTrig;
      float b = oscBuf[i] - nivelTrig;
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
  float valInterp = avaliarSinalInterpolado(oscBuf, pos);

  enviarLinhaPlotter(oscModoFrame, valInterp, oscVrms, oscOffsetMv);

  oscPontoAtual++;
  if (oscPontoAtual >= PLOT_PONTOS_TELA) {
    oscFrameEmEnvio = false;
    if (holdOscMs > 0) {
      oscAguardandoHold = true;
      oscFimHoldMs = millis() + holdOscMs;
    }
  }
}

void enviarLinhaPlotter(ModoSaida modo, float val, float refRms, float refOffset) {
  if (Serial.availableForWrite() < 36) return;

  if (modo == MODO_ONDA_TEMPO_REAL) {
    Serial.print(F("v_AC:"));
    Serial.print(val, 1);
    Serial.print(F(",V_RMS:"));
    Serial.println(refRms, 1);
  } else if (modo == MODO_TRIMPOT_MV) {
    Serial.print(F("Sinal_mV:"));
    Serial.print(val, 1);
    Serial.print(F(",Offset_mV:"));
    Serial.println(refOffset, 0);
  }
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
      Serial.println(F("\n>>> [TELA PAUSADA] Digite seus comandos com calma. Envie 'P' para retomar. <<<\n"));
      mostrarStatus();
    } else {
      Serial.println(F("\n>>> [RETORNANDO LEITURA EM TEMPO REAL...] <<<\n"));
    }
    return;
  }

  if (upper == "M0") {
    modoAtual = MODO_ONDA_TEMPO_REAL;
    streamPausado = false;
    pausaTemporariaAteMs = millis() + 1000UL;
    Serial.println(F("\n>>> Modo M0: Senoide v_AC + V_RMS (Abra o Plotter Serial!) <<<\n"));
  } else if (upper == "M1") {
    modoAtual = MODO_TRIMPOT_MV;
    streamPausado = false;
    pausaTemporariaAteMs = millis() + 1000UL;
    Serial.println(F("\n>>> Modo M1: Sinal Bruto mV + Offset_mV (Ajuste do Trimpot) <<<\n"));
  } else if (upper == "M2") {
    modoAtual = MODO_MULTIMETRO_RMS;
    streamPausado = false;
    pausaTemporariaAteMs = millis() + 800UL;
    Serial.println(F("\n>>> Modo M2: Multimetro lento (1 leitura por segundo no Monitor Serial) <<<\n"));
  } else if (upper == "OSC") {
    modoOscAtivo = true;
    salvarCalibracaoNVS();
    pausaTemporariaAteMs = millis() + 1000UL;
    Serial.print(F("\n>>> Modo OSC ativado: ")); Serial.print(ciclosNaTela);
    Serial.println(F(" ciclos suaves com trigger! <<<\n"));
  } else if (upper == "STREAM") {
    modoOscAtivo = false;
    salvarCalibracaoNVS();
    pausaTemporariaAteMs = millis() + 1000UL;
    Serial.println(F("\n>>> Modo STREAM ativado: fluxo continuo 450 Hz <<<\n"));
  } else if (upper.startsWith("CICLOS")) {
    int c = upper.substring(6).toInt();
    if (c >= 1 && c <= 4) {
      ciclosNaTela = c;
      modoOscAtivo = true;
      salvarCalibracaoNVS();
      pausaTemporariaAteMs = millis() + 1000UL;
      Serial.print(F("\n>>> Zoom ajustado para ")); Serial.print(ciclosNaTela);
      Serial.println(F(" ciclo(s) na tela do Plotter! <<<\n"));
    } else {
      Serial.println(F("\n# Uso: CICLOS 1..4 (padrao: 4)\n"));
    }
  } else if (upper.startsWith("HOLD")) {
    long h = upper.substring(4).toInt();
    if (h >= 0 && h <= 5000) {
      holdOscMs = (uint32_t)h;
      pausaTemporariaAteMs = millis() + 1000UL;
      Serial.print(F("\n>>> Pausa entre quadros OSC: ")); Serial.print(holdOscMs); Serial.println(F(" ms <<<\n"));
    }
  } else if (upper.startsWith("CAL")) {
    float vRef = upper.substring(3).toFloat();
    if (vRef >= 20.0f && vRef <= 400.0f) {
      calibrarComMultimetro(vRef);
    } else {
      Serial.println(F("\n# Uso correto: CAL 127.4 ou CAL 220.0 (Com o sensor ligado na tomada!)\n"));
    }
  } else if (upper == "ZERO") {
    calibrarZero();
  } else if (upper == "+") {
    fatorCalibracao *= 1.01f;
    salvarCalibracaoNVS();
    Serial.print(F("\n# Ganho +1%: ")); Serial.println(fatorCalibracao, 5);
  } else if (upper == "-") {
    fatorCalibracao *= 0.99f;
    salvarCalibracaoNVS();
    Serial.print(F("\n# Ganho -1%: ")); Serial.println(fatorCalibracao, 5);
  } else if (upper.startsWith("GAIN")) {
    float g = upper.substring(4).toFloat();
    if (g > 0.001f && g < 20.0f) {
      fatorCalibracao = g;
      salvarCalibracaoNVS();
      Serial.print(F("\n# Novo ganho salvo: ")); Serial.println(fatorCalibracao, 5);
    }
  } else if (upper == "STATUS") {
    mostrarStatus();
  } else if (upper == "RESET") {
    fatorCalibracao = 0.50000f;
    limiarRuidoMv   = 4.0f;
    modoOscAtivo    = true;
    ciclosNaTela    = 4;
    holdOscMs       = 400;
    salvarCalibracaoNVS();
    Serial.println(F("\n# Calibracao restaurada para o padrao de fabrica.\n"));
  } else if (upper == "HELP" || upper == "?") {
    pausaTemporariaAteMs = millis() + 8000UL;
    mostrarAjuda();
  } else {
    float vDireto = upper.toFloat();
    if (vDireto >= 50.0f && vDireto <= 300.0f) {
      calibrarComMultimetro(vDireto);
    } else {
      Serial.println(F("\n# Comando invalido. Digite HELP para ver as opcoes ou P para pausar.\n"));
    }
  }
}

void calibrarComMultimetro(float vRefVolts) {
  const int amostrasCal = AMOSTRAS_POR_CICLO * 30;
  int64_t sMv = 0;
  int64_t sQuad = 0;
  uint32_t tUs = micros();

  for (int i = 0; i < amostrasCal; i++) {
    while ((int32_t)(micros() - tUs) < 0) {}
    tUs += PASSO_US;
    uint16_t mv = (uint16_t)analogReadMilliVolts(PIN_ZMPT);
    sMv   += (int64_t)mv;
    sQuad += (int64_t)mv * (int64_t)mv;
  }

  double media = (double)sMv / (double)amostrasCal;
  double var   = ((double)sQuad / (double)amostrasCal) - (media * media);
  float rmsMedidoMv = (var > 0.0) ? (float)sqrt(var) : 0.0f;

  Serial.println(F("\n================================================================"));
  if (rmsMedidoMv < limiarRuidoMv) {
    Serial.println(F("  [FALHA NA CALIBRACAO] Nenhuma tensao AC detectada no sensor!"));
    Serial.print(F("  Variacao AC lida: apenas "));
    Serial.print(rmsMedidoMv, 2);
    Serial.println(F(" mV_rms."));
    Serial.println(F("  -> CONECTE os bornes do ZMPT101B na tomada AC antes de calibrar!"));
    Serial.println(F("================================================================\n"));
    proximoSampleUs = micros();
    return;
  }

  fatorCalibracao = vRefVolts / rmsMedidoMv;
  salvarCalibracaoNVS();
  proximoSampleUs = micros();

  Serial.println(F("  [CALIBRACAO CONCLUIDA E SALVA NA MEMORIA DA ESP32!]"));
  Serial.print(F("  - Tensao de referencia (Multimetro): "));
  Serial.print(vRefVolts, 2); Serial.println(F(" V"));
  Serial.print(F("  - Sinal AC medido no pino D4:        "));
  Serial.print(rmsMedidoMv, 2); Serial.println(F(" mV_rms"));
  Serial.print(F("  - Offset DC medido:                  "));
  Serial.print((float)media, 1); Serial.println(F(" mV"));
  Serial.print(F("  - Novo Fator de Calibracao salvo:    "));
  Serial.print(fatorCalibracao, 5); Serial.println(F(" V/mV"));
  Serial.println(F("================================================================\n"));
}

void calibrarZero() {
  Serial.println(F("\n================================================================"));
  if (vRmsMv > 25.0f) {
    Serial.println(F("  [ERRO] Desconecte a tomada AC antes de enviar o comando ZERO!"));
    Serial.println(F("================================================================\n"));
    return;
  }
  limiarRuidoMv = fmaxf(2.5f, vRmsMv * 2.2f);
  salvarCalibracaoNVS();
  Serial.print(F("  [ZERO CALIBRADO] Offset_DC = "));
  Serial.print(offsetDcMv, 1);
  Serial.print(F(" mV | Limiar de Ruido = "));
  Serial.print(limiarRuidoMv, 2);
  Serial.println(F(" mV_rms"));
  Serial.println(F("================================================================\n"));
}

// ======================== NVS E DIAGNÓSTICO =================================

void carregarCalibracaoNVS() {
  prefs.begin("zmpt101b", true);
  fatorCalibracao = prefs.getFloat("k_cal", 0.50000f);
  limiarRuidoMv   = prefs.getFloat("noise_mv", 4.0f);
  modoOscAtivo    = prefs.getBool("osc_mode", true);
  ciclosNaTela    = constrain(prefs.getInt("osc_cic", 4), 1, 4);
  prefs.end();
}

void salvarCalibracaoNVS() {
  prefs.begin("zmpt101b", false);
  prefs.putFloat("k_cal", fatorCalibracao);
  prefs.putFloat("noise_mv", limiarRuidoMv);
  prefs.putBool("osc_mode", modoOscAtivo);
  prefs.putInt("osc_cic", ciclosNaTela);
  prefs.end();
}

void mostrarStatus() {
  Serial.println(F("\n------------------ STATUS ATUAL (ZMPT101B) ------------------"));
  Serial.print(F("  Pino ADC:         GPIO ")); Serial.print(PIN_ZMPT);
  Serial.println(F(" (D4 - mesmo lado do 3V3 e GND)"));
  Serial.print(F("  Tensao V_RMS:     ")); Serial.print(vRmsVolts, 2); Serial.println(F(" V"));
  Serial.print(F("  Sinal AC Bruto:   ")); Serial.print(vRmsMv, 2); Serial.println(F(" mV_rms"));
  Serial.print(F("  Offset DC:        ")); Serial.print(offsetDcMv, 1);
  Serial.println(F(" mV (Esperado em 3.3V: ~1650 mV)"));
  Serial.print(F("  Ganho Salvo:      ")); Serial.print(fatorCalibracao, 5); Serial.println(F(" V/mV"));
  Serial.print(F("  Plotter:          "));
  if (modoOscAtivo) {
    Serial.print(F("OSC Zoom (")); Serial.print(ciclosNaTela);
    Serial.print(F(" ciclos / 500 pts | Hold=")); Serial.print(holdOscMs); Serial.println(F(" ms)"));
  } else {
    Serial.println(F("STREAM continuo (450 Hz)"));
  }
  Serial.println(F("-------------------------------------------------------------\n"));
}

void mostrarAjuda() {
  Serial.println(F("\n================ COMANDOS SERIAL ===================="));
  Serial.println(F("  P           -> PAUSA / RETOMA a rolagem da tela"));
  Serial.println(F("  M0          -> Plotter: Senoide AC + V_RMS (PADRAO)"));
  Serial.println(F("  M1          -> Plotter: Sinal bruto mV (ajustar Trimpot)"));
  Serial.println(F("  M2          -> Monitor: V_RMS calmo 1x por segundo"));
  Serial.println(F("  OSC / STREAM-> Modo Osciloscopio com Zoom vs Fluxo Continuo"));
  Serial.println(F("  CICLOS 1..4 -> Quantos ciclos mostrar na tela (padrao: 4)"));
  Serial.println(F("  HOLD 400    -> Pausa entre quadros OSC em ms (0 = continuo)"));
  Serial.println(F("  127.4       -> Calibra com a tensao do multimetro"));
  Serial.println(F("  + / -       -> Ajuste fino de +1% ou -1% no ganho"));
  Serial.println(F("  ZERO        -> Calibra ruido de fundo (tomada desligada)"));
  Serial.println(F("  STATUS/RESET-> Mostra ou restaura parametros NVS"));
  Serial.println(F("=====================================================\n"));
}
