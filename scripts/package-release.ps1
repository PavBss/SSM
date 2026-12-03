param(
    [string]$QtRoot = "C:\Qt\6.10.2\mingw_64",
    [string]$MinGWRoot = "C:\Qt\Tools\mingw1310_64",
    [string]$OutputPath = ""
)

$ErrorActionPreference = "Stop"
$repositoryRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$qtBin = Join-Path $QtRoot "bin"
$mingwBin = Join-Path $MinGWRoot "bin"
$cmake = Get-Command cmake -ErrorAction Stop
$ninja = Get-Command ninja -ErrorAction Stop
$qtDeploy = Join-Path $qtBin "windeployqt.exe"

foreach ($requiredPath in @($QtRoot, $qtBin, $mingwBin, $qtDeploy)) {
    if (-not (Test-Path -LiteralPath $requiredPath)) {
        throw "Required toolchain path does not exist: $requiredPath"
    }
}

if ([string]::IsNullOrWhiteSpace($OutputPath)) {
    $OutputPath = Join-Path $repositoryRoot "dist\ssm-0.1.0-win64"
} elseif (-not [System.IO.Path]::IsPathRooted($OutputPath)) {
    $OutputPath = Join-Path $repositoryRoot $OutputPath
}
$OutputPath = [System.IO.Path]::GetFullPath($OutputPath)
if (Test-Path -LiteralPath $OutputPath) {
    throw "Output path already exists; choose a fresh directory: $OutputPath"
}

$buildDirectory = Join-Path $repositoryRoot "build-release"
$env:PATH = "$mingwBin;$qtBin;$env:PATH"
& $cmake.Source -S $repositoryRoot -B $buildDirectory -G Ninja `
    "-DCMAKE_BUILD_TYPE=Release" `
    "-DCMAKE_PREFIX_PATH=$QtRoot" `
    "-DCMAKE_MAKE_PROGRAM=$($ninja.Source)"
if ($LASTEXITCODE -ne 0) { throw "Release configuration failed with exit code $LASTEXITCODE." }

& $cmake.Source --build $buildDirectory --target ssm
if ($LASTEXITCODE -ne 0) { throw "Release build failed with exit code $LASTEXITCODE." }

New-Item -ItemType Directory -Path $OutputPath | Out-Null
& $cmake.Source --install $buildDirectory --prefix $OutputPath
if ($LASTEXITCODE -ne 0) { throw "Application installation failed with exit code $LASTEXITCODE." }

$executable = Join-Path $OutputPath "ssm.exe"
& $qtDeploy --release --compiler-runtime --no-translations --include-plugins qsqlite `
    --exclude-plugins qsqlibase,qsqlmimer,qsqloci,qsqlodbc,qsqlpsql `
    --dir $OutputPath $executable
if ($LASTEXITCODE -ne 0) { throw "Qt runtime deployment failed with exit code $LASTEXITCODE." }

Copy-Item -LiteralPath (Join-Path $repositoryRoot "README.md") -Destination $OutputPath
Copy-Item -LiteralPath (Join-Path $repositoryRoot "README.en.md") -Destination $OutputPath
Copy-Item -LiteralPath (Join-Path $repositoryRoot "LICENSE") -Destination $OutputPath
$documentationDirectory = Join-Path $OutputPath "docs"
New-Item -ItemType Directory -Path $documentationDirectory | Out-Null
Copy-Item -LiteralPath (Join-Path $repositoryRoot "docs\architecture.md") -Destination $documentationDirectory
Copy-Item -LiteralPath (Join-Path $repositoryRoot "docs\benchmark.md") -Destination $documentationDirectory
Write-Output "Portable Release package created at $OutputPath"
