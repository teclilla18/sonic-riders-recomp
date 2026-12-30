package net.srnative.sonicriders.standalone;

import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.res.AssetFileDescriptor;
import android.net.Uri;
import android.os.Build;
import android.os.CancellationSignal;
import android.os.SystemClock;
import android.system.Os;
import android.system.OsConstants;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.BufferedReader;
import java.io.DataInputStream;
import java.io.EOFException;
import java.io.File;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.FileInputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.nio.file.FileVisitResult;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.SimpleFileVisitor;
import java.nio.file.StandardCopyOption;
import java.nio.file.attribute.BasicFileAttributes;
import java.security.MessageDigest;
import java.util.Arrays;
import java.util.Locale;
import java.util.Properties;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

final class Installer {
    static final long ISO_SIZE = 1459978240L;
    private static final String ISO_SHA1 = "ce0cecf57034bef8bab7d6f588ce92c85a849613";
    private static final long WORK_SPACE = 512L * 1024 * 1024;
    private static final long IMPORT_SPACE = ISO_SIZE + 64L * 1024 * 1024;
    private static Installer instance;

    final Context context;
    final String moduleKey, legacyKey, bundleKey, version;
    final File root, output, tools;
    final SharedPreferences preferences;
    private volatile Progress progress;
    private volatile String qaStorageLimit = "";
    private volatile boolean importing, importCancelled;
    private CancellationSignal openDisc;
    private Process converter;

    static synchronized Installer get(Context context) {
        if (instance == null) instance = new Installer(context.getApplicationContext());
        return instance;
    }

    static final class Progress {
        final int percent;
        final String title;
        final long start;

        Progress(int percent, String title, long start) {
            this.percent = percent;
            this.title = title;
            this.start = start;
        }
    }

    private Installer(Context context) {
        this.context = context;
        Properties manifest = new Properties();
        try (var input = context.getAssets().open("installer.properties")) {
            manifest.load(input);
        } catch (IOException e) {
            throw new IllegalStateException("The installer metadata could not be read.", e);
        }
        moduleKey = key(manifest, "module");
        legacyKey = key(manifest, "legacy");
        bundleKey = key(manifest, "bundle");
        version = manifest.getProperty("version", "");
        arm32 = "armeabi-v7a".equals(manifest.getProperty("abi", "arm64-v8a"));
        root = new File(context.getFilesDir(), "installer");
        output = new File(root, "prepared/" + moduleKey);
        tools = new File(root, "toolset");
        preferences = context.getSharedPreferences("installer", Context.MODE_PRIVATE);
        pendingIso().delete();
        pendingSource().delete();
        charactersImage().delete();
    }

    private final boolean arm32;  /* this APK carries the 32-bit ARM tools (installer.properties abi=) */

    private static String key(Properties manifest, String name) {
        String value = manifest.getProperty(name, "");
        if (!value.matches("[a-f0-9]{64}")) throw new IllegalStateException("Incomplete installer metadata.");
        return value;
    }

    /** Copies the optional files packed with the app (standalone-extras.zip: drift animation, aura models,
     *  card pose) next to the saves, where the game reads them. A file is written when it is missing or is still
     *  the copy this app wrote before (.bundled-extras), so a player's own replacement is kept. */
    void installExtras() {
        File root = gameData();
        File record = new File(root, ".bundled-extras");
        Properties written = new Properties();
        try (var in = new FileInputStream(record)) { written.load(in); } catch (IOException ignored) {}
        boolean changed = false;
        try (ZipInputStream archive = new ZipInputStream(context.getAssets().open("standalone-extras.zip"))) {
            ZipEntry entry;
            byte[] buffer = new byte[65536];
            while ((entry = archive.getNextEntry()) != null) {
                if (entry.isDirectory()) continue;
                Path destination = root.toPath().resolve(entry.getName()).normalize();
                if (!destination.startsWith(root.toPath())) continue;
                var bytes = new java.io.ByteArrayOutputStream();
                for (int n; (n = archive.read(buffer)) > 0; ) bytes.write(buffer, 0, n);
                byte[] data = bytes.toByteArray();
                String crc = crc(data), name = entry.getName();
                File file = destination.toFile();
                if (file.isFile()) {
                    String now = crc(Files.readAllBytes(destination));
                    if (now.equals(crc)) {
                        if (!crc.equals(written.getProperty(name))) { written.setProperty(name, crc); changed = true; }
                        continue;
                    }
                    if (!now.equals(written.getProperty(name))) continue;  // the player's own file
                }
                Files.createDirectories(destination.getParent());
                Files.write(destination, data);
                written.setProperty(name, crc);
                changed = true;
            }
        } catch (IOException ignored) {
            return;  // a build without extras, or storage not ready: the game runs without them
        }
        if (changed) try (var out = new java.io.FileOutputStream(record)) { written.store(out, null); } catch (IOException ignored) {}
    }

