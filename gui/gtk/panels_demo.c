/*
 * igi1vm GTK4 panels demo: a standalone window showing the four panels the
 * GTK4 GUI is assembled from (explorer, inspector, opcode reference,
 * output) with representative data.  Useful for reviewing the panels in
 * isolation and for the --screenshot capture.
 *
 *   cc gui/gtk/panels_demo.c gui/gtk/panel_*.c $(pkg-config --cflags --libs gtk4) -o build/panels_demo
 *   ./build/panels_demo --root <folder> --screenshot panels.png
 */
#include <stdio.h>
#include <string.h>

#include <gtk/gtk.h>

#include "panel_common.h"
#include "panel_explorer.h"
#include "panel_inspector.h"
#include "panel_model.h"
#include "panel_opcodes.h"
#include "panel_output.h"

typedef struct DemoState {
    GtkApplication *app;
    GtkWidget *window;
    GtkWidget *output_panel;
    char *root_path;
    char *screenshot_path;
    char *filter;
    guint delay_ms;
} DemoState;

static DemoState demo;

static void demo_open_file(const char *path, gpointer user_data)
{
    GtkWidget *output_panel = (GtkWidget *)user_data;
    char message[1024];
    snprintf(message, sizeof(message), "Opening %s", path);
    igi_output_panel_append(output_panel, IGI_OUTPUT_INFO, message);
    if (igi_text_contains_ignore_case(path, ".qvm")) {
        igi_output_panel_append(output_panel, IGI_OUTPUT_SUCCESS,
                                "Image header read: LOOP v8.5, 3,412 code bytes");
    } else if (igi_text_contains_ignore_case(path, ".qsc")) {
        igi_output_panel_append(output_panel, IGI_OUTPUT_INFO,
                                "QSC source loaded in the editor");
    } else {
        igi_output_panel_append(output_panel, IGI_OUTPUT_WARN,
                                "No editor for this file type yet");
    }
}

static void demo_fill_output(GtkWidget *output_panel)
{
    igi_output_panel_append(output_panel, IGI_OUTPUT_INFO,
                            "igi1vm ready \u2014 recovered QVM toolchain");
    igi_output_panel_append(output_panel, IGI_OUTPUT_SUCCESS,
                            "Opened human.qvm (LOOP v8.5, 3,412 code bytes)");
    igi_output_panel_append(output_panel, IGI_OUTPUT_INFO,
                            "Disassembled 812 lines \u2192 human.qas");
    igi_output_panel_append(output_panel, IGI_OUTPUT_WARN,
                            "Symbol table has no entry for 'human_talk'");
    igi_output_panel_append(output_panel, IGI_OUTPUT_ERROR,
                            "Step stopped at pc 0x2a: illegal operand (error 6)");
    igi_output_panel_append(output_panel, IGI_OUTPUT_SUCCESS,
                            "Decompiled human.qvm \u2192 human.qsc (1,204 bytes)");
}

static void demo_fill_inspector(GtkWidget *inspector_panel)
{
    igi1vm_vm_snapshot snapshot;
    memset(&snapshot, 0, sizeof(snapshot));
    snapshot.pc = 42;
    snapshot.sp = 7;
    snapshot.tsp = 5;
    snapshot.error = 0;
    snapshot.error_pc = 0;
    snapshot.stop = 0;
    snapshot.code_size = 3412;
    snapshot.stack_size = 256;
    snapshot.type_stack_size = 256;
    snapshot.stack_depth = 5;

    snapshot.stack_types[0] = IGI_STACK_TYPE_INT;
    snapshot.stack_values[0] = 1234;
    snapshot.stack_types[1] = IGI_STACK_TYPE_REAL;
    float real_value = 1.5f;
    memcpy(&snapshot.stack_values[1], &real_value, sizeof(real_value));
    snapshot.stack_types[2] = IGI_STACK_TYPE_STRING;
    snapshot.stack_values[2] = 17;
    snapshot.stack_types[3] = IGI_STACK_TYPE_INT;
    snapshot.stack_values[3] = -8;
    snapshot.stack_types[4] = IGI_STACK_TYPE_ADDRESS;
    snapshot.stack_values[4] = 0x004A2C10;

    igi_inspector_panel_set_snapshot(inspector_panel, &snapshot, 42,
                                     IGI_OUTCOME_STEPPED);
}

