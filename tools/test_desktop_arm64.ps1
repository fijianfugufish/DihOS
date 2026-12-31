param([string]$Llvm = 'C:\Program Files\LLVM\bin')
$ErrorActionPreference = 'Stop'
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
    if ([System.Runtime.InteropServices.RuntimeInformation]::OSArchitecture -ne 'Arm64') {
        throw 'These checks run on Windows ARM64.'
    }
    $out = 'build\desktop-checks'
    New-Item -ItemType Directory -Force -Path $out | Out-Null
    $checks = Get-ChildItem -File -Path 'tools\desktop_*_arm64_check.*' |
        Where-Object { $_.Extension -in '.c','.cpp' } | Sort-Object Name
    if (!$checks) { throw 'No desktop checks found' }
    foreach ($source in $checks) {
        $base = Join-Path $out $source.BaseName
        $extra = @()
        # The freestanding PNG test has no CRT stack probe. Commit its full stack at load.
        if ($source.BaseName -eq 'desktop_capture_arm64_check') { $extra += '-mno-stack-arg-probe' }
        & "$Llvm\clang.exe" --target=aarch64-pc-windows-msvc -O2 -ffunction-sections -U_WIN32 -U_WIN64 `
            -ffreestanding -fno-builtin -I. -Ikernel/include -Iinclude -Imesart/include @extra -c $source.FullName -o "$base.obj"
        if ($LASTEXITCODE) { throw "Compile failed for $source" }
        $objects = @("$base.obj")
        if ($source.BaseName -eq 'desktop_settings_arm64_check') {
            & "$Llvm\clang.exe" --target=aarch64-pc-windows-msvc -O2 -ffunction-sections -U_WIN32 -U_WIN64 `
                -ffreestanding -fno-builtin -I. -Ikernel/include -Iinclude -Imesart/include -c kernel/system/ui_theme.c -o "$out\theme.obj"
            if ($LASTEXITCODE) { throw 'Theme compile failed' }
            $objects += "$out\theme.obj"
        }
        & "$Llvm\lld-link.exe" /stack:1048576,1048576 /opt:ref /machine:arm64 /entry:desktop_test_entry `
            /subsystem:console /nodefaultlib "/out:$base.exe" @objects
        if ($LASTEXITCODE) { throw "Link failed for $source" }
        & ".\$base.exe"
        if ($LASTEXITCODE) { throw "$source failed with exit code $LASTEXITCODE" }
        Write-Output "PASS $($source.BaseName)"
    }
} finally {
    Pop-Location
}
