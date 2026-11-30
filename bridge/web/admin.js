'use strict';

const A = {
  unlocked: false, can: new Set(), sub: 'dashboard', range: '1h', visible: false, timer: null,
  stats: null, server: null, online: null, accounts: null, account: null, rooms: null, bans: null, bansAll: false, notices: null,
  audit: [], auditDone: false, q: '', filter: 'all', offset: 0, signins: null,
};
const ADM_SUBS = [
  ['dashboard', 'Dashboard'], ['online', 'Online'], ['accounts', 'Accounts'], ['rooms', 'Sessions'], ['bans', 'Bans'], ['audit', 'Audit log'], ['notices', 'Notices', 'notices'], ['server', 'Server'],
];
const LENGTHS = [[10, '10 minutes'], [60, '1 hour'], [360, '6 hours'], [1440, '1 day'], [4320, '3 days'], [10080, '7 days'], [43200, '30 days', 'admin'], [0, 'Permanent', 'admin']];

const isAdmin = () => S.role === 'admin';
const can = (t) => A.can.has('admin_' + t);

function adminShown(on) {
  A.visible = on;
  if (on) { renderAdmin(); if (A.unlocked) refreshSub(); else setTimeout(() => { const p = $('adm-password'); if (p) p.focus(); }, 50); }
  schedule();
}
function adminSignedOut() { lockAdmin(''); }
function adminRoleChanged() { lockAdmin('Your role changed. Unlock again.'); }

function adminMenuItems(name, role) {
  if (!S.role || staffRank(role) <= staffRank(S.role)) return [];
  return [
    { sep: true },
    { label: 'Kick', icon: '⏏', run: () => actKick(name) },
    { label: 'Mute in chat…', icon: '⏸', run: () => actStaffMute(name) },
    { label: 'Ban…', icon: '⛔', danger: true, run: () => actBan(name) },
    { label: 'Ban their address…', icon: '🌐', danger: true, run: () => actIpBan({ account: name }) },
    { label: 'Open in Admin', icon: '★', run: () => { setPage('admin'); if (A.unlocked) openAccount(name); else A.pendingAccount = name; } },
  ];
}

function lockAdmin(text) {
  A.unlocked = false;
  A.can = new Set();
  A.stats = A.server = A.online = A.accounts = A.account = A.rooms = A.bans = null;
  A.audit = [];
  if (text != null) $('adm-lock-status').textContent = text;
  renderAdmin();
  schedule();
}

$('adm-unlock').onsubmit = (e) => {
  e.preventDefault();
  const pw = $('adm-password').value;
  if (!pw) return;
  $('adm-password').value = '';
  $('adm-lock-status').textContent = 'Checking…';
  send({ t: 'admin_unlock', password: pw });
};
$('adm-lockbtn').onclick = () => { send({ t: 'admin_lock' }); lockAdmin(''); };

Object.assign(handlers, {
  admin_unlocked(m) {
    A.unlocked = true;
    A.can = new Set(m.can || []);
    $('adm-lock-status').textContent = '';
    $('adm-lock-text').textContent = `Enter your password to unlock the admin tools. They lock again after ${m.idleMin} minutes without use.`;
    renderAdmin();
    if (A.pendingAccount) { openAccount(A.pendingAccount); A.pendingAccount = null; } else refreshSub();
    schedule();
  },
  admin_locked() { lockAdmin(''); },
  admin_error(m) {
    if (m.code === 'locked') {
      if (S.page !== 'admin') { toast('Unlock the Admin tab first', 'Enter your password there, then try again.', 'warn', 7000); setPage('admin'); }
      lockAdmin(m.text);
      return;
    }
    if (!A.unlocked) { $('adm-lock-status').textContent = m.text; return; }
    toast('Admin', m.text, 'bad', 7000);
  },
  admin_done(m) { toast('Done', m.text, 'good', 6000); refreshSub(); if (A.account && A.sub === 'accounts') send({ t: 'admin_account', name: A.account.name }); },
  admin_stats(m) { A.stats = m; if (A.sub === 'dashboard') renderSub(); },
  admin_notices(m) { A.notices = m; if (A.sub === 'notices') renderSub(); },
  admin_server(m) { A.server = m; if (A.sub === 'server' || A.sub === 'dashboard') renderSub(); },
  admin_online(m) { A.online = m; if (A.sub === 'online') renderSub(); },
  admin_accounts(m) { A.accounts = m; if (A.sub === 'accounts') renderSub(); },
  admin_account(m) { A.account = m; if (A.sub === 'accounts') renderSub(); },
  admin_rooms(m) { A.rooms = m; if (A.sub === 'rooms') renderSub(); },
  admin_bans(m) { A.bans = m; if (A.sub === 'bans') renderSub(); },
  admin_audit(m) {
    if (!m.before) A.audit = [];
    A.audit = A.audit.concat(m.entries || []);
    A.auditDone = (m.entries || []).length < 100;
    if (A.sub === 'audit') renderSub();
  },
  admin_signins(m) { A.signins = m; if (A.sub === 'accounts') renderSub(); },
});

function refreshSub() {
  if (!A.unlocked || !A.visible) return;
  switch (A.sub) {
    case 'dashboard': send({ t: 'admin_stats', range: A.range }); send({ t: 'admin_server' }); break;
    case 'online': send({ t: 'admin_online' }); break;
    case 'accounts': send({ t: 'admin_accounts', q: A.q, filter: A.filter, offset: A.offset, limit: 50 }); break;
    case 'rooms': send({ t: 'admin_rooms' }); break;
    case 'bans': send({ t: 'admin_bans', all: A.bansAll }); break;
    case 'audit': send({ t: 'admin_audit', before: 0 }); break;
    case 'server': send({ t: 'admin_server' }); break;
    case 'notices': send({ t: 'admin_notices' }); break;
  }
}
function schedule() {
  clearInterval(A.timer);
  A.timer = null;
  if (!A.unlocked || !A.visible) return;
  const every = A.sub === 'dashboard' ? (A.range === '1h' ? 10000 : 60000) : (A.sub === 'online' || A.sub === 'rooms') ? 15000 : 0;
  if (every) A.timer = setInterval(refreshSub, every);
}

