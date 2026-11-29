'use strict';
// vis dashboard. Talks to the server's JSON API; controls are generated from
// the schema the server sends, so new settings appear here automatically.

const $ = (sel, el = document) => el.querySelector(sel);
const h = (tag, attrs = {}, ...kids) => {
  const el = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (k === 'class') el.className = v;
    else if (k.startsWith('on')) el.addEventListener(k.slice(2), v);
    else if (v === true) el.setAttribute(k, '');
    else if (v !== false && v != null) el.setAttribute(k, v);
  }
  for (const kid of kids.flat()) if (kid != null) el.append(kid.nodeType ? kid : document.createTextNode(kid));
  return el;
};

let S = null;          // { config, schema, media, status }
let pending = {};      // merged patch waiting to be sent
let timer = null;

// ---------------------------------------------------------------- server --

async function api(method, url, body) {
  const opt = { method, headers: {} };
  if (body !== undefined) {
    opt.headers['Content-Type'] = 'application/json';
    opt.body = JSON.stringify(body);
  }
  const res = await fetch(url, opt);
  const data = await res.json().catch(() => ({}));
  if (!res.ok) throw new Error(data.error || res.statusText);
  return data;
}

function merge(a, b) {
  for (const [k, v] of Object.entries(b)) {
    if (v && typeof v === 'object' && !Array.isArray(v)) a[k] = merge(a[k] && typeof a[k] === 'object' ? a[k] : {}, v);
    else a[k] = v;
  }
  return a;
}

// Apply locally at once, send to the device shortly after (sliders stay smooth).
function patch(p, now = false) {
  merge(S.config, JSON.parse(JSON.stringify(p)));
  merge(pending, p);
  clearTimeout(timer);
  timer = setTimeout(flush, now ? 0 : 150);
}

async function flush() {
  const p = pending;
  pending = {};
  if (!Object.keys(p).length) return;
  try {
    S.config = await api('PATCH', '/api/config', p);
  } catch (e) {
    toast(e.message, true);
    await load();
  }
}

async function load() {
  S = await api('GET', '/api/state');
  renderAll();
}

function toast(msg, err = false) {
  const t = $('#toast');
  t.textContent = msg;
  t.className = 'toast' + (err ? ' err' : '');
  t.hidden = false;
  clearTimeout(toast.t);
  toast.t = setTimeout(() => (t.hidden = true), err ? 5000 : 2200);
}

// --------------------------------------------------------------- widgets --

function fmt(v, step) {
  if (step >= 1) return String(Math.round(v));
  const d = step >= 0.1 ? 1 : 2;
  return Number(v).toFixed(d);
}

function slider(label, value, min, max, step, onchange, suffix = '', note = '') {
  const out = h('output', {}, fmt(value, step) + suffix);
  const input = h('input', { type: 'range', min, max, step, value });
  input.addEventListener('input', () => {
    out.textContent = fmt(input.value, step) + suffix;
    onchange(Number(input.value));
  });
  return h('label', { class: 'row' }, h('span', {}, label), input, out, note ? h('div', { class: 'note' }, note) : null);
}

function toggle(label, value, onchange, note = '') {
  const input = h('input', { type: 'checkbox', class: 'switch', role: 'switch' });
  input.checked = !!value;
  input.addEventListener('change', () => onchange(input.checked));
  return h('label', { class: 'row' }, h('span', {}, label), input, h('output'), note ? h('div', { class: 'note' }, note) : null);
}

function choice(label, value, options, onchange, note = '') {
  const sel = h('select', {}, options.map(([v, text]) => h('option', { value: v }, text)));
  sel.value = String(value);
  sel.addEventListener('change', () => onchange(sel.value));
  return h('label', { class: 'row' }, h('span', {}, label), sel, h('output'), note ? h('div', { class: 'note' }, note) : null);
}

function text(label, value, max, onchange, placeholder = '') {
  const input = h('input', { type: 'text', maxlength: max, value, placeholder });
  input.addEventListener('input', () => onchange(input.value));
  return h('label', { class: 'row' }, h('span', {}, label), input, h('output'));
}

const pretty = s => s.charAt(0).toUpperCase() + s.slice(1).replace(/_/g, ' ');

// ------------------------------------------------------------------ mode --

function modeInfo(id) { return S.schema.modes.find(m => m.id === id); }

