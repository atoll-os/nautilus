/*
 * Copyright (C) 2026 The GNOME project contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define G_LOG_DOMAIN "test-menu-sheet"

#include <test-utilities.h>

#include <nautilus-menu-sheet.h>

/* The labels of all items, in the order in which they show */
static void
append_labels (GMenuModel *model,
               GString    *labels)
{
    for (int i = 0; i < g_menu_model_get_n_items (model); i++)
    {
        g_autoptr (GMenuModel) section = g_menu_model_get_item_link (model, i, G_MENU_LINK_SECTION);
        g_autofree char *label = NULL;

        if (section != NULL)
        {
            append_labels (section, labels);
        }
        else if (g_menu_model_get_item_attribute (model, i, G_MENU_ATTRIBUTE_LABEL, "s", &label))
        {
            g_string_append_printf (labels, "%s%s", labels->len > 0 ? "|" : "", label);
        }
    }
}

static void
test_copy_model (void)
{
    g_autoptr (GMenu) menu = g_menu_new ();
    g_autoptr (GMenu) section = g_menu_new ();
    const char * const left_out[] = { "view.move-to", NULL };

    g_menu_append (menu, "Rename", "view.rename");
    g_menu_append (section, "Copy", "view.copy");
    g_menu_append (section, "Move to…", "view.move-to");
    g_menu_append_section (menu, NULL, G_MENU_MODEL (section));

    g_autoptr (GMenu) copy = nautilus_menu_sheet_copy_model (G_MENU_MODEL (menu), left_out);
    g_autoptr (GString) labels = g_string_new (NULL);

    append_labels (G_MENU_MODEL (copy), labels);
    g_assert_cmpstr (labels->str, ==, "Rename|Copy to Clipboard");
    /* The menu itself, which wide windows show, is as it was. */
    g_assert_cmpint (g_menu_model_get_n_items (G_MENU_MODEL (section)), ==, 2);
}

int
main (int   argc,
      char *argv[])
{
    gtk_test_init (&argc, &argv, NULL);
    adw_init ();

    g_test_add_func ("/menu-sheet/copy-model", test_copy_model);

    return g_test_run ();
}
