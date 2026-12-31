#include "process/dihos_process_report.h"

#if defined(__aarch64__)
#include <bearssl.h>
#include "dihos_module_trust_key.h"
#include "kwrappers/kfile.h"
#include "memory/aarch64_mmu_map.h"
#include "memory/pmem.h"
#include "terminal/terminal_api.h"

extern dihos_report_formatter dihos_report_module_formatter;

enum { MODULE_HEADER = 8, MODULE_SIGNATURE = 64, MODULE_PAGE = 4096 };
static uint8_t staging[3 * MODULE_PAGE];
static unsigned char public_key[65] = DIHOS_MODULE_PUBLIC_KEY;

static uint64_t read_le(const uint8_t *bytes, unsigned count)
{
    uint64_t result = 0;
    for (unsigned i = 0; i < count; ++i) result |= (uint64_t)bytes[i] << (8u * i);
    return result;
}

static int verified(uint32_t bytes)
{
    br_sha256_context hash;
    unsigned char digest[32];
    br_ec_public_key key = {BR_EC_secp256r1, public_key, sizeof(public_key)};
    br_sha256_init(&hash);
    br_sha256_update(&hash, staging, bytes);
    br_sha256_out(&hash, digest);
    return br_ecdsa_i31_vrfy_raw(&br_ec_prime_i31, digest, sizeof(digest), &key,
                               staging + bytes, MODULE_SIGNATURE) != 0;
}

static int load_image(const uint8_t *elf, uint32_t length)
{
    /* This ABI uses one read-only, relocation-free PT_LOAD at virtual zero. */
    if (length < 120 || read_le(elf, 4) != 0x464c457fu || elf[4] != 2 ||
        elf[5] != 1 || elf[6] != 1 || read_le(elf + 16, 2) != 3 ||
        read_le(elf + 18, 2) != 183 || read_le(elf + 20, 4) != 1 ||
        read_le(elf + 52, 2) != 64 || read_le(elf + 54, 2) != 56 ||
        read_le(elf + 56, 2) != 1)
        return -1;
    uint64_t header = read_le(elf + 32, 8);
    if (header < 64 || header > length - 56) return -1;
    const uint8_t *program = elf + header;
    uint64_t offset = read_le(program + 8, 8);
    uint64_t filesz = read_le(program + 32, 8);
    uint64_t entry = read_le(elf + 24, 8);
    if (read_le(program, 4) != 1 || read_le(program + 4, 4) != 5 ||
        read_le(program + 16, 8) != 0 || read_le(program + 48, 8) != MODULE_PAGE ||
        (offset & (MODULE_PAGE - 1)) || offset < MODULE_PAGE || offset > length ||
        filesz < 4 || filesz > MODULE_PAGE || filesz > length - offset ||
        read_le(program + 40, 8) != filesz || (entry & 3) || entry > filesz - 4)
        return -1;

    uint8_t *page = pmem_alloc_executable_pages(1);
    if (!page) return -2;
    for (uint32_t i = 0; i < MODULE_PAGE; ++i) page[i] = i < filesz ? elf[offset + i] : 0;
    if (aarch64_mmu_seal_kernel_code(page) != 0) {
        pmem_free_executable_pages(page, 1);
        return -2;
    }
    dihos_report_module_formatter = (dihos_report_formatter)(uintptr_t)(page + entry);
    return 0;
}

void dihos_report_load_module(void)
{
    if (public_key[0] != 4) {
        terminal_print("process-report: no enrolled module key; using built-in report");
        return;
    }
    KFile file;
    if (kfile_open(&file, "0:/OS/aa64/Modules/process-report.kmod", KFILE_READ) != 0) {
        terminal_warn("process-report: module absent; using built-in report");
        return;
    }
    uint64_t length = kfile_size(&file);
    uint32_t read = 0;
    int rc = -1;
    if (length >= MODULE_HEADER + 120 + MODULE_SIGNATURE && length <= sizeof(staging))
        rc = kfile_read(&file, staging, (uint32_t)length, &read);
    kfile_close(&file);
    if (rc || read != length || !verified(read - MODULE_SIGNATURE)) {
        terminal_warn("process-report: module read or signature failed; using built-in report");
        return;
    }
    if (read_le(staging, 4) != 0x54525044u || read_le(staging + 4, 4) != DIHOS_REPORT_ABI ||
        load_image(staging + MODULE_HEADER, read - MODULE_HEADER - MODULE_SIGNATURE) != 0) {
        terminal_warn("process-report: incompatible module or executable mapping; using built-in report");
        return;
    }
    terminal_success("process-report: signed module loaded");
}
#else
void dihos_report_load_module(void) {}
#endif
