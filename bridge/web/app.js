'use strict';

const host = window.chrome && window.chrome.webview;
const $ = (id) => document.getElementById(id);

const S = {
  info: null,
  me: null,
  role: '',
  muted: new Set(),
  faction: null,
  lobby: null,
  room: null,
  mySlot: 0,
  openRooms: new Set(),
  pings: {},
  myRtt: -1,
  authMode: 'login',
  signingOut: false,
  tab: 'global',
  chat: { global: newChannel('Global'), room: null },
  dmOrder: [],
  sound: true,
  shortTouched: false,
  hostSave: '',
  dlRate: {},
  launch: null,
  launchLine: '',
  launchSeen: false,
  wasOnline: false,
  retries: 0,
  retryTimer: 0,
  update: null,
  net: null,
  page: 'hub',
  logos: null,
  pickLogo: 0,
  pickSex: '',
  account: null,
  mod: '',
  uisafe: false,
  dlcs: null,
  owned: [],
  hostDlcs: null,
  dlcWait: null,
  logFilter: 'all',
};

const STARTS = [['argon', 'Argon Prime', 'Argon Federation'], ['antigone', 'Antigone Memorial', 'Antigone Republic'],
  ['teladi', 'Grand Exchange I', 'Teladi Company'], ['ministry', 'Ianamus Zura IV', 'Ministry of Finance'],
  ['paranid', 'Trinity Sanctum III', 'Godrealm of the Paranid'], ['holyorder', 'Holy Vision', 'Holy Order of the Pontifex'],
  ['split', 'Zyarth’s Dominion I', 'Zyarth Patriarchy'], ['freesplit', 'Heart of Acrimony II', 'Free Families'],
  ['terran', 'Mars', 'Terran Protectorate']];
function lookOf(v) { return v && v.startsWith('character_player_') ? 'character_npc_player_' + v.slice('character_player_'.length) : v; }
function lookGroup(label) {
  if (label.startsWith('Player look:')) return 'Player looks';
  if (label.startsWith('Character:')) return 'Named and story characters';
  return label.split(',')[0].replace(/ (man|woman)$/, '');
}

function renderModels(keep) {
  keep = lookOf(keep);
  const sx = S.pickSex === 'male' ? 'm' : S.pickSex === 'female' ? 'f' : '';
  const list = LOOKS.filter((m) => !sx || !m[1] || m[1] === sx);
  const groups = new Map();
  for (const m of list) {
    const g = lookGroup(m[2]);
    if (!groups.has(g)) groups.set(g, el('optgroup', { label: g }));
    groups.get(g).append(el('option', { value: m[0], text: (m[3] ? `${m[2]} (${m[3]})` : m[2]).replace(/^(Player look|Character): /, '') }));
  }
  const sel = $('f-model');
  sel.replaceChildren(el('option', { value: '', text: 'The universe’s own' }), ...groups.values());
  sel.value = list.some((m) => m[0] === keep) ? keep : '';
}
function logoUrl(n) { return n > 0 ? `logos/${n}.png` : ''; }

function newChannel(title) { return { title, items: [], unread: 0, mention: false }; }

function el(tag, props, ...kids) {
  const e = document.createElement(tag);
  if (props) for (const [k, v] of Object.entries(props)) {
    if (v === undefined || v === null || v === false) continue;
    if (k === 'class') e.className = v;
    else if (k === 'text') e.textContent = v;
    else if (k === 'style') e.style.cssText = v;
    else if (k.startsWith('on')) e.addEventListener(k.slice(2), v);
    else e.setAttribute(k, v === true ? '' : v);
  }
  for (const k of kids.flat()) if (k !== null && k !== undefined && k !== false) e.append(k.nodeType ? k : document.createTextNode(String(k)));
  return e;
}

function fancy(sel) {
  if (sel.fancy) return sel.fancy;
  const btn = el('button', { type: 'button', class: 'fs-btn', 'aria-haspopup': 'listbox', 'aria-label': sel.getAttribute('aria-label') || '' });
  const list = el('div', { class: 'fs-list', role: 'listbox', hidden: true });
  const box = el('div', { class: 'fs ' + (sel.dataset.fs || '') }, btn, list);
  sel.classList.add('fs-native');
  sel.after(box);
  const close = () => { list.hidden = true; box.classList.remove('open'); };
  const pick = (v) => { if (sel.value !== String(v)) { sel.value = v; sel.dispatchEvent(new Event('change')); } fancy.refresh(sel); close(); btn.focus(); };
  btn.addEventListener('click', () => {
    if (sel.disabled) return;
    const open = list.hidden;
    list.hidden = !open; box.classList.toggle('open', open);
    if (open) { const cur = list.querySelector('.fs-row.on'); if (cur) cur.scrollIntoView({ block: 'nearest' }); }
  });
  btn.addEventListener('keydown', (e) => {
    const opts = [...sel.options], i = opts.findIndex((o) => o.value === sel.value);
    if (e.key === 'ArrowDown' && i < opts.length - 1) { e.preventDefault(); pick(opts[i + 1].value); }
    else if (e.key === 'ArrowUp' && i > 0) { e.preventDefault(); pick(opts[i - 1].value); }
    else if (e.key === 'Escape') close();
  });
  document.addEventListener('click', (e) => { if (!box.contains(e.target)) close(); });
  sel.fancy = { box, btn, list, pick };
  fancy.refresh(sel);
  return sel.fancy;
}
fancy.refresh = (sel) => {
  const f = fancy(sel), opts = [...sel.options];
  const cur = opts.find((o) => o.value === sel.value);
  f.btn.textContent = cur ? (cur.short || cur.textContent) : '';
  f.btn.className = 'fs-btn' + (cur && cur.rowClass ? ' ' + cur.rowClass : '');
  f.btn.disabled = sel.disabled;
  f.list.replaceChildren(...opts.map((o) => el('div', {
    class: 'fs-row' + (o.rowClass ? ' ' + o.rowClass : '') + (o.value === sel.value ? ' on' : ''),
    role: 'option', 'aria-selected': o.value === sel.value ? 'true' : 'false',
    onclick: () => f.pick(o.value),
  }, ...(o.cols || [o.textContent]).map((c) => Array.isArray(c) ? el('span', { class: 'fs-cell ' + c[1], text: c[0] }) : el('span', { class: 'fs-cell', text: c })))));
};

function cmd(name, extra) { if (host) host.postMessage(Object.assign({ cmd: name }, extra || {})); }
function send(msg) { cmd('send', { msg }); }
function maxSlots() { return (S.info && S.info.maxSlots) || 3; }

const SLOT_COLORS = ['--s1', '--s2', '--s3', '--s4', '--s5', '--s6', '--s7', '--s8'];
function slotColor(slot) { return `var(${SLOT_COLORS[(Math.max(1, slot) - 1) % 8]})`; }
function nameColor(name) {
  let h = 0;
  for (const c of (name || '').toLowerCase()) h = (h * 31 + c.charCodeAt(0)) | 0;
  return `var(${SLOT_COLORS[Math.abs(h) % 8]})`;
}
function initials(name) {
  const parts = (name || '?').split(/[\s\-_]+/).filter(Boolean);
  const s = parts.length > 1 ? parts[0][0] + parts[1][0] : (parts[0] || '?').slice(0, 2);
  return s.toUpperCase();
}
function avatar(name, color, small) {
  return el('span', { class: 'avatar' + (small ? ' sm' : ''), style: `--c:${color}`, text: initials(name) });
}
function saveName(id) {
  let m = /^autosave_0*(\d+)$/.exec(id);
  if (m) return 'Autosave ' + m[1];
  if (id === 'quicksave') return 'Quicksave';
  m = /^save_0*(\d+)$/.exec(id);
  return m ? 'Save ' + m[1] : id;
}
function fmtTime(iso) {
  const d = iso ? new Date(iso) : new Date();
  return d.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' });
}
function dayKey(iso) { const d = iso ? new Date(iso) : new Date(); return d.toDateString(); }
function dayLabel(iso) {
  const d = new Date(iso), today = new Date();
  if (d.toDateString() === today.toDateString()) return 'Today';
  const y = new Date(today); y.setDate(today.getDate() - 1);
  if (d.toDateString() === y.toDateString()) return 'Yesterday';
  return d.toLocaleDateString([], { weekday: 'long', day: 'numeric', month: 'short' });
}

