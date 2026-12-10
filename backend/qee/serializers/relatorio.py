"""Serializers para geração e listagem de relatórios PDF/CSV."""

from __future__ import annotations

from django.urls import reverse
from rest_framework import serializers

from qee.models import Relatorio


class GerarRelatorioInputSerializer(serializers.Serializer):
    device_id = serializers.CharField(max_length=64, required=False, allow_blank=True)
    inicio = serializers.CharField(required=False, allow_blank=True, allow_null=True)
    fim = serializers.CharField(required=False, allow_blank=True, allow_null=True)
    formato = serializers.ChoiceField(
        choices=[Relatorio.FORMATO_PDF, Relatorio.FORMATO_CSV],
        default=Relatorio.FORMATO_PDF,
    )


class RelatorioListSerializer(serializers.ModelSerializer):
    device_id = serializers.CharField(source="dispositivo.device_id", read_only=True)
    dispositivo_nome = serializers.CharField(source="dispositivo.nome", read_only=True)
    status = serializers.SerializerMethodField()
    total_medicoes = serializers.SerializerMethodField()
    total_eventos = serializers.SerializerMethodField()
    download_url = serializers.SerializerMethodField()

    class Meta:
        model = Relatorio
        fields = [
            "id",
            "device_id",
            "dispositivo_nome",
            "inicio",
            "fim",
            "formato",
            "conforme",
            "status",
            "total_medicoes",
            "total_eventos",
            "download_url",
            "criado_em",
        ]
        read_only_fields = fields

    def get_status(self, obj: Relatorio) -> str:
        resumo = obj.resumo_json or {}
        if "status" in resumo:
            return str(resumo["status"])
        return "conforme" if obj.conforme else "nao_conforme"

    def get_total_medicoes(self, obj: Relatorio) -> int:
        return int((obj.resumo_json or {}).get("total_medicoes", 0))

    def get_total_eventos(self, obj: Relatorio) -> int:
        return int((obj.resumo_json or {}).get("total_eventos", 0))

    def get_download_url(self, obj: Relatorio) -> str:
        url = reverse("qee:relatorio-download", kwargs={"relatorio_id": obj.pk})
        request = self.context.get("request")
        return request.build_absolute_uri(url) if request else url


class RelatorioDetailSerializer(RelatorioListSerializer):
    class Meta(RelatorioListSerializer.Meta):
        fields = [*RelatorioListSerializer.Meta.fields, "resumo_json"]
        read_only_fields = fields
