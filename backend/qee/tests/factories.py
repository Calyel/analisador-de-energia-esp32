"""Helpers reutilizáveis para os testes do app QEE."""

from __future__ import annotations

from datetime import datetime, timezone as dt_timezone
from typing import Any

from qee.models import Dispositivo, Medicao


def criar_dispositivo(
    device_id: str = "esp32-bancada-01",
    nome: str = "ESP32 Bancada 01",
    api_key: str = "chave-teste-123",
    ativo: bool = True,
) -> Dispositivo:
    return Dispositivo.objects.create(
        device_id=device_id,
        nome=nome,
        api_key=api_key,
        tensao_nominal_v=127.0,
        frequencia_nominal_hz=60.0,
        ativo=ativo,
    )


def payload_medicao_exemplo(
    device_id: str = "esp32-bancada-01",
    timestamp: str | None = "2026-12-09T15:30:00Z",
    *,
    incluir_harmonicas: bool = True,
    incluir_forma_onda: bool = True,
) -> dict[str, Any]:
    """Retorna payload fiel ao contrato da Seção 6.2 do ARQUITETURA.md."""
    payload: dict[str, Any] = {
        "device_id": device_id,
        "timestamp": timestamp,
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
                "angulo_i_deg": -18.4,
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
                "angulo_i_deg": -138.1,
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
                "angulo_i_deg": 101.7,
            },
        },
        "neutro": {"i_rms": 0.34, "origem": "kirchhoff"},
        "terra": {"v_rms": None, "i_rms": None},
        "totais": {
            "p_kw": 1.825,
            "q_kvar": 0.604,
            "s_kva": 1.925,
            "fp": 0.948,
            "assimetria_v_pct": 0.45,
            "assimetria_i_pct": 1.82,
        },
    }

    if incluir_harmonicas:
        payload["harmonicas"] = {
            "ordens": list(range(2, 26)),
            "v_a": [0.1, 1.8, 0.0, 1.4, 0.0, 0.9, 0.0, 0.4, 0.0, 0.3, 0.0, 0.2, 0.0, 0.1, 0.0, 0.1, 0.0, 0.1, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0],
            "v_b": [],
            "v_c": [],
            "i_a": [0.2, 5.1, 0.1, 3.8, 0.1, 2.2, 0.0, 1.1, 0.0, 0.8, 0.0, 0.5, 0.0, 0.3, 0.0, 0.2, 0.0, 0.2, 0.0, 0.1, 0.0, 0.1, 0.0, 0.1],
            "i_b": [],
            "i_c": [],
        }

    if incluir_forma_onda:
        payload["forma_onda"] = {
            "taxa_hz": 7680,
            "v_a": [0.0, 90.0, 180.0, 90.0, 0.0, -90.0, -180.0, -90.0],
            "i_a": [0.0, 3.5, 7.2, 3.5, 0.0, -3.5, -7.2, -3.5],
        }

    return payload


def criar_medicao(
    dispositivo: Dispositivo,
    timestamp: datetime,
    **overrides: Any,
) -> Medicao:
    ts = timestamp if timestamp.tzinfo else timestamp.replace(tzinfo=dt_timezone.utc)
    defaults: dict[str, Any] = {
        "dispositivo": dispositivo,
        "timestamp": ts,
        "frequencia_hz": 60.0,
        "v_a_rms": 127.0, "i_a_rms": 5.0, "p_a_kw": 0.61, "q_a_kvar": 0.18, "s_a_kva": 0.635,
        "fp_a": 0.96, "thd_v_a_pct": 2.1, "thd_i_a_pct": 5.5, "angulo_v_a_deg": 0.0, "angulo_i_a_deg": -16.0,
        "v_b_rms": 127.2, "i_b_rms": 5.0, "p_b_kw": 0.61, "q_b_kvar": 0.18, "s_b_kva": 0.636,
        "fp_b": 0.96, "thd_v_b_pct": 2.2, "thd_i_b_pct": 5.6, "angulo_v_b_deg": -120.0, "angulo_i_b_deg": -136.0,
        "v_c_rms": 126.8, "i_c_rms": 5.0, "p_c_kw": 0.61, "q_c_kvar": 0.18, "s_c_kva": 0.634,
        "fp_c": 0.96, "thd_v_c_pct": 2.0, "thd_i_c_pct": 5.4, "angulo_v_c_deg": 120.0, "angulo_i_c_deg": 104.0,
        "i_n_rms": 0.25,
        "origem_neutro": Medicao.ORIGEM_KIRCHHOFF,
        "v_pe_rms": None,
        "i_pe_rms": None,
        "p_total_kw": 1.83,
        "q_total_kvar": 0.54,
        "s_total_kva": 1.905,
        "fp_total": 0.96,
        "assimetria_v_pct": 0.4,
        "assimetria_i_pct": 1.2,
        "harmonicas": None,
    }
    defaults.update(overrides)
    return Medicao.objects.create(**defaults)
