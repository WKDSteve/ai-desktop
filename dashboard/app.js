// The dashboard's script, served as its own file: the page's Content-Security-Policy allows scripts of this origin
// only, no inline script and no inline handler, and Trusted Types refuse any string turned into HTML.
// The texts and the language come from i18n.js (loaded first): t(key), LANG, LOCALE.
// The name the page shows for the program: "KI" in German, "ai" in English (the program itself is ai-desktop;
// that name stays in the file names, the installer and the repository).
const $ = (id) => document.getElementById(id);

// A new element with its class and its text (always text, never HTML: most of it comes from elsewhere).
function el(tag, className, text) {
  const node = document.createElement(tag);
  if (className) node.className = className;
  if (text !== undefined) node.textContent = text;
  return node;
}

// Writes a state line in the colour of a token of palette.css.
function say(node, text, color) {
  node.textContent = text;
  node.style.color = `var(--${color})`;
}

const APP_NAME = t('app_name');
document.title = APP_NAME + ' Dashboard';
$('app-title').replaceChildren('▸ ', ident(APP_NAME), ' Dashboard');
// The mark of the app (rule APP-11) is the favicon: the icon generator rewrites only that one inline copy.
$('app-icon').src = document.querySelector('link[rel="icon"]').href;
let currentDecisionTs = null;

// ---------------------------------------------------------------------------------------------------------------------
// The login (docs/JOBS.md, "Threat model"): the routes with an effect, and those that read jobs or settings, want a
// session token. The page gets one for the ticket in its address (#ticket=<hex>, or #job=<id>&ticket=<hex>), which
// ai-desktop puts into the addresses it opens and into the link on its console. The token is kept in localStorage,
// which belongs to this origin and port alone (a cookie would go to every port of 127.0.0.1); it is good until the
// server ends.
// ---------------------------------------------------------------------------------------------------------------------
const TOKEN_KEY = 'ai-desktop.session';
let sessionToken = null;
try {
  sessionToken = localStorage.getItem(TOKEN_KEY);
} catch (_) {
  // no storage (a private window that refuses it): the page works until it is reloaded
}

function setToken(token) {
  sessionToken = token;
  try {
    if (token) localStorage.setItem(TOKEN_KEY, token);
    else localStorage.removeItem(TOKEN_KEY);
  } catch (_) {
    // kept in memory only
  }
}

function showLogin(show) {
  $('login-banner').hidden = !show;
}

// Takes the ticket out of the address at once (it is used up, and the address stays in the history), then trades it
// for a token. Resolves to true when it got one; without a ticket at once to false.
function takeTicket() {
  const params = new URLSearchParams(location.hash.slice(1));
  const ticket = params.get('ticket');
  if (!ticket) return Promise.resolve(false);
  params.delete('ticket');
  const rest = params.toString();
  history.replaceState(null, '', location.pathname + location.search + (rest ? '#' + rest : ''));
  return fetch('/session', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ ticket }),
  })
    .then((res) => (res.ok ? res.json() : Promise.reject(res.status)))
    .then((data) => {
      setToken(data.token);
      showLogin(false);
      return true;
    })
    .catch(() => false);
}
let loginReady = takeTicket();

// fetch() with the session token, once a ticket of the address is traded; a 401 shows how to log in.
async function api(path, options = {}) {
  await loginReady;
  const headers = new Headers(options.headers || {});
  if (sessionToken) headers.set('Authorization', 'Bearer ' + sessionToken);
  const res = await fetch(path, { ...options, headers });
  if (res.status === 401) showLogin(true);
  return res;
}

// api() with JSON both ways; throws the error of the server, not a question.
async function call(method, path, body) {
  const res = await api(path, {
    method, headers: { 'Content-Type': 'application/json' }, body: body && JSON.stringify(body),
  });
  if (res.status === 204) return { runs: [] };  // a deleted scheduled run
  const data = await res.json().catch(() => ({}));
  if (!res.ok && (data.rule || data.status !== 'needs_confirmation')) {
    throw Object.assign(new Error(data.error?.message || 'HTTP ' + res.status), { http: res.status, rule: data.rule });
  }
  return data;
}

const COLORS = {
  // Who wrote a line, not how it went: the colours of the app, never those of ok/warn/bad.
  Planner:  'var(--secondary)',
  Executor: 'var(--accent)',
  human:    'var(--tertiary)',
  SYSTEM:   'var(--muted)',
};

// Names, identifiers and paths are not translated by a browser's page translation: `ident` marks one inside a
// text, `identNodes` fills the {placeholders} of a text of i18n.js with such marked values (the text itself stays
// translatable).
function ident(text) {
  const span = el('span');
  span.translate = false;
  span.textContent = String(text);
  return span;
}

function identNodes(key, values) {
  const nodes = [];
  t(key).split(/(\{\w+\})/).forEach((part) => {
    const name = /^\{(\w+)\}$/.exec(part);
    if (!name) {
      if (part) nodes.push(part);
    } else if (name[1] in values) {
      nodes.push(ident(values[name[1]]));
    } else {
      nodes.push(part);
    }
  });
  return nodes;
}

// A number inside a line of text, in digits of one width.
function figure(text) {
  const span = el('span', 'tnum', text);
  return span;
}

// Times, dates and the unit of a duration follow the language of the page (LOCALE of i18n.js: de-AT, en-GB). Both
// show 24 hours by themselves; the clock is not forced with hour12, which would override the locale. The formatters are
// made once, not per line.
const TIME_FORMAT = new Intl.DateTimeFormat(LOCALE, { hour: '2-digit', minute: '2-digit', second: '2-digit' });
const DATE_TIME_FORMAT = new Intl.DateTimeFormat(LOCALE, {
  year: 'numeric', month: '2-digit', day: '2-digit', hour: '2-digit', minute: '2-digit', second: '2-digit',
});

// A time of the event log. `Intl.DateTimeFormat#format` throws a RangeError on an invalid date, which would end the
// whole list at one damaged entry: such a line shows a dash. (`new Date(null)` is the epoch, so null counts as missing.)
function formatTs(value) {
  if (value == null || value === '') return '–';
  const date = new Date(value);
  return Number.isNaN(date.getTime()) ? '–' : DATE_TIME_FORMAT.format(date);
}
const MS_FORMAT = new Intl.NumberFormat(LOCALE, { style: 'unit', unit: 'millisecond', unitDisplay: 'short' });

function ts() {
  return TIME_FORMAT.format(new Date());
}

