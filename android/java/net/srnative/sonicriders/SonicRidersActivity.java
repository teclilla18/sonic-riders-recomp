// The app's activity: SDL's SDLActivity (SDL2's Java side, built from the pinned SDL2 source), plus
// launch arguments for test runs, as env.txt does on the Switch:
//   adb shell am start -n <package>/net.srnative.sonicriders.SonicRidersActivity --es args "SR_SCREENSHOT=600 SR_DETCLOCK=1"
// Each space-separated word reaches SDL_main as argv[1..]; the native side turns KEY=VALUE words into
// environment variables.
package net.srnative.sonicriders;

import android.content.Intent;
import android.os.Bundle;

import org.libsdl.app.SDLActivity;

public class SonicRidersActivity extends SDLActivity {
    private static boolean crashChecked;

    // F1 > Bug reports > Share the last FPS drop report (platform_host.c platform_share_drop_report): the report
    // is copied to Download/SonicRiders (phone file managers cannot reach the app folder) and the share sheet opens.
    public void shareDropReport(String path) {
        runOnUiThread(() -> CrashReport.shareFile(this, path, "Sonic Riders FPS drop report"));
    }

    // The in-game Music page > Add songs (platform_host.c platform_open_music): the screen that copies songs into
    // the game's own folder with Android's file picker.
    public void openMusic() {
        runOnUiThread(() -> startActivity(new Intent(this, MusicActivity.class)));
    }

    // F1 > Saves > Import save (platform_host.c platform_open_save_import): the picked save goes into saves/import
    // and the game restarts, which puts it on the memory card (save_import.c).
    public void openSaveImport() {
        runOnUiThread(() -> {
            Intent intent = new Intent(this, SaveImportActivity.class);
            intent.putExtra("restart", true);
            intent.putExtra("gameClass", getClass().getName());  // the standalone app's GameActivity, not this base class
            startActivity(intent);
        });
    }

    // A new process starts lockstep at frame 1; SDL's native state cannot be reused mid-game.
    public void restartOnline() {
        runOnUiThread(() -> {
            Intent intent = new Intent(this, OnlineRestartActivity.class);
            intent.putExtra("oldPid", android.os.Process.myPid());
            intent.putExtra("gameClass", getClass().getName());  // the standalone app's GameActivity, not this base class
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            startActivity(intent);
        });
    }

    @Override
    protected void onCreate(Bundle state) {
        // before the game starts (it rotates sonicriders.log): a report of the last run, if it ended badly
        CrashReport report = null;
        if (!crashChecked) {
            crashChecked = true;
            CrashReport.installJavaHandler(this);
            report = CrashReport.collect(this);
        }
        super.onCreate(state);
        if (report != null) report.show(this);
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {"c++_shared", "SDL2", "main"};
    }

    @Override
    protected String[] getArguments() {
        Intent i = getIntent();
        String a = i != null ? i.getStringExtra("args") : null;
        if (a == null || a.trim().isEmpty()) return new String[0];
        return a.trim().split("\\s+");
    }
}
