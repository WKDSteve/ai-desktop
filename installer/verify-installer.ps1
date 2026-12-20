<#
.SYNOPSIS
    Installs a built ai-desktop-setup-*.exe silently, checks the installed copy and
    uninstalls it again.

.DESCRIPTION
    Used by .github/workflows/release.yml and rolling.yml (through the action
    .github/actions/installer-verify, on a throw-away VM: the setup has the
    AppId of a real installation and must not meet one) so that a release is only offered
    after the installer itself has been proven: files in place, user PATH entry
    added (and its other entries untouched), the launcher starts the server,
    GET /health answers with a minimal PATH (so no MinGW on PATH can hide a
    missing DLL), and the uninstaller removes the files and puts the user PATH
    entries back as they were.

    This really installs and edits the user PATH of whoever runs it, so it
    refuses to run outside CI unless -Force is given.

.PARAMETER Setup
    Path to ai-desktop-setup-<version>-x64.exe.

.PARAMETER WorkDir
    Scratch directory the installer installs into. Default: $env:RUNNER_TEMP\verify-install.

.PARAMETER InstallScript
    Path of the install.ps1 of appkit's release-kit. With it the setup is installed the way a user installs a
    release: through that script (-File, -Sha256 of the setup, -Kind inno, -AllowElevated because a runner is
    elevated), which runs it silently. Without it the setup is started directly.

.PARAMETER Force
    Run outside CI.