function renderModes() {
  const box = $('#modes');
  box.replaceChildren(...S.schema.modes.map(m =>
    h('button', {
      class: 'card', 'aria-pressed': String(m.id === S.config.mode),
      onclick: () => { patch({ mode: m.id }, true); renderModes(); renderModeDetail(); renderEffects(); renderDisplay(); },
    }, h('b', {}, m.name), h('span', {}, m.desc))));
  renderModeDetail();
}

function renderModeDetail() {
  const m = modeInfo(S.config.mode);
  $('#mode-title').textContent = m.name + ' settings';
  const vals = S.config.modes[m.id];
  $('#mode-params').replaceChildren(...m.params.map(p => {
    const set = v => patch({ modes: { [m.id]: { [p.key]: v } } });
    if (p.type === 'bool') return toggle(p.label, vals[p.key], set);
    if (p.type === 'enum') return choice(p.label, vals[p.key], p.options.map(o => [o, pretty(o)]), set);
    return slider(p.label, vals[p.key], p.min, p.max, p.step, set);
  }));
  renderModeMedia(m);
  renderPortraitTools(m);
}

// ------------------------------------------------- presets and protect area --

function presetButtons() {
  return h('div', { class: 'presets' }, S.schema.presets.map(p =>
    h('button', {
      class: 'preset', title: p.desc,
      onclick: () => {
        patch(p.patch, true);
        renderEffects();
        renderModeDetail();
        toast(`${p.name} look applied`);
      },
    }, h('b', {}, p.name), h('span', {}, p.desc))));
}

function previewMediaId(m) {
  if (m.media === 'video') return S.config.media.video;
  if (m.media === 'image') return S.config.media.image;
  if (m.media === 'slideshow') return S.config.media.slideshow[0] || '';
  return '';
}

function renderPortraitTools(m) {
  const box = $('#mode-portrait');
  box.replaceChildren();
  if (!m.effects) return;
  box.append(h('h2', {}, 'Looks'), presetButtons());

  const pr = S.config.protect;
  box.append(h('h2', {}, 'Keep faces clear'));
  const form = h('div', { class: 'form' });
  form.append(toggle('Protect an area', pr.enabled, v => { patch({ protect: { enabled: v } }, true); renderPortraitTools(m); },
    'Distorting effects (glitch, shake, RGB split, kaleidoscope, displacement, edge glow) stay out of the box. Drag on the picture to draw it.'));
  box.append(form);

  const d = S.config.display;
  const rot = d.rotation === 90 || d.rotation === 270;
  const sw = rot ? d.height : d.width, sh = rot ? d.width : d.height;
  const aspect = (sw * d.area[2]) / (sh * d.area[3]);
  const id = previewMediaId(m);
  const fit = S.config.modes[m.id] && S.config.modes[m.id].fit === 'contain' ? 'contain' : 'cover';
  const stage = h('div', { class: 'protect-stage' + (pr.enabled ? '' : ' off') });
  stage.style.aspectRatio = String(aspect);
  if (id) stage.style.backgroundImage = `url(/api/media/${id}/thumb)`;
  stage.style.backgroundSize = fit;
  if (!id) stage.append(h('div', { class: 'empty' }, 'Choose a picture above to see it here.'));
  const rect = h('div', { class: 'protect-rect' }, h('span', {}, 'faces'));
  stage.append(rect);
  box.append(stage);

  let area = [...pr.area];
  const place = () => {
    rect.style.left = area[0] * 100 + '%';
    rect.style.top = area[1] * 100 + '%';
    rect.style.width = area[2] * 100 + '%';
    rect.style.height = area[3] * 100 + '%';
  };
  place();
  const clamp = (v, lo, hi) => Math.min(hi, Math.max(lo, v));
  const pos = e => {
    const r = stage.getBoundingClientRect();
    return [clamp((e.clientX - r.left) / r.width, 0, 1), clamp((e.clientY - r.top) / r.height, 0, 1)];
  };
  let drag = null;
  stage.addEventListener('pointerdown', e => {
    if (!S.config.protect.enabled) return;
    const [x, y] = pos(e);
    const inside = x > area[0] && x < area[0] + area[2] && y > area[1] && y < area[1] + area[3];
    drag = inside ? { mode: 'move', dx: x - area[0], dy: y - area[1] } : { mode: 'draw', x0: x, y0: y };
    stage.setPointerCapture(e.pointerId);
    e.preventDefault();
  });
  stage.addEventListener('pointermove', e => {
    if (!drag) return;
    const [x, y] = pos(e);
    if (drag.mode === 'move') {
      area[0] = clamp(x - drag.dx, 0, 1 - area[2]);
      area[1] = clamp(y - drag.dy, 0, 1 - area[3]);
    } else {
      area = [Math.min(x, drag.x0), Math.min(y, drag.y0), Math.max(0.03, Math.abs(x - drag.x0)), Math.max(0.03, Math.abs(y - drag.y0))];
      area[2] = Math.min(area[2], 1 - area[0]);
      area[3] = Math.min(area[3], 1 - area[1]);
    }
    place();
  });
  const end = () => {
    if (!drag) return;
    drag = null;
    patch({ protect: { area: area.map(v => Math.round(v * 1000) / 1000) } }, true);
  };
  stage.addEventListener('pointerup', end);
  stage.addEventListener('pointercancel', end);
}

