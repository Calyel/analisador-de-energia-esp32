# Arquitetura e Contexto Mestre — Analisador de Qualidade de Energia Elétrica

> **Como usar este arquivo em novas conversas:**  
> Referencie este documento no início de qualquer nova conversa (`@ARQUITETURA.md`) e informe qual módulo do **Roadmap (Seção 9)** será desenvolvido. Todo código, esquema, payload JSON, tabela ou rota criado em conversas separadas **deve seguir estritamente os contratos aqui definidos**.

---

## 1. Objetivo e Contexto da Disciplina

Projeto da disciplina de **Circuitos Elétricos**: projetar, modelar, simular, construir e validar (em sistema elétrico real controlado ou simulação Hardware-in-the-Loop — HIL) um **Analisador de Qualidade de Energia Elétrica (QEE)** trifásico com interface web em tempo real e histórico de semanas.

- **Requisitos oficiais:** `DOCS/Requisitos_Proj_1.png` e `DOCS/Requisitos_Proj_2.png`
- **Referências bibliográficas:** pasta `DOCS/`
- **Prazo/escopo esperado:** MVP acadêmico robusto, visual limpo e profissional, viável para execução por aluno de graduação sem *overengineering*.

---

## 2. Matriz de Requisitos e Limitações Assumidas

| # | Requisito (Slides) | Status | Implementação / Limitação Documentada |
| :-: | :--- | :---: | :--- |
| 1 | Isolação galvânica via transformadores de medida | **Atendido** | 3× **ZMPT101B** (TP) e 3× **SCT-013-030** (TC) (+ 1× SCT-013 reserva/validação). |
| 2 | Filtragem de alta frequência e sinal condicionado | **Atendido** | Circuito condicionador analógico: offset DC, ajuste de amplitude, filtro passa-baixas anti-aliasing e proteção de entrada (0–3,3 V). |
| 3 | Validação em sistema real controlado ou HIL | **Atendido** | Bancada controlada ou HIL + simulador Python para desenvolvimento paralelo do software. |
| 4 | RMS por **fase, neutro e terra** | **Parcial** | **Fases ($V_A, V_B, V_C, I_A, I_B, I_C$):** medição direta.<br>**Neutro ($I_N$):** calculado amostra a amostra por Kirchhoff $i_N(t) = -(i_A + i_B + i_C)$.<br>**Terra ($V_{N\text{-}PE}, I_{PE}$):** **não medido** (limitação de orçamento de sensores e dos 6 canais livres de ADC1 com Wi-Fi no ESP32 clássico; campos mantidos como `null` no contrato para expansão futura). |
| 5 | Oscilações na frequência padrão da rede | **Atendido** | Medição de frequência (60 Hz nominal) a partir da forma de onda de $V_A$. |
| 6 | Potência ativa (kW), reativa (kVAR) e aparente (kVA) | **Atendido** | Calculadas por fase e total, com compensação de defasagem entre canais no firmware. |
| 7 | Monitoramento de fator de potência | **Atendido** | $FP = |P| / S$ por fase e total (caráter indutivo/capacitivo indicado pelo sinal de $Q$). |
| 8 | Distorções harmônicas de tensão e corrente | **Atendido*** | FFT na ESP32 (THD e harmônicas individuais até a 25ª ordem). *Limitação:* piso de ruído e não-linearidade do ADC interno de 12 bits limitam detecção de harmônicas muito baixas (< 1–2%). |
| 9 | Assimetrias críticas entre as fases | **Atendido** | Desequilíbrio de módulo e ângulos entre fases a partir da amostragem sincronizada das 3 fases. |
| 10 | Armazenamento por semanas para diagnósticos | **Atendido** | Persistência no PostgreSQL (Docker). A ESP32 **não** faz persistência permanente. |
| 11 | Análise de conformidade + relatórios automáticos | **Simplificado** | Sem burocracia regulatória completa: o backend compara os dados com **limites de referência configuráveis** (tensão, frequência, FP, THD, assimetria) e gera **relatório automático (PDF/CSV)** com status *Conforme / Fora da faixa*. |
| 12 | Acesso remoto aos dados e relatórios | **Atendido** | Interface web via Nginx + Docker; acesso externo via túnel (Cloudflare Tunnel / ngrok) ou VPS. |

