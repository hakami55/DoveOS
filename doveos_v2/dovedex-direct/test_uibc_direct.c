/* Offline checks for uibc_direct.h: keyboard state, tables and layouts. */
#include "uibc_direct.h"
#include <assert.h>
#include <stdio.h>
int main(void){
 struct dd_keyboard k={0};
 /* Ctrl+Shift+Left Meta+letters, rollover limit and release order. */
 assert(dd_keyboard_event(&k,29,1)==1&&k.modifiers==0x01);
 assert(dd_keyboard_event(&k,29,1)==0);
 assert(dd_keyboard_event(&k,54,1)==1&&k.modifiers==0x21);
 assert(dd_keyboard_event(&k,125,1)==1&&k.modifiers==0x29);
 unsigned codes[]={30,48,46,32,18,33,34};
 for(int i=0;i<6;i++)assert(dd_keyboard_event(&k,codes[i],1)==1);
 assert(dd_keyboard_event(&k,codes[6],1)==0); /* seventh key ignored, never reported */
 assert(k.keys[0]==0x04&&k.keys[1]==0x05&&k.keys[2]==0x06&&k.keys[5]==0x09);
 assert(dd_keyboard_event(&k,48,0)==1&&k.keys[1]==0x06&&k.keys[5]==0);
 assert(dd_keyboard_event(&k,48,0)==0);
 assert(dd_keyboard_held(&k));
 /* Unmapped key (KEY_MACRO 112, out of range 700) changes nothing. */
 assert(dd_keyboard_event(&k,112,1)==0&&dd_keyboard_event(&k,700,1)==0);
 /* Spot-check the Linux->HID table against the USB HID usage tables. */
 assert(dd_linux_to_hid(1)==0x29&&dd_linux_to_hid(28)==0x28&&dd_linux_to_hid(57)==0x2c);
 assert(dd_linux_to_hid(103)==0x52&&dd_linux_to_hid(108)==0x51&&dd_linux_to_hid(105)==0x50&&dd_linux_to_hid(106)==0x4f);
 assert(dd_linux_to_hid(59)==0x3a&&dd_linux_to_hid(68)==0x43&&dd_linux_to_hid(87)==0x44&&dd_linux_to_hid(88)==0x45);
 assert(dd_linux_to_hid(111)==0x4c&&dd_linux_to_hid(102)==0x4a&&dd_linux_to_hid(107)==0x4d&&dd_linux_to_hid(127)==0x65);
 assert(dd_linux_to_hid(44)==0x1d&&dd_linux_to_hid(16)==0x14&&dd_linux_to_hid(11)==0x27&&dd_linux_to_hid(2)==0x1e);
 for(unsigned c=0;c<128;c++)if(dd_hid_modifier(c))assert(dd_linux_to_hid(c)==0);
 /* Every letter maps to a distinct usage in 0x04..0x1d. */
 unsigned seen=0;const char *qwerty="qwertyuiopasdfghjklzxcvbnm";
 unsigned lin[]={16,17,18,19,20,21,22,23,24,25,30,31,32,33,34,35,36,37,38,44,45,46,47,48,49,50};
 for(int i=0;i<26;i++){unsigned u=dd_linux_to_hid(lin[i]);assert(u==(unsigned)(qwerty[i]-'a'+4));seen|=1u<<(u-4);}
 assert(seen==(1u<<26)-1);
 /* Generic character fallback. */
 assert(dd_linux_to_char(30,0)=='a'&&dd_linux_to_char(30,1)=='A'&&dd_linux_to_char(2,1)=='!');
 assert(dd_linux_to_char(28,0)=='\n'&&dd_linux_to_char(57,0)==' '&&dd_linux_to_char(103,0)==0&&dd_linux_to_char(53,1)=='?');
 uint8_t p[18];
 assert(dd_uibc_hid_keyboard(p,0x02,(const uint8_t[6]){4})==18&&p[1]==0x11&&p[3]==18&&p[4]==1&&p[8]==8&&p[9]==2&&p[11]==4&&p[17]==0);
 assert(dd_uibc_generic_key(p,1,0)==-1&&dd_uibc_generic_key(p,0,'z')==12&&p[4]==4&&p[9]=='z');
 assert(dd_uibc_scroll(p,0,0)==10&&p[4]==7&&p[7]==0x40&&p[8]==1);
 puts("uibc_direct checks passed");
 return 0;
}
