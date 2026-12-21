#include "SecOS.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Draw rectangle outline
void draw_rectangle(
    Display *display,
    Window window,
    GC gc,
    int x,
    int y,
    int width,
    int height
)
{
    XDrawRectangle(
        display,
        window,
        gc,
        x,
        y,
        width,
        height
    );

    XFlush(display);
}


// Draw filled rectangle
void draw_filled_rectangle(
    Display *display,
    Window window,
    GC gc,
    int x,
    int y,
    int width,
    int height
)
{
    XFillRectangle(
        display,
        window,
        gc,
        x,
        y,
        width,
        height
    );

    XFlush(display);
}


// Draw circle outline
void draw_circle(
    Display *display,
    Window window,
    GC gc,
    int x,
    int y,
    int radius
)
{
    XDrawArc(
        display,
        window,
        gc,
        x,
        y,
        radius * 2,
        radius * 2,
        0,
        360 * 64
    );

    XFlush(display);
}


// Draw filled circle
void draw_filled_circle(
    Display *display,
    Window window,
    GC gc,
    int x,
    int y,
    int radius
)
{
    XFillArc(
        display,
        window,
        gc,
        x,
        y,
        radius * 2,
        radius * 2,
        0,
        360 * 64
    );

    XFlush(display);
}


// Draw line
void draw_line(
    Display *display,
    Window window,
    GC gc,
    int x1,
    int y1,
    int x2,
    int y2
)
{
    XDrawLine(
        display,
        window,
        gc,
        x1,
        y1,
        x2,
        y2
    );

    XFlush(display);
}


// Draw text
void draw_text(
    Display *display,
    Window window,
    GC gc,
    int x,
    int y,
    const char *text
)
{
    if (!text)
        return;

    XDrawString(
        display,
        window,
        gc,
        x,
        y,
        text,
        (int)strlen(text)
    );

    XFlush(display);
}


// Set RGB color
void set_color(
    Display *display,
    GC gc,
    int c[]
)
{
    XColor color;

    color.red = (unsigned short)(c[0] * 257);
    color.green = (unsigned short)(c[1] * 257);
    color.blue = (unsigned short)(c[2] * 257);

    color.flags = DoRed | DoGreen | DoBlue;

    Colormap colormap = DefaultColormap(
        display,
        DefaultScreen(display)
    );

    if (XAllocColor(display, colormap, &color)) {
        XSetForeground(display, gc, color.pixel);
    }
}


// Clear window
void clear_window(
    Display *display,
    Window window
)
{
    XClearWindow(display, window);
    XFlush(display);
}


