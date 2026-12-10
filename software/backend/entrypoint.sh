#!/bin/sh
set -e

echo "[backend] Aguardando PostgreSQL em ${POSTGRES_HOST:-db}:${POSTGRES_PORT:-5432}..."
python - <<'EOF'
import os
import sys
import time
import psycopg

host = os.environ.get("POSTGRES_HOST", "db")
port = int(os.environ.get("POSTGRES_PORT", "5432"))
dbname = os.environ.get("POSTGRES_DB", "qee_db")
user = os.environ.get("POSTGRES_USER", "qee_user")
password = os.environ.get("POSTGRES_PASSWORD", "")

for attempt in range(1, 31):
    try:
        with psycopg.connect(
            host=host,
            port=port,
            dbname=dbname,
            user=user,
            password=password,
            connect_timeout=3,
        ):
            print("[backend] PostgreSQL pronto!")
            sys.exit(0)
    except Exception as exc:
        print(f"[backend] Tentativa {attempt}/30 falhou: {exc}")
        time.sleep(2)

print("[backend] Erro: PostgreSQL não respondeu a tempo.", file=sys.stderr)
sys.exit(1)
EOF

echo "[backend] Aplicando migrations..."
python manage.py migrate --noinput

echo "[backend] Garantindo dispositivo padrão (seed_dispositivo)..."
python manage.py seed_dispositivo

echo "[backend] Coletando arquivos estáticos..."
python manage.py collectstatic --noinput

echo "[backend] Iniciando Gunicorn..."
exec gunicorn config.wsgi:application \
    --bind 0.0.0.0:8000 \
    --workers "${GUNICORN_WORKERS:-1}" \
    --threads "${GUNICORN_THREADS:-4}" \
    --worker-class gthread \
    --timeout "${GUNICORN_TIMEOUT:-60}" \
    --access-logfile - \
    --error-logfile -