    private static String crc(byte[] data) {
        var sum = new java.util.zip.CRC32();
        sum.update(data);
        return Long.toHexString(sum.getValue());
    }

    File gameData() {
        File storage = context.getExternalFilesDir(null);
        return storage == null ? context.getFilesDir() : storage;
    }

    File iso() {
        return new File(gameData(), "baserom/SonicRiders.iso");
    }

    boolean hasIso() {
        return iso().isFile() && iso().length() == ISO_SIZE;
    }

    private File legacy() {
        return new File(context.getFilesDir(), "standalone-v1");
    }

    File prepared() {
        if (!hasIso() || preferences.getBoolean("repair", false)) return null;
        if (complete(output)) return output;
        if (moduleKey.equals(legacyKey) && complete(legacy())) return legacy();
        return null;
    }

    boolean needsUpdateBuild() {
        if (!hasIso()) return false;
        if (!moduleKey.equals(legacyKey) && complete(legacy())) return true;
        File[] other = new File(root, "prepared").listFiles(
            file -> !file.equals(output) && complete(file));
        return other != null && other.length > 0;
    }

    boolean arm32() { return arm32; }

    /** "0.16.7", without the code behind it */
    String versionName() { return version.split(" ")[0]; }

    /** the game for a version that was just installed may be built without a tap: not after an error, and not a third time after it was cut off */
    boolean mayBuildUpdate() {
        if (!needsUpdateBuild() || !error().isEmpty() || !compatibility().isEmpty() || !spaceCheck(false).isEmpty()) return false;
        int times = moduleKey.equals(preferences.getString("autoBuild", "")) ? preferences.getInt("autoBuilds", 0) : 0;
        if (times >= 3) return false;
        preferences.edit().putString("autoBuild", moduleKey).putInt("autoBuilds", times + 1).apply();
        return true;
    }

    private boolean complete(File directory) {
        File image = new File(directory, "libmain.so");
        if (!new File(directory, "report.txt").isFile() || image.canWrite()) return false;
        try (var input = new FileInputStream(image)) {
            byte[] elf = new byte[20];
            return input.read(elf) == elf.length && elf[0] == 0x7f && elf[1] == 'E'
                && elf[2] == 'L' && elf[3] == 'F' && elf[4] == (arm32 ? 1 : 2) && elf[5] == 1
                && elf[16] == 3 && elf[17] == 0 && (elf[18] & 0xff) == (arm32 ? 40 : 183) && elf[19] == 0;
        } catch (IOException ignored) {
            return false;
        }
    }

    String compatibility() {
        if (arm32 ? !Arrays.asList(Build.SUPPORTED_32_BIT_ABIS).contains("armeabi-v7a")
                  : !Arrays.asList(Build.SUPPORTED_64_BIT_ABIS).contains("arm64-v8a"))
            return arm32 ? "This version of Sonic Riders is for 32-bit ARM phones."
                         : "Sonic Riders requires a 64-bit ARM device.";
        if (Os.sysconf(OsConstants._SC_PAGESIZE) != 4096)
            return "This build requires 4 KB memory pages. A 16 KB build is not available yet.";
        if (!context.getPackageManager().hasSystemFeature(PackageManager.FEATURE_VULKAN_HARDWARE_VERSION, 0x401000))
            return "Sonic Riders requires a device with Vulkan 1.1 support.";
        return "";
    }