function renderAdmin() {
  $('adm-lock').hidden = A.unlocked;
  $('adm-main').hidden = !A.unlocked;
  if (!A.unlocked) return;
  const role = $('adm-role');
  role.textContent = isAdmin() ? '★ Admin' : '★ Moderator';
  role.className = 'pill ' + (isAdmin() ? 'staff-admin-pill' : 'staff-mod-pill');
  $('adm-tabs').replaceChildren(...ADM_SUBS.filter(([, , need]) => !need || can(need)).map(([id, label]) => el('button', { type: 'button', class: 'tab' + (A.sub === id ? ' active' : ''), role: 'tab',
    onclick: () => { A.sub = id; renderAdmin(); refreshSub(); schedule(); } }, label)));
  renderSub();
}

function renderSub() {
  if (!A.unlocked) return;
  const body = $('adm-body');
  const view = { dashboard: viewDashboard, online: viewOnline, accounts: viewAccounts, rooms: viewRooms, bans: viewBans, audit: viewAudit, notices: viewNotices, server: viewServer }[A.sub];
  const keep = body.scrollTop;
  body.replaceChildren(view());
  body.scrollTop = keep;
}

function fmtBytes(n) {
  n = Number(n) || 0;
  if (n < 1024) return n + ' B';
  if (n < 1048576) return (n / 1024).toFixed(1) + ' KB';
  if (n < 1073741824) return (n / 1048576).toFixed(1) + ' MB';
  return (n / 1073741824).toFixed(2) + ' GB';
}
function fmtRate(bytesPerSec) { return fmtBytes(bytesPerSec) + '/s'; }
function plural(n, word) { return `${n} ${word}${n === 1 ? '' : 's'}`; }
function fmtDur(sec) {
  sec = Math.max(0, Math.floor(sec));
  const d = Math.floor(sec / 86400), h = Math.floor(sec % 86400 / 3600), m = Math.floor(sec % 3600 / 60);
  return d ? `${d}d ${h}h` : h ? `${h}h ${m}m` : m ? `${m}m ${sec % 60}s` : `${sec}s`;
}
function fmtWhen(iso) {
  if (!iso) return '—';
  const d = new Date(iso);
  if (isNaN(d)) return iso;
  return d.toLocaleString([], { year: 'numeric', month: 'short', day: 'numeric', hour: '2-digit', minute: '2-digit' });
}
function ago(iso) {
  if (!iso) return '—';
  const s = (Date.now() - new Date(iso)) / 1000;
  return isNaN(s) ? iso : s < 60 ? 'just now' : fmtDur(s) + ' ago';
}
function who(name, role) {
  return el('span', { class: 'adm-who' + staffClass(role) }, staffStar(role), el('span', { class: 'nm', text: name }));
}
function panel(title, ...kids) { return el('div', { class: 'panel adm-panel' }, title ? el('div', { class: 'panel-head' }, el('h2', { text: title })) : null, ...kids); }
function table(cols, rows, empty) {
  if (!rows.length) return el('div', { class: 'adm-empty', text: empty || 'Nothing here.' });
  return el('div', { class: 'adm-table-wrap' }, el('table', { class: 'adm-table' },
    el('thead', null, el('tr', null, ...cols.map((c) => el('th', { text: c })))),
    el('tbody', null, ...rows)));
}
function btn(label, onclick, kind, title) { return el('button', { type: 'button', class: 'btn small ' + (kind || 'ghost'), title: title || null, onclick }, label); }
function tile(label, value, sub, cls) {
  return el('div', { class: 'adm-tile' + (cls ? ' ' + cls : '') }, el('div', { class: 'adm-tile-v', text: String(value) }),
    el('div', { class: 'adm-tile-l', text: label }), sub ? el('div', { class: 'adm-tile-s', text: sub }) : null);
}

function admForm(title, text, fields, okLabel, danger) {
  return new Promise((resolve) => {
    const inputs = {};
    const dlg = el('dialog', { class: 'adm-dlg' });
    const form = el('form', { method: 'dialog', class: 'dlg-body adm-form' },
      el('h3', { text: title }), text ? el('p', { text }) : null,
      ...fields.map((f) => {
        let input;
        if (f.type === 'select') input = el('select', null, ...f.options.map(([v, l]) => el('option', { value: v, text: l })));
        else if (f.type === 'textarea') input = el('textarea', { rows: 3, maxlength: f.max || 300, placeholder: f.placeholder || '' });
        else input = el('input', { type: 'text', maxlength: f.max || 200, placeholder: f.placeholder || '' });
        if (f.value != null) input.value = f.value;
        inputs[f.name] = input;
        return el('label', { class: 'field' }, el('span', { text: f.label }), input);
      }),
      el('div', { class: 'row end' },
        el('button', { type: 'button', class: 'btn ghost', onclick: () => dlg.close('') }, 'Cancel'),
        el('button', { type: 'submit', value: 'ok', class: 'btn ' + (danger ? 'danger' : 'primary') }, okLabel)));
    dlg.append(form);
    document.body.append(dlg);
    dlg.onclose = () => {
      const ok = dlg.returnValue === 'ok';
      const out = {};
      for (const k in inputs) out[k] = inputs[k].value;
      dlg.remove();
      resolve(ok ? out : null);
    };
    dlg.showModal();
    const first = Object.values(inputs)[0];
    if (first) first.focus();
  });
}
const lengthOptions = () => LENGTHS.filter((l) => !l[2] || isAdmin()).map(([v, l]) => [String(v), l]);

