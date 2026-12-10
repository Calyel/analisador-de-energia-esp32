from django.apps import AppConfig


class QeeConfig(AppConfig):
    default_auto_field = "django.db.models.BigAutoField"
    name = "qee"
    verbose_name = "Qualidade de Energia Elétrica (QEE)"

    def ready(self) -> None:
        from . import signals  # noqa: F401
