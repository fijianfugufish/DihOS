param(
  [Parameter(Mandatory = $true)]
  [string]$ProjectRoot,

  [Parameter(Mandatory = $true)]
  [string[]]$Source,

  [string]$OutSacx = "build\sacx\app.sacx",

  [string]$OutElfAA64 = "build\sacx\app_aa64.elf",

  [string]$OutElfX64 = "build\sacx\app_x64.elf",

  [string]$Imports = "",

  [string[]]$IncludeDir = @(),

  [string[]]$Define = @(),

  [ValidateSet("Release","Debug")]
  [string]$Config = "Release",

  [switch]$BuildX64,

  [switch]$Preemptible,
  [switch]$RebuildPacker,
  [string]$ResourceDir = "",
  [string]$ResourcePython = "py"
)

$ErrorActionPreference = "Stop"
if ($ResourceDir -and $BuildX64) { throw "Embedded resources currently require ARM64 only." }

$ProjectRoot = (Resolve-Path -LiteralPath $ProjectRoot).Path
$SourcePaths = @(
  foreach ($sourceItem in $Source) {
    $sourcePath = if ([System.IO.Path]::IsPathRooted($sourceItem)) { $sourceItem } else { Join-Path $ProjectRoot $sourceItem }
    (Resolve-Path -LiteralPath $sourcePath).Path
  }
)
if (!$SourcePaths) { throw "At least one SACX source file is required." }

$llvm = Join-Path $Env:ProgramFiles "LLVM\bin"
if (Test-Path (Join-Path $llvm "clang++.exe")) {
  $env:Path = "$llvm;$env:Path"
}

$clangxx = "clang++.exe"
$clang = "clang.exe"
$ld = "ld.lld"

$sdkInc = Join-Path $ProjectRoot "sdk\sacx\include"
$toolsDir = Join-Path $ProjectRoot "tools"
. (Join-Path $toolsDir "sacx_build_cache.ps1")
$compilerEpoch = (Get-Item -LiteralPath (Get-Command $clang).Source).LastWriteTimeUtc.Ticks.ToString() + ":" + (Get-Item -LiteralPath (Get-Command $clangxx).Source).LastWriteTimeUtc.Ticks.ToString()
$packerCpp = Join-Path $toolsDir "sacx_pack.cpp"

$buildDir = Join-Path $ProjectRoot "build\sacx"
$objDir = Join-Path $buildDir "obj"

$packerExeStable = Join-Path $buildDir "clang_cache_host.exe"
$packerExe = $packerExeStable

$objAA64 = @()
$objX64 = @()

$elfOutAA64 = if ([System.IO.Path]::IsPathRooted($OutElfAA64)) { $OutElfAA64 } else { Join-Path $ProjectRoot $OutElfAA64 }
$elfOutX64  = if ([System.IO.Path]::IsPathRooted($OutElfX64))  { $OutElfX64 }  else { Join-Path $ProjectRoot $OutElfX64 }

$sacxOut = if ([System.IO.Path]::IsPathRooted($OutSacx)) { $OutSacx } else { Join-Path $ProjectRoot $OutSacx }
$objStem = [System.IO.Path]::GetFileNameWithoutExtension($sacxOut)

function Get-SourceObjectKey([string]$SourcePath) {
  $sha = [System.Security.Cryptography.SHA256]::Create()
  try {
    $signature = $SourcePath.ToLowerInvariant() + "|" + $Config + "|" + ($IncludeDir -join ";") + "|" + ($Define -join ";") + "|preemptible=" + $Preemptible + "|coverage=trace-pc,bb,no-prune-v1|dependencies=v2|compiler=" + $compilerEpoch
    $bytes = [System.Text.Encoding]::UTF8.GetBytes($signature)
    return (($sha.ComputeHash($bytes)[0..5] | ForEach-Object { $_.ToString("x2") }) -join "")
  } finally {
    $sha.Dispose()
  }
}

New-Item -Force -ItemType Directory -Path $buildDir,$objDir | Out-Null
New-Item -Force -ItemType Directory -Path ([System.IO.Path]::GetDirectoryName($elfOutAA64)),([System.IO.Path]::GetDirectoryName($elfOutX64)),([System.IO.Path]::GetDirectoryName($sacxOut)) | Out-Null

