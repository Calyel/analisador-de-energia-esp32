"""Testes dos endpoints /api/v1/limites/ e /api/v1/conformidade/."""

from __future__ import annotations

from datetime import datetime, timedelta, timezone as dt_timezone

from django.test import TestCase
from rest_framework.test import APIClient

from qee.tests.factories import criar_dispositivo, criar_medicao


class ConformidadeELimitesTests(TestCase):
    def setUp(self) -> None:
        self.client = APIClient()
        self.dispositivo = criar_dispositivo()
        self.t0 = datetime(2026, 12, 9, 14, 0, 0, tzinfo=dt_timezone.utc)

    def test_limites_padrao_get_put_patch(self) -> None:
        resp_get = self.client.get(f"/api/v1/limites/?device_id={self.dispositivo.device_id}")
        self.assertEqual(resp_get.status_code, 200)
        data = resp_get.json()
        self.assertEqual(data["v_tol_pct"], 10.0)
        self.assertEqual(data["tensao_min_v"], 114.3)
        self.assertEqual(data["tensao_max_v"], 139.7)
        self.assertEqual(data["fp_min"], 0.92)

        resp_patch = self.client.patch(
            f"/api/v1/limites/?device_id={self.dispositivo.device_id}",
            {"v_tol_pct": 5.0, "fp_min": 0.95},
            format="json",
        )
        self.assertEqual(resp_patch.status_code, 200)
        self.assertEqual(resp_patch.json()["v_tol_pct"], 5.0)
        self.assertEqual(resp_patch.json()["tensao_min_v"], 120.65)
        self.assertEqual(resp_patch.json()["fp_min"], 0.95)

        resp_put = self.client.put(
            f"/api/v1/limites/?device_id={self.dispositivo.device_id}",
            {
                "v_tol_pct": 8.0,
                "freq_tol_hz": 0.3,
                "fp_min": 0.93,
                "thd_v_max_pct": 6.0,
                "thd_i_max_pct": 12.0,
                "assimetria_v_max_pct": 2.5,
            },
            format="json",
        )
        self.assertEqual(resp_put.status_code, 200)
        self.assertEqual(resp_put.json()["thd_v_max_pct"], 6.0)
        self.assertEqual(resp_put.json()["frequencia_min_hz"], 59.7)

    def test_conformidade_sem_dados(self) -> None:
        resp = self.client.get(
            "/api/v1/conformidade/",
            {
                "device_id": self.dispositivo.device_id,
                "inicio": "2026-12-09T14:00:00Z",
                "fim": "2026-12-09T15:00:00Z",
            },
        )
        self.assertEqual(resp.status_code, 200)
        body = resp.json()
        self.assertEqual(body["status"], "sem_dados")
        self.assertFalse(body["conforme"])
        self.assertEqual(body["total_medicoes"], 0)

    def test_conformidade_periodo_totalmente_conforme(self) -> None:
        for seg in range(5):
            criar_medicao(self.dispositivo, self.t0 + timedelta(seconds=seg))

        resp = self.client.get(
            "/api/v1/conformidade/",
            {
                "device_id": self.dispositivo.device_id,
                "inicio": "2026-12-09T14:00:00Z",
                "fim": "2026-12-09T14:05:00Z",
            },
        )
        self.assertEqual(resp.status_code, 200)
        body = resp.json()
        self.assertEqual(body["status"], "conforme")
        self.assertTrue(body["conforme"])
        self.assertEqual(body["total_medicoes"], 5)
        self.assertEqual(body["total_eventos"], 0)
        self.assertTrue(all(ind["conforme"] for ind in body["indicadores"]))

    def test_conformidade_detecta_e_agrupa_violacoes(self) -> None:
        # 2 amostras normais
        criar_medicao(self.dispositivo, self.t0 + timedelta(seconds=0))
        criar_medicao(self.dispositivo, self.t0 + timedelta(seconds=1))
        # 3 amostras consecutivas de afundamento na Fase A + FP baixo + THD alto
        criar_medicao(
            self.dispositivo,
            self.t0 + timedelta(seconds=2),
            v_a_rms=105.0,
            fp_total=0.80,
            thd_v_a_pct=11.5,
            assimetria_v_pct=5.2,
        )
        criar_medicao(
            self.dispositivo,
            self.t0 + timedelta(seconds=3),
            v_a_rms=101.2,
            fp_total=0.78,
            thd_v_a_pct=12.0,
            assimetria_v_pct=5.5,
        )
        criar_medicao(
            self.dispositivo,
            self.t0 + timedelta(seconds=4),
            v_a_rms=104.0,
            fp_total=0.81,
            thd_v_a_pct=10.8,
            assimetria_v_pct=4.9,
        )
        # 1 amostra isolada de sobrefrequência 30 s depois
        criar_medicao(
            self.dispositivo,
            self.t0 + timedelta(seconds=35),
            frequencia_hz=60.85,
        )

        resp = self.client.get(
            "/api/v1/conformidade/",
            {
                "device_id": self.dispositivo.device_id,
                "inicio": "2026-12-09T14:00:00Z",
                "fim": "2026-12-09T14:05:00Z",
            },
        )
        self.assertEqual(resp.status_code, 200)
        body = resp.json()
        self.assertEqual(body["status"], "nao_conforme")
        self.assertFalse(body["conforme"])
        self.assertEqual(body["total_medicoes"], 6)

        por_param = {ind["parametro"]: ind for ind in body["indicadores"]}
        self.assertEqual(por_param["v_a_rms"]["amostras_fora"], 3)
        self.assertFalse(por_param["v_a_rms"]["conforme"])
        self.assertEqual(por_param["frequencia_hz"]["amostras_fora"], 1)
        self.assertEqual(por_param["fp_total"]["amostras_fora"], 3)
        self.assertEqual(por_param["thd_v_a_pct"]["amostras_fora"], 3)
        self.assertEqual(por_param["assimetria_v_pct"]["amostras_fora"], 3)
        self.assertTrue(por_param["v_b_rms"]["conforme"])

        # Verifica agrupamento do afundamento (3 amostras -> 1 evento com extremo 101.2 V)
        ev_sub = [e for e in body["eventos"] if e["tipo"] == "subtensao"]
        self.assertEqual(len(ev_sub), 1)
        self.assertEqual(ev_sub[0]["ocorrencias"], 3)
        self.assertAlmostEqual(ev_sub[0]["valor_extremo"], 101.2, places=2)
        self.assertEqual(ev_sub[0]["duracao_segundos"], 3.0)
