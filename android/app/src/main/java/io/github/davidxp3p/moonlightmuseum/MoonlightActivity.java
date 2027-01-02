// The Android app: SDL's activity running the game (libmain.so), plus two things the game asks
// for through JNI: Android's file picker (pickFile) and HTTP requests (httpRequest).
package io.github.davidxp3p.moonlightmuseum;

import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.provider.OpenableColumns;

import org.libsdl.app.SDLActivity;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;

public class MoonlightActivity extends SDLActivity {
    private static final int PICK_FILE = 0x4D4D;
    private static final Object pickLock = new Object();
    private static boolean picking;
    private static String picked;
    private static MoonlightActivity current;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        current = this;
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL2", "main"};
    }

    // From the game's thread: shows the picker and waits.  The file is copied into the app's
    // folder (files/picked/<its name>) and that path returned; null when nothing was picked.
    public static String pickFile(String title) {
        final MoonlightActivity activity = current;
        if (activity == null) return null;
        synchronized (pickLock) {
            picking = true;
            picked = null;
        }
        activity.runOnUiThread(() -> {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
            intent.putExtra(Intent.EXTRA_TITLE, title);
            try {
                activity.startActivityForResult(intent, PICK_FILE);
            } catch (Exception e) {
                pickDone(null);
            }
        });
        synchronized (pickLock) {
            while (picking) {
                try {
                    pickLock.wait();
                } catch (InterruptedException e) {
                    return null;
                }
            }
            return picked;
        }
    }

    private static void pickDone(String path) {
        synchronized (pickLock) {
            picked = path;
            picking = false;
            pickLock.notifyAll();
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode != PICK_FILE) {
            super.onActivityResult(requestCode, resultCode, data);
            return;
        }
        if (resultCode != RESULT_OK || data == null || data.getData() == null) {
            pickDone(null);
            return;
        }
        final Uri uri = data.getData();
        new Thread(() -> pickDone(copyIn(uri))).start();
    }

    private String copyIn(Uri uri) {
        String name = "picked";
        try (Cursor c = getContentResolver().query(uri, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst() && !c.isNull(0)) name = c.getString(0);
        } catch (Exception ignored) {
        }
        name = name.replaceAll("[/\\\\:*?\"<>|]", "_");
        File dir = new File(getFilesDir(), "picked");
        if (!dir.isDirectory() && !dir.mkdirs()) return null;
        File out = new File(dir, name);
        try (InputStream in = getContentResolver().openInputStream(uri); OutputStream os = new FileOutputStream(out)) {
            if (in == null) return null;
            byte[] buf = new byte[65536];
            for (int n; (n = in.read(buf)) > 0;) os.write(buf, 0, n);
        } catch (Exception e) {
            return null;
        }
        return out.getAbsolutePath();
    }

    // From the achievements' worker thread (src/frontend/http.cpp): a GET, or a POST with a body.
    // Returns the status, a newline and the answer's body; null when no answer came.
    public static byte[] httpRequest(String url, String userAgent, byte[] post, String contentType, int timeoutMs, int maxBytes) {
        HttpURLConnection c = null;
        try {
            c = (HttpURLConnection) new URL(url).openConnection();
            c.setConnectTimeout(timeoutMs);
            c.setReadTimeout(timeoutMs);
            c.setInstanceFollowRedirects(true);
            c.setRequestProperty("User-Agent", userAgent);
            if (post != null) {
                c.setDoOutput(true);
                c.setRequestMethod("POST");
                c.setRequestProperty("Content-Type",
                        contentType == null || contentType.isEmpty() ? "application/x-www-form-urlencoded" : contentType);
                c.setFixedLengthStreamingMode(post.length);
                try (OutputStream os = c.getOutputStream()) {
                    os.write(post);
                }
            }
            int code = c.getResponseCode();
            InputStream in = code >= 400 ? c.getErrorStream() : c.getInputStream();
            ByteArrayOutputStream body = new ByteArrayOutputStream();
            body.write((code + "\n").getBytes("UTF-8"));
            if (in != null) {
                try (InputStream is = in) {
                    byte[] buf = new byte[16384];
                    int total = 0;
                    for (int n; (n = is.read(buf)) > 0;) {
                        total += n;
                        if (maxBytes > 0 && total > maxBytes) return null;
                        body.write(buf, 0, n);
                    }
                }
            }
            return body.toByteArray();
        } catch (Exception e) {
            return null;
        } finally {
            if (c != null) c.disconnect();
        }
    }
}