$opt = if ($Config -eq "Release") { "-O2" } else { "-O0" }
$extraIncludes = @(
  foreach ($includeItem in $IncludeDir) {
    $includePath = if ([System.IO.Path]::IsPathRooted($includeItem)) { $includeItem } else { Join-Path $ProjectRoot $includeItem }
    "-I"
    (Resolve-Path -LiteralPath $includePath).Path
  }
)
$extraDefines = @(
  foreach ($defineItem in $Define) { "-D$defineItem" }
)

Write-Host "== Compile AA64 objects ==" -ForegroundColor Cyan
for ($i = 0; $i -lt $SourcePaths.Count; ++$i)
{
  $baseName = [System.IO.Path]::GetFileNameWithoutExtension($SourcePaths[$i])
  $sourceKey = Get-SourceObjectKey $SourcePaths[$i]
  $obj = Join-Path $objDir ("{0}_aa64_{1}_{2}.o" -f $objStem, $sourceKey, $baseName)
  if (Test-SacxObjectFresh $obj $SourcePaths[$i]) {
    $objAA64 += $obj
    continue
  }
  $isC = [System.IO.Path]::GetExtension($SourcePaths[$i]).ToLowerInvariant() -eq ".c"
  $compiler = if ($isC) { $clang } else { $clangxx }
  $language = if ($isC) { "-std=c11" } else { "-std=c++17" }
  $sourceIncludes = @()
  foreach ($includeItem in $IncludeDir) {
    $includePath = if ([System.IO.Path]::IsPathRooted($includeItem)) { $includeItem } else { Join-Path $ProjectRoot $includeItem }
    $includePath = (Resolve-Path -LiteralPath $includePath).Path
    if ($SourcePaths[$i].StartsWith($includePath + [System.IO.Path]::DirectorySeparatorChar, [System.StringComparison]::OrdinalIgnoreCase)) {
      $sourceIncludes += @("-I", $includePath)
    }
  }
  $checkpointFlags = @()
  if ($Preemptible -and $baseName -notin @('scheduling','profiling','runtime','heap','netsurf_libc','setjmp')) { $checkpointFlags=@('-fsanitize-coverage=trace-pc,bb,no-prune') }
  & $compiler `
    $checkpointFlags `
    "-target" "aarch64-unknown-none-elf" `
    "-ffreestanding" "-fno-builtin" "-fno-stack-protector" `
    "-fPIE" $language `
    $(if (!$isC) { "-fno-exceptions" }) $(if (!$isC) { "-fno-rtti" }) `
    $opt "-g" "-MMD" "-MF" ($obj+".d") `
    "-I" $sdkInc $sourceIncludes $extraIncludes $extraDefines `
    "-c" $SourcePaths[$i] "-o" $obj
  if ($LASTEXITCODE) { throw "AA64 clang++ failed on $($SourcePaths[$i])" }
  $objAA64 += $obj
}

Write-Host "== Link AA64 ELF ==" -ForegroundColor Cyan
if (Test-Path -LiteralPath $elfOutAA64) {
  Remove-Item -LiteralPath $elfOutAA64 -Force
}
$rspAA64 = Join-Path $buildDir ("sacx_link_{0}_aa64.rsp" -f $objStem)
$rspAA64Lines = @("-pie", "-nostdlib", "-e", "sacx_main", "-o", ('"' + $elfOutAA64 + '"')) + @($objAA64 | ForEach-Object { '"' + $_ + '"' })
Set-Content -LiteralPath $rspAA64 -Value $rspAA64Lines -Encoding Ascii
& $ld "@$rspAA64"
if ($LASTEXITCODE) { throw "AA64 ld.lld failed" }