function appendLog(agent, message, color) {
  const log = $('log');
  const line = el('div', 'log-line');
  const c = color || COLORS[agent] || 'var(--secondary)';
  // Agent and message are foreign text (any local program may send an event): nodes and textContent only.
  const stamp = el('span', 'log-ts', ts());
  const who = el('span', 'log-agent');
  who.style.color = c;
  who.textContent = String(agent);
  who.translate = false; // the name of a sender is an identifier; the message beside it stays translatable
  const what = el('span', 'log-msg', String(message));
  line.append(stamp, who, what);
  $('log-empty').hidden = true;
  log.appendChild(line);
  log.scrollTop = log.scrollHeight;
}

function setAgent(name, message, dotClass) {
  const dot = $('dot-' + name);
  const msg = $('msg-' + name);
  if (dot) dot.className = 'dot ' + (dotClass || 'active');
  if (msg) msg.textContent = message;
}

function handleEvent(ev) {
  if (ev.type === 'agent_status') {
    setAgent(ev.agent, ev.message, 'active');
    appendLog(ev.agent, ev.message);
  }

  if (ev.type === 'decision_point') {
    currentDecisionTs = ev.ts;
    $('decision-text').textContent = ev.message;
    $('decision-banner').classList.add('visible');
    setAgent(ev.agent, t('waiting_decision'), 'waiting');
    appendLog('SYSTEM', '⚠ Decision Point: ' + ev.message, 'var(--bad)');
  }

  if (ev.type === 'decision_answer') {
    $('decision-banner').classList.remove('visible');
    setAgent('human', ev.message, 'active');
    appendLog('human', ev.message);
  }

  // A job came in or changed (its id is the message): a new one is selected, the shown one is read again.
  if (ev.type === 'job') {
    jobChanged(String(ev.message));
  }
  if (ev.type === 'schedule') loadSchedule();
}

function sendDecision(answer) {
  call('POST', '/decision', { id: currentDecisionTs, answer }).catch(console.error);
  $('decision-banner').classList.remove('visible');
  appendLog('human', t('decision_sent') + answer, 'var(--ok)');
}

// A badge of the card "System": idle (neutral) until its check, ok or err after it.
function setBadge(id, state) {
  $(id).className = `badge badge-${state}`;
}

// The state of the backends (it replaced a fixed "Model: simulation" line, misleading since /ask/stream is real).
// ✓ has a key (Ollama: always), ✗ has none, ⚠ its model listing failed: a key that is present but rejected (401)
// looked like a working one before. The errors come from /health (the last listing, cached on the server, no
// request to a provider) and from GET /models once the model field asked for it.
const BACKEND_NAMES = { ollama: 'Ollama', openai: 'OpenAI', anthropic: 'Anthropic', gemini: 'Gemini' };
let knownBackends = null;
let backendErrors = {};
let errorsFromList = false; // GET /models answered: its errors are newer than what /health read from the cache

// One line for a listing error: what to do about a rejected key, else the server's own text (keys already
// replaced by "<key>" there).
function backendErrorText(id, message) {
  const name = BACKEND_NAMES[id] || id;
  if (/HTTP 40[13]\b/.test(message)) return `${name}: ${t('key_rejected')}`;
  return `${name}: ${message.startsWith(`${id}: `) ? message.slice(id.length + 2) : message}`;
}

function failedBackends() {
  return Object.keys(BACKEND_NAMES).filter((id) => knownBackends[id] && typeof backendErrors[id] === 'string');
}

function renderBackends() {
  if (!knownBackends) return;
  const failures = failedBackends();
  const status = $('backends-status');
  status.replaceChildren();
  Object.keys(BACKEND_NAMES).forEach((id, i) => {
    const present = !!knownBackends[id];
    const failed = failures.includes(id);
    const part = el('span');
    part.translate = false;
    part.style.color = failed ? 'var(--warn)' : present ? 'var(--ok)' : 'var(--muted)';
    part.textContent = `${BACKEND_NAMES[id]} ${failed ? '⚠' : present ? '✓' : '✗'}`;
    if (i > 0) status.append('  ');
    status.append(part);
  });
  setBadge('backends-badge', failures.length ? 'warn' : 'ok');
  const detail = $('backends-errors');
  detail.replaceChildren(...failures.map((id) => {
    const line = el('div');
    line.translate = false;  // a backend's name and the server's own text
    line.textContent = backendErrorText(id, backendErrors[id]);
    return line;
  }));
  detail.hidden = failures.length === 0;
}

fetch('/health')
  .then((r) => r.json())
  .then((data) => {
    knownBackends = data.backends || {};
    if (!errorsFromList) backendErrors = data.catalog_errors || {};
    renderBackends();
  })
  .catch(() => {
    setBadge('backends-badge', 'err');
    $('backends-status').textContent = t('unreachable');
  });

// The suggestions of the model fields (GET /models), asked for on the first focus: opening the dashboard does not make
// the server list the providers. Without an answer the fields stay free text.
let presetsAsked = false;
function fillModelPresets() {
  if (presetsAsked) return;
  presetsAsked = true;
  fetch('/models')
    .then((r) => (r.ok ? r.json() : Promise.reject(r.status)))
    .then((data) => {
      const list = $('ask-model-presets');
      list.replaceChildren(...(data.models || []).map((m) => {
        const option = el('option');
        option.value = m.id;
        return option;
      }));
      // The list is fresh: its errors replace what /health had cached, and a backend that listed fine is fine.
      const errors = data.errors || {};
      backendErrors = errors;
      errorsFromList = true;
      renderBackends();
      const hint = $('ask-model-errors');
      const lines = Object.keys(errors).map((id) => backendErrorText(id, errors[id]));
      hint.textContent = lines.length ? `${t('model_list_incomplete')} ${lines.join(' · ')}` : '';
      hint.hidden = lines.length === 0;
    })
    .catch(() => {});
}
$('ask-model').addEventListener('focus', fillModelPresets);
$('job-model').addEventListener('focus', fillModelPresets);

// The objects of an event stream, its "data: <json>" lines parsed by hand (the same form as ai.nvim's providers/sse.lua).
// EventSource can neither send a POST body nor the session token. A line that is no JSON ("[DONE]") is passed over.
async function* streamObjects(body) {
  const reader = body.getReader();
  const decoder = new TextDecoder();
  let buffer = '';
  for (;;) {
    const { done, value } = await reader.read();
    if (done) return;
    buffer += decoder.decode(value, { stream: true });
    let nl;
    while ((nl = buffer.indexOf('\n')) !== -1) {
      const line = buffer.slice(0, nl);
      buffer = buffer.slice(nl + 1);
      if (!line.startsWith('data:')) continue;
      let object;
      try {
        object = JSON.parse(line.slice(5));
      } catch (_) {
        continue;
      }
      yield object;
    }
  }
}

