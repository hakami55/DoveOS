DoveOS SDK 2.0 Preview 1 - GTK2 + Win98 theme

Target: HP Elite x3 Lap Dock, ARMHF, existing DoveOS v2 Linux runtime.
Language: C11. Toolkit: GTK 2.24.32. Theme: selected Chicago95 GTK2 assets.

START HERE
SDK v2 guide: V2-GUIDE.txt. Migration: MIGRATION.txt.
Preview app: examples/workbench.c. Scaffold: new-app.py. Package: package-app.py.
Existing controls/build commands below remain compatible.
1. Open SDK 2 Demo from the desktop or Start > Programs. Layouts, controls,
   dialogs, pictures, tables and tasks are in this one application.
2. Edit sdk/examples/controls.c on the PC.
3. Build in WSL from the top folder of the DoveOS source:
   sh doveos_v2/sdk/build-app.sh \
     doveos_v2/sdk/examples/controls.c \
     doveos_v2/artifacts/my-app
4. Transfer the binary using the existing authenticated dock debugging path.
5. Copy the binary into RAM before executing it: the USB is mounted noexec.
6. Run inside the DoveOS chroot with DISPLAY=:7 and the session's GTK_PATH,
   HOME, GDK_PIXBUF_MODULE_FILE and LD_LIBRARY_PATH environment variables.
For a shared SDK change, use sh doveos_v2/build_sdk_apps.sh from the repository.
It rebuilds all DoveOS GTK frontends with SDK 2; redeploy the resulting packages.

FILES
- doveos.h: helpers for all controls in CONTROLS.txt, pointer cursors,
  model-based lists/trees, dialogs, timers and status/tray integration.
- examples/controls.c: five-page interactive controls demo, menu, toolbar,
  editable text, lists, tree, scrolling, busy pointer, timer and optional tray.
- CONTROLS.txt: all 29 requested controls, APIs and practical ownership rules.
- build-app.sh: cross-build against the prepared PC sysroot and dock libraries.
- prepare-headers.sh: downloads/extracts ARM headers on the PC, without installing
  development packages or changing the dock operating system.

SETTINGS
The GTK Settings app retains existing network, Bluetooth, sound, keep-awake
and scrolling helpers. It does not add unsupported Bluetooth profiles or
invent battery/brightness data. Wi-Fi passwords use a masked dialog and stdin,
never command arguments or logs. Scan work is asynchronous.

DESIGN RULES
Use GTK controls and layout containers. Do not paint your own checkbox/textbox.
Do not block the GUI thread on network scans or hardware commands.
Do not change hardware from app startup. Require a deliberate user action.
Use GLib timers/child watches for asynchronous work. Save personal files to USB.
Use dove_timer_stop() before freeing callback data or closing its window.
The demo removes its timers and tray icon on exit. Busy cursors do not replace
asynchronous work: never run slow tasks on the GTK event loop.
Use an explicit icon, Name, Exec and Terminal=false in desktop shortcuts.
GTK2 is a legacy toolkit chosen for this existing runtime; modern desktop apps
are not automatically compatible with the dock kernel or memory constraints.

BUILD ENVIRONMENT
Defaults point to the existing WSL cross-toolchain. Override DOVEOS_CC,
DOVEOS_SDK_SYSROOT and DOVEOS_RUNTIME when moving the kit to another PC.
The build sysroot remains on the PC. Only small sources/demo go on the USB.
Theme source references and licenses are in /tmp/doveos-theme/licenses.
Original C examples/header: MIT license; third-party components keep their licenses.

VERSION 1.1
Existing v1 APIs and build commands still work. New controls are native GTK2
helpers, not a new toolkit/runtime. No extra dock packages are needed.
JWM's Dock hosts GTK tray icons beside the existing system status area.
SYSTEM TRAY
This is the notification area at the right of the taskbar beside the clock,
not a separate taskbar button. dove_trayicon(file, tooltip) registers a visible
icon automatically. Keep the GTK event loop running, including when hiding
your window. Connect "activate" to restore it and "popup-menu" for a context
menu. Use dove_trayicon_popup() to position that menu at the icon.
Use dove_trayicon_visible() to show/hide and dove_trayicon_destroy() on exit.
dove_trayicon_embedded() reports whether JWM has accepted the icon; registration
is asynchronous. No per-app JWM entry, background service or firmware change
is needed. examples/tray.c is a complete hide/restore/right-click example.
The number box, tooltips, scroll-container helper and Save File dialog are
included as useful extras. File dialogs select paths; they do not read/write
files themselves. Pointer means cursor appearance, not a visual form designer.

SDK 1.1b - TableDropdown
-----------------------
dove_table_dropdown(view, title, label_column, options_column, enabled_column,
                    option_label_column, changed_callback, user_data)
Returns a GtkTreeViewColumn*. Existing SDK 1.1 APIs remain compatible.
Include doveos.h; ship dove_table_dropdown.h beside it. No new runtime library.

Row model: label column G_TYPE_STRING; options column GTK_TYPE_TREE_MODEL;
enabled column G_TYPE_BOOLEAN (or -1 for always enabled). Each row can have
a different option model. Option labels are strings; extra ID columns are fine.
The table model retains its option models. Missing/empty models are disabled.
Native themed arrow is visible at rest. A single click opens the native popup.
Keyboard editing uses GTK TreeView controls; Escape cancels the popup.
Callback receives (GtkTreeView*, const gchar *row_path, GtkTreeModel *options,
                  GtkTreeIter *choice, gpointer user_data).
Path, model and iterator are borrowed only for the callback. Update the table
label and app selection there; persistence remains the application's choice.
User data must live as long as the view/column. Use VIEW model paths when
working with sorted/filtered tables. Remove the column through GTK normally.
Example: examples/table-dropdown.c (two different lists and a disabled row).

