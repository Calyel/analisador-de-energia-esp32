# Etapa 1.3 — Medição Monofásica Simultânea (Tensão + Corrente — Fase Única)

Este guia integra as **Etapas 1.1 (Tensão AC com ZMPT101B)** e **1.2 (Corrente AC com SCT-013-030)** em um único sistema monofásico na **ESP32 DevKit V1**, permitindo calibrar ambos os sensores de forma independente e visualizar **simultaneamente as formas de onda de tensão e corrente em tempo real**.

---

## 1. Arquitetura do Sistema Monofásico

| Canal | Sensor | Condicionamento | Pino Padrão (Lado `3V3`) | Pino Futuro (`ADC1` / Wi-Fi) |
| :--- | :--- | :--- | :--- | :--- |
| **Tensão AC ($v(t)$)** | **ZMPT101B** | Alimentado em `3V3` (offset interno $\approx 1{,}65\text{ V}$) | **`D4` (`GPIO 4`)** | `GPIO 35` (`ADC1_CH7`) |
| **Corrente AC ($i(t)$)** | **SCT-013-030** | Divisor `10 kΩ + 10 kΩ` + capacitor `10 µF` ($\approx 1{,}65\text{ V}$) | **`D15` (`GPIO 15`)** | `GPIO 34` (`ADC1_CH6`) |

> **Por que evitar o pino `D2` (`GPIO 2`)?** Na lateral do `3V3` da ESP32 DevKit V1, a sequência de pinos é `[3V3] -> [GND] -> [D15] -> [D2] -> [D4]`. O `D2` é ligado ao LED azul interno da placa (com resistor para `GND`) e participa do modo de gravação (*boot strapping*), o que derruba a tensão do divisor de $10\text{ k}\Omega$ e pode impedir o upload. Por isso usamos **`D4`** (tensão) e **`D15`** (corrente).

---

## 2. Esquema de Ligação Unificado (Mesma Lateral `3V3` da ESP32)

```text
  ===================== LADO DE BAIXA TENSÃO (ESP32) =====================

  ESP32 DevKit V1 (Lateral 3V3)
  ┌──────────────────────────┐
  │ 3V3 ──┬──────────────────┼──► ZMPT101B (VCC)
  │       │                  │
  │      [R1 = 10 kΩ]        │
  │       ├──┬───────────────┼──► Jack P2 (Base / Sleeve)
  │       │  │               │
  │      [R2] [C1 = 10 µF]   │    (P2 Ponta / Tip) ──► D15 (GPIO 15)
  │      10k │ (+ no meio)   │
  │ GND ──┴──┴───────────────┼──► ZMPT101B (GND)
  │                          │
  │ D15 (GPIO 15) ◄──────────┼─── Sinal Corrente (SCT-013-030)
  │ D4  (GPIO 4)  ◄──────────┼─── Sinal Tensão   (ZMPT101B OUT)
  └──────────────────────────┘

  ===================== LADO DE ALTA TENSÃO (REDE AC) ====================

  Fase   ──┬──► Borne L (ZMPT101B)
           └──► [Passa N=2 voltas pela garra do SCT-013-030] ──► Carga (ex.: Lâmpada)
                                                                       │
  Neutro ──┬──► Borne N (ZMPT101B)                                     │
           └───────────────────────────────────────────────────────────┘
```

> **Regras de Segurança:**
> 1. **Nunca passe Fase e Neutro juntos** dentro da garra do `SCT-013-030` (os campos magnéticos se anulam e a leitura fica em `0 A`). Passe **apenas UM condutor** com **2 voltas completas ($N = 2$)** no mesmo sentido.
> 2. Mantenha os bornes verdes do `ZMPT101B` isolados e não toque no primário com a rede ligada.

---

## 3. Estratégia de Aquisição e DSP (`etapa1_3_monofasico_vi.ino`)

O firmware [`etapa1_3_monofasico_vi.ino`](../../firmware/etapa1_3_monofasico_vi/etapa1_3_monofasico_vi.ino) implementa melhorias específicas para operar com dois canais e cargas pequenas:

