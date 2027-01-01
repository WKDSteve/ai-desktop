# Jobs from the family apps

An app of the family (tasks-desktop with its button, tasks.nvim with `:Tasks agent`) hands a task to ai-desktop. The
task stands in the dashboard as a new job, either only filled in (`prefill`) or already running (`run`), and the
dashboard comes to the front. Only programs of the person on this machine can do that; a web page cannot.

## The contract

### `POST /jobs`

```
POST /jobs HTTP/1.1
Host: 127.0.0.1:<port>
Authorization: Bearer <the 64 hex digits of control.secret>
Content-Type: application/json

{
  "source":   "tasks-desktop",
  "task_id":  "ai-desktop/auftrag-von-aussen-annehmen",
  "title":    "Auftrag von außen annehmen",
  "markdown": "---\ntitle: ...\n---\n\n## Akzeptanz\n...",
  "vault":    "E:/repos/tasks-vault",
  "area":     "ai-desktop",
  "mode":     "prefill",
  "kind":     "handoff",
  "model":    "llama3.1:8b",
  "private":  false
}
```

| Field | Required | Rule |
|---|---|---|
| `source` | yes | the app, `[a-z0-9._-]`, up to 64 bytes |
| `task_id` | yes | `<area>/<slug>`, `[A-Za-z0-9._/-]`, up to 200 bytes; no `.` or `..` segment, no leading, trailing or double `/` |
| `title` | yes | one line, not empty, up to 300 bytes |
| `markdown` | yes | the task file, up to 256 KiB |
| `vault` | yes | the folder of the vault, one line, up to 1024 bytes (shown and passed on, never opened by ai-desktop) |
| `area` | yes | `[A-Za-z0-9._-]`, up to 100 bytes; empty for a `draft-task` whose area is not chosen yet |
| `mode` | yes | `prefill` (stands in the dashboard, nothing runs) or `run` (runs at once) |
| `kind` | no | `handoff` (default), `review-done`, `draft-task`, `prepare-decision`, `split-plan`, `path-questions`, `path-xp`, `image`; see below |
| `model` | no | the model of a run: `claude-code` (or `claude-code:<model>`) runs Claude Code with the brief of the tasks family, any other model answers once (see "Runs"); empty: the setting `jobs_model` (`claude-code` unless set) |
| `private` | no | `true` when the caller knows the area is private (see "Private areas") |
| `choices` | `draft-task`, `path-questions`, `path-xp` only | what the answer may name: for a draft the values the vault allows, `{areas, kinds, tags?, categories?, plans?}` (see "Drafts"), for questions `{points, count}` (see "Questions of a learning path"), for XP `{points?, levels?}` (see "XP and rewards of a learning path"); refused on any other kind |
| `image` | `image` only, optional | `{size?, style?}`: `size` 64, 128, 256 (default), 512 or 1024 pixels, `style` `badge` (the only one); see "Images"; refused on any other kind |

Every text is valid UTF-8 and holds no control or invisible character, the same rule as
`tools/check-control-chars.py`: no C0 control (in `markdown` line feed, carriage return and tab are allowed), no DEL,
no C1, no soft hyphen, no zero-width, line or paragraph separator, bidirectional control or byte order mark. An unknown
field is refused. The whole body is at most 320 KiB.

`kind` names what the job asks for, so the family has one channel: `handoff` hands over a task to work on,
`review-done` checks a finished task against its acceptance (see "Reviews"), `prepare-decision` prepares a task that
waits for a decision (see "Decisions"), `split-plan` splits a plan into task drafts (see "Splitting a plan"),
`draft-task` turns a free text into the fields of a new task (see "Drafts"), `path-questions` proposes questions for
the self check of a learning path (see "Questions of a learning path"), `path-xp` proposes what its points are worth and
rewards for its levels (see "XP and rewards of a learning path"), `image` draws a small badge from a short prompt (see
"Images").

Answer `201`:

```json
{ "job_id": "3f9c0a1b2c3d4e5f", "status": "prefilled", "private": false }
```

`status` is `prefilled`, `running` (mode `run`) or `needs_confirmation` (mode `run` for a private area on a model
that is not local; the job waits in the dashboard, `note` says why). A `run` while two jobs run already stays
`prefilled`, with a `note`.

| Status | When |
|---|---|
| `401` | no `Authorization: Bearer <secret>`, or a wrong one |
| `403` | a foreign `Host`; an `Origin`, `Sec-Fetch-Site` or `Sec-Fetch-Mode` header (a browser sent it); the setting `jobs` is `off` |
| `413` | the body is over 320 KiB |
| `415` | `Content-Type` is not `application/json` |
| `429` | more than 10 jobs in a minute (`Retry-After` in seconds; `AI_DESKTOP_JOBS_PER_MINUTE` sets 1-1000) |
| `400` | a field is missing, of the wrong type, too long or holds a refused character |
| `503` | ai-desktop could not write its control secret at start, or cannot read its settings now (see "When the settings are lost"), so it takes no job |

### The routes of the dashboard

| Route | Who | What |
|---|---|---|
| `GET /jobs` | the dashboard (its session token) or the control secret | the jobs, newest last, without their text; `enabled` = the setting `jobs` |
| `GET /machines` | likewise | the pool machines of testing.nvim for the view "System" of the dashboard (`testing machines --json`, schema `testing-machines/1`): per machine `id`, `label`, `state` (`online`, `asleep`, `offline`, `unknown`), `checked`, `current` (`what`, `repo`, `since`) and `stats` (`runs_7d`, `busy_s_7d`, `green_7d`); nothing else is passed on. `404` without a testing command (the tile is not shown), `502` when it gives no document |
| `GET /jobs/<id>` | likewise (tasks-desktop and tasks.nvim send the secret when they watch a job) | one job with `markdown` and `output` |
| `POST /jobs/<id>/run` | the dashboard (its session token) or the control secret | `{ "model"?, "markdown"?, "confirm_private"?, "confirm_rule"? }`: run it with the text the person left; `409` with `"status": "needs_confirmation"` for a private area on a model that is not local without `confirm_private: true`; `409` with `"rule"` for a model the [rule about models](MODEL-RULE.md) speaks against without `confirm_rule: true` |
| `POST /jobs/<id>/cancel` | likewise | stop a running job: the process tree of an agent ends; for a single answer or a picture the connection to the model ends at once, also while the model still thinks (what the provider bills up to then is up to it); `409` when it does not run |
| `DELETE /jobs/<id>` | likewise | put it away (`204`; a running job is cancelled first) |
| `GET /jobs/branches` | likewise | the branches `ai-desktop/job-*` that ended runs left behind with commits on no remote ("Runs", 4.): per branch `repo` (its path), `name`, `branch`, `tip`, `when`, `subject` (of the last commit) and `unpushed` (its commits that are on no remote now); `problems` names a repository git could not read. The repositories are those ai-desktop made a worktree in, written down in `job-repos.json` of the config folder; a branch from before that file shows after the next run in its repository |
| `POST /jobs/branches/discard` | likewise | `{ "repo", "branch", "tip" }`: delete such a branch (`204`); `404` for anything that is not in the list, `409` when its last commit is no longer `tip` |

