---
title: 'Package rules without a world'
description: 'Host::DescribePackages'
date: '2026-11-19'
author: Ivan Hawkes
params:
    completionDate: '2026-11-19'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Content pipeline: package rules without a world, for Manifest's C06 (2).

<!--more-->

**Exit criterion:** Manifest's validator holds its sources to the host's package rules without
starting a session, which builds a world. **Done** 2026-11-19: `Host::DescribePackages`
(`host/Session.h`) describes and checks each source of a file system in mount order, a newer engine
or a `requires` not mounted before it refused as the content phase's `StartupError` naming the
source, and the session's content phase calls it, so the two cannot disagree.

**Met:** the host suite describes three sources, one requiring the first and one with no `mod.yaml`,
and refuses the requiring one mounted alone, naming it; every session case is unchanged.
