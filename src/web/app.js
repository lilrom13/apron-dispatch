'use strict';
// Apron Dispatch: live map for a tablet. Read-only client of WeatherWebServer (src/app).

const $ = (id) => document.getElementById(id);
const clamp = (v, lo, hi) => Math.min(hi, Math.max(lo, v));
const RAD = Math.PI / 180;
const TILE = 256;
const MIN_ZOOM = 2;
const MAX_ZOOM = 17;
const RADAR_REACH_DEG = 2;      // X-Plane's scan: 120 NM each way
const RADAR_CELL_DEG = 1 / 60;  // one cell per NM
const FORECAST_RAIN_MIN = 0.2;  // mm/h

const storage = {
  get(key) { try { return localStorage.getItem('apron.' + key); } catch { return null; } },
  set(key, value) { try { localStorage.setItem('apron.' + key, value); } catch { /* private browsing */ } },
};

let code = new URLSearchParams(location.search).get('code') || storage.get('code') || '';
let state = null;
let plan = {};         // the part of the state that seldom changes: {mission, route, alternate, stations, stationSource, briefing}
let planVersion = '';
let track = [];
let trackVersion = '';
let page = 'map';      // or 'side', 'plan', 'check', 'notes'
let radar = null;     // {count, lat, lon, base, top, cloud, rain}
let forecast = null;  // for the rain layers: {id, rainGrid, cloudGrid, rain, low, mid, high, cloud}
let wxLayers = [];    // from api/layers: {id, name, unit, levels, defaultLevel, smooth, field, bands}
let field = null;     // {key, grid, smooth, values} or with {east, north} for wind
let follow = false;
let fittedMission = null;
let selected = null;  // ICAO of the open airport
const show = {
  radar: storage.get('radar') !== '0',
  layer: storage.get('layer') || 'overview', // id of a weather layer, or 'off'
  stations: storage.get('stations') !== '0',
  dark: storage.get('dark') === '1',
};

// ---- Map projection: Web Mercator, the world is 0..1 in x and y ---------------------------------

const view = { x: 0.52, y: 0.34, zoom: 5 };
const size = { w: 1, h: 1 };
const lonToX = (lon) => (lon + 180) / 360;
const latToY = (lat) => {
  const s = Math.sin(clamp(lat, -85.0511, 85.0511) * RAD);
  return 0.5 - Math.log((1 + s) / (1 - s)) / (4 * Math.PI);
};
const xToLon = (x) => ((((x * 360 - 180) + 540) % 360) + 360) % 360 - 180;
const yToLat = (y) => Math.atan(Math.sinh(Math.PI * (1 - 2 * y))) / RAD;
const worldPx = (zoom = view.zoom) => TILE * 2 ** zoom;
const wrap = (dx) => dx - Math.round(dx); // shortest way around the world

function toScreen(lat, lon) {
  const w = worldPx();
  return { x: size.w / 2 + wrap(lonToX(lon) - view.x) * w, y: size.h / 2 + (latToY(lat) - view.y) * w };
}
function toLatLon(px, py) {
  const w = worldPx();
  return { lat: yToLat(view.y + (py - size.h / 2) / w), lon: xToLon(view.x + (px - size.w / 2) / w) };
}

function distanceNm(a, b) {
  const p = Math.sin((b.lat - a.lat) * RAD / 2) ** 2 +
    Math.cos(a.lat * RAD) * Math.cos(b.lat * RAD) * Math.sin((b.lon - a.lon) * RAD / 2) ** 2;
  return 2 * Math.asin(Math.sqrt(Math.min(1, p))) * 3440.065;
}
function greatCirclePoint(a, b, f) {
  const d = distanceNm(a, b) / 3440.065;
  if (d < 1e-9 || Math.PI - d < 1e-9) return f < 0.5 ? a : b;
  const p = Math.sin((1 - f) * d) / Math.sin(d);
  const q = Math.sin(f * d) / Math.sin(d);
  const x = p * Math.cos(a.lat * RAD) * Math.cos(a.lon * RAD) + q * Math.cos(b.lat * RAD) * Math.cos(b.lon * RAD);
  const y = p * Math.cos(a.lat * RAD) * Math.sin(a.lon * RAD) + q * Math.cos(b.lat * RAD) * Math.sin(b.lon * RAD);
  const z = p * Math.sin(a.lat * RAD) + q * Math.sin(b.lat * RAD);
  return { lat: Math.atan2(z, Math.hypot(x, y)) / RAD, lon: Math.atan2(y, x) / RAD };
}
function greatCircle(a, b) {
  const steps = clamp(Math.floor(distanceNm(a, b) / 40), 1, 120);
  return Array.from({ length: steps + 1 }, (_, i) => greatCirclePoint(a, b, i / steps));
}

function setView(x, y, zoom) {
  view.zoom = clamp(zoom, MIN_ZOOM, MAX_ZOOM);
  view.x = x - Math.floor(x);
  view.y = clamp(y, 0, 1);
  redraw();
}
function zoomAt(px, py, zoom) { // keeps the place under the finger where it is
  const z = clamp(zoom, MIN_ZOOM, MAX_ZOOM);
  const shift = 1 / worldPx() - 1 / worldPx(z);
  setView(view.x + (px - size.w / 2) * shift, view.y + (py - size.h / 2) * shift, z);
}

function fitRoute() {
  const points = [];
  const route = state ? state.route : [];
  route.forEach((n, i) => {
    points.push(n);
    if (i + 1 < route.length) for (const f of [0.25, 0.5, 0.75]) points.push(greatCirclePoint(n, route[i + 1], f));
  });
  if (state && state.alternate) points.push(state.alternate);
  if (state && state.aircraft) points.push(state.aircraft);
  if (!points.length) return;
  const x0 = lonToX(points[0].lon);
  const xs = points.map((p) => x0 + wrap(lonToX(p.lon) - x0)); // in one piece across the date line
  const ys = points.map((p) => latToY(p.lat));
  const box = { l: Math.min(...xs), r: Math.max(...xs), t: Math.min(...ys), b: Math.max(...ys) };
  const zoom = Math.log2(Math.min(Math.max(160, size.w - 150) / Math.max(1e-3, box.r - box.l),
                                  Math.max(160, size.h - 130) / Math.max(1e-3, box.b - box.t)) / TILE);
  setView((box.l + box.r) / 2, (box.t + box.b) / 2, Math.min(zoom, 10));
}

// ---- Drawing --------------------------------------------------------------------------------------

const layers = {};
for (const id of ['tiles', 'wx', 'top']) layers[id] = { canvas: $(id), ctx: $(id).getContext('2d') };

function resize() {
  const box = $('map').getBoundingClientRect();
  size.w = Math.max(1, Math.round(box.width));
  size.h = Math.max(1, Math.round(box.height));
  const dpr = window.devicePixelRatio || 1;
  for (const { canvas } of Object.values(layers)) {
    canvas.width = Math.round(size.w * dpr);
    canvas.height = Math.round(size.h * dpr);
  }
  wxImage.valid = false;
  redraw();
}

let frame = 0;
function redraw() {
  if (!frame) frame = requestAnimationFrame(() => { frame = 0; draw(); });
}
function draw() {
  const dpr = window.devicePixelRatio || 1;
  for (const { ctx } of Object.values(layers)) {
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, size.w, size.h);
  }
  drawTiles(layers.tiles.ctx);
  drawWeather(layers.wx.ctx);
  if (show.layer === 'wind' && fieldReady()) drawWindBarbs(layers.wx.ctx);
  drawTop(layers.top.ctx);
}

// Tiles come from the PC's cache. At most three requests at a time: browsers allow six connections
// to a server, and the live data must never wait behind slow tiles.
const tiles = new Map(); // "z/x/y" -> {img, ready, retryAt}
let tilesLoading = 0;
let wanted = [];

function drawTiles(ctx) {
  const z = clamp(Math.floor(view.zoom + 0.2), MIN_ZOOM, MAX_ZOOM);
  const n = 2 ** z;
  const px = worldPx() / n;
  const left = view.x * worldPx() - size.w / 2;
  const top = view.y * worldPx() - size.h / 2;
  wanted = [];
  for (let ty = Math.max(0, Math.floor(top / px)); ty <= Math.min(n - 1, Math.floor((top + size.h) / px)); ++ty) {
    for (let tx = Math.floor(left / px); tx <= Math.floor((left + size.w) / px); ++tx) {
      const wx = ((tx % n) + n) % n;
      const x = tx * px - left;
      const y = ty * px - top;
      const key = `${z}/${wx}/${ty}`;
      const tile = tiles.get(key);
      if (tile && tile.ready) {
        tiles.delete(key); // keep the most recently used at the end
        tiles.set(key, tile);
        ctx.drawImage(tile.img, x, y, px + 0.6, px + 0.6);
        continue;
      }
      wanted.push({ key, d: Math.hypot(x + px / 2 - size.w / 2, y + px / 2 - size.h / 2) });
      for (let up = 1; up <= 5 && z - up >= MIN_ZOOM; ++up) { // a blurry parent until it is there
        const f = 2 ** up;
        const parent = tiles.get(`${z - up}/${Math.floor(wx / f)}/${Math.floor(ty / f)}`);
        if (!parent || !parent.ready) continue;
        const part = TILE / f;
        ctx.drawImage(parent.img, (wx % f) * part, (ty % f) * part, part, part, x, y, px + 0.6, px + 0.6);
        break;
      }
    }
  }
  wanted.sort((a, b) => a.d - b.d);
  loadTiles();
}