// The Ask panel: POST /ask/stream.
let askAbort = null;

function setAskBusy(busy) {
  $('ask-send').disabled = busy;
  $('ask-stop').disabled = !busy;
}

// An error at its field: the field is aria-invalid and names the message by aria-describedby while it shows;
// the first field with an error gets the focus.
function setFieldError(fieldId, errorId, message) {
  const field = $(fieldId);
  const error = $(errorId);
  error.textContent = message || '';
  error.hidden = !message;
  if (message) {
    field.setAttribute('aria-invalid', 'true');
    field.setAttribute('aria-describedby', errorId);
  } else {
    field.removeAttribute('aria-invalid');
    field.removeAttribute('aria-describedby');
  }
}

$('ask-prompt').addEventListener('input', () => setFieldError('ask-prompt', 'ask-prompt-error', ''));

// The draft of the prompt: what is typed in the field and not sent survives a reload. Only this text is kept,
// in localStorage (this origin and port alone, as the token); never an answer, and it is dropped when the request
// ended well. The text of a job is not copied here, it may come from a private area: a reload with an edited job text
// asks first instead (beforeunload, below).
const ASK_DRAFT_KEY = 'ai-desktop.draft.ask';
function saveAskDraft(text) {
  try {
    if (text) localStorage.setItem(ASK_DRAFT_KEY, text);
    else localStorage.removeItem(ASK_DRAFT_KEY);
  } catch (_) {
    // no storage: the draft lives in the field only
  }
}
(function restoreAskDraft() {
  const field = $('ask-prompt');
  try {
    const draft = localStorage.getItem(ASK_DRAFT_KEY);
    if (draft && !field.value) field.value = draft;
  } catch (_) {
    // no storage
  }
  field.addEventListener('input', () => saveAskDraft(field.value));
})();

async function sendAsk(confirmRule) {
  const field = $('ask-prompt');
  const prompt = field.value.trim();
  if (!prompt) {
    setFieldError('ask-prompt', 'ask-prompt-error', t('prompt_required'));
    field.focus();
    return;
  }
  setFieldError('ask-prompt', 'ask-prompt-error', '');

  const model = $('ask-model').value.trim();
  const output = $('ask-output');
  const status = $('ask-status');

  output.textContent = '';
  say(status, t('sending'), 'muted');
  setAskBusy(true);

  askAbort = new AbortController();
  let again = false;

  // Each scrollHeight read forces a layout: one write per frame, not per token.
  let pendingOutput = '';
  let flushScheduled = false;
  function flushOutput() {
    flushScheduled = false;
    if (!pendingOutput) return;
    output.textContent += pendingOutput;
    pendingOutput = '';
    output.scrollTop = output.scrollHeight;
  }
  function scheduleFlush() {
    if (flushScheduled) return;
    flushScheduled = true;
    requestAnimationFrame(flushOutput);
  }

  try {
    const res = await api('/ask/stream', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ prompt, ...(model && { model }), ...(confirmRule && { confirm_rule: true }) }),
      signal: askAbort.signal,
    });

    if (!res.ok || !res.body) {
      say(status, t('error') + 'HTTP ' + res.status, 'bad');
      setAskBusy(false);
      return;
    }

    status.textContent = t('streaming');
    let gotError = false;
    for await (const obj of streamObjects(res.body)) {
      if (obj.error) {
        gotError = true;
        say(status, t('error') + (obj.error.message || obj.error), 'bad');
        again = !confirmRule && obj.rule && againstRule(obj.rule);
      } else if (typeof obj.delta === 'string') {
        pendingOutput += obj.delta;
        scheduleFlush();
      }
    }

    if (!gotError) {
      saveAskDraft('');  // sent and answered: no draft any more
      say(status, t('done'), 'ok');
    }
  } catch (err) {
    if (err.name === 'AbortError') {
      status.textContent = t('aborted');
    } else {
      say(status, t('error') + err.message, 'bad');
    }
  } finally {
    flushOutput();
    setAskBusy(false);
    askAbort = null;
    loadUsage();  // the server logged this request; show it
  }
  if (again) await sendAsk(true);
}

function stopAsk() {
  if (askAbort) askAbort.abort();
}

// Usage: GET /usage by provider and period. Provider and model names come from the store (so from foreign
// requests) and are only ever set through textContent, never innerHTML.
const knownProviders = new Set();
const RANGE_MS = { '24h': 24 * 3600e3, '7d': 7 * 24 * 3600e3, '30d': 30 * 24 * 3600e3 };

function isoSeconds(date) {
  return date.toISOString().replace(/\.\d{3}Z$/, 'Z');
}

function fmtInt(n) {
  return Number(n || 0).toLocaleString(LOCALE);
}

function fmtCost(group) {
  if (group.cost_usd === null || group.cost_usd === undefined) return '—';
  return Number(group.cost_usd).toLocaleString(LOCALE, { minimumFractionDigits: 2, maximumFractionDigits: 4 });
}

function cell(row, text, numeric, isName) {
  const td = el('td');
  if (numeric) td.className = 'num';
  if (isName) td.translate = false;
  td.textContent = text;
  row.appendChild(td);
  return td;
}

function renderProviderSelect(byProvider) {
  const select = $('usage-provider');
  Object.keys(byProvider || {}).forEach((p) => knownProviders.add(p));
  const current = select.value;
  while (select.options.length > 1) select.remove(1);
  [...knownProviders].sort().forEach((p) => {
    const opt = el('option');
    opt.value = p;
    opt.translate = false;
    opt.textContent = p;
    select.appendChild(opt);
  });
  select.value = knownProviders.has(current) ? current : '';
  syncProviderClear();
}

// The x shows only while something is chosen; the field then makes room for it.
function syncProviderClear() {
  const select = $('usage-provider');
  const chosen = select.value !== '';
  $('usage-provider-clear').hidden = !chosen;
  select.classList.toggle('clearable', chosen);
}

function providerChanged() {
  syncProviderClear();
  loadUsage();
}

// A click on the x (or Delete/Backspace in the field) takes the choice back; the focus goes to the field.
function clearProvider() {
  const select = $('usage-provider');
  select.value = '';
  providerChanged();
  select.focus();
}

$('usage-provider').addEventListener('keydown', (e) => {
  if ((e.key === 'Delete' || e.key === 'Backspace') && e.currentTarget.value !== '') {
    e.preventDefault();
    clearProvider();
  }
});

