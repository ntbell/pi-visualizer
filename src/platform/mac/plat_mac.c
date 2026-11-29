/* Mac dev window: GLFW + legacy OpenGL 2.1 context, which runs the same
 * GLSL ES 1.00 shaders as the Pi (see render/shader.c for the preamble).
 * The window keeps the panel's aspect ratio; drawing happens at the window's
 * real pixel size. */
#define GL_SILENCE_DEPRECATION
#include "platform/platform.h"

#include <GLFW/glfw3.h>
#include <stdio.h>

static GLFWwindow *g_win;

static void on_key(GLFWwindow *w, int key, int sc, int action, int mods)
{
    (void)sc; (void)mods;
    if (action == GLFW_PRESS && (key == GLFW_KEY_ESCAPE || key == GLFW_KEY_Q))
        glfwSetWindowShouldClose(w, GLFW_TRUE);
}

int plat_init(const plat_opts *opts, plat_surface *surf)
{
    if (!glfwInit()) {
        fprintf(stderr, "glfw: init failed\n");
        return -1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 2);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
    glfwWindowHint(GLFW_COCOA_RETINA_FRAMEBUFFER, GLFW_TRUE);

    /* Open at half the panel size in points: on a Retina screen that's 1:1 pixels. */
    g_win = glfwCreateWindow(opts->width / 2, opts->height / 2, "vis (Mac dev)", NULL, NULL);
    if (!g_win) {
        fprintf(stderr, "glfw: window creation failed\n");
        glfwTerminate();
        return -1;
    }
    glfwSetWindowAspectRatio(g_win, opts->width, opts->height);
    glfwSetKeyCallback(g_win, on_key);
    glfwMakeContextCurrent(g_win);
    glfwSwapInterval(1);
    glfwGetFramebufferSize(g_win, &surf->fb_width, &surf->fb_height);
    fprintf(stderr, "video: Mac window %dx%d px (GL %s)\n",
            surf->fb_width, surf->fb_height, (const char *)glGetString(GL_VERSION));
    return 0;
}

int plat_poll(void)
{
    glfwPollEvents();
    return !glfwWindowShouldClose(g_win);
}

void plat_present(plat_surface *surf)
{
    glfwSwapBuffers(g_win);
    glfwGetFramebufferSize(g_win, &surf->fb_width, &surf->fb_height);
}

void plat_set_frame_interval(int vblanks)
{
    glfwSwapInterval(vblanks < 1 ? 1 : vblanks);
}

double plat_now(void)
{
    return glfwGetTime();
}

void plat_shutdown(void)
{
    if (g_win) glfwDestroyWindow(g_win);
    glfwTerminate();
    g_win = NULL;
}
