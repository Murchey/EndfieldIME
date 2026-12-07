# EndfieldIME bundled schemas

Repository-owned Rime shared data for the Windows desktop build. This directory
is source, not build output: the release pipeline copies **`schemas/data`**
into the installer's `data/` directory and keeps `schemas/licenses` and this
documentation outside the runtime payload.

```text
schemas/
  data/            runtime payload (recursive copy)
  licenses/        upstream license texts and credits
  bundle.json      machine-readable schema/dependency/probe manifest
  PROVENANCE.md    pins, hashes, modifications, evidence
  SHA256SUMS       hashes for every file under data/
```

## Runtime layout

```text
data/
  default.yaml                  canonical schema_list + F4 switcher
  rime_ice.schema.yaml          [全拼][RIME_ICE] 雾凇拼音
  double_pinyin*.schema.yaml    7 upstream double-pinyin variants
  wubi86_jidian.schema.yaml     [五笔][WEASEL] 极点五笔86
  melt_eng.schema.yaml          non-selectable English dependency
  radical_pinyin.schema.yaml    non-selectable radical dependency
  *.dict.yaml                   main dictionaries
  cn_dicts/                     RIME_ICE Chinese dictionaries
  en_dicts/                     English + 中英 mixed dictionaries
  lua/                          RIME_ICE Lua extension + lunar.db
  opencc/                       emoji/others text maps
  symbols_v.yaml                rime_ice v-mode symbols
  symbols_caps_v.yaml           double-pinyin V-mode symbols
  wubi86_jidian.ico             Wubi schema icon
  pinyin_simp.dict.yaml         Wubi z-prefix reverse lookup
```

Do not flatten `cn_dicts/`, `en_dicts/`, `lua/`, or `opencc/`; upstream
YAML references those relative paths.

## Staging contract

1. Run `scripts/release/Stage-BundledSchemas.ps1` to copy `schemas/data` recursively
   to the clean `output/bundled-data` staging directory, preserving names and
   relative directories. The manifest at [bundle.json](bundle.json) lists the
   selectable IDs, files, dependencies, and required paths.
2. Include the existing librime OpenCC runtime files (configs `s2t.json`,
   `s2hk.json` and the `ST*`/`HK*` `.ocd2` dictionaries) in
   `output/bundled-data/opencc` from `output/data/opencc`; they are runtime
   build artifacts.
3. The installer must include recursive data content, not just top-level
   `data/*.yaml`: it needs `data/lua/**`, `data/cn_dicts/**`,
   `data/en_dicts/**`, `data/opencc/*.txt`, and `data/*.ico` as well.
4. Do not stage `t9.schema.yaml` or `essay.txt` for this data set. The
   `cn_dicts/41448.dict.yaml` big character table **is** bundled and imported
   right after `8105`, so rare characters are reachable at normal weights.
5. Keep `data/weasel.yaml` under the owner of the Weasel UI configuration; it
   is not part of this schema snapshot.

## Requirements

- `librime-lua` with `lua_processor`, `lua_translator`, and `lua_filter`.
- librime >= 1.8.5 (project builds 1.18.x).
- OpenCC runtime as described above.
- F4 is the only switcher hotkey in the canonical `default.yaml`; the legacy
  Ctrl+backtick bindings are intentionally removed.

## Validation

`bundle.json` is the machine-readable contract for payload/smoke tests. Its
`rare_characters.probes` entries are the required rare-character assertions:
`rime_ice` + `cei` -> `𤭢` and `wubi86_jidian` + `aej` -> `﨟`, both with
an empty candidate comment. `PROVENANCE.md` records upstream pins,
SHA-256 anchors, modifications, license mapping, and the smoke evidence.
Generated `SHA256SUMS` covers every file under `data/`.
