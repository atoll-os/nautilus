/*
 * Copyright © 2025 Khalid Abu Shawarib <kas@gnome.org>
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define G_LOG_DOMAIN "test-files-view"

#include <test-utilities.h>

#include <nautilus-application.h>
#include <nautilus-back-swipe.h>
#include <nautilus-enums.h>
#include <nautilus-file.h>
#include <nautilus-file-chooser.h>
#include <nautilus-file-operations.h>
#include <nautilus-file-undo-manager.h>
#include <nautilus-file-utilities.h>
#include <nautilus-files-view.h>
#include <nautilus-global-preferences.h>
#include <nautilus-list-base.h>
#include <nautilus-resources.h>
#include <nautilus-query.h>
#include <nautilus-rename-dialog.h>
#include <nautilus-tag-manager.h>
#include <nautilus-view-cell.h>
#include <nautilus-view-info.h>
#include <nautilus-view-item.h>
#include <nautilus-view-model.h>
#include <nautilus-window-slot.h>

#define G_LOG_DOMAIN "test-files-view"

static gboolean
ptr_arrays_equal_unordered (GPtrArray *a,
                            GPtrArray *b)
{
    if (a->len != b->len)
    {
        return FALSE;
    }

    for (guint i = 0; i < a->len; i++)
    {
        if (!g_ptr_array_find (b, a->pdata[i], NULL))
        {
            return FALSE;
        }
    }

    return TRUE;
}

static gboolean
ptr_array_is_subset (GPtrArray *subset,
                     GPtrArray *set)
{
    if (subset->len > set->len)
    {
        return FALSE;
    }

    for (guint i = 0; i < subset->len; i++)
    {
        if (!g_ptr_array_find (set, subset->pdata[i], NULL))
        {
            return FALSE;
        }
    }

    return TRUE;
}

static void
set_true (gboolean *data)
{
    *data = TRUE;
}

static void
collect_renamed_files (NautilusFile *file,
                       GFile        *result_location,
                       GError       *error,
                       gpointer      callback_data)
{
    GPtrArray *renamed_files_arr = callback_data;

    g_ptr_array_add (renamed_files_arr, nautilus_file_ref (file));
}

static void
collect_changed_files (NautilusFilesView *view,
                       NautilusFile      *file,
                       NautilusDirectory *directory,
                       GPtrArray         *data_files)
{
    /* Ignore duplicate change emissions originating from nautilus-directory */
    if (!g_ptr_array_find (data_files, file, NULL))
    {
        g_ptr_array_add (data_files, nautilus_file_ref (file));
    }
}

static void
file_changes_done (NautilusFilesView *view,
                   gpointer           user_data)
{
    gboolean *end_of_changes = user_data;

    *end_of_changes = TRUE;
}

static NautilusFilesView *
create_view_with_slot (NautilusMode         mode,
                       uint                 view_id,
                       NautilusWindowSlot **slot_out)
{
    NautilusWindowSlot *slot = nautilus_window_slot_new (mode);
    g_autoptr (GFile) location = g_file_new_for_path (g_get_home_dir ());

    /* Open the location to trigger view creation */
    nautilus_window_slot_open_location_full (slot, location, NULL);

    /* The slot creates its content view after asynchronous loading */
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_current_view (slot) == NULL);

    NautilusFilesView *view = nautilus_window_slot_get_current_view (slot);
    if (nautilus_files_view_get_view_id (view) != view_id)
    {
        nautilus_files_view_change (view, view_id);
    }

    *slot_out = slot;

    return g_object_ref (view);
}

static void
run_view_zoom_testcase (GSettings   *view_setting,
                        const gchar *zoom_setting_key,
                        uint         default_zoom_level,
                        uint         view_id)
{
    g_settings_set_enum (view_setting, zoom_setting_key, default_zoom_level);

    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (NautilusFilesView) files_view = create_view_with_slot (NAUTILUS_MODE_BROWSE,
                                                                      view_id,
                                                                      &slot);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());
    NautilusListBase *list_base = nautilus_files_view_get_private_list_base (files_view);
    NautilusViewInfo view_info = nautilus_list_base_get_view_info (list_base);
    const guint file_count = 10;

    create_multiple_files ("zoom_test", file_count);

    nautilus_files_view_set_location (files_view, tmp_location);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    GActionGroup *group = nautilus_files_view_get_private_action_group (files_view);
    GAction *action_zoom_in = g_action_map_lookup_action (G_ACTION_MAP (group), "zoom-in");
    GAction *action_zoom_out = g_action_map_lookup_action (G_ACTION_MAP (group), "zoom-out");
    GAction *action_zoom_standard = g_action_map_lookup_action (G_ACTION_MAP (group),
                                                                "zoom-standard");

    /* Zoom in until we reach the max (action becomes disabled) */
    while (g_action_get_enabled (action_zoom_in))
    {
        gtk_widget_activate_action (GTK_WIDGET (files_view), "view.zoom-in", NULL);
        g_assert_true (g_action_get_enabled (action_zoom_out));
    }
    g_assert_true (g_action_get_enabled (action_zoom_standard));
    g_assert_cmpint (g_settings_get_enum (view_setting, zoom_setting_key),
                     ==,
                     view_info.zoom_level_max);

    /* Zoom out until we reach the max (action becomes disabled) */
    while (g_action_get_enabled (action_zoom_out))
    {
        gtk_widget_activate_action (GTK_WIDGET (files_view), "view.zoom-out", NULL);
        g_assert_true (g_action_get_enabled (action_zoom_in));
    }
    g_assert_true (g_action_get_enabled (action_zoom_standard));
    g_assert_cmpint (g_settings_get_enum (view_setting, zoom_setting_key),
                     ==,
                     view_info.zoom_level_min);

    /* Now set to standard and ensure the standard action becomes disabled */
    gtk_widget_activate_action (GTK_WIDGET (files_view), "view.zoom-standard", NULL);
    g_assert_true (g_action_get_enabled (action_zoom_in));
    g_assert_true (g_action_get_enabled (action_zoom_out));
    g_assert_false (g_action_get_enabled (action_zoom_standard));
    g_assert_cmpint (g_settings_get_enum (view_setting, zoom_setting_key),
                     ==,
                     view_info.zoom_level_standard);

    test_clear_tmp_dir ();
}

static void
test_zoom_actions (void)
{
    struct
    {
        GSettings *view_setting;
        const gchar *zoom_setting_key;
        uint default_zoom_level;
        uint view_id;
    } testcases[] =
    {
        {
            nautilus_list_view_preferences,
            NAUTILUS_PREFERENCES_LIST_VIEW_DEFAULT_ZOOM_LEVEL,
            NAUTILUS_LIST_ZOOM_LEVEL_MEDIUM,
            NAUTILUS_VIEW_LIST_ID,
        },
        {
            nautilus_icon_view_preferences,
            NAUTILUS_PREFERENCES_ICON_VIEW_DEFAULT_ZOOM_LEVEL,
            NAUTILUS_GRID_ZOOM_LEVEL_MEDIUM,
            NAUTILUS_VIEW_GRID_ID,
        },
    };

    for (uint i = 0; i < G_N_ELEMENTS (testcases); i++)
    {
        run_view_zoom_testcase (testcases[i].view_setting,
                                testcases[i].zoom_setting_key,
                                testcases[i].default_zoom_level,
                                testcases[i].view_id);
    }
}

const GStrv hidden_files_hierarchy = (char *[])
{
    "my_file",
    "my.file",
    "my_file.",
    "~my_file",
    "hidden_temp_file~",
    ".my_hidden_file",
    ".very_hidden_file~",
    "my_indirectly_hidden_file",
    "my_indirectly_hidden_tmp_file~",
    ".hidden",
    NULL
};


typedef struct
{
    gboolean success;
    GMainLoop *loop;
} ExtractionTestData;

static ExtractionTestData *
extraction_test_data_new (void)
{
    ExtractionTestData *data = g_new0 (ExtractionTestData, 1);

    data->loop = g_main_loop_new (NULL, FALSE);

    return data;
}

