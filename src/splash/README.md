# The start animation

Pinedra's logo in motion, as the Pinedra driver plays it before a game's first frame.

- `splash.c`, `splash_mesh.h`, `hud_font.h`: unchanged copies from the Pinedra SDK, `driver/src/`. Do not edit them here: copy newer ones.
  The logo's terms are in Pinedra Collection's `assets/branding/BRAND.md`: official builds, and one's own for testing and contributing.
- `GL/gl.h`, `gl.c`: the part of OpenGL that `splash.c` calls, drawn by the CPU. This core has no OpenGL.
- `play.c`: when it plays, and the way to the screen: the K037122's tile layer, which the core shows before the game's first swap.
