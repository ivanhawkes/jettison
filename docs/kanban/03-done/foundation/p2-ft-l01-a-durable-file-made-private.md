---
title: 'A durable file made private'
description: 'For L01''s encryption: a secret key''s file'
date: '2026-11-26'
author: Ivan Hawkes
params:
    completionDate: '2026-11-26'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

A durable file made private, for Manifest's L01's encryption (5).

<!--more-->

A durable file made private, provisioned for Manifest's adoption of J01 (2026-11-26), whose server
keeps its secret key in a file only its owner may read.

**Exit criterion:** `WriteFileDurably` made its partial file 0644, or kept the mode of one a crash
left, so a secret written through it was open to every user until a change after the rename, and
stayed so if that change was cut off. **Done** 2026-11-26: it takes the permissions to make the file
with, under the umask, the default 0644 as before (`kFilePermissions`), and makes the partial file
anew, removing one left there.

**Met:** the `core` suite writes a file 0600 over one at 0644 and a partial left at 0644, and finds
it 0600 with no partial.
