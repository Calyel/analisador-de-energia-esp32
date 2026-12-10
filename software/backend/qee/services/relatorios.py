"""Serviço de geração automática de relatórios de conformidade em PDF e CSV."""

from __future__ import annotations

import csv
import io
from datetime import datetime, timezone as dt_timezone
from typing import Any

from django.core.files.base import ContentFile
from django.utils import timezone
from reportlab.lib import colors
from reportlab.lib.pagesizes import A4
from reportlab.lib.styles import ParagraphStyle, getSampleStyleSheet
from reportlab.lib.units import mm
from reportlab.platypus import Paragraph, SimpleDocTemplate, Spacer, Table, TableStyle

from qee.models import Dispositivo, Medicao, Relatorio
from qee.services.conformidade import analisar_conformidade

CSV_COLUNAS = [
    "timestamp_utc",
    "frequencia_hz",
    "v_a_rms", "i_a_rms", "p_a_kw", "q_a_kvar", "s_a_kva", "fp_a", "thd_v_a_pct", "thd_i_a_pct", "angulo_v_a_deg", "angulo_i_a_deg",
    "v_b_rms", "i_b_rms", "p_b_kw", "q_b_kvar", "s_b_kva", "fp_b", "thd_v_b_pct", "thd_i_b_pct", "angulo_v_b_deg", "angulo_i_b_deg",
    "v_c_rms", "i_c_rms", "p_c_kw", "q_c_kvar", "s_c_kva", "fp_c", "thd_v_c_pct", "thd_i_c_pct", "angulo_v_c_deg", "angulo_i_c_deg",
    "i_n_rms", "origem_neutro", "v_pe_rms", "i_pe_rms",
    "p_total_kw", "q_total_kvar", "s_total_kva", "fp_total",
    "assimetria_v_pct", "assimetria_i_pct",
]


def _fmt_num(val: float | None, digits: int = 2) -> str:
    if val is None:
        return "—"
    return f"{val:.{digits}f}"


