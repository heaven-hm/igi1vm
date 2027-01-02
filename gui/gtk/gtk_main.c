/*
 * Project IGI - VM: the GTK4 virtual machine entry point.
 *
 *   igi1vm-gui [--qsc FILE | --qvm FILE | FILE] [--theme dark|light]
 *              [--actions NAME[,NAME...]] [--shot FILE.png] [--frames N]
 *              [--output FILE]
 */
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm.h"
#include "gtk_window.h"

typedef struct LaunchOptions {
    GPtrArray *open_paths;
    const char *theme;
    const char *shot_path;
    const char *output_path;
    const char *actions;
    const char *console_command;
    const char *runtime_mode;
    const char *script_type;
    const char *model_name;
    char program_path[1024];
    int frames;
    int dump_output_at;
    int run_after_open;
} LaunchOptions;

typedef struct LaunchState {
    LaunchOptions options;
    IgiGtkWindow *window;
    GtkApplication *application;
} LaunchState;

static void print_usage(void)
{
    printf("Project IGI - VM (GTK4 + GtkSourceView)\n"
           "usage: igi1vm-gui [FILE ...] [--run] [--theme dark|light]\n"
           "                  [--script-type KIND] [--actions NAME,...]\n"
           "                  [--model NAME] [--shot FILE.png] [--frames N]\n"
           "                  [--output FILE] [--version] [--help]\n");
}

static int parse_arguments(int argc, char **argv, LaunchOptions *options)
{
    memset(options, 0, sizeof(*options));
    options->open_paths = g_ptr_array_new();
    for (int index = 1; index < argc; index++) {
        const char *argument = argv[index];
        if (strcmp(argument, "--help") == 0 || strcmp(argument, "-h") == 0) {
            print_usage();
            exit(0);
        }
        if (strcmp(argument, "--version") == 0) {
            printf("igi1vm-gui %s\n", igi1vm_version());
            exit(0);
        }
        if ((strcmp(argument, "--qsc") == 0 || strcmp(argument, "--qas") == 0 ||
             strcmp(argument, "--qvm") == 0 || strcmp(argument, "--file") == 0) &&
            index + 1 < argc) {
            g_ptr_array_add(options->open_paths, argv[++index]);
            continue;
        }
        if (strcmp(argument, "--theme") == 0 && index + 1 < argc) {
            options->theme = argv[++index];
            continue;
        }
        if (strcmp(argument, "--shot") == 0 && index + 1 < argc) {
            options->shot_path = argv[++index];
            continue;
        }
        if (strcmp(argument, "--output") == 0 && index + 1 < argc) {
            options->output_path = argv[++index];
            continue;
        }
        if (strcmp(argument, "--run") == 0) {
            options->run_after_open = 1;
            continue;
        }
        if (strcmp(argument, "--script-type") == 0 && index + 1 < argc) {
            options->script_type = argv[++index];
            continue;
        }
        if (strcmp(argument, "--model") == 0 && index + 1 < argc) {
            options->model_name = argv[++index];
            continue;
        }
        if (strcmp(argument, "--actions") == 0 && index + 1 < argc) {
            options->actions = argv[++index];
            continue;
        }
        if (strcmp(argument, "--runtime-mode") == 0 && index + 1 < argc) {
            options->runtime_mode = argv[++index];
            continue;
        }
        if (strcmp(argument, "--console") == 0 && index + 1 < argc) {
            options->console_command = argv[++index];
            continue;
        }
        if (strcmp(argument, "--dump-output-at") == 0 && index + 1 < argc) {
            options->dump_output_at = atoi(argv[++index]);
            continue;
        }
        if (strcmp(argument, "--frames") == 0 && index + 1 < argc) {
            options->frames = atoi(argv[++index]);
            continue;
        }
        if (argument[0] != '-') {
            g_ptr_array_add(options->open_paths, argv[index]);
            continue;
        }
        fprintf(stderr, "igi1vm-gui: unknown argument '%s'\n", argument);
        return 0;
    }
    return 1;
}

