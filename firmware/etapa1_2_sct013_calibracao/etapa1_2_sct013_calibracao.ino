/*
 * ============================================================================
 * PROJETO: Analisador de Qualidade de Energia Elétrica
 * ETAPA 1.2: Corrente em Tempo Real + Calibração (SCT-013-030 + ESP32 DevKit V1)
 * ============================================================================
 *
 * SENSOR E CONDICIONAMENTO:
 *   - Sensor: SCT-013-030 (30 A / 1 V AC — JÁ possui resistor burden interno
 *     de 62 ohms; NÃO instale resistor burden externo em paralelo!).
 *   - Polarização DC em ~1,65 V:
 *       * R1 = 10 kΩ entre 3V3 da ESP32 e o Nó Médio (V_mid)
 *       * R2 = 10 kΩ entre o Nó Médio (V_mid) e GND da ESP32
 *       * C1 = 10 µF (positivo no V_mid, negativo no GND)
 *   - Plugue P2 (3,5 mm):
 *       * Base (Sleeve)  ---> Nó Médio (V_mid ~ 1,65 V)
 *       * Anel (Ring)    ---> Sem conexão (NC)
 *       * Ponta (Tip)    ---> Pino ADC da ESP32 (D15 por padrão)
 *
 * PINAGEM PADRÃO (MESMO LADO DO PINO 3V3 DA ESP32 DEVKIT V1 - 30 PINOS):
 *   Fileira do 3V3: [3V3] -> [GND] -> [D15] -> [D2] -> [D4]
 *   - Pino padrão: D15 (GPIO 15 — colado no GND; evita D2 por causa do LED/boot).
 *   - Para usar ADC1 (compatível com Wi-Fi futuro): troque PIN_SCT para 34.
 *
 * ARQUITETURA DSP EM TEMPO REAL:
 *   - Amostragem contínua a 1800 Hz (30 amostras/ciclo de 60 Hz, passo de 555 us)
 *     com sobreamostragem 4x por ponto (resolução efetiva de 0,25 mV e metade
 *     do ruído térmico do ADC, essencial para cargas pequenas como lâmpada LED).
 *   - Janela deslizante exata O(1) de 6 ciclos (180 amostras = 100 ms) usando
 *     acumuladores int64_t + cálculo em double (64 bits).
 *
 * COMANDOS VIA SERIAL (115200 baud, Nova-linha):
 *   M0         -> Plotter Serial: Onda de corrente + I_RMS em tempo real [PADRÃO]
 *   M1         -> Plotter Serial: Sinal bruto (mV) + Offset_mV (conferir 1,65 V)
 *   M2         -> Monitor Serial: Modo Amperímetro Calmo (1 leitura por segundo)
 *   P          -> Pausa / Retoma a rolagem na tela para digitar com calma
 *   VOLTAS 2   -> Define nº de voltas na garra (k_I = 0.030 / N; padrão N = 2)
 *   CAL 5.42   -> Calibra com amperímetro em Amperes (salva na NVS)
 *   CALMA 450  -> Calibra informando a corrente em miliamperes (salva na NVS)
 *   ZERO       -> Calibra zona morta com a carga desligada
 *   NOISE 0    -> Ajusta zona morta em mV_rms (0 desliga corte para cargas LED)
 *   UNIT A/MA  -> Alterna unidade do gráfico M0 entre A e mA (padrão: mA)
 *   VREDE 127  -> Define tensão nominal da rede para estimar potência (VA) no M2
 *   + / -      -> Ajuste fino de +1% ou -1% no ganho
 *   STATUS     -> Exibe parâmetros e leituras atuais
 *   RESET      -> Restaura valores padrão (N = 2 voltas)
 *   HELP       -> Lista todos os comandos
 * ============================================================================
 */

#include <Arduino.h>
#include <Preferences.h>
#include <math.h>

// ======================== CONFIGURAÇÃO DE HARDWARE ==========================
// Pino D15 (GPIO 15) fica logo abaixo do GND na mesma fileira do 3V3!
// (Para usar ADC1 compatível com Wi-Fi futuro, troque para 34)
static const int PIN_SCT = 15;

