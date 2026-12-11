#define _POSIX_C_SOURCE 200809L
#include "doveos.h"
#include <glib/gstdio.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/wait.h>

static GtkWidget *window, *mode, *pages, *guide, *status, *start_button;
static GtkWidget *codec, *rate, *fps, *size, *audio, *audio_delay, *endpoint, *phone_screen_off, *desktop_type, *sound_output;
static GtkWidget *endpoint_row;
static GKeyFile *preferences;
static gchar *settings_path;
static const char *modes[] = {"USB", "Wi-Fi"};
static const char *codecs[] = {"H.264", "HEVC / H.265"};
static const char *sizes[] = {"1280 x 720", "1920 x 1080"};
static const char *desktop_types[] = {"Full DeX (simulated monitor)", "Light DeX (no phone preview)"};
static const char *sound_outputs[] = {"Dock speakers", "Phone", "Dock and phone"};
static const char *groups[] = {"usb-adb", "wifi-adb"};
static int previous_mode;
static gboolean loading;
static GPid backend_pid;
static guint backend_timeout;
static gboolean backend_timed_out;
static GtkWidget *details,*open_button;
static GtkWidget *wifi_setup_button,*prepare_button,*restore_button,*find_button;
static gboolean preparing_wifi,preparing_desktop,restoring_desktop,left_mode,finding_phone;
static guint backend_poll;
static int backend_out=-1;
static GString *backend_text;
static int test_result;
static const char *preview_path;

