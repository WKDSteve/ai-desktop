# ai-desktop

Local agent-framework server in C++17 (`cpp-httplib`, CMake) with a live dashboard (SSE) in Svelte. The README
(`README.md`, German: `README.de.md`) is the reference for setup, API and settings; `docs/JOBS.md` and
`docs/PROCESSES.md` describe jobs and every process the server starts.

## Layout
- `src/` the server; `src/main.cpp` sets the dashboard's Content-Security-Policy (scripts and styles of this
  origin only, no inline script/handler/style, one Trusted Types policy, Svelte's own). Dashboard code must stay within it.
- `ui/` the UI: Svelte 5, TypeScript, Vite, with the frame and the shared parts of appkit-ui (a part it has is never
  rebuilt here). State lives in `ui/src/lib/*.svelte.ts`, views in `ui/src/views/`, texts in `ui/src/lib/strings.ts`,
  colour tokens in `ui/src/palette.css` (generated). No `{@html}`, no `style=` attribute (the policy above).
- `dashboard/` what `ui/` builds, checked in: never edited by hand. After a change in `ui/` run `pnpm check`, `pnpm test`
  and `pnpm build` there (pnpm 10) and commit both; CI job `ui` refuses a difference. An `$effect` that loads something
  does it inside `untrack`, or it loads for ever (`e2e/visibility.spec.mjs`).
- `tests/` unit tests (ctest) and API tests (`node --test tests/*.test.mjs`, they start the real binary);
  `e2e/` Playwright + axe checks of the dashboard (its own `package.json`, test tooling only).
- `tests/sheets/` the test sheets of testing.nvim (`TESTS/sheets` there, one folder on Windows): the hand checks of the
  dashboard, the `browser` ones run in the CI job `dashboard`. `.testing.lua` names what they run against.
- `tools/` hygiene checks, `scripts/` setup/build, `installer/` the Windows installer.

## Checks
What CI runs (`.github/workflows/ci.yml`, `pr.yml`): build via `scripts/setup.ps1` / `scripts/setup.sh`, `ctest`, the
API tests, and the hygiene checks:
`python -m unittest discover -s tools -p "test_*.py"`, `python tools/check-control-chars.py`,
`python tools/check-color-literals.py --root ui/src --tokens ui/src/palette.css`,
`python tools/check-dashboard-size.py` (size budget of `dashboard/`, raised on purpose in the commit that needs more),
`python tools/check-release-kit-pin.py`, `python tools/check-install-runners.py`.
Under Windows the API and browser tests raise themselves to normal priority (`tests/helpers/priority.mjs`), also below
`testing ci commit`, which runs lowered: a BelowNormal process gets no CPU while processes of normal priority fill every
core, and no longer wait helps against that.
`pnpm lint:css` (in `e2e/`, job `dashboard`): every CSS feature of `ui/src` (components too) against the target of `.mwgrc`, Biome's
`useBaseline` (`biome.jsonc` at the root, exact devDependency in `e2e/`). A newer feature stands behind `@supports`; the
code inside it is not checked.
Test sheets, after a build and `pnpm install` in `e2e/`: `testing sheets run --all --root . --engine browser --strict`.
Colours in the dashboard come from `ui/src/palette.css` tokens only.

## Commits
Conventional subjects (`feat(scope): ...`, `test(...)`, `fix(...)`), a body that says what changed and why.

## Web platform
- Browser Support: Baseline Widely available (`.mwgrc`; Vite builds for `baseline-widely-available`, no `browserslist`). Newer features only behind feature detection with a fallback; polyfills where browsers still in use need them (rather one too many), run only after the check: dynamic `import()`, or bundled in a `file://` page.
- Before writing or changing HTML, CSS or client-side JS, use the `modern-web-guidance` skill (`search` → `retrieve` →
  verify). Not for C++, backend, CI or build config.
- For open-ended modernisation: `npx -y modern-web-guidance@latest legacy-scan ui/src --json`, check each finding
  against `keepWhen`/`dropWhen`. `pnpm lint:legacy` (in `e2e/`, job `dashboard`) is the gate on new findings, with the
  exact version of `e2e/package.json`; a finding that stays gets an entry with its reason in `e2e/lint/legacy-kept.json`.
  Raise the version in a commit of its own and go through what its new rules find.
- Known findings: none open. No scrollbar is styled (no `::-webkit-scrollbar`), and
  the prompt is a `<textarea>` with no Enter handler (Enter inserts a newline, there is no submit-on-Enter to make
  IME-safe). A submit on Enter added later must ignore `event.isComposing`.
- Rules: the maintainer's ruleset for the web platform (private, so not named or cited here by id).
- `.claude/settings.json` turns the tool's telemetry off and allows only `npx -y modern-web-guidance@latest *`.
- Git: in a cloud session (`CLAUDE_CODE_REMOTE` is set) never push to `main`, only to your own `claude/…` branch; a local session lands it by rebase and the device key re-signs it (`GIT-09`). "Push to main" (`GIT-01`) applies locally only.