async function loadUsage() {
  const status = $('usage-status');
  const provider = $('usage-provider').value;
  const range = $('usage-range').value;
  const params = new URLSearchParams();
  if (provider) params.set('provider', provider);
  if (RANGE_MS[range]) params.set('since', isoSeconds(new Date(Date.now() - RANGE_MS[range])));
  params.set('limit', '50');

  let data;
  try {
    data = await call('GET', '/usage?' + params);
  } catch (err) {
    say(status, t('usage_failed') + err.message, 'bad');
    return;
  }
  status.style.color = 'var(--muted)';

  const totals = data.totals || {};
  $('usage-requests').textContent = fmtInt(totals.requests);
  $('usage-requests-sub').textContent =
    fmtInt(totals.ok) + ' ok · ' + fmtInt(totals.failed) + ' ' + t('failed');
  $('usage-prompt-tokens').textContent = fmtInt(totals.prompt_tokens);
  $('usage-completion-tokens').textContent = fmtInt(totals.completion_tokens);
  $('usage-cost').textContent = fmtCost(totals);
  $('usage-cost-sub').textContent =
    totals.unpriced ? fmtInt(totals.unpriced) + ' ' + t('unpriced') : '';

  renderProviderSelect(data.by_provider);

  const tbody = $('usage-by-provider');
  tbody.textContent = '';
  const providers = Object.keys(data.by_provider || {}).sort();
  if (providers.length === 0) {
    const row = el('tr');
    cell(row, t('no_events'), false).colSpan = 5;
    tbody.appendChild(row);
  }
  providers.forEach((p) => {
    const g = data.by_provider[p];
    const row = el('tr');
    cell(row, p, false, true);
    cell(row, fmtInt(g.requests), true);
    cell(row, fmtInt(g.prompt_tokens), true);
    cell(row, fmtInt(g.completion_tokens), true);
    cell(row, fmtCost(g), true);
    tbody.appendChild(row);
  });

  const list = $('usage-events');
  list.textContent = '';
  if ((data.events || []).length === 0) {
    const none = el('p', 'muted', t('no_events'));
    list.appendChild(none);
  }
  (data.events || []).forEach((ev) => {
    const line = el('div', 'usage-event');
    const ts = el('span', 'log-ts', formatTs(ev.ts));
    const state = el('span', ev.ok ? 'usage-ok' : 'usage-err', ev.ok ? '✓' : '✗ ' + (ev.error_kind || t('error_short')));
    const what = el('span', 'log-msg');
    what.append(
      ident(ev.provider), ' · ', ev.model ? ident(ev.model) : t('default_model'), ev.stream ? ' · stream' : '', ' · ',
      figure(fmtInt(ev.prompt_tokens)), '/', figure(fmtInt(ev.completion_tokens)), ' ' + t('tokens') + ' · ',
      figure(MS_FORMAT.format(Number(ev.duration_ms || 0))), ' · ', ident(ev.source),
    );
    line.appendChild(ts);
    line.appendChild(state);
    line.appendChild(what);
    list.appendChild(line);
  });
  status.textContent = t('usage_note');
}

loadUsage();

// The machines of testing.nvim (GET /machines, read-only). Names come from a foreign document: textContent only. Any
// failure hides the tile (404: no testing.nvim).
async function loadMachines() {
  const card = $('machines-card');
  let data;
  try {
    data = await call('GET', '/machines');
  } catch (err) {
    card.hidden = true;
    return;
  }
  const list = $('machines-list');
  list.textContent = '';
  (data.machines || []).forEach((m) => {
    const li = el('li');
    const badge = el('span', 'badge ' + ({ online: 'badge-ok', asleep: 'badge-warn', offline: 'badge-err' }[m.state] || 'badge-idle'), t('m_' + m.state));
    const name = el('strong');
    name.translate = false;
    name.textContent = m.label;
    const what = el('span', 'muted');
    // `free` only if it answers; an open chat may be idle.
    const { what: word, repo, since } = m.current || {};
    const doing = [/^(busy|chat)$/.test(word) ? t('m_' + word, { t: formatTs(since) }) : word, repo].filter(Boolean).join(' · ');
    what.textContent = doing || (m.state === 'online' ? t('m_idle') : '–');
    li.append(badge, name, what);
    const { runs_7d: n, green_7d: g } = m.stats || {};
    if (n !== undefined) {  // g may be missing
      const stats = el('span', 'muted small', t(g === undefined ? 'm_runs_only' : 'm_runs', { n: fmtInt(n), g: fmtInt(g) }));
      li.append(stats);
    }
    list.append(li);
  });
  card.hidden = list.children.length === 0;
}
loadMachines();
// Each read starts testing (nvim, and ssh behind it): once a minute while the page is shown, and once on coming back.
setInterval(() => {
  if (document.hidden) return;
  loadMachines();
  if (settingsState === 'unreadable') loadJobSettings();
}, 60000);
document.addEventListener('visibilitychange', () => { if (!document.hidden) loadMachines(); });

// The branches ended runs left behind (GET /jobs/branches): read when the page opens, when a job changes and after a
// discard. Subjects and paths are foreign text: textContent only.
async function loadBranches() {
  let data;
  try {
    data = await call('GET', '/jobs/branches');
  } catch (_) {
    return;
  }
  const { branches, problems } = data;
  $('branches-list').replaceChildren(...branches.map((b) => {
    const li = el('li');
    const what = el('div');
    const count = b.unpushed ? t('branch_unpushed', { n: fmtInt(b.unpushed) }) : t('branch_pushed');
    const line = el('div', 'muted small');
    line.append(ident(b.branch), ` · ${count} · ${formatTs(b.when)}`);
    const name = el('strong');
    name.append(ident(b.name));
    name.title = b.repo;
    what.append(name, ' · ', ident(b.subject), line);
    const drop = el('button', 'btn btn-muted', t('branch_discard'));
    drop.type = 'button';
    drop.setAttribute('aria-label', t('branch_discard_name', { branch: b.branch, repo: b.name }));
    drop.addEventListener('click', () => askDiscard(b));
    const how = el('details');
    const code = (text) => {
      const node = el('code', '', text);
      node.translate = false;
      return node;
    };
    how.append(el('summary', '', t('branch_take')),
      t('branch_take_push'), code(`git -C "${b.repo}" push origin ${b.branch}:main`),
      t('branch_take_pick'), code(`git -C "${b.repo}" cherry-pick origin/main..${b.branch}`));
    li.append(what, drop, how);
    return li;
  }));
  if (problems.length) say($('branches-status'), t('branch_problem') + problems.join(' · '), 'warn');
  // After the last one is discarded the card stays to say so, until the page is opened again.
  if (branches.length || problems.length) $('branches-card').hidden = false;
}

