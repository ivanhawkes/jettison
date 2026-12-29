---
title: 'Typing in Japanese and Chinese'
description: 'Input methods, with the text being composed'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p3-ft-j149-rumble
---

A player types their name in Japanese, seeing the word take shape in the box before it is chosen.

<!--more-->

## What exists

Characters arrive one by one through GLFW and go into the UI's text boxes. The version we pin (3.5.1) has no call for
text still being composed, nor to say where the box is, so an input method can at best deliver what is finished, its
list of choices wherever the desktop puts it. Not tried here.

## What remains

- **Try it first**, on this desktop with fcitx or ibus, and write down what works today.
- **The text being composed**, shown underlined in the box, and the place of the caret told to the input method. On
  Wayland that is `text-input-v3`; on Windows, TSF or IMM.
- **Keys held back** from the game while a word is being composed.
- **The same library question** as [rumble](../../02-in-progress/ui-and-localisation/p3-ft-j149-rumble.md): SDL has this as well, and the two together may
  settle it.

**Done when** a Japanese name is composed, chosen and saved on Wayland, the choices beside the caret, and Return to
choose a word does not press the button.
