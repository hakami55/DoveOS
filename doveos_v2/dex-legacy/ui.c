/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "doveos.h"
#include "dove_ui_layout.h"
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <sys/wait.h>
#define BASE "/media/usb0/DoveOS-v2/DeX-Legacy"
#define RAM "/tmp/dex-legacy-native"
#define POINTER_SETTING "/media/usb0/DoveOS-v2/home/legacy-wireless-pointer-ms"
static GtkWidget *window,*status,*start_button,*wireless_button,*stop_button,*check_button,*dovedex_button,*advanced_button;
static GPid child;
static int checking,stopping,closing,wireless;
static void read_tail(const char *path,char *out,size_t cap){
 FILE *f=fopen(path,"r");out[0]=0;if(!f)return;
 if(!fseek(f,0,SEEK_END)){long n=ftell(f);if(n>0)fseek(f,n>(long)cap-1?n-(long)cap+1:0,SEEK_SET);}
 size_t n=fread(out,1,cap-1,f);out[n]=0;fclose(f);
}
static void say(const char *text){gtk_label_set_text(GTK_LABEL(status),text);}
static void sensitivity(void){gtk_widget_set_sensitive(start_button,!child);gtk_widget_set_sensitive(wireless_button,!child);gtk_widget_set_sensitive(check_button,!child);gtk_widget_set_sensitive(dovedex_button,!child);gtk_widget_set_sensitive(advanced_button,!child);gtk_widget_set_sensitive(stop_button,child&&!checking&&!stopping&&!wireless);}
static void advanced_clicked(GtkWidget *w,gpointer p){
 (void)w;(void)p;if(child)return;
 GtkWidget *dialog=gtk_dialog_new_with_buttons("DeX (legacy) - Advanced",GTK_WINDOW(window),GTK_DIALOG_MODAL|GTK_DIALOG_DESTROY_WITH_PARENT,GTK_STOCK_CANCEL,GTK_RESPONSE_CANCEL,GTK_STOCK_SAVE,GTK_RESPONSE_OK,NULL);
 dove_dialog_style(dialog,GTK_WINDOW(window),"DeX (legacy) - Advanced");
 GtkWidget *box=dove_panel(FALSE,9);gtk_container_set_border_width(GTK_CONTAINER(box),12);
 gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))),box,TRUE,TRUE,0);
 GtkWidget *group=ui_group(box,"Wireless DeX mouse updates");
 GtkWidget *normal=gtk_radio_button_new_with_label(NULL,"Standard - 16 ms (default)");
 GtkWidget *fast=gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(normal),"Fast - 8 ms");
 ui_pack(group,normal);ui_pack(group,fast);
 ui_pack(group,dove_label("Fast sends mouse movement updates more frequently.\nThe visible improvement may be small.\nThis changes update timing, not pointer travel speed."));
 ui_pack(box,dove_label("Applies the next time you start Wireless DeX.\nUSB DeX is unaffected."));
 GtkWidget *error_label=dove_label("");ui_pack(box,error_label);
 gchar *saved=NULL;
 if(g_file_get_contents(POINTER_SETTING,&saved,NULL,NULL)&&(!strcmp(saved,"8\n")||!strcmp(saved,"8")))gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(fast),TRUE);
 g_free(saved);gtk_widget_show_all(dialog);
 while(gtk_dialog_run(GTK_DIALOG(dialog))==GTK_RESPONSE_OK){
  gboolean use_fast=gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(fast));GError *error=NULL;
  if(g_file_set_contents(POINTER_SETTING,use_fast?"8\n":"16\n",-1,&error)){
   say(use_fast?"Saved: Wireless DeX mouse updates at 8 ms next connection.":"Saved: Wireless DeX mouse updates at 16 ms next connection.");break;
  }
  gtk_label_set_text(GTK_LABEL(error_label),error?error->message:"Could not save the mouse setting.");g_clear_error(&error);
 }
 gtk_widget_destroy(dialog);
}
static gboolean tick(gpointer unused){
 (void)unused;if(!child||checking||stopping||wireless)return TRUE;
 char text[4096],state[128];read_tail("/tmp/doveplayer/state",state,sizeof state);
 if(!strncmp(state,"Playing\n",8)){say("Streaming. Choose Exit DeX on the Samsung desktop to return.");return TRUE;}
 read_tail(RAM "/transport-live.log",text,sizeof text);
 if(strstr(text,"STOCK_SCREEN_ENABLE_SENT")||strstr(text,"PHONE_PERMISSION"))say("Unlock the phone and tap Start now when Samsung asks.");
 else if(strstr(text,"TX_STOCK_IDC_CONNECT"))say("Connecting to Samsung DeX...");
 return TRUE;
}
static void ended(GPid pid,gint code,gpointer unused){
 (void)unused;g_spawn_close_pid(pid);child=0;
 if(wireless){
  wireless=0;
  if(WIFEXITED(code)&&WEXITSTATUS(code)==0){gtk_main_quit();return;}
  char text[2048];read_tail(RAM "/wireless-launch.log",text,sizeof text);
  say(text[0]?text:"Wireless DeX could not start. See Details.");
  sensitivity();if(closing)gtk_main_quit();return;
 }
 if(checking){
  char text[4096];read_tail(RAM "/device.log",text,sizeof text);
  say(WIFEXITED(code)&&WEXITSTATUS(code)==0&&strstr(text,"CONN_DEVICE")?"Samsung USB connection detected. Ready to start.":"Connect a phone that supports Samsung DeX for PC by USB.");
 }else if(stopping||(WIFEXITED(code)&&WEXITSTATUS(code)==0))say("DeX stopped. If another start fails, reconnect the phone USB cable.");
 else {
  char text[8192];read_tail(RAM "/transport-live.log",text,sizeof text);
  if(strstr(text,"NO_SAMSUNG_CONN_DEVICE"))say("No DeX for PC USB interface. Check the cable and compatibility below.");
  else if(strstr(text,"IDC listener did not answer")||strstr(text,"TCP_CONNECT_NETWORK_ERROR=111"))say("Samsung did not answer. Unlock the phone and reconnect its USB cable.");
  else say("DeX could not continue. See Details; reconnect the phone before retrying.");
 }
 checking=stopping=0;sensitivity();if(closing)gtk_main_quit();
}
static void begin(int check){
 if(child)return;checking=check;stopping=wireless=0;
 gchar *args[]={"/usr/sbin/chroot","/proc/1/root","/bin/sh",BASE "/run.sh",check?"check":"start",NULL};
 GError *error=NULL;
 if(!g_spawn_async(NULL,args,NULL,G_SPAWN_DO_NOT_REAP_CHILD,NULL,NULL,&child,&error)){
  say(error->message);g_error_free(error);child=0;checking=0;sensitivity();return;
 }
 g_child_watch_add(child,ended,NULL);say(check?"Checking Samsung USB connection...":"Starting DeX. Unlock the phone and allow Start now.");sensitivity();
}
static void start_clicked(GtkWidget *w,gpointer p){(void)w;(void)p;begin(0);}
static void check_clicked(GtkWidget *w,gpointer p){(void)w;(void)p;begin(1);}
static void wireless_clicked(GtkWidget *w,gpointer p){
 (void)w;(void)p;if(child)return;
 GtkWidget *dialog=gtk_message_dialog_new(GTK_WINDOW(window),GTK_DIALOG_MODAL|GTK_DIALOG_DESTROY_WITH_PARENT,GTK_MESSAGE_QUESTION,GTK_BUTTONS_OK_CANCEL,"Start Wireless DeX?");
 gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog),"Save your DoveOS work first: desktop apps will close.\nDisconnect the phone USB from the dock, then select\nDeX on TV or monitor > HP Lap Dock on your phone.\nPress Ctrl+Alt+Shift+Q to return to DoveOS.");
 gint answer=gtk_dialog_run(GTK_DIALOG(dialog));gtk_widget_destroy(dialog);if(answer!=GTK_RESPONSE_OK)return;
 gchar *args[]={"/usr/sbin/chroot","/proc/1/root","/bin/sh",BASE "/wireless-request.sh","start",NULL};
 GError *error=NULL;wireless=1;checking=stopping=0;
 if(!g_spawn_async(NULL,args,NULL,G_SPAWN_DO_NOT_REAP_CHILD,NULL,NULL,&child,&error)){
  say(error->message);g_error_free(error);child=0;wireless=0;sensitivity();return;
 }
 g_child_watch_add(child,ended,NULL);say("Opening Wireless DeX. Select HP Lap Dock on the phone.");sensitivity();
}
static void dovedex_clicked(GtkWidget *w,gpointer p){
 (void)w;(void)p;if(child)return;
 const char *path="/media/usb0/DoveOS-v2/dovedex/launch.sh";
 if(access(path,R_OK)){say("DoveDeX is not installed on this DoveOS USB.");return;}
 gchar *args[]={"/bin/sh",(gchar*)path,NULL};GError *error=NULL;
 if(!g_spawn_async(NULL,args,NULL,0,NULL,NULL,NULL,&error)){
  say(error->message);g_error_free(error);return;
 }
 gtk_main_quit();
}
static void stop_clicked(GtkWidget *w,gpointer p){(void)w;(void)p;if(child&&!checking){stopping=1;kill(child,SIGTERM);say("Stopping DeX and restoring DoveOS...");sensitivity();}}
static void details(GtkWidget *w,gpointer p){
 (void)w;(void)p;GtkWidget *dialog=gtk_dialog_new_with_buttons("DeX (legacy) - Details",GTK_WINDOW(window),GTK_DIALOG_DESTROY_WITH_PARENT,GTK_STOCK_CLOSE,GTK_RESPONSE_CLOSE,NULL);
 dove_dialog_style(dialog,GTK_WINDOW(window),"DeX (legacy) - Details");
 GtkWidget *text=dove_textarea("");gtk_text_view_set_editable(GTK_TEXT_VIEW(text),FALSE);
 GString *all=g_string_new("DeX (legacy) Preview\nUSB: original Samsung DeX for PC protocol.\nWireless: phone's DeX on TV or monitor via HP's native receiver.\nH.264 hardware video; display output remains 720p.\nWireless startup may briefly stutter before settling.\n\n");
 const char *files[]={RAM "/wireless-launch.log","/tmp/doveos-dex-status",RAM "/live-launch.log",RAM "/transport-live.log",RAM "/player-live.log",RAM "/audio-live.log",NULL};
 for(int i=0;files[i];i++){char data[8192];read_tail(files[i],data,sizeof data);g_string_append_printf(all,"%s\n%s\n\n",files[i],data);}
 gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)),all->str,-1);g_string_free(all,TRUE);
 gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))),dove_scrolled(text,620,310),TRUE,TRUE,6);
 gtk_widget_show_all(dialog);gtk_dialog_run(GTK_DIALOG(dialog));gtk_widget_destroy(dialog);
}
static gboolean close_window(GtkWidget *w,GdkEvent *e,gpointer p){
 (void)w;(void)e;(void)p;if(child){closing=1;stopping=1;kill(child,SIGTERM);say("Closing DeX safely...");sensitivity();return TRUE;}
 gtk_main_quit();return TRUE;
}
static void close_clicked(GtkWidget *w,gpointer p){(void)w;(void)p;close_window(NULL,NULL,NULL);}
int main(int argc,char **argv){
 gtk_init(&argc,&argv);window=dove_form("DeX (legacy)",660,470);
 gtk_window_set_wmclass(GTK_WINDOW(window),"dex-legacy-ui","DeXLegacy");gtk_container_set_border_width(GTK_CONTAINER(window),12);
 GtkWidget *box=dove_panel(FALSE,9);gtk_container_add(GTK_CONTAINER(window),box);
 ui_header(box,"DeX (legacy)","Samsung DeX over USB or Wireless - Preview",NULL);
 GtkWidget *group=ui_group(box,"Connect your phone");
 ui_pack(group,dove_label("USB: connect and unlock the phone, start USB DeX, then allow Start now.\nWireless: disconnect phone USB, start Wireless DeX, then select\nDeX on TV or monitor > HP Lap Dock on the phone.\nPress Ctrl+Alt+Shift+Q to return; USB also supports Exit DeX."));
 GtkWidget *connections=dove_panel(TRUE,6);
 start_button=dove_button("Start USB DeX");wireless_button=dove_button("Start Wireless DeX");advanced_button=dove_button("Advanced...");
 dove_add(connections,start_button);dove_add(connections,wireless_button);dove_add(connections,advanced_button);ui_pack(group,connections);
 GtkWidget *compat=ui_group(box,"Phone compatibility");
 ui_pack(compat,dove_label("USB: eligible DeX for PC phones on One UI 1.x-6.x; model dependent.\nOne UI 7 or later has no DeX for PC. Try Wireless DeX or DoveDeX.\nWireless requires DeX on TV or monitor; tested on this Android device / One UI 2.x.\nOther models are untested. Initial wireless stutter may occur."));
 dovedex_button=dove_button("Open DoveDeX");ui_pack(compat,dovedex_button);
 status=ui_status(box,"Ready. Connect your Samsung phone.");
 GtkWidget *row=dove_panel(TRUE,6);stop_button=dove_button("Stop USB");check_button=dove_button("Check USB");
 GtkWidget *info=dove_button("Details"),*close=dove_button("Close");
 dove_add(row,stop_button);dove_add(row,check_button);dove_add(row,info);gtk_box_pack_end(GTK_BOX(row),close,FALSE,FALSE,0);ui_pack(box,row);
 g_signal_connect(start_button,"clicked",G_CALLBACK(start_clicked),NULL);g_signal_connect(stop_button,"clicked",G_CALLBACK(stop_clicked),NULL);
 g_signal_connect(check_button,"clicked",G_CALLBACK(check_clicked),NULL);g_signal_connect(info,"clicked",G_CALLBACK(details),NULL);g_signal_connect(close,"clicked",G_CALLBACK(close_clicked),NULL);
 g_signal_connect(dovedex_button,"clicked",G_CALLBACK(dovedex_clicked),NULL);
 g_signal_connect(wireless_button,"clicked",G_CALLBACK(wireless_clicked),NULL);
 g_signal_connect(advanced_button,"clicked",G_CALLBACK(advanced_clicked),NULL);
 g_signal_connect(window,"delete-event",G_CALLBACK(close_window),NULL);sensitivity();dove_timer(500,tick,NULL);gtk_widget_show_all(window);gtk_main();return 0;
}