function readyMedia(kind) { return S.media.filter(it => it.kind === kind && it.status === 'ready'); }

function mediaTile(it, pressed, order, onclick) {
  return h('button', { 'aria-pressed': String(pressed), onclick, title: it.name },
    h('div', { class: 'thumb', style: `background-image:url(/api/media/${it.id}/thumb)` },
      order ? h('span', { class: 'order' }, String(order)) : null),
    h('span', {}, it.name));
}

function renderModeMedia(m) {
  const box = $('#mode-media');
  box.replaceChildren();
  if (m.media === 'none') return;
  const kind = m.media === 'video' ? 'video' : 'image';
  const items = readyMedia(kind);
  box.append(h('h2', {}, m.media === 'slideshow' ? 'Images in the slideshow (tap to add or remove)' : `Choose ${kind === 'video' ? 'a video' : 'an image'}`));
  if (!items.length) {
    box.append(h('div', { class: 'empty' }, `No ${kind}s yet. Add some in the Media tab.`));
    return;
  }
  const picker = h('div', { class: 'picker' });
  if (m.media === 'slideshow') {
    const list = S.config.media.slideshow;
    for (const it of items) {
      const idx = list.indexOf(it.id);
      picker.append(mediaTile(it, idx >= 0, idx >= 0 ? idx + 1 : 0, () => {
        const next = idx >= 0 ? list.filter(x => x !== it.id) : [...list, it.id];
        patch({ media: { slideshow: next } }, true);
        renderModeMedia(m);
      }));
    }
  } else {
    const cur = S.config.media[kind];
    for (const it of items)
      picker.append(mediaTile(it, it.id === cur, 0, () => {
        patch({ media: { [kind]: it.id } }, true);
        renderModeMedia(m);
      }));
  }
  box.append(picker);
}

// ---------------------------------------------------------------- colors --

function allPalettes() {
  return [...S.schema.palettes.map(p => ({ ...p, builtin: true })), ...S.config.palette.custom];
}

const gradient = stops => `linear-gradient(90deg, ${stops.join(', ')})`;

function renderPalettes() {
  const cur = S.config.palette.name;
  $('#palettes').replaceChildren(...allPalettes().map(p =>
    h('button', {
      class: 'pal', 'aria-pressed': String(p.name === cur),
      onclick: () => { patch({ palette: { name: p.name } }, true); renderPalettes(); },
    },
      h('i', { style: `background:${gradient(p.stops)}` }),
      h('span', {}, p.name),
      p.builtin ? null : h('span', {
        class: 'del', role: 'button', title: 'Delete palette',
        onclick: e => { e.stopPropagation(); deletePalette(p.name); },
      }, '×'))));

  const cyc = $('#cycle');
  cyc.value = S.config.palette.cycle;
  cyc.onchange = () => { patch({ palette: { cycle: cyc.value } }, true); syncCycle(); };
  const cs = $('#cycle_s');
  cs.value = S.config.palette.cycle_s;
  cs.oninput = () => { cs.nextElementSibling.textContent = cs.value + ' s'; patch({ palette: { cycle_s: Number(cs.value) } }); };
  cs.nextElementSibling.textContent = cs.value + ' s';
  syncCycle();
}

function syncCycle() { $('#cycle-s-row').hidden = S.config.palette.cycle !== 'time'; }

function deletePalette(name) {
  const custom = S.config.palette.custom.filter(p => p.name !== name);
  const p = { palette: { custom } };
  if (S.config.palette.name === name) p.palette.name = S.schema.palettes[0].name;
  patch(p, true);
  renderPalettes();
}

let editorStops = ['#00f0ff', '#ff2bd6', '#fff23a'];