function loadTiles() {
  if (!state) return; // no data yet: the access code may be missing or wrong
  const now = Date.now();
  for (const { key } of wanted) {
    if (tilesLoading >= 3) return;
    const known = tiles.get(key);
    if (known && (known.ready || now < known.retryAt)) continue;
    const tile = { img: new Image(), ready: false, retryAt: Infinity };
    tiles.set(key, tile);
    ++tilesLoading;
    const done = (ok) => {
      if (tile.retryAt !== Infinity) return; // already given up on
      clearTimeout(giveUp);
      --tilesLoading;
      tile.ready = ok;
      tile.retryAt = Date.now() + 8000;
      for (const k of tiles.keys()) {
        if (tiles.size <= 500) break;
        tiles.delete(k);
      }
      if (ok) redraw();
      loadTiles();
    };
    const giveUp = setTimeout(() => done(false), 15000); // a hanging request must not block the others
    tile.img.onload = () => done(true);
    tile.img.onerror = () => done(false);
    tile.img.src = `tiles/${key}?code=${encodeURIComponent(code)}`;
  }
}

// Weather is rendered once per position into an image of its own, then moved along while the map moves.
const wxImage = { canvas: document.createElement('canvas'), valid: false, x: 0, y: 0, zoom: 0, at: 0 };
let wxTimer = 0;

const rgba = (r, g, b, a) => ((a << 24) | (b << 16) | (g << 8) | r) >>> 0; // ImageData order
const RAIN = [[22, 163, 74], [234, 179, 8], [239, 68, 68], [217, 70, 239]];
const radarBand = (ratio) => (ratio >= 0.8 ? 3 : ratio >= 0.52 ? 2 : ratio >= 0.24 ? 1 : 0);
const forecastBand = (mm) => (mm >= 25 ? 3 : mm >= 8 ? 2 : mm >= 2 ? 1 : 0);

const layer = () => wxLayers.find((l) => l.id === show.layer) || null;
const levelOf = (l) => {
  const saved = storage.get('level.' + l.id);
  return saved !== null && saved < l.levels.length ? Number(saved) : l.defaultLevel;
};
const layerName = (l) => (l.levels.length ? `${l.name} (${l.levels[levelOf(l)]})` : l.name);
const fieldKey = () => (layer() && layer().field && state && state.forecast ? `${layer().id} ${levelOf(layer())} ${state.forecast.id}` : '');
const fieldReady = () => field && field.key === fieldKey();
// The radar belongs to the rain layers; the others cover the whole map
const radarShown = () => show.radar && !(layer() && layer().field);

function radarBox() {
  if (!radarShown() || !state || !state.live || !state.aircraft) return null;
  const { lat, lon } = state.aircraft;
  const p = toScreen(lat, lon);
  const half = RADAR_REACH_DEG / Math.max(0.05, Math.cos(lat * RAD)) / 360 * worldPx();
  return { l: p.x - half, r: p.x + half, t: toScreen(lat + RADAR_REACH_DEG, lon).y, b: toScreen(lat - RADAR_REACH_DEG, lon).y };
}

function drawWeather(ctx) {
  const moved = wxImage.x !== view.x || wxImage.y !== view.y || wxImage.zoom !== view.zoom;
  if (!wxImage.valid || moved) {
    const wait = wxImage.valid ? 90 - (performance.now() - wxImage.at) : 0;
    if (wait <= 0) renderWeather();
    else if (!wxTimer) wxTimer = setTimeout(() => { wxTimer = 0; redraw(); }, wait);
  }
  const scale = 2 ** (view.zoom - wxImage.zoom);
  const w = worldPx();
  const x = size.w / 2 + wrap(wxImage.x - view.x) * w - wxImage.canvas.width / 2 * scale;
  const y = size.h / 2 + (wxImage.y - view.y) * w - wxImage.canvas.height / 2 * scale;
  ctx.drawImage(wxImage.canvas, x, y, wxImage.canvas.width * scale, wxImage.canvas.height * scale);
}

// The two grid lines around a coordinate, for bilinear interpolation
function gridColumn(g, lon) {
  const pos = ((((lon - g.west) % 360) + 360) % 360) / g.step;
  const a = Math.floor(pos) % g.columns;
  return { a, b: (a + 1) % g.columns, f: pos - Math.floor(pos) };
}
function gridRow(g, lat) {
  const pos = clamp((g.north - lat) / g.step, 0, g.rows - 1);
  const a = Math.floor(pos);
  return { a: a * g.columns, b: Math.min(a + 1, g.rows - 1) * g.columns, f: pos - a };
}
function gridValue(values, row, col) {
  const t = values[row.a + col.a] + (values[row.a + col.b] - values[row.a + col.a]) * col.f;
  const u = values[row.b + col.a] + (values[row.b + col.b] - values[row.b + col.a]) * col.f;
  return t + (u - t) * row.f;
}

function nearestValue(values, row, col) {
  return values[(row.f < 0.5 ? row.a : row.b) + (col.f < 0.5 ? col.a : col.b)];
}
const fieldValue = (row, col) => (field.smooth ? gridValue : nearestValue)(field.values, row, col);

function renderField(out, w, h, scale) {
  const bands = layer().bands.map((b) => ({ from: b.from, color: b.color[3] ? rgba(...b.color) : 0 }));
  const cols = Array.from({ length: w }, (_, x) => gridColumn(field.grid, xToLon(view.x + (x + 0.5 - w / 2) / scale)));
  for (let y = 0; y < h; ++y) {
    const wy = view.y + (y + 0.5 - h / 2) / scale;
    if (wy < 0 || wy > 1) continue;
    const row = gridRow(field.grid, yToLat(wy));
    for (let x = 0, i = y * w; x < w; ++x, ++i) {
      const v = fieldValue(row, cols[x]);
      for (let n = bands.length - 1; n >= 0; --n) { // no match for NaN: nothing there
        if (v >= bands[n].from) { out[i] = bands[n].color; break; }
      }
    }
  }
}

function windAt(lat, lon) {
  const row = gridRow(field.grid, lat);
  const col = gridColumn(field.grid, lon);
  const east = gridValue(field.east, row, col);
  const north = gridValue(field.north, row, col);
  return { from: (Math.atan2(-east, -north) / RAD + 360) % 360, speed: Math.hypot(east, north) };
}

function drawWindBarbs(ctx) {
  const step = 80;
  ctx.lineCap = ctx.lineJoin = 'round';
  for (let y = step; y < size.h; y += step) {
    for (let x = step / 2; x < size.w; x += step) {
      const at = toLatLon(x, y);
      const { from, speed } = windAt(at.lat, at.lon);
      let rest = Math.round(speed / 5) * 5;
      if (rest < 5) continue;
      ctx.save();
      ctx.translate(x, y);
      ctx.rotate(from * RAD);
      ctx.beginPath();
      ctx.moveTo(0, 0);
      ctx.lineTo(0, -26);
      let p = -26;
      for (; rest >= 50; rest -= 50, p += 7) { ctx.moveTo(0, p); ctx.lineTo(9, p + 3); ctx.lineTo(0, p + 6); ctx.closePath(); }
      for (; rest >= 10; rest -= 10, p += 4) { ctx.moveTo(0, p); ctx.lineTo(8, p - 3); }
      if (rest >= 5) { if (p === -26) p += 4; ctx.moveTo(0, p); ctx.lineTo(4.5, p - 1.7); }
      for (const [color, width] of show.dark ? [['#000a', 4], ['#fff', 1.7]] : [['#fffc', 4], ['#0f172a', 1.7]]) {
        ctx.strokeStyle = ctx.fillStyle = color;
        ctx.lineWidth = width;
        ctx.stroke();
        ctx.fill();
      }
      ctx.restore();
    }
  }
}

