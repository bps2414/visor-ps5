<#
.SYNOPSIS
  Prepara o Meta Quest via USB para o Visor (PS5) encontrar automaticamente.

.DESCRIPTION
  1. Encontra o adb (ou baixa o Android Platform-Tools oficial automaticamente).
  2. Aguarda o Meta Quest conectado via USB e autorizado.
  3. Le modelo, serial e IP Wi-Fi do headset.
  4. Ativa o ADB por Wi-Fi (padrao porta 5555) e valida a porta na rede.
  5. Opcionalmente encontra o Visor no PS5 (porta 8744), cadastra o headset
     como vinculado e oferece abrir o app direto na TV.

.EXAMPLE
  .\visor-prep.ps1
  .\visor-prep.ps1 -Port 5555 -Ps5 192.168.1.50 -Open
#>
param(
  [int]$Port = 5555,
  [string]$Ps5 = "",
  [switch]$NoPs5,
  [switch]$Open
)

$ErrorActionPreference = "Stop"
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8

$CacheDir = Join-Path $env:LOCALAPPDATA "visor-prep"
$Ps5CacheFile = Join-Path $CacheDir "ps5-ip.txt"

function Write-Step([string]$msg) {
  Write-Host "`n==> $msg" -ForegroundColor Cyan
}

function Write-Ok([string]$msg) {
  Write-Host "  [OK] $msg" -ForegroundColor Green
}

function Write-Warn([string]$msg) {
  Write-Host "  [!] $msg" -ForegroundColor Yellow
}

function Write-Err([string]$msg) {
  Write-Host "  [ERRO] $msg" -ForegroundColor Red
}

function Find-Adb {
  $cmd = Get-Command adb -ErrorAction SilentlyContinue
  if ($cmd) { return $cmd.Source }

  $candidates = @(
    (Join-Path $PSScriptRoot "platform-tools\adb.exe"),
    (Join-Path $CacheDir "platform-tools\adb.exe"),
    (Join-Path $env:LOCALAPPDATA "Android\Sdk\platform-tools\adb.exe"),
    (Join-Path $env:USERPROFILE "platform-tools\adb.exe"),
    "C:\platform-tools\adb.exe",
    "D:\Bryan\Dev\Caches\platform-tools\adb.exe"
  )
  foreach ($p in $candidates) {
    if ($p -and (Test-Path $p)) { return $p }
  }
  return $null
}

function Install-PlatformTools {
  New-Item -ItemType Directory -Path $CacheDir -Force | Out-Null
  $zip = Join-Path $CacheDir "platform-tools.zip"
  $url = "https://dl.google.com/android/repository/platform-tools-latest-windows.zip"
  Write-Host "  Baixando Android Platform-Tools oficial do Google..." -ForegroundColor Gray
  Invoke-WebRequest -Uri $url -OutFile $zip -UseBasicParsing
  Write-Host "  Extraindo em $CacheDir..." -ForegroundColor Gray
  Expand-Archive -Path $zip -DestinationPath $CacheDir -Force
  Remove-Item $zip -Force -ErrorAction SilentlyContinue
  $adb = Join-Path $CacheDir "platform-tools\adb.exe"
  if (-not (Test-Path $adb)) { throw "Nao encontrei adb.exe apos extrair platform-tools." }
  return $adb
}

function Test-TcpPort([string]$ip, [int]$p, [int]$timeoutMs = 1500) {
  $client = New-Object System.Net.Sockets.TcpClient
  try {
    $iar = $client.BeginConnect($ip, $p, $null, $null)
    if ($iar.AsyncWaitHandle.WaitOne($timeoutMs, $false) -and $client.Connected) {
      $client.EndConnect($iar)
      return $true
    }
    return $false
  } catch {
    return $false
  } finally {
    $client.Close()
  }
}

function Test-VisorPs5([string]$ip) {
  if (-not $ip) { return $false }
  try {
    $r = Invoke-WebRequest -Uri ("http://{0}:8744/status" -f $ip) -TimeoutSec 2 -UseBasicParsing
    return ($r.Content -match "visor-ok")
  } catch {
    return $false
  }
}

