"""Endpoints de limites de referência e diagnóstico de conformidade (Seção 7.3)."""

from __future__ import annotations

from rest_framework.request import Request
from rest_framework.response import Response
from rest_framework.views import APIView

from qee.serializers.conformidade import LimiteReferenciaSerializer
from qee.services.conformidade import analisar_conformidade
from qee.services.dispositivos import (
    obter_ou_criar_limites,
    parse_intervalo_periodo,
    resolver_dispositivo,
)


class LimiteReferenciaView(APIView):
    """GET/PUT/PATCH /api/v1/limites/?device_id=..."""

    def _obter_limites(self, request: Request):
        device_id = request.query_params.get("device_id")
        if not device_id and isinstance(request.data, dict):
            device_id = request.data.get("device_id")
        dispositivo = resolver_dispositivo(device_id)
        return obter_ou_criar_limites(dispositivo)

    def get(self, request: Request) -> Response:
        limites = self._obter_limites(request)
        return Response(LimiteReferenciaSerializer(limites).data)

    def put(self, request: Request) -> Response:
        limites = self._obter_limites(request)
        serializer = LimiteReferenciaSerializer(limites, data=request.data)
        serializer.is_valid(raise_exception=True)
        serializer.save()
        return Response(serializer.data)

    def patch(self, request: Request) -> Response:
        limites = self._obter_limites(request)
        serializer = LimiteReferenciaSerializer(limites, data=request.data, partial=True)
        serializer.is_valid(raise_exception=True)
        serializer.save()
        return Response(serializer.data)


class ConformidadeView(APIView):
    """GET /api/v1/conformidade/?device_id=...&inicio=...&fim=..."""

    def get(self, request: Request) -> Response:
        dispositivo = resolver_dispositivo(request.query_params.get("device_id"))
        inicio, fim = parse_intervalo_periodo(
            request.query_params.get("inicio"),
            request.query_params.get("fim"),
            horas_padrao=24,
        )
        resultado = analisar_conformidade(dispositivo=dispositivo, inicio=inicio, fim=fim)
        return Response(resultado)
