# SPDX-License-Identifier: GPL-2.0-only
#
# Checks a built driver against real hardware, in two minutes, without
# anyone having to remember what to look at.
#
# Every test in tests\ runs without an adapter, which is what makes them
# fast and portable, and it also means not one of them would have caught
# any of the faults that actually shipped: a detector that read the wrong
# register on one chip, an adapter left dark while every counter said
# success, a pointer drawn as a black block. Those are only visible with
# hardware attached.
#
# This is the gap. It is not a substitute for looking at the panel, and it
# says so where it cannot tell.
#
#   usbdisplay\scripts\smoke.ps1              check what is installed
#   usbdisplay\scripts\smoke.ps1 -Install     install first, then check

[CmdletBinding()]
param([switch]$Install)

$ErrorActionPreference = 'Continue'
$root = Split-Path -Parent $PSScriptRoot
$tool = Join-Path $root 'build\usbdisplayctl.exe'
$log = 'C:\Windows\Temp\usbdisplaydd.log'

$failures = 0
$warnings = 0

function Pass([string]$what, [string]$detail) {
    '  ok    {0,-44} {1}' -f $what, $detail
}
function Fail([string]$what, [string]$detail) {
    $script:failures++
    '  FAIL  {0,-44} {1}' -f $what, $detail
}
function Warn([string]$what, [string]$detail) {
    $script:warnings++
    '  ?     {0,-44} {1}' -f $what, $detail
}

if (-not (Test-Path $tool)) {
    Write-Output "no tool at $tool, run scripts\build-tool.bat first"
    exit 1
}

if ($Install) {
    Write-Output '== installing'
    Remove-Item $log -ErrorAction SilentlyContinue
    & (Join-Path $PSScriptRoot 'install.ps1') 2>&1 |
        Select-String -Pattern 'failed|error' -CaseSensitive:$false |
        ForEach-Object { '  ' + $_ }
    Start-Sleep -Seconds 20
}

Write-Output ''
Write-Output '== the driver'

# Checked before anything else, because a disabled device explains every
# failure below it and is the likeliest cause of a dark panel during
# development: taking the pixel pipe for a diagnostic means disabling
# this, and forgetting to put it back looks exactly like a driver fault.
# That is not hypothetical, it cost a round of confused debugging.
$node = Get-PnpDevice -InstanceId 'ROOT\DISPLAY\0000' -ErrorAction SilentlyContinue
if (-not $node) {
    Fail 'display device' 'not present, the driver is not installed'
} elseif ($node.Status -ne 'OK') {
    Fail 'display device' ('{0}, {1}' -f $node.Status, $node.ProblemDescription)
    Write-Output '        Enable-PnpDevice -InstanceId ROOT\DISPLAY\0000 -Confirm:$false'
} else {
    Pass 'display device' 'enabled'
}

# A log that may not be read is not a log that is not there. Saying the
# driver had never run, when it had merely written somewhere this session
# needs elevation to look, is how a working install came to be called broken.
$lines = @()
try {
    $lines = @(Get-Content $log -ErrorAction Stop)
} catch [System.UnauthorizedAccessException] {
    Fail 'driver log' 'not readable without elevation, use scripts\elev.ps1'
} catch {
    Fail 'driver log' 'none, the driver has not run'
}

# The dongles plugged in, by the identity the driver and the tool both use.
$present = @(& $tool list 2>&1 | ForEach-Object {
    if ("$_" -match '^control\s+\S+\s+(\{\S+\})') { $Matches[1] }
} | Select-Object -Unique)
if ($present.Count -eq 0) {
    Fail 'adapters' 'none found, is a dongle plugged in'
}