function renderStops() {
  $('#pal-stops').replaceChildren(...editorStops.map((c, i) => {
    const input = h('input', { type: 'color', value: c });
    input.addEventListener('input', () => (editorStops[i] = input.value));
    const del = h('button', { title: 'Remove color', onclick: () => { if (editorStops.length > 2) { editorStops.splice(i, 1); renderStops(); } } }, '×');
    return h('div', { class: 'stop' }, input, del);
  }));
  $('#pal-add').disabled = editorStops.length >= 8;
}

function setupPaletteEditor() {
  renderStops();
  $('#pal-add').onclick = () => { if (editorStops.length < 8) { editorStops.push(editorStops[editorStops.length - 1]); renderStops(); } };
  $('#pal-save').onclick = () => {
    const name = $('#pal-name').value.trim();
    if (!name) return toast('Give the palette a name', true);
    const custom = S.config.palette.custom.filter(p => p.name !== name);
    custom.push({ name, stops: [...editorStops] });
    patch({ palette: { custom, name } }, true);
    renderPalettes();
    toast(`Saved “${name}”`);
  };
}

// --------------------------------------------------------------- effects --

function renderEffects() {
  const m = modeInfo(S.config.mode);
  $('#fx-hint').textContent = m.effects
    ? 'Each effect follows the part of the sound you choose. Strength sets how far it goes.'
    : `Effects apply to Video FX, Image FX and Slideshow FX. The current mode (${m.name}) doesn't use them.`;
  const drivers = S.schema.drivers.map(d => [d.id, d.name]);
  $('#fx-presets').replaceChildren(presetButtons());
  $('#effects').replaceChildren(...S.schema.effects.map(e => {
    const v = S.config.effects[e.id];
    const row = h('div', { class: 'fx' + (v.enabled ? '' : ' off') });
    const sw = h('input', { type: 'checkbox', class: 'switch', role: 'switch', 'aria-label': e.name });
    sw.checked = v.enabled;
    sw.addEventListener('change', () => { patch({ effects: { [e.id]: { enabled: sw.checked } } }, true); row.classList.toggle('off', !sw.checked); });
    const strength = h('input', { type: 'range', min: 0, max: 1, step: 0.01, value: v.strength, 'aria-label': 'Strength' });
    strength.addEventListener('input', () => patch({ effects: { [e.id]: { strength: Number(strength.value) } } }));
    const drv = h('select', { 'aria-label': 'Follows' }, drivers.map(([id, name]) => h('option', { value: id }, name)));
    drv.value = v.driver;
    drv.addEventListener('change', () => patch({ effects: { [e.id]: { driver: drv.value } } }, true));
    const note = e.distorts && S.config.protect.enabled ? ' · kept off the protected area' : '';
    row.append(h('div', { class: 'fx-head' }, h('b', {}, e.name, h('small', {}, e.desc + note)), sw),
               h('div', { class: 'fx-body' }, strength, drv));
    return row;
  }));
}

// ----------------------------------------------------------------- media --

function sizeText(b) {
  if (b > 1e9) return (b / 1e9).toFixed(1) + ' GB';
  if (b > 1e6) return (b / 1e6).toFixed(1) + ' MB';
  return Math.max(1, Math.round(b / 1e3)) + ' kB';
}

function renderLibrary() {
  const box = $('#library');
  if (!S.media.length) {
    box.replaceChildren(h('div', { class: 'empty' }, 'Nothing uploaded yet.'));
    return;
  }
  const items = [...S.media].sort((a, b) => b.id.localeCompare(a.id));
  box.replaceChildren(...items.map(it => {
    const selected = S.config.media.video === it.id || S.config.media.image === it.id || S.config.media.slideshow.includes(it.id);
    const thumb = h('div', { class: 'thumb' }, h('span', { class: 'badge' }, it.kind));
    if (it.status === 'ready') thumb.style.backgroundImage = `url(/api/media/${it.id}/thumb)`;
    else if (it.status === 'processing') thumb.append(it.kind === 'video' ? `Converting… ${Math.round(it.progress * 100)}%` : 'Processing…');
    else thumb.append('Failed');

    const info = [];
    if (it.width) info.push(`${it.width}×${it.height}`);
    if (it.duration) info.push(`${it.duration.toFixed(1)} s`);
    if (it.bytes) info.push(sizeText(it.bytes));
    const actions = h('div', { class: 'actions' });
    if (it.status === 'ready') {
      if (it.kind === 'video') {
        actions.append(h('button', {
          class: S.config.media.video === it.id ? 'on' : '',
          onclick: () => { patch({ mode: 'video', media: { video: it.id } }, true); renderAll(); toast('Showing this video'); },
        }, 'Show'));
      } else {
        actions.append(h('button', {
          class: S.config.media.image === it.id ? 'on' : '',
          onclick: () => { patch({ mode: 'image', media: { image: it.id } }, true); renderAll(); toast('Showing this image'); },
        }, 'Show'));
        const inShow = S.config.media.slideshow.includes(it.id);
        actions.append(h('button', {
          class: inShow ? 'on' : '',
          onclick: () => {
            const list = S.config.media.slideshow;
            patch({ media: { slideshow: inShow ? list.filter(x => x !== it.id) : [...list, it.id] } }, true);
            renderLibrary();
          },
        }, inShow ? 'In slideshow' : 'Add to slideshow'));
      }
    }
    actions.append(h('button', { class: 'danger', title: 'Delete', onclick: () => removeMedia(it) }, 'Delete'));
    return h('div', { class: 'item' + (selected ? ' selected' : '') }, thumb,
      h('div', { class: 'meta' }, h('b', {}, it.name),
        it.status === 'failed' ? h('span', { class: 'err' }, it.error || 'Processing failed') : h('span', {}, info.join(' · '))),
      actions);
  }));
}

