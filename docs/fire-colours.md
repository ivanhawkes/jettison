# Fires of other colours

For artists. A flame is a [particle with a picture](rendering-effects.md#particles-with-pictures) whose sheet holds heat and no colour; its material
says what each heat looks like ([the colour of fire](rendering-effects.md#the-colour-of-fire)). The test content has a camp fire (`scene/fire.yaml`) and, side by
side before one wall, a torch, a gas jet, a wok's burner and a green fire (`scene/fires.yaml`):

```bash
build/clang-release/source/test/render_test --scene build/clang-release/source/test/content/scene/fires.yaml \
    --run "orbit 0 0.04 1.5 torch"       # or: 0 0.04 4 jet, 0 0.18 2.4 wok, 0 0.1 2.6 green
```

## The sheets

| Sheet | What it is | For |
| --- | --- | --- |
| `camp-fire-mask.png` | A low bed that burns in tongues | Wood fires, licks of burning fat |
| `narrow-flame-mask.png` | One flame thrown from a nozzle, narrow at its foot and ragged at its end, about one part wide to eight tall | Torches, jets, burners |

Both are made by `scripts/make-particle-sheets.py`. The narrow one's heats reach about 0.72, so a stop above that colours nothing.

## The ramps

A stop is `at` (heat, 0 to 1), a `color` or a `kelvin`, and `nits`. A `color` is **linear**, not the sRGB of a paint program (sRGB 188 is linear 0.5); a
`kelvin` is a black body's. A particle's own `color` in a scene, and a lamp's, are linear too, and the alpha of a particle's `color` is in nits where it has no picture.

### Camp fire

```yaml
# materials/effects/camp-fire.material.yaml
heat:
  - {at: 0.1, kelvin: 1000, nits: 5}
  - {at: 0.35, kelvin: 1500, nits: 90}
  - {at: 0.65, color: [1, 0.38, 0.045], nits: 260}
  - {at: 1, color: [1, 0.62, 0.12], nits: 380}
```

### Oxy-acetylene torch

The long pale flame. Its small white-blue cone is no picture: a stream of round dots that shrink to nothing (the emitter `torch-cone`).

```yaml
# materials/effects/torch.material.yaml
heat:
  - {at: 0.04, color: [0.02, 0.05, 0.3], nits: 4}
  - {at: 0.22, color: [0.05, 0.16, 1], nits: 30}
  - {at: 0.44, color: [0.09, 0.28, 1], nits: 48}
  - {at: 0.7, color: [0.16, 0.4, 1], nits: 55}
```

### Gas jet

Blue at the pipe, where the sheet is hottest, going over through a pale yellow into orange and a dull red. Brightness falls off at both ends of the ramp's
upper part only a little, so the inside keeps its detail; the lamp's mean weighs the low heats more and so stays orange.

```yaml
# materials/effects/jet.material.yaml
heat:
  - {at: 0.05, kelvin: 1000, nits: 10}
  - {at: 0.18, color: [1, 0.09, 0.004], nits: 70}
  - {at: 0.33, color: [1, 0.2, 0.008], nits: 150}
  - {at: 0.47, color: [1, 0.38, 0.03], nits: 240}
  - {at: 0.58, color: [1, 0.55, 0.1], nits: 300}
  - {at: 0.66, color: [0.8, 0.68, 0.62], nits: 310}
  - {at: 0.72, color: [0.3, 0.45, 1], nits: 360}
```

### Wok burner

Sixteen ports, each a flame of this and a short cone of dots (`wok-jet-1`, `wok-cone-1`).

```yaml
# materials/effects/wok-burner.material.yaml
heat:
  - {at: 0.05, color: [0.02, 0.03, 0.25], nits: 6}
  - {at: 0.25, color: [0.02, 0.09, 1], nits: 70}
  - {at: 0.45, color: [0.03, 0.18, 1], nits: 90}
  - {at: 0.7, color: [0.06, 0.3, 1], nits: 20}
```

The orange that leaps round the pan, on the camp fire's sheet. Six small emitters, a particle living 0.6 s, so they come and go.

```yaml
# materials/effects/wok-lick.material.yaml
heat:
  - {at: 0.12, kelvin: 1100, nits: 8}
  - {at: 0.35, color: [1, 0.2, 0.008], nits: 100}
  - {at: 0.65, color: [1, 0.38, 0.03], nits: 260}
  - {at: 1, color: [1, 0.6, 0.1], nits: 360}
```

### Copper green

Two ramps: a particle goes from `heat` to `heatEnd` over its life, and `heatSpread` 1 lets each go its own share of the way.

```yaml
# materials/effects/copper-green.material.yaml
heat:
  - {at: 0.1, color: [0.0, 0.09, 0.03], nits: 8}
  - {at: 0.35, color: [0.02, 0.6, 0.07], nits: 131}
  - {at: 0.65, color: [0.12, 1, 0.12], nits: 260}
  - {at: 1, color: [0.45, 1, 0.45], nits: 300}
heatEnd:
  - {at: 0.1, color: [0.0, 0.08, 0.04], nits: 8}
  - {at: 0.35, color: [0.01, 0.5, 0.25], nits: 131}
  - {at: 0.65, color: [0.02, 0.65, 0.8], nits: 240}
  - {at: 1, color: [0.3, 1, 0.65], nits: 280}
```

## Making your own

1. Copy the material nearest to it under a new name and change its ramp; run with the game open, a saved line is seen at once.
2. Give an emitter the material: `speed: 0`, `radius: 0`, a `rate` and `lifetime` that keep three or four alive, and `overLife` for its size, which is the
   picture's side in metres. A flame stands on its foot: the emitter is 0.43 of the size beyond the nozzle, along the way it sends (its -Z).
3. Give its lamp `flame: <the material>` and no `color`, and the emitter `glowsWith: <the lamp>`. Where a fire has two colours, two lamps, each naming one.
4. Keep the nits near what the exposure shows: at exposure 7, a few hundred. Far above, every colour goes to white. Where a fire sits on wood or stones, put them in front of its foot: the camp fire's
   tongues end abruptly there. Its faint top has thin streaks with cross bars, which show as small dashes where
   the low heats are of another hue than what lies behind: keep the faint stops near the fire's own colour. Opacity near 0 for gas, 0.3 to 0.8 for what is sooty.

`turn` turns and mirrors each particle so that few look alike; the sheet's last number is how many times a second its 64 frames go round.
