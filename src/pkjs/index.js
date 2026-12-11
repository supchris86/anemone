// Anemone, phone side: a Jellyfin remote for Pebble.
//
// Works with anyone's own Jellyfin server. The settings page (built in below, so nothing is hosted anywhere) asks for
// the server address and a Jellyfin username and password. The phone signs in once with Jellyfin's
// /Users/AuthenticateByName and keeps only the access token Jellyfin hands back (never the password). It then lists
// the players on that server the user can control (Jellyfin Media Player on a PC, Jellyfin Web, Android TV, phones,
// and so on) and sends them playback, volume and navigation commands from the watch. Every request carries the token
// in Jellyfin's standard "Authorization: MediaBrowser ..." header.

var VERSION = '1.0.1';
var LIST_POLL_MS = 5000;     // the players list, while it is on screen
var PLAYER_POLL_MS = 2000;   // the player being controlled
var TICKS = 10000000;        // Jellyfin times are in 100-nanosecond ticks

var CMD = { LIST: 1, OPEN: 2, CLOSE: 3, PLAYPAUSE: 10, STOP: 11, NEXT: 12, PREV: 13, SEEK: 14,
  VOLUP: 20, VOLDOWN: 21, MUTE: 22, UP: 30, DOWN: 31, LEFT: 32, RIGHT: 33, SELECT: 34, BACK: 35, HOME: 36, OSD: 37 };

// ---------------------------------------------------------------------------------------------------------------
// Settings kept on the phone
// ---------------------------------------------------------------------------------------------------------------

function get(k, d) { var v = localStorage.getItem('an-' + k); return v === null ? d : v; }
function put(k, v) { if (v === null || v === undefined) localStorage.removeItem('an-' + k); else localStorage.setItem('an-' + k, String(v)); }

function deviceId() {
  var id = get('device', '');
  if (!id) {
    for (var i = 0; i < 24; i++) id += 'abcdefghijklmnopqrstuvwxyz0123456789'.charAt(Math.floor(Math.random() * 36));
    put('device', id);
  }
  return id;
}
function steps() { return { back: +get('back', 10) || 10, fwd: +get('fwd', 30) || 30 }; }