async function actKick(name) {
  const f = await admForm(`Kick ${name}`, `${name} is signed out at once and can sign in again.`, [{ name: 'reason', label: 'Reason (shown to them)', placeholder: 'Optional' }], 'Kick', true);
  if (f) send({ t: 'admin_kick', name, reason: f.reason });
}
async function actStaffMute(name) {
  const f = await admForm(`Mute ${name} in chat`, `${name} can’t write in any chat until the mute ends.`, [
    { name: 'minutes', label: 'For', type: 'select', options: LENGTHS.filter((l) => l[0] > 0 && l[0] <= 10080).map(([v, l]) => [String(v), l]) },
    { name: 'reason', label: 'Reason (shown to them)', placeholder: 'Optional' }], 'Mute', true);
  if (f) send({ t: 'admin_mute', name, minutes: Number(f.minutes), reason: f.reason });
}
async function actBan(name) {
  const f = await admForm(`Ban ${name}`, `${name} is signed out everywhere and can’t sign in until the ban ends. ` +
    (isAdmin() ? '' : 'Moderators ban for up to 7 days.'), [
    { name: 'minutes', label: 'For', type: 'select', options: lengthOptions(), value: '1440' },
    { name: 'reason', label: 'Reason (shown to them; required)', placeholder: 'Why' }], 'Ban', true);
  if (f) send({ t: 'admin_ban', name, minutes: Number(f.minutes), reason: f.reason });
}
async function actIpBan(target) {
  const fields = [];
  if (!target || !target.account) fields.push({ name: 'target', label: 'Address or range', placeholder: isAdmin() ? '203.0.113.7 or 203.0.113.0/24' : '203.0.113.7 (a /24 at most)' });
  fields.push({ name: 'minutes', label: 'For', type: 'select', options: lengthOptions(), value: '1440' },
    { name: 'reason', label: 'Reason (required)', placeholder: 'Why' }, { name: 'note', label: 'Note for staff', placeholder: 'Optional, e.g. whose address' });
  const f = await admForm(target && target.account ? `Ban ${target.account}’s address` : 'Ban an address',
    'Every connection from it is refused, and anyone signed in from it is signed out. Staff addresses can’t be banned.', fields, 'Ban address', true);
  if (!f) return;
  const msg = { t: 'admin_ipban', minutes: Number(f.minutes), reason: f.reason, note: f.note || (target && target.account) || '' };
  if (target && target.account) msg.account = target.account; else msg.target = f.target;
  send(msg);
}
async function actUnban(b) {
  if (await ask('Lift this ban?', `${b.name} can ${b.kind === 'ip' ? 'connect' : 'sign in'} again.`, 'Lift ban')) send({ t: 'admin_unban', id: b.id });
}
async function actCloseRoom(r) {
  const f = await admForm(`Close “${r.name}”`, 'Everyone in it goes back to the session list. The host’s universe stays on their PC.', [{ name: 'reason', label: 'Reason (shown to the players)', placeholder: 'Optional' }], 'Close session', true);
  if (f) send({ t: 'admin_close_room', id: r.id, reason: f.reason });
}
async function actRoomKick(r, p) {
  const f = await admForm(`Remove ${p.name} from “${r.name}”`, 'They can’t join this session again. Their empire stays in its slot.', [{ name: 'reason', label: 'Reason (shown to them)', placeholder: 'Optional' }], 'Remove', true);
  if (f) send({ t: 'admin_room_kick', id: r.id, slot: p.slot, reason: f.reason });
}
async function actRole(a, role) {
  const was = a.role === 'tester' ? 'tester' : 'moderator';
  const [title, text, ok] = role === 'moderator' ? ['Make moderator?', `${a.name} gets the Admin tab with the moderator tools.`, 'Make moderator']
    : role === 'tester' ? ['Make tester?', `${a.name} can sign in and play while sign-ins are closed. No admin tools.`, 'Make tester']
    : [`Remove ${was}?`, was === 'tester' ? `${a.name} is a player again and can't sign in while sign-ins are closed.` : `${a.name} loses the Admin tab.`, 'Remove'];
  if (await ask(title, text, ok)) send({ t: 'admin_set_role', name: a.name, role });
}