---

## 3. Visão Geral da Arquitetura

```mermaid
flowchart LR
    subgraph Campo["Hardware / Aquisição"]
        S["Sensores<br/>3x ZMPT101B + 3x SCT-013-030"] --> C["Condicionamento<br/>Offset + Filtro Anti-Aliasing + Proteção"]
        C --> ESP["ESP32 DEVKITV2<br/>ADC1 DMA (6 ch) + DSP + RAM Buffer"]
    end

    SIM["Simulador ESP32<br/>(Python .venv)"] -. "HTTP POST JSON<br/>(dev/testes)" .-> NGX

    ESP -- "Wi-Fi: HTTP POST JSON (1 Hz)<br/>Header: X-Device-Key" --> NGX

    subgraph Docker["Docker Compose"]
        NGX["Nginx<br/>Proxy Reverso + Arquivos Estáticos"]
        API["Django + DRF (Gunicorn)<br/>API + Conformidade + Relatórios PDF/CSV"]
        DB[("PostgreSQL / TimescaleDB<br/>Histórico de Semanas")]
        NGX --> API
        API --> DB
    end

    USER["Navegador / Acesso Remoto<br/>HTML + Tailwind + Alpine.js + ECharts"] <--> NGX
```

**Regras arquiteturais fechadas:**
- **Sem Kubernetes:** apenas `docker-compose.yml` (3 serviços: `db`, `backend`, `nginx`).
- **Sem broker MQTT:** envio direto da ESP32 por `HTTP POST` (JSON) para a API Django.
- **Sem Django Channels/Redis:** tempo real no frontend via **polling HTTP (1–2 s)** no endpoint da leitura atual (simples, estável e suficiente para 1 Hz).
- **Forma de onda em memória:** se a ESP32 enviar amostras da senoide para exibição tipo osciloscópio, o backend mantém **apenas o último quadro em memória** (não grava no Postgres para não inflar o banco).

---

## 4. Hardware, Sensores e Pinagem Fixa (Contrato Físico)

### 4.1 Microcontrolador e Estratégia de Coleta (Decisão Fechada)
- **Placa:** **ESP32 clássico (`DEVKITV2` / `ESP32-WROOM-32`)**.
- **Comunicação:** **Wi-Fi contínuo** (sem cabo USB na operação final).
- **Restrição física do ESP32 clássico:**
  - `ADC2` é incompatível com Wi-Fi ativo.
  - `GPIO 37` e `38` não são expostos no módulo WROOM-32.
  - Modo DMA contínuo (`adc_continuous`) só funciona no `ADC1`.
- **Decisão adotada:** usar exclusivamente os **6 canais acessíveis do `ADC1` via DMA contínuo**, com Wi-Fi sempre conectado, e calcular a corrente de neutro por Kirchhoff:
  $$i_N(t) = -\bigl(i_A(t) + i_B(t) + i_C(t)\bigr)$$
  *(O 4º sensor SCT-013-030 fica como reserva e pode ser usado em teste isolado de bancada para validar $I_N$ calculado vs. $I_N$ medido).*

### 4.2 Mapa de Pinos Fixo (`ADC1` — ordem intercalada V/I)

A ordem de varredura intercalada $(V_A, I_A, V_B, I_B, V_C, I_C)$ minimiza a defasagem temporal entre tensão e corrente da mesma fase.

| Ordem DMA | Grandeza | Sensor | Canal ADC | GPIO (ESP32) | Observação |
| :-: | :---: | :--- | :--- | :---: | :--- |
| 0 | $V_A$ | ZMPT101B #1 | `ADC1_CH0` | `GPIO 36` (VP) | Input-only |
| 1 | $I_A$ | SCT-013-030 #1 | `ADC1_CH3` | `GPIO 39` (VN) | Input-only |
| 2 | $V_B$ | ZMPT101B #2 | `ADC1_CH6` | `GPIO 34` | Input-only |
| 3 | $I_B$ | SCT-013-030 #2 | `ADC1_CH7` | `GPIO 35` | Input-only |
| 4 | $V_C$ | ZMPT101B #3 | `ADC1_CH4` | `GPIO 32` | — |
| 5 | $I_C$ | SCT-013-030 #3 | `ADC1_CH5` | `GPIO 33` | — |

