# installs the helper on this Windows PC, or removes it: a service with full rights that the remote
# terminal needs. run once as administrator, with helper.exe beside this script (or -Helper <path>):
#   powershell -ExecutionPolicy Bypass -File helper.ps1 -Server 192.168.1.20 -Pin <agent pin> -Id <computer>
#   powershell -ExecutionPolicy Bypass -File helper.ps1 -Undo
# -Id: the computer's id on the dashboard (default: its name). -JoinKey: else it is asked for
param([string]$Server,[string]$Pin,[string]$Id,[string]$JoinKey,[string]$Helper,[switch]$Undo)
$ErrorActionPreference='Stop'
$svc='ComputerInspectorHelper'
$dir=Join-Path $env:ProgramFiles 'Computer Inspector'
$exe=Join-Path $dir 'helper.exe'; $key=Join-Path $dir 'helper.key'; $join=Join-Path $dir 'helper.join'
$me=New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if(!$me.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)){ Write-Host 'Run this as administrator.'; exit 1 }
function Remove-Helper {
  if(Get-Service $svc -EA 0){ Stop-Service $svc -Force; $null=sc.exe delete $svc }
  for($i=0;$i -lt 20 -and (Test-Path $exe);$i++){ try{ Remove-Item $exe -Force }catch{ Start-Sleep -Milliseconds 500 } }
}
if($Undo){
  Remove-Helper
  foreach($f in $key,$join){ if(Test-Path $f){ Remove-Item $f -Force } }
  if((Test-Path $dir) -and !(Get-ChildItem $dir -Force)){ Remove-Item $dir }
  Write-Host 'The helper is removed. Before installing it here again, revoke the key of this computer in the dashboard.'
  exit 0
}
if(!$Id){ $Id=$env:COMPUTERNAME }
if(!$Helper){ $Helper=Join-Path $PSScriptRoot 'helper.exe' }
if($Server -notmatch '^[A-Za-z0-9.:-]+$'){ Write-Host 'Give the address of the server: -Server 192.168.1.20'; exit 1 }
if($Pin -notmatch '^[0-9a-fA-F: -]{32,}$'){ Write-Host 'That is not a pin. Copy "Agent pin" from the server window. Nothing was changed.'; exit 1 }
if($Id -notmatch '^[A-Za-z0-9._-]{1,64}$'){ Write-Host 'That is not the id of a computer. Nothing was changed.'; exit 1 }
if(!(Test-Path $Helper)){ Write-Host "helper.exe was not found at $Helper. Nothing was changed."; exit 1 }
if(!(Test-Path $key) -and !$JoinKey){ $JoinKey=Read-Host 'Join key (from the window for adding a computer)' }
Remove-Helper
$null=New-Item $dir -ItemType Directory -Force
Copy-Item $Helper $exe -Force
if($JoinKey){
  # closed to everyone but the system and administrators before the key goes in
  $null=New-Item $join -ItemType File -Force
  $null=icacls.exe $join /inheritance:r /grant:r '*S-1-5-18:F' '*S-1-5-32-544:F'
  if($LASTEXITCODE){ Remove-Item $join -Force; Write-Host 'The join key could not be protected.'; exit 1 }
  Set-Content $join $JoinKey -Encoding Ascii
}
$null=New-Service $svc -BinaryPathName "`"$exe`" --host $Server --pin $($Pin -replace '[: ]','-') --id $Id" -DisplayName 'Computer Inspector helper' -StartupType Automatic
$null=sc.exe failure $svc reset= 86400 actions= restart/5000/restart/5000/restart/5000
Start-Service $svc
for($i=0;$i -lt 30;$i++){
  Start-Sleep -Milliseconds 500
  $s=Get-CimInstance Win32_Service -Filter "Name='$svc'"
  if($s.State -ne 'Running' -or ($JoinKey -and !(Test-Path $join))){ break }
}
if($s.State -ne 'Running'){
  if(Test-Path $join){ Remove-Item $join -Force }
  Write-Host 'The server refused this computer. The join key may be wrong, or it joined before: then revoke its key in the dashboard, and set the agent and this up again.'; exit 1
}
if($JoinKey -and (Test-Path $join)){ Write-Host "Installed, but the server at $Server has not answered yet. Check the address, the pin and the server's firewall. It keeps trying."; exit 1 }
Write-Host 'The helper is installed and running.'