All of them refuse a foreign `Host` (`403`) and a request without the proof they want (`401`; see "The login of the
dashboard"). The jobs live in memory only: a task can be private, so nothing of it is
written to disk (only the picture of an image job waits in a file of its own until it is answered, see "Images"), and
the jobs are gone when the server ends (at most 100; the oldest that does not run goes first).
A run is metadata in the usage log like every `/ask/stream` (never its text); a run of Claude Code is logged with
the provider `claude-code` and the tokens of its result.

A job shows how it ran: `runner` (`claude-code` or `model`), `brief` (`brief_version`, `contract_schema`,
`engine_version` of the brief an agent got), `note` (why it fell back to one answer, or that the brief is newer than
this ai-desktop) and the statuses `running`, `done`, `failed`, `cancelled`.

## Runs

**Claude Code (`claude-code`).** A job of the tasks family is worked on by Claude Code headless, started by
ai-desktop (`src/agent.cpp`, `src/process.cpp`):

1. The brief: `tasks agent-brief --format=json --by=ai-desktop:<job id>` (tasks.nvim, `docs/COMMANDS.md` there),
   with `--repo=<worktree>` when the run has a worktree (4. below, made first): the brief then has a section on the
   checks of that repository (`checks`: from testing.nvim's `ci commit` and `ci land`, from its `CLAUDE.md`, or
   none), which the agent follows before it pushes. Its `schema` must be `tasks-agent-brief/1`, `brief_version` at
   least 2 (the first with the checks) and `contract_schema` at least 1: an older engine is recognised and refused
   (the job then answers once and says so); a newer one is used and named in `note`. The job's `brief` names the
   `checks` source it got.
2. The tasks command: the setting `tasks_cli` (an absolute path), else `tasks` on `PATH`. The `bin/tasks` or
   `bin/tasks.cmd` of a tasks.nvim checkout runs as `nvim -n -i NONE --headless -u NONE -l <checkout>/scripts/tasks.lua`
   (no `cmd.exe` or `sh` in between); any other file must be a program (`.exe` on Windows).
3. Claude Code: the setting `claude_cli`, else `claude` on `PATH` (`claude.exe` on Windows; a `.cmd` would need a
   shell and is refused).
4. The folder: with a repository of the area beside the vault (`<vault>/../<area>` with a `.git`, the layout of
   `$REPOS_DIR`) a git worktree of the run's own, never that shared checkout (other sessions keep uncommitted work
   there, and two runs may work in the same repository at once): ai-desktop runs `git fetch origin main` (a failure
   is said in the output; the last known `origin/main` is used) and `git worktree add -b ai-desktop/job-<id>-<run>
   --track <config>/job-worktrees/job-<id>-<run> origin/main` (`src/worktree.cpp`; git never asks for anything:
   `GIT_TERMINAL_PROMPT=0`). The prompt names the branch and says to deliver as the checks of the brief say
   (without them: `git pull --rebase`, then `git push origin HEAD:main`). A repository without `origin/main`, or a worktree git refuses, fails the job: the
   agent never falls back to the shared checkout. When the run ends (done, failed, cancelled) the worktree goes
   (`git worktree remove --force`). What the agent left uncommitted is saved first (decision of 2026-11-21): ai-desktop
   stages inside the worktree only (`git add --all -- .`, so `.gitignore` holds: no ignored file, no `.env`) and
   commits on the job's branch with the subject `wip(ai-desktop job <id>): uncommitted changes at <when>` and, in the
   body, the files and that nobody checked them; signed when the person's git config says so and with the
   repository's hooks (no `--no-gpg-sign`, no `--no-verify`), never pushed, never on main. When that commit fails (a
   hook, the signature), nothing is removed: the worktree and its record stay, and the output says why. The branch
   is deleted when every commit of it is on a remote (a push updated `origin/main`), else it stays (a WIP commit
   included) and the output names it.
   A record per worktree (`<config>/job-worktrees/job-<id>-<run>.json`) lets the end of ai-desktop, and the next
   start after one without cleanup (a crash, a killed process), remove what is left, by the same rule. Without a
   repository of the area the folder is the vault. The vault is always added (`--add-dir`) and named in
   `TASKS_VAULT`. Reviews, decisions and plan splits stay read-only in the checkout (below): they write nothing.
5. The call: `claude -p --output-format stream-json --verbose --append-system-prompt-file <brief>
   --permission-mode default --tools Bash,Read,Edit,Write,Glob,Grep --strict-mcp-config --add-dir <vault>
   [--model <m>] --allowedTools "Bash(tasks:*)" "Bash(git:*)" "Bash(scripts/test.sh ci commit:*)"
   "Bash(testing ci commit:*)" "Bash(scripts/test.sh ci land)" "Bash(testing ci land)" Read Edit Write Glob Grep`
   with `--disallowedTools "Bash(git push --no-verify:*)" "Bash(git -c:*)"` right before `--allowedTools` (see "The
   agent may push" below),
   the prompt (the task, its id, the claim name `ai-desktop:<job id>`, what to do: claim, work, done or unclaim) on
   stdin. The four `ci` entries are the commands of the checks of brief 2, through the repository's
   `scripts/test.sh` or the `testing` command: `ci commit <sha> --quick` after each commit, `ci commit HEAD
   --base=origin/main` before the push, and `ci land` for a repository that lands through its hosted CI (it pushes
   itself). Nothing wider (no `ci:*`, which would also allow `ci trust`), and the list is fixed in ai-desktop: it
   never takes commands from the brief or the repository (Threat model). The folder of the tasks command comes
   first on the agent's `PATH`. No
   `--dangerously-skip-permissions`, no `bypassPermissions`: in print mode a tool outside the list is refused, and the
   person's own settings of Claude Code (`~/.claude`) apply as in any session of theirs. `--tools` is the set of
   built-in tools the session has at all: without it Claude Code also brings Task, Workflow, Monitor, EnterWorktree,
   CronCreate, Artifact, SendMessage and more, which the allowed list does not name; `--strict-mcp-config` leaves out
   the MCP servers of the person's configuration.
6. The output: every line of stream-json becomes text in the job (the agent's words, `▸ Bash: tasks claim ...` for a
   tool, `✗ ...` for a refused one), cleaned by the character rule above; the `result` line ends it.

Without Claude Code, the tasks command, its brief or the vault folder, the job answers once with `default_model` and
`note` says why; a private job whose fallback model is not local sends nothing and fails. When ai-desktop itself runs
inside a Claude Code session (`CLAUDECODE` is set), that session's variables (`CLAUDE_CODE_*`, `CLAUDE_AGENT_SDK_*`,
`ANTHROPIC_BASE_URL`, ...) are not passed on, so the agent signs in as the person's own `claude` does.