#>
[CmdletBinding()]
# Write-Host is the right tool for the progress lines of a CI check that a person reads in the job log: since
# PowerShell 5 it writes to the information stream, and nothing downstream consumes the output.
[Diagnostics.CodeAnalysis.SuppressMessageAttribute('PSAvoidUsingWriteHost', '', Justification = 'progress lines of a CI check read in the job log; Write-Host writes to the information stream since PowerShell 5')]
# -InstallScript is read inside Install-Setup; the rule does not look into functions.
[Diagnostics.CodeAnalysis.SuppressMessageAttribute('PSReviewUnusedParameter', 'InstallScript', Justification = 'read inside Install-Setup; the rule does not look into functions')]
param(
    [Parameter(Mandatory)][string]$Setup,
    [string]$WorkDir = (Join-Path $env:RUNNER_TEMP 'verify-install'),
    [string]$InstallScript = '',
    [switch]$Force
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

if (-not $Force -and $env:CI -ne 'true') {
    throw 'Refusing to run outside CI: this installs the setup for real and edits the user PATH. Pass -Force to override.'
}

$Setup = (Resolve-Path -LiteralPath $Setup).Path
$InstallDir = Join-Path $WorkDir 'ai-desktop'
$SetupLog = Join-Path $WorkDir 'setup.log'
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
$Port = 8080

function Write-Ok([string]$Text) { Write-Host "  [ OK ] $Text" -ForegroundColor Green }

function Assert-That([bool]$Condition, [string]$Message) {
    if (-not $Condition) { throw "verification failed: $Message" }
}

# Raw (unexpanded) user PATH, '' if there is none -- the same view the installer has.
function Get-RawUserPath {
    $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey('Environment')
    if (-not $key) { return '' }
    try {
        return [string]$key.GetValue('Path', '', [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
    } finally {
        $key.Close()
    }
}

# The registry type of the user PATH ('' when there is none): the setup keeps it (APP-13).
function Get-UserPathKind {
    $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey('Environment')
    if (-not $key) { return '' }
    try {
        if ($key.GetValueNames() -notcontains 'Path') { return '' }
        return [string]$key.GetValueKind('Path')
    } finally {
        $key.Close()
    }
}

# Writes the user PATH with a given type. Only on the throw-away CI VM (see the guard above).
function Set-RawUserPath {
    [CmdletBinding(SupportsShouldProcess)]
    param([string]$Value, [Microsoft.Win32.RegistryValueKind]$Kind)
    if (-not $PSCmdlet.ShouldProcess('HKCU\Environment\Path', "Set the user PATH as $Kind")) { return }
    $key = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey('Environment')
    try { $key.SetValue('Path', $Value, $Kind) } finally { $key.Close() }
}

function Get-NormalizedUserPath {
    $entries = @((Get-RawUserPath) -split ';' | Where-Object { $_ })
    return $entries -join ';'
}

function Wait-ForHealth {
    # Generous: a cold start on a busy runner took 17 s once, and a limit of 20 s failed a rolling run that way.
    $deadline = [DateTime]::UtcNow.AddSeconds(60)
    while ([DateTime]::UtcNow -lt $deadline) {
        Start-Sleep -Milliseconds 250
        try {
            $health = Invoke-RestMethod -Uri "http://127.0.0.1:$Port/health" -TimeoutSec 2
            if ($health.status -eq 'ready') { return $health }
        } catch {
            # Expected while the server is still starting: the loop polls until the deadline.
            Write-Verbose "/health not ready yet: $($_.Exception.Message)"
        }
    }
    return $null
}

function Stop-InstalledServer {
    [CmdletBinding(SupportsShouldProcess)]
    param()
    # ShouldProcess answers $true unless -WhatIf is in effect or a confirmation is due ($ConfirmPreference at
    # or below the impact); the callers pass -Confirm:$false, so the plain run is unchanged whatever the profile sets.
    if (-not $PSCmdlet.ShouldProcess($InstallDir, 'Stop the installed server and its launcher')) { return }
    # ai-desktop.exe (the launcher's server) and ai-desktop-tray.exe (the server that `start` and the Start menu link
    # start, without a console).
    $exes = @((Join-Path $InstallDir 'app\ai-desktop.exe'), (Join-Path $InstallDir 'app\ai-desktop-tray.exe'))
    Get-Process ai-desktop, ai-desktop-tray -ErrorAction SilentlyContinue |
        Where-Object { $p = $_.Path; $exes | Where-Object { $_ -ieq $p } } |
        Stop-Process -Force
    # The launcher (cmd.exe running ai-desktop.cmd) is a process of its own with the app directory as its working
    # directory. When its server is closed by a break, as the setup does to update a running one, cmd asks
    # "Terminate batch job (Y/N)?" in its hidden window and stays: it would keep the uninstaller from
    # deleting the directory (error 32 in the uninstaller log).
    Get-CimInstance Win32_Process -Filter "Name = 'cmd.exe'" |
        Where-Object { $_.CommandLine -and $_.CommandLine.Contains($InstallDir) } |
        ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
}

# One installation of the setup into $InstallDir: through the install script of the release-kit when there is
# one, else by starting the setup. It throws when the installation fails.
function Install-Setup([string[]]$ExtraArgs = @()) {
    if ($InstallScript) {
        $kitScript = (Resolve-Path -LiteralPath $InstallScript).Path
        Write-Host "`n==> Installing $(Split-Path -Leaf $Setup) through $kitScript to $InstallDir"
        $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $Setup).Hash
        # The script checks the hash, runs the setup silently for the current user and throws when it fails;
        # the extra arguments are the ones this check needs (the folder, the PATH task, a log). It is called
        # in this session, not through `pwsh -File`: a command line cannot carry an array, and the three
        # arguments would arrive as one string.
        & $kitScript -File $Setup -Sha256 $hash -Kind inno -AllowElevated `
            -InstallArgs (@("/DIR=$InstallDir", "/LOG=$SetupLog") + $ExtraArgs)
        Write-Ok 'the install script finished'
    } else {
        Write-Host "`n==> Installing $(Split-Path -Leaf $Setup) silently to $InstallDir"
        $install = Start-Process -FilePath $Setup -Wait -PassThru -ArgumentList @(
            '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-',
            "/DIR=`"$InstallDir`"", "/LOG=`"$SetupLog`""
        ) + $ExtraArgs
        Assert-That ($install.ExitCode -eq 0) "installer exited with code $($install.ExitCode)"
        Write-Ok 'installer exited with 0'
    }
}

# The family of appkit (its docs/FAMILY.md): the setup says that ai-desktop is installed, the running server
# says that it runs.
$FamilyManifest = Join-Path $(if ($env:APPKIT_FAMILY_DIR) { $env:APPKIT_FAMILY_DIR } else { Join-Path $env:LOCALAPPDATA 'appkit-family' }) 'installed\ai-desktop.json'
$HubRecord = Join-Path $(if ($env:AI_DESKTOP_CONFIG_DIR) { $env:AI_DESKTOP_CONFIG_DIR } else { Join-Path $env:APPDATA 'ai-desktop' }) 'hub.json'

function Assert-FamilyManifest {
    Assert-That (Test-Path -LiteralPath $FamilyManifest) "the setup did not register ai-desktop in the family ($FamilyManifest)"
    $manifest = Get-Content -LiteralPath $FamilyManifest -Raw -Encoding UTF8 | ConvertFrom-Json
    Assert-That ($manifest.schema -eq 'appkit-installed/1' -and $manifest.app -eq 'ai-desktop' -and $manifest.env_prefix -eq 'AI_DESKTOP') 'the family manifest is not one of appkit'
    Assert-That ($manifest.program -ieq (Join-Path $InstallDir 'app\ai-desktop.exe')) "the family manifest names $($manifest.program)"
    Write-Ok "registered in the family ($FamilyManifest, version $($manifest.version))"
}

# The command in the terminal (appkit's docs/FAMILY.md): the starters of the setup in <family>\bin, on the user PATH
# once, and the command runs the installed program.
$FamilyBin = Join-Path $(if ($env:APPKIT_FAMILY_DIR) { $env:APPKIT_FAMILY_DIR } else { Join-Path $env:LOCALAPPDATA 'appkit-family' }) 'bin'

function Invoke-Command-Starter([string[]]$Arguments) {
    $starter = Join-Path $FamilyBin 'ai-desktop.cmd'
    $output = & "$env:SystemRoot\System32\cmd.exe" /d /c "`"$starter`" $($Arguments -join ' ') 2>&1"
    return [pscustomobject]@{ Code = $LASTEXITCODE; Output = ($output -join "`n") }
}

function Assert-CommandInstalled {
    foreach ($name in @('ai-desktop.cmd', 'ai-desktop')) {
        Assert-That (Test-Path -LiteralPath (Join-Path $FamilyBin $name)) "the setup did not write the starter $name into $FamilyBin"
    }
    $cmdText = Get-Content -LiteralPath (Join-Path $FamilyBin 'ai-desktop.cmd') -Raw
    Assert-That ($cmdText.Contains('appkit starter')) 'the .cmd starter does not carry the mark of appkit'
    Assert-That (-not $cmdText.Contains('\\?\')) 'the .cmd starter holds a verbatim path (cmd cannot run it)'
    $rawEntries = @((Get-RawUserPath) -split ';' | Where-Object { $_ })
    $expanded = @($rawEntries | ForEach-Object { [Environment]::ExpandEnvironmentVariables($_).TrimEnd('\') })
    Assert-That (@($expanded | Where-Object { $_ -ieq $FamilyBin.TrimEnd('\') }).Count -eq 1) "$FamilyBin is not on the user PATH exactly once"
    $version = Invoke-Command-Starter @('--version')
    Assert-That ($version.Code -eq 0 -and $version.Output -match '^ai-desktop \d') "ai-desktop --version through the starter: exit $($version.Code), '$($version.Output)'"
    $wrong = Invoke-Command-Starter @('frobnicate')
    Assert-That ($wrong.Code -eq 2) "a wrong command through the starter should exit 2, got $($wrong.Code)"
    Write-Ok "command ai-desktop: starters in $FamilyBin, on the user PATH once, --version and exit codes through the starter"
}

function Assert-InstalledLayout {
    foreach ($rel in @('app\ai-desktop.exe', 'app\ai-desktop-tray.exe', 'app\dashboard\index.html', 'ai-desktop.cmd', 'unins000.exe')) {
        Assert-That (Test-Path (Join-Path $InstallDir $rel)) "missing $rel"
    }
    Assert-That (@(Get-ChildItem (Join-Path $InstallDir 'app') -Filter *.dll).Count -gt 0) 'no runtime DLLs next to ai-desktop.exe'
    Write-Ok 'binary, dashboard, runtime DLLs, launcher and uninstaller are in place'
}

# The server through the launcher, as a user starts it: a minimal PATH (no MinGW on it that could hide a
# missing DLL) and a foreign working directory.
function Start-InstalledServer {
    [CmdletBinding(SupportsShouldProcess)]
    param()
    if (-not $PSCmdlet.ShouldProcess((Join-Path $InstallDir 'ai-desktop.cmd'), 'Start the installed server')) { return }
    $savedPath = $env:Path
    $env:Path = "$env:SystemRoot\System32;$env:SystemRoot"
    try {
        $null = Start-Process -FilePath "$env:SystemRoot\System32\cmd.exe" -WindowStyle Hidden `
            -WorkingDirectory $env:TEMP -ArgumentList '/c', "`"$(Join-Path $InstallDir 'ai-desktop.cmd')`""
    } finally {
        $env:Path = $savedPath
    }
    $health = Wait-ForHealth
    Assert-That ($null -ne $health) 'the installed server did not answer /health within 60 s'
    Write-Ok "/health: status=$($health.status)"
    $record = Get-Content -LiteralPath $HubRecord -Raw -ErrorAction SilentlyContinue | ConvertFrom-Json
    Assert-That ($record -and $record.app -eq 'ai-desktop' -and $record.instance -eq $health.instance -and $record.port -eq $Port) "the server did not write $HubRecord for this start"
    Write-Ok "hub.json names this start (instance $($record.instance))"
    $dashboard = Invoke-WebRequest -UseBasicParsing -Uri "http://127.0.0.1:$Port/" -TimeoutSec 5
    Assert-That ($dashboard.StatusCode -eq 200) "dashboard answered $($dashboard.StatusCode)"
    Write-Ok 'dashboard served (the launcher started the server from the right directory)'
    # The command sees the server the launcher started, and ends it again (stop is the end of its process).
    $status = Invoke-Command-Starter @('status', '--json')
    Assert-That ($status.Code -eq 0 -and ($status.Output | ConvertFrom-Json).running) "ai-desktop status through the starter: exit $($status.Code), '$($status.Output)'"
    $stop = Invoke-Command-Starter @('stop')
    Assert-That ($stop.Code -eq 0) "ai-desktop stop through the starter: exit $($stop.Code), '$($stop.Output)'"
    Assert-That ((Invoke-Command-Starter @('status')).Code -eq 1) 'ai-desktop status after stop should exit 1'
    $start = Invoke-Command-Starter @('start')
    Assert-That ($start.Code -eq 0) "ai-desktop start through the starter: exit $($start.Code), '$($start.Output)'"
    Assert-That ($null -ne (Wait-ForHealth)) 'the server started by the command did not answer /health'
    Write-Ok 'status, stop and start through the starter'
}

function Get-InstalledServer {
    $exes = @((Join-Path $InstallDir 'app\ai-desktop.exe'), (Join-Path $InstallDir 'app\ai-desktop-tray.exe'))
    return @(Get-Process ai-desktop, ai-desktop-tray -ErrorAction SilentlyContinue |
        Where-Object { $p = $_.Path; $exes | Where-Object { $_ -ieq $p } })
}

# A run that failed after installing never got to the uninstall below: its copy and its user PATH entry are still
# there. Remove them first, or this run takes that entry for one of the user's, and its own uninstall then fails
# the PATH check (seen after a failed rolling run, then in the release run of v0.2.0).
$leftover = Join-Path $InstallDir 'unins000.exe'
if (Test-Path $leftover) {
    Write-Host "`n==> Removing the installation a failed earlier run left in $InstallDir"
    Stop-InstalledServer -Confirm:$false
    $null = Start-Process -FilePath $leftover -Wait -PassThru -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART'
    $deadline = [DateTime]::UtcNow.AddSeconds(60)
    while ((Test-Path $leftover) -and [DateTime]::UtcNow -lt $deadline) { Start-Sleep -Milliseconds 500 }
    Assert-That (-not (Test-Path $leftover)) 'the installation of an earlier run could not be removed'
    $deadline = [DateTime]::UtcNow.AddSeconds(10)
    while (@((Get-RawUserPath) -split ';' | Where-Object { $_.TrimEnd('\') -ieq $InstallDir.TrimEnd('\') }).Count -gt 0 -and
        [DateTime]::UtcNow -lt $deadline) { Start-Sleep -Milliseconds 500 }
    Write-Ok 'earlier installation removed'
}

# The PATH is made a REG_SZ value first: the setup must keep that type (it must not turn it into REG_EXPAND_SZ) and
# must write the folder expanded, because Windows does not expand a REG_SZ value. The type is put back at the end.
$kindOriginal = Get-UserPathKind
Set-RawUserPath (Get-RawUserPath) ([Microsoft.Win32.RegistryValueKind]::String) -Confirm:$false
$pathBefore = Get-RawUserPath
$entriesBefore = Get-NormalizedUserPath
$installed = $false
try {
    Install-Setup
    $installed = $true

    Write-Host "`n==> Checking the installed files"
    Assert-InstalledLayout
    Assert-FamilyManifest
    Assert-CommandInstalled

    Write-Host "`n==> Checking the user PATH (only the starter folder is added)"
    $pathInstalled = Get-RawUserPath
    $entries = @($pathInstalled -split ';' | Where-Object { $_ })
    Assert-That (@($entries | Where-Object { $_.TrimEnd('\') -ieq $InstallDir.TrimEnd('\') }).Count -eq 0) 'the install directory is on the user PATH (the setup has no such task any more)'
    if ($pathBefore) {
        Assert-That ($pathInstalled.StartsWith($pathBefore)) 'the installer changed existing user PATH entries'
    }
    Write-Ok 'existing entries untouched, install directory not on the PATH'
    Assert-That ((Get-UserPathKind) -eq 'String') "the setup changed the type of the user PATH from REG_SZ to $(Get-UserPathKind)"
    Assert-That (@($entries | Where-Object { $_.TrimEnd('\') -ieq $FamilyBin.TrimEnd('\') }).Count -eq 1) 'the starter folder is not on a REG_SZ PATH as an expanded entry, once'
    Write-Ok 'a REG_SZ PATH stays REG_SZ and holds the expanded folder'

    Write-Host "`n==> Starting the server through the launcher (minimal PATH, foreign working directory)"
    Start-InstalledServer -Confirm:$false
    # "Run it again to update" is what the scripts tell a user, and the server is a console process that keeps
    # its files open: the setup must not fail on it, and what is installed afterwards must be whole and start.
    # Whether the setup closes the running server is told, not required (a user can stop it).
    Write-Host "`n==> Installing again over the running server (an update)"
    Assert-That ((Get-InstalledServer).Count -gt 0) 'the server is not running before the update'
    Install-Setup
    Start-Sleep -Seconds 2
    if ((Get-InstalledServer).Count -gt 0) {
        Write-Host '  [INFO] the old server is still running after the update (the setup did not close it)'
    } else {
        Write-Host '  [INFO] the setup closed the running server'
    }
    Stop-InstalledServer -Confirm:$false
    Assert-InstalledLayout
    Write-Host "`n==> Starting the updated copy"
    Start-InstalledServer -Confirm:$false
} catch {
    if (Test-Path $SetupLog) {
        Write-Host '--- installer log (tail) ---'
        Get-Content $SetupLog -Tail 25
    }
    throw
} finally {
    Stop-InstalledServer -Confirm:$false
}

if ($installed) {
    Write-Host "`n==> Uninstalling"
    $uninstaller = Join-Path $InstallDir 'unins000.exe'
    # The uninstaller copies itself to %TEMP% and exits at once, so -Wait does
    # not wait for the real work: poll for the result instead.
    # No server may hold a file of the install: it was stopped above, and a killed process lets go of its
    # files a moment later.
    $deadline = [DateTime]::UtcNow.AddSeconds(15)
    while ((Get-InstalledServer).Count -gt 0 -and [DateTime]::UtcNow -lt $deadline) { Start-Sleep -Milliseconds 250 }
    $UninstallLog = Join-Path $WorkDir 'uninstall.log'
    $null = Start-Process -FilePath $uninstaller -Wait -PassThru -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', "/LOG=`"$UninstallLog`""
    $deadline = [DateTime]::UtcNow.AddSeconds(60)
    while ((Test-Path (Join-Path $InstallDir 'app')) -and [DateTime]::UtcNow -lt $deadline) { Start-Sleep -Milliseconds 500 }
    if (Test-Path (Join-Path $InstallDir 'app')) {
        # What is left, and what the uninstaller says about it.
        Write-Host '--- left in the install directory ---'
        Get-ChildItem -LiteralPath $InstallDir -Recurse -Force | ForEach-Object { $_.FullName }
        Write-Host '--- processes that name ai-desktop or the install directory ---'
        Get-CimInstance Win32_Process |
            Where-Object { $_.CommandLine -and ($_.CommandLine -match 'ai-desktop' -or $_.CommandLine.Contains($InstallDir)) } |
            ForEach-Object { "$($_.ProcessId) $($_.Name) parent=$($_.ParentProcessId) $($_.CommandLine)" }
        if (Test-Path $UninstallLog) {
            Write-Host '--- uninstaller log (tail) ---'
            Get-Content $UninstallLog -Tail 40
        }
    }
    Assert-That (-not (Test-Path (Join-Path $InstallDir 'app'))) 'the uninstaller left the app directory behind'
    Assert-That (-not (Test-Path (Join-Path $InstallDir 'ai-desktop.cmd'))) 'the uninstaller left the launcher behind'
    Write-Ok 'files removed'
    Assert-That (-not (Test-Path -LiteralPath $FamilyManifest)) 'the uninstaller left the family manifest behind'
    Write-Ok 'taken out of the family'
    Assert-That (-not (Test-Path -LiteralPath (Join-Path $FamilyBin 'ai-desktop.cmd'))) 'the uninstaller left the starter behind'
    Write-Ok 'starters removed'
    # Compare entry lists, not raw text: removing our entry may drop an empty
    # trailing ';' that was there before, which changes nothing for Windows.
    $deadline = [DateTime]::UtcNow.AddSeconds(10)
    while ((Get-NormalizedUserPath) -cne $entriesBefore -and [DateTime]::UtcNow -lt $deadline) { Start-Sleep -Milliseconds 500 }
    Assert-That ((Get-NormalizedUserPath) -ceq $entriesBefore) 'the user PATH entries were not restored'
    Write-Ok 'user PATH entries restored (every other entry verbatim, %VAR% references included)'
    Assert-That ((Get-UserPathKind) -eq 'String') 'the uninstaller changed the type of the user PATH'

    # The task "addtopath" unchecked: the setup still writes the starters, but leaves the user PATH alone, silently.
    Write-Host "`n==> Installing with the task addtopath unchecked (/MERGETASKS=!addtopath)"
    $installed = $false
    try {
        Install-Setup -ExtraArgs @('/MERGETASKS=!addtopath')
        $installed = $true
        Assert-That (Test-Path -LiteralPath (Join-Path $FamilyBin 'ai-desktop.cmd')) 'the unchecked setup did not write the starter'
        # Entry lists, not raw text: the uninstaller of the first pass may have dropped an empty trailing ';'.
        Assert-That ((Get-NormalizedUserPath) -ceq $entriesBefore) 'the setup with addtopath unchecked changed the user PATH'
        $afterEntries = @((Get-RawUserPath) -split ';' | Where-Object { $_ } | ForEach-Object { [Environment]::ExpandEnvironmentVariables($_).TrimEnd('\') })
        Assert-That (@($afterEntries | Where-Object { $_ -ieq $FamilyBin.TrimEnd('\') }).Count -eq 0) 'the starter folder is on the user PATH although addtopath was unchecked'
        Write-Ok 'starters written, user PATH untouched'
    } finally {
        $uninstaller = Join-Path $InstallDir 'unins000.exe'
        if ($installed -or (Test-Path $uninstaller)) {
            $null = Start-Process -FilePath $uninstaller -Wait -PassThru -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART'
            $deadline = [DateTime]::UtcNow.AddSeconds(60)
            while ((Test-Path (Join-Path $InstallDir 'app')) -and [DateTime]::UtcNow -lt $deadline) { Start-Sleep -Milliseconds 500 }
        }
        # The type the PATH had before this check.
        if ($kindOriginal -eq 'ExpandString') {
            Set-RawUserPath (Get-RawUserPath) ([Microsoft.Win32.RegistryValueKind]::ExpandString) -Confirm:$false
        }
    }
    Assert-That (-not (Test-Path (Join-Path $InstallDir 'app'))) 'the uninstaller left the app directory behind after the unchecked setup'
    Write-Ok 'unchecked setup removed again'
}

Write-Host "`nInstaller verified." -ForegroundColor Green