function renderWeather() {
  const { w, h } = size;
  const canvas = wxImage.canvas;
  canvas.width = w;
  canvas.height = h;
  const ctx = canvas.getContext('2d');
  const image = ctx.createImageData(w, h);
  const out = new Uint32Array(image.data.buffer);
  const cloudRgb = show.dark ? [148, 197, 255] : [71, 85, 105];
  const scale = worldPx();

  const chosen = layer();
  if (chosen && chosen.field) {
    if (fieldReady()) renderField(out, w, h, scale);
  } else if (chosen && forecast) {
    const hole = radarBox();
    const stripes = RAIN.map(([r, g, b]) => [rgba(r, g, b, 185), rgba(r, g, b, 70)]);
    const clouds = Array.from({ length: 101 }, (_, i) => rgba(...cloudRgb, 10 + Math.floor(i * 0.7)));
    const rainCols = [];
    const cloudCols = [];
    for (let x = 0; x < w; ++x) {
      const lon = xToLon(view.x + (x + 0.5 - w / 2) / scale);
      rainCols.push(gridColumn(forecast.rainGrid, lon));
      cloudCols.push(gridColumn(forecast.cloudGrid, lon));
    }
    for (let y = 0; y < h; ++y) {
      const wy = view.y + (y + 0.5 - h / 2) / scale;
      if (wy < 0 || wy > 1) continue;
      const lat = yToLat(wy);
      const rainRow = gridRow(forecast.rainGrid, lat);
      const cloudRow = gridRow(forecast.cloudGrid, lat);
      const inHole = hole && y >= hole.t && y <= hole.b;
      for (let x = 0, i = y * w; x < w; ++x, ++i) {
        if (inHole && x >= hole.l && x <= hole.r) continue;
        const rain = gridValue(forecast.rain, rainRow, rainCols[x]) / 10;
        if (rain >= FORECAST_RAIN_MIN) {
          out[i] = stripes[forecastBand(rain)][(x + y) % 8 < 4 ? 0 : 1];
          continue;
        }
        const cloud = chosen.id === 'rain' ? 0 : gridValue(forecast.cloud, cloudRow, cloudCols[x]);
        if (cloud >= 10) out[i] = clouds[Math.min(100, cloud | 0)];
      }
    }
  }

  if (radarShown() && radar && state && state.aircraft) {
    const fill = (i, color) => {
      const cell = RADAR_CELL_DEG / Math.max(0.05, Math.cos(radar.lat[i] * RAD)) / 360 * scale;
      const s = Math.max(1, cell * 1.04) / 2;
      const cx = w / 2 + wrap(lonToX(radar.lon[i]) - view.x) * scale;
      const cy = h / 2 + (latToY(radar.lat[i]) - view.y) * scale;
      const x0 = Math.max(0, Math.round(cx - s));
      const x1 = Math.min(w, Math.max(Math.round(cx - s) + 1, Math.round(cx + s)));
      const y1 = Math.min(h, Math.max(Math.round(cy - s) + 1, Math.round(cy + s)));
      for (let y = Math.max(0, Math.round(cy - s)); y < y1; ++y) if (x1 > x0) out.fill(color, y * w + x0, y * w + x1);
    };
    for (let i = 0; i < radar.count && !(chosen && chosen.id === 'rain'); ++i) {
      if (radar.cloud[i] >= 0.1) fill(i, rgba(...cloudRgb, 22 + Math.floor(radar.cloud[i] * 88)));
    }
    for (let i = 0; i < radar.count; ++i) { // rain on top of cloud
      const r = radar.rain[i];
      if (r >= 0.04) fill(i, rgba(...RAIN[radarBand(r)], 120 + Math.floor(r * 90)));
    }
  }

  ctx.putImageData(image, 0, 0);
  Object.assign(wxImage, { valid: true, x: view.x, y: view.y, zoom: view.zoom, at: performance.now() });
}

function drawLine(ctx, points, strokes) {
  const w = worldPx();
  ctx.beginPath();
  let last = null;
  for (const p of points) {
    const s = toScreen(p.lat, p.lon);
    if (last !== null) s.x -= Math.round((s.x - last) / w) * w;
    if (last === null) ctx.moveTo(s.x, s.y); else ctx.lineTo(s.x, s.y);
    last = s.x;
  }
  ctx.lineJoin = ctx.lineCap = 'round';
  for (const [color, width, dash] of strokes) {
    ctx.strokeStyle = color;
    ctx.lineWidth = width;
    ctx.setLineDash(dash || []);
    ctx.stroke();
  }
  ctx.setLineDash([]);
}

const CATEGORY = { VFR: '#15803d', MVFR: '#1d4ed8', IFR: '#b91c1c', LIFR: '#a21caf' };
const FONT = '600 13px -apple-system, "Segoe UI", system-ui, sans-serif';

function drawTop(ctx) {
  if (!state) return;
  const casing = show.dark ? 'rgba(0,0,0,.6)' : 'rgba(255,255,255,.85)';

  const box = radarBox();
  if (box) {
    ctx.strokeStyle = ctx.fillStyle = show.dark ? '#7cc4ff' : '#0a246a';
    ctx.lineWidth = 1.5;
    ctx.setLineDash([6, 5]);
    ctx.strokeRect(box.l, box.t, box.r - box.l, box.b - box.t);
    ctx.setLineDash([]);
    ctx.font = FONT;
    if (box.r - box.l > 100) ctx.fillText('Live radar', box.l + 6, box.t + 17);
  }

  const { route, alternate } = state;
  if (alternate && route.length) {
    drawLine(ctx, greatCircle(route[route.length - 1], alternate), [[casing, 5], [show.dark ? '#38bdf8' : '#0369a1', 2.5, [8, 7]]]);
  }
  for (let i = 0; i + 1 < route.length; ++i) {
    const active = state.aircraft && state.progress && state.progress.leg === i;
    drawLine(ctx, greatCircle(route[i], route[i + 1]), [[casing, 6], [active ? '#e0129a' : '#8b30d6', active ? 3.5 : 2.5]]);
  }
  if (state.track.length > 1) {
    const pts = state.track.map(([lat, lon]) => ({ lat, lon }));
    if (state.aircraft) {
      const last = pts[pts.length - 1];
      if (Math.hypot(state.aircraft.lat - last.lat, state.aircraft.lon - last.lon) < 0.25) {
        pts.push(state.aircraft);
      }
    }
    let seg = [];
    for (const pt of pts) {
      if (seg.length && Math.hypot(pt.lat - seg[seg.length - 1].lat, pt.lon - seg[seg.length - 1].lon) > 0.5) {
        if (seg.length > 1) drawLine(ctx, seg, [[casing, 5], ['#f59e0b', 2.5]]);
        seg = [];
      }
      seg.push(pt);
    }
    if (seg.length > 1) drawLine(ctx, seg, [[casing, 5], ['#f59e0b', 2.5]]);
  }

  if (state.parkingSpots && state.parkingSpots.length) {
    const showAll = view.zoom >= 12;
    const showAllLabels = view.zoom >= 14.5;
    for (const wantSel of [false, true]) {
      for (const sp of state.parkingSpots) {
        if (Boolean(sp.selected) !== wantSel) continue;
        if (!wantSel && !showAll) continue;
        const p = toScreen(sp.lat, sp.lon);
        if (p.x < -30 || p.y < -30 || p.x > size.w + 30 || p.y > size.h + 30) continue;
        const fill = wantSel ? (sp.dep ? '#16a34a' : '#0284c7') : '#64748b';
        const r = wantSel ? 6.5 : 4;
        const rad = (sp.hdg || 0) * RAD;
        ctx.beginPath();
        ctx.moveTo(p.x, p.y);
        ctx.lineTo(p.x + Math.sin(rad) * (r + 6), p.y - Math.cos(rad) * (r + 6));
        ctx.strokeStyle = fill;
        ctx.lineWidth = wantSel ? 2.4 : 1.5;
        ctx.stroke();
        ctx.beginPath();
        ctx.arc(p.x, p.y, r, 0, 2 * Math.PI);
        ctx.fillStyle = fill;
        ctx.fill();
        ctx.strokeStyle = '#fff';
        ctx.lineWidth = wantSel ? 2 : 1;
        ctx.stroke();
        if (wantSel || showAllLabels) {
          const text = wantSel ? `${sp.dep ? 'DEP' : 'ARR'} ${sp.name}` : sp.name;
          ctx.font = FONT;
          const tw = ctx.measureText(text).width + 8;
          ctx.fillStyle = show.dark ? 'rgba(8,20,38,0.88)' : 'rgba(255,255,255,0.92)';
          ctx.strokeStyle = fill;
          ctx.lineWidth = wantSel ? 1.5 : 1;
          ctx.fillRect(p.x + r + 4, p.y - 9, tw, 18);
          ctx.strokeRect(p.x + r + 4, p.y - 9, tw, 18);
          ctx.fillStyle = wantSel ? fill : (show.dark ? '#e2e8f0' : '#1e293b');
          ctx.fillText(text, p.x + r + 8, p.y + 4);
        }
      }
    }
  }

  const taken = [];
  const label = (text, p, gap, colors, must) => {
    ctx.font = FONT;
    const lines = text.split('\n');
    const w = Math.max(...lines.map((l) => ctx.measureText(l).width)) + 12;
    const h = lines.length * 16 + 6;
    const spots = [[p.x + gap, p.y - h / 2], [p.x - gap - w, p.y - h / 2], [p.x - w / 2, p.y + gap], [p.x - w / 2, p.y - gap - h]];
    const open = spots.filter(([x, y]) => !taken.some((r) => x < r.x + r.w && x + w > r.x && y < r.y + r.h && y + h > r.y));
    const free = open.find(([x, y]) => x >= 0 && y >= 0 && x + w <= size.w && y + h <= size.h) || open[0]; // not cut off, if possible
    if (!free && !must) return;
    const [x, y] = free || spots[0];
    taken.push({ x, y, w, h });
    ctx.fillStyle = colors.bg;
    ctx.strokeStyle = colors.line;
    ctx.lineWidth = 1.5;
    ctx.fillRect(x, y, w, h);
    ctx.strokeRect(x, y, w, h);
    ctx.fillStyle = colors.text;
    lines.forEach((l, i) => ctx.fillText(l, x + 6, y + 17 + i * 16));
  };

  if (state.aircraft) {
    const a = state.aircraft;
    const p = toScreen(a.lat, a.lon);
    const name = (state.mission && state.mission.tail) || 'X-Plane';
    taken.push({ x: p.x - 10, y: p.y - 10, w: 20, h: 20 });
    label(`${name}\n${altitude(a.altFt)}  ${a.gsKts} kt`, p, 18, { bg: '#0b1626', line: '#facc15', text: '#facc15' }, true);
  }
  if (show.stations) {
    const dot = (s) => {
      const p = toScreen(s.lat, s.lon);
      if (p.x < -20 || p.y < -20 || p.x > size.w + 20 || p.y > size.h + 20) return;
      const color = CATEGORY[s.weather.category] || '#52627a';
      ctx.beginPath();
      ctx.arc(p.x, p.y, s.icao === selected ? 9 : 7, 0, 2 * Math.PI);
      ctx.fillStyle = color;
      ctx.fill();
      ctx.strokeStyle = s.icao === selected ? '#f59e0b' : '#fff';
      ctx.lineWidth = s.icao === selected ? 3 : 2;
      ctx.stroke();
      label(`${s.icao} ${wind(s.weather)}`, p, 13, { bg: '#fff', line: color, text: '#0f172a' }, s.icao === selected);
    };
    // The selected airport first, so that its label gets the best place
    [...state.stations].sort((a, b) => (b.icao === selected) - (a.icao === selected)).forEach(dot);
  }
  if (state.aircraft) {
    const p = toScreen(state.aircraft.lat, state.aircraft.lon);
    ctx.save();
    ctx.translate(p.x, p.y);
    ctx.rotate(state.aircraft.headingTrue * RAD);
    ctx.globalAlpha = state.live ? 1 : 0.55;
    ctx.beginPath();
    ctx.moveTo(0, -15);
    for (const [x, y] of [[2.5, -5], [14, 4], [14, 7], [2.5, 3.5], [2, 10], [6, 13.5], [6, 15.5], [0, 14]]) ctx.lineTo(x, y);
    for (const [x, y] of [[-6, 15.5], [-6, 13.5], [-2, 10], [-2.5, 3.5], [-14, 7], [-14, 4], [-2.5, -5]]) ctx.lineTo(x, y);
    ctx.closePath();
    ctx.lineWidth = 3;
    ctx.strokeStyle = '#0b1626';
    ctx.stroke();
    ctx.fillStyle = '#facc15';
    ctx.fill();
    ctx.restore();
  }
}

