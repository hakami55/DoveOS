#ifndef DEX_UIBC_H
#define DEX_UIBC_H
#include <stdint.h>
/* Convert validated KMS-style local mouse actions to Samsung's original
 * WFD generic SingleTouch packets. Returns 0 for actions kept on KMS. */
int dex_uibc_mouse(uint8_t out[18],unsigned event,unsigned x,unsigned y);
/* Preserve both contacts on motion while the synthetic right gesture is held. */
int dex_uibc_mouse_held(uint8_t out[18],unsigned event,unsigned x,unsigned y,unsigned held);
#endif