function chart(title, times, series, fmt, opts) {
  opts = opts || {};
  const W = 440, H = 170, L = 50, R = 8, T = 10, B = 22;
  const n = times.length;
  const wrap = el('div', { class: 'adm-chart' });
  const head = el('div', { class: 'adm-chart-head' }, el('h3', { text: title }),
    el('div', { class: 'adm-legend' }, ...series.map((s) => el('span', null, el('i', { style: `background:${s.color}` }), s.label))));
  wrap.append(head);
  if (n < 2) { wrap.append(el('div', { class: 'adm-empty', text: 'Collecting data… (a point every 10 s)' })); return wrap; }
  let max = 0;
  for (const s of series) for (const v of s.values) max = Math.max(max, v);
  max = niceMax(max || 1, opts.integer);
  const x = (i) => L + (W - L - R) * i / (n - 1);
  const y = (v) => T + (H - T - B) * (1 - v / max);
  const NS = 'http://www.w3.org/2000/svg';
  const svg = document.createElementNS(NS, 'svg');
  svg.setAttribute('viewBox', `0 0 ${W} ${H}`);
  svg.setAttribute('class', 'adm-svg');
  const add = (tag, attrs, text) => { const e = document.createElementNS(NS, tag); for (const k in attrs) e.setAttribute(k, attrs[k]); if (text != null) e.textContent = text; svg.append(e); return e; };
  for (let g = 0; g <= 4; g++) {
    const v = max * g / 4, yy = y(v);
    add('line', { x1: L, x2: W - R, y1: yy, y2: yy, class: 'grid' });
    add('text', { x: L - 6, y: yy + 3, class: 'ax', 'text-anchor': 'end' }, fmt(v));
  }
  const ticks = Math.min(6, n - 1);
  for (let k = 0; k <= ticks; k++) {
    const i = Math.round((n - 1) * k / ticks);
    const d = new Date(times[i] * 1000);
    const label = (times[n - 1] - times[0]) > 2 * 86400 ? d.toLocaleDateString([], { weekday: 'short', day: 'numeric' }) : d.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' });
    add('text', { x: x(i), y: H - 6, class: 'ax', 'text-anchor': k === 0 ? 'start' : k === ticks ? 'end' : 'middle' }, label);
  }
  for (const s of series) {
    const pts = s.values.map((v, i) => `${x(i).toFixed(1)},${y(v).toFixed(1)}`);
    add('path', { d: `M${x(0)},${y(0)} L${pts.join(' L')} L${x(n - 1)},${y(0)} Z`, fill: s.color, class: 'area' });
    add('polyline', { points: pts.join(' '), stroke: s.color, class: 'line' });
  }
  const cross = add('line', { x1: 0, x2: 0, y1: T, y2: H - B, class: 'cross', visibility: 'hidden' });
  const dots = series.map((s) => add('circle', { r: 3.5, fill: s.color, visibility: 'hidden' }));
  const tip = el('div', { class: 'adm-tip', hidden: true });
  svg.addEventListener('mousemove', (e) => {
    const r = svg.getBoundingClientRect();
    const px = (e.clientX - r.left) / r.width * W;
    const i = Math.max(0, Math.min(n - 1, Math.round((px - L) / (W - L - R) * (n - 1))));
    cross.setAttribute('x1', x(i)); cross.setAttribute('x2', x(i)); cross.setAttribute('visibility', 'visible');
    series.forEach((s, k) => { dots[k].setAttribute('cx', x(i)); dots[k].setAttribute('cy', y(s.values[i])); dots[k].setAttribute('visibility', 'visible'); });
    tip.replaceChildren(el('b', { text: new Date(times[i] * 1000).toLocaleString([], { month: 'short', day: 'numeric', hour: '2-digit', minute: '2-digit', second: '2-digit' }) }),
      ...series.map((s) => el('div', null, el('i', { style: `background:${s.color}` }), `${s.label}: ${fmt(s.values[i])}`)));
    tip.hidden = false;
    const left = (x(i) / W) * r.width;
    tip.style.left = Math.min(left + 12, r.width - 170) + 'px';
  });
  svg.addEventListener('mouseleave', () => { cross.setAttribute('visibility', 'hidden'); dots.forEach((d) => d.setAttribute('visibility', 'hidden')); tip.hidden = true; });
  wrap.append(el('div', { class: 'adm-chart-body' }, svg, tip));
  return wrap;
}
function niceMax(v, integer) {
  if (integer) return Math.max(4, Math.ceil(v / 4) * 4);
  const p = Math.pow(10, Math.floor(Math.log10(v)));
  for (const m of [1, 2, 2.5, 5, 10]) if (m * p >= v) return integer ? Math.max(4, Math.ceil(m * p)) : m * p;
  return v;
}
const C = { a: '#4fb3ff', b: '#f5c542', c: '#7ee787', d: '#ff7b72', e: '#c297ff' };

function viewDashboard() {
  const s = A.stats, sv = A.server;
  const root = el('div', { class: 'adm-stack' });
  const pts = (s && s.points) || [];
  const last = pts[pts.length - 1];
  root.append(el('div', { class: 'adm-tiles' },
    tile('Online now', s ? s.online : '…', s ? `${s.connections} connections` : '', 'good'),
    tile('Sessions', s ? s.sessions : '…', s ? `${s.playing} playing` : ''),
    tile('Bandwidth in', last ? fmtRate(last.bin / last.sec) : '…', s ? fmtBytes(s.bytesIn) + ' since start' : ''),
    tile('Bandwidth out', last ? fmtRate(last.bout / last.sec) : '…', s ? fmtBytes(s.bytesOut) + ' since start' : ''),
    tile('Accounts', sv ? sv.accounts : '…', sv ? `${plural(sv.admins, 'admin')}, ${plural(sv.moderators, 'moderator')}` : ''),
    tile('Up for', s ? fmtDur(s.uptimeSec) : '…', sv ? 'version ' + sv.app : ''),
    ...totalTiles(sv)));
  root.append(el('div', { class: 'adm-range' }, el('span', { class: 'muted', text: 'Show the last' }),
    ...[['1h', 'hour'], ['24h', '24 hours'], ['7d', '7 days']].map(([r, l]) => el('button', { type: 'button', class: 'chip' + (A.range === r ? ' on' : ''),
      onclick: () => { A.range = r; A.stats = null; renderSub(); refreshSub(); schedule(); } }, l)),
    el('span', { class: 'muted small', text: 'Kept in the master’s memory since it started.' })));
  const t = pts.map((p) => p.t);
  const per = (key) => pts.map((p) => p[key] / p.sec);
  const int = (v) => String(Math.round(v));
  root.append(el('div', { class: 'adm-charts' },
    chart('Players online', t, [{ label: 'Online', color: C.a, values: pts.map((p) => p.online) }, { label: 'Playing in a session', color: C.c, values: pts.map((p) => p.playing) }], int, { integer: true }),
    chart('Sessions and connections', t, [{ label: 'Sessions', color: C.b, values: pts.map((p) => p.rooms) }, { label: 'Connections', color: C.e, values: pts.map((p) => p.conns) }], int, { integer: true }),
    chart('Bandwidth with the master', t, [{ label: 'In', color: C.a, values: per('bin') }, { label: 'Out', color: C.b, values: per('bout') }], fmtRate),
    chart('Messages per second', t, [{ label: 'In', color: C.a, values: per('min') }, { label: 'Out', color: C.b, values: per('mout') }], (v) => v.toFixed(v < 10 ? 1 : 0)),
    chart('Sign-ins', t, [{ label: 'Signed in', color: C.c, values: pts.map((p) => p.signins) }, { label: 'Failed', color: C.d, values: pts.map((p) => p.fails) }, { label: 'New accounts', color: C.b, values: pts.map((p) => p.regs) }], int, { integer: true }),
    chart('Chat lines', t, [{ label: 'Lines', color: C.e, values: pts.map((p) => p.chats) }], int, { integer: true })));
  return root;
}

