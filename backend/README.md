# Backend Django + Infraestrutura Docker — Analisador QEE

Implementação do backend **Django + Django REST Framework**, persistência **PostgreSQL / TimescaleDB** e proxy reverso **Nginx**, seguindo estritamente o contrato de dados e endpoints de [`ARQUITETURA.md`](../ARQUITETURA.md).

## Estrutura Organizada

```text
analizador/
├── .env.example                 # Template versionado de variáveis de ambiente
├── docker-compose.yml           # Orquestração: db (TimescaleDB PG16), backend (Gunicorn), nginx
├── nginx/nginx.conf             # Proxy reverso (/, /api/, /admin/, /static/)
├── frontend/index.html          # Placeholder estático até a entrega do dashboard
└── backend/
    ├── Dockerfile               # Imagem Python 3.12-slim com requirements.txt
    ├── entrypoint.sh            # Espera Postgres -> migrate -> seed_dispositivo -> collectstatic -> Gunicorn
    ├── requirements.txt         # Dependências Python fixadas (usadas no .venv e no Docker)
    ├── manage.py
    ├── config/                  # Configurações Django (settings, urls, wsgi, asgi)
    └── qee/
        ├── models.py            # Dispositivo, Medicao, LimiteReferencia, Relatorio
        ├── authentication.py    # Validação segura via cabeçalho X-Device-Key
        ├── cache_forma_onda.py  # Cache em memória para forma_onda (não grava no Postgres)
        ├── services/            # historico.py, conformidade.py, relatorios.py, dispositivos.py
        ├── serializers/         # Validação estrita Seção 6.2 e respostas da API
        ├── views/               # Endpoints REST /api/v1/ e /api/health/
        ├── management/commands/ # seed_dispositivo.py
        └── tests/               # Suíte automatizada cobrindo toda a API
```

## Como Subir com Docker Compose (Recomendado)

1. Na raiz do projeto (`analizador/`), revise o arquivo `.env` (copiado de `.env.example`):
   ```bash
   cp .env.example .env
   ```
2. Suba os 3 serviços (`db`, `backend`, `nginx`):
   ```bash
   docker compose up -d --build
   ```
3. Verifique a saúde da API:
   ```bash
   curl http://localhost/api/health/
   ```
4. *(Opcional)* Crie um superusuário para acessar o Django Admin em `http://localhost/admin/`:
   ```bash
   docker compose exec backend python manage.py createsuperuser
   ```

> No startup do container `backend`, o comando `seed_dispositivo` cria automaticamente o dispositivo padrão definido em `.env` (`DEFAULT_DEVICE_ID=esp32-bancada-01` e `DEVICE_API_KEY`) já compatível com `firmware/analisador_qee/config.h`.

## Desenvolvimento Local com `.venv`

Sem precisar do Docker para rodar testes ou desenvolver localmente (usando SQLite temporário):

```bash
cd backend
source .venv/bin/activate

# Rodar toda a suíte de testes
DJANGO_USE_SQLITE=1 python manage.py test qee

# Subir servidor local de desenvolvimento
DJANGO_USE_SQLITE=1 python manage.py migrate
DJANGO_USE_SQLITE=1 python manage.py seed_dispositivo
DJANGO_USE_SQLITE=1 python manage.py runserver 0.0.0.0:8000
```

## Endpoints da API (`/api/v1/`)

| Método | Rota | Descrição |
| :---: | :--- | :--- |
| `GET` | `/api/health/` | Status da aplicação e conectividade com o banco de dados. |
| `GET` | `/api/v1/dispositivos/` | Lista dispositivos cadastrados (sem expor `api_key`). |
| `POST` | `/api/v1/medicoes/` | Ingestão 1 Hz da ESP32/simulador (exige header `X-Device-Key`). Persiste métricas e `harmonicas` no Postgres; mantém `forma_onda` apenas em memória. |
| `GET` | `/api/v1/medicoes/atual/?device_id=...` | Retorna última leitura + último frame `forma_onda` em memória (polling 1–2 s). |
| `GET` | `/api/v1/medicoes/historico/?device_id=...&inicio=...&fim=...&bucket=raw\|1m\|10m\|1h\|auto` | Séries históricas agregadas no banco (`date_bin` no PostgreSQL). |
| `GET` | `/api/v1/conformidade/?device_id=...&inicio=...&fim=...` | Diagnóstico do período contra `LimiteReferencia`, estatísticas e eventos agrupados. |
| `GET / PUT / PATCH` | `/api/v1/limites/?device_id=...` | Consulta e atualiza os limites de referência do dispositivo. |
| `POST` | `/api/v1/relatorios/gerar/` | Gera relatório automático (`pdf` ou `csv`) para um período. |
| `GET` | `/api/v1/relatorios/?device_id=...` | Lista relatórios gerados com `download_url`. |
| `GET / DELETE` | `/api/v1/relatorios/{id}/` | Detalhes ou exclusão de um relatório. |
| `GET` | `/api/v1/relatorios/{id}/download/` | Download direto do arquivo PDF ou CSV. |

## Exemplo Rápido de Ingestão (`curl`)

```bash
curl -X POST http://localhost/api/v1/medicoes/ \
  -H "Content-Type: application/json" \
  -H "X-Device-Key: troque-pela-chave-do-dispositivo" \
  -d '{
    "device_id": "esp32-bancada-01",
    "timestamp": null,
    "frequencia_hz": 60.02,
    "fases": {
      "a": {"v_rms":127.4,"i_rms":5.12,"p_kw":0.618,"q_kvar":0.205,"s_kva":0.652,"fp":0.948,"thd_v_pct":2.4,"thd_i_pct":6.8,"angulo_v_deg":0.0,"angulo_i_deg":-18.4},
      "b": {"v_rms":126.9,"i_rms":4.95,"p_kw":0.595,"q_kvar":0.198,"s_kva":0.628,"fp":0.947,"thd_v_pct":2.5,"thd_i_pct":6.5,"angulo_v_deg":-120.2,"angulo_i_deg":-138.1},
      "c": {"v_rms":127.8,"i_rms":5.05,"p_kw":0.612,"q_kvar":0.201,"s_kva":0.645,"fp":0.949,"thd_v_pct":2.3,"thd_i_pct":7.1,"angulo_v_deg":119.9,"angulo_i_deg":101.7}
    },
    "neutro": {"i_rms": 0.34, "origem": "kirchhoff"},
    "terra": {"v_rms": null, "i_rms": null},
    "totais": {"p_kw":1.825,"q_kvar":0.604,"s_kva":1.925,"fp":0.948,"assimetria_v_pct":0.45,"assimetria_i_pct":1.82}
  }'
```
