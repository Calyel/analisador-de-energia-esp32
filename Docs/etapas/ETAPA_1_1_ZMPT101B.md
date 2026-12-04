# Guia de Projeto: Leitura de Tensão Alternada (CA) com ZMPT101B e ESP32

Este documento consolida os dados levantados nos testes de bancada e especifica o hardware, o condicionamento de sinal, a matemática de calibração e o firmware necessários para medir tensão alternada (CA) na rede elétrica utilizando a **ESP32 DevKit V1** e o módulo **ZMPT101B**.

---

## 1. Especificações do Sistema e Dados de Bancada

| Parâmetro | Especificação / Valor Validado |
| :--- | :--- |
| **Microcontrolador** | ESP32 DevKit V1 (Tensão lógica e referência do ADC: **3,3 V**, 12 bits) |
| **Sensor de Tensão** | Módulo **ZMPT101B** (Transformador de potencial + amplificador operacional LM358) |
| **Relação do Transformador** | **2 mA : 2 mA** (provê **isolação galvânica** entre a rede AC e a ESP32) |
| **Faixa Nominal do Sensor** | 0 V a 250 V AC (ajustável via trimpot multivoltas no módulo) |
| **Alimentação Recomendada** | **3,3 V (`3V3`)** *(crítico para centrar o sinal em $\approx 1,65\text{ V}$)* |
| **Offset DC na Saída (`OUT`)** | **$\approx 1{,}65\text{ V}$** (medido em bancada: **`~1673 mV`**) |
| **Ganho Calibrado em Bancada** | **`0,35757 V/mV`** (para `357,5 mV rms` medidos em rede de `127,8 V rms`) |
| **Pino ADC Utilizado** | **`D4` (`GPIO 4`)** na fileira do `3V3` *(ou `GPIO 35` / `GPIO 34` em `ADC1` com Wi-Fi)* |

### Histórico dos Testes de Validação (Bancada)
* **Diagnóstico inicial de montagem (`Offset_DC = 2940 mV`):** Durante o primeiro teste, verificou-se que um mau contato no pino **`GND`** do módulo faz a saída `OUT` flutuar para `~2940 mV`. Após firmar a conexão de `GND` ao lado do `3V3`, o ponto médio estabilizou exatamente em **`~1673 mV`**.
* **Teste funcional em rede monofásica ($127\text{ V}$ nominais):** Após calibração com multímetro via Serial e salvamento na NVS, o conjunto registrou **`V_RMS` entre `126,73 V` e `128,96 V`** (`V_Pico_Teorico` $\approx 181\text{ V}$), com excursão no ADC entre **`1127 mV` e `2271 mV`** (ampla margem de segurança, sem ceifamento) e leitura AC do sensor em **`~357,5 mV rms`**.

---

## 2. Por que Precisamos de Condicionamento de Sinal?

A rede elétrica residencial entrega uma tensão **alternada (senoidal)** de **$127\text{ V}_{\text{RMS}}$** (picos de **$-180\text{ V}$ a $+180\text{ V}$**) ou **$220\text{ V}_{\text{RMS}}$** (picos de **$-311\text{ V}$ a $+311\text{ V}$**).

O conversor analógico-digital (ADC) do **ESP32** possui três restrições críticas:
1. **Exige isolação galvânica** por segurança elétrica entre a rede de alta tensão e o barramento USB/ESP32.
2. **Não aceita tensões negativas** (tensões abaixo de $0\text{ V}$ danificam o pino GPIO).
3. **Opera apenas entre $0\text{ V}$ e $3{,}3\text{ V}$** (com melhor linearidade entre $0{,}15\text{ V}$ e $3{,}15\text{ V}$).

### Solução: Transformador Isolador + Amplificador com Offset em $V_{CC}/2$
O módulo **ZMPT101B** já integra em placa todo o condicionamento necessário:
- **Primário:** resistor limitador em série com o transformador de corrente/potencial `2 mA : 2 mA` (isolação galvânica).
- **Secundário:** circuito com amplificador operacional (`LM358`), divisor interno para polarização DC em **$V_{CC} \div 2$**, filtro passa-baixas básico e **trimpot azul multivoltas** para ajustar a amplitude de saída.