function viewOnline() {
  const o = A.online;
  if (!o) return el('div', { class: 'adm-empty', text: 'Loading…' });
  const rows = o.users.slice().sort((a, b) => staffRank(a.role) - staffRank(b.role) || a.name.localeCompare(b.name)).map((u) => el('tr', null,
    el('td', null, who(u.name, u.role)),
    el('td', { text: u.room ? (u.roomName + (u.host ? ' (host)' : '')) : '—' }),
    el('td', { text: u.app || '?' }), el('td', { text: u.x4 || '—' }),
    el('td', { text: u.rtt >= 0 ? u.rtt + ' ms' : '—' }),
    el('td', { text: ago(u.since).replace(' ago', '') }),
    el('td', { text: `${fmtBytes(u.bytesIn)} / ${fmtBytes(u.bytesOut)}` }),
    el('td', { class: 'mono', text: u.ip || '' }),
    el('td', { class: 'adm-actions' }, btn('Details', () => openAccount(u.name)),
      staffRank(u.role) > staffRank(S.role) ? btn('Kick', () => actKick(u.name)) : null,
      staffRank(u.role) > staffRank(S.role) ? btn('Ban', () => actBan(u.name), 'danger') : null)));
  return el('div', { class: 'adm-stack' },
    panel(`Online now: ${o.users.length} signed in, ${o.connections} connections`,
      table(['Player', 'Session', 'App', 'X4', 'Ping', 'Online for', 'In / out', 'Address', ''], rows, 'Nobody is online.')));
}

function viewAccounts() {
  const root = el('div', { class: 'adm-stack' });
  if (A.account) { root.append(viewAccount(A.account)); return root; }
  const q = el('input', { type: 'search', placeholder: 'Name, or the start of an address', value: A.q });
  q.onkeydown = (e) => { if (e.key === 'Enter') { A.q = q.value.trim(); A.offset = 0; refreshSub(); } };
  const filter = el('select', { onchange: () => { A.filter = filter.value; A.offset = 0; refreshSub(); } },
    ...[['all', 'All accounts'], ['online', 'Online'], ['banned', 'Banned'], ['locked', 'Locked (wrong passwords)'], ['staff', 'Staff']].map(([v, l]) => el('option', { value: v, text: l })));
  filter.value = A.filter;
  root.append(el('div', { class: 'adm-bar' }, q, btn('Search', () => { A.q = q.value.trim(); A.offset = 0; refreshSub(); }, 'primary'), filter,
    el('div', { class: 'spacer' }), btn('New account ban…', async () => {
      const f = await admForm('Ban an account', '', [{ name: 'name', label: 'Account name' }], 'Next');
      if (f && f.name.trim()) actBan(f.name.trim());
    }, 'danger')));
  const a = A.accounts;
  if (!a) { root.append(el('div', { class: 'adm-empty', text: 'Loading…' })); return root; }
  const rows = a.accounts.map((x) => el('tr', { class: 'click', onclick: () => openAccount(x.name) },
    el('td', null, who(x.name, x.role)), el('td', { text: x.faction }),
    el('td', { text: fmtWhen(x.created) }), el('td', { text: ago(x.lastLogin) }),
    el('td', { class: 'mono', text: x.ip || '' }),
    el('td', null, x.online ? el('span', { class: 'pill good', text: 'Online' }) : null,
      x.banned ? el('span', { class: 'pill bad', text: 'Banned' }) : null, x.locked ? el('span', { class: 'pill warn', text: 'Locked' }) : null)));
  root.append(panel(`${a.total} of ${a.all} accounts`, table(['Account', 'Faction', 'Created', 'Last sign-in', 'Last address', ''], rows, 'No account matches.'),
    el('div', { class: 'adm-pager' },
      btn('‹ Previous', () => { A.offset = Math.max(0, A.offset - 50); refreshSub(); }, 'ghost'),
      el('span', { class: 'muted', text: a.total ? `${a.offset + 1}–${Math.min(a.total, a.offset + 50)}` : '' }),
      btn('Next ›', () => { if (A.offset + 50 < a.total) { A.offset += 50; refreshSub(); } }, 'ghost'))));
  return root;
}

function openAccount(name) {
  A.sub = 'accounts';
  A.account = { name, loading: true };
  A.signins = null;
  renderAdmin();
  send({ t: 'admin_account', name });
}

