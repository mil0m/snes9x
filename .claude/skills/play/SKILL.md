---
name: play
description: Use when Erik or Mikael type /play, or ask to open, start, launch or play the corruption app ("open the app", "start Snes9x", "let me try it"), optionally with a ROM. Builds the app first if the code is newer than the build, then opens it through the "Snes9x Corruptions.app" launcher (made once per clone), with the person's own library. For playing, not testing: the UI tour and test launches still use a scratch config.
---

# Open the app to play

The person wants to use the app themselves: open it the way they would, with their own
settings and library (`~/Documents/Snes9x Corruptions`). This is the one launch that does
**not** use a scratch `XDG_CONFIG_HOME`; tests and the UI tour still do (CLAUDE.md).

1. **The launcher.** If `~/Applications/Snes9x Corruptions.app` is missing, make it:
   `tools/make-mac-launcher.sh` (once per clone; it puts a small launcher there).
2. **Up to date.** If `build/qt/built-from` doesn't name HEAD (`git rev-parse HEAD`), run
   `./build-mac.sh qt` here, in the background if it may take over two minutes, so a failed
   build shows in the chat instead of in a notification. If it fails, say so and stop.
3. **Open it**, detached:
   - `open "$HOME/Applications/Snes9x Corruptions.app"`
   - with a ROM the person named: `open "$HOME/Applications/Snes9x Corruptions.app" --args "<rom path>"`
     (the launcher passes it on). Only a ROM they named, or one they named earlier in the
     session; don't go looking for one.
4. Say in a line which commit it was built from (`build/qt/built-from`, short), so they know
   what they're playing.

Don't stop or kill the app afterwards: it's theirs. If it's already running, `open` brings
that window forward instead of starting a second one.