### 4.3 Condicionamento Analógico dos Sensores

**Alvo de faixa no pino do ADC:** operar na região mais linear do ADC interno do ESP32 (**~0,3 V a 2,5 V**, offset centrado em **~1,5 V a 1,65 V**, atenuação `11 dB` / `12 dB`, nunca excedendo `0 V` a `3,3 V`).

1. **ZMPT101B (módulo azul com LM358 — até 250 V AC):**
   - **Alimentar em 5 V** (em 3,3 V o LM358 satura em ~1,8 V e ceifa o semiciclo positivo).
   - O **trimpot ajusta apenas o ganho (amplitude)**; o offset DC da placa é fixo em $V_{CC}/2 \approx 2{,}5\text{ V}$.
   - **Obrigatório na saída do módulo:** divisor resistivo (~0,6×) para baixar o offset de 2,5 V para ~1,5 V + filtro passa-baixas anti-aliasing + diodos de grampeamento (proteção 0–3,3 V).
2. **SCT-013-030 (30 A RMS → 1 V RMS, burden interno):**
   - Saída é **AC puro** ($\pm 1{,}414\text{ V}$ em 30 A, sem offset).
   - **Obrigatório:** circuito de offset DC (~1,65 V com divisor resistivo + capacitor de desacoplamento `C_offset` de 10–100 µF para GND) + filtro passa-baixas anti-aliasing (`R_filtro` + `C_filtro`, ou filtro ativo) + diodos de proteção.
   - **Dica de bancada (cargas pequenas):** em 1 A o sensor gera ~33 mV RMS; passar o condutor $N_{\text{voltas}}$ (ex.: 5 ou 10 voltas) dentro da garra multiplica a sensibilidade (configurar `N_VOLTAS` no firmware).

---

## 5. Parâmetros de Aquisição e Pré-processamento (ESP32)

| Parâmetro | Valor Padrão | Justificativa |
| :--- | :--- | :--- |
| Frequência nominal da rede | `60 Hz` | Padrão Brasil |
| Taxa de amostragem por canal ($f_s$) | `7.680 Hz` (128 amostras/ciclo) | Nyquist em `3.840 Hz`; captura até a 25ª harmônica (`1.500 Hz`) |
| Taxa agregada DMA (6 canais) | `46.080 Hz` | Estável no `adc_continuous` do ESP32; atraso V–I de `21,7 µs` (~`0,47°` em 60 Hz, compensado via software) |
| Janela FFT | `1.024 amostras/canal` (8 ciclos = `133,3 ms`) | Resolução $\Delta f = 7{,}5\text{ Hz}$ → fundamental exata no bin `8`, harmônica $h$ no bin `8h`; usa apenas ~24 KB de RAM (6 × 1024 floats) |
| Filtro anti-aliasing ($f_c$) | `2,0 kHz` a `2,5 kHz` | Passa até a 25ª harmônica (1,5 kHz) e atenua ruído acima de Nyquist (3,84 kHz) |
| Divisão Dual-Core | **Core 1:** DMA + Calibração + DSP<br>**Core 0:** Wi-Fi + Buffer RAM + HTTP POST | Evita bloqueio de rede afetar a amostragem |
| Resiliência sem persistência | Buffer circular em RAM (~30 a 60 pacotes) | Tolera microquedas de Wi-Fi sem gravar em Flash/SD |
| Calibração ADC | `eFuse` nativo (`adc_cali`) + ganho/offset linear em bancada | Reduz erro de não-linearidade do ADC de 12 bits |
| Taxa de envio à API | `1 pacote / segundo` (média das janelas no intervalo) | Tempo real fluido (~2,4 milhões de linhas/mês no Postgres) |

---

## 6. Contrato de Dados (JSON e Unidades)

