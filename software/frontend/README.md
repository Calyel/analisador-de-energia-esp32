# Frontend Dashboard — Analisador QEE

Interface web estática de monitoramento do **Analisador de Qualidade de Energia Elétrica (QEE)**, conforme [`ARQUITETURA.md`](../ARQUITETURA.md) (**HTML5 + Tailwind CSS + Alpine.js + Apache ECharts**, sem etapa de build, entregue pelo Nginx).

O dashboard opera como um **mostrador neutro de leitura** nas abas de monitoramento (*Tempo Real*, *Harmônicos* e *Histórico* — pronto para ser ligado em qualquer rede 127 V, 220 V, monofásica ou trifásica sem alarmes visuais indevidos) e concentra a avaliação de limites e relatórios na aba *Conformidade & Relatórios*.

## Estrutura

```text
software/frontend/
├── index.html          # SPA estática com as 4 visões do sistema
├── css/
│   └── styles.css      # Temas Dark/Light, números tabulares e cards
└── js/
    ├── api.js          # Cliente REST (/api/health/ e /api/v1/...)
    ├── formatters.js   # Formatação pt-BR, datas UTC <-> local e detecção de carga
    ├── charts.js       # Gráficos ECharts (Medidor FP, Forma de Onda, Fasores, Harmônicos, Histórico)
    └── app.js          # Controlador Alpine.js (polling 1,5 s, filtros, limites e relatórios)
```

> Os arquivos ficam em `css/` e `js/` (fora de `static/`) para não colidir com `/static/` reservado pelo Nginx ao Django.

## Visões

1. **Tempo Real (`#realtime`):**
   - Leitura neutra de Frequência, Potências totais (`P`, `Q`, `S`), medidor progressivo de Fator de Potência (em repouso quando sem carga) e Assimetria de tensão/corrente.
   - Cards por fase (`A`, `B`, `C`) com `V RMS`, `I RMS`, `P`, `Q`, `S`, `FP`, `THD Tensão` e `THD Corrente`, além dos cards de **Neutro (`I_N`)** e **Terra (`PE`)**.
   - **Forma de Onda** (`Va`/`Ia` instantâneas, com *Congelar*) e **Diagrama Fasorial Trifásico** auto-escalado.
2. **Harmônicos (`#harmonics`):**
   - Valores de THD de tensão e corrente por fase e gráfico de barras do **Espectro Harmônico (2ª a 25ª ordem)** com alternância *Tensão / Corrente* e seleção de fases (`A`, `B`, `C`).
3. **Histórico (`#history`):**
   - Seletor de período (`1 h`, `24 h`, `7 dias`, `30 dias` ou *Personalizado*, com agregação automática) e 4 gráficos ECharts auto-escalados com zoom: *Tensões RMS*, *Correntes RMS + Neutro*, *Potências + FP* e *Frequência / THD / Assimetria*.
4. **Conformidade & Relatórios (`#compliance`):**
   - Veredito do período (*Conforme / Fora da faixa*), tabela dos 12 indicadores avaliados, eventos fora da faixa, **Limites de Referência** editáveis e geração/download de relatórios **PDF** e **CSV**.

## Execução

Dentro de `software/`:

```bash
docker compose up -d --build
```

Acesse `http://localhost` (ou `http://localhost:${NGINX_PORT}`).
