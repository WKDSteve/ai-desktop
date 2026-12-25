// The texts of the dashboard, each in German and English. index.html carries keys only: data-i18n (the text),
// data-i18n-placeholder, data-i18n-aria-label and data-i18n-title (those attributes); app.js asks t(key).
const LANGUAGES = ['de', 'en'];
const STRINGS = {
  app_name: ['KI', 'ai'],
  connecting: ['Verbinde...', 'Connecting...'],
  connected: ['Verbunden', 'Connected'],
  disconnected: ['Getrennt', 'Disconnected'],
  disconnected_retry: ['Getrennt – reconnecting...', 'Disconnected – reconnecting...'],
  decision_title: ['⚠ Entscheidung erforderlich — Agent wartet', '⚠ Decision needed — the agent waits'],
  allow: ['✓ Erlauben', '✓ Allow'],
  deny: ['✗ Ablehnen', '✗ Deny'],
  agents: ['Agenten', 'Agents'],
  agent_planner: ['Planer', 'Planner'],
  agent_executor: ['Executor', 'Executor'],
  agent_human: ['Human', 'Human'],
  ready: ['Bereit', 'Ready'],
  loading: ['lädt...', 'loading...'],
  unreachable: ['nicht erreichbar', 'not reachable'],
  key_rejected: ['Key abgelehnt (ungültig oder widerrufen)', 'key rejected (invalid or revoked)'],
  model_list_incomplete: ['Modellliste unvollständig:', 'Model list incomplete:'],
  prompt_placeholder: ['Prompt eingeben...', 'Enter a prompt...'],
  prompt_required: ['Bitte gib einen Prompt ein.', 'Please enter a prompt.'],
  model: ['Modell', 'Model'],
  model_placeholder: ['Modell (leer = Ollama-Standard)', 'Model (empty = Ollama default)'],
  send: ['▸ Senden', '▸ Send'],
  stop: ['■ Stopp', '■ Stop'],
  ask_hint_before: ['Modellname-Präfix entscheidet das Backend: ', 'The prefix of the model name picks the backend: '],
  ask_hint_after: [', sonst/leer → lokales Ollama.', ', anything else or empty → local Ollama.'],
  usage: ['Nutzung', 'Usage'],
  all_providers: ['Alle Provider', 'All providers'],
  clear_provider: ['Auswahl Provider entfernen', 'Clear the provider'],
  range: ['Zeitraum', 'Period'],
  range_24h: ['Letzte 24 h', 'Last 24 h'],
  range_7d: ['Letzte 7 Tage', 'Last 7 days'],
  range_30d: ['Letzte 30 Tage', 'Last 30 days'],
  range_all: ['Alles', 'Everything'],
  refresh: ['↻ Aktualisieren', '↻ Refresh'],
  requests: ['Anfragen', 'Requests'],
  prompt_tokens: ['Prompt-Tokens', 'Prompt tokens'],
  completion_tokens: ['Antwort-Tokens', 'Completion tokens'],
  cost_usd: ['Kosten (USD)', 'Cost (USD)'],
  recent_events: ['Letzte Ereignisse', 'Recent events'],
  live_log: ['Live-Log', 'Live log'],
  waiting_decision: ['⏸ Warte auf Entscheidung...', '⏸ Waiting for a decision...'],
  decision_sent: ['Entscheidung gesendet: ', 'Decision sent: '],
  dashboard_connected: ['Dashboard verbunden mit ', 'Dashboard connected to '],
  sending: ['Sende Anfrage...', 'Sending the request...'],
  streaming: ['Streaming...', 'Streaming...'],
  done: ['Fertig.', 'Done.'],
  aborted: ['Abgebrochen.', 'Cancelled.'],
  error: ['Fehler: ', 'Error: '],
  usage_failed: ['Nutzung nicht ladbar: ', 'Usage could not be loaded: '],
  branches: ['Behaltene Branches', 'Kept branches'],
  branches_hint: [
    'Commits beendeter Aufträge, die auf keinem Remote sind. Sie bleiben, bis du sie übernimmst oder verwirfst.',
    'Commits of ended jobs that are on no remote. They stay until you take them over or discard them.'],
  branch_unpushed: ['{n} Commit(s) auf keinem Remote', '{n} commit(s) on no remote'],
  branch_pushed: ['inzwischen auf einem Remote', 'on a remote by now'],
  branch_take: ['So übernimmst du ihn', 'How to take it over'],
  branch_take_push: ['Direkt nach main, wenn dort nichts Neueres liegt:', 'Straight to main, when nothing newer is there:'],
  branch_take_pick: ['Sonst auf deinen Stand holen:', 'Otherwise bring it onto your state:'],
  branch_discard: ['Verwerfen', 'Discard'],
  branch_discard_name: ['{branch} in {repo} verwerfen', 'Discard {branch} in {repo}'],
  branch_discard_title: ['Branch verwerfen?', 'Discard the branch?'],
  branch_discard_text: [
    '{branch} in {repo} wird gelöscht, mit {n} Commit(s), die es sonst nirgends gibt.',
    '{branch} in {repo} is deleted, with {n} commit(s) that are nowhere else.'],
  branch_discard_text_pushed: [
    '{branch} in {repo} wird gelöscht. Seine Commits sind auf einem Remote.',
    '{branch} in {repo} is deleted. Its commits are on a remote.'],
  branch_keep: ['Behalten', 'Keep'],
  branch_discarded: ['{branch} ist gelöscht.', '{branch} is deleted.'],
  branch_problem: ['Nicht lesbar: ', 'Cannot be read: '],
  s_title: ['Zeitgesteuerte Läufe', 'Scheduled runs'],
  s_on: ['Nach Zeitplan ausführen, solange ai-desktop läuft', 'Run on schedule while ai-desktop is open'],
  s_new: ['+ Neuer Eintrag', '+ New entry'],
  s_tasks: ['Mit den offenen Tasks (nur lokales Modell)', 'With the open tasks (local model only)'],
  s_daily: ['Täglich um', 'Every day at'],
  s_every: ['oder alle … Minuten', 'or every … minutes'],
  s_enabled: ['Eingeschaltet', 'Turned on'],
  s_save: ['Speichern', 'Save'],
  s_off: ['aus', 'off'],
  s_paused: ['Pause nach 3 Fehlern', 'paused after 3 failures'],
  s_missed: ['verpasst: ', 'missed: '],
  s_sum: [
    'Läufe im Monat: {month_runs}, {usd} USD, {month_unknown} ohne bekannten Preis',
    'Runs this month: {month_runs}, {usd} USD, {month_unknown} without a known price'],
  s_cloud: [
    '{model} ist nicht lokal: der Prompt geht an einen Anbieter und kann Geld kosten. Trotzdem?',
    '{model} is not local: the prompt goes to a provider and may cost money. Send it?'],
  machines: ['Maschinen', 'Machines'],
  m_online: ['online', 'online'],
  m_asleep: ['schläft', 'asleep'],
  m_offline: ['aus', 'off'],
  m_unknown: ['–', '–'],
  m_idle: ['frei', 'idle'],
  m_busy: ['belegt', 'busy'],
  m_chat: ['Chat offen seit {t}', 'chat open since {t}'],
  m_runs: ['{n} Läufe in 7 Tagen, {g} grün', '{n} runs in 7 days, {g} green'],
  m_runs_only: ['{n} Läufe in 7 Tagen', '{n} runs in 7 days'],
  failed: ['fehlgeschlagen', 'failed'],
  unpriced: ['Ereignis(se) ohne Preis', 'event(s) without a price'],
  no_events: ['Keine Ereignisse im gewählten Zeitraum.', 'No events in the chosen period.'],
  log_empty: ['Noch keine Einträge.', 'No entries yet.'],
  error_short: ['fehler', 'error'],
  default_model: ['(Standard)', '(default)'],
  tokens: ['Tokens', 'tokens'],
  usage_note: [
    'Nur Metadaten (usage.jsonl im Konfigurationsordner), nie Prompt- oder Antworttext.',
    'Metadata only (usage.jsonl in the config folder), never the text of a prompt or an answer.'],
  jobs: ['Aufträge', 'Jobs'],
  rule_title: ['Modelle', 'Models'],
  rule_placeholder: ['z. B. bevorzugt Opus, kein Fable', 'e.g. prefer Opus, no Fable'],
  rule_hint: [
    'Gilt für die Programme der Familie auf diesem Rechner. Sitzungen der Claude-App lesen das nur und sind nicht gesperrt.',
    'For the programs of the family on this machine. Sessions of the Claude app only read it and are not blocked.'],
  rule_none: ['Keine Vorgabe: jedes Modell ist erlaubt.', 'No rule: every model is allowed.'],
  rule_now: ['Gilt: ', 'In force: '],
  rule_would: ['Würde gelten: ', 'Would be in force: '],
  rule_off: ['{names} aus', '{names} off'],
  rule_only: ['nur {names}', 'only {names}'],
  rule_prefer: ['bevorzugt {names}', '{names} preferred'],
  rule_conflicts: ['Widerspruch bei {names}', 'contradiction about {names}'],
  rule_since: ['seit ', 'since '],
  rule_local: ['lokal', 'local'],
  rule_unread: ['Nicht verstanden: „{text}“.', 'Not understood: “{text}”.'],
  rule_asks: ['Nur nach Rückfrage: {models}.', 'Only after a question: {models}.'],
  rule_unreadable: ['Nicht lesbar, kein Cloud-Modell startet von selbst: ', 'Not readable, no cloud model starts by itself: '],
  rule_changed: ['Inzwischen geändert, nichts gespeichert. ', 'Changed meanwhile, nothing was saved. '],
  rule_against: [
    'Die Vorgabe „{text}“ ist dagegen. {model} trotzdem starten?',
    'The model rule “{text}” is against it. Start {model} anyway?'],
  rule_gone: ['Die Vorgabe ist nicht lesbar. {model} trotzdem starten?', 'The model rule is not readable. Start {model} anyway?'],
  jobs_empty: [
    'Keine Aufträge. tasks-desktop und tasks.nvim können hier eine Task übergeben.',
    'No jobs. tasks-desktop and tasks.nvim can hand over a task here.'],
  job_text: ['Text des Auftrags', 'Text of the job'],
  job_model: ['Modell des Auftrags', 'Model of the job'],
  job_model_placeholder: ['Modell (leer = Standard: {model})', 'Model (empty = default: {model})'],
  run: ['▸ Ausführen', '▸ Run'],
  dismiss: ['Wegräumen', 'Put away'],
  job_send_anyway: ['Trotzdem an dieses Modell senden', 'Send it to this model anyway'],
  job_private_question: [
    'Der Bereich {area} ist privat. {model} läuft nicht sicher lokal: soll die Task trotzdem dorthin?',
    'The area {area} is private. {model} is not known to run locally: shall the task go there anyway?'],
  job_settings: ['Einstellungen der Aufträge', 'Settings of the jobs'],
  jobs_accept: ['Aufträge von Apps der Familie annehmen', 'Take jobs from the apps of the family'],
  private_areas: ['Private Bereiche:', 'Private areas:'],
  private_areas_placeholder: ['Bereiche, durch Komma getrennt', 'areas, separated by commas'],
  job_settings_saved: ['Gespeichert.', 'Saved.'],
  settings_lost: ['Deine Einstellungen gelten nicht', 'Your settings are not in force'],
  settings_unreadable: [
    'config.json ist nicht lesbar (hält ein anderes Programm sie offen?). Bis sie es ist, nimmt ' +
      'ai-desktop keine Aufträge an, und nur lokale Modelle antworten.',
    'config.json cannot be read (is another program holding it?). Until it can, ai-desktop takes ' +
      'no jobs, and only local models answer.'],
  settings_reset: [
    'config.json war ungültig und liegt jetzt als {file} im Konfigurationsordner. Trage deine eigenen ' +
      'Modelle neu ein, dann unten die privaten Bereiche. Bis du sie speicherst, gilt alles als privat, ' +
      'nur lokale Modelle antworten.',
    'config.json was not valid and is now {file} in the configuration folder. Add your own models ' +
      'again, then your private areas below. Until you save them, all counts as private, only local models answer.'],
  settings_confirm: ['Auftragseinstellungen speichern', 'Save job settings'],
  login_title: ['Nicht angemeldet', 'Not logged in'],
  login_hint: [
    'Öffne das Dashboard über das Tray-Symbol von ai-desktop, die Kachel im Hub, ai-desktop open, ' +
      'den Link in seiner Konsole (Dashboard: …#ticket=…) oder einen Auftrag; nach einem Neustart von ai-desktop gilt ' +
      'die alte Anmeldung nicht mehr.',
    'Open the dashboard from the tray icon of ai-desktop, its tile in the hub, ai-desktop open, the link ' +
      'in its console (Dashboard: …#ticket=…) or a job; after ai-desktop started again, the old login no longer holds.'],
  job_meta: ['{task_id} · Bereich {area} · aus {source} · Art {kind}', '{task_id} · area {area} · from {source} · kind {kind}'],
  job_private: [' · privat', ' · private'],
  job_received: ['Auftrag erhalten: ', 'Job received: '],
  job_status_prefilled: ['Vorbefüllt: nichts läuft, bis du ausführst.', 'Prefilled: nothing runs until you run it.'],
  job_status_needs_confirmation: ['Wartet auf deine Antwort (privater Bereich).', 'Waits for your answer (private area).'],
  job_status_running: ['Läuft...', 'Running...'],
  job_status_done: ['Fertig.', 'Done.'],
  job_status_failed: ['Fehlgeschlagen: ', 'Failed: '],
  job_output_truncated: ['(Ausgabe gekürzt)', '(output cut off)'],
  status_prefilled: ['vorbefüllt', 'prefilled'],
  status_needs_confirmation: ['Rückfrage', 'question'],
  status_running: ['läuft', 'running'],
  status_done: ['fertig', 'done'],
  status_failed: ['fehlgeschlagen', 'failed'],
  status_cancelled: ['abgebrochen', 'cancelled'],
  job_status_cancelled: ['Abgebrochen.', 'Cancelled.'],
  job_runner_agent: [
    'Claude Code mit dem Baustein der tasks-Familie (Brief {brief}, Vertrag {contract}, tasks.nvim {engine})',
    'Claude Code with the brief of the tasks family (brief {brief}, contract {contract}, tasks.nvim {engine})'],
  job_runner_model: ['Eine Antwort von {model}', 'One answer of {model}'],
  image_hint: [
    'Speichert das Bild als Download. Die App, die es bestellt hat, bekommt es dann nicht mehr.',
    'Saves the picture as a download. The app that asked for it can no longer get it then.'],
  image_accept: ['Speichern und annehmen', 'Save and accept'],
  image_reject: ['Ablehnen', 'Reject'],
  image_accepted: ['Bild angenommen.', 'Picture accepted.'],
  image_rejected: ['Bild abgelehnt.', 'Picture rejected.'],
  image_elsewhere: ['Schon anderswo beantwortet: ', 'Already answered elsewhere: '],
  image_none: ['Kein Bild: ', 'No picture: '],
  image_unreadable: ['Bild nicht lesbar: ', 'Picture not readable: '],
  image_mismatch: ['Format oder Größe passt nicht zum Auftrag.', 'its format or size is not that of the job.'],
};

