#ifndef UA_ANDROID_CRT_H
#define UA_ANDROID_CRT_H
#ifdef __ANDROID__
#include <SDL2/SDL.h>

// Optional CRT display filter (Options -> Display filter). While it is on, the
// whole game picture (3D, HUD, menus, wide side panels) is drawn into an
// off-screen buffer at the window's native size; Present() then draws it to the
// screen through one shader pass: a light barrel curve with rounded corners and
// a compressed TV shadow mask, no scanlines (the recipe of fakelottes-geom-mini,
// written independently). The touch controls are drawn after Present(), flat.
namespace AndroidCrt {
// Starts a frame: binds the off-screen buffer when the filter is on (creating
// or resizing it as needed). Returns true when the frame goes through the filter.
bool BeginFrame(int windowW, int windowH);
// True between BeginFrame() and Present() of a filtered frame.
bool Active();
// Draws the buffer to the screen through the CRT shader and binds the screen.
void Present();
// The screen area the "tube" covers (window pixels, top-left origin).
SDL_Rect Tube();
// Maps a window point on the curved picture to the window point of the flat
// picture it shows (for taps and the mouse). Identity while the filter is off.
void ScreenToContent(float &x, float &y);
// The inverse: where a flat-picture point appears on the curved screen.
void ContentToScreen(float &x, float &y);
}
#endif
#endif