// ======================== PARÂMETROS DO SENSOR ==============================
static const float SCT_CORRENTE_NOMINAL_A  = 30.0f;   // SCT-013-030 -> 30 A
static const float SCT_TENSAO_NOMINAL_MV   = 1000.0f; // Saída nominal -> 1 V (1000 mV)

// ======================== PARÂMETROS DE AMOSTRAGEM ==========================
static const int FREQ_REDE_HZ        = 60;
static const int AMOSTRAS_POR_CICLO  = 30;   // 30 amostras/ciclo -> fs = 1800 Hz
static const int CICLOS_JANELA       = 6;    // Janela deslizante de 6 ciclos (100 ms)
static const int TAM_JANELA          = AMOSTRAS_POR_CICLO * CICLOS_JANELA; // 180 amostras
static const uint32_t PASSO_US       = 1000000UL / (FREQ_REDE_HZ * AMOSTRAS_POR_CICLO); // 555 us

// A cada 4 amostras (450 Hz) envia 1 ponto para o Plotter Serial em tempo real
static const int DIVISOR_STREAM_PLOT = 4;

// Limites de alerta para ceifamento (clipping) em milivolts (offset esperado ~1650 mV)
static const uint16_t MV_MIN_SEGURO  = 200;
static const uint16_t MV_MAX_SEGURO  = 3050;

// ======================== MODOS DE VISUALIZAÇÃO =============================
enum ModoSaida {
  MODO_ONDA_TEMPO_REAL = 0, // M0: Plotter -> Senoide i(t) + I_RMS em tempo real
  MODO_SINAL_BRUTO_MV  = 1, // M1: Plotter -> Sinal bruto (mV) + Offset_mV (~1650 mV)
  MODO_AMPERIMETRO     = 2  // M2: Monitor -> Leitura calma 1x por segundo
};

// ======================== ESTADO GLOBAL =====================================
Preferences prefs;
ModoSaida modoAtual = MODO_ONDA_TEMPO_REAL;

bool     streamPausado        = false;
uint32_t pausaTemporariaAteMs = 0;

// Parâmetros de calibração persistidos na NVS
int   voltasSct      = 2;        // Padrão do guia: 2 voltas na garra (N = 2)
float fatorCorrente  = 0.01500f; // A / mV -> (30 A / 1000 mV) / 2 = 0.01500 A/mV
float limiarRuidoMv  = 0.8f;     // Zona morta (~12 mA em N=2; use NOISE 0 para cargas LED)
float tensaoRedeRef  = 127.0f;   // Referência nominal para estimar VA no modo M2
bool  plotEmAmperes  = false;    // false = mA (padrão), true = Amperes no M0

// Buffer circular em unidades de 0,25 mV (soma de 4 leituras ADC por amostra)
uint16_t buffer4x[TAM_JANELA];
int      idxJanela   = 0;
int64_t  soma4x      = 0;
int64_t  somaQuad4x  = 0;

// Grandezas instantâneas atualizadas a 1800 Hz
float offsetDcMv   = 1650.0f;
float iRmsMv       = 0.0f;
float iRmsAmps     = 0.0f;
float iInstAmps    = 0.0f;
float ultimoMv     = 1650.0f;

uint16_t minMvRecente = 3300;
uint16_t maxMvRecente = 0;

// Temporizadores
uint32_t proximoSampleUs     = 0;
uint32_t ultimoMonitorMs     = 0;
int      contadorDecimacao   = 0;

// Buffer não-bloqueante para comandos Serial
char cmdBuffer[48];
int  cmdLen = 0;

// ======================== PROTÓTIPOS ========================================
void carregarCalibracaoNVS();
void salvarCalibracaoNVS();
uint16_t lerAmostra4x();
void inicializarJanela();
void processarAmostraTempoReal();
void lerSerialNaoBloqueante();
void executarComando(String cmd);
void calibrarComReferencia(float iRefAmps);
void calibrarZero();
void mostrarStatus();
void mostrarAjuda();

