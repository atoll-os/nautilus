/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * On a phone a popover menu has small rows and can reach out of the screen. A
 * bottom sheet has rows which are tall enough for fingers. Priel has a widget
 * for that. This is the only file which knows about it, and without it menus
 * stay popovers.
 */

#include <config.h>

#include "nautilus-menu-sheet.h"

#include <glib/gi18n.h>

#ifdef HAVE_PRIEL
#include <priel.h>
#endif

gboolean
nautilus_menu_sheet_is_supported (void)
{
#ifdef HAVE_PRIEL
    return TRUE;
#else
    return FALSE;
#endif
}

/**
 * nautilus_menu_sheet_new:
 * @title: what the menu is about, such as the name of the file
 * @model: the menu
 *
 * The sheet runs the action after it has closed, when the focus is back where
 * it was. It finds the actions of the window and the application, others have
 * to be added with nautilus_menu_sheet_add_action_group().
 *
 * Returns: (transfer floating) (nullable): a dialog to be presented, or %NULL
 *   if this build has no sheets. Show a popover menu then.
 */
AdwDialog *
nautilus_menu_sheet_new (const char *title,
                         GMenuModel *model)
{
#ifdef HAVE_PRIEL
    AdwDialog *sheet = priel_menu_sheet_new (model);

    adw_dialog_set_title (sheet, title);

    return sheet;
#else
    return NULL;
#endif
}

void
nautilus_menu_sheet_add_action_group (AdwDialog    *sheet,
                                      const char   *prefix,
                                      GActionGroup *action_group)
{
#ifdef HAVE_PRIEL
    priel_menu_sheet_add_action_group (PRIEL_MENU_SHEET (sheet), prefix, action_group);
#endif
}

/**
 * nautilus_menu_sheet_set_custom_child:
 * @sheet: a sheet
 * @id: what the menu model has as "custom"
 * @child: the widget to be shown for that item
 *
 * The same as gtk_popover_menu_add_child().
 */
void
nautilus_menu_sheet_set_custom_child (AdwDialog  *sheet,
                                      const char *id,
                                      GtkWidget  *child)
{
#ifdef HAVE_PRIEL
    priel_menu_sheet_set_custom_child (PRIEL_MENU_SHEET (sheet), id, child);
#endif
}

/**
 * nautilus_menu_sheet_copy_model:
 * @model: a menu
 * @left_out: (array zero-terminated=1): actions which the copy doesn't have
 *
 * The actions which are next to the button that opens the sheet need not be in
 * it again.
 *
 * Returns: (transfer full): a copy of @model as it is now
 */
GMenu *
nautilus_menu_sheet_copy_model (GMenuModel         *model,
                                const char * const *left_out)
{
    GMenu *copy = g_menu_new ();

    for (int i = 0; i < g_menu_model_get_n_items (model); i++)
    {
        g_autoptr (GMenuItem) item = g_menu_item_new_from_model (model, i);
        g_autoptr (GMenuModel) section = g_menu_model_get_item_link (model, i, G_MENU_LINK_SECTION);
        g_autofree char *action = NULL;

        g_menu_model_get_item_attribute (model, i, G_MENU_ATTRIBUTE_ACTION, "s", &action);
        if (action != NULL && g_strv_contains (left_out, action))
        {
            continue;
        }

        if (section != NULL)
        {
            g_autoptr (GMenu) section_copy = nautilus_menu_sheet_copy_model (section, left_out);

            g_menu_item_set_section (item, G_MENU_MODEL (section_copy));
        }

        if (g_strcmp0 (action, "view.copy") == 0)
        {
            /* "Copy" is the button which asks for a folder. */
            g_menu_item_set_label (item, _("Copy to Clipboard"));
        }

        if (g_strcmp0 (action, "win.undo") == 0 || g_strcmp0 (action, "win.redo") == 0)
        {
            /* Most of the time there is nothing to undo, and the way to the
             * rest of the sheet is shorter without them. */
            g_menu_item_set_attribute (item, "hidden-when", "s", "action-disabled");
        }

        g_menu_append_item (copy, item);
    }

    return copy;
}