> **Atenção Crítica (`3,3 V` vs `5 V`):** **Alimente o ZMPT101B com `3V3` da ESP32, e NÃO com `5V`.** Quando alimentado em `5 V`, o módulo desloca o centro DC para `2,5 V`, fazendo o semiciclo positivo ultrapassar `3,3 V` e saturar ou danificar a entrada analógica do ESP32. Em `3,3 V`, o centro fica em $\approx 1,65\text{ V}$, dentro da região linear do ADC.

---

## 3. Lista de Materiais (BOM)

* **1x** Placa de desenvolvimento **ESP32 DevKit V1**
* **1x** Módulo sensor de tensão AC **ZMPT101B**
* **1x** Cabo de força / tomada de teste com pontas isoladas para conexão nos bornes verdes
* **1x** Chave de fenda pequena *(para ajuste fino do trimpot azul, caso haja ceifamento)*
* Jumpers e protoboard

---

## 4. Esquema de Ligação Elétrica

### 4.1. Lado de Alta Tensão (Rede AC)
> **Segurança:** Nunca toque nos bornes verdes (`L` e `N`), nas trilhas da parte primária do módulo ou nos fios desencapados enquanto a tomada estiver energizada.

1. Com o cabo **desconectado da tomada**, fixe os dois condutores (Fase e Neutro para $127\text{ V}$, ou Fase e Fase para $220\text{ V}$ bifásico) nos **bornes verdes** do módulo ZMPT101B.
2. Certifique-se de que não há filamentos de cobre soltos entre os dois terminais.

### 4.2. Lado de Baixa Tensão (ZMPT101B + ESP32 DevKit V1)

Todas as ligações utilizam a mesma lateral do pino `3V3` na **ESP32 DevKit V1** (30 pinos):

```text
  ESP32 DevKit V1 (Lateral 3V3)                 Módulo ZMPT101B
  ─────────────────────────────                 ───────────────
  Pino 3V3  ──────────────────────────────────► VCC
  Pino GND  (logo ao lado do 3V3) ────────────► GND
  Pino D4   (GPIO 4 — 5º pino dessa fileira) ◄── OUT

                                                [Bornes Verdes]
                                                L ◄── Fase (Rede AC)
                                                N ◄── Neutro (Rede AC)
```

> **Dica de Hardware no ESP32 (ADC1 vs ADC2):**
> * Na protoboard compacta (restrita ao lado do `3V3`, sem Wi-Fi ativo nesta etapa), o pino **`D4` (`GPIO 4` / `ADC2_CH0`)** funciona perfeitamente, conforme validado em bancada.
> * Quando ativar o **Wi-Fi** nas etapas futuras de acesso remoto, transfira o sinal `OUT` para um pino do **ADC1** (como **`GPIO 35`** ou **`GPIO 34`**), pois o **ADC2** compartilha hardware com o rádio Wi-Fi.

---

## 5. Matemática e Calibração do Software

Para calcular o valor eficaz (**True RMS**) em tempo real sem depender de valores fixos de offset DC (compensando pequenas variações de tensão do regulador `3V3` e tolerâncias internas do módulo), o firmware utiliza uma **janela deslizante exata de $6\text{ ciclos}$ de $60\text{ Hz}$** ($M = 180\text{ amostras}$ a $1800\text{ Hz}$, equivalente a $100\text{ ms}$) atualizada em $O(1)$:

$$V_{\text{offset}} = \frac{1}{M} \sum_{n=0}^{M-1} V_n$$

$$V_{\text{sensor, rms}} = \sqrt{\frac{1}{M} \sum_{n=0}^{M-1} (V_n - V_{\text{offset}})^2} = \sqrt{\left(\frac{1}{M} \sum_{n=0}^{M-1} V_n^2\right) - V_{\text{offset}}^2}$$

Em seguida, aplicamos o **fator de calibração** ($k_V$, em $\text{V/mV}$) obtido comparando o valor medido pelo sensor com um multímetro *True RMS* de referência:

$$k_V = \frac{V_{\text{multímetro (RMS)}}}{V_{\text{sensor, rms (mV)}}}$$

$$v_{\text{AC}}(t) = (V_{\text{mV}}(t) - V_{\text{offset}}) \cdot k_V, \qquad V_{\text{RMS}} = V_{\text{sensor, rms}} \cdot k_V$$

