<#
.SYNOPSIS
    Cardboard Racing VR - verificación del entorno (solo lectura).

.DESCRIPTION
    Comprueba sistema, GPU/NVENC, SteamVR y sus drivers, juegos, herramientas de compilación,
    adb, teléfono conectado y puertos del protocolo. No modifica nada del sistema.

.PARAMETER JsonOut
    Ruta opcional donde guardar los resultados en JSON.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File tools\check-environment.ps1
#>
[CmdletBinding()]
param(
    [string]$JsonOut
)

$ErrorActionPreference = 'Continue'
$script:Results = New-Object System.Collections.Generic.List[object]

function Add-Check {
    param(
        [Parameter(Mandatory)][string]$Area,
        [Parameter(Mandatory)][string]$Item,
        [Parameter(Mandatory)][ValidateSet('OK', 'AVISO', 'FALTA', 'INFO')][string]$Estado,
        [string]$Detalle = ''
    )
    $script:Results.Add([pscustomobject]@{ Area = $Area; Item = $Item; Estado = $Estado; Detalle = $Detalle })
}

# Busca un ejecutable en PATH (ignorando los alias de WindowsApps) o en rutas conocidas.
function Find-Executable {
    param([string]$Name, [string[]]$Candidates = @())
    $cmd = Get-Command $Name -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($cmd -and $cmd.Source -notlike '*\WindowsApps\*') { return $cmd.Source }
    # Paquetes "portables" de winget: accesibles aunque esta terminal aún no tenga el PATH actualizado.
    $Candidates = @($Candidates) + @((Join-Path $env:LOCALAPPDATA "Microsoft\WinGet\Links\$Name.exe"))
    foreach ($p in $Candidates) {
        if ($p -and (Test-Path -LiteralPath $p)) { return (Resolve-Path -LiteralPath $p).Path }
    }
    return $null
}

