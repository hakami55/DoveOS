#ifndef DOVE_LABEL_H
#define DOVE_LABEL_H
#include <gtk/gtk.h>

/* GTK2 guesses a narrow wrap width for its natural size request. Keep that
 * natural minimum (so growing a window never prevents shrinking it again),
 * but measure/draw paragraphs at their allocated width. Reuse GtkLabel's
 * PangoLayout; no timer, idle source, extra surface or per-label state. */
static inline gint dove_label_fit_layout(GtkWidget *widget,gint width){
 GtkLabel *label=GTK_LABEL(widget);gint xpad,ypad,height;
 gtk_misc_get_padding(GTK_MISC(widget),&xpad,&ypad);
 PangoLayout *layout=gtk_label_get_layout(label);
 gint wrap=MAX(1,width-2*xpad)*PANGO_SCALE;
 if(pango_layout_get_width(layout)!=wrap)pango_layout_set_width(layout,wrap);
 pango_layout_get_pixel_size(layout,NULL,&height);
 return height+2*ypad;
}
static inline void dove_label_request(GtkWidget *widget,GtkRequisition *request,gpointer unused){
 (void)unused;GtkAllocation allocation;gtk_widget_get_allocation(widget,&allocation);
 if(gtk_label_get_line_wrap(GTK_LABEL(widget))&&allocation.width>1)
  request->height=dove_label_fit_layout(widget,allocation.width);
}
static inline void dove_label_allocate(GtkWidget *widget,GtkAllocation *allocation,gpointer unused){
 (void)unused;
 if(gtk_label_get_line_wrap(GTK_LABEL(widget))){
  gint height=dove_label_fit_layout(widget,allocation->width);
  /* A changed line count needs one further height request. Comparing the
   * cached request, not the allocated height, also handles fixed containers. */
  if(height!=widget->requisition.height)gtk_widget_queue_resize(widget);
 }
}
static inline GtkWidget *dove_label(const char *text){
 GtkWidget *w=gtk_label_new(text);gtk_misc_set_alignment(GTK_MISC(w),0,0.5);
 gtk_label_set_line_wrap(GTK_LABEL(w),TRUE);
 gtk_label_set_line_wrap_mode(GTK_LABEL(w),PANGO_WRAP_WORD_CHAR);
 g_signal_connect_after(w,"size-request",G_CALLBACK(dove_label_request),NULL);
 g_signal_connect_after(w,"size-allocate",G_CALLBACK(dove_label_allocate),NULL);
 return w;
}
#endif
