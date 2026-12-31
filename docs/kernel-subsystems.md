# DiHOS kernel subsystem builds

The normal build caches kernel objects by architecture, configuration, and source path. Clang dependency files track included headers. The kernel relinks when its object list, linker inputs, or link settings change.

```powershell
# Compile only the ARM64 process target into the shared build cache
.\build.ps1 -ProjectRoot . -Subsystem process -ArmOnly

# Reuse cached objects and link the ARM64 kernel if anything changed
.\build.ps1 -ProjectRoot . -KernelOnly -ArmOnly
```

Target names follow the top-level `kernel` source folders. Top-level sources use `core`, and the two bundled TLS libraries use `bearssl` and `mbedtls`. Leave out `-ArmOnly` to include x64. `-Subsystem` only compiles objects. An existing kernel ELF, EFI binaries, and apps are untouched by that command.

## Process reporting module

Create a dedicated signing key once and enroll it with the first core build. Keep the private key on the build host. The example uses the ignored `build` directory.

```powershell
New-Item -ItemType Directory -Force build | Out-Null
.\tools\build_kernel_module.ps1 -InitializeKey -KeyPath build\dihos-modules.cng
.\build.ps1 -ProjectRoot . -KernelOnly -ArmOnly -ModuleKey build\dihos-modules.cng
```

Deploy that kernel and `OS\aa64\Modules\process-report.kmod` to the boot volume once. Normal ARM64 USB and Hyper-V packaging includes the module when present. The build keeps the enrolled public key in `build\dihos_module_trust_key.h`. If you clear `build`, reuse the original key to enroll it again.

For subsequent edits to `modules/process-report/format.c`, run this command, copy just the resulting `.kmod` to the same path on the boot volume, and reboot.

```powershell
.\build.ps1 -ProjectRoot . -Module process-report -ModuleKey build\dihos-modules.cng
```

`process list` displays native processes and SACX tasks. The ARM64 module adds a count line above the list. A missing or rejected module uses the built-in list, as does x64. Native IDs include the runtime slot and generation. Use the type and ID together when comparing records. Native memory shows committed heap when available. SACX memory includes its arena and tracked allocations. Task Manager uses the same snapshot and keeps built-in window controls in its **Kernel Apps** filter.

## Subsystem migration

The folder-based build targets cover the whole core today. Process reporting is the first separately deployed kernel module. Use this map to decide what can move next.

| Area | Dependency to preserve during extraction |
| --- | --- |
| `core`, `asm`, `memory`, `system` | Keep early entry, exception handling, memory setup, module admission, and CPU startup available from the boot core. Later services in these targets can extract independently. |
| `acpi`, `hardware_probes`, `pci`, `gpio`, `i2c`, `usb`, `hyperv`, `filesystem` | Keep the discovery and the storage path used to mount the boot volume available before disk modules load. Group device probes with the bus or driver they need until those interfaces are explicit. |
| `apps`, `terminal`, `shell`, `kwrappers`, `process` | Keep the early console, scheduling, and process ownership in the core. Extract desktop and reporting components behind explicit windowing, input, and snapshot interfaces. |
| `gpu`, `mesart`, `wifi`, `net`, `crypto`, `bearssl`, `mbedtls` | Start with optional components that already have a small interface. Resolve firmware, device, DMA, or protocol dependencies before moving initialization into a module. Module signature verification still needs its crypto routines in the core. |

For each extraction, define a versioned interface and startup dependencies, then prove that its old kernel can boot with a rebuilt compatible module and that its normal workflows still work. Keep mutually dependent code linked together until the dependency has a clear owner and interface.
