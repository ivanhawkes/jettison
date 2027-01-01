---
title: 'Speaking to a model'
description: 'A stretch goal: the words spoken go into the field'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p3-ft-j232-everyday-microphones
    references:
        - p2-ft-j212-games-driven-by-an-ai-model
---

A player holds a key, speaks, and the words stand in the field that they were in, to be read, mended and sent. A stretch goal (the user's, 2027-01-01), after [the chat typed](../../02-in-progress/runtime-and-platform/p2-ft-j212-games-driven-by-an-ai-model.md#the-chat-in-the-game).

<!--more-->

## How it can be done

**No AI of ours is needed.** The chat's own kind of interface has a call that takes a sound and gives back its text, `/v1/audio/transcriptions`, by the same address and key as the chat. Looked up on 2027-01-01 in their own documents: [Ollama](https://docs.ollama.com/api/audio-transcriptions.md) and
[llama.cpp's server](https://github.com/ggml-org/llama.cpp/blob/master/tools/server/README.md) have it on the player's machine, and [OpenRouter](https://openrouter.ai/docs/api/api-reference/stt/create-transcription.md) online beside OpenAI. whisper.cpp's server takes the same upload at a path of its own, so the path is a setting.

**Where the words go is the game's to know,** and no AI has to be told of windows or fields: the text comes back to the game, which puts it at the cursor of the field that was in use when the key was pressed, as if it had been pasted. So it serves every field, the players' chat and a search too, and not the model's alone.
What is *asked for* in those words ("open the settings and turn the music down") is the model's part, by the tools it has: `ui.elements` and `ui.press` now, and typing into a field and moving a slider once J212 has them.

**Who listens may differ,** so the helper asks for "the text of this sound" and no more is assumed:

- a call like the one above;
- a model that takes sound itself;
- the player's own client. Claude's is to have speech to text soon (the user's, 2027-01-01): whoever speaks to that needs nothing of this, as the game is then sent tools' calls as now. What else it may want of a game is to be looked at when it is out.

## What remains

- **A key held to speak,** and a mark on the screen all the while it listens. Never listening by itself.
- **The microphone** by [everyday microphones](../audio-and-animation/p3-ft-j232-everyday-microphones.md), which comes before this. At 16 kHz, one channel, as WAV.
- **The helper sends it** and gives the text back, in the player's language if they say which; a limit to its length, and its cost counted with the chat's.
- **The sound is the player's:** it goes to the address they gave and nowhere else, is in no file, log or crash report, and is let go once the text is back. They are told before the first time if that address is not their own machine.
- **Never sent by itself** at first: the words wait in the field, as names and terms come out wrong. A list of the game's own terms can go along as a hint.
- In Oddkind the microphone is often the instrument's, so a game can say when speaking is not to be had.

**Done when** a player with a local server and no JACK holds a key, speaks a question into the chat and another into a search field, mends a word and sends it; and with the server gone is told so.
