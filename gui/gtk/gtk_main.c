/*
 * igi1vm GTK4 editor entry point.
 *
 *   igi1vm-gui [--qsc FILE | --qvm FILE | FILE] [--theme dark|light]
 *              [--shot FILE.png] [--frames N]
 */
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "igi1vm.h"
#include "gtk_window.h"

typedef struct LaunchOptions {
    const char *open_path;
    const char *theme;
    const char *shot_path;
    int frames;
} LaunchOptions;

typedef struct LaunchState {
    LaunchOptions options;
    IgiGtkWindow *window;
    GtkApplication *application;
} LaunchState;

static void print_usage(void)
{
    printf("IGI 1 VM editor (GTK4 + GtkSourceView)\n"
           "usage: igi1vm-gui [--qsc FILE | --qvm FILE | FILE] [--theme dark|light]\n"
           "                  [--shot FILE.png] [--frames N] [--version] [--help]\n");
}

static int parse_arguments(int argc, char **argv, LaunchOptions *options)
{
    memset(options, 0, sizeof(*options));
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
            options->open_path = argv[++index];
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
        if (strcmp(argument, "--frames") == 0 && index + 1 < argc) {
            options->frames = atoi(argv[++index]);
            continue;
        }
        if (argument[0] != '-' && options->open_path == NULL) {
            options->open_path = argument;
            continue;
        }
        fprintf(stderr, "igi1vm-gui: unknown argument '%s'\n", argument);
        return 0;
    }
    return 1;
}

static gboolean finish_screenshot(gpointer user_data)
{
    LaunchState *state = (LaunchState *)user_data;
    if (igi_gtk_window_save_screenshot(state->window, state->options.shot_path))
        printf("captured %s\n", state->options.shot_path);
    else
        fprintf(stderr, "igi1vm-gui: could not capture %s\n", state->options.shot_path);
    g_application_quit(G_APPLICATION(state->application));
    return G_SOURCE_REMOVE;
}

static void on_activate(GtkApplication *application, gpointer user_data)
{
    LaunchState *state = (LaunchState *)user_data;
    state->application = application;
    state->window = igi_gtk_window_new(application);
    igi_gtk_window_install_accelerators(application);
    if (state->options.theme != NULL)
        igi_gtk_window_set_theme(state->window, state->options.theme);
    if (state->options.open_path != NULL)
        igi_gtk_window_open_path(state->window, state->options.open_path);
    if (state->options.shot_path != NULL) {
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
    GtkApplication *application = gtk_application_new("org.igi1vm.editor",
                                                      G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(application, "activate", G_CALLBACK(on_activate), &state);
    char *gtk_argv[] = { argv[0], NULL };
    int status = g_application_run(G_APPLICATION(application), 1, gtk_argv);
    if (state.window != NULL)
        igi_gtk_window_destroy(state.window);
    g_object_unref(application);
    return status;
}
