# The start animation

Pinedra's logo in motion, as the Pinedra driver plays it before a game's first frame.

- `splash.c`, `splash_mesh.h`, `hud_font.h`: unchanged copies from the Pinedra SDK, `driver/src/`. Do not edit them here: copy newer ones.
  The logo's terms are in Pinedra Collection's `assets/branding/BRAND.md`: official builds, and one's own for testing and contributing.
- `GL/gl.h`, `gl.c`: the part of OpenGL that `splash.c` calls, made into lists for the core's Voodoo, at 512 x 384. This core has no OpenGL.
- `feeder.py`, `feeder.h`: the program for the SHARC, which alone reaches the Voodoo, and its assembler. After a change: `python src/splash/feeder.py`.
- `play.c`: when it plays, and the way to the core: a list a picture through the shared RAM, a picture every vblank. It leaves the registers as they were.
