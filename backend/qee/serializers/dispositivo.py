"""Serializers de leitura de dispositivos (nunca expõe api_key)."""

from __future__ import annotations

from datetime import timezone as dt_timezone

from django.conf import settings
from django.utils import timezone
from rest_framework import serializers

from qee.models import Dispositivo


class DispositivoSerializer(serializers.ModelSerializer):
    ultima_medicao_em = serializers.SerializerMethodField()
    online = serializers.SerializerMethodField()

    class Meta:
        model = Dispositivo
        fields = [
            "device_id",
            "nome",
            "tensao_nominal_v",
            "frequencia_nominal_hz",
            "ativo",
            "online",
            "ultima_medicao_em",
            "criado_em",
        ]
        read_only_fields = fields

    def _ultima_ts(self, obj: Dispositivo):
        ts = getattr(obj, "ultima_medicao_ts", None)
        if ts is not None:
            return ts
        ultima = obj.medicoes.only("timestamp").order_by("-timestamp").first()
        return ultima.timestamp if ultima else None

    def get_ultima_medicao_em(self, obj: Dispositivo) -> str | None:
        ts = self._ultima_ts(obj)
        if ts is None:
            return None
        return ts.astimezone(dt_timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")

    def get_online(self, obj: Dispositivo) -> bool:
        ts = self._ultima_ts(obj)
        if ts is None:
            return False
        idade = (timezone.now() - ts).total_seconds()
        return idade <= settings.QEE_ONLINE_THRESHOLD_SECONDS
