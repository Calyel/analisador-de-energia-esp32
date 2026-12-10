"""Serializers para limites de referência e conformidade."""

from __future__ import annotations

from rest_framework import serializers

from qee.models import LimiteReferencia


class LimiteReferenciaSerializer(serializers.ModelSerializer):
    device_id = serializers.CharField(source="dispositivo.device_id", read_only=True)
    dispositivo_nome = serializers.CharField(source="dispositivo.nome", read_only=True)
    tensao_nominal_v = serializers.FloatField(source="dispositivo.tensao_nominal_v", read_only=True)
    tensao_min_v = serializers.FloatField(read_only=True)
    tensao_max_v = serializers.FloatField(read_only=True)
    frequencia_nominal_hz = serializers.FloatField(
        source="dispositivo.frequencia_nominal_hz",
        read_only=True,
    )
    frequencia_min_hz = serializers.FloatField(read_only=True)
    frequencia_max_hz = serializers.FloatField(read_only=True)

    class Meta:
        model = LimiteReferencia
        fields = [
            "device_id",
            "dispositivo_nome",
            "tensao_nominal_v",
            "tensao_min_v",
            "tensao_max_v",
            "v_tol_pct",
            "frequencia_nominal_hz",
            "frequencia_min_hz",
            "frequencia_max_hz",
            "freq_tol_hz",
            "fp_min",
            "thd_v_max_pct",
            "thd_i_max_pct",
            "assimetria_v_max_pct",
            "atualizado_em",
        ]
        read_only_fields = [
            "device_id",
            "dispositivo_nome",
            "tensao_nominal_v",
            "tensao_min_v",
            "tensao_max_v",
            "frequencia_nominal_hz",
            "frequencia_min_hz",
            "frequencia_max_hz",
            "atualizado_em",
        ]