function Find-VisorPs5([string]$hintIp) {
  if ($hintIp) {
    if (Test-VisorPs5 $hintIp) { return $hintIp }
    Write-Warn "PS5 em $hintIp nao respondeu na porta 8744 (o payload visor.elf foi enviado?)."
    return $null
  }
  if (Test-Path $Ps5CacheFile) {
    $cached = (Get-Content $Ps5CacheFile -ErrorAction SilentlyContinue | Select-Object -First 1).Trim()
    if ($cached -and (Test-VisorPs5 $cached)) { return $cached }
  }

  # Descobre a sub-rede local e testa a porta 8744 em paralelo (~600ms).
  $localIp = $null
  try {
    $udp = New-Object System.Net.Sockets.UdpClient
    $udp.Connect("8.8.8.8", 53)
    $localIp = $udp.Client.LocalEndPoint.Address.IPAddressToString
    $udp.Close()
  } catch {
    return $null
  }
  if (-not $localIp -or ($localIp -notmatch '^(\d+\.\d+\.\d+)\.\d+$')) { return $null }
  $prefix = $Matches[1]

  $probes = New-Object System.Collections.Generic.List[object]
  for ($i = 1; $i -le 254; $i++) {
    $ip = "$prefix.$i"
    if ($ip -eq $localIp) { continue }
    $c = New-Object System.Net.Sockets.TcpClient
    try {
      $iar = $c.BeginConnect($ip, 8744, $null, $null)
      $probes.Add([pscustomobject]@{ Ip = $ip; Client = $c; Iar = $iar })
    } catch {
      $c.Close()
    }
  }

  Start-Sleep -Milliseconds 650

  $openIps = @()
  foreach ($pr in $probes) {
    try {
      if ($pr.Iar.IsCompleted -and $pr.Client.Connected) {
        $pr.Client.EndConnect($pr.Iar)
        $openIps += $pr.Ip
      }
    } catch {}
    $pr.Client.Close()
  }

  foreach ($ip in $openIps) {
    if (Test-VisorPs5 $ip) { return $ip }
  }
  return $null
}

# ---- Inicio ---------------------------------------------------------------

Write-Host "==============================================" -ForegroundColor Magenta
Write-Host "  Visor Prep - Preparar Meta Quest para PS5" -ForegroundColor Magenta
Write-Host "==============================================" -ForegroundColor Magenta

if ($Port -lt 1 -or $Port -gt 65535) {
  Write-Err "Porta invalida: $Port (use 1..65535)."
  exit 1
}

Write-Step "1/5 Localizando ADB"
$adb = Find-Adb
if (-not $adb) {
  Write-Warn "ADB nao encontrado neste PC."
  $ans = Read-Host "  Baixar Android Platform-Tools oficial agora? [S/n]"
  if ($ans -eq "" -or $ans -match '^[sSyY]') {
    $adb = Install-PlatformTools
  } else {
    Write-Err "Instale o Android Platform-Tools (adb) e tente de novo."
    exit 1
  }
}
Write-Ok "ADB: $adb"

& $adb start-server | Out-Null

Write-Step "2/5 Aguardando Meta Quest no cabo USB"
$serial = $null
$warnedUnauth = $false
$warnedNone = $false

while (-not $serial) {
  $lines = & $adb devices 2>&1
  $usbDevice = $null
  $usbUnauth = $false

  foreach ($line in $lines) {
    if ($line -match '^([^\s]+)\s+(device|unauthorized|offline)\s*$') {
      $id = $Matches[1]
      $st = $Matches[2]
      # Ignora conexoes TCP ja existentes (ip:porta); queremos o cabo USB.
      if ($id -match ':\d+$') { continue }
      if ($st -eq "device") { $usbDevice = $id; break }
      if ($st -eq "unauthorized") { $usbUnauth = $true }
    }
  }

  if ($usbDevice) {
    $serial = $usbDevice
    break
  }
  if ($usbUnauth) {
    if (-not $warnedUnauth) {
      Write-Warn "Quest detectado, mas sem autorizacao!"
      Write-Host "      Coloque o oculos e aceite 'Permitir depuracao USB' (marque Sempre permitir)." -ForegroundColor Yellow
      $warnedUnauth = $true
    }
  } elseif (-not $warnedNone) {
    Write-Host "  Conecte o Quest ao PC com o cabo USB (Ctrl+C para cancelar)..." -ForegroundColor Gray
    $warnedNone = $true
  }
  Start-Sleep -Seconds 1
}

Write-Ok "Headset conectado: $serial"

Write-Step "3/5 Lendo dados e IP Wi-Fi do headset"
$model = (& $adb -s $serial shell getprop ro.product.model 2>$null | Out-String).Trim()
if (-not $model) { $model = "Quest" }
$realSerial = (& $adb -s $serial shell getprop ro.serialno 2>$null | Out-String).Trim()
if (-not $realSerial) { $realSerial = $serial }

