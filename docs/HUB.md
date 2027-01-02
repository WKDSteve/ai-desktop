# The hub

Sessions of different accounts and providers (two Claude accounts, another provider, a local model) work on one thing
together by passing messages through ai-desktop. One of them is the *orchestrator*: it hands out work and gets the
reports. The hub carries the messages, keeps the list of the participants and knows who holds the role. It is not the
`hub.json` of the app family.

You set it up on the page *Hub* of the dashboard, a session connects over MCP, and a hook of Claude Code wakes it when
a message comes. Everything stays on this computer, unless you let your other computers in.

## Set it up

1. On the page *Hub*, turn the hub on.
2. Add a participant for each session. Its secret is shown this once: put it into the environment variable
   `AI_DESKTOP_HUB_SECRET` of that session, and copy the entry below it into the `.mcp.json` the session reads.
3. Give one of them the role.
4. For a message to wake the session: see "Wake a session".

The page also shows the last 50 messages with their text, whether each was read, when a participant was last seen and
whether it can be woken right now. A new secret and removing a participant ask first.

## Off until you turn it on

The hub is off in a new installation. The switch, the participants and the role are changed with a session of the
dashboard only; the control secret that the other apps of the family hold is not enough.

ai-desktop knows no login of any provider here. A session signs in with its own program, as always, and the hub gives it
a secret for the hub alone.

## Participants and the role

- A participant has an `id` (a-z, 0-9, single `-`; at most 40), a `provider` (`claude`, `openai`, `gemini`, `local`,
  `other`), and if wanted a `name` and an `account`, a label you choose. At most 32.
- Its secret is shown once, when it is added or renewed. ai-desktop keeps only the SHA-256 of it. A renewed or removed
  secret stops at once.
- One participant holds the role, or nobody. Every change of the role counts its *term* up. To hand out a task a session
  names the term it believes in: a session that lost the role and does not know it yet gets `409`, so two orchestrators
  never hand out work at the same time. A change of the role names the term you saw (`if_term`), so two open dashboards do
  not overwrite each other.
- The role does not stop work that was handed out before it moved.

## Hand over the role

On the page *Hub*, choose who gets the role next. There are two ways:

- **Hand over**, when the orchestrator still answers. It keeps the role for now, but hands out no new task (`409`), and is
  woken to look. It lets the running work end or describes it, and gives the role away with its report (`hub_handover`). In
  one step the role moves, the term counts up and the report is the first message of the next one, which it wakes. You can
  cancel until then.
- **Give it at once**, when it does not answer any more or its account is at the limit. It loses the role now, without a
  report. Both are told.

There are never two: the role is one entry with one term in `config.json`, written in one go, also after a start of
ai-desktop. A handover that was asked for survives a start too.

So that no work goes out twice, the next one cannot hand out a task before it has read the report, and `hub_me` shows it
`open_tasks`: what was handed out, to whom, with the beginning of the text, as long as the one that got it has sent no
`report` with its number as `reply_to`. The last 100, in memory only: after a start of ai-desktop the report and the log
are what is left. The hub knows nothing of task lists outside it: the tools tell the next one to look at the claims there.

Only you say who gets the role. A session cannot give it to one you did not name, so no text of a stranger can move it.

### On call from the chat

Tell a session "make `next` the orchestrator". It asks with `hub_request_role`, and that is all it can do: the role stays,
work goes on, and the question waits for you for 15 minutes on the page *Hub*:

> Hand over the role of the orchestrator? Now: `boss`. Next: `next`. Asked by `worker`. Only you decide this. Nothing
> changes without your yes.

*Yes, hand over the role* starts the handover above (or gives the role when nobody holds it). *No* ends it, and the session
is not heard with another question for ten minutes. One question stands at a time; it is over when the role changes.

Your yes counts on the page only, where a session of the dashboard is needed. With *Confirm a change of the role in the
chat too* (`chat_confirm`, off by default) a client that can show forms, as Claude Code does, puts the same question in
the chat: tick the box and accept. That is easier and weaker. The answer comes through the program of the session: a hook
(`Elicitation` in Claude Code) can answer in your place, and so can any program that has the secret of the participant,
the session itself included. Turn it on only when you accept that. The log says where a yes came from (`by`). A client
without forms, or with an older protocol, leaves the question on the page.

