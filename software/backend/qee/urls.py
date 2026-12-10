"""Rotas da API v1 do Analisador QEE (Seção 7.3)."""

from django.urls import path

from qee.views.conformidade import ConformidadeView, LimiteReferenciaView
from qee.views.dispositivo import DispositivoListView
from qee.views.health import HealthCheckView
from qee.views.medicao import (
    MedicaoAtualView,
    MedicaoHistoricoView,
    MedicaoIngestaoView,
)
from qee.views.relatorio import (
    RelatorioDetailView,
    RelatorioDownloadView,
    RelatorioGerarView,
    RelatorioListView,
)

app_name = "qee"

urlpatterns = [
    path("health/", HealthCheckView.as_view(), name="health"),
    path("dispositivos/", DispositivoListView.as_view(), name="dispositivo-list"),
    path("medicoes/", MedicaoIngestaoView.as_view(), name="medicao-ingestao"),
    path("medicoes/atual/", MedicaoAtualView.as_view(), name="medicao-atual"),
    path("medicoes/historico/", MedicaoHistoricoView.as_view(), name="medicao-historico"),
    path("conformidade/", ConformidadeView.as_view(), name="conformidade"),
    path("limites/", LimiteReferenciaView.as_view(), name="limites"),
    path("relatorios/gerar/", RelatorioGerarView.as_view(), name="relatorio-gerar"),
    path("relatorios/", RelatorioListView.as_view(), name="relatorio-list"),
    path("relatorios/<int:relatorio_id>/", RelatorioDetailView.as_view(), name="relatorio-detail"),
    path(
        "relatorios/<int:relatorio_id>/download/",
        RelatorioDownloadView.as_view(),
        name="relatorio-download",
    ),
]
