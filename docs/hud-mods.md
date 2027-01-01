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
