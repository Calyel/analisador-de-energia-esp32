"""Endpoints de geração, listagem e download de relatórios PDF/CSV (Seção 7.3)."""

from __future__ import annotations

import os

from django.http import FileResponse, Http404
from django.shortcuts import get_object_or_404
from rest_framework import status
from rest_framework.request import Request
from rest_framework.response import Response
from rest_framework.views import APIView

from qee.models import Relatorio
from qee.serializers.relatorio import (
    GerarRelatorioInputSerializer,
    RelatorioDetailSerializer,
    RelatorioListSerializer,
)
from qee.services.dispositivos import parse_intervalo_periodo, resolver_dispositivo
from qee.services.relatorios import gerar_relatorio


class RelatorioGerarView(APIView):
    """POST /api/v1/relatorios/gerar/ — gera e persiste relatório em PDF ou CSV."""

    def post(self, request: Request) -> Response:
        entrada = GerarRelatorioInputSerializer(data=request.data)
        entrada.is_valid(raise_exception=True)
        dados = entrada.validated_data

        dispositivo = resolver_dispositivo(dados.get("device_id"))
        inicio, fim = parse_intervalo_periodo(
            dados.get("inicio"),
            dados.get("fim"),
            horas_padrao=24,
        )
        relatorio = gerar_relatorio(
            dispositivo=dispositivo,
            inicio=inicio,
            fim=fim,
            formato=dados["formato"],
        )
        serializer = RelatorioDetailSerializer(relatorio, context={"request": request})
        return Response(serializer.data, status=status.HTTP_201_CREATED)


class RelatorioListView(APIView):
    """GET /api/v1/relatorios/?device_id=... — lista relatórios gerados."""

    def get(self, request: Request) -> Response:
        qs = Relatorio.objects.select_related("dispositivo").order_by("-criado_em")
        device_id = (request.query_params.get("device_id") or "").strip()
        if device_id:
            qs = qs.filter(dispositivo__device_id=device_id)

        serializer = RelatorioListSerializer(qs, many=True, context={"request": request})
        return Response(serializer.data)


class RelatorioDetailView(APIView):
    """GET/DELETE /api/v1/relatorios/{id}/ — consulta detalhes ou remove um relatório."""

    def get(self, request: Request, relatorio_id: int) -> Response:
        relatorio = get_object_or_404(
            Relatorio.objects.select_related("dispositivo"),
            pk=relatorio_id,
        )
        serializer = RelatorioDetailSerializer(relatorio, context={"request": request})
        return Response(serializer.data)

    def delete(self, request: Request, relatorio_id: int) -> Response:
        relatorio = get_object_or_404(Relatorio, pk=relatorio_id)
        if relatorio.arquivo:
            relatorio.arquivo.delete(save=False)
        relatorio.delete()
        return Response(status=status.HTTP_204_NO_CONTENT)


class RelatorioDownloadView(APIView):
    """GET /api/v1/relatorios/{id}/download/ — baixa o arquivo PDF ou CSV gerado."""

    def get(self, request: Request, relatorio_id: int) -> FileResponse:
        relatorio = get_object_or_404(Relatorio, pk=relatorio_id)
        if not relatorio.arquivo or not relatorio.arquivo.storage.exists(relatorio.arquivo.name):
            raise Http404("Arquivo do relatório não encontrado no armazenamento.")

        content_type = (
            "application/pdf"
            if relatorio.formato == Relatorio.FORMATO_PDF
            else "text/csv; charset=utf-8"
        )
        filename = os.path.basename(relatorio.arquivo.name)
        return FileResponse(
            relatorio.arquivo.open("rb"),
            as_attachment=True,
            filename=filename,
            content_type=content_type,
        )