Selection callbacks run on the next GUI idle turn, allowing safe row updates
without destroying the native editor during GTK selection notification.

SDK 1.1b patch 2 - Toolbar icon painting
---------------------------------------
dove_toolbutton keeps its API and native GTK button behavior. Its stock icon
uses a small native image surface and one coalesced repaint after GTK expose,
layout or sensitivity changes. There is no periodic redraw loop.
dove_toolbar_icon(pixbuf) can be used as the icon widget for a custom toolbar
image; it references the pixbuf and supplies the normal/disabled appearance.
Rebuild older applications to use this header-only fix.

SDK 1.1b patch 3 - Explorer file dialogs
---------------------------------------
Open and Save use Explorer's toolbar, address field, detailed file list and
Desktop, Media, Documents, Downloads, USB Drive and File System shortcuts.
Back/Forward/Up, Refresh and New Folder are available. Ctrl+L focuses Address;
Alt+Left/Right/Up navigate, F5 refreshes. Shortcuts open with one click.

The result remains a GtkFileChooserDialog: existing gtk_file_chooser_* APIs,
filters, multiple selection and Save overwrite confirmation continue to work.
File name is shown beneath the list. Save uses GTK's native filename entry.
Default folder is Documents, falling back to USB Drive if unavailable.
dove_folderdialog(parent, title) provides the same layout for folder selection.
Ship dove_file_dialog.h alongside doveos.h and the other SDK headers.
This decorates the target GTK 2.24 widget tree without accessing private fields.
On unsupported widget layouts it falls back to the native GTK chooser.
Rebuild existing applications to adopt this header-only SDK update.
examples/file-dialogs.c demonstrates Open, --multiple and --save.

SDK 1.1b patch 4 - Optional terminal control
------------------------------------------
Include dove_terminal.h after doveos.h in GTK2/X11 applications.
dove_terminal_new(directory, command) returns a GtkSocket containing the
installed xterm emulator. Pass NULL command for /bin/sh -i, or a NULL-ended
argv array. A real PTY supplies ANSI rendering, shell input and scrollback.
Do not pass an untrusted string to sh -c; pass explicit argv when needed.

dove_terminal_on_exit(widget, callback, data) reports the child wait status;
-1 indicates startup failure, described by dove_terminal_error(widget).
The callback runs only while the widget is alive. Destroying it stops xterm.
dove_terminal_key(widget, X11_keysym, modifiers) sends an explicit key.
dove_terminal_focus(widget) restores input focus; dove_terminal_fit(widget)
fits xterm after an action that changes its font. GTK resizes fit automatically.
Ctrl+Shift+C/V copy/paste. Ctrl+Alt+F1/F2/F3/F4 select the four font presets.
examples/terminal.c demonstrates ownership and exit handling.
The app owns its toolbar and shell setup. No terminal add-on is included
automatically in every SDK app. Link X11 (build-app.sh already does this).
Startup has a bounded readiness check; there is no ongoing poll/paint loop.

SDK 1.1b patch 5 - classic system window decorations
DoveOS JWM supplies shared Win98 title bars, square raised/pressed controls,
gray beveled frames and raised/sunken task buttons. Active task names are bold;
an owned modal dialog keeps its parent task button active. Use native GTK
top-level windows and WM icon/title hints; do not draw a second title bar.
dove_window/dove_form enable native decoration. dove_messagebox/dove_message
use non-resizable, centered-button dialogs with native responses and focus.
dove_dialog_style(dialog, parent, title) applies these defaults to a GtkDialog.
Classic error/warning/information/question icons are supplied by the session
GTK theme to existing and new GTK apps. Full-screen content follows normal
window-manager behavior. No per-app frame renderer or polling is added.

Terminal font option: dove_terminal_new_with_font(directory, command, font)
accepts an installed Fontconfig family/pattern. NULL uses the standard SDK
monospace font. Install an app font before constructing its terminal.

SDK 1.1b patch 6 - images and complete message previews
Image/PictureBox remain GtkImage-compatible. PNG alpha is composited into
RGB in a native child window, avoiding blank images on the nested GPU screen.
No permanent repaint timer is used. Normal gtk_image_set_from_file/pixbuf
setters and disabled states are supported. Ship dove_image.h with doveos.h.

dove_messagebox keeps its GtkMessageType/GtkButtonsType API.
dove_messagebox_classic(parent, text, type, DoveMessageButtons) adds Win98
OK, OK/Cancel, Yes/No, Yes/No/Cancel, Retry/Cancel, Abort/Retry/Ignore,
Close, Cancel and no-button combinations. Responses use GTK_RESPONSE_*;
Abort/Retry/Ignore return DOVE_RESPONSE_ABORT/RETRY/IGNORE. Destroy the
returned dialog after gtk_dialog_run. Set another default with
 gtk_dialog_set_default_response when an action needs a safer default.
Message buttons are centered, plain text and rectangular; icons use the
stable Image renderer. Information, warning, question, error and no-icon
variants are available in the Controls Demo Dialogs tab.

SDK 2 - labels follow their frame width
-------------------------------------
dove_label(text) uses all of its allocated width and reflows when its window
or container changes size. Explicit newlines remain paragraph boundaries;
long words can break to fit. Pack the label with horizontal fill as usual.
Its natural minimum width remains independent of the last window size, so
growing a window does not prevent shrinking it again. Height follows wrapping.
Normal gtk_label_set_text/markup and font/padding changes remain supported.
The helper reuses GtkLabel's Pango layout and adds two GTK layout handlers.
There is no polling, background task, extra image buffer or per-label state.
Ship dove_label.h beside doveos.h. Rebuild existing apps to adopt the change;
installed binaries do not change merely because the SDK headers are updated.
