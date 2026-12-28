# Installs (or with -Remove, removes) the photo_drop service. Run as administrator.
param([switch]$Remove)
$dir  = Split-Path $PSScriptRoot
$exe  = "$dir\photo_drop.exe"
$name = 'photo_drop'
$acct = "NT SERVICE\$name"
Start-Transcript "$dir\install_log.txt" | Out-Null
try {
    $ErrorActionPreference = 'Stop'
    $svc = Get-Service $name -ErrorAction SilentlyContinue
    if ($svc -and $svc.Status -ne 'Stopped') { Stop-Service $name -Force; $svc.WaitForStatus('Stopped', '00:00:15') }
    if ($Remove) {
        if ($svc) { sc.exe delete $name | Out-Null }
        if ((Get-Service MpsSvc -ErrorAction SilentlyContinue).Status -eq 'Running') {
            try { Get-NetFirewallRule -Name $name -ErrorAction SilentlyContinue | Remove-NetFirewallRule }
            catch { "Could not remove the firewall rule '$name': $($_.Exception.Message)" }
        }
        "Removed the service. Your photos and settings were not touched."
    } else {
        $cfg = Get-Content "$dir\photo_drop.cfg" -Encoding UTF8
        $line = $cfg | Where-Object { $_ -match '^\s*folder\s*=' } | Select-Object -First 1
        if (-not $line) { throw "No 'folder = ...' line in $dir\photo_drop.cfg" }
        $folder = (($line -replace '^\s*folder\s*=', '') -replace ';.*$', '').Trim()
        if (-not $svc) { New-Service -Name $name -BinaryPathName "`"$exe`"" -DisplayName 'photo_drop (photos from phones)' -StartupType Automatic | Out-Null }
        sc.exe config $name obj= $acct start= auto | Out-Null
        if ($LASTEXITCODE) { throw "Could not set the service account" }
        sc.exe description $name 'Receives photos and videos from the Photos to PC app on our phones (port 8737) and saves them to the folder set in C:\bin\photo_drop\photo_drop.cfg' | Out-Null
        sc.exe failure $name reset= 86400 actions= restart/5000/restart/30000/restart/60000 | Out-Null
        New-Item -ItemType Directory -Force $folder, "$dir\state" | Out-Null
        if (-not (Test-Path "$dir\photo_drop.log")) { New-Item -ItemType File "$dir\photo_drop.log" | Out-Null }
        $grants = @(@($folder, '(OI)(CI)M'), @("$dir\state", '(OI)(CI)M'), @("$dir\photo_drop.log", 'M'))
        foreach ($g in $grants) {
            icacls.exe $g[0] /grant "${acct}:$($g[1])" | Out-Null
            if ($LASTEXITCODE) { throw "Could not give the service access to $($g[0])" }
        }
        # Let phones on the home network in. Only when Windows Firewall is running.
        if ((Get-Service MpsSvc -ErrorAction SilentlyContinue).Status -eq 'Running') {
            try {
                Get-NetFirewallRule -Name $name -ErrorAction SilentlyContinue | Remove-NetFirewallRule
                New-NetFirewallRule -Name $name -DisplayName 'photo_drop (photos from phones)' -Direction Inbound -Action Allow -Program $exe -RemoteAddress LocalSubnet -Profile Any | Out-Null
                "Windows Firewall: allowed photo_drop, from the local network only."
            } catch {
                "WARNING: could not add the Windows Firewall rule: $($_.Exception.Message)"
                "If the phone can't find the PC, allow $exe in your firewall by hand."
            }
        } else {
            "Windows Firewall is not running, so no firewall rule was needed."
            "(If you turn it on later, run install.cmd again.)"
        }
        Start-Service $name
        Start-Sleep 2
        if ((Get-Service $name).Status -ne 'Running') { throw "The service did not stay running" }
        "OK. photo_drop is running. Photos will go to: $folder"
    }
} catch {
    "FAILED: $($_.Exception.Message)"
}
Stop-Transcript | Out-Null
Write-Host "`nThis text is also saved in $dir\install_log.txt"
Start-Sleep 12
