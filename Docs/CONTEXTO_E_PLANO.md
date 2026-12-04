# Analisador de Qualidade de Energia Elétrica — Contexto, Plano de Ação e Diário de Bordo

## 1. Visão Geral e Objetivo do Projeto
O objetivo deste projeto é **projetar, modelar, simular e testar um analisador de qualidade de energia elétrica** baseado no microcontrolador **ESP32 (DevKit V1)**, aplicando o **método cartesiano** (dividir o problema complexo em partes menores, independentes e testáveis incrementalmente).

---

## 2. Componentes de Hardware e Restrições de Projeto

### 2.1. Componentes Principais
| Componente | Função no Sistema | Observações Técnicas |
| :--- | :--- | :--- |
| **ESP32 DevKit V1** | Cérebro do analisador (Aquisição ADC, DSP e conectividade Wi-Fi) | ADC de 12 bits (`0` a `4095`), faixa lógica de `0V` a `3.3V`. Recomendado usar pinos do **ADC1** (`GPIO 32`, `33`, `34`, `35`, `36`, `39`) pois o ADC2 conflita com o Wi-Fi. |
| **ZMPT101B** | Sensor de Tensão AC | Transformador de potencial (2mA:2mA) + amplificador operacional com trimpot de ajuste de ganho e offset DC em $V_{CC}/2$. Provê isolação galvânica. |
| **SCT-013-030** (`30A / 1V`) | Sensor de Corrente AC | Transformador de corrente não-invasivo com *burden* interno de $62\text{ }\Omega$. Provê isolação galvânica. Requer malha de polarização DC ($1.65\text{ V}$ via `10kΩ + 10kΩ` e capacitor `10µF`). |

### 2.2. Pré-Requisitos e Restrições (Especificação do Projeto)
1. **Condicionamento e Isolação**:
   - Receber o sinal da rede elétrica com **isolação galvânica** via transformadores de medida (`ZMPT101B` e `SCT-013`).
   - Filtrar componentes de alta frequência (**filtro anti-aliasing**) e entregar o sinal condicionado aos limites do ADC da ESP32 (`0V` a `3.3V`).
2. **Funcionalidades Exigidas**:
   - Acompanhamento dos valores eficazes (**RMS**) por fase, neutro e terra.
   - Checagem de oscilações na **frequência padrão da rede** ($60\text{ Hz}$).
   - Cálculo de **potência ativa ($\text{kW}$)**, **reativa ($\text{kVAr}$)** e **aparente ($\text{kVA}$)**.
   - Monitoramento do **Fator de Potência ($FP$)**.
   - Detecção de **distorções harmônicas** de tensão e corrente ($DHT / THD$).
   - Identificação de **assimetrias críticas** entre as fases do sistema.
   - **Armazenamento de dados por semanas** para diagnósticos profundos.
   - **Análise de conformidade à legislação vigente** (ex.: PRODIST Módulo 8 da ANEEL) e **geração automática de relatórios**.
   - **Acesso remoto** aos dados e relatórios.
3. **Validação**:
   - Validação final utilizando aplicações em sistemas elétricos reais em ambiente controlado ou simulações **Hardware-in-the-Loop (HIL)**.

---

## 3. Decomposição Cartesiana — Plano de Ação em Etapas

Para tornar o desenvolvimento previsível e tranquilo, o projeto foi dividido em **6 Módulos** e sub-etapas incrementais. Nosso foco prioritário inicial é o **Módulo 1 (Coleta e Condicionamento de Dados)**.

```
[Módulo 1: Coleta e Condicionamento] ──► [Módulo 2: DSP no Tempo (RMS, f, P, Q, S, FP)]
                                                  │
                                                  ▼
[Módulo 4: Armazenamento Semanal] ◄── [Módulo 3: Frequência (FFT/THD) e Assimetria]
          │
          ▼
[Módulo 5: PRODIST, Relatórios e Remoto] ──► [Módulo 6: Validação Real / HIL]
```

### Módulo 1: Coleta de Dados, Condicionamento e Calibração (Foco Atual)
- [x] **Etapa 1.1 — Sensor de Tensão (`ZMPT101B`) Individual**:
  - Conexão segura com a ESP32 DevKit V1 (alimentação em `3.3V` para manter offset em $\approx 1.65\text{ V}$ dentro da janela segura do ADC).
  - Firmware único com **plotagem da onda senoidal de tensão AC** no Serial Plotter e **calibração interativa via Serial** (ajuste de offset DC, ganho por multímetro de referência e salvamento na memória não-volátil NVS da ESP32).