if ($BuildX64)
{
  Write-Host "== Compile x64 objects ==" -ForegroundColor Cyan
  for ($i = 0; $i -lt $SourcePaths.Count; ++$i)
  {
    $baseName = [System.IO.Path]::GetFileNameWithoutExtension($SourcePaths[$i])
    $sourceKey = Get-SourceObjectKey $SourcePaths[$i]
    $obj = Join-Path $objDir ("{0}_x64_{1}_{2}.o" -f $objStem, $sourceKey, $baseName)
    if (Test-SacxObjectFresh $obj $SourcePaths[$i]) {
      $objX64 += $obj
      continue
    }
    $isC = [System.IO.Path]::GetExtension($SourcePaths[$i]).ToLowerInvariant() -eq ".c"
    $compiler = if ($isC) { $clang } else { $clangxx }
    $language = if ($isC) { "-std=c11" } else { "-std=c++17" }
    $sourceIncludes = @()
    foreach ($includeItem in $IncludeDir) {
      $includePath = if ([System.IO.Path]::IsPathRooted($includeItem)) { $includeItem } else { Join-Path $ProjectRoot $includeItem }
      $includePath = (Resolve-Path -LiteralPath $includePath).Path
      if ($SourcePaths[$i].StartsWith($includePath + [System.IO.Path]::DirectorySeparatorChar, [System.StringComparison]::OrdinalIgnoreCase)) {
        $sourceIncludes += @("-I", $includePath)
      }
    }
    $checkpointFlags = @()
    if ($Preemptible -and $baseName -notin @('scheduling','profiling','runtime','heap','netsurf_libc','setjmp')) { $checkpointFlags=@('-fsanitize-coverage=trace-pc,bb,no-prune') }
    & $compiler `
      $checkpointFlags `
      "-target" "x86_64-unknown-none-elf" `
      "-ffreestanding" "-fno-builtin" "-fno-stack-protector" `
      "-fPIE" $language `
      $(if (!$isC) { "-fno-exceptions" }) $(if (!$isC) { "-fno-rtti" }) `
      $opt "-g" "-MMD" "-MF" ($obj+".d") `
      "-I" $sdkInc $sourceIncludes $extraIncludes $extraDefines `
      "-c" $SourcePaths[$i] "-o" $obj
    if ($LASTEXITCODE) { throw "x64 clang++ failed on $($SourcePaths[$i])" }
    $objX64 += $obj
  }

  Write-Host "== Link x64 ELF ==" -ForegroundColor Cyan
  if (Test-Path -LiteralPath $elfOutX64) {
    Remove-Item -LiteralPath $elfOutX64 -Force
  }
  $rspX64 = Join-Path $buildDir ("sacx_link_{0}_x64.rsp" -f $objStem)
  $rspX64Lines = @("-pie", "-nostdlib", "-e", "sacx_main", "-o", ('"' + $elfOutX64 + '"')) + @($objX64 | ForEach-Object { '"' + $_ + '"' })
  Set-Content -LiteralPath $rspX64 -Value $rspX64Lines -Encoding Ascii
  & $ld "@$rspX64"
  if ($LASTEXITCODE) { throw "x64 ld.lld failed" }
}

Write-Host "== Build sacx packer ==" -ForegroundColor Cyan
$needsPackerBuild = $RebuildPacker.IsPresent -or !(Test-Path $packerExeStable)

if ($needsPackerBuild)
{
  & $clangxx "-std=c++17" "-O2" "-static" $packerCpp "-o" $packerExeStable

  if ($LASTEXITCODE)
  {
    if (Test-Path $packerExeStable)
    {
      Write-Warning "Could not rebuild sacx packer; using existing binary."
    }
    else
    {
      throw "failed to build sacx packer"
    }
  }
}

Write-Host "== Pack .sacx ==" -ForegroundColor Cyan

$packerArgs = @(
  "--aa64", $elfOutAA64
)

if ($BuildX64)
{
  $packerArgs += @("--x64", $elfOutX64)
}

$baseOut = if ($ResourceDir) { "$sacxOut.base" } else { $sacxOut }
$packerArgs += @("-o", $baseOut)

if ($Imports -and $Imports.Trim().Length -gt 0)
{
  $importsPath = if ([System.IO.Path]::IsPathRooted($Imports)) { $Imports } else { Join-Path $ProjectRoot $Imports }
  $importsPath = (Resolve-Path -LiteralPath $importsPath).Path

  $packerArgs += @(
    "--imports", $importsPath
  )
}

& $packerExe @packerArgs
if ($LASTEXITCODE) { throw "sacx packer failed" }
if ($ResourceDir) {
  if (![IO.Path]::IsPathRooted($ResourceDir)) { $ResourceDir = Join-Path $ProjectRoot $ResourceDir }
  & $ResourcePython (Join-Path $toolsDir 'sacx_resources.py') $baseOut $ResourceDir $sacxOut
  if ($LASTEXITCODE) { throw "SACX resource packaging failed" }
}

Write-Host "Built SACX app:" -ForegroundColor Green
Write-Host "  AA64 ELF : $elfOutAA64"

if ($BuildX64)
{
  Write-Host "  x64 ELF  : $elfOutX64"
}

Write-Host "  SACX     : $sacxOut"
