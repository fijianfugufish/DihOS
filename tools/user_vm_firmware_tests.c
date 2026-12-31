/* ARM64 production page-table code with EL1 register reads substituted.
 * Executes natively on ARM64 Windows; does not install hardware tables. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#define AARCH64_USER_VM_REGISTER_OVERRIDE 1
static uint64_t current_root,upper_root,current_tcr,current_mair=0xff;
static uint64_t read_ttbr0_el1(void){return current_root;}
static uint64_t read_ttbr1_el1(void){return upper_root;}
static uint64_t read_tcr_el1(void){return current_tcr;}
static uint64_t read_mair_el1(void){return current_mair;}
#include "../kernel/memory/aarch64_user_vm.c"

static void *pages[1024];
static unsigned live_pages;
static int fail_after=-1;
static char diagnostic[4096];
void *pmem_alloc_pages(uint64_t n)
{
    assert(n==1);if(fail_after==0)return 0;if(fail_after>0)--fail_after;
    for(unsigned i=0;i<1024;++i)if(!pages[i]){
        pages[i]=calloc(1,4096);assert(pages[i]);++live_pages;return pages[i];
    }
    return 0;
}
void pmem_free_pages(void *p,uint64_t n)
{
    assert(n==1);for(unsigned i=0;i<1024;++i)if(pages[i]==p){free(p);pages[i]=0;--live_pages;return;}assert(0);
}
uint64_t pmem_virt_to_phys(const void *p)
{for(unsigned i=0;i<1024;++i)if(pages[i]==p)return 0x100000ull+(uint64_t)i*4096;assert(0);return 0;}
void *pmem_phys_to_virt(uint64_t p)
{if(p<0x100000)return 0;uint64_t i=(p-0x100000)/4096;return i<1024&&pages[i]?(uint8_t *)pages[i]+(p&4095):0;}
int pmem_user_arena_available(uint64_t base,uint64_t bytes){(void)base;(void)bytes;return 0;}
void asm_dma_clean_range(const void *p,uint64_t n){(void)p;(void)n;}
void terminal_print(const char *s){size_t at=strlen(diagnostic),n=strlen(s);assert(at+n+1<sizeof(diagnostic));memcpy(diagnostic+at,s,n+1);}
void terminal_print_inline_hex64(uint64_t n){(void)n;}
void terminal_flush_log(void){}

static void check_denied(aarch64_user_vm *vm,uint64_t va)
{
    assert(aarch64_user_vm_check_buffer(vm,va,1,0)==-14&&aarch64_user_vm_check_execute(vm,va)==-14);
    uint64_t d[4];int level=aarch64_user_vm_describe(vm,va,d);assert(level>=0);
    if(!(d[level]&1u))return;
    unsigned deny_data=0u,deny_execute=0u;
    if(!(current_tcr&(1ull<<41)))for(int i=0;i<level;++i) {
        if(d[i]&A64_TABLE_NO_EL0)deny_data=1u;
        if(d[i]&A64_TABLE_UXN)deny_execute=1u;
    }
    assert(deny_data||!(d[level]&A64_AP_EL0_RW));
    assert(deny_execute||(d[level]&A64_DESC_UXN));
}

static void test_root_blocks(void)
{
    uint64_t *source=pmem_alloc_pages(1),before[512];
    source[1]=0x40000000ull|A64_DESC_VALID|A64_DESC_AF|A64_AP_EL0_RO;
    source[3]=0xc0000000ull|A64_DESC_VALID|A64_DESC_AF|A64_AP_EL0_RW;
    memcpy(before,source,sizeof(before));current_root=pmem_virt_to_phys(source);upper_root=0;
    current_tcr=25u|(1ull<<23);aarch64_user_vm vm;
    assert(!aarch64_user_vm_create(&vm)&&vm.owned_table_count==1);
    uint64_t *copy=pmem_phys_to_virt(vm.root_phys);
    assert(!(copy[1]&A64_AP_EL0_RW)&&(copy[1]&(1ull<<7))&&(copy[1]&A64_DESC_UXN));
    assert(!(copy[3]&A64_AP_EL0_RW));check_denied(&vm,0x40001000ull);
    uint64_t translated;assert(!aarch64_user_vm_translate(&vm,0x40001000ull,&translated)&&translated==0x40001000ull);
    assert(!aarch64_user_vm_map(&vm,0x140000000ull,0x200000ull,4096,AARCH64_USER_VM_READ|AARCH64_USER_VM_EXECUTE));
    assert(!aarch64_user_vm_check_execute(&vm,0x140000000ull));
    assert(!aarch64_user_vm_check_buffer(&vm,0x140000000ull,1,0));
    assert(aarch64_user_vm_check_buffer(&vm,0x140000000ull,1,1)==-14);
    assert(!memcmp(source,before,sizeof(before)));aarch64_user_vm_release(&vm);
    current_tcr|=1ull<<41;diagnostic[0]=0;
    assert(!aarch64_user_vm_create(&vm));check_denied(&vm,0x40001000ull);aarch64_user_vm_release(&vm);
    assert(live_pages==1&&!memcmp(source,before,sizeof(before)));
    source[1]&=~A64_AP_EL0_RW;source[3]&=~A64_AP_EL0_RW;
    assert(!aarch64_user_vm_create(&vm));check_denied(&vm,0x40001000ull);aarch64_user_vm_release(&vm);
    source[1]|=A64_DESC_UXN;source[3]|=A64_DESC_UXN;
    assert(!aarch64_user_vm_create(&vm));aarch64_user_vm_release(&vm);
    fail_after=0;assert(aarch64_user_vm_create(&vm)==-5&&!vm.root_phys);fail_after=-1;
    pmem_free_pages(source,1);assert(!live_pages);
}

static void test_shared_branches(void)
{
    uint64_t *source=pmem_alloc_pages(1),*l2=pmem_alloc_pages(1),*l3=pmem_alloc_pages(1);
    source[2]=pmem_virt_to_phys(l2)|3u;
    l2[0]=0x80000000ull|A64_DESC_AF|A64_AP_EL0_RW|1u;
    l2[1]=0x80200000ull|A64_DESC_AF|A64_AP_EL0_RO|1u;
    l2[2]=pmem_virt_to_phys(l3)|3u;
    l3[0]=0x80400000ull|A64_DESC_AF|A64_AP_EL0_RW|3u;
    l3[1]=0x80401000ull|A64_DESC_AF|A64_AP_EL0_RW|3u;
    uint64_t before_root[512],before_l2[512],before_l3[512];
    memcpy(before_root,source,4096);memcpy(before_l2,l2,4096);memcpy(before_l3,l3,4096);
    current_root=pmem_virt_to_phys(source);upper_root=0;current_tcr=25u|(1ull<<23);
    aarch64_user_vm vm;assert(!aarch64_user_vm_create(&vm)&&vm.owned_table_count==1);
    uint64_t *copy=pmem_phys_to_virt(vm.root_phys);assert(copy[2]&A64_TABLE_NO_EL0);
    check_denied(&vm,0x80400000ull);
    assert(!aarch64_user_vm_map(&vm,0x80401000ull,0x80401000ull,4096,AARCH64_USER_VM_READ|AARCH64_USER_VM_WRITE));
    assert(!aarch64_user_vm_check_buffer(&vm,0x80401000ull,1,1));
    check_denied(&vm,0x80400000ull);check_denied(&vm,0x80000000ull);check_denied(&vm,0x80200000ull);
    assert(!memcmp(source,before_root,4096)&&!memcmp(l2,before_l2,4096)&&!memcmp(l3,before_l3,4096));
    aarch64_user_vm_release(&vm);assert(live_pages==3);
    current_tcr|=1ull<<41;
    assert(!aarch64_user_vm_create(&vm)&&vm.owned_table_count==3);
    check_denied(&vm,0x80400000ull);
    assert(!aarch64_user_vm_map(&vm,0x80401000ull,0x80401000ull,4096,AARCH64_USER_VM_READ|AARCH64_USER_VM_WRITE));
    assert(!aarch64_user_vm_check_buffer(&vm,0x80401000ull,1,1));check_denied(&vm,0x80400000ull);
    assert(!memcmp(source,before_root,4096)&&!memcmp(l2,before_l2,4096)&&!memcmp(l3,before_l3,4096));
    aarch64_user_vm_release(&vm);fail_after=2;
    assert(aarch64_user_vm_create(&vm)==-5&&!vm.root_phys&&live_pages==3);fail_after=-1;
    /* Four-level native firmware maps receive the same private protection. */
    uint64_t *l0=pmem_alloc_pages(1);l0[0]=pmem_virt_to_phys(source)|3u;
    current_root=pmem_virt_to_phys(l0);current_tcr=16u|(1ull<<23);
    assert(!aarch64_user_vm_create(&vm));check_denied(&vm,0x80400000ull);
    assert(!aarch64_user_vm_map(&vm,0x4000000000ull,0x300000ull,4096,AARCH64_USER_VM_READ|AARCH64_USER_VM_EXECUTE));
    assert(!aarch64_user_vm_check_execute(&vm,0x4000000000ull));check_denied(&vm,0x80400000ull);
    aarch64_user_vm_release(&vm);pmem_free_pages(l0,1);
    pmem_free_pages(l3,1);pmem_free_pages(l2,1);pmem_free_pages(source,1);assert(!live_pages);
}

