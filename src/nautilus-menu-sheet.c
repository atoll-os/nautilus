/*
 * Copyright (C) 2026 The GNOME project contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "nautilus-menu-sheet.h"

#include <glib/gi18n.h>

/**
 * NautilusMenuSheet:
 *
 * Shows a menu model as a bottom sheet with rows which are tall enough for
 * fingers. On a phone this replaces a popover menu, which has small rows and
 * can reach out of the screen.
 *
 * It understands the parts of a menu model which the context menus use:
 * sections, submenus, labels, actions with a target and `hidden-when`.
 */

struct _NautilusMenuSheet
{
    AdwDialog parent_instance;

    AdwNavigationView *navigation_view;

    char *prefix;
    GActionGroup *action_group;

    /* To be activated when the sheet is gone, it may open another dialog. */
    char *pending_action;
    GVariant *pending_target;
};

G_DEFINE_FINAL_TYPE (NautilusMenuSheet, nautilus_menu_sheet, ADW_TYPE_DIALOG)

static AdwNavigationPage *create_page (NautilusMenuSheet *self,
                                       const char        *title,
                                       GMenuModel        *model);

/* The name inside of the action group, or NULL if it's not in there. */
static const char *
get_action_name (NautilusMenuSheet *self,
                 const char        *detailed_name)
{
    if (detailed_name == NULL || !g_str_has_prefix (detailed_name, self->prefix))
    {
        return NULL;
    }

    const char *name = detailed_name + strlen (self->prefix);

    if (*name != '.' || !g_action_group_has_action (self->action_group, name + 1))
    {
        return NULL;
    }

    return name + 1;
}

static void
on_row_activated (NautilusMenuSheet *self,
                  GtkWidget         *row)
{
    GMenuModel *submenu = g_object_get_data (G_OBJECT (row), "submenu");

    if (submenu != NULL)
    {
        g_autofree char *title = g_strdup (g_object_get_data (G_OBJECT (row), "title"));

        adw_navigation_view_push (self->navigation_view, create_page (self, title, submenu));
        return;
    }

    GVariant *target = g_object_get_data (G_OBJECT (row), "target");

    g_set_str (&self->pending_action, g_object_get_data (G_OBJECT (row), "action"));
    g_clear_pointer (&self->pending_target, g_variant_unref);
    self->pending_target = target != NULL ? g_variant_ref (target) : NULL;

    adw_dialog_close (ADW_DIALOG (self));
}

static char *
remove_mnemonic (const char *label)
{
    GString *plain = g_string_new (NULL);

    for (const char *c = label; *c != '\0'; c++)
    {
        if (*c == '_' && *(++c) == '\0')
        {
            break;
        }
        g_string_append_c (plain, *c);
    }

    return g_string_free (plain, FALSE);
}

static GtkWidget *
create_row (NautilusMenuSheet *self,
            GMenuModel        *model,
            int                index)
{
    g_autofree char *label = NULL;
    g_autofree char *action = NULL;
    g_autofree char *hidden_when = NULL;
    g_autoptr (GMenuModel) submenu = g_menu_model_get_item_link (model, index, G_MENU_LINK_SUBMENU);

    g_menu_model_get_item_attribute (model, index, G_MENU_ATTRIBUTE_LABEL, "s", &label);
    g_menu_model_get_item_attribute (model, index, G_MENU_ATTRIBUTE_ACTION, "s", &action);
    g_menu_model_get_item_attribute (model, index, "hidden-when", "s", &hidden_when);

    if (label == NULL)
    {
        return NULL;
    }

    const char *name = get_action_name (self, action);
    gboolean enabled = (submenu != NULL ||
                        (name != NULL && g_action_group_get_action_enabled (self->action_group, name)));

    /* As in GTK, a submenu has no action. The menus rely on this to hide it. */
    if (hidden_when != NULL &&
        (name == NULL || (!enabled && g_str_equal (hidden_when, "action-disabled"))))
    {
        return NULL;
    }

    GtkWidget *row = adw_action_row_new ();
    char *title = remove_mnemonic (label);

    adw_preferences_row_set_use_markup (ADW_PREFERENCES_ROW (row), FALSE);
    adw_preferences_row_set_title (ADW_PREFERENCES_ROW (row), title);
    gtk_list_box_row_set_activatable (GTK_LIST_BOX_ROW (row), TRUE);
    gtk_widget_set_sensitive (row, enabled);
    g_object_set_data_full (G_OBJECT (row), "title", title, g_free);

    if (submenu != NULL)
    {
        g_object_set_data_full (G_OBJECT (row), "submenu", g_object_ref (submenu), g_object_unref);
        adw_action_row_add_suffix (ADW_ACTION_ROW (row),
                                   gtk_image_new_from_icon_name ("go-next-symbolic"));
    }
    else
    {
        GVariant *target = g_menu_model_get_item_attribute_value (model, index,
                                                                  G_MENU_ATTRIBUTE_TARGET, NULL);

        g_object_set_data_full (G_OBJECT (row), "action", g_strdup (name), g_free);
        if (target != NULL)
        {
            g_object_set_data_full (G_OBJECT (row), "target", target, (GDestroyNotify) g_variant_unref);
        }
    }

    return row;
}

