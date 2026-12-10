"""Endpoint de listagem de dispositivos cadastrados."""

from __future__ import annotations

from django.db.models import Max
from rest_framework.request import Request
from rest_framework.response import Response
from rest_framework.views import APIView

from qee.models import Dispositivo
from qee.serializers.dispositivo import DispositivoSerializer


class DispositivoListView(APIView):
    """GET /api/v1/dispositivos/ — lista dispositivos cadastrados (sem expor api_key)."""

    def get(self, request: Request) -> Response:
        qs = Dispositivo.objects.annotate(
            ultima_medicao_ts=Max("medicoes__timestamp")
        ).order_by("device_id")

        if request.query_params.get("ativos", "").lower() in {"1", "true", "sim"}:
            qs = qs.filter(ativo=True)

        serializer = DispositivoSerializer(qs, many=True)
        return Response(serializer.data)