static void test_upper_audit(void)
{
    uint64_t *source=pmem_alloc_pages(1),*upper=pmem_alloc_pages(1),*child=pmem_alloc_pages(1);
    current_root=pmem_virt_to_phys(source);upper_root=pmem_virt_to_phys(upper);
    current_tcr=25u|(25ull<<16)|(2ull<<30);
    upper[0]=pmem_virt_to_phys(child)|3u|A64_TABLE_NO_EL0;
    child[0]=0x40000000ull|A64_AP_EL0_RW|A64_DESC_AF|1u;
    aarch64_user_vm vm;assert(aarch64_user_vm_create(&vm)==-6); /* inherited execute-only access */
    child[0]|=A64_DESC_UXN;
    assert(!aarch64_user_vm_create(&vm));aarch64_user_vm_release(&vm);
    child[0]&=~A64_DESC_UXN;upper[0]|=A64_TABLE_UXN;
    assert(!aarch64_user_vm_create(&vm));aarch64_user_vm_release(&vm);
    upper[0]&=~A64_TABLE_NO_EL0;diagnostic[0]=0;
    assert(aarch64_user_vm_create(&vm)==-6&&!vm.root_phys&&strstr(diagnostic,"TTBR1 permits EL0"));
    upper[0]|=A64_TABLE_NO_EL0;current_tcr|=1ull<<42;
    assert(aarch64_user_vm_create(&vm)==-6&&!vm.root_phys);
    current_tcr&=~(1ull<<42);current_tcr&=~(3ull<<30);diagnostic[0]=0;
    assert(aarch64_user_vm_create(&vm)==-6&&strstr(diagnostic,"unsupported translation layout"));
    assert(live_pages==3);pmem_free_pages(child,1);pmem_free_pages(upper,1);pmem_free_pages(source,1);
}

int main(void)
{
    test_root_blocks();test_shared_branches();test_upper_audit();assert(!live_pages);
    puts("PASS: native ARM64 VM firmware model: private EL1-only clones, COW isolation, 39/48-bit roots, explicit user RX/RW, HPD handling, shared upper audit and OOM cleanup");
    return 0;
}
