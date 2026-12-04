---
title: 'A pack signed as a whole'
description: 'Author keys and a signature over the pack'
date: '2026-12-02'
author: Ivan Hawkes
params:
    completionDate: '2026-12-02'
    due: null
    dependencies: null
    references: null
---

A pack signed as a whole, J19.

<!--more-->

`jettison_pack --new-key` makes an author's key, its seed in a file only its owner reads, and
`--sign` signs a pack with it (`Vfs::PackOptions::signer`): libsodium's Ed25519ph over every byte,
the public key and the signature appended after the index. A signed pack is read whole and checked
as it mounts, a byte changed anywhere refusing it; `FileSystem::SignerOf` names its signer, a mount
may name the key it must have (`Mount::key`), and `Refresh` keeps the pack before when the new one's
signer differs. The player's mod list pins a signed mod's key on its first mount
(`App::ModEntry::key`), and leaves out a later pack of it signed by another key or not signed until
the player removes the key. Exit criterion as met: the vfs suite reads a signed pack and its signer,
refuses one with a byte changed in a file, the index, the key or the signature, and one whose
signature is cut short, and keeps a pack refreshed with another signer; the app suite pins a mod's
key, mounts the author's next release and leaves out another's and an unsigned one; a 512 MiB pack
checked in 1.1 s on the debug build ([signed packs](../../../files-and-mods.md#signed-packs))
