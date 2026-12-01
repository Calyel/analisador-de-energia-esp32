/*
 * ============================================================================
 * PROJETO: Analisador de Qualidade de Energia Elétrica
 * ETAPA 1.1: Tensão em Tempo Real + Calibração (ZMPT101B + ESP32 DevKit V1)
 * ============================================================================
 *
 * LIGAÇÕES (TODAS DO MESMO LADO DO PINO 3V3 DA ESP32 DEVKIT V1 - 30 PINOS):
 *   Na lateral onde fica o pino 3V3 (canto próximo ao conector USB), os pinos
 *   em sequência são: [3V3] -> [GND] -> [D15] -> [D2] -> [D4].
 *
 *   - VCC do ZMPT101B  ---> Pino 3V3 da ESP32
 *   - GND do ZMPT101B  ---> Pino GND da ESP32 (ao lado do 3V3)
 *   - OUT do ZMPT101B  ---> Pino D4 (GPIO 4) da ESP32 (mesmo lado do 3V3!)
 *
 * ARQUITETURA EM TEMPO REAL:
 *   - Amostragem contínua a 1800 Hz (30 amostras/ciclo de 60 Hz, passo de 556 us).
 *   - Janela deslizante (Rolling True RMS) em O(1) usando acumuladores int64_t
 *     de 6 ciclos (180 amostras = 100 ms), recalculando Offset DC, V_RMS e
 *     tensão instantânea v(t) a cada nova amostra sem pausas e sem deriva.
 *   - Leitura de comandos Serial 100% não-bloqueante.
 * ============================================================================
 */

#include <Arduino.h>
#include <Preferences.h>
#include <math.h>

// ======================== CONFIGURAÇÃO DE HARDWARE ==========================
// Pino D4 (GPIO 4) fica do mesmo lado do pino 3V3 e GND na ESP32 DevKit V1!
// (Caso prefira usar o D15 que fica colado no GND desse mesmo lado, troque para 15)
static const int PIN_ZMPT = 4;

// ======================== PARÂMETROS DE AMOSTRAGEM ==========================
static const int FREQ_REDE_HZ        = 60;
static const int AMOSTRAS_POR_CICLO  = 30;   // 30 amostras/ciclo -> fs = 1800 Hz
static const int CICLOS_JANELA       = 6;    // Janela deslizante de 6 ciclos (100 ms)
static const int TAM_JANELA          = AMOSTRAS_POR_CICLO * CICLOS_JANELA; // 180 amostras
static const uint32_t PASSO_US       = 1000000UL / (FREQ_REDE_HZ * AMOSTRAS_POR_CICLO); // 555 us

// A cada 3 amostras (600 Hz) envia 1 ponto para o Serial Plotter em tempo real
// sem saturar a taxa de transmissão de 115200 bps.
static const int DIVISOR_STREAM_PLOT = 3;

// Limites de alerta para ceifamento (clipping) em milivolts (alimentação 3.3V)
static const uint16_t MV_MIN_SEGURO  = 200;
static const uint16_t MV_MAX_SEGURO  = 3050;

// ======================== MODOS DE VISUALIZAÇÃO =============================
enum ModoSaida {
  MODO_ONDA_TEMPO_REAL = 0, // M0: Plota senoide v_AC (V) + V_RMS (V) em tempo real
  MODO_TRIMPOT_MV      = 1, // M1: Plota sinal bruto (mV) + Offset DC em tempo real
  MODO_MULTIMETRO_RMS  = 2  // M2: Exibe painel numérico em tempo real (10x por segundo)
};

// ======================== ESTADO GLOBAL =====================================
Preferences prefs;
ModoSaida modoAtual = MODO_ONDA_TEMPO_REAL;

// Parâmetros de calibração (salvos na NVS)
float fatorCalibracao = 0.5000f; // Volts AC por mV AC
float limiarRuidoMv   = 4.0f;    // Abaixo disso em mV RMS considera 0.0 V

// Buffer circular de soma deslizante O(1) (sem erro de arredondamento float)
uint16_t bufferMv[TAM_JANELA];
int      idxJanela   = 0;
bool     janelaCheia = false;
int64_t  somaMv      = 0;
int64_t  somaQuadMv  = 0;

// Grandezas instantâneas atualizadas a 1800 Hz
float offsetDcMv  = 1650.0f;
float vRmsMv      = 0.0f;
float vRmsVolts   = 0.0f;
float vInstVolts  = 0.0f;
uint16_t ultimoMv = 1650;

