"""Motor de análise de conformidade contra LimiteReferencia (Seção 2 e Seção 7.2)."""

from __future__ import annotations

from datetime import datetime, timezone as dt_timezone
from typing import Any

from django.db.models import Avg, Count, Max, Min, Q

from qee.models import Dispositivo, LimiteReferencia, Medicao
from qee.services.dispositivos import obter_ou_criar_limites

# Limiares mínimos de carga para evitar falsos alarmes de FP e THD_I em vazio
MIN_S_TOTAL_KVA_PARA_FP = 0.005
MIN_I_RMS_PARA_THD_I = 0.05

# Limite de registros individuais inspecionados ao agrupar eventos contínuos
MAX_LINHAS_VIOLACAO = 5000
MAX_EVENTOS_RETORNADOS = 100
GAP_AGRUPAMENTO_EVENTO_SEG = 5.0


def _r(value: float | None, digits: int = 3) -> float | None:
    if value is None:
        return None
    return round(float(value), digits)


def _limites_snapshot(dispositivo: Dispositivo, limites: LimiteReferencia) -> dict[str, Any]:
    return {
        "tensao_nominal_v": round(dispositivo.tensao_nominal_v, 2),
        "tensao_min_v": limites.tensao_min_v,
        "tensao_max_v": limites.tensao_max_v,
        "v_tol_pct": round(limites.v_tol_pct, 2),
        "frequencia_nominal_hz": round(dispositivo.frequencia_nominal_hz, 3),
        "frequencia_min_hz": limites.frequencia_min_hz,
        "frequencia_max_hz": limites.frequencia_max_hz,
        "freq_tol_hz": round(limites.freq_tol_hz, 3),
        "fp_min": round(limites.fp_min, 3),
        "thd_v_max_pct": round(limites.thd_v_max_pct, 2),
        "thd_i_max_pct": round(limites.thd_i_max_pct, 2),
        "assimetria_v_max_pct": round(limites.assimetria_v_max_pct, 2),
    }


def _registrar_ocorrencia_evento(
    abertos: dict[tuple[str, str], dict[str, Any]],
    fechados: list[dict[str, Any]],
    *,
    parametro: str,
    tipo: str,
    fase: str | None,
    descricao: str,
    unidade: str,
    limite_texto: str,
    ts: datetime,
    valor: float,
    extremo_modo: str,
) -> None:
    """Agrupa violações consecutivas do mesmo tipo em intervalos de evento."""
    chave = (parametro, tipo)
    atual = abertos.get(chave)

    if atual is not None:
        gap = (ts - atual["_ultimo_ts"]).total_seconds()
        if gap <= GAP_AGRUPAMENTO_EVENTO_SEG:
            atual["_ultimo_ts"] = ts
            atual["ocorrencias"] += 1
            if extremo_modo == "min":
                atual["valor_extremo"] = min(atual["valor_extremo"], valor)
            else:
                atual["valor_extremo"] = max(atual["valor_extremo"], valor)
            return
        fechados.append(_finalizar_evento(atual))

    abertos[chave] = {
        "parametro": parametro,
        "tipo": tipo,
        "fase": fase,
        "descricao": descricao,
        "unidade": unidade,
        "limite": limite_texto,
        "_inicio_ts": ts,
        "_ultimo_ts": ts,
        "ocorrencias": 1,
        "valor_extremo": valor,
    }


def _finalizar_evento(ev: dict[str, Any]) -> dict[str, Any]:
    inicio_ts: datetime = ev["_inicio_ts"].astimezone(dt_timezone.utc)
    fim_ts: datetime = ev["_ultimo_ts"].astimezone(dt_timezone.utc)
    duracao = max(1.0, (fim_ts - inicio_ts).total_seconds() + 1.0)
    return {
        "parametro": ev["parametro"],
        "tipo": ev["tipo"],
        "fase": ev["fase"],
        "descricao": ev["descricao"],
        "inicio": inicio_ts.strftime("%Y-%m-%dT%H:%M:%SZ"),
        "fim": fim_ts.strftime("%Y-%m-%dT%H:%M:%SZ"),
        "duracao_segundos": round(duracao, 1),
        "ocorrencias": ev["ocorrencias"],
        "valor_extremo": round(float(ev["valor_extremo"]), 3),
        "unidade": ev["unidade"],
        "limite": ev["limite"],
    }


