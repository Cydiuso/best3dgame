package org.best3dgame.game;

import org.libsdl.app.SDLActivity;

// Entry of the app: SDLActivity (SDL3) loads libSDL3.so and libmain.so (the game) and calls SDL_main there.
// Arguments as on the PC come from the intent extra "args" (separated by spaces), e.g. for testing:
//   adb shell am start -n org.best3dgame.game/.B3dActivity --es args "--frames 300 --time 13"
public class B3dActivity extends SDLActivity {
    @Override
    protected String[] getArguments() {
        String args = getIntent() != null ? getIntent().getStringExtra("args") : null;
        if (args == null || args.trim().isEmpty()) return new String[0];
        return args.trim().split("\\s+");
    }
}