    String spaceCheck(boolean importing) {
        long reclaimable = importing ? pendingIso().length() + pendingSource().length() : 0;
        long discSpace = qaStorageLimit.equals("disc") ? 0 : gameData().getUsableSpace() + reclaimable;
        if (importing && discSpace < IMPORT_SPACE)
            return "Free at least 1.5 GB for the imported disc image and try again.";
        long workSpace = qaStorageLimit.equals("build") ? 0 : context.getFilesDir().getUsableSpace() + reclaimable;
        if (workSpace < WORK_SPACE)
            return "Free at least 512 MiB for the build workspace and try again.";
        return "";
    }

    void setQaStorageLimit(String limit) {
        if (context.getPackageName().equals("net.srnative.sonicriders.standalone.qa"))
            qaStorageLimit = limit == null ? "" : limit;
    }

    Progress progress() { return progress; }

    private void update(int percent, String title) {
        Progress previous = progress;
        progress = new Progress(percent, title, previous.start);
    }

    synchronized void start(Uri uri) {
        if (progress != null) return;
        preferences.edit().putBoolean("interrupted", true).remove("error").commit();
        importCancelled = false;
        importing = uri != null;
        progress = new Progress(0, "Getting ready", SystemClock.elapsedRealtime());
        new Thread(() -> prepare(uri), "riders-install").start();
    }

    boolean canCancelImport() { return importing && !importCancelled; }

    void cancelImport() {
        CancellationSignal request;
        synchronized (this) {
            if (!canCancelImport()) return;
            importCancelled = true;
            if (converter != null) converter.destroyForcibly();
            request = openDisc;
        }
        if (request != null) new Thread(request::cancel, "riders-disc-cancel").start();
    }

    private void checkImport() throws IOException {
        if (importCancelled) throw new IOException("Disc import cancelled. Choose a disc image to try again.");
    }

    void repair() {
        preferences.edit().putBoolean("repair", true).remove("error").apply();
    }

    void loadFailed() {
        preferences.edit().putBoolean("repair", true)
            .putString("error", "The prepared game could not start. Rebuild using the disc already on this phone.")
            .apply();
    }

    String error() { return preferences.getString("error", ""); }
    boolean interrupted() { return preferences.getBoolean("interrupted", false); }

    private void prepare(Uri source) {
        String failure = "";
        try {
            require(compatibility());
            require(spaceCheck(source != null));
            if (source != null) importDisc(source);
            if (!hasIso()) throw new IOException("Choose a clean Sonic Riders USA revision 0 disc image to continue.");
            require(spaceCheck(false));
            update(14, "Getting the build tools ready");
            prepareTools();
            buildGame();
            if (!complete(output)) throw new IOException("The build ended without a complete game. Try again.");
            preferences.edit().putBoolean("repair", false).apply();
        } catch (Exception e) {
            String message = e.getMessage();
            failure = importCancelled ? "Disc import cancelled. Choose a disc image to try again."
                : message == null ? "Installation stopped. Open Diagnostics and try again." : message;
        } finally {
            importing = false;
            long seconds = (SystemClock.elapsedRealtime() - progress.start) / 1000;
            preferences.edit().putBoolean("interrupted", false).putString("error", failure)
                .putLong("elapsed", seconds).commit();
            progress = null;
        }
    }

    private static void require(String error) throws IOException {
        if (!error.isEmpty()) throw new IOException(error);
    }

    private void importDisc(Uri source) throws Exception {
        File disc = iso();
        Files.createDirectories(disc.getParentFile().toPath());
        File pending = pendingIso();
        File staged = pendingSource();
        Files.deleteIfExists(pending.toPath());
        Files.deleteIfExists(staged.toPath());
        update(1, "Checking your disc image");
        try (var document = openDisc(source)) {
            if (document == null) throw new IOException("The selected file could not be opened. Choose a local copy.");
            try (FileInputStream descriptor = document.createInputStream();
                 var input = new BufferedInputStream(descriptor)) {
                input.mark(4);
                byte[] header = new byte[4];
                new DataInputStream(input).readFully(header);
                input.reset();
                String kind = new String(header, 0, 3, StandardCharsets.US_ASCII);
                boolean compressed = header[3] == 1 && (kind.equals("RVZ") || kind.equals("WIA"));
                if (compressed) {
                    update(1, "Getting the disc converter ready");
                    prepareTools();
                    require(spaceCheck(true));
                }
                try (var contents = Files.newOutputStream(pending.toPath())) {
                    var output = new DiscOutput(contents, compressed ? "Converting " + kind + " to ISO"
                        : "Checking and copying your disc");
                    if (compressed) {
                        convertDisc(document, descriptor.getChannel(), input, staged, output);
                    } else {
                        copyDisc(input, output);
                    }
                    output.verify(compressed);
                }
                finishImport(pending, disc);
            }
        } catch (EOFException e) {
            throw new IOException("The disc image ended early. Choose a complete local ISO, RVZ or WIA file.", e);
        } catch (IOException e) {
            if (e.getMessage() != null && (e.getMessage().contains("ENOSPC")
                    || e.getMessage().contains("No space left on device")))
                throw new IOException("The phone ran out of storage during disc import. Free space and try again.", e);
            throw e;
        } finally {
            try {
                Files.deleteIfExists(pending.toPath());
            } finally {
                Files.deleteIfExists(staged.toPath());
            }
        }
    }

