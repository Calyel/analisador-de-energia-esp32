# Hardware e Condicionamento de Sinais

Pasta reservada para os esquemáticos, dimensionamentos e simulações do estágio analógico do analisador de energia:

## Circuitos Documentados (Etapas 1.1 – 1.3)
- **Canal de Tensão (`ZMPT101B`)**: Isolação galvânica `2 mA : 2 mA`, alimentação em **`3,3 V`** (`3V3` da ESP32) para centralizar o offset DC em $\approx 1{,}65\text{ V}$ e evitar saturação do ADC. Detalhes em [`Docs/etapas/ETAPA_1_1_ZMPT101B.md`](../Docs/etapas/ETAPA_1_1_ZMPT101B.md).
- **Canal de Corrente (`SCT-013-030`)**: Transformador de corrente `30 A / 1 V` com *burden* interno de $62\text{ }\Omega$, polarizado em $1{,}65\text{ V}$ por divisor resistivo **`10 kΩ + 10 kΩ`** e capacitor de desacoplamento **`10 µF`**. Detalhes em [`Docs/etapas/ETAPA_1_2_SCT013_030.md`](../Docs/etapas/ETAPA_1_2_SCT013_030.md).
- **Integração Monofásica (Fase Única)**: Pinagem compartilhada na lateral `3V3` (`D4` e `D15`) para bancada compacta e mapeamento alternativo em `ADC1` (`GPIO 35` e `GPIO 34`) para etapas futuras com Wi-Fi. Detalhes em [`Docs/etapas/ETAPA_1_3_MONOFASICO_VI.md`](../Docs/etapas/ETAPA_1_3_MONOFASICO_VI.md).

## Próximas Etapas de Hardware (1.4 / Módulo 6)
- Projeto e simulação dos **filtros anti-aliasing** (passa-baixas RC ativo/passivo) para atenuação de componentes acima da frequência de Nyquist.
- Expansão multicanal para medição simultânea por **fase, neutro e terra**.
- Arquivos de esquemático / simulação (LTspice / KiCad).
