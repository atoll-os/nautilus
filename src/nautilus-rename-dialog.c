/*
 * Copyright (C) 2026 The Atoll contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <glib/gi18n.h>

#include "nautilus-rename-dialog.h"

#include "nautilus-directory.h"
#include "nautilus-file-private.h"
#include "nautilus-filename-utilities.h"
#include "nautilus-filename-validator.h"

/**
 * NautilusRenameDialog:
 *
 * The same as `NautilusRenameFilePopover` for narrow windows, where a popover
 * has too little room next to the file and above the keyboard on the screen.
 */
struct _NautilusRenameDialog
{
    AdwDialog parent_instance;

    NautilusFilenameValidator *validator;
    GtkWidget *name_entry;

    NautilusFile *target_file;
    NautilusRenameCallback callback;
    gpointer callback_data;
};

G_DEFINE_FINAL_TYPE (NautilusRenameDialog, nautilus_rename_dialog, ADW_TYPE_DIALOG)

static void
on_feedback_changed (NautilusRenameDialog *self)
{
    if (nautilus_filename_validator_get_has_feedback (self->validator))
    {
        gtk_widget_add_css_class (self->name_entry, "warning");
    }
    else
    {
        gtk_widget_remove_css_class (self->name_entry, "warning");
    }
}

static void
on_name_accepted (NautilusRenameDialog *self)
{
    g_autofree char *name = nautilus_filename_validator_get_new_name (self->validator);

    self->callback (self->target_file, name, self->callback_data);

    adw_dialog_close (ADW_DIALOG (self));
}

static void
on_target_file_changed (NautilusRenameDialog *self)
{
    if (nautilus_file_is_gone (self->target_file))
    {
        adw_dialog_force_close (ADW_DIALOG (self));
    }
}

static void
select_name (NautilusRenameDialog *self)
{
    const char *name = gtk_editable_get_text (GTK_EDITABLE (self->name_entry));
    int end = nautilus_file_is_regular_file (self->target_file) ?
              nautilus_filename_get_extension_char_offset (name) :
              -1;

    /* Without the extension */
    gtk_editable_select_region (GTK_EDITABLE (self->name_entry), 0, end);
}

static gboolean
on_idle_after_focus (gpointer user_data)
{
    /* The dialog might be closed already */
    if (NAUTILUS_RENAME_DIALOG (user_data)->name_entry != NULL)
    {
        select_name (user_data);
    }

    return G_SOURCE_REMOVE;
}

static void
on_first_focus (NautilusRenameDialog *self,
                GtkEventController   *controller)
{
    /* The entry selects everything when it has the focus. */
    g_signal_handlers_disconnect_by_func (controller, on_first_focus, self);
    g_idle_add_full (G_PRIORITY_DEFAULT_IDLE, on_idle_after_focus,
                     g_object_ref (self), g_object_unref);
}

/**
 * nautilus_rename_dialog_new:
 * @target_file: the file to rename
 * @callback: called with the new name, not at all if the user cancels
 * @callback_data: user data for @callback
 */
NautilusRenameDialog *
nautilus_rename_dialog_new (NautilusFile           *target_file,
                            NautilusRenameCallback  callback,
                            gpointer                callback_data)
{
    NautilusRenameDialog *self = g_object_new (NAUTILUS_TYPE_RENAME_DIALOG, NULL);
    gboolean is_folder = nautilus_file_is_directory (target_file);
    g_autoptr (NautilusDirectory) containing_directory = NULL;

    self->target_file = nautilus_file_ref (target_file);
    self->callback = callback;
    self->callback_data = callback_data;

    if (nautilus_file_is_self_owned (target_file))
    {
        containing_directory = nautilus_directory_get_for_file (target_file);
    }
    else
    {
        containing_directory = nautilus_directory_ref (nautilus_file_get_directory (target_file));
    }

    nautilus_filename_validator_set_containing_directory (self->validator, containing_directory);
    nautilus_filename_validator_set_target_is_folder (self->validator, is_folder);
    nautilus_filename_validator_set_original_name (self->validator,
                                                   nautilus_file_get_display_name (target_file));

    adw_dialog_set_title (ADW_DIALOG (self), is_folder ? _("Rename Folder") : _("Rename File"));

    /* The old name needs no feedback */
    g_signal_handlers_block_by_func (self->name_entry,
                                     nautilus_filename_validator_validate, self->validator);
    gtk_editable_set_text (GTK_EDITABLE (self->name_entry), nautilus_file_get_edit_name (target_file));
    g_signal_handlers_unblock_by_func (self->name_entry,
                                       nautilus_filename_validator_validate, self->validator);

    g_signal_connect_object (target_file, "changed",
                             G_CALLBACK (on_target_file_changed), self, G_CONNECT_SWAPPED);

    return self;
}

static void
nautilus_rename_dialog_init (NautilusRenameDialog *self)
{
    g_type_ensure (NAUTILUS_TYPE_FILENAME_VALIDATOR);
    gtk_widget_init_template (GTK_WIDGET (self));

    GtkEventController *focus = gtk_event_controller_focus_new ();

    g_signal_connect_swapped (focus, "enter", G_CALLBACK (on_first_focus), self);
    gtk_widget_add_controller (self->name_entry, focus);
}

static void
nautilus_rename_dialog_dispose (GObject *object)
{
    gtk_widget_dispose_template (GTK_WIDGET (object), NAUTILUS_TYPE_RENAME_DIALOG);

    G_OBJECT_CLASS (nautilus_rename_dialog_parent_class)->dispose (object);
}

static void
nautilus_rename_dialog_finalize (GObject *object)
{
    NautilusRenameDialog *self = NAUTILUS_RENAME_DIALOG (object);

    g_clear_object (&self->target_file);

    G_OBJECT_CLASS (nautilus_rename_dialog_parent_class)->finalize (object);
}

static void
nautilus_rename_dialog_class_init (NautilusRenameDialogClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

    object_class->dispose = nautilus_rename_dialog_dispose;
    object_class->finalize = nautilus_rename_dialog_finalize;

    gtk_widget_class_set_template_from_resource (widget_class,
                                                 "/org/gnome/nautilus/ui/nautilus-rename-dialog.ui");

    gtk_widget_class_bind_template_child (widget_class, NautilusRenameDialog, name_entry);
    gtk_widget_class_bind_template_child (widget_class, NautilusRenameDialog, validator);

    gtk_widget_class_bind_template_callback (widget_class, on_feedback_changed);
    gtk_widget_class_bind_template_callback (widget_class, on_name_accepted);
    gtk_widget_class_bind_template_callback (widget_class, nautilus_filename_validator_try_accept);
    gtk_widget_class_bind_template_callback (widget_class, nautilus_filename_validator_validate);
}