**Summary of a hand-over.** The agent writes into the task through the tasks command, but what it tried and what is
left would be nowhere once the job is gone (jobs live in memory only). So the prompt of a hand-over
(`src/summary.cpp`) asks it to end its last message with one block between `<!-- summary:begin -->` and
`<!-- summary:end -->`, in German, at most 3500 bytes, with the headings `## Getan`, `## Commits` (one line `repo@sha`
each), `## Prüfungen` (each check with its verdict, e.g. `ci commit` CLEAN) and `## Offen`. When the run ends without
an error, ai-desktop takes the **last** block of the output and

1. cleans it: the character rule above (what it refuses becomes U+FFFD) and no absolute path (a drive path such as
   `C:\work\x`, a share such as `\\host\share` and a folder at the root of a Unix system such as `/home/...` or
   `/tmp/...` become `<path>`; a relative path, a task id and a URL stay);
2. checks it: all four headings, each alone on its line and in this order, and at most 4096 bytes after cleaning (a raw block over 8192 bytes is refused before it is cleaned; a Git Bash path such as `/e/repos/x` is replaced as well)
   (longer is refused, not cut, so no heading is lost).

`GET /jobs/<id>` then carries, next to `output` (the list leaves both out):

```json
"summary": {
  "schema": "handoff-summary/1",
  "job_id": "0123456789abcdef",
  "date": "2026-11-23",
  "markdown": "## Getan ... ## Commits ... ## Prüfungen ... ## Offen ..."
}
```

or `summary_error` (no block, a block that does not end, a missing heading, too long) and no `summary`; the run itself
stays `done` either way. A failed or cancelled run has neither. The summary lives in the job in memory like the rest:
nothing is written to disk, and a new run of the job drops it. ai-desktop adds nothing to the task: the caller
(tasks-desktop, tasks.nvim) shows the summary like a review answer and writes it as a section, with the job id and the
date, only after the person's yes; the full stream never goes into the task.

**One answer (any other model).** The task goes to the model through the ModelRouter, as `/ask/stream`; no tools.

## Reviews (`kind: review-done`)

A finished task is checked against its acceptance (`src/review.cpp`). The caller sends the task as it was finished
(its Backlog file, with `commits` and `done_in`); the agent **only reads and answers**, nothing is written by it:

1. ai-desktop reads the `commits:` of the front matter (`[repo@sha, ...]` or a block list, at most 20) and runs
   `git -C <vault>/../<repo> show --stat --patch --no-color --no-ext-diff --no-textconv <sha>` for each (20 s, 48 KiB
   a diff, 160 KiB together, cut and said so). A repository that is not beside the vault, an unknown commit or a
   missing git is named in the prompt instead of a diff.
2. The CI of the commits, read by ai-desktop itself (`src/ci_status.cpp`; the agent gets no tool for it), with the
   testing command of testing.nvim (the setting `testing_cli`, else `testing` on `PATH`): the task's `ci:`
   (`pending`, `green`, `red`, written by tasks.nvim); per repository the kept results of `testing ci commit <sha>...
   --recall --root=<repo> --json=<file>` (`testing-ci-commit/1`, 60 s; it never runs a check and takes no turn in the
   queue; the file lies in `<config>/review-ci/<job>-<run>/` and goes afterwards): per commit each kept result
   (verdict, "(red)" for regression/unclassified/error/infra, quick or full, base, profile, system, WSL2; a quick
   result is named as no proof of the tree) and each green proof of its tree; and per repository `testing ci remote
   --json <repo>` (60 s; read-only, it asks GitHub with the person's token): the state of the CI run of origin/main's
   head, and per commit whether it is part of that head (`git merge-base --is-ancestor`). Only values of the schemas'
   lists, checked words and a link to github.com reach the prompt. Whatever answers nothing (no testing command,
   nothing kept, no repository here, a commit not on origin/main) is said as "not checked", never left out.
3. The prompt: the task, the diffs, the CI of the commits (step 2) with the rule for one line about it in the block
   (`- [ ] CI — offen: ...` when the task says `ci: red` or a run is red, `nicht prüfbar` when not checked, `erfüllt`
   only when every commit's hosted CI succeeded), and the instruction to decide for every line of `## Akzeptanz`/`## Acceptance`
   whether it is met, open or not checkable, with evidence (`path:line` or `repo@sha`), and to end the answer with one
   block from `<!-- review:begin -->` to `<!-- review:end -->`: a section `## Prüfung` (`## Review` in English), one
   line per criterion, and, when something is open, `### Folgetask (Vorschlag)` with `- title:` and `- summary:`.
4. On `claude-code`: the brief is not needed (a review claims nothing); `--tools Read,Glob,Grep` (the only built-in
   tools of the session) and `--strict-mcp-config` (no MCP server), `--allowedTools Read Glob Grep`,
   `--disallowedTools Bash Edit Write MultiEdit NotebookEdit WebFetch WebSearch` (a denial wins over the person's own
   settings of Claude Code, so the run stays read-only whatever `~/.claude` allows), the vault and the repositories of
   the commits as `--add-dir`, the working folder as for a hand-over. Another model answers once with the same prompt.
5. The block is a proposal. The caller shows it and adds it to the task as a section only after a yes (tasks.nvim:
   `:Tasks agent <id> kind=review-done`); a proposed follow-up task is created only after a second yes.

## Decisions (`kind: prepare-decision`)

A task that waits for the person (`status: decision`) is prepared, the same read-only way as a review: the diffs of
the commits its `refs:` name (`repo@sha`; paths in `refs` are left to the agent to read), read access to the vault, the
repository of the area and those of the references, the same tools allowed and refused. The prompt asks for 2 to 4
real options with their consequences, one recommendation with its reason and the assumptions nobody confirmed, and for
one block from `<!-- decision:begin -->` to `<!-- decision:end -->` with two sections:

- `## Vorschlag` (`## Proposal`): `### Optionen`, `### Empfehlung`, `### Offene Annahmen`;
- `## Offene Fragen` (`## Open questions`): one `### ...? [qN]` per decision, its options as unticked boxes, exactly
  one marked `(empfohlen)`: the format of tasks.nvim's questions, which `tasks answer` (and the question view of
  tasks-desktop) answers with one choice.

The agent decides nothing. The caller adds the sections only after a yes, and the task stays `decision`.

## Splitting a plan (`kind: split-plan`)

The caller sends the plan file as `markdown` (its id as `task_id`), with the list of the plan's tasks appended (id,
status, phase, title), so that a model without tools sees them too. The run is read-only as a review is (the vault and
the repository of the area to read); no commits are read, but ai-desktop puts the brief of the tasks family
(`tasks agent-brief`, the allowed values of every field) into the prompt when the tasks command is there, else the
values it knows. The prompt asks for what is missing to reach the plan's definition of done: no draft that repeats a
task of the plan, small checkable tasks, the plan's phases where they fit. The answer ends with one JSON object between
`<!-- split:begin -->` and `<!-- split:end -->`:

