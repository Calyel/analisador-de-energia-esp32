"""Modelos de dados do Analisador de Qualidade de Energia Elétrica (Seção 7.2)."""

from __future__ import annotations

import secrets

from django.core.validators import MaxValueValidator, MinValueValidator
from django.db import models


def gerar_api_key() -> str:
    """Gera uma chave aleatória segura para autenticação de dispositivos ESP32."""
    return secrets.token_urlsafe(32)


class Dispositivo(models.Model):
    """Unidade de medição (ESP32 ou simulador) cadastrada no sistema."""

    device_id = models.CharField(
        "ID do dispositivo",
        max_length=64,
        unique=True,
        db_index=True,
        help_text="Identificador único enviado no payload JSON (ex.: esp32-bancada-01).",
    )
    nome = models.CharField("Nome", max_length=120)
    api_key = models.CharField(
        "Chave de API (X-Device-Key)",
        max_length=128,
        default=gerar_api_key,
        help_text="Chave secreta enviada pelo dispositivo no cabeçalho X-Device-Key.",
    )
    tensao_nominal_v = models.FloatField(
        "Tensão nominal de fase (V)",
        default=127.0,
        validators=[MinValueValidator(1.0)],
    )
    frequencia_nominal_hz = models.FloatField(
        "Frequência nominal (Hz)",
        default=60.0,
        validators=[MinValueValidator(1.0)],
    )
    ativo = models.BooleanField("Ativo", default=True)
    criado_em = models.DateTimeField("Criado em", auto_now_add=True)

    class Meta:
        verbose_name = "Dispositivo"
        verbose_name_plural = "Dispositivos"
        ordering = ["device_id"]

    def __str__(self) -> str:
        return f"{self.nome} ({self.device_id})"


class Medicao(models.Model):
    """Registro de medição trifásica a 1 Hz persistido no PostgreSQL."""

    ORIGEM_KIRCHHOFF = "kirchhoff"
    ORIGEM_MEDIDO = "medido"
    ORIGEM_INDISPONIVEL = "indisponivel"
    ORIGEM_NEUTRO_CHOICES = [
        (ORIGEM_KIRCHHOFF, "Kirchhoff (calculado)"),
        (ORIGEM_MEDIDO, "Medido diretamente"),
        (ORIGEM_INDISPONIVEL, "Indisponível"),
    ]

    dispositivo = models.ForeignKey(
        Dispositivo,
        on_delete=models.CASCADE,
        related_name="medicoes",
        verbose_name="Dispositivo",
    )
    timestamp = models.DateTimeField("Timestamp (UTC)", db_index=True)
    frequencia_hz = models.FloatField("Frequência (Hz)")

    # --- Fase A ---
    v_a_rms = models.FloatField("Va RMS (V)")
    i_a_rms = models.FloatField("Ia RMS (A)")
    p_a_kw = models.FloatField("Pa (kW)")
    q_a_kvar = models.FloatField("Qa (kVAR)")
    s_a_kva = models.FloatField("Sa (kVA)")
    fp_a = models.FloatField("FP Fase A")
    thd_v_a_pct = models.FloatField("THD Va (%)")
    thd_i_a_pct = models.FloatField("THD Ia (%)")
    angulo_v_a_deg = models.FloatField("Ângulo Va (°)")
    angulo_i_a_deg = models.FloatField("Ângulo Ia (°)")

    # --- Fase B ---
    v_b_rms = models.FloatField("Vb RMS (V)")
    i_b_rms = models.FloatField("Ib RMS (A)")
    p_b_kw = models.FloatField("Pb (kW)")
    q_b_kvar = models.FloatField("Qb (kVAR)")
    s_b_kva = models.FloatField("Sb (kVA)")
    fp_b = models.FloatField("FP Fase B")
    thd_v_b_pct = models.FloatField("THD Vb (%)")
    thd_i_b_pct = models.FloatField("THD Ib (%)")
    angulo_v_b_deg = models.FloatField("Ângulo Vb (°)")
    angulo_i_b_deg = models.FloatField("Ângulo Ib (°)")

    # --- Fase C ---
    v_c_rms = models.FloatField("Vc RMS (V)")
    i_c_rms = models.FloatField("Ic RMS (A)")
    p_c_kw = models.FloatField("Pc (kW)")
    q_c_kvar = models.FloatField("Qc (kVAR)")
    s_c_kva = models.FloatField("Sc (kVA)")
    fp_c = models.FloatField("FP Fase C")
    thd_v_c_pct = models.FloatField("THD Vc (%)")
    thd_i_c_pct = models.FloatField("THD Ic (%)")
    angulo_v_c_deg = models.FloatField("Ângulo Vc (°)")
    angulo_i_c_deg = models.FloatField("Ângulo Ic (°)")

    # --- Neutro ---
    i_n_rms = models.FloatField("Corrente de neutro In RMS (A)")
    origem_neutro = models.CharField(
        "Origem do neutro",
        max_length=24,
        choices=ORIGEM_NEUTRO_CHOICES,
        default=ORIGEM_KIRCHHOFF,
    )

    # --- Terra (campos mantidos anuláveis conforme Seção 2 / Seção 6.2) ---
    v_pe_rms = models.FloatField("Tensão N-PE RMS (V)", null=True, blank=True)
    i_pe_rms = models.FloatField("Corrente de terra Ipe RMS (A)", null=True, blank=True)

    # --- Totais e Assimetria ---
    p_total_kw = models.FloatField("Potência ativa total (kW)")
    q_total_kvar = models.FloatField("Potência reativa total (kVAR)")
    s_total_kva = models.FloatField("Potência aparente total (kVA)")
    fp_total = models.FloatField("Fator de potência total")
    assimetria_v_pct = models.FloatField("Assimetria de tensão (%)")
    assimetria_i_pct = models.FloatField("Assimetria de corrente (%)")

    # --- Espectro harmônico (opcional, 2ª a 25ª ordem) ---
    harmonicas = models.JSONField("Harmônicas (%)", null=True, blank=True)

    recebido_em = models.DateTimeField("Recebido em (UTC)", auto_now_add=True)

    class Meta:
        verbose_name = "Medição"
        verbose_name_plural = "Medições"
        ordering = ["-timestamp"]
        indexes = [
            models.Index(
                fields=["dispositivo", "-timestamp"],
                name="idx_medicao_disp_ts",
            ),
        ]

    def __str__(self) -> str:
        return (
            f"{self.dispositivo.device_id} @ "
            f"{self.timestamp.strftime('%Y-%m-%dT%H:%M:%SZ')}"
        )


