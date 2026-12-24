# 《字彙》明本条目数据说明

文件：`zihui_ming_entries.csv`（原文件名 `字汇_明本_条目.csv`，改名英文便于跨平台工具处理）

- 底本：明万历四十三年（1615）梅士倩、梅士杰刻本《字彙》，影像来自哈佛燕京图书馆（公有领域古籍）。
- 文本来源：识典古籍公开数字化文本（书目编号 HY2954）的 OCR 整理。
- 条目规模：27472 条，UTF-8（含 BOM）。字段包含：字头、部首、集、章节、反切、直音、释义、可信度（高/中/低）。
- 重要提醒：OCR 未逐条人工校对，个别字头存在错配或粘连，**仅供检索线索，引用前请核对影印原件**。

重建输入法查询索引（在项目根目录运行）：

```bat
python tools\build_zihui_index.py
```

默认读取本目录 `zihui_ming_entries.csv`，输出到 `build\RimeData\zihui_index.bin`。
也可以指定输入和输出路径：

```bat
python tools\build_zihui_index.py <csv路径> <输出bin路径>
```
