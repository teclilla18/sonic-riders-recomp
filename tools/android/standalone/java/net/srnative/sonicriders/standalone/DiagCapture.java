// Diagnostic app only (package ...standalone.diag, package_poc.py --diag): collects what a performance
// investigation on one player's device needs, and hands it to the player as one zip in Download/SonicRiders.
//   - device-<time>.txt: phone model, chip, Android version, memory, screen modes, CPU cores, power options;
//   - android-<time>.csv every 2 s: thermal status and headroom, battery level / temperature / current,
//     the screen's refresh rate, battery saver;
//   - the game's own files (native diag.c, SR_DIAG=1): frames-*.csv, sensors-*.csv, sonicriders.log with the
//     profiler; also the previous log, FPS drop reports, settings, and this app's own logcat lines.
// Never collected: the disc image, saves, mods, accounts or anything outside this app.
// The zip is rewritten whenever the player leaves the game; the next start offers to share it.
package net.srnative.sonicriders.standalone;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Environment;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.PowerManager;
import android.os.SystemClock;
import android.provider.MediaStore;
import android.util.Log;
import android.view.Display;
import android.widget.Toast;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileWriter;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

final class DiagCapture {
    private static final String TAG = "RidersDiag";
    private static final String PREFS = "diag";
    private static HandlerThread thread;
    private static Handler handler;
    private static FileWriter csv;
    private static String session;
    private static long t0;
    private static boolean offered;

    static boolean on(Context c) {
        return c.getPackageName().endsWith(".diag");
    }

    private static File dir(Context c) {
        File base = c.getExternalFilesDir(null);
        if (base == null) base = c.getFilesDir();
        return base;
    }