1. **Amostragem Simétrica Intercalada (`V → I → I → V` a $1800\text{ Hz}$):**
   - Em cada passo de $555\text{ }\mu\text{s}$ ($30\text{ amostras/ciclo}$ de $60\text{ Hz}$), lê-se `V`, duas vezes `I`, e novamente `V`.
   - O centroide temporal das duas medições coincide exatamente (eliminando atraso de fase artificial entre $v(t)$ e $i(t)$) e a sobreamostragem 2x dobra a resolução efetiva para `0,5 mV`, reduzindo o ruído aleatório do ADC.
2. **Janela Deslizante $O(1)$ em `int64_t` + `double` (64 bits):**
   - Acumula exatamente $6\text{ ciclos}$ ($180\text{ amostras} = 100\text{ ms}$) para ambos os canais.
   - O uso de `double` evita erros de cancelamento numérico ao subtrair $\text{média}^2 \approx (1650\text{ mV})^2$ de sinais pequenos como lâmpadas LED ($\approx 1{,}1\text{ mV}_{\text{RMS}}$).
3. **Importação Automática da Etapa 1.1:**
   - Na primeira inicialização, se você já calibrou o `ZMPT101B` na Etapa 1.1, o firmware importa automaticamente `k_cal` da memória NVS (`"zmpt101b"`) para o novo namespace `"energia_1f"`.

---

## 4. Tutorial de Calibração e Plotagem Dupla (Tensão + Corrente)

Configure o **Monitor Serial** / **Plotter Serial** da Arduino IDE em **`115200` baud** e **`Nova-linha`**. Sempre que enviar um comando, a tela pausa automaticamente por **5 segundos** para facilitar a leitura (ou envie **`P`** para pausar/retomar manualmente).

### Passo 1 — Conferir os Offsets DC em Repouso (`M4` ou `M3`)
1. Com a ESP32 ligada na USB, abra o **Monitor Serial** e envie **`M4`** (modo calmo, 1 linha/s).
2. Verifique os dois offsets:
   `Off[V:1673 I:1650 mV]`
   - Ambos devem estar próximos de **`1650 mV`** (faixa normal: `1500 mV` a `1800 mV`).
   - Se `I` estiver perto de `0 mV` ou `3300 mV`, revise os dois resistores de $10\text{ k}\Omega$ e o pino `Base (Sleeve)` do conector P2.

### Passo 2 — Calibrar a Tensão (`ZMPT101B`)
*(Se já calibrou na Etapa 1.1, confira em `STATUS` se `k_V` já foi importado!)*
1. Conecte o `ZMPT101B` na tomada e meça a tensão com o multímetro (ex.: `127.8 V`).
2. Envie:
   ```text
   CALV 127.8
   ```
   A ESP32 amostra $30\text{ ciclos}$ e salva `k_V` na memória Flash (NVS).

### Passo 3 — Calibrar a Corrente (`SCT-013-030`)
Você tem **duas formas** (pode usar a teórica primeiro e refinar com a prática):
- **A) Calibração Teórica pelo Número de Voltas (`VOLTAS <N>`):**
  - Para **$N = 2$ voltas** *(padrão inicial do código)*: envie **`VOLTAS 2`** ($k_I = 0{,}01500\text{ A/mV}$).
  - Para **$N = 10$ voltas** *(recomendado se quiser visualizar com folga cargas minúsculas como lâmpada LED de $2\text{ W}$)*: dê 10 voltas na garra e envie **`VOLTAS 10`** ($k_I = 0{,}00300\text{ A/mV}$).
- **B) Calibração Prática com Alicate Amperímetro / Carga Conhecida:**
  - Ligue uma carga (ex.: ferro/secador/ventilador) e meça a corrente real:
    - Em Amperes: envie **`CALI 5.42`**
    - Em miliamperes: envie **`CALIMA 450`**
- *(Opcional — Cargas muito pequenas como LED)*: Por padrão a zona morta da corrente é `0,8 mV_rms` ($\approx 12\text{ mA}$ para $N=2$). Se quiser zerar o corte para enxergar sinais na casa de $1\text{ mV}$, envie **`NOISEI 0`**; para recalibrar a zona morta com a carga desligada, envie **`ZEROI`**.