## Connect a session

`http://127.0.0.1:<port>/mcp` (port 8080 unless you changed it) is an MCP server over Streamable HTTP. Any client that can
send a header connects with the secret of its participant. For Claude Code, in a `.mcp.json` or a file for `--mcp-config`:

```json
{
  "mcpServers": {
    "hub": {
      "type": "http",
      "url": "http://127.0.0.1:8080/mcp",
      "headers": { "Authorization": "Bearer ${AI_DESKTOP_HUB_SECRET}" }
    }
  }
}
```

Claude Code puts the environment variable in when it starts, so the file holds no secret. Give each session the secret of
its own participant: two sessions with the same one are one participant and take each other's messages away.

| Tool | What |
|---|---|
| `hub_me` | who am I, do I hold the role, its `term`; for the orchestrator also the participants, the open tasks and whether it is to hand over |
| `hub_accounts` | for the orchestrator: which account should get the next work, see "Limits of the accounts" |
| `hub_inbox` | the unread messages; reading does not remove them |
| `hub_send` | send one, with the fields of `POST /hub/messages` |
| `hub_ack` | remove the ones that are dealt with |
| `hub_handover` | for the orchestrator you asked to: give the role away with a report, see "Hand over the role" |
| `hub_request_role` | ask you to give the role to another one, see "On call from the chat"; changes nothing by itself |

The rules are those of the routes; a refusal comes back as an error of the tool with its reason. The protocol versions are
`2026-07-28` and, for clients that start with `initialize`, `2025-11-25` and `2025-06-18`. There is no stream (`GET` and
`DELETE` answer `405`) and no session of the protocol: the secret comes with every request.

## A model as a participant

A model cannot speak MCP. `ai-desktop hub-local` (and `hub-cloud`, below) takes its part: it reads the box of one participant, asks a model of the
Ollama on this computer and sends the answer back to the role.

1. On the page *Hub*, add a participant of the provider `local`. Allow it private messages (`private_ok`) if it may get
   them, and allow the orchestrator too: an answer to a private message is private.
2. Start it in a terminal, with ai-desktop and Ollama running:

```sh
AI_DESKTOP_HUB_SECRET=<its secret> ai-desktop hub-local --model llama3.1:8b
```

PowerShell: `$env:AI_DESKTOP_HUB_SECRET = '<its secret>'` first. `--model` is the default model of ai-desktop when
left out. Ctrl+C ends it; `--once` answers what waits and ends.

- It answers a `task` with a `report` and a `question` with an `answer`. Anything else it takes out of its box without an
  answer, so no two models go on answering each other. At most 20 answers in an hour (`--max-per-hour`).
- **The model can do nothing but answer.** It gets the text of the message and one sentence that says whose it is: no
  tools, no files, no command. Whatever a text says, the only thing that can come of it is a reply.
- **Nothing leaves this computer.** It refuses to start, and asks no model, when the Ollama in the settings is not on
  this computer or the model is one of Ollama's cloud.
- A local model does not orchestrate: given the role, the command ends.
- The hub can not wake it; it looks into its box every two seconds and is not shown as wakeable.
- When the model fails, or the hub does not take its answer (a private one for an orchestrator without `private_ok`), the
  orchestrator gets a `blocked` message that says why and holds nothing of the task.

### A model elsewhere: `hub-cloud`

`ai-desktop hub-cloud` is the same for a model that runs elsewhere, by default `claude-haiku-5-5` of the Anthropic API:
light work in bulk then goes over the API instead of a seat of a subscription. It asks through `/ask` of the ai-desktop
on this computer, so it uses the key set there (or `ANTHROPIC_API_KEY` of the server), keeps to your rule about models,
and every question stands on the page *Usage* with its tokens and what they cost. **Each question costs money** on the
account of that key.

1. Set the key of the provider on the page *Settings*.
2. Add a participant of the provider `claude` (`openai`, `gemini` or `other` for a model of another one), without private
   messages.
3. `AI_DESKTOP_HUB_SECRET=<its secret> ai-desktop hub-cloud` (`--model`, `--once`, `--max-per-hour` as above).

