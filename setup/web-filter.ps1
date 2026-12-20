# sets this Windows PC up for the website filter, or undoes it. run once as administrator:
#   powershell -ExecutionPolicy Bypass -File web-filter.ps1 -Server 192.168.1.20
#   powershell -ExecutionPolicy Bypass -File web-filter.ps1 -Undo
# -Fallback: the dns server used while the filter does not answer (default: the router).
# -Fallback none: then nothing opens without the server
param([string]$Server,[string]$Fallback,[switch]$Undo)
$ErrorActionPreference='Stop'
$tag='Computer Inspector website filter'
$pol='HKLM:\SOFTWARE\Policies\'
# the browsers' own secure dns would go around the filter
$set=@(
  @('Microsoft\Edge','DnsOverHttpsMode','off','String'),
  @('Microsoft\Edge','BuiltInDnsClientEnabled',0,'DWord'),
  @('Google\Chrome','DnsOverHttpsMode','off','String'),
  @('Mozilla\Firefox\DNSOverHTTPS','Enabled',0,'DWord'),
  @('Mozilla\Firefox\DNSOverHTTPS','Locked',1,'DWord'))
$me=New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if(!$me.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)){ Write-Host 'Run this as administrator.'; exit 1 }

function Remove-Rule { Get-DnsClientNrptRule | Where-Object Comment -eq $tag | Remove-DnsClientNrptRule -Force }
if($Undo){
  Remove-Rule
  foreach($s in $set){
    $k=$pol+$s[0]
    $v=(Get-ItemProperty $k -EA 0).($s[1])
    if($null -ne $v -and $v -eq $s[2]){ Remove-ItemProperty $k $s[1] }
    # only keys that are empty now
    while($k.Length -gt $pol.Length -and (Test-Path $k) -and !(Get-Item $k).ValueCount -and !(Get-Item $k).SubKeyCount -and ($k -replace [regex]::Escape($pol)) -match '\\'){ Remove-Item $k; $k=Split-Path $k }
  }
  Clear-DnsClientCache
  Write-Host 'The website filter is no longer used on this PC. Restart the browsers.'
  exit 0
}
$ip=$null
if(!$Server -or ![Net.IPAddress]::TryParse($Server,[ref]$ip)){ Write-Host 'Give the address of the server: -Server 192.168.1.20'; exit 1 }
$old=@(Get-DnsClientNrptRule | Where-Object { $_.Namespace -contains '.' -and $_.Comment -ne $tag })
if($old){ Write-Host 'This PC already has a DNS rule for all names, probably from the school. Nothing was changed.'; exit 1 }
try { $null=Resolve-DnsName example.com -Server $Server -Type A -DnsOnly -QuickTimeout }
catch { Write-Host "No answer from $Server. Turn the website filter on in the dashboard and let port 53 through the server's firewall. Nothing was changed."; exit 1 }
if(!$Fallback){ $Fallback=(Get-NetRoute -DestinationPrefix 0.0.0.0/0 -EA 0 | Sort-Object RouteMetric | Select-Object -First 1).NextHop }
$to=@($Server); if($Fallback -and $Fallback -ne 'none' -and $Fallback -ne $Server){ $to+=$Fallback }
Remove-Rule
Add-DnsClientNrptRule -Namespace '.' -NameServers $to -Comment $tag
foreach($s in $set){
  $k=$pol+$s[0]
  if(!(Test-Path $k)){ $null=New-Item $k -Force }
  $null=New-ItemProperty $k $s[1] -Value $s[2] -PropertyType $s[3] -Force
}
Clear-DnsClientCache
Write-Host "Done: names are looked up at $($to -join ', then '). Restart the browsers."
