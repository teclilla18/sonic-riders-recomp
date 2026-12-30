package net.srnative.sonicriders.standalone;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.util.Locale;

public final class SetupActivity extends Activity {
    private static final int PICK_ISO = 1;
    private static final int PICK_ZERO_GRAVITY = 2;
    private static final String RELEASES = "https://github.com/teclilla18/sonic-riders-recomp/releases";
    private static final int BACKGROUND = 0xff040a17;
    private static final int PANEL = 0xff101e31;
    private static final int BORDER = 0xff25405a;
    private static final int INK = 0xffe9f4ff;
    private static final int MUTED = 0xff9fb5cf;
    private static final int CYAN = 0xff3fe3ff;
    private static final int GOLD = 0xffffd23f;

    private final Handler timer = new Handler(Looper.getMainLooper());
    private final Runnable refresh = new Runnable() {
        @Override
        public void run() {
            boolean wasInstalling = installer.progress() != null || Updater.get(SetupActivity.this).step() != Updater.Step.IDLE;
            render();
            updating();
            if (wasInstalling || installer.progress() != null) timer.postDelayed(this, updateScreen.getVisibility() == View.VISIBLE ? 100 : 300);
        }
    };
    private Installer installer;
    private TextView state, title, description, elapsed;
    private ProgressBar bar;
    private Button primary, cancelImport, characters;
    private UpdateScreen updateScreen;
    private long askedSince;  // back on this page with Android's question open
    private AlertDialog permission;
    private boolean inSettings;  // the player went to Android's page to allow this app to install its updates
    private boolean building, looked;  // building: the game for a new version, by itself, behind the logo screen; it starts when it is ready

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        try {
            installer = Installer.get(this);
        } catch (IllegalStateException error) {
            new AlertDialog.Builder(this).setTitle("Could not open Sonic Riders")
                .setMessage(error.getMessage()).setPositiveButton("Close", (d, w) -> finish()).show();
            return;
        }
        installer.setQaStorageLimit(getIntent().getStringExtra("qa_storage_limit"));
        buildLayout();
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        if (installer != null) installer.setQaStorageLimit(intent.getStringExtra("qa_storage_limit"));
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (!inSettings) return;
        inSettings = false;
        if (getPackageManager().canRequestPackageInstalls()) Updater.get(this).permitted(installer.versionName(), installer.arm32());
        else Updater.get(this).giveUp();
        timer.removeCallbacks(refresh);
        timer.post(refresh);
    }

    @Override
    protected void onStart() {
        super.onStart();
        if (installer == null) return;
        Updater.get(this).page = true;
        // a new version that was just installed: its game is built at once, then it starts
        if (Updater.get(this).automatic() && installer.progress() == null && installer.prepared() == null && installer.mayBuildUpdate()) {
            building = true;
            installer.start(null);
        } else if (!looked && installer.progress() == null) {
            looked = true;
            Updater.get(this).look(installer.versionName(), installer.arm32(), false);
        }
        timer.removeCallbacks(refresh);
        timer.post(refresh);
    }

    @Override
    protected void onStop() {
        Updater.get(this).page = false;
        timer.removeCallbacks(refresh);
        super.onStop();
    }

    private void buildLayout() {
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setBackground(new GradientDrawable(GradientDrawable.Orientation.TL_BR,
            new int[] {BACKGROUND, 0xff0b2035, BACKGROUND}));
        var pages = new android.widget.FrameLayout(this);
        pages.addView(scroll);
        updateScreen = new UpdateScreen(this);
        updateScreen.setVisibility(View.GONE);
        pages.addView(updateScreen);
        setContentView(pages);
        scroll.setOnApplyWindowInsetsListener((view, insets) -> {
            var bars = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            view.setPadding(bars.left, bars.top, bars.right, bars.bottom);
            return insets;
        });
        LinearLayout page = column();
        page.setPadding(dp(22), dp(36), dp(22), dp(26));
        scroll.addView(page);

        LinearLayout brand = new LinearLayout(this);
        brand.setGravity(Gravity.CENTER_VERTICAL);
        ImageView icon = new ImageView(this);
        icon.setImageDrawable(getApplicationInfo().loadIcon(getPackageManager()));
        brand.addView(icon, new LinearLayout.LayoutParams(dp(62), dp(62)));
        LinearLayout identity = column();
        identity.setPadding(dp(12), 0, 0, 0);
        TextView name = text(32, INK, true);
        name.setText("Sonic Riders");
        identity.addView(name);
        TextView platform = text(14, MUTED, false);
        platform.setText("Standalone Android installer");
        identity.addView(platform);
        brand.addView(identity);
        page.addView(brand);

        LinearLayout card = column();
        card.setBackground(shape(PANEL, BORDER, 22));
        card.setPadding(dp(20), dp(21), dp(20), dp(20));
        add(page, card, 28);
        state = text(13, CYAN, true);
        card.addView(state);
        title = text(25, INK, true);
        title.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        add(card, title, 8);
        description = text(16, MUTED, false);
        description.setLineSpacing(dp(2), 1);
        add(card, description, 8);
        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bar.setProgressTintList(ColorStateList.valueOf(CYAN));
        bar.setProgressBackgroundTintList(ColorStateList.valueOf(BORDER));
        bar.setMax(100);
        bar.setContentDescription("Installation progress");
        add(card, bar, 14);
        elapsed = text(14, MUTED, false);
        add(card, elapsed, 4);
        primary = button("", true);
        primary.setOnClickListener(view -> primaryAction());
        add(card, primary, 20);
        cancelImport = button("Cancel import", false);
        cancelImport.setOnClickListener(view -> {
            installer.cancelImport();
            render();
        });
        add(card, cancelImport, 12);

        LinearLayout actions = new LinearLayout(this);
        Button diagnostics = button("Diagnostics", false);
        diagnostics.setOnClickListener(view -> showDiagnostics());
        Button updates = button("Updates", false);
        updates.setOnClickListener(view -> showUpdates());
        actions.addView(diagnostics, new LinearLayout.LayoutParams(0, dp(52), 1));
        var second = new LinearLayout.LayoutParams(0, dp(52), 1);
        second.leftMargin = dp(10);
        actions.addView(updates, second);
        add(page, actions, 14);
        // your own songs (MusicActivity, shared with the PC-assisted app): the game's music folder cannot be
        // reached with a phone file manager, so songs are added here with Android's file picker
        Button music = button("Custom Music", false);
        music.setOnClickListener(view -> startActivity(new Intent(this, net.srnative.sonicriders.MusicActivity.class)));
        add(page, music, 10);
        // Import save (user, 2026-12-11): a downloaded save (e.g. 100%) goes into the game's saves/import folder and
        // onto the memory card when Play starts the game (SaveImportActivity, runtime/src/save_import.c)
        Button importSave = button("Import save", false);
        importSave.setOnClickListener(view -> startActivity(new Intent(this, net.srnative.sonicriders.SaveImportActivity.class)));
        add(page, importSave, 10);
        // Silver and Blaze (v0.16.0): built on this phone from the player's own Sonic Riders: Zero Gravity disc image
        // (Installer.startCharacters), at any time after the game is set up
        characters = button("Add Silver and Blaze", false);
        characters.setOnClickListener(view -> charactersAction());
        add(page, characters, 10);
        render();
        // tests: `am start ... --es zg_test <name>` builds from a file of that name already in this app's own folder,
        // in place; with `--ez zg_copy true` the file goes the way a picked document does (copied first)
        String test = getIntent().getStringExtra("zg_test");
        if (test != null && test.matches("[A-Za-z0-9._-]{1,64}")) {
            java.io.File image = new java.io.File(installer.gameData(), test);
            if (image.isFile()) {
                if (getIntent().getBooleanExtra("zg_copy", false)) installer.startCharacters(Uri.fromFile(image), null);
                else installer.startCharacters(null, image);
                timer.removeCallbacks(refresh);
                timer.post(refresh);
            }
        }
    }

    /** the logo screen: an update being downloaded and installed, then the build of its game */
    private void updating() {
        Updater updater = Updater.get(this);
        Installer.Progress progress = installer.progress();
        if (building && progress == null) {
            building = false;
            if (installer.prepared() != null && installer.error().isEmpty()) {
                startActivity(new Intent(this, GameActivity.class));  // the page is seen again when the game is closed
            }
            render();
        }
        if (updater.step() == Updater.Step.PERMISSION && permission == null && !inSettings) {
            permission = new AlertDialog.Builder(this).setTitle("New version " + updater.tag())
                .setMessage("Sonic Riders can install its updates by itself. Your phone needs your OK for that, only this once.\n\n"
                    + "Tap Allow, turn the switch on, then go back. Your disc, saves, settings and mods stay.")
                .setNegativeButton("Not now", (dialog, which) -> updater.giveUp())
                .setPositiveButton("Allow", (dialog, which) -> {
                    inSettings = true;
                    try {
                        startActivity(new Intent(android.provider.Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + getPackageName())));
                    } catch (android.content.ActivityNotFoundException error) {
                        inSettings = false;
                        updater.giveUp();
                    }
                })
                .setOnCancelListener(dialog -> updater.giveUp())
                .setOnDismissListener(dialog -> permission = null)
                .show();
        }
        Intent question = updater.takeQuestion();
        if (question != null) startActivity(question);
        // the question was left without an answer: the page comes back
        if (updater.step() != Updater.Step.ASKING || !hasWindowFocus()) askedSince = 0;
        else if (askedSince == 0) askedSince = android.os.SystemClock.uptimeMillis();
        else if (android.os.SystemClock.uptimeMillis() - askedSince > 20000) updater.giveUp();
        boolean show = updater.working() || building;
        if (show && updateScreen.getVisibility() != View.VISIBLE) {
            updateScreen.setVisibility(View.VISIBLE);
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            getWindow().getInsetsController().hide(WindowInsets.Type.systemBars());
        } else if (!show && updateScreen.getVisibility() == View.VISIBLE) {
            updateScreen.setVisibility(View.GONE);
            getWindow().getInsetsController().show(WindowInsets.Type.systemBars());
        }
        if (building) {
            int percent = Math.max(0, progress.percent - 14) * 100 / 86;  // Installer counts the disc import as the first 14
            updateScreen.show("Building the new version", percent / 100f, percent + "%");
        }
        else switch (updater.step()) {
            case DOWNLOADING: {
                long all = Math.max(1, updater.total());
                updateScreen.show("Downloading", (float) updater.got() / all, String.format(Locale.ROOT, "%.1f of %.1f MB   %d%%",
                    updater.got() / 1048576.0, all / 1048576.0, Math.min(100, updater.got() * 100 / all)));
                break;
            }
            case ASKING: updateScreen.show("Tap Install or Update, then open the app again", 1, ""); break;
            // Android closes the app for this and does not let it open itself again (Android 10 and later)
            default: updateScreen.show("Installing. When the app closes, open it again", 1, "");
        }
        String problem = updater.takeProblem();
        if (!problem.isEmpty()) Toast.makeText(this, problem, Toast.LENGTH_LONG).show();
    }

    private void render() {
        Installer.Progress progress = installer.progress();
        boolean active = progress != null;
        if (active) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        else getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        bar.setVisibility(active ? View.VISIBLE : View.GONE);
        elapsed.setVisibility(active ? View.VISIBLE : View.GONE);
        primary.setVisibility(active ? View.GONE : View.VISIBLE);
        boolean importing = active && installer.canCancelImport();
        cancelImport.setVisibility(importing ? View.VISIBLE : View.GONE);
        setText(characters, installer.hasCharacters() ? "Build Silver and Blaze again" : "Add Silver and Blaze");
        characters.setEnabled(!active);
        if (active && installer.addingCharacters()) {
            display("ADDING RACERS", progress.title, importing
                ? "Keep Sonic Riders open while your phone copies the disc image."
                : "Keep Sonic Riders open while your phone builds Silver and Blaze.", "");
            bar.setProgress(progress.percent);
            long seconds = (SystemClock.elapsedRealtime() - progress.start) / 1000;
            setText(elapsed, String.format(Locale.ROOT, "%d%%   ·   %d:%02d elapsed",
                progress.percent, seconds / 60, seconds % 60));
            return;
        }
        if (!active) {
            String result = installer.takeCharactersResult();
            if (result.equals("ok")) {
                new AlertDialog.Builder(this).setTitle("Silver and Blaze are in")
                    .setMessage("They are on the third row of Player Entry. Online they can be picked in rooms where every player has them.")
                    .setPositiveButton("OK", null).show();
            } else if (!result.isEmpty()) {
                new AlertDialog.Builder(this).setTitle("Silver and Blaze were not added")
                    .setMessage(result).setPositiveButton("OK", null).show();
            }
        }
        if (active) {
            display("INSTALLING", progress.title, importing
                ? "Keep Sonic Riders open while your phone imports the disc."
                : "Keep Sonic Riders open while your phone prepares the game.", "");
            bar.setProgress(progress.percent);
            long seconds = (SystemClock.elapsedRealtime() - progress.start) / 1000;
            setText(elapsed, String.format(Locale.ROOT, "%d%%   ·   %d:%02d elapsed",
                progress.percent, seconds / 60, seconds % 60));
            return;
        }
        String compatibility = installer.compatibility();
        if (!compatibility.isEmpty()) {
            display("DEVICE CHECK", "This device is unsupported", compatibility, "");
            primary.setVisibility(View.GONE);
        } else if (installer.prepared() != null) {
            display("INSTALLED", "Ready to play", "Your game is ready. Your disc, saves, settings and mods stay on this phone.", "PLAY");
        } else if (!installer.error().isEmpty()) {
            display("SETUP STOPPED", "Installation needs attention", installer.error(),
                installer.hasIso() ? "Try again" : "Choose disc image");
        } else if (installer.interrupted()) {
            display("SETUP INTERRUPTED", "Continue installation",
                installer.hasIso() ? "Your verified disc is safe. Continue to rebuild the game."
                    : "Choose your disc image again to restart the interrupted import.",
                installer.hasIso() ? "Continue" : "Choose disc image");
        } else if (installer.needsUpdateBuild()) {
            display("UPDATE READY", "Prepare this version", "This update needs a new game build. Your disc, saves, settings and mods will stay in place.", "Build update");
        } else if (installer.hasIso()) {
            display("DISC READY", "Build Sonic Riders", "Your verified disc is on this phone. The build takes a few minutes.", "Build game");
        } else {
            display("FIRST-TIME SETUP", "Choose your disc image",
                "Select your own Sonic Riders GameCube disc image (USA, revision 0) in ISO, RVZ or WIA format. Keep about 2 GB free for setup. The build runs offline on this phone.",
                "Choose disc image");
        }
    }

    private void display(String label, String heading, String body, String action) {
        setText(state, label);
        state.setTextColor(label.contains("STOPPED") || label.contains("INTERRUPTED") ? GOLD : CYAN);
        setText(title, heading);
        setText(description, body);
        setText(primary, action);
    }

    private static void setText(TextView view, String text) {
        if (!text.contentEquals(view.getText())) view.setText(text);
    }

    private void primaryAction() {
        if (installer.prepared() != null) {
            startActivity(new Intent(this, GameActivity.class));
            return;
        }
        String space = installer.spaceCheck(!installer.hasIso());
        if (!space.isEmpty()) {
            new AlertDialog.Builder(this).setTitle("More storage needed").setMessage(space)
                .setPositiveButton("OK", null).show();
        } else if (installer.hasIso()) {
            startInstall(null);
        } else {
            Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
            try {
                startActivityForResult(picker, PICK_ISO);
            } catch (ActivityNotFoundException exception) {
                new AlertDialog.Builder(this).setTitle("File picker is unavailable")
                    .setMessage("Use a device with the Android system Files picker.").setPositiveButton("OK", null).show();
            }
        }
    }

    @Override
    protected void onActivityResult(int code, int result, Intent data) {
        super.onActivityResult(code, result, data);
        if (code == PICK_ISO && result == RESULT_OK && data != null && data.getData() != null)
            startInstall(data.getData());
        if (code == PICK_ZERO_GRAVITY && result == RESULT_OK && data != null && data.getData() != null) {
            installer.startCharacters(data.getData(), null);
            timer.removeCallbacks(refresh);
            timer.post(refresh);
        }
    }

    private void charactersAction() {
        if (installer.progress() != null) return;
        if (installer.prepared() == null) {
            new AlertDialog.Builder(this).setTitle("Set up the game first")
                .setMessage("Silver and Blaze are added to a game that is ready to play.").setPositiveButton("OK", null).show();
            return;
        }
        new AlertDialog.Builder(this).setTitle("Add Silver and Blaze")
            .setMessage("They are built on this phone from your own Sonic Riders: Zero Gravity disc image "
                + "(Wii, North American version; ISO, WBFS, RVZ and other usual formats).\n\n"
                + "Keep about 9 GB free for a few minutes. The space is given back when it is done, and your disc "
                + "image is only read.")
            .setNegativeButton("Cancel", null)
            .setPositiveButton("Choose disc image", (dialog, which) -> {
                Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT)
                    .addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
                try {
                    startActivityForResult(picker, PICK_ZERO_GRAVITY);
                } catch (ActivityNotFoundException exception) {
                    new AlertDialog.Builder(this).setTitle("File picker is unavailable")
                        .setMessage("Use a device with the Android system Files picker.").setPositiveButton("OK", null).show();
                }
            }).show();
    }

    private void startInstall(Uri source) {
        installer.start(source);
        timer.removeCallbacks(refresh);
        timer.post(refresh);
    }

    private void showDiagnostics() {
        String report = installer.diagnostics();
        AlertDialog.Builder dialog = new AlertDialog.Builder(this).setTitle("Build diagnostics")
            .setMessage(report).setNeutralButton("Close", null)
            .setPositiveButton("Copy report", (d, w) -> {
                getSystemService(ClipboardManager.class).setPrimaryClip(ClipData.newPlainText("Sonic Riders", report));
                Toast.makeText(this, "Report copied", Toast.LENGTH_SHORT).show();
            });
        if (installer.prepared() != null && installer.progress() == null) {
            dialog.setNegativeButton("Repair build", (d, w) -> new AlertDialog.Builder(this)
                .setTitle("Rebuild the game?")
                .setMessage("This prepares the game again from your verified disc. Your saves, settings and mods will stay in place.")
                .setNegativeButton("Cancel", null).setPositiveButton("Rebuild", (confirm, which) -> {
                    installer.repair();
                    primaryAction();
                }).show());
        }
        dialog.show();
    }

    private void showUpdates() {
        new AlertDialog.Builder(this).setTitle("Sonic Riders updates")
            .setMessage("You have " + installer.version + ".\n\nNew versions " + (Updater.get(this).automatic()
                ? "are downloaded and installed by themselves when you open the app on Wi-Fi. Your disc, saves, settings and mods stay."
                : "are not installed by themselves. Press Look now to get one."))
            .setNegativeButton(Updater.get(this).automatic() ? "Turn off" : "Turn on", (dialog, which) -> {
                Updater.get(this).setAutomatic(!Updater.get(this).automatic());
                showUpdates();
            })
            .setNeutralButton("Look now", (dialog, which) -> {
                Updater.get(this).look(installer.versionName(), installer.arm32(), true);
                timer.removeCallbacks(refresh);
                timer.post(refresh);
            }).setPositiveButton("Open releases", (dialog, which) -> {
                try {
                    startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(RELEASES)));
                } catch (ActivityNotFoundException exception) {
                    Toast.makeText(this, "Open the Sonic Riders GitHub Releases page in a browser.", Toast.LENGTH_LONG).show();
                }
            }).show();
    }

    private LinearLayout column() {
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        return layout;
    }

    private TextView text(int size, int color, boolean bold) {
        TextView text = new TextView(this);
        text.setTextSize(size);
        text.setTextColor(color);
        if (bold) text.setTypeface(Typeface.create("sans-serif", Typeface.BOLD));
        return text;
    }

    private Button button(String value, boolean main) {
        Button button = new Button(this);
        button.setText(value);
        button.setTextColor(main ? BACKGROUND : INK);
        button.setTextSize(main ? 18 : 15);
        button.setAllCaps(false);
        button.setTypeface(Typeface.DEFAULT_BOLD);
        button.setMinHeight(dp(main ? 56 : 48));
        button.setBackgroundTintList(null);
        button.setBackground(new RippleDrawable(ColorStateList.valueOf(0x484b7090),
            shape(main ? CYAN : PANEL, main ? CYAN : BORDER, 14), null));
        return button;
    }

    private GradientDrawable shape(int fill, int stroke, int corner) {
        GradientDrawable shape = new GradientDrawable();
        shape.setCornerRadius(dp(corner));
        shape.setColor(fill);
        shape.setStroke(dp(1), stroke);
        return shape;
    }

    private void add(LinearLayout parent, View child, int gap) {
        var params = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(gap);
        parent.addView(child, params);
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