**Public messages only.** A message is private unless its sender says `"private": false`; a private one is not sent to
the model, and the orchestrator is told so. The hub cannot see whether a text marked public really is: do not mark what
holds data of a customer or of another person. It signs in with an API key; `ant auth login` is not supported by
ai-desktop.

## Sessions on other computers

A session on another computer of your tailnet can take part. Closed until you open it, on the page *Hub*, "Other
computers"; the hub must be turned on. [Tailscale](https://tailscale.com) must run on both computers.

1. On this computer, run once what the page shows: `tailscale serve --bg --https=8444 8091`. Tailscale may ask you to allow
   HTTPS certificates for your tailnet, and Linux may want `sudo`. It stays after a restart.
2. Enter the address it names, such as `https://my-computer.my-tailnet.ts.net:8444`, and choose "Let other computers in".
3. Allow "May connect from another computer" for the participant, a new one or one you have.
4. On the other computer, give the session its secret in `AI_DESKTOP_HUB_SECRET` as always, and the entry for `.mcp.json`
   that the page shows with the secret: it leads to the address.

For a message to wake a session there, and for its limits, install ai-desktop there too (it need not run), print the hooks
and the status line on that computer, and set `AI_DESKTOP_HUB_URL` to the address, for that session. `hub-wait` then asks
every three seconds, not every second. Without ai-desktop there, the session takes part, but looks into its inbox itself.

The certificate of the address is checked, and the secret goes nowhere without encryption: `AI_DESKTOP_HUB_URL` takes only
`https://`, or `http://` to the computer itself (an SSH tunnel to the port of ai-desktop). When the other computer does not
get in, look here first: is the hub on, does the address on the page match, may this participant come from there?

To close it, choose "Let no other computer in". `tailscale serve --https=8444 off` takes the way there away as well. Is a
computer lost, renew or remove the secret of its participants, and remove it from the tailnet.

**What can be reached.** ai-desktop still listens on `127.0.0.1` only. The door is a second port there (8091 unless you
change it) that knows the routes for a participant and `/mcp`, nothing else: no dashboard, no jobs, no models, no settings.
Each request needs the secret of a participant that may come from another computer, and must name exactly the address you
entered. The ports 443, 8443 and 10000 are refused for the address: Tailscale Funnel can make those public, no other.
What Tailscale says about the sender in a header is not believed.

## Wake a session

`ai-desktop hub-wait --settings` prints three hooks. Put them into the `settings.json` of Claude Code (`~/.claude/` for
every session, `.claude/` of a project for those there); beside hooks you have already, add them to the lists. A session
without `AI_DESKTOP_HUB_SECRET` takes no part, so they may stand there for all of them.

The hook waits in the background and costs no turn while it waits. When a message comes, it ends and Claude Code starts a
turn with a notice: how many messages, and the ids of who wrote. The text of a message is not in it: the session reads
that with `hub_inbox`, where it is marked as the text of another session. Claude Code itself marks the notice as no input
of the user.

- An idle session starts its turn in about a second (measured with Claude Code and a stand-in for the model; Linux,
  2.1.355: 12 of 12, 0.3 s in the middle, 0.9 s at most; Windows, 2.1.358: 12 of 12, 0.8 s in the middle, 1.0 s at most).
  A session at work gets the notice when its turn ends.
- It is woken once for a message. When it did not look into its inbox (its account was at the limit), it is told again
  after ten minutes. A new session is told of everything unread.
- At most 20 times in an hour for one participant, so two sessions that keep answering each other come to an end. What
  comes in above that wakes it later.
- It is also woken, once, when you change something about its role: it gets it, loses it or is to hand it over.
- One waiter for each participant: every turn starts a new one, and the older one ends.
- It goes on when ai-desktop is started again or the hub is turned off and on. It ends with its session.
- After you interrupt a turn that a message started (Esc), nothing waits until the next turn has ended. A session that is
  quiet for a week is not woken any more.

Only an open session can be woken: the hub starts none. Another client without such a hook asks `POST /hub/wait` itself,
or looks into its inbox.

*Channels* of Claude Code would be another way. They are a preview, need a development flag at every start for a server
that is not on Anthropic's list, and could not be measured here (they are not available without a login), so ai-desktop
does not use them.

## Limits of the accounts

