param([string]$Clang = 'C:\Program Files\LLVM\bin\clang.exe')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    $config = 'build/qwifi_rsn_host_config.h'
    @('#define MBEDTLS_AES_C', '#define MBEDTLS_CIPHER_C', '#define MBEDTLS_NIST_KW_C', '#define MBEDTLS_CCM_C') |
        Set-Content -LiteralPath $config -Encoding ascii
    $mbed = 'third_party/mbedtls'
    $sources = 'aes','cipher','cipher_wrap','nist_kw','ccm','constant_time','platform_util' |
        ForEach-Object { "$mbed/library/$_.c" }
    & $Clang -std=c11 '-DMBEDTLS_CONFIG_FILE="qwifi_rsn_host_config.h"' -Ibuild "-I$mbed/include" "-I$mbed/library" -Ikernel/include -iquote include tools/test_qwifi_rsn.c kernel/crypto/kwifi_rsn.c kernel/crypto/kwifi_crypto.c @sources -o build/test_qwifi_rsn.exe
    if ($LASTEXITCODE) { throw 'RSN test failed to compile' }
    & ./build/test_qwifi_rsn.exe
    if ($LASTEXITCODE) { throw 'RSN handshake regression failed' }
} finally { Pop-Location }
