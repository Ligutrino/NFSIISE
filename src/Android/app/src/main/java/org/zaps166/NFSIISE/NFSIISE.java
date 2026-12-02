package org.zaps166.NFSIISE;

import android.os.Build;

import org.libsdl.app.SDLActivity;

public class NFSIISE extends SDLActivity
{
    private static native void nativeTaskRemoved();

    /* Called from native code when the game quits to the system */
    public void exitFromNative()
    {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (Build.VERSION.SDK_INT >= 21)
                    finishAndRemoveTask(); // Don't stay in Recents
                else
                    finish();
                nativeTaskRemoved();
            }
        });
    }
}