// Monitoramento de pico/saturação no último bloco
uint16_t minMvRecente = 3300;
uint16_t maxMvRecente = 0;

// Temporizadores
uint32_t proximoSampleUs     = 0;
uint32_t ultimoMultimetroMs  = 0;
int      contadorDecimacao   = 0;

// Buffer não-bloqueante para comandos Serial
char cmdBuffer[48];
int  cmdLen = 0;

// ======================== PROTÓTIPOS ========================================
void carregarCalibracaoNVS();
void salvarCalibracaoNVS();
void inicializarJanela();
void processarAmostraTempoReal();
void lerSerialNaoBloqueante();
void executarComando(String cmd);
void calibrarComMultimetro(float vRefVolts);
void calibrarZero();
void mostrarStatus();
void mostrarAjuda();

// ======================== SETUP =============================================
void setup() {
  Serial.begin(115200);
  delay(300);

  pinMode(PIN_ZMPT, INPUT);
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_ZMPT, ADC_11db);

  carregarCalibracaoNVS();
  inicializarJanela();

  Serial.println();
  Serial.println(F("================================================================"));
  Serial.println(F("  ZMPT101B EM TEMPO REAL - ESP32 DevKit V1 (Pino D4 / GPIO 4)"));
  Serial.println(F("  Comandos: CAL 127.0 | M0 (Onda) | M1 (Trimpot) | M2 (RMS)"));
  Serial.println(F("================================================================"));

  proximoSampleUs = micros();
}

