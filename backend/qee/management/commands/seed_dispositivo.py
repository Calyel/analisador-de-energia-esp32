"""Comando idempotente para criar/atualizar o dispositivo padrão a partir do .env."""

from __future__ import annotations

from django.conf import settings
from django.core.management.base import BaseCommand

from qee.models import Dispositivo, LimiteReferencia


class Command(BaseCommand):
    help = "Garante que o dispositivo padrão e seus limites de referência existem no banco."

    def add_arguments(self, parser) -> None:
        parser.add_argument(
            "--atualizar-chave",
            action="store_true",
            help="Atualiza a api_key do dispositivo existente caso difira de DEVICE_API_KEY.",
        )

    def handle(self, *args, **options) -> None:
        device_id = settings.QEE_DEFAULT_DEVICE_ID
        defaults = {
            "nome": settings.QEE_DEFAULT_DEVICE_NAME,
            "api_key": settings.QEE_DEFAULT_DEVICE_API_KEY,
            "tensao_nominal_v": settings.QEE_DEFAULT_TENSAO_NOMINAL_V,
            "frequencia_nominal_hz": settings.QEE_DEFAULT_FREQUENCIA_NOMINAL_HZ,
            "ativo": True,
        }

        dispositivo, created = Dispositivo.objects.get_or_create(
            device_id=device_id,
            defaults=defaults,
        )
        LimiteReferencia.objects.get_or_create(dispositivo=dispositivo)

        if created:
            self.stdout.write(
                self.style.SUCCESS(
                    f"Dispositivo padrão '{device_id}' criado com limites de referência."
                )
            )
            return

        if options["atualizar_chave"] and dispositivo.api_key != settings.QEE_DEFAULT_DEVICE_API_KEY:
            dispositivo.api_key = settings.QEE_DEFAULT_DEVICE_API_KEY
            dispositivo.save(update_fields=["api_key"])
            self.stdout.write(
                self.style.WARNING(f"Chave API do dispositivo '{device_id}' atualizada.")
            )
        else:
            self.stdout.write(f"Dispositivo padrão '{device_id}' já existe (mantido).")
