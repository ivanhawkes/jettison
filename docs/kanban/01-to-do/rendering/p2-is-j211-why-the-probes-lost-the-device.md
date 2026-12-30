---
title: 'Why the probes lost the device'
description: 'The cause behind two steps, for NVIDIA'
date: '2026-12-30'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p3-ft-j201-a-ball-light-for-every-day
        - p4-ft-j135b-probes-kept-up-by-rays
---

The cause behind two steps, for NVIDIA.

<!--more-->

## What is known

`probe_fill` lost the device on NVIDIA's driver 620.85.02 (Xid 109, a context switch that timed out). The way round is built: [the probes in two steps](../../../faults-of-others.md#the-probes-in-two-steps), with
its runs. All on an RTX 5070 Ti but for one plan, which brought the fault about on the RTX 5060 Ti that the sound lab first hung, by a module that hangs on the other too; two steps ran there 10 times without it.

- **Where it stops.** In seven hangs that wrote it down, each group left unfinished had 32 threads waiting at the `barrier()`, and the other 32 past their last ray and never at it. None was inside a ray.
- **No loop of ours runs on.** With every loop held to 4,096 turns and a mark for one that met its limit, it hung in all 28 runs that traced, and no loop was marked. The mark does fire, at a limit of 2.
- **It needs the `barrier()`.** Without it, 0 of 8 beside another program and 0 of 5 alone. Without the rays, 0 of 8.
- **It needs no second program that draws**, though one makes it likelier: with none but the desktop's on the card, the loops held to 4,096 turns, it hung in 10 of 10, and in two steps in 0 of 6. The program as it was has run alone for some 39,000 frames of keeping the probes up without a hang, and no more were tried.
- **Ours, as far as was looked:** the compiled module has one `barrier()`, and nothing returns before it; its eight reads of the texture table are all marked as not uniform; synchronisation validation said nothing in one run of 30 s;
  GPU-assisted validation found nothing in the two programs, built on dfc9d928, as they filled `every-hit`; the keeping it has not seen, as it [loses the two rooms](../../../faults-of-others.md#drivers-and-tools-gone-round) before any probe is traced.
  Lavapipe ran the first fill and 300 frames of keeping up through.

## The reproduction

The loops held to 4,096 turns: **20 of 20 runs that traced hung with no partner of ours**, 10 of them with none but the desktop's programs on the card and 10 while another's held it open, 1.1 to 1.6 s in, and 19 of them stopped with the same 61,888 threads at the `barrier()`. A copy that wrote each thread's loop down as well did not hang in its one run. The source, the module, the
binary's hash, the build's changes and one run's account are in `~/projects/jettison/build/reports/nvidia-probe-fill-barrier`.

## What remains

1. **A small program for NVIDIA** made of that module: no engine, one dispatch. Nothing has been sent. To try first: the same loops held with nothing told (`loops-4096-nothing-told`, beside the reproduction), which the engine's own
   build can load. If it hangs as surely, the hunt's scratch code is out of the case. It is built and has never been run.
2. **The same with every loop held to 2 turns.** It hung in all 14 runs, without the `barrier()` and in two steps too, so it is perhaps another fault. In the one run that wrote it down no thread was in a ray or turning in a
   loop: nearly all had just left one at its cut. First to ask: do the cut loops lead it to an index out of range? If not, it is a better thing to send.
3. **Why the odds differ so between builds and sizes of window.** The hunt's own build, with checkpoints and its other scratch code, hung in 7 runs of 8, and the same source without them in 4 of 20; that at 2500 x 1338, in 7 of 10. Whether the scratch code does it, or the machine
   had changed, was not tried.
4. **What the two steps cost at `high`:** 0.32 ms a frame on an RTX 5070 Ti, 1.18 against 0.86, as each of its three rounds waits. Another order of the rounds may cost less, and would need runs of its own, since those above are of this one.
   A driver that ends the one step for good lets the two out altogether.
5. **Whether a program from the driver's disk cache differs from one just compiled.** The one try is void: its cold runs ended before they traced.
6. **A lead, not checked:** NVIDIA's forum, thread 385129, has reports that drivers since 615 let a task program read another stage's descriptor set, and that the disk cache's key leaves out the task and mesh stages.
7. **A check for a new driver**, as a mode of `scripts/driver-probe.sh`. The first one made said that the fault was gone when it was not: the module that hung, in the build of that day, offscreen beside another program, ended 20 runs of 20. The best lead is
   that it did not present: on the same evening that day's own one step hung in 4 of 10, by `gamescope`. The two differ in the module too, the kept one of dfc9d928 and that day's, so it is no more than a lead. Every hang beside another
   program came in a lab that presented; the loops held to 4,096 turns hung offscreen. So its module must be one seen to hang in it, the held loops for a start. Until then it is run [by hand](../../../faults-of-others.md#the-probes-in-two-steps).
8. **Apart from the hang: why GPU-assisted validation loses the two rooms and the lab** and not `every-hit` ([the row](../../../faults-of-others.md#drivers-and-tools-gone-round)). Take the two rooms apart towards `every-hit` until they run, on lavapipe, where a loss costs no card.
   The two rooms have not been tried there with the layer yet, only the lab.

**Done when** NVIDIA has the small program, or a check that is known to hang on 620.85.02 ends on a newer driver, and the two steps are kept or taken out by that.

**Feature doc:** [rooms lit by probes](../../../rendering.md#rooms-lit-by-probes).