function askDiscard(branch) {
  const dialog = $('branch-dialog');
  $('branch-dialog-text').replaceChildren(...identNodes(branch.unpushed ? 'branch_discard_text' : 'branch_discard_text_pushed',
    { branch: branch.branch, repo: branch.repo, n: branch.unpushed }));
  dialog.returnValue = '';
  dialog.onclose = () => {
    if (dialog.returnValue === 'discard') discardBranch(branch);
  };
  dialog.showModal();
}

async function discardBranch({ repo, branch, tip }) {
  const status = $('branches-status');
  try {
    await call('POST', '/jobs/branches/discard', { repo, branch, tip });
    say(status, t('branch_discarded', { branch }), 'muted');
  } catch (err) {
    say(status, t('error') + err.message, 'bad');
  }
  await loadBranches();
  status.focus();  // its button is gone
}
loadBranches();

// The rule about models (docs/MODEL-RULE.md); the server reads the text.
const ruleField = $('rule-text');
let modelRule = { text: '', etag: '' };
let ruleTimer;
const familyNames = (names) => names.map((name) => ({ gpt: 'GPT', local: t('rule_local') })[name]
  || name[0].toUpperCase() + name.slice(1)).join(', ');

function showRule({ rule, set_at: since, error }, lead) {
  const parts = ['off', 'only', 'prefer', 'conflicts'].filter((key) => rule[key]?.length)
    .map((key) => t('rule_' + key, { names: familyNames(rule[key]) }));
  if (since) parts.push(t('rule_since') + formatTs(since));
  const lines = rule.unread.map((part) => t('rule_unread', part));
  if (rule.ask.length) lines.push(t('rule_asks', { models: familyNames(rule.ask) }));
  if (parts.length) lines.unshift(lead + parts.join(' · ') + '.');
  if (rule.unreadable) lines.push(t('rule_unreadable') + error);
  say($('rule-state'), lines.join(' ') || t('rule_none'),
    rule.unreadable || rule.unread.length || rule.conflicts.length ? 'warn' : 'text');
}

const ruleFailed = (err) => say($('rule-state'), t('error') + err.message, 'bad');

// What is typed and not saved stays in the field.
async function loadRule(lead = '') {
  const before = modelRule.text;
  modelRule = await call('GET', '/model-rule');
  const typed = ruleField.value !== before;
  if (!typed) ruleField.value = modelRule.text;
  if (!typed || lead) showRule(modelRule, lead + t('rule_now'));
}

ruleField.addEventListener('input', () => {
  clearTimeout(ruleTimer);
  // A screen reader reads the line out: not with every letter.
  ruleTimer = setTimeout(async () => {
    const text = ruleField.value;
    try {
      const read = await call('POST', '/model-rule/preview', { text });
      if (text === ruleField.value) showRule(read, t('rule_would'));
    } catch (err) {
      ruleFailed(err);
    }
  }, 500);
});

$('rule-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  clearTimeout(ruleTimer);
  const text = ruleField.value;
  try {
    modelRule = await call('PUT', '/model-rule', { text, etag: modelRule.etag });
    if (text === ruleField.value) ruleField.value = modelRule.text;
    showRule(modelRule, t('rule_now'));
  } catch (err) {
    // Another program was first: the next click writes over it.
    if (err.http === 409) loadRule(t('rule_changed')).catch(ruleFailed);
    else ruleFailed(err);
  }
});
document.addEventListener('visibilitychange', () => { if (!document.hidden) loadRule().catch(ruleFailed); });
loadRule().catch(ruleFailed);

const againstRule = (rule) => confirm(t('rule_against', rule));

// Scheduled runs (docs/SCHEDULE.md). Prompts and answers are foreign text: value and textContent only.
const NEW_ENTRY = { runs: [] };
let entry = NEW_ENTRY;  // the one in the form
const entryForm = $('s-form');

// Resolves to nothing when the person says no to a model that is not local.
async function callSchedule(method, path, body) {
  const data = await call(method, '/schedule' + path, body);
  if (data.status !== 'needs_confirmation') return data;
  return confirm(t('s_cloud', data)) ? callSchedule(method, path, { ...body, confirm_cloud: true }) : null;
}

// One read after the other: an older answer never comes last.
let scheduleReads = Promise.resolve();
function loadSchedule() {
  return (scheduleReads = scheduleReads.then(readSchedule, readSchedule));
}

async function readSchedule() {
  const { id } = entry;
  const [all, shown] = await Promise.all([callSchedule('GET', '').catch(() => null),
    id ? callSchedule('GET', '/' + id).catch(() => NEW_ENTRY) : entry]);
  if (!all || id !== entry.id) return;  // another one was picked meanwhile
  entry = shown;
  $('s-on').checked = all.enabled;
  $('s-pick').replaceChildren(new Option(t('s_new'), ''), ...all.entries.map((e) => new Option([
    e.running || e.waiting ? t('status_running') : e.paused ? t('s_paused') : e.next || t('s_off'),
    e.missed && t('s_missed') + e.missed, e.name].filter(Boolean).join(' · '), e.id, false, e.id === id)));
  $('s-run').hidden = $('s-drop').hidden = !id;
  $('s-run').textContent = t(entry.running || entry.waiting ? 'stop' : 'run');
  $('s-runs').textContent = entry.runs.map((r) => [formatTs(r.when), t('status_' + r.state), r.model,
    MS_FORMAT.format(r.duration_ms), fmtInt(r.input_tokens + r.output_tokens) + ' ' + t('tokens'),
    fmtCost({ cost_usd: r.usd }) + ' USD', r.error].filter(Boolean).join(' · ') + `\n${r.text}\n\n`)
    .concat(entry.month_runs ? t('s_sum', { ...entry, usd: fmtCost({ cost_usd: entry.month_usd }) }) : '').join('');
}

async function changeSchedule(...change) {
  const status = $('s-status');
  let done = null;
  status.textContent = '';
  try {
    done = await callSchedule(...change);
    if (done?.runs) entry = done;
  } catch (err) {
    say(status, t('error') + err.message, 'bad');
  }
  await loadSchedule();
  return done;
}

const switchSchedule = () => changeSchedule('PUT', '', { enabled: $('s-on').checked });
const runEntry = () => changeSchedule('POST', `/${entry.id}/${entry.running || entry.waiting ? 'cancel' : 'run'}`);

async function pickEntry() {
  entry = { id: $('s-pick').value, runs: [] };
  await loadSchedule();
  entryForm.reset();
  const f = entryForm.elements;
  if (!entry.id) return;
  for (const name of ['name', 'prompt', 'model', 'at']) f[name].value = entry[name];
  f.minutes.value = entry.kind === 'every' ? entry.minutes : '';
  f.enabled.checked = entry.enabled;
  f.source.checked = entry.source !== 'none';
}