/* Items which are next to each other go into one list, a section starts the
 * next list. */
static void
append_items (NautilusMenuSheet *self,
              GtkBox            *box,
              GMenuModel        *model)
{
    GtkWidget *list = NULL;

    for (int i = 0; i < g_menu_model_get_n_items (model); i++)
    {
        g_autoptr (GMenuModel) section = g_menu_model_get_item_link (model, i, G_MENU_LINK_SECTION);

        if (section != NULL)
        {
            append_items (self, box, section);
            list = NULL;
            continue;
        }

        GtkWidget *row = create_row (self, model, i);

        if (row == NULL)
        {
            continue;
        }

        if (list == NULL)
        {
            list = gtk_list_box_new ();
            gtk_list_box_set_selection_mode (GTK_LIST_BOX (list), GTK_SELECTION_NONE);
            gtk_widget_add_css_class (list, "boxed-list");
            g_signal_connect_swapped (list, "row-activated", G_CALLBACK (on_row_activated), self);
            gtk_box_append (box, list);
        }
        gtk_list_box_append (GTK_LIST_BOX (list), row);
    }
}

static AdwNavigationPage *
create_page (NautilusMenuSheet *self,
             const char        *title,
             GMenuModel        *model)
{
    GtkWidget *toolbar_view = adw_toolbar_view_new ();
    GtkWidget *scrolled_window = gtk_scrolled_window_new ();
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);

    gtk_widget_set_margin_top (box, 6);
    gtk_widget_set_margin_bottom (box, 18);
    gtk_widget_set_margin_start (box, 12);
    gtk_widget_set_margin_end (box, 12);
    append_items (self, GTK_BOX (box), model);

    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled_window),
                                    GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height (GTK_SCROLLED_WINDOW (scrolled_window), TRUE);
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled_window), box);

    adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (toolbar_view), adw_header_bar_new ());
    adw_toolbar_view_set_content (ADW_TOOLBAR_VIEW (toolbar_view), scrolled_window);

    return adw_navigation_page_new (toolbar_view, title);
}

static void
nautilus_menu_sheet_closed (AdwDialog *dialog)
{
    NautilusMenuSheet *self = NAUTILUS_MENU_SHEET (dialog);
    g_autofree char *action = g_steal_pointer (&self->pending_action);
    g_autoptr (GVariant) target = g_steal_pointer (&self->pending_target);

    if (action != NULL)
    {
        g_action_group_activate_action (self->action_group, action, target);
    }
}

static void
nautilus_menu_sheet_dispose (GObject *object)
{
    NautilusMenuSheet *self = NAUTILUS_MENU_SHEET (object);

    g_clear_pointer (&self->prefix, g_free);
    g_clear_pointer (&self->pending_action, g_free);
    g_clear_pointer (&self->pending_target, g_variant_unref);
    g_clear_object (&self->action_group);

    G_OBJECT_CLASS (nautilus_menu_sheet_parent_class)->dispose (object);
}

static void
nautilus_menu_sheet_class_init (NautilusMenuSheetClass *klass)
{
    G_OBJECT_CLASS (klass)->dispose = nautilus_menu_sheet_dispose;
    ADW_DIALOG_CLASS (klass)->closed = nautilus_menu_sheet_closed;
}

static void
nautilus_menu_sheet_init (NautilusMenuSheet *self)
{
    self->navigation_view = ADW_NAVIGATION_VIEW (adw_navigation_view_new ());
    adw_navigation_view_set_vhomogeneous (self->navigation_view, FALSE);
    adw_dialog_set_child (ADW_DIALOG (self), GTK_WIDGET (self->navigation_view));
    adw_dialog_set_content_width (ADW_DIALOG (self), 360);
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

        g_menu_append_item (copy, item);
    }

    return copy;
}

/**
 * nautilus_menu_sheet_new:
 * @title: what the menu is about, such as the name of the file
 * @model: the menu
 * @prefix: the prefix which the actions in @model have
 * @action_group: where to find these actions
 *
 * Returns: (transfer floating): a dialog to be presented
 */
NautilusMenuSheet *
nautilus_menu_sheet_new (const char   *title,
                         GMenuModel   *model,
                         const char   *prefix,
                         GActionGroup *action_group)
{
    NautilusMenuSheet *self = g_object_new (NAUTILUS_TYPE_MENU_SHEET,
                                            "title", title,
                                            NULL);

    self->prefix = g_strdup (prefix);
    self->action_group = g_object_ref (action_group);
    adw_navigation_view_push (self->navigation_view, create_page (self, title, model));

    return self;
}