// ======================== SETUP =============================================
void setup() {
  Serial.begin(115200);
  delay(350);

  // Configura resolução e atenuação global antes de iniciar o canal ADC (ESP32 Core 3.x)
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);
  analogReadMilliVolts(PIN_SCT);

  carregarCalibracaoNVS();
  inicializarJanela();

  Serial.println();
  Serial.println(F("================================================================"));
  Serial.print(F("  SCT-013-030 EM TEMPO REAL - ESP32 DevKit V1 (GPIO "));
  Serial.print(PIN_SCT);
  Serial.println(F(")"));
  Serial.println(F("  Comandos: M0 (Onda) | M1 (Bruto mV) | M2 (Calmo) | P (Pausa)"));
  Serial.println(F("            VOLTAS 2 | CAL 5.42 | CALMA 450 | NOISE 0 | HELP"));
  Serial.println(F("================================================================"));

  proximoSampleUs = micros();
}

// ======================== LOOP PRINCIPAL ====================================
void loop() {
  // 1. Leitura 100% não-bloqueante de comandos enviados pelo usuário
  lerSerialNaoBloqueante();

  // 2. Amostragem determinística contínua a 1800 Hz (555 us)
  uint32_t agoraUs = micros();
  if ((int32_t)(agoraUs - proximoSampleUs) >= 0) {
    proximoSampleUs += PASSO_US;
    if ((int32_t)(agoraUs - proximoSampleUs) > (int32_t)(PASSO_US * 4)) {
      proximoSampleUs = agoraUs + PASSO_US;
    }

    processarAmostraTempoReal();

    bool emPausa = streamPausado || ((int32_t)(millis() - pausaTemporariaAteMs) < 0);

    // 3. Streaming contínuo para o Plotter Serial (M0 e M1)
    contadorDecimacao++;
    if (contadorDecimacao >= DIVISOR_STREAM_PLOT) {
      contadorDecimacao = 0;

      if (!emPausa && Serial.availableForWrite() >= 36) {
        if (modoAtual == MODO_ONDA_TEMPO_REAL) {
          if (plotEmAmperes) {
            Serial.print(F("i_A:"));
            Serial.print(iInstAmps, 3);
            Serial.print(F(",I_RMS_A:"));
            Serial.println(iRmsAmps, 3);
          } else {
            Serial.print(F("i_mA:"));
            Serial.print(iInstAmps * 1000.0f, 1);
            Serial.print(F(",I_RMS:"));
            Serial.println(iRmsAmps * 1000.0f, 1);
          }
        } else if (modoAtual == MODO_SINAL_BRUTO_MV) {
          Serial.print(F("Sinal_mV:"));
          Serial.print(ultimoMv, 1);
          Serial.print(F(",Offset_mV:"));
          Serial.println(offsetDcMv, 1);
        }
      }
    }
  }

  // 4. Modo M2: Amperímetro Digital Calmo no Monitor Serial (1x por segundo)
  if (modoAtual == MODO_AMPERIMETRO) {
    bool emPausa = streamPausado || ((int32_t)(millis() - pausaTemporariaAteMs) < 0);
    uint32_t agoraMs = millis();

    if (!emPausa && (agoraMs - ultimoMonitorMs >= 1000)) {
      ultimoMonitorMs = agoraMs;

      float potAparenteVA = iRmsAmps * tensaoRedeRef;

      Serial.print(F("I_RMS: "));
      Serial.print(iRmsAmps * 1000.0f, 1);
      Serial.print(F(" mA ("));
      Serial.print(iRmsAmps, 4);
      Serial.print(F(" A) | Pot_Est(@"));
      Serial.print(tensaoRedeRef, 0);
      Serial.print(F("V): "));
      Serial.print(potAparenteVA, 2);
      Serial.print(F(" VA | Sensor_AC: "));
      Serial.print(iRmsMv, 2);
      Serial.print(F(" mV_rms | Offset_DC: "));
      Serial.print(offsetDcMv, 1);
      Serial.print(F(" mV | Faixa["));
      Serial.print(minMvRecente);
      Serial.print(F(".."));
      Serial.print(maxMvRecente);
      Serial.print(F(" mV] | N="));
      Serial.print(voltasSct);

      if (offsetDcMv > 2600.0f || offsetDcMv < 600.0f) {
        Serial.print(F(" | [VERIFIQUE DIVISOR 10k/10k + P2 SLEEVE (~1650 mV)]"));
      } else if (minMvRecente <= MV_MIN_SEGURO || maxMvRecente >= MV_MAX_SEGURO) {
        Serial.print(F(" | [ALERTA: CEIFANDO! REDUZA AS VOLTAS NA GARRA]"));
      }
      Serial.println();

      minMvRecente = 3300;
      maxMvRecente = 0;
    }
  }
}