    private AssetFileDescriptor openDisc(Uri source) throws IOException {
        CancellationSignal signal = new CancellationSignal();
        synchronized (this) {
            checkImport();
            openDisc = signal;
        }
        try {
            return context.getContentResolver().openAssetFileDescriptor(source, "r", signal);
        } catch (java.io.FileNotFoundException | SecurityException e) {
            throw new IOException("The disc image could not be opened. Choose a readable local copy.", e);
        } finally {
            synchronized (this) {
                openDisc = null;
            }
        }
    }

    private synchronized void finishImport(File pending, File disc) throws IOException {
        checkImport();
        Files.move(pending.toPath(), disc.toPath(), StandardCopyOption.ATOMIC_MOVE,
            StandardCopyOption.REPLACE_EXISTING);
        importing = false;
    }

    private final class DiscOutput {
        private final OutputStream contents;
        private final String title;
        private final MessageDigest sha1 = MessageDigest.getInstance("SHA-1");
        private long total;
        private int displayed;

        DiscOutput(OutputStream contents, String title) throws java.security.NoSuchAlgorithmException {
            this.contents = contents;
            this.title = title;
        }

        void write(byte[] buffer, int length) throws IOException {
            checkImport();
            total += length;
            if (total > ISO_SIZE) throw new IOException("Choose a complete Sonic Riders disc image (1.46 GB as ISO).");
            contents.write(buffer, 0, length);
            sha1.update(buffer, 0, length);
            int percent = 1 + (int)(total * 11 / ISO_SIZE);
            if (percent != displayed) {
                displayed = percent;
                update(percent, title);
            }
        }

        void verify(boolean compressed) throws IOException {
            StringBuilder digest = new StringBuilder();
            for (byte part : sha1.digest()) digest.append(String.format(Locale.ROOT, "%02x", part & 0xff));
            if (total == ISO_SIZE && ISO_SHA1.contentEquals(digest)) return;
            throw new IOException(compressed
                ? "The converted image does not match Sonic Riders USA revision 0. Choose a clean dump. If you use Dolphin, leave Remove Junk Data off."
                : "This file is not the clean USA revision 0 ISO. Choose a different disc image.");
        }
    }

    private void copyDisc(InputStream input, DiscOutput output) throws IOException {
        byte[] buffer = new byte[1 << 20];
        int length;
        while ((length = input.read(buffer)) != -1) output.write(buffer, length);
    }

    private void convertDisc(AssetFileDescriptor document, FileChannel channel, InputStream input,
                             File staged, DiscOutput output) throws IOException, InterruptedException {
        long start = document.getStartOffset();
        long size;
        try {
            channel.position(); // Probe seeking without disturbing the buffered stream used for a fallback.
            long declared = document.getDeclaredLength();
            size = declared >= 0 ? declared : channel.size() - start;
        } catch (IOException e) {
            size = 0; // A provider may supply a pipe instead of a seekable file.
        }
        if (size > 0) {
            decodeDisc(channel, start, size, output);
            return;
        }

        long available = gameData().getUsableSpace() - IMPORT_SPACE;
        long declared = document.getDeclaredLength();
        String storageError = "This file provider needs a temporary copy of the compressed image. Free more space or pick the image from local storage.";
        if (available <= 0 || declared > available) throw new IOException(storageError);
        update(1, "Reading the compressed disc image");
        long total = 0;
        try (var copy = Files.newOutputStream(staged.toPath())) {
            byte[] buffer = new byte[1 << 20];
            int length;
            while ((length = input.read(buffer)) != -1) {
                checkImport();
                total += length;
                if (total > available) throw new IOException(storageError);
                copy.write(buffer, 0, length);
            }
        }
        if (gameData().getUsableSpace() < IMPORT_SPACE) throw new IOException(storageError);
        try (var copy = new FileInputStream(staged)) {
            decodeDisc(copy.getChannel(), 0, total, output);
        }
    }