async function removeMedia(it) {
  if (!confirm(`Delete “${it.name}”? This can't be undone.`)) return;
  try {
    await api('DELETE', `/api/media/${it.id}`);
    await load();
    toast('Deleted');
  } catch (e) { toast(e.message, true); }
}

function upload(file) {
  const row = h('div', { class: 'upload' }, h('div', {}, file.name), h('progress', { max: 1, value: 0 }));
  $('#uploads').append(row);
  const bar = $('progress', row);
  const xhr = new XMLHttpRequest();
  xhr.open('PUT', '/api/media?name=' + encodeURIComponent(file.name));
  xhr.upload.onprogress = e => { if (e.lengthComputable) bar.value = e.loaded / e.total; };
  xhr.onload = async () => {
    row.remove();
    if (xhr.status >= 200 && xhr.status < 300) toast(`Uploaded ${file.name}`);
    else {
      let msg = xhr.statusText;
      try { msg = JSON.parse(xhr.responseText).error || msg; } catch (_) {}
      toast(`${file.name}: ${msg}`, true);
    }
    await refreshMedia();
  };
  xhr.onerror = () => { row.remove(); toast(`${file.name}: upload failed`, true); };
  xhr.send(file);
}

function setupUpload() {
  const drop = $('#drop'), input = $('#file');
  input.addEventListener('change', () => { [...input.files].forEach(upload); input.value = ''; });
  drop.addEventListener('dragover', e => { e.preventDefault(); drop.classList.add('over'); });
  drop.addEventListener('dragleave', () => drop.classList.remove('over'));
  drop.addEventListener('drop', e => { e.preventDefault(); drop.classList.remove('over'); [...e.dataTransfer.files].forEach(upload); });
}

async function refreshMedia() {
  try {
    S.media = await api('GET', '/api/media');
    renderLibrary();
    renderModeMedia(modeInfo(S.config.mode));
  } catch (_) {}
}

// ------------------------------------------------- overlay, display, audio --

function renderOverlay() {
  const o = S.config.overlay;
  const set = (k, v, now) => patch({ overlay: { [k]: v } }, now);
  $('#overlay-form').replaceChildren(
    toggle('Show clock', o.clock, v => set('clock', v, true)),
    toggle('24-hour clock', o.clock_24h, v => set('clock_24h', v, true)),
    text('Text', o.text, 95, v => set('text', v), 'e.g. Sam & Alex · 2026'),
    choice('Position', o.position, [['top_left', 'Top left'], ['top_right', 'Top right'], ['bottom_left', 'Bottom left'],
      ['bottom_center', 'Bottom center'], ['bottom_right', 'Bottom right']], v => set('position', v, true)),
    slider('Size', o.scale, 0.02, 0.3, 0.01, v => set('scale', v)));
}