// ======================== NÚCLEO DSP O(1) EM TEMPO REAL =====================

/**
 * Sobreamostragem 4x para o canal único do SCT-013-030:
 * - Retorna soma em unidades de 0,25 mV (resolução efetiva 4x maior).
 * - Reduz pela metade o ruído aleatório do ADC da ESP32.
 */
uint16_t lerAmostra4x() {
  uint32_t s = analogReadMilliVolts(PIN_SCT);
  s += analogReadMilliVolts(PIN_SCT);
  s += analogReadMilliVolts(PIN_SCT);
  s += analogReadMilliVolts(PIN_SCT);
  return (uint16_t)s;
}

void inicializarJanela() {
  soma4x = 0;
  somaQuad4x = 0;
  uint16_t inicial = lerAmostra4x();

  for (int i = 0; i < TAM_JANELA; i++) {
    buffer4x[i] = inicial;
    soma4x     += (int64_t)inicial;
    somaQuad4x += (int64_t)inicial * (int64_t)inicial;
  }
  idxJanela = 0;
}

void processarAmostraTempoReal() {
  uint16_t novo4x = lerAmostra4x();
  uint16_t antigo4x = buffer4x[idxJanela];

  soma4x     += (int64_t)novo4x - (int64_t)antigo4x;
  somaQuad4x += (int64_t)novo4x * (int64_t)novo4x - (int64_t)antigo4x * (int64_t)antigo4x;

  buffer4x[idxJanela] = novo4x;
  idxJanela++;
  if (idxJanela >= TAM_JANELA) {
    idxJanela = 0;
  }

  ultimoMv = (float)novo4x * 0.25f;
  uint16_t mvInt = (uint16_t)(novo4x >> 2);
  if (mvInt < minMvRecente) minMvRecente = mvInt;
  if (mvInt > maxMvRecente) maxMvRecente = mvInt;

  // Cálculo em double (64 bits) evita perda de precisão ao subtrair offset^2 (~1650^2)
  double media4x     = (double)soma4x / (double)TAM_JANELA;
  double mediaQuad4x = (double)somaQuad4x / (double)TAM_JANELA;
  double variancia4x = mediaQuad4x - (media4x * media4x);
  if (variancia4x < 0.0) variancia4x = 0.0;

  offsetDcMv = (float)(media4x * 0.25);
  iRmsMv     = (float)(0.25 * sqrt(variancia4x));

  if (iRmsMv < limiarRuidoMv) {
    iRmsAmps  = 0.0f;
    iInstAmps = 0.0f;
  } else {
    iRmsAmps  = iRmsMv * fatorCorrente;
    iInstAmps = (ultimoMv - offsetDcMv) * fatorCorrente;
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

  // Pausa automática de 5s ao executar comando para leitura tranquila no Monitor Serial
  pausaTemporariaAteMs = millis() + 5000UL;

  if (upper == "P" || upper == "PAUSA" || upper == "PAUSE") {
    streamPausado = !streamPausado;
    pausaTemporariaAteMs = 0;
    if (streamPausado) {
      Serial.println(F("\n>>> [TELA PAUSADA] Digite com calma. Envie 'P' para retomar. <<<"));
      mostrarStatus();
    } else {
      Serial.println(F("\n>>> [RETOMANDO LEITURA EM TEMPO REAL...] <<<\n"));
    }
    return;
  }

  if (upper == "M0") {
    modoAtual = MODO_ONDA_TEMPO_REAL;
    streamPausado = false;
    pausaTemporariaAteMs = millis() + 1200UL;
    Serial.println(F("\n>>> Modo M0: Senoide de Corrente + I_RMS (Abra o Plotter Serial!) <<<\n"));
  } else if (upper == "M1") {
    modoAtual = MODO_SINAL_BRUTO_MV;
    streamPausado = false;
    pausaTemporariaAteMs = millis() + 1200UL;
    Serial.println(F("\n>>> Modo M1: Sinal Bruto mV + Offset_mV (Conferir 1,65 V) <<<\n"));
  } else if (upper == "M2") {
    modoAtual = MODO_AMPERIMETRO;
    streamPausado = false;
    pausaTemporariaAteMs = millis() + 800UL;
    Serial.println(F("\n>>> Modo M2: Amperimetro Calmo (1 leitura por segundo) <<<\n"));
  } else if (upper.startsWith("VOLTAS")) {
    int n = upper.substring(6).toInt();
    if (n >= 1 && n <= 30) {
      voltasSct = n;
      fatorCorrente = (SCT_CORRENTE_NOMINAL_A / SCT_TENSAO_NOMINAL_MV) / (float)voltasSct;
      salvarCalibracaoNVS();
      Serial.println(F("\n================================================================"));
      Serial.print(F("  [SCT-013-030] N = ")); Serial.print(voltasSct);
      Serial.print(F(" volta(s) -> Ganho teorico = "));
      Serial.print(fatorCorrente, 5);
      Serial.println(F(" A/mV"));
      Serial.print(F("  Faixa maxima efetiva: "));
      Serial.print(SCT_CORRENTE_NOMINAL_A / (float)voltasSct, 2);
      Serial.println(F(" A RMS (Salvo na Flash NVS)"));
      Serial.println(F("================================================================\n"));
    } else {
      Serial.println(F("\n# Uso: VOLTAS 2 (valor entre 1 e 30)\n"));
    }
  } else if (upper.startsWith("CALMA")) {
    float iMa = upper.substring(5).toFloat();
    if (iMa >= 5.0f && iMa <= 30000.0f) {
      calibrarComReferencia(iMa / 1000.0f);
    } else {
      Serial.println(F("\n# Uso: CALMA 450 (corrente real em miliamperes)\n"));
    }
  } else if (upper.startsWith("CAL")) {
    float iRef = upper.substring(3).toFloat();
    if (iRef >= 0.005f && iRef <= 30.0f) {
      calibrarComReferencia(iRef);
    } else {
      Serial.println(F("\n# Uso: CAL 5.42 (em Amperes) ou CALMA 450 (em mA)\n"));
    }
  } else if (upper == "ZERO") {
    calibrarZero();
  } else if (upper.startsWith("NOISE")) {
    float nMv = upper.substring(5).toFloat();
    if (nMv >= 0.0f && nMv <= 50.0f) {
      limiarRuidoMv = nMv;
      salvarCalibracaoNVS();
      Serial.print(F("\n# Zona morta definida para: "));
      Serial.print(limiarRuidoMv, 2);
      Serial.println(F(" mV_rms (0 desliga corte)\n"));
    } else {
      Serial.println(F("\n# Uso: NOISE 0.8 (ou NOISE 0 para cargas LED pequenas)\n"));
    }
  } else if (upper.startsWith("VREDE")) {
    float v = upper.substring(5).toFloat();
    if (v >= 50.0f && v <= 400.0f) {
      tensaoRedeRef = v;
      salvarCalibracaoNVS();
      Serial.print(F("\n# Tensao de referencia para VA no M2: "));
      Serial.print(tensaoRedeRef, 1);
      Serial.println(F(" V\n"));
    }
  } else if (upper == "UNIT A") {
    plotEmAmperes = true;
    salvarCalibracaoNVS();
    Serial.println(F("\n# Grafico M0 alterado para Amperes (i_A e I_RMS_A)\n"));
  } else if (upper == "UNIT MA") {
    plotEmAmperes = false;
    salvarCalibracaoNVS();
    Serial.println(F("\n# Grafico M0 alterado para miliamperes (i_mA e I_RMS)\n"));
  } else if (upper == "+") {
    fatorCorrente *= 1.01f;
    salvarCalibracaoNVS();
    Serial.print(F("\n# Ganho +1%: ")); Serial.println(fatorCorrente, 5);
  } else if (upper == "-") {
    fatorCorrente *= 0.99f;
    salvarCalibracaoNVS();
    Serial.print(F("\n# Ganho -1%: ")); Serial.println(fatorCorrente, 5);
  } else if (upper.startsWith("GAIN")) {
    float g = upper.substring(4).toFloat();
    if (g > 0.0001f && g < 5.0f) {
      fatorCorrente = g;
      salvarCalibracaoNVS();
      Serial.print(F("\n# Novo ganho salvo: ")); Serial.println(fatorCorrente, 5);
    }
  } else if (upper == "STATUS") {
    mostrarStatus();
  } else if (upper == "RESET") {
    voltasSct      = 2;
    fatorCorrente  = 0.01500f;
    limiarRuidoMv  = 0.8f;
    tensaoRedeRef  = 127.0f;
    plotEmAmperes  = false;
    salvarCalibracaoNVS();
    Serial.println(F("\n# Calibracao restaurada para o padrao (N = 2 voltas, 15 A/V).\n"));
  } else if (upper == "HELP" || upper == "?") {
    pausaTemporariaAteMs = millis() + 8000UL;
    mostrarAjuda();
  } else {
    Serial.println(F("\n# Comando invalido. Digite HELP para ver as opcoes ou P para pausar.\n"));
  }
}

void calibrarComReferencia(float iRefAmps) {
  const int amostrasCal = AMOSTRAS_POR_CICLO * 30; // 30 ciclos = 500 ms
  int64_t s4 = 0, sQ4 = 0;
  uint32_t tUs = micros();

  for (int i = 0; i < amostrasCal; i++) {
    while ((int32_t)(micros() - tUs) < 0) {}
    tUs += PASSO_US;
    uint16_t a4 = lerAmostra4x();
    s4  += (int64_t)a4;
    sQ4 += (int64_t)a4 * (int64_t)a4;
  }

  double media   = (double)s4 / (double)amostrasCal;
  double var     = ((double)sQ4 / (double)amostrasCal) - (media * media);
  float rmsMv    = (var > 0.0) ? (float)(0.25 * sqrt(var)) : 0.0f;

  Serial.println(F("\n================================================================"));
  if (rmsMv < 0.4f) {
    Serial.println(F("  [FALHA NA CALIBRACAO] Sinal AC muito fraco no SCT-013!"));
    Serial.print(F("  Sinal medido: ")); Serial.print(rmsMv, 2);
    Serial.println(F(" mV_rms. Ligue uma carga e passe apenas 1 fio na garra."));
    Serial.println(F("================================================================\n"));
    proximoSampleUs = micros();
    return;
  }

  fatorCorrente = iRefAmps / rmsMv;
  salvarCalibracaoNVS();
  proximoSampleUs = micros();

  Serial.println(F("  [CALIBRACAO DE CORRENTE CONCLUIDA E SALVA NA NVS!]"));
  Serial.print(F("  - Corrente de referencia:     "));
  Serial.print(iRefAmps, 4); Serial.print(F(" A ("));
  Serial.print(iRefAmps * 1000.0f, 1); Serial.println(F(" mA)"));
  Serial.print(F("  - Sinal AC no pino GPIO ")); Serial.print(PIN_SCT); Serial.print(F(":  "));
  Serial.print(rmsMv, 2); Serial.println(F(" mV_rms"));
  Serial.print(F("  - Offset DC medido:           "));
  Serial.print((float)(media * 0.25), 1); Serial.println(F(" mV"));
  Serial.print(F("  - Novo Ganho salvo (k_I):     "));
  Serial.print(fatorCorrente, 5); Serial.println(F(" A/mV"));
  Serial.println(F("================================================================\n"));
}

void calibrarZero() {
  Serial.println(F("\n================================================================"));
  if (iRmsMv > 8.0f) {
    Serial.println(F("  [ERRO] Desligue a carga antes de enviar o comando ZERO!"));
    Serial.println(F("================================================================\n"));
    return;
  }
  limiarRuidoMv = fmaxf(0.4f, iRmsMv * 1.8f);
  salvarCalibracaoNVS();
  Serial.print(F("  [ZERO CALIBRADO] Offset_DC = "));
  Serial.print(offsetDcMv, 1);
  Serial.print(F(" mV | Zona morta = "));
  Serial.print(limiarRuidoMv, 2);
  Serial.println(F(" mV_rms"));
  Serial.println(F("  Dica: Se for testar lampada LED (~1,1 mV rms), use 'NOISE 0'."));
  Serial.println(F("================================================================\n"));
}

// ======================== NVS E DIAGNÓSTICO =================================

void carregarCalibracaoNVS() {
  prefs.begin("sct013", true);
  voltasSct      = prefs.getInt("n_voltas", 2);
  fatorCorrente  = prefs.getFloat("k_i", 0.01500f);
  limiarRuidoMv  = prefs.getFloat("noise_mv", 0.8f);
  tensaoRedeRef  = prefs.getFloat("v_rede", 127.0f);
  plotEmAmperes  = prefs.getBool("unit_a", false);
  prefs.end();
}

void salvarCalibracaoNVS() {
  prefs.begin("sct013", false);
  prefs.putInt("n_voltas", voltasSct);
  prefs.putFloat("k_i", fatorCorrente);
  prefs.putFloat("noise_mv", limiarRuidoMv);
  prefs.putFloat("v_rede", tensaoRedeRef);
  prefs.putBool("unit_a", plotEmAmperes);
  prefs.end();
}

void mostrarStatus() {
  Serial.println(F("\n------------------ STATUS ATUAL (SCT-013-030) ------------------"));
  Serial.print(F("  Pino ADC:          GPIO ")); Serial.print(PIN_SCT);
  Serial.println(F(" (D15 - mesmo lado do 3V3 e GND)"));
  Serial.print(F("  Corrente I_RMS:    "));
  Serial.print(iRmsAmps * 1000.0f, 1); Serial.print(F(" mA ("));
  Serial.print(iRmsAmps, 4); Serial.println(F(" A)"));
  Serial.print(F("  Sinal AC Bruto:    ")); Serial.print(iRmsMv, 2); Serial.println(F(" mV_rms"));
  Serial.print(F("  Offset DC:         ")); Serial.print(offsetDcMv, 1);
  Serial.println(F(" mV (Esperado: ~1650 mV)"));
  Serial.print(F("  Voltas na Garra:   ")); Serial.println(voltasSct);
  Serial.print(F("  Ganho Salvo (k_I): ")); Serial.print(fatorCorrente, 5);
  Serial.print(F(" A/mV (")); Serial.print(fatorCorrente * 1000.0f, 2); Serial.println(F(" A/V)"));
  Serial.print(F("  Zona Morta:        ")); Serial.print(limiarRuidoMv, 2); Serial.println(F(" mV_rms"));
  Serial.println(F("----------------------------------------------------------------\n"));
}

void mostrarAjuda() {
  Serial.println(F("\n======================= COMANDOS SERIAL ========================"));
  Serial.println(F("  M0          -> Plotter: Senoide de Corrente + I_RMS (PADRAO)"));
  Serial.println(F("  M1          -> Plotter: Sinal bruto mV + Offset_mV (~1650 mV)"));
  Serial.println(F("  M2          -> Monitor: Amperimetro calmo (1 leitura por segundo)"));
  Serial.println(F("  P           -> PAUSA / RETOMA a tela para digitar com calma"));
  Serial.println(F("  VOLTAS 2    -> Calibracao teorica por voltas na garra (padrao 2)"));
  Serial.println(F("  CAL 5.42    -> Calibra com amperimetro em Amperes (salva NVS)"));
  Serial.println(F("  CALMA 450   -> Calibra informando em miliamperes (salva NVS)"));
  Serial.println(F("  ZERO        -> Calibra zona morta com a carga desligada"));
  Serial.println(F("  NOISE 0     -> Ajusta zona morta em mV (0 desliga para LED)"));
  Serial.println(F("  UNIT A / MA -> Escolhe A ou mA no grafico M0 (padrao: mA)"));
  Serial.println(F("  VREDE 127   -> Define tensao da rede para estimar VA no M2"));
  Serial.println(F("  + / -       -> Ajuste fino de +/-1% no ganho"));
  Serial.println(F("  STATUS      -> Mostra parametros salvos na memoria NVS"));
  Serial.println(F("  RESET       -> Restaura valores de fabrica (N = 2 voltas)"));
  Serial.println(F("================================================================\n"));
}
