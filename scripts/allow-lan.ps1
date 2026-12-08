#Requires -RunAsAdministrator
$ErrorActionPreference = 'Stop'
$ruleName = 'ParallelImgOS-Classroom-LAN'
if (Get-NetFirewallRule -Name $ruleName -ErrorAction SilentlyContinue) {
    Remove-NetFirewallRule -Name $ruleName
}
New-NetFirewallRule -Name $ruleName -DisplayName 'ParallelImgOS classroom HTTP and TCP' -Direction Inbound -Action Allow -Protocol TCP -LocalPort 8080,9090 -RemoteAddress LocalSubnet -Profile Any | Out-Null
Write-Host 'LAN access enabled for TCP ports 8080 and 9090.'
