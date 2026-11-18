package org.best3dgame.spiel;

import org.libsdl.app.SDLActivity;

// Einstieg der App: SDLActivity (SDL3) lädt libSDL3.so und libmain.so (das Spiel) und ruft dort SDL_main auf.
// Argumente wie am PC kommen aus dem Intent-Extra "args" (durch Leerzeichen getrennt), z. B. zum Testen:
//   adb shell am start -n org.best3dgame.spiel/.B3dActivity --es args "--frames 300 --time 13"
public class B3dActivity extends SDLActivity {
    @Override
    protected String[] getArguments() {
        String args = getIntent() != null ? getIntent().getStringExtra("args") : null;
        if (args == null || args.trim().isEmpty()) return new String[0];
        return args.trim().split("\\s+");
    }
}
