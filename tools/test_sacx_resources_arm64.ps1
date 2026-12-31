param([string]$ResourcePython = "py")
$ErrorActionPreference='Stop'
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
    .\build_sacx_app.ps1 -ProjectRoot . -Source sdk/sacx/apps/resource_demo/main.cpp `
        -OutSacx build/sacx/resource_demo.sacx -OutElfAA64 build/sacx/resource_demo_aa64.elf `
        -ResourceDir sdk/sacx/apps/resource_demo/resources -ResourcePython $ResourcePython
    $llvm=Join-Path $env:ProgramFiles 'LLVM\bin'
    & "$llvm\clang.exe" --target=aarch64-pc-windows-msvc -std=c++17 -Wno-c23-extensions -O2 `
        -ffreestanding -fno-builtin -Ikernel/include -c tools/sacx_resources_arm64_check.cpp -o build/sacx/check-res.obj
    if($LASTEXITCODE){throw 'Resource check compile failed'}
    & "$llvm\lld-link.exe" /entry:desktop_test_entry /machine:arm64 /subsystem:console /nodefaultlib `
        /out:build/sacx/check-res.exe build/sacx/check-res.obj
    if($LASTEXITCODE){throw 'Resource check link failed'}
    & .\build\sacx\check-res.exe
    if($LASTEXITCODE){throw "Resource check failed at line $LASTEXITCODE"}
    Write-Output 'PASS SACX embedded resources'
} finally {
    Pop-Location
}