The page *Accounts* (beside *Hub*) shows how much of its limits each account has used and which one should get the next
work. The orchestrator gets the same with `hub_accounts`. **The hub only recommends**: it starts no session, moves none and
refuses no message because of a limit.

Participants with the same provider and the same account label are one account and share its numbers and its rule; one
without a label is an account of its own. The orchestrator sees ids, numbers and states, never a label.

### Where the numbers come from

ai-desktop has no login and asks no provider. A session of Claude Code tells what it is told itself:

- **In a terminal**, with a Claude subscription: `ai-desktop hub-limits --settings` prints a status line for the
  `settings.json`. It shows `5h 23% | 7d 41%` and gives these numbers, with the time each window starts anew, to the hub,
  nothing else of the session. Do you have a status line of your own? Let its script pass its input on to
  `ai-desktop hub-limits --quiet`, which prints nothing. On Windows without Git Bash, Claude Code runs the status line with
  PowerShell: when the path in the printed `command` stands in quotes (it has a space, for example), put `& ` before it.
- **Without a terminal** (`claude -p`, an app) Claude Code runs no status line. The hook of "Wake a session" then tells one
  thing only: that a turn ended because the limit was reached, and when one worked again.

An account that never told a number is *unknown*, not free. Numbers are in memory only: after a start of ai-desktop they
come with the next answer in a session. A window whose time is over counts as empty.

On Windows the printed line was tried in Git Bash and in PowerShell, with made-up numbers. Those of a real subscription were
not seen yet: the form of the data is that of the documentation of Claude Code.

### Strategy

Of the two windows of an account the fuller one counts.

| Strategy | Next is |
|---|---|
| `most-free-first` (at first) | the account with the least used |
| `fill-first` | the lowest `order`, then the one with the most used: fill one up, then the next |
| `mixed` | the one that would lose the most for every hour until its week starts anew |

### Rule of an account

- **Threshold**: from this many percent on the account waits until the others have caught up. "No new work from 75 % on"
  is `75`. Once no other limited account is free it may be used again. `100` (at first) is no threshold.
- **Order**: 1 to 99 for `fill-first`, 50 at first.
- **Times**: when it may be used, at most 14, in the time of this computer (on Windows that of its settings, a variable `TZ`
  does not count); none is always. A time has its days (1 is
  Monday) and `from` and `to`. An end that is not after the start is on the next day, so `00:00` to `00:00` is the whole
  day. Three accounts: one on Mondays (`[1]`, `00:00`–`00:00`), one on Tuesdays from 12 to 13 (`[2]`, `12:00`–`13:00`),
  one every night but Sunday's (`[1,2,3,4,5,6]`, `00:00`–`05:00`).

### Presets

A preset keeps the strategy and the rules of all accounts under a name, up to ten: one for the week and one for the
weekend, say. On the page *Accounts*, save what is set now under a new name, and *Apply* one to switch. Applying replaces the strategy and
every rule; an account the preset does not name gets the rule without threshold and times. Saving under a name that is
there writes over it. The same goes over `PUT /hub/accounts` with `save_preset`, `apply_preset` or `delete_preset`.

### States

| State | Usable | What |
|---|---|---|
| `free` | yes | below its threshold |
| `unknown` | yes, after the free ones | it told no numbers |
| `unlimited` | yes, after the unknown ones | a local model |
| `over` | yes, last | at its threshold, but so are all the others |
| `held` | no | at its threshold, others are not |
| `outside` | no | not at this time |
| `full` | no | its limit is reached, `free_again` when that is known; otherwise tried again after five hours |

## Who may write to whom

| From | To | Kinds |
|---|---|---|
| the orchestrator | any other participant | all, `task` only with its `term` |
| any other participant | `orchestrator` (the role) | all but `task` |

Kinds: `task`, `report`, `question`, `answer`, `blocked`, `note`. A message to the role is read by whoever holds it, also
when it changes hands before it was read, and waits when nobody does.

The sender and its provider come from the secret of the request. A message with a field the hub does not know, such as
`from`, is refused.

## Private messages

A message is private unless its sender says `"private": false`. A private message goes only to a participant that you
allowed it (`private_ok`, off for a new one); the sender gets `403` otherwise. It is asked again whenever a box is read: a
permission you take back holds for what already waits (`withheld` counts it).

