"""Roteamento raiz do backend QEE."""

from django.contrib import admin
from django.urls import include, path

from qee.views.health import HealthCheckView

admin.site.site_header = "Analisador QEE — Administração"
admin.site.site_title = "Analisador QEE"
admin.site.index_title = "Gerenciamento do Sistema"

urlpatterns = [
    path("admin/", admin.site.urls),
    path("api/health/", HealthCheckView.as_view(), name="api-health"),
    path("api/v1/", include("qee.urls")),
]
