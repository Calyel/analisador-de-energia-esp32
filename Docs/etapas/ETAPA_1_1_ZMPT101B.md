# Etapa 1.1 — Ligação, Calibração e Leitura AC em Tempo Real (ZMPT101B)

Este documento detalha o procedimento passo a passo para ligar, calibrar (fisicamente no trimpot e via software na ESP32) e visualizar a tensão alternada ($60\text{ Hz}$) em tempo real usando a **ESP32 DevKit V1** e o sensor **ZMPT101B**.

---

## 1. Esquema de Ligação (ESP32 DevKit V1 + ZMPT101B)

> **Atenção (Segurança e Nível Lógico)**:
> 1. **Alimente o módulo ZMPT101B com `3.3V` (`3V3` da ESP32)**, e não com `5V`. Quando alimentado em `3.3V`, o amplificador operacional do módulo centraliza o sinal senoidal em $\approx 1.65\text{ V}$ (metade de $V_{CC}$), mantendo toda a excursão da onda dentro do limite seguro de `0V` a `3.3V` do ADC da ESP32.
> 2. Os bornes verdes do ZMPT101B (`L` e `N`) são conectados diretamente à rede elétrica ($127\text{ V}$ ou $220\text{ V}$ AC). **Nunca toque nos terminais de alta tensão ou na parte primária da placa com a rede energizada.**

Todas as ligações utilizam a mesma lateral da placa **ESP32 DevKit V1** (lado do pino `3V3`):

| Pino do Módulo ZMPT101B | Pino na ESP32 DevKit V1 (Mesmo lado do `3V3`) | Função |
| :--- | :--- | :--- |
| **VCC** | **3V3** | Alimentação de $3.3\text{ V}$ |
| **GND** | **GND** *(ao lado do `3V3`)* | Referência comum ($0\text{ V}$) |
| **OUT** | **D4 (`GPIO 4`)** *(5º pino a partir do `3V3`)* | Entrada analógica de 12 bits |
| **Borne AC 1** | **Fase (Rede AC)** | Entrada primária do transformador isolador |
| **Borne AC 2** | **Neutro (Rede AC)** | Entrada primária do transformador isolador |

---

## 2. Arquitetura do Firmware

O sketch [`etapa1_zmpt101b_calibracao.ino`](../../firmware/etapa1_zmpt101b_calibracao/etapa1_zmpt101b_calibracao.ino) implementa:

- **Amostragem contínua determinística a $1800\text{ Hz}$** ($30\text{ amostras/ciclo}$ de $60\text{ Hz}$, passo de $555\text{ }\mu\text{s}$).
- **Janela deslizante (*Rolling True RMS*) em $O(1)$** sobre $6\text{ ciclos}$ ($180\text{ amostras} = 100\text{ ms}$) usando acumuladores `int64_t` sem erro acumulado de ponto flutuante.
- **Calibração interativa via Serial** com salvamento persistente na memória Flash não-volátil (**NVS / `Preferences`**).
- **3 modos de visualização integrados** (`115200` baud, terminador *Nova-linha*):
  - `M0`: **Plotter Serial** — Senoide instantânea `v_AC` (V) + `V_RMS` (V) em tempo real ($600\text{ pontos/s}$).
  - `M1`: **Plotter Serial** — Sinal bruto `Sinal_mV` + `Offset_mV` para ajuste físico do trimpot.
  - `M2`: **Monitor Serial** — Telemetria numérica em tempo real ($10\text{ Hz}$) com `V_RMS`, `V_Pico_Teorico`, `Sensor_AC`, `Offset_DC`, `Faixa [min..max mV]` e `Ganho`.

---

## 3. Passo a Passo de Calibração e Uso

1. **Ajuste físico do trimpot (`M1`)**: Com o ZMPT101B conectado à tomada, abra `Ferramentas -> Plotter Serial` (`Ctrl+Shift+L`), envie `M1` e ajuste o trimpot azul até que a senoide oscile de forma limpa e simétrica dentro da faixa segura (`200 mV` a `3050 mV`), centrada próximo de `1650 mV`.
2. **Calibração automática com multímetro (`CAL <tensao>`)**: Meça a tensão da tomada com um multímetro True RMS (ex.: `127.8 V`) e envie `CAL 127.8` (ou digite apenas `127.8`). A ESP32 amostra $30\text{ ciclos}$ ($500\text{ ms}$), calcula $k_{\text{cal}} = V_{\text{ref}} / V_{\text{RMS, mV}}$ e grava na NVS.
3. **Monitoramento em tempo real (`M0` / `M2`)**:
   - Envie `M0` e abra o **Plotter Serial** para visualizar a forma de onda alternada `v_AC` e o envelope `V_RMS`.
   - Envie `M2` no **Monitor Serial** para acompanhar os valores eficazes, offset DC e diagnóstico de saturação.

---

## 4. Evidência de Validação em Bancada

Teste realizado na rede elétrica ($127\text{ V}_{\text{RMS}}$ nominal) com o ZMPT101B alimentado em `3.3V` e sinal conectado ao pino `D4` (`GPIO 4`) da ESP32 DevKit V1:

| Parâmetro Observado | Valor Medido em Bancada | Status |
| :--- | :--- | :---: |
| **Tensão RMS (`V_RMS`)** | $\approx 127.8\text{ V}$ (oscilando entre $126.7\text{ V}$ e $128.9\text{ V}$) | Validado |
| **Tensão de Pico Teórica (`V_Pico_Teorico`)** | $\approx 180.7\text{ V}$ | Validado |
| **Sinal AC no Sensor (`Sensor_AC`)** | $\approx 357.5\text{ mV}_{\text{RMS}}$ | Validado |
| **Offset DC (`Offset_DC`)** | $\approx 1673\text{ mV}$ *(centralizado em $\approx V_{CC}/2$)* | Validado |
| **Excursão Instantânea (`Faixa`)** | $1127\text{ mV}$ a $2271\text{ mV}$ *(ampla margem sem ceifamento)* | Validado |
| **Fator de Calibração Salvo (`Ganho`)** | `0.35757 V/mV` *(salvo na NVS)* | Validado |

![Saída calibrada no Monitor Serial — Etapa 1.1](../evidencias/etapa_1_1_saida_calibragem.png)
