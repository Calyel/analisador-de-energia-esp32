"""Registro dos modelos QEE no painel administrativo do Django."""

from __future__ import annotations

from django.contrib import admin

from .models import Dispositivo, LimiteReferencia, Medicao, Relatorio


class LimiteReferenciaInline(admin.StackedInline):
    model = LimiteReferencia
    can_delete = False
    extra = 0


@admin.register(Dispositivo)
class DispositivoAdmin(admin.ModelAdmin):
    list_display = (
        "device_id",
        "nome",
        "tensao_nominal_v",
        "frequencia_nominal_hz",
        "ativo",
        "criado_em",
    )
    list_filter = ("ativo",)
    search_fields = ("device_id", "nome")
    readonly_fields = ("criado_em",)
    inlines = [LimiteReferenciaInline]


@admin.register(Medicao)
class MedicaoAdmin(admin.ModelAdmin):
    list_display = (
        "timestamp",
        "dispositivo",
        "frequencia_hz",
        "v_a_rms",
        "v_b_rms",
        "v_c_rms",
        "i_n_rms",
        "p_total_kw",
        "fp_total",
        "assimetria_v_pct",
    )
    list_filter = ("dispositivo", "origem_neutro")
    date_hierarchy = "timestamp"
    readonly_fields = ("recebido_em",)
    list_select_related = ("dispositivo",)


@admin.register(LimiteReferencia)
class LimiteReferenciaAdmin(admin.ModelAdmin):
    list_display = (
        "dispositivo",
        "v_tol_pct",
        "freq_tol_hz",
        "fp_min",
        "thd_v_max_pct",
        "thd_i_max_pct",
        "assimetria_v_max_pct",
        "atualizado_em",
    )
    readonly_fields = ("atualizado_em",)
    list_select_related = ("dispositivo",)


@admin.register(Relatorio)
class RelatorioAdmin(admin.ModelAdmin):
    list_display = (
        "id",
        "dispositivo",
        "formato",
        "conforme",
        "inicio",
        "fim",
        "criado_em",
    )
    list_filter = ("formato", "conforme", "dispositivo")
    readonly_fields = ("criado_em", "resumo_json")
    list_select_related = ("dispositivo",)