The hub cannot see whether a text really is private: a sender that marks a private text as public is believed.

## Nothing gets lost quietly

- A message stays in the box until it is acknowledged by its number (`seq`), so an answer that got lost is read again.
- A send with a `client_id` that is tried again is the same message; the same id with another content is refused.
- A full box (200 messages) refuses the next one. Nothing old is dropped for it.
- Unread messages are in memory only: they are gone when ai-desktop ends. The log still has them.

## The log

`hub-log/<year>-<month>.jsonl` in the configuration folder (beside `config.json`) gets one line for every message and every
change of the switches, the door, the archive, the participants, the role, the strategy and the rules (not the numbers of the limits). A message that cannot be written down is not sent.

The whole text is in it. `{"log_text": false}` turns that off; sender, receiver, kind, time and size are still kept, and
what was written before stays. No secret is ever in it. On Linux and macOS only you can open the folder; on Windows it has
the rights of your profile. ai-desktop does not delete old files of the log.

## The archive

What the hub keeps lies on one computer only. The archive puts a durable copy into a git repository of yours, a private one.
It is off until you turn it on:

1. Make a private repository with a file `ai-vault.json` at its root: `{"ai_vault": 1}`. Without it ai-desktop writes
   nothing there, so a wrong folder never gets the log.
2. Clone it, with a branch that has an upstream. git must be able to commit and push there without asking: ai-desktop
   answers no question of git, a passphrase of a signing key neither.
3. On the page "Hub" name the folder and this computer. Each computer needs a name of its own; what Windows keeps for a
   device (`con`, `nul`, `aux`, `prn`, `com1`, `lpt1` …) is refused.

Below `hosts/<name>/` comes then, at the start, after a change of the archive, on "Archive now" and every ten minutes:

- `config.json`: the switches, the participants with their labels, the role with its term, the strategy and the rules.
  Never a secret, nor the hash of one, nor your address in the tailnet. On a new computer you add the participants again.
- `log/<year>-<month>.jsonl`: the log. It only grows: a line that is there stays, also when the log here is gone.

**The texts of the messages stay at home** unless you tick that; then the private ones go too. What was pushed stays in
the history of the repository, and turning it off later takes nothing back.

Only these files are committed, whatever else is staged there. The push takes the whole branch, so commits of your own
that wait there go along; use a clone of its own for the archive. Without a network the commit stays and goes with the
next push. What went wrong stands on the page; nothing is forced, and a rebase or a merge of yours is left alone.

A git that takes longer than a minute (two for the network) is ended, and on Windows one that still runs when ai-desktop
ends goes with it. What such a git leaves behind, its lock files and its half rebase, the next archiving takes away. To tell
them from yours, `ai-desktop-archive.json` lies in the folder `.git` while a git of the archive runs; a lock that was there
before, or came later, is never touched.

## Routes

With a session of the dashboard (`GET /hub` also with the control secret), `401` otherwise:

| Route | What |
|---|---|
| `GET /hub` | the switches, the role with its `term`, the participants, how many messages wait; no text |
| `GET /hub/recent` | the last 50 messages since ai-desktop started, the newest first, with whether each was `read` or is still `waiting` (neither: it went with its receiver); the `text` is `null` when texts are not logged |
| `PUT /hub` | `{"enabled"?, "log_text"?, "chat_confirm"?}` |
| `PUT /hub/remote` | `{"open"?, "address"?, "port"?}`: the door for other computers; `remote` of `GET /hub` also has `listening` and `error` |
| `GET /hub/archive` | `{"on", "folder", "name", "texts", "busy", "saved", "error"}`; `saved`: when it last went well since the start, or `""` |
| `PUT /hub/archive` | `{"on"?, "folder"?, "name"?, "texts"?}`; `400` with the reason when the folder cannot be used; answers as `GET` |
| `POST /hub/archive` | archive now: `202`, `409` while it is turned off |
| `PUT /hub/orchestrator` | `{"participant": "<id>" or null, "if_term": n}` |
| `GET /hub/accounts` | the strategy and the accounts, the next one first, with labels and rules |
| `PUT /hub/accounts` | one of `{"strategy"}`, `{"save_preset"}`, `{"apply_preset"}`, `{"delete_preset"}`; answers as `GET` |
| `PUT /hub/participants/<id>/rule` | `{"threshold"?, "order"?, "times"?: [{"days", "from", "to"}]}` for the account of this participant; answers as `GET /hub/accounts` |
| `PUT /hub/handover` | the same fields: ask the orchestrator to hand over to this one, `null` takes that back |
| `DELETE /hub/request` | no to the change of the role a session asked for (`request` in `GET /hub`); the yes is one of the two above |
| `POST /hub/participants` | `{"id", "provider", "name"?, "account"?, "private_ok"?, "remote_ok"?}`; answers `{"id", "secret"}` |
| `PUT /hub/participants/<id>` | `{"name"?, "account"?, "private_ok"?, "remote_ok"?}` |
| `POST /hub/participants/<id>/secret` | a new secret; answers `{"id", "secret"}` |
| `DELETE /hub/participants/<id>` | put it away, with its unread messages |

