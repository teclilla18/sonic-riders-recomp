package net.srnative.sonicriders;

// Import save (user, 2026-12-11): the system file picker, then the picked save (.gci / .gcs / memory card .raw) is
// copied into the game's saves/import folder. The game puts it on its memory card when it starts
// (runtime/src/save_import.c save_import_boot, which also checks it and keeps the old card as a backup).
// From the running game (F1 > Saves > Import save, extra "restart"): the game is restarted so it happens now.
// The No-PC app's start screen opens it without "restart": the import happens when Play starts the game.

import android.app.Activity;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

public class SaveImportActivity extends Activity {
    private static final int PICK = 1;
    private static final long MAX_SIZE = 64L * 1024 * 1024;  // a memory card is at most 16 MiB; save_import.c's limit

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (state != null) return;  // the picker is already open (recreated after a rotation)
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
        try {
            startActivityForResult(picker, PICK);
        } catch (RuntimeException e) {
            Toast.makeText(this, "This phone has no file picker.", Toast.LENGTH_LONG).show();
            finish();
        }
    }

    @Override
    protected void onActivityResult(int code, int result, Intent data) {
        super.onActivityResult(code, result, data);
        if (code != PICK || result != RESULT_OK || data == null || data.getData() == null) {
            finish();
            return;
        }
        Uri uri = data.getData();
        String name = displayName(uri);
        File dir = new File(files(), "saves" + File.separator + "import");
        File dst = new File(dir, MusicActivity.plainName(name == null || name.isEmpty() ? "save.gci" : name));
        File part = new File(dir, "." + dst.getName() + ".part");  // names starting with "." are skipped by the game
        long size = 0;
        try {
            if (!dir.isDirectory() && !dir.mkdirs()) throw new IOException("no folder");
            try (InputStream in = getContentResolver().openInputStream(uri); OutputStream out = new FileOutputStream(part)) {
                if (in == null) throw new IOException("no data");
                byte[] buf = new byte[1 << 16];
                for (int n; (n = in.read(buf)) > 0;) {
                    size += n;
                    if (size > MAX_SIZE) throw new IOException("too big");
                    out.write(buf, 0, n);
                }
            }
            if (size < 0x40) throw new IOException("too small");
            if (dst.exists() && !dst.delete()) throw new IOException("old copy");
            if (!part.renameTo(dst)) throw new IOException("rename");
        } catch (IOException | RuntimeException e) {
            part.delete();
            Toast.makeText(this, size > MAX_SIZE || "too small".equals(e.getMessage())
                    ? "That file is not a Sonic Riders save." : "Could not copy the save. Nothing was changed.",
                    Toast.LENGTH_LONG).show();
            finish();
            return;
        }
        if (getIntent().getBooleanExtra("restart", false)) {
            Toast.makeText(this, "Putting the save in: the game restarts.", Toast.LENGTH_LONG).show();
            Intent restart = new Intent(this, OnlineRestartActivity.class);
            restart.putExtra("oldPid", android.os.Process.myPid());
            String cls = getIntent().getStringExtra("gameClass");
            if (cls != null) restart.putExtra("gameClass", cls);
            restart.putExtra("args", "");  // a normal start, not an online one
            restart.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            startActivity(restart);
        } else {
            Toast.makeText(this, "The save goes onto your memory card when the game starts.", Toast.LENGTH_LONG).show();
        }
        finish();
    }

    private File files() {
        File f = getExternalFilesDir(null);  // where the game runs (SDL_AndroidGetExternalStoragePath)
        return f != null ? f : getFilesDir();
    }

    private String displayName(Uri uri) {
        try (Cursor c = getContentResolver().query(uri, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst()) return c.getString(0);
        } catch (RuntimeException e) {
            // fall through to the address's last part
        }
        String p = uri.getLastPathSegment();
        return p == null ? null : p.substring(p.lastIndexOf('/') + 1);
    }
}