function viewAccount(a) {
  const back = btn('‹ All accounts', () => { A.account = null; renderSub(); refreshSub(); });
  if (a.loading) return el('div', null, back, el('div', { class: 'adm-empty', text: 'Loading…' }));
  const actions = [];
  if (a.canAct) {
    if (a.online) actions.push(btn('Kick', () => actKick(a.name)));
    actions.push(a.muted ? btn('Lift chat mute', () => send({ t: 'admin_unmute', name: a.name })) : btn('Mute in chat…', () => actStaffMute(a.name)));
    const ban = (a.bans || []).find((b) => b.active);
    actions.push(ban ? btn('Lift ban', () => actUnban({ id: ban.id, name: a.name, kind: 'account' }), 'ghost') : btn('Ban…', () => actBan(a.name), 'danger'));
    actions.push(btn('Ban address…', () => actIpBan({ account: a.name }), 'danger'));
    if (a.locked) actions.push(btn('Unlock sign-in', () => send({ t: 'admin_unlock_account', name: a.name })));
    if (can('signout_all')) actions.push(btn('Sign out everywhere', async () => { if (await ask('Sign out everywhere?', `Every saved sign-in of ${a.name} stops working, and they’re signed out now.`, 'Sign out')) send({ t: 'admin_signout_all', name: a.name }); }));
    if (can('set_role')) {
      actions.push(a.role === 'moderator' ? btn('Remove moderator', () => actRole(a, '')) : btn('Make moderator', () => actRole(a, 'moderator')));
      actions.push(a.role === 'tester' ? btn('Remove tester', () => actRole(a, '')) : btn('Make tester', () => actRole(a, 'tester')));
    }
  }
  const f = a.faction || {};
  const facts = el('dl', { class: 'pv-facts' },
    el('dt', { text: 'Role' }), el('dd', { text: { admin: 'Admin', moderator: 'Moderator', tester: 'Tester (signs in while sign-ins are closed)' }[a.role] || 'Player' }),
    el('dt', { text: 'Status' }), el('dd', { text: a.online ? `Online${a.room ? ' in “' + a.room + '”' : ''} (app ${a.app || '?'})` : 'Offline' }),
    el('dt', { text: 'Created' }), el('dd', { text: fmtWhen(a.created) }),
    el('dt', { text: 'Last sign-in' }), el('dd', { text: fmtWhen(a.lastLogin) }),
    el('dt', { text: 'Address' }), el('dd', { class: 'mono', text: a.ip || ((a.lastIp || '—') + ' (last)') }),
    el('dt', { text: 'Saved sign-ins' }), el('dd', { text: String(a.savedSignIns) }),
    el('dt', { text: 'Wrong passwords' }), el('dd', { text: a.locked ? `Locked until ${fmtWhen(a.locked)}` : `${a.failedLogins} in a row` }),
    el('dt', { text: 'Chat' }), el('dd', { text: a.muted ? `Muted until ${fmtWhen(a.muted)}${a.muteReason ? ' (' + a.muteReason + ')' : ''}` : 'Not muted' }),
    el('dt', { text: 'Faction' }), el('dd', { text: `${f.name || ''} [${f.short || ''}]${f.start ? ' · starts in ' + f.start : ''}` }));
  const bans = (a.bans || []).map((b) => el('tr', null, el('td', { text: b.active ? 'In force' : b.lifted ? 'Lifted' : 'Ended' }),
    el('td', { text: b.expires ? fmtWhen(b.expires) : 'Permanent' }), el('td', { text: b.reason }), el('td', { text: `${b.by}, ${fmtWhen(b.created)}` }),
    el('td', { text: b.lifted ? `${b.liftedBy}, ${fmtWhen(b.lifted)}` : '' }), el('td', null, b.canLift ? btn('Lift', () => actUnban({ id: b.id, name: a.name, kind: 'account' })) : null)));
  const sis = (a.signins || []).map((s) => el('tr', null, el('td', { text: fmtWhen(s.time) }), el('td', { text: s.how }),
    el('td', null, el('span', { class: 'pill ' + (s.ok ? 'good' : 'bad'), text: s.ok ? 'OK' : 'Failed' })),
    el('td', { class: 'mono' }, s.ip ? el('a', { href: '#', text: s.ip, title: 'Every sign-in from this address', onclick: (e) => { e.preventDefault(); send({ t: 'admin_signins', ip: s.ip }); } }) : '')));
  const root = el('div', { class: 'adm-stack' }, el('div', { class: 'adm-bar' }, back),
    el('div', { class: 'panel adm-panel adm-account' },
      el('div', { class: 'adm-account-head' }, avatar(a.name, nameColor(a.name)), el('div', null, el('h2', null, who(a.name, a.role)), el('div', { class: 'muted', text: f.name || '' }))),
      facts, actions.length ? el('div', { class: 'adm-actions wrap' }, ...actions) : el('p', { class: 'muted', text: 'You can’t act on this account (yourself, or staff of your rank or higher).' })),
    panel('Bans', table(['', 'Until', 'Reason', 'By', 'Lifted', ''], bans, 'Never banned.')),
    panel('Sign-ins (newest first)', table(['When', 'How', '', 'Address'], sis, 'No sign-ins recorded.')));
  if (A.signins && A.signins.ip) {
    const rows = (A.signins.signins || []).map((s) => el('tr', null, el('td', { text: fmtWhen(s.time) }), el('td', null, el('a', { href: '#', text: s.name, onclick: (e) => { e.preventDefault(); openAccount(s.name); } })),
      el('td', { text: s.how }), el('td', null, el('span', { class: 'pill ' + (s.ok ? 'good' : 'bad'), text: s.ok ? 'OK' : 'Failed' }))));
    root.append(panel(`Every sign-in from ${A.signins.ip}`, el('div', { class: 'adm-bar' }, btn('Ban this address…', () => actIpBanAddress(A.signins.ip), 'danger')),
      table(['When', 'Account', 'How', ''], rows, 'None.')));
  }
  return root;
}
async function actIpBanAddress(ip) {
  const f = await admForm(`Ban ${ip}`, 'Every connection from it is refused.', [
    { name: 'minutes', label: 'For', type: 'select', options: lengthOptions(), value: '1440' },
    { name: 'reason', label: 'Reason (required)', placeholder: 'Why' }, { name: 'note', label: 'Note for staff', placeholder: 'Optional' }], 'Ban address', true);
  if (f) send({ t: 'admin_ipban', target: ip, minutes: Number(f.minutes), reason: f.reason, note: f.note });
}

