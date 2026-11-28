# Fork tool: copy the prepared gallery (prepare-wallpapers.py's output) to the TV over SSH.
#
# The files go to /var/lib/tvweb/home-wallpaper-uploads/gallery.new and are swapped in for the
# gallery in one rename, so Native Tv never reads a half-copied gallery. The server sees the new
# revision on its next status read and Home picks it up by itself. Nothing else on the TV changes.
#
# A Fit picture that is byte-identical to its Fill picture (every 16:9 source) is not copied: the TV
# gets a hard link to the Fill file, which the server opens as an ordinary file. With a mostly 16:9
# gallery that keeps about a third of it off the TV's storage.
#
# The SSH key and known_hosts file come from where deploy.sh reads them: the environment, or
# ~/.config/nativetv/deploy.env (NATIVETV_DEPLOY_ENV names another file), so each computer is set
# up once for both:
#   NATIVETV_SSH_KEY=~/.ssh/lg_tv_root
#   NATIVETV_KNOWN_HOSTS=~/.ssh/lg_tv_known_hosts
# Only a TV whose host key is already known is trusted; a first `ssh root@<ip>` by hand adds it.
#
#   powershell -File fork-tools\sync-wallpapers.ps1 [-Source <walls-tv>] [-Tv <ip>] [-Key <ssh key>] [-KnownHosts <file>]
param(
    # walls-tv beside the repository's folder, as Native TV\native-tv-main and Native TV\walls-tv.
    [string]$Source = (Join-Path $PSScriptRoot '..\..\walls-tv'),
    [string]$Tv = '192.168.50.183',
    [string]$Key = '',
    [string]$KnownHosts = ''
)
$ErrorActionPreference = 'Stop'

$deployEnv = if ($env:NATIVETV_DEPLOY_ENV) { $env:NATIVETV_DEPLOY_ENV } else { Join-Path $HOME '.config\nativetv\deploy.env' }
$settings = @{}
if (Test-Path -LiteralPath $deployEnv) {
    foreach ($line in Get-Content -LiteralPath $deployEnv) {
        if ($line -match '^\s*(NATIVETV_[A-Z_]+)\s*=\s*["'']?([^"'']*?)["'']?\s*$') { $settings[$Matches[1]] = $Matches[2] }
    }
}
function Get-Setting([string]$Name) {
    $value = [Environment]::GetEnvironmentVariable($Name)
    if (-not $value) { $value = $settings[$Name] }
    if ($value -and $value.StartsWith('~')) { $value = Join-Path $HOME $value.Substring(1).TrimStart('/', '\') }
    return $value
}
if (-not $Key) { $Key = Get-Setting 'NATIVETV_SSH_KEY' }
if (-not $KnownHosts) { $KnownHosts = Get-Setting 'NATIVETV_KNOWN_HOSTS' }

$options = @('-o', 'BatchMode=yes', '-o', 'ConnectTimeout=10', '-o', 'LogLevel=ERROR', '-o', 'StrictHostKeyChecking=yes')
if ($Key) { $options += @('-i', $Key, '-o', 'IdentitiesOnly=yes') }
if ($KnownHosts) {
    # ssh splits an -o value at spaces.
    if ($KnownHosts -match '\s') { throw "The known_hosts path can't contain spaces: $KnownHosts" }
    if (-not (Test-Path -LiteralPath $KnownHosts)) { throw "No known_hosts file at $KnownHosts - log in to the TV once by hand first." }
    $options += @('-o', "UserKnownHostsFile=$KnownHosts")
}

$files = Get-ChildItem -LiteralPath $Source -File | Where-Object { $_.Name -match '^(g\d{1,3}(-fit|-blur|-thumb)?\.jpg|gallery\.json)$' }
if (-not ($files | Where-Object Name -eq 'gallery.json')) { throw "No gallery.json in ${Source} - run prepare-wallpapers.py first." }

$linked = @()
foreach ($fit in ($files | Where-Object { $_.Name -match '^g\d{1,3}-fit\.jpg$' })) {
    $id = $fit.Name -replace '-fit\.jpg$', ''
    $fill = Join-Path $Source "$id.jpg"
    if ((Test-Path -LiteralPath $fill) -and (Get-FileHash -LiteralPath $fit.FullName).Hash -eq (Get-FileHash -LiteralPath $fill).Hash) {
        $linked += $id
    }
}
$upload = @($files | Where-Object { -not ($_.Name -match '^(g\d{1,3})-fit\.jpg$' -and $linked -contains $Matches[1]) })
$megabytes = [math]::Round((($upload | Measure-Object Length -Sum).Sum) / 1MB, 1)
$base = '/var/lib/tvweb/home-wallpaper-uploads'
$target = "root@$Tv"

# Runs a command on the TV and stops the sync if it fails. PowerShell's 'Stop' doesn't look at
# native programs' exit codes, so each call is checked here.
function Invoke-Tv([string]$Command, [string]$What) {
    $output = ssh @options $target $Command
    if ($LASTEXITCODE -ne 0) { throw "$What failed on the TV (ssh exit $LASTEXITCODE); the old gallery is unchanged." }
    return $output
}

# Room for the new set beside the old one, plus a margin.
$free = ([string](Invoke-Tv "mkdir -p $base && df -k $base | tail -1 | awk '{print `$4}'" 'Checking free space')).Trim()
if ([int64]$free -lt ([int64]($megabytes * 1024) + 50 * 1024)) { throw "Not enough free space on the TV ($free KB free, $megabytes MB needed)." }

Invoke-Tv "rm -rf $base/gallery.new && mkdir -p $base/gallery.new" 'Preparing the upload folder' | Out-Null
scp -O -q @options @($upload.FullName) "${target}:$base/gallery.new/"
if ($LASTEXITCODE -ne 0) { throw "Copying failed (scp exit $LASTEXITCODE); the old gallery is unchanged." }
if ($linked.Count) {
    $links = ($linked | ForEach-Object { 'ln -f {0}.jpg {0}-fit.jpg' -f $_ }) -join ' && '
    Invoke-Tv "cd $base/gallery.new && $links" 'Linking the Fit pictures' | Out-Null
}
$count = ([string](Invoke-Tv "ls $base/gallery.new | wc -l" 'Counting the copied files')).Trim()
if ([int]$count -ne $files.Count) { throw "Only $count of $($files.Count) files arrived; the old gallery is unchanged." }
Invoke-Tv "cd $base && chmod 600 gallery.new/* && rm -rf gallery.old && { [ ! -d gallery ] || mv gallery gallery.old; } && mv gallery.new gallery && rm -rf gallery.old" 'Swapping in the new gallery' | Out-Null
Write-Output "Copied $($upload.Count) files ($megabytes MB) and linked $($linked.Count) to $base/gallery on $Tv."