static void
extraction_test_data_free (ExtractionTestData *data)
{
    g_clear_pointer (&data->loop, g_main_loop_unref);
    g_free (data);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (ExtractionTestData, extraction_test_data_free)

static void
compress_callback (GFile    *new_file,
                   gboolean  success,
                   gpointer  user_data)
{
    ExtractionTestData *data = user_data;

    data->success = success;
    g_main_loop_quit (data->loop);
}

static void
test_extract_action (void)
{
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (NautilusFilesView) files_view = create_view_with_slot (NAUTILUS_MODE_BROWSE, NAUTILUS_VIEW_GRID_ID, &slot);
    NautilusViewModel *model = nautilus_files_view_get_private_model (files_view);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());
    g_autoptr (GError) error = NULL;
    /* Create a file that will be compressed into an archive */
    g_autoptr (GFile) document_location = g_file_get_child (tmp_location, "document");
    g_autoptr (GFileOutputStream) output_stream = g_file_create (document_location,
                                                                 G_FILE_CREATE_NONE, NULL, NULL);
    g_autoptr (GFile) archive_file = g_file_get_child (tmp_location, "document.zip");
    g_autoptr (ExtractionTestData) compress_data = extraction_test_data_new ();

    g_assert_nonnull (output_stream);
    g_output_stream_close (G_OUTPUT_STREAM (output_stream), NULL, &error);
    g_assert_no_error (error);

    /* Compress it into a .zip archive */
    nautilus_file_operations_compress (&(GList){ .data = document_location },
                                       archive_file,
                                       AUTOAR_FORMAT_ZIP,
                                       AUTOAR_FILTER_NONE,
                                       NULL,
                                       NULL,
                                       NULL,
                                       compress_callback,
                                       compress_data);
    g_main_loop_run (compress_data->loop);
    g_assert_true (compress_data->success);
    g_assert_true (g_file_query_exists (archive_file, NULL));

    /* Delete the inner file so we can verify extraction recreates it */
    g_assert_true (g_file_delete (document_location, NULL, NULL));
    g_assert_false (g_file_query_exists (document_location, NULL));

    nautilus_files_view_set_location (files_view, tmp_location);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    GActionGroup *group = nautilus_files_view_get_private_action_group (files_view);
    GAction *action_extract_here = g_action_map_lookup_action (G_ACTION_MAP (group),
                                                               "extract-here");

    g_assert_nonnull (action_extract_here);
    /* With no selection, action should be disabled */
    g_assert_false (g_action_get_enabled (action_extract_here));

    /* Select the archive file and extract it with the action */
    g_autoptr (NautilusFile) archive_nautilus_file = nautilus_file_get (archive_file);
    g_autoptr (NautilusFile) document_file = NULL;
    g_autolist (NautilusFile) out_selection = NULL;

    nautilus_files_view_set_selection (files_view,
                                       &(GList) { .data = archive_nautilus_file},
                                       NAUTILUS_SELECTION_SOURCE_MANUAL);

    /* It will switch between default activation and "extract-here" depending
     * on whether Files is the default app for zip archives. */
    if (g_action_get_enabled (action_extract_here))
    {
        gtk_widget_activate_action (GTK_WIDGET (files_view), "view.extract-here", NULL);
    }
    else
    {
        GAction *action_default_activate =
            g_action_map_lookup_action (G_ACTION_MAP (group), "open-with-default-application");

        g_assert_true (g_action_get_enabled (action_default_activate));
        gtk_widget_activate_action (GTK_WIDGET (files_view),
                                    "view.open-with-default-application", NULL);
    }

    document_file = nautilus_file_get (document_location);
    ITER_CONTEXT_WHILE (nautilus_view_model_get_item_for_file (model, document_file) == NULL);
    g_assert_true (g_file_query_exists (document_location, NULL));

    out_selection = nautilus_files_view_get_selection (files_view);
    g_assert_nonnull (out_selection);
    g_assert_cmpint (g_list_length (out_selection), ==, 1);
    g_assert_cmpint (nautilus_files_view_get_selection_source (files_view),
                     ==,
                     NAUTILUS_SELECTION_SOURCE_OP_DONE);
    /* With text file selected, action should be disabled */
    g_assert_false (g_action_get_enabled (action_extract_here));

    test_clear_tmp_dir ();
}

static void
test_selection_actions (void)
{
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (NautilusFilesView) files_view = create_view_with_slot (NAUTILUS_MODE_BROWSE,
                                                                      NAUTILUS_VIEW_GRID_ID,
                                                                      &slot);
    NautilusViewModel *model = nautilus_files_view_get_private_model (files_view);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());
    const guint file_count = 10, selected_count = 4;
    g_autoptr (NautilusFileList) selection_set = NULL;
    NautilusFileList *got_selection = NULL;
    guint got_count;

    /* Need to subtract one since it creates an extra directory. */
    create_multiple_files ("select_test", file_count - 1);

    nautilus_files_view_set_location (files_view, tmp_location);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    for (guint i = 0; i < selected_count; i++)
    {
        g_autofree gchar *name = g_strdup_printf ("select_test_file_%u", i);
        g_autoptr (GFile) location = g_file_get_child (tmp_location, name);
        g_autoptr (NautilusFile) file = nautilus_file_get (location);

        selection_set = g_list_append (selection_set, nautilus_file_ref (file));
    }

    /* Set the selection on the view */
    nautilus_files_view_set_selection (files_view,
                                       selection_set,
                                       NAUTILUS_SELECTION_SOURCE_AUTO);

    /* Retrieve selection and verify it matches what we set */
    got_selection = nautilus_files_view_get_selection (files_view);
    got_count = g_list_length (got_selection);

    g_assert_cmpint (nautilus_files_view_get_selection_source (files_view),
                     ==,
                     NAUTILUS_SELECTION_SOURCE_AUTO);
    g_assert_cmpint (got_count, ==, selected_count);

    for (NautilusFileList *l = got_selection; l != NULL; l = l->next)
    {
        NautilusFile *file = l->data;
        NautilusViewItem *item = nautilus_view_model_get_item_for_file (model, file);

        g_assert_nonnull (item);
        g_assert_nonnull (g_list_find (selection_set, file));
    }
    g_clear_pointer (&got_selection, nautilus_file_list_free);

    /* Invert selection */
    gtk_widget_activate_action (GTK_WIDGET (files_view), "view.invert-selection", NULL);
    got_selection = nautilus_files_view_get_selection (files_view);
    got_count = g_list_length (got_selection);

    g_assert_cmpint (nautilus_files_view_get_selection_source (files_view),
                     ==,
                     NAUTILUS_SELECTION_SOURCE_MANUAL);
    g_assert_cmpint (got_count, ==, file_count - selected_count);

    for (NautilusFileList *l = got_selection; l != NULL; l = l->next)
    {
        NautilusFile *file = l->data;
        NautilusViewItem *item = nautilus_view_model_get_item_for_file (model, file);

        g_assert_nonnull (item);
        g_assert_null (g_list_find (selection_set, file));
    }
    g_clear_pointer (&got_selection, nautilus_file_list_free);

    /* Select all */
    gtk_widget_activate_action (GTK_WIDGET (files_view), "view.select-all", NULL);
    got_selection = nautilus_files_view_get_selection (files_view);
    got_count = g_list_length (got_selection);

    g_assert_cmpint (nautilus_files_view_get_selection_source (files_view),
                     ==,
                     NAUTILUS_SELECTION_SOURCE_MANUAL);
    g_assert_cmpint (got_count, ==, file_count);
    g_assert_cmpint (got_count, ==, g_list_model_get_n_items (G_LIST_MODEL (model)));
    g_clear_pointer (&got_selection, nautilus_file_list_free);

    /* Invert selection to clear selection. */
    gtk_widget_activate_action (GTK_WIDGET (files_view), "view.invert-selection", NULL);
    got_selection = nautilus_files_view_get_selection (files_view);

    g_assert_cmpint (nautilus_files_view_get_selection_source (files_view),
                     ==,
                     NAUTILUS_SELECTION_SOURCE_MANUAL);
    g_assert_null (got_selection);
    g_clear_pointer (&got_selection, nautilus_file_list_free);

    test_clear_tmp_dir ();
}

static void
test_selection_source_in_search (void)
{
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (NautilusFilesView) files_view = create_view_with_slot (NAUTILUS_MODE_BROWSE,
                                                                      NAUTILUS_VIEW_GRID_ID,
                                                                      &slot);
    NautilusViewModel *model = nautilus_files_view_get_private_model (files_view);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());
    const guint file_count = 10;
    g_autoptr (NautilusQuery) search_query = nautilus_query_new ();
    NautilusFileList *got_selection = NULL;

    /* Need to subtract one since it creates an extra directory. */
    create_multiple_files ("select_test", file_count - 1);

    nautilus_files_view_set_location (files_view, tmp_location);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    g_assert_cmpint (g_list_model_get_n_items (G_LIST_MODEL (model)), ==, file_count);

    nautilus_query_set_text (search_query, "2");
    nautilus_query_set_location (search_query, tmp_location);
    nautilus_files_view_set_search_query (files_view, search_query);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    g_assert_cmpint (nautilus_files_view_get_selection_source (files_view),
                     ==,
                     NAUTILUS_SELECTION_SOURCE_IN_SEARCH);

    got_selection = nautilus_files_view_get_selection (files_view);
    g_assert_cmpint (g_list_length (got_selection), ==, 1);
    g_clear_pointer (&got_selection, nautilus_file_list_free);

    /* Cannot check for NAUTILUS_SELECTION_SOURCE_AFTER_SEARCH because it is
     * set through selection restoration through the slot. */

    test_clear_tmp_dir ();
}

static void
test_open_item_location_in_search (void)
{
    const GStrv test_hierarchy = (char *[]) {
        "dir/",
        "dir/my_nested_file",
        NULL
    };
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (NautilusFilesView) files_view = create_view_with_slot (NAUTILUS_MODE_BROWSE,
                                                                      NAUTILUS_VIEW_GRID_ID,
                                                                      &slot);
    NautilusViewModel *model = nautilus_files_view_get_private_model (files_view);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());
    g_autoptr (NautilusQuery) search_query = nautilus_query_new ();
    g_autoptr (GFile) dir_location = g_file_get_child (tmp_location, "dir");
    g_autoptr (GFile) nested_file_location = g_file_get_child (dir_location, "my_nested_file");
    g_autolist (NautilusFile) out_selection = NULL;
    g_autoptr (GFile) out_location = NULL;

    file_hierarchy_create (test_hierarchy, "");

    nautilus_files_view_set_location (files_view, tmp_location);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    /* The model should contain only the nested directory at this level. */
    g_assert_cmpint (g_list_model_get_n_items (G_LIST_MODEL (model)), ==, 1);

    /* Search for the nested file. */
    nautilus_query_set_text (search_query, "my_nested_file");
    nautilus_query_set_location (search_query, tmp_location);
    nautilus_files_view_set_search_query (files_view, search_query);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    g_assert_cmpint (nautilus_files_view_get_selection_source (files_view),
                     ==,
                     NAUTILUS_SELECTION_SOURCE_IN_SEARCH);

    /* Trigger the open-item-location action while searching. */
    gtk_widget_activate_action (GTK_WIDGET (files_view), "view.open-item-location", NULL);
    ITER_CONTEXT_WHILE (!g_file_equal (dir_location,
                                       nautilus_files_view_get_location (files_view)));

    out_selection = nautilus_files_view_get_selection (files_view);
    g_assert_cmpint (g_list_length (out_selection), ==, 1);
    out_location = nautilus_file_get_location (out_selection->data);
    g_assert_true (g_file_equal (out_location, nested_file_location));

    /* FIXME: This doesn't work since the slot doesn't store pending selection
     * source.
     * g_assert_cmpint (nautilus_files_view_get_selection_source (files_view),
     *                  ==,
     *                  NAUTILUS_SELECTION_SOURCE_AFTER_SEARCH); */

    test_clear_tmp_dir ();
}

