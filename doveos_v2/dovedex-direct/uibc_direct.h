/* DoveDeX Direct: UIBC keyboard and wheel packets for the wireless session.
 *
 * Layout sources (7 November 2026 offline review, no device test):
 * - HID keyboard report, generic key and generic scroll packets follow the
 *   byte layout decoded from HP's stock receiver wfd_dfb (send_hid_keyboard
 *   0xA3BB4, send_ge_kboard_ie 0xF2ED8, send_mouse_action scroll 0xF30F4).
 *   That receiver's keyboard was accepted against this same Android device phone.
 *   HP pads every UIBC packet to an even total length; this file does too.
 * - Mouse buttons/motion reuse dex-legacy/uibc.c (Samsung's own client layout,
 *   accepted over the native USB DeX path, same phone WFD/UIBC service).
 * All functions are pure and bounded; no I/O.
 */
#ifndef DOVEDEX_UIBC_DIRECT_H
#define DOVEDEX_UIBC_DIRECT_H
#include <stdint.h>
#include <string.h>

static inline void dd_put16(uint8_t *p,unsigned n){p[0]=(uint8_t)(n>>8);p[1]=(uint8_t)n;}

/* Generic scroll. vertical: type 6, else horizontal type 7.
 * Value bits 15-14 = 01 (notch units), bit 13 = direction, bits 12-0 = count.
 * HP sets bit 13 for a positive (wheel up / right) step. */
static inline int dd_uibc_scroll(uint8_t out[10],int vertical,int positive){
 memset(out,0,10);dd_put16(out+2,10);out[4]=vertical?6:7;dd_put16(out+5,2);
 dd_put16(out+7,0x4000u|(positive?0x2000u:0)|1u);return 10;
}
/* HIDC boot keyboard report: path USB(1), type keyboard(0), usage report(0). */
static inline int dd_uibc_hid_keyboard(uint8_t out[18],uint8_t modifiers,const uint8_t keys[6]){
 memset(out,0,18);out[1]=0x11;dd_put16(out+2,18);out[4]=1;out[5]=0;out[6]=0;dd_put16(out+7,8);
 out[9]=modifiers;memcpy(out+11,keys,6);return 18;
}
/* Generic key down (3) / up (4) with a 16-bit character code. */
static inline int dd_uibc_generic_key(uint8_t out[12],int down,unsigned code){
 if(!code||code>0xffff)return -1;
 memset(out,0,12);dd_put16(out+2,12);out[4]=down?3:4;dd_put16(out+5,5);dd_put16(out+8,code);return 12;
}

/* Linux input event code -> USB HID keyboard usage (inverse of the kernel's
 * hid_keyboard table for keys a laptop keyboard can produce). 0 = unmapped. */
static inline unsigned dd_linux_to_hid(unsigned c){
 static const uint8_t t[]={
  /*0*/0,0x29,0x1e,0x1f,0x20,0x21,0x22,0x23,0x24,0x25,0x26,0x27,0x2d,0x2e,0x2a,0x2b,
  /*16*/0x14,0x1a,0x08,0x15,0x17,0x1c,0x18,0x0c,0x12,0x13,0x2f,0x30,0x28,0,0x04,0x16,
  /*32*/0x07,0x09,0x0a,0x0b,0x0d,0x0e,0x0f,0x33,0x34,0x35,0,0x31,0x1d,0x1b,0x06,0x19,
  /*48*/0x05,0x11,0x10,0x36,0x37,0x38,0,0x55,0,0x2c,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,
  /*64*/0x3f,0x40,0x41,0x42,0x43,0x53,0x47,0x5f,0x60,0x61,0x56,0x5c,0x5d,0x5e,0x57,0x59,
  /*80*/0x5a,0x5b,0x62,0x63,0,0,0x64,0x44,0x45,0x87,0,0,0x8a,0x88,0x8b,0x8c,
  /*96*/0x58,0,0x54,0x46,0,0,0x4a,0x52,0x4b,0x50,0x4f,0x4d,0x51,0x4e,0x49,0x4c,
  /*112*/0,0x7f,0x81,0x80,0x66,0x67,0,0x48,0,0,0x90,0x91,0x89,0,0,0x65};
 return c<sizeof t?t[c]:0;
}
/* Modifier keys go only in the report's modifier byte. */
static inline unsigned dd_hid_modifier(unsigned c){
 switch(c){case 29:return 0x01;case 42:return 0x02;case 56:return 0x04;case 125:return 0x08;
  case 97:return 0x10;case 54:return 0x20;case 100:return 0x40;case 126:return 0x80;default:return 0;}
}
struct dd_keyboard{uint8_t modifiers;uint8_t keys[6];};
/* Apply one key transition. Returns 1 when the report changed, 0 when not
 * (repeat/unmapped/rollover overflow), never more than six ordinary keys. */
static inline int dd_keyboard_event(struct dd_keyboard *k,unsigned code,int down){
 unsigned m=dd_hid_modifier(code);
 if(m){uint8_t old=k->modifiers;if(down)k->modifiers|=(uint8_t)m;else k->modifiers&=(uint8_t)~m;return old!=k->modifiers;}
 unsigned u=dd_linux_to_hid(code);if(!u)return 0;
 int at=-1,free_slot=-1;
 for(int i=0;i<6;i++){if(k->keys[i]==u)at=i;if(!k->keys[i]&&free_slot<0)free_slot=i;}
 if(down){if(at>=0||free_slot<0)return 0;k->keys[free_slot]=(uint8_t)u;return 1;}
 if(at<0)return 0;
 for(int i=at;i<5;i++)k->keys[i]=k->keys[i+1];
 k->keys[5]=0;
 return 1;
}
static inline int dd_keyboard_held(const struct dd_keyboard *k){
 if(k->modifiers)return 1;
 for(int i=0;i<6;i++)if(k->keys[i])return 1;
 return 0;
}
/* Fallback when the phone selects generic keyboard only: US-layout character.
 * Arrows/function keys have no generic character code and are not sent. */
static inline unsigned dd_linux_to_char(unsigned c,int shift){
 static const char lower[]="\0\x1b" "1234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'`\0\\zxcvbnm,./";
 static const char upper[]="\0\x1b" "!@#$%^&*()_+\b\tQWERTYUIOP{}\n\0ASDFGHJKL:\"~\0|ZXCVBNM<>?";
 if(c==57)return ' ';
 if(c>=sizeof lower-1)return 0;
 return (unsigned char)(shift?upper[c]:lower[c]);
}
#endif
