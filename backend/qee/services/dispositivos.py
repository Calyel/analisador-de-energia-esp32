"""Helpers de resolução de dispositivos, limites e intervalos de tempo."""

from __future__ import annotations

from datetime import datetime, timedelta, timezone as dt_timezone

from django.http import Http404
from django.utils import timezone
from django.utils.dateparse import parse_datetime
from rest_framework.exceptions import ValidationError

from qee.models import Dispositivo, LimiteReferencia


def resolver_dispositivo(device_id: str | None) -> Dispositivo:
    """Resolve um Dispositivo pelo `device_id` ou retorna o primeiro ativo."""
    cleaned = (device_id or "").strip()
    if cleaned:
        dispositivo = Dispositivo.objects.filter(device_id=cleaned).first()
        if dispositivo is None:
            raise Http404(f"Dispositivo '{cleaned}' não encontrado.")
        return dispositivo

    dispositivo = Dispositivo.objects.filter(ativo=True).order_by("criado_em", "device_id").first()
    if dispositivo is None:
        raise Http404("Nenhum dispositivo ativo cadastrado no sistema.")
    return dispositivo


def obter_ou_criar_limites(dispositivo: Dispositivo) -> LimiteReferencia:
    """Garante e retorna o LimiteReferencia associado ao dispositivo."""
    limites, _ = LimiteReferencia.objects.get_or_create(dispositivo=dispositivo)
    return limites


def _parse_iso_utc(raw: str, field_name: str) -> datetime:
    parsed = parse_datetime(raw.strip())
    if parsed is None:
        raise ValidationError(
            {field_name: "Data/hora inválida. Utilize formato ISO 8601 UTC (ex.: 2026-12-09T15:30:00Z)."}
        )
    if timezone.is_naive(parsed):
        parsed = parsed.replace(tzinfo=dt_timezone.utc)
    else:
        parsed = parsed.astimezone(dt_timezone.utc)
    return parsed


def parse_intervalo_periodo(
    inicio_raw: str | None,
    fim_raw: str | None,
    horas_padrao: int = 1,
) -> tuple[datetime, datetime]:
    """Interpreta parâmetros `inicio` e `fim` em UTC, aplicando janela padrão se omitidos."""
    fim = _parse_iso_utc(fim_raw, "fim") if fim_raw else timezone.now().astimezone(dt_timezone.utc)
    inicio = (
        _parse_iso_utc(inicio_raw, "inicio")
        if inicio_raw
        else fim - timedelta(hours=horas_padrao)
    )

    if inicio >= fim:
        raise ValidationError(
            {"inicio": "O parâmetro 'inicio' deve ser anterior ao parâmetro 'fim'."}
        )
    return inicio, fim
