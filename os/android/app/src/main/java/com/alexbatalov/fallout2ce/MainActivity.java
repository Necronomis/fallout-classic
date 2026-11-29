package com.alexbatalov.fallout2ce;

import android.content.Intent;
import android.os.Build;
import android.os.Bundle;
import android.os.Process;
import android.util.AtomicFile;
import android.util.Log;
import android.view.Display;
import android.view.DisplayCutout;
import android.view.InputDevice;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;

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

        // Fallout Classic: the installer writes .installed last (installer/
        // android.go); until then the app is setting itself up.
        if (!new File(getExternalFilesDir(null), ".installed").exists()) {
            final Intent intent = new Intent(this, SetupActivity.class);
            startActivity(intent);

            noExit = true;
            finish();
        }
    }

    // The native collection loop owns chapter changes after normal startup.
    @Override
    protected String[] getArguments() {
        final File root = getExternalFilesDir(null);
        installCalledShotFix(root);
        final String collection = new File(root, "collection.ini").getAbsolutePath();
        final String chapter = getIntent().getStringExtra(RestartActivity.EXTRA_CHAPTER);
        if (chapter == null) {
            return new String[] { "--in-process", collection };
        }
        if (chapter.equals("title")) {
            return new String[] { "--handoff", "--collection", collection, "--title" };
        }
        return new String[] { "--handoff", "--collection", collection, "--chapter", chapter };
    }

    private void installCalledShotFix(File root) {
        final File fallout2 = new File(root, "Fallout 2");
        final File script = new File(fallout2, "data/scripts/gl_pbs_ai.int");
        if (!fallout2.isDirectory() || script.exists()) {
            return;
        }
        final AtomicFile output = new AtomicFile(script);
        FileOutputStream stream = null;
        try (InputStream asset = getAssets().open("gl_pbs_ai.int")) {
            stream = output.startWrite();
            byte[] buffer = new byte[8192];
            int count;
            while ((count = asset.read(buffer)) != -1) {
                stream.write(buffer, 0, count);
            }
            output.finishWrite(stream);
        } catch (IOException error) {
            if (stream != null) {
                output.failWrite(stream);
            }
            Log.w("FalloutClassic", "Could not install the EcCo called-shot fix", error);
        }
    }

    // Fallout Classic: the engine's switch to another chapter or the title
    // (collection.cc). Called on the game's thread; ends this process.
    public void switchChapter(String chapter) {
        final Intent intent = new Intent(this, RestartActivity.class);
        intent.putExtra(RestartActivity.EXTRA_CHAPTER, chapter);
        intent.putExtra(RestartActivity.EXTRA_PID, Process.myPid());
        startActivity(intent);
        overridePendingTransition(0, 0);
        Process.killProcess(Process.myPid());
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
