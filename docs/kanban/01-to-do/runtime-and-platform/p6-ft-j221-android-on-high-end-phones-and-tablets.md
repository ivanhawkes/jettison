---
title: 'Android on high-end phones and tablets'
description: 'What it would take; not intended now'
date: '2027-01-01'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p3-dl-j84-linux-only-code-for-the-windows-port
---

Android is not intended now, and nothing is built for it. This is what was found when the user asked what it would disturb (2027-01-01),
kept so that work on [Windows](p3-dl-j84-linux-only-code-for-the-windows-port.md) can leave the way open.

<!--more-->

## Which devices

**High-end phones and tablets of the last six years, and no others**: the user's choice, so that the engine is not
held back by the widest range of devices ([decisions](../../../decisions.md#build-and-platform)). A device is taken or refused by what it
offers, as on the desktop (`DeviceChoice.cpp`), never by a list of models, and one refused is told why.

By [Google's figures](https://developer.android.com/about/dashboards) for 28 days to 2025-11-24, 26% of active devices have Vulkan 1.3 and under 1% have 1.4. So
the six years are an upper bound: a phone of that age whose driver stops at 1.1 is out.

## What stands in the way

**Vulkan 1.4 is asked for and not used.** Shaders are compiled and validated for 1.3, no 1.4 call is made, and the 1.4 features are read
for the log alone. Taking 1.3 is `DeviceContext::kApiVersion`, its tests and a run on a real 1.3 device. On the desktop it would bring back little: AMD's GCN 1
and 2, and Mesa before 25.0.

**What is required of a device** (`kRequiredFeatures`), by the share of Android reports in the
[Vulkan hardware database](https://vulkan.gpuinfo.org/listfeaturescore10.php?platform=android) that have it (read 2027-01-01; reports of all ages and prices, so high-end devices should do better):

| Feature | Have it | Used for |
| --- | --- | --- |
| `shaderResourceMinLod` | 6% | **The blocker.** [The texture fade](../../../rendering.md#the-texture-fade); it needs another way, or no fade there |
| `dualSrcBlend` | 65% | Transmissive surfaces, coloured by what they let through |
| `multiDrawIndirect` | 70% | Plants; a draw at a time in its place |
| `depthClamp` | 91% | Casters nearer the sun than its shadow maps reach |
| Descriptor indexing, five features | 93% | The texture table, of 4,096 |
| `samplerAnisotropy` | 96% | Materials |
| The rest, those of 1.3 among them | 98% or more | |

**Textures.** They are transcoded to BC7, which 37% have; without it they are RGBA8, at four times the memory. Nearly every device has ASTC,
and the KTX library already here transcodes to it, so it is one more `TranscodeTarget`.

**The renderer is made for desktop cards.** Mesh shaders and all that traces rays are optional already, each with its reason logged. What is left was never
tried on a GPU that draws by tiles, where passes that store and load the whole target cost most: it wants a lighter path of its own, with its own budget. This is the largest part.

**The processor.** x86-64 with AVX2 is assumed (`JettisonCpuGuard`, Jolt's flags). Jolt has ARM's NEON and is built with `CROSS_PLATFORM_DETERMINISTIC` already, and WAMR
has AArch64, neither tried here. Every pinned hash has to be proved again on ARM before a save, a replay or a session is shared between the two.

**The shell.**
- GLFW has no Android: the window, the surface and all input behind it (`Window.cpp`, `Swapchain.cpp`, `GlfwInput.cpp`, `InputNames.cpp`) need another way in.
- The system pauses and kills an app and takes its surface away, which the frame loop does not expect. State is to be saved on the pause.
- Touch, in place of a mouse and keys, and a UI large enough for it.
- Assets are read from inside the package; packs come by the store's own delivery.
- miniaudio has Android's sound; its delay is not known here. JACK and the kernel's MIDI have no place there.
- The C library is not glibc: crash reports, among others on [J84's list](p3-dl-j84-linux-only-code-for-the-windows-port.md).
- Heat: a phone slows after some minutes, so a frame time holds only when measured warm.

## What Windows does for it

Both want the Linux-only code on J84's list behind `platform`, a second compiler and system in the build, and tests that run away from the desk. Windows comes first, and does that work once.
Two things are worth keeping in mind while doing it, at no cost to either:
- the window and input behind an interface that is not GLFW's own;
- a feature the renderer newly requires is checked against the table above, and where few devices have it, given a path without it if that is cheap, or a line here.

## The first step, if it is ever wanted

Before any code: run `vulkaninfo` on two or three real devices, one with a Mali GPU and one with an Adreno, and hold them to `kRequiredFeatures`. Then the ground sample's plainest
scene on one of them, and its time, warm.

## Not known

- How any part of the engine runs on a phone: nothing was built or tried.
- Which high-end devices lack which feature: the database's shares do not say.

**Feature doc:** [build and gates](../../../build-and-gates.md).
