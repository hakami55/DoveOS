/* Opt-in low-delay output for the stock Realtek OMX H.264 decoder.
 *
 * The stock component (libOMX.realtek.video.dec.so) opens the Coda9 VPU with
 * display reordering enabled. The 2026-10-28 live trial successfully disabled
 * reordering but did NOT meaningfully reduce measured submit-to-output delay;
 * do not attribute the observed ~120 ms to reordering or promise a latency gain.
 * See analysis/dex-decoder-delay-20261028/LIVE_TRIAL_20261028.txt, which
 * supersedes the earlier prediction in that study's RESULTS.txt.
 * The component contains a stock "disable reorder" path in StartDecode:
 * it sends VPU_DecGiveCommand(handle, 0x21) before sequence init when field 40
 * of its private s_dec_config block equals 1. Nothing in the stock build sets
 * that field. A separate input-prefill candidate is documented in
 * analysis/dex-latency-then-hevc-20261031/RESULTS.txt; it is not changed here.
 *
 * This helper sets that one field inside the caller's own process, after the
 * component has reached Executing (its config block is reset during the
 * Loaded->Idle transition) and before the first input buffer. It changes no
 * file, firmware or persistent setting. It refuses to write unless the loaded
 * code matches the analysed build byte for byte at the instructions that read
 * the field, and the field lies inside the component's writable segment.
 *
 * Only use it for streams without picture reordering (H.264 POC type 2 or
 * max_num_reorder_frames 0); otherwise pictures would leave in decode order.
 */
#ifndef RTK_LOW_DELAY_H
#define RTK_LOW_DELAY_H
#ifndef _GNU_SOURCE
#error "Define _GNU_SOURCE before any include (dladdr, dl_iterate_phdr)."
#endif
#include <dlfcn.h>
#include <link.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Analysed build: SHA-256 54e0a510ef05c57865ce3dd51cdb94f3824ce7719301b8419a1ec866e1331fe7,
 * 175626 bytes. Offsets are ELF virtual addresses (first PT_LOAD maps offset 0 at 0). */
#define RTK_LD_CODE_OFFSET 0x148d2u   /* ldr.w r3,[pc,#0x818]; add r3,pc; ldr r3,[r3,#40]; cmp; bne; ... movs r1,#0x21 */
#define RTK_LD_PC_OFFSET 0x148dau     /* Thumb PC value used by "add r3,pc" */
#define RTK_LD_LITERAL_OFFSET 0x150ecu
#define RTK_LD_LITERAL_VALUE 0x0001cfa2u
#define RTK_LD_FIELD 40u
#define RTK_LD_DATA_VADDR 0x31218u    /* writable PT_LOAD that holds s_dec_config (.bss part) */
#define RTK_LD_DATA_MEMSZ 0x317cu

static const uint8_t rtk_ld_code[20]={0xdf,0xf8,0x18,0x38,0x7b,0x44,0x9b,0x6a,0x8b,0x42,
                                     0x09,0xd1,0xdb,0xf8,0x18,0x00,0x21,0x21,0xf2,0xf7};

/* Pure check against an image whose ELF vaddr 0 is at `image`. Returns the
 * field's vaddr, or 0 when the code does not match the analysed build. */
static uint32_t rtk_low_delay_field_vaddr(const uint8_t *image){
    if(memcmp(image+RTK_LD_CODE_OFFSET,rtk_ld_code,sizeof rtk_ld_code))return 0;
    uint32_t literal;memcpy(&literal,image+RTK_LD_LITERAL_OFFSET,sizeof literal);
    if(literal!=RTK_LD_LITERAL_VALUE)return 0;
    uint32_t field=literal+RTK_LD_PC_OFFSET+RTK_LD_FIELD;
    if(field<RTK_LD_DATA_VADDR||field+4>RTK_LD_DATA_VADDR+RTK_LD_DATA_MEMSZ)return 0;
    return field;
}

struct rtk_ld_search {uintptr_t base;int code_segment,writable_segment;};
static int rtk_ld_segment(struct dl_phdr_info *info,size_t size,void *data){
    (void)size;struct rtk_ld_search *s=data;
    if(info->dlpi_addr!=s->base)return 0;
    for(int i=0;i<info->dlpi_phnum;i++){
        const ElfW(Phdr) *p=&info->dlpi_phdr[i];
        if(p->p_type!=PT_LOAD)continue;
        /* Code is read only after its mapping is known to cover the checked bytes. */
        if(p->p_vaddr==0&&(p->p_flags&PF_X)&&p->p_filesz>=RTK_LD_LITERAL_OFFSET+4)s->code_segment=1;
        if((p->p_flags&PF_W)&&p->p_vaddr==RTK_LD_DATA_VADDR&&p->p_memsz==RTK_LD_DATA_MEMSZ)s->writable_segment=1;
    }
    return 1;
}

/* `symbol` must be an address inside the loaded component (for example its
 * RTKHwOmx_constructor). Returns 1 when applied, 0 when declined (a message
 * explains why), and never fails the caller's session. */
static int rtk_low_delay_apply(const void *symbol,char *why,size_t why_size){
    Dl_info info;
    if(!symbol||!dladdr(symbol,&info)||!info.dli_fbase){snprintf(why,why_size,"component not located");return 0;}
    const uint8_t *image=info.dli_fbase;
    struct rtk_ld_search search={(uintptr_t)image,0,0};dl_iterate_phdr(rtk_ld_segment,&search);
    if(!search.code_segment||!search.writable_segment){snprintf(why,why_size,"decoder segment layout differs");return 0;}
    uint32_t field=rtk_low_delay_field_vaddr(image);
    if(!field){snprintf(why,why_size,"decoder build differs from the analysed build");return 0;}
    volatile uint32_t *flag=(volatile uint32_t *)(uintptr_t)(image+field);
    if(*flag!=0){snprintf(why,why_size,"reorder switch already %u",(unsigned)*flag);return *flag==1;}
    *flag=1;__sync_synchronize();
    snprintf(why,why_size,"reorder disabled before sequence init");return 1;
}
#endif
