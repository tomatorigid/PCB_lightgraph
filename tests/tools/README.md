# tests/tools

## 校验器（两个层次）

| 脚本 | 层次 | 依赖 |
|---|---|---|
| `validate_eprj3.py`（+ `selftest_validate_eprj3.py`） | **内部自洽**：清单字段、ticket 连续、BLOB 引用与 SHA-256、行尾 `|`+LF、元素类 id 16-hex | Python 3 |
| `official_validate_source.js` | **官方格式**：按嘉立创 EDA 官方类型定义与 JSON Schema 校验图元必填字段、层号枚举、引用完整性、几何合法性 | Node.js（零 npm 依赖） |

两者互补：自洽校验发现不了「字段名写错但自相一致」，官方校验发现不了「同一工程内多处协同错误」。

## 用法

```bat
python tests\tools\validate_eprj3.py <工程目录>
python tests\tools\selftest_validate_eprj3.py <一个含彩色丝印导出的工程目录>

node tests\tools\official_validate_source.js <工程目录>\pcb\PCB1.epcb2
```

`official_validate_source.js` 取自官方仓库 `easyeda/easyeda-format-skill`（MIT）的 `skill_en/validate-source.js`，
原样保留以便复现校验结论；升级时从
<https://raw.githubusercontent.com/easyeda/easyeda-format-skill/main/skill_en/validate-source.js> 重新取用。

## 已知的「正常 INFO」

官方校验器对 `META.board` 会报 `REF_UNVERIFIABLE`：它指向工程内另一份文档（`<工程>.eprj3` 所描述的工程树），
单看 `.epcb2` 文件无法确认。这属于设计如此，**不是缺陷**。
