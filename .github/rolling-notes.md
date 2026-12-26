**This is not a release.** It is the newest state of `main`, rebuilt after every green CI run and replaced each time. Nothing here is signed or tested by hand; use a release for anything that matters. Before it is offered, the installer is installed silently on a throw-away GitHub-hosted VM (through the install script of the same kit), started, asked `GET /health`, installed again over the running server and uninstalled; after it is offered, the published files are downloaded and installed on a second such VM.

**Windows:** download, check, install; nothing runs a script from the internet. For the current user, no administrator rights:

1. Download `ai-desktop-setup-x64.exe` and `SHA256SUMS` from this page in the browser. The browser marks both as coming from the internet, so Windows checks them as any download.
2. Check the file in a PowerShell session in the download folder (a wrong or missing checksum says WRONG):

   ```powershell
   $f = 'ai-desktop-setup-x64.exe'; if ((Get-Content .\SHA256SUMS) -match "^$((Get-FileHash .\$f).Hash)\s+\*?$f$") { 'checksum ok' } else { 'checksum WRONG: delete the file' }
   ```

3. Start the setup with a double click and answer its wizard. An unsigned setup is stopped by SmartScreen first: "More info", then "Run anyway".

With the GitHub CLI, check the attestation too: `gh attestation verify .\ai-desktop-setup-x64.exe -R WKDSteve/ai-desktop`.

To update, stop ai-desktop if it is running and install the newer build the same way. The command `ai-desktop` is there in new terminals after the install. The version inside the setup is `0.0.<number of the run>`, which is what *Settings -> Apps* shows, also when this build is newer than a release.

There is no Linux or macOS file: build there with `scripts/setup.sh`. Start ai-desktop from the Start menu (or with `ai-desktop start`); it listens on `127.0.0.1:8080`. Cloud backends need their API keys in the environment (`OPENAI_API_KEY`, `ANTHROPIC_API_KEY`, `GEMINI_API_KEY`); the installer never stores secrets.