function viewRooms() {
  const r = A.rooms;
  if (!r) return el('div', { class: 'adm-empty', text: 'Loading…' });
  if (!r.rooms.length) return el('div', { class: 'adm-stack' }, panel('Sessions', el('div', { class: 'adm-empty', text: 'No sessions right now.' })));
  return el('div', { class: 'adm-stack' }, ...r.rooms.map((x) => panel(null,
    el('div', { class: 'adm-room-head' },
      el('div', null, el('h2', { text: x.name }), el('div', { class: 'muted', text: `Hosted by ${x.host} · app ${x.app || '?'} · ${x.save || 'no save yet'}` })),
      el('div', { class: 'spacer' }),
      el('span', { class: 'pill ' + (x.started ? 'good' : ''), text: x.started ? 'Playing for ' + ago(x.startedAt).replace(' ago', '') : 'In the lobby' }),
      x.locked ? el('span', { class: 'pill', text: 'Password' }) : null,
      el('span', { class: 'pill ' + (x.reachable ? 'good' : 'warn'), title: x.reachWhy, text: x.reachable ? 'Reachable' : 'Not reachable' }),
      btn('Close session…', () => actCloseRoom(x), 'danger')),
    x.desc ? el('p', { class: 'muted', text: x.desc }) : null,
    table(['Slot', 'Player', 'Faction', ''], x.players.map((p) => el('tr', { class: p.online ? '' : 'dim' },
      el('td', { text: String(p.slot) }), el('td', null, el('a', { href: '#', text: p.name, onclick: (e) => { e.preventDefault(); openAccount(p.name); } }),
        p.slot === 1 ? el('span', { class: 'pill accent', text: 'Host' }) : null, !p.online ? el('span', { class: 'pill', text: 'Offline' }) : null,
        p.removed ? el('span', { class: 'pill bad', text: 'Removed' }) : null),
      el('td', { text: p.faction }),
      el('td', null, p.slot !== 1 && !p.removed ? btn('Remove…', () => actRoomKick(x, p)) : null))), 'No players.'))));
}

function viewBans() {
  const b = A.bans;
  const root = el('div', { class: 'adm-stack' });
  const all = el('input', { type: 'checkbox', checked: A.bansAll, onchange: () => { A.bansAll = all.checked; refreshSub(); } });
  root.append(el('div', { class: 'adm-bar' },
    btn('Ban an account…', async () => { const f = await admForm('Ban an account', '', [{ name: 'name', label: 'Account name' }], 'Next'); if (f && f.name.trim()) actBan(f.name.trim()); }, 'danger'),
    btn('Ban an address…', () => actIpBan(null), 'danger'),
    el('div', { class: 'spacer' }), el('label', { class: 'check' }, all, el('span', { text: 'Show ended bans too' }))));
  if (!b) { root.append(el('div', { class: 'adm-empty', text: 'Loading…' })); return root; }
  const rows = b.bans.map((x) => el('tr', { class: x.active ? '' : 'dim' },
    el('td', null, el('span', { class: 'pill ' + (x.kind === 'ip' ? 'warn' : 'bad'), text: x.kind === 'ip' ? 'Address' : 'Account' })),
    el('td', { class: x.kind === 'ip' ? 'mono' : '' }, x.kind === 'account' ? el('a', { href: '#', text: x.name, onclick: (e) => { e.preventDefault(); openAccount(x.name); } }) : x.name),
    el('td', { text: x.kind === 'ip' ? x.note : '' }),
    el('td', { text: x.reason }), el('td', { text: x.expires ? fmtWhen(x.expires) : 'Permanent' }),
    el('td', { text: `${x.by}, ${fmtWhen(x.created)}` }),
    el('td', { text: x.active ? 'In force' : x.lifted ? `Lifted by ${x.liftedBy}` : 'Ended' }),
    el('td', null, x.canLift ? btn('Lift', () => actUnban(x)) : null)));
  root.append(panel(`Bans in force: ${b.bans.filter((x) => x.active).length}`, table(['Kind', 'Who', 'Note', 'Reason', 'Until', 'By', 'State', ''], rows, 'No bans.')));
  return root;
}

function viewAudit() {
  const rows = A.audit.map((x) => el('tr', { class: x.ok ? '' : 'bad-row' },
    el('td', { text: fmtWhen(x.time) }), el('td', null, who(x.actor, x.role)), el('td', { text: x.action }), el('td', { text: x.target }),
    el('td', { text: x.detail }), el('td', { class: 'mono', text: x.ip }),
    el('td', null, el('span', { class: 'pill ' + (x.ok ? 'good' : 'bad'), text: x.ok ? 'Done' : 'Refused' }))));
  const more = !A.auditDone && A.audit.length ? btn('Older entries', () => send({ t: 'admin_audit', before: A.audit[A.audit.length - 1].id })) : null;
  return el('div', { class: 'adm-stack' }, panel(isAdmin() ? 'Audit log: every staff action and every refused admin request' : 'Audit log: your own actions',
    table(['When', 'Who', 'Action', 'Target', 'Details', 'Address', ''], rows, 'No entries yet.'), more ? el('div', { class: 'adm-pager' }, more) : null));
}

