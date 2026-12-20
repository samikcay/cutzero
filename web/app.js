(() => {
  'use strict';

  const state = {
    data: null,
    activeTab: 'studio',
    planView: 'cutzero', // 'cutzero' | 'baseline'
    boardIndex: 0,
    cutStepLimit: null, // null = show all
    playTimer: null,
    // Vision scanner state
    visionScene: 'birch',
    visionImage: null,
    visionObjectUrl: null,
    visionRefPx: [],
    visionTargetPx: [],
    visionDrag: null,
    lastVisionResult: null,
  };

  const VISION_W = 840;
  const VISION_H = 500;

  function makeProjectedScene(H, refW, refH, offX, offY, offW, offH, meta) {
    const proj = (X, Y) => {
      const d = H[2][0] * X + H[2][1] * Y + H[2][2];
      return {
        x: Math.round(((H[0][0] * X + H[0][1] * Y + H[0][2]) / d) * 100) / 100,
        y: Math.round(((H[1][0] * X + H[1][1] * Y + H[1][2]) / d) * 100) / 100,
      };
    };
    return {
      ...meta,
      refPx: [proj(0, 0), proj(refW, 0), proj(refW, refH), proj(0, refH)],
      targetPx: [proj(offX, offY), proj(offX + offW, offY), proj(offX + offW, offY + offH), proj(offX, offY + offH)],
    };
  }

  const VISION_SCENES = {
    birch: makeProjectedScene(
      [[0.62, 0.08, 128], [-0.04, 0.59, 148], [0.00011, 0.00014, 1]],
      210, 297, 275, 20, 640, 410,
      {
        label: 'Tilted Birch + A4 Sheet',
        refPreset: '210,297',
        matId: 'birch18',
        bgTop: '#241e19',
        bgBot: '#151210',
        offcutColor: '#c9a675',
        offcutBorder: '#8c6d42',
      }
    ),
    acrylic: makeProjectedScene(
      [[1.08, -0.05, 110], [0.04, 1.08, 195], [0.00003, 0.00004, 1]],
      85.6, 53.98, 145, -75, 420, 280,
      {
        label: 'Clear Acrylic + ID Card',
        refPreset: '85.6,53.98',
        matId: 'acrylic6',
        bgTop: '#161f29',
        bgBot: '#0c1218',
        offcutColor: 'rgba(125, 211, 252, 0.35)',
        offcutBorder: '#38bdf8',
      }
    ),
    alu: makeProjectedScene(
      [[0.58, -0.07, 118], [0.06, 0.56, 132], [0.00008, 0.00013, 1]],
      210, 297, 285, 10, 680, 440,
      {
        label: 'Aluminum Scrap + A4 Sheet',
        refPreset: '210,297',
        matId: 'alu2',
        bgTop: '#1a1f24',
        bgBot: '#101418',
        offcutColor: '#9ca3af',
        offcutBorder: '#e5e7eb',
      }
    ),
  };

  function el(id) { return document.getElementById(id); }

  function toast(msg, isError = false) {
    const host = el('toastHost');
    const div = document.createElement('div');
    div.className = 'toast' + (isError ? ' error' : '');
    div.textContent = msg;
    host.appendChild(div);
    setTimeout(() => { div.remove(); }, 3400);
  }

  function esc(str) {
    return String(str ?? '').replace(/[&<>"']/g, (c) => ({
      '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'
    }[c]));
  }

  function fmtNum(v, d = 1) {
    const n = Number(v);
    return Number.isFinite(n) ? n.toFixed(d) : '0';
  }

  function getMatMap() {
    const map = {};
    if (!state.data) return map;
    for (const m of state.data.materials) map[m.id] = m;
    return map;
  }

  async function api(path, body = null) {
    const opts = body !== null
      ? { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) }
      : { method: 'GET' };
    const res = await fetch(path, opts);
    const json = await res.json();
    if (!res.ok) throw new Error(json.error || `HTTP ${res.status}`);
    return json;
  }

  // --- INITIALIZATION ---
  async function init() {
    bindEvents();
    try {
      state.data = await api('/api/state');
      populateMaterialSelects();
      syncConfigControls();
      syncScenarioMaterialDefaults();
      renderAll();
      loadVisionScene('birch');
    } catch (err) {
      toast('Failed to connect to CutZero C++20 server: ' + err.message, true);
    }
  }

  function populateMaterialSelects() {
    const ids = ['newPartMat', 'newRemMat', 'visionMaterialSelect', 'pasteMaterialSelect', 'exMaterialFilter'];
    for (const id of ids) {
      const sel = el(id);
      const prev = sel.value;
      sel.innerHTML = id === 'exMaterialFilter' ? '<option value="">All Materials</option>' : '';
      for (const m of state.data.materials) {
        const opt = document.createElement('option');
        opt.value = m.id;
        opt.textContent = m.name;
        sel.appendChild(opt);
      }
      if (prev) sel.value = prev;
    }
  }

  function syncScenarioMaterialDefaults() {
    const activeMat = (state.data && state.data.parts && state.data.parts[0] && state.data.parts[0].material_id) || '';
    if (!activeMat) return;
    for (const id of ['newPartMat', 'newRemMat', 'pasteMaterialSelect']) {
      const sel = el(id);
      if (sel) sel.value = activeMat;
    }
  }

  function syncConfigControls() {
    const c = state.data.config;
    el('cfgMode').value = c.mode;
    el('cfgKerf').value = c.kerf_mm;
    el('cfgMinRem').value = c.min_remnant_w_mm;
    el('cfgOffcutFirst').checked = !!c.offcut_first;
  }

  function renderAll() {
    if (!state.data) return;
    renderTelemetry();
    renderScenarios();
    renderPartsList();
    renderRemnantList();
    renderCanvasSection();
    renderImpactPanel();
    renderCumulativeStats();
    renderExchange();
    renderTraveler();
  }

  function renderTelemetry() {
    const rep = state.data.report;
    if (!rep) return;
    el('telemetryText').textContent =
      `${rep.iterations_evaluated.toLocaleString()} layouts · ${fmtNum(rep.solve_time_ms, 1)} ms · ${rep.threads_used} threads`;
  }

  function renderScenarios() {
    const wrap = el('scenarioButtons');
    wrap.innerHTML = '';
    for (const sc of state.data.scenarios) {
      const b = document.createElement('button');
      b.className = 'pill' + (sc.id === state.data.active_scenario_id ? ' active' : '');
      b.textContent = sc.name;
      b.title = sc.subtitle;
      b.addEventListener('click', async () => {
        stopPlayback();
        try {
          state.data = await api('/api/scenario', { id: sc.id });
          state.boardIndex = 0;
          state.cutStepLimit = null;
          syncConfigControls();
          syncScenarioMaterialDefaults();
          renderAll();
          toast(`Loaded scenario: ${sc.name}`);
        } catch (err) {
          toast(err.message, true);
        }
      });
      wrap.appendChild(b);
    }
  }

  function renderPartsList() {
    const matMap = getMatMap();
    const wrap = el('partsList');
    const totalQty = state.data.parts.reduce((acc, p) => acc + p.quantity, 0);
    el('partsCount').textContent = `${state.data.parts.length} types / ${totalQty} pcs`;
    wrap.innerHTML = '';

    for (const p of state.data.parts) {
      const mat = matMap[p.material_id];
      const div = document.createElement('div');
      div.className = 'item-card';
      div.innerHTML = `
        <div class="item-top">
          <div class="item-title" title="${esc(p.label)}">
            <span class="mat-dot" style="background:${mat ? mat.color_hex : '#38bdf8'}"></span>${esc(p.label)}
          </div>
          <button class="icon-btn" title="Remove part" data-del-part="${esc(p.id)}">&times;</button>
        </div>
        <div class="item-meta">
          <span>${fmtNum(p.width_mm, 0)}&times;${fmtNum(p.height_mm, 0)} mm &middot; <strong>&times;${p.quantity}</strong></span>
          <span>${p.grain_locked ? '<span class="badge-xs badge-grain">Grain Locked</span>' : '<span class="badge-xs">Can Rotate</span>'}</span>
        </div>`;
      wrap.appendChild(div);
    }

    wrap.querySelectorAll('[data-del-part]').forEach((btn) => {
      btn.addEventListener('click', async () => {
        const id = btn.getAttribute('data-del-part');
        const nextParts = state.data.parts.filter((p) => p.id !== id);
        try {
          state.data = await api('/api/parts/set', { parts: nextParts });
          state.cutStepLimit = null;
          renderAll();
        } catch (err) {
          toast(err.message, true);
        }
      });
    });
  }

  function renderRemnantList() {
    const matMap = getMatMap();
    const wrap = el('remnantList');
    const available = state.data.inventory.filter((b) => b.status === 'AVAILABLE');
    el('remnantCount').textContent = `${available.length} ready`;
    wrap.innerHTML = '';

    for (const b of state.data.inventory) {
      const mat = matMap[b.material_id];
      const isAvail = b.status === 'AVAILABLE';
      const div = document.createElement('div');
      div.className = 'item-card' + (b.status === 'CONSUMED' ? ' consumed' : '') + (b.status === 'LISTED_ON_EXCHANGE' ? ' listed' : '');
      const statusBadge = b.status === 'CONSUMED'
        ? '<span class="badge-xs badge-used">USED</span>'
        : b.status === 'LISTED_ON_EXCHANGE'
          ? '<span class="badge-xs badge-listed">SHARED</span>'
          : `<span class="badge-xs">Sitting ${b.age_days} days</span>`;

      div.innerHTML = `
        <div class="item-top">
          <div class="item-title">
            <span class="mat-dot" style="background:${mat ? mat.color_hex : '#10b981'}"></span>${esc(b.id)}
            <span class="mono-dim">${esc(b.location_tag)}</span>
          </div>
          <div class="inline-row">
            ${isAvail ? `<button class="badge-share-btn" title="Share on Local Leftover Exchange" data-pub="${esc(b.id)}">Share</button>` : ''}
            <button class="icon-btn" title="Delete board" data-del-rem="${esc(b.id)}">&times;</button>
          </div>
        </div>
        <div class="item-meta">
          <span>${fmtNum(b.width_mm, 0)}&times;${fmtNum(b.height_mm, 0)} mm</span>
          ${statusBadge}
        </div>`;
      wrap.appendChild(div);
    }

    wrap.querySelectorAll('[data-del-rem]').forEach((btn) => {
      btn.addEventListener('click', async () => {
        try {
          state.data = await api('/api/stock/delete', { id: btn.getAttribute('data-del-rem') });
          state.cutStepLimit = null;
          renderAll();
        } catch (err) {
          toast(err.message, true);
        }
      });
    });

    wrap.querySelectorAll('[data-pub]').forEach((btn) => {
      btn.addEventListener('click', async () => {
        const id = btn.getAttribute('data-pub');
        try {
          state.data = await api('/api/exchange/publish', { board_id: id, price_usd: 0 });
          state.cutStepLimit = null;
          renderAll();
          toast(`${id} published to Local Leftover Exchange`);
        } catch (err) {
          toast(err.message, true);
        }
      });
    });
  }

  function getActiveLayouts() {
    if (!state.data || !state.data.report) return [];
    return state.planView === 'cutzero'
      ? state.data.report.cutzero_layouts
      : state.data.report.baseline_layouts;
  }

  function renderCanvasSection() {
    const layouts = getActiveLayouts();
    const tabsWrap = el('boardTabs');
    tabsWrap.innerHTML = '';

    if (state.boardIndex >= layouts.length) state.boardIndex = 0;

    layouts.forEach((l, idx) => {
      const btn = document.createElement('button');
      btn.className = 'board-tab' + (idx === state.boardIndex ? ' active' : '');
      const tagClass = l.board_type === 'REMNANT' ? 'bt-rem' : 'bt-fresh';
      const tagLabel = l.board_type === 'REMNANT' ? 'OLD LEFTOVER' : 'NEW SHEET';
      btn.innerHTML = `
        <span class="bt-tag ${tagClass}">${tagLabel}</span>
        <span>${esc(l.board_id)}</span>
        <span class="mono-dim">${fmtNum(l.utilization_pct, 0)}% used</span>`;
      btn.addEventListener('click', () => {
        stopPlayback();
        state.boardIndex = idx;
        state.cutStepLimit = null;
        renderCanvasSection();
      });
      tabsWrap.appendChild(btn);
    });

    const svg = el('nestingSvg');
    const explainBar = el('boardExplainBar');
    if (layouts.length === 0) {
      svg.setAttribute('viewBox', '0 0 600 300');
      svg.innerHTML = '<text x="300" y="150" text-anchor="middle" fill="#8ea0b5" font-size="14">No board layouts generated. Add parts and click Recalculate Plan.</text>';
      el('stepScrubber').max = 0;
      el('stepReadout').textContent = '0 steps';
      if (explainBar) explainBar.textContent = 'Add parts on the left and click Recalculate Plan.';
      return;
    }

    const layout = layouts[state.boardIndex];
    const maxSteps = layout.cut_steps.length;
    const scrubber = el('stepScrubber');
    scrubber.max = maxSteps;
    if (state.cutStepLimit === null || state.cutStepLimit > maxSteps) {
      scrubber.value = maxSteps;
    } else {
      scrubber.value = state.cutStepLimit;
    }

    const activeLimit = state.cutStepLimit === null ? maxSteps : state.cutStepLimit;
    const isCutZero = state.planView === 'cutzero';
    const boardAreaM2 = Math.max((layout.width_mm * layout.height_mm) / 1e6, 1e-6);
    const matMap = getMatMap();
    const mat = matMap[layout.material_id];
    const sheetCost = mat ? boardAreaM2 * (Number(mat.cost_per_m2_usd) || 0) : 0;
    const usedPct = layout.utilization_pct;
    const qrSavedPct = (layout.reusable_remnant_area_m2 / boardAreaM2) * 100;
    const keptSlabPct = ((layout.baseline_kept_slab_area_m2 || 0) / boardAreaM2) * 100;
    const clutterPct = ((layout.untracked_clutter_area_m2 || 0) / boardAreaM2) * 100;
    const scrapOnlyPct = Math.max(0, 100 - usedPct - (isCutZero ? qrSavedPct : (keptSlabPct + clutterPct)));

    if (explainBar) {
      explainBar.classList.toggle('baseline-mode', !isCutZero);
      if (isCutZero && layout.board_type === 'REMNANT') {
        explainBar.innerHTML =
          `Reusing <strong>${layout.age_days}-day-old</strong> shop leftover <strong>${esc(layout.board_id)}</strong> ($0 new sheet cost): ` +
          `<strong>${fmtNum(usedPct, 0)}%</strong> cut into customer parts, ` +
          `<strong>${fmtNum(qrSavedPct, 0)}%</strong> saved back with a QR sticker, ` +
          `<strong>${fmtNum(scrapOnlyPct, 0)}%</strong> sawdust/trim.`;
      } else if (isCutZero) {
        explainBar.innerHTML =
          `Opening new sheet <strong>${esc(layout.board_id)}</strong>: ` +
          `<strong>${fmtNum(usedPct, 0)}%</strong> cut into customer parts, ` +
          `<strong>${fmtNum(qrSavedPct, 0)}%</strong> saved back with a QR sticker for future jobs, ` +
          `<strong>${fmtNum(scrapOnlyPct, 0)}%</strong> sawdust/trim.`;
      } else {
        explainBar.innerHTML =
          `Typical shop ignores old rack stock and opens new sheet <strong>${esc(layout.board_id)}</strong> (~$${fmtNum(sheetCost, 0)}): ` +
          `<strong>${fmtNum(usedPct, 0)}%</strong> cut into parts, ` +
          `<strong>${fmtNum(keptSlabPct, 0)}%</strong> large slab leaned on the wall without a QR tag (not trashed, creates dead stock), ` +
          `<strong>${fmtNum(clutterPct + scrapOnlyPct, 0)}%</strong> unindexed scrap &amp; trim.`;
      }
    }

    if (activeLimit >= maxSteps || state.cutStepLimit === null) {
      el('stepReadout').textContent = `All ${maxSteps} cuts shown · ${fmtNum(usedPct, 0)}% used for parts`;
    } else if (activeLimit === 0) {
      el('stepReadout').textContent = `Raw board ready (${fmtNum(layout.width_mm, 0)}×${fmtNum(layout.height_mm, 0)} mm)`;
    } else {
      const step = layout.cut_steps[activeLimit - 1];
      el('stepReadout').textContent = `Cut ${step.step_number}/${maxSteps}: ${step.description}`;
    }

    renderBoardSvg(svg, layout, activeLimit, isCutZero, true);
  }

  function renderBoardSvg(svgEl, layout, stepLimit, showCutZeroMode, interactive = false) {
    const W = layout.width_mm;
    const H = layout.height_mm;
    const pad = Math.max(W, H) * 0.085;
    const vw = W + pad * 2;
    const vh = H + pad * 2;
    svgEl.setAttribute('viewBox', `${-pad} ${-pad} ${vw} ${vh}`);

    const matMap = getMatMap();
    const mat = matMap[layout.material_id];
    const baseColor = mat ? mat.color_hex : '#38bdf8';
    const fontScale = Math.max(W, H) * 0.017;
    const smallFont = Math.max(W, H) * 0.0125;
    const patId = 'wasteHatch_' + Math.random().toString(36).slice(2, 7);

    let out = `
      <defs>
        <pattern id="${patId}" width="${Math.max(18, W * 0.018)}" height="${Math.max(18, W * 0.018)}" patternTransform="rotate(45)" patternUnits="userSpaceOnUse">
          <rect width="100%" height="100%" fill="#171e27"/>
          <line x1="0" y1="0" x2="0" y2="100%" stroke="#334155" stroke-width="${Math.max(3, W * 0.004)}"/>
        </pattern>
      </defs>
      <!-- Board Background (Sawdust & Small Trim) -->
      <rect x="0" y="0" width="${W}" height="${H}" fill="url(#${patId})" stroke="#64748b" stroke-width="${Math.max(2, W * 0.0025)}"/>
      <!-- Dimension Labels -->
      <text x="${W / 2}" y="${-pad * 0.35}" text-anchor="middle" fill="#cbd5e1" font-family="monospace" font-size="${fontScale}">
        ${esc(layout.board_id)} · ${fmtNum(W, 0)} × ${fmtNum(H, 0)} mm · ${esc(layout.material_name)} (${layout.board_type === 'REMNANT' ? 'OLD LEFTOVER' : 'NEW SHEET'})
      </text>
    `;

    // Honest 3-tier leftover rendering
    if (showCutZeroMode) {
      for (const lo of layout.leftovers) {
        if (!lo.reusable) continue;
        out += `
          <rect x="${lo.x}" y="${lo.y}" width="${lo.w}" height="${lo.h}"
            fill="rgba(16, 185, 129, 0.22)" stroke="#10b981" stroke-width="${Math.max(2, W * 0.002)}"
            stroke-dasharray="${W * 0.008} ${W * 0.005}"/>
        `;
        if (lo.w > W * 0.08 && lo.h > H * 0.08) {
          out += `
            <text x="${lo.x + lo.w / 2}" y="${lo.y + lo.h / 2 - smallFont * 0.3}" text-anchor="middle"
              fill="#34d399" font-family="monospace" font-weight="700" font-size="${smallFont}">
              SAVED + QR: ${esc(lo.harvested_remnant_id || 'REM')}
            </text>
            <text x="${lo.x + lo.w / 2}" y="${lo.y + lo.h / 2 + smallFont * 1.0}" text-anchor="middle"
              fill="#6ee7b7" font-family="monospace" font-size="${smallFont * 0.85}">
              ${fmtNum(lo.w, 0)}×${fmtNum(lo.h, 0)} mm
            </text>`;
        }
      }
    } else {
      for (const lo of layout.leftovers) {
        if (lo.baseline_kept_slab) {
          // Large slab leaned against wall — NOT trashed!
          out += `
            <rect x="${lo.x}" y="${lo.y}" width="${lo.w}" height="${lo.h}"
              fill="rgba(245, 158, 11, 0.14)" stroke="#f59e0b" stroke-width="${Math.max(2.5, W * 0.0024)}"
              stroke-dasharray="${W * 0.012} ${W * 0.006}"/>
          `;
          if (lo.w > W * 0.18 && lo.h > H * 0.14) {
            out += `
              <text x="${lo.x + lo.w / 2}" y="${lo.y + lo.h / 2 - smallFont * 0.4}" text-anchor="middle"
                fill="#fbbf24" font-family="monospace" font-weight="800" font-size="${smallFont * 1.05}">
                KEPT ON WALL (NO QR TAG)
              </text>
              <text x="${lo.x + lo.w / 2}" y="${lo.y + lo.h / 2 + smallFont * 1.05}" text-anchor="middle"
                fill="#fde68a" font-family="monospace" font-size="${smallFont * 0.88}">
                ${fmtNum(lo.w, 0)}×${fmtNum(lo.h, 0)} mm · Not Trashed (Unindexed Dead Stock)
              </text>`;
          }
        } else if (lo.reusable) {
          // Medium offcut lost/discarded because manual shop does not index small scraps
          out += `
            <rect x="${lo.x}" y="${lo.y}" width="${lo.w}" height="${lo.h}"
              fill="rgba(239, 68, 68, 0.16)" stroke="#ef4444" stroke-width="${Math.max(2, W * 0.0018)}"
              stroke-dasharray="${W * 0.007} ${W * 0.005}"/>
          `;
          if (lo.w > W * 0.12 && lo.h > H * 0.10) {
            out += `
              <text x="${lo.x + lo.w / 2}" y="${lo.y + lo.h / 2 - smallFont * 0.25}" text-anchor="middle"
                fill="#fca5a5" font-family="monospace" font-weight="700" font-size="${smallFont * 0.82}">
                UNLABELED SCRAP
              </text>
              <text x="${lo.x + lo.w / 2}" y="${lo.y + lo.h / 2 + smallFont * 0.9}" text-anchor="middle"
                fill="#fecaca" font-family="monospace" font-size="${smallFont * 0.78}">
                ${fmtNum(lo.w, 0)}×${fmtNum(lo.h, 0)} mm
              </text>`;
          }
        }
      }
    }

    // Draw placed parts
    const isMaxRects = state.data.config.mode === 'MAXRECTS';
    const isStepping = stepLimit < layout.cut_steps.length;
    layout.placements.forEach((p, idx) => {
      const visible = !isMaxRects || p.cut_order <= stepLimit;
      if (!visible) return;
      const released = (p.released_at_step || 0) <= stepLimit;
      const fillOp = interactive
        ? (isStepping && !isMaxRects ? (released ? '0.82' : '0.22') : '0.68')
        : '0.78';
      const strokeCol = (isStepping && !isMaxRects && !released) ? 'rgba(224,242,254,0.35)' : '#e0f2fe';
      const labelFit = p.w > W * 0.08 && p.h > H * 0.07;
      out += `
        <g class="svg-part" data-part-idx="${idx}">
          <rect x="${p.x}" y="${p.y}" width="${p.w}" height="${p.h}"
            fill="${baseColor}" fill-opacity="${fillOp}"
            stroke="${strokeCol}" stroke-width="${Math.max(1.5, W * 0.0018)}"/>
      `;
      if (p.grain_locked) {
        const ay = p.y + p.h * 0.16;
        const ax1 = p.x + p.w * 0.15;
        const ax2 = p.x + p.w * 0.85;
        out += `<line x1="${ax1}" y1="${ay}" x2="${ax2}" y2="${ay}" stroke="rgba(255,255,255,0.45)" stroke-width="${Math.max(1, W * 0.001)}"/>`;
      }
      if (labelFit) {
        out += `
          <text x="${p.x + p.w / 2}" y="${p.y + p.h / 2 - smallFont * 0.2}" text-anchor="middle"
            fill="#06121d" font-weight="800" font-size="${Math.min(smallFont, p.w * 0.13)}">
            ${esc(p.label.length > 16 ? p.label.slice(0, 15) + '…' : p.label)}
          </text>
          <text x="${p.x + p.w / 2}" y="${p.y + p.h / 2 + smallFont * 1.0}" text-anchor="middle"
            fill="#0b1f33" font-family="monospace" font-weight="700" font-size="${Math.min(smallFont * 0.82, p.w * 0.11)}">
            ${fmtNum(p.w, 0)}×${fmtNum(p.h, 0)}${p.rotated ? ' ↻' : ''}
          </text>`;
      }
      out += `</g>`;
    });

    // Draw cut lines up to stepLimit
    if (!isMaxRects) {
      layout.cut_steps.slice(0, stepLimit).forEach((cs, i) => {
        const isCurrent = (i === stepLimit - 1 && stepLimit < layout.cut_steps.length);
        const col = isCurrent ? '#fef08a' : '#f59e0b';
        const sw = isCurrent ? Math.max(4, W * 0.0045) : Math.max(2, W * 0.0022);
        out += `
          <line x1="${cs.x1}" y1="${cs.y1}" x2="${cs.x2}" y2="${cs.y2}"
            stroke="${col}" stroke-width="${sw}"
            stroke-dasharray="${isCurrent ? 'none' : `${W * 0.01} ${W * 0.006}`}"/>
        `;
        if (isCurrent) {
          const mx = (cs.x1 + cs.x2) / 2;
          const my = (cs.y1 + cs.y2) / 2;
          out += `
            <circle cx="${mx}" cy="${my}" r="${Math.max(18, W * 0.016)}" fill="#f59e0b" stroke="#0b0f14" stroke-width="3"/>
            <text x="${mx}" y="${my + smallFont * 0.35}" text-anchor="middle" fill="#0b0f14" font-family="monospace" font-weight="800" font-size="${smallFont * 0.9}">
              ${cs.step_number}
            </text>`;
        }
      });
    }

    svgEl.innerHTML = out;

    if (interactive) {
      const tip = el('partTooltip');
      svgEl.querySelectorAll('.svg-part').forEach((g) => {
        g.addEventListener('mouseenter', (ev) => {
          const p = layout.placements[Number(g.getAttribute('data-part-idx'))];
          if (!p) return;
          tip.innerHTML = `<strong>${esc(p.label)} (#${p.instance_index})</strong><br>` +
            `Size: ${fmtNum(p.w, 1)} × ${fmtNum(p.h, 1)} mm<br>` +
            `Pos: (${fmtNum(p.x, 1)}, ${fmtNum(p.y, 1)}) mm<br>` +
            `${p.grain_locked ? 'Grain Locked' : (p.rotated ? 'Rotated 90°' : 'Normal Orientation')} · Cut #${p.cut_order}`;
          tip.classList.remove('hidden');
        });
        g.addEventListener('mousemove', (ev) => {
          const rect = el('canvasStage').getBoundingClientRect();
          tip.style.left = Math.min(rect.width - 210, ev.clientX - rect.left + 14) + 'px';
          tip.style.top = Math.max(8, ev.clientY - rect.top - 10) + 'px';
        });
        g.addEventListener('mouseleave', () => tip.classList.add('hidden'));
      });
    }
  }

  function renderImpactPanel() {
    const rep = state.data.report;
    if (!rep) return;
    const cz = rep.cutzero_metrics;
    const bl = rep.baseline_metrics;
    const d = rep.savings;

    el('wasteReductionBadge').textContent = `-${fmtNum(Math.max(0, d.waste_reduction_pct), 1)}% Scrap`;
    el('kpiSheetsSaved').textContent = d.fresh_sheets_saved >= 0 ? d.fresh_sheets_saved : `0`;
    el('kpiSheetsSub').textContent = `${bl.fresh_sheets_used} typical shop → ${cz.fresh_sheets_used} CutZero`;
    el('kpiWasteKg').textContent = `${fmtNum(Math.max(0, d.waste_reduced_kg), 1)} kg`;
    el('kpiWasteM2').textContent = `${fmtNum(Math.max(0, d.waste_reduced_m2), 2)} m² kept out of bin`;
    el('kpiCo2e').textContent = `${fmtNum(Math.max(0, d.co2e_saved_kg), 1)} kg`;
    el('kpiCost').textContent = `$${fmtNum(Math.max(0, d.cost_saved_usd), 0)}`;

    el('compareTableBody').innerHTML = `
      <tr><td>New Sheets Bought</td><td>${bl.fresh_sheets_used}</td><td class="cz-val">${cz.fresh_sheets_used}</td></tr>
      <tr><td>Old Leftovers Reused</td><td>0</td><td class="cz-val">${cz.remnants_consumed}</td></tr>
      <tr><td>QR Leftovers Saved</td><td>0</td><td class="cz-val">${cz.new_remnants_harvested}</td></tr>
      <tr><td>Unlabeled Wall Pile</td><td>${fmtNum(bl.kept_slab_area_m2 || 0, 2)} m²</td><td class="cz-val">0.00 m²</td></tr>
      <tr><td>Actual Scrap / Trash (%)</td><td>${fmtNum(bl.true_waste_pct, 1)}%</td><td class="cz-val">${fmtNum(cz.true_waste_pct, 1)}%</td></tr>
      <tr><td>Actual Trash Weight (kg)</td><td>${fmtNum(bl.true_waste_kg, 1)}</td><td class="cz-val">${fmtNum(cz.true_waste_kg, 1)}</td></tr>
      <tr><td>New Sheet Spend</td><td>$${fmtNum(bl.material_cost_usd, 0)}</td><td class="cz-val">$${fmtNum(cz.material_cost_usd, 0)}</td></tr>
    `;

    const alert = el('unplacedAlert');
    if (cz.unplaced_parts_count > 0) {
      alert.classList.remove('hidden');
      alert.textContent = `${cz.unplaced_parts_count} oversized part(s) exceed available sheet bounds: ${cz.unplaced_labels.join(', ')}`;
    } else {
      alert.classList.add('hidden');
    }

    const commitBtn = el('btnCommitJob');
    const followBtn = el('btnFollowupOrder');
    if (state.data.job_committed) {
      commitBtn.disabled = true;
      commitBtn.textContent = 'Cut Saved & QR Stickers Minted ✓';
      followBtn.classList.remove('hidden');
    } else {
      commitBtn.disabled = false;
      commitBtn.textContent = 'Finish Cut & Save QR Leftovers';
      followBtn.classList.add('hidden');
    }

    renderConvergenceSparkline(rep.convergence_history || [], rep.iterations_evaluated);
  }

  function renderConvergenceSparkline(points, totalIters) {
    el('convMeta').textContent = `${totalIters.toLocaleString()} evals`;
    const svg = el('convergenceSvg');
    if (points.length < 2) {
      svg.innerHTML = '<line x1="6" y1="32" x2="254" y2="32" stroke="#10b981" stroke-width="2"/>';
      return;
    }
    const vals = points.map((p) => p.waste_pct);
    const minV = Math.min(...vals);
    const maxV = Math.max(...vals, minV + 1);
    const coords = points.map((p, i) => {
      const x = 8 + (i / (points.length - 1)) * 244;
      const y = 54 - ((p.waste_pct - minV) / (maxV - minV)) * 42;
      return `${x.toFixed(1)},${y.toFixed(1)}`;
    });
    const pathD = 'M ' + coords.join(' L ');
    svg.innerHTML = `
      <path d="${pathD} L 252,58 L 8,58 Z" fill="rgba(16, 185, 129, 0.14)"/>
      <path d="${pathD}" fill="none" stroke="#10b981" stroke-width="2" stroke-linejoin="round"/>
      <text x="8" y="11" fill="#8ea0b5" font-size="9" font-family="monospace">${fmtNum(maxV, 1)}% waste</text>
      <text x="252" y="57" text-anchor="end" fill="#10b981" font-size="9" font-family="monospace">${fmtNum(minV, 1)}%</text>
    `;
  }

  function renderCumulativeStats() {
    const s = state.data.cumulative_stats;
    el('cumJobs').textContent = `${s.jobs_committed} jobs`;
    el('cumReused').textContent = s.remnants_reused;
    el('cumHarvested').textContent = s.remnants_harvested;
    el('cumDiverted').textContent = `${fmtNum(s.waste_diverted_kg, 1)} kg`;
    el('cumSaved').textContent = `$${fmtNum(s.cost_saved_usd, 0)}`;
  }

  // --- PLAYBACK ---
  function stopPlayback() {
    if (state.playTimer) {
      clearInterval(state.playTimer);
      state.playTimer = null;
    }
    el('btnPlayPause').textContent = 'Play Saw Cuts';
  }

  function togglePlayback() {
    const layouts = getActiveLayouts();
    if (!layouts.length) return;
    const maxSteps = layouts[state.boardIndex].cut_steps.length;
    if (maxSteps === 0) return;

    if (state.playTimer) {
      stopPlayback();
      return;
    }
    if (state.cutStepLimit === null || state.cutStepLimit >= maxSteps) {
      state.cutStepLimit = 0;
    }
    el('btnPlayPause').textContent = 'Pause';
    renderCanvasSection();
    state.playTimer = setInterval(() => {
      if (state.cutStepLimit >= maxSteps) {
        stopPlayback();
        return;
      }
      state.cutStepLimit += 1;
      renderCanvasSection();
    }, 520);
  }

  async function triggerOptimize() {
    stopPlayback();
    try {
      const cfg = {
        mode: el('cfgMode').value,
        kerf_mm: parseFloat(el('cfgKerf').value) || 0,
        min_remnant_w_mm: parseFloat(el('cfgMinRem').value) || 150,
        min_remnant_h_mm: parseFloat(el('cfgMinRem').value) || 150,
        offcut_first: el('cfgOffcutFirst').checked,
        time_budget_ms: 50,
      };
      state.data = await api('/api/optimize', { config: cfg });
      syncConfigControls();
      state.cutStepLimit = null;
      renderAll();
    } catch (err) {
      toast('Optimization error: ' + err.message, true);
    }
  }

  // --- VISION SCANNER ---
  function loadVisionScene(key) {
    const sc = VISION_SCENES[key];
    if (!sc) return;
    state.visionScene = key;
    state.visionImage = null;
    state.visionRefPx = sc.refPx.map((p) => ({ ...p }));
    state.visionTargetPx = sc.targetPx.map((p) => ({ ...p }));
    el('visionRefPreset').value = sc.refPreset;
    el('visionMaterialSelect').value = sc.matId;
    document.querySelectorAll('[data-scene]').forEach((b) => {
      b.classList.toggle('active', b.getAttribute('data-scene') === key);
    });
    drawVisionCanvas();
    runHomographyMeasure();
  }

  function drawVisionCanvas() {
    const canvas = el('visionCanvas');
    const ctx = canvas.getContext('2d');
    ctx.clearRect(0, 0, VISION_W, VISION_H);

    if (state.visionImage) {
      ctx.fillStyle = '#080c10';
      ctx.fillRect(0, 0, VISION_W, VISION_H);
      const iw = state.visionImage.naturalWidth || state.visionImage.width || VISION_W;
      const ih = state.visionImage.naturalHeight || state.visionImage.height || VISION_H;
      const scale = Math.min(VISION_W / iw, VISION_H / ih);
      const dw = iw * scale;
      const dh = ih * scale;
      const dx = (VISION_W - dw) * 0.5;
      const dy = (VISION_H - dh) * 0.5;
      ctx.drawImage(state.visionImage, dx, dy, dw, dh);
    } else {
      const sc = VISION_SCENES[state.visionScene];
      const grad = ctx.createLinearGradient(0, 0, 0, VISION_H);
      grad.addColorStop(0, sc.bgTop);
      grad.addColorStop(1, sc.bgBot);
      ctx.fillStyle = grad;
      ctx.fillRect(0, 0, VISION_W, VISION_H);

      // Workbench subtle wood/grid lines
      ctx.strokeStyle = 'rgba(255,255,255,0.05)';
      ctx.lineWidth = 1;
      for (let x = 0; x < VISION_W; x += 48) { ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, VISION_H); ctx.stroke(); }
      for (let y = 0; y < VISION_H; y += 48) { ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(VISION_W, y); ctx.stroke(); }

      // Draw synthetic reference object
      ctx.save();
      ctx.beginPath();
      sc.refPx.forEach((p, i) => i === 0 ? ctx.moveTo(p.x, p.y) : ctx.lineTo(p.x, p.y));
      ctx.closePath();
      ctx.fillStyle = sc.refPreset === '85.6,53.98' ? '#e2e8f0' : '#f8fafc';
      ctx.shadowColor = 'rgba(0,0,0,0.45)';
      ctx.shadowBlur = 16;
      ctx.fill();
      ctx.restore();

      // Draw synthetic offcut slab
      ctx.save();
      ctx.beginPath();
      sc.targetPx.forEach((p, i) => i === 0 ? ctx.moveTo(p.x, p.y) : ctx.lineTo(p.x, p.y));
      ctx.closePath();
      ctx.fillStyle = sc.offcutColor;
      ctx.shadowColor = 'rgba(0,0,0,0.5)';
      ctx.shadowBlur = 20;
      ctx.fill();
      ctx.strokeStyle = sc.offcutBorder;
      ctx.lineWidth = 2;
      ctx.stroke();
      ctx.restore();
    }

    const refTag = state.visionImage
      ? 'REF'
      : (VISION_SCENES[state.visionScene].refPreset === '85.6,53.98' ? 'ID REF' : 'A4 REF');
    drawQuadOverlay(ctx, state.visionRefPx, '#38bdf8', refTag);
    drawQuadOverlay(ctx, state.visionTargetPx, '#f59e0b', 'OFFCUT');
  }

  function drawQuadOverlay(ctx, pts, color, tag) {
    if (pts.length !== 4) return;
    ctx.save();
    ctx.beginPath();
    pts.forEach((p, i) => i === 0 ? ctx.moveTo(p.x, p.y) : ctx.lineTo(p.x, p.y));
    ctx.closePath();
    ctx.strokeStyle = color;
    ctx.lineWidth = 2.5;
    ctx.stroke();

    const cx = pts.reduce((a, b) => a + b.x, 0) / 4;
    const cy = pts.reduce((a, b) => a + b.y, 0) / 4;
    const pillW = Math.max(64, tag.length * 8 + 18);
    ctx.fillStyle = 'rgba(11,15,20,0.82)';
    ctx.fillRect(cx - pillW / 2, cy - 11, pillW, 22);
    ctx.fillStyle = color;
    ctx.font = 'bold 11px monospace';
    ctx.textAlign = 'center';
    ctx.fillText(tag, cx, cy + 4);

    pts.forEach((p, i) => {
      ctx.beginPath();
      ctx.arc(p.x, p.y, 9, 0, Math.PI * 2);
      ctx.fillStyle = '#0b0f14';
      ctx.fill();
      ctx.strokeStyle = color;
      ctx.lineWidth = 2.5;
      ctx.stroke();
      ctx.fillStyle = color;
      ctx.font = 'bold 10px monospace';
      ctx.fillText(String(i + 1), p.x, p.y + 3.5);
    });
    ctx.restore();
  }

  function untangleQuadInPlace(pts) {
    if (!pts || pts.length !== 4) return;
    let isCwConvex = true;
    for (let i = 0; i < 4; i++) {
      const o = pts[i];
      const a = pts[(i + 1) % 4];
      const b = pts[(i + 2) % 4];
      const cross = (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
      if (cross <= 1.0) {
        isCwConvex = false;
        break;
      }
    }
    if (isCwConvex) return;

    const cx = pts.reduce((s, p) => s + p.x, 0) * 0.25;
    const cy = pts.reduce((s, p) => s + p.y, 0) * 0.25;
    pts.sort((a, b) => Math.atan2(a.y - cy, a.x - cx) - Math.atan2(b.y - cy, b.x - cx));

    let tlIdx = 0;
    let bestSum = pts[0].x + pts[0].y;
    for (let i = 1; i < 4; i++) {
      const sum = pts[i].x + pts[i].y;
      if (sum < bestSum) {
        bestSum = sum;
        tlIdx = i;
      }
    }
    if (tlIdx > 0) {
      const rotated = pts.slice(tlIdx).concat(pts.slice(0, tlIdx));
      pts.splice(0, 4, ...rotated);
    }
  }

  function getCanvasCoords(ev) {
    const canvas = el('visionCanvas');
    const r = canvas.getBoundingClientRect();
    return {
      x: ((ev.clientX - r.left) / r.width) * VISION_W,
      y: ((ev.clientY - r.top) / r.height) * VISION_H,
    };
  }

  async function runHomographyMeasure() {
    const [rw, rh] = el('visionRefPreset').value.split(',').map(Number);
    try {
      const res = await api('/api/vision/measure', {
        ref_px: state.visionRefPx,
        ref_w_mm: rw,
        ref_h_mm: rh,
        target_px: state.visionTargetPx,
      });
      state.lastVisionResult = res;
      el('vrDim').textContent = `${fmtNum(res.width_mm, 0)} × ${fmtNum(res.height_mm, 0)} mm`;
      el('vrUsable').textContent = `Guaranteed nesting rectangle: ${fmtNum(res.usable_w_mm, 0)} × ${fmtNum(res.usable_h_mm, 0)} mm`;
      el('vrConf').textContent = `${fmtNum(res.confidence_pct, 1)}%`;
      el('vrAngle').textContent = `${fmtNum(res.avg_angle_error_deg, 1)}°`;
      el('vrArea').textContent = `${fmtNum(res.area_m2, 2)} m²`;
      el('btnAddScannedOffcut').disabled = false;

      // Render rectified top-down polygon preview
      const rc = res.rectified_corners_mm;
      if (rc && rc.length === 4) {
        const maxX = Math.max(...rc.map((p) => p.x), 1);
        const maxY = Math.max(...rc.map((p) => p.y), 1);
        const scale = Math.min(210 / maxX, 100 / maxY);
        const ox = (260 - maxX * scale) / 2;
        const oy = (140 - maxY * scale) / 2;
        const ptsStr = rc.map((p) => `${(ox + p.x * scale).toFixed(1)},${(oy + p.y * scale).toFixed(1)}`).join(' ');
        el('rectifiedPreviewSvg').innerHTML = `
          <rect x="2" y="2" width="256" height="136" rx="4" fill="#080c10" stroke="#243041"/>
          <polygon points="${ptsStr}" fill="rgba(16,185,129,0.22)" stroke="#10b981" stroke-width="2"/>
          <text x="130" y="130" text-anchor="middle" fill="#6ee7b7" font-family="monospace" font-size="10">Rectified Top-Down View (${fmtNum(res.usable_w_mm, 0)}×${fmtNum(res.usable_h_mm, 0)} mm)</text>
        `;
      }
    } catch (err) {
      state.lastVisionResult = null;
      el('vrDim').textContent = '-- × -- mm';
      el('vrUsable').textContent = err.message;
      el('vrConf').textContent = '--%';
      el('vrAngle').textContent = '--°';
      el('vrArea').textContent = '-- m²';
      el('rectifiedPreviewSvg').innerHTML = `
        <rect x="2" y="2" width="256" height="136" rx="4" fill="#080c10" stroke="#7f1d1d"/>
        <text x="130" y="72" text-anchor="middle" fill="#fca5a5" font-family="monospace" font-size="10">Check corner placement</text>
      `;
      el('btnAddScannedOffcut').disabled = true;
      toast('Homography error: ' + err.message, true);
    }
  }

  // --- LOCAL OFFCUT EXCHANGE ---
  function renderExchange() {
    const filterMat = el('exMaterialFilter').value;
    const freeOnly = el('exFreeOnly').checked;
    const matMap = getMatMap();

    const listings = state.data.exchange_listings.filter((l) => {
      if (filterMat && l.material_id !== filterMat) return false;
      if (freeOnly && l.price_usd > 0) return false;
      return true;
    });

    const activeCount = state.data.exchange_listings.filter((l) => !l.claimed).length;
    el('exTotalListings').textContent = activeCount;
    el('exDivertedKg').textContent = `${fmtNum(state.data.cumulative_stats.community_diverted_kg, 1)} kg`;
    el('exCo2eKg').textContent = `${fmtNum(state.data.cumulative_stats.community_co2e_kg, 1)} kg`;

    // Render SVG proximity radar map
    const mapSvg = el('exchangeMapSvg');
    let mapOut = `
      <rect width="420" height="340" rx="6" fill="#080c10"/>
      <circle cx="210" cy="170" r="55" fill="none" stroke="#1e293b" stroke-dasharray="4 4"/>
      <circle cx="210" cy="170" r="105" fill="none" stroke="#1e293b" stroke-dasharray="4 4"/>
      <circle cx="210" cy="170" r="150" fill="none" stroke="#1e293b"/>
      <text x="210" y="122" text-anchor="middle" fill="#475569" font-size="9" font-family="monospace">1.5 km</text>
      <text x="210" y="72" text-anchor="middle" fill="#475569" font-size="9" font-family="monospace">3.0 km</text>
      <text x="210" y="28" text-anchor="middle" fill="#475569" font-size="9" font-family="monospace">5.0 km</text>
      <circle cx="210" cy="170" r="7" fill="#38bdf8"/>
      <text x="210" y="190" text-anchor="middle" fill="#38bdf8" font-size="10" font-weight="700">Your Shop</text>
    `;
    const totalEx = Math.max(state.data.exchange_listings.length, 1);
    state.data.exchange_listings.forEach((l, i) => {
      const ang = (i * (Math.PI * 2)) / totalEx - Math.PI / 2 + 0.42;
      const r = Math.min(136, 48 + l.distance_km * 18);
      const px = 210 + Math.cos(ang) * r;
      const py = 170 + Math.sin(ang) * r;
      const labelY = Math.sin(ang) >= 0 ? py + 19 : py - 14;
      const mat = matMap[l.material_id];
      const col = l.claimed ? '#475569' : (mat ? mat.color_hex : '#10b981');
      mapOut += `
        <line x1="210" y1="170" x2="${px.toFixed(1)}" y2="${py.toFixed(1)}" stroke="${col}" stroke-opacity="0.24"/>
        <circle cx="${px.toFixed(1)}" cy="${py.toFixed(1)}" r="7" fill="${col}" stroke="#0b0f14" stroke-width="2"/>
        <rect x="${(px - 22).toFixed(1)}" y="${(labelY - 9).toFixed(1)}" width="44" height="12" rx="3" fill="rgba(8,12,16,0.9)"/>
        <text x="${px.toFixed(1)}" y="${labelY.toFixed(1)}" text-anchor="middle" fill="${col}" font-size="9" font-family="monospace">${esc(l.id)}</text>
      `;
    });
    mapSvg.innerHTML = mapOut;

    // Render listing cards
    const wrap = el('exchangeListingsContainer');
    wrap.innerHTML = '';
    for (const l of listings) {
      const mat = matMap[l.material_id];
      const card = document.createElement('div');
      card.className = 'ex-card' + (l.claimed ? ' claimed' : '');
      card.innerHTML = `
        <div class="ex-card-head">
          <div>
            <div class="ex-dims">${fmtNum(l.width_mm, 0)}&times;${fmtNum(l.height_mm, 0)} mm</div>
            <div class="ex-meta"><span class="mat-dot" style="background:${mat ? mat.color_hex : '#10b981'}"></span>${esc(l.material_name)}</div>
          </div>
          <span class="ex-price">${l.price_usd > 0 ? '$' + fmtNum(l.price_usd, 0) : 'FREE'}</span>
        </div>
        <div class="ex-meta"><strong>${esc(l.workshop_name)}</strong> &middot; ${esc(l.district)} (${fmtNum(l.distance_km, 1)} km)</div>
        <div class="ex-meta">${esc(l.suggested_use)}</div>
        <div class="ex-meta" style="font-family:var(--mono); color:#6ee7b7;">
          ${fmtNum(l.estimated_weight_kg, 1)} kg &middot; ${fmtNum(l.co2e_saved_kg, 1)} kg CO₂e saved
        </div>
        <button class="btn ${l.claimed ? 'btn-ghost' : 'btn-emerald'} btn-xs" ${l.claimed ? 'disabled' : ''} data-claim="${esc(l.id)}">
          ${l.claimed ? `Claimed by ${esc(l.claimed_by)}` : 'Claim Offcut'}
        </button>
      `;
      wrap.appendChild(card);
    }

    wrap.querySelectorAll('[data-claim]').forEach((btn) => {
      btn.addEventListener('click', async () => {
        const id = btn.getAttribute('data-claim');
        try {
          state.data = await api('/api/exchange/claim', { id, claimed_by: 'Local Maker Studio' });
          renderExchange();
          toast(`Claimed ${id}! Added to community diverted impact.`);
        } catch (err) {
          toast(err.message, true);
        }
      });
    });
  }

  // --- SHOP-FLOOR TRAVELER & DETERMINISTIC SVG QR ---
  function generateDeterministicQrSvg(text, size = 76) {
    // 11x11 deterministic matrix with finder corners for clean adhesive remnant tags
    const n = 11;
    let seed = 2166136261;
    for (let i = 0; i < text.length; i++) {
      seed ^= text.charCodeAt(i);
      seed = Math.imul(seed, 16777619);
    }
    const cell = size / n;
    let rects = '';
    const isFinder = (r, c) =>
      (r < 3 && c < 3) || (r < 3 && c >= n - 3) || (r >= n - 3 && c < 3);

    for (let r = 0; r < n; r++) {
      for (let c = 0; c < n; c++) {
        let on = false;
        if (isFinder(r, c)) {
          on = true;
        } else {
          seed = Math.imul(seed ^ (r * 31 + c * 17), 16777619);
          on = ((seed >>> 0) & 1) === 1;
        }
        if (on) {
          rects += `<rect x="${(c * cell).toFixed(1)}" y="${(r * cell).toFixed(1)}" width="${cell.toFixed(1)}" height="${cell.toFixed(1)}" fill="#0f172a"/>`;
        }
      }
    }
    return `<svg width="${size}" height="${size}" viewBox="0 0 ${size} ${size}" xmlns="http://www.w3.org/2000/svg"><rect width="${size}" height="${size}" fill="#fff"/>${rects}</svg>`;
  }

  function renderTraveler() {
    const labelsWrap = el('qrLabelsGrid');
    const committed = state.data.harvested_labels || [];
    const previewLabels = [];

    if (state.data.report) {
      for (const l of state.data.report.cutzero_layouts) {
        for (const lo of l.leftovers) {
          if (!lo.reusable) continue;
          previewLabels.push({
            remnant_id: lo.harvested_remnant_id || 'REM-PRV',
            material_name: l.material_name,
            width_mm: Math.floor(lo.w),
            height_mm: Math.floor(lo.h),
            location_tag: 'Harvested Rack (Preview)',
            source_board_id: l.board_id,
          });
        }
      }
    }

    const allLabels = (state.data.job_committed && committed.length) ? committed : previewLabels;
    labelsWrap.innerHTML = allLabels.length
      ? allLabels.map((lbl) => `
          <div class="qr-label-card">
            ${generateDeterministicQrSvg(`${lbl.remnant_id}|${lbl.width_mm}x${lbl.height_mm}|${lbl.material_name}`)}
            <div class="qr-label-info">
              <div class="qr-label-id">${esc(lbl.remnant_id)}</div>
              <div class="qr-label-dims">${fmtNum(lbl.width_mm, 0)} &times; ${fmtNum(lbl.height_mm, 0)} mm</div>
              <div>${esc(lbl.material_name)}</div>
              <div style="color:#475569;">From: ${esc(lbl.source_board_id)} &middot; ${esc(lbl.location_tag)}</div>
            </div>
          </div>`).join('')
      : '<p class="muted-sm">No reusable remnants generated for the current cut list yet.</p>';

    const boardsWrap = el('travelerBoardsContainer');
    boardsWrap.innerHTML = '';
    if (!state.data.report) return;

    state.data.report.cutzero_layouts.forEach((l, idx) => {
      const card = document.createElement('div');
      card.className = 'traveler-board-card';
      card.innerHTML = `
        <div class="panel-header">
          <h3>Board ${idx + 1}: ${esc(l.board_id)} (${l.board_type === 'REMNANT' ? 'REUSED REMNANT' : 'FRESH SHEET'})</h3>
          <span class="mono-dim">${esc(l.material_name)} &middot; ${fmtNum(l.width_mm, 0)}&times;${fmtNum(l.height_mm, 0)} mm &middot; Yield ${fmtNum(l.effective_yield_pct, 1)}%</span>
        </div>
        <div class="tb-grid">
          <svg id="travelerSvg_${idx}" style="width:100%; height:240px; background:#080c10; border:1px solid #243041; border-radius:6px;"></svg>
          <div>
            <h4 style="margin:0 0 8px; font-size:12px; color:#f59e0b;">Operator Cut Checklist (${l.cut_steps.length} steps)</h4>
            ${l.cut_steps.length > 0
              ? `<ol class="cut-checklist">${l.cut_steps.map((cs) => `<li>${esc(cs.description)}</li>`).join('')}</ol>`
              : `<p class="muted-sm">Exact board size match &mdash; 0 saw cuts needed.</p>`}
          </div>
        </div>
      `;
      boardsWrap.appendChild(card);
      renderBoardSvg(el(`travelerSvg_${idx}`), l, l.cut_steps.length, true, false);
    });
  }

  // --- EVENTS ---
  function bindEvents() {
    // Tabs
    document.querySelectorAll('.nav-tab').forEach((btn) => {
      btn.addEventListener('click', () => {
        stopPlayback();
        const tab = btn.getAttribute('data-tab');
        state.activeTab = tab;
        document.querySelectorAll('.nav-tab').forEach((b) => b.classList.toggle('active', b === btn));
        document.querySelectorAll('.view').forEach((v) => v.classList.toggle('active', v.id === `view-${tab}`));
      });
    });

    el('btnJumpScanner').addEventListener('click', () => {
      document.querySelector('.nav-tab[data-tab="scanner"]').click();
    });

    el('btnResetDemo').addEventListener('click', async () => {
      stopPlayback();
      try {
        state.data = await api('/api/reset', {});
        state.boardIndex = 0;
        state.cutStepLimit = null;
        state.planView = 'cutzero';
        el('btnPlanCutZero').classList.add('active');
        el('btnPlanBaseline').classList.remove('active');
        syncConfigControls();
        syncScenarioMaterialDefaults();
        renderAll();
        toast('Demo reset to clean initial state');
      } catch (err) {
        toast(err.message, true);
      }
    });

    el('btnFollowupOrder').addEventListener('click', async () => {
      stopPlayback();
      try {
        state.data = await api('/api/followup-order', {});
        state.boardIndex = 0;
        state.cutStepLimit = null;
        state.planView = 'cutzero';
        el('btnPlanCutZero').classList.add('active');
        el('btnPlanBaseline').classList.remove('active');
        renderAll();
        toast('Follow-up order loaded — reusing your newly saved REM-xxx boards!');
      } catch (err) {
        toast(err.message, true);
      }
    });

    el('btnOptimize').addEventListener('click', triggerOptimize);
    el('cfgMode').addEventListener('change', triggerOptimize);
    el('cfgOffcutFirst').addEventListener('change', triggerOptimize);

    el('btnPlanCutZero').addEventListener('click', () => {
      stopPlayback();
      state.planView = 'cutzero';
      state.boardIndex = 0;
      state.cutStepLimit = null;
      el('btnPlanCutZero').classList.add('active');
      el('btnPlanBaseline').classList.remove('active');
      renderCanvasSection();
    });
    el('btnPlanBaseline').addEventListener('click', () => {
      stopPlayback();
      state.planView = 'baseline';
      state.boardIndex = 0;
      state.cutStepLimit = null;
      el('btnPlanBaseline').classList.add('active');
      el('btnPlanCutZero').classList.remove('active');
      renderCanvasSection();
    });

    // Playback
    el('btnPlayPause').addEventListener('click', togglePlayback);
    el('btnStepPrev').addEventListener('click', () => {
      stopPlayback();
      const layouts = getActiveLayouts();
      if (!layouts.length) return;
      const maxSteps = layouts[state.boardIndex].cut_steps.length;
      if (state.cutStepLimit === null) state.cutStepLimit = maxSteps;
      state.cutStepLimit = Math.max(0, state.cutStepLimit - 1);
      renderCanvasSection();
    });
    el('btnStepNext').addEventListener('click', () => {
      stopPlayback();
      const layouts = getActiveLayouts();
      if (!layouts.length) return;
      const maxSteps = layouts[state.boardIndex].cut_steps.length;
      if (state.cutStepLimit === null) state.cutStepLimit = 0;
      state.cutStepLimit = Math.min(maxSteps, state.cutStepLimit + 1);
      renderCanvasSection();
    });
    el('btnShowAll').addEventListener('click', () => {
      stopPlayback();
      state.cutStepLimit = null;
      renderCanvasSection();
    });
    el('stepScrubber').addEventListener('input', (ev) => {
      stopPlayback();
      state.cutStepLimit = Number(ev.target.value);
      renderCanvasSection();
    });

    // Commit Job
    el('btnCommitJob').addEventListener('click', async () => {
      stopPlayback();
      try {
        const res = await api('/api/commit-job', {});
        const minted = res.committed_minted_count || 0;
        state.data = res;
        state.boardIndex = 0;
        state.cutStepLimit = null;
        renderAll();
        toast(`Committed cut job! Harvested ${minted} new REM-xxx offcuts into your rack.`);
      } catch (err) {
        toast(err.message, true);
      }
    });

    // Inline Part Form
    el('btnAddPartRow').addEventListener('click', () => el('addPartInline').classList.toggle('hidden'));
    el('btnCancelPart').addEventListener('click', () => el('addPartInline').classList.add('hidden'));
    el('btnSavePart').addEventListener('click', async () => {
      const label = el('newPartLabel').value.trim() || 'Custom Part';
      const material_id = el('newPartMat').value;
      const width_mm = parseFloat(el('newPartW').value) || 0;
      const height_mm = parseFloat(el('newPartH').value) || 0;
      const quantity = parseInt(el('newPartQ').value, 10) || 1;
      const grain_locked = el('newPartGrain').checked;
      if (width_mm < 5 || height_mm < 5) return toast('Enter valid dimensions (>= 5 mm)', true);
      const nextParts = [...state.data.parts, { id: '', label, material_id, width_mm, height_mm, quantity, grain_locked }];
      try {
        state.data = await api('/api/parts/set', { parts: nextParts });
        el('addPartInline').classList.add('hidden');
        el('newPartLabel').value = '';
        state.cutStepLimit = null;
        renderAll();
        toast(`Added ${quantity}× ${label}`);
      } catch (err) {
        toast(err.message, true);
      }
    });

    // Inline Remnant Form
    el('btnAddRemRow').addEventListener('click', () => el('addRemInline').classList.toggle('hidden'));
    el('btnCancelRem').addEventListener('click', () => el('addRemInline').classList.add('hidden'));
    el('btnSaveRem').addEventListener('click', async () => {
      const material_id = el('newRemMat').value;
      const width_mm = parseFloat(el('newRemW').value) || 0;
      const height_mm = parseFloat(el('newRemH').value) || 0;
      const age_days = parseInt(el('newRemAge').value, 10) || 0;
      const location_tag = el('newRemLoc').value.trim() || 'Rack';
      try {
        const res = await api('/api/stock/add', { material_id, width_mm, height_mm, age_days, location_tag });
        state.data = res;
        el('addRemInline').classList.add('hidden');
        state.cutStepLimit = null;
        renderAll();
        toast(`Added ${res.added_board_id} to remnant rack`);
      } catch (err) {
        toast(err.message, true);
      }
    });

    // Paste / CSV Modal
    el('btnOpenPaste').addEventListener('click', () => el('pasteModal').classList.remove('hidden'));
    el('btnClosePaste').addEventListener('click', () => el('pasteModal').classList.add('hidden'));
    el('btnCancelPaste').addEventListener('click', () => el('pasteModal').classList.add('hidden'));
    el('btnSubmitPaste').addEventListener('click', async () => {
      const text = el('pasteTextarea').value;
      const material_id = el('pasteMaterialSelect').value;
      const replace = el('pasteReplace').checked;
      try {
        const res = await api('/api/parts/parse', { text, material_id, replace });
        state.data = res;
        el('pasteModal').classList.add('hidden');
        el('pasteTextarea').value = '';
        state.cutStepLimit = null;
        renderAll();
        toast(`Imported ${res.parsed_count} part group(s) via C++ parser`);
      } catch (err) {
        toast(err.message, true);
      }
    });

    // Vision Scanner Controls
    document.querySelectorAll('[data-scene]').forEach((b) => {
      b.addEventListener('click', () => loadVisionScene(b.getAttribute('data-scene')));
    });
    el('btnResetCorners').addEventListener('click', () => {
      if (state.visionImage) {
        state.visionRefPx = [
          { x: 90, y: 120 }, { x: 240, y: 120 }, { x: 240, y: 330 }, { x: 90, y: 330 }
        ];
        state.visionTargetPx = [
          { x: 330, y: 90 }, { x: 730, y: 90 }, { x: 730, y: 400 }, { x: 330, y: 400 }
        ];
        drawVisionCanvas();
        runHomographyMeasure();
      } else {
        loadVisionScene(state.visionScene);
      }
    });
    el('btnMeasureHomography').addEventListener('click', runHomographyMeasure);
    el('visionRefPreset').addEventListener('change', runHomographyMeasure);

    el('scannerFileInput').addEventListener('change', (ev) => {
      const file = ev.target.files[0];
      if (!file) return;
      if (state.visionObjectUrl) {
        URL.revokeObjectURL(state.visionObjectUrl);
        state.visionObjectUrl = null;
      }
      const objectUrl = URL.createObjectURL(file);
      state.visionObjectUrl = objectUrl;
      ev.target.value = '';
      const img = new Image();
      img.onload = () => {
        state.visionImage = img;
        drawVisionCanvas();
        runHomographyMeasure();
      };
      img.src = objectUrl;
    });

    const vCanvas = el('visionCanvas');
    vCanvas.addEventListener('pointerdown', (ev) => {
      const pos = getCanvasCoords(ev);
      for (const [kind, arr] of [['ref', state.visionRefPx], ['target', state.visionTargetPx]]) {
        for (let i = 0; i < arr.length; i++) {
          if (Math.hypot(arr[i].x - pos.x, arr[i].y - pos.y) <= 18) {
            state.visionDrag = { kind, index: i };
            vCanvas.setPointerCapture(ev.pointerId);
            return;
          }
        }
      }
    });
    vCanvas.addEventListener('pointermove', (ev) => {
      if (!state.visionDrag) return;
      const pos = getCanvasCoords(ev);
      const x = Math.max(8, Math.min(VISION_W - 8, pos.x));
      const y = Math.max(8, Math.min(VISION_H - 8, pos.y));
      const targetArr = state.visionDrag.kind === 'ref' ? state.visionRefPx : state.visionTargetPx;
      targetArr[state.visionDrag.index] = { x, y };
      drawVisionCanvas();
    });
    vCanvas.addEventListener('pointerup', () => {
      if (state.visionDrag) {
        const targetArr = state.visionDrag.kind === 'ref' ? state.visionRefPx : state.visionTargetPx;
        untangleQuadInPlace(targetArr);
        state.visionDrag = null;
        drawVisionCanvas();
        runHomographyMeasure();
      }
    });

    el('btnAddScannedOffcut').addEventListener('click', async () => {
      if (!state.lastVisionResult || !state.lastVisionResult.ok) return;
      try {
        const res = await api('/api/stock/add', {
          material_id: el('visionMaterialSelect').value,
          width_mm: state.lastVisionResult.usable_w_mm,
          height_mm: state.lastVisionResult.usable_h_mm,
          age_days: 0,
          location_tag: el('visionLocation').value.trim() || 'Scanner Intake',
        });
        state.data = res;
        state.cutStepLimit = null;
        renderAll();
        toast(`Added scanned offcut ${res.added_board_id} (${fmtNum(state.lastVisionResult.usable_w_mm, 0)}×${fmtNum(state.lastVisionResult.usable_h_mm, 0)} mm) to rack!`);
        document.querySelector('.nav-tab[data-tab="studio"]').click();
      } catch (err) {
        toast(err.message, true);
      }
    });

    // Exchange filters
    el('exMaterialFilter').addEventListener('change', renderExchange);
    el('exFreeOnly').addEventListener('change', renderExchange);

    // Print Traveler
    el('btnPrintTraveler').addEventListener('click', () => window.print());
  }

  document.addEventListener('DOMContentLoaded', init);
})();
