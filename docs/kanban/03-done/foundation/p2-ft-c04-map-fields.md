---
title: 'Map fields'
description: 'A reflected field may be a map'
date: '2026-11-19'
author: Ivan Hawkes
params:
    completionDate: '2026-11-19'
    due: null
    dependencies: null
    references:
        - p2-ep-j97-neutral-sdk-and-manifest-integration
---

Content pipeline: map fields, for Manifest's C04 (2).

<!--more-->

**Exit criterion:** A reflected field may be a map, read, written and layered as YAML and binary, so
Manifest's hull stats (`std::map<EffectStat, double>`) are authored as a mapping. **Done**
2026-11-19: `std::map` and `std::unordered_map` keyed by a `std::string` or a registered
enumeration, of any type an archive writes, are a mapping in YAML and a count of key and value pairs
in binary, in the order of their keys' text in both, so an unordered map writes the same text and
bytes whatever its own order; a patch merges a map key by key and a null removes a key, as for any
mapping. A set, or a key of another type, is refused as `UnsupportedTypeError`; a key that names no
enumerator, or one given twice, as `FormatError` with its path. `std::array`, which wrote but could
not be read, reads in place from exactly as many elements; `std::deque` and `std::list` already read
as sequences.

**Met:** the serialise suite round-trips maps by string and by enumerator, of leaves, classes and
sequences, quoted and empty keys included, with `std::array` and `std::deque`, writing the same text
and bytes twice, and the same for an unordered map filled in two orders; it refuses a map given a
sequence, an unknown enumerator key, a duplicate key, a bad nested value and an array of the wrong
length, each naming its path, and a set, an integer key and an unregistered enumerator key as
defects. Its layer cases merge a map key by key, a null removing one.