// ---- Text -----------------------------------------------------------------------------------------

const has = (v) => v !== null && v !== undefined;
const feet = (v) => `${Math.round(v).toLocaleString('en-US')} ft`;
const altitude = (ft) => (ft >= 18000 ? `FL${String(Math.round(ft / 100)).padStart(3, '0')}` : feet(ft));
const degrees = (d) => String(Math.round(d) % 360 || 360).padStart(3, '0');
const percent = (r) => `${Math.round(r * 100)}%`;
const timeZ = (iso) => `${iso.slice(11, 16)}Z`;

function wind(w) {
  if (!w.windKts) return 'calm';
  const gust = has(w.gustKts) ? `G${w.gustKts}` : '';
  return `${has(w.windDir) && !w.windVariable ? degrees(w.windDir) : 'VRB'}/${w.windKts}${gust} kt`;
}
function hours(min) { return `${Math.floor(min / 60)} h ${String(min % 60).padStart(2, '0')}`; }

function fill(list, rows) {
  list.replaceChildren(...rows.flatMap(([name, value]) => {
    const dt = document.createElement('dt');
    const dd = document.createElement('dd');
    dt.textContent = name;
    dd.textContent = value;
    return [dt, dd];
  }));
}

function updatePanel() {
  const { mission, aircraft: a, weather: w, progress: p } = state;
  $('mission').textContent = mission ? mission.code : 'No mission selected';
  $('route-label').textContent = mission ? `${mission.dep} to ${mission.arr}${mission.alt ? `, alternate ${mission.alt}` : ''}` : '';
  $('link').textContent = state.live ? 'X-Plane live' : 'X-Plane not connected';
  $('link').className = state.live ? 'badge live' : 'badge';

  $('flight-box').hidden = !a;
  if (a) {
    const phase = p ? p.phase[0] + p.phase.slice(1).toLowerCase() : 'Flight';
    $('phase').textContent = (state.live ? '' : 'Last known: ') + phase + (a.replay ? ' (replay)' : a.paused ? ' (paused)' : '');
    const rows = [['Altitude', altitude(a.altFt)], ['Ground speed', `${a.gsKts} kt`], ['Vertical speed', `${a.vsFpm} ft/min`]];
    if (p) {
      rows.push(['To go', `${Math.round(p.remainingNm)} of ${Math.round(p.totalNm)} NM`]);
      if (p.eteMin > 0) rows.push(['Time to go', hours(p.eteMin) + (p.eta ? `, at ${p.eta}Z` : '')]);
      if (state.onTime) rows.push(['Arrival', state.onTime.delay]);
      if (state.onTime && state.onTime.next) rows.push(['Next flight', state.onTime.next]);
      if (state.fuel) rows.push(['Fuel', state.fuel]);
      if (state.arrival && state.arrival.descent) rows.push(['Descent', state.arrival.descent]);
      if (state.arrival && state.arrival.landing) rows.push(['Landing', state.arrival.landing]);
    }
    if (state.departure) rows.push(['Before takeoff', state.departure.length ? state.departure.join(' ') : 'All as planned']);
    fill($('flight-values'), rows);
  }
  $('here-box').hidden = !w;
  if (w) {
    const clouds = w.clouds.map((c) => `${percent(c.cover)} ${feet(c.baseFt)} to ${feet(c.topFt)}`);
    fill($('here-values'), [
      ['Wind', w.windKts ? `${degrees(w.windDir)} / ${w.windKts} kt` : 'calm'],
      ['Temperature', `${w.tempC} °C`],
      ['QNH', `${Math.round(w.qnh)} hPa`],
      ['Visibility', `${w.visibilitySm} SM`],
      ['Clouds', clouds.length ? clouds.join(', ') : 'none'],
      ['Precipitation', percent(w.precipitation)],
      ['Turbulence', `felt ${w.turbulence || 'not measured'}` +
        (w.turbulenceForecast ? `, forecast ${w.turbulenceForecast}` : '')],
      ['Icing', percent(w.icing)],
    ]);
  }
  updateNearest(state.nearest || []);
  updateStations();
  updateLayer();
}

// Where to land from here when something goes wrong
let nearestShown = '';
function updateNearest(list) {
  const key = JSON.stringify(list);
  if (key === nearestShown) return;
  nearestShown = key;
  $('nearest-box').hidden = !list.length;
  $('nearest').replaceChildren(...list.map((a) => {
    const li = document.createElement('li');
    const line = (tag, text, cls) => {
      const e = document.createElement(tag);
      e.textContent = text;
      if (cls) e.className = cls;
      li.append(e);
    };
    line('strong', a.icao);
    line('span', a.category || 'No report', `cat ${CATEGORY[a.category] ? a.category : ''}`);
    line('span', a.name, 'line');
    const facts = [`${String(a.course).padStart(3, '0')}° true`, `${a.nm} NM`];
    if (has(a.minutes)) facts.push(`${a.minutes} min`);
    facts.push(`runway ${feet(a.runwayFt)}`);
    line('span', facts.join(', '), 'line');
    if (has(a.fuelLeft)) line('span', a.fuelLeft ? `${a.fuelLeft} of fuel left` : 'Not enough fuel', a.fuelLeft ? 'line' : 'line bad');
    if (a.metar) line('span', a.metar, 'line muted');
    return li;
  }));
}

