package net.srnative.sonicriders.standalone;

import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInstaller;
import android.net.ConnectivityManager;
import android.os.Build;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/** Updates that install themselves (the maintainer, 2026-12-30: "Fully automatic", on all devices). When the start page opens and GitHub has a
 *  newer full release, its zip for this phone is downloaded, compared with GitHub's own SHA-256 and handed to Android, which checks the signature and
 *  keeps the app's data. Android asks for one tap ("Update"), and from Android 12 on not even that where it allows it. The game itself is then built
 *  again by Installer. Only on a network without a data limit (Wi-Fi): the zip is about 140 MB. SetupActivity shows it on the logo screen. */
public final class Updater {
    private static final String LATEST = "https://api.github.com/repos/teclilla18/sonic-riders-recomp/releases/latest";
    private static final long DAY = 24L * 60 * 60 * 1000;
    enum Step { IDLE, LOOKING, PERMISSION, DOWNLOADING, INSTALLING, ASKING }

    private static Updater instance;
    private final Context context;
    private final SharedPreferences preferences;
    private volatile Step step = Step.IDLE;
    private volatile long got, total;
    private volatile String tag = "", problem = "";
    private volatile Intent question;
    /** the start page is on the screen: installing closes the app, never while somebody plays */
    volatile boolean page;

    static synchronized Updater get(Context context) {
        if (instance == null) instance = new Updater(context.getApplicationContext());
        return instance;
    }

    private Updater(Context context) {
        this.context = context;
        preferences = context.getSharedPreferences("updates", Context.MODE_PRIVATE);
        zip().delete();
    }

    boolean automatic() { return preferences.getBoolean("automatic", true); }
    void setAutomatic(boolean on) { preferences.edit().putBoolean("automatic", on).apply(); }
    Step step() { return step; }
    /** something to show on the logo screen */
    boolean working() { return step != Step.IDLE && step != Step.LOOKING && step != Step.PERMISSION; }
    String tag() { return tag; }
    long got() { return got; }
    long total() { return total; }
    /** why the last automatic update stopped, handed out once */
    String takeProblem() { String p = problem; problem = ""; return p; }
    /** Android's own question, to be opened by the page, handed out once */
    Intent takeQuestion() { Intent q = question; question = null; return q; }

    private File zip() { return new File(context.getCacheDir(), "update.zip"); }

    /** only from one published version to a newer one: 0 where a name is not like 0.16.7 or v0.16.7 */
    static long number(String version) {
        if (version == null || !version.matches("v?[0-9]{1,3}\\.[0-9]{1,3}\\.[0-9]{1,3}")) return 0;
        String[] part = version.replace("v", "").split("\\.");
        return Long.parseLong(part[0]) * 1000000 + Long.parseLong(part[1]) * 1000 + Long.parseLong(part[2]);
    }

    /** asked = the player pressed "Look now": also on mobile data, and again after a refusal */
    synchronized void look(String version, boolean arm32, boolean asked) {
        if (step != Step.IDLE || (!asked && !automatic()) || number(version) == 0) return;
        var network = context.getSystemService(ConnectivityManager.class);
        if (!asked && network.isActiveNetworkMetered()) return;
        step = Step.LOOKING;
        problem = "";
        new Thread(() -> run(version, arm32, asked), "riders-update").start();
    }

    private void run(String version, boolean arm32, boolean asked) {
        boolean handed = false;
        try {
            JSONObject release = new JSONObject(text(testing() ? null : LATEST));
            tag = release.getString("tag_name");
            if (number(tag) <= number(version)) {
                if (asked) problem = "You have the newest version.";
                return;
            }
            // a refusal or a failed download rests for a day, so the page does not start with it every time
            if (!asked && tag.equals(preferences.getString("rests", "")) && Math.abs(System.currentTimeMillis() - preferences.getLong("restsSince", 0)) < DAY) return;
            String name = "RidersRebuilt-Android-NoPC-" + (arm32 ? "32" : "64") + "bit-" + tag + ".zip", url = "", digest = "";
            JSONArray assets = release.getJSONArray("assets");
            for (int i = 0; i < assets.length(); i++) {
                JSONObject asset = assets.getJSONObject(i);
                if (!name.equals(asset.getString("name"))) continue;
                url = asset.getString("browser_download_url");
                digest = asset.optString("digest", "");
                total = asset.optLong("size", 0);
            }
            if (url.isEmpty() || !digest.matches("sha256:[0-9a-f]{64}")) {
                if (asked) problem = tag + " has no download for this app yet.";
                return;
            }
            if (!page) return;  // the game was started meanwhile: next time
            // Android lets an app install its updates only after the player allowed it once. The page asks before the download: Android's own
            // question comes after it, and is gone when the player is back from the settings (seen on Android 15).
            if (!context.getPackageManager().canRequestPackageInstalls()) {
                step = Step.PERMISSION;
                handed = true;
                return;
            }
            if (context.getCacheDir().getUsableSpace() < 3 * total + 64L * 1024 * 1024) throw new IOException("Free about " + (3 * total >> 20) + " MB for the update to " + tag + ".");
            got = 0;
            step = Step.DOWNLOADING;
            String sum = download(testing() ? null : url, name);
            if (!digest.equals("sha256:" + sum)) throw new IOException("The download of " + tag + " was damaged. Nothing was changed.");
            while (!page) Thread.sleep(300);
            step = Step.INSTALLING;
            install();
            handed = true;  // Android goes on from here: Receiver
        } catch (Exception e) {
            stop(e.getMessage() == null || e instanceof java.net.UnknownHostException ? "" : e.getMessage());
            if (tag.isEmpty() && !asked) problem = "";  // no internet: nothing to say
        } finally {
            if (!handed) {
                zip().delete();
                step = Step.IDLE;
            }
        }
    }

