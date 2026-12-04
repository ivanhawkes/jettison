---
title: 'Numbers, dates and times by language'
description: 'Two of J15''s bullets; attribute text too'
date: '2026-11-27'
author: Ivan Hawkes
params:
    completionDate: '2026-11-27'
    due: null
    dependencies: null
    references: null
---

Numbers with fractions, dates and times in the language's form, and attribute text translated, two
of J15's bullets.

<!--more-->

`StringTable::Decimal`, `Date` and `Time` from the tables' `numbers.decimal`, `date`, `time`,
`clock`, `am` and `pm` for English, German, French and Japanese, no machine locale read, and
documents' `decimal(n)`, `date` and `time` transforms; an attribute holding a `[[key]]` (a
placeholder, a title, a value) translated as its element is made. The ui suite checks each form in
each language and a document's attributes in two; the reference views and the smoke test unchanged
on lavapipe ([UI](../../../ui.md#string-tables))