function renderDisplay() {
  const d = S.config.display;
  const set = (p, now) => patch({ display: p }, now);
  const area = [...d.area];
  const setArea = (i, v) => { area[i] = v; set({ area: [...area] }); };
  $('#display-form').replaceChildren(
    toggle('Framing test pattern', d.test_pattern, v => set({ test_pattern: v }, true),
      'A grid and border for lining the panel up in the frame. Turn off when done.'),
    choice('Rotation', d.rotation, [[0, '0°'], [90, '90°'], [180, '180°'], [270, '270°']], v => set({ rotation: Number(v) }, true),
      'Use 90° or 270° if the frame hangs in portrait.'),
    toggle('Mirror left/right', d.flip_x, v => set({ flip_x: v }, true)),
    toggle('Mirror top/bottom', d.flip_y, v => set({ flip_y: v }, true)),
    slider('Brightness', d.brightness, 0.05, 1, 0.05, v => set({ brightness: v })),
    choice('Frame rate', d.fps, [[60, '60 fps (smoothest)'], [30, '30 fps (lighter on the Pi)']], v => set({ fps: Number(v) }, true)),
    choice(`Render resolution (${modeInfo(S.config.mode).name})`, String(d.render_scale[S.config.mode]),
      [['1', 'Full (sharpest)'], ['0.75', '75%'], ['0.667', '2/3 (720p on a 1080p panel)'], ['0.5', '50% (lightest)']]
        .concat(['1', '0.75', '0.667', '0.5'].includes(String(d.render_scale[S.config.mode])) ? [] : [[String(d.render_scale[S.config.mode]), `${Math.round(d.render_scale[S.config.mode] * 100)}%`]]),
      v => set({ render_scale: { [S.config.mode]: Number(v) } }, true),
      'If this mode stutters on the Pi, draw it smaller and scale it up. Each mode remembers its own setting; the clock and text stay sharp.'),
    slider('Area left', area[0], 0, 0.9, 0.01, v => setArea(0, v)),
    slider('Area top', area[1], 0, 0.9, 0.01, v => setArea(1, v)),
    slider('Area width', area[2], 0.05, 1, 0.01, v => setArea(2, v)),
    slider('Area height', area[3], 0.05, 1, 0.01, v => setArea(3, v), '', 'Where the visualizer sits on the screen (fractions of the screen).'),
    toggle('Dim when silent', S.config.idle.dim_when_silent, v => patch({ idle: { dim_when_silent: v } }, true)),
    slider('Dim after', S.config.idle.after_s, 5, 3600, 5, v => patch({ idle: { after_s: v } }), ' s'));
}

// ------------------------------------------------------- mic calibration --

const levelListeners = new Set();

// Collect input levels (dBFS) from the live stream for `seconds`.
function collectLevels(seconds, onTick) {
  return new Promise(resolve => {
    const vals = [];
    const t0 = performance.now();
    const fn = db => {
      vals.push(db);
      const done = (performance.now() - t0) / 1000;
      if (onTick) onTick(Math.min(1, done / seconds));
      if (done >= seconds) { levelListeners.delete(fn); resolve(vals); }
    };
    levelListeners.add(fn);
    setTimeout(() => { if (levelListeners.delete(fn)) resolve(vals); }, seconds * 1000 + 3000);
  });
}

const pct = (sorted, p) => sorted[Math.min(sorted.length - 1, Math.floor(p * sorted.length))];