let layerShown = '';
function updateLayer() {
  const l = layer();
  let text = '';
  if (l && state.forecast) {
    text = l.field && fieldMissing === fieldKey() ? `No file from X-Plane for ${l.name.toLowerCase()}`
      : l.field && !fieldReady() ? `Loading ${l.name.toLowerCase()}`
      : `${layerName(l)}: real-world forecast from X-Plane for ${timeZ(state.forecast.valid)}`;
    if (state.forecastNote) text += '. Not used by the simulator, its real weather is off.';
  } else if (l) {
    text = 'No forecast file from X-Plane for this time';
  }
  $('forecast-time').textContent = text;
  if (layerShown === show.layer) return;
  layerShown = show.layer;
  $('rain-legend').hidden = !!(l && l.field);
  $('field-legend').hidden = !(l && l.field);
  if (l && l.field) {
    $('field-legend').replaceChildren(`${l.name} (${l.unit})`, ...l.bands.filter((b) => b.color[3]).map((b) => {
      const item = document.createElement('span');
      const swatch = document.createElement('i');
      swatch.className = 'sw';
      swatch.style.background = `rgb(${b.color.slice(0, 3).join(',')})`;
      item.append(swatch, b.label);
      return item;
    }));
  }
}

const ROLE = { DEP: 'Departure', ARR: 'Arrival', ALT: 'Alternate', CORRIDOR: 'Near route', ROUTE: 'On route', 'NEAR ACFT': 'Near aircraft' };
let stationsShown = '';
function updateStations() {
  const briefing = state.briefing ? state.briefing.stations : [];
  const list = [...state.stations];
  for (const b of briefing) if (!list.some((s) => s.icao === b.icao)) list.push({ icao: b.icao, role: '', name: '', weather: b });

  const key = JSON.stringify([list, briefing, selected]);
  if (key === stationsShown) return; // do not disturb scrolling and text selection
  stationsShown = key;
  $('no-stations').hidden = list.length > 0;
  $('station-source').textContent = list.length ? state.stationSource : '';

  $('stations').replaceChildren(...list.map((s) => {
    const w = s.weather;
    const el = (tag, cls, text) => {
      const e = document.createElement(tag);
      if (cls) e.className = cls;
      if (text) e.textContent = text;
      return e;
    };
    const li = el('li');
    const button = el('button', 'station');
    const open = s.icao === selected;
    button.setAttribute('aria-expanded', open);
    button.append(el('strong', '', s.icao), el('span', 'role', [ROLE[s.role] || s.role, s.name].filter(Boolean).join(', ')));
    const cat = w.category || 'No data';
    button.append(el('span', `cat ${CATEGORY[cat] ? cat : ''}`, cat));
    const facts = [wind(w)];
    if (w.visibility) facts.push(`${w.visibility} SM`);
    facts.push(has(w.ceilingFt) ? `ceiling ${feet(w.ceilingFt)}` : 'no ceiling');
    if (has(w.tempC)) facts.push(`${Math.round(w.tempC)} °C`);
    if (has(w.qnh)) facts.push(`Q${Math.round(w.qnh)}`);
    button.append(el('span', 'line', w.category || w.metar ? facts.join(', ') : ''));
    button.onclick = () => selectStation(open ? null : s.icao, true);
    li.append(button);
    if (open) {
      const reports = el('div', 'reports');
      const inWords = storage.get('words') === 'yes';
      const add = (title, text, words) => { if (text) reports.append(el('h3', '', title), el('p', inWords && words ? 'words' : '', (inWords && words) || text)); };
      const b = briefing.find((x) => x.icao === s.icao);
      const bare = (metar) => (metar || '').replace(/^(METAR|SPECI) /, '');
      const same = !b || b === w || !b.metar || bare(b.metar) === bare(w.metar);
      add(same ? 'METAR' : 'METAR in X-Plane', w.metar, w.metarWords);
      if (!same) add('METAR in the briefing', b.metar, b.metarWords);
      const taf = b && b.taf ? b : w;
      add('TAF', taf.taf, taf.tafWords);
      if (!reports.childElementCount) reports.append(el('p', '', 'No report for this airport.'));
      else {
        const change = el('button', 'words-button', inWords ? 'Show the code' : 'In plain words');
        change.onclick = () => { storage.set('words', inWords ? 'no' : 'yes'); updateStations(); };
        reports.append(change);
      }
      li.append(reports);
    }
    return li;
  }));
}

function selectStation(icao, center) {
  selected = icao;
  const s = state.stations.find((x) => x.icao === icao);
  if (s && center) {
    setFollow(false);
    setView(lonToX(s.lon), latToY(s.lat), view.zoom);
  }
  updateStations();
  if (icao && !center) {
    const open = document.querySelector('.station[aria-expanded="true"]');
    if (open) open.parentElement.scrollIntoView({ block: 'nearest' });
  }
  redraw();
}

function describeField(at) {
  const row = gridRow(field.grid, at.lat);
  const col = gridColumn(field.grid, at.lon);
  const v = fieldValue(row, col);
  const hundreds = (ft) => feet(Math.round(Math.max(0, ft) / 100) * 100);
  switch (show.layer) {
    case 'tops':
    case 'base': return Number.isNaN(v) ? 'No cloud' : hundreds(v);
    case 'storms': {
      if (Number.isNaN(v)) return 'None';
      const base = nearestValue(field.base, row, col);
      const cover = nearestValue(field.cover, row, col);
      return `Top ${hundreds(v)}${Number.isNaN(base) ? '' : `\nBase ${hundreds(base)}`}` +
        `${Number.isNaN(cover) ? '' : `\n${Math.round(cover)}% of the area`}`;
    }
    case 'turbulence':
      return `${v >= 0.45 ? 'Severe, ' : v >= 0.2 ? 'Moderate, ' : v >= 0.15 ? 'Light, ' : ''}EDR ${v.toFixed(2)}`;
    case 'cover': return `${Math.round(v)}%`;
    case 'visibility': return v >= 10 ? '10+ SM' : `${v.toFixed(1)} SM`;
    case 'temperature': return `${Math.round(v)} °C`;
    case 'wind': {
      const { from, speed } = windAt(at.lat, at.lon);
      return speed < 1 ? 'Calm' : `${degrees(Math.round(from) || 360)} / ${Math.round(speed)} kt`;
    }
    default: return '';
  }
}

// Values under the finger
function probe(px, py) {
  const at = toLatLon(px, py);
  const box = radarBox();
  let text = '';
  if (box && px > box.l && px < box.r && py > box.t && py < box.b) {
    text = 'Live radar: clear';
    const halfLon = RADAR_CELL_DEG / 2 / Math.cos(at.lat * RAD);
    for (let i = 0; radar && i < radar.count; ++i) {
      if (Math.abs(radar.lat[i] - at.lat) > RADAR_CELL_DEG / 2 || Math.abs(radar.lon[i] - at.lon) > halfLon) continue;
      text = `Live radar\nPrecipitation ${percent(radar.rain[i])}\nCloud ${percent(radar.cloud[i])}`;
      if (radar.cloud[i] >= 0.03) text += `, ${feet(radar.base[i])} to ${feet(radar.top[i])}`;
      break;
    }
  } else if (layer() && layer().field) {
    if (fieldReady()) text = `${layerName(layer())}\nForecast for ${timeZ(state.forecast.valid)}\n${describeField(at)}`;
  } else if (layer() && forecast && state.forecast) {
    const row = gridRow(forecast.cloudGrid, at.lat);
    const col = gridColumn(forecast.cloudGrid, at.lon);
    const pct = (v) => `${Math.round(gridValue(v, row, col))}%`;
    const rain = gridValue(forecast.rain, gridRow(forecast.rainGrid, at.lat), gridColumn(forecast.rainGrid, at.lon)) / 10;
    text = `Forecast for ${timeZ(state.forecast.valid)}\nRain ${rain.toFixed(1)} mm/h\n` +
      `Clouds low ${pct(forecast.low)}, middle ${pct(forecast.mid)}, high ${pct(forecast.high)}`;
  }
  const bubble = $('probe');
  bubble.hidden = !text;
  if (!text) return;
  bubble.textContent = text;
  bubble.style.left = `${clamp(px + 14, 8, Math.max(8, size.w - bubble.offsetWidth - 8))}px`;
  bubble.style.top = `${clamp(py - bubble.offsetHeight - 14, 8, size.h)}px`;
}

// ---- Touch, mouse and buttons ---------------------------------------------------------------------

const pointers = new Map();
let gesture = null;

function startGesture() {
  const p = [...pointers.values()];
  gesture = !p.length ? null : {
    x: p.reduce((s, q) => s + q.x, 0) / p.length,
    y: p.reduce((s, q) => s + q.y, 0) / p.length,
    d: p.length > 1 ? Math.hypot(p[0].x - p[1].x, p[0].y - p[1].y) : 0,
    moved: gesture ? gesture.moved : false,
  };
}
const local = (e) => {
  const box = $('top').getBoundingClientRect();
  return { x: e.clientX - box.left, y: e.clientY - box.top };
};

