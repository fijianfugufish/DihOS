param(
  [Parameter(Mandatory = $true)]
  [string]$ProjectRoot,

  [string]$BootEntry   = "EfiMain",
  [string]$Stage2Entry = "EfiMain",

  [string]$BootOut       = "build\BOOTAA64.EFI",
  [string]$BootX64Out    = "build\BOOTX64.EFI",
  [string]$Stage2Out     = "build\STAGE2.EFI",
  [string]$Stage2X64Out  = "build\STAGE2X64.EFI",
  [string]$KernelOut     = "",
  [string]$KernelAa64Out = "OS\aa64\KERNEL.ELF",
  [string]$KernelX64Out  = "OS\x64\KERNEL.ELF",

  [ValidateSet("Release","Debug")]
  [string]$Config = "Release",

  [switch]$ArmOnly,
  [switch]$DeployUsb,
  [switch]$DeployHyperV,
  [string]$VMName = "DihOS",
  [string]$VhdPath = "C:\ProgramData\Microsoft\Windows\Virtual Hard Disks\DihOS.vhdx",
  [string]$AssetSource = "",

  # Crash maps are useful for symbolised panic reports but expensive to
  # regenerate.  Opt in when investigating a crash; normal builds remove any
  # stale deployed map so it cannot describe the wrong kernel.
  [switch]$KernelOnly,
  [switch]$CrashMap,
  [string]$Subsystem = "",
  [ValidateSet('process-report')][string]$Module,
  [string]$ModuleKey = ""
)

$ErrorActionPreference = "Stop"

# LLVM
$llvm = Join-Path $Env:ProgramFiles 'LLVM\bin'
if (Test-Path (Join-Path $llvm 'clang.exe')) { $env:Path = "$llvm;$env:Path" }
$clang = "clang.exe"
$lld   = "lld-link.exe"
$ldelf = "ld.lld"