- [x] **Etapa 1.2 — Sensor de Corrente (`SCT-013-030`) Individual (Contexto e Firmware Dedicado)**:
  - Validação estática ($72\text{ }\Omega$ no P2) e teste funcional com lâmpada LED ($N=2$ voltas, $1.1\text{ mV}_{\text{rms}} \approx 16.5\text{ mA}$).
  - Especificação do divisor de tensão `10kΩ + 10kΩ` para offset de $1.65\text{ V}$ + capacitor de $10\text{ }\mu\text{F}$ documentada em `Docs/etapas/ETAPA_1_2_SCT013_030.md`.
  - Firmware dedicado implementado e compilado (`firmware/etapa1_2_sct013_calibracao/etapa1_2_sct013_calibracao.ino`) com sobreamostragem 4x ($0.25\text{ mV}$), calibração NVS (`VOLTAS`, `CAL`, `CALMA`, `ZERO`, `NOISE`) e plotagem AC da corrente.
- [x] **Etapa 1.3 — Aquisição Simultânea Tensão + Corrente (Monofásico — Fase Única)**:
  - Firmware implementado e compilado (`firmware/etapa1_3_monofasico_vi/etapa1_3_monofasico_vi.ino`) com amostragem simétrica (`V-I-I-V` a $1800\text{ Hz}$), calibração NVS independente (`CALV`, `CALI`, `CALIMA`, `VOLTAS`), modo Osciloscópio (`OSC`, `CICLOS 1..4`) e plotagem dupla (`M0` + `AUTO`).
  - **Validada em bancada**: leitura simultânea estável (`V_RMS ~ 131.6 V`, `I_RMS ~ 8.08 A`, `S ~ 1065 VA`) e plotagem senoidal dupla em fase registrada em `Docs/evidencias/etapa_1_3_*.png`.
- [ ] **Etapa 1.4 — Expansão Multicanal e Filtragem Anti-Aliasing**:
  - Dimensionamento/simulação do filtro passa-baixas e leitura dos canais de Fase, Neutro e Terra.

### Módulo 2: Processamento Digital de Sinais (Domínio do Tempo)
- [ ] **Etapa 2.1 — Valores Eficazes (True RMS)**:
  - Cálculo discreto:
    $$V_{\text{RMS}} = \sqrt{\frac{1}{N} \sum_{n=0}^{N-1} v^2[n]}, \quad I_{\text{RMS}} = \sqrt{\frac{1}{N} \sum_{n=0}^{N-1} i^2[n]}$$
- [ ] **Etapa 2.2 — Medição de Frequência da Rede**:
  - Detecção de cruzamento por zero (*Zero-Crossing*) com histerese e interpolação linear para medir oscilações em torno de $60\text{ Hz}$.
- [ ] **Etapa 2.3 — Potências e Fator de Potência**:
  - Potência Ativa: $P = \frac{1}{N} \sum_{n=0}^{N-1} v[n] \cdot i[n]$
  - Potência Aparente: $S = V_{\text{RMS}} \cdot I_{\text{RMS}}$
  - Potência Reativa: $Q = \sqrt{S^2 - P^2}$
  - Fator de Potência: $FP = \frac{P}{S}$

### Módulo 3: Harmônicos (Domínio da Frequência) e Assimetria Trifásica
- [ ] **Etapa 3.1 — FFT e Distorção Harmônica Total (THD)**:
  - Aplicação de FFT sobre janelas inteiras de ciclos de $60\text{ Hz}$ para extrair fundamental ($60\text{ Hz}$) e harmônicos ($3^\text{a}, 5^\text{a}, 7^\text{a}\dots$).
- [ ] **Etapa 3.2 — Identificação de Assimetrias entre Fases**:
  - Comparação dos valores eficazes e ângulos entre fases para detecção de desequilíbrios críticos.

### Módulo 4: Armazenamento de Longo Prazo
- [ ] **Etapa 4.1 — Persistência de Dados por Semanas**:
  - Agregação de janelas (ex.: médias/máximos/mínimos a cada 1 min ou 10 min conforme padrão PRODIST) e gravação local (SD/LittleFS) e/ou envio para banco de dados remoto.

### Módulo 5: Conformidade Legal, Relatórios e Acesso Remoto
- [ ] **Etapa 5.1 — Motor de Conformidade (PRODIST Módulo 8)**:
  - Classificação automática de tensão (Adequada, Precária, Crítica), frequência, $FP \ge 0.92$ e $DHT$.
- [ ] **Etapa 5.2 — Dashboard Web e Geração Automática de Relatórios**:
  - Interface remota para consulta de gráficos históricos e exportação de relatório de diagnóstico.

### Módulo 6: Simulação e Validação (Ambiente Controlado / HIL)
- [ ] **Etapa 6.1 — Simulação do Condicionamento de Sinais**.
- [ ] **Etapa 6.2 — Testes Práticos em Bancada / HIL**.

---

## 4. Diário de Bordo (Log de Desenvolvimento)

