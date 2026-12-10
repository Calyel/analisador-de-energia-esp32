/**
 * Controlador principal Alpine.js do Dashboard — Analisador QEE.
 *
 * Enxuto e focado nos requisitos do projeto:
 * Tempo Real (polling 1,5 s), Harmônicos, Histórico, Conformidade e Relatórios.
 */
(function (global) {
  'use strict';

  const STORAGE_KEYS = {
    theme: 'qee_theme',
    device: 'qee_device_id',
  };

  const POLL_INTERVAL_MS = 1500;

  const DEFAULT_LIMITES_FORM = {
    v_tol_pct: 10.0,
    freq_tol_hz: 0.5,
    fp_min: 0.92,
    thd_v_max_pct: 8.0,
    thd_i_max_pct: 15.0,
    assimetria_v_max_pct: 3.0,
  };

  const VALID_TABS = new Set(['realtime', 'harmonics', 'history', 'compliance']);

  function createDashboardState() {
    return {
      fmt: global.QeeFmt,

      // Tema & UI global
      darkMode: true,
      activeTab: 'realtime',
      toasts: [],
      _toastSeq: 0,

      // Saúde da API
      apiHealth: { status: 'loading', database: 'loading' },

      // Dispositivos
      dispositivos: [],
      dispositivosLoading: true,
      dispositivosError: null,
      selectedDeviceId: '',

      // Polling Tempo Real
      pollingPaused: false,
      _pollTimer: null,
      _healthTimer: null,
      _pollAbort: null,
      _histAbort: null,
      _compAbort: null,

      // Estado Tempo Real
      atual: null,
      atualLoading: true,
      semMedicoes: false,
      liveError: null,

      // Forma de Onda
      oscFrozen: false,
      oscSnapshot: null,
      oscChannels: {
        v_a: true,
        i_a: true,
        v_b: false,
        i_b: false,
        v_c: false,
        i_c: false,
      },

      // Harmônicos
      harmKind: 'v', // 'v' | 'i'
      harmPhases: { a: true, b: true, c: true },

      // Limites de Referência
      limites: null,
      limitesForm: { ...DEFAULT_LIMITES_FORM },
      limitesSaving: false,
      limitesError: null,

      // Histórico (bucket sempre 'auto' no backend)
      histPreset: '1h', // 1h | 24h | 7d | 30d | custom
      histInicioLocal: '',
      histFimLocal: '',
      histLoading: false,
      histError: null,
      historico: null,
      histQualityMetric: 'frequencia', // frequencia | thd_v | thd_i | assimetria
      histLoadedForDevice: null,

      // Conformidade & Relatórios
      compPreset: '24h', // 1h | 24h | 7d | 30d | custom
      compInicioLocal: '',
      compFimLocal: '',
      compLoading: false,
      compError: null,
      conformidade: null,

      relatorios: [],
      relatoriosLoading: false,
      relatoriosError: null,
      generatingFormat: null, // 'pdf' | 'csv' | null
      confirmDeleteId: null,

      // ======================================================================
      // Ciclo de vida
      // ======================================================================
      async init() {
        const savedTheme = localStorage.getItem(STORAGE_KEYS.theme);
        this.darkMode = savedTheme ? savedTheme === 'dark' : true;
        this._applyThemeClass();

        const hashTab = (window.location.hash || '').replace('#', '').trim();
        if (VALID_TABS.has(hashTab)) {
          this.activeTab = hashTab;
        }

        this._syncRangeInputs('hist', this.histPreset);
        this._syncRangeInputs('comp', this.compPreset);

        document.addEventListener('visibilitychange', () => {
          if (document.hidden) {
            this._clearPollTimer();
          } else if (!this.pollingPaused && this.selectedDeviceId) {
            this.fetchAtual();
          }
        });

        window.addEventListener('hashchange', () => {
          const t = (window.location.hash || '').replace('#', '').trim();
          if (VALID_TABS.has(t) && t !== this.activeTab) {
            this.setTab(t, false);
          }
        });

        this.fetchHealth();
        this._healthTimer = setInterval(() => this.fetchHealth(), 30000);

        await this.loadDispositivos();

        if (this.selectedDeviceId) {
          await this.loadLimites();
          await this.fetchAtual();
          if (this.activeTab === 'history') {
            this.loadHistorico();
          } else if (this.activeTab === 'compliance') {
            this.loadConformidade();
            this.loadRelatorios();
          }
        }
      },

      // ======================================================================
      // Tema & Notificações
      // ======================================================================
      toggleTheme() {
        this.darkMode = !this.darkMode;
        localStorage.setItem(STORAGE_KEYS.theme, this.darkMode ? 'dark' : 'light');
        this._applyThemeClass();
        this.$nextTick(() => {
          global.QeeCharts.refreshAllThemes();
        });
      },

      _applyThemeClass() {
        document.documentElement.classList.toggle('dark', this.darkMode);
      },

      pushToast(message, type = 'info', extra = {}) {
        const id = ++this._toastSeq;
        this.toasts.push({
          id,
          message,
          type,
          actionLabel: extra.actionLabel || null,
          actionHref: extra.actionHref || null,
        });
        setTimeout(() => this.dismissToast(id), extra.duration || 5000);
      },

      dismissToast(id) {
        this.toasts = this.toasts.filter((t) => t.id !== id);
      },

      // ======================================================================
      // Navegação de Abas
      // ======================================================================
      setTab(tab, updateHash = true) {
        if (!VALID_TABS.has(tab)) return;
        this.activeTab = tab;
        if (updateHash) {
          history.replaceState(null, '', `#${tab}`);
        }

        this.$nextTick(() => {
          global.QeeCharts.resizeVisible();
          if (tab === 'realtime') {
            this.renderRealtimeCharts();
          } else if (tab === 'harmonics') {
            this.renderHarmonicsCharts();
          } else if (tab === 'history') {
            if (!this.historico || this.histLoadedForDevice !== this.selectedDeviceId) {
              this.loadHistorico();
            } else {
              this.renderHistoryCharts();
            }
          } else if (tab === 'compliance') {
            if (!this.conformidade) {
              this.loadConformidade();
            }
            this.loadRelatorios();
          }
        });
      },

      // ======================================================================
      // Saúde da API e Dispositivos
      // ======================================================================
      async fetchHealth() {
        try {
          const data = await global.QeeApi.getHealth();
          this.apiHealth = data || { status: 'ok', database: 'ok' };
        } catch (_err) {
          this.apiHealth = { status: 'offline', database: 'error' };
        }
      },

      async loadDispositivos() {
        this.dispositivosLoading = true;
        this.dispositivosError = null;
        try {
          const list = await global.QeeApi.getDispositivos();
          this.dispositivos = Array.isArray(list) ? list : [];

          const urlDevice = new URLSearchParams(window.location.search).get('device_id');
          const savedDevice = localStorage.getItem(STORAGE_KEYS.device);
          const ids = new Set(this.dispositivos.map((d) => d.device_id));

          if (urlDevice && ids.has(urlDevice)) {
            this.selectedDeviceId = urlDevice;
          } else if (savedDevice && ids.has(savedDevice)) {
            this.selectedDeviceId = savedDevice;
          } else {
            const firstActive = this.dispositivos.find((d) => d.ativo) || this.dispositivos[0];
            this.selectedDeviceId = firstActive ? firstActive.device_id : '';
          }
        } catch (err) {
          this.dispositivosError = err.message || 'Erro ao carregar dispositivos.';
        } finally {
          this.dispositivosLoading = false;
        }
      },

      get selectedDevice() {
        return this.dispositivos.find((d) => d.device_id === this.selectedDeviceId) || null;
      },

      async onDeviceChange() {
        this._clearPollTimer();
        if (this._pollAbort) this._pollAbort.abort();
        if (this._histAbort) this._histAbort.abort();
        if (this._compAbort) this._compAbort.abort();

        localStorage.setItem(STORAGE_KEYS.device, this.selectedDeviceId);

        this.atual = null;
        this.atualLoading = true;
        this.semMedicoes = false;
        this.liveError = null;
        this.oscFrozen = false;
        this.oscSnapshot = null;
        this.historico = null;
        this.histLoadedForDevice = null;
        this.conformidade = null;
        this.relatorios = [];
        this.limites = null;

        if (!this.selectedDeviceId) return;

        await this.loadLimites();
        await this.fetchAtual();
        if (this.activeTab === 'history') {
          this.loadHistorico();
        } else if (this.activeTab === 'compliance') {
          this.loadConformidade();
          this.loadRelatorios();
        }
      },

      // ======================================================================
      // Polling Tempo Real
      // ======================================================================
      togglePolling() {
        this.pollingPaused = !this.pollingPaused;
        if (this.pollingPaused) {
          this._clearPollTimer();
        } else {
          this.fetchAtual();
        }
      },

      _clearPollTimer() {
        if (this._pollTimer) {
          clearTimeout(this._pollTimer);
          this._pollTimer = null;
        }
      },

      _scheduleNextPoll() {
        this._clearPollTimer();
        if (this.pollingPaused || document.hidden || !this.selectedDeviceId) return;
        this._pollTimer = setTimeout(() => this.fetchAtual(), POLL_INTERVAL_MS);
      },

      async fetchAtual() {
        if (!this.selectedDeviceId) return;
        const requestedDevice = this.selectedDeviceId;

        if (this._pollAbort) this._pollAbort.abort();
        this._pollAbort = new AbortController();

        try {
          const data = await global.QeeApi.getMedicaoAtual(requestedDevice, this._pollAbort.signal);
          if (requestedDevice !== this.selectedDeviceId) return;

          this.atual = data;
          this.semMedicoes = false;
          this.liveError = null;
          this.atualLoading = false;

          const dev = this.dispositivos.find((d) => d.device_id === requestedDevice);
          if (dev) {
            dev.online = Boolean(data.online);
            dev.ultima_medicao_em = data.timestamp;
          }

          if (!this.oscFrozen) {
            this.oscSnapshot = data.forma_onda || null;
          }

          this.$nextTick(() => {
            if (this.activeTab === 'realtime') {
              this.renderRealtimeCharts();
            } else if (this.activeTab === 'harmonics') {
              this.renderHarmonicsCharts();
            }
          });
        } catch (err) {
          if (err && err.name === 'AbortError') return;
          if (requestedDevice !== this.selectedDeviceId) return;

          this.atualLoading = false;
          if (err instanceof global.QeeApi.ApiError && err.status === 404 && err.code === 'sem_medicoes') {
            this.semMedicoes = true;
            this.atual = null;
            this.liveError = null;
          } else {
            this.liveError = err.message || 'Falha ao atualizar leitura.';
          }
        } finally {
          this._scheduleNextPoll();
        }
      },

      // ======================================================================
      // Renderização — Tempo Real
      // ======================================================================
      renderRealtimeCharts() {
        if (!this.atual) return;
        const a = this.atual;
        const lim = this.limites;
        const vNom = (lim && lim.tensao_nominal_v) || (this.selectedDevice && this.selectedDevice.tensao_nominal_v) || 127.0;

        global.QeeCharts.updateFpGauge('chart-fp-gauge', {
          fp: a.totais.fp,
          qKvar: a.totais.q_kvar,
          sKva: a.totais.s_kva,
          fpMin: lim ? lim.fp_min : 0.92,
        });

        const wf = this.activeWaveform;
        if (this.hasWaveformData(wf)) {
          global.QeeCharts.updateOscilloscope('chart-oscilloscope', wf, this.oscChannels);
        }

        global.QeeCharts.updatePhasor('chart-phasor', {
          fases: a.fases,
          tensaoNominal: vNom,
        });
      },

      toggleOscFreeze() {
        this.oscFrozen = !this.oscFrozen;
        if (!this.oscFrozen && this.atual) {
          this.oscSnapshot = this.atual.forma_onda || null;
        }
        this.$nextTick(() => this.renderRealtimeCharts());
      },

      toggleOscChannel(ch) {
        this.oscChannels[ch] = !this.oscChannels[ch];
        this.$nextTick(() => {
          const wf = this.activeWaveform;
          if (this.hasWaveformData(wf)) {
            global.QeeCharts.updateOscilloscope('chart-oscilloscope', wf, this.oscChannels);
          }
        });
      },

      get activeWaveform() {
        return this.oscFrozen ? this.oscSnapshot : this.atual ? this.atual.forma_onda : null;
      },

      hasWaveformData(wf) {
        if (!wf) return false;
        return ['v_a', 'i_a', 'v_b', 'i_b', 'v_c', 'i_c'].some(
          (k) => Array.isArray(wf[k]) && wf[k].length > 0
        );
      },

      availableOscChannels() {
        const wf = this.activeWaveform;
        if (!wf) return [];
        const defs = [
          { key: 'v_a', label: 'Va', color: '#f59e0b' },
          { key: 'i_a', label: 'Ia', color: '#38bdf8' },
          { key: 'v_b', label: 'Vb', color: '#06b6d4' },
          { key: 'i_b', label: 'Ib', color: '#2dd4bf' },
          { key: 'v_c', label: 'Vc', color: '#a855f7' },
          { key: 'i_c', label: 'Ic', color: '#f472b6' },
        ];
        return defs.filter((d) => Array.isArray(wf[d.key]) && wf[d.key].length > 0);
      },

      get phaseCards() {
        if (!this.atual) return [];
        const f = this.atual.fases;
        return [
          { key: 'a', label: 'Fase A', accent: 'phase-accent-a', dot: 'bg-amber-400', text: 'text-amber-500 dark:text-amber-400', data: f.a },
          { key: 'b', label: 'Fase B', accent: 'phase-accent-b', dot: 'bg-cyan-400', text: 'text-cyan-500 dark:text-cyan-400', data: f.b },
          { key: 'c', label: 'Fase C', accent: 'phase-accent-c', dot: 'bg-purple-400', text: 'text-purple-500 dark:text-purple-400', data: f.c },
        ];
      },

      // ======================================================================
      // Renderização — Harmônicos
      // ======================================================================
      hasHarmonicsData() {
        const h = this.atual && this.atual.harmonicas;
        return Boolean(h && Array.isArray(h.ordens) && h.ordens.length > 0);
      },

      harmonicChannelAvailable(phaseKey) {
        const h = this.atual && this.atual.harmonicas;
        if (!h) return false;
        const arr = h[`${this.harmKind}_${phaseKey}`];
        return Array.isArray(arr) && arr.length > 0;
      },

      setHarmKind(kind) {
        this.harmKind = kind;
        this.$nextTick(() => this.renderHarmonicsCharts());
      },

      toggleHarmPhase(phaseKey) {
        this.harmPhases[phaseKey] = !this.harmPhases[phaseKey];
        this.$nextTick(() => this.renderHarmonicsCharts());
      },

      renderHarmonicsCharts() {
        if (!this.atual || !this.hasHarmonicsData()) return;
        const lim = this.limites;
        const fNom = (lim && lim.frequencia_nominal_hz) || (this.selectedDevice && this.selectedDevice.frequencia_nominal_hz) || 60.0;
        const thdLimit = lim
          ? this.harmKind === 'v'
            ? lim.thd_v_max_pct
            : lim.thd_i_max_pct
          : this.harmKind === 'v'
            ? 8.0
            : 15.0;

        global.QeeCharts.updateHarmonicsSpectrum('chart-harmonics-spectrum', {
          harmonicas: this.atual.harmonicas,
          kind: this.harmKind,
          phases: this.harmPhases,
          thdLimit,
          fNom,
        });
      },

      // ======================================================================
      // Histórico
      // ======================================================================
      _syncRangeInputs(prefix, presetKey) {
        if (presetKey === 'custom') return;
        const range = global.QeeFmt.presetRangeUtc(presetKey);
        if (prefix === 'hist') {
          this.histInicioLocal = global.QeeFmt.toDateTimeLocalInput(range.inicioDate);
          this.histFimLocal = global.QeeFmt.toDateTimeLocalInput(range.fimDate);
        } else {
          this.compInicioLocal = global.QeeFmt.toDateTimeLocalInput(range.inicioDate);
          this.compFimLocal = global.QeeFmt.toDateTimeLocalInput(range.fimDate);
        }
      },

      _resolveRangeUtc(prefix) {
        const preset = prefix === 'hist' ? this.histPreset : this.compPreset;
        if (preset !== 'custom') {
          const range = global.QeeFmt.presetRangeUtc(preset);
          if (prefix === 'hist') {
            this.histInicioLocal = global.QeeFmt.toDateTimeLocalInput(range.inicioDate);
            this.histFimLocal = global.QeeFmt.toDateTimeLocalInput(range.fimDate);
          } else {
            this.compInicioLocal = global.QeeFmt.toDateTimeLocalInput(range.inicioDate);
            this.compFimLocal = global.QeeFmt.toDateTimeLocalInput(range.fimDate);
          }
          return { inicio: range.inicio, fim: range.fim };
        }
        const inicioLocal = prefix === 'hist' ? this.histInicioLocal : this.compInicioLocal;
        const fimLocal = prefix === 'hist' ? this.histFimLocal : this.compFimLocal;
        const inicio = global.QeeFmt.localInputToIsoUtc(inicioLocal);
        const fim = global.QeeFmt.localInputToIsoUtc(fimLocal);
        if (!inicio || !fim) {
          throw new Error('Preencha as datas de início e fim do período.');
        }
        if (new Date(inicio) >= new Date(fim)) {
          throw new Error('A data de início deve ser anterior à data de fim.');
        }
        return { inicio, fim };
      },

      selectHistPreset(preset) {
        this.histPreset = preset;
        if (preset !== 'custom') {
          this._syncRangeInputs('hist', preset);
          this.loadHistorico();
        }
      },

      async loadHistorico() {
        if (!this.selectedDeviceId) return;
        this.histError = null;
        let range;
        try {
          range = this._resolveRangeUtc('hist');
        } catch (err) {
          this.histError = err.message;
          return;
        }

        if (this._histAbort) this._histAbort.abort();
        this._histAbort = new AbortController();
        const requestedDevice = this.selectedDeviceId;

        this.histLoading = true;
        try {
          const data = await global.QeeApi.getHistorico(
            {
              deviceId: requestedDevice,
              inicio: range.inicio,
              fim: range.fim,
              bucket: 'auto',
            },
            this._histAbort.signal
          );
          if (requestedDevice !== this.selectedDeviceId) return;

          this.historico = data;
          this.histLoadedForDevice = requestedDevice;
          this.$nextTick(() => this.renderHistoryCharts());
        } catch (err) {
          if (err && err.name === 'AbortError') return;
          this.histError = err.message || 'Erro ao consultar histórico.';
        } finally {
          this.histLoading = false;
        }
      },

      setHistQualityMetric(metric) {
        this.histQualityMetric = metric;
        this.$nextTick(() => {
          if (this.historico && this.historico.pontos && this.historico.pontos.length) {
            global.QeeCharts.updateHistoryQuality('chart-hist-quality', {
              pontos: this.historico.pontos,
              metric: this.histQualityMetric,
              limites: this.limites,
            });
          }
        });
      },

      renderHistoryCharts() {
        const pontos = (this.historico && this.historico.pontos) || [];
        if (!pontos.length) return;
        global.QeeCharts.updateHistoryVoltage('chart-hist-voltage', { pontos, limites: this.limites });
        global.QeeCharts.updateHistoryCurrent('chart-hist-current', { pontos });
        global.QeeCharts.updateHistoryPower('chart-hist-power', { pontos, limites: this.limites });
        global.QeeCharts.updateHistoryQuality('chart-hist-quality', {
          pontos,
          metric: this.histQualityMetric,
          limites: this.limites,
        });
      },

      // ======================================================================
      // Limites de Referência
      // ======================================================================
      async loadLimites() {
        if (!this.selectedDeviceId) return;
        this.limitesError = null;
        try {
          const data = await global.QeeApi.getLimites(this.selectedDeviceId);
          this.limites = data;
          this._syncLimitesForm(data);
        } catch (err) {
          this.limitesError = err.message || 'Não foi possível carregar os limites.';
        }
      },

      _syncLimitesForm(data) {
        if (!data) return;
        this.limitesForm = {
          v_tol_pct: Number(data.v_tol_pct),
          freq_tol_hz: Number(data.freq_tol_hz),
          fp_min: Number(data.fp_min),
          thd_v_max_pct: Number(data.thd_v_max_pct),
          thd_i_max_pct: Number(data.thd_i_max_pct),
          assimetria_v_max_pct: Number(data.assimetria_v_max_pct),
        };
      },

      get previewVoltageBounds() {
        const vNom = (this.limites && this.limites.tensao_nominal_v) || (this.selectedDevice && this.selectedDevice.tensao_nominal_v) || 127.0;
        const tol = Number(this.limitesForm.v_tol_pct) || 0;
        return {
          min: vNom * (1 - tol / 100),
          max: vNom * (1 + tol / 100),
        };
      },

      get previewFreqBounds() {
        const fNom = (this.limites && this.limites.frequencia_nominal_hz) || (this.selectedDevice && this.selectedDevice.frequencia_nominal_hz) || 60.0;
        const tol = Number(this.limitesForm.freq_tol_hz) || 0;
        return {
          min: fNom - tol,
          max: fNom + tol,
        };
      },

      restoreDefaultLimitesForm() {
        this.limitesForm = { ...DEFAULT_LIMITES_FORM };
        this.pushToast('Padrões preenchidos. Clique em "Salvar limites" para aplicar.', 'info');
      },

      async saveLimites() {
        if (!this.selectedDeviceId) return;
        this.limitesSaving = true;
        this.limitesError = null;

        const payload = {
          v_tol_pct: Number(this.limitesForm.v_tol_pct),
          freq_tol_hz: Number(this.limitesForm.freq_tol_hz),
          fp_min: Number(this.limitesForm.fp_min),
          thd_v_max_pct: Number(this.limitesForm.thd_v_max_pct),
          thd_i_max_pct: Number(this.limitesForm.thd_i_max_pct),
          assimetria_v_max_pct: Number(this.limitesForm.assimetria_v_max_pct),
        };

        try {
          const updated = await global.QeeApi.putLimites(this.selectedDeviceId, payload);
          this.limites = updated;
          this._syncLimitesForm(updated);
          this.pushToast('Limites atualizados com sucesso.', 'success');

          if (this.activeTab === 'compliance') {
            this.loadConformidade();
          }
          this.$nextTick(() => {
            if (this.activeTab === 'realtime') this.renderRealtimeCharts();
            if (this.activeTab === 'harmonics') this.renderHarmonicsCharts();
            if (this.activeTab === 'history') this.renderHistoryCharts();
          });
        } catch (err) {
          this.limitesError = err.message || 'Erro ao salvar limites.';
          this.pushToast(this.limitesError, 'error');
        } finally {
          this.limitesSaving = false;
        }
      },

      // ======================================================================
      // Conformidade & Relatórios PDF / CSV
      // ======================================================================
      selectCompPreset(preset) {
        this.compPreset = preset;
        if (preset !== 'custom') {
          this._syncRangeInputs('comp', preset);
          this.loadConformidade();
        }
      },

      async loadConformidade() {
        if (!this.selectedDeviceId) return;
        this.compError = null;
        let range;
        try {
          range = this._resolveRangeUtc('comp');
        } catch (err) {
          this.compError = err.message;
          return;
        }

        if (this._compAbort) this._compAbort.abort();
        this._compAbort = new AbortController();
        const requestedDevice = this.selectedDeviceId;

        this.compLoading = true;
        try {
          const data = await global.QeeApi.getConformidade(
            {
              deviceId: requestedDevice,
              inicio: range.inicio,
              fim: range.fim,
            },
            this._compAbort.signal
          );
          if (requestedDevice !== this.selectedDeviceId) return;
          this.conformidade = data;
        } catch (err) {
          if (err && err.name === 'AbortError') return;
          this.compError = err.message || 'Erro ao analisar conformidade.';
        } finally {
          this.compLoading = false;
        }
      },

      async loadRelatorios() {
        if (!this.selectedDeviceId) return;
        this.relatoriosLoading = true;
        this.relatoriosError = null;
        try {
          const list = await global.QeeApi.getRelatorios(this.selectedDeviceId);
          this.relatorios = Array.isArray(list) ? list : [];
        } catch (err) {
          this.relatoriosError = err.message || 'Erro ao listar relatórios.';
        } finally {
          this.relatoriosLoading = false;
        }
      },

      async gerarRelatorio(formato) {
        if (!this.selectedDeviceId || this.generatingFormat) return;
        let range;
        try {
          range = this._resolveRangeUtc('comp');
        } catch (err) {
          this.pushToast(err.message, 'error');
          return;
        }

        this.generatingFormat = formato;
        try {
          const created = await global.QeeApi.gerarRelatorio({
            deviceId: this.selectedDeviceId,
            inicio: range.inicio,
            fim: range.fim,
            formato,
          });
          await this.loadRelatorios();
          const dlUrl = global.QeeApi.getRelatorioDownloadUrl(created.id);
          this.pushToast(
            `Relatório ${formato.toUpperCase()} gerado (${global.QeeFmt.statusLabel(created.status)}).`,
            'success',
            { actionLabel: 'Baixar agora', actionHref: dlUrl, duration: 8000 }
          );
        } catch (err) {
          this.pushToast(err.message || `Falha ao gerar relatório ${formato.toUpperCase()}.`, 'error');
        } finally {
          this.generatingFormat = null;
        }
      },

      downloadUrlFor(id) {
        return global.QeeApi.getRelatorioDownloadUrl(id);
      },

      async confirmAndDeleteRelatorio(id) {
        if (this.confirmDeleteId !== id) {
          this.confirmDeleteId = id;
          setTimeout(() => {
            if (this.confirmDeleteId === id) this.confirmDeleteId = null;
          }, 4000);
          return;
        }
        this.confirmDeleteId = null;
        try {
          await global.QeeApi.deleteRelatorio(id);
          this.relatorios = this.relatorios.filter((r) => r.id !== id);
          this.pushToast('Relatório excluído.', 'info');
        } catch (err) {
          this.pushToast(err.message || 'Falha ao excluir relatório.', 'error');
        }
      },
    };
  }

  document.addEventListener('alpine:init', () => {
    global.Alpine.data('qeeDashboard', createDashboardState);
  });

  global.qeeDashboard = createDashboardState;
})(window);
