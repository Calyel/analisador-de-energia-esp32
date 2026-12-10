"""Testes do endpoint de histórico e agregações temporais (raw|1m|10m|1h|auto)."""

from __future__ import annotations

from datetime import datetime, timedelta, timezone as dt_timezone

from django.test import TestCase
from rest_framework.test import APIClient

from qee.services.historico import PostgresDateBin, escolher_bucket
from qee.tests.factories import criar_dispositivo, criar_medicao


class HistoricoTests(TestCase):
    def setUp(self) -> None:
        self.client = APIClient()
        self.dispositivo = criar_dispositivo()
        self.t0 = datetime(2026, 12, 9, 12, 0, 0, tzinfo=dt_timezone.utc)

        # Minuto 12:00 (2 amostras: Va=126 e Va=128 -> média 127.0)
        criar_medicao(self.dispositivo, self.t0 + timedelta(seconds=10), v_a_rms=126.0, p_total_kw=1.80)
        criar_medicao(self.dispositivo, self.t0 + timedelta(seconds=40), v_a_rms=128.0, p_total_kw=2.00)
        # Minuto 12:01 (1 amostra: Va=125.0)
        criar_medicao(self.dispositivo, self.t0 + timedelta(minutes=1, seconds=15), v_a_rms=125.0, p_total_kw=1.50)
        # Minuto 12:12 (outro bucket de 10m -> 12:10)
        criar_medicao(self.dispositivo, self.t0 + timedelta(minutes=12), v_a_rms=130.0, p_total_kw=2.20)

    def test_historico_raw(self) -> None:
        resp = self.client.get(
            "/api/v1/medicoes/historico/",
            {
                "device_id": self.dispositivo.device_id,
                "inicio": "2026-12-09T12:00:00Z",
                "fim": "2026-12-09T12:30:00Z",
                "bucket": "raw",
            },
        )
        self.assertEqual(resp.status_code, 200)
        data = resp.json()
        self.assertEqual(data["bucket"], "raw")
        self.assertEqual(data["total_pontos"], 4)
        self.assertFalse(data["truncado"])
        self.assertEqual(data["pontos"][0]["fases"]["a"]["v_rms"], 126.0)

    def test_historico_bucket_1m_agrega_medias_corretamente(self) -> None:
        resp = self.client.get(
            "/api/v1/medicoes/historico/",
            {
                "device_id": self.dispositivo.device_id,
                "inicio": "2026-12-09T12:00:00Z",
                "fim": "2026-12-09T12:30:00Z",
                "bucket": "1m",
            },
        )
        self.assertEqual(resp.status_code, 200)
        data = resp.json()
        self.assertEqual(data["bucket"], "1m")
        self.assertEqual(data["total_pontos"], 3)

        p0 = data["pontos"][0]
        self.assertEqual(p0["timestamp"], "2026-12-09T12:00:00Z")
        self.assertEqual(p0["amostras"], 2)
        self.assertAlmostEqual(p0["fases"]["a"]["v_rms"], 127.0)
        self.assertAlmostEqual(p0["totais"]["p_kw"], 1.90)

    def test_historico_bucket_10m_e_1h(self) -> None:
        resp_10m = self.client.get(
            "/api/v1/medicoes/historico/",
            {
                "device_id": self.dispositivo.device_id,
                "inicio": "2026-12-09T12:00:00Z",
                "fim": "2026-12-09T12:30:00Z",
                "bucket": "10m",
            },
        )
        self.assertEqual(resp_10m.status_code, 200)
        self.assertEqual(resp_10m.json()["total_pontos"], 2)
        self.assertEqual(resp_10m.json()["pontos"][0]["amostras"], 3)
        self.assertEqual(resp_10m.json()["pontos"][1]["timestamp"], "2026-12-09T12:10:00Z")

        resp_1h = self.client.get(
            "/api/v1/medicoes/historico/",
            {
                "device_id": self.dispositivo.device_id,
                "inicio": "2026-12-09T12:00:00Z",
                "fim": "2026-12-09T13:00:00Z",
                "bucket": "1h",
            },
        )
        self.assertEqual(resp_1h.status_code, 200)
        self.assertEqual(resp_1h.json()["total_pontos"], 1)
        self.assertEqual(resp_1h.json()["pontos"][0]["amostras"], 4)

    def test_historico_limit_truncado_no_raw(self) -> None:
        resp = self.client.get(
            "/api/v1/medicoes/historico/",
            {
                "device_id": self.dispositivo.device_id,
                "inicio": "2026-12-09T12:00:00Z",
                "fim": "2026-12-09T12:30:00Z",
                "bucket": "raw",
                "limit": 2,
            },
        )
        self.assertEqual(resp.status_code, 200)
        self.assertEqual(resp.json()["total_pontos"], 2)
        self.assertTrue(resp.json()["truncado"])

    def test_historico_parametros_invalidos_retornam_400(self) -> None:
        resp_bucket = self.client.get(
            "/api/v1/medicoes/historico/",
            {"bucket": "5s"},
        )
        self.assertEqual(resp_bucket.status_code, 400)

        resp_ordem = self.client.get(
            "/api/v1/medicoes/historico/",
            {"inicio": "2026-12-09T14:00:00Z", "fim": "2026-12-09T12:00:00Z"},
        )
        self.assertEqual(resp_ordem.status_code, 400)

    def test_escolher_bucket_auto_e_template_postgres(self) -> None:
        t0 = self.t0
        self.assertEqual(escolher_bucket("auto", t0, t0 + timedelta(minutes=10)), "raw")
        self.assertEqual(escolher_bucket("auto", t0, t0 + timedelta(hours=2)), "1m")
        self.assertEqual(escolher_bucket("auto", t0, t0 + timedelta(days=3)), "10m")
        self.assertEqual(escolher_bucket("auto", t0, t0 + timedelta(days=20)), "1h")

        from qee.models import Medicao

        expr = PostgresDateBin("timestamp", "10 minutes")
        qs = Medicao.objects.annotate(bucket_ts=expr).values("bucket_ts")
        sql, _params = qs.query.sql_with_params()
        self.assertIn("date_bin(INTERVAL '10 minutes'", sql)
        self.assertIn("TIMESTAMPTZ '2000-01-01 00:00:00+00'", sql)
        with self.assertRaises(ValueError):
            PostgresDateBin("timestamp", "10 minutes; DROP TABLE qee_medicao")
