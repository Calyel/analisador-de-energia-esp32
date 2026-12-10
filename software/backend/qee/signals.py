"""Sinais Django para manter invariantes dos modelos QEE."""

from __future__ import annotations

from django.db.models.signals import post_save
from django.dispatch import receiver

from .models import Dispositivo, LimiteReferencia


@receiver(post_save, sender=Dispositivo)
def garantir_limites_padrao(
    sender: type[Dispositivo],
    instance: Dispositivo,
    created: bool,
    **kwargs: object,
) -> None:
    """Cria automaticamente um LimiteReferencia padrão para cada novo dispositivo."""
    if created:
        LimiteReferencia.objects.get_or_create(dispositivo=instance)