# Ejecuta un programa nativo vía cmd para que su stderr no se convierta en errores de PowerShell 5.1.
function Invoke-Native {
    param([string]$Exe, [string]$Arguments)
    $out = cmd /c "`"$Exe`" $Arguments 2>nul"
    return @($out)
}

$protocolPorts = [ordered]@{ 'control' = 47700; 'tracking' = 47701; 'vídeo' = 47702; 'descubrimiento' = 47710 }

# --------------------------------------------------------------------------------------------
# 1. Sistema
# --------------------------------------------------------------------------------------------
try {
    $os = Get-CimInstance Win32_OperatingSystem
    $estado = 'OK'
    if ([int]$os.BuildNumber -lt 22000) { $estado = 'AVISO' }
    Add-Check 'Sistema' 'Windows' $estado ("{0} (build {1})" -f $os.Caption.Trim(), $os.BuildNumber)
    $cpu = (Get-CimInstance Win32_Processor | Select-Object -First 1).Name.Trim()
    $ram = [math]::Round((Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory / 1GB, 1)
    Add-Check 'Sistema' 'CPU / RAM' 'INFO' ("{0} / {1} GB" -f $cpu, $ram)
} catch {
    Add-Check 'Sistema' 'Windows' 'AVISO' $_.Exception.Message
}

# --------------------------------------------------------------------------------------------
# 2. GPU y NVENC
# --------------------------------------------------------------------------------------------
$gpus = @(Get-CimInstance Win32_VideoController)
$nvidia = @($gpus | Where-Object { $_.Name -match 'NVIDIA' })
$otherGpus = @($gpus | Where-Object { $_.Name -notmatch 'NVIDIA' -and $_.Name -notmatch 'Basic Display|Remote|Virtual|Parsec|Indirect' })

if ($nvidia.Count -gt 0) {
    Add-Check 'GPU' 'GPU NVIDIA' 'OK' ((@($nvidia | ForEach-Object { $_.Name })) -join ', ')
} else {
    Add-Check 'GPU' 'GPU NVIDIA' 'FALTA' 'NVENC requiere una GPU NVIDIA'
}
if ($nvidia.Count -gt 0 -and $otherGpus.Count -gt 0) {
    Add-Check 'GPU' 'Gráficos híbridos' 'AVISO' ("También hay: {0}. SteamVR y el juego deben usar la NVIDIA (MUX solo dGPU o 'Alto rendimiento' en Gráficos de Windows)." -f ((@($otherGpus | ForEach-Object { $_.Name })) -join ', '))
}

$smi = Find-Executable 'nvidia-smi' @("$env:SystemRoot\System32\nvidia-smi.exe")
if ($smi) {
    $line = Invoke-Native $smi '--query-gpu=name,driver_version,memory.total,temperature.gpu --format=csv,noheader' | Select-Object -First 1
    if ($line) { Add-Check 'GPU' 'nvidia-smi' 'OK' ("{0}  (nombre, driver, VRAM, °C)" -f $line.Trim()) }
} elseif ($nvidia.Count -gt 0) {
    Add-Check 'GPU' 'nvidia-smi' 'AVISO' 'No encontrado; no se puede leer versión de driver ni temperatura'
}

$nvenc = Join-Path $env:SystemRoot 'System32\nvEncodeAPI64.dll'
if (Test-Path -LiteralPath $nvenc) { Add-Check 'GPU' 'NVENC (nvEncodeAPI64.dll)' 'OK' $nvenc }
else { Add-Check 'GPU' 'NVENC (nvEncodeAPI64.dll)' 'FALTA' 'Instala o actualiza el driver NVIDIA' }

$nvmlCandidates = @((Join-Path $env:SystemRoot 'System32\nvml.dll'), "$env:ProgramFiles\NVIDIA Corporation\NVSMI\nvml.dll")
$nvml = $nvmlCandidates | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
if ($nvml) { Add-Check 'GPU' 'NVML (temperatura GPU)' 'OK' $nvml }
else { Add-Check 'GPU' 'NVML (temperatura GPU)' 'AVISO' 'nvml.dll no encontrado; la app no podrá mostrar la temperatura de la GPU' }

# --------------------------------------------------------------------------------------------
# 3. Steam, SteamVR y drivers VR
# --------------------------------------------------------------------------------------------
$steamPath = $null
try { $steamPath = (Get-ItemProperty -Path 'HKCU:\Software\Valve\Steam' -ErrorAction Stop).SteamPath } catch { }
$libraries = @()
if ($steamPath) {
    $steamPath = ($steamPath -replace '/', '\')
    Add-Check 'SteamVR' 'Steam' 'OK' $steamPath
    $libraries += (Join-Path $steamPath 'steamapps')
    $vdf = Join-Path $steamPath 'steamapps\libraryfolders.vdf'
    if (Test-Path -LiteralPath $vdf) {
        foreach ($m in [regex]::Matches((Get-Content -LiteralPath $vdf -Raw), '"path"\s+"([^"]+)"')) {
            $lib = Join-Path ($m.Groups[1].Value -replace '\\\\', '\') 'steamapps'
            if ($libraries -notcontains $lib) { $libraries += $lib }
        }
    }
} else {
    Add-Check 'SteamVR' 'Steam' 'FALTA' 'No se encontró la instalación de Steam'
}

function Find-SteamApp {
    param([int]$AppId)
    foreach ($lib in $libraries) {
        $manifest = Join-Path $lib "appmanifest_$AppId.acf"
        if (Test-Path -LiteralPath $manifest) {
            $text = Get-Content -LiteralPath $manifest -Raw
            $dir = [regex]::Match($text, '"installdir"\s+"([^"]+)"').Groups[1].Value
            $build = [regex]::Match($text, '"buildid"\s+"([^"]+)"').Groups[1].Value
            return [pscustomobject]@{ Path = (Join-Path $lib "common\$dir"); BuildId = $build }
        }
    }
    return $null
}

$steamvr = Find-SteamApp 250820
$vrSettings = $null
if ($steamvr) {
    $settingsFile = $null
    if ($steamPath) { $settingsFile = Join-Path $steamPath 'config\steamvr.vrsettings' }
    if ($settingsFile -and (Test-Path -LiteralPath $settingsFile)) {
        try { $vrSettings = Get-Content -LiteralPath $settingsFile -Raw | ConvertFrom-Json } catch { }
    }
    $ver = ''
    if ($vrSettings -and $vrSettings.steamvr -and $vrSettings.steamvr.lastVersionNotice) { $ver = " (última versión notificada: $($vrSettings.steamvr.lastVersionNotice))" }
    Add-Check 'SteamVR' 'SteamVR' 'OK' ("{0}, build {1}{2}" -f $steamvr.Path, $steamvr.BuildId, $ver)
} else {
    Add-Check 'SteamVR' 'SteamVR' 'FALTA' 'Instala SteamVR desde Steam (app 250820)'
}

if ($vrSettings -and $vrSettings.steamvr) {
    $sv = $vrSettings.steamvr
    if ($sv.supersampleManualOverride -eq $true -and $sv.supersampleScale -and [double]$sv.supersampleScale -ne 1.0) {
        Add-Check 'SteamVR' 'Supersampling manual' 'AVISO' ("Forzado a {0:P0}. Debe volver a 100 % para Cardboard Racing VR." -f [double]$sv.supersampleScale)
    }
    if ($sv.forcedDriver) { Add-Check 'SteamVR' 'forcedDriver' 'INFO' $sv.forcedDriver }
    if ($sv.activateMultipleDrivers -eq $true) { Add-Check 'SteamVR' 'activateMultipleDrivers' 'INFO' 'true' }
}

# Drivers de terceros: carpetas desconocidas en SteamVR\drivers + external_drivers registrados.
$builtinDrivers = @('deckard', 'frame_controller', 'frame_hmd', 'gamepad', 'htc', 'indexcontroller', 'indexhmd',
                    'lighthouse', 'null', 'oculus', 'oculus_legacy', 'prism', 'tundra_labs', 'vrlink')
$thirdParty = @()
if ($steamvr) {
    $driversDir = Join-Path $steamvr.Path 'drivers'
    if (Test-Path -LiteralPath $driversDir) {
        $thirdParty += @(Get-ChildItem -LiteralPath $driversDir -Directory | Where-Object { $builtinDrivers -notcontains $_.Name } | ForEach-Object { "$($_.Name) (en SteamVR\drivers)" })
    }
}
$vrpath = Join-Path $env:LOCALAPPDATA 'openvr\openvrpaths.vrpath'
if (Test-Path -LiteralPath $vrpath) {
    try {
        $paths = Get-Content -LiteralPath $vrpath -Raw | ConvertFrom-Json
        if ($paths.external_drivers) { $thirdParty += @($paths.external_drivers | ForEach-Object { "$_ (registrado)" }) }
    } catch { }
}
$ours = @($thirdParty | Where-Object { $_ -match 'cardboardracing' })
$others = @($thirdParty | Where-Object { $_ -notmatch 'cardboardracing' })
if ($others.Count -gt 0) {
    Add-Check 'SteamVR' 'Otros drivers VR' 'AVISO' ("Pueden competir con nuestro HMD: {0}" -f ($others -join '; '))
}
if ($vrSettings) {
    $sections = @($vrSettings.PSObject.Properties.Name | Where-Object { $_ -like 'driver_*' })
    if ($sections.Count -gt 0) { Add-Check 'SteamVR' 'Secciones driver_* en vrsettings' 'INFO' ($sections -join ', ') }
}
if ($ours.Count -gt 0) { Add-Check 'SteamVR' 'Driver cardboardracing' 'OK' ($ours -join '; ') }
else { Add-Check 'SteamVR' 'Driver cardboardracing' 'INFO' 'Aún no instalado (Fase 5)' }

# --------------------------------------------------------------------------------------------
# 4. Simuladores
# --------------------------------------------------------------------------------------------
$ac = Find-SteamApp 244210
if ($ac) { Add-Check 'Juegos' 'Assetto Corsa' 'OK' $ac.Path } else { Add-Check 'Juegos' 'Assetto Corsa' 'AVISO' 'No instalado (prioridad 1)' }
$acc = Find-SteamApp 805550
if ($acc) { Add-Check 'Juegos' 'Assetto Corsa Competizione' 'OK' $acc.Path } else { Add-Check 'Juegos' 'Assetto Corsa Competizione' 'INFO' 'No instalado (prioridad 2, Fase 7)' }

# --------------------------------------------------------------------------------------------
# 5. Herramientas de compilación
# --------------------------------------------------------------------------------------------
$git = Find-Executable 'git' @("$env:ProgramFiles\Git\cmd\git.exe")
if ($git) { Add-Check 'Herramientas' 'Git' 'OK' ((Invoke-Native $git '--version') -join ' ') } else { Add-Check 'Herramientas' 'Git' 'FALTA' 'winget install --id Git.Git' }

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsPath = $null
if (Test-Path -LiteralPath $vswhere) {
    $vsPath = Invoke-Native $vswhere '-latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath' | Select-Object -First 1
}
if ($vsPath) {
    $vsVer = Invoke-Native $vswhere '-latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property catalog_productDisplayVersion' | Select-Object -First 1
    Add-Check 'Herramientas' 'MSVC (C++ x64)' 'OK' ("{0} ({1})" -f $vsPath, $vsVer)
} else {
    Add-Check 'Herramientas' 'MSVC (C++ x64)' 'FALTA' 'Visual Studio Build Tools con la carga "Desarrollo para el escritorio con C++"'
}

$cmakeCandidates = @("$env:ProgramFiles\CMake\bin\cmake.exe")
if ($vsPath) { $cmakeCandidates += (Join-Path $vsPath 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe') }
$cmake = Find-Executable 'cmake' $cmakeCandidates
if ($cmake) { Add-Check 'Herramientas' 'CMake' 'OK' ((Invoke-Native $cmake '--version' | Select-Object -First 1)) } else { Add-Check 'Herramientas' 'CMake' 'FALTA' 'winget install --id Kitware.CMake' }

$kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\Include'
if (Test-Path -LiteralPath $kits) {
    $sdks = @(Get-ChildItem -LiteralPath $kits -Directory | Where-Object { $_.Name -match '^10\.' } | Sort-Object Name | ForEach-Object { $_.Name })
    if ($sdks.Count -gt 0) { Add-Check 'Herramientas' 'Windows SDK' 'OK' ($sdks[-1]) } else { Add-Check 'Herramientas' 'Windows SDK' 'FALTA' 'Se instala con la carga C++ de Visual Studio' }
} else {
    Add-Check 'Herramientas' 'Windows SDK' 'FALTA' 'Se instala con la carga C++ de Visual Studio'
}

$studio = "$env:ProgramFiles\Android\Android Studio\bin\studio64.exe"
if (Test-Path -LiteralPath $studio) { Add-Check 'Herramientas' 'Android Studio' 'OK' $studio } else { Add-Check 'Herramientas' 'Android Studio' 'FALTA' 'winget install --id Google.AndroidStudio' }

$javaCandidates = @("$env:ProgramFiles\Android\Android Studio\jbr\bin\java.exe")
if ($env:JAVA_HOME) { $javaCandidates = @((Join-Path $env:JAVA_HOME 'bin\java.exe')) + $javaCandidates }
$java = Find-Executable 'java' $javaCandidates
if ($java) {
    Add-Check 'Herramientas' 'JDK' 'OK' $java
} else {
    Add-Check 'Herramientas' 'JDK' 'FALTA' 'Android Studio incluye uno (jbr)'
}

$sdkRoot = $null
foreach ($c in @($env:ANDROID_HOME, $env:ANDROID_SDK_ROOT, "$env:LOCALAPPDATA\Android\Sdk")) {
    if ($c -and (Test-Path -LiteralPath $c)) { $sdkRoot = $c; break }
}
if ($sdkRoot) {
    $platforms = @()
    if (Test-Path -LiteralPath (Join-Path $sdkRoot 'platforms')) { $platforms = @(Get-ChildItem -LiteralPath (Join-Path $sdkRoot 'platforms') -Directory | ForEach-Object { $_.Name }) }
    Add-Check 'Herramientas' 'Android SDK' 'OK' ("{0} (plataformas: {1})" -f $sdkRoot, ($platforms -join ', '))
} else {
    Add-Check 'Herramientas' 'Android SDK' 'FALTA' 'Se instala al abrir Android Studio por primera vez'
}

$adbCandidates = @("$env:LOCALAPPDATA\Microsoft\WinGet\Links\adb.exe")
if ($sdkRoot) { $adbCandidates = @((Join-Path $sdkRoot 'platform-tools\adb.exe')) + $adbCandidates }
$wingetPkgs = Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Packages'
if (Test-Path -LiteralPath $wingetPkgs) {
    $adbCandidates += @(Get-ChildItem -LiteralPath $wingetPkgs -Directory -Filter 'Google.PlatformTools*' | ForEach-Object { Join-Path $_.FullName 'platform-tools\adb.exe' })
}
$adb = Find-Executable 'adb' $adbCandidates
if ($adb) { Add-Check 'Herramientas' 'adb' 'OK' ("{0} — {1}" -f $adb, ((Invoke-Native $adb 'version' | Select-Object -First 1))) } else { Add-Check 'Herramientas' 'adb' 'FALTA' 'winget install --id Google.PlatformTools (o Android Studio → SDK Platform-Tools)' }

# --------------------------------------------------------------------------------------------
# 6. Teléfono
# --------------------------------------------------------------------------------------------
$s24Models = @{ 'SM_S921' = 'Galaxy S24'; 'SM_S926' = 'Galaxy S24+'; 'SM_S928' = 'Galaxy S24 Ultra'; 'SM_S721' = 'Galaxy S24 FE' }
$phoneFound = $false
if ($adb) {
    $lines = @(Invoke-Native $adb 'devices -l' | Select-Object -Skip 1 | Where-Object { $_.Trim() -ne '' -and $_ -notmatch '^\*' })
    foreach ($l in $lines) {
        $phoneFound = $true
        $parts = $l -split '\s+'
        $serial = $parts[0]; $state = $parts[1]
        $model = ([regex]::Match($l, 'model:(\S+)')).Groups[1].Value
        $friendly = ''
        foreach ($k in $s24Models.Keys) { if ($model -like "$k*") { $friendly = " = $($s24Models[$k])" } }
        switch ($state) {
            'device'       { Add-Check 'Teléfono' "adb: $serial" 'OK' ("modelo {0}{1}" -f $model, $friendly) }
            'unauthorized' { Add-Check 'Teléfono' "adb: $serial" 'AVISO' 'Acepta la huella RSA en el teléfono (depuración USB)' }
            default        { Add-Check 'Teléfono' "adb: $serial" 'AVISO' "estado '$state'" }
        }
    }
}
if (-not $phoneFound) {
    $samsung = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match 'VID_04E8' })
    if ($samsung.Count -gt 0) {
        $wpd = @($samsung | Where-Object { $_.Class -eq 'WPD' } | ForEach-Object { $_.FriendlyName })
        $hasAdbIface = @($samsung | Where-Object { $_.FriendlyName -match 'ADB' }).Count -gt 0
        $detail = 'Dispositivo Samsung presente por USB'
        if ($wpd.Count -gt 0) { $detail += " (nombre: $($wpd -join ', '))" }
        if ($hasAdbIface) { $detail += '; interfaz ADB presente = depuración USB activada' }
        else { $detail += '; sin interfaz ADB: activa la depuración USB' }
        if (-not $adb) { $detail += '. Falta adb en el PC para confirmar el modelo' }
        Add-Check 'Teléfono' 'USB' 'AVISO' $detail
    } else {
        Add-Check 'Teléfono' 'USB' 'INFO' 'No se detecta ningún teléfono Samsung conectado por USB'
    }
}

# --------------------------------------------------------------------------------------------
# 7. Red y puertos
# --------------------------------------------------------------------------------------------
foreach ($a in @(Get-NetAdapter -ErrorAction SilentlyContinue | Where-Object { $_.Status -eq 'Up' })) {
    $kind = 'Red'
    if ($a.InterfaceDescription -match 'Wi-?Fi|Wireless|802\.11') { $kind = 'Wi-Fi' }
    elseif ($a.InterfaceDescription -match 'Remote NDIS|NCM|Android|SAMSUNG') { $kind = 'Anclaje USB' }
    Add-Check 'Red' "$kind activo" 'INFO' ("{0} — {1} ({2})" -f $a.Name, $a.InterfaceDescription, $a.LinkSpeed)
}
foreach ($name in $protocolPorts.Keys) {
    $port = $protocolPorts[$name]
    $tcp = @(Get-NetTCPConnection -LocalPort $port -State Listen -ErrorAction SilentlyContinue)
    $udp = @(Get-NetUDPEndpoint -LocalPort $port -ErrorAction SilentlyContinue)
    $owners = @(@($tcp) + @($udp) | ForEach-Object { $_.OwningProcess } | Select-Object -Unique)
    if ($owners.Count -gt 0) {
        $procs = @($owners | ForEach-Object { (Get-Process -Id $_ -ErrorAction SilentlyContinue).ProcessName }) -join ', '
        Add-Check 'Red' "Puerto $port ($name)" 'AVISO' "En uso por: $procs"
    } else {
        Add-Check 'Red' "Puerto $port ($name)" 'OK' 'Libre'
    }
}

# --------------------------------------------------------------------------------------------
# Informe
# --------------------------------------------------------------------------------------------
$colors = @{ 'OK' = 'Green'; 'AVISO' = 'Yellow'; 'FALTA' = 'Red'; 'INFO' = 'Gray' }
Write-Host ''
Write-Host 'Cardboard Racing VR — verificación del entorno' -ForegroundColor Cyan
Write-Host ('Fecha: {0:yyyy-MM-dd HH:mm}' -f (Get-Date)) -ForegroundColor DarkGray
foreach ($area in @('Sistema', 'GPU', 'SteamVR', 'Juegos', 'Herramientas', 'Teléfono', 'Red')) {
    $rows = @($script:Results | Where-Object { $_.Area -eq $area })
    if ($rows.Count -eq 0) { continue }
    Write-Host ''
    Write-Host "[$area]" -ForegroundColor Cyan
    foreach ($r in $rows) {
        Write-Host ('  {0,-6}' -f $r.Estado) -ForegroundColor $colors[$r.Estado] -NoNewline
        Write-Host (' {0,-32} {1}' -f $r.Item, $r.Detalle)
    }
}
$summary = $script:Results | Group-Object Estado | ForEach-Object { '{0}: {1}' -f $_.Name, $_.Count }
Write-Host ''
Write-Host ('Resumen -> ' + ($summary -join ' | ')) -ForegroundColor Cyan

if ($JsonOut) {
    $script:Results | ConvertTo-Json -Depth 3 | Out-File -LiteralPath $JsonOut -Encoding utf8
    Write-Host "Resultados guardados en $JsonOut" -ForegroundColor DarkGray
}
exit 0