function renderMicCheck() {
  const box = $('#mic-check');
  const meterFill = h('i'), marker = h('b', { title: 'Silence threshold' });
  const meter = h('div', { class: 'meter' }, meterFill, marker);
  const reading = h('span', { class: 'reading' }, '—');
  const result = h('p', { class: 'hint', id: 'mic-result' }, 'Use these once the frame is on the wall, in its usual spot.');
  const quiet = h('button', { class: 'ghost' }, 'Measure quiet room (5 s)');
  const music = h('button', { class: 'ghost' }, 'Check with music (10 s)');
  box.replaceChildren(h('div', { class: 'form' },
    h('div', { class: 'row' }, h('span', {}, 'Mic level'), meter, reading),
    h('div', { class: 'buttons' }, quiet, music), result));

  const pos = db => Math.max(0, Math.min(100, db + 100)) + '%';
  const placeMarker = () => { marker.style.left = pos(S.config.audio.noise_floor_db); };
  placeMarker();
  const live = (db, silent) => {
    if (!document.body.contains(meter)) { levelListeners.delete(live); return; }
    meterFill.style.width = pos(db);
    meterFill.classList.toggle('quiet', silent);
    reading.textContent = `${db.toFixed(0)} dB`;
  };
  levelListeners.add(live);

  const busy = (b, on) => { quiet.disabled = music.disabled = on; if (on) b.dataset.label = b.textContent; else b.textContent = b.dataset.label; };
  quiet.onclick = async () => {
    busy(quiet, true);
    result.textContent = 'Keep the room quiet (no music, no talking)…';
    const vals = await collectLevels(5, p => (quiet.textContent = `Listening… ${Math.round(p * 100)}%`));
    busy(quiet, false);
    if (vals.length < 10) { result.textContent = 'No signal from the visualizer. Is the dashboard connected?'; return; }
    vals.sort((a, b) => a - b);
    const noise = pct(vals, 0.9);
    if (noise > -40) {
      result.textContent = `That's loud for a quiet room (about ${noise.toFixed(0)} dB). Was music or talking going on? Nothing changed; try again when it's quiet.`;
      return;
    }
    const floor = Math.max(-100, Math.min(-20, Math.round(noise + 4)));
    patch({ audio: { noise_floor_db: floor } }, true);
    placeMarker();
    renderAudio();
    $('#mic-result').textContent = `Room noise is about ${noise.toFixed(0)} dB. Silence threshold set to ${floor} dB, so the visuals rest when it's quiet.`;
  };
  music.onclick = async () => {
    busy(music, true);
    result.textContent = 'Play music at your usual listening volume…';
    const vals = await collectLevels(10, p => (music.textContent = `Listening… ${Math.round(p * 100)}%`));
    busy(music, false);
    if (vals.length < 10) { result.textContent = 'No signal from the visualizer. Is the dashboard connected?'; return; }
    vals.sort((a, b) => a - b);
    const typical = pct(vals, 0.5), loud = pct(vals, 0.98);
    const sep = typical - S.config.audio.noise_floor_db;
    let msg;
    if (loud > -3) msg = `Very loud (peaks near ${loud.toFixed(0)} dB): the mic may distort. Lower Input gain by about ${Math.ceil(loud + 6)} dB.`;
    else if (sep >= 20) msg = `Great: music sits about ${sep.toFixed(0)} dB above the silence threshold.`;
    else if (sep >= 10) msg = `Works, but music is only ${sep.toFixed(0)} dB above the silence threshold. Play a bit louder or move the mic closer to the speakers for livelier visuals.`;
    else if (sep > 0) msg = `Music is barely above the silence threshold (${sep.toFixed(0)} dB). Move the mic closer, play louder, or run "Measure quiet room" again in a quieter moment.`;
    else msg = `Music isn't reaching the mic above the room noise. Check the mic wiring and Mic channel, then try again.`;
    result.textContent = msg;
  };
}

function renderAudio() {
  const a = S.config.audio;
  const set = (p, now) => patch({ audio: p }, now);
  renderMicCheck();
  $('#audio-form').replaceChildren(
    slider('Input gain', a.gain_db, -20, 40, 1, v => set({ gain_db: v }), ' dB', 'Raise if the visuals barely move; lower if everything is pinned.'),
    slider('Silence below', a.noise_floor_db, -100, -20, 1, v => set({ noise_floor_db: v }), ' dB', 'Sounds quieter than this count as silence.'),
    slider('Rise speed', a.attack_ms, 1, 200, 1, v => set({ attack_ms: v }), ' ms'),
    slider('Fall speed', a.release_ms, 10, 2000, 10, v => set({ release_ms: v }), ' ms'),
    slider('Dynamic range', a.range_db, 20, 80, 1, v => set({ range_db: v }), ' dB'),
    slider('Treble boost', a.band_agc, 0, 1, 0.05, v => set({ band_agc: v }), '', 'How much quiet frequency ranges are lifted to stay visible.'),
    slider('Frequency bands', a.bands, 8, 128, 1, v => set({ bands: v })),
    choice('Mic channel', a.channel, [['left', 'Left (L/R pin to ground)'], ['right', 'Right (L/R pin to 3.3 V)']], v => set({ channel: v }, true),
      'Applies after restarting the visualizer.'),
    text('Audio device', a.device, 63, v => set({ device: v }), 'auto'));
}

// ---------------------------------------------------------------- status --