static void
test_selection_source_operation (void)
{
    GStrv files_hierarchy = (char *[]) {
        "file_1",
        "file_2",
        "file_3",
        "file_4",
        NULL
    };
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (NautilusFilesView) files_view = create_view_with_slot (NAUTILUS_MODE_BROWSE,
                                                                      NAUTILUS_VIEW_GRID_ID,
                                                                      &slot);
    NautilusViewModel *model = nautilus_files_view_get_private_model (files_view);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());
    const guint file_count = 4;
    const guint selected_count = 2;
    g_autolist (GFile) file_list = NULL;
    g_autoptr (NautilusFileList) first_selection = NULL;
    g_autoptr (NautilusFileList) second_selection = NULL;
    NautilusFileList *got_selection = NULL;

    file_hierarchy_create (files_hierarchy, "");

    nautilus_files_view_set_location (files_view, tmp_location);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    g_assert_cmpint (g_list_model_get_n_items (G_LIST_MODEL (model)), ==, file_count);

    /* Build two disjoint selection sets. */
    file_list = file_hierarchy_get_files_list (files_hierarchy, "", TRUE);

    for (guint i = 0; i < selected_count; i++)
    {
        GFile *location = g_list_nth_data (file_list, i);
        g_autoptr (NautilusFile) file = nautilus_file_get (location);

        first_selection = g_list_append (first_selection, g_steal_pointer (&file));
    }
    for (guint i = selected_count; i < file_count; i++)
    {
        GFile *location = g_list_nth_data (file_list, i);
        g_autoptr (NautilusFile) file = nautilus_file_get (location);

        second_selection = g_list_append (second_selection, g_steal_pointer (&file));
    }

    /* Set a selection with MANUAL source, then start a copy operation, then
     * wait for the operation to complete, verifying the selection source
     * transitions correctly at each step.
     */

    /*
     * #1: No manual selection before the operation ends
     */
    nautilus_files_view_set_selection (files_view,
                                       first_selection,
                                       NAUTILUS_SELECTION_SOURCE_MANUAL);
    g_assert_cmpint (nautilus_files_view_get_selection_source (files_view),
                     ==,
                     NAUTILUS_SELECTION_SOURCE_MANUAL);
    got_selection = nautilus_files_view_get_selection (files_view);
    g_assert_cmpint (g_list_length (got_selection), ==, selected_count);
    g_clear_pointer (&got_selection, nautilus_file_list_free);

    gtk_widget_activate_action (GTK_WIDGET (files_view), "view.copy", NULL);
    gtk_widget_activate_action (GTK_WIDGET (files_view), "view.paste", NULL);
    got_selection = nautilus_files_view_get_selection (files_view);
    g_assert_cmpint (g_list_length (got_selection), ==, selected_count);
    g_assert_cmpint (nautilus_files_view_get_selection_source (files_view),
                     ==,
                     NAUTILUS_SELECTION_SOURCE_OP_START);
    g_clear_pointer (&got_selection, nautilus_file_list_free);

    ITER_CONTEXT_WHILE (nautilus_files_view_get_selection_source (files_view) !=
                        NAUTILUS_SELECTION_SOURCE_OP_DONE);
    got_selection = nautilus_files_view_get_selection (files_view);
    g_assert_cmpint (g_list_length (got_selection), ==, selected_count);
    g_clear_pointer (&got_selection, nautilus_file_list_free);

    /*
     * #2: Manual selection before the operation ends
     */
    nautilus_files_view_set_selection (files_view,
                                       first_selection,
                                       NAUTILUS_SELECTION_SOURCE_MANUAL);
    g_assert_cmpint (nautilus_files_view_get_selection_source (files_view),
                     ==,
                     NAUTILUS_SELECTION_SOURCE_MANUAL);
    got_selection = nautilus_files_view_get_selection (files_view);
    g_assert_cmpint (g_list_length (got_selection), ==, selected_count);
    g_clear_pointer (&got_selection, nautilus_file_list_free);

    gtk_widget_activate_action (GTK_WIDGET (files_view), "view.copy", NULL);
    gtk_widget_activate_action (GTK_WIDGET (files_view), "view.paste", NULL);
    got_selection = nautilus_files_view_get_selection (files_view);
    g_assert_cmpint (g_list_length (got_selection), ==, selected_count);
    g_assert_cmpint (nautilus_files_view_get_selection_source (files_view),
                     ==,
                     NAUTILUS_SELECTION_SOURCE_OP_START);
    g_clear_pointer (&got_selection, nautilus_file_list_free);

    nautilus_files_view_set_selection (files_view,
                                       second_selection,
                                       NAUTILUS_SELECTION_SOURCE_MANUAL);
    g_assert_cmpint (nautilus_files_view_get_selection_source (files_view),
                     ==,
                     NAUTILUS_SELECTION_SOURCE_MANUAL);

    ITER_CONTEXT_WHILE (nautilus_file_undo_manager_get_state () ==
                        NAUTILUS_FILE_UNDO_MANAGER_STATE_NONE);
    got_selection = nautilus_files_view_get_selection (files_view);
    g_assert_cmpint (g_list_length (got_selection), ==, selected_count);
    g_assert_cmpint (nautilus_files_view_get_selection_source (files_view),
                     ==,
                     NAUTILUS_SELECTION_SOURCE_MANUAL);
    g_clear_pointer (&got_selection, nautilus_file_list_free);

    test_clear_tmp_dir ();
}

static void
create_hidden_files (void)
{
    g_autoptr (GFile) hidden_list_file = g_file_new_build_filename (test_get_tmp_dir (),
                                                                    ".hidden",
                                                                    NULL);
    const gchar *content = "my_indirectly_hidden_file\n"
                           "my_indirectly_hidden_tmp_file~\n";
    g_autoptr (GError) error = NULL;

    file_hierarchy_create (hidden_files_hierarchy, "");

    g_file_replace_contents (hidden_list_file,
                             content,
                             strlen (content),
                             NULL,
                             FALSE,
                             G_FILE_CREATE_NONE,
                             NULL,
                             NULL,
                             &error);
    g_assert_no_error (error);
}

static void
test_hidden_files_renamed (void)
{
    g_settings_set_boolean (gtk_filechooser_preferences,
                            NAUTILUS_PREFERENCES_SHOW_HIDDEN_FILES,
                            FALSE);

    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (NautilusFilesView) files_view = create_view_with_slot (NAUTILUS_MODE_BROWSE,
                                                                      NAUTILUS_VIEW_GRID_ID,
                                                                      &slot);
    NautilusViewModel *model = nautilus_files_view_get_private_model (files_view);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());
    const guint renamed_file_count = 4;
    g_autoptr (GPtrArray) renamed_files_arr = g_ptr_array_new_full (renamed_file_count,
                                                                    (GDestroyNotify) nautilus_file_unref);
    g_autoptr (GPtrArray) changed_files_arr = g_ptr_array_new_full (renamed_file_count,
                                                                    (GDestroyNotify) nautilus_file_unref);

    create_hidden_files ();

    /* Load the directory with hidden files not shown. */
    nautilus_files_view_set_location (NAUTILUS_FILES_VIEW (files_view), tmp_location);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    /* Rename a few hidden files to visible names and verify they appear. */
    g_signal_connect (files_view, "file-changed",
                      G_CALLBACK (collect_changed_files), changed_files_arr);

    for (guint i = 0, renamed = 0; hidden_files_hierarchy[i] != NULL && renamed < renamed_file_count; i++)
    {
        const gchar *orig_name = hidden_files_hierarchy[i];

        /* Only pick hidden entries */
        if (strstr (orig_name, "hidden") == NULL)
        {
            continue;
        }

        g_autoptr (GFile) location = g_file_new_build_filename (test_get_tmp_dir (), orig_name, NULL);
        g_autoptr (NautilusFile) file = nautilus_file_get (location);
        NautilusViewItem *item = nautilus_view_model_get_item_for_file (model, file);
        g_autofree gchar *new_name = g_strdup_printf ("renamed_visible_%u", renamed);

        /* Ensure hidden files are not visible initially. */
        g_assert_true (nautilus_file_is_hidden_file (file));
        g_assert_null (item);

        nautilus_file_rename (file, new_name, collect_renamed_files, renamed_files_arr);
        renamed++;
    }

    ITER_CONTEXT_WHILE (changed_files_arr->len < renamed_file_count ||
                        renamed_files_arr->len < renamed_file_count ||
                        !ptr_array_is_subset (renamed_files_arr, changed_files_arr));

    /* The renamed files should now be present in the view model. */
    for (guint i = 0; i < renamed_files_arr->len; i++)
    {
        NautilusFile *file = renamed_files_arr->pdata[i];
        NautilusViewItem *item = nautilus_view_model_get_item_for_file (model, file);

        g_assert_false (nautilus_file_is_hidden_file (file));
        g_assert_nonnull (item);
    }

    test_clear_tmp_dir ();
}

static void
test_hidden_files_change (void)
{
    g_settings_set_boolean (gtk_filechooser_preferences,
                            NAUTILUS_PREFERENCES_SHOW_HIDDEN_FILES,
                            FALSE);

    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (NautilusFilesView) files_view = create_view_with_slot (NAUTILUS_MODE_BROWSE,
                                                                      NAUTILUS_VIEW_GRID_ID,
                                                                      &slot);
    NautilusViewModel *model = nautilus_files_view_get_private_model (files_view);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());

    create_hidden_files ();

    /* Test visibility when hidden files are not shown. */
    nautilus_files_view_set_location (NAUTILUS_FILES_VIEW (files_view), tmp_location);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    for (gchar **filename = hidden_files_hierarchy; *filename != NULL; filename++)
    {
        g_autoptr (GFile) location = g_file_new_build_filename (test_get_tmp_dir (),
                                                                *filename,
                                                                NULL);
        g_autoptr (NautilusFile) file = nautilus_file_get (location);
        NautilusViewItem *item = nautilus_view_model_get_item_for_file (model, file);

        if (strstr (*filename, "hidden"))
        {
            g_assert_true (nautilus_file_is_hidden_file (file));
            g_assert_null (item);
        }
        else
        {
            g_assert_false (nautilus_file_is_hidden_file (file));
            g_assert_nonnull (item);
        }
    }

    /* Test visibility when hidden files are shown. */
    gtk_widget_activate_action (GTK_WIDGET (files_view), "view.show-hidden-files", NULL);

    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    for (gchar **filename = hidden_files_hierarchy; *filename != NULL; filename++)
    {
        g_autoptr (GFile) location = g_file_new_build_filename (test_get_tmp_dir (),
                                                                *filename,
                                                                NULL);
        g_autoptr (NautilusFile) file = nautilus_file_get (location);
        NautilusViewItem *item = nautilus_view_model_get_item_for_file (model, file);

        g_assert_nonnull (item);

        if (strstr (*filename, "hidden"))
        {
            g_assert_true (nautilus_file_is_hidden_file (file));
        }
        else
        {
            g_assert_false (nautilus_file_is_hidden_file (file));
        }
    }

    test_clear_tmp_dir ();
}

