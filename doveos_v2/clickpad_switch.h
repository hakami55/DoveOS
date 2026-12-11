#ifndef DOVE_CLICKPAD_SWITCH_H
#define DOVE_CLICKPAD_SWITCH_H
/* The count is only present on the first contact of a hybrid frame. A zero
 * count on the next contact does not release the shared physical switch.
 * Require a touching contact to begin a press; while held, another contact's
 * lift also must not release it. The actual switch bit and freshness do. */
static int dove_clickpad_pressed(const unsigned char b[10],int previous,double age){
    return (b[8]&1) && age>=0 && age<0.5 && ((b[0]&2)||previous==1);
}
#endif