    /** tests (the .qa package only): files/update-test/latest.json and the zips stand for GitHub; a file "slow" there: about 8 MB a second */
    private File testFolder() { return new File(context.getExternalFilesDir(null), "update-test"); }
    private boolean testing() { return context.getPackageName().endsWith(".qa") && new File(testFolder(), "latest.json").exists(); }

    private InputStream open(String url, String testName) throws IOException {
        if (url == null) return new FileInputStream(new File(testFolder(), testName));
        HttpURLConnection connection = (HttpURLConnection) new URL(url).openConnection();
        connection.setConnectTimeout(8000);
        connection.setReadTimeout(20000);
        connection.setRequestProperty("User-Agent", "sonic-riders-recomp-update");
        if (connection.getResponseCode() != 200) throw new IOException("GitHub did not answer the update request (" + connection.getResponseCode() + ").");
        return connection.getInputStream();
    }

    private String text(String url) throws IOException {
        try (InputStream in = open(url, "latest.json")) {
            var out = new ByteArrayOutputStream();
            byte[] part = new byte[16384];
            for (int n; (n = in.read(part)) > 0 && out.size() < 1 << 20;) out.write(part, 0, n);
            return new String(out.toByteArray(), StandardCharsets.UTF_8);
        }
    }

    private String download(String url, String name) throws Exception {
        boolean slow = url == null && new File(testFolder(), "slow").exists();
        MessageDigest sum = MessageDigest.getInstance("SHA-256");
        try (InputStream in = open(url, name); var out = new FileOutputStream(zip())) {
            byte[] part = new byte[1 << 18];
            for (int n; (n = in.read(part)) > 0;) {
                out.write(part, 0, n);
                sum.update(part, 0, n);
                got += n;
                if (slow) Thread.sleep(30);
            }
        }
        var hex = new StringBuilder();
        for (byte b : sum.digest()) hex.append(String.format(java.util.Locale.ROOT, "%02x", b));
        return hex.toString();
    }

    /** the .apk inside the zip, straight to Android's installer */
    private void install() throws IOException {
        PackageInstaller installer = context.getPackageManager().getPackageInstaller();
        for (var old : installer.getMySessions()) {
            try { installer.abandonSession(old.getSessionId()); } catch (RuntimeException ignored) { }
        }
        var params = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
        params.setAppPackageName(context.getPackageName());
        if (Build.VERSION.SDK_INT >= 31) params.setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_NOT_REQUIRED);
        try (var file = new ZipFile(zip())) {
            ZipEntry apk = null;
            for (var all = file.entries(); all.hasMoreElements();) {
                ZipEntry entry = all.nextElement();
                if (entry.getName().endsWith(".apk")) apk = entry;
            }
            if (apk == null) throw new IOException("The update has no app inside.");
            params.setSize(apk.getSize());
            int id = installer.createSession(params);
            try (var session = installer.openSession(id)) {
                try (InputStream in = file.getInputStream(apk); var out = session.openWrite("base.apk", 0, apk.getSize())) {
                    byte[] part = new byte[1 << 18];
                    for (int n; (n = in.read(part)) > 0;) out.write(part, 0, n);
                    session.fsync(out);
                }
                Intent answer = new Intent(context, Receiver.class).setAction(Receiver.RESULT);
                session.commit(PendingIntent.getBroadcast(context, id, answer,
                    PendingIntent.FLAG_UPDATE_CURRENT | (Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0)).getIntentSender());
            }
        }
        zip().delete();
    }

    /** the player allowed it: the same update, from the start */
    void permitted(String version, boolean arm32) {
        step = Step.IDLE;
        look(version, arm32, true);
    }

    void giveUp() {
        stop("The update was not installed. You can get it any time with Updates.");
        step = Step.IDLE;
    }

    private void stop(String why) {
        problem = why;
        if (!tag.isEmpty()) preferences.edit().putString("rests", tag).putLong("restsSince", System.currentTimeMillis()).apply();
    }

    /** Android's answers, and the first moment of the new version */
    public static final class Receiver extends BroadcastReceiver {
        static final String RESULT = "net.srnative.sonicriders.standalone.UPDATE_RESULT";

        @Override
        public void onReceive(Context context, Intent intent) {
            if (Intent.ACTION_MY_PACKAGE_REPLACED.equals(intent.getAction())) {
                // back to the page, which builds this version and starts the game; where Android keeps an app from opening itself, the player opens it
                try {
                    context.startActivity(new Intent(context, SetupActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
                } catch (RuntimeException ignored) { }
                return;
            }
            if (!RESULT.equals(intent.getAction())) return;
            Updater updater = get(context);
            int status = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
            if (status == PackageInstaller.STATUS_PENDING_USER_ACTION) {
                updater.question = intent.getParcelableExtra(Intent.EXTRA_INTENT);
                updater.step = Step.ASKING;
                return;
            }
            if (status != PackageInstaller.STATUS_SUCCESS) {
                updater.stop(status == PackageInstaller.STATUS_FAILURE_ABORTED ? "The update was not installed. You can get it any time with Updates."
                    : status == PackageInstaller.STATUS_FAILURE_STORAGE ? "There is not enough free space for the update."
                    : "Android did not install the update. You can get it with Updates > Open releases.");
            }
            updater.step = Step.IDLE;
        }
    }
}
