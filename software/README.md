# Software, Análise de Conformidade e Dashboard — Analisador QEE

Stack completa de visualização, persistência histórica, análise de conformidade e geração de relatórios do **Analisador de Qualidade de Energia Elétrica (QEE)** em **Docker** (**Django + PostgreSQL/TimescaleDB + Nginx**).

O **ESP32** (`../firmware/analisador_qee/`) coleta tensão e corrente das 3 fases (ou gera cenários simulados para testes de bancada), calcula métricas elétricas e harmônicas por FFT e envia os dados via Wi-Fi (`HTTP POST` a 1 Hz) para a API, exibidos em um dashboard web com:

- **Tempo real:** tensões/correntes RMS, neutro (Kirchhoff), frequência, potências (`P`, `Q`, `S`), fator de potência, osciloscópio e diagrama fasorial.
- **Harmônicos:** THD e espectro da 2ª à 25ª ordem.
- **Histórico:** séries agregadas para análise de dias/semanas.
- **Conformidade & Relatórios:** limites configuráveis e exportação em **PDF** e **CSV**.

---

## Estrutura desta Pasta (`software/`)

| Pasta / Arquivo | O que contém |
| :--- | :--- |
| [`backend/`](backend/README.md) | API REST Django/DRF, análise de conformidade e relatórios PDF/CSV |
| [`frontend/`](frontend/README.md) | Dashboard web estático (HTML + Tailwind + Alpine.js + ECharts) |
| [`nginx/`](nginx/nginx.conf) e [`docker-compose.yml`](docker-compose.yml) | Proxy reverso e orquestração (`db`, `backend`, `nginx`) |
| [`ARQUITETURA.md`](ARQUITETURA.md) | Documentação técnica completa (hardware, pinagem e contratos da API) |
| [`../firmware/`](../firmware/README.md) | Firmware ESP32 integrado (`analisador_qee/`) e sketches de calibração (`etapa1_*`) |

---

## Pré-requisitos

- **Docker** e **Docker Compose** instalados.
- *(Para usar a placa ESP32)* **Arduino IDE** com o pacote **esp32 by Espressif Systems (v3.x)** no Gerenciador de Placas (nenhuma biblioteca extra é necessária).

---

## Passo a Passo para Rodar na Sua Máquina

### 1. Entrar em `software/` e criar o `.env`
```bash
cd software
cp .env.example .env
```

Abra o `.env` e confira principalmente:
- `DJANGO_ALLOWED_HOSTS` — para receber dados do ESP32 pela rede local, inclua o IP da sua máquina ou `*` (ex.: `localhost,127.0.0.1,backend,nginx,*`).
- `DEVICE_API_KEY` — chave de autenticação do ESP32 (precisa ser igual à configurada no firmware).
- `NGINX_PORT` — padrão `80` (troque para `8080`, por exemplo, se a porta `80` já estiver em uso).

### 2. Subir a aplicação com Docker
Dentro de `software/`:

```bash
docker compose up -d --build
```

Ao subir pela primeira vez, o backend aguarda o banco ficar pronto, aplica as migrations e cadastra automaticamente o dispositivo padrão (`esp32-bancada-01`).

### 3. Verificar se está rodando
- **Dashboard:** abra [`http://localhost`](http://localhost) no navegador.
- **Health check da API:** [`http://localhost/api/health/`](http://localhost/api/health/)
- **Django Admin *(opcional)*:** crie um usuário e acesse [`http://localhost/admin/`](http://localhost/admin/):
  ```bash
  docker compose exec backend python manage.py createsuperuser
  ```

### 4. Conectar o ESP32 (envio de medições)
1. Descubra o IP da sua máquina na mesma rede Wi-Fi do ESP32:
   - **Linux:** `hostname -I`
   - **Windows:** `ipconfig`
2. A partir da raiz do repositório, copie [`firmware/analisador_qee/config.example.h`](../firmware/analisador_qee/config.example.h) para `firmware/analisador_qee/config.h` e edite os campos de rede/API:
   ```bash
   cp firmware/analisador_qee/config.example.h firmware/analisador_qee/config.h
   ```
   ```cpp
   #define WIFI_SSID       "SEU_WIFI"
   #define WIFI_SENHA      "SUA_SENHA"
   #define API_URL         "http://<IP_DA_SUA_MAQUINA>/api/v1/medicoes/"
   #define DEVICE_API_KEY  "mesma-chave-do-.env"
   ```
   > Se mudou `NGINX_PORT` no `.env`, adicione a porta na `API_URL` (`http://<IP>:<PORTA>/api/v1/medicoes/`).  
   > O firmware já vem em `MODO_SIMULADO` para testar sem sensores; quando conectar os sensores reais, troque `MODO_AQUISICAO` para `MODO_ADC_DMA`.
3. Abra [`firmware/analisador_qee/analisador_qee.ino`](../firmware/analisador_qee/analisador_qee.ino) na **Arduino IDE**, selecione **ESP32 Dev Module** e clique em **Carregar**.
4. Abra o **Monitor Serial** em `115200 baud` e envie `n` para conferir o status da conexão Wi-Fi/HTTP (envie `?` para ver todos os comandos de simulação e diagnóstico).

> **Quer testar sem ESP32?** Há um exemplo pronto de `curl` em [`backend/README.md`](backend/README.md).

---

## Comandos Úteis no Dia a Dia (em `software/`)

| Situação | Comando |
| :--- | :--- |
| Alterou `backend/`, `.env` ou `nginx/` | `docker compose up -d --build && docker compose exec nginx nginx -s reload` |
| Alterou apenas `frontend/` (HTML/CSS/JS) | Nenhum comando — basta salvar e recarregar o navegador (`Ctrl+Shift+R`) |
| Ver logs em tempo real | `docker compose logs -f backend nginx` |
| Ver status dos containers | `docker compose ps` |
| Parar containers (mantendo o banco) | `docker compose down` |
| Parar e **apagar todos os dados** do banco | `docker compose down -v` |

---

## Problemas Comuns

- **O IP da minha máquina mudou:** descubra o novo IP (`hostname -I` / `ipconfig`), atualize `API_URL` em `firmware/analisador_qee/config.h` e grave o firmware novamente no ESP32.
- **Dashboard mostra `502 Bad Gateway`:** acontece quando o `backend` é recriado e o Nginx continua apontando para o IP interno antigo. Resolva recarregando o Nginx:
  ```bash
  docker compose exec nginx nginx -s reload
  ```
- **`localhost` abre, mas o ESP32 não consegue enviar:** verifique se ambos estão na mesma rede Wi-Fi e se o firewall permite conexões na porta configurada (`80/tcp` por padrão).
- **Erro de CSRF no `/admin/` acessando pelo IP da rede:** adicione `http://<SEU_IP>` em `DJANGO_CSRF_TRUSTED_ORIGINS` no `.env` e rode `docker compose up -d && docker compose exec nginx nginx -s reload`.

---

## Documentação Complementar

- [Arquitetura e Contratos (`ARQUITETURA.md`)](ARQUITETURA.md)
- [Backend e Endpoints da API (`backend/README.md`)](backend/README.md)
- [Frontend Dashboard (`frontend/README.md`)](frontend/README.md)
- [Firmware ESP32 e Calibração (`../firmware/README.md`)](../firmware/README.md)
