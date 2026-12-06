# Checks the chat layout headless (offscreen, no window, no focus taken): the demo sessions
# at several window sizes, after scrolling and after the sidebar is toggled, in both themes.
# Every row of the conversation must be centred; fails (exit 1) on any row off centre or any
# QML warning. Screenshots go to build\shots\chat-*.png.
# Usage: tools\check-chat-layout.ps1 [-Build dev]
param([string]$Build = "dev")
$here = $PSScriptRoot
$shots = Join-Path (Split-Path -Parent $here) "build\shots"
New-Item -ItemType Directory -Force $shots | Out-Null
$steps = "wait 600; centered sessionTranscript; wheel 600,400 900; wait 300; centered sessionTranscript; " +
         "wheel 600,400 -2000; wait 300; centered sessionTranscript; key Ctrl+B; wait 500; centered sessionTranscript; " +
         "key Ctrl+B; wait 500; centered sessionTranscript"
$failed = 0
foreach ($session in @("s-provider", "s-tokens")) {
    foreach ($size in @("900x700", "1400x900", "2200x1200")) {
        foreach ($theme in @("dark", "light")) {
            $shot = Join-Path $shots "chat-$session-$size-$theme.png"
            $out = & powershell -NoProfile -File (Join-Path $here "selftest.ps1") -Build $Build -Demo `
                -Open "session:$session" -Size $size -Theme $theme -Script $steps -Shot $shot
            $exit = ($out | Select-String -Pattern "^exit=").ToString()
            $rows = $out | Select-String -Pattern "^centered "
            $problems = $out | Select-String -Pattern "off centre \(|shows no rows|warning|Error|timed out"
            if ($exit -ne "exit=0" -or $problems) {
                $failed++
                "FAIL $session $size $theme ($exit)"
                $problems | Select-Object -First 5 | ForEach-Object { "  $_" }
            } else {
                "ok   $session $size ${theme}: " + (($rows | ForEach-Object { ($_ -split ': ')[1] }) -join " | ")
            }
        }
    }
}
if ($failed -gt 0) { "chat layout: $failed run(s) failed"; exit 1 }
"chat layout: all runs passed"