static gboolean demo_take_screenshot(gpointer user_data)
{
    (void)user_data;
    GtkWidget *window = demo.window;
    int width = gtk_widget_get_width(window);
    int height = gtk_widget_get_height(window);
    GdkPaintable *paintable = gtk_widget_paintable_new(window);
    GtkSnapshot *snapshot = gtk_snapshot_new();
    gdk_paintable_snapshot(paintable, snapshot, width, height);
    GskRenderNode *node = gtk_snapshot_free_to_node(snapshot);
    GskRenderer *renderer = gtk_native_get_renderer(GTK_NATIVE(window));
    GdkTexture *texture = gsk_renderer_render_texture(renderer, node, NULL);
    if (texture != NULL) {
        GError *error = NULL;
        if (!gdk_texture_save_to_png(texture, demo.screenshot_path)) {
            fprintf(stderr, "panels_demo: failed to write %s\n",
                    demo.screenshot_path);
        }
        (void)error;
        g_object_unref(texture);
        fprintf(stderr, "panels_demo: screenshot %s (%dx%d)\n",
                demo.screenshot_path, width, height);
    } else {
        fprintf(stderr, "panels_demo: renderer produced no texture\n");
    }
    gsk_render_node_unref(node);
    g_object_unref(paintable);
    g_application_quit(G_APPLICATION(demo.app));
    return G_SOURCE_REMOVE;
}

static void demo_activate(GtkApplication *app, gpointer user_data)
{
    (void)user_data;
    demo.app = app;

    GtkWidget *window = gtk_application_window_new(app);
    demo.window = window;
    gtk_window_set_title(GTK_WINDOW(window), "igi1vm \u2014 GTK4 panels");
    gtk_window_set_default_size(GTK_WINDOW(window), 1440, 860);

    GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(GTK_WINDOW(window), outer);

    GtkWidget *main_paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_vexpand(main_paned, TRUE);
    gtk_box_append(GTK_BOX(outer), main_paned);

    GtkWidget *explorer_panel = igi_explorer_panel_new(
        demo.root_path, demo_open_file, NULL);
    gtk_widget_set_size_request(explorer_panel, 290, -1);
    gtk_paned_set_start_child(GTK_PANED(main_paned), explorer_panel);
    gtk_paned_set_resize_start_child(GTK_PANED(main_paned), FALSE);
    gtk_paned_set_shrink_start_child(GTK_PANED(main_paned), FALSE);

    GtkWidget *right_paned = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
    gtk_paned_set_end_child(GTK_PANED(main_paned), right_paned);

    GtkWidget *top_paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    GtkWidget *inspector_panel = igi_inspector_panel_new();
    gtk_widget_set_size_request(inspector_panel, 380, -1);
    GtkWidget *opcodes_panel = igi_opcodes_panel_new();

    gtk_paned_set_start_child(GTK_PANED(top_paned), inspector_panel);
    gtk_paned_set_shrink_start_child(GTK_PANED(top_paned), FALSE);
    gtk_paned_set_end_child(GTK_PANED(top_paned), opcodes_panel);

    GtkWidget *output_panel = igi_output_panel_new();
    gtk_paned_set_start_child(GTK_PANED(right_paned), top_paned);
    gtk_paned_set_end_child(GTK_PANED(right_paned), output_panel);
    gtk_paned_set_resize_end_child(GTK_PANED(right_paned), TRUE);
    gtk_paned_set_shrink_end_child(GTK_PANED(right_paned), FALSE);
    gtk_paned_set_position(GTK_PANED(right_paned), 560);

    demo.output_panel = output_panel;
    demo_open_file("MISSIONS/location0/COMMON/HUMAN.QVM", output_panel);
    demo_fill_output(output_panel);
    demo_fill_inspector(inspector_panel);
    if (demo.filter != NULL && demo.filter[0] != '\0')
        igi_opcodes_panel_set_filter(opcodes_panel, demo.filter);

    gtk_window_present(GTK_WINDOW(window));
    if (demo.screenshot_path != NULL)
        g_timeout_add(demo.delay_ms > 0 ? demo.delay_ms : 800,
                      demo_take_screenshot, NULL);
}

int main(int argc, char **argv)
{
    demo.delay_ms = 800;
    for (int index = 1; index < argc; index++) {
        if (strcmp(argv[index], "--root") == 0 && index + 1 < argc) {
            demo.root_path = argv[++index];
        } else if (strcmp(argv[index], "--screenshot") == 0 && index + 1 < argc) {
            demo.screenshot_path = argv[++index];
        } else if (strcmp(argv[index], "--filter") == 0 && index + 1 < argc) {
            demo.filter = argv[++index];
        } else if (strcmp(argv[index], "--delay-ms") == 0 && index + 1 < argc) {
            demo.delay_ms = (guint)g_ascii_strtoll(argv[++index], NULL, 10);
        }
    }
    if (demo.root_path == NULL) {
        char *current = g_get_current_dir();
        demo.root_path = current;
    }

    GtkApplication *app = gtk_application_new("dev.igi.igi1vm.panels",
                                              G_APPLICATION_NON_UNIQUE);
    g_signal_connect(app, "activate", G_CALLBACK(demo_activate), NULL);
    char *app_argv[] = { argv[0], NULL };
    int status = g_application_run(G_APPLICATION(app), 1, app_argv);
    g_object_unref(app);
    return status;
}