async function dropEntry() {
  if (confirm(`${t('branch_discard')}: ${entry.name}?`) && await changeSchedule('DELETE', '/' + entry.id)) pickEntry();
}

entryForm.addEventListener('submit', async (event) => {
  event.preventDefault();
  const { minutes, source, enabled, ...body } = Object.fromEntries(new FormData(entryForm));
  event.submitter.disabled = true;  // a double click is one entry
  await changeSchedule(entry.id ? 'PUT' : 'POST', entry.id ? '/' + entry.id : '', {
    ...body, ...(minutes ? { kind: 'every', minutes: Number(minutes) } : { kind: 'daily' }),
    source: source ? 'open_tasks' : 'none', enabled: Boolean(enabled),
  });
  event.submitter.disabled = false;
});
loadSchedule();

// ---------------------------------------------------------------------------------------------------------------------
// Jobs: tasks handed over by the apps of the family (POST /jobs). The list comes from GET /jobs, the shown job from
// GET /jobs/<id>; its text and output are foreign text (a task file), so value and textContent only.
// ---------------------------------------------------------------------------------------------------------------------
const knownJobs = new Set();

// Timers that only keep the page current (the poll of a running job, the reconnect of the event stream) do not run for a
// hidden tab: nobody sees their result, and the browser throttles a background tab's timers anyway. A timer that comes
// due while the tab is hidden parks its action under its key (a newer one replaces it); when the tab is shown again,
// every parked action runs once, so the page catches up with one read instead of a request per tick in the background.
const parkedWhileHidden = new Map();
function laterWhenVisible(key, ms, action) {
  parkedWhileHidden.delete(key);
  return setTimeout(() => {
    if (document.hidden) parkedWhileHidden.set(key, action);
    else action();
  }, ms);
}
document.addEventListener('visibilitychange', () => {
  if (document.hidden) return;
  const actions = [...parkedWhileHidden.values()];
  parkedWhileHidden.clear();
  actions.forEach((action) => action());
});

let selectedJob = null;
let selectedJobData = null;
let jobPoll = null;
let defaultModel = '';
const JOB_ID = /^[0-9a-f]{16}$/;

function jobFromHash() {
  const match = /^#job=([0-9a-f]{16})$/.exec(location.hash);
  return match ? match[1] : null;
}

function renderJobList(jobs) {
  const list = $('jobs-list');
  $('jobs-empty').hidden = jobs.length > 0;
  list.replaceChildren(...jobs.toReversed().map((job) => {
    const item = el('li');
    const button = el('button');
    button.type = 'button';
    button.className = 'job-item';
    button.dataset.job = job.id;
    if (job.id === selectedJob) button.setAttribute('aria-current', 'true');
    const title = el('span', 'job-title', job.title);
    const state = el('span', 'job-state muted');
    state.replaceChildren(ident(job.source), ' · ', ident(job.kind), ` · ${t('status_' + job.status)}`);
    button.append(title, state);
    button.addEventListener('click', () => selectJob(job.id));
    item.append(button);
    return item;
  }));
}

async function loadJobs() {
  try {
    const { jobs } = await call('GET', '/jobs');
    jobs.forEach((job) => knownJobs.add(job.id));
    renderJobList(jobs);
    return jobs;
  } catch (_) {
    return [];
  }
}

function showJobStatus(job) {
  const status = $('job-status');
  status.style.color = job.status === 'failed' ? 'var(--bad)' : job.status === 'done' ? 'var(--ok)' : 'var(--muted)';
  status.textContent = t('job_status_' + job.status) + (job.status === 'failed' ? (job.error || '') : '');
  const busy = job.status === 'running';
  $('job-run').disabled = busy;
  $('job-stop').disabled = !busy;
  $('job-markdown').readOnly = busy;
  // How it runs: Claude Code with the brief (its versions), or one answer of a model; and why, when it fell back.
  const runner = [];
  if (job.runner === 'claude-code' && job.brief) {
    runner.push(...identNodes('job_runner_agent', {
      brief: job.brief.brief_version, contract: job.brief.contract_schema, engine: job.brief.engine_version || '?',
    }));
  } else if (job.runner === 'model') {
    runner.push(...identNodes('job_runner_model', { model: job.model }));
  }
  if (job.note) runner.push((runner.length ? ' · ' : '') + job.note);
  $('job-runner').replaceChildren(...runner);
  const confirm = $('job-confirm');
  confirm.hidden = job.status !== 'needs_confirmation';
  if (!confirm.hidden) {
    $('job-confirm-text').replaceChildren(
      ...identNodes('job_private_question', { area: job.area, model: job.model || defaultModel }));
  }
}

function showJobOutput(job) {
  const output = $('job-output');
  output.textContent = job.output + (job.output_truncated ? '\n' + t('job_output_truncated') : '');
  output.scrollTop = output.scrollHeight;
}

// The picture of an image job: shown while it waits for an answer, else its state or why there is none. `imageKey` names
// what is on show, so the many reads of a job load it once and a late answer never shows the picture of another job.
// Only ever an <img>, never a link to the blob: opened as a document, it would have the origin of this page.
const IMAGE_LIMITS = { 'image/svg+xml': 64 * 1024, 'image/png': 8 * 1024 * 1024 };
let imageKey = '';
let imageBlob = null;
function showJobImage({ id, markdown, image, image_error: error }) {
  const state = image ? image.state : '';
  const ready = state === 'ready';
  const key = `${id} ${ready ? image.file : error || state}`;
  $('job-image').hidden = !image && !error;
  if (key === imageKey) return;
  imageKey = key;
  imageBlob = null;
  const view = $('job-image-view');
  URL.revokeObjectURL(view.src);
  view.removeAttribute('src');
  $('job-image-ask').hidden = true;
  say($('job-image-status'), error ? t('image_none') + error : state && !ready ? t('image_' + state) : '', error ? 'bad' : 'muted');
  if (ready) loadJobImage(id, markdown, image, key);
}

async function loadJobImage(id, prompt, image, key) {
  const view = $('job-image-view');
  try {
    const res = await api(`/jobs/${id}/image`);
    if (!res.ok) throw new Error('HTTP ' + res.status);
    const blob = await res.blob();
    if (key !== imageKey) return;
    if (blob.type !== image.media_type || blob.size !== image.bytes || !(blob.size <= IMAGE_LIMITS[blob.type])) {
      throw new Error(t('image_mismatch'));
    }
    view.alt = prompt.trim();
    view.src = URL.createObjectURL(blob);
    await view.decode();
    if (key !== imageKey) return;
    imageBlob = blob;
    $('job-image-ask').hidden = false;
  } catch (err) {
    if (key !== imageKey) return;
    imageKey = '';  // the next read of the job tries again
    say($('job-image-status'), t('image_unreadable') + err.message, 'bad');
  }
}

