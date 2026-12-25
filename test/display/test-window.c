/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define G_LOG_DOMAIN "test-window"

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-bookmark-list.h>
#include <nautilus-file.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-menu-sheet.h>
#include <nautilus-pathbar.h>
#include <nautilus-resources.h>
#include <nautilus-sidebar-row.h>
#include <nautilus-tag-manager.h>
#include <nautilus-window.h>
#include <nautilus-window-slot.h>

typedef gboolean (*MatchFunc) (GtkWidget  *widget,
                               const char *text);

static GtkWidget *
find_widget (GtkWidget  *widget,
             MatchFunc   matches,
             const char *text)
{
    if (matches (widget, text))
    {
        return widget;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_widget (child, matches, text);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

static gboolean
has_tooltip (GtkWidget  *widget,
             const char *text)
{
    return gtk_widget_is_visible (widget) &&
           (GTK_IS_BUTTON (widget) || GTK_IS_MENU_BUTTON (widget)) &&
           g_strcmp0 (gtk_widget_get_tooltip_text (widget), text) == 0;
}

static gboolean
is_row (GtkWidget  *widget,
        const char *text)
{
    return ADW_IS_ACTION_ROW (widget) &&
           gtk_widget_is_visible (widget) &&
           g_strcmp0 (adw_preferences_row_get_title (ADW_PREFERENCES_ROW (widget)), text) == 0;
}

static gboolean
is_label (GtkWidget  *widget,
          const char *text)
{
    return GTK_IS_LABEL (widget) && gtk_widget_get_mapped (widget) &&
           g_strcmp0 (gtk_label_get_text (GTK_LABEL (widget)), text) == 0;
}

static gboolean
is_popover_menu (GtkWidget  *widget,
                 const char *text)
{
    return GTK_IS_POPOVER_MENU (widget) && gtk_widget_get_mapped (widget);
}

static NautilusWindowSlot *
get_slot (NautilusWindow *window)
{
    NautilusWindowSlot *slot = NULL;

    g_object_get (window, "active-slot", &slot, NULL);
    g_object_unref (slot);

    return slot;
}

static AdwDialog *
get_dialog (NautilusWindow *window)
{
    return adw_application_window_get_visible_dialog (ADW_APPLICATION_WINDOW (window));
}

static NautilusFilesView *
get_view (NautilusWindow *window)
{
    return nautilus_window_slot_get_current_view (get_slot (window));
}

/* Wider than a phone's 360 px: without a compositor, as under Xvfb, the frame of
 * the window takes some of them, and contents which don't fit are a warning. */
#define NARROW 400

static NautilusWindow *
open_window (int width)
{
    NautilusWindow *window = nautilus_window_new ();
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());

    gtk_window_set_default_size (GTK_WINDOW (window), width, 600);
    nautilus_window_open_location_full (window, location, NAUTILUS_OPEN_FLAG_NORMAL, NULL);
    gtk_window_present (GTK_WINDOW (window));
    ITER_CONTEXT_WHILE (get_view (window) == NULL ||
                        nautilus_files_view_get_loading (get_view (window)) ||
                        gtk_widget_get_width (GTK_WIDGET (window)) == 0 ||
                        nautilus_window_slot_get_narrow (get_slot (window)) != (width < 600));

    return window;
}

static void
close_window (NautilusWindow *window)
{
    gtk_window_destroy (GTK_WINDOW (window));
    test_clear_tmp_dir ();
}

static void
create_file (const char *name)
{
    g_autofree char *path = g_build_filename (test_get_tmp_dir (), name, NULL);

    g_assert_true (g_file_set_contents (path, "", 0, NULL));
}

static void
assert_selected (NautilusWindow *window,
                 const char     *name)
{
    g_autolist (NautilusFile) selection = nautilus_files_view_get_selection (get_view (window));

    g_assert_cmpuint (g_list_length (selection), ==, 1);
    g_assert_cmpstr (nautilus_file_get_display_name (selection->data), ==, name);
}

static void
close_sheet (NautilusWindow *window)
{
    adw_dialog_force_close (get_dialog (window));
    ITER_CONTEXT_WHILE (get_dialog (window) != NULL);
}

/* The menu of a file, opened with the keyboard. It is a sheet in a narrow window
 * only, acts on the selected file and leaves the selection alone. */
static void
test_menu_of_file (void)
{
    create_file ("one");
    create_file ("two");

    NautilusWindow *window = open_window (NARROW);
    NautilusFilesView *view = get_view (window);
    GtkSelectionModel *model = GTK_SELECTION_MODEL (nautilus_files_view_get_private_model (view));

    gtk_selection_model_select_item (model, 1, TRUE);
    gtk_widget_activate_action (GTK_WIDGET (view), "view.popup-menu", NULL);

    AdwDialog *sheet = get_dialog (window);

    g_assert_nonnull (sheet);
    g_assert_null (find_widget (GTK_WIDGET (window), is_popover_menu, NULL));
    g_assert_cmpstr (adw_dialog_get_title (sheet), ==, "two");
    assert_selected (window, "two");

    GtkWidget *row = find_widget (GTK_WIDGET (sheet), is_row, "Rena_me…");

    g_assert_nonnull (row);
    gtk_widget_activate (row);
    ITER_CONTEXT_WHILE (get_dialog (window) == NULL || get_dialog (window) == sheet);
    g_assert_cmpstr (adw_dialog_get_title (get_dialog (window)), ==, "Rename File");
    assert_selected (window, "two");
    close_sheet (window);

    /* Without a selection it is the menu of the folder */
    gtk_selection_model_unselect_all (model);
    gtk_widget_activate_action (GTK_WIDGET (view), "view.popup-menu", NULL);
    g_assert_cmpstr (adw_dialog_get_title (get_dialog (window)), ==,
                     nautilus_window_slot_get_title (get_slot (window)));
    g_assert_nonnull (find_widget (GTK_WIDGET (get_dialog (window)), is_row, "Select _Items"));
    close_sheet (window);
    close_window (window);

    create_file ("one");
    window = open_window (900);
    model = GTK_SELECTION_MODEL (nautilus_files_view_get_private_model (get_view (window)));
    gtk_selection_model_select_item (model, 0, TRUE);
    gtk_widget_activate_action (GTK_WIDGET (get_view (window)), "view.popup-menu", NULL);
    g_assert_null (get_dialog (window));
    ITER_CONTEXT_WHILE (find_widget (GTK_WIDGET (window), is_popover_menu, NULL) == NULL);
    close_window (window);
}

/* The menus which have a button. The same button opens a popover once the window
 * is wide. */
static void
test_menus_of_buttons (void)
{
    const char *menus[][2] =
    {
        { "Main Menu", "_Preferences" },
        { "Current Folder Menu", "_Copy Location" },
        { "View Options", "Show _Hidden Files" },
    };
    NautilusWindow *window = open_window (NARROW);

    for (guint i = 0; i < G_N_ELEMENTS (menus); i++)
    {
        GtkWidget *button = find_widget (GTK_WIDGET (window), has_tooltip, menus[i][0]);

        g_assert_nonnull (button);
        if (GTK_IS_MENU_BUTTON (button))
        {
            gtk_menu_button_popup (GTK_MENU_BUTTON (button));
        }
        else
        {
            g_signal_emit_by_name (button, "clicked");
        }

        g_assert_nonnull (get_dialog (window));

        GtkWidget *row = find_widget (GTK_WIDGET (get_dialog (window)), is_row, menus[i][1]);

        g_assert_nonnull (row);
        /* The sheet has the actions, otherwise it could not be used. */
        g_assert_true (gtk_widget_is_sensitive (row));

        close_sheet (window);
        if (GTK_IS_MENU_BUTTON (button))
        {
            /* Not stuck, a second press opens it again. */
            g_assert_false (gtk_menu_button_get_active (GTK_MENU_BUTTON (button)));

            nautilus_window_slot_set_narrow (get_slot (window), FALSE);
            /* The path bar sets the model of its popover when idle. */
            while (g_main_context_iteration (NULL, FALSE))
            {
            }
            gtk_menu_button_popup (GTK_MENU_BUTTON (button));
            g_assert_null (get_dialog (window));
            g_assert_nonnull (gtk_menu_button_get_popover (GTK_MENU_BUTTON (button)));
            gtk_menu_button_popdown (GTK_MENU_BUTTON (button));
            nautilus_window_slot_set_narrow (get_slot (window), TRUE);
        }
    }

    close_window (window);
}

static gboolean
is_close_button (GtkWidget  *widget,
                 const char *text)
{
    return GTK_IS_BUTTON (widget) && gtk_widget_has_css_class (widget, "close");
}

/* What a phone can't use is left out of the sheet, and only there. */
static void
test_main_menu (void)
{
    NautilusWindow *window = open_window (NARROW);
    GtkWidget *button = find_widget (GTK_WIDGET (window), has_tooltip, "Main Menu");

    gtk_menu_button_popup (GTK_MENU_BUTTON (button));
    ITER_CONTEXT_WHILE (find_widget (GTK_WIDGET (get_dialog (window)), is_row, "_Help") == NULL);
    g_assert_cmpstr (adw_dialog_get_title (get_dialog (window)), ==, "Main Menu");
    g_assert_null (find_widget (GTK_WIDGET (get_dialog (window)), is_row, "_Keyboard Shortcuts"));
    /* There is nothing to undo yet. */
    g_assert_null (find_widget (GTK_WIDGET (get_dialog (window)), is_row, "_Undo"));
    g_assert_null (find_widget (GTK_WIDGET (get_dialog (window)), is_row, "_Redo"));

    /* Its button is large enough for a finger, but the circle in it stays small. */
    GtkWidget *circle = gtk_widget_get_first_child (find_widget (GTK_WIDGET (get_dialog (window)), is_close_button, NULL));

    ITER_CONTEXT_WHILE (gtk_widget_get_width (circle) == 0);
    /* An icon, without the 4 px around it. */
    g_assert_cmpint (gtk_widget_get_width (circle), <=, 16);
    close_sheet (window);
    close_window (window);
}

static void
assert_targets (GtkWidget *widget)
{
    if (!gtk_widget_get_mapped (widget) || NAUTILUS_IS_PATH_BAR (widget))
    {
        return;
    }

    if (GTK_IS_BUTTON (widget))
    {
        graphene_rect_t bounds;
        gint64 end = g_get_monotonic_time () + G_USEC_PER_SEC;

        /* The buttons grow after the window got narrow. */
        while (g_get_monotonic_time () < end &&
               (!gtk_widget_compute_bounds (widget, widget, &bounds) ||
                bounds.size.width < 44 || bounds.size.height < 44))
        {
            g_main_context_iteration (NULL, FALSE);
        }

        /* With the border, which is a part of the button for the finger */
        g_assert_true (gtk_widget_compute_bounds (widget, widget, &bounds));
        g_test_message ("%s: %gx%g", gtk_widget_get_tooltip_text (widget),
                        bounds.size.width, bounds.size.height);
        g_assert_cmpfloat (bounds.size.width, >=, 44);
        g_assert_cmpfloat (bounds.size.height, >=, 44);
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        assert_targets (child);
    }
}

static void
test_targets (void)
{
    NautilusWindow *window = open_window (NARROW);
    GtkWidget *search = find_widget (GTK_WIDGET (window), has_tooltip, "Search Current Folder");
    GtkWidget *options = find_widget (GTK_WIDGET (window), has_tooltip, "View Options");

    g_assert_nonnull (search);
    g_assert_nonnull (options);
    assert_targets (gtk_widget_get_ancestor (search, ADW_TYPE_HEADER_BAR));
    assert_targets (gtk_widget_get_ancestor (options, GTK_TYPE_ACTION_BAR));
    close_window (window);
}

/* Next to its button a message has room for a few words only. */
static void
test_messages (void)
{
    g_autoptr (GFile) other = g_file_new_build_filename (test_get_tmp_dir (), "Holiday", NULL);

    g_assert_true (g_file_make_directory (other, NULL, NULL));

    NautilusWindow *window = open_window (NARROW);

    ITER_CONTEXT_WHILE (!gtk_window_is_active (GTK_WINDOW (window)));
    nautilus_window_show_operation_notification (window, "12 files have been moved to “Holiday”",
                                                 other, FALSE);
    ITER_CONTEXT_WHILE (find_widget (GTK_WIDGET (window), is_label, "Now in “Holiday”") == NULL);
    g_assert_null (find_widget (GTK_WIDGET (window), is_label, "Open Folder"));

    /* It must not cover the bar at the bottom. */
    GtkWidget *toast = find_widget (GTK_WIDGET (window), is_label, "Open");
    GtkWidget *view_options = find_widget (GTK_WIDGET (window), has_tooltip, "View Options");
    GtkWidget *bar = gtk_widget_get_ancestor (view_options, GTK_TYPE_ACTION_BAR);
    graphene_rect_t toast_bounds, bar_bounds;

    while (toast != NULL && !g_str_equal (gtk_widget_get_css_name (toast), "toast"))
    {
        toast = gtk_widget_get_parent (toast);
    }

    g_assert_nonnull (toast);
    g_assert_nonnull (bar);
    ITER_CONTEXT_WHILE (gtk_widget_get_height (toast) == 0);
    g_assert_true (gtk_widget_compute_bounds (toast, GTK_WIDGET (window), &toast_bounds));
    g_assert_true (gtk_widget_compute_bounds (bar, GTK_WIDGET (window), &bar_bounds));
    g_assert_cmpfloat (toast_bounds.origin.y + toast_bounds.size.height, <=, bar_bounds.origin.y);
    close_window (window);

    /* The directory for tests is another one now. */
    g_clear_object (&other);
    other = g_file_new_build_filename (test_get_tmp_dir (), "Holiday", NULL);
    g_assert_true (g_file_make_directory (other, NULL, NULL));
    window = open_window (900);
    ITER_CONTEXT_WHILE (!gtk_window_is_active (GTK_WINDOW (window)));
    nautilus_window_show_operation_notification (window, "12 files have been moved to “Holiday”",
                                                 other, FALSE);
    ITER_CONTEXT_WHILE (find_widget (GTK_WIDGET (window), is_label, "Open Folder") == NULL);
    g_assert_nonnull (find_widget (GTK_WIDGET (window), is_label,
                                   "12 files have been moved to “Holiday”"));
    close_window (window);
}

static gboolean
is_split_view (GtkWidget  *widget,
               const char *text)
{
    return ADW_IS_OVERLAY_SPLIT_VIEW (widget);
}

static gboolean
is_place (GtkWidget  *widget,
          const char *text)
{
    g_autofree char *label = NULL;

    if (NAUTILUS_IS_SIDEBAR_ROW (widget))
    {
        g_object_get (widget, "label", &label, NULL);
    }

    return g_strcmp0 (label, text) == 0;
}

static gboolean
is_entry_row (GtkWidget  *widget,
              const char *text)
{
    return ADW_IS_ENTRY_ROW (widget);
}

static void
press_key (GtkWidget *widget,
           guint      keyval)
{
    gboolean handled = FALSE;

    for (; widget != NULL && !handled; widget = gtk_widget_get_parent (widget))
    {
        g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (widget);

        for (guint i = 0; i < g_list_model_get_n_items (controllers) && !handled; i++)
        {
            g_autoptr (GtkEventController) controller = g_list_model_get_item (controllers, i);

            if (GTK_IS_EVENT_CONTROLLER_KEY (controller))
            {
                g_signal_emit_by_name (controller, "key-pressed", keyval, 0, 0, &handled);
            }
        }
    }

    g_assert_true (handled);
}

/* The menu of a bookmark, and the dialog to rename it, which has to stay when
 * the sheet has closed. */
static void
test_menu_of_place (void)
{
    NautilusBookmarkList *bookmarks =
        nautilus_application_get_bookmarks (NAUTILUS_APPLICATION (g_application_get_default ()));
    g_autoptr (GFile) location = g_file_new_build_filename (test_get_tmp_dir (), "Club", NULL);

    g_assert_true (g_file_make_directory (location, NULL, NULL));

    nautilus_bookmark_list_add (bookmarks, location, -1);

    NautilusWindow *window = open_window (NARROW);
    GtkWidget *split_view = find_widget (GTK_WIDGET (window), is_split_view, NULL);

    adw_overlay_split_view_set_show_sidebar (ADW_OVERLAY_SPLIT_VIEW (split_view), TRUE);
    ITER_CONTEXT_WHILE (find_widget (split_view, is_place, "Club") == NULL);

    GtkWidget *place = find_widget (split_view, is_place, "Club");

    ITER_CONTEXT_WHILE (!gtk_widget_get_mapped (place));
    gtk_list_box_select_row (GTK_LIST_BOX (gtk_widget_get_parent (place)), GTK_LIST_BOX_ROW (place));
    press_key (place, GDK_KEY_Menu);

    g_autoptr (AdwDialog) sheet = g_object_ref (get_dialog (window));

    g_assert_cmpstr (adw_dialog_get_title (sheet), ==, "Club");
    gtk_widget_activate (find_widget (GTK_WIDGET (sheet), is_row, "_Rename"));
    ITER_CONTEXT_WHILE (!ADW_IS_ALERT_DIALOG (get_dialog (window)));

    AdwDialog *dialog = get_dialog (window);
    GtkWidget *entry = find_widget (GTK_WIDGET (dialog), is_entry_row, NULL);

    g_assert_cmpstr (gtk_editable_get_text (GTK_EDITABLE (entry)), ==, "Club");
    /* The menu's sheet is gone by now, the dialog is still there. */
    ITER_CONTEXT_WHILE (gtk_widget_get_mapped (GTK_WIDGET (sheet)));
    g_assert_true (get_dialog (window) == dialog);
    gtk_editable_set_text (GTK_EDITABLE (entry), "");
    g_assert_false (adw_alert_dialog_get_response_enabled (ADW_ALERT_DIALOG (dialog), "rename"));
    gtk_editable_set_text (GTK_EDITABLE (entry), "Sports");
    g_assert_true (adw_alert_dialog_get_response_enabled (ADW_ALERT_DIALOG (dialog), "rename"));
    g_signal_emit_by_name (dialog, "response", "rename");
    ITER_CONTEXT_WHILE (find_widget (split_view, is_place, "Sports") == NULL);

    close_sheet (window);
    close_window (window);
}

static void
test_recent_button (void)
{
    if (!g_strv_contains (g_vfs_get_supported_uri_schemes (g_vfs_get_default ()), "recent"))
    {
        g_test_skip ("There are no recent files here.");
        return;
    }

    GtkSettings *settings = gtk_settings_get_default ();

    g_object_set (settings, "gtk-recent-files-enabled", TRUE, NULL);

    NautilusWindow *window = open_window (NARROW);

    g_assert_nonnull (find_widget (GTK_WIDGET (window), has_tooltip, "Recent Files"));
    g_object_set (settings, "gtk-recent-files-enabled", FALSE, NULL);
    g_assert_null (find_widget (GTK_WIDGET (window), has_tooltip, "Recent Files"));
    g_object_set (settings, "gtk-recent-files-enabled", TRUE, NULL);
    g_assert_nonnull (find_widget (GTK_WIDGET (window), has_tooltip, "Recent Files"));

    close_window (window);
}

int
main (int   argc,
      char *argv[])
{
    g_autoptr (NautilusTagManager) tag_manager = NULL;

    /* The application initializes GTK, it can't have been before. */
    g_test_init (&argc, &argv, NULL);
    gtk_disable_setlocale ();

    nautilus_register_resource ();
    nautilus_ensure_extension_points ();
    nautilus_global_preferences_init ();
    tag_manager = nautilus_tag_manager_new_dummy ();
    test_init_config_dir ();

    g_autoptr (NautilusApplication) app = nautilus_application_new ();
    g_autoptr (GError) error = NULL;

    /* Windows need an application which has started. */
    g_application_set_flags (G_APPLICATION (app), G_APPLICATION_NON_UNIQUE);
    g_application_register (G_APPLICATION (app), NULL, &error);
    g_assert_no_error (error);

    /* As gtk_test_init() does */
    g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);

    if (nautilus_menu_sheet_is_supported ())
    {
        g_test_add_func ("/window/narrow/menu_of_file", test_menu_of_file);
        g_test_add_func ("/window/narrow/menus_of_buttons", test_menus_of_buttons);
        g_test_add_func ("/window/narrow/menu_of_place", test_menu_of_place);
        g_test_add_func ("/window/narrow/main_menu", test_main_menu);
    }
    g_test_add_func ("/window/narrow/targets", test_targets);
    g_test_add_func ("/window/narrow/messages", test_messages);
    g_test_add_func ("/window/narrow/recent_button", test_recent_button);

    return g_test_run ();
}