def analisar_conformidade(
    dispositivo: Dispositivo,
    inicio: datetime,
    fim: datetime,
) -> dict[str, Any]:
    """Executa o diagnóstico completo de conformidade do período especificado."""
    limites = obter_ou_criar_limites(dispositivo)
    limites_dict = _limites_snapshot(dispositivo, limites)

    v_min = limites.tensao_min_v
    v_max = limites.tensao_max_v
    f_min = limites.frequencia_min_hz
    f_max = limites.frequencia_max_hz
    fp_min = limites.fp_min
    thd_v_max = limites.thd_v_max_pct
    thd_i_max = limites.thd_i_max_pct
    assim_v_max = limites.assimetria_v_max_pct

    qs = Medicao.objects.filter(
        dispositivo=dispositivo,
        timestamp__gte=inicio,
        timestamp__lte=fim,
    )

    q_va = Q(v_a_rms__lt=v_min) | Q(v_a_rms__gt=v_max)
    q_vb = Q(v_b_rms__lt=v_min) | Q(v_b_rms__gt=v_max)
    q_vc = Q(v_c_rms__lt=v_min) | Q(v_c_rms__gt=v_max)
    q_freq = Q(frequencia_hz__lt=f_min) | Q(frequencia_hz__gt=f_max)
    q_fp = Q(s_total_kva__gte=MIN_S_TOTAL_KVA_PARA_FP, fp_total__lt=fp_min)
    q_thd_va = Q(thd_v_a_pct__gt=thd_v_max)
    q_thd_vb = Q(thd_v_b_pct__gt=thd_v_max)
    q_thd_vc = Q(thd_v_c_pct__gt=thd_v_max)
    q_thd_ia = Q(i_a_rms__gte=MIN_I_RMS_PARA_THD_I, thd_i_a_pct__gt=thd_i_max)
    q_thd_ib = Q(i_b_rms__gte=MIN_I_RMS_PARA_THD_I, thd_i_b_pct__gt=thd_i_max)
    q_thd_ic = Q(i_c_rms__gte=MIN_I_RMS_PARA_THD_I, thd_i_c_pct__gt=thd_i_max)
    q_assim_v = Q(assimetria_v_pct__gt=assim_v_max)

    agg = qs.aggregate(
        total=Count("id"),
        # Estatísticas básicas
        freq_min=Min("frequencia_hz"), freq_avg=Avg("frequencia_hz"), freq_max=Max("frequencia_hz"),
        va_min=Min("v_a_rms"), va_avg=Avg("v_a_rms"), va_max=Max("v_a_rms"),
        vb_min=Min("v_b_rms"), vb_avg=Avg("v_b_rms"), vb_max=Max("v_b_rms"),
        vc_min=Min("v_c_rms"), vc_avg=Avg("v_c_rms"), vc_max=Max("v_c_rms"),
        ia_min=Min("i_a_rms"), ia_avg=Avg("i_a_rms"), ia_max=Max("i_a_rms"),
        ib_min=Min("i_b_rms"), ib_avg=Avg("i_b_rms"), ib_max=Max("i_b_rms"),
        ic_min=Min("i_c_rms"), ic_avg=Avg("i_c_rms"), ic_max=Max("i_c_rms"),
        in_min=Min("i_n_rms"), in_avg=Avg("i_n_rms"), in_max=Max("i_n_rms"),
        pt_min=Min("p_total_kw"), pt_avg=Avg("p_total_kw"), pt_max=Max("p_total_kw"),
        qt_min=Min("q_total_kvar"), qt_avg=Avg("q_total_kvar"), qt_max=Max("q_total_kvar"),
        st_min=Min("s_total_kva"), st_avg=Avg("s_total_kva"), st_max=Max("s_total_kva"),
        fp_min_v=Min("fp_total"), fp_avg=Avg("fp_total"), fp_max=Max("fp_total"),
        thd_va_min=Min("thd_v_a_pct"), thd_va_avg=Avg("thd_v_a_pct"), thd_va_max=Max("thd_v_a_pct"),
        thd_vb_min=Min("thd_v_b_pct"), thd_vb_avg=Avg("thd_v_b_pct"), thd_vb_max=Max("thd_v_b_pct"),
        thd_vc_min=Min("thd_v_c_pct"), thd_vc_avg=Avg("thd_v_c_pct"), thd_vc_max=Max("thd_v_c_pct"),
        thd_ia_min=Min("thd_i_a_pct"), thd_ia_avg=Avg("thd_i_a_pct"), thd_ia_max=Max("thd_i_a_pct"),
        thd_ib_min=Min("thd_i_b_pct"), thd_ib_avg=Avg("thd_i_b_pct"), thd_ib_max=Max("thd_i_b_pct"),
        thd_ic_min=Min("thd_i_c_pct"), thd_ic_avg=Avg("thd_i_c_pct"), thd_ic_max=Max("thd_i_c_pct"),
        av_min=Min("assimetria_v_pct"), av_avg=Avg("assimetria_v_pct"), av_max=Max("assimetria_v_pct"),
        ai_min=Min("assimetria_i_pct"), ai_avg=Avg("assimetria_i_pct"), ai_max=Max("assimetria_i_pct"),
        # Contagens exatas de violação por critério (executadas no SQL)
        viol_va=Count("id", filter=q_va),
        viol_vb=Count("id", filter=q_vb),
        viol_vc=Count("id", filter=q_vc),
        viol_freq=Count("id", filter=q_freq),
        viol_fp=Count("id", filter=q_fp),
        viol_thd_va=Count("id", filter=q_thd_va),
        viol_thd_vb=Count("id", filter=q_thd_vb),
        viol_thd_vc=Count("id", filter=q_thd_vc),
        viol_thd_ia=Count("id", filter=q_thd_ia),
        viol_thd_ib=Count("id", filter=q_thd_ib),
        viol_thd_ic=Count("id", filter=q_thd_ic),
        viol_assim_v=Count("id", filter=q_assim_v),
    )

    total = int(agg["total"] or 0)
    if total == 0:
        return {
            "device_id": dispositivo.device_id,
            "dispositivo_nome": dispositivo.nome,
            "inicio": inicio.strftime("%Y-%m-%dT%H:%M:%SZ"),
            "fim": fim.strftime("%Y-%m-%dT%H:%M:%SZ"),
            "status": "sem_dados",
            "conforme": False,
            "total_medicoes": 0,
            "limites_aplicados": limites_dict,
            "estatisticas": {},
            "indicadores": [],
            "total_eventos": 0,
            "eventos_truncados": False,
            "eventos": [],
        }

    def _stat(prefix: str, digits: int = 3, min_key: str | None = None) -> dict[str, float | None]:
        return {
            "min": _r(agg[min_key or f"{prefix}_min"], digits),
            "media": _r(agg[f"{prefix}_avg"], digits),
            "max": _r(agg[f"{prefix}_max"], digits),
        }

    estatisticas = {
        "frequencia_hz": _stat("freq", 3),
        "tensao_v": {
            "a": _stat("va", 2),
            "b": _stat("vb", 2),
            "c": _stat("vc", 2),
        },
        "corrente_a": {
            "a": _stat("ia", 3),
            "b": _stat("ib", 3),
            "c": _stat("ic", 3),
            "neutro": _stat("in", 3),
        },
        "potencia": {
            "p_total_kw": _stat("pt", 4),
            "q_total_kvar": _stat("qt", 4),
            "s_total_kva": _stat("st", 4),
            "fp_total": _stat("fp", 3, min_key="fp_min_v"),
        },
        "thd_v_pct": {
            "a": _stat("thd_va", 2),
            "b": _stat("thd_vb", 2),
            "c": _stat("thd_vc", 2),
        },
        "thd_i_pct": {
            "a": _stat("thd_ia", 2),
            "b": _stat("thd_ib", 2),
            "c": _stat("thd_ic", 2),
        },
        "assimetria_pct": {
            "tensao": _stat("av", 2),
            "corrente": _stat("ai", 2),
        },
    }

    def _indicador(
        parametro: str,
        nome: str,
        unidade: str,
        limite_texto: str,
        vmin: float | None,
        vmed: float | None,
        vmax: float | None,
        amostras_fora: int,
        digits: int = 2,
    ) -> dict[str, Any]:
        fora = int(amostras_fora or 0)
        return {
            "parametro": parametro,
            "nome": nome,
            "unidade": unidade,
            "limite_texto": limite_texto,
            "valor_min": _r(vmin, digits),
            "valor_medio": _r(vmed, digits),
            "valor_max": _r(vmax, digits),
            "amostras_fora": fora,
            "percentual_fora": round((fora / total) * 100.0, 2),
            "conforme": fora == 0,
        }

    faixa_v = f"{v_min:.1f} a {v_max:.1f} V"
    faixa_f = f"{f_min:.2f} a {f_max:.2f} Hz"

    indicadores = [
        _indicador("v_a_rms", "Tensão Fase A", "V", faixa_v, agg["va_min"], agg["va_avg"], agg["va_max"], agg["viol_va"], 2),
        _indicador("v_b_rms", "Tensão Fase B", "V", faixa_v, agg["vb_min"], agg["vb_avg"], agg["vb_max"], agg["viol_vb"], 2),
        _indicador("v_c_rms", "Tensão Fase C", "V", faixa_v, agg["vc_min"], agg["vc_avg"], agg["vc_max"], agg["viol_vc"], 2),
        _indicador("frequencia_hz", "Frequência da Rede", "Hz", faixa_f, agg["freq_min"], agg["freq_avg"], agg["freq_max"], agg["viol_freq"], 3),
        _indicador("fp_total", "Fator de Potência Total", "", f">= {fp_min:.2f}", agg["fp_min_v"], agg["fp_avg"], agg["fp_max"], agg["viol_fp"], 3),
        _indicador("thd_v_a_pct", "THD Tensão Fase A", "%", f"<= {thd_v_max:.1f}%", agg["thd_va_min"], agg["thd_va_avg"], agg["thd_va_max"], agg["viol_thd_va"], 2),
        _indicador("thd_v_b_pct", "THD Tensão Fase B", "%", f"<= {thd_v_max:.1f}%", agg["thd_vb_min"], agg["thd_vb_avg"], agg["thd_vb_max"], agg["viol_thd_vb"], 2),
        _indicador("thd_v_c_pct", "THD Tensão Fase C", "%", f"<= {thd_v_max:.1f}%", agg["thd_vc_min"], agg["thd_vc_avg"], agg["thd_vc_max"], agg["viol_thd_vc"], 2),
        _indicador("thd_i_a_pct", "THD Corrente Fase A", "%", f"<= {thd_i_max:.1f}%", agg["thd_ia_min"], agg["thd_ia_avg"], agg["thd_ia_max"], agg["viol_thd_ia"], 2),
        _indicador("thd_i_b_pct", "THD Corrente Fase B", "%", f"<= {thd_i_max:.1f}%", agg["thd_ib_min"], agg["thd_ib_avg"], agg["thd_ib_max"], agg["viol_thd_ib"], 2),
        _indicador("thd_i_c_pct", "THD Corrente Fase C", "%", f"<= {thd_i_max:.1f}%", agg["thd_ic_min"], agg["thd_ic_avg"], agg["thd_ic_max"], agg["viol_thd_ic"], 2),
        _indicador("assimetria_v_pct", "Assimetria de Tensão", "%", f"<= {assim_v_max:.1f}%", agg["av_min"], agg["av_avg"], agg["av_max"], agg["viol_assim_v"], 2),
    ]

    conforme_geral = all(ind["conforme"] for ind in indicadores)

    eventos: list[dict[str, Any]] = []
    eventos_truncados = False

    if not conforme_geral:
        q_qualquer = (
            q_va | q_vb | q_vc | q_freq | q_fp
            | q_thd_va | q_thd_vb | q_thd_vc
            | q_thd_ia | q_thd_ib | q_thd_ic | q_assim_v
        )
        viol_rows = list(
            qs.filter(q_qualquer)
            .order_by("timestamp")
            .values(
                "timestamp",
                "frequencia_hz",
                "v_a_rms", "v_b_rms", "v_c_rms",
                "i_a_rms", "i_b_rms", "i_c_rms",
                "s_total_kva", "fp_total",
                "thd_v_a_pct", "thd_v_b_pct", "thd_v_c_pct",
                "thd_i_a_pct", "thd_i_b_pct", "thd_i_c_pct",
                "assimetria_v_pct",
            )[: MAX_LINHAS_VIOLACAO + 1]
        )
        if len(viol_rows) > MAX_LINHAS_VIOLACAO:
            eventos_truncados = True
            viol_rows = viol_rows[:MAX_LINHAS_VIOLACAO]

        abertos: dict[tuple[str, str], dict[str, Any]] = {}
        fechados: list[dict[str, Any]] = []

        for row in viol_rows:
            ts = row["timestamp"]
            for fase_code, col in (("A", "v_a_rms"), ("B", "v_b_rms"), ("C", "v_c_rms")):
                val = float(row[col])
                if val < v_min:
                    _registrar_ocorrencia_evento(
                        abertos, fechados,
                        parametro=col, tipo="subtensao", fase=fase_code,
                        descricao=f"Subtensão na Fase {fase_code}",
                        unidade="V", limite_texto=f">= {v_min:.1f} V",
                        ts=ts, valor=val, extremo_modo="min",
                    )
                elif val > v_max:
                    _registrar_ocorrencia_evento(
                        abertos, fechados,
                        parametro=col, tipo="sobretensao", fase=fase_code,
                        descricao=f"Sobretensão na Fase {fase_code}",
                        unidade="V", limite_texto=f"<= {v_max:.1f} V",
                        ts=ts, valor=val, extremo_modo="max",
                    )

            freq = float(row["frequencia_hz"])
            if freq < f_min:
                _registrar_ocorrencia_evento(
                    abertos, fechados,
                    parametro="frequencia_hz", tipo="subfrequencia", fase=None,
                    descricao="Frequência abaixo da faixa",
                    unidade="Hz", limite_texto=f">= {f_min:.2f} Hz",
                    ts=ts, valor=freq, extremo_modo="min",
                )
            elif freq > f_max:
                _registrar_ocorrencia_evento(
                    abertos, fechados,
                    parametro="frequencia_hz", tipo="sobrefrequencia", fase=None,
                    descricao="Frequência acima da faixa",
                    unidade="Hz", limite_texto=f"<= {f_max:.2f} Hz",
                    ts=ts, valor=freq, extremo_modo="max",
                )

            if float(row["s_total_kva"]) >= MIN_S_TOTAL_KVA_PARA_FP and float(row["fp_total"]) < fp_min:
                _registrar_ocorrencia_evento(
                    abertos, fechados,
                    parametro="fp_total", tipo="fp_baixo", fase=None,
                    descricao="Fator de potência abaixo do mínimo",
                    unidade="", limite_texto=f">= {fp_min:.2f}",
                    ts=ts, valor=float(row["fp_total"]), extremo_modo="min",
                )

            for fase_code, col in (("A", "thd_v_a_pct"), ("B", "thd_v_b_pct"), ("C", "thd_v_c_pct")):
                val = float(row[col])
                if val > thd_v_max:
                    _registrar_ocorrencia_evento(
                        abertos, fechados,
                        parametro=col, tipo="thd_v_alto", fase=fase_code,
                        descricao=f"THD de tensão elevado na Fase {fase_code}",
                        unidade="%", limite_texto=f"<= {thd_v_max:.1f}%",
                        ts=ts, valor=val, extremo_modo="max",
                    )

            for fase_code, icol, tcol in (
                ("A", "i_a_rms", "thd_i_a_pct"),
                ("B", "i_b_rms", "thd_i_b_pct"),
                ("C", "i_c_rms", "thd_i_c_pct"),
            ):
                if float(row[icol]) >= MIN_I_RMS_PARA_THD_I and float(row[tcol]) > thd_i_max:
                    _registrar_ocorrencia_evento(
                        abertos, fechados,
                        parametro=tcol, tipo="thd_i_alto", fase=fase_code,
                        descricao=f"THD de corrente elevado na Fase {fase_code}",
                        unidade="%", limite_texto=f"<= {thd_i_max:.1f}%",
                        ts=ts, valor=float(row[tcol]), extremo_modo="max",
                    )

            if float(row["assimetria_v_pct"]) > assim_v_max:
                _registrar_ocorrencia_evento(
                    abertos, fechados,
                    parametro="assimetria_v_pct", tipo="assimetria_v_alta", fase=None,
                    descricao="Assimetria de tensão acima do limite",
                    unidade="%", limite_texto=f"<= {assim_v_max:.1f}%",
                    ts=ts, valor=float(row["assimetria_v_pct"]), extremo_modo="max",
                )

        for ev in abertos.values():
            fechados.append(_finalizar_evento(ev))

        fechados.sort(key=lambda e: e["inicio"])
        if len(fechados) > MAX_EVENTOS_RETORNADOS:
            eventos_truncados = True
            eventos = fechados[:MAX_EVENTOS_RETORNADOS]
        else:
            eventos = fechados

    return {
        "device_id": dispositivo.device_id,
        "dispositivo_nome": dispositivo.nome,
        "inicio": inicio.strftime("%Y-%m-%dT%H:%M:%SZ"),
        "fim": fim.strftime("%Y-%m-%dT%H:%M:%SZ"),
        "status": "conforme" if conforme_geral else "nao_conforme",
        "conforme": conforme_geral,
        "total_medicoes": total,
        "limites_aplicados": limites_dict,
        "estatisticas": estatisticas,
        "indicadores": indicadores,
        "total_eventos": len(eventos),
        "eventos_truncados": eventos_truncados,
        "eventos": eventos,
    }
