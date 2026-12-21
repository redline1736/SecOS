
#include <X11/Xlib.h>
#include "sys/Graphics/SecOS.h"

int main()
{
    Display *display = XOpenDisplay(NULL);

    if (!display)
        return 1;

    int screen = DefaultScreen(display);

    Window window = XCreateSimpleWindow(
        display,
        RootWindow(display, screen),
        0, 0,
        800, 600,
        1,
        BlackPixel(display, screen),
        WhitePixel(display, screen)
    );

    XStoreName(display, window, "MyOS Graphics Engine");

    XSelectInput(
        display,
        window,
        ExposureMask | KeyPressMask
    );

    XMapWindow(display, window);

    GC gc = XCreateGC(display, window, 0, NULL);

    XEvent event;

    int running = 1;

    Color color;

    while (running)
    {
        XNextEvent(display, &event);

        if (event.type == Expose)
        {

            color.custom[0] = 30;
            color.custom[1] = 30;
            color.custom[2] = 40;
            set_color(display, gc, color.custom);

            draw_filled_rectangle(
                display, window, gc,
                0, 0, 800, 600
            );

            set_color(display, gc, color.white);

            draw_text(
                display, window, gc,
                30, 40,
                "Welcome to MyOS!"
            );

            color.custom[0] = 0;
            color.custom[1] = 120;
            color.custom[2] = 255;
            set_color(display, gc, color.custom);

            draw_filled_rectangle(
                display, window, gc,
                50, 100, 200, 100
            );

            color.custom[0] = 255;
            color.custom[1] = 0;
            color.custom[2] = 0;
            set_color(display, gc, 255, 0, 0);

            draw_filled_circle(
                display, window, gc,
                350, 150, 50
            );
        }

        if (event.type == KeyPress)
            running = 0;
    }

    XFreeGC(display, gc);
    XDestroyWindow(display, window);
    XCloseDisplay(display);

    return 0;
}
