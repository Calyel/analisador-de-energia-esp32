"""Serviço de consulta de séries históricas com agregação temporal (raw|1m|10m|1h)."""

from __future__ import annotations

from collections import defaultdict
from datetime import datetime, timedelta, timezone as dt_timezone
from typing import Any

from django.db import connection
from django.db.models import Avg, Count, DateTimeField, Func, QuerySet
from rest_framework.exceptions import ValidationError

from qee.models import Dispositivo, Medicao

BUCKETS_INTERVALO_PG: dict[str, str] = {
    "1m": "1 minute",
    "10m": "10 minutes",
    "1h": "1 hour",
}

BUCKETS_SEGUNDOS: dict[str, int] = {
    "1m": 60,
    "10m": 600,
    "1h": 3600,
}

BUCKETS_VALIDOS = {"raw", "1m", "10m", "1h", "auto"}

DEFAULT_RAW_LIMIT = 5000
MAX_RAW_LIMIT = 10000

_EPOCH_ORIGIN = datetime(2000, 1, 1, tzinfo=dt_timezone.utc)

_CAMPOS_MEDICAO = (
    "frequencia_hz",
    "v_a_rms", "i_a_rms", "p_a_kw", "q_a_kvar", "s_a_kva", "fp_a", "thd_v_a_pct", "thd_i_a_pct",
    "v_b_rms", "i_b_rms", "p_b_kw", "q_b_kvar", "s_b_kva", "fp_b", "thd_v_b_pct", "thd_i_b_pct",
    "v_c_rms", "i_c_rms", "p_c_kw", "q_c_kvar", "s_c_kva", "fp_c", "thd_v_c_pct", "thd_i_c_pct",
    "i_n_rms",
    "p_total_kw", "q_total_kvar", "s_total_kva", "fp_total",
    "assimetria_v_pct", "assimetria_i_pct",
)


class PostgresDateBin(Func):
    """Wrapper para `date_bin` nativo do PostgreSQL 14+/16."""

    function = "date_bin"
    template = (
        "date_bin(INTERVAL '%(interval)s', %(expressions)s, "
        "TIMESTAMPTZ '2000-01-01 00:00:00+00')"
    )
    output_field = DateTimeField()

    def __init__(self, expression: str, interval_literal: str, **extra: Any) -> None:
        if interval_literal not in BUCKETS_INTERVALO_PG.values():
            raise ValueError(f"Intervalo de date_bin não permitido: {interval_literal}")
        super().__init__(expression, interval=interval_literal, **extra)


def escolher_bucket(bucket_raw: str | None, inicio: datetime, fim: datetime) -> str:
    """Valida e resolve o bucket temporal (suportando `auto`)."""
    bucket = (bucket_raw or "auto").strip().lower()
    if bucket not in BUCKETS_VALIDOS:
        raise ValidationError(
            {"bucket": "Valor inválido. Use um de: raw, 1m, 10m, 1h, auto."}
        )
    if bucket != "auto":
        return bucket

    duracao = fim - inicio
    if duracao <= timedelta(minutes=15):
        return "raw"
    if duracao <= timedelta(hours=6):
        return "1m"
    if duracao <= timedelta(days=7):
        return "10m"
    return "1h"


def _r(value: float | None, digits: int = 3) -> float | None:
    if value is None:
        return None
    return round(float(value), digits)


def _formatar_ponto(ts: datetime, amostras: int, row: dict[str, Any]) -> dict[str, Any]:
    ts_utc = ts.astimezone(dt_timezone.utc)
    return {
        "timestamp": ts_utc.strftime("%Y-%m-%dT%H:%M:%SZ"),
        "amostras": int(amostras),
        "frequencia_hz": _r(row["frequencia_hz"], 3),
        "fases": {
            "a": {
                "v_rms": _r(row["v_a_rms"], 2),
                "i_rms": _r(row["i_a_rms"], 3),
                "p_kw": _r(row["p_a_kw"], 4),
                "q_kvar": _r(row["q_a_kvar"], 4),
                "s_kva": _r(row["s_a_kva"], 4),
                "fp": _r(row["fp_a"], 3),
                "thd_v_pct": _r(row["thd_v_a_pct"], 2),
                "thd_i_pct": _r(row["thd_i_a_pct"], 2),
            },
            "b": {
                "v_rms": _r(row["v_b_rms"], 2),
                "i_rms": _r(row["i_b_rms"], 3),
                "p_kw": _r(row["p_b_kw"], 4),
                "q_kvar": _r(row["q_b_kvar"], 4),
                "s_kva": _r(row["s_b_kva"], 4),
                "fp": _r(row["fp_b"], 3),
                "thd_v_pct": _r(row["thd_v_b_pct"], 2),
                "thd_i_pct": _r(row["thd_i_b_pct"], 2),
            },
            "c": {
                "v_rms": _r(row["v_c_rms"], 2),
                "i_rms": _r(row["i_c_rms"], 3),
                "p_kw": _r(row["p_c_kw"], 4),
                "q_kvar": _r(row["q_c_kvar"], 4),
                "s_kva": _r(row["s_c_kva"], 4),
                "fp": _r(row["fp_c"], 3),
                "thd_v_pct": _r(row["thd_v_c_pct"], 2),
                "thd_i_pct": _r(row["thd_i_c_pct"], 2),
            },
        },
        "neutro": {
            "i_rms": _r(row["i_n_rms"], 3),
        },
        "totais": {
            "p_kw": _r(row["p_total_kw"], 4),
            "q_kvar": _r(row["q_total_kvar"], 4),
            "s_kva": _r(row["s_total_kva"], 4),
            "fp": _r(row["fp_total"], 3),
            "assimetria_v_pct": _r(row["assimetria_v_pct"], 2),
            "assimetria_i_pct": _r(row["assimetria_i_pct"], 2),
        },
    }