$questIp = $null
$addrOut = (& $adb -s $serial shell ip -4 addr show wlan0 2>$null | Out-String)
if ($addrOut -match 'inet\s+(\d+\.\d+\.\d+\.\d+)/') {
  $questIp = $Matches[1]
}
if (-not $questIp) {
  $routeOut = (& $adb -s $serial shell ip route 2>$null | Out-String)
  if ($routeOut -match 'src\s+(\d+\.\d+\.\d+\.\d+)') {
    $questIp = $Matches[1]
  }
}

Write-Ok "Modelo: $model"
Write-Ok "Serial: $realSerial"
if (-not $questIp) {
  Write-Err "Nao consegui ler o IP Wi-Fi do Quest. Conecte o oculos no Wi-Fi (mesma rede do PS5) e rode novamente."
  exit 1
}
Write-Ok "IP Wi-Fi: $questIp"

$autoAdb = (& $adb -s $serial shell settings get global adb_wifi_enabled 2>$null | Out-String).Trim()
if ($autoAdb -eq "1") {
  Write-Host "  Info: Depuracao sem fio (Auto-ADB) tambem esta ativa neste Quest." -ForegroundColor Gray
}

Write-Step "4/5 Ativando ADB por Wi-Fi na porta $Port"
$tcpOut = (& $adb -s $serial tcpip $Port 2>&1 | Out-String).Trim()
if ($tcpOut) { Write-Host "  $tcpOut" -ForegroundColor Gray }

$reachable = $false
for ($try = 1; $try -le 4; $try++) {
  Start-Sleep -Milliseconds 1200
  if (Test-TcpPort $questIp $Port 1500) {
    $reachable = $true
    break
  }
}

if ($reachable) {
  Write-Ok "Confirmado! ${questIp}:${Port} esta acessivel na rede."
} else {
  Write-Warn "Nao consegui confirmar acesso TCP em ${questIp}:${Port} a partir deste PC."
  Write-Host "      Verifique se o PC e o Quest estao no mesmo Wi-Fi (sem isolamento de clientes)." -ForegroundColor Yellow
}

$registeredPs5 = $null
if (-not $NoPs5) {
  Write-Step "5/5 Procurando o Visor no PS5 (porta 8744)"
  $ps5Ip = Find-VisorPs5 $Ps5
  if ($ps5Ip) {
    New-Item -ItemType Directory -Path $CacheDir -Force | Out-Null
    Set-Content -Path $Ps5CacheFile -Value $ps5Ip -Encoding Ascii
    $qName = [Uri]::EscapeDataString($model)
    $qSerial = [Uri]::EscapeDataString($realSerial)
    $regUrl = "http://${ps5Ip}:8744/register?host=${questIp}&port=${Port}&name=${qName}&serial=${qSerial}&tls=0"
    try {
      Invoke-WebRequest -Uri $regUrl -TimeoutSec 3 -UseBasicParsing | Out-Null
      $registeredPs5 = $ps5Ip
      Write-Ok "Headset cadastrado no Visor do PS5 ($ps5Ip)!"
      if ($Open) {
        Invoke-WebRequest -Uri "http://${ps5Ip}:8744/" -TimeoutSec 3 -UseBasicParsing | Out-Null
        Write-Ok "Visor aberto na TV!"
      } else {
        $openAns = Read-Host "  Abrir o Visor na TV agora? [S/n]"
        if ($openAns -eq "" -or $openAns -match '^[sSyY]') {
          Invoke-WebRequest -Uri "http://${ps5Ip}:8744/" -TimeoutSec 3 -UseBasicParsing | Out-Null
          Write-Ok "Visor aberto na TV!"
        }
      }
    } catch {
      Write-Warn "Encontrei o PS5 em $ps5Ip, mas falhou ao registrar: $($_.Exception.Message)"
    }
  } else {
    Write-Host "  PS5 com Visor nao encontrado agora (tudo bem se o console estiver desligado)." -ForegroundColor Gray
    Write-Host "  Quando abrir o Visor no PS5, ele encontrara o Quest automaticamente." -ForegroundColor Gray
  }
}

Write-Host ""
Write-Host "==============================================" -ForegroundColor Green
Write-Host "  Pronto! Pode desconectar o cabo USB." -ForegroundColor Green
Write-Host "  Headset : $model" -ForegroundColor White
Write-Host "  Endereco: ${questIp}:${Port}" -ForegroundColor White
if ($registeredPs5) {
  Write-Host "  PS5     : $registeredPs5 (vinculado)" -ForegroundColor White
}
Write-Host "  Dica: na 1a vez com o PS5, coloque o oculos e marque 'Sempre permitir'." -ForegroundColor Gray
Write-Host "==============================================" -ForegroundColor Green
