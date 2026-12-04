---
title: 'A prebuilt SDK'
description: 'JETTISON_INSTALL=ON as a supported path'
date: '2026-11-25'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

A prebuilt engine a game can find with `find_package(Jettison)`.

<!--more-->

## What remains

`JETTISON_INSTALL=ON` made a supported path, so a game can
`find_package(Jettison)` rather than build the engine from source.

## Why

Only when a game needs a prebuilt engine; Manifest builds it from source, pinned to a commit.

## What exists

The option and why CMake refuses to export it:
[installing](../../../build-and-gates.md#installing-not-yet-supported).

**Feature doc:** [build and gates](../../../build-and-gates.md#consuming-the-engine).
