// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

public final class PointerMapTest {
    private static void check(boolean cond, String msg) {
        if (!cond) throw new AssertionError(msg);
    }

    private static void checkNear(float actual, float expected, String msg) {
        if (Math.abs(actual - expected) > 1e-6f) {
            throw new AssertionError(msg + ": expected " + expected + " got " + actual);
        }
    }

    private static void checkMap(float x, float y, int viewW, int viewH,
                                 float left, float top, float width, float height,
                                 boolean elsewhere, float expectedX, float expectedY, String msg) {
        float[] out = new float[2];
        check(PointerMap.normalize(x, y, viewW, viewH, left, top, width, height, elsewhere, out),
                msg + ": mapped");
        checkNear(out[0], expectedX, msg + " X");
        checkNear(out[1], expectedY, msg + " Y");
    }

    public static void main(String[] args) {
        // The phone view (2608x1200) sends the mouse events, while the 4K external display
        // (3840x2160) holds the panel's rectangle: the whole phone view must reach the whole
        // display, not the 68% x 56% of it the external rectangle covers of the phone view.
        checkMap(2608f, 1200f, 2608, 1200, 0f, 0f, 3840f, 2160f, true, 1f, 1f,
                "phone view reaches the external display's far corner");
        checkMap(1304f, 600f, 2608, 1200, 0f, 0f, 3840f, 2160f, true, 0.5f, 0.5f,
                "phone view middle is the display middle");
        checkMap(652f, 300f, 2608, 1200, 0f, 0f, 3840f, 2160f, true, 0.25f, 0.25f,
                "phone view quarter is the display quarter");

        // In the same view, a letterboxed panel keeps its rectangle: the edges of the panel
        // are where the pointer stops, not the edges of the view.
        checkMap(100f, 50f, 300, 200, 20f, 10f, 200f, 100f, false, 0.4f, 0.4f,
                "a panel in this view maps through its rectangle");
        checkMap(0f, 0f, 300, 200, 20f, 10f, 200f, 100f, false, 0f, 0f,
                "before the rectangle clamps to its edge");

        // Outside either extent, clamp rather than wrap.
        checkMap(-50f, -50f, 300, 200, 20f, 10f, 200f, 100f, false, 0f, 0f, "negative clamps");
        checkMap(1000f, 1000f, 300, 200, 20f, 10f, 200f, 100f, false, 1f, 1f, "past the end clamps");

        // An empty rectangle falls back to the view.
        checkMap(150f, 100f, 300, 200, 0f, 0f, 0f, 0f, false, 0.5f, 0.5f,
                "an empty rectangle falls back to the view");

        // Nothing usable: no mapping, so the caller can drop the event.
        float[] out = new float[2];
        check(!PointerMap.normalize(1f, 2f, 0, 0, 0f, 0f, 0f, 0f, false, out), "no extent: not mapped");

        System.out.println("pointermaptest: all ok");
    }
}
