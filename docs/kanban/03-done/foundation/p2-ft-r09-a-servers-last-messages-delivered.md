---
title: 'A server''s last messages delivered'
description: 'Stage 5 review: replies sent before it closes'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: '2026-11-25'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

A server's last messages delivered, for Manifest's Stage 5 review.

<!--more-->

Four gaps Manifest's Stage 5 cross-review found (2026-11-25), each provisioned here.

**Exit criterion:** Destroying a server closes every connection at once, so the replies of a clean
stop's last step were dropped. **Done** 2026-11-25: `Server::Closing`, polled after closing each
session until its client has acknowledged what it was sent.

**Met:** the `net` suite sends a session a message, closes it, polls until it is no longer closing,
and its client has the message and the reason.
