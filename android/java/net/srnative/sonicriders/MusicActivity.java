// Custom Music on the phone: add your own songs to a stage or a menu without a PC.
//
// The game reads songs from <app files>/mods/My Music/music/<stage or menu>/ (runtime/src/music.c), a folder phone
// file managers cannot reach on current Android versions. This screen lists the stages and menus, opens Android's
// own file picker for one of them and copies the chosen songs in. How often each song plays is chosen in the game's
// menu > Music. Opened from the game (SonicRidersActivity.openMusic) and from the No-PC app's start screen.
// Plain Android views, no resources, so both apps can ship it unchanged.
package net.srnative.sonicriders;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

public class MusicActivity extends Activity {
    // the categories of music.c, in its order: 16 stages, then the menus
    static final String[] NAMES = {
        "Metal City", "Splash Canyon", "Egg Factory", "Green Cave", "Sand Ruins", "Babylon Garden", "Digital Dimension",
        "Sega Carnival", "Night Chase", "Red Canyon", "Ice Factory", "White Cave", "Dark Desert", "Sky Road",
        "Babylon Guardian", "Sega Illusion", "Title screen", "Main menu", "Results"};
    static final int STAGES = 16;
    static final String[] EXTENSIONS = {".mp3", ".ogg", ".flac", ".wav", ".adx"};
    private static final int PICK = 71;
    private static final int NIGHT = 0xFF0E1222, PANEL = 0xFF161B30, PANEL2 = 0xFF1E2440, LINE = 0xFF2A3150,
                             INK = 0xFFE8EAF3, INK2 = 0xFFA9AEC4, INK3 = 0xFF6F7593, GOLD = 0xFFE3A82B, GOLD_INK = 0xFF1A1405;

    private int open = -1;  // the stage or menu shown, -1 the list
    private String message = "";
    private boolean added;

    /** the folder of a stage or menu inside the player's own pack */
    static File folder(File files, int cat) {
        String name = cat < STAGES ? String.format(Locale.ROOT, "%02d %s", cat + 1, NAMES[cat]) : NAMES[cat];
        return new File(files, "mods/My Music/music/" + name);
    }

    static boolean isSong(String name) {
        String n = name.toLowerCase(Locale.ROOT);
        for (String e : EXTENSIONS) if (n.endsWith(e)) return true;
        return false;
    }

    /** the game opens files by plain names: other characters become "_" (as the PC launcher does) */
    static String plainName(String name) {
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < name.length(); i++) {
            char c = name.charAt(i);
            b.append(c < 32 || c > 126 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' ? '_' : c);
        }
        return b.toString();
    }

    private File files() {
        File f = getExternalFilesDir(null);  // where the game runs (SDL_AndroidGetExternalStoragePath)
        return f != null ? f : getFilesDir();
    }

    private List<File> songs(int cat) {
        List<File> out = new ArrayList<>();
        File[] all = folder(files(), cat).listFiles();
        if (all == null) return out;
        Arrays.sort(all);
        for (File f : all) if (f.isFile() && isSong(f.getName())) out.add(f);
        return out;
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (state != null) open = state.getInt("open", -1);
        show();
    }

    @Override
    protected void onSaveInstanceState(Bundle out) {
        super.onSaveInstanceState(out);
        out.putInt("open", open);
    }

    @Override
    public void onBackPressed() {
        if (open >= 0) {
            open = -1;
            message = "";
            show();
        } else
            super.onBackPressed();
    }

    private int dp(float v) { return Math.round(v * getResources().getDisplayMetrics().density); }

