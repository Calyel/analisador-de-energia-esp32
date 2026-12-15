/**
 * Utilitários de formatação numérica, datas UTC <-> local e regras elétricas QEE.
 * Segue estritamente a convenção de unidades de ARQUITETURA.md Seção 6.1.
 */
(function (global) {
  'use strict';

  const PHASE_META = {
    a: { key: 'a', label: 'Fase A', short: 'A', color: '#f59e0b', softBg: 'rgba(245, 158, 11, 0.14)' },
    b: { key: 'b', label: 'Fase B', short: 'B', color: '#06b6d4', softBg: 'rgba(6, 182, 212, 0.14)' },
    c: { key: 'c', label: 'Fase C', short: 'C', color: '#a855f7', softBg: 'rgba(168, 85, 247, 0.14)' },
    n: { key: 'n', label: 'Neutro', short: 'N', color: '#10b981', softBg: 'rgba(16, 185, 129, 0.14)' },
  };

  const MIN_LOAD_S_KVA = 0.005;

  function isFiniteNum(val) {
    return typeof val === 'number' && Number.isFinite(val);
  }

  function hasLoad(sKva) {
    return isFiniteNum(sKva) && sKva >= MIN_LOAD_S_KVA;
  }

  function fmtNum(val, digits = 2, fallback = '—') {
    if (!isFiniteNum(val)) return fallback;
    return val.toLocaleString('pt-BR', {
      minimumFractionDigits: digits,
      maximumFractionDigits: digits,
    });
  }

  function fmtSigned(val, digits = 2, fallback = '—') {
    if (!isFiniteNum(val)) return fallback;
    const sign = val > 0 ? '+' : '';
    return `${sign}${fmtNum(val, digits, fallback)}`;
  }

  function fmtAngle(deg) {
    if (!isFiniteNum(deg)) return '—';
    return `${fmtSigned(deg, 1)}°`;
  }

  /**
   * Formata o Fator de Potência apenas quando há carga ativa (S >= 0,005 kVA).
   * Evita exibir "1,000" falso quando o circuito está em vazio/desligado.
   */
  function fmtFp(fp, sKva, qKvar) {
    if (!hasLoad(sKva) || !isFiniteNum(fp)) return '—';
    const base = fmtNum(fp, 3);
    const nat = fpNatureza(qKvar, fp, sKva);
    return nat.short ? `${base} ${nat.short}` : base;
  }

  /**
   * Determina o caráter da carga pelo sinal de Q (ARQUITETURA.md Seção 6.1):
   * + = indutivo, - = capacitivo. Retorna 'idle' quando não há carga.
   */
  function fpNatureza(qKvar, fp, sKva) {
    if (sKva !== undefined && !hasLoad(sKva)) {
      return { label: 'Sem carga', short: '', kind: 'idle' };
    }
    if (!isFiniteNum(qKvar)) {
      return { label: '', short: '', kind: 'neutral' };
    }
    if (Math.abs(qKvar) < 0.002 || (isFiniteNum(fp) && fp >= 0.999)) {
      return { label: 'Unitário', short: '', kind: 'unitary' };
    }
    if (qKvar > 0) {
      return { label: 'Indutivo', short: 'Ind', kind: 'inductive' };
    }
    return { label: 'Capacitivo', short: 'Cap', kind: 'capacitive' };
  }

  /**
   * Formata timestamp ISO 8601 UTC para exibição local legível em pt-BR.
   */
  function fmtDateTimeLocal(isoStr, includeSeconds = true) {
    if (!isoStr) return '—';
    const d = new Date(isoStr);
    if (Number.isNaN(d.getTime())) return isoStr;
    return d.toLocaleString('pt-BR', {
      day: '2-digit',
      month: '2-digit',
      year: 'numeric',
      hour: '2-digit',
      minute: '2-digit',
      second: includeSeconds ? '2-digit' : undefined,
    });
  }

  function fmtTimeLocal(isoStr, includeSeconds = true) {
    if (!isoStr) return '—';
    const d = new Date(isoStr);
    if (Number.isNaN(d.getTime())) return isoStr;
    return d.toLocaleTimeString('pt-BR', {
      hour: '2-digit',
      minute: '2-digit',
      second: includeSeconds ? '2-digit' : undefined,
    });
  }

  function fmtDateShortLocal(isoStr) {
    if (!isoStr) return '—';
    const d = new Date(isoStr);
    if (Number.isNaN(d.getTime())) return isoStr;
    return d.toLocaleString('pt-BR', {
      day: '2-digit',
      month: '2-digit',
      hour: '2-digit',
      minute: '2-digit',
    });
  }

  function fmtDurationSeconds(sec) {
    if (!isFiniteNum(sec)) return '—';
    const s = Math.max(0, Math.round(sec));
    if (s < 60) return `${s}s`;
    const mins = Math.floor(s / 60);
    const remS = s % 60;
    if (mins < 60) return remS ? `${mins}m ${remS}s` : `${mins}m`;
    const hours = Math.floor(mins / 60);
    const remM = mins % 60;
    return remM ? `${hours}h ${remM}m` : `${hours}h`;
  }

  /**
   * Converte Date para string aceita por `<input type="datetime-local">` no fuso local.
   */
  function toDateTimeLocalInput(date) {
    const d = date instanceof Date ? date : new Date(date);
    if (Number.isNaN(d.getTime())) return '';
    const pad = (n) => String(n).padStart(2, '0');
    return `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())}T${pad(d.getHours())}:${pad(d.getMinutes())}`;
  }

  /**
   * Converte valor de `<input type="datetime-local">` (horário local) para ISO 8601 UTC (`...Z`).
   */
  function localInputToIsoUtc(localStr) {
    if (!localStr) return null;
    const d = new Date(localStr);
    if (Number.isNaN(d.getTime())) return null;
    return d.toISOString().replace(/\.\d{3}Z$/, 'Z');
  }

  /**
   * Calcula janela UTC { inicio, fim } para presets de período.
   */
  function presetRangeUtc(presetKey) {
    const fim = new Date();
    const msMap = {
      '1h': 60 * 60 * 1000,
      '24h': 24 * 60 * 60 * 1000,
      '7d': 7 * 24 * 60 * 60 * 1000,
      '30d': 30 * 24 * 60 * 60 * 1000,
    };
    const delta = msMap[presetKey] || msMap['1h'];
    const inicio = new Date(fim.getTime() - delta);
    return {
      inicioDate: inicio,
      fimDate: fim,
      inicio: inicio.toISOString().replace(/\.\d{3}Z$/, 'Z'),
      fim: fim.toISOString().replace(/\.\d{3}Z$/, 'Z'),
    };
  }

  /**
   * Estilos de status usados exclusivamente na aba Conformidade & Relatórios.
   */
  function statusBadgeClasses(status) {
    switch (status) {
      case 'conforme':
        return 'qee-badge-ok';
      case 'nao_conforme':
        return 'qee-badge-alert';
      default:
        return 'qee-badge-neutral';
    }
  }

  function statusLabel(status) {
    switch (status) {
      case 'conforme':
        return 'Conforme';
      case 'nao_conforme':
        return 'Fora da faixa';
      case 'sem_dados':
        return 'Sem dados';
      default:
        return '—';
    }
  }

  global.QeeFmt = {
    PHASE_META,
    MIN_LOAD_S_KVA,
    isFiniteNum,
    hasLoad,
    fmtNum,
    fmtSigned,
    fmtAngle,
    fmtFp,
    fpNatureza,
    fmtDateTimeLocal,
    fmtTimeLocal,
    fmtDateShortLocal,
    fmtDurationSeconds,
    toDateTimeLocalInput,
    localInputToIsoUtc,
    presetRangeUtc,
    statusBadgeClasses,
    statusLabel,
  };
})(window);
