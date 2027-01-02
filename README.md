![ai-desktop](assets/icons/ai-desktop/png/ai-desktop-128.png)

# ai-desktop

[![wkd](https://img.shields.io/badge/wkd-family-c6ff3d)](https://wkdsteve.github.io/wkd/apps/ai-desktop/)

Local agent-framework server (C++17, `cpp-httplib`). Serves as the backend
for a live dashboard (SSE) and as an ask/stream endpoint for editor
integrations (see [`ai.nvim`](https://github.com/WKDSteve/ai.nvim)'s `ai_desktop` provider, there
`lua/ai/providers/ai_desktop.lua`).

**Status: alpha.** Released in versions (newest: v0.2.0); the interfaces can still change.

*[Deutsche Version](README.de.md)*

## Formerly called loomAI

The program was renamed from loomAI to ai-desktop (the page shows it as "ai", in German as "KI"). What you set up under the
old name keeps working: the variables `LOOMAI_*` (`AI_DESKTOP_*` wins when both are set), the configuration folder
(`%APPDATA%\loomai`, `~/.config/loomai`; it stays in use until a folder `ai-desktop` exists) and the API keys in the
Windows Credential Manager (`loomai/<name>`; read when there is none under `ai-desktop/<name>`, deleted together). The
installer upgrades an installation of loomAI in place and removes its old program file and shortcut. An install made with
`scripts/setup.*` went to `...\loomAI` or `~/.local/share/loomai`; delete that folder and the launcher `loomai` by hand.
The old GitHub address redirects to this repository.

## Get ai-desktop

Releases carry the Windows installer only; Linux and macOS are built from source. CI runs on
GitHub-hosted runners, its jobs side by side (only the Defender check of the install line needs the author's
self-hosted Windows runner); pull requests are checked on GitHub-hosted runners too
([`pr.yml`](.github/workflows/pr.yml)), and so is everything that installs the app (the installer check
and the install line of the rolling build), on throw-away VMs.

[**Download the latest release**](https://github.com/WKDSteve/ai-desktop/releases/latest)
-- `ai-desktop-setup-<version>-x64.exe`, a Windows installer, no compiler or MSYS2
needed. It installs for the current user (no administrator rights), adds a
Start-menu entry, and puts the `ai-desktop` command into new terminals (a starter in
`%LOCALAPPDATA%\appkit-family\bin`, the folder every app of the family shares; see
"The command in the terminal" below).
Start it from the Start menu or with `ai-desktop start --open`; it serves the dashboard on
`http://127.0.0.1:8080/` and runs without a console window: a tray icon shows that it runs (click: the dashboard;
menu: the dashboard, its log, Quit), its output goes to `server.log` in the config folder. Uninstall via
*Settings -> Apps*.

The installer is not code-signed, so Windows SmartScreen may warn ("More info",
then "Run anyway"). Each release also carries a `SHA256SUMS` file (v0.1.0: a
`.sha256` file) to check the download against `Get-FileHash`. Built by
[`.github/workflows/release.yml`](.github/workflows/release.yml) from a pushed
`vX.Y.Z` tag, and verified there by installing, starting and uninstalling it
before it is offered. On Linux/macOS (not built or tested by CI), or to build it
yourself, use the scripts below.

**Check it, then start it** -- for the current user, without administrator rights; nothing runs a script from the
internet:

1. Download the setup and `SHA256SUMS` in the browser: in a
   [release](https://github.com/WKDSteve/ai-desktop/releases/latest) `ai-desktop-setup-<version>-x64.exe`, on the
   [rolling build](https://github.com/WKDSteve/ai-desktop/releases/tag/latest) `ai-desktop-setup-x64.exe` (the
   newest green state of `main`, rebuilt after every green CI run and proven by installing, starting, updating and
   uninstalling it, for trying what is new). The browser marks both as coming from the internet, so Windows checks
   them as any download.
2. Check it in a PowerShell session in the download folder (`$f` is the file you downloaded; a wrong or missing
   checksum says WRONG):

   ```powershell
   $f = 'ai-desktop-setup-x64.exe'; if ((Get-Content .\SHA256SUMS) -match "^$((Get-FileHash .\$f).Hash)\s+\*?$f$") { 'checksum ok' } else { 'checksum WRONG: delete the file' }
   ```

3. Start the setup with a double click and answer its wizard (a shortcut on the desktop is one of its choices).
   SmartScreen asks first, as said above. To update, run a newer setup the same way (stop ai-desktop first if it is
   running).

Every build also carries the install script of appkit's
[release-kit](https://github.com/WKDSteve/appkit/tree/main/release-kit), stamped for this app and the channel: it is
for build machines (the CI runs it on what was just published), not the way a person installs. (v0.1.0 predates it.)

## Installing from source

The setup scripts do everything below in one go: check the prerequisites,
fetch the two header-only dependencies (pinned versions, SHA-256 verified),
build, install, and smoke-test the installed copy against `GET /health`.

Windows (MSYS2/MinGW-w64; CMake >= 3.20 must be installed already):

```powershell
.\scripts\setup.ps1 -InstallDeps -AddToPath
```

`-InstallDeps` pulls gcc, make and OpenSSL via MSYS2's `pacman`, `-AddToPath`
adds the install directory to your user `PATH`. Further switches: `-Prefix`
(default `%LOCALAPPDATA%\ai-desktop`), `-BuildType`, `-Clean`, `-CheckOnly`,
`-SkipInstall`, `-SkipSmokeTest`, `-Uninstall`. Run
`Get-Help .\scripts\setup.ps1 -Detailed` for details. A g++ on `PATH` without
OpenSSL (WinLibs, Strawberry Perl) does not hide a complete MSYS2 toolchain:
the first one with the OpenSSL files is used.

The same entry points the other desktop apps have, for a terminal on a machine
where no setup may be started (build, install with the launcher on `PATH`;
remove both the copy of the scripts and the one of the setup):

```powershell
.\scripts\build-install.ps1 [-BuildOnly] [-NoPath]
.\scripts\uninstall.ps1
```

Linux/macOS (CMake >= 3.20, a C++17 compiler, curl, OpenSSL dev files):

```bash
scripts/setup.sh
```

Options: `--prefix`, `--bin-dir`, `--build-type`, `--clean`, `--check`,
`--skip-install`, `--skip-smoke-test`, `--uninstall` (see `--help`).

The server serves the `dashboard` folder next to its own binary, from any working
directory (`AI_DESKTOP_DASHBOARD_DIR` points it elsewhere). The installed layout is
`<prefix>/app` (binary, dashboard, on Windows the runtime DLLs) plus a launcher --
`<prefix>\ai-desktop.cmd` on Windows, `~/.local/bin/ai-desktop` elsewhere -- that is
the command on `PATH`; on Windows it keeps `app`, and with it the runtime DLLs, off
`PATH`. The scripts never write API keys; set them in your environment (see "Running").

`scripts/setup.ps1` and `scripts/setup.sh` are the developer's way (build from
source, a smoke test that runs the server hidden for a moment); people on Windows
install with the installer of a release.

## Building

Dependencies are header-only and vendored locally into `third_party/` (not
checked into git, see `.gitignore`):

```bash
mkdir -p third_party/nlohmann
curl -sL https://github.com/nlohmann/json/releases/download/v3.11.3/json.hpp \
    -o third_party/nlohmann/json.hpp
curl -sL https://raw.githubusercontent.com/yhirose/cpp-httplib/v0.15.3/httplib.h \
    -o third_party/httplib.h
```

The ModelRouter additionally needs OpenSSL (headers + lib) for the HTTPS
calls to OpenAI/Anthropic/Gemini (`ollama_client` alone wouldn't need it,
but all four backends link into one binary). On MSYS2/mingw64:
`pacman -S mingw-w64-x86_64-openssl` (brings headers plus
`libssl`/`libcrypto`); on Debian/Ubuntu `apt install libssl-dev`.

Then build with CMake:

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j4
```

On Windows with MinGW/g++, pass the generator explicitly if CMake doesn't
pick the right one automatically -- and set `OPENSSL_ROOT_DIR` if CMake
doesn't find the MSYS2 OpenSSL on its own (a separately installed CMake
doesn't search the mingw64 tree by default):

```bash
cmake -B build -G "MinGW Makefiles" -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Debug \
    -DOPENSSL_ROOT_DIR=C:/msys64/mingw64
cmake --build build -j4
```

### The dashboard: what is where

The rail on the left has three areas and the options:

- **Work** is one list of everything that runs or ran: *Needs you* (a job that waits for your click, a picture to
  accept, a paused entry, a branch a run left behind), *Running*, *Planned* (the scheduled runs) and *Ended*. A click
  opens the line in the middle, its facts stand on the right; "+ New question" asks any model by hand.
- **Usage** is a table by provider, and the last events; the filters stand in the side bar.
- **System** shows the connection, the backends and the machines of the pool.
- **Options** has the rule about AI models, the settings of the jobs and the switch of the schedule.

What you open takes one tab; the pin keeps it over a reload. The two side bars fold and can be dragged to size, below
72rem of width they are drawers, and on a phone the rail stands at the bottom. The status bar names the connection, the
backends, what runs, the rule about models and the cost of today; most of its fields open the place they speak of.
F6 goes from one surface to the next.

### Building the dashboard and its checks

`ui/` holds the sources (Svelte, TypeScript, Vite) and takes the frame, its tabs, the status bar and the options from
appkit-ui, the parts the desktop apps of the family share. `dashboard/` is what they build, checked in: the server, its
CMake build and the installer need no Node. After a change in `ui/`:

```bash
cd ui && pnpm install && pnpm check && pnpm build
```

and commit `dashboard/` with it; CI builds it anew and refuses a difference (`pnpm build:check`).

The server sends a strict Content-Security-Policy with every answer: scripts and styles of its own origin only, no
inline script, no inline handler (`onclick=`), no `style` attribute, and Trusted Types refuse any string turned into
HTML except the markup of the components themselves (the policy `svelte-trusted-html`). What an event carries (foreign
text, any local program may send one) becomes text only; `{@html}` is not used. `tests/server-basics.test.mjs` checks
the header and that the page and its sources keep to it.

The dashboard follows the system's light or dark mode. Its colours are the palette of ai's icon in
`ui/src/palette.css`, a generated file that is never edited by hand; every other style only uses its tokens, and
`python tools/check-color-literals.py --root ui/src --tokens ui/src/palette.css` refuses a colour written anywhere
else. `e2e/` checks the page with axe in light and dark, wide and narrow, against the built binary, in the system's
Chrome:

```bash
cd e2e && pnpm install && pnpm test
```

The page speaks English or German: the first language of the browser that is one of the two (`Accept-Language`),
English when it names neither, as the other apps of the family. Its texts live in one place, `ui/src/lib/strings.ts`,
and `e2e/i18n.spec.mjs` checks both languages and the fallback.

## Running

### The command in the terminal

Installing (the setup, the install script of the release-kit, `scripts/build-install.ps1`) makes `ai-desktop` a command in any new
terminal (PowerShell, cmd, Git Bash); the setup and `build-install.ps1` write two small starters,
`ai-desktop.cmd` and `ai-desktop`, into `%LOCALAPPDATA%\appkit-family\bin` and put that folder on the user `PATH`
once (the same folder and the same starters the other apps of the family use; the uninstall takes them back, the
folder and its `PATH` entry with the last one). A terminal that was open during the install does not see the new
`PATH`: open a new one.

```text
ai-desktop                    run the server in this terminal (Ctrl+C ends it); --port <n> as before
ai-desktop start [--open] [--port <n>]
                              start it in the background (Windows: ai-desktop-tray, a tray icon, no console); --open opens the dashboard
ai-desktop stop               end the running server (also: quit)
ai-desktop status [--json]    is it running? port, pid, version; exit 0 running, 1 not running
ai-desktop open [--port <n>]  open the dashboard in the browser, starting the server when needed
ai-desktop hub-wait [--settings]
                              a hook of Claude Code: wakes the session when a message comes in the hub (docs/HUB.md)
ai-desktop hub-limits [--quiet] [--settings]
                              a status line of Claude Code: tells the hub the limits of the account (docs/HUB.md)
ai-desktop hub-local [--model <name>] [--once] [--max-per-hour <n>]
                              a local model as a participant of the hub: it answers with text only (docs/HUB.md)
ai-desktop hub-cloud [--model <name>] [--once] [--max-per-hour <n>]
                              a model through ai-desktop (claude-haiku-5-5) for public messages (docs/HUB.md)
ai-desktop --version | --help
```

Exit codes: `0` done, `1` failed (or, for `status`, not running), `2` wrong use; a starter whose program is gone
ends with `3`. `stop` asks the server on its port with the control secret (`POST /shutdown`, the file
`control.secret` of the config folder), so only a program of the same user can end it. A start whose port is taken
exits 1. `ai-desktop cli-install` / `cli-uninstall` are what the setup calls to write and remove
the starters (`APPKIT_FAMILY_DIR` moves the folder). Not for the Tricentis workstation, where ai-desktop is never
installed.

ai-desktop starts no other program; how it is started, and why it has a tray icon instead of a console window:
[docs/PROCESSES.md](docs/PROCESSES.md).

```bash
./build/ai-desktop      # build/ai-desktop.exe on Windows
```

The build copies `dashboard/` next to the binary; set `AI_DESKTOP_DASHBOARD_DIR=dashboard` to serve the repo's
folder while you edit it.

The server binds `127.0.0.1:8080` (deliberately not `0.0.0.0` -- an editor
companion process shouldn't be accidentally reachable on the LAN). The hub can open a second port, also on
`127.0.0.1`, for sessions on your other computers ([docs/HUB.md](docs/HUB.md)); off by default.

`/ask`/`/ask/stream` route by model-name prefix to one of four backends
(see "ModelRouter" below) -- with no matching prefix (or no `model` at
all), the request goes to local Ollama:

For the Ollama fallback, a local [Ollama](https://ollama.com) instance
must be running (default: `http://127.0.0.1:11434`). A different host can
be set via `AI_DESKTOP_OLLAMA_HOST` (**not** `OLLAMA_HOST` -- that's already
taken by Ollama itself as the Ollama *server's* own bind address, e.g.
`0.0.0.0:11434`, and thus not a valid client target). Ollama counts as a *local* model (the only kind a
private area may use) only while that host is this machine (`localhost`, `127.x.x.x`, `::1`); a host on another
machine, `0.0.0.0` or a value that cannot be read does not, and a private task is then held for your yes. An SSH
tunnel to another machine looks like loopback and counts as local: it cannot be told apart. A model of Ollama's own
cloud (tag `cloud` or `...-cloud`, or one Ollama names a `remote_host` for) never counts as local. Default model via
`AI_DESKTOP_DEFAULT_MODEL` (or the setting `default_model`). If neither is set,
ai-desktop asks Ollama (`GET /api/tags`, kept for 15 s): it takes
`llama3.1:8b-q5_K_M` if that is installed, otherwise the installed model that
was changed last and runs here. With no model installed (or Ollama down) it stays
`llama3.1:8b-q5_K_M` and Ollama's own error says what is missing.

Every Ollama request asks for a context window of 32768 tokens
(`options.num_ctx`). Without one, Ollama uses a default that depends on the
GPU -- 4096 tokens on a 12 GB card -- and a longer prompt does not fail: its
beginning is dropped and the model answers from the rest. Change it with the
setting `ollama_num_ctx` (`PUT /settings`) or `AI_DESKTOP_OLLAMA_NUM_CTX`: a
whole number from 0 to 1048576, `0` sends none (Ollama's own default, or
`OLLAMA_CONTEXT_LENGTH` on the Ollama server, applies). More context costs
VRAM; keep one fixed value, since a request with another one makes Ollama
reload the model.

Each of the three cloud backends needs its own API key as an env var,
otherwise `/ask*` reports a clear configuration error instead of
attempting a request:

| Backend | Model-name prefix | Env var |
|---|---|---|
| OpenAI | `gpt-`, `o1-`, `o3-` | `OPENAI_API_KEY` |
| Anthropic | `claude-` | `ANTHROPIC_API_KEY` |
| Gemini | `gemini-` | `GEMINI_API_KEY` |
| Ollama (local) | anything else / no `model` | -- (see above) |

Each backend's prefix list can be overridden wholesale (comma-separated)
via `AI_DESKTOP_PREFIXES_OPENAI`/`AI_DESKTOP_PREFIXES_CLAUDE`/`AI_DESKTOP_PREFIXES_GEMINI`
-- e.g. `AI_DESKTOP_PREFIXES_OPENAI=gpt-,o1-,o3-,o4-` to pick up a new OpenAI
model family without a rebuild. Read once at startup.

`GET /health` shows which backends are currently configured (presence
check only, never the key value itself). A key that is present can still be
rejected: `catalog_errors` names what the last model listing (`GET /models`)
failed with per backend, from the cache only, so `/health` itself never asks a
provider (empty until something listed the models). Anything shaped like a key
in a provider's message is replaced by `<key>`. The dashboard shows such a
backend with a warning and the reason instead of a tick. `default_model` names
the model a request without `model` goes to (`name`, `source`: `env`,
`config`, `installed` or `builtin`) and whether Ollama has it (`installed`:
`true`, `false`, or `null` if Ollama is not reachable); `false` means every such
request ends in an Ollama error. This is the one thing `/health` asks Ollama
(a local call, 1.5 s limit each for the address, the connection and the answer,
kept for 15 s). The start does not ask Ollama: the server takes requests at once,
also when the machine in `ollama_host` cannot be found. A question to any model
waits at most 10 s for the address of its machine and then fails with a message.

## Found by the other apps (the family)

While it runs, ai-desktop says so in `hub.json` in its config folder (`AI_DESKTOP_CONFIG_DIR`, else
`%APPDATA%\ai-desktop` or `~/.config/ai-desktop`; never the old loomAI folder), in the format of the hubs of
[appkit](https://github.com/WKDSteve/appkit) (`docs/FAMILY.md` there): `app`, `port`, `pid`, `version` and an
`instance` that is new with every start. It holds no secret. The file is written once the port is bound (a second
start whose port is taken leaves the file of the running server alone) and removed when the server ends, also on
Ctrl+C, a closed console window or SIGTERM; a file left by a killed server does not count, since the reader checks
that the process lives. `GET /health` says the same `app`, `version` and `instance`, so a client can tell that
the server on the port is the one the file names.

The installer registers ai-desktop as installed in the family folder of appkit
(`%LOCALAPPDATA%\appkit-family\installed\ai-desktop.json`, `APPKIT_FAMILY_DIR` moves it) and the uninstaller
removes the entry. tasks-desktop reads both to offer handing a task to ai-desktop.

The installer also offers the command `ai-desktop` in any terminal: the task "Run the command ai-desktop in any terminal"
puts `%LOCALAPPDATA%\appkit-family\bin` on the user PATH. It is checked by default, also in a silent setup
(`/SILENT`, `/VERYSILENT`); `/MERGETASKS="!addtopath"` unchecks it. The PATH value keeps its registry type, and the
uninstaller takes the entry back.

Beside `hub.json` lies `control.secret` (also written after the bind, new with every start, readable by the person
only, removed at the end): a family app sends it as `Authorization: Bearer <hex>` with `POST /jobs` to hand over a
task, see [docs/JOBS.md](docs/JOBS.md).

## HTTP API

| Endpoint | Method | Purpose |
|---|---|---|
| `/events` | GET (SSE) | Dashboard events (a job or a scheduled run changed): every connection gets what happens from its start on |
| `/health` | GET | Cheap readiness check |
| `/ask` | POST | A single prompt → full answer (non-streaming) |
| `/ask/stream` | POST | Same as `/ask`, but as an SSE token stream |
| `/usage` | GET | Usage log: events, totals, by provider and by model (see "Usage log") |
| `/usage/events` | POST | Records a usage event from another client (ai.nvim) |
| `/settings` | GET/PUT | Settings and the price table `prices` for the usage view |
| `/jobs` | POST | A family app hands over a task (control secret only, never from a web page; see [docs/JOBS.md](docs/JOBS.md)) |
| `/jobs`, `/jobs/<id>` | GET | The jobs for the dashboard |
| `/jobs/<id>/run`, `/jobs/<id>` | POST, DELETE | Run a job or put it away (the dashboard) |
| `/schedule`, `/schedule/<id>` | GET/PUT/POST/DELETE | Scheduled runs, off by default (changed with a session of the dashboard only; see [docs/SCHEDULE.md](docs/SCHEDULE.md)) |
| `/model-rule`, `/model-rule/preview` | GET/PUT/POST | The rule about AI models, a line of plain text (changed with a session of the dashboard only; see [docs/MODEL-RULE.md](docs/MODEL-RULE.md)) |
| `/hub`, `/hub/remote`, `/hub/archive`, `/hub/participants`, `/hub/orchestrator`, `/hub/handover`, `/hub/request` | GET/PUT/POST/DELETE | The hub between sessions of different accounts, off by default (changed with a session of the dashboard only; see [docs/HUB.md](docs/HUB.md)) |
| `/hub/accounts`, `/hub/participants/<id>/rule` | GET/PUT | The limits of the accounts behind the participants, the strategy and the rules (a session of the dashboard only) |
| `/hub/me`, `/hub/messages`, `/hub/messages/ack`, `/hub/wait`, `/hub/report`, `/hub/candidates`, `/hub/handover` | GET/POST | A participant of the hub reads and sends messages (its own secret only, never from a web page) |
| `/mcp` | POST | The same as an MCP server: a session of Claude Code or another client connects to the hub (see [docs/HUB.md](docs/HUB.md)) |
| `/session` | POST | The dashboard trades the ticket of its address for a session token |
| `/session/ticket` | POST | A one-time ticket for a program with the control secret that opens the dashboard |
| `/shutdown` | POST | Ends the server (`ai-desktop stop`); the control secret only |
| `/keys`, `/keys/<provider>` | GET/PUT/DELETE | The API keys kept for the cloud backends (the values are never sent back) |
| `/models`, `/models/info` | GET | The models of the backends, and the details of one |
| `/models/custom`, `/models/custom/<id>` | GET/POST/DELETE | Models of your own, also of an OpenAI-compatible server |
| `/machines` | GET | The computers of the pool (read only) |
| `/jobs/branches`, `/jobs/branches/discard` | GET/POST | The branches jobs left behind, and putting one away |

The routes with an effect, and those that read jobs or settings (`/events`, `/usage`, `/settings`,
`/keys`, `/models/custom`, `/schedule`, `/hub`, `/jobs` but `POST /jobs`), want `Authorization: Bearer` with the
control secret or a session token of the dashboard. `/ask`, `/ask/stream` and `/usage/events` want it with the setting
`ask_proof` = `require` (`AI_DESKTOP_ASK_PROOF`); the default `warn` answers a request without it and names the route once
in the log. ai.nvim sends the control secret. The dashboard logs in with the link ai-desktop opens from its
tray icon, from `ai-desktop open` or for a job, or the one it prints in a console
(`Dashboard: http://127.0.0.1:<port>/#ticket=...`); see "The login of the dashboard" in
[docs/JOBS.md](docs/JOBS.md).

`/health`:

```json
{
  "status": "ready",
  "model_router_ready": true,
  "backends": { "ollama": true, "openai": true, "anthropic": false, "gemini": false },
  "catalog_errors": { "openai": "openai: HTTP 401: Incorrect API key provided: <key>. ..." },
  "app": "ai-desktop",
  "version": "0.1.0",
  "instance": "0123456789abcdef0123456789abcdef"
}
```

`/ask` -- request:

```json
{ "prompt": "...", "system": "optional", "model": "optional", "timeout_ms": 60000 }
```

`timeout_ms` defaults to 60000 for the three cloud backends and 120000 for
Ollama (a local model can take several seconds just to load on a cold
first request) -- only when the request omits it.

`project` (optional, also for `/ask/stream`) is the absolute path of a project folder. Its profile goes ahead of
`system`: `AGENTS.md`, or `CLAUDE.md` when there is no `AGENTS.md`, and `USER.md`. Only these files right in the folder
are read; what they import or link to is not. The answer names them (`"profile": ["AGENTS.md", "USER.md"]`; a stream
sends that as its first event), and so does the line of the usage log, never their text or the path.

- The request needs `Authorization: Bearer` with the control secret or a session token, else `401`: it reads your files.
- The files may have 32 KiB together. More, no such file, a link that leads out of the project, a network path
  (`\\server\...`) or text that is not UTF-8 is answered with `400` and the reason.
- A project below a folder with the name of a private area (setting `private_areas`) goes to local models only, else
  `403`. Any other project's profile goes to the model you name, a cloud model included.
- Ollama is told not to cut such a prompt: when it does not fit into the context, you get the error instead of an
  answer without the profile.

`/ask` -- response (`200`):

```json
{ "text": "...", "provider": "ai_desktop", "stop_reason": "stop", "usage": { "prompt_tokens": 37, "completion_tokens": 3 } }
```

`/ask` -- error (`4xx`/`5xx`):

```json
{ "error": { "message": "ollama: connection refused" } }
```

`/ask/stream` -- SSE, one JSON object per `data:` line, terminated by
`data: [DONE]`. An error mid-stream is sent as a regular SSE event
(`data: {"error":{"message":"..."}}`), not as an aborted connection:

```
data: {"delta": "Hello"}

data: {"delta": ", world"}

data: [DONE]
```

The motivation for this contract (what `ai.nvim` requires from a provider)
lives in `ai.nvim`'s `lua/ai/providers/ai_desktop.lua` (the module doc comment
at the top of the file).

### Usage log

Every `/ask` and `/ask/stream` request leaves one line in `usage.jsonl` in the
configuration folder (the folder of `config.json`, including the loomAI
fallback). **Metadata only**: provider, model, token counts, duration and
outcome -- never the prompt, the system text or the answer. The dashboard's
"Nutzung" section reads it (filtered by provider and time span; while a
provider is chosen, an x in the choice takes it away in one click, as do Delete
and Backspace); `ai.nvim` reports its own requests to the other providers
through `POST /usage/events`. One event:

```json
{ "ts": "2026-10-30T12:34:56Z", "source": "ai-desktop", "provider": "anthropic", "model": "claude-haiku-4-5",
  "stream": false, "ok": true, "error_kind": "backend_error (only when ok is false)",
  "prompt_tokens": 37, "completion_tokens": 3, "duration_ms": 812 }
```

`provider` is the backend the ModelRouter picked (`ollama`, `openai`,
`anthropic`, `gemini`, `openai-compatible`); `error_kind` is `cancelled` (a job that was stopped), `backend_error`,
`invalid_request`, `no_key`, `context_overflow` or `internal_error`. A streamed request is logged
with zero tokens (the streaming backends report none). The request's `model`
is stored as given, cut to 200 characters; one with a control character is
stored as `(invalid)`. A line of the file that does not parse, or whose fields
have the wrong type, is skipped when reading.

`POST /usage/events` takes an event without `ts` and `source` (the server
stamps the time; `source` defaults to `ai.nvim`, a given string is kept, 32
characters at most). `provider` and `model` are required, the numbers must not
be negative, the body may not exceed 4 KiB, and a body that carries a field
named `prompt`, `text`, `system`, `messages`, `input`, `output`, `content` or
`response` is refused with `400` naming the field -- the log must never hold
conversation text. Answer: `200 {"ok":true}`.

`GET /usage?provider=<id>&since=<ISO>&until=<ISO>&limit=<n>` answers with the
newest matching events (`limit` default 200, at most 2000) and the sums over
*all* matching events; `provider` matches exactly, `since`/`until` are
inclusive on `ts` and must have exactly the stored shape
`YYYY-MM-DDTHH:MM:SSZ` (UTC, whole seconds, no offset -- any other ISO 8601
spelling is refused with `400`, because the comparison is a string
comparison), no filter means everything:

```json
{ "events": [ ... newest first ... ],
  "totals": { "requests": 12, "ok": 11, "failed": 1, "prompt_tokens": 4821, "completion_tokens": 930,
              "cost_usd": 0.0123, "unpriced": 0 },
  "by_provider": { "anthropic": { "requests": 7, "prompt_tokens": 3000, "completion_tokens": 600, "cost_usd": 0.0105, "unpriced": 0 } },
  "by_model": { "claude-haiku-4-5": { ... same shape ... } } }
```

Costs come from the price table `prices` in the settings (USD per million
tokens): `GET /settings` reports it beside `settings`, `PUT /settings
{"prices": {"<model>": {"input_per_mtok": 1.0, "output_per_mtok": 5.0}}}`
overrides or adds a model (`null` for a model drops the override, `null` for
`prices` drops them all). A model is matched exactly first, else by the longest
key that is a prefix of its name; Ollama models cost nothing. Built-in defaults
cover the common OpenAI, Anthropic and Gemini models as priced in 2026-10 --
prices change, so check them against the providers' pages. As soon as one event
in a group has no price, that group's `cost_usd` is `null` and `unpriced`
counts those events: no silent partial sums.

## ModelRouter

`/ask`/`/ask/stream` dispatch by model-name prefix to one of four backend
clients (`src/{ollama,openai,anthropic,gemini}_client.{hpp,cpp}`), see the
table above. Deliberately prefix-based routing instead of an explicit
`provider` field in the request: the HTTP contract stays unchanged (no
adjustment needed in `ai.nvim`'s `ai-desktop.lua`). Every cloud client
defensively handles an error mid-stream (see `model_client.hpp`'s
`error_text`/`recover_error_body`) -- an auth error response from
OpenAI/Anthropic/Gemini sometimes comes back as a raw, non-SSE-shaped JSON
body with no trailing newline instead of an SSE event; verified live
against all three real APIs (including a deliberately invalid test key to
trigger the error path), not just assumed.

The Gemini client additionally recognizes a safety/policy block returned
by Google (`promptFeedback.blockReason` with no `candidates`, a normal
`200` response with no `error` field) and reports it as an error
(`gemini: prompt blocked (SAFETY)` or similar) instead of an empty
success. `model` is also restricted to a safe character set
(`[A-Za-z0-9._-]`) for the Gemini client before it lands in the request
URL -- unlike OpenAI/Anthropic, which send `model` safely inside the JSON
body, Gemini builds the path directly from the model name
(`/v1beta/models/<model>:generateContent`).

### Fallback chain

A request may fall back from one model to the next, e.g. local Ollama first, then a cloud model. Two ways to name
the chain:

- per request: `"model": "llama3.1:8b", "fallback": ["claude-haiku-4-5"]` (up to 7 more models; the request opts in);
- as the default: the setting `fallback_chain` (`PUT /settings`, `AI_DESKTOP_FALLBACK_CHAIN`), comma-separated,
  e.g. `llama3.1:8b,claude-haiku-4-5` (up to 8 models). It answers a request that names **no** model.

A model the client names without a `fallback` list never falls back to another one: a silent switch to a cloud model
costs money. An error, a timeout or an unreachable backend moves to the next model; a missing API key or a refused
request moves on too, without a cooldown. A stream falls back only while it has sent no text yet. The answer of a chain
request carries `model` (the model that answered) and, after a switch, `fallback_from`
(`[{"model", "error_kind"}]`); a stream announces each try as an event `{"model": "...", "fallback_from": [...]}`
ahead of its text. The usage log line of the request names the model that answered and `fallback_from` (the first
model that failed).

A prompt that is larger than the context of a model (`error_kind` `context_overflow`) says nothing about the backend: it
starts no cooldown, and only a model known to have a larger context is tried after it. If there is none, the request
fails and the message says so; nothing is cut or summarized. Ollama itself drops the beginning of such a prompt without
a word, so a chain asks it to refuse instead (`"truncate": false`); a request without a chain keeps Ollama's way.
ai-desktop knows the size from the error, from the lists of Anthropic and Gemini, and from Ollama (at most
`ollama_num_ctx`). OpenAI and OpenAI-compatible servers list none: add such a model with its size
(`POST /models/custom` with `"context_length": 128000`), or it is passed over after an overflow.
An overflow is recognized by the wording of the known servers (Ollama and llama.cpp, OpenAI, Anthropic, Gemini); one that
says it in other words counts as a failed backend: a cooldown, and the next model of the chain is tried.

A backend that failed sits out a cooldown: `fallback_cooldown_s` seconds (default 30, `AI_DESKTOP_FALLBACK_COOLDOWN_S`),
doubling with every failure in a row up to 10 minutes, ended by the first success. If every model of a chain cools
down, the one that is due first is tried. `/health` shows `fallback.chain`, `fallback.cooldown_s` and
`fallback.cooling` (`[{"model", "failures", "retry_in_s"}]`). The cooldown lives in the running server only.

## A Claude chat on a pool machine

"System" in the dashboard shows the computers of the pool of
[testing.nvim](https://github.com/WKDSteve/testing.nvim). ai-desktop only reads that list: it starts no job there and
hands no key to them. A task that should run on such a computer gets an ordinary Claude session on the machine
itself, signed in there, and the result comes back as a branch:

- The session works in clones of public repositories only. No private repository, no signing key and no API key goes
  to the machine.
- It commits to a branch `esp/<topic>` and pushes that branch, never `main` and never a tag. What is not committed is
  not part of the result.
- It starts heavy runs only while no test run holds the machine (`~/jobs/lock` is free).
- The PC lands the branch. Read the changes first, then sign them with the key of the PC, check and push:

```bash
git fetch origin
git log -p origin/main..origin/esp/<topic>
git switch -c land-<topic> origin/esp/<topic>
git rebase --force-rebase --gpg-sign origin/main
git log --format='%G? %h %s' origin/main..HEAD
git push origin HEAD:main
```

`--force-rebase` signs the commits even when the branch already sits on top of `main`. Every line of the `git log`
before the push has to start with `G`; run the tests of the repository between the two.

## Status / what's missing

- The server needs no API key of its own; the routes with an effect want a proof (see "HTTP API"). `127.0.0.1`-only binding
  alone doesn't stop a web page open in the same browser from firing
  requests at it though, so every request is additionally checked against
  its `Origin` header: a request whose `Origin` names a foreign page is
  rejected with `403` before it reaches any route handler (a browser
  cannot forge or omit that header for a genuinely cross-origin request).
  curl-based clients (`ai.nvim`'s `ai-desktop.lua`, plain `curl`) send no
  `Origin` header at all and are unaffected; the three cloud *backends*
  obviously still need their own keys, see above. Every request must also
  name this server in its `Host` header (`127.0.0.1`, `localhost` or
  `[::1]` with its port), else `403`: a page under a name of its own that
  resolves to 127.0.0.1 (DNS rebinding) is same-origin to the browser and
  sends no `Origin` on a GET, but it cannot hide the name it asked for.
- Jobs from the family apps: `POST /jobs` takes the control secret only, a new one at
  every start in `control.secret` of the config folder, readable by the person only. A job stands in the dashboard
  (prefilled or running), a private area (setting `private_areas`) goes to a cloud model only after a yes, and the
  setting `jobs` turns them off. A job runs on `claude-code` unless it names another model: Claude Code headless
  (`claude -p`, the settings `claude_cli` / `tasks_cli` or `PATH`) with the brief of the tasks family from
  `tasks agent-brief`, so the agent claims and finishes the task itself; Stop ends its whole process tree. Without
  Claude Code or the tasks command the job answers once and says why. A job of the kind `review-done` checks a
  finished task against its acceptance read-only (the diffs of its commits in the prompt, no writing tools) and
  answers with a "Prüfung" section that the caller adds only after a yes; `prepare-decision` prepares a task that
  waits for a decision the same way (options with consequences, a recommendation, open questions to answer with one
  choice; the person decides); `split-plan` proposes the task drafts a plan still needs, which the caller creates
  only when ticked; `draft-task` turns a free text into the fields of a new task (one answer without tools, checked
  against the values of the vault, private until the area is chosen; the form creates it); `path-questions` proposes
  questions for the self check of a learning path the same way, taken one by one by the person; `path-xp` proposes the
  XP of its points, each with a reason, and rewards for its levels, changed and taken by the person; `image` draws a
  small badge from a short prompt: an SVG of a local model by default (checked, shown as `<img>` only), OpenAI's
  gpt-image only with the setting `image_backend = openai`, kept as a file until the caller accepts it (it gets the
  bytes) or rejects it (the file goes). Contract and threat model:
  [docs/JOBS.md](docs/JOBS.md); the programs ai-desktop starts: [docs/PROCESSES.md](docs/PROCESSES.md).
- Scheduled runs: a prompt (with the open tasks, if wanted) that a model answers at set times while ai-desktop runs. Off
  until the person turns on the switch and the entry, a local model unless they said yes to another one, no tools, a
  stop that hangs up, the price of every run: [docs/SCHEDULE.md](docs/SCHEDULE.md).
- The hub: sessions of different accounts and providers pass messages to each other, one of them holds the role that hands
  out the work. Off by default, on this computer only unless you let your other computers in over Tailscale; you set it up on a page of the dashboard, a session connects over MCP, and a message wakes it. It shows the
  limits of the accounts and recommends which one gets the next work, and the role is handed over
  with a report:
  [docs/HUB.md](docs/HUB.md).

<!-- connections:begin (written by the app-icons tool of the workshop; change integrations.json there, not this block) -->
## Connections

![ai-desktop: what it uses and what uses it](assets/graphs/ai-desktop.png)

**Used by**

- [ai.nvim](https://github.com/WKDSteve/ai.nvim): The `ai_desktop` provider of ai.nvim sends its ask and stream requests (`/ask`, `/ask/stream`) to a local ai-desktop server. ([picture](assets/graphs/pair/ai.nvim--ai-desktop.png))
- [docmap-desktop](https://github.com/WKDSteve/docmap-desktop): The agent of docmap-desktop asks a local ai-desktop server (`GET /health`, `POST /ask`). ([picture](assets/graphs/pair/docmap-desktop--ai-desktop.png))
- [hub-desktop](https://github.com/WKDSteve/hub-desktop): hub-desktop shows ai-desktop as a tile and starts it. ([picture](assets/graphs/pair/hub-desktop--ai-desktop.png))
<!-- connections:end -->

## Release channels

The rolling build has one channel, `latest`: the newest commit of `main` whose CI is green, rebuilt after every
green CI run and only ever moving forward. Releases are separate (`vX.Y.Z`). The channels an app has switched on
are the `channels:` line of the prepare step in `.github/workflows/rolling.yml`; `nightly` (the tip of `main`) and
`stable` (a `latest` that has stayed up for 14 days) are not switched on.