    private TextView text(String s, float sp, int color, boolean bold) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(sp);
        t.setTextColor(color);
        if (bold) t.setTypeface(Typeface.DEFAULT_BOLD);
        return t;
    }

    private GradientDrawable shape(int fill, int stroke, float radius) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(fill);
        g.setCornerRadius(dp(radius));
        if (stroke != 0) g.setStroke(dp(1), stroke);
        return g;
    }

    private Button button(String label, boolean gold) {
        Button b = new Button(this);
        b.setText(label);
        b.setAllCaps(false);
        b.setTextSize(16);
        b.setTextColor(gold ? GOLD_INK : INK);
        b.setBackground(shape(gold ? GOLD : PANEL2, gold ? 0 : LINE, 10));
        b.setPadding(dp(18), dp(10), dp(18), dp(10));
        return b;
    }

    private void show() {
        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setPadding(dp(20), dp(16), dp(20), dp(24));
        LinearLayout.LayoutParams wide = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        wide.topMargin = dp(8);
        if (open < 0) {
            page.addView(text("Music", 24, INK, true));
            page.addView(text("Your own songs for every stage and menu. Tap one to add songs.", 14, INK3, false));
            if (added) page.addView(text("New songs play after you close the game and start it again.", 14, GOLD, false), wide);
            for (int c = 0; c < NAMES.length; c++) {
                if (c == 0 || c == STAGES) {
                    TextView h = text(c == 0 ? "STAGES" : "MENUS", 12, INK3, true);
                    h.setLetterSpacing(0.14f);
                    h.setPadding(0, dp(14), 0, dp(2));
                    page.addView(h);
                }
                int n = songs(c).size();
                LinearLayout row = new LinearLayout(this);
                row.setOrientation(LinearLayout.HORIZONTAL);
                row.setGravity(Gravity.CENTER_VERTICAL);
                row.setBackground(shape(PANEL, LINE, 10));
                row.setPadding(dp(16), dp(14), dp(16), dp(14));
                TextView name = text(NAMES[c], 17, INK, false);
                row.addView(name, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
                row.addView(text(n == 0 ? "Add songs" : n == 1 ? "1 song" : n + " songs", 14, n == 0 ? INK3 : GOLD, false));
                final int cat = c;
                row.setOnClickListener(v -> { open = cat; message = ""; show(); });
                page.addView(row, wide);
            }
            page.addView(text("No songs are included. Add music you own or downloaded yourself.", 13, INK3, false), wide);
        } else {
            Button back = button("‹  All stages and menus", false);
            back.setOnClickListener(v -> onBackPressed());
            LinearLayout.LayoutParams wrap = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            page.addView(back, wrap);
            TextView eyebrow = text(open < STAGES ? "STAGE" : "MENU", 12, INK2, true);
            eyebrow.setLetterSpacing(0.14f);
            eyebrow.setPadding(0, dp(16), 0, 0);
            page.addView(eyebrow);
            page.addView(text(NAMES[open], 28, INK, true));
            Button add = button("Add songs…", true);
            add.setOnClickListener(v -> pick());
            page.addView(add, wide);
            page.addView(text("MP3 · OGG · FLAC · WAV · ADX. You can choose several at once.", 13, INK3, false), wide);
            if (!message.isEmpty()) page.addView(text(message, 15, GOLD, false), wide);
            List<File> list = songs(open);
            if (list.isEmpty()) page.addView(text("No songs here yet: the game's own music plays.", 15, INK2, false), wide);
            for (File f : list) {
                LinearLayout row = new LinearLayout(this);
                row.setOrientation(LinearLayout.HORIZONTAL);
                row.setGravity(Gravity.CENTER_VERTICAL);
                row.setBackground(shape(PANEL, LINE, 10));
                row.setPadding(dp(16), dp(8), dp(8), dp(8));
                row.addView(text(f.getName(), 16, INK, false), new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
                Button remove = button("Remove", false);
                remove.setTextSize(14);
                remove.setOnClickListener(v -> new AlertDialog.Builder(this).setTitle("Remove this song?").setMessage(f.getName())
                        .setNegativeButton("Keep", null).setPositiveButton("Remove", (d, w) -> {
                            remove(f);
                            message = "Removed " + f.getName() + ".";
                            show();
                        }).show());
                row.addView(remove);
                page.addView(row, wide);
            }
            page.addView(text("How often each song plays: open the game's menu and choose Music.", 13, INK3, false), wide);
        }
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(NIGHT);
        scroll.setFillViewport(true);
        scroll.addView(page);
        scroll.setSystemUiVisibility(View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
        getWindow().setStatusBarColor(Color.BLACK);
        setContentView(scroll);
    }

    private void remove(File song) {
        File[] made = new File(song.getParentFile(), ".converted").listFiles();  // the game's converted copies of it
        if (made != null)
            for (File m : made) if (m.getName().startsWith(song.getName() + ".")) m.delete();
        song.delete();
    }

    private void pick() {
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*")
                .putExtra(Intent.EXTRA_MIME_TYPES, new String[] {"audio/*", "application/ogg", "application/octet-stream"})
                .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        try {
            startActivityForResult(picker, PICK);
        } catch (RuntimeException e) {
            message = "This device has no file picker. Copy songs with a computer instead.";
            show();
        }
    }

    @Override
    protected void onActivityResult(int code, int result, Intent data) {
        super.onActivityResult(code, result, data);
        if (code != PICK || result != RESULT_OK || data == null || open < 0) return;
        List<Uri> chosen = new ArrayList<>();
        if (data.getClipData() != null)
            for (int i = 0; i < data.getClipData().getItemCount(); i++) chosen.add(data.getClipData().getItemAt(i).getUri());
        else if (data.getData() != null) chosen.add(data.getData());
        File dir = folder(files(), open);
        int ok = 0, skipped = 0, there = 0;
        if (!dir.isDirectory() && !dir.mkdirs()) {
            message = "Could not make the music folder.";
            show();
            return;
        }
        for (Uri uri : chosen) {
            String name = displayName(uri);
            if (name == null || !isSong(name)) { skipped++; continue; }
            File dst = new File(dir, plainName(name));
            if (dst.exists()) { there++; continue; }
            File part = new File(dir, "." + dst.getName() + ".part");  // names starting with "." are not songs yet
            try (InputStream in = getContentResolver().openInputStream(uri); OutputStream out = new FileOutputStream(part)) {
                if (in == null) throw new java.io.IOException("no data");
                byte[] buf = new byte[1 << 16];
                for (int n; (n = in.read(buf)) > 0;) out.write(buf, 0, n);
            } catch (Exception e) {
                part.delete();
                skipped++;
                continue;
            }
            if (part.renameTo(dst)) ok++;
            else { part.delete(); skipped++; }
        }
        message = ok == 0 ? "No songs added." : ok == 1 ? "1 song added to " + NAMES[open] + "." : ok + " songs added to " + NAMES[open] + ".";
        if (there > 0) message += there == 1 ? " One was already there." : " Some were already there.";
        if (skipped > 0) message += " Some files were skipped: only MP3, OGG, FLAC, WAV and ADX songs work.";
        if (ok > 0) {
            added = true;
            message += " They play after you close the game and start it again.";
        }
        show();
    }

    private String displayName(Uri uri) {
        try (Cursor c = getContentResolver().query(uri, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst()) return c.getString(0);
        } catch (RuntimeException e) {
            // fall through to the address's last part
        }
        return uri.getLastPathSegment();
    }
}
