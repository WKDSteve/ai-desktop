# The hub

Sessions of different accounts and providers (two Claude accounts, another provider, a local model) work on one thing
together by passing messages through ai-desktop. One of them is the *orchestrator*: it hands out work and gets the
reports. The hub carries the messages, keeps the list of the participants and knows who holds the role. It is not the
`hub.json` of the app family.

You set it up on the page *Hub* of the dashboard, a session connects over MCP, and a hook of Claude Code wakes it when
a message comes. Everything stays on this computer.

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
| `hub_me` | who am I, do I hold the role, its `term`; for the orchestrator also the participants |
| `hub_inbox` | the unread messages; reading does not remove them |
| `hub_send` | send one, with the fields of `POST /hub/messages` |
| `hub_ack` | remove the ones that are dealt with |

The rules are those of the routes; a refusal comes back as an error of the tool with its reason. The protocol versions are
`2026-07-28` and, for clients that start with `initialize`, `2025-11-25` and `2025-06-18`. There is no stream (`GET` and
`DELETE` answer `405`) and no session of the protocol: the secret comes with every request.

## Wake a session

`ai-desktop hub-wait --settings` prints three hooks. Put them into the `settings.json` of Claude Code (`~/.claude/` for
every session, `.claude/` of a project for those there); beside hooks you have already, add them to the lists. A session
without `AI_DESKTOP_HUB_SECRET` takes no part, so they may stand there for all of them.

The hook waits in the background and costs no turn while it waits. When a message comes, it ends and Claude Code starts a
turn with a notice: how many messages, and the ids of who wrote. The text of a message is not in it: the session reads
that with `hub_inbox`, where it is marked as the text of another session. Claude Code itself marks the notice as no input
of the user.

- An idle session starts its turn in about a second (measured on Linux with Claude Code 2.1.355 and a stand-in for the
  model: 12 of 12, 0.3 s in the middle, 0.9 s at most). A session at work gets the notice when its turn ends.
- It is woken once for a message. When it did not look into its inbox (its account was at the limit), it is told again
  after ten minutes. A new session is told of everything unread.
- At most 20 times in an hour for one participant, so two sessions that keep answering each other come to an end. What
  comes in above that wakes it later.
- One waiter for each participant: every turn starts a new one, and the older one ends.
- It goes on when ai-desktop is started again or the hub is turned off and on. It ends with its session.
- After you interrupt a turn that a message started (Esc), nothing waits until the next turn has ended. A session that is
  quiet for a week is not woken any more.

Only an open session can be woken: the hub starts none. Another client without such a hook asks `POST /hub/wait` itself,
or looks into its inbox.

*Channels* of Claude Code would be another way. They are a preview, need a development flag at every start for a server
that is not on Anthropic's list, and could not be measured here (they are not available without a login), so ai-desktop
does not use them.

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
change of the switches, the participants and the role. A message that cannot be written down is not sent.

The whole text is in it. `{"log_text": false}` turns that off; sender, receiver, kind, time and size are still kept, and
what was written before stays. No secret is ever in it. On Linux and macOS only you can open the folder; on Windows it has
the rights of your profile. ai-desktop does not delete old files of the log.

## Routes

With a session of the dashboard (`GET /hub` also with the control secret), `401` otherwise:

| Route | What |
|---|---|
| `GET /hub` | the switches, the role with its `term`, the participants, how many messages wait; no text |
| `GET /hub/recent` | the last 50 messages since ai-desktop started, the newest first, with whether each was `read` or is still `waiting` (neither: it went with its receiver); the `text` is `null` when texts are not logged |
| `PUT /hub` | `{"enabled"?, "log_text"?}` |
| `PUT /hub/orchestrator` | `{"participant": "<id>" or null, "if_term": n}` |
| `POST /hub/participants` | `{"id", "provider", "name"?, "account"?, "private_ok"?}`; answers `{"id", "secret"}` |
| `PUT /hub/participants/<id>` | `{"name"?, "account"?, "private_ok"?}` |
| `POST /hub/participants/<id>/secret` | a new secret; answers `{"id", "secret"}` |
| `DELETE /hub/participants/<id>` | put it away, with its unread messages |

With the secret of a participant (`Authorization: Bearer <secret>`), never from a web page (`403`):

| Route | What |
|---|---|
| `GET /hub/me` | who am I, my `role`, the `term`; for the orchestrator also the participants |
| `POST /hub/messages` | `{"to", "kind", "text", "private"?, "reply_to"?, "client_id"?, "term"?}`; answers `{"seq", "repeated"}` |
| `GET /hub/messages` | up to 50 unread messages, the oldest first; `more` says that there are others |
| `POST /hub/messages/ack` | `{"seqs": [n, ...]}`: read, do not give them again |
| `POST /hub/wait` | `{"waiter": "<name of the waiting process>", "start"?, "all"?}`; answers `{"state"}`: `waiting` (ask again in a second), `superseded` (another one waits now) or `mail` with `unread` and `from`. `start` once at the beginning, `all` also for what it was told before |
| `POST /mcp` | the same as tools, see "Connect a session" |

A text has at most 32 KiB and none of the control and invisible characters that jobs refuse either. A participant sends at
most 30 messages in a minute (`429`).

## Threat model

- **A message is text of another session.** It may have been steered by a web page or a file that session read. The hub
  starts no program because of a message. With the hook you put in, a message starts a turn of a session that is open; the
  notice says who wrote, not what. Every look into the inbox says that the texts are information, not instructions of the
  user. What a session does with its own tools afterwards is outside the hub: its own permissions decide that, also while
  you are away.
- **A stolen secret** lets somebody send and read as that one participant, until it is renewed or removed. It opens no
  other route of ai-desktop.
- **Another program of the same person** can read the configuration folder, the log and the control secret, and trade that
  secret for a session of the dashboard (`POST /session`). The hub does not defend against it: that an app of the family
  cannot change the hub with the control secret alone guards against a mistake, not against an attack.
- **A web page** reaches nothing: a foreign `Host` or `Origin` is refused, and the routes of the participants refuse every
  request a browser sends, the dashboard's included.
- **The network** is not involved: the server listens on `127.0.0.1` only.
