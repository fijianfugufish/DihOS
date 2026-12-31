param([string]$Llvm = 'C:\Program Files\LLVM\bin')
$ErrorActionPreference='Stop'
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
    $out='build\desktop-checks'
    New-Item -ItemType Directory -Force -Path $out | Out-Null
    $sources=@('tools/profile_password_check.c','kernel/system/profile_password.c')
    foreach($file in 'md','pkcs5','platform_util','sha256','sha512','sha1','sha3','md5','ripemd160','constant_time'){
        $sources+="third_party/mbedtls/library/$file.c"
    }
    $objects=@()
    foreach($file in $sources){
        $obj="$out\auth-$([IO.Path]::GetFileNameWithoutExtension($file)).obj"
        & "$Llvm\clang.exe" --target=aarch64-pc-windows-msvc -O2 -flto -ffreestanding -fno-builtin -U_MSC_VER -U_WIN32 -U_WIN64 -DNDEBUG -Ithird_party/mbedtls/compat -Ithird_party/mbedtls/include -Ithird_party/mbedtls/library -Ikernel/include -Iinclude -include tools/profile_password_test_config.h -c $file -o $obj
        if($LASTEXITCODE){throw "Cannot compile $file"}
        $objects+=$obj
    }
    & "$Llvm\lld-link.exe" /opt:ref /machine:arm64 /entry:desktop_test_entry /subsystem:console /nodefaultlib "/out:$out\profile_password.exe" @objects
    if($LASTEXITCODE){throw 'Cannot link password test'}
    & ".\$out\profile_password.exe"
    if($LASTEXITCODE){throw "Password check failed at $LASTEXITCODE"}
    Write-Output 'PASS profile_password'
} finally {Pop-Location}
