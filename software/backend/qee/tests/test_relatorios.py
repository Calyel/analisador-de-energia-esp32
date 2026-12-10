"""Testes dos endpoints de geração, listagem, download e remoção de relatórios PDF/CSV."""

from __future__ import annotations

import tempfile
from datetime import datetime, timedelta, timezone as dt_timezone

from django.test import TestCase, override_settings
from rest_framework.test import APIClient

from qee.models import Relatorio
from qee.tests.factories import criar_dispositivo, criar_medicao


class RelatoriosTests(TestCase):
    def setUp(self) -> None:
        self.temp_dir = tempfile.TemporaryDirectory()
        self.media_override = override_settings(MEDIA_ROOT=self.temp_dir.name)
        self.media_override.enable()

        self.client = APIClient()
        self.dispositivo = criar_dispositivo()
        self.t0 = datetime(2026, 12, 9, 16, 0, 0, tzinfo=dt_timezone.utc)
        criar_medicao(self.dispositivo, self.t0)
        criar_medicao(self.dispositivo, self.t0 + timedelta(seconds=1), v_a_rms=102.0)

    def tearDown(self) -> None:
        self.media_override.disable()
        self.temp_dir.cleanup()

    def test_gerar_listar_baixar_e_excluir_pdf(self) -> None:
        resp = self.client.post(
            "/api/v1/relatorios/gerar/",
            {
                "device_id": self.dispositivo.device_id,
                "inicio": "2026-12-09T15:59:00Z",
                "fim": "2026-12-09T16:05:00Z",
                "formato": "pdf",
            },
            format="json",
        )
        self.assertEqual(resp.status_code, 201)
        data = resp.json()
        rel_id = data["id"]
        self.assertEqual(data["formato"], "pdf")
        self.assertFalse(data["conforme"])
        self.assertEqual(data["total_medicoes"], 2)
        self.assertGreaterEqual(data["total_eventos"], 1)
        self.assertIn(f"/api/v1/relatorios/{rel_id}/download/", data["download_url"])

        # Listagem
        resp_list = self.client.get(f"/api/v1/relatorios/?device_id={self.dispositivo.device_id}")
        self.assertEqual(resp_list.status_code, 200)
        self.assertEqual(len(resp_list.json()), 1)

        # Download PDF
        resp_dl = self.client.get(f"/api/v1/relatorios/{rel_id}/download/")
        self.assertEqual(resp_dl.status_code, 200)
        self.assertEqual(resp_dl["Content-Type"], "application/pdf")
        conteudo = b"".join(resp_dl.streaming_content)
        self.assertTrue(conteudo.startswith(b"%PDF-"))
        self.assertGreater(len(conteudo), 1000)

        # Exclusão
        resp_del = self.client.delete(f"/api/v1/relatorios/{rel_id}/")
        self.assertEqual(resp_del.status_code, 204)
        self.assertEqual(Relatorio.objects.count(), 0)

    def test_gerar_e_baixar_csv(self) -> None:
        resp = self.client.post(
            "/api/v1/relatorios/gerar/",
            {
                "device_id": self.dispositivo.device_id,
                "inicio": "2026-12-09T15:59:00Z",
                "fim": "2026-12-09T16:05:00Z",
                "formato": "csv",
            },
            format="json",
        )
        self.assertEqual(resp.status_code, 201)
        rel_id = resp.json()["id"]

        resp_dl = self.client.get(f"/api/v1/relatorios/{rel_id}/download/")
        self.assertEqual(resp_dl.status_code, 200)
        self.assertIn("text/csv", resp_dl["Content-Type"])

        texto = b"".join(resp_dl.streaming_content).decode("utf-8-sig")
        linhas = [linha for linha in texto.splitlines() if linha.strip()]
        self.assertEqual(len(linhas), 3)  # cabeçalho + 2 medições
        self.assertIn("timestamp_utc;frequencia_hz;v_a_rms", linhas[0])
        self.assertIn("102.0", linhas[2])
