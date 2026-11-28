package com.alexbatalov.fallout2ce;

import android.Manifest;
import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.DocumentsContract;
import android.provider.Settings;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.List;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

// Fallout Classic: the first run. The player picks his Fallout and Fallout 2
// folders, copied to the phone from his PC; the installer (installer/, the
// same Go program as on the PC, built for Android as libfcsetup.so) then puts
// the six chapters in the app's storage, downloading the release parts that
// are not in the phone's Download folder or the app's own folder.
//
// The installer reads the game folders and the Download folder by their
// paths, which Android allows only with access to all files.
public class SetupActivity extends Activity {
    private static final int PICK_FALLOUT = 1;
    private static final int PICK_FALLOUT2 = 2;
    private static final int ASK_STORAGE = 3;
    private static final String PREFS = "setup";
    private static final int LOG_LINES = 14;

    private static final Pattern PERCENT = Pattern.compile("^\\s*(\\d+)%");
    private static final Pattern COUNT = Pattern.compile("^\\s*(\\d+) of (\\d+) files");

    private TextView message;
    private Button accessButton;
    private Button falloutButton;
    private Button fallout2Button;
    private Button installButton;
    private ProgressBar progress;
    private TextView log;
    private final ArrayDeque<String> lines = new ArrayDeque<>();
    private String partialLine = "";
    private boolean running = false;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

        final int pad = dp(16);
        final LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setPadding(pad, pad, pad, pad);
        column.setBackgroundColor(Color.BLACK);

        final TextView title = new TextView(this);
        title.setText("FALLOUT CLASSIC");
        title.setTextColor(Color.rgb(0xf0, 0xc0, 0x40));
        title.setTextSize(24);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        column.addView(title);

        message = text(column);

        accessButton = button(column, "Allow access to your files", v -> askForStorage());
        falloutButton = button(column, "", v -> pick(PICK_FALLOUT));
        fallout2Button = button(column, "", v -> pick(PICK_FALLOUT2));
        installButton = button(column, "Install", v -> install());

        progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progress.setMax(100);
        progress.setVisibility(View.GONE);
        column.addView(progress, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

        log = text(column);
        log.setTypeface(Typeface.MONOSPACE);
        log.setTextSize(12);
        log.setTextColor(Color.rgb(0x60, 0xe0, 0x60));

        final ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(Color.BLACK);
        scroll.addView(column);
        setContentView(scroll);

        refresh();
    }

    @Override
    protected void onResume() {
        super.onResume();
        refresh();
    }

    @Override
    public void onBackPressed() {
        // Leaving would end the installer half way.
        if (!running) {
            super.onBackPressed();
        }
    }

    private TextView text(LinearLayout parent) {
        final TextView view = new TextView(this);
        view.setTextColor(Color.rgb(0xe0, 0xe0, 0xe0));
        view.setTextSize(15);
        view.setPadding(0, dp(8), 0, dp(8));
        parent.addView(view);
        return view;
    }

