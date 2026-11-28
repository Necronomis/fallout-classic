package com.alexbatalov.fallout2ce;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.os.Process;

import java.io.File;

// Fallout Classic: every chapter is a game of its own and the engine runs one
// per process (engine-notes.md). To switch, the game's process starts this
// activity, in a process of its own, and ends; this waits for it to be gone,
// starts the game again on the next chapter, and ends too.
public class RestartActivity extends Activity {
    static final String EXTRA_CHAPTER = "chapter";
    static final String EXTRA_PID = "pid";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        final String chapter = getIntent().getStringExtra(EXTRA_CHAPTER);
        final int pid = getIntent().getIntExtra(EXTRA_PID, -1);

        new Thread(() -> {
            final File proc = new File("/proc/" + pid);
            for (int waited = 0; pid > 0 && proc.exists() && waited < 5000; waited += 20) {
                try {
                    Thread.sleep(20);
                } catch (InterruptedException e) {
                    break;
                }
            }

            runOnUiThread(() -> {
                final Intent intent = new Intent(this, MainActivity.class);
                intent.putExtra(EXTRA_CHAPTER, chapter);
                intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
                startActivity(intent);
                finish();
                overridePendingTransition(0, 0);
                Process.killProcess(Process.myPid());
            });
        }).start();
    }
}
