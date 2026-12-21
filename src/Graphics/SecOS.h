
#ifndef SECOS_H
#define SECOS_H

#include <X11/Xlib.h>



typedef struct {
    int x;
    int y;
    char *text;
    int clicked;
} button;


typedef struct {
    int red[3] = [255, 0, 0];
    int blue[3] = [0, 255, 0];
    int green[3] = [0, 0, 255];
    int white[3] = [255,255,255];
    int black[3] = [0, 0, 0];
    int custom[3]; 

}Color;

void draw_rectangle(
    Display *display,
    Window window,
    GC gc,
    int x,
    int y,
    int width,
    int height
);

void draw_filled_rectangle(
    Display *display,
    Window window,
    GC gc,
    int x,
    int y,
    int width,
    int height
);

void draw_circle(
    Display *display,
    Window window,
    GC gc,
    int x,
    int y,
    int radius
);

void draw_filled_circle(
    Display *display,
    Window window,
    GC gc,
    int x,
    int y,
    int radius
);

void draw_line(
    Display *display,
    Window window,
    GC gc,
    int x1,
    int y1,
    int x2,
    int y2
);

// Draw text
void draw_text(
    Display *display,
    Window window,
    GC gc,
    int x,
    int y,
    const char *text
);

// Set RGB color
void set_color(
    Display *display,
    GC gc,
    Color c
);

void clear_window(
    Display *display,
    Window window
);

#endif
