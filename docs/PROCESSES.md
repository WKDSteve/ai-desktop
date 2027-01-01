# Programs ai-desktop starts

Only for a job of the family apps (`docs/JOBS.md`), a scheduled run with the open tasks (`docs/SCHEDULE.md`) or a tile of
the dashboard, and never a shell or a window. Everything else (the HTTP
server, the dashboard it serves, the calls to the model providers over HTTP) runs in ai-desktop's own process.

| What | When | How |
| --- | --- | --- |
| `claude` (Claude Code headless) and what it starts (its tools: `tasks`, `git`) | a job runs on `claude-code` | `src/process.cpp`: `CreateProcessW` with `CREATE_NO_WINDOW`, pipes for stdin/stdout/stderr and only those three handles inherited, in a job object with `KILL_ON_JOB_CLOSE`: Stop, the end of the run and the end of ai-desktop take the whole tree. Elsewhere `fork`/`execve` in a process group of its own. The run ends when `claude` ends, not when its output does: a watcher waits for the process and then ends the job object (`TerminateJobObject`) or the process group (`kill(-pid, SIGKILL)`, the child kept a zombie with `waitid(WNOWAIT)` until then), so a descendant that inherited stdout or stderr (a server or a hook's background job left behind) cannot hold the run on `running`; what `claude` wrote before it ended is still read from the pipe. |
| `nvim --headless ... scripts/tasks.lua agent-brief` (or the `tasks` program named in `tasks_cli`) | before such a run, for the brief | the same, ended after 30 s at most |
| `git -C <repo> fetch origin main`, `worktree add -b ai-desktop/job-<id>-<run> --track <dir> origin/main` (git on `PATH`) | before a hand-over in a repository, for its worktree (`src/worktree.cpp`) | the same, `GIT_TERMINAL_PROMPT=0`, `GCM_INTERACTIVE=never` and no askpass program (`GIT_ASKPASS`, `SSH_ASKPASS`, `core.askPass`): git never asks, ended after 60 s (fetch) and 120 s (add) |
| `git -C <worktree> status --porcelain`, `git -C <repo> worktree remove --force --force`, `worktree prune`, `rev-list --count <branch> --not --remotes`, `branch -D <branch>` | when such a run ends, at the end of ai-desktop, and at its next start for what was left | the same; the branch is deleted only when every commit of it is on a remote |
| `git -C <repo> for-each-ref refs/heads/ai-desktop/`, `rev-list --count <tip> --not --remotes`; for a discard `rev-parse <branch>`, `branch -D <branch>` | the kept branches in the dashboard's list of the work (`GET /jobs/branches`: the page opens, a job changes), and the person's "Discard" there | the same, ended after 20 s each (60 s for the deletion) |
| `git -C <archive> symbolic-ref`, `rev-parse`, `add`, `diff --cached --quiet`, `commit`, `rev-list --count`, `fetch`, `rebase`, `push` | only when the person turned the archive of the hub on ([HUB.md](HUB.md) "The archive"): then, on "Archive now" and every ten minutes (`src/hub_archive.cpp`); no message starts it | the same, ended after 60 s each (120 s for the network); `commit` names its own files only, `push` is never forced. `.git/ai-desktop-archive.json` lies there while one runs that changes something; after one that was ended by force the next time removes the locks it left |
| `git -C <repo> show ... <sha>` (git on `PATH`) | a review (`review-done`), once per commit of the task | the same, ended after 20 s, output cut at 48 KiB; read-only |
| `nvim --headless ... scripts/testing.lua ci commit <sha>... --recall --root=<repo> --json=<file>` and `... ci remote --json <repo>` (or the `testing` program named in `testing_cli`), `git -C <repo> merge-base --is-ancestor <sha> <head>` | a review (`review-done`), once per repository of its commits, for the kept local results and the state of the hosted CI (`src/ci_status.cpp`) | the same, ended after 60 s each (`--recall` runs no check; `ci remote` asks GitHub with the person's token) and 20 s; read-only |
| `testing machines --json` (or the `testing` program named in `testing_cli`) | the dashboard's view "System" asks `GET /machines` while it is open, at most once in 15 s | the same, ended after 8 s; read-only (it wakes no machine); only the tile's own fields of the answer reach the page, never an address, user or MAC (`src/machines.cpp`) |
| `nvim --headless ... scripts/tasks.lua list --ready --sort=prio-effort --format=json --limit=40 --vault=<vault>` (or the `tasks` program named in `tasks_cli`) | a scheduled run whose entry takes the open tasks along | the same, ended after 30 s; read-only |
| the default browser with the dashboard | a new job and no dashboard window shown | `ShellExecuteW` of the `http://127.0.0.1:<port>/#job=<id>` address (`src/foreground.cpp`): the browser is the person's, not a child that ai-desktop ends |

There is no `system`, `popen` or `cmd.exe`/`sh` anywhere in `src/`: a `.cmd` for Claude Code or the tasks command is
refused instead of run through a shell. Any other process started by ai-desktop is a bug.

How it is started, and what stays visible on purpose. There are two programs of the same server on Windows:
`ai-desktop.exe`, a console program (the command in the terminal, and the server run in a terminal), and
`ai-desktop-tray.exe`, the same server built for the GUI subsystem (`src/tray.cpp`): no console window, a tray icon
(click: the dashboard; menu: the dashboard, the log, Quit), its output in `server.log` of the config folder (the last
run's in `server.log.old`), an error before the icon exists in a message box and in `server.log` (the tests set
`AI_DESKTOP_NO_DIALOG=1`: no box). A second start of it, when the server of its config folder runs, only opens that
server's dashboard; one with a `--port` other than that server's says so and ends with 1 (`AI_DESKTOP_PORT` alone
counts as no wish).

| Who starts it | How | Window |
| --- | --- | --- |
| the Start menu link of the setup (and "Start ai-desktop now" at its end) | `app\ai-desktop-tray.exe` directly (the link sets the working folder); it opens the dashboard | its tray icon; Quit there, or `ai-desktop stop`, ends the server |
| `ai-desktop start` / `open` (the command in the terminal, `src/cli_run.cpp`) | `CreateProcessW` of `ai-desktop-tray.exe --background` next to it, nothing inherited, no console flags (a GUI program gets no console); `open` then opens the dashboard itself. A copy without `ai-desktop-tray.exe` starts `ai-desktop.exe` with `CREATE_NEW_CONSOLE`, never hidden. Only the tests set `AI_DESKTOP_NO_CONSOLE=1`, which starts `ai-desktop.exe` with `CREATE_NO_WINDOW`, so a test run on a runner opens no window and no tray icon. Elsewhere `fork`, `setsid` and `execv` with the output in `server.log` | its tray icon |
| `ai-desktop.cmd` (the launcher of `scripts/setup.ps1` and of the setup), or `ai-desktop` with no command in a terminal | `cmd.exe` runs the script, which starts `app\ai-desktop.exe` without putting `app\` (the runtime DLLs) on `PATH` | the terminal it was typed in; Ctrl+C ends the server. `cmd.exe` is the parent of ai-desktop, not its child |
| Claude Code, for the hooks that `ai-desktop hub-wait --settings` prints (docs/HUB.md) | `ai-desktop hub-wait`: no server, it asks the running one every second (the hub on another computer that `AI_DESKTOP_HUB_URL` names: every three) and starts nothing | none; it ends with its session, or when a newer one of the same participant waits |
| Claude Code, for the status line that `ai-desktop hub-limits --settings` prints (docs/HUB.md) | `ai-desktop hub-limits`: no server, it tells the running one (or the hub `AI_DESKTOP_HUB_URL` names) the limits of the account and starts nothing | none; it ends after that, within some seconds |
| the tile of hub-desktop | `ai-desktop-tray.exe --background` next to the `ai-desktop.exe` it finds, through `appkit_hub::launch` with `Window::Default`; the hub opens the dashboard once the server answers | its tray icon |
| the tile of an older hub-desktop, or of one that finds no `ai-desktop-tray.exe` | `ai-desktop.exe` through `appkit_hub::launch` with a console of its own (`Window::NewConsole`) | its console |

| What ai-desktop-tray opens | When | How |
| --- | --- | --- |
| the log in the person's editor | "Open log" in the tray menu | `ShellExecuteW` of `server.log`: the editor is the person's, not a child that ai-desktop ends |

No server process stays without something the person can see: ai-desktop-tray has its tray icon (also again after
Explorer restarted), the console program its console. Neither is ever started hidden. When Windows ends the session,
ai-desktop-tray takes its `hub.json`, its control secret and its agents' processes away as Ctrl+C does in a console.
