# Bundled schema provenance

This directory is the repository-owned source of truth for the Rime data shipped
with EndfieldIME. Nothing under `schemas/data/` is generated from the user's
profile, and `schemas/` is not ignored by git.

Snapshot date: **2026-12-05** (Asia/Shanghai)
Bundle manifest: [bundle.json](bundle.json)

## Pinned upstream sources

| Component | Upstream | Pin | License | Vendored path |
| --- | --- | --- | --- | --- |
| 雾凇拼音 / RIME_ICE pinyin, double pinyin, Lua, dictionaries, OpenCC text maps | [iDvel/rime-ice](https://github.com/iDvel/rime-ice) | `88bf44d41b4f33ed2578b896e9d9606b572f7592` (2026-12-04) | GPL-3.0 | `data/rime_ice*`, `data/double_pinyin*`, `data/lua/`, `data/cn_dicts/`, `data/en_dicts/`, `data/opencc/` |
| 极点五笔86 table and Wubi engine config | [KyleBing/rime-wubi86-jidian](https://github.com/KyleBing/rime-wubi86-jidian) | `4d08110b8080f6577dad733ada7e5ae5c5e878fd` (2026-10-29) | MIT | `data/wubi86_jidian*`, `data/wubi86_jidian.ico` |
| pinyin_simp dictionary for Wubi `z...'` reverse lookup | Same Jidian snapshot; upstream header credits the Android Open Source Project PinyinIME dictionary | Same pin | MIT repository / Apache-2.0-derived data | `data/pinyin_simp.dict.yaml` |
| melt_eng English secondary translator | Same RIME_ICE snapshot; upstream project [tumuyan/rime-melt](https://github.com/tumuyan/rime-melt) | Same RIME_ICE pin | Apache-2.0 | `data/melt_eng.schema.yaml`, `data/melt_eng.dict.yaml` |
| radical_pinyin lookup | Same RIME_ICE snapshot; upstream project [mirtlecn/rime-radical-pinyin](https://github.com/mirtlecn/rime-radical-pinyin) | Same RIME_ICE pin | GPL-3.0 | `data/radical_pinyin.schema.yaml`, `data/radical_pinyin.dict.yaml` |

Source archive URLs (ignored build input, not shipped):

```text
https://github.com/iDvel/rime-ice/archive/88bf44d41b4f33ed2578b896e9d9606b572f7592.zip
https://github.com/KyleBing/rime-wubi86-jidian/archive/4d08110b8080f6577dad733ada7e5ae5c5e878fd.zip
```

SHA-256 of those archives:

```text
rime-ice-88bf44d41b4f33ed2578b896e9d9606b572f7592.zip
  sha256 8785EE4A9CA7A095BBE25776222586B209BE86805035F84CDB37204E5DE9840F
rime-wubi86-jidian-4d08110b8080f6577dad733ada7e5ae5c5e878fd.zip
  sha256 9A0D028FDD461AB2F96AE3C40AF90C15F9CAEA581C2745DEB045D6134FD31743
```

Archive downloads were obtained from the codeload endpoints through the
project's documented GitHub proxy; the pins above are the verification anchor.

## Why this is genuine 极点五笔

`wubi86_jidian.dict.yaml` is the **极点五笔86** table from KyleBing's
`rime-wubi86-jidian` project (dictionary version 4.3, declared in its own
header), not a renamed generic Wubi table. The schema is the upstream
`wubi86_jidian.schema.yaml` (86-root Wubi, four-code auto-select, common-word
weights, z-prefix pinyin reverse lookup). The repository's current `LICENSE`
is MIT, copyright Kyle Bing, and is included verbatim as
[licenses/MIT-rime-wubi86-jidian.txt](licenses/MIT-rime-wubi86-jidian.txt).

Pinned table SHA-256:
`89DF3685E4A0C3D319A1C56A3A64E3DF4EE3BFA3BA3892A6DADC77B21C989C5B`.

## EndfieldIME modifications

The data is vendored with deliberate, documented deltas; dictionary contents
are otherwise byte-for-byte upstream:

1. **Names** — every selectable schema's `schema/name` now begins with the
   exact product prefix. Upstream `schema_id` values are preserved:
   - `[全拼][RIME_ICE] 雾凇拼音` (`rime_ice`)
   - `[双拼][RIME_ICE] 自然码双拼` (`double_pinyin`)
   - `[双拼][RIME_ICE] 智能ABC双拼` (`double_pinyin_abc`)
   - `[双拼][RIME_ICE] 微软双拼` (`double_pinyin_mspy`)
   - `[双拼][RIME_ICE] 搜狗双拼` (`double_pinyin_sogou`)
   - `[双拼][RIME_ICE] 小鹤双拼` (`double_pinyin_flypy`)
   - `[双拼][RIME_ICE] 紫光双拼` (`double_pinyin_ziguang`)
   - `[双拼][RIME_ICE] 拼音加加双拼` (`double_pinyin_jiajia`)
   - `[五笔][WEASEL] 极点五笔86` (`wubi86_jidian`)
2. **Nine-key removed** — `t9.schema.yaml`, the `t9` schema-list entry, and
   the Hamster-specific `custom_phrase_t9` are not bundled.
3. **Rare characters not filtered** — the 41,448-character big table
   (`cn_dicts/41448.dict.yaml`, pinned from `iDvel/rime-ice` `main`, version
   `2026-07-01`) is bundled and imported immediately after `cn_dicts/8105`, so
   rare characters keep ordinary weights and rank after the 8,105 common ones.
   Every 九宫格 file is still absent. No `charset_filter` or rare-character
   annotation layer is enabled. `wubi86_jidian_extra_district` (the upstream
   administrative-region table, version `2022-12-16`) is likewise bundled and
   imported after the Wubi extra table. In the Wubi schema the upstream `extended_charset` switch was
   removed and `translator/enable_charset_filter` is set to `false`, so the
   Jidian table is not narrowed to its "常用" subset.
4. **Canonical default** — `data/default.yaml` is a trimmed fork of the
   upstream default. It lists only the nine intended schemes, sets
   `config_version: '2026-12-05'` so it supersedes older shared defaults, sets
   the default candidate page size to `7`, and binds `F4` as the only switcher hotkey.
5. **Custom phrase seed** — `data/custom_phrase_double.txt` is an empty,
   commented stabledb seed because upstream double-pinyin schemas expect that
   file to exist. It contains no additional vocabulary.
6. **No essay** — none of the bundled schemas reference `essay.txt`; no essay
   dictionary is vendored. The legacy release payload check that required it
   is obsolete for this data set.
7. **OpenCC group compatibility** — `data/opencc/emoji.json` adds
   `"match_policy": "short_circuit"` to its group dictionary. The runtime
   OpenCC JSON schema requires this property; short-circuit matches the old
   first-match semantics, so emoji conversion behavior is preserved while the
   deploy warning `conversion_chain/0/dict anyOf` is removed.

## Required runtime/plugin support

- **Lua:** `librime-lua` is mandatory. The RIME_ICE schemas use
  `lua_processor`, `lua_translator`, and `lua_filter` components and load
  every script under `data/lua/`. Upstream recommends librime >= 1.8.5; this
  project builds librime 1.18.x. The current `output/rime.dll` contains a Lua
  5.4 runtime and the Lua component registry, but the staged smoke test is the
  acceptance gate.
- **OpenCC:** `opencc/emoji.json` is text-mode and loads
  `opencc/emoji.txt` + `opencc/others.txt`, so no `.ocd2` build is needed for
  emoji. The `traditionalize` filter (pinyin) and Wubi `tradition` filter need
  the existing shared OpenCC runtime `s2t.json` / `s2hk.json` and their
  `.ocd2` dictionaries; they are part of the normal librime payload.
- **Paths:** `data/cn_dicts`, `data/en_dicts`, `data/lua`, and
  `data/opencc` must be staged with their directory names intact. Dictionary
  `import_tables` and translator `user_dict` values reference those relative
  paths.

## Verification evidence

Snapshot validation performed without touching the user profile:

```text
Schema graph: 9 selectable + 2 dependencies + 15 dictionaries
YAML/JSON parse: OK for all schemas, symbols, manifest, OpenCC config
Default schema_list: exactly the 9 IDs above
Default switcher hotkeys: F4 only
Missing Lua component files: 0
Missing dictionary imports: 0
Missing __include targets: 0
```

Isolated Rime engine smoke against a copy of `schemas/data` plus the runtime
OpenCC files:

```text
SCHEMA rime_ice [全拼][RIME_ICE] 雾凇拼音
...
SCHEMA wubi86_jidian [五笔][WEASEL] 极点五笔86
INPUT rime_ice code=ni candidates=5 contains-ni=1
COMMIT rime_ice 你
F4 rime_ice items=5
...
INPUT wubi86_jidian code=wq candidates=5 contains-ni=1
COMMIT wubi86_jidian 你
RESULT schemas=9 failures=0
```

Rare-character/annotation probe (same engine, empty fresh profile):

```text
PROBE pinyin-rare schema=rime_ice code=cei
  CAND 0 text=𤭢 comment=[]
PASS pinyin-rare rare candidate shown with empty annotation
PROBE wubi-rare schema=wubi86_jidian code=aej
  CAND 0 text=苚 comment=[]
  CAND 1 text=﨟 comment=[]
PASS wubi-rare rare candidate shown with empty annotation
RESULT failures=0
```

This is the concrete "disable annotations without filtering characters"
mechanism: no `charset_filter`; Wubi's `enable_charset_filter` is false and its
`extended_charset` switch is gone; a dictionary-rare character still appears in
the candidate window, and the candidate comment is empty. The pinyin comment
path still exists internally for `corrector.lua` (`spelling_hints: 8` plus
`always_show_comments: true` feeds typo detection), but the filter explicitly
blanks comments unless it emits a correction, so no rare-character annotation
reaches the candidate UI.

The OpenCC fix was also checked functionally: with the `emoji` option enabled,
`rime_ice` + `kaixin` yields the `😄` candidate, so the group's `short_circuit`
policy preserves conversion rather than merely silencing the schema warning.
With `traditionalization` enabled, `rime_ice` + `han` yields `漢` as the first
candidate, proving the runtime `s2t.json`/`ST*` path is intact. No
`conversion_chain/0/dict` warning was emitted in the isolated rerun.

## License inventory

| File | Applies to |
| --- | --- |
| [licenses/GPL-3.0.txt](licenses/GPL-3.0.txt) | RIME_ICE data and Lua; radical_pinyin lookup |
| [licenses/MIT-rime-wubi86-jidian.txt](licenses/MIT-rime-wubi86-jidian.txt) | 极点五笔86 schema, table, extras, icon |
| [licenses/Apache-2.0.txt](licenses/Apache-2.0.txt) | melt_eng schema/dictionary; pinyin_simp Apache-2.0-derived data |
| [licenses/OpenCC-Apache-2.0.txt](licenses/OpenCC-Apache-2.0.txt) | OpenCC runtime and conversion data |
| [licenses/RIME_ICE-CREDITS.md](licenses/RIME_ICE-CREDITS.md) | upstream dictionary and Lua credits, including CC BY 3.0, MIT, LGPL and Unicode terms |

Additional attribution: 8105 derives from the Wiktionary pinyin index for the
Table of General Standard Chinese Characters and a 2.5-billion-character corpus
frequency list; Tencent word vectors are CC BY 3.0; the Jidian repository's
pinyin_simp header credits the Android Open Source Project PinyinIME. These
upstream notices are retained in [licenses/RIME_ICE-CREDITS.md](licenses/RIME_ICE-CREDITS.md)
and in the dictionary headers where upstream placed them.
