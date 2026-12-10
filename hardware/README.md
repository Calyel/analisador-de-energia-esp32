# Hardware e Condicionamento de Sinais

Pasta reservada para os esquemáticos, dimensionamentos e simulações do estágio analógico do analisador de energia:

## Circuitos Documentados (Etapas 1.1 – 1.3)
- **Canal de Tensão (`ZMPT101B`)**: Isolação galvânica `2 mA : 2 mA`, alimentação em **`3,3 V`** (`3V3` da ESP32) para centralizar o offset DC em $\approx 1{,}65\text{ V}$ e evitar saturação do ADC. Detalhes em [`Docs/etapas/ETAPA_1_1_ZMPT101B.md`](../Docs/etapas/ETAPA_1_1_ZMPT101B.md).
- **Canal de Corrente (`SCT-013-030`)**: Transformador de corrente `30 A / 1 V` com *burden* interno de $62\text{ }\Omega$, polarizado em $1{,}65\text{ V}$ por divisor resistivo **`10 kΩ + 10 kΩ`** e capacitor de desacoplamento **`10 µF`**. Detalhes em [`Docs/etapas/ETAPA_1_2_SCT013_030.md`](../Docs/etapas/ETAPA_1_2_SCT013_030.md).
- **Integração Monofásica (Fase Única)**: Pinagem compartilhada na lateral `3V3` (`D4` e `D15`) para bancada compacta e mapeamento alternativo em `ADC1` (`GPIO 35` e `GPIO 34`) para etapas futuras com Wi-Fi. Detalhes em [`Docs/etapas/ETAPA_1_3_MONOFASICO_VI.md`](../Docs/etapas/ETAPA_1_3_MONOFASICO_VI.md).

## Próximas Etapas de Hardware (1.4 / Módulo 6)
- Projeto e simulação dos **filtros anti-aliasing** (passa-baixas RC $f_c \approx 2{,}0\text{–}2{,}5\text{ kHz}$) para atenuação acima da frequência de Nyquist ($3{,}84\text{ kHz}$).
- Expansão trifásica para **6 canais simultâneos no `ADC1`** em ordem DMA intercalada (`GPIO 36: V_A`, `GPIO 39: I_A`, `GPIO 34: V_B`, `GPIO 35: I_B`, `GPIO 32: V_C`, `GPIO 33: I_C` — sem sensor físico no Neutro; $i_N$ calculado por Kirchhoff via software).
- Arquivos de esquemático / simulação (LTspice / KiCad).