    static void start(Activity a) {
        if (!on(a) || thread != null) return;
        session = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date());
        t0 = SystemClock.elapsedRealtime();
        File d = new File(dir(a), "diag");
        d.mkdirs();
        prune(d);
        try (FileWriter w = new FileWriter(new File(d, "device-" + session + ".txt"))) {
            w.write(deviceText(a));
        } catch (Throwable e) {
            Log.w(TAG, "device info", e);
        }
        try {
            csv = new FileWriter(new File(d, "android-" + session + ".csv"));
            csv.write("t,thermal_status,headroom_now,headroom_10s,battery_pct,charging,battery_temp_c,battery_current_ua,"
                      + "battery_voltage_mv,refresh_hz,battery_saver,interactive\n");
        } catch (Throwable e) {
            Log.w(TAG, "android csv", e);
        }
        thread = new HandlerThread("RidersDiag");
        thread.start();
        handler = new Handler(thread.getLooper());
        handler.post(new Runnable() {
            @Override public void run() {
                sample(a);
                handler.postDelayed(this, 2000);
            }
        });
        // also every minute while playing: a file exists even if leaving the app never saves one
        Context app = a.getApplicationContext();
        handler.postDelayed(new Runnable() {
            @Override public void run() {
                trySave(app, null);
                handler.postDelayed(this, 60000);
            }
        }, 60000);
        toast(a, "Riders Rebuilt Diag: recording. The file is saved to Download/SonicRiders every minute and when you leave.");
        if (!offered) {
            offered = true;
            offerLast(a);
        }
    }

    // keep the files of the newest few sessions only (a long session writes tens of MB)
    private static void prune(File d) {
        File[] files = d.listFiles();
        if (files == null) return;
        Arrays.sort(files, (x, y) -> Long.compare(y.lastModified(), x.lastModified()));
        for (int i = 24; i < files.length; i++) files[i].delete();
    }

    private static String deviceText(Activity a) {
        StringBuilder s = new StringBuilder();
        s.append("Riders Rebuilt diagnostic capture\nsession ").append(session).append('\n');
        try {
            s.append("app ").append(a.getPackageManager().getPackageInfo(a.getPackageName(), 0).versionName).append('\n');
        } catch (Throwable ignored) {
        }
        s.append("manufacturer ").append(Build.MANUFACTURER).append("\nbrand ").append(Build.BRAND)
         .append("\nmodel ").append(Build.MODEL).append("\ndevice ").append(Build.DEVICE)
         .append("\nproduct ").append(Build.PRODUCT).append("\nhardware ").append(Build.HARDWARE)
         .append("\nboard ").append(Build.BOARD).append('\n');
        if (Build.VERSION.SDK_INT >= 31)
            s.append("soc ").append(Build.SOC_MANUFACTURER).append(' ').append(Build.SOC_MODEL).append('\n');
        s.append("android ").append(Build.VERSION.RELEASE).append(" (API ").append(Build.VERSION.SDK_INT)
         .append("), security patch ").append(Build.VERSION.SECURITY_PATCH).append("\nbuild ").append(Build.DISPLAY)
         .append("\nkernel ").append(System.getProperty("os.version")).append("\nabis ")
         .append(Arrays.toString(Build.SUPPORTED_ABIS)).append('\n');
        ActivityManager am = (ActivityManager) a.getSystemService(Context.ACTIVITY_SERVICE);
        ActivityManager.MemoryInfo mi = new ActivityManager.MemoryInfo();
        am.getMemoryInfo(mi);
        s.append("memory total ").append(mi.totalMem >> 20).append(" MB, available ").append(mi.availMem >> 20)
         .append(" MB, low ").append(mi.lowMemory).append(", app limit ").append(am.getMemoryClass()).append(" MB\n");
        try {
            Display disp = a.getWindowManager().getDefaultDisplay();
            Display.Mode m = disp.getMode();
            s.append("screen ").append(m.getPhysicalWidth()).append('x').append(m.getPhysicalHeight()).append(" at ")
             .append(m.getRefreshRate()).append(" Hz, density ").append(a.getResources().getDisplayMetrics().densityDpi)
             .append(" dpi\nscreen modes:");
            for (Display.Mode x : disp.getSupportedModes())
                s.append(' ').append(x.getPhysicalWidth()).append('x').append(x.getPhysicalHeight()).append('@')
                 .append(x.getRefreshRate());
            s.append('\n');
        } catch (Throwable e) {
            s.append("screen: ").append(e).append('\n');
        }
        PowerManager pm = (PowerManager) a.getSystemService(Context.POWER_SERVICE);
        s.append("battery saver ").append(pm.isPowerSaveMode()).append(", sustained performance supported ")
         .append(pm.isSustainedPerformanceModeSupported()).append(", thermal status ").append(pm.getCurrentThermalStatus())
         .append('\n');
        if (Build.VERSION.SDK_INT >= 31) {
            try {
                android.app.GameManager gm = (android.app.GameManager) a.getSystemService(Context.GAME_SERVICE);
                s.append("game mode ").append(gm.getGameMode()).append(" (0 unsupported, 1 standard, 2 performance, 3 battery)\n");
            } catch (Throwable ignored) {
            }
        }
        s.append("cpu cores ").append(Runtime.getRuntime().availableProcessors()).append('\n');
        for (int i = 0; i < 16; i++) {
            String max = readLine("/sys/devices/system/cpu/cpu" + i + "/cpufreq/cpuinfo_max_freq");
            if (max == null) break;
            s.append("cpu").append(i).append(" max ").append(max).append(" kHz, governor ")
             .append(readLine("/sys/devices/system/cpu/cpu" + i + "/cpufreq/scaling_governor")).append(", ")
             .append(readLine("/sys/devices/system/cpu/cpu" + i + "/cpufreq/scaling_max_freq")).append(" kHz allowed\n");
        }
        try (BufferedReader r = new BufferedReader(new InputStreamReader(new FileInputStream("/proc/cpuinfo")))) {
            for (String l; (l = r.readLine()) != null;)
                if (l.startsWith("Hardware") || l.startsWith("CPU part") && !s.toString().contains(l))
                    s.append("cpuinfo ").append(l).append('\n');
        } catch (Throwable ignored) {
        }
        return s.toString();
    }

    private static String readLine(String path) {
        try (BufferedReader r = new BufferedReader(new InputStreamReader(new FileInputStream(path)))) {
            return r.readLine();
        } catch (Throwable e) {
            return null;
        }
    }

    private static void sample(Activity a) {
        if (csv == null) return;
        try {
            PowerManager pm = (PowerManager) a.getSystemService(Context.POWER_SERVICE);
            Intent b = a.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
            int level = b != null ? b.getIntExtra(BatteryManager.EXTRA_LEVEL, -1) : -1;
            int scale = b != null ? b.getIntExtra(BatteryManager.EXTRA_SCALE, 100) : 100;
            int plugged = b != null ? b.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) : 0;
            int temp = b != null ? b.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, -10000) : -10000;
            int volt = b != null ? b.getIntExtra(BatteryManager.EXTRA_VOLTAGE, -1) : -1;
            BatteryManager bm = (BatteryManager) a.getSystemService(Context.BATTERY_SERVICE);
            long cur = bm.getIntProperty(BatteryManager.BATTERY_PROPERTY_CURRENT_NOW);
            float hz = a.getWindowManager().getDefaultDisplay().getRefreshRate();
            csv.write(String.format(Locale.US, "%.1f,%d,%.3f,%.3f,%d,%d,%.1f,%d,%d,%.1f,%b,%b\n",
                (SystemClock.elapsedRealtime() - t0) / 1000.0, pm.getCurrentThermalStatus(), pm.getThermalHeadroom(0),
                pm.getThermalHeadroom(10), scale > 0 ? level * 100 / scale : -1, plugged, temp / 10.0, cur, volt, hz,
                pm.isPowerSaveMode(), pm.isInteractive()));
            csv.flush();
        } catch (Throwable e) {
            Log.w(TAG, "sample", e);
        }
    }

    // the player left the game (home button, another app, closed): write the zip now, off the UI thread
    static void save(Activity a) {
        if (!on(a)) return;
        Context c = a.getApplicationContext();
        new Thread(() -> {
            try {
                Thread.sleep(300);  // the game flushes its log on pause; let it land
            } catch (InterruptedException ignored) {
            }
            trySave(c, a);
        }, "RidersDiagSave").start();
    }

    // announce != null: tell the player where the file went, or why it could not be saved
    private static void trySave(Context c, Activity announce) {
        try {
            if (csv != null) csv.flush();
            String name = writeZip(c);
            if (announce != null) toast(announce, "Diagnostic file saved: Download/SonicRiders/" + name);
        } catch (Throwable e) {
            Log.w(TAG, "save", e);
            try (FileWriter w = new FileWriter(new File(new File(dir(c), "diag"), "save-error.txt"), true)) {
                w.write(new Date() + " " + Log.getStackTraceString(e) + "\n");
            } catch (Throwable ignored) {
            }
            if (announce != null) toast(announce, "Could not save the diagnostic file: " + e);
        }
    }

    private static void toast(Activity a, String text) {
        a.runOnUiThread(() -> {
            try {
                Toast.makeText(a.getApplicationContext(), text, Toast.LENGTH_LONG).show();
            } catch (Throwable ignored) {
            }
        });
    }

    private static synchronized String writeZip(Context c) throws Exception {
        File base = dir(c);
        List<File> files = new ArrayList<>();
        File[] diag = new File(base, "diag").listFiles();
        if (diag != null) files.addAll(Arrays.asList(diag));
        for (String n : new String[] {"sonicriders.log", "sonicriders.prev.log", "crash.txt", "env.txt"}) files.add(new File(base, n));
        File[] top = base.listFiles();
        if (top != null)
            for (File f : top)
                if (f.isFile() && f.getName().endsWith(".ini")) files.add(f);
        File[] drops = new File(base, "fps-drop-reports").listFiles();
        if (drops != null) files.addAll(Arrays.asList(drops));

        String name = "riders-diag-" + Build.MODEL.replaceAll("[^A-Za-z0-9]+", "-") + "-" + session + ".zip";
        SharedPreferences p = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        String old = p.getString("uri_" + session, null);
        if (old != null) {
            try {
                c.getContentResolver().delete(Uri.parse(old), null, null);
            } catch (Throwable ignored) {
            }
        }
        ContentValues v = new ContentValues();
        v.put(MediaStore.MediaColumns.DISPLAY_NAME, name);
        v.put(MediaStore.MediaColumns.MIME_TYPE, "application/zip");
        v.put(MediaStore.MediaColumns.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS + "/SonicRiders");
        v.put(MediaStore.MediaColumns.IS_PENDING, 1);
        Uri u = c.getContentResolver().insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, v);
        if (u == null) throw new java.io.IOException("Android refused a new file in Download/SonicRiders");
        try (OutputStream o = c.getContentResolver().openOutputStream(u); ZipOutputStream z = new ZipOutputStream(o)) {
            byte[] buf = new byte[65536];
            for (File f : files) {
                if (!f.isFile()) continue;
                String rel = f.getParentFile().equals(base) ? f.getName() : f.getParentFile().getName() + "/" + f.getName();
                z.putNextEntry(new ZipEntry(rel));
                try (FileInputStream in = new FileInputStream(f)) {
                    for (int k; (k = in.read(buf)) > 0;) z.write(buf, 0, k);
                }
                z.closeEntry();
            }
            // this app's own log lines (Android lets an app read only its own)
            z.putNextEntry(new ZipEntry("logcat.txt"));
            Process lc = new ProcessBuilder("logcat", "-d", "-v", "threadtime", "--pid=" + android.os.Process.myPid())
                .redirectErrorStream(true).start();
            try (java.io.InputStream in = lc.getInputStream()) {
                for (int k; (k = in.read(buf)) > 0;) z.write(buf, 0, k);
            }
            z.closeEntry();
        }
        v.clear();
        v.put(MediaStore.MediaColumns.IS_PENDING, 0);
        c.getContentResolver().update(u, v, null, null);
        p.edit().putString("uri_" + session, u.toString()).putString("last_uri", u.toString())
         .putString("last_name", name).apply();
        Log.i(TAG, "saved Download/SonicRiders/" + name);
        return name;
    }

    // at the next start: the zip from the last session is ready to send
    private static void offerLast(Activity a) {
        SharedPreferences p = a.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        String last = p.getString("last_uri", null), name = p.getString("last_name", "");
        if (last == null) return;
        Uri u = Uri.parse(last);
        a.runOnUiThread(() -> new AlertDialog.Builder(a)
            .setTitle("Diagnostic file ready")
            .setMessage("Your last session was saved to Download/SonicRiders/" + name + ".\n\nShare it with the "
                        + "Riders Rebuilt developer? It holds frame timings, temperatures, clock speeds and the game "
                        + "log, nothing personal.")
            .setPositiveButton("Share", (dlg, w) -> {
                Intent send = new Intent(Intent.ACTION_SEND);
                send.setType("application/zip");
                send.putExtra(Intent.EXTRA_STREAM, u);
                send.putExtra(Intent.EXTRA_SUBJECT, "Riders Rebuilt diagnostics");
                send.setClipData(ClipData.newRawUri(name, u));
                send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                try {
                    a.startActivity(Intent.createChooser(send, "Share " + name));
                } catch (Throwable e) {
                    Log.w(TAG, "share", e);
                }
            })
            .setNegativeButton("Later", null)
            .show());
    }
}