### 6.1 Convenção de Unidades (Estrita em Todo o Sistema)
- **Tensão RMS:** `V`
- **Corrente RMS:** `A`
- **Frequência:** `Hz`
- **Potência Ativa (`p_kw`):** `kW`
- **Potência Reativa (`q_kvar`):** `kVAR` (sinal `+` = indutivo, `-` = capacitivo)
- **Potência Aparente (`s_kva`):** `kVA`
- **Fator de Potência (`fp`):** `0.0` a `1.0` (módulo; natureza dada pelo sinal de `q_kvar`)
- **THD e Harmônicas individuais:** `%` relativo à fundamental (ex.: `4.25` = 4,25%)
- **Assimetria / Desequilíbrio:** `%`
- **Ângulos:** graus (`-180.0` a `+180.0`, referência $V_A = 0^\circ$)
- **Timestamp:** ISO 8601 UTC (`YYYY-MM-DDTHH:MM:SSZ`). Se ausente/nulo no payload da ESP32, o backend atribui o horário UTC do servidor na recepção.

### 6.2 Payload de Ingestão (`POST /api/v1/medicoes/`)

**Headers:**
```http
Content-Type: application/json
X-Device-Key: <chave-do-dispositivo>
```

**Body:**
```json
{
  "device_id": "esp32-bancada-01",
  "timestamp": "2026-12-09T15:30:00Z",
  "frequencia_hz": 60.02,
  "fases": {
    "a": {
      "v_rms": 127.4,
      "i_rms": 5.12,
      "p_kw": 0.618,
      "q_kvar": 0.205,
      "s_kva": 0.652,
      "fp": 0.948,
      "thd_v_pct": 2.4,
      "thd_i_pct": 6.8,
      "angulo_v_deg": 0.0,
      "angulo_i_deg": -18.4
    },
    "b": {
      "v_rms": 126.9,
      "i_rms": 4.95,
      "p_kw": 0.595,
      "q_kvar": 0.198,
      "s_kva": 0.628,
      "fp": 0.947,
      "thd_v_pct": 2.5,
      "thd_i_pct": 6.5,
      "angulo_v_deg": -120.2,
      "angulo_i_deg": -138.1
    },
    "c": {
      "v_rms": 127.8,
      "i_rms": 5.05,
      "p_kw": 0.612,
      "q_kvar": 0.201,
      "s_kva": 0.645,
      "fp": 0.949,
      "thd_v_pct": 2.3,
      "thd_i_pct": 7.1,
      "angulo_v_deg": 119.9,
      "angulo_i_deg": 101.7
    }
  },
  "neutro": {
    "i_rms": 0.34,
    "origem": "kirchhoff"
  },
  "terra": {
    "v_rms": null,
    "i_rms": null
  },
  "totais": {
    "p_kw": 1.825,
    "q_kvar": 0.604,
    "s_kva": 1.925,
    "fp": 0.948,
    "assimetria_v_pct": 0.45,
    "assimetria_i_pct": 1.82
  },
  "harmonicas": {
    "ordens": [2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25],
    "v_a": [0.1, 1.8, 0.0, 1.4, 0.0, 0.9, 0.0, 0.4, 0.0, 0.3, 0.0, 0.2, 0.0, 0.1, 0.0, 0.1, 0.0, 0.1, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0],
    "v_b": [],
    "v_c": [],
    "i_a": [0.2, 5.1, 0.1, 3.8, 0.1, 2.2, 0.0, 1.1, 0.0, 0.8, 0.0, 0.5, 0.0, 0.3, 0.0, 0.2, 0.0, 0.2, 0.0, 0.1, 0.0, 0.1, 0.0, 0.1],
    "i_b": [],
    "i_c": []
  },
  "forma_onda": {
    "taxa_hz": 7680,
    "v_a": [],
    "i_a": []
  }
}
```
> **Nota:** `harmonicas` e `forma_onda` são **opcionais** no JSON (ex.: podem ser enviados a cada 1 s ou a cada 5 s). O backend **persiste** todas as métricas e `harmonicas` no PostgreSQL, mas mantém `forma_onda` **apenas em cache em memória** para visualização em tempo real.

---

## 7. Backend (Django), Banco de Dados, Nginx e Frontend

