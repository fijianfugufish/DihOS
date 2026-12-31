param([string]$LLVM='C:\Program Files\LLVM\bin',[switch]$BuildApp,[switch]$BuildX64)
$ErrorActionPreference='Stop'
if($env:PROCESSOR_ARCHITECTURE -ne 'ARM64'){throw 'This suite executes native ARM64 Windows binaries.'}
$root=Split-Path $PSScriptRoot -Parent
Push-Location $root
try {
    New-Item -ItemType Directory -Force build | Out-Null
    $cc=Join-Path $LLVM 'clang.exe'
    $cxx=Join-Path $LLVM 'clang++.exe'
    function Check([string]$program,[string[]]$arguments) {
        if($program -eq $cc -or $program -eq $cxx){$arguments=@('--target=aarch64-pc-windows-msvc')+$arguments}
        & $program @arguments
        if($LASTEXITCODE){throw "$program failed with exit code $LASTEXITCODE"}
    }
    $sources=@('document.cpp','creative.cpp','animation.cpp','project.cpp','adjustments.cpp','typography.cpp') |
        ForEach-Object { 'sdk/sacx/apps/image_viewer/'+$_ }
    foreach($test in @('image_editor_tests','dihcasso_ui_tests')) {
        $output=if($test -eq 'image_editor_tests'){'build/dihcasso_tests.exe'}else{'build/dihcasso_ui_tests.exe'}
        Check $cxx (@('-std=c++17','-O1','-D_CRT_SECURE_NO_WARNINGS','-Isdk/sacx/include',('tools/'+$test+'.cpp'))+$sources+@('-o',$output))
        Check (Join-Path $root $output) @()
    }
    foreach($limit in @('old','current')) {
        $defines=if($limit -eq 'old'){@('-DKGFX_MAX_OBJS=1024')}else{@()}
        Check $cc (@('-std=c11','-O1','-Wno-unused-function','-Ikernel/include','-iquote','include')+$defines+@('-c','tools/dihcasso_native_gfx_tests.c','-o',"build/dihcasso_gfx_$limit.obj"))
        $defines=@('-DDIHCASSO_NATIVE_GFX')
        if($limit -eq 'old'){$defines+='-DDIHCASSO_EXPECT_GFX_EXHAUSTION'}
        Check $cxx (@('-std=c++17','-O1','-D_CRT_SECURE_NO_WARNINGS','-Isdk/sacx/include')+$defines+@('tools/dihcasso_ui_tests.cpp')+$sources+@("build/dihcasso_gfx_$limit.obj",'-o',"build/dihcasso_ui_pressure_$limit.exe"))
        Check (Join-Path $root "build/dihcasso_ui_pressure_$limit.exe") @()
    }
    Check $cc @('-std=c11','-O1','-Ikernel/include','-iquote','include','tools/dihcasso_dropdown_tests.c','-o','build/dihcasso_dropdown_tests.exe')
    Check (Join-Path $root 'build/dihcasso_dropdown_tests.exe') @()
    Check $cc @('-std=c11','-O1','-Ikernel/include','-iquote','include','tools/dihcasso_text_tests.c','-o','build/dihcasso_text_tests.exe')
    Check (Join-Path $root 'build/dihcasso_text_tests.exe') @()
    foreach($test in @('hyperv_render_tests','hyperv_video_tests')) {
        Check $cc @('-std=c11','-O1','-Wno-unused-function','-Ikernel/include','-iquote','include',('tools/'+$test+'.c'),'-o',('build/'+$test+'.exe'))
        Check (Join-Path $root ('build/'+$test+'.exe')) @()
    }
    Check $cc @('-std=c11','-O1','-Ikernel/include','-Iinclude','-c','kernel/kwrappers/kimg_write.c','-o','build/dihcasso_encoder.obj')
    Check $cxx @('-std=c++17','-O1','-D_CRT_SECURE_NO_WARNINGS','-Ikernel/include','-iquote','include','tools/dihcasso_encoder_tests.cpp','build/dihcasso_encoder.obj','-o','build/dihcasso_encoder_tests.exe')
    Check (Join-Path $root 'build/dihcasso_encoder_tests.exe') @()
    Check $cxx (@('-std=c++17','-O1','-D_CRT_SECURE_NO_WARNINGS','-Isdk/sacx/include','-Ikernel/include','-iquote','include','tools/dihcasso_export_integration_tests.cpp')+$sources+@('build/dihcasso_encoder.obj','-o','build/dihcasso_export_integration_tests.exe'))
    Check (Join-Path $root 'build/dihcasso_export_integration_tests.exe') @()
    Check $cc @('-std=c11','-Ikernel/include','-c','tools/browser_api_layout_kernel.c','-o','build/dihcasso_api_layout.obj')
    Check $cxx @('-std=c++17','tools/browser_api_layout_tests.cpp','build/dihcasso_api_layout.obj','-o','build/dihcasso_api_layout.exe')
    Check (Join-Path $root 'build/dihcasso_api_layout.exe') @()
    if($BuildApp) {
        & (Join-Path $root 'build_sacx_app.ps1') -ProjectRoot $root -Source (@('sdk/sacx/apps/image_viewer/main.cpp')+$sources+@('sdk/sacx/apps/image_viewer/runtime.cpp')) -OutSacx build/sacx/dihcasso.sacx -OutElfAA64 build/sacx/dihcasso_aa64.elf -OutElfX64 build/sacx/dihcasso_x64.elf -BuildX64:$BuildX64
        if($LASTEXITCODE){throw 'Dihcasso application build failed'}
        Copy-Item -LiteralPath 'build/sacx/dihcasso.sacx' -Destination 'build/sacx/image_viewer.sacx' -Force
    }
    Write-Output 'PASS: Dihcasso document, animation, UI, production encoder, and shared ABI checks'
} finally { Pop-Location }