    private Button button(LinearLayout parent, String label, View.OnClickListener listener) {
        final Button view = new Button(this);
        view.setText(label);
        view.setAllCaps(false);
        view.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
        view.setOnClickListener(listener);
        parent.addView(view, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        return view;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    private SharedPreferences prefs() {
        return getSharedPreferences(PREFS, MODE_PRIVATE);
    }

    private File root() {
        return getExternalFilesDir(null);
    }

    private boolean hasStorage() {
        if (Build.VERSION.SDK_INT >= 30) {
            return Environment.isExternalStorageManager();
        }
        return checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }

    private void askForStorage() {
        if (Build.VERSION.SDK_INT >= 30) {
            try {
                startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:" + getPackageName())));
            } catch (Exception e) {
                startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            }
        } else {
            requestPermissions(new String[] { Manifest.permission.READ_EXTERNAL_STORAGE }, ASK_STORAGE);
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        refresh();
    }

    private void refresh() {
        if (message == null || running) {
            return;
        }

        final String fallout = prefs().getString("fallout", null);
        final String fallout2 = prefs().getString("fallout2", null);
        final boolean storage = hasStorage();

        final StringBuilder text = new StringBuilder();
        if (new File(root(), "master.dat").exists() || new File(root(), ".keep").exists()) {
            text.append("This replaces the Fallout 2 you have now with all six chapters. Your Fallout 2 saves and controller buttons are kept.\n\n");
        }
        text.append("Fallout Classic needs your own Fallout and Fallout 2: copy both game folders from your PC to the phone, then pick them here. ");
        text.append("The rest, about 8 GB, comes from the Fallout Classic release: parts already in the phone's Download folder are used, the others are downloaded. ");
        text.append("The finished install takes about 10 GB; keep this screen open until it is done.");
        if (!storage) {
            text.append("\n\nFirst allow Fallout Classic to read your files, so the installer can read the game folders and your Download folder.");
        }
        message.setText(text);

        accessButton.setVisibility(storage ? View.GONE : View.VISIBLE);
        falloutButton.setText("Fallout folder: " + (fallout != null ? fallout : "pick it"));
        fallout2Button.setText("Fallout 2 folder: " + (fallout2 != null ? fallout2 : "pick it"));
        falloutButton.setEnabled(storage);
        fallout2Button.setEnabled(storage);
        installButton.setEnabled(storage && fallout != null && fallout2 != null);
    }

    private void pick(int which) {
        final Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        startActivityForResult(intent, which);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent resultData) {
        if (requestCode != PICK_FALLOUT && requestCode != PICK_FALLOUT2) {
            super.onActivityResult(requestCode, resultCode, resultData);
            return;
        }
        if (resultCode != Activity.RESULT_OK || resultData == null || resultData.getData() == null) {
            return;
        }

        final String name = requestCode == PICK_FALLOUT ? "Fallout" : "Fallout 2";
        final String path = treePath(resultData.getData());
        if (path == null) {
            show("I cannot read that folder by its place on the phone. Pick the " + name + " folder from the phone's own storage "
                + "(the menu at the top left, then the phone's name), not from Recent or another app.");
            return;
        }
        if (findIn(new File(path), "master.dat") == null || findIn(new File(path), "critter.dat") == null) {
            show("There is no master.dat and critter.dat in " + path + ". Pick the " + name + " game's own folder, the one with master.dat in it.");
            return;
        }
        prefs().edit().putString(requestCode == PICK_FALLOUT ? "fallout" : "fallout2", path).apply();
        refresh();
    }

    private void show(String text) {
        message.setText(text);
    }

    // The file system path of a folder picked in the system's folder picker.
    private static String treePath(Uri tree) {
        final String id = DocumentsContract.getTreeDocumentId(tree);
        if ("com.android.externalstorage.documents".equals(tree.getAuthority())) {
            final int colon = id.indexOf(':');
            if (colon < 0) {
                return null;
            }
            final String volume = id.substring(0, colon);
            final String rel = id.substring(colon + 1);
            final File base = volume.equals("primary") ? Environment.getExternalStorageDirectory() : new File("/storage/" + volume);
            return rel.isEmpty() ? base.getPath() : new File(base, rel).getPath();
        }
        if ("com.android.providers.downloads.documents".equals(tree.getAuthority()) && id.startsWith("raw:")) {
            return id.substring(4);
        }
        return null;
    }

    private static File findIn(File dir, String name) {
        final File[] entries = dir.listFiles();
        if (entries != null) {
            for (File entry : entries) {
                if (entry.getName().equalsIgnoreCase(name)) {
                    return entry;
                }
            }
        }
        return null;
    }

    private void install() {
        final File installer = new File(getApplicationInfo().nativeLibraryDir, "libfcsetup.so");
        final File highlighting = new File(getCacheDir(), "gl_highlighting.int");
        try (InputStream in = getAssets().open("gl_highlighting.int"); OutputStream out = new FileOutputStream(highlighting)) {
            final byte[] buffer = new byte[8192];
            int count;
            while ((count = in.read(buffer)) > 0) {
                out.write(buffer, 0, count);
            }
        } catch (IOException e) {
            show("The app is missing a part of itself (" + e.getMessage() + "). Install the APK again.");
            return;
        }

        final List<String> command = new ArrayList<>();
        command.add(installer.getPath());
        command.add("-yes");
        command.add("-dir");
        command.add(root().getPath());
        command.add("-fallout");
        command.add(prefs().getString("fallout", ""));
        command.add("-fallout2");
        command.add(prefs().getString("fallout2", ""));
        command.add("-parts");
        command.add(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS).getPath());
        command.add("-highlighting");
        command.add(highlighting.getPath());

        running = true;
        accessButton.setVisibility(View.GONE);
        falloutButton.setEnabled(false);
        fallout2Button.setEnabled(false);
        installButton.setEnabled(false);
        progress.setVisibility(View.VISIBLE);
        progress.setProgress(0);
        lines.clear();
        partialLine = "";
        show("Installing. This takes a while; keep this screen open.");

        new Thread(() -> {
            int exit;
            try {
                final java.lang.Process process = new ProcessBuilder(command)
                    .directory(root())
                    .redirectErrorStream(true)
                    .start();
                process.getOutputStream().close();
                final InputStream out = process.getInputStream();
                final byte[] buffer = new byte[4096];
                int count;
                while ((count = out.read(buffer)) > 0) {
                    final String chunk = new String(buffer, 0, count, "UTF-8");
                    runOnUiThread(() -> output(chunk));
                }
                exit = process.waitFor();
            } catch (IOException | InterruptedException e) {
                final String problem = e.getMessage();
                runOnUiThread(() -> output("\nSetup stopped: the installer could not run (" + problem + ").\n"));
                exit = -1;
            }
            final int code = exit;
            runOnUiThread(() -> finished(code));
        }).start();
    }

    // The installer's output: lines, and progress lines it rewrites after a
    // carriage return.
    private void output(String chunk) {
        for (int index = 0; index < chunk.length(); index++) {
            final char ch = chunk.charAt(index);
            if (ch == '\n') {
                if (!partialLine.trim().isEmpty()) {
                    addLine(partialLine);
                }
                partialLine = "";
            } else if (ch == '\r') {
                partialLine = "";
            } else {
                partialLine += ch;
            }
        }
        progressFrom(partialLine);

        final StringBuilder text = new StringBuilder();
        for (String line : lines) {
            text.append(line).append('\n');
        }
        text.append(partialLine);
        log.setText(text);
    }

    private void addLine(String line) {
        lines.addLast(line);
        while (lines.size() > LOG_LINES) {
            lines.removeFirst();
        }
    }

    private void progressFrom(String line) {
        final Matcher percent = PERCENT.matcher(line);
        if (percent.find()) {
            progress.setProgress(Integer.parseInt(percent.group(1)));
            return;
        }
        final Matcher count = COUNT.matcher(line);
        if (count.find()) {
            final long done = Long.parseLong(count.group(1));
            final long total = Long.parseLong(count.group(2));
            if (total > 0) {
                progress.setProgress((int) (done * 100 / total));
            }
        }
    }

    private void finished(int exit) {
        running = false;
        if (!partialLine.trim().isEmpty()) {
            output("\n");
        }
        if (exit == 0 && new File(root(), ".installed").exists()) {
            progress.setProgress(100);
            show("Fallout Classic is installed.");
            installButton.setText("Play");
            installButton.setEnabled(true);
            installButton.setOnClickListener(v -> {
                startActivity(new Intent(this, MainActivity.class));
                finish();
            });
            return;
        }

        String stopped = null;
        for (String line : lines) {
            if (line.startsWith("Setup stopped:")) {
                stopped = line;
            }
        }
        refresh();
        show((stopped != null ? stopped : "Setup stopped.") + "\n\nWhat was done so far is kept: fix that and press Install to carry on.");
    }
}
