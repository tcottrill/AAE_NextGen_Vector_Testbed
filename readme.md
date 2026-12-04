# AAE NextGen Vector Testbed

This is my testbed for recreating the look of a real vector monitor as closely as I can. What comes out of it will replace the vector rendering chain in the next version of AAE.

It runs a handful of vector games through a new beam renderer and a CRT monitor pass, in both OpenGL and Vulkan, so the two can be compared side by side:

- Asteroids
- Asteroids Deluxe
- Space Duel
- Solar Quest
- Star Wars

I expect the end result to look best on a good 4K OLED monitor with decent HDR support.

## Status

Work in progress. I think I *almost* have enough knobs to tweak.

I still need to dig my Asteroids / Asteroids Deluxe kit out of its boxes to compare against the real black-and-white tube. That should happen over the next couple of weeks.

## What it does

- **Beam renderer.** Lines are drawn at the window's native resolution, with area-coverage edges so a line gives the same light wherever it falls on the pixel grid.
- **Phosphor afterglow.** A fast decay and a slow tail, both timed from emulated time. Only white and very bright strokes, and shots, leave a clear trail, as on the real tube.
- **Bloom and halation.** The glow around bright strokes and the light that spreads in the faceplate glass.
- **Slot mask for colour games.** Space Duel and Star Wars are drawn through a mask modelled on a real Wells-Gardner 6100. Black-and-white games have no mask.
- **HDR10 output** (Vulkan), so the beam can go brighter than paper white.
- **Cabinet artwork.** Backdrops, colour overlays and textured shots.

Every setting is saved separately for each game.

## CRT settings

All of the monitor settings are live sliders under **Settings > CRT Effects**. These are my current reference settings.

| Space Duel (colour) | Asteroids (black and white) |
|---|---|
| <img src="images/space_duel_reference_settings.png" width="380" alt="CRT Effects sliders for Space Duel"> | <img src="images/asteroids_reference_settings.png" width="380" alt="CRT Effects sliders for Asteroids"> |

## The 6100 slot mask

The shadow mask shader was derived from the phosphor stripe layout of a real 6100 colour vector monitor running Space Duel. The close-up photos I worked from are in [images/6100_screen_pics](images/6100_screen_pics).

| Text up close | Phosphor stripes and lozenges |
|---|---|
| <img src="images/6100_screen_pics/IMG_4381.webp" width="380" alt="Close-up of Space Duel text on a 6100 monitor"> | <img src="images/6100_screen_pics/IMG_4387.webp" width="380" alt="Close-up of lit phosphor lozenges on a 6100 monitor"> |

What the photos show, and what the shader copies:

- Vertical red, green and blue stripes with black bands between them.
- Each lit stripe is broken into rounded lozenges, and every other column is shifted by half a lozenge.
- A vertical stroke lights one or two columns; a horizontal stroke becomes a dotted row.

The mask needs about 6 pixels per colour triad to show the lozenges, which is what a 4K display gives. At 1080p you get the stripes but not the lozenges.

## Building

Windows, Visual Studio 2022, x64.

1. Open `Asteroids_OpenGL.sln`.
2. Build the `Release | x64` configuration.
3. Run `x64\Release\Graphics_TestBed.exe`.

The Vulkan shaders are compiled during the build by the bundled `tools\glslc.exe`.

ROMs are not included. Put your own ROM sets in `x64\Release\roms`.

## Controls

| Key | Action |
|---|---|
| 5 | Insert coin |
| 1 | One-player start |
| Left Ctrl | Fire |
| Alt+Enter | Fullscreen |

The game, renderer, HDR output, render resolution and artwork are chosen from the menu bar.