# Every dongle is checked on its own. The driver marks each line with the
# connector it is about, and says once which adapter that is. The last one
# to say so wins, because an adapter can be replugged.
foreach ($identity in $present) {
    Write-Output ''
    Write-Output "== adapter $identity"

    $info = & $tool --device $identity info 2>&1 | Out-String
    $chip = ''
    if ($info -match 'chip:\s+(\S+)') {
        $chip = $Matches[1]
        Pass 'chip identified' $chip
    } else {
        Fail 'chip identified' 'no answer'
    }
    if ($info -match 'connector:\s+(\S+)') { Pass 'connector' $Matches[1] }
    if ($info -match 'memory:\s+(\d+ MB)') { Pass 'board memory' $Matches[1] }
    if ($info -match 'display:\s+(\S+)') {
        if ($Matches[1] -eq 'connected') { Pass 'panel attached' '' }
        else { Warn 'panel attached' 'nothing on the HDMI socket' }
    }

    if ($lines.Count -eq 0) { continue }
    $slot = $null
    $start = 0
    for ($i = 0; $i -lt $lines.Count; $i++) {
        if ($lines[$i] -match '#(\d) attach: this is adapter (\S+)' -and
            $Matches[2] -eq $identity) {
            $slot = $Matches[1]
            $start = $i
        }
    }
    if ($null -eq $slot) {
        Fail 'driven by the driver' 'the driver never attached this one'
        continue
    }
    Pass 'driven by the driver' "connector $slot"

    $own = @($lines[$start..($lines.Count - 1)] | Where-Object { $_ -match "\] #$slot " })
    # Joined into one string. Matching against an array returns only
    # whether any line matched, and leaves the captures from whatever
    # matched last, which is how this came to report the pointer as "1".
    $text = $own -join "`n"

    if ($text -match 'pipeline: running, mode (\S+)') {
        Pass 'pipeline running' $Matches[1]
    } else {
        Fail 'pipeline running' 'never reached, is it part of the desktop'
    }

    if ($text -match 'a full repaint costs (\d+) period') {
        $periods = [int]$Matches[1]
        # The two families differ by a factor of eight here, and getting it
        # wrong is how the planner ends up making the display slower.
        $want = if ($chip -eq 'MS9132') { 1 } else { 8 }
        if ($periods -eq $want) {
            Pass 'cost model matches the chip' "$periods period(s)"
        } else {
            Fail 'cost model matches the chip' "$periods, expected $want for $chip"
        }
    }

    if ($text -match 'cursor: attached with ([^\r\n]+)') {
        Pass 'pointer' $Matches[1]
    } else {
        Fail 'pointer' 'never attached, there will be no mouse on the panel'
    }

    # The emulated inverting pointer comes back as a solid block, which is
    # the black rectangle around the text caret.
    if ($text -match 'cursor: attached with emulated') {
        Fail 'pointer format' 'emulated xor, which draws a black block'
    }

    # The driver only records this now, it does not act on it. A report
    # means the status register claimed the panel was dark, which it has
    # done on a demonstrably healthy adapter, so it is worth an eye rather
    # than a verdict.
    if ($text -match 'is not transmitting') {
        Warn 'the adapter reported itself dark' 'look at the panel'
    } else {
        Pass 'the adapter never reported itself dark' ''
    }

    # The last report, not the first. Windows replaces the first swapchain
    # almost at once, and the line that leaves behind says nothing was sent.
    $last = $own | Where-Object { $_ -match 'pipeline: .*sent=\d+.*failed=\d+' } |
        Select-Object -Last 1
    if ($last -match 'sent=(\d+).*failed=(\d+)') {
        $sent = [int64]$Matches[1]
        $failed = [int64]$Matches[2]
        if ($failed -eq 0) { Pass 'no failed transfers' '' }
        else { Fail 'no failed transfers' "$failed failed" }
        if ($sent -gt 0) { Pass 'frames reaching the adapter' $sent }
        else { Fail 'frames reaching the adapter' 'none' }
    } else {
        Fail 'frames reaching the adapter' 'no report yet, they come every 10 s'
    }

    # Only the USB 3 parts can answer this; see DisplayingPicture.
    #
    # A warning rather than a failure when it says dark, because it has said
    # so on an adapter that was visibly working: thirty three seconds of clean
    # transfers, then a claim of darkness. The register is useful for spotting
    # the dark state and is not reliable enough to call a build broken.
    if ($chip -ne 'MS9132') {
        Warn 'whether it is transmitting' 'this part cannot report it'
    } else {
        $health = & $tool --device $identity health 2>&1 | Out-String
        if ($health -match 'display:\s+showing') {
            Pass 'the adapter says it is transmitting' ''
        } elseif ($health -match 'display:\s+DARK') {
            Warn 'the adapter says it is dark' 'look at the panel before believing it'
        }
    }
}

Write-Output ''
Write-Output '-- what this cannot check --'
Write-Output '   Whether the picture is correct, whether the pointer looks'
Write-Output '   right over a pale background, and whether either flickers.'
Write-Output '   The register says what the chip is transmitting, not what'
Write-Output '   reaches the glass; those came apart once already. Look at'
Write-Output '   the screen.'

Write-Output ''
if ($failures -eq 0) {
    "passed, {0} thing(s) worth an eye" -f $warnings
    exit 0
}
"{0} failed, {1} worth an eye" -f $failures, $warnings
exit 1