const WHEN = [['now', 'Now, wherever players are in the app'], ['after', 'After sign-in (once per PC)'], ['before', 'Before sign-in (on the sign-in screen)']];
function viewNotices() {
  const n = A.notices;
  if (!n) return el('div', { class: 'adm-empty', text: 'Loading…' });
  const root = el('div', { class: 'adm-stack' });

  const blockText = el('textarea', { rows: 3, maxlength: 1000, placeholder: 'What players see: on the sign-in screen, and when they are signed out' });
  blockText.value = n.closedText || '';
  root.append(panel('Sign-ins', el('p', { class: n.closed ? 'warn' : 'muted', text: n.closed
      ? 'Closed: nobody but staff can sign in, and players were signed out with the message below.'
      : 'Open. Closing them signs out everyone online who isn’t staff, and refuses new sign-ins, with your message.' }),
    blockText,
    el('div', { class: 'adm-actions' },
      n.closed ? btn('Save message', () => send({ t: 'admin_signin_block', on: true, text: blockText.value.trim() }), 'ghost') : null,
      n.closed ? btn('Open sign-ins', () => send({ t: 'admin_signin_block', on: false, text: '' }), 'primary')
        : btn('Close sign-ins', async () => {
          if (!blockText.value.trim()) { toast('Admin', 'Write the message players see first.', 'bad', 6000); return; }
          if (await ask('Close sign-ins?', `Everyone online who isn’t staff is signed out now and sees:\n\n${blockText.value.trim()}`, 'Close sign-ins'))
            send({ t: 'admin_signin_block', on: true, text: blockText.value.trim() });
        }, 'danger'))));

  const title = el('input', { type: 'text', maxlength: 80, placeholder: 'Title' });
  const text = el('textarea', { rows: 3, maxlength: 1000, placeholder: 'The notice' });
  const when = el('select', null, ...WHEN.map(([v, l]) => el('option', { value: v, text: l })));
  root.append(panel('New notice', title, text, when, el('div', { class: 'adm-actions' }, btn('Send', async () => {
    if (!text.value.trim()) return;
    const label = WHEN.find(([v]) => v === when.value)[1];
    if (await ask('Send this notice?', `${title.value.trim() || 'Notice'}\n\n${text.value.trim()}\n\nShown: ${label}`, 'Send'))
      send({ t: 'admin_notice_add', title: title.value.trim(), text: text.value.trim(), when: when.value });
  }, 'primary'))));

  root.append(panel('Notices kept', table(['Shown', 'Title', 'Text', 'By', ''], (n.items || []).map((x) => el('tr', null,
    el('td', { text: x.when === 'before' ? 'Before sign-in' : 'After sign-in' }), el('td', { text: x.title }), el('td', { text: x.text }),
    el('td', { text: `${x.by}, ${ago(x.created)}` }), el('td', null, btn('Remove', () => send({ t: 'admin_notice_remove', id: x.id }), 'danger')))),'None. Notices sent "now" are not kept.')));
  return root;
}

function totalTiles(sv) {
  const since = sv && sv.totalsSince ? 'since ' + fmtWhen(new Date(sv.totalsSince * 1000).toISOString()) : '';
  return [
    tile('Sessions ever', sv ? (sv.totalHosted || 0) : '…', sv ? `${sv.totalStarted || 0} started, ${since}` : ''),
    tile('Play time', sv ? fmtDur(sv.totalSessionSec || 0) : '…', sv ? `${fmtDur(sv.totalPlayerSec || 0)} player time, ${since}` : ''),
  ];
}

function viewServer() {
  const s = A.server;
  if (!s) return el('div', { class: 'adm-empty', text: 'Loading…' });
  const root = el('div', { class: 'adm-stack' });
  root.append(el('div', { class: 'adm-tiles' },
    tile('Up for', fmtDur(s.uptimeSec), 'since ' + fmtWhen(s.started)),
    tile('Online', s.online, `${s.connections} of ${s.maxClients} connections`),
    tile('Sessions', s.sessions, `${s.playing} playing`),
    tile('Traffic', fmtBytes(s.bytesIn + s.bytesOut), `${fmtBytes(s.bytesIn)} in, ${fmtBytes(s.bytesOut)} out`),
    tile('Memory', s.memoryMb + ' MB', `${s.gcMb} MB managed, ${s.threads} threads`),
    tile('Bans', s.bansAccount + s.bansIp, `${s.bansAccount} accounts, ${s.bansIp} addresses`),
    ...totalTiles(s)));
  root.append(panel('Server', el('dl', { class: 'pv-facts' },
    el('dt', { text: 'Name' }), el('dd', { text: s.name }),
    el('dt', { text: 'Version' }), el('dd', { text: `${s.app} (protocol ${s.proto})` }),
    el('dt', { text: 'Accounts' }), el('dd', { text: `${s.accounts} (${plural(s.admins, 'admin')}, ${plural(s.moderators, 'moderator')}, ${plural(s.testers || 0, 'tester')})` }),
    el('dt', { text: 'Since start' }), el('dd', { text: `${s.signIns} sign-ins, ${s.signInFails} failed, ${s.registrations} new accounts, ${s.chats} chat lines, ${s.msgsIn} messages in, ${s.msgsOut} out` }),
    s.dbBytes != null ? el('dt', { text: 'Database' }) : null, s.dbBytes != null ? el('dd', { text: fmtBytes(s.dbBytes) + (s.lastBackup ? ', backed up ' + ago(s.lastBackup) : ', no backup yet') }) : null,
    el('dt', { text: 'Apps online' }), el('dd', { text: (s.apps || []).map((x) => `${x.app}: ${x.count}`).join(', ') || '—' }))));
  if (can('broadcast')) {
    const text = el('textarea', { rows: 2, maxlength: 300, placeholder: 'Shown to everyone online, as a notice and in the Global chat' });
    root.append(panel('Announcement', text, el('div', { class: 'adm-actions' }, btn('Send to everyone', async () => {
      if (text.value.trim() && await ask('Send this announcement?', text.value.trim(), 'Send')) send({ t: 'admin_broadcast', text: text.value.trim() });
    }, 'primary'))));
  }
  if (can('backup')) root.append(panel('Database', el('p', { class: 'muted', text: 'The master backs up its database at start and every 24 hours, and keeps the newest 10.' }),
    el('div', { class: 'adm-actions' }, btn('Back up now', () => send({ t: 'admin_backup' }), 'primary'))));
  return root;
}