static int selected(void) { return MAX(0, gtk_combo_box_get_active(GTK_COMBO_BOX(mode))); }
static void notice(const char *text) { gtk_label_set_text(GTK_LABEL(status), text); }
static void set_guide(int choice) {
    gtk_label_set_text(GTK_LABEL(guide), choice == 0 ?
        "1.  Plug the phone into a RIGHT-side USB port with a data cable.\n"
        "2.  Unlock the phone. If it asks about USB debugging, tap Allow.\n"
        "3.  Press Start DeX."
        :
        "1.  Put the phone and the dock on the same Wi-Fi (5 GHz is best).\n"
        "2.  On the phone's hotspot: press Find phone. Otherwise, first time or after a phone restart: Tools > Set up Wi-Fi (USB once).\n"
        "3.  Press Start DeX.");
}
static void store_profile(int index) {
    const char *group = groups[index];
    g_key_file_set_integer(preferences, group, "codec", gtk_combo_box_get_active(GTK_COMBO_BOX(codec)));
    g_key_file_set_integer(preferences, group, "bitrate-mbps", gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(rate)));
    g_key_file_set_integer(preferences, group, "fps-limit", gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fps)));
    g_key_file_set_integer(preferences, group, "resolution", gtk_combo_box_get_active(GTK_COMBO_BOX(size)));
    g_key_file_set_boolean(preferences, group, "audio", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(audio)));
    g_key_file_set_integer(preferences,group,"audio-delay-ms",gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(audio_delay)));
    g_key_file_set_boolean(preferences,group,"phone-screen-off",gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(phone_screen_off)));
    g_key_file_set_integer(preferences,group,"desktop-type",gtk_combo_box_get_active(GTK_COMBO_BOX(desktop_type)));
    g_key_file_set_integer(preferences,group,"sound-output",gtk_combo_box_get_active(GTK_COMBO_BOX(sound_output)));
    if (index == 1) g_key_file_set_string(preferences, group, "endpoint", gtk_entry_get_text(GTK_ENTRY(endpoint)));
}
static int read_int(const char *group, const char *key, int fallback, int minimum, int maximum) {
    GError *error = NULL;
    int value = g_key_file_get_integer(preferences, group, key, &error);
    if (error) { g_error_free(error); return fallback; }
    return CLAMP(value, minimum, maximum);
}
static void load_profile(int index) {
    loading = TRUE;
    const char *group = groups[index];
    gtk_combo_box_set_active(GTK_COMBO_BOX(codec), read_int(group, "codec", 1, 0, 1));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(rate), read_int(group, "bitrate-mbps", 8, 1, 20));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(fps), read_int(group, "fps-limit", 60, 15, 60));
    gtk_combo_box_set_active(GTK_COMBO_BOX(size), read_int(group, "resolution", 1, 0, 1));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(audio), !g_key_file_has_key(preferences, group, "audio", NULL) || g_key_file_get_boolean(preferences, group, "audio", NULL));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(audio_delay),read_int(group,"audio-delay-ms",0,0,250));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(phone_screen_off),g_key_file_get_boolean(preferences,group,"phone-screen-off",NULL));
    gtk_combo_box_set_active(GTK_COMBO_BOX(desktop_type),read_int(group,"desktop-type",0,0,1));
    gtk_combo_box_set_active(GTK_COMBO_BOX(sound_output),g_key_file_has_key(preferences,group,"sound-output",NULL)?read_int(group,"sound-output",0,0,2):gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(audio))?0:1);
    gchar *address = g_key_file_get_string(preferences, groups[1], "endpoint", NULL);
    gtk_entry_set_text(GTK_ENTRY(endpoint), address ? address : ""); g_free(address);
    loading = FALSE;
}
static void choose_mode(GtkComboBox *box, gpointer data) {
    (void)box; (void)data;
    if (!loading) store_profile(previous_mode);
    int choice = selected(); previous_mode = choice; load_profile(choice); set_guide(choice);
    GtkWidget *quality = gtk_notebook_get_nth_page(GTK_NOTEBOOK(pages), 1);
    gtk_widget_set_sensitive(quality, TRUE);
    gtk_widget_set_sensitive(endpoint, choice == 1);
    if (choice == 1) gtk_widget_show(endpoint_row); else gtk_widget_hide(endpoint_row);
    notice("Ready. Follow the steps above.");
}
static gboolean save_preferences(void) {
    store_profile(selected());
    g_key_file_set_integer(preferences,"general","connection",selected());
    gchar *directory = g_path_get_dirname(settings_path);
    if (g_mkdir_with_parents(directory, 0700) < 0) { notice("Could not create the settings folder."); g_free(directory); return FALSE; }
    g_free(directory);
    gsize length; gchar *text = g_key_file_to_data(preferences, &length, NULL);
    GError *error = NULL;
    gboolean ok = g_file_set_contents(settings_path, text, length, &error);
    g_free(text);
    if (!ok) { notice(error->message); g_error_free(error); return FALSE; }
    notice("Settings saved."); return TRUE;
}
static void save_clicked(GtkWidget *widget, gpointer data) { (void)widget; (void)data; save_preferences(); }
static void set_preset(GtkWidget *widget, gpointer data) {
    (void)widget; int preset = GPOINTER_TO_INT(data);
    gtk_combo_box_set_active(GTK_COMBO_BOX(codec), preset==0?0:1);
    gtk_combo_box_set_active(GTK_COMBO_BOX(size), preset==2?1:0);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(rate), preset == 2 ? 8 : preset == 1 ? 6 : 4);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(fps), preset==0?30:60);
    notice("Preset chosen. Press Save settings.");
}
static gboolean expire_backend(gpointer data) {
    (void)data; backend_timeout=0;backend_timed_out=TRUE;
    if(backend_pid) kill(backend_pid,SIGTERM);
    return FALSE;
}
static gboolean read_backend(gpointer unused){
 (void)unused;if(backend_out<0)return FALSE;char buffer[2048];ssize_t n;gboolean changed=FALSE;
 while((n=read(backend_out,buffer,sizeof buffer))>0){if(backend_text->len<16384)g_string_append_len(backend_text,buffer,MIN(n,16384-(gssize)backend_text->len));changed=TRUE;}
 if(changed)gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(details)),backend_text->str,-1);
 return TRUE;
}
typedef struct { const char *find; const char *say; } Hint;
static const Hint error_hints[] = {
 {"Not authorized yet","Unlock the phone and tap Allow on the USB debugging message. Then press Check connection."},
 {"Connect one USB debugging device","Connect only one phone by USB."},
 {"Connect an authorized USB","Plug the phone into a right-side USB port with a data cable, unlock it and allow USB debugging."},
 {"Connect the Android device with a USB","Plug the phone in with a USB data cable first."},
 {"No authorized device at","Can't reach the phone over Wi-Fi. Check that both are on the same Wi-Fi and the phone is unlocked. After a phone restart, use Tools > Set up Wi-Fi."},
 {"Wi-Fi ADB is not authorized","Can't reach the phone over Wi-Fi. Keep the USB cable in, tap Allow on the phone, and set up Wi-Fi again."},
 {"identity differs","A different phone answered. Set up Wi-Fi again with the USB cable."},
 {"No unique device address","Couldn't find the phone on the dock's Wi-Fi. Put both on the same Wi-Fi and try again."},
 {"IPv4 address","Enter the phone address like 192.168.1.20:5555, or use Tools > Set up Wi-Fi."},
 {"Add the port","Add the port to the address, for example 192.168.1.20:5555."},
 {"The port must be","Add the port to the address, for example 192.168.1.20:5555."},
 {"A viewer is already active","DeX is already open. Press Ctrl+Alt+Shift+Q to close it first."},
 {"Close the active DeX stream","DeX is already open. Press Ctrl+Alt+Shift+Q to close it first."},
 {"Close DeX Legacy","Close DeX Legacy first, then try again."},
 {"Stop video playback","Stop the video player first, then try again."},
 {"Left USB-C mode is already running","Left USB-C mode is already running."},
 {"needs Android 10 or newer","This phone's Android is too old for DeX. Android 10 or newer is needed."},
 {"needs preparation","This phone needs a one-time setup: plug in USB, then Tools > Prepare phone desktop."},
 {"Choose Prepare Android desktop","This phone needs a one-time setup: plug in USB, then Tools > Prepare phone desktop."},
 {"Choose Restore desktop setup","An earlier setup was interrupted. Use Tools > Undo setup."},
 {"HDMI mode","On the phone open Settings > Connections > More connection settings > HDMI mode, choose Samsung DeX, then try again."},
 {"has not come back yet","Wait for the phone to restart, unlock it, then press Prepare phone desktop again."},
 {"supports up to 20","Choose lower quality in Settings (up to 20 Mb/s and 60 FPS)."},
 {"verification failed","DoveDeX files could not be checked. Restart the dock; if it happens again, reinstall DoveDeX."},
 {"ADB server startup failed","The connection service didn't start. Close DoveDeX, open it again and retry."},
 {"did not stop","The connection service didn't start. Close DoveDeX, open it again and retry."},
 {"Unlock the phone","Unlock the phone and try again."},
 {"nlock it","Unlock the phone and try again."},
 {NULL,NULL}};
