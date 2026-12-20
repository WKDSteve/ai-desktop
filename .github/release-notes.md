## Download

**`ai-desktop-setup-<version>-x64.exe`** - Windows installer (x64). It installs for the current user, no
administrator rights needed. It also puts the `ai-desktop` command into new terminals.
Start ai-desktop from the Start menu (or with `ai-desktop start`); it listens on `127.0.0.1:8080`.

**Install it from the browser.** Download, check, start; nothing runs a script from the internet:

1. Download `ai-desktop-setup-<version>-x64.exe` (the version is the tag without its `v`) and `SHA256SUMS` from this
   page. The browser marks both as coming from the internet, so Windows checks them as any download.
2. Check the setup in a PowerShell session in the download folder (`$f` is the file you downloaded, with the version
   in place of `<version>`; a wrong or missing checksum says WRONG):

   ```powershell
   $f = 'ai-desktop-setup-<version>-x64.exe'; if ((Get-Content .\SHA256SUMS) -match "^$((Get-FileHash .\$f).Hash)\s+\*?$f$") { 'checksum ok' } else { 'checksum WRONG: delete the file' }
   ```

3. Start the setup with a double click and answer its wizard (a shortcut on the desktop is one of its choices).

With the GitHub CLI, check the attestation of the file too: `gh attestation verify <file> -R WKDSteve/ai-desktop`.
The command `ai-desktop` is there in new terminals after that, and so is a shortcut in the Start menu. To update (or
repair this release), run the setup of a newer (or this) release the same way. Stop ai-desktop first if it is
running; the setup tries to close it, but a clean stop is safer.

The installer is not code-signed, so Windows SmartScreen shows "Windows protected your PC" for the download: choose
*More info*, then *Run anyway*. The checksum proves the file is whole and the one of this release, not who made the
release.

Cloud backends need their API keys in the environment (`OPENAI_API_KEY`, `ANTHROPIC_API_KEY`,
`GEMINI_API_KEY`); the installer never stores secrets. See the README for the rest. Linux and macOS: build with
`scripts/setup.sh`.
