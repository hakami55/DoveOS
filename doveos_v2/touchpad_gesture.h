#ifndef DOVE_TOUCHPAD_GESTURE_H
#define DOVE_TOUCHPAD_GESTURE_H
#include <linux/input.h>
#include <stdlib.h>
#include <string.h>

/* Shared by the CPU desktop bridge and GPU desktop input process.
 * Track each contact independently: ABS_X/Y may describe the stationary thumb.
 * Slot lifetime follows Linux's type-B multitouch protocol. */
#define DOVE_PAD_SLOTS 5
typedef struct {
    int active, valid, previous, x, y, px, py;
} DovePadContact;
typedef struct {
    DovePadContact contacts[DOVE_PAD_SLOTS];
    int slot, mt_seen, dropped;
    int touching, held, physical, two, sawtwo, moving, scroll, travel;
    int hx, hy, x, y, dx, dy, pdx, pdy, rx, ry;
    long touched, last_press;
} DovePad;
typedef struct { int x, y, wheel, tap; } DovePadOutput;

static void dove_pad_hold(DovePad *s, int held, long now) {
    held=held!=0;
    if(held!=s->held)s->pdx=s->pdy=s->rx=s->ry=0;
    s->held=held;
    if(held){s->physical=1;s->last_press=now;}
}

static DovePadOutput dove_pad_event(DovePad *s, unsigned type, unsigned code,
                                    int value, long now, int reversed) {
    DovePadOutput out={0};
    if(type==EV_SYN && code==SYN_DROPPED){
        memset(s->contacts,0,sizeof s->contacts);
        s->dx=s->dy=s->pdx=s->pdy=s->rx=s->ry=s->hx=s->hy=0;
        s->physical=1;s->dropped=1;return out;
    }
    if(s->dropped){if(type==EV_SYN&&code==SYN_REPORT)s->dropped=0;return out;}
    if(type==EV_ABS && code==ABS_MT_SLOT){
        s->slot=value>=0&&value<DOVE_PAD_SLOTS?value:-1;return out;
    }
    if(type==EV_ABS && code==ABS_MT_TRACKING_ID){
        s->mt_seen=1;
        if(s->slot>=0){
            DovePadContact *c=&s->contacts[s->slot];
            memset(c,0,sizeof *c);c->active=value>=0;
        }
        return out;
    }
    if(type==EV_ABS && (code==ABS_MT_POSITION_X||code==ABS_MT_POSITION_Y)){
        if(s->slot>=0){
            DovePadContact *c=&s->contacts[s->slot];
            if(code==ABS_MT_POSITION_X){c->x=value;c->valid|=1;}
            else{c->y=value;c->valid|=2;}
        }
        return out;
    }
    if(type==EV_KEY && code==BTN_TOUCH){
        if(value && !s->touching){
            s->touching=1;s->hx=s->hy=s->dx=s->dy=s->pdx=s->pdy=0;
            s->moving=s->sawtwo=s->scroll=s->travel=s->rx=s->ry=0;
            s->physical=s->held;s->touched=now;
        }else if(!value && s->touching){
            if(!s->moving&&!s->physical&&!s->held&&!s->scroll&&s->travel<80&&
               now-s->touched<700 && (!s->last_press||now-s->last_press>=150))
                out.tap=s->sawtwo?3:1;
            s->touching=0;s->two=0;s->hx=s->hy=s->dx=s->dy=0;
        }
        return out;
    }
    if(type==EV_KEY && code==BTN_TOOL_DOUBLETAP){
        s->two=value!=0;if(s->two){s->sawtwo=1;s->dx=s->dy=0;}return out;
    }
    if(type==EV_ABS && s->touching && code==ABS_X){
        if(s->hx){s->dx+=value-s->x;s->travel+=abs(value-s->x);}
        s->x=value;s->hx=1;return out;
    }
    if(type==EV_ABS && s->touching && code==ABS_Y){
        if(s->hy){s->dy+=value-s->y;s->travel+=abs(value-s->y);}
        s->y=value;s->hy=1;return out;
    }
    if(type!=EV_SYN||code!=SYN_REPORT)return out;

    int dx=s->dx,dy=s->dy;
    if(s->held){
        s->physical=1;s->last_press=now;s->pdx=s->pdy=0;
        if(s->mt_seen){
            int distance=0;dx=dy=0;
            for(int i=0;i<DOVE_PAD_SLOTS;i++){
                DovePadContact *c=&s->contacts[i];
                if(!c->active||c->valid!=3||!c->previous)continue;
                int cx=c->x-c->px,cy=c->y-c->py,d=abs(cx)+abs(cy);
                if(d>distance){distance=d;dx=cx;dy=cy;}
            }
        }
        /* Preserve the held button; only motion is generated here. New
         * contacts establish an origin, never a jump from the other finger. */
        if(s->touching){
            s->moving=1;s->rx+=dx*60;s->ry+=dy*60;
            out.x=s->rx/100;out.y=s->ry/100;
            s->rx-=out.x*100;s->ry-=out.y*100;
        }
    }else if(s->touching && s->two){
        s->pdy+=dy;
        while(abs(s->pdy)>=30){
            int direction=s->pdy>0?1:-1;
            out.wheel+=direction*(reversed?1:-1);
            s->pdy-=direction*30;s->scroll=1;
        }
    }else if(s->touching && !s->sawtwo){
        if(!s->moving){
            s->pdx+=dx;s->pdy+=dy;int distance=abs(s->pdx)+abs(s->pdy);
            if(distance>=28){s->moving=1;dx=s->pdx*(distance-28)/distance;dy=s->pdy*(distance-28)/distance;}
            else dx=dy=0;
        }
        if(s->moving){
            s->rx+=dx*60;s->ry+=dy*60;out.x=s->rx/100;out.y=s->ry/100;
            s->rx-=out.x*100;s->ry-=out.y*100;
        }
    }
    for(int i=0;i<DOVE_PAD_SLOTS;i++){
        DovePadContact *c=&s->contacts[i];
        c->previous=c->active&&c->valid==3;c->px=c->x;c->py=c->y;
    }
    s->dx=s->dy=0;return out;
}
#endif