class LimiteReferencia(models.Model):
    """Limites configuráveis por dispositivo para análise de conformidade (Seção 7.2)."""

    dispositivo = models.OneToOneField(
        Dispositivo,
        on_delete=models.CASCADE,
        related_name="limites",
        verbose_name="Dispositivo",
    )
    v_tol_pct = models.FloatField(
        "Tolerância de tensão (±%)",
        default=10.0,
        validators=[MinValueValidator(0.1), MaxValueValidator(100.0)],
    )
    freq_tol_hz = models.FloatField(
        "Tolerância de frequência (±Hz)",
        default=0.5,
        validators=[MinValueValidator(0.01), MaxValueValidator(10.0)],
    )
    fp_min = models.FloatField(
        "Fator de potência mínimo",
        default=0.92,
        validators=[MinValueValidator(0.0), MaxValueValidator(1.0)],
    )
    thd_v_max_pct = models.FloatField(
        "THD máximo de tensão (%)",
        default=8.0,
        validators=[MinValueValidator(0.0), MaxValueValidator(100.0)],
    )
    thd_i_max_pct = models.FloatField(
        "THD máximo de corrente (%)",
        default=15.0,
        validators=[MinValueValidator(0.0), MaxValueValidator(200.0)],
    )
    assimetria_v_max_pct = models.FloatField(
        "Assimetria máxima de tensão (%)",
        default=3.0,
        validators=[MinValueValidator(0.0), MaxValueValidator(100.0)],
    )
    atualizado_em = models.DateTimeField("Atualizado em", auto_now=True)

    class Meta:
        verbose_name = "Limite de referência"
        verbose_name_plural = "Limites de referência"

    def __str__(self) -> str:
        return f"Limites — {self.dispositivo.device_id}"

    @property
    def tensao_min_v(self) -> float:
        return round(self.dispositivo.tensao_nominal_v * (1.0 - self.v_tol_pct / 100.0), 2)

    @property
    def tensao_max_v(self) -> float:
        return round(self.dispositivo.tensao_nominal_v * (1.0 + self.v_tol_pct / 100.0), 2)

    @property
    def frequencia_min_hz(self) -> float:
        return round(self.dispositivo.frequencia_nominal_hz - self.freq_tol_hz, 3)

    @property
    def frequencia_max_hz(self) -> float:
        return round(self.dispositivo.frequencia_nominal_hz + self.freq_tol_hz, 3)


class Relatorio(models.Model):
    """Relatório automático de conformidade gerado em PDF ou CSV (Seção 7.2)."""

    FORMATO_PDF = "pdf"
    FORMATO_CSV = "csv"
    FORMATO_CHOICES = [
        (FORMATO_PDF, "PDF"),
        (FORMATO_CSV, "CSV"),
    ]

    dispositivo = models.ForeignKey(
        Dispositivo,
        on_delete=models.CASCADE,
        related_name="relatorios",
        verbose_name="Dispositivo",
    )
    inicio = models.DateTimeField("Início do período (UTC)")
    fim = models.DateTimeField("Fim do período (UTC)")
    formato = models.CharField("Formato", max_length=10, choices=FORMATO_CHOICES)
    conforme = models.BooleanField("Conforme", default=True)
    resumo_json = models.JSONField("Resumo de conformidade", default=dict)
    arquivo = models.FileField("Arquivo gerado", upload_to="relatorios/%Y/%m/")
    criado_em = models.DateTimeField("Criado em", auto_now_add=True)

    class Meta:
        verbose_name = "Relatório"
        verbose_name_plural = "Relatórios"
        ordering = ["-criado_em"]

    def __str__(self) -> str:
        status = "Conforme" if self.conforme else "Fora da faixa"
        return (
            f"Relatório #{self.pk} [{self.formato.upper()}] "
            f"{self.dispositivo.device_id} ({status})"
        )