> **Regra de Governança**: Toda alteração de código, hardware, documentação ou teste realizado no projeto deve ser registrada abaixo em ordem cronológica.

### [2026-11-30] — Criação do Contexto, Plano Cartesiano e Firmware Etapa 1.1 (ZMPT101B)
- **O que foi feito**:
  1. Criação do documento mestre `Docs/CONTEXTO_E_PLANO.md` estruturando os requisitos das especificações, lista de hardware (`ESP32 DevKit V1`, `ZMPT101B`, `SCT-013`) e decomposição cartesiana em 6 módulos.
  2. Desenvolvimento do firmware da **Etapa 1.1** (`firmware/etapa1_zmpt101b_calibracao/etapa1_zmpt101b_calibracao.ino`) para a **ESP32 DevKit V1** focado exclusivamente no sensor de tensão **ZMPT101B**:
     - Amostragem determinística com `micros()` e leitura calibrada de fábrica do ADC da ESP32 via `analogReadMilliVolts()` no pino `GPIO 34` (ADC1_CH6).
     - Remoção automática de offset DC (nível médio em $\approx 1.65\text{ V}$) e conversão para tensão instantânea $v(t)$ em Volts.
     - **Modo Plotter de Onda AC (Padrão)**: Captura janelas de ciclos de $60\text{ Hz}$ sem jitter de Serial durante a aquisição e plota no **Serial Plotter** a senoide de tensão alternada $v(t)$ junto com os envelopes $+V_{\text{RMS}}$, $-V_{\text{RMS}}$ e $0\text{ V}$.
     - **Calibração Interativa no mesmo Firmware**: Comandos via Serial (`CAL <tensao_multimetro>`, `ZERO`, `MODE`, `GAIN <valor>`, `STATUS`, `RESET`) com salvamento automático na memória flash não-volátil (`Preferences` / NVS) da ESP32.
  3. Criação do guia prático de ligação e calibração do ZMPT101B em `Docs/etapas/ETAPA_1_1_ZMPT101B.md`.

### [2026-12-01] — Validação em Bancada da Etapa 1.1, Organização do Repositório e Versionamento Git
- **O que foi feito**:
  1. **Validação em bancada da Etapa 1.1 (`ZMPT101B` + `ESP32 DevKit V1`)**:
     - Ligação consolidada na lateral do pino `3V3` (`3V3`, `GND`, `D4 / GPIO 4`) com leitura em tempo real a $1800\text{ Hz}$ e janela deslizante *Rolling True RMS* em $O(1)$.
     - Calibração concluída com sucesso em rede $127\text{ V}$: `V_RMS` $\approx 127.8\text{ V}$, `Offset_DC` $\approx 1673\text{ mV}$, `Sensor_AC` $\approx 357.5\text{ mV}_{\text{RMS}}$, excursão segura de `1127..2271 mV` (sem ceifamento) e ganho `0.35757 V/mV` salvo na memória NVS.
     - Evidência arquivada em `Docs/evidencias/etapa_1_1_saida_calibragem.png` e documentada em `Docs/etapas/ETAPA_1_1_ZMPT101B.md`.
  2. **Organização estrutural das pastas e inicialização do repositório Git**:
     - Criação do `README.md` raiz, `.gitignore`, subpastas `Docs/etapas/`, `Docs/evidencias/`, `hardware/` e `software/`.
     - Inicialização do repositório Git local (`main`) com histórico separado por etapas em commits semânticos e configuração do remoto GitHub (`origin`).

### [2026-12-03] — Contextualização dos Sensores (`ZMPT101B` e `SCT-013-030`) e Firmware Monofásico Simultâneo (Etapa 1.3)
- **O que foi feito**:
  1. **Organização e padronização dos guias dos sensores em `Docs/etapas/`**:
     - Movimentação e integração do guia de corrente do usuário para `Docs/etapas/ETAPA_1_2_SCT013_030.md` (com nota de compatibilidade para o pino `D15 / GPIO 15` na lateral do `3V3` e opção `GPIO 34` em `ADC1`).
     - Padronização completa do guia do sensor de tensão `Docs/etapas/ETAPA_1_1_ZMPT101B.md` no mesmo formato técnico (especificações, histórico de bancada, condicionamento de sinal, BOM, diagrama elétrico, matemática, firmware e diagnóstico).
     - Criação do guia unificado `Docs/etapas/ETAPA_1_3_MONOFASICO_VI.md` detalhando a ligação simultânea dos dois sensores para uma fase, calibração e visualização dupla.
  2. **Firmware Monofásico Unificado (`firmware/etapa1_3_monofasico_vi/etapa1_3_monofasico_vi.ino`)**:
     - Amostragem simétrica intercalada (`V-I-I-V`) a $1800\text{ Hz}$ (centroide temporal idêntico e sobreamostragem 2x para precisão de $0.5\text{ mV}$) com janela deslizante $O(1)$ em `int64_t` e `double` (sem erro de cancelamento para cargas pequenas).
     - Calibração independente com persistência na NVS (`CALV`, `CALI`, `CALIMA`, `VOLTAS`, `ZEROV`, `ZEROI`, `NOISEI`), importando automaticamente `k_cal` da Etapa 1.1 na primeira execução.
     - Plotagem simultânea de tensão e corrente (`M0` com suporte a `AUTO` / `ISCALE`), modos individuais (`M1`, `M2`, `M3`) e monitor calmo (`M4`), verificados por compilação para `esp32doit-devkit-v1` via `arduino-builder` sem erros ou warnings.