$('top').addEventListener('pointerdown', (e) => {
  try { $('top').setPointerCapture(e.pointerId); } catch { /* the finger is already up again */ }
  pointers.set(e.pointerId, local(e));
  if (pointers.size === 1) gesture = null;
  $('probe').hidden = true;
  startGesture();
});
$('top').addEventListener('pointermove', (e) => {
  if (!pointers.has(e.pointerId)) return;
  pointers.set(e.pointerId, local(e));
  const old = gesture;
  startGesture();
  if (!old.moved && pointers.size === 1 && Math.hypot(gesture.x - old.x, gesture.y - old.y) < 7) {
    gesture = old; // still a tap
    return;
  }
  gesture.moved = true;
  setFollow(false);
  setView(view.x - (gesture.x - old.x) / worldPx(), view.y - (gesture.y - old.y) / worldPx(), view.zoom);
  if (old.d > 0 && gesture.d > 0) zoomAt(gesture.x, gesture.y, view.zoom + Math.log2(gesture.d / old.d));
});
let lastTap = { at: 0, x: 0, y: 0 };
function endPointer(e) {
  if (!pointers.has(e.pointerId)) return;
  const p = pointers.get(e.pointerId);
  pointers.delete(e.pointerId);
  const tap = e.type === 'pointerup' && !pointers.size && gesture && !gesture.moved;
  startGesture();
  if (!tap || !state) return;
  if (e.timeStamp - lastTap.at < 300 && Math.hypot(p.x - lastTap.x, p.y - lastTap.y) < 30) {
    $('probe').hidden = true;
    lastTap.at = 0;
    return zoomAt(p.x, p.y, view.zoom + 1);
  }
  lastTap = { at: e.timeStamp, x: p.x, y: p.y };
  const near = !show.stations ? null : state.stations
    .map((s) => ({ icao: s.icao, d: Math.hypot(toScreen(s.lat, s.lon).x - p.x, toScreen(s.lat, s.lon).y - p.y) }))
    .sort((a, b) => a.d - b.d)[0];
  if (near && near.d < 24) selectStation(near.icao, false);
  else probe(p.x, p.y);
}
$('top').addEventListener('pointerup', endPointer);
$('top').addEventListener('pointercancel', endPointer);
$('top').addEventListener('wheel', (e) => {
  e.preventDefault();
  const p = local(e);
  zoomAt(p.x, p.y, view.zoom - clamp(e.deltaY / 250, -1, 1));
}, { passive: false });
for (const type of ['gesturestart', 'gesturechange']) document.addEventListener(type, (e) => e.preventDefault()); // Safari's page zoom

function setFollow(on) {
  follow = on;
  $('follow').setAttribute('aria-pressed', on);
  if (on) followAircraft();
}
function followAircraft() {
  if (follow && state && state.aircraft) setView(lonToX(state.aircraft.lon), latToY(state.aircraft.lat), view.zoom);
}

$('zoom-in').onclick = () => zoomAt(size.w / 2, size.h / 2, view.zoom + 0.7);
$('zoom-out').onclick = () => zoomAt(size.w / 2, size.h / 2, view.zoom - 0.7);
$('follow').onclick = () => setFollow(!follow);
$('fit').onclick = () => { setFollow(false); fitRoute(); };
$('layers').onclick = () => {
  const open = $('layer-menu').hidden;
  $('layer-menu').hidden = !open;
  $('layers').setAttribute('aria-expanded', open);
};
$('panel-toggle').onclick = () => {
  const open = $('panel').hidden;
  $('panel').hidden = !open;
  $('panel-toggle').setAttribute('aria-expanded', open);
  resize();
};
for (const [id, key] of [['show-radar', 'radar'], ['show-stations', 'stations'], ['dark-map', 'dark']]) {
  $(id).checked = show[key];
  $(id).onchange = () => {
    show[key] = $(id).checked;
    storage.set(key, show[key] ? '1' : '0');
    $('map').classList.toggle('dark', show.dark);
    $('probe').hidden = true;
    wxImage.valid = false;
    if (state) updatePanel();
    redraw();
  };
}
$('map').classList.toggle('dark', show.dark);

function fillPickers() {
  $('layer').replaceChildren(...wxLayers.map((l) => new Option(l.name, l.id)), new Option('Off', 'off'));
  if (!layer() && show.layer !== 'off') show.layer = 'overview';
  $('layer').value = show.layer;
  fillLevels();
}
function fillLevels() {
  const l = layer();
  $('level-row').hidden = !l || !l.levels.length;
  $('show-radar').disabled = !!(l && l.field);
  if (l) {
    $('level').replaceChildren(...l.levels.map((name, i) => new Option(name, i)));
    $('level').value = levelOf(l);
  }
}
function layerChanged() {
  $('probe').hidden = true;
  wxImage.valid = false;
  if (!state) return;
  loadForecast();
  loadField();
  updateLayer();
  redraw();
}
$('layer').onchange = () => {
  show.layer = $('layer').value;
  storage.set('layer', show.layer);
  fillLevels();
  layerChanged();
};
$('level').onchange = () => {
  storage.set('level.' + show.layer, $('level').value);
  layerChanged();
};

// ---- Pages ----------------------------------------------------------------------------------------

const pageButtons = [...document.querySelectorAll('nav button')];
function openPage(name) {
  page = name;
  for (const b of pageButtons) {
    b.setAttribute('aria-pressed', b.dataset.page === name);
    $(`page-${b.dataset.page}`).hidden = b.dataset.page !== name;
  }
  if (name === 'plan' || name === 'check') { kneeboardAt = 0; loadKneeboard(); }
  if (name === 'notes') drawInk();
  if (name === 'side') { sideAt = 0; loadSide(); }
  if (name === 'map') resize();
}
for (const b of pageButtons) b.onclick = () => openPage(b.dataset.page);

// The weather along the route from the side, drawn by the PC for the size of this screen.
let sideAt = 0;
let sideUrl = '';
async function loadSide() {
  if (Date.now() - sideAt < 15000) return;
  sideAt = Date.now();
  const box = $('page-side').getBoundingClientRect();
  try {
    const r = await request('api/profile.png', `&w=${Math.round(box.width - 28)}&h=${Math.round(box.height - 60)}&scale=${devicePixelRatio || 1}`);
    URL.revokeObjectURL(sideUrl);
    sideUrl = URL.createObjectURL(new Blob([r.body], { type: 'image/png' }));
    $('side-picture').src = sideUrl;
    $('side-picture').hidden = false;
    $('side-note').textContent = `X-Plane's forecast for ${timeZ(r.valid)} along the route`;
  } catch (e) {
    if (!e.missing) { sideAt = 0; return; } // the next poll tries again
    $('side-picture').hidden = true;
    $('side-note').textContent = 'No forecast from X-Plane for this route. Its files are there when X-Plane has used real weather within the last hours.';
  }
}

let kneeboardAt = 0;
let kneeboardShown = '';
async function loadKneeboard() {
  if (Date.now() - kneeboardAt < 10000) return;
  kneeboardAt = Date.now();
  let text;
  try {
    text = new TextDecoder().decode((await request('api/kneeboard')).body);
  } catch { kneeboardAt = 0; return; } // the next poll tries again
  if (text === kneeboardShown) return; // do not disturb scrolling and text selection
  kneeboardShown = text;
  const board = JSON.parse(text);
  $('plan-empty').hidden = !!board.cards;
  $('plan-alerts').replaceChildren(...(board.alerts || []).map(([level, title, detail]) => {
    const li = document.createElement('li');
    const name = document.createElement('strong');
    li.className = level;
    name.textContent = title;
    li.append(name, detail);
    return li;
  }));
  $('plan-charts').hidden = !(board.charts || []).length;
  $('plan-charts').replaceChildren('Charts: ', ...(board.charts || []).map(([icao, page]) => {
    const link = document.createElement('a');
    link.textContent = icao;
    link.href = page;
    link.target = '_blank';
    link.rel = 'noopener noreferrer';
    return link;
  }));
  $('plan-cards').replaceChildren(...(board.cards || []).map((card) => {
    const box = document.createElement('section');
    const title = document.createElement('h2');
    const list = document.createElement('dl');
    title.textContent = card.title;
    fill(list, card.rows);
    box.append(title, list);
    if (card.note) {
      const note = document.createElement('p');
      note.className = 'muted';
      note.textContent = card.note;
      box.append(note);
    }
    return box;
  }));
  checklists = board.checklists || [];
  emergencies = board.emergencies || [];
  checkNote = checklists.length ? board.checklistNote || '' : 'No mission yet. Select one in Apron Dispatch, on the live map.';
  emergencyNote = emergencies.length ? board.emergencyNote || ''
    : 'No emergency checklists for this aircraft. Write them in the aircraft window, under Emergency.';
  drawChecklists();
  $('plan-sheet-box').hidden = !board.sheet;
  $('plan-sheet').textContent = board.sheet || '';
}

