param(
  [Parameter(Mandatory = $true)][string]$KeyPath,
  [switch]$InitializeKey,
  [string]$TrustHeader,
  [string]$Output,
  [ValidateSet('Release','Debug')][string]$Config = 'Release'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$keyFull = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($KeyPath)
$privateFormat = [Security.Cryptography.CngKeyBlobFormat]::EccPrivateBlob
if ($InitializeKey) {
  $options = [Security.Cryptography.CngKeyCreationParameters]::new()
  $options.ExportPolicy = [Security.Cryptography.CngExportPolicies]::AllowPlaintextExport
  $key = [Security.Cryptography.CngKey]::Create([Security.Cryptography.CngAlgorithm]::ECDsaP256, $null, $options)
  try {
    $bytes = $key.Export($privateFormat)
    $stream = [IO.File]::Open($keyFull, [IO.FileMode]::CreateNew)
    try { $stream.Write($bytes, 0, $bytes.Length) } finally { $stream.Dispose() }
  } finally { $key.Dispose() }
  Write-Host 'Created a P-256 kernel module signing key'
  return
}

$key = [Security.Cryptography.CngKey]::Import([IO.File]::ReadAllBytes($keyFull), $privateFormat)
try {
  $pub = $key.Export([Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)
  if ($pub.Length -ne 72 -or [BitConverter]::ToUInt32($pub, 0) -ne 0x31534345) { throw 'Expected an ECDSA P-256 signing key' }
  if ($TrustHeader) {
    $point = @('0x04') + @($pub[8..71] | ForEach-Object { '0x{0:x2}' -f $_ })
    $header = '#define DIHOS_MODULE_PUBLIC_KEY {' + ($point -join ', ') + '}'
  }
  if (!$Output) { throw 'Specify a module output path.' }
  $work = Join-Path $root "build\kernel-modules\$Config"
  New-Item -ItemType Directory -Force -Path $work,(Split-Path -Parent $Output) | Out-Null
  $llvm = Join-Path $Env:ProgramFiles 'LLVM\bin'
  if (Test-Path (Join-Path $llvm 'clang.exe')) { $env:Path = "$llvm;$env:Path" }
  $source = Join-Path $root 'modules\process-report\format.c'
  $script = Join-Path $root 'modules\process-report\module.ld'
  $obj = Join-Path $work 'process-report.o'
  $elf = Join-Path $work 'process-report.elf'
  $opt = if ($Config -eq 'Debug') { '-O0' } else { '-O2' }
  & clang.exe --target=aarch64-unknown-none-elf $opt -ffreestanding -fPIC -fno-builtin -fno-stack-protector -mgeneral-regs-only -mstrict-align -I (Join-Path $root 'kernel\include') -c $source -o $obj
  if ($LASTEXITCODE) { throw 'Process report compilation failed' }
  & ld.lld -pie --no-dynamic-linker --no-undefined --strip-all -z max-page-size=4096 -T $script -o $elf $obj
  if ($LASTEXITCODE) { throw 'Process report linking failed' }
  $image = [IO.File]::ReadAllBytes($elf)
  $abiHeader = Get-Content -LiteralPath (Join-Path $root 'kernel\include\process\dihos_process_report.h') -Raw
  $abi = [regex]::Match($abiHeader, '(?m)^#define DIHOS_REPORT_ABI (\d+)u\b')
  if (!$abi.Success) { throw 'Process report ABI version is missing' }
  $payload = [byte[]]([Text.Encoding]::ASCII.GetBytes('DPRT') + [BitConverter]::GetBytes([uint32]$abi.Groups[1].Value) + $image)
  $signer = [Security.Cryptography.ECDsaCng]::new($key)
  try {
    $signature = $signer.SignData($payload, [Security.Cryptography.HashAlgorithmName]::SHA256)
    if ($signature.Length -ne 64) { throw 'Expected a 64-byte raw P-256 signature' }
    [IO.File]::WriteAllBytes("$Output.tmp", [byte[]]($payload + $signature))
    Move-Item -LiteralPath "$Output.tmp" -Destination $Output -Force
    if ($TrustHeader -and (!(Test-Path -LiteralPath $TrustHeader) -or (Get-Content -LiteralPath $TrustHeader -Raw) -cne $header)) {
      [IO.File]::WriteAllText($TrustHeader, $header)
    }
    Write-Host "Built: $Output"
  } finally { $signer.Dispose() }
} finally { $key.Dispose() }