### 7.1 Stack e Serviços (`docker-compose.yml`)
- **`db`:** PostgreSQL 16 (preferencialmente imagem `timescale/timescaledb:latest-pg16`, 100% compatível com Django ORM) + volume persistente.
- **`backend`:** Python 3.12 + **Django** + **Django REST Framework (DRF)** rodando via **Gunicorn** (porta interna `8000`).
- **`nginx`:** Proxy reverso (porta `80`), entrega os arquivos estáticos do frontend (`/`) e roteia `/api/` e `/admin/` para `backend:8000`.

### 7.2 Modelos de Dados (Django ORM)
1. **`Dispositivo`:** `device_id` (único), `nome`, `api_key`, `tensao_nominal_v` (padrão `127.0`), `frequencia_nominal_hz` (padrão `60.0`), `ativo`, `criado_em`.
2. **`Medicao`:** FK `dispositivo`, `timestamp` (indexado com `dispositivo`), campos numéricos (`FloatField`) para todas as grandezas das fases A/B/C, neutro (`i_n_rms`, `origem_neutro`), terra (`v_pe_rms`, `i_pe_rms` anuláveis), `frequencia_hz`, totais (`p_total_kw`, `q_total_kvar`, `s_total_kva`, `fp_total`, `assimetria_v_pct`, `assimetria_i_pct`) e `harmonicas` (`JSONField`, opcional).
3. **`LimiteReferencia`:** configuração editável por dispositivo para diagnóstico simplificado (valores iniciais sugeridos: `v_tol_pct=10.0`, `freq_tol_hz=0.5`, `fp_min=0.92`, `thd_v_max_pct=8.0`, `thd_i_max_pct=15.0`, `assimetria_v_max_pct=3.0`).
4. **`Relatorio`:** FK `dispositivo`, `inicio`, `fim`, `formato` (`pdf`/`csv`), `conforme` (bool), `resumo_json`, `arquivo`, `criado_em`.

### 7.3 Endpoints da API (`/api/v1/`)
| Método | Rota | Função |
| :---: | :--- | :--- |
| `POST` | `/api/v1/medicoes/` | Recebe pacote da ESP32 (ou simulador), valida via `X-Device-Key` e grava no banco. |
| `GET` | `/api/v1/medicoes/atual/?device_id=...` | Retorna última leitura + último frame `forma_onda` em memória (polling 1–2 s). |
| `GET` | `/api/v1/medicoes/historico/?device_id=...&inicio=...&fim=...&bucket=raw\|1m\|10m\|1h` | Retorna séries agregadas para gráficos de horas, dias ou semanas. |
| `GET` | `/api/v1/conformidade/?device_id=...&inicio=...&fim=...` | Compara estatísticas do período com `LimiteReferencia` e lista violações/eventos. |
| `GET/PUT` | `/api/v1/limites/?device_id=...` | Consulta ou atualiza os limites de referência. |
| `POST` | `/api/v1/relatorios/gerar/` | Gera relatório automático (`pdf` ou `csv`) para um período e dispositivo. |
| `GET` | `/api/v1/relatorios/` e `/api/v1/relatorios/{id}/download/` | Lista e baixa relatórios gerados. |

### 7.4 Frontend (Leve, Moderno e em Tempo Real)
- **Tecnologias:** HTML5 + **Tailwind CSS** + **Alpine.js** (ou JS modular leve) + **Apache ECharts**.
- **Visões principais do Dashboard:**
  1. **Tempo Real (1–2 s):** cards de RMS ($V_A, V_B, V_C, I_A, I_B, I_C, I_N$), frequência, potências ($P, Q, S$), medidor (gauge) de FP, indicadores de assimetria e gráfico da forma de onda (quando disponível).
  2. **Harmônicos:** gráfico de barras do espectro harmônico (2ª a 25ª ordem) com linha de referência de THD por fase (tensão e corrente).
  3. **Histórico (Semanas):** seletor de período (1 h, 24 h, 7 dias, 30 dias / personalizado) com gráficos interativos com zoom.
  4. **Conformidade e Relatórios:** painel de faixas editáveis, resumo *Conforme / Fora da faixa* e geração/download de relatórios PDF e CSV.

---