```json
{"phases": [{"name": "build", "new": false}],
 "tasks": [{"title": "...", "area": "...", "kind": "feature", "prio": 2, "effort": "S", "value": 3,
            "phase": "build", "summary": "...", "acceptance": ["..."], "after": ["area/slug", "#1"],
            "blocked_by": []}]}
```

`#N` in `after`/`blocked_by` names another draft of the list. Nothing is created by the agent: the caller shows the
drafts to tick and creates the ticked ones after a yes, a new phase only after its own question.

Why read-only and no note file: the result must never reach the task by itself, and a single place for it (the job's
output) is what the caller reads and offers. A private area asks first, as every job does.

## Drafts (`kind: draft-task`)

A free text (a note, a piece of a mail, a thought) becomes the fields of a new task (`src/draft.cpp`). The caller
(tasks-desktop's "Felder vorschlagen", tasks.nvim's `:Tasks new` with a text) sends the text as `markdown`, any
`task_id` (`draft/new`), its form's title or the start of the text as `title`, `area` empty or the area chosen so far,
and the values its vault allows:

```json
"choices": {
  "areas": ["ai-desktop", "tasks.nvim"],
  "kinds": ["task", "feature", "bug"],
  "tags": ["ui", "tasks-family"],
  "categories": ["ux"],
  "plans": ["ALL/ki-der-ai-familie-in-der-tasks-familie-tasks-an-einen-agente"]
}
```

`areas` and `kinds` must not be empty; every entry is a name of `[A-Za-z0-9._/-]` (1-200 bytes, at most 1000 a list).

1. **Private, always.** The area of a draft is not known yet, so the strictest class holds whatever `area` and
   `private` say: a local model runs at once, any other (Claude Code included) waits for a yes (`needs_confirmation`;
   the caller asks its person and sends `POST /jobs/<id>/run` with `confirm_private: true` and the secret, or the
   person answers in the dashboard). The dashboard does not come to the front: the answer goes to the form that asked.
2. **One answer, no tools.** On `claude-code` the call is `claude -p --output-format stream-json --verbose
   --append-system-prompt <system> --permission-mode default --tools "" --strict-mcp-config [--model <m>]
   --disallowedTools Bash Edit Write MultiEdit NotebookEdit WebFetch WebSearch Read Glob Grep Task TodoWrite` (no
   built-in tool and no MCP server at all; the refused list on top), in an empty folder of its own
   (`<config>/draft-work`, so no `CLAUDE.md` of a project is read), no `--add-dir`. Without Claude Code the job answers
   with `default_model`, and only when that is local. Any other model answers once.