* **Fator validado em bancada (`k_V`):** **`0,35757 V/mV`** (armazenado na memória não-volátil Flash/NVS via `Preferences`).
* **Limiar de ruído (*deadband*):** Leituras abaixo de `limiarRuidoMv` ($\approx 4{,}0\text{ mV rms}$) são zeradas para eliminar ruído residual quando a entrada AC está desconectada.

---

## 6. Firmware de Referência (ESP32 / Arduino IDE)

O firmware dedicado da Etapa 1.1 encontra-se em [`etapa1_zmpt101b_calibracao.ino`](../../firmware/etapa1_zmpt101b_calibracao/etapa1_zmpt101b_calibracao.ino) e reúne em um único sketch (`115200` baud, terminador *Nova-linha*):

* **Amostragem contínua determinística a $1800\text{ Hz}$** ($30\text{ amostras/ciclo}$ de $60\text{ Hz}$, passo de $555\text{ }\mu\text{s}$) utilizando `analogReadMilliVolts()` (calibração de fábrica do ADC da ESP32).
* **Modos de visualização integrados**:
  * `M0`: **Plotter Serial** (`Ctrl+Shift+L`) — plota a senoide instantânea `v_AC` (V) e `V_RMS` (V) em **Modo Osciloscópio com Zoom (`OSC`, padrão)**: 4 ciclos sincronizados por *trigger* de subida e suavizados com interpolação *Catmull-Rom* preenchendo os 500 pontos da tela (ajustável via `CICLOS 1..4`, `HOLD <ms>` ou `STREAM` contínuo).
  * `M1`: **Plotter Serial** — plota `Sinal_mV` e `Offset_mV` para ajuste físico do trimpot.
  * `M2`: **Monitor Serial** — telemetria calma (1 leitura/s) com `V_RMS`, `V_Pico_Teorico`, `Sensor_AC`, `Offset_DC`, `Faixa [min..max mV]` e `Ganho`.
* **Calibração interativa com persistência em Flash (NVS)**: comandos `CAL <tensao>` (ou apenas `<tensao>`, ex. `127.8`), `ZERO`, `+`/`-`, `P` (pausa a tela), `STATUS` e `RESET`.

> **Próxima etapa integrada:** Para ler **tensão e corrente simultaneamente** em uma fase com plotagem dupla, consulte [ETAPA_1_3_MONOFASICO_VI.md](ETAPA_1_3_MONOFASICO_VI.md).

---

## 7. Cuidados Específicos e Evidência de Bancada

1. **Ajuste do Trimpot sem Ceifamento (*Clipping*):**
   * Use o modo `M1` no Plotter Serial ou `M2` no Monitor Serial. Se a faixa medida encostar em `<= 200 mV` ou `>= 3050 mV`, a onda está achatando nos extremos — gire o parafuso do trimpot azul para reduzir o ganho até a senoide ficar simétrica em torno de `1650 mV`.
2. **Confiabilidade do Contato de `GND`:**
   * Se `Offset_DC` marcar próximo de `2940 mV`, verifique imediatamente o jumper de `GND` entre o módulo e a ESP32.
3. **Evidência de Validação em Bancada (`127 V` nominais):**

| Parâmetro Observado | Valor Medido em Bancada | Status |
| :--- | :--- | :---: |
| **Tensão RMS (`V_RMS`)** | $\approx 127{,}8\text{ V}$ (entre $126{,}73\text{ V}$ e $128{,}96\text{ V}$) | Validado |
| **Tensão de Pico Teórica (`V_Pico_Teorico`)** | $\approx 180{,}7\text{ V}$ | Validado |
| **Sinal AC no Sensor (`Sensor_AC`)** | $\approx 357{,}5\text{ mV}_{\text{RMS}}$ | Validado |
| **Offset DC (`Offset_DC`)** | $\approx 1673\text{ mV}$ *(centralizado em $\approx V_{CC}/2$)* | Validado |
| **Excursão Instantânea (`Faixa`)** | $1127\text{ mV}$ a $2271\text{ mV}$ *(sem ceifamento)* | Validado |
| **Fator de Calibração Salvo (`Ganho`)** | `0,35757 V/mV` *(salvo na NVS)* | Validado |

![Saída calibrada no Monitor Serial — Etapa 1.1](../evidencias/etapa_1_1_saida_calibragem.png)