## 8. Estrutura de Diretórios e Boas Práticas de Ambiente

```text
analizador/
├── ARQUITETURA.md          # Este arquivo (contexto mestre)
├── DOCS/                   # Requisitos oficiais e referências
├── hardware/               # Esquemáticos, cálculos e simulações do condicionamento
├── firmware/               # Projeto ESP32 (PlatformIO ou ESP-IDF)
├── backend/                # Projeto Django + DRF + geração de relatórios
├── frontend/               # Dashboard estático (HTML/Tailwind/Alpine/ECharts)
├── simulador/              # Simulador de ESP32 em Python (dados sintéticos realistas)
├── nginx/                  # Configuração do proxy reverso (nginx.conf)
└── docker-compose.yml      # Orquestração dos containers (db, backend, nginx)
```

**Isolamento de ambientes (obrigatório):**
- **Python local (`backend/` em dev e `simulador/`):** sempre criar e usar **`.venv`** local (ignorado no `.gitignore`) com dependências fixadas em `requirements.txt`.
- **Containers Docker:** usam o mesmo `requirements.txt` (sem `.venv` dentro do container).
- **Firmware (`firmware/`):** ambiente isolado via **PlatformIO** (`platformio.ini`) ou **ESP-IDF** com versões de bibliotecas fixadas.
- **Segredos/configurações:** usar `.env` (com `.env.example` versionado) para senhas do Postgres, `DJANGO_SECRET_KEY`, `ALLOWED_HOSTS` e `DEVICE_API_KEY`.

---

## 9. Roadmap Modular (Divisão Sugerida por Conversas)

Cada item abaixo pode ser desenvolvido em uma **conversa dedicada**, sempre iniciando com `@ARQUITETURA.md`:

1. **Conversa 1 — Circuito Condicionador & Simulação (`hardware/`):**
   - Dimensionar divisor de saída do ZMPT101B (5 V → offset ~1,5 V), circuito de offset do SCT-013-030 (1,65 V + `C_offset`), filtro passa-baixas anti-aliasing ($f_c \approx 2{,}0\text{–}2{,}5\text{ kHz}$), proteção por diodos e roteiro de simulação (LTspice/Python) para o relatório de Circuitos Elétricos.
2. **Conversa 2 — Infraestrutura Docker + Backend Django (`backend/`, `nginx/`, `docker-compose.yml`):**
   - Criar projeto Django + DRF, modelos, migrations, endpoints de ingestão/atual/histórico, configuração do Nginx, `.venv` de dev e `docker-compose.yml`.
3. **Conversa 3 — Simulador de ESP32 (`simulador/`):**
   - Script Python em `.venv` que simula sinal trifásico 60 Hz com cenários configuráveis (carga normal, harmônicos, afundamento de tensão, desequilíbrio de fase, oscilação de frequência) enviando para `POST /api/v1/medicoes/` a 1 Hz.
4. **Conversa 4 — Conformidade Simplificada & Relatórios Automáticos (`backend/`):**
   - Implementar endpoints de limites, diagnóstico de período e geração automática de relatórios em PDF (ex.: WeasyPrint/ReportLab) e CSV.
5. **Conversa 5 — Frontend Dashboard (`frontend/`):**
   - Construir a interface web leve (HTML + Tailwind + Alpine.js + ECharts) consumindo a API em tempo real e histórico, com tela de harmônicos, assimetrias e relatórios.
6. **Conversa 6 — Firmware ESP32 (`firmware/`):**
   - Implementar aquisição por DMA no `ADC1` (6 pinos da Seção 4.2), calibração `eFuse` + fator de bancada, DSP no Core 1 (RMS, Kirchhoff $I_N$, P/Q/S/FP, frequência, assimetria, FFT, compensação de fase de 21,7 µs) e envio Wi-Fi + buffer RAM no Core 0.
7. **Conversa 7 — Calibração, Validação (Bancada/HIL) & Acesso Remoto:**
   - Procedimento de calibração com multímetro/osciloscópio, teste comparativo de $I_N$ com o 4º SCT-013, configuração de túnel de acesso remoto (Cloudflare Tunnel/ngrok) e validação ponta a ponta.