static const Hint ok_hints[] = {
 {"LEFT_MODE_STARTED","DoveOS closes in about 30 seconds. Then plug the phone into the LEFT USB-C."},
 {"DOVEDEX_WIFI_ENDPOINT=","Wi-Fi is ready. Unplug the USB cable and press Start DeX."},
 {"DOVEDEX_SETUP_RESTART_REQUIRED=1","Restart the phone once, unlock it, then press Start DeX."},
 {"Restart the PHONE once","Restart the phone once, unlock it, then press Start DeX."},
 {"Viewer closed","DeX closed. DoveOS is still running."},
 {"settings restored","Phone settings are back to how they were."},
 {"setting restored","Phone settings are back to how they were."},
 {"preparation is complete","Setup done. Press Start DeX."},
 {"already prepared","Setup done. Press Start DeX."},
 {"No special preparation","No setup needed for this phone. Press Start DeX."},
 {"is ready to try","Setup done. Press Start DeX."},
 {"already enabled","Setup done. Press Start DeX."},
 {"Connected and authorized","Phone connected. Press Start DeX."},
 {"Verified Wi-Fi connection","Phone connected over Wi-Fi. Press Start DeX."},
 {NULL,NULL}};
static const char *friendly(gboolean ok){
 for(const Hint *t=ok?ok_hints:error_hints;t->find;t++)if(strstr(backend_text->str,t->find))return t->say;
 return ok?"Done.":"That didn't work. Open Technical details below to see why.";
}
static void finish_backend(GPid pid,gint result,gpointer unused){
 (void)unused;if(backend_timeout){g_source_remove(backend_timeout);backend_timeout=0;}
 if(backend_poll){g_source_remove(backend_poll);backend_poll=0;}
 read_backend(NULL);if(backend_out>=0){close(backend_out);backend_out=-1;}
 gboolean ok=WIFEXITED(result)&&WEXITSTATUS(result)==0;
 notice(backend_timed_out?"That took too long. Check the phone and try again.":friendly(ok));
 backend_pid=0;g_spawn_close_pid(pid);gtk_widget_set_sensitive(start_button,TRUE);dove_pointer(window,GDK_LEFT_PTR);
 gtk_widget_set_sensitive(open_button,TRUE);
 gtk_widget_set_sensitive(mode,TRUE);
 gtk_widget_set_sensitive(wifi_setup_button,TRUE);
 gtk_widget_set_sensitive(prepare_button,TRUE);
 gtk_widget_set_sensitive(restore_button,TRUE);
 gtk_widget_set_sensitive(find_button,TRUE);
 if(finding_phone&&!backend_timed_out){
  const char *marker=strstr(backend_text->str,"DOVEDEX_HOTSPOT_ENDPOINT=");
  gchar *found=NULL;
  if(marker){const char *at=marker+strlen("DOVEDEX_HOTSPOT_ENDPOINT=");size_t n=strcspn(at,"\r\n");if(n>0&&n<64)found=g_strndup(at,n);}
  if(ok&&found){
   gtk_entry_set_text(GTK_ENTRY(endpoint),found);
   if(save_preferences()){gchar *say=g_strdup_printf("Phone found at %s and saved. Press Start DeX.",found);notice(say);g_free(say);}
  }else if(strstr(backend_text->str,"HOTSPOT_NO_GATEWAY"))notice("The dock is not on a Wi-Fi network. Connect it to the phone's hotspot first.");
  else{gchar *say=g_strdup_printf("No phone answered at %s. Check the dock is on the phone's hotspot. If the phone restarted, plug in USB once and use Tools > Set up Wi-Fi.",found?found:"the hotspot");notice(say);g_free(say);}
  g_free(found);
 }
 if(preparing_wifi&&ok){
  const char *marker=strstr(backend_text->str,"DOVEDEX_WIFI_ENDPOINT=");
  if(marker){
   const char *at=marker+strlen("DOVEDEX_WIFI_ENDPOINT=");size_t n=strcspn(at,"\r\n");
   if(n>0&&n<64){
    gchar *address=g_strndup(at,n);
    gtk_combo_box_set_active(GTK_COMBO_BOX(mode),1);
    gtk_entry_set_text(GTK_ENTRY(endpoint),address);g_free(address);
    if(gtk_combo_box_get_active(GTK_COMBO_BOX(sound_output))==1)gtk_combo_box_set_active(GTK_COMBO_BOX(sound_output),0);
    if(save_preferences())notice("Wi-Fi is ready. Unplug the USB cable and press Start DeX.");
   }
  }
 }
 if(ok&&!preparing_wifi)gtk_notebook_set_current_page(GTK_NOTEBOOK(pages),0);
 preparing_wifi=FALSE;preparing_desktop=FALSE;restoring_desktop=FALSE;left_mode=FALSE;finding_phone=FALSE;
}
static void start_clicked(GtkWidget *widget,gpointer action){
 (void)widget;if(backend_pid)return;gboolean streaming=GPOINTER_TO_INT(action)==1;
 preparing_wifi=GPOINTER_TO_INT(action)==2;preparing_desktop=GPOINTER_TO_INT(action)==3;restoring_desktop=GPOINTER_TO_INT(action)==4;left_mode=GPOINTER_TO_INT(action)==5;finding_phone=GPOINTER_TO_INT(action)==6;
 gchar *br=g_strdup_printf("%d",gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(rate)));
 gchar *frames=g_strdup_printf("%d",gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fps)));
 gchar *delay=g_strdup_printf("%d",gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(audio_delay)));
 gchar *argv[]={"/bin/sh","/media/usb0/DoveOS-v2/dovedex/backend.sh",finding_phone?"find-hotspot":left_mode?"left-mode":preparing_desktop?"prepare-desktop":restoring_desktop?"restore-desktop":preparing_wifi?"prepare-wifi":streaming?"stream":"check",finding_phone?"wifi":left_mode||preparing_desktop||restoring_desktop||preparing_wifi||selected()==0?"usb":"wifi",(gchar*)gtk_entry_get_text(GTK_ENTRY(endpoint)),br,frames,gtk_combo_box_get_active(GTK_COMBO_BOX(size))==0?"720":"1080",gtk_combo_box_get_active(GTK_COMBO_BOX(codec))==0?"h264":"h265",gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(audio))?"1":"0",delay,gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(phone_screen_off))?"1":"0",gtk_combo_box_get_active(GTK_COMBO_BOX(desktop_type))==1?"window":"overlay",gtk_combo_box_get_active(GTK_COMBO_BOX(sound_output))==2?"1":"0",NULL};
 GError *error=NULL;g_string_truncate(backend_text,0);backend_timed_out=FALSE;
 if(!g_spawn_async_with_pipes(NULL,argv,NULL,G_SPAWN_DO_NOT_REAP_CHILD,NULL,NULL,&backend_pid,NULL,&backend_out,NULL,&error)){notice(error->message);g_error_free(error);backend_pid=0;g_free(br);g_free(frames);g_free(delay);return;}
 g_free(br);g_free(frames);g_free(delay);fcntl(backend_out,F_SETFL,fcntl(backend_out,F_GETFL)|O_NONBLOCK);
 gtk_widget_set_sensitive(start_button,FALSE);dove_pointer(window,GDK_WATCH);
 gtk_widget_set_sensitive(open_button,FALSE);
 gtk_widget_set_sensitive(mode,FALSE);
 gtk_widget_set_sensitive(wifi_setup_button,FALSE);
 gtk_widget_set_sensitive(prepare_button,FALSE);
 gtk_widget_set_sensitive(restore_button,FALSE);
 gtk_widget_set_sensitive(find_button,FALSE);
 notice(finding_phone?"Looking for the phone on this Wi-Fi...":left_mode?"Getting Left USB-C mode ready...":preparing_desktop?"Setting up the phone... keep the USB cable in.":restoring_desktop?"Undoing the phone setup...":preparing_wifi?"Setting up Wi-Fi... keep the USB cable in.":streaming?"Starting DeX... Press Ctrl+Alt+Shift+Q to come back here.":"Checking the phone... tap Allow on the phone if it asks.");
 /* Streams stop at their own 1800-second guard; leave time for startup and cleanup first. */
 backend_poll=dove_timer(100,read_backend,NULL);backend_timeout=dove_timer(left_mode?30000:streaming?1900000:preparing_desktop?330000:restoring_desktop?60000:preparing_wifi?45000:25000,expire_backend,NULL);g_child_watch_add(backend_pid,finish_backend,NULL);
}
static void find_clicked(GtkWidget *widget,gpointer unused){
 (void)unused;if(backend_pid)return;start_clicked(widget,GINT_TO_POINTER(6));
}
static void open_connection_clicked(GtkWidget *widget,gpointer unused){
 (void)unused;
 if(backend_pid)return;
 if(save_preferences())start_clicked(widget,GINT_TO_POINTER(1));
}
static void close_window(GtkWidget *widget,gpointer unused){
 (void)widget;(void)unused;if(backend_pid)kill(backend_pid,SIGTERM);
 if(backend_timeout)g_source_remove(backend_timeout);
 if(backend_poll)g_source_remove(backend_poll);
 if(backend_out>=0)close(backend_out);
 gtk_main_quit();
}
static void field(GtkWidget *box, const char *label, GtkWidget *input) {
    GtkWidget *row = dove_panel(TRUE, 12); GtkWidget *name = dove_label(label);
    gtk_widget_set_size_request(name, 160, -1); dove_add(row, name);
    gtk_box_pack_start(GTK_BOX(row), input, TRUE, TRUE, 0); dove_add(box, row);
}
static void sound_changed(GtkComboBox *box,gpointer unused){
 (void)unused;gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(audio),gtk_combo_box_get_active(box)!=1);
}
static void button_row(GtkWidget *box,GtkWidget *a,GtkWidget *b){
 GtkWidget *row=dove_panel(TRUE,8);dove_add(row,a);if(b)dove_add(row,b);dove_add(box,row);
}
static GtkWidget *section(GtkWidget *page,const char *title){
 GtkWidget *frame=dove_groupbox(title),*inner=dove_panel(FALSE,6);
 gtk_container_set_border_width(GTK_CONTAINER(inner),8);gtk_container_add(GTK_CONTAINER(frame),inner);dove_add(page,frame);return inner;
}
static GtkWidget *scroll_page(GtkWidget *child){
 GtkWidget *scroll=dove_scroll(child);
 gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
 gtk_viewport_set_shadow_type(GTK_VIEWPORT(gtk_bin_get_child(GTK_BIN(scroll))),GTK_SHADOW_NONE);
 return scroll;
}
static gboolean smoke_test(gpointer data) {
    (void)data;
    gtk_combo_box_set_active(GTK_COMBO_BOX(mode), 0);
    gboolean passed = !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(phone_screen_off));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(rate), 12);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(phone_screen_off),TRUE);
    gtk_combo_box_set_active(GTK_COMBO_BOX(desktop_type),1);
    gtk_combo_box_set_active(GTK_COMBO_BOX(sound_output),2);
    passed = save_preferences() && passed;
    gtk_combo_box_set_active(GTK_COMBO_BOX(mode), 1);
    passed = passed && !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(phone_screen_off));
    passed = passed && gtk_combo_box_get_active(GTK_COMBO_BOX(desktop_type)) == 0;
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(rate), 6);
    passed = save_preferences() && passed;
    gtk_combo_box_set_active(GTK_COMBO_BOX(mode), 0);
    passed = passed && gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(rate)) == 12;
    passed = passed && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(phone_screen_off));
    passed = passed && gtk_combo_box_get_active(GTK_COMBO_BOX(desktop_type)) == 1;
    passed = passed && gtk_combo_box_get_active(GTK_COMBO_BOX(sound_output)) == 2 && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(audio));
    gtk_combo_box_set_active(GTK_COMBO_BOX(mode), 1);
    passed = passed && gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(rate)) == 6;
    GKeyFile *saved = g_key_file_new();
    passed = g_key_file_load_from_file(saved, settings_path, G_KEY_FILE_NONE, NULL) && passed;
    passed = passed && g_key_file_get_integer(saved, "usb-adb", "bitrate-mbps", NULL) == 12;
    passed = passed && g_key_file_get_integer(saved, "wifi-adb", "bitrate-mbps", NULL) == 6;
    passed = passed && g_key_file_get_boolean(saved,"usb-adb","phone-screen-off",NULL);
    passed = passed && !g_key_file_get_boolean(saved,"wifi-adb","phone-screen-off",NULL);
    passed = passed && g_key_file_get_integer(saved,"usb-adb","desktop-type",NULL) == 1;
    passed = passed && g_key_file_get_integer(saved,"wifi-adb","desktop-type",NULL) == 0;
    passed = passed && g_key_file_get_integer(saved,"usb-adb","sound-output",NULL) == 2 && g_key_file_get_boolean(saved,"usb-adb","audio",NULL);
    g_key_file_free(saved);
    gtk_combo_box_set_active(GTK_COMBO_BOX(mode), 0);
    g_print("DOVEDEX_PROFILE_PERSISTENCE passed=%d\n", passed);
    if (preview_path) {
        const char *tab = g_getenv("DOVEDEX_PREVIEW_TAB"); /* smoke test only */
        if (tab) gtk_notebook_set_current_page(GTK_NOTEBOOK(pages), (gint)g_ascii_strtoll(tab, NULL, 10));
        while (gtk_events_pending()) gtk_main_iteration();
        GdkWindow *drawable = gtk_widget_get_window(window);
        gint width, height; gdk_drawable_get_size(drawable, &width, &height);
        GdkPixbuf *image = gdk_pixbuf_get_from_drawable(NULL, drawable, NULL, 0, 0, 0, 0, width, height);
        GError *error = NULL;
        gboolean captured = image && gdk_pixbuf_save(image, preview_path, "png", &error, NULL);
        g_print("DOVEDEX_PREVIEW captured=%d size=%dx%d%s%s\n", captured, width, height,
                error ? " error=" : "", error ? error->message : "");
        if (error) g_error_free(error);
        if (!captured && image) {
            gchar *path = g_strconcat(preview_path, ".ppm", NULL);
            FILE *file = fopen(path, "wb");
            if (file) {
                int channels = gdk_pixbuf_get_n_channels(image), stride = gdk_pixbuf_get_rowstride(image);
                guchar *pixels = gdk_pixbuf_get_pixels(image);
                fprintf(file, "P6\n%d %d\n255\n", width, height);
                for (int y = 0; y < height; y++) for (int x = 0; x < width; x++) fwrite(pixels + y * stride + x * channels, 1, 3, file);
                fclose(file); g_print("DOVEDEX_PREVIEW_PPM saved\n");
            }
            g_free(path);
        }
        if (image) g_object_unref(image);
    }
    test_result = passed ? 0 : 1;
    g_print("DOVEDEX_PROFILE_SMOKE passed=%d\n", passed);
    gtk_widget_destroy(window); return FALSE;
}
static gboolean apply_recommended(gpointer data) {
    (void)data;
    gtk_combo_box_set_active(GTK_COMBO_BOX(mode), 0);
    set_preset(NULL, GINT_TO_POINTER(2));
    gtk_combo_box_set_active(GTK_COMBO_BOX(sound_output), 0);
    gboolean saved=save_preferences();
    g_print("DOVEDEX_RECOMMENDED_PROFILE saved=%d codec=HEVC size=1920x1080 fps=60 bitrate=8\n",saved);
    test_result=saved?0:1;
    gtk_widget_destroy(window);return FALSE;
}
int main(int argc, char **argv) {
    gtk_init(&argc, &argv);
    preferences = g_key_file_new();
    settings_path = g_build_filename(g_get_user_config_dir(), "dovedex", "profiles.ini", NULL);
    g_key_file_load_from_file(preferences, settings_path, G_KEY_FILE_NONE, NULL);
    window = dove_form("DoveDeX", 760, 480);dove_window_fit(window,760,480);gtk_window_set_wmclass(GTK_WINDOW(window),"dovedex","DoveDeX");gtk_window_set_icon_from_file(GTK_WINDOW(window),"/etc/doveos/classic-icons/48/video-display.png",NULL); backend_text=g_string_new(""); GtkWidget *box = dove_panel(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12); gtk_container_add(GTK_CONTAINER(window), box);
    GtkWidget *title=dove_label("");gtk_label_set_markup(GTK_LABEL(title),"<span size='large'><b>DoveDeX</b></span>   your phone's desktop on the lapdock");dove_add(box,title);
    mode = dove_combobox(modes, 2, 0); field(box, "Connect with", mode);
    endpoint = dove_textbox(""); gtk_entry_set_max_length(GTK_ENTRY(endpoint), 255);
    gtk_widget_set_tooltip_text(endpoint,"Filled in by Tools > Set up Wi-Fi. Example: 192.168.1.20:5555");
    endpoint_row = dove_panel(TRUE, 12);
    { GtkWidget *name=dove_label("Phone address"); gtk_widget_set_size_request(name,160,-1); dove_add(endpoint_row,name); }
    gtk_box_pack_start(GTK_BOX(endpoint_row), endpoint, TRUE, TRUE, 0);
    find_button=dove_button("Find phone");dove_add(endpoint_row,find_button);
    gtk_widget_set_tooltip_text(find_button,"Connect the dock to the phone's Wi-Fi hotspot first. Finds the phone and fills in its address.");
    g_signal_connect(find_button,"clicked",G_CALLBACK(find_clicked),NULL);
    dove_add(box, endpoint_row);
    pages = dove_tabs(); gtk_box_pack_start(GTK_BOX(box), pages, TRUE, TRUE, 0);
    GtkWidget *connect = dove_panel(FALSE, 8); gtk_container_set_border_width(GTK_CONTAINER(connect), 12);
    guide = dove_label(""); dove_add(section(connect, "How to start"), guide);
    status = dove_label(""); dove_add(section(connect, "Status"), status);
    GtkWidget *actions = dove_panel(TRUE, 10);
    open_button=dove_button("Start DeX"); gtk_widget_set_size_request(open_button,170,36);
    start_button=dove_button("Check connection");
    dove_add(actions,open_button); dove_add(actions,start_button); dove_add(connect,actions);
    g_signal_connect(open_button,"clicked",G_CALLBACK(open_connection_clicked),NULL);
    g_signal_connect(start_button, "clicked", G_CALLBACK(start_clicked), NULL);
    GtkWidget *more=gtk_expander_new("Technical details");
    details=dove_textarea("Nothing has run yet.");gtk_text_view_set_editable(GTK_TEXT_VIEW(details),FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(details),FALSE);
    gtk_container_add(GTK_CONTAINER(more),dove_scrolled(details,-1,90)); dove_add(connect,more);
    dove_tab_add(pages, connect, "Start");
    GtkWidget *quality = dove_panel(FALSE, 8); gtk_container_set_border_width(GTK_CONTAINER(quality), 12);
    dove_add(quality, dove_label("USB and Wi-Fi have their own settings. Changes apply the next time you press Start DeX."));
    codec = dove_combobox(codecs, 2, 0); rate = dove_numberbox(1, 20, 1);
    fps = dove_numberbox(15, 60, 1); size = dove_combobox(sizes, 2, 0);
    audio = dove_checkbox("Forward sound through dock speakers", TRUE);
    audio_delay=dove_numberbox(0,250,10);
    phone_screen_off=dove_checkbox("Turn phone screen off during DeX",FALSE);
    desktop_type=dove_combobox(desktop_types,2,0);
    sound_output=dove_combobox(sound_outputs,3,0);
    g_signal_connect(sound_output,"changed",G_CALLBACK(sound_changed),NULL);
    GtkWidget *video = section(quality, "Video");
    GtkWidget *presets = dove_panel(TRUE, 6); const char *names[] = {"720p / 30", "720p / 60", "1080p / 60"};
    for (int i = 0; i < 3; i++) { GtkWidget *b = dove_button(names[i]); dove_add(presets, b); g_signal_connect(b, "clicked", G_CALLBACK(set_preset), GINT_TO_POINTER(i)); }
    dove_add(video, presets);
    field(video, "Video codec", codec); field(video, "Bitrate (Mb/s)", rate);
    field(video, "FPS limit", fps); field(video, "Video resolution", size);
    dove_add(video, dove_label("Good starting points: Wi-Fi 720p / 60 / 4 Mb/s, USB 1080p / 60 / 8 Mb/s. HEVC looks best; choose H.264 if the phone can't use HEVC."));
    GtkWidget *sound = section(quality, "Sound");
    field(sound, "Play sound on", sound_output);
    field(sound,"Sound delay (ms)",audio_delay);
    dove_add(sound,dove_label("Dock and phone needs Android 13 or newer; a few apps don't allow their sound to be shared. If you hear the sound before you see the picture, raise Sound delay."));
    GtkWidget *dex = section(quality, "Samsung DeX desktop (Android 16+)");
    field(dex, "Desktop type", desktop_type);
    dove_add(dex,dove_label("Full DeX: the complete Samsung DeX. A small preview shows on the phone (hidden when the phone screen is off).\nLight DeX: app windows without the phone preview, but without Samsung title bars."));
    GtkWidget *panel = section(quality, "Phone screen");
    dove_add(panel,phone_screen_off);
    dove_add(panel,dove_label("The phone stays unlocked with a dark screen during DeX."));
    GtkWidget *save = dove_button("Save settings"); dove_add(quality, save); g_signal_connect(save, "clicked", G_CALLBACK(save_clicked), NULL);
    dove_tab_add(pages, scroll_page(quality), "Settings");
    GtkWidget *tools = dove_panel(FALSE, 8); gtk_container_set_border_width(GTK_CONTAINER(tools), 12);
    GtkWidget *wifi_box=section(tools,"Wi-Fi setup");
    dove_add(wifi_box,dove_label("Do this once per phone, and again after the phone restarts. Plug in the USB cable first."));
    wifi_setup_button=dove_button("Set up Wi-Fi");button_row(wifi_box,wifi_setup_button,NULL);
    g_signal_connect(wifi_setup_button,"clicked",G_CALLBACK(start_clicked),GINT_TO_POINTER(2));
    GtkWidget *prep_box=section(tools,"Phone desktop setup");
    dove_add(prep_box,dove_label("Only needed if Start DeX says so (older phones). Plug in the USB cable; the phone may restart once."));
    prepare_button=dove_button("Prepare phone desktop");restore_button=dove_button("Undo setup");button_row(prep_box,prepare_button,restore_button);
    g_signal_connect(prepare_button,"clicked",G_CALLBACK(start_clicked),GINT_TO_POINTER(3));
    g_signal_connect(restore_button,"clicked",G_CALLBACK(start_clicked),GINT_TO_POINTER(4));
    dove_tab_add(pages, scroll_page(tools), "Tools");
    GtkWidget *help = dove_panel(FALSE, 8); gtk_container_set_border_width(GTK_CONTAINER(help), 12);
    dove_add(section(help,"Keys during DeX"),dove_label("Ctrl+Alt+Shift+Q   back to DoveOS\nCtrl+Alt+O   phone screen off\nCtrl+Alt+Shift+O   phone screen on"));
    dove_add(section(help,"Tips"),dove_label("Samsung phones: on the phone set Settings > Connections > More connection settings > HDMI mode to Samsung DeX.\nPhone not found? Use a USB data cable (not a charge-only cable) and unlock the phone.\nWi-Fi slow? Use 5 GHz and keep the phone near the router.\nKeep the DoveOS USB stick plugged in."));
    dove_tab_add(pages, scroll_page(help), "Help");
    GtkWidget *bottom = dove_panel(TRUE, 10); GtkWidget *close = dove_button("Close");
    gtk_box_pack_end(GTK_BOX(bottom), close, FALSE, FALSE, 0); dove_add(box, bottom);
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_widget_destroy), window);
    g_signal_connect(window, "destroy", G_CALLBACK(close_window), NULL);
    g_signal_connect(mode, "changed", G_CALLBACK(choose_mode), NULL);
    int saved_mode=read_int("general","connection",0,0,1);
    loading=TRUE;gtk_combo_box_set_active(GTK_COMBO_BOX(mode),saved_mode);
    gtk_widget_show_all(window); loading=TRUE;choose_mode(NULL, NULL); g_print("DOVEDEX_UI_READY\n");
    if (argc > 1 && !strcmp(argv[1], "--smoke-test")) {
        if (argc > 2) preview_path = argv[2];
        dove_timer(1000, smoke_test, NULL);
    } else if (argc > 1 && !strcmp(argv[1], "--apply-recommended")) {
        dove_timer(500, apply_recommended, NULL);
    }
    gtk_main(); g_key_file_free(preferences); g_free(settings_path);g_string_free(backend_text,TRUE); return test_result;
}
