"""Serializers de ingestão (Seção 6.2) e leitura atual de medições."""

from __future__ import annotations

import math
from datetime import datetime, timezone as dt_timezone
from typing import Any

from django.conf import settings
from django.utils import timezone
from rest_framework import serializers

from qee.cache_forma_onda import salvar_forma_onda
from qee.models import Dispositivo, Medicao


class FiniteFloatField(serializers.FloatField):
    """FloatField que rejeita NaN e infinito vindos de sensores/firmware."""

    def to_internal_value(self, data: Any) -> float:
        value = super().to_internal_value(data)
        if not math.isfinite(value):
            raise serializers.ValidationError("Valor numérico deve ser finito.")
        return value


class FaseInputSerializer(serializers.Serializer):
    v_rms = FiniteFloatField(min_value=0.0)
    i_rms = FiniteFloatField(min_value=0.0)
    p_kw = FiniteFloatField()
    q_kvar = FiniteFloatField()
    s_kva = FiniteFloatField(min_value=0.0)
    fp = FiniteFloatField(min_value=0.0, max_value=1.0)
    thd_v_pct = FiniteFloatField(min_value=0.0)
    thd_i_pct = FiniteFloatField(min_value=0.0)
    angulo_v_deg = FiniteFloatField(min_value=-180.0, max_value=180.0)
    angulo_i_deg = FiniteFloatField(min_value=-180.0, max_value=180.0)


class FasesInputSerializer(serializers.Serializer):
    a = FaseInputSerializer()
    b = FaseInputSerializer()
    c = FaseInputSerializer()


class NeutroInputSerializer(serializers.Serializer):
    i_rms = FiniteFloatField(min_value=0.0)
    origem = serializers.ChoiceField(
        choices=[c[0] for c in Medicao.ORIGEM_NEUTRO_CHOICES],
        required=False,
        default=Medicao.ORIGEM_KIRCHHOFF,
    )


class TerraInputSerializer(serializers.Serializer):
    v_rms = FiniteFloatField(min_value=0.0, required=False, allow_null=True, default=None)
    i_rms = FiniteFloatField(min_value=0.0, required=False, allow_null=True, default=None)


class TotaisInputSerializer(serializers.Serializer):
    p_kw = FiniteFloatField()
    q_kvar = FiniteFloatField()
    s_kva = FiniteFloatField(min_value=0.0)
    fp = FiniteFloatField(min_value=0.0, max_value=1.0)
    assimetria_v_pct = FiniteFloatField(min_value=0.0)
    assimetria_i_pct = FiniteFloatField(min_value=0.0)


class HarmonicasInputSerializer(serializers.Serializer):
    ordens = serializers.ListField(
        child=serializers.IntegerField(min_value=2, max_value=50),
        required=False,
        default=list,
    )
    v_a = serializers.ListField(child=FiniteFloatField(min_value=0.0), required=False, default=list)
    v_b = serializers.ListField(child=FiniteFloatField(min_value=0.0), required=False, default=list)
    v_c = serializers.ListField(child=FiniteFloatField(min_value=0.0), required=False, default=list)
    i_a = serializers.ListField(child=FiniteFloatField(min_value=0.0), required=False, default=list)
    i_b = serializers.ListField(child=FiniteFloatField(min_value=0.0), required=False, default=list)
    i_c = serializers.ListField(child=FiniteFloatField(min_value=0.0), required=False, default=list)

    def validate(self, attrs: dict[str, Any]) -> dict[str, Any]:
        ordens = attrs.get("ordens") or []
        if ordens:
            n = len(ordens)
            for canal in ("v_a", "v_b", "v_c", "i_a", "i_b", "i_c"):
                valores = attrs.get(canal) or []
                if valores and len(valores) != n:
                    raise serializers.ValidationError(
                        {
                            canal: (
                                f"Quantidade de harmônicas ({len(valores)}) difere de "
                                f"'ordens' ({n})."
                            )
                        }
                    )
        return attrs


class FormaOndaInputSerializer(serializers.Serializer):
    taxa_hz = serializers.IntegerField(min_value=1)
    v_a = serializers.ListField(child=FiniteFloatField(), required=False, default=list)
    i_a = serializers.ListField(child=FiniteFloatField(), required=False, default=list)
    v_b = serializers.ListField(child=FiniteFloatField(), required=False)
    i_b = serializers.ListField(child=FiniteFloatField(), required=False)
    v_c = serializers.ListField(child=FiniteFloatField(), required=False)
    i_c = serializers.ListField(child=FiniteFloatField(), required=False)


