package com.alexbatalov.fallout2ce;

import android.content.Intent;
import android.os.Build;
import android.os.Bundle;
import android.view.Display;
import android.view.DisplayCutout;
import android.view.InputDevice;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

import java.io.File;

public class MainActivity extends SDLActivity {
    private boolean noExit = false;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        // Fallout Classic: the window always covers a cutout on a short edge
        // (SDL asks the same only once it goes full screen), so the screen
        // size the game reads at start is the one it gets; the game keeps its
        // picture clear of the cutout itself (getSafeInsets).
        if (Build.VERSION.SDK_INT >= 28) {
            WindowManager.LayoutParams attributes = getWindow().getAttributes();
            attributes.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(attributes);
        }

        final File externalFilesDir = getExternalFilesDir(null);

        final File configFile = new File(externalFilesDir, "fallout2.cfg");
        if (!configFile.exists()) {
            final File masterDatFile = new File(externalFilesDir, "master.dat");
            final File critterDatFile = new File(externalFilesDir, "critter.dat");
            if (!masterDatFile.exists() || !critterDatFile.exists()) {
                final Intent intent = new Intent(this, ImportActivity.class);
                startActivity(intent);

                noExit = true;
                finish();
            }
        }
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();

        if (!noExit) {
            // Needed to make sure libc calls exit handlers, which releases
            // in-game resources.
            System.exit(0);
        }
    }

    // Fallout Classic: the display cutout's insets in pixels (left, top,
    // right, bottom) in the current rotation. Called from svga.cc.
    public int[] getSafeInsets() {
        final int[] insets = new int[4];
        if (Build.VERSION.SDK_INT >= 29) {
            final Display display = getWindowManager().getDefaultDisplay();
            final DisplayCutout cutout = display != null ? display.getCutout() : null;
            if (cutout != null) {
                insets[0] = cutout.getSafeInsetLeft();
                insets[1] = cutout.getSafeInsetTop();
                insets[2] = cutout.getSafeInsetRight();
                insets[3] = cutout.getSafeInsetBottom();
            }
        }
        return insets;
    }

    // Fallout Classic: every key Android delivers goes to the game's log
    // (controller.cc), so a phone's own buttons can be found from it, even
    // those SDL has no key for. Letters typed on the on-screen keyboard are
    // left out.
    private static native void nativeLogKey(int keyCode, String keyName, int scanCode, int source, String deviceName);

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event.getAction() == KeyEvent.ACTION_DOWN
            && event.getRepeatCount() == 0
            && !(event.getDeviceId() == KeyCharacterMap.VIRTUAL_KEYBOARD && event.isPrintingKey())) {
            final InputDevice device = event.getDevice();
            try {
                nativeLogKey(event.getKeyCode(), KeyEvent.keyCodeToString(event.getKeyCode()), event.getScanCode(),
                    event.getSource(), device != null ? device.getName() : null);
            } catch (UnsatisfiedLinkError e) {
                // The game's library is not loaded yet.
            }
        }
        return super.dispatchKeyEvent(event);
    }

    @Override
    protected String[] getLibraries() {
        return new String[]{
            "fallout2-ce",
        };
    }
}
