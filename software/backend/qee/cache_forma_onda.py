"""Cache em memória para o último frame de forma_onda (Seção 3 e Seção 6.2).

A forma de onda NÃO é gravada no PostgreSQL para evitar inflar o banco; apenas o
último quadro recebido de cada dispositivo permanece em memória para visualização
tipo osciloscópio no dashboard.
"""

from __future__ import annotations

from datetime import datetime
from threading import RLock
from typing import Any

from django.core.cache import cache
from django.utils import timezone

_LOCK = RLock()
_CACHE_KEY_PREFIX = "qee:forma_onda:"
_DEFAULT_TTL_SECONDS = 300


def _cache_key(device_id: str) -> str:
    return f"{_CACHE_KEY_PREFIX}{device_id}"


def salvar_forma_onda(
    device_id: str,
    forma_onda: dict[str, Any],
    timestamp: datetime | None = None,
    ttl_seconds: int = _DEFAULT_TTL_SECONDS,
) -> dict[str, Any]:
    """Armazena o último quadro de forma de onda do dispositivo em memória."""
    ts = timestamp or timezone.now()
    payload = {
        "taxa_hz": forma_onda.get("taxa_hz"),
        "v_a": list(forma_onda.get("v_a") or []),
        "i_a": list(forma_onda.get("i_a") or []),
        "timestamp": ts.strftime("%Y-%m-%dT%H:%M:%SZ"),
    }
    # Preserva canais extras opcionais caso sejam enviados no futuro
    for canal in ("v_b", "i_b", "v_c", "i_c"):
        if canal in forma_onda and forma_onda[canal]:
            payload[canal] = list(forma_onda[canal])

    with _LOCK:
        cache.set(_cache_key(device_id), payload, timeout=ttl_seconds)
    return payload


def obter_forma_onda(device_id: str) -> dict[str, Any] | None:
    """Recupera o último quadro de forma de onda armazenado em memória."""
    with _LOCK:
        data = cache.get(_cache_key(device_id))
    return dict(data) if isinstance(data, dict) else None


def limpar_forma_onda(device_id: str) -> None:
    """Remove o quadro em cache de um dispositivo (útil em testes)."""
    with _LOCK:
        cache.delete(_cache_key(device_id))
