# The rule about models

One line of plain text in the options of the dashboard ("Models", also behind its field in the status bar) says which AI models may start: "prefer Opus, no Fable", "nur lokal".
It holds for ai-desktop and for the other programs of the family on this computer that read the same file. Without a text
every model is allowed.

Sessions of the Claude app read the rule when they are told to. It does not block them: that app knows nothing of it.

## What can be written

German and English, in any order, separated by commas, line ends, "but"/"aber" or "and"/"und".

| Meaning | For example |
|---|---|
| off | `no Fable`, `kein Fable und kein Haiku`, `everything except Fable` |
| only | `only Sonnet`, `nur Opus und Sonnet`, `nur lokal` |
| preferred | `prefer Opus`, `bevorzugt Sonnet, Opus` (in this order) |

The names are Fable, Opus, Sonnet and Haiku (all four: Claude), GPT, Gemini, `local` for what runs through Ollama or on
this computer, and `cloud` for everything else, the models Ollama passes on to its own cloud included. `only cloud` turns
the local ones off. Under a rule that keeps an unknown model of the cloud from starting (`only ...`, `no cloud`), Ollama
is asked at the start of a run whether it passes the model on; while it does not say so, the model starts only after a
question, and in a fallback chain the next one is asked. A version is not looked at: `no Opus 4` turns every Opus off. No model reads the text; a fixed
list of words does.

While you type, the line below the field says how the text would be read. A part with a word that is not known ("no Fable
until Monday") is never half applied: it is shown as not understood, and the models it wants off start only after a
question. After an `only` that is not understood that holds for every model in the cloud.

## What it does

The rule is looked at when a run starts; a run under way is not stopped.

- **A model you name** and the rule speaks against is not started and never replaced by another one. The dashboard asks
  whether you want it for this one run. A program gets the reason and starts nothing.
- **A model nobody named**: Claude Code gets the first model that is allowed, by name (preferred ones first, then Opus,
  Sonnet, Haiku, Fable), as soon as the rule speaks about Claude. A cloud model from the settings gives way to an allowed
  one of the same provider. A custom model is judged as the model it stands for, and no other takes its place.
- **A fallback chain** loses the models that are off. Where that takes a local model away, one in the cloud behind it
  answers only after a question. In the chain of the settings the preferred ones come first among the models in the
  cloud.
- **A scheduled run** has nobody to ask: it does not start and says why. That does not count as a failure.
- When nothing is left, nothing starts.

`only` and `prefer` are about models in the cloud. A local one keeps running under `only Opus`, and `prefer Opus` moves no
request from this computer to a provider; `no local` turns local models off. The rule never opens anything either: a
private area and a scheduled run that would leave this computer still ask their own question. Jobs that draw a picture are covered too: an excluded model draws nothing until you say yes, and no other
model takes its place.

## The file

`<home>/.local/share/ai-family/model-rule.json`, or the path in `AI_MODEL_RULE_FILE`:

```json
{ "schema": 1, "text": "prefer Opus, no Fable", "set_at": "2026-12-25T12:40:00Z", "set_by": "ai-desktop" }
```

It holds for this computer only and is read at every start. No file is no rule. A file that is there and cannot be read is
not "no rule": no cloud model starts without a question until it is written anew. If another program changed the file since
the page was loaded, the page shows the new rule and does not write over it.

## The routes

All of them want the session of the dashboard or the control secret.

| Route | |
|---|---|
| `GET /model-rule` | `state` (`none`, `ok`, `unreadable`), `text`, `etag`, `set_at`, `set_by`, `error`, and `rule`: `active`, `unreadable`, `off`, `only` (`null` without), `prefer`, `ask`, `unread`, `conflicts`, `versions` |
| `PUT /model-rule` | `{ "text", "etag" }`, with a session of the dashboard only. An empty text takes the rule away. `409` when the file is not the one of `etag` any more |
| `POST /model-rule/preview` | `{ "text" }`: the `rule` it would be; nothing is kept |

A run the rule refuses is answered with `409` (an event of the stream in `/ask/stream`) and
`"rule": { "why", "family", "text", "model" }`; `why` is `off`, `only`, `unread` or `unreadable`, `model` the one a yes starts (of a chain all that may answer, in their order). `"confirm_rule": true` in the body
of `/ask`, `/ask/stream` and `POST /jobs/<id>/run` starts it for this once. It is for a person who saw the refusal.
