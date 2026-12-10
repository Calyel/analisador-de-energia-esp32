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

  function isFiniteNum(val) {
    return typeof val === 'number' && Number.isFinite(val);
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
   * Determina o caráter da carga pelo sinal de Q (ARQUITETURA.md Seção 6.1):
   * + = indutivo, - = capacitivo.
   */
  function fpNatureza(qKvar, fp) {
    if (!isFiniteNum(qKvar)) {
      return { label: '—', short: '—', kind: 'neutral' };
    }
    if (Math.abs(qKvar) < 0.002 || (isFiniteNum(fp) && fp >= 0.999)) {
      return { label: 'Resistivo', short: 'Res', kind: 'resistive' };
    }
    if (qKvar > 0) {
      return { label: 'Indutivo', short: 'Ind', kind: 'inductive' };
    }
    return { label: 'Capacitivo', short: 'Cap', kind: 'capacitive' };
  }

  function origemNeutroLabel(origem) {
    switch (origem) {
      case 'kirchhoff':
        return 'Kirchhoff';
      case 'medido':
        return 'Medido';
      case 'indisponivel':
        return 'Indisponível';
      default:
        return origem || '—';
    }
  }

  /**
   * Diferença angular normalizada em (-180, +180].
   */
  function diffAngleDeg(a, b) {
    if (!isFiniteNum(a) || !isFiniteNum(b)) return null;
    let d = a - b;
    while (d > 180) d -= 360;
    while (d <= -180) d += 360;
    return d;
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

  function fmtAgeSeconds(ageSec) {
    if (!isFiniteNum(ageSec)) return '';
    if (ageSec < 2) return 'agora';
    if (ageSec < 60) return `há ${Math.round(ageSec)}s`;
    if (ageSec < 3600) return `há ${Math.round(ageSec / 60)} min`;
    if (ageSec < 86400) return `há ${Math.round(ageSec / 3600)} h`;
    return `há ${Math.round(ageSec / 86400)} d`;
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
      '15m': 15 * 60 * 1000,
      '1h': 60 * 60 * 1000,
      '6h': 6 * 60 * 60 * 1000,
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
   * Avaliação rápida de conformidade instantânea de uma grandeza contra LimiteReferencia.
   * Retorna 'ok' | 'warn' | 'alert' | 'neutral'.
   */
  function evalVoltageStatus(v, limites) {
    if (!isFiniteNum(v) || !limites) return 'neutral';
    const { tensao_min_v: minV, tensao_max_v: maxV } = limites;
    if (v < minV || v > maxV) return 'alert';
    const margin = (maxV - minV) * 0.12;
    if (v < minV + margin || v > maxV - margin) return 'warn';
    return 'ok';
  }

  function evalFreqStatus(f, limites) {
    if (!isFiniteNum(f) || !limites) return 'neutral';
    const { frequencia_min_hz: minF, frequencia_max_hz: maxF } = limites;
    if (f < minF || f > maxF) return 'alert';
    const margin = (maxF - minF) * 0.15;
    if (f < minF + margin || f > maxF - margin) return 'warn';
    return 'ok';
  }

  function evalFpStatus(fp, sTotalKva, limites) {
    if (!isFiniteNum(fp) || !limites) return 'neutral';
    if (isFiniteNum(sTotalKva) && sTotalKva < 0.005) return 'neutral';
    if (fp < limites.fp_min) return 'alert';
    if (fp < limites.fp_min + 0.03) return 'warn';
    return 'ok';
  }

  function evalUpperBoundStatus(val, maxVal, active = true) {
    if (!active || !isFiniteNum(val) || !isFiniteNum(maxVal)) return 'neutral';
    if (val > maxVal) return 'alert';
    if (val > maxVal * 0.85) return 'warn';
    return 'ok';
  }

  /**
   * Calcula posição percentual (0..100%) da tensão dentro da barra visual estendida
   * (de Vmin - 5% até Vmax + 5%), usada nas barras de faixa nos cards de fase.
   */
  function voltageBarPercent(v, limites) {
    if (!isFiniteNum(v) || !limites) return 50;
    const span = limites.tensao_max_v - limites.tensao_min_v;
    if (span <= 0) return 50;
    const low = limites.tensao_min_v - span * 0.25;
    const high = limites.tensao_max_v + span * 0.25;
    const pct = ((v - low) / (high - low)) * 100;
    return Math.max(2, Math.min(98, pct));
  }

  function statusBadgeClasses(status) {
    switch (status) {
      case 'ok':
      case 'conforme':
        return 'bg-emerald-500/15 text-emerald-600 dark:text-emerald-400 border-emerald-500/30';
      case 'warn':
        return 'bg-amber-500/15 text-amber-700 dark:text-amber-400 border-amber-500/30';
      case 'alert':
      case 'nao_conforme':
        return 'bg-rose-500/15 text-rose-600 dark:text-rose-400 border-rose-500/30';
      default:
        return 'bg-slate-500/15 text-slate-600 dark:text-slate-400 border-slate-500/30';
    }
  }

  function statusLabel(status) {
    switch (status) {
      case 'ok':
      case 'conforme':
        return 'Conforme';
      case 'warn':
        return 'Atenção';
      case 'alert':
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
    isFiniteNum,
    fmtNum,
    fmtSigned,
    fmtAngle,
    fpNatureza,
    origemNeutroLabel,
    diffAngleDeg,
    fmtDateTimeLocal,
    fmtTimeLocal,
    fmtDateShortLocal,
    fmtDurationSeconds,
    fmtAgeSeconds,
    toDateTimeLocalInput,
    localInputToIsoUtc,
    presetRangeUtc,
    evalVoltageStatus,
    evalFreqStatus,
    evalFpStatus,
    evalUpperBoundStatus,
    voltageBarPercent,
    statusBadgeClasses,
    statusLabel,
  };
})(window);