// "Authorization: MediaBrowser Client=..., Device=..., DeviceId=..., Version=..., Token=..." (Jellyfin's own scheme)
function authHeader(token) {
  var q = function (s) { return '"' + String(s).replace(/["\\,]/g, ' ') + '"'; };
  return 'MediaBrowser Client=' + q('Anemone') + ', Device=' + q('Pebble') + ', DeviceId=' + q(deviceId()) +
    ', Version=' + q(VERSION) + (token ? ', Token=' + q(token) : '');
}

function normalizeServer(s) {
  s = String(s || '').trim().replace(/\/+$/, '');
  if (s && !/^https?:\/\//i.test(s)) s = 'http://' + s;
  return s;
}

// ---------------------------------------------------------------------------------------------------------------
// Jellyfin
// ---------------------------------------------------------------------------------------------------------------

function jf(method, path, body, token) {
  return new Promise(function (resolve, reject) {
    var server = get('server', '');
    if (!server) { var e0 = new Error('not-set-up'); e0.status = 0; return reject(e0); }
    var xhr = new XMLHttpRequest();
    xhr.open(method, server + path, true);
    xhr.timeout = 12000;
    xhr.setRequestHeader('Authorization', authHeader(token === undefined ? get('token', '') : token));
    xhr.setRequestHeader('Accept', 'application/json');
    if (body) xhr.setRequestHeader('Content-Type', 'application/json');
    xhr.onload = function () {
      if (xhr.status === 401 || xhr.status === 403) { var e1 = new Error('signed-out'); e1.status = xhr.status; return reject(e1); }
      if (xhr.status < 200 || xhr.status >= 300) { var e2 = new Error('HTTP ' + xhr.status); e2.status = xhr.status; return reject(e2); }
      var data = null;
      try { data = xhr.responseText ? JSON.parse(xhr.responseText) : null; } catch (err) {}
      resolve(data);
    };
    xhr.onerror = function () { reject(new Error('offline')); };
    xhr.ontimeout = function () { reject(new Error('offline')); };
    xhr.send(body ? JSON.stringify(body) : null);
  });
}

function signIn(server, username, password) {
  put('server', normalizeServer(server));
  return jf('POST', '/Users/AuthenticateByName', { Username: username, Pw: password || '' }, '').then(function (r) {
    if (!r || !r.AccessToken || !r.User) throw new Error('bad-answer');
    put('token', r.AccessToken);
    put('user', r.User.Id);
    put('username', r.User.Name || username);
    put('servername', (r.ServerName || (r.SessionInfo && r.SessionInfo.ServerName)) || '');
  });
}

function signOut() {
  var had = get('token', '');
  var done = function () { put('token', null); put('user', null); };
  if (!had) return Promise.resolve(done());
  return jf('POST', '/Sessions/Logout', null, had).then(done, done);
}

// What kind of player a session is, for the watch's drawing: 0 computer, 1 TV, 2 phone, 3 tablet, 4 browser, 5 speaker
function kindOf(s) {
  var t = ((s.Client || '') + ' ' + (s.DeviceName || '')).toLowerCase();
  if (/finamp|feishin|sonixd|jellyamp|music|speaker|sonos|echo|audio/.test(t)) return 5;
  if (/ipad|tablet|tab\b/.test(t)) return 3;
  if (/android tv|androidtv|\btv\b|roku|kodi|fire|shield|tizen|webos|apple tv|tvos|xbox|playstation/.test(t)) return 1;
  if (/web|chrome|firefox|safari|edge|browser/.test(t)) return 4;
  if (/iphone|ios|android|mobile|swiftfin|findroid|phone/.test(t)) return 2;
  return 0;
}

function nowText(item) {
  if (!item) return '';
  if (item.SeriesName) return item.SeriesName;
  if (item.Album && item.Artists && item.Artists.length) return item.Artists[0];
  return item.Name || '';
}
function subText(item) {
  if (!item) return '';
  if (item.SeriesName) {
    var se = (item.ParentIndexNumber != null ? 'S' + item.ParentIndexNumber : '') + (item.IndexNumber != null ? ':E' + item.IndexNumber : '');
    return (se ? se + ' ' : '') + (item.Name || '');
  }
  if (item.Album) return item.Album;
  if (item.ProductionYear) return String(item.ProductionYear);
  return item.Type || '';
}
function titleText(item) {
  if (!item) return '';
  if (item.SeriesName) return item.SeriesName;
  return item.Name || '';
}

var players = [];          // the controllable sessions, in the order the watch shows them
var openKey = '';          // the player on the watch's remote screen
var lastFetch = 0;

function key(s) { return String(s.Id || '').slice(0, 12); }

function fetchPlayers() {
  var uid = get('user', '');
  return jf('GET', '/Sessions?ControllableByUserId=' + encodeURIComponent(uid) + '&ActiveWithinSeconds=960').then(function (list) {
    lastFetch = Date.now();
    var mine = deviceId();
    players = (list || []).filter(function (s) { return s.SupportsRemoteControl !== false && s.DeviceId !== mine; });
    players.sort(function (a, b) {
      var pa = a.NowPlayingItem ? 0 : 1, pb = b.NowPlayingItem ? 0 : 1;
      return pa - pb || String(a.DeviceName || '').localeCompare(String(b.DeviceName || ''));
    });
    return players;
  });
}

function find(k) { for (var i = 0; i < players.length; i++) if (key(players[i]) === k) return players[i]; return null; }

// Where playback is now: the last position Jellyfin reported, moved on by the time since, while it plays.
function positionTicks(s) {
  var ps = s.PlayState || {};
  var p = ps.PositionTicks || 0;
  if (s.NowPlayingItem && !ps.IsPaused) p += (Date.now() - lastFetch) * 10000;
  return p;
}

// ---------------------------------------------------------------------------------------------------------------
// Messages to the watch
// ---------------------------------------------------------------------------------------------------------------

// Trims text to fit the watch's buffers, which count UTF-8 bytes (not characters) and need room for the final NUL.
// Cutting by characters let a song like "Don\u2019t Stop Me Now" be cut in the middle of the \u2019, and Pebble draws
// nothing at all for text that ends in half a character.
function utf8Len(c, next) {
  if (c < 0x80) return 1;
  if (c < 0x800) return 2;
  if (c >= 0xD800 && c <= 0xDBFF && next >= 0xDC00 && next <= 0xDFFF) return 4;   // a pair: an emoji and the like
  return 3;
}
function clip(s, size) {
  s = String(s == null ? '' : s).replace(/[\t\r\n]+/g, ' ').trim();
  var max = size - 1, used = 0, i = 0, cut = -1;
  while (i < s.length) {
    var n = utf8Len(s.charCodeAt(i), s.charCodeAt(i + 1)), w = n === 4 ? 2 : 1;
    if (cut < 0 && used + n > max - 3) cut = i;                       // where the text stops if an ellipsis is needed
    if (used + n > max) return s.slice(0, cut) .replace(/\s+$/, '') + '\u2026';
    used += n; i += w;
  }
  return s;
}

var queue = [], sending = false;
function send(d) { queue.push(d); pump(); }
function pump() {
  if (sending || !queue.length) return;
  sending = true;
  var msg = queue[0], tries = 0;
  (function go() {
    Pebble.sendAppMessage(msg, function () { queue.shift(); sending = false; pump(); }, function () {
      if (++tries < 3) return setTimeout(go, 300 * tries);
      queue.shift(); sending = false; pump();
    });
  })();
}

function status(code, text) { send({ STATUS: code, TEXT: clip(text, 112) }); }

var lastList = '';
function sendList(force) {
  var lines = players.slice(0, 8).map(function (s) {
    var item = s.NowPlayingItem;
    var playing = item ? ((s.PlayState || {}).IsPaused ? 2 : 1) : 0;
    return [key(s), clip(s.DeviceName || s.Client || 'Player', 24), clip(s.Client || '', 24),
      clip(item ? titleText(item) : '', 40), kindOf(s), playing].join('\t');
  });
  var text = lines.join('\n');
  if (!force && text === lastList) return;
  lastList = text;
  send({ KIND: 1, COUNT: lines.length, TEXT: text || ' ' });
}

var lastNow = '';
function sendNow(force) {
  var s = find(openKey);
  if (!s) { if (openKey) send({ KIND: 2, KEY: openKey, STATE: -1, TITLE: 'Player went away', SUB: '' }); lastNow = ''; return; }
  var item = s.NowPlayingItem, ps = s.PlayState || {};
  var state = item ? (ps.IsPaused ? 2 : 1) : 0;
  var pos = Math.round(positionTicks(s) / TICKS), dur = item && item.RunTimeTicks ? Math.round(item.RunTimeTicks / TICKS) : 0;
  var vol = ps.VolumeLevel != null ? ps.VolumeLevel : -1;
  var flags = (ps.IsMuted ? 1 : 0) | (ps.CanSeek ? 2 : 0);
  var title = item ? titleText(item) : (s.DeviceName || 'Player');
  var sub = item ? subText(item) : 'Nothing playing on ' + (s.Client || 'this player');
  // Positions drift by a second or two between polls; only resend when something a person would notice changed.
  var sig = [openKey, state, title, sub, dur, vol, flags, Math.round(pos / 5)].join('|');
  if (!force && sig === lastNow) return;
  lastNow = sig;
  send({ KIND: 2, KEY: openKey, TITLE: clip(title, 64), SUB: clip(sub, 64), STATE: state, POS: pos, DUR: dur, VOL: vol, FLAGS: flags });
}

function sendSteps() { var st = steps(); send({ KIND: 3, ARG: st.back, DUR: st.fwd }); }

function failed(err) {
  if (!err) return;
  if (err.message === 'not-set-up') status(1, 'Open Anemone\u2019s settings in the Pebble app to connect your Jellyfin server.');
  else if (err.message === 'signed-out') status(1, 'Jellyfin signed this watch out. Sign in again in settings.');
  else if (err.message === 'offline') status(2, 'Can\u2019t reach ' + get('server', 'your Jellyfin server').replace(/^https?:\/\//, '') + '.');
  else status(2, 'Jellyfin answered ' + err.message + '.');
}

function refresh(force) {
  if (!get('token', '')) { failed(new Error(get('server', '') ? 'signed-out' : 'not-set-up')); return Promise.resolve(); }
  return fetchPlayers().then(function () {
    status(0, get('servername', '') || '');
    sendList(force);
    if (openKey) sendNow(force);
  }).catch(failed);
}

var timer = null;
function schedule() {
  clearTimeout(timer);
  timer = setTimeout(function () { refresh(false).then(schedule, schedule); }, openKey ? PLAYER_POLL_MS : LIST_POLL_MS);
}

// ---------------------------------------------------------------------------------------------------------------
// Commands from the watch
// ---------------------------------------------------------------------------------------------------------------

var PLAYSTATE = {}; PLAYSTATE[CMD.PLAYPAUSE] = 'PlayPause'; PLAYSTATE[CMD.STOP] = 'Stop'; PLAYSTATE[CMD.NEXT] = 'NextTrack'; PLAYSTATE[CMD.PREV] = 'PreviousTrack';
var GENERAL = {}; GENERAL[CMD.VOLUP] = 'VolumeUp'; GENERAL[CMD.VOLDOWN] = 'VolumeDown'; GENERAL[CMD.MUTE] = 'ToggleMute';
GENERAL[CMD.UP] = 'MoveUp'; GENERAL[CMD.DOWN] = 'MoveDown'; GENERAL[CMD.LEFT] = 'MoveLeft'; GENERAL[CMD.RIGHT] = 'MoveRight';
GENERAL[CMD.SELECT] = 'Select'; GENERAL[CMD.BACK] = 'Back'; GENERAL[CMD.HOME] = 'GoHome'; GENERAL[CMD.OSD] = 'ToggleOsd';

function command(cmd, k, arg) {
  var s = find(k || openKey);
  if (!s) return Promise.reject(new Error('no-player'));
  var id = encodeURIComponent(s.Id);
  if (PLAYSTATE[cmd]) return jf('POST', '/Sessions/' + id + '/Playing/' + PLAYSTATE[cmd]);
  if (GENERAL[cmd]) return jf('POST', '/Sessions/' + id + '/Command/' + GENERAL[cmd]);
  if (cmd === CMD.SEEK) {
    var st = steps(), secs = arg < 0 ? -st.back * -arg : st.fwd * arg;
    var dur = s.NowPlayingItem && s.NowPlayingItem.RunTimeTicks || 0;
    var to = Math.max(0, positionTicks(s) + secs * TICKS);
    if (dur) to = Math.min(to, dur - TICKS);
    return jf('POST', '/Sessions/' + id + '/Playing/Seek?seekPositionTicks=' + Math.round(to));
  }
  return Promise.resolve();
}

function handle(p) {
  var k = p.KEY ? String(p.KEY) : '';
  switch (p.CMD) {
    case CMD.LIST: openKey = ''; return refresh(true).then(schedule, schedule);
    case CMD.OPEN: openKey = k; lastNow = ''; sendSteps(); sendNow(true); return refresh(true).then(schedule, schedule);
    case CMD.CLOSE: openKey = ''; schedule(); return Promise.resolve();
    default:
      return command(p.CMD, k, p.ARG).then(function () {
        // Let the player act on it, then show what it did.
        setTimeout(function () { refresh(false); }, 400);
      }).catch(failed);
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Settings page: built here and opened as a data: page, so it works for any server with nothing to host
// ---------------------------------------------------------------------------------------------------------------

function settingsPage() {
  var st = steps(), signed = !!get('token', '');
  var esc = function (s) { return String(s || '').replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/"/g, '&quot;'); };
  var opt = function (v, cur) { return '<option value="' + v + '"' + (+cur === v ? ' selected' : '') + '>' + v + ' seconds</option>'; };
  return '<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">' +
    '<title>Anemone</title><style>' +
    'body{margin:0;font:16px/1.45 -apple-system,Roboto,"Segoe UI",sans-serif;background:#101018;color:#eceaf3}' +
    'header{padding:26px 20px 18px;background:linear-gradient(135deg,#6b2fa0,#1f7fbf);text-align:center}' +
    'h1{margin:6px 0 0;font-size:26px;letter-spacing:.5px}header p{margin:4px 0 0;opacity:.85;font-size:14px}' +
    'main{padding:18px 18px 40px;max-width:520px;margin:0 auto}' +
    '.card{background:#1b1a26;border:1px solid #2c2a3d;border-radius:14px;padding:16px;margin-bottom:16px}' +
    'h2{margin:0 0 10px;font-size:15px;text-transform:uppercase;letter-spacing:.08em;color:#b79cff}' +
    'label{display:block;font-size:13px;color:#aaa6bd;margin:12px 0 4px}' +
    'input,select{width:100%;box-sizing:border-box;padding:12px;border-radius:10px;border:1px solid #3a3750;background:#12111a;color:#fff;font-size:16px}' +
    'button{width:100%;padding:14px;border:0;border-radius:12px;font-size:17px;font-weight:600;margin-top:14px;color:#fff;background:linear-gradient(135deg,#8a3fd1,#1f8fd6)}' +
    'button.ghost{background:none;border:1px solid #4a4566;color:#d6cff0}' +
    '.note{font-size:13px;color:#9d98b4;margin-top:10px}.ok{color:#7ee0a8}</style></head><body>' +
    '<header><svg width="64" height="64" viewBox="0 0 64 64"><g fill="none" stroke="#fff" stroke-width="3" stroke-linecap="round">' +
    '<path d="M22 44c-6-6-10-16-6-24M28 42c-3-8-4-18 0-26M36 42c3-8 4-18 0-26M42 44c6-6 10-16 6-24"/></g>' +
    '<ellipse cx="32" cy="48" rx="16" ry="8" fill="#fff"/><circle cx="16" cy="20" r="3" fill="#fff"/><circle cx="28" cy="16" r="3" fill="#fff"/>' +
    '<circle cx="36" cy="16" r="3" fill="#fff"/><circle cx="48" cy="20" r="3" fill="#fff"/></svg>' +
    '<h1>Anemone</h1><p>A Jellyfin remote for Pebble</p></header><main>' +
    '<div class="card"><h2>Your Jellyfin server</h2>' +
    (signed ? '<p class="ok">Signed in as ' + esc(get('username', '')) + ' on ' + esc(get('servername', '') || get('server', '')) + '.</p>' : '') +
    '<label for="s">Server address</label><input id="s" type="url" inputmode="url" autocapitalize="off" autocorrect="off" placeholder="http://192.168.1.20:8096" value="' + esc(get('server', '')) + '">' +
    '<label for="u">Username</label><input id="u" autocapitalize="off" autocorrect="off" value="' + esc(get('username', '')) + '">' +
    '<label for="p">Password</label><input id="p" type="password" placeholder="' + (signed ? 'Only to sign in again' : '') + '">' +
    '<p class="note">Anemone signs in once and keeps only the token Jellyfin gives it, on your phone. Your password is not stored. ' +
    'Use the address you open Jellyfin with in a browser; include the port (usually 8096).</p></div>' +
    '<div class="card"><h2>Skipping</h2>' +
    '<label for="b">Back (UP in Playback)</label><select id="b">' + [5, 10, 15, 30, 60].map(function (v) { return opt(v, st.back); }).join('') + '</select>' +
    '<label for="f">Forward (DOWN in Playback)</label><select id="f">' + [10, 15, 30, 60, 120].map(function (v) { return opt(v, st.fwd); }).join('') + '</select></div>' +
    '<button id="save">' + (signed ? 'Save' : 'Connect') + '</button>' +
    (signed ? '<button class="ghost" id="out">Sign out</button>' : '') +
    '<script>function done(o){location.href="pebblejs://close#"+encodeURIComponent(JSON.stringify(o));}' +
    'document.getElementById("save").onclick=function(){done({server:document.getElementById("s").value,username:document.getElementById("u").value,' +
    'password:document.getElementById("p").value,back:+document.getElementById("b").value,fwd:+document.getElementById("f").value});};' +
    'var o=document.getElementById("out");if(o)o.onclick=function(){done({signout:true});};</script></main></body></html>';
}

// ---------------------------------------------------------------------------------------------------------------
// Pebble events
// ---------------------------------------------------------------------------------------------------------------

Pebble.addEventListener('ready', function () {
  sendSteps();
  refresh(true).then(schedule, schedule);
});

Pebble.addEventListener('appmessage', function (e) {
  var p = e.payload || {};
  if (p.CMD) handle(p);
});

Pebble.addEventListener('showConfiguration', function () {
  Pebble.openURL('data:text/html;charset=utf-8,' + encodeURIComponent(settingsPage()));
});

Pebble.addEventListener('webviewclosed', function (e) {
  if (!e || !e.response) return;
  var r;
  try { r = JSON.parse(decodeURIComponent(e.response)); } catch (err) { try { r = JSON.parse(e.response); } catch (err2) { return; } }
  if (r.signout) { signOut().then(function () { players = []; openKey = ''; sendList(true); failed(new Error('not-set-up')); }); return; }
  if (r.back) put('back', r.back);
  if (r.fwd) put('fwd', r.fwd);
  sendSteps();
  var server = normalizeServer(r.server);
  var changed = server !== get('server', '') || (r.username && r.username !== get('username', ''));
  if (r.password || changed || !get('token', '')) {
    if (!server || !r.username) { status(1, 'Enter your server address and Jellyfin username in settings.'); return; }
    status(3, 'Signing in to Jellyfin\u2026');
    signIn(server, r.username, r.password).then(function () { return refresh(true); }, function (err) {
      put('token', null);
      if (err.message === 'signed-out') status(1, 'Jellyfin didn\u2019t accept that username and password.');
      else failed(err);
    });
  }
});

// For the tests: the same code without a Pebble.
if (typeof module !== 'undefined') module.exports = { handle: handle, refresh: refresh, signIn: signIn, kindOf: kindOf, settingsPage: settingsPage, CMD: CMD, _players: function () { return players; } };