// The answer to a picture. Accepting ends it on the server, so it is saved first, from the bytes this page holds.
async function answerImage(answer) {
  const id = selectedJob;
  const status = $('job-image-status');
  const buttons = document.querySelectorAll('#job-image button');
  if (!imageBlob) return;
  buttons.forEach((button) => { button.disabled = true; });
  if (answer === 'accept') {
    const link = el('a');
    link.href = URL.createObjectURL(imageBlob);
    link.download = `image-${id}.${imageBlob.type === 'image/png' ? 'png' : 'svg'}`;
    link.click();
    setTimeout(() => URL.revokeObjectURL(link.href), 10000);
  }
  try {
    const failed = await call('POST', `/jobs/${id}/image/${answer}`).then(() => null, (err) => err);
    await refreshJob(id, false);
    if (id !== selectedJob) return;
    const { image } = selectedJobData;
    if (failed?.http === 409 && image && image.state !== 'ready') {
      say(status, t('image_elsewhere') + t('image_' + image.state), 'muted');
    } else if (failed) {
      throw failed;
    }
    status.focus();
  } catch (err) {
    if (id === selectedJob) say(status, t('error') + err.message, 'bad');
  } finally {
    buttons.forEach((button) => { button.disabled = false; });
  }
}

// Reads the job again; while it runs, every 700 ms (the event queue carries no deltas, so the output of a run reaches the
// page only by this read: a shorter beat would only load the local server, a longer one makes the tail of an answer
// lag). While the tab is hidden the read waits for it to be shown (laterWhenVisible).
async function refreshJob(id, fillText) {
  let res;
  try {
    res = await api(`/jobs/${id}`);
  } catch (_) {
    return;
  }
  if (id !== selectedJob) return;
  if (!res.ok) {
    selectedJob = null;
    selectedJobData = null;
    $('job-detail').hidden = true;
    showJobImage({});
    return;
  }
  const job = await res.json();
  // A late event of an unchanged job keeps the answer to the last click.
  const same = !fillText && JSON.stringify(job) === JSON.stringify(selectedJobData);
  selectedJobData = job;
  $('job-detail').hidden = false;
  $('job-meta').replaceChildren(
    ...identNodes('job_meta', { task_id: job.task_id, area: job.area, source: job.source, kind: job.kind }),
    job.private ? t('job_private') : '');
  if (fillText) {
    $('job-markdown').value = job.markdown;
    $('job-model').value = job.model || '';
  }
  if (!same) showJobStatus(job);
  showJobOutput(job);
  showJobImage(job);
  clearTimeout(jobPoll);
  parkedWhileHidden.delete('job');
  if (job.status === 'running') {
    jobPoll = laterWhenVisible('job', 700, () => refreshJob(id, false));
  } else if (fillText === false) {
    loadJobs();  // the run ended: its state in the list
  }
}

function selectJob(id) {
  if (!JOB_ID.test(id)) return;
  // The shown job selected again (its event and the address name it both): its fields keep what the person typed.
  if (id === selectedJob) {
    refreshJob(id, false);
    return;
  }
  selectedJob = id;
  showJobImage({});  // at once: a click before the job is read must not answer it with the picture of another
  document.querySelectorAll('#jobs-list .job-item').forEach((el) => {
    if (el.dataset.job === id) el.setAttribute('aria-current', 'true');
    else el.removeAttribute('aria-current');
  });
  refreshJob(id, true);
}

async function jobChanged(id) {
  if (!JOB_ID.test(id)) return;
  // Not before the first list is read and the job of the address is selected: an event that comes in while that
  // runs (the stream connects at once) would find every job "new" and select an older one over the one asked for.
  await jobsReady;
  const isNew = !knownJobs.has(id);
  loadBranches();
  const jobs = await loadJobs();
  const job = jobs.find((j) => j.id === id);
  if (isNew && job) {
    appendLog(job.source, t('job_received') + job.title, 'var(--accent)');
    selectJob(id);
  } else if (id === selectedJob) {
    refreshJob(id, false);
  }
}

// A run is sent once: Run and "send anyway" are disabled from the click until the answer (and the job read after it)
// is in, as the Ask panel does with setAskBusy; a second click meanwhile would post the job twice.
function setJobSubmitting(submitting) {
  $('job-confirm-send').disabled = submitting;
  $('job-run').disabled = submitting || (!!selectedJobData && selectedJobData.status === 'running');
}

let jobSubmitting = false;
async function postRun(confirmPrivate) {
  const id = selectedJob;
  if (!id || jobSubmitting) return;
  jobSubmitting = true;
  setJobSubmitting(true);
  let asksFirst = false;
  try {
    asksFirst = await postRunNow(id, confirmPrivate);
  } finally {
    jobSubmitting = false;
    setJobSubmitting(false);
  }
  // The question of a private area: its button takes the focus once it is enabled again.
  if (asksFirst) $('job-confirm-send').focus();
}

let ruleYes = '';  // job and model the person wants against the rule
async function postRunNow(id, confirmPrivate) {
  const body = { markdown: $('job-markdown').value };
  const model = $('job-model').value.trim();
  if (model) body.model = model;
  if (confirmPrivate) body.confirm_private = true;
  const wanted = `${id} ${model}`;
  if (ruleYes === wanted) body.confirm_rule = true;
  const status = $('job-status');
  try {
    const data = await call('POST', `/jobs/${id}/run`, body);
    if (data.status === 'needs_confirmation') {
      showJobStatus({ ...selectedJobData, status: 'needs_confirmation', model: model || defaultModel });
      return true;
    }
  } catch (err) {
    if (err.rule && !body.confirm_rule && againstRule(err.rule)) {
      ruleYes = wanted;
      return postRunNow(id, confirmPrivate);
    }
    say(status, t('error') + err.message, 'bad');
    return false;
  }
  await refreshJob(id, false);
  return false;
}

async function stopJob() {
  const id = selectedJob;
  if (!id) return;
  await call('POST', `/jobs/${id}/cancel`).catch(() => {});
  refreshJob(id, false);
}

function runJob() {
  ruleYes = '';
  postRun(false);
}

function confirmJob() {
  postRun(true);
}

async function dismissJob() {
  const id = selectedJob;
  if (!id) return;
  await call('DELETE', `/jobs/${id}`).catch(() => {});
  clearTimeout(jobPoll);
  parkedWhileHidden.delete('job');
  selectedJob = null;
  selectedJobData = null;
  $('job-detail').hidden = true;
  showJobImage({});
  if (location.hash) history.replaceState(null, '', location.pathname);
  loadJobs();
}

