# sets this Windows PC up for the website filter, or undoes it. run once as administrator:
#   powershell -ExecutionPolicy Bypass -File web-filter.ps1 -Server 192.168.1.20
#   powershell -ExecutionPolicy Bypass -File web-filter.ps1 -Undo
# with -Pin <agent pin, from the server window> it also installs the guard, guard.exe from beside
# this script or -Guard <path>: a service that blocks the websites inside the browsers too
# -Fallback: the dns server used while the filter does not answer (default: the router).
# -Fallback none: then nothing opens without the server. kept when this is run again
# -Port: of the server's dashboard, for the guard
# an agent that runs as administrator does all this by itself (README "Blocked websites")
param([string]$Server,[string]$Fallback,[string]$Pin,[string]$Guard,[int]$Port=8081,[switch]$Undo)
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

$svc='ComputerInspectorGuard'
$dir=Join-Path $env:ProgramFiles 'Computer Inspector'
function Remove-Guard {
  if(Get-Service $svc -EA 0){
    Stop-Service $svc -Force                 # takes its entries out of the policies
    $null=sc.exe delete $svc
  }
  $f=Join-Path $dir 'guard.exe'
  if(Test-Path $f){
    for($i=0;$i -lt 20;$i++){ try{ Remove-Item $f -Force; break }catch{ Start-Sleep -Milliseconds 500 } }
    if(!(Get-ChildItem $dir -Force)){ Remove-Item $dir }
  }
}
function Remove-Rule { Get-DnsClientNrptRule | Where-Object Comment -eq $tag | Remove-DnsClientNrptRule -Force }
if($Undo){
  Remove-Guard                               # and the certificate of the "blocked" page with it
  Remove-Item 'HKLM:\SOFTWARE\Computer Inspector' -Recurse -EA 0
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
if($Pin){
  if(!$Guard){ $Guard=Join-Path $PSScriptRoot 'guard.exe' }
  if(!(Test-Path $Guard)){ Write-Host "guard.exe was not found at $Guard. Copy it beside this script, or give -Guard. Nothing was changed."; exit 1 }
  if($Pin -notmatch '^[0-9a-fA-F: -]{32,}$'){ Write-Host 'That is not a pin. Copy "Agent pin" from the server window. Nothing was changed.'; exit 1 }
}
$old=@(Get-DnsClientNrptRule | Where-Object { $_.Namespace -contains '.' -and $_.Comment -ne $tag })
if($old){ Write-Host 'This PC already has a DNS rule for all names, probably from the school. Nothing was changed.'; exit 1 }
# does the filter answer. asked directly: Resolve-DnsName would follow this PC's rule for all names,
# which may still lead to the server's old address
function Test-Filter {
  $q=[byte[]](0xC1,0x57,1,0,0,1,0,0,0,0,0,0,7)+[Text.Encoding]::ASCII.GetBytes('example')+[byte[]](3)+[Text.Encoding]::ASCII.GetBytes('com')+[byte[]](0,0,1,0,1)
  for($i=0;$i -lt 3;$i++){
    $u=New-Object Net.Sockets.UdpClient($ip.AddressFamily)
    try{
      $u.Client.ReceiveTimeout=3000
      $u.Connect($ip,53)
      $null=$u.Send($q,$q.Length)
      $from=New-Object Net.IPEndPoint($ip,53)
      $a=$u.Receive([ref]$from)
      if($a.Length -gt 12 -and $a[0] -eq 0xC1 -and $a[1] -eq 0x57 -and !($a[3] -band 15) -and ($a[6]*256+$a[7])){ return $true }
    }catch{}finally{ $u.Close() }
  }
  $false
}
if(!(Test-Filter)){ Write-Host "No answer from $Server. Turn the website filter on in the dashboard and let port 53 through the server's firewall. Nothing was changed."; exit 1 }
$had=@(Get-DnsClientNrptRule | Where-Object Comment -eq $tag)
if(!$Fallback -and $had -and @($had[0].NameServers).Count -eq 1){ $Fallback='none' }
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
if($Pin){
  $ErrorActionPreference='Continue'          # what it writes to stderr is not an exception
  $said=& $Guard --once --host $Server --port $Port --pin $Pin 2>&1 | Out-String
  if($LASTEXITCODE){ Write-Host "The guard was not installed: $said"; exit 1 }
  $ErrorActionPreference='Stop'
  Remove-Guard
  $null=New-Item $dir -ItemType Directory -Force
  $exe=Join-Path $dir 'guard.exe'
  Copy-Item $Guard $exe -Force
  $null=New-Service $svc -BinaryPathName "`"$exe`" --host $Server --port $Port --pin $($Pin -replace '[: ]','-')" -DisplayName 'Computer Inspector website guard' -StartupType Automatic
  $null=sc.exe failure $svc reset= 86400 actions= restart/5000/restart/5000/restart/5000
  Start-Service $svc
  Write-Host 'The guard is installed and running.'
}
Write-Host "Done: names are looked up at $($to -join ', then '). Restart the browsers."
