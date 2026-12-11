# Keeps this repo in step with GitHub across laptops. Run by Claude Code hooks
# (see .claude/settings.json); never pushes, never overwrites local work.
#   start : at session start, pull from GitHub if that is safe (no local changes,
#           nothing unpushed); otherwise just say what is in the way.
#   stop  : when Claude finishes a turn, nudge if there is uncommitted or
#           unpushed work (at most once every 30 minutes per repo).
param([string]$Mode = "stop")
$ErrorActionPreference = "SilentlyContinue"

function Send-Message([string]$Text, [string]$Context) {
    $out = @{ systemMessage = $Text }
    if ($Context) {
        $out.hookSpecificOutput = @{ hookEventName = "SessionStart"; additionalContext = $Context }
    }
    [Console]::Out.Write(($out | ConvertTo-Json -Compress -Depth 4))
}

$root = git rev-parse --show-toplevel 2>$null
if (-not $root) { exit 0 }
$name = Split-Path $root -Leaf
$branch = git -C $root rev-parse --abbrev-ref HEAD 2>$null
$upstream = git -C $root rev-parse --abbrev-ref '@{u}' 2>$null
$dirty = @(git -C $root status --porcelain 2>$null | Where-Object { $_ }).Count

if ($Mode -eq "start") {
    if (-not $upstream) { exit 0 }
    git -C $root fetch --quiet 2>$null
    $counts = (git -C $root rev-list --left-right --count "HEAD...@{u}" 2>$null) -split '\s+'
    $ahead = [int]$counts[0]; $behind = [int]$counts[1]
    if ($behind -eq 0) {
        if ($ahead -gt 0) { Send-Message "${name}: $ahead commit(s) on $branch not pushed to GitHub yet." }
        exit 0
    }
    if ($dirty -gt 0 -or $ahead -gt 0) {
        $msg = "${name}: GitHub has $behind newer commit(s) on $branch, but this laptop has " +
               "$dirty changed file(s) and $ahead unpushed commit(s), so I did not pull. Sort those out first."
        Send-Message $msg $msg
        exit 0
    }
    git -C $root pull --ff-only --quiet 2>$null
    if ($LASTEXITCODE -eq 0) {
        $msg = "${name}: pulled $behind new commit(s) on $branch from GitHub."
    } else {
        $msg = "${name}: tried to pull $behind new commit(s) on $branch from GitHub, but it failed. Pull by hand."
    }
    Send-Message $msg $msg
    exit 0
}

# stop
$ahead = 0
if ($upstream) { $ahead = [int](git -C $root rev-list --count "@{u}..HEAD" 2>$null) }
if ($dirty -eq 0 -and $ahead -eq 0 -and $upstream) { exit 0 }
$stamp = Join-Path (git -C $root rev-parse --absolute-git-dir) "claude-push-nudge"
if ((Test-Path $stamp) -and ((Get-Date) - (Get-Item $stamp).LastWriteTime).TotalMinutes -lt 30) { exit 0 }
Set-Content -Path $stamp -Value (Get-Date -Format o)
$parts = @()
if ($dirty -gt 0) { $parts += "$dirty uncommitted file(s)" }
if ($ahead -gt 0) { $parts += "$ahead unpushed commit(s)" }
if (-not $upstream) { $parts += "branch $branch not on GitHub" }
Send-Message ("${name}: " + ($parts -join ", ") + ". Commit and push before you switch laptops.")
exit 0
