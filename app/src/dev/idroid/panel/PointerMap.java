// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

/**
 * Where a pointer event lands in the panel's 0..1 coordinates.
 *
 * <p>The panel's rectangle and the view that receives the pointer are not always the same
 * thing: with macOS on an external display, that display's SurfaceView holds the panel's
 * rectangle in its pixels, while the phone's PanelView still gets the mouse and trackpad
 * events in its own. Normalizing those against the external rectangle left the far right and
 * bottom of the display unreachable from the phone.
 */
final class PointerMap {
    private PointerMap() {}

    /**
     * Writes x and y, each in 0..1, into out; false when no extent is known.
     *
     * <p>screenLeft, screenTop, screenWidth and screenHeight are the panel's rectangle in
     * the view's coordinates. screenElsewhere says the rectangle belongs to another view (an
     * external display), so this view's own extent is what the pointer crosses.
     */
    static boolean normalize(float x, float y, int viewW, int viewH,
                             float screenLeft, float screenTop, float screenWidth, float screenHeight,
                             boolean screenElsewhere, float[] out) {
        float nx, ny;
        if (!screenElsewhere && screenWidth > 0f && screenHeight > 0f) {
            nx = (x - screenLeft) / screenWidth;
            ny = (y - screenTop) / screenHeight;
        } else if (viewW > 0 && viewH > 0) {
            nx = x / viewW;
            ny = y / viewH;
        } else {
            return false;
        }
        out[0] = clamp01(nx);
        out[1] = clamp01(ny);
        return true;
    }

    private static float clamp01(float v) {
        return v < 0f ? 0f : (v > 1f ? 1f : v);
    }
}
