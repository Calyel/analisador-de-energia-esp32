"""Endpoints de ingestão, leitura atual e histórico de medições (Seção 7.3)."""

from __future__ import annotations

from datetime import timedelta, timezone as dt_timezone

from django.conf import settings
from rest_framework import status
from rest_framework.exceptions import ValidationError
from rest_framework.permissions import IsAuthenticated
from rest_framework.request import Request
from rest_framework.response import Response
from rest_framework.views import APIView

from qee.authentication import DeviceKeyAuthentication
from qee.cache_forma_onda import obter_forma_onda
from qee.models import Medicao
from qee.serializers.medicao import (
    MedicaoIngestaoSerializer,
    serializar_medicao_atual,
)
from qee.services.dispositivos import parse_intervalo_periodo, resolver_dispositivo
from qee.services.historico import DEFAULT_RAW_LIMIT, consultar_historico


class MedicaoIngestaoView(APIView):
    """POST /api/v1/medicoes/ — recebe pacote JSON da ESP32/simulador via X-Device-Key."""

    authentication_classes = [DeviceKeyAuthentication]
    permission_classes = [IsAuthenticated]

    def post(self, request: Request) -> Response:
        dispositivo = request.auth
        serializer = MedicaoIngestaoSerializer(
            data=request.data,
            context={"dispositivo": dispositivo},
        )
        serializer.is_valid(raise_exception=True)
        medicao, forma_onda_cacheada = serializer.save()

        return Response(
            {
                "id": medicao.pk,
                "device_id": dispositivo.device_id,
                "timestamp": medicao.timestamp.astimezone(dt_timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
                "forma_onda_cacheada": forma_onda_cacheada,
            },
            status=status.HTTP_201_CREATED,
        )


class MedicaoAtualView(APIView):
    """GET /api/v1/medicoes/atual/?device_id=... — última leitura + forma_onda em memória."""

    def get(self, request: Request) -> Response:
        dispositivo = resolver_dispositivo(request.query_params.get("device_id"))
        medicao = (
            Medicao.objects.select_related("dispositivo")
            .filter(dispositivo=dispositivo)
            .order_by("-timestamp")
            .first()
        )
        if medicao is None:
            return Response(
                {
                    "detail": "Nenhuma medição registrada para este dispositivo.",
                    "code": "sem_medicoes",
                    "device_id": dispositivo.device_id,
                },
                status=status.HTTP_404_NOT_FOUND,
            )

        harmonicas_fallback = None
        if medicao.harmonicas is None:
            corte = medicao.timestamp - timedelta(seconds=settings.QEE_HARMONICAS_FALLBACK_SECONDS)
            recente_h = (
                Medicao.objects.filter(
                    dispositivo=dispositivo,
                    timestamp__gte=corte,
                    harmonicas__isnull=False,
                )
                .only("harmonicas", "timestamp")
                .order_by("-timestamp")
                .first()
            )
            if recente_h is not None:
                harmonicas_fallback = (recente_h.harmonicas, recente_h.timestamp)

        forma_onda = obter_forma_onda(dispositivo.device_id)
        payload = serializar_medicao_atual(
            medicao=medicao,
            forma_onda=forma_onda,
            harmonicas_fallback=harmonicas_fallback,
        )
        return Response(payload)


class MedicaoHistoricoView(APIView):
    """GET /api/v1/medicoes/historico/?device_id=...&inicio=...&fim=...&bucket=raw|1m|10m|1h"""

    def get(self, request: Request) -> Response:
        dispositivo = resolver_dispositivo(request.query_params.get("device_id"))
        inicio, fim = parse_intervalo_periodo(
            request.query_params.get("inicio"),
            request.query_params.get("fim"),
            horas_padrao=1,
        )
        bucket_raw = request.query_params.get("bucket", "auto")

        limit_param = request.query_params.get("limit")
        limit = DEFAULT_RAW_LIMIT
        if limit_param is not None:
            try:
                limit = int(limit_param)
            except ValueError as exc:
                raise ValidationError({"limit": "Deve ser um número inteiro positivo."}) from exc

        resultado = consultar_historico(
            dispositivo=dispositivo,
            inicio=inicio,
            fim=fim,
            bucket_raw=bucket_raw,
            limit_raw=limit,
        )
        return Response(resultado)