// The first language the browser asks for that the page has; English when it asks for neither.
function pickLanguage(languages) {
  for (const tag of languages || []) {
    const base = String(tag).toLowerCase().split('-')[0];
    if (LANGUAGES.includes(base)) return base;
  }
  return 'en';
}

const LANG = pickLanguage(navigator.languages && navigator.languages.length ? navigator.languages : [navigator.language]);
// Numbers, dates and times in the form of that language.
const LOCALE = LANG === 'de' ? 'de-AT' : 'en-GB';

// t('key', { name: value }) fills {name} in the text; the values are plain text, never HTML.
function t(key, values) {
  if (!STRINGS[key]) throw new Error(`no text ${key}`);
  const text = STRINGS[key][LANGUAGES.indexOf(LANG)];
  return values ? text.replace(/\{(\w+)\}/g, (whole, name) => (name in values ? String(values[name]) : whole)) : text;
}

// Fill the keys of the page. Called once, before app.js reads or writes any of these elements.
function translatePage(root) {
  document.documentElement.lang = LANG;
  root.querySelectorAll('[data-i18n]').forEach((el) => {
    el.textContent = t(el.dataset.i18n);
  });
  for (const attr of ['placeholder', 'aria-label', 'title']) {
    root.querySelectorAll(`[data-i18n-${attr}]`).forEach((el) => {
      el.setAttribute(attr, t(el.getAttribute(`data-i18n-${attr}`)));
    });
  }
}

translatePage(document);
