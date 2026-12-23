/*
 * Copyright (C) 2026 The GNOME project contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define G_LOG_DOMAIN "test-menu-sheet"

#include <test-utilities.h>

#include <nautilus-menu-sheet.h>

static void
find_rows (GtkWidget *widget,
           GPtrArray *rows)
{
    if (ADW_IS_ACTION_ROW (widget))
    {
        g_ptr_array_add (rows, widget);
        return;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        find_rows (child, rows);
    }
}

/* Titles of the rows, insensitive ones in parentheses */
static void
assert_rows (NautilusMenuSheet *sheet,
             const char        *expected)
{
    g_autoptr (GPtrArray) rows = g_ptr_array_new ();
    g_autoptr (GString) titles = g_string_new (NULL);

    find_rows (adw_dialog_get_child (ADW_DIALOG (sheet)), rows);
    for (guint i = 0; i < rows->len; i++)
    {
        const char *title = adw_preferences_row_get_title (rows->pdata[i]);

        g_string_append_printf (titles,
                                gtk_widget_get_sensitive (rows->pdata[i]) ? "%s%s" : "%s(%s)",
                                i > 0 ? "|" : "", title);
    }

    g_assert_cmpstr (titles->str, ==, expected);
}

typedef struct
{
    AdwWindow *window;
    guint n_activated;
    gboolean sheet_was_gone;
} TestData;

static void
on_activate (GSimpleAction *action,
             GVariant      *parameter,
             gpointer       user_data)
{
    TestData *data = user_data;

    data->n_activated += 1;
    data->sheet_was_gone = (adw_window_get_visible_dialog (data->window) == NULL);
}

static void
append_item (GMenu      *menu,
             const char *label,
             const char *action,
             const char *hidden_when)
{
    g_autoptr (GMenuItem) item = g_menu_item_new (label, action);

    if (hidden_when != NULL)
    {
        g_menu_item_set_attribute (item, "hidden-when", "s", hidden_when);
    }
    g_menu_append_item (menu, item);
}

static void
test_rows (void)
{
    g_autoptr (GSimpleActionGroup) group = g_simple_action_group_new ();
    g_autoptr (GSimpleAction) on = g_simple_action_new ("on", NULL);
    g_autoptr (GSimpleAction) off = g_simple_action_new ("off", NULL);
    g_autoptr (GMenu) menu = g_menu_new ();
    g_autoptr (GMenu) section = g_menu_new ();
    g_autoptr (GMenu) submenu = g_menu_new ();
    g_autoptr (GMenuItem) hidden_submenu = g_menu_item_new_submenu ("Hidden Submenu", G_MENU_MODEL (submenu));
    g_autoptr (NautilusMenuSheet) sheet = NULL;
    g_autoptr (GPtrArray) rows = g_ptr_array_new ();
    TestData data = { NULL };

    g_signal_connect (on, "activate", G_CALLBACK (on_activate), &data);
    g_simple_action_set_enabled (off, FALSE);
    g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (on));
    g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (off));

    append_item (menu, "_Open a__b", "view.on", NULL);
    append_item (menu, "Off", "view.off", NULL);
    append_item (menu, "Off and Hidden", "view.off", "action-disabled");
    append_item (section, "Missing and Hidden", "view.missing", "action-missing");
    append_item (section, "Other Group", "window.on", "action-missing");
    append_item (section, "On", "view.on", "action-disabled");
    g_menu_append_section (menu, NULL, G_MENU_MODEL (section));
    append_item (submenu, "Below", "view.on", NULL);
    g_menu_append_submenu (menu, "_Submenu", G_MENU_MODEL (submenu));
    g_menu_item_set_attribute (hidden_submenu, "hidden-when", "s", "action-missing");
    g_menu_append_item (menu, hidden_submenu);

    sheet = g_object_ref_sink (nautilus_menu_sheet_new ("Title", G_MENU_MODEL (menu),
                                                        "view", G_ACTION_GROUP (group)));
    assert_rows (sheet, "Open a_b|(Off)|On|Submenu");

    /* The action may open a dialog, so it has to wait for the sheet to be gone. */
    data.window = g_object_ref_sink (ADW_WINDOW (adw_window_new ()));
    gtk_window_present (GTK_WINDOW (data.window));
    adw_dialog_present (ADW_DIALOG (sheet), GTK_WIDGET (data.window));
    g_assert_true (adw_window_get_visible_dialog (data.window) == ADW_DIALOG (sheet));
    find_rows (adw_dialog_get_child (ADW_DIALOG (sheet)), rows);
    gtk_widget_activate (rows->pdata[0]);
    ITER_CONTEXT_WHILE (data.n_activated == 0);
    g_assert_cmpuint (data.n_activated, ==, 1);
    g_assert_true (data.sheet_was_gone);

    gtk_window_destroy (GTK_WINDOW (data.window));
    g_object_unref (data.window);
}

static void
test_copy_model (void)
{
    g_autoptr (GSimpleActionGroup) group = g_simple_action_group_new ();
    g_autoptr (GMenu) menu = g_menu_new ();
    g_autoptr (GMenu) section = g_menu_new ();
    const char * const left_out[] = { "view.move-to", NULL };
    const char *names[] = { "copy", "move-to", "rename" };

    for (guint i = 0; i < G_N_ELEMENTS (names); i++)
    {
        g_autoptr (GSimpleAction) action = g_simple_action_new (names[i], NULL);

        g_action_map_add_action (G_ACTION_MAP (group), G_ACTION (action));
    }

    append_item (menu, "Rename", "view.rename", NULL);
    append_item (section, "Copy", "view.copy", NULL);
    append_item (section, "Move to…", "view.move-to", NULL);
    g_menu_append_section (menu, NULL, G_MENU_MODEL (section));

    g_autoptr (GMenu) copy = nautilus_menu_sheet_copy_model (G_MENU_MODEL (menu), left_out);
    g_autoptr (NautilusMenuSheet) sheet =
        g_object_ref_sink (nautilus_menu_sheet_new ("Title", G_MENU_MODEL (copy),
                                                    "view", G_ACTION_GROUP (group)));

    assert_rows (sheet, "Rename|Copy to Clipboard");
    /* The menu itself, which wide windows show, is as it was. */
    g_assert_cmpint (g_menu_model_get_n_items (G_MENU_MODEL (section)), ==, 2);
}

int
main (int   argc,
      char *argv[])
{
    gtk_test_init (&argc, &argv, NULL);
    adw_init ();

    g_test_add_func ("/menu-sheet/rows", test_rows);
    g_test_add_func ("/menu-sheet/copy-model", test_copy_model);

    return g_test_run ();
}
