/**
 * Cliente HTTP da API REST do Analisador QEE (ARQUITETURA.md Seção 7.3).
 *
 * Usa URLs relativas (`/api/...`) por padrão para funcionar nativamente atrás
 * do Nginx (Docker), túneis externos (Cloudflare Tunnel / ngrok) ou proxy dev.
 */
(function (global) {
  'use strict';

  const API_BASE = '';
  const DEFAULT_TIMEOUT_MS = 15000;

  class ApiError extends Error {
    constructor(message, { status = 0, code = null, payload = null } = {}) {
      super(message);
      this.name = 'ApiError';
      this.status = status;
      this.code = code;
      this.payload = payload;
    }
  }

  function buildQuery(params) {
    const search = new URLSearchParams();
    Object.entries(params || {}).forEach(([key, value]) => {
      if (value !== undefined && value !== null && value !== '') {
        search.set(key, String(value));
      }
    });
    const qs = search.toString();
    return qs ? `?${qs}` : '';
  }

  function extractErrorMessage(payload, status) {
    if (!payload) {
      return status ? `Erro HTTP ${status} ao consultar a API.` : 'Falha de comunicação com o servidor.';
    }
    if (typeof payload === 'string') {
      return payload;
    }
    if (payload.detail) {
      return String(payload.detail);
    }
    const entries = Object.entries(payload);
    if (entries.length > 0) {
      return entries
        .map(([field, msgs]) => {
          const text = Array.isArray(msgs) ? msgs.join(' ') : String(msgs);
          return field === 'non_field_errors' ? text : `${field}: ${text}`;
        })
        .join(' | ');
    }
    return `Erro HTTP ${status}.`;
  }

  async function request(path, options = {}) {
    const {
      method = 'GET',
      params = null,
      body = null,
      signal = null,
      timeoutMs = DEFAULT_TIMEOUT_MS,
    } = options;

    const url = `${API_BASE}${path}${buildQuery(params)}`;
    const controller = new AbortController();
    let timedOut = false;

    const timer = setTimeout(() => {
      timedOut = true;
      controller.abort();
    }, timeoutMs);

    const onExternalAbort = () => controller.abort();
    if (signal) {
      if (signal.aborted) {
        clearTimeout(timer);
        throw new DOMException('Requisição cancelada.', 'AbortError');
      }
      signal.addEventListener('abort', onExternalAbort, { once: true });
    }

    const headers = {
      Accept: 'application/json',
    };
    const fetchOpts = {
      method,
      headers,
      signal: controller.signal,
      cache: 'no-store',
    };

    if (body !== null && body !== undefined) {
      headers['Content-Type'] = 'application/json';
      fetchOpts.body = JSON.stringify(body);
    }

    try {
      const response = await fetch(url, fetchOpts);
      if (response.status === 204) {
        return null;
      }

      const contentType = response.headers.get('content-type') || '';
      const payload = contentType.includes('application/json')
        ? await response.json().catch(() => null)
        : await response.text().catch(() => null);

      if (!response.ok) {
        throw new ApiError(extractErrorMessage(payload, response.status), {
          status: response.status,
          code: payload && typeof payload === 'object' ? payload.code || null : null,
          payload,
        });
      }

      return payload;
    } catch (err) {
      if (err instanceof ApiError) {
        throw err;
      }
      if (err && err.name === 'AbortError') {
        if (timedOut) {
          throw new ApiError('Tempo limite esgotado ao aguardar resposta da API.', {
            status: 408,
            code: 'timeout',
          });
        }
        throw err;
      }
      throw new ApiError('Não foi possível conectar ao servidor da API.', {
        status: 0,
        code: 'network_error',
      });
    } finally {
      clearTimeout(timer);
      if (signal) {
        signal.removeEventListener('abort', onExternalAbort);
      }
    }
  }

  const QeeApi = {
    ApiError,

    getHealth(signal) {
      return request('/api/health/', { signal, timeoutMs: 6000 });
    },

    getDispositivos(signal) {
      return request('/api/v1/dispositivos/', { signal });
    },

    getMedicaoAtual(deviceId, signal) {
      return request('/api/v1/medicoes/atual/', {
        params: { device_id: deviceId },
        signal,
        timeoutMs: 8000,
      });
    },

    getHistorico({ deviceId, inicio, fim, bucket = 'auto', limit = null } = {}, signal) {
      return request('/api/v1/medicoes/historico/', {
        params: {
          device_id: deviceId,
          inicio,
          fim,
          bucket,
          limit,
        },
        signal,
        timeoutMs: 25000,
      });
    },

    getLimites(deviceId, signal) {
      return request('/api/v1/limites/', {
        params: { device_id: deviceId },
        signal,
      });
    },

    putLimites(deviceId, payload, signal) {
      return request('/api/v1/limites/', {
        method: 'PUT',
        params: { device_id: deviceId },
        body: payload,
        signal,
      });
    },

    getConformidade({ deviceId, inicio, fim } = {}, signal) {
      return request('/api/v1/conformidade/', {
        params: {
          device_id: deviceId,
          inicio,
          fim,
        },
        signal,
        timeoutMs: 25000,
      });
    },

    getRelatorios(deviceId, signal) {
      return request('/api/v1/relatorios/', {
        params: { device_id: deviceId },
        signal,
      });
    },

    getRelatorioDetalhe(id, signal) {
      return request(`/api/v1/relatorios/${id}/`, { signal });
    },

    gerarRelatorio({ deviceId, inicio, fim, formato = 'pdf' } = {}, signal) {
      return request('/api/v1/relatorios/gerar/', {
        method: 'POST',
        body: {
          device_id: deviceId,
          inicio,
          fim,
          formato,
        },
        signal,
        timeoutMs: 45000,
      });
    },

    deleteRelatorio(id, signal) {
      return request(`/api/v1/relatorios/${id}/`, {
        method: 'DELETE',
        signal,
      });
    },

    getRelatorioDownloadUrl(id) {
      return `${API_BASE}/api/v1/relatorios/${id}/download/`;
    },
  };

  global.QeeApi = QeeApi;
})(window);
