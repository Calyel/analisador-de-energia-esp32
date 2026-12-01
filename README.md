# Analisador de Qualidade de Energia Elétrica (ESP32)

Projeto de engenharia para **projetar, modelar, simular e testar um analisador de qualidade de energia elétrica** baseado na **ESP32 DevKit V1**, desenvolvido de forma incremental seguindo o **método cartesiano** (divisão do sistema em módulos e sub-etapas independentes e validáveis em bancada).

---

## Estrutura de Pastas

```text
Projeto_circuitos/
├── Docs/
│   ├── CONTEXTO_E_PLANO.md               # Requisitos, arquitetura, plano cartesiano e diário de bordo
│   ├── etapas/
│   │   └── ETAPA_1_1_ZMPT101B.md         # Guia de ligação, calibração e validação da Etapa 1.1
│   └── evidencias/
│       └── etapa_1_1_saida_calibragem.png # Evidência da calibração em bancada do ZMPT101B
├── firmware/
│   └── etapa1_zmpt101b_calibracao/
│       └── etapa1_zmpt101b_calibracao.ino # Sketch Arduino IDE (ESP32 DevKit V1 + ZMPT101B)
├── hardware/
│   └── README.md                         # Esquemáticos, condicionamento de sinal e filtros anti-aliasing
└── software/
    └── README.md                         # Dashboard remoto, conformidade PRODIST e relatórios
```

---

## Hardware Base

- **ESP32 DevKit V1** (ADC 12 bits, processamento DSP e Wi-Fi)
- **ZMPT101B** (Sensor de Tensão AC com isolação galvânica)
- **SCT-013** (Sensor de Corrente AC não-invasivo com isolação galvânica)

---

## Progresso por Etapas (Método Cartesiano)

| Módulo | Etapa | Descrição | Status |
| :--- | :---: | :--- | :---: |
| **1 — Coleta e Condicionamento** | **1.1** | Sensor de Tensão (`ZMPT101B`): leitura em tempo real, calibração NVS e validação em bancada | Concluída |
| **1 — Coleta e Condicionamento** | **1.2** | Sensor de Corrente (`SCT-013`): polarização DC ($1.65\text{ V}$), filtro RC e calibração | Pendente |
| **1 — Coleta e Condicionamento** | **1.3** | Aquisição simultânea Tensão + Corrente (Monofásico) | Pendente |
| **1 — Coleta e Condicionamento** | **1.4** | Expansão Multicanal (Fase, Neutro, Terra) e filtro anti-aliasing | Pendente |
| **2 — DSP (Domínio do Tempo)** | **2.1–2.3** | True RMS, Frequência ($60\text{ Hz}$), Potências ($P, Q, S$) e Fator de Potência ($FP$) | Pendente |
| **3 — Frequência e Assimetria** | **3.1–3.2** | FFT, Distorção Harmônica Total (THD) e Assimetria entre fases | Pendente |
| **4 — Armazenamento** | **4.1** | Persistência histórica de dados por semanas | Pendente |
| **5 — Conformidade e Remoto** | **5.1–5.2** | Análise PRODIST Módulo 8, relatórios automáticos e acesso remoto | Pendente |
| **6 — Validação** | **6.1–6.2** | Simulação do condicionamento e validação em ambiente controlado / HIL | Pendente |

---

## Documentação Completa

Consulte o plano detalhado e o diário de bordo em [`Docs/CONTEXTO_E_PLANO.md`](Docs/CONTEXTO_E_PLANO.md).
