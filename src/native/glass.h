// The glass material: a blurred, brightened picture of what is behind the panel.
//
// Windows' own acrylic is often a flat colour (energy settings, some builds) and cannot have these corners, so the
// panel looks for itself. The picture is a quarter of the size, stays in memory, and is blurred before it is shown.
// It is never written to disk or sent anywhere. With "Transparency effects" off in Windows it is not taken at all.
#pragma once
#include "relay.h"
#include <d2d1_1.h>

struct Picture {
    UINT w = 0, h = 0;
    std::vector<uint32_t> px;
    RECT screen = {};
};
// What is behind the panel now, without the panel. Falls back to the wallpaper.
Picture look_now(HWND panel);
// The same on another thread; the answer arrives as WM_RELAY_LOOK with a Picture*.
void look_start(HWND panel);
// Average brightness from 0 to 1 of the part that the panel covers.
float brightness_behind(const Picture&, HWND panel);
// How far two pictures differ behind the panel, from 0 to 1.
float difference_behind(const Picture&, const Picture&, HWND panel);

struct Glass {
    ID2D1BitmapBrush1* base = nullptr; // Deep blur: the window itself.
    ID2D1BitmapBrush1* tile = nullptr; // Lighter and clearer: controls that float on it.
    ID2D1Bitmap1 *shown[2] = {}, *next[2] = {};
    UINT w = 0, h = 0;
    int steps = 0;                       // Left in the fade to the next picture.
    float left = 0, top = 0, zoom = 1;   // Screen pixel of the picture's corner, and screen pixels per picture pixel.
};
// Both draw into the glass, so the dc's target and DPI must be set again afterwards.
bool glass_make(ID2D1DeviceContext*, const Picture&, HWND panel, bool light, Glass&);
void glass_fade(ID2D1DeviceContext*, Glass&);
void glass_free(Glass&);

// A soft shadow in a window of its own, which lets clicks through.
void shadow_place(HWND owner, float scale, float radius, float opacity);
void shadow_hide();