static void
replace_cb (GObject      *object,
            GAsyncResult *result,
            gpointer      user_data)
{
    GFile *file = G_FILE (object);
    g_autoptr (GError) error = NULL;
    GPtrArray *replaced_files = user_data;

    g_file_replace_contents_finish (file, result, NULL, &error);
    g_assert_no_error (error);

    g_ptr_array_add (replaced_files, g_object_ref (file));
}

static void
test_replace_files (void)
{
    /* This is not reproducible using files created in tmpfs. */
    g_test_bug ("https://gitlab.gnome.org/GNOME/nautilus/-/issues/3959");

    g_settings_set_boolean (gtk_filechooser_preferences,
                            NAUTILUS_PREFERENCES_SHOW_HIDDEN_FILES,
                            FALSE);

    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (NautilusFilesView) files_view = create_view_with_slot (NAUTILUS_MODE_BROWSE,
                                                                      NAUTILUS_VIEW_GRID_ID,
                                                                      &slot);
    NautilusViewModel *model = nautilus_files_view_get_private_model (files_view);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());
    const gsize file_count = 10, replaced_file_count = 5;
    g_autoptr (GPtrArray) file_arr =
        g_ptr_array_new_full (file_count, (GDestroyNotify) nautilus_file_unref);
    g_autoptr (GPtrArray) replacment_files_arr =
        g_ptr_array_new_full (replaced_file_count, (GDestroyNotify) g_object_unref);
    g_autoptr (GPtrArray) changed_files_arr =
        g_ptr_array_new_full (replaced_file_count, (GDestroyNotify) nautilus_file_unref);
    gboolean end_of_changes = FALSE;

    /* Create the files before loading the view and keep them in an array. */
    for (gsize i = 0; i < file_count; i++)
    {
        g_autofree gchar *file_name = g_strdup_printf ("test_file_%zu", i);
        g_autoptr (GFile) file = g_file_get_child (tmp_location, file_name);
        g_autofree gchar *text = g_uuid_string_random ();
        g_autoptr (GError) error = NULL;
        g_autoptr (GFileOutputStream) out = g_file_create (file, G_FILE_CREATE_NONE, NULL, &error);

        g_assert_nonnull (out);
        g_assert_no_error (error);
        g_output_stream_write_all (G_OUTPUT_STREAM (out),
                                   text,
                                   strlen (text),
                                   NULL,
                                   NULL,
                                   &error);
        g_assert_no_error (error);

        g_ptr_array_add (file_arr, nautilus_file_get (file));
    }

    nautilus_files_view_set_location (files_view, tmp_location);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    g_assert_cmpint (g_list_model_get_n_items (G_LIST_MODEL (model)), ==, file_count);

    /* Replace only some of the files and verify that changes are emitted. */
    g_signal_connect (files_view, "file-changed",
                      G_CALLBACK (collect_changed_files), changed_files_arr);
    g_signal_connect (files_view, "end-file-changes",
                      G_CALLBACK (file_changes_done), &end_of_changes);

    for (gsize i = 0; i < replaced_file_count; i++)
    {
        NautilusFile *file = file_arr->pdata[i];
        g_autoptr (GFile) location = nautilus_file_get_location (file);
        g_autofree gchar *text = g_uuid_string_random ();
        gsize text_len = strlen (text);
        g_autoptr (GBytes) bytes = g_bytes_new_take (g_steal_pointer (&text), text_len);
        g_autoptr (GError) error = NULL;
        g_file_replace_contents_bytes_async (location,
                                             bytes,
                                             NULL,
                                             FALSE,
                                             G_FILE_CREATE_REPLACE_DESTINATION,
                                             NULL,
                                             replace_cb,
                                             replacment_files_arr);

        g_assert_no_error (error);
    }

    ITER_CONTEXT_WHILE (!end_of_changes ||
                        replacment_files_arr->len < replaced_file_count ||
                        changed_files_arr->len < replaced_file_count);

    g_assert_cmpint (g_list_model_get_n_items (G_LIST_MODEL (model)), ==, file_count);

    for (gsize i = 0; i < file_arr->len; i++)
    {
        NautilusFile *file = file_arr->pdata[i];
        NautilusViewItem *item = nautilus_view_model_get_item_for_file (model, file);
        g_autoptr (GFile) location = nautilus_file_get_location (file);

        /* Ignore replaced files as they are not guaranteed to stay the same */
        if (!g_ptr_array_find_with_equal_func (replacment_files_arr, location,
                                               (GEqualFunc) g_file_equal, NULL))
        {
            g_assert_nonnull (item);
        }
    }
    for (gsize i = 0; i < replacment_files_arr->len; i++)
    {
        GFile *location = replacment_files_arr->pdata[i];
        g_autoptr (NautilusFile) file = nautilus_file_get (location);
        NautilusViewItem *item = nautilus_view_model_get_item_for_file (model, file);

        /* GIO might use a temperarly hidden file for writing that starts with
         * a dot like ".goutputstream-XXXXXX". Ensure the file is visible after
         * the rename to the intended file. */
        g_assert_nonnull (item);
    }
    for (gsize i = 0; i < changed_files_arr->len; i++)
    {
        NautilusFile *file = changed_files_arr->pdata[i];
        NautilusViewItem *item = nautilus_view_model_get_item_for_file (model, file);

        g_assert_nonnull (item);
    }

    test_clear_tmp_dir ();
}

static void
test_rename_files (void)
{
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (NautilusFilesView) files_view = create_view_with_slot (NAUTILUS_MODE_BROWSE,
                                                                      NAUTILUS_VIEW_GRID_ID,
                                                                      &slot);
    NautilusViewModel *model = nautilus_files_view_get_private_model (files_view);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());
    const guint file_count = 10, renamed_file_count = 5;
    g_autoptr (GPtrArray) file_arr = g_ptr_array_new_full (file_count,
                                                           (GDestroyNotify) nautilus_file_unref);
    g_autoptr (GPtrArray) renamed_files_arr = g_ptr_array_new_full (renamed_file_count,
                                                                    (GDestroyNotify) nautilus_file_unref);
    g_autoptr (GPtrArray) changed_files_arr =
        g_ptr_array_new_full (renamed_file_count, (GDestroyNotify) nautilus_file_unref);

    /* Create the files before loading the view and keep them in an array. */
    for (guint i = 0; i < file_count; i++)
    {
        g_autofree gchar *file_name = g_strdup_printf ("test_file_%i", i);
        g_autoptr (GFile) file = g_file_get_child (tmp_location, file_name);
        g_autoptr (GFileOutputStream) out = g_file_create (file, G_FILE_CREATE_NONE, NULL, NULL);

        g_assert_nonnull (out);
        g_ptr_array_add (file_arr, nautilus_file_get (file));
    }

    nautilus_files_view_set_location (files_view, tmp_location);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    g_assert_cmpint (g_list_model_get_n_items (G_LIST_MODEL (model)), ==, file_count);

    /* Rename only some of the files and verify that changes are emitted. */
    g_signal_connect (files_view, "file-changed",
                      G_CALLBACK (collect_changed_files), changed_files_arr);

    for (guint i = 0; i < renamed_file_count; i++)
    {
        NautilusFile *file = file_arr->pdata[i];
        g_autoptr (GFile) location = nautilus_file_get_location (file);
        g_autofree gchar *file_name = g_strdup_printf ("test_file_%i.txt", i);
        nautilus_file_rename (file, file_name, collect_renamed_files, renamed_files_arr);
    }

    ITER_CONTEXT_WHILE (changed_files_arr->len < renamed_file_count ||
                        renamed_files_arr->len != renamed_file_count ||
                        !ptr_array_is_subset (renamed_files_arr, changed_files_arr));

    g_assert_cmpint (g_list_model_get_n_items (G_LIST_MODEL (model)), ==, file_count);

    /* Both renamed and non-renamed nautilus file pointers from before renaming
     * should still point to the same files in the view. Renaming should not
     * make the old pointers invalid since we're using nautilus_file_rename(). */
    for (guint i = 0; i < file_arr->len; i++)
    {
        NautilusFile *file = file_arr->pdata[i];
        NautilusViewItem *item = nautilus_view_model_get_item_for_file (model, file);

        g_assert_nonnull (item);
    }
    for (guint i = 0; i < renamed_files_arr->len; i++)
    {
        NautilusFile *file = renamed_files_arr->pdata[i];
        NautilusViewItem *item = nautilus_view_model_get_item_for_file (model, file);

        g_assert_nonnull (item);
    }

    test_clear_tmp_dir ();
}

static void
collect_removed_files_cb (NautilusFilesView *view,
                          GList             *removed_files,
                          NautilusDirectory *directory,
                          GPtrArray         *data_files)
{
    for (GList *link = removed_files; link != NULL; link = link->next)
    {
        g_ptr_array_add (data_files, nautilus_file_ref (NAUTILUS_FILE (link->data)));
    }
}

