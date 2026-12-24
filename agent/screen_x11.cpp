#include "screen.hpp"
#include "screen_wayland.hpp"
#include <X11/Xlib.h>
#include <X11/Xutil.h>

// xlib's own handler ends the whole program; a failed capture must only lose the frame
static int ignore_error(Display*, XErrorEvent*) { return 0; }

bool grab(std::vector<uint8_t>& rgb, int& w, int& h) {
    if (on_wayland()) return grab_wayland(rgb, w, h);   // xwayland's root window cannot be read
    static Display* d = (XSetErrorHandler(ignore_error), XOpenDisplay(nullptr));   // used from the stream thread only
    if (!d) return false;
    Window root = DefaultRootWindow(d);
    XWindowAttributes a;
    if (!XGetWindowAttributes(d, root, &a)) return false;
    XImage* im = XGetImage(d, root, 0, 0, a.width, a.height, AllPlanes, ZPixmap);
    if (!im) return false;
    if (im->bits_per_pixel != 32) { XDestroyImage(im); return false; }
    w = a.width; h = a.height;
    rgb.resize((size_t)w * h * 3);
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = (const uint8_t*)im->data + (size_t)y * im->bytes_per_line;
        uint8_t* out = &rgb[(size_t)y * w * 3];
        for (int x = 0; x < w; ++x) {            // BGRA -> RGB
            out[3 * x]     = row[4 * x + 2];
            out[3 * x + 1] = row[4 * x + 1];
            out[3 * x + 2] = row[4 * x];
        }
    }
    XDestroyImage(im);                           // every time, no leak
    return true;
}
