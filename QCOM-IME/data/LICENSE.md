<!-- Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved. -->
<!-- SPDX-License-Identifier: BSD-3-Clause -->
<!-- The identifier above covers the text of this note only, not the dictionaries it describes. -->

# data/ 词库许可 / Dictionary licenses

**本目录下的词库不适用仓库根目录的 BSD 3-Clause 许可证。** 它们由第三方词表转换而来，沿用各自来源的许可条件。

**The dictionaries in this folder are NOT covered by the BSD 3-Clause license at the repository root.** They are converted from third-party word tables and keep the terms of their sources.

| 文件 / File | 来源 / Source | 许可证 / License | 许可证文本 / License text |
|---|---|---|---|
| `dict.txt` | [rime-ice](https://github.com/iDvel/rime-ice): `8105`, `base`, `ext` | [GPL-3.0](https://github.com/iDvel/rime-ice/blob/main/LICENSE) | [rime-ice/LICENSE](../third_party/rime-ice/LICENSE) |
| `assoc.txt` | [rime-ice](https://github.com/iDvel/rime-ice): `base` | [GPL-3.0](https://github.com/iDvel/rime-ice/blob/main/LICENSE) | [rime-ice/LICENSE](../third_party/rime-ice/LICENSE) |
| `wubi.txt` | [rime-wubi](https://github.com/rime/rime-wubi): `wubi86` | [LGPL-3.0](https://github.com/rime/rime-wubi/blob/master/LICENSE) | [rime-wubi/LICENSE](../third_party/rime-wubi/LICENSE) |
| `wubi98.txt` | [98wubi-tables](https://github.com/yanhuacuo/98wubi-tables): 含词单义表 / single-entry table with phrases | [Unlicense](https://github.com/yanhuacuo/98wubi-tables/blob/6b8b6fb9d3c34e0d5e3b17211e1f1c100e7eb697/LICENSE) | [yanhuacuo-98wubi-tables/LICENSE](../third_party/yanhuacuo-98wubi-tables/LICENSE) |

## 修改说明 / Modifications

2026 年由 [`tools/build_dicts.py`](../tools/build_dicts.py) 从上述词表转换：只保留编码、词条、权重；去掉拼音音节间的空格；过滤不符合编码格式的条目；重复条目合并并取最大权重。`wubi98.txt` 按上游行序生成权重。`assoc.txt` 由 rime-ice base 的多字词（权重 200 以上）切分出前缀和后续词，每个前缀最多 9 个。原始词表原样保存在 [`third_party/`](../third_party/)。安装包包含以上全部文件。

Converted in 2026 from the tables above by [`tools/build_dicts.py`](../tools/build_dicts.py): only code, word and weight are kept; spaces between pinyin syllables are removed; entries with a non-matching code are dropped; duplicates are merged keeping the largest weight. For `wubi98.txt` the weights follow the upstream line order. `assoc.txt` splits the multi-character words of rime-ice base (weight 200 and up) into prefixes and at most 9 continuations each. The source tables are stored unmodified in [`third_party/`](../third_party/). The installer contains all of these files.

详见 / See also: [THIRD_PARTY.md](../THIRD_PARTY.md)。这里不是法律意见 / This is not legal advice.