// A reload (or closing the tab) with an edited job text asks first: the edit exists only in the field. The text of a job
// that runs is read-only, and one sent is the job's text again, so neither counts.
window.addEventListener('beforeunload', (event) => {
  const field = $('job-markdown');
  if (selectedJobData && !field.readOnly && field.value !== selectedJobData.markdown) {
    event.preventDefault();
    event.returnValue = '';
  }
});

// Says that the defaults are in force instead of the person's settings (`trouble` of GET /settings), and what to do.
let settingsState = 'ok';
function showTrouble(trouble) {
  settingsState = trouble ? trouble.state : 'ok';
  const reset = settingsState === 'reset';
  $('settings-notice').hidden = settingsState === 'ok';
  $('settings-confirm').hidden = !reset;
  if (settingsState === 'ok') return;
  $('settings-notice-text').textContent =
    t(`settings_${settingsState}`, { file: trouble.detail || 'config.json.corrupt-…' });
  if (reset) $('job-settings').open = true;
}

// The two settings of the jobs; a setting an environment variable locks cannot be changed here.
async function loadJobSettings() {
  try {
    const data = await call('GET', '/settings');
    const s = data.settings || {};
    showTrouble(data.trouble);
    const unreadable = settingsState === 'unreadable';
    // The model of a job that names none: jobs_model (claude-code: Claude Code with the brief), else default_model.
    defaultModel = (s.jobs_model && s.jobs_model.value) || (s.default_model && s.default_model.value) || '';
    $('job-model').placeholder = t('job_model_placeholder', { model: defaultModel });
    // A field the person touched before this answer came keeps what they did.
    const enabled = $('jobs-enabled');
    if (!enabled.dataset.touched) enabled.checked = s.jobs ? s.jobs.value === 'on' : true;
    enabled.disabled = unreadable || !!(s.jobs && s.jobs.locked);
    const areas = $('private-areas');
    if (!areas.dataset.touched) areas.value = s.private_areas ? s.private_areas.value : '';
    areas.disabled = unreadable || !!(s.private_areas && s.private_areas.locked);
  } catch (_) {
    // the fields keep their defaults
  }
}

// Saves the one setting that changed (`which`, the data-arg of the field): the other may not have arrived yet, and its
// field would still show the page's default. "confirm" saves both after a reset: a person without private areas has
// nothing to type.
async function saveJobSettings(which) {
  const status = $('job-settings-status');
  const patch = {};
  const enabled = $('jobs-enabled');
  const areas = $('private-areas');
  const confirm = which === 'confirm';
  if (confirm) patch.confirm_reset = true;
  if ((confirm || which === 'jobs') && !enabled.disabled) patch.jobs = enabled.checked ? 'on' : 'off';
  if ((confirm || which === 'private_areas') && !areas.disabled) patch.private_areas = areas.value;
  if (Object.keys(patch).length === 0) return;
  try {
    const data = await call('PUT', '/settings', patch);
    if (patch.private_areas !== undefined) areas.value = data.settings.private_areas.value;
    showTrouble(data.trouble);
    say(status, t('job_settings_saved'), 'muted');
  } catch (err) {
    say(status, t('error') + err.message, 'bad');
  }
}

// What the person changes before the settings arrive is not overwritten by them (loadJobSettings).
for (const fieldId of ['jobs-enabled', 'private-areas']) {
  const field = $(fieldId);
  for (const kind of ['input', 'change']) {
    field.addEventListener(kind, () => {
      field.dataset.touched = '1';
    });
  }
}
loadJobSettings();
const jobsReady = loadJobs().then(() => {
  const id = jobFromHash();
  if (id) selectJob(id);
});
window.addEventListener('hashchange', () => {
  // A new address with a ticket (ai-desktop opened this tab again): a page that had no valid token (none, or one of an
  // earlier start of the server, which showed the login) reads everything anew.
  if (new URLSearchParams(location.hash.slice(1)).has('ticket')) {
    const wasLoggedOut = !sessionToken || !$('login-banner').hidden;
    loginReady = takeTicket();
    loginReady.then((ok) => {
      if (ok && wasLoggedOut) location.reload();
    });
  }
  const id = jobFromHash();
  if (id) {
    knownJobs.add(id);
    loadJobs().then(() => selectJob(id));
  }
});

// The SSE connection
const sseDot   = $('sse-dot');
const sseLabel = $('sse-label');
const sseStatus = $('sse-status');

// GET /events, connected again after a pause when the stream ends.
function eventsOpened() {
  sseDot.className = 'dot active';
  say(sseLabel, t('connected'), 'ok');
  say(sseStatus, t('connected'), 'ok');
  setBadge('sse-badge', 'ok');
  appendLog('SYSTEM', t('dashboard_connected') + APP_NAME, 'var(--accent)');
}

function eventsLost() {
  sseDot.className = 'dot';
  say(sseLabel, t('disconnected_retry'), 'bad');
  say(sseStatus, t('disconnected'), 'bad');
  setBadge('sse-badge', 'err');
}

async function connectEvents() {
  try {
    const res = await api('/events');
    if (!res.ok || !res.body) throw new Error('HTTP ' + res.status);
    eventsOpened();
    for await (const event of streamObjects(res.body)) {
      try { handleEvent(event); } catch (_) {}
    }
  } catch (_) {
    // shown below
  }
  eventsLost();
  // Every 3 s: a restarted server is back within seconds, and a failed connect is cheap but fills the browser's console;
  // a hidden tab connects once when it is shown again (laterWhenVisible).
  laterWhenVisible('events', 3000, connectEvents);
}
connectEvents();

// The controls name their action in data-on-click / data-on-change (no inline handlers under the CSP).
const ACTIONS = {
  sendDecision, sendAsk, stopAsk, providerChanged, clearProvider, loadUsage,
  runJob, stopJob, confirmJob, dismissJob, saveJobSettings, answerImage,
  switchSchedule, pickEntry, runEntry, dropEntry,
};
for (const kind of ['click', 'change']) {
  document.querySelectorAll(`[data-on-${kind}]`).forEach((el) => {
    const name = el.getAttribute(`data-on-${kind}`);
    const action = ACTIONS[name];
    if (!action) throw new Error(`no action ${name}`);
    el.addEventListener(kind, () => action(el.dataset.arg));
  });
}
// The clear button of the provider filter keeps the focus where it was (it used to say so in onmousedown).
document.querySelectorAll('[data-keep-focus]').forEach((el) => {
  el.addEventListener('mousedown', (event) => event.preventDefault());
});