    private void decodeDisc(FileChannel source, long start, long size, DiscOutput output)
            throws IOException, InterruptedException {
        ProcessBuilder command = pythonCommand("convert_disc.py",
            new File(tools, "tool_libs/libzstd.so.1").getPath(), Long.toString(size), Long.toString(ISO_SIZE));
        command.redirectError(new File("/dev/null"));
        Process process;
        synchronized (this) {
            checkImport();
            process = command.start();
            converter = process;
        }
        try (var replies = new DataInputStream(new BufferedInputStream(process.getInputStream()));
             var requests = new BufferedOutputStream(process.getOutputStream())) {
            byte[] buffer = new byte[1 << 20];
            while (true) {
                checkImport();
                switch (replies.read()) {
                    case 'R': {
                        long offset = replies.readLong();
                        int length = replies.readInt();
                        if (offset < 0 || length < 0 || offset > size - length)
                            throw new IOException("The compressed disc image contains an invalid data range.");
                        while (length > 0) {
                            checkImport();
                            int amount = source.read(ByteBuffer.wrap(buffer, 0, Math.min(length, buffer.length)),
                                start + offset);
                            if (amount <= 0) throw new EOFException();
                            requests.write(buffer, 0, amount);
                            length -= amount;
                            offset += amount;
                        }
                        requests.flush();
                        break;
                    }
                    case 'W': {
                        int length = replies.readInt();
                        if (length <= 0 || length > buffer.length)
                            throw new IOException("The disc converter returned an invalid block.");
                        replies.readFully(buffer, 0, length);
                        output.write(buffer, length);
                        break;
                    }
                    case 'E': {
                        int length = replies.readInt();
                        if (length <= 0 || length > 256)
                            throw new IOException("The disc converter returned an invalid error.");
                        replies.readFully(buffer, 0, length);
                        throw new IOException("Could not convert this RVZ/WIA: "
                            + new String(buffer, 0, length, StandardCharsets.UTF_8)
                            + ". Choose a complete, lossless GameCube disc image.");
                    }
                    case 'D':
                        if (process.waitFor() == 0) return;
                        throw new IOException("The disc converter stopped. Try again with a local disc image.");
                    default:
                        throw new IOException("The disc converter stopped. Try again with a local disc image.");
                }
            }
        } finally {
            process.destroyForcibly();
            synchronized (this) {
                converter = null;
            }
        }
    }

    private File pendingIso() {
        return new File(iso().getParentFile(), "import.pending");
    }

    private File pendingSource() {
        return new File(iso().getParentFile(), "import.source.pending");
    }

    private void prepareTools() throws IOException {
        File marker = new File(tools, "tools-ready");
        if (marker.isFile() && new String(Files.readAllBytes(marker.toPath()), StandardCharsets.US_ASCII)
            .equals(bundleKey)) return;
        if (tools.exists()) {
            Files.walkFileTree(tools.toPath(), new SimpleFileVisitor<Path>() {
                @Override
                public FileVisitResult visitFile(Path file, BasicFileAttributes attrs) throws IOException {
                    Files.delete(file);
                    return FileVisitResult.CONTINUE;
                }

                @Override
                public FileVisitResult postVisitDirectory(Path directory, IOException error) throws IOException {
                    if (error != null) throw error;
                    Files.delete(directory);
                    return FileVisitResult.CONTINUE;
                }
            });
        }
        Files.createDirectories(tools.toPath());
        try (ZipInputStream archive = new ZipInputStream(context.getAssets().open("standalone-tools.zip"))) {
            ZipEntry entry;
            while ((entry = archive.getNextEntry()) != null) {
                var destination = tools.toPath().resolve(entry.getName()).normalize();
                if (!destination.startsWith(tools.toPath())) throw new IOException("Invalid build tool archive.");
                Files.createDirectories(destination.getParent());
                Files.copy(archive, destination, StandardCopyOption.REPLACE_EXISTING);
                if ((entry.getName().startsWith("tool_libs/") || entry.getName().startsWith("python/dynload/"))
                    && !destination.toFile().setReadOnly()) throw new IOException("Could not prepare a build library.");
            }
        }
        var pending = new File(tools, "tools-ready.pending").toPath();
        Files.write(pending, bundleKey.getBytes(StandardCharsets.US_ASCII));
        Files.move(pending, marker.toPath(), StandardCopyOption.ATOMIC_MOVE);
    }

