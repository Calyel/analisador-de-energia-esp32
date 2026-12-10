# Frontend Dashboard — Analisador QEE

Interface web estática, limpa e focada nos requisitos do **Analisador de Qualidade de Energia Elétrica (QEE)**, conforme [`ARQUITETURA.md`](../ARQUITETURA.md) (**HTML5 + Tailwind CSS + Alpine.js + Apache ECharts**, sem etapa de build, entregue pelo Nginx).

## Estrutura

```text
frontend/
├── index.html          # SPA estática com as 4 visões essenciais
├── css/
│   └── styles.css      # Temas Dark/Light, números tabulares e cards
└── js/
    ├── api.js          # Cliente REST (/api/health/ e /api/v1/...)
    ├── formatters.js   # Formatação pt-BR, datas UTC <-> local e regras elétricas
    ├── charts.js       # Gráficos ECharts (Gauge FP, Forma de Onda, Fasores, Harmônicos, Histórico)
    └── app.js          # Controlador Alpine.js (polling 1,5 s, filtros, limites e relatórios)
```

> Os arquivos ficam em `css/` e `js/` (fora de `static/`) para não colidir com `/static/` reservado pelo Nginx ao Django.

## Visões (Cobertura Direta dos Requisitos)

1. **Tempo Real (`#realtime`):**
   - Frequência da rede, potências totais (`P`, `Q` com caráter *Indutivo / Capacitivo / Resistivo*, `S`), gauge de Fator de Potência e Assimetria entre fases.
   - Cards por fase (`A`, `B`, `C`) com `V RMS`, `I RMS`, faixa nominal, `P`, `Q`, `S`, `FP`, `THD V` e `THD I`.
   - Cards dedicados de **Neutro (`I_N`)** e **Terra (`PE`)**.
   - **Forma de Onda** (`Va`/`Ia` instantâneas, com pausa/congelamento) e **Diagrama Fasorial Trifásico**.
2. **Harmônicos (`#harmonics`):**
   - Resumo de THD de tensão e corrente por fase contra os limites configurados.
   - Gráfico de barras do **Espectro Harmônico (2ª a 25ª ordem)** com alternância *Tensão / Corrente*, seleção de fases (`A`, `B`, `C`) e linha de limite THD.
3. **Histórico (`#history`):**
   - Seletor de período (`1 h`, `24 h`, `7 dias`, `30 dias` ou *Personalizado*, com agregação automática).
   - 4 gráficos ECharts com zoom interativo: *Tensões RMS*, *Correntes RMS + Neutro*, *Potências + FP* e *Frequência / THD / Assimetria*.
4. **Conformidade & Relatórios (`#compliance`):**
   - Veredito do período (*Conforme / Fora da faixa*), tabela dos 12 indicadores avaliados, eventos fora da faixa e painel de **Limites de Referência** editáveis.
   - Geração, listagem, download e exclusão de relatórios **PDF** e **CSV**.

## Execução

Na raiz do repositório (`analizador/`):

```bash
docker compose up -d --build
```

Acesse `http://localhost` (ou `http://localhost:${NGINX_PORT}`).
