/**
 * Gerenciador de gráficos Apache ECharts do Analisador QEE.
 *
 * Contém apenas as visualizações essenciais aos requisitos do projeto:
 * - Tempo Real: Gauge de Fator de Potência, Forma de Onda e Diagrama Fasorial
 * - Harmônicos: Espectro Harmônico (2ª a 25ª ordem) com linha de limite THD
 * - Histórico: Tensões RMS, Correntes RMS, Potências/FP e Qualidade da Rede
 */
(function (global) {
  'use strict';

  const COLORS = {
    a: '#f59e0b', // Fase A (Amber)
    b: '#06b6d4', // Fase B (Cyan)
    c: '#a855f7', // Fase C (Purple)
    n: '#10b981', // Neutro (Emerald)
    p: '#38bdf8', // Potência Ativa P (Sky)
    q: '#f97316', // Potência Reativa Q (Orange)
    s: '#a78bfa', // Potência Aparente S (Violet)
    fp: '#10b981', // Fator de Potência (Emerald)
    freq: '#38bdf8', // Frequência (Sky)
    ok: '#10b981',
    warn: '#f59e0b',
    alert: '#f43f5e',
    limit: '#ef4444',
  };

  const instances = new Map();
  const observers = new Map();
  const lastRenderers = new Map();

  function isDark() {
    return document.documentElement.classList.contains('dark');
  }

  function themeTokens() {
    if (isDark()) {
      return {
        text: '#cbd5e1',
        textStrong: '#f8fafc',
        muted: '#64748b',
        gridLine: 'rgba(148, 163, 184, 0.12)',
        axisLine: 'rgba(148, 163, 184, 0.25)',
        tooltipBg: 'rgba(15, 23, 42, 0.96)',
        tooltipBorder: '#334155',
        tooltipText: '#f1f5f9',
        zoomBg: 'rgba(15, 23, 42, 0.6)',
        zoomFiller: 'rgba(56, 189, 248, 0.16)',
        zoomBorder: '#334155',
        polarSplit: 'rgba(148, 163, 184, 0.14)',
      };
    }
    return {
      text: '#334155',
      textStrong: '#0f172a',
      muted: '#64748b',
      gridLine: 'rgba(15, 23, 42, 0.08)',
      axisLine: 'rgba(15, 23, 42, 0.20)',
      tooltipBg: 'rgba(255, 255, 255, 0.98)',
      tooltipBorder: '#cbd5e1',
      tooltipText: '#0f172a',
      zoomBg: 'rgba(241, 245, 249, 0.85)',
      zoomFiller: 'rgba(2, 132, 199, 0.14)',
      zoomBorder: '#cbd5e1',
      polarSplit: 'rgba(15, 23, 42, 0.09)',
    };
  }

  function getOrCreate(domId) {
    if (typeof global.echarts === 'undefined') return null;
    const el = document.getElementById(domId);
    if (!el || el.offsetParent === null || el.clientWidth === 0 || el.clientHeight === 0) {
      return null;
    }
    let chart = instances.get(domId);
    if (chart && chart.isDisposed()) {
      instances.delete(domId);
      chart = null;
    }
    if (!chart) {
      chart = global.echarts.init(el, null, { renderer: 'canvas' });
      instances.set(domId, chart);

      if (typeof ResizeObserver !== 'undefined') {
        const ro = new ResizeObserver(() => {
          const inst = instances.get(domId);
          if (inst && !inst.isDisposed() && el.clientWidth > 0 && el.clientHeight > 0) {
            inst.resize();
          }
        });
        ro.observe(el);
        observers.set(domId, ro);
      }
    }
    return chart;
  }

  function resizeVisible() {
    instances.forEach((chart, domId) => {
      const el = document.getElementById(domId);
      if (chart && !chart.isDisposed() && el && el.offsetParent !== null && el.clientWidth > 0) {
        chart.resize();
      }
    });
  }

  function refreshAllThemes() {
    lastRenderers.forEach((fn) => {
      try {
        fn();
      } catch (_err) {
        // Ignora gráficos ocultos no momento da troca de tema
      }
    });
  }

  function fmt(v, digits = 2) {
    return global.QeeFmt ? global.QeeFmt.fmtNum(v, digits) : Number(v).toFixed(digits);
  }

  function baseTooltip(tk, extra = {}) {
    return Object.assign(
      {
        trigger: 'axis',
        backgroundColor: tk.tooltipBg,
        borderColor: tk.tooltipBorder,
        borderWidth: 1,
        textStyle: {
          color: tk.tooltipText,
          fontSize: 12,
          fontFamily: 'Inter, system-ui, sans-serif',
        },
        axisPointer: {
          type: 'line',
          lineStyle: { color: tk.muted, type: 'dashed' },
        },
      },
      extra
    );
  }

  // --------------------------------------------------------------------------
  // 1. Gauge de Fator de Potência Total (Tempo Real)
  // --------------------------------------------------------------------------
  function updateFpGauge(domId, { fp, qKvar, sKva, fpMin = 0.92 } = {}) {
    lastRenderers.set(domId, () => updateFpGauge(domId, { fp, qKvar, sKva, fpMin }));
    const chart = getOrCreate(domId);
    if (!chart) return;

    const tk = themeTokens();
    const val = typeof fp === 'number' && Number.isFinite(fp) ? Math.max(0, Math.min(1, fp)) : 0;
    const limite = typeof fpMin === 'number' && Number.isFinite(fpMin) ? Math.max(0.05, Math.min(0.99, fpMin)) : 0.92;
    const nat = global.QeeFmt ? global.QeeFmt.fpNatureza(qKvar, fp) : { label: '' };
    const lowLoad = typeof sKva === 'number' && sKva < 0.005;
    const detailColor = lowLoad ? tk.muted : val < limite ? COLORS.alert : COLORS.ok;

    chart.setOption(
      {
        animationDurationUpdate: 240,
        series: [
          {
            type: 'gauge',
            startAngle: 200,
            endAngle: -20,
            min: 0,
            max: 1,
            center: ['50%', '66%'],
            radius: '104%',
            splitNumber: 5,
            axisLine: {
              roundCap: true,
              lineStyle: {
                width: 11,
                color: [
                  [Math.max(0.02, limite - 0.04), COLORS.alert],
                  [limite, COLORS.warn],
                  [1, COLORS.ok],
                ],
              },
            },
            pointer: {
              icon: 'triangle',
              length: 9,
              width: 9,
              offsetCenter: [0, '-82%'],
              itemStyle: { color: tk.textStrong },
            },
            anchor: { show: false },
            axisTick: {
              distance: -11,
              length: 4,
              lineStyle: { color: tk.textStrong, width: 1, opacity: 0.35 },
            },
            splitLine: {
              distance: -11,
              length: 8,
              lineStyle: { color: tk.textStrong, width: 1.5, opacity: 0.5 },
            },
            axisLabel: { show: false },
            title: {
              offsetCenter: [0, '26%'],
              fontSize: 11,
              fontWeight: 600,
              color: tk.text,
            },
            detail: {
              valueAnimation: false,
              fontSize: 22,
              fontWeight: 700,
              fontFamily: 'JetBrains Mono, ui-monospace, monospace',
              color: detailColor,
              offsetCenter: [0, '-4%'],
              formatter: (v) => (lowLoad ? '—' : fmt(v, 3)),
            },
            data: [
              {
                value: val,
                name: lowLoad ? 'Sem carga' : nat.label,
              },
            ],
          },
        ],
      },
      true
    );
  }

  // --------------------------------------------------------------------------
  // 2. Forma de Onda — Tensão e Corrente (Tempo Real)
  // --------------------------------------------------------------------------
  function updateOscilloscope(domId, formaOnda, enabledChannels = { v_a: true, i_a: true }) {
    lastRenderers.set(domId, () => updateOscilloscope(domId, formaOnda, enabledChannels));
    const chart = getOrCreate(domId);
    if (!chart) return;

    const tk = themeTokens();
    if (!formaOnda) {
      chart.clear();
      return;
    }

    const taxaHz = Number(formaOnda.taxa_hz) || 7680;
    const channelDefs = [
      { key: 'v_a', name: 'Va (V)', color: COLORS.a, yAxisIndex: 0, width: 2.2, type: 'solid' },
      { key: 'v_b', name: 'Vb (V)', color: COLORS.b, yAxisIndex: 0, width: 2.0, type: 'solid' },
      { key: 'v_c', name: 'Vc (V)', color: COLORS.c, yAxisIndex: 0, width: 2.0, type: 'solid' },
      { key: 'i_a', name: 'Ia (A)', color: '#38bdf8', yAxisIndex: 1, width: 2.0, type: 'dashed' },
      { key: 'i_b', name: 'Ib (A)', color: '#2dd4bf', yAxisIndex: 1, width: 1.8, type: 'dashed' },
      { key: 'i_c', name: 'Ic (A)', color: '#f472b6', yAxisIndex: 1, width: 1.8, type: 'dashed' },
    ];

    let maxLen = 0;
    const series = [];
    let hasVoltage = false;
    let hasCurrent = false;

    channelDefs.forEach((def) => {
      const arr = formaOnda[def.key];
      if (!Array.isArray(arr) || arr.length === 0) return;
      if (enabledChannels && enabledChannels[def.key] === false) return;

      maxLen = Math.max(maxLen, arr.length);
      if (def.yAxisIndex === 0) hasVoltage = true;
      else hasCurrent = true;

      series.push({
        name: def.name,
        type: 'line',
        yAxisIndex: def.yAxisIndex,
        showSymbol: false,
        smooth: 0.15,
        data: arr,
        lineStyle: {
          width: def.width,
          color: def.color,
          type: def.type,
        },
        itemStyle: { color: def.color },
      });
    });

    if (maxLen === 0 || series.length === 0) {
      chart.clear();
      return;
    }

    const xLabels = Array.from({ length: maxLen }, (_, idx) => ((idx / taxaHz) * 1000).toFixed(2));

    chart.setOption(
      {
        animation: false,
        tooltip: baseTooltip(tk, {
          formatter: (params) => {
            if (!params || !params.length) return '';
            const tMs = params[0].axisValue;
            const lines = [`<div style="font-weight:600;margin-bottom:4px;">t = ${tMs} ms</div>`];
            params.forEach((p) => {
              const unit = p.seriesName.includes('(V)') ? 'V' : 'A';
              const digits = unit === 'V' ? 1 : 2;
              lines.push(
                `<div style="display:flex;justify-content:space-between;gap:14px;">` +
                  `<span>${p.marker}${p.seriesName.replace(/ \([VA]\)/, '')}</span>` +
                  `<strong style="font-family:JetBrains Mono,monospace;">${fmt(p.value, digits)} ${unit}</strong>` +
                `</div>`
              );
            });
            return lines.join('');
          },
        }),
        legend: {
          top: 0,
          left: 'center',
          textStyle: { color: tk.text, fontSize: 11 },
          itemWidth: 16,
          itemHeight: 8,
        },
        grid: {
          left: hasVoltage ? 54 : 18,
          right: hasCurrent ? 54 : 18,
          top: 50,
          bottom: 42,
        },
        xAxis: {
          type: 'category',
          data: xLabels,
          name: 'Tempo (ms)',
          nameLocation: 'middle',
          nameGap: 24,
          nameTextStyle: { color: tk.muted, fontSize: 11 },
          axisLine: { lineStyle: { color: tk.axisLine } },
          axisLabel: {
            color: tk.muted,
            fontSize: 10,
            interval: Math.max(1, Math.floor(maxLen / 8) - 1),
          },
          splitLine: { show: true, lineStyle: { color: tk.gridLine } },
        },
        yAxis: [
          {
            type: 'value',
            show: hasVoltage,
            name: 'Tensão (V)',
            nameGap: 10,
            nameTextStyle: { color: COLORS.a, fontSize: 11, padding: [0, 0, 0, 8] },
            axisLabel: { color: tk.muted, fontSize: 10 },
            axisLine: { show: true, lineStyle: { color: tk.axisLine } },
            splitLine: { lineStyle: { color: tk.gridLine } },
          },
          {
            type: 'value',
            show: hasCurrent,
            name: 'Corrente (A)',
            nameGap: 10,
            nameTextStyle: { color: '#38bdf8', fontSize: 11, padding: [0, 8, 0, 0] },
            axisLabel: { color: tk.muted, fontSize: 10 },
            axisLine: { show: true, lineStyle: { color: tk.axisLine } },
            splitLine: { show: !hasVoltage, lineStyle: { color: tk.gridLine } },
          },
        ],
        series,
      },
      true
    );
  }

  // --------------------------------------------------------------------------
  // 3. Diagrama Fasorial Trifásico (Assimetria entre Fases)
  // --------------------------------------------------------------------------
  function normalizeAngle360(deg) {
    if (typeof deg !== 'number' || !Number.isFinite(deg)) return 0;
    return ((deg % 360) + 360) % 360;
  }

  function updatePhasor(domId, { fases, tensaoNominal = 127.0 } = {}) {
    lastRenderers.set(domId, () => updatePhasor(domId, { fases, tensaoNominal }));
    const chart = getOrCreate(domId);
    if (!chart || !fases) return;

    const tk = themeTokens();
    const vList = [fases.a.v_rms, fases.b.v_rms, fases.c.v_rms].map((x) => Math.max(0, Number(x) || 0));
    const iList = [fases.a.i_rms, fases.b.i_rms, fases.c.i_rms].map((x) => Math.max(0, Number(x) || 0));

    const vScale = Math.max(tensaoNominal * 1.15, ...vList.map((v) => v * 1.08), 1);
    const iScale = Math.max(...iList.map((i) => i * 1.15), 0.1);

    const vectors = [
      { label: 'Va', kind: 'Tensão', unit: 'V', digits: 1, mag: fases.a.v_rms, deg: fases.a.angulo_v_deg, r: Math.min(1.0, (fases.a.v_rms || 0) / vScale), theta: normalizeAngle360(fases.a.angulo_v_deg), color: COLORS.a, dashed: false },
      { label: 'Vb', kind: 'Tensão', unit: 'V', digits: 1, mag: fases.b.v_rms, deg: fases.b.angulo_v_deg, r: Math.min(1.0, (fases.b.v_rms || 0) / vScale), theta: normalizeAngle360(fases.b.angulo_v_deg), color: COLORS.b, dashed: false },
      { label: 'Vc', kind: 'Tensão', unit: 'V', digits: 1, mag: fases.c.v_rms, deg: fases.c.angulo_v_deg, r: Math.min(1.0, (fases.c.v_rms || 0) / vScale), theta: normalizeAngle360(fases.c.angulo_v_deg), color: COLORS.c, dashed: false },
      { label: 'Ia', kind: 'Corrente', unit: 'A', digits: 2, mag: fases.a.i_rms, deg: fases.a.angulo_i_deg, r: Math.min(0.76, ((fases.a.i_rms || 0) / iScale) * 0.72), theta: normalizeAngle360(fases.a.angulo_i_deg), color: COLORS.a, dashed: true },
      { label: 'Ib', kind: 'Corrente', unit: 'A', digits: 2, mag: fases.b.i_rms, deg: fases.b.angulo_i_deg, r: Math.min(0.76, ((fases.b.i_rms || 0) / iScale) * 0.72), theta: normalizeAngle360(fases.b.angulo_i_deg), color: COLORS.b, dashed: true },
      { label: 'Ic', kind: 'Corrente', unit: 'A', digits: 2, mag: fases.c.i_rms, deg: fases.c.angulo_i_deg, r: Math.min(0.76, ((fases.c.i_rms || 0) / iScale) * 0.72), theta: normalizeAngle360(fases.c.angulo_i_deg), color: COLORS.c, dashed: true },
    ];

    chart.setOption(
      {
        animation: false,
        tooltip: {
          trigger: 'item',
          backgroundColor: tk.tooltipBg,
          borderColor: tk.tooltipBorder,
          borderWidth: 1,
          textStyle: { color: tk.tooltipText, fontSize: 12 },
          formatter: (params) => {
            const v = params.data && params.data.meta;
            if (!v) return '';
            return (
              `<div style="font-weight:700;color:${v.color};margin-bottom:2px;">${v.label} (${v.kind})</div>` +
              `<div style="font-family:JetBrains Mono,monospace;">Módulo: <strong>${fmt(v.mag, v.digits)} ${v.unit}</strong></div>` +
              `<div style="font-family:JetBrains Mono,monospace;">Ângulo: <strong>${fmt(v.deg, 1)}°</strong></div>`
            );
          },
        },
        polar: { center: ['50%', '50%'], radius: '78%' },
        angleAxis: {
          type: 'value',
          min: 0,
          max: 360,
          interval: 60,
          startAngle: 0,
          clockwise: false,
          axisLine: { lineStyle: { color: tk.axisLine } },
          axisTick: { show: false },
          splitLine: { lineStyle: { color: tk.polarSplit } },
          axisLabel: {
            color: tk.muted,
            fontSize: 10,
            fontFamily: 'JetBrains Mono, monospace',
            formatter: (val) => {
              if (val === 360) return '';
              const signed = val > 180 ? val - 360 : val;
              return `${signed > 0 ? '+' : ''}${signed}°`;
            },
          },
        },
        radiusAxis: {
          type: 'value',
          min: 0,
          max: 1.05,
          splitNumber: 3,
          axisLine: { show: false },
          axisTick: { show: false },
          axisLabel: { show: false },
          splitLine: { lineStyle: { color: tk.polarSplit, type: 'dashed' } },
        },
        series: [
          {
            type: 'custom',
            coordinateSystem: 'polar',
            silent: true,
            z: 3,
            renderItem: (params, api) => {
              const v = vectors[params.dataIndex];
              if (!v || v.r <= 0.01) return null;
              const origin = api.coord([0, 0]);
              const tip = api.coord([v.r, v.theta]);
              const dx = tip[0] - origin[0];
              const dy = tip[1] - origin[1];
              const len = Math.hypot(dx, dy);
              if (len < 4) return null;

              const ux = dx / len;
              const uy = dy / len;
              const headLen = v.dashed ? 8 : 10;
              const headWidth = v.dashed ? 4.2 : 5.2;

              const baseX = tip[0] - ux * headLen;
              const baseY = tip[1] - uy * headLen;
              const px = -uy * headWidth;
              const py = ux * headWidth;

              return {
                type: 'group',
                children: [
                  {
                    type: 'line',
                    shape: { x1: origin[0], y1: origin[1], x2: baseX, y2: baseY },
                    style: {
                      stroke: v.color,
                      lineWidth: v.dashed ? 1.8 : 2.8,
                      lineDash: v.dashed ? [5, 3] : null,
                      opacity: v.dashed ? 0.88 : 1,
                    },
                  },
                  {
                    type: 'polygon',
                    shape: {
                      points: [
                        [tip[0], tip[1]],
                        [baseX + px, baseY + py],
                        [baseX - px, baseY - py],
                      ],
                    },
                    style: { fill: v.color, opacity: v.dashed ? 0.88 : 1 },
                  },
                  {
                    type: 'text',
                    style: {
                      text: v.label,
                      x: tip[0] + ux * 13,
                      y: tip[1] + uy * 13,
                      fill: v.color,
                      font: v.dashed
                        ? '600 10px JetBrains Mono, monospace'
                        : '700 11px JetBrains Mono, monospace',
                      textAlign: 'center',
                      textVerticalAlign: 'middle',
                    },
                  },
                ],
              };
            },
            data: vectors.map((v) => [v.r, v.theta]),
          },
          {
            type: 'scatter',
            coordinateSystem: 'polar',
            z: 5,
            symbolSize: 12,
            itemStyle: { opacity: 0.01 },
            emphasis: {
              scale: 1.4,
              itemStyle: { opacity: 0.9, borderWidth: 2, borderColor: '#fff' },
            },
            data: vectors.map((v) => ({
              value: [v.r, v.theta],
              itemStyle: { color: v.color },
              meta: v,
            })),
          },
        ],
      },
      true
    );
  }

  // --------------------------------------------------------------------------
  // 4. Espectro Harmônico (2ª a 25ª ordem) — Aba Harmônicos
  // --------------------------------------------------------------------------
  function updateHarmonicsSpectrum(
    domId,
    { harmonicas, kind = 'v', phases = { a: true, b: true, c: true }, thdLimit = null, fNom = 60.0 } = {}
  ) {
    lastRenderers.set(domId, () =>
      updateHarmonicsSpectrum(domId, { harmonicas, kind, phases, thdLimit, fNom })
    );
    const chart = getOrCreate(domId);
    if (!chart) return;

    const tk = themeTokens();
    if (!harmonicas || !Array.isArray(harmonicas.ordens) || harmonicas.ordens.length === 0) {
      chart.clear();
      return;
    }

    const ordersArr = harmonicas.ordens;
    const xLabels = ordersArr.map((o) => `H${o}`);

    const phaseSpecs = [
      { key: 'a', field: `${kind}_a`, name: kind === 'v' ? 'Va' : 'Ia', color: COLORS.a },
      { key: 'b', field: `${kind}_b`, name: kind === 'v' ? 'Vb' : 'Ib', color: COLORS.b },
      { key: 'c', field: `${kind}_c`, name: kind === 'v' ? 'Vc' : 'Ic', color: COLORS.c },
    ];

    const series = [];
    phaseSpecs.forEach((sp) => {
      if (!phases[sp.key]) return;
      const raw = harmonicas[sp.field];
      if (!Array.isArray(raw) || raw.length === 0) return;
      series.push({
        name: sp.name,
        type: 'bar',
        barMaxWidth: 22,
        itemStyle: { color: sp.color, borderRadius: [3, 3, 0, 0] },
        data: ordersArr.map((_, i) => (typeof raw[i] === 'number' ? raw[i] : 0)),
      });
    });

    if (series.length === 0) {
      chart.clear();
      return;
    }

    if (typeof thdLimit === 'number' && Number.isFinite(thdLimit) && thdLimit > 0) {
      series[0].markLine = {
        symbol: 'none',
        silent: true,
        lineStyle: { color: COLORS.limit, type: 'dashed', width: 1.5 },
        label: {
          color: COLORS.limit,
          fontSize: 11,
          fontWeight: 600,
          position: 'insideEndTop',
          formatter: `Limite THD (${fmt(thdLimit, 1)}%)`,
        },
        data: [{ yAxis: thdLimit }],
      };
    }

    chart.setOption(
      {
        animationDurationUpdate: 220,
        tooltip: baseTooltip(tk, {
          trigger: 'axis',
          axisPointer: { type: 'shadow' },
          formatter: (params) => {
            if (!params || !params.length) return '';
            const idx = params[0].dataIndex;
            const order = ordersArr[idx];
            const hz = Math.round(order * fNom);
            const lines = [`<div style="font-weight:700;margin-bottom:4px;">${order}ª Harmônica (${hz} Hz)</div>`];
            params.forEach((p) => {
              lines.push(
                `<div style="display:flex;justify-content:space-between;gap:14px;">` +
                  `<span>${p.marker}${p.seriesName}</span>` +
                  `<strong style="font-family:JetBrains Mono,monospace;">${fmt(p.value, 2)}%</strong>` +
                `</div>`
              );
            });
            return lines.join('');
          },
        }),
        legend: {
          top: 0,
          right: 6,
          textStyle: { color: tk.text, fontSize: 11 },
        },
        grid: { left: 50, right: 18, top: 50, bottom: 32 },
        xAxis: {
          type: 'category',
          data: xLabels,
          axisLine: { lineStyle: { color: tk.axisLine } },
          axisLabel: { color: tk.text, fontSize: 10, fontFamily: 'JetBrains Mono, monospace' },
        },
        yAxis: {
          type: 'value',
          name: '% da fundamental',
          nameGap: 10,
          nameTextStyle: { color: tk.muted, fontSize: 11 },
          axisLabel: { color: tk.muted, fontSize: 10, formatter: '{value}%' },
          splitLine: { lineStyle: { color: tk.gridLine } },
        },
        series,
      },
      true
    );
  }

  // --------------------------------------------------------------------------
  // 5. Gráficos Históricos Interativos com Zoom (Aba Histórico)
  // --------------------------------------------------------------------------
  function historyCommonDataZoom(tk) {
    return [
      { type: 'inside', xAxisIndex: 0, filterMode: 'none' },
      {
        type: 'slider',
        xAxisIndex: 0,
        height: 20,
        bottom: 4,
        borderColor: tk.zoomBorder,
        backgroundColor: tk.zoomBg,
        fillerColor: tk.zoomFiller,
        handleStyle: { color: '#38bdf8' },
        textStyle: { color: tk.muted, fontSize: 10 },
      },
    ];
  }

  function historyToolbox(tk) {
    return {
      right: 4,
      top: -2,
      iconStyle: { borderColor: tk.muted },
      emphasis: { iconStyle: { borderColor: tk.textStrong } },
      feature: {
        restore: { title: 'Resetar zoom' },
        saveAsImage: { title: 'Salvar PNG', pixelRatio: 2 },
      },
    };
  }

  function formatHistAxisTime(isoStr, spanMs) {
    const d = new Date(isoStr);
    if (Number.isNaN(d.getTime())) return isoStr;
    if (spanMs > 24 * 3600 * 1000) {
      return d.toLocaleString('pt-BR', { day: '2-digit', month: '2-digit', hour: '2-digit', minute: '2-digit' });
    }
    if (spanMs <= 30 * 60 * 1000) {
      return d.toLocaleTimeString('pt-BR', { hour: '2-digit', minute: '2-digit', second: '2-digit' });
    }
    return d.toLocaleTimeString('pt-BR', { hour: '2-digit', minute: '2-digit' });
  }

  function buildHistoryTooltip(tk, pontos, unitBySeries, digitsBySeries) {
    return baseTooltip(tk, {
      formatter: (params) => {
        if (!params || !params.length) return '';
        const idx = params[0].dataIndex;
        const pt = pontos[idx];
        const header = pt ? global.QeeFmt.fmtDateTimeLocal(pt.timestamp, true) : params[0].axisValue;
        const lines = [`<div style="font-weight:600;margin-bottom:5px;">${header}</div>`];
        params.forEach((p) => {
          const unit = unitBySeries[p.seriesName] || '';
          const dig = digitsBySeries[p.seriesName] ?? 2;
          lines.push(
            `<div style="display:flex;justify-content:space-between;gap:14px;">` +
              `<span>${p.marker}${p.seriesName}</span>` +
              `<strong style="font-family:JetBrains Mono,monospace;">${fmt(p.value, dig)}${unit ? ' ' + unit : ''}</strong>` +
            `</div>`
          );
        });
        return lines.join('');
      },
    });
  }

  function updateHistoryVoltage(domId, { pontos = [], limites = null } = {}) {
    lastRenderers.set(domId, () => updateHistoryVoltage(domId, { pontos, limites }));
    const chart = getOrCreate(domId);
    if (!chart) return;
    if (!pontos.length) {
      chart.clear();
      return;
    }

    const tk = themeTokens();
    const spanMs = new Date(pontos[pontos.length - 1].timestamp) - new Date(pontos[0].timestamp);
    const xData = pontos.map((p) => formatHistAxisTime(p.timestamp, spanMs));

    const markData = [];
    if (limites) {
      markData.push({ yAxis: limites.tensao_min_v, name: 'Mín' });
      markData.push({ yAxis: limites.tensao_max_v, name: 'Máx' });
    }

    chart.setOption(
      {
        animationDuration: 240,
        tooltip: buildHistoryTooltip(
          tk,
          pontos,
          { 'Va (V)': 'V', 'Vb (V)': 'V', 'Vc (V)': 'V' },
          { 'Va (V)': 2, 'Vb (V)': 2, 'Vc (V)': 2 }
        ),
        toolbox: historyToolbox(tk),
        legend: { top: 2, left: 0, textStyle: { color: tk.text, fontSize: 11 } },
        grid: { left: 52, right: 20, top: 58, bottom: 54 },
        dataZoom: historyCommonDataZoom(tk),
        xAxis: {
          type: 'category',
          data: xData,
          axisLine: { lineStyle: { color: tk.axisLine } },
          axisLabel: { color: tk.muted, fontSize: 10 },
        },
        yAxis: {
          type: 'value',
          name: 'V RMS',
          nameGap: 10,
          scale: true,
          nameTextStyle: { color: tk.muted, fontSize: 11 },
          axisLabel: { color: tk.muted, fontSize: 10 },
          splitLine: { lineStyle: { color: tk.gridLine } },
        },
        series: [
          {
            name: 'Va (V)',
            type: 'line',
            showSymbol: pontos.length <= 40,
            symbolSize: 4,
            itemStyle: { color: COLORS.a },
            lineStyle: { width: 2 },
            data: pontos.map((p) => p.fases.a.v_rms),
            markLine: markData.length
              ? {
                  symbol: 'none',
                  silent: true,
                  lineStyle: { color: COLORS.limit, type: 'dashed', width: 1.2, opacity: 0.75 },
                  label: { color: COLORS.limit, fontSize: 10, position: 'insideEndTop', formatter: '{b}: {c} V' },
                  data: markData,
                }
              : undefined,
          },
          { name: 'Vb (V)', type: 'line', showSymbol: pontos.length <= 40, symbolSize: 4, itemStyle: { color: COLORS.b }, lineStyle: { width: 2 }, data: pontos.map((p) => p.fases.b.v_rms) },
          { name: 'Vc (V)', type: 'line', showSymbol: pontos.length <= 40, symbolSize: 4, itemStyle: { color: COLORS.c }, lineStyle: { width: 2 }, data: pontos.map((p) => p.fases.c.v_rms) },
        ],
      },
      true
    );
  }

  function updateHistoryCurrent(domId, { pontos = [] } = {}) {
    lastRenderers.set(domId, () => updateHistoryCurrent(domId, { pontos }));
    const chart = getOrCreate(domId);
    if (!chart) return;
    if (!pontos.length) {
      chart.clear();
      return;
    }

    const tk = themeTokens();
    const spanMs = new Date(pontos[pontos.length - 1].timestamp) - new Date(pontos[0].timestamp);
    const xData = pontos.map((p) => formatHistAxisTime(p.timestamp, spanMs));

    chart.setOption(
      {
        animationDuration: 240,
        tooltip: buildHistoryTooltip(
          tk,
          pontos,
          { 'Ia (A)': 'A', 'Ib (A)': 'A', 'Ic (A)': 'A', 'In Neutro (A)': 'A' },
          { 'Ia (A)': 3, 'Ib (A)': 3, 'Ic (A)': 3, 'In Neutro (A)': 3 }
        ),
        toolbox: historyToolbox(tk),
        legend: { top: 2, left: 0, textStyle: { color: tk.text, fontSize: 11 } },
        grid: { left: 52, right: 20, top: 58, bottom: 54 },
        dataZoom: historyCommonDataZoom(tk),
        xAxis: {
          type: 'category',
          data: xData,
          axisLine: { lineStyle: { color: tk.axisLine } },
          axisLabel: { color: tk.muted, fontSize: 10 },
        },
        yAxis: {
          type: 'value',
          name: 'A RMS',
          nameGap: 10,
          min: 0,
          nameTextStyle: { color: tk.muted, fontSize: 11 },
          axisLabel: { color: tk.muted, fontSize: 10 },
          splitLine: { lineStyle: { color: tk.gridLine } },
        },
        series: [
          { name: 'Ia (A)', type: 'line', showSymbol: pontos.length <= 40, symbolSize: 4, itemStyle: { color: COLORS.a }, lineStyle: { width: 2 }, data: pontos.map((p) => p.fases.a.i_rms) },
          { name: 'Ib (A)', type: 'line', showSymbol: pontos.length <= 40, symbolSize: 4, itemStyle: { color: COLORS.b }, lineStyle: { width: 2 }, data: pontos.map((p) => p.fases.b.i_rms) },
          { name: 'Ic (A)', type: 'line', showSymbol: pontos.length <= 40, symbolSize: 4, itemStyle: { color: COLORS.c }, lineStyle: { width: 2 }, data: pontos.map((p) => p.fases.c.i_rms) },
          { name: 'In Neutro (A)', type: 'line', showSymbol: pontos.length <= 40, symbolSize: 4, itemStyle: { color: COLORS.n }, lineStyle: { width: 2, type: 'dashed' }, data: pontos.map((p) => p.neutro.i_rms) },
        ],
      },
      true
    );
  }

  function updateHistoryPower(domId, { pontos = [], limites = null } = {}) {
    lastRenderers.set(domId, () => updateHistoryPower(domId, { pontos, limites }));
    const chart = getOrCreate(domId);
    if (!chart) return;
    if (!pontos.length) {
      chart.clear();
      return;
    }

    const tk = themeTokens();
    const spanMs = new Date(pontos[pontos.length - 1].timestamp) - new Date(pontos[0].timestamp);
    const xData = pontos.map((p) => formatHistAxisTime(p.timestamp, spanMs));

    chart.setOption(
      {
        animationDuration: 240,
        tooltip: buildHistoryTooltip(
          tk,
          pontos,
          { 'P (kW)': 'kW', 'Q (kVAR)': 'kVAR', 'S (kVA)': 'kVA', FP: '' },
          { 'P (kW)': 3, 'Q (kVAR)': 3, 'S (kVA)': 3, FP: 3 }
        ),
        toolbox: historyToolbox(tk),
        legend: { top: 2, left: 0, textStyle: { color: tk.text, fontSize: 11 } },
        grid: { left: 54, right: 54, top: 58, bottom: 54 },
        dataZoom: historyCommonDataZoom(tk),
        xAxis: {
          type: 'category',
          data: xData,
          axisLine: { lineStyle: { color: tk.axisLine } },
          axisLabel: { color: tk.muted, fontSize: 10 },
        },
        yAxis: [
          {
            type: 'value',
            name: 'Potência',
            nameGap: 10,
            nameTextStyle: { color: tk.muted, fontSize: 11 },
            axisLabel: { color: tk.muted, fontSize: 10 },
            splitLine: { lineStyle: { color: tk.gridLine } },
          },
          {
            type: 'value',
            name: 'FP',
            nameGap: 10,
            min: 0,
            max: 1.05,
            nameTextStyle: { color: COLORS.fp, fontSize: 11 },
            axisLabel: { color: tk.muted, fontSize: 10, formatter: (v) => (v <= 1 ? v.toFixed(1) : '') },
            splitLine: { show: false },
          },
        ],
        series: [
          { name: 'P (kW)', type: 'line', yAxisIndex: 0, showSymbol: pontos.length <= 40, symbolSize: 4, itemStyle: { color: COLORS.p }, lineStyle: { width: 2.2 }, areaStyle: { color: 'rgba(56, 189, 248, 0.08)' }, data: pontos.map((p) => p.totais.p_kw) },
          { name: 'Q (kVAR)', type: 'line', yAxisIndex: 0, showSymbol: pontos.length <= 40, symbolSize: 4, itemStyle: { color: COLORS.q }, lineStyle: { width: 1.8 }, data: pontos.map((p) => p.totais.q_kvar) },
          { name: 'S (kVA)', type: 'line', yAxisIndex: 0, showSymbol: pontos.length <= 40, symbolSize: 4, itemStyle: { color: COLORS.s }, lineStyle: { width: 1.8, type: 'dashed' }, data: pontos.map((p) => p.totais.s_kva) },
          {
            name: 'FP',
            type: 'line',
            yAxisIndex: 1,
            showSymbol: pontos.length <= 40,
            symbolSize: 4,
            itemStyle: { color: COLORS.fp },
            lineStyle: { width: 2 },
            data: pontos.map((p) => p.totais.fp),
            markLine: limites
              ? {
                  symbol: 'none',
                  silent: true,
                  lineStyle: { color: COLORS.limit, type: 'dashed', width: 1.2, opacity: 0.7 },
                  label: { color: COLORS.limit, fontSize: 10, position: 'insideStartTop', formatter: 'FP mín: {c}' },
                  data: [{ yAxis: limites.fp_min }],
                }
              : undefined,
          },
        ],
      },
      true
    );
  }

  function updateHistoryQuality(domId, { pontos = [], metric = 'frequencia', limites = null } = {}) {
    lastRenderers.set(domId, () => updateHistoryQuality(domId, { pontos, metric, limites }));
    const chart = getOrCreate(domId);
    if (!chart) return;
    if (!pontos.length) {
      chart.clear();
      return;
    }

    const tk = themeTokens();
    const spanMs = new Date(pontos[pontos.length - 1].timestamp) - new Date(pontos[0].timestamp);
    const xData = pontos.map((p) => formatHistAxisTime(p.timestamp, spanMs));

    let yName = '';
    let scale = false;
    let series = [];
    let unitMap = {};
    let digitMap = {};

    if (metric === 'frequencia') {
      yName = 'Hz';
      scale = true;
      unitMap = { 'Frequência (Hz)': 'Hz' };
      digitMap = { 'Frequência (Hz)': 3 };
      const markData = [];
      if (limites) {
        markData.push({ yAxis: limites.frequencia_min_hz, name: 'Mín' });
        markData.push({ yAxis: limites.frequencia_max_hz, name: 'Máx' });
      }
      series = [
        {
          name: 'Frequência (Hz)',
          type: 'line',
          showSymbol: pontos.length <= 40,
          symbolSize: 4,
          itemStyle: { color: COLORS.freq },
          lineStyle: { width: 2.2 },
          areaStyle: { color: 'rgba(56, 189, 248, 0.1)' },
          data: pontos.map((p) => p.frequencia_hz),
          markLine: markData.length
            ? {
                symbol: 'none',
                silent: true,
                lineStyle: { color: COLORS.limit, type: 'dashed', width: 1.2, opacity: 0.75 },
                label: { color: COLORS.limit, fontSize: 10, position: 'insideEndTop', formatter: '{b}: {c} Hz' },
                data: markData,
              }
            : undefined,
        },
      ];
    } else if (metric === 'thd_v') {
      yName = 'THD V (%)';
      unitMap = { 'THD Va': '%', 'THD Vb': '%', 'THD Vc': '%' };
      digitMap = { 'THD Va': 2, 'THD Vb': 2, 'THD Vc': 2 };
      series = [
        {
          name: 'THD Va',
          type: 'line',
          showSymbol: pontos.length <= 40,
          itemStyle: { color: COLORS.a },
          lineStyle: { width: 2 },
          data: pontos.map((p) => p.fases.a.thd_v_pct),
          markLine: limites
            ? {
                symbol: 'none',
                silent: true,
                lineStyle: { color: COLORS.limit, type: 'dashed', width: 1.2 },
                label: { color: COLORS.limit, fontSize: 10, position: 'insideEndTop', formatter: 'Máx: {c}%' },
                data: [{ yAxis: limites.thd_v_max_pct }],
              }
            : undefined,
        },
        { name: 'THD Vb', type: 'line', showSymbol: pontos.length <= 40, itemStyle: { color: COLORS.b }, lineStyle: { width: 2 }, data: pontos.map((p) => p.fases.b.thd_v_pct) },
        { name: 'THD Vc', type: 'line', showSymbol: pontos.length <= 40, itemStyle: { color: COLORS.c }, lineStyle: { width: 2 }, data: pontos.map((p) => p.fases.c.thd_v_pct) },
      ];
    } else if (metric === 'thd_i') {
      yName = 'THD I (%)';
      unitMap = { 'THD Ia': '%', 'THD Ib': '%', 'THD Ic': '%' };
      digitMap = { 'THD Ia': 2, 'THD Ib': 2, 'THD Ic': 2 };
      series = [
        {
          name: 'THD Ia',
          type: 'line',
          showSymbol: pontos.length <= 40,
          itemStyle: { color: COLORS.a },
          lineStyle: { width: 2 },
          data: pontos.map((p) => p.fases.a.thd_i_pct),
          markLine: limites
            ? {
                symbol: 'none',
                silent: true,
                lineStyle: { color: COLORS.limit, type: 'dashed', width: 1.2 },
                label: { color: COLORS.limit, fontSize: 10, position: 'insideEndTop', formatter: 'Máx: {c}%' },
                data: [{ yAxis: limites.thd_i_max_pct }],
              }
            : undefined,
        },
        { name: 'THD Ib', type: 'line', showSymbol: pontos.length <= 40, itemStyle: { color: COLORS.b }, lineStyle: { width: 2 }, data: pontos.map((p) => p.fases.b.thd_i_pct) },
        { name: 'THD Ic', type: 'line', showSymbol: pontos.length <= 40, itemStyle: { color: COLORS.c }, lineStyle: { width: 2 }, data: pontos.map((p) => p.fases.c.thd_i_pct) },
      ];
    } else {
      yName = 'Assimetria (%)';
      unitMap = { 'Assimetria V': '%', 'Assimetria I': '%' };
      digitMap = { 'Assimetria V': 2, 'Assimetria I': 2 };
      series = [
        {
          name: 'Assimetria V',
          type: 'line',
          showSymbol: pontos.length <= 40,
          itemStyle: { color: COLORS.a },
          lineStyle: { width: 2.2 },
          data: pontos.map((p) => p.totais.assimetria_v_pct),
          markLine: limites
            ? {
                symbol: 'none',
                silent: true,
                lineStyle: { color: COLORS.limit, type: 'dashed', width: 1.2 },
                label: { color: COLORS.limit, fontSize: 10, position: 'insideEndTop', formatter: 'Máx V: {c}%' },
                data: [{ yAxis: limites.assimetria_v_max_pct }],
              }
            : undefined,
        },
        { name: 'Assimetria I', type: 'line', showSymbol: pontos.length <= 40, itemStyle: { color: COLORS.c }, lineStyle: { width: 2, type: 'dashed' }, data: pontos.map((p) => p.totais.assimetria_i_pct) },
      ];
    }

    chart.setOption(
      {
        animationDuration: 240,
        tooltip: buildHistoryTooltip(tk, pontos, unitMap, digitMap),
        toolbox: historyToolbox(tk),
        legend: { top: 2, left: 0, textStyle: { color: tk.text, fontSize: 11 } },
        grid: { left: 54, right: 20, top: 58, bottom: 54 },
        dataZoom: historyCommonDataZoom(tk),
        xAxis: {
          type: 'category',
          data: xData,
          axisLine: { lineStyle: { color: tk.axisLine } },
          axisLabel: { color: tk.muted, fontSize: 10 },
        },
        yAxis: {
          type: 'value',
          name: yName,
          nameGap: 10,
          scale,
          min: scale ? undefined : 0,
          nameTextStyle: { color: tk.muted, fontSize: 11 },
          axisLabel: { color: tk.muted, fontSize: 10 },
          splitLine: { lineStyle: { color: tk.gridLine } },
        },
        series,
      },
      true
    );
  }

  window.addEventListener('resize', () => {
    resizeVisible();
  });

  global.QeeCharts = {
    COLORS,
    resizeVisible,
    refreshAllThemes,
    updateFpGauge,
    updateOscilloscope,
    updatePhasor,
    updateHarmonicsSpectrum,
    updateHistoryVoltage,
    updateHistoryCurrent,
    updateHistoryPower,
    updateHistoryQuality,
  };
})(window);