# Dirs
$ProjectRoot = (Resolve-Path -LiteralPath $ProjectRoot).Path
$BuildDir = Join-Path $ProjectRoot "build"
New-Item -Force -ItemType Directory -Path $BuildDir | Out-Null
try {
  $buildLock = [IO.File]::Open((Join-Path $BuildDir 'dihos-build.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
} catch [IO.IOException] {
  throw 'Another DiHOS build holds the workspace build lock. Retry after it finishes.'
}
try {
$ModuleArtifact = Join-Path $ProjectRoot 'OS\aa64\Modules\process-report.kmod'
$ModuleBuilder = Join-Path $ProjectRoot 'tools\build_kernel_module.ps1'
if ($Module) {
  if (!$ModuleKey -or $Subsystem -or $DeployUsb -or $DeployHyperV) {
    throw 'Use -Module process-report with -ModuleKey and copy the module to the boot volume.'
  }
  & $ModuleBuilder -KeyPath $ModuleKey -Config $Config -Output $ModuleArtifact
  return
}
if ($Subsystem -and ($ModuleKey -or $CrashMap -or $DeployUsb -or $DeployHyperV)) {
  throw '-Subsystem compiles objects only. Use a separate command to link, package, or deploy.'
}
$ObjBootAA64 = Join-Path $BuildDir "obj_boot_aa64"
$ObjBootX64  = Join-Path $BuildDir "obj_boot_x64"
$ObjS2AA64   = Join-Path $BuildDir "obj_stage2_aa64"
$ObjS2X64    = Join-Path $BuildDir "obj_stage2_x64"
$ObjKAA64 = Join-Path $BuildDir "obj_kernel_aa64\$Config"
$ObjKX64  = Join-Path $BuildDir "obj_kernel_x64\$Config"
New-Item -Force -ItemType Directory -Path $BuildDir,$ObjBootAA64,$ObjBootX64,$ObjS2AA64,$ObjS2X64,$ObjKAA64,$ObjKX64 | Out-Null
$moduleTrustHeader = Join-Path $BuildDir 'dihos_module_trust_key.h'
if ($ModuleKey) {
  & $ModuleBuilder -KeyPath $ModuleKey -TrustHeader $moduleTrustHeader -Config $Config -Output $ModuleArtifact
} elseif (!(Test-Path -LiteralPath $moduleTrustHeader)) {
  [IO.File]::WriteAllText($moduleTrustHeader, '#define DIHOS_MODULE_PUBLIC_KEY {0}')
}

if ($KernelOut) {
  # Back-compat for older invocations: -KernelOut now means "AA64 kernel output".
  $KernelAa64Out = $KernelOut
}

$BootOutFull       = Join-Path $ProjectRoot $BootOut
$BootX64OutFull    = Join-Path $ProjectRoot $BootX64Out
$Stage2OutFull     = Join-Path $ProjectRoot $Stage2Out
$Stage2X64OutFull  = Join-Path $ProjectRoot $Stage2X64Out
$KernelAa64OutFull = Join-Path $ProjectRoot $KernelAa64Out
$KernelX64OutFull  = Join-Path $ProjectRoot $KernelX64Out

New-Item -Force -ItemType Directory -Path @(
  (Split-Path -Parent $BootOutFull),
  (Split-Path -Parent $BootX64OutFull),
  (Split-Path -Parent $Stage2OutFull),
  (Split-Path -Parent $Stage2X64OutFull),
  (Split-Path -Parent $KernelAa64OutFull),
  (Split-Path -Parent $KernelX64OutFull)
) | Out-Null

# Source discovery (recursive)
$SrcDir = Join-Path $ProjectRoot "src"
$IncDir = Join-Path $ProjectRoot "include"
$KerDir = Join-Path $ProjectRoot "kernel"
$KerInc = Join-Path $KerDir "include"
$MesartInc = Join-Path $ProjectRoot "mesart\include"
$BearDir = Join-Path $ProjectRoot "third_party\BearSSL"
$BearSrc = Join-Path $BearDir "src"
$BearInc = Join-Path $BearDir "inc"
$BearCompat = Join-Path $BearDir "compat"
$MbedDir = Join-Path $ProjectRoot "third_party\mbedtls"
$SimpleWebPDir = Join-Path $ProjectRoot "third_party\simplewebp"
$SimpleWebPCompat = Join-Path $SimpleWebPDir "freestanding"

$bootSrc  = Get-ChildItem -Recurse -Path $SrcDir -Filter "boot.c" -File | Select-Object -First 1
$stageSrc = Get-ChildItem -Recurse -Path $SrcDir -Filter "*.c" -File | Where-Object { $_.Name -ne "boot.c" }
$kernSrcAll = Get-ChildItem -Recurse -Path $KerDir -Include "*.c","*.cpp" -File

if (!$bootSrc)     { throw "src\boot.c not found" }
if (!$stageSrc)    { throw "No stage2 sources found under src\" }
if (!$kernSrcAll)  { throw "No kernel sources found under kernel\" }

$opt = if ($Config -eq "Release") { "-O2" } else { "-O0" }

function Include-Flags {
  param([string[]]$Dirs)

  $flags = @()
  foreach ($dir in $Dirs) {
    if ($dir -and (Test-Path $dir)) {
      $flags += @("-I", $dir)
    }
  }
  return ,$flags
}

function Kernel-Include-Dirs {
  param([string]$Arch)

  return @(
    (Join-Path $KerInc "arch\$Arch"),
    (Join-Path $KerDir "asm\$Arch"),
    $IncDir,
    $KerInc,
    $MesartInc,
    $SimpleWebPCompat,
    $SimpleWebPDir,
    $BearInc
  )
}

function Kernel-Arch-Defines {
  param([string]$Arch)

  if ($Arch -eq "aa64")
  {
    return @(
      "-DKERNEL_ARCH_AA64=1",
      "-DDIHOS_ARCH_AARCH64=1",
      "-DKERNEL_ARCH=1"
    )
  }

  if ($Arch -eq "x64")
  {
    return @(
      "-DKERNEL_ARCH_X64=1",
      "-DDIHOS_ARCH_X64=1",
      "-DKERNEL_ARCH=2"
    )
  }
  throw "Unknown kernel arch: $Arch"
}

function New-Kernel-CFlags {
  param(
    [string]$Arch,
    [string]$Target
  )

  $flags = @(
    "-target",$Target,
    "-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-fPIE","-std=c11",$opt,"-g"
  )
  if ($Arch -eq "x64") {
    $flags += "-mno-red-zone"
  }
  if ($Config -eq "Debug") {
    $flags += "-DDIHOS_BUILD_DEBUG=1"
  } else {
    $flags += "-DDIHOS_BUILD_DEBUG=0"
  }
  $flags += Kernel-Arch-Defines -Arch $Arch
  $flags += '-DDIHOS_TLS_MODERN=1'
  $flags += Include-Flags -Dirs (Kernel-Include-Dirs -Arch $Arch)
  return ,$flags
}

function New-Kernel-CppFlags {
  param(
    [string]$Arch,
    [string]$Target
  )

  $flags = @(
    "-target",$Target,
    "-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-fPIE","-std=c++17",
    "-fno-exceptions","-fno-rtti",
    $opt,"-g"
  )
  if ($Arch -eq "x64") {
    $flags += "-mno-red-zone"
  }
  if ($Config -eq "Debug") {
    $flags += "-DDIHOS_BUILD_DEBUG=1"
  } else {
    $flags += "-DDIHOS_BUILD_DEBUG=0"
  }
  $flags += Kernel-Arch-Defines -Arch $Arch
  $flags += Include-Flags -Dirs (Kernel-Include-Dirs -Arch $Arch)
  return ,$flags
}

function Get-KernelSourcesForArch {
  param([string]$Arch)

  $asmRoot = Join-Path $KerDir "asm"
  $asmArch = Join-Path $asmRoot $Arch
  if (!(Test-Path $asmArch)) {
    throw "kernel\asm\$Arch not found"
  }

  $asmRootFull = (Resolve-Path -LiteralPath $asmRoot).Path
  $asmArchFull = (Resolve-Path -LiteralPath $asmArch).Path
  if (!$asmRootFull.EndsWith([IO.Path]::DirectorySeparatorChar)) {
    $asmRootFull += [IO.Path]::DirectorySeparatorChar
  }
  if (!$asmArchFull.EndsWith([IO.Path]::DirectorySeparatorChar)) {
    $asmArchFull += [IO.Path]::DirectorySeparatorChar
  }

  $sources = @(
    $kernSrcAll | Where-Object {
      $path = $_.FullName
      $name = $_.Name

      if ($path.StartsWith($asmRootFull, [StringComparison]::OrdinalIgnoreCase)) {
        return $path.StartsWith($asmArchFull, [StringComparison]::OrdinalIgnoreCase)
      }

      if ($Arch -eq "aa64" -and $name -eq "x64_mmu_map.c") {
        return $false
      }

      if ($Arch -eq "x64" -and $name -eq "aarch64_mmu_map.c") {
        return $false
      }

      return $true
    } | ForEach-Object { $_.FullName }
  )

  if (!$sources) {
    throw "No kernel sources selected for $Arch"
  }

  return ,$sources
}

# ---- CFLAGS ----
# UEFI (PE/COFF, MSVC ABI)
function New-Uefi-CFlags {
  param([string]$Target)

  $flags = @(
    "-target",$Target,
    "-ffreestanding","-fno-builtin","-fshort-wchar",
    "-Wall","-Wextra","-Wno-unused-parameter",
    "-std=c11",$opt
  )
  $flags += Include-Flags -Dirs @($IncDir)
  return ,$flags
}

$uefiAA64CFlags = New-Uefi-CFlags -Target "aarch64-pc-windows-msvc"
$uefiX64CFlags  = New-Uefi-CFlags -Target "x86_64-pc-windows-msvc"

function Compile-C {
  param(
    [string[]]$Sources,
    [string]$ObjDir,
    [string[]]$CFlags,
    [string[]]$CppFlags = @(),
    [switch]$Incremental
  )

  $objs=@()

  foreach ($f in $Sources) {
    $ext = [IO.Path]::GetExtension($f)
    $o = Join-Path $ObjDir ([IO.Path]::GetFileNameWithoutExtension($f) + ".o")

    if ($ext -eq ".cpp") {
      if (!$CppFlags) { throw "C++ source needs CppFlags: $f" }
      $fileCFlags = $CppFlags
    } else {
      # Fault reporting must work even with alignment checking enabled.
      # In particular, packed RGB constants must not become unaligned LDRH.
      $fileCFlags = @($CFlags)
      if ([IO.Path]::GetFileName($f) -eq 'dihos_process_module.c') {
        $fileCFlags += @('-I', $BuildDir)
      }
      if ([IO.Path]::GetFileName($f) -in @('knet_tls.c','knet_tls_platform.c','kwifi_peap_tls.c','kwifi_rsn.c','profile_password.c')) {
        $fileCFlags = (Include-Flags -Dirs @((Join-Path $MbedDir 'compat'),(Join-Path $MbedDir 'include'),(Join-Path $MbedDir 'library'))) + $fileCFlags
      }
      if ([IO.Path]::GetFileName($f) -eq 'aa64_exceptions.c' -and
          ($CFlags -match 'aarch64')) {
        $fileCFlags += '-mstrict-align'
      }
    }

    if ($Incremental) {
      $relative = $f.Substring($ProjectRoot.Length + 1)
      $o = Join-Path $ObjDir "$relative.o"
      $dep = "$o.d"
      $stamp = "$o.args"
      $signature = ConvertTo-Json -Compress -InputObject @($CompilerIdentity, $fileCFlags)
      if ((Test-Path -LiteralPath $stamp) -and (Get-Content -LiteralPath $stamp -Raw) -ceq $signature -and
          (Test-Path -LiteralPath $o) -and (Test-Path -LiteralPath $dep)) {
        $make = (Get-Content -LiteralPath $dep -Raw) -replace '\\\r?\n', ' '
        $dependencies = [regex]::Matches(($make -replace '^deps:\s*', ''), '(?:\\[ #\\]|[^\s])+')
        $compiled = (Get-Item -LiteralPath $o).LastWriteTimeUtc
        $current = $dependencies.Count -gt 0
        foreach ($entry in $dependencies) {
          $inputPath = $entry.Value -replace '\\([ #\\])', '$1' -replace '\$\$', '$'
          if (!$dependencyTimes.ContainsKey($inputPath)) {
            $dependencyTimes[$inputPath] = [IO.File]::GetLastWriteTimeUtc($inputPath)
          }
          $inputTime = $dependencyTimes[$inputPath]
          if ($inputTime.Year -eq 1601 -or $inputTime -gt $compiled) { $current = $false; break }
        }
        if ($current) { $objs += $o; continue }
      }
      New-Item -Force -ItemType Directory (Split-Path -Parent $o) | Out-Null
      Remove-ExistingOutput -Path $stamp
      Write-Host "CC $relative"
      & $clang $fileCFlags '-MD' '-MF' $dep '-MT' 'deps' '-c' $f '-o' $o
    } else {
      & $clang $fileCFlags '-c' $f '-o' $o
    }
    if ($LASTEXITCODE) { throw "clang failed on $f" }
    if ($Incremental) { [IO.File]::WriteAllText($stamp, $signature) }

    $objs += $o
  }

  return ,$objs
}

function Remove-ExistingOutput {
  param([string]$Path)

  if (Test-Path -LiteralPath $Path) {
    Remove-Item -LiteralPath $Path -Force
  }
}

function Build-Kernel {
  param(
    [string]$Arch,
    [string]$Target,
    [string]$ObjDir,
    [string]$OutFile,
    [string]$LinkerScript
  )

  Write-Host "== KERNEL $Arch (PIE ELF) -> $OutFile ==" -ForegroundColor Cyan

  $sources = Get-KernelSourcesForArch -Arch $Arch
  $cflags = New-Kernel-CFlags -Arch $Arch -Target $Target
  $cppflags = New-Kernel-CppFlags -Arch $Arch -Target $Target
  $targetNames = @('core','acpi','apps','asm','crypto','filesystem','gpio','gpu','hardware_probes','hyperv','i2c','kwrappers','memory','mesart','net','pci','process','shell','system','terminal','usb','wifi','bearssl','mbedtls')
  if ($Subsystem -and $Subsystem -notin $targetNames) { throw "Unknown subsystem '$Subsystem'. Choose from $($targetNames -join ', ')." }
  $sources = @($sources | Where-Object {
    $relative = $_.Substring($KerDir.Length + 1)
    $target = if ($relative -match '^[^\\/]+[\\/]') { $Matches[0].TrimEnd('\','/') } else { 'core' }
    if ($target -notin $targetNames) { throw "No subsystem assigned to $relative" }
    !$Subsystem -or $target -eq $Subsystem
  })
  $objs = Compile-C -Sources $sources -ObjDir $ObjDir -CFlags $cflags -CppFlags $cppflags -Incremental

  if ((!$Subsystem -or $Subsystem -eq 'bearssl') -and (Test-Path -LiteralPath $BearSrc)) {
    $bearSources = Get-ChildItem -Recurse -Path $BearSrc -Filter "*.c" -File
    $bearFlags = @($cflags) + (Include-Flags -Dirs @($BearCompat, $BearSrc, $BearInc)) + @(
      "-DBR_USE_GETENTROPY=0",
      "-DBR_USE_URANDOM=0",
      "-DBR_USE_WIN32_RAND=0",
      "-DBR_RDRAND=0"
    )
    $objs += Compile-C -Sources ($bearSources.FullName) -ObjDir $ObjDir -CFlags $bearFlags -Incremental
  }

  if (!$Subsystem -or $Subsystem -eq 'mbedtls') {
  $mbedLockPath = Join-Path $MbedDir 'source.lock.json'
  if (!(Test-Path -LiteralPath $mbedLockPath)) { throw 'Pinned native TLS sources are missing' }
  $mbedLock = Get-Content -LiteralPath $mbedLockPath -Raw | ConvertFrom-Json
  foreach ($file in $mbedLock.files.PSObject.Properties) {
    $path = Join-Path $MbedDir $file.Name
    if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $file.Value) { throw "Changed pinned TLS source: $($file.Name)" }
  }
  $mbedObj = Join-Path $ObjDir 'mbedtls'
  New-Item -ItemType Directory -Force $mbedObj | Out-Null
  $mbedFlags = (Include-Flags -Dirs @((Join-Path $MbedDir 'compat'),(Join-Path $MbedDir 'include'),(Join-Path $MbedDir 'library'))) + @($cflags) + @('-DNDEBUG','-include',(Join-Path $KerInc 'net/dihos_tls_build.h'))
  $mbedSources = Get-ChildItem -LiteralPath (Join-Path $MbedDir 'library') -Filter '*.c' -File
  $objs += Compile-C -Sources ($mbedSources.FullName) -ObjDir $mbedObj -CFlags $mbedFlags -Incremental
  }
  if ($Subsystem) { return }

  $linkRsp = Join-Path $ObjDir "kernel_link.rsp"
  $linkStamp = Join-Path (Split-Path -Parent $ObjDir) 'kernel_link.state'
  $linkArgs = @("-o", "$OutFile.tmp", "-T", $LinkerScript, "-pie", "-nostdlib") + @($objs)
  $linkRspLines = @($linkArgs | ForEach-Object {
    '"' + ([string]$_).Replace('"', '\"') + '"'
  })
  $linkState = (@($LinkerIdentity) + $linkRspLines) -join "`n"
  if ((Test-Path -LiteralPath $OutFile) -and (Test-Path -LiteralPath $linkStamp)) {
    $linked = (Get-Item -LiteralPath $OutFile).LastWriteTimeUtc
    if ((Get-Content -LiteralPath $linkStamp -Raw) -ceq "$($linked.Ticks)`n$linkState" -and
        !(Get-Item -LiteralPath (@($LinkerScript) + @($objs)) | Where-Object LastWriteTimeUtc -GT $linked | Select-Object -First 1)) {
      Write-Host "Kernel $Arch is up to date"
      return
    }
  }
  [IO.File]::WriteAllLines($linkRsp, $linkRspLines, [Text.UTF8Encoding]::new($false))
  & $ldelf "@$linkRsp"
  if ($LASTEXITCODE) { throw "ld.lld (kernel $Arch) failed" }
  Move-Item -LiteralPath "$OutFile.tmp" -Destination $OutFile -Force
  $linked = (Get-Item -LiteralPath $OutFile).LastWriteTimeUtc
  [IO.File]::WriteAllText($linkStamp, "$($linked.Ticks)`n$linkState")

  Write-Host "Built: $OutFile" -ForegroundColor Green
}

# ---- BOOT ----
if (!$KernelOnly -and !$Subsystem) {
Write-Host "== BOOT aa64 -> $BootOutFull ==" -ForegroundColor Cyan
$bootAa64Objs = Compile-C -Sources @($bootSrc.FullName) -ObjDir $ObjBootAA64 -CFlags $uefiAA64CFlags
Remove-ExistingOutput -Path $BootOutFull
& $lld /nologo /machine:arm64 /subsystem:efi_application /entry:$BootEntry /nodefaultlib /out:$BootOutFull $bootAa64Objs
if ($LASTEXITCODE) { throw "lld-link (boot aa64) failed" }
Write-Host "Built: $BootOutFull" -ForegroundColor Green

if (!$ArmOnly) {
  Write-Host "== BOOT x64 -> $BootX64OutFull ==" -ForegroundColor Cyan
  $bootX64Objs = Compile-C -Sources @($bootSrc.FullName) -ObjDir $ObjBootX64 -CFlags $uefiX64CFlags
  Remove-ExistingOutput -Path $BootX64OutFull
  & $lld /nologo /machine:x64 /subsystem:efi_application /entry:$BootEntry /nodefaultlib /out:$BootX64OutFull $bootX64Objs
  if ($LASTEXITCODE) { throw "lld-link (boot x64) failed" }
  Write-Host "Built: $BootX64OutFull" -ForegroundColor Green
}

# ---- STAGE2 ----
Write-Host "== STAGE2 aa64 -> $Stage2OutFull ==" -ForegroundColor Cyan
$stageAa64Objs = Compile-C -Sources ($stageSrc.FullName) -ObjDir $ObjS2AA64 -CFlags $uefiAA64CFlags
Remove-ExistingOutput -Path $Stage2OutFull
& $lld /nologo /machine:arm64 /subsystem:efi_application /entry:$Stage2Entry /nodefaultlib /out:$Stage2OutFull $stageAa64Objs
if ($LASTEXITCODE) { throw "lld-link (stage2 aa64) failed" }
Write-Host "Built: $Stage2OutFull" -ForegroundColor Green

if (!$ArmOnly) {
  Write-Host "== STAGE2 x64 -> $Stage2X64OutFull ==" -ForegroundColor Cyan
  $stageX64Objs = Compile-C -Sources ($stageSrc.FullName) -ObjDir $ObjS2X64 -CFlags $uefiX64CFlags
  Remove-ExistingOutput -Path $Stage2X64OutFull
  & $lld /nologo /machine:x64 /subsystem:efi_application /entry:$Stage2Entry /nodefaultlib /out:$Stage2X64OutFull $stageX64Objs
  if ($LASTEXITCODE) { throw "lld-link (stage2 x64) failed" }
  Write-Host "Built: $Stage2X64OutFull" -ForegroundColor Green
}

}

# ---- KERNELS (PIE ELF) ----
$CompilerIdentity = (Get-Command $clang).Source + ':' + (Get-Item -LiteralPath (Get-Command $clang).Source).LastWriteTimeUtc.Ticks
$LinkerIdentity = (Get-Command $ldelf).Source + ':' + (Get-Item -LiteralPath (Get-Command $ldelf).Source).LastWriteTimeUtc.Ticks
$dependencyTimes = @{}
$ldsAA64 = Join-Path $KerDir "kernel.ld"
$ldsX64  = Join-Path $KerDir "kernel_x64.ld"
Build-Kernel -Arch "aa64" -Target "aarch64-unknown-none-elf" -ObjDir $ObjKAA64 -OutFile $KernelAa64OutFull -LinkerScript $ldsAA64
$CrashMapAa64 = Join-Path (Split-Path -Parent $KernelAa64OutFull) "KERNEL.CRASHMAP"
if ($CrashMap -and !$Subsystem) {
  & py -3 (Join-Path $ProjectRoot "tools\gen_crash_map.py") $KernelAa64OutFull $CrashMapAa64
  if ($LASTEXITCODE) { throw "crash map generation failed" }
} else {
  Write-Host "Skipping crash map generation (pass -CrashMap to enable it)." -ForegroundColor DarkGray
}
if (!$ArmOnly) {
  Build-Kernel -Arch "x64" -Target "x86_64-unknown-none-elf" -ObjDir $ObjKX64 -OutFile $KernelX64OutFull -LinkerScript $ldsX64
}

if ($KernelOnly -or $Subsystem) { return }

$terminalTools = @(
  @{ Name = 'dite'; Mode = 1 },
  @{ Name = 'terminal_browser'; Mode = 2 },
  @{ Name = 'terminal_monitor'; Mode = 3 }
)
foreach ($tool in $terminalTools) {
  $terminalToolBuild = @{
    ProjectRoot = $ProjectRoot
    Source = 'sdk\sacx\apps\terminal_tools\main.cpp'
    OutSacx = "OS\System\Programs\$($tool.Name).sacx"
    OutElfAA64 = "build\sacx\$($tool.Name)_aa64.elf"
    OutElfX64 = "build\sacx\$($tool.Name)_x64.elf"
    Define = @("TERMINAL_TOOL=$($tool.Mode)")
    BuildX64 = !$ArmOnly
    Config = $Config
  }
  & (Join-Path $ProjectRoot 'build_sacx_app.ps1') @terminalToolBuild
}

# ---- DIHCASSO SACX (fat AA64 + x64 package) ----
$imageEditorBuild = Join-Path $ProjectRoot "build_sacx_app.ps1"
$imageEditorSources = @(
  (Join-Path $ProjectRoot "sdk\sacx\apps\image_viewer\main.cpp"),
  (Join-Path $ProjectRoot "sdk\sacx\apps\image_viewer\document.cpp"),
  (Join-Path $ProjectRoot "sdk\sacx\apps\image_viewer\creative.cpp"),
  (Join-Path $ProjectRoot "sdk\sacx\apps\image_viewer\animation.cpp"),
  (Join-Path $ProjectRoot "sdk\sacx\apps\image_viewer\adjustments.cpp"),
  (Join-Path $ProjectRoot "sdk\sacx\apps\image_viewer\typography.cpp"),
  (Join-Path $ProjectRoot "sdk\sacx\apps\image_viewer\project.cpp"),
  (Join-Path $ProjectRoot "sdk\sacx\apps\image_viewer\runtime.cpp")
)
$imageEditorOut = Join-Path $ProjectRoot "build\sacx\dihcasso.sacx"
$imageEditorElfAA64 = Join-Path $ProjectRoot "build\sacx\dihcasso_aa64.elf"
$imageEditorElfX64 = Join-Path $ProjectRoot "build\sacx\dihcasso_x64.elf"
$imageEditorImports = Join-Path $ProjectRoot "sdk\sacx\imports\default.imports.txt"

& $imageEditorBuild `
  -ProjectRoot $ProjectRoot `
  -Source $imageEditorSources `
  -OutSacx $imageEditorOut `
  -OutElfAA64 $imageEditorElfAA64 `
  -OutElfX64 $imageEditorElfX64 `
  -Imports $imageEditorImports `
  -Config $Config `
  -BuildX64:(!$ArmOnly)
if ($LASTEXITCODE) { throw "Dihcasso SACX build failed" }
# Preserve the historical build artifact for existing scripts and launchers.
Copy-Item -LiteralPath $imageEditorOut -Destination (Join-Path $ProjectRoot "build\sacx\image_viewer.sacx") -Force

# ---- USB copy (U:\) if present ----
$FirmwareSource = Join-Path $ProjectRoot "OS\Firmware"
$MesaRuntimeSource = Join-Path $ProjectRoot "OS\MesaRuntime"
if (!(Test-Path -LiteralPath $FirmwareSource)) {
  throw "Firmware source tree not found: $FirmwareSource"
}

function Copy-DihosFirmware {
  param([Parameter(Mandatory = $true)][string]$Destination)

  New-Item -Force -ItemType Directory -Path $Destination | Out-Null
  # Copy the contents, rather than nesting a second Firmware directory.
  Get-ChildItem -LiteralPath $FirmwareSource -Force |
    Copy-Item -Destination $Destination -Recurse -Force
}

function Copy-DihosMesaRuntime {
  param([Parameter(Mandatory = $true)][string]$Destination)

  if (!(Test-Path -LiteralPath $MesaRuntimeSource)) {
    Write-Host "Mesa runtime bundle not present; skipping deployment." -ForegroundColor DarkGray
    return
  }
  New-Item -Force -ItemType Directory -Path $Destination | Out-Null
  Get-ChildItem -LiteralPath $MesaRuntimeSource -Force |
    Copy-Item -Destination $Destination -Recurse -Force
}

$UsbRoot = "U:\"
if ($DeployUsb -and (Test-Path $UsbRoot)) {
  $destBoot = Join-Path $UsbRoot "EFI\BOOT"
  $destAA64 = Join-Path $UsbRoot "OS\aa64"
  $destX64  = Join-Path $UsbRoot "OS\x64"
  $destFirmware = Join-Path $UsbRoot "OS\Firmware"
  $destMesaRuntime = Join-Path $UsbRoot "OS\MesaRuntime"
  $destImageEditor = Join-Path $UsbRoot "OS\System\Programs\Dihcasso"
  $destLegacyViewer = Join-Path $UsbRoot "OS\System\Programs\Image Viewer"
  New-Item -Force -ItemType Directory -Path $destBoot,$destAA64,$destX64,$destImageEditor,$destLegacyViewer | Out-Null

  Copy-Item -Force $BootOutFull       (Join-Path $destBoot "BOOTAA64.EFI")
  Copy-Item -Force $Stage2OutFull     (Join-Path $destAA64 "STAGE2.EFI")
  Copy-Item -Force $KernelAa64OutFull (Join-Path $destAA64 "KERNEL.ELF")
  if (Test-Path -LiteralPath $ModuleArtifact) {
    $moduleDestination = Join-Path $destAA64 'Modules'
    New-Item -ItemType Directory -Force -Path $moduleDestination | Out-Null
    Copy-Item -Force -LiteralPath $ModuleArtifact -Destination $moduleDestination
  }
  if ($CrashMap) {
    Copy-Item -Force $CrashMapAa64 (Join-Path $destAA64 "KERNEL.CRASHMAP")
  } else {
    Remove-Item -LiteralPath (Join-Path $destAA64 "KERNEL.CRASHMAP") -Force -ErrorAction SilentlyContinue
  }
  Copy-Item -Force $imageEditorOut    (Join-Path $destImageEditor "dihcasso.sacx")
  Copy-Item -Force $imageEditorOut    (Join-Path $destLegacyViewer "image_viewer.sacx")
  $destPrograms = Join-Path $UsbRoot 'OS\System\Programs'
  foreach ($tool in $terminalTools) {
    Copy-Item -Force -LiteralPath (Join-Path $ProjectRoot "OS\System\Programs\$($tool.Name).sacx") -Destination $destPrograms
  }
  foreach ($example in @('guessing_game.sac', 'gui_playground.sac', 'inventory.sac', 'sac2_example.sac', 'sac_bench.sac')) {
    Copy-Item -Force -LiteralPath (Join-Path $ProjectRoot "OS\System\Programs\$example") -Destination $destPrograms
  }
  $destExamples = Join-Path $destPrograms 'Examples'
  New-Item -Force -ItemType Directory -Path $destExamples | Out-Null
  Get-ChildItem -LiteralPath (Join-Path $ProjectRoot 'OS\System\Programs\Examples') |
    Copy-Item -Destination $destExamples -Recurse -Force
  $destShellTests = Join-Path $destPrograms 'Shell\test'
  New-Item -Force -ItemType Directory -Path $destShellTests | Out-Null
  foreach ($fixture in @('run.sac', 'result.sac')) {
    Copy-Item -Force -LiteralPath (Join-Path $ProjectRoot "OS\System\Programs\Shell\test\$fixture") -Destination $destShellTests
  }
  $destDihcassoFonts = Join-Path $UsbRoot "OS\System\Fonts\Web"
  New-Item -Force -ItemType Directory -Path $destDihcassoFonts | Out-Null
  Get-ChildItem -LiteralPath (Join-Path $ProjectRoot "OS\System\Fonts\Web") -File |
    Copy-Item -Destination $destDihcassoFonts -Force
  Copy-DihosFirmware -Destination $destFirmware
  Copy-DihosMesaRuntime -Destination $destMesaRuntime
  if (!$ArmOnly) {
    Copy-Item -Force $BootX64OutFull (Join-Path $destBoot "BOOTX64.EFI")
    Copy-Item -Force $Stage2X64OutFull (Join-Path $destX64 "STAGE2.EFI")
    Copy-Item -Force $KernelX64OutFull (Join-Path $destX64 "KERNEL.ELF")
  }

  Write-Host "Copied outputs to U:\ successfully:" -ForegroundColor Green
  Write-Host "  U:\EFI\BOOT\BOOTAA64.EFI"
  Write-Host "  U:\OS\aa64\STAGE2.EFI"
  Write-Host "  U:\OS\aa64\KERNEL.ELF"
  Write-Host "  U:\OS\Firmware\..."
  Write-Host "  U:\OS\MesaRuntime\..."
  Write-Host "  U:\OS\System\Programs\Dihcasso\dihcasso.sacx"
  if (!$ArmOnly) {
    Write-Host "  U:\EFI\BOOT\BOOTX64.EFI"
    Write-Host "  U:\OS\x64\STAGE2.EFI"
    Write-Host "  U:\OS\x64\KERNEL.ELF"
  }
} else {
  Write-Host "USB deployment skipped (requires -DeployUsb and drive U:\)." -ForegroundColor DarkGray
  Write-Host ""
  Write-Host "Copy to USB:" -ForegroundColor Yellow
  Write-Host ("  \EFI\BOOT\BOOTAA64.EFI   <= " + $BootOutFull)
  Write-Host ("  \OS\aa64\STAGE2.EFI       <= " + $Stage2OutFull)
  Write-Host ("  \OS\aa64\KERNEL.ELF       <= " + $KernelAa64OutFull)
  Write-Host ("  \OS\System\Programs\Dihcasso\dihcasso.sacx <= " + $imageEditorOut)
  if (!$ArmOnly) {
    Write-Host ("  \EFI\BOOT\BOOTX64.EFI    <= " + $BootX64OutFull)
    Write-Host ("  \OS\x64\STAGE2.EFI        <= " + $Stage2X64OutFull)
    Write-Host ("  \OS\x64\KERNEL.ELF        <= " + $KernelX64OutFull)
  }
}

# Compilation never mounts a disk or changes a VM unless explicitly requested.
if ($DeployHyperV) {
  $package = Join-Path $BuildDir ("hyperv-package-" + [DateTime]::UtcNow.ToString('yyyyMMddHHmmssfff'))
  & (Join-Path $ProjectRoot 'tools\hyperv.ps1') -Action Package -ProjectRoot $ProjectRoot -AssetSource $AssetSource -PackagePath $package
  & (Join-Path $ProjectRoot 'tools\hyperv.ps1') -Action Update -ProjectRoot $ProjectRoot -PackagePath $package -VMName $VMName -VhdPath $VhdPath
}
} finally {
  $buildLock.Dispose()
}
