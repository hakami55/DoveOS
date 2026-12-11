/* DoveOS low-battery warning (2026-11-10). Started by Power/power-policy.sh
   inside the desktop namespace: battery-alert "<message>". One classic
   warning box, kept above other windows; OK closes it. No other actions. */
#include "doveos.h"
#include <string.h>
int main(int argc,char **argv){
 gtk_init(&argc,&argv);
 if(argc!=2||!argv[1][0]||strlen(argv[1])>400)return 2;
 GtkWidget *box=dove_messagebox(NULL,argv[1],GTK_MESSAGE_WARNING,GTK_BUTTONS_OK);
 gtk_window_set_title(GTK_WINDOW(box),"Battery - DoveOS");
 gtk_window_set_keep_above(GTK_WINDOW(box),TRUE);
 gtk_window_set_position(GTK_WINDOW(box),GTK_WIN_POS_CENTER);
 gtk_dialog_run(GTK_DIALOG(box));
 gtk_widget_destroy(box);
 return 0;
}
