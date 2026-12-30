---
title: 'Ogg sound files played'
description: 'Vorbis first, then Opus, as players have them'
date: '2026-12-30'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

Sound files that end in `.ogg` are played as WAV, FLAC and MP3 are.

<!--more-->

For Oddkind, whose players keep their own music in folders (its K34; the user's, 2026-12-30): MP3, FLAC and Ogg files among them. An `.ogg` is refused today.

**Done when** an Ogg Vorbis file is played as music and as a source, from a loose file and from a pack, goes back to a mark, and ends where it should; its length is known before it has been played; a damaged one and a hostile one are refused by name; and Oddkind plays one slowed.

## What exists

- [What is played](../../../audio.md): WAV, FLAC and MP3, by miniaudio itself. Its libvorbis and libopus decoders are off, each being a system library found on one machine and not another.
- **A decoder is here already.** miniaudio reads Vorbis by `stb_vorbis` when that is included before it, and its own sources carry the file, `extras/stb_vorbis.c`, version 1.22, public domain or MIT. So nothing more is fetched.
- **libopus** is built for films, from bare packets in a WebM. An Ogg file of Opus needs the Ogg pages read as well.

## What remains

1. **Vorbis by `stb_vorbis`,** on for the engine and for a game that decodes by the engine's miniaudio, as Oddkind does.
2. **Its length and its seeking.** miniaudio's header says that with `stb_vorbis` given its data by callbacks, as a streamed file is, the length reads as 0. The crossfade of a playlist asks for it, and so does a song that begins in the middle. It can be had from the last page of the file.
3. **A check before it is decoded,** as [the other kinds have](../../../files-and-mods.md#what-a-loader-checks), and a fuzz target: a player's file may be anyone's, and this decoder is C code that has had faults with hostile files.
4. **Opus in Ogg,** apart, if somebody has such files. An `.opus` file is the same.