static void
test_remove_files (void)
{
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (NautilusFilesView) files_view = create_view_with_slot (NAUTILUS_MODE_BROWSE,
                                                                      NAUTILUS_VIEW_GRID_ID,
                                                                      &slot);
    NautilusViewModel *model = nautilus_files_view_get_private_model (files_view);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());
    g_autofree gchar *uri = g_file_get_uri (tmp_location);
    const guint file_count = 10, deleted_file_count = 5;
    g_autoptr (GPtrArray) file_arr = g_ptr_array_new_full (file_count,
                                                           (GDestroyNotify) nautilus_file_unref);
    g_autoptr (GPtrArray) deleted_files_arr = g_ptr_array_new ();
    g_autoptr (GPtrArray) callback_arr = g_ptr_array_new_full (file_count,
                                                               (GDestroyNotify) nautilus_file_unref);

    /* Create the files before loading the view and keep them in an array. */
    for (guint i = 0; i < file_count; i++)
    {
        g_autofree gchar *file_name = g_strdup_printf ("test_file_%i", i);
        g_autoptr (GFile) file = g_file_get_child (tmp_location, file_name);
        g_autoptr (GFileOutputStream) out = g_file_create (file, G_FILE_CREATE_NONE, NULL, NULL);

        g_assert_nonnull (out);
        g_ptr_array_add (file_arr, nautilus_file_get (file));
    }

    nautilus_files_view_set_location (files_view, tmp_location);

    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    g_assert_true (g_file_equal (tmp_location,
                                 nautilus_files_view_get_location (files_view)));
    g_assert_cmpint (g_list_model_get_n_items (G_LIST_MODEL (model)), ==, file_count);


    /* Delete only some of the files and verify that they are emitted */
    g_signal_connect (files_view, "remove-files",
                      G_CALLBACK (collect_removed_files_cb), callback_arr);

    for (guint i = 0; i < deleted_file_count; i++)
    {
        g_autoptr (GFile) location = nautilus_file_get_location (file_arr->pdata[i]);
        g_autoptr (GError) error = NULL;
        g_file_delete (location, NULL, &error);

        g_assert_null (error);
        g_ptr_array_add (deleted_files_arr, file_arr->pdata[i]);
    }

    ITER_CONTEXT_WHILE (!ptr_arrays_equal_unordered (deleted_files_arr, callback_arr));

    g_assert_cmpint (g_list_model_get_n_items (G_LIST_MODEL (model)),
                     ==,
                     file_count - deleted_file_count);

    for (guint i = 0; i < file_arr->len; i++)
    {
        NautilusFile *file = file_arr->pdata[i];
        NautilusViewItem *item = nautilus_view_model_get_item_for_file (model, file);

        if (g_ptr_array_find (deleted_files_arr, file, NULL))
        {
            g_assert_null (item);
        }
        else
        {
            g_assert_nonnull (item);
        }
    }

    test_clear_tmp_dir ();
}

static void
collect_added_files_cb (NautilusFilesView *view,
                        GList             *added_files,
                        GPtrArray         *data_files)
{
    for (GList *link = added_files; link != NULL; link = link->next)
    {
        g_ptr_array_add (data_files, nautilus_file_ref (NAUTILUS_FILE (link->data)));
    }
}

static void
test_add_files (void)
{
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (NautilusFilesView) files_view = create_view_with_slot (NAUTILUS_MODE_BROWSE,
                                                                      NAUTILUS_VIEW_GRID_ID,
                                                                      &slot);
    NautilusViewModel *model = nautilus_files_view_get_private_model (files_view);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());
    g_autofree gchar *uri = g_file_get_uri (tmp_location);
    const guint file_count = 10;
    g_autoptr (GPtrArray) file_arr = g_ptr_array_new_full (file_count,
                                                           (GDestroyNotify) nautilus_file_unref);
    g_autoptr (GPtrArray) callback_arr = g_ptr_array_new_full (file_count,
                                                               (GDestroyNotify) nautilus_file_unref);

    nautilus_files_view_set_location (files_view, tmp_location);

    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    g_assert_true (g_file_equal (tmp_location,
                                 nautilus_files_view_get_location (files_view)));
    g_assert_cmpint (g_list_model_get_n_items (G_LIST_MODEL (model)), ==, 0);

    /* Keep a list of NautilusFiles */
    for (guint i = 0; i < file_count; i++)
    {
        g_autofree gchar *file_name = g_strdup_printf ("test_file_%i", i);
        g_autoptr (GFile) location = g_file_get_child (tmp_location, file_name);

        g_ptr_array_add (file_arr, nautilus_file_get (location));
    }

    /* Create files and verify that the view added the correct files */
    g_signal_connect (files_view, "add-files", G_CALLBACK (collect_added_files_cb), callback_arr);

    for (guint i = 0; i < file_arr->len; i++)
    {
        g_autoptr (GFile) location = nautilus_file_get_location (file_arr->pdata[i]);
        g_autoptr (GFileOutputStream) out = g_file_create (location,
                                                           G_FILE_CREATE_NONE, NULL, NULL);

        g_assert_nonnull (out);
    }

    ITER_CONTEXT_WHILE (!ptr_arrays_equal_unordered (file_arr, callback_arr));

    g_assert_cmpint (g_list_model_get_n_items (G_LIST_MODEL (model)), ==, file_count);

    for (guint i = 0; i < file_arr->len; i++)
    {
        NautilusFile *file = file_arr->pdata[i];

        g_assert_nonnull (nautilus_view_model_get_item_for_file (model, file));
    }

    test_clear_tmp_dir ();
}

static void
test_load_dir (void)
{
    g_autoptr (NautilusWindowSlot) slot = NULL;
    g_autoptr (NautilusFilesView) files_view = create_view_with_slot (NAUTILUS_MODE_BROWSE,
                                                                      NAUTILUS_VIEW_GRID_ID,
                                                                      &slot);
    NautilusViewModel *model = nautilus_files_view_get_private_model (files_view);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());
    g_autofree gchar *uri = g_file_get_uri (tmp_location);
    gboolean loading_started = FALSE, loading_ended = FALSE;
    const guint file_count = 10;

    create_multiple_files ("view_test", file_count);

    /* Verify loading signals and location */
    nautilus_files_view_set_location (files_view, tmp_location);
    g_signal_connect_swapped (files_view, "begin-loading", G_CALLBACK (set_true), &loading_started);
    g_signal_connect_swapped (files_view, "end-loading", G_CALLBACK (set_true), &loading_ended);

    g_assert_true (nautilus_files_view_get_loading (files_view));

    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    GFile *view_location = nautilus_files_view_get_location (files_view);
    g_autofree gchar *view_uri = g_file_get_uri (view_location);

    g_assert_true (g_file_equal (tmp_location, view_location));
    g_assert_cmpstr (view_uri, ==, uri);
    g_assert_true (loading_started);
    g_assert_true (loading_ended);

    /* Verify that files exist exist in the model */
    g_autoptr (GFileEnumerator) enumerator = NULL;
    g_autoptr (GError) error = NULL;
    GFile *child;
    guint counter = 0;

    enumerator = g_file_enumerate_children (tmp_location,
                                            G_FILE_ATTRIBUTE_STANDARD_NAME,
                                            G_TYPE_FILE_QUERY_INFO_FLAGS,
                                            NULL,
                                            &error);
    g_assert_no_error (error);

    /* Account for the extra folder */
    g_assert_cmpint (g_list_model_get_n_items (G_LIST_MODEL (model)), ==, file_count + 1);
    while (g_file_enumerator_iterate (enumerator, NULL, &child, NULL, NULL) && child != NULL)
    {
        g_autoptr (NautilusFile) file = nautilus_file_get (child);
        g_assert_nonnull (nautilus_view_model_get_item_for_file (model, file));
        counter++;
    }
    g_assert_cmpint (counter, ==, file_count + 1);

    test_clear_tmp_dir ();
}

/* A narrow view of 10 files, which are sorted by name: file 0 is at position 0.
 * The directory which create_multiple_files() adds is not among them. */
static NautilusFilesView *
create_narrow_view (uint                 view_id,
                    NautilusWindowSlot **slot_out,
                    NautilusFile        *files[10])
{
    NautilusFilesView *files_view = create_view_with_slot (NAUTILUS_MODE_BROWSE, view_id, slot_out);
    g_autoptr (GFile) tmp_location = g_file_new_for_path (test_get_tmp_dir ());

    for (guint i = 0; i < 10; i++)
    {
        g_autofree gchar *name = g_strdup_printf ("touch_test_%u", i);
        g_autoptr (GFile) location = g_file_get_child (tmp_location, name);
        g_autoptr (GFileOutputStream) out = g_file_create (location, G_FILE_CREATE_NONE, NULL, NULL);

        g_assert_nonnull (out);
        files[i] = nautilus_file_get (location);
    }

    nautilus_window_slot_set_narrow (*slot_out, TRUE);
    nautilus_files_view_set_location (files_view, tmp_location);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));

    GListModel *model = G_LIST_MODEL (nautilus_files_view_get_private_model (files_view));

    g_assert_cmpuint (g_list_model_get_n_items (model), >=, 10);
    gtk_selection_model_unselect_all (GTK_SELECTION_MODEL (model));

    return files_view;
}

static void
clear_files (NautilusFile *files[10])
{
    for (guint i = 0; i < 10; i++)
    {
        nautilus_file_unref (files[i]);
    }
    test_clear_tmp_dir ();
}

/* Views reuse their cells, so a cell can show another file when the button or
 * the finger is lifted. */
static void
test_release_on_other_file (void)
{
    g_autoptr (NautilusWindowSlot) slot = NULL;
    NautilusFile *files[10];
    g_autoptr (NautilusFilesView) files_view = create_narrow_view (NAUTILUS_VIEW_GRID_ID, &slot, files);
    NautilusListBase *list_base = nautilus_files_view_get_private_list_base (files_view);

    nautilus_list_base_press_file (list_base, files[1]);
    g_assert_true (nautilus_list_base_release_file (list_base, files[1]));
    nautilus_list_base_press_file (list_base, files[1]);
    g_assert_false (nautilus_list_base_release_file (list_base, files[2]));
    g_assert_false (nautilus_list_base_release_file (list_base, files[1]));

    clear_files (files);
}