### Passo 4 — Plotar Tensão e Corrente Simultaneamente (`M0`)
1. Feche o Monitor Serial e abra **`Ferramentas -> Plotter Serial`** (`Ctrl+Shift+L`).
2. Envie **`M0`** (modo padrão ao ligar). O gráfico exibirá em tempo real:
   - **`V`**: Tensão instantânea da fase em **Volts** ($\pm 180\text{ V}$ em rede $127\text{ V}$).
   - **`I_mA`**: Corrente instantânea da carga em **miliamperes** (ou **`I_Esc`** se usar escala ajustada).
3. **Ajuste visual da escala no `M0` (para qualquer potência de carga):**
   - **Carga pequena (ex.: Lâmpada LED de $16{,}5\text{ mA}$) ou Carga alta (ex.: Secador de $10\text{ A}$):** envie **`AUTO`**! O firmware ajusta automaticamente o fator visual para que a senoide de corrente fique com amplitude proporcional à de tensão na mesma janela do Plotter Serial.
   - Para fixar uma escala manual: envie **`ISCALE 1000`** (volta para mA exatos) ou **`ISCALE 100`** (útil para cargas de $1\text{ A}$ a $3\text{ A}$).
   - **Modos de zoom e escala no Plotter Serial (`500` pontos):**
     - Por padrão, o **Modo Osciloscópio (`OSC`)** captura `4` ciclos sincronizados por *trigger* e preenche os `500` pontos da tela com interpolação *Catmull-Rom*, evitando que a onda fique espremida.
     - Use **`CICLOS 1`** a **`CICLOS 4`** para ajustar quantos ciclos aparecem na tela, **`HOLD 400`** para controlar a pausa (em ms) entre quadros, ou **`STREAM`** / **`OSC`** para alternar com o fluxo contínuo a $450\text{ Hz}$.
     - **Modos individuais:** envie **`M1`** (só corrente em `mA` + `I_RMS_mA`), **`M2`** (só tensão em `V` + `V_RMS`) ou **`M3`** (sinal bruto em `mV` dos dois canais).

---

## 5. Evidências de Validação em Bancada (Fase Única — Tensão + Corrente)

Ensaio realizado na bancada com os dois sensores ligados simultaneamente na lateral `3V3` da **ESP32 DevKit V1** (`D4 / GPIO 4` para o `ZMPT101B` e `D15 / GPIO 15` para o `SCT-013-030` com $N = 2$ voltas) alimentando uma carga resistiva de $\approx 1{,}06\text{ kVA}$:

| Parâmetro Observado | Valor Medido em Bancada (`M4`) | Observação |
| :--- | :--- | :--- |
| **Tensão RMS (`V_RMS`)** | **`131,48 V` – `131,84 V`** ($\approx 131{,}6\text{ V}$) | Leitura estável |
| **Corrente RMS (`I_RMS`)** | **`7,83 A` – `8,92 A`** ($\approx 8{,}08\text{ A}$) | Forma de onda limpa e em fase com $v(t)$ |
| **Potência Aparente (`S`)** | **`1030 VA` – `1174 VA`** ($\approx 1065\text{ VA}$) | $S = V_{\text{RMS}} \cdot I_{\text{RMS}}$ |
| **Offsets DC (`Off`)** | **`V: 1643 mV`** \| **`I: 1296 mV`** | Tensão centrada; corrente deslocada para `~1,30 V` (ainda sem ceifar em regime permanente) |
| **Excursões Instantâneas** | `FaixaV[1149..2136 mV]` \| `FaixaI[427..2169 mV]` | Em regime permanente dentro da janela segura (`200..3050 mV`) |
| **Plotter Duplo (`M0` + `OSC` + `AUTO`)** | `4` ciclos sincronizados por *trigger* (`V` $\pm 188\text{ V}$ e `I_Esc` $\pm 120$) | Ondas proporcionais, suaves e alinhadas no zero |

### Plotagem Simultânea Tensão + Corrente (`M0` com `OSC` e `AUTO`)
![Plot duplo V e I_Esc em modo Osciloscópio com AUTO](../evidencias/etapa_1_3_plot_duplo_vi_auto.png)

### Amostras de Saída do Plotter (`V` e `I_Esc`)
![Saída numérica do modo M0 com AUTO](../evidencias/etapa_1_3_telemetria_vi_osc.png)

### Monitor Calmo (`M4` — V_RMS, I_RMS, Potência Aparente e Offsets)
![Monitor calmo M4 com leitura simultânea V+I](../evidencias/etapa_1_3_monitor_calmo_m4.png)