    private ProcessBuilder pythonCommand(String script, String... arguments) {
        String libs = context.getApplicationInfo().nativeLibraryDir;
        String[] argv = new String[2 + arguments.length];
        argv[0] = libs + "/libsr_python.so";
        argv[1] = new File(tools, script).getPath();
        System.arraycopy(arguments, 0, argv, 2, arguments.length);
        ProcessBuilder command = new ProcessBuilder(argv);
        var env = command.environment();
        env.put("LD_LIBRARY_PATH", new File(tools, "tool_libs").getPath() + ":" + libs);
        env.put("PYTHONHOME", new File(tools, "python").getPath());
        env.put("PYTHONPATH", new File(tools, "python/stdlib.zip") + ":" + new File(tools, "python/dynload"));
        env.put("PYTHONDONTWRITEBYTECODE", "1");
        env.put("PYTHONNOUSERSITE", "1");
        env.put("TMPDIR", tools.getPath());
        return command;
    }

    private void buildGame() throws IOException, InterruptedException {
        String libs = context.getApplicationInfo().nativeLibraryDir;
        ProcessBuilder command = pythonCommand("build_on_phone.py", tools.getPath(), libs, iso().getPath(), output.getPath());
        command.redirectErrorStream(true);
        update(17, "Starting the game build");
        Process process = command.start();
        String failure = "";
        try (var stream = new BufferedReader(new InputStreamReader(process.getInputStream()))) {
            String line;
            while ((line = stream.readLine()) != null) {
                String[] event = line.split("\\|", 2);
                if (event.length != 2) continue;
                if (event[0].equals("FAIL")) {
                    failure = event[1];
                } else if (event[0].matches("[0-9]{1,3}")) {
                    update(Integer.parseInt(event[0]), event[1]);
                }
            }
        }
        int exit = process.waitFor();
        if (exit != 0) {
            // Compiler stderr can contain snippets of generated code. The shareable report stays stage-only.
            if (!failure.matches("[\\p{L}\\p{N} .:_()-]{1,140}")) failure = progress.title + " (status " + exit + ")";
            throw new IOException("The game build stopped. Try again.\nDetails: " + failure);
        }
    }

    /* ---- Silver and Blaze (v0.16.0): built on this phone from the player's own Sonic Riders: Zero Gravity disc
     * image. add_characters_on_phone.py reads the image with the packaged disc tool and runs the builder the PC
     * launcher runs; characters/, gear/ and voices/ land next to the saves. The picked document is copied into app
     * storage first (the disc tool needs a file); the copy is deleted as soon as it has been read. */
    private static final long CHARACTERS_WORK = 4L * 1024 * 1024 * 1024 + 512L * 1024 * 1024;
    private volatile boolean addingCharacters;

    boolean addingCharacters() { return addingCharacters; }

    boolean hasCharacters() {
        return new File(gameData(), "characters/Silver/body.pack").isFile()
            && new File(gameData(), "characters/Blaze/body.pack").isFile();
    }

    /** The result of the last run, handed out once: "" none, "ok", or why it stopped. */
    String takeCharactersResult() {
        String result = preferences.getString("charactersResult", "");
        if (!result.isEmpty()) preferences.edit().remove("charactersResult").apply();
        return result;
    }

    private File charactersImage() { return new File(gameData(), "zero-gravity.import"); }

    /** source: the picked document. inPlace (tests): a file already in this app's own folder, used as it is. */
    synchronized void startCharacters(Uri source, File inPlace) {
        if (progress != null) return;
        importCancelled = false;
        importing = source != null;
        addingCharacters = true;
        progress = new Progress(0, "Getting ready", SystemClock.elapsedRealtime());
        new Thread(() -> addCharacters(source, inPlace), "riders-characters").start();
    }