def _gerar_csv_bytes(dispositivo: Dispositivo, inicio: datetime, fim: datetime) -> bytes:
    """Exporta todas as medições do período em CSV UTF-8 (com BOM para Excel)."""
    buf = io.StringIO()
    writer = csv.writer(buf, delimiter=";")
    writer.writerow(CSV_COLUNAS)

    qs = (
        Medicao.objects.filter(
            dispositivo=dispositivo,
            timestamp__gte=inicio,
            timestamp__lte=fim,
        )
        .order_by("timestamp")
        .values("timestamp", *CSV_COLUNAS[1:])
    )

    for row in qs.iterator(chunk_size=1000):
        ts_str = row["timestamp"].astimezone(dt_timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
        writer.writerow([ts_str] + [row[col] if row[col] is not None else "" for col in CSV_COLUNAS[1:]])

    return ("\ufeff" + buf.getvalue()).encode("utf-8")


def _gerar_pdf_bytes(resumo: dict[str, Any]) -> bytes:
    """Gera relatório técnico em PDF usando ReportLab."""
    buffer = io.BytesIO()
    doc = SimpleDocTemplate(
        buffer,
        pagesize=A4,
        leftMargin=16 * mm,
        rightMargin=16 * mm,
        topMargin=16 * mm,
        bottomMargin=16 * mm,
        title=f"Relatório QEE — {resumo['device_id']}",
    )

    styles = getSampleStyleSheet()
    cor_primaria = colors.HexColor("#0f172a")
    cor_destaque = colors.HexColor("#0284c7")
    cor_cinza_borda = colors.HexColor("#cbd5e1")
    cor_fundo_zebra = colors.HexColor("#f8fafc")

    status = resumo["status"]
    if status == "conforme":
        status_label = "CONFORME"
        cor_status_bg = colors.HexColor("#dcfce7")
        cor_status_fg = colors.HexColor("#166534")
    elif status == "nao_conforme":
        status_label = "FORA DA FAIXA"
        cor_status_bg = colors.HexColor("#fee2e2")
        cor_status_fg = colors.HexColor("#991b1b")
    else:
        status_label = "SEM DADOS NO PERÍODO"
        cor_status_bg = colors.HexColor("#e2e8f0")
        cor_status_fg = colors.HexColor("#334155")

    style_titulo = ParagraphStyle(
        "QeeTitulo",
        parent=styles["Heading1"],
        fontName="Helvetica-Bold",
        fontSize=15,
        leading=19,
        textColor=cor_primaria,
        spaceAfter=4,
    )
    style_subtitulo = ParagraphStyle(
        "QeeSubtitulo",
        parent=styles["Normal"],
        fontName="Helvetica",
        fontSize=9,
        textColor=colors.HexColor("#475569"),
        spaceAfter=10,
    )
    style_secao = ParagraphStyle(
        "QeeSecao",
        parent=styles["Heading2"],
        fontName="Helvetica-Bold",
        fontSize=11,
        leading=14,
        textColor=cor_destaque,
        spaceBefore=10,
        spaceAfter=6,
    )
    style_corpo = ParagraphStyle(
        "QeeCorpo",
        parent=styles["Normal"],
        fontName="Helvetica",
        fontSize=8.5,
        leading=12,
        textColor=cor_primaria,
    )

    elementos: list[Any] = []
    gerado_em = timezone.now().astimezone(dt_timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC")

    elementos.append(Paragraph("RELATÓRIO DE QUALIDADE DE ENERGIA ELÉTRICA (QEE)", style_titulo))
    elementos.append(
        Paragraph(
            f"Dispositivo: <b>{resumo['dispositivo_nome']}</b> ({resumo['device_id']}) "
            f"&nbsp;|&nbsp; Gerado em: {gerado_em}",
            style_subtitulo,
        )
    )

    # Cartão de resumo e veredito
    lim = resumo["limites_aplicados"]
    cabecalho_data = [
        ["Período analisado (UTC)", f"{resumo['inicio']}  até  {resumo['fim']}", "Status Geral"],
        [
            "Total de medições",
            f"{resumo['total_medicoes']} amostras",
            status_label,
        ],
        [
            "Referência nominal",
            f"Vnom = {lim['tensao_nominal_v']:.1f} V (±{lim['v_tol_pct']:.1f}%)  |  "
            f"fnom = {lim['frequencia_nominal_hz']:.1f} Hz (±{lim['freq_tol_hz']:.2f} Hz)",
            f"Eventos: {resumo['total_eventos']}",
        ],
    ]
    tabela_cab = Table(cabecalho_data, colWidths=[42 * mm, 92 * mm, 44 * mm])
    tabela_cab.setStyle(
        TableStyle(
            [
                ("FONTNAME", (0, 0), (0, -1), "Helvetica-Bold"),
                ("FONTNAME", (2, 0), (2, 1), "Helvetica-Bold"),
                ("FONTSIZE", (0, 0), (-1, -1), 8.5),
                ("ALIGN", (2, 0), (2, -1), "CENTER"),
                ("VALIGN", (0, 0), (-1, -1), "MIDDLE"),
                ("BACKGROUND", (0, 0), (1, -1), cor_fundo_zebra),
                ("BACKGROUND", (2, 0), (2, 0), cor_primaria),
                ("TEXTCOLOR", (2, 0), (2, 0), colors.white),
                ("BACKGROUND", (2, 1), (2, 1), cor_status_bg),
                ("TEXTCOLOR", (2, 1), (2, 1), cor_status_fg),
                ("BACKGROUND", (2, 2), (2, 2), cor_fundo_zebra),
                ("GRID", (0, 0), (-1, -1), 0.5, cor_cinza_borda),
                ("TOPPADDING", (0, 0), (-1, -1), 5),
                ("BOTTOMPADDING", (0, 0), (-1, -1), 5),
            ]
        )
    )
    elementos.append(tabela_cab)
    elementos.append(Spacer(1, 6))

    if resumo["total_medicoes"] == 0:
        elementos.append(
            Paragraph(
                "Não foram encontradas medições registradas para o dispositivo no intervalo informado.",
                style_corpo,
            )
        )
    else:
        # 1. Análise de Conformidade
        elementos.append(Paragraph("1. Análise de Conformidade vs. Limites de Referência", style_secao))
        rows_ind = [["Indicador", "Faixa / Limite", "Mín", "Média", "Máx", "% Fora", "Status"]]
        style_ind_cmds: list[Any] = [
            ("BACKGROUND", (0, 0), (-1, 0), cor_primaria),
            ("TEXTCOLOR", (0, 0), (-1, 0), colors.white),
            ("FONTNAME", (0, 0), (-1, 0), "Helvetica-Bold"),
            ("FONTSIZE", (0, 0), (-1, -1), 8),
            ("ALIGN", (2, 0), (-1, -1), "CENTER"),
            ("VALIGN", (0, 0), (-1, -1), "MIDDLE"),
            ("GRID", (0, 0), (-1, -1), 0.4, cor_cinza_borda),
            ("TOPPADDING", (0, 0), (-1, -1), 4),
            ("BOTTOMPADDING", (0, 0), (-1, -1), 4),
        ]

        for idx, ind in enumerate(resumo["indicadores"], start=1):
            unidade = f" {ind['unidade']}" if ind["unidade"] else ""
            digits = 3 if ind["parametro"] in {"frequencia_hz", "fp_total"} else 2
            ok = ind["conforme"]
            rows_ind.append(
                [
                    ind["nome"],
                    ind["limite_texto"],
                    f"{_fmt_num(ind['valor_min'], digits)}{unidade}",
                    f"{_fmt_num(ind['valor_medio'], digits)}{unidade}",
                    f"{_fmt_num(ind['valor_max'], digits)}{unidade}",
                    f"{ind['percentual_fora']:.2f}%",
                    "Conforme" if ok else "Fora da faixa",
                ]
            )
            if idx % 2 == 0:
                style_ind_cmds.append(("BACKGROUND", (0, idx), (5, idx), cor_fundo_zebra))
            style_ind_cmds.append(
                (
                    "BACKGROUND",
                    (6, idx),
                    (6, idx),
                    colors.HexColor("#dcfce7") if ok else colors.HexColor("#fee2e2"),
                )
            )
            style_ind_cmds.append(
                (
                    "TEXTCOLOR",
                    (6, idx),
                    (6, idx),
                    colors.HexColor("#166534") if ok else colors.HexColor("#991b1b"),
                )
            )
            style_ind_cmds.append(("FONTNAME", (6, idx), (6, idx), "Helvetica-Bold"))

        tab_ind = Table(rows_ind, colWidths=[42 * mm, 30 * mm, 21 * mm, 21 * mm, 21 * mm, 18 * mm, 25 * mm])
        tab_ind.setStyle(TableStyle(style_ind_cmds))
        elementos.append(tab_ind)

        # 2. Resumo Estatístico de Correntes, Potências e Assimetria
        elementos.append(Paragraph("2. Resumo Estatístico — Correntes, Potências e Assimetria", style_secao))
        est = resumo["estatisticas"]
        rows_est = [
            ["Grandeza", "Unidade", "Mínimo", "Média", "Máximo"],
            ["Corrente Fase A (Ia)", "A", _fmt_num(est["corrente_a"]["a"]["min"], 3), _fmt_num(est["corrente_a"]["a"]["media"], 3), _fmt_num(est["corrente_a"]["a"]["max"], 3)],
            ["Corrente Fase B (Ib)", "A", _fmt_num(est["corrente_a"]["b"]["min"], 3), _fmt_num(est["corrente_a"]["b"]["media"], 3), _fmt_num(est["corrente_a"]["b"]["max"], 3)],
            ["Corrente Fase C (Ic)", "A", _fmt_num(est["corrente_a"]["c"]["min"], 3), _fmt_num(est["corrente_a"]["c"]["media"], 3), _fmt_num(est["corrente_a"]["c"]["max"], 3)],
            ["Corrente Neutro (In — Kirchhoff)", "A", _fmt_num(est["corrente_a"]["neutro"]["min"], 3), _fmt_num(est["corrente_a"]["neutro"]["media"], 3), _fmt_num(est["corrente_a"]["neutro"]["max"], 3)],
            ["Potência Ativa Total (P)", "kW", _fmt_num(est["potencia"]["p_total_kw"]["min"], 4), _fmt_num(est["potencia"]["p_total_kw"]["media"], 4), _fmt_num(est["potencia"]["p_total_kw"]["max"], 4)],
            ["Potência Reativa Total (Q)", "kVAR", _fmt_num(est["potencia"]["q_total_kvar"]["min"], 4), _fmt_num(est["potencia"]["q_total_kvar"]["media"], 4), _fmt_num(est["potencia"]["q_total_kvar"]["max"], 4)],
            ["Potência Aparente Total (S)", "kVA", _fmt_num(est["potencia"]["s_total_kva"]["min"], 4), _fmt_num(est["potencia"]["s_total_kva"]["media"], 4), _fmt_num(est["potencia"]["s_total_kva"]["max"], 4)],
            ["Assimetria de Corrente", "%", _fmt_num(est["assimetria_pct"]["corrente"]["min"], 2), _fmt_num(est["assimetria_pct"]["corrente"]["media"], 2), _fmt_num(est["assimetria_pct"]["corrente"]["max"], 2)],
        ]
        tab_est = Table(rows_est, colWidths=[68 * mm, 20 * mm, 30 * mm, 30 * mm, 30 * mm])
        tab_est.setStyle(
            TableStyle(
                [
                    ("BACKGROUND", (0, 0), (-1, 0), cor_primaria),
                    ("TEXTCOLOR", (0, 0), (-1, 0), colors.white),
                    ("FONTNAME", (0, 0), (-1, 0), "Helvetica-Bold"),
                    ("FONTSIZE", (0, 0), (-1, -1), 8),
                    ("ALIGN", (1, 0), (-1, -1), "CENTER"),
                    ("ROWBACKGROUNDS", (0, 1), (-1, -1), [colors.white, cor_fundo_zebra]),
                    ("GRID", (0, 0), (-1, -1), 0.4, cor_cinza_borda),
                    ("TOPPADDING", (0, 0), (-1, -1), 4),
                    ("BOTTOMPADDING", (0, 0), (-1, -1), 4),
                ]
            )
        )
        elementos.append(tab_est)

        # 3. Eventos / Violações
        elementos.append(Paragraph("3. Eventos e Violações Detectadas no Período", style_secao))
        eventos = resumo["eventos"]
        if not eventos:
            elementos.append(
                Paragraph(
                    "Nenhuma violação de limites de referência foi registrada no período analisado.",
                    style_corpo,
                )
            )
        else:
            rows_ev = [["Evento", "Início (UTC)", "Fim (UTC)", "Dur. (s)", "Pico", "Limite"]]
            for ev in eventos[:40]:
                unidade = f" {ev['unidade']}" if ev["unidade"] else ""
                rows_ev.append(
                    [
                        ev["descricao"],
                        ev["inicio"].replace("T", " ").replace("Z", ""),
                        ev["fim"].replace("T", " ").replace("Z", ""),
                        f"{ev['duracao_segundos']:.0f}",
                        f"{ev['valor_extremo']:.2f}{unidade}",
                        ev["limite"],
                    ]
                )
            tab_ev = Table(rows_ev, colWidths=[48 * mm, 34 * mm, 34 * mm, 16 * mm, 22 * mm, 24 * mm])
            tab_ev.setStyle(
                TableStyle(
                    [
                        ("BACKGROUND", (0, 0), (-1, 0), cor_primaria),
                        ("TEXTCOLOR", (0, 0), (-1, 0), colors.white),
                        ("FONTNAME", (0, 0), (-1, 0), "Helvetica-Bold"),
                        ("FONTSIZE", (0, 0), (-1, -1), 7.5),
                        ("ALIGN", (1, 0), (-1, -1), "CENTER"),
                        ("ROWBACKGROUNDS", (0, 1), (-1, -1), [colors.white, cor_fundo_zebra]),
                        ("GRID", (0, 0), (-1, -1), 0.4, cor_cinza_borda),
                        ("TOPPADDING", (0, 0), (-1, -1), 3.5),
                        ("BOTTOMPADDING", (0, 0), (-1, -1), 3.5),
                    ]
                )
            )
            elementos.append(tab_ev)
            if len(eventos) > 40 or resumo["eventos_truncados"]:
                elementos.append(Spacer(1, 4))
                elementos.append(
                    Paragraph(
                        f"Nota: exibindo até 40 eventos de um total de {resumo['total_eventos']} eventos agrupados.",
                        style_subtitulo,
                    )
                )

    # 4. Notas Metodológicas
    elementos.append(Paragraph("4. Notas Técnicas", style_secao))
    elementos.append(
        Paragraph(
            "• Corrente de neutro (In) calculada amostra a amostra pela Lei de Kirchhoff: "
            "iN(t) = -(iA(t) + iB(t) + iC(t)).<br/>"
            "• Grandezas de terra (VN-PE e IPE) não são medidas nesta revisão de hardware "
            "(limitação de 6 canais ADC1 com Wi-Fi no ESP32 clássico) e permanecem nulas no contrato.<br/>"
            "• Potência reativa Q positiva indica carga indutiva; Q negativa indica carga capacitiva.",
            style_corpo,
        )
    )

    doc.build(elementos)
    return buffer.getvalue()


def gerar_relatorio(
    dispositivo: Dispositivo,
    inicio: datetime,
    fim: datetime,
    formato: str,
) -> Relatorio:
    """Executa análise de conformidade, gera arquivo PDF/CSV e persiste o Relatorio."""
    formato_norm = formato.strip().lower()
    if formato_norm not in {Relatorio.FORMATO_PDF, Relatorio.FORMATO_CSV}:
        raise ValueError("Formato de relatório inválido. Use 'pdf' ou 'csv'.")

    resumo = analisar_conformidade(dispositivo, inicio, fim)
    if formato_norm == Relatorio.FORMATO_PDF:
        conteudo = _gerar_pdf_bytes(resumo)
    else:
        conteudo = _gerar_csv_bytes(dispositivo, inicio, fim)

    carimbo = timezone.now().astimezone(dt_timezone.utc).strftime("%Y%m%d_%H%M%S")
    nome_arquivo = f"relatorio_qee_{dispositivo.device_id}_{carimbo}.{formato_norm}"

    relatorio = Relatorio(
        dispositivo=dispositivo,
        inicio=inicio,
        fim=fim,
        formato=formato_norm,
        conforme=bool(resumo["conforme"]),
        resumo_json=resumo,
    )
    relatorio.arquivo.save(nome_arquivo, ContentFile(conteudo), save=False)
    relatorio.save()
    return relatorio
