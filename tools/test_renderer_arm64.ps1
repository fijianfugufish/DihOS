param([string]$LLVM='C:\Program Files\LLVM\bin',[switch]$BuildKernel)
$ErrorActionPreference='Stop'
if($env:PROCESSOR_ARCHITECTURE -ne 'ARM64'){throw 'This suite executes native ARM64 Windows binaries; run it on an ARM64 host.'}
$root=Split-Path $PSScriptRoot -Parent
Push-Location $root
try {
    New-Item -ItemType Directory -Force build | Out-Null
    function Check([string]$program,[string[]]$arguments) {
        & $program @arguments
        if($LASTEXITCODE){throw "$program failed with exit code $LASTEXITCODE"}
    }
    $cc=Join-Path $LLVM 'clang.exe';$cxx=Join-Path $LLVM 'clang++.exe'
    $flags=@('--target=aarch64-pc-windows-msvc','-std=c11','-O1','-Wno-unused-function','-Ikernel/include','-Imesart/include','-iquote','include')
    foreach($case in @(
        @{Name='render_arm64_tests';Sources=@('tools/hyperv_render_tests.c')},
        @{Name='button_arm64_tests';Sources=@('tools/hyperv_button_tests.c')},
        @{Name='user_window_arm64_tests';Sources=@('tools/user_window_tests.c','kernel/process/dihos_user_window.c')},
        @{Name='gpu_iommu_arm64_tests';Sources=@('tools/gpu_iommu_lifetime_tests.c')},
        @{Name='gpu_ui_contract_arm64_tests';Sources=@('tools/gpu_ui_contract_tests.c')},
        @{Name='user_vm_firmware_arm64_tests';Sources=@('tools/user_vm_firmware_tests.c')},
        @{Name='text_timing_arm64_tests';Sources=@('tools/text_timing_tests.c')},
        @{Name='dpu_flip_arm64_tests';Sources=@('tools/dpu_flip_tests.c')}
    )) {
        $output='build/'+$case.Name+'.exe'
        Check $cc ($flags+$case.Sources+@('-o',$output))
        Check (Join-Path $root $output) @()
    }
    Check $cc ($flags+@('-Imesart/include','tools/gpu_uniform_admission_tests.c','-o','build/gpu_uniform_admission_arm64_tests.exe'))
    Check (Join-Path $root 'build/gpu_uniform_admission_arm64_tests.exe') @()
    Check $cc ($flags+@('-Imesart/include','tools/gpu_draw_state_tests.c','-o','build/gpu_draw_state_arm64_tests.exe'))
    Check (Join-Path $root 'build/gpu_draw_state_arm64_tests.exe') @()
    Check $cxx @('--target=aarch64-pc-windows-msvc','-std=c++17','-O1','-Ikernel/include','-iquote','include',
        'tools/user_window_desktop_tests.cpp','-o','build/window_desktop_arm64_tests.exe')
    Check (Join-Path $root 'build/window_desktop_arm64_tests.exe') @()
    Check $cxx @('--target=aarch64-pc-windows-msvc','-std=c++17','-O1','-Wno-unused-function','-Ikernel/include','-iquote','include',
        'tools/kwork_concurrency_tests.cpp','-o','build/kwork_concurrency_arm64_tests.exe')
    Check (Join-Path $root 'build/kwork_concurrency_arm64_tests.exe') @()
    foreach($debugMode in @(0,1)) {
        $output="build/mesart_roots_arm64_$debugMode.exe"
        Check $cc ($flags+@("-DDIHOS_BUILD_DEBUG=$debugMode",'tools/mesart_roots_tests.c','-o',$output))
        Check (Join-Path $root $output) @()
    }
    if($BuildKernel){& (Join-Path $root 'build.ps1') -ProjectRoot $root -ArmOnly -KernelOnly;if($LASTEXITCODE){throw 'ARM64 kernel build failed'}}
    Write-Output 'PASS: native ARM64 renderer contracts and software-backend tests; physical Adreno/USB measurements remain separate.'
} finally { Pop-Location }