// Checklists: one at a time. What is ticked and which list is open stay on this device, for each mission. A tick
// belongs to what the item said, so it goes when the plan changes: another fuel or V1 has to be checked again.
let checklists = [];
let ticked = new Set();
let openList = null; // its title
let emergencies = [];
let inEmergency = false; // showing the emergency procedures instead of the normal lists
let openEmergency = null;
let checkNote = '';
let emergencyNote = '';
const shownLists = () => (inEmergency ? emergencies : checklists);
const itemKey = (list, n) => `${emergencies.includes(list) ? '!' : ''}${list.title}/${n}/${list.items[n].join('/')}`;
const ticksIn = (list) => list.items.filter((_, n) => ticked.has(itemKey(list, n))).length;
const isDone = (list) => ticksIn(list) === list.items.length;
function openChecklists(mission) {
  try { ticked = new Set(JSON.parse(storage.get(`check.${mission}`))); } catch { ticked = new Set(); }
  openList = storage.get(`list.${mission}`);
  inEmergency = false; // another flight starts on the normal lists
  openEmergency = null;
  drawChecklists();
}
function showOpen(title) {
  if (inEmergency) openEmergency = title;
  else {
    openList = title;
    storage.set(`list.${notesOf}`, title);
  }
}
function showChecklist(title) {
  showOpen(title);
  drawChecklists();
  $('check-list').scrollTop = 0;
  $('check-tabs').querySelector('[aria-selected="true"]')?.scrollIntoView({ block: 'nearest', inline: 'center' });
}
function drawChecklists() {
  const lists = shownLists();
  const open = inEmergency ? openEmergency : openList;
  // no procedure is picked for you: in an emergency the wrong one must not look like the right one
  const list = lists.find((l) => l.title === open) || (inEmergency ? null : lists.find((l) => !isDone(l)) || lists[0]);
  $('page-check').classList.toggle('emergency', inEmergency);
  $('check-emergency').setAttribute('aria-pressed', inEmergency);
  $('check-emergency').textContent = inEmergency ? 'Back to normal' : 'Emergency';
  $('check-note').textContent = inEmergency ? emergencyNote : checkNote;
  $('check-tabs').replaceChildren(...lists.map((each) => {
    const tab = document.createElement('button');
    const count = document.createElement('small');
    count.textContent = isDone(each) ? 'complete' : `${ticksIn(each)} / ${each.items.length}`;
    tab.setAttribute('role', 'tab');
    tab.setAttribute('aria-selected', each === list);
    tab.className = isDone(each) ? 'done' : '';
    tab.append(each.title, count);
    tab.onclick = () => showChecklist(each.title);
    return tab;
  }));
  $('check-title').textContent = list ? list.title : inEmergency ? 'Emergency' : 'Checklists';
  $('check-count').textContent = list ? `${ticksIn(list)} of ${list.items.length} done` : '';
  $('check-reset').disabled = ![...checklists, ...emergencies].some(ticksIn);
  const after = !inEmergency && list && isDone(list) ? lists.slice(lists.indexOf(list) + 1).find((l) => !isDone(l)) : null;
  $('check-next').hidden = !after;
  if (after) {
    $('check-next').textContent = `Next: ${after.title}`;
    $('check-next').onclick = () => showChecklist(after.title);
  }
  if (!list) {
    $('check-list').replaceChildren();
    return;
  }
  let next = -1; // the first one open after the last tick
  list.items.forEach((_, n) => {
    if (ticked.has(itemKey(list, n))) next = -1;
    else if (next < 0) next = n;
  });
  $('check-list').replaceChildren(...list.items.map(([text, answer], n) => {
    const key = itemKey(list, n);
    const item = document.createElement('button');
    const name = document.createElement('span');
    const value = document.createElement('b');
    name.textContent = text;
    value.textContent = answer;
    item.setAttribute('role', 'checkbox');
    item.setAttribute('aria-checked', ticked.has(key));
    item.className = n === next ? 'next' : '';
    item.append(name, value);
    item.onclick = () => {
      if (!ticked.delete(key)) ticked.add(key);
      storage.set(`check.${notesOf}`, JSON.stringify([...ticked]));
      showOpen(list.title); // it stays open when it is complete
      drawChecklists();
    };
    return item;
  }));
}
$('check-reset').onclick = () => {
  if (!confirm('Untick every item of this mission?')) return;
  ticked.clear();
  storage.set(`check.${notesOf}`, '[]');
  inEmergency = false;
  openEmergency = null;
  if (checklists.length) showChecklist(checklists[0].title);
  else drawChecklists();
};
$('check-emergency').onclick = () => {
  inEmergency = !inEmergency;
  openEmergency = null;
  drawChecklists();
  $('check-list').scrollTop = 0;
};

// Notes: typed text and lines drawn with a finger or pencil. x and y are thousandths of the width.
let notesOf = null;
let ink = [];
let line = null;
function openNotes(mission) {
  if (notesOf === mission) return;
  notesOf = mission;
  $('notes-title').textContent = state.mission ? `Notes for ${state.mission.code}` : 'Notes';
  $('note-text').value = storage.get(`notes.${mission}`) || '';
  try { ink = JSON.parse(storage.get(`ink.${mission}`)) || []; } catch { ink = []; }
  drawInk();
  openChecklists(mission);
}
// The form printed behind the handwriting: every part of a clearance has its box
const NOTE_FORM = [
  [['DEPARTURE ATIS', ['INFO', 'RUNWAY', 'QNH'], ['WIND', 'TEMP / DEW']],
   ['CLEARANCE', ['CLEARED TO', 'RUNWAY'], ['ROUTE / SID'], ['ALTITUDE', 'SQUAWK'], ['FREQUENCY', 'SLOT']]],
  [['TAXI', ['RUNWAY', 'HOLD SHORT'], ['VIA']],
   ['ARRIVAL ATIS', ['INFO', 'RUNWAY', 'QNH'], ['WIND', 'TRANS. LEVEL']],
   ['APPROACH', ['APPROACH / STAR'], ['GO AROUND']]],
];
function drawNoteForm(ctx, width, height) {
  const columns = width > 620 ? NOTE_FORM : [NOTE_FORM.flat()];
  const small = 11000 / width;
  const w = 1000 / columns.length;
  ctx.textBaseline = 'top';
  columns.forEach((boxes, c) => {
    const rows = boxes.reduce((n, b) => n + b.length - 1, 0);
    const head = small * 2;
    const row = Math.max(small * 3.4, (height / width * 1000 - head * boxes.length) / rows);
    let y = 0;
    for (const [title, ...lines] of boxes) {
      ctx.fillStyle = '#dcd6c0';
      ctx.fillRect(c * w, y, w, head);
      ctx.fillStyle = '#4a4636';
      ctx.font = `700 ${small}px system-ui`;
      ctx.fillText(title, c * w + small * 0.6, y + small * 0.5);
      y += head;
      for (const line of lines) {
        ctx.font = `600 ${small * 0.9}px system-ui`;
        line.forEach((name, i) => {
          ctx.strokeStyle = '#cfc8ae';
          ctx.strokeRect(c * w + i * w / line.length, y, w / line.length, row);
          ctx.fillStyle = '#6b654e';
          ctx.fillText(name, c * w + i * w / line.length + small * 0.6, y + small * 0.4);
        });
        y += row;
      }
    }
  });
}
let noteForm = storage.get('noteform') !== '0';
$('note-form').setAttribute('aria-pressed', noteForm);
$('note-form').onclick = () => {
  noteForm = !noteForm;
  storage.set('noteform', noteForm ? '1' : '0');
  $('note-form').setAttribute('aria-pressed', noteForm);
  drawInk();
};
function drawInk() {
  const canvas = $('ink');
  canvas.classList.toggle('form', noteForm);
  const { width, height } = canvas.getBoundingClientRect();
  if (!width) return;
  const ratio = devicePixelRatio || 1;
  canvas.width = width * ratio;
  canvas.height = height * ratio;
  const ctx = canvas.getContext('2d');
  ctx.scale(ratio * width / 1000, ratio * width / 1000);
  ctx.lineWidth = 1000 / width;
  if (noteForm) drawNoteForm(ctx, width, height);
  ctx.lineWidth = 2200 / width;
  ctx.lineJoin = ctx.lineCap = 'round';
  ctx.strokeStyle = '#14213d';
  for (const l of ink) {
    ctx.beginPath();
    ctx.moveTo(l[0], l[1]);
    if (l.length === 2) ctx.lineTo(l[0] + 0.1, l[1]);
    for (let i = 2; i < l.length; i += 2) ctx.lineTo(l[i], l[i + 1]);
    ctx.stroke();
  }
}
const saveInk = () => storage.set(`ink.${notesOf}`, JSON.stringify(ink));
const inkPoint = (e) => {
  const box = $('ink').getBoundingClientRect();
  return [(e.clientX - box.left) / box.width * 1000, (e.clientY - box.top) / box.width * 1000].map((v) => Math.round(v * 10) / 10);
};
$('ink').addEventListener('pointerdown', (e) => {
  if (line) return; // the other hand resting on the glass
  try { $('ink').setPointerCapture(e.pointerId); } catch { /* the finger is already up again */ }
  line = { id: e.pointerId, points: inkPoint(e) };
  ink.push(line.points);
  drawInk();
});
$('ink').addEventListener('pointermove', (e) => {
  if (!line || line.id !== e.pointerId) return;
  for (const part of e.getCoalescedEvents ? e.getCoalescedEvents() : [e]) line.points.push(...inkPoint(part));
  drawInk();
});
for (const type of ['pointerup', 'pointercancel']) $('ink').addEventListener(type, (e) => {
  if (!line || line.id !== e.pointerId) return;
  line = null;
  saveInk();
});
$('undo-ink').onclick = () => { ink.pop(); saveInk(); drawInk(); };
$('clear-ink').onclick = () => {
  if (!ink.length || !confirm('Clear the drawing of this mission?')) return;
  ink = [];
  saveInk();
  drawInk();
};
$('note-text').oninput = () => storage.set(`notes.${notesOf}`, $('note-text').value);
new ResizeObserver(drawInk).observe($('ink'));

