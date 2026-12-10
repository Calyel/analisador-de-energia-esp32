"""Testes de ingestão (POST /api/v1/medicoes/), leitura atual, saúde e dispositivos."""

from __future__ import annotations

from datetime import datetime, timedelta, timezone as dt_timezone

from django.core.management import call_command
from django.test import TestCase
from rest_framework.test import APIClient

from qee.cache_forma_onda import limpar_forma_onda, obter_forma_onda
from qee.models import Dispositivo, LimiteReferencia, Medicao
from qee.tests.factories import criar_dispositivo, payload_medicao_exemplo


class IngestaoELeituraAtualTests(TestCase):
    def setUp(self) -> None:
        self.client = APIClient()
        self.dispositivo = criar_dispositivo()
        limpar_forma_onda(self.dispositivo.device_id)

    def tearDown(self) -> None:
        limpar_forma_onda(self.dispositivo.device_id)

    def test_health_check(self) -> None:
        resp = self.client.get("/api/health/")
        self.assertEqual(resp.status_code, 200)
        self.assertEqual(resp.json()["status"], "ok")
        self.assertEqual(resp.json()["database"], "ok")

    def test_listar_dispositivos_nao_expoe_api_key(self) -> None:
        resp = self.client.get("/api/v1/dispositivos/")
        self.assertEqual(resp.status_code, 200)
        data = resp.json()
        self.assertEqual(len(data), 1)
        self.assertEqual(data[0]["device_id"], self.dispositivo.device_id)
        self.assertNotIn("api_key", data[0])

    def test_ingestao_sem_header_retorna_401(self) -> None:
        resp = self.client.post(
            "/api/v1/medicoes/",
            data=payload_medicao_exemplo(),
            format="json",
        )
        self.assertEqual(resp.status_code, 401)
        self.assertEqual(Medicao.objects.count(), 0)

    def test_ingestao_chave_invalida_retorna_401(self) -> None:
        resp = self.client.post(
            "/api/v1/medicoes/",
            data=payload_medicao_exemplo(),
            format="json",
            HTTP_X_DEVICE_KEY="chave-errada",
        )
        self.assertEqual(resp.status_code, 401)

    def test_ingestao_dispositivo_inativo_retorna_403(self) -> None:
        self.dispositivo.ativo = False
        self.dispositivo.save(update_fields=["ativo"])

        resp = self.client.post(
            "/api/v1/medicoes/",
            data=payload_medicao_exemplo(),
            format="json",
            HTTP_X_DEVICE_KEY=self.dispositivo.api_key,
        )
        self.assertEqual(resp.status_code, 403)

    def test_ingestao_completa_persiste_metricas_e_cacheia_forma_onda(self) -> None:
        payload = payload_medicao_exemplo()
        resp = self.client.post(
            "/api/v1/medicoes/",
            data=payload,
            format="json",
            HTTP_X_DEVICE_KEY=self.dispositivo.api_key,
        )
        self.assertEqual(resp.status_code, 201)
        body = resp.json()
        self.assertTrue(body["forma_onda_cacheada"])
        self.assertEqual(Medicao.objects.count(), 1)

        med = Medicao.objects.first()
        assert med is not None
        self.assertAlmostEqual(med.v_a_rms, 127.4)
        self.assertAlmostEqual(med.i_n_rms, 0.34)
        self.assertIsNone(med.v_pe_rms)
        self.assertIsNone(med.i_pe_rms)
        self.assertIsNotNone(med.harmonicas)
        self.assertEqual(len(med.harmonicas["ordens"]), 24)

        # Verifica que forma_onda está em memória (e não há coluna forma_onda no modelo)
        self.assertFalse(hasattr(med, "forma_onda"))
        fo = obter_forma_onda(self.dispositivo.device_id)
        self.assertIsNotNone(fo)
        assert fo is not None
        self.assertEqual(fo["taxa_hz"], 7680)
        self.assertEqual(len(fo["v_a"]), 8)

        # Consulta leitura atual
        resp_atual = self.client.get(
            f"/api/v1/medicoes/atual/?device_id={self.dispositivo.device_id}"
        )
        self.assertEqual(resp_atual.status_code, 200)
        atual = resp_atual.json()
        self.assertEqual(atual["device_id"], self.dispositivo.device_id)
        self.assertEqual(atual["fases"]["a"]["v_rms"], 127.4)
        self.assertEqual(atual["neutro"]["origem"], "kirchhoff")
        self.assertIsNone(atual["terra"]["v_rms"])
        self.assertEqual(atual["forma_onda"]["taxa_hz"], 7680)
        self.assertEqual(len(atual["harmonicas"]["v_a"]), 24)

    def test_ingestao_timestamp_nulo_atribui_utc_do_servidor(self) -> None:
        payload = payload_medicao_exemplo(timestamp=None, incluir_forma_onda=False)
        resp = self.client.post(
            "/api/v1/medicoes/",
            data=payload,
            format="json",
            HTTP_X_DEVICE_KEY=self.dispositivo.api_key,
        )
        self.assertEqual(resp.status_code, 201)
        self.assertIsNotNone(resp.json()["timestamp"])
        self.assertFalse(resp.json()["forma_onda_cacheada"])

    def test_atual_reaproveita_harmonicas_recentes_quando_ultimo_pacote_omite(self) -> None:
        t0 = datetime(2026, 12, 9, 15, 30, 0, tzinfo=dt_timezone.utc)
        t1 = t0 + timedelta(seconds=2)

        p1 = payload_medicao_exemplo(timestamp=t0.strftime("%Y-%m-%dT%H:%M:%SZ"), incluir_harmonicas=True)
        p2 = payload_medicao_exemplo(timestamp=t1.strftime("%Y-%m-%dT%H:%M:%SZ"), incluir_harmonicas=False, incluir_forma_onda=False)

        self.client.post("/api/v1/medicoes/", data=p1, format="json", HTTP_X_DEVICE_KEY=self.dispositivo.api_key)
        self.client.post("/api/v1/medicoes/", data=p2, format="json", HTTP_X_DEVICE_KEY=self.dispositivo.api_key)

        resp = self.client.get("/api/v1/medicoes/atual/")
        self.assertEqual(resp.status_code, 200)
        data = resp.json()
        self.assertEqual(data["timestamp"], "2026-12-09T15:30:02Z")
        self.assertIsNotNone(data["harmonicas"])
        self.assertEqual(data["harmonicas_timestamp"], "2026-12-09T15:30:00Z")

    def test_ingestao_payload_invalido_retorna_400(self) -> None:
        payload = payload_medicao_exemplo()
        payload["fases"]["a"]["fp"] = 1.5  # inválido (> 1.0)
        resp = self.client.post(
            "/api/v1/medicoes/",
            data=payload,
            format="json",
            HTTP_X_DEVICE_KEY=self.dispositivo.api_key,
        )
        self.assertEqual(resp.status_code, 400)

    def test_atual_sem_medicoes_retorna_404(self) -> None:
        resp = self.client.get(f"/api/v1/medicoes/atual/?device_id={self.dispositivo.device_id}")
        self.assertEqual(resp.status_code, 404)
        self.assertEqual(resp.json()["code"], "sem_medicoes")

    def test_seed_dispositivo_idempotente(self) -> None:
        Dispositivo.objects.all().delete()
        call_command("seed_dispositivo")
        self.assertEqual(Dispositivo.objects.count(), 1)
        self.assertEqual(LimiteReferencia.objects.count(), 1)
        # Chamar novamente não duplica
        call_command("seed_dispositivo")
        self.assertEqual(Dispositivo.objects.count(), 1)