/* One character for each position, 'x' if it's selected */
static void
assert_selection (NautilusFilesView *files_view,
                  const char        *expected)
{
    GtkSelectionModel *model = GTK_SELECTION_MODEL (nautilus_files_view_get_private_model (files_view));
    g_autoptr (GString) selection = g_string_new (NULL);

    for (guint i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (model)); i++)
    {
        g_string_append_c (selection, gtk_selection_model_is_selected (model, i) ? 'x' : '.');
    }

    g_assert_cmpstr (selection->str, ==, expected);
}

static void
test_drag_select (void)
{
    g_autoptr (NautilusWindowSlot) slot = NULL;
    NautilusFile *files[10];
    g_autoptr (NautilusFilesView) files_view = create_narrow_view (NAUTILUS_VIEW_GRID_ID, &slot, files);
    NautilusListBase *list_base = nautilus_files_view_get_private_list_base (files_view);

    g_assert_true (nautilus_list_base_drag_select_begin (list_base, files[3]));
    g_assert_true (nautilus_window_slot_get_selection_mode (slot));
    assert_selection (files_view, "...x......");

    /* There and back again, over the start to the other side */
    nautilus_list_base_drag_select_update (list_base, 6);
    assert_selection (files_view, "...xxxx...");
    nautilus_list_base_drag_select_update (list_base, 4);
    assert_selection (files_view, "...xx.....");
    nautilus_list_base_drag_select_update (list_base, 1);
    assert_selection (files_view, ".xxx......");
    nautilus_list_base_drag_select_end (list_base);

    /* Nothing is dragged anymore */
    nautilus_list_base_drag_select_update (list_base, 9);
    assert_selection (files_view, ".xxx......");

    /* A second range adds to the first */
    g_assert_true (nautilus_list_base_drag_select_begin (list_base, files[7]));
    nautilus_list_base_drag_select_update (list_base, 8);
    nautilus_list_base_drag_select_end (list_base);
    assert_selection (files_view, ".xxx...xx.");

    /* Starting on a selected file deselects, and gives back what it leaves */
    g_assert_true (nautilus_list_base_drag_select_begin (list_base, files[2]));
    nautilus_list_base_drag_select_update (list_base, 8);
    assert_selection (files_view, ".x........");
    nautilus_list_base_drag_select_update (list_base, 7);
    assert_selection (files_view, ".x......x.");
    nautilus_list_base_drag_select_end (list_base);
    g_assert_true (nautilus_window_slot_get_selection_mode (slot));

    /* With the last selected file selection mode ends */
    g_assert_true (nautilus_list_base_drag_select_begin (list_base, files[1]));
    nautilus_list_base_drag_select_update (list_base, 8);
    assert_selection (files_view, "..........");
    g_assert_true (nautilus_window_slot_get_selection_mode (slot));
    nautilus_list_base_drag_select_end (list_base);
    g_assert_false (nautilus_window_slot_get_selection_mode (slot));

    clear_files (files);
}

static void
delete_file_and_wait (NautilusFilesView *files_view,
                      NautilusFile      *file)
{
    GListModel *model = G_LIST_MODEL (nautilus_files_view_get_private_model (files_view));
    guint n_items = g_list_model_get_n_items (model);
    g_autoptr (GFile) location = nautilus_file_get_location (file);

    g_assert_true (g_file_delete (location, NULL, NULL));
    ITER_CONTEXT_WHILE (g_list_model_get_n_items (model) == n_items);
}

/* A gesture must only ever act on the file which was touched, also when files
 * come and go while the finger is down. */
static void
test_touch_changing_files (void)
{
    g_autoptr (NautilusWindowSlot) slot = NULL;
    NautilusFile *files[10];
    g_autoptr (NautilusFilesView) files_view = create_narrow_view (NAUTILUS_VIEW_GRID_ID, &slot, files);
    NautilusListBase *list_base = nautilus_files_view_get_private_list_base (files_view);

    /* The touched file is gone when the press becomes a long one */
    delete_file_and_wait (files_view, files[3]);
    g_assert_false (nautilus_list_base_drag_select_begin (list_base, files[3]));
    g_assert_false (nautilus_window_slot_get_selection_mode (slot));
    assert_selection (files_view, ".........");

    /* The touched file moved up */
    g_assert_true (nautilus_list_base_drag_select_begin (list_base, files[5]));
    assert_selection (files_view, "....x....");
    nautilus_list_base_drag_select_update (list_base, 5);
    assert_selection (files_view, "....xx...");

    /* Files change under the finger: the range stays with files 5 and 6 */
    delete_file_and_wait (files_view, files[0]);
    assert_selection (files_view, "...xx...");
    nautilus_list_base_drag_select_update (list_base, 7);
    assert_selection (files_view, "...xx...");
    g_assert_true (nautilus_window_slot_get_selection_mode (slot));

    /* Selection mode goes with the last selected file */
    delete_file_and_wait (files_view, files[5]);
    g_assert_true (nautilus_window_slot_get_selection_mode (slot));
    delete_file_and_wait (files_view, files[6]);
    g_assert_false (nautilus_window_slot_get_selection_mode (slot));

    clear_files (files);
}

static void
test_selection_mode_ends (void)
{
    g_autoptr (NautilusWindowSlot) slot = NULL;
    NautilusFile *files[10];
    g_autoptr (NautilusFilesView) files_view = create_narrow_view (NAUTILUS_VIEW_GRID_ID, &slot, files);
    NautilusListBase *list_base = nautilus_files_view_get_private_list_base (files_view);
    g_autoptr (GFile) home = g_file_new_for_path (g_get_home_dir ());

    /* Cancelling leaves nothing selected */
    g_assert_true (nautilus_list_base_drag_select_begin (list_base, files[3]));
    nautilus_list_base_drag_select_end (list_base);
    nautilus_window_slot_cancel_selection_mode (slot);
    g_assert_false (nautilus_window_slot_get_selection_mode (slot));
    assert_selection (files_view, "..........");

    /* A wide window has no selection mode, but the files stay selected */
    g_assert_true (nautilus_list_base_drag_select_begin (list_base, files[3]));
    nautilus_list_base_drag_select_end (list_base);
    nautilus_window_slot_set_narrow (slot, FALSE);
    g_assert_false (nautilus_window_slot_get_selection_mode (slot));
    g_assert_false (nautilus_list_base_get_selection_mode (list_base));
    assert_selection (files_view, "...x......");

    nautilus_window_slot_set_narrow (slot, TRUE);

    /* Another folder starts without it */
    g_assert_true (nautilus_list_base_drag_select_begin (list_base, files[4]));
    nautilus_list_base_drag_select_end (list_base);
    g_assert_true (nautilus_window_slot_get_selection_mode (slot));
    nautilus_files_view_set_location (files_view, home);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));
    g_assert_false (nautilus_window_slot_get_selection_mode (slot));

    /* Also from an empty folder, where no selected file goes away */
    g_autoptr (GFile) empty = g_file_new_build_filename (test_get_tmp_dir (), "empty", NULL);

    g_assert_true (g_file_make_directory (empty, NULL, NULL));
    nautilus_files_view_set_location (files_view, empty);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));
    g_object_set (slot, "selection-mode", TRUE, NULL);
    nautilus_files_view_set_location (files_view, home);
    ITER_CONTEXT_WHILE (nautilus_files_view_get_loading (files_view));
    g_assert_false (nautilus_window_slot_get_selection_mode (slot));

    clear_files (files);
}

/* What an app asks for decides what touch does in its file chooser. */
static void
test_touch_in_chooser (void)
{
    g_autoptr (NautilusWindowSlot) slot = NULL;
    NautilusFile *files[10];
    g_autoptr (GFile) folder = g_file_new_build_filename (test_get_tmp_dir (), "a_folder", NULL);
    g_autoptr (NautilusFile) folder_file = nautilus_file_get (folder);

    g_assert_true (g_file_make_directory (folder, NULL, NULL));

    /* The folder is at position 0, the files are behind it. */
    g_autoptr (NautilusFilesView) files_view = create_narrow_view (NAUTILUS_VIEW_GRID_ID, &slot, files);
    NautilusListBase *list_base = nautilus_files_view_get_private_list_base (files_view);
    const struct
    {
        NautilusMode mode;
        NautilusTapAction file;
        NautilusTapAction folder;
    } taps[] =
    {
        { NAUTILUS_MODE_BROWSE, NAUTILUS_TAP_OPEN, NAUTILUS_TAP_OPEN },
        { NAUTILUS_MODE_OPEN_FILE, NAUTILUS_TAP_OPEN, NAUTILUS_TAP_OPEN },
        { NAUTILUS_MODE_OPEN_FILES, NAUTILUS_TAP_TOGGLE, NAUTILUS_TAP_OPEN },
        { NAUTILUS_MODE_OPEN_FOLDER, NAUTILUS_TAP_NONE, NAUTILUS_TAP_OPEN },
        { NAUTILUS_MODE_OPEN_FOLDERS, NAUTILUS_TAP_NONE, NAUTILUS_TAP_OPEN },
        { NAUTILUS_MODE_SAVE_FILE, NAUTILUS_TAP_SELECT, NAUTILUS_TAP_OPEN },
    };

    for (guint i = 0; i < G_N_ELEMENTS (taps); i++)
    {
        nautilus_list_base_set_mode (list_base, taps[i].mode);
        g_assert_cmpint (nautilus_list_base_get_tap_action (list_base, files[0]), ==, taps[i].file);
        g_assert_cmpint (nautilus_list_base_get_tap_action (list_base, folder_file), ==, taps[i].folder);
    }

    /* Several files: folders still open, and no range has one */
    nautilus_list_base_set_mode (list_base, NAUTILUS_MODE_OPEN_FILES);
    g_assert_false (nautilus_list_base_drag_select_begin (list_base, folder_file));
    g_assert_true (nautilus_list_base_drag_select_begin (list_base, files[1]));
    nautilus_list_base_drag_select_update (list_base, 0);
    nautilus_list_base_drag_select_end (list_base);
    assert_selection (files_view, ".xx........");
    g_assert_cmpint (nautilus_list_base_get_tap_action (list_base, folder_file), ==, NAUTILUS_TAP_OPEN);
    nautilus_window_slot_cancel_selection_mode (slot);

    /* Several folders: a long press selects, as a tap has to open */
    nautilus_list_base_set_mode (list_base, NAUTILUS_MODE_OPEN_FOLDERS);
    g_assert_false (nautilus_list_base_drag_select_begin (list_base, files[1]));
    g_assert_true (nautilus_list_base_drag_select_begin (list_base, folder_file));
    nautilus_list_base_drag_select_end (list_base);
    assert_selection (files_view, "x..........");
    g_assert_cmpint (nautilus_list_base_get_tap_action (list_base, folder_file), ==, NAUTILUS_TAP_TOGGLE);

    clear_files (files);
}

