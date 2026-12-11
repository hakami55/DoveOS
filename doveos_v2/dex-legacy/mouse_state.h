/* SPDX-License-Identifier: GPL-2.0-or-later
 * Local physical button tracking. Reconcile lost releases before new input. */
#ifndef DEX_MOUSE_STATE_H
#define DEX_MOUSE_STATE_H
struct dex_mouse_state { unsigned held; };
typedef void (*dex_mouse_emit)(unsigned action,void *context);
static inline unsigned dex_mouse_bit(unsigned button){return button==1?1:button==3?2:button==2?4:0;}
static inline unsigned dex_mouse_up(unsigned bit){return bit==1?1:bit==2?3:5;}
static inline void dex_mouse_sync(struct dex_mouse_state *s,unsigned physical,dex_mouse_emit emit,void *context){
 unsigned lost=s->held&~physical;
 for(unsigned bit=1;bit<=4;bit<<=1)if(lost&bit)emit(dex_mouse_up(bit),context);
 s->held&=physical;
}
static inline void dex_mouse_button(struct dex_mouse_state *s,unsigned button,int down,unsigned physical,dex_mouse_emit emit,void *context){
 unsigned bit=dex_mouse_bit(button);if(!bit)return;
 dex_mouse_sync(s,physical,emit,context);
 if(down){if(s->held&bit)return;s->held|=bit;emit(dex_mouse_up(bit)+1,context);}
 else if(s->held&bit){s->held&=~bit;emit(dex_mouse_up(bit),context);}
}
static inline void dex_mouse_release(struct dex_mouse_state *s,dex_mouse_emit emit,void *context){dex_mouse_sync(s,0,emit,context);}
#endif