3. **The prompt** lists the allowed values, asks for title, summary and acceptance in the language of the text, and
   for one block from `<!-- draft:begin -->` to `<!-- draft:end -->` holding one JSON object (a ```` ```json ```` fence
   is allowed). The text stands in a fence of its own, as data.
4. **The check.** When the run ends, ai-desktop reads the last block and checks it; `GET /jobs/<id>` then has either
   `draft` or `draft_error` (the run itself is `done` either way; `failed` only when the model gave no answer):

```json
"draft": {
  "schema": "tasks-draft/1",
  "title": "Knopf blau machen",
  "area": "tasks.nvim", "kind": "task", "prio": 2, "effort": "S", "value": 3,
  "tags": ["ui"], "category": ["ux"], "plan": "ALL/...",
  "summary": "Der Knopf wird blau.",
  "acceptance": ["Der Knopf ist blau"],
  "dropped": ["tags: made-up"]
}
```

| Key | Rule |
|---|---|
| `title` | required, one line, 1-300 bytes after trimming |
| `area`, `kind`, `plan` | one of `choices`; another value is left out and named in `dropped`; `""` means none |
| `tags`, `category` | lists (a single string is taken as a list of one); the allowed ones are kept (at most 20), the others dropped |
| `prio` | 1-3, `value` 1-5 (a digit as a string is taken); out of range: dropped |
| `effort` | `XS`, `S`, `M`, `L`, `XL`; another: dropped |
| `summary` | text up to 2000 bytes (lines allowed) |
| `acceptance` | up to 20 lines of at most 500 bytes; a leading `- [ ] ` is taken off, empty lines are left out |

A key that is missing stays missing (the form keeps its default). A value of the wrong type, a missing or empty
title, or a control character (the character rule above) makes the whole draft invalid: `draft_error` names why and
nothing is filled in. The caller checks the values once more against its own lists (they may have changed), fills its
form, and the person creates the task with the form's own button: ai-desktop never writes a task.

## Questions of a learning path (`kind: path-questions`)

A learning path ends with a few questions the person answers in writing. This kind proposes some (`src/questions.cpp`).
The caller (tasks-desktop) builds the text of the path itself and sends only what a model may know as `markdown` (goal,
points with their numbers, the questions there are), the id of the path as `task_id`, its area, and

```json
"choices": { "points": ["1", "2", "3"], "count": 5 }
```

`points` are the numbers of the points as strings (1 to 1000 of them, up to 6 digits each), `count` is how many questions
it wants at most (1 to 20).

It runs as a draft does (2. above): one answer, no tools, the same empty folder; the dashboard does not come to the front.
Unlike a draft it is private only when its area is, or when the caller says so with `private` (a path may name several
areas; ai-desktop knows only the one sent). The model answers with one JSON object between `<!-- questions:begin -->` and
`<!-- questions:end -->`. `GET /jobs/<id>` then has `draft_error`, or the checked answer in `draft`:

```json
"draft": {
  "schema": "tasks-path-questions/1",
  "questions": [{"question": "Was ist Ownership?", "point": "1"}],
  "dropped": ["question 2: longer than 300 characters"]
}
```

Each entry is judged alone: one line of 1 to 300 characters without a control character. One that is not, one given
twice and one more than `count` is left out and named in `dropped` by its place, never with its text. A `point` that is
not among `choices.points` is left out, its question stays. An answer without one good question is a `draft_error`. A
question is still foreign text: it may hold Markdown, so the caller shows it as text and writes it only after the
person's yes, through a door that lets it open no section.

## XP and rewards of a learning path (`kind: path-xp`)

The points of a learning path may carry XP, and its levels a reward. This kind proposes both (`src/path_xp.cpp`), only when
the person asks for it. The caller (tasks-desktop) sends the text of the path as `markdown` as above (goal, points with
their numbers and the XP they have, the levels), the id of the path as `task_id`, its area, and what it wants values for:

```json
"choices": { "points": ["2", "3"], "levels": ["1", "done"] }
```

`points` are the numbers of points as strings (up to 1000, up to 6 digits each), `levels` the numbers of levels (`1` to
`20`) and `done`, the line of the whole path. Either list may be absent or empty, not both; rewards are asked for only with
levels.

It runs, and is private, as the questions above. The model answers with one JSON object between `<!-- xp:begin -->` and
`<!-- xp:end -->`; `GET /jobs/<id>` then has `draft_error`, or the checked answer in `draft`:

```json
"draft": {
  "schema": "tasks-path-xp/1",
  "points": [{"point": "2", "xp": 15, "why": "Kurz, aber neu."}],
  "rewards": [{"level": "1", "reward": "Ein Eis"}],
  "dropped": ["point 2: given twice"]
}
```

Each entry is judged alone: a point or level that was asked for, once, XP a whole number from 1 to 1000, a reward of 1 to
200 characters on one line without ` · ` and ` | ` (they part the line of a level). What is not is left out and named in
`dropped` by its place, never with its text (at most 50 of them). A reason (`why`, up to 200 characters) that is no line
goes, its XP stay. An answer without one value is a `draft_error`. Reasons and rewards are foreign text: the caller shows
them as text, and writes values only after the person took them.

## Images (`kind: image`)

A short prompt (`markdown`, at most 2000 bytes, not empty: "ein roter Stern auf einem Pferd") becomes a square badge
(`src/image.cpp`), for a caller such as tasks-desktop to accept or reject. `task_id`, `title`, `vault` and `area` say
what the badge is for, as in every job; the dashboard does not come to the front for it (the answer goes to the app
that asked).

1. **The backend.** The setting `image_backend` (`AI_DESKTOP_IMAGE_BACKEND`) decides, and the default keeps the
   prompt on this machine:
   - `svg` (default): a language model draws an SVG. The model is the job's `model`, else `default_model`; it must be
     local (Ollama, or a custom model on a loopback address), else the job fails with "nothing was sent". Free, and
     the prompt never leaves the machine.
   - `openai`: OpenAI's Images API (`POST /v1/images/generations`, model `gpt-image-1` unless the job names
     `gpt-image-1-mini`, 1024x1024, `quality: low`, a PNG with a transparent background) with the key of
     `OPENAI_API_KEY`. It costs money (about 0.01 $ a picture at quality low) and the prompt goes to OpenAI. Only
     with this setting does a model `gpt-image-*` run at all; with `svg` it fails before anything is sent. A private
     area waits for the person's yes first, as every job does; a model `gpt-image-*` counts as a cloud model there
     whatever a custom model of that id or `AI_DESKTOP_PREFIXES_OPENAI` says. `AI_DESKTOP_OPENAI_BASE_URL` (an origin) points the
     call elsewhere (a proxy, the stand-in of the tests); a key goes over plain http to this machine only.
2. **The SVG and its check.** The prompt asks for one SVG document with a `viewBox` of the size, only shapes, no
   script, style, image, link or animation; the request's text stands in a fence of its own, as data. ai-desktop
   takes the document from the first `<svg` to the last `</svg>` of the answer and keeps it only when it passes an
   allow-list (`image::check_svg`): at most 64 KiB and 4000 elements, nested at most 64 deep, the character rule
   above, one root `<svg>` with `xmlns="http://www.w3.org/2000/svg"` and a `viewBox`; the elements `svg g defs symbol
   use title desc path circle ellipse rect line polyline polygon text tspan stop linearGradient radialGradient
   clipPath mask` and the attributes of drawing (geometry, paint, text, gradients, `id`, `class`, `style`,
   `transform`, ...) only; no `on...` attribute; `href`/`xlink:href` only to `#id`, `url()` only to `#id`; at most
   32 `<use>`, none pointing to an element that holds a `<use>` (a copy of copies grows exponentially when drawn); no
   `javascript:`, `data:`, `http(s):`, `file:`, `@import` or `expression(` in any value; no DOCTYPE, entity, CDATA
   section or processing instruction (an XML declaration at the start is allowed), no character reference but
   `&amp; &lt; &gt; &quot; &apos;`. An answer that fails the check keeps no file: the job is `done` with
   `image_error` saying why (as a draft has `draft_error`). A PNG of OpenAI must start with the signature of PNG and
   be at most 8 MiB.
3. **The file.** The picture is written to `<config>/images/<job id>-<run>.svg|png` and the job shows its metadata
   (in the list too):

```json
"image": {
  "schema": "ai-desktop-image/1", "state": "ready",
  "format": "svg", "media_type": "image/svg+xml", "file": "C:/Users/.../ai-desktop/images/3f9c0a1b2c3d4e5f-1.svg",
  "bytes": 812, "size": 256, "width": 256, "height": 256, "style": "badge",
  "backend": "svg", "model": "llama3.1:8b-q5_K_M", "created": "2026-12-16T09:12:00Z"
}
```

   `size` is what was asked, `width`/`height` what was drawn (an SVG scales; OpenAI draws 1024). `image_options`
   repeats the request's `{size, style}`.
4. **The answer of the caller** (the dashboard's session token or the control secret, like every route of a job):

| Route | What |
|---|---|
| `GET /jobs/<id>/image` | the bytes while the picture waits (`404` after), with `Content-Type` of its format, `Cache-Control: no-store`, `Content-Disposition: attachment` and the policy `default-src 'none'; style-src 'unsafe-inline'; sandbox`: shown as `<img>` (or from a `blob:`), it is a picture; opened as a document, it runs nothing |
| `POST /jobs/<id>/image/accept` | `{job_id, image, data}`: `data` the bytes in base64, `image.state` `accepted`; the file goes. The caller writes the bytes where it keeps them (tasks-desktop: in the vault, after the person's yes) |
| `POST /jobs/<id>/image/reject` | `{job_id, image}` with `state` `rejected`; the file goes |

   The file is read only when it is a regular file directly in that folder (neither may be a link or a junction),
   within its size, and passes the check of its format again; else the picture counts as gone (`404`, accepting
   `409`).

   The dashboard shows a waiting picture as `<img>` with "Save and accept" and "Reject". It has no vault to write to, so
   it first saves the picture, which it holds in full by then, as a download of the browser and then accepts it; the app
   that asked can no longer get it. A picture somebody else answered meanwhile is said to be answered. Without a picture
   it shows `image_error`.

   Both answers are once only (`409` after, or when the job has no picture). The file also goes when the job is put
   away (`DELETE /jobs/<id>`), runs again, is pushed out of the store (100 jobs), and with the server's end; a start
   after an end without cleanup removes what is left in the folder. **ai-desktop never writes a picture into a vault:**
   nothing lands there without the caller's acceptance.

Why a file and not the job's memory: a PNG is up to a few MiB and the caller may want to show it before it answers;
the file lives in the person's config folder and only as long as the question is open.

## The control secret

At every start ai-desktop makes 32 random bytes (the random source of the system: `BCryptGenRandom`, `/dev/urandom`)
and writes them as 64 lower-case hex digits and a line feed to `control.secret` in its config folder
(the folder of `hub.json`: `AI_DESKTOP_CONFIG_DIR`, else `%APPDATA%\ai-desktop`, `~/.config/ai-desktop`,
`~/Library/Application Support/ai-desktop`; never the old loomAI folder that `config.json` may still be read from),
the file and the form of `control.secret` of the appkit hubs (`appkit-core/src/registry.rs`):

- An old file is removed first, and the secret goes into a new file that has its rights from its first moment: a
  program that opened the old one (or planted it) keeps a handle on that file only, never on the secret.
- Windows: the rights are the current user alone (one entry, full control, nothing inherited: the folder's inherited
  list can name other groups), given when the file is created. If they cannot be given or the old file cannot be
  removed, no secret is written and `POST /jobs` answers `503`; the server runs on.
- Elsewhere: mode `0600`, the file made with `O_EXCL` (never through a link).
- It is written once the port is bound, like `hub.json`: a second start whose port is taken leaves the secret of the
  running server alone.
- The file is removed when the server ends (also on Ctrl+C, closing its console, SIGINT, SIGTERM), together with
  `hub.json`; after a crash the next start replaces it. The compare is constant in time.

A family app reads the file each time it sends (the secret changes with every start) and sends
`Authorization: Bearer <hex>`. Where ai-desktop listens, and its pid for the focus right below, come from `hub.json`
in the same folder (README, "Found by the other apps").

## Bringing the window to the front

Windows does not let a process in the background take the focus (the foreground lock). The app that hands over the
job is in the foreground (the person just clicked or typed), so it grants the right before it sends:
`AllowSetForegroundWindow(<pid of ai-desktop>)`, the pid from the discovery file. ai-desktop then

1. brings a window whose title starts with `ai Dashboard` / `KI Dashboard` (the dashboard tab is open and shown) to
   the front, restoring it when it is minimised; the page selects the new job from the event it gets;
2. else opens `http://127.0.0.1:<port>/#job=<id>` in the default browser, passing its right on
   (`AllowSetForegroundWindow(ASFW_ANY)`), and the page selects that job.

Without the right Windows flashes the task bar button instead, which is the right thing for a request nobody gave. On
Linux the page is opened with `xdg-open` (only with a display), on macOS with `open`. `AI_DESKTOP_JOBS_FOREGROUND=0`
turns all of it off (the tests do).

## Private areas

The setting `private_areas` (comma-separated area names, `AI_DESKTOP_PRIVATE_AREAS` locks it; matched without regard
to case, since an area is a folder and `Kunde` and `kunde` are the same one on Windows) names the areas whose
tasks go to a local model only: a custom model on a loopback address, or a model of Ollama while `ollama_host` is a
loopback host (`localhost` in any case, `127.0.0.0/8` written as four numbers, `::1`, with or without scheme and
port). With `ollama_host` on another machine, `0.0.0.0` or a value that cannot be read, Ollama's models are not local
and a private task is held like one for a cloud model. An SSH tunnel to another machine looks like loopback and counts
as local, and so does a proxy or a second Ollama on another port of this machine that passes requests on: neither can be
told apart from here. A request may also say `"private":
true`. A private job that is to run on any other model is held (`needs_confirmation`); the dashboard asks
"The area ... is private. ... is not known to run locally: shall the task go there anyway?", and only the answer
yes sends it (`confirm_private`). The yes is one to the model the job was held for (`model` of the job): without a `model`
in the answer that one runs, and with another one that is not local the job is held for it and the question comes again.
Nobody else can answer the question: the run route wants the dashboard's session
token or the control secret, which neither a web page nor a program of another account has. A program of the person
has the secret (see the threat model), so the question protects against pages, other accounts and mistakes, not
against a program of the person that means harm.

Whether a job is private is judged when it starts, by the settings of that moment, not of when it came: an area made
private meanwhile holds the jobs that wait. Both questions, private and local, are asked once more right before the
text goes out, since a run may first read diffs or a brief: when the area became private by then or `ollama_host`
names another machine, the job fails and nothing is sent. Only the person's yes to this run lasts. A job deleted or
stopped by then sends nothing at all.

For "local" only the text of the setting counts, never what the name resolves to, so a name whose lookup still hangs is
not local. `claude-code` is never local, whatever `AI_DESKTOP_PREFIXES_CLAUDE` says.

A model that Ollama passes on to its own cloud is not local either: its tag is `cloud` or ends in `-cloud`, or Ollama names
a `remote_host` for it in `GET /api/tags`, whatever name it was given. Before a private text goes out Ollama is asked for its list at
that moment (4 s at most). When it does not answer, or does not list the model, nobody knows where it runs, and that
counts as not local: the job waits for a yes.

## When the settings are lost

Without the settings of the person ai-desktop does not know which areas are private, whether jobs are taken and which
models are their own. The defaults would protect less than what was set, so two cases have rules of their own. A new
installation without a `config.json` is neither of them.

**`config.json` cannot be read** (another program holds it, a missing right). Nothing is written over it, and it counts
again as soon as it can be read, without a restart. Until then:

- `POST /jobs` and `POST /jobs/<id>/run` answer `503`, also with `confirm_private`; a job that waits stays as it is;
- `/ask` and `/ask/stream` ask local models only, else `503` with a sentence that says why (on the stream the same
  sentence as an `error` event, since its clients read nothing else);
- `PUT /settings` answers `500`.

**`config.json` was not valid.** It is moved to `config.json.corrupt-<time>` beside it and the defaults take its place.
Every job then counts as private: it goes to a local model, or after a yes. This holds over a restart (the key
`settings_reset` in the new `config.json`, or the backup alone when that could not be written) and ends when the person
saves `private_areas`, or sends `"confirm_reset": true` with `PUT /settings`, as the button of the dashboard does.
Saving any other setting does not end it.

Until then `/ask` and `/ask/stream` ask local models only, else `503` with a sentence that says why (on the stream as an
`error` event), also when the caller names a cloud model or has one in its fallback chain. Add your own models again
before you save (`POST /models/custom`; the backup lists them as `custom_models`): without its entry, a local model whose
name begins like one of a cloud provider counts as that provider's, so it is refused now and goes there afterwards when a
key for it is there.

The dashboard shows a notice in both. `GET /settings` has `trouble`: `{"state": "ok" | "unreadable" | "reset",
"detail": "<the reason, or the name of the backup>"}`, `/health` the state alone as `settings_state`.

## Settings

| Key | Env | Default | Meaning |
|---|---|---|---|
| `jobs` | `AI_DESKTOP_JOBS` | `on` | `off` refuses every `POST /jobs` (403); the jobs already there can still be run |
| `private_areas` | `AI_DESKTOP_PRIVATE_AREAS` | (none) | see above |
| `ask_proof` | `AI_DESKTOP_ASK_PROOF` | `warn` | a request to `/ask`, `/ask/stream` or `/usage/events` without a proof: `warn` answers it and names the route in the log, `require` refuses it (401); see "The login of the dashboard" |
| `jobs_model` | `AI_DESKTOP_JOBS_MODEL` | `claude-code` | the model of a job that names none |
| `claude_cli` | `AI_DESKTOP_CLAUDE_CLI` | (PATH) | absolute path of Claude Code |
| `tasks_cli` | `AI_DESKTOP_TASKS_CLI` | (PATH) | absolute path of the tasks command (`bin/tasks` of tasks.nvim) |
| `testing_cli` | `AI_DESKTOP_TESTING_CLI` | (PATH) | absolute path of the testing command (`bin/testing` of testing.nvim), asked by a review for the hosted CI |
| `image_backend` | `AI_DESKTOP_IMAGE_BACKEND` | `svg` | how an image job draws: `svg` (a local model, the prompt stays here) or `openai` (gpt-image, costs money, the prompt goes to OpenAI); see "Images" |

The first two are in the dashboard under Options, "Jobs"; all are in `GET/PUT /settings`.

## The login of the dashboard

127.0.0.1 is reachable by every account of the machine, and a program can send any `Origin`. So every route with an
effect, and every route that reads jobs or settings, wants a proof only the person can have (`src/session.hpp`;
the pre-routing handler of `src/main.cpp` asks for it before any route):

- `/jobs` (all but `POST /jobs`, which wants the control secret itself), `/settings`,
  `/keys`, `/models/custom`, `/usage` (all but `POST /usage/events`), `/events`;
- by the setting `ask_proof`: the routes ai.nvim uses (`POST /ask`, `/ask/stream`, `/usage/events`), see below;
- open: the files of the dashboard, `/health`, `/models`, `/models/info` and the two routes below.

A **program** sends the control secret (`Authorization: Bearer <control.secret>`). The **dashboard** sends a session
token (`Authorization: Bearer <token>`), which it gets for a ticket:

| Route | Who | What |
|---|---|---|
| `POST /session` | anybody with a ticket | `{ "ticket": "<hex>" }` → `{ "token": "<hex>" }`; a one-time ticket is used up. With the control secret and no ticket it gives a token too. `401` for an unknown, used or expired ticket |
| `POST /session/ticket` | the control secret | `{ "ticket": "<hex>", "expires_in": 120 }`: a one-time ticket for a program that opens the dashboard at `http://127.0.0.1:<port>/#ticket=<ticket>` (the hub's tile, the dashboard link of a family app) |

| `POST /shutdown` | the control secret | `{ "ok": true }`, then the server ends (its jobs and its `hub.json` go as at Ctrl+C): what `ai-desktop stop` sends |

**The routes ai.nvim uses.** ai.nvim and the dashboard send the proof with them; an older ai.nvim or a script of yours
may not. With `ask_proof` = `warn` (the default) such a request is answered, and ai-desktop writes one line per route and
start to its log (the console, or `server.log` of ai-desktop-tray): `POST /ask without the control secret ...`. When no
such line comes any more, set `require`: the request then gets `401`. Until then a program of another account of this
machine can use your models, at your cost, and write usage events. While the settings are lost (see above) `require`
holds, unless `AI_DESKTOP_ASK_PROOF` says `warn`.

Where the page gets its ticket:

- the **tray icon** of ai-desktop-tray (Windows: a click, or "Open dashboard"; also its start from the Start menu)
  opens the dashboard with a one-time ticket (`/#ticket=<hex>`), as `ai-desktop open` does;
- a **console** of ai-desktop (the server run in a terminal) shows `Dashboard: http://127.0.0.1:<port>/#ticket=<hex>`, a
  ticket good while the server runs and more than once (the person may click it again after closing the browser). Only
  a console gets it: when stdout goes to a file (ai-desktop-tray's `server.log`) or a pipe, the line names the plain
  address;
- the address ai-desktop opens for a **new job** carries a one-time ticket (`/#job=<id>&ticket=<hex>`), on Windows. On
  Linux and macOS the command line of `xdg-open`/`open` and of the browser can be read by other accounts
  (`/proc/<pid>/cmdline`), so no ticket goes there; the page then asks for the console's link;
- a **program with the secret** asks `POST /session/ticket`.

The page trades the ticket at once and takes it out of the address (`history.replaceState`), keeps the token in
`localStorage` and sends it with every request; `/events` is read with `fetch()` for that (`EventSource` cannot send
the header). Without a valid token it shows "Not logged in" and how to get in. A tab that was open before takes over
the login of another tab by itself: on a `401` it looks for a newer token there, and keeps what was typed (also into a
job that went with the server). **Why `localStorage` and no cookie:** a cookie knows no port, so a cookie of
`127.0.0.1` would go to every server on any port of that address, a server of another account included, as soon as the
person's browser loaded a page of it (`SameSite` does not help: all ports are the same site). `localStorage` belongs
to the origin, port included. A script of the page could read it, but the page runs only its own script (the
Content-Security-Policy with Trusted Types).

Tickets and tokens are 32 random bytes, kept in memory only and new at every start (a token of the last start gets
`401`), compared in constant time, at most 32 tokens at once (the oldest goes). A ticket travels in the fragment of
the address, which a browser never sends to a server, so no server log or proxy sees it; the answers of both routes
carry `Cache-Control: no-store`.

## Threat model

**What is protected:** the person's tasks (they can be private: a private area, a customer), the models and keys of
ai-desktop (a run costs money and sends text to a provider), and the person's attention (a job brings a window to the
front).

**Trust boundary:** the user account on this machine. Every program that runs as the person can read their files,
the control secret included; that is the same boundary as the appkit hubs, and a program with those rights could as
well read the vault itself. The management API holds that boundary against everything else that reaches
`127.0.0.1` (every program of every user account on this machine): each route with an effect, and each route that
reads jobs or settings, wants the control secret or a session token of the dashboard (see "The login of the
dashboard"); an `Origin` proves nothing. The routes ai.nvim uses (`/ask`, `/ask/stream`, `POST /usage/events`) want it
only with the setting `ask_proof` = `require`; the default `warn` answers a request without it and says so in the log.

| Attacker | Attack | Defence |
|---|---|---|
| A web page in the person's browser | `fetch`/form `POST /jobs` to 127.0.0.1 (CSRF) | a browser always sends `Origin` on a POST (and `Sec-Fetch-*`): refused with 403 before anything else, the dashboard's own origin included. The page cannot read `control.secret`, so it has no secret; `application/json` makes a cross-origin request a preflight, which gets no CORS headers (no `Access-Control-Allow-*` anywhere). |
| A web page through DNS rebinding | a name of its own resolved to 127.0.0.1, so the browser treats it as same-origin and sends no `Origin` on a GET | every request of the server (the pre-routing handler) must name `127.0.0.1`, `localhost` or `[::1]` with the port in `Host`: a foreign name gets 403, so the page reads no job and no setting. The routes of the jobs also refuse a request without `Host`. |
| Another machine | reach the port | the server binds `127.0.0.1` only. |
| Another user on this machine | read the secret, send jobs, use the routes of the dashboard | the file is readable by the person only (Windows: protected ACL with one entry; elsewhere 0600), so `POST /jobs` is closed; the other routes want the secret or a session token (next row). Its own server on another port gets no token either: the page keeps it in `localStorage`, which is per port (a cookie would not be). On Linux and macOS it could read the command line of a browser that ai-desktop starts, which is why no ticket goes there. **Not defended:** the ai.nvim contract (`/ask`: it can use the models at the person's cost). |
| A local program without the secret (another account's) | send a job, confirm a private area, put jobs away, change the settings or the keys, read the jobs | `401` for all of them, a forged `Origin: http://127.0.0.1:<port>` included: run, cancel, delete, `GET /jobs`, `GET/PUT /settings`, `/keys`, `/models/custom`, `/usage` and `/events` want the control secret or a session token, and `POST /session` gives a token only for a ticket. So it cannot send a private job to a cloud model without the person's yes, nor set `claude_cli` to a program of its own. A program of the person has the secret anyway. |
| A family app gone wrong | flood the dashboard, send huge or hostile text | 10 jobs a minute (counted after the secret, so a stranger cannot use them up), 320 KiB a body, 100 jobs kept, 2 runs at once; every text follows the character rule above (no bidi trick, no escape sequence for a terminal); the page shows the text as text only (Trusted Types, `textContent`/`value`). |
| A stolen old secret | replay it | a new secret at every start; the file is removed at the end. |
| A cloud provider | gets a private task | only after the person said yes in the dashboard; a local model needs no question. |
| OpenAI's Images API | gets the prompt of a badge, costs money | only with the setting `image_backend = openai` (the default `svg` draws with a local model and refuses a cloud model before anything is sent); a private area asks first as above. |
| A model's SVG | a picture that runs a script or loads something from outside when shown | the allow-list of "Images" (no script, style, event attribute, outside reference or entity), and the picture is meant to be shown as `<img>` only (which runs no script at all); its route answers with a sandbox policy, `nosniff` and as an attachment. |
| A review that writes | the review agent changes the task or the code it checks | the session has only Read, Glob and Grep (`--tools`) and no MCP server (`--strict-mcp-config`), the writing ones are refused explicitly as well (`--disallowedTools`), no shell; ai-desktop runs only `git show` itself; the result goes to the task only after the person's yes. |
| Focus theft | a job steals the focus at a bad moment | ai-desktop never takes the focus on its own: only with the right the sending app granted at the person's click. |
| The agent (Claude Code) | it writes in the vault and the repository of the area, runs `tasks` and `git` (commit and push as the person) | it runs as the person, in the folders of the task (the file tools; see below for git): in the repository of the area only in a git worktree of its run (made from `origin/main`, removed at the end), so its file tools never reach the shared checkout and a careless `git add -A` cannot take another session's uncommitted work into its commit (it shares the repository's refs, config and hooks, so `git -C` still reaches the checkout), with the tools of its list (the shell tool only for `tasks`, `git` and the `ci commit` / `ci land` of the checks, no web tool, no MCP server; print mode refuses the rest) and the person's own Claude Code settings. **This is no sandbox:** `git` with `Write` can start any program as the person (and so can `scripts/test.sh ci commit`, since the agent can write that file of the repository), e.g. a hook it writes into `.git/hooks` and then triggers with `git commit`, `core.hooksPath`, `core.sshCommand` or an alias `!...` it sets with `git config` (`git -c` for one call and `git push --no-verify` are refused since 2026-11-21, which stops a mistake, not this), and git reaches any remote it is told to; so whatever such a program can do (network, files outside the task's folders), a steered agent can do too; it claims under its own name (`ai-desktop:<job>`), so a task it holds shows who; a claim of somebody else stops it (the brief says so). A run is started by a family app with the secret or by the person in the dashboard, never by a page. Stop ends it with its whole process tree (a job object on Windows, a process group elsewhere), and so does the end of ai-desktop. |
| The WIP commit of a run's leftovers | ai-desktop commits, as the person, what a (steered) agent left uncommitted in its worktree, so it can hand content into a commit it never made | the commit is made by ai-desktop, not the agent, and says so: subject `wip(ai-desktop job <id>): ...`, the files and "nobody checked these changes" in the body; it holds exactly the worktree's changes that `.gitignore` lets through (`git add --all -- .` inside the worktree, nothing outside it, no ignored file such as `.env`), goes through the repository's hooks and the person's signing like any commit, and stays on the job's branch `ai-desktop/job-<id>-<run>`: ai-desktop never pushes it, never merges it, never puts it on main. Taking it over is the person's decision. When the commit fails, the worktree stays as it is. |
| The checks of a repository (`CLAUDE.md`) | a `CLAUDE.md` of the repository (of a foreign or steered stand too) names commands, and the brief passes them on as the checks (`checks.source = claude-md`) | they stay text in the brief: the allowed tools are a fixed list in ai-desktop (`agent::allowed_tools()`), never taken from the brief or the repository, so a file in the repository cannot decide which shell commands run without a question. The agent may run such a command only where the person's own Claude Code settings already allow it (e.g. their linters); anything else is refused in print mode, as before. The only check commands ai-desktop allows are `ci commit` and `ci land` (no `ci:*`: `ci trust` stays the person's). |
| A task steering the agent (prompt injection) | text in a task file tells the agent to do something else | the tool list bounds what it can do directly, but not what a program started through git can do (row above): a steered agent can in effect run any program as the person. What it did through its tools is in the job's output, and its commits are in git; what such a program did is not necessarily. A task from a vault the person does not trust must not be handed over. |
| The settings `claude_cli` / `tasks_cli` / `testing_cli` | a program sets them to another executable | only an absolute path, set through `PUT /settings`, which wants the control secret or a session token: neither a page (Origin, Host) nor a program of another account gets there. |

**Not covered:** a program running as the person (it has the secret, the vault and the person's Claude Code
anyway); another user account on this machine as far as the routes ai.nvim uses go, unless `ask_proof` is `require`;
an agent doing harm with its tools (it can change and push the repository of the area, and through git start any
program as the person): what it committed is in git and can be reverted; the real boundary is the person's account,
not the tool list.

**The agent may push (decision of 2026-11-18).** `Bash(git:*)` includes `git push`, on purpose: a task is finished
when its commits are pushed, and a commit that stays local goes unnoticed. The barriers are the repository's own:
its pre-push hooks (a repository that is pushed only by hand refuses an unconfirmed push) and its CI, which judges
every push. Since the decision of 2026-11-21 two git calls are refused (`--disallowedTools "Bash(git push
--no-verify:*)" "Bash(git -c:*)"`, which wins over `Bash(git:*)`): `git push --no-verify` would skip the pre-push
hook, and `git -c <key>=<value>` would set a config value for one call (`core.hooksPath`, `core.sshCommand`, an alias)
that starts a program of the agent's choice. Nothing in the brief needs either: its checks run `git pull --rebase
origin main`, `git log`, `git push origin HEAD:main` and the `ci` commands, and the git those commands start
themselves (`testing ci land`, `scripts/test.sh`) is a child process, which the tool rules do not reach. These rules
hold against a mistake, not against a steered agent: they match the start of the command only (`git push origin
HEAD:main --no-verify` is not caught, nor is `git commit --no-verify`), `git config` can still set the same values
for good, and the agent can change the hooks themselves. The CI on the remote is the barrier the agent cannot
reach. Forbidding the push altogether would be one more entry (`Bash(git push:*)`), should a repository ever need
that.
