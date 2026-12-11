/* Tests for rtk_low_delay.h against a copy of the stock decoder library file.
 * Usage: test-rtk-low-delay <path to libOMX.realtek.video.dec.so copy> */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include "rtk_low_delay.h"

static int failures;
static void expect(int ok,const char *what){printf("%s %s\n",ok?"PASS":"FAIL",what);if(!ok)failures++;}

int main(int argc,char **argv){
    if(argc!=2)return 2;
    FILE *f=fopen(argv[1],"rb");if(!f){perror("open");return 2;}
    static uint8_t image[262144];size_t n=fread(image,1,sizeof image,f);fclose(f);
    expect(n==175626,"library copy has the analysed size");

    expect(rtk_low_delay_field_vaddr(image)==0x318a4u,"analysed build resolves s_dec_config+40 at 0x318a4");

    uint8_t *copy=malloc(sizeof image);if(!copy)return 2;
    memcpy(copy,image,sizeof image);copy[RTK_LD_CODE_OFFSET+16]=0x20;
    expect(rtk_low_delay_field_vaddr(copy)==0,"different command immediate is refused");

    memcpy(copy,image,sizeof image);copy[RTK_LD_CODE_OFFSET+4]^=1;
    expect(rtk_low_delay_field_vaddr(copy)==0,"different address computation is refused");

    memcpy(copy,image,sizeof image);copy[RTK_LD_LITERAL_OFFSET]^=4;
    expect(rtk_low_delay_field_vaddr(copy)==0,"different literal is refused");

    memset(copy,0,sizeof image);
    expect(rtk_low_delay_field_vaddr(copy)==0,"empty image is refused");

    char why[96]="";
    expect(rtk_low_delay_apply(NULL,why,sizeof why)==0&&!strcmp(why,"component not located"),"missing component is declined without writing");

    /* A symbol in this test program is not the decoder: its image must be refused. */
    why[0]=0;expect(rtk_low_delay_apply((const void *)main,why,sizeof why)==0,"unrelated loaded image is declined");
    printf("unrelated image reason: %s\n",why);

    free(copy);
    printf(failures?"RTK_LOW_DELAY_TESTS_FAILED %d\n":"RTK_LOW_DELAY_TESTS_PASSED\n",failures);
    return failures!=0;
}
