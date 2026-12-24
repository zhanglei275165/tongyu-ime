# 第三方数据与许可说明（Third-Party Notices）

同宇输入法（TongyuIME）的 **C++ 程序代码为自研原创**，按根目录 `LICENSE`（MIT License）授权。
但 `data/` 与 `data_src/` 下包含来自第三方开源项目、公共古籍及公共字库的数据文件。使用、分发或商用这些数据时，请同时遵守以下来源条款。

---

## 1. 雾凇拼音词库（rime-ice）

- 涉及文件：
  - `data/RimeData/ice_8105.dict.yaml`
  - `data/RimeData/ice_base.dict.yaml`
- 来源：https://github.com/iDvel/rime-ice
- 许可证：MIT License
- **上游组成提示**：原词库文件头注释注明，词库组成参考了「华宇野风系统词库」、清华大学 THUOCL 开源词库、《现代汉语常用词表》、腾讯词向量及《现代汉语词典》等资料。
  - 个人自用、学习交流、保留出处的开源分发请保留原文件头部注释。
  - 若将本软件或词库用于**大规模商业收费发行**，建议先自行评估上游词表许可风险，或替换为许可链完全清晰的基础词库（例如自行收集整理的行业词表）。

## 2. Rime 最小拼音词库（pinyin_simp）

- 涉及文件：`data/RimeData/pinyin_simp.dict.yaml`
- 来源：Rime 官方 `pinyin_simp` 方案，其文件头注明源自 Android 开源项目 PinyinIME。
- 上游许可：Apache License 2.0（Android Open Source Project）
- 参考地址：http://android.git.kernel.org/?p=platform/packages/inputmethods/PinyinIME.git

## 3. Rime 标点与符号配置（symbols.yaml）

- 涉及文件：`data/RimeData/symbols.yaml`
- 来源：Rime / rime-prelude 标点符号配置
- 参考地址：https://github.com/rime/rime-prelude
- 许可证：BSD 3-Clause License（Rime 项目通用许可）

## 4. 五笔画码表（stroke.dict.yaml）

- 涉及文件：`data/RimeData/stroke.dict.yaml`
- 来源：Rime 五笔画方案整理版（文件头注明：主码表源自行政院国家发展委员会 CNS11643 中文标准交换码全字库公开资料，由 Kunki Chou 等整理；扩充数据至 Ext J 含宋天整理数据）。
- 用途：U/V 模式下的五笔画查询（`h,s,p,n,z` 对应横、竖、撇、捺、折）。

## 5. 汉字拆字数据（kfcd/chaizi）— CC BY 3.0

- 涉及文件：
  - `data_src/chaizi/chaizi-jt.txt`
  - `data_src/chaizi/chaizi-ft.txt`
  - 由上述数据生成的 `data/RimeData/component_index.bin`（U 模式部件组字索引）
- 来源：**kfcd/chaizi** — https://github.com/kfcd/chaizi
- 许可证：**Creative Commons Attribution 3.0 (CC BY 3.0)** — https://creativecommons.org/licenses/by/3.0/
- **署名义务**：CC BY 3.0 允许复制、分发与商业使用，但必须保留原作者/项目署名（kfcd/chaizi）及许可证说明。请勿删除本条署名信息。
- 手工补充部件称呼表：`data_src/auto_component_append.txt`（项目自建补充数据，随主代码按 MIT 提供）。

## 6. 《字彙》明本电子条目（查字典功能）

- 涉及文件：
  - `data_src/zihui/zihui_ming_entries.csv`（原文件名 `字汇_明本_条目.csv`）
  - 由其生成的 `data/RimeData/zihui_index.bin`
- 底本：明万历四十三年（1615 年）梅士倩、梅士杰刻本《字彙》（梅鼎祚 撰），影像来源哈佛燕京图书馆，原书属公有领域古籍。
- 文本来源：识典古籍公开数字化平台书目 `HY2954` 的 OCR 识别文本整理（整理时间 2026-12-05，27472 条）。
- **准确性限制**：OCR 文本未经人工逐条校对，存在个别字头粘连或错配（条目自带「高 / 中 / 低」可信度字段）。本数据仅供检索参考，正式引用古籍前请核对影印原件。