static GtkWidget *
find_widget (GtkWidget *widget,
             GType      type)
{
    if (G_TYPE_CHECK_INSTANCE_TYPE (widget, type))
    {
        return widget;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_widget (child, type);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

static void
on_accepted (NautilusFileChooser  *chooser,
             GList                *locations,
             GtkFileFilter        *filter,
             GFile               **accepted)
{
    g_assert_cmpuint (g_list_length (locations), ==, 1);
    g_set_object (accepted, G_FILE (locations->data));
}

/* A tap opens a file before anything knows that it is selected. */
static void
test_tap_answers_app (void)
{
    g_autoptr (GFile) location = g_file_new_build_filename (test_get_tmp_dir (), "a_file", NULL);
    g_autoptr (GFileOutputStream) out = g_file_create (location, G_FILE_CREATE_NONE, NULL, NULL);
    g_autoptr (NautilusFile) file = nautilus_file_get (location);
    g_autoptr (GFile) accepted = NULL;
    NautilusFileChooser *chooser = nautilus_file_chooser_new (NAUTILUS_MODE_OPEN_FILE);
    GtkWidget *slot = find_widget (GTK_WIDGET (chooser), NAUTILUS_TYPE_WINDOW_SLOT);

    g_signal_connect (chooser, "accepted", G_CALLBACK (on_accepted), &accepted);
    g_signal_emit_by_name (slot, "activate-files", &(GList){ .data = file });

    g_assert_nonnull (accepted);
    g_assert_true (g_file_equal (accepted, location));

    gtk_window_destroy (GTK_WINDOW (chooser));
    test_clear_tmp_dir ();
}

static NautilusFileChooser *
find_folder_chooser (GtkWindow *parent)
{
    GListModel *toplevels = gtk_window_get_toplevels ();

    for (guint i = 0; i < g_list_model_get_n_items (toplevels); i++)
    {
        g_autoptr (GtkWindow) window = g_list_model_get_item (toplevels, i);

        if (NAUTILUS_IS_FILE_CHOOSER (window) && gtk_window_get_transient_for (window) == parent)
        {
            return NAUTILUS_FILE_CHOOSER (window);
        }
    }

    return NULL;
}

/* In a narrow window the folder for "Move to…" is asked for in our chooser. */
static void
test_move_to_in_narrow_window (void)
{
    g_autoptr (NautilusWindowSlot) slot = NULL;
    NautilusFile *files[10];
    g_autoptr (NautilusFilesView) files_view = create_narrow_view (NAUTILUS_VIEW_GRID_ID, &slot, files);
    GtkSelectionModel *model = GTK_SELECTION_MODEL (nautilus_files_view_get_private_model (files_view));
    g_autoptr (GFile) old_location = nautilus_file_get_location (files[0]);
    g_autoptr (GFile) folder = g_file_new_build_filename (test_get_tmp_dir (), "a_folder", NULL);
    g_autoptr (GFile) new_location = g_file_get_child (folder, "touch_test_0");
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());

    g_assert_true (g_file_make_directory (folder, NULL, NULL));
    gtk_window_set_child (window, GTK_WIDGET (slot));

    /* Leaving the chooser moves nothing */
    gtk_selection_model_select_item (model, 0, TRUE);
    gtk_widget_activate_action (GTK_WIDGET (files_view), "view.move-to", NULL);
    g_assert_nonnull (find_folder_chooser (window));
    gtk_window_close (GTK_WINDOW (find_folder_chooser (window)));
    ITER_CONTEXT_WHILE (find_folder_chooser (window) != NULL);
    g_assert_true (g_file_query_exists (old_location, NULL));

    /* Copying is what the files were selected for, that ends then */
    g_object_set (slot, "selection-mode", TRUE, NULL);
    gtk_widget_activate_action (GTK_WIDGET (files_view), "view.copy-to", NULL);
    g_signal_emit_by_name (find_folder_chooser (window), "accepted", &(GList){ .data = folder }, NULL);
    ITER_CONTEXT_WHILE (find_folder_chooser (window) != NULL);
    ITER_CONTEXT_WHILE (!g_file_query_exists (new_location, NULL));
    g_assert_false (nautilus_window_slot_get_selection_mode (slot));
    g_assert_true (g_file_query_exists (old_location, NULL));
    g_assert_true (g_file_delete (new_location, NULL, NULL));

    /* Moving moves, and only once */
    nautilus_files_view_set_selection (files_view, &(GList){ .data = files[0] },
                                       NAUTILUS_SELECTION_SOURCE_MANUAL);
    gtk_widget_activate_action (GTK_WIDGET (files_view), "view.move-to", NULL);
    NautilusFileChooser *chooser = find_folder_chooser (window);
    g_assert_nonnull (chooser);
    g_signal_emit_by_name (chooser, "accepted", &(GList){ .data = folder }, NULL);
    ITER_CONTEXT_WHILE (find_folder_chooser (window) != NULL);
    ITER_CONTEXT_WHILE (!g_file_query_exists (new_location, NULL));
    g_assert_false (g_file_query_exists (old_location, NULL));

    gtk_window_destroy (window);
    clear_files (files);
}

static GtkWidget *
find_cell (GtkWidget  *widget,
           const char *name)
{
    if (NAUTILUS_IS_VIEW_CELL (widget))
    {
        g_autoptr (NautilusViewItem) item = nautilus_view_cell_get_item (NAUTILUS_VIEW_CELL (widget));

        return item != NULL &&
               g_str_equal (nautilus_file_get_name (nautilus_view_item_get_file (item)), name) ?
               widget : NULL;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_cell (child, name);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

/* When choosing a folder, files are dimmed. They are not when choosing files. */
static void
test_unavailable_files (void)
{
    const NautilusMode modes[] = { NAUTILUS_MODE_OPEN_FOLDER, NAUTILUS_MODE_OPEN_FILE };
    g_autoptr (GFile) location = g_file_new_for_path (test_get_tmp_dir ());
    g_autoptr (GFile) folder = g_file_get_child (location, "a_folder");
    g_autoptr (GFile) file = g_file_get_child (location, "a_file");

    g_assert_true (g_file_make_directory (folder, NULL, NULL));
    g_assert_true (g_file_replace_contents (file, "a", 1, NULL, FALSE, G_FILE_CREATE_NONE, NULL, NULL, NULL));

    for (guint i = 0; i < G_N_ELEMENTS (modes); i++)
    {
        g_autoptr (NautilusWindowSlot) slot = NULL;
        g_autoptr (NautilusFilesView) files_view = create_view_with_slot (modes[i], NAUTILUS_VIEW_GRID_ID, &slot);
        GtkWindow *window = GTK_WINDOW (gtk_window_new ());

        gtk_window_set_default_size (window, 360, 600);
        gtk_window_set_child (window, GTK_WIDGET (slot));
        gtk_window_present (window);
        nautilus_files_view_set_location (files_view, location);
        ITER_CONTEXT_WHILE (find_cell (GTK_WIDGET (files_view), "a_file") == NULL ||
                            find_cell (GTK_WIDGET (files_view), "a_folder") == NULL);

        g_assert_false (gtk_widget_has_css_class (find_cell (GTK_WIDGET (files_view), "a_folder"), "unavailable"));
        g_assert_true (gtk_widget_has_css_class (find_cell (GTK_WIDGET (files_view), "a_file"), "unavailable") ==
                       (modes[i] == NAUTILUS_MODE_OPEN_FOLDER));

        gtk_window_destroy (window);
    }

    test_clear_tmp_dir ();
}

static void
open_location (NautilusWindowSlot *slot,
               GFile              *location)
{
    nautilus_window_slot_open_location_full (slot, location, NULL);
    ITER_CONTEXT_WHILE (nautilus_window_slot_get_location (slot) == NULL ||
                        !g_file_equal (nautilus_window_slot_get_location (slot), location) ||
                        nautilus_window_slot_get_allow_stop (slot));
}

static void
test_back_swipe (void)
{
    g_autoptr (GFile) first = g_file_new_for_path (test_get_tmp_dir ());
    g_autoptr (GFile) second = g_file_get_child (first, "a_folder");
    NautilusWindowSlot *slot = nautilus_window_slot_new (NAUTILUS_MODE_BROWSE);
    AdwOverlaySplitView *split_view = ADW_OVERLAY_SPLIT_VIEW (adw_overlay_split_view_new ());
    GtkWindow *window = GTK_WINDOW (gtk_window_new ());

    g_assert_true (g_file_make_directory (second, NULL, NULL));
    adw_overlay_split_view_set_content (split_view, GTK_WIDGET (slot));

    NautilusBackSwipe *swipe = nautilus_back_swipe_new (split_view);

    nautilus_back_swipe_set_slot (swipe, slot);
    gtk_window_set_default_size (window, 360, 600);
    gtk_window_set_child (window, GTK_WIDGET (split_view));
    gtk_window_present (window);

    /* Only in a narrow window */
    open_location (slot, first);
    adw_overlay_split_view_set_show_sidebar (split_view, FALSE);
    g_assert_false (nautilus_back_swipe_begin (swipe, 5));
    nautilus_window_slot_set_narrow (slot, TRUE);

    /* Without a way back, the sidebar opens */
    g_assert_true (nautilus_back_swipe_begin (swipe, 5));
    g_assert_true (nautilus_back_swipe_update (swipe, 12, 0));
    g_assert_false (adw_overlay_split_view_get_show_sidebar (split_view));
    g_assert_true (nautilus_back_swipe_update (swipe, 40, 0));
    g_assert_true (adw_overlay_split_view_get_show_sidebar (split_view));
    nautilus_back_swipe_end (swipe);
    adw_overlay_split_view_set_show_sidebar (split_view, FALSE);

    /* Unless there is a selection to leave, for which the back button is disabled */
    g_object_set (slot, "selection-mode", TRUE, NULL);
    g_assert_true (nautilus_back_swipe_begin (swipe, 5));
    g_assert_true (nautilus_back_swipe_update (swipe, 120, 0));
    nautilus_back_swipe_end (swipe);
    g_assert_false (nautilus_window_slot_get_selection_mode (slot));
    g_assert_false (adw_overlay_split_view_get_show_sidebar (split_view));

    open_location (slot, second);

    /* Not from the middle */
    g_assert_false (nautilus_back_swipe_begin (swipe, 60));

    /* Scrolling */
    g_assert_true (nautilus_back_swipe_begin (swipe, 5));
    g_assert_false (nautilus_back_swipe_update (swipe, 10, 40));
    nautilus_back_swipe_end (swipe);

    /* Too short, and returned */
    g_assert_true (nautilus_back_swipe_begin (swipe, 5));
    g_assert_true (nautilus_back_swipe_update (swipe, 40, 5));
    nautilus_back_swipe_end (swipe);
    g_assert_true (nautilus_back_swipe_begin (swipe, 5));
    g_assert_true (nautilus_back_swipe_update (swipe, 200, 5));
    g_assert_true (nautilus_back_swipe_update (swipe, 20, 5));
    nautilus_back_swipe_end (swipe);
    for (guint i = 0; i < 20; i++)
    {
        g_main_context_iteration (NULL, FALSE);
    }
    g_assert_true (g_file_equal (nautilus_window_slot_get_location (slot), second));
    g_assert_true (nautilus_window_slot_get_can_go_back (slot));

    /* Far enough */
    g_assert_true (nautilus_back_swipe_begin (swipe, 5));
    g_assert_true (nautilus_back_swipe_update (swipe, 120, 30));
    nautilus_back_swipe_end (swipe);
    ITER_CONTEXT_WHILE (!g_file_equal (nautilus_window_slot_get_location (slot), first));
    g_assert_false (adw_overlay_split_view_get_show_sidebar (split_view));

    /* From the other side for languages written from right to left */
    open_location (slot, second);
    gtk_widget_set_direction (GTK_WIDGET (swipe), GTK_TEXT_DIR_RTL);
    g_assert_false (nautilus_back_swipe_begin (swipe, 5));
    g_assert_true (nautilus_back_swipe_begin (swipe, gtk_widget_get_width (GTK_WIDGET (swipe)) - 5));
    g_assert_false (nautilus_back_swipe_update (swipe, 120, 0));
    g_assert_true (nautilus_back_swipe_update (swipe, -120, 0));
    nautilus_back_swipe_end (swipe);
    ITER_CONTEXT_WHILE (!g_file_equal (nautilus_window_slot_get_location (slot), first));

    gtk_window_destroy (window);
    test_clear_tmp_dir ();
}

static GtkWidget *
find_editable (GtkWidget *widget)
{
    if (ADW_IS_ENTRY_ROW (widget))
    {
        return widget;
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkWidget *found = find_editable (child);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

static void
test_rename_in_narrow_window (void)
{
    g_autoptr (NautilusWindowSlot) slot = NULL;
    NautilusFile *files[10];
    g_autoptr (NautilusFilesView) files_view = create_narrow_view (NAUTILUS_VIEW_GRID_ID, &slot, files);
    GtkSelectionModel *model = GTK_SELECTION_MODEL (nautilus_files_view_get_private_model (files_view));
    g_autoptr (GFile) old_location = nautilus_file_get_location (files[3]);
    g_autoptr (GFile) new_location = g_file_new_build_filename (test_get_tmp_dir (), "new_name.txt", NULL);
    AdwWindow *window = ADW_WINDOW (adw_window_new ());

    gtk_window_set_default_size (GTK_WINDOW (window), 360, 600);
    adw_window_set_content (window, GTK_WIDGET (slot));
    gtk_window_present (GTK_WINDOW (window));

    gtk_selection_model_select_item (model, 3, TRUE);
    gtk_widget_activate_action (GTK_WIDGET (files_view), "view.rename", NULL);

    AdwDialog *dialog = adw_window_get_visible_dialog (window);
    g_assert_true (NAUTILUS_IS_RENAME_DIALOG (dialog));
    g_object_add_weak_pointer (G_OBJECT (dialog), (gpointer *) &dialog);

    GtkWidget *entry = find_editable (GTK_WIDGET (dialog));
    g_assert_cmpstr (gtk_editable_get_text (GTK_EDITABLE (entry)), ==, "touch_test_3");

    gtk_editable_set_text (GTK_EDITABLE (entry), "new_name.txt");
    g_signal_emit_by_name (entry, "entry-activated");
    ITER_CONTEXT_WHILE (!g_file_query_exists (new_location, NULL));
    g_assert_false (g_file_query_exists (old_location, NULL));
    ITER_CONTEXT_WHILE (dialog != NULL);

    gtk_window_destroy (GTK_WINDOW (window));
    clear_files (files);
}

static GtkColumnView *
find_column_view (GtkWidget *widget)
{
    if (GTK_IS_COLUMN_VIEW (widget))
    {
        return GTK_COLUMN_VIEW (widget);
    }

    for (GtkWidget *child = gtk_widget_get_first_child (widget);
         child != NULL;
         child = gtk_widget_get_next_sibling (child))
    {
        GtkColumnView *found = find_column_view (child);

        if (found != NULL)
        {
            return found;
        }
    }

    return NULL;
}

static guint
count_visible_columns (NautilusFilesView *files_view)
{
    GtkWidget *list_base = GTK_WIDGET (nautilus_files_view_get_private_list_base (files_view));
    GListModel *columns = gtk_column_view_get_columns (find_column_view (list_base));
    guint n_visible = 0;

    for (guint i = 0; i < g_list_model_get_n_items (columns); i++)
    {
        g_autoptr (GtkColumnViewColumn) column = g_list_model_get_item (columns, i);

        n_visible += gtk_column_view_column_get_visible (column) ? 1 : 0;
    }

    return n_visible;
}

static void
test_narrow_columns (void)
{
    g_autoptr (NautilusWindowSlot) slot = NULL;
    NautilusFile *files[10];
    g_autoptr (NautilusFilesView) files_view = create_narrow_view (NAUTILUS_VIEW_LIST_ID, &slot, files);

    g_assert_cmpuint (count_visible_columns (files_view), ==, 1);
    nautilus_window_slot_set_narrow (slot, FALSE);
    g_assert_cmpuint (count_visible_columns (files_view), >, 1);
    nautilus_window_slot_set_narrow (slot, TRUE);
    g_assert_cmpuint (count_visible_columns (files_view), ==, 1);

    clear_files (files);
}

/* Closing a tab or a window while the slot still looks for the mount of its
 * location. */
static void
test_close_early (void)
{
    for (guint i = 0; i < 100; i++)
    {
        g_autoptr (NautilusWindowSlot) slot = NULL;
        g_autoptr (NautilusFilesView) files_view = create_view_with_slot (NAUTILUS_MODE_BROWSE,
                                                                          NAUTILUS_VIEW_GRID_ID,
                                                                          &slot);
    }

    ITER_CONTEXT_WHILE (g_main_context_pending (NULL));
}

int
main (int   argc,
      char *argv[])
{
    g_autoptr (NautilusTagManager) tag_manager = NULL;

    gtk_test_init (&argc, &argv, NULL);

    if (nautilus_application_is_sandboxed ())
    {
        g_message ("files-view tests don't work inside a sandbox.");

        return 77;
    }

    nautilus_register_resource ();
    nautilus_ensure_extension_points ();
    nautilus_global_preferences_init ();
    tag_manager = nautilus_tag_manager_new_dummy ();
    test_init_config_dir ();

    g_autoptr (NautilusApplication) app = nautilus_application_new ();

    g_test_add_func ("/view/close_early",
                     test_close_early);
    g_test_add_func ("/view/load_dir",
                     test_load_dir);
    g_test_add_func ("/view/add_files",
                     test_add_files);
    g_test_add_func ("/view/remove_files",
                     test_remove_files);
    g_test_add_func ("/view/change_files/rename",
                     test_rename_files);
    g_test_add_func ("/view/change_files/replace",
                     test_replace_files);
    g_test_add_func ("/view/hidden_files/change",
                     test_hidden_files_change);
    g_test_add_func ("/view/hidden_files/rename_files",
                     test_hidden_files_renamed);
    g_test_add_func ("/view/selection/actions",
                     test_selection_actions);
    g_test_add_func ("/view/selection/in_search",
                     test_selection_source_in_search);
    g_test_add_func ("/view/selection/operation",
                     test_selection_source_operation);
    g_test_add_func ("/view/touch/release_on_other_file",
                     test_release_on_other_file);
    g_test_add_func ("/view/touch/drag_select",
                     test_drag_select);
    g_test_add_func ("/view/touch/changing_files",
                     test_touch_changing_files);
    g_test_add_func ("/view/touch/selection_mode_ends",
                     test_selection_mode_ends);
    g_test_add_func ("/view/touch/chooser",
                     test_touch_in_chooser);
    g_test_add_func ("/view/touch/tap_answers_app",
                     test_tap_answers_app);
    g_test_add_func ("/view/touch/move_to",
                     test_move_to_in_narrow_window);
    g_test_add_func ("/view/touch/unavailable_files",
                     test_unavailable_files);
    g_test_add_func ("/view/touch/back_swipe",
                     test_back_swipe);
    g_test_add_func ("/view/touch/rename",
                     test_rename_in_narrow_window);
    g_test_add_func ("/view/touch/narrow_columns",
                     test_narrow_columns);
    g_test_add_func ("/view/actions/extract",
                     test_extract_action);
    g_test_add_func ("/view/actions/open_item_location/search",
                     test_open_item_location_in_search);
    g_test_add_func ("/view/actions/zoom",
                     test_zoom_actions);

    return g_test_run ();
}