function renderStatus() {
  const s = S.status;
  const el = $('#status');
  const parts = [`${s.fps.toFixed(0)} fps`, `${s.cpu.toFixed(0)}% CPU`];
  if (s.temp_c > 0) parts.push(`${s.temp_c.toFixed(0)}°C`);
  if (!s.audio_ok) parts.push('no mic');
  el.textContent = parts.join(' · ');
  el.classList.toggle('bad', !s.audio_ok || s.temp_c > 75);
  const up = s.uptime_s, d = Math.floor(up / 86400), hh = Math.floor(up % 86400 / 3600), mm = Math.floor(up % 3600 / 60);
  const rows = [
    ['Frame rate', `${s.fps.toFixed(1)} fps`],
    ['CPU (of one core)', `${s.cpu.toFixed(1)}%`],
    ['CPU per frame', `${s.frame_ms.toFixed(2)} ms`],
    ['Temperature', s.temp_c > 0 ? `${s.temp_c.toFixed(1)} °C` : 'n/a'],
    ['Resolution', `${s.width}×${s.height}`],
    ['Microphone', s.audio_ok ? 'working' : 'not found'],
    ['Dropped audio', String(s.dropped)],
    ['Up for', `${d ? d + 'd ' : ''}${hh}h ${mm}m`],
    ['Device', `${s.hostname}.local (${s.platform})`],
  ];
  $('#status-detail').replaceChildren(...rows.flatMap(([k, v]) => [h('dt', {}, k), h('dd', {}, v)]));
}

async function pollStatus() {
  try {
    S.status = await api('GET', '/api/status');
    renderStatus();
  } catch (_) {
    $('#status').textContent = 'offline';
    $('#status').classList.add('bad');
  }
  if (S.media.some(it => it.status === 'processing')) refreshMedia();
}

// -------------------------------------------------------------- spectrum --

function setupSpectrum() {
  const canvas = $('#spectrum');
  const ctx = canvas.getContext('2d');
  let last = null;
  const draw = () => {
    const dpr = window.devicePixelRatio || 1;
    const w = canvas.clientWidth * dpr, hh = canvas.clientHeight * dpr;
    if (canvas.width !== w || canvas.height !== hh) { canvas.width = w; canvas.height = hh; }
    ctx.clearRect(0, 0, w, hh);
    if (!last) return;
    const nb = last[0];
    const bw = w / nb;
    const pal = allPalettes().find(p => p.name === S?.config.palette.name);
    const grad = ctx.createLinearGradient(0, hh, 0, 0);
    (pal ? pal.stops : ['#20d6e8', '#8b7bff']).forEach((c, i, a) => grad.addColorStop(i / (a.length - 1), c));
    ctx.fillStyle = grad;
    for (let i = 0; i < nb; i++) {
      const v = last[1 + i] / 255;
      ctx.fillRect(i * bw + bw * 0.12, hh - v * hh, bw * 0.76, v * hh);
    }
    if (last[nb + 9]) {
      ctx.fillStyle = 'rgba(154,154,176,.8)';
      ctx.font = `${12 * dpr}px system-ui`;
      ctx.fillText('silent', 8 * dpr, 16 * dpr);
    }
  };
  const connect = () => {
    const ws = new WebSocket(`ws://${location.host}/ws`);
    ws.binaryType = 'arraybuffer';
    ws.onmessage = e => {
      last = new Uint8Array(e.data);
      const nb = last[0];
      if (last.length >= nb + 11) {
        const db = last[nb + 10] - 100, silent = !!last[nb + 9];
        levelListeners.forEach(fn => fn(db, silent));
      }
      requestAnimationFrame(draw);
    };
    ws.onclose = () => { last = null; draw(); setTimeout(connect, 2000); };
  };
  connect();
  window.addEventListener('resize', draw);
}

// ------------------------------------------------------------------ tabs --

function setupTabs() {
  document.querySelectorAll('.tabs button').forEach(btn => btn.addEventListener('click', () => {
    document.querySelectorAll('.tabs button').forEach(b => b.setAttribute('aria-selected', String(b === btn)));
    document.querySelectorAll('.tab').forEach(t => (t.hidden = t.id !== 'tab-' + btn.dataset.tab));
    try { localStorage.setItem('vis-tab', btn.dataset.tab); } catch (_) {}
  }));
  let saved = null;
  try { saved = localStorage.getItem('vis-tab'); } catch (_) {}
  const btn = saved && document.querySelector(`.tabs button[data-tab="${saved}"]`);
  if (btn) btn.click();
}

function renderAll() {
  renderModes();
  renderPalettes();
  renderEffects();
  renderLibrary();
  renderOverlay();
  renderDisplay();
  renderAudio();
  renderStatus();
}

(async function main() {
  setupTabs();
  setupPaletteEditor();
  setupUpload();
  try {
    await load();
  } catch (e) {
    $('#status').textContent = 'cannot reach the visualizer';
    $('#status').classList.add('bad');
    return;
  }
  setupSpectrum();
  setInterval(pollStatus, 3000);
})();
