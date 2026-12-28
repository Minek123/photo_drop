package com.minek.photostopc;

import android.Manifest;
import android.app.Activity;
import android.content.ContentUris;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.MediaStore;
import android.provider.Settings;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.*;
import java.io.IOException;
import java.io.InputStream;
import java.security.SecureRandom;
import java.util.*;

public class MainActivity extends Activity {
    private static final int PORT = 8737;
    private static boolean busy;
    private static MainActivity current;
    private static String lastText = "";

    private TextView status;
    private LinearLayout setup;
    private SharedPreferences prefs;
    private boolean asked;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        prefs = getSharedPreferences("photos_to_pc", MODE_PRIVATE);
        if (!prefs.contains("id")) {
            SecureRandom r = new SecureRandom();
            prefs.edit().putString("id", random(r, "0123456789abcdef", 8))
                 .putString("key", random(r, "abcdefghjkmnpqrstuvwxyz23456789", 16)).commit();
        }

        int pad = (int) (20 * getResources().getDisplayMetrics().density);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setGravity(Gravity.CENTER_HORIZONTAL);
        root.setPadding(pad, pad * 3, pad, pad);

        status = new TextView(this);
        status.setTextSize(24);
        status.setGravity(Gravity.CENTER);
        status.setText(lastText);
        root.addView(status);

        Button again = button("Send again", v -> start());
        root.addView(again);
        root.addView(button("Setup", v ->
                setup.setVisibility(setup.getVisibility() == View.VISIBLE ? View.GONE : View.VISIBLE)));

        setup = new LinearLayout(this);
        setup.setOrientation(LinearLayout.VERTICAL);
        setup.setVisibility(View.GONE);
        TextView info = new TextView(this);
        info.setTextSize(17);
        info.setTextIsSelectable(true);
        info.setText("\nAdd this to photo_drop.cfg on the PC (change my_phone to a name you like):\n\n" + cfgText() + "\n");
        setup.addView(info);
        setup.addView(button("Share these lines", v -> startActivity(Intent.createChooser(
                new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, cfgText()), "Share"))));
        TextView l = new TextView(this);
        l.setText("\nPC address. Leave empty to find it automatically:");
        setup.addView(l);
        final EditText ip = new EditText(this);
        ip.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        ip.setHint("192.168.1.20");
        ip.setText(prefs.getString("manual_ip", ""));
        setup.addView(ip);
        setup.addView(button("Save address and send", v -> {
            prefs.edit().putString("manual_ip", ip.getText().toString().trim()).commit();
            start();
        }));
        setup.addView(button("Android permissions", v -> startActivity(new Intent(
                Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:" + getPackageName())))));
        root.addView(setup);

        ScrollView scroll = new ScrollView(this);
        scroll.addView(root);
        setContentView(scroll);
    }

    @Override
    protected void onStart() {
        super.onStart();
        current = this;
        status.setText(lastText);
        keepScreenOn(busy);
        start();
    }

    private Button button(String text, View.OnClickListener l) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setOnClickListener(l);
        return b;
    }

    private String cfgText() {
        return "[phone my_phone]\nid  = " + prefs.getString("id", "") + "\nkey = " + prefs.getString("key", "");
    }

    private static String random(SecureRandom r, String chars, int n) {
        StringBuilder s = new StringBuilder();
        for (int i = 0; i < n; i++) s.append(chars.charAt(r.nextInt(chars.length())));
        return s.toString();
    }

    private void keepScreenOn(boolean on) {
        if (on) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        else getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    private static void show(final String text) {
        final MainActivity a = current;
        lastText = text;
        if (a != null) a.runOnUiThread(() -> a.status.setText(text));
    }

    private boolean granted(String p) {
        return checkSelfPermission(p) == PackageManager.PERMISSION_GRANTED;
    }

    private void start() {
        if (busy) return;
        List<String> need = new ArrayList<>();
        if (Build.VERSION.SDK_INT >= 33) {
            need.add(Manifest.permission.READ_MEDIA_IMAGES);
            need.add(Manifest.permission.READ_MEDIA_VIDEO);
        } else need.add(Manifest.permission.READ_EXTERNAL_STORAGE);
        need.add(Manifest.permission.ACCESS_MEDIA_LOCATION);
        boolean all = true;
        for (String p : need) all &= granted(p);
        if (!all) {
            if (!asked) {
                asked = true;
                requestPermissions(need.toArray(new String[0]), 1);
            } else {
                show("I need access to ALL photos and videos, and to photo locations.\n\nTap Setup, then Android permissions.");
            }
            return;
        }
        busy = true;
        keepScreenOn(true);
        show("Looking for the PC...");
        new Thread(() -> {
            String result;
            try {
                result = work();
            } catch (Client.Refused e) {
                result = e.getMessage() + "\n\n(Tap Setup to see this phone's id and key.)";
            } catch (Exception e) {
                result = "Stopped: " + e.getMessage() + "\n\nTap Send again to continue.";
            }
            show(result);
            busy = false;
            final MainActivity a = current;
            if (a != null) a.runOnUiThread(() -> a.keepScreenOn(false));
        }).start();
    }

    @Override
    public void onRequestPermissionsResult(int code, String[] perms, int[] results) {
        start();
    }

    private String work() throws IOException {
        String host = prefs.getString("manual_ip", "");
        int port = PORT;
        if (host.isEmpty()) {
            host = Client.discover(PORT);
            if (host == null) return "Can't find the PC.\n\nIs it on, and is this phone on the home wifi?";
        } else if (host.matches("[^:]+:\\d+")) {
            port = Integer.parseInt(host.substring(host.indexOf(':') + 1));
            host = host.substring(0, host.indexOf(':'));
        }
        List<Client.Item> items = cameraFiles();
        if (items.isEmpty()) return "No photos or videos found in DCIM/Camera.";
        return Client.run(host, port, prefs.getString("id", ""), prefs.getString("key", ""), items, MainActivity::show);
    }

    /** DCIM/Camera on every storage volume: phone memory and memory card. */
    private List<Client.Item> cameraFiles() throws IOException {
        List<Client.Item> list = new ArrayList<>();
        for (String volume : MediaStore.getExternalVolumeNames(this)) {
            String[] cols = { "_id", "_display_name", "_size", "date_modified", "media_type" };
            try (Cursor c = getContentResolver().query(MediaStore.Files.getContentUri(volume), cols,
                    "relative_path = ? COLLATE NOCASE AND media_type IN (1,3)",
                    new String[] { "DCIM/Camera/" }, "date_modified")) {
                if (c == null) throw new IOException("Android didn't return the list of photos");
                while (c.moveToNext()) {
                    final String name = c.getString(1);
                    final long size = c.getLong(2), mtime = c.getLong(3);
                    if (name == null || size <= 0 || name.startsWith(".")) continue;
                    final Uri uri = MediaStore.setRequireOriginal(ContentUris.withAppendedId(
                            c.getInt(4) == 1 ? MediaStore.Images.Media.getContentUri(volume)
                                             : MediaStore.Video.Media.getContentUri(volume), c.getLong(0)));
                    list.add(new Client.Item() {
                        public String name() { return name; }
                        public long size() { return size; }
                        public long mtime() { return mtime; }
                        public InputStream open() throws IOException {
                            InputStream in = getContentResolver().openInputStream(uri);
                            if (in == null) throw new IOException("cannot open");
                            return in;
                        }
                    });
                }
            }
        }
        return list;
    }
}
