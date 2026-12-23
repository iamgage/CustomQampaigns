Param (
[Parameter(Mandatory=$false, HelpMessage="Switch to create a clean compilation")][Alias("rebuild")][Switch]$clean,
[Parameter(Mandatory=$false, HelpMessage="To create a release build")][Alias("publish")][Switch]$release,
[Parameter(Mandatory=$false, HelpMessage="To create a github actions build, assumes specific Environment variables are set")][Alias("github-build")][Switch]$actions
)

# Legacy arg check
for ($i = 0; $i -le $args.Length-1; $i++) {
    if ($args[$i] -eq "--actions") { $actions = $true }
    elseif ($args[$i] -eq "--release") { $release = $true }
}

$qpmJson = Get-Content "$PSScriptRoot/qpm.json" -Raw | ConvertFrom-Json

if ($actions -eq $true) {
    $ModID = $env:module_id
    $VERSION = $env:version
    if ([string]::IsNullOrEmpty($VERSION)) {
        $VERSION = $qpmJson.info.version.replace("-Dev", "")
    }
} else {
    $ModID = $qpmJson.info.id
    $VERSION = $qpmJson.info.version.replace("-Dev", "")
    if ([string]::IsNullOrEmpty($VERSION)) {
        $VERSION = "0.0.1"
    }
    if ($release -ne $true) {
        $VERSION += "-Dev"
    }
    & qpm package edit --version $VERSION
}

Write-Output "Building mod with ModID: $ModID version: $VERSION"

if ($clean.IsPresent -and (Test-Path -Path "build")) {
    Remove-Item build -Recurse -Force
}

if (-not (Test-Path -Path "build")) {
    New-Item -Path build -ItemType Directory | Out-Null
}

Set-Location build
& cmake -G "Ninja" -DCMAKE_BUILD_TYPE="RelWithDebInfo" ../
if ($LastExitCode -ne 0) {
    $ExitCode = $LastExitCode
    Set-Location ..
    exit $ExitCode
}
& cmake --build . -j 6 -- -k 0
$ExitCode = $LastExitCode
Set-Location ..
exit $ExitCode
