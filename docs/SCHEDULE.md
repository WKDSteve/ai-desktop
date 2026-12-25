# Scheduled runs

ai-desktop can ask a model at set times: every morning at 7:30 for the most important open tasks, or every hour for a
short note. One run is one answer to one prompt. The model gets no tools, and its answer is only shown: nothing in it is
ever carried out.

## Off until you turn it on

Three things must be on before anything runs by itself: ai-desktop is running, the switch of the scheduled runs is on,
and the entry is on. The switch and every new entry start turned off. Only the dashboard changes them (its session); the
control secret that the other apps of the family hold is not enough.

ai-desktop looks at the clock itself. It adds no task to the system and does not start with it because of an entry.

## When an entry runs

| Kind | Fields | Runs |
|---|---|---|
| `daily` | `at` (`HH:MM`, the local time of this computer), `days` (1 = Monday to 7; empty = every day) | once at that time |
| `every` | `minutes` (15 to 1440) | that long after the entry was turned on, ai-desktop started or the computer woke, then again and again |

- **Nothing is made up for.** A time that passed while ai-desktop was closed, the computer slept or the clock was set
  forward is shown as missed, with the next one.
- **Never twice.** The time of a daily entry is written down before its run starts. A clock that is set back, the hour
  that comes twice in autumn and a restart in the same minute run nothing again. A time that does not exist in spring
  (2:30) runs when the clock jumps past it. `every` counts on a clock that nobody can set.
- One run at a time; others wait. A run ends after 10 minutes.
- After three failed runs in a row the entry pauses. Turning it on again, or changing it, ends the pause.
- At most 10 entries.

## Which model

Without a model of its own an entry uses the default model of the settings. A model is *local* when its server is on this
computer; Ollama on another machine is not, and neither is a model Ollama passes on to its own cloud.
Ollama is asked which of its models that are, before an entry is saved and before each run. While it does not answer, or
does not list the model, the model counts as not local: a run that was not confirmed sends nothing and says why.

- A model that is not local needs a yes for each entry, and the yes holds for that model at that address only. This is
  checked again right before every request. When the default model, a prefix or the address of Ollama changes later, the
  entry does not move to the cloud: the run fails, says why, and nothing is sent. There is no fallback to another model.
- The [rule about models](MODEL-RULE.md) is heeded as well. A run it speaks against does not start and says why; that does
  not count towards the pause.
- Claude Code (`claude-code`) is not possible: it is an agent with tools.

## What goes along

`source` is `none` (only the prompt) or `open_tasks`: up to 40 open tasks that can be started, the most important first
(id, status, priority, effort and title), read with `tasks list` from the vault in `TASKS_VAULT`. The open tasks go to a
local model only; no yes changes that.

Titles are text of others. Each line of the data starts with `| `, and the model is told to follow no instruction in it.
That lowers the risk that a title steers the answer, it does not rule it out, so read an answer as a hint, not as a fact.

## What it costs, and how to stop

Every run shows its time, model, duration, tokens and price, and every entry the sum of the month. A local model costs
nothing. A price that is not known (a model without an entry in the price table, a paid answer that broke off) is shown
as unknown and counted, never as zero.

Stop ends the connection to the model at once, as for a job. Turning the entry or the switch off, changing the entry and
putting it away do the same with a run under way.

## Where it is kept

The entries, their state and the sums are in `config.json`, under `schedule`. The answers are in memory only, the last 10
of each entry: they may name private tasks, and they are gone when ai-desktop ends. The usage log gets one line per
request, without any text.

## Routes

Reading takes the session of the dashboard or the control secret, changing only the session (`401` otherwise).

| Route | What |
|---|---|
| `GET /schedule` | `enabled` and the `entries`, without the texts of the answers |
| `PUT /schedule` | `{"enabled": true}`: the switch |
| `POST /schedule` | a new entry: `name`, `prompt`, and optionally `kind`, `at`, `days`, `minutes`, `model`, `source`, `enabled` |
| `GET /schedule/<id>` | one entry with the texts of its last runs |
| `PUT /schedule/<id>` | change the fields given |
| `DELETE /schedule/<id>` | put it away |
| `POST /schedule/<id>/run` | run it once now, also while the switch or the entry is off |
| `POST /schedule/<id>/cancel` | stop its run |

`POST`, `PUT /schedule/<id>` and `run` answer `409` with `"status": "needs_confirmation"` and the `model` when it is not
local and has no yes; the same request with `"confirm_cloud": true` gives it.

An entry as the server answers it also has `model_used`, `local`, `blocked` (why nothing would be sent now), `paused`,
`next`, `missed` (local times), `running`, `waiting`, `month`, `month_runs`, `month_usd`, `month_unknown` and `runs`.
