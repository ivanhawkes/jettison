---
title: 'The cruise coast phase'
description: 'Thrust for part of a cruise, coast between'
date: '2026-11-22'
author: Ivan Hawkes
params:
    completionDate: '2026-11-22'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Cruise coast phase, for Manifest's W21 (4).

<!--more-->

Manifest's W18, W11 and W19 needed no engine edit, and later W12, W13 and W14 (2026-11-23),
competitive procurement, regional governance and the close of its Stage 4, on the pin `3cdf679`. Its
R01 (2026-11-24), the save and compatibility contract, a planning task, needed none either and names
no gap ([its
contract](../../../../../manifest/docs/history/stage-5-recovery-plan.md#save-and-compatibility-contract-r01-2026-11-24)):
a world cannot list what it registers but through its save's first bytes, which Manifest's R04 may
ask for. Its R06 (2026-11-24), the runtime distribution contract, a planning task, selects a
standalone bundle for glibc 2.39 or newer, its TUI in it, and names one gap ([its
contract](../../../../../manifest/docs/history/stage-5-recovery-plan.md#the-runtime-distribution-contract-r06-2026-11-24)):
`imgui` carries ImGui's GLFW and Vulkan backends, so a terminal consumer of `Devtools` links
`libvulkan.so.1`, provisioned
[above](../../00-epics/foundation/p2-ep-j97-neutral-sdk-and-manifest-integration.md) before its R07.
The cruise coast phase, provisioned for Manifest's W21 (2026-11-22), fuel burn, its slow runs
coasting.

**Exit criterion:** A profiled cruise may thrust for only part of its time and coast between, for a
burn that saves fuel ([D-107](../../../../../manifest/docs/decision-ledger.md#d-107),
[W21](../../../../../manifest/docs/history/stage-4-trading-plan.md#delivered-w21-2026-11-22)); the
player chooses it as a percentage of the time, never in seconds (the user's, 2026-11-22). **Done**
2026-11-22: `Space::CruiseProfile`'s optional `thrustShare`, the share of the whole cruise's time
the drive thrusts, above 0 and at most 1, half at each end with the boost first, the ship coasting
between at the speed it reached: a share rather than seconds, so it means the same at any distance.
Each end's thrust t solves 2(1 − share) t v(t) + 2 share x(t) = share × metres, which rises with t,
in closed form on the boost and as a quadratic's non-cancelling root past it; `CruiseSeconds` and
`CruiseCovered` take the coast, and `CruiseThrust` gives each end's seconds at the boost and at the
sustained acceleration, which a game prices its fuel from. None, or a share of 1, takes the sums it
took before, so its times are the same to the bit, and an empty optional is left out of a save.
`CheckCruiseDrive` refuses a share not above 0, past 1 or not finite.

**Met:** in the space suite, a share f of 1 g throughout reaches √(f / (2 − f)) of the full speed
and takes (1 + s²) / 2s as long, Ore to Brine 4.65 days at all of it and 5.37 at half, to 10⁻¹²;
with the 2 g boost, a quarter of a long cruise thrusts past the boost and of a short one on it, each
end's covered metres meeting the thrust's closed form; a share of 1 gives the times and covered
metres of none exactly; Highport to Pell thrusting a quarter of the time on the test profile,
393,013 km in 723.2 s, hardest step 19,999.6 m/s² of a 20,000 boost, 0.014 m/s² at the midpoint,
coasting at the speed reached slowed to its whole steps, ending at rest off Pell; a world saved
mid-coast arrives at the hash the one saved does; each bad share is refused. In the sample suite, a
mod patches the shuttle's drive (`defs/drives/shuttle.patch.yaml`) with a 1 g profile thrusting a
quarter of the time, read, layered and checked as it loads, and a share of 1.5 is refused. Every
pinned hash held.