// ======================== LOOP EM TEMPO REAL ================================
void loop() {
  // 1. Leitura não-bloqueante de comandos enviados pelo usuário
  lerSerialNaoBloqueante();

  // 2. Amostragem determinística a 1800 Hz (a cada 555 us)
  uint32_t agoraUs = micros();
  if ((int32_t)(agoraUs - proximoSampleUs) >= 0) {
    proximoSampleUs += PASSO_US;
    // Evita acúmulo caso alguma operação como gravação na NVS tenha tomado tempo
    if ((int32_t)(agoraUs - proximoSampleUs) > (int32_t)(PASSO_US * 4)) {
      proximoSampleUs = agoraUs + PASSO_US;
    }

    processarAmostraTempoReal();

    // 3. Streaming contínuo em tempo real para o Serial Plotter (M0 e M1)
    contadorDecimacao++;
    if (contadorDecimacao >= DIVISOR_STREAM_PLOT) {
      contadorDecimacao = 0;

      // Só escreve se houver espaço livre no buffer TX da UART para NUNCA travar a amostragem
      if (Serial.availableForWrite() >= 36) {
        if (modoAtual == MODO_ONDA_TEMPO_REAL) {
          Serial.print(F("v_AC:"));
          Serial.print(vInstVolts, 1);
          Serial.print(F(",V_RMS:"));
          Serial.println(vRmsVolts, 1);
        } else if (modoAtual == MODO_TRIMPOT_MV) {
          Serial.print(F("Sinal_mV:"));
          Serial.print(ultimoMv);
          Serial.print(F(",Offset_mV:"));
          Serial.println(offsetDcMv, 0);
        }
      }
    }
  }

  // 4. Modo M2: Multímetro Digital RMS em Tempo Real (atualiza a cada 100 ms)
  if (modoAtual == MODO_MULTIMETRO_RMS) {
    uint32_t agoraMs = millis();
    if (agoraMs - ultimoMultimetroMs >= 100) {
      ultimoMultimetroMs = agoraMs;

      bool saturando = (minMvRecente <= MV_MIN_SEGURO) || (maxMvRecente >= MV_MAX_SEGURO);

      Serial.print(F("V_RMS: "));
      Serial.print(vRmsVolts, 2);
      Serial.print(F(" V | V_Pico_Teorico: "));
      Serial.print(vRmsVolts * 1.4142f, 1);
      Serial.print(F(" V | Sensor_AC: "));
      Serial.print(vRmsMv, 2);
      Serial.print(F(" mV_rms | Offset_DC: "));
      Serial.print(offsetDcMv, 1);
      Serial.print(F(" mV | Faixa["));
      Serial.print(minMvRecente);
      Serial.print(F(".."));
      Serial.print(maxMvRecente);
      Serial.print(F(" mV] | Ganho: "));
      Serial.print(fatorCalibracao, 5);
      if (saturando) {
        Serial.print(F(" [ALERTA: CEIFANDO! GIRE O TRIMPOT]"));
      }
      Serial.println();

      // Reinicia rastreamento de mínimo/máximo para o próximo intervalo de 100 ms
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
    somaMv += (int64_t)leituraInicial;
    somaQuadMv += (int64_t)leituraInicial * (int64_t)leituraInicial;
  }
  idxJanela = 0;
  janelaCheia = true;
}

/**
 * Executa em O(1) a cada 555 us:
 * - Remove a amostra mais antiga de 100 ms atrás e insere a amostra atual.
 * - Atualiza o Offset DC, o True RMS (V_RMS) e a tensão instantânea v(t).
 */
void processarAmostraTempoReal() {
  uint16_t novoMv = (uint16_t)analogReadMilliVolts(PIN_ZMPT);
  uint16_t antigoMv = bufferMv[idxJanela];

  // Atualização O(1) exata da janela deslizante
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

  // Média (Offset DC) e Variância (Quadrado do RMS AC) sobre os 6 ciclos
  float mediaMv = (float)somaMv / (float)TAM_JANELA;
  float mediaQuad = (float)somaQuadMv / (float)TAM_JANELA;
  float varianciaMv = mediaQuad - (mediaMv * mediaMv);
  if (varianciaMv < 0.0f) varianciaMv = 0.0f;

  offsetDcMv = mediaMv;
  vRmsMv     = sqrtf(varianciaMv);

  // Aplica deadband (filtro de zero quando desconectado da tomada) e fator de calibração
  if (vRmsMv < limiarRuidoMv) {
    vRmsVolts  = 0.0f;
    vInstVolts = 0.0f;
  } else {
    vRmsVolts  = vRmsMv * fatorCalibracao;
    vInstVolts = ((float)novoMv - offsetDcMv) * fatorCalibracao;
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

  if (upper == "M0") {
    modoAtual = MODO_ONDA_TEMPO_REAL;
    Serial.println(F("# Modo M0: Senoide v_AC + V_RMS em tempo real (Serial Plotter)"));
  } else if (upper == "M1") {
    modoAtual = MODO_TRIMPOT_MV;
    Serial.println(F("# Modo M1: Sinal bruto em mV em tempo real (Ajuste do Trimpot)"));
  } else if (upper == "M2") {
    modoAtual = MODO_MULTIMETRO_RMS;
    Serial.println(F("# Modo M2: Multimetro RMS em tempo real (10x/s)"));
  } else if (upper.startsWith("CAL")) {
    float vRef = upper.substring(3).toFloat();
    if (vRef >= 20.0f && vRef <= 400.0f) {
      calibrarComMultimetro(vRef);
    } else {
      Serial.println(F("# Uso correto: CAL 127.4 ou CAL 220.0"));
    }
  } else if (upper == "ZERO") {
    calibrarZero();
  } else if (upper == "+") {
    fatorCalibracao *= 1.01f;
    salvarCalibracaoNVS();
    Serial.print(F("# Ganho +1%: "));
    Serial.println(fatorCalibracao, 5);
  } else if (upper == "-") {
    fatorCalibracao *= 0.99f;
    salvarCalibracaoNVS();
    Serial.print(F("# Ganho -1%: "));
    Serial.println(fatorCalibracao, 5);
  } else if (upper.startsWith("GAIN")) {
    float g = upper.substring(4).toFloat();
    if (g > 0.001f && g < 20.0f) {
      fatorCalibracao = g;
      salvarCalibracaoNVS();
      Serial.print(F("# Novo ganho salvo: "));
      Serial.println(fatorCalibracao, 5);
    }
  } else if (upper == "STATUS") {
    mostrarStatus();
  } else if (upper == "RESET") {
    fatorCalibracao = 0.5000f;
    limiarRuidoMv   = 4.0f;
    salvarCalibracaoNVS();
    Serial.println(F("# Calibracao resetada para o padrao."));
  } else if (upper == "HELP" || upper == "?") {
    mostrarAjuda();
  } else {
    // Atalho direto: se digitar apenas a tensão do multímetro (ex: "127.3" ou "220")
    float vDireto = upper.toFloat();
    if (vDireto >= 50.0f && vDireto <= 300.0f) {
      calibrarComMultimetro(vDireto);
    } else {
      Serial.println(F("# Comando invalido. Digite HELP para ver as opcoes."));
    }
  }
}

void calibrarComMultimetro(float vRefVolts) {
  // Usa a média de 30 ciclos (500 ms) para calibrar com máxima estabilidade
  const int amostrasCal = AMOSTRAS_POR_CICLO * 30;
  int64_t sMv = 0;
  int64_t sQuad = 0;
  uint32_t tUs = micros();

  for (int i = 0; i < amostrasCal; i++) {
    while ((int32_t)(micros() - tUs) < 0) {}
    tUs += PASSO_US;
    uint16_t mv = (uint16_t)analogReadMilliVolts(PIN_ZMPT);
    sMv += (int64_t)mv;
    sQuad += (int64_t)mv * (int64_t)mv;
  }

  float media = (float)sMv / (float)amostrasCal;
  float var = ((float)sQuad / (float)amostrasCal) - (media * media);
  float rmsMedidoMv = (var > 0.0f) ? sqrtf(var) : 0.0f;

  if (rmsMedidoMv < limiarRuidoMv) {
    Serial.println(F("# [ERRO] Sinal AC muito fraco! Conecte o ZMPT101B na tomada antes de calibrar."));
    return;
  }

  fatorCalibracao = vRefVolts / rmsMedidoMv;
  salvarCalibracaoNVS();
  proximoSampleUs = micros();

  Serial.print(F("# [CALIBRADO] V_ref="));
  Serial.print(vRefVolts, 2);
  Serial.print(F(" V | Sensor="));
  Serial.print(rmsMedidoMv, 2);
  Serial.print(F(" mV_rms | Novo Ganho="));
  Serial.print(fatorCalibracao, 5);
  Serial.println(F(" V/mV (Salvo na Flash!)"));
}

void calibrarZero() {
  if (vRmsMv > 25.0f) {
    Serial.println(F("# [ERRO] Desconecte a tomada AC antes de enviar o comando ZERO!"));
    return;
  }
  limiarRuidoMv = fmaxf(2.5f, vRmsMv * 2.2f);
  salvarCalibracaoNVS();
  Serial.print(F("# [ZERO CALIBRADO] Offset_DC="));
  Serial.print(offsetDcMv, 1);
  Serial.print(F(" mV | Novo Limiar de Ruido="));
  Serial.print(limiarRuidoMv, 2);
  Serial.println(F(" mV_rms"));
}

// ======================== NVS E DIAGNÓSTICO =================================

void carregarCalibracaoNVS() {
  prefs.begin("zmpt101b", true);
  fatorCalibracao = prefs.getFloat("k_cal", 0.5000f);
  limiarRuidoMv   = prefs.getFloat("noise_mv", 4.0f);
  prefs.end();
}

void salvarCalibracaoNVS() {
  prefs.begin("zmpt101b", false);
  prefs.putFloat("k_cal", fatorCalibracao);
  prefs.putFloat("noise_mv", limiarRuidoMv);
  prefs.end();
}

void mostrarStatus() {
  Serial.println(F("------------------ STATUS ZMPT101B ------------------"));
  Serial.print(F("  Pino ADC: GPIO "));
  Serial.print(PIN_ZMPT);
  Serial.println(F(" (D4 - mesmo lado do 3V3 e GND)"));
  Serial.print(F("  V_RMS Atual: "));
  Serial.print(vRmsVolts, 2);
  Serial.println(F(" V"));
  Serial.print(F("  Offset DC:   "));
  Serial.print(offsetDcMv, 1);
  Serial.println(F(" mV"));
  Serial.print(F("  Ganho Salvo: "));
  Serial.print(fatorCalibracao, 5);
  Serial.println(F(" V/mV"));
  Serial.println(F("-----------------------------------------------------"));
}

void mostrarAjuda() {
  Serial.println(F("================ COMANDOS SERIAL ===================="));
  Serial.println(F("  M0          -> Plota Senoide AC + V_RMS em tempo real (Serial Plotter)"));
  Serial.println(F("  M1          -> Plota sinal bruto (mV) para ajustar Trimpot (Serial Plotter)"));
  Serial.println(F("  M2          -> Modo Multimetro: mostra V_RMS em texto 10x/s (Serial Monitor)"));
  Serial.println(F("  CAL 127.4   -> Calibra automaticamente com a leitura do seu multimetro"));
  Serial.println(F("  127.4       -> Atalho: basta digitar a tensao do multimetro e dar Enter"));
  Serial.println(F("  + / -       -> Ajuste fino de +1% ou -1% no ganho"));
  Serial.println(F("  ZERO        -> Calibra o ruido de fundo (com a tomada AC desligada)"));
  Serial.println(F("  STATUS      -> Mostra configuracao atual"));
  Serial.println(F("  RESET       -> Restaura valores de fabrica"));
  Serial.println(F("====================================================="));
}
