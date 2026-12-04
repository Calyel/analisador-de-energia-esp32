# Analisador de Qualidade de Energia Elétrica (ESP32)

Projeto de engenharia para **projetar, modelar, simular e testar um analisador de qualidade de energia elétrica** baseado na **ESP32 DevKit V1**, desenvolvido de forma incremental seguindo o **método cartesiano** (divisão do sistema em módulos e sub-etapas independentes e validáveis em bancada).

---

## Estrutura de Pastas

```text
Projeto_circuitos/
├── .gitignore
├── README.md
├── Docs/
│   ├── CONTEXTO_E_PLANO.md                  # Requisitos, arquitetura, plano cartesiano e diário de bordo
│   ├── etapas/
│   │   ├── ETAPA_1_1_ZMPT101B.md            # Guia completo do sensor de tensão (ZMPT101B)
│   │   ├── ETAPA_1_2_SCT013_030.md          # Guia completo do sensor de corrente (SCT-013-030)
│   │   └── ETAPA_1_3_MONOFASICO_VI.md       # Guia da etapa integrada: tensão + corrente (1 fase)
│   └── evidencias/
│       ├── etapa_1_1_saida_calibragem.png    # Evidência da calibração em bancada do ZMPT101B
│       ├── etapa_1_2_diagnostico_sct013.png  # Evidência do 1º ensaio e diagnóstico do SCT-013-030
│       ├── etapa_1_3_plot_duplo_vi_auto.png  # Plot simultâneo V + I (OSC + AUTO)
│       ├── etapa_1_3_telemetria_vi_osc.png   # Pontos V e I_Esc gerados pelo modo OSC
│       └── etapa_1_3_monitor_calmo_m4.png    # Monitor calmo M4 (V_RMS, I_RMS, S e Offsets)
├── firmware/
│   ├── etapa1_zmpt101b_calibracao/
│   │   └── etapa1_zmpt101b_calibracao.ino   # Firmware Etapa 1.1 (somente tensão ZMPT101B)
│   ├── etapa1_2_sct013_calibracao/
│   │   └── etapa1_2_sct013_calibracao.ino   # Firmware Etapa 1.2 (somente corrente SCT-013-030)
│   └── etapa1_3_monofasico_vi/
│       └── etapa1_3_monofasico_vi.ino       # Firmware Etapa 1.3 (calibração V+I e plot duplo)
├── hardware/
│   └── README.md                            # Circuitos de condicionamento, polarização e filtros
└── software/
    └── README.md                            # Dashboard remoto, conformidade PRODIST e relatórios
```

---

## Hardware Base

- **ESP32 DevKit V1** (ADC 12 bits, processamento DSP e Wi-Fi)
- **ZMPT101B** (Sensor de Tensão AC `2 mA : 2 mA` com isolação galvânica)
- **SCT-013-030** (Sensor de Corrente AC `30 A / 1 V` não-invasivo com isolação galvânica)

---

## Progresso por Etapas (Método Cartesiano)

| Módulo | Etapa | Descrição | Documentação / Firmware | Status |
| :--- | :---: | :--- | :--- | :---: |
| **1 — Coleta e Condicionamento** | **1.1** | Sensor de Tensão (`ZMPT101B`): condicionamento `3V3`, calibração NVS e validação | [`ETAPA_1_1_ZMPT101B.md`](Docs/etapas/ETAPA_1_1_ZMPT101B.md) | Concluída |
| **1 — Coleta e Condicionamento** | **1.2** | Sensor de Corrente (`SCT-013-030`): polarização `1,65 V`, firmware dedicado e calibração NVS | [`ETAPA_1_2_SCT013_030.md`](Docs/etapas/ETAPA_1_2_SCT013_030.md) | Validada na Etapa 1.3 |
| **1 — Coleta e Condicionamento** | **1.3** | Aquisição simultânea Tensão + Corrente (Monofásico): calibração NVS e plot duplo | [`ETAPA_1_3_MONOFASICO_VI.md`](Docs/etapas/ETAPA_1_3_MONOFASICO_VI.md) | Concluída e validada em bancada |
| **1 — Coleta e Condicionamento** | **1.4** | Expansão Multicanal (Fase, Neutro, Terra) e filtro anti-aliasing | — | Pendente |
| **2 — DSP (Domínio do Tempo)** | **2.1–2.3** | True RMS, Frequência ($60\text{ Hz}$), Potências ($P, Q, S$) e Fator de Potência ($FP$) | — | Pendente |
| **3 — Frequência e Assimetria** | **3.1–3.2** | FFT, Distorção Harmônica Total (THD) e Assimetria entre fases | — | Pendente |
| **4 — Armazenamento** | **4.1** | Persistência histórica de dados por semanas | — | Pendente |
| **5 — Conformidade e Remoto** | **5.1–5.2** | Análise PRODIST Módulo 8, relatórios automáticos e acesso remoto | — | Pendente |
| **6 — Validação** | **6.1–6.2** | Simulação do condicionamento e validação em ambiente controlado / HIL | — | Pendente |

---

## Documentação Completa

Consulte o plano detalhado e o diário de bordo em [`Docs/CONTEXTO_E_PLANO.md`](Docs/CONTEXTO_E_PLANO.md).
