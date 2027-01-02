# Making a HUD mod

For whoever makes a display of their own over a game built on Jettison: bars that light as they run low, icons that wake as an ability is ready, frames for a group. It takes a few text files and no code. How the engine does it is in [UI](ui.md#a-hud-mod-with-no-code).

## The files

```text
mods/wings/mod.yaml                 name: Wings, side: client
mods/wings/ui/panels/wings.yaml     version: 1
                                    document: ui/wings/wings.rml
mods/wings/ui/wings/wings.rml       the display: what is in it, its looks and its rules
```

- **The folder** is the player's `mods` folder ([where it is](files-and-mods.md#the-players-mod-list)), and its name is the mod's. A mod may have 16 panels, each with a file in `ui/panels/`.
- **The document** is RML and RCSS, which are close to HTML and CSS ([RmlUi's manual](https://mikke89.github.io/RmlUiDoc/)). Its `body` is the panel, which the player drags, sizes and hides by F8.
- **What there is to show** is listed by `<game> --describe`, under "What the game publishes", each with a line on what it is.
- **Try it as you write.** In a development build a file saved is on the screen in half a second. What is wrong is in the log, and on the screen of the mods (F10) under your mod, by its line.

## Showing a value

```xml
<body data-model="game" class="panel">
	<p>{{health.now | decimal(0)}} of {{health.most | decimal(0)}}</p>
	<div class="bar"><div class="fill" data-style-width="100 * health.share + '%'"></div></div>
	<p data-if="dash.left > 0">{{dash.left | decimal(1)}} s</p>
	<p data-for="member : members">{{member.name}}</p>
</body>
```

Besides what the game names, three kinds of value have more to read ([the forms](ui.md#the-forms-of-what-is-published)):

| Kind in `--describe` | Read |
| --- | --- |
| `Ui.Amount`, as health | `now`, `least`, `most`, and `share`, from 0 to 1 |
| `Ui.Wait`, as an ability's | `left`, in seconds, and `share`, from 1 as it begins to 0 as it ends. Both move by themselves |
| A list whose rows have an `id` | A row by that name: `abilities.dash.wait.left`. `abilities.dash` by itself is whether it is there |

- **A time left** is shown by `{{dash.left | ceil}}`: whole seconds rounded up, so that 0 is never shown while there is any.

## Rules in a document

A rule says when something is so, and gives an element a class while it is. What the class looks like is the stylesheet's.

```xml
<div class="wing" data-rule-low="health.share < 0.25; until: health.share > 0.3; sound: low.ogg"> ... </div>
```

```css
.wing { opacity: 0.4; transition: opacity 0.2s; }
.wing.low { opacity: 1; }
```

| Written | What it does |
| --- | --- |
| `data-rule-<class>="<when>"` | The element has the class while it is so. An element may have several rules, each of a class |
| `data-rule-shown="<when>"` | The element is there while it is so, and takes no room while it is not |
| `; until: <when>` | The second mark. Once on, it stays on until this is so, and the first is not |
| `; least: <seconds>` | Once it has turned, on or off, it stays so for that long at the least |
| `; sound: <file>` | Heard once as it turns on, from beside the document, or from the top of your mod with a `/` first. Not for what is so from the first, and not from a panel the player has put away |

**When** is written as in `{{ }}` and `data-if`:

| To say | Write |
| --- | --- |
| Compare | `health.now < 50`, `<=`, `>`, `>=`, `==`, `!=`; a text in single quotes: `target.kind == 'boss'` |
| A share of its most | `health.share < 0.25` |
| A time left | `dash.left < 3`; ready: `dash.left == 0` |
| Whether a thing is there | `effects.poison`; missing: `!effects.shield`; any at all: `members.size > 0` |
| And, or, not | `&&`, `||`, `!`. Put brackets round one kind in the other: `(a || b) && c` |
| Sums | `+ - * /` and brackets |

- **Two marks keep a bar from flickering** as its value goes to and fro at the edge. `least` does the same for what is on and off again within a moment.
- **In a list,** a rule on the repeated element, or in it, is each row's own. It goes with the row's `id`, so one that moves up the list stays as it was.
- **There are no loops, no variables of your own and no memory** but how long a rule has been as it is. What wants those is for a [script](scripts.md#a-screen-of-the-mods-own).
- **A rule that is wrong** is left out, and the rest of the mod goes on. Its line and what is wrong are in the log and on the screen of the mods:

```text
The mod 'wings', ui/wings/wings.rml, line 14, data-rule-low: the rule is left out: 'Ui.Amount' has no field 'noww': it has now, least, most, share
```

A document has 500 rules at work at the most, a row's counted for each row; the rest are left out.

### Several states by several rules

Each rule gives a class of its own, so an element may have two at once, and of two that set the same property **the one later in the stylesheet wins**. Write them from the mildest to the worst. A bar that is green and half there, orange at 60% or
under, and red and whole under 30%:

```xml
<progress class="bar" direction="top" data-attr-value="health.share"
	data-rule-hurt="health.share <= 0.6; until: health.share > 0.63"
	data-rule-low="health.share < 0.3; until: health.share > 0.33"/>
```

```css
.bar      { image-color: #a6e3a1; opacity: 0.5; }
.bar.hurt { image-color: #fab387; opacity: 0.8; }
.bar.low  { image-color: #f38ba8; opacity: 1; }    /* later, so it wins while both are on */
```

An icon's looks are the same thing over the fields of its row: `data-rule-unpaid="energy.now < ability.cost"`, `data-rule-waiting="ability.charges.now == 0"`, `data-rule-working="ability.working"`.

### A whole group at once

`data-rule-shown` or a class on the element round a group is for all in it: `data-rule-shown="fighting && player.role == 'driver'"`. To have a display faint at rest and strong in a fight, give its `body` an `opacity` and a class that changes it.
A group that is not shown is not laid out or drawn. Its rules still go by what they are told, at the same small cost as if it were there, so that it is right the moment it is back.

## Bars, sweeps and arcs

None of these asks for a picture, and the first takes any. Every curve and slope is smooth, whatever is behind it, and a fill's end moves by parts of a pixel.

| To have | Write |
| --- | --- |
| **A picture that fills,** by its alpha, in any of four directions | `<progress direction="top" data-attr-value="health.share"/>` with `fill-image: wing.png` and its size. `direction` is where it grows to: `top`, `right`, `bottom` or `left` |
| Its colour | `image-color`, which multiplies the picture: draw it white. A rule's class changes it |
| **A glide** to a new value, in place of a jump | `transition: value 0.3s cubic-out` on the `progress`. On a box whose width is set by `data-style-width`, `transition: width 0.3s`, and so for anything `data-style-…` sets |
| A plain bar that fills | A `progress` with `fill-image: /ui/white.png`, the engine's, and the `image-color` it is to have |
| Its empty part | The same again before it, `value="1"`, in a dark `image-color` |
| The same in a mirror | `transform: scaleX(-1)` on the element, or on one round several |
| **A bar along an arc** | The class `ring`, a border's width and colour, and `data-style-mask-image="health.share \| arc(215, 325)"` |
| **Any element cut to an arc** | The same `arc`, on whatever it is. `arc(from, to, x, y)` puts the centre elsewhere, in percent of the element |
| **A wait that sweeps** round an icon | In it, `<div class="over" data-style-decorator="ability.wait.share \| sweep('#000000b0')"/>`, the colour being the shade's |
| A picture cut to a circle | [A round button](#a-round-button) |
| **Elements along an arc** | In a `<div class="hub">`, each `position: absolute`, with `data-style-transform="i \| along(6, 225, 315, 270)"`: the `i`th of six, from one angle to the other, 270 dp out |
| **A list that changes its layout** | The class `members`, a row a member, and `data-rule-cells="members.size > 5"`, which wraps them in a block of the element's width |
| A glow | `box-shadow: #f9e2af 0 0 10dp 3dp` round a box, `filter: drop-shadow(#a6e3a1 0 0 12px)` round a picture |

- **Angles** are in degrees clockwise from the top: 90 is the right, 270 the left. `arc` fills from the first to the second, so `arc(145, 35)` goes up the right side, and `arc(0, 360)` is a whole ring.
- **The classes** `ring`, `over`, `hub`, `members` and `cells` are in the engine's `/ui/hud.rcss`, a few lines each with no colours of their own: link it, or write your own.
- **`i`** is a row's place: `data-for="ability, i : abilities"`. To have half a list at each side: `i < 6 ? (i | along(6, 225, 315, 270)) : (i - 6 | along(6, 135, 45, 270))`.
- **A glide is for the eye alone.** Rules, scripts and what is written in numbers have the true value at once, so a wing turns red at the blow and not as its end arrives.
- **What costs.** Having anything shown is 0.08 ms at 2560x1440 on a 5070 Ti, however much it is. A `mask-image` and a `filter` are each drawn in a layer of the screen's size, about 0.3 ms each there, so two or three are fine and one on each of forty rows is not. A `progress` with a picture, a sweep, a transform and a cut by `overflow` need none: the whole of the test mod below
  is 0.04 ms more.

The engine's test mod, `source/test/mods/wings`, has each of these but the arc once, in one file: two wings in three colours with the target's in a mirror, round buttons in four looks with a picture of either kind, a group that becomes a raid's grid; and chat and a meter as panels of their own. It shows [the ground sample's drill](sample-game.md#the-drill), a pretend fight.

### A round button

A box as wide as it is high, rounded by half of that, which hides what goes over its edge; and the picture in it:

```xml
<div class="button"><img src="leaf.png"/></div>
```

```css
.button {
	width: 52dp; height: 52dp; box-sizing: border-box; overflow: hidden;
	border: 3dp #a6e3a1; border-radius: 26dp;      /* half of 52: a circle; less, a square with round corners */
	background-color: #1e1e2ed0;                   /* seen where the picture is not */
}
.button img { display: block; width: 46dp; height: 46dp; }      /* what the border leaves */
```

- **Either kind of picture will do.** One without an alpha channel, as a painted icon, is cut to the circle and covers the background. One with, as a shape on nothing, shows the background round it, or the game itself where there is none.
- **The border is over the game, and not over the picture,** so one that is half seen through (`border: 3dp #a6e3a180`) has the game behind it. Any width and colour will do, on any element, with round corners or square ones.
- **Draw the picture at twice the size** it is shown at 1080p, here 92 pixels: a screen of 1440 or 2160 lines has use for them. It is a PNG, beside the document or under your mod's `ui/`.
- **Its looks** are the border's colour, the picture's `image-color`, which multiplies it, and a `box-shadow` for a glow, each by a rule's class.

### A bar along an arc

The smallest is a whole document:

```xml
<rml>
<head>
	<link type="text/rcss" href="/ui/base.rcss"/>
	<link type="text/rcss" href="/ui/hud.rcss"/>
	<style>
		body { left: 50%; top: 50%; width: 360dp; height: 360dp; margin: -180dp 0 0 -180dp; }
		.ring { border-width: 12dp; }
		.empty { border-color: #11111ba0; mask-image: conic-gradient(from 215deg, #ffff 0deg, #ffff 110deg, #fff0 110deg); }
		.full { border-color: #a6e3a1; }
	</style>
</head>
<body data-model="game">
	<div class="over ring empty"/>
	<div class="over ring full" data-style-mask-image="health.share | arc(215, 325)"/>
</body>
</rml>
```

## What it cannot do

| Wanted | How |
| --- | --- |
| Rows in another order than the game's | By a [script](scripts.md#a-screen-of-the-mods-own), which has rows of its own |
| Something pressed, by the mouse or by a key | By a script: a window takes the mouse, and [a key of the mod's](scripts.md#keys-of-the-mods-own) is heard. A panel takes no input |
| A memory: what was so, how often, the most there has been | By a script |
| Another page while a key is held | Not yet: a mod hears a key pressed, and not held or let go, unless the game publishes it |
| A display that stays over a thing in the world, as a name or a number that rises from what was hit | Not yet: no mod is told where on the screen a thing is |
| Light that adds to what is behind it | Not yet: a glow is laid over it |
| A set-up for each character | Not yet: the places of panels are the player's |

## Giving it to others

On the screen of the mods (F10), *Copy as text* puts your mod on the clipboard as one line, which can be sent or posted anywhere. Whoever gets it copies the whole line and presses *Paste a set-up*; they are shown what it is and what it asks for, and have it at the next start
([more](files-and-mods.md#a-set-up-as-text)). It works for a mod with no script: screens, pictures, sounds and words. The folder itself, or a `.pack` of it, can be given as any mod is.
