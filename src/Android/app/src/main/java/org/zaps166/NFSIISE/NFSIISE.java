package org.zaps166.NFSIISE;

import android.content.Context;
import android.os.Build;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;

import org.libsdl.app.SDLActivity;

public class NFSIISE extends SDLActivity
{
    private static native void nativeTaskRemoved();
    private static native void nativeTypeChar(int c); // Latin-1 character for the game (WM_CHAR)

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

    /*
     * System keyboard for the game's text fields (player name, ...).
     *
     * SDL's own text input keeps a hidden text buffer and lets the keyboard compose words
     * (predictions), so letters and Backspace reach the game late or not at all. This view
     * asks for a plain keyboard without suggestions and sends every character, Backspace
     * and Enter to the game as soon as they are typed.
     */
    private static GameKeyboardView sKeyboardView;

    private static void sendKey(int keyCode)
    {
        SDLActivity.onNativeKeyDown(keyCode);
        SDLActivity.onNativeKeyUp(keyCode);
    }

    private static void typeText(CharSequence text)
    {
        for (int i = 0; i < text.length(); ++i) {
            char c = text.charAt(i);
            if (c == '\n')
                sendKey(KeyEvent.KEYCODE_ENTER);
            else if (c >= 0x20 && c < 0x100)
                nativeTypeChar(c);
        }
    }

    private static class GameInputConnection extends BaseInputConnection
    {
        private String mComposing = "";

        GameInputConnection(View view)
        {
            super(view, false);
        }

        /* Text already sent while composing is replaced by the new text */
        private void replaceComposing(String text)
        {
            int same = 0;
            while (same < mComposing.length() && same < text.length() && mComposing.charAt(same) == text.charAt(same))
                ++same;
            for (int i = same; i < mComposing.length(); ++i)
                sendKey(KeyEvent.KEYCODE_DEL);
            typeText(text.substring(same));
        }

        @Override
        public boolean commitText(CharSequence text, int newCursorPosition)
        {
            replaceComposing(text.toString());
            mComposing = "";
            return true;
        }

        @Override
        public boolean setComposingText(CharSequence text, int newCursorPosition)
        {
            String s = text.toString();
            replaceComposing(s);
            mComposing = s;
            return true;
        }

        @Override
        public boolean finishComposingText()
        {
            mComposing = "";
            return true;
        }

        @Override
        public boolean deleteSurroundingText(int beforeLength, int afterLength)
        {
            for (int i = 0; i < beforeLength; ++i)
                sendKey(KeyEvent.KEYCODE_DEL);
            if (beforeLength > 0 && mComposing.length() > 0)
                mComposing = mComposing.substring(0, Math.max(0, mComposing.length() - beforeLength));
            return true;
        }

        @Override
        public boolean performEditorAction(int actionCode)
        {
            sendKey(KeyEvent.KEYCODE_ENTER);
            return true;
        }
    }

    private static class GameKeyboardView extends View implements View.OnKeyListener
    {
        GameKeyboardView(Context context)
        {
            super(context);
            setFocusable(true);
            setFocusableInTouchMode(true);
            setOnKeyListener(this);
        }

        @Override
        public boolean onCheckIsTextEditor()
        {
            return true;
        }

        @Override
        public InputConnection onCreateInputConnection(EditorInfo outAttrs)
        {
            outAttrs.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
            outAttrs.imeOptions = EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI | EditorInfo.IME_FLAG_NO_FULLSCREEN;
            return new GameInputConnection(this);
        }

        /* Physical keys (gamepad, Back, keyboard) go to SDL as usual while this view has the focus */
        @Override
        public boolean onKey(View v, int keyCode, KeyEvent event)
        {
            return SDLActivity.handleKeyEvent(v, keyCode, event, null);
        }
    }

    /* Called from native code (window thread) */
    public static void showGameKeyboard(final boolean show)
    {
        final SDLActivity activity = mSingleton;
        if (activity == null)
            return;
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                InputMethodManager imm = (InputMethodManager)activity.getSystemService(Context.INPUT_METHOD_SERVICE);
                if (show) {
                    if (sKeyboardView == null) {
                        sKeyboardView = new GameKeyboardView(activity);
                        ((ViewGroup)getContentView()).addView(sKeyboardView, new ViewGroup.LayoutParams(1, 1));
                    }
                    sKeyboardView.setVisibility(View.VISIBLE);
                    sKeyboardView.requestFocus();
                    imm.restartInput(sKeyboardView);
                    imm.showSoftInput(sKeyboardView, 0);
                } else if (sKeyboardView != null) {
                    imm.hideSoftInputFromWindow(sKeyboardView.getWindowToken(), 0);
                    sKeyboardView.clearFocus();
                    sKeyboardView.setVisibility(View.GONE);
                    if (mSurface != null)
                        mSurface.requestFocus();
                }
            }
        });
    }
}
