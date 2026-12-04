# Slot mask for colour vector games

## Why
Colour vector monitors (Wells-Gardner 6100, Amplifone) are ordinary slot-mask
colour tubes, so every stroke is broken into phosphor stripes. Close-ups of a
6100 running Space Duel (`6100_screen_pics/`) show what to copy. Black-and-white
vector tubes have a continuous phosphor and no mask.

## What the photos show
- Vertical red, green, blue stripes with black guard bands between them.
- Each lit stripe is cut into rounded lozenges, about as tall as a triad is
  wide, with a hairline gap; every other triad is shifted by half a lozenge.
- The beam is 1.5 to 2 triads wide: a vertical stroke lights one or two
  columns, a horizontal stroke becomes a dotted row.
- Colours stay pure; a hot lozenge burns towards white in its centre.
- A soft halo around bright strokes shows no stripes (light in the glass).

## Approaches considered
1. Tiled mask texture multiplied over the picture (AAE's first scanline
   overlay). Fixed pixel size, aliases at any other scale. Rejected.
2. AAE's later procedural mask: hard on/off stripes, square gap, fixed 6 px
   period, gamma-space multiply. No lozenge shape, no link to picture size.
3. **Chosen:** procedural rounded-lozenge mask in output pixels, 3 x 3
   supersampled, applied in linear light inside the existing monitor pass.

## Design
- `slotMask()` in `shaders/vk/crt.frag` and the GL twin in `crt_post.cpp`:
  signed-distance rounded box per stripe, lit size 78% x 88% of the cell,
  odd triads shifted half a period.
- Applied after beam overdrive and before halation and bloom, so the glow in
  the glass stays unstriped.
- Brightness: the mask passes about 22% of each colour; the beam is driven
  harder by the matching factor. Excess over the ceiling whitens the lozenge.
  Ceiling is 1.0 in SDR and beam peak / paper white with HDR output.
- Pitch: knob is triads across the picture (default 480, an estimate for a
  19 inch tube). One triad is rounded to whole output pixels and never less
  than 3, which avoids moire. 3 px at 1080p (stripes only), 6 px at 4K.
- Knobs `mask_strength` (0 to 1, default 0.7, perceptual: dark stripes fall to
  1 - strength) and `mask_pitch`, per game, in a new CRT dialog section.
- `crt_set_game(key, name, colorTube)`: Space Duel and Star Wars are colour.
  For other games the mask is off and its two sliders are greyed.

## Not done
- Triad count was not measured from the photos.
- Ambient reflection off unlit stripes (visible in flash photos) is not drawn.
