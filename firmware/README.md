# Firmware ESP32 — Analisador de Qualidade de Energia Elétrica (QEE)

Esta pasta reúne os sketches de calibração incremental em bancada (`etapa1_*`) e o **firmware integrado completo** em `firmware/analisador_qee/`.

O firmware integrado é enxuto em **apenas 2 arquivos** dentro de `firmware/analisador_qee/`, pronto para abrir direto na **Arduino IDE** sem instalar bibliotecas externas, seguindo estritamente o [`software/ARQUITETURA.md`](../software/ARQUITETURA.md).

## Arquivos

- [`analisador_qee/config.example.h`](analisador_qee/config.example.h) — modelo de configuração; copie para `analisador_qee/config.h` (**único arquivo que você edita**: troca Simulado ↔ Real, calibração, Wi-Fi e API).
- [`analisador_qee/analisador_qee.ino`](analisador_qee/analisador_qee.ino) — firmware completo (simulador 12-bit + driver `ADC1 DMA` real + DSP/FFT 1.024 pts + buffer RAM + JSON Seção 6.2 + Wi-Fi/HTTP + Serial).

## Como Usar na Arduino IDE

1. Tenha o pacote **esp32 by Espressif Systems v3.x** instalado no *Gerenciador de Placas* (nenhuma biblioteca extra é necessária).
2. Copie `firmware/analisador_qee/config.example.h` para `firmware/analisador_qee/config.h` e preencha Wi-Fi, `API_URL` e `DEVICE_API_KEY`.
3. Abra `firmware/analisador_qee/analisador_qee.ino`, selecione **ESP32 Dev Module** e clique em **Carregar**.
4. Abra o **Monitor Serial** em **115200 baud**.

### Comandos na Serial
`?` ajuda | `0`..`7` cenários simulados | `s` resumo | `j` JSON | `h` harmônicas (2ª–25ª) | `w` forma de onda | `c` diagnóstico bruto ADC (calibração) | `n` rede/buffer | `a` auto-resumo | `p` auto-JSON | `d` demo automática | `e` liga/desliga Wi-Fi/HTTP

## Como Trocar para os Sensores Reais

Conecte 3× **ZMPT101B** e 3× **SCT-013-030** nos pinos fixos da Seção 4.2 (`GPIO 36, 39, 34, 35, 32, 33`) e edite **apenas** `config.h`:

1. Troque `#define MODO_AQUISICAO MODO_SIMULADO` para `MODO_ADC_DMA`.
2. Use `c` na Serial para conferir os offsets DC (~1500 mV / ~1650 mV) e garantir ausência de ceifamento.
3. Ajuste `CALIB_V_POR_VOLT_ADC`, `CALIB_A_POR_VOLT_ADC`, `SCT013_N_VOLTAS` e `CALIB_FASE_EXTRA_DEG`.
4. Preencha Wi-Fi, `API_URL`, `DEVICE_ID`, `DEVICE_API_KEY` e mude `HABILITAR_WIFI_HTTP` para `1`.