### [2026-12-03] — Firmware Dedicado do Sensor de Corrente SCT-013-030 (Etapa 1.2)
- **O que foi feito**:
  1. Desenvolvimento do firmware exclusivo para corrente (`firmware/etapa1_2_sct013_calibracao/etapa1_2_sct013_calibracao.ino`) na **ESP32 DevKit V1** (pino padrão `D15 / GPIO 15`, na lateral do `3V3`, com opção documentada para `GPIO 34`).
  2. Sobreamostragem 4x por tick a $1800\text{ Hz}$ (resolução efetiva de $0.25\text{ mV}$) e janela deslizante $O(1)$ de 6 ciclos em `int64_t` + `double` para capturar com estabilidade até cargas pequenas como lâmpadas LED ($\approx 1.1\text{ mV}_{\text{rms}}$).
  3. Calibração interativa com persistência na NVS (`VOLTAS`, `CAL`, `CALMA`, `ZERO`, `NOISE`, `VREDE`, `UNIT A/MA`) e 3 modos de visualização (`M0` onda AC + `I_RMS`, `M1` sinal bruto mV para conferir $1.65\text{ V}$, `M2` amperímetro calmo `1x/s`), compilado sem erros nem warnings via `arduino-builder`.
  4. **Primeiro ensaio em bancada (`Docs/evidencias/etapa_1_2_diagnostico_sct013.png`)**: firmware executado em `GPIO 15` (`N=2`, `k_I=0.01500 A/mV`); diagnóstico automático acusou `Offset_DC` em `269.7 mV` (faixa `128..908 mV`, alerta `[VERIFIQUE DIVISOR 10k/10k + P2]`), indicando necessidade de revisar a polarização DC de $1.65\text{ V}$ na protoboard antes da calibração final.

### [2026-12-04] — Modo Osciloscópio com Zoom e Trigger nos Firmwares (Etapas 1.1, 1.2 e 1.3)
- **O que foi feito**:
  1. Identificada a causa da compressão horizontal no Plotter Serial da Arduino IDE 1.8.19 (`500` pontos de largura exibindo ~`66` ciclos em fluxo contínuo de `450 Hz`).
  2. Implementado o **Modo Osciloscópio com Zoom (`OSC`, padrão)** nos 3 firmwares (`etapa1_zmpt101b_calibracao`, `etapa1_2_sct013_calibracao` e `etapa1_3_monofasico_vi`), mantendo amostragem contínua em `1800 Hz` em segundo plano:
     - Captura de janela sincronizada por *trigger* de subida com fração sub-amostra e interpolação *Catmull-Rom* para preencher os `500` pontos do Plotter com `4` ciclos amplos e suaves (`125` pontos/ciclo).
     - Novos comandos interativos persistidos na NVS: `CICLOS 1..4`, `HOLD <ms>`, `OSC` e `STREAM`.
  3. Todos os 3 firmwares compilados e validados para `esp32doit-devkit-v1` via `arduino-builder` com zero erros e zero warnings.
  4. **Validação em bancada da Etapa 1.3 (`Tensão + Corrente simultâneas`)**:
     - Divisor do `SCT-013-030` corrigido e ensaio conjunto realizado com carga de $\approx 1{,}06\text{ kVA}$ (`D4` tensão + `D15` corrente).
     - `M0` (`OSC` + `AUTO`) exibiu 4 ciclos limpos, sincronizados por trigger e proporcionais (`V` $\approx \pm 188\text{ V}$ e `I_Esc` $\approx \pm 120$), arquivado em `Docs/evidencias/etapa_1_3_plot_duplo_vi_auto.png` e `Docs/evidencias/etapa_1_3_telemetria_vi_osc.png`.
     - `M4` registrou `V_RMS` $\approx 131.6\text{ V}$, `I_RMS` $\approx 8.08\text{ A}$, `S` $\approx 1065\text{ VA}`, `Off[V:1643 I:1296 mV]` e `FaixaV[1149..2136]` / `FaixaI[427..2169]` sem ceifamento em regime permanente (`Docs/evidencias/etapa_1_3_monitor_calmo_m4.png`).
