"""Autenticação por chave de dispositivo (cabeçalho X-Device-Key)."""

from __future__ import annotations

import hmac
from dataclasses import dataclass

from rest_framework.authentication import BaseAuthentication
from rest_framework.exceptions import AuthenticationFailed, PermissionDenied
from rest_framework.request import Request

from .models import Dispositivo


@dataclass(frozen=True)
class DevicePrincipal:
    """Identidade autenticada de um dispositivo IoT para o DRF."""

    dispositivo: Dispositivo

    @property
    def is_authenticated(self) -> bool:
        return True

    def __str__(self) -> str:
        return self.dispositivo.device_id


class DeviceKeyAuthentication(BaseAuthentication):
    """Valida requisições de ingestão usando o cabeçalho HTTP `X-Device-Key`."""

    HEADER_NAME = "X-Device-Key"

    def authenticate_header(self, request: Request) -> str:
        return 'DeviceKey realm="qee-api"'

    def authenticate(self, request: Request) -> tuple[DevicePrincipal, Dispositivo]:
        api_key = request.headers.get(self.HEADER_NAME, "").strip()
        if not api_key:
            raise AuthenticationFailed(
                f"Cabeçalho {self.HEADER_NAME} obrigatório para ingestão de medições."
            )

        device_id = None
        if isinstance(request.data, dict):
            raw_id = request.data.get("device_id")
            if isinstance(raw_id, str) and raw_id.strip():
                device_id = raw_id.strip()

        if device_id:
            dispositivo = Dispositivo.objects.filter(device_id=device_id).first()
            if dispositivo is None or not hmac.compare_digest(dispositivo.api_key, api_key):
                raise AuthenticationFailed("Dispositivo desconhecido ou X-Device-Key inválido.")
            if not dispositivo.ativo:
                raise PermissionDenied("Dispositivo está inativo no sistema.")
            return (DevicePrincipal(dispositivo=dispositivo), dispositivo)

        # Se device_id não veio no corpo, verifica se a chave corresponde a algum dispositivo
        # ativo para que a validação do serializer devolva 400 (campo obrigatório) em vez de 401.
        for candidato in Dispositivo.objects.filter(ativo=True):
            if hmac.compare_digest(candidato.api_key, api_key):
                return (DevicePrincipal(dispositivo=candidato), candidato)

        raise AuthenticationFailed("Chave X-Device-Key inválida.")
