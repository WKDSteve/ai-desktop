![ai-desktop](assets/icons/ai-desktop/png/ai-desktop-128.png)

# ai-desktop

Lokaler Agenten-Framework-Server (C++17, `cpp-httplib`). Dient als Backend für
ein Live-Dashboard (SSE) und als Ask/Stream-Endpoint für Editor-Integrationen
(siehe [`ai.nvim`](https://github.com/WKDSteve/ai.nvim)s `ai_desktop`-Provider,
dort `lua/ai/providers/ai_desktop.lua`).

**Status: Alpha.** In Versionen veröffentlicht (zuletzt v0.2.0); die Schnittstellen können sich noch ändern.

*[English version](README.md)*

## Früher loomAI

Das Programm heißt nicht mehr loomAI, sondern ai-desktop (die Seite zeigt "KI", in anderen Sprachen "ai"). Was unter dem
alten Namen eingerichtet wurde, gilt weiter: die Variablen `LOOMAI_*` (`AI_DESKTOP_*` gilt vor ihnen), der
Konfigurationsordner (`%APPDATA%\loomai`, `~/.config/loomai`; er bleibt in Gebrauch, bis es einen Ordner `ai-desktop`
gibt) und die API-Schlüssel im Windows-Anmeldeinformationsmanager (`loomai/<name>`; sie werden gelesen, wenn es keinen
unter `ai-desktop/<name>` gibt, und zusammen gelöscht). Der Installer aktualisiert eine Installation von loomAI an Ort
und Stelle und entfernt ihre alte Programmdatei und ihre Verknüpfung. Eine Installation mit `scripts/setup.*` lag unter
`...\loomAI` oder `~/.local/share/loomai`; diesen Ordner und das Startskript `loomai` löscht man von Hand. Die alte
GitHub-Adresse leitet auf dieses Repository um.

## ai-desktop herunterladen

Releases enthalten nur den Windows-Installer; Linux und macOS werden aus dem Quelltext gebaut. Die CI
läuft auf von GitHub gehosteten Runnern, ihre Jobs nebeneinander (nur die Defender-Prüfung der Install-Zeile
braucht den selbst gehosteten Windows-Runner des Autors); auch Pull Requests werden auf von GitHub
gehosteten Runnern geprüft ([`pr.yml`](.github/workflows/pr.yml)), ebenso alles, was die App installiert
(die Prüfung des Installers und die Install-Zeile des Rolling-Builds), auf Wegwerf-VMs.

[**Neuestes Release herunterladen**](https://github.com/WKDSteve/ai-desktop/releases/latest)
-- `ai-desktop-setup-<version>-x64.exe`, ein Windows-Installer, ohne Compiler oder
MSYS2. Er installiert für den aktuellen Benutzer (keine Administratorrechte),
legt einen Startmenü-Eintrag an und macht `ai-desktop` zum Befehl in neuen Terminals (ein
Starter in `%LOCALAPPDATA%\appkit-family\bin`, dem Ordner, den alle Apps der Familie teilen; siehe „Der Befehl im
Terminal“ unten). Start über das Startmenü oder mit `ai-desktop start --open`; das Dashboard
läuft dann auf `http://127.0.0.1:8080/`, ohne Konsolenfenster: ein Tray-Symbol zeigt, dass der Server läuft (Klick:
das Dashboard; Menü: Dashboard, Log, Beenden), seine Ausgabe steht in `server.log` im Config-Ordner. Deinstallation
über *Einstellungen -> Apps*.

Der Installer ist nicht codesigniert, Windows SmartScreen kann deshalb warnen
("Weitere Informationen", dann "Trotzdem ausführen"). Jedes Release enthält
außerdem eine `SHA256SUMS`-Datei (v0.1.0: eine `.sha256`-Datei), um den
Download mit `Get-FileHash` zu prüfen.
Gebaut von [`.github/workflows/release.yml`](.github/workflows/release.yml)
aus einem gepushten Tag `vX.Y.Z` und dort vor der Freigabe durch Installieren,
Starten und Deinstallieren geprüft. Unter Linux/macOS (von der CI weder gebaut noch
getestet) oder zum Selbstbauen die Skripte unten verwenden.

**Prüfen, dann starten** -- für den aktuellen Benutzer, ohne Administratorrechte; kein Skript aus dem Internet
wird ausgeführt:

1. Setup und `SHA256SUMS` im Browser herunterladen: in einem
   [Release](https://github.com/WKDSteve/ai-desktop/releases/latest) `ai-desktop-setup-<version>-x64.exe`, im
   [Rolling-Build](https://github.com/WKDSteve/ai-desktop/releases/tag/latest) `ai-desktop-setup-x64.exe` (der
   neueste grüne Stand von `main`, nach jedem grünen CI-Lauf neu gebaut und durch Installieren, Starten,
   Aktualisieren und Deinstallieren geprüft, zum Ausprobieren des Neuesten). Der Browser markiert beide als „aus dem
   Internet“, Windows prüft sie also wie jeden Download.
2. In einer PowerShell-Sitzung im Download-Ordner prüfen (`$f` ist die heruntergeladene Datei; eine falsche oder
   fehlende Prüfsumme meldet WRONG):

   ```powershell
   $f = 'ai-desktop-setup-x64.exe'; if ((Get-Content .\SHA256SUMS) -match "^$((Get-FileHash .\$f).Hash)\s+\*?$f$") { 'checksum ok' } else { 'checksum WRONG: delete the file' }
   ```

3. Das Setup per Doppelklick starten und seinen Assistenten beantworten (eine Verknüpfung auf dem Desktop ist eine
   seiner Auswahlen). SmartScreen fragt vorher, wie oben beschrieben. Zum Aktualisieren ein neueres Setup ebenso
   ausführen (ai-desktop vorher beenden, falls es läuft).

Jeder Build enthält außerdem das Installationsskript des
[Release-Kits](https://github.com/WKDSteve/appkit/tree/main/release-kit) von appkit, für diese App und den Kanal
gestempelt: Es ist für Build-Maschinen (die CI führt es auf dem gerade Veröffentlichten aus), nicht der Weg, auf dem
ein Mensch installiert. (v0.1.0 ist älter und hat es nicht.)

## Aus dem Quellcode installieren

Die Setup-Skripte erledigen alles Folgende in einem Rutsch: Voraussetzungen
prüfen, die beiden Header-only-Abhängigkeiten holen (feste Versionen,
SHA-256-geprüft), bauen, installieren und die installierte Kopie per
`GET /health` testen.

Windows (MSYS2/MinGW-w64; CMake >= 3.20 muss schon installiert sein):

```powershell
.\scripts\setup.ps1 -InstallDeps -AddToPath
```

`-InstallDeps` installiert gcc, make und OpenSSL über MSYS2s `pacman`,
`-AddToPath` trägt das Installationsverzeichnis in den User-`PATH` ein. Weitere
Schalter: `-Prefix` (Standard `%LOCALAPPDATA%\ai-desktop`), `-BuildType`, `-Clean`,
`-CheckOnly`, `-SkipInstall`, `-SkipSmokeTest`, `-Uninstall`. Details:
`Get-Help .\scripts\setup.ps1 -Detailed`.

Linux/macOS (CMake >= 3.20, C++17-Compiler, curl, OpenSSL-Dev-Dateien):

```bash
scripts/setup.sh
```

Optionen: `--prefix`, `--bin-dir`, `--build-type`, `--clean`, `--check`,
`--skip-install`, `--skip-smoke-test`, `--uninstall` (siehe `--help`).

Der Server liefert `./dashboard` relativ zu seinem Arbeitsverzeichnis aus,
deshalb ist das installierte Layout `<prefix>/app` (Binary, Dashboard, unter
Windows die Runtime-DLLs) plus ein Launcher -- `<prefix>\ai-desktop.cmd` unter
Windows, sonst `~/.local/bin/ai-desktop` --, der ihn aus dem richtigen Verzeichnis
startet. ai-desktop also über den Launcher starten, nicht `app/ai-desktop` direkt. Die
Skripte schreiben nie API-Keys; die kommen in die Umgebung (siehe "Starten").

## Bauen

Abhängigkeiten sind Header-only und werden lokal in `third_party/` abgelegt
(nicht in Git, siehe `.gitignore`):

```bash
mkdir -p third_party/nlohmann
curl -sL https://github.com/nlohmann/json/releases/download/v3.11.3/json.hpp \
    -o third_party/nlohmann/json.hpp
curl -sL https://raw.githubusercontent.com/yhirose/cpp-httplib/v0.15.3/httplib.h \
    -o third_party/httplib.h
```

Zusätzlich braucht der ModelRouter OpenSSL (Header + Lib), für die HTTPS-Calls
gegen OpenAI/Anthropic/Gemini (`ollama_client` allein bräuchte es nicht, aber
alle vier Backends werden in einem Binary gelinkt). Unter MSYS2/mingw64:
`pacman -S mingw-w64-x86_64-openssl` (bringt Header + `libssl`/`libcrypto`
mit); unter Debian/Ubuntu `apt install libssl-dev`.

Danach mit CMake bauen:

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j4
```

Unter Windows mit MinGW/g++ explizit den Generator angeben, falls CMake nicht
automatisch das Richtige wählt -- und `OPENSSL_ROOT_DIR` setzen, falls CMake
das MSYS2-OpenSSL nicht von selbst findet (ein separat installiertes CMake
sucht standardmäßig nicht im mingw64-Baum):

```bash
cmake -B build -G "MinGW Makefiles" -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Debug \
    -DOPENSSL_ROOT_DIR=C:/msys64/mingw64
cmake --build build -j4
```

### Das Dashboard: was wo steht

Die Leiste links hat drei Bereiche und die Optionen:

- **Arbeit** ist eine Liste von allem, was läuft oder lief: *Braucht dich* (ein Auftrag, der auf deinen Klick wartet, ein
  Bild zum Annehmen, ein pausierter Eintrag, ein Branch, den ein Lauf hinterlassen hat), *Läuft*, *Geplant* (die
  geplanten Läufe) und *Beendet*. Ein Klick öffnet die Zeile in der Mitte, ihre Angaben stehen rechts; „+ Neue Frage“
  fragt ein beliebiges Modell von Hand.
- **Nutzung** ist eine Tabelle je Provider, dazu die letzten Ereignisse; die Filter stehen in der Seitenleiste.
- **System** zeigt die Verbindung, die Backends und die Maschinen des Pools.
- **Optionen** enthält die Vorgabe zu KI-Modellen, die Einstellungen der Aufträge und den Schalter des Zeitplans.

Was du öffnest, bekommt einen Reiter; die Nadel behält ihn über ein Neuladen. Die beiden Seitenleisten lassen sich
einklappen und in der Breite ziehen, unter 72rem Breite sind sie Schubladen, und am Handy steht die Leiste unten. Die
Statusleiste nennt die Verbindung, die Backends, was läuft, die Vorgabe zu Modellen und die Kosten von heute; die meisten
Felder öffnen die Stelle, von der sie sprechen. F6 geht von einer Fläche zur nächsten.

### Das Dashboard bauen und prüfen

`ui/` enthält die Quellen (Svelte, TypeScript, Vite) und nimmt den Rahmen, seine Reiter, die Statusleiste und die Optionen
aus appkit-ui, den gemeinsamen Teilen der Desktop-Apps der Familie. `dashboard/` ist, was sie bauen, und eingecheckt: der
Server, sein CMake-Build und der Installer brauchen kein Node. Nach einer Änderung in `ui/`:

```bash
cd ui && pnpm install && pnpm check && pnpm build
```

und `dashboard/` mit committen; die CI baut es neu und lehnt einen Unterschied ab (`pnpm build:check`).

Das Dashboard folgt dem hellen oder dunklen Modus des Systems. Seine Farben sind die Palette des ai-Icons in
`ui/src/palette.css`, einer erzeugten Datei, die nie von Hand geändert wird; alle anderen Stile nutzen nur deren Tokens,
und `python tools/check-color-literals.py --root ui/src --tokens ui/src/palette.css` lehnt eine Farbe an jeder anderen
Stelle ab. `e2e/` prüft die Seite mit axe hell und dunkel, breit und schmal, gegen das gebaute Programm, im Chrome des
Systems:

```bash
cd e2e && pnpm install && pnpm test
```

Die Seite spricht Englisch oder Deutsch: die erste Sprache des Browsers, die eine der beiden ist (`Accept-Language`),
Englisch, wenn er keine davon nennt, wie die übrigen Apps der Familie. Ihre Texte liegen an einer Stelle,
`ui/src/lib/strings.ts`, und `e2e/i18n.spec.mjs` prüft beide Sprachen und den Rückfall.

## Starten

### Der Befehl im Terminal

Jede Installation (Setup, Installationsskript des Release-Kits, `scripts/build-install.ps1`) macht `ai-desktop` zum Befehl in jedem neuen
Terminal (PowerShell, cmd, Git Bash): Setup und `build-install.ps1` schreiben zwei kleine Starter,
`ai-desktop.cmd` und `ai-desktop`, nach `%LOCALAPPDATA%\appkit-family\bin` und nehmen diesen Ordner einmal in den
Benutzer-`PATH` auf (derselbe Ordner und dieselben Starter wie bei den anderen Apps der Familie; die Deinstallation
nimmt sie zurück, mit dem letzten auch den Ordner und seinen `PATH`-Eintrag). Ein Terminal, das bei der Installation
offen war, sieht den neuen `PATH` nicht: ein neues öffnen.

```text
ai-desktop                    den Server in diesem Terminal laufen lassen (Strg+C beendet ihn); --port <n> wie bisher
ai-desktop start [--open] [--port <n>]
                              im Hintergrund starten (Windows: ai-desktop-tray, Tray-Symbol, keine Konsole); --open öffnet das Dashboard
ai-desktop stop               den laufenden Server beenden (auch: quit)
ai-desktop status [--json]    läuft er? Port, PID, Version; Exit 0 läuft, 1 läuft nicht
ai-desktop open [--port <n>]  das Dashboard im Browser öffnen, den Server bei Bedarf starten
ai-desktop hub-wait [--settings]
                              ein Hook von Claude Code: weckt die Sitzung, wenn im Hub eine Nachricht kommt (docs/HUB.md)
ai-desktop hub-limits [--quiet] [--settings]
                              eine Statuszeile von Claude Code: meldet dem Hub die Limits des Kontos (docs/HUB.md)
ai-desktop hub-local [--model <name>] [--once] [--max-per-hour <n>]
                              ein lokales Modell als Teilnehmer des Hubs: es antwortet nur mit Text (docs/HUB.md)
ai-desktop hub-cloud [--model <name>] [--once] [--max-per-hour <n>]
                              ein Modell über ai-desktop (claude-haiku-5-5) für öffentliche Nachrichten (docs/HUB.md)
ai-desktop --version | --help
```

Exit-Codes: `0` erledigt, `1` fehlgeschlagen (bei `status`: läuft nicht), `2` falsche Nutzung; ein Starter, dessen
Programm fehlt, endet mit `3`. `stop` fragt den Server auf seinem Port mit dem Control-Secret (`POST /shutdown`, die
Datei `control.secret` im Config-Ordner), also kann nur ein Programm desselben Benutzers ihn beenden. Ein Start mit
belegtem Port endet mit 1. `ai-desktop cli-install` / `cli-uninstall` ruft das Setup, um die
Starter zu schreiben und zu entfernen (`APPKIT_FAMILY_DIR` verlegt den Ordner). Nicht für die Tricentis-Workstation,
auf der ai-desktop nie installiert wird.

```bash
./build/ai-desktop      # bzw. build/ai-desktop.exe unter Windows
```

Der Server bindet auf `127.0.0.1:8080` (bewusst nicht `0.0.0.0` — kein
Editor-Companion-Prozess soll versehentlich im LAN erreichbar sein). Der Hub kann einen zweiten Port öffnen, auch
auf `127.0.0.1`, für Sitzungen auf deinen anderen Rechnern ([docs/HUB.md](docs/HUB.md)); ab Werk aus.

`/ask`/`/ask/stream` routen per Modellname-Präfix an eines von vier Backends
(siehe "ModelRouter" unten) -- ohne passenden Präfix (oder ganz ohne `model`)
geht es an das lokale Ollama:

Für den Ollama-Fallback muss ein lokaler [Ollama](https://ollama.com)
laufen (Standard: `http://127.0.0.1:11434`). Abweichender Host via
`AI_DESKTOP_OLLAMA_HOST` (**nicht** `OLLAMA_HOST` — das ist bereits durch Ollama
selbst als Bind-Adresse des Ollama-*Servers* belegt, z. B. `0.0.0.0:11434`,
und damit kein gültiges Client-Ziel). Ollama gilt nur dann als *lokales* Modell (das einzige, das eine
private Area nutzen darf), wenn dieser Host der eigene Rechner ist (`localhost`, `127.x.x.x`, `::1`); ein Host auf einem
anderen Rechner, `0.0.0.0` oder ein nicht lesbarer Wert gilt nicht, und eine private Aufgabe wartet dann auf dein Ja.
Ein SSH-Tunnel zu einem anderen Rechner sieht wie Loopback aus und gilt als lokal: er ist nicht zu unterscheiden.
Standardmodell via
`AI_DESKTOP_DEFAULT_MODEL` (oder die Einstellung `default_model`). Ist keins von
beiden gesetzt, fragt ai-desktop Ollama (`GET /api/tags`, 15 s gemerkt): es nimmt
`llama3.1:8b-q5_K_M`, wenn das installiert ist, sonst das zuletzt geänderte
installierte Modell. Ist keins installiert (oder Ollama aus), bleibt es bei
`llama3.1:8b-q5_K_M`, und Ollamas eigener Fehler sagt, was fehlt.

Jede Ollama-Anfrage fordert ein Kontextfenster von 32768 Tokens an
(`options.num_ctx`). Ohne diese Angabe nimmt Ollama einen Standard, der von der
GPU abhängt -- 4096 Tokens auf einer 12-GB-Karte --, und ein längerer Prompt
schlägt nicht fehl: sein Anfang wird verworfen, das Modell antwortet aus dem
Rest. Ändern über die Einstellung `ollama_num_ctx` (`PUT /settings`) oder
`AI_DESKTOP_OLLAMA_NUM_CTX`: eine ganze Zahl von 0 bis 1048576, `0` schickt
keine (dann gilt Ollamas eigener Standard bzw. `OLLAMA_CONTEXT_LENGTH` am
Ollama-Server). Mehr Kontext kostet VRAM; einen festen Wert behalten, denn eine
Anfrage mit anderem Wert lässt Ollama das Modell neu laden.

Für die drei Cloud-Backends je ein API-Key als Env-Var, sonst meldet `/ask*`
einen klaren Konfigurationsfehler statt einen Request zu versuchen:

| Backend | Modellname-Präfix | Env-Var |
|---|---|---|
| OpenAI | `gpt-`, `o1-`, `o3-` | `OPENAI_API_KEY` |
| Anthropic | `claude-` | `ANTHROPIC_API_KEY` |
| Gemini | `gemini-` | `GEMINI_API_KEY` |
| Ollama (lokal) | alles andere / kein `model` | -- (s. o.) |

Die Präfix-Liste jedes Backends lässt sich komplett überschreiben
(kommagetrennt) via `AI_DESKTOP_PREFIXES_OPENAI`/`AI_DESKTOP_PREFIXES_CLAUDE`/
`AI_DESKTOP_PREFIXES_GEMINI` — z. B. `AI_DESKTOP_PREFIXES_OPENAI=gpt-,o1-,o3-,o4-`,
um eine neue OpenAI-Modellfamilie ohne Neubau aufzunehmen. Wird einmal beim
Start gelesen.

`GET /health` zeigt, welche Backends aktuell konfiguriert sind (nur
Presence-Check, nie der Key-Wert selbst). Ein vorhandener Key kann trotzdem
abgelehnt werden: `catalog_errors` nennt je Backend, woran die letzte
Modellliste (`GET /models`) gescheitert ist, nur aus dem Cache, `/health`
fragt selbst nie einen Provider (leer, bis etwas die Modelle gelistet hat).
Was in der Meldung eines Providers wie ein Key aussieht, wird durch `<key>`
ersetzt. Das Dashboard zeigt so ein Backend mit Warnzeichen und Grund statt
mit Haken. `default_model` nennt das Modell, an das eine Anfrage ohne `model`
geht (`name`, `source`: `env`, `config`, `installed` oder `builtin`), und ob
Ollama es hat (`installed`: `true`, `false` oder `null`, wenn Ollama nicht
erreichbar ist); `false` heißt, jede solche Anfrage endet mit einem
Ollama-Fehler. Das ist das Einzige, was `/health` bei Ollama erfragt (lokaler
Aufruf, je 1,5 s Limit für Adresse, Verbindung und Antwort, 15 s gemerkt). Der
Start fragt Ollama nicht: Der Server nimmt auch dann sofort Anfragen an, wenn
der Rechner in `ollama_host` nicht gefunden wird. Eine Frage an ein Modell wartet
höchstens 10 s auf die Adresse seines Rechners und endet dann mit einer Meldung.

## Von den anderen Apps gefunden (die Familie)

Solange ai-desktop läuft, sagt es das in `hub.json` im Konfigurationsordner (`AI_DESKTOP_CONFIG_DIR`, sonst
`%APPDATA%\ai-desktop` bzw. `~/.config/ai-desktop`; nie der alte loomAI-Ordner), im Format der Hubs von
[appkit](https://github.com/WKDSteve/appkit) (dort `docs/FAMILY.md`): `app`, `port`, `pid`, `version` und eine
`instance`, die bei jedem Start neu ist. Kein Geheimnis. Die Datei wird geschrieben, sobald der Port gebunden ist
(ein zweiter Start mit belegtem Port lässt die Datei des laufenden Servers in Ruhe), und beim Beenden entfernt, auch
bei Strg+C, geschlossenem Konsolenfenster oder SIGTERM; die Datei eines abgeschossenen Servers zählt nicht, weil der
Leser prüft, ob der Prozess lebt. `GET /health` nennt dieselben `app`, `version` und `instance`, damit ein Client
erkennt, dass der Server auf dem Port der aus der Datei ist.

Der Installer meldet ai-desktop im Familienordner von appkit als installiert an
(`%LOCALAPPDATA%\appkit-family\installed\ai-desktop.json`, `APPKIT_FAMILY_DIR` verschiebt ihn), der Uninstaller
trägt es wieder aus. tasks-desktop liest beides, um anzubieten, eine Task an ai-desktop zu übergeben.

Neben `hub.json` liegt `control.secret` (ebenfalls nach dem Binden geschrieben, bei jedem Start neu, nur für die
Person lesbar, beim Beenden entfernt): eine App der Familie schickt es als `Authorization: Bearer <hex>` mit
`POST /jobs`, um eine Task zu übergeben, siehe [docs/JOBS.md](docs/JOBS.md).

## HTTP-API

| Endpoint | Methode | Zweck |
|---|---|---|
| `/events` | GET (SSE) | Dashboard-Events (ein Auftrag oder zeitgesteuerter Lauf hat sich geändert) |
| `/health` | GET | Billiger Readiness-Check |
| `/ask` | POST | Einzelner Prompt → vollständige Antwort (nicht-streamend) |
| `/ask/stream` | POST | Wie `/ask`, aber als SSE-Token-Stream |
| `/usage` | GET | Nutzungsspeicher: Ereignisse, Summen, je Provider und je Modell (siehe „Nutzungsspeicher“) |
| `/usage/events` | POST | Zeichnet ein Nutzungsereignis eines anderen Clients (ai.nvim) auf |
| `/settings` | GET/PUT | Einstellungen und die Preistabelle `prices` für die Nutzungsansicht |
| `/jobs` | POST | Eine App der Familie übergibt eine Task (nur mit dem Kontroll-Geheimnis, nie aus einer Webseite; siehe [docs/JOBS.md](docs/JOBS.md)) |
| `/jobs`, `/jobs/<id>` | GET | Die Aufträge fürs Dashboard |
| `/jobs/<id>/run`, `/jobs/<id>` | POST, DELETE | Einen Auftrag ausführen oder wegräumen (das Dashboard) |
| `/schedule`, `/schedule/<id>` | GET/PUT/POST/DELETE | Zeitgesteuerte Läufe, ab Werk aus (ändern nur mit einer Sitzung des Dashboards; siehe [docs/SCHEDULE.md](docs/SCHEDULE.md)) |
| `/model-rule`, `/model-rule/preview` | GET/PUT/POST | Die Vorgabe zu den KI-Modellen, eine Zeile normaler Text (ändern nur mit einer Sitzung des Dashboards; siehe [docs/MODEL-RULE.md](docs/MODEL-RULE.md)) |
| `/hub`, `/hub/remote`, `/hub/archive`, `/hub/participants`, `/hub/orchestrator`, `/hub/handover`, `/hub/request` | GET/PUT/POST/DELETE | Der Hub zwischen Sitzungen verschiedener Konten, ab Werk aus (ändern nur mit einer Sitzung des Dashboards; siehe [docs/HUB.md](docs/HUB.md)) |
| `/hub/accounts`, `/hub/participants/<id>/rule` | GET/PUT | Die Limits der Konten hinter den Teilnehmern, die Strategie und die Regeln (nur mit einer Sitzung des Dashboards) |
| `/hub/me`, `/hub/messages`, `/hub/messages/ack`, `/hub/wait`, `/hub/report`, `/hub/candidates`, `/hub/handover` | GET/POST | Ein Teilnehmer des Hubs liest und schickt Nachrichten (nur mit seinem eigenen Geheimnis, nie aus einer Webseite) |
| `/mcp` | POST | Dasselbe als MCP-Server: Eine Sitzung von Claude Code oder ein anderer Client verbindet sich mit dem Hub (siehe [docs/HUB.md](docs/HUB.md)) |
| `/session` | POST | Das Dashboard tauscht das Ticket seiner Adresse gegen ein Sitzungs-Token |
| `/session/ticket` | POST | Ein Einmal-Ticket für ein Programm mit dem Kontroll-Geheimnis, das das Dashboard öffnet |
| `/shutdown` | POST | Beendet den Server (`ai-desktop stop`); nur mit dem Kontroll-Geheimnis |
| `/keys`, `/keys/<provider>` | GET/PUT/DELETE | Die API-Keys der Cloud-Backends (die Werte kommen nie zurück) |
| `/models`, `/models/info` | GET | Die Modelle der Backends und die Details eines Modells |
| `/models/custom`, `/models/custom/<id>` | GET/POST/DELETE | Eigene Modelle, auch eines OpenAI-kompatiblen Servers |
| `/machines` | GET | Die Rechner des Pools (nur lesen) |
| `/jobs/branches`, `/jobs/branches/discard` | GET/POST | Die Zweige, die Aufträge hinterlassen haben, und einen wegräumen |

Die Routen mit Wirkung und die, die Aufträge oder Einstellungen lesen (`/events`, `/usage`, `/settings`,
`/keys`, `/models/custom`, `/schedule`, `/hub`, `/jobs` außer `POST /jobs`), verlangen `Authorization: Bearer` mit dem
Kontroll-Geheimnis oder einem Sitzungs-Token des Dashboards. `/ask`, `/ask/stream` und `/usage/events` verlangen es mit der
Einstellung `ask_proof` = `require` (`AI_DESKTOP_ASK_PROOF`); die Vorgabe `warn` beantwortet einen Request ohne Nachweis und
nennt die Route einmal im Log. ai.nvim schickt das Kontroll-Geheimnis. Das Dashboard meldet sich über den Link an, den ai-desktop
über sein Tray-Symbol, `ai-desktop open` oder für einen Auftrag öffnet, oder den es in einer Konsole zeigt
(`Dashboard: http://127.0.0.1:<port>/#ticket=...`); siehe „The
login of the dashboard“ in [docs/JOBS.md](docs/JOBS.md).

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

`/ask` — Request:

```json
{ "prompt": "...", "system": "optional", "model": "optional", "timeout_ms": 60000 }
```

`timeout_ms` ist standardmäßig 60000 für die drei Cloud-Backends und
120000 für Ollama (ein lokales Modell kann bei einem kalten ersten Request
mehrere Sekunden zum Laden brauchen) — nur wenn der Request es weglässt.

`project` (optional, auch bei `/ask/stream`) ist der absolute Pfad eines Projektordners. Sein Profil steht dann vor
`system`: `AGENTS.md`, ohne sie `CLAUDE.md`, und `USER.md`. Gelesen werden nur diese Dateien direkt im Ordner, nicht was
sie einbinden oder verlinken. Die Antwort nennt sie (`"profile": ["AGENTS.md", "USER.md"]`; ein Stream schickt das als
erstes Event), ebenso die Zeile des Usage-Logs, nie ihren Text oder den Pfad.

- Der Request braucht `Authorization: Bearer` mit dem Control-Secret oder einem Sitzungstoken, sonst `401`: er liest
  deine Dateien.
- Die Dateien dürfen zusammen 32 KiB haben. Mehr, keine solche Datei, ein Link aus dem Projekt hinaus, ein Netzpfad
  (`\\server\...`) oder Text, der kein UTF-8 ist, ergibt `400` mit dem Grund.
- Ein Projekt unter einem Ordner mit dem Namen eines privaten Bereichs (Einstellung `private_areas`) geht nur an lokale
  Modelle, sonst `403`. Das Profil jedes anderen Projekts geht an das genannte Modell, auch an eins in der Cloud.
- Ollama darf einen solchen Prompt nicht kürzen: passt er nicht in den Kontext, kommt der Fehler statt einer Antwort
  ohne das Profil.

`/ask` — Response (`200`):

```json
{ "text": "...", "provider": "ai_desktop", "stop_reason": "stop", "usage": { "prompt_tokens": 37, "completion_tokens": 3 } }
```

`/ask` — Fehler (`4xx`/`5xx`):

```json
{ "error": { "message": "ollama: connection refused" } }
```

`/ask/stream` — SSE, ein JSON-Objekt pro `data:`-Zeile, abgeschlossen mit
`data: [DONE]`. Ein Fehler mitten im Stream wird als reguläres SSE-Event
gesendet (`data: {"error":{"message":"..."}}`), nicht als abgebrochene
Verbindung:

```
data: {"delta": "Hello"}

data: {"delta": ", world"}

data: [DONE]
```

Die Motivation für diesen Vertrag (was `ai.nvim` als Provider-Kontrakt
voraussetzt) steht in `ai.nvim`s `lua/ai/providers/ai_desktop.lua`
(Modul-Doku-Kommentar am Dateikopf).

### Nutzungsspeicher

Jede Anfrage an `/ask` und `/ask/stream` hinterlässt eine Zeile in
`usage.jsonl` im Konfigurationsordner (der Ordner von `config.json`, inklusive
loomAI-Rückfall). **Nur Metadaten**: Provider, Modell, Token-Zahlen, Dauer und
Ergebnis -- niemals der Prompt, der System-Text oder die Antwort. Der Abschnitt
„Nutzung“ im Dashboard liest sie (nach Provider und Zeitraum gefiltert; ist ein
Provider gewählt, nimmt ein x in der Auswahl ihn mit einem Klick zurück, ebenso
Entf und Rücktaste); `ai.nvim` meldet seine eigenen Anfragen an die anderen
Provider über `POST /usage/events`. Ein Ereignis:

```json
{ "ts": "2026-10-30T12:34:56Z", "source": "ai-desktop", "provider": "anthropic", "model": "claude-haiku-4-5",
  "stream": false, "ok": true, "error_kind": "backend_error (nur wenn ok false ist)",
  "prompt_tokens": 37, "completion_tokens": 3, "duration_ms": 812 }
```

`provider` ist das Backend, das der ModelRouter gewählt hat (`ollama`,
`openai`, `anthropic`, `gemini`, `openai-compatible`); `error_kind` ist
`backend_error`, `invalid_request`, `no_key`, `context_overflow` oder
`internal_error`. Eine
gestreamte Anfrage wird mit null Tokens aufgezeichnet (die Streaming-Backends
melden keine). Das `model` der Anfrage wird wie geliefert gespeichert, auf 200
Zeichen gekürzt; eines mit Steuerzeichen als `(invalid)`. Eine Zeile der Datei,
die nicht parst oder deren Felder den falschen Typ haben, wird beim Lesen
übersprungen.

`POST /usage/events` nimmt ein Ereignis ohne `ts` und `source` (der Server
setzt die Zeit; `source` ist standardmäßig `ai.nvim`, ein gelieferter String
bleibt, höchstens 32 Zeichen). `provider` und `model` sind Pflicht, die Zahlen
dürfen nicht negativ sein, der Body höchstens 4 KiB groß, und ein Body mit einem
Feld namens `prompt`, `text`, `system`, `messages`, `input`, `output`, `content`
oder `response` wird mit `400` abgelehnt, die Meldung nennt das Feld -- der
Speicher darf nie Gesprächstext enthalten. Antwort: `200 {"ok":true}`.

`GET /usage?provider=<id>&since=<ISO>&until=<ISO>&limit=<n>` antwortet mit den
neuesten passenden Ereignissen (`limit` Standard 200, höchstens 2000) und den
Summen über *alle* passenden Ereignisse; `provider` exakt, `since`/`until`
inklusiv auf `ts` und genau in der gespeicherten Form `YYYY-MM-DDTHH:MM:SSZ`
(UTC, ganze Sekunden, kein Offset -- jede andere ISO-8601-Schreibweise wird
mit `400` abgelehnt, weil der Vergleich ein String-Vergleich ist), ohne Filter
alles:

```json
{ "events": [ ... neueste zuerst ... ],
  "totals": { "requests": 12, "ok": 11, "failed": 1, "prompt_tokens": 4821, "completion_tokens": 930,
              "cost_usd": 0.0123, "unpriced": 0 },
  "by_provider": { "anthropic": { "requests": 7, "prompt_tokens": 3000, "completion_tokens": 600, "cost_usd": 0.0105, "unpriced": 0 } },
  "by_model": { "claude-haiku-4-5": { ... gleiche Form ... } } }
```

Die Kosten kommen aus der Preistabelle `prices` in den Einstellungen (USD je
Million Tokens): `GET /settings` liefert sie neben `settings`, `PUT /settings
{"prices": {"<modell>": {"input_per_mtok": 1.0, "output_per_mtok": 5.0}}}`
überschreibt oder ergänzt ein Modell (`null` für ein Modell entfernt die
Überschreibung, `null` für `prices` alle). Ein Modell wird zuerst exakt
gefunden, sonst über den längsten Schlüssel, der ein Präfix seines Namens ist;
Ollama-Modelle kosten nichts. Eingebaute Defaults decken die gängigen OpenAI-,
Anthropic- und Gemini-Modelle mit den Preisen von 2026-10 ab -- Preise ändern
sich, also gegen die Seiten der Anbieter prüfen. Sobald ein Ereignis einer
Gruppe keinen Preis hat, ist deren `cost_usd` `null` und `unpriced` zählt diese
Ereignisse: keine stillen Teilsummen.

## ModelRouter

`/ask`/`/ask/stream` dispatchen per Modellname-Präfix an eines von vier
Backend-Clients (`src/{ollama,openai,anthropic,gemini}_client.{hpp,cpp}`),
siehe Tabelle oben. Bewusst Präfix-Routing statt eines expliziten
`provider`-Felds im Request: der HTTP-Vertrag bleibt dadurch unverändert
(kein Anpassungsbedarf in `ai.nvim`s `ai-desktop.lua`). Jeder Cloud-Client
behandelt einen Fehler mitten im Stream defensiv (siehe `model_client.hpp`s
`error_text`/`recover_error_body`) -- eine Auth-Fehlerantwort kommt bei
OpenAI/Anthropic/Gemini teils als rohe, nicht-SSE-förmige JSON ohne
abschließenden Zeilenumbruch zurück statt als SSE-Event; live gegen alle
drei echten APIs verifiziert (inkl. eines bewusst ungültigen Test-Keys, um
den Fehlerpfad auszulösen), nicht nur angenommen.

Der Gemini-Client erkennt zusätzlich einen von Google zurückgegebenen
Safety-/Policy-Block (`promptFeedback.blockReason` ohne `candidates`, eine
normale `200`-Antwort ohne `error`-Feld) und meldet ihn als Fehler
(`gemini: prompt blocked (SAFETY)` o. ä.) statt einer leeren
Erfolgsantwort. `model` wird beim Gemini-Client außerdem auf ein sicheres
Zeichen-Set (`[A-Za-z0-9._-]`) beschränkt, bevor es in der Request-URL
landet -- anders als OpenAI/Anthropic, die `model` sicher im JSON-Body
verschicken, baut Gemini den Pfad direkt aus dem Modellnamen
(`/v1beta/models/<model>:generateContent`).

### Fallback-Kette

Ein Request kann von einem Modell auf das nächste ausweichen, etwa erst lokales Ollama, dann ein Cloud-Modell. Die Kette
steht auf zwei Wegen:

- je Request: `"model": "llama3.1:8b", "fallback": ["claude-haiku-4-5"]` (bis zu 7 weitere Modelle; der Request
  stimmt damit zu);
- als Standard: die Einstellung `fallback_chain` (`PUT /settings`, `AI_DESKTOP_FALLBACK_CHAIN`), kommagetrennt, etwa
  `llama3.1:8b,claude-haiku-4-5` (bis zu 8 Modelle). Sie beantwortet einen Request, der **kein** Modell nennt.

Ein vom Client genanntes Modell ohne `fallback`-Liste weicht nie auf ein anderes aus: ein stiller Wechsel in die Cloud
kostet Geld. Fehler, Timeout und Nichterreichbarkeit führen zum nächsten Modell; ein fehlender API-Schlüssel oder ein
abgelehnter Request ebenso, aber ohne Cooldown. Ein Stream weicht nur aus, solange er noch keinen Text gesendet hat. Die
Antwort eines Kettenrequests nennt `model` (das Modell, das geantwortet hat) und nach einem Wechsel `fallback_from`
(`[{"model", "error_kind"}]`); ein Stream meldet jeden Versuch als Event `{"model": "...", "fallback_from": [...]}`
vor dem Text. Die Zeile des Usage-Logs nennt das antwortende Modell und `fallback_from` (das zuerst ausgefallene Modell).

Ein Prompt, der größer ist als der Kontext eines Modells (`error_kind` `context_overflow`), sagt nichts über das Backend:
Er löst keinen Cooldown aus, und danach wird nur ein Modell versucht, von dem ein größerer Kontext bekannt ist. Gibt es
keins, scheitert der Request, und die Meldung sagt das; gekürzt oder zusammengefasst wird nichts. Ollama selbst lässt den
Anfang eines solchen Prompts still weg, darum verlangt eine Kette stattdessen eine Ablehnung (`"truncate": false`); ein
Request ohne Kette behält Ollamas Verhalten. Die Größe kennt ai-desktop aus der Fehlermeldung, aus den Listen von
Anthropic und Gemini und von Ollama (höchstens `ollama_num_ctx`). OpenAI und OpenAI-kompatible Server nennen keine: Trage
ein solches Modell mit seiner Größe ein (`POST /models/custom` mit `"context_length": 128000`), sonst wird es nach einem
Überlauf übergangen. Erkannt wird ein Überlauf am Wortlaut der bekannten Server (Ollama und llama.cpp, OpenAI, Anthropic,
Gemini); ein Server mit anderem Text zählt als ausgefallenes Backend: Cooldown, und das nächste Modell der Kette ist dran.

Ein ausgefallenes Backend pausiert: `fallback_cooldown_s` Sekunden (Vorgabe 30, `AI_DESKTOP_FALLBACK_COOLDOWN_S`), mit
jedem Fehler in Folge verdoppelt bis höchstens 10 Minuten, beendet vom ersten Erfolg. Pausieren alle Modelle einer
Kette, wird das versucht, dessen Pause zuerst endet. `/health` zeigt `fallback.chain`, `fallback.cooldown_s` und
`fallback.cooling` (`[{"model", "failures", "retry_in_s"}]`). Der Cooldown lebt nur im laufenden Server.

## Ein Claude-Chat auf einer Pool-Maschine

„System“ im Dashboard zeigt die Rechner des Pools von
[testing.nvim](https://github.com/WKDSteve/testing.nvim). ai-desktop liest diese Liste nur: es startet dort keinen
Auftrag und gibt keinen Schlüssel dorthin. Eine Aufgabe, die auf so einem Rechner laufen soll, bekommt eine
gewöhnliche Claude-Sitzung auf der Maschine selbst, dort angemeldet, und das Ergebnis kommt als Branch zurück:

- Die Sitzung arbeitet nur in Klonen öffentlicher Repos. Kein privates Repo, kein Signierschlüssel und kein
  API-Schlüssel kommt auf die Maschine.
- Sie committet auf einen Branch `esp/<zweck>` und pusht ihn, nie `main` und nie ein Tag. Was nicht committet ist,
  gehört nicht zum Ergebnis.
- Schwere Läufe startet sie nur, solange kein Testlauf die Maschine belegt (`~/jobs/lock` ist frei).
- Der PC landet den Branch. Erst die Änderungen lesen, dann mit dem Schlüssel des PCs signieren, prüfen und pushen:

```bash
git fetch origin
git log -p origin/main..origin/esp/<zweck>
git switch -c land-<zweck> origin/esp/<zweck>
git rebase --force-rebase --gpg-sign origin/main
git log --format='%G? %h %s' origin/main..HEAD
git push origin HEAD:main
```

`--force-rebase` signiert die Commits auch dann, wenn der Branch schon auf `main` aufsetzt. Jede Zeile des `git log`
vor dem Push muss mit `G` beginnen; dazwischen laufen die Tests des Repos.

## Stand / was fehlt

- Der Server braucht keinen eigenen API-Key; die Routen mit Wirkung wollen aber einen Nachweis (siehe „HTTP-API“). Das reine Binden auf
  `127.0.0.1` verhindert aber nicht, dass eine im selben Browser offene
  Webseite Requests dagegen schickt — deshalb wird zusätzlich jeder
  Request gegen seinen `Origin`-Header geprüft: ein Request mit fremdem
  `Origin` wird mit `403` abgelehnt, bevor er einen Route-Handler erreicht
  (diesen Header kann eine Webseite bei einem echten Cross-Origin-Request
  weder fälschen noch weglassen). curl-basierte Clients (`ai.nvim`s
  `ai-desktop.lua`, reines `curl`) schicken gar keinen `Origin`-Header und sind
  davon nicht betroffen; die drei Cloud-*Backends* brauchen natürlich
  weiterhin ihre eigenen Keys, s. o. Außerdem muss jeder Request in seinem
  `Host`-Header diesen Server nennen (`127.0.0.1`, `localhost` oder `[::1]`
  mit seinem Port), sonst `403`: eine Seite unter eigenem Namen, der auf
  127.0.0.1 auflöst (DNS-Rebinding), ist für den Browser same-origin und
  schickt bei GET kein `Origin`, den angefragten Namen verbirgt sie aber nicht.
- Aufträge der Familien-Apps: `POST /jobs` nimmt nur das Kontroll-Geheimnis, bei jedem
  Start neu in `control.secret` im Konfigurationsordner, nur für die Person lesbar. Ein Auftrag steht im Dashboard
  (vorbefüllt oder laufend), ein privater Bereich (Einstellung `private_areas`) geht nur nach einem Ja an ein
  Cloud-Modell, und die Einstellung `jobs` schaltet sie ab. Ein Auftrag läuft auf `claude-code`, wenn er kein anderes
  Modell nennt: Claude Code headless (`claude -p`, Einstellungen `claude_cli` / `tasks_cli` oder `PATH`) mit dem
  Baustein der tasks-Familie aus `tasks agent-brief`, sodass der Agent die Task selbst belegt und abschließt; Stopp
  beendet seinen ganzen Prozessbaum. Ohne Claude Code oder tasks-Befehl antwortet der Auftrag einmal und sagt warum.
  Ein Auftrag der Art `review-done` prüft eine erledigte Task nur lesend gegen ihre Akzeptanz (die Diffs ihrer Commits
  im Prompt, keine schreibenden Werkzeuge) und antwortet mit einem Abschnitt „Prüfung“, den der Aufrufer erst nach
  einem Ja übernimmt; `prepare-decision` bereitet eine Task, die auf eine Entscheidung wartet, genauso vor (Optionen
  mit Folgen, eine Empfehlung, offene Fragen zum Beantworten mit einer Wahl; entscheiden tut die Person);
  `split-plan` schlägt die Task-Entwürfe vor, die einem Plan noch fehlen, und der Aufrufer legt nur die abgehakten an;
  `draft-task` macht aus einem Freitext die Felder einer neuen Task (eine Antwort ohne Werkzeuge, gegen die Werte des
  Vaults geprüft, privat bis der Bereich gewählt ist; angelegt wird im Formular); `path-questions` schlägt genauso
  Fragen für den Selbstcheck eines Lernpfads vor, die die Person einzeln übernimmt; `path-xp` schlägt die XP seiner
  Punkte vor, jede mit Begründung, und Belohnungen für seine Level, die die Person ändert und übernimmt; `image`
  zeichnet aus einem kurzen Prompt ein kleines Badge: standardmäßig ein SVG eines lokalen Modells (geprüft, nur als `<img>` gezeigt), OpenAI
  gpt-image nur mit der Einstellung `image_backend = openai`; die Datei bleibt, bis der Aufrufer sie annimmt (er
  bekommt die Bytes) oder ablehnt (die Datei wird gelöscht).
  Vertrag und Threat-Model: [docs/JOBS.md](docs/JOBS.md); welche Programme ai-desktop startet:
  [docs/PROCESSES.md](docs/PROCESSES.md).
- Der Hub: Sitzungen verschiedener Konten und Provider schicken sich Nachrichten, eine hat die Rolle, die die Arbeit
  verteilt. Ab Werk aus, nur auf diesem Rechner, außer du lässt deine anderen Rechner über Tailscale zu; eingerichtet wird er auf einer Seite des Dashboards, eine Sitzung verbindet sich über MCP, und eine Nachricht weckt sie.
  Er zeigt die Limits der Konten und empfiehlt, welches die nächste Arbeit bekommt, und die Rolle wird mit einem Bericht übergeben: [docs/HUB.md](docs/HUB.md).