    private void addCharacters(Uri source, File inPlace) {
        String result = "ok";
        File image = inPlace != null ? inPlace : charactersImage();
        try {
            if (!hasIso()) throw new IOException("Set up the game first: its own disc image is needed too.");
            if (source != null) {
                update(1, "Copying your Zero Gravity disc image");
                try (var document = openDisc(source)) {
                    if (document == null) throw new IOException("The selected file could not be opened. Choose a local copy.");
                    long size = document.getLength();
                    long need = (size > 0 ? size : 4700L * 1024 * 1024) + CHARACTERS_WORK;
                    if (gameData().getUsableSpace() < need)
                        throw new IOException(String.format(Locale.ROOT,
                            "Free about %d GB and try again. The space is given back when it is done.", (need >> 30) + 1));
                    try (var input = document.createInputStream();
                         var output = new BufferedOutputStream(Files.newOutputStream(image.toPath()), 1 << 20)) {
                        byte[] buffer = new byte[1 << 20];
                        long done = 0;
                        for (int n; (n = input.read(buffer)) > 0; ) {
                            checkImport();
                            output.write(buffer, 0, n);
                            done += n;
                            if (size > 0) update(1 + (int) (27 * done / size), "Copying your Zero Gravity disc image");
                        }
                    }
                }
            } else if (gameData().getUsableSpace() < CHARACTERS_WORK) {
                throw new IOException("Free about 5 GB and try again. The space is given back when it is done.");
            }
            importing = false;
            update(28, "Getting the build tools ready");
            prepareTools();
            String libs = context.getApplicationInfo().nativeLibraryDir;
            ProcessBuilder command = inPlace != null
                ? pythonCommand("add_characters_on_phone.py", tools.getPath(), libs, image.getPath(), iso().getPath(),
                    gameData().getPath(), "keep")
                : pythonCommand("add_characters_on_phone.py", tools.getPath(), libs, image.getPath(), iso().getPath(),
                    gameData().getPath());
            command.redirectErrorStream(true);
            Process process = command.start();
            String failure = "";
            try (var stream = new BufferedReader(new InputStreamReader(process.getInputStream()))) {
                String line;
                while ((line = stream.readLine()) != null) {
                    String[] event = line.split("\\|", 2);
                    if (event.length != 2) continue;
                    if (event[0].equals("FAIL")) failure = event[1];
                    else if (event[0].matches("[0-9]{1,3}")) update(Integer.parseInt(event[0]), event[1]);
                }
            }
            if (process.waitFor() != 0 || !hasCharacters())
                throw new IOException(failure.matches("[\\p{L}\\p{N} .:_()-]{1,140}") ? failure + "."
                    : "Silver and Blaze could not be built. Try again.");
        } catch (Exception e) {
            String message = e.getMessage();
            result = importCancelled ? "Cancelled."
                : message == null ? "Adding Silver and Blaze stopped. Try again."
                : message.contains("ENOSPC") || message.contains("No space left on device")
                    ? "The phone ran out of storage. Free space and try again." : message;
        } finally {
            if (inPlace == null) image.delete();
            importing = false;
            addingCharacters = false;
            preferences.edit().putString("charactersResult", result).commit();
            progress = null;
        }
    }

    String diagnostics() {
        File prepared = prepared();
        String report = "";
        if (prepared != null) {
            try {
                report = "\n\n" + new String(Files.readAllBytes(new File(prepared, "report.txt").toPath()),
                    StandardCharsets.UTF_8);
            } catch (IOException ignored) {
                report = "\n\nBuild metrics unavailable.";
            }
        }
        long elapsed = preferences.getLong("elapsed", -1);
        return "Sonic Riders · " + version
            + "\n" + Build.MODEL + " · Android " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + ")"
            + "\n" + Os.sysconf(OsConstants._SC_PAGESIZE) + "-byte pages · "
            + (context.getFilesDir().getUsableSpace() / (1024 * 1024)) + " MiB free"
            + "\nPrepared data: " + (prepared == null ? "needs setup" : "compatible; reuse")
            + (elapsed < 0 ? "" : "\nLast installation: " + elapsed + " s including import and tool setup")
            + (error().isEmpty() ? "" : "\n\n" + error()) + report;
    }
}