// ---- Data from the PC -----------------------------------------------------------------------------

async function request(path, query = '') {
  const stop = new AbortController();
  const timer = setTimeout(() => stop.abort(), 10000);
  try {
    const r = await fetch(`${path}?code=${encodeURIComponent(code)}${query}`, { cache: 'no-store', signal: stop.signal });
    if (r.status === 403 || r.status === 429) throw Object.assign(new Error(), { denied: r.status });
    if (!r.ok) throw Object.assign(new Error(`${path}: ${r.status}`), { missing: r.status === 404 });
    return { id: r.headers.get('X-Forecast-Id'), field: r.headers.get('X-Field'), valid: r.headers.get('X-Valid'), body: await r.arrayBuffer() };
  } finally {
    clearTimeout(timer);
  }
}

function askForCode(status) {
  $('code-error').textContent = status === 429 ? 'Too many wrong codes. Wait a minute and try again.'
    : code ? 'That code is not right. Check it in Apron Dispatch.' : '';
  $('code-form').hidden = false;
}
$('code-form').onsubmit = (e) => {
  e.preventDefault();
  code = $('code').value.trim();
  $('code-form').hidden = true;
  poll();
};

let radarVersion = -1;
let radarAt = 0;
let radarBusy = false;
async function loadRadar() {
  if (radarBusy || !radarShown() || state.radar.version === radarVersion || Date.now() - radarAt < 3000) return;
  radarBusy = true;
  try {
    const version = state.radar.version;
    const { body } = await request('api/radar');
    const d = new DataView(body);
    const count = Math.floor(body.byteLength / 14);
    const r = { count, lat: new Float32Array(count), lon: new Float32Array(count), base: new Float32Array(count),
                top: new Float32Array(count), cloud: new Float32Array(count), rain: new Float32Array(count) };
    for (let i = 0, o = 0; i < count; ++i, o += 14) {
      r.lat[i] = d.getFloat32(o, true);
      r.lon[i] = d.getFloat32(o + 4, true);
      r.base[i] = d.getUint16(o + 8, true) * 100;
      r.top[i] = d.getUint16(o + 10, true) * 100;
      r.cloud[i] = d.getUint8(o + 12) / 255;
      r.rain[i] = d.getUint8(o + 13) / 255;
    }
    radar = r;
    radarVersion = version;
    radarAt = Date.now();
    wxImage.valid = false;
    redraw();
  } catch { /* next poll tries again */ } finally { radarBusy = false; }
}

let forecastBusy = false;
async function loadForecast() {
  const info = state.forecast;
  if (!info) {
    if (forecast) { forecast = null; wxImage.valid = false; redraw(); }
    return;
  }
  if (forecastBusy || !layer() || layer().field || (forecast && forecast.id === info.id)) return;
  forecastBusy = true;
  try {
    const { id, body } = await request('api/forecast');
    const nRain = info.rain.columns * info.rain.rows;
    const nCloud = info.cloud.columns * info.cloud.rows;
    if (id !== info.id || body.byteLength !== nRain + 3 * nCloud) return; // just replaced by a newer one
    const part = (n) => new Uint8Array(body, nRain + n * nCloud, nCloud);
    const [low, mid, high] = [part(0), part(1), part(2)];
    const cloud = new Uint8Array(nCloud);
    for (let i = 0; i < nCloud; ++i) cloud[i] = Math.max(low[i], mid[i], high[i]);
    forecast = { id, rainGrid: info.rain, cloudGrid: info.cloud, rain: new Uint8Array(body, 0, nRain), low, mid, high, cloud };
    wxImage.valid = false;
    redraw();
  } catch { /* next poll tries again */ } finally { forecastBusy = false; }
}

let fieldBusy = false;
let fieldMissing = '';
let fieldMissingAt = 0;
async function loadField() {
  const key = fieldKey();
  if (fieldBusy || !key || (field && field.key === key)) return;
  if (fieldMissing === key && Date.now() - fieldMissingAt < 15000) return;
  fieldBusy = true;
  const l = layer();
  try {
    const got = await request('api/field', `&layer=${l.id}&level=${levelOf(l)}`);
    const grid = JSON.parse(got.field);
    const n = grid.columns * grid.rows;
    const d = new DataView(got.body);
    const read = (part, scale = grid.scale) => Float32Array.from({ length: n }, (_, i) => {
      const v = d.getInt16((part * n + i) * 2, true);
      return v === -32768 ? NaN : v / scale;
    });
    const next = { key: key.replace(/\S+$/, grid.id), grid, smooth: l.smooth };
    if (l.id === 'wind') {
      next.east = read(0);
      next.north = read(1);
      next.values = next.east.map((east, i) => Math.hypot(east, next.north[i]));
    } else {
      next.values = read(0);
    }
    if (l.id === 'storms') {
      next.base = read(1);
      next.cover = read(2, 10);
    }
    field = next;
    fieldMissing = '';
    wxImage.valid = false;
  } catch (e) {
    if (e.missing) { fieldMissing = key; fieldMissingAt = Date.now(); } // otherwise the next poll tries again
  } finally { fieldBusy = false; }
  if (state) updateLayer();
  redraw();
  if (fieldKey() !== key) loadField(); // another layer was picked meanwhile
}

let pollTimer = 0;
let failures = 0;
async function poll() {
  clearTimeout(pollTimer);
  try {
    const { body } = await request('api/state', `&plan=${planVersion}&track=${trackVersion}`);
    if (!wxLayers.length) {
      wxLayers = JSON.parse(new TextDecoder().decode((await request('api/layers')).body));
      fillPickers();
    }
    const previous = state;
    const next = JSON.parse(new TextDecoder().decode(body));
    if (next.plan) plan = next.plan;
    if (next.track) track = next.track;
    ({ planVersion, trackVersion } = next);
    state = { ...next, ...plan, track };
    failures = 0;
    $('notice').hidden = true;
    storage.set('code', code);
    // In the address too, so that a Home Screen icon opens without asking again
    if (new URLSearchParams(location.search).get('code') !== code) history.replaceState(null, '', `?code=${encodeURIComponent(code)}`);

    const id = state.mission ? state.mission.id : '';
    if (fittedMission !== id && (state.route.length || state.aircraft)) {
      fittedMission = id;
      fitRoute();
      if (!state.route.length) {
        view.zoom = 8;
        setFollow(true);
      }
    }
    const boxMoved = !previous || previous.live !== state.live ||
      JSON.stringify(previous.aircraft) !== JSON.stringify(state.aircraft);
    if (boxMoved && radarShown()) wxImage.valid = false; // the forecast leaves out the live radar's area
    followAircraft();
    updatePanel();
    openNotes(id);
    if (page === 'plan' || page === 'check') loadKneeboard();
    if (page === 'side') loadSide();
    loadRadar();
    loadForecast();
    loadField();
    redraw();
  } catch (e) {
    if (e.denied) {
      state = null;
      planVersion = trackVersion = '';
      return askForCode(e.denied);
    }
    if (++failures >= 3) {
      $('notice').textContent = 'No answer from the PC. Check that Apron Dispatch is open and its web view is on.';
      $('notice').hidden = false;
      $('link').textContent = 'Connection lost';
      $('link').className = 'badge lost';
    }
  }
  if (!document.hidden) pollTimer = setTimeout(poll, 1000);
}

document.addEventListener('visibilitychange', () => { if (!document.hidden && $('code-form').hidden) poll(); });
setInterval(() => {
  $('clock').textContent = `${new Date().toISOString().slice(11, 19)}Z`;
}, 1000);
new ResizeObserver(resize).observe($('map'));
resize();
poll();