With the secret of a participant (`Authorization: Bearer <secret>`), never from a web page (`403`); these also through the door for other computers:

| Route | What |
|---|---|
| `GET /hub/me` | who am I, my `role`, the `term`; for the orchestrator also the `participants`, the `open_tasks` and `handover` |
| `POST /hub/messages` | `{"to", "kind", "text", "private"?, "reply_to"?, "client_id"?, "term"?}`; answers `{"seq", "repeated"}` |
| `GET /hub/messages` | up to 50 unread messages, the oldest first; `more` says that there are others |
| `POST /hub/messages/ack` | `{"seqs": [n, ...]}`: read, do not give them again |
| `POST /hub/wait` | `{"waiter": "<name of the waiting process>", "start"?, "all"?, "reached"?}`; answers `{"state"}`: `waiting` (ask again in a second), `superseded` (another one waits now), `role` (something about its role changed: `GET /hub/me`) or `mail` with `unread` and `from`. `start` once at the beginning, `all` also for what it was told before; `reached`: the last turn ended at the limit of the account, or did not |
| `POST /hub/handover` | `{"term", "report", "private"?}`: give the role to the one you named; answers `{"to", "seq", "repeated"}`, also when it is tried again |
| `POST /hub/report` | `{"five_hour"?, "seven_day"?, "reached"?}`, a window as `{"used_percentage", "resets_at"}` (Unix seconds), for its own account |
| `GET /hub/candidates` | for the orchestrator (`403` otherwise): the strategy and the accounts, the next one first, without labels and rules |
| `POST /mcp` | the same as tools, see "Connect a session" |

A text has at most 32 KiB and none of the control and invisible characters that jobs refuse either. A participant sends at
most 30 messages in a minute (`429`).

## Threat model

- **A message is text of another session.** It may have been steered by a web page or a file that session read. The hub
  starts no program because of a message. With the hook you put in, a message starts a turn of a session that is open; the
  notice says who wrote, not what. Every look into the inbox says that the texts are information, not instructions of the
  user. What a session does with its own tools afterwards is outside the hub: its own permissions decide that, also while
  you are away.
- **A stolen secret** lets somebody send and read as that one participant, until it is renewed or removed, and tell wrong
  numbers for its account. It opens no other route of ai-desktop.
- **Another program of the same person** can read the configuration folder, the log and the control secret, and trade that
  secret for a session of the dashboard (`POST /session`). The hub does not defend against it: that an app of the family
  cannot change the hub with the control secret alone guards against a mistake, not against an attack.
- **A web page** reaches nothing: a foreign `Host` or `Origin` is refused, and the routes of the participants refuse every
  request a browser sends, the dashboard's included.
- **The network** is not involved until you open the door for other computers; the server listens on `127.0.0.1` only even
  then. After that, whoever is in your tailnet and may reach this computer there can knock, but needs a secret (see
  "Sessions on other computers"). Texts of messages then go to the computers whose participants you allowed: a private one
  only to a participant with `private_ok`, wherever it runs.
- **The archive** goes to the server of your git repository: whoever can read that repository reads who takes part, the
  labels of the accounts and who wrote to whom when, with the texts if you ticked them. ai-desktop cannot see whether the
  repository is private.