class MedicaoIngestaoSerializer(serializers.Serializer):
    """Valida e persiste o payload JSON enviado por ESP32 ou simulador (Seção 6.2)."""

    device_id = serializers.CharField(max_length=64)
    timestamp = serializers.DateTimeField(required=False, allow_null=True, default=None)
    frequencia_hz = FiniteFloatField(min_value=0.0, max_value=120.0)
    fases = FasesInputSerializer()
    neutro = NeutroInputSerializer()
    terra = TerraInputSerializer(required=False, allow_null=True, default=None)
    totais = TotaisInputSerializer()
    harmonicas = HarmonicasInputSerializer(required=False, allow_null=True, default=None)
    forma_onda = FormaOndaInputSerializer(required=False, allow_null=True, default=None)

    def validate_device_id(self, value: str) -> str:
        dispositivo: Dispositivo = self.context["dispositivo"]
        cleaned = value.strip()
        if cleaned != dispositivo.device_id:
            raise serializers.ValidationError(
                "O 'device_id' do payload não corresponde ao dispositivo autenticado."
            )
        return cleaned

    def create(self, validated_data: dict[str, Any]) -> tuple[Medicao, bool]:
        dispositivo: Dispositivo = self.context["dispositivo"]
        ts = validated_data.get("timestamp")
        if ts is None:
            ts = timezone.now().astimezone(dt_timezone.utc)
        elif timezone.is_naive(ts):
            ts = ts.replace(tzinfo=dt_timezone.utc)
        else:
            ts = ts.astimezone(dt_timezone.utc)

        fa = validated_data["fases"]["a"]
        fb = validated_data["fases"]["b"]
        fc = validated_data["fases"]["c"]
        neutro = validated_data["neutro"]
        terra = validated_data.get("terra") or {}
        totais = validated_data["totais"]
        harmonicas = validated_data.get("harmonicas")
        forma_onda = validated_data.get("forma_onda")

        medicao = Medicao.objects.create(
            dispositivo=dispositivo,
            timestamp=ts,
            frequencia_hz=validated_data["frequencia_hz"],
            # Fase A
            v_a_rms=fa["v_rms"],
            i_a_rms=fa["i_rms"],
            p_a_kw=fa["p_kw"],
            q_a_kvar=fa["q_kvar"],
            s_a_kva=fa["s_kva"],
            fp_a=fa["fp"],
            thd_v_a_pct=fa["thd_v_pct"],
            thd_i_a_pct=fa["thd_i_pct"],
            angulo_v_a_deg=fa["angulo_v_deg"],
            angulo_i_a_deg=fa["angulo_i_deg"],
            # Fase B
            v_b_rms=fb["v_rms"],
            i_b_rms=fb["i_rms"],
            p_b_kw=fb["p_kw"],
            q_b_kvar=fb["q_kvar"],
            s_b_kva=fb["s_kva"],
            fp_b=fb["fp"],
            thd_v_b_pct=fb["thd_v_pct"],
            thd_i_b_pct=fb["thd_i_pct"],
            angulo_v_b_deg=fb["angulo_v_deg"],
            angulo_i_b_deg=fb["angulo_i_deg"],
            # Fase C
            v_c_rms=fc["v_rms"],
            i_c_rms=fc["i_rms"],
            p_c_kw=fc["p_kw"],
            q_c_kvar=fc["q_kvar"],
            s_c_kva=fc["s_kva"],
            fp_c=fc["fp"],
            thd_v_c_pct=fc["thd_v_pct"],
            thd_i_c_pct=fc["thd_i_pct"],
            angulo_v_c_deg=fc["angulo_v_deg"],
            angulo_i_c_deg=fc["angulo_i_deg"],
            # Neutro e Terra
            i_n_rms=neutro["i_rms"],
            origem_neutro=neutro.get("origem", Medicao.ORIGEM_KIRCHHOFF),
            v_pe_rms=terra.get("v_rms"),
            i_pe_rms=terra.get("i_rms"),
            # Totais
            p_total_kw=totais["p_kw"],
            q_total_kvar=totais["q_kvar"],
            s_total_kva=totais["s_kva"],
            fp_total=totais["fp"],
            assimetria_v_pct=totais["assimetria_v_pct"],
            assimetria_i_pct=totais["assimetria_i_pct"],
            # Harmônicas (persistidas no Postgres)
            harmonicas=harmonicas,
        )

        # Forma de onda mantida apenas em memória (nunca salva no Postgres)
        forma_onda_cacheada = False
        if forma_onda and any(forma_onda.get(k) for k in ("v_a", "i_a", "v_b", "i_b", "v_c", "i_c")):
            salvar_forma_onda(dispositivo.device_id, forma_onda, timestamp=ts)
            forma_onda_cacheada = True

        return medicao, forma_onda_cacheada


