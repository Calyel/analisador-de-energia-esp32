# Analisador de Qualidade de Energia Elétrica (ESP32)

Projeto de engenharia para **projetar, modelar, simular e testar um analisador de qualidade de energia elétrica** baseado na **ESP32 DevKit V1**, desenvolvido de forma incremental seguindo o **método cartesiano** (divisão do sistema em módulos e sub-etapas independentes e validáveis em bancada), integrado a um sistema web completo (**Django + PostgreSQL/TimescaleDB + Nginx + Dashboard**) em Docker.

---

## Estrutura de Pastas

```text
analisador-de-energia-esp32/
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
│       ├── etapa_1_3_monitor_calmo_m4.png    # Monitor calmo M4 (V_RMS, I_RMS, S e Offsets)
│       └── esp32_devkit_v1_bancada.jpeg      # Foto da ESP32 DevKit V1 na protoboard de bancada
├── firmware/
│   ├── README.md                            # Guia do firmware trifásico integrado (DSP/FFT + Wi-Fi/HTTP)
│   ├── etapa1_zmpt101b_calibracao/
│   │   └── etapa1_zmpt101b_calibracao.ino   # Firmware Etapa 1.1 (somente tensão ZMPT101B)
│   ├── etapa1_2_sct013_calibracao/
│   │   └── etapa1_2_sct013_calibracao.ino   # Firmware Etapa 1.2 (somente corrente SCT-013-030)
│   ├── etapa1_3_monofasico_vi/
│   │   └── etapa1_3_monofasico_vi.ino       # Firmware Etapa 1.3 (calibração V+I e plot duplo)
│   └── analisador_qee/
│       ├── analisador_qee.ino               # Firmware completo (ADC1 DMA / simulado + DSP/FFT + Wi-Fi/HTTP)
│       └── config.example.h                 # Modelo de configuração (copie para config.h)
├── hardware/
│   └── README.md                            # Circuitos de condicionamento, polarização e filtros
└── software/
    ├── README.md                            # Guia passo a passo para subir o sistema com Docker + ESP32
    ├── ARQUITETURA.md                       # Contratos técnicos completos (pinagem, DSP e API REST)
    ├── .env.example                         # Modelo de variáveis de ambiente
    ├── docker-compose.yml                   # Orquestração (PostgreSQL/TimescaleDB, Django, Nginx)
    ├── backend/                             # API REST Django/DRF, histórico, conformidade e PDF/CSV
    ├── frontend/                            # Dashboard web estático (HTML + Tailwind + Alpine.js + ECharts)
    └── nginx/                               # Proxy reverso Nginx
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
| **1 — Coleta e Condicionamento** | **1.4** | Expansão Trifásica de **6 Canais no `ADC1`** (`3V + 3I`, sem sensor físico no Neutro) e filtro anti-aliasing | [`firmware/analisador_qee/`](firmware/README.md) | Firmware multicanal `ADC1 DMA` implementado |
| **2 — DSP (Domínio do Tempo)** | **2.1–2.3** | True RMS, Frequência ($60\text{ Hz}$), Potências ($P, Q, S$) e Fator de Potência ($FP$) | [`firmware/analisador_qee/`](firmware/README.md) | Implementado no firmware integrado |
| **3 — Frequência e Assimetria** | **3.1–3.2** | FFT, Distorção Harmônica Total (THD) e Assimetria entre fases | [`firmware/analisador_qee/`](firmware/README.md) | Implementado (FFT 2ª–25ª ordem + Fortescue) |
| **4 — Armazenamento** | **4.1** | Persistência histórica de dados por semanas | [`software/backend/`](software/backend/README.md) | Implementado (PostgreSQL / TimescaleDB) |
| **5 — Conformidade e Remoto** | **5.1–5.2** | Análise de conformidade, relatórios automáticos (PDF/CSV) e acesso remoto | [`software/`](software/README.md) | Implementado (Django + Dashboard + Nginx) |
| **6 — Validação** | **6.1–6.2** | Simulação do condicionamento e validação em ambiente controlado / HIL | [`software/README.md`](software/README.md) | Modo simulado integrado; validação HIL pendente |

---

## Como Rodar o Sistema Web e Firmware Integrado

- **Stack Docker (Backend + Banco + Dashboard):** siga o passo a passo completo em [`software/README.md`](software/README.md).
- **Firmware integrado ESP32 (`analisador_qee`):** consulte [`firmware/README.md`](firmware/README.md) (suporta modo simulado para testes sem sensores e modo `ADC1 DMA` para sensores reais).
- **Contratos técnicos e arquitetura:** veja [`software/ARQUITETURA.md`](software/ARQUITETURA.md).
- **Plano cartesiano e diário de bordo de bancada:** consulte [`Docs/CONTEXTO_E_PLANO.md`](Docs/CONTEXTO_E_PLANO.md).