def _agregar_postgres(qs: QuerySet[Medicao], bucket: str) -> list[dict[str, Any]]:
    interval_literal = BUCKETS_INTERVALO_PG[bucket]
    agregacoes: dict[str, Any] = {"amostras": Count("id")}
    for campo in _CAMPOS_MEDICAO:
        agregacoes[campo] = Avg(campo)

    rows = (
        qs.annotate(bucket_ts=PostgresDateBin("timestamp", interval_literal))
        .values("bucket_ts")
        .annotate(**agregacoes)
        .order_by("bucket_ts")
    )
    return [
        _formatar_ponto(row["bucket_ts"], row["amostras"], row)
        for row in rows
        if row["bucket_ts"] is not None
    ]


def _agregar_fallback_python(qs: QuerySet[Medicao], bucket: str) -> list[dict[str, Any]]:
    """Fallback para SQLite mantendo fronteiras de bucket idênticas ao PostgreSQL."""
    step = BUCKETS_SEGUNDOS[bucket]
    acumulador: dict[datetime, dict[str, float]] = defaultdict(lambda: defaultdict(float))
    contagem: dict[datetime, int] = defaultdict(int)

    for row in qs.values("timestamp", *_CAMPOS_MEDICAO).iterator(chunk_size=1000):
        ts = row["timestamp"].astimezone(dt_timezone.utc)
        delta_sec = int((ts - _EPOCH_ORIGIN).total_seconds())
        bucket_idx = delta_sec // step
        bucket_ts = _EPOCH_ORIGIN + timedelta(seconds=bucket_idx * step)
        contagem[bucket_ts] += 1
        acc = acumulador[bucket_ts]
        for campo in _CAMPOS_MEDICAO:
            acc[campo] += float(row[campo])

    pontos: list[dict[str, Any]] = []
    for bucket_ts in sorted(contagem.keys()):
        n = contagem[bucket_ts]
        medias = {campo: acumulador[bucket_ts][campo] / n for campo in _CAMPOS_MEDICAO}
        pontos.append(_formatar_ponto(bucket_ts, n, medias))
    return pontos


def consultar_historico(
    dispositivo: Dispositivo,
    inicio: datetime,
    fim: datetime,
    bucket_raw: str | None = "auto",
    limit_raw: int = DEFAULT_RAW_LIMIT,
) -> dict[str, Any]:
    """Consulta a série histórica do dispositivo no intervalo e bucket solicitados."""
    bucket = escolher_bucket(bucket_raw, inicio, fim)
    limit = max(1, min(int(limit_raw), MAX_RAW_LIMIT))

    qs = Medicao.objects.filter(
        dispositivo=dispositivo,
        timestamp__gte=inicio,
        timestamp__lte=fim,
    ).order_by("timestamp")

    truncado = False
    if bucket == "raw":
        rows = list(qs.values("timestamp", *_CAMPOS_MEDICAO)[: limit + 1])
        if len(rows) > limit:
            truncado = True
            rows = rows[:limit]
        pontos = [_formatar_ponto(row["timestamp"], 1, row) for row in rows]
    elif connection.vendor == "postgresql":
        pontos = _agregar_postgres(qs, bucket)
    else:
        pontos = _agregar_fallback_python(qs, bucket)

    return {
        "device_id": dispositivo.device_id,
        "dispositivo_nome": dispositivo.nome,
        "inicio": inicio.strftime("%Y-%m-%dT%H:%M:%SZ"),
        "fim": fim.strftime("%Y-%m-%dT%H:%M:%SZ"),
        "bucket": bucket,
        "total_pontos": len(pontos),
        "truncado": truncado,
        "pontos": pontos,
    }