def serializar_medicao_atual(
    medicao: Medicao,
    forma_onda: dict[str, Any] | None,
    harmonicas_fallback: tuple[dict[str, Any], datetime] | None = None,
) -> dict[str, Any]:
    """Serializa a última medição no formato exato do contrato da Seção 6.2."""
    agora = timezone.now()
    ts_utc = medicao.timestamp.astimezone(dt_timezone.utc)
    idade_seg = max(0.0, (agora - medicao.timestamp).total_seconds())

    harmonicas = medicao.harmonicas
    harmonicas_ts: str | None = ts_utc.strftime("%Y-%m-%dT%H:%M:%SZ") if harmonicas else None
    if harmonicas is None and harmonicas_fallback is not None:
        harmonicas, fb_ts = harmonicas_fallback
        harmonicas_ts = fb_ts.astimezone(dt_timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")

    return {
        "device_id": medicao.dispositivo.device_id,
        "dispositivo_nome": medicao.dispositivo.nome,
        "timestamp": ts_utc.strftime("%Y-%m-%dT%H:%M:%SZ"),
        "online": idade_seg <= settings.QEE_ONLINE_THRESHOLD_SECONDS,
        "idade_segundos": round(idade_seg, 1),
        "frequencia_hz": medicao.frequencia_hz,
        "fases": {
            "a": {
                "v_rms": medicao.v_a_rms,
                "i_rms": medicao.i_a_rms,
                "p_kw": medicao.p_a_kw,
                "q_kvar": medicao.q_a_kvar,
                "s_kva": medicao.s_a_kva,
                "fp": medicao.fp_a,
                "thd_v_pct": medicao.thd_v_a_pct,
                "thd_i_pct": medicao.thd_i_a_pct,
                "angulo_v_deg": medicao.angulo_v_a_deg,
                "angulo_i_deg": medicao.angulo_i_a_deg,
            },
            "b": {
                "v_rms": medicao.v_b_rms,
                "i_rms": medicao.i_b_rms,
                "p_kw": medicao.p_b_kw,
                "q_kvar": medicao.q_b_kvar,
                "s_kva": medicao.s_b_kva,
                "fp": medicao.fp_b,
                "thd_v_pct": medicao.thd_v_b_pct,
                "thd_i_pct": medicao.thd_i_b_pct,
                "angulo_v_deg": medicao.angulo_v_b_deg,
                "angulo_i_deg": medicao.angulo_i_b_deg,
            },
            "c": {
                "v_rms": medicao.v_c_rms,
                "i_rms": medicao.i_c_rms,
                "p_kw": medicao.p_c_kw,
                "q_kvar": medicao.q_c_kvar,
                "s_kva": medicao.s_c_kva,
                "fp": medicao.fp_c,
                "thd_v_pct": medicao.thd_v_c_pct,
                "thd_i_pct": medicao.thd_i_c_pct,
                "angulo_v_deg": medicao.angulo_v_c_deg,
                "angulo_i_deg": medicao.angulo_i_c_deg,
            },
        },
        "neutro": {
            "i_rms": medicao.i_n_rms,
            "origem": medicao.origem_neutro,
        },
        "terra": {
            "v_rms": medicao.v_pe_rms,
            "i_rms": medicao.i_pe_rms,
        },
        "totais": {
            "p_kw": medicao.p_total_kw,
            "q_kvar": medicao.q_total_kvar,
            "s_kva": medicao.s_total_kva,
            "fp": medicao.fp_total,
            "assimetria_v_pct": medicao.assimetria_v_pct,
            "assimetria_i_pct": medicao.assimetria_i_pct,
        },
        "harmonicas": harmonicas,
        "harmonicas_timestamp": harmonicas_ts,
        "forma_onda": forma_onda,
    }
