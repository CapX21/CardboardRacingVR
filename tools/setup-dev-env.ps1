<#
.SYNOPSIS
    Cardboard Racing VR - instalación de herramientas de desarrollo con winget.

.DESCRIPTION
    Sin -Install solo muestra el plan y qué está ya instalado.
    Con -Install ejecuta winget de forma interactiva: tú aceptas las licencias y la elevación (UAC).
    El script no acepta acuerdos en tu nombre.

.PARAMETER Install
    Ejecuta realmente las instalaciones pendientes.

.PARAMETER SkipAndroid
    No instala Android Studio ni Platform-Tools.

.PARAMETER AcceptAgreements
    Pasa --accept-package-agreements y --accept-source-agreements a winget. Úsalo solo si ya has
    decidido aceptar las licencias de los paquetes (necesario en sesiones no interactivas).

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File tools\setup-dev-env.ps1
    powershell -ExecutionPolicy Bypass -File tools\setup-dev-env.ps1 -Install
#>
[CmdletBinding()]
param(
    [switch]$Install,
    [switch]$SkipAndroid,
    [switch]$AcceptAgreements
)

$ErrorActionPreference = 'Continue'

$packages = @(
    [pscustomobject]@{ Id = 'Google.PlatformTools'; Name = 'Android Platform-Tools (adb)'; Android = $true; Extra = @() },
    [pscustomobject]@{ Id = 'Git.Git'; Name = 'Git'; Android = $false; Extra = @() },
    [pscustomobject]@{ Id = 'Kitware.CMake'; Name = 'CMake'; Android = $false; Extra = @() },
    [pscustomobject]@{ Id = 'Microsoft.VisualStudio.2022.BuildTools'; Name = 'Visual Studio Build Tools 2022 (MSVC x64 + Windows SDK)'; Android = $false;
                       Extra = @('--override', '--wait --passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended') },
    [pscustomobject]@{ Id = 'Google.AndroidStudio'; Name = 'Android Studio (incluye JDK)'; Android = $true; Extra = @() }
)

if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
    Write-Host 'winget no está disponible. Instala "App Installer" desde Microsoft Store.' -ForegroundColor Red
    exit 1
}

function Test-WingetInstalled {
    param([string]$Id)
    $out = cmd /c "winget list --id $Id --exact --source winget --disable-interactivity 2>nul"
    return [bool](@($out) -match [regex]::Escape($Id))
}

Write-Host ''
Write-Host 'Cardboard Racing VR — herramientas de desarrollo' -ForegroundColor Cyan
$pending = @()
foreach ($p in $packages) {
    if ($SkipAndroid -and $p.Android) { continue }
    if (Test-WingetInstalled $p.Id) {
        Write-Host ('  instalado   {0,-45} {1}' -f $p.Id, $p.Name) -ForegroundColor Green
    } else {
        Write-Host ('  pendiente   {0,-45} {1}' -f $p.Id, $p.Name) -ForegroundColor Yellow
        $pending += $p
    }
}

if ($pending.Count -eq 0) {
    Write-Host ''
    Write-Host 'Todo instalado. Ejecuta tools\check-environment.ps1 para verificar.' -ForegroundColor Green
    exit 0
}

if (-not $Install) {
    Write-Host ''
    Write-Host 'Modo plan: no se ha instalado nada. Vuelve a ejecutar con -Install para instalar lo pendiente.' -ForegroundColor Cyan
    exit 0
}

$failed = @()
foreach ($p in $pending) {
    Write-Host ''
    Write-Host ("==> Instalando {0} ({1})" -f $p.Name, $p.Id) -ForegroundColor Cyan
    $wingetArgs = @('install', '--id', $p.Id, '--exact', '--source', 'winget') + $p.Extra
    if ($AcceptAgreements) { $wingetArgs += @('--accept-package-agreements', '--accept-source-agreements') }
    & winget @wingetArgs
    if ($LASTEXITCODE -ne 0) {
        Write-Host ("    winget terminó con código {0}" -f $LASTEXITCODE) -ForegroundColor Red
        $failed += $p.Id
    }
}

Write-Host ''
if ($failed.Count -gt 0) {
    Write-Host ('Fallaron: ' + ($failed -join ', ')) -ForegroundColor Red
} else {
    Write-Host 'Instalación terminada.' -ForegroundColor Green
}
Write-Host 'Siguientes pasos: abre Android Studio una vez para instalar el SDK, cierra y reabre la terminal, y ejecuta tools\check-environment.ps1.' -ForegroundColor Cyan
