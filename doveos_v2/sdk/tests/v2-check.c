#define _POSIX_C_SOURCE 200809L
#include "doveos.h"
#include <string.h>
#include <sys/wait.h>
static gint checks,failures,completed,released,heartbeat;
static GtkWidget *window;static guint pulse;
static gboolean quiet_done;
static void check(gboolean ok,const char *name){checks++;if(!ok){failures++;g_printerr("FAIL %s\n",name);}}
static void settle(void){gint64 end=g_get_monotonic_time()+150000;while(g_get_monotonic_time()<end){while(g_main_context_pending(NULL))g_main_context_iteration(NULL,FALSE);g_usleep(1000);}}
static gboolean tick(gpointer data){(void)data;heartbeat++;return TRUE;}
static void free_data(gpointer data){(void)data;released++;}
static void done(const char *out,const char *err,gint status,gboolean cancelled,gpointer data) {
 gint mode=GPOINTER_TO_INT(data);completed++;
 if(mode==0)check(!cancelled&&WIFEXITED(status)&&WEXITSTATUS(status)==0&&!strcmp(out,"ok")&&!strcmp(err,"error"),"Separate stdout/stderr and successful status");
 if(mode==1)check(cancelled,"Explicit cancel reported");
 if(mode==2)check(cancelled,"Timeout reported");
 if(mode==3)check(strlen(out)<DOVE_TASK_OUTPUT_LIMIT+64&&strstr(out,"Output truncated"),"Output bounded and truncation reported");
 if(mode==4)check(WIFEXITED(status)&&WEXITSTATUS(status)==7,"Nonzero exit status preserved");
 if(mode==5)quiet_done=TRUE;
}
static void sidebar_selected(gint id,gpointer data){*(gint*)data=id;}
static gboolean run(gpointer data) {
 (void)data;check(DOVEOS_SDK_VERSION_MAJOR==2,"SDK 2 version");
 DoveApp *app=dove_app_layout(window);GtkWidget *fields=dove_fields();dove_pack(app->content,fields,FALSE);
 dove_field(fields,"_Name",dove_textbox("Test"));dove_field(fields,"_Level",dove_numberbox(0,100,1));
 GtkWidget *box=dove_page();dove_pack(box,dove_label("Scrollable box"),FALSE);GtkWidget *scroll=dove_scroll(box);dove_pack(app->content,scroll,TRUE);
 check(GTK_IS_VIEWPORT(gtk_bin_get_child(GTK_BIN(scroll))),"Box gets viewport");
 gint selected=-1;GtkWidget *nav=dove_sidebar(sidebar_selected,&selected);dove_sidebar_add(nav,"First",10);dove_sidebar_add(nav,"Second",20);dove_pack(app->content,dove_scroll(nav),TRUE);
 check(dove_sidebar_select(nav,20)&&selected==20,"Sidebar ID selection and callback");check(!dove_sidebar_select(nav,99),"Unknown sidebar ID rejected");
 GtkListStore *store=gtk_list_store_new(3,G_TYPE_STRING,GDK_TYPE_PIXBUF,G_TYPE_BOOLEAN);GtkWidget *view=gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
 GtkTreeViewColumn *column=dove_table_text(view,"Name",0,TRUE);dove_table_toggle(view,"Enabled",2,NULL,NULL);
 check(gtk_tree_view_column_get_resizable(column)&&gtk_tree_view_column_get_expand(column),"Table sizing and expansion");
 GtkWidget *icons=dove_iconlist(GTK_TREE_MODEL(store),0,1);check(gtk_icon_view_get_text_column(GTK_ICON_VIEW(icons))==0,"Icon list text model");
 GtkWidget *vs=dove_scroll(view);check(gtk_bin_get_child(GTK_BIN(vs))==view,"Native scrollable view avoids viewport");dove_pack(app->content,vs,TRUE);dove_pack(app->content,dove_scroll(icons),TRUE);g_object_unref(store);
 GError *error=NULL;GtkWidget *fitted=NULL;GtkWidget *picture=dove_picture_fit("/etc/doveos/dove-start.png",31,23,&error);check(picture!=NULL&&!error,"Fitted image decoded");
 if(picture){fitted=gtk_bin_get_child(GTK_BIN(picture));GdkPixbuf *pix=gtk_image_get_pixbuf(GTK_IMAGE(gtk_bin_get_child(GTK_BIN(picture))));check(gdk_pixbuf_get_width(pix)<=31&&gdk_pixbuf_get_height(pix)<=23,"Image respects decoding bounds");dove_pack(app->header,picture,FALSE);}
 picture=dove_picture_fit("/tmp/does-not-exist-sdk2.png",30,30,&error);check(!picture&&error,"Image errors returned");g_clear_error(&error);
 gchar *root=g_dir_make_tmp("sdk2-prefs-XXXXXX",&error);check(root!=NULL,"Temporary test settings root");
 DovePreferences *prefs=dove_preferences_open("../bad",root,&error);check(!prefs&&error,"Settings path traversal rejected");g_clear_error(&error);
 prefs=dove_preferences_open("test-app",root,&error);check(prefs&&!error,"New preferences opened");
 if(prefs){check(dove_preferences_int(prefs,"Demo","size",42,0,100)==42,"Missing integer default");check(dove_preferences_bool(prefs,"Demo","on",TRUE),"Missing bool default");g_key_file_set_integer(prefs->values,"Demo","size",900);g_key_file_set_boolean(prefs->values,"Demo","on",FALSE);check(dove_preferences_save(prefs,&error),"Preferences saved");g_clear_error(&error);gchar *path=g_strdup(prefs->path);dove_preferences_free(prefs);prefs=dove_preferences_open("test-app",root,&error);check(prefs&&!error,"Preferences reload");check(dove_preferences_int(prefs,"Demo","size",42,0,100)==100&&!dove_preferences_bool(prefs,"Demo","on",TRUE),"Range clamp and boolean persistence");dove_preferences_free(prefs);g_file_set_contents(path,"[malformed",-1,NULL);prefs=dove_preferences_open("test-app",root,&error);check(!prefs&&error,"Corrupt preferences rejected without overwrite");g_clear_error(&error);g_unlink(path);gchar *dir=g_path_get_dirname(path);g_rmdir(dir);g_free(dir);g_free(path);}
 g_rmdir(root);g_free(root);
 GtkWidget *button=dove_action(app->actions,"_Test",NULL,NULL);dove_shortcut(window,button,"clicked","<Control>t");
 check(g_object_get_data(G_OBJECT(window),"dove-shortcuts")!=NULL,"Shortcut group owned by window");
 gtk_widget_show_all(window);settle();GtkAllocation a;gtk_widget_get_allocation(button,&a);check(a.width>=75&&a.height>=23,"Classic action button minimum");
 if(fitted){GdkPixbuf *corner=gdk_pixbuf_get_from_drawable(NULL,gtk_widget_get_window(fitted),NULL,0,0,0,0,1,1);GdkColor bg=gtk_widget_get_style(fitted)->bg[GTK_STATE_NORMAL];guchar *pixels=corner?gdk_pixbuf_get_pixels(corner):NULL;check(pixels&&abs(pixels[0]-(bg.red>>8))<=1&&abs(pixels[1]-(bg.green>>8))<=1&&abs(pixels[2]-(bg.blue>>8))<=1,"Padded image allocation clears its background");if(corner)g_object_unref(corner);}
 dove_window_fit(window,840,540);gtk_window_resize(GTK_WINDOW(window),600,450);settle();check(gtk_widget_get_realized(fields),"Native layout initialized");
 const char *invalid[]={"relative-command",NULL};check(!dove_task_start(window,invalid,0,done,NULL,free_data,&error)&&error,"Relative executables rejected");g_clear_error(&error);
 const char *missing[]={"/tmp/no-such-sdk2-program",NULL};check(!dove_task_start(window,missing,0,done,NULL,free_data,&error)&&error,"Spawn error returned without callback");g_clear_error(&error);
 const char *commands[]={"sleep 0.2; printf ok; printf error >&2","exec sleep 10","trap '' TERM; while :; do :; done","awk 'BEGIN{for(i=0;i<100000;i++)printf \"x\"}'","exit 7"};
 DoveTask *cancelled=NULL;
 for(gint i=0;i<5;i++){const char *argv[]={"/bin/sh","-c",commands[i],NULL};DoveTask *task=dove_task_start(window,argv,i==2?50:2000,done,GINT_TO_POINTER(i),free_data,&error);check(task&&!error,"Task started");if(i==1)cancelled=task;g_clear_error(&error);}
 check(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(window),"dove-busy-count"))==5,"Concurrent busy tasks counted");
 dove_task_cancel(cancelled);
 GtkWidget *owner=dove_form("Destroyed owner",100,100);g_object_ref_sink(owner);const char *argv[]={"/bin/sh","-c","exec sleep 10",NULL};DoveTask *dead=dove_task_start(owner,argv,2000,done,GINT_TO_POINTER(5),free_data,&error);check(dead&&!error,"Owner-destruction task started");gtk_widget_destroy(owner);g_object_unref(owner);g_clear_error(&error);
 gint64 deadline=g_get_monotonic_time()+5000000;
 while(released<6&&g_get_monotonic_time()<deadline){while(g_main_context_pending(NULL))g_main_context_iteration(NULL,FALSE);g_usleep(1000);}
 check(released==6&&completed==5&&!quiet_done,"All tasks cleaned; destroyed owner gets no callback");
 check(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(window),"dove-busy-count"))==0,"Busy state restored after all tasks");check(heartbeat>=4,"GUI heartbeat continues while child tasks run");
 g_print("SDK2_CHECK checks=%d failures=%d callbacks=%d released=%d heartbeat=%d\n",checks,failures,completed,released,heartbeat);
 g_source_remove(pulse);gtk_widget_destroy(window);gtk_main_quit();return FALSE;
}
int main(int argc,char **argv){gtk_init(&argc,&argv);window=dove_form("SDK 2 verification",700,520);pulse=g_timeout_add(100,tick,NULL);g_idle_add(run,NULL);gtk_main();return failures?1:0;}