static gboolean dump_output_timer(gpointer user_data)
{
    LaunchState *state = (LaunchState *)user_data;
    if (state->window != NULL)
        igi_gtk_window_dump_output(state->window);
    return G_SOURCE_CONTINUE;
}

static gboolean finish_screenshot(gpointer user_data)
{
    LaunchState *state = (LaunchState *)user_data;
    if (state->options.output_path != NULL)
        igi_gtk_window_write_output(state->window, state->options.output_path);
    if (state->options.shot_path != NULL) {
        if (igi_gtk_window_save_screenshot(state->window, state->options.shot_path))
            printf("captured %s\n", state->options.shot_path);
        else
            fprintf(stderr, "igi1vm-gui: could not capture %s\n", state->options.shot_path);
    }
    g_application_quit(G_APPLICATION(state->application));
    return G_SOURCE_REMOVE;
}

static void on_activate(GtkApplication *application, gpointer user_data)
{
    LaunchState *state = (LaunchState *)user_data;
    state->application = application;
    state->window = igi_gtk_window_new(application);
    igi_gtk_window_set_program_path(state->window, state->options.program_path);
    igi_gtk_window_install_accelerators(application);
    if (state->options.runtime_mode != NULL)
        igi_gtk_window_set_runtime_mode(state->window, state->options.runtime_mode);
    if (state->options.theme != NULL)
        igi_gtk_window_set_theme(state->window, state->options.theme);
    for (guint index = 0; index < state->options.open_paths->len; index++) {
        const char *path = g_ptr_array_index(state->options.open_paths, index);
        igi_gtk_window_open_path(state->window, path);
    }
    if (state->options.model_name != NULL &&
        !igi_gtk_window_select_model(state->window, state->options.model_name)) {
        fprintf(stderr, "igi1vm-gui: model '%s' could not be selected\n",
                state->options.model_name);
    }
    if (state->options.script_type != NULL &&
        !igi_gtk_window_set_script_type(state->window, state->options.script_type)) {
        fprintf(stderr, "igi1vm-gui: unknown script type '%s'\n",
                state->options.script_type);
        g_application_quit(G_APPLICATION(state->application));
        return;
    }
    if (state->options.run_after_open) {
        GtkWindow *window = igi_gtk_window_widget(state->window);
        g_action_group_activate_action(G_ACTION_GROUP(window), "run", NULL);
    }
    if (state->options.actions != NULL) {
        GtkWindow *window = igi_gtk_window_widget(state->window);
        char *names = g_strdup(state->options.actions);
        char **parts = g_strsplit(names, ",", -1);
        for (int index = 0; parts[index] != NULL; index++) {
            g_strstrip(parts[index]);
            if (parts[index][0] != '\0')
                g_action_group_activate_action(G_ACTION_GROUP(window), parts[index], NULL);
        }
        g_strfreev(parts);
        g_free(names);
    }
    if (state->options.console_command != NULL)
        igi_gtk_window_console_command(state->window, state->options.console_command);
    if (state->options.dump_output_at > 0) {
        int delay = state->options.dump_output_at * 50;
        if (delay < 300)
            delay = 300;
        g_timeout_add((guint)delay, dump_output_timer, state);
    }
    if (state->options.shot_path != NULL || state->options.output_path != NULL) {
        int delay = state->options.frames > 0 ? state->options.frames * 50 : 900;
        if (delay < 300)
            delay = 300;
        g_timeout_add((guint)delay, finish_screenshot, state);
    }
}

int main(int argc, char **argv)
{
    static LaunchState state;
    if (!parse_arguments(argc, argv, &state.options))
        return 2;
    igi1vm_init();
    snprintf(state.options.program_path, sizeof(state.options.program_path), "%s", argv[0]);
    GtkApplication *application = gtk_application_new("org.igi.vm",
                                                      G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(application, "activate", G_CALLBACK(on_activate), &state);
    char *gtk_argv[] = { argv[0], NULL };
    int status = g_application_run(G_APPLICATION(application), 1, gtk_argv);
    if (state.window != NULL)
        igi_gtk_window_destroy(state.window);
    g_object_unref(application);
    return status;
}