function cleanFaction(s, max) {
  s = (s || '').replace(/[{}'\\]/g, '').replace(/[\u0000-\u001f\u007f]/g, ' ').trim();
  return s.length > max ? s.slice(0, max).trim() : s;
}
function deriveShort(name) {
  const words = cleanFaction(name, 40).split(/[ \-_]+/).filter(Boolean);
  const alnum = /[\p{L}\p{N}]/u;
  let r = '';
  if (words.length === 1) { for (const c of words[0]) if (alnum.test(c) && r.length < 3) r += c; }
  else for (const w of words) if (alnum.test(w[0]) && r.length < 5) r += w[0];
  return r.toUpperCase();
}

function setStatus(text, kind) {
  const s = $('status');
  s.textContent = text;
  s.className = kind || '';
}

function toast(title, text, kind, ms) {
  const t = el('div', { class: 'toast ' + (kind || '') }, el('div', null, el('b', { text: title }), text ? el('span', { text }) : null));
  $('toasts').append(t);
  const close = () => { t.classList.add('out'); setTimeout(() => t.remove(), 260); };
  t.addEventListener('click', close);
  setTimeout(close, ms || 5000);
}

function ask(title, text, okLabel, withInput, alone) {
  const dlg = $('dlg');
  $('dlg-title').textContent = title;
  $('dlg-text').textContent = text;
  $('dlg-cancel').hidden = !!alone;
  $('dlg-ok').textContent = okLabel;
  $('dlg-ok').className = 'btn ' + (okLabel === 'End session' || okLabel === 'Clear slot' ? 'danger' : 'primary');
  const input = $('dlg-input');
  input.hidden = !withInput;
  input.value = '';
  input.onkeydown = (e) => { if (e.key === 'Enter') { e.preventDefault(); dlg.close('ok'); } };
  return new Promise((resolve) => {
    dlg.onclose = () => resolve(dlg.returnValue === 'ok' ? (withInput ? input.value : true) : null);
    dlg.returnValue = '';
    dlg.showModal();
    if (withInput) input.focus();
  });
}

function closeLostAsk(answered) {
  if (S.lostTimer) { clearInterval(S.lostTimer); S.lostTimer = 0; }
  const open = S.lostOpen;
  S.lostOpen = false;
  if (open && !answered) { const d = $('dlg'); if (d.open) d.close(''); }
}
let audio;
function ping() {
  if (!S.sound) return;
  try {
    audio = audio || new AudioContext();
    const o = audio.createOscillator(), g = audio.createGain(), now = audio.currentTime;
    o.type = 'sine';
    o.frequency.setValueAtTime(880, now);
    o.frequency.exponentialRampToValueAtTime(1320, now + 0.09);
    g.gain.setValueAtTime(0.0001, now);
    g.gain.exponentialRampToValueAtTime(0.12, now + 0.02);
    g.gain.exponentialRampToValueAtTime(0.0001, now + 0.35);
    o.connect(g).connect(audio.destination);
    o.start(now); o.stop(now + 0.4);
  } catch (e) {  }
}

function store(key, value) { try { localStorage.setItem(key, value); } catch (e) { } }
function load(key) { try { return localStorage.getItem(key); } catch (e) { return null; } }

function show(view) {
  $('view-signin').hidden = view !== 'signin';
  $('view-work').hidden = view === 'signin';
  $('me').hidden = view === 'signin';
  $('nav').hidden = view === 'signin';
  const inRoom = view === 'session';
  document.querySelector('[data-page="lobby"]').hidden = !inRoom;
  renderLobby();
  if (view === 'signin') return;
  if (inRoom) setPage('lobby');
  else if (S.page === 'lobby') setPage('servers');
  else setPage(S.page);
}


function showBusy(title, text, progress) {
  $('busy-title').textContent = title;
  $('busy-text').textContent = text || '';
  const bar = $('busy-bar');
  bar.hidden = progress == null;
  if (progress != null) bar.firstElementChild.style.width = Math.max(0, Math.min(100, progress)) + '%';
  $('busy').hidden = false;
  document.body.classList.add('busy-on');
}
function hideBusy() {
  $('busy').hidden = true;
  document.body.classList.remove('busy-on');
}
function setPage(page) {
  S.page = page;
  if (page === 'admin' && !S.role) page = 'hub';
  for (const p of ['hub', 'servers', 'lobby', 'faction', 'account', 'admin']) $('page-' + p).hidden = p !== page;
  document.querySelectorAll('.nav-tab').forEach((b) => {
    b.classList.toggle('active', b.dataset.page === page);
    b.setAttribute('aria-selected', b.dataset.page === page ? 'true' : 'false');
  });
  $('view-work').classList.toggle('wide', page === 'hub' || page === 'admin');
  if (typeof adminShown === 'function') adminShown(page === 'admin');
  $('view-work').classList.toggle('lobby', page === 'lobby');
  renderInfo();
  if (page === 'hub') renderHub();
  if (page === 'faction' && !S.logos) cmd('logos');
  if (page === 'account') { send({ t: 'account_info' }); renderAccount(); }
  if (page !== 'hub' && page !== 'faction' && page !== 'account' && page !== 'admin') setTimeout(() => $('chat-input').focus(), 50);
}

function setAuthMode(mode) {
  S.authMode = mode;
  document.querySelectorAll('[data-auth]').forEach((b) => b.classList.toggle('active', b.dataset.auth === mode));
  document.querySelectorAll('.register-only').forEach((e) => { e.hidden = mode !== 'register'; });
  $('btn-auth').textContent = mode === 'login' ? 'Sign in' : 'Create account';
  $('auth-password').autocomplete = mode === 'login' ? 'current-password' : 'new-password';
  authStatus('');
}

function authStatus(text, kind) {
  const s = $('auth-status');
  s.textContent = text;
  s.className = 'status-line ' + (kind || '');
}

function setBusy(busy) {
  $('btn-auth').disabled = busy;
}

function connect(kind, name, password) {
  S.signingOut = false;
  clearTimeout(S.retryTimer);
  setBusy(true);
  cmd('connect', { kind, name: name || '', password: password || '', remember: $('auth-remember').checked });
}

function reconnect(reason) {
  const waits = [2, 5, 10, 20, 30];
  if (S.retries >= waits.length) {
    S.retries = 0;
    authStatus(reason + ' Sign in again when you’re back online.', 'bad');
    setStatus('Offline', 'bad');
    return;
  }
  const wait = waits[S.retries++];
  authStatus(`${reason} Reconnecting in ${wait} s...`, 'warn');
  setStatus('Reconnecting...', 'warn');
  S.retryTimer = setTimeout(() => connect('resume'), wait * 1000);
}

const EYE = '<svg viewBox="0 0 24 24"><path fill="none" stroke="currentColor" stroke-width="1.8" d="M2 12s3.6-7 10-7 10 7 10 7-3.6 7-10 7S2 12 2 12z"/><circle cx="12" cy="12" r="3" fill="currentColor"/></svg>';

function submitAuth(e) {
  e.preventDefault();
  const name = $('auth-name').value.trim(), pw = $('auth-password').value;
  if (!name) return authStatus('Enter an account name.', 'bad');
  if (!pw) return authStatus('Enter a password.', 'bad');
  if (S.authMode === 'register') {
    if (!/^[A-Za-z0-9_-]{3,20}$/.test(name)) return authStatus('Account names are 3 to 20 letters, digits, - or _.', 'bad');
    if (pw.length < 8) return authStatus('Passwords need at least 8 characters.', 'bad');
    if (pw !== $('auth-password2').value) return authStatus("The two passwords don't match.", 'bad');
  }
  connect(S.authMode, name, pw);
}

const LOCK = '<svg class="lock" viewBox="0 0 16 16"><path fill="currentColor" d="M4 7V5a4 4 0 0 1 8 0v2h1v8H3V7zm2 0h4V5a2 2 0 0 0-4 0z"/></svg>';
const CHEVRON = '<svg viewBox="0 0 16 16" aria-hidden="true"><path fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" d="M4 6l4 4 4-4"/></svg>';

function pingBadge(ms) {
  const q = ms < 80 ? 4 : ms < 140 ? 3 : ms <= 210 ? 2 : 1;
  const tone = ['', 'bad', 'poor', 'warn', 'good'][q];
  const bars = el('span', { class: 'bars' });
  for (let i = 1; i <= 4; i++) bars.append(el('i', { class: i <= q ? 'lit' : '', style: `height:${3 + i * 3}px` }));
  return el('span', { class: 'ping ' + tone, 'aria-label': `Ping about ${ms} ms`, title: 'Estimated: your round trip to the X4 Online server plus the host’s, updated once a minute' },
    bars, el('span', { class: 'val' }, el('b', { text: String(ms) }), el('small', { text: 'ms' })));
}

function closedRoom(r) { return !!(r.started && !r.hotjoin); }

const DLC_SHORT = { 'Split Vendetta': 'SV', 'Cradle of Humanity': 'CoH', 'Tides of Avarice': 'ToA', 'Kingdom End': 'KE', 'Timelines': 'TL', 'Hyperion Pack': 'HP' };
function dlcShort(name) {
  return DLC_SHORT[name] || name.split(/\s+/).filter(Boolean).map((w) => (/^(of|the|and)$/i.test(w) ? w[0].toLowerCase() : w[0].toUpperCase())).join('');
}
function dlcTags(list) {
  if (!list || !list.length) return null;
  const mine = S.dlcs ? new Set(S.dlcs.map((n) => n.toLowerCase())) : null;
  return el('div', { class: 'dlcs' }, list.map((n) => {
    const have = mine ? mine.has(n.toLowerCase()) : null;
    return el('span', { class: 'dlc' + (have === null ? '' : have ? ' have' : ' miss'), text: dlcShort(n),
      title: n + (have === null ? '' : have ? ' (on in your game)' : ' (not on in your game)') });
  }));
}

function playTime(minutes) {
  const h = Math.floor(minutes / 60), mm = minutes % 60;
  return h > 0 ? `${h} h ${mm} min` : `${mm} min`;
}

function refreshPings(all) {
  const rooms = (S.lobby && S.lobby.rooms) || [];
  for (const r of rooms) {
    if (!(r.hostPing >= 0) || !(S.myRtt >= 0)) continue;
    if (all || S.pings[r.id] === undefined) S.pings[r.id] = S.myRtt + r.hostPing;
  }
}
setInterval(() => { refreshPings(true); renderLobby(); }, 60000);

const shownKeys = {};
function freshKeys(list, keys) {
  const old = shownKeys[list] || new Set();
  const now = new Set(keys || []);
  shownKeys[list] = now;
  return (k) => { now.add(k); return old.has(k) ? '' : ' fresh'; };
}

function sortRooms(rooms, by) {
  const joinable = (r) => !closedRoom(r) && r.slotsUsed < r.maxSlots && !('app' in r && r.app !== S.info.app);
  const ping = (r) => (S.pings[r.id] !== undefined ? S.pings[r.id] : Infinity);
  const key = {
    open: (a, b) => b.online - a.online,
    ping: (a, b) => ping(a) - ping(b),
    players: (a, b) => b.online - a.online || b.slotsUsed - a.slotsUsed,
    free: (a, b) => (b.maxSlots - b.slotsUsed) - (a.maxSlots - a.slotsUsed),
    played: (a, b) => (b.minutes >= 0 ? b.minutes : -1) - (a.minutes >= 0 ? a.minutes : -1),
    dlcs: (a, b) => (b.dlc || []).length - (a.dlc || []).length,
    newest: (a, b) => b.id - a.id,
    name: () => 0,
    host: (a, b) => a.host.localeCompare(b.host, undefined, { sensitivity: 'base' }),
  }[by] || (() => 0);
  return rooms.slice().sort((a, b) => (joinable(b) - joinable(a)) || key(a, b) || a.name.localeCompare(b.name, undefined, { sensitivity: 'base' }));
}

function renderLobby() {
  refreshPings(false);
  const m = S.lobby;
  if (!m) return;
  const filter = $('session-filter').value.trim().toLowerCase();
  const rooms = sortRooms((m.rooms || []).filter((r) => !filter || (r.name + ' ' + r.host).toLowerCase().includes(filter)), $('session-sort').value);
  $('session-count').textContent = (m.rooms || []).length;
  const list = $('session-list');
  list.replaceChildren();
  const fresh = freshKeys('sessions', rooms.map((r) => r.id));
  if (!rooms.length) {
    list.append(el('div', { class: 'empty' }, el('b', { text: filter ? 'No session matches.' : 'No one is hosting right now.' }),
      filter ? '' : 'Host your own universe below, or wait for one.'));
  }
  for (const r of rooms) {
    const full = r.slotsUsed >= r.maxSlots;
    const other = 'app' in r && r.app !== S.info.app;
    const state = other ? [r.app ? 'Version ' + r.app : 'Older version', 'bad'] : full ? ['Full', 'bad'] : r.started && !r.hotjoin ? ['In game, closed', 'bad']
      : r.started ? ['In game', 'warn'] : r.locked ? ['Password', ''] : ['Open', 'good'];
    const meter = el('div', { class: 'meter', title: `${r.online} online, ${r.slotsUsed} of ${r.maxSlots} slots taken` });
    for (let i = 0; i < r.maxSlots; i++) meter.append(el('i', { class: i < r.online ? 'on' : i < r.slotsUsed ? 'used' : '' }));
    const title = el('div', { class: 'title', text: r.name });
    if (r.locked) title.insertAdjacentHTML('beforeend', LOCK);
    const closed = closedRoom(r);
    const mins = r.minutes + (r.live && S.lobbyAt ? Math.floor((Date.now() - S.lobbyAt) / 60000) : 0);
    const played = r.minutes >= 0 ? `  ·  ${playTime(mins)} played` : '';
    const ping = !closed && !full && !other ? S.pings[r.id] : undefined;
    const desc = (r.desc || '').trim();
    const canJoin = !closed && !full && !other && !S.room && !S.uisafe && !(S.update && S.update.state === 'available');
    const item = el('div', {
      class: 'item server' + fresh(r.id) + (closed ? ' closed' : '') + (desc ? ' clickable' : '') + (desc && S.openRooms.has(r.id) ? ' open' : ''),
      style: `--c:${nameColor(r.host)}`,
      title: closed ? 'This session is running and doesn’t take players while it runs.' : '',
      onclick: () => {
        if (!desc) return;
        const open = !S.openRooms.has(r.id);
        if (open) S.openRooms.add(r.id); else S.openRooms.delete(r.id);
        item.classList.toggle('open', open);
        chevron.setAttribute('aria-expanded', String(open));
      },
    });
    const chevron = el('button', { class: 'expander', type: 'button', disabled: !desc, 'aria-expanded': String(!!desc && S.openRooms.has(r.id)),
      'aria-label': desc ? 'Show the description' : 'No description', title: desc ? 'Description' : 'The host wrote no description' });
    chevron.innerHTML = CHEVRON;
    const join = el('button', { class: 'btn small primary join', type: 'button', text: 'Join', disabled: !canJoin,
      title: S.room ? 'Leave this session first' : S.uisafe ? 'Turn off X4’s Protected UI Mode first' : closed ? 'This session doesn’t take players while it runs' : full ? 'This session is full' : other ? 'This session uses another version of X4 Online' : 'Join this session',
      onclick: (e) => { e.stopPropagation(); joinRoom(r); } });
    const side = el('div', { class: 'side' }, el('div', { class: 'side-row' },
      el('span', { class: 'pill ' + state[1], text: state[0] }),
      ...(Number.isFinite(ping) ? [pingBadge(ping)] : []),
      chevron, join));
    const tags = dlcTags(r.dlc);
    if (tags) side.append(tags);
    item.append(el('div', { class: 'body' }, title, el('div', { class: 'sub', text: `${r.host}  ·  ${r.slotsUsed}/${r.maxSlots}${played}` }), meter),
      side,
      el('div', { class: 'more' }, el('div', { class: 'more-inner' }, el('p', { class: 'desc', text: desc }))));
    list.append(item);
  }
  $('btn-host').disabled = !!S.room;
  $('host-box').classList.toggle('disabled', !!S.room);
  $('host-toggle').disabled = !!S.room;
  $('host-toggle').title = S.room ? 'Leave this session first' : '';
  if (S.room && $('host-box').classList.contains('open')) setHostOpen(false);
  $('btn-host').title = S.room ? 'Leave this session first' : '';
  renderPlayers();
}

function staffRank(role) { return role === 'admin' ? 0 : role === 'moderator' ? 1 : 2; }
function staffClass(role) { return role === 'admin' ? ' staff-admin' : role === 'moderator' ? ' staff-mod' : ''; }
function staffStar(role) {
  return role ? el('span', { class: 'star', text: '★', title: role === 'admin' ? 'Admin' : 'Moderator', 'aria-label': role === 'admin' ? 'Admin' : 'Moderator' }) : null;
}
function lobbyRole(name) {
  const u = ((S.lobby && S.lobby.users) || []).find((x) => x.name === name);
  return (u && u.staff) || '';
}

function banNotice(m) {
  const b = m.ban || {};
  const what = b.kind === 'ip' ? 'Your address is banned from this server' : 'Your account is banned';
  let length = 'permanently';
  if (b.until) {
    const until = new Date(b.until), left = Math.max(1, Math.ceil((until - Date.now()) / 60000));
    const span = left < 60 ? `${left} minutes` : left < 1440 ? `${Math.floor(left / 60)} hours ${left % 60} minutes`
      : `${Math.floor(left / 1440)} days ${Math.floor(left % 1440 / 60)} hours`;
    length = `for ${span} more, until ${until.toLocaleString([], { weekday: 'short', day: 'numeric', month: 'short', hour: '2-digit', minute: '2-digit' })}`;
  }
  const text = b.kind ? `${what} ${length}.\n\nReason: ${b.reason || 'none given'}` : (m.reason || 'You are banned.');
  ask(b.kind === 'ip' ? 'Address banned' : 'You are banned', text, 'OK', false, true);
}

let noticeChain = Promise.resolve();
function noticeBox(title, text) {
  noticeChain = noticeChain.then(() => ask(title, text, 'OK', false, true));
}

function renderAuthNotices(items, closedText) {
  const box = $('auth-notices');
  box.replaceChildren();
  if (closedText) box.append(el('div', { class: 'auth-notice closed' }, el('b', { text: 'Sign-ins are closed' }), el('span', { text: closedText }),
    el('span', { text: 'You can still create your account now, and sign in with it once sign-ins open.' })));
  for (const n of items || []) box.append(el('div', { class: 'auth-notice' }, el('b', { text: n.title }), el('span', { text: n.text })));
  box.hidden = !box.children.length;
}

function seenNotices() {
  try { return new Set(JSON.parse(localStorage.getItem('x4o.notices.seen') || '[]')); } catch (e) { return new Set(); }
}
function markNoticeSeen(id) {
  const seen = seenNotices();
  seen.add(id);
  try { localStorage.setItem('x4o.notices.seen', JSON.stringify([...seen].slice(-100))); } catch (e) {  }
}

function mutedKey() { return 'x4o.muted.' + (S.me ? S.me.name.toLowerCase() : ''); }
function loadMuted() {
  try { return new Set(JSON.parse(localStorage.getItem(mutedKey()) || '[]')); } catch (e) { return new Set(); }
}
function saveMuted() {
  try { localStorage.setItem(mutedKey(), JSON.stringify([...S.muted])); } catch (e) {  }
}
function isMuted(name) { return !!name && S.muted.has(name.toLowerCase()); }
function setMuted(name, on) {
  if (on) S.muted.add(name.toLowerCase()); else S.muted.delete(name.toLowerCase());
  saveMuted();
  renderChat();
  renderPlayers();
  toast(on ? `${name} muted` : `${name} unmuted`, on ? 'You won’t see their messages. Right-click them to unmute.' : 'You see their messages again.', '', 4000);
}

function playerMenu(e, name) {
  e.preventDefault();
  const items = [
    { label: 'Message', icon: '✉', run: () => openDm(name, true) },
    isMuted(name) ? { label: 'Unmute', icon: '🔊', run: () => setMuted(name, false) } : { label: 'Mute', icon: '🔇', run: () => setMuted(name, true) },
  ];
  if (typeof adminMenuItems === 'function') items.push(...adminMenuItems(name, lobbyRole(name)));
  openMenu(e.clientX, e.clientY, name, items);
}

function openMenu(x, y, title, items) {
  closeMenu();
  const menu = el('div', { id: 'ctx-menu', class: 'ctx-menu', role: 'menu' },
    el('div', { class: 'ctx-title', text: title }),
    ...items.map((it) => it.sep ? el('div', { class: 'ctx-sep' }) : el('button', { type: 'button', class: 'ctx-item' + (it.danger ? ' danger' : ''), role: 'menuitem',
      onclick: () => { closeMenu(); it.run(); } }, el('span', { class: 'ctx-icon', text: it.icon || '' }), el('span', { text: it.label }))));
  document.body.append(menu);
  const r = menu.getBoundingClientRect();
  menu.style.left = Math.min(x, innerWidth - r.width - 8) + 'px';
  menu.style.top = Math.min(y, innerHeight - r.height - 8) + 'px';
  setTimeout(() => {
    document.addEventListener('mousedown', closeMenuOutside, true);
    document.addEventListener('keydown', closeMenuKey, true);
  }, 0);
  menu.querySelector('.ctx-item').focus();
}
function closeMenu() {
  const m = $('ctx-menu');
  if (m) m.remove();
  document.removeEventListener('mousedown', closeMenuOutside, true);
  document.removeEventListener('keydown', closeMenuKey, true);
}
function closeMenuOutside(e) { if (!e.target.closest('#ctx-menu')) closeMenu(); }
function closeMenuKey(e) { if (e.key === 'Escape') closeMenu(); }
window.addEventListener('blur', closeMenu);

function renderPlayers() {
  const pl = $('pilot-list');
  if (!S.me) return;
  let rows;
  if (S.tab === 'room' && S.room) {
    const slots = (S.room.slots || []).slice().sort((a, b) => (b.online - a.online) || (a.slot - b.slot));
    $('players-title').textContent = 'In this session';
    $('pilot-count').textContent = slots.filter((s) => s.online).length;
    rows = slots.map((s) => ({ key: 's' + s.slot, name: s.name, mine: s.slot === S.mySlot, color: slotColor(s.slot), dim: !s.online,
      staff: lobbyRole(s.name), muted: isMuted(s.name),
      sub: `${(s.faction && s.faction.short) || ''} · slot ${s.slot}`, pill: s.host ? ['Host', 'accent'] : !s.online ? ['Offline', ''] : null }));
  } else {
    const users = ((S.lobby && S.lobby.users) || []).slice().sort((a, b) => staffRank(a.staff) - staffRank(b.staff)
      || (b.name === S.me.name) - (a.name === S.me.name) || a.name.localeCompare(b.name));
    $('players-title').textContent = 'Online';
    $('pilot-count').textContent = users.length;
    rows = users.map((u) => ({ key: 'u' + u.name, name: u.name, mine: u.name === S.me.name, color: nameColor(u.name), dim: false,
      staff: u.staff || '', muted: isMuted(u.name),
      sub: `${u.faction} [${u.short}]`, pill: u.room ? ['In session', 'accent'] : null }));
  }
  const key = JSON.stringify(rows);
  if (pl.dataset.key === key) return;
  pl.dataset.key = key;
  const fresh = freshKeys('players', rows.map((r) => r.key));
  pl.replaceChildren(...rows.map((r) => el('div', { class: 'item' + fresh(r.key) + (r.mine ? ' mine' : '') + (r.dim ? ' dim' : '') + staffClass(r.staff) + (r.muted ? ' muted' : ''),
    style: `--c:${r.color}`,
    title: r.mine ? r.sub : `${r.sub}${r.muted ? '\nMuted by you' : ''}\nRight-click for Message, Mute and more`,
    oncontextmenu: r.mine ? null : (e) => playerMenu(e, r.name) },
    el('div', { class: 'body' }, el('div', { class: 'title' }, staffStar(r.staff), el('span', { class: 'nm', text: r.name + (r.mine ? ' (you)' : '') }),
      r.muted ? el('span', { class: 'mute-mark', text: '🔇', title: 'Muted by you' }) : null), el('div', { class: 'sub', text: r.sub })),
    r.pill ? el('span', { class: 'pill ' + r.pill[1], text: r.pill[0] }) : null)));
}

async function askUiSafe() {
  const ok = await ask('Protected UI Mode is on',
    'X4’s Protected UI Mode stops the X4 Online mod from connecting to X4, so you can’t host or join sessions while it’s on. ' +
    'Turn it off now? X4 Online changes only this setting, in your X4 profile, and X4 must be closed.', 'Turn it off');
  if (ok) cmd('uisafe_off');
}
$('uisafe-off').onclick = () => askUiSafe();

function renderLock() {
  const key = JSON.stringify(S.mods || []);
  const upd = !!(S.me && S.update && S.update.state === 'available');
  const nogame = !upd && !!S.game && !S.game.found;
  const safe = !upd && !nogame && S.uisafe;
  const mods = !upd && !nogame && !S.uisafe && (S.mods || []).length > 0 && S.modsDismissed !== key;
  $('update-note').hidden = !upd;
  $('nogame-note').hidden = !nogame;
  $('uisafe-note').hidden = !safe;
  $('mods-note').hidden = !mods;
  $('mods-list').textContent = (S.mods || []).join(', ');
  $('session-list').parentElement.classList.toggle('locked', upd || nogame || safe || mods);
}
document.querySelectorAll('.choose-game').forEach((b) => { b.onclick = () => cmd('locate_game'); });
$('mods-ok').onclick = () => { S.modsDismissed = JSON.stringify(S.mods || []); renderLock(); };
$('update-note-btn').onclick = () => cmd('update');

function checkUpdate() {
  return new Promise((resolve) => {
    S.updateWait = resolve;
    cmd('update_check');
    setTimeout(() => { if (S.updateWait === resolve) { S.updateWait = null; resolve(false); } }, 10000);
  });
}

function checkUiSafe() {
  return new Promise((resolve) => {
    S.uisafeWait = resolve;
    cmd('uisafe');
    setTimeout(() => { if (S.uisafeWait === resolve) { S.uisafeWait = null; resolve(S.uisafe); } }, 3000);
  });
}

function setDlcs(list) {
  return new Promise((resolve) => { S.dlcWait = resolve; cmd('dlc_set', { on: list }); });
}
function dlcsBeyond(r) {
  if (!S.dlcs || !r) return [];
  const theirs = new Set((r.dlc || []).map((n) => n.toLowerCase()));
  return S.dlcs.filter((n) => !theirs.has(n.toLowerCase()));
}
async function joinRoom(r) {
  if (!r || closedRoom(r)) return;
  if (await checkUpdate()) return;
  if (await checkUiSafe()) { askUiSafe(); return; }
  const extra = dlcsBeyond(r);
  if (extra.length) {
    const ok = await ask('Match this session’s DLCs?',
      'This session runs without ' + extra.join(', ') + ', which ' + (extra.length > 1 ? 'are' : 'is') + ' on in your game. ' +
      'To join, your active DLCs must match the session’s. X4 Online can turn ' + (extra.length > 1 ? 'them' : 'it') + ' off for you now ' +
      '(only this setting, in your X4 profile; you can turn DLCs on again in the Host form or in X4’s Extensions menu). X4 must be closed.',
      'Match and join');
    if (!ok) return;
    const owned = new Set(S.owned.map((n) => n.toLowerCase()));
    if (!(await setDlcs((r.dlc || []).filter((n) => owned.has(n.toLowerCase()))))) return;
  }
  let pw = '';
  if (r.locked) {
    pw = await ask('Join ' + r.name, 'This session needs a password.', 'Join', true);
    if (pw === null) return;
  }
  send({ t: 'room_join', id: r.id, password: pw });
}

function renderRoom() {
  const m = S.room;
  if (!m) return;
  const slots = m.slots || [];
  const me = slots.find((s) => s.slot === S.mySlot);
  const isHost = S.mySlot === 1;
  const online = slots.filter((s) => s.online);
  const waiting = online.filter((s) => !s.host && !s.ready);
  $('room-name').textContent = m.name;
  $('room-sub').textContent = `Slot ${S.mySlot}${isHost ? ' (host)' : ''}  ·  ${online.length} online  ·  ${slots.length} of ${m.maxSlots} slots taken${m.locked ? '  ·  password' : ''}${m.hotjoin ? '' : '\nNo joining once the session runs'}`;
  const st = $('room-state');
  st.textContent = m.started ? 'In game' : 'Lobby';
  st.className = 'pill ' + (m.started ? 'warn' : 'accent');

  const list = $('slot-list');
  const slotKey = JSON.stringify([slots, m.maxSlots, S.mySlot]);
  if (list.dataset.key !== slotKey) {
    list.dataset.key = slotKey;
    const fresh = freshKeys('slots');
    list.replaceChildren();
    let free = Math.max(0, m.maxSlots - slots.length);
    for (let n = 1; n <= maxSlots(); n++) {
      const s = slots.find((x) => x.slot === n);
      if (!s) {
        if (free <= 0) continue;
        free--;
        list.append(el('div', { class: 'item free' + fresh('f' + n), style: `--c:${slotColor(n)}` },
          el('span', { class: 'slotno' }, el('span', { text: n })),
          el('div', { class: 'body' }, el('div', { class: 'title muted', text: 'Free slot' }))));
        continue;
      }
      const f = s.faction || {};
      const desc = f.desc ? '  ·  ' + f.desc : '';
      const kick = isHost && !s.host && !s.removed && s.online
        ? el('button', { class: 'kick', text: '×', title: `Remove ${s.name} from the session`, onclick: () => kickSlot(s) }) : null;
      const clear = isHost && !s.host && !s.online
        ? el('button', { class: 'clear', text: 'Clear', title: `Delete ${f.name} from your universe and free slot ${n} for a new player`, onclick: () => clearSlot(s) }) : null;
      list.append(el('div', { class: 'item' + fresh('s' + n) + (s.online ? '' : ' dim') + (n === S.mySlot ? ' mine' : ''), style: `--c:${slotColor(n)}`, title: f.desc || '', 'data-slot': n },
        el('span', { class: 'slotno' }, el('span', { text: n })),
        el('div', { class: 'body' },
          el('div', { class: 'title', text: `${f.name} [${f.short}]` }),
          el('div', { class: 'sub', text: s.name + (n === S.mySlot ? ' (you)' : '') + desc })),
        el('span', { class: 'pill' }), clear, kick));
    }
  }
  for (const s of slots) {
    const item = list.querySelector(`[data-slot="${s.slot}"]`);
    if (!item) continue;
    const d = slotDownload(s.slot);
    const st = slotState(s.slot);
    const pill = s.host ? [st === 'playing' ? 'Host · playing' : 'Host', 'accent'] : s.removed ? ['Removed', 'bad'] : s.reserved ? ['Reserved', ''] : !s.online ? ['Offline', '']
      : d && d.failed ? ['Download failed', 'bad'] : d && !d.done ? [d.text, 'accent']
      : st === 'playing' ? ['Playing', 'good'] : m.started ? ['Joining', 'accent'] : s.ready ? ['Ready', 'good'] : ['Not ready', 'warn'];
    const p = item.querySelector('.pill');
    if (p.textContent !== pill[0]) p.textContent = pill[0];
    p.className = 'pill ' + pill[1];
    item.classList.toggle('dl', !!d && !s.host && (!d.done || d.failed));
    item.classList.toggle('failed', !!d && d.failed);
    item.style.setProperty('--dl', d ? d.frac.toFixed(3) : '0');
  }

  const mine = slotDownload(S.mySlot);
  const hasUniverse = !!(S.net && S.net.universe);
  const ready = $('btn-ready'), start = $('btn-start'), banner = $('room-banner');
  ready.hidden = isHost || m.started;
  start.hidden = !isHost || m.started;
  const leave = $('btn-leave');
  leave.className = m.started ? 'btn leave-play grow' : 'btn ghost';
  if (me) {
    ready.textContent = me.ready ? 'Not ready' : 'Ready';
    ready.className = 'btn grow ' + (me.ready ? '' : 'primary');
    ready.disabled = !me.ready && !hasUniverse && !m.started;
    ready.title = ready.disabled ? 'You can get ready once the host’s universe has downloaded.' : '';
  }
  start.disabled = m.started || waiting.length > 0;
  let text, kind = '';
  if (m.started && S.net && S.net.ingame) { text = 'In-game'; kind = 'good'; }
  else if (m.started && isHost) {
    text = S.launch ? S.launch.text : 'Starting X4...';
    kind = S.launch && !S.launch.ok ? 'bad' : 'good';
  }
  else if (m.started && mine && mine.prep) text = `The host is preparing their game for you (${mine.what}): ${Math.floor(mine.frac * 100)}%.`;
  else if (m.started && mine && !mine.done) text = `Downloading the host\u2019s game: ${mine.text}.`;
  else if (m.started && S.net && S.net.role === 'joiner') { text = S.net.text || 'Linked to the host.'; kind = 'good'; }
  else if (m.started) { text = 'The host is playing. The app joins you to their game as soon as the link to the host is up.'; kind = 'warn'; }
  else if (isHost) {
    const loading = online.filter((s) => { const d = !s.host && slotDownload(s.slot); return d && !d.done; });
    if (waiting.length) text = `Waiting for ${waiting.map((s) => s.name).join(', ')} to get ready.` + (loading.length ? ` ${loading.map((s) => s.name).join(', ')} still ${loading.length > 1 ? 'download' : 'downloads'} your universe.` : '');
    else { text = online.length > 1 ? 'Everyone is ready. You can start.' : 'You can start alone or wait for players.'; kind = 'good'; }
  }
  else if (mine && mine.failed) { text = 'The host\u2019s universe didn\u2019t arrive. ' + ((S.net && S.net.text) || ''); kind = 'bad'; }
  else if (!hasUniverse && !(me && me.ready)) text = mine ? `Downloading the host\u2019s universe: ${mine.text}. You can get ready once it\u2019s here.` : 'Waiting for the host\u2019s universe to start downloading...';
  else text = me && me.ready ? 'You\u2019re ready. Waiting for the host to start.' : 'The host\u2019s universe is here. Set your faction, then press Ready.';
  banner.textContent = text;
  banner.className = 'banner ' + kind;
  renderInfo();
  renderNet();
  renderPlayers();
}

function renderInfo() {
  const m = S.room, top = $('lobby-top');
  top.hidden = !m || S.page !== 'lobby';
  $('chat-col').classList.toggle('with-top', !top.hidden);
  if (!m) return;
  const slots = m.slots || [], u = m.universe;
  const host = m.hostName || ((slots.find((s) => s.host) || {}).name) || '';
  const session = [
    ['Name', m.name],
    ['Host', host],
    ['Players', `${slots.filter((s) => s.online).length} online  ·  ${slots.length} of ${m.maxSlots} taken`],
    ['Access', m.locked ? 'Password' : 'Open'],
    ['Joining in play', m.hotjoin ? 'Allowed' : 'Only players with a slot'],
    ['App', m.hostApp ? 'X4 Online ' + m.hostApp : ''],
  ];
  const universe = !u ? [['Save', 'Not shared by the host']] : [
    ['Save', u.title],
    ['Play time', u.minutes >= 60 ? `${Math.floor(u.minutes / 60)} h ${u.minutes % 60} min` : `${u.minutes || 0} min`],
    ['Saved', u.saved ? new Date(u.saved * 1000).toLocaleString(undefined, { dateStyle: 'medium', timeStyle: 'short' }) : ''],
    ['Download', u.kb ? `${(u.kb / 1024).toFixed(1)} MB` : ''],
    ['Game', u.version ? 'X4: Foundations ' + u.version : ''],
    ['DLCs', (u.dlc || []).length ? u.dlc.join(', ') : 'None'],
  ];
  const key = JSON.stringify([session, universe]);
  if (top.dataset.key === key) return;
  top.dataset.key = key;
  const facts = (title, rows) => [el('div', { class: 'sec', text: title }),
    ...rows.filter((r) => r[1]).flatMap(([k, v]) => [el('dt', { text: k }), el('dd', { text: v })])];
  $('info-session').replaceChildren(...facts('Server', session));
  $('info-universe').replaceChildren(...facts('Universe', universe));
}

function slotState(slot) {
  const p = ((S.net && S.net.peers) || []).find((x) => x.slot === slot);
  return (p && p.st) || '';
}

function slotDownload(slot) {
  const p = ((S.net && S.net.peers) || []).find((x) => x.slot === slot);
  if (p && typeof p.prep === 'number' && p.prep >= 0) {
    const frac = Math.min(1, p.prep);
    return { frac, done: false, failed: false, prep: true, what: p.prepWhat || '', text: `Preparing ${Math.floor(frac * 100)}%` };
  }
  if (!p || !p.dlSize) return null;
  const now = Date.now(), r = (S.dlRate[slot] = S.dlRate[slot] || { got0: p.dlGot, at0: now, got: p.dlGot, bps: 0 });
  if (p.dlGot < r.got) Object.assign(r, { got0: p.dlGot, at0: now, bps: 0 });
  r.got = p.dlGot;
  if (now - r.at0 >= 1000 && p.dlGot > r.got0) r.bps = (p.dlGot - r.got0) * 1000 / (now - r.at0);
  const frac = Math.min(1, p.dlGot / p.dlSize), done = !!p.dlDone, failed = done && !p.dlOk;
  let left = '';
  if (!done && r.bps > 0) {
    const s = Math.max(1, Math.round((p.dlSize - p.dlGot) / r.bps));
    left = s >= 60 ? ` · ${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')} left` : ` · ${s} s left`;
  }
  return { frac, done, failed, text: `${Math.floor(frac * 100)}%${left}` };
}

async function kickSlot(s) {
  const ok = await ask(`Remove ${s.name}?`, `${s.name} leaves the session and can’t join it again. If they are playing, they are disconnected. Their empire stays in your universe until you clear their slot.`, 'Remove', false);
  if (ok) send({ t: 'room_kick', slot: s.slot });
}

async function clearSlot(s) {
  const f = s.faction || {};
  const when = S.room && S.room.started ? 'Your game deletes it now and saves.' : 'Your game deletes it once it has loaded your universe, then saves.';
  const ok = await ask(`Clear slot ${s.slot}?`,
    `This permanently deletes ${f.name || 'this faction'} (${s.name}) from your universe: every ship, station and satellite, its money, licences, research and relations. ${when} This can’t be undone. If ${s.name} comes back, they start again from nothing.`,
    'Clear slot', false);
  if (ok) send({ t: 'room_clear', slot: s.slot });
}

function showSaveSlots(m) {
  const note = $('host-save-slots');
  if (m.save !== $('host-save').value) return;
  const slots = m.slots || [];
  note.textContent = slots.length
    ? `Players in this universe (their slots are kept for them): ${slots.map((s) => `${(s.faction && s.faction.name) || '?'} (${s.name}, slot ${s.slot})`).join(', ')}.`
    : '';
  note.hidden = !slots.length;
}

function renderReach() {
  const r = S.reach, panel = $('reach-panel');
  panel.hidden = !S.room || !r || r.ok;
  $('slot-list').parentElement.classList.toggle('locked', !panel.hidden);
  if (panel.hidden) return;
  $('reach-text').textContent = 'The server couldn’t reach your game port: ' + (r.why || 'no answer') + '.';
  $('reach-port').textContent = r.port || 47801;
}
$('reach-again').onclick = () => { send({ t: 'reach_check' }); $('reach-text').textContent = 'Checking again...'; };

function renderNet() {
  const n = S.net, m = S.room, link = $('link-state'), x4 = $('x4-state');
  const show = !!m && !!(m.started || (n && n.role !== 'none'));
  link.hidden = x4.hidden = !show;
  if (!show) return;
  const role = n ? n.role : 'none';
  link.textContent = role === 'host' ? 'Hosting' : role === 'joiner' ? 'Linked' : 'Connecting';
  link.className = 'pill ' + (role === 'none' ? 'warn' : 'good');
  link.title = 'Game link';
  x4.textContent = n && n.game ? 'X4 connected' : 'X4 disconnected';
  x4.className = 'pill ' + (n && n.game ? 'good' : 'warn');
}

function fillFaction(f) {
  f = Object.assign({ start: '', character: '', sex: '', logo: 0, ship: '', model: '' }, f);
  S.faction = f;
  $('f-name').value = f.name;
  $('f-short').value = f.short;
  $('f-desc').value = f.desc;
  $('f-start').value = f.start || 'argon';
  $('f-char').value = f.character;
  $('f-ship').value = f.ship;
  S.pickSex = f.sex;
  S.pickLogo = f.logo;
  renderModels(f.model);
  S.shortTouched = f.short !== deriveShort(f.name);
  $('btn-faction').disabled = true;
  $('btn-faction').className = 'btn wide';
  $('faction-badge').textContent = f.short;
  $('me-faction').textContent = f.name;
  const ml = $('me-logo');
  ml.hidden = !(f.logo > 0);
  ml.style.backgroundImage = f.logo > 0 ? `url(${logoUrl(f.logo)})` : '';
  renderLogos();
  factionPreview();
}

function factionPreview() {
  const n = $('f-desc').value.length;
  $('f-count').textContent = n ? `${n}/500` : '';
  document.querySelectorAll('.seg-btn').forEach((b) => { b.classList.toggle('on', b.dataset.sex === S.pickSex); b.setAttribute('aria-checked', b.dataset.sex === S.pickSex ? 'true' : 'false'); });
  document.querySelectorAll('.logo-btn').forEach((b) => { const on = Number(b.dataset.logo) === S.pickLogo; b.classList.toggle('on', on); b.setAttribute('aria-checked', on ? 'true' : 'false'); });
}

function renderLogos() {
  const box = $('f-logos'), note = $('f-logo-note');
  if (!S.logos) { box.replaceChildren(el('div', { class: 'hint', text: 'Loading the game’s logos...' })); return; }
  if (!S.logos.length) {
    box.replaceChildren();
    note.hidden = false;
    note.textContent = 'X4 wasn’t found on this PC, so its logos can’t be shown. Your pick is kept.';
  } else note.hidden = true;
  const pick = (n) => () => { S.pickLogo = n; factionDirty(); };
  box.replaceChildren(
    el('button', { type: 'button', class: 'logo-btn none', 'data-logo': 0, role: 'radio', title: 'The game’s default logo', onclick: pick(0), text: 'Default' }),
    ...S.logos.map((n) => el('button', { type: 'button', class: 'logo-btn', 'data-logo': n, role: 'radio', title: `Logo ${n}`, style: `background-image:url(${logoUrl(n)})`, onclick: pick(n) })));
  factionPreview();
}

function factionFields() {
  return {
    name: cleanFaction($('f-name').value, 40), short: cleanFaction($('f-short').value, 5), desc: cleanFaction($('f-desc').value, 500),
    start: $('f-start').value === 'argon' ? '' : $('f-start').value, character: cleanFaction($('f-char').value, 30), sex: S.pickSex, logo: S.pickLogo,
    ship: cleanFaction($('f-ship').value, 30), model: $('f-model').value,
  };
}

function factionDirty() {
  const f = S.faction || {}, n = factionFields();
  const dirty = $('f-name').value !== f.name || $('f-short').value !== f.short || $('f-desc').value !== f.desc
    || n.start !== (f.start || '') || $('f-char').value !== f.character || $('f-ship').value !== (f.ship || '') || n.sex !== f.sex || n.logo !== f.logo || n.model !== (f.model || '');
  $('btn-faction').disabled = !dirty;
  $('btn-faction').className = 'btn wide' + (dirty ? ' primary' : '');
  factionStatus(dirty ? 'Unsaved changes.' : '', dirty ? 'warn' : '');
  factionPreview();
}

function renderAccount() {
  if (!S.me) return;
  const a = S.account || {};
  $('acct-name').textContent = S.me.name;
  const av = $('acct-avatar');
  av.textContent = initials(S.me.name);
  av.style.setProperty('--c', nameColor(S.me.name));
  $('acct-created').textContent = a.created ? 'Member since ' + new Date(a.created).toLocaleDateString([], { day: 'numeric', month: 'long', year: 'numeric' }) : '';
  $('acct-remember').textContent = S.info && S.info.settings.remembered ? 'Yes, this PC keeps you signed in' : 'No, you sign in each time';
  $('acct-saved').textContent = 'savedSignIns' in a ? `${a.savedSignIns} PC${a.savedSignIns === 1 ? '' : 's'}` : '—';
  $('acct-server').textContent = S.serverName || 'X4 Online';
  $('acct-version').textContent = S.info ? S.info.app : '';
  $('acct-mod').textContent = S.mod || 'Installed with the app';
  $('acct-game').textContent = !S.game ? '…' : S.game.found ? S.game.path + (S.game.chosen ? '' : ' (found by the app)') : 'Not found on this PC';
  $('opt-sound').checked = S.sound;
}

function pwStatus(text, kind) { const s = $('pw-status'); s.textContent = text; s.className = 'status-line ' + (kind || ''); }

function renderHub() {
  $('hub-name').textContent = S.me ? S.me.name : '';
  const u = S.update && S.update.state === 'available' ? S.update : null;
  $('hub-update').hidden = !u;
  if (u) {
    $('hub-update-ver').textContent = u.version;
    $('hub-update-notes').textContent = (u.notes ? u.notes + '\n\n' : '') + `Download: ${u.mb} MB. Close X4 first: the app restarts with the new version and updates the mod.`;
  }
  renderRoadmap();
  document.querySelectorAll('#log-filter .chip').forEach((c) => c.classList.toggle('on', c.dataset.kind === S.logFilter));
  const list = $('log-list');
  const own = typeof X4O_CHANGELOG === 'undefined' ? [] : X4O_CHANGELOG;
  const verKey = (v) => String(v || '').split(/[.+-]/).map((p) => (/^\d+$/.test(p) ? p.padStart(6, '0') : p)).join('.');
  const have = new Set((S.changelog || []).map((r) => r.version));
  const merged = S.changelog ? S.changelog.concat(own.filter((r) => !have.has(r.version)))
    .sort((a, b) => (verKey(a.version) < verKey(b.version) ? 1 : verKey(a.version) > verKey(b.version) ? -1 : 0)) : own;
  const log = merged.filter((r) => /^\d{4}-\d{2}-\d{2}$/.test(r.date || ''));
  list.replaceChildren(...log.map((r) => {
    const items = r.changes.filter((c) => S.logFilter === 'all' || c.kind === S.logFilter);
    if (!items.length) return null;
    return el('article', { class: 'release' },
      el('header', null, el('span', { class: 'ver', text: r.version }), el('span', { class: 'rtitle', text: r.title }),
        el('span', { class: 'date', text: r.date })),
      el('ul', null, items.map((c) => el('li', null, el('span', { class: 'kind ' + c.kind, text: c.kind === 'app' ? 'App' : 'Mod' }), el('span', { text: c.text })))));
  }).filter(Boolean));
}

const ROAD_STATUS = { planned: 'Planned', building: 'In development', testing: 'In testing', released: 'Released' };
function renderRoadmap() {
  const list = (S.roadmap || (typeof X4O_ROADMAP === 'undefined' ? [] : X4O_ROADMAP));
  $('road-panel').hidden = list.length === 0;
  $('road-list').replaceChildren(...list.map((r) => {
    const open = !!(S.roadOpen && S.roadOpen[r.id]);
    const paras = String(r.body || '').split(/\n\s*\n/).map((p) => p.trim()).filter(Boolean);
    const more = paras.length ? el('button', { class: 'btn small ghost road-more', text: open ? 'Show less' : 'Read more' }) : null;
    if (more) more.addEventListener('click', () => { S.roadOpen = S.roadOpen || {}; S.roadOpen[r.id] = !open; renderRoadmap(); });
    return el('article', { class: 'road-item' },
      el('header', null, el('span', { class: 'road-status ' + (r.status || 'planned'), text: ROAD_STATUS[r.status] || 'Planned' }),
        el('h3', { text: r.title }), r.date ? el('span', { class: 'date', text: r.date }) : null),
      r.summary ? el('p', { class: 'road-summary', text: r.summary }) : null,
      open ? el('div', { class: 'road-body' }, paras.map((p) => el('p', { text: p }))) : null,
      more);
  }));
}

function factionStatus(text, kind) {
  const s = $('faction-status');
  s.textContent = text;
  s.className = 'status-line ' + (kind || '');
}

function stripBad(input) {
  const v = input.value, c = v.replace(/[{}'\\]/g, '');
  if (c !== v) {
    const pos = input.selectionStart - (v.length - c.length);
    input.value = c;
    input.setSelectionRange(pos, pos);
    factionStatus("Characters { } ' \\ can't be used: X4 reads them as text codes.", 'warn');
  }
}

function channel(id) { return S.chat[id]; }

function isMention(m) {
  if (!S.me || m.t !== 'chat' || m.from === S.me.name) return false;
  const re = new RegExp('(^|[^\\p{L}\\p{N}_-])@?' + S.me.name + '(?![\\p{L}\\p{N}_-])', 'iu');
  return re.test(m.text);
}

function dmId(name) { return 'dm:' + name.toLowerCase(); }
function openDm(name, select) {
  const id = dmId(name);
  if (!S.chat[id]) { S.chat[id] = Object.assign(newChannel(name), { dm: name }); S.dmOrder.push(id); }
  if (select) selectTab(id); else renderTabs();
  return id;
}
function closeDm(id) {
  delete S.chat[id];
  S.dmOrder = S.dmOrder.filter((x) => x !== id);
  if (S.tab === id) selectTab('global'); else renderTabs();
}

function renderTabs() {
  const tabs = $('chat-tabs');
  tabs.replaceChildren();
  for (const id of ['room', 'global', ...S.dmOrder]) {
    const ch = channel(id);
    if (!ch) continue;
    const b = el('button', { class: 'tab' + (S.tab === id ? ' active' : '') + (ch.dm ? ' dm' : ''), onclick: () => selectTab(id),
      oncontextmenu: ch.dm ? (e) => { e.preventDefault(); closeDm(id); } : null, title: ch.dm ? `Direct messages with ${ch.dm} (right-click to close)` : null },
      ch.dm ? el('span', { class: 'dm-at', text: '@' }) : null, ch.title);
    if (ch.unread) b.append(el('span', { class: 'badge' + (ch.mention || ch.dm ? ' mention' : ''), text: ch.unread > 99 ? '99+' : ch.unread }));
    if (ch.dm) b.append(el('span', { class: 'tab-x', role: 'button', 'aria-label': `Close the chat with ${ch.dm}`, text: '×',
      onclick: (e) => { e.stopPropagation(); closeDm(id); } }));
    tabs.append(b);
  }
}

function selectTab(id) {
  if (!channel(id)) id = 'global';
  S.tab = id;
  const ch = channel(id);
  ch.unread = 0; ch.mention = false;
  renderTabs();
  renderChat();
  renderPlayers();
  $('chat-input').placeholder = ch.dm ? `Message ${ch.dm}` : id === 'room' ? 'Message your session' : 'Message everyone online';
  if (!$('view-work').classList.contains('wide')) $('chat-input').focus();
}

function lineNode(m, prev) {
  if (m.t === 'system') return el('div', { class: 'sys' }, el('span', { text: m.text }), el('span', { class: 'time', text: fmtTime(m.time) }));
  const color = m.slot ? slotColor(m.slot) : nameColor(m.from);
  const cont = prev && prev.t === 'chat' && prev.from === m.from && new Date(m.time) - new Date(prev.time) < 5 * 60000;
  const mine = S.me && m.from === S.me.name;
  return el('div', { class: 'msg' + (cont ? ' cont' : '') + (isMention(m) ? ' mention' : '') + (mine ? ' mine' : '') + staffClass(m.staff), title: cont ? fmtTime(m.time) : null },
    avatar(m.from, color),
    el('div', { class: 'meta', oncontextmenu: mine ? null : (e) => playerMenu(e, m.from) },
      staffStar(m.staff),
      el('span', { class: 'who', style: m.staff ? null : `color:${color}`, text: m.from }),
      m.short ? el('span', { class: 'short', text: `[${m.short}]` }) : null,
      el('span', { class: 'time', text: fmtTime(m.time) })),
    el('div', { class: 'text', text: m.text }));
}

function renderChat() {
  const ch = channel(S.tab);
  const list = $('chat-list');
  list.replaceChildren();
  if (!ch.items.length) {
    list.append(el('div', { class: 'chat-empty', text: ch.dm ? `Only you and ${ch.dm} see this chat.` : S.tab === 'room' ? 'No messages in this session yet. Say hello.' : 'No messages yet.' }));
  }
  let prev = null;
  for (const m of ch.items) {
    if (m.t === 'chat' && isMuted(m.from)) continue;
    if (!prev || dayKey(prev.time) !== dayKey(m.time)) { list.append(el('div', { class: 'day', text: dayLabel(m.time) })); prev = null; }
    list.append(lineNode(m, prev));
    prev = m;
  }
  scrollChat(true);
}

function nearBottom() { const s = $('chat-scroll'); return s.scrollHeight - s.scrollTop - s.clientHeight < 60; }
function scrollChat(force) {
  const s = $('chat-scroll');
  if (force || nearBottom()) { s.scrollTop = s.scrollHeight; $('chat-jump').hidden = true; }
  else $('chat-jump').hidden = false;
}

function addLine(id, m) {
  const ch = channel(id);
  if (!ch) return;
  const prev = ch.items[ch.items.length - 1];
  ch.items.push(m);
  if (ch.items.length > 300) ch.items.shift();
  if (m.t === 'chat' && isMuted(m.from)) return;
  const mention = isMention(m);
  const fromOther = m.t === 'chat' && S.me && m.from !== S.me.name;
  if (id === S.tab) {
    const stick = nearBottom();
    const list = $('chat-list');
    const empty = list.querySelector('.chat-empty');
    if (empty) empty.remove();
    if (!prev || dayKey(prev.time) !== dayKey(m.time)) list.append(el('div', { class: 'day', text: dayLabel(m.time) }));
    list.append(lineNode(m, prev && dayKey(prev.time) === dayKey(m.time) ? prev : null));
    if (stick || (m.t === 'chat' && m.from === (S.me && S.me.name))) scrollChat(true); else $('chat-jump').hidden = false;
  } else if (m.t === 'chat') {
    ch.unread++;
    if (mention) ch.mention = true;
    renderTabs();
  }
  if (fromOther && (mention || !document.hasFocus())) {
    if (mention) ping();
    cmd('attention');
  }
}

function submitChat(e) {
  e.preventDefault();
  const input = $('chat-input');
  const text = input.value.trim();
  if (!text) return;
  const ch = channel(S.tab);
  if (ch && ch.dm) send({ t: 'chat', channel: 'dm', to: ch.dm, text });
  else send({ t: 'chat', channel: S.tab, text });
  input.value = '';
  chatCounter();
}

function chatCounter() {
  const n = $('chat-input').value.length, c = $('chat-count');
  c.hidden = n < 240;
  c.textContent = `${n}/300`;
  c.className = 'counter' + (n >= 290 ? ' warn' : '');
}

const SOUND_ON = '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M8 1.5a4 4 0 0 0-4 4v3L2.5 11v1h11v-1L12 8.5v-3a4 4 0 0 0-4-4zM6.5 13a1.5 1.5 0 0 0 3 0z"/></svg>';
const SOUND_OFF = '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M8 1.5a4 4 0 0 0-4 4v3L2.5 11v1h11v-1L12 8.5v-3a4 4 0 0 0-4-4zM6.5 13a1.5 1.5 0 0 0 3 0z" opacity=".4"/><path d="M2 2l12 12" stroke="currentColor" stroke-width="1.6"/></svg>';
function renderSound() {
  const b = $('btn-sound');
  b.innerHTML = S.sound ? SOUND_ON : SOUND_OFF;
  b.classList.toggle('on', S.sound);
  b.title = S.sound ? 'Sound on mentions: on' : 'Sound on mentions: off';
  $('opt-sound').checked = S.sound;
}

function canRelay() { return !!(S.me && S.role === 'admin'); }
function canFullLog() { return !!(S.me && (S.me.tester || ['tester', 'moderator', 'admin'].includes(S.role))); }
function showRelayOption() {
  $('host-relay-row').hidden = !canRelay();
  if (!canRelay()) $('host-relay').checked = false;
  $('host-gamelog-row').hidden = !canFullLog();
  if (!canFullLog()) $('host-gamelog').checked = false;
}

function signedOut(reason, kind) {
  S.me = null; S.lobby = null; S.room = null; S.mySlot = 0;
  S.role = ''; $('nav-admin').hidden = true; S.muted = new Set();
  if (typeof adminSignedOut === 'function') adminSignedOut();
  S.chat = { global: newChannel('Global'), room: null };
  S.dmOrder = [];
  S.tab = 'global';
  setBusy(false);
  show('signin');
  cmd('notices');
  $('link').hidden = true;
  authStatus(reason || '', kind || '');
  setStatus(reason || 'Signed out', kind === 'bad' ? 'bad' : '');
  if (S.info) $('auth-name').value = S.info.settings.lastAccount || $('auth-name').value;
}

const handlers = {
  host_init(m) {
    S.info = m;
    $('version').textContent = `X4 Online ${m.app}${m.profile ? '  ·  profile ' + m.profile : ''}`;
    $('auth-name').value = m.settings.lastAccount || '';
    $('host-name').value = m.settings.lastSessionName || '';
    S.hostSave = m.settings.lastSave || '';
    const players = $('host-players');
    players.replaceChildren();
    const upload = n => `upload ${(Math.min(400 * (n - 1), 2048) * 8 / 1000).toFixed(1)} Mbit/s`;
    for (let n = 2; n <= maxSlots(); n++) {
      const o = el('option', { value: n, text: String(n) });
      o.short = String(n);
      o.cols = [[String(n), 'fs-num'], [upload(n), 'fs-mid'], [n > 2 ? '⚠ experimental' : '', 'fs-right fs-warn']];
      players.append(o);
    }
    players.value = 2;
    players.dataset.fs = 'fs-players';
    fancy.refresh(players);
    hostPlayersNote();
    show('signin');
    cmd('notices');
    if (m.settings.remembered) {
      authStatus(`Signing in as ${m.settings.lastAccount}...`);
      showBusy('Signing in', `as ${m.settings.lastAccount}`);
      connect('resume');
    } else ($('auth-name').value ? $('auth-password') : $('auth-name')).focus();
  },
  host_status(m) {
    if (m.state === 'connecting') { authStatus(m.text); setStatus(m.text); if (!$('busy').hidden && !S.updating) $('busy-text').textContent = 'Connecting to the server...'; }
    else if (m.state === 'failed') {
      setBusy(false);
      if (S.wasOnline && S.info.settings.remembered) return reconnect(m.text);
      if (!S.updating) hideBusy();
      authStatus(m.text, 'bad'); setStatus('Offline', 'bad');
    }
    else if (m.state === 'connected') {
      $('link-text').textContent = m.test ? 'Online  ·  test server' : 'Online';
      authStatus('Signing in...');
      if (!$('busy').hidden && !S.updating) $('busy-text').textContent = 'Checking your saved sign-in...';
    }
  },
  host_closed(m) {
    if (S.signingOut) return;
    $('link').classList.add('down');
    const remembered = S.info && S.info.settings.remembered;
    signedOut(m.reason, 'bad');
    if (remembered && S.wasOnline) reconnect(m.reason);
  },
  auth_ok(m) {
    S.me = m.account;
    if (S.updateEnd) { clearInterval(S.updateTimer); S.updateEnd = 0; $('update-banner').hidden = true; }
    S.role = m.account.role || '';
    $('nav-admin').hidden = !S.role;
    showRelayOption();
    S.muted = loadMuted();
    S.wasOnline = true;
    S.retries = 0;
    S.info.settings.lastAccount = m.account.name;
    S.info.settings.remembered = !!m.remembered;
    setBusy(false);
    $('auth-password').value = ''; $('auth-password2').value = '';
    $('me-name').textContent = m.account.name;
    const av = $('me-avatar');
    av.textContent = initials(m.account.name);
    av.style.setProperty('--c', nameColor(m.account.name));
    $('link').hidden = false; $('link').classList.remove('down');
    S.serverName = m.server || '';
    S.account = null;
    fillFaction(m.faction);
    factionStatus('');
    show('lobby');
    if (!S.updating) hideBusy();
    renderTabs();
    selectTab('global');
    setStatus(`Signed in as ${m.account.name}`, 'good');
    cmd('saves');
    cmd('uisafe');
    if (S.updateAfterSignIn) { S.updateAfterSignIn = false; cmd('update'); }
    renderLock();
  },
  auth_fail(m) {
    setBusy(false);
    if (!S.updating) hideBusy();
    if (m.expired) { S.info.settings.remembered = false; S.wasOnline = false; }
    if (m.banned) banNotice(m);
    if (m.created) {
      setAuthMode('login');
      $('auth-password').value = '';
      $('auth-password2').value = '';
      noticeBox('Account created', m.reason);
      authStatus(m.reason, 'good');
      setStatus('Not signed in', 'bad');
      return;
    }
    if (m.closed) { renderAuthNotices([], m.reason); noticeBox('Sign-ins are closed', m.reason); }
    authStatus(m.outdated && S.update ? `Sign-in needs a newer X4 Online. Press "Update to ${S.update.version}" at the top.` : m.reason, 'bad');
    setStatus(m.outdated ? 'Update needed' : 'Not signed in', 'bad');
    if (m.expired) $(S.info.settings.lastAccount ? 'auth-password' : 'auth-name').focus();
  },
  history(m) {
    const ch = channel(m.channel);
    if (!ch) return;
    ch.items = (m.items || []).slice();
    if (S.tab === m.channel) renderChat();
  },
  chat(m) {
    if (m.channel === 'dm' && isMuted(m.from)) return;
    if (m.channel === 'dm') { addLine(openDm(S.me && m.from === S.me.name ? m.to : m.from, false), m); return; }
    addLine(m.channel, m);
  },
  system(m) { addLine(m.channel, m); },
  lobby(m) { S.lobby = m; S.lobbyAt = Date.now(); renderLobby(); },
  role(m) {
    S.role = m.role || '';
    $('nav-admin').hidden = !S.role;
    if (S.me) { S.me.role = S.role; S.me.tester = !!m.tester; }
    showRelayOption();
    if (typeof adminRoleChanged === 'function') adminRoleChanged();
    if (!S.role && S.page === 'admin') setPage('hub');
    if (m.tester) toast('You are a tester now', 'You can sign in and play while sign-ins are closed.', 'good', 8000);
    else toast(S.role ? 'You are a moderator now' : 'Your role was removed', S.role ? 'The Admin tab is in the top bar.' : '', S.role ? 'good' : '', 8000);
  },
  announcement(m) { toast('Announcement from ' + m.from, m.text, 'accent', 15000); },
  room_joined(m) {
    S.mySlot = m.slot;
    S.dlRate = {};
    if (m.slot === 1 && S.hostSave) cmd('universe', { save: S.hostSave });
    S.chat.room = newChannel('Session');
    show('session');
    selectTab('room');
    setStatus(`In a session, slot ${m.slot}${m.host ? ' (host)' : ''}`, 'good');
  },
  room_resumed(m) {
    S.mySlot = m.slot;
    S.chat.room = newChannel('Session');
    show('session');
    selectTab('room');
    setStatus(`Back in the session, slot ${m.slot}${m.host ? ' (host)' : ''}`, 'good');
  },
  room_gone(m) { if (S.mySlot) handlers.room_left(m); else toast('Session over', m.reason, 'warn', 9000); },
  room(m) { S.room = m; renderRoom(); },
  room_left(m) {
    S.room = null; S.mySlot = 0; S.chat.room = null;
    show('lobby');
    renderNet();
    selectTab('global');
    renderLobby();
    toast('Back in the lobby', m.reason, m.reason.includes('host') ? 'warn' : '');
    cmd('saves');
    setStatus(m.reason);
  },
  session_start() {
    if (S.mySlot === 1) {
      S.launch = null;
      cmd('launch', { save: S.hostSave });
      setStatus('Starting X4...');
    } else {
      toast('Session started', 'The host is starting their universe. The app starts X4 with it for you.', 'good', 7000);
      setStatus('The host started the session.');
    }
    cmd('attention');
  },
  host_saves(m) {
    const pick = $('host-save'), keep = pick.value || S.hostSave;
    const saves = m.saves || [];
    S.saveDlcs = Object.fromEntries(saves.map((s) => [s.id, s.dlc || []]));
    S.hostedSaves = S.hostedSaves || new Set();
    pick.dataset.fs = 'fs-saves';
    pick.replaceChildren(...saves.map((s) => {
      const o = el('option', { value: s.id, text: saveName(s.id) });
      o.short = `${saveName(s.id)}  \u00b7  ${s.player || 'Unknown pilot'}`;
      o.cols = [[saveName(s.id), 'fs-name'], [s.player || 'Unknown pilot', 'fs-pilot'], [`${Number(s.money || 0).toLocaleString()} Cr`, 'fs-money'],
        [`${s.hours} h`, 'fs-hours'], [s.modified, 'fs-date'], [S.hostedSaves.has(s.id) ? 'X4 Online' : '', 'fs-tag']];
      o.rowClass = S.hostedSaves.has(s.id) ? 'fs-hosted' : '';
      return o;
    }));
    if (keep && saves.some((s) => s.id === keep)) pick.value = keep;
    pick.disabled = !saves.length;
    fancy.refresh(pick);
    $('host-save-slots').hidden = true;
    if (pick.value) cmd('save_slots', { save: pick.value });
    const note = $('host-save-note');
    const say = (text, kind) => { note.textContent = text || ''; note.className = 'hint ' + (kind || ''); note.hidden = !text; };
    if (!m.game) say('X4: Foundations wasn\u2019t found on this PC.', 'bad');
    else if (!m.mod) say('The X4 Online mod isn\u2019t installed in X4 yet.', 'bad');
    else if (!saves.length) say('No saves yet. Play X4 and save once, then pick it here.', 'bad');
    else if (m.running) say('X4 is running. Quit it before you press Start: the app opens X4 with this universe.', 'warn');
    else say('');
  },
  host_save_slots(m) { showSaveSlots(m); },
  host_save_mark(m) {
    S.hostedSaves = S.hostedSaves || new Set();
    if (!m.hosted || S.hostedSaves.has(m.save)) return;
    S.hostedSaves.add(m.save);
    const pick = $('host-save'), o = [...pick.options].find((x) => x.value === m.save);
    if (!o) return;
    o.rowClass = 'fs-hosted';
    o.cols[o.cols.length - 1] = ['X4 Online', 'fs-tag'];
    fancy.refresh(pick);
  },
  host_slots(m) { toast(m.state === 'cleared' ? 'Slot cleared' : 'Slot not cleared', m.text, m.state === 'cleared' ? 'good' : 'bad', 9000); },
  host_logos(m) { S.logos = m.logos || []; renderLogos(); },
  account_info(m) { S.account = m; renderAccount(); },
  password_ok(m) {
    if (S.info) S.info.settings.remembered = !!m.remembered;
    ['pw-old', 'pw-new', 'pw-new2'].forEach((id) => { $(id).value = ''; });
    $('btn-pw').disabled = false;
    pwStatus('Password changed. Other PCs have to sign in again.', 'good');
    send({ t: 'account_info' });
  },
  password_fail(m) { $('btn-pw').disabled = false; pwStatus(m.reason, 'bad'); },
  tokens_forgotten(m) {
    toast('Signed out on other PCs', m.count ? `${m.count} saved sign-in${m.count === 1 ? '' : 's'} on other PCs stopped working.` : 'No other PC kept a saved sign-in.', 'good');
    send({ t: 'account_info' });
  },
  server_update(m) {
    S.updateEnd = Date.now() + (m.seconds || 0) * 1000;
    $('update-text').textContent = m.text || '';
    $('update-banner').hidden = false;
    clearInterval(S.updateTimer);
    const tick = () => {
      const left = Math.max(0, Math.round((S.updateEnd - Date.now()) / 1000));
      $('update-title').textContent = left > 0
        ? `Server update in ${Math.floor(left / 60)}:${String(left % 60).padStart(2, '0')}`
        : 'Server updating now';
      if (left > 0) return;
      clearInterval(S.updateTimer);
      $('update-text').textContent = 'Sessions have ended for the update. Sign in again in a minute.';
      if (S.room) {
        if (S.room.started) cmd('leave_game');
        send({ t: 'room_leave' });
      }
    };
    tick();
    S.updateTimer = setInterval(tick, 1000);
  },
  host_changelog(m) {
    if (!Array.isArray(m.entries)) return;
    S.changelog = m.entries.filter((r) => r && Array.isArray(r.changes));
    if (S.page === 'hub') renderHub();
  },
  host_roadmap(m) {
    if (!Array.isArray(m.entries)) return;
    S.roadmap = m.entries.filter((r) => r && typeof r.title === 'string');
    if (S.page === 'hub') renderHub();
  },
  host_gamelog(m) {
    const s = $('gamelog-status');
    if (m.state === 'packing' || m.state === 'sending') {
      s.hidden = false;
      s.textContent = `Game log: ${m.state} ${m.percent}%`;
      return;
    }
    s.hidden = true;
    if (m.state === 'sent') toast('Game log sent', 'This session’s X4 log is on the X4 Online server.', 'good');
    else toast('Game log not sent', m.text, 'bad', 15000);
  },
  host_update(m) {
    if (m.state === 'none') { const w = S.updateWait; S.updateWait = null; if (w) w(false); return; }
    S.update = m;
    if (S.page === 'hub') setTimeout(renderHub, 0);
    const b = $('btn-update');
    b.hidden = false;
    if (m.state === 'available') {
      b.disabled = false;
      b.textContent = `Update to ${m.version}`;
      b.title = (m.notes ? m.notes + '\n\n' : '') + `Download: ${m.mb} MB. Close X4 first: the app restarts with the new version and updates the X4 Online mod.`;
      if (!S.updateToasted) { S.updateToasted = true; toast(`X4 Online ${m.version} is out`, 'Close X4 if it’s running, then press "Update" at the top.', 'good', 10000); }
      $('update-note-title').textContent = `Update to X4 Online ${m.version}`;
      if (!S.me) {
        if (S.info && S.info.settings.remembered) cmd('update'); else S.updateAfterSignIn = true;
      }
      renderLock();
      const w = S.updateWait; S.updateWait = null;
      if (w) w(true);
    } else if (m.state === 'blocked') {
      S.update.state = 'available';
      if (S.updating) { S.updating = false; hideBusy(); }
      renderLock();
      ask('Close X4 first', m.text, 'OK', false, true);
    } else if (m.state === 'downloading') {
      b.disabled = true;
      b.textContent = `Downloading ${m.percent}%`;
      S.updating = true;
      showBusy(`Updating to ${m.version}`, `Downloading ${m.percent}%`, m.percent);
    } else if (m.state === 'restarting') {
      b.disabled = true;
      b.textContent = 'Restarting...';
      setStatus(`Installing X4 Online ${m.version}...`, 'good');
      S.updating = true;
      showBusy(`Updating to ${m.version}`, 'Installing and restarting X4 Online...', 100);
    } else if (m.state === 'failed') {
      b.disabled = false;
      b.textContent = `Update to ${m.version}`;
      S.update.state = 'available';
      S.updating = false;
      hideBusy();
      toast('Update didn’t work', m.text, 'bad', 12000);
      setStatus(m.text, 'bad');
    }
  },
  host_net(m) {
    S.net = m;
    const line = $('status').textContent;
    if (S.launch && S.launch.ok && (line === S.launch.text || line === S.launchLine)) {
      if (m.ingame) S.launchSeen = true;
      if (S.launchSeen && !m.game) { setStatus('X4 closed.', ''); S.launch = null; S.launchSeen = false; S.launchLine = ''; }
      else {
        const t = m.ingame ? 'X4 is in the session.' : (m.game ? 'X4 is loading the session’s save.' : S.launch.text);
        if (line !== t) { setStatus(t, 'good'); S.launchLine = t; }
      }
    }
    if (S.room) renderRoom(); else renderNet();
  },
  reach(m) { S.reach = m; renderReach(); },
  host_game(m) {
    const was = S.game;
    S.game = m;
    if (m.error) toast(m.title || 'Not an X4 folder', m.error, 'bad', 10000);
    else if (was && !was.found && m.found) toast('X4 found', m.path, 'good', 6000);
    renderLock();
    if (S.page === 'account') renderAccount();
  },
  host_mod(m) {
    S.mod = m.text ? m.text : m.state === 'manual' ? 'Your own copy (the app leaves it alone)' : m.state === 'nogame' ? 'X4 not found on this PC' : `Installed${S.info ? ' (' + S.info.app + ')' : ''}`;
    if (S.page === 'account') renderAccount();
    if (m.text) { toast('X4 Online mod', m.text, 'warn', 10000); return; }
    if (m.changed) toast(m.fresh ? 'Mod installed' : 'Mod updated', `The X4 Online mod for X4 ${m.fresh ? 'is installed' : 'is up to date'}.`, 'good', 6000);
  },
  dlc_done(m) {
    if (!m.ok) toast('DLCs not changed', m.text || 'X4’s extension settings could not be written.', 'warn', 8000);
    S.hostDlcs = S.dlcs ? new Set(S.dlcs) : S.hostDlcs;
    renderHostDlcs();
    const w = S.dlcWait; S.dlcWait = null;
    if (w) w(!!m.ok);
  },
  host_uisafe(m) {
    const was = S.uisafe;
    S.uisafe = !!m.on;
    S.mods = m.mods || [];
    if (Array.isArray(m.dlcs)) S.dlcs = m.dlcs;
    if (Array.isArray(m.owned)) S.owned = m.owned;
    if (!S.hostDlcs && S.dlcs) S.hostDlcs = new Set(S.dlcs);
    renderHostDlcs();
    renderLock();
    if (m.text) toast('Protected UI Mode', m.text, 'warn', 8000);
    else if (was && !S.uisafe) toast('Protected UI Mode is off', 'You can host and join sessions now.', 'good', 6000);
    renderLobby();
    const w = S.uisafeWait; S.uisafeWait = null;
    if (w) w(S.uisafe);
  },
  host_launch(m) {
    S.launch = m; S.launchSeen = false; S.launchLine = '';
    toast(m.ok ? 'Starting X4' : 'X4 didn\u2019t start', m.text, m.ok ? 'good' : 'bad', 8000);
    setStatus(m.text, m.ok ? 'good' : 'bad');
    if (S.room) renderRoom();
  },
  faction_ok(m) { fillFaction(m.faction); factionStatus('Saved. The game uses it from your next join.', 'good'); },
  faction_fail(m) { factionStatus(m.reason, 'bad'); $('btn-faction').disabled = false; },
  error(m) { toast('Not possible', m.text, 'bad'); setStatus(m.text, 'bad'); },
  join_failed(m) { toast('Joining failed', m.text, 'bad'); },
  session_left(m) { closeLostAsk(); toast('You left the session', m.text, 'bad'); },
  game_lost(m) {
    closeLostAsk();
    let left = m.seconds || 60;
    const base = m.text + ' Rejoin the session? Without an answer you leave it in ';
    const dlgText = $('dlg-text');
    S.lostTimer = setInterval(() => { left = Math.max(0, left - 1); dlgText.textContent = base + left + ' s.'; }, 1000);
    S.lostOpen = true;
    ping();
    ask('Your game ended', base + left + ' s.', 'Rejoin').then((ok) => {
      const wasOpen = S.lostOpen;
      closeLostAsk(true);
      if (!wasOpen) return;
      cmd(ok ? 'game_lost_rejoin' : 'game_lost_leave');
    });
  },
  kicked(m) {
    signedOut(m.reason, 'bad');
    if (m.banned) banNotice(m);
    else if (m.closed) { renderAuthNotices([], m.reason); noticeBox('Sign-ins are closed', m.reason); }
    else toast('Signed out', m.reason, 'bad', 8000);
  },
  notices(m) {
    if (m.when === 'before') { if (!S.me) renderAuthNotices(m.items, m.closed ? m.closedText : ''); return; }
    const seen = seenNotices();
    for (const n of m.items || []) if (!seen.has(n.id)) { markNoticeSeen(n.id); noticeBox(n.title, n.text); }
  },
  notice(m) { noticeBox(m.title, m.text); cmd('attention'); },
  pong(m) { if (m.rtt >= 0) S.myRtt = m.rtt; },
};

if (host) host.addEventListener('message', (e) => { const h = handlers[e.data && e.data.t]; if (h) h(e.data); });

document.querySelectorAll('[data-auth]').forEach((b) => b.addEventListener('click', () => setAuthMode(b.dataset.auth)));
$('auth-form').addEventListener('submit', submitAuth);
$('btn-update').addEventListener('click', async () => {
  if (!S.update || S.update.state !== 'available') return;
  if (S.room && !await ask('Update X4 Online', 'The app restarts to update, so you leave your session for a moment. Your slot stays yours.', 'Update now')) return;
  cmd('update');
});

$('btn-signout').addEventListener('click', () => {
  S.signingOut = true;
  clearTimeout(S.retryTimer);
  S.wasOnline = false;
  if (S.info) S.info.settings.remembered = false;
  cmd('signout');
  signedOut('Signed out.');
});
$('btn-reveal').innerHTML = EYE;
$('btn-reveal').addEventListener('click', () => {
  const show = $('auth-password').type === 'password';
  $('auth-password').type = show ? 'text' : 'password';
  $('auth-password2').type = show ? 'text' : 'password';
  $('btn-reveal').classList.toggle('on', show);
  $('btn-reveal').title = show ? 'Hide password' : 'Show password';
  $('auth-password').focus();
});
['auth-password', 'auth-password2'].forEach((id) => $(id).addEventListener('keyup', (e) => {
  if (e.getModifierState) $('caps').hidden = !e.getModifierState('CapsLock');
}));

$('session-filter').addEventListener('input', renderLobby);
$('session-sort').addEventListener('change', (e) => { store('sortBy', e.target.value); renderLobby(); });
function renderHostDlcs() {
  const box = $('host-dlcs');
  if (!box) return;
  const on = S.hostDlcs || new Set();
  box.replaceChildren(...S.owned.map((n) => el('button', { type: 'button', class: 'dlc ' + (on.has(n) ? 'have' : 'miss'), text: dlcShort(n),
    title: n + (on.has(n) ? ' (on: press to turn off)' : ' (off: press to turn on)'), 'aria-pressed': on.has(n) ? 'true' : 'false',
    onclick: () => { if (on.has(n)) on.delete(n); else on.add(n); S.hostDlcs = on; renderHostDlcs(); } })));
  $('host-dlcs-field').hidden = S.owned.length === 0;
}
$('host-form').addEventListener('submit', async (e) => {
  e.preventDefault();
  if (await checkUiSafe()) { askUiSafe(); return; }
  if (S.hostDlcs) {
    const needs = (S.saveDlcs && S.saveDlcs[$('host-save').value]) || [];
    const lower = new Set([...S.hostDlcs].map((n) => n.toLowerCase()));
    const off = needs.filter((n) => !lower.has(n.toLowerCase()));
    if (off.length) {
      const have = off.filter((n) => S.owned.some((o) => o.toLowerCase() === n.toLowerCase()));
      if (have.length < off.length) {
        await ask('This save needs a DLC you don’t have', 'The save was made with ' + off.filter((n) => !have.includes(n)).join(', ') + ', which isn’t on this PC, so X4 can’t load it here. Pick another save.', 'OK', false, true);
        return;
      }
      const ok = await ask('This save needs ' + (off.length > 1 ? 'DLCs that are' : 'a DLC that is') + ' off',
        'The save was made with ' + off.join(', ') + ', which you turned off above. X4 can’t load it without ' + (off.length > 1 ? 'them' : 'it') + '. Turn ' + (off.length > 1 ? 'them' : 'it') + ' on again and host?', 'Turn on and host');
      if (!ok) return;
      for (const n of off) S.hostDlcs.add(S.owned.find((o) => o.toLowerCase() === n.toLowerCase()));
      renderHostDlcs();
    }
  }
  if (S.hostDlcs && S.dlcs) {
    const now = new Set(S.dlcs);
    const same = now.size === S.hostDlcs.size && [...S.hostDlcs].every((n) => now.has(n));
    if (!same && !(await setDlcs([...S.hostDlcs]))) return;
  }
  const name = $('host-name').value.trim();
  S.hostSave = $('host-save').value;
  S.launch = null;
  cmd('remember', { lastSessionName: name, lastSave: S.hostSave });
  send({ t: 'room_create', name, password: $('host-password').value, desc: $('host-desc').value.trim(), hotjoin: $('host-hotjoin').checked, maxPlayers: Number($('host-players').value), save: S.hostSave, relay: canRelay() && $('host-relay').checked, gamelog: canFullLog() && $('host-gamelog').checked });
});
function hostPlayersNote() {
  const many = Number($('host-players').value) > 2;
  $('host-players').classList.toggle('warn', many);
  $('host-players-note').hidden = !many;
}
$('host-players').addEventListener('change', hostPlayersNote);
function hostDescCount() { const n = $('host-desc').value.length; $('host-desc-count').textContent = n ? `${200 - n} left` : ''; }
$('host-desc').addEventListener('input', hostDescCount);
function setHostOpen(open) {
  $('host-box').classList.toggle('open', open);
  $('host-toggle').setAttribute('aria-expanded', String(open));
  $('host-body').inert = !open;
  if (open) setTimeout(() => $('host-name').focus(), 120);
}
setHostOpen(false);
$('host-toggle').addEventListener('click', () => { if (!S.room) setHostOpen(!$('host-box').classList.contains('open')); });
$('host-save').addEventListener('change', () => { $('host-save-slots').hidden = true; cmd('save_slots', { save: $('host-save').value }); });

$('btn-ready').addEventListener('click', () => {
  const me = S.room && (S.room.slots || []).find((s) => s.slot === S.mySlot);
  send({ t: 'ready', ready: !(me && me.ready) });
});
$('btn-start').addEventListener('click', () => send({ t: 'room_start' }));
$('btn-leave').addEventListener('click', async () => {
  const playing = !!(S.room && S.room.started);
  if (S.mySlot === 1) {
    const ok = await ask('End the session?', 'You are the host. Leaving ends the session for everyone in it.' + (playing ? ' X4 saves and closes.' : ''), 'End session', false);
    if (!ok) return;
  }
  else if (playing) {
    const ok = await ask('Leave the session?', 'X4 closes. Your empire stays in the host’s universe for when you come back.', 'Leave', false);
    if (!ok) return;
  }
  if (playing) {
    cmd('leave_game');
    toast('Leaving the session', 'X4 saves and closes first. This can take up to a minute.', '', 8000);
  }
  else send({ t: 'room_leave' });
});

$('chat-form').addEventListener('submit', submitChat);
$('chat-input').addEventListener('input', chatCounter);
$('chat-input').addEventListener('keydown', (e) => { if (e.key === 'Escape') { e.target.value = ''; chatCounter(); } });
$('chat-scroll').addEventListener('scroll', () => { if (nearBottom()) $('chat-jump').hidden = true; });
$('chat-jump').addEventListener('click', () => scrollChat(true));
$('btn-sound').addEventListener('click', () => { S.sound = !S.sound; store('sound', S.sound ? '1' : '0'); renderSound(); if (S.sound) ping(); });

$('f-name').addEventListener('input', (e) => {
  stripBad(e.target);
  if (!S.shortTouched) $('f-short').value = deriveShort(e.target.value);
  factionDirty();
});
$('f-short').addEventListener('input', (e) => { stripBad(e.target); e.target.value = e.target.value.toUpperCase().replace(/\s/g, ''); S.shortTouched = true; factionDirty(); });
$('f-desc').addEventListener('input', (e) => { stripBad(e.target); factionDirty(); });
$('f-char').addEventListener('input', (e) => { stripBad(e.target); factionDirty(); });
$('f-ship').addEventListener('input', (e) => { stripBad(e.target); factionDirty(); });
$('f-start').replaceChildren(...STARTS.map((s) => el('option', { value: s[0], text: `${s[1]} — ${s[2]}` })));
$('f-start').addEventListener('change', factionDirty);
document.querySelectorAll('.seg-btn').forEach((b) => b.addEventListener('click', () => { S.pickSex = b.dataset.sex; renderModels($('f-model').value); factionDirty(); }));
$('f-model').addEventListener('change', factionDirty);
$('page-faction').addEventListener('submit', (e) => {
  e.preventDefault();
  const f = factionFields();
  if (f.name.length < 2) return factionStatus('The faction name needs at least 2 characters.', 'bad');
  $('btn-faction').disabled = true;
  factionStatus('Saving...');
  send({ t: 'set_faction', faction: f });
});

document.querySelectorAll('.nav-tab').forEach((b) => b.addEventListener('click', () => setPage(b.dataset.page)));
document.querySelectorAll('[data-goto]').forEach((b) => b.addEventListener('click', () => setPage(S.room ? (b.dataset.goto === 'servers' ? 'lobby' : b.dataset.goto) : b.dataset.goto)));
document.querySelectorAll('#log-filter .chip').forEach((c) => c.addEventListener('click', () => { S.logFilter = c.dataset.kind; renderHub(); }));
$('hub-update-btn').addEventListener('click', () => $('btn-update').click());

$('pw-form').addEventListener('submit', (e) => {
  e.preventDefault();
  const old = $('pw-old').value, pw = $('pw-new').value;
  if (!old) return pwStatus('Enter your current password.', 'bad');
  if (pw.length < 8) return pwStatus('The new password needs at least 8 characters.', 'bad');
  if (pw !== $('pw-new2').value) return pwStatus("The two new passwords don't match.", 'bad');
  $('btn-pw').disabled = true;
  pwStatus('Changing...');
  send({ t: 'change_password', old, password: pw });
});
$('btn-forget-others').addEventListener('click', async () => {
  const ok = await ask('Sign out on other PCs?', 'Every other PC that keeps you signed in has to sign in with your password again. This PC stays signed in.', 'Sign them out');
  if (ok) send({ t: 'forget_other_tokens' });
});
$('opt-sound').addEventListener('change', (e) => { S.sound = e.target.checked; store('sound', S.sound ? '1' : '0'); renderSound(); if (S.sound) ping(); });

document.addEventListener('keydown', (e) => {
  if ($('view-work').hidden || $('view-work').classList.contains('wide') || S.page === 'faction' || S.page === 'account') return;
  if (e.ctrlKey || e.altKey || e.metaKey || e.key.length !== 1) return;
  const t = document.activeElement;
  if (t && (t.tagName === 'INPUT' || t.tagName === 'TEXTAREA' || t.tagName === 'SELECT') || $('dlg').open) return;
  $('chat-input').focus();
});

S.sound = load('sound') !== '0';
$('session-sort').value = load('sortBy') || 'ping';
if (!$('session-sort').value) $('session-sort').value = 'ping';
renderSound();
setAuthMode('login');

(function stars() {
  const c = $('stars'), g = c.getContext('2d');
  const calm = matchMedia('(prefers-reduced-motion: reduce)').matches;
  let w, h, pts = [];
  function resize() {
    const r = devicePixelRatio || 1;
    w = c.width = innerWidth * r; h = c.height = innerHeight * r;
    const n = Math.round((innerWidth * innerHeight) / 5200);
    pts = Array.from({ length: n }, () => ({ x: Math.random() * w, y: Math.random() * h, z: Math.random() * 0.9 + 0.1, p: Math.random() * 6.28 }));
  }
  function frame(t) {
    g.clearRect(0, 0, w, h);
    for (const s of pts) {
      if (!calm) { s.x -= s.z * 0.12; if (s.x < 0) { s.x = w; s.y = Math.random() * h; } }
      const a = 0.25 + 0.55 * s.z * (0.75 + 0.25 * Math.sin(t / 900 + s.p));
      g.fillStyle = `rgba(${200 + 55 * s.z | 0},${225 + 30 * s.z | 0},255,${a})`;
      const r = s.z * 1.4 * (devicePixelRatio || 1);
      g.fillRect(s.x, s.y, r, r);
    }
    if (!calm) requestAnimationFrame(frame);
  }
  addEventListener('resize', () => { resize(); if (calm) frame(0); });
  resize();
  requestAnimationFrame(frame);
})();

(function () {
  const brand = document.querySelector('#topbar .brand'), mark = brand && brand.querySelector('.wordmark');
  if (!mark) return;
  let n = 0, last = 0, swapped = false;
  brand.addEventListener('click', () => {
    const t = Date.now();
    n = t - last < 2000 ? n + 1 : 1;
    last = t;
    if (n < 10) return;
    n = 0;
    swapped = !swapped;
    mark.replaceChildren(document.createTextNode(swapped ? 'EVE ' : 'X4 '), el('b', { text: swapped ? 'OFFLINE' : 'ONLINE' }));
    document.title = swapped ? 'EVE Offline' : 'X4 Online';
  });
})();

if (host) cmd('init');
else document.body.prepend(el('div', { style: 'position:fixed;top:0;left:0;right:0;z-index:99;padding:8px;background:#f0b44a;color:#000;text-align:center', text: 'Start X4 Online with X4Online.exe.' }));
